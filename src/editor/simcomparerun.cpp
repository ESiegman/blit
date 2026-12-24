#include "simcomparerun.hpp"

#include <algorithm>
#include <array>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <utility>

#include "addrsrc.hpp"
#include "boarddebug.hpp"
#include "boardsim.hpp"
#include "chipdesc.hpp"
#include "corereg.hpp"
#include "dtfind.hpp"
#include "elf.hpp"
#include "fsio.hpp"
#include "fwimage.hpp"
#include "gdbtarget.hpp"
#include "probemem.hpp"
#include "probeserver.hpp"
#include "process.hpp"
#include "regsource.hpp"
#include "sha256.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr int kArm = 40, kRiscv = 243;

std::string under(const std::string& root, const std::string& path) { return path.empty() || path[0] == '/' || root.empty() ? path : root + "/" + path; }

struct Point {
    std::string name;
    u32 times = 1;
    std::vector<u64> at;
};

// What both sides are given.
struct Program {
    const CompareAsk* ask = nullptr;
    std::string path, title;
    std::shared_ptr<const Elf> elf;
    std::unique_ptr<AddrSource> source;
    std::shared_ptr<Svd> svd = std::make_shared<Svd>();
    std::vector<ChipRule> own_rules;
    std::vector<Point> points;
    int code = 4;
    std::function<void(const std::string&)> say;
    std::atomic<bool> end{false};  // (either side could not go on, or the user stopped it)

    std::string where(u64 pc) const {
        const std::vector<SourceFrame> f = source->lookup(pc);
        if (f.empty()) return hex_u64(pc, 8);
        return (f[0].function.empty() ? hex_u64(pc, 8) : f[0].function) + (f[0].line ? " (" + std::string(path_base(f[0].path)) + ":" + std::to_string(f[0].line) + ")" : "");
    }
    std::string place(u64 pc) const {
        const std::vector<SourceFrame> f = source->lookup(pc);
        if (f.empty() || !f[0].line) return {};
        // (From the project's folder, where it is in it: the tab's Enter goes there.)
        const std::string p = std::filesystem::path(f[0].path).lexically_normal().string(), in = ask->root + "/";
        return (p.starts_with(in) ? p.substr(in.size()) : p) + ":" + std::to_string(f[0].line);
    }
};

// ---------------------------------------------------------------- what is compared

int code_size(const Elf& e) {
    if (e.machine() == kArm) return arm_m_profile(e) || (e.entry() & 1) ? 2 : 4;  // (Thumb)
    const std::string_view b = e.bytes();
    const size_t flags = e.wide() ? 0x30 : 0x24;
    return e.machine() == kRiscv && b.size() > flags && (static_cast<u8>(b[flags]) & 1) ? 2 : 4;  // (EF_RISCV_RVC)
}

bool point_find(const Program& p, const std::string& root, Point* out, std::string* why) {
    const std::string& n = out->name;
    if (n.starts_with("0x")) {
        char* end = nullptr;
        out->at = {std::strtoull(n.c_str(), &end, 16)};
        return *end ? (*why = n + " is no address", false) : true;
    }
    if (const size_t colon = n.rfind(':'); colon != std::string::npos && colon && n[colon - 1] != ':' && colon + 1 < n.size() && n.find_first_not_of("0123456789", colon + 1) == std::string::npos) {
        const std::string file = n.substr(0, colon);
        u32 line = static_cast<u32>(std::atoi(n.c_str() + colon + 1));
        out->at = p.source->line_code(file, &line);
        // (A program built elsewhere: its files by their place in the project, then by their names.)
        if (out->at.empty() && file.starts_with(root + "/")) out->at = p.source->line_code(file.substr(root.size() + 1), &line);
        if (out->at.empty()) out->at = p.source->line_code(path_base(file), &line);
        return !out->at.empty() ? true : (*why = n + ": " + (p.source->has_debug() ? "the program has no code there" : "the program has no line numbers (compile it with -g)"), false);
    }
    // (Functions first; a label of assembly's is as good.)
    for (const bool function : {true, false}) {
        for (const ElfSymbol& s : p.elf->symbols()) {
            if (function ? s.type != 2 : s.type != 0) continue;
            const std::string d = s.name == n ? std::string() : demangled(s.name);
            if (s.name != n && d.substr(0, d.find('(')) != n) continue;
            if (std::ranges::find(out->at, s.value) == out->at.end()) out->at.push_back(s.value);
        }
        if (!out->at.empty()) return true;
    }
    return *why = "the program has no function " + n, false;
}

// The chip's registers.
bool open_chip(const CompareAsk& ask, const std::shared_ptr<Svd>& svd, std::string* why) {
    const CompareConfig& c = ask.config;
    const std::string at = under(ask.root, !c.svd.empty() ? c.svd : !ask.board.svd.empty() ? ask.board.svd : ask.svd);
    if (!at.empty()) {
        std::string text;
        if (!fs_read(at, &text, 128u << 20)) return *why = at + " cannot be read", false;
        if (!svd_read(text, svd.get(), why)) return *why = at + ": " + *why, false;
        if (!ask.board.svd_no_read.empty()) svd_mark_reads_change(svd.get(), ask.board.svd_no_read);
    }
    // (Registers of no SVD: "MODE@0x40020000", "GPIO.MODE@0x40020000".)
    for (const std::string& r : c.registers) {
        const size_t sign = r.find('@');
        if (sign == std::string::npos) continue;
        char* end = nullptr;
        SvdRegister reg;
        reg.address = std::strtoull(r.c_str() + sign + 1, &end, 0);
        if (!sign || end == r.c_str() + sign + 1 || *end) return *why = "\"" + r + "\" is not NAME@ADDRESS", false;
        const size_t dot = r.substr(0, sign).find('.');
        const std::string of = dot == std::string::npos ? "own" : r.substr(0, dot);
        reg.name = dot == std::string::npos ? r.substr(0, sign) : r.substr(dot + 1, sign - dot - 1);
        auto to = std::ranges::find(svd->peripherals, of, &SvdPeripheral::name);
        if (to == svd->peripherals.end()) to = svd->peripherals.insert(to, SvdPeripheral{.name = of, .description = {}, .group = {}, .base = reg.address, .registers = {}});
        to->registers.push_back(std::move(reg));
    }
    return true;
}

bool open_program(const CompareAsk& ask, Program* p, std::string* why) {
    const CompareConfig& c = ask.config;
    p->ask = &ask;
    p->path = under(ask.root, !c.program.empty() ? c.program : ask.elf);
    if (p->path.empty()) return *why = "which program? The run configuration has none, and " + std::string(kCompareConfig) + " says no \"program\"", false;
    if (!(p->elf = Elf::read_file(p->path, why))) return *why = p->path + ": " + *why, false;
    p->title = std::string(path_base(p->path)) + " " + sha256_hex(p->elf->bytes()).substr(0, 12);
    p->source = std::make_unique<AddrSource>(p->elf);
    p->code = code_size(*p->elf);

    const std::vector<std::string>& points = c.points.empty() ? ask.points : c.points;
    if (points.empty()) return *why = "no point to compare them at: set a breakpoint, or name some in " + std::string(kCompareConfig) + " (\"points\": [\"main\", \"app.c:42\"])", false;
    for (const std::string& s : points) {
        const ComparePointSaid said = compare_point_said(s);
        Point k{said.name, said.times, {}};
        if (!point_find(*p, ask.root, &k, why)) return false;
        // (A breakpoint's whole path is long: from the project's folder.)
        if (k.name.starts_with(ask.root + "/")) k.name.erase(0, ask.root.size() + 1);
        p->points.push_back(std::move(k));
    }

    if (!open_chip(ask, p->svd, why)) return false;
    if (arm_m_profile(*p->elf)) core_peripherals(p->svd.get());
    if (std::string text; fs_read(ask.root + "/.blit/chip.json", &text, 1u << 20) && !chip_rules_read(text, &p->own_rules, why)) return *why = ".blit/chip.json: " + *why, false;
    return true;
}

// ---------------------------------------------------------------- a side

struct Side {
    std::string spec, name, title;
    bool board = false;
    // One of these: a simulator started here, a server (started here, or not), a record.
    std::unique_ptr<BoardDriver> driver;
    Process server;
    std::string log;       // the server's words
    std::string kept;
    LoopbackEnd end;
    std::string reset;
    bool theirs = false;   // the board's own program is to be this one (a simulator loads it)
    // The simulator's: alive for as long as it.
    std::unique_ptr<SimFolder> folder;
    SimSetup setup;
    SimPlan plan;
    SimModels models;
    DtLoaded tree;

    Side() = default;
    Side(const Side&) = delete;
    Side& operator=(const Side&) = delete;
    ~Side() {
        driver.reset();  // (before its folder)
        if (server.pid <= 0) return;
        process_kill(server, SIGTERM);
        if (process_wait(server.pid, 1500) == kProcessRunning) process_kill(server, SIGKILL), process_wait(server.pid, 2000);
    }
    bool alive() const { return driver ? driver->alive() : server.pid <= 0 || process_wait(server.pid, 0) == kProcessRunning; }
    std::string last_words() const {
        std::string text;
        if (log.empty() || !fs_read(log, &text, 1u << 20)) return {};
        std::string_view last;
        for (const std::string_view l : str_split(text, '\n'))
            if (const std::string_view w = str_trim(l); !w.empty()) last = w;
        return last.empty() ? std::string() : ": " + std::string(last.substr(0, 300));
    }
};

// A run configuration that debugs on this simulator: it knows its machine.
const Board* configured(const std::vector<BuildTask>& all, std::string_view preset) {
    for (const BuildTask& t : all)
        if (t.board.set && board_preset(t.board) == preset) return &t.board;
    return nullptr;
}

bool start_simulator(const Program& p, const std::string& kind, const std::string& of, Side* s, std::string* why) {
    const CompareAsk& ask = *p.ask;
    const SimKind* k = nullptr;
    for (const SimKind& x : sim_kinds())
        if (x.can.name == kind) k = &x;
    if (!k) return *why = "no simulator is called " + kind, false;
    const std::string title(k->can.title);
    const std::vector<std::string> programs = k->programs(p.elf->machine(), p.elf->wide());
    if (programs.empty()) return *why = title + " runs no " + p.elf->machine_name() + " program", false;
    if (std::ranges::none_of(programs, sim_installed)) return *why = title + " is not here (" + programs[0] + "): " + k->from + ", on the PATH", false;

    SimSetup& u = s->setup;
    std::string problem;
    const std::vector<BuildTask> configs = read_run_configs(ask.root, &problem);
    const Board* const own = configured(configs, kind);
    if (k->can.parts) {
        u.platform = !of.empty() ? of : own ? (!own->debug_script.empty() ? own->debug_script : own->debug_machine) : std::string();
        u.platform = under(ask.root, u.platform);
        if (!u.platform.empty() && fs_kind(u.platform) != 1) return *why = u.platform + " is not there", false;
    } else {
        u.machine = !of.empty() ? of : own ? own->debug_machine : std::string();
    }
    if (!sim_rows(ask.root, &s->models, &u.rows, why)) return *why = ".blit/simboard.json: " + *why, false;
    if (u.platform.empty() && u.machine.empty()) {
        DtSource source;
        bool there = true;
        if (const std::vector<std::string>& said = ask.config.devicetree; !said.empty()) {
            source = dt_source_of(under(ask.root, said[0]));
            source.files.clear();
            for (const std::string& f : said) source.files.push_back(under(ask.root, f));
            source.blob = said[0].ends_with(".dtb");
        } else {
            std::vector<DtSource> all = dt_sources({ask.root, {}}, {}, &problem);
            std::erase_if(all, [](const DtSource& d) { return d.overlay; });
            if ((there = !all.empty())) source = all.front();
        }
        if (there && !(s->tree = dt_load(source, {})).ok) return *why = source.name + ": " + s->tree.why, false;
        if (k->can.parts && !there) return *why = title + " needs the board's devicetree, or its own description of it (\"simulator\": \"renode:board.repl\")", false;
        if (!k->can.parts && (!there || sim_qemu_machine(s->tree.tree, u.rows).empty())) {
            u.machine = qemu_machine(ask.board, why);
            if (u.machine.empty()) return *why = "which of QEMU's machines is the board? \"simulator\": \"qemu:MACHINE\" says it, as " + programs[0] + " -M help names them", false;
            why->clear();
        }
    }
    s->folder = std::make_unique<SimFolder>();
    if (s->folder->path.empty()) return *why = "no folder for the run", false;
    u.tree = &s->tree.tree, u.plan = &s->plan, u.elf = p.path, u.elf_machine = p.elf->machine(), u.wide = p.elf->wide(), u.dir = s->folder->path, u.stop = &p.end;
    s->driver = k->make();
    std::vector<std::string> notes;
    if (!s->driver->start(u, &notes, why)) return false;
    for (const std::string& n : notes) p.say(title + ": " + n);
    s->end.port = loopback_free_port();
    s->name = title, s->title = s->driver->title();
    return s->driver->serve_gdb(s->end.port, why);
}

// The first simulator that is here and has the board.
bool any_simulator(const Program& p, Side* s, std::string* why) {
    std::string all;
    for (const SimKind& k : sim_kinds()) {
        std::string no;
        if (start_simulator(p, std::string(k.can.name), {}, s, &no)) return true;
        if (p.end) return *why = no, false;
        s->driver.reset(), s->setup = {}, s->tree = {}, s->models = {};
        all += (all.empty() ? "" : "; ") + no;
    }
    return *why = all, false;
}

bool open_side(const Program& p, Side* s, std::string* why) {
    const CompareAsk& ask = *p.ask;
    const std::string& spec = s->spec;
    const size_t colon = spec.find(':');
    const std::string first = spec.substr(0, colon), rest = colon == std::string::npos ? std::string() : spec.substr(colon + 1);
    s->name = s->board ? "the board" : "the simulator";
    if (spec.empty()) return any_simulator(p, s, why);
    if (std::ranges::any_of(sim_kinds(), [&](const SimKind& k) { return k.can.name == first; })) return start_simulator(p, first, rest, s, why);
    std::string kind;
    if (first == "gdb") {
        if (!probe_server_named(spec, &kind, &s->end)) return *why = "\"" + spec + "\" is not gdb:HOST:PORT", false;
        s->title = s->name + " at " + s->end.text(), s->theirs = true;
        if (s->board) s->reset = ask.config.reset;
        return true;
    }
    if (spec != "probe") {
        s->kept = under(ask.root, spec);
        return true;
    }
    if (!ask.board.set) return *why = "The board is not known: a run configuration with a \"board\" says how its probe is reached", false;
    const std::string preset = board_preset(ask.board);
    const ProbeServer server = probe_gdb_server(ask.board, preset, loopback_free_port(), &s->reset);
    if (!server.why.empty()) return *why = server.why, false;
    if (!ask.config.reset.empty()) s->reset = ask.config.reset;
    s->end.port = server.port, s->theirs = true;
    s->title = "the board (" + (ask.board.chip.empty() ? std::string() : ask.board.chip + ", ") + (server.tool.empty() ? preset : server.tool) + ")";
    if (server.command.empty()) return true;
    s->folder = std::make_unique<SimFolder>();
    s->log = s->folder->path + "/server.log";
    ProcessSpec run;
    run.argv = {"sh", "-c", server.command}, run.cwd = ask.root;
    run.out = Stdio::kNull, run.err = Stdio::kAppend, run.log = s->log, run.session = true;
    std::string no;
    return process_start(run, &s->server, &no) ? true : (*why = server.tool + ": " + no, false);
}

// ---------------------------------------------------------------- looked at

class Look {
public:
    Look(const Program& p, GdbTarget& t) : p_(p), t_(t), index_(p.svd), facts_(&index_) {
        const std::vector<std::string>& want = p.ask->config.registers;
        core_ = want.empty() || std::ranges::any_of(want, [](const std::string& s) { return s == "core" || s.starts_with("core."); });
        interrupts_ = want.empty() || std::ranges::find(want, std::string("interrupts")) != want.end();
        for (const ChipRule& r : p.own_rules) rules_.push_back(&r);
        for (const ChipRule& r : chip_rules()) rules_.push_back(&r);
    }

    // Everything there is to see at a stop. False: the connection is gone.
    bool all(CompareStop* s, std::string* why) {
        if (core_ && !core(s, why)) return false;
        std::set<u64> used;
        if (interrupts_ && !interrupts(s, &used, why)) return false;
        return registers(s, used, why);
    }

private:
    bool core(CompareStop* s, std::string* why) {
        // (Of a RISC-V core's hundreds of others, those that say what traps it takes.)
        static constexpr std::string_view kSystem[] = {"mstatus", "misa", "mie", "mip", "mtvec", "mepc", "mcause", "mtval", "mideleg", "medeleg", "sstatus", "sie", "sip", "stvec", "sepc", "scause", "stval", "satp"};
        const std::vector<std::string>& want = p_.ask->config.registers;
        for (const GdbReg& r : t_.registers()) {
            if (r.bits > 64 || (r.system && std::ranges::find(kSystem, r.name) == std::end(kSystem))) continue;
            if (!want.empty() && std::ranges::find(want, std::string("core")) == want.end() && std::ranges::find(want, "core." + r.name) == want.end()) continue;
            std::optional<u64> v;
            if (!t_.reg(r, &v, why)) return false;
            s->values.push_back({CompareValue::kCore, r.name, r.bits, v.has_value(), v.value_or(0), 0});
        }
        return true;
    }

    bool fill(const ChipAsk& ask, ChipReads* reads, std::string* why) {
        for (const std::string& n : ask.core_wanted) {
            const GdbReg* const pc = t_.named("pc");
            std::optional<u64> v;
            if (n == kChipWordSize) v = pc ? pc->bits / 8 : 4;
            else if (const GdbReg* r = t_.named(str_lower(n)); r && !t_.reg(*r, &v, why)) return false;
            reads->core[n] = v;
        }
        // (Words next to each other in one read.)
        for (auto it = ask.wanted.begin(); it != ask.wanted.end();) {
            const u64 from = it->address;
            std::vector<ChipWord> run;
            for (; it != ask.wanted.end() && it->address == from + 4 * run.size() && it->pick < 0 && run.size() < 64; ++it) run.push_back(*it);
            if (run.empty()) {  // (one behind a select register: no interrupt controller's here has them)
                reads->words[*it++] = std::nullopt;
                continue;
            }
            std::optional<std::string> bytes;
            if (!t_.read(from, static_cast<u32>(4 * run.size()), &bytes, why)) return false;
            for (size_t i = 0; i < run.size(); ++i) {
                std::optional<std::string> one = bytes ? std::optional(bytes->substr(4 * i, 4)) : std::nullopt;
                if (!bytes && !t_.read(run[i].address, 4, &one, why)) return false;
                reads->words[run[i]] = one ? std::optional(static_cast<u32>(number(*one))) : std::nullopt;
            }
        }
        return true;
    }

    bool interrupts(CompareStop* s, std::set<u64>* used, std::string* why) {
        ChipReads reads;
        ChipIrqs irqs;
        ChipAsk ask;
        for (int round = 0;; ++round) {
            ask = {};
            const std::vector<ChipPlan> plans = chip_plans(rules_, ChipRule::kInterrupts, facts_, reads, &ask);
            if (ask.complete()) {
                if (plans.empty()) return true;  // (no controller blit knows)
                irqs = chip_irqs(plans[0], true, facts_, reads, &ask);
                if (ask.complete()) break;
            }
            if (round > 50) return true;
            if (!fill(ask, &reads, why)) return false;
        }
        s->interrupts = true;
        for (const ChipIrqs::Target& t : irqs.targets) {
            std::string of = t.name;
            std::erase(of, ' ');
            for (const ChipIrq& i : t.irqs) {
                const u64 v = compare_interrupt(i.enabled, i.pending, i.active, i.priority);
                if (!v) continue;
                std::string name = i.name.empty() ? "IRQ" + std::to_string(i.number) : i.name;
                std::erase(name, ' ');  // ("IRQ 8", where the SVD names none)
                s->values.push_back({CompareValue::kInterrupt, (of.empty() ? "" : of + ".") + name, 64, true, v, 0});
            }
        }
        for (const ChipWord& w : ask.used) used->insert(w.address);
        return true;
    }

    bool registers(CompareStop* s, const std::set<u64>& used, std::string* why) {
        if (!chosen_) choose(used);
        std::map<u64, std::string> got[2];
        for (std::map<u64, std::string>& g : got)
            for (const LiveSpan& span : spans_) {
                std::optional<std::string> bytes;
                if (!t_.read(span.addr, span.len, &bytes, why)) return false;
                if (bytes) {
                    g[span.addr] = std::move(*bytes);
                    continue;
                }
                // (One of them cannot be read: the others still can.)
                for (u32 at = 0; at < span.len; at += span.width / 8) {
                    if (!t_.read(span.addr + at, span.width / 8, &bytes, why)) return false;
                    if (bytes) g[span.addr + at] = std::move(*bytes);
                }
            }
        for (const auto& [name, r] : regs_) {
            CompareValue v{CompareValue::kRegister, name, r->size, false, 0, 0};
            u64 again = 0;
            v.read = value(got[0], *r, &v.value) && value(got[1], *r, &again);
            if (v.read) v.moving = v.value ^ again;
            s->values.push_back(std::move(v));
        }
        return true;
    }
    // (The last span at or below it holds it: reg_from wants it at a span's start or in it.)
    bool value(const std::map<u64, std::string>& got, const SvdRegister& r, u64* out) const {
        if (!reg_from(got, r, out)) return false;
        if (!p_.elf->little()) {
            u64 v = 0;
            for (u32 i = 0; i < r.size / 8; ++i) v = v << 8 | (*out >> (8 * i) & 0xff);
            *out = v;
        }
        return true;
    }

    // The registers read at each stop: those asked for whose read changes
    // nothing, but not the interrupt controller's own, which are said as interrupts.
    void choose(const std::set<u64>& used) {
        chosen_ = true;
        std::vector<std::string> want = p_.ask->config.registers;
        for (std::string& w : want) {
            if (const size_t at = w.find('@'); at != std::string::npos) w = w.find('.') < at ? w.substr(0, at) : "own." + w.substr(0, at);
            else if (w == "core" || w == "interrupts" || w.starts_with("core.")) w.clear();
        }
        const SvdPeripheral* controller = nullptr;
        size_t most = 0;
        for (const SvdPeripheral& p : p_.svd->peripherals) {
            const size_t n = static_cast<size_t>(std::ranges::count_if(p.registers, [&](const SvdRegister& r) { return used.contains(r.address); }));
            if (n > most) most = n, controller = &p;
        }
        std::vector<const SvdRegister*> all;
        std::set<u64> seen;
        for (const SvdPeripheral& p : p_.svd->peripherals)
            for (const SvdRegister& r : p.registers) {
                if (!reg_unread(r).empty() || !compare_wanted(want, p.name, r.name) || r.size > 64 || (&p == controller && used.contains(r.address))) continue;
                // (Two names of one register: the first's, but where the second is asked for by name.)
                if (!seen.insert(r.address).second && want.empty()) continue;
                all.push_back(&r), regs_.emplace_back(p.name + "." + r.name, &r);
            }
        std::ranges::sort(all, {}, &SvdRegister::address);
        spans_ = reg_spans(all);
    }
    u64 number(std::string_view bytes) const {
        u64 v = 0;
        for (size_t i = 0; i < bytes.size(); ++i) v |= static_cast<u64>(static_cast<u8>(bytes[p_.elf->little() ? i : bytes.size() - 1 - i])) << (8 * i);
        return v;
    }

    const Program& p_;
    GdbTarget& t_;
    RegIndex index_;
    ChipFacts facts_;
    std::vector<const ChipRule*> rules_;
    bool core_ = true, interrupts_ = true, chosen_ = false;
    std::vector<std::pair<std::string, const SvdRegister*>> regs_;
    std::vector<LiveSpan> spans_;
};

// Whether what is in the board's memory is this program (but for what it writes to itself).
bool holds_program(const Program& p, GdbTarget& t, bool* other, std::string* why) {
    for (const ElfSegment& s : p.elf->segments()) {
        if (s.type != 1 || !s.filesz || (s.paddr == s.vaddr && (s.flags & 2)) || s.offset > p.elf->bytes().size() || s.filesz > p.elf->bytes().size() - s.offset) continue;
        const std::string_view want = p.elf->bytes().substr(s.offset, s.filesz);
        for (size_t at = 0; at < want.size(); at += 4096) {
            if (p.end) return *why = "stopped", false;
            const std::string_view part = want.substr(at, 4096);
            std::optional<std::string> got;
            if (!t.read(s.paddr + at, static_cast<u32>(part.size()), &got, why)) return false;
            if (!got) return *why = "The board's memory at " + hex_u64(s.paddr + at, 8) + ", where the program is to be, cannot be read", *other = true, false;
            if (*got == part) continue;
            const size_t first = static_cast<size_t>(std::ranges::mismatch(*got, part).in2 - part.begin());
            return *why = "The board holds another program than " + std::string(path_base(p.path)) + " (they differ from " + hex_u64(s.paddr + at + first, 8) + " on): flash it first", *other = true, false;
        }
    }
    return true;
}

bool record(const Program& p, Side* s, CompareRecord* out, bool* other, std::string* why) {
    if (!open_side(p, s, why)) return false;
    if (!s->kept.empty()) {
        std::string text;
        if (!fs_read(s->kept, &text, 256u << 20)) return *why = s->kept + " cannot be read (a side is qemu, renode, probe, gdb:HOST:PORT, or the file of a record)", false;
        if (!compare_record_read(text, out, why)) return *why = s->kept + ": " + *why, false;
        const std::string was = ", as it was on " + out->when;
        if (!out->when.empty() && !out->title.ends_with(was)) out->title += was;  // (one kept from a comparison with a record says it already)
        return true;
    }
    out->title = s->title, out->name = s->name, out->program = p.title;
    std::array<char, 32> when{};
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    ::localtime_r(&now, &tm);
    std::strftime(when.data(), when.size(), "%Y-%m-%d %H:%M:%S", &tm);
    out->when = when.data();

    GdbTarget t(s->end, p.elf->machine(), p.elf->wide(), !p.elf->little(), p.code, &p.end);
    const auto gone = [&] {
        if (p.end) *why = "stopped";
        else if (!s->alive()) *why = s->title + " ended" + s->last_words();
        else *why = s->title + ": " + *why + s->last_words();
        return false;
    };
    const u64 until = now_ns() + 30'000'000'000;
    if (!t.connect([&] { return !p.end && s->alive() && now_ns() < until; }, why)) return gone();
    if (!s->reset.empty() && s->reset != "-") {
        std::string said;
        if (!t.monitor(s->reset, &said, why)) return gone();
        for (const std::string_view l : str_split(said, '\n'))
            if (!str_trim(l).empty()) p.say(s->name + ": " + std::string(str_trim(l)));
    } else if (s->theirs) {
        out->notes.emplace_back("not reset, but run on from where it was");
    }
    if (s->theirs && !holds_program(p, t, other, why)) return *other ? false : gone();

    // The points, as many as there is room for at once: the rest as others are done with.
    struct Waits {
        const Point* point;
        u32 came = 0;
        bool set = false, said = false;
    };
    std::vector<Waits> waits;
    for (const Point& k : p.points) waits.push_back({&k});
    const auto place = [&](u64 passing) {
        for (Waits& w : waits) {
            const bool want = w.came < w.point->times;
            bool whole = want;
            for (const u64 at : w.point->at) {
                // (Two points at one place share it.)
                const bool shared = std::ranges::any_of(waits, [&](const Waits& o) { return &o != &w && o.came < o.point->times && std::ranges::find(o.point->at, at) != o.point->at.end(); });
                bool set = false;
                if (!t.breakpoint(at, (want || shared) && at != passing, &set, why)) return false;
                whole = whole && (set || at == passing);
            }
            w.set = whole;
            if (want && !whole && !w.said) {
                w.said = true;
                out->notes.push_back("no room for a breakpoint at " + w.point->name + " beside the others: it is looked for once one of them is done with");
            }
        }
        return true;
    };
    Look look(p, t);
    const GdbReg pc = *t.named("pc");
    const auto open = [&] { return std::ranges::any_of(waits, [](const Waits& w) { return w.came < w.point->times; }); };
    const auto missed = [&](const std::string& reason) {
        for (const Waits& w : waits)
            for (u32 n = w.came; n < w.point->times; ++n) out->missed.push_back({w.point->name, n + 1, reason});
    };
    constexpr u64 kNowhere = ~u64{0};
    u64 at = kNowhere;
    const auto where = [&] {
        std::optional<u64> v;
        if (!t.reg(pc, &v, why)) return false;
        at = v.value_or(kNowhere);
        return true;
    };
    // (A program that already stands on a point, a reset handler's first instruction, has come to it.)
    if (!where() || !place(kNowhere)) return gone();
    for (;;) {
        bool here = false;
        for (Waits& w : waits) {
            if (w.came >= w.point->times || std::ranges::find(w.point->at, at) == w.point->at.end()) continue;
            here = true;
            CompareStop stop;
            stop.point = w.point->name, stop.nth = ++w.came, stop.pc = at, stop.place = p.place(at);
            if (!look.all(&stop, why)) return gone();
            p.say(s->name + ": " + w.point->name + (w.point->times > 1 ? " (" + std::to_string(w.came) + " of " + std::to_string(w.point->times) + ")" : "") + ", " + std::to_string(stop.values.size()) + " values read");
            out->stops.push_back(std::move(stop));
        }
        if (!open()) break;
        if (p.end) return *why = "stopped", false;
        if (here) {
            // Off this place first: one instruction with no breakpoint at it.
            if (!place(at)) return gone();
            const GdbTarget::Ran r = t.step(why);
            if (r == GdbTarget::kEnded) {
                missed("the program ended");
                break;
            }
            if (r != GdbTarget::kStopped || !place(kNowhere)) return gone();
            const u64 was = at;
            if (!where()) return gone();
            if (at != was && std::ranges::any_of(waits, [&](const Waits& w) { return w.came < w.point->times && std::ranges::find(w.point->at, at) != w.point->at.end(); })) continue;
            // (A loop of one instruction comes to itself.)
            if (at == was && std::ranges::any_of(waits, [&](const Waits& w) { return w.came < w.point->times && std::ranges::find(w.point->at, at) != w.point->at.end(); })) continue;
        }
        const GdbTarget::Ran r = t.run(static_cast<int>(p.ask->config.within_ms), why);
        if (r == GdbTarget::kLost) return gone();
        if (p.end) return *why = "stopped", false;
        if (r == GdbTarget::kEnded) {
            missed("the program ended");
            break;
        }
        const std::string late = std::to_string(p.ask->config.within_ms / 1000) + (p.ask->config.within_ms % 1000 ? "." + std::to_string(p.ask->config.within_ms % 1000 / 100) : "") + " s";
        if (r == GdbTarget::kRunning) {
            if (t.interrupt(why) != GdbTarget::kStopped || !where()) return gone();
            missed("not in " + late + "; it was in " + p.where(at));
            break;
        }
        if (!where()) return gone();
        if (std::ranges::none_of(waits, [&](const Waits& w) { return w.came < w.point->times && std::ranges::find(w.point->at, at) != w.point->at.end(); })) {
            missed("it stopped by itself in " + p.where(at) + (t.signal() && t.signal() != 5 ? ", signal " + std::to_string(t.signal()) : ""));
            break;
        }
    }
    return true;
}

}  // namespace

bool compare_uses_probe(const CompareConfig& c) { return c.board == "probe" || c.simulator == "probe"; }

std::string compare_record_path(const std::string& root, bool board) { return root + "/.blit/compare/" + (board ? "board" : "simulator") + ".record"; }

CompareRan compare_run(const CompareAsk& ask, const std::atomic<bool>* stop, const std::function<void(const std::string&)>& say) {
    CompareRan out;
    Program p;
    std::mutex mu;
    p.say = [&](const std::string& s) {
        const std::lock_guard lock(mu);
        say(s);
    };
    if (!open_program(ask, &p, &out.why)) return out;
    out.svd = p.svd;
    std::string why[2];
    bool other[2] = {false, false}, ok[2] = {false, false};
    std::atomic<int> left{2}, first{-1};
    {
        std::vector<std::jthread> sides;
        for (const int i : {0, 1})
            sides.emplace_back([&, i] {
                Side s;
                s.spec = i ? ask.config.board : ask.config.simulator, s.board = i == 1;
                ok[i] = record(p, &s, i ? &out.b : &out.a, &other[i], &why[i]);
                // (One that cannot go on ends the other.)
                if (!ok[i]) {
                    int none = -1;
                    first.compare_exchange_strong(none, i);
                    p.end = true;
                }
                --left;
            });
        while (left) {
            if (stop && *stop) p.end = true;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }
    if (const int i = first; i >= 0) return out.why = stop && *stop ? "stopped" : why[i], out.other_program = other[i], out;
    // (Two of a kind are told apart by their places.)
    if (out.a.name == out.b.name) out.a.name += " (first)", out.b.name += " (second)";
    std::string no;
    const std::string dir = ask.root + "/.blit/compare";
    if (fs_mkdirs(dir, &no) && fs_kind(dir + "/.gitignore") == 0) (void)fs_write(dir + "/.gitignore", "*\n", &no);
    // (A side that was a record is left as it was.)
    const auto keep = [&](const std::string& spec, const CompareRecord& r, bool board) {
        const std::string to = compare_record_path(ask.root, board);
        if (under(ask.root, spec) != to && !fs_write(to, compare_record_text(r), &no)) say(to + ": " + no);
    };
    keep(ask.config.simulator, out.a, false), keep(ask.config.board, out.b, true);
    out.ok = true;
    return out;
}

CompareRan compare_kept(const CompareAsk& ask) {
    CompareRan out;
    auto svd = std::make_shared<Svd>();
    if (!open_chip(ask, svd, &out.why)) return out;
    core_peripherals(svd.get());  // (only their fields' names are wanted here: no harm to another processor's)
    out.svd = std::move(svd);
    for (const bool board : {false, true}) {
        const std::string at = compare_record_path(ask.root, board);
        std::string text;
        if (!fs_read(at, &text, 256u << 20)) return out.why = "Nothing has been compared here yet", out;
        if (!compare_record_read(text, board ? &out.b : &out.a, &out.why)) return out.why = at + ": " + out.why, out;
    }
    out.ok = true;
    return out;
}

// ---------------------------------------------------------------- in a terminal

namespace {

std::atomic<bool> g_stop{false};

constexpr const char* kUsage =
    "blit --board-compare [FILE.json] [--simulator SIDE] [--board SIDE] [--elf FILE] [--svd FILE] [--at POINT]... [--leave-out NAME]... [--keep FILE] [--root DIR]\n"
    "a SIDE is qemu, qemu:MACHINE, renode, renode:FILE, probe, gdb:HOST:PORT or a record's file; a POINT is a function, FILE:LINE or an address";

}  // namespace

int board_compare_main(int argc, char** argv) {
    CompareAsk ask;
    std::string file, keep, why;
    std::vector<std::string> at, leave;
    std::string sim, board, elf, svd;
    const auto fail = [](const std::string& s) { return std::printf("error: %s\n", s.c_str()), 2; };
    for (int i = 2; i < argc; ++i) {
        const std::string a = argv[i];
        if (!a.starts_with("--")) {
            if (!file.empty()) return fail("one file at a time: " + file + " and " + a);
            file = a;
            continue;
        }
        const std::pair<std::string_view, std::string*> kOne[] = {{"--simulator", &sim}, {"--board", &board}, {"--elf", &elf}, {"--svd", &svd}, {"--keep", &keep}, {"--root", &ask.root}};
        const std::pair<std::string_view, std::vector<std::string>*> kMany[] = {{"--at", &at}, {"--leave-out", &leave}};
        const auto one = std::ranges::find(kOne, a, &std::pair<std::string_view, std::string*>::first);
        const auto many = std::ranges::find(kMany, a, &std::pair<std::string_view, std::vector<std::string>*>::first);
        if (one == std::end(kOne) && many == std::end(kMany)) return fail(a + " is not known\n" + kUsage);
        if (++i >= argc) return fail(a + " needs what follows it");
        if (one != std::end(kOne)) *one->second = argv[i];
        else many->second->emplace_back(argv[i]);
    }
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    std::error_code ec;
    const auto whole = [&](const std::string& p) { return p.empty() ? p : std::filesystem::absolute(p, ec).lexically_normal().string(); };
    ask.root = whole(ask.root.empty() ? "." : ask.root);
    while (ask.root.size() > 1 && ask.root.back() == '/') ask.root.pop_back();

    const std::string config = file.empty() ? ask.root + "/" + kCompareConfig : file;
    CompareConfig& c = ask.config;
    if (std::string text; fs_read(config, &text, 1u << 20)) {
        if (!compare_config_read(text, &c, &why)) return std::printf("%s:1:1: error: %s\n", config.c_str(), why.c_str()), 2;
    } else if (!file.empty()) {
        return fail(file + " cannot be read");
    }
    // (What is typed is from here, what the file says from the project's folder.)
    const auto side = [&](const std::string& s) { return s.find(':') == std::string::npos && fs_kind(s) == 1 ? whole(s) : s; };
    if (!sim.empty()) c.simulator = side(sim);
    if (!board.empty()) c.board = side(board);
    if (!elf.empty()) c.program = whole(elf);
    if (!svd.empty()) c.svd = whole(svd);
    if (!at.empty()) c.points = at;
    c.leave_out.insert(c.leave_out.end(), leave.begin(), leave.end());

    std::string problem;
    for (const BuildTask& t : read_run_configs(ask.root, &problem)) {
        const bool this_one = c.board_name.empty() ? t.board.set && !board_simulated(board_preset(t.board)) : t.name == c.board_name;
        if (!this_one) continue;
        ask.board = t.board, ask.elf = !t.board.elf.empty() ? t.board.elf : t.program;
        break;
    }
    std::signal(SIGPIPE, SIG_IGN);
    std::signal(SIGINT, [](int) { g_stop = true; });
    std::signal(SIGTERM, [](int) { g_stop = true; });
    const CompareRan ran = compare_run(ask, &g_stop, [](const std::string& s) { std::printf("%s\n", s.c_str()); });
    if (!ran.ok) return fail(ran.why);
    if (!keep.empty() && !fs_write(keep, compare_record_text(ran.b), &why)) return fail(keep + ": " + why);
    const CompareResult r = compare_records(ran.a, ran.b, c.leave_out, ran.svd.get());
    ChipText text;
    compare_text(&text, r, {});
    std::printf("\n%s", text.text.c_str());
    return r.same() ? 0 : 1;
}

}  // namespace blit

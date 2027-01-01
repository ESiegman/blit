// A board's registers and memory, beside its source:
//
//   - "Show registers in the source": after each line in view that names a
//     register of the chip's (regsource.hpp finds them, by the board's SVD
//     and the project's own macros), its value and the fields that matter;
//     read a few times a second while the board runs, where there is a
//     second way in (OpenOCD's Tcl port, QEMU's monitor), else at each stop.
//     Only the registers named in view are read, each whole and alone, and
//     never one whose read changes it;
//   - "Show why the chip last reset": the register its cause is kept in,
//     decoded by rules that are data (resetcause.hpp, .blit/chip.json);
//   - "Take a memory snapshot": a stretch of the board's memory kept in a
//     file, and "Compare two memory snapshots": two of them, or one and the
//     memory now, byte by byte (memsnap.hpp).
#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <deque>
#include <map>
#include <optional>
#include <set>

#include "amount.hpp"
#include "appregs.hpp"
#include "asm.hpp"
#include "build.hpp"
#include "config.hpp"
#include "cxxtext.hpp"
#include "debugger.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "headermove.hpp"
#include "livewatch.hpp"
#include "memsnap.hpp"
#include "regsource.hpp"
#include "remote.hpp"
#include "resetcause.hpp"
#include "strutil.hpp"
#include "svd.hpp"
#include "textbox.hpp"
#include "vim.hpp"

namespace blit {

std::string compile_database_path(const std::string& file, const std::string& root);  // (appfilecompile.cpp)
RegMacros header_macros(const std::string& path, std::vector<std::string> includes, const std::string& root, std::stop_token stop);  // (appbusregs.cpp's too)

namespace {

constexpr size_t kSnapshotsKept = 50;
const char* const kNoBoard = "No board is being debugged: F5 starts a session on one, \"Attach to the running board\" joins it as it runs";

bool c_family(const std::string& lang) { return lang == "c" || lang == "cpp" || lang == "objc" || lang == "objcpp"; }

// The folders a file's includes are looked for in, by the build's own
// command for it (a header has none: those of every command), and what the
// command defines (-DNAME=VALUE).
std::vector<std::string> folders_of(const std::string& path, const std::string& root, RegMacros* macros) {
    std::vector<std::string> out;
    std::string text, host, there;
    if (const std::string db = compile_database_path(path, root); !db.empty() && fs_read(db, &text, 256u << 20)) {
        const std::string machine = split_remote(db, &host, &there) ? db.substr(0, db.size() - there.size()) : std::string();
        std::vector<CompileCommand> commands = compile_commands_read(text);
        if (const auto own = std::ranges::find_if(commands, [&](const CompileCommand& c) { return path_plain(machine + c.file) == path; }); own != commands.end()) commands = {*own};
        std::string defines;
        for (const CompileCommand& c : commands) {
            for (const std::string& d : include_dirs(c.words, c.dir))
                if (std::string at = path_plain(machine + d); out.size() < 200 && std::ranges::find(out, at) == out.end()) out.push_back(std::move(at));
            for (const std::string& w : c.words)
                if (w.starts_with("-D") && w.size() > 2) {
                    const size_t eq = std::min(w.find('=', 2), w.size());
                    defines += "#define " + w.substr(2, eq - 2) + " " + (eq < w.size() ? w.substr(eq + 1) : "1") + "\n";
                }
        }
        reg_macros(defines, macros);
    }
    // (And where projects keep them, for one with no such command.)
    for (const std::string& base : {parent_of(path), parent_of(parent_of(path)), root})
        for (const char* d : {"", "/include", "/inc", "/Inc", "/src", "/Core/Inc"})
            if (std::string at = base + d; !base.empty() && std::ranges::find(out, at) == out.end()) out.push_back(std::move(at));
    return out;
}

// The macros of the headers a file includes, and of those they include: to
// 8 MB of them (a vendor's device header is one or two).
}  // namespace

RegMacros header_macros(const std::string& path, std::vector<std::string> includes, const std::string& root, std::stop_token stop) {
    RegMacros out;
    const std::vector<std::string> folders = folders_of(path, root, &out);
    std::set<std::string> seen{path};
    std::deque<std::pair<std::string, std::string>> todo;  // (its name, the folder of the file that includes it)
    for (std::string& i : includes) todo.emplace_back(std::move(i), parent_of(path));
    size_t room = 8u << 20, files = is_remote(path) ? 40 : 400;
    while (!todo.empty() && room && files && !stop.stop_requested()) {
        const auto [name, beside] = std::move(todo.front());
        todo.pop_front();
        std::string at = name.starts_with("/") ? name : path_plain(beside + "/" + name);
        for (size_t i = 0; fs_kind(at) != 1; ++i) {
            if (i == folders.size()) {
                at.clear();
                break;
            }
            at = path_plain(folders[i] + "/" + name);
        }
        std::string text;
        if (at.empty() || !seen.insert(at).second || !fs_read(at, &text, room)) continue;
        room -= std::min(room, text.size()), --files;
        std::vector<std::string> more;
        reg_macros(text, &out, &more);
        for (std::string& m : more) todo.emplace_back(std::move(m), parent_of(at));
    }
    return out;
}

namespace {

std::string joined(std::string s) {
    std::ranges::replace(s, '\n', '|');
    return s;
}

}  // namespace

struct RegsFeature::RegsUi {
    std::optional<bool> on;  // (as the command left it; none: the setting's)
    std::unique_ptr<RegIndex> index;  // (the board's registers by name; null: no session, or no SVD)
    bool tried = false;               // (its SVD looked for since the last stop or start)
    std::string why;                  // why there is none
    std::string why_said;             // (a live read's failure, said once)

    // A file's macros: its headers', read once a session, and its own.
    struct Macros {
        bool asked = false;
        RegMacros headers, all;
        u64 doc = 0, rev = ~u64{0};
    };
    std::map<std::string, Macros> macros;
    u64 session = 1;  // (counts the sessions: what a worker brings back late is dropped)

    // The registers' values at the stop the board is at (or was last), and
    // at the one before.
    std::map<u64, std::string> last, before;
    std::set<u64> asked;
    u64 stop = 0, values = 0;
    bool stop_seen = false;  // (one this session)

    // What is drawn in each view of each window.
    struct Drawn {
        u64 doc = 0;
        std::array<u64, 10> key{};
        std::vector<const SvdRegister*> regs;
        struct Note {
            u64 line;
            u32 col;
            std::vector<u32> cells;
            std::string text;  // (the tests': "*" after what changed)
        };
        std::vector<Note> notes;
        std::vector<std::vector<u32>> with;  // (another's note and ours after it)
        std::vector<GridNote> out;
    };
    std::map<std::pair<size_t, u32>, Drawn> views;

    // Why it last reset.
    u64 reset_doc = 0;
    std::vector<ResetRule> rules;
    std::optional<ResetPlan> plan;
    std::string rules_why;
    u64 reset_seen = 0;

    // Two snapshots compared.
    u64 snap_doc = 0;
    MemSnapshot a, b;
    bool with_now = false, whole = false, taking = false;
    MemDiffText shown;
    std::string typed;
};

RegsFeature::RegsFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, DebugAccess& debug, FrameAccess& frame)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), debug_(debug), frame_(frame), ui_(std::make_unique<RegsUi>()) {}
RegsFeature::~RegsFeature() = default;

bool RegsFeature::on() const { return ui_->on.value_or(workspace_.config().debug_registers); }

// ---------------------------------------------------------------- the registers in the source

void RegsFeature::source_toggle() {
    RegsUi& ui = *ui_;
    ui.on = !on();
    debug_.board_regs_on(LiveFor::kSource, *ui.on);
    status_.redraw();
    if (!*ui.on) return status_.notify("Registers are no longer shown in the source");
    const LiveRegs& live = debug_.board_regs();
    if (!live.session) return status_.notify("Registers will be shown after the lines that name them once a board is being debugged (F5)");
    ui.tried = false;
    if (!index_ready()) return status_.notify(ui.why, 1);
    const std::string only = ui.why.empty() ? "" : ". " + ui.why;
    if (debug_.board_stopped()) debug_.debugger_line("set mem inaccessible-by-default off", [](bool, std::string) {});
    if (live.beside()) return status_.notify("Registers are read live through " + live.how + ", after the lines that name them" + only);
    status_.notify("Registers are read at each stop, not live: " + (live.halted.empty() ? live.why_not : live.halted) + only);
}

// The chip's registers known by name: its SVD read (once, until the next stop).
bool RegsFeature::index_ready() {
    RegsUi& ui = *ui_;
    if (!debug_.board_regs().session) return false;
    if (ui.tried) return ui.index != nullptr;
    ui.tried = true, ui.why.clear();
    std::shared_ptr<const Svd> svd = debug_.board_svd(&ui.why);
    if (svd && ui.index && &ui.index->svd() == svd.get()) return true;
    ui.views.clear();  // (their registers were the last SVD's)
    ui.plan.reset();
    ui.index = svd ? std::make_unique<RegIndex>(std::move(svd)) : nullptr;
    return ui.index != nullptr;
}

void RegsFeature::stopped(bool stopped) {
    RegsUi& ui = *ui_;
    ui.tried = false, ui.stop_seen = stopped;
    ++ui.stop, ++ui.values;
    ui.asked.clear();
    if (!stopped) {
        // (The session ended: the next may have another chip, and another build.)
        ui.last.clear(), ui.before.clear(), ui.macros.clear(), ui.why_said.clear();
        ++ui.session;
        ui.plan.reset(), ui.index.reset();
        ui.views.clear();
        debug_.board_regs_want(LiveFor::kSource, {});
        return;
    }
    ui.before = std::exchange(ui.last, {});
    if (on() || panels_.tab_open(ui.reset_doc)) debug_.debugger_line("set mem inaccessible-by-default off", [](bool, std::string) {});
    if (panels_.tab_open(ui.snap_doc) && ui.with_now && !ui.taking) {
        snapshot_read(ui.b.name, ui.b.addr, ui.b.bytes.size(), [this](MemSnapshot s) {
            ui_->b = std::move(s);
            compare_fill(panels_.tab_cursor_line(ui_->snap_doc));
        });
    }
}

// The registers not read yet at this stop, read: each once.
void RegsFeature::need(const std::vector<const SvdRegister*>& regs) {
    RegsUi& ui = *ui_;
    if (!debug_.board_stopped()) return;
    std::vector<const SvdRegister*> todo;
    for (const SvdRegister* r : regs)
        if (u64 v; reg_unread(*r).empty() && !reg_from(ui.last, *r, &v) && ui.asked.insert(r->address).second) todo.push_back(r);
    for (const LiveSpan& s : reg_spans(todo))
        debug_.read_memory(s.addr, s.len, [this, stop = ui.stop, len = s.len, addr = s.addr](std::string bytes, u64) {
            if (ui_->stop != stop || bytes.size() < len) return;
            ui_->last[addr] = std::move(bytes);
            ++ui_->values;
            status_.redraw();
        });
}

// The macros a file's lines may use: its own, and its headers', which are
// read on a worker, once a session (there soon after the first asking).
const RegMacros& RegsFeature::macros_of(const Doc& d) {
    const std::string path = full_path(d.ed.path);
    RegsUi::Macros& m = ui_->macros[path];
    if (m.asked && m.doc == d.id && m.rev == d.ed.revision()) return m.all;
    std::vector<std::string> includes;
    m.all = m.headers;
    m.doc = d.id, m.rev = d.ed.revision();
    reg_macros(d.ed.buf.text(0, std::min<u64>(d.ed.buf.size(), 4u << 20)), &m.all, &includes);
    if (std::exchange(m.asked, true) || includes.empty()) return m.all;
    tasks_.job([this, path, includes = std::move(includes), root = workspace_.build_root(), session = ui_->session](std::stop_token stop) -> std::function<void()> {
        RegMacros got = header_macros(path, includes, root, stop);
        return [this, path, session, got = std::move(got)]() mutable {
            if (ui_->session != session) return;
            RegsUi::Macros& mine = ui_->macros[path];
            mine.headers = std::move(got), mine.rev = ~u64{0};
            ++ui_->values;
            status_.redraw();
        };
    });
    return m.all;
}

bool RegsFeature::register_at(const Doc& d, u64 line, size_t at, std::string* periph, std::string* reg) {
    const std::string lang = docs_.doc_language(d);
    if (d.ed.path.empty() || (!c_family(lang) && lang != "rust") || !index_ready()) return false;
    const u64 start = d.ed.buf.line_start(line);
    for (const RegUse& u : ui_->index->find(d.ed.buf.text(start, std::min<u64>(d.ed.line_end(line) - start, 2000)), lang == "rust" ? RegMacros() : macros_of(d), lang))
        if (at >= u.begin && at < u.end) return *periph = u.peripheral->name, *reg = u.reg->name, true;
    return false;
}

// The registers read while the board runs: those named in view, and the
// reset cause's while its tab is on show.
void RegsFeature::want() {
    RegsUi& ui = *ui_;
    std::vector<const SvdRegister*> regs;
    if (ui.index && on())
        for (const auto& [view, d] : ui.views)
            for (const SvdRegister* r : d.regs)
                if (panels_.on_show(d.doc) && reg_unread(*r).empty()) regs.push_back(r);
    if (ui.plan && panels_.tab_open(ui.reset_doc) && panels_.on_show(ui.reset_doc))
        for (const SvdRegister& r : ui.plan->registers) regs.push_back(&r);
    debug_.board_regs_want(LiveFor::kSource, reg_spans(regs));
}

void RegsFeature::marks(FrameDesc& fd, size_t window) {
    RegsUi& ui = *ui_;
    const LiveRegs& live = debug_.board_regs();
    if (!live.session) return;
    // (The headers in front read ahead, for the hover too.)
    if (const Doc* d = docs_.front_doc(); d && !d->ed.path.empty() && !d->term && !d->hex && c_family(docs_.doc_language(*d))) macros_of(*d);
    if (on() && index_ready()) {
        // (Not of a session just starting, whose server may not be up yet.)
        if (live.running && ui.stop_seen && live.halted.empty() && !live.why.empty() && live.why != ui.why_said) {
            ui.why_said = live.why;
            status_.notify("Not every register in view could be read while the board runs: " + live.why, 1);
        }
        // Where a register's value comes from: read just now, or at the last stop.
        enum From : u8 { kNow, kThen, kNone };
        const std::map<u64, std::string>& was = live.running ? ui.last : ui.before;
        const auto value_of = [&](const SvdRegister& r, u64* v) {
            if (live.running && live.beside() && reg_from(live.bytes, r, v)) return kNow;
            if (reg_from(ui.last, r, v)) return live.running ? kThen : kNow;
            return kNone;
        };
        Font& font = frame_.font();
        for (u32 vi = 0; vi < kMaxViews; ++vi) {
            RegsUi::Drawn& drawn = ui.views[{window, vi}];
            GridSpec* const g = vi < fd.view_count ? &fd.views[vi].grid : nullptr;
            Doc* const d = g ? docs_.find_doc(g->doc) : nullptr;
            const std::string lang = d && !d->ed.path.empty() && !d->term && !d->hex ? docs_.doc_language(*d) : std::string();
            if (!c_family(lang) && lang != "rust") {
                drawn = {};
                continue;
            }
            const Highlights& hl = d->syntax.highlights();
            const std::array<u64, 10> key = {d->id, d->ed.revision(), g->top_line, g->bottom(), hl.size(), hl.base, ui.values, live.gen, live.running, font.generation()};
            if (key != drawn.key) {
                static const RegMacros kNoMacros;
                const RegMacros& macros = lang == "rust" ? kNoMacros : macros_of(*d);
                drawn.key = key, drawn.doc = d->id;
                drawn.regs.clear(), drawn.notes.clear();
                const std::vector<std::string>& names = d->syntax.style_names();
                const auto quiet = [&](u64 pos) {  // (in a comment, or a string)
                    if (hl.empty() || pos < hl.base || pos >= hl.end) return false;
                    const size_t k = hl.upper(pos);
                    const u8 st = k ? hl.style[k - 1] : 0;
                    return st < names.size() && (names[st].starts_with("comment") || names[st].starts_with("string"));
                };
                std::vector<std::vector<RegUse>> found;
                const u64 end = std::min<u64>(g->bottom(), d->ed.buf.line_count());
                for (u64 line = g->top_line; line < end; ++line) {
                    const u64 start = d->ed.buf.line_start(line);
                    std::vector<RegUse> uses = ui.index->find(d->ed.buf.text(start, std::min<u64>(d->ed.line_end(line) - start, 2000)), macros, lang);
                    std::erase_if(uses, [&](const RegUse& u) { return quiet(start + u.begin); });
                    for (const RegUse& u : uses) drawn.regs.push_back(u.reg);
                    if (uses.empty()) continue;
                    // The note: each register's words, its value's source said where it is not now.
                    struct Words {
                        std::string text;
                        Ink ink;
                    };
                    std::vector<Words> pieces{{"\xE2\x97\x8F ", ink::kAccent}};
                    const TabLooks looks = panels_.tab_looks();
                    for (size_t i = 0; i < uses.size(); ++i) {
                        const RegUse& u = uses[i];
                        const bool full = uses.size() > 1;
                        if (i) pieces.push_back({"   ", ink::kMuted});
                        if (const std::string no = reg_unread(*u.reg); !no.empty()) {
                            pieces.push_back({reg_name(u, full) + ": " + no, ink::kMuted});
                            continue;
                        }
                        u64 v = 0, past = 0;
                        const From from = value_of(*u.reg, &v);
                        if (from == kNone) {
                            pieces.push_back({reg_name(u, full) + (live.running && !live.beside() ? " (read at the next stop)" : " = \xE2\x80\xA6"), ink::kMuted});
                            continue;
                        }
                        const bool known = from == kNow && reg_from(was, *u.reg, &past);
                        for (const RegWord& w : reg_words(u, v, known ? &past : nullptr, full))
                            pieces.push_back({w.text, w.kind == RegWord::kChanged ? ink::kAccentStrong : w.kind == RegWord::kValue ? value_ink_in_editor(looks, "0") : ink::kMuted});
                        if (from == kThen) pieces.push_back({" (at the last stop)", ink::kMuted});
                    }
                    RegsUi::Drawn::Note note{line, d->ed.col_between(start, d->ed.line_end(line)) + 3, {}, {}};
                    u32 wide = 0, at = 0;
                    for (const Words& p : pieces) wide += width_of(p.text), note.text += p.text + (p.ink.ink == ink::kAccentStrong.ink && p.ink.style == ink::kAccentStrong.style ? "*" : "");
                    TextBox box;
                    box.resize(std::min<u32>(wide, 200), 1);
                    for (const Words& p : pieces) at = box.put(font, 0, at, p.text, p.ink.ink, p.ink.style);
                    note.cells = std::move(box.cells);
                    drawn.notes.push_back(std::move(note));
                }
            }
            need(drawn.regs);
            if (drawn.notes.empty()) continue;
            // (A line with a note already, its variables' values: ours after it.)
            drawn.out.assign(g->notes.begin(), g->notes.end());
            drawn.with.clear();
            drawn.with.reserve(drawn.notes.size());
            for (const RegsUi::Drawn::Note& n : drawn.notes) {
                const auto there = std::ranges::find_if(drawn.out, [&](const GridNote& o) { return o.line == n.line && o.row < 0 && o.cells; });
                if (there == drawn.out.end()) {
                    drawn.out.push_back({n.line, n.col, n.cells.data(), static_cast<u32>(n.cells.size())});
                    continue;
                }
                std::vector<u32>& both = drawn.with.emplace_back(there->cells, there->cells + there->count);
                both.resize(both.size() + 3);
                both.insert(both.end(), n.cells.begin(), n.cells.end());
                there->cells = both.data(), there->count = static_cast<u32>(both.size());
            }
            g->notes = drawn.out;
        }
    } else {
        ui.views.clear();
    }
    want();
}

// ---------------------------------------------------------------- why it last reset

void RegsFeature::reset_plan_make() {
    RegsUi& ui = *ui_;
    ui.plan.reset();
    ui.rules.clear(), ui.rules_why.clear();
    // (The project's own rules first: a chip blit does not know, or one it reads wrongly.)
    const std::string root = workspace_.build_root();
    if (std::string text; !root.empty() && fs_read(root + "/.blit/chip.json", &text, 1u << 20) && !reset_rules_read(text, &ui.rules, &ui.rules_why)) ui.rules.clear();
    if (!ui.rules.empty()) {
        ui.plan = reset_plan(ui.rules, ui.index.get());
        if (ui.plan->rule) return;
    }
    ui.plan = reset_plan(reset_rules(), ui.index.get());
}

void RegsFeature::reset_show() {
    RegsUi& ui = *ui_;
    panels_.view_open(&ui.reset_doc, "Reset cause");
    if (debug_.board_stopped()) debug_.debugger_line("set mem inaccessible-by-default off", [](bool, std::string) {});
    ui.tried = false, ui.plan.reset(), ui.reset_seen = 0;
    tick();
}

// (Once a turn of the loop: the tab filled again when what it shows was
// read anew, by a stop or while the board runs.)
void RegsFeature::tick() {
    RegsUi& ui = *ui_;
    if (!ui.reset_doc || !panels_.tab_open(ui.reset_doc)) return;
    const LiveRegs& live = debug_.board_regs();
    if (live.session && !ui.plan) index_ready(), reset_plan_make();
    if (ui.plan && ui.plan->rule) {
        std::vector<const SvdRegister*> regs;
        for (const SvdRegister& r : ui.plan->registers) regs.push_back(&r);
        need(regs);
    }
    const u64 seen = 1 + (ui.values * 1000003 + live.gen) * 4 + live.session * 2u + live.running;
    if (std::exchange(ui.reset_seen, seen) != seen) reset_fill();
}

void RegsFeature::reset_fill() {
    RegsUi& ui = *ui_;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    const auto line = [&](const std::string& s, u8 st = 0) {
        if (!text.empty()) text += '\n';
        off.push_back(static_cast<u32>(text.size())), style.push_back(st);
        text += s;
    };
    const LiveRegs& live = debug_.board_regs();
    if (!live.session) {
        line("Why the chip last reset");
        line(kNoBoard, 4);
    } else if (!ui.plan || !ui.plan->rule) {
        line("This chip's reset cause is not known to blit");
        if (!ui.why.empty()) line(ui.why, 4);
        if (!ui.rules_why.empty()) line(".blit/chip.json: " + ui.rules_why, 3);
        line("");
        line("Which register keeps it and what its bits mean can be told in .blit/chip.json,", 4);
        line("the project's own: docs/embedded.md, \"Why it last reset\", has the form.", 4);
    } else {
        // (Each register from where it is newest.)
        std::map<u64, std::string> got = ui.last;
        const bool now = live.running && live.beside() && std::ranges::all_of(ui.plan->registers, [&](const SvdRegister& r) { u64 v; return reg_from(live.bytes, r, &v); });
        if (now) got = live.bytes;
        const bool read = std::ranges::any_of(ui.plan->registers, [&](const SvdRegister& r) { u64 v; return reg_from(got, r, &v); });
        if (!read) {
            line(live.running && !live.beside() ? "Why the chip last reset is read when it stops: pause it" : "Reading why the chip last reset\xE2\x80\xA6");
            if (live.running && !live.why.empty()) line(live.why, 4);
        } else {
            const ResetReport said = reset_report(*ui.plan, got);
            line(said.headline);
            line(ui.plan->rule->name + (now ? ", read live through " + live.how : live.running ? ", as it was at the last stop" : ", read at this stop"), 4);
            line("");
            for (const ResetLine& l : said.lines) line(l.text, l.style);
        }
        if (!ui.rules_why.empty()) line(""), line(".blit/chip.json: " + ui.rules_why, 3);
        line("");
        line("Starting to debug resets the board too, which leaves a cause of its own beside the first:", 4);
        line("\"Attach to the running board\" joins it as it is.", 4);
    }
    panels_.view_fill(ui.reset_doc, std::move(text), std::move(off), std::move(style), std::max<i64>(0, panels_.tab_cursor_line(ui.reset_doc)), 0);
}

// ---------------------------------------------------------------- snapshots of memory

void RegsFeature::snapshot_take() {
    if (!debug_.board_regs().session) return status_.notify(kNoBoard, 1);
    if (!debug_.board_stopped()) return status_.notify("A snapshot is taken while the board is stopped: pause it first", 1);
    status_.ask("Snapshot of (an address or an expression, and its length: rx_buf, or 0x20000000, 4K)", ui_->typed, [this](const std::string& typed) {
        std::string expr, why;
        u64 len = 0;
        if (!memsnap_ask(typed, &expr, &len, &why)) return status_.refuse("No snapshot: " + why);
        ui_->typed = typed;
        const AskRefuse refuse = status_.ask_again();
        const auto take = [this, expr, refuse](u64 addr, u64 n) {
            if (!n) return refuse("No snapshot: how long? \"" + expr + ", 256\"");
            if (n > kMemSnapMost) return refuse("No snapshot: " + expr + " is over 16 MB");
            snapshot_read(expr, addr, n, [this](MemSnapshot s) { snapshot_keep(s); }, refuse);
        };
        char* end = nullptr;
        if (const u64 at = std::strtoull(expr.c_str(), &end, 0); std::isdigit(static_cast<unsigned char>(expr[0])) && !*end) return take(at, len);
        // Where it is: the object's address ("&x": the value itself), else its value; its size where none was typed.
        const bool of = expr[0] == '&';
        const std::string object = of ? expr.substr(1) : expr;
        debug_.debugger_line("print/x &(" + object + ")", [this, take, refuse, len, object, expr](bool, std::string said) {
            u64 addr = 0;
            const bool lvalue = memsnap_number(said, &addr);
            const std::string next = lvalue ? "print/x sizeof(" + object + ")" : "print/x " + expr;
            debug_.debugger_line(next, [take, refuse, len, lvalue, addr, expr](bool ok, std::string answer) {
                u64 v = 0;
                if (!memsnap_number(answer, &v)) return refuse("No snapshot: " + (ok ? expr + " is not at an address" : answer));
                take(lvalue ? addr : v, len ? len : lvalue ? v : 0);
            });
        });
    });
}

// A stretch of memory read whole, unless a register whose read changes it is
// in it (`refuse`: the question it was typed in, to say so there).
void RegsFeature::snapshot_read(const std::string& name, u64 addr, u64 len, std::function<void(MemSnapshot)> then, AskRefuse refuse) {
    if (!refuse) refuse = [this](const std::string& why) { status_.notify(why, 1); };
    RegsUi& ui = *ui_;
    if (ui.taking) return status_.notify("A snapshot is being taken already", 1);
    if (index_ready())
        for (const SvdPeripheral& p : ui.index->svd().peripherals)
            for (const SvdRegister& r : p.registers)
                if (r.read_clears && r.address < addr + len && r.address + r.size / 8 > addr)
                    return refuse("No snapshot: reading " + p.name + "." + r.name + " changes it, and it is in there");
    ui.taking = true;
    debug_.debugger_line("set mem inaccessible-by-default off", [](bool, std::string) {});
    if (len > 1u << 20) status_.notify("Reading " + size_text(len) + "\xE2\x80\xA6");
    debug_.read_memory(addr, len, [this, name, addr, len, refuse, then = std::move(then)](std::string bytes, u64) {
        ui_->taking = false;
        status_.unnotify("Reading " + size_text(len) + "\xE2\x80\xA6");
        if (bytes.empty()) return refuse("No snapshot: the memory of " + name + " could not be read");
        if (bytes.size() < len) status_.notify("Only the first " + std::to_string(bytes.size()) + " of " + std::to_string(len) + " bytes of " + name + " could be read", 1);
        char when[32];
        const std::time_t now = std::time(nullptr);
        std::strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", std::localtime(&now));
        then({name, when, addr, std::move(bytes)});
    });
}

void RegsFeature::snapshot_keep(const MemSnapshot& s) {
    std::string slug, why;
    // (Named by when it is, to the millisecond: they are listed in that order.)
    const auto now = std::chrono::system_clock::now();
    const std::time_t seconds = std::chrono::system_clock::to_time_t(now);
    char stamp[32];
    const size_t n = std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", std::localtime(&seconds));
    std::snprintf(stamp + n, sizeof stamp - n, "-%03d", static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000));
    for (const char c : s.name)
        if (slug.size() < 40) slug += std::isalnum(static_cast<unsigned char>(c)) || c == '_' ? c : '-';
    const std::string dir = project_state(workspace_.build_root(), "snapshots");
    const std::string path = dir + "/" + stamp + "-" + slug + ".mem";
    if (!fs_mkdirs(dir, &why) || !fs_write(path, memsnap_text(s), &why)) return status_.notify("The snapshot could not be kept: " + why, 2);
    status_.notify("Kept: " + memsnap_words(s) + " (\"Compare two memory snapshots\xE2\x80\xA6\")");
    // (The oldest go: a snapshot is of a session's use, and may be of megabytes.)
    if (is_remote(dir)) return;
    std::vector<std::string> names;
    for (const FsEntry& e : fs_list(dir))
        if (!e.dir && e.name.ends_with(".mem")) names.push_back(e.name);
    std::ranges::sort(names);
    for (size_t i = 0; i + kSnapshotsKept < names.size(); ++i) ::unlink((dir + "/" + names[i]).c_str());
}

void RegsFeature::snapshot_compare() {
    const std::string dir = project_state(workspace_.build_root(), "snapshots");
    tasks_.job([this, dir](std::stop_token stop) -> std::function<void()> {
        std::vector<std::string> names;
        for (const FsEntry& e : fs_list(dir))
            if (!e.dir && e.name.ends_with(".mem")) names.push_back(e.name);
        std::ranges::sort(names, std::greater());
        std::vector<std::string> paths, words;
        for (const std::string& n : names) {
            std::string start, why;
            MemSnapshot s;
            u64 length = 0;
            if (!fs_read_range(dir + "/" + n, 0, 4096, 1u << 20, &start, &why, stop) || !memsnap_head(start, &s, &length)) continue;
            paths.push_back(dir + "/" + n), words.push_back(memsnap_words(s, length));
        }
        return [this, paths = std::move(paths), words = std::move(words)] {
            const bool now = debug_.board_stopped();
            if (paths.empty() || (paths.size() == 1 && !now))
                return status_.notify(paths.empty() ? "No memory snapshot is kept for this project: \"Take a memory snapshot\xE2\x80\xA6\" makes one" : "Only one snapshot is kept: take another, or stop the board to compare it with its memory now", 1);
            const auto load = [this](const std::string& path, std::function<void(MemSnapshot)> then) {
                std::string text;
                MemSnapshot s;
                if (!fs_read(path, &text, kMemSnapMost + 8192) || !memsnap_read(text, &s)) return status_.notify("The snapshot could not be read: " + path, 1);
                then(std::move(s));
            };
            status_.choose("Compare which snapshot (the earlier one)", words, [this, paths, words, now, load](int i) {
                if (i < 0) return;
                std::vector<std::string> with = words, from = paths;
                with.erase(with.begin() + i), from.erase(from.begin() + i);
                if (now) with.insert(with.begin(), "The memory now, read again at each stop"), from.insert(from.begin(), std::string());
                status_.choose("With which", with, [this, load, first = paths[static_cast<size_t>(i)], from](int k) {
                    if (k < 0) return;
                    load(first, [&](MemSnapshot a) {
                        const std::string& second = from[static_cast<size_t>(k)];
                        if (second.empty()) return compare_with(std::move(a));
                        load(second, [&](MemSnapshot b) {
                            RegsUi& ui = *ui_;
                            ui.a = std::move(a), ui.b = std::move(b), ui.with_now = false, ui.whole = false;
                            panels_.view_open(&ui.snap_doc, "Memory compared");
                            compare_fill(-1);
                        });
                    });
                });
            });
        };
    });
}

// A snapshot and the board's memory now.
void RegsFeature::compare_with(MemSnapshot older) {
    const std::string name = older.name;
    const u64 addr = older.addr, len = older.bytes.size();
    snapshot_read(name, addr, len, [this, a = std::move(older)](MemSnapshot b) mutable {
        RegsUi& ui = *ui_;
        ui.a = std::move(a), ui.b = std::move(b), ui.with_now = true, ui.whole = false;
        panels_.view_open(&ui.snap_doc, "Memory compared");
        compare_fill(-1);
    });
}

// The tab filled; its cursor on `line` (-1: the first that differs).
void RegsFeature::compare_fill(i64 line) {
    RegsUi& ui = *ui_;
    if (!panels_.tab_open(ui.snap_doc)) return;
    ui.shown = mem_diff_text(ui.a, ui.b, mem_diff(ui.a, ui.b), ui.whole);
    if (line < 0) line = ui.shown.differing.empty() ? 0 : ui.shown.differing.front();
    panels_.view_fill(ui.snap_doc, ui.shown.text, ui.shown.off, ui.shown.style, std::min<i64>(line, static_cast<i64>(ui.shown.addrs.size()) - 1), 0);
}

bool RegsFeature::key(const SDL_KeyboardEvent& k) {
    RegsUi& ui = *ui_;
    if (!ui.snap_doc || !panels_.tab_in_front(ui.snap_doc)) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI) || !panels_.view_keys()) return false;
    const i64 at = panels_.tab_cursor_line(ui.snap_doc);
    if (k.key == SDLK_A && !(k.mod & SDL_KMOD_SHIFT)) {
        // (All the rows, or only those about what differs: the cursor stays at its address.)
        panels_.key_taken();
        const u64 addr = at >= 0 && static_cast<size_t>(at) < ui.shown.addrs.size() ? ui.shown.addrs[static_cast<size_t>(at)] : ~u64{0};
        ui.whole = !ui.whole;
        compare_fill(at);
        if (const auto same = std::ranges::find(ui.shown.addrs, addr); addr != ~u64{0} && same != ui.shown.addrs.end()) compare_fill(same - ui.shown.addrs.begin());
        return true;
    }
    if (k.key != SDLK_N) return false;
    panels_.key_taken();
    if (ui.shown.differing.empty()) return status_.notify("Nothing differs"), true;
    // (To the next row that differs, round from the last to the first; N: the one before.)
    const std::vector<u32>& rows = ui.shown.differing;
    const bool back = k.mod & SDL_KMOD_SHIFT;
    auto to = back ? std::ranges::lower_bound(rows, at, {}, [](u32 r) { return static_cast<i64>(r); }) : std::ranges::upper_bound(rows, at, {}, [](u32 r) { return static_cast<i64>(r); });
    if (back) to = to == rows.begin() ? rows.end() - 1 : to - 1;
    else if (to == rows.end()) to = rows.begin();
    compare_fill(*to);
    return true;
}

std::string RegsFeature::dump(const std::string& what) {
    RegsUi& ui = *ui_;
    if (what == "regs") {
        std::string out;
        for (const RegsUi::Drawn::Note& n : ui.views[{0, 0}].notes) out += (out.empty() ? "" : " | ") + std::to_string(n.line + 1) + ": " + n.text;
        return out.empty() ? "no registers shown" : out;
    }
    const u64 id = what == "reset" ? ui.reset_doc : ui.snap_doc;
    return id && panels_.tab_open(id) ? joined(panels_.tab_text(id)) : "no such tab";
}

}  // namespace blit

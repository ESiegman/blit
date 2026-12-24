#include "boardsim.hpp"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <unistd.h>

#include "boarddebug.hpp"
#include "dtfind.hpp"
#include "elf.hpp"
#include "fsio.hpp"
#include "strutil.hpp"

namespace blit {

const std::vector<SimKind>& sim_kinds() {
    static const std::vector<SimKind> k = {
        {{.name = "renode", .title = "Renode", .parts = true, .registers = true, .bus_faults = true}, sim_renode, [](int, bool) { return std::vector<std::string>{"renode"}; }, "https://github.com/renode/renode/releases"},
        {{.name = "qemu", .title = "QEMU"}, sim_qemu, qemu_programs, "QEMU's packages (qemu-system-arm, qemu-system-riscv; brew install qemu)"},
    };
    return k;
}

bool board_sim_args(const std::vector<std::string>& args, BoardSimAsk* ask, std::string* why) {
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (!a.starts_with("--")) {
            if (!ask->script.empty()) return *why = "one script at a time: " + ask->script + " and " + a, false;
            ask->script = a;
            continue;
        }
        const std::pair<std::string_view, std::string*> kOne[] = {{"--elf", &ask->elf}, {"--machine", &ask->machine}, {"--root", &ask->root}, {"--write-board", &ask->repl}};
        const auto one = std::ranges::find(kOne, a, &std::pair<std::string_view, std::string*>::first);
        if (one == std::end(kOne) && a != "--with" && a != "--board") return *why = a + " is not known: --with, --elf, --board, --machine, --root and --write-board are", false;
        if (++i >= args.size()) return *why = a + " needs what follows it", false;
        if (one != std::end(kOne)) *one->second = args[i];
        else if (a == "--with") ask->with.push_back(args[i]);
        else ask->board.push_back(args[i]);
    }
    if (ask->script.empty() && ask->repl.empty()) return *why = "a script is needed: blit --board-sim SCRIPT", false;
    for (const std::string& w : ask->with)
        if (std::ranges::none_of(sim_kinds(), [&](const SimKind& k) { return k.can.name == w; })) return *why = "no simulator is called " + w + ": renode and qemu are", false;
    return true;
}

std::vector<std::string> board_sim_argv(const BoardSimAsk& ask) {
    std::vector<std::string> a{"--board-sim"};
    if (!ask.script.empty()) a.push_back(ask.script);
    for (const std::string& w : ask.with) a.insert(a.end(), {"--with", w});
    for (const auto& [name, v] : {std::pair{"--elf", &ask.elf}, {"--machine", &ask.machine}, {"--root", &ask.root}, {"--write-board", &ask.repl}})
        if (!v->empty()) a.insert(a.end(), {name, *v});
    for (const std::string& b : ask.board) a.insert(a.end(), {"--board", b});
    return a;
}

void sim_script_names(SimScript* s) {
    const auto known = [](const std::string& name) { return std::ranges::any_of(sim_kinds(), [&](const SimKind& k) { return k.can.name == name; }); };
    for (const std::string& n : s->run_on)
        if (!known(n)) s->problems.push_back({0, "run on: no simulator is called " + n + ": renode and qemu are"});
    for (const BoardStep& st : s->steps)
        if (!st.only.empty() && !known(st.only)) s->problems.push_back({st.line, "no simulator is called " + st.only + ": renode and qemu are"});
    std::ranges::stable_sort(s->problems, {}, &SimProblem::line);
}

bool sim_rows(const std::string& root, SimModels* own, std::vector<const SimModels*>* rows, std::string* why) {
    bool ok = true;
    if (std::string text; !root.empty() && fs_read(root + "/.blit/simboard.json", &text, 1u << 20)) ok = sim_models_read(text, own, why);
    *rows = {own, &sim_models()};
    return ok;
}

namespace {

std::atomic<bool> g_stop{false};

std::string whole(const std::string& path, const std::string& dir) {
    std::filesystem::path p = path;
    std::error_code ec;
    if (p.is_relative()) p = std::filesystem::path(dir) / p;
    const std::filesystem::path real = std::filesystem::weakly_canonical(p, ec);
    return ec ? p.string() : real.string();
}

struct RunFolder {
    std::string path;
    RunFolder() {
        const char* tmp = std::getenv("TMPDIR");
        std::string p = std::string(tmp && *tmp ? tmp : "/tmp");
        while (p.size() > 1 && p.back() == '/') p.pop_back();
        // (A Unix socket's path has room for about a hundred characters.)
        if (p.size() > 70) p = "/tmp";
        p += "/blit-sim-XXXXXX";
        if (::mkdtemp(p.data())) path = p;
    }
    RunFolder(const RunFolder&) = delete;
    RunFolder& operator=(const RunFolder&) = delete;
    ~RunFolder() {
        std::error_code ec;
        if (!path.empty()) std::filesystem::remove_all(path, ec);
    }
};

struct Project {
    BoardSimAsk ask;
    SimScript script;
    DtLoaded dt;
    SimModels own;
    std::vector<const SimModels*> rows;
    std::string elf;
    std::shared_ptr<const Elf> program;
};

void complain(const std::string& file, u32 line, const std::string& what) { std::printf("%s:%u:1: error: %s\n", file.c_str(), std::max(line, 1u), what.c_str()); }

// The devicetree: what is asked for, else what the script says, else the
// project's own first.
bool load_board(Project* p, const std::string& script_dir, std::string* made) {
    const bool asked = !p->ask.board.empty();
    const std::vector<std::string>& said = asked ? p->ask.board : p->script.board;
    DtSource s;
    std::string why;
    std::vector<std::string> files;
    for (const std::string& f : said) files.push_back(whole(f, asked ? "." : script_dir));
    if (files.empty() || fs_kind(files[0]) == 2) {
        const std::vector<DtSource> all = dt_sources({files.empty() ? p->ask.root : files[0], {}}, {}, &why);
        if (all.empty()) return std::printf("error: %s; a script says its own with \"board FILE.dts\"\n", why.c_str()), false;
        s = all.front();
    } else {
        s = dt_source_of(files[0]);
        s.files = files;
        s.blob = files[0].ends_with(".dtb");
    }
    *made = s.made;
    p->dt = dt_load(s, {});
    if (!p->dt.ok) return std::printf("error: %s: %s\n", s.name.c_str(), p->dt.why.c_str()), false;
    for (const DtProblem& d : p->dt.tree.problems)
        if (d.at.there()) std::printf("%s:%u:1: warning: %s\n", p->dt.tree.files[static_cast<size_t>(d.at.file)].c_str(), d.at.line, d.message.c_str());
    return true;
}

// One script on one simulator: 0 it passed, 1 it did not, 2 it could not run.
int run_on(const Project& p, const SimKind& kind, SimPlan plan) {
    const RunFolder folder;
    if (folder.path.empty()) return std::printf("error: no folder for the run: %s\n", std::strerror(errno)), 2;
    const SimPlan planned = plan;
    SimSetup setup{.tree = &p.dt.tree, .rows = p.rows, .plan = &planned, .elf = p.elf, .elf_machine = p.program->machine(), .wide = p.program->wide(), .loaded = {},
                   .machine = p.ask.machine.empty() ? p.script.machine : p.ask.machine, .dir = folder.path, .stop = &g_stop};
    const u64 began = now_ns();
    const std::unique_ptr<BoardDriver> driver = kind.make();
    std::vector<std::string> notes;
    std::string why;
    const bool started = driver->start(setup, &notes, &why);
    if (started) std::printf("%s: %s\n", driver->title().c_str(), p.elf.c_str());
    for (const std::string& n : notes) std::printf("note: %s\n", n.c_str());
    if (!started) return std::printf("error: %s\n", why.c_str()), 2;
    BoardRun run(std::move(plan));
    bool failed = false;
    const auto say = [&] {
        for (const BoardRun::Said& s : run.said()) {
            char at[32];
            std::snprintf(at, sizeof at, "%9.3f s  ", static_cast<double>(s.at) / 1e9);
            if (s.kind == BoardRun::Said::kFirmware) std::printf("%s| %s\n", at, s.text.c_str());
            else if (s.kind == BoardRun::Said::kBad) complain(p.ask.script, s.line, s.text), failed = true;
            else std::printf("%s%s:%u: %s\n", at, p.ask.script.c_str(), s.line, s.text.c_str());
        }
        std::fflush(stdout);
    };
    run.start(0);
    // (The last step's actions are done too, though nothing runs after them.)
    for (bool ok = true;;) {
        for (const SimAction& a : run.actions()) {
            std::string said;
            if (!driver->act(a, &said, &why)) {
                say();
                complain(p.ask.script, a.line, why);
                ok = false, failed = true;
                break;
            }
            if (!said.empty()) std::printf("%s\n", said.c_str());
        }
        if (!ok || run.over()) break;
        SimHeard heard;
        if (!driver->run(run.next(), &heard, &why)) ok = false, run.stop(why, driver->now());
        if (g_stop) run.stop("stopped", driver->now());
        for (const auto& [port, bytes] : heard) run.heard(port, bytes, driver->now());
        run.look(driver->now());
        say();
        if (!ok) break;
    }
    std::printf("%s on %s: %.3f s of the board's time, %.1f s here\n", failed || !run.passed() ? "FAILED" : "Passed", driver->title().c_str(), static_cast<double>(driver->now()) / 1e9,
                static_cast<double>(now_ns() - began) / 1e9);
    return failed || !run.passed() ? 1 : 0;
}

bool installed(const std::string& program) {
    const char* const path = std::getenv("PATH");
    return std::ranges::any_of(str_split(path ? path : "", ':'), [&](std::string_view d) {
        const std::string at = std::string(d) + "/" + program;
        std::error_code ec;
        return !d.empty() && std::filesystem::is_regular_file(at, ec) && ::access(at.c_str(), X_OK) == 0;
    });
}

}  // namespace

int board_sim_main(int argc, char** argv) {
    Project p;
    std::string why;
    if (!board_sim_args(std::vector<std::string>(argv + std::min(argc, 2), argv + argc), &p.ask, &why)) return std::fprintf(stderr, "blit --board-sim: %s\n", why.c_str()), 2;
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    if (p.ask.root.empty()) p.ask.root = whole(".", ".");
    while (p.ask.root.size() > 1 && p.ask.root.back() == '/') p.ask.root.pop_back();

    std::string dir = ".";
    if (!p.ask.script.empty()) {
        std::string text;
        if (!fs_read(p.ask.script, &text)) return std::printf("error: %s cannot be read\n", p.ask.script.c_str()), 2;
        p.script = sim_script_read(text);
        sim_script_names(&p.script);
        dir = parent_of(whole(p.ask.script, "."));
    }
    for (const SimProblem& e : p.script.problems) complain(p.ask.script, e.line, e.message);
    if (!p.script.problems.empty()) return 2;
    if (!sim_rows(p.ask.root, &p.own, &p.rows, &why)) return std::printf("%s/.blit/simboard.json:1:1: error: %s\n", p.ask.root.c_str(), why.c_str()), 2;
    std::string made;
    if (!load_board(&p, dir, &made)) return 2;
    const SimBoard board = sim_board(p.dt.tree, p.rows, {});

    if (!p.ask.repl.empty()) {
        if (!board.why.empty()) return std::printf("error: %s\n", board.why.c_str()), 2;
        if (!fs_mkdirs(parent_of(whole(p.ask.repl, ".")), &why) || !fs_write(p.ask.repl, board.repl, &why)) return std::printf("error: %s: %s\n", p.ask.repl.c_str(), why.c_str()), 2;
        std::printf("%s: %zu devices and %zu memories of %s\n", p.ask.repl.c_str(), board.parts.size(), board.memories.size(), board.title.c_str());
        for (const std::string& m : board.missing) std::printf("no model: %s\n", m.c_str());
        for (const std::string& n : board.notes) std::printf("note: %s\n", n.c_str());
        if (p.ask.script.empty()) return 0;
    }

    p.elf = !p.ask.elf.empty() ? whole(p.ask.elf, ".") : !p.script.program.empty() ? whole(p.script.program, dir) : made.empty() ? std::string() : parent_of(made) + "/zephyr.elf";
    if (p.elf.empty()) return std::printf("error: which program? The script says it (\"program build/app.elf\"), or --elf\n"), 2;
    if (!(p.program = Elf::read_file(p.elf, &why))) return std::printf("error: %s: %s\n", p.elf.c_str(), why.c_str()), 2;

    // The simulators asked for; with none said, the first that is here and can do it all.
    const std::vector<std::string>& named = !p.ask.with.empty() ? p.ask.with : p.script.run_on;
    SimLook look;
    look.symbol = [&](const std::string& name) -> std::optional<u64> {
        const auto it = std::ranges::find(p.program->symbols(), std::string_view(name), &ElfSymbol::name);
        return it == p.program->symbols().end() || it->type == 2 ? std::nullopt : std::optional(it->value);
    };
    look.read = [&](const std::string& path, std::string* text, std::string* w) {
        if (fs_read(whole(path, dir), text)) return true;
        return *w = "it cannot be read", false;
    };
    std::signal(SIGPIPE, SIG_IGN);  // (a simulator that has ended: the write says so)
    std::signal(SIGINT, [](int) { g_stop = true; });
    std::signal(SIGTERM, [](int) { g_stop = true; });
    int result = 0;
    size_t ran = 0;
    std::vector<std::string> cannot;
    for (const SimKind& k : sim_kinds()) {
        if (!named.empty() && std::ranges::find(named, k.can.name) == named.end()) continue;
        const std::vector<std::string> programs = k.programs(p.program->machine(), p.program->wide());
        const bool here = std::ranges::any_of(programs, installed);
        const std::string title(k.can.title);
        std::string no = programs.empty() ? title + " runs no " + p.program->machine_name() + " program"
                         : !here          ? title + " is not here (" + programs[0] + "): " + k.from + ", on the PATH"
                                          : std::string();
        std::vector<SimProblem> problems;
        SimPlan plan;
        if (no.empty() && k.can.parts && !board.why.empty()) no = title + ": " + board.why;
        if (no.empty()) {
            plan = sim_plan(p.script, p.dt.tree, p.rows, board, k.can, look);
            problems = plan.problems;
        }
        if (!no.empty() || !problems.empty()) {
            // (With none named, another one may do.)
            if (named.empty()) {
                if (!no.empty()) cannot.push_back("note: " + no);
                for (const SimProblem& e : problems) cannot.push_back(p.ask.script + ":" + std::to_string(std::max(e.line, 1u)) + ":1: error: on " + title + ": " + e.message);
                continue;
            }
            if (!no.empty()) std::printf("error: %s\n", no.c_str());
            for (const SimProblem& e : problems) complain(p.ask.script, e.line, "on " + title + ": " + e.message);
            result = std::max(result, 2);
            continue;
        }
        if (ran++) std::printf("\n");
        result = std::max(result, run_on(p, k, std::move(plan)));
        if (named.empty() || g_stop) break;
    }
    if (!ran) {
        for (const std::string& c : cannot) std::printf("%s\n", c.c_str());
        if (named.empty()) std::printf("error: no simulator here can run this\n");
        return 2;
    }
    return result;
}

}  // namespace blit

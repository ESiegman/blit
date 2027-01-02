// Building: the side panel's Build tab lists what the working folder can
// be built with (CMake, make, Cargo, npm ... found by build.cpp, and what
// init.lua adds with blit.build.add), and the Run button at the window's
// top right runs the task chosen in an output terminal below the text
// (Cmd+Shift+B). The folder is looked at on a thread of its own: on
// another machine each file read is a round trip.
//
// The splits, the editor and the frame are the app's (appbuild.cpp); what
// the build asks of the rest of blit is Builds::Host (builds.hpp).
#include "builds.hpp"
#include "cargo.hpp"
#include "cleanenv.hpp"
#include "hwtools.hpp"

#include <SDL3/SDL.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <csignal>
#include <cstdio>
#include <functional>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <optional>
#include <span>
#include <thread>
#include <unordered_map>

#include "amount.hpp"
#include "paths.hpp"
#include "strutil.hpp"
#include "json.hpp"
#include "shell.hpp"
#include "artifactsync.hpp"
#include "boarddebug.hpp"
#include "boardfind.hpp"
#include "buildread.hpp"
#include "buildtargets.hpp"
#include "cmakeproj.hpp"
#include "threadstart.hpp"
#include "trust.hpp"
#include "projenv.hpp"
#include "vscode.hpp"
#include "crashscan.hpp"
#include "editor.hpp"
#include "flash.hpp"
#include "font.hpp"
#include "fsio.hpp"
#include "asicflow.hpp"
#include "fpgaresults.hpp"
#include "grid.hpp"
#include "keymods.hpp"
#include "look.hpp"
#include "loosefile.hpp"
#include "commonregex.hpp"
#include "missing.hpp"
#include "notify.hpp"
#include "paintnote.hpp"
#include "remote.hpp"
#include "windowshost.hpp"
#include "render.hpp"
#include "runningjobs.hpp"
#include "serial.hpp"
#include "serialtab.hpp"
#include "servicewait.hpp"
#include "simrun.hpp"
#include "taskplan.hpp"
#include "taskwatch.hpp"
#include "termtabs.hpp"
#include "textbox.hpp"
#include "utf8.hpp"
#include "wake.hpp"

extern char** environ;  // (macOS declares it nowhere)

namespace blit {

namespace {

std::string trimmed(std::string_view s) { return std::string(str_trim(s, kSpace)); }

void wake() {
    post_wake(Wake::kBuild);
}

std::string task_key(const BuildTask& t) { return t.system + "\t" + t.name; }

// Whether a task builds the project: the Build tab's Build, or make's make
// (not a Run, nor autotools' Configure). A preset's or another folder's
// build is named "Build (debug)", "Build (build-asan)": a build all the
// same. Not one that is a simulation: an HDL folder's make that runs its
// testbench, whose traced run is no build of what Record or Debug runs, as
// the Tests tab leaves it out too (apptest.cpp).
bool builds_project(const BuildTask& b) {
    return !b.config && b.action.empty() && b.kind != "simulation" && (b.name == "Build" || b.name.starts_with("Build (") || (b.system == "Make" && b.name == "make"));
}

// A row that is picked: lit as selected while the panel has the keyboard,
// in the quieter tone of the mouse's while it does not.
void light_row(TextBox& box, u32 row, bool focused) {
    if (focused) return box.select_row(row);
    if (row >= box.rows) return;
    for (u32 c = 0; c < box.cols; ++c) box.cells[static_cast<size_t>(row) * box.cols + c] |= kCellHover;
}

// Text in lines of at most `cols` columns, broken between words.
std::vector<std::string> wrapped(std::string_view text, u32 cols) {
    std::vector<std::string> out(1);
    while (!text.empty()) {
        const size_t space = text.find(' ');
        const std::string_view word = text.substr(0, space);
        text = space == std::string_view::npos ? std::string_view{} : text.substr(space + 1);
        if (!out.back().empty() && width_of(out.back()) + 1 + width_of(word) > cols) out.emplace_back();
        if (!out.back().empty()) out.back() += ' ';
        out.back() += fit_text(word, cols);
    }
    return out;
}

// A time as a clock says it: "0:07", "12:34", "1:02:03".
// How a run that failed ended, for its heading: "exit 2"; a signal's
// ending (a shell's 128 + its number, 139) named, "SIGSEGV".
std::string ended_words(int status) {
    static constexpr struct {
        int sig;
        const char* name;
    } kSignals[] = {{SIGHUP, "SIGHUP"},   {SIGINT, "SIGINT"},   {SIGQUIT, "SIGQUIT"}, {SIGILL, "SIGILL"},   {SIGTRAP, "SIGTRAP"},
                    {SIGABRT, "SIGABRT"}, {SIGBUS, "SIGBUS"},   {SIGFPE, "SIGFPE"},   {SIGKILL, "SIGKILL"}, {SIGSEGV, "SIGSEGV"},
                    {SIGPIPE, "SIGPIPE"}, {SIGALRM, "SIGALRM"}, {SIGTERM, "SIGTERM"}, {SIGSYS, "SIGSYS"},   {SIGXCPU, "SIGXCPU"}};
    if (status > 128 && status < 160)
        for (const auto& s : kSignals)
            if (s.sig == status - 128) {
                const bool crash = s.sig == SIGSEGV || s.sig == SIGBUS || s.sig == SIGILL || s.sig == SIGFPE || s.sig == SIGABRT || s.sig == SIGTRAP || s.sig == SIGSYS;
                return std::string(crash ? "crashed: " : "ended by ") + s.name;
            }
    return "exit " + std::to_string(status);
}

// A program file here that is an ELF for another machine than this one
// (firmware for a Cortex-M or a RISC-V core; any ELF on a Mac): that
// machine's name, which it cannot run as; "" when it is not one, or is
// this machine's.
std::string foreign_elf(const std::string& path) {
    if (path.empty() || is_remote(path)) return {};
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return {};
    unsigned char h[20] = {};
    const size_t got = std::fread(h, 1, sizeof h, f);
    std::fclose(f);
    if (got < sizeof h || h[0] != 0x7f || h[1] != 'E' || h[2] != 'L' || h[3] != 'F') return {};
    const unsigned machine = h[5] == 2 ? (h[18] << 8 | h[19]) : (h[19] << 8 | h[18]);
#if defined(__APPLE__)
    constexpr unsigned kHere = ~0u;  // (a Mac runs no ELF)
#elif defined(__x86_64__)
    constexpr unsigned kHere = 62;
#elif defined(__aarch64__)
    constexpr unsigned kHere = 183;
#else
    constexpr unsigned kHere = ~0u;
#endif
    if (machine == kHere) return {};
    switch (machine) {
        case 3: return "x86";
        case 8: return "MIPS";
        case 40: return "ARM";
        case 62: return "x86-64";
        case 94: return "Xtensa";
        case 183: return "AArch64";
        case 243: return "RISC-V";
        default: return "machine " + std::to_string(machine);
    }
}

// The program the folder's build made, for Debug and Profile when nothing
// says what to run: the newest file under its build folders (build*,
// cmake-build-*, builddir, out, Cargo's target) that this machine can run (an executable
// Mach-O or ELF of its own; no library, and not a test's by its name),
// three folders in at most. "" when there is none.
std::string built_program(const std::string& root, const std::stop_token& stop = {}) {
    if (root.empty() || is_remote(root)) return {};
    auto runnable = [](const std::string& path, const struct stat& st) {
        if (!S_ISREG(st.st_mode) || !(st.st_mode & S_IXUSR) || st.st_size < 64) return false;
        std::FILE* f = std::fopen(path.c_str(), "rb");
        if (!f) return false;
        unsigned char h[20] = {};
        const size_t got = std::fread(h, 1, sizeof h, f);
        std::fclose(f);
        if (got < sizeof h) return false;
        const u32 magic = static_cast<u32>(h[0]) | static_cast<u32>(h[1]) << 8 | static_cast<u32>(h[2]) << 16 | static_cast<u32>(h[3]) << 24;
        if (magic == 0xfeedfacfu || magic == 0xfeedfaceu) return (static_cast<u32>(h[12]) | static_cast<u32>(h[13]) << 8) == 2;  // (MH_EXECUTE, not a dylib or bundle)
        if (h[0] == 0x7f && h[1] == 'E' && h[2] == 'L' && h[3] == 'F') {
            const unsigned type = h[5] == 2 ? (h[16] << 8 | h[17]) : (h[17] << 8 | h[16]);
            // (ET_EXEC, or ET_DYN that is a PIE: a library has no PT_INTERP, too much to read here; .so by its name is left out below.)
            return (type == 2 || type == 3) && foreign_elf(path).empty();
        }
        return false;
    };
    // (A test's by a word of its name: test or tests on its own, between
    // _ - . or at a capital (app_tests, unit-test, FooTest), or at its
    // start; not a program whose name only ends so, as latest or rwtest.)
    auto test_like = [](const std::string& name) {
        std::string n = name;
        for (char& c : n) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (n.starts_with("test") || n.find(".so") != std::string::npos || n.ends_with(".dylib") || n == "a.out") return true;
        for (size_t at = 0; at < name.size();) {
            size_t end = at + 1;
            while (end < name.size() && name[end] != '_' && name[end] != '-' && name[end] != '.' &&
                   !(std::isupper(static_cast<unsigned char>(name[end])) && std::islower(static_cast<unsigned char>(name[end - 1]))))
                ++end;
            const std::string_view word = std::string_view(n).substr(at, end - at);
            if (word == "test" || word == "tests" || word == "unittest" || word == "unittests") return true;
            at = end < name.size() && (name[end] == '_' || name[end] == '-' || name[end] == '.') ? end + 1 : end;
        }
        return false;
    };
    auto skipped = [](const std::string& n) {
        return n.starts_with('.') || n == "CMakeFiles" || n == "_deps" || n == "vcpkg_installed" || n == "Testing" || n == "meson-private" || n == "meson-info" ||
               n == "meson-logs" || n.ends_with(".dSYM") || n.ends_with(".app") || n == "tests" || n == "test";
    };
    std::string best;
    i64 newest = 0;
    std::function<void(const std::string&, int)> walk = [&](const std::string& dir, int depth) {
        for (const FsEntry& e : fs_list(dir)) {
            if (stop.stop_requested()) return;
            if (skipped(e.name)) continue;
            const std::string path = dir + "/" + e.name;
            if (e.dir) {
                if (depth > 0) walk(path, depth - 1);
                continue;
            }
            struct stat st {};
            if (test_like(e.name) || ::stat(path.c_str(), &st) != 0) continue;
            const i64 at = static_cast<i64>(st.st_mtime);
            if (at > newest && runnable(path, st)) newest = at, best = path;
        }
    };
    walk(root, 0);  // (a Makefile's cc -o app: beside the sources, its folders not walked)
    for (const FsEntry& e : fs_list(root))
        if (e.dir && (e.name.starts_with("build") || e.name.starts_with("cmake-build-") || e.name == "builddir" || e.name == "out")) walk(root + "/" + e.name, 3);
    if (fs_kind(root + "/Cargo.toml") == 1) walk(cargo_target_dir(root), 1);  // (Cargo's: debug/ and release/, not the dependencies and build scripts under them)
    return best;
}

std::string clock_text(u64 ns) {
    const u64 s = ns / 1'000'000'000ull;
    char out[32];
    if (s >= 3600) std::snprintf(out, sizeof out, "%llu:%02llu:%02llu", static_cast<unsigned long long>(s / 3600), static_cast<unsigned long long>(s / 60 % 60), static_cast<unsigned long long>(s % 60));
    else std::snprintf(out, sizeof out, "%llu:%02llu", static_cast<unsigned long long>(s / 60), static_cast<unsigned long long>(s % 60));
    return out;
}

// A CMake build into the folder Run takes its programs from when no
// configuration is chosen and there are no presets ("build",
// cmake_run_build): blit's file-API query left there first, so that the
// configure answers it and Run has a row for each executable; a folder
// configured before the query was there is configured again first.
std::string cmake_asked(const std::string& root, const std::string& cmd) {
    if (root.empty() || is_remote(root) || !cmake_active(root).empty()) return cmd;
    if (cmd.find("cmake --build build") == std::string::npos && cmd.find("-B build") == std::string::npos) return cmd;
    if (fs_kind(root + "/CMakeLists.txt") != 1 || fs_kind(root + "/CMakePresets.json") == 1 || fs_kind(root + "/CMakeUserPresets.json") == 1) return cmd;
    const std::string dir = root + "/build";
    std::string why;
    if (!cmake_query(dir, &why)) return cmd;
    CmakeModel m;
    if (fs_kind(dir + "/CMakeCache.txt") == 1 && !cmake_read(dir, &m, &why) && !cmd.starts_with("cmake -S . -B build")) return "cmake -S . -B build && " + cmd;
    return cmd;
}

constexpr u64 kAskAfterNs = 10'000'000'000ull;  // (a long task that has run this long is asked about before it is ended)

}  // namespace

std::string built_firmware(const std::string& root) {
    std::string elf;
    if (root.empty() || is_remote(root)) return elf;
    i64 newest = 0;
    for (const FsEntry& e : fs_list(root)) {
        if (!e.dir || !(e.name.starts_with("build") || e.name.starts_with("cmake-build") || e.name == "out" || e.name == "Debug" || e.name == "Release" || e.name == "target" || e.name == "Objects" ||
                        e.name == ".pio" || e.name == ".build"))
            continue;
        for (std::string& p : built_under(root + "/" + e.name, {".elf", ".axf"}, 4, 200)) {
            const i64 when = file_stamp(p);
            if (when <= newest) break;  // (newest first: none after it is newer)
            if (foreign_elf(p).empty()) continue;
            newest = when, elf = std::move(p);
            break;
        }
    }
    return elf;
}

struct Builds::State {
    std::vector<BuildTask> tasks;
    std::string root;          // the folder they were found in
    bool looked = false;       // tasks are root's (else: look, when the window is free to)
    u64 installs = 0;          // installed_generation when they were looked at
    bool again = false;        // what it builds with may have changed while it was being looked at: looked at again
    std::string current;       // the task the Run button runs (task_key)
    bool current_auto = false; // current was blit's default, not chosen: chosen again as the tasks change (a CMake build's Run rows)
    std::string current_lost;  // the one it ran before a task file that was not JSON hid it: chosen again once it is back
    // The task each folder had chosen (and whether blit chose it), taken
    // back when the build comes back to that folder (several in a session).
    struct Chosen {
        std::string current;
        bool current_auto = false;
    };
    std::unordered_map<std::string, Chosen> chosen_in;
    std::string taken;         // the run configuration Debug and Profile last took (and its command)
    // The program the build made (built_program), looked for again once the folder or its runs change.
    std::string program, program_for;
    u64 overs = 0;  // (build_overs)
    u64 program_gen = 0, ended = 0, program_at = 0;  // (ended: runs that have ended; program_at: when it was looked for)
    // The worker looking at a folder, and what it found.
    struct Found {
        std::string root;
        std::vector<FsEntry> files;
        std::vector<BuildTask> tasks;
        RunEnvironments environments;  // (run.json's)
        std::string problem;  // what is wrong with .blit/run.json, if anything
        SyncRules sync;
    };
    std::mutex mu;
    std::optional<Found> found;  // (mu)
    bool looking = false;
    std::vector<std::function<void()>> when_ready;  // (build_when_ready)
    std::string python_waits;  // the task run once the project's Python is known (its key)
    std::string looking_at;
    SyncRules sync;  // root's .blit/sync.toml, for a folder on another machine
    // The output terminal of the last run.
    u64 doc = 0;
    std::string dir;  // the folder it ran in (on another machine: ssh://host/...)
    bool running = false;
    int last_status = -1;
    std::string last_missing;  // (its program was not there: said, "cmake is not installed on this Mac")
    std::string last_name;
    std::string last_key;  // the task it ran (task_key), when it was one of the tab's
    // The terminal the runs that are no long task's share: each one there
    // ends the one before (a long task's has a tab of its own).
    u64 term = 0;
    // What holds problems in the Problems tab, under a heading of its own: a
    // run, or a file read for them (build_read). Its place among the others
    // (a run again takes the place of the one it replaced), the group of each
    // of its files (BuildProblem::group), and how many of each kind it has.
    struct Held {
        u64 order = 0;
        std::unordered_map<std::string, u32> files;
        u32 errors = 0, warnings = 0;
    };
    // The runs whose tabs are open: each one's task (task_key; empty: no
    // task's, as the tests' run), what it is, how it went, and its problems.
    struct Run : Held {
        u64 doc = 0;
        std::string key, name, kind, cmd;
        std::string line;  // (what its terminal ran, where that is not cmd: BuildRunOver)
        std::string dir;  // (where it ran)
        bool lasting = false, running = true, stopped = false;
        int status = -1;
        std::string missing;  // (as last_missing)
        u64 started_ns = 0, ended_ns = 0;
        i64 started_at = 0;  // (the clock's time, in seconds: for the files it wrote)
        bool timing = false;  // its output gave an FPGA's timing (nextpnr's, Vivado's): what it came to is read as it ends
        u32 hidden = 0;       // its problems the project's rules hid (appfpgamsg.cpp)
        u32 tests_failed = 0;  // its output's tests that failed (CTest's, a framework's), and the first of them
        std::string first_failed;
        // A service's (BuildTask::service): waited for until it answers (then
        // no more: `wait` let go of), as `ready_text` says.
        bool service = false, ready = false;
        std::shared_ptr<ServiceWait> wait;
        std::shared_ptr<Regex> prints;
        std::string ready_text, trouble;  // (trouble: why it cannot be asked)
        // One in a clean environment (cleanenv.hpp): the copy it ran in, and
        // what the shell had that it had not.
        std::string clean_copy, clean_cwd;
        std::vector<std::string> clean_left;
    };
    std::vector<Run> runs;
    Run* run_of(u64 id) {
        for (Run& r : runs)
            if (r.doc == id && id) return &r;
        return nullptr;
    }
    const Run* running_of(const std::string& key) const {  // (a task's run that is going)
        for (const Run& r : runs)
            if (r.running && r.key == key) return &r;
        return nullptr;
    }
    const Run* run_of(u64 id) const { return const_cast<State*>(this)->run_of(id); }
    // The serial tabs that have crashed (their dumps decoded: appterm.cpp),
    // each under its tab's title, while the tab is open.
    struct Port : Held {
        u64 doc = 0;
        std::string title;
    };
    std::vector<Port> ports;
    Port* port_of(u64 id) {
        for (Port& p : ports)
            if (p.doc == id && id) return &p;
        return nullptr;
    }
    // The long run whose time is on show (the last run, if it is one; else
    // the one that has run longest), and its seconds as last drawn.
    const Run* ticking() const {
        if (const Run* r = run_of(doc); r && r->lasting && r->running) return r;
        const Run* oldest = nullptr;
        for (const Run& r : runs)
            if (r.lasting && r.running && (!oldest || r.started_ns < oldest->started_ns)) oldest = &r;
        return oldest;
    }
    i64 clock_shown = -1;
#if BLIT_DEV
    std::vector<std::string> drawn_rows;  // (tests) each task's row as the Build tab last drew it: its name, then its words
    std::vector<std::string> drawn_shown;  // (and its words as they fitted)
    std::string drawn_heading;  // (tests) the line above the rows as last drawn: the folder's
#endif
    // What the open runs' output said was wrong, and a file read's: each
    // run's together, in their order; in a run, a file's together, the files
    // in the order they came. Each group's run's order (by
    // BuildProblem::group; kGone once its run has gone), the last order
    // given, and the order a run that is replacing another takes. The one
    // F8 last went to.
    std::vector<BuildProblem> problems;
    std::vector<u64> group_order;
    static constexpr u64 kGone = ~0ull;
    u64 orders = 0, take_order = 0;
    u32 seq = 0;
    i64 at = -1;
    bool before(u32 a, u32 b) const {  // (group a's problems come before group b's)
        const u64 x = group_order[a], y = group_order[b];
        return x != y ? x < y : a < b;
    }
    void take(Held& h, std::vector<BuildProblem>& come, u32* errors, u32* warnings);
    // A task run again: its last run's warnings with a file (an error's
    // file is compiled again, or the run fails), kept until
    // this run ends, then put back for each file it did not compile again
    // (an up-to-date step leaves a file's warnings standing).
    std::vector<BuildProblem> carry;
    u64 carry_doc = 0;
    bool drop(Held& h, u32* errors, u32* warnings);
    // How a run is going, for its heading ("running…", "failed (exit 2)"); and
    // what to say of one that failed with no error in its output ("make
    // failed with exit code 2: no problem found in its output"; "" when not so).
    static std::string state_of(const Run& r);
    static std::string failure_of(const Run& r);
    // A simulation that said errors ($error, an ERROR: line, xsim's licence
    // failing) but exited 0, as Icarus does after $error and $finish: failed,
    // not done (its compile's errors end it with an exit code of their own).
    static bool sim_failed(const Run& r) { return r.kind == "simulation" && r.status == 0 && !r.running && !r.stopped && r.errors > 0; }
    static std::string sim_failed_words(u32 errors) { return "failed: " + std::to_string(errors) + (errors == 1 ? " error" : " errors") + " in its output"; }
    // The Problems tab's groups (build_groups), as last made, and when.
    std::vector<BuildGroup> group_list;
    u64 groups_gen = 0;
    // What a task's run came to (its tests' count, sizes, timing: its
    // output's, buildtests.cpp), in words for its row and the Run button;
    // each task's sizes as its last run that gave them had them, and those
    // this run's are set against (kept for the session, not across).
    std::string summary;
    std::unordered_map<std::string, std::vector<BuildScan::SizeUsed>> sizes;
    std::vector<BuildScan::SizeUsed> sizes_before;
    // How far an engine the run drives has got (flashing, an FPGA's load:
    // buildprogress.cpp), for the Run button and the task's row while it
    // runs; what it came to goes before the outcome's words (said) in the
    // summary.
    BuildScan::Progress progress;
    BuildSteps steps;  // how far the run has got by its own count (Ninja's [n/m]: ninjaprogress.hpp), for the Run button and the status bar
    std::string said;
    bool unrun = false;  // the last "run" ran nothing: its summary says why (a flash whose image is unchanged: build_note)
    // A file read for problems (build_read), on a thread of its own, and
    // what it gave; the file the problems are from, once taken, and them.
    struct Read {
        std::string path, kind, why;  // (why: it could not be read)
        bool ok = false;
        std::vector<BuildProblem> found;
    };
    std::optional<Read> read;  // (mu)
    bool reading = false;
    std::string read_from;
    Held held_read;
    // Those problems in an open file's text, by its document: each a line
    // (from 0) and the bytes of it underlined, made once when they come
    // (not each frame), moved as lines are put in or taken out above them,
    // and dropped when their own line is changed (what the build said of
    // it no longer stands).
    struct Mark {
        u64 line = 0;
        u32 c0 = 0, c1 = 0;  // bytes into the line
        u32 len = 0;         // the line's bytes when the mark was made
        u32 group = 0;       // its problem's (it goes when that run's problems do)
        u8 severity = 1;
        std::string message;  // (its first line)
    };
    struct Marks final : EditListener {
        std::vector<Mark> marks;  // by line
        u64 gen = 0;              // c_.prob_gen when made
        u32 next_seq = 0;         // the problems after those taken
        bool listening = false;
        void on_edit(const TextEdit& e) override;
    };
    std::unordered_map<u64, std::unique_ptr<Marks>> marks;
    // The underlines and the cursor line's words, as last worked out, and what for.
    std::vector<GridDeco> decos, decos_all;
    std::vector<u32> note_cells;
    GridNote note;
    std::string note_text;
    bool noted = false;
    u64 deco_key[9] = {};
    // CMake's build type and target, chosen in the Build tab (empty: the
    // project's own, and all), put into its tasks as they run.
    std::string cmake_type, cmake_target, cmake_options;
    std::string meson_type, meson_target;  // (and Meson's: its types and names are not CMake's)
    std::string cmake_for;  // (the project they were read for, from where they are kept)
    // run.json's environments, and the one chosen in the Build tab (empty:
    // none), laid over each run configuration's own variables.
    RunEnvironments environments;
    std::string environment;
    // The build folder's targets, listed on a thread of its own (on another
    // machine the listing is a round trip), and what it found.
    struct Listed {
        bool ran = false;  // (else: CMake listed none)
        std::string missing;  // (none, as cmake is not installed there: said)
        std::vector<std::string> targets;
        bool meson = false;  // (Meson's, not CMake's)
    };
    std::optional<Listed> listed;  // (mu)
    // The targets a file is built into, looked for so (build_of_file).
    struct Owners {
        std::string root, key, file, by;  // (key: the task that builds; by: the source the file is taken with, targets_of_file's)
        std::vector<BuildTarget> targets;
        std::string why;  // (they are not known)
    };
    std::optional<Owners> owners;  // (mu)
    std::optional<Owners> owned;   // (the same, taken: build_of_file_take's)
    bool owning = false;
    // A task's choices, printed by a command (BuildTask::choices_from).
    struct Choices {
        std::string root, key, why;  // (why: it could not list them)
        std::vector<std::string> list;
    };
    std::optional<Choices> choices;  // (mu)
    bool choosing = false;
    std::function<void(const std::string& cmd)> choose_go;  // (what the one chosen is for)
    bool listing = false;
    bool said_no_notifier = false;  // (that the system could not be told how a run went: said once)
    // The Build tab: a row for each system and for each task, and the one chosen.
    struct Row {
        int task = -1;  // -1: a system's heading; kTypeRow, kTargetRow: CMake's build type and target
        std::string text;
        u32 count = 0;  // a heading's: its tasks
    };
    std::vector<Row> rows;
    std::vector<BuildJobRow> jobs;  // (the batch jobs its rows are, as last drawn)
    const BuildJobRow* job_chosen() const;  // (the row chosen's; null: it is no job's)
    u32 sel = 0, top = 0;
    u32 body = 0;  // the rows of tasks the tab last had room for
    // The Run button, where it was drawn, and what its cells were made from.
    TextBox box;
    u64 drawn = 0;
    int reserve = 0;  // its width and margin: the top right tab bar ends before it
    int bx0 = 0, by0 = 0, bx1 = 0, by1 = 0;
    // A build run first (build_first): what waits for it, and how it went
    // once it has ended (taken on the main loop's next turn, not inside
    // term_sync, whose terminals what waits may open and close).
    struct First {
        std::string what, task;
        std::function<void()> go;
        std::function<void(const std::string&)> no;  // (told in its place when the build fails)
        u64 doc = 0;  // its run's terminal
        bool ended = false;
        int status = 0;
    };
    std::optional<First> first;
    // A task that waits for the services it needs, started one after another
    // (taskplan.hpp): `go` once the last answers.
    struct Chain {
        struct Step {
            BuildTask task;
            std::string cmd;  // (the tasks it needs first in it)
            bool at_root = false;
        };
        std::string what, key;  // what waits: its name, and its row
        std::vector<Step> steps;
        size_t at = 0;
        u64 doc = 0;    // the service of the step under way: its tab
        u64 since = 0;  // when it was begun to be waited for
        std::function<void()> go;
        std::function<void(const std::string&)> no;
    };
    std::optional<Chain> chain;
    // The tasks run again as files change, and what each was last asked to watch.
    struct Watched {
        std::string root, key, name, globs, chosen;  // (chosen: the command, of one that asks)
        std::unique_ptr<TaskWatch> watch;
        bool due = false;   // files changed, and it has not been run for them yet
        u32 own = 0;        // the times in a row that its own run changed them
        u32 times = 0;      // (the tests: how often it was run again)
    };
    std::vector<Watched> watched;
    std::unordered_map<std::string, std::string> watch_last;
    const Watched* watch_of(const std::string& key) const {
        for (const Watched& w : watched)
            if (w.key == key && w.root == root) return &w;
        return nullptr;
    }
    // A run being started: opening its tab looks at the folder again, which
    // must not go on to what waits for a service, or for a changed file, in the midst of it.
    int opening = 0;
    u32 cleans = 0;  // (each clean run's copy its own name)
    void first_off(const char* why) {  // (what waited for it is not to run)
        const std::optional<First> f = std::exchange(first, std::nullopt);
        if (f && f->no) f->no(why);
    }
    // What the look for the program the build made found (mu), and for what
    // (program_for and program_gen as it began).
    struct Made {
        std::string program, root;
        u64 gen = 0;
    };
    std::optional<Made> made;
    std::condition_variable made_cv;  // (mu)
    bool making = false;              // (one is looking)
    bool program_stale(const std::string& folder) const { return program_for != folder || program_gen != ended || now_ns() - program_at > 3'000'000'000ull; }
    void program_put(Made m) {
        program = std::move(m.program), program_for = std::move(m.root), program_gen = m.gen;
        program_at = now_ns();
    }
    // Last, so that they are joined first, while all they use is still there.
    std::jthread program_worker;
    std::jthread worker;
};

Builds::Builds(Host& host, BuildCounts& counts) : host_(host), c_(counts), s_(std::make_shared<State>()) {}
Builds::~Builds() = default;

namespace {

constexpr int kTypeRow = -2, kTargetRow = -3;  // (the Build tab's rows for CMake's build type and target)
constexpr int kEnvRow = -4;                     // (and for the run configurations' environment)
constexpr int kNoteRow = -5;                    // (a line of what a system needs that is not there, said once under its heading)
constexpr int kOptionsRow = -6;                 // (CMake's cache options for a configure: -DSANITIZE=ON)
constexpr int kMesonTypeRow = -7, kMesonTargetRow = -8;  // (Meson's build type and target)
constexpr int kJobRow = -100;                   // (a batch job's row: kJobRow - its number among them)
bool is_job(int task) { return task <= kJobRow; }
size_t job_of(int task) { return static_cast<size_t>(kJobRow - task); }
bool option_row(int task) { return task == kTypeRow || task == kTargetRow || task == kEnvRow || task == kOptionsRow || task == kMesonTypeRow || task == kMesonTargetRow; }
bool choosable(int task) { return task >= 0 || option_row(task) || is_job(task); }

}  // namespace

const BuildJobRow* Builds::State::job_chosen() const {
    return sel < rows.size() && is_job(rows[sel].task) && job_of(rows[sel].task) < jobs.size() ? &jobs[job_of(rows[sel].task)] : nullptr;
}

namespace {

// A CMake task's command with the build type and target chosen: a
// configure given -DCMAKE_BUILD_TYPE (and, where a build is all it does, a
// configure first, so that the type is the folder's), a build given
// --target. A preset's build type is its own, and its build is given the
// target after the preset's name.
// The GPU architectures chosen for the project ("Choose the GPU
// architectures to build for…", appgpukit.cpp) after the CMake options:
// what CMake's HIP language and ROCm's libraries build for.
std::string with_gpu_archs(const std::string& root, const std::string& options) {
    const std::string archs = cmake_choice(project_env_root(root), "gpu archs");
    if (archs.empty() || options.find("CMAKE_HIP_ARCHITECTURES") != std::string::npos || options.find("GPU_TARGETS") != std::string::npos) return options;
    const std::string q = sh_word(archs);
    return options + (options.empty() ? "" : " ") + "-DCMAKE_HIP_ARCHITECTURES=" + q + " -DGPU_TARGETS=" + q;
}

// (visual_studio: CMake may write a solution there, whose build type is the
// build's to choose, not the configure's: said to both.)
std::string with_cmake(std::string cmd, const std::string& type, const std::string& target, const std::string& options = {}, bool visual_studio = false) {
    auto word_end = [&](size_t from) {  // (a word sh_quote quoted ends at a space outside its quotes)
        bool quoted = false;
        size_t e = from;
        for (; e < cmd.size() && (quoted || cmd[e] != ' '); ++e) {
            if (cmd[e] == '\'') quoted = !quoted;
            else if (cmd[e] == '\\' && !quoted) ++e;
        }
        return std::min(e, cmd.size());
    };
    if (!type.empty() && cmd.starts_with("conan install ") && cmd.find("build_type=") == std::string::npos) cmd += " -s build_type=" + type;  // (Conan's packages for that type)
    if (!type.empty() && cmd.find("--preset") == std::string::npos) {
        const size_t conf = cmd.find("cmake -S . -B ");
        if (conf != std::string::npos) {
            cmd.insert(word_end(conf + 14), " -DCMAKE_BUILD_TYPE=" + type);
        } else if (const size_t build = cmd.find("cmake --build "); build != std::string::npos && cmd.find("--target clean") == std::string::npos) {
            const std::string dir = cmd.substr(build + 14, word_end(build + 14) - build - 14);
            cmd = "cmake -S . -B " + dir + " -DCMAKE_BUILD_TYPE=" + type + " && " + cmd;
        }
    }
    if (visual_studio && !type.empty() && cmd.find("--config ") == std::string::npos && cmd.find("cmake --build --preset") == std::string::npos)
        if (const size_t build = cmd.find("cmake --build "); build != std::string::npos) cmd.insert(word_end(build + 14), " --config " + type);
    if (!options.empty()) {  // (each configure given them, a build configured first with them)
        if (cmd.find("cmake -S . -B ") == std::string::npos && cmd.find("cmake --preset ") == std::string::npos)
            if (const size_t build = cmd.find("cmake --build "); build != std::string::npos && !std::string_view(cmd).substr(build + 14).starts_with("--preset") && cmd.find("--target clean") == std::string::npos) {
                const std::string dir = cmd.substr(build + 14, word_end(build + 14) - build - 14);
                cmd = "cmake -S . -B " + dir + " && " + cmd;
            }
        for (const std::string_view conf : {std::string_view("cmake -S . -B "), std::string_view("cmake --preset ")})
            for (size_t at = 0; (at = cmd.find(conf, at)) != std::string::npos;) {
                const size_t end = word_end(at + conf.size());
                cmd.insert(end, " " + options);
                at = end + options.size() + 1;
            }
    }
    if (!target.empty() && cmd.find("--target") == std::string::npos)
        if (const size_t build = cmd.find("cmake --build "); build != std::string::npos) {
            const size_t preset = std::string_view(cmd).substr(build + 14).starts_with("--preset ") ? build + 23 : build + 14;
            cmd.insert(word_end(preset), " --target " + sh_word(target));
        }
    return cmd;
}

template <class Fn>
void each_line(std::string_view text, Fn fn) {
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        fn(text.substr(0, nl));
        if (nl == std::string_view::npos) break;
        text.remove_prefix(nl + 1);
    }
}

// A task's command as it runs: after its setup (an SDK's environment), in
// the same shell.
std::string with_setup(const BuildTask& t, const std::string& cmd) { return t.setup.empty() ? cmd : t.setup + " && " + cmd; }

}  // namespace

namespace {

// What the project's own build system says of its board (a Flash or Upload
// task of ESP-IDF's, Arduino's, PlatformIO's, Zephyr's), given to a run.json
// board that does not: with a probe alone chosen, nothing said the chip, and
// neither the debugger nor OpenOCD could start. Of several environments, the
// one that builds the configuration's ELF, else the default one, the first.
void boards_own(const std::string& root, std::vector<BuildTask>& tasks) {
    std::vector<const BuildTask*> own;
    for (const BuildTask& t : tasks)
        if (!t.config && t.board.set && t.kind == "flash" && !t.board.chip.empty()) own.push_back(&t);
    if (own.empty()) return;
    for (BuildTask& t : tasks) {
        if (!t.config || t.system != "Run" || !t.board.set || board_simulated(board_preset(t.board))) continue;
        Board& b = t.board;
        const std::string elf = t.elf(root);
        auto it = std::ranges::find_if(own, [&](const BuildTask* o) { return o->elf(root) == elf; });
        if (it == own.end()) it = std::ranges::find_if(own, [&](const BuildTask* o) { return b.chip.empty() || esp_chip(b.chip) == esp_chip(o->board.chip); });
        if (it == own.end()) continue;
        const Board& o = (*it)->board;
        board_fill(&b, o);
        if (b.tool_dirs.empty()) b.tool_dirs = o.tool_dirs;
        if (b.sdk_gdbs.empty()) b.sdk_gdbs = o.sdk_gdbs;
        if (b.elf.empty() && fs_kind(elf) != 1 && fs_kind((*it)->elf(root)) == 1) b.elf = o.elf;
    }
}

// The board the folder's own tools name (boardfind.hpp), given to what has
// none: a run.json board's chip where it says none; else the CMake (or
// Cargo) configurations whose program is firmware; else a Flash task of its
// own, for the ELF the build made. (Nothing here where a build system of
// its own named the board: ESP-IDF's, PlatformIO's, Zephyr's.)
void boards_found(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>& tasks) {
    const FoundBoard f = board_find(root, files);
    if (!f.board.set) return;
    bool any = false;
    for (BuildTask& t : tasks)
        if (t.board.set) {
            any = true;
            if (t.config && t.system == "Run" && !board_simulated(board_preset(t.board))) board_fill(&t.board, f.board);
        }
    if (any) return;
    std::string build;
    for (const BuildTask& t : tasks)
        if (!t.config && t.system != kLooseSystem && t.action.empty() && (build.empty() || t.def) && (t.def || t.name.starts_with("Build"))) build = t.system + ": " + t.name;
    for (BuildTask& t : tasks) {
        if (!t.config || t.program.empty() || !t.debug.adapter.empty() || t.foreign) continue;
        const std::string elf = fs_kind(t.program) == 1 || t.program.ends_with(".elf") ? t.program : t.program + ".elf";
        // (A configuration of the same project for this machine, its tests, is
        // none of the board's. One not built yet, by its name: else another
        // ELF built before it, the Pico SDK's boot stage 2, was taken for the
        // firmware while the first build ran.)
        const bool built = !is_remote(elf) && fs_kind(elf) == 1;
        if (built ? foreign_elf(elf).empty() : !t.program.ends_with(".elf") && (!is_remote(elf) || !elf.ends_with(".elf"))) continue;
        t.board = f.board;
        t.board.elf = elf.starts_with(root + "/") ? elf.substr(root.size() + 1) : elf;
        any = true;
    }
    if (any) return;
    const std::string elf = built_firmware(root);
    if (elf.empty()) return;
    BuildTask t;
    t.system = "Board";
    t.name = "Flash";
    t.kind = t.action = "flash";
    t.cmd = f.board.chip.empty() ? f.from : f.board.chip + " (" + f.from + ")";
    t.program = elf;
    t.firmware = elf.substr(elf.rfind('/') + 1);
    if (const size_t dot = t.firmware.rfind('.'); dot != std::string::npos) t.firmware.resize(dot);
    t.board = f.board;
    t.board.elf = elf.substr(root.size() + 1);
    t.before = build;
    tasks.push_back(std::move(t));
}

}  // namespace

// After each frame: the working folder is looked at when it changed (or
// when what it builds with may have).
void Builds::build_follow() {
    State& u = *s_;
    const std::string root = host_.root();
    if (const u64 now = installed_generation(); now != u.installs) u.installs = now, build_changed();  // (what a task lacked may be there now)
    if (u.looking || (u.looked && root == u.root) || root.empty()) return;
    if (u.worker.joinable()) u.worker.join();
    u.looking = true;
    u.looking_at = root;
    std::vector<std::string> hidden = host_.script_hidden_builds();
    u.worker = jthread_start([&u, root, hidden = std::move(hidden)](std::stop_token stop) {
        State::Found f;
        f.root = root;
        // (A folder on another machine read once the connection to it is
        // made, as it may still be being made when the folder is opened: read
        // before, it was an empty folder, and kept so, no tasks and no run
        // configurations, until it was looked at again. One that cannot be
        // made is said by the connection; the folder is looked at again when
        // it comes up: remote_sync.)
        // (blit closing meanwhile: not waited for.)
        if (std::string there; is_remote(root)) remote_for(root, &there, kRemoteWaitMs, stop);
        if (stop.stop_requested()) return;
        f.files = fs_list(root);
        // (The folder's own tasks first, then its run configurations, the first
        // of which is the Run button's.)
        f.tasks = read_tasks(root, &f.problem);
        std::string run_problem;
        std::vector<BuildTask> configs = read_run_configs(root, &run_problem, &f.environments);
        if (f.problem.empty()) f.problem = std::move(run_problem);
        // (What its builds send back here, and which machine its boards are plugged into.)
        if (std::string text; is_remote(root) && fs_read(root + "/" + kSyncRules, &text)) {
            f.sync = blit::sync_rules(text);
            if (f.problem.empty()) f.problem = f.sync.problem;
        }
        f.tasks.insert(f.tasks.end(), std::make_move_iterator(configs.begin()), std::make_move_iterator(configs.end()));
        // (A folder's own .blit/tasks.json and run.json: run once the folder is trusted, as .vscode's are: trust.hpp.)
        if (!f.tasks.empty() && folder_held_back(root))
            for (BuildTask& t : f.tasks) t.foreign = true;
        // (Another editor's tasks and launch configurations: .vscode's, run only in a trusted folder.)
        if (std::string vs_problem; true) {
            std::vector<BuildTask> vs = read_vscode(root, &vs_problem);
            if (f.problem.empty()) f.problem = std::move(vs_problem);
            f.tasks.insert(f.tasks.end(), std::make_move_iterator(vs.begin()), std::make_move_iterator(vs.end()));
        }
        std::vector<BuildTask> found = detect_builds(root, f.files, hidden);
        f.tasks.insert(f.tasks.end(), std::make_move_iterator(found.begin()), std::make_move_iterator(found.end()));
        // (The CMake configuration's executables, each a task that builds
        // and runs it and that F5 debugs: the active configuration's, else
        // the Build tab's own build folder's (appcmake.cpp). The first is
        // what the Run button runs unless run.json has one or one is chosen.)
        if (const std::string build = is_remote(root) ? std::string() : cmake_run_build(root); !build.empty()) {
            CmakeModel m;
            std::string why;
            if (cmake_read(build, &m, &why)) {
                // (Built first by the Build tab's task for that folder, else its default CMake build.)
                const std::string rel = build.starts_with(root + "/") ? build.substr(root.size() + 1) : build;
                const std::string mine = rel == "build" ? std::string("Build") : "Build (" + rel + ")";
                std::string before;
                for (const BuildTask& b : f.tasks)
                    if (!b.config && b.system == "CMake" && b.name == mine) before = b.name;
                if (before.empty())
                    for (const BuildTask& b : f.tasks)
                        if (!b.config && b.system == "CMake" && b.def && before.empty()) before = b.name;
                const bool first = std::ranges::none_of(f.tasks, [](const BuildTask& t) { return t.config && t.def; });
                for (const CmakeTarget* const p : cmake_programs(m)) {
                    const CmakeTarget& t = *p;
                    BuildTask r;
                    r.system = "CMake";
                    r.name = "Run " + t.name;
                    r.config = true;
                    r.def = first && std::ranges::none_of(f.tasks, [](const BuildTask& o) { return o.config && o.system == "CMake"; });
                    r.program = t.artifacts[0];
                    r.cmd = sh_word(t.artifacts[0]);
                    r.before = before;
                    f.tasks.push_back(std::move(r));
                }
            }
        }
        boards_own(root, f.tasks);
        boards_found(root, f.files, f.tasks);
        {
            std::lock_guard lock(u.mu);
            u.found = std::move(f);
        }
        wake();
    });
}

// What the worker found: and with it what init.lua's systems find. (And
// the build folder's targets, once listed: to choose from.)
void Builds::build_sync() {
    State& u = *s_;
    build_first_take();  // (a build that something waited for has ended)
    if (program_take()) host_.redraw();
    if (!u.opening) {
        service_look();
        watch_look();
    }
    std::optional<State::Found> f;
    std::optional<State::Listed> l;
    std::optional<State::Owners> looked;
    std::optional<State::Read> r;
    std::optional<State::Choices> pick;
    {
        std::lock_guard lock(u.mu);
        pick.swap(u.choices);
        f.swap(u.found);
        l.swap(u.listed);
        r.swap(u.read);
        looked.swap(u.owners);
    }
    if (looked) {
        u.owned = std::move(looked);
        build_of_file_take();
    }
    if (r) {
        u.reading = false;
        const std::string name = r->path.substr(r->path.rfind('/') + 1);
        if (!r->ok) {
            host_.notify(!r->why.empty() ? "Cannot read " + r->path + ": " + r->why : name + " is " + r->kind, 1);
        } else {  // (a group of their own, after the runs', in place of a file read before)
            const size_t n = r->found.size();
            u.drop(u.held_read, &c_.errors, &c_.warnings);
            u.held_read.order = ++u.orders;
            u.read_from = r->path;
            u.take(u.held_read, r->found, &c_.errors, &c_.warnings);
            ++c_.prob_gen;
            ++c_.gen;
            host_.redraw();
            host_.notify(name + " (" + r->kind + "): " + (n ? std::to_string(n) + (n == 1 ? " problem" : " problems") : "no problems"));
            if (n) {
                if (!host_.panel_px()) host_.panel_toggle();
                host_.panel_show_problems();
            }
        }
    }
    if (pick) {
        host_.unnotify_starting("Listing what ");
        u.choosing = false;
        const auto go = std::exchange(u.choose_go, {});
        if (pick->root != u.root) {  // (the folder left since)
        } else if (!pick->why.empty()) {
            build_note(pick->key, pick->why);
            host_.notify(pick->why, 1);
        } else {
            const auto it = std::ranges::find_if(u.tasks, [&](const BuildTask& t) { return task_key(t) == pick->key; });
            if (it != u.tasks.end()) {
                std::vector<std::string> names = pick->list;
                host_.choose_item(it->name, std::move(names), [go, cmd = it->cmd, list = pick->list](int i) {
                    if (i >= 0 && static_cast<size_t>(i) < list.size()) go(with_choice(cmd, list[static_cast<size_t>(i)]));
                });
            }
        }
    }
    if (l) {
        u.listing = false;
        if (!l->missing.empty()) {
            host_.notify(l->missing, 1);
        } else if (!l->ran) {
            host_.notify(l->meson ? "Set the project up first: its targets are the build folder's" : "CMake did not list the targets");
        } else {
            host_.choose_item("Target", l->targets, [this, targets = l->targets, meson = l->meson](int i) {
                if (i < 0 || static_cast<size_t>(i) >= targets.size()) return;
                const std::string target = i == 0 ? std::string() : targets[static_cast<size_t>(i)];
                (meson ? s_->meson_target : s_->cmake_target) = target;
                cmake_choice_set(s_->root, meson ? "meson target" : "target", target);
                ++c_.gen;
                host_.redraw();
            });
        }
    }
    if (!f) return;
    u.looking = false;
    host_.script_build(f->root, f->files, &f->tasks);
    if (!only_loose(f->tasks)) std::erase_if(f->tasks, [](const BuildTask& t) { return t.system == kLooseSystem; });  // (a project after all: init.lua's, or by its own tasks)
    // (A run configuration written by hand (run.json, launch.json) that was
    // not there before, in a folder whose Run button runs one blit made up
    // (CMake's targets) or no configuration: the one written is what Run and
    // F5 run from now, as it was written to be; one chosen by hand is kept.)
    std::string written;
    if (u.root == f->root && !u.current.empty()) {
        const auto hand = [](const BuildTask& t) { return t.config && (t.system == "Run" || t.system == "VS Code"); };
        const bool own = std::ranges::any_of(u.tasks, [&](const BuildTask& t) { return hand(t) && task_key(t) == u.current; });
        if (!own)
            for (const BuildTask& t : f->tasks)
                if (hand(t) && !(t.foreign && !t.missing.empty()) && std::ranges::none_of(u.tasks, [&](const BuildTask& o) { return task_key(o) == task_key(t); })) {
                    written = task_key(t);
                    break;
                }
    }
    u.tasks = std::move(f->tasks);
    u.environments = std::move(f->environments);
    // (Another folder: the Build tab's Target and Build type rows were the
    // last folder's, and its targets are not this one's.)
    // So were the program Debug and Profile ran, and the run configuration
    // they took: this folder's is taken below (run_config_take), if it has one.
    if (!u.root.empty() && u.root != f->root) {
        u.cmake_target.clear();
        u.cmake_type.clear();
        u.meson_type.clear(), u.meson_target.clear();
        u.taken.clear();
        host_.folder_left(u.root, f->root);
        // (The task chosen is the folder's: kept for when the build comes
        // back to it, and the new folder's own taken back, if it had one.)
        if (!u.current.empty()) u.chosen_in[u.root] = {u.current, u.current_auto};
        u.current_lost.clear();
        if (auto it = u.chosen_in.find(f->root); it != u.chosen_in.end()) {
            u.current = it->second.current;
            u.current_auto = it->second.current_auto;
        }
    }
    u.root = f->root;
    u.sync = std::move(f->sync);
    if (u.cmake_for != u.root) {  // (a project's build type, target and options, as it last had them)
        u.cmake_for = u.root;
        u.cmake_type = cmake_choice(u.root, "type");
        u.cmake_target = cmake_choice(u.root, "target");
        u.cmake_options = cmake_choice(u.root, "options");
        u.meson_type = cmake_choice(u.root, "meson type");
        u.meson_target = cmake_choice(u.root, "meson target");
    }
    build_environment_apply();  // (the one chosen stays chosen while the file has it)
    u.looked = !u.again;  // (what the worker found may be from before the change)
    u.again = false;
    // The task chosen stays chosen if it is still there; else a default one.
    // (A default, blit's, is chosen again as the tasks change: a CMake
    // project's Run row once its first build has made the program. A run
    // configuration's default comes before the Build tab's.)
    const std::string was = u.current;
    bool kept = false;
    for (const BuildTask& t : u.tasks) kept |= task_key(t) == u.current;
    // (A run.json or tasks.json saved half written, then mended: the task
    // that was chosen is again.)
    if (!u.current_lost.empty() && f->problem.empty()) {
        if (std::ranges::any_of(u.tasks, [&](const BuildTask& t) { return task_key(t) == u.current_lost; })) u.current = u.current_lost, kept = true, u.current_auto = false;
        u.current_lost.clear();
    }
    if (!kept && !f->problem.empty() && !u.current.empty() && u.current_lost.empty()) u.current_lost = u.current;
    if (!kept || u.current_auto) {
        u.current.clear();
        for (int pass = 0; pass < 2 && u.current.empty(); ++pass)
            for (const BuildTask& t : u.tasks)
                if (t.def && (pass == 1 || t.config)) {
                    u.current = task_key(t);
                    break;
                }
        if (u.current.empty() && !u.tasks.empty()) u.current = task_key(u.tasks[0]);
        u.current_auto = true;
    }
    if (!written.empty() && written != was) {
        u.current_auto = false;
        u.current = written;
        const std::string name = written.substr(written.find('\t') + 1);
        host_.notify(name + " (" + (written.starts_with("VS Code\t") ? "launch.json" : "run.json") + ") is what Run and F5 run now");
    }
    u.sel = ~0u;  // (the chosen one, when the tab is drawn)
    if (!f->problem.empty()) host_.notify(f->problem);
    run_config_take();
    ++c_.gen;
    host_.redraw();
    if (u.looked)  // (what waited for the folder's tasks: each as it was asked for)
        for (std::function<void()>& go : std::exchange(u.when_ready, {})) go();
}

// Whether root's tasks and run configurations are read: a folder here is
// read now if it has not been (it is quick); one on another machine is not
// waited for (build_when_ready).
bool Builds::build_ready_for(const std::string& root) {
    State& u = *s_;
    if ((!u.looked || u.root != root) && !is_remote(root) && !(u.looking && is_remote(u.looking_at))) build_settle();
    return u.looked && u.root == root;
}

std::string Builds::run_refused(const std::string& what, bool waits, bool starts) {
    const State& u = *s_;
    if (std::string why = host_.run_elsewhere(what); !why.empty()) return why;
    const std::string root = host_.root();
    if (waits)
        if (std::string why = host_.machine_refuses(what, root, true); !why.empty()) return why;
    if (build_ready_for(root) || (waits && (!starts || u.tasks.empty()))) return {};
    std::string why = host_.machine_refuses(what, root, false);
    return !why.empty() ? why : "Still reading the tasks of " + root.substr(root.rfind('/') + 1) + (what.empty() ? std::string() : ": " + what + " did not start");
}

const BuildTask* Builds::build_current(bool known) const {
    const State& u = *s_;
    if ((!u.looked && !known) || u.root != host_.root()) return nullptr;
    const auto it = std::ranges::find_if(u.tasks, [&](const BuildTask& t) { return task_key(t) == u.current; });
    return it == u.tasks.end() ? nullptr : &*it;
}

std::string Builds::build_ran_in() const {
    const State::Run* const r = s_->run_of(s_->doc);
    return r ? r->dir : std::string();
}

bool Builds::build_has_matlab() const {
    return s_->looked && !is_remote(s_->root) && std::ranges::any_of(s_->tasks, [](const BuildTask& t) { return t.system == "MATLAB" || !t.matlab.empty(); });
}

std::string Builds::build_looked_root(const std::string& otherwise) const { return s_->looked ? s_->root : otherwise; }

bool Builds::build_waiting() const { return !s_->when_ready.empty(); }

// Something to do once the folder's tasks have been read (a command given
// before they were: "Flash the board" as a folder on another machine is
// still being read). Done now when they have been, or when the folder is
// here and so is read now: nothing would read them again to run it after.
void Builds::build_when_ready(std::function<void()> go) {
    if (build_ready_for(host_.root())) return go();
    s_->when_ready.push_back(std::move(go));
    host_.redraw();
}

// The run configuration the Run button runs, if one is: its program,
// arguments, folder and environment are Debug's and Profile's too.
const BuildTask* Builds::run_config() const {
    for (const BuildTask& t : s_->tasks)
        if (t.config && task_key(t) == s_->current) return &t;
    return nullptr;
}

// (One that names the file in front, as VS Code's "${file}" does: that file
// as it is now. F5 and Record take it again as they start.)
void Builds::run_config_take() {
    const BuildTask* c = run_config();
    if (!c) return;
    BuildTask t = *c;
    std::string cwd = folder_in(s_->root, t.cwd), taken = s_->current + "\n" + t.cmd;
    if ((t.cmd + t.cwd).find("${") != std::string::npos) {
        const TaskVars vars = host_.vars();
        t.program = with_vars_plain(t.program, vars);
        t.args = with_vars(t.args, vars);
        for (std::string& e : t.env) e = with_vars_plain(e, vars);
        cwd = with_vars_plain(cwd, vars);
        taken += "\n" + with_vars(t.cmd, vars) + "\n" + cwd;
    }
    if (s_->taken == taken) return;
    s_->taken = std::move(taken);
    if (BuildTask p = *c; true) (void)python_put(&p, nullptr);  // (looked for now: known by the time it is run)
    host_.config_taken(t, cwd);
}

// The project's Python (its .venv's, uv's, Poetry's, pixi's, conda's or the
// one chosen: apppython.hpp) into the command of a run configuration that
// runs it, as F5 has it: the program's folder's, or the project's for a
// module. False: it is still looked for, and `then` is run once it is known.
bool Builds::python_put(BuildTask* t, std::function<void()> then) {
    if (!t->config && !t->python.empty() && (t->system != kLooseSystem || host_.vars().file.ends_with(".py"))) {  // (a finder's: task_command puts it in)
        std::string python;
        return host_.python_for(folder_in(s_->root, t->cwd), &python, std::move(then));
    }
    if (!runs_python(*t)) return true;
    const std::string program = with_vars_plain(t->program, host_.vars());
    const size_t slash = program.rfind('/');
    std::string python;
    if (!host_.python_for(program.starts_with("-m ") || slash == std::string::npos ? folder_in(s_->root, t->cwd) : program.substr(0, slash), &python, std::move(then))) return false;
    if (!python.empty()) t->python = std::move(python);
    run_in_environment(*t, run_environment(), s_->root.empty() ? host_.root() : s_->root);
    return true;
}

// ---------------------------------------------------------------- a build first

// Something that waits for the build. (What a run configuration needs
// besides its build comes first: its services started and answering, its
// tasks run, then its build as if it needed nothing else.)
void Builds::build_first(const std::string& what, std::function<void()> go, const BuildTask* config, std::function<void(const std::string&)> no) {
    State& u = *s_;
    const std::string root = host_.root();
    if (const std::string why = host_.run_elsewhere(what); !why.empty()) {
        host_.notify(why, 1);
        if (no) no(why);
        return;
    }
    if ((!u.looked || u.root != root) && !is_remote(root) && !(u.looking && is_remote(u.looking_at))) build_settle();
    // (One waits already, for a build or for what it needs: that one goes on,
    // and this is not put in its place, whose build may be another's.)
    if (u.looked && u.root == root && (u.first || u.chain)) {
        const std::string& waits = u.first ? u.first->what : u.chain->what;
        const std::string why = waits + " waits for " + (u.first ? u.first->task : "what it needs") + (waits == what ? " already" : ": " + what + " did not start");
        host_.notify(why);
        if (no) no(why);
        return;
    }
    const BuildTask* const c = config ? config : run_config();
    if (!u.looked || u.root != root || !c || c->needs.empty()) return build_first_now(what, std::move(go), config, std::move(no));
    BuildTask bare = *c, only = *c;
    bare.needs.clear();
    only.before.clear();
    needs_first(only, what, {}, [this, bare, what, go = std::move(go), no](const std::string& first) {
        if (first.empty()) return build_first_now(what, go, &bare, no);
        BuildTask t;  // (the tasks it needs: a run of their own, that has to go well)
        t.system = "Tasks";
        t.name = "What " + bare.name + " needs";
        t.cmd = first + "true";
        const u64 doc = build_command(s_->root, with_vars(t.cmd, host_.vars()), t.name, {}, &t);
        if (!doc) {
            host_.notify("Cannot run what " + bare.name + " needs before " + what);
            if (no) no("Cannot run what " + bare.name + " needs before " + what);
            return;
        }
        s_->first = State::First{what, t.name, [this, bare, what, go, no] { build_first_now(what, go, &bare, no); }, no, doc, false, 0};
    }, no);
}

void Builds::build_first_now(const std::string& what, std::function<void()> go, const BuildTask* config, std::function<void(const std::string&)> no) {
    State& u = *s_;
    const std::string root = host_.root();
    // (The folder's tasks, looked at now if it is here and has not been yet:
    // one there that has not been looked at yet builds nothing first.)
    if ((!u.looked || u.root != root) && !is_remote(root) && !(u.looking && is_remote(u.looking_at))) build_settle();
    if (!u.looked || u.root != root) return go();
    const auto not_begun = [&](const std::string& why, int level = 0) {
        host_.notify(why, level);
        if (no) no(why);
    };
    const BuildTask* t = nullptr;
    if (const BuildTask* c = config ? config : run_config(); c && !c->before.empty()) {
        const auto it = std::ranges::find_if(u.tasks, [&](const BuildTask& b) { return !b.config && (b.name == c->before || b.system + ": " + b.name == c->before); });
        if (it == u.tasks.end()) return not_begun("No task called " + c->before + " to build before " + what);
        t = &*it;
    } else {
        // (The default build first, else the one the Run button would run: a
        // run or a test that skipped it ran the last binary.)
        for (const BuildTask& b : u.tasks)
            if (builds_project(b) && b.def) {
                t = &b;
                break;
            }
        if (!t)
            for (const BuildTask& b : u.tasks)
                if (builds_project(b) && task_key(b) == u.current) {
                    t = &b;
                    break;
                }
    }
    if (!t) return go();
    const BuildTask b = *t;
    if (!b.missing.empty()) return not_begun(lacks(b) + ": " + what + " did not start", 1);  // (its SDK is not there)
    if (!host_.trusted_for(u.root, b)) return not_begun("Not trusted to run " + b.name + ": " + what + " did not start");
    // (F5 on a CMake project that names no build type: built as Debug, so
    // that the program has its debug information and its breakpoints are
    // met; a build type the project's cache or the Build tab names is kept.)
    std::string type = u.cmake_type;
    if (b.system == "CMake" && type.empty() && (what == "Debug" || what == "Restart") && b.cmd.find("--preset") == std::string::npos)
        if (const size_t at = b.cmd.find("cmake --build "); at != std::string::npos) {
            std::string dir = b.cmd.substr(at + 14);
            dir = dir.substr(0, dir.find(' '));
            if (dir.size() > 1 && dir.front() == '\'' && dir.back() == '\'') dir = dir.substr(1, dir.size() - 2);
            const std::string base = folder_in(u.root, b.cwd);
            std::string cache;
            const bool read = fs_read((dir.starts_with('/') ? dir : base + "/" + dir) + "/CMakeCache.txt", &cache, 16u << 20);
            if (!read || cache.find("\nCMAKE_BUILD_TYPE:STRING=\n") != std::string::npos || cache.find("\nCMAKE_BUILD_TYPE:STRING=") == std::string::npos) {
                type = "Debug";
                host_.notify("Built as Debug, with its debug information, for the debugger: the project names no build type (the Build tab's Build type row chooses one)");
            }
        }
    // (What the build itself needs: run in its shell, or started and waited for.)
    if (!task_needs(b).empty()) {
        needs_first(b, what, {}, [this, b, what, go, no](const std::string& first) {
            const u64 at = build_command(first.empty() ? folder_in(s_->root, b.cwd) : s_->root, with_setup(b, with_vars(first + task_command(b), host_.vars())), b.name, b.problems, &b);
            if (!at) {
                host_.notify("Cannot run " + b.name + " before " + what);
                if (no) no("Cannot run " + b.name + " before " + what);
                return;
            }
            s_->last_key = task_key(b);
            s_->first = State::First{what, b.name, go, no, at, false, 0};
        }, no);
        return;
    }
    const std::string asked = with_choices(b, b.cmd, &type), cmd = b.system == "CMake" ? cmake_asked(b.cwd.empty() ? u.root : std::string(), asked) : asked;
    const u64 doc = build_command(folder_in(u.root, b.cwd), with_setup(b, with_vars(cmd, host_.vars())), b.name, b.problems, &b);
    if (!doc) return not_begun("Cannot run " + b.name + " before " + what);
    u.last_key = task_key(b);  // (how it goes shows on its row)
    if (const auto it = u.sizes.find(u.last_key); it != u.sizes.end()) u.sizes_before = it->second;
    u.first = State::First{what, b.name, std::move(go), std::move(no), doc, false, 0};
}

bool Builds::build_first_busy() const {
    const State* u = s_.get();
    return u && (u->chain || u->first);
}

// What waited for a build that has ended: run if it went well.
void Builds::build_first_take() {
    State& u = *s_;
    if (!u.first || !u.first->ended) return;
    State::First f = std::move(*u.first);
    u.first.reset();
    if (f.status != 0) {
        const std::string why = f.task + " failed: " + f.what + " did not start";
        host_.notify(why);
        if (f.no) f.no(why);
        return;
    }
    f.go();
}

// The folder's run configurations in a tab: .blit/run.json, made the first
// time with one to fill in (the folder's name for its program, built first
// by the Build tab's Build when there is one).
namespace {

// Whether a program is firmware (an ELF for a microcontroller: ARM,
// RISC-V, Xtensa or AVR, with no interpreter to load it; else, one not
// built yet, a cross compiler in CMake's cache): its chip as the project
// names it (a CubeMX .ioc's, a linker script's STM32 name, sdkconfig's ESP
// target), "?" for firmware whose chip is not found, "" for none.
std::string firmware_chip(const std::string& root, const std::string& program) {
    if (is_remote(root)) return {};
    bool firmware = false;
    if (std::string head; fs_kind(program) == 1 && fs_read(program, &head, 64u << 10) && head.size() >= 52 && head.starts_with("\x7f" "ELF")) {
        const bool little = head[5] == 1, wide = head[4] == 2;
        auto get = [&](size_t at, int n) {
            u64 v = 0;
            for (int i = 0; i < n && at + i < head.size(); ++i) v |= static_cast<u64>(static_cast<u8>(head[at + (little ? i : n - 1 - i)])) << (8 * i);
            return v;
        };
        const u64 machine = get(18, 2);
        const u64 phoff = wide ? get(32, 8) : get(28, 4), phentsize = get(wide ? 54 : 42, 2), phnum = get(wide ? 56 : 44, 2);
        bool interp = false;
        for (u64 i = 0; i < phnum && phoff + (i + 1) * phentsize <= head.size(); ++i) interp |= get(phoff + i * phentsize, 4) == 3;  // (PT_INTERP)
        firmware = !interp && (machine == 40 || machine == 243 || machine == 94 || machine == 83);
    } else if (std::string cache; fs_read(root + "/build/CMakeCache.txt", &cache, 4u << 20)) {
        const size_t at = cache.find("CMAKE_C_COMPILER:");
        const std::string cc = at == std::string::npos ? std::string() : cache.substr(at, cache.find('\n', at) - at);
        firmware = cc.find("-none-eabi-") != std::string::npos || cc.find("-elf-gcc") != std::string::npos || cc.find("xtensa-") != std::string::npos ||
                   cc.find("avr-gcc") != std::string::npos;
    }
    if (!firmware) return {};
    auto upper = [](std::string t) {
        for (char& c : t) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        return t;
    };
    for (const std::string& f : files_under(root, {".ioc", ".ld", "sdkconfig"}, 2, 200)) {
        const std::string base = f.substr(f.rfind('/') + 1);
        std::string text;
        if (base.ends_with(".ioc") && fs_read(f, &text, 1u << 20)) {
            for (const char* key : {"Mcu.UserName=", "Mcu.Name="})
                if (const size_t at = text.find(key); at != std::string::npos) {
                    std::string v = text.substr(at + std::strlen(key), text.find_first_of("\r\n", at) - at - std::strlen(key));
                    if (!v.empty()) return v;
                }
        } else if (base.ends_with(".ld") && upper(base).starts_with("STM32")) {
            return base.substr(0, base.find_first_of("_.-"));
        } else if (base == "sdkconfig" && fs_read(f, &text, 1u << 20)) {
            if (const size_t at = text.find("CONFIG_IDF_TARGET=\""); at != std::string::npos) return text.substr(at + 19, text.find('"', at + 19) - at - 19);
        }
    }
    return "?";
}

}  // namespace

void Builds::run_config_edit() {
    const std::string root = host_.root();
    if (root.empty()) return host_.notify("Open a folder first");
    const std::string path = root + "/" + kRunConfigs;
    if (fs_kind(path) != 1) {
        // (What blit knows already: the Debug tab's program, arguments and
        // folder, else the program the build made, else build/NAME.)
        std::string program, args, cwd;
        host_.debug_target(&program, &args, &cwd);
        if (program.empty()) program = build_program();
        auto within = [&](const std::string& p) { return p.starts_with(root + "/") ? p.substr(root.size() + 1) : p; };
        std::string name = std::string(root.substr(root.find_last_of('/') + 1));
        if (!program.empty()) name = program.substr(program.find_last_of('/') + 1);
        const std::string rel = program.empty() ? "build/" + name : within(program);
        std::string list;
        for (const std::string& a : command_words(args)) list += std::string(list.empty() ? "" : ", ") + json::quoted(a);
        const std::string dir = cwd.empty() || cwd == root ? std::string(".") : within(cwd);
        // (Built first by the folder's build: a preset's is "Build (debug)".)
        std::string build;
        for (const BuildTask& t : s_->tasks)
            if (!t.config && (t.name == "Build" || t.name.starts_with("Build (")) && (build.empty() || t.def)) build = t.name;
        // (Firmware, a cross compiler's: a board to fill in, its chip as the
        // project names it, its ELF the program; its probe then chosen.)
        const std::string chip = firmware_chip(root, program.empty() ? root + "/" + rel : program);
        const bool board = !chip.empty();
        const std::string text = "{\n  \"configurations\": [\n    {\n      \"name\": " + json::quoted(name) + ",\n      \"program\": " + json::quoted(rel) +
                                 ",\n      \"args\": [" + list + "],\n      \"env\": {},\n      \"cwd\": " + json::quoted(dir) + (build.empty() ? "" : ",\n      \"build\": " + json::quoted(build)) +
                                 (board ? ",\n      \"board\": {\n        \"chip\": " + json::quoted(chip == "?" ? std::string() : chip) + ",\n        \"elf\": " + json::quoted(rel) + "\n      }"
                                        : std::string()) +
                                 "\n    }\n  ]\n}\n";
        std::string why;
        if (!fs_mkdirs(root + "/.blit", &why) || !fs_write(path, text, &why)) return host_.notify("Cannot write " + path + ": " + why);
        if (board) host_.notify(std::string(chip == "?" ? "A board for firmware: its chip to fill in" : "A board for " + chip) + "; \"Choose the probe\" gives it the one plugged in");
    }
    host_.open_path(path);
}

const std::string& Builds::lacks(const BuildTask& t) {
    std::string host, there;
    split_remote(s_->root, &host, &there);
    missing_note(t.install, host);
    return t.missing;
}

void Builds::build_changed() {
    s_->looked = false;
    s_->again = s_->looking;
    host_.redraw();
}

// (Tests and blit.build.tasks(): the folder looked at now, and waited for.)
void Builds::build_settle() {
    State& u = *s_;
    for (int round = 0; round < 2; ++round) {
        build_follow();
        if (u.worker.joinable()) u.worker.join();
        build_sync();
    }
}

std::vector<BuildTask> Builds::build_tasks() {
    build_settle();
    return s_->tasks;
}

std::vector<std::string> Builds::env_values(const std::string& run, std::string* whose) const {
    std::vector<std::string> out;
    for (const BuildTask& t : s_->tasks) {
        for (const std::string& e : t.env)
            if (std::ranges::find(out, e) == out.end()) out.push_back(e);
        if (whose && whose->empty() && t.name == run && !t.env.empty()) *whose = t.name;
    }
    if (const BuildTask* c = run_config(); whose && whose->empty() && c) *whose = c->name;
    return out;
}

bool Builds::run_clean_again(const std::string& name) {
    build_settle();
    for (size_t i = 0; i < s_->tasks.size(); ++i)
        if (s_->tasks[i].name + " (clean)" == name) return run_clean(static_cast<int>(i), {}), true;
    return false;
}

// A command run in the build's output terminal: in the terminals' split
// below the text (appterm.cpp: shown again if it was hidden, made the first
// time), used again after (a run still going there is ended). A long
// task's has a tab of its own there, which the next run leaves alone. The
// keyboard stays where it was. Its output is read with init.lua's patterns
// that `problems` names (all of them, when it names none).
u64 Builds::build_command(const std::string& dir, const std::string& cmd, const std::string& title, const std::vector<std::string>& problems, const BuildTask* task) {
    State& u = *s_;
    const bool lasting = task && task->lasting;
    const u64 near = u.term && host_.editor_of(u.term) ? u.term : u.doc;  // (the last run's split, wherever it was moved to)
    const u64 old = !lasting && u.term && host_.editor_of(u.term) ? u.term : 0;
    const State::Run* prev = u.run_of(old);
    const u64 old_order = prev ? prev->order : 0;  // (its problems' place, which this run's take once it has gone)
    if (u.first && !u.first->ended && u.first->doc == old) {  // (a build that something waited for, ended by this one: it is called off)
        host_.notify(title + " runs in place of " + u.first->task + ": " + u.first->what + " did not start");
        u.first_off("its build was called off");
    }
    std::vector<BuildProblem> carry;
    if (prev && task && !prev->running && prev->key == task_key(*task) && (prev->status >= 0 || prev->stopped))
        for (const BuildProblem& q : u.problems)
            if (!q.path.empty() && q.severity != 1 && std::ranges::any_of(prev->files, [&](const auto& f) { return f.second == q.group; })) carry.push_back(q);
    ++u.opening;
    const u64 doc = host_.open_run(near, old, dir, cmd, title, problems, task);
    --u.opening;
    if (const State::Run* still = doc ? u.run_of(old) : nullptr; still && still->running) {  // (its tab was not there to close: ended all the same)
        host_.term_stop(old, true);
        build_forget(old);
    }
    if (u.chain || !u.watched.empty()) wake();
    u.carry = std::move(carry);
    u.carry_doc = doc;
    if (doc) {
        State::Run r;
        r.doc = doc;
        r.name = title;
        r.lasting = lasting;
        r.started_ns = now_ns();
        r.started_at = static_cast<i64>(std::time(nullptr));
        r.dir = dir;
        // (A task that runs a simulator is a simulation, said or not: simrun.hpp.)
        if (task) r.key = task_key(*task), r.kind = task->kind.empty() && !sim_tool(cmd).empty() ? "simulation" : task->kind, r.cmd = cmd;
        else r.line = cmd;
        if (task && task->service) {
            r.service = true;
            r.ready = !task->ready.any();
            r.ready_text = ready_words(task->ready);
            if (!r.ready) {
                if (!task->ready.output.empty()) r.prints = std::make_shared<Regex>(task->ready.output);
                r.wait = std::make_shared<ServiceWait>(task->ready, u.root, project_env(u.root, 0).vars, wake);
            }
        }
        const std::string kind = r.kind;
        const i64 started_at = r.started_at;
        std::string on;
        if (std::string there; !split_remote(dir, &on, &there)) on.clear();
        running_jobs().begin({.name = r.name.empty() ? std::string("build") : r.name,
                              .kind = "task",
                              .machine = on,
                              .key = "run " + std::to_string(doc),
                              .progress = [this, doc] { return build_run_words(doc); },
                              .live = [this, doc] { const State::Run* const now = s_->run_of(doc); return now && now->running; },
                              .stop = [this, doc] { build_stop_run(doc); }});
        const std::string key = r.key;
        // (In the Problems tab, in the place of the run it replaced, if that
        // has gone: a long task's last run, or the terminal's; else last.)
        r.order = u.take_order ? u.take_order : old && !u.run_of(old) ? old_order : 0;
        if (!r.order) r.order = ++u.orders;
        // (An earlier run of the same task, its tab still open elsewhere:
        // its problems go, the new run's are the task's.)
        if (!r.key.empty() && !lasting) {
            const size_t was = u.runs.size();
            for (State::Run& x : u.runs)
                if (x.key == r.key && x.doc != doc && !x.running && !x.lasting) u.drop(x, &c_.errors, &c_.warnings);
            std::erase_if(u.runs, [&](const State::Run& x) { return x.key == r.key && x.doc != doc && !x.running && !x.lasting; });
            if (u.runs.size() != was) ++c_.prob_gen;
        }
        u.runs.push_back(std::move(r));
        if (!lasting) u.term = doc;
        if (task) host_.script_build_event(false, task->name, kind, cmd, 0, 0, 0, false, 0);
        if (!key.empty()) host_.fpga_began(doc, key, kind, cmd, dir, started_at);
    }
    u.doc = doc;
    u.dir = dir;
    u.running = doc != 0;
    u.last_status = -1;
    u.last_missing.clear();
    u.last_name = title;
    u.last_key.clear();
    u.take_order = 0;
    u.summary.clear();
    u.progress = {};
    u.steps = {};
    u.said.clear();
    u.unrun = false;
    u.sizes_before.clear();
    // (The problems of the run this one replaced went with its tab; a
    // file's read go now: this run's take their place.)
    u.drop(u.held_read, &c_.errors, &c_.warnings);
    u.read_from.clear();
    ++c_.prob_gen;
    ++c_.gen;
    host_.redraw();
    return doc;
}

u64 Builds::build_run_on(const std::string& row, const std::string& dir, const BuildTask& task) {
    const u64 doc = build_command(dir, task.cmd, task.name, task.problems, &task);
    if (doc) s_->last_key = row;  // (how it goes shows on that row)
    return doc;
}

void Builds::build_note(const std::string& row, const std::string& words) {
    State& u = *s_;
    if (u.running) return host_.notify(words);  // (the row and the button say how that run goes)
    u.last_key = row;
    u.summary = words;
    u.unrun = true;
    u.progress = {};
    u.steps = {};
    u.said.clear();
    ++c_.gen;
    host_.redraw();
}

const SyncRules& Builds::sync_rules() const {
    static const SyncRules kNone;
    return s_->root == host_.root() ? s_->sync : kNone;
}

std::string Builds::boards_root() const {
    const std::string root = host_.root();
    return sync_rules().here ? sync_folder(root, s_->sync) : root;
}

const BuildTask* Builds::board_config() {
    State& u = *s_;
    const std::string root = host_.root();
    if ((!u.looked || u.root != root) && !is_remote(root)) build_settle();
    if (const BuildTask* c = run_config(); c && c->board.set) return c;
    for (const BuildTask& t : u.tasks)
        if (t.config && t.board.set && u.root == root) return &t;
    // (None has one: an ESP-IDF or PlatformIO project's own, its Flash
    // task's, the Run button's if it is one.)
    const BuildTask* own = nullptr;
    for (const BuildTask& t : u.tasks)
        if (t.action == "flash" && t.board.set && u.root == root && (!own || task_key(t) == u.current)) own = &t;
    return own;
}

// (The Run button's first, if its board is on that port; the port as
// SerialTab::is takes it: the USB serial number, or the device a path is,
// on the project's machine.)
const BuildTask* Builds::board_config_on(const SerialPortId& port) {
    State& u = *s_;
    const std::string root = host_.root();
    if ((!u.looked || u.root != root) && !is_remote(root)) build_settle();
    if (u.root != root) return nullptr;
    std::string host, there;
    split_remote(root, &host, &there);
    if (port.host != host) return nullptr;
    std::string dev;
    auto on = [&](const Board& b) {
        if (!port.serial.empty() && b.probe == port.serial) return true;
        if (b.port.empty() || port.path.empty()) return false;
        if (b.port == port.path) return true;
        if (!host.empty()) return false;  // (a path there is not one to look at here)
        if (dev.empty()) dev = serial_device(port.path);
        return serial_device(b.port) == dev;
    };
    if (const BuildTask* c = run_config(); c && c->board.set && on(c->board)) return c;
    for (const BuildTask& t : u.tasks)
        if (t.config && t.board.set && on(t.board)) return &t;
    return nullptr;
}

// The folder's build: its default Build task (a preset's "Build (debug)"
// too), not the run configuration the Run button may have chosen, so that
// "Build the project" only ever builds.
int Builds::default_task() {
    State& u = *s_;
    if (!u.looked && !is_remote(host_.root())) build_settle();
    int at = -1;
    for (int pass = 0; pass < 3 && at < 0; ++pass)
        for (size_t i = 0; i < u.tasks.size() && at < 0; ++i) {
            const BuildTask& b = u.tasks[i];
            if (builds_project(b) && (pass == 0 ? b.def : pass == 1 ? task_key(b) == u.current : true)) at = static_cast<int>(i);
        }
    if (at < 0) {  // (no build of its own: the Run button's task, when that is no run, nor a simulation)
        for (size_t i = 0; i < u.tasks.size() && at < 0; ++i)
            if (!u.tasks[i].config && u.tasks[i].kind != "simulation" && task_key(u.tasks[i]) == u.current) at = static_cast<int>(i);
    }
    return at;
}

void Builds::build_default() {
    if (const std::string why = run_refused("the build"); !why.empty()) return host_.notify(why, 1);
    const int at = default_task();
    if (at < 0) {
        host_.notify("Nothing here builds: the Build tab lists what this folder has", 1);
        if (!host_.panel_px()) host_.panel_toggle();
        host_.panel_show_build();
        return;
    }
    build_run(at);
}

// A task of the Build tab's (-1: the one the Run button runs).
void Builds::build_run(int index, const std::string& chosen) {
    State& u = *s_;
    // (The tasks known may still be another folder's, and its machine out of
    // reach: nothing of that folder is run in this one's place. A row is
    // found again by its name where the folder was read meanwhile.)
    const BuildTask* const row = index >= 0 && static_cast<size_t>(index) < u.tasks.size() ? &u.tasks[static_cast<size_t>(index)] : nullptr;
    const std::string key = row ? task_key(*row) : std::string(), name = row ? row->name : std::string("Run");
    if (const std::string why = run_refused(name); !why.empty()) return host_.notify(why, 1);
    if (row) {
        const auto it = std::ranges::find_if(u.tasks, [&](const BuildTask& t) { return task_key(t) == key; });
        index = it == u.tasks.end() ? -1 : static_cast<int>(it - u.tasks.begin());
        if (index < 0) return host_.notify(name + " is no task of this folder", 1);
    } else if (u.tasks.empty()) {
        if (const std::string why = host_.machine_refuses(name, u.root, false); !why.empty()) return host_.notify(why, 1);
    }
    if (index < 0)
        for (size_t i = 0; i < u.tasks.size(); ++i)
            if (task_key(u.tasks[i]) == u.current) index = static_cast<int>(i);
    if (index < 0 || static_cast<size_t>(index) >= u.tasks.size()) {  // nothing to run: the tab says why
        if (!host_.panel_px()) host_.panel_toggle();
        host_.panel_show_build();
        return;
    }
    build_run_task(u.tasks[static_cast<size_t>(index)], chosen);
}

void Builds::build_run_task(BuildTask t, const std::string& chosen) {
    State& u = *s_;
    // (Only the Run button's own runs it, and Space on a row chooses it: a
    // task run from its row, a configure or the tests leave it as it was.)
    const std::string key = task_key(t);
    if (u.current.empty()) u.current = key;
    // (What it needs is not there: said, on its row too, and nothing run.)
    if (!t.missing.empty()) {
        build_note(key, t.missing);
        return host_.notify(lacks(t), 1);
    }
    // (Another tool's: run only in a trusted folder.)
    if (!host_.trusted_for(u.root, t)) return;
    // (The project's Python, looked for in the background: it waits for that.)
    if (u.python_waits == key) return;
    u.python_waits = key;
    if (!python_put(&t, [this, t, chosen, root = u.root] {
            if (s_->python_waits != task_key(t)) return;
            s_->python_waits.clear();
            if (s_->root == root) build_run_task(t, chosen);
        }))
        return;
    u.python_waits.clear();
    // (Blit's own: the board flashed, its serial monitor.)
    if (t.action == "flash") {
        ++c_.gen;
        host_.redraw();
        return host_.flash_task(t);
    }
    if (t.action == "monitor") return host_.firmware_monitor(t);
    // (A configuration with a board runs on the board: run, it is flashed
    // (not again when its image has not changed) and its console opened. A
    // program for another machine is never run here.)
    if (t.config && t.board.set && (t.before.empty() || t.system != "Run") && t.board.debug != "qemu" && t.board.debug != "renode" && t.launcher.empty()) {
        ++c_.gen;
        host_.redraw();
        run_config_take();
        host_.flash_task(t);
        if (!t.board.port.empty()) host_.firmware_monitor(t);
        return;
    }
    if (t.config && t.launcher.empty())
        if (const std::string m = foreign_elf(t.program); !m.empty()) {
            build_note(key, "a program for " + m);
            return host_.notify(t.program.substr(t.program.rfind('/') + 1) + " is a program for " + m + ", which " + machine_name({}) +
                                    " cannot run: Flash the board flashes it, and F5 debugs it with its board's debugger", 1);
        }
    if (chosen.empty()) {
        const bool asks = ask_first(t, [this, key](const std::string& cmd) {
            const std::vector<BuildTask>& tasks = s_->tasks;
            for (size_t k = 0; k < tasks.size(); ++k)
                if (task_key(tasks[k]) == key) return build_run(static_cast<int>(k), cmd);
        });
        if (asks) return;
    }
    // (A task that runs a flasher or a build's flash step, run by a script:
    // only while hardware is armed for scripts.)
    if (!may_run(t, chosen)) return;
    const std::string cmd = chosen.empty() ? task_command(t) : chosen;
    chain_off({});  // (a task that waited for a service: this one is run in its place)
    // What it needs first, then, if that went well, the task: in one shell,
    // but for the services, started before.
    const auto run = [this, t, key, cmd](const std::string& first) {
        const std::string all = first + cmd;
        const bool at_root = !first.empty();
        // (A finder's task that writes or reads the board through a tool of its
        // own, PlatformIO's upload: a serial tab on its port, a debug session on
        // its probe let go of it first, and have it back once it has ended, as
        // for blit's own flash.)
        if (t.board.set && !t.config && t.action.empty()) return host_.board_borrow(t, [this, t, key, all, at_root](const std::string& port) {
            build_run_now(t, key, t.port_option.empty() || port.empty() ? all : all + " " + t.port_option + " " + sh_word(port), true, at_root);
        });
        build_run_now(t, key, all, false, at_root);
    };
    if (task_needs(t).empty()) return run({});
    needs_first(t, t.name, {}, run);
}

// What is asked before a task is run, its command then given to `go`: which
// of its choices, its parameters, the call of a MATLAB function.
bool Builds::ask_first(const BuildTask& t, std::function<void(const std::string& cmd)> go) {
    // (Choices a command lists: listed off this thread, then asked for by poll.)
    if (!t.choices_from.empty()) {
        State& u = *s_;
        if (u.choosing) return true;
        u.choosing = true;
        u.choose_go = std::move(go);
        host_.notify("Listing what " + t.name + " can be given\xE2\x80\xA6");
        thread_start([wp = std::weak_ptr<State>(s_), root = u.root, key = task_key(t), name = t.name, sh = with_setup(t, t.choices_from)] {
            State::Choices c{root, key, {}, {}};
            std::string out;
            constexpr int kListMs = 300'000;  // (Bazel's first answer fetches its rules)
            const bool ok = fs_run(root, project_env_exports(project_env(root, 0).vars) + sh, &out, kListMs);
            c.list = choices_listed(out);
            if (!ok || c.list.empty()) {
                // (Its last words: what a tool that fails says of it.)
                std::string_view said = str_trim(out);
                if (const size_t nl = said.rfind('\n'); nl != std::string_view::npos) said.remove_prefix(nl + 1);
                c.why = "Nothing to choose for " + name + (said.empty() ? std::string() : ": " + std::string(said.substr(0, 200)));
            }
            const std::shared_ptr<State> sp = wp.lock();
            if (!sp) return;
            {
                std::lock_guard lock(sp->mu);
                sp->choices = std::move(c);
            }
            wake();
        }).detach();
        return true;
    }
    // (Files of no project: the one in front, saved, needs no asking; else the
    // only one there is, or which.)
    if (t.system == kLooseSystem) {
        if (const std::string file = host_.vars().file; loose_file(file)) {
            if (host_.save_file(file)) return false;
            host_.notify(file.substr(file.rfind('/') + 1) + " is not saved: it was not run", 1);
            return true;
        }
        if (t.choices.size() == 1) return go(t.choices.front().second), true;
    }
    if (!t.choices.empty()) {
        std::vector<std::string> names;
        for (const auto& [name, cmd] : t.choices) names.push_back(name);
        host_.choose_item(t.name, std::move(names), [this, go, t](int i) {
            if (i < 0 || static_cast<size_t>(i) >= t.choices.size()) return;
            BuildTask one = t;  // (and then what it takes, if it takes something)
            one.cmd = t.choices[static_cast<size_t>(i)].second;
            one.choices.clear();
            if (!ask_first(one, go)) go(one.cmd);
        });
        return true;
    }
    // (A just recipe that takes parameters: what follows its name, as a shell splits it.)
    if (!t.asks.empty()) {
        static std::map<std::string, std::string> typed_last;  // (by the task's folder and key)
        const std::string id = s_->root + "\n" + task_key(t);
        const auto was = typed_last.find(id);
        host_.ask_text(t.name + " takes " + t.asks, was != typed_last.end() ? was->second : std::string(), [go, id, cmd = t.cmd](const std::string& typed) {
            const std::string args = trimmed(typed);
            if (args.empty()) return;
            typed_last[id] = args;
            go(cmd + " " + args);
        });
        return true;
    }
    // (MATLAB's "Run the file" on a function that takes inputs: the call to
    // run asked for, as MATLAB's own editor asks, from the last one typed,
    // else its name and its inputs' names. Run with none, it only fails.)
    if (t.system == "MATLAB" && t.name == "Run the file" && t.cmd.find("${fileBasenameNoExtension}") != std::string::npos) {
        const std::string file = host_.vars().file;
        std::string text, name, inputs;
        if (file.ends_with(".m") && !is_remote(file) && fs_read(file, &text, 65536)) {
            for (size_t at = 0; at < text.size();) {
                size_t nl = text.find('\n', at);
                if (nl == std::string::npos) nl = text.size();
                const std::string l = trimmed(text.substr(at, nl - at));
                at = nl + 1;
                if (l.empty() || l[0] == '%') continue;
                if (l.starts_with("function ")) {
                    std::string sig = l.substr(9);
                    if (const size_t eq = sig.find('='); eq != std::string::npos && eq < sig.find('(')) sig = sig.substr(eq + 1);
                    const size_t open = sig.find('('), close = sig.find(')');
                    if (open != std::string::npos && close != std::string::npos && close > open + 1) {
                        name = trimmed(sig.substr(0, open));
                        inputs = trimmed(sig.substr(open + 1, close - open - 1));
                    }
                }
                break;
            }
        }
        if (!name.empty() && !inputs.empty() && inputs != "~") {
            static std::map<std::string, std::string> said;  // (the call last typed for each file)
            const auto was = said.find(file);
            host_.ask_text(name + " takes " + inputs + ": the call to run", was != said.end() ? was->second : name + "(" + inputs + ")",
                                  [go, file, base = t.cmd](const std::string& typed) {
                                      const std::string call = trimmed(typed);
                                      if (call.empty()) return;
                                      said[file] = call;
                                      const std::string in_quotes = sh_quote_inside(call);  // (in the command's '...')
                                      std::string c = base;
                                      c.replace(c.find("${fileBasenameNoExtension}"), 26, in_quotes);
                                      go(c);
                                  });
            return true;
        }
    }
    return false;
}

// What "Run the file" runs for the file in front. (On another machine, as
// the folder's files were when they were looked at: nothing is read there now.)
std::string Builds::file_command(const BuildTask& t) const {
    const std::string file = host_.vars().file;
    std::string host, there;
    if (!split_remote(s_->root, &host, &there)) return loose_command(s_->root, file);
    for (const auto& [name, cmd] : t.choices)
        if (there + "/" + name == file) return cmd;
    return loose_command(s_->root, file, true);
}

// CMake's build type, target and options, and Meson's type and target, as the
// Build tab has them, in their tasks' commands (`type`, `target`: these in
// place of its own; `target` is of the task's own system).
std::string Builds::with_choices(const BuildTask& t, const std::string& cmd, const std::string* type, const std::string* target) const {
    const State& u = *s_;
    if (t.system == "Meson") return with_meson(cmd, u.meson_type, target ? *target : u.meson_target);
    if (t.system != "CMake") return cmd;
    return with_cmake(cmd, type ? *type : u.cmake_type, target ? *target : u.cmake_target, with_gpu_archs(u.root, u.cmake_options), windows_system(remote_system(u.root)));
}

std::string Builds::task_command(const BuildTask& t) {
    State& u = *s_;
    const std::string cmd = t.system == kLooseSystem ? file_command(t) : t.cmd;
    if (!t.config && !t.python.empty()) {  // (the project's Python, where it is known and is not the one the finder saw)
        std::string python, host, there;
        const std::string root = folder_in(u.root, t.cwd);
        if (!host_.python_for(root, &python, {}) || python.empty() || python == sh_word((split_remote(root, &host, &there) ? there : root) + "/" + t.python)) return cmd;
        return with_python(cmd, t.python, python);
    }
    const std::string asked = with_choices(t, cmd);
    return t.config || t.system != "CMake" ? asked : cmake_asked(t.cwd.empty() ? u.root : std::string(), asked);
}

bool Builds::may_run(const BuildTask& t, const std::string& chosen) {
    if (!t.missing.empty()) return host_.notify(lacks(t), 1), false;
    if (!host_.trusted_for(s_->root, t)) return false;  // (another tool's: run only in a trusted folder)
    std::string tool = hardware_tool_in_shell(chosen.empty() ? t.cmd : chosen);
    if (tool.empty() && !t.program.empty()) tool = hardware_tool({t.program});
    return tool.empty() || host_.hardware_armed("run " + tool + " (the task " + t.name + ")");
}

// ---------------------------------------------------------------- what a task needs first

// `first`, of `go`: a line that runs the tasks needed, each in its folder,
// and ends in the task's own, to be put before its command ("" for none).
// `clean`: for a run in a copy of the project (`at` its folder there), which
// shares nothing with the services' shells: all of its tasks are in it.
bool Builds::needs_first(const BuildTask& t, const std::string& what, const std::string& clean, PlanFn go, std::function<void(const std::string&)> no) {
    State& u = *s_;
    const auto refuse = [&](const std::string& why) {
        if (!why.empty()) host_.notify(why, 1);
        if (no) no(why.empty() ? what + " did not start" : why);
        return false;
    };
    std::string noted;
    const TaskPlan plan = task_plan(u.tasks, t, [&](const BuildTask& s) {
        for (const State::Run& r : u.runs)
            if (r.service && r.running && r.key == task_key(s)) return r.ready ? ServiceNow::kUp : ServiceNow::kStarting;
        // (Its port already answers: a server started by hand, in a terminal.)
        if (s.ready.port && s.ready.url.empty() && s.ready.output.empty() && s.ready.command.empty() && s.ready.file.empty() && !is_remote(u.root) && port_answers(s.ready.port)) {
            noted = "Port " + std::to_string(s.ready.port) + " already answers: " + s.name + " was not started";
            return ServiceNow::kUp;
        }
        return ServiceNow::kDown;
    }, !clean.empty());
    if (!plan.error.empty()) return refuse(plan.error);
    std::vector<int> all = plan.first;
    for (const TaskPlan::Service& s : plan.services) {
        all.insert(all.end(), s.first.begin(), s.first.end());
        if (!s.running) all.push_back(s.task);
    }
    for (const int i : all)
        if (!may_run(u.tasks[static_cast<size_t>(i)])) return refuse({});
    if (!noted.empty()) host_.notify(noted);
    std::string host, there;  // (on another machine the command runs there: its folders without ssh://host)
    const std::string root = split_remote(u.root, &host, &there) ? there : u.root;
    const auto joined = [&](const std::vector<int>& first, const BuildTask& then, const std::string& at) {
        std::string line;
        if (first.empty()) return line;
        for (const int i : first) {
            const BuildTask& b = u.tasks[static_cast<size_t>(i)];
            line += "cd " + sh_word(folder_in(at, b.cwd)) + " && " + with_setup(b, clean.empty() ? task_command(b) : clean_task(b)) + " && ";
        }
        return line + "cd " + sh_word(folder_in(at, then.cwd)) + " && ";
    };
    const std::string first = joined(plan.first, t, clean.empty() ? root : clean);
    if (plan.services.empty()) return go(first), true;
    State::Chain c;
    for (const TaskPlan::Service& s : plan.services) {
        const BuildTask& b = u.tasks[static_cast<size_t>(s.task)];
        std::string before;
        if (!s.first.empty()) before = joined(s.first, b, root);
        c.steps.push_back({b, before + task_command(b), !before.empty()});
    }
    c.what = what;
    c.key = task_key(t);
    c.go = [go = std::move(go), first] { go(first); };
    c.no = std::move(no);
    chain_off({});
    u.chain = std::move(c);
    ++c_.gen;
    chain_step();
    return true;
}

// The services waited for, as far as they are now: the next one started,
// or, once the last answers, what waited for them.
void Builds::chain_step() {
    State& u = *s_;
    while (u.chain) {
        State::Chain& c = *u.chain;
        if (c.at >= c.steps.size()) {
            const std::function<void()> go = std::move(c.go);
            u.chain.reset();
            ++c_.gen;
            return go();
        }
        const std::string name = c.steps[c.at].task.name, key = task_key(c.steps[c.at].task);
        if (!c.doc) {
            for (const State::Run& r : u.runs)
                if (r.service && r.running && r.key == key) c.doc = r.doc;
            c.since = now_ns();
            if (!c.doc) {
                const State::Chain::Step step = c.steps[c.at];
                const u64 was = u.doc;
                build_run_now(step.task, key, step.cmd, false, step.at_root);
                if (!u.chain) return;
                if (!u.doc || u.doc == was) return chain_off("Cannot start " + name, 1);
                u.chain->doc = u.doc;
            }
            continue;
        }
        const State::Run* r = u.run_of(c.doc);
        if (!r) return chain_off(name + " was closed", 1);
        if (!r->running) return chain_off(name + (r->stopped ? std::string(" was stopped") : " ended (" + (r->missing.empty() ? ended_words(r->status) : r->missing) + ") before it was ready"), 1);
        if (r->ready) {
            ++c.at;
            c.doc = 0;
            continue;
        }
        if (!r->trouble.empty()) return chain_off(r->trouble + ", which says when " + name + " is ready", 1);
        const u32 most = c.steps[c.at].task.ready.timeout_s;
        if (now_ns() - c.since > static_cast<u64>(most) * 1'000'000'000ull)
            return chain_off(name + " was not ready within " + std::to_string(most) + " s (waited for " + r->ready_text + ")", 1);
        return;
    }
}

// What waited for services is not to run: why, said ("": nothing to say).
void Builds::chain_off(const std::string& why, int level) {
    State& u = *s_;
    if (!u.chain) return;
    const State::Chain c = std::move(*u.chain);
    u.chain.reset();
    ++c_.gen;
    host_.redraw();
    if (!why.empty()) host_.notify(why + ": " + c.what + " did not start", level);
    if (c.no) c.no(why.empty() ? "it was called off" : why);
}

// The services that are being waited for: whether each answers now.
void Builds::service_look() {
    State& u = *s_;
    for (State::Run& r : u.runs) {
        if (!r.wait || !r.running) continue;
        if (r.trouble.empty() && !(r.trouble = r.wait->problem()).empty()) host_.notify(r.trouble + ", which says when " + r.name + " is ready", 1);
        if (!r.wait->answers()) continue;
        if (r.prints) {
            TermLines lines;
            if (!host_.term_lines(r.doc, &lines)) continue;
            bool said = false;
            each_line(lines.text, [&](std::string_view l) { said = said || r.prints->search(l); });
            if (!said) continue;
        }
        r.ready = true;
        r.wait.reset();
        ++c_.gen;
        host_.redraw();
    }
    chain_step();
}

// ---------------------------------------------------------------- run again as files change

void Builds::watch_look() {
    State& u = *s_;
    const State::Run* const at = u.run_of(u.term);
    const bool busy = u.chain || u.first || (at && at->running);
    for (size_t i = 0; i < u.watched.size(); ++i) {
        State::Watched& w = u.watched[i];
        const State::Run* run = nullptr;  // (its last)
        for (const State::Run& r : u.runs)
            if (r.key == w.key) run = &r;
        if (TaskWatch::Burst b; w.watch->take(&b)) {
            // (Changed while it ran, or just after: by itself, most likely.
            // A formatter comes to rest, as it writes what is there already;
            // a task that writes something new each time would never.)
            constexpr u64 kLate = 400'000'000;
            const bool own = run && w.times && b.began >= run->started_ns && (run->running || b.began <= run->ended_ns + kLate) &&
                             std::ranges::none_of(b.files, [&](const std::string& f) { return host_.file_open(w.root + "/" + f); });
            w.own = own ? w.own + 1 : 0;
            if (w.own >= 5) {
                host_.notify(w.name + " changes the files it is run again for (" + b.files.front() + "): it is not any more", 1);
                u.watched.erase(u.watched.begin() + static_cast<std::ptrdiff_t>(i));
                ++c_.gen;
                host_.redraw();
                return;
            }
            w.due = true;
        }
        if (!w.due || busy || w.root != u.root) continue;
        if (run && run->running && !run->service) continue;  // (a long task: once it has ended. A service is started afresh.)
        for (size_t k = 0; k < u.tasks.size(); ++k)
            if (task_key(u.tasks[k]) == w.key) {
                w.due = false;
                ++w.times;
                build_run(static_cast<int>(k), w.chosen);
                return wake();  // (and the others, in their turn)
            }
    }
}

bool Builds::build_watch(const std::string& key, const std::string& globs) {
    State& u = *s_;
    const std::vector<std::string> list = watch_globs(globs);
    const auto t = std::ranges::find_if(u.tasks, [&](const BuildTask& b) { return task_key(b) == key; });
    if (t == u.tasks.end() || std::ranges::none_of(list, [](const std::string& g) { return !g.starts_with('!'); })) return false;
    const auto begin = [this, key, name = t->name, globs = trimmed(globs), list](const std::string& chosen) {
        State& v = *s_;
        std::erase_if(v.watched, [&](const State::Watched& w) { return w.key == key && w.root == v.root; });
        State::Watched w;
        w.root = v.root, w.key = key, w.name = name, w.globs = globs, w.chosen = chosen;
        w.watch = std::make_unique<TaskWatch>(v.root, list, wake);
        v.watched.push_back(std::move(w));
        v.watch_last[v.root + "\n" + key] = globs;
        ++c_.gen;
        host_.redraw();
        host_.notify(name + " is run again as " + globs + " change" + (list.size() == 1 ? "s" : ""));
    };
    if (!t->action.empty()) return host_.notify(t->name + " is done by blit itself: it is not run again as files change", 1), false;
    if (!may_run(*t)) return false;
    if (!ask_first(*t, begin)) begin({});
    return true;
}

void Builds::build_watch_pick() {
    State& u = *s_;
    build_settle();
    std::vector<std::string> keys, names;
    for (const BuildTask& t : u.tasks) {
        if (!t.action.empty()) continue;
        const State::Watched* w = u.watch_of(task_key(t));
        keys.push_back(task_key(t));
        names.push_back(t.system + ": " + t.name + (w ? "  (on " + w->globs + ")" : std::string()));
    }
    if (keys.empty()) return host_.notify("Nothing here to run: the Build tab lists what this folder has", 1);
    // (The Run button's first: what is run most.)
    if (const auto cur = std::ranges::find(keys, u.current); cur != keys.end()) {
        const auto n = cur - keys.begin();
        std::rotate(keys.begin(), cur, cur + 1);
        std::rotate(names.begin(), names.begin() + n, names.begin() + n + 1);
    }
    host_.choose_item("Rerun when files change", names, [this, keys](int i) {
        if (i < 0 || static_cast<size_t>(i) >= keys.size()) return;
        State& v = *s_;
        const std::string key = keys[static_cast<size_t>(i)], name = key.substr(key.find('\t') + 1);
        // What it was last asked to watch, else its own "watch", else files as the one in front.
        std::string globs;
        for (const BuildTask& t : v.tasks)
            if (task_key(t) == key)
                for (const std::string& g : t.watch) globs += (globs.empty() ? "" : " ") + g;
        if (const auto was = v.watch_last.find(v.root + "\n" + key); was != v.watch_last.end()) globs = was->second;
        if (globs.empty()) {
            const std::string file = host_.vars().file, leaf = file.substr(file.rfind('/') + 1);
            const size_t dot = leaf.rfind('.');
            globs = dot == std::string::npos || dot == 0 ? "**/*" : "**/*" + leaf.substr(dot);
        }
        host_.ask_text("Files that rerun " + name, globs, [this, key](const std::string& typed) -> std::string {
            return trimmed(typed).empty() || build_watch(key, typed) ? std::string() : "No files to watch in \"" + trimmed(typed) + "\"";
        });
    });
}

void Builds::build_watch_end_pick() {
    State& u = *s_;
    if (u.watched.empty()) return host_.notify("No task is run again as files change");
    const auto end = [this](size_t i) {
        State& v = *s_;
        if (i >= v.watched.size()) return;
        host_.notify(v.watched[i].name + " is not run again any more");
        v.watched.erase(v.watched.begin() + static_cast<std::ptrdiff_t>(i));
        ++c_.gen;
        host_.redraw();
    };
    if (u.watched.size() == 1) return end(0);
    std::vector<std::string> names;
    for (const State::Watched& w : u.watched) names.push_back(w.name + "  (on " + w.globs + ")");
    names.emplace_back("All of them");
    host_.choose_item("Stop rerunning", names, [this, end](int i) {
        if (i < 0) return;
        if (static_cast<size_t>(i) < s_->watched.size()) return end(static_cast<size_t>(i));
        s_->watched.clear();
        ++c_.gen;
        host_.redraw();
        host_.notify("No task is run again as files change any more");
    });
}

// ---------------------------------------------------------------- a clean environment

// A task's command in a copy of the project where nothing is built yet.
std::string Builds::clean_task(const BuildTask& t) {
    State& u = *s_;
    if (t.system == kLooseSystem) return file_command(t);
    return with_choices(t, build_from_nothing(u.root, t));
}

void Builds::run_clean(int index, const std::string& chosen) {
    State& u = *s_;
    const std::string was = u.root;
    if (const std::string why = run_refused("the clean run"); !why.empty()) return host_.notify(why, 1);
    if (u.root != was) return host_.notify("The folder's tasks were read again: choose the one to run clean", 1);  // (`index` was another folder's)
    if (index < 0 || static_cast<size_t>(index) >= u.tasks.size()) return;
    const BuildTask t = u.tasks[static_cast<size_t>(index)];
    if (t.service) return host_.notify(t.name + " goes on running: a task that needs it can be run in a clean environment", 1);
    if (!t.action.empty() || t.board.set) return host_.notify(t.name + " is for a board: only what builds and runs here has a clean environment", 1);
    if (windows_system(remote_system(u.root))) return host_.notify("blit makes no clean environment on a Windows machine", 1);
    if (chosen.empty() && ask_first(t, [this, key = task_key(t)](const std::string& cmd) {
            for (size_t k = 0; k < s_->tasks.size(); ++k)
                if (task_key(s_->tasks[k]) == key) return run_clean(static_cast<int>(k), cmd);
        }))
        return;
    if (!may_run(t, chosen)) return;
    std::string host, there;
    const bool remote = split_remote(u.root, &host, &there);
    const std::string root = remote ? there : u.root;
    const char* tmp = remote ? nullptr : std::getenv("TMPDIR");
    std::string in = tmp && *tmp ? tmp : "/tmp";
    while (in.size() > 1 && in.ends_with('/')) in.pop_back();
    CleanRun r;
    r.root = root;
    r.copy = in + "/blit-clean-" + std::to_string(::getpid()) + "-" + std::to_string(++u.cleans);
    const std::string at = clean_folder(r.copy);
    // What the project itself says it needs.
    const ProjectEnv env = project_env(u.root, 0);
    const CleanNeeds needs = read_clean_needs(u.root);
    r.vars = env.vars, r.keep = needs.keep, r.path = needs.path;
    std::string home;
    if (!project_env_get(env.all, "HOME", &home) && !remote)
        if (const char* h = std::getenv("HOME")) home = h;
    for (std::string& d : r.path)
        if (d.starts_with("~/")) d = home + d.substr(1);
        else if (!d.starts_with('/')) d = at + "/" + d;  // (a folder of the project's: the copy's)
    r.path.insert(r.path.end(), env.path.begin(), env.path.end());
    std::vector<std::string> shell = env.all;
    if (shell.empty() && !remote)
        for (char** e = environ; *e; ++e) shell.emplace_back(*e);
    r.left = clean_left_out(shell, r);
    chain_off({});
    needs_first(t, t.name, at, [this, t, r, at, root, chosen](const std::string& first) mutable {
        std::string task = first.empty() && !t.cwd.empty() ? "cd " + sh_word(folder_in(at, t.cwd)) + " && " : first;
        TaskVars vars = host_.vars();
        const auto moved = [&](std::string s) {  // (the project's folder, as its copy)
            for (size_t i = 0; (i = s.find(root, i)) != std::string::npos; i += at.size()) {
                const size_t end = i + root.size();
                const bool whole = end >= s.size() || !(std::isalnum(static_cast<unsigned char>(s[end])) || s[end] == '_' || s[end] == '-' || s[end] == '.');
                if (whole) s.replace(i, root.size(), at);
            }
            return s;
        };
        vars.file = moved(vars.file), vars.workdir = moved(vars.workdir);
        r.task = moved(with_setup(t, with_vars(task + (chosen.empty() ? clean_task(t) : chosen), vars)));
        BuildTask run = t;
        run.name = t.name + " (clean)";
        run.before.clear(), run.needs.clear();
        run.cmd = r.task;
        const u64 doc = build_command(s_->root, clean_command(r), run.name, run.problems, &run);
        if (!doc) return;
        s_->last_key = task_key(run);
        if (State::Run* x = s_->run_of(doc)) x->clean_copy = at, x->clean_cwd = t.cwd, x->clean_left = r.left, x->line = std::exchange(x->cmd, r.task);
    });
}

// One that failed: what the shell had that it had not.
void Builds::clean_ended(u64 doc, int status) {
    State& u = *s_;
    const State::Run* r = u.run_of(doc);
    if (!r || r->clean_copy.empty() || r->stopped) return;
    const std::string name = r->name.substr(0, r->name.rfind(" (clean)"));
    if (status == 0) return host_.notify(name + " works in a clean environment");
    TermLines out;
    std::vector<std::string> why;
    if (host_.term_lines(doc, &out)) {
        const ProjectEnv env = project_env(u.root, 0);
        std::string path;
        if (!project_env_get(env.all, "PATH", &path) && !is_remote(u.root))
            if (const char* own = std::getenv("PATH")) path = own;
        std::string host, there;
        const std::string prefix = split_remote(u.root, &host, &there) ? remote_prefix(host) : std::string();
        CleanLook look;
        look.where = [&](const std::string& program) {
            for (const std::string_view d : str_split(path, ':'))
                if (d.starts_with('/') && fs_kind(prefix + std::string(d) + "/" + program) == 1) return std::string(d);
            return std::string();
        };
        look.has = [&](const std::string& file) {
            std::string f = file;
            if (f.starts_with(r->clean_copy + "/")) f = f.substr(r->clean_copy.size() + 1);
            if (f.starts_with('/')) return false;
            return fs_kind(u.root + "/" + f) != 0 || (!r->clean_cwd.empty() && fs_kind(u.root + "/" + r->clean_cwd + "/" + f) != 0);
        };
        why = clean_findings(out.text, r->clean_left, look);
    }
    std::string text = name + " fails in a clean environment";
    for (size_t i = 0; i < why.size() && i < 3; ++i) text += (i ? "; " : ": ") + why[i];
    if (why.size() > 3) text += "; and " + std::to_string(why.size() - 3) + " more";
    host_.notify(text, 1);
}

void Builds::build_clean() {
    const int at = default_task();
    if (at < 0) return host_.notify("Nothing here builds: the Build tab lists what this folder has", 1);
    run_clean(at, {});
}

void Builds::build_clean_pick() {
    build_settle();
    std::vector<std::string> keys, names;
    for (const BuildTask& t : s_->tasks) {
        if (t.service || !t.action.empty() || t.board.set) continue;
        keys.push_back(task_key(t));
        names.push_back(t.system + ": " + t.name);
    }
    if (keys.empty()) return host_.notify("Nothing here to run: the Build tab lists what this folder has", 1);
    host_.choose_item("Run in a clean environment", names, [this, keys](int i) {
        if (i < 0 || static_cast<size_t>(i) >= keys.size()) return;
        for (size_t k = 0; k < s_->tasks.size(); ++k)
            if (task_key(s_->tasks[k]) == keys[static_cast<size_t>(i)]) return run_clean(static_cast<int>(k), {});
    });
}

// A task run, its command as it is to be; on_board: with its board borrowed.
void Builds::build_run_now(const BuildTask& t, const std::string& key, const std::string& cmd, bool on_board, bool at_root) {
    State& u = *s_;
    if (t.lasting) {  // a long task run again: its last run's tab goes (one still going is ended, asked first once it has run a while)
        u64 was = 0;
        for (const State::Run& r : u.runs)
            if (r.lasting && r.key == key) {
                const u64 ran = now_ns() - r.started_ns;
                if (r.running && !r.service && ran > kAskAfterNs && !host_.confirm(r.name + " has been running for " + clock_text(ran) + ". End it and run it again?", "Run again"))
                    return void(on_board ? host_.board_run(0) : void());
                was = r.doc;
            }
        const State::Run* last = u.run_of(was);
        const u64 order = last ? last->order : 0;  // (its problems' place in the Problems tab: the next run's)
        if (was && !host_.close_tab(was)) {  // (closed with its program; else its tab is in the hidden split: ended there)
            host_.term_stop(was, true);
            build_forget(was);
        }
        if (!u.run_of(was)) u.take_order = order;
    }
    const TaskVars vars = host_.vars();
    const u64 doc = build_command(at_root ? u.root : with_vars_plain(folder_in(u.root, t.cwd), vars), with_setup(t, with_vars(cmd, vars)), t.name, t.problems, &t);
    if (on_board) host_.board_run(doc);
    u.last_key = key;  // (how it goes shows on its row)
    if (const auto it = u.sizes.find(u.last_key); it != u.sizes.end()) u.sizes_before = it->second;
    run_config_take();
}

// The Run button's task, as a session keeps it; and one a session brings
// back. One for a folder not looked at yet waits there: build_sync() keeps
// it if the folder has it, and chooses as it always does if not.
std::string Builds::build_program() {
    State& u = *s_;
    // (Looked for again as the folder or its runs change, and every few
    // seconds while asked for: a build in a terminal of the user's own.)
    // (The folder worked in, whether or not its tasks have been looked at yet.)
    const std::string root = host_.root();
    if (u.program_stale(root)) u.program_put({built_program(root), root, u.ended});
    return u.program;
}

// The same for what is drawn, which asks for it each frame: looked for on a
// worker, as a large build folder takes a while to go through, and the last
// answer given until then. (A new folder's, and after a run, waited for a
// moment: a small one's is known at once.)
std::string Builds::build_program_seen() {
    State& u = *s_;
    const std::string root = host_.root();
    if (u.program_stale(root) && !u.making) {
        const bool first = u.program_for != root || u.program_gen != u.ended;
        u.making = true;
        if (u.program_worker.joinable()) u.program_worker.join();  // (it has given its answer)
        u.program_worker = jthread_start([&u, root, gen = u.ended](std::stop_token stop) {
            std::string found = built_program(root, stop);
            {
                std::lock_guard lock(u.mu);
                u.made = State::Made{std::move(found), root, gen};
            }
            u.made_cv.notify_all();
            wake();
        });
        if (first) {
            std::unique_lock lock(u.mu);
            u.made_cv.wait_for(lock, std::chrono::milliseconds(20), [&] { return u.made.has_value(); });
        }
        program_take();
    }
    return u.program_for == root ? u.program : std::string();
}

// What that look found, taken in. True: it is another program than before.
bool Builds::program_take() {
    State& u = *s_;
    std::optional<State::Made> m;
    {
        std::lock_guard lock(u.mu);
        m.swap(u.made);
    }
    if (!m) return false;
    u.making = false;
    const bool other = m->program != u.program || m->root != u.program_for;
    u.program_put(std::move(*m));
    return other;
}

std::string Builds::build_chosen() const { return s_->current; }

bool Builds::build_chosen_auto() const { return s_->current_auto; }

void Builds::build_choose(const std::string& key) {
    State& u = *s_;
    if (key.empty()) return;
    if (key == u.current) return void(u.current_auto = false);
    if (u.looked && u.root == host_.root() && std::ranges::none_of(u.tasks, [&](const BuildTask& t) { return task_key(t) == key; })) return;
    u.current = key;
    u.current_auto = false;
    u.sel = ~0u;
    run_config_take();
    ++c_.gen;
    host_.redraw();
}

bool Builds::run_config_choose(const std::string& name) {
    for (const BuildTask& t : s_->tasks)
        if (t.config && t.name == name) return build_choose(task_key(t)), true;
    return false;
}

std::string Builds::run_command(u64 doc) const {
    const State::Run* r = s_->run_of(doc);
    return r ? r->cmd : std::string();
}

bool Builds::run_with_args(const std::string& args) {
    State& u = *s_;
    build_settle();
    for (size_t i = 0; i < u.tasks.size(); ++i) {
        BuildTask& t = u.tasks[i];
        if (!t.config || task_key(t) != u.current) continue;
        // (Its line is its program and then its arguments: those put in theirs' place, for this run.)
        const BuildTask was = t;
        const std::string tail = t.args.empty() ? std::string() : " " + t.args;
        std::string base = t.cmd;
        if (!tail.empty() && base.ends_with(tail)) base.resize(base.size() - tail.size());
        t.args = args;
        t.cmd = base + (args.empty() ? "" : " " + args);
        const std::string key = task_key(was);
        build_run(static_cast<int>(i));
        if (i < u.tasks.size() && task_key(u.tasks[i]) == key) u.tasks[i] = was;
        return true;
    }
    return false;
}

bool Builds::build_run_named(const std::string& name, bool choose) {
    State& u = *s_;
    build_settle();
    if (name.empty()) {
        if (u.current.empty()) return false;
        build_run(-1);
        return true;
    }
    for (size_t i = 0; i < u.tasks.size(); ++i)
        if (u.tasks[i].name == name || u.tasks[i].system + ": " + u.tasks[i].name == name) {
            if (choose) {
                u.current = task_key(u.tasks[i]);
                u.current_auto = false;
                run_config_take();
            }
            build_run(static_cast<int>(i));
            return true;
        }
    return false;
}

// Stop: the last run's program ended, its tab kept with what it wrote and
// the problems found in it (term_stop; build_ended once it has). A long
// task that has run a while is asked about first; a second Stop, for a
// program that would not end, kills it.
void Builds::build_stop() {
    State& u = *s_;
    State::Run* r = u.run_of(u.doc);
    if (!u.running || !r || !r->running) return;
    const u64 ran = now_ns() - r->started_ns;
    if (r->lasting && !r->service && !r->stopped && ran > kAskAfterNs && !host_.confirm(r->name + " has been running for " + clock_text(ran) + ". Stop it?", "Stop")) return;
    r = u.run_of(u.doc);  // (the box may have let anything happen meanwhile)
    if (!r || !r->running) return;
    const bool again = r->stopped;
    r->stopped = true;
    host_.term_stop(u.doc, again);
    u.first_off("its build was called off");  // (and what waited for it)
    ++c_.prob_gen;  // (its heading in the Problems tab: stopping)
    ++c_.gen;
    host_.redraw();
}

void Builds::build_stop_run(u64 doc) {
    State& u = *s_;
    if (doc == u.doc && u.running) return build_stop();
    State::Run* r = u.run_of(doc);
    if (!r || !r->running) return;
    const u64 ran = now_ns() - r->started_ns;
    if (r->lasting && !r->service && !r->stopped && ran > kAskAfterNs && !host_.confirm(r->name + " has been running for " + clock_text(ran) + ". Stop it?", "Stop")) return;
    r = u.run_of(doc);  // (the box may have let anything happen meanwhile)
    if (!r || !r->running) return;
    host_.term_stop(doc, std::exchange(r->stopped, true));
    ++c_.prob_gen;
    ++c_.gen;
    host_.redraw();
}

void Builds::build_stop_pick() {
    std::vector<u64> docs;
    std::vector<std::string> names;
    for (const State::Run& r : s_->runs)
        if (r.running) {
            docs.push_back(r.doc);
            names.push_back(r.name + "  (" + clock_text(now_ns() - r.started_ns) + ")");
        }
    if (docs.empty()) return host_.notify("No task is running");
    if (docs.size() == 1) return build_stop_run(docs[0]);
    host_.choose_item("Stop", names, [this, docs](int i) {
        if (i >= 0 && static_cast<size_t>(i) < docs.size()) build_stop_run(docs[static_cast<size_t>(i)]);
    });
}

bool Builds::build_stop_named(const std::string& name) {
    State& u = *s_;
    State::Run* r = u.run_of(u.doc);
    if (!u.running || !r || !r->running || r->name != name) return false;
    const bool lasting = std::exchange(r->lasting, false);  // (the question a long task's Stop asks: a script's is not asked)
    build_stop();
    if (State::Run* now = u.run_of(u.doc)) now->lasting = lasting;
    return true;
}

// The build's program has ended (term_sync tells): what it made may change
// what the folder builds with (a build folder configured), so it is looked
// at again; and what git sees there (files written, or a repository made by
// a new project's git init). On another machine, the files it wrote are
// looked for there too, and git with them (ran_there).
bool Builds::build_left(u64 doc) const { return doc == s_->doc && s_->progress.left && !s_->progress.failed; }

void Builds::build_ended(u64 doc, int status, const std::string& missing) {
    host_.test_ended(doc);  // (a run of the tests: its reports read)
    State& u = *s_;
    ++u.ended;  // (what it made: built_program looks again)
    // (A flash: remembered as done only if it went well.)
    const State::Run* run = u.run_of(doc);
    const bool well = run && status == 0 && !run->stopped && !(doc == u.doc && u.progress.failed);
    if (run && run->running) host_.flash_ended(doc, well, run->kind);
    host_.board_run_ended(doc, well);  // (a finder's upload: its board, given back)
    // How it went: for init.lua's BuildDone, and, behind another window, in
    // a notification of the system's.
    if (State::Run* r = u.run_of(doc); r && r->running) {
        r->running = false;
        if (!build_live()) ++u.overs;
        r->ended_ns = now_ns();
        r->status = status;
        r->missing = missing;
        ++c_.prob_gen;  // (its heading in the Problems tab says how it went; one that failed with no problem found has one now)
        const double took = static_cast<double>(now_ns() - r->started_ns) * 1e-9;
        if (!r->key.empty()) host_.script_build_event(true, r->name, r->kind, r->cmd, status, r->errors, r->warnings, r->stopped, took);
        // (A simulation: the dump it wrote opened in the wave tab, or read again, as its output and command say which: appsim.cpp.)
        if (r->kind == "simulation") host_.sim_ended(doc, r->dir, r->cmd, r->started_at);
        else if (status == 0 && !r->stopped) host_.bench_ended(doc, r->dir, r->cmd, r->name, r->started_at);
        if (!r->stopped) host_.run_ended(r->dir, r->cmd, r->name, status, r->started_at);
        run_kept(doc, took);
        // (An FPGA build, said or seen: its reports read, appfpgaresults.cpp.)
        if (!r->key.empty() && !r->stopped && (r->kind == "synthesis" || (r->kind.empty() && (!fpga_tool(r->cmd).empty() || !asic_flow_tool(r->cmd).empty() || r->timing))))
            host_.fpga_ended(doc, r->key, r->name, r->dir, r->started_at, r->errors, r->warnings);
        host_.gpu_run_ended(doc, r->dir, r->cmd, status, r->stopped, r->started_at);
        if (!r->stopped && ended_words(status).starts_with("crashed")) host_.run_crashed(r->cmd, r->dir, ended_words(status).substr(9), r->started_at);
        if (!host_.front() && host_.notify_runs() && !r->stopped) {
            const std::string secs = time_text(took * 1e9);
            std::string body = status == 0 && r->kind == "simulation" && r->errors > 0 ? std::string("Failed after ") + secs
                               : status == 0      ? std::string("Done in ") + secs
                               : !missing.empty() ? "Failed: " + missing
                                                  : ended_words(status).starts_with("exit ") ? "Failed with exit code " + std::to_string(status) + " after " + secs
                                                                                  : "Failed (" + ended_words(status) + ") after " + secs;
            if (r->errors) body += " \xC2\xB7 " + std::to_string(r->errors) + (r->errors == 1 ? " error" : " errors");
            if (r->warnings) body += std::string(r->errors ? ", " : " \xC2\xB7 ") + std::to_string(r->warnings) + (r->warnings == 1 ? " warning" : " warnings");
            if (const std::string none = notify_missing(); none.empty()) host_.system_say(r->name, body, doc);  // (a click on it: its output's tab)
            else if (!std::exchange(u.said_no_notifier, true)) host_.notify(not_installed(none, {}) + ": no system notification when a run ends (build.notify in Settings)", 1);
        }
    }
    if (doc == u.carry_doc && !u.carry.empty()) {  // (the last run's problems in files this one did not compile again: still standing)
        State::Run* r = u.run_of(doc);
        TermLines out;
        if (r && host_.term_lines(doc, &out)) {  // (one stopped too: what it had not come to is as it was)
            std::vector<BuildProblem> kept;
            for (BuildProblem& q : u.carry) {
                if (r->files.contains(q.path) || output_names_file(out.text, path_base(q.path))) continue;
                q.group = q.seq = 0;
                kept.push_back(std::move(q));
            }
            if (!kept.empty()) {
                u.take(*r, kept, &c_.errors, &c_.warnings);
                ++c_.prob_gen;
            }
        }
        u.carry.clear();
        u.carry_doc = 0;
    }
    clean_ended(doc, status);
    if (u.chain || !u.watched.empty()) wake();  // (a service that ended while it was waited for; a task to be run again once this one had ended)
    if (u.first && u.first->doc == doc && !u.first->ended) {  // (what waits for it runs on the loop's next turn)
        u.first->ended = true;
        u.first->status = status;
        wake();
    }
    if (doc != u.doc) {
        ++c_.gen;  // (a long task's row)
        host_.redraw();
        return;
    }
    u.running = false;
    u.last_status = status;
    if (const State::Run* r = u.run_of(doc); status != 0 && !(r && r->stopped) && !u.problems.empty()) host_.run_failed(doc);
    // A flash stopped (or ended badly with no word of the tool's): what its
    // output came to is not what it did ("Flashed 23.2 KB" of three files,
    // the third cut short), but where it stopped.
    if (status != 0 && !u.progress.engine.empty() && !u.progress.failed && !u.progress.summary.empty()) {
        u.progress.summary = u.progress.cut.empty() ? "stopped" : "stopped in " + u.progress.cut + (u.progress.cut_percent >= 0 ? " at " + std::to_string(u.progress.cut_percent) + "%" : "");
        u.summary = u.progress.summary + (u.said.empty() ? "" : " \xC2\xB7 " + u.said);
    }
    u.last_missing = missing;
    u.looked = false;
    if (!host_.ran_there(u.dir)) host_.git_look();
    ++c_.gen;
    host_.redraw();
}

// A run that is over, told to who keeps them (Recent Runs), its output with it.
void Builds::run_kept(u64 doc, double took) {
    const State::Run* const r = s_->run_of(doc);
    if (!r) return;
    Host::RunOver o{doc, r->name, r->kind, r->cmd, r->dir, {}, r->status, r->stopped, r->errors, r->warnings, took, r->started_at};
    o.line = r->line;
    if (TermLines lines; host_.term_lines(doc, &lines)) o.log = std::move(lines.text);
    host_.run_over(o);
}

// A run's tab has closed (forget_doc): it is no run of the tab's now. One
// still running was hung up on with its tab: it ends here, as Stop ends
// it, with no exit status to say (BuildDone's -1), and what waited for it
// is called off; the Run button can run again.
void Builds::build_forget(u64 doc) {
    State& u = *s_;
    if (State::Run* r = u.run_of(doc); r && r->running) {
        host_.run_closed(doc);
        host_.flash_ended(doc, false, r->kind);
        host_.board_run_ended(doc, false);
        r->running = false;
        r->stopped = true;
        r->status = -1;
        if (!build_live()) ++u.overs;
        const double took = static_cast<double>(now_ns() - r->started_ns) * 1e-9;
        if (!r->key.empty()) host_.script_build_event(true, r->name, r->kind, r->cmd, -1, r->errors, r->warnings, true, took);
        run_kept(doc, took);  // (its tab is still there: its output is read before it goes)
    }
    if (u.first && u.first->doc == doc && !u.first->ended) u.first_off("its build was closed");
    if (u.chain || !u.watched.empty()) wake();
    if (doc == u.doc && u.running) {
        u.running = false;
        u.doc = 0;
        ++c_.gen;
        host_.redraw();
    }
    if (State::Run* r = u.run_of(doc)) {  // (its problems go with it, from the Problems tab and the text)
        u.drop(*r, &c_.errors, &c_.warnings);
        std::erase_if(u.runs, [&](const State::Run& x) { return x.doc == doc; });
        ++c_.prob_gen;
        ++c_.gen;
        host_.redraw();
    }
    if (State::Port* p = u.port_of(doc)) {  // (a serial tab's crashes, so too)
        u.drop(*p, &c_.errors, &c_.warnings);
        std::erase_if(u.ports, [&](const State::Port& x) { return x.doc == doc; });
        ++c_.prob_gen;
        ++c_.gen;
        host_.redraw();
    }
    if (u.term == doc) u.term = 0;
}

// Until a long task's time on show next changes, while blit is in front
// and it is on show (on the Run button, or in the Build tab): drawn again
// once a second then, and when a line comes; nothing ticks otherwise.
int Builds::build_wait_ms() const {
    if (!host_.front()) return -1;
    const State& u = *s_;
    const State::Run* r = u.ticking();
    if (!r || !((r->doc == u.doc && (u.reserve || host_.toolbar())) || (host_.panel_px() > 0 && host_.panel_tab() == 5))) return -1;  // (5: the Build tab)
    const u64 ran = now_ns() - r->started_ns;
    if (static_cast<i64>(ran / 1'000'000'000ull) != u.clock_shown) return 0;
    return static_cast<int>((1'000'000'000ull - ran % 1'000'000'000ull) / 1'000'000ull) + 1;
}

void Builds::build_older(int seconds) {
    for (State::Run& r : s_->runs)
        if (r.lasting && r.running) r.started_ns -= static_cast<u64>(seconds) * 1'000'000'000ull;
    ++c_.gen;
    host_.redraw();
}

// ---------------------------------------------------------------- problems

// Problems a run's output reported (found on its terminal's reading
// thread): each after the others of its file in that run, the files in the
// order they came, the runs in theirs, as the Problems tab lists them and
// F8 goes through them.
void Builds::build_found(u64 doc, std::vector<BuildProblem> found) {
    State& u = *s_;
    State::Run* const run = u.run_of(doc);
    if (!run || found.empty()) return;
    if (!run->clean_copy.empty())  // (in a copy of the project: at the same places in the project)
        for (BuildProblem& p : found)
            if (p.path.starts_with(run->clean_copy + "/")) p.path = u.root + p.path.substr(run->clean_copy.size());
    u.take(*run, found, &c_.errors, &c_.warnings);
    ++c_.prob_gen;
    ++c_.gen;
    host_.redraw();
}

void Builds::build_hidden(u64 doc, u32 more) {
    State::Run* const run = s_->run_of(doc);
    if (!run || !more) return;
    run->hidden += more;
    ++c_.prob_gen;
    ++c_.gen;
    host_.redraw();
}

// A serial tab's: its group made with its first, after those there are
// (it is no run, and takes no run's place); its heading follows its title.
void Builds::build_crashes(u64 doc, const std::string& title, std::vector<BuildProblem> found) {
    State& u = *s_;
    State::Port* port = u.port_of(doc);
    if (!port) {
        if (found.empty()) return;
        State::Port p;
        p.doc = doc;
        p.order = ++u.orders;
        u.ports.push_back(std::move(p));
        port = &u.ports.back();
    }
    if (port->title == title && found.empty()) return;
    port->title = title;
    if (!found.empty()) u.take(*port, found, &c_.errors, &c_.warnings);
    ++c_.prob_gen;
    ++c_.gen;
    host_.redraw();
}

void Builds::State::take(Held& h, std::vector<BuildProblem>& come, u32* errors, u32* warnings) {
    const u32 was = at >= 0 ? problems[static_cast<size_t>(at)].seq : 0;
    const size_t had = problems.size();
    for (BuildProblem& p : come) {
        const auto file = h.files.find(p.path);
        if (p.count > 1 && file != h.files.end()) {  // (one said again, as a validation message every frame: the count on its row)
            const auto same = std::find_if(problems.rbegin(), problems.rend(), [&](const BuildProblem& q) {
                return q.group == file->second && q.severity == p.severity && q.line == p.line && q.col == p.col && q.code == p.code && q.message == p.message;
            });
            if (same != problems.rend()) {
                same->count = std::max(same->count, p.count);
                continue;
            }
        }
        if (file != h.files.end()) {
            p.group = file->second;
        } else {
            p.group = static_cast<u32>(group_order.size());
            group_order.push_back(h.order);
            h.files.emplace(p.path, p.group);
        }
        p.seq = seq++;
        (p.severity == 1 ? *errors : *warnings) += 1;
        (p.severity == 1 ? h.errors : h.warnings) += 1;
        problems.push_back(std::move(p));
    }
    // (The new ones in order, then merged in: a step through them, not a sort of them all for each piece of output.)
    const auto by_group = [this](const BuildProblem& a, const BuildProblem& b) { return before(a.group, b.group); };
    const auto mid = problems.begin() + static_cast<std::ptrdiff_t>(had);
    std::stable_sort(mid, problems.end(), by_group);
    std::inplace_merge(problems.begin(), mid, problems.end(), by_group);
    if (at >= 0)  // (F8 goes on from the one it went to)
        for (size_t i = 0; i < problems.size(); ++i)
            if (problems[i].seq == was) at = static_cast<i64>(i);
}

// A run's problems (or a file's read) taken out, and their marks from the
// text: the run's tab has closed, or it is being run again. False: it had none.
bool Builds::State::drop(Held& h, u32* errors, u32* warnings) {
    if (h.files.empty()) return false;
    for (const auto& [path, group] : h.files) group_order[group] = kGone;
    const u32 was = at >= 0 ? problems[static_cast<size_t>(at)].seq : 0;
    std::erase_if(problems, [&](const BuildProblem& p) { return group_order[p.group] == kGone; });
    for (auto& [id, m] : marks) std::erase_if(m->marks, [&](const Mark& k) { return group_order[k.group] == kGone; });
    if (at >= 0) {  // (F8 goes on from the one it went to, if that is still there)
        at = -1;
        for (size_t i = 0; i < problems.size(); ++i)
            if (problems[i].seq == was) at = static_cast<i64>(i);
    }
    *errors -= h.errors;
    *warnings -= h.warnings;
    h.files.clear();
    h.errors = h.warnings = 0;
    return true;
}

std::string Builds::State::state_of(const Run& r) {
    if (r.running) return r.stopped ? "stopping\xE2\x80\xA6" : "running\xE2\x80\xA6";
    if (r.stopped) return "stopped";
    if (sim_failed(r)) return "failed (" + std::to_string(r.errors) + (r.errors == 1 ? " error" : " errors") + " in its output)";
    if (r.status == 0) return "done";
    if (r.status > 0) return "failed (" + (r.missing.empty() ? ended_words(r.status) : r.missing.substr(0, r.missing.find(" on "))) + ")";
    return {};
}

std::string Builds::State::failure_of(const Run& r) {
    if (r.running || r.stopped || r.status <= 0 || r.errors) return {};  // (Stop ended it: it did not fail)
    // (A linter's exit 1 says it found something, and its warnings say what: not a failure.)
    if (r.status == 1 && r.warnings && r.missing.empty() &&
        (r.cmd.find("lint") != std::string::npos || r.cmd.find("ruff check") != std::string::npos || r.cmd.find("flake8") != std::string::npos ||
         r.cmd.find("clang-tidy") != std::string::npos || r.cmd.find("shellcheck") != std::string::npos))
        return {};
    if (!r.missing.empty()) return r.name + " failed: " + r.missing;
    // (Its tests said why: those, not "no problem found in its output".)
    if (r.tests_failed)
        return r.name + ": " + std::to_string(r.tests_failed) + (r.tests_failed == 1 ? " test failed" : " tests failed") + (r.first_failed.empty() ? std::string() : " (" + r.first_failed + ")");
    const std::string how = ended_words(r.status);
    return r.name + (how.starts_with("exit") ? " failed with exit code " + std::to_string(r.status) : " " + how + " (exit " + std::to_string(r.status) + ")") + ": no " + (r.warnings ? "error" : "problem") + " found in its output";
}

// The groups, made again when the problems or a run's state have changed:
// the runs' (and the file's) in their order, each with how many problems it
// has, those with none left out unless they failed.
const std::vector<BuildGroup>& Builds::build_groups() {
    State& u = *s_;
    if (u.groups_gen == c_.prob_gen) return u.group_list;
    u.groups_gen = c_.prob_gen;
    u.group_list.clear();
    std::vector<std::pair<u64, const State::Held*>> held;
    for (const State::Run& r : u.runs) held.emplace_back(r.order, &r);
    if (!u.read_from.empty()) held.emplace_back(u.held_read.order, &u.held_read);
    std::unordered_map<const State::Held*, const std::string*> port_titles;  // (a serial tab's group: its title, and no run's state)
    for (const State::Port& p : u.ports) {
        held.emplace_back(p.order, &p);
        port_titles.emplace(&p, &p.title);
    }
    std::ranges::sort(held, {}, &std::pair<u64, const State::Held*>::first);
    size_t i = 0;
    for (const auto& [order, h] : held) {
        BuildGroup g;
        g.first = static_cast<u32>(i);
        while (i < u.problems.size() && u.group_order[u.problems[i].group] == order) ++i;
        g.count = static_cast<u32>(i) - g.first;
        if (h == &u.held_read) {
            g.title = u.read_from.substr(u.read_from.find_last_of('/') + 1);
        } else if (const auto port = port_titles.find(h); port != port_titles.end()) {
            g.title = *port->second;
        } else {
            const State::Run& r = static_cast<const State::Run&>(*h);
            g.title = r.name + (r.hidden ? " (" + std::to_string(r.hidden) + " hidden)" : std::string());
            g.state = State::state_of(r);
            g.failed = !r.running && !r.stopped && r.status > 0;
            if (!State::failure_of(r).empty())
                g.why = !r.missing.empty() ? r.missing
                        : r.tests_failed     ? std::to_string(r.tests_failed) + (r.tests_failed == 1 ? " test failed" : " tests failed") + (r.first_failed.empty() ? std::string() : ": " + r.first_failed)
                                             : std::string("no ") + (r.warnings ? "error" : "problem") + " found in its output";
        }
        if (g.count || !g.why.empty() || (h != &u.held_read && !port_titles.contains(h) && static_cast<const State::Run&>(*h).hidden)) u.group_list.push_back(std::move(g));
    }
    return u.group_list;
}

// What a task's run came to, and its tests' results, as its output gives
// them (another run's, or one that was no task's, has no row to show it on).
void Builds::build_outcome(u64 doc, std::vector<BuildScan::TestResult> results, const BuildScan::Outcome* outcome) {
    State& u = *s_;
    if (State::Run* r = u.run_of(doc); r && outcome && !outcome->timing.empty()) r->timing = true;
    if (State::Run* r = u.run_of(doc); r && !results.empty()) {
        r->tests_failed = 0, r->first_failed.clear();
        for (const BuildScan::TestResult& t : results)
            if (t.result == 2 && r->tests_failed++ == 0) r->first_failed = t.name + (t.message.empty() ? std::string() : ": " + t.message.substr(0, std::min<size_t>(t.message.find('\n'), 120)));
        ++c_.prob_gen;  // (its group's words)
    }
    if (doc != u.doc || u.last_key.empty()) return;
    if (outcome) {
        if (!outcome->sizes.empty()) u.sizes[u.last_key] = outcome->sizes;
        u.said = BuildScan::summary_of(*outcome, &u.sizes_before);
        u.summary = u.progress.summary + (u.progress.summary.empty() || u.said.empty() ? "" : " \xC2\xB7 ") + u.said;
        ++c_.gen;
        host_.redraw();
    }
    if (!results.empty()) host_.test_output(u.last_name, u.last_key, results);
}

void Builds::build_results(u64 doc, const std::string& words) {
    State& u = *s_;
    if (doc != u.doc || u.last_key.empty() || words.empty()) return;
    u.said = words;
    u.summary = u.progress.summary + (u.progress.summary.empty() ? "" : " \xC2\xB7 ") + u.said;
    ++c_.gen;
    host_.redraw();
}

// How far an engine the run drives has got, as its output says (told only
// when the stage, its percent or the stages done change): the Run button
// and the task's row are drawn again; at the end, what it came to.
void Builds::build_progress(u64 doc, const BuildScan::Progress& p) {
    State& u = *s_;
    if (doc != u.doc) return;
    u.progress = p;
    u.summary = p.summary + (p.summary.empty() || u.said.empty() ? "" : " \xC2\xB7 ") + u.said;
    ++c_.gen;
    host_.redraw();
}

void Builds::build_steps(u64 doc, const BuildSteps& st) {
    State& u = *s_;
    if (doc != u.doc || !u.running || st == u.steps) return;
    u.steps = st;
    ++c_.gen;
    host_.redraw();
}

// How far a run has got, where it counts its steps ("412/1290") or says its
// stage: known of the last one alone, whose output is read.
std::string Builds::build_run_words(u64 doc) const {
    const State& u = *s_;
    if (!u.running || doc != u.doc) return {};
    if (!u.progress.stage.empty()) return BuildScan::progress_words(u.progress, false);
    return u.steps.any() ? build_steps_words(u.steps) : std::string();
}

const std::vector<BuildProblem>& Builds::build_problems() const { return s_->problems; }

u64 Builds::build_problem_doc(size_t i) const {
    const State& u = *s_;
    if (i >= u.problems.size() || u.problems[i].group >= u.group_order.size()) return 0;
    const u64 order = u.group_order[u.problems[i].group];
    for (const State::Run& r : u.runs)
        if (r.order == order) return r.doc;
    return 0;
}

// An edit to a file with the build's problems in it: a mark below what
// changed moves with its line (lines put in or taken out above it, a line
// opened after it), and one whose line's text was changed goes.
void Builds::State::Marks::on_edit(const TextEdit& e) {
    if (marks.empty() || marks.back().line < e.start_row) return;
    std::erase_if(marks, [&](Mark& m) {
        if (m.line < e.start_row || (m.line == e.start_row && e.start_col >= m.len)) return false;  // (before it, or after its text: a line opened under it)
        if (m.line > e.old_end_row || (m.line == e.old_end_row && e.old_end_col == 0 && e.new_end_col == 0)) {  // (after it, its text as it was)
            m.line = m.line - e.old_end_row + e.new_end_row;
            return false;
        }
        return true;
    });
}

// The build's problems in the text of the split with the keyboard, as the
// language server's are: a wavy underline in the colour of each kind, from
// its column over the word there (the line's text where it says no column),
// and the cursor's line's first error in words after the line's end (the
// server's, where it has one there). The marks of a file are made the first
// time it is drawn after problems come, and the underlines again only when
// the view, the text or the cursor's line changes: with no problems from
// the build this is one test of a frame. (Once every run's problems have
// gone, their files are no longer listened to.)
void Builds::build_marks(u64 doc, Editor* ed, const std::string& full, GridSpec* view, u32 edge, u64 cur_line) {
    State& u = *s_;
    if (u.problems.empty() && !u.marks.empty()) {
        for (auto& [id, m] : u.marks)
            if (Editor* e = m->listening ? host_.editor_of(id) : nullptr) e->unlisten(m.get());
        u.marks.clear();
    }
    if (u.problems.empty() || !ed || !view) return;
    const TabLooks tl = host_.looks();
    Font& font = *tl.font;
    std::unique_ptr<State::Marks>& slot = u.marks[doc];
    if (!slot) slot = std::make_unique<State::Marks>();
    State::Marks& m = *slot;
    const Buffer& b = ed->buf;
    if (m.gen != c_.prob_gen) {  // (problems came: those of this file not yet taken, from each run that has some there)
        m.gen = c_.prob_gen;
        const size_t had = m.marks.size();
        auto file_of = [&](const State::Held& h) {
            const auto g = h.files.find(full);
            if (g == h.files.end()) return;
            const auto by_group = [&u](const BuildProblem& p, u32 group) { return u.before(p.group, group); };
            for (auto it = std::lower_bound(u.problems.begin(), u.problems.end(), g->second, by_group); it != u.problems.end() && it->group == g->second; ++it) {
                if (it->seq < m.next_seq) continue;
                if (it->line == 0 || it->line > b.line_count()) continue;
                State::Mark k;
                k.line = it->line - 1;
                const u64 ls = b.line_start(k.line), le = ed->line_end(k.line);
                std::string text = b.text(ls, std::min<u64>(le - ls, 4096));
                k.len = static_cast<u32>(text.size());
                auto word = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; };
                if (it->col) {
                    k.c0 = std::min<u32>(it->col - 1, k.len);
                    k.c1 = k.c0;
                    while (k.c1 < k.len && word(text[k.c1])) ++k.c1;
                    if (k.c1 == k.c0 && k.c1 < k.len) ++k.c1;
                } else {
                    while (k.c0 < k.len && (text[k.c0] == ' ' || text[k.c0] == '\t')) ++k.c0;
                    k.c1 = k.len;
                    while (k.c1 > k.c0 && (text[k.c1 - 1] == ' ' || text[k.c1 - 1] == '\t' || text[k.c1 - 1] == '\r')) --k.c1;
                }
                k.group = it->group;
                k.severity = it->severity;
                k.message = it->message.substr(0, std::min<size_t>(it->message.find('\n'), 600));
                m.marks.push_back(std::move(k));
            }
        };
        for (const State::Run& r : u.runs) file_of(r);
        for (const State::Port& p : u.ports) file_of(p);
        if (!u.read_from.empty()) file_of(u.held_read);
        if (m.marks.size() != had) std::stable_sort(m.marks.begin(), m.marks.end(), [](const State::Mark& x, const State::Mark& y) { return x.line < y.line; });
        m.next_seq = u.seq;
        if (!m.marks.empty() && !m.listening) {
            ed->listen(&m);
            m.listening = true;
        }
    }
    if (m.marks.empty()) return;
    GridSpec& grid = *view;
    const u64 key[9] = {doc, c_.prob_gen, ed->revision(), grid.top_line, grid.rows, grid.rows_key, cur_line, font.generation(), edge};
    if (!std::equal(key, key + 9, u.deco_key)) {
        std::copy(key, key + 9, u.deco_key);
        u.decos.clear();
        u.noted = false;
        const u64 first = grid.top_line, last = std::min<u64>(b.line_count(), grid.bottom());
        const State::Mark* words = nullptr;
        for (auto it = std::ranges::lower_bound(m.marks, first, {}, &State::Mark::line); it != m.marks.end() && it->line < last; ++it) {
            const u64 ls = b.line_start(it->line);
            GridDeco deco;
            deco.line = it->line;
            deco.kind = it->severity;
            deco.col0 = ed->col_between(ls, ls + it->c0);
            deco.col1 = std::max(ed->col_between(ls, ls + it->c1), deco.col0 + 1);  // (a problem at a point still shows)
            u.decos.push_back(deco);
            if (!words && it->line == cur_line && it->severity == 1) words = &*it;
        }
        if (words && host_.inline_problems()) {  // (three columns after the code, cut short of the view's edge, as the server's)
            const u32 col = ed->col_between(b.line_start(words->line), ed->line_end(words->line)) + 3;
            const u32 room = edge > col + 1 ? edge - col - 1 : 0;
            if (room >= 8) {
                const std::string text = fit_text(words->message, room);
                TextBox box;
                box.resize(std::max<u32>(width_of(text), 1), 1);
                put(box, font, 0, 0, text, ink::kError);
                u.note_cells = std::move(box.cells);
                u.note = {words->line, col, u.note_cells.data(), static_cast<u32>(u.note_cells.size())};
                u.note_text = text;
                u.noted = true;
            }
        }
    }
    if (!u.decos.empty()) {
        u.decos_all.assign(grid.decos.begin(), grid.decos.end());
        u.decos_all.insert(u.decos_all.end(), u.decos.begin(), u.decos.end());
        grid.decos = u.decos_all;
    }
    if (u.noted && grid.notes.empty()) grid.notes = {&u.note, 1};
}

// (Tests.) The underlines the build's problems drew in the split in front
// at the next frame ("3:9-10E": line, columns from 1, kind), and the cursor
// line's words ("| 3: message"); "none".
std::string Builds::build_marks_dump(u64 doc) {
    host_.frame();
    const State& u = *s_;
    const auto it = u.marks.find(doc);
    if (u.problems.empty() || it == u.marks.end() || it->second->marks.empty() || (u.decos.empty() && !u.noted)) return "none";
    std::string out;
    for (const GridDeco& d : u.decos)
        out += (out.empty() ? "" : " ") + std::to_string(d.line + 1) + ":" + std::to_string(d.col0 + 1) + "-" + std::to_string(d.col1) + (d.kind == 1 ? "E" : "W");
    if (u.noted) out += " | " + std::to_string(u.note.line + 1) + ": " + u.note_text;
    return out;
}

void Builds::build_go(size_t i) {
    State& u = *s_;
    if (i >= u.problems.size()) return;
    u.at = static_cast<i64>(i);
    const BuildProblem p = u.problems[i];  // (opening a file may run init.lua's handlers)
    host_.panel_problem_seen(i);
    // (A place whose file is nowhere, as Metal's run-time "program_source", is
    // a problem all the same: counted and listed, with nowhere to go.)
    if (!is_remote(p.path) && !SDL_GetPathInfo(p.path.c_str(), nullptr)) return;
    host_.go_to_place(p.path, p.line, p.col);
}

// F8 (Shift+F8, back): the next of the build's problems, round the ends,
// and which of how many it is on the bottom line.
bool Builds::build_step(int by, const std::function<bool(size_t)>& shown) {
    State& u = *s_;
    const i64 n = static_cast<i64>(u.problems.size());
    std::vector<i64> list;  // (those there are to step through)
    for (i64 k = 0; k < n; ++k)
        if (!shown || shown(static_cast<size_t>(k))) list.push_back(k);
    if (list.empty()) return false;
    i64 at = by < 0 ? list.back() : list.front();  // (round the ends)
    if (u.at >= 0 && by > 0) {
        if (const auto it = std::ranges::upper_bound(list, u.at); it != list.end()) at = *it;
    } else if (u.at >= 0) {
        if (const auto it = std::ranges::lower_bound(list, u.at); it != list.begin()) at = *(it - 1);
    }
    if (u.at < 0 && by > 0)  // (the first F8: the first error, where a warning was said before it)
        for (const i64 k : list)
            if (u.problems[static_cast<size_t>(k)].severity == 1) {
                at = k;
                break;
            }
    build_go(static_cast<size_t>(at));
    const std::string& m = u.problems[static_cast<size_t>(at)].message;
    host_.notify("Problem " + std::to_string(std::ranges::lower_bound(list, at) - list.begin() + 1) + " of " + std::to_string(list.size()) + ": " + m.substr(0, m.find('\n')));
    return true;
}

// ---------------------------------------------------------------- the Build tab

void Builds::build_panel_draw(TextBox& box, bool focused) {
    State& u = *s_;
    const TabLooks tl = host_.looks();
    Font& font = *tl.font;
    const u32 cols = box.cols, rows = box.rows;
    // The folder: the one looked at, or being looked at, or (before the
    // first look, made after the first frame) the one that will be.
    std::string where = u.looked ? u.root : u.looking ? u.looking_at : host_.root();
    where = tilde_path(where);
    const bool looking = !u.looked || u.looking;
#if BLIT_DEV
    u.drawn_rows.clear();
    u.drawn_shown.clear();
#endif
    const std::string job = u.job_chosen() ? u.job_chosen()->key : std::string();  // (chosen still, wherever its row is now)
    u.rows.clear();
    u.body = 0;
    size_t heading = 0;
    for (size_t i = 0; i < u.tasks.size(); ++i) {
        const BuildTask& t = u.tasks[i];
        if (i == 0 || u.tasks[i - 1].system != t.system) {
            heading = u.rows.size();
            u.rows.push_back({-1, t.system, 0});
            if (t.system == "CMake") {  // (its build type and target, chosen here)
                u.rows.push_back({kTypeRow, "Build type", 0});
                u.rows.push_back({kTargetRow, "Target", 0});
                u.rows.push_back({kOptionsRow, "Options", 0});
            }
            if (t.system == "Meson") {
                u.rows.push_back({kMesonTypeRow, "Build type", 0});
                u.rows.push_back({kMesonTargetRow, "Target", 0});
            }
            if (t.config && !u.environments.list.empty()) u.rows.push_back({kEnvRow, "Environment", 0});  // (the run configurations', chosen here)
            // (What its tasks need that is not there, its SDK: said once,
            // under its heading, in as many lines as it takes; each task
            // says it again only when it is run. Another editor's entries
            // say each its own on its row.)
            std::string missing;
            for (size_t j = i; j < u.tasks.size() && u.tasks[j].system == t.system && missing.empty(); ++j)
                if (!u.tasks[j].foreign) missing = u.tasks[j].missing;
            if (!missing.empty()) {
                for (std::string& line : wrapped(missing, cols > 4 ? cols - 2 : 2)) u.rows.push_back({kNoteRow, std::move(line), 0});
#if BLIT_DEV
                u.drawn_rows.push_back("! " + missing);
#endif
            }
        }
        ++u.rows[heading].count;
        u.rows.push_back({static_cast<int>(i), t.name, 0});
    }
    // The batch jobs, under the tasks.
    u.jobs = host_.jobs();
    for (size_t i = 0; i < u.jobs.size(); ++i) {
        if (i == 0 || u.jobs[i].on != u.jobs[i - 1].on) heading = u.rows.size(), u.rows.push_back({-1, job_heading(u.jobs[i]), 0});
        ++u.rows[heading].count;
        if (u.jobs[i].key == job) u.sel = static_cast<u32>(u.rows.size());
        u.rows.push_back({kJobRow - static_cast<int>(i), u.jobs[i].id, 0});
    }
    if (u.tasks.empty() && u.jobs.empty()) {
        if (looking) {
            put(box, font, 1, 0, "Looking at " + fit_text(where, cols > 12 ? cols - 12 : 1, true) + "\xE2\x80\xA6", ink::kMuted);
            return;
        }
        // Nothing found: where, and how to add what was not looked for.
        u32 r = 1;
        for (const std::string& line : wrapped("No build files in " + where + ".", cols))
            if (r < rows) put(box, font, r++, 0, line, ink::kMuted);
        ++r;
        for (const std::string& line : wrapped("A build system can be added in init.lua: blit.build.add(\xE2\x80\xA6)", cols))
            if (r < rows) put(box, font, r++, 0, line, ink::kMuted);
        static constexpr Hint kAgain[] = {{"Cmd+R", "look again"}};
        if (rows > r + 1 && hints_width(kAgain, font) <= cols) put_hints(box, font, rows - 1, 0, kAgain);
        return;
    }
    if (host_.several_folders()) {  // (several folders in the session: whose tasks these are, by its name, then where it is)
        std::string name = where;
        while (name.size() > 1 && name.back() == '/') name.pop_back();
        name = name.substr(name.find_last_of("/:") + 1);
        const std::string head = name + "\xE2\x80\x99s tasks";
        const u32 c = put(box, font, 1, 0, fit_text(head, cols), ink::kHeading);
        if (c + 4 < cols) put(box, font, 1, c + 2, fit_text(where, cols - c - 2, true), ink::kMuted);
#if BLIT_DEV
        u.drawn_heading = head + "  " + where;
#endif
    } else {  // (another machine's folder: the machine named whole, the path cut at its start, never the host)
        std::string host, there;
        const std::string head = split_remote(where, &host, &there) ? "In " + host.substr(host.find('@') + 1) + ": " : std::string("In ");
        const std::string path = host.empty() ? where : there;
        put(box, font, 1, 0, head + fit_text(path, cols > width_of(head) ? cols - width_of(head) : 1, true), ink::kMuted);
#if BLIT_DEV
        u.drawn_heading = head + path;
#endif
    }
    // At the bottom, the keys: on one line where they fit, else on two (the
    // second said more briefly where the panel is narrow).
    std::vector<Hint> keys = {{"Enter", "run"}, {"Space", "make it the Run button's task"}};
    if (const BuildJobRow* j = u.job_chosen()) keys = job_row_keys(*j, cols, font);
    if (const State::Run* going = u.sel < u.rows.size() && u.rows[u.sel].task >= 0 ? u.running_of(task_key(u.tasks[static_cast<size_t>(u.rows[u.sel].task)])) : nullptr; going && going->lasting) keys[1] = {"Delete", "stop it"};
    std::string brief;
    u32 foot = 1;
    if (hints_width(keys, font) > cols) {
        foot = 2;
        if (keys.size() == 2 && hints_width(std::span(keys).subspan(1), font) > cols) {
            if (keys[1].first == std::string_view("Space")) keys[1].second = "choose for the Run button";
            if (hints_width(std::span(keys).subspan(1), font) > cols) keys[1].second = brief = fit_text(keys[1].second, cols > 6 ? cols - 6 : 1);
        }
    }
    // The chosen row: a task (the Run button's, after the folder was looked at).
    if (u.sel >= u.rows.size() || !choosable(u.rows[u.sel].task)) {
        u.sel = 0;
        for (u32 i = 0; i < u.rows.size(); ++i)
            if (u.rows[i].task >= 0 && task_key(u.tasks[static_cast<size_t>(u.rows[i].task)]) == u.current) u.sel = i;
        while (!choosable(u.rows[u.sel].task) && u.sel + 1 < u.rows.size()) ++u.sel;
    }
    u.body = rows > 3 + foot ? rows - 3 - foot : 0;  // (between the folder's line and a blank one above the keys)
    if (u.sel < u.top) u.top = u.sel;
    if (u.body && u.sel >= u.top + u.body) u.top = u.sel - u.body + 1;
    for (u32 r = 0; r < u.body && u.top + r < u.rows.size(); ++r) {
        const State::Row& row = u.rows[u.top + r];
        const u32 y = 2 + r;
        if (option_row(row.task)) {  // CMake's build type, target and options, Meson's, the environment: what is chosen, or the project's own
            const bool type = row.task == kTypeRow || row.task == kMesonTypeRow;
            const std::string& v = row.task == kTypeRow ? u.cmake_type : row.task == kTargetRow ? u.cmake_target : row.task == kOptionsRow ? u.cmake_options : row.task == kMesonTypeRow ? u.meson_type : row.task == kMesonTargetRow ? u.meson_target : u.environment;
            const u32 c = put(box, font, y, 2, row.text, ink::kText);
            if (c + 4 < cols)
                put(box, font, y, c + 2, fit_text(v.empty() ? (type ? "the project's" : row.task == kEnvRow || row.task == kOptionsRow ? "none" : "all") : v, cols - c - 2), v.empty() ? ink::kMuted : ink::kAccent);
            if (u.top + r == u.sel) light_row(box, y, focused);
            continue;
        }
        if (row.task == kNoteRow) {
            put(box, font, y, 2, row.text, ink::kError);
            continue;
        }
        if (is_job(row.task)) {  // a batch job
            [[maybe_unused]] const std::string said = job_row_draw(box, font, y, u.jobs, job_of(row.task));
#if BLIT_DEV
            u.drawn_rows.push_back(job_row_text(u.jobs[job_of(row.task)]));
            u.drawn_shown.push_back(said);
#endif
            if (u.top + r == u.sel) light_row(box, y, focused);
            continue;
        }
        if (row.task < 0) {
            const std::string count = std::to_string(row.count);
            const u32 c = put(box, font, y, 0, fit_text(row.text, cols > count.size() + 1 ? cols - static_cast<u32>(count.size()) - 1 : 1), ink::kHeading);
            put(box, font, y, c + 1, count, ink::kMuted);
            continue;
        }
        // The Run button's task marked, its name, and then how its last run
        // went (in words, not only colour), else its command.
        const BuildTask& t = u.tasks[static_cast<size_t>(row.task)];
        const bool cur = task_key(t) == u.current;
        if (cur) put(box, font, y, 0, "\xE2\x96\xB6", ink::kAccent);
        const u32 c = put(box, font, y, 2, fit_text(t.name, cols > 2 ? cols - 2 : 1), cur ? ink::kStrong : ink::kText);
        std::string after = t.system == kLooseSystem ? "the one in front, built and run" : with_choices(t, t.cmd);
        Ink in = ink::kMuted;
        if (t.foreign && !t.missing.empty()) after = t.missing;  // (another editor's entry blit does not run, and why)

        // (A long task's run whose tab is open says how it goes here too
        // while another run is the last: still running, with its time.)
        const std::string key = task_key(t);
        const State::Run* run = !u.last_key.empty() && key == u.last_key ? u.run_of(u.doc) : nullptr;
        for (size_t k = 0; !run && t.lasting && k < u.runs.size(); ++k)
            if (u.runs[k].lasting && u.runs[k].key == key) run = &u.runs[k];
        const bool last = !u.last_key.empty() && key == u.last_key && (!run || run->doc == u.doc);
        bool staged = false;  // (an engine's stage under way, which its words then end with)
        std::string ticking;  // (and a long task's time after them)
        if (last && u.unrun) {
            after = u.summary;  // (nothing ran, and why: "Not flashed: unchanged since the last flash")
            if (!t.missing.empty()) in = ink::kError;  // (it could not be: what it needs is not there)
        } else if (last || run) {
            const bool running = run ? run->running : u.running;
            const int status = run ? run->status : u.last_status;
            const std::string& missing = run ? run->missing : u.last_missing;
            bool said = true;
            if (running) {
                after = run && run->stopped ? "stopping\xE2\x80\xA6" : run && run->service && !run->ready_text.empty() ? (run->ready ? "ready" : "starting\xE2\x80\xA6") : "running\xE2\x80\xA6";
                if (last && !(run && run->stopped) && (!u.progress.stage.empty() || !u.progress.done.empty())) {
                    after = BuildScan::progress_words(u.progress, true);  // ("Erase \xE2\x9C\x93 \xC2\xB7 Program 62% 25.4/41.2 KB")
                    staged = !u.progress.stage.empty();
                }
            } else if (run && run->stopped) {
                after = "stopped";
            } else if (status == 0 && run && State::sim_failed(*run)) {
                after = State::sim_failed_words(run->errors), in = ink::kError;
            } else if (status == 0) {
                after = "done";
            } else if (status > 0) {
                after = missing.empty() ? "failed: exited with code " + std::to_string(status) : missing.substr(0, missing.find(" on ")), in = ink::kError;  // (its machine is the folder's, named above: room for the program)
            } else {
                said = false;
            }
            if (said && running && run && run->lasting) {
                ticking = " " + clock_text(now_ns() - run->started_ns);
                after += ticking;
            }
            if (said && last && !u.summary.empty())  // (what it came to: "12 passed, 1 failed"; a flash stopped, where: "stopped in Program at 38%", said once)
                after = after == "stopped" && u.summary.starts_with("stopped") ? u.summary : after + " \xC2\xB7 " + u.summary;
        }
        if (u.chain && u.chain->key == key && u.chain->at < u.chain->steps.size()) after = "waits for " + u.chain->steps[u.chain->at].task.name, in = ink::kMuted;
        std::string kind = t.kind.empty() ? std::string() : t.kind + " \xC2\xB7 ";  // (the kind of work it is)
        if (t.service) kind += "service \xC2\xB7 ";
        if (const State::Watched* w = u.watch_of(key)) kind += "reruns on " + w->globs + " \xC2\xB7 ";
        after = kind + after;
        // As much as there is room for. While an engine's stage is under way
        // it stays, with its percent, whatever the room: the stages done are
        // said more briefly first ("\xE2\x9C\x93 2"), then left out, then the kind
        // of work, then the stage's sizes; only what the run has come to so
        // far, after them, is cut.
        const u32 room = c + 4 < cols ? cols - c - 2 : 0;
        std::string shown = after;
        if (staged && width_of(after) > room) {
            BuildScan::Progress p = u.progress;
            p.done.clear();
            const std::string now = BuildScan::progress_words(p, false) + ticking;
            p.bytes = p.total = 0;
            const std::string bare = BuildScan::progress_words(p, false) + ticking;
            const std::string done = u.progress.done.empty() ? std::string() : "\xE2\x9C\x93 " + std::to_string(u.progress.done.size()) + " \xC2\xB7 ";
            const std::string tail = u.summary.empty() ? std::string() : " \xC2\xB7 " + u.summary;
            shown = bare;
            for (const std::string& s : {kind + BuildScan::progress_words(u.progress, true) + ticking, kind + done + now, kind + now, now, bare})
                if (width_of(s) <= room) {
                    shown = s + tail;
                    break;
                }
        }
        shown = fit_text(shown, room);
        if (room) put(box, font, y, c + 2, shown, in);
        if (room && !last && !run && !(t.foreign && !t.missing.empty())) box.code(y, c + 2);  // (its command: in the code font)
#if BLIT_DEV
        u.drawn_rows.push_back(t.name + ": " + after);
        u.drawn_shown.push_back(t.name + ": " + (room ? shown : std::string()));
#endif
        if (u.top + r == u.sel) light_row(box, y, focused);
    }
    if (foot == 1) {
        put_hints(box, font, rows - 1, 0, keys);
    } else if (rows > 3) {
        put_hints(box, font, rows - 2, 0, std::span(keys).first(1));
        put_hints(box, font, rows - 1, 0, std::span(keys).subspan(1));
    }
}

void Builds::build_panel_click(int row, int col, const SDL_MouseButtonEvent& b) {
    (void)col;
    State& u = *s_;
    if (row < 2 || static_cast<u32>(row - 2) >= u.body) return;
    const u32 i = u.top + static_cast<u32>(row - 2);
    if (i >= u.rows.size() || !choosable(u.rows[i].task) || (b.button != SDL_BUTTON_LEFT && !(b.button == SDL_BUTTON_RIGHT && is_job(u.rows[i].task)))) return;
    u.sel = i;
    if (const BuildJobRow* j = u.job_chosen()) {  // a batch job: chosen, its log followed with a second click; the right button: what there is to do with it
        if (b.button == SDL_BUTTON_RIGHT) host_.job_ask(j->key, JobAsk::kMenu);
        else if (b.clicks >= 2) host_.job_ask(j->key, JobAsk::kLog);
        ++c_.gen;
        host_.redraw();
        return;
    }
    if (u.rows[i].task < 0) {  // CMake's build type or target, the environment: changed
        build_option(u.rows[i].task);
        return;
    }
    u.current = task_key(u.tasks[static_cast<size_t>(u.rows[i].task)]);
    u.current_auto = false;
    run_config_take();  // (a run configuration's program is Debug's and Profile's too)
    if (b.clicks >= 2) build_run(u.rows[i].task);
    ++c_.gen;
    host_.redraw();
}

bool Builds::build_panel_key(const SDL_KeyboardEvent& k) {
    State& u = *s_;
    const bool cmd = k.mod & kPrimaryMod;
    if (cmd && k.key == SDLK_R) {  // the folder looked at again
        build_changed();
        host_.jobs_again();
        ++c_.gen;
        return true;
    }
    if (cmd || u.rows.empty()) return false;
    const BuildJobRow* const job = u.job_chosen();
    const u32 n = static_cast<u32>(u.rows.size());
    auto step = [&](int by) {
        u32 at = u.sel < n ? u.sel : 0;
        for (u32 tries = 0; tries < n; ++tries) {
            at = static_cast<u32>((static_cast<int>(at) + by + static_cast<int>(n)) % static_cast<int>(n));
            if (choosable(u.rows[at].task)) break;
        }
        u.sel = at;
    };
    switch (k.key) {
        case SDLK_UP: step(-1); break;
        case SDLK_DOWN: step(1); break;
        case SDLK_HOME:  // the first task, or the last
        case SDLK_END:
            u.sel = k.key == SDLK_HOME ? n - 1 : 0;
            step(k.key == SDLK_HOME ? 1 : -1);
            break;
        case SDLK_SPACE:
            if (u.sel < n && u.rows[u.sel].task >= 0) {
                u.current = task_key(u.tasks[static_cast<size_t>(u.rows[u.sel].task)]);
                u.current_auto = false;
                run_config_take();
            }
            break;
        case SDLK_DELETE:
        case SDLK_BACKSPACE:
            if (job) host_.job_ask(job->key, JobAsk::kCancel);
            else if (const State::Run* r = u.sel < n && u.rows[u.sel].task >= 0 ? u.running_of(task_key(u.tasks[static_cast<size_t>(u.rows[u.sel].task)])) : nullptr) build_stop_run(r->doc);
            else return false;
            break;
        case SDLK_N:
            if (!job) return false;
            host_.job_ask(job->key, JobAsk::kNode);
            break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            if (job) host_.job_ask(job->key, JobAsk::kLog);
            else if (u.sel < n && u.rows[u.sel].task >= 0) build_run(u.rows[u.sel].task);
            else if (u.sel < n && choosable(u.rows[u.sel].task)) build_option(u.rows[u.sel].task);
            break;
        default: return false;
    }
    ++c_.gen;
    host_.redraw();
    return true;
}

// The environment chosen laid over each run configuration's own variables
// (none, where the file no longer has it): what Run runs, and Debug,
// Profile and the tests take, from now.
void Builds::build_environment_apply() {
    State& u = *s_;
    const RunEnvironment* e = nullptr;
    for (const RunEnvironment& r : u.environments.list)
        if (r.name == u.environment) e = &r;
    if (!e) u.environment.clear();
    for (BuildTask& t : u.tasks)
        if (t.config) run_in_environment(t, e, u.root.empty() ? host_.root() : u.root);
    run_config_take();
}

// The environment chosen, if any.
const RunEnvironment* Builds::run_environment() const {
    for (const RunEnvironment& r : s_->environments.list)
        if (r.name == s_->environment) return &r;
    return nullptr;
}

// The process the run of the Run button's configuration runs in, while it
// runs here (its terminal's shell, whose program it is): 0 when none.
i64 Builds::run_config_pid() {
    const BuildTask* c = run_config();
    if (!c) return 0;
    for (const State::Run& r : s_->runs)
        if (r.running && r.key == task_key(*c)) return host_.term_pid(r.doc);
    return 0;
}

namespace {

// A folder Meson set up: its targets. (On a worker: a round trip on another machine.)
std::vector<BuildTarget> meson_targets(const std::string& dir, std::string* why) {
    std::string text;
    if (!fs_read(dir + "/meson-info/intro-targets.json", &text, 64u << 20)) return *why = "Set the project up first: its targets are the build folder's", std::vector<BuildTarget>{};
    std::string host, there;
    return meson_build_targets(text, split_remote(dir, &host, &there) ? there : dir);
}

}  // namespace

// CMake's build type or its target (or Meson's), chosen from those
// the build folder has (CMake's own "help" target lists them, for make and
// Ninja alike): the folder of the CMake task the Run button runs, or else
// the first that builds.
void Builds::build_option(int row) {
    State& u = *s_;
    if (row == kEnvRow) {  // (none, then each in the file's order)
        size_t at = 0;
        for (size_t k = 0; k < u.environments.list.size(); ++k)
            if (u.environments.list[k].name == u.environment) at = k + 1;
        u.environment = at < u.environments.list.size() ? u.environments.list[at].name : std::string();
        build_environment_apply();
        ++c_.gen;
        host_.redraw();
        return;
    }
    if (row == kOptionsRow) {  // (typed: -DSANITIZE=ON -DWITH_TESTS=OFF, given to each configure)
        host_.ask_text("CMake options for a configure (-DNAME=VALUE ...)", u.cmake_options, [this](const std::string& typed) {
            State& v = *s_;
            std::string t = typed;
            while (!t.empty() && t.back() == ' ') t.pop_back();
            while (!t.empty() && t.front() == ' ') t.erase(0, 1);
            v.cmake_options = t;
            cmake_choice_set(v.root, "options", t);
            ++c_.gen;
            host_.redraw();
            host_.notify(t.empty() ? std::string("CMake options: none (the next configure has the project's own)") : "CMake options: " + t + " (given to the next configure: a Configure task, or a build of a folder not configured with them)");
        });
        return;
    }
    const bool meson = row == kMesonTypeRow || row == kMesonTargetRow;
    if (row == kTypeRow || row == kMesonTypeRow) {  // (a list of them, the one chosen marked: not a cycle read one Enter at a time)
        static const std::vector<std::string> kCmakeTypes = {"", "Debug", "Release", "RelWithDebInfo", "MinSizeRel"};
        const std::vector<std::string>& types = meson ? meson_types() : kCmakeTypes;
        std::vector<std::string> items;
        for (const std::string& t : types) items.push_back((t.empty() ? "The project's own" : t) + ((meson ? u.meson_type : u.cmake_type) == t ? "  (chosen)" : ""));
        host_.choose_item(meson ? "Meson build type" : "CMake build type", std::move(items), [this, meson, &types](int i) {
            State& v = *s_;
            if (i < 0 || static_cast<size_t>(i) >= types.size()) return;
            (meson ? v.meson_type : v.cmake_type) = types[static_cast<size_t>(i)];
            cmake_choice_set(v.root, meson ? "meson type" : "type", types[static_cast<size_t>(i)]);
            ++c_.gen;
            host_.redraw();
        });
        return;
    }
    if (meson) {
        // (As Meson described them when it set the folder up: nothing run.)
        std::string dir;
        for (const BuildTask& t : u.tasks)
            if (t.system == "Meson" && (dir.empty() || task_key(t) == u.current))
                if (std::string its = build_dir_named(t.cmd); !its.empty()) dir = folder_in(u.root, t.cwd) + "/" + its;
        if (u.listing) return;
        u.listing = true;
        thread_start([wp = std::weak_ptr<State>(s_), dir] {
            State::Listed l;
            l.meson = true;
            std::string why;
            l.targets.push_back("all");
            for (BuildTarget& t : meson_targets(dir, &why)) l.targets.push_back(std::move(t.name));
            l.ran = why.empty();
            if (const std::shared_ptr<State> sp = wp.lock()) {
                std::lock_guard lock(sp->mu);
                sp->listed = std::move(l);
            }
            wake();
        }).detach();
        return;
    }
    std::string build;
    for (const BuildTask& t : u.tasks)
        if (t.system == "CMake" && t.cmd.find("cmake --build ") != std::string::npos && t.cmd.find("--target") == std::string::npos && (build.empty() || task_key(t) == u.current))
            build = t.cmd.substr(t.cmd.rfind("cmake --build "));
    if (build.empty()) return host_.notify("Configure the project first: its targets are the build folder's");
    if (u.listing) return;  // (the picker opens when they are listed)
    // ("cmake --build DIR --parallel" or "cmake --build --preset P": its help.)
    if (const size_t par = build.find(" --parallel"); par != std::string::npos) build.resize(par);
    // One command for both (one round trip on another machine): CMake's
    // help, then, after a form feed, Ninja's own list of what it makes when
    // the help is Ninja's (make would take -t for touch).
    const std::string sh = "command -v cmake >/dev/null 2>&1 || { echo blit-no-cmake; exit 1; }; o=$(" + build +
                           " --target help); s=$?; printf '%s\\n\\f\\n' \"$o\"; case \"$o\" in *': phony'*) " + build + " -- -t targets all;; esac; exit $s";
    u.listing = true;
    thread_start([wp = std::weak_ptr<State>(s_), root = u.root, sh] {
        State::Listed l;
        // (The active configuration's, as CMake described it: nothing run.)
        CmakeModel m;
        std::string why;
        if (const std::string active = is_remote(root) ? std::string() : cmake_active_build(root); !active.empty() && cmake_read(active, &m, &why)) {
            l.ran = true;
            l.targets.push_back("all");
            for (const CmakeTarget& t : m.targets)
                if (t.type != "UTILITY" && t.type != "INTERFACE_LIBRARY") l.targets.push_back(t.name);
            if (const std::shared_ptr<State> sp = wp.lock()) {
                std::lock_guard lock(sp->mu);
                sp->listed = std::move(l);
            }
            return wake();
        }
        std::string out;
        const bool ok = fs_run(root, sh, &out, 60000);
        bool said = false;
        l.targets = cmake_targets(out, &said);
        l.ran = ok || said;
        if (!ok && out.starts_with("blit-no-cmake")) {  // (the shell that would run it found none)
            std::string host, there;
            split_remote(root, &host, &there);
            l.missing = not_installed("cmake", host);
        }
        const std::shared_ptr<State> sp = wp.lock();
        if (!sp) return;
        {
            std::lock_guard lock(sp->mu);
            sp->listed = std::move(l);
        }
        wake();
    }).detach();
}

// The target the file in front is built into, built once: found in what
// CMake or Meson says of the build folder (off the main thread: CMake may
// have to be asked first, which configures again), chosen where it is in
// several. The Build tab's Target row is left as it was.
void Builds::build_of_file() {
    build_when_ready([this] {
        State& u = *s_;
        const std::string file = host_.vars().file;
        if (file.empty()) return host_.notify("Build the target of a file: a saved file of a CMake or Meson project", 1);
        if (u.owning) return;
        if (const std::string why = run_refused("the build of " + file.substr(file.rfind('/') + 1)); !why.empty()) return host_.notify(why, 1);
        std::string host, there;
        if (!split_remote(u.root, &host, &there)) there = u.root;
        // The task that builds: the one of the folder nearest the file, then the chosen one, then the first.
        const BuildTask* t = nullptr;
        std::tuple<size_t, bool, bool> best;
        for (const BuildTask& b : u.tasks) {
            if ((b.system != "CMake" && b.system != "Meson") || b.config || build_dir_named(b.cmd).empty() || b.cmd.find("--target") != std::string::npos || b.cmd.find("--clean") != std::string::npos) continue;
            const std::string in = folder_in(there, b.cwd);
            const std::tuple<size_t, bool, bool> is{file.starts_with(in + "/") ? in.size() : 0, task_key(b) == u.current, b.def};
            if (!t || is > best) t = &b, best = is;
        }
        if (!t) return host_.notify("No CMake or Meson build here to build a file's target with", 1);
        if (!t->missing.empty()) return host_.notify(t->missing, 1);
        if (!host_.trusted_for(u.root, *t)) return;
        const std::string base = folder_in(u.root, t->cwd);
        std::string dir = build_dir_named(t->cmd);
        if (dir == "--preset") {  // (its build preset's folder: the active one, else the one its configure preset has)
            std::string_view preset = std::string_view(t->cmd).substr(t->cmd.find("cmake --build --preset ") + 23);
            preset = preset.substr(0, preset.find(' '));
            dir = !is_remote(u.root) && t->cwd.empty() ? cmake_active_build(u.root) : std::string();
            if (dir.empty()) dir = cmake_build_preset_dir(base, preset);
            if (dir.empty()) return host_.notify("The build folder of the preset " + std::string(preset) + " is not known", 1);
        }
        const std::string build = dir.starts_with('/') ? (host.empty() ? dir : remote_path(host, dir)) : base + "/" + dir;
        u.owning = true;
        host_.notify("Looking for the target of " + file.substr(file.rfind('/') + 1) + "\xE2\x80\xA6");
        thread_start([wp = std::weak_ptr<State>(s_), root = u.root, key = task_key(*t), meson = t->system == "Meson", setup = t->setup, base, build, file, remote = !host.empty()] {
            State::Owners o{root, key, file, {}, {}, {}};
            std::vector<BuildTarget> targets;
            if (meson) {
                targets = meson_targets(build, &o.why);
            } else {
                CmakeModel m;
                std::string why, said, on, path;
                if (fs_kind(build + "/CMakeCache.txt") != 1) {
                    o.why = "Configure the project first: its targets are the build folder's";
                } else if (!cmake_read(build, &m, &why)) {
                    // (Not asked yet: asked, and the folder configured again, as it was.)
                    const std::string cmd = (setup.empty() ? std::string() : setup + " && ") + "cmake " + sh_word(split_remote(build, &on, &path) ? path : build);
                    why.clear();
                    if (!cmake_query(build, &why) || !fs_run(base, project_env_exports(project_env(base).vars) + cmd + " 2>&1", &said, 600'000)) o.why = "CMake could not configure the build folder again to say its targets" + (why.empty() ? std::string(": the Configure task shows why") : ": " + why);
                    else if (!cmake_read(build, &m, &why)) o.why = "CMake did not say its targets: " + why;
                }
                targets = cmake_build_targets(m);
            }
            o.targets = targets_of_file(targets, file, &o.by);
            // (A folder reached through a link: the tools have its real path.)
            if (o.targets.empty() && !remote) o.targets = targets_of_file(targets, real_path(file), &o.by);
            const std::shared_ptr<State> sp = wp.lock();
            if (!sp) return;
            {
                std::lock_guard lock(sp->mu);
                sp->owners = std::move(o);
            }
            wake();
        }).detach();
    });
}

void Builds::build_of_file_take() {
    State& u = *s_;
    const State::Owners o = std::move(*std::exchange(u.owned, {}));
    u.owning = false;
    host_.unnotify_starting("Looking for the target of ");
    if (o.root != u.root) return;  // (the folder left since)
    const std::string name = o.file.substr(o.file.rfind('/') + 1);
    if (!o.why.empty()) return host_.notify(o.why, 1);
    if (o.targets.empty()) return host_.notify("No target builds " + name + ", nor a source of its name", 1);
    const auto go = [this, key = o.key, name, by = o.by](const std::string& target) {
        const std::vector<BuildTask>& tasks = s_->tasks;
        const auto t = std::ranges::find_if(tasks, [&](const BuildTask& b) { return task_key(b) == key; });
        if (t == tasks.end()) return;
        host_.notify("Building " + target + ", the target of " + (by.empty() ? name : by.substr(by.rfind('/') + 1) + ", taken for " + name + "'s"));
        const std::string cmd = with_choices(*t, t->cmd, nullptr, &target);
        build_run(static_cast<int>(t - tasks.begin()), t->system == "CMake" ? cmake_asked(t->cwd.empty() ? s_->root : std::string(), cmd) : cmd);
    };
    if (o.targets.size() == 1) return go(o.targets[0].name);
    std::vector<std::string> items;
    for (const BuildTarget& t : o.targets) items.push_back(t.name + "  (" + t.kind + ")");
    host_.choose_item(name + " is in " + std::to_string(items.size()) + " targets", std::move(items), [go, targets = o.targets](int i) {
        if (i >= 0 && static_cast<size_t>(i) < targets.size()) go(targets[static_cast<size_t>(i)].name);
    });
}

// A run that failed, with no error in what it printed: said so, wherever
// its problems are (the Run button, the Problems tab, F8), so that a red
// button never stands over "No problems".
int Builds::build_failed() const {
    const State::Run* r = s_->run_of(s_->doc);
    return r && !State::failure_of(*r).empty() ? r->status : 0;
}

std::string Builds::build_failure() const {
    const State::Run* first = nullptr;
    for (const State::Run& r : s_->runs)
        if (!State::failure_of(r).empty() && (!first || r.order < first->order)) first = &r;
    return first ? State::failure_of(*first) : std::string();
}

// ---------------------------------------------------------------- problems from a file

void Builds::build_read(const std::string& path) {
    State& u = *s_;
    u.reading = true;
    thread_start([wp = std::weak_ptr<State>(s_), path, order = host_.remarks_order()] {
        State::Read r;
        constexpr std::string_view kRemarks = "optimisation remarks";
        r.path = path;
        std::string text;
        if (!is_remote(path) && fs_kind(path) == 2) {
            // A folder: every SARIF file and optimisation remarks file in it
            // (scan-build's reports, a build's .opt.yaml or .opt-record.json.gz), however deep.
            const std::vector<std::string> files = files_under(path, {".sarif", ".opt.yaml", ".opt-record.json.gz", ".opt-record.json"}, 8, 5000);
            auto exists = [](const std::string& p) {
                struct stat st;
                return ::stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
            };
            constexpr size_t kMost = 200000;  // (more than are shown: the hottest of them are)
            std::vector<std::string> kinds;
            for (const std::string& f : files) {
                std::string one, kind, ignore;
                std::vector<BuildProblem> found;
                if (r.found.size() >= kMost || !fs_read_whole(f, &one, &ignore, 256ull << 20, std::stop_token())) continue;
                if (!read_problems(one, f, exists, &found, &kind)) continue;
                if (std::ranges::find(kinds, kind) == kinds.end()) kinds.push_back(kind);
                for (BuildProblem& p : found)
                    if (r.found.size() < kMost) r.found.push_back(std::move(p));
            }
            if (order && kinds == std::vector<std::string>{std::string(kRemarks)}) order(&r.found);
            if (r.found.size() > BuildScan::kMaxProblems) r.found.resize(BuildScan::kMaxProblems);
            r.ok = !files.empty();
            r.kind = std::to_string(files.size()) + (files.size() == 1 ? " file" : " files");
            for (size_t i = 0; i < kinds.size(); ++i) r.kind += (i ? ", " : ": ") + kinds[i];
            if (files.empty()) r.why = "it has no SARIF or optimisation remarks files";
        } else if (!fs_read_whole(path, &text, &r.why, 256ull << 20, std::stop_token())) {
            if (r.why.empty()) r.why = "it is not there";
        } else {
            std::function<bool(const std::string&)> exists;
            if (!is_remote(path))  // (not looked for on another machine: a round trip each)
                exists = [](const std::string& p) {
                    struct stat st;
                    return ::stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
                };
            r.ok = read_problems(text, path, exists, &r.found, &r.kind);
            if (order && r.kind == kRemarks) order(&r.found);
        }
        const std::shared_ptr<State> sp = wp.lock();
        if (!sp) return;
        {
            std::lock_guard lock(sp->mu);
            sp->read = std::move(r);
        }
        wake();
    }).detach();
}

void Builds::build_given(const std::string& name, const std::string& kind, std::vector<BuildProblem> found) {
    State& u = *s_;
    State::Read r;
    r.path = name, r.kind = kind, r.ok = true, r.found = std::move(found);
    {
        std::lock_guard lock(u.mu);
        u.read = std::move(r);
    }
    u.reading = true;
    wake();
}

// ---------------------------------------------------------------- the Run button

// Its words: the task (or Stop, while it runs), and how many errors its
// output has reported, else that it failed, else warnings
// ("\xE2\x96\xB6 Build (debug) \xC2\xB7 3 errors", "\xC2\xB7 failed (exit 2)").
std::string Builds::build_label(int window_w) const {
    const State& u = *s_;
    std::string name = u.current.substr(u.current.find('\t') + 1);
    if (width_of(name) > 24) {
        size_t at = 0;
        for (u32 k = 0; k < 23 && at < name.size(); ++k) at += decode_utf8(reinterpret_cast<const u8*>(name.data()) + at, name.size() - at).len;
        name = name.substr(0, at) + "\xE2\x80\xA6";
    }
    std::string label = u.running ? "\xE2\x96\xA0 Stop" : "\xE2\x96\xB6 " + name;
    const bool staged = u.running && !u.progress.stage.empty();
    if (staged) label = "\xE2\x96\xA0 " + BuildScan::progress_words(u.progress, false);  // (an engine's stage: "Program 62% 25.4/41.2 KB")
    else if (u.running && u.steps.any()) label += " " + build_steps_words(u.steps);  // (the build's own count: "\xE2\x96\xA0 Stop 412/1290")
    if (const State::Run* r = u.running ? u.run_of(u.doc) : nullptr; r && r->lasting)  // (a long task: which, unless its stage says, and its time)
        label += (staged ? std::string() : " " + fit_text(r->name, 24)) + " " + clock_text(now_ns() - r->started_ns);
    // (Its run's problems: the other runs' are theirs, in the Problems tab and the status bar.)
    // (Another task's run, from its row: its problems are its own, in the
    // Problems tab and the status bar, not the button's.)
    const bool mine = u.last_key.empty() || u.last_key == u.current;
    const State::Run* const last = mine ? u.run_of(u.doc) : nullptr;
    const u32 errors = last ? last->errors : 0, warnings = last ? last->warnings : 0;
    const int failed = mine ? build_failed() : 0;
    // (A test task's errors are its tests that failed: said so.)
    const bool tests = name.starts_with("Test");
    if (errors) label += " \xC2\xB7 " + std::to_string(errors) + (tests ? " failed" : errors == 1 ? " error" : " errors");
    else if (failed) label += " \xC2\xB7 failed (" + (u.last_missing.empty() ? ended_words(failed) : u.last_missing.substr(0, u.last_missing.find(" on "))) + ")";
    if (!errors && warnings) label += (failed ? ", " : " \xC2\xB7 ") + std::to_string(warnings) + (warnings == 1 ? " warning" : " warnings");
    // What the last run came to, where it leaves the tabs there room (a third of the window at most);
    // where it does not, without its time ("Flashed 170.5 KB, verified"), else its words before it.
    if (const TabLooks tl = host_.looks(); !u.running && mine && !u.summary.empty() && tl.font && tl.font->cell_w() > 0) {
        const u32 room = static_cast<u32>(window_w / tl.font->cell_w() / 3);
        const size_t time = u.summary.find(" in ");
        const size_t after = time == std::string::npos ? time : u.summary.find(',', time);
        for (const std::string& s : {u.summary, time == std::string::npos ? std::string() : u.summary.substr(0, time) + (after == std::string::npos ? "" : u.summary.substr(after)),
                                     time == std::string::npos ? std::string() : u.summary.substr(0, time)})
            if (!s.empty() && width_of(label) + 3 + width_of(s) <= room) {
                label += " \xC2\xB7 " + s;
                break;
            }
    }
    return label;
}

std::string Builds::build_activity(int window_w) const {
    const State& u = *s_;
    const State::Run* r = u.run_of(u.doc);
    // (A build run first, for something that waits on it: said so, "make, then Record".)
    if (u.running && u.first && !u.first->ended && u.doc == u.first->doc) return "\xE2\x96\xA0 " + fit_text(u.first->task, 24) + ", then " + u.first->what;
    if (u.chain && u.chain->at < u.chain->steps.size()) return "\xE2\x96\xA0 " + fit_text(u.chain->steps[u.chain->at].task.name, 24) + ", then " + u.chain->what;  // (a service that something waits for)
    if (u.running || !r || r->running) return build_label(window_w);
    // (The task that ran, not the one chosen now: a Test run is not "Build".)
    std::string label = "\xE2\x96\xB6 " + fit_text(r->name, 24);
    const bool failed = r->status != 0 && !r->stopped;
    if (r->errors) label += " \xC2\xB7 " + std::to_string(r->errors) + (r->errors == 1 ? " error" : " errors");
    else if (r->stopped) label += " \xC2\xB7 Stopped";
    else if (failed) label += " \xC2\xB7 failed (" + (r->missing.empty() ? ended_words(r->status) : r->missing.substr(0, r->missing.find(" on "))) + ")";
    if (!r->errors && r->warnings) label += (failed || r->stopped ? ", " : " \xC2\xB7 ") + std::to_string(r->warnings) + (r->warnings == 1 ? " warning" : " warnings");
    if (failed || r->stopped || r->errors) return label;
    // (What it came to, as the Run button says it ("Flashed 3.6 KB in 6.5 s"),
    // else how long it took.)
    if (!u.summary.empty()) return label + (r->warnings ? ", " : " \xC2\xB7 ") + u.summary;
    const double s = r->ended_ns > r->started_ns ? static_cast<double>(r->ended_ns - r->started_ns) * 1e-9 : 0;
    (void)window_w;
    return label + (r->warnings ? ", " : " \xC2\xB7 ") + "Done in " + time_text(s * 1e9);
}

// At the window's top right, at the end of the tab bar there: the task
// chosen, to run it (or, while it runs, to stop it). Made before the
// splits are laid out, so the tab bar there knows to end before it.
void Builds::build_measure(int window_w, int bar, bool start_shown) {
    State& u = *s_;
    // A long task's time: what shows it is made again when its seconds have
    // changed (a frame comes when a line does, or from build_wait_ms).
    if (const State::Run* r = u.ticking()) {
        if (const i64 s = static_cast<i64>((now_ns() - r->started_ns) / 1'000'000'000ull); s != u.clock_shown) u.clock_shown = s, ++c_.gen;
    } else {
        u.clock_shown = -1;
    }
    u.reserve = 0;
    const TabLooks tl = host_.looks();
    if (u.current.empty() || !tl.font || !bar || start_shown) return;
    Font& font = *tl.font;
    const int cw = font.cell_w();
    // (Its cells made again only when what they show has changed.)
    const u64 key = c_.gen * 1000003ull ^ font.generation() * 31 ^ 1 ^ (u.summary.empty() ? 0 : static_cast<u64>(window_w) << 40);  // (the window's width: whether the summary has room)
    if (key != u.drawn) {
        u.drawn = key;
        const std::string label = build_label(window_w);
        const u32 cols = width_of(label) + 2;
        u.box.resize(cols, 1);
        const State::Run* last = u.run_of(u.doc);  // (one Stop ended did not fail)
        u.box.put(font, 0, 1, label, u.running || (last && ((last->status > 0 && !last->stopped) || last->errors)) ? kInkDiagnostic : kInkAccent, Font::kBold);
        for (u32 c = 0; c < cols; ++c) u.box.cells[c] |= kCellHover;
    }
    u.reserve = static_cast<int>(u.box.cols) * cw + cw;
}

int Builds::build_reserve() const { return s_->reserve; }

void Builds::build_layout(int w, int bar, FrameDesc& fd) {
    State& u = *s_;
    u.bx0 = u.bx1 = 0;
    if (!u.reserve || fd.popup_count >= std::size(fd.popups)) return;
    const TabLooks tl = host_.looks();
    Font& font = *tl.font;
    const int cw = font.cell_w(), ch = font.cell_h();
    const int bw = u.reserve - cw / 2;
    u.bx1 = w - cw / 2;
    u.bx0 = u.bx1 - bw;
    u.by0 = std::max(0, (bar - ch) / 2 - ch / 8);
    u.by1 = std::min(bar, u.by0 + ch + ch / 4);
    Popup& q = fd.popups[fd.popup_count++];
    q = Popup{};
    q.x = u.bx0, q.y = u.by0, q.w = u.bx1 - u.bx0, q.h = u.by1 - u.by0;
    q.pad_x = (bw - static_cast<int>(u.box.cols) * cw) / 2, q.pad_y = (q.h - ch) / 2;
    q.cols = u.box.cols, q.rows = 1;
    q.cells = u.box.cells.data();
    q.border_px = 0;
    q.bg = tl.theme->bg;
    q.pill = std::max(2.0f, tl.look.pill);
    paint_sites(q, u.box);
    paint_hit(fd, PaintPart::kRunButton, {u.bx0, u.by0, u.bx1, u.by1}, "button");
}

bool Builds::build_mouse_down(const SDL_MouseButtonEvent& b, int px, int py) {
    State& u = *s_;
    if (u.bx1 <= u.bx0 || px < u.bx0 || px >= u.bx1 || py < u.by0 || py >= u.by1 || b.button != SDL_BUTTON_LEFT) return false;
    if (u.running) build_stop();
    else build_run(-1);
    return true;
}

// ---------------------------------------------------------------- for the tests

bool Builds::build_watch_ran(u32 times) const {
    const State& u = *s_;
    return !u.watched.empty() && std::ranges::all_of(u.watched, [&](const State::Watched& w) {
        return w.watch->begun() && w.times >= times && !w.due && std::ranges::none_of(u.runs, [&](const State::Run& r) { return r.key == w.key && r.running && !r.service; });
    });
}

std::string Builds::build_dump(const std::string& what) {
    State& u = *s_;
#if BLIT_DEV
    if (what == "rows" || what == "shown") {  // the Build tab's task rows as drawn at the next frame (shown: as much as fitted), " | " between them
        build_settle();
        ++c_.gen;
        host_.frame();
        std::string out;
        for (const std::string& r : what == "rows" ? u.drawn_rows : u.drawn_shown) out += (out.empty() ? "" : " | ") + r;
        return out.empty() ? "no rows" : out;
    }
    if (what == "heading") {  // the line above the rows (the folder's), as drawn at the next frame
        build_settle();
        ++c_.gen;
        host_.frame();
        return u.drawn_heading.empty() ? "none" : u.drawn_heading;
    }
#endif
    if (what == "services") {
        std::string out;
        for (const State::Run& r : u.runs)
            if (r.service) out += "[" + r.name + ": " + (r.running ? r.ready ? "ready" : "starting" : r.stopped ? "stopped" : "ended") + "]";
        return out.empty() ? "no services" : out;
    }
    if (what == "watches") {
        std::string out;
        for (const State::Watched& w : u.watched) out += "[" + w.name + " on " + w.globs + ": " + std::to_string(w.times) + "]";
        return out.empty() ? "no watches" : out;
    }
    if (!what.empty()) {  // a run's output: the last run's ("text"), or a long task's by its name; its lines after "|"
        host_.term_sync();
        u64 id = what == "text" ? u.doc : 0;
        for (const State::Run& r : u.runs)
            if (r.lasting && r.name == what) id = r.doc;
        TermLines lines;
        if (!host_.term_lines(id, &lines)) return "no output";
        std::string out;
        each_line(lines.text, [&](std::string_view line) {
            while (!line.empty() && line.back() == ' ') line.remove_suffix(1);
            if (!line.empty()) out += "|" + std::string(line);
        });
        return out;
    }
    build_settle();
    std::string out, system;
    for (const BuildTask& t : u.tasks) {
        if (t.system != system) out += (out.empty() ? "" : " | ") + (system = t.system) + ":";
        out += " " + std::string(task_key(t) == u.current ? ">" : "") + t.name;
    }
    if (out.empty()) out = "nothing";
    if (u.running) out += " (running)";
    if (u.last_status >= 0) out += " (last: " + std::to_string(u.last_status) + ")";
    if (const State::Run* r = u.run_of(u.doc); r && r->stopped) out += " (stopped)";
    if (!u.summary.empty()) out += " (" + u.summary + ")";
    for (const State::Run& r : u.runs)  // (the long tasks' runs whose tabs are open)
        if (r.lasting)
            out += " [" + r.name + ": " + (r.running ? "running " + clock_text(now_ns() - r.started_ns) : r.stopped ? std::string("stopped") : "ended " + std::to_string(r.status)) + "]";
    return out;
}

// The Run button's words, and the last run's task row's (as drawn), for the tests.
std::string Builds::build_progress_dump(int window_w) {
    host_.term_sync();
    const State& u = *s_;
    const State::Run* run = u.run_of(u.doc);
    std::string row = u.running                 ? "running\xE2\x80\xA6"
                      : run && run->stopped     ? "stopped"
                      : run && State::sim_failed(*run) ? State::sim_failed_words(run->errors)
                      : u.last_status == 0      ? "done"
                      : !u.last_missing.empty() ? u.last_missing.substr(0, u.last_missing.find(" on "))
                      : u.last_status > 0       ? "failed: exited with code " + std::to_string(u.last_status)
                                                : "";
    if (u.running && (!u.progress.stage.empty() || !u.progress.done.empty())) row = BuildScan::progress_words(u.progress, true);
    if (!row.empty() && !u.summary.empty()) row = row == "stopped" && u.summary.starts_with("stopped") ? u.summary : row + " \xC2\xB7 " + u.summary;  // (as the Build tab's row has it)
    if (u.unrun) row = u.summary;
    return "button: " + build_label(window_w) + " | row: " + row;
}

std::string Builds::build_wait_left() const {
    const State& u = *s_;
    std::string out;
    auto add = [&](bool b, const char* w) {
        if (b) out += (out.empty() ? "" : ", ") + std::string(w);
    };
    add(u.running, "the run");
    add(u.chain.has_value(), "a service");
    add(u.listing, "the targets' list");
    add(u.reading, "a file of problems");
    add(!u.python_waits.empty(), "the project's Python");
    add(u.first && u.first->ended, "the build first's end");
    return out.empty() ? "nothing" : out;
}

bool Builds::build_idle() const {
    const State& u = *s_;
    return !u.running && !u.chain && !u.listing && !u.owning && !u.reading && !u.choosing && u.python_waits.empty() && !(u.first && u.first->ended);
}

bool Builds::build_live() const {
    return std::ranges::any_of(s_->runs, [](const State::Run& r) { return r.running; });
}

u64 Builds::build_overs() const { return s_->overs; }

bool Builds::build_busy() const {
    const State& u = *s_;
    return u.looking || u.listing || u.owning || u.reading || u.choosing || !u.when_ready.empty() || !u.python_waits.empty();
}

}  // namespace blit

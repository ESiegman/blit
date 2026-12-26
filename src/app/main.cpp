// blit's start: its arguments (files, --version, --drive, --bench...), a
// blit started apart from the terminal, files handed to a blit already
// running, then the App.
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#if !defined(_WIN32)
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/prctl.h>
#endif
#endif

#include <SDL3/SDL.h>

#include "app.hpp"
#include "appupdate.hpp"
#include "benchres.hpp"
#include "boardsim.hpp"
#include "cmdbench.hpp"
#include "confine.hpp"
#include "shaderbox.hpp"
#include "dumpserver.hpp"
#include "elfdiff.hpp"
#include "instance.hpp"
#if !defined(_WIN32)
#include "kernelkeep.hpp"
#endif
#include "loginpath.hpp"
#include "luakernel.hpp"
#include "bundledap.hpp"
#include "matlabsession.hpp"
#include "simcomparerun.hpp"
#include "simdap.hpp"
#include "memimage.hpp"
#include "process.hpp"
#include "regexengines.hpp"
#include "remote.hpp"
#include "sign.hpp"
#include "termkeep.hpp"
#if defined(__APPLE__)
#include "macapp.h"
#endif

namespace {

void usage() {
    std::puts(
        "usage: blit [options] [file...]\n"
        "       blit [options] file:LINE[:COL]    (a file at a line, as compilers and grep write it)\n"
        "       blit [options] folder             (a folder to work in: its session, if it has one)\n"
        "       blit [options] ssh://host/path    (a file or a folder on another machine)\n"
        "       blit [options] docker://name/path (one in a running container; podman://name/path, Podman's)\n"
        "       blit [options] k8s://pod/path     (one in a Kubernetes pod; k8s://namespace+pod+container/path)\n"
        "       blit [options] lima://name/path   (one in a Lima virtual machine; distrobox://name/path, orbstack://name/path)\n"
        "       blit [options] slurm://job/path   (one on the node a Slurm job runs on; condor://job/path, HTCondor's)\n"
        "       (docker://name@host/path and the like: through another machine, slurm://job@login/path)\n"
        "       blit [options] --notes [FOLDER] [note.md...]   (the Notes window: the notes folder of the settings, or one given)\n"
        "With a blit already running, the files open in its window and this one goes.\n"
        "  -n, --new          a blit of its own, even with one running\n"
        "  -w, --wait         wait until the files' tabs are closed (git's editor: blit -w)\n"
        "  -                  what comes on stdin, in a new tab (`make 2>&1 | blit -`)\n"
        "  --diff A B [NAME]  compare two files, or two folders, and wait until the tab is closed (git difftool);\n"
        "                     two ELF files: their sections, symbols and sizes compared, printed (exit 0 same, 1 differ, 2 trouble)\n"
        "  --merge LOCAL REMOTE BASE MERGED   merge into MERGED in a merge tab, and wait until it is closed (git mergetool)\n"
        "  --memory-image ELF FILE   a program as the words a design's memory starts with ($readmemh), and exit;\n"
        "                     [--width 32] [--base ADDRESS] [--words COUNT]: the memory's (as the program needs, if not given)\n"
        "  --remote-command NAME   run a command (as the command search names it, or :Ex) in the running blit; JSON out\n"
        "  --remote-eval LUA       run Lua in the running blit (as init.lua runs); what it returns, as JSON\n"
        "  --remote-query state    the running blit's state (open files, cursors, what is working), as JSON\n"
        "  --headless         no window, no GPU: init.lua and the plugins run, then blit exits (1 if they failed)\n"
        "  --lua FILE [ARG...]   run a Lua script headless, with init.lua's blit table; ARGs in `arg` and `...`;\n"
        "                     print() to stdout, errors to stderr; exit 1 on an error (os.exit(N) to choose)\n"
        "  --lua-test [PATH...]  run Lua tests headless: *_test.lua under each folder (default: tests/lua, else .), and\n"
        "                     files named; test(name, fn), describe/it, assert_eq...; exit 1 if any failed\n"
        "  --config FILE      init.lua to run: settings, mappings, plugins (default: ~/.config/blit/init.lua)\n"
        "  --clean            start with no init.lua, plugins or project scripts (to get out of one that breaks blit); a blit of its own\n"
        "  --font NAME        font family or font file; overrides the config\n"
        "  --size PT          font size in points; overrides the config\n"
        "  --line N           open at line N\n"
        "  --debug-gpu        enable GPU validation (Metal's debug layer, Vulkan's validation layers)\n"
        "  --version          print the version and the build, then exit\n"
        "  --info             print the version, the settings and font in use, then exit\n"
        "  --doctor           --info and how blit finds the desktop: display server, scales, input method, GPU, fonts, limits\n"
        "  --software         draw with the CPU (Vulkan's lavapipe), not the GPU; as BLIT_SOFTWARE=1\n"
        "  --grammars         list the tree-sitter grammars blit can install\n"
        "  --install-grammar NAME[,NAME...]   fetch and build grammars (\"all\" for every one)\n"
        "  --verify-release FILE NAME   check FILE against FILE.minisig2 (or .minisig) with the release key built in, signed as NAME\n"
        "  --go-back          put back the blit kept from before the last update (no network, no window)\n"
        "  --uninstall [--purge]   take out the blit the installer put in (--purge: its settings and data too)"
#if BLIT_DEV
        "\n"
        "benchmarks and tests (Debug builds only):\n"
        "  --bench NAME       startup | scroll | select | jump | hscroll | type | assist | popups | pace | keypress | motionkeys | idle | term\n"
        "  --frames N         length of the benchmark\n"
        "  --offscreen WxH    render to a texture, no window\n"
        "  --scale S          pixels per point (default: from the display)\n"
        "  --shot FILE.bmp    render one frame to an image and exit\n"
        "  --script EVENTS    input to replay before --shot, e.g. \"text:hi;key:shift+Left;wheel:-2\"\n"
        "  --select-all       start with everything selected\n"
        "  --fps-cap HZ       hold offscreen drawing to HZ frames a second (a window is held to its display's rate anyway)"
#endif
    );
}

// file:LINE and file:LINE:COL, as compilers and grep print them, when no
// file has that whole name.
blit::OpenAsk place_of(const char* a) {
    blit::OpenAsk f;
    f.path = a;
#if !defined(_WIN32)
    if (blit::is_remote(f.path) || ::access(a, F_OK) == 0) return f;
    auto number_at_end = [](std::string& s, blit::u64* out) {
        const size_t colon = s.rfind(':');
        if (colon == std::string::npos || colon == 0 || colon + 1 == s.size()) return false;
        blit::u64 v = 0;
        for (size_t i = colon + 1; i < s.size(); ++i) {
            if (s[i] < '0' || s[i] > '9') return false;
            v = v * 10 + static_cast<blit::u64>(s[i] - '0');
        }
        s.resize(colon);
        *out = v;
        return true;
    };
    std::string rest = f.path;
    blit::u64 first = 0, second = 0;
    if (!number_at_end(rest, &first)) return f;
    if (number_at_end(rest, &second)) {  // file:LINE:COL
        f.line = second;
        f.col = first;
    } else {
        f.line = first;
    }
    f.path = rest;
#endif
    return f;
}

#if !defined(_WIN32)
// A blit apart from this terminal (its own session, no output here), for
// `blit -w` when none was running: the files go to it, and this one waits.
bool start_apart() {
    const std::string self = blit::program_path();
    if (self.empty()) return false;
    return blit::process_start_apart({self});
}

// `blit --uninstall`: the installer's script that came with this blit
// (packaging/install.sh: blit.app's Contents/Resources, or share/blit beside
// bin/), run with --uninstall and whatever followed (--purge).
int uninstall(int argc, char** argv) {
    const std::string self = blit::program_path();
    const size_t slash = self.find_last_of('/');
    const std::string dir = slash == std::string::npos ? std::string(".") : self.substr(0, slash);
#if defined(__APPLE__)
    std::string script = dir + "/../Resources/install.sh";
#else
    std::string script = dir + "/../share/blit/install.sh";
#endif
    if (self.empty() || ::access(script.c_str(), R_OK) != 0) {
        std::fprintf(stderr,
                     "blit: this blit did not come with its uninstaller (a build of its own, or an AppImage: delete it as it is).\n"
                     "For a blit the installer put in place:\n"
                     "  curl -fsSL https://github.com/ESiegman/blit/releases/latest/download/install.sh | sh -s -- --uninstall\n");
        return 1;
    }
    std::string sh = "sh", flag = "--uninstall";
    std::vector<char*> args = {sh.data(), script.data(), flag.data()};
    for (int i = 2; i < argc; ++i) args.push_back(argv[i]);
    args.push_back(nullptr);
    ::execv("/bin/sh", args.data());
    std::perror("/bin/sh");
    return 127;
}

#endif

}  // namespace

int main(int argc, char** argv) {
#if !defined(_WIN32)
    // Run by ssh to ask a question (a password, a passphrase): the blit that
    // started that ssh shows it, and the answer is printed here (remote.cpp).
    if (const char* sock = std::getenv("BLIT_ASKPASS_SOCKET"); sock && *sock && argc == 2) return blit::remote_askpass(sock, argv[1]);
#endif
#if defined(__linux__)
    // A memory profile's perf, run through this (profile.cpp): it and the
    // program it starts without transparent huge pages, so that each page
    // fault is a page.
    if (argc >= 3 && !std::strcmp(argv[1], "--exec-without-huge-pages")) {
        ::prctl(PR_SET_THP_DISABLE, 1, 0, 0, 0);
        ::execvp(argv[2], argv + 2);
        std::perror(argv[2]);
        return 127;
    }
#endif
#if !defined(_WIN32)
    // A program that may write in a few folders only (confine.hpp).
    if (argc >= 2 && !std::strcmp(argv[1], "--confined")) return blit::confined_main(argc, argv);
#endif
    // MATLAB's debugger, for the Debug tab (matlabdap.cpp).
    if (argc >= 2 && !std::strcmp(argv[1], "--matlab-dap")) return blit::matlab_dap_main();
    // A debug bundle's stop, for the Debug tab (bundledap.cpp).
    if (argc >= 3 && !std::strcmp(argv[1], "--bundle-dap")) return blit::bundle_dap_main(argv[2]);
    // A simulation's, line by line (simdap.cpp).
    if (argc >= 3 && !std::strcmp(argv[1], "--lua-cells")) return blit::lua_cells_main(argv[2]);
    if (argc >= 2 && !std::strcmp(argv[1], "--sim-dap")) return blit::sim_dap_main();
    // Run by git bisect run, for benchmark results to decide (appgit.cpp).
    if (argc >= 2 && !std::strcmp(argv[1], "--bisect-bench")) return blit::bench_bisect(argc, argv);
    // "Benchmark commands", in its terminal (cmdbench.hpp).
    if (argc >= 2 && !std::strcmp(argv[1], "--bench-commands")) return blit::cmdbench_main(argc, argv);
    // A regular expression tried by the system's PCRE2 (regexengines.hpp).
    if (argc >= 2 && !std::strcmp(argv[1], "--shader-run")) return blit::shader_run_main();
    if (argc == 4 && !std::strcmp(argv[1], "--regex-pcre2")) return blit::regex_pcre2_main(argv[2], argv[3]);
    // A crash dump served to gdb, which starts this itself (dumpserver.hpp).
    if (argc >= 3 && !std::strcmp(argv[1], "--dump-server")) return blit::dump_server_main(argv[2], argc >= 4 ? argv[3] : "");
    // A board script run on a simulated board, in its terminal or in CI (boardsim.hpp).
    if (argc >= 2 && !std::strcmp(argv[1], "--board-sim")) return blit::board_sim_main(argc, argv);
    // A program as the file a design's memory is read from, before a simulation of it or in a Makefile (memimage.hpp).
    if (argc >= 2 && !std::strcmp(argv[1], "--memory-image")) return blit::memory_image_main(argc, argv);
    // A program on a simulator and on its board, compared, in a terminal or in CI (simcomparerun.hpp).
    if (argc >= 2 && !std::strcmp(argv[1], "--board-compare")) return blit::board_compare_main(argc, argv);
#if !defined(_WIN32)
    // A terminal's program kept running apart from the window (termkeep.hpp).
    if (argc == 2 && !std::strcmp(argv[1], "--keep-terminal")) return blit::keep_terminal_main();
    // A notebook's or a note's kernel kept running, the same way (kernelkeep.hpp).
    if (argc == 2 && !std::strcmp(argv[1], "--keep-kernel")) return blit::keep_kernel_main();
#endif
    // A fetched release checked against its signature, apart from the window (appupdate.cpp).
    if (argc == 4 && !std::strcmp(argv[1], "--verify-release")) return blit::sign_verify_release(argv[2], argv[3]);
#if !defined(_WIN32)
    if (argc >= 2 && !std::strcmp(argv[1], "--uninstall")) return uninstall(argc, argv);
    if (argc == 2 && !std::strcmp(argv[1], "--go-back")) return blit::UpdateFeature::go_back_here();
#endif
#if !defined(_WIN32)
    // A write to a pipe whose reader has gone (a language server, git, ssh
    // that ended) fails with EPIPE, and never ends blit; from the start, not
    // from whichever of those came first. Not passed on to the programs
    // blit starts (spawn.hpp; pty.cpp for terminals).
    std::signal(SIGPIPE, SIG_IGN);
#endif
    blit::Options opt;
    opt.t_main = blit::now_ns();
    std::vector<blit::OpenAsk> named;
    bool alone = false, wait = false, from_stdin = false;
    std::string compare;           // (--diff, --merge: git's difftool and mergetool)
    std::vector<std::string> raw;  // (the names given, as they were given)
    blit::InstanceAsk remote;  // (--remote-*: a script's ask of the blit running)
    for (int i = 1; i < argc; ++i) {
        const char* a = argv[i];
        auto value = [&]() -> const char* {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "blit: %s needs a value\n", a);
                std::exit(2);
            }
            return argv[++i];
        };
        if (!std::strcmp(a, "--config")) SDL_setenv_unsafe("BLIT_INIT", value(), 1);  // (init.lua is found by that name everywhere)
        else if (!std::strcmp(a, "--font")) opt.font = value();
        else if (!std::strcmp(a, "--size")) opt.pt = static_cast<float>(std::atof(value()));
        else if (!std::strcmp(a, "--line")) opt.goto_line = std::strtoull(value(), nullptr, 10);
        else if (!std::strcmp(a, "--col")) opt.goto_col = static_cast<blit::u32>(std::atoi(value()));
        else if (!std::strcmp(a, "--debug-gpu")) opt.debug = true;
        else if (!std::strcmp(a, "--clean")) opt.clean = alone = true;  // (not handed to a blit already running, which has its scripts)
        else if (!std::strcmp(a, "--info")) opt.info = true;
        else if (!std::strcmp(a, "--doctor")) opt.info = opt.doctor = true;
        else if (!std::strcmp(a, "--software")) SDL_setenv_unsafe("BLIT_SOFTWARE", "1", 1);  // (render.cpp: lavapipe)
        else if (!std::strcmp(a, "--grammars")) opt.list_grammars = true;
        else if (!std::strcmp(a, "--install-grammar")) {
            std::string_view names = value();
            while (!names.empty()) {
                const size_t comma = names.find(',');
                if (comma != 0) opt.install.emplace_back(names.substr(0, comma));
                names = comma == std::string_view::npos ? std::string_view{} : names.substr(comma + 1);
            }
        }
#if BLIT_DEV
        else if (!std::strcmp(a, "--bench")) opt.bench = value();
        else if (!std::strcmp(a, "--frames")) opt.frames = std::atoi(value());
        else if (!std::strcmp(a, "--offscreen")) std::sscanf(value(), "%dx%d", &opt.off_w, &opt.off_h);
        else if (!std::strcmp(a, "--scale")) opt.scale = static_cast<float>(std::atof(value()));
        else if (!std::strcmp(a, "--shot")) opt.shot = value();
        else if (!std::strcmp(a, "--script")) opt.script = value();
        else if (!std::strcmp(a, "--drive")) opt.drive = true;
        else if (!std::strcmp(a, "--select-all")) opt.select_all = true;
        else if (!std::strcmp(a, "--frames-in-flight")) opt.frames_in_flight = std::atoi(value());
        else if (!std::strcmp(a, "--present")) opt.present = value();
        else if (!std::strcmp(a, "--reference")) opt.reference = opt.headless = true;  // (docs/generate.py's)
        else if (!std::strcmp(a, "--launch-wall")) opt.launch_wall = std::atof(value());
        else if (!std::strcmp(a, "--fps-cap")) opt.fps_cap = static_cast<float>(std::atof(value()));
#endif
        else if (!std::strcmp(a, "--remote-command")) remote.command = value(), remote.remote = true;
        else if (!std::strcmp(a, "--remote-eval")) remote.eval = value(), remote.remote = true;
        else if (!std::strcmp(a, "--remote-query")) remote.query = value(), remote.remote = true;
        else if (!std::strcmp(a, "-")) from_stdin = true;
        else if (!std::strcmp(a, "-n") || !std::strcmp(a, "--new")) alone = true;
        else if (!std::strcmp(a, "-w") || !std::strcmp(a, "--wait")) wait = true;
        else if (!std::strcmp(a, "--notes")) opt.notes = true;
        else if (!std::strcmp(a, "--diff")) compare = "diff";
        else if (!std::strcmp(a, "--merge")) compare = "merge";
        else if (!std::strcmp(a, "--headless")) opt.headless = true;
        else if (!std::strcmp(a, "--lua") || !std::strcmp(a, "--lua-test")) {  // (the rest are the script's, or the tests')
            opt.headless = true;
            opt.lua_test = a[5] == '-';
            if (!opt.lua_test) opt.lua_script = value();
            opt.lua_args.assign(argv + i + 1, argv + argc);
            break;
        }
        else if (!std::strcmp(a, "-h") || !std::strcmp(a, "--help")) {
            usage();
            return 0;
        } else if (!std::strcmp(a, "--version") || !std::strcmp(a, "-V")) {
            std::printf("%s\n", blit::App::build_line().c_str());
            return 0;
        } else if (!std::strncmp(a, "-NS", 3) || !std::strncmp(a, "-Apple", 6)) {
            ++i;  // macOS launch services pass "-NSSomething value" pairs; not ours
        } else if (a[0] == '-' && a[1] == '-') {
            std::fprintf(stderr, "blit: unknown option %s\n", a);
            usage();
            return 2;
        } else {
            named.push_back(place_of(a));
            raw.emplace_back(a);
        }
    }
    // Two ELF files: what differs between them, printed (elfdiff.hpp), no window.
    if (compare == "diff" && raw.size() == 2 && !blit::is_remote(raw[0]) && !blit::is_remote(raw[1]) && blit::file_is_elf(raw[0]) && blit::file_is_elf(raw[1])) {
        std::string report;
        const int rc = blit::elf_diff_files(raw[0], raw[1], &report);
        std::fputs((report + "\n").c_str(), rc == 2 ? stderr : stdout);
        return rc;
    }
    if (!compare.empty()) {  // (the names are files as they are, not file:LINE)
        if (!(compare == "diff" ? raw.size() == 2 || raw.size() == 3 : raw.size() == 4)) {
            std::fprintf(stderr, compare == "diff" ? "blit: --diff takes two files or folders (and a name to show)\n" : "blit: --merge takes LOCAL REMOTE BASE MERGED\n");
            return 2;
        }
        named.clear();
        for (const std::string& r : raw) named.push_back({blit::is_remote(r) ? r : blit::full_path(r), 0, 0});
        wait = true;
    }
    if (opt.notes) {  // (the Notes window: a folder named first is its own, the rest are notes to open in it)
        if (wait || from_stdin || !compare.empty()) {
            std::fprintf(stderr, "blit: --notes opens the Notes window: not with --wait, --diff, --merge or -\n");
            return 2;
        }
        if (!raw.empty() && !named[0].path.ends_with(".md")) opt.notes_dir = raw[0], named.erase(named.begin());
        for (blit::OpenAsk& f : named) f.path = blit::is_remote(f.path) ? f.path : blit::full_path(f.path);
        opt.alone = alone;
    }
    if (opt.goto_line > 0 && !named.empty() && named[0].line == 0) named[0].line = opt.goto_line;

#if BLIT_DEV && defined(__APPLE__)
    // Run by the tests' harness (--offscreen), blit's own lines (its dumps
    // and notices) are what a test reads from its error output, and the
    // system's frameworks write log lines of their own there too (AppKit's
    // "NSSpellServer findMisspelledWordInString timed out" on a slow
    // machine): those go to /dev/null, and blit's to the output it was given.
    if (opt.off_w > 0) {
        // No Dock icon, no taking the focus from the person at the Mac, and
        // no "quit unexpectedly" dialog for a run with no window (SDL reads
        // this at SDL_Init: an accessory application).
        ::setenv("SDL_MAC_BACKGROUND_APP", "1", 1);
        const int own = ::dup(STDERR_FILENO), none = ::open("/dev/null", O_WRONLY);
        FILE* mine = own >= 0 && none >= 0 ? ::fdopen(own, "w") : nullptr;
        if (mine) {
            ::fcntl(own, F_SETFD, FD_CLOEXEC);  // (a program blit starts is given its own, or the null one)
            std::setvbuf(mine, nullptr, _IONBF, 0);
            ::dup2(none, STDERR_FILENO);
            stderr = mine;
        }
        if (none >= 0) ::close(none);
        if (!mine && own >= 0) ::close(own);
    }
#endif

#if !defined(_WIN32)
    // A script's ask of the blit running: its answer, a line of JSON, printed.
    if (remote.remote) {
        std::string reply;
        if (!blit::instance_remote(remote, &reply)) {
            std::fprintf(stderr, "blit: no blit of this program is running to ask\n");
            return 1;
        }
        std::fputs(reply.c_str(), stdout);
        return reply.find("\"ok\":true") != std::string::npos ? 0 : 1;
    }
#endif
    // `blit -`: stdin read whole, for a tab of its own (here, or in the blit running).
    std::string stdin_text;
    if (from_stdin) {
        char buf[65536];
        for (size_t n; (n = std::fread(buf, 1, sizeof buf, stdin)) > 0;) stdin_text.append(buf, n);
    }
#if !defined(_WIN32)
    // A blit of this program already running takes the files, unless this
    // run is one of the tools (or a test, or asked to be a blit of its own).
    bool tool = opt.info || opt.list_grammars || !opt.install.empty() || opt.headless;
#if BLIT_DEV
    tool = tool || opt.off_w > 0 || opt.bench || opt.shot || opt.script || opt.drive;
#endif
    if (!tool && !alone && !opt.notes) {  // (the Notes window hands over by itself, once its folder is known: App::notes_begin)
        blit::InstanceAsk ask;
        ask.wait = wait && !named.empty();
        for (const blit::OpenAsk& f : named) ask.files.push_back({blit::is_remote(f.path) ? f.path : blit::full_path(f.path), f.line, f.col});
        if (from_stdin) ask.has_text = true, ask.text = stdin_text;
        ask.compare = compare;
        int rc = blit::instance_hand_over(ask, blit::instance_front);
        if (rc >= 0) return rc;
        if (ask.wait && start_apart()) {
            for (int tries = 0; tries < 200 && rc < 0; ++tries) {  // (ten seconds for it to start listening)
                ::usleep(50'000);
                rc = blit::instance_hand_over(ask, blit::instance_front);
            }
            if (rc >= 0) return rc;
        }
    }
#endif
#if !defined(_WIN32)
    if (!tool || std::getenv("BLIT_LOGIN_ENV")) blit::adopt_login_path();  // (started from the Dock, a desktop's launcher: a login shell's environment)
#endif
    static std::string first;  // (opt.file points into it)
    if (opt.notes) {
        opt.more = std::move(named);
    } else if (!named.empty()) {
        first = named[0].path;
        opt.file = first.c_str();
        if (named[0].line > 0) opt.goto_line = named[0].line, opt.goto_at = named[0].col;
        opt.more.assign(named.begin() + 1, named.end());
    }
    if (from_stdin) opt.has_stdin = true, opt.stdin_text = std::move(stdin_text);
    if (!compare.empty()) {  // (no blit to hand it to: this one compares, and nothing waits)
        opt.compare = compare;
        for (const blit::OpenAsk& f : named) opt.compare_files.push_back(f.path);
        opt.file = nullptr, opt.more.clear();
    }
    if (opt.pt < 4 || opt.pt > 200) opt.pt = 0;  // unset or nonsense: the config decides
    if (opt.info && opt.off_w == 0) opt.off_w = opt.off_h = 64;  // no window needed
    int rc;
    // (blit's own folders the user's alone: they keep copies of what they work on.)
    // (Its settings' folder only where it is blit's own, not a --config file's.)
    const char* own_init = std::getenv("BLIT_INIT");
    const std::string init = own_init && *own_init ? std::string() : blit::default_init_path();
    blit::fs_private_roots(init.find('/') != std::string::npos ? init.substr(0, init.rfind('/')) : std::string());
    {
        blit::App app;
        rc = app.run(opt);
    }
    SDL_Quit();
    return rc;
}

// Zephyr's applications, found natively: the application (or, in a west
// workspace or a repository with a west.yml, each one under the folder),
// the build folders it has and what board each is for, read from the files
// west and CMake wrote there (zephyrproj.hpp), and west itself on the
// folder's machine: in the workspace's own .venv, as Zephyr's Getting
// Started guide has it, else on the PATH. Each build folder has its tasks:
// Build, Flash and the serial monitor for a board that is plugged in (its
// flash and its debugging are west's, by one of the runners the board
// has), a program run and debugged here for native_sim, and QEMU's for a
// board of QEMU's. The boards there are (some 1,600) are listed only when
// a build for another is asked for.
#include <algorithm>
#include <cstdlib>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "build.hpp"
#include "engine.hpp"
#include "missing.hpp"
#include "sdkfind.hpp"
#include "zephyrproj.hpp"

namespace blit {

using namespace sdk;

namespace {

// west on a machine, and the Zephyr a folder builds with.
struct WestPlace {
    std::string bin;   // the folder west is in, where it is not on the PATH
    std::string base;  // ZEPHYR_BASE, where the folder is in no workspace of its own
    std::map<std::string, std::string> config;  // .west/config
    std::string missing;
};

WestPlace west_look(const Machine& m, const std::string& root, const std::string& there) {
    WestPlace p;
    std::string top, base;
    // The workspace: the folder with .west in it, at or above this one.
    auto workspace = [&](const std::string& dir) {
        std::string text;
        if (!fs_read(m.at + dir + "/.west/config", &text, 1u << 16)) return false;
        top = dir;
        p.config = west_config(text);
        const auto z = p.config.find("zephyr.base");
        const std::string at = z == p.config.end() || z->second.empty() ? "zephyr" : z->second;
        base = at[0] == '/' ? at : top + "/" + at;
        return true;
    };
    bool inside = false;
    for (std::string dir = there; dir.size() > 1 && !inside;) {
        inside = workspace(dir);
        const size_t slash = dir.rfind('/');
        if (slash == std::string::npos || slash == 0) break;
        dir.resize(slash);
    }
    if (!inside) {  // (in none: ZEPHYR_BASE's, else the Getting Started guide's)
        std::string env;
        if (m.host.empty()) {
            if (const char* e = std::getenv("ZEPHYR_BASE")) env = e;
        } else {
            fs_run(root, "printf '%s' \"$ZEPHYR_BASE\"", &env, 10'000);
            env = std::string(trim(env));
        }
        if (!env.empty() && fs_kind(m.at + env) == 2) {
            base = env;
            top = env.substr(0, env.rfind('/'));
        } else {
            workspace(m.home + "/zephyrproject");
        }
        p.config.clear();  // (another workspace's: its board and folders are not this one's)
        p.base = base;
    }
    if (base.empty()) {
        p.missing = "Zephyr is not on " + machine_name(m.host) + " (no west workspace here or above, no ZEPHYR_BASE, no ~/zephyrproject)";
        return p;
    }
    for (const std::string& dir : {top + "/.venv/bin", there + "/.venv/bin", base + "/.venv/bin"})
        if (is_file(m, dir + "/west")) {
            p.bin = dir;
            return p;
        }
    if (!Engine::which(m.host, "west").empty()) return p;
    for (const std::string& dir : {m.home + "/zephyrproject/.venv/bin", m.home + "/.local/bin"})
        if (is_file(m, dir + "/west")) {
            p.bin = dir;
            return p;
        }
    p.missing = "west is not installed on " + machine_name(m.host) + " (not on the PATH, nor in " + tilde(m, top) + "/.venv)";
    return p;
}

Kept<WestPlace>& west_kept() {
    static Kept<WestPlace> k;
    return k;
}

// A build folder of an application's.
struct ZephyrBuild {
    std::string dir;    // from the project's folder: "build", "app/build/nrf52840dk_nrf52840"
    std::string image;  // its application's own (sysbuild's: "build/app")
    ZephyrCache cache;
    ZephyrRunners runners;
    // The program it makes, by what runners.yaml calls it (a kernel's name
    // may be configured: CONFIG_KERNEL_BIN_NAME).
    std::string made(const char* what, const char* usual) const {
        const auto it = runners.config.find(what);
        return image + "/zephyr/" + (it == runners.config.end() || it->second.empty() ? usual : it->second);
    }
    std::string elf() const { return made("elf_file", "zephyr.elf"); }
};

struct Finder {
    const std::string& root;
    std::string there;  // (the root's path on its machine)

    static bool skipped(std::string_view name) {
        constexpr std::string_view kNot[] = {"zephyr", "modules", "bootloader", "tools", "twister-out", "node_modules"};
        return name.starts_with(".") || name.starts_with("build") || name.starts_with("twister-out") || std::ranges::find(kNot, name) != std::end(kNot);
    }
    bool is_app(const std::string& dir) const {
        std::string text;
        return fs_read(root + (dir.empty() ? "" : "/" + dir) + "/CMakeLists.txt", &text, 1u << 20) && zephyr_app(text);
    }
    // The board its CMakeLists.txt names ("": none).
    std::string board_set(const std::string& dir) const {
        std::string text;
        return fs_read(root + (dir.empty() ? "" : "/" + dir) + "/CMakeLists.txt", &text, 1u << 20) ? zephyr_board_set(text) : std::string();
    }
    // The applications under a workspace's folder, two folders down at most.
    void apps_under(const std::string& dir, int depth, std::vector<std::string>& out) const {
        constexpr size_t kMost = 32;
        for (const FsEntry& e : fs_list(root + (dir.empty() ? "" : "/" + dir))) {
            if (!e.dir || skipped(e.name) || out.size() >= kMost) continue;
            const std::string at = dir.empty() ? e.name : dir + "/" + e.name;
            if (is_app(at)) out.push_back(at);
            else if (depth > 1) apps_under(at, depth - 1, out);
        }
    }
    // A path of the machine's, from the root ("" for one outside it).
    std::string from_root(const std::string& path) const { return path.starts_with(there + "/") ? path.substr(there.size() + 1) : std::string(); }

    bool read(const std::string& dir, ZephyrBuild* b) const {
        std::string text;
        if (!fs_read(root + "/" + dir + "/CMakeCache.txt", &text, 8u << 20)) return false;
        b->cache = zephyr_cache(text);
        if (b->cache.base.empty() || b->cache.board.empty()) return false;
        b->dir = b->image = dir;
        if (b->cache.sysbuild)
            if (fs_read(root + "/" + dir + "/domains.yaml", &text, 1u << 20))
                if (const std::string at = from_root(zephyr_domains(text).dir()); !at.empty()) b->image = at;
        if (fs_read(root + "/" + b->image + "/zephyr/runners.yaml", &text, 1u << 20)) b->runners = zephyr_runners(text);
        // (Under sysbuild QEMU is the image's own, not the whole's.)
        if (b->cache.sysbuild && fs_read(root + "/" + b->image + "/CMakeCache.txt", &text, 8u << 20)) b->cache.qemu = zephyr_cache(text).qemu;
        return true;
    }
    // The build folders of the applications, in the applications' folders and the root.
    std::vector<ZephyrBuild> builds(const std::vector<std::string>& apps) const {
        std::vector<ZephyrBuild> out;
        std::vector<std::string> places = {""};
        for (const std::string& a : apps)
            if (!a.empty()) places.push_back(a);
        for (const std::string& place : places)
            for (const FsEntry& e : fs_list(root + (place.empty() ? "" : "/" + place))) {
                if (!e.dir || !e.name.starts_with("build")) continue;
                const std::string dir = place.empty() ? e.name : place + "/" + e.name;
                if (ZephyrBuild b; read(dir, &b)) {
                    out.push_back(std::move(b));
                    continue;
                }
                for (const FsEntry& s : fs_list(root + "/" + dir))
                    if (ZephyrBuild b; s.dir && read(dir + "/" + s.name, &b)) out.push_back(std::move(b));
            }
        std::ranges::sort(out, {}, &ZephyrBuild::dir);
        return out;
    }
};

// The board of a build that is flashed and debugged with west.
Board board_of(const ZephyrBuild& b, const WestPlace& west) {
    Board board;
    board.set = true;
    constexpr int kBaud = 115200;  // (every board of Zephyr's own but a few)
    board.baud = kBaud;
    board.elf = b.elf();
    board.chip = zephyr_chip(b.runners, b.cache.board);
    board.debug_main = "main";  // (an ESP32's too: Zephyr's, not ESP-IDF's app_main)
    board.west.build = b.dir;
    board.west.base = west.base;
    board.west.runners = b.runners.all;
    board.west.usual_flash = b.runners.flash;
    board.west.usual_debug = b.runners.debug;
    if (!west.bin.empty()) board.tool_dirs.push_back(west.bin);
    if (const auto g = b.runners.config.find("gdb"); g != b.runners.config.end() && !g->second.empty())
        board.sdk_gdbs = {g->second + "-py:py", g->second + ":py"};  // (the SDK's gdb is built twice: with Python and without)
    if (b.cache.qemu) {
        board.debug = "west";
        board.west.debug = "qemu";
        return board;
    }
    board.flash = "west";
    // (No runner of its own serves gdb: the preset its probe says.)
    if (!zephyr_runner_for(board, true).empty()) board.debug = "west";
    return board;
}

}  // namespace

bool find_zephyr(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>& out) {
    auto has = [&](std::string_view name, bool dir) { return std::ranges::any_of(files, [&](const FsEntry& e) { return e.dir == dir && e.name == name; }); };
    std::string host, there;
    if (!split_remote(root, &host, &there)) there = root;
    const Finder f{root, there};
    std::vector<std::string> apps;  // (from the root; "" itself)
    if (has("CMakeLists.txt", false) && f.is_app({})) apps.emplace_back();
    else if (has(".west", true) || has("west.yml", false) || (has("zephyr", true) && fs_kind(root + "/zephyr/module.yml") == 1)) f.apps_under({}, 2, apps);
    if (apps.empty()) return false;
    std::ranges::sort(apps);

    const Machine m = machine_of(root);
    const WestPlace west = west_kept().get(root, [&] { return west_look(m, root, there); });
    Adder a{out, "Zephyr", {}, west.missing};
    if (!west.bin.empty()) a.setup = "export PATH=" + sh_word(west.bin) + ":\"$PATH\"";
    if (!west.base.empty()) a.setup += std::string(a.setup.empty() ? "" : " && ") + "export ZEPHYR_BASE=" + sh_word(west.base);

    std::vector<ZephyrBuild> builds = f.builds(apps);
    auto app_of = [&](const ZephyrBuild& b) {  // (which of the applications a build is of; "?" for none of them)
        for (const std::string& app : apps)
            if (b.cache.app == (app.empty() ? there : there + "/" + app)) return app;
        return std::string("?");
    };
    if (apps.size() > 1) std::erase_if(builds, [&](const ZephyrBuild& b) { return app_of(b) == "?"; });

    bool first = true;
    for (const ZephyrBuild& b : builds) {
        // What tells it from the others: its application, its board, its folder.
        std::string which;
        auto say = [&](const std::string& s) { which += (which.empty() ? "" : ", ") + s; };
        const std::string app = app_of(b);
        if (apps.size() > 1) say(app);
        if (builds.size() > 1) {
            say(b.cache.board);
            if (std::ranges::count_if(builds, [&](const ZephyrBuild& o) { return o.cache.board == b.cache.board && app_of(o) == app; }) > 1) say(b.dir);
        }
        const std::string tail = which.empty() ? std::string() : " (" + which + ")";
        const std::string dir = "-d " + sh_word(b.dir);
        const std::string firmware = app.empty() || app == "?" ? there.substr(there.rfind('/') + 1) : app.substr(app.rfind('/') + 1);
        const std::string build = "Build" + tail, elf = root + "/" + b.elf();
        const bool native = b.runners.config.contains("exe_file");
        a.add(build, "west build " + dir, first && !native && !b.cache.qemu);
        if (native) {
            // (native_sim: a program of this machine's, run and debugged as any other.)
            BuildTask& run = a.add("Run" + tail, sh_word(there + "/" + b.made("exe_file", "zephyr.exe")), first);
            run.setup.clear();
            run.missing.clear();
            run.config = true;
            run.program = root + "/" + b.made("exe_file", "zephyr.exe");
            run.before = "Zephyr: " + build;
        } else {
            const Board board = board_of(b, west);
            if (b.cache.qemu) {
                BuildTask& run = a.add("Run in QEMU" + tail, "west build " + dir + " -t run", first);
                run.config = true;
                run.program = elf;
                run.launcher = run.cmd;
                run.firmware = firmware;
                run.board = board;
                run.lasting = true;
                run.keys = true;  // (its console: Ctrl+A X ends it)
            } else {
                const std::string runner = zephyr_runner_for(board, false);
                BuildTask& flash = a.own("Flash" + tail, "west flash " + dir + (runner.empty() ? std::string() : " (" + runner + ")"), "flash", board, elf, firmware, "Zephyr: " + build);
                flash.missing = west.missing;
                a.own("Monitor" + tail, serial_words(board), "monitor", board, elf, firmware, {});
            }
        }
        if (!b.runners.simulate.empty()) a.add("Simulate" + tail, "west simulate " + dir).lasting = true;
        BuildTask& menu = a.add("Menuconfig" + tail, "west build " + dir + " -t menuconfig");
        menu.keys = true;
        menu.lasting = true;
        a.add("Clean" + tail, "west build " + dir + " -t clean");
        a.add("Build from scratch" + tail, "west build " + dir + " -p always");
        first = false;
    }
    // (west's own configuration names a board: its first build needs no asking.)
    if (const auto board = west.config.find("build.board"); builds.empty() && board != west.config.end() && !board->second.empty() && apps.size() == 1)
        a.add("Build", "west build" + (apps[0].empty() ? std::string() : " " + sh_word(apps[0])), true), first = false;
    // (So does an application whose CMakeLists.txt sets BOARD.)
    if (builds.empty() && first && apps.size() == 1)
        if (const std::string own = f.board_set(apps[0]); !own.empty())
            a.add("Build", "west build -b " + sh_word(own) + (apps[0].empty() ? std::string() : " " + sh_word(apps[0])), true), first = false;
    for (const std::string& app : apps) {
        const std::string in = app.empty() ? std::string() : app + "/";
        // (A folder for each board under build, unless build is one itself.)
        const bool taken = std::ranges::any_of(builds, [&](const ZephyrBuild& b) { return b.dir == in + "build"; });
        BuildTask& more = a.add(std::string("Build for ") + (first ? "a" : "another") + " board" + (apps.size() > 1 ? " (" + app + ")" : std::string()),
                                "west build -b ${choice} -d " + sh_word(in) + (taken ? "build-" : "build/") + "${choice_dir}" + (app.empty() ? std::string() : " " + sh_word(app)), first && app == apps[0]);
        more.choices_from = "west boards -a";
    }
    return true;
}

}  // namespace blit

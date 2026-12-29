#include "build.hpp"

#include <algorithm>
#include <optional>
#include <cctype>
#include <chrono>
#include <functional>
#include <set>
#include <string_view>
#include <thread>

#include "bazel.hpp"
#include "cargo.hpp"
#include "strutil.hpp"
#include "shell.hpp"
#include "fsio.hpp"
#include "hdlbuild.hpp"
#include "json.hpp"
#include "loosefile.hpp"
#include "commonregex.hpp"
#include "match.hpp"
#include "matlab.hpp"
#include "projenv.hpp"
#include "remote.hpp"
#include "simrun.hpp"
#include "spack.hpp"

namespace blit {

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

template <class Fn>
void each_line(std::string_view text, Fn fn) {
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        fn(text.substr(0, nl));
        if (nl == std::string_view::npos) break;
        text.remove_prefix(nl + 1);
    }
}

// What a system's finder is given: the folder and its entries.
struct Look {
    const std::string& root;
    const std::vector<FsEntry>& files;
    std::vector<BuildTask>& out;
    std::string system;

    const FsEntry* find(std::string_view name) const {
        for (const FsEntry& e : files)
            if (e.name == name) return &e;
        return nullptr;
    }
    bool file(std::string_view name) const {
        const FsEntry* e = find(name);
        return e && !e->dir;
    }
    bool dir(std::string_view name) const {
        const FsEntry* e = find(name);
        return e && e->dir;
    }
    std::string read(std::string_view name) const {
        std::string text;
        fs_read(root + "/" + std::string(name), &text);
        return text;
    }
    void add(std::string name, std::string cmd, bool def = false, std::string cwd = {}) {
        for (const BuildTask& t : out)
            if (t.system == system && t.name == name) return;
        BuildTask t;
        t.system = system;
        t.name = std::move(name);
        t.cmd = std::move(cmd);
        t.cwd = std::move(cwd);
        t.def = def;
        out.push_back(std::move(t));
    }
};

// Where the word that starts at `at` in a command of sh_word's ends: a
// quoted one whole, its spaces too.
size_t word_end(std::string_view cmd, size_t at) {
    for (bool quoted = false; at < cmd.size() && (quoted || cmd[at] != ' '); ++at)
        if (cmd[at] == '\'') quoted = !quoted;
    return at;
}

// ---------------------------------------------------------------- CMake

// A preset kind's lists, both files' (either file's presets may name, and
// inherit from, the other's).
using PresetLists = std::vector<json::Value>;

// A macro of CMake's still in it (${sourceParentDir}, $env{HOME},
// $penv{PATH}, $vendor{x}): what it stands for is not known here.
bool unexpanded(std::string_view dir) {
    for (size_t at = dir.find('$'); at != std::string_view::npos; at = dir.find('$', at + 1)) {
        size_t i = at + 1;
        while (i < dir.size() && std::isalpha(static_cast<unsigned char>(dir[i]))) ++i;
        if (i < dir.size() && dir[i] == '{') return true;
    }
    return false;
}

// A configure preset's binaryDir, through what it inherits, with the macros
// that can be known here filled in (${presetName} is the one asked about,
// not the one it inherits the binaryDir from); "" when one cannot be.
std::string preset_dir(const PresetLists& lists, std::string_view name, std::string_view asked = {}, int depth = 0) {
    if (depth > 8) return {};
    if (asked.empty()) asked = name;
    for (const json::Value& presets : lists)
        for (json::Value p : presets) {
            if (p["name"].str() != name) continue;
            std::string dir(p["binaryDir"].str());
            if (!dir.empty()) {
                auto put = [&](std::string_view macro, std::string_view with) {
                    for (size_t at; (at = dir.find(macro)) != std::string::npos;) dir.replace(at, macro.size(), with);
                };
                put("${sourceDir}/", "");
                put("${sourceDir}", ".");
                put("${presetName}", asked);
                return unexpanded(dir) ? std::string() : dir;
            }
            const json::Value up = p["inherits"];
            if (up.is_string()) return preset_dir(lists, up.str(), asked, depth + 1);
            for (json::Value u : up)
                if (std::string d = preset_dir(lists, u.str(), asked, depth + 1); !d.empty()) return d;
            return {};
        }
    return {};
}

// The configure preset a build preset builds, through what it inherits.
std::string build_configure(const PresetLists& lists, std::string_view name, int depth = 0) {
    if (depth > 8) return {};
    for (const json::Value& presets : lists)
        for (json::Value p : presets) {
            if (p["name"].str() != name) continue;
            if (!p["configurePreset"].str().empty()) return std::string(p["configurePreset"].str());
            const json::Value up = p["inherits"];
            if (up.is_string()) return build_configure(lists, up.str(), depth + 1);
            for (json::Value u : up)
                if (std::string conf = build_configure(lists, u.str(), depth + 1); !conf.empty()) return conf;
            return {};
        }
    return {};
}

// (A project's presets files read, for the two below.)
struct PresetFiles {
    json::Doc docs[2];
    PresetLists configures, builds, tests;
    explicit PresetFiles(const std::string& root) {
        const char* const names[2] = {"CMakePresets.json", "CMakeUserPresets.json"};
        for (int i = 0; i < 2; ++i) {
            std::string text;
            if (fs_read(root + "/" + names[i], &text) && docs[i].parse(text)) {
                configures.push_back(docs[i].root()["configurePresets"]);
                builds.push_back(docs[i].root()["buildPresets"]);
                tests.push_back(docs[i].root()["testPresets"]);
            }
        }
    }
};

void cmake(Look& c) {
    if (!c.file("CMakeLists.txt")) return;
    if (std::ranges::any_of(c.out, [](const BuildTask& t) { return t.system == "ESP-IDF" || t.system == "Zephyr"; })) return;  // (idf.py's or west's to configure and build)
    bool presets = false, built = false;
    std::vector<std::pair<std::string, std::string>> preset_dirs;  // (each configure preset's: its name, its folder)
    std::set<std::string> with_build;                              // (those a build preset builds)
    // (A binaryDir may be outside the folder: an absolute one is on the
    // folder's machine, so another machine's starts with its ssh://host.)
    auto configured = [&](const std::string& dir) {
        std::string at = c.root + "/" + dir;
        if (dir.starts_with('/')) {
            at = dir;
            if (const size_t scheme = c.root.find("://"); scheme != std::string::npos) at = c.root.substr(0, c.root.find('/', scheme + 3)) + dir;
        }
        if (fs_kind(at + "/CMakeCache.txt") != 1) return false;
        // (A configure that failed leaves its cache and no build files: it
        // is configured again, not built with a make that finds no Makefile.)
        if (fs_kind(at + "/build.ninja") == 1 || fs_kind(at + "/Makefile") == 1) return true;
        std::string cache;
        fs_read(at + "/CMakeCache.txt", &cache, 1u << 20);
        return cache.find("CMAKE_GENERATOR:INTERNAL=Ninja") == std::string::npos && cache.find("CMAKE_GENERATOR:INTERNAL=Unix Makefiles") == std::string::npos;
    };
    const char* const names[2] = {"CMakePresets.json", "CMakeUserPresets.json"};
    json::Doc docs[2];
    bool read[2] = {};
    PresetLists configures, builds;
    for (int i = 0; i < 2; ++i) {
        read[i] = c.file(names[i]) && docs[i].parse(c.read(names[i]));
        if (!read[i]) continue;
        configures.push_back(docs[i].root()["configurePresets"]);
        builds.push_back(docs[i].root()["buildPresets"]);
    }
    for (int i = 0; i < 2; ++i) {
        if (!read[i]) continue;
        const json::Value root = docs[i].root();
        auto shown = [&](const char* key, auto fn) {
            for (json::Value p : root[key])
                if (!p["hidden"].boolean() && !p["name"].str().empty()) fn(std::string(p["name"].str()));
        };
        shown("configurePresets", [&](const std::string& n) {
            presets = true;
            c.add("Configure (" + n + ")", "cmake --preset " + sh_word(n));
            if (std::string dir = preset_dir(configures, n); !dir.empty()) preset_dirs.emplace_back(n, dir);
        });
        shown("buildPresets", [&](const std::string& n) {
            std::string cmd = "cmake --build --preset " + sh_word(n);
            // Its folder not configured yet (a fresh clone): configured
            // first. (Not when where it is cannot be known here: a
            // $env{} one, say, would be configured again at every build.)
            if (const std::string conf = build_configure(builds, n); !conf.empty()) {
                with_build.insert(conf);
                const std::string dir = preset_dir(configures, conf);
                if (!dir.empty() && !configured(dir)) cmd = "cmake --preset " + sh_word(conf) + " && " + cmd;
            }
            c.add("Build (" + n + ")", cmd, !built);
            built = true;
        });
        shown("testPresets", [&](const std::string& n) { c.add("Test (" + n + ")", "ctest --preset " + sh_word(n)); });
    }
    // Folders configured already: build*, cmake-build-*, out, and those one level in (build/debug).
    std::vector<std::string> dirs;
    for (const FsEntry& e : c.files) {
        if (!e.dir || !(e.name.starts_with("build") || e.name.starts_with("cmake-build") || e.name == "out")) continue;
        if (configured(e.name)) {
            dirs.push_back(e.name);
            continue;
        }
        for (const FsEntry& in : fs_list(c.root + "/" + e.name))
            if (in.dir && configured(e.name + "/" + in.name)) dirs.push_back(e.name + "/" + in.name);
    }
    // A preset's folder is built with its preset when that has a build
    // preset; one only configured has the folder's own tasks.
    for (const std::string& dir : dirs) {
        if (std::ranges::any_of(preset_dirs, [&](const auto& p) { return p.second == dir && with_build.contains(p.first); })) continue;
        const std::string tag = dir == "build" ? "" : " (" + dir + ")", q = sh_word(dir);
        c.add("Build" + tag, "cmake --build " + q + " --parallel", !built);
        built = true;
        c.add("Test" + tag, "ctest --test-dir " + q + " --output-on-failure");
        c.add("Clean" + tag, "cmake --build " + q + " --target clean");
        c.add("Configure" + tag, "cmake -S . -B " + q);
    }
    if (!presets && dirs.empty()) {  // never configured
        c.add("Build", "cmake -S . -B build && cmake --build build --parallel", true);
        c.add("Test", "ctest --test-dir build --output-on-failure");  // (in the order a configured folder's are: none moves once it is)
        c.add("Configure", "cmake -S . -B build");
    }
    // vcpkg's manifest: each configure given its toolchain, where VCPKG_ROOT
    // says where vcpkg is (the shell works that out as it runs).
    if (c.file("vcpkg.json"))
        for (BuildTask& t : c.out)
            if (t.system == "CMake" && t.cmd.find("cmake -S . -B ") != std::string::npos && t.cmd.find("CMAKE_TOOLCHAIN_FILE") == std::string::npos) {
                t.cmd.insert(word_end(t.cmd, t.cmd.find("cmake -S . -B ") + 14), " ${VCPKG_ROOT:+\"-DCMAKE_TOOLCHAIN_FILE=$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake\"}");
            }
    // Conan's dependencies: installed (for the build type chosen, as the
    // Build button's menu has it), its toolchain and presets beside the
    // build (CMakeUserPresets.json names them, and the presets offer them).
    if (c.file("conanfile.txt") || c.file("conanfile.py")) c.add("Conan install", "conan install . --output-folder=build --build=missing");
}

// ---------------------------------------------------------------- make and friends

const char* const kMakeDatabase =
    "if command -v compiledb >/dev/null 2>&1; then compiledb -n make; "
    "elif command -v bear >/dev/null 2>&1; then bear -- make -B; "
    "else echo 'blit: neither compiledb nor bear is installed: either writes compile_commands.json from make' >&2; exit 127; fi";

void make(Look& c) {
    const char* file = c.file("GNUmakefile") ? "GNUmakefile" : c.file("Makefile") ? "Makefile" : c.file("makefile") ? "makefile" : nullptr;
    if (!file) return;
    c.add("make", "make", true);
    std::vector<std::string> targets;
    each_line(c.read(file), [&](std::string_view line) {
        if (line.empty() || line[0] == '\t' || line[0] == ' ' || line[0] == '#' || line[0] == '.') return;
        const size_t colon = line.find(':');
        if (colon == std::string_view::npos || colon == 0) return;
        if (colon + 1 < line.size() && line[colon + 1] == '=') return;  // X := y
        const std::string_view head = line.substr(0, colon);
        if (head.find_first_of("=$%(") != std::string_view::npos) return;
        size_t at = 0;
        while (at < head.size()) {
            while (at < head.size() && head[at] == ' ') ++at;
            size_t end = at;
            while (end < head.size() && head[end] != ' ' && head[end] != '\t') ++end;
            const std::string_view w = head.substr(at, end - at);
            bool word = !w.empty();
            for (const char ch : w) word &= (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
            if (word && std::find(targets.begin(), targets.end(), w) == targets.end() && targets.size() < 40) targets.emplace_back(w);
            at = end;
        }
    });
    // Each target's recipe (its tab-led lines): one that runs a simulator
    // is a simulation (its dumps open as they are written), as a task's is.
    // (And each one's prerequisites, for the plain make's: the first
    // target's, or .DEFAULT_GOAL's.)
    std::map<std::string, std::string, std::less<>> recipes, needs;
    std::string goal;
    {
        std::vector<std::string> heads;
        each_line(c.read(file), [&](std::string_view line) {
            if (line.starts_with('\t')) {
                // (Its prefixes are make's: `@` says nothing, `-` lets it fail, `+` runs it in a dry run too.)
                const std::string_view command = line.substr(std::min(line.find_first_not_of("\t @-+"), line.size()));
                for (const std::string& h : heads) recipes[h] += std::string(command) + "\n";
                return;
            }
            if (line.empty() || line[0] == '#') return;
            heads.clear();
            if (line.starts_with(".DEFAULT_GOAL")) {
                if (const size_t eq = line.find('='); eq != std::string_view::npos) goal = std::string(trim(line.substr(eq + 1)));
                return;
            }
            const size_t colon = line.find(':');
            if (colon == std::string_view::npos || (colon + 1 < line.size() && line[colon + 1] == '=')) return;
            std::string words(line.substr(0, colon));  // (whole names: "build" is not in "build_sim")
            std::ranges::replace(words, '\t', ' ');
            const std::vector<std::string_view> named = str_split(words, ' ');
            for (const std::string& t : targets)
                if (std::ranges::find(named, t) != named.end()) heads.push_back(t);
            for (const std::string& h : heads) needs[h] += " " + std::string(line.substr(colon + 1)) + " ";
        });
    }
    auto simulates = [&](const std::string& t) {
        const auto r = recipes.find(t);
        return r != recipes.end() && !sim_tool(r->second).empty();
    };
    for (const std::string& t : targets) {
        c.add("make " + t, "make " + t);
        if (simulates(t) && !c.out.empty() && c.out.back().name == "make " + t) c.out.back().kind = "simulation";
    }
    // The plain make: a simulation when its goal runs a simulator, or a
    // target it needs does (all: sim). Running it to build before a Record
    // or a Debug would run the whole traced simulation (builds.cpp).
    if (goal.empty() && !targets.empty()) goal = targets[0];
    if (!goal.empty()) {
        bool sim = simulates(goal);
        if (const auto n = needs.find(goal); !sim && n != needs.end())
            for (const std::string& t : targets) sim = sim || (n->second.find(" " + t + " ") != std::string::npos && simulates(t));
        if (sim)
            for (BuildTask& t : c.out)
                if (t.name == "make" && t.cmd == "make") t.kind = "simulation";
    }
    // A compilation database for clangd, which a Makefile does not write:
    // compiledb from make's dry run (nothing is built), else Bear watching a
    // build of everything (-B); neither installed, said so. (Not for a
    // HDL project's Makefile that compiles no C or C++.)
    const std::string text = c.read(file);
    bool c_family = false;
    for (const char* w : {"$(CC)", "$(CXX)", "${CC}", "${CXX}", "gcc", "g++", "clang", "CFLAGS", "CXXFLAGS", ".c ", ".cpp", ".cc", ".c\n", "%.o", ".o "})
        c_family = c_family || text.find(w) != std::string::npos;
    bool hdl = false;  // (an FPGA or HDL project's Makefile: its simulators, synthesis and programmers)
    for (const auto& [t, r] : recipes) hdl = hdl || !sim_tool(r).empty();
    for (const char* w : {"yosys", "vivado", "nextpnr", "openFPGALoader", "iverilog", "verilator", "ghdl", "quartus", "icepack", "ecppack", ".sv ", ".v ", ".vhd"})
        hdl = hdl || text.find(w) != std::string::npos;
    if (c_family || !hdl) c.add("compile_commands.json", kMakeDatabase);
}

void autotools(Look& c) {
    if (c.file("Makefile") || c.file("makefile") || c.file("GNUmakefile")) return;
    if (c.file("configure")) {
        c.add("Configure", "./configure", true);
        c.add("Configure and make", "./configure && make");
    } else if (c.file("configure.ac")) {
        c.add("Configure", "autoreconf -fi && ./configure", true);
        c.add("Generate configure", "autoreconf -fi");
    }
}

void ninja(Look& c) {
    if (!c.file("build.ninja") || c.file("CMakeLists.txt") || c.file("meson.build")) return;
    c.add("Build", "ninja", true);
    c.add("Clean", "ninja -t clean");
}

void meson(Look& c) {
    if (!c.file("meson.build")) return;
    std::string dir;
    if (c.dir("builddir")) dir = "builddir";
    else if (c.dir("build") && fs_kind(c.root + "/build/meson-private") == 2) dir = "build";
    if (dir.empty()) {
        c.add("Build", "meson setup build && meson compile -C build", true);
        c.add("Set up", "meson setup build");
        return;
    }
    c.add("Build", "meson compile -C " + dir, true);
    c.add("Test", "meson test -C " + dir);
    c.add("Reconfigure", "meson setup --reconfigure " + dir);
    c.add("Clean", "meson compile -C " + dir + " --clean");
}



// ---------------------------------------------------------------- Python








// A script that says what it needs in itself (PEP 723: a "# /// script"
// block of TOML comments, its dependencies and Python), run by uv with
// them: `uv run --script`, a task each, of the folder's own scripts (the
// first 64 looked at, their first 8 KB).
void python_scripts(Look& c) {
    int looked = 0;
    for (const FsEntry& e : c.files) {
        if (e.dir || !e.name.ends_with(".py") || ++looked > 64) continue;
        std::string head;
        fs_read(c.root + "/" + e.name, &head, 8192);
        if (script_names_needs(head)) c.add("Run " + e.name + " (uv)", "uv run --script " + sh_word(e.name));
    }
}

void python(Look& c) {
    python_scripts(c);
    const bool project = c.file("pyproject.toml") || c.file("setup.py") || c.file("setup.cfg");
    if (!project && !c.file("requirements.txt") && !c.file("main.py")) return;
    const std::string pyproject = c.file("pyproject.toml") ? c.read("pyproject.toml") : std::string();
    // The package, for python -m: [project]'s name.
    std::string package;
    bool in_project = false;
    each_line(pyproject, [&](std::string_view line) {
        line = trim(line);
        if (line.starts_with('[')) in_project = line == "[project]";
        else if (in_project && package.empty() && line.starts_with("name")) {
            const size_t q = line.find_first_of("\"'");
            const size_t e = q == std::string_view::npos ? q : line.find(line[q], q + 1);
            if (e != std::string_view::npos) package = std::string(line.substr(q + 1, e - q - 1));
        }
    });
    // Its commands ([project.scripts]: name = "module:function"), each run
    // as it is installed in the environment.
    std::vector<std::string> scripts;
    bool in_scripts = false;
    each_line(pyproject, [&](std::string_view line) {
        line = trim(line);
        if (line.starts_with('[')) in_scripts = line == "[project.scripts]";
        else if (in_scripts && !line.empty() && line[0] != '#' && scripts.size() < 8) {
            const size_t eq = line.find('=');
            std::string name(trim(line.substr(0, eq == std::string_view::npos ? 0 : eq)));
            if (name.size() >= 2 && (name[0] == '"' || name[0] == '\'') && name.back() == name[0]) name = name.substr(1, name.size() - 2);
            bool plain = !name.empty();
            for (const char ch : name) plain = plain && (std::isalnum(static_cast<unsigned char>(ch)) || ch == '_' || ch == '-' || ch == '.');
            if (plain) scripts.push_back(name);
        }
    });
    std::replace(package.begin(), package.end(), '-', '_');
    // (A name that is not a plain module path is not put in a command.)
    for (const char ch : package)
        if (!std::isalnum(static_cast<unsigned char>(ch)) && ch != '_' && ch != '.') package.clear();
    std::string runs, env;
    if (c.file("main.py")) runs = "main.py";
    else if (!package.empty() && fs_kind(c.root + "/src/" + package + "/__main__.py") == 1) {
        runs = "-m " + sh_word(package);
        // Under src/ with no build system to install it: found by the path.
        if (pyproject.find("[build-system]") == std::string::npos && !c.file("setup.py") && !c.file("setup.cfg")) env = "PYTHONPATH=src ";
    } else if (!package.empty() && fs_kind(c.root + "/" + package + "/__main__.py") == 1)
        runs = "-m " + sh_word(package);
    const bool tests = c.dir("tests") || c.dir("test") || c.file("conftest.py") || c.file("pytest.ini") || pyproject.find("pytest") != std::string::npos;
    // (uv's, by its lock or its settings; or by dependency groups (PEP 735),
    // which uv installs and an older pip does not, where no other tool's
    // settings are.)
    const bool groups = pyproject.find("[dependency-groups]") != std::string::npos && pyproject.find("[tool.poetry") == std::string::npos &&
                        pyproject.find("[tool.pdm") == std::string::npos && pyproject.find("[tool.hatch.envs") == std::string::npos && !c.file("pixi.toml");
    const bool first_script = runs.empty() && !scripts.empty();  // (the Run button's, where nothing else runs it)
    if (c.file("uv.lock") || pyproject.find("uv_build") != std::string::npos || pyproject.find("[tool.uv") != std::string::npos || groups) {
        if (!runs.empty()) c.add("Run", env + "uv run python " + runs, true);
        for (size_t k = 0; k < scripts.size(); ++k) c.add("Run " + scripts[k], "uv run " + sh_word(scripts[k]), first_script && k == 0);
        c.add("Run the file", "uv run python ${file}");
        if (tests) c.add("Test", "uv run pytest", runs.empty() && !first_script);
        c.add("Sync", "uv sync", runs.empty() && !tests && !first_script);
        return;
    }
    const std::string venv = c.dir(".venv") ? ".venv" : c.dir("venv") ? "venv" : "";
    const std::string py = !venv.empty() ? venv + "/bin/python" : "python3";
    if (!runs.empty()) c.add("Run", env + py + " " + runs, true);
    if (!venv.empty())  // (installed in it: pip install -e .)
        for (size_t k = 0; k < scripts.size(); ++k) c.add("Run " + scripts[k], venv + "/bin/" + sh_word(scripts[k]), first_script && k == 0);
    c.add("Run the file", py + " ${file}");
    if (tests) c.add("Test", py + " -m pytest", runs.empty() && !(first_script && !venv.empty()));
    if (project) c.add("Install (editable)", py + " -m pip install -e .", runs.empty() && !tests);
    if (c.file("requirements.txt")) c.add("Install requirements", py + " -m pip install -r requirements.txt", runs.empty() && !tests && !project);
    // An environment of its own, with what the project needs, where it has
    // none and no other tool makes one. (A command any shell takes, fish
    // too. One without pip, a Debian's Python without python3-venv, is taken
    // away again: the next try starts afresh.)
    const bool others = pyproject.find("[tool.poetry") != std::string::npos || pyproject.find("[tool.pdm") != std::string::npos || pyproject.find("[tool.hatch.envs") != std::string::npos ||
                        c.file("Pipfile") || c.file("pixi.toml") || c.file("environment.yml") || c.file("environment.yaml");
    if (venv.empty() && !others) {
        const bool builds = c.file("setup.py") || pyproject.find("[build-system]") != std::string::npos || pyproject.find("[project]") != std::string::npos;
        std::string cmd = py + " -m venv .venv || sh -c 'test -x .venv/bin/pip || rm -rf .venv; exit 1'";
        if (c.file("requirements.txt")) cmd += " && .venv/bin/python -m pip install -r requirements.txt";
        else if (builds) cmd += " && .venv/bin/python -m pip install -e .";
        c.add("Create .venv", cmd);
    }
    // (Till the project's Python is known: conda's, Poetry's, pixi's or the one chosen is put in as it is run.)
    for (BuildTask& t : c.out)
        if (t.system == c.system && t.cmd.starts_with(t.cmd.starts_with(env) ? env + py + " " : py + " ")) t.python = py;
}


// ---------------------------------------------------------------- MATLAB

// A folder of MATLAB's: a buildfile.m (MATLAB's build tool), or a .m at
// the top that is MATLAB's (not Objective-C's: its first line says, the
// first few looked at). Each run ends with blit_figures (written by blit,
// on MATLABPATH: appplots.cpp), the figures it left open into the Plots tab.
void matlab(Look& c) {
    const bool buildfile = c.file("buildfile.m");
    bool any = buildfile;
    int looked = 0;
    for (const FsEntry& e : c.files) {
        if (any || looked >= 4) break;
        if (e.dir || !e.name.ends_with(".m")) continue;
        ++looked;
        std::string text;
        fs_read(c.root + "/" + e.name, &text, 512);
        any = m_file_is_matlab(std::string_view(text).substr(0, text.find('\n')));
    }
    // (MEX functions' sources at the top, or in a mex/ or src/ folder: each
    // built with mex -g beside its source, by a MATLAB of its own.)
    std::vector<std::string> sources, mex;
    auto look_in = [&](const std::string& rel, const std::vector<FsEntry>& files) {
        int some = 0;
        for (const FsEntry& e : files) {
            if (e.dir || some >= 40) continue;
            const std::string_view n = e.name;
            if (!n.ends_with(".c") && !n.ends_with(".cpp") && !n.ends_with(".cc") && !n.ends_with(".cxx")) continue;
            ++some;
            sources.push_back(rel + e.name);
        }
    };
    look_in("", c.files);
    for (const char* sub : {"mex", "src"})
        if (c.dir(sub)) {
            look_in(std::string(sub) + "/", fs_list(c.root + "/" + sub));
        }
    // (On another machine, those that may be one are asked for at once: each
    // read costs a wait for its answer, and any C++ folder has many.)
    if (is_remote(c.root) && !sources.empty()) {
        std::string ask = "grep -lsE '[mM]exFunction' --", said;
        for (const std::string& f : sources) ask += " " + sh_word("./" + f);
        if (fs_run(c.root, ask + "; echo .", &said) && said.ends_with(".\n"))
            std::erase_if(sources, [&](const std::string& f) { return ("\n" + said).find("\n./" + f + "\n") == std::string::npos; });
    }
    for (const std::string& f : sources) {
        std::string text;
        fs_read(c.root + "/" + f, &text, 64 * 1024);
        if (mex_source(text)) mex.push_back(f);
    }
    if (!any && mex.empty()) return;
    if (!mex.empty()) {
        std::string all;
        for (const std::string& m : mex) all += (all.empty() ? "" : "; ") + mex_statement(m, {});
        c.add("Build the MEX files", "matlab -batch " + sh_word(all), !buildfile && !any);
        c.add("Build the MEX file", "cd ${fileDirname} && matlab -batch " + sh_word(mex_statement("${fileBasename}", ".")));
    }
    if (!any) return;
    if (buildfile) c.add("Build", "matlab -batch buildtool", true);
    c.add("Run the file", "cd ${fileDirname} && matlab -batch " + sh_word(matlab_statement("${fileBasenameNoExtension}", true)), !buildfile);
    if (c.dir("tests") || c.dir("test") || buildfile)
        c.add("Test", "matlab -batch " + sh_word(matlab_statement("r = runtests('IncludeSubfolders', true); assert(~isempty(r), 'No tests ran: runtests found none (test*.m, *Test.m)'); assertSuccess(r)", false)));
}

// Firmware's (buildsdk.cpp). An ESP-IDF project's CMakeLists.txt is
// ESP-IDF's to build: not CMake's too.
void esp_idf(Look& c) { find_esp_idf(c.root, c.files, c.out); }
// Zephyr's too (buildzephyr.cpp): west's.
void zephyr(Look& c) { find_zephyr(c.root, c.files, c.out); }
void platformio(Look& c) { find_platformio(c.root, c.files, c.out); }
void arduino(Look& c) { find_arduino(c.root, c.files, c.out); }
void micropython(Look& c) { find_micropython(c.root, c.files, c.out); }

// Task runners' (taskfiles.cpp).
void just(Look& c) { find_just(c.root, c.files, c.out); }
void pixi(Look& c) { find_pixi(c.root, c.files, c.out); }

// Rust's (cargo.cpp).
void cargo(Look& c) { find_cargo(c.root, c.files, c.out); }

// Bazel's (bazel.cpp).
void bazel(Look& c) { find_bazel(c.root, c.files, c.out); }

// Spack's environment (spack.cpp).
void spack(Look& c) { find_spack(c.root, c.files, c.out); }
// Those of the languages that write Verilog (hdlbuild.cpp).
void veryl(Look& c) { find_veryl(c.root, c.files, c.out); }
void spinal(Look& c) { find_spinal(c.root, c.files, c.out); }
void amaranth(Look& c) { find_amaranth(c.root, c.files, c.out); }
void asic(Look& c) { find_asic(c.root, c.files, c.out); }
// Where a loose file's program is put: blit's own folder for this one (on
// another machine, there).
std::string loose_made_in(const std::string& root) {
    const std::string dir = project_state(root, "loose");
    std::string host, there;
    return split_remote(dir, &host, &there) ? there : dir;
}

// Source files at the top of a folder that is no project's (nothing above
// found any, but for scripts that name their own needs): the one in front
// run alone; with none of them in front, the one there is, or which.
void loose(Look& c) {
    if (c.file("compile_commands.json")) return;  // (some build's, whose flags its files need)
    const auto named = [](const std::string& file) { return "Run " + file + " (uv)"; };
    if (!only_loose(c.out)) return;
    LooseAround a;
    a.made_in = loose_made_in(c.root);
    if (c.file("compile_flags.txt")) a.flags = c.read("compile_flags.txt");
    a.python = c.dir(".venv") ? ".venv/bin/python" : c.dir("venv") ? "venv/bin/python" : "";
    std::string host, there;
    const std::string root = split_remote(c.root, &host, &there) ? there : c.root;
    std::vector<std::pair<std::string, std::string>> files;
    bool any = false;  // (one that is not among the scripts already)
    for (const FsEntry& e : c.files) {
        if (e.dir || !loose_file(e.name) || files.size() >= 64) continue;
        const auto script = std::ranges::find(c.out, named(e.name), &BuildTask::name);
        any = any || script == c.out.end();
        files.emplace_back(e.name, script == c.out.end() ? loose_run(root + "/" + e.name, a) : script->cmd);
    }
    if (!any) return;
    c.add("Run the file", "${file}", c.out.empty());
    c.out.back().choices = std::move(files);
    c.out.back().python = a.python.empty() ? "python3" : a.python;  // (a .py file's)
}

struct System {
    const char* name;
    void (*find)(Look&);
};
// (C, C++ and HIP's, firmware's, Rust's, Veryl's, SpinalHDL's, Amaranth's, Bazel's, Spack's, Python's and MATLAB's: others are init.lua's to add, with blit.build.add.)
const System kSystems[] = {{"ESP-IDF", esp_idf}, {"Zephyr", zephyr}, {"PlatformIO", platformio}, {"Arduino", arduino}, {"MicroPython", micropython}, {"CMake", cmake}, {"Meson", meson}, {"Make", make}, {"Autotools", autotools}, {"Ninja", ninja}, {"Cargo", cargo}, {"Veryl", veryl}, {"SpinalHDL", spinal}, {"Amaranth", amaranth}, {"Bazel", bazel}, {"Python", python}, {"MATLAB", matlab}, {"just", just}, {"pixi", pixi}, {"Spack", spack}, {"ASIC flows", asic}, {kLooseSystem, loose}};

// A string member of run.json's, as text ("" when it is not one).
std::string text_of(json::Value v) { return std::string(v.str()); }

std::string json_text(json::Value v) {
    std::string out;
    json::dump(out, v);
    return out;
}

// An argument's, or a variable's, text (json::word_of): one that has none
// (null, a list, an object) is left out, and said in *problem, as `what`.
std::optional<std::string> word_said(json::Value v, const std::string& what, std::string* problem) {
    std::optional<std::string> w = json::word_of(v);
    if (!w) *problem = what + " is no text, number, true or false: left out";
    return w;
}

// One text or a list of them.
std::vector<std::string> texts_of(json::Value v) {
    std::vector<std::string> out;
    if (v.is_string() && !v.str().empty()) out.emplace_back(v.str());
    if (v.is_array())
        for (const json::Value x : v)
            if (!x.str().empty()) out.emplace_back(x.str());
    return out;
}

// A service's "ready". False, and why: what is wrong with it.
bool ready_read(json::Value r, ServiceReady* out, std::string* why) {
    if (!r.is_object()) return *why = "is an object: \"port\", \"url\", \"command\", \"output\" or \"file\", and \"timeout\"", false;
    out->port = static_cast<int>(std::clamp<i64>(r["port"].integer(), 0, 65536));
    out->url = r["url"].str();
    out->command = r["command"].str();
    out->output = r["output"].str();
    out->file = r["file"].str();
    if (r["timeout"].is_number()) out->timeout_s = static_cast<u32>(std::clamp<i64>(r["timeout"].integer(), 1, 86'400));
    if (!out->any()) return *why = "says nothing to wait for: \"port\", \"url\", \"command\", \"output\" or \"file\"", false;
    if ((r["port"].exists() && !r["port"].is_number()) || out->port > 65535) return out->port = 0, *why = "'s port is a number up to 65535", false;
    if (!out->output.empty() && !Regex(out->output).ok()) return *why = "'s output is not a regular expression blit takes: " + out->output, out->output.clear(), false;
    return true;
}

// A board object read from run.json (read_run_configs's part): what is
// wrong with it, if anything (config: the configuration's name, to say so).
void board_read(json::Value b, const std::string& config, Board* out, std::string* problem) {
    if (!b.exists()) return;
    if (!b.is_object()) {
        *problem = std::string(kRunConfigs) + ": " + config + "'s board is an object";
        return;
    }
    out->set = true;
    const json::Value probe = b["probe"];
    if (probe.is_string()) {
        // ("probe": "stlink", a kind's name, is the kind; anything else, its serial number.)
        static constexpr std::string_view kKindNames[] = {"stlink", "jlink", "cmsis-dap", "esp-usb-jtag", "esp-usb-bridge", "blackmagic", "ftdi", "rp-boot", "pico-serial", "dfu",
                                                          "wch-link", "wch-isp", "avrisp", "ti-icdi", "msp-fet", "ez430", "nulink", "kitprog"};
        const std::string p = text_of(probe);
        if (std::ranges::find(kKindNames, std::string_view(p)) != std::end(kKindNames)) out->probe_kind = p;
        else out->probe = p;
    } else {
        out->probe = text_of(probe["serial"]);
        out->probe_kind = text_of(probe["kind"]);
        out->probe_usb = text_of(probe["usb"]);
        out->probe_gdb = text_of(probe["gdb"]);
    }
    const json::Value serial = b["serial"];
    if (serial.is_string()) {
        out->port = text_of(serial);
    } else {
        out->port = text_of(serial["port"]);
        out->baud = static_cast<int>(serial["baud"].integer());
    }
    out->chip = text_of(b["chip"]);
    out->elf = text_of(b["elf"]);
    out->svd = b["svd"].is_object() ? text_of(b["svd"]["path"]) : text_of(b["svd"]);
    for (const json::Value r : b["svd"]["no_read"]) out->svd_no_read.push_back(text_of(r));
    out->flash = b["flash"].is_string() ? text_of(b["flash"]) : text_of(b["flash"]["tool"]);
    if (const json::Value f = b["flash"]; f.is_object()) {
        out->flash_address = text_of(f["address"]);
        out->flash_board = text_of(f["board"]);
        out->flash_cable = text_of(f["cable"]);
        out->flash_interface = text_of(f["interface"]);
        out->flash_target = text_of(f["target"]);
        out->flash_device = text_of(f["device"]);
        out->flash_alt = text_of(f["alt"]);
        out->flash_usb = text_of(f["usb"]);
        out->flash_only = f["sram"].type() == json::Type::Bool && !f["sram"].boolean();
        out->flash_xcf = text_of(f["xcf"]);
        out->flash_script = text_of(f["script"]);
        out->flash_cfgmem = text_of(f["cfgmem"]);
        const auto number = [](json::Value v) { return v.is_string() ? text_of(v) : v.exists() ? std::to_string(v.integer()) : std::string(); };
        out->flash_size = number(f["size"]);
        out->flash_mapped = number(f["mapped"]);
        out->flash_baud = number(f["baud"]);
        for (const json::Value p : f["parts"]) out->flash_parts.push_back({text_of(p["name"]), text_of(p["file"]), number(p["at"]), number(p["room"])});
        out->under_reset = f["under_reset"].type() == json::Type::Bool && f["under_reset"].boolean();
        out->flash_sectors = f["sectors"].type() == json::Type::Bool && !f["sectors"].boolean() ? std::string("off") : text_of(f["sectors"]);
    }
    out->bitstream = text_of(b["bitstream"]);
    if (const json::Value m = b["memory"]; m.is_object()) {  // (bram.hpp's)
        out->memory.program = text_of(m["program"]);
        out->memory.placed = text_of(m["placed"]);
        out->memory.design = text_of(m["design"]);
        out->memory.build = text_of(m["build"]);
        out->memory.instance = text_of(m["instance"]);
        out->memory.base = m["base"].is_string() ? text_of(m["base"]) : m["base"].exists() ? std::to_string(m["base"].integer()) : std::string();
        out->memory.tool = text_of(m["tool"]);
        out->memory.width = static_cast<int>(m["width"].integer());
        for (const json::Value o : m["pack"]) out->memory.pack.push_back(text_of(o));
    } else if (m.exists()) {
        *problem = std::string(kRunConfigs) + ": " + config + "'s board.memory is an object";
    }
    out->debug = b["debug"].is_string() ? text_of(b["debug"]) : text_of(b["debug"]["preset"]);
    if (const json::Value d = b["debug"]; d.is_object()) {  // (boarddebug.hpp's)
        out->debug_gdb = text_of(d["gdb"]);
        out->debug_port = d["port"].is_string() ? text_of(d["port"]) : d["port"].exists() ? std::to_string(d["port"].integer()) : std::string();
        out->debug_machine = text_of(d["machine"]);
        out->debug_script = text_of(d["script"]);
        out->debug_main = text_of(d["main"]);
        out->debug_symbols = text_of(d["symbols"]);
        out->debug_load = d["load"].boolean();
        out->debug_init = text_of(d["init"]);
        out->debug_memory = text_of(d["memory"]);
    }
    // (Firmware that needs it to be flashed needs it to be debugged: the
    // flash's, unless the debug object says.)
    const json::Value dur = b["debug"]["under_reset"];
    out->debug_under_reset = dur.type() == json::Type::Bool ? dur.boolean() : out->under_reset;
    if (const json::Value r = b["rtt"]; r.exists()) {  // (rtt.hpp's)
        out->rtt = r.is_object() || r.boolean();
        out->rtt_port = static_cast<int>(r["port"].integer());
        for (const json::Value c : r["channels"]) out->rtt_channels.push_back(static_cast<int>(c.integer()));
        out->rtt_address = r["address"].is_string() ? text_of(r["address"]) : r["address"].exists() ? std::to_string(r["address"].integer()) : std::string();
        if (r["defmt"].exists()) out->rtt_defmt = r["defmt"].boolean() ? "on" : "off";
        if (r.is_object() && r["enabled"].exists()) out->rtt = r["enabled"].boolean();
    }
    if (const json::Value s = b["semihosting"]; s.exists()) {
        out->semihosting = s.is_object() || s.boolean();
        out->semihosting_port = static_cast<int>(s["port"].integer());
        if (s["defmt"].exists()) out->semihosting_defmt = s["defmt"].boolean() ? "on" : "off";
        if (s.is_object() && s["enabled"].exists()) out->semihosting = s["enabled"].boolean();
    }
    if (const json::Value w = b["swo"]; w.exists()) {  // (itm.hpp's)
        out->swo = w.is_object() || w.boolean();
        out->swo_cpu_hz = static_cast<u64>(w["cpu_hz"].number());
        out->swo_baud = static_cast<int>(w["baud"].integer());
        out->swo_port = static_cast<int>(w["port"].integer());
        if (w["pc_sampling"].exists()) out->swo_pc = w["pc_sampling"].boolean();
        if (w["exceptions"].exists()) out->swo_exceptions = w["exceptions"].boolean();
        if (w.is_object() && w["enabled"].exists()) out->swo = w["enabled"].boolean();
    }
    if (const json::Value p = b["ppk2"]; p.is_object())
        for (size_t k = 0; k < 8; ++k)
            if (const json::Value n = p["D" + std::to_string(k)]; n.is_string()) out->ppk2_inputs[k] = text_of(n);
    if (const json::Value a = b["actions"]; a.is_object()) out->irreversible = a["irreversible"].boolean();  // (boardactions.hpp's)
    if (const json::Value w = b["west"]; w.is_object()) {  // (zephyrproj.hpp's)
        out->west.build = text_of(w["build"]);
        out->west.flash = text_of(w["flash"]);
        out->west.debug = text_of(w["debug"]);
    } else if (w.exists()) {
        *problem = std::string(kRunConfigs) + ": " + config + "'s board.west is an object";
    }
    if (const json::Value n = b["bench"]; n.is_object()) json::dump(out->bench, n);
    else if (n.exists()) *problem = std::string(kRunConfigs) + ": " + config + "'s board.bench is an object";
    if (!out->debug.empty() && std::ranges::find(kDebugPresets, out->debug) == std::end(kDebugPresets)) {
        std::string presets;
        for (const std::string_view p : kDebugPresets) presets += (presets.empty() ? "\"" : ", \"") + std::string(p) + "\"";
        *problem = std::string(kRunConfigs) + ": " + config + "'s board.debug is one of " + presets;
    }
    if (!out->flash.empty() && std::ranges::find(kFlashTools, out->flash) == std::end(kFlashTools)) {
        std::string tools;
        for (const std::string_view f : kFlashTools) tools += (tools.empty() ? "\"" : ", \"") + std::string(f) + "\"";
        *problem = std::string(kRunConfigs) + ": " + config + "'s board.flash is one of " + tools;
    }
}

}  // namespace

const std::vector<std::string>& build_systems() {
    static const std::vector<std::string> names = [] {
        std::vector<std::string> v;
        for (const System& s : kSystems) v.emplace_back(s.name);
        return v;
    }();
    return names;
}

std::vector<std::string> cmake_preset_names(const std::string& root) {
    const PresetFiles f(root);
    std::vector<std::string> out;
    for (const json::Value& list : f.configures)
        for (const json::Value p : list)
            if (!p["hidden"].boolean() && !p["name"].str().empty()) out.emplace_back(p["name"].str());
    return out;
}

std::string cmake_preset_dir(const std::string& root, std::string_view preset) {
    const PresetFiles f(root);
    return preset_dir(f.configures, preset);
}

std::string cmake_build_preset_dir(const std::string& root, std::string_view preset) {
    const PresetFiles f(root);
    const std::string configure = build_configure(f.builds, preset);
    return configure.empty() ? configure : preset_dir(f.configures, configure);
}

namespace {
// A configure preset's toolchain file (toolchainFile, or the cache's
// CMAKE_TOOLCHAIN_FILE), through what it inherits, as written.
std::string preset_toolchain(const PresetLists& lists, std::string_view name, int depth = 0) {
    if (depth > 8) return {};
    for (const json::Value& presets : lists)
        for (json::Value p : presets) {
            if (p["name"].str() != name) continue;
            if (!p["toolchainFile"].str().empty()) return std::string(p["toolchainFile"].str());
            const json::Value cache = p["cacheVariables"]["CMAKE_TOOLCHAIN_FILE"];
            if (!cache.str().empty()) return std::string(cache.str());
            if (!cache["value"].str().empty()) return std::string(cache["value"].str());
            const json::Value up = p["inherits"];
            if (up.is_string()) return preset_toolchain(lists, up.str(), depth + 1);
            for (json::Value u : up)
                if (std::string t = preset_toolchain(lists, u.str(), depth + 1); !t.empty()) return t;
            return {};
        }
    return {};
}
}  // namespace

std::string cmake_preset_toolchain(const std::string& root, std::string_view preset) {
    const PresetFiles f(root);
    std::string t = preset_toolchain(f.configures, preset);
    for (const std::string_view macro : {"${sourceDir}"})
        for (size_t at; (at = t.find(macro)) != std::string::npos;) t.replace(at, macro.size(), root);
    if (!t.empty() && !t.starts_with('/') && !t.starts_with('$') && t.find("://") == std::string::npos) t = root + "/" + t;  // (relative: to the source folder)
    return t;
}

namespace {
// A configure preset's environment, what it inherits first (the earlier of
// those it names winning, as CMake has it), its own over them; a null
// value takes one away.
void preset_env(const PresetLists& lists, std::string_view name, std::vector<std::pair<std::string, std::optional<std::string>>>* out, int depth = 0) {
    if (depth > 8) return;
    for (const json::Value& presets : lists)
        for (json::Value p : presets) {
            if (p["name"].str() != name) continue;
            const json::Value up = p["inherits"];
            if (up.is_string()) preset_env(lists, up.str(), out, depth + 1);
            std::vector<std::string> ups;
            for (json::Value u : up) ups.emplace_back(u.str());
            for (size_t i = ups.size(); i-- > 0;) preset_env(lists, ups[i], out, depth + 1);
            for (const json::Value e : p["environment"]) {
                const std::string key(e.key());
                std::erase_if(*out, [&](const auto& kv) { return kv.first == key; });
                out->emplace_back(key, e.is_string() ? std::optional<std::string>(std::string(e.str())) : std::nullopt);
            }
            return;
        }
}
}  // namespace

std::vector<std::string> cmake_preset_env(const std::string& root, std::string_view preset) {
    const PresetFiles f(root);
    std::vector<std::pair<std::string, std::optional<std::string>>> kv;
    preset_env(f.configures, preset, &kv);
    std::vector<std::string> out;
    // CMake's macros in the values: ${sourceDir}, ${presetName}, $env{NAME}
    // (the preset's own, else the environment's) and $penv{NAME} (the environment's).
    auto own = [&](std::string_view n) -> std::string {
        for (const std::string& e : out)
            if (e.size() > n.size() && e[n.size()] == '=' && e.starts_with(n)) return e.substr(n.size() + 1);
        const char* v = std::getenv(std::string(n).c_str());
        return v ? v : "";
    };
    for (const auto& [name, value] : kv) {
        if (!value) continue;
        std::string v = *value;
        for (size_t at; (at = v.find("${sourceDir}")) != std::string::npos;) v.replace(at, 12, root);
        for (size_t at; (at = v.find("${presetName}")) != std::string::npos;) v.replace(at, 13, preset);
        for (const std::string_view macro : {std::string_view("$env{"), std::string_view("$penv{")})
            for (size_t at = v.find(macro); at != std::string::npos; at = v.find(macro, at)) {
                const size_t close = v.find('}', at);
                if (close == std::string::npos) break;
                const std::string n = v.substr(at + macro.size(), close - at - macro.size());
                const std::string with = macro == "$env{" && n != name ? own(n) : [&] { const char* e = std::getenv(n.c_str()); return std::string(e ? e : ""); }();
                v.replace(at, close + 1 - at, with);
                at += with.size();
            }
        out.push_back(name + "=" + v);
    }
    return out;
}

std::string cmake_preset_of_dir(const std::string& root, const std::string& dir) {
    if (dir.empty()) return {};
    const PresetFiles f(root);
    for (const json::Value& list : f.configures)
        for (const json::Value p : list)
            if (!p["hidden"].boolean() && !p["name"].str().empty() && preset_dir(f.configures, p["name"].str()) == dir) return std::string(p["name"].str());
    return {};
}

std::vector<BuildTask> read_tasks(const std::string& root, std::string* problem) {
    std::vector<BuildTask> out;
    std::string text;
    if (!fs_read(root + "/" + kTasks, &text)) return out;
    json::Doc doc;
    if (!doc.parse(text)) {
        *problem = std::string(kTasks) + " is not JSON (at " + doc.error_where() + ")";
        return out;
    }
    const json::Value list = doc.root().is_array() ? doc.root() : doc.root()["tasks"];
    if (!list.is_array()) {
        *problem = std::string(kTasks) + " has no \"tasks\" list";
        return out;
    }
    for (const json::Value j : list) {
        BuildTask t;
        t.system = "Tasks";
        t.name = std::string(j["label"].str());
        const std::string command(j["command"].str());
        if (t.name.empty() || command.empty()) {
            *problem = std::string(kTasks) + ": a task needs a \"label\" and a \"command\"";
            continue;
        }
        const std::string_view cwd = j["cwd"].str();
        t.cwd = cwd == "." ? std::string() : std::string(cwd);
        const std::string of = std::string(kTasks) + ": " + t.name + "'s ";
        for (const json::Value e : j["env"])
            if (const auto w = word_said(e, of + "env " + std::string(e.key()), problem)) t.env.push_back(std::string(e.key()) + "=" + *w);
        if (j["problems"].is_string()) t.problems.emplace_back(j["problems"].str());
        for (const json::Value m : j["problems"]) t.problems.emplace_back(m.str());
        t.lasting = j["long"].boolean();
        t.needs = texts_of(j["needs"]);
        t.watch = texts_of(j["watch"]);
        t.service = j["service"].boolean() || j["ready"].exists();
        if (t.service) t.lasting = true;  // (a tab of its own, which the next run leaves alone)
        if (std::string why; j["ready"].exists() && !ready_read(j["ready"], &t.ready, &why)) *problem = std::string(kTasks) + ": " + t.name + "'s ready " + why;
        t.kind = std::string(j["kind"].str());
        if (!t.kind.empty() && std::ranges::find_if(kTaskKinds, [&](const char* k) { return t.kind == k; }) == std::end(kTaskKinds)) {
            std::string kinds;
            for (const char* k : kTaskKinds) kinds += (kinds.empty() ? "\"" : ", \"") + std::string(k) + "\"";
            *problem = std::string(kTasks) + ": " + t.name + "'s kind is one of " + kinds;
            t.kind.clear();
        }
        if (t.kind.empty() && !sim_tool(command).empty()) t.kind = "simulation";  // (it runs Verilator, Icarus or SymbiYosys: simrun.hpp)
        // What it runs: the command as written (a line for sh), then its
        // arguments, each one word whatever is in it.
        std::string cmd;
        if (!t.env.empty()) {
            cmd = "env";
            for (const std::string& e : t.env) cmd += " " + sh_word(e);
            cmd += " ";
        }
        cmd += command;
        if (j["args"].is_array()) {
            for (const json::Value a : j["args"])
                if (const auto w = word_said(a, of + "argument " + json_text(a), problem)) cmd += " " + sh_word(*w);
        } else if (j["args"].exists()) {
            if (const auto w = word_said(j["args"], of + "args", problem)) cmd += " " + *w;
        }
        t.cmd = std::move(cmd);
        out.push_back(std::move(t));
    }
    return out;
}

std::vector<std::string> choices_listed(std::string_view out) {
    std::vector<std::string> list;
    for (std::string_view line : str_split(out, '\n')) {
        line = str_trim(line);
        const bool label = line.starts_with("//") || line.starts_with('@');  // (Bazel's: "//src:app")
        if (line.empty() || line.find_first_of(label ? " \t\"'\\$`;&|<>()*?" : " \t:\"'\\$`;&|<>()*?") != std::string_view::npos) continue;
        list.emplace_back(line);
    }
    std::ranges::sort(list);
    const auto [first, last] = std::ranges::unique(list);
    list.erase(first, last);
    return list;
}

std::string with_choice(std::string_view cmd, std::string_view choice) {
    std::string dir(choice), out(cmd);
    std::ranges::replace(dir, '/', '_');
    for (const auto& [name, value] : {std::pair<std::string_view, std::string>{"${choice}", sh_word(choice)}, {"${choice_dir}", sh_word(dir)}})
        for (size_t at = out.find(name); at != std::string::npos; at = out.find(name, at + value.size())) out.replace(at, name.size(), value);
    return out;
}

CleanNeeds read_clean_needs(const std::string& root) {
    CleanNeeds n;
    std::string text;
    json::Doc doc;
    if (!fs_read(root + "/" + kTasks, &text) || !doc.parse(text) || !doc.root().is_object()) return n;
    n.path = texts_of(doc.root()["clean"]["path"]);
    n.keep = texts_of(doc.root()["clean"]["keep"]);
    return n;
}

// What ${NAME} stands for; false: it is none of these.
static bool var_value(std::string_view name, const TaskVars& vars, std::string* value) {
    const std::string_view file = vars.file;
    const size_t slash = file.rfind('/');
    const std::string_view base = slash == std::string_view::npos ? file : file.substr(slash + 1);
    const size_t dot = base.rfind('.');
    if (name == "file") *value = vars.file;
    else if (name == "line") *value = vars.line;
    else if (name == "word") *value = vars.word;
    else if (name == "selection") *value = vars.selection;
    else if (name == "workdir") *value = vars.workdir;
    else if (name == "fileDirname") *value = slash == std::string_view::npos ? std::string() : std::string(file.substr(0, std::max<size_t>(slash, 1)));
    else if (name == "fileBasename") *value = std::string(base);
    else if (name == "fileBasenameNoExtension") *value = std::string(dot == std::string_view::npos || dot == 0 ? base : base.substr(0, dot));
    else return false;
    return true;
}

std::string with_vars_plain(std::string_view text, const TaskVars& vars) {
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        const size_t end = text.substr(i).starts_with("${") ? text.find('}', i + 2) : std::string_view::npos;
        const std::string_view name = end == std::string_view::npos ? std::string_view() : text.substr(i + 2, end - i - 2);
        std::string value;
        if (name.empty() || (name.starts_with("file") && vars.file.empty()) || !var_value(name, vars, &value)) {
            out += text[i];
            continue;
        }
        out += value;
        i = end;
    }
    return out;
}

std::string with_vars(std::string_view cmd, const TaskVars& vars) {
    if (cmd.find("${") == std::string_view::npos) return std::string(cmd);
    std::string out;
    out.reserve(cmd.size());
    char quote = 0;  // (the quotes it is in: ' or ", or none)
    for (size_t i = 0; i < cmd.size(); ++i) {
        const char c = cmd[i];
        if (c == '\\' && quote != '\'' && i + 1 < cmd.size()) {  // (what follows is as it is)
            out += cmd.substr(i, 2);
            ++i;
            continue;
        }
        if (c == '\'' && quote != '"') quote = quote ? 0 : '\'';
        else if (c == '"' && quote != '\'') quote = quote ? 0 : '"';
        const size_t end = c == '$' && i + 1 < cmd.size() && cmd[i + 1] == '{' ? cmd.find('}', i + 2) : std::string_view::npos;
        if (end == std::string_view::npos) {
            out += c;
            continue;
        }
        std::string value;
        if (!var_value(cmd.substr(i + 2, end - i - 2), vars, &value)) {  // (sh's own, as ${HOME})
            out += c;
            continue;
        }
        if (quote == '\'') {  // (inside '...': a quote ends them, is said, and starts them again)
            out += sh_quote_inside(value);
        } else if (quote == '"') {  // (inside "...": what sh would take there, escaped)
            for (const char v : value) {
                if (v == '\\' || v == '"' || v == '$' || v == '`') out += '\\';
                out += v;
            }
        } else {
            out += sh_word(value);
        }
        i = end;
    }
    return out;
}

std::vector<BuildTask> read_run_configs(const std::string& root, std::string* problem, RunEnvironments* environments) {
    std::vector<BuildTask> out;
    std::string text;
    if (!fs_read(root + "/" + kRunConfigs, &text)) return out;
    json::Doc doc;
    if (!doc.parse(text)) {
        *problem = std::string(kRunConfigs) + " is not JSON (at " + doc.error_where() + ")";
        return out;
    }
    const json::Value list = doc.root()["configurations"];
    if (!list.is_array()) {
        *problem = std::string(kRunConfigs) + " has no \"configurations\" list";
        return out;
    }
    // (In a project on another machine the command runs there, where its
    // paths have no ssh://host; Debug and Profile take them whole.)
    std::string host, there;
    const bool remote = split_remote(root, &host, &there);
    const std::string prefix = remote ? remote_prefix(host) : std::string();
    for (const json::Value c : list) {
        BuildTask t;
        t.system = "Run";
        t.config = true;
        t.name = std::string(c["name"].str());
        // ($NAME and ${NAME} in its program, arguments, folder and variables:
        // the project's environment's (projenv.hpp), then blit's own here;
        // there, only the project's, the rest left for the shell there.)
        // (A worker's call: the environment is waited for, as long as a server's start waits.)
        ProjectEnv penv = project_env(root);
        for (int waited = 0; !penv.ready && waited < 4000; waited += 50) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            penv = project_env(root);
        }
        auto expand = [&](std::string_view v) { return project_env_expand(v, penv.all.empty() ? penv.vars : penv.all, !remote); };
        std::string program = expand(c["program"].str());
        // MATLAB's: "matlab": a statement for `matlab -batch` (the MATLAB
        // found here, else the PATH's), the figures it leaves into the Plots
        // tab, its "args" after it.
        const std::string statement = expand(c["matlab"].str());
        if (!statement.empty() && program.empty()) {
            const std::string found = remote ? std::string() : matlab_program();
            program = found.empty() ? std::string("matlab") : found;
        }
        if (program.empty() && !c["module"].str().empty()) program = "-m " + expand(c["module"].str());  // (a Python module: python -m's, from the folder)
        if (t.name.empty() || program.empty()) {
            *problem = std::string(kRunConfigs) + ": a configuration needs a \"name\" and a \"program\" (or \"matlab\", or a Python \"module\")";
            continue;
        }
        t.program = is_remote(program) || program.starts_with("-m ") ? program
                    : !statement.empty() && program == "matlab"                                                   ? program  // (the PATH's, here or there)
                                                                                                               : path_in(root, program);
        if (!statement.empty()) t.args = "-batch " + sh_word(matlab_statement(statement, true)), t.matlab = statement;
        const std::string of = std::string(kRunConfigs) + ": " + t.name + "'s ";
        if (c["args"].is_array()) {
            for (const json::Value a : c["args"])
                if (const auto w = word_said(a, of + "argument " + json_text(a), problem)) t.args += (t.args.empty() ? "" : " ") + sh_word(expand(*w));
        } else if (c["args"].exists()) {
            if (const auto w = word_said(c["args"], of + "args", problem)) t.args += (t.args.empty() ? "" : " ") + *w;  // (a line for the shell, which expands it)
        }
        // "envFile": a .env file's variables (dotenv's lines: projenv.hpp), under its "env".
        if (const std::string file = expand(c["envFile"].str()); !file.empty()) {
            const std::string path = path_in(root, file);
            std::string lines;
            if (fs_read(path, &lines, 1u << 20)) t.env = dotenv_parse(lines, penv.all.empty() ? penv.vars : penv.all);
            else *problem = std::string(kRunConfigs) + ": " + t.name + "'s envFile " + file + " is not there";
        }
        for (const json::Value e : c["env"]) {
            const std::string key(e.key());
            const auto w = word_said(e, of + "env " + key, problem);
            if (!w) continue;
            std::erase_if(t.env, [&](const std::string& had) { return had.size() > key.size() && had[key.size()] == '=' && had.starts_with(key); });
            t.env.push_back(key + "=" + expand(*w));
        }
        const std::string cwd = expand(c["cwd"].str());
        t.cwd = cwd == "." ? std::string() : cwd;
        t.before = std::string(c["build"].str());
        t.needs = texts_of(c["needs"]);
        if (c["problems"].is_string()) t.problems.emplace_back(c["problems"].str());
        for (const json::Value m : c["problems"]) t.problems.emplace_back(m.str());
        if (const json::Value d = c["debug"]; d.is_object()) {
            if (d["adapter"].is_array()) {  // (a command's words)
                for (const json::Value w : d["adapter"]) t.debug.adapter += (t.debug.adapter.empty() ? "" : " ") + sh_word(w.str());
            } else {
                t.debug.adapter = std::string(d["adapter"].str());
            }
            t.debug.request = std::string(d["request"].str());
            if (d["arguments"].is_object()) json::dump(t.debug.arguments, d["arguments"]);
            if (d["after"].is_string()) t.debug.after.emplace_back(d["after"].str());
            for (const json::Value a : d["after"]) t.debug.after.emplace_back(a.str());
            t.debug.console = std::string(d["console"].str());
            if (d["chain"].is_string()) t.debug.chain.emplace_back(d["chain"].str());
            for (const json::Value a : d["chain"]) t.debug.chain.emplace_back(a.str());
            if (!t.debug.request.empty() && t.debug.request != "launch" && t.debug.request != "attach")
                *problem = std::string(kRunConfigs) + ": " + t.name + "'s debug.request is \"launch\" or \"attach\"";
            if (!t.debug.console.empty() && t.debug.console != "terminal" && t.debug.console != "debug")
                *problem = std::string(kRunConfigs) + ": " + t.name + "'s debug.console is \"terminal\" or \"debug\"";
        }
        board_read(c["board"], t.name, &t.board, problem);
        if (c["crash"].is_string()) t.crash.emplace_back(c["crash"].str());
        for (const json::Value m : c["crash"]) t.crash.emplace_back(m.str());
        std::erase_if(t.crash, [&](const std::string& pat) {
            std::string why;
            if (!pat.empty() && lua_pattern_check(pat, &why) >= 0) return false;
            *problem = std::string(kRunConfigs) + ": " + t.name + "'s crash pattern " + (pat.empty() ? std::string("is empty") : "\"" + pat + "\": " + why);
            return true;
        });
        // (A Python program's or module's: the project's .venv's, until the
        // project's Python is known, which F5 and the tests have too:
        // Builds::python_put.)
        if (runs_python(t)) {
            for (const char* venv : {"/.venv/bin/python", "/venv/bin/python"})
                if (fs_kind(root + venv) == 1) {
                    t.python = sh_word((remote ? there : root) + venv);
                    break;
                }
        }
        t.own_env = t.env;
        run_in_environment(t, nullptr, root);
        out.push_back(std::move(t));
    }
    if (!out.empty()) out.front().def = true;
    for (const BuildTask& t : out)
        for (const std::string& n : t.debug.chain)
            if (n == t.name || std::ranges::none_of(out, [&](const BuildTask& o) { return o.name == n; }))
                *problem = std::string(kRunConfigs) + ": " + t.name + "'s debug.chain names " + (n == t.name ? "itself" : "\"" + n + "\", which is no configuration");
    if (environments) {
        environments->list.clear();
        const json::Value envs = doc.root()["environments"];
        if (envs.exists() && !envs.is_object()) *problem = std::string(kRunConfigs) + ": \"environments\" is an object, each a name and its variables";
        for (const json::Value e : envs) {
            RunEnvironment r;
            r.name = std::string(e.key());
            if (!e.is_object()) {
                *problem = std::string(kRunConfigs) + ": the environment " + r.name + " is an object of variables";
                continue;
            }
            for (const json::Value v : e) {
                if (v.key() == "capture") r.capture = std::string(v.str());
                else if (const auto w = word_said(v, std::string(kRunConfigs) + ": the environment " + r.name + "'s " + std::string(v.key()), problem)) r.env.push_back(std::string(v.key()) + "=" + *w);
            }
            if (!r.capture.empty() && r.capture != "metal" && r.capture != "rocm") *problem = std::string(kRunConfigs) + ": the environment " + r.name + "'s capture is \"metal\" or \"rocm\"";
            if (r.capture == "metal") r.env.emplace_back("MTL_CAPTURE_ENABLED=1");  // (Metal lets gpucapture take a frame of a program run with it)
            environments->list.push_back(std::move(r));
        }
    }
    return out;
}

bool runs_python(const BuildTask& t) {
    return t.config && t.launcher.empty() && t.matlab.empty() && (t.program.starts_with("-m ") || t.program.ends_with(".py") || t.debug.adapter == "debugpy");
}

std::string folder_in(const std::string& root, const std::string& cwd) {
    if (cwd.empty()) return root;
    if (!cwd.starts_with('/') && !cwd.starts_with("${fileDirname}") && !is_remote(cwd)) return root + "/" + cwd;
    std::string host, there;
    return !is_remote(cwd) && split_remote(root, &host, &there) ? remote_prefix(host) + cwd : cwd;
}

void run_in_environment(BuildTask& t, const RunEnvironment* e, const std::string& root) {
    t.env = t.own_env;
    if (e) t.env.insert(t.env.end(), e->env.begin(), e->env.end());
    // What the Run button runs: the program, in its folder, with what it is given.
    (void)root;
    if (t.program.empty() && t.cmd.empty()) return;  // (one that names none, listed with why: there is nothing to run)
    std::string cmd;
    if (!t.env.empty()) {
        cmd = "env";
        for (const std::string& v : t.env) cmd += " " + sh_word(v);
        cmd += " ";
    }
    std::string h, program_there;
    // (A Python module's, and a .py file's, with the project's Python: a
    // .py file is not run as a program, which it need not be, exit 126.)
    const std::string python = t.python.empty() ? std::string("python3") : t.python;
    const size_t front = is_remote(t.program) ? t.program.find("${file") : std::string::npos;  // (the file in front's: a path there by itself)
    const std::string file = sh_word(front != std::string::npos && t.program.find('/', t.program.find("://") + 3) > front ? t.program.substr(front)
                                     : split_remote(t.program, &h, &program_there)                                        ? program_there
                                                                                                                          : t.program);
    const std::string program = !t.launcher.empty() ? t.launcher
                                : t.program.starts_with("-m ") ? python + " -m " + sh_word(t.program.substr(3))
                                : runs_python(t)              ? python + " " + file
                                                              : file;
    t.cmd = cmd + program + (t.args.empty() ? "" : " " + t.args);
    // ROCm's preset: the run with rocr-debug-agent (ROCr loads the tools
    // HSA_TOOLS_LIB names), which writes the waves of a GPU fault to its
    // --output, a file of the configuration's in the project's gpu-dumps (taken away
    // first; the program's pid beside it, .pid, for "Dump the GPU's waves").
    // The library is looked for where the run is, under ROCm's folders, and
    // added to any already named. Only for Run: not under a
    // debugger, which rocr-debug-agent would be in the way of.
    if (e && e->capture == "rocm") {
        std::string there = root;
        split_remote(root, &h, &there);
        std::string name;
        for (const char c : t.name) name += std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == '.' ? c : '-';
        // (Where blit keeps the project's state; on another machine, its .blit/gpu-dumps there.)
        const std::string kept = !is_remote(root) ? project_state(root.empty() ? full_path(".") : root, kGpuDumps) : (there.empty() ? std::string(".") : there) + "/.blit/" + kGpuDumps;
        const std::string dump = kept + "/" + (name.empty() ? std::string("run") : name) + ".txt";
        static constexpr const char* kScript =
            "f=$1; shift; found=; "
            "for d in \"${ROCM_PATH:-/opt/rocm}/lib\" /opt/rocm*/lib /opt/rocm/core-*/lib; do "
            "if [ -e \"$d/librocm-debug-agent.so.2\" ]; then found=$d/librocm-debug-agent.so.2; break; fi; done; "
            "if [ -n \"$found\" ]; then HSA_TOOLS_LIB=\"${HSA_TOOLS_LIB:+$HSA_TOOLS_LIB }$found\"; export HSA_TOOLS_LIB; "
            "else echo \"blit: no librocm-debug-agent.so.2 under ${ROCM_PATH:-/opt/rocm}: run without rocr-debug-agent\" >&2; fi; "
            "ROCM_DEBUG_AGENT_OPTIONS=\"--output=$f\"; export ROCM_DEBUG_AGENT_OPTIONS; "
            "mkdir -p \"${f%/*}\" && rm -f \"$f\"; echo $$ > \"${f%.*}.pid\"; exec \"$@\"";
        // (The configuration's variables and the environment's before it, so
        // that their ROCM_PATH, or an HSA_TOOLS_LIB of their own, are its.)
        t.cmd = cmd + "sh -c " + sh_word(kScript) + " " + kGpuDumpWord + " " + sh_word(dump) + " " + program + (t.args.empty() ? "" : " " + t.args);
    }
}

std::string with_python(const std::string& cmd, const std::string& was, const std::string& now) {
    for (size_t at = 0; at < cmd.size();) {
        const size_t end = word_end(cmd, at);
        const std::string_view word = std::string_view(cmd).substr(at, end - at);
        if (word == was) return cmd.substr(0, at) + now + cmd.substr(end);
        if (word.find('=') == std::string_view::npos) break;  // (past the variables: another program)
        at = end + 1;
    }
    return cmd;
}

std::string gpu_dump_of(std::string_view cmd, bool* preset) {
    if (preset) *preset = false;
    const std::vector<std::string> words = sh_words(cmd);
    // (The preset's: its script says --output itself, over one's own.)
    if (const auto at = std::ranges::find(words, kGpuDumpWord); at != words.end() && at + 1 != words.end()) {
        if (preset) *preset = true;
        return at[1];
    }
    for (size_t i = 0; i < words.size(); ++i) {
        // (Or one's own: ROCM_DEBUG_AGENT_OPTIONS's --output=FILE, from where it runs.)
        if (words[i].starts_with("ROCM_DEBUG_AGENT_OPTIONS=")) {
            const std::vector<std::string> opts = command_words(std::string_view(words[i]).substr(25));
            for (const std::string& o : opts)
                if (o.starts_with("--output=")) return o.substr(9);
        }
    }
    return {};
}

std::string build_from_nothing(const std::string& root, const BuildTask& t) {
    // (The word after `what` in the command, a quoted one whole; "" if it is not there.)
    const auto after = [&](std::string_view what) -> std::string {
        const size_t at = t.cmd.find(what);
        if (at == std::string::npos) return {};
        const size_t from = at + what.size();
        return t.cmd.substr(from, word_end(t.cmd, from) - from);
    };
    if (t.config) return t.cmd;
    if (t.system == "CMake") {
        if (t.cmd.contains("cmake -S ") || t.cmd.contains("cmake --preset ")) return t.cmd;
        if (const std::string dir = after("cmake --build "); !dir.empty() && !dir.starts_with("--")) return "cmake -S . -B " + dir + " && " + t.cmd;
        if (const std::string dir = after("ctest --test-dir "); !dir.empty()) return "cmake -S . -B " + dir + " && cmake --build " + dir + " --parallel && " + t.cmd;
        const auto plain = [](std::string w) { return w.size() > 1 && w.starts_with('\'') && w.ends_with('\'') ? w.substr(1, w.size() - 2) : w; };
        const std::string build = plain(after("cmake --build --preset ")), test = plain(after("ctest --preset "));
        if (build.empty() && test.empty()) return t.cmd;
        const PresetFiles f(root);
        if (!build.empty()) {
            const std::string conf = build_configure(f.builds, build);
            return conf.empty() ? t.cmd : "cmake --preset " + sh_word(conf) + " && " + t.cmd;
        }
        const std::string conf = build_configure(f.tests, test), dir = conf.empty() ? std::string() : cmake_preset_dir(root, conf);
        return dir.empty() ? t.cmd : "cmake --preset " + sh_word(conf) + " && cmake --build " + sh_word(dir) + " --parallel && " + t.cmd;
    }
    if (t.system == "Meson" && !t.cmd.contains("meson setup")) {
        std::string dir = after("meson compile -C ");
        if (dir.empty()) dir = after("meson test -C ");
        if (!dir.empty()) return "meson setup " + dir + " && " + t.cmd;
    }
    // (autotools' Makefile is configure's to write, and configure often autoreconf's.)
    if (t.system == "Make" && fs_kind(root + "/config.status") == 1)
        return (fs_kind(root + "/configure.ac") == 1 ? "{ [ -x configure ] || autoreconf -fi; } && ./configure && " : "./configure && ") + t.cmd;
    return t.cmd;
}

bool only_loose(const std::vector<BuildTask>& tasks) {
    return std::ranges::all_of(tasks, [](const BuildTask& t) { return t.system == kLooseSystem || (t.system == "Python" && t.name.ends_with(" (uv)")); });
}

std::string loose_command(const std::string& root, const std::string& path, bool unread) {
    if (!loose_file(path)) return {};
    LooseAround a;
    a.made_in = loose_made_in(root);
    if (!unread) {
        (void)fs_read(root + "/compile_flags.txt", &a.flags, 1u << 16);
        if (path.ends_with(".py")) (void)fs_read(path, &a.head, 8192);
        for (const char* venv : {".venv", "venv"})
            if (a.python.empty() && fs_kind(root + "/" + venv + "/bin/python") == 1) a.python = std::string(venv) + "/bin/python";
    }
    std::string host, there;
    return loose_run(split_remote(path, &host, &there) ? there : path, a);
}

std::vector<BuildTask> detect_builds(const std::string& root, const std::vector<FsEntry>& files, const std::vector<std::string>& hidden) {
    std::vector<BuildTask> out;
    for (const System& s : kSystems) {
        if (std::find(hidden.begin(), hidden.end(), s.name) != hidden.end()) continue;
        Look c{root, files, out, s.name};
        s.find(c);
    }
    return out;
}

}  // namespace blit

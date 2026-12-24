#include "pyenvcheck.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>
#include <set>

#include "json.hpp"
#include "pydeps.hpp"
#include "shell.hpp"

namespace blit {

namespace {

std::vector<std::string> split(std::string_view s, std::string_view at) {
    std::vector<std::string> out;
    for (size_t i = 0; i <= s.size();) {
        const size_t e = std::min(s.find_first_of(at, i), s.size());
        out.emplace_back(s.substr(i, e - i));
        i = e + 1;
    }
    return out;
}

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

// The numbers of a version, as far as it is numbers ("3.12.0rc1": 3 12 0).
std::vector<int> release(std::string_view v) {
    std::vector<int> out;
    for (size_t i = 0; i < v.size() && std::isdigit(static_cast<unsigned char>(v[i]));) {
        int n = 0;
        for (; i < v.size() && std::isdigit(static_cast<unsigned char>(v[i])); ++i) n = std::min(n, 100'000'000) * 10 + (v[i] - '0');
        out.push_back(n);
        if (i < v.size() && v[i] == '.') ++i;
        else break;
    }
    return out;
}

// -1, 0 or 1, the shorter one's missing numbers taken as 0.
int compare(const std::vector<int>& a, const std::vector<int>& b) {
    for (size_t i = 0; i < std::max(a.size(), b.size()); ++i) {
        const int x = i < a.size() ? a[i] : 0, y = i < b.size() ? b[i] : 0;
        if (x != y) return x < y ? -1 : 1;
    }
    return 0;
}

std::string major_minor(const std::string& version) {
    const std::vector<int> v = release(version);
    return v.empty() ? version : std::to_string(v[0]) + (v.size() > 1 ? "." + std::to_string(v[1]) : "");
}

// The interpreters, as a wheel's tag shortens them.
struct Impl {
    std::string_view tag, name, shown;
};
constexpr Impl kImpls[] = {{"cp", "cpython", "CPython"}, {"pp", "pypy", "PyPy"}, {"graalpy", "graalpy", "GraalPy"}, {"py", "", "Python"}};

const Impl* impl_of(std::string_view tag) {
    for (const Impl& i : kImpls)
        if (tag.size() > i.tag.size() && tag.starts_with(i.tag) && std::isdigit(static_cast<unsigned char>(tag[i.tag.size()]))) return &i;
    return nullptr;
}

std::string impl_shown(const std::string& name) {
    for (const Impl& i : kImpls)
        if (i.name == name) return std::string(i.shown);
    return name;
}

// "cp312": 3 and 12; "py3": 3 and -1. (The major is one digit, but for
// GraalPy's own version, which is not Python's.)
std::pair<int, int> tag_version(std::string_view digits) {
    if (digits.empty()) return {0, -1};
    int minor = -1;
    for (const char c : digits.substr(1)) {
        if (!std::isdigit(static_cast<unsigned char>(c))) break;
        minor = std::min(std::max(minor, 0), 10'000) * 10 + (c - '0');
    }
    return {digits[0] - '0', minor};
}

std::string python_shown(std::string_view tag) {
    const Impl* i = impl_of(tag);
    if (!i) return std::string(tag);
    const auto [major, minor] = tag_version(tag.substr(i->tag.size()));
    return std::string(i->shown) + " " + std::to_string(major) + (minor < 0 ? "" : "." + std::to_string(minor));
}

// A platform tag taken apart: its system, the least version of that system
// (or of its C library), its processor.
struct Platform {
    std::string system, arch;  // "linux", "musl", "macos", "windows", or the whole tag
    std::vector<int> least;
};

Platform platform_of(std::string_view tag) {
    Platform p;
    auto versioned = [&](std::string_view rest) {  // "2_17_x86_64"
        for (int i = 0; i < 2; ++i) {
            const size_t us = rest.find('_');
            if (us == std::string_view::npos || us == 0 || !std::ranges::all_of(rest.substr(0, us), [](char c) { return c >= '0' && c <= '9'; })) break;
            p.least.push_back(std::atoi(std::string(rest.substr(0, us)).c_str()));
            rest.remove_prefix(us + 1);
        }
        p.arch = std::string(rest);
    };
    struct Named {
        std::string_view tag;
        int major, minor;
    };
    constexpr Named kOld[] = {{"manylinux1_", 2, 5}, {"manylinux2010_", 2, 12}, {"manylinux2014_", 2, 17}};
    for (const Named& n : kOld)
        if (tag.starts_with(n.tag)) return p.system = "linux", p.least = {n.major, n.minor}, p.arch = std::string(tag.substr(n.tag.size())), p;
    if (tag.starts_with("manylinux_")) return p.system = "linux", versioned(tag.substr(10)), p;
    if (tag.starts_with("musllinux_")) return p.system = "musl", versioned(tag.substr(10)), p;
    if (tag.starts_with("linux_")) return p.system = "any linux", p.arch = std::string(tag.substr(6)), p;
    if (tag.starts_with("macosx_")) return p.system = "macos", versioned(tag.substr(7)), p;
    if (tag == "win32") return p.system = "windows", p.arch = "x86", p;
    if (tag.starts_with("win_")) return p.system = "windows", p.arch = std::string(tag.substr(4)), p;
    return p.system = std::string(tag), p;
}

std::string system_shown(const Platform& p) {
    const std::string name = p.system == "linux" || p.system == "any linux" ? "Linux" : p.system == "musl" ? "Linux with musl" : p.system == "macos" ? "macOS" : p.system == "windows" ? "Windows" : p.system;
    return name + (p.arch.empty() ? "" : " on " + p.arch);
}

// This Python's own system, from "linux-x86_64", "macosx-11.0-arm64", "win-amd64".
Platform own_platform(const PyEnvPython& py) {
    std::string tag = py.platform;
    for (char& c : tag)
        if (c == '-' || c == '.') c = '_';
    Platform p = platform_of(tag);
    if (p.system == "any linux") {
        p.system = py.libc.starts_with("musl") ? "musl" : "linux";
        if (py.libc.starts_with("glibc ")) p.least = release(std::string_view(py.libc).substr(6));
    } else if (p.system == "macos") {
        if (!py.macos.starts_with("10.16")) p.least = release(py.macos);  // (10.16: any from 11 on, said to a program built for older ones)
        if (!py.machine.empty()) p.arch = py.machine;  // (universal2: as it runs)
    }
    return p;
}

bool system_fits(const Platform& want, const Platform& own, std::string* why) {
    const bool any_linux = want.system == "any linux" && (own.system == "linux" || own.system == "musl");
    if (want.system != own.system && !any_linux) return *why = "is built for " + system_shown(want), false;
    // (macOS's tags for more than one processor.)
    constexpr std::pair<std::string_view, std::string_view> kBoth[] = {{"universal2", "arm64 x86_64"}, {"intel", "x86_64 i386"}, {"universal", "x86_64 i386 ppc ppc64"}, {"fat64", "x86_64 ppc64"}};
    bool arch = want.arch == own.arch;
    for (const auto& [name, each] : kBoth) arch = arch || (want.system == "macos" && want.arch == name && std::ranges::contains(split(each, " "), own.arch));
    if (!arch) return *why = "is built for " + system_shown(want), false;
    if (!want.least.empty() && !own.least.empty() && compare(want.least, own.least) > 0) {
        std::string v;
        for (const int n : want.least) v += (v.empty() ? "" : ".") + std::to_string(n);
        return *why = "needs " + std::string(want.system == "macos" ? "macOS " : want.system == "musl" ? "musl " : "glibc ") + v + " or later", false;
    }
    return true;
}

bool one_tag_fits(std::string_view python, std::string_view abi, std::string_view platform, const PyEnvPython& py, std::string* why) {
    const std::vector<int> v = release(py.version);
    const int major = v.empty() ? 0 : v[0], minor = v.size() > 1 ? v[1] : 0;
    const Impl* i = impl_of(python);
    const std::string for_python = "is built for " + python_shown(python);
    if (i && i->name.empty()) {  // (pure Python's: "py3", "py39", this version or an older one of the same major)
        const auto [m, n] = tag_version(python.substr(i->tag.size()));
        if (m != major || n > minor) return *why = for_python, false;
    } else if (!i || i->name != py.impl) {
        return *why = for_python, false;
    } else if (i->name != "graalpy") {  // (GraalPy's tag has its own version, not Python's)
        const auto [m, n] = tag_version(python.substr(i->tag.size()));
        const bool stable = abi == "abi3";  // (built once for this version and those after it)
        if (m != major || (stable ? n > minor : n != minor)) return *why = for_python, false;
        if (i->name == "cpython") {
            const bool threaded = abi.ends_with('t') && abi != "none";
            if (stable && py.threaded) return *why = "is built for the stable ABI, which a free-threaded Python does not have", false;
            if (!stable && abi != "none" && threaded != py.threaded) return *why = for_python + (threaded ? ", free-threaded" : " with the GIL, not free-threaded"), false;
        }
    }
    return platform == "any" || system_fits(platform_of(platform), own_platform(py), why);
}

std::string escaped(std::string_view s) {
    std::string t;
    for (const char c : s) {
        if (std::string_view("\\`*_[]<>|#").contains(c)) t += '\\';
        t += c;
    }
    return t;
}

// The folder a path is in, and its last part.
std::string folder_of(const std::string& p) { return p.substr(0, p.rfind('/') == std::string::npos ? 0 : p.rfind('/')); }

bool inside(const std::string& path, const std::string& dir) { return path == dir || (path.starts_with(dir) && path.size() > dir.size() && path[dir.size()] == '/'); }

std::string shown(const std::string& path, const std::string& root) {
    return path == root ? std::string("the project's folder") : inside(path, root) ? path.substr(root.size() + 1) : path;
}

struct Dist {
    std::string name, version, needs, site, meta, source, source_name;
    std::vector<std::string> tags, unloadable, tops;
    std::vector<std::pair<std::string, std::string>> foreign;
    u32 tag_line = 1;
    bool editable = false, source_exists = false;
};

struct Module {
    std::string name, file, owner;
};
struct Place {
    std::string kind, dir;
    std::vector<Module> names;
};

struct Judge {
    const std::string& root;
    PyEnvReport& r;
    std::vector<Dist> dists;
    std::vector<Place> places;
    std::map<std::string, std::string> projects;  // the open project's own, by name (normal_name): the folder

    std::string python() const { return sh_word(r.python.exe); }
    std::string reinstall(const Dist& d) const {
        if (r.python.uv_project) return "uv sync --reinstall-package " + sh_word(d.name);
        const std::string what = sh_word(d.name + (d.version.empty() ? "" : "==" + d.version), "=");
        if (r.python.uv) return "uv pip install --python " + python() + " --reinstall " + what;
        return python() + " -m pip install --force-reinstall --no-cache-dir " + what;
    }
    std::string editable(const std::string& dir) const {
        return (r.python.uv ? "uv pip install --python " + python() : python() + " -m pip install") + " -e " + sh_word(dir);
    }
    void add(PyEnvFault f) { r.faults.push_back(std::move(f)); }

    void venvs(const json::Value& j);
    void builds();
    void hidden(const json::Value& shared);
    void editables(const json::Value& links);
};

void Judge::venvs(const json::Value& j) {
    for (const json::Value v : j["venvs"]) {
        if (v["works"].boolean()) continue;
        const std::string dir(v["dir"].str()), home(v["home"].str());
        add({.kind = PyEnvFault::kBroken,
             .severity = 1,
             .name = shown(dir, root),
             .message = "its Python is gone" + (home.empty() ? std::string() : " (it was made from the one in " + home + ")") + ": nothing runs in it, and another Python is used instead",
             .fix = r.python.uv_project ? "uv venv --clear " + sh_word(dir) + " && uv sync" : python() + " -m venv --clear " + sh_word(dir),
             .path = dir + "/pyvenv.cfg"});
    }
    for (const json::Value v : j["old_libs"]) {
        const i64 n = v["packages"].integer();
        const std::string dir(v["dir"].str()), was(v["python"].str());
        add({.kind = PyEnvFault::kBuild,
             .severity = 1,
             .name = shown(r.python.venv, root),
             .message = std::to_string(n) + (n == 1 ? " package is" : " packages are") + " installed for Python " + was + " (in " + shown(dir, root) + "), and its Python is now " + major_minor(r.python.version) + ", which does not look there",
             .fix = r.python.uv_project ? "uv venv --clear " + sh_word(r.python.venv) + " && uv sync" : "install the packages again, or make the environment again with Python " + was,
             .advice = !r.python.uv_project,
             .path = r.python.venv + "/pyvenv.cfg"});
    }
}

void Judge::builds() {
    const std::string own = impl_shown(r.python.impl) + " " + major_minor(r.python.version) + (r.python.threaded ? ", free-threaded," : "") + " for " + system_shown(own_platform(r.python));
    for (const Dist& d : dists) {
        PyEnvFault f{.kind = PyEnvFault::kBuild, .severity = 1, .name = d.name, .message = {}, .fix = reinstall(d), .path = d.meta + "/WHEEL", .line = std::max(d.tag_line, 1u)};
        std::string why;
        bool fits = d.tags.empty();
        for (const std::string& t : d.tags) {
            std::string w;
            fits = fits || pyenv_tag_fits(t, r.python, &w);
            if (why.empty()) why = w + " (" + t + ")";
        }
        const std::string who = d.name + (d.version.empty() ? "" : " " + d.version) + " ";
        if (!fits) {
            f.message = who + why + "; this is " + own;
        } else if (!d.unloadable.empty()) {
            const size_t n = d.unloadable.size();
            f.message = who + "has " + (n == 1 ? "a compiled module" : std::to_string(n) + " compiled modules") + " this Python cannot load (" + d.unloadable.front() + (n > 1 ? ", \xE2\x80\xA6" : "") + "); this is " + own;
            f.path = d.site + "/" + d.unloadable.front();
        } else if (!d.foreign.empty()) {
            std::string mine;
            for (const std::string& b : r.python.built_for) mine += (mine.empty() ? "" : ", ") + b;
            f.message = who + "has a library for another machine (" + d.foreign.front().first + " is " + d.foreign.front().second + "); this Python is " + mine;
            f.path = d.site + "/" + d.foreign.front().first;
        } else if (!pyenv_version_allowed(d.needs, r.python.version)) {
            f.message = who + "says it is for Python " + d.needs + "; this is " + r.python.version;
            f.severity = 2, f.path = d.meta + "/METADATA", f.line = 1;
        } else {
            continue;
        }
        add(std::move(f));
    }
}

void Judge::hidden(const json::Value& shared) {
    // (Names every project has one of, which no one means to import from elsewhere.)
    static const std::set<std::string, std::less<>> kUsual = {"test", "tests", "setup", "conftest", "docs", "doc", "examples", "example", "benchmarks", "sitecustomize", "usercustomize", "__main__", "__init__"};
    std::map<std::string, const Dist*> by_name;
    for (const Dist& d : dists) by_name.try_emplace(d.name, &d);
    auto ours = [&](const std::string& owner) {  // (a package installed from this project)
        const auto it = by_name.find(owner);
        return projects.contains(normal_name(owner)) || (it != by_name.end() && !it->second->source.empty() && inside(it->second->source, root));
    };
    // The project's folders are each first on the path in turn (the one a script is in); the rest are all on it, in order.
    struct First {
        const Place* place;
        const Module* module;
    };
    std::map<std::string, First, std::less<>> first;
    std::map<std::pair<const Place*, const Place*>, std::vector<std::string>> twice;
    auto meet = [&](const Place& p, const Module& m, const Place& later, const Module& hid) {
        PyEnvFault f{.kind = PyEnvFault::kHidden, .severity = 2, .name = m.name, .message = {}, .fix = {}, .advice = true, .path = p.dir + "/" + m.file};
        const bool project = p.kind == "project" || p.kind == "path";
        const std::string mine = shown(f.path, root);
        if (project && (kUsual.contains(m.name) || (later.kind == "site" && ours(hid.owner)))) return;
        if (project) {
            f.message = mine + " hides " + (later.kind == "stdlib" ? "Python's own " + m.name : m.name + (hid.owner.empty() ? " in " + later.dir : " of the package " + hid.owner)) + ": " +
                        (p.kind == "path" ? "PYTHONPATH has its folder, so import " + m.name + " takes it everywhere, in the packages too" :
                                            "import " + m.name + " in a program run from " + (p.dir == root ? shown(p.dir, root) : shown(p.dir, root) + "/") + " takes it, in the packages it uses too");
            f.severity = later.kind == "stdlib" ? 1 : 2;
            f.fix = "rename " + mine;
        } else if (p.kind == "stdlib") {
            if (kUsual.contains(m.name) || hid.owner.empty()) return;
            f.message = m.name + " of the package " + hid.owner + " is never imported: Python's own " + m.name + " comes first";
            f.path = later.dir + "/" + hid.file, f.severity = 3;
            f.fix = "uninstall " + hid.owner + ": Python " + major_minor(r.python.version) + " has it";
        } else {
            if (kUsual.contains(m.name)) return;
            twice[{&p, &later}].push_back(m.name);  // (an environment over the system's packages: said once)
            return;
        }
        add(std::move(f));
    };
    for (const Place& p : places) {
        if (p.kind == "project") continue;
        for (const Module& m : p.names) {
            const auto [it, fresh] = first.try_emplace(m.name, First{&p, &m});
            if (!fresh) meet(*it->second.place, *it->second.module, p, m);
        }
    }
    for (const Place& p : places)
        if (p.kind == "project")
            for (const Module& m : p.names)
                if (const auto it = first.find(m.name); it != first.end()) meet(p, m, *it->second.place, *it->second.module);
    for (const auto& [pair, names] : twice) {
        std::string some;
        for (size_t i = 0; i < std::min<size_t>(names.size(), 6); ++i) some += (i ? ", " : "") + names[i];
        if (names.size() > 6) some += " and " + std::to_string(names.size() - 6) + " more";
        add({.kind = PyEnvFault::kHidden,
             .severity = 3,
             .name = some,
             .message = some + " in " + pair.first->dir + (names.size() == 1 ? " hides the one in " : " hide those in ") + pair.second->dir,
             .fix = {},
             .path = {}});
    }
    for (const json::Value s : shared) {
        std::string names, last;
        for (const json::Value d : s["dists"]) {
            if (!last.empty()) names += (names.empty() ? "" : ", ") + last;
            last = std::string(d.str());
        }
        const std::string file(s["file"].str());
        const i64 n = s["count"].integer();
        add({.kind = PyEnvFault::kHidden,
             .severity = 2,
             .name = file.substr(0, file.find('/')),
             .message = names + " and " + last + " both install " + file + (n > 1 ? " and " + std::to_string(n - 1) + (n == 2 ? " other file" : " other files") : "") + ", each its own: the one installed last wrote over the other's",
             .fix = "keep one of them: uninstall both, then install that one again",
             .advice = true,
             .path = std::string(s["site"].str()) + "/" + file});
    }
}

void Judge::editables(const json::Value& links) {
    std::map<std::string, const Dist*> by_name;
    for (const Dist& d : dists) by_name.try_emplace(normal_name(d.name), &d);
    std::set<std::string> said;  // (one fault for a package: the first found)
    auto right_place = [&](const std::string& name) {
        const auto it = projects.find(normal_name(name));
        return it == projects.end() ? std::string() : it->second;
    };
    auto fault = [&](const std::string& name, std::string message, const std::string& now, const std::string& file, u32 line) {
        if (!said.insert(normal_name(name)).second) return;
        const std::string here = right_place(name);
        const std::string to = !here.empty() ? here : now;
        add({.kind = PyEnvFault::kEditable,
             .severity = 1,
             .name = name,
             .message = std::move(message),
             .fix = to.empty() ? "install it again from where its source is now (-e FOLDER), or uninstall it" : r.python.uv_project && !here.empty() ? "uv sync --reinstall-package " + sh_word(name) : editable(to),
             .advice = to.empty(),
             .path = file,
             .line = std::max(line, 1u)});
    };
    for (const Dist& d : dists) {
        if (!d.editable || d.source.empty()) continue;
        ++r.editable;
        const std::string file = d.meta + "/direct_url.json", here = right_place(d.name);
        if (!d.source_exists) fault(d.name, d.name + " is installed from " + d.source + ", which is not there any more", {}, file, 1);
        else if (!here.empty() && here != d.source) fault(d.name, d.name + " is installed from " + d.source + ", not from " + (here == root ? "this project" : shown(here, root) + " in this project") + ": edits here do not reach the programs that import it", {}, file, 1);
        else if (!d.source_name.empty() && normal_name(d.source_name) != normal_name(d.name)) fault(d.name, d.name + " is installed from " + d.source + ", which is now the project " + d.source_name, {}, file, 1);
    }
    for (const json::Value l : links) {
        const std::string owner(l["owner"].str()), file(l["file"].str()), path(l["path"].str());
        const auto it = by_name.find(normal_name(owner));
        const Dist* d = it == by_name.end() ? nullptr : it->second;
        const u32 line = static_cast<u32>(l["line"].integer(1));
        const std::string name = d ? d->name : owner, from = d && d->editable && d->source_exists ? d->source : std::string();
        const std::string base = file.substr(file.rfind('/') + 1);
        if (!l["exists"].boolean()) fault(name, name + "'s modules are looked for in " + path + " (" + base + "), which is not there", from, file, line);
        else if (!from.empty() && !inside(path, from)) fault(name, name + " says it is installed from " + from + ", but its modules are taken from " + path + " (" + base + ")", from, file, line);
        else if (const std::string here = right_place(name); from.empty() && !here.empty() && !inside(path, here) && !inside(path, folder_of(file)))
            fault(name, name + "'s modules are taken from " + path + " (" + base + "), not from " + (here == root ? "this project" : shown(here, root) + " in this project"), {}, file, line);
    }
}

std::vector<std::string> strings(const json::Value& a) {
    std::vector<std::string> out;
    for (const json::Value v : a) out.emplace_back(v.str());
    return out;
}

}  // namespace

bool pyenv_tag_fits(std::string_view tag, const PyEnvPython& py, std::string* why) {
    // (The last two dashes part it: "cp312-cp312-win_amd64".)
    const size_t b = tag.rfind('-'), a = b == std::string_view::npos || b == 0 ? b : tag.rfind('-', b - 1);
    if (a == std::string_view::npos || b == a) return true;  // (not a tag: nothing said against it)
    std::string first;
    for (const std::string& p : split(tag.substr(0, a), "."))
        for (const std::string& abi : split(tag.substr(a + 1, b - a - 1), "."))
            for (const std::string& platform : split(tag.substr(b + 1), ".")) {
                std::string w;
                if (one_tag_fits(p, abi, platform, py, &w)) return true;
                if (first.empty()) first = w;
            }
    if (why) *why = first;
    return false;
}

bool pyenv_version_allowed(std::string_view needs, std::string_view version) {
    const std::vector<int> have = release(version);
    if (have.empty()) return true;
    for (const std::string& part : split(needs, ",")) {
        const std::string_view s = trimmed(part);
        const size_t n = std::min(s.find_first_not_of("<>=!~"), s.size());
        const std::string_view op = s.substr(0, n);
        std::string_view v = trimmed(s.substr(n));
        const bool any = v.ends_with(".*");
        if (any) v.remove_suffix(2);
        const std::vector<int> want = release(v);
        if (op.empty() || want.empty()) continue;  // (not one it knows: nothing said against it)
        const bool starts = have.size() >= want.size() && std::equal(want.begin(), want.end(), have.begin());
        const int c = compare(have, want);
        bool ok = true;
        if (op == ">=") ok = c >= 0;
        else if (op == "<=") ok = c <= 0;
        else if (op == ">") ok = c > 0;
        else if (op == "<") ok = c < 0;
        else if (op == "==" || op == "===") ok = any ? starts : c == 0;
        else if (op == "!=") ok = any ? !starts : c != 0;
        else if (op == "~=") ok = c >= 0 && want.size() > 1 && have.size() >= want.size() - 1 && std::equal(want.begin(), want.end() - 1, have.begin());
        if (!ok) return false;
    }
    return true;
}

bool pyenv_read(std::string_view printed, const std::string& root, PyEnvReport* out, std::string* why) {
    constexpr std::string_view kMark = "\nblit-environment ";
    const size_t at = printed.rfind(kMark);  // (after whatever a .pth file or a sitecustomize said)
    json::Doc doc;
    if (at == std::string_view::npos || !doc.parse(std::string(printed.substr(at + kMark.size())))) return *why = "it did not say what is in it", false;
    const json::Value j = doc.root(), p = j["python"];
    *out = {};
    auto str = [](const json::Value& v, std::string_view key) { return std::string(v[key].str()); };
    out->python = {.exe = str(p, "exe"), .version = str(p, "version"), .impl = str(p, "impl"), .platform = str(p, "platform"), .machine = str(p, "machine"), .libc = str(p, "libc"), .macos = str(p, "macos"),
                   .venv = str(p, "venv"), .threaded = p["threaded"].boolean(), .uv = p["uv"].boolean(), .uv_project = p["uv_project"].boolean(), .built_for = strings(p["built_for"])};
    Judge judge{root, *out, {}, {}, {}};
    for (const json::Value d : j["dists"]) {
        Dist x{.name = str(d, "name"), .version = str(d, "version"), .needs = str(d, "requires"), .site = str(d, "site"), .meta = str(d, "meta"), .source = str(d, "source"), .source_name = str(d, "source_name"),
               .tags = strings(d["tags"]), .unloadable = strings(d["unloadable"]), .tops = strings(d["tops"]), .foreign = {}, .tag_line = static_cast<u32>(d["tag_line"].integer(1)),
               .editable = d["editable"].boolean(), .source_exists = d["source_exists"].boolean()};
        for (const json::Value f : d["foreign"]) x.foreign.emplace_back(f.at(0).str(), f.at(1).str());
        judge.dists.push_back(std::move(x));
    }
    for (const json::Value v : j["places"]) {
        Place x{str(v, "kind"), str(v, "dir"), {}};
        for (const json::Value n : v["names"]) x.names.push_back({std::string(n.at(0).str()), std::string(n.at(1).str()), std::string(n.at(2).str())});
        judge.places.push_back(std::move(x));
    }
    for (const json::Value v : j["projects"]) judge.projects.try_emplace(normal_name(str(v, "name")), str(v, "dir"));
    out->packages = judge.dists.size();
    judge.venvs(j);
    judge.builds();
    judge.editables(j["links"]);
    judge.hidden(j["shared"]);
    std::ranges::stable_sort(out->faults, [](const PyEnvFault& a, const PyEnvFault& b) { return a.severity < b.severity; });
    return true;
}

std::string pyenv_markdown(const PyEnvReport& r, const std::string& root, const std::string& prefix) {
    const PyEnvPython& py = r.python;
    std::string md = "# Python environment\n\n" + impl_shown(py.impl) + " " + py.version + (py.threaded ? " (free-threaded)" : "") + ", " + system_shown(own_platform(py)) + ": `" + py.exe + "`\n\n" +
                     std::to_string(r.packages) + (r.packages == 1 ? " package" : " packages") + " installed" + (r.editable ? ", " + std::to_string(r.editable) + " of them editable" : "") + ".\n\n";
    if (r.faults.empty()) return md + "Nothing wrong found: every package is built for this Python, no module hides another, and each editable install points at its source.\n";
    constexpr std::pair<PyEnvFault::Kind, std::string_view> kParts[] = {{PyEnvFault::kBroken, "Virtual environments that do not work"},
                                                                       {PyEnvFault::kBuild, "Built for another Python or system"},
                                                                       {PyEnvFault::kEditable, "Editable installs that point at the wrong place"},
                                                                       {PyEnvFault::kHidden, "Modules that hide others"}};
    for (const auto& [kind, title] : kParts) {
        bool headed = false;
        for (const PyEnvFault& f : r.faults) {
            if (f.kind != kind) continue;
            if (!headed) md += "## " + std::string(title) + "\n\n", headed = true;
            // (What names itself first is not named twice.)
            const bool named = f.message.starts_with(f.name + " ");
            md += "- **" + escaped(f.name) + (named ? "**" + escaped(std::string_view(f.message).substr(f.name.size())) : "**: " + escaped(f.message)) + ".";
            if (!f.path.empty()) md += " [" + escaped(shown(f.path, root)) + "](<" + prefix + f.path + "#L" + std::to_string(f.line) + ">)";
            md += "\n";
            if (!f.fix.empty()) md += f.advice ? "  To put it right: " + escaped(f.fix) + ".\n" : "\n  ```sh\n  " + f.fix + "\n  ```\n";
        }
        if (headed) md += "\n";
    }
    return md;
}

const char* pyenv_script() {
    return R"PY(import ast, csv, json, os, platform, re, site, struct, sys, sysconfig
from importlib import machinery
from urllib.parse import urlparse
from urllib.request import url2pathname

root = os.path.abspath(sys.argv[1])
front = os.path.abspath(sys.argv[2]) if len(sys.argv) > 2 and sys.argv[2] else ""
MACHINES = {3: "i686", 21: "ppc64le", 22: "s390x", 40: "armv7l", 62: "x86_64", 183: "aarch64", 243: "riscv64", 258: "loongarch64"}
CPUS = {7: "i386", 0x01000007: "x86_64", 0x0100000C: "arm64"}
COFF = {0x14C: "x86", 0x8664: "AMD64", 0xAA64: "ARM64"}
SKIP = {"node_modules", "__pycache__", "site-packages", "dist-packages", "build", "dist"}


def text(path, most=1 << 20):
    try:
        with open(path, "rb") as f:
            return f.read(most).decode("utf-8", "replace")
    except OSError:
        return ""


def listing(path):
    try:
        return sorted(os.listdir(path))
    except OSError:
        return []


def real(path):
    return os.path.normcase(os.path.realpath(path))


def under(path, top):
    return path == top or path.startswith(top.rstrip(os.sep) + os.sep)


def canon(path):  # a path as the project's folder names it, else without links: two names of one place are one
    p, top = os.path.realpath(path), os.path.realpath(root)
    return os.path.normpath(os.path.join(root, os.path.relpath(p, top))) if under(p, top) else p


def built_for(path):  # what a library or a program was compiled for: ["ELF x86_64"], a universal one's each
    try:
        with open(path, "rb") as f:
            h = f.read(4096)
            if h[:4] == b"\x7fELF":
                n = struct.unpack("<H" if h[5] == 1 else ">H", h[18:20])[0]
                return ["ELF " + MACHINES.get(n, "machine %d" % n)]
            if h[:4] in (b"\xcf\xfa\xed\xfe", b"\xce\xfa\xed\xfe"):
                n = struct.unpack("<I", h[4:8])[0]
                return ["Mach-O " + CPUS.get(n, "cpu %d" % n)]
            if h[:4] == b"\xca\xfe\xba\xbe":
                count = min(struct.unpack(">I", h[4:8])[0], 16)
                kinds = [struct.unpack(">I", h[8 + 20 * i:12 + 20 * i])[0] for i in range(count)]
                return ["Mach-O " + CPUS.get(n, "cpu %d" % n) for n in kinds]
            if h[:2] == b"MZ":
                f.seek(struct.unpack("<I", h[60:64])[0] + 4)
                n = struct.unpack("<H", f.read(2))[0]
                return ["PE " + COFF.get(n, "machine %d" % n)]
    except (OSError, struct.error, IndexError):
        pass
    return []


SUFFIXES = machinery.EXTENSION_SUFFIXES
own = built_for(os.path.realpath(sys.executable))
if len(own) > 1:  # (a universal Python runs as this machine's)
    own = [a for a in own if a.split(" ", 1)[1] == platform.machine()] or own


def module_of(name):  # the module a file in a folder on the path is, "" for none
    for s in SUFFIXES + [".py", ".pyc"]:
        if name.endswith(s):
            name = name[:-len(s)]
            return name if name.isidentifier() else ""
    return ""


def modules_in(folder):
    out = {}
    for n in listing(folder):
        full = os.path.join(folder, n)
        if n.isidentifier() and os.path.isdir(full):
            if any(os.path.isfile(os.path.join(full, "__init__" + s)) for s in SUFFIXES + [".py"]):
                out[n] = n + "/__init__.py"
        elif module_of(n) and module_of(n) not in out:
            out[module_of(n)] = n
    return out


def stated_name(folder):  # the name the project in a folder gives itself
    for name, tables in (("pyproject.toml", ("[project]", "[tool.poetry]")), ("setup.cfg", ("[metadata]",))):
        table = ""
        for l in text(os.path.join(folder, name)).splitlines():
            if l.startswith("["):
                table = l.split("#")[0].strip()
            m = re.match(r"name\s*=\s*[\"']?([\w.-]+)", l) if table in tables else None
            if m:
                return m.group(1)
    m = re.search(r"\bname\s*=\s*[\"']([\w.-]+)", text(os.path.join(folder, "setup.py")))
    return m.group(1) if m else ""


def file_url(url):
    if not url.startswith("file://"):
        return ""
    return os.path.normpath(url2pathname(urlparse(url).path))


# This Python.
cfg = {}
for l in text(os.path.join(sys.prefix, "pyvenv.cfg")).splitlines():
    k, eq, v = l.partition("=")
    if eq:
        cfg[k.strip().lower()] = v.strip()
libc = ""
try:
    libc = os.confstr("CS_GNU_LIBC_VERSION") or ""
except (AttributeError, OSError, ValueError):
    pass
if not libc and sys.platform.startswith("linux") and "musl" in str(sysconfig.get_config_var("SOABI")) + str(sysconfig.get_config_var("HOST_GNU_TYPE")):
    libc = "musl"
in_venv = sys.prefix != sys.base_prefix
out = {"python": {"exe": sys.executable, "version": platform.python_version(), "impl": sys.implementation.name, "platform": sysconfig.get_platform(),
                  "machine": platform.machine(), "libc": libc, "macos": platform.mac_ver()[0], "threaded": bool(sysconfig.get_config_var("Py_GIL_DISABLED")),
                  "venv": sys.prefix if in_venv else "", "uv": "uv" in cfg, "uv_project": os.path.exists(os.path.join(root, "uv.lock")), "built_for": own},
       "venvs": [], "old_libs": [], "dists": [], "links": [], "shared": [], "places": [], "projects": []}

# The project's virtual environments whose Python is gone, and packages left in another version's folder.
for v in (".venv", "venv"):
    d = os.path.join(root, v)
    if os.path.isfile(os.path.join(d, "pyvenv.cfg")):
        exe = [os.path.join(d, p) for p in ("bin/python", "Scripts/python.exe")]
        home = re.search(r"^home\s*=\s*(.+?)\s*$", text(os.path.join(d, "pyvenv.cfg")), re.M)
        out["venvs"].append({"dir": d, "home": home.group(1) if home else "", "works": any(os.path.exists(p) for p in exe)})
if in_venv:
    for n in listing(os.path.join(sys.prefix, "lib")):
        sp = os.path.join(sys.prefix, "lib", n, "site-packages")
        count = sum(x.endswith(".dist-info") for x in listing(sp))
        if n.startswith("python") and count and sp not in sys.path:
            out["old_libs"].append({"dir": sp, "python": n[6:], "packages": count})

# Where modules come from, in the order they are looked for (the user's own folder, which -I leaves out, put back).
sites = []
for p in sys.path:
    if os.path.basename(p) in ("site-packages", "dist-packages") and os.path.isdir(p) and p not in sites:
        sites.append(p)
user = site.getusersitepackages()
if os.path.isdir(user) and user not in sites and not os.environ.get("PYTHONNOUSERSITE") and (not in_venv or cfg.get("include-system-site-packages", "").lower() == "true"):
    sites.insert(sum(under(p, sys.prefix) for p in sites) if in_venv else 0, user)

# The installed distributions: their metadata, their files, their links to sources.
tops = {}
recorded = {}
for sp in sites:
    names = listing(sp)
    pth_owner = {}
    for n in names:
        if not n.endswith((".dist-info", ".egg-info")):
            continue
        meta = os.path.join(sp, n)
        head = text(os.path.join(meta, "METADATA") if n.endswith(".dist-info") else os.path.join(meta, "PKG-INFO") if os.path.isdir(meta) else meta).split("\n\n", 1)[0]
        field = lambda k: (re.search(r"^%s:\s*(.+?)\s*$" % k, head, re.M) or [None, ""])[1]
        d = {"name": field("Name") or n.split("-")[0], "version": field("Version"), "requires": field("Requires-Python"), "site": sp, "meta": meta, "tags": [], "tag_line": 0,
             "unloadable": [], "foreign": [], "editable": False, "source": "", "source_exists": False, "source_name": "", "tops": []}
        for i, l in enumerate(text(os.path.join(meta, "WHEEL")).splitlines(), 1):
            if l.startswith("Tag:"):
                d["tags"].append(l[4:].strip())
                d["tag_line"] = d["tag_line"] or i
        try:
            url = json.loads(text(os.path.join(meta, "direct_url.json")) or "{}")
        except ValueError:
            url = {}
        d["source"] = file_url(url.get("url", ""))
        d["source"] = canon(d["source"]) if d["source"] else ""
        d["editable"] = bool(url.get("dir_info", {}).get("editable"))
        if d["source"]:
            d["source_exists"] = os.path.exists(d["source"])
            d["source_name"] = stated_name(d["source"]) if os.path.isdir(d["source"]) else ""
        files = [(r[0].replace("\\", "/"), r[1] if len(r) > 1 else "") for r in csv.reader(text(os.path.join(meta, "RECORD"), 1 << 26).splitlines()) if r]
        have = {f for f, _ in files}
        seen = set()
        for f, h in files:
            if f.startswith(("../", "/")) or f.split("/")[0].endswith((".dist-info", ".data")) or "__pycache__" in f:
                continue
            base = f.rsplit("/", 1)[-1]
            if "/" not in f:
                if base.endswith(".pth") or base.startswith("__editable__"):
                    pth_owner[base] = d["name"]
                    continue
                if module_of(base):
                    seen.add(module_of(base))
            elif f.split("/")[1].startswith("__init__."):
                seen.add(f.split("/")[0])
            m = re.match(r"(.+?)(\.(?:cpython-|cp\d|pypy|graalpy|abi3)[^/]*\.(?:so|pyd))$", f)
            if m:
                if m.group(2) in SUFFIXES:
                    got = built_for(os.path.join(sp, f))
                    if got and own and not set(got) & set(own):
                        d["foreign"].append([f, ", ".join(got)])
                elif not any(m.group(1) + s in have for s in SUFFIXES + [".py"]):
                    d["unloadable"].append(f)
            if f.endswith((".py", ".so", ".pyd")):
                recorded.setdefault((sp, f), []).append((d["name"], h))
        d["tops"] = sorted(seen)
        for t in seen:
            tops.setdefault((sp, t), d["name"])
        out["dists"].append(d)
    for n in names:
        full = os.path.join(sp, n)
        owner = pth_owner.get(n, "")
        if not owner:
            m = re.match(r"(?:__editable__\.|_)?(.+?)(?:-\d[^/]*)?\.(?:pth|egg-link)$", n)
            owner = m.group(1) if m else n
        links = []
        if n.endswith(".pth") or n.endswith(".egg-link"):
            for i, l in enumerate(text(full).splitlines(), 1):
                l = l.strip()
                if l and not l.startswith("#") and not re.match(r"import[ \t]", l) and "\0" not in l:
                    links.append((i, l))
                    if n.endswith(".egg-link"):
                        break
        elif n.startswith("__editable__") and n.endswith("_finder.py"):  # (setuptools' for a layout no one folder has)
            owner = pth_owner.get(n) or re.sub(r"^__editable___|_\d\w*_finder\.py$", "", n)
            for i, l in enumerate(text(full).splitlines(), 1):
                m = re.match(r"MAPPING\b[^=]*=\s*(\{.*\})\s*$", l)
                if m:
                    try:
                        links += [(i, p) for p in ast.literal_eval(m.group(1)).values()]
                    except (ValueError, SyntaxError, AttributeError):
                        pass
        for i, l in links:
            p = os.path.normpath(os.path.join(sp, l))
            there = os.path.exists(p) or os.path.exists(p + ".py")
            out["links"].append({"owner": owner, "file": full, "line": i, "path": canon(p), "exists": there})

# One file, different in two distributions: the one installed last has it.
pairs = {}
for (sp, f), owners in sorted(recorded.items()):
    if len({h for _, h in owners}) < 2 or len({n for n, _ in owners}) < 2:
        continue
    if f.endswith("__init__.py") and re.search(r"extend_path|declare_namespace", text(os.path.join(sp, f), 8192)):
        continue  # (a namespace they share by design)
    p = pairs.setdefault((sp, tuple(sorted({n for n, _ in owners}))), {"site": sp, "file": f, "dists": sorted({n for n, _ in owners}), "count": 0})
    p["count"] += 1
out["shared"] = list(pairs.values())

# The project's folders a script or a test is run from: they come before everything on sys.path.
folders = []
left = 4000
for at, dirs, files in os.walk(root):
    left -= 1
    depth = 0 if at == root else os.path.relpath(at, root).count(os.sep) + 1
    dirs[:] = [] if depth >= 6 or left < 0 else sorted(d for d in dirs if not d.startswith(".") and d not in SKIP and not d.endswith(".egg-info") and not os.path.exists(os.path.join(at, d, "pyvenv.cfg")))
    if any(f in files for f in ("pyproject.toml", "setup.cfg", "setup.py")) and stated_name(at):
        out["projects"].append({"name": stated_name(at), "dir": at})
    py = [f for f in files if f.endswith(".py")]
    if "__init__.py" in files or not (py or depth == 0):
        continue
    if depth == 0 or at == front or os.path.basename(at) == "src" or any(f.startswith("test_") or f == "conftest.py" for f in py) or any("__main__" in text(os.path.join(at, f), 1 << 18) for f in py[:200]):
        folders.append(at)
if front and under(front, root) and front not in folders and any(f.endswith(".py") for f in listing(front)) and not os.path.exists(os.path.join(front, "__init__.py")):
    folders.append(front)


def place(kind, folder, names):
    out["places"].append({"kind": kind, "dir": folder, "names": [[n, f, tops.get((folder, n), "")] for n, f in sorted(names.items())]})


for f in folders:
    place("project", f, modules_in(f))
for p in os.environ.get("PYTHONPATH", "").split(os.pathsep):
    if p and os.path.isdir(p) and real(p) not in {real(f) for f in folders}:
        place("path", p, modules_in(p))
std = getattr(sys, "stdlib_module_names", None)
if std is None:
    std = set(modules_in(os.path.dirname(os.__file__))) | set(sys.builtin_module_names)
place("stdlib", "", {n: "" for n in std if not n.startswith("_")})
for sp in sites:
    place("site", sp, modules_in(sp))
print("\nblit-environment " + json.dumps(out))
)PY";
}

}  // namespace blit

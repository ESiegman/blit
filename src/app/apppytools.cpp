// The Python project's tools (its packages, its builds, a notebook's
// outputs kept out of commits), Valgrind's memcheck, and a commit its
// pre-commit hook stopped: commands of their own, each a tab or a
// terminal's run.
#include "apppytools.hpp"
#include "apppython.hpp"
#include "buildscan.hpp"
#include "doc.hpp"
#include "builds.hpp"
#include "git.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <map>
#include <memory>
#include <set>

#include <unistd.h>

#include "fsio.hpp"
#include "grid.hpp"
#include "json.hpp"
#include "build.hpp"
#include "remote.hpp"

namespace blit {

struct PyToolsFeature::PyTools {
    // A commit its pre-commit hook stopped: the hook's tab, the folder,
    // and the files the commit was of (staged again with the hook's fixes).
    u64 hook_doc = 0;
    std::string hook_root;
    std::vector<std::string> hook_files;
    u64 packages_doc = 0, wheel_doc = 0;  // (the packages' tab, the wheel's)
    u64 valgrind_problems = 0;            // (the Problems tab's group for Valgrind's errors)
    size_t valgrind_count = 0;
};
PyToolsFeature::PyTools& PyToolsFeature::pytools() {
    if (!pytools_) pytools_ = std::make_shared<PyTools>();
    return *pytools_;
}
namespace {

// A tab's text, coloured in runs (debug_tab_fill's: 3 the accent, 4
// quieter, 5 added, 6 an error's).
struct Runs {
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    void put(const std::string& s, u8 st) {
        off.push_back(static_cast<u32>(text.size())), style.push_back(st);
        text += s;
    }
};

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// A distribution's name as the lock files and pip compare them (PEP 503).
std::string normal_name(std::string s) {
    s = lower(std::move(s));
    for (char& c : s)
        if (c == '_' || c == '.') c = '-';
    return s;
}

// The versions a lock file pins, by name: uv.lock's and poetry.lock's
// [[package]] tables (name = "x", version = "1.2"), a requirements file's
// `name==1.2` lines.
std::map<std::string, std::string> lock_pins(std::string_view text, bool toml) {
    std::map<std::string, std::string> out;
    std::string name;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        std::string_view l = text.substr(at, nl - at);
        at = nl + 1;
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.remove_suffix(1);
        if (toml) {
            auto value = [&](std::string_view key) -> std::string {
                if (!l.starts_with(key)) return {};
                const size_t q = l.find('"'), e = q == std::string_view::npos ? q : l.find('"', q + 1);
                return e == std::string_view::npos ? std::string() : std::string(l.substr(q + 1, e - q - 1));
            };
            if (l == "[[package]]") name.clear();
            else if (std::string n = value("name = "); !n.empty()) name = normal_name(n);
            else if (std::string v = value("version = "); !v.empty() && !name.empty()) out[name] = v, name.clear();
            continue;
        }
        if (const size_t hash = l.find('#'); hash != std::string_view::npos) l = l.substr(0, hash);
        const size_t eq = l.find("==");
        if (eq == std::string_view::npos || l.starts_with('-')) continue;
        std::string n(l.substr(0, eq)), v(l.substr(eq + 2));
        if (const size_t br = n.find('['); br != std::string::npos) n.resize(br);
        while (!n.empty() && n.back() == ' ') n.pop_back();
        if (const size_t sc = v.find_first_of(" ;\\"); sc != std::string::npos) v.resize(sc);
        if (!n.empty() && !v.empty()) out[normal_name(n)] = v;
    }
    return out;
}

// What a module is installed as, where its name is not its distribution's.
std::string distribution_of(std::string module) {
    module = module.substr(0, module.find('.'));
    static const std::map<std::string, std::string> known = {
        {"cv2", "opencv-python"}, {"PIL", "pillow"}, {"sklearn", "scikit-learn"}, {"skimage", "scikit-image"}, {"yaml", "pyyaml"},
        {"bs4", "beautifulsoup4"}, {"dateutil", "python-dateutil"}, {"dotenv", "python-dotenv"}, {"jwt", "pyjwt"}, {"serial", "pyserial"},
        {"usb", "pyusb"}, {"Crypto", "pycryptodome"}, {"OpenGL", "pyopengl"}, {"attr", "attrs"}, {"google.protobuf", "protobuf"}, {"zmq", "pyzmq"},
        {"magic", "python-magic"}, {"docx", "python-docx"}, {"pptx", "python-pptx"}, {"fitz", "pymupdf"}, {"wx", "wxpython"}, {"gi", "pygobject"}};
    if (const auto it = known.find(module); it != known.end()) return it->second;
    std::string d = module;
    std::ranges::replace(d, '_', '-');
    return d;
}

// The folder whose Python a Python command is about: the file in front's
// subproject, else the working folder.
std::string python_dir(const std::string* root, const std::string& workdir, const std::string& front) {
    std::string dir = root ? *root : workdir;
    if (front.ends_with(".py") || front.ends_with(".pyi") || front.ends_with(".ipynb") || front.ends_with("pyproject.toml"))
        if (const std::string near = parent_of(is_remote(front) ? front : full_path(front)); near.starts_with(dir + "/")) dir = near;
    return dir;
}

// Valgrind's XML (--xml=yes): each error's kind, what it says, and its
// stack, as problems: at the stack's first frame in a file of the
// project's (else its first with a file), the rest of the stack its notes.
std::vector<BuildProblem> valgrind_problems(std::string_view xml, const std::string& root) {
    std::vector<BuildProblem> out;
    auto between = [](std::string_view s, std::string_view open, std::string_view close, size_t from = 0) -> std::string_view {
        const size_t a = s.find(open, from);
        if (a == std::string_view::npos) return {};
        const size_t b = s.find(close, a + open.size());
        return b == std::string_view::npos ? std::string_view{} : s.substr(a + open.size(), b - a - open.size());
    };
    auto unxml = [](std::string_view s) {
        std::string o;
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] != '&') {
                o += s[i];
                continue;
            }
            static constexpr std::pair<std::string_view, char> kEnt[] = {{"&lt;", '<'}, {"&gt;", '>'}, {"&amp;", '&'}, {"&quot;", '"'}, {"&apos;", '\''}};
            bool done = false;
            for (const auto& [e, c] : kEnt)
                if (s.substr(i, e.size()) == e) o += c, i += e.size() - 1, done = true;
            if (!done) o += '&';
        }
        return o;
    };
    for (size_t at = 0; (at = xml.find("<error>", at)) != std::string_view::npos;) {
        const size_t end = xml.find("</error>", at);
        if (end == std::string_view::npos) break;
        const std::string_view e = xml.substr(at, end - at);
        at = end;
        std::string what = unxml(between(e, "<what>", "</what>"));
        if (what.empty()) what = unxml(between(between(e, "<xwhat>", "</xwhat>"), "<text>", "</text>"));
        struct Frame {
            std::string path, fn;
            u32 line = 0;
        };
        std::vector<Frame> frames;
        const std::string_view stack = between(e, "<stack>", "</stack>");
        for (size_t f = 0; (f = stack.find("<frame>", f)) != std::string_view::npos;) {
            const size_t fe = stack.find("</frame>", f);
            const std::string_view fr = stack.substr(f, fe == std::string_view::npos ? std::string_view::npos : fe - f);
            f = fe == std::string_view::npos ? stack.size() : fe;
            Frame x;
            x.fn = unxml(between(fr, "<fn>", "</fn>"));
            const std::string dir = unxml(between(fr, "<dir>", "</dir>")), file = unxml(between(fr, "<file>", "</file>"));
            if (!file.empty()) x.path = dir.empty() || file.starts_with('/') ? file : dir + "/" + file;
            x.line = static_cast<u32>(std::atoi(std::string(between(fr, "<line>", "</line>")).c_str()));
            frames.push_back(std::move(x));
        }
        size_t at_frame = frames.size();
        for (size_t i = 0; i < frames.size() && at_frame == frames.size(); ++i)
            if (!frames[i].path.empty() && !root.empty() && frames[i].path.starts_with(root + "/")) at_frame = i;
        for (size_t i = 0; i < frames.size() && at_frame == frames.size(); ++i)
            if (!frames[i].path.empty()) at_frame = i;
        if (at_frame == frames.size()) continue;  // (no frame with a file: nowhere to put it)
        BuildProblem b;
        b.path = frames[at_frame].path;
        b.line = std::max(1u, frames[at_frame].line);
        b.severity = 1;
        b.message = what + (frames[at_frame].fn.empty() ? std::string() : " (in " + frames[at_frame].fn + ")");
        b.code = unxml(between(e, "<kind>", "</kind>"));
        for (const Frame& f : frames)
            if (!f.path.empty()) b.notes.push_back({f.path, std::max(1u, f.line), 0, (f.fn.empty() ? std::string("?") : f.fn)});
        out.push_back(std::move(b));
    }
    return out;
}

}  // namespace

// ---------------------------------------------------------------- packages

// "Show the Python packages": what the project's Python has installed
// (pip's list; uv's for a venv uv made without pip), beside what its lock
// file pins (uv.lock, poetry.lock, pylock, requirements*.txt), a package
// whose versions differ (or one installed and not locked, locked and not
// installed) marked; on a thread, in a tab.
void PyToolsFeature::py_packages() {
    const std::string dir = python_dir(workspace_.open_folder(), workspace_.default_workdir(), docs_.front_doc()->ed.path);
    const std::optional<PyFound> py = python_.python_known(dir);
    if (!py) {
        python_.python_when(dir, [this] { py_packages(); });
        return status_.notify("Looking for the project's Python\xE2\x80\xA6");
    }
    const std::string root = py->root, command = py->command, exe = py->exe;
    PyTools& t = pytools();
    Doc* d = panels_.view_open(&t.packages_doc, "Packages");
    panels_.view_fill(d->id, "Listing the packages of " + python_.python_named(command, root) + "\xE2\x80\xA6", {0}, {4}, 0, 0);
    const u64 doc = t.packages_doc;
    tasks_.remote_errand([this, doc, root, command, exe](std::stop_token) -> std::function<void()> {
        std::string out;
        const std::string cmd = command + " -m pip list --format=json --disable-pip-version-check 2>/dev/null || uv pip list --format=json --python " + sh_word(exe.empty() ? "python3" : exe) + " 2>&1";
        const bool ok = fs_run(root, cmd, &out, 60000);
        std::string locks;
        for (const char* f : {"uv.lock", "poetry.lock", "pylock.toml", "requirements.lock", "requirements.txt", "requirements-dev.txt"}) {
            std::string text;
            if (fs_run(root, std::string("cat ") + f + " 2>/dev/null", &text, 10000) && !text.empty()) {
                locks = std::string("\x1f") + f + "\x1f" + text;
                break;
            }
        }
        return [this, doc, root, out = out + locks, ok] { py_packages_fill(doc, root, out, ok); };
    });
}

void PyToolsFeature::py_packages_fill(u64 doc, const std::string& root, const std::string& said, bool ok) {
    Doc* d = docs_.find_doc(doc);
    if (!d) return;
    std::string list = said, lock_name, lock_text;
    if (const size_t a = said.find('\x1f'); a != std::string::npos) {
        const size_t b = said.find('\x1f', a + 1);
        list = said.substr(0, a);
        lock_name = said.substr(a + 1, b - a - 1);
        lock_text = said.substr(b + 1);
    }
    std::vector<std::pair<std::string, std::string>> installed;  // (name as pip says it, version)
    json::Doc j;
    const size_t open = list.find('[');
    if (ok && open != std::string::npos && j.parse(list.substr(open)) && j.root().type() == json::Type::Array)
        for (const json::Value p : j.root()) installed.emplace_back(std::string(p["name"].str()), std::string(p["version"].str()));
    Runs r;
    if (installed.empty()) {
        std::string why = list;
        while (!why.empty() && (why.back() == '\n' || why.back() == ' ')) why.pop_back();
        r.put("No packages could be listed: " + (why.empty() ? std::string("pip said nothing") : why.substr(why.rfind('\n') == std::string::npos ? 0 : why.rfind('\n') + 1)) + "\n", 6);
        panels_.view_fill(d->id, std::move(r.text), std::move(r.off), std::move(r.style), 0, 0);
        return;
    }
    const std::map<std::string, std::string> pins = lock_name.empty() ? std::map<std::string, std::string>{} : lock_pins(lock_text, lock_name.ends_with(".lock") && lock_name != "requirements.lock" ? true : lock_name.ends_with(".toml"));
    std::ranges::sort(installed, [](const auto& a, const auto& b) { return lower(a.first) < lower(b.first); });
    size_t width = 8, differ = 0;
    std::set<std::string> seen;
    for (const auto& [n, v] : installed) {
        width = std::max(width, n.size() + 2);
        const auto pin = pins.find(normal_name(n));
        differ += pin != pins.end() && pin->second != v;
        seen.insert(normal_name(n));
    }
    r.put(std::to_string(installed.size()) + " packages installed for " + root.substr(root.rfind('/') + 1), 3);
    r.put(lock_name.empty() ? " \xC2\xB7 no lock file\n" : " \xC2\xB7 " + lock_name + (differ ? ": " + std::to_string(differ) + " differ" : ": as locked") + "\n", differ ? 6 : 4);
    r.put("\n" + std::string("package") + std::string(width - 7, ' ') + "installed     locked\n", 4);
    for (const auto& [n, v] : installed) {
        const auto pin = pins.find(normal_name(n));
        const bool bad = pin != pins.end() && pin->second != v;
        std::string line = n + std::string(width - n.size(), ' ') + v + std::string(v.size() < 14 ? 14 - v.size() : 1, ' ');
        line += pin == pins.end() ? (lock_name.empty() ? std::string() : std::string("-")) : pin->second;
        r.put(line + (bad ? "   differs" : "") + "\n", bad ? 6 : pin == pins.end() && !lock_name.empty() ? 4 : 0);
    }
    std::string missing;
    for (const auto& [n, v] : pins)
        if (!seen.contains(n)) missing += (missing.empty() ? "" : ", ") + n + " " + v;
    if (!missing.empty()) r.put("\nLocked, not installed: " + missing + "\n", 6);
    panels_.view_fill(d->id, std::move(r.text), std::move(r.off), std::move(r.style), 0, 0);
    d->style_bits[5] = kInkAdded << kCellInkShift;
    d->style_bits[6] = kInkDiagnostic << kCellInkShift;
    status_.redraw();
}

// "Add the import's package to the project": the module the line at the
// cursor imports (`import x`, `from x import y`), as its distribution
// (cv2: opencv-python), added the project's way: `uv add` in a uv
// project, `poetry add`, `pixi add`, else pip into the project's Python;
// in a terminal.
void PyToolsFeature::py_add_dependency(const std::string& module_given) {
    std::string module = module_given;
    Editor& ed = docs_.front_doc()->ed;
    if (module.empty()) {
        const u64 line = ed.buf.line_of(ed.cursor());
        std::string l = ed.buf.text(ed.buf.line_start(line), ed.line_end(line) - ed.buf.line_start(line));
        l.erase(0, l.find_first_not_of(" \t"));
        std::string_view v = l;
        if (v.starts_with("import ")) v.remove_prefix(7);
        else if (v.starts_with("from ")) v.remove_prefix(5);
        else v = {};
        while (!v.empty() && v.front() == ' ') v.remove_prefix(1);
        const size_t end = v.find_first_of(" ,;\t");
        module = std::string(v.substr(0, end));
        if (module.starts_with('.')) module.clear();  // (the project's own)
    }
    if (module.empty()) return status_.notify("No import on this line (import x, from x import y)");
    const std::string dir = python_dir(workspace_.open_folder(), workspace_.default_workdir(), ed.path);
    const std::optional<PyFound> py = python_.python_known(dir);
    if (!py) {
        python_.python_when(dir, [this, module] { py_add_dependency(module); });
        return status_.notify("Looking for the project's Python\xE2\x80\xA6");
    }
    const std::string dist = distribution_of(module), w = sh_word(dist);
    const std::string cmd = "if [ -e uv.lock ] || grep -q '^\\[tool\\.uv' pyproject.toml 2>/dev/null; then uv add " + w +
                            "; elif [ -e poetry.lock ] || grep -q '^\\[tool\\.poetry' pyproject.toml 2>/dev/null; then poetry add " + w +
                            "; elif [ -e pixi.toml ] || grep -q '^\\[tool\\.pixi' pyproject.toml 2>/dev/null; then pixi add --pypi " + w + "; else " + py->command +
                            " -m pip install " + w + "; fi";
    tasks_.run_command(py->root, cmd, "Add " + dist, [this, dist, root = py->root](int status) {
        status_.notify(status == 0 ? dist + " added to " + root.substr(root.rfind('/') + 1) : "Adding " + dist + " failed: what was said is in its terminal", status == 0 ? 0 : 1);
        python_.python_again(false);
    });
}

// ---------------------------------------------------------------- wheels

// "Build the Python package": its wheel and sdist (uv build in a uv
// project or where the build module is not installed; else python -m
// build), in a terminal; then the new wheel's contents in a tab.
void PyToolsFeature::py_build_dist() {
    const std::string dir = python_dir(workspace_.open_folder(), workspace_.default_workdir(), docs_.front_doc()->ed.path);
    const std::optional<PyFound> py = python_.python_known(dir);
    if (!py) {
        python_.python_when(dir, [this] { py_build_dist(); });
        return status_.notify("Looking for the project's Python\xE2\x80\xA6");
    }
    const std::string cmd = "if [ ! -e pyproject.toml ] && [ ! -e setup.py ]; then echo 'No pyproject.toml or setup.py here: nothing to build' >&2; exit 2; fi; "
                            "if [ -e uv.lock ] && command -v uv >/dev/null 2>&1; then uv build; elif " + py->command + " -c 'import build' 2>/dev/null; then " + py->command +
                            " -m build; elif command -v uv >/dev/null 2>&1; then uv build; else echo 'Neither uv nor the build module is installed (pip install build)' >&2; exit 127; fi";
    tasks_.run_command(py->root, cmd, "Build the package", [this, root = py->root](int status) {
        if (status != 0) return;
        tasks_.job([this, root](std::stop_token) -> std::function<void()> {
            std::string out;
            if (!fs_run(root, "ls -t dist/*.whl 2>/dev/null | head -n 1", &out, 10000)) return {};
            while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
            if (out.empty()) return {};
            return [this, path = out.starts_with('/') ? out : root + "/" + out] { py_wheel_contents(path); };
        });
    });
}

// "Show what is in the wheel": a wheel's (or an sdist's) files and sizes,
// under what its METADATA says (its name, version, Python, dependencies):
// the file in front if it is one, else the newest in the project's dist/.
void PyToolsFeature::py_wheel_contents(const std::string& given) {
    std::string path = given;
    const std::string& front = docs_.front_doc()->ed.path;
    if (path.empty() && (front.ends_with(".whl") || front.ends_with(".tar.gz"))) path = front;
    const std::string dir = python_dir(workspace_.open_folder(), workspace_.default_workdir(), front);
    // (The newest in dist/ found, and the wheel read by Python, on a worker:
    // each through a login shell, the reading up to 30 s.)
    tasks_.job([this, dir, path](std::stop_token) mutable -> std::function<void()> {
        if (path.empty()) {
            std::string out;
            if (fs_run(dir, "ls -t dist/*.whl dist/*.tar.gz 2>/dev/null | head -n 1", &out, 10000)) {
                while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
                if (!out.empty()) path = out.starts_with('/') ? out : dir + "/" + out;
            }
        }
        if (path.empty()) return [this] { status_.notify("No wheel: build one (Build the Python package), or open a .whl"); };
        std::string out;
        const bool ok = py_wheel_list(dir, path, &out);
        return [this, path, ok, out = std::move(out)] { py_wheel_show(path, ok, out); };
    });
}

// (On a worker: the wheel's or sdist's metadata and files, as Python lists them.)
bool PyToolsFeature::py_wheel_list(const std::string& dir, const std::string& path, std::string* out) {
    std::string host, there;
    const std::string local = split_remote(path, &host, &there) ? there : path;
    static constexpr std::string_view kList =
        "import sys, tarfile, zipfile\n"
        "p = sys.argv[1]\n"
        "if p.endswith('.whl'):\n"
        "    z = zipfile.ZipFile(p)\n"
        "    files = [(i.filename, i.file_size) for i in z.infolist() if not i.is_dir()]\n"
        "    meta = [n for n, _ in files if n.endswith('.dist-info/METADATA')]\n"
        "    text = z.read(meta[0]).decode('utf-8', 'replace') if meta else ''\n"
        "else:\n"
        "    t = tarfile.open(p)\n"
        "    files = [(m.name, m.size) for m in t.getmembers() if m.isfile()]\n"
        "    meta = [m for m in t.getmembers() if m.name.count('/') == 1 and m.name.endswith('/PKG-INFO')]\n"
        "    text = t.extractfile(meta[0]).read().decode('utf-8', 'replace') if meta else ''\n"
        "for l in text.splitlines():\n"
        "    if not l.strip():\n"
        "        break\n"
        "    if l.split(':')[0] in ('Name', 'Version', 'Summary', 'Requires-Python', 'Requires-Dist', 'Provides-Extra'):\n"
        "        print('#' + l)\n"
        "for n, s in sorted(files):\n"
        "    print('%d\\t%s' % (s, n))\n";
    return fs_run(dir, "python3 -c " + sh_word(kList) + " " + sh_word(local) + " 2>&1", out, 30000);
}

void PyToolsFeature::py_wheel_show(const std::string& path, bool ok, const std::string& out) {
    if (!ok) return status_.notify("Cannot read " + path + ": " + out.substr(0, 200), 1);
    Runs r;
    const std::string name = path.substr(path.rfind('/') + 1);
    r.put(name + "\n", 3);
    u64 total = 0, count = 0;
    std::string files;
    for (size_t at = 0; at < out.size();) {
        const size_t nl = std::min(out.find('\n', at), out.size());
        const std::string l = out.substr(at, nl - at);
        at = nl + 1;
        if (l.starts_with('#')) {
            r.put(l.substr(1) + "\n", l.starts_with("#Requires") || l.starts_with("#Provides") ? 0 : 4);
            continue;
        }
        const size_t tab = l.find('\t');
        if (tab == std::string::npos) continue;
        const u64 size = std::strtoull(l.c_str(), nullptr, 10);
        total += size, ++count;
        std::string n = std::to_string(size);
        files += std::string(n.size() < 10 ? 10 - n.size() : 0, ' ') + n + "  " + l.substr(tab + 1) + "\n";
    }
    r.put("\n" + std::to_string(count) + " files, " + std::to_string(total) + " bytes\n", 4);
    r.put(files, 0);
    PyTools& t = pytools();
    Doc* d = panels_.view_open(&t.wheel_doc, "Wheel");
    d->title = name;
    panels_.view_fill(d->id, std::move(r.text), std::move(r.off), std::move(r.style), 0, 0);
    status_.redraw();
}

// ---------------------------------------------------------------- pytest's fixtures

// "Go to the pytest fixture": the name at the cursor (a test's argument, a
// fixture's), defined as a fixture (`@pytest.fixture` above its `def`) in
// the file, else in the conftest.py beside it and in each folder above it
// to the project's; pytest's own (tmp_path, capsys, monkeypatch...) said.
void PyToolsFeature::py_fixture_goto() {
    Editor& ed = docs_.front_doc()->ed;
    const std::string path = ed.path;
    if (!path.ends_with(".py")) return status_.notify("Not a Python file");
    u64 lo = ed.cursor(), hi = lo;
    auto word = [&](u64 at) {
        char c = 0;
        return at < ed.buf.size() && ed.buf.read(at, &c, 1) == 1 && (std::isalnum(static_cast<unsigned char>(c)) || c == '_');
    };
    while (lo > 0 && hi - lo < 200 && word(lo - 1)) --lo;
    while (hi - lo < 200 && word(hi)) ++hi;
    const std::string name = ed.buf.text(lo, hi - lo);
    if (name.empty()) return status_.notify("No name at the cursor");
    static const std::set<std::string> own = {"tmp_path", "tmp_path_factory", "tmpdir", "tmpdir_factory", "capsys", "capsysbinary", "capfd", "capfdbinary", "caplog",
                                              "monkeypatch", "request", "pytestconfig", "recwarn", "record_property", "record_testsuite_property", "record_xml_attribute",
                                              "cache", "doctest_namespace", "testdir", "pytester"};
    // (A fixture in a file's text: its def's line, from 0, where a decorator above it is pytest's.)
    auto find_in = [&](const std::string& text) -> i64 {
        std::vector<std::string_view> lines;
        for (size_t at = 0; at <= text.size();) {
            const size_t nl = std::min(text.find('\n', at), text.size());
            lines.push_back(std::string_view(text).substr(at, nl - at));
            at = nl + 1;
        }
        for (size_t i = 0; i < lines.size(); ++i) {
            std::string_view l = lines[i];
            l.remove_prefix(std::min(l.size(), l.find_first_not_of(" \t")));
            if (l.starts_with("async ")) l.remove_prefix(6);
            if (!l.starts_with("def " + name + "(")) continue;
            for (size_t k = i; k-- > 0 && i - k <= 6;) {
                std::string_view a = lines[k];
                a.remove_prefix(std::min(a.size(), a.find_first_not_of(" \t")));
                if (!a.starts_with('@')) break;
                if (a.find("fixture") != std::string_view::npos) return static_cast<i64>(i);
            }
        }
        return -1;
    };
    std::vector<std::string> files{path};
    const std::string* root = workspace_.open_folder();
    for (std::string d = parent_of(path); !d.empty();) {
        files.push_back(d + "/conftest.py");
        if ((root && d == *root) || d == "/" || d.find('/') == std::string::npos) break;
        const std::string up = parent_of(d);
        if (up == d || (root && !up.starts_with(*root))) break;
        d = up;
    }
    for (const std::string& f : files) {
        std::string text;
        if (f == path) text = ed.buf.text(0, ed.buf.size());
        else if (!fs_read(f, &text, 8u << 20)) continue;
        if (const i64 line = find_in(text); line >= 0) {
            if (!docs_.open_file(f.c_str(), true)) return;
            Doc& d = *docs_.front_doc();
            if (d.loading) d.goto_line = static_cast<u64>(line);
            else d.ed.move_to(d.ed.buf.line_start(static_cast<u64>(line)), false), docs_.cursor_shown();
            status_.redraw();
            return;
        }
    }
    status_.notify(own.contains(name) ? name + " is pytest's own fixture" : "No fixture named " + name + " in the file or a conftest.py above it");
}

// ---------------------------------------------------------------- a notebook's outputs in git

// "Strip notebook outputs in commits": the repository's notebooks committed
// without their outputs and counts (what is on disk keeps them): nbstripout
// --install where nbstripout is installed; else a clean filter of blit's
// (a script in the repository's git folder, python3's json) named for
// *.ipynb in .git/info/attributes, which is the repository's alone.
void PyToolsFeature::nb_strip_filter() {
    // (git's own idea of the repository, where the Git tab is off: the
    // project's folder, git rev-parse finding the repository above it)
    std::string root = workspace_.git_root();
    if (root.empty()) root = python_dir(workspace_.open_folder(), workspace_.default_workdir(), docs_.front_doc() ? docs_.front_doc()->ed.path : std::string());
    if (root.empty()) return status_.notify("Not in a git repository");
    static constexpr std::string_view kStrip =
        "import json, sys\n"
        "text = sys.stdin.read()\n"
        "try:\n"
        "    nb = json.loads(text)\n"
        "    for c in nb.get('cells', []):\n"
        "        if c.get('cell_type') == 'code':\n"
        "            c['outputs'] = []\n"
        "            c['execution_count'] = None\n"
        "        if isinstance(c.get('metadata'), dict):\n"
        "            c['metadata'].pop('execution', None)\n"
        "    text = json.dumps(nb, indent=1, ensure_ascii=False) + '\\n'\n"
        "except Exception:\n"
        "    pass\n"
        "sys.stdout.write(text)\n";
    const std::string cmd = "if command -v nbstripout >/dev/null 2>&1 && [ -z \"$BLIT_NO_NBSTRIPOUT\" ]; then nbstripout --install && echo nbstripout; exit; fi; "
                            "gd=$(git rev-parse --git-common-dir) && gd=$(cd \"$gd\" && pwd) || exit 1; "
                            "printf '%s' " + sh_word(kStrip) + " > \"$gd/blit-strip-outputs.py\" && "
                            "git config filter.blit-strip-outputs.clean \"python3 '$gd/blit-strip-outputs.py'\" && "
                            "git config filter.blit-strip-outputs.smudge cat && "
                            "mkdir -p \"$gd/info\" && { grep -qx '\\*.ipynb filter=blit-strip-outputs' \"$gd/info/attributes\" 2>/dev/null || echo '*.ipynb filter=blit-strip-outputs' >> \"$gd/info/attributes\"; } && echo blit";
    // (Run on a worker: a login shell, git, maybe nbstripout, up to 30 s.)
    tasks_.job([this, root, cmd](std::stop_token) -> std::function<void()> {
        std::string out;
        const bool ok = fs_run(root, cmd, &out, 30000);
        return [this, ok, out = std::move(out)] {
            if (!ok) return status_.notify("Cannot set the filter up: " + out.substr(0, 300), 1);
            status_.notify(out.find("nbstripout") != std::string::npos ? "Notebooks are committed without their outputs (nbstripout --install)"
                                                                   : "Notebooks are committed without their outputs (a git filter of blit's, in .git/info/attributes)");
        };
    });
}

// ---------------------------------------------------------------- Valgrind

// "Run the program under Valgrind's memcheck": the Debug tab's program (a
// run configuration's, else the one the build made), with its arguments,
// in a terminal under memcheck, which writes its findings as XML; each
// error then a problem at the project's frame of its stack (a leak's too),
// the rest of the stack its notes, in the Problems tab.
void PyToolsFeature::valgrind_run() {
    std::string program, args, cwd;
    build_.debug_target(&program, &args, &cwd);
    if (program.empty()) program = build_.build_program();
    if (program.empty() || program.ends_with(".py") || program.starts_with("-m ")) return status_.notify("No native program to run: choose one in the Debug tab (F5's), or build one");
    const std::string dir = cwd.empty() ? parent_of(program) : cwd;
    std::string host, there;
    const bool remote = split_remote(dir, &host, &there);
    std::string err;
    const std::string tmp = remote ? std::string("/tmp") : std::filesystem::temp_directory_path().string();
    const std::string xml = tmp + "/blit-valgrind-" + std::to_string(::getpid()) + "-" + std::to_string(layout_.new_id()) + ".xml";
    std::string prog_there = program, h2;
    split_remote(program, &h2, &prog_there);
    const std::string cmd = "if ! command -v valgrind >/dev/null 2>&1; then echo 'Valgrind is not installed (it runs on Linux; apt install valgrind, dnf install valgrind)' >&2; exit 127; fi; "
                            "valgrind --tool=memcheck --leak-check=full --track-origins=yes --xml=yes --xml-file=" + sh_word(xml) + " --child-silent-after-fork=yes -- " +
                            sh_word(prog_there) + (args.empty() ? std::string() : " " + args);
    build_.build_first("Valgrind's run", [this, dir, cmd, xml, remote, host] {
        tasks_.run_command(dir, cmd, "Valgrind", [this, dir, xml, remote, host](int status) {
            if (status == 127) return;
            std::string text, why;
            const std::string path = remote ? remote_path(host, xml) : xml;
            if (!fs_read(path, &text, 64u << 20) && !fs_run(dir, "cat " + sh_word(xml), &text, 30000)) return status_.notify("Valgrind wrote no report", 1);
            fs_run(dir, "rm -f " + sh_word(xml), &why, 5000);
            valgrind_take(text, dir);
        });
    });
}

void PyToolsFeature::valgrind_take(const std::string& xml, const std::string& dir) {
    const std::string* root = workspace_.open_folder();
    std::vector<BuildProblem> found = valgrind_problems(xml, root ? *root : dir);
    PyTools& t = pytools();
    if (!t.valgrind_problems) t.valgrind_problems = layout_.new_id();
    const size_t n = found.size();
    t.valgrind_count = n;
    build_.build_crashes(t.valgrind_problems, "Valgrind", std::move(found));
    status_.notify(n ? "Valgrind: " + std::to_string(n) + (n == 1 ? " error" : " errors") + " (in the Problems tab)" : "Valgrind found no errors");
}

std::string PyToolsFeature::pytools_dump(const std::string& what) {
    PyTools& t = pytools();
    if (what == "valgrind") return std::to_string(t.valgrind_count) + " errors";
    if (what == "hook" || what == "packages" || what == "wheel") {
        std::string out;
        if (what == "hook") {
            out = "files:";
            for (const std::string& f : t.hook_files) out += " " + f;
        }
        const u64 id = what == "hook" ? t.hook_doc : what == "packages" ? t.packages_doc : t.wheel_doc;
        Doc* d = id ? docs_.find_doc(id) : nullptr;
        if (!d) return out + " | no " + what + " tab";
        const std::string text = d->ed.buf.text(0, d->ed.buf.size());
        for (size_t at = 0; at < text.size();) {
            const size_t nl = std::min(text.find('\n', at), text.size());
            out += (out.empty() ? "" : " | ") + text.substr(at, nl - at);
            at = nl + 1;
        }
        return out;
    }
    return "pytools_dump: " + what + "?";
}

// ---------------------------------------------------------------- the pre-commit hook

namespace {
// Whether the folder's commits run a hook: git's own pre-commit hook, or
// the pre-commit framework's configuration (installed or not).
bool has_commit_hook(const std::string& root) {
    std::string out;
    return fs_run(root, "[ -e \"$(git rev-parse --git-path hooks/pre-commit 2>/dev/null)\" ] || [ -e .pre-commit-config.yaml ] || [ -e .husky/pre-commit ] || [ -e lefthook.yml ]", &out, 5000);
}
}  // namespace

// A commit stopped by its pre-commit hook: what the hook said, each of its
// checks' lines coloured as it went (pre-commit's "Passed", "Failed",
// "Skipped"), in a tab; the files the commit was of kept, for "Re-stage the
// hook's fixes and commit again".
// (Whether there is a hook looked at on a worker: a login shell and git.)
void PyToolsFeature::git_hook_failed(const std::string& said, const std::vector<std::string>& staged, const std::string& root) {
    if (root.empty()) return;
    repo_.git_busy(true);
    tasks_.job([this, said, staged, root](std::stop_token) -> std::function<void()> {
        const bool hook = has_commit_hook(root);
        return [this, hook, said, staged, root] {
            repo_.git_busy(false);
            if (hook) git_hook_show(said, staged, root);
        };
    });
}

void PyToolsFeature::git_hook_show(const std::string& said, const std::vector<std::string>& staged, const std::string& root) {
    PyTools& t = pytools();
    t.hook_root = root;
    t.hook_files = staged;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    auto put = [&](const std::string& s, u8 st) {
        off.push_back(static_cast<u32>(text.size())), style.push_back(st);
        text += s;
    };
    put("The commit's pre-commit hook stopped it. Fix what it says (a formatter's changes are made already), then \"Git: Re-stage the hook's fixes and commit again\" (\\ g k).\n\n", 4);
    bool modified = false;
    for (size_t at = 0; at < said.size();) {
        const size_t nl = std::min(said.find('\n', at), said.size());
        const std::string line = said.substr(at, nl - at);
        at = nl + 1;
        const bool failed = line.ends_with("Failed") || line.find("- exit code:") != std::string::npos || line.starts_with("error") || line.find(": error") != std::string::npos;
        const bool passed = line.ends_with("Passed");
        const bool quiet = line.ends_with("Skipped") || line.starts_with("- hook id:") || line.starts_with("- duration:");
        modified |= line.find("files were modified by this hook") != std::string::npos;
        put(line + "\n", failed ? 6 : passed ? 5 : quiet ? 4 : 0);
    }
    Doc* d = panels_.view_open(&t.hook_doc, "Pre-commit hook");
    panels_.view_fill(d->id, std::move(text), std::move(off), std::move(style), 0, 0);
    d->style_bits[5] = kInkAdded << kCellInkShift;
    d->style_bits[6] = kInkDiagnostic << kCellInkShift;
    if (modified) status_.notify("The pre-commit hook changed files: \\ g k stages its changes and commits again");
    status_.redraw();
}

// "Git: Re-stage the hook's fixes and commit again": the files the stopped
// commit was of staged again (with what the hook changed in them), and the
// commit tried again with the same message.
void PyToolsFeature::git_hook_again() {
    PyTools& t = pytools();
    if (t.hook_root.empty()) return status_.notify("No commit has been stopped by its pre-commit hook");
    std::string cmd = git_guard_sh(t.hook_root) + "git add -A --";
    for (const std::string& f : t.hook_files) cmd += " " + sh_word(f);
    const std::string root = std::exchange(t.hook_root, {});
    if (t.hook_files.empty()) return repo_.git_commit();
    // (git add on a worker, through a login shell; the commit when it is done.)
    repo_.git_busy(true);
    tasks_.job([this, root, cmd](std::stop_token) -> std::function<void()> {
        std::string out;
        const bool ok = fs_run(root, cmd, &out, 20000);
        return [this, ok, root, out = std::move(out)] {
            repo_.git_busy(false);
            if (!ok) {
                pytools().hook_root = root;  // (still there to try again)
                return status_.notify("git add: " + out, 1);
            }
            repo_.git_commit();
        };
    });
}

}  // namespace blit

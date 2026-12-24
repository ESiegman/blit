// A Python environment's faults (pyenvcheck.hpp): which wheel tags and
// Requires-Python a Python takes, on Linux, macOS and Windows, and what is
// said of the facts blit's script prints: wheels for another Python, modules
// that hide others, editable installs that point at the wrong place.
#include <cstdio>
#include <string>

#include "pyenvcheck.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// (Only how it begins.)
static void begins(const char* what, const std::string& got, const std::string& want) { check(what, got.substr(0, want.size()), want); }

static std::string tag(const char* t, const PyEnvPython& py) {
    std::string why;
    return pyenv_tag_fits(t, py, &why) ? "fits" : why;
}

static std::string allowed(const char* needs, const char* version) { return pyenv_version_allowed(needs, version) ? "yes" : "no"; }

// The facts of a Python 3.12 on Linux, with these parts.
static std::string facts(const std::string& dists, const std::string& more, const std::string& python = {}) {
    return "a .pth said this\n\nblit-environment {\"python\":{\"exe\":\"/p/.venv/bin/python\",\"version\":\"3.12.4\",\"impl\":\"cpython\",\"platform\":\"linux-x86_64\",\"machine\":\"x86_64\",\"libc\":\"glibc 2.39\","
           "\"venv\":\"/p/.venv\",\"built_for\":[\"ELF x86_64\"]" + python + "},\"dists\":[" + dists + "]" + more + "}\n";
}

static std::string said(const std::string& printed) {
    PyEnvReport r;
    std::string why, out;
    if (!pyenv_read(printed, "/p", &r, &why)) return "unread: " + why;
    for (const PyEnvFault& f : r.faults) out += (out.empty() ? "" : "\n") + std::to_string(f.severity) + " " + f.message + " | " + f.fix + " | " + f.path + ":" + std::to_string(f.line);
    return out;
}

int main() {
    const PyEnvPython linux312{.exe = "/p/python", .version = "3.12.4", .impl = "cpython", .platform = "linux-x86_64", .machine = "x86_64", .libc = "glibc 2.28", .macos = {}, .venv = {}, .built_for = {}};
    check("pure", tag("py3-none-any", linux312), "fits");
    check("pure, two majors in one", tag("py2.py3-none-any", linux312), "fits");
    check("Python 2's", tag("py2-none-any", linux312), "is built for Python 2");
    check("a later Python's", tag("py313-none-any", linux312), "is built for Python 3.13");
    check("this one's", tag("cp312-cp312-manylinux_2_17_x86_64.manylinux2014_x86_64", linux312), "fits");
    check("built here", tag("cp312-cp312-linux_x86_64", linux312), "fits");
    check("an older one's", tag("cp311-cp311-manylinux_2_17_x86_64", linux312), "is built for CPython 3.11");
    check("the stable ABI, from an older one on", tag("cp38-abi3-manylinux1_x86_64", linux312), "fits");
    check("the stable ABI of a later one", tag("cp313-abi3-manylinux1_x86_64", linux312), "is built for CPython 3.13");
    check("free-threaded", tag("cp312-cp312t-manylinux1_x86_64", linux312), "is built for CPython 3.12, free-threaded");
    check("another interpreter", tag("pp310-pypy310_pp73-manylinux1_x86_64", linux312), "is built for PyPy 3.10");
    check("another processor", tag("cp312-cp312-manylinux_2_17_aarch64", linux312), "is built for Linux on aarch64");
    check("one no list of processors has", tag("cp312-cp312-manylinux_2_17_newarch9", linux312), "is built for Linux on newarch9");
    check("another system", tag("cp312-cp312-macosx_11_0_arm64", linux312), "is built for macOS on arm64");
    check("Windows", tag("cp312-cp312-win_amd64", linux312), "is built for Windows on amd64");
    check("a later glibc", tag("cp312-cp312-manylinux_2_34_x86_64", linux312), "needs glibc 2.34 or later");
    check("musl's", tag("cp312-cp312-musllinux_1_2_x86_64", linux312), "is built for Linux with musl on x86_64");
    check("a build number's no matter; not a tag", tag("nonsense", linux312), "fits");
    PyEnvPython musl = linux312;
    musl.libc = "musl";
    check("musl's, on musl", tag("cp312-cp312-musllinux_1_2_x86_64", musl), "fits");
    check("glibc's, on musl", tag("cp312-cp312-manylinux2014_x86_64", musl), "is built for Linux on x86_64");
    PyEnvPython mac = linux312;
    mac.platform = "macosx-11.0-universal2", mac.machine = "arm64", mac.libc.clear(), mac.macos = "14.5";
    check("a Mac's", tag("cp312-cp312-macosx_11_0_arm64", mac), "fits");
    check("a Mac's universal", tag("cp312-cp312-macosx_10_13_universal2", mac), "fits");
    check("a Mac's other processor", tag("cp312-cp312-macosx_10_13_x86_64", mac), "is built for macOS on x86_64");
    check("a later macOS", tag("cp312-cp312-macosx_15_0_arm64", mac), "needs macOS 15.0 or later");
    PyEnvPython free = linux312;
    free.threaded = true;
    check("the GIL's, in a free-threaded one", tag("cp312-cp312-manylinux1_x86_64", free), "is built for CPython 3.12 with the GIL, not free-threaded");
    check("free-threaded, in one", tag("cp312-cp312t-manylinux1_x86_64", free), "fits");
    PyEnvPython win = linux312;
    win.platform = "win-amd64", win.libc.clear();
    check("Windows' own", tag("cp312-cp312-win_amd64", win), "fits");
    check("Windows, 32 bits", tag("cp312-cp312-win32", win), "is built for Windows on x86");

    check("at least", allowed(">=3.9", "3.12.4") + allowed(">=3.13", "3.12.4"), "yesno");
    check("numbers, not text", allowed(">=3.9,<4", "3.10.1"), "yes");
    check("below", allowed("<3.12", "3.12.0") + allowed("<=3.12.4", "3.12.4"), "noyes");
    check("a series left out", allowed("!=3.12.*,>=3.8", "3.12.4") + allowed("!=3.1.*", "3.12.4"), "noyes");
    check("about", allowed("~=3.11", "3.12.4") + allowed("~=3.11.2", "3.12.4"), "yesno");
    check("exactly", allowed("==3.12.*", "3.12.4") + allowed("==3.12", "3.12.4"), "yesno");
    check("none, or not known", allowed("", "3.12.4") + allowed("whatever", "3.12.4"), "yesyes");

    check("sound", said(facts(R"({"name":"six","version":"1.16","tags":["py2-none-any","py3-none-any"],"requires":">=2.7"})", "")), "");
    check("a wheel for another Python", said(facts(R"({"name":"numpy","version":"1.26.4","tags":["cp311-cp311-manylinux_2_17_x86_64"],"tag_line":4,"meta":"/sp/numpy.dist-info"})", "")),
          "1 numpy 1.26.4 is built for CPython 3.11 (cp311-cp311-manylinux_2_17_x86_64); this is CPython 3.12 for Linux on x86_64 | "
          "/p/.venv/bin/python -m pip install --force-reinstall --no-cache-dir numpy==1.26.4 | /sp/numpy.dist-info/WHEEL:4");
    check("uv's fix", said(facts(R"({"name":"a","version":"1","tags":["cp311-cp311-any"],"meta":"/m"})", "", ",\"uv\":true")).find("| uv pip install --python /p/.venv/bin/python --reinstall a==1 |") != std::string::npos ? "said" : "not", "said");
    check("uv's fix, in its project", said(facts(R"({"name":"a","version":"1","tags":["cp311-cp311-any"],"meta":"/m"})", "", ",\"uv\":true,\"uv_project\":true")).find("| uv sync --reinstall-package a |") != std::string::npos ? "said" : "not", "said");
    begins("modules it cannot load", said(facts(R"({"name":"x","version":"2","site":"/sp","unloadable":["x/_a.cpython-311-darwin.so","x/_b.cpython-311-darwin.so"]})", "")),
          "1 x 2 has 2 compiled modules this Python cannot load (x/_a.cpython-311-darwin.so, \xE2\x80\xA6); this is CPython 3.12 for Linux on x86_64 | /p/.venv/bin/python -m pip inst");
    begins("a library for another machine", said(facts(R"({"name":"x","version":"2","site":"/sp","foreign":[["x/_a.so","ELF aarch64"]]})", "")),
          "1 x 2 has a library for another machine (x/_a.so is ELF aarch64); this Python is ELF x86_64 | /p/.");
    begins("not for this Python", said(facts(R"({"name":"old","version":"1","requires":"<3.10","meta":"/m"})", "")), "2 old 1 says it is for Python <3.10; this is 3.12.4 | /p/.");

    const std::string std_and_site = R"({"kind":"stdlib","dir":"","names":[["random","",""],["typing","",""],["test","",""]]},{"kind":"site","dir":"/sp","names":[["yaml","yaml/__init__.py","PyYAML"],["mine","mine.py","mine"],["typing","typing.py","typing"]]})";
    auto places = [&](const std::string& mine) { return ",\"projects\":[{\"name\":\"Mine\",\"dir\":\"/p\"}],\"places\":[" + mine + std_and_site + "]"; };
    check("the project's hide Python's and a package's; its own tests and package do not",
          said(facts("", places(R"({"kind":"project","dir":"/p","names":[["mine","mine.py",""],["random","random.py",""],["test","test/__init__.py",""]]},{"kind":"project","dir":"/p/tools","names":[["yaml","yaml.py",""]]},)"))),
          "1 random.py hides Python's own random: import random in a program run from the project's folder takes it, in the packages it uses too | rename random.py | /p/random.py:1\n"
          "2 tools/yaml.py hides yaml of the package PyYAML: import yaml in a program run from tools/ takes it, in the packages it uses too | rename tools/yaml.py | /p/tools/yaml.py:1\n"
          "3 typing of the package typing is never imported: Python's own typing comes first | uninstall typing: Python 3.12 has it | /sp/typing.py:1");
    check("PYTHONPATH's", said(facts("", ",\"places\":[" + std::string(R"({"kind":"path","dir":"/lib","names":[["random","random.py",""]]},{"kind":"stdlib","dir":"","names":[["random","",""]]})") + "]")),
          "1 /lib/random.py hides Python's own random: PYTHONPATH has its folder, so import random takes it everywhere, in the packages too | rename /lib/random.py | /lib/random.py:1");
    check("two packages, one file", said(facts("", R"(,"shared":[{"site":"/sp","file":"cv2/__init__.py","dists":["opencv-python","opencv-python-headless"],"count":3}])")),
          "2 opencv-python and opencv-python-headless both install cv2/__init__.py and 2 other files, each its own: the one installed last wrote over the other's | "
          "keep one of them: uninstall both, then install that one again | /sp/cv2/__init__.py:1");
    check("one folder of packages before another", said(facts("", R"(,"places":[{"kind":"site","dir":"/a","names":[["x","x.py","x"],["y","y.py","y"]]},{"kind":"site","dir":"/b","names":[["x","x.py","x"],["y","y.py","y"]]}])")),
          "3 x, y in /a hide those in /b |  | :1");

    const std::string mine = ",\"projects\":[{\"name\":\"my.app\",\"dir\":\"/p\"}]";
    auto editable = [](const char* name, const char* from, bool there, const char* is) {
        return std::string(R"({"name":")") + name + R"(","version":"1","editable":true,"meta":"/sp/m","source":")" + from + R"(","source_exists":)" + (there ? "true" : "false") + R"(,"source_name":")" + is + "\"}";
    };
    check("editable, sound", said(facts(editable("my-app", "/p", true, "my.app"), mine + R"(,"links":[{"owner":"my_app","file":"/sp/_my_app.pth","line":1,"path":"/p/src","exists":true}])")), "");
    check("editable, its source gone", said(facts(editable("lib", "/old/lib", false, ""), mine)),
          "1 lib is installed from /old/lib, which is not there any more | install it again from where its source is now (-e FOLDER), or uninstall it | /sp/m/direct_url.json:1");
    check("editable, another copy of this project", said(facts(editable("my-app", "/other/copy", true, "my-app"), mine)),
          "1 my-app is installed from /other/copy, not from this project: edits here do not reach the programs that import it | /p/.venv/bin/python -m pip install -e /p | /sp/m/direct_url.json:1");
    begins("editable, its folder another project now", said(facts(editable("lib", "/x", true, "other"), "")), "1 lib is installed from /x, which is now the project other | ");
    check("a .pth that leads nowhere", said(facts(editable("lib", "/x", true, "lib"), R"(,"links":[{"owner":"lib","file":"/sp/_lib.pth","line":2,"path":"/x/src","exists":false}])")),
          "1 lib's modules are looked for in /x/src (_lib.pth), which is not there | /p/.venv/bin/python -m pip install -e /x | /sp/_lib.pth:2");
    begins("a .pth that leads elsewhere", said(facts(editable("lib", "/x", true, "lib"), R"(,"links":[{"owner":"lib","file":"/sp/_lib.pth","line":1,"path":"/y/src","exists":true}])")),
          "1 lib says it is installed from /x, but its modules are taken from /y/src (_lib.pth) | /p/.");

    begins("a virtual environment whose Python is gone", said(facts("", R"(,"venvs":[{"dir":"/p/.venv","home":"/opt/py311/bin","works":false},{"dir":"/p/venv","home":"","works":true}])")),
          "1 its Python is gone (it was made from the one in /opt/py311/bin): nothing runs in it, and another Python is used inste");
    begins("packages left for the Python before", said(facts("", R"(,"old_libs":[{"dir":"/p/.venv/lib/python3.11/site-packages","python":"3.11","packages":12}])")),
          "1 12 packages are installed for Python 3.11 (in .venv/lib/python3.11/site-packages), and its Python is now 3.12, which does not look there | in");
    check("not its output", said("Traceback"), "unread: it did not say what is in it");

    PyEnvReport r;
    std::string why;
    pyenv_read(facts(editable("lib", "/old/lib", false, "") + R"(,{"name":"numpy","version":"1","tags":["cp311-cp311-win32"],"tag_line":4,"meta":"/sp/numpy_1"})", ""), "/p", &r, &why);
    check("the page", pyenv_markdown(r, "/p", "ssh://box"),
          "# Python environment\n\nCPython 3.12.4, Linux on x86_64: `/p/.venv/bin/python`\n\n2 packages installed, 1 of them editable.\n\n"
          "## Built for another Python or system\n\n- **numpy** 1 is built for CPython 3.11 (cp311-cp311-win32); this is CPython 3.12 for Linux on x86\\_64. [/sp/numpy\\_1/WHEEL](<ssh://box/sp/numpy_1/WHEEL#L4>)\n"
          "\n  ```sh\n  /p/.venv/bin/python -m pip install --force-reinstall --no-cache-dir numpy==1\n  ```\n\n"
          "## Editable installs that point at the wrong place\n\n- **lib** is installed from /old/lib, which is not there any more. [/sp/m/direct\\_url.json](<ssh://box/sp/m/direct_url.json#L1>)\n"
          "  To put it right: install it again from where its source is now (-e FOLDER), or uninstall it.\n\n");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("pyenvcheck: all passed\n");
    return failed != 0;
}

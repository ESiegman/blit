"""The Build tab and the start screen's New project tab: what each kind of
folder is found to build with, init.lua's own systems (blit.build.add),
running a task in the output terminal, and new projects made from the
form (and init.lua's own kinds, blit.project.add). vcpkg is a stand-in
folder here: its catalog and a port's usage notes, nothing installed.
"""

import json
import os
import re
import shutil
import struct
import subprocess
import sys
import time

import drive

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
PLAIN = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
# (What a fake build prints first, before its output: that the output
# split has been laid out, as a window does at once. A terminal is 80
# columns until then; this one is narrower once it is.)
LAID_OUT = "while [ \"$(stty size | cut -d' ' -f2)\" = 80 ]; do sleep 0.01; done  # (the output split laid out first, as a window does at once)\n"


def setup(t):
    """The home (new projects go in ~/Dev by default), and a stand-in vcpkg."""
    t.env["HOME"] = t.path("home")  # (new projects go in ~/Dev by default)
    os.makedirs(t.path("home", "Dev"))
    # A stand-in vcpkg: its catalog, and fmt's usage notes.
    v = t.path("vcpkg")
    t.write("vcpkg/scripts/buildsystems/vcpkg.cmake", "")
    t.write("vcpkg/versions/baseline.json", '{"default": {"fmt": {"baseline": "11.0.2"}, "zlib": {"baseline": "1.3.1"}}}\n')
    t.write("vcpkg/ports/fmt/vcpkg.json", '{"name": "fmt", "description": "Formatting"}\n')
    t.write("vcpkg/ports/zlib/vcpkg.json", '{"name": "zlib", "description": "Compression"}\n')
    t.write(
        "vcpkg/ports/fmt/usage",
        "fmt provides CMake targets:\n\n    find_package(fmt CONFIG REQUIRED)\n    target_link_libraries(main PRIVATE fmt::fmt)\n\n    # Or\n    find_package(fmt CONFIG REQUIRED)\n    target_link_libraries(main PRIVATE fmt::fmt-header-only)\n",
    )
    t.env["VCPKG_ROOT"] = v
    os.makedirs(t.path("none"))


def folders(t):
    """Folders of each kind."""
    for d in ("cm", "pre", "mk", "ms", "uv/tests", "pip/.venv", "rs"):
        os.makedirs(t.path(d), exist_ok=True)
    t.write("cm/CMakeLists.txt", "project(x)\n")
    t.write("pre/CMakeLists.txt", "project(x)\n")
    t.write(
        "pre/CMakePresets.json",
        '{"version": 6,\n "configurePresets": [{"name": "base", "hidden": true, "binaryDir": "${sourceDir}/out/${presetName}"}, {"name": "dev", "inherits": "base"}],\n "buildPresets": [{"name": "dev", "configurePreset": "dev"}]}\n',
    )
    t.write("mk/Makefile", "CC := cc\nall:\n\techo built-it\nx.o: x.c\ntest install:\n\ttrue\nclean:\n\trm -f x\n%.o: %.c\nfail:\n\texit 2\n")
    t.write("ms/meson.build", "project('x', 'c')\n")
    t.write("uv/main.py", "print(1)\n")
    t.write("uv/uv.lock", "")
    t.write("pip/pyproject.toml", '[project]\nname = "p"\n')
    t.write("rs/Cargo.toml", '[package]\nname = "rs"\n')


def run(t, folder, script, init=None, size="1000x700", env=None, n=1, sep="|"):
    """The last line the run printed (the last n, joined by sep), the test's
    folder written ~. init: the init.lua for this run only."""
    e = dict(env or {})
    if init:
        e["BLIT_INIT"] = init
    # (The status bar's "(no colours)" says the language's grammar is not installed here.)
    out = [l.replace(t.dir, "~").replace(" (no colours)", "") for l in t.once("workdir:%s;frame;%s" % (folder, script), size=size, env=e)]
    if n == 1:
        return out[-1] if out else ""
    return sep.join(out[-n:])


def rows(got):
    """The Problems tab's rows, from the first file's (problemsdump's after its button and its run)."""
    return "file " + got.split(" | file ", 1)[1] if " | file " in got else got


def read(path):
    with open(path) as f:
        return f.read()


def ls(path, names):
    """Those of these names in the folder, in ls's order, a space after each."""
    return "".join(n + " " for n in sorted(os.listdir(path)) if n in names)


BUILD_DEV = "lua:for _, t in ipairs(blit.build.tasks()) do if t.name == 'Build (dev)' then print(t.cmd) end end"


def test_what_each_folder_builds_with(t):
    setup(t)
    folders(t)
    d = t.dir
    t.check('CMakeLists.txt, never configured', run(t, d + "/cm", "builddump"), 'CMake: >Build Test Configure')
    t.check("presets: the ones shown, a build preset's folder by its preset", run(t, d + "/pre", "builddump"), 'CMake: Configure (dev) >Build (dev)')
    t.check('a build preset whose folder is not configured yet: configured first', run(t, d + "/pre", BUILD_DEV), 'blit: cmake --preset dev && cmake --build --preset dev')
    t.write("pre/out/dev/CMakeCache.txt", "")
    t.check("configured: its folder (an inherited ${presetName}, the preset's own name) is still its preset's", run(t, d + "/pre", "builddump"), 'CMake: Configure (dev) >Build (dev)')
    t.check('and built alone', run(t, d + "/pre", BUILD_DEV), 'blit: cmake --build --preset dev')
    # A binaryDir outside the folder: an absolute one, looked at where it is;
    # one with a macro not known here ($env{}), never configured again and again.
    t.write("pre-abs/CMakeLists.txt", "project(x)\n")
    t.write("pre-env/CMakeLists.txt", "project(x)\n")
    t.write("pre-abs/CMakePresets.json", '{"version": 6, "configurePresets": [{"name": "dev", "binaryDir": "%s/elsewhere/${presetName}"}], "buildPresets": [{"name": "dev", "configurePreset": "dev"}]}\n' % d)
    t.write("pre-env/CMakePresets.json", '{"version": 6, "configurePresets": [{"name": "dev", "binaryDir": "$env{TMPDIR}/blit-never/${presetName}"}], "buildPresets": [{"name": "dev", "configurePreset": "dev"}]}\n')
    t.check('an absolute binaryDir not configured yet: configured first', run(t, d + "/pre-abs", BUILD_DEV), 'blit: cmake --preset dev && cmake --build --preset dev')
    t.write("elsewhere/dev/CMakeCache.txt", "")
    t.check('an absolute binaryDir configured: built alone', run(t, d + "/pre-abs", BUILD_DEV), 'blit: cmake --build --preset dev')
    t.check('a binaryDir with $env{}: built alone (where it is is not known here)', run(t, d + "/pre-env", BUILD_DEV), 'blit: cmake --build --preset dev')
    # A build preset of CMakeUserPresets.json that inherits one of CMakePresets.json.
    t.write("pre-user/CMakeLists.txt", "project(x)\n")
    t.write("pre-user/CMakePresets.json", '{"version": 6, "configurePresets": [{"name": "base", "binaryDir": "${sourceDir}/build/${presetName}"}], "buildPresets": [{"name": "base", "hidden": true, "configurePreset": "base"}]}\n')
    t.write("pre-user/CMakeUserPresets.json", '{"version": 6, "buildPresets": [{"name": "dev", "inherits": "base"}]}\n')
    t.check("a user build preset inheriting the project's: its configure preset found there", run(t, d + "/pre-user", BUILD_DEV), 'blit: cmake --preset base && cmake --build --preset dev')
    t.check('a Makefile: make, and its targets (not files, patterns or variables)', run(t, d + "/mk", "builddump"), 'Make: >make make all make test make install make clean make fail compile_commands.json')
    t.check('meson.build, not set up yet', run(t, d + "/ms", "builddump"), 'Meson: >Build Set up')
    t.check('uv: run, test, sync', run(t, d + "/uv", "builddump"), 'Python: >Run Run the file Test Sync')
    t.check("pip: its .venv's python", run(t, d + "/pip", "builddump"), 'Python: Run the file >Install (editable)')
    # A package's commands ([project.scripts]): each a Run task, the first the Run button's.
    t.write("uvs/pyproject.toml", '[project]\nname = "tally"\n\n[project.scripts]\ntally = "tally:main"\ntally-report = "tally.report:main"\n\n[build-system]\nbuild-backend = "uv_build"\n')
    t.write("uvs/tests/test_a.py", "")
    t.check("a package's commands: uv run each", run(t, d + "/uvs", "builddump"), 'Python: >Run tally Run tally-report Run the file Test Sync')
    t.check('Cargo.toml: Cargo (tests/drive/rust.py has the rest)', run(t, d + "/rs", "builddump"), 'Cargo: >Build Build (release) Check Test Clippy Format Documentation Clean')
    t.write("zig/build.zig", "")
    t.check("other languages are init.lua's to add", run(t, d + "/zig", "builddump"), 'nothing')
    # A script that says what it needs (PEP 723): run by uv with it.
    t.write("pep/tool.py", '# /// script\n# requires-python = ">=3.11"\n# dependencies = ["rich"]\n# ///\nimport rich\n')
    t.write("pep/plain.py", "print(1)\n")
    t.check("a PEP 723 script: uv run --script", run(t, d + "/pep", "builddump"), "Python: >Run tool.py (uv) | File: Run the file")


def test_a_file_of_no_project(t):
    # C, C++ and Python files in a folder that is no project: the one in
    # front compiled and run, saved first; one compiled alone.
    setup(t)
    t.write("loose/hello.cpp", '#include <print>\nint main() { std::puts("hello from cpp"); }\n'.replace("<print>", "<cstdio>"))
    t.write("loose/sum.c", '#include <math.h>\n#include <stdio.h>\nint main(int n, char **v) { (void)v; printf("sum %d\\n", (int)sqrt(n * 16.0)); return 3; }\n')
    t.write("loose/say it.py", 'import os\nprint("said by", os.path.basename(__file__))\n')
    d = t.path("loose")
    plain = t.write("plain.lua", PLAIN)
    t.check("one task, for the file in front", run(t, d, "builddump"), "File: >Run the file")
    for name, says, status in (("hello.cpp", "hello from cpp", 0), ("sum.c", "sum 4", 3), ("say it.py", "said by say it.py", 0)):
        t.check("%s run" % name, run(t, d, "open:%s/%s;buildrun;buildtextwait:%s;buildwait;builddump" % (d, name, says)), "File: >Run the file (last: %d)" % status)
    t.check("nothing is left beside the files", sorted(os.listdir(d)), ["hello.cpp", "say it.py", "sum.c"])
    got = run(t, d, "open:%s/hello.cpp;text:int nope = ;buildrun;buildwait;buildsettle;problemsdump" % d, init=plain)
    t.check("an edit saved first, its error a problem", ("hello.cpp" in got, open(os.path.join(d, "hello.cpp")).read().startswith("int nope = ")), (True, True))
    t.write("loose/hello.cpp", "int main() { int unused = 1; }\n")
    got = run(t, d, "open:%s/hello.cpp;command:Compile this file;buildwait;buildsettle;problemsdump" % d)
    t.check("Compile this file, with no database: as it is run", "unused variable" in got, True)
    # The folder's own flags.
    t.write("loose/compile_flags.txt", "-DGREETING=42\n")
    t.write("loose/hello.cpp", "int main() { return GREETING; }\n")
    t.check("compile_flags.txt", run(t, d, "open:%s/hello.cpp;buildrun;buildwait;builddump" % d), "File: >Run the file (last: 42)")
    # One written there now is found with no look asked for.
    os.makedirs(t.path("empty"))
    t.write("empty/notes.txt", "x\n")
    t.check("no such file: nothing", run(t, t.path("empty"), "builddump"), "nothing")
    t.check("one made there: its task", run(t, t.path("empty"), "builddump;open:%s;text:print(7);save;buildsettle;builddump" % t.path("empty/new.py"), init=plain), "File: >Run the file")
    # A project's folder has no such task, nor one with tasks or run
    # configurations of its own.
    for kept, has in (("tasks.json", '{"tasks": [{"label": "Go", "command": "true"}]}'), ("run.json", '{"configurations": [{"name": "go", "program": "./go"}]}')):
        name = kept.split(".")[0]
        t.write("own-%s/.blit/%s" % (name, kept), has)
        t.write("own-%s/a.c" % name, "int main(void) { return 0; }\n")
        t.check(".blit/%s: its own alone" % kept, "File" in run(t, t.path("own-" + name), "builddump"), False)
    t.write("mixed/Makefile", "all:\n\ttrue\n")
    t.write("mixed/a.c", "int main(void) { return 0; }\n")
    t.check("beside a Makefile: make's alone", run(t, t.path("mixed"), "builddump"), "Make: >make make all compile_commands.json")
    os.remove(t.path("mixed/Makefile"))
    t.write("mixed/compile_commands.json", "[]\n")
    t.check("beside another build's compile database: none", run(t, t.path("mixed"), "builddump"), "nothing")


def test_the_active_cmake_configuration(t):
    # "Choose the CMake configuration…": a folder it was configured in, chosen,
    # asked about through CMake's file API (configured again, as it was
    # configured before blit asked); then its targets, a Run task for its
    # executable, the Target row's list from it, and clangd's database
    # written from it (the folder exports none).
    setup(t)
    t.tool("cmake")
    gen = ["-G", "Ninja"] if shutil.which("ninja") else []
    P = t.path("cm")
    t.write("cm/CMakeLists.txt", "cmake_minimum_required(VERSION 3.20)\nproject(demo CXX)\nadd_library(util util.cpp)\nadd_executable(app main.cpp)\ntarget_link_libraries(app util)\n")
    t.write("cm/util.cpp", "int util() { return 1; }\n")
    t.write("cm/main.cpp", "int util();\nint main() { return util() - 1; }\n")
    subprocess.run(["cmake", "-S", P, "-B", P + "/build", "-DCMAKE_BUILD_TYPE=Debug"] + gen, capture_output=True, check=True)
    choose = "buildsettle;command:Choose the CMake configuration\u2026;luawait;frame;finddump;key:Return;buildwait;buildsettle;frame"
    out = [l for l in t.once("workdir:%s;frame;%s;cmakedump" % (P, choose)) if l.startswith("pick ") or l.startswith("build |")]
    t.check("the folders it was configured in, to choose from; chosen: configured again, so CMake says what it has", out, ["pick [] 2 : >  Folder build   New configuration… (another compiler, another build type)", "build | Debug | app:EXECUTABLE=app util:STATIC_LIBRARY"])
    out = [l for l in t.once("workdir:%s;frame;command:Choose the CMake configuration\u2026;luawait;text:new conf;frame;finddump" % P) if l.startswith("pick ")]
    t.check("typed in: those with it alone", out, ["pick [new conf] 1 : >  New configuration\u2026 (another compiler, another build type)"])
    t.check("a task to run its executable", "Run app" in run(t, P, "buildsettle;builddump"), True)
    t.check("clangd's database: written from what CMake said, with its compiler", run(t, P, "cmakedump:db").startswith("written | 2 commands | "), True)
    t.check("kept: the next time, the same", run(t, P, "cmakedump"), "build | Debug | app:EXECUTABLE=app util:STATIC_LIBRARY")


def test_cmake_presets_folders(t):
    # A preset whose binaryDir is an absolute folder outside the project:
    # that folder is asked about, and once configured with blit's question
    # in it, not configured again. One whose folder is not known here
    # ($env{}) is not shown as the active one while none is chosen; an
    # absolute folder in the project is listed once.
    setup(t)
    t.tool("cmake")
    P, B = t.path("ab"), t.path("elsewhere")
    t.write("ab/CMakeLists.txt", "cmake_minimum_required(VERSION 3.20)\nproject(demo CXX)\nadd_executable(app main.cpp)\n")
    t.write("ab/main.cpp", "int main() {}\n")
    gen = "Ninja" if shutil.which("ninja") else "Unix Makefiles"
    t.write("ab/CMakePresets.json", '{"version": 6, "configurePresets": [{"name": "far", "generator": "%s", "binaryDir": "%s"}, {"name": "env", "generator": "%s", "binaryDir": "$env{TMPDIR}/never"},'
            ' {"name": "in", "generator": "%s", "binaryDir": "%s/build"}]}\n' % (gen, B, gen, gen, P))
    os.makedirs(P + "/build")
    t.write("ab/build/CMakeCache.txt", "")
    ask = "workdir:%s;frame;buildsettle;command:Choose the CMake configuration\u2026;luawait;frame;finddump;" % P
    out = t.once(ask + "key:Return;buildwait;buildsettle;settle;frame;cmakedump", P + "/main.cpp")
    picks = [l.replace(t.dir, "@") for l in out if l.startswith("pick ")]
    t.check("none is marked while none is chosen; the folder in the project once", ("\u25cf" in "".join(picks), "Preset far  \u00b7 @/elsewhere" in "".join(picks), "Preset in  \u00b7 build" in "".join(picks), "Folder build" in "".join(picks)), (False, True, True, False))
    t.check("CMake asked in the preset's own folder", os.path.isdir(B + "/.cmake/api/v1/query/client-blit"), True)
    t.check("and nowhere in the project", [d for d, _, _ in os.walk(P) if d.endswith("/client-blit")], [])
    t.check("what it says of it", [l.replace(t.dir, "@").split(" | ")[0] + " | " + l.split(" | ")[-1] for l in out if "app:EXECUTABLE" in l], ["@/elsewhere | app:EXECUTABLE=app"])
    out = t.once(ask + "key:Return;settle;frame", P + "/main.cpp")
    t.check("chosen again: marked, and not configured again", ("\u25cf Preset far" in " ".join(out), any("configured now" in l for l in out)), (True, False))


def test_a_new_cmake_configurations_compilers(t):
    # The compilers a new configuration is offered with: Intel's and
    # NVIDIA's C++ beside the usual ones, each only with its C one.
    setup(t)
    P = t.path("nc")
    t.write("nc/CMakeLists.txt", "cmake_minimum_required(VERSION 3.20)\nproject(demo CXX)\n")
    for name in ("icpx", "icx", "nvc++", "clang++-77", "clang-77", "g++-66"):
        t.write("bin/" + name, "#!/bin/sh\n", 0o755)
    ask = "workdir:%s;frame;command:Choose the CMake configuration\u2026;luawait;text:new conf;frame;key:Return;frame;" % P
    env = {"PATH": t.path("bin") + os.pathsep + t.env.get("PATH", os.environ["PATH"])}
    out = " ".join(t.once(ask + "text:%s;frame;finddump" % t.path("bin"), env=env))
    t.check("Intel's, and one with a version", [n + "  \u00b7 " in out for n in ("icpx", "clang++-77")], [True, True])
    t.check("none without its C compiler", [n + "  \u00b7 " in out for n in ("nvc++", "g++-66")], [False, False])
    out = " ".join(t.once(ask + "text:icpx;frame;key:Return;frame;key:Return;frame;finddump", env=env))
    t.check("its folder's name", "build-icx" in out, True)


def test_a_fresh_cmake_project_runs(t):
    # A CMake project never configured, no configuration chosen: the Run
    # button builds it (blit's file-API query left in build/ first), then
    # its executable is a Run task that the Run button runs from then on,
    # built first each time (an edit is in the run that follows it).
    setup(t)
    t.tool("cmake")
    P = t.path("fresh")
    t.write("fresh/CMakeLists.txt", "cmake_minimum_required(VERSION 3.20)\nproject(demo CXX)\nadd_executable(app main.cpp)\n")
    t.write("fresh/main.cpp", '#include <cstdio>\nint main() { std::puts("first run"); }\n')
    t.check("before a build: the Build tab's Build", run(t, P, "buildsettle;builddump"), "CMake: >Build Test Configure")
    got = run(t, P, "buildrun;buildwait;buildsettle;builddump", n=1)
    t.check("built: its executable is what the Run button runs", got.split(" (last")[0], "CMake: Build Test Clean Configure >Run app")
    t.write("fresh/main.cpp", '#include <cstdio>\nint main() { std::puts("second run"); }\n')
    # (What the build made, and the rest of the folder, set ten seconds back,
    # not slept for: make's times are to the second on some machines, and an
    # edit in the same second as the build was not newer than its object.
    # Not the edit set on instead: a time in the future, make skips linking.)
    past = time.time() - 10
    for top, dirs, files in os.walk(P):
        for name in files + dirs:
            if os.path.join(top, name) != t.path("fresh/main.cpp"):
                os.utime(os.path.join(top, name), (past, past), follow_symlinks=False)
    t.check("run again: built first, the edit in it", run(t, P, "buildsettle;buildrun;buildwait;buildtextwait:second run;builddump", n=2), "CMake: Build Test Clean Configure >Run app (last: 0)")
    t.check("a session keeps none of it (blit's default, not a choice)", run(t, P, "buildsettle;sessiondump").find("build\t") < 0, True)


def test_an_sdks_own_program_is_not_the_projects(t):
    # A Pico SDK project (its shape: the SDK's boot stage 2 an executable of
    # its own, made by a folder outside the project, linked first): only the
    # project's program is Run's, and while it is not built yet, the boot
    # stage's ELF is not taken for the firmware (a real first build said
    # "SRAM is 95% full: 12 bytes left of 252 bytes", the boot stage's).
    setup(t)
    t.tool("cmake")
    P = t.path("pico")
    t.write("sdk/boot/CMakeLists.txt", "add_executable(bs2_default stage.c)\n")
    t.write("sdk/boot/stage.c", "int main(void) { return 0; }\n")
    t.write("pico/CMakeLists.txt", "cmake_minimum_required(VERSION 3.20)\nset(CMAKE_EXECUTABLE_SUFFIX .elf)\nproject(blinky C)\nset(CMAKE_EXECUTABLE_SUFFIX .elf)\n"
                                   "macro(pico_sdk_init)\n  add_subdirectory(%s boot)\nendmacro()\npico_sdk_init()\nadd_executable(blinky main.c)\n" % t.path("sdk/boot"))
    t.write("pico/main.c", "int main(void) { return 0; }\n")
    os.makedirs(P + "/build/boot", exist_ok=True)
    run(t, P, "buildsettle;buildrun:Configure;buildwait")
    with open(P + "/build/boot/bs2_default.elf", "wb") as f:  # (an Arm ELF's header)
        f.write(struct.pack("<4s3B9x2H5I6H", b"\x7fELF", 1, 1, 1, 2, 40, 1, 0x20041F00, 0, 0, 0x05000000, 52, 32, 0, 40, 0, 0))
    got = run(t, P, "buildsettle;builddump", n=1).split(" (last")[0]
    t.check("the project's program alone, no flash of the boot stage", (">Run blinky" in got or "Run blinky" in got, "bs2_default" in got, "Board: Flash" in got), (True, False, False))


def test_another_folder_forgets_the_last(t):
    # Another folder opened in the same window: the last one's run
    # configuration (Debug's and Profile's program), its CMake Target and
    # Build type rows, are not this one's.
    setup(t)
    t.tool("cmake")
    for d, name in (("one", "first"), ("two", "second")):
        t.write(d + "/CMakeLists.txt", "cmake_minimum_required(VERSION 3.20)\nproject(%s C)\nadd_executable(%s main.c)\n" % (name, name))
        t.write(d + "/main.c", "int main(void) { return 0; }\n")
    one, two = t.path("one"), t.path("two")
    t.write("plain/Makefile", "all:\n\ttrue\n")
    got = run(t, one, "buildrun;buildwait;buildsettle;runconfdump;workdir:%s;buildsettle;runconfdump;workdir:%s;buildsettle;runconfdump" % (t.path("plain"), two), n=3)
    t.check("the first folder's program, then none in a folder without one, then the second's (never the first's there)", got,
            "Run first | debug: first in one | profile: first in one|none | debug:  in  | profile:  in |none | debug:  in  | profile:  in ")


def test_each_folder_of_a_session_builds_its_own(t):
    # A folder added beside the first in the session: with its file in
    # front, the Build tab and Run are its own tasks, named by its folder;
    # back on the first folder's file, the first's; the task chosen in
    # each folder is chosen again when the build comes back to it.
    setup(t)
    t.write("one/Makefile", "all:\n\ttrue\ntest:\n\ttrue\n")
    t.write("one/x.c", "int x;\n")
    t.write("fw/.blit/tasks.json", '{ "tasks": [\n  { "label": "Flash", "command": "echo flash" },\n  { "label": "Size", "command": "echo size" }\n] }\n')
    t.write("fw/main.c", "int main(void) { return 0; }\n")
    one, fw = t.path("one"), t.path("fw")
    add = "panel;lua:blit.run('Add a folder beside the project\u2026');text:fw;key:Return;key:Return;treewait;frame"
    script = (add + ";buildpanel;open:%s/x.c;buildsettle;builddump;builddump:heading;open:%s/main.c;buildsettle;builddump;builddump:heading;"
              "buildpanel;frame;key:Home;key:Down;key:space;frame;builddump;open:%s/x.c;buildsettle;builddump;"
              "buildpanel;frame;key:Home;key:Down;key:space;frame;builddump;open:%s/main.c;buildsettle;builddump;open:%s/x.c;buildsettle;builddump") % (one, fw, one, fw, one)
    # (Language servers off, with one for C that is not installed: nothing is said of servers, for either folder.)
    plain = t.write("plain.lua", PLAIN + 'blit.opt.lsp.servers.nope = { command = { "blit-no-such-server" }, languages = { "c" } }\n')
    out = run(t, one, script, init=plain, n=40, sep="\n").split("\n")
    t.check("servers off: none said missing, in either folder", [l for l in out if "language server" in l], [])
    got = [l for l in out if not l.startswith("blit: ")][-9:]
    t.check("the first folder's file in front: its tasks, named by it", got[:2], ["Make: >make make all make test compile_commands.json", "one\u2019s tasks  ~/one"])
    t.check("the added folder's file in front: its own", got[2:4], ["Tasks: >Flash Size", "fw\u2019s tasks  ~/fw"])
    t.check("a task chosen in each folder, chosen again when the build comes back to it", got[4:],
            ["Tasks: Flash >Size", "Make: >make make all make test compile_commands.json", "Make: make >make all make test compile_commands.json",
             "Tasks: Flash >Size", "Make: make >make all make test compile_commands.json"])
    t.check("one folder alone: named as before", run(t, one, "buildpanel;buildsettle;builddump:heading", init=plain), "In ~/one")


def test_init_luas_own(t):
    setup(t)
    folders(t)
    cargo = t.write(
        "cargo.lua",
        'blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.build.add("Cargo", {detect = "Cargo.toml", tasks = {{name = "Build", cmd = "cargo build", default = true}, "cargo test"}})\n',
    )
    t.check('blit.build.add: files and a list', run(t, t.path("rs"), "builddump", init=cargo), 'Cargo: >Build cargo test')
    fn = t.write(
        "fn.lua",
        "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
        'blit.build.add("Mine", {first = true,\n'
        '  detect = function(root, files) for _, f in ipairs(files) do if f.name == "Makefile" then return true end end end,\n'
        '  tasks = function(root, files) return {{name = "Hi", cmd = "echo hi from " .. #files}} end})\n'
        'blit.build.remove("Make")\n',
    )
    t.check('functions, first, and a built-in taken away', run(t, t.path("mk"), "lua:local t = blit.build.tasks() print(t[1].system .. ' ' .. t[1].cmd .. ' ' .. #t .. ' ' .. table.concat(blit.build.systems(), ','))", init=fn), 'blit: Mine echo hi from 1 1 Mine,ESP-IDF,Zephyr,PlatformIO,Arduino,MicroPython,CMake,Meson,Autotools,Ninja,Cargo,Veryl,SpinalHDL,Amaranth,Bazel,Python,MATLAB,just,pixi,Spack,ASIC flows,File')


def test_running(t):
    # Running: in the output terminal, how it ended.
    setup(t)
    folders(t)
    mk = t.path("mk")
    t.check("the Run button's task, to its end", run(t, mk, "buildrun;buildwait;builddump"), 'Make: >make make all make test make install make clean make fail compile_commands.json (last: 0)')
    t.check("a task that fails: its status, and it is the Run button's now", run(t, mk, "buildrun:make fail;buildwait;builddump"), 'Make: make make all make test make install make clean >make fail compile_commands.json (last: 2)')
    t.check('blit.build.run', run(t, mk, "lua:print(blit.build.run('make clean'), blit.build.run('no such'));buildwait;builddump"), 'Make: make make all make test make install >make clean make fail compile_commands.json (last: 0)')
    # A compilation database for a Makefile's project: compiledb from make's
    # dry run where it is installed, else Bear; neither, said so.
    fake = t.path("fakebin")
    os.makedirs(fake)
    t.write("fakebin/compiledb", '#!/bin/sh\necho "compiledb $*" > compiledb-ran.txt\necho \'[]\' > compile_commands.json\n', mode=0o755)
    got = run(t, mk, "buildrun:compile_commands.json;buildwait;builddump", env={"PATH": fake + os.pathsep + t.env["PATH"]})
    t.check("compile_commands.json for make: compiledb from its dry run", "%s | %s" % (got, read(mk + "/compiledb-ran.txt").strip()),
            "Make: make make all make test make install make clean make fail >compile_commands.json (last: 0) | compiledb -n make")
    os.remove(t.path("fakebin/compiledb"))
    # (The task runs in the login shell, whose own PATH may put a real
    # compiledb or Bear ahead of these.)
    e = dict(t.env, PATH=fake + os.pathsep + t.env["PATH"])
    shell = t.env.get("SHELL") or "/bin/sh"
    found = subprocess.run([shell, "-lc", "command -v compiledb || command -v bear"], env=e, capture_output=True, text=True).stdout.strip()
    if found:
        t.skip("this machine's login shell finds its own %s" % found)
    t.write("fakebin/bear", '#!/bin/sh\necho "bear $*" > bear-ran.txt\n', mode=0o755)
    got = run(t, mk, "buildrun:compile_commands.json;buildwait;builddump", env={"PATH": fake + os.pathsep + t.env["PATH"]})
    t.check("and Bear watching a build of everything where compiledb is not", "%s | %s" % (got, read(mk + "/bear-ran.txt").strip()),
            "Make: make make all make test make install make clean make fail >compile_commands.json (last: 0) | bear -- make -B")


ERRS = r"""e=$(printf '\033')
printf '%s[01m%s[Ksrc/a.c:3:9:%s[m%s[K %s[01;31m%s[Kerror: %s[m%s[K'"'"'x'"'"' undeclared\n' $e $e $e $e $e $e $e $e
printf '    3 | int c = x;\n      |         ^\n'
printf 'src/b.h:2:5: warning: unused [-Wunused]\nsrc/b.h:2:5: warning: unused [-Wunused]\n'
printf 'src/a.c:3:9: note: each undeclared identifier is reported only once\ng++: error: no input files\n'
printf '\r[1/2] Building C object a.o\033[K\r[2/2] Linking C executable p\033[K\r\n'
printf 'ninja: Entering directory `lib'"'"'\nFAILED: c.o\nc.c:4:3: error: bad\n'
printf 'make -C sub\nd.c:2:1: warning: in a folder make went into\n'
printf 'CMake Warning at cmake/x.cmake:2 (message):\n  look here\n\n\n'
printf 'Traceback (most recent call last):\n  File "%s/tool.py", line 2, in <module>\n    raise ValueError("boom")\nValueError: boom\n' "$(pwd -P)"
printf 'src/a.c:7:9: error: second\n'
exit 2
"""


def fb(t):
    """A fake build printing what compilers, CMake, Ninja, make and Python
    print (GCC's colours, Ninja's progress written over itself, a header's
    warning twice), its files there to go to."""
    f = t.path("fb")
    t.write("fb/src/a.c", "int a;\nint b;\nint c = x;\nint d;\nint e;\nint f;\nint g = y;\n")
    t.write("fb/src/b.h", "#pragma once\nint unused;\n")
    t.write("fb/lib/c.c", "\n\n\n  bad();\n")
    t.write("fb/sub/d.c", "one\ntwo\n")
    t.write("fb/cmake/x.cmake", 'cmake_minimum_required(VERSION 3.20)\nmessage(WARNING "look here")\n')
    t.write("fb/tool.py", 'import sys\nraise ValueError("boom")\n')
    t.write("fb/errs.sh", LAID_OUT + ERRS)
    t.write("fb/Makefile", "errors:\n\tsh errs.sh\nok:\n\techo fine\n")
    return f


def test_problems_a_build_reports(t):
    setup(t)
    f = fb(t)
    t.check("a build's problems: a file's together, in the order the files came", run(t, f, "buildrun:make errors;buildwait;problemsdump"), "button: ▶ make errors · 4 errors | make errors 7 · failed (exit 2) | file src/a.c | >E 3:9 'x' undeclared | E 7:9 second | file src/b.h | W 2:5 unused [-Wunused] | file lib/c.c | E 4:3 bad | file sub/d.c | W 2:1 in a folder make went into | file cmake/x.cmake | W 2 look here | file tool.py | E 2 ValueError: boom")
    shown = lambda script: rows(run(t, f, "buildrun:make errors;buildwait;" + script + ";problemsdump"))
    t.check("errors only: the warnings hidden, and said", run(t, f, "buildrun:make errors;buildwait;command:Show fewer kinds of problems;command:Show fewer kinds of problems;problemsdump"), "button: ▶ make errors · 4 errors | make errors 4 · failed (exit 2) | filter: errors only, hides 3 | file src/a.c | >E 3:9 'x' undeclared | E 7:9 second | file lib/c.c | E 4:3 bad | file tool.py | E 2 ValueError: boom")
    t.check("F8 passes over what is hidden", shown("command:Show fewer kinds of problems;command:Show fewer kinds of problems;key:F8;key:F8;key:F8"), "file src/a.c | E 3:9 'x' undeclared | E 7:9 second | file lib/c.c | >E 4:3 bad | file tool.py | E 2 ValueError: boom")
    t.check("a compiler's option hidden from the menu: the next one picked", shown("key:F8;key:F8;key:F8;key:cmd+shift+m;key:shift+F10;frame;contextpick:Hide -Wunused;frame").count("-Wunused"), 0)
    t.check('counted in the status bar', run(t, f, "buildrun:make errors;buildwait;frame;statusdump"), 'NORMAL untitled | × 4 ▲ 3 Ln 1, Col 1 Spaces: 4 LF Plain text')
    t.check('F8: the next problem, across files', run(t, f, "buildrun:make errors;buildwait;key:F8;key:F8;key:F8;frame;statusdump"), 'NORMAL src/b.h | × 4 ▲ 3 Ln 2, Col 5 Spaces: 4 LF C')
    t.check('and the Problems tab picks it', rows(run(t, f, "buildrun:make errors;buildwait;key:F8;key:F8;key:F8;problemsdump")), "file src/a.c | E 3:9 'x' undeclared | E 7:9 second | file src/b.h | >W 2:5 unused [-Wunused] | file lib/c.c | E 4:3 bad | file sub/d.c | W 2:1 in a folder make went into | file cmake/x.cmake | W 2 look here | file tool.py | E 2 ValueError: boom")
    t.check('Shift+F8 from the start: the last', re.sub(r" Python \d+\.\d+", "", run(t, f, "buildrun:make errors;buildwait;key:shift+F8;frame;statusdump")), 'NORMAL tool.py | × 4 ▲ 3 Ln 2, Col 1 Spaces: 4 LF Python')
    t.check('Cmd+click on a path:line in the output: from the folder Ninja went into', run(t, f, "buildrun:make errors;frame;buildwait;frame;termclick:c.c:4:3;frame;statusdump"), 'NORMAL lib/c.c | × 4 ▲ 3 Ln 4, Col 3 Spaces: 2 LF C')
    t.check('and on Python\'s File "path", line N (a long line, wrapped)', re.sub(r" Python \d+\.\d+", "", run(t, f, 'buildrun:make errors;frame;buildwait;frame;termclick:tool.py", line 2;frame;statusdump', size="1600x1200")), 'NORMAL tool.py | × 4 ▲ 3 Ln 2, Col 1 Spaces: 4 LF Python')
    t.check("Cmd+click on what is not a place: nothing opens (the click is the terminal's)", run(t, f, "buildrun:make errors;frame;buildwait;frame;termclick:Linking;frame;statusdump"), 'make errors | × 4 ▲ 3')
    t.check('the next run starts with none', run(t, f, "buildrun:make errors;buildwait;buildrun:make ok;buildwait;problemsdump"), 'button: ▶ make ok | file 0')


def test_a_failed_runs_first_problem(t):
    # A run that fails with its first problem scrolled off the top of its
    # output: the output scrolled back to show it, two rows under the top;
    # one that does well stays at its end. And the split's height as it
    # opens: terminal.split_height, a share or a number of rows.
    setup(t)
    f = fb(t)
    t.write("fb/long.sh", "echo compiling\necho 'src/a.c:3:9: error: boom'\nfor i in $(seq 1 80); do echo \"line $i\"; done\nexit 2\n")
    t.write("fb/fine.sh", "for i in $(seq 1 80); do echo \"line $i\"; done\n")
    t.write("fb/Makefile", "long:\n\t@sh long.sh\nfine:\n\t@sh fine.sh\n")
    got = run(t, f, "buildrun:make long;buildwait;frame;key:cmd+alt+Down;frame;termdump")
    # (The run failed: Problems shown beside, so the output is narrower than the rest's.)
    got = re.sub(r"^.*? @", "@", got)
    t.check("failed: scrolled back to its problem", "@3,N 4xN back 81 ended 2" if re.fullmatch(r"@3,[0-9]+ 4x[0-9]+ back 81 ended 2", got) else got, "@3,N 4xN back 81 ended 2")
    at_end = lambda got: re.sub(r"(@[0-9]+),[0-9]+ ", r"\1,N ", got)  # (after "[done in 52.3 ms]", however long that is)
    got = run(t, f, "buildrun:make fine;buildwait;frame;key:cmd+alt+Down;frame;termdump")
    t.check("done: at its end", re.sub(r"^.*? @", "@", at_end(got)), "@3,N 4x61 ended 0")
    rows12 = t.write("rows.lua", "blit.opt.terminal.split_height = 12\n")
    got = run(t, f, "buildrun:make fine;buildwait;frame;key:cmd+alt+Down;frame;termdump", init=rows12)
    t.check("12 rows", re.sub(r"^.*? @", "@", at_end(got)), "@11,N 12x61 ended 0")
    half = t.write("half.lua", "blit.opt.terminal.split_height = 0.5\n")
    got = run(t, f, "buildrun:make fine;buildwait;frame;key:cmd+alt+Down;frame;termdump", init=half)
    t.check("half", re.sub(r"^.*? @", "@", at_end(got)), "@7,N 8x61 ended 0")


def test_in_the_text(t):
    # Each problem underlined in its file, from its column over the word
    # there (the line's text where it gives none), the cursor's line's error
    # in words after it; moved as lines go in or out above, gone when its
    # own line is changed, and all gone at the next run.
    setup(t)
    f = fb(t)
    plain = t.write("plain.lua", PLAIN)
    a = f + "/src/a.c"
    # (A failed run shows Problems beside the text: the error's words need a wider window to be whole.)
    t.check("a build's problems underlined in their file", run(t, f, "buildrun:make errors;buildwait;open:%s;buildmarks" % a, init=plain), '3:9-9E 7:9-9E')
    t.check("the cursor's line: its error in words", run(t, f, "buildrun:make errors;buildwait;open:%s;frame;key:Down;key:Down;buildmarks" % a, init=plain, size="1400x700"), "3:9-9E 7:9-9E | 3: 'x' undeclared")
    t.check('a warning over its word', run(t, f, "buildrun:make errors;buildwait;open:%s/src/b.h;buildmarks" % f, init=plain), '2:5-10W')
    # Problems read from a file beside the run's: the run is still open, and so are its marks.
    t.write("fb/other.log", "elsewhere.c:1:1: error: not this file\n")
    t.check("problems read from a file: the run's marks kept", run(t, f, "buildrun:make errors;buildwait;open:%s;frame;problemsread:%s/other.log;buildwait;frame;buildmarks" % (a, f), init=plain), '3:9-9E 7:9-9E')
    t.check("no column: the line's text", run(t, f, "buildrun:make errors;buildwait;open:%s/cmake/x.cmake;buildmarks" % f, init=plain), '2:1-28W')
    t.check('a line put in above: they move down with their lines', run(t, f, "buildrun:make errors;buildwait;open:%s;frame;key:Return;buildmarks" % a, init=plain), '4:9-9E 8:9-9E')
    t.check("a line opened after one's text: it stays, the next moves", run(t, f, "buildrun:make errors;buildwait;open:%s;frame;key:Down;key:Down;key:End;key:Return;buildmarks" % a, init=plain), '3:9-9E 8:9-9E')
    t.check('its own line changed: that one gone', run(t, f, "buildrun:make errors;buildwait;open:%s;frame;key:Down;key:Down;key:End;key:Left;text:1;buildmarks" % a, init=plain), '7:9-9E')
    t.check('a line taken out above: up with their lines', run(t, f, "buildrun:make errors;buildwait;open:%s;frame;key:Down;key:shift+Down;key:Delete;buildmarks" % a, init=plain, size="1400x700"), "2:9-9E 6:9-9E | 2: 'x' undeclared")
    t.check('the next run: none', run(t, f, "buildrun:make errors;buildwait;open:%s;buildrun:make ok;buildwait;buildmarks" % a, init=plain), 'none')


def test_messages_over_lines(t):
    setup(t)
    f = fb(t)
    # Clang writing to a terminal (under make) wraps its message to the
    # terminal's width: a long path leaves none on the first line.
    t.write(
        "fb/wrapped.sh",
        r"""printf 'src/a.c:5:1: error: \n      use of undeclared identifier '"'"'x'"'"'\n    5 | int e;\n      | ^\n'
printf 'src/a.c:6:1: warning: no member named\n      '"'"'y'"'"' in '"'"'S'"'"'\n    6 | int f;\n'
printf 'src/a.c:7:1: error: not wrapped\n'
exit 2
""",
    )
    with open(f + "/Makefile", "a") as m:
        m.write("wrapped:\n\tsh wrapped.sh\n")
    # CMake's error in a module of its own: at the first frame of the call
    # stack under it that is in the project (relative, or under the folder).
    t.write(
        "fb/stack.sh",
        r"""printf 'CMake Error at /opt/cmake/Modules/CMakeDetermineHIPCompiler.cmake:210 (message):\n  Failed to find ROCm.\nCall Stack (most recent call first):\n  /opt/cmake/Modules/CMakeOther.cmake:3 (include)\n  CMakeLists.txt:9 (project)\n\n\n'
printf 'CMake Warning at /opt/cmake/Modules/Find.cmake:7 (message):\n  First.\n\n  Second.\nCall Stack (most recent call first):\n  FB/cmake/x.cmake:2 (find_package)\n\n'
printf 'CMake Error at cmake/x.cmake:2 (message):\n  In the project.\nCall Stack (most recent call first):\n  CMakeLists.txt:4 (include)\n\n'
printf 'CMake Error at /opt/cmake/Modules/Lone.cmake:1 (message):\n  No stack.\n\n-- Configuring incomplete, errors occurred!\n'
exit 1
""".replace("FB/", f + "/"),
    )
    with open(f + "/Makefile", "a") as m:
        m.write("stack:\n\tsh stack.sh\n")
        m.write("phantom:\n\t@echo \"program_source:26:30: error: use of undeclared identifier 'pulze'\"; exit 1\n")
    t.check("clang's message wrapped onto the lines under it: joined", run(t, f, "buildrun:make wrapped;buildwait;problemsdump"), "button: ▶ make wrapped · 2 errors | make wrapped 3 · failed (exit 2) | file src/a.c | >E 5:1 use of undeclared identifier 'x' | W 6:1 no member named 'y' in 'S' | E 7:1 not wrapped")
    # With no line numbers (Clang before 17, -fno-diagnostics-show-line-numbers)
    # the source line is printed as it is: one six spaces in, with the carets
    # under it, is not more of the message.
    t.write(
        "fb/snippet.sh",
        r"""printf 'src/b.c:3:16: error: no member named '"'"'yyy'"'"' in '"'"'S'"'"'\n      return s.yyy;\n             ~ ^\n'
printf 'src/b.c:6:11: warning: unused variable '"'"'u'"'"'\n      int u = 3;\n          ^\n'
printf 'src/b.c:8:7: error: \n      wrapped onto the next line\n      f(x);\n        ^\n'
exit 2
""",
    )
    with open(f + "/Makefile", "a") as m:
        m.write("snippet:\n\tsh snippet.sh\n")
    t.check('a source line six spaces in, with no line number: not joined', run(t, f, "buildrun:make snippet;buildwait;problemsdump"), "button: ▶ make snippet · 2 errors | make snippet 3 · failed (exit 2) | file src/b.c | >E 3:16 no member named 'yyy' in 'S' | W 6:11 unused variable 'u' | E 8:7 wrapped onto the next line")
    t.check("a problem whose file is nowhere (Metal's run-time program_source): counted and listed, F8 says it and goes nowhere", run(t, f, "buildrun:make phantom;buildwait;problemsdump;key:F8", n=3, sep="/") + "/", "button: ▶ make phantom · 1 error | make phantom 1 · failed (exit 2) | file program_source | >E 26:30 use of undeclared identifier 'pulze'/blit: Problem 1 of 1: use of undeclared identifier 'pulze'/")
    t.check("CMake's error in its own module: at the project's frame of its call stack", run(t, f, "buildrun:make stack;buildwait;problemsdump"), 'button: ▶ make stack · 3 errors | make stack 4 · failed (exit 2) | file CMakeLists.txt | >E 9 Failed to find ROCm. (from /opt/cmake/Modules/CMakeDetermineHIPCompiler.cmake:210) | file cmake/x.cmake | W 2 First. (from /opt/cmake/Modules/Find.cmake:7) | E 2 In the project. | file /opt/cmake/Modules/Lone.cmake | E 1 No stack.')


GCC = """In file included from inc/c.h:2,
                 from b.cpp:1:
inc/a.h: In function 'int f()':
inc/a.h:2:25: error: 'y' was not declared in this scope
    2 | inline int f() { return y; }
      |                         ^
b.cpp: In function 'int main()':
b.cpp:5:6: error: too many arguments to function 'void g()'
    5 |     g(1);
      |     ~^~~
b.cpp:2:6: note: declared here
    2 | void g();
      |      ^
b.cpp: In instantiation of 'void h(T) [with T = int]':
b.cpp:6:6:   required from here
    6 |     h(3);
      |     ~^~~
b.cpp:3:36: error: request for member 'nope' in 't', which is of non-class type 'int'
    3 | template <class T> void h(T t) { t.nope(); }
      |                                  ~~^~~~
"""
CLANG = """In file included from b.cpp:1:
In file included from ./inc/c.h:2:
./inc/a.h:2:25: error: use of undeclared identifier 'y'
    2 | inline int f() { return y; }
      |                         ^
b.cpp:5:5: error: no matching function for call to 'g'
    5 |     g(1);
      |     ^
b.cpp:2:6: note: candidate function not viable: requires 0 arguments, but 1 was provided
    2 | void g();
      |      ^
b.cpp:3:35: error: member reference base type 'int' is not a structure or union
    3 | template <class T> void h(T t) { t.nope(); }
      |                                  ~^~~~~
b.cpp:6:5: note: in instantiation of function template specialization 'h<int>' requested here
    6 |     h(3);
      |     ^
3 errors generated.
"""
OPEN_ALL = "key:cmd+shift+m;key:Right;key:Down;key:Down;key:Down;key:Right;key:Down;key:Down;key:Right;key:Down;key:Down"


def notes(t):
    """A compiler's notes: b.cpp below, and what g++-16 and Apple clang 21 print for it."""
    t.write("notes/inc/a.h", "#pragma once\ninline int f() { return y; }\n")
    t.write("notes/inc/c.h", '#pragma once\n#include "a.h"\n')
    t.write("notes/b.cpp", '#include "inc/c.h"\nvoid g();\ntemplate <class T> void h(T t) { t.nope(); }\nint main() {\n    g(1);\n    h(3);\n}\n')
    t.write("notes/gcc.txt", GCC)
    t.write("notes/clang.txt", CLANG)
    t.write("notes/Makefile", "gcc:\n\t@cat gcc.txt; exit 1\nclang:\n\t@cat clang.txt; exit 1\n")
    return t.path("notes")


def test_a_compilers_notes(t):
    # A compiler's notes, the include chain before its problem and GCC's
    # instantiation context: the problem's notes, shown under it in the
    # Problems tab once it is opened (Right; Left closes it). Real output, as
    # g++-16 (Homebrew GCC 16.2.0) and Apple clang 21.0.0 print it for b.cpp
    # below (on macOS, not to a terminal).
    setup(t)
    n = notes(t)
    t.check("GCC's notes, include chain and instantiation: under their problems, shut (a triangle says so)", run(t, n, "buildrun:make gcc;buildwait;problemsdump"), "button: ▶ make gcc · 3 errors | make gcc 3 · failed (exit 2) | file inc/a.h | >▸E 2:25 'y' was not declared in this scope | file b.cpp | ▸E 5:6 too many arguments to function 'void g()' | ▸E 3:36 request for member 'nope' in 't', which is of non-class type 'int'")
    t.check("opened (Right on each, Down through them): the header's chain, the note, the instantiation", rows(run(t, n, "buildrun:make gcc;buildwait;%s;problemsdump" % OPEN_ALL)), "file inc/a.h | ▾E 2:25 'y' was not declared in this scope |   c.h:2 included here |   b.cpp:1 included here | file b.cpp | ▾E 5:6 too many arguments to function 'void g()' |   2:6 declared here | ▾E 3:36 request for member 'nope' in 't', which is of non-class type 'int' |   In instantiation of 'void h(T) [with T = int]' | >  6:6 required from here")
    t.check("Clang's: its chain a line each, its instantiation a note", rows(run(t, n, "buildrun:make clang;buildwait;%s;problemsdump" % OPEN_ALL)), "file inc/a.h | ▾E 2:25 use of undeclared identifier 'y' |   b.cpp:1 included here |   c.h:2 included here | file b.cpp | ▾E 5:5 no matching function for call to 'g' |   2:6 candidate function not viable: requires 0 arguments, but 1 was provided | ▾E 3:35 member reference base type 'int' is not a structure or union | >  6:5 in instantiation of function template specialization 'h<int>' requested here")
    t.check('Enter on a note: its place', run(t, n, "buildrun:make gcc;buildwait;key:cmd+shift+m;key:Right;key:Down;key:Return;frame;statusdump"), 'NORMAL inc/c.h | × 3 ▲ 0 Ln 2, Col 1 Spaces: 4 LF C++')
    t.check('Right on an open problem: its first note; Left: back to the problem', rows(run(t, n, "buildrun:make gcc;buildwait;key:cmd+shift+m;key:Right;key:Right;key:Down;key:Left;problemsdump")), "file inc/a.h | >▾E 2:25 'y' was not declared in this scope |   c.h:2 included here |   b.cpp:1 included here | file b.cpp | ▸E 5:6 too many arguments to function 'void g()' | ▸E 3:36 request for member 'nope' in 't', which is of non-class type 'int'")
    t.check('and Left again shuts it: Down goes on to the next problem', rows(run(t, n, "buildrun:make gcc;buildwait;key:cmd+shift+m;key:Right;key:Down;key:Left;key:Left;key:Down;problemsdump")), "file inc/a.h | ▸E 2:25 'y' was not declared in this scope | file b.cpp | >▸E 5:6 too many arguments to function 'void g()' | ▸E 3:36 request for member 'nope' in 't', which is of non-class type 'int'")
    t.check('F8 goes through the problems, not their notes', run(t, n, "buildrun:make gcc;buildwait;%s;key:Escape;key:F8;key:F8;frame;statusdump" % OPEN_ALL), 'NORMAL b.cpp | × 3 ▲ 0 Ln 5, Col 6 Spaces: 4 LF C++')


def test_clicks_on_a_problem(t):
    # A click on a problem's triangle opens it (and again shuts it), where a
    # click on the rest of its row goes to it; a click on a note goes to its place.
    setup(t)
    n = notes(t)
    info = subprocess.run([t.binary, "--offscreen", "1000x700", "--info"], env=dict(t.env, BLIT_INIT=t.path("init.lua")), stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, timeout=60).stdout
    scale, cw_px, ch_px = re.search(r"at scale ([0-9.]+), cell ([0-9]+) x ([0-9]+) px", info).groups()
    scale, cw_px, ch_px = float(scale), int(cw_px), int(ch_px)
    # (Where the frame puts the panel: its rows counted from its top.)
    lay = drive.Layout(t.once("workdir:%s;frame;buildrun:make gcc;buildwait;key:cmd+shift+m;frame;layoutdump" % n, size="1000x700"))
    px, py = lay.panel[0], lay.panel[2]
    at_row = lambda r: py + int((r * ch_px + ch_px * 3 / 4) / scale)  # (the mouse goes by points, the cells by pixels)
    cw = int(cw_px / scale)
    y3, y4 = at_row(3), at_row(4)
    before_b = lambda got: rows(got).split(" | file b.cpp")[0]
    t.check('a click on the triangle: its notes shown', before_b(run(t, n, "buildrun:make gcc;buildwait;key:cmd+shift+m;frame;click:%d,%d;release;frame;problemsdump" % (px + 2, y3))), "file inc/a.h | >▾E 2:25 'y' was not declared in this scope |   c.h:2 included here |   b.cpp:1 included here")
    t.check('and again: hidden', before_b(run(t, n, "buildrun:make gcc;buildwait;key:cmd+shift+m;frame;click:%d,%d;release;frame;click:%d,%d;release;frame;problemsdump" % (px + 2, y3, px + 2, y3))), "file inc/a.h | >▸E 2:25 'y' was not declared in this scope")
    t.check('a click on a note: its place', run(t, n, "buildrun:make gcc;buildwait;key:cmd+shift+m;frame;click:%d,%d;release;frame;click:%d,%d;release;frame;statusdump" % (px + 2, y3, px + cw * 12, y4)), 'NORMAL inc/c.h | × 3 ▲ 0 Ln 2, Col 1 Spaces: 4 LF C++')
    t.check('a click on the rest of the row: the problem', run(t, n, "buildrun:make gcc;buildwait;key:cmd+shift+m;frame;click:%d,%d;release;frame;statusdump" % (px + cw * 12, y3)), 'NORMAL inc/a.h | × 3 ▲ 0 Ln 2, Col 25 Spaces: 4 LF C++')


def test_cmake_build_type_and_target(t):
    # CMake's build type and target, chosen in the Build tab (Enter on each,
    # a list; the Options row is below them):
    # Release, then the target app of the folder's own (CMake's help lists
    # them); Build configures with the type and builds that target alone.
    cmake = t.tool("cmake")
    setup(t)
    tt = t.path("types")
    t.write("types/CMakeLists.txt", "cmake_minimum_required(VERSION 3.20)\nproject(two C)\nadd_executable(app app.c)\nadd_executable(tool tool.c)\n")
    t.write("types/app.c", "int main(void) { return 0; }\n")
    t.write("types/tool.c", "int main(void) { return 0; }\n")
    subprocess.run([cmake, "-S", ".", "-B", "build"], cwd=tt, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    out = t.once(
        "workdir:%s;frame;key:cmd+shift+u;builddump;frame;key:Up;key:Up;key:Up;key:Return;key:Down;key:Down;key:Return;key:Down;key:Return;buildwait;finddump;key:Down;key:Return;frame;buildrun:Build;buildwait;builddump" % tt,
        tt + "/CMakeLists.txt",
        size="1000x700",
    )
    got = "".join(l + "/" for l in out[-2:])
    cache = re.search(r"(?m)^CMAKE_BUILD_TYPE:STRING=(.*)$", read(tt + "/build/CMakeCache.txt"))
    got = "%s %s %s" % (got, cache.group(1) if cache else "", ls(tt + "/build", ("app", "tool")))
    t.check('CMake: the build type and a target chosen, and built so', got, 'pick [] 3 : >all app tool/CMake: >Build Test Clean Configure Run app Run tool (last: 0)/ Release app ')
    if shutil.which("ninja"):
        tn = t.path("types-ninja")
        t.write("types-ninja/CMakeLists.txt", "cmake_minimum_required(VERSION 3.20)\nproject(two C)\nadd_library(core STATIC core.c)\nadd_executable(app app.c)\nadd_subdirectory(sub)\n")
        t.write("types-ninja/sub/CMakeLists.txt", "add_executable(tool ../app.c)\n")
        t.write("types-ninja/app.c", "int main(void) { return 0; }\n")
        t.write("types-ninja/core.c", "int core(void) { return 0; }\n")
        subprocess.run([cmake, "-S", ".", "-B", "build", "-G", "Ninja"], cwd=tn, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        t.check('with Ninja: the executables of the top folder too (its help has phony names alone)', run(t, tn, "key:cmd+shift+u;builddump;frame;key:Up;key:Up;key:Return;buildwait;finddump"), 'pick [] 4 : >all core tool app')
    # The targets are listed on a thread of their own (on another machine
    # the listing is a round trip): a slow cmake does not hold the window,
    # and the picker opens once they are listed. (Its second is the slowness
    # under test.)
    t.write("slow/cmake", '#!/bin/sh\nsleep 1\nexec "%s" "$@"\n' % cmake, 0o755)
    # (Built, the folder's executables are Run tasks, the first of them the
    # Run button's: the Target row is six above it.)
    up_to_target = ";".join(["key:Up"] * 6)
    out = t.once("workdir:%s;buildsettle;frame;key:cmd+shift+u;builddump;frame;%s;key:Return;finddump;buildwait;finddump" % (tt, up_to_target), size="1000x700", env={"PATH": t.path("slow") + os.pathsep + t.env["PATH"]})
    t.check('a slow listing of the targets: the window not held, the picker opened after', "".join(l + "/" for l in out[-2:]), 'closed/pick [] 3 : >all app tool/')
    # No cmake to list them with (the user's shell keeps the PATH it is
    # given, which has none): said, not "CMake did not list the targets".
    bare = t.path("bare")
    os.system('. "%s/without.sh" && without "%s" cmake' % (t.here, bare))
    plainsh = t.write("plainsh", '#!/bin/sh\nshift\nexec /bin/sh -c "$@"\n', 0o755)
    got = run(t, tt, "buildsettle;key:cmd+shift+u;builddump;frame;%s;key:Return;buildwait" % up_to_target, env={"SHELL": plainsh, "PATH": bare})
    t.check("no cmake to list the targets: said", got, "blit: cmake is not installed on %s" % t.machine)
    # A preset project: the target chosen is built (after the preset's name).
    tp = t.path("types-preset")
    for f in ("CMakeLists.txt", "app.c", "tool.c"):
        t.write("types-preset/" + f, read(tt + "/" + f))
    t.write("types-preset/CMakePresets.json", '{"version": 3, "configurePresets": [{"name": "dev", "binaryDir": "${sourceDir}/build/${presetName}"}], "buildPresets": [{"name": "dev", "configurePreset": "dev"}]}\n')
    subprocess.run([cmake, "--preset", "dev"], cwd=tp, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    got = run(t, tp, "key:cmd+shift+u;builddump;frame;key:Up;key:Up;key:Up;key:Return;buildwait;key:Down;key:Return;frame;buildrun:Build (dev);buildwait;builddump")
    t.check("a preset's build: the target chosen, and built so", "%s %s" % (got, ls(tp + "/build/dev", ("app", "tool"))), 'CMake: Configure (dev) >Build (dev) (last: 0) app ')


MESON_TARGETS = """[
{"name": "util", "type": "static library", "defined_in": "@/meson.build", "filename": ["@/build/libutil.a"], "extra_files": [], "target_sources": [{"language": "c", "sources": ["@/util.c"], "generated_sources": []}]},
{"name": "app", "type": "executable", "defined_in": "@/meson.build", "filename": ["@/build/app"], "extra_files": [], "target_sources": [{"language": "c", "sources": ["@/app.c", "@/both.c"], "generated_sources": []}]},
{"name": "tool", "type": "executable", "defined_in": "@/meson.build", "filename": ["@/build/tool"], "extra_files": [], "target_sources": [{"language": "c", "sources": ["@/tool.c", "@/both.c"], "generated_sources": []}]}]"""


def meson_folder(t):
    """A folder Meson 1.13 set up (what it wrote of its targets), and a stand-in for it that says what it was asked."""
    setup(t)
    m = t.path("mes")
    t.write("mes/meson.build", "project('two', 'c')\nutil = static_library('util', 'util.c')\nexecutable('app', 'app.c', 'both.c', link_with: util)\nexecutable('tool', 'tool.c', 'both.c')\n")
    for f in ("util.h", "util.c", "both.c", "lone.c"):
        t.write("mes/" + f, "int %s;\n" % f[0])
    for f in ("app.c", "tool.c"):
        t.write("mes/" + f, "int main(void) { return 0; }\n")
    t.write("mes/build/meson-private/x", "")
    t.write("mes/build/meson-info/intro-targets.json", MESON_TARGETS.replace("@", m))
    t.write("mesbin/meson", '#!/bin/sh\nprintf "%%s\\n" "$*" >> "%s"\n' % t.path("meson.txt"), 0o755)
    t.env["PATH"] = t.path("mesbin") + os.pathsep + t.env["PATH"]
    return m


def asked(t):
    """What the stand-in was asked, and forgotten."""
    p = t.path("meson.txt")
    got = " / ".join(read(p).splitlines()) if os.path.exists(p) else ""
    if os.path.exists(p):
        os.remove(p)
    return got


def test_meson_build_type_and_target(t):
    # Meson's build type and target, as CMake's are: a list each in the
    # Build tab, kept for the project, put into its tasks' commands.
    m = meson_folder(t)
    types = "key:cmd+shift+u;builddump;frame;key:Up;key:Up;key:Return;finddump"
    got = run(t, m, types)
    t.check("its types", got, "pick [] 6 : >The project's own  (chosen) debug debugoptimized release minsize plain")
    got = run(t, m, "key:cmd+shift+u;builddump;frame;key:Up;key:Return;buildwait;finddump")
    t.check("its targets, from what it wrote when it was set up", got, "pick [] 4 : >all util app tool")
    run(t, m, "key:cmd+shift+u;builddump;frame;key:Up;key:Up;key:Return;key:Down;key:Down;key:Down;key:Return;frame;key:Down;key:Return;buildwait;key:Down;key:Down;key:Return;frame")
    asked(t)
    run(t, m, "buildrun:Build;buildwait")
    t.check("kept, and built so", asked(t), "configure build --buildtype=release / compile -C build app")
    run(t, m, "buildrun:Clean;buildwait")
    t.check("a clean: of it all", asked(t), "compile -C build --clean")


def test_the_target_of_the_file_in_front(t):
    m = meson_folder(t)
    this = "command:Build the target of the file in front;buildwait;frame"

    def built(f, then=""):
        out = t.once("workdir:%s;buildsettle;frame;%s%s" % (m, this, then), m + "/" + f, size="1000x700")
        return " ".join([asked(t)] + [l for l in out if l.startswith(("blit: No ", "pick "))])

    t.check("Meson: a source's", built("util.c"), "compile -C build util")
    t.check("a header's: that of the source of its name", built("util.h"), "compile -C build util")
    t.check("a source of two: which", built("both.c", ";finddump;key:Down;key:Return;frame;buildwait"), "compile -C build tool pick [] 2 : >app  (executable) tool  (executable)")
    t.check("a source of none", built("lone.c"), " blit: No target builds lone.c, nor a source of its name")
    t.check("the Target row is as it was", (run(t, m, "buildrun:Build;buildwait"), asked(t))[1], "compile -C build")

    cmake = t.tool("cmake")
    c = t.path("own")
    t.write("own/CMakeLists.txt", "cmake_minimum_required(VERSION 3.20)\nproject(two C)\nadd_library(core STATIC src/core.c include/named.h)\nadd_executable(app app.c)\nadd_executable(tool tool.c)\n")
    for f in ("src/core.c", "include/named.h"):
        t.write("own/" + f, "int c;\n")
    for f in ("app.c", "tool.c"):
        t.write("own/" + f, "int main(void) { return 0; }\n")
    target = "workdir:%s;buildsettle;frame;%s;builddump" % (c, this)
    out = t.once(target, c + "/app.c", size="1000x700")
    t.check("CMake, not configured: said", "blit: Configure the project first: its targets are the build folder's" in out, True)
    subprocess.run([cmake, "-S", ".", "-B", "build"], cwd=c, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    t.once(target, c + "/app.c", size="1000x700")
    t.check("CMake (asked what it has, which configures it again): a source's, and nothing else", ls(c + "/build", ("app", "tool", "libcore.a")), "app ")
    t.once(target, c + "/include/named.h", size="1000x700")
    t.check("a header its target names", ls(c + "/build", ("app", "tool", "libcore.a")), "app libcore.a ")


def test_the_sanitizers_reports(t):
    # The sanitizers' reports, as a program run prints them: AddressSanitizer
    # (its first frame the system's, the next the program's own), UBSan's
    # runtime error, ThreadSanitizer's race, LeakSanitizer's leaks (each a
    # problem); and a program really built with AddressSanitizer, run.
    setup(t)
    s = t.path("san")
    t.write("san/a.c", "#include <stdlib.h>\nint main(void)\n{\n    int* p = malloc(4 * sizeof(int));\n    return p[4];\n}\n")
    t.write("san/t.c", "int f(void);\nint g(void);\nint h(void);\n")
    t.write(
        "san/reports.sh",
        LAID_OUT
        + r"""printf '=================================================================\n==4242==ERROR: AddressSanitizer: heap-buffer-overflow on address 0x602000000014 at pc 0x1 bp 0x2 sp 0x3\n'
printf 'READ of size 4 at 0x602000000014 thread T0\n    #0 0x7fff in memcpy (/usr/lib/libc.so.6+0x10)\n    #1 0x5555 in main S/a.c:5:12\n    #2 0x5556 in start (/usr/lib/dyld+0x20)\n'
printf 'SUMMARY: AddressSanitizer: heap-buffer-overflow S/a.c:5:12 in main\n'
printf 'S/t.c:2:5: runtime error: signed integer overflow: 2147483647 + 1 cannot be represented in type int\n'
printf '==================\nWARNING: ThreadSanitizer: data race (pid=77)\n  Write of size 4 at 0x7b04 by thread T1:\n    #0 f S/t.c:1:5 (t+0x12)\n  Previous read of size 4 at 0x7b04 by main thread:\n    #0 g S/t.c:2:5 (t+0x34)\nSUMMARY: ThreadSanitizer: data race S/t.c:1:5 in f\n'
printf '==9==ERROR: LeakSanitizer: detected memory leaks\n\nDirect leak of 64 byte(s) in 1 object(s) allocated from:\n    #0 0x1 in malloc (/usr/lib/libasan.so+0x9)\n    #1 0x2 in h S/t.c:3:5\n\nIndirect leak of 8 byte(s) in 1 object(s) allocated from:\n    #0 0x1 in malloc (/usr/lib/libasan.so+0x9)\n    #1 0x3 in main S/a.c:3:5\nSUMMARY: AddressSanitizer: 72 byte(s) leaked in 2 allocation(s).\n'
exit 1
""".replace("S/", s + "/"),
    )
    t.write("san/Makefile", "reports:\n\tsh reports.sh\nasan:\n\tcc -g -O0 -fsanitize=address -o a a.c && env -u ASAN_OPTIONS ./a\n")  # (blit's own options, in a sanitizer's build, send the report to a file)
    after_run = lambda got: re.sub(r"^button: [^|]*\| [^|]*\| ", "", got)
    t.check("the sanitizers' reports: where in the program's own code, and what (each with its stack's frames, shut)", after_run(run(t, s, "buildrun:make reports;buildwait;problemsdump")), 'file a.c | >▸E 5:12 AddressSanitizer: heap-buffer-overflow: READ of size 4 | ▸E 3:5 LeakSanitizer: detected memory leaks: Indirect leak of 8 byte(s) in 1 object(s) | file t.c | E 2:5 runtime error: signed integer overflow: 2147483647 + 1 cannot be represented in type int | ▸E 1:5 ThreadSanitizer: data race: Write of size 4 | ▸E 3:5 LeakSanitizer: detected memory leaks: Direct leak of 64 byte(s) in 1 object(s)')
    t.check("opened: every frame, a heading over each stack, a leak's own stack", after_run(
            run(
                t,
                s,
                "buildrun:make reports;buildwait;key:cmd+shift+m;key:Right;key:Down;key:Down;key:Down;key:Down;key:Down;key:Right;key:Down;key:Down;key:Down;key:Down;key:Right;key:Down;key:Down;key:Down;key:Down;key:Down;key:Right;problemsdump",
            )
        ), 'file a.c | ▾E 5:12 AddressSanitizer: heap-buffer-overflow: READ of size 4 |   READ of size 4 thread T0 |   #0 memcpy (/usr/lib/libc.so.6+0x10) |   5:12 #1 main |   #2 start (/usr/lib/dyld+0x20) | ▾E 3:5 LeakSanitizer: detected memory leaks: Indirect leak of 8 byte(s) in 1 object(s) |   #0 malloc (/usr/lib/libasan.so+0x9) |   3:5 #1 main | file t.c | E 2:5 runtime error: signed integer overflow: 2147483647 + 1 cannot be represented in type int | ▾E 1:5 ThreadSanitizer: data race: Write of size 4 |   Write of size 4 by thread T1 |   1:5 #0 f |   Previous read of size 4 by main thread |   2:5 #0 g | >▾E 3:5 LeakSanitizer: detected memory leaks: Direct leak of 64 byte(s) in 1 object(s) |   #0 malloc (/usr/lib/libasan.so+0x9) |   3:5 #1 h')
    probe = subprocess.run(["cc", "-fsanitize=address", "-x", "c", "-o", "/dev/null", "-"], cwd=s, input="int main(void){return 0;}\n", text=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    if probe.returncode == 0:
        got = after_run(run(t, s, "buildrun:make asan;buildwait;problemsdump"))
        got = re.sub(r"E 5:[0-9]* ", "E 5 ", got)  # (a column, or none, as the symbolizer has it)
        t.check('a program built with AddressSanitizer, run: its report read', got, 'file a.c | >▸E 5 AddressSanitizer: heap-buffer-overflow: READ of size 4')


def test_bare_names(t):
    # On macOS ASan symbolises with atos, into bare names: each the project's
    # one file of that name, wherever it is.
    setup(t)
    a = t.path("asanbare")
    t.write("asanbare/src/ring.cpp", "1\n2\n3\n4\nvoid push(double);\n")
    t.write("asanbare/tests/test_ring.cpp", "1\n2\nint main() {}\n")
    t.write(
        "asanbare/report.sh",
        LAID_OUT
        + r"""printf '==1==ERROR: AddressSanitizer: heap-buffer-overflow on address 0x1 at pc 0x1 bp 0x2 sp 0x3\nWRITE of size 8 at 0x1 thread T0\n'
printf '    #0 0x1 in ring::push(double) ring.cpp:5\n    #1 0x2 in main test_ring.cpp:3\n    #2 0x3 in start (dyld:arm64e+0x1)\n'
printf 'SUMMARY: AddressSanitizer: heap-buffer-overflow ring.cpp:5 in ring::push(double)\n'
exit 1
""",
    )
    t.write("asanbare/Makefile", "asan:\n\tsh report.sh\n")
    t.check("a bare name: the project's file of it", run(t, a, "buildrun:make asan;buildwait;problemsdump"), 'button: ▶ make asan · 1 error | make asan 1 · failed (exit 2) | file src/ring.cpp | >▸E 5 AddressSanitizer: heap-buffer-overflow: WRITE of size 8')
    t.check('F8 goes there', run(t, a, "buildrun:make asan;buildwait;key:F8;frame;statusdump"), 'NORMAL src/ring.cpp | × 1 ▲ 0 Ln 5, Col 1 Spaces: 4 LF C++')
    # (A failed run shows Problems beside the output: a window with room for the frame's line whole.)
    t.check("and Cmd+click on another frame's", run(t, a, "buildrun:make asan;frame;buildwait;frame;termclick:test_ring.cpp:3;frame;statusdump", size="1400x900"), 'NORMAL tests/test_ring.cpp | × 1 ▲ 0 Ln 3, Col 1 Spaces: 4 LF C++')


RACE_C = """#include <pthread.h>
#include <stdio.h>

int counter;

static void bump(void) { counter++; }

static void* worker(void* arg) {
    (void)arg;
    bump();
    return NULL;
}

int main(void) {
    pthread_t a, b;
    pthread_create(&a, NULL, worker, NULL);
    pthread_create(&b, NULL, worker, NULL);
    pthread_join(a, NULL);
    pthread_join(b, NULL);
    printf("%d\\n", counter);
    return 0;
}
"""
HEAP_C = """#include <stdlib.h>

static int last(int* v, int n) { return v[n]; }

int main(void) {
    int* v = malloc(4 * sizeof(int));
    for (int i = 0; i < 4; ++i) v[i] = i;
    int x = last(v, 4);
    free(v);
    return x;
}
"""
RACE_MAC = """==================
WARNING: ThreadSanitizer: data race (pid=77554)
  Write of size 4 at 0x0001007ec000 by thread T2:
    #0 bump race.c:6 (race:arm64+0x100000780)
    #1 worker race.c:10 (race:arm64+0x10000073c)

  Previous write of size 4 at 0x0001007ec000 by thread T1:
    #0 bump race.c:6 (race:arm64+0x100000780)
    #1 worker race.c:10 (race:arm64+0x10000073c)

  Location is global 'counter' at 0x0001007ec000 (race+0x100008000)

  Thread T2 (tid=13477301, running) created by main thread at:
    #0 pthread_create <null> (libclang_rt.tsan_osx_dynamic.dylib:arm64e+0x33bac)
    #1 main race.c:17 (race:arm64+0x1000006a8)

  Thread T1 (tid=13477300, finished) created by main thread at:
    #0 pthread_create <null> (libclang_rt.tsan_osx_dynamic.dylib:arm64e+0x33bac)
    #1 main race.c:16 (race:arm64+0x100000690)

SUMMARY: ThreadSanitizer: data race race.c:6 in bump
==================
2
ThreadSanitizer: reported 1 warnings
"""
RACE_LIN = """==================
WARNING: ThreadSanitizer: data race (pid=153459)
  Read of size 4 at 0x562e1a301064 by thread T2:
    #0 bump @DIR@/race.c:6 (race+0x11ec) (BuildId: 4c88c9be284ec0ac009da024f791b809167a904b)
    #1 worker @DIR@/race.c:10 (race+0x1234) (BuildId: 4c88c9be284ec0ac009da024f791b809167a904b)
    #2 <null> <null> (libtsan.so.2+0x557e9) (BuildId: fad1b3f53c846e11570baa72e153cca909e3f7d2)

  Previous write of size 4 at 0x562e1a301064 by thread T1:
    #0 bump @DIR@/race.c:6 (race+0x1204) (BuildId: 4c88c9be284ec0ac009da024f791b809167a904b)
    #1 worker @DIR@/race.c:10 (race+0x1234) (BuildId: 4c88c9be284ec0ac009da024f791b809167a904b)
    #2 <null> <null> (libtsan.so.2+0x557e9) (BuildId: fad1b3f53c846e11570baa72e153cca909e3f7d2)

  Location is global 'counter' of size 4 at 0x562e1a301064 (race+0x4064)

  Thread T2 (tid=153462, running) created by main thread at:
    #0 pthread_create <null> (libtsan.so.2+0x616c9) (BuildId: fad1b3f53c846e11570baa72e153cca909e3f7d2)
    #1 main @DIR@/race.c:17 (race+0x12a5) (BuildId: 4c88c9be284ec0ac009da024f791b809167a904b)

  Thread T1 (tid=153461, finished) created by main thread at:
    #0 pthread_create <null> (libtsan.so.2+0x616c9) (BuildId: fad1b3f53c846e11570baa72e153cca909e3f7d2)
    #1 main @DIR@/race.c:16 (race+0x1288) (BuildId: 4c88c9be284ec0ac009da024f791b809167a904b)

SUMMARY: ThreadSanitizer: data race @DIR@/race.c:6 in bump
==================
2
ThreadSanitizer: reported 1 warnings
"""
HEAP_MAC = """=================================================================
==77556==ERROR: AddressSanitizer: heap-buffer-overflow on address 0x602000000940 at pc 0x0001045746dc bp 0x00016b88a300 sp 0x00016b88a2f8
READ of size 4 at 0x602000000940 thread T0
    #0 0x0001045746d8 in last heap.c:3
    #1 0x000104574644 in main heap.c:8
    #2 0x00018cae4d78 in start+0x19f8 (dyld:arm64e+0x31d78)

0x602000000940 is located 0 bytes after 16-byte region [0x602000000930,0x602000000940)
allocated by thread T0 here:
    #0 0x000104ebd274 in malloc+0x78 (libclang_rt.asan_osx_dynamic.dylib:arm64e+0x41274)
    #1 0x00010457458c in main heap.c:6
    #2 0x00018cae4d78 in start+0x19f8 (dyld:arm64e+0x31d78)

SUMMARY: AddressSanitizer: heap-buffer-overflow heap.c:3 in last
"""
HEAP_LIN = """=================================================================
==153463==ERROR: AddressSanitizer: heap-buffer-overflow on address 0x7b7f749e0020 at pc 0x55cd3a9e91e4 bp 0x7fff4b26af90 sp 0x7fff4b26af80
READ of size 4 at 0x7b7f749e0020 thread T0
    #0 0x55cd3a9e91e3 in last @DIR@/heap.c:3
    #1 0x55cd3a9e9272 in main @DIR@/heap.c:8
    #2 0x7f5f75c27780  (/usr/lib/libc.so.6+0x27780) (BuildId: 6961407ef2e7877eabf5ed8c5a39aea9de7194c1)
    #3 0x7f5f75c278b8 in __libc_start_main (/usr/lib/libc.so.6+0x278b8) (BuildId: 6961407ef2e7877eabf5ed8c5a39aea9de7194c1)
    #4 0x55cd3a9e90b4 in _start (@DIR@/heap+0x10b4) (BuildId: f7b92652f5329f7ee6aa7c6893319b1f54644afe)

0x7b7f749e0020 is located 0 bytes after 16-byte region [0x7b7f749e0010,0x7b7f749e0020)
allocated by thread T0 here:
    #0 0x7f5f7612c0c1 in malloc (/usr/lib/libasan.so.8+0x12c0c1) (BuildId: b8a4241051a1621937fdc46e867ba7ecb56d96ea)
    #1 0x55cd3a9e91f9 in main @DIR@/heap.c:6
    #2 0x7f5f75c27780  (/usr/lib/libc.so.6+0x27780) (BuildId: 6961407ef2e7877eabf5ed8c5a39aea9de7194c1)
    #3 0x7f5f75c278b8 in __libc_start_main (/usr/lib/libc.so.6+0x278b8) (BuildId: 6961407ef2e7877eabf5ed8c5a39aea9de7194c1)
    #4 0x55cd3a9e90b4 in _start (@DIR@/heap+0x10b4) (BuildId: f7b92652f5329f7ee6aa7c6893319b1f54644afe)

SUMMARY: AddressSanitizer: heap-buffer-overflow @DIR@/heap.c:3 in last
"""


def test_real_sanitizer_reports(t):
    # Real reports, as the programs below print them when built with clang's
    # -fsanitize=thread and -fsanitize=address (Apple clang 21.0.0, macOS: bare
    # names, by atos) and with GCC's (gcc 16.2.1, Arch Linux: full paths, here
    # the folder's in place of the one they were built in). A race is one
    # problem, its two accesses' stacks (and the threads' making) its notes.
    setup(t)
    rs = t.path("realsan")
    t.write("realsan/race.c", RACE_C)
    t.write("realsan/heap.c", HEAP_C)
    t.write("realsan/race.mac.txt", RACE_MAC)
    t.write("realsan/race.lin.txt", RACE_LIN)
    t.write("realsan/heap.mac.txt", HEAP_MAC)
    t.write("realsan/heap.lin.txt", HEAP_LIN)
    t.write("realsan/race.lin.out", RACE_LIN.replace("@DIR@", rs))
    t.write("realsan/heap.lin.out", HEAP_LIN.replace("@DIR@", rs))
    t.write("realsan/Makefile", "tsan:\n\t@cat race.mac.txt; exit 1\ntsan-gcc:\n\t@cat race.lin.out; exit 1\nasan:\n\t@cat heap.mac.txt; exit 1\nasan-gcc:\n\t@cat heap.lin.out; exit 1\n")
    opened = "buildwait;key:cmd+shift+m;key:Right;problemsdump"
    t.check("ThreadSanitizer's race (clang, macOS): one problem, both accesses' stacks and the threads' under it", run(t, rs, "buildrun:make tsan;" + opened), 'button: ▶ make tsan · 1 error | make tsan 1 · failed (exit 2) | file race.c | >▾E 6 ThreadSanitizer: data race: Write of size 4 |   Write of size 4 by thread T2 |   6 #0 bump |   10 #1 worker |   Previous write of size 4 by thread T1 |   6 #0 bump |   10 #1 worker |   Thread T2 (tid=13477301, running) created by main thread at |   #0 pthread_create <null> (libclang_rt.tsan_osx_dynamic.dylib:arm64e+0x33bac) |   17 #1 main |   Thread T1 (tid=13477300, finished) created by main thread at |   #0 pthread_create <null> (libclang_rt.tsan_osx_dynamic.dylib:arm64e+0x33bac) |   16 #1 main')
    t.check("and GCC's (Linux): its build ids left out", run(t, rs, "buildrun:make tsan-gcc;" + opened), 'button: ▶ make tsan-gcc · 1 error | make tsan-gcc 1 · failed (exit 2) | file race.c | >▾E 6 ThreadSanitizer: data race: Read of size 4 |   Read of size 4 by thread T2 |   6 #0 bump |   10 #1 worker |   #2 <null> <null> (libtsan.so.2+0x557e9) |   Previous write of size 4 by thread T1 |   6 #0 bump |   10 #1 worker |   #2 <null> <null> (libtsan.so.2+0x557e9) |   Thread T2 (tid=153462, running) created by main thread at |   #0 pthread_create <null> (libtsan.so.2+0x616c9) |   17 #1 main |   Thread T1 (tid=153461, finished) created by main thread at |   #0 pthread_create <null> (libtsan.so.2+0x616c9) |   16 #1 main')
    t.check("AddressSanitizer's (clang, macOS): the access's stack, and the allocation's", run(t, rs, "buildrun:make asan;" + opened), 'button: ▶ make asan · 1 error | make asan 1 · failed (exit 2) | file heap.c | >▾E 3 AddressSanitizer: heap-buffer-overflow: READ of size 4 |   READ of size 4 thread T0 |   3 #0 last |   8 #1 main |   #2 start+0x19f8 (dyld:arm64e+0x31d78) |   allocated by thread T0 here |   #0 malloc+0x78 (libclang_rt.asan_osx_dynamic.dylib:arm64e+0x41274) |   6 #1 main |   #2 start+0x19f8 (dyld:arm64e+0x31d78)')
    t.check("and GCC's (Linux): a frame with no name, its module", run(t, rs, "buildrun:make asan-gcc;" + opened), 'button: ▶ make asan-gcc · 1 error | make asan-gcc 1 · failed (exit 2) | file heap.c | >▾E 3 AddressSanitizer: heap-buffer-overflow: READ of size 4 |   READ of size 4 thread T0 |   3 #0 last |   8 #1 main |   #2 (/usr/lib/libc.so.6+0x27780) |   #3 __libc_start_main (/usr/lib/libc.so.6+0x278b8) |   #4 _start (~/realsan/heap+0x10b4) |   allocated by thread T0 here |   #0 malloc (/usr/lib/libasan.so.8+0x12c0c1) |   6 #1 main |   #2 (/usr/lib/libc.so.6+0x27780) |   #3 __libc_start_main (/usr/lib/libc.so.6+0x278b8) |   #4 _start (~/realsan/heap+0x10b4)')
    t.check("Enter on the other access's frame: there", run(t, rs, "buildrun:make tsan;buildwait;key:cmd+shift+m;key:Right;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Return;frame;statusdump"), 'NORMAL race.c | × 1 ▲ 0 Ln 10, Col 1 Spaces: 4 LF C')
    t.write("notes.txt", "one\ntwo\n")
    got = run(
        t,
        t.path("none"),
        "open:%s;frame;term;frame;termwait:$;text:echo ../notes.txt:2:3: h''ere;key:Return;termwait:here;frame;termclick:notes.txt:2;frame;statusdump" % t.path("notes.txt"),
        env={"BLIT_TERM_SHELL": "exec env PS1='$ ' /bin/sh -i"},
        size="1400x900",  # (room in the status bar for the indent with Linux's larger cells and the path in full)
    )
    t.check("Cmd+click in any terminal (a shell's)", re.sub(r" (Spaces: [0-9]+|Tabs) LF", " LF", re.sub(r"NORMAL [^ ]*notes\.txt", "NORMAL notes.txt", got)), 'NORMAL notes.txt | Ln 2, Col 3 LF Plain text')  # (the indent: there where the path leaves room)


VIVADO = """Parsing XDC File [TF/ip/clk_wiz/clk_wiz.xdc] for cell 'clk_wiz/inst'
Parsing XDC File [TF/constrs/top.xdc]
Finished Parsing XDC File [TF/constrs/top.xdc]
------------------------------------------------------------------------------------------------
| Design Timing Summary
| ---------------------
------------------------------------------------------------------------------------------------

    WNS(ns)      TNS(ns)  TNS Failing Endpoints  TNS Total Endpoints      WHS(ns)      THS(ns)  THS Failing Endpoints  THS Total Endpoints     WPWS(ns)     TPWS(ns)  TPWS Failing Endpoints  TPWS Total Endpoints
    -------      -------  ---------------------  -------------------      -------      -------  ---------------------  -------------------     --------     --------  ----------------------  --------------------
     -0.842      -12.375                     31                  845        0.124        0.000                      0                  845        4.020        0.000                       0                   412


Timing constraints are not met.
"""


def last(got):
    """builddump's: how the last run went, and what it came to."""
    return re.sub(r"^.*(\(last: )", r"\1", got)


def test_test_frameworks_sizes_and_timing(t):
    # Test frameworks' output, sizes and timing, as a task prints them: each
    # failure a problem at its place, and what the run came to on its task's
    # row. tests/output has the real output of each: GoogleTest 1.17.0, Catch2
    # 3.8.1, doctest 2.4.12 and Unity 2.6.1 programs (one test passing, one
    # failing, one skipped) built with GCC 16 on Linux (Apple clang 21 gave
    # the same); CTest 4.5 on macOS; arm-none-eabi-size and ld
    # --print-memory-usage (binutils 2.40, Debian 12's gcc-arm-none-eabi
    # 12.2) of a firmware linked twice, the second with 120 more bytes of
    # table; nextpnr-ice40 0.11.1 (hdlc/nextpnr) placing a small design at
    # 12 MHz and at 400 MHz. Vivado is not on either machine: its timing
    # summary below is the shape its documentation (UG906, UG835's
    # report_timing_summary) gives, with made-up figures.
    setup(t)
    o = os.path.join(t.here, "output")
    tf = t.path("tf")
    os.makedirs(tf + "/constrs")
    mk = "".join('%s:\n\t@cat "%s/%s.txt"; exit 1\n' % (k, o, k) for k in ("gtest", "catch2", "doctest", "unity", "ctest", "size-arm", "nextpnr-pass"))
    mk += 'fw:\n\t@if [ -e .built ]; then cat "%s/ld-memory-bigger.txt"; else cat "%s/ld-memory.txt"; touch .built; fi\n' % (o, o)
    mk += 'once:\n\t@if [ -e .ran ]; then echo nothing to say; else cat "%s/unity.txt"; touch .ran; fi\n' % o
    mk += "pnr:\n\t./nextpnr-ice40 --hx1k --package tq144 --json blink.json --pcf blink.pcf --freq 400 --asc blink.asc\nnopcf:\n\t@./nextpnr-ice40\nvivado:\n\t@cat vivado.txt\nbatch:\n\t@cat batch.txt\n"
    t.write("tf/Makefile", mk)
    t.write("tf/nextpnr-ice40", '#!/bin/sh\ncat "%s/nextpnr-fail.txt"\nexit 1\n' % o, 0o755)
    t.write("tf/vivado.txt", VIVADO.replace("TF/", tf + "/"))
    t.write("tf/batch.txt", VIVADO.replace("TF/", tf + "/").replace("Timing constraints are not met.\n", ""))
    t.check('GoogleTest: each failure at its place, the test and its expectation', run(t, tf, "buildrun:make gtest;buildwait;problemsdump"), 'button: ▶ make gtest · 2 errors | make gtest 2 · failed (exit 2) | file tests/gtest_math.cpp | >E 9 Expected equality of these values: add(1, 2); Which is: 3; 4 (Math.Breaks) | E 10 Value of: add(2, 2) == 5; Actual: false; Expected: true; two and two (Math.Breaks)')
    t.check("and its count on the task's row", last(run(t, tf, "buildrun:make gtest;buildwait;builddump")), '(last: 2) (1 passed, 1 failed, 1 skipped)')
    t.check('Catch2: the expression and its expansion', run(t, tf, "buildrun:make catch2;buildwait;problemsdump"), 'button: ▶ make catch2 · 2 errors | make catch2 2 · failed (exit 2) | file tests/catch_math.cpp | >E 10 CHECK( x == 4 ); with expansion: 3 == 4 (breaks on purpose) | E 11 REQUIRE( add(2, 2) == 5 ); with expansion: 4 == 5 (breaks on purpose)')
    t.check("and Catch2's count", last(run(t, tf, "buildrun:make catch2;buildwait;builddump")), '(last: 2) (1 passed, 1 failed, 1 skipped)')
    t.check("doctest's failures, with their values", run(t, tf, "buildrun:make doctest;buildwait;problemsdump"), 'button: ▶ make doctest · 2 errors | make doctest 2 · failed (exit 2) | file tests/doctest_math.cpp | >E 10 CHECK( add(1, 2) == 4 ) is NOT correct! values: CHECK( 3 == 4 ) (breaks on purpose) | E 11 REQUIRE_EQ( add(2, 2), 5 ) is NOT correct! values: REQUIRE_EQ( 4, 5 ) (breaks on purpose)')
    t.check("and doctest's count", last(run(t, tf, "buildrun:make doctest;buildwait;builddump")), '(last: 2) (1 passed, 1 failed, 1 skipped)')
    t.check("Unity's failure", run(t, tf, "buildrun:make unity;buildwait;problemsdump"), 'button: ▶ make unity · 1 error | make unity 1 · failed (exit 2) | file tests/test_unity.c | >E 12 Expected 4 Was 3 (test_breaks)')
    t.check("and Unity's count", last(run(t, tf, "buildrun:make unity;buildwait;builddump")), '(last: 2) (1 passed, 1 failed, 1 skipped)')
    t.check("CTest's count, from its line for each test (the one skipped its own count calls passed)", last(run(t, tf, "buildrun:make ctest;buildwait;builddump")), '(last: 2) (1 passed, 1 failed, 1 skipped)')
    t.check('on the Run button too, where it has room', run(t, tf, "buildrun:make unity;buildwait;problemsdump", size="3000x700"), 'button: ▶ make unity · 1 error · 1 passed, 1 failed, 1 skipped | make unity 1 · failed (exit 2) | file tests/test_unity.c | >E 12 Expected 4 Was 3 (test_breaks)')
    t.check('what a run came to', last(run(t, tf, "buildrun:make once;buildwait;builddump")), '(last: 0) (1 passed, 1 failed, 1 skipped)')
    t.check('gone when the task runs again and says nothing of it', last(run(t, tf, "buildrun:make once;buildwait;builddump")), '(last: 0)')
    t.check("arm-none-eabi-size's table", last(run(t, tf, "buildrun:make size-arm;buildwait;builddump")), '(last: 2) (text 4.0 KB, data 4 B, bss 3 KB)')
    t.check("the linker's memory regions, and the change since the task's last run", last(run(t, tf, "buildrun:make fw;buildwait;buildrun:make fw;buildwait;builddump")), '(last: 0) (FLASH 4.1 KB / 256 KB (1.6%) +120 B, RAM 3.0 KB / 64 KB (4.7%))')
    t.check('(kept for the session: nothing to set the first run after a start against)', last(run(t, tf, "buildrun:make fw;buildwait;builddump")), '(last: 0) (FLASH 4.1 KB / 256 KB (1.6%), RAM 3.0 KB / 64 KB (4.7%))')
    t.check("nextpnr's clock, after routing, and its slack", last(run(t, tf, "buildrun:make nextpnr-pass;buildwait;builddump")).startswith('(last: 2) (clk 122.7 MHz, slack +75.19 ns'), True)
    t.check("and once its output is read for what it came to, its use too", last(run(t, tf, "buildrun:make nextpnr-pass;buildwait;resultswait;builddump")), '(last: 2) (clk 122.7 MHz, slack +75.19 ns \u00b7 LUT 8.0%)')
    t.check('a clock that misses', last(run(t, tf, "buildrun:make pnr;buildwait;resultswait;builddump")), '(last: 2) (clk 122.7 MHz, slack -5.65 ns \u00b7 LUT 8.0%)')
    t.check("an error (nextpnr stopped for it) at the constraints file make echoed nextpnr's command with", run(t, tf, "buildrun:make pnr;buildwait;problemsdump"), "button: ▶ make pnr · 1 error | make pnr 1 · failed (exit 2) | file blink.pcf | >E 1 Timing not met: clock 'clk' at 122.73 MHz, 400.00 MHz asked for (slack -5.65 ns)")
    t.check("with none named: under the tool's name", run(t, tf, "buildrun:make nopcf;buildwait;problemsdump"), "button: ▶ make nopcf · 1 error | make nopcf 1 · failed (exit 2) | file nextpnr | >E 1 Timing not met: clock 'clk' at 122.73 MHz, 400.00 MHz asked for (slack -5.65 ns)")
    t.check("Vivado's: at the project's constraints file (not an IP's), an error", run(t, tf, "buildrun:make vivado;buildwait;problemsdump"), 'button: ▶ make vivado · 1 error | make vivado 1 · done | file constrs/top.xdc | >E 1 Timing constraints are not met: WNS -0.842 ns, TNS -12.375 ns (31 failing endpoints)')
    t.check("Vivado's batch flow, which does not say so: read from its summary", run(t, tf, "buildrun:make batch;buildwait;problemsdump"), 'button: ▶ make batch · 1 error | make batch 1 · done | file constrs/top.xdc | >E 1 Timing constraints are not met: WNS -0.842 ns, TNS -12.375 ns (31 failing endpoints)')
    t.check('and its summary', last(run(t, tf, "buildrun:make vivado;buildwait;builddump")), '(last: 0) (WNS -0.842 ns, TNS -12.375 ns, WHS +0.124 ns)')


def files_in(path):
    """Every file under the folder, ./ before each, sorted as C sorts, a space after each."""
    out = []
    for root, _, names in os.walk(path):
        for n in names:
            out.append("./" + os.path.relpath(os.path.join(root, n), path))
    return "".join(f + " " for f in sorted(out, key=lambda s: s.encode()))


def test_pytests_count(t):
    # pytest's last line, as a task prints it: with its rules, and quiet (-q).
    setup(t)
    t.write("py/Makefile", "loud:\n\t@echo '=========== 1 failed, 2 passed, 1 skipped, 3 warnings, 1 error in 75.02s (0:01:15) ==========='; exit 1\nquiet:\n\t@echo '3 passed, 1 xfailed in 0.12s'\nnone:\n\t@echo '============ no tests ran in 0.01s ============'\n")
    for how, want in (("loud", "(last: 2) (2 passed, 2 failed, 1 skipped)"), ("quiet", "(last: 0) (3 passed, 1 skipped)"), ("none", "(last: 0)")):
        t.check("pytest's count, " + how, last(run(t, t.path("py"), "buildrun:make %s;buildwait;builddump" % how)), want)


def test_new_projects(t):
    setup(t)
    none = t.path("none")
    p = t.path("projects")
    t.write("projects/taken/x", "")
    t.check('the New project tab: C++ first, with its fields', run(t, none, "newproject;startdump"), 'new project: kind=C++ name= where=~/Dev git=on | target=Program std=23 libraries= tests=CTest warnings=Standard sanitizers=Address + undefined tuning=Portable lto=false openmp=false pymodule=None generator=Ninja presets=true clangd=true tidy=false format=None readme=true configure=true | at 0')
    t.check('keys: down to Builds, a choice along', run(t, none, "newproject;key:Down;key:Down;key:Down;key:Down;key:Right;key:Right;projectdump"), 'kind=C++ name= where=~/Dev git=on | target=Shared library std=23 libraries= tests=CTest warnings=Standard sanitizers=Address + undefined tuning=Portable lto=false openmp=false pymodule=None generator=Ninja presets=true install=true clangd=true tidy=false format=None readme=true configure=true | at 4')
    t.check('a field shown only for some values: Install rules, for a library', run(t, none, "newproject;key:Down;key:Down;key:Down;key:Down;key:Left;projectdump"), 'kind=C++ name= where=~/Dev git=on | target=Header-only library std=23 libraries= tests=CTest warnings=Standard sanitizers=Address + undefined tuning=Portable lto=false openmp=false pymodule=None generator=Ninja presets=true install=true clangd=true tidy=false format=None readme=true configure=true | at 4')
    t.check('no name', run(t, none, "newproject;projectcreate;projectwait;projectdump"), 'kind=C++ name= where=~/Dev git=on | target=Program std=23 libraries= tests=CTest warnings=Standard sanitizers=Address + undefined tuning=Portable lto=false openmp=false pymodule=None generator=Ninja presets=true clangd=true tidy=false format=None readme=true configure=true | at 0 | error: It needs a name first.')
    t.check('a folder that is there', run(t, none, "newproject;project:where=%s;project:name=taken;projectcreate;projectwait;startdump" % p), 'new project: kind=C++ name=taken where=~/projects git=on | target=Program std=23 libraries= tests=CTest warnings=Standard sanitizers=Address + undefined tuning=Portable lto=false openmp=false pymodule=None generator=Ninja presets=true clangd=true tidy=false format=None readme=true configure=true | at 0 | error: ~/projects/taken is there already.')
    t.check('made: the start screen goes, its main file is open', run(t, none, "newproject;project:where=%s;project:libraries=fmt zlib;project:configure=false;project:git=false;project:name=app;projectcreate;projectwait;frame;statusdump" % p), 'NORMAL src/main.cpp | Ln 1, Col 1 Spaces: 4 LF C++')
    t.check(
        "New project again after one is made: its name not offered again, the form at its kind",
        run(t, none, "newproject;project:where=%s;project:configure=false;project:git=false;project:name=again;key:Down;key:Down;projectcreate;projectwait;frame;key:cmd+alt+n;frame;projectdump" % p).split(" | ")[0::2],
        ["kind=C++ name= where=~/projects git=off", "at 0"],
    )
    t.check('the files: headers in include/, sources in src/', files_in(p + "/app"), './.clangd ./CMakeLists.txt ./CMakePresets.json ./README.md ./include/app/app.hpp ./src/app.cpp ./src/main.cpp ./tests/test_app.cpp ./vcpkg.json ')
    t.check('vcpkg: the toolchain, fmt by its usage notes (the first way), zlib by none', "".join(l + "|" for l in read(p + "/app/CMakeLists.txt").splitlines() if re.search(r'fmt|zlib|TOOLCHAIN_FILE "', l)), '  set(CMAKE_TOOLCHAIN_FILE "$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake" CACHE FILEPATH "vcpkg\'s toolchain")|find_package(fmt CONFIG REQUIRED)|target_link_libraries(app_core PUBLIC fmt::fmt)|# zlib: vcpkg says what to find_package and link (target_link_libraries(app_core PUBLIC ...)) when it installs it.|')
    t.check('vcpkg.json', re.sub(r"[ \n]", "", read(p + "/app/vcpkg.json")), '{"name":"app","version-string":"0.1.0","dependencies":["fmt","zlib"]}')
    t.check('C with make: made, git init run, and the Build tab has it', run(t, none, "newproject;project:where=%s;project:kind=C;project:build=Make;project:name=cm;projectcreate;projectwait;buildwait;builddump" % p), 'Make: >make make all make run make test make release make clean compile_commands.json (last: 0)')
    t.check('git init', "git" if os.path.isdir(p + "/cm/.git") else "no .git", 'git')
    t.check('and it builds, and its test passes', run(t, p + "/cm", "buildrun:make test;buildwait;builddump"), 'Make: make make all make run >make test make release make clean compile_commands.json (last: 0)')
    t.check('Python: a script with pip', run(t, none, "newproject;project:where=%s;project:kind=Python;project:manager=pip;project:type=Script;project:install=false;project:name=tool;projectcreate;projectwait;projectdump" % p), 'kind=Python name=tool where=~/projects git=on | manager=pip type=Script python=3.13 backend_pip=hatchling deps= ruff=true types=mypy readme=true install=false | at 0 | made ~/projects/tool')
    run(t, none, "newproject;project:where=%s;project:kind=HIP;project:configure=false;project:git=false;project:name=stencil;projectcreate;projectwait" % p)
    got = run(t, p + "/stencil", "builddump")
    db = re.search(r"(?m)^ *CompilationDatabase: (.*)$", read(p + "/stencil/.clangd"))
    t.check('HIP: the Run button builds debug (no ASan: its locals readable under rocgdb), the preset it configures and .clangd reads', "%s | %s" % (got, db.group(1) if db else ""), 'CMake: Configure (debug) Configure (release) Configure (ci) >Build (debug) Build (release) Build (ci) Test (debug) Test (release) Test (ci) | build/debug')

    t.write("notes.txt", "notes\n")
    t.check('New project (Cmd+Option+N) once a file is open: the form, in a tab of its own', run(t, none, "open:%s;frame;key:cmd+alt+n;frame;startdump" % t.path("notes.txt")), 'new project: kind=C++ name= where=~/Dev git=on | target=Program std=23 libraries= tests=CTest warnings=Standard sanitizers=Address + undefined tuning=Portable lto=false openmp=false pymodule=None generator=Ninja presets=true clangd=true tidy=false format=None readme=true configure=true | at 0')
    t.check("and Esc there: the start screen's Start tab", run(t, none, "open:%s;frame;key:cmd+alt+n;frame;key:Escape;frame;startdump" % t.path("notes.txt")).split(" o:")[0], 'start n:New file >p:New project…')


def test_microcontroller_projects(t):
    # New Project's Arduino, PlatformIO and Zephyr: a board of the table
    # (mcuboards.hpp) in the file its tool reads it from, found by its name or chip.
    p, none = t.path("mcus"), t.path("none")
    os.makedirs(p, exist_ok=True)
    os.makedirs(none, exist_ok=True)

    def make(kind, name, board):
        got = t.once("workdir:%s;frame;newproject;project:where=%s;project:kind=%s;project:git=false;project:board=%s;project:name=%s;projectcreate;projectwait;frame;tabsdump" % (none, p, kind, board, name))
        return got[-1]

    t.check("Arduino: made, its sketch open", make("Arduino", "uno", "Arduino Uno R3"), "uno.ino")
    t.check("its files", files_in(p + "/uno"), "./.blit/run.json ./.clangd ./README.md ./sketch.yaml ./uno.ino ")
    t.check("the board", read(p + "/uno/sketch.yaml"), "default_fqbn: arduino:avr:uno\n")
    t.check("the Build tab has it at once", "Arduino: Build" in run(t, p + "/uno", "buildwait;builddump").replace(">", ""), True)
    t.check("flashed by its boot loader", run(t, p + "/uno", "buildwait;flashdump"), "uno on the board: tool avrdude | board  | cable  | interface arduino | target  | device  | address  | bitstream ")
    t.check("PlatformIO: made, main.cpp open", make("PlatformIO", "teensy", "Teensy 4.1"), "main.cpp")
    t.check("its environment", read(p + "/teensy/platformio.ini"), "[env:teensy41]\nplatform = teensy\nboard = teensy41\nframework = arduino\nmonitor_speed = 115200\n")
    t.check("Zephyr: made, main.c open", make("Zephyr", "zeph", "Nordic nRF52840 DK"), "main.c")
    t.check("its files", files_in(p + "/zeph"), "./.clangd ./CMakeLists.txt ./README.md ./prj.conf ./src/main.c ")
    t.check("Build is for its board", "Zephyr: >Build " in run(t, p + "/zeph", "buildwait;builddump"), True)
    # The Board row searches by name or chip.
    form = "newproject;project:where=%s;project:kind=Zephyr;projectwait;" % p + "key:Down;" * 4
    got = t.once("workdir:%s;frame;%stext:nrf5340;frame;key:Return;frame;projectdump" % (none, form))
    t.check("a board found by its chip", " board=Nordic nRF5340 DK " in got[-1], True)


def samd_elf():
    """An Arduino SAMD sketch's ELF, small: its first segment is at 0x0 and
    holds the file's own header; its code, a section, is at 0x2000."""
    e = bytearray(0x2008 + 2 * 40)
    e[0:52] = b"\x7fELF\x01\x01\x01" + b"\x00" * 9 + struct.pack("<HHIIIIIHHHHHH", 2, 40, 1, 0x2001, 52, 0x2008, 0x05000200, 52, 32, 1, 40, 2, 0)
    e[52:84] = struct.pack("<IIIIIIII", 1, 0, 0, 0, 0x2008, 0x2008, 5, 0x10000)
    e[0x2000:0x2008] = b"thecode!"
    e[0x2030:0x2058] = struct.pack("<IIIIIIIIII", 0, 1, 6, 0x2000, 0x2000, 8, 0, 0, 4, 0)
    return bytes(e)


def test_flashed_past_the_boot_loader(t):
    # bossac writes from the flash's start unless it is told where: a SAMD
    # sketch goes where its code is, not where its ELF's first segment
    # says, which is the boot loader's place. And avrdude is not started on
    # a port that is not there: for a Mega's boot loader it would not stop.
    P = t.path("samd")
    port = t.path("port")
    t.write("port", "")
    for tool in ("bossac", "avrdude"):
        t.write("bin/" + tool, '#!/bin/sh\necho "%s $*" >> "%s"\n' % (tool, t.path("ran")), 0o755)
    t.env["HOME"] = t.path("home")  # (a Mac's login shell puts the system's folders first)
    t.env["SHELL"] = "/bin/sh"
    t.write("home/.profile", 'PATH="%s:$PATH"\n' % t.path("bin"))
    env = {"PATH": t.path("bin") + os.pathsep + os.environ["PATH"]}

    def flash(board):
        t.write("ran", "")
        t.write("samd/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "fw.elf", "board": %s } ] }\n' % board)
        said = t.once("workdir:%s;frame;buildsettle;command:Flash the board;flashwait;buildwait;frame;toastdump" % P, env=env, cwd=P)
        return read(t.path("ran")).replace(port, "PORT"), " ".join(said)

    os.makedirs(P + "/.blit")
    with open(P + "/fw.elf", "wb") as f:
        f.write(samd_elf())
    ran, said = flash('{ "chip": "ATSAMD21G18A", "flash": "bossac", "serial": { "port": "%s" } }' % port)
    t.check("a SAMD21's sketch: at its code's address", ran, "bossac -a -p PORT -e -w -v -R -o 0x2000 fw.bin\n")
    t.check("the .bin made begins with the code", open(P + "/fw.bin", "rb").read(), b"thecode!")
    ran, said = flash('{ "chip": "ATmega2560", "flash": { "tool": "avrdude", "interface": "wiring" }, "serial": { "port": "/dev/blit-no-such-port" } }')
    t.check("a port that is not there: avrdude not started, and said", (ran, "No /dev/blit-no-such-port: the board is not plugged in there" in said), ("", True))


def test_new_board_projects(t):
    # The boards' kinds and MATLAB's: what each writes, and that blit reads
    # it back as made (the board, its flash tool, the Build tab's tasks).
    setup(t)
    none = t.path("none")
    p = t.path("boards")
    os.makedirs(p, exist_ok=True)

    def make(kind, name, extra=""):
        return run(t, none, "newproject;project:where=%s;project:kind=%s;project:git=false%s;project:name=%s;projectcreate;projectwait;frame;statusdump" % (p, kind, extra, name)).split(" | ")[0].split()[-1]

    t.check("FPGA: made, its top open", make("FPGA", "blinky"), "src/top.sv")
    t.check("its files", files_in(p + "/blinky"), "./.blit/run.json ./.blit/sim.json ./.blit/sim/icarus/files.f ./.blit/tasks.json ./Makefile ./README.md ./build.tcl ./constraints/basys3.xdc ./files.f ./src/top.sv ./tb/top_tb.sv ")
    t.check("the Basys 3's clock and LEDs", sum(1 for l in read(p + "/blinky/constraints/basys3.xdc").splitlines() if "PACKAGE_PIN" in l), 33)
    t.check("Run programs the bitstream with openFPGALoader; make builds it", run(t, p + "/blinky", "buildwait;builddump;flashdump", n=2, sep="\n"),
            "Tasks: Simulate | Run: >blinky | Make: make make bit make test make lint make clean\nblinky: tool openfpgaloader | board basys3 | cable  | interface  | target  | device  | address  | bitstream build/top.bit")
    if shutil.which("iverilog") and shutil.which("vvp"):
        got = subprocess.run(["make", "-s", "test"], cwd=p + "/blinky", capture_output=True, text=True)
        t.check("and its testbench passes (Icarus), its waves written", (got.returncode, [l for l in got.stdout.splitlines() if not l.startswith("VCD info")][:1], os.path.exists(p + "/blinky/build/top_tb.vcd")), (0, ["PASS"], True))
        t.check("the Build tab's Simulate passes, and its waves open as it ends", run(t, p + "/blinky", "buildwait;buildrun:Simulate;buildwait;settle;frame;tabsdump"), "top_tb.vcd")
        bench = read(p + "/blinky/tb/top_tb.sv")
        t.write(p + "/blinky/tb/top_tb.sv", bench.replace('"PASS"', '"ERROR: the LEDs"'))
        got = subprocess.run(["make", "-s", "test"], cwd=p + "/blinky", capture_output=True, text=True)
        t.check("an ERROR the testbench prints fails make test", (got.returncode != 0, "ERROR: the LEDs" in got.stdout), (True, True))
    if shutil.which("verilator"):
        got = subprocess.run(["make", "-s", "lint"], cwd=p + "/blinky", capture_output=True, text=True)
        t.check("and Verilator's lint finds nothing", (got.returncode, [l for l in got.stderr.splitlines() if l.startswith("%")]), (0, []))
    t.check("Verilog, no testbench", make("FPGA", "plain", ";project:hdl=Verilog;project:sim=None;project:lint=false"), "src/top.v")
    t.check("its files", files_in(p + "/plain"), "./.blit/run.json ./Makefile ./README.md ./build.tcl ./constraints/basys3.xdc ./files.f ./src/top.v ")

    # Another board, every peripheral it has: its part and pins, the top's
    # ports for them, its testbench; and one with a 12 MHz clock, no
    # switches, in Verilog.
    t.check("Nexys A7, all of it: made", make("FPGA", "nexys", ";project:board=Nexys A7-100T;project:p_btn=true;project:p_seg=true;project:p_uart=true;project:p_vga=true;project:p_pmod=true"), "src/top.sv")
    xdc = read(p + "/nexys/constraints/nexys_a7.xdc")
    t.check("its pins: clock, 16 switches and LEDs, 5 buttons, 7 + 1 + 8 for the display, the UART's 2, VGA's 14, the Pmod's 8",
            sum(1 for l in xdc.splitlines() if "PACKAGE_PIN" in l), 1 + 16 + 16 + 5 + 16 + 2 + 14 + 8)
    t.check("a 1.8 V bank's switch as the master file has it", "set_property -dict { PACKAGE_PIN T8  IOSTANDARD LVCMOS18 } [get_ports {sw[8]}]" in xdc, True)
    top = read(p + "/nexys/src/top.sv")
    for port in ("input  logic [4:0]  btn", "output logic [6:0]  seg", "output logic [7:0]  an", "input  logic        uart_rx", "output logic [3:0]  vga_r", "output logic [7:0]  pmod"):
        t.check("the top's port: " + port, port in top, True)
    t.check("the build's part and constraints", [l for l in read(p + "/nexys/build.tcl").splitlines() if l.startswith(("set part", "set_part", "read_xdc"))], ["set part xc7a100tcsg324-1", "set_part $part", "read_xdc constraints/nexys_a7.xdc"])
    t.check("programmed as that board", '"board": "nexys_a7_100"' in read(p + "/nexys/.blit/run.json"), True)
    make("FPGA", "cmod", ";project:board=Cmod A7-35T;project:hdl=Verilog;project:p_btn=true;project:p_uart=true")
    top = read(p + "/cmod/src/top.v")
    t.check("Cmod A7: no switches; its clock's half second; the buttons on the LEDs", ("sw" in top.split(");")[0], "HALF = 6000000" in top, "assign led = {beat & btn[1], btn[0]};" in top), (False, True, True))
    t.check("its clock's period", "create_clock -add -name sys_clk_pin -period 83.33 -waveform {0 41.6667} [get_ports clk]" in read(p + "/cmod/constraints/cmod_a7.xdc"), True)
    if shutil.which("iverilog") and shutil.which("vvp"):
        for d in ("nexys", "cmod"):
            got = subprocess.run(["make", "-s", "test"], cwd=p + "/" + d, capture_output=True, text=True)
            t.check("and its testbench passes (Icarus): " + d, (got.returncode, [l for l in got.stdout.splitlines() if not l.startswith("VCD info")][:1]), (0, ["PASS"]))

    # Another maker's: its pins, its tools, what loads it.
    t.check("iCEBreaker: made", make("FPGA", "ice", ";project:board=iCEBreaker"), "src/top.sv")
    t.check("its files: a .pcf, no Vivado script", files_in(p + "/ice"),
            "./.blit/run.json ./.blit/sim.json ./.blit/sim/icarus/files.f ./.blit/tasks.json ./Makefile ./README.md ./constraints/icebreaker.pcf ./files.f ./src/top.sv ./tb/top_tb.sv ")
    t.check("Run writes it to the board's flash with its own loader", run(t, p + "/ice", "buildwait;flashdump"), "ice: tool iceprog | board  | cable  | interface  | target  | device  | address  | bitstream build/top.bin")
    # The Board row: Enter searches the boards, by name or part; what the
    # chosen one's tools lack here is said.
    lacking = {"PATH": "/usr/bin:/bin"}
    form = "newproject;project:where=%s;project:kind=FPGA;" % p
    to_board = "".join("key:Down;" for _ in range(4))
    got = t.once("workdir:%s;frame;%sprojectwait;%sframe;projectnote;key:Return;frame;text:ecp5 eval;frame;key:Return;frame;projectdump" % (none, form, to_board), env=lacking)
    t.check("its note", "searches the 63 boards by name or part" in got[0], True)
    t.check("a board found by its name's words", " board=ECP5 Evaluation Board " in got[-1], True)
    got = t.once("workdir:%s;frame;%sprojectwait;%stext:gw1nr;frame;key:Return;projectfacts;frame;projectdump" % (none, form, to_board), env=lacking)
    t.check("typed at the row: found by its part", " board=Tang Nano 9K " in got[-1], True)
    if not shutil.which("nextpnr-himbaechel") and not shutil.which("nextpnr-himbaechel-gowin"):
        t.check("the tools it needs, not here", "nextpnr-himbaechel" in got[-1].split("lacks: ")[-1], True)
    # A board of the user's own, beside init.lua.
    t.write("own/init.lua", "")
    t.write("own/fpga-boards.txt", "board Desk board\nlike iCEBreaker\nfile desk\nmatch desk\nled ~ 11 37 39\n")
    got = t.once("workdir:%s;frame;%sproject:board=Desk board;project:git=false;project:name=desk;projectcreate;projectwait;frame;statusdump" % (none, form), env={"BLIT_INIT": t.path("own/init.lua")})
    t.check("fpga-boards.txt's board: its own pins", [l for l in read(p + "/desk/constraints/desk.pcf").splitlines() if "led[" in l], ["set_io led[0] 11", "set_io led[1] 37", "set_io led[2] 39"])
    t.write("own/fpga-boards.txt", "board Desk board\nlike iCEBreaker\nleds 11\n")
    got = t.once("workdir:%s;frame;toastdump" % none, env={"BLIT_INIT": t.path("own/init.lua")})
    t.check("a line it cannot read: said", [l for l in got if "fpga-boards.txt: line 3" in l][:1] != [], True)

    t.check("Verilog (no board): made, its RTL open", make("Verilog", "counter"), "rtl/counter.sv")
    t.check("its files", files_in(p + "/counter"), "./.blit/sim.json ./.blit/sim/icarus/files.f ./.blit/tasks.json ./Makefile ./README.md ./rtl/counter.sv ./tb/counter_tb.sv ")
    t.check("the Build tab: Simulate, and make's", run(t, p + "/counter", "buildwait;builddump"), "Tasks: Simulate | Make: >make make test make lint make clean")
    if shutil.which("iverilog") and shutil.which("vvp"):
        t.check("Simulate passes, and its waves open as it ends", run(t, p + "/counter", "buildwait;buildrun:Simulate;buildwait;settle;frame;tabsdump"), "counter_tb.vcd")
    # A simulator that ends with an error, having printed no ERROR (a
    # crash, an assertion of its own): make test fails with it.
    t.write("fake/iverilog", "#!/bin/sh\n", 0o755)
    make("Verilog", "plaini", ";project:hdl=Verilog;project:waves=false")
    for d, status, want in (("counter", 3, False), ("counter", 0, True), ("plaini", 3, False), ("plaini", 0, True)):
        t.write("fake/vvp", "#!/bin/sh\necho PASS\nexit %d\n" % status, 0o755)
        got = subprocess.run(["make", "-s", "test"], cwd=p + "/" + d, capture_output=True, text=True, env=dict(os.environ, PATH=t.path("fake") + os.pathsep + os.environ["PATH"]))
        t.check("make test (%s), the simulator ending with %d" % (d, status), (got.returncode == 0, got.stdout), (want, "PASS\n"))
    if shutil.which("verilator"):
        got = subprocess.run(["make", "-s", "lint"], cwd=p + "/counter", capture_output=True, text=True)
        t.check("Verilator's lint finds nothing", (got.returncode, [l for l in got.stderr.splitlines() if l.startswith("%")]), (0, []))
    make("Verilog", "plainv", ";project:hdl=Verilog;project:sim=Verilator;project:waves=false")
    t.check("Verilog-2005 for Verilator", files_in(p + "/plainv"), "./.blit/sim.json ./.blit/sim/verilator/files.f ./.blit/tasks.json ./Makefile ./README.md ./rtl/counter.v ./tb/counter_tb.v ")
    t.check("built by verilator --binary, failures found in its output", [l.strip() for l in read(p + "/plainv/Makefile").splitlines() if l.startswith("\t")][:3],
            ["mkdir -p build", "verilator --binary -j 0 -Wno-fatal --top-module counter_tb --Mdir build/obj -o counter_tb $(RTL) $(TB)", "{ build/obj/counter_tb; echo $$? > build/sim.status; } | tee build/sim.log; test \"$$(cat build/sim.status)\" = 0 && ! grep -q '^\\(ERROR\\|FAIL\\|FATAL\\|Fatal\\)' build/sim.log"])

    t.check("STM32: made, main.c open", make("STM32", "fw", ";project:configure=false;project:led=pe3"), "src/main.c")
    t.check("its files", files_in(p + "/fw"), "./.blit/run.json ./.clangd ./CMakeLists.txt ./README.md ./cmake/arm-none-eabi.cmake ./src/main.c ./src/startup.c ./stm32h743.ld ")
    t.check("the LED's pin, as typed", [l for l in read(p + "/fw/src/main.c").splitlines() if l.startswith("enum")], ["enum { LED_PORT = 'E' - 'A', LED_PIN = 3 };  // PE3"])
    t.check("DFU: dfu-util from the flash's start", run(t, p + "/fw", "buildwait;flashdump"), "fw: tool dfu-util | board  | cable  | interface  | target  | device  | address 0x08000000 | bitstream ")
    make("STM32", "fw2", ";project:configure=false;project:flash=ST-LINK (probe-rs)")
    t.check("ST-LINK: probe-rs", run(t, p + "/fw2", "buildwait;flashdump"), "fw2: tool probe-rs | board  | cable  | interface  | target  | device  | address  | bitstream ")

    t.check("FreeRTOS on QEMU: made, main.c open", make("FreeRTOS", "rtos", ";project:configure=false"), "src/main.c")
    t.check("its files", files_in(p + "/rtos"), "./.blit/run.json ./.clangd ./CMakeLists.txt ./README.md ./cmake/arm-none-eabi.cmake ./include/FreeRTOSConfig.h ./mps2-an385.ld ./src/main.c ./src/startup.c ")
    t.check("QEMU's machine, and the syscall priority its Cortex-M3 can hold", ('"chip": "mps2-an385"' in read(p + "/rtos/.blit/run.json"), "#define configMAX_SYSCALL_INTERRUPT_PRIORITY (5 << (8 - configPRIO_BITS))" in read(p + "/rtos/include/FreeRTOSConfig.h")), (True, True))

    t.check("ESP-IDF: made, main.c open", make("ESP-IDF", "hello", ";project:chip=esp32c3"), "main/main.c")
    t.check("its files", files_in(p + "/hello"), "./.clangd ./CMakeLists.txt ./README.md ./main/CMakeLists.txt ./main/main.c ./sdkconfig.defaults ")
    t.check("the chip", read(p + "/hello/sdkconfig.defaults"), 'CONFIG_IDF_TARGET="esp32c3"\n')

    t.check("MATLAB: made, main.m open", make("MATLAB", "signal-lab"), "main.m")
    t.check("its files: a package, tests, the build file", files_in(p + "/signal-lab"), "./+signal_lab/add.m ./.blit/run.json ./README.md ./buildfile.m ./main.m ./tests/test_add.m ")
    t.check("the Build tab has buildtool's tasks", run(t, p + "/signal-lab", "buildwait;builddump").split(" | ")[0], "Run: >signal-lab")
    # (BLIT_TEST_MATLAB=/path/to/matlab: its build tool runs the template's
    # checks and tests, and they pass. Asked for, not found: MATLAB with no
    # licence for the account the tests run as waits for a sign-in.)
    matlab = os.environ.get("BLIT_TEST_MATLAB")
    if matlab:
        built = subprocess.run([matlab, "-batch", "buildtool"], cwd=p + "/signal-lab", capture_output=True, text=True, timeout=600)
        t.check("MATLAB's buildtool: the checks and the tests pass", (built.returncode, "Build Successful" in built.stdout), (0, True))


def test_the_program_the_build_made(t):
    # No run configuration: Debug and Profile offer the program the build
    # made (its newest; not its tests'), and take it.
    setup(t)
    w = t.path("ring")
    t.write("ring/main.c", "int main(void) { return 0; }\n")
    t.write("ring/Makefile", "all:\n\tmkdir -p build/debug\n\tcc main.c -o build/debug/ring\n\tcc main.c -o build/debug/test_ring\n")
    t.check("none built yet: Debug asks", run(t, w, "buildwait;command:Show Debug;frame;debugrows:Program:2"), "Program | Choose a program\u2026")
    made = subprocess.run(["make", "-s"], cwd=w, capture_output=True, text=True)
    t.check("(built)", (made.returncode, made.stderr), (0, ""))
    t.check("built: the build's program", run(t, w, "buildwait;command:Show Debug;frame;debugrows:Program:2", size="1600x800"), "Program | build/debug/ring \u00b7 the build's")
    # A program whose name only ends in "test" (latest, rwtest) is not a
    # test's; its tests' (rwtest_tests, RingTest) are.
    w = t.path("rwtest")
    t.write("rwtest/main.c", "int main(void) { return 0; }\n")
    t.write("rwtest/Makefile", "all:\n\tmkdir -p build/debug\n\tcc main.c -o build/debug/rwtest\n\tsleep 1\n\tcc main.c -o build/debug/rwtest_tests\n\tcc main.c -o build/debug/RingTest\n")
    made = subprocess.run(["make", "-s"], cwd=w, capture_output=True, text=True)
    t.check("(built rwtest)", (made.returncode, made.stderr), (0, ""))
    t.check("a name that ends in test: the build's program all the same", run(t, w, "buildwait;command:Show Debug;frame;debugrows:Program:2", size="1600x800"), "Program | build/debug/rwtest")  # (the note left out: no room for it beside the path)


def test_init_luas_own_kinds(t):
    # init.lua's own kinds, and one taken away.
    setup(t)
    none = t.path("none")
    p = t.path("projects")
    kind = t.write(
        "kind.lua",
        """blit.opt.lsp.enabled = false
blit.opt.git.enabled = false
blit.project.add("Notes", {description = "Markdown notes",
  fields = {{key = "title", label = "Title", default = "untitled"}, {key = "toc", label = "Contents", kind = "switch", default = true}},
  create = function(dir, v)
    blit.fs.write(dir .. "/notes.md", "# " .. v.title .. (v.toc and "\\n\\n[TOC]\\n" or "\\n"))
    return "notes.md"
  end,
  build = "make", test = "make check"})
blit.project.remove("Python")
""",
    )
    t.check('a kind taken away is not there', run(t, none, "newproject;project:where=%s;project:kind=Python;projectdump" % p, init=kind), 'kind=C++ name= where=~/projects git=on | target=Program std=23 libraries= tests=CTest warnings=Standard sanitizers=Address + undefined tuning=Portable lto=false openmp=false pymodule=None generator=Ninja presets=true clangd=true tidy=false format=None readme=true configure=true | at 0')
    t.check('blit.project.add: its create made it, and its file is open', run(t, none, "newproject;project:where=%s;project:kind=Notes;project:title=Ideas;project:git=false;project:name=notes;projectcreate;projectwait;frame;statusdump" % p, init=kind), 'NORMAL notes.md | Ln 1, Col 1 2 words Spaces: 4 LF Markdown')
    t.check('with the values set', read(p + "/notes/notes.md").replace("\n", "|"), '# Ideas||[TOC]|')
    t.check("the kind's build and test commands: the project's own tasks", read(p + "/notes/.blit/tasks.json"), '{ "tasks": [\n  { "label": "Build", "command": "make" },\n  { "label": "Test", "command": "make check" }\n] }\n')


def test_run_configurations(t):
    # Run configurations: .blit/run.json beside the project, run by the Run
    # button (its build first), and what Debug and Profile run.
    setup(t)
    r = t.path("rc")
    os.makedirs(r + "/build")
    t.write("rc/Makefile", "all:\n\t@printf '#!/bin/sh\\necho args: \"$$*\" greeting: \"$$GREETING\" in: \"$$(pwd)\"\\n' > build/hello && chmod +x build/hello && echo built\n")
    t.write(
        "rc/.blit/run.json",
        """{ "configurations": [
  { "name": "hello", "program": "build/hello", "args": ["one", "two words"], "env": { "GREETING": "hi there" }, "cwd": "build", "build": "make" },
  { "name": "plain", "program": "build/hello", "args": "x y" } ] }
""",
    )
    t.check("run configurations, before what the folder builds with; the first is the Run button's", run(t, r, "builddump"), 'Run: >hello plain | Make: make make all compile_commands.json')
    t.check('Debug and Profile take its program, arguments, folder and environment', run(t, r, "runconfdump"), "hello | debug: hello one 'two words' in build GREETING=hi there | profile: hello one 'two words' in build GREETING=hi there")
    # (A program given to the Profile tab before the folder's tasks are read
    # stays: the configuration blit chooses by itself does not replace it, as
    # Record builds first and reads them; one chosen in the Build tab does.)
    given = "prof:program=%s/given;prof:args=7;" % r
    # (Its folder is the configuration's where the tasks were read first.)
    t.check("a program given to Profile stays when the tasks are read", t.once(given + "runconfdump", cwd=r)[-1].split(" in ")[-2:][0], "build GREETING=hi there | profile: given 7")
    t.check("one chosen in the Build tab takes its place", t.once(given + "runconfdump;buildpanel;frame;key:Home;key:Down;key:space;frame;runconfdump", cwd=r)[-1].replace(t.dir, "~"), "plain | debug: hello x y in rc | profile: hello x y in rc")
    t.check('Run: its build, then it', run(t, r, "buildrun;buildwait;builddump"), 'Run: >hello plain | Make: make make all compile_commands.json (last: 0)')
    t.check('(the build ran first)', "built" if os.access(r + "/build/hello", os.X_OK) else "missing", 'built')
    t.check('another chosen: theirs too', run(t, r, "buildrun:plain;buildwait;runconfdump"), 'plain | debug: hello x y in rc | profile: hello x y in rc')
    t.check('and chosen with Space, not run: theirs too', run(t, r, "builddump;buildpanel;frame;key:Home;key:Down;key:space;frame;runconfdump"), 'plain | debug: hello x y in rc | profile: hello x y in rc')
    # Environments: run.json's sets of variables, one chosen in the Build tab
    # (Enter on its row: none, then each in turn), laid over each
    # configuration's own for Run, Debug and Profile. A capture preset among
    # them: Metal's adds MTL_CAPTURE_ENABLED=1.
    t.write(
        "rc/.blit/run.json",
        """{ "environments": {
    "validation": { "VK_INSTANCE_LAYERS": "VK_LAYER_KHRONOS_validation", "VK_LAYER_ENABLES": "VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT" },
    "frames": { "capture": "metal" } },
  "configurations": [
    { "name": "hello", "program": "build/hello", "args": ["one"], "env": { "GREETING": "hi" }, "cwd": "build" } ] }
""",
    )
    e = "runconfdump;command:Show Build;frame;key:Home;frame"
    t.check('environments: none chosen to begin with', run(t, r, e + ";builddump;runconfdump"), 'hello | debug: hello one in build GREETING=hi | profile: hello one in build GREETING=hi')
    t.check("the first chosen: its variables after the configuration's own", run(t, r, e + ";key:Return;frame;runconfdump"), 'hello | debug: hello one in build GREETING=hi VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation VK_LAYER_ENABLES=VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT | profile: hello one in build GREETING=hi VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation VK_LAYER_ENABLES=VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT')
    # (Typed in the Profile tab, they stay when the configuration is taken again.)
    typed = "runconfdump;profpanel;frame;key:Home;key:Down;key:Return;frame;key:ctrl+U;text:mine;key:Return;frame;"
    t.check("arguments typed in the Profile tab stay", run(t, r, typed + e + ";key:Return;frame;runconfdump").split(" | ")[-1].split(" VK_")[0], "profile: hello mine in build GREETING=hi")
    t.check("Metal's capture preset: MTL_CAPTURE_ENABLED", run(t, r, e + ";key:Return;key:Return;frame;runconfdump"), 'hello | debug: hello one in build GREETING=hi MTL_CAPTURE_ENABLED=1 | profile: hello one in build GREETING=hi MTL_CAPTURE_ENABLED=1')
    t.check('and round to none again', run(t, r, e + ";key:Return;key:Return;key:Return;frame;runconfdump"), 'hello | debug: hello one in build GREETING=hi | profile: hello one in build GREETING=hi')
    # "Capture a frame" under Metal's preset: gpucapture takes one of the
    # program the Run button runs, into the captures blit keeps for the
    # project (its state folder); not running, said.
    # (On a Mac with Xcode's gpucapture and a Metal device.)
    m = t.path("metal")
    seen = False
    if t.mac and shutil.which("gpucapture"):
        os.makedirs(m + "/.blit")
        subprocess.run(["clang", "-fobjc-arc", "-framework", "Metal", "-framework", "Foundation", "-o", m + "/spin", os.path.join(t.here, "capture", "spin.m")], check=True)
        # (gpucapture lists no program at all in an account with no login
        # session, as the tests' own is: asked first, with blit not in it.)
        spin = subprocess.Popen([m + "/spin"], stdout=subprocess.DEVNULL, env=dict(os.environ, MTL_CAPTURE_ENABLED="1"))
        for _ in range(10):
            seen = str(spin.pid) in subprocess.run(["gpucapture", "list"], capture_output=True, text=True).stdout.split()
            if seen:
                break
            time.sleep(0.5)
        spin.kill()
        spin.wait()
    if seen:
        t.write("metal/.blit/run.json", '{ "environments": { "frames": { "capture": "metal" } }, "configurations": [ { "name": "spin", "program": "spin" } ] }\n')
        c = run(t, m, e + ";key:Return;frame;command:Capture a frame")
        # (Captured once spin says it has its device: "pid N on DEVICE", in the output below.)
        try:
            got = run(t, m, e + ";key:Return;frame;buildrun;key:cmd+alt+Down;termwait: on ;key:cmd+alt+Up;command:Capture a frame;capturewait")
        finally:
            r2 = subprocess.run(["pgrep", "-f", m + "/spin"], stdout=subprocess.PIPE, text=True)
            for pid in r2.stdout.split():
                subprocess.run(["kill", pid])
        stamp = lambda s: re.sub(r"-[0-9]{8}-[0-9]{6}\.", "-TIME.", s)
        kept = t.state(m, "captures")
        caps = " ".join(stamp(f) for f in sorted(os.listdir(kept))) if os.path.isdir(kept) else ""
        t.check("Capture a frame: gpucapture's, into the captures blit keeps for the project", "%s ;; %s ;; %s" % (c, stamp(got).replace(kept.replace(t.dir, "~"), "@"), caps), 'blit: The program is not running: Run it first, in this environment ;; blit: Captured @/spin-TIME.gputrace ;; spin-TIME.gputrace')
    else:
        print("build: Capture a frame skipped (Metal's gpucapture is a Mac's, and lists programs in a login session alone)")
    t.write("rc/.blit/run.json", '{ "configurations": [ { "name": "x" } ] }\n')
    said = [l for l in t.once("workdir:%s;frame;builddump" % r, size="1000x700") if l.startswith("blit: ")]
    t.check('a configuration without its program: said', said[-1] if said else "", 'blit: .blit/run.json: a configuration needs a "name" and a "program" (or "matlab", or a Python "module")')
    t.write("fresh/Makefile", "all:\n\ttrue\n")
    t.check('Edit the run configurations: made, with one to fill in', run(t, t.path("fresh"), "command:Edit the run configurations;frame;lsptext"), '{ /   "configurations": [ /     { /       "name": "fresh", /       "program": "build/fresh", /       "args": [], /       "env": {}, /       "cwd": "." /     } /   ] / } / ')
    # Firmware (a cross compiler's build): a board to fill in, its chip the linker script's.
    t.write("fw/Makefile", "all:\n\ttrue\n")
    t.write("fw/build/CMakeCache.txt", "CMAKE_C_COMPILER:FILEPATH=/opt/arm/bin/arm-none-eabi-gcc\n")
    t.write("fw/STM32H743ZITX_FLASH.ld", "/* */\n")
    got = run(t, t.path("fw"), "command:Edit the run configurations;frame;lsptext")
    t.check('and for firmware, with a board', '"board": { /         "chip": "STM32H743ZITX", /         "elf": "build/fw" /       }' in got, True)


SUM_C = "// sums\nint sum(const int* a, int n) {\n    int s = 0;\n    for (int i = 0; i < n; ++i) s += a[i];\n    return s;\n}\n#ifndef STEP\n#error no STEP\n#endif\n"


def lines_of(got, line):
    """"lines" when the assembly's dump has instructions for that line."""
    return "lines" if re.match(r"%d: [0-9]" % line, got) else got


def test_a_files_assembly(t):
    # A file's assembly beside it: from its own command in a build folder's
    # compile_commands.json (its -D is needed), linked line by line, and made
    # again when the file is saved; with no such command, the plain compiler's.
    setup(t)
    a = t.path("asm")
    os.makedirs(a + "/plain")
    t.write("asm/sum.c", SUM_C)
    t.write("asm/build/compile_commands.json", '[{"directory": "%s", "command": "cc -O0 -DSTEP=1 -c sum.c -o build/sum.o", "file": "sum.c"}]\n' % a)
    t.check("a comment's line: none of the assembly", run(t, a, "open:%s/sum.c;command:Show the assembly beside the file;asmdump" % a), '1:')
    first = run(t, a, "open:%s/sum.c;command:Show the assembly beside the file;key:Down;key:Down;key:Down;asmdump;vim:O<Esc>j;save;asmdump" % a, n=2) + "|"
    loop, moved = first.split("|", 1)
    t.check("the loop's line: its instructions", lines_of(loop, 4), 'lines')
    t.check("a line put above it and saved: made again, the same instructions now the next line's", moved[:-1] if moved.endswith("|") else moved, "5:" + loop[len("4:") :])
    ap = t.path("asmpre")
    t.write("asmpre/sum.c", SUM_C)
    t.write("asmpre/build/debug/compile_commands.json", '[{"directory": "%s", "command": "cc -O0 -DSTEP=1 -c sum.c -o build/debug/sum.o", "file": "sum.c"}]\n' % ap)
    t.check("a preset's database, one level into build (build/debug)", lines_of(run(t, ap, "open:%s/sum.c;command:Show the assembly beside the file;key:Down;key:Down;key:Down;asmdump" % ap), 4), 'lines')
    t.write("asmpre/build/release/compile_commands.json", '[{"directory": "%s", "command": "cc -O0 -c sum.c -o build/release/sum.o", "file": "sum.c"}]\n' % ap)
    os.rename(ap + "/build/debug", ap + "/build/zdebug")
    t.write("asmpre/.clangd", "CompileFlags:\n  CompilationDatabase: build/zdebug\n")
    t.check('of two, the one .clangd names', lines_of(run(t, ap, "open:%s/sum.c;command:Show the assembly beside the file;key:Down;key:Down;key:Down;asmdump" % ap), 4), 'lines')
    t.write("asm/plain/two.c", "int twice(int x) { return 2 * x; }\n")
    t.check("no compile_commands.json: the plain compiler's", lines_of(run(t, a + "/plain", "open:%s/plain/two.c;command:Show the assembly beside the file;asmdump" % a), 1), 'lines')
    # The tab's heading says whose command it is: the build folder's (an
    # ASan build's assembly is full of its checks), or the plain compiler's.
    heads = [re.sub(r".*\| \[(Assembly: [^]*]*)\*?\].*", r"\1", run(t, d, "open:%s;command:Show the assembly beside the file;asmdump;dump" % f).splitlines()[-1]) for d, f in ((a, a + "/sum.c"), (a + "/plain", a + "/plain/two.c"))]
    t.check("its heading: whose command", " / ".join(heads), "Assembly: sum.c (build) / Assembly: two.c (cc -O2)")
    t.write("asm/plain/bad.c", "int broken( {\n")
    got = run(t, a + "/plain", "open:%s/plain/bad.c;command:Show the assembly beside the file;asmdump" % a)
    t.check("a file that does not compile: the compiler's errors in the tab", "said" if "error" in got else got, 'said')
    t.check('a file not saved yet: said', run(t, a + "/plain", "command:Show the assembly beside the file"), 'blit: The assembly is made from the file on disk: save it first')
    # C++'s names demangled, unless asked for as the compiler wrote them;
    # the compiler's options of one's own (-DSTEP given where the database has none).
    t.write("asm/plain/twice.cpp", "namespace ns { int twice(int x) { return 2 * x; } }\n")
    t.check("C++'s names demangled", run(t, a + "/plain", "open:%s/plain/twice.cpp;command:Show the assembly beside the file;asmdump:grep:twice" % a).split(";")[0].strip().rstrip(":"), 'ns::twice(int)')
    got = run(t, a + "/plain", "open:%s/plain/twice.cpp;command:Show the assembly beside the file;asmdump;command:Show the assembly's names mangled or demangled;asmdump:grep:twice" % a)
    label = got.split(";")[0].strip()
    t.check("and as the compiler wrote them, asked", label.lstrip("_").rstrip(":"), 'ZN2ns5twiceEi' if label.startswith("_") else got)
    t.write("asm/nostep/sum.c", SUM_C)
    got = run(t, a + "/nostep", "open:%s/nostep/sum.c;command:Show the assembly beside the file;asmdump;command:Change the compiler's options for the assembly…;text:-DSTEP=2 -O1;key:Return;key:Down;key:Down;key:Down;asmdump" % a, n=2)
    no, yes = got.split("|", 1)
    t.check("no STEP: the compiler's error; -DSTEP=2 given it: made", "%s | %s" % ("error" if "error" in no else no, lines_of(yes, 4)), 'error | lines')
    # The file preprocessed: its line markers taken out, linked to the file line by line.
    t.write("asm/sum.c", SUM_C)  # (a line was put in it above)
    t.check("preprocessed: the loop's line is the tab's line of it", run(t, a, "open:%s/sum.c;command:Show the file preprocessed beside it;key:Down;key:Down;key:Down;asmdump;asmdump:grep:for (" % a, n=2),
            "4: 4|    for (int i = 0; i < n; ++i) s += a[i];")


def test_throughput(t):
    # llvm-mca on a file's assembly (skipped without it): the loop's line
    # in the file, its instructions given llvm-mca for the CPU the file's
    # command builds for (-march=znver4), its report in a tab and what it
    # comes to said; in the assembly tab, the block the cursor is in (from
    # its label to the next). An ESP32's (Xtensa) said not to be modelled.
    if not shutil.which("llvm-mca"):
        t.skip("no llvm-mca (LLVM's)")
    setup(t)
    a = t.path("mca")
    t.write("mca/sum.c", SUM_C.replace("#ifndef STEP\n#error no STEP\n#endif\n", ""))
    t.write("mca/build/compile_commands.json", '[{"directory": "%s", "command": "cc -O2 -march=znver4 -c sum.c -o build/sum.o", "file": "sum.c"}]\n' % a)
    got = run(t, a, "open:%s/sum.c;command:Show the assembly beside the file;asmdump;key:Down;key:Down;key:Down;command:Analyze the throughput of the selected instructions (llvm-mca);settle;frame;dump" % a, n=3)
    said = [l for l in got.split("|") if l.startswith("blit: sum.c, line 4:")]
    t.check("the loop's line: what llvm-mca comes to", bool(said) and re.match(r"blit: sum\.c, line 4: [0-9.]+ cycles an iteration \(at best [0-9.]+\) \u00b7 IPC [0-9.]+", said[0]) is not None, True)
    report = open(t.path("cache/mca/sum.c throughput.txt")).read() if os.path.exists(t.path("cache/mca/sum.c throughput.txt")) else ""
    t.check("its report: the CPU the command builds for, the timeline", ("-mcpu=znver4" in report.split("\n")[0], "Timeline view:" in report, "Iterations:        100" in report), (True, True, True))
    t.write("mca/build/compile_commands.json", '[{"directory": "%s", "command": "xtensa-esp32-elf-gcc -O2 -c sum.c -o build/sum.o", "file": "sum.c"}]\n' % a)
    t.write("bin/xtensa-esp32-elf-gcc", "#!/bin/sh\nexec cc \"$@\"\n", 0o755)
    got = run(t, a, "open:%s/sum.c;command:Show the assembly beside the file;asmdump;key:Down;key:Down;key:Down;command:Analyze the throughput of the selected instructions (llvm-mca)" % a, env={"PATH": t.path("bin") + ":" + os.environ["PATH"]})
    t.check("Xtensa: not modelled", got, "blit: llvm-mca has no model of Xtensa (an ESP32's or ESP32-S3's core)")


def test_cmake_debugger(t):
    # CMake's configure under its debugger (3.27 and later; skipped
    # before): a breakpoint in CMakeLists.txt stops it there, its
    # variables read; going on, it configures, cmake's output in the
    # Debug console.
    if not shutil.which("cmake"):
        t.skip("no cmake")
    v = subprocess.run(["cmake", "--version"], capture_output=True, text=True).stdout.split()[2]
    if tuple(int(x) for x in v.split(".")[:2]) < (3, 27):
        t.skip("cmake %s has no --debugger (3.27 and later)" % v)
    setup(t)
    c = t.path("cm")
    t.write("cm/CMakeLists.txt", "cmake_minimum_required(VERSION 3.20)\nproject(dbg NONE)\nset(GREETING \"hello\")\nmessage(STATUS \"greeting is ${GREETING}\")\n")
    got = run(t, c, "open:%s/CMakeLists.txt;break:4;command:Debug the CMake configure;debugwait:stopped;debugdump;key:F5;debugwait:idle;debugdump" % c, n=2)
    t.check("stopped at the breakpoint, then configured", (re.sub(r"vars: .*", "vars", got.split("|")[0]) if got else got).startswith("stopped (breakpoint)"), True)


NULL_C = "int deref(int c) {\n    int* p = 0;\n    if (c) p = &c;\n    return *p;\n}\n"


def test_the_static_analyzer(t):
    # Clang's static analyzer (GCC's, where the database's compiler is GCC)
    # run on the file with its database's command, in the output terminal:
    # its warning a problem, the steps of its path notes under it.
    setup(t)
    cc = shutil.which("clang") or (shutil.which("cc") if t.mac else None) or shutil.which("gcc")
    if not cc:
        t.skip("no clang or gcc")
    a = t.path("an")
    t.write("an/null.c", NULL_C)
    t.write("an/build/compile_commands.json", '[{"directory": "%s", "command": "%s -O0 -c null.c -o build/null.o", "file": "null.c"}]\n' % (a, cc))
    got = run(t, a, "open:%s/null.c;command:Run the static analyzer on the file;buildwait;problemsdump" % a)
    m = re.search(r"\| >?(▸)?W 4:1[0-9] ([^|]*)", got)
    t.check("the null dereference a warning on its line, with the path's steps under it", "%s %s" % (m.group(1), "null" if re.search("null", m.group(2), re.I) else m.group(2)) if m else got, "▸ null")
    t.write("an/two.c", "int ok(int x) { return x; }\n")
    t.write("an/build/compile_commands.json", '[{"directory": "%s", "command": "%s -O0 -c null.c -o build/null.o", "file": "null.c"}, {"directory": "%s", "command": "%s -c two.c", "file": "two.c"}]\n' % (a, cc, a, cc))
    got = run(t, a, "open:%s/two.c;command:Run the static analyzer on the project;buildwait;problemsdump" % a)
    t.check("the project: every file of its database", "%s %s" % ("2 files" if "Static analyzer (2 files)" in got else got, "null.c W 4" if re.search(r"file null.c \| >?▸?W 4:", got) else got), "2 files null.c W 4")


VS_TASKS = """{
  // VS Code's, with comments and trailing commas
  "version": "2.0.0",
  "tasks": [
    { "label": "say", "type": "shell", "command": "echo said ${workspaceFolderBasename}",
      "osx": { "command": "echo said-on-mac ${workspaceFolderBasename}" }, "linux": { "command": "echo said-on-linux ${workspaceFolderBasename}" }, },
    { "label": "make it", "type": "process", "command": "make", "args": ["-C", "${workspaceFolder}/sub", { "value": "two words", "quoting": "escape" }],
      "options": { "env": { "K": "v" } }, "group": { "kind": "build", "isDefault": true } },
    { "label": "asks", "type": "shell", "command": "echo ${input:what}" }, /* one blit has no answer for */
    { "label": "an extension's own", "type": "esp-idf" },
  ],
}
"""

VS_LAUNCH = """{
  "version": "0.2.0",
  "configurations": [
    { "name": "On the board", "type": "cppdbg", "request": "launch", "program": "${workspaceFolder}/build/app.elf", "args": ["one"],
      "environment": [{ "name": "K", "value": "v" }], "MIMode": "gdb", "miDebuggerPath": "/opt/arm/bin/arm-none-eabi-gdb",
      "miDebuggerServerAddress": "localhost:3333", "preLaunchTask": "make it",
      "setupCommands": [{ "text": "-enable-pretty-printing" }, { "text": "monitor reset halt" }] },
    { "name": "Script", "type": "debugpy", "request": "launch", "program": "tool.py" },
    { "name": "Node", "type": "node", "request": "launch", "program": "x.js" },
  ]
}
"""


def test_vscode_tasks_and_launch(t):
    # Another editor's files (.vscode's tasks.json and launch.json, JSON
    # with comments): its tasks under "VS Code", its launch configurations
    # run configurations; none run before the folder is trusted, which is
    # asked once, the command shown, and remembered.
    setup(t)
    P = t.path("vs")
    t.write("vs/.vscode/tasks.json", VS_TASKS)
    t.write("vs/.vscode/launch.json", VS_LAUNCH)
    dump = "buildsettle;lua:for _, x in ipairs(blit.build.tasks()) do if x.system == 'VS Code' then print(x.name .. ' | ' .. x.cmd .. ' | ' .. x.program .. ' | ' .. x.adapter .. ' | ' .. x.request .. ' | ' .. x.before .. ' | ' .. tostring(x.foreign)) end end"
    out = [l[len("blit: "):] for l in t.once("workdir:%s;frame;%s" % (P, dump)) if l.startswith("blit: ") and " | " in l]
    here = "mac" if t.mac else "linux"
    t.check("its tasks: the platform's command, its variables filled in; a process's words quoted", out[:3], [
        "say | echo said-on-%s vs |  |  |  |  | true" % here,
        "make it | env 'K=v' make -C %s/sub 'two words' |  |  |  |  | true" % P,
        "asks | echo ${input:what} |  |  |  |  | true"])
    t.check("its launch configurations: cppdbg's gdb, its server attached to, its task first; debugpy's", out[3:5], [
        "On the board | env 'K=v' %s/build/app.elf one | %s/build/app.elf | /opt/arm/bin/arm-none-eabi-gdb -q -i dap | attach | make it | true" % (P, P),
        "Script | python3 %s/tool.py | %s/tool.py | debugpy | launch |  | true" % (P, P)])
    t.check("an extension's task with no command, and a debugger blit has not: not listed / said on its row", len(out), 6)
    got = [l for l in t.once("workdir:%s;frame;buildsettle;buildrun:say;asked;buildwait;builddump:text" % P) if not l.startswith("blit:")]
    joined = "\n".join(got)
    t.check("run: the folder's trust asked first, what it runs shown", ("Trust %s?" % P) in joined and ("It runs:\n\necho said-on-%s vs" % here) in joined, True)
    t.check("and that this is for all of its tasks, from now on", "\n\nTrusting the folder lets its tasks and launch configurations run, now and from now on." in joined, True)
    t.check("then run", "said-on-%s vs" % here in got[-1], True)
    got = [l for l in t.once("workdir:%s;frame;buildsettle;buildrun:say;asked;buildwait;builddump:text" % P) if not l.startswith("blit:")]
    t.check("trusted: remembered, not asked again", "nothing asked" in got and "said-on-%s vs" % here in got[-1], True)


def test_vscode_modules_attach_and_a_mark(t):
    # launch.json's Python module, a process to attach to, what is left out
    # said on its row; both files with a byte order mark before them.
    setup(t)
    P = t.path("vm")
    mark = "\N{ZERO WIDTH NO-BREAK SPACE}"
    t.write("vm/.vscode/tasks.json", mark + '{ "tasks": [ { "label": "say", "type": "shell", "command": "echo hi" } ] }\n')
    t.write("vm/.vscode/launch.json", mark + """{ "configurations": [
      { "name": "Nothing named", "type": "cppdbg", "request": "launch" },
      { "name": "Join", "type": "debugpy", "request": "attach", "connect": { "host": "localhost", "port": 5678 } },
      { "name": "Module", "type": "debugpy", "request": "launch", "module": "pkg.tool", "args": ["a b"] },
      { "name": "Process", "type": "cppdbg", "request": "attach", "program": "app", "processId": "4321" },
      { "name": "Pick", "type": "cppdbg", "request": "attach", "program": "app", "processId": "${command:pickProcess}" } ] }
""")
    got = t.once("workdir:%s;frame;buildsettle;lua:for _, x in ipairs(blit.build.tasks()) do if x.system == 'VS Code' then print(x.name .. ' | ' .. x.cmd .. ' | ' .. x.program .. ' | ' .. x.request) end end" % P)
    t.check("all listed", [l[len("blit: "):] for l in got if " | " in l],
            ["say | echo hi |  | ", "Nothing named |  |  | ", "Join |  |  | ", "Module | python3 -m pkg.tool 'a b' | -m pkg.tool | launch", "Process | %s/app | %s/app | attach" % (P, P), "Pick | %s/app | %s/app | attach" % (P, P)])
    why = lambda name: [l for l in t.once("workdir:%s;frame;buildsettle;buildrun:%s;frame" % (P, name)) if l.startswith("blit: ")]
    t.check("and on its row before it is run", 'Nothing named: it names no "program" to run' in run(t, P, "frame;buildsettle;buildpanel;frame;builddump:rows"), True)
    t.check("no program: why", why("Nothing named"), ['blit: it names no "program" to run'])
    t.check("attach with none: what does it", "Attach to debugpy listening" in " ".join(why("Join")), True)
    t.check("a process asked for: why", why("Pick"), ["blit: it uses ${command:pickProcess}, which blit has no answer for"])


def test_trust_says_all_it_lets_run(t):
    # One box, for one task: what trusting its folder lets run besides is
    # named in it, its scripts said to be asked about by themselves.
    setup(t)
    real = {"BLIT_TRUST_PROJECTS": None}  # (not every folder's files trusted, as the other tests have it)
    P = t.path("held")
    t.write("held/.vscode/tasks.json", VS_TASKS)
    t.write("held/.gdbinit", "echo\n")
    got = "\n".join(l for l in t.once("workdir:%s;frame;buildsettle;buildrun:say;asked" % P, env=real) if not l.startswith("blit:"))
    asked = got[got.find("Trust "):]
    t.check("the files named", [k in asked for k in ("echo said-on", "run, now and from now on, and with them:", ".gdbinit")], [True] * 3)
    P = t.path("scripted")
    t.write("scripted/.vscode/tasks.json", VS_TASKS)
    t.write("scripted/.blit/init.lua", "print('the script ran')\n")
    got = "\n".join(t.once("workdir:%s;frame;buildsettle;buildrun:say;asked" % P, env=real))
    t.check("its scripts: shown and asked about by themselves, after", (got.endswith("from now on. Its .blit/init.lua is shown and asked about after."), "blit: the script ran" in got), (True, False))


def test_trust_before_a_launch_configuration(t):
    # A launch configuration of another tool's is run by more than the Run
    # button: whatever runs its program or its build asks for the folder's
    # trust first.
    setup(t)
    for k, (what, how) in enumerate((("a profile", "profrecord"), ("the debugger, not by F5", "command:Start another debugging session"))):
        name = "launch%d" % k
        P = t.path(name)
        t.write(name + "/.vscode/launch.json", '{ "configurations": [ { "name": "App", "type": "cppdbg", "request": "launch", "program": "${workspaceFolder}/app.sh" } ] }\n')
        t.write(name + "/a.c", "int main(void) { return 0; }\n")
        t.write(name + "/app.sh", "#!/bin/sh\nexit 0\n")
        os.chmod(P + "/app.sh", 0o755)
        got = "\n".join(l for l in t.once("workdir:%s;frame;buildsettle;runconfchoose:App;asked;%s;asked" % (P, how), P + "/a.c") if not l.startswith("blit:"))
        t.check(what + ": the folder's trust asked first", "nothing asked\n" in got and "Trust %s?" % P in got and "/app.sh" in got, True)


def test_trust_before_the_build_first(t):
    # What needs the folder's build first (its tests) asks before that build
    # when it is another tool's.
    setup(t)
    if subprocess.run(["python3", "-m", "pytest", "--version"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode != 0:
        t.skip("no pytest")
    P = t.path("first")
    t.write("first/.vscode/tasks.json", '{ "version": "2.0.0", "tasks": [ { "label": "Build", "type": "shell", "command": "echo built-by-it", "group": { "kind": "build", "isDefault": true } } ] }\n')
    t.write("first/test_one.py", "def test_one():\n    pass\n")
    got = "\n".join(l for l in t.once("workdir:%s;frame;buildsettle;testdump;asked;command:Run the tests;testdump;asked" % P, P + "/test_one.py") if not l.startswith("blit:"))
    t.check("the build before the tests: the folder's trust asked first", "nothing asked\n" in got and "Trust %s?" % P in got and "It runs:\n\necho built-by-it" in got, True)


def test_vcpkgs_toolchain_and_a_folder_with_a_space(t):
    # vcpkg's toolchain goes after the build folder's name, not into it.
    setup(t)
    R = t.path("vq")
    t.write("vq/CMakeLists.txt", "cmake_minimum_required(VERSION 3.21)\nproject(x NONE)\n")
    t.write("vq/vcpkg.json", '{"name": "vq"}\n')
    t.write("vq/build it/CMakeCache.txt", "")
    t.write("vq/build it/Makefile", "")
    t.write("bin/cmake", '#!/bin/sh\nprintf "[%s]" "$@" >>"' + t.path("cmake.txt") + '"\n', 0o755)
    run(t, R, "buildrun:Configure (build it);buildwait", env={"PATH": t.path("bin") + ":" + os.environ["PATH"], "VCPKG_ROOT": "/vcpkg"})
    with open(t.path("cmake.txt")) as f:
        got = f.read()
    t.check("the folder whole, the toolchain after it", "[-S][.][-B][build it][-DCMAKE_TOOLCHAIN_FILE=/vcpkg/scripts/buildsystems/vcpkg.cmake]" in got or got, True)


def test_vcpkg_state_and_chain_loading(t):
    # vcpkg's state: what vcpkg.json asks for beside what each build folder
    # has installed, by triplet; a cross preset's toolchain chain-loaded by
    # vcpkg's, as a preset of the user's, with the triplet the toolchain says.
    setup(t)
    R = t.path("vk")
    t.write("vk/CMakeLists.txt", "project(x)\n")
    t.write("vk/vcpkg.json", '{"name": "vk", "dependencies": ["fmt", {"name": "sdl3", "features": ["vulkan"], "platform": "!windows"}], "overrides": [{"name": "fmt", "version": "11.0.2"}]}\n')
    t.write("vk/build/vcpkg_installed/vcpkg/status",
            "Package: fmt\nVersion: 11.0.2\nArchitecture: x64-linux\nStatus: install ok installed\n\n"
            "Package: vcpkg-cmake\nVersion: 2024-04-23\nArchitecture: x64-linux\nStatus: install ok installed\n")
    t.write("vk/build/arm/vcpkg_installed/vcpkg/status",
            "Package: fmt\nVersion: 11.0.2\nPort-Version: 1\nArchitecture: arm64-linux\nStatus: install ok installed\n\n"
            "Package: sdl3\nVersion: 3.2.0\nArchitecture: arm64-linux\nStatus: install ok installed\n\n"
            "Package: sdl3\nFeature: vulkan\nArchitecture: arm64-linux\nStatus: install ok installed\n")
    run(t, R, "vcpkgstate:%s;settle;tablewait;frame" % R)
    with open(t.path("cache/vcpkg/vk vcpkg.tsv")) as f:
        tsv = [l.replace("\t", ",") for l in f.read().splitlines()]
    t.check("the state: each port, wanted and installed for each triplet", " / ".join(tsv),
            "Port,In vcpkg.json,Wanted,Features,Platform,arm64-linux,x64-linux / fmt,yes,= 11.0.2,,,11.0.2#1,11.0.2 / sdl3,yes,,vulkan,!windows,3.2.0 [vulkan],not installed / vcpkg-cmake,pulled in,,,,,2024-04-23")
    t.write("vk/cmake/arm.cmake", "set(CMAKE_SYSTEM_NAME Linux)\nset(CMAKE_SYSTEM_PROCESSOR aarch64)\nset(CMAKE_C_COMPILER aarch64-linux-gnu-gcc)\n")
    t.write("vk/CMakePresets.json", '{"version": 6, "configurePresets": [{"name": "arm", "binaryDir": "${sourceDir}/build/arm", "toolchainFile": "${sourceDir}/cmake/arm.cmake"}]}\n')
    got = run(t, R, "vcpkgchain:%s:arm;frame;builddump" % R)
    with open(t.path("vk/CMakeUserPresets.json")) as f:
        p = json.load(f)["configurePresets"][0]
    t.check("chain-loaded: vcpkg's toolchain, the preset's loaded by it, the triplet it says",
            ("%s %s %s %s" % (p["name"], p["inherits"], p["toolchainFile"], " ".join("%s=%s" % kv for kv in sorted(p["cacheVariables"].items())))).replace(t.dir, "~"),
            "arm-vcpkg arm $env{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake VCPKG_CHAINLOAD_TOOLCHAIN_FILE=~/vk/cmake/arm.cmake VCPKG_TARGET_TRIPLET=arm64-linux")
    t.check("and the Build tab has it", got, "CMake: >Configure (arm) Configure (arm-vcpkg)")
    # The user's presets there, and not to be read: left as they are.
    os.remove(t.path("vk/CMakeUserPresets.json"))
    os.makedirs(t.path("vk/CMakeUserPresets.json"))
    got = run(t, R, "vcpkgchain:%s:arm;frame" % R).replace(t.dir, "~")
    t.check("the user's presets not read: said, nothing written", got.split(": ", 2)[:2] + [got.split(": ")[2].split(" CMake")[0][:30]], ["blit", "Not chain-loaded", "cannot read ~/vk/CMakeUserPres"])
    os.rmdir(t.path("vk/CMakeUserPresets.json"))


def test_a_program_for_another_machine(t):
    # A run configuration whose program is an ELF for another machine (a
    # Cortex-M's firmware; any ELF on a Mac) is never run here: said, with
    # what does run it.
    setup(t)
    p = t.path("fw")
    elf = b"\x7fELF\x01\x01\x01" + b"\0" * 9 + b"\x02\x00\x28\x00" + b"\0" * 32  # (ELF32, little-endian, an executable for ARM: 40)
    os.makedirs(p + "/build")
    with open(p + "/build/fw.elf", "wb") as f:
        f.write(elf)
    t.write("fw/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "build/fw.elf" } ] }\n')
    out = [l for l in t.once("workdir:%s;frame;buildrun:fw;settle" % p, size="1000x700") if l.startswith("blit: ")]
    t.check("not run: said what it is for, and what runs it", out[-1] if out else "", "blit: fw.elf is a program for ARM, which %s cannot run: Flash the board flashes it, and F5 debugs it with its board's debugger" % t.machine)


def test_what_could_not_be_run_named(t):
    # A run that ends with 127 or 126 says what was not there, or could not
    # be run: a program behind nice, a file not built yet, a script that is
    # not executable.
    setup(t)
    p = t.path("why")
    t.write("why/run.py", "print('hi')\n")
    t.write("why/run.sh", "echo hi\n")
    t.write("why/.blit/run.json", '{ "configurations": [ { "name": "niced", "program": "/usr/bin/nice", "args": "-n 10 blit-no-such-tool" },'
            ' { "name": "unbuilt", "program": "build/inventory" }, { "name": "script", "program": "run.sh" }, { "name": "py", "program": "run.py" } ] }\n')

    def why(name):
        got = t.once("workdir:%s;frame;buildrun:%s;buildwait;problemsdump" % (p, name), size="1000x700")
        return [l.split(" | ")[0] for l in got if l.startswith("button:")][-1:]

    t.check("a program behind nice: named", why("niced"), ["button: ▶ niced · failed (blit-no-such-tool is not installed)"])
    t.check("a file not there: not built yet", why("unbuilt"), ["button: ▶ unbuilt · failed (build/inventory is not there (not built yet?))"])
    t.check("a script that cannot be run: why", why("script"), ['button: ▶ script · failed (run.sh cannot be run (not executable))'])
    t.check("a Python file: run with the project's Python", why("py"), ['button: ▶ py'])


def test_a_task_finds_what_blit_finds(t):
    # Vivado off the PATH, where AMD installs it: blit's own features find
    # it, and a task (behind nice) finds it too.
    setup(t)
    p = t.path("hw")
    t.write("xilinx/2026.2/Vivado/bin/vivado", '#!/bin/sh\necho "vivado ran: $*"\n', 0o755)
    t.write("hw/.vscode/tasks.json", '{ "version": "2.0.0", "tasks": [ { "label": "implement", "type": "shell", "command": "nice -n 10 vivado -mode batch" } ] }\n')
    def run(homes):
        got = t.once("workdir:%s;frame;buildrun:implement;buildwait;problemsdump" % p, size="1000x700", env={"BLIT_VIVADO_HOMES": homes})
        return [l.split(" | ")[0] for l in got if l.startswith("button:")][-1:]

    t.check("the task ran the Vivado blit found", run(t.path("xilinx")), ["button: ▶ implement"])
    t.check("(none found: named, behind nice)", run(t.path("nowhere")), ["button: ▶ implement · failed (vivado is not installed)"])


# A python3 whose venv makes a stand-in, and whose pip writes what it is asked: nothing is fetched.
FAKE_PYTHON = """#!/bin/sh
case "$1 $2" in
"-m venv")
    mkdir -p "$3/bin"
    cp "$0" "$3/bin/python"
    [ -e nopip ] && exit 1  # (Debian's without python3-venv: the folder made, no pip in it)
    cp "$0" "$3/bin/pip" ;;
"-m pip") shift 2; echo "$0 $*" >>pip.txt ;;
*) exit 1 ;;
esac
"""


def test_a_virtual_environment_made(t):
    # A Python project with no environment of its own: a task makes one and
    # installs what it needs; none where there is one, or another tool's.
    setup(t)
    t.write("bin/python3", FAKE_PYTHON, 0o755)
    env = {"PATH": t.path("bin") + ":" + t.env.get("PATH", os.environ["PATH"])}
    p = t.path("ve")
    t.write("ve/main.py", "print(1)\n")
    t.write("ve/requirements.txt", "rich\n")
    make = "buildsettle;buildrun:Create .venv;buildwait;settle;frame;builddump"
    pip = lambda: open(p + "/pip.txt").read() if os.path.exists(p + "/pip.txt") else ""
    t.check("offered", run(t, p, "buildsettle;builddump", env=env), "Python: >Run Run the file Install requirements Create .venv")
    t.write("ve/nopip", "")
    run(t, p, make, env=env)
    t.check("no pip to be had: nothing left behind, nothing installed", (os.path.exists(p + "/.venv"), pip()), (False, ""))
    os.remove(p + "/nopip")
    t.check("made: it is the project's, and not offered again", run(t, p, make, env=env), "Python: >Run Run the file Install requirements (last: 0)")
    t.check("the requirements installed in it", pip(), ".venv/bin/python -m pip install -r requirements.txt\n".replace("-m pip ", ""))
    p = t.path("vp")
    t.write("vp/pyproject.toml", '[project]\nname = "p"\n')
    run(t, p, make, env=env)
    t.check("a package: installed in it", pip(), ".venv/bin/python install -e .\n")
    t.write("vo/pyproject.toml", '[tool.poetry]\nname = "p"\n')
    t.check("Poetry's: not offered", "Create .venv" in run(t, t.path("vo"), "buildsettle;builddump", env=env), False)


def test_a_vcpkg_library_added(t):
    # "Add a library to the project…" in a CMake project: vcpkg's ports, the
    # one chosen put in vcpkg.json (made, then added to; an open tab's text),
    # and its CMake lines said for the project's own target.
    setup(t)
    p = t.path("vl")
    t.write("vl/CMakeLists.txt", "cmake_minimum_required(VERSION 3.21)\nproject(Tally CXX)\nadd_executable(tally main.cpp)\n")
    m = t.write("vl/main.cpp", "#include <fmt/core.h>\nint main() {}\n")
    j = p + "/vcpkg.json"
    add = "buildsettle;command:Add a library to the project…;settle;frame;finddump"
    out = t.once("workdir:%s;frame;%s;key:Return;settle;frame;lsptext" % (p, add), m)
    t.check("the ports, looked for by the #include's folder", [l for l in out if l.startswith("pick")], ["pick [fmt] 1 : >fmt  11.0.2  — Formatting"])
    with open(j) as f:
        t.check("vcpkg.json made", f.read(), '{\n  "name": "tally",\n  "version-string": "0.1.0",\n  "dependencies": [\n    "fmt"\n  ]\n}\n')
    t.check("how it is used, by the target here", "find_package(fmt CONFIG REQUIRED) / target_link_libraries(tally PRIVATE fmt::fmt)" in out[-1], True)
    out = t.once("workdir:%s;frame;%s;key:Return;settle" % (p, add), m)
    t.check("one there already: said", out[-1], "blit: vcpkg.json asks for fmt already")
    t.once("workdir:%s;frame;open:%s;%s;text:zlib;key:Return;settle" % (p, j, add), m)
    with open(j) as f:
        t.check("another, in the open tab and saved", f.read(), '{\n  "name": "tally",\n  "version-string": "0.1.0",\n  "dependencies": [\n    "fmt",\n    "zlib"\n  ]\n}\n')
    got = run(t, p, "buildsettle;command:Add a library to the project…;settle", env={"VCPKG_ROOT": t.path("none"), "PATH": "/usr/bin:/bin"})
    t.check("no vcpkg here: said", got, "blit: vcpkg is not to be found: VCPKG_ROOT says where it is, or clone it to ~/vcpkg")


def test_a_build_file_made_in_blit(t):
    # A build file made and saved in blit: the Build tab has it at once,
    # without Ctrl+R (look again).
    setup(t)
    p = t.path("made")
    os.makedirs(p)
    got = run(t, p, "builddump;open:%s/CMakeLists.txt;key:i;text:project(x);key:Escape;save;settle;builddump" % p, n=2)
    t.check("before: none; saved: CMake's tasks", got, "nothing|CMake: >Build Test Configure")


def test_a_run_configuration_written(t):
    # A run configuration written in run.json while the Run button runs a
    # build task: it is what Run and F5 run from then on (and the Debug tab
    # says where it is from); written while one of run.json's is chosen,
    # that one is kept.
    setup(t)
    p = t.path("written")
    os.makedirs(p + "/.blit")
    t.write("written/Makefile", "all:\n\ttrue\n")
    # (Put in place once the folder's tasks are read, and looked at again: as
    # saving it in blit, or the watcher hearing of it, has them looked at.)
    t.write("written/.blit/new.json", '{ "configurations": [ { "name": "inv", "program": "inv" } ] }\n')
    got = run(t, p, "builddump;lua:os.rename('%s/.blit/new.json', '%s/.blit/run.json');command:Look for build systems again;buildsettle;builddump;debugpanel;debugrows:Configuration:2" % (p, p), n=4)
    t.check("written: Run and F5 run it, and the Debug tab says where it is from", got,
            "Make: >make make all compile_commands.json|blit: inv (run.json) is what Run and F5 run now|Run: >inv | Make: make make all compile_commands.json|Configuration | inv (run.json)" + (" · lldb-dap" if sys.platform == "darwin" else ""))


def test_run_with_arguments(t):
    # "Run with arguments…": the configuration chosen, once, with arguments
    # typed or picked from those it ran with last (its own among them).
    # envFile: a .env file's variables, under the configuration's env.
    setup(t)
    r = t.path("ra")
    t.write("ra/show", '#!/bin/sh\necho "args: $* from: $FROM_FILE over: $OVER" > ran.txt\n')
    os.chmod(r + "/show", 0o755)
    t.write("ra/vars.env", "FROM_FILE=file\nOVER=file\n")
    t.write("ra/.blit/run.json", '{ "configurations": [ { "name": "show", "program": "show", "args": "own", "envFile": "vars.env", "env": { "OVER": "env" } } ] }\n')

    def ran():
        with open(r + "/ran.txt") as f:
            return f.read().strip()

    t.check("envFile under env", run(t, r, "runconfdump"), "show | debug: show own in ra FROM_FILE=file OVER=env | profile: show own in ra FROM_FILE=file OVER=env")
    t.check("listed: new ones, then its own", run(t, r, "buildsettle;command:Run with arguments…;finddump"), "pick [] 2 : >New arguments… own")
    run(t, r, "buildsettle;command:Run with arguments…;key:Return;key:cmd+a;key:BackSpace;text:a 'b c';key:Return;buildwait")
    t.check("typed: run with them, once", ran(), "args: a b c from: file over: env")
    run(t, r, "buildrun;buildwait")
    t.check("Run again: its own", ran(), "args: own from: file over: env")
    t.write("ra/.blit/run.json", '{ "configurations": [ { "name": "show", "program": "show", "envFile": "gone.env" } ] }\n')
    t.check("an envFile not there: a problem in run.json", run(t, r, "buildsettle;builddump", n=2, sep=" ;; "), "blit: .blit/run.json: show's envFile gone.env is not there ;; Run: >show")


def test_a_preset_with_no_build_preset(t):
    # A folder only a configure preset names has the folder's own tasks; one
    # that a build preset builds is that preset's.
    setup(t)
    t.write("po/CMakeLists.txt", "project(po C)\n")
    t.write("po/CMakePresets.json", '{"version": 6, "configurePresets": [{"name": "dev", "binaryDir": "${sourceDir}/build/dev"}, {"name": "rel", "binaryDir": "${sourceDir}/build/rel"}],'
            ' "buildPresets": [{"name": "rel", "configurePreset": "rel"}]}\n')
    for d in ("dev", "rel"):
        t.write("po/build/%s/CMakeCache.txt" % d, "")
        t.write("po/build/%s/build.ninja" % d, "")
    got = run(t, t.path("po"), "builddump")
    t.check("the folder of the preset with no build preset is built", [k in got for k in ("Configure (dev)", "Build (rel)", "Build (build/dev)", "Build (build/rel)")], [True, True, True, False])


def test_make_beside_a_simulation(t):
    # A target whose name another's begins with ("build", beside "build_sim:"
    # which runs a simulator) is no simulation: what needs the build (the
    # debugger) makes it first.
    setup(t)
    t.write("ms2/Makefile", "build:\n\t@echo built > built.txt\nbuild_sim:\n\tiverilog -o sim tb.v\n")
    t.write("ms2/.blit/run.json", '{ "configurations": [ { "name": "app", "program": "app" } ] }\n')
    P = t.path("ms2")
    f = t.write("ms2/a.c", "int main(void) { return 0; }\n")
    run(t, P, "open:%s;frame;buildsettle;key:F5;buildwait;debugwait:idle" % f)
    t.check("Debug: the folder's build first", os.path.exists(P + "/built.txt"), True)


def test_the_projects_build_is_no_simulation(t):
    # A Makefile whose first target runs a simulator: "Build the project"
    # runs the folder's build, and where it has none says so.
    setup(t)
    t.write("ms3/Makefile", "sim:\n\t@echo simulated > simulated.txt; true || iverilog -o sim tb.v\n")
    P = t.path("ms3")
    f = t.write("ms3/a.c", "int main(void) { return 0; }\n")
    got = t.once("workdir:%s;frame;open:%s;frame;buildsettle;command:Build the project;buildwait" % (P, f))
    t.check("none: said", ([l for l in got if "Nothing here builds" in l] != [], os.path.exists(P + "/simulated.txt")), (True, False))
    t.write("ms3/.blit/tasks.json", '{ "tasks": [ { "label": "Build", "command": "echo built > built.txt" } ] }\n')
    run(t, P, "open:%s;frame;buildsettle;command:Build the project;buildwait" % f)
    t.check("the build, not the simulation", (os.path.exists(P + "/built.txt"), os.path.exists(P + "/simulated.txt")), (True, False))


def test_warnings_carried_past_a_stop(t):
    # A warning in a file a later run did not compile stands: after one that
    # was stopped, and after one that compiled a file whose name has its in it.
    setup(t)
    P = t.path("car")
    t.write("car/main.c", "int x;\n")
    t.write("car/domain.c", "int y;\n")
    t.write("car/go.sh", "case $(cat n 2>/dev/null) in\n'') echo 1 >n; echo 'main.c:1:1: warning: kept' ;;\n1) echo 2 >n; echo 'cc -c domain.c' ;;\n*) echo 'cc -c domain.c'; sleep 30 ;;\nesac\n")
    t.write("car/.blit/tasks.json", '{ "tasks": [ { "label": "Go", "command": "sh go.sh" } ] }\n')
    f = P + "/domain.c"
    twice = "workdir:%s;frame;buildsettle;buildrun:Go;buildwait;buildrun:Go;buildwait;" % P
    t.check("past a file whose name ends as its does", "main.c | >W 1:1 kept" in t.once(twice + "problemsdump", f)[-1], True)
    os.remove(P + "/n")
    t.check("past a run stopped", "main.c | >W 1:1 kept" in t.once(twice + "buildrun:Go;buildtextwait:domain.c;command:Stop the build;buildwait;problemsdump", f)[-1], True)


def test_a_place_in_a_folder_with_a_space(t):
    setup(t)
    P = t.path("sp")
    t.write("sp/My Project/src/a.c", "int a;\nint b;\nint c;\n")
    t.write("sp/.blit/tasks.json", '{ "tasks": [ { "label": "Say", "command": "echo \'My Project/src/a.c:3:5: note this\'" } ] }\n')
    f = t.write("sp/b.txt", "b\n")
    got = t.once("workdir:%s;frame;buildsettle;buildrun:Say;frame;buildwait;frame;termclick:Project/src;frame;statusdump" % P, f)[-1]
    t.check("Cmd+click: the file, its folder's space in the path", ("a.c" in got, "Ln 3, Col 5" in got), (True, True))


def test_numbers_and_booleans_in_run_json(t):
    # "args" and "env" as they were written; what has no text is said.
    setup(t)
    t.write("nb/show", '#!/bin/sh\necho "$* | $PORT $RATE $FAST $BIG" > ran.txt\n')
    os.chmod(t.path("nb/show"), 0o755)
    t.write("nb/.blit/run.json", '{ "configurations": [ { "name": "show", "program": "show", "args": ["-p", 8080, 0.5, true, "x y"], "env": { "PORT": 8080, "RATE": 1.50, "FAST": false, "BIG": 12345678901234567890 } } ] }\n')
    P = t.path("nb")
    run(t, P, "buildrun;buildwait")
    with open(P + "/ran.txt") as f:
        t.check("as they were written", f.read().strip(), "-p 8080 0.5 true x y | 8080 1.50 false 12345678901234567890")
    t.write("nb/.blit/run.json", '{ "configurations": [ { "name": "show", "program": "show", "args": ["a", ["b"]], "env": { "PORT": null } } ] }\n')
    got = run(t, P, "buildsettle;builddump", n=2, sep=" ;; ")
    t.check("one that has no text: said", "show's env PORT is no text, number, true or false: left out" in got or 'show\'s argument ["b"] is no text, number, true or false: left out' in got, True)
    t.write("nb/.blit/tasks.json", '{ "tasks": [ { "label": "say", "command": "./show", "args": [1, true], "env": { "PORT": 7 } } ] }\n')
    t.write("nb/.blit/run.json", "{}\n")
    run(t, P, "buildsettle;buildrun:say;buildwait")
    with open(P + "/ran.txt") as f:
        t.check("a task's too", f.read().strip().split("  ")[0].rstrip(), "1 true | 7")


def test_the_file_in_front_run_and_debugged(t):
    # VS Code's usual "Python: Current File": "program": "${file}", its folder
    # "${fileDirname}": the file in front as it is run or debugged, not a file
    # of that name.
    setup(t)
    P = t.path("cur")
    t.write("cur/.vscode/launch.json", '{ "version": "0.2.0", "configurations": [ { "name": "Current File", "type": "debugpy", "request": "launch", "program": "${file}",'
            ' "args": ["${fileBasenameNoExtension}", 3], "cwd": "${fileDirname}", "env": { "N": 5, "NONE": null } } ] }\n')
    for name in ("one", "two"):
        t.write("cur/sub/%s.py" % name, "import os, sys\nopen('ran-%s.txt', 'w').write(' '.join(sys.argv[1:]) + ' ' + os.environ.get('N', '-') + ' ' + str('NONE' in os.environ))\n" % name)
    run(t, P, "open:%s/sub/two.py;frame;buildsettle;buildrun;buildwait" % P)
    t.check("run: the file in front, in its folder", sorted(os.listdir(P + "/sub")), ["one.py", "ran-two.txt", "two.py"])
    with open(P + "/sub/ran-two.txt") as f:
        t.check("its arguments and variables", f.read(), "two 3 5 False")
    env = {"XDG_DATA_HOME": t.path("data-none"), "BLIT_DEBUGPY_URL": t.path("no-such.whl")}
    got = run(t, P, "open:%s/sub/one.py;frame;buildsettle;key:F5;debugwait:idle;runconfdump" % P, env=env)
    t.check("what F5 debugs", got, "Current File | debug: one.py 'one' 3 in sub N=5 | profile: one.py 'one' 3 in sub N=5")
    got = "\n".join(t.once("workdir:%s;frame;buildsettle;term;frame;termwait:$;command:Start or continue debugging;debugwait:idle;frame" % P, env=env))
    t.check("with no file in front: said", "Current File debugs the file in front: open one first" in got, True)


def test_run_has_the_projects_python(t):
    # Run, F5 and the tests with one Python: the one chosen for the project
    # or found for it (uv's, Poetry's), not the PATH's.
    setup(t)
    t.write("top/env/bin/python", '#!/bin/sh\ncase "$1" in *.py) echo "the project\'s" > ran.txt;; *) exec python3 "$@";; esac\n')
    os.chmod(t.path("top/env/bin/python"), 0o755)
    t.write("top/main.py", "open('ran.txt', 'w').write('another')\n")
    t.write("top/.blit/run.json", '{ "configurations": [ { "name": "main", "program": "main.py" } ] }\n')
    P = t.path("top")
    t.init(INIT + 'blit.opt.python.interpreter = "env/bin/python"\n')
    run(t, P, "buildsettle;buildrun;buildwait")
    with open(P + "/ran.txt") as f:
        t.check("Run has it", f.read().strip(), "the project's")


def test_one_build_first_at_a_time(t):
    # What waits for a build goes on waiting when something else asks for a
    # build first: that is refused, and said, in place of taking its place.
    setup(t)
    P = t.path("one")
    t.write("one/.blit/tasks.json", '{ "tasks": [ { "label": "Build", "command": "sleep 1; echo built >>%s; exit 3" } ] }\n' % t.path("log"))
    f = t.write("one/a.c", "int main(void) { return 0; }\n")
    got = [l for l in t.once("workdir:%s;frame;buildsettle;debug:program=%s/app;key:F5;command:Record a profile;key:F5;buildwait;frame" % (P, P), f) if l.startswith("blit: ")]
    t.check("the first goes on, the others said", got, ["blit: Debug waits for Build: Record did not start", "blit: Debug waits for Build already", "blit: Build failed: Debug did not start"])
    with open(t.path("log")) as log:
        t.check("built once", log.read(), "built\n")


def test_a_build_again_with_its_terminal_hidden(t):
    # The last run is found in the hidden terminals too: it ends as the same
    # task is run again, and does not go on beside it.
    setup(t)
    P = t.path("hid")
    t.write("hid/slow.sh", "echo start >>log\n[ -e once ] || { touch once; sleep 4; }\necho end >>log\n")
    t.write("hid/.blit/tasks.json", '{ "tasks": [ { "label": "Slow", "command": "sh slow.sh" } ] }\n')
    f = t.write("hid/a.txt", "a\n")
    hide = "command:Show or hide the terminal;frame;" * 2  # (the keyboard there, then away)
    t.once("workdir:%s;frame;buildsettle;buildrun:Slow;wait:700;%sbuildrun:Slow;buildwait;wait:4500" % (P, hide), f)
    with open(P + "/log") as log:
        t.check("the first never got to its end", log.read(), "start\nstart\nend\n")


def test_a_build_first_in_a_folder_elsewhere(t):
    # A task's cwd that is a whole path is that folder, before F5 as well.
    setup(t)
    P = t.path("abs")
    os.makedirs(t.path("far/away"))
    t.write("abs/.blit/tasks.json", '{ "tasks": [ { "label": "Build", "command": "pwd -P >>%s; exit 3", "cwd": "%s" } ] }\n' % (t.path("log"), t.path("far/away")))
    f = t.write("abs/a.c", "int main(void) { return 0; }\n")
    t.once("workdir:%s;frame;buildsettle;debug:program=%s/app;key:F5;buildwait;frame" % (P, P), f)
    with open(t.path("log")) as log:
        t.check("run there", log.read().strip(), os.path.realpath(t.path("far/away")))

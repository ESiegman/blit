"""C and C++ around the build (src/app/appclang.cpp, src/app/appcxxtools.cpp): a
file compiled on its own with its own command, the command shown, a
header's context, the compiler's fixes made, an overload's candidates, the
chains of "required from" shut, the problems merged, define sets, a macro
expanded, the include graph, CMake's cache and targets, a source added to a
target, ELF files inspected and compared, an undefined symbol's library,
and two compilers' assembly. With the machine's g++ (g++-16 on macOS CI).
"""

import json
import os
import re
import shutil
import subprocess
import time

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"


def cxx(t):
    return t.tool("g++-16", "g++", "c++")


def run(t, folder, script, n=1, env=None):
    e = {"BLIT_INIT": t.write("plain.lua", INIT)}
    e.update(env or {})
    cc = shutil.which("g++-16") or shutil.which("g++") or shutil.which("c++") or "c++"
    # (The compiler's path, and the platform, as every machine has them; and
    # GCC's quotes, which are ‘ ’ in a UTF-8 locale and ' ' in the C one.)
    out = [l.replace(t.dir, "~").replace(cc, "CXX").replace(", Linux)", ", OS)").replace(", Darwin)", ", OS)").replace("\u2018", "'").replace("\u2019", "'")
           for l in t.once("workdir:%s;frame;%s" % (folder, script), size="1200x700", env=e)]
    return out[-1] if n == 1 else " / ".join(out[-n:])


def project(t, name, files, units, flags=None):
    """A folder with these files and a compile_commands.json for the units (each with flags[unit] after -std)."""
    d = t.path(name)
    for rel, text in files.items():
        t.write(os.path.join(name, rel), text)
    cc = cxx(t)
    db = [{"directory": d, "file": os.path.join(d, u), "arguments": [cc, "-std=c++20"] + (flags or {}).get(u, []) + ["-c", u, "-o", u + ".o"]} for u in units]
    t.write(os.path.join(name, "compile_commands.json"), json.dumps(db, indent=1))
    return d


def test_compile_this_file(t):
    p = project(t, "one", {"a.cpp": "int main() {\n    std::string s = \"x\";\n    return static_cast<int>(s.size());\n}\n"}, ["a.cpp"])
    go = "open:%s/a.cpp;command:Compile this file;buildwait" % p
    t.check("the file alone, with its own command: its problems", run(t, p, go + ";problemsdump"), "button: ▶  · 2 errors | Compile a.cpp 2 · failed (exit 1) | file a.cpp | >▸E 2:10 'string' is not a member of 'std' | E 3:29 's' was not declared in this scope")
    t.check("the command, as run", run(t, p, go + ";clangwait:Compile"), "clang: Compile a.cpp: CXX -std=c++20 -c a.cpp -fdiagnostics-parseable-fixits -o /dev/null | ")
    t.check("the compiler's fix, made", run(t, p, go + ";key:Down;command:Apply the compiler's fix;docdump:3", n=6), '  #include <string> /   int main() { / > |    std::string s = "x"; /       return static_cast<int>(s.size()); /   } /   ')
    t.check("the command shown in a tab", run(t, p, "open:%s/a.cpp;command:Show this file's compile command;docdump" % p), "> |CXX -std=c++20 -c a.cpp -o a.cpp.o")


def test_the_database_that_has_the_file(t):
    # Of two databases, the first without the file: the one that has it.
    p = project(t, "two", {"a.cpp": "int a;\n", "b.cpp": "int b;\n"}, ["a.cpp"])
    db = json.load(open(p + "/compile_commands.json"))
    os.makedirs(p + "/build")
    os.rename(p + "/compile_commands.json", p + "/build/compile_commands.json")
    db[0]["file"] = db[0]["file"].replace("a.cpp", "b.cpp")
    db[0]["arguments"] = [a.replace("a.cpp", "b.cpp") for a in db[0]["arguments"]] + ["-DB=1"]
    t.write("two/build/two/compile_commands.json", json.dumps(db))
    t.check("its command, from there", run(t, p, "open:%s/b.cpp;command:Show this file's compile command;docdump" % p), "> |CXX -std=c++20 -c b.cpp -o b.cpp.o -DB=1")


CHAIN = """template <class T> int f0(T x) { return x.nope; }
template <class T> int f1(T x) { return f0(x); }
template <class T> int f2(T x) { return f1(x); }
template <class T> int f3(T x) { return f2(x); }
template <class T> int f4(T x) { return f3(x); }
template <class T> int f5(T x) { return f4(x); }
int main() { return f5(1); }
"""

OVERLOAD = """#include <string>
void take(int);
void take(const std::string&, int);
int main() {
    take(1.5, 2);
}
"""


def test_chains_and_candidates(t):
    p = project(t, "chain", {"c.cpp": CHAIN, "o.cpp": OVERLOAD}, ["c.cpp", "o.cpp"])
    go = "open:%s/c.cpp;command:Compile this file;buildwait;key:cmd+shift+m;key:Right" % p
    t.check("a long chain of required from: its first and last, the rest in a row", run(t, p, go + ";problemsdump"), "button: ▶  · 1 error | Compile c.cpp 1 · failed (exit 1) | file c.cpp | >▾E 1:43 request for member 'nope' in 'x', which is of non-class type 'int' |   In instantiation of 'int f0(T) [with T = int]' |   ⋯ 5 more |   7:23 required from here")
    t.check("Enter on that row: the whole chain", run(t, p, go + ";key:Down;key:Down;key:Return;problemsdump"), "button: ▶  · 1 error | Compile c.cpp 1 · failed (exit 1) | file c.cpp | ▾E 1:43 request for member 'nope' in 'x', which is of non-class type 'int' |   In instantiation of 'int f0(T) [with T = int]' | >  2:43 required from 'int f1(T) [with T = int]' |   3:43 required from 'int f2(T) [with T = int]' |   4:43 required from 'int f3(T) [with T = int]' |   5:43 required from 'int f4(T) [with T = int]' |   6:43 required from 'int f5(T) [with T = int]' |   7:23 required from here")
    t.check("Down goes past the row shut, not into the notes it stands for", run(t, p, go + ";key:Down;key:Down;key:Down;problemsdump"), "button: ▶  · 1 error | Compile c.cpp 1 · failed (exit 1) | file c.cpp | ▾E 1:43 request for member 'nope' in 'x', which is of non-class type 'int' |   In instantiation of 'int f0(T) [with T = int]' |   ⋯ 5 more | >  7:23 required from here")
    o = "open:%s/o.cpp;command:Compile this file;buildwait;key:cmd+shift+m" % p
    t.check("an overload's candidates: its notes", run(t, p, o + ";key:Right;problemsdump"), "button: ▶  · 1 error | Compile o.cpp 1 · failed (exit 1) | file o.cpp | >▾E 5:9 no matching function for call to 'take(double, int)' |   there are 2 candidates |   2:6 candidate 1: 'void take(int)' |   candidate expects 1 argument, 2 provided |   3:6 candidate 2: 'void take(const std::string&, int)' |   3:11 no known conversion for argument 1 from 'double' to 'const std::string&' {aka 'const std::string&'}")
    t.check("as a table: each one's signature, place and why not", run(t, p, o + ";command:Show the overload's candidates;tablewait;tabledump"), "Candidates: no matching function for call to 'take(double, i 2 rows 4 cols tab | cursor 1,1 | cols ## CandidateT WhereT Why notT | rows 1:1,void take(int),o.cpp:2,candidate expects 1 argument, 2 provided 2:2,void take(const std::string&, int),o.cpp:3,no known conversion for argument 1 from 'double' to 'const std::string&' {aka 'const std::string&'}")
    t.check("the problem's line in the output it was read from", run(t, p, o + ";command:Show the problem's line in the build output;clangwait:output line"), "clang: output line 1 | ")


def test_a_headers_context(t):
    files = {"h.h": "#pragma once\nint from();\n", "a.cpp": '#include "h.h"\nint a() { return from(); }\n', "b.cpp": '#include "h.h"\nint b() { return from(); }\n', "sub/c.cpp": '#include "../h.h"\n'}
    p = project(t, "ctx", files, ["a.cpp", "b.cpp", "sub/c.cpp"], {"a.cpp": ["-DFROM_A"], "b.cpp": ["-DFROM_B"]})
    h = "open:%s/h.h" % p
    t.check("a header's command: a source's that includes it, made a header's", run(t, p, h + ";command:Show this file's compile command;clangwait:h.h"), "clang: CXX -std=c++20 -DFROM_A -x c++-header ~/ctx/h.h | ")
    t.check("the sources that include it, to choose from", run(t, p, h + ";command:Choose the header's context…;settle;finddump"), "pick [] 4 : >● As clangd chooses (its own guess)   a.cpp   b.cpp   sub/c.cpp")
    t.check("one chosen: the header read with its flags", run(t, p, h + ";command:Choose the header's context…;settle;key:Down;key:Down;key:Return;command:Show this file's compile command;clangwait:FROM_B"), "clang: CXX -std=c++20 -DFROM_B -x c++-header ~/ctx/h.h | ")
    t.check("kept for the project", run(t, p, h + ";command:Show this file's compile command;clangwait:FROM_B"), "clang: CXX -std=c++20 -DFROM_B -x c++-header ~/ctx/h.h | ")
    t.check("and the header compiled through it", run(t, p, h + ";command:Compile this file;buildwait;clangwait:through"), "clang: Compile h.h (through b.cpp): CXX -std=c++20 -DFROM_B -c b.cpp -fdiagnostics-parseable-fixits -o /dev/null | ")
    t.check("who includes it: directly and through others, and what a change rebuilds", run(t, p, h + ";command:Show who includes this file;clangwait:included by"), "clang: h.h: included by 3 files directly, 3 in all; a change rebuilds 3 translation units | ")
    t.check("a file's include tree", run(t, p, "open:%s/sub/c.cpp;command:Show the file's include tree;clangwait:headers;docdump:3" % p, n=4), "> |sub/c.cpp /     ▸ h.h /    /   1 project headers reached; a change to c.cpp rebuilds 1 translation unit")


def test_a_macro_expanded(t):
    m = "#define SQ(x) ((x) * (x))\n#define TWICE(x) (SQ(x) + SQ(x))\nint v = TWICE(3);\n"
    p = project(t, "mac", {"m.cpp": m}, ["m.cpp"])
    t.check("a step at a time, then whole", run(t, p, "open:%s/m.cpp;key:Down;key:Down;%s;command:Expand the macro here;clangwait:= ;floatdump" % (p, ";".join(["key:Right"] * 9))), "TWICE: a step at a time, then whole /   TWICE(3) / 1 (SQ(3) + SQ(3)) / 2 (((3) * (3)) + ((3) * (3))) / = (((3) * (3)) + ((3) * (3)))")


def test_define_sets(t):
    p = project(t, "defs", {"d.cpp": "int x;\n", ".blit/defines.json": '{"sets": {"release": ["-DNDEBUG"], "fx": "FEATURE_X=1 -DLOG=2"}}\n'}, ["d.cpp"])
    t.check("the sets, to choose from", run(t, p, "open:%s/d.cpp;command:Choose the preprocessor defines…;finddump" % p), "pick [] 4 : >● None (the build's own flags)   release  · -DNDEBUG   fx  · -DFEATURE_X=1 -DLOG=2   Edit the define sets (.blit/defines.json)")
    t.check("one chosen: given to the file's command", run(t, p, "open:%s/d.cpp;command:Choose the preprocessor defines…;key:Down;key:Down;key:Return;command:Show this file's compile command;clangwait:FEATURE" % p), "clang: CXX -std=c++20 -c d.cpp -o d.cpp.o -DFEATURE_X=1 -DLOG=2 | ")


def test_the_problems_merged(t):
    # The build's problems and a language server's in one list, by file and
    # line, each tagged with what said it; one both say, once.
    fake = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    lua = 'blit.opt.lsp.servers.fake = { command = { "%s", "--name", "c" }, languages = { "cpp" }, roots = { ".root" } }\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n' % fake
    p = project(t, "merge", {".root": "", "a.cpp": "#error found ERROR\nint main() { return nope; }\n"}, ["a.cpp"])
    go = "open:%s/a.cpp;lspsettle;command:Compile this file;buildwait;diagwait" % p
    env = {"BLIT_INIT": t.write("merge.lua", lua)}
    t.check("apart: the run's, then the server's", run(t, p, go + ";problemsdump", env=env), "button: ▶  · 2 errors | Compile a.cpp 2 · failed (exit 1) | file a.cpp | >E 1:2 #error found ERROR | E 2:21 'nope' was not declared in this scope |  | Problems 2 | file a.cpp | H 1 text:4d56759044137810 | E 1 found ERROR")
    t.check("merged: one list by file, each tagged", run(t, p, go + ";command:Merge the build's and the language servers' problems, or keep them apart;problemsdump", env=env), "button: ▶  · 2 errors | Compile a.cpp 2 · failed (exit 1) | file a.cpp | >[Compile a.cpp] E 1:2 #error found ERROR | [c] H 1 text:4d56759044137810 | [Compile a.cpp] E 2:21 'nope' was not declared in this scope")


def test_elf_files(t):
    # (The binary inspector's own tests: binaries.py.)
    elf = os.path.join(t.here, "elf", "motor-m0.elf")
    got = run(t, t.dir, "open:%s/x.txt;command:Inspect a binary\u2026;key:ctrl+U;text:%s;key:Return;settle;bindump" % (t.dir, elf))
    t.check("an ELF file inspected", got.split("|")[3].split(" \u00b7 ")[:4], ["motor-m0.elf", "ELF", "executable", "ARM"])
    be = os.path.join(t.here, "elf", "motor-m0-be-dwarf4-zlib.elf")
    got = run(t, t.dir, "command:Compare two builds' sizes\u2026;key:ctrl+U;text:%s;key:Return;settle;frame;key:ctrl+U;text:%s;key:Return;settle;bindump" % (be, elf))
    t.check("two builds' sizes compared", got.split("|")[3], "motor-m0-be-dwarf4-zlib.elf \u21c4 motor-m0.elf  \u221236 B in memory")


def test_cmake_cache_and_targets(t):
    cmake = t.tool("cmake")
    cxx(t)
    p = t.path("cm")
    t.write("cm/CMakeLists.txt", "cmake_minimum_required(VERSION 3.20)\nproject(cm CXX)\noption(WITH_X \"Build with X\" OFF)\nadd_library(mathlib STATIC\n    m.cpp\n)\nadd_executable(app main.cpp)\ntarget_link_libraries(app PRIVATE mathlib)\ntarget_compile_definitions(app PRIVATE $<$<CONFIG:Debug>:DEBUG_BUILD>)\n")
    t.write("cm/m.cpp", "int twice(int x) { return 2 * x; }\n")
    t.write("cm/main.cpp", "int twice(int);\nint main() { return twice(1); }\n")
    t.write("cm/extra.cpp", "int extra() { return 3; }\n")
    gen = ["-G", "Ninja"] if shutil.which("ninja") else []
    subprocess.run([cmake, "-S", p, "-B", p + "/build", "-DCMAKE_BUILD_TYPE=Debug", "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON"] + gen, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True)
    t.check("the cache as a table", run(t, p, "open:%s/CMakeLists.txt;command:Show CMake's cache;tablewait;clangwait:variables" % p).endswith(" variables"), True)
    t.check("a variable's value at the cursor", run(t, p, "open:%s/CMakeLists.txt;key:Down;key:Down;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;key:Right;command:Show the CMake variable's value;floatdump" % p), "WITH_X (build's cache) / OFF / BOOL / Build with X")
    t.check("a generator expression worked out", run(t, p, "open:%s/CMakeLists.txt;%s;command:Work out the generator expression;floatdump" % (p, ";".join(["key:Down"] * 8))), "Generator expression (Debug, OS) / $<$<CONFIG:Debug>:DEBUG_BUILD> / = DEBUG_BUILD / ")
    t.check("a file added to a target", run(t, p, "open:%s/extra.cpp;command:Add this file to a CMake target…;settle;finddump" % p), "pick [] 2 : >app mathlib")
    run(t, p, "open:%s/extra.cpp;command:Add this file to a CMake target…;settle;key:Down;key:Return;clangwait:added" % p)
    with open(p + "/CMakeLists.txt") as f:
        t.check("written into the add_library's sources", f.read().split("add_executable")[0].split("OFF)\n")[1], "add_library(mathlib STATIC\n    m.cpp\n    extra.cpp\n)\n")

    # Its CMakeLists.txt open, with changes not saved yet: those stay, the
    # source added to them, and neither it nor the tab in front saved.
    def listed():
        with open(p + "/CMakeLists.txt") as f:
            return f.read()

    was = listed()
    t.write("cm/more.cpp", "int more() { return 4; }\n")
    add = "open:%s/more.cpp;%scommand:Add this file to a CMake target…;settle;key:Down;key:Return;clangwait:added;settle;"
    out = t.once("workdir:%s;open:%s/CMakeLists.txt;text:O# mine;key:Escape;%sopen:%s/CMakeLists.txt;frame;lsptext" % (p, p, add % (p, "text:O// new;key:Escape;"), p), size="1200x700", env=dict(t.env))
    text = [l for l in out if l.startswith("# mine")]
    t.check("unsaved changes kept, the source added after them", text and "m.cpp /     extra.cpp /     more.cpp / )" in text[-1], True)
    t.check("said not to be saved", [l for l in out if "Added more.cpp" in l and "not saved: it has changes of its own" in l] != [], True)
    t.check("the file as it was on disk", listed(), was)
    with open(p + "/more.cpp") as f:
        t.check("nor the tab in front saved", f.read(), "int more() { return 4; }\n")
    t.once("workdir:%s;open:%s/CMakeLists.txt;%s" % (p, p, add % (p, "")), size="1200x700", env=dict(t.env))
    t.check("open and as on disk: added, and saved", listed(), was.replace("extra.cpp\n", "extra.cpp\n    more.cpp\n"))


def test_an_undefined_symbols_library(t):
    if t.mac:
        t.skip("GNU ld's undefined reference here (Apple's ld says it its own way)")
    cc = cxx(t)
    t.tool("nm")
    p = t.path("ld")
    t.write("ld/lib/m.cpp", "int twice(int x) { return 2 * x; }\n")
    t.write("ld/main.cpp", "int twice(int);\nint main() { return twice(1); }\n")
    os.makedirs(p + "/build/CMakeFiles/mathlib.dir/lib")
    subprocess.run([cc, "-c", p + "/lib/m.cpp", "-o", p + "/build/CMakeFiles/mathlib.dir/lib/m.cpp.o"], check=True)
    t.write("ld/build/CMakeCache.txt", "CMAKE_BUILD_TYPE:STRING=Debug\n")
    t.write("ld/Makefile", "app:\n\t%s main.cpp -o build/app\n" % cc)
    got = run(t, p, "buildrun:make app;buildwait;problemsdump;command:Find the library that defines the undefined symbol;clangwait:target_link;finddump", n=5)
    # (The problem, as this machine's ld words it: as ld's own, or, where ld
    # names the file and function as newer GNU ld does, as the call's.)
    got = got.replace("file main.cpp | >E 1 undefined reference to `twice(int)' in `main'", "file ld | >E 1 ld returned 1 exit status")
    t.check("the library or object that defines it, and the line that links it", got, "button: ▶ make app · 1 error | make app 1 · failed (exit 2) | file ld | >E 1 ld returned 1 exit status / blit: Looking for twice(int) in the build's objects and libraries… / clang:  | ./CMakeFiles/mathlib.dir/lib/m.cpp.o  · target_link_libraries(<your target> PRIVATE mathlib) / pick [] 1 : >./CMakeFiles/mathlib.dir/lib/m.cpp.o  · target_link_libraries(<your target> PRIVATE mathlib)")


def test_two_compilers(t):
    a = cxx(t)
    b = t.tool("clang++", "g++", "c++")
    p = t.path("two")
    t.write("two/s.cpp", "int sq(int x) { return x * x; }\n")
    t.check("the assembly of each, side by side", run(t, p, "open:%s/s.cpp;command:Compare compilers' assembly…;finddump" % p).startswith("pick"), True)
    # Columns added: one compiler with two sets of options, each an assembly
    # tab linked to the file (the file's line 1: some lines in each); one
    # taken out again.
    cc = os.path.basename(a)
    add = "command:Add a compiler to the comparison…;text:%s;key:Return;text:%s;key:Return"
    got = run(t, p, "open:%s/s.cpp;%s;%s;asmdump:columns;command:Remove the compiler from the comparison;key:Return;asmdump:columns" % (p, add % (cc, "-O0"), add % (cc, "-O3")), n=3)
    got = re.sub(r"\b[1-9][0-9]* lines?", "N lines", got)
    t.check("two columns of one compiler, -O0 and -O3, each linked to the file; one taken out", got, "%s -O0: N lines | %s -O3: N lines / blit: Took %s -O0 out of the comparison / %s -O3: N lines" % (cc, cc, cc, cc))


LAYOUT = """
*** Dumping AST Record Layout
         0 | struct P
         0 |   char tag
         8 |   double value
        16 |   short n
           | [sizeof=24, dsize=24, align=8,
           |  nvsize=24, nvalign=8]

"""


def test_a_structs_layout(t):
    # Clang's -fdump-record-layouts, read into a table with the holes: a
    # stand-in clang++ here (first on the PATH) prints what clang 18 prints
    # for P, after checking it was asked for the layouts.
    p = t.path("lay")
    t.write("lay/p.cpp", "struct P {\n    char tag;\n    double value;\n    short n;\n};\n")
    t.write("bin/clang++", "#!/bin/sh\ncase \"$*\" in *-fdump-record-layouts*) cat <<'END'\n%s\nEND\n;; *) exit 1;; esac\n" % LAYOUT, mode=0o755)
    env = {"PATH": t.path("bin") + os.pathsep + os.environ.get("PATH", True)}
    t.check("each field's offset and size, the holes between", run(t, p, "open:%s/p.cpp;key:Down;command:Show the struct's layout;clangwait:padding;tablewait;tabledump" % p, env=env, n=2), "clang: struct P: 24 bytes, align 8, 13 of padding |  / Layout: P 5 rows 5 cols tab | cursor 1,1 | cols Offset# Size# FieldT TypeT NoteT | rows 1:0,1,tag,char, 2:1,7,(padding),,7 bytes of padding 3:8,8,value,double, 4:16,2,n,short, 5:18,6,(padding),,6 bytes of padding")
    # A compiler launcher before the compiler in the database: not the compiler.
    # (That one, not the clang++ on the PATH.)
    os.makedirs(t.path("own"))
    os.rename(t.path("bin/clang++"), t.path("own/clang++"))
    t.write("bin/clang++", "#!/bin/sh\nexit 1\n", mode=0o755)
    t.write("lay/build/compile_commands.json", json.dumps([{"directory": p, "command": "ccache %s -c p.cpp" % t.path("own/clang++"), "file": p + "/p.cpp"}]))
    t.check("by the compiler after ccache", run(t, p, "open:%s/p.cpp;key:Down;command:Show the struct's layout;clangwait:padding;tablewait;tabledump" % p, env=env, n=2).split(" |")[0], "clang: struct P: 24 bytes, align 8, 13 of padding")


def test_a_compiler_caches_hits(t):
    # A build through ccache: the run's summary ends with its hits.
    t.tool("ccache")
    cc = cxx(t)
    p = t.path("cc")
    t.write("cc/x.cpp", "int x() { return 1; }\n")
    past = time.time() - 10  # (ccache stores nothing for a file written less than a second before: an older one)
    os.utime(t.path("cc/x.cpp"), (past, past))
    t.write("cc/Makefile", "obj:\n\tccache %s -c x.cpp -o x.o\n" % cc)
    t.write("cc/build/CMakeCache.txt", "CMAKE_CXX_COMPILER_LAUNCHER:STRING=ccache\n")
    env = {"CCACHE_DIR": t.path("ccache")}
    t.check("a miss, then a hit", run(t, p, "buildrun:make obj;buildwait;clangwait:ccache 0/1;buildrun:make obj;buildwait;clangwait:ccache 1/1", env=env), 'clang:  | ccache 1/1 hits (100%)')


def test_sccache_is_not_ccache(t):
    # (A stand-in for it that runs the compiler: "sccache" has "ccache" in it.)
    cc = cxx(t)
    p = t.path("scc")
    t.write("scc/x.cpp", "int x() { return 1; }\n")
    t.write("scc/bin/sccache", '#!/bin/sh\ncase "$1" in\n--show-stats) echo "$@" >> "%s/asked"; echo "Compile requests 1";;\n*) exec "$@";;\nesac\n' % p, mode=0o755)
    t.write("scc/bin/ccache", '#!/bin/sh\necho "$@" >> "%s/wrong"\n' % p, mode=0o755)
    t.write("scc/Makefile", "sccache:\n\tsccache %s -c x.cpp -o x.o\n" % cc)
    run(t, p, "buildrun:make sccache;buildwait;settle;frame;statusdump", env={"PATH": p + "/bin:" + os.environ["PATH"]})
    t.check("asked of sccache, not ccache", (os.path.exists(p + "/asked"), os.path.exists(p + "/wrong")), (True, False))


def test_conan_and_vcpkg(t):
    # A CMake project with Conan's conanfile and vcpkg's manifest: Conan's
    # install as a task, given the build type; vcpkg's toolchain for each
    # configure, where VCPKG_ROOT is set.
    p = t.path("deps")
    t.write("deps/CMakeLists.txt", "project(x)\n")
    t.write("deps/conanfile.txt", "[requires]\nfmt/11.0.2\n")
    t.write("deps/vcpkg.json", '{"dependencies": ["fmt"]}\n')
    tasks = "lua:for _, x in ipairs(blit.build.tasks()) do print(x.name .. ': ' .. x.cmd) end"
    t.check("the tasks", run(t, p, "buildsettle;" + tasks, n=4), 'blit: Build: cmake -S . -B build ${VCPKG_ROOT:+"-DCMAKE_TOOLCHAIN_FILE=$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake"} && cmake --build build --parallel / blit: Test: ctest --test-dir build --output-on-failure / blit: Configure: cmake -S . -B build ${VCPKG_ROOT:+"-DCMAKE_TOOLCHAIN_FILE=$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake"} / blit: Conan install: conan install . --output-folder=build --build=missing')


def test_the_command_in_lua(t):
    p = project(t, "lua", {"a.cpp": "int a;\n", "a.h": "int b;\n"}, ["a.cpp"])
    t.check("a file's command, and a header's through its source", run(t, p, "lua:local c = blit.build.compile_command('%s/a.cpp') print(#c, c.dir == '%s', c.header);lua:local h = blit.build.compile_command('%s/a.h') print(h[#h], h.source:match('a.cpp$') ~= nil, h.header)" % (p, p, p), n=2), "blit: 6\ttrue\tfalse / blit: ~/lua/a.h\ttrue\ttrue")


FUZZ_TARGET = r"""#include <stddef.h>
#include <stdint.h>
#include <string.h>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size >= 3 && data[0] == 'B' && data[1] == 'U' && data[2] == 'G') {
        char buf[2];
        memcpy(buf, data, size);  // (overflows: the crash to find)
        return buf[1];
    }
    return 0;
}
"""


def test_fuzz_a_target(t):
    # "Fuzz a target…": a libFuzzer target (clang -fsanitize=fuzzer,address)
    # found in the build, fuzzed for a while from a seed that is close; the
    # crash kept in fuzz/crashes/NAME, the corpus in fuzz/corpus/NAME, a
    # page of how far it got; "Debug a fuzzing crash…" lists it.
    clang = t.tool("clang++", "clang++-21", "clang++-20", "clang++-19", "clang++-18")
    t.init(INIT)
    t.write("p/fuzz/parse.cpp", FUZZ_TARGET)
    t.write("p/fuzz/seeds/parse_fuzz/one", "BU")
    os.makedirs(t.path("p/build"), exist_ok=True)
    r = subprocess.run([clang, "-g", "-O1", "-fsanitize=fuzzer,address", t.path("p/fuzz/parse.cpp"), "-o", t.path("p/build/parse_fuzz")], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if r.returncode != 0:
        t.skip("clang could not build a libFuzzer target: " + r.stdout[-200:])
    P = t.path("p")
    # (AddressSanitizer's report unsymbolized: on CI's machines llvm-symbolizer
    # can take past buildwait's minute, and the crash file comes after it.)
    # (Added to what the nightly's sanitized run sets, not in place of it.)
    quick = {"ASAN_OPTIONS": ":".join(o for o in (t.env.get("ASAN_OPTIONS", ""), "symbolize=0") if o), "DEBUGINFOD_URLS": ""}
    # (text:60, the run's seconds: it ends at its crash, which a loaded
    # machine takes longer to come to, or at 60 s, which is buildwait's own
    # limit: waited for past that.)
    got = t.once("workdir:%s;frame;command:Fuzz a target…;settle;frame;finddump;key:Return;frame;text:60;key:Return;buildwait:150000;settle;frame;docdump:200;statusdump" % P, P + "/fuzz/parse.cpp", size="1400x800", env=quick)
    j = " / ".join(got)
    t.check("the target found in the build, libFuzzer's", "build/parse_fuzz  (libFuzzer)" in j, True)
    crashes = os.listdir(t.path("p/fuzz/crashes/parse_fuzz")) if os.path.isdir(t.path("p/fuzz/crashes/parse_fuzz")) else []
    if not any(c.startswith("crash-") for c in crashes):  # (what the fuzzer said, for the report)
        log = t.path("cache/fuzz-parse_fuzz.log")
        print("fuzz log:\n" + (open(log, errors="replace").read()[-3000:] if os.path.isfile(log) else "(none at %s)" % log))
    t.check("the crash kept", any(c.startswith("crash-") for c in crashes), True)
    t.check("the corpus kept", os.path.isdir(t.path("p/fuzz/corpus/parse_fuzz")), True)
    t.check("the page, and said", "Fuzzing parse_fuzz" in j and "1 crash" in j and "crash [fuzz/crashes/parse_fuzz/crash-" in j, True)
    got = t.once("workdir:%s;frame;command:Debug a fuzzing crash…;frame;finddump" % P, P + "/fuzz/parse.cpp", size="1400x800")
    t.check("Debug a fuzzing crash…: it, listed", "parse_fuzz: crash crash-" in " / ".join(got), True)


def test_a_fuzz_targets_time_and_corpus(t):
    # How long to fuzz: what is no time is said, and asked again, where it
    # ran until stopped; "1 s" is one. The project's own corpus
    # (fuzz/NAME/corpus) is taken though fuzz/corpus/NAME is there as well.
    # (The target a stand-in that says how it was run.)
    t.init(INIT)
    P = t.path("p")
    t.write("p/build/parse_fuzz", '#!/bin/sh\n# LLVMFuzzerTestOneInput INFO: Seed: \necho "$@" > "%s"\n' % t.path("args"), 0o755)
    t.write("p/build/plain", "#!/bin/sh\n", 0o755)
    t.write("p/a.cpp", "int a;\n")
    os.makedirs(P + "/fuzz/corpus/parse_fuzz")
    os.makedirs(P + "/fuzz/parse_fuzz/corpus")
    got = t.once("workdir:%s;frame;command:Fuzz a target\u2026;settle;frame;finddump;key:Return;frame;text:abc;key:Return;frame;finddump;text:2 min;key:Return;buildwait;settle" % P, P + "/a.cpp", size="1400x800")
    picks = [l for l in got if l.startswith(("pick ", "input "))]
    t.check("the one target", ("build/parse_fuzz  (libFuzzer)" in " ".join(picks), "plain" in " ".join(picks)), (True, False))
    t.check("no time: said", any("Not a time: abc" in l for l in got), True)
    t.check("and asked again, with it there", "[abc]" in picks[-1] if picks else picks, True)
    with open(t.path("args")) as f:
        args = f.read()
    t.check("the minutes as seconds", re.findall(r"-max_total_time=(\d+)", args), ["120"])
    t.check("the project's own corpus", args.split()[-1], os.path.realpath(P) + "/fuzz/parse_fuzz/corpus" if P + "/" not in args else P + "/fuzz/parse_fuzz/corpus")


def test_cxx20_modules(t):
    # The module graph of tests/cxxmodules (a project clang 21 and CMake
    # 4.2 build): each module's interface, partition, implementation unit
    # and importers; "Go to the imported module" on main.cpp's import opens
    # text's interface; a .cppm file is C++ to the editor.
    here = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "cxxmodules")
    files = {}
    for rel in ("CMakeLists.txt", "src/math.cppm", "src/math-ops.cppm", "src/math_impl.cpp", "src/text.cppm", "src/main.cpp"):
        with open(os.path.join(here, rel)) as f:
            files[rel] = f.read()
    d = t.path("mods")
    for rel, text in files.items():
        t.write(os.path.join("mods", rel), text)
    e = {"BLIT_INIT": t.write("plain.lua", INIT)}
    out = t.once("workdir:%s;frame;command:Show the C++ module graph;settle;docdump:40" % d, d + "/src/main.cpp", size="1200x700", env=e)
    page = "\n".join(out)
    t.check("the modules", "2 modules." in page and "- partition :ops: [src/math-ops.cppm]" in page and "- implementation unit: [src/math_impl.cpp]" in page, True)
    t.check("their importers", "Imported by: [src/main.cpp:1]" in page, True)
    out = t.once("workdir:%s;frame;command:Go to the imported module;settle;frame;statusdump" % d, d + "/src/main.cpp", size="1200x700", env=e)
    t.check("the import at the cursor: text's interface", [l for l in out if "text.cppm" in l][:1] != [], True)
    # What was read is kept, a file written since read again.
    text = open(os.path.join(d, "src/text.cppm")).read()
    moved = "lua:blit.fs.write('%s/src/new_text.cppm', blit.fs.read('%s/src/text.cppm')) blit.fs.write('%s/src/text.cppm', '// it moved to another file\\n')" % (d, d, d)
    out = t.once("workdir:%s;frame;command:Go to the imported module;settle;open:%s/src/main.cpp;%s;command:Go to the imported module;settle;frame;statusdump" % (d, d, moved), d + "/src/main.cpp", size="1200x700", env=e)
    t.check("declared in another file since: that one", [l for l in out if "new_text.cppm" in l][:1] != [], True)
    os.remove(os.path.join(d, "src/new_text.cppm"))
    t.write("mods/src/text.cppm", text)
    out = t.once("workdir:%s;frame;statusdump" % d, d + "/src/math.cppm", size="1200x700", env=e)
    t.check("a .cppm is C++", [l for l in out if "C++" in l][:1] != [], True)


PGO_MAIN = r"""#include <cstdio>
#include <cstdlib>
// A branchy workload: what the profile tells the compiler about is which way each branch goes.
static unsigned step(unsigned x, int i) {
    if (x % 7 == 0) return x * 3 + 1;
    if (i % 1000 == 999) return x ^ 0x5bd1e995u;
    return x / 2 + i;
}
int main(int argc, char** argv) {
    const int n = argc > 1 ? std::atoi(argv[1]) : 1000000;
    unsigned x = 1;
    for (int i = 0; i < n; ++i) x = step(x, i);
    std::printf("%u\n", x);
}
"""


def test_profile_guided_optimization(t):
    # "Build with profile-guided optimization (PGO, BOLT)": the run
    # configuration's program, made by a CMake build, built as it is,
    # instrumented, trained on its arguments, built with the profile, each
    # timed; the page compares them. With real CMake and the compiler the
    # build has (GCC here; clang's .profraw path is the other branch).
    cc = cxx(t)
    t.tool("cmake")
    t.tool("perl")
    # (Its folder's name has a space: the compiler is given its profiles' as one word.)
    t.write("p g/CMakeLists.txt", "cmake_minimum_required(VERSION 3.16)\nproject(pg CXX)\nadd_executable(app main.cpp)\n")
    t.write("p g/main.cpp", PGO_MAIN)
    P = t.path("p g")
    subprocess.run(["cmake", "-S", P, "-B", P + "/build", "-DCMAKE_CXX_COMPILER=" + cc], check=True, stdout=subprocess.DEVNULL)
    t.write("p g/.blit/run.json", '{ "configurations": [ { "name": "app", "program": "build/app", "args": "3000000" } ] }\n')
    got = run(t, P, "command:Build with profile-guided optimization (PGO, BOLT);buildwait;settle;docdump:30", n=30)
    t.check("the page", "# Profile-guided optimization: app" in got, True)
    t.check("the baseline and the PGO build, timed", "| Release (the baseline) |" in got and "| With the profile (PGO) |" in got, True)
    t.check("the profile was used", any(f.endswith((".gcda", ".profraw")) for _, _, files in os.walk(t.path("p g/build-pgo/prof")) for f in files), True)

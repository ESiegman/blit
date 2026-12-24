"""What a C++ compiler lays out (src/app/appcxxlayout.cpp): a coroutine's
frame, a class's virtual tables and what exceptions add to each function,
asked for from a source, from a header and by their keys, each row gone to in
the source; a file that does not compile, a compiler and an objdump that are
not there. The compilers are stand-ins that give what real ones made of
tests/cxxlayout/sample.cpp (make.sh there), a GCC for RISC-V and a clang for
AArch64; the machine's own compilers are asked for the frame of a coroutine
whose program says its size as it runs. How an object is read is
tests/cxxlayout_test.cpp's.
"""

import json
import os
import re
import shutil
import subprocess

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.restore = false\n"
FRAMES = "command:Show the coroutine's frame;cxxdump"
TABLES = "command:Show the class's virtual tables;cxxdump"
EXCEPTIONS = "command:Show what exceptions add to each function;cxxdump"

# A compiler: the object it makes is one of tests/cxxlayout's, by what it is given.
COMPILER = r"""#!/bin/sh
echo "$@" >>"%(log)s"
out= from= last=
for a; do
    [ "$last" = -o ] && out=$a
    last=$a
done
case " $* " in *" -E "*) exit 0 ;; esac
if [ "$last" = - ]; then
    cat >"$out.in"
    if grep -q "struct blit_probe_ : ui::Circle " "$out.in"; then cp "%(from)s-tables.o" "$out"; exit; fi
    if grep -q blit_probe_ "$out.in"; then echo "<stdin>:2: error: no such class" >&2; exit 1; fi
    cp "%(from)s.o" "$out"
    exit
fi
if grep -q "not C++" "$last"; then echo "$last:1:1: error: 'not' does not name a type" >&2; exit 1; fi
cp "%(from)s.o" "$out"
"""


def project(t, kind, compiler, objdump):
    """A folder with the sample and the stand-ins for its compiler and that one's objdump."""
    data = os.path.join(t.here, "cxxlayout")
    p = t.path("p")
    os.makedirs(p, exist_ok=True)
    for f in ("sample.cpp", "sample.hpp"):
        shutil.copy(os.path.join(data, f), p)
    t.write("p/broken.cpp", "not C++\n")
    t.write("p/plain.txt", "words\n")
    t.write("bin/" + compiler, COMPILER % {"log": t.path("asked"), "from": os.path.join(data, kind)}, mode=0o755)
    t.write("bin/" + objdump, '#!/bin/sh\ncat "%s.list"\n' % os.path.join(data, kind), mode=0o755)
    units(t, "p", [t.path("bin", compiler), "-O2", "-std=c++20"], ["sample.cpp", "broken.cpp"])
    return p


def ask(b, script):
    """What a script printed, without the messages blit showed by the way."""
    return [l for l in b(script) if not l.startswith("blit: ")] or [""]


def row(n):
    """The keys to a table's row from its first (n: from 0)."""
    return "tablewait;frame;" + "key:j;" * n + "key:Return;settle;"


def place(b, script):
    said = b.one(script + "statusdump").split(" | ")
    return said[0].split()[-1], re.match(r"Ln \d+, Col \d+", said[1]).group(0)


def units(t, folder, words, files):
    d = t.path(folder)
    t.write(folder + "/compile_commands.json", json.dumps([{"directory": d, "file": os.path.join(d, f), "arguments": words + ["-c", f, "-o", f + ".o"]} for f in files]))


def cells(lines, first):
    """The row whose first cells are these."""
    return next((l.split("\t") for l in lines if l.startswith(first + "\t")), None)


def test_a_file(t):
    t.init(INIT)
    p = project(t, "gcc-riscv", "riscv64-linux-gnu-g++", "riscv64-linux-gnu-objdump")
    b = t.blit(p + "/sample.cpp", size="1500x900", cwd=p)
    try:
        b("workdir:" + p + ";vim:14G")
        got = ask(b, FRAMES)
        t.check("the coroutine the cursor is in", got[0], "Frame: net::Server::serve(Wait const&, int)")
        t.check("its size, as it was made", " a frame of 152 bytes" in got[1], True)
        t.check("what it keeps", cells(got, "24\t8\tawaiter") is None and [l.split("\t")[3] for l in got if "\tvariable\t" in l], ["buffer", "asked", "i", "got"])
        t.check("in a table of its own", b.one("tablewait;frame;tabledump").split(" | ")[0].startswith("Frame: net::Server::serve(Wait const&, int) "), True)
        n = next(i for i, l in enumerate(got[3:]) if "\tbuffer\t" in l)
        t.check("Enter goes to a row's line", place(b, row(n)), ("sample.cpp", "Ln 9, Col 1"))

        got = ask(b, "vim:1G;" + FRAMES)
        t.check("no coroutine at the cursor: all of the file's", [got[0]] + [l.split("\t")[:2] for l in got[3:] if l], ["Coroutine frames: sample.cpp", ["net::Server::serve(Wait const&, int)", "152"], ["once(int)", "56"]])
        got = ask(b, row(1) + "cxxdump")
        t.check("Enter on one shows it", got[0], "Frame: once(int)")

        got = ask(b, "open:%s/sample.cpp;vim:32G;" % p + EXCEPTIONS)
        t.check("what exceptions add, the most first", [l.split("\t")[0] for l in got[3:6]], ["caught(int)", "net::Server::serve(Wait const&, int), its body", "once(int), its body"])
        t.check("to a function, and why", cells(got, "locked(int)")[-2:], ["destroys Lock on the way", "sample.cpp:38"])
        n = next(i for i, l in enumerate(got[3:]) if l.startswith("locked(int)\t"))
        t.check("Enter goes to it", place(b, row(n)), ("sample.cpp", "Ln 38, Col 1"))

        got = ask(b, "vim:32G;" + TABLES)
        t.check("a class nothing makes a table of its own: every one in the file", got[0], "Virtual tables: sample.cpp")

        # From a header: compiled through the source that includes it.
        got = ask(b, "open:%s/sample.hpp;vim:65G;" % p + TABLES)
        t.check("the class the cursor is in", got[:2], ["Virtual tables: ui::Circle", "ui::Circle: 2 virtual tables, 104 bytes, 9 slots, 8 its own. An object has 2 pointers to them in its 40 bytes"])
        t.check("what fills a slot", cells(got, "40"), ["40", "3", "ui::Shape::name() const", "inherited", "ui::Shape", "", "52"])
        with open(t.path("asked"), encoding="utf-8") as f:
            t.check("with the source's own options", "-O2 -std=c++20" in f.read().splitlines()[-1], True)
        t.check("Enter goes to the function", place(b, row(5)), ("sample.hpp", "Ln 52, Col 1"))

        t.check("a file that does not compile", ask(b, "open:%s/broken.cpp;" % p + FRAMES)[-1], "broken.cpp does not compile: 'not' does not name a type")
        t.check("a file of another kind", "This is of a C++ file" in b.one("open:%s/plain.txt;command:Show the coroutine's frame;frame;toastdump" % p), True)
    finally:
        b.close()


def test_keys(t):
    t.init(INIT + "blit.opt.editor.modal = true\n")
    p = project(t, "clang-aarch64", "clang++", "llvm-objdump")
    b = t.blit(p + "/sample.cpp", size="1200x800", cwd=p)
    try:
        b("workdir:" + p + ";vim:28G")
        t.check("\\Cyc", ask(b, "text:\\;text:C;text:y;text:c;cxxdump")[:2], ["Frame: once(int)", "once(int): a frame of 48 bytes, 1 variable, 7 bytes of padding"])
        t.check("\\Cye", ask(b, "open:%s/sample.cpp;text:\\;text:C;text:y;text:e;cxxdump" % p)[0], "Exceptions: sample.cpp")
        t.check("\\Cyv", ask(b, "open:%s/sample.hpp;vim:65G;text:\\;text:C;text:y;text:v;cxxdump" % p)[0], "Virtual tables: ui::Circle")
    finally:
        b.close()


def test_another_machine(t):
    t.init(INIT)
    p = project(t, "clang-aarch64", "clang++", "llvm-objdump")
    b = t.blit("ssh://box%s/sample.cpp" % p, size="1200x800", env={"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("home")})
    try:
        got = ask(b, "remotewait;frame;workdir:ssh://box%s;vim:28G;" % p + FRAMES)
        t.check("its compiler's, its file's lines", got[0] == "Frame: once(int)" and cells(got, "24\t8\tvariable\tkept\tdouble"), ["24", "8", "variable", "kept", "double", "used on line 29, after the co_await on line 28", "26"])
    finally:
        b.close()


def test_what_is_not_there(t):
    t.init(INIT)
    p = project(t, "clang-aarch64", "clang++", "llvm-objdump")
    for name in ("llvm-objdump", "objdump"):  # (none reads this object's code)
        t.write("bin/" + name, "#!/bin/sh\nexit 1\n", mode=0o755)
    t.env["PATH"] = t.path("bin") + os.pathsep + t.env["PATH"]
    b = t.blit(p + "/sample.cpp", size="1200x800", cwd=p)
    try:
        got = ask(b, "workdir:" + p + ";vim:28G;" + FRAMES)
        t.check("no objdump: a frame all the same", got[0] == "Frame: once(int)" and len(got) > 8, True)
        got = ask(b, "open:%s/sample.cpp;" % p + EXCEPTIONS)
        t.check("no objdump: the tables, and what is not known said", got[0] == "Exceptions: sample.cpp" and got[1].endswith("The code is not told apart: no objdump read the object"), True)
        units(t, "p", [t.path("bin", "gone++"), "-O2"], ["sample.cpp"])
        t.check("no compiler", ask(b, "open:%s/sample.cpp;" % p + FRAMES)[-1].split("/")[-1], "gone++ is not installed on " + t.machine)
    finally:
        b.close()


# A coroutine whose memory its promise asks for by hand, so that its size is said as it runs.
RUNS = """#include <coroutine>
#include <cstdio>
#include <cstdlib>
struct Job {
    struct promise_type {
        int turn = 0;
        Job get_return_object() { return {std::coroutine_handle<promise_type>::from_promise(*this)}; }
        std::suspend_always initial_suspend() noexcept { return {}; }
        std::suspend_always final_suspend() noexcept { return {}; }
        void return_void() {}
        void unhandled_exception() { std::abort(); }
        static void* operator new(std::size_t n) { std::printf("%zu\\n", n); return std::malloc(n); }
        static void operator delete(void* p) { std::free(p); }
    };
    std::coroutine_handle<promise_type> h;
};
struct Tick {
    long until;
    bool await_ready() { return false; }
    void await_suspend(std::coroutine_handle<>) {}
    long await_resume() { return until; }
};
__attribute__((noinline)) Job work(const int& first, double scale, char tag) {
    long sum[5] = {first};
    for (int i = 0; i < 5; ++i) {
        const long got = co_await Tick{i * 3L};
        sum[i] += got + tag;
    }
    std::printf("%ld %f\\n", sum[1], scale);
}
int main() {
    const int one = 1;
    Job j = work(one, 2.5, 'x');
    j.h.destroy();
}
"""


def test_real_compilers(t):
    found = {}
    for name in ("g++-16", "g++", "clang++"):
        if shutil.which(name):
            found.setdefault(os.path.realpath(shutil.which(name)), shutil.which(name))
    if not found:
        t.skip("no C++ compiler")
    t.init(INIT)
    for n, compiler in enumerate(found.values()):
        for level in ("-O0", "-O2"):
            folder = "r%d%s" % (n, level)
            t.write(folder + "/run.cpp", RUNS)
            d = t.path(folder)
            units(t, folder, [compiler, "-std=c++20", level], ["run.cpp"])
            made = subprocess.run([compiler, "-std=c++20", level, "run.cpp", "-o", "run"], cwd=d, env=t.env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            if made.returncode:
                continue  # (one with no coroutines in its library)
            said = subprocess.run([d + "/run"], env=t.env, stdout=subprocess.PIPE, text=True).stdout.split()
            what = os.path.basename(compiler) + " " + level
            b = t.blit(d + "/run.cpp", size="1200x800", cwd=d)
            try:
                got = ask(b, "workdir:%s;vim:26G;" % d + FRAMES)
                size = re.search(r" a frame of (\d+) bytes", got[1])
                t.check(what + ": the size the program asked for", [size and size.group(1)], said or ["(it asked for none)"])
                t.check(what + ": sum is kept", [l for l in got if "\tsum\t" in l and "after the co_await on" in l] != [], True)
            finally:
                b.close()

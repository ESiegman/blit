"""What blit finds in a GPU kernel's code (src/editor/gpuflow.hpp,
src/app/appkernelcheck.cpp): the barriers some threads never reach, the lines
that need too many registers and where threads part, after the source's lines,
in the ISA tab and as problems; for HIP and for CUDA, a file and a program.

The compilers are stand-ins (tests/gpu/fake-kernelcheck.py) that print what
the real ones did for tests/gpu/flow/checks.hip, whose own marks
("// finds: deadlock") say what is to be found. blit_gpuflow_test checks the
finding itself.
"""

import os
import re
import shutil
import sys

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
SHELL = ("sh", "mktemp", "rm", "cat", "head", "tail", "grep", "od", "awk", "tr", "sed", "sort", "cut", "env", "dirname", "uname", "ls", "mkdir", "strings")
CHECK = "command:Check the file's GPU kernels (divergence, barriers, spills)"
FOUND = ";isadump;settle;frame;"


def tools(t, *names):
    """A PATH of the shell's programs and these stand-ins alone."""
    folder = t.path("bin")
    shutil.rmtree(folder, ignore_errors=True)
    os.makedirs(folder)
    for n in SHELL:
        if shutil.which(n):
            os.symlink(shutil.which(n), os.path.join(folder, n))
    os.symlink(sys.executable, os.path.join(folder, "python3"))
    for n in names:
        os.symlink(os.path.join(t.here, "gpu", "fake-kernelcheck.py"), os.path.join(folder, n))
    t.env["PATH"] = folder
    for v in ("CUDA_HOME", "CUDA_PATH", "ROCM_PATH", "HIP_PATH"):
        t.env[v] = ""
    t.env["BLIT_ROCM_OPT"] = t.path("no-opt")  # (nor the machine's own ROCm, in /opt/rocm)
    t.init(INIT)


def kernels(t, name="checks.hip"):
    folder = os.path.join(t.here, "gpu", "flow")
    shutil.copy(os.path.join(folder, "threads.hpp"), t.path("threads.hpp"))
    shutil.copy(os.path.join(folder, "checks.hip"), t.path(name))
    return t.path(name)


def marked(path, what):
    """The lines a mark ("// finds: deadlock") is on."""
    with open(path) as f:
        return [n for n, l in enumerate(f, 1) if l.rstrip().endswith("// finds: " + what)]


def once(t, script):
    return t.once("workdir:%s;%s" % (t.dir, script))


def problems(lines, path):
    """Each problem's place and code, "13: barrier"."""
    out = []
    for l in lines:
        for one in l.split(" | "):
            m = re.match(r"[EW] (.*):(\d+) \[(\w+)\]", one)
            if m and m.group(1) == path:
                out.append((int(m.group(2)), m.group(3)))
    return out


def planted(t, path, spills, before=""):
    """The file checked: its planted deadlocks and spills are found at their lines, and no other."""
    got = once(t, "open:%s;%s%s%sbuildproblemsdump;kernelsfound" % (path, before, CHECK, FOUND))
    marks = dict(l.split(": ", 1) for l in got if l.split(": ")[0].isdigit())
    t.check("the deadlocks marked after their lines", [int(n) for n, l in marks.items() if "can deadlock" in l], marked(path, "deadlock"))
    t.check("a barrier threads can end before", [int(n) for n, l in marks.items() if "can end before" in l], marked(path, "ended"))
    t.check("barriers that are not every thread's", [int(n) for n, l in marks.items() if "not every thread's barrier" in l], marked(path, "another"))
    t.check("the spills after the lines that need too many registers", [int(n) for n, l in marks.items() if l.startswith("spills ")], spills)
    found = problems(got, path)
    t.check("the same as problems: the barriers", sorted(n for n, c in found if c == "barrier"), sorted(marked(path, "deadlock") + marked(path, "ended") + marked(path, "another")))
    t.check("and the spills", sorted(n for n, c in found if c == "spill"), spills)
    t.check("and where threads part", len([n for n, c in found if c == "divergent"]) > 5, True)
    return got, marks


def test_hip(t):
    tools(t, "hipcc")
    got, marks = planted(t, kernels(t), [153])
    t.check("a deadlock in words", marks["13"], "can deadlock: not every thread gets here")
    t.check("a spill in words", marks["153"], "spills 16 values: 43 VGPRs wanted, 31 there")
    t.check("where lanes only part, no warning", marks["137"], "(lanes part by memory threadIdx indexes)")
    t.check("in the ISA tab, on the instruction", [l for l in got if l.startswith("    s_barrier")][0], "    s_barrier  ; can deadlock: not every thread gets here")


def test_cuda(t):
    tools(t, "nvcc", "nvdisasm")
    path = kernels(t, "checks.cu")
    got, marks = planted(t, path, [150, 153])
    t.check("a warp that parts from the others", marks["75"], "can deadlock: not every warp gets here")
    t.check("where the values that are spilled are made", marks["149"], "14 values spilled, for line 150 \u00b7 1 value spilled, for line 153")
    # PTX has registers without end: no spills there.
    got = once(t, "open:%s;command:Show the assembly beside the file;isadump;command:Show another form of the GPU code;isadump;kernelsfound" % path)
    marks = [l for l in got if l.split(": ")[0].isdigit()]
    t.check("the same deadlocks in its PTX", [int(l.split(":")[0]) for l in marks if "can deadlock" in l], marked(path, "deadlock"))
    t.check("and no spill", [l for l in marks if "spill" in l], [])


def test_the_tabs_keys(t):
    tools(t, "hipcc")
    path = kernels(t)
    got = once(t, "open:%s;command:Show the assembly beside the file;isadump;key:cmd+alt+Right;vim:gg;key:];key:w;isacursor;key:];key:w;isacursor;key:[;key:w;isacursor;key:shift+K" % path)
    lines = [l for l in got if l.startswith("    s_") and "; " in l][-3:]
    t.check("]w the next thing found, [w the one before", [l.split("; ", 1)[1] for l in lines],
            ["lanes part by threadIdx", "can deadlock: not every thread gets here", "lanes part by threadIdx"])
    t.check("K: the whole of it", got[-1].startswith("blit: A wave's lanes part here: the condition depends on threadIdx."), True)


def test_put_right(t):
    tools(t, "hipcc")
    path = kernels(t)
    got = once(t, "open:%s;%s%svim:ggO// put right<Esc>;save%sbuildproblemsdump;kernelsfound" % (path, CHECK, FOUND, FOUND))
    t.check("put right and saved, nothing is left of it", got[-2:], ["none", "none"])


def test_nothing_found(t):
    tools(t, "hipcc")
    path = t.write("fine.hip", "// put right\n")
    got = once(t, "open:%s;%s%sbuildproblemsdump" % (path, CHECK, FOUND))
    t.check("nothing found, said", [l for l in got if "Nothing found" in l],
            ["blit: Nothing found in the kernels of fine.hip: no thread parts from the others, no barrier can be missed, no register is kept in memory"])
    t.check("and no problems", got[-1], "none")


def test_unoptimized(t):
    tools(t, "hipcc")
    path = t.write("slow.hip", "// unoptimized\n")
    got = once(t, "open:%s;%s%sbuildproblemsdump" % (path, CHECK, FOUND))
    t.check("a kernel that cannot be followed is said to be", [l for l in got if "not checked" in l],
            ["blit: 1 kernel was not checked: compiled without optimization, all variables are in memory, where they are not followed. Compile with -O1 or more."])


def test_a_program(t):
    tools(t, "llvm-objdump", "llvm-readelf", "llvm-symbolizer")
    path = kernels(t)
    with open(t.path("app.co"), "wb") as f:
        f.write(b"\x7fELF" + b"\0" * 14 + b"\xe0" + b"\0" * 45)
    got = once(t, "isaprogram:%s;isadump;%s%sbuildproblemsdump;open:%s;kernelsfound" % (t.path("app.co"), CHECK, FOUND, path))
    t.check("the problems of a program's kernels, in their source", [p for p in problems(got, path) if p[1] != "divergent"], [(13, "barrier"), (99, "barrier"), (153, "spill")])
    t.check("and after its lines", [l for l in got if l.startswith(("13: ", "99: ", "153: "))],
            ["13: can deadlock: not every thread gets here", "99: can deadlock: not every thread gets here", "153: spills 16 values: 43 VGPRs wanted, 31 there"])


def test_what_cannot_be_checked(t):
    tools(t)
    path = kernels(t)
    got = once(t, "open:%s;%s%s" % (path, CHECK, FOUND))
    t.check("a missing compiler is named", [l for l in got if "hipcc" in l and "installed" in l][:1] != [], True)
    t.check("and that nothing was checked", [l for l in got if "not checked" in l], ["blit: The GPU kernels were not checked: their code could not be made (its tab says why)"])
    tools(t, "xcrun")
    shutil.copy(os.path.join(t.here, "gpu", "code", "blur.metal"), t.path("blur.metal"))
    got = once(t, "open:%s;%s%s" % (t.path("blur.metal"), CHECK, FOUND))
    t.check("code that is not the GPU's own", [l for l in got if "Kernels are checked" in l],
            ["blit: AIR is not code of the GPU itself, so its registers and branches are not known. Kernels are checked in the code of: AMD, NVIDIA"])

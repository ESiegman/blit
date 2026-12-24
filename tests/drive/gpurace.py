"""Races between the CPU and the GPU (src/app/appgpurace.cpp,
src/editor/gpurace.hpp): a program with four waits missing built again with
blit's recorder and run, each race found with both its places and the wait it
lacks, and one with every wait in its place found clean; in HIP, built by
CMake, and in CUDA, built by a Makefile. No GPU is needed: hipcc, nvcc and the
runtimes are stand-ins (tests/gpurace/standin.py, gpu.cpp), over the machine's
own compiler and ThreadSanitizer. Then Scabbard's report, and what is said
where something is not there.
"""

import os
import re
import shutil
import subprocess
import sys

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n"
FIND = "Find races between the CPU and the GPU"

CMAKELISTS = """cmake_minimum_required(VERSION 3.16)
project(p CXX)
add_executable(app %s.cpp)
"""
MAKEFILE = """app: app.o
\tnvcc app.o -o app
app.o: src/%s.cu
\tnvcc -O1 -gencode arch=compute_75,code=sm_75 -c src/%s.cu -o app.o
"""


def tools(t):
    """The stand-ins, made once; why there can be none."""
    if sys.platform == "darwin":
        return "the checker runs on Linux"
    for tool in ("cmake", "make", "c++", "nm"):
        if not shutil.which(tool):
            return "no " + tool
    probe = t.write("probe/a.cpp", "int main() { return 0; }\n")
    if subprocess.call(["c++", "-fsanitize=thread", probe, "-o", t.path("probe/a")], stderr=subprocess.DEVNULL):
        return "the C++ compiler has no ThreadSanitizer"
    d, src = t.path("gpu"), os.path.join(t.here, "gpurace")
    os.makedirs(d, exist_ok=True)
    made = [subprocess.Popen(["c++", "-std=c++17", "-shared", "-fPIC", "-DGPU=" + api, "-DHIDDEN=__" + api, os.path.join(src, "gpu.cpp"), "-o", os.path.join(d, lib)])
            for api, lib in (("hip", "libamdhip64.so"), ("cuda", "libcudart.so"))]
    t.check("the stand-in runtimes", [p.wait() for p in made], [0, 0])
    for name in ("hipcc", "nvcc"):
        t.write("bin/" + name, '#!/bin/sh\nexec "%s" "%s" %s "$@"\n' % (sys.executable, os.path.join(src, "standin.py"), name), 0o755)
    return ""


def drive(t, project, init="", **env):  # (env: None takes one away)
    path = t.write("gpurace.lua", INIT + init)
    return t.blit(cwd=project, size="1500x900", env=dict({"BLIT_INIT": path, "STANDIN_GPU": t.path("gpu"), "STANDIN_CXX": "c++", "PATH": t.path("bin") + os.pathsep + os.environ["PATH"]}, **env))


def hip_project(t, name, program):
    """A CMake project whose compiler is hipcc, configured as a user has it."""
    p, src = t.path(name), os.path.join(t.here, "gpurace")
    os.makedirs(p)
    with open(os.path.join(src, program + ".hip"), encoding="utf-8") as f:
        t.write(name + "/" + program + ".cpp", f.read())
    shutil.copy(os.path.join(src, "check.h"), p)
    t.write(name + "/CMakeLists.txt", CMAKELISTS % program)
    env = dict(os.environ, STANDIN_GPU=t.path("gpu"), PATH=t.path("bin") + os.pathsep + os.environ["PATH"])
    r = subprocess.run(["cmake", "-S", p, "-B", p + "/build", "-DCMAKE_CXX_COMPILER=" + t.path("bin/hipcc")], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    t.check("configured", r.returncode, 0)
    return p, p + "/build/app"


def cuda_project(t, name, program):
    p, src = t.path(name), os.path.join(t.here, "gpurace")
    os.makedirs(p + "/src")
    for f in (program + ".cu", "check.h"):
        shutil.copy(os.path.join(src, f), p + "/src")
    t.write(name + "/Makefile", MAKEFILE % (program, program))
    return p, p + "/app"


def looked(t, project, app, find=FIND, before="", script=";buildwait:300000;messagewait:between the CPU and the GPU in app;mdwait;docdump:70;buildproblemsdump", **kw):
    """The program checked: what blit said at the end, what it printed, and the problems, a line for each and for each of its notes."""
    out = drive(t, project, **kw)("workdir:%s;panel;frame;debug:program=%s;%scommand:%s%s" % (project, app, before, find, script))
    said = [l[6:] for l in out if l.startswith("blit: ") and re.search(r"race.* the CPU and the GPU in app|Not checked", l)]
    return said[-1] if said else "", out, out[-1].replace(project + "/", "").replace(" | ", "\n").replace(" < ", "\n  ").split("\n")


def planted(t, project, app, file, api, **kw):
    """The four waits missing in tests/gpurace/race.hip, each named at its place."""
    said, out, found = looked(t, project, app, **kw)
    t.check("said", said, "4 races between the CPU and the GPU in app")
    at, base, col = re.escape(file) + ":", os.path.basename(file), r"(:\d+)? "
    pinned = "cudaHostAlloc" if api == "cuda" else "hipHostMalloc"

    def made(line, call, byte="0"):
        return "  %s%d%sthe memory is made here \\(4,096 bytes from %s, met at byte %s\\)" % (at, line, col, call, byte)
    want = [
        "E %s40%s\\[cpu-gpu-race\\] The CPU reads memory that the kernel saxpy may still be writing: add %sStreamSynchronize\\(stream\\) before %s:49" % (at, col, api, re.escape(base)),
        "  %s48%sthe kernel saxpy is launched here, on stream" % (at, col),
        "  %s22%sthe kernel saxpy writes it here" % (at, col),
        "  %s49%sadd %sStreamSynchronize\\(stream\\) before this line" % (at, col, api),
        made(95, api + "MallocManaged"),
        "E %s64%s\\[cpu-gpu-race\\] The CPU reads memory that %sMemcpyAsync may still be writing: add %sEventSynchronize\\(event\\), .* or make the copy one that waits \\(%sMemcpy\\)" % (at, col, api, api, api),
        "  %s62%s%sMemcpyAsync writes it here" % (at, col, api),
        made(61, pinned, "4,092"),
        "E %s75%s\\[stream-race\\] The kernel twice on stream second writes memory that the kernel saxpy on stream first may still be reading: .*\\(%sEventRecord\\(event, first\\)\\) and add %sStreamWaitEvent\\(second, event, 0\\) before this line" % (at, col, api, api),
        "  %s74%sthe kernel saxpy is launched here, on stream first" % (at, col),
        "  %s22%sthe kernel saxpy reads it here" % (at, col),
        "  %s27%sthe kernel twice writes it here" % (at, col),
        made(94, api + "MallocManaged"),
        "E %s87%s\\[cpu-gpu-race\\] The CPU writes memory that the kernel total may still be reading: add %sDeviceSynchronize\\(\\) before this line" % (at, col, api),
        "  %s86%sthe kernel total is launched here, on the default stream" % (at, col),
        "  %s32%sthe kernel total reads it here" % (at, col),
        made(83, api + "MallocManaged"),
    ]
    t.check("the problems", [f for f, w in zip(found + [""] * len(want), want) if not re.fullmatch(w, f)], [])
    t.check("how many", len(found), len(want))
    page = [l.strip() for l in out]
    t.check("the page", [any(w in l for l in page) for w in ("4 launches and 1 copy or fill on 4 streams", "The missing wait:", "The memory: 4,096 bytes from %sMallocManaged" % api)], [True] * 3)


def clean(t, project, app, **kw):
    said, _, found = looked(t, project, app, **kw)
    t.check("a correct program", said, "No races between the CPU and the GPU in app")
    t.check("no problems", found, ["none"])


def typed(command):
    """The build's command asked for and given."""
    return ";settle;frame;key:ctrl+U;text:%s;key:Return" % command


def test_hip_by_cmake(t):
    """hipcc as a CMake project's compiler: built again beside its own build, which stays as it is."""
    why = tools(t)
    if why:
        t.skip(why)
    p, app = hip_project(t, "my hip", "race")
    planted(t, p, app, "race.cpp", "hip")
    t.check("the project's own build is as it was", os.path.exists(app), False)
    p, app = hip_project(t, "right", "correct")
    clean(t, p, app)


def test_cuda_by_make(t):
    """nvcc from a Makefile: the command asked for, run in a copy of the folder."""
    why = tools(t)
    if why:
        t.skip(why)
    p, app = cuda_project(t, "cu", "race")
    ask = typed("make -B")
    planted(t, p, app, "src/race.cu", "cuda", script=ask + ";buildwait:300000;messagewait:between the CPU and the GPU in app;mdwait;docdump:70;buildproblemsdump")
    t.check("nothing built in the folder itself", sorted(os.listdir(p)), ["Makefile", "src"])
    p, app = cuda_project(t, "right", "correct")
    clean(t, p, app, script=ask + ";buildwait:300000;messagewait:between the CPU and the GPU in app;mdwait;docdump:70;buildproblemsdump")


def test_between_threads(t):
    """The CPU's threads that were not told, or did not wait for each other; memory from new."""
    why = tools(t)
    if why:
        t.skip(why)
    src = os.path.join(t.here, "gpurace")
    for api, compiler, ext in (("hip", "hipcc", ".hip"), ("cuda", "nvcc", ".cu")):
        p = t.path(api)
        os.makedirs(p)
        for f in ("threads" + ext, "check.h"):
            shutil.copy(os.path.join(src, f), p)
        said, _, found = looked(t, p, p + "/app", script=typed("%s threads%s -o app" % (compiler, ext)) + ";buildwait:300000;messagewait:between the CPU and the GPU in app;mdwait;buildproblemsdump")
        t.check(api + ": said", said, "3 races between the CPU and the GPU in app")
        races = [re.sub(r"thread \d+", "thread N", re.sub(r"^(E \S+?:\d+)\S*", r"\1", l)) for l in found if l.startswith("E ")]
        f = "E threads" + ext
        t.check(api + ": the races", [r[:len(w)] == w for r, w in zip(races + [""] * 3, (
            f + ":40 [cpu-gpu-race] The CPU's thread N reads memory that the kernel saxpy may still be writing: another thread waits for stream, but nothing makes this one wait for that thread",
            f + ":70 [cpu-gpu-race] The kernel total reads memory that the CPU's thread N may still be writing: make the kernel total's launch wait for the CPU's thread N: join that thread",
            f + ":81 [cpu-gpu-race] The CPU writes memory that the kernel total may still be reading: add %sDeviceSynchronize() before this line" % api))], [True] * 3)
        t.check(api + ": memory from new", any("(4,096 bytes from the heap, met at byte 28)" in l for l in found), True)


def test_what_is_missing(t):
    """A build that never gives the compiler its turn, one that fails, and no Scabbard: each said."""
    why = tools(t)
    if why:
        t.skip(why)
    p, app = cuda_project(t, "cu", "race")
    end = ";buildwait:300000;messagewait:Not checked;settle"
    t.write("cu/app", "#!/bin/sh\n", 0o755)
    said, _, _ = looked(t, p, app, script=typed("true") + end)
    t.check("nothing was built", said, "Not checked for races: app was built without the checker: its build calls the compiler by a full path, or found the program built already (make -B builds it from the start)")
    said, _, _ = looked(t, p, app, script=typed("false") + end)
    t.check("the build failed", said, "Not checked for races: the program could not be built for the checker: the messages are above")
    said, _, _ = looked(t, p, app, find=FIND + " with\u2026", script=";key:Down;key:Return" + typed("make -B") + end, SCABBARD_PATH=None, ROCM_PATH=t.path("none"))
    t.check("no Scabbard", said.startswith("Not checked for races: Scabbard (github.com/LLNL/Scabbard) was not found: name its folder"), True)


def test_scabbard(t):
    """Scabbard's pass in the build, and the report its code writes as the program ends, read into the same list."""
    why = tools(t)
    if why:
        t.skip(why)
    t.write("scabbard/libinstr.so", "")
    p, app = hip_project(t, "hip", "race")
    said, _, found = looked(t, p, app, find=FIND + " with\u2026", script=";key:Down;key:Return;buildwait:300000;messagewait:between the CPU and the GPU in app;mdwait;buildproblemsdump",
                            init='blit.opt.gpu.scabbard_path = "%s"\n' % t.path("scabbard"))
    t.check("said", said, "3 races between the CPU and the GPU in app")
    t.check("the problems", [re.sub(r":\d+ \[", " [", l) for l in found if not l.startswith(" ")], [
        "W /p/race.hip:64 [cpu-gpu-race] The CPU reads memory that the GPU may still be writing: add hipStreamSynchronize(stream), with the stream the kernel was given to, before this line",
        "E /p/race.hip:87 [cpu-gpu-race] The CPU writes memory that the kernel total may still be reading: add hipDeviceSynchronize() before this line",
        "E /p/race.hip:40 [cpu-gpu-race] The CPU reads memory that the kernel saxpy may still be writing: add hipStreamSynchronize(stream), with the stream the kernel saxpy was given to, before this line"])


def test_a_report_opened(t):
    """A report from another run, opened as a file; one that is none."""
    p = t.path("p")
    src = os.path.join(t.here, "gpurace")
    os.makedirs(p)
    with open(os.path.join(src, "recorded", "race.hip.jsonl"), encoding="utf-8") as f:
        t.write("p/there.jsonl", f.read().replace("/p/my src", p))
    shutil.copy(os.path.join(src, "race.hip"), p)
    t.write("p/other.txt", "hello\n")
    b = drive(t, p)
    pick = ";command:Open a report of races between the CPU and the GPU\u2026;key:ctrl+U;text:%s;key:Return;messagewait:%s;"
    out = b("workdir:%s;panel;frame" % p + pick % (p + "/other.txt", "it is not a report") + "settle")
    t.check("none", any("it is not a report of blit's recorder (races.jsonl) or of Scabbard" in l for l in out), True)
    out = b("frame" + pick % (p + "/there.jsonl", "4 races") + "mdwait;docdump:70;buildproblemsdump")
    t.check("read", out[-1].count("-race]"), 4)
    t.check("its page", any("Races between the CPU and the GPU" in l for l in out), True)
    out = b("command:Show the races between the CPU and the GPU;mdwait;docdump:4")
    t.check("shown again", any("Races between the CPU and the GPU" in l for l in out), True)

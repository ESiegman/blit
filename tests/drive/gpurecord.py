"""The GPU's Record kinds in the Profile tab: rocprofv3's trace and PC
samples, rocprof-compute's counters, offered for a program with HIP's code
in it and run on its machine (here, and "another machine" through
tests/fake-ssh.sh), what they make kept beside the project and read. The
tools are stand-ins (tests/gpu: what rocprofv3 1.4.1 and rocprof-compute
3.9.0 write, in their formats), so that no GPU is needed.
"""

import os
import re
import shutil
import time

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
GPU = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "gpu"))

# A HIP program as far as blit can tell (its file has the .hipFatBinSegment section's name in it), and its source.
AVAIL = "#!/bin/sh\necho 'PC sampling: method host_trap, unit time'\n"
SAXPY = '#!/bin/sh\n# .hipFatBinSegment: the GPU\'s code, as a HIP program has it\necho "saxpy ran $*"\n'
PLAIN = "#!/bin/sh\necho plain\n"
SAXPY_HIP = "__global__ void saxpy(float a, const float* x, float* y, int n) {\n    int i = blockIdx.x * blockDim.x + threadIdx.x;\n    if (i < n) y[i] = a * x[i] + y[i];\n}\n"


def setup(t, tools=("rocprofv3", "rocprof-compute"), init=INIT):
    """The stand-ins on the PATH (those named), the programs in here/ and
    there/ (the other machine's home)."""
    for tool in tools:
        t.write("bin/" + tool, '#!/bin/sh\nexec python3 %s/fake-%s.py "$@"\n' % (GPU, tool), 0o755)
    # (a GPU that can sample its PCs: blit asks rocprofv3-avail, and looks
    # in /opt/rocm/bin too, where a machine with ROCm has the real one,
    # which on a GPU without it, as an RX 7900's, says it cannot)
    t.write("bin/rocprofv3-avail", AVAIL, 0o755)
    for d in ("here", "there"):
        t.write(d + "/saxpy", SAXPY, 0o755)
        t.write(d + "/plain", PLAIN, 0o755)
        t.write(d + "/saxpy.hip", SAXPY_HIP)
    t.init(init)
    t.env.update({"PATH": t.path("bin") + ":/usr/bin:/bin", "GPU_FAKE_LOG": t.path("log"), "BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("there")})


def at(t, line):
    """A line with this test's folder as @, and the folder blit keeps the
    project's profiles in (src/core/fsio.cpp's project_state) as @KEPT."""
    return line.replace(t.state(t.dir, "profiles"), "@KEPT").replace(t.dir, "@")


def run(t, script, **kw):
    """profdump's lines (a failure as "failed: why"), and tabsdump's."""
    out = []
    for l in t.once(script, size="1600x900", **kw):
        l = re.sub(r"[0-9]{4}-[0-9][0-9]-[0-9][0-9]-[0-9]{6}", "DATE", at(t, l))
        l = re.sub(r"[0-9][0-9]:[0-9][0-9](:[0-9][0-9])?", "hh:mm", l)
        if l.startswith("failed: "):
            l = re.sub(r"; [0-9]+ profiles.*", "", l)
        if "profiles" in l or l.startswith(("failed: ", "profkind:", "untitled", "Compute:")):
            out.append(l)
    return " ;; ".join(out)


def log(t):
    """The tools' runs, a line each, and the log emptied."""
    p = t.path("log")
    if not os.path.exists(p):
        return ""
    with open(p) as f:
        text = f.read()
    os.remove(p)
    return " ;; ".join(re.sub(r"[0-9]{4}-[0-9][0-9]-[0-9][0-9]-[0-9]{6}", "DATE", at(t, l)) for l in text.splitlines())


def test_offered_for_gpu_programs(t):
    setup(t)
    nexts = ";profkind:next" * 7
    t.check("a program without the GPU's code: the four kinds, in turn", run(t, "profpanel;prof:program=%s/plain;profkind%s" % (t.path("here"), ";profkind:next" * 4)),
            "profkind: time ;; profkind: memory ;; profkind: waiting ;; profkind: allocations ;; profkind: time")
    t.check("with HIP's code in it: the GPU's three after the CPU's, and the GPU's trace first", run(t, "profpanel;prof:program=%s/saxpy;profkind%s" % (t.path("here"), nexts)),
            "profkind: gputrace ;; profkind: gpusamples ;; profkind: gpucounters ;; profkind: time ;; profkind: memory ;; profkind: waiting ;; profkind: allocations ;; profkind: gputrace")
    # A program that only names HIP's sections, as blit's own does (its
    # debugger's and ISA view's commands), is not a HIP program.
    t.write("here/names", "#!/bin/sh\n# grep -q -a hip_fatbin; llvm-objcopy --dump-section=.hip_fatbin; grep 'hipFatBinSegmen[t]'\necho names\n", 0o755)
    t.check("a program that names .hip_fatbin, without the GPU's code: the four", run(t, "profpanel;prof:program=%s/names;profkind;profkind:next" % t.path("here")),
            "profkind: time ;; profkind: memory")
    # A GPU that cannot sample its PCs (rocprofv3-avail lists none): its kind said so, and not taken.
    t.write("bin/rocprofv3-avail", "#!/bin/sh\necho 'PC sampling is not supported on this agent'\n", 0o755)
    t.check("a GPU with no PC sampling: its kind passed over", run(t, "profpanel;prof:program=%s/saxpy;profkind;profkind:next" % t.path("here")),
            "profkind: gputrace ;; profkind: gputrace")
    t.write("bin/rocprofv3-avail", AVAIL, 0o755)
    t.check("asked on the other machine, for a program there", run(t, "profpanel;prof:program=ssh://box%s/saxpy;profkind;profkind:next;profkind:next;profkind:next;profkind:next" % t.path("there")),
            "profkind: gputrace ;; profkind: gpusamples ;; profkind: gpucounters ;; profkind: time ;; profkind: memory")


def test_trace(t):
    setup(t)
    got = run(t, "profpanel;prof:program=%s/saxpy;prof:args=4;prof:kind=gputrace;profrecord;profwait;frame;profdump;tabsdump" % t.path("here"))
    t.check("a trace: rocprofv3's rocpd read as the GPU's time, its tab", got,
            "1 profiles; saxpy (gpu) by rocpd 3.0.4 · AMD Radeon RX 7900 XT (gfx1100), 2 thread, over 10%: Host to device saxpy; tab: zoom all ;; untitled | GPU time: saxpy hh:mm")
    t.check("rocprofv3 asked for each HIP call, dispatch, copy and marker, kept for the project (in blit's state folder, not in it)", log(t),
            "rocprofv3 --runtime-trace --kernel-trace --memory-copy-trace --marker-trace --output-format rocpd -d @KEPT/gpu -o saxpy-DATE -- @/here/saxpy 4")
    kept = sorted(os.listdir(t.state(t.dir, "profiles", "gpu")))
    t.check("its database kept", re.sub(r"[0-9]{4}-[0-9-]{5}-[0-9]{6}", "DATE", " ".join(kept)), "saxpy-DATE_results.db")


def test_a_recording_in_recent_runs(t):
    """Kept with its profile: found, opened and recorded again by a blit started later."""
    setup(t)
    here = t.path("here")
    at_ = "workdir:%s;frame;" % here
    show = at_ + "command:Show the recent runs;runswait;frame;"
    rows = lambda out: [l[6:].split(" | ") for l in out if l.startswith("runs: ")]
    t.once(at_ + "profpanel;prof:program=%s/saxpy;prof:args=4 'a b';prof:kind=gputrace;profrecord;profwait;frame;runsended" % here)
    asked = log(t)
    out = t.once(show + "runsdump;key:o;settle:10000;profwait;frame;profdump;tabsdump")
    row = rows(out)[0]
    t.check("listed", (len(row), re.match(r"profile saxpy, gputrace \d+ samples? in ", row[0]) is not None), (1, True))
    t.check("o: the profile, from the files kept with the run", any("saxpy (gpu) by rocpd" in l for l in out), True)
    out = t.once(show + "key:shift+R;settle;profwait;runsended;runsdump")
    t.check("recorded again, as it was", (len(rows(out)[0]), log(t)), (2, asked))
    # One that failed says why, in the list too. (A second later: what is recorded is named by the second.)
    time.sleep(1.1)
    t.write("bin/rocprofv3", "#!/bin/sh\necho 'no such counter' >&2\nexit 3\n", 0o755)
    out = t.once(show + "key:shift+R;settle;profwait;runsended;runsdump")
    t.check("one that failed", rows(out)[0][0].split(": ")[0], "profile saxpy, gputrace not recorded")


def test_trace_on_another_machine(t):
    setup(t)
    there = t.path("there")
    got = run(t, "profpanel;prof:program=ssh://box%s/saxpy;prof:kind=gputrace;profrecord;profwait;frame;profdump" % there)
    t.check("traced there, read there (blit's agent asks its database)", got,
            "1 profiles; saxpy (gpu) by rocpd 3.0.4 · AMD Radeon RX 7900 XT (gfx1100) on box, 2 thread, over 10%: Host to device saxpy; tab: zoom all")
    t.check("kept beside the program there (the project is here)", log(t),
            "rocprofv3 --runtime-trace --kernel-trace --memory-copy-trace --marker-trace --output-format rocpd -d @/there/.blit/profiles/gpu -o saxpy-DATE -- @/there/saxpy")


def test_pc_samples_on_another_machine(t):
    setup(t)
    there = t.path("there")
    script = "profpanel;prof:program=ssh://box%s/saxpy;prof:kind=gpusamples;profrecord;profwait;frame;open:ssh://box%s/saxpy.hip;remotewait;frame;frame;profdump" % (there, there)
    t.check("PC samples there: the lines' times in that machine's source", run(t, script).split(" ;; ")[-1].split("; ")[-1], "times on lines 1F 2L 3L")


def test_pc_samples(t):
    setup(t)
    here = t.path("here")
    script = "profpanel;prof:program=%s/saxpy;prof:kind=gpusamples;profrecord;profwait;frame;profdump;open:%s/saxpy.hip;frame;frame;profdump" % (here, here)
    t.check("PC samples: each in a kernel, at its source line; the lines' times in the source", run(t, script),
            "1 profiles; saxpy (gpusamples) by rocprofv3 · stochastic PC sampling, 1 thread, over 10%: __amd_rocclr_fillBufferUnAligned saxpy@saxpy.hip; tab: zoom all"
            " ;; 1 profiles; saxpy (gpusamples) by rocprofv3 · stochastic PC sampling, 1 thread, over 10%: __amd_rocclr_fillBufferUnAligned saxpy@saxpy.hip; times on lines 1F 2L 3L")
    t.check("sampled stochastically, the kernels traced with it", log(t),
            "rocprofv3 --kernel-trace --pc-sampling-beta-enabled --pc-sampling-method stochastic --pc-sampling-unit cycles --pc-sampling-interval 65536 --output-format csv -d @KEPT/gpu -o saxpy-DATE -- @/here/saxpy")
    kept = t.state(t.dir, "profiles", "gpu")
    csv = [f for f in os.listdir(kept) if f.endswith("_pc_sampling_stochastic.csv")]
    got = run(t, "profopen:%s;frame;profdump" % os.path.join(kept, csv[0])) if csv else "none kept"
    t.check("its samples kept, and opened again (Open a profile…), the kernels' names from beside them", got,
            "1 profiles; saxpy-DATE_pc_sampling_stochastic.csv (gpusamples) by rocprofv3 · stochastic PC sampling, 1 thread, over 10%: __amd_rocclr_fillBufferUnAligned saxpy@saxpy.hip; tab: zoom all")
    got = run(t, "profpanel;prof:program=%s/saxpy;prof:kind=gpusamples;profrecord;profwait;frame;profdump" % here, env={"GPU_FAKE_PCS": "host_trap"})
    t.check("a GPU that cannot sample stochastically (an MI200): by host traps", got,
            "1 profiles; saxpy (gpusamples) by rocprofv3 · host-trap PC sampling, 1 thread, over 10%: __amd_rocclr_fillBufferUnAligned saxpy@saxpy.hip; tab: zoom all")
    t.check("tried that way after the other", " ".join(re.findall(r"--pc-sampling-method ([a-z_]*)", log(t))), "stochastic host_trap")
    got = run(t, "profpanel;prof:program=%s/saxpy;prof:kind=gpusamples;profrecord;profwait;frame;profdump" % here, env={"GPU_FAKE_PCS": "none"})
    t.check("a GPU that cannot be sampled at all (an RX 7900): rocprofv3's words", got,
            "failed: rocprofv3 cannot sample the PCs of the GPU: Given PC sampling configuration is not supported on any of the agents.See supported configurations with 'rocprofv3-avail info --pc-sampling'")
    log(t)
    got = run(t, "profpanel;prof:program=%s/saxpy;prof:kind=gpusamples;profrecord;profwait;frame;profdump" % here, env={"GPU_FAKE_NO_BETA": "1"})
    t.check("a rocprofv3 without the beta switch: once more without it", re.sub(r";; .*", "", got).strip(),
            "1 profiles; saxpy (gpusamples) by rocprofv3 · stochastic PC sampling, 1 thread, over 10%: __amd_rocclr_fillBufferUnAligned saxpy@saxpy.hip; tab: zoom all")
    t.check("its runs: with the switch, then without", " | ".join("beta" if "beta" in l else "none" for l in log(t).split(" ;; ")), "beta | none")
    for name in ("brief", "idle"):
        shutil.copy(here + "/saxpy", here + "/" + name)  # (another name: a profile's is its program's and the second it began)
    # Kernels over before the first sample leave no file of them, and rocprofv3 says nothing of it: its last lines are its log's own news.
    got = run(t, "profpanel;prof:program=%s/brief;prof:kind=gpusamples;profrecord;profwait;frame;profdump" % here, env={"GPU_FAKE_SHORT": "1"})
    t.check("too short a run to be sampled: said, and what to do", got,
            "failed: The kernels ran, for too short a time to be sampled: give the program more work (or trace it, which times every kernel however short)")
    got = run(t, "profpanel;prof:program=%s/idle;prof:kind=gpusamples;profrecord;profwait;frame;profdump" % here, env={"GPU_FAKE_SHORT": "nothing"})
    t.check("no kernel ran: rocprofv3's reason, not its log's last line", got, "failed: rocprofv3 recorded nothing: rocprofv3: no kernel was dispatched")


def test_counters(t):
    setup(t)
    here = t.path("here")
    got = run(t, "profpanel;prof:program=%s/saxpy;prof:args=4;prof:kind=gpucounters;profrecord;profwait;tablewait;frame;tabsdump" % here)
    t.check("counters: profiled, analyzed, the analysis open as the Compute tab, named as rocprof-compute names its workload", got, "Compute: saxpy-DATE")
    t.check("rocprof-compute's two steps, after asking whether its analysis can run, the workload kept for comparing runs", log(t),
            "rocprof-compute analyze -p @KEPT/gpu/saxpy-DATE/workload"
            " ;; rocprof-compute profile --output-directory @KEPT/gpu/saxpy-DATE/workload -- @/here/saxpy 4"
            " ;; rocprof-compute analyze -p @KEPT/gpu/saxpy-DATE/workload --output-format db --output-name saxpy-DATE")
    kept = sorted(os.listdir(t.state(t.dir, "profiles", "gpu")))
    t.check("the analysis and the workload kept", re.sub(r"[0-9]{4}-[0-9-]{5}-[0-9]{6}", "DATE", " ".join(kept)), "saxpy-DATE saxpy-DATE.db")
    got = run(t, "profpanel;prof:program=%s/saxpy;prof:kind=gpucounters;profrecord;profwait;frame;profdump" % here, env={"GPU_FAKE_ARCH": "gfx1100"})
    t.check("a GPU rocprof-compute does not profile: why, in its words without its colours", got,
            "failed: rocprof-compute could not profile it: Detected GPU architecture: gfx1100 is currently NOT supported by the profile mode.; Cannot find a supported arch in rocminfo.")
    log(t)
    got = run(t, "profpanel;prof:program=%s/saxpy;prof:kind=gpucounters;profrecord;profwait;frame;profdump" % here, env={"GPU_FAKE_BARE": "1"})
    t.check("its analysis without its Python packages: said", got, "failed: rocprof-compute's Python packages are not installed on %s (plotext)" % t.machine)
    t.check("and before the program is profiled, not after", re.findall(r"rocprof-compute (\w+)", log(t)), ["analyze"])


def test_an_input_file_there(t):
    # The Profile tab's input file with the program on another machine: a file
    # there, given to the program by rocprofv3's run of it, and through perf.
    setup(t)
    there = t.path("there")
    t.write("there/in put.txt", "one\ntwo\n")
    t.write("there/saxpy", SAXPY + "while read -r l; do echo \"$l\" >> %s; done\n" % t.path("read"), 0o755)

    def read():
        if not os.path.exists(t.path("read")):
            return "nothing"
        with open(t.path("read")) as f:
            got = f.read().split()
        os.remove(t.path("read"))
        return " ".join(got)

    given = "profpanel;prof:program=ssh://box%s/saxpy;prof:input=ssh://box%s/%%s;prof:kind=%%s;profrecord;profwait;frame;profdump" % (there, there)
    run(t, given % ("in put.txt", "gputrace"))
    t.check("rocprofv3 there: the program reads the file, by a shell that becomes it", log(t).split(" -- ")[-1], '/bin/sh -c exec "$@" < "$0" @/there/in put.txt @/there/saxpy')
    t.check("and all of it", read(), "one two")
    t.check("one that is not there: said, and nothing run", run(t, given % ("gone", "gputrace")) + " | " + log(t) + read(), "failed: cannot read the input file @/there/gone on box | nothing")
    t.write("bin/perf", '#!/bin/sh\nif [ "$1" = record ]; then while [ "$1" != -- ]; do shift; done; shift; exec "$@"; fi\ncat %s\n' % os.path.join(t.here, "profile", "perf-script.txt"), 0o755)
    t.write("level", "1\n")
    run(t, given % ("in put.txt", "time"), env={"BLIT_PERF_PARANOID": t.path("level")})
    t.check("perf there: the program read all of it", read(), "one two")


def test_compared_runs(t):
    setup(t)
    here = t.path("here")
    record = "profpanel;prof:program=%s/saxpy;prof:kind=gpucounters;profrecord;profwait;tablewait;frame;tabsdump" % here
    run(t, record)
    time.sleep(1.1)  # (another second: another name)
    run(t, record)
    log(t)
    kept = t.state(t.dir, "profiles", "gpu")
    dbs = sorted(f for f in os.listdir(kept) if f.endswith(".db"))
    t.check("two runs kept", len(dbs), 2)
    if len(dbs) != 2:
        return
    first, second = (d[:-3] for d in dbs)
    lines = t.once("tablewait;frame;key:b;comparewait;frame;finddump;key:Return;comparewait;frame;tablewait;frame;tabsdump;tabledump", os.path.join(kept, dbs[1]), size="1600x900")
    got = " ;; ".join(l.replace(first, "FIRST").replace(second, "SECOND") for l in lines if l.startswith(("pick ", "Compute:", "compute ")))
    t.check("b in the later run's Compute tab: the earlier run's workload offered, compared by rocprof-compute there, the comparison opened", got,
            "pick [] 1 : >FIRST \u00b7 gfx942 ;; Compute: SECOND | Compute: SECOND ;; compute SECOND | MI300X gfx942 SPX NPS1 | ROCm 10.2.0 | rocprof-compute 3.10.0 schema 2.5.0 | kernels 2 dispatches 4 8 \u00b5s"
            " | against FIRST 16 \u00b5s \u221250.0% | kernel All kernels | list | at 2.1.0 VALU FLOPs Avg 1,234.50 Peak 163,400 Percent of Peak 0.8% Gflop | baseline 617.25 +100.0% (changed)")
    with open(t.path("log")) as f:
        said = at(t, f.read()).strip()
    t.check("analyze -p BASE -p THIS, its database named for both", said.replace(first, "FIRST").replace(second, "SECOND"),
            "rocprof-compute analyze -p @KEPT/gpu/FIRST/workload -p @KEPT/gpu/SECOND/workload --output-format db --output-name SECOND-vs-FIRST")


def test_engines_from_init(t):
    setup(t, init=INIT + 'blit.gpu.engines.here = { rocprof_compute = { "env", "FOO=profile", "rocprof-compute" }, analyze = { "env", "FOO=analyze", "rocprof-compute" } }\n')
    run(t, "profpanel;prof:program=%s/saxpy;prof:kind=gpucounters;profrecord;profwait;tablewait;frame;tabsdump" % t.path("here"))
    t.check("init.lua's commands for this machine: each step's own", " | ".join(l.split(" ")[1] + " " + l.split(" ")[-1] for l in log(t).split(" ;; ")), "analyze FOO=analyze | profile FOO=profile | analyze FOO=analyze")
    setup(t, init=INIT + 'blit.gpu.engines.box = { rocprofv3 = { "env", "FOO=box", "rocprofv3" } }\nblit.gpu.engines.here = { rocprofv3 = "no-such-rocprofv3" }\n')
    got = run(t, "profpanel;prof:program=ssh://box%s/saxpy;prof:kind=gputrace;profrecord;profwait;frame;profdump" % t.path("there"))
    t.check("another machine's, by its name", got, "1 profiles; saxpy (gpu) by rocpd 3.0.4 · AMD Radeon RX 7900 XT (gfx1100) on box, 2 thread, over 10%: Host to device saxpy; tab: zoom all")
    t.check("run there as it says", log(t).split(" ")[-1], "FOO=box")


def test_tools_missing(t):
    if os.path.exists("/opt/rocm/bin/rocprofv3") or shutil.which("rocprofv3"):
        t.skip("ROCm is installed here")
    setup(t, tools=())
    got = run(t, "profpanel;prof:program=%s/saxpy;prof:kind=gputrace;profrecord;profwait;frame;profdump" % t.path("here"))
    t.check("which program is missing, and where", got, "failed: rocprofv3 is not installed on %s (nor in /opt/rocm/bin)" % t.machine)
    got = run(t, "profpanel;prof:program=ssh://box%s/saxpy;prof:kind=gpucounters;profrecord;profwait;frame;profdump" % t.path("there"))
    t.check("and on another machine", got, "failed: rocprof-compute is not installed on box (nor in /opt/rocm/bin)")

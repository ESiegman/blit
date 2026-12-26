"""What the CPU's counters and the kernel say of the Profile tab's program:
a group of counters chosen and counted, its place on the CPU's roofline,
the cache lines its threads take from each other marked on the fields of
its structs, and the memory node each allocation landed on. perf, LIKWID
and the C compiler are stand-ins (no CI machine counts any of it); what
perf c2c says is its own report of tests/c2c's program, and the memory
nodes are the kernel's own answers.
"""

import os
import shutil
import subprocess

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.restore = false\n"
GROUPS = "command:Count the Profile tab's program by a group of CPU counters (LIKWID, perf)…"
ROOF = "command:Place the Profile tab's program on the CPU's roofline"
AGAIN = "command:Measure the CPU's roofline ceilings again"
LINES = "command:Show the cache lines the Profile tab's program's threads contend for (perf c2c)"
HIDE = "command:Hide the contended cache lines' marks"
NODES = "command:Show which memory node each allocation of the Profile tab's program lands on"

# perf: the groups of an AMD CPU, its events (each asked for alone, then all
# of them of one run), and c2c's report as DIR/report has it.
FAKE_PERF = r"""#!/bin/sh
d=$(dirname "$0"); echo "$*" >> "$d/asked"
known=" fp_ret_sse_avx_ops.all ls_any_fills_from_sys.all ls_any_fills_from_sys.dram_io_near ls_any_fills_from_sys.dram_io_far "
line() { printf '{"counter-value" : "%s", "unit" : "%s", "event" : "%s", "event-runtime" : 1, "pcnt-running" : 100.00}\n' "$1" "$2" "$3"; }
case "$1 $2" in
"list metricgroups") printf 'Metric Groups:\n\nbranch_prediction\nl3_cache\n'; exit 0 ;;
"c2c record") [ -f "$d/report" ] || { echo 'failed: no PMU supports the memory events' >&2; exit 255; }
  while [ "$1" != "--" ]; do [ "$1" = -o ] && o=$2; shift; done; shift; "$@"; echo samples > "$o"; exit 0 ;;
"c2c report") sed '1,/^blit: report/d' "$d/report"; exit 0 ;;
script*) sed -n '/PERF_RECORD_MMAP/p' "$d/report"; exit 0 ;;
esac
json=; group=; events=; o=
while [ "$1" != "--" ]; do case "$1" in -j) json=1 ;; -M) shift; group=$1 ;; -e) shift; events=$1 ;; -o) shift; o=$1 ;; esac; shift; done
shift
if [ -z "$json" ]; then
  case "$known" in *" $events "*) exit 0 ;; *) echo "event syntax error: '$events'" >&2; exit 129 ;; esac
fi
"$@"
{ [ -z "$group" ] || printf '%s\n' '{"counter-value" : "8000000.0", "unit" : "", "event" : "ex_ret_brn", "event-runtime" : 1, "pcnt-running" : 100.00, "metric-value" : "0.012", "metric-unit" : "per_branch  branch_misprediction_ratio"}'
  [ -z "$group" ] || line '<not supported>' '' ex_ret_brn_tkn
  [ -n "$group" ] || { line 4000.0 msec task-clock; line 20000000000.0 '' fp_ret_sse_avx_ops.all; line 600000000.0 '' ls_any_fills_from_sys.all; line 150000000.0 '' ls_any_fills_from_sys.dram_io_near; line 0.0 '' ls_any_fills_from_sys.dram_io_far; }
  line 2000000000.0 ns duration_time; } > "$o"
"""

FAKE_LIKWID = r"""#!/bin/sh
echo "$*" >> "$(dirname "$0")/likwid-asked"
if [ "$1" = -a ]; then printf 'Group name\tDescription\n------------\n    MEM_DP\tOverview of arithmetic and main memory performance\n'; exit 0; fi
while [ $# -gt 0 ] && [ "$1" != -o ]; do shift; done; o=$2; shift 2; "$@"
cat > "$o" <<'X'
STRUCT,Info,3,,
CPU type:,AMD K19 (Zen4) architecture,,,
TABLE,Group 1 Metric,MEM_DP,4,,
Metric,HWThread 0,HWThread 1,,
Runtime (RDTSC) [s],2,2,,
DP [MFLOP/s],2000,3000,,
Memory bandwidth [MBytes/s],20000,0,,
X
"""

# A compiler whose program says the ceilings of a machine.
FAKE_CC = r"""#!/bin/sh
for a; do [ "$a" = roof ] && made=1; [ "$a" = -E ] && exit 0; done
[ -n "$made" ] || exit 0
echo built >> "$(dirname "$0")/built"
cat > roof <<'X'
#!/bin/sh
echo "roof cores 16"; echo "roof threads $1"; echo "roof peak dp vector 1e11"; echo "roof peak sp vector 2e11"; echo "roof peak dp scalar 1.5e10"; echo "roof peak sp scalar 1.5e10"
echo "roof cache L1 32768"; echo "roof read L1 4e11"; echo "roof cache L2 1048576"; echo "roof read L2 2e11"; echo "roof cache L3 33554432"; echo "roof read L3 1e11"; echo "roof read DRAM 2e10"; echo "roof done"
X
chmod +x roof
"""


def setup(t, tools=("perf", "likwid-perfctr", "cc")):
    t.init(INIT)
    t.write("proj/app", "#!/bin/sh\nexit 0\n", mode=0o755)
    for name in ("perf", "likwid-perfctr", "cc"):
        if name in tools:
            t.write("fakebin/" + name, {"perf": FAKE_PERF, "likwid-perfctr": FAKE_LIKWID, "cc": FAKE_CC}[name], mode=0o755)
    return {"PATH": t.path("fakebin") + os.pathsep + os.environ["PATH"], "CC": t.path("fakebin/cc")}


def drive(t, script, env, program="proj/app"):
    return "\n".join(t.once("prof:program=%s;%s" % (t.path(program), script), size="1600x1000", env=env))


def test_counter_groups(t):
    # The groups of both tools in one list; one of LIKWID's counted, then one of perf's.
    env = setup(t)
    if t.mac:
        t.check("a Mac: said so", "a Mac's are Instruments' own" in drive(t, GROUPS + ";toastdump", env), True)
        return
    got = drive(t, GROUPS + ";settle;finddump", env)
    t.check("both tools' groups", "MEM_DP  Overview of arithmetic and main memory performance  (LIKWID)" in got and "branch_prediction  (perf)" in got or got, True)
    got = drive(t, GROUPS + ";settle;text:mem_dp;key:Return;settle;frame;toastdump;docdump:40", env)
    t.check("LIKWID's: the CPUs together, and each", "MEM_DP: app" in got and "AMD K19 (Zen4) architecture" in got and "5000" in got and "Memory bandwidth" in got or got, True)
    t.check("and said, once counted", "app counted under LIKWID's MEM_DP" in got or got, True)
    with open(t.path("fakebin/likwid-asked")) as f:
        t.check("counted on every CPU, the program not moved", " -g MEM_DP -O -o " in f.read(), True)
    got = drive(t, GROUPS + ";settle;text:branch_pred;key:Return;settle;frame;docdump:40", env)
    t.check("perf's, and what this CPU does not count", "branch_misprediction_ratio" in got and "ex_ret_brn_tkn" in got or got, True)


def test_neither_tool(t):
    env = setup(t, ())
    if t.mac or shutil.which("perf") or shutil.which("likwid-perfctr"):
        return
    got = drive(t, GROUPS + ";settle;toastdump", env)
    t.check("neither installed: both named", "LIKWID and perf are not installed" in got or got, True)


def test_roofline(t):
    # 10 GFLOP/s of two cores, 2.08 operations for each byte from memory, which allows four times as much.
    env = setup(t, ("perf", "cc"))
    if t.mac:
        t.check("a Mac: said so", "a Mac's are Instruments' own" in drive(t, ROOF + ";toastdump", env), True)
        return
    got = drive(t, ROOF + ";settle;frame;toastdump;tabsdump;key:ctrl+pageup;frame;docdump:60", env)
    t.check("in a line: the level that holds it closest", "app: 10 GFLOP/s, 24% of what memory's bandwidth allows" in got or got, True)
    t.check("a chart's tab and the numbers'", "Roofline" in got and "Roofline numbers: app" in got or got, True)
    t.check("the numbers: where it is", "| DRAM" in got or "DRAM" in got or got, True)
    t.check("what counted it", "fp_ret_sse_avx_ops.all" in got or got, True)
    t.check("what is missing here is said", "Missing here: bytes from L3 or past it" in got or got, True)
    with open(t.path("fakebin/asked")) as f:
        asked = f.read()
    t.check("each event asked for alone, then the known ones at once", "stat -e l1d.replacement -- true" in asked and "task-clock,duration_time,fp_ret_sse_avx_ops.all,ls_any_fills_from_sys.all,ls_any_fills_from_sys.dram_io_near,ls_any_fills_from_sys.dram_io_far" in asked or asked, True)
    built = lambda: open(t.path("fakebin/built")).read().count("built")
    t.check("the ceilings measured", built(), 1)
    drive(t, ROOF + ";settle;frame", env)
    t.check("and kept", built(), 1)
    drive(t, AGAIN + ";settle;frame", env)
    t.check("until asked for again", built(), 2)


def test_contended_lines(t):
    # The program of tests/c2c, as perf saw it: its fields marked, with who
    # writes what beside them; the marks hidden again.
    env = setup(t, ("perf",))
    if t.mac:
        t.check("a Mac: said so", "a Mac's are Instruments' own" in drive(t, LINES + ";toastdump", env), True)
        return
    for name in ("ring.hpp", "ring.cpp"):
        shutil.copy(os.path.join(HERE, "c2c", name), t.path("proj/" + name))
    t.write("proj/ring", "")
    got = drive(t, LINES + ";settle;toastdump", env)
    t.check("a CPU that does not sample memory: said", "this machine does not sample memory accesses" in got or got, True)
    for arch, program in (("x86_64", "ring-gcc"), ("aarch64", "ring-clang")):
        shutil.copy(os.path.join(HERE, "c2c", program), t.path("proj/ring.elf"))
        # (What runs is a script beside it, which leaves the program as the one that was loaded.)
        t.write("proj/ring", "#!/bin/sh\nexit 0\n", mode=0o755)
        with open(os.path.join(HERE, "c2c", arch + ".txt")) as f:
            t.write("fakebin/report", f.read().replace("/tmp/blit-c2c/ring", t.path("proj/ring.elf")))
        got = drive(t, "open:%s;%s;settle;frame;toastdump;docdump:80;open:%s;frame;speed;%s;speed" % (t.path("proj/ring.hpp"), LINES, t.path("proj/ring.hpp"), HIDE), env, "proj/ring")
        t.check(arch + ": how many", ("4" if arch == "x86_64" else "5") + " contended cache lines, 4 fields of its source on them" in got or got, True)
        t.check(arch + ": the page", "Contended lines: ring" in got and "net::Ring" in got and "net::Left or net::Right" in got or got, True)
        t.check(arch + ": a field marked", "7 * waited for 310 times in this run: on one cache line with tail, which " in got or got, True)
        t.check(arch + ": and the one beside it", "8 * waited for 325 times in this run: on one cache line with head, which produce() writes" in got or got, True)
        t.check(arch + ": hidden again", got.rstrip().endswith("speed: no marks") or got, True)


def test_memory_nodes(t):
    # A program run with blit's sampler in it: what it wrote is on a node of
    # this machine, and the line that allocated it is named.
    env = setup(t, ())
    if t.mac:
        t.check("a Mac: said so", "one memory for all its CPUs" in drive(t, NODES + ";toastdump", env), True)
        return
    cc = shutil.which("gcc-16") or shutil.which("gcc") or shutil.which("cc")
    if not cc:
        return
    # (No huge pages, which a machine may give everything: one that is written
    # to in part lands whole, and less than half is never touched.)
    t.write(
        "proj/big.c",
        '#include <stdlib.h>\n#include <string.h>\n#include <sys/prctl.h>\n#include <unistd.h>\n'
        "__attribute__((noinline)) static char* load(size_t n) {\n    char* p = malloc(n);\n    memset(p, 1, n / 2);\n    return p;\n}\n"
        "int main(void) {\n    prctl(PR_SET_THP_DISABLE, 1, 0, 0, 0);\n    char* a = load(8 << 20);\n    usleep(100000);\n    return a[1] - 1;\n}\n",
    )
    subprocess.run([cc, "-g", "-O1", "-o", t.path("proj/big"), t.path("proj/big.c")], check=True)
    got = drive(t, NODES + ";settle;frame;toastdump;docdump:60", env, "proj/big")
    if "Not known" in got:  # (a container whose kernel is not to be asked)
        t.check("the kernel would not say: said", "which node a page is on" in got or got, True)
        return
    t.check("where it landed, half of it touched", "MB landed: " in got and "node 0" in got or got, True)
    if shutil.which("addr2line"):
        t.check("by the line that allocated it", "big.c:6" in got or got, True)
    t.check("the half never touched", "48% never touched" in got or got, True)

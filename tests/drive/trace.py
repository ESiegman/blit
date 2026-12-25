"""The Trace tab (src/editor/traceview.hpp, src/app/apptrace.cpp): a rocpd database
(written by hand with the views and columns rocprofiler-sdk's
data_views.sql gives, as rocprofv3 writes them) and a Chrome trace (clang's
-ftime-trace) opened with "Open a trace…": the tracks in their tree, the
spans at the cursor, keys that move, find, follow a correlation id and go
to the source.
"""

import json
import os
import re
import shutil
import signal
import sqlite3
import subprocess
import time

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
HEAD = "app on gpubox · AMD Instinct MI300X VF (gfx942)  rocpd 3.0.4 · 9.00 ms"
T0 = 5_000_000_000  # (a trace's times are the machine's clock: what the tab shows is from its start)


def make_rocpd(t, path, samples=False):
    """(As an MI300X's rocprofv3 1.4.1 wrote one: a call and what it made
    joined by stack_id, corr_id the ROCTx range's.) One process (pid 100) and its main thread: a copy to the GPU, two
    launches (vadd's with its place in the source), a wait; a ROCTx range
    over the launches; the two kernels on GPU 1's queue; the copy."""
    src = t.path("proj/app.hip")
    db = sqlite3.connect(path)
    for q in ("CREATE TABLE rocpd_metadata (id INTEGER PRIMARY KEY, tag TEXT, value TEXT)",
              "INSERT INTO rocpd_metadata VALUES (1, 'schema_version', '3.0.4')",
              "CREATE TABLE processes (pid INTEGER, command TEXT, hostname TEXT, start INTEGER)",
              "INSERT INTO processes VALUES (100, '/work/app --n 4', 'gpubox', 1)",
              "CREATE TABLE rocpd_info_agent (type TEXT, absolute_index INTEGER, name TEXT, product_name TEXT)",
              "INSERT INTO rocpd_info_agent VALUES ('CPU', 0, 'Xeon', 'Xeon'), ('GPU', 1, 'gfx942', 'AMD Instinct MI300X VF')",
              "CREATE TABLE regions (category TEXT, name TEXT, pid INTEGER, tid INTEGER, start INTEGER, \"end\" INTEGER, stack_id INTEGER, corr_id INTEGER, line_info TEXT)",
              "CREATE TABLE kernels (name TEXT, agent_abs_index INTEGER, queue TEXT, queue_id INTEGER, start INTEGER, \"end\" INTEGER, stack_id INTEGER, corr_id INTEGER,"
              " grid_x INTEGER, grid_y INTEGER, grid_z INTEGER, workgroup_x INTEGER, workgroup_y INTEGER, workgroup_z INTEGER, lds_size INTEGER, scratch_size INTEGER, dispatch_id INTEGER)",
              "CREATE TABLE memory_copies (name TEXT, start INTEGER, \"end\" INTEGER, stack_id INTEGER, corr_id INTEGER, size INTEGER, src_device TEXT, dst_device TEXT)"):
        db.execute(q)
    for r in (("HIP_RUNTIME_API_EXT", "hipMemcpy", 0, 2_000_000, 1, "{}"),
              ("HIP_RUNTIME_API_EXT", "hipLaunchKernel", 2_100_000, 2_200_000, 2, '{"file":"%s","line":12}' % src),
              ("HIP_RUNTIME_API_EXT", "hipLaunchKernel", 2_300_000, 2_400_000, 3, "{}"),
              ("HIP_RUNTIME_API_EXT", "hipDeviceSynchronize", 2_400_000, 9_000_000, 4, "{}"),
              ("MARKER_CORE_RANGE_API", "compute", 2_050_000, 9_000_000, 5, "{}")):
        db.execute("INSERT INTO regions VALUES (?, ?, 100, 100, ?, ?, ?, 0, ?)", (r[0], r[1], T0 + r[2], T0 + r[3], r[4], r[5]))
    for k in (("void vadd<float>(float const*, float*, int)", 3_000_000, 6_000_000, 2, 1), ("scale(float*, float, int)", 6_100_000, 8_000_000, 3, 2)):
        db.execute("INSERT INTO kernels VALUES (?, 1, 'Queue 0', 1, ?, ?, ?, 10, 4096, 1, 1, 256, 1, 1, 0, 0, ?)", (k[0], T0 + k[1], T0 + k[2], k[3], k[4]))
    db.execute("INSERT INTO memory_copies VALUES ('MEMORY_COPY_HOST_TO_DEVICE', ?, ?, 1, 0, 4194304, 'Xeon', 'gfx942')", (T0 + 500_000, T0 + 1_900_000))
    if samples:  # (rocprof-sys's: each frame a row, outermost first; its own library's and its handler's among them)
        db.execute("CREATE TABLE samples (category TEXT, pid INTEGER, tid INTEGER, timestamp INTEGER, event_id INTEGER, extdata TEXT, line_info TEXT)")
        app, tool = "/work/app", "/opt/rocm/lib/librocprof-sys.so.1.9.0"
        event = 0
        for n, leaf in enumerate(["setup", "setup", "inner", "inner"]):
            for name, module, line in (("main", app, None), (leaf, app, 12 if leaf == "inner" else None), ("__sigaction", "/lib/libc.so.6", None), ("tool_frame", tool, None)):
                event += 1
                db.execute("INSERT INTO samples VALUES ('timer_sampling', 100, 100, ?, ?, ?, ?)",
                           (T0 + 100_000 + n * 500_000, event, '{"file":"%s","name":"%s"}' % (module, name), '{"file":"%s","line":%d}' % (src, line) if line else "{}"))
    db.commit()
    db.close()


def label(line):
    """A track line's label: its text up to the spans (two blanks, or a span's or the cursor's cell)."""
    return re.split(r"  |[\u2502\u2580-\u259f]", line.strip())[0].strip()


def setup(t):
    os.makedirs(t.path("proj"), exist_ok=True)
    t.write("proj/app.hip", "".join("line %d\n" % i for i in range(1, 30)))
    make_rocpd(t, t.path("proj/run_results.db"))
    t.init(INIT)


def opened(t, what, after=""):
    return t.once("workdir:%s;frame;command:Open a trace…;key:ctrl+U;text:%s;key:Return;tracewait;frame;%s" % (t.path("proj"), what, after), size="1400x900")


def test_a_rocpd_trace(t):
    setup(t)
    got = opened(t, t.path("proj/run_results.db"), "tracedump")
    t.check("the tab named for its file", got[0], "Trace: run_results.db")
    t.check("the heading: the program, where it ran, its GPU, and what is in it", got[1].strip()[:len(HEAD)], HEAD)
    t.check("the window shown", got[2].strip(), "0 ns – 9.00 ms (9.18 ms shown)")
    labels = [label(l) for l in got[5:14]]
    t.check("the tracks: the process, its thread's calls and markers, the GPU and its queue, the copies", labels[:7],
            ["▾ app 100", "Main thread 100", "Markers 100", "▾ GPU 1 · AMD In", "Queue 0", "▾ Memory copies", "Host to device"])


def test_moving_about(t):
    setup(t)
    got = opened(t, t.path("proj/run_results.db"), "tracedump:status")
    t.check("the cursor at the start, on the thread's first call", got[-1], "hipMemcpy · 2.00 ms · at 0 ns · HIP_RUNTIME_API_EXT · f: 1 linked span")
    got = opened(t, t.path("proj/run_results.db"), "key:w;frame;tracedump:status")
    t.check("w: the next call", got[-1], "hipLaunchKernel · 100 µs · at 2.10 ms · HIP_RUNTIME_API_EXT · f: 1 linked span")
    got = opened(t, t.path("proj/run_results.db"), "key:w;key:f;frame;tracedump:status")
    t.check("f: the dispatch it made, its grid and workgroup", got[-1],
            "vadd<float> · 3.00 ms · at 3.00 ms · dispatch 1 · grid 4096×1×1 · workgroup 256×1×1 · LDS 0 B · scratch 0 B · f: 1 linked span")
    got = opened(t, t.path("proj/run_results.db"), "key:w;key:f;key:f;frame;tracedump:status")
    t.check("f again: back to the call", got[-1].split(" · ")[0:3], ["hipLaunchKernel", "100 µs", "at 2.10 ms"])
    got = opened(t, t.path("proj/run_results.db"), "key:w;key:f;key:shift+K;frame;tracedump")
    t.check("K: the span's fields under the tracks, and what its id joins it to", [l.strip() for l in got[-5:-1]], [
        "void vadd<float>(float const*, float*, int)",
        "GPU 1 \u00b7 AMD Instinct MI300X VF (gfx942) \u203a Queue 0 \u00b7 3.00 ms from 3.00 ms to 6.00 ms",
        "dispatch 1 \u00b7 grid 4096\u00d71\u00d71 \u00b7 workgroup 256\u00d71\u00d71 \u00b7 LDS 0 B \u00b7 scratch 0 B",
        "correlation id 2 \u00b7 hipLaunchKernel on Main thread 100 at 2.10 ms"])
    got = opened(t, t.path("proj/run_results.db"), "key:w;key:f;key:z;frame;tracedump")
    t.check("z: the window the span, and a tenth of it each side", got[2].strip(), "2.70 ms \u2013 6.30 ms (3.60 ms shown)")
    got = opened(t, t.path("proj/run_results.db"), "key:w;key:f;key:Return;frame;docdump:0")
    t.check("Enter on a dispatch: its call's place in the source", got[-1], "> |line 12")
    got = opened(t, t.path("proj/run_results.db"), "key:j;key:j;key:j;key:j;key:j;key:j;key:w;frame;tracedump:status")
    t.check("j to the copies, w to the copy", got[-1].split(" · ")[0:4], ["Host to device 4 MB", "1.40 ms", "at 500 µs", "Xeon → gfx942"])


def test_on_the_time_bus(t):
    # The time bus (apptimebus.cpp): a trace's clock is its own (from its
    # start), so its tab neither moves nor follows the shared cursor until it
    # is linked; linked by hand with a simulation's dump (whose clock is its
    # own too), the two share their time from 0: w in the trace moves the
    # dump's cursor, n in the dump moves the trace's.
    setup(t)
    t.write("proj/s.vcd", "$timescale 1ns $end\n$scope module top $end\n$var wire 1 ! sig $end\n$upscope $end\n$enddefinitions $end\n#0\n0!\n#500000\n1!\n#9000000\n")
    link = "command:Link this tab's time cursor (on or off);frame"
    got = opened(t, t.path("proj/run_results.db"), "timebusdump;key:w;frame;timebusdump;%s;key:w;frame;timebusdump" % link)
    buses = [l for l in got if "run_results.db" in l and ";; " in l or l.startswith("no cursor")]
    t.check("its own clock: on the bus, not linked; w moves no shared cursor", [b.split(" ;; ")[0] for b in buses[:2]], ["no cursor", "no cursor"])
    t.check("linked: w moves the shared cursor (the next call, 2.3 ms from the trace's start)", buses[2].split(" ;; ")[0] if len(buses) > 2 else got, "cursor 2300000 from Trace: run_results.db")
    got = opened(t, t.path("proj/run_results.db"), "%s;open:%s;frame;wavewait;%s;key:j;key:n;frame;frame;timebusdump" % (link, t.path("proj/s.vcd"), link))
    trace = [l for l in got[-1].split(" ;; ") if l.startswith("Trace: ")]
    t.check("the dump's cursor moved (500 us): the trace's goes there", [re.sub(r".*, shows ", "shows ", l) for l in trace], ["shows 500000"])


def test_cpu_samples(t):
    setup(t)
    make_rocpd(t, t.path("proj/sampled.db"), samples=True)
    got = opened(t, t.path("proj/sampled.db"), "tracedump")
    t.check("a track of them under the process, after the thread's", [label(l) for l in got[5:9]], ["\u25be app 100", "Main thread 100", "Markers 100", "CPU samples 100"])
    got = opened(t, t.path("proj/sampled.db"), "key:j;key:j;key:w;key:w;key:w;frame;tracedump:status;key:Return;frame;docdump:0")
    t.check("each sample the function it was in, until the next", got[-3].split(" \u00b7 ")[:3], ["inner", "500 \u00b5s", "at 1.10 ms"])
    t.check("Enter: its line", got[-1], "> |line 12")


def test_a_range_as_a_profile(t):
    setup(t)
    got = opened(t, t.path("proj/run_results.db"), "key:v;key:w;key:w;key:w;frame;tracedump")
    t.check("v, then the cursor moved: the range", got[2].strip().split("   ")[1].startswith("range 0 ns – 2.40 ms (2.40 ms)"), True)
    got = opened(t, t.path("proj/run_results.db"), "key:v;key:w;key:w;key:w;key:Return;settle;frame;profdump")
    t.check("Enter: each span's own time in it, as a profile", got[-1],
            "1 profiles; app (trace) by rocpd 3.0.4 · 0 ns – 2.40 ms of the trace on gpubox, 3 thread, over 10%: Host to device 4 MB hipMemcpy; tab: zoom all")
    got = opened(t, t.path("proj/run_results.db"), "key:v;key:w;key:w;key:w;key:z;frame;tracedump")
    t.check("z: the window the range", got[2].strip(), "0 ns – 2.52 ms (2.64 ms shown)")


def test_find_and_fold(t):
    setup(t)
    got = opened(t, t.path("proj/run_results.db"), "key:/;text:scale;key:Return;frame;tracedump:status")
    t.check("/: the first span named like it", got[-1].split(" · ")[0:3], ["scale", "1.90 ms", "at 6.10 ms"])
    got = opened(t, t.path("proj/run_results.db"), "key:space;frame;tracedump")
    t.check("Space: the line's group folded", [label(l) for l in got[5:8]], ["▸ app 100", "▾ GPU 1 · AMD In", "Queue 0"])
    got = opened(t, t.path("proj/run_results.db"), "key:x;frame;tracedump")
    t.check("x: the track hidden", [label(l) for l in got[5:8]], ["▾ app 100", "Markers 100", "▾ GPU 1 · AMD In"])


def test_a_gzipped_chrome_trace(t):
    """A .json.gz (PyTorch's export_chrome_trace, a CI artefact's) is read
    as the JSON in it."""
    import gzip
    setup(t)
    with open(os.path.join(t.here, "trace", "clang-time-trace.json"), "rb") as f, gzip.open(t.path("proj/k.json.gz"), "wb") as g:
        g.write(f.read())
    got = opened(t, t.path("proj/k.json.gz"), "tracedump")
    t.check("read as Chrome trace JSON", "Chrome trace JSON" in got[1], True)


def test_a_chrome_trace(t):
    setup(t)
    import shutil
    shutil.copy(os.path.join(t.here, "trace", "clang-time-trace.json"), t.path("proj/k.json"))
    got = opened(t, t.path("proj/k.json"), "tracedump")
    print("\n".join(got))
    t.check("its kind", "Chrome trace JSON" in got[1], True)


def test_asked_of_while_it_is_read(t):
    # What is asked of a trace still being read: said so, not that it has none.
    setup(t)
    t.write("proj/big.json", '{"traceEvents":[' + ",".join('{"ph":"X","pid":1,"tid":1,"ts":%d,"dur":1,"name":"f%d"}' % (i, i % 7) for i in range(300000)) + "]}")
    for what in ("Show the trace's GPU memory", "Show where the GPU's waves waited"):
        got = t.once("workdir:%s;frame;command:Open a trace…;key:ctrl+U;text:%s;key:Return;command:%s;tracewait" % (t.path("proj"), t.path("proj/big.json"), what), size="1400x900")
        t.check(what, "blit: The trace is still being read" in got, True)


def make_calls(t):
    """A Chrome trace of a program of four modules: app calls net four times,
    net json twice each, and a worker writes to disk what net sent it."""
    src = t.write("proj/net.cpp", "".join("line %d\n" % i for i in range(1, 30)))
    ev = [{"ph": "M", "pid": 1, "tid": n, "name": "thread_name", "args": {"name": name}} for n, name in ((1, "main"), (2, "worker"))]

    def span(tid, t0, dur, name, **args):
        ev.append({"ph": "X", "pid": 1, "tid": tid, "ts": t0, "dur": dur, "name": name, "cat": "c", "args": args})
    span(1, 0, 5000, "app::main")
    for k in range(4):
        at = 100 + 1000 * k
        span(1, at, 500, "net::Http::fetch", src_file=src, src_line=12)
        span(1, at + 50, 100, "json::parse", file="net.cpp", line=20)
        span(1, at + 200, 100, "json::parse")
        span(2, at + 400, 300, "disk::write")
        ev.append({"ph": "s", "pid": 1, "tid": 1, "ts": at + 10, "id": k, "cat": "job", "name": "job"})
        ev.append({"ph": "f", "pid": 1, "tid": 2, "ts": at + 400, "id": k, "cat": "job", "name": "job"})
    t.write("proj/calls.json", json.dumps({"traceEvents": ev}))


CALLS = ["sequenceDiagram", "    participant p0 as app", "    participant p1 as net::Http", "    participant p2 as json", "    participant p3 as disk", "    loop 4 times",
         "        p0->>+p1: fetch", "        p1->>p2: parse \u00d72", "        p1-)p3: write", "        p1-->>-p0: 500 \u00b5s on average", "    end"]


def test_calls_between_modules(t):
    setup(t)
    make_calls(t)
    trace = t.path("proj/calls.json")
    calls = "key:c;settle;frame;"
    drawn = "key:Return;settle;frame;diagramwait;frame;"
    got = opened(t, trace, calls + "finddump")
    t.check("the modules to choose from, the busiest first", [w in got[-1] for w in ("All of them: ", "net::Http")], [True] * 2)
    got = opened(t, trace, calls + "text:by thread;frame;key:Return;settle;frame;" + drawn + "diagramtab")
    t.check("modules told apart by thread", [l[2:].strip() for l in got if l.startswith("| ")][1:], ["participant p0 as main", "participant p1 as worker", "p0-)p1: write \u00d74"])
    got = opened(t, trace, calls + drawn + "diagramtab")
    t.check("their calls as a sequence diagram", [l[2:] for l in got if l.startswith("| ")], CALLS)
    t.check("in a tab of its own, every arrow a node", ("tab Calls: calls.json" in got, "nodes 4" in got), (True, True))
    got = opened(t, trace, calls + drawn + "key:j;frame;diagramwait;diagramtab;key:Return;frame;tracedump:status")
    t.check("j: the first arrow", [l for l in got if l.startswith("> ")],
            ["> call:1: app \u2192 net::Http: fetch \u00b7 4 calls, 500 \u00b5s on average \u00b7 the first at 100 \u00b5s on main (net.cpp:12)"])
    t.check("Enter: its call in the trace", got[-1].split(" \u00b7 ")[:3], ["net::Http::fetch", "500 \u00b5s", "at 100 \u00b5s"])
    got = opened(t, trace, calls + drawn + "key:j;frame;diagramwait;key:s;frame;docdump:0")
    t.check("s: its source", got[-1], "> |line 12")
    got = opened(t, trace, calls + drawn + "key:j;key:j;frame;diagramwait;key:s;frame;docdump:0")
    t.check("a place from the project's folder", got[-1], "> |line 20")
    got = opened(t, trace, calls + "key:Down;key:Down;key:Down;" + drawn + "diagramtab")
    t.check("one module: it and those it talks to", len([l for l in got if "participant" in l]) >= 2, True)
    # (json and disk marked: nothing goes between them.)
    got = opened(t, trace, calls + "text:json;frame;key:Tab;key:ctrl+U;text:disk;frame;key:Tab;key:Return;settle;frame;toastdump")
    t.check("none between those: said", any("No calls between those modules" in l for l in got), True)
    got = opened(t, trace, "key:j;key:w;key:v;key:w;" + calls + drawn + "diagramtab")
    t.check("a range: the calls in it", [l.split(". ")[0] for l in got if l.startswith("about ")], ["about 100 \u00b5s \u2013 1.10 ms of the trace"])


def test_calls_saved_as_text(t):
    setup(t)
    make_calls(t)
    save = "key:c;settle;frame;key:Return;settle;frame;diagramwait;frame;command:Save the diagram as a picture or text\u2026;frame;key:cmd+a;text:%s;key:Return;settle;frame;"
    mmd, md = t.path("proj/calls.mmd"), t.write("proj/design.md", "# Design")
    opened(t, t.path("proj/calls.json"), save % mmd)
    t.check("a file of its own, to edit", open(mmd).read(), "\n".join(CALLS) + "\n")
    opened(t, t.path("proj/calls.json"), save % md)
    t.check("a block at a design document's end", open(md).read(), "# Design\n\n```mermaid\n" + "\n".join(CALLS) + "\n```\n")
    got = t.once("frame;mdpreview;frame;diagramwait;command:Go to the split on the right;frame;diagramtab", mmd, size="1400x900")
    t.check("drawn beside its text", "follows its file" in got, True)


def test_the_index(t):
    """The index itself (tests/trace_test.cpp): random spans' busy time in
    each column, made span by span, against the window's; and a Chrome
    trace's tracks, rows and spans by column."""
    b = os.path.join(os.path.dirname(t.binary), "blit_trace_test")
    t.check("blit_trace_test beside blit", os.access(b, os.X_OK), True)
    for seed in ("1", "7"):
        out = subprocess.run([b, "brute", "20000", seed], capture_output=True, text=True).stdout
        t.check("20,000 random spans (seed %s): no column wrong" % seed, out.split(", ")[-1].strip(), "wrong 0")
    out = subprocess.run([b, "chrome", os.path.join(t.here, "trace", "clang-time-trace.json"), "3", "Source"], capture_output=True, text=True).stdout.splitlines()
    t.check("clang's -ftime-trace: its spans and length", out[0], "Chrome trace JSON: 219 spans, 193217000 ns")
    t.check("its main thread's spans nested into rows", out[2], "track 1 clang++ parent 0 kind 1 rows 12 order 0")
    # (A PyTorch trace's flows, joined to the deepest span that holds each:
    # 200,000 of them read at once, not one span at a time each; and async
    # spans on a track of their own, those not shown counted.)
    out = subprocess.run([b, "flows", "200000"], capture_output=True, text=True, timeout=60).stdout.strip()
    t.check("200,000 flows, each on its deepest span; async spans in rows", out, "flows 200000, wrong 0, async rows 2, not shown 2")


def test_an_mi300x_trace(t):
    """rocprofv3's own, of a run on an MI300X (tests/trace/README.md), as a
    rocpd database and as a Perfetto trace: the same calls, dispatches and
    copies, a dispatch joined to the launch that made it."""
    import gzip
    setup(t)
    with gzip.open(os.path.join(t.here, "trace", "mi300x-rocprofv3.db.gz")) as f:
        open(t.path("proj/run_results.db"), "wb").write(f.read())
    shutil.copy(os.path.join(t.here, "trace", "mi300x-rocprofv3.pftrace"), t.path("proj/run_results.pftrace"))
    got = opened(t, t.path("proj/run_results.db"), "tracedump;key:/;text:vadd;key:Return;frame;tracedump:status;key:f;frame;tracedump:status")
    t.check("the database: what ran where", got[1].strip().startswith("k on dropdeck-f728 · AMD Instinct MI300X VF (gfx942)"), True)
    t.check("its tracks", [label(l) for l in got[5:9]], ["▾ k 481273", "Main thread 481", "Markers 481273", "▾ GPU 1 · AMD In"])
    t.check("/vadd: the first dispatch", got[-2].split(" · ")[:2], ["vadd", "6.58 µs"])
    t.check("f: the launch that made it", got[-1].split(" · ")[:3], ["hipLaunchKernel", "578 µs", "at 105 ms"])
    got = opened(t, t.path("proj/run_results.pftrace"), "tracedump;key:/;text:vadd;key:Return;frame;tracedump:status;key:f;frame;tracedump:status")
    t.check("the Perfetto trace: its kind and what is in it", "Perfetto trace · 127 ms · 130 API calls · 40 dispatches · 3 copies" in got[1], True)
    t.check("its tracks: the process, the stream, the copies' counters, the thread", [label(l) for l in got[5:7]], ["▾ ./k 481273", "STREAM [\" 0 \"]"])
    t.check("/vadd: the first dispatch, its name as the Profile tab's", got[-2].split(" · ")[:2], ["vadd", "6.58 µs"])
    t.check("f: the launch, by its flow", got[-1].split(" · ")[:3], ["hipLaunchKernel", "578 µs", "at 105 ms"])




def sysview_bytes():
    """A SystemView recording, coded as SEGGER_SYSVIEW.c codes one (its
    packets: an id, its parameters as 7-bit groups, a string's length then
    its bytes, an id from 24 with its parameters' length; each with the
    ticks since the one before): what a FreeRTOS target at 1 MHz ticks
    sends once the host has started it and asked for its tasks. Three
    tasks (main, sensor, logger), SysTick and USART1, ten periods of 1 ms:
    main runs 300 us with SysTick's 20 us in it, sensor 200 us under the
    mark "frame", logger 50 us and prints, idle the rest with USART1's
    30 us in it."""
    out = bytearray()
    last = [0]

    def u32(v):
        b = bytearray()
        while v > 0x7F:
            b.append((v & 0x7F) | 0x80)
            v >>= 7
        b.append(v)
        return bytes(b)

    def s(text):
        return bytes([len(text)]) + text.encode()

    def packet(eid, payload=b"", t=None):
        t = last[0] if t is None else t
        head = bytes([eid]) if eid < 24 else u32(eid) + u32(len(payload))
        if t != 0 and last[0] == 0:
            delta = 0
        else:
            delta = t - last[0]
        last[0] = t
        out.extend(head + payload + u32(delta))

    RAM, MAIN, SENSOR, LOGGER = 0x20000000, 0x100, 0x200, 0x300  # (ids shrunk: less the RAM base)
    out.extend(bytes(10))  # sync
    packet(10)  # TRACE_START
    packet(24, u32(1000000) + u32(480000000) + u32(RAM) + u32(0))  # INIT: 1 MHz ticks, 480 MHz CPU
    packet(12, u32(1000), 1000)  # SYSTIME_CYCLES
    packet(14, s("N=Blinky,D=STM32H743,O=FreeRTOS"), 1000)  # SYSDESC
    packet(14, s("I#15=SysTick,I#53=USART1"), 1000)
    for k, (tid, name) in enumerate(((MAIN, "main"), (SENSOR, "sensor"), (LOGGER, "logger"))):
        packet(9, u32(tid) + u32(3 - k) + s(name), 1000)  # TASK_INFO
        packet(21, u32(tid) + u32(RAM + 0x1000 * (k + 1)) + u32(1024) + u32(0), 1000)  # STACK_INFO
    packet(31, u32(1) + u32(7) + s("frame"), 1000)  # EX NAME_MARKER
    for p in range(10):
        t0 = 2000 + 1000 * p
        packet(6, u32(MAIN), t0)  # START_READY
        packet(4, u32(MAIN), t0 + 1)  # START_EXEC
        packet(2, u32(15), t0 + 100)  # ISR_ENTER SysTick
        packet(6, u32(SENSOR), t0 + 110)
        packet(3, b"", t0 + 120)  # ISR_EXIT
        packet(7, u32(MAIN) + u32(1), t0 + 301)  # STOP_READY: blocked
        packet(4, u32(SENSOR), t0 + 302)
        packet(15, u32(7), t0 + 310)  # MARK_START
        packet(16, u32(7), t0 + 490)
        packet(7, u32(SENSOR) + u32(1), t0 + 502)
        packet(6, u32(LOGGER), t0 + 502)
        packet(4, u32(LOGGER), t0 + 503)
        packet(26, s("logged") + u32(0) + u32(0), t0 + 520)  # PRINT_FORMATTED
        packet(7, u32(LOGGER) + u32(1), t0 + 553)
        packet(17, b"", t0 + 554)  # IDLE
        packet(2, u32(53), t0 + 800)
        packet(3, b"", t0 + 830)
    packet(11, b"", 12000)  # TRACE_STOP
    return bytes(out)


def test_a_systemview_recording(t):
    # A SystemView recording (.SVDat, as SystemView saves one and ESP-IDF's
    # apptrace writes one): opened from the file, a track for each task
    # (its runs inside the times it was ready), the interrupts by name, the
    # idle time, the marks, the CPU's load; and its reader's tracks and
    # cells (tests/trace_test.cpp).
    setup(t)
    with open(t.path("proj/blinky.SVDat"), "wb") as f:
        f.write(sysview_bytes())
    b = os.path.join(os.path.dirname(t.binary), "blit_trace_test")
    out = subprocess.run([b, "sysview", t.path("proj/blinky.SVDat"), "100"], capture_output=True, text=True).stdout.splitlines()
    t.check("decoded: its events, tasks and length", out[:2], ["SystemView: 183 events, 3 tasks, 11.0 ms", "SystemView Blinky: 120 spans, 11000000 ns"])
    tracks = [l.split(" parent")[0].split(" ", 2)[2] for l in out if l.startswith("track ")]
    t.check("a track for the interrupts, each task, idle, the marks and the load (none for timers: it has none)", tracks,
            ["Blinky", "main", "sensor", "logger", "Interrupts", "Marks", "Idle", "CPU load %"])
    rows = {}  # (each track's lines: its rows, instants, counter)
    for l in out[2:]:
        if l.startswith("track "):
            rows[l.split(" parent")[0].split(" ", 2)[2]] = cur = []
        elif l.startswith("  "):
            cur.append(l.strip())
    t.check("the interrupts by name: SysTick each millisecond, USART1 after it", rows["Interrupts"][0].count("s"), 10)
    t.check("a task's runs (row 1) inside the times it was ready (row 0)", [r[:7] for r in rows["sensor"][:2]], ["row 0 |", "row 1 |"])
    t.check("what the logger printed: an instant each", rows["logger"][-1], "instants 10")
    t.check("the load: a sample each millisecond", rows["CPU load %"][0], "counter 11 samples, 58.3 to 100")
    got = t.once("workdir:%s;frame;open:%s;tracewait;frame;tracedump" % (t.path("proj"), t.path("proj/blinky.SVDat")), size="1400x900")
    t.check("opened as a trace: the system's name, SystemView, its length", got[:2], ["Trace: blinky.SVDat", " Blinky  SystemView · 11.0 ms · 120 spans"])
    names = [l[:18].strip(" │") for l in got[5:got.index("") if "" in got else len(got)] if l[:18].strip(" │")]
    t.check("its tracks, the tasks in the order they were made", names,
            ["▾ Blinky", "Interrupts", "main", "sensor", "logger", "Idle", "Marks", "CPU load %"])


def rocprof_csv(t, pid, gpu, leak):
    """One rank's rocprofv3 CSV output (--kernel-trace --hip-runtime-trace
    --rccl-trace --memory-allocation-trace --output-format csv), in its
    folder (%hostname%/%pid%), as ROCm 7's rocprofv3 writes its columns."""
    d = "proj/run/node1/%d/" % pid
    T = 1_000_000_000 + 1000 * (pid - 4100)
    t.write(d + "%d_hip_api_trace.csv" % pid, "\"Domain\",\"Function\",\"Process_Id\",\"Thread_Id\",\"Correlation_Id\",\"Start_Timestamp\",\"End_Timestamp\"\n"
            + "\"HIP_RUNTIME_API\",\"hipMalloc\",\"%d\",\"%d\",\"1\",\"%d\",\"%d\"\n" % (pid, pid, T, T + 20_000)
            + "\"HIP_RUNTIME_API\",\"hipMalloc\",\"%d\",\"%d\",\"2\",\"%d\",\"%d\"\n" % (pid, pid, T + 30_000, T + 50_000)
            + "\"HIP_RUNTIME_API\",\"hipLaunchKernel\",\"%d\",\"%d\",\"3\",\"%d\",\"%d\"\n" % (pid, pid, T + 100_000, T + 110_000)
            + "\"HIP_RUNTIME_API\",\"hipFree\",\"%d\",\"%d\",\"5\",\"%d\",\"%d\"\n" % (pid, pid, T + 900_000, T + 910_000))
    t.write(d + "%d_rccl_api_trace.csv" % pid, "\"Domain\",\"Function\",\"Process_Id\",\"Thread_Id\",\"Correlation_Id\",\"Start_Timestamp\",\"End_Timestamp\"\n"
            + "\"RCCL_API\",\"ncclAllReduce\",\"%d\",\"%d\",\"4\",\"%d\",\"%d\"\n" % (pid, pid, T + 400_000, T + 700_000))
    t.write(d + "%d_kernel_trace.csv" % pid, "\"Kind\",\"Agent_Id\",\"Queue_Id\",\"Stream_Id\",\"Thread_Id\",\"Dispatch_Id\",\"Kernel_Id\",\"Kernel_Name\",\"Correlation_Id\",\"Start_Timestamp\",\"End_Timestamp\",\"LDS_Block_Size\",\"Scratch_Size\",\"VGPR_Count\",\"Accum_VGPR_Count\",\"SGPR_Count\",\"Workgroup_Size_X\",\"Workgroup_Size_Y\",\"Workgroup_Size_Z\",\"Grid_Size_X\",\"Grid_Size_Y\",\"Grid_Size_Z\"\n"
            + "\"KERNEL_DISPATCH\",\"Agent %d\",\"1\",\"0\",\"%d\",\"1\",\"9\",\"void scale<float>(float*, int)\",\"3\",\"%d\",\"%d\",\"0\",\"0\",\"8\",\"0\",\"16\",\"256\",\"1\",\"1\",\"1048576\",\"1\",\"1\"\n" % (gpu, pid, T + 120_000, T + 380_000))
    t.write(d + "%d_memory_allocation_trace.csv" % pid, "\"Kind\",\"Operation\",\"Agent_Id\",\"Allocation_Size\",\"Address\",\"Correlation_Id\",\"Start_Timestamp\",\"End_Timestamp\"\n"
            + "\"MEMORY_ALLOCATION\",\"MEMORY_ALLOCATION_ALLOCATE\",\"Agent %d\",\"4194304\",\"0x00007f0000000000\",\"1\",\"%d\",\"%d\"\n" % (gpu, T + 10_000, T + 19_000)
            + "\"MEMORY_ALLOCATION\",\"MEMORY_ALLOCATION_ALLOCATE\",\"Agent %d\",\"1048576\",\"0x00007f0000400000\",\"2\",\"%d\",\"%d\"\n" % (gpu, T + 40_000, T + 49_000)
            + ("" if leak else "\"MEMORY_ALLOCATION\",\"MEMORY_ALLOCATION_FREE\",\"Agent 0\",\"0\",\"0x00007f0000400000\",\"6\",\"%d\",\"%d\"\n" % (T + 905_000, T + 906_000))
            + "\"MEMORY_ALLOCATION\",\"MEMORY_ALLOCATION_FREE\",\"Agent 0\",\"0\",\"0x00007f0000000000\",\"5\",\"%d\",\"%d\"\n" % (T + 902_000, T + 903_000))


def test_rocprof_csv_ranks(t):
    # rocprofv3's CSV output from two ranks of an RCCL job (each in its own
    # %hostname%/%pid% folder): one timeline, the collectives of each rank
    # side by side at the top, then each process's threads, its GPU's
    # queue (a kernel's registers and sizes in its fields), and its GPU
    # memory in use over time; "Show the trace's GPU memory": each one's
    # peak, and what one rank never freed, with the call that made it.
    setup(t)
    rocprof_csv(t, 4100, 2, False)
    rocprof_csv(t, 4101, 3, True)
    got = opened(t, t.path("proj/run/node1/4100/4100_kernel_trace.csv"), "tracedump")
    t.check("the tab named for the file opened", got[0], "Trace: 4100_kernel_trace.csv")
    t.check("the heading: two processes", "2 processes" in got[1] and "rocprofv3 CSV" in got[1], True)
    labels = [label(l) for l in got[5:] if label(l)]
    for want in ("▾ RCCL collectives", "Process 4100", "Process 4101", "Thread 4100", "GPU 2 queue 1", "GPU 3 queue 1"):
        t.check("a track: " + want, any(l.startswith(want[:16]) for l in labels), True)
    t.check("the collectives first", labels[0].startswith("▾ RCCL collectiv"), True)
    got = opened(t, t.path("proj/run/node1/4101/4101_hip_api_trace.csv"), "command:Show the trace's GPU memory;frame;docdump:60")
    text = " ".join(got)
    t.check("memory: each process's peak and what was left", "| 3 | 5.0 MiB | 1.0 MiB |" in text and "| 2 | 5.0 MiB | 0 B |" in text, True)
    t.check("memory: what one never freed, and the call that made it", "| `0x7f0000400000` | 1.0 MiB | 3 | `hipMalloc` | 2 |" in text, True)
    t.check("memory: the other freed everything", "Everything allocated was freed." in text, True)


# System calls on a timeline (src/editor/systrace.hpp, src/app/appsystrace.cpp).

FS_USAGE_LINES = (
    "10:15:32.123456  open              F=3        (R_____________)  /etc/hosts                0.000021   app.4821\n"
    "10:15:32.123460  read              F=3    B=0x2a                                          0.000009   app.4821\n"
    "10:15:32.124001  stat64            [  2]           /nonexist                              0.000004   app.4822\n"
)

# (Stand-ins: sudo runs what it is given as its child, as the real one does
# (fs_usage is stopped as sudo's child), asking nothing; strace writes a
# canned trace to its -o file and runs the command; fs_usage prints its
# lines and waits for SIGINT; bpftrace writes JSON lines to its -o file.)
FAKE_SUDO = """#!/bin/sh
while [ $# -gt 0 ]; do case $1 in -v) exit 0 ;; -*) shift ;; *) break ;; esac; done
"$@"
"""
FAKE_STRACE = """#!/bin/sh
out=
while [ $# -gt 0 ]; do case $1 in -o) out=$2; shift 2 ;; --) shift; break ;; -p) shift 2 ;; *) shift ;; esac; done
cp "%s" "$out"
[ $# -gt 0 ] && exec "$@"
exit 0
"""
FAKE_FS_USAGE = """#!/usr/bin/env python3
import signal, sys, time
done = []
signal.signal(signal.SIGINT, lambda *a: done.append(1))
sys.stdout.write(%r)
sys.stdout.flush()
while not done:
    time.sleep(0.05)
"""
FAKE_BPFTRACE = """#!/usr/bin/env python3
import sys, time
out = sys.argv[sys.argv.index("-o") + 1]
lines = [
    '{"type": "attached_probes", "count": 2, "data": {"probes": 2}}',
    '{"type": "map", "data": {"@reads": 3}}',
    '{"type": "printf", "data": "lat=12 size=4096\\\\n"}',
    '{"type": "map", "data": {"@by": {"bash": 3, "cat": 1}}}',
    '{"type": "map", "data": {"@reads": 5}}',
]
with open(out, "w") as f:
    for l in lines:
        f.write(l + "\\n")
        f.flush()
        time.sleep(0.15)
"""


def systrace_setup(t):
    setup(t)
    t.write("bin/sudo", FAKE_SUDO, 0o755)
    t.write("bin/strace", FAKE_STRACE % os.path.join(t.here, "trace", "strace-sh-ls-python.txt"), 0o755)
    t.write("bin/fs_usage", FAKE_FS_USAGE % FS_USAGE_LINES, 0o755)
    t.write("bin/bpftrace", FAKE_BPFTRACE, 0o755)
    t.write("proj/app", "#!/bin/sh\npwd > %s\n" % t.path("ran.txt"), 0o755)
    t.env["PATH"] = t.path("bin") + os.pathsep + t.env["PATH"]


def bus_line(got, name):
    """The time bus's line for a tab whose name has `name` in it."""
    for l in got:
        if " ;; " not in l:
            continue
        for part in l.split(" ;; ")[1:]:
            if name in part:
                return part
    return ""


def test_an_strace_file(t):
    # strace's output opened as a trace: each process a group (named by its
    # execve) with its threads; its times the wall clock's, so its tab joins
    # the time bus linked, its offset its first call's time since the epoch.
    setup(t)
    shutil.copy(os.path.join(t.here, "trace", "strace-sh-ls-python.txt"), t.path("proj/s.txt"))
    got = opened(t, t.path("proj/s.txt"), "tracedump;timebusdump")
    t.check("the tab named for its file", got[0], "Trace: s.txt")
    t.check("the heading: strace's, its failures", "strace, " in got[1] and "failed calls" in got[1], True)
    labels = [label(l) for l in got[5:] if label(l)]  # (cut to the column's width)
    for want in ("▾ sh → sleep 289", "▾ ls 2900", "▾ python3 2901", "thread 2902"):
        t.check("a track: " + want, any(l.startswith(want) for l in labels), True)
    t.check("on the time bus by the wall clock: linked, known, from its first call", bus_line(got, "Trace: s.txt").split(", shows")[0], "Trace: s.txt: linked, known, offset 1797877327382497000, drift 0.000 ppm, pairs 0")
    got = opened(t, t.path("proj/s.txt"), "tracedump:status")
    t.check("the cursor on sh's first call", got[-1].split(" · ")[0:2], ["execve", "142 µs"])


def test_an_fs_usage_file(t):
    setup(t)
    t.write("proj/f.txt", FS_USAGE_LINES)
    got = opened(t, t.path("proj/f.txt"), "tracedump;timebusdump")
    t.check("the heading: fs_usage's", "fs_usage, 1 failed calls" in got[1], True)
    labels = [label(l) for l in got[5:] if label(l)]
    t.check("the process and its threads", labels[:3], ["▾ app", "thread 4821", "thread 4822"])
    t.check("on the time bus, linked by the wall clock", bus_line(got, "Trace: f.txt").startswith("Trace: f.txt: linked, known, offset "), True)


def test_tracing_a_commands_system_calls(t):
    # "Trace a command's system calls…": the command run in a terminal tab
    # under strace (Linux) or watched by fs_usage (a Mac's, sudo asking in
    # the terminal), its trace opened when it ends.
    systrace_setup(t)
    got = t.once("workdir:%s;frame;command:Trace a command's system calls…;key:ctrl+U;text:./app;key:Return;systracewait;frame;systracedump;tracedump" % t.path("proj"), size="1400x900")
    line = [l for l in got if l.startswith("line ")]
    if t.mac:
        t.check("fs_usage's command line", line[0].startswith("line sudo -v && (sudo -n fs_usage -w -f filesys -f network -f exec app > "), True)
        t.check("its trace opened", any(l.startswith("Trace: fs_usage-app-") for l in got), True)
    else:
        t.check("strace's command line", line[0].startswith("line strace -f -ttt -T -yy -s 96 -o ") and line[0].endswith(" -- sh -c './app' ;; pending 0"), True)
        t.check("its trace opened", any(l.startswith("Trace: strace-app-") for l in got), True)
    t.check("the command ran, in the folder", open(t.path("ran.txt")).read().strip() if os.path.exists(t.path("ran.txt")) else None, os.path.realpath(t.path("proj")))


def test_fs_usage_stopped_by_ctrl_c(t):
    # The command line's own: Ctrl+C in its terminal ends the command, and
    # fs_usage with it, which sudo runs in a session of its own (so only the
    # command line's pkill reaches it).
    if not shutil.which("pkill"):
        t.skip("pkill is not here")
    systrace_setup(t)
    t.write("bin/sudo", """#!/usr/bin/env python3
import subprocess, sys
a = sys.argv[1:]
if a == ["-v"]:
    sys.exit(0)
a = a[1:]
sys.exit(subprocess.call(a) if a[0] == "pkill" else subprocess.Popen(a, start_new_session=True).wait())
""", 0o755)
    pids = t.path("pids")
    t.write("bin/fs_usage", "#!/bin/sh\necho $$ >%s\nexec python3 %s\n" % (pids, t.write("fs_usage.py", FAKE_FS_USAGE % FS_USAGE_LINES)), 0o755)
    program = os.path.join(os.path.dirname(t.binary), "blit_systrace_test")
    going = t.path("going")
    t.write("proj/long", "#!/bin/sh\necho >%s\nexec sleep 30\n" % going, 0o755)
    line = subprocess.run([program, "fs_usage", t.path("proj/out.txt"), "cd %s && ./long" % t.path("proj")], stdout=subprocess.PIPE, text=True, check=True).stdout.strip()
    t.check("the program watched: the one after the cd", " -f exec long > " in line, True)
    p = subprocess.Popen(["sh", "-c", line], env=dict(os.environ, **t.env), start_new_session=True,
                         preexec_fn=lambda: signal.signal(signal.SIGINT, signal.SIG_DFL))  # (as a terminal has it, whatever these tests were run by)
    until = time.time() + 20
    while time.time() < until and not (os.path.exists(going) and os.path.getsize(t.path("proj/out.txt"))):
        time.sleep(0.05)
    os.killpg(p.pid, signal.SIGINT)
    t.check("Ctrl+C: ended, as interrupted", p.wait(20) in (130, -signal.SIGINT), True)  # (its shell by a status or by the signal, as each does)
    with open(pids) as f:
        pid = int(f.read())
    try:
        os.kill(pid, 0)
        left = True
        os.kill(pid, signal.SIGKILL)
    except ProcessLookupError:
        left = False
    t.check("and fs_usage is not left running", left, False)


def test_real_strace(t):
    # The real strace, where there is one (Linux): a command's processes.
    if t.mac:
        t.skip("strace is Linux's")
    t.tool("strace")
    setup(t)
    t.write("proj/hello.txt", "hello\n")
    got = t.once("workdir:%s;frame;command:Trace a command's system calls…;key:ctrl+U;text:cat hello.txt;key:Return;systracewait;frame;tracedump;timebusdump" % t.path("proj"), size="1400x900")
    labels = [label(l) for l in got if label(l)]
    t.check("cat's process, named by the programs it ran (sh, which ran cat)", any(l.startswith("▾ sh → cat ") for l in labels), True)
    t.check("on the time bus by the wall clock", "linked, known" in bus_line(got, "Trace: strace-cat-"), True)


def test_bpftrace_plotted(t):
    # "Plot a bpftrace program's numbers…" (Linux): its maps and printf's
    # numbers as they come, each a variable of a plot that a wave tab
    # follows, on the time bus by the wall clock. (The program has no ';':
    # a script's verbs are apart by them.)
    if t.mac:
        t.skip("bpftrace is Linux's")
    systrace_setup(t)
    got = t.once("workdir:%s;frame;command:Plot a bpftrace program's numbers…;key:ctrl+U;text:kprobe:vfs_read { @reads = count() };key:Return;systracewait;wavewait;frame;systracedump;timebusdump" % t.path("proj"), size="1400x900")
    dump = [l for l in got if l.startswith("line ")]
    cmd = dump[0].split(" ;; ")[0]
    t.check("its command line: as root, its JSON to a file", cmd.startswith("line sudo bpftrace -f json -o ") and cmd.endswith(" -e 'kprobe:vfs_read { @reads = count() }'"), True)
    t.check("the plot's variables, as they came", dump[0].split(" ;; ")[2:], ["plot reads lat size by_bash by_cat", "lines 4"])
    t.check("what it said", any("bpftrace: Attached 2 probes" in l for l in got), True)
    t.check("its wave tab on the time bus, its clock known", "linked, known" in bus_line(got, "bpftrace plot"), True)

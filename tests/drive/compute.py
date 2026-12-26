"""The Compute tab (compute.cpp): a rocprof-compute analysis database
(`rocprof-compute analyze --output-format db`) opened in a table tab as
rocprof-compute's report: its heading, the kernel list with each one's
share, every block of metrics as metric_definition groups them, in the
report's order; a kernel chosen and the blocks following it; number keys,
] and [ through the blocks; K a metric's description; y copies; Backspace
its tables and back; `:` SQL; an unknown schema said; here and on another
machine (tests/fake-ssh.sh stands in for ssh). The database is made here
from rocprof-compute's published schema (src/utils/analysis_orm.py, 2.5.0).
Nsight Compute's reports in the same tab (ncureport.cpp), made by
blit_ncureport_test.
"""

import json
import os
import sqlite3
import subprocess

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"

SCHEMA = (
    "CREATE TABLE compute_workload (workload_id INTEGER PRIMARY KEY, name VARCHAR, sub_name VARCHAR, sys_info_extdata JSON, roofline_bench_extdata JSON, profiling_config_extdata JSON, memory_chart_layout_extdata JSON)",
    "CREATE TABLE compute_metric_definition (metric_uuid INTEGER PRIMARY KEY, workload_id INTEGER, name VARCHAR, metric_id VARCHAR, description TEXT, table_name VARCHAR, sub_table_name VARCHAR, unit VARCHAR)",
    "CREATE TABLE compute_kernel (kernel_uuid INTEGER PRIMARY KEY, workload_id INTEGER, kernel_name VARCHAR, short_name VARCHAR)",
    "CREATE TABLE compute_dispatch (dispatch_uuid INTEGER PRIMARY KEY, kernel_uuid INTEGER, dispatch_id INTEGER, gpu_id INTEGER, start_timestamp INTEGER, end_timestamp INTEGER)",
    "CREATE TABLE compute_kernel_metric_value (value_uuid INTEGER PRIMARY KEY, metric_uuid INTEGER, kernel_uuid INTEGER, value_name VARCHAR, value FLOAT)",
    "CREATE TABLE compute_workload_metric_value (value_uuid INTEGER PRIMARY KEY, metric_uuid INTEGER, workload_id INTEGER, value_name VARCHAR, value FLOAT)",
    "CREATE TABLE compute_kernel_roofline_data (roofline_uuid INTEGER PRIMARY KEY, kernel_uuid INTEGER, total_flops FLOAT, l0_cache_data FLOAT, l1_cache_data FLOAT, l2_cache_data FLOAT, hbm_cache_data FLOAT, lds_cache_data FLOAT)",
    "CREATE TABLE compute_metadata (id INTEGER PRIMARY KEY, compute_version VARCHAR, git_version VARCHAR, schema_version VARCHAR)",
)

# (metric_id, name, table, sub-table, unit, description, the workload's values, vector_add's, reduce_sum's)
METRICS = (
    ("2.1.0", "VALU FLOPs", "System Speed-of-Light", "Speed-of-Light", "Gflop", "The total floating-point operations executed per second on the VALU.",
     {"Avg": 1234.5, "Peak": 163400, "Percent of Peak": 0.76}, {"Avg": 1500.25, "Peak": 163400, "Percent of Peak": 0.92}, {"Avg": 440, "Peak": 163400, "Percent of Peak": 0.27}),
    ("2.1.10", "HBM Bandwidth", "System Speed-of-Light", "Speed-of-Light", "Gb/s", "The rate of data moved between HBM and the L2.",
     {"Avg": 4200.5, "Peak": 5300, "Percent of Peak": 79.25}, {"Avg": 4900, "Peak": 5300, "Percent of Peak": 92.45}, {"Avg": 2100, "Peak": 5300, "Percent of Peak": 39.62}),
    ("2.1.2", "L2 Cache Hit Rate", "System Speed-of-Light", "Speed-of-Light", "Pct", "Hits over requests to the L2.",
     {"Avg": 61.5, "Peak": 100, "Percent of Peak": 61.5}, {"Avg": 55, "Peak": 100, "Percent of Peak": 55}, {"Avg": 81, "Peak": 100, "Percent of Peak": 81}),
    ("7.1.0", "Grid Size", "Wavefront", "Wavefront Launch Stats", "Work Items", "The total number of work-items in the dispatch.",
     {"Avg": 1048576, "Min": 1024, "Max": 4194304}, {"Avg": 4194304, "Min": 4194304, "Max": 4194304}, {"Avg": 1024, "Min": 1024, "Max": 1024}),
    ("10.1.0", "VALU", "Compute Units - Instruction Mix", "Overall Instruction Mix", "Instr per wave", "Vector ALU instructions per wavefront.",
     {"Avg": 12.0, "Min": 4, "Max": 20}, {"Avg": 20, "Min": 20, "Max": 20}, {"Avg": 4, "Min": 4, "Max": 4}),
    ("10.1.1", "SALU", "Compute Units - Instruction Mix", "Overall Instruction Mix", "Instr per wave", "",
     {"Avg": 3.5, "Min": 2, "Max": 5}, {"Avg": 5, "Min": 5, "Max": 5}, {"Avg": 2, "Min": 2, "Max": 2}),
)


# The roofline benchmark's ceilings on an MI300X (roofline_bench_extdata: GB/s, GFLOP/s).
ROOF = {"HBMBw": 4300.5, "MALLBw": 9800, "L2Bw": 14500, "L1Bw": 34000, "LDSBw": 65000,
        "FP32Flops": 81700, "FP64Flops": 81700, "FP16Flops": 163400, "I8Ops": 0,
        "MFMAF16Flops": 1307400, "MFMAF32Flops": 163400, "MFMAI8Ops": 2614900}


# A memory chart layout as rocprof-compute stores it (src/memory_chart/README.md),
# laid out as its gfx942 layout is: the compute list, two stacked panels, L2, the
# fabric with xGMI above it; grouped inline arrows, stacked ones, one up.
LAYOUT = {
    "archs": ["gfx942"], "description": "CU, L1s, L2, Data Fabric; xGMI above the fabric.", "version": "1.0.0",
    "scope": {"labels": ["GPU (XCD)", "Fabric"], "split": "fabric"},
    "blocks": [
        {"id": "cu", "title": "Compute Units", "column": 0, "row": 0, "order": 0, "style": "list",
         "content": [{"metric_id": "3.1.0", "title": "Wave Occ", "category": "util", "bar": False}]},
        {"id": "vl1d", "title": "VL1D", "column": 1, "row": 0, "order": 0, "style": "panel",
         "content": [{"metric_id": "3.1.3", "title": "Hit", "category": "hit", "bar": True}]},
        {"id": "lds", "title": "LDS", "column": 1, "row": 0, "order": 1, "style": "panel",
         "content": [{"metric_id": "3.1.4", "title": "Util", "category": "util", "bar": True}]},
        {"id": "l2", "title": "L2", "column": 2, "row": 0, "order": 0, "style": "panel",
         "content": [{"metric_id": "3.1.6", "title": "Hit", "category": "hit", "bar": True}]},
        {"id": "fabric", "title": "Data Fabric", "column": 3, "row": 0, "order": 0, "style": "panel"},
        {"id": "xgmi", "title": "xGMI", "column": 3, "row": -1, "style": "panel"},
    ],
    "arrows": [
        {"from": "cu", "to": "vl1d", "direction": "backward", "metric_id": "3.1.1", "title": "Read", "category": "read", "style": "inline", "group": "Buffer Request"},
        {"from": "cu", "to": "vl1d", "direction": "forward", "metric_id": "3.1.2", "title": "Write", "category": "write", "style": "inline", "group": "Buffer Request"},
        {"from": "cu", "to": "lds", "direction": "both", "metric_id": "3.1.5", "title": "Instr", "category": "neutral", "style": "inline"},
        {"from": "vl1d", "to": "l2", "direction": "backward", "metric_id": "3.1.7", "title": "Read BW", "category": "read", "style": "stacked"},
        {"from": "l2", "to": "fabric", "direction": "backward", "metric_id": "3.1.8", "title": "Read BW", "category": "read", "style": "stacked"},
        {"from": "fabric", "to": "xgmi", "direction": "backward", "metric_id": "3.1.9", "title": "Read BW", "category": "read", "style": "inline"},
    ],
}
# (metric_id, name, unit, the workload's value, vector_add's)
CHART = (("3.1.0", "Wave Occupancy", "Wavefronts", 1210, 1500), ("3.1.1", "VL1D Rd", "Requests", 512, 600), ("3.1.2", "VL1D Wr", "Requests", 256, 300),
         ("3.1.3", "VL1D Hit", "Pct", 12.5, 10), ("3.1.4", "LDS Util", "Pct", 0, 0), ("3.1.5", "LDS Req", "Requests", 0, 0),
         ("3.1.6", "L2 Hit", "Pct", 48.25, 40), ("3.1.7", "L2 Rd BW", "Gb/s", 3900.5, 4100), ("3.1.8", "Fabric Rd BW", "Gb/s", 3800, 4000),
         ("3.1.9", "xGMI Rd BW", "Gb/s", 0, 0))


def make_analysis(path, schema="2.5.0", workload=True, roofline=True, layout=True, short_names=True, percent=True, name="vadd"):
    db = sqlite3.connect(path)
    for q in SCHEMA:
        if not short_names:  # (schema 2.2.0, rocprof-compute 3.9.0's: no short_name, no layout)
            q = q.replace(", short_name VARCHAR", "").replace(", memory_chart_layout_extdata JSON", "")
        db.execute(q)
    db.execute("INSERT INTO compute_metadata VALUES (1, '3.10.0', 'abc123', ?)", (schema,))
    if workload:
        info = {"gpu_model": "MI300X", "gpu_arch": "gfx942", "compute_partition": "SPX", "memory_partition": "NPS1", "rocm_version": "10.2.0"}
        roof = json.dumps(ROOF) if roofline else None
        db.execute("INSERT INTO compute_workload (workload_id, name, sub_name, sys_info_extdata, roofline_bench_extdata) VALUES (1, ?, 'MI300X', ?, ?)", (name, json.dumps(info), roof))
        if roofline:
            # (Performance in GFLOP/s, then FLOPs per byte at L0, L1, L2, HBM and LDS: none at L0, as on MI300)
            db.execute("INSERT INTO compute_kernel_roofline_data VALUES (1, 1, 1500.25, NULL, 0.5, 0.25, 0.083, NULL)")
            db.execute("INSERT INTO compute_kernel_roofline_data VALUES (2, 2, 440, NULL, 4.0, 2.0, 0.5, 8.0)")
        if short_names:
            db.execute("INSERT INTO compute_kernel VALUES (1, 1, 'vector_add(float const*, float const*, float*, int)', 'vector_add')")
            db.execute("INSERT INTO compute_kernel VALUES (2, 1, 'reduce_sum(float const*, float*, int)', NULL)")
        else:
            db.execute("INSERT INTO compute_kernel VALUES (1, 1, 'vector_add(float const*, float const*, float*, int)')")
            db.execute("INSERT INTO compute_kernel VALUES (2, 1, 'reduce_sum(float const*, float*, int)')")
        if layout and short_names:
            db.execute("UPDATE compute_workload SET memory_chart_layout_extdata = ?", (json.dumps(LAYOUT),))
        for i, (k, ns) in enumerate(((1, 1000), (1, 2000), (1, 3000), (2, 2000))):
            db.execute("INSERT INTO compute_dispatch VALUES (?, ?, ?, 0, ?, ?)", (i + 1, k, i + 1, 10_000 * i, 10_000 * i + ns))
        for u, (mid, name, table, sub, unit, desc, wv, k1, k2) in enumerate(METRICS):
            db.execute("INSERT INTO compute_metric_definition VALUES (?, 1, ?, ?, ?, ?, ?, ?)", (u + 1, name, mid, desc, table, sub, unit))
            for vn, val in wv.items():
                if vn == "Percent of Peak" and not percent:
                    continue
                db.execute("INSERT INTO compute_workload_metric_value (metric_uuid, workload_id, value_name, value) VALUES (?, 1, ?, ?)", (u + 1, vn, val))
            for kid, vals in ((1, k1), (2, k2)):
                for vn, val in vals.items():
                    if vn == "Percent of Peak" and not percent:
                        continue
                    db.execute("INSERT INTO compute_kernel_metric_value (metric_uuid, kernel_uuid, value_name, value) VALUES (?, ?, ?, ?)", (u + 1, kid, vn, val))
        for i, (mid, name, unit, wv, kv) in enumerate(CHART):
            u = 100 + i
            db.execute("INSERT INTO compute_metric_definition VALUES (?, 1, ?, ?, ?, 'Memory Chart', 'Memory Chart', ?)", (u, name, mid, name + ", as the chart shows it.", unit))
            db.execute("INSERT INTO compute_workload_metric_value (metric_uuid, workload_id, value_name, value) VALUES (?, 1, 'Value', ?)", (u, wv))
            db.execute("INSERT INTO compute_kernel_metric_value (metric_uuid, kernel_uuid, value_name, value) VALUES (?, 1, 'Value', ?)", (u, kv))
    db.commit()
    db.close()
    return path


# The tables' own ids, each made anew in a merged database (as
# `analyze -p A -p B` numbers them: every workload's rows after the last's).
IDS = {"compute_workload": ("workload_id",), "compute_metric_definition": ("metric_uuid", "workload_id"), "compute_kernel": ("kernel_uuid", "workload_id"),
       "compute_dispatch": ("dispatch_uuid", "kernel_uuid"), "compute_kernel_metric_value": ("value_uuid", "metric_uuid", "kernel_uuid"),
       "compute_workload_metric_value": ("value_uuid", "metric_uuid", "workload_id"), "compute_kernel_roofline_data": ("roofline_uuid", "kernel_uuid")}
KEY = {"workload_id": "compute_workload", "metric_uuid": "compute_metric_definition", "kernel_uuid": "compute_kernel", "dispatch_uuid": "compute_dispatch",
       "value_uuid": None, "roofline_uuid": "compute_kernel_roofline_data"}


def merge_analyses(path, parts):
    """One database of several workloads, as `analyze -p A -p B` writes
    it: parts is [(database, workload name)], the baseline first."""
    out = sqlite3.connect(path)
    for q in SCHEMA:
        out.execute(q)
    out.execute("INSERT INTO compute_metadata VALUES (1, '3.10.0', 'abc123', '2.5.0')")
    base = {k: 0 for k in KEY}
    for db_path, name in parts:
        src = sqlite3.connect(db_path)
        most = dict(base)
        for table, ids in IDS.items():
            cols = [r[1] for r in src.execute("PRAGMA table_info(%s)" % table)]
            for row in src.execute("SELECT * FROM %s" % table):
                row = list(row)
                for c in ids:
                    i = cols.index(c)
                    off = base["value_uuid"] if c == "value_uuid" else base[c]
                    row[i] = row[i] + off
                    if c == ids[0]:
                        most[c] = max(most[c], row[i])
                if table == "compute_workload":
                    row[cols.index("name")] = name
                out.execute("INSERT INTO %s (%s) VALUES (%s)" % (table, ",".join(cols), ",".join("?" * len(cols))), row)
        base = most
        src.close()
    out.commit()
    out.close()
    return path


def make_compared(path, before="vadd-before", after="vadd"):
    """Two workloads, `before` the baseline: its dispatches twice as long,
    VALU FLOPs half, the L2's hit rate a little lower (a small change)."""
    a = make_analysis(path + ".a.db")
    b = make_analysis(path + ".b.db")
    db = sqlite3.connect(a)
    db.execute("UPDATE compute_dispatch SET end_timestamp = start_timestamp + 2 * (end_timestamp - start_timestamp)")
    for table in ("compute_kernel_metric_value", "compute_workload_metric_value"):
        db.execute("UPDATE %s SET value = value / 2 WHERE value_name = 'Avg' AND metric_uuid = 1" % table)
        db.execute("UPDATE %s SET value = value - 0.5 WHERE value_name = 'Avg' AND metric_uuid = 3" % table)
    db.commit()
    db.close()
    merge_analyses(path, [(a, before), (b, after)])
    os.remove(a)
    os.remove(b)
    return path


def run(t, script, path, size="1400x900", **kw):
    return " ;; ".join(l for l in t.once(script, path, size=size, **kw) if not l.startswith("["))


def test_opening(t):
    t.init(INIT)
    p = make_analysis(t.path("rocprof_compute_vadd.db"))
    t.check("an analysis database: the Compute tab, its heading", run(t, "tablewait;frame;tabledump", p),
            "compute vadd | MI300X gfx942 SPX NPS1 | ROCm 10.2.0 | rocprof-compute 3.10.0 schema 2.5.0 | kernels 2 dispatches 4 8 µs | kernel All kernels | list | at 2.1.0 VALU FLOPs Avg 1,234.50 Peak 163,400 Percent of Peak 0.8% Gflop")
    t.check("its tab's name", run(t, "tablewait;frame;tabsdump", p), "Compute: vadd")
    t.check("the kernels, the most time first, each one's share", run(t, "tablewait;tabledump:kernels", p),
            "All kernels 4 8 µs 100.0% | vector_add 3 6 µs 75.0% | reduce_sum(float const*, float*, int) 1 2 µs 25.0%")
    t.check("every block, in the report's order (2.1.10 after 2.1.2)", run(t, "tablewait;tabledump:blocks", p),
            "2 System Speed-of-Light / Speed-of-Light 3 | 3 Memory Chart | 3 Memory Chart 10 | 4 Roofline | 7 Wavefront / Wavefront Launch Stats 1 | 10 Compute Units - Instruction Mix / Overall Instruction Mix 2")
    t.check("a block whole: its columns as the database names its values", run(t, "tablewait;tabledump:block", p),
            "2 System Speed-of-Light / Speed-of-Light | Avg, Peak, Percent of Peak | 2.1.0 VALU FLOPs Avg 1,234.50 Peak 163,400 Percent of Peak 0.8% Gflop"
            " | 2.1.2 L2 Cache Hit Rate Avg 61.50 Peak 100 Percent of Peak 61.5% Pct | 2.1.10 HBM Bandwidth Avg 4,200.50 Peak 5,300 Percent of Peak 79.2% Gb/s")


def test_choosing(t):
    t.init(INIT)
    p = make_analysis(t.path("rocprof_compute_vadd.db"))
    got = run(t, "tablewait;key:j;tablewait;tabledump;key:j;tablewait;tabledump;key:g;key:g;tablewait;tabledump", p)
    t.check("j: a kernel, and the blocks follow it; gg: all kernels again", " ;; ".join(l.split(" | ", 5)[5] for l in got.split(" ;; ")),
            "kernel vector_add | list | at 2.1.0 VALU FLOPs Avg 1,500.25 Peak 163,400 Percent of Peak 0.9% Gflop"
            " ;; kernel reduce_sum(float const*, float*, int) | list | at 2.1.0 VALU FLOPs Avg 440 Peak 163,400 Percent of Peak 0.3% Gflop"
            " ;; kernel All kernels | list | at 2.1.0 VALU FLOPs Avg 1,234.50 Peak 163,400 Percent of Peak 0.8% Gflop")
    got = run(t, "tablewait;key:Tab;key:j;tabledump;key:7;tabledump;key:];tabledump;key:[;key:[;tabledump;key:shift+G;tabledump;key:9;tabledump", p)
    t.check("Tab: the blocks; j a metric, a number its block, ] and [ the next and last, G the end", " ;; ".join(l.split(" | ")[-1] for l in got.split(" ;; ")),
            "at 2.1.2 L2 Cache Hit Rate Avg 61.50 Peak 100 Percent of Peak 61.5% Pct ;; at 7.1.0 Grid Size Avg 1,048,576 Min 1,024 Max 4,194,304 Work Items"
            " ;; at 10.1.0 VALU Avg 12 Min 4 Max 20 Instr per wave ;; at the roofline"
            " ;; at 10.1.1 SALU Avg 3.50 Min 2 Max 5 Instr per wave ;; No block 9")
    got = run(t, "tablewait;key:Tab;key:shift+K;tabledump:desc;key:Escape;tabledump:desc;key:shift+G;key:shift+K;tabledump:desc", p)
    t.check("K: the metric's description from the database; Esc hides it", got,
            "2.1.0 VALU FLOPs / The total floating-point operations executed per second on the / VALU. ;; no description shown ;; 10.1.1 SALU / No description in the database")
    got = run(t, "tablewait;key:Tab;key:y;tabledump:clip;key:Tab;key:j;key:y;tabledump:clip", p)
    t.check("y: the metric's row, or the kernel's whole name", got,
            "copied: 2.1.0 VALU FLOPs Avg 1,234.50 Peak 163,400 Percent of Peak 0.8% Gflop ;; copied: vector_add(float const*, float const*, float*, int)")


def roof(got):
    return " ;; ".join(l.split(" | first mark at")[0] for l in got.split(" ;; "))


def test_roofline(t):
    t.init(INIT)
    p = make_analysis(t.path("rocprof_compute_vadd.db"))
    got = run(t, "tablewait;key:4;frame;tablewait;tabledump:roof", p)
    t.check("4: the roofline, its ceilings for FP32 (MALL measured, not drawn), a point per kernel per level", roof(got),
            "roofline x 0.01..1000 y 43.01..490k | HBM 4300 GB/s, L2 14.5k GB/s, L1 34k GB/s, LDS 65k GB/s, VALU FP32 81.7k GFLOP/s, MFMA FP32 163k GFLOP/s | levels HBM L2 L1 LDS | marks 7")
    got = run(t, "tablewait;key:4;frame;tablewait;key:j;tablewait;frame;tablewait;tabledump:roof;tabledump;key:j;tablewait;frame;tabledump:roof", p)
    t.check("j/k on it: a kernel, its points ringed and read out, the blocks following it", roof(got),
            "roofline x 0.01..1000 y 43.01..490k | HBM 4300 GB/s, L2 14.5k GB/s, L1 34k GB/s, LDS 65k GB/s, VALU FP32 81.7k GFLOP/s, MFMA FP32 163k GFLOP/s | levels HBM L2 L1 LDS | marks 7 | vector_add · HBM 0.083 FLOP/byte · 1500 GFLOP/s | vector_add · L2 0.25 FLOP/byte · 1500 GFLOP/s | vector_add · L1 0.5 FLOP/byte · 1500 GFLOP/s ;; compute vadd | MI300X gfx942 SPX NPS1 | ROCm 10.2.0 | rocprof-compute 3.10.0 schema 2.5.0 | kernels 2 dispatches 4 8 µs | kernel vector_add | blocks | at the roofline ;; roofline x 0.01..1000 y 43.01..490k | HBM 4300 GB/s, L2 14.5k GB/s, L1 34k GB/s, LDS 65k GB/s, VALU FP32 81.7k GFLOP/s, MFMA FP32 163k GFLOP/s | levels HBM L2 L1 LDS | marks 7 | reduce_sum(float const*, float*, int) · HBM 0.5 FLOP/byte · 440 GFLOP/s | reduce_sum(float const*, float*, int) · L2 2 FLOP/byte · 440 GFLOP/s | reduce_sum(float const*, float*, int) · L1 4 FLOP/byte · 440 GFLOP/s | reduce_sum(float const*, float*, int) · LDS 8 FLOP/byte · 440 GFLOP/s")
    got = run(t, "tablewait;key:4;frame;tablewait;key:l;frame;tablewait;tabledump:roof;key:t;frame;tablewait;tabledump:roof;key:t;frame;tablewait;tabledump:roof;key:t;frame;tablewait;tabledump:roof;key:t;frame;tablewait;tabledump", p)
    t.check("l: one level of points; t: the data types the benchmark measured", roof(got),
            "roofline x 0.01..1000 y 43.01..490k | HBM 4300 GB/s, L2 14.5k GB/s, L1 34k GB/s, LDS 65k GB/s, VALU FP32 81.7k GFLOP/s, MFMA FP32 163k GFLOP/s | levels HBM | marks 2 ;; roofline x 0.01..1000 y 43.01..245k | HBM 4300 GB/s, L2 14.5k GB/s, L1 34k GB/s, LDS 65k GB/s, VALU FP64 81.7k GFLOP/s | levels HBM | marks 2 ;; roofline x 0.01..1000 y 43.01..3.92M | HBM 4300 GB/s, L2 14.5k GB/s, L1 34k GB/s, LDS 65k GB/s, VALU FP16 163k GFLOP/s, MFMA FP16 1.31M GFLOP/s | levels HBM | marks 2 ;; roofline x 0.01..1000 y 43.01..7.84M | HBM 4300 GB/s, L2 14.5k GB/s, L1 34k GB/s, LDS 65k GB/s, MFMA I8 2.61M GOP/s | levels HBM | marks 2 ;; compute vadd | MI300X gfx942 SPX NPS1 | ROCm 10.2.0 | rocprof-compute 3.10.0 schema 2.5.0 | kernels 2 dispatches 4 8 µs | kernel All kernels | blocks | at the roofline")
    at = run(t, "tablewait;key:4;frame;tablewait;tabledump:roof", p).split(" | first mark at ")[1]
    got = run(t, "tablewait;key:4;frame;tablewait;mouse:%s;frame;tabledump:roof;click:%s;frame;tablewait;tabledump" % (at, at), p)
    t.check("the pointer on a point: read out; a click: its kernel chosen", roof(got),
            "roofline x 0.01..1000 y 43.01..490k | HBM 4300 GB/s, L2 14.5k GB/s, L1 34k GB/s, LDS 65k GB/s, VALU FP32 81.7k GFLOP/s, MFMA FP32 163k GFLOP/s | levels HBM L2 L1 LDS | marks 7 | pointer vector_add · HBM 0.083 FLOP/byte · 1500 GFLOP/s ;; compute vadd | MI300X gfx942 SPX NPS1 | ROCm 10.2.0 | rocprof-compute 3.10.0 schema 2.5.0 | kernels 2 dispatches 4 8 µs | kernel vector_add | blocks | at the roofline | vector_add · HBM 0.083 FLOP/byte · 1500 GFLOP/s")
    q = make_analysis(t.path("noroof.db"), roofline=False)
    got = run(t, "tablewait;tabledump:blocks;key:4;tabledump;tabledump:roof", q)
    t.check("no roofline in it: no block 4", got,
            "2 System Speed-of-Light / Speed-of-Light 3 | 3 Memory Chart | 3 Memory Chart 10 | 7 Wavefront / Wavefront Launch Stats 1 | 10 Compute Units - Instruction Mix / Overall Instruction Mix 2 ;; compute vadd | MI300X gfx942 SPX NPS1 | ROCm 10.2.0 | rocprof-compute 3.10.0 schema 2.5.0 | kernels 2 dispatches 4 8 µs | kernel All kernels | list | at 2.1.0 VALU FLOPs Avg 1,234.50 Peak 163,400 Percent of Peak 0.8% Gflop | No block 4 ;; no roofline")


def test_memory_chart(t):
    t.init(INIT)
    p = make_analysis(t.path("rocprof_compute_vadd.db"))
    got = run(t, "tablewait;key:3;frame;tablewait;frame;tablewait;tabledump;tabledump:chart items", p)
    t.check("3: the memory chart from its layout, every metric and arrow in the chart's order", got,
            "compute vadd | MI300X gfx942 SPX NPS1 | ROCm 10.2.0 | rocprof-compute 3.10.0 schema 2.5.0 | kernels 2 dispatches 4 8 µs | kernel All kernels | blocks | at the memory chart ;; memory chart CU, L1s, L2, Data Fabric; xGMI above the fabric. | blocks 6 arrows 6 items 10 | Compute Units Wave Occ 1,210 Wavefronts | Compute Units to VL1D Buffer Request Read 512 Requests | Compute Units to VL1D Buffer Request Write 256 Requests | Compute Units to LDS Instr 0 Requests | VL1D Hit 12.5% | LDS Util 0.0% | VL1D to L2 Read BW 3,900.50 Gb/s | L2 Hit 48.2% | L2 to Data Fabric Read BW 3,800 Gb/s | Data Fabric to xGMI Read BW 0 Gb/s")
    got = run(t, "tablewait;key:3;frame;tablewait;key:j;key:j;tabledump:chart;key:shift+K;tabledump:desc;key:Escape;key:Return;tabledump", p)
    t.check("j/k its items, K one's description, Enter its row in block 3's table", got,
            "memory chart CU, L1s, L2, Data Fabric; xGMI above the fabric. | blocks 6 arrows 6 items 10 | chosen Compute Units to VL1D Buffer Request Write 256 Requests ;; 3.1.2 VL1D Wr / VL1D Wr, as the chart shows it. ;; compute vadd | MI300X gfx942 SPX NPS1 | ROCm 10.2.0 | rocprof-compute 3.10.0 schema 2.5.0 | kernels 2 dispatches 4 8 µs | kernel All kernels | blocks | at 3.1.2 VL1D Wr Value 256 Requests")
    got = run(t, "tablewait;key:j;tablewait;key:3;frame;tablewait;frame;tablewait;tabledump:chart items", p)
    t.check("a kernel chosen: its values", got,
            "memory chart CU, L1s, L2, Data Fabric; xGMI above the fabric. | blocks 6 arrows 6 items 10 | Compute Units Wave Occ 1,500 Wavefronts | Compute Units to VL1D Buffer Request Read 600 Requests | Compute Units to VL1D Buffer Request Write 300 Requests | Compute Units to LDS Instr 0 Requests | VL1D Hit 10.0% | LDS Util 0.0% | VL1D to L2 Read BW 4,100 Gb/s | L2 Hit 40.0% | L2 to Data Fabric Read BW 4,000 Gb/s | Data Fabric to xGMI Read BW 0 Gb/s")
    q = make_analysis(t.path("nolayout.db"), layout=False)
    got = run(t, "tablewait;tabledump:blocks;tabledump:chart", q)
    t.check("no layout in it: block 3 as a table", got,
            "2 System Speed-of-Light / Speed-of-Light 3 | 3 Memory Chart 10 | 4 Roofline | 7 Wavefront / Wavefront Launch Stats 1 | 10 Compute Units - Instruction Mix / Overall Instruction Mix 2 ;; no memory chart")
    # (A layout that is no chart: a block whose parents go round without it, one whose parent's parent is not there.)
    for why, parents in (("its layout's blocks hold each other", {"cu": "vl1d", "vl1d": "lds", "lds": "vl1d"}), ("a block's parent is not in its layout", {"cu": "vl1d", "vl1d": "gone"})):
        blocks = [dict(b, parent=parents[b["id"]]) if b["id"] in parents else b for b in LAYOUT["blocks"]]
        db = sqlite3.connect(q)
        db.execute("UPDATE compute_workload SET memory_chart_layout_extdata = ?", (json.dumps(dict(LAYOUT, blocks=blocks)),))
        db.commit()
        db.close()
        t.check(why + ": block 3 as a table", run(t, "tablewait;tabledump:chart", q), "no memory chart: Block 3 as a table: " + why)


def test_no_tables(t):
    # An analysis with a roofline and a memory chart and not one metric: its
    # pictures, and no block's table asked for.
    t.init(INIT)
    p = make_analysis(t.path("pictures.db"))
    db = sqlite3.connect(p)
    for table in ("compute_metric_definition", "compute_kernel_metric_value", "compute_workload_metric_value"):
        db.execute("DELETE FROM " + table)
    db.commit()
    db.close()
    got = run(t, "tablewait;frame;tabledump:blocks;key:Tab;key:j;key:y;key:shift+K;key:t;key:shift+G;key:Return;frame;tabledump", p)
    t.check("its pictures alone, walked over", [got.split(" ;; ")[0], got.split(" | ")[-1]], ["3 Memory Chart | 4 Roofline", "at the roofline"])


def test_schema_2_2(t):
    # (rocprof-compute 3.9.0, ROCm 10.1: schema 2.2.0, no short_name, no
    # memory chart layout, no Percent of Peak stored: worked out from Avg and Peak)
    t.init(INIT)
    p = make_analysis(t.path("old.db"), schema="2.2.0", short_names=False, percent=False)
    got = run(t, "tablewait;frame;tabledump;tabledump:kernels;tabledump:chart", p)
    t.check("an older analysis: read, its kernels by their names, percent of peak worked out", got,
            "compute vadd | MI300X gfx942 SPX NPS1 | ROCm 10.2.0 | rocprof-compute 3.10.0 schema 2.2.0 | kernels 2 dispatches 4 8 µs | kernel All kernels | list | at 2.1.0 VALU FLOPs Avg 1,234.50 Peak 163,400 Percent of Peak 0.8% Gflop ;; All kernels 4 8 µs 100.0% | vector_add(float const*, float const*, float*, int) 3 6 µs 75.0% | reduce_sum(float const*, float*, int) 1 2 µs 25.0% ;; no memory chart")


def test_compared(t):
    t.init(INIT)
    p = make_compared(t.path("vadd-vs-before.db"))
    head = "compute vadd | MI300X gfx942 SPX NPS1 | ROCm 10.2.0 | rocprof-compute 3.10.0 schema 2.5.0 | kernels 2 dispatches 4 8 µs"
    t.check("two workloads (analyze -p A -p B): the last, against the first as its baseline", run(t, "tablewait;frame;tabledump", p),
            head + " | against vadd-before 16 µs −50.0% | kernel All kernels | list | at 2.1.0 VALU FLOPs Avg 1,234.50 Peak 163,400 Percent of Peak 0.8% Gflop | baseline 617.25 +100.0% (changed)")
    t.check("its tab's name", run(t, "tablewait;frame;tabsdump", p), "Compute: vadd")
    t.check("each kernel's time and the baseline's, matched by name", run(t, "tablewait;tabledump:kernels", p),
            "All kernels 4 8 µs 100.0% was 16 µs −50.0% | vector_add 3 6 µs 75.0% was 12 µs −50.0% | reduce_sum(float const*, float*, int) 1 2 µs 25.0% was 4 µs −50.0%")
    t.check("a block: each metric's baseline and change, one under 2% not a change", run(t, "tablewait;frame;tabledump:block", p),
            "2 System Speed-of-Light / Speed-of-Light | Avg, Peak, Percent of Peak | 2.1.0 VALU FLOPs Avg 1,234.50 Peak 163,400 Percent of Peak 0.8% Gflop | baseline 617.25 +100.0% (changed)"
            " | 2.1.2 L2 Cache Hit Rate Avg 61.50 Peak 100 Percent of Peak 61.5% Pct | baseline 61 +0.8% | 2.1.10 HBM Bandwidth Avg 4,200.50 Peak 5,300 Percent of Peak 79.2% Gb/s | baseline 4,200.50 +0.0%")
    t.check("a kernel chosen: its values and the baseline's of the same kernel", run(t, "tablewait;key:j;tablewait;frame;tabledump:block", p),
            "2 System Speed-of-Light / Speed-of-Light | Avg, Peak, Percent of Peak | 2.1.0 VALU FLOPs Avg 1,500.25 Peak 163,400 Percent of Peak 0.9% Gflop | baseline 750.12 +100.0% (changed)"
            " | 2.1.2 L2 Cache Hit Rate Avg 55 Peak 100 Percent of Peak 55.0% Pct | baseline 54.50 +0.9% | 2.1.10 HBM Bandwidth Avg 4,900 Peak 5,300 Percent of Peak 92.5% Gb/s | baseline 4,900 +0.0%")
    t.check("t: only what changed, every block without a change left out", run(t, "tablewait;key:t;frame;tabledump:blocks;key:t;tabledump:blocks", p),
            "2 System Speed-of-Light / Speed-of-Light 1 | 3 Memory Chart | 4 Roofline"
            " ;; 2 System Speed-of-Light / Speed-of-Light 3 | 3 Memory Chart | 3 Memory Chart 10 | 4 Roofline | 7 Wavefront / Wavefront Launch Stats 1 | 10 Compute Units - Instruction Mix / Overall Instruction Mix 2")
    got = run(t, "tablewait;key:b;comparewait;frame;finddump;key:Return;tablewait;frame;tabledump;key:b;comparewait;frame;finddump;key:Return;tablewait;frame;tabledump", p)
    t.check("b: compared with another of its workloads, or with none (no folder beside it)", got,
            "pick [] 1 : >No baseline ;; " + head + " | workload 2 of 2 | kernel All kernels | list | at 2.1.0 VALU FLOPs Avg 1,234.50 Peak 163,400 Percent of Peak 0.8% Gflop"
            " ;; pick [] 1 : >vadd-before (in this database) ;; " + head + " | against vadd-before 16 µs −50.0% | kernel All kernels | list | at 2.1.0 VALU FLOPs Avg 1,234.50 Peak 163,400 Percent of Peak 0.8% Gflop | baseline 617.25 +100.0% (changed)")
    os.makedirs(t.path("alone"), exist_ok=True)
    one = make_analysis(t.path("alone", "rocprof_compute_vadd.db"))
    said = "No workload to compare vadd with: none other in its database, and no workload folder beside it in " + t.path("alone")
    t.check("one workload and none beside it: nothing to compare with, said", "messagewait:" in run(t, "tablewait;key:b;comparewait;frame;messagewait:%s" % said, one), False)


def test_compared_with_a_folder_beside_it(t):
    # The workload folders beside a database: each one's GPU read from its
    # sysinfo.csv, a comma in a quoted field and all; and where the
    # database's own is not among them, said under the list.
    t.init(INIT)
    os.makedirs(t.path("b/other/workload"))
    t.write("b/other/workload/sysinfo.csv", 'workload_name,command,gpu_arch,"gpu_model"\nother,"./a, ""b"", c",gfx942,MI300X\n')
    p = make_analysis(t.path("b", "rocprof_compute_vadd.db"))
    got = run(t, "tablewait;key:b;comparewait;frame;finddump;findfoot", p)
    t.check("the folder, with its GPU; and that this one's own is not there", got,
            "pick [] (This database's own workload folder is not beside it) 1 : >other \u00b7 gfx942 ;; This database's own workload folder is not beside it")


def test_tables_and_sql(t):
    t.init(INIT)
    p = make_analysis(t.path("rocprof_compute_vadd.db"))
    got = run(t, "tablewait;key:BackSpace;frame;tabledump;key:BackSpace;frame;tabledump", p)
    t.check("Backspace: its tables; again: the Compute tab", " ;; ".join(l.split(" | cursor")[0] for l in got.split(" ;; ")),
            "rocprof_compute_vadd.db 8 rows 4 cols tables ;; compute vadd | MI300X gfx942 SPX NPS1 | ROCm 10.2.0 | rocprof-compute 3.10.0 schema 2.5.0 | kernels 2 dispatches 4 8 µs | kernel All kernels | list | at 2.1.0 VALU FLOPs Avg 1,234.50 Peak 163,400 Percent of Peak 0.8% Gflop")
    got = run(t, "tablewait;key:shift+semicolon;text:select kernel_name from compute_kernel order by 1;key:Return;tablewait;frame;tabledump", p)
    t.check(": asks the database in SQL", got.split(" | cursor")[0], "rocprof_compute_vadd.db 2 rows 1 cols select kernel_name from compute_kernel order by 1")


def test_not_as_expected(t):
    t.init(INIT)
    p = make_analysis(t.path("new.db"), schema="3.0.0")
    t.check("a schema this reader was not written for: said, and what it knows shown", run(t, "tablewait;frame;tabledump", p).split(" | ")[3],
            "rocprof-compute 3.10.0 schema 3.0.0 (unknown)")
    p = make_analysis(t.path("empty.db"), workload=False)
    got = run(t, "tablewait;frame;tabledump", p)
    t.check("no workload: its tables, and why", got.split(" | cursor")[0] + " | " + got.split(" | ")[-1], "empty.db 8 rows 4 cols tables | Not read as rocprof-compute's analysis: no workload in it")


def test_on_another_machine(t):
    t.init(INIT)
    T = t.path("fake")
    os.makedirs(T + "/work", exist_ok=True)
    make_analysis(T + "/work/rocprof_compute_vadd.db")
    t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": T})
    got = run(t, "remotewait;frame;tablewait;frame;tabledump;key:j;tablewait;tabledump;tabledump:db;key:4;frame;tablewait;frame;tablewait;tabledump:roof", "ssh://box" + T + "/work/rocprof_compute_vadd.db")
    t.check("another machine's analysis, asked there: the kernels, a kernel's values, the roofline", " ;; ".join(l.split(" | ")[5] if l.startswith("compute") else l.split(" | first mark")[0].split(" | ")[0] for l in got.split(" ;; ")),
            "kernel All kernels ;; kernel vector_add ;; database: asked there ;; roofline x 0.01..1000 y 43.01..490k")


def make_reports(t):
    """Two Nsight Compute reports of the same program, made by blit_ncureport_test."""
    os.makedirs(t.path("ncu", "src"), exist_ok=True)
    subprocess.run([os.path.join(os.path.dirname(t.binary), "blit_ncureport_test"), "make", t.path("ncu")], env=t.env, check=True, timeout=60)
    t.init(INIT)
    return t.path("ncu", "before.ncu-rep"), t.path("ncu", "after.ncu-repz")


def test_an_nsight_compute_report(t):
    p, _ = make_reports(t)
    head = "compute stencil | Test GPU compute capability 8.6  | Nsight Compute 2026.4.1 | kernels 2 dispatches 2 5 ms | kernel "
    t.check("a .ncu-rep: the Compute tab, its heading, all kernels' mean, least and most", run(t, "tablewait;frame;tabledump", p), head + "All kernels | list | at 1.1.1 Duration Avg 2.50 Min 1 Max 4 ms")
    t.check("its kernels", run(t, "tablewait;tabledump:kernels", p), "All kernels 2 5 ms 100.0% | stencil<float>(float*, int) 1 4 ms 80.0% | reduce(float*) 1 1 ms 20.0%")
    t.check("the sections it carries, as blocks", run(t, "tablewait;tabledump:blocks", p).split(" | 5 ")[0],
            "1 GPU Speed Of Light Throughput 2 | 1 GPU Speed Of Light Throughput / Throughput 2 | 2 Launch Statistics 3 | 2 Launch Statistics / Clocks 2 | 2 Launch Statistics / Opcodes 2 | 3 Roofline | 3 Roofline Model 1")
    t.check("a kernel chosen: its values", run(t, "tablewait;key:j;tablewait;frame;tabledump:block", p).split(" | ", 1)[1], "Value | 1.1.1 Duration Value 4 ms | 1.1.2 SM Frequency Value 1.50 GHz")
    t.check("what its rules said of the kernel, and its source lines", run(t, "tablewait;key:j;tablewait;frame;tabledump:notes", p),
            "4 0 stencil.cu:42  85.0% of the samples 85 samples, waiting for: long scoreboard 58.8%, math 28.2%; 3,000 instructions run, by 21.3 threads each"
            " | 4 0 stencil.cu:40  10.0% of the samples 10 samples; 1,000 instructions run, by 32.0 threads each"
            " | 4 0 stencil.cu:44  5.0% of the samples 5 samples, waiting for: math 100.0%; 10 instructions run, by 1.0 threads each"
            " | 1 4 Bottleneck Analysis: Bottleneck (expected speedup 12.5% of the kernel) Memory is more heavily utilized than Compute: look at the memory chart (https://example.com)."
            " Where:   Place  Samples   loop   40   tail   2 stencil.cu:42 40% of the samples")
    t.check("its roofline", run(t, "tablewait;key:3;frame;tablewait;frame;tablewait;tabledump:roof", p).split(" | first mark")[0], "roofline x 0.01..1000 y 4..9000 | 400 GB/s, DRAM 3000 GFLOP/s | levels DRAM | marks 2")
    got = run(t, "tablewait;key:BackSpace;frame;tabledump;key:BackSpace;frame;tabledump", p)
    t.check("Backspace: every metric as a table; again: the Compute tab", [l.split(" | ")[0] for l in got.split(" ;; ")], ["before.ncu-rep 74 rows 6 cols Nsight Compute metrics", "compute stencil"])


def test_nsight_compute_source_lines(t):
    p, _ = make_reports(t)
    go = "tablewait;key:j;tablewait;frame;key:4;frame;tabledump;key:Return;tablewait;frame;"
    at, said, _ = run(t, go + "tabsdump", p).split(" ;; ")
    t.check("a line chosen; its file nowhere here: said", (at.split(" | ")[-1], said), ("at note stencil.cu:42  85.0% of the samples", "blit: The source is not here: /src/app/stencil.cu"))
    t.write("ncu/stencil.cu", "".join("line %d\n" % i for i in range(1, 60)))
    t.check("Enter: the file of that name beside the report, at the line", run(t, go + "docdump:0;tabsdump", p).split(" ;; ")[-2:], ["> |line 42", "Compute: stencil | stencil.cu"])


def test_nsight_compute_reports_compared(t):
    before, after = make_reports(t)
    got = run(t, "tablewait;key:b;comparewait;frame;finddump;key:Return;tablewait;frame;tabledump;tabledump:kernels;key:t;frame;tabledump:blocks;key:b;comparewait;frame;finddump", after).split(" ;; ")
    t.check("b: the reports beside it", got[0], "pick [] 1 : >before.ncu-rep")
    t.check("one chosen: against it", got[1].split(" | ")[3:5] + got[1].split(" | ")[-2:], ["kernels 2 dispatches 2 3 ms", "against before.ncu-rep 5 ms −40.0%", "at 1.1.1 Duration Avg 1.50 Min 1 Max 2 ms", "baseline 2.50 −40.0% (changed)"])
    t.check("the kernels matched by name", got[2],
            "All kernels 2 3 ms 100.0% was 5 ms −40.0% | stencil<float>(float*, int) 1 2 ms 66.7% was 4 ms −50.0% | reduce(float*) 1 1 ms 33.3% was 1 ms +0.0%")
    t.check("t: only what changed", got[3], "1 GPU Speed Of Light Throughput 1 | 1 GPU Speed Of Light Throughput / Throughput 2 | 2 Launch Statistics 1 | 3 Roofline | 5 Every metric / gpu 2 | 5 Every metric / launch 1 | 5 Every metric / sm 1")
    t.check("and with none again", got[4], "pick [] 2 : >No baseline before.ncu-rep")


def test_not_an_nsight_compute_report(t):
    t.init(INIT)
    t.write("bad.ncu-rep", "not one")
    t.check("said, not shown", run(t, "tablewait;frame;tabledump", t.path("bad.ncu-rep")), "bad.ncu-rep: not an Nsight Compute report")


def test_a_pane_a_few_rows_high(t):
    # The kernels' and the blocks' lists in a pane shorter than its heading
    # and theirs: what fits is drawn, and nothing past it.
    t.init(INIT)
    p = make_analysis(t.path("rocprof_compute_vadd.db"))
    for high in (100, 130, 160, 190, 220, 260):
        got = run(t, "tablewait;frame;key:j;frame;key:Tab;key:j;frame;key:4;frame;tabledump:kernels", p, size="1000x%d" % high)
        t.check("a window %d high" % high, got.startswith("All kernels 4 ") or got, True)

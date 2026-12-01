"""The Compute tab (compute.cpp): a rocprof-compute analysis database
(`rocprof-compute analyze --output-format db`) opened in a table tab as
rocprof-compute's report: its heading, the kernel list with each one's
share, every block of metrics as metric_definition groups them, in the
report's order; a kernel chosen and the blocks following it; number keys,
] and [ through the blocks; K a metric's description; y copies; Backspace
its tables and back; `:` SQL; an unknown schema said; here and on another
machine (tests/fake-ssh.sh stands in for ssh). The database is made here
from rocprof-compute's published schema (src/utils/analysis_orm.py, 2.5.0).
"""

import json
import os
import sqlite3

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


def make_analysis(path, schema="2.5.0", workload=True):
    db = sqlite3.connect(path)
    for q in SCHEMA:
        db.execute(q)
    db.execute("INSERT INTO compute_metadata VALUES (1, '3.10.0', 'abc123', ?)", (schema,))
    if workload:
        info = {"gpu_model": "MI300X", "gpu_arch": "gfx942", "compute_partition": "SPX", "memory_partition": "NPS1", "rocm_version": "10.2.0"}
        db.execute("INSERT INTO compute_workload (workload_id, name, sub_name, sys_info_extdata) VALUES (1, 'vadd', 'MI300X', ?)", (json.dumps(info),))
        db.execute("INSERT INTO compute_kernel VALUES (1, 1, 'vector_add(float const*, float const*, float*, int)', 'vector_add')")
        db.execute("INSERT INTO compute_kernel VALUES (2, 1, 'reduce_sum(float const*, float*, int)', NULL)")
        for i, (k, ns) in enumerate(((1, 1000), (1, 2000), (1, 3000), (2, 2000))):
            db.execute("INSERT INTO compute_dispatch VALUES (?, ?, ?, 0, ?, ?)", (i + 1, k, i + 1, 10_000 * i, 10_000 * i + ns))
        for u, (mid, name, table, sub, unit, desc, wv, k1, k2) in enumerate(METRICS):
            db.execute("INSERT INTO compute_metric_definition VALUES (?, 1, ?, ?, ?, ?, ?, ?)", (u + 1, name, mid, desc, table, sub, unit))
            for vn, val in wv.items():
                db.execute("INSERT INTO compute_workload_metric_value (metric_uuid, workload_id, value_name, value) VALUES (?, 1, ?, ?)", (u + 1, vn, val))
            for kid, vals in ((1, k1), (2, k2)):
                for vn, val in vals.items():
                    db.execute("INSERT INTO compute_kernel_metric_value (metric_uuid, kernel_uuid, value_name, value) VALUES (?, ?, ?, ?)", (u + 1, kid, vn, val))
    db.commit()
    db.close()
    return path


def run(t, script, path, size="1400x900", **kw):
    return " ;; ".join(l for l in t.once(script, path, size=size, **kw) if not l.startswith("["))


def test_opening(t):
    t.init(INIT)
    p = make_analysis(t.path("rocprof_compute_vadd.db"))
    t.check("an analysis database: the Compute tab, its heading", run(t, "tablewait;frame;tabledump", p),
            "compute vadd | MI300X gfx942 SPX NPS1 | ROCm 10.2.0 | rocprof-compute 3.10.0 schema 2.5.0 | kernels 2 dispatches 4 8.00 µs | kernel All kernels | list | at 2.1.0 VALU FLOPs Avg 1,234.50 Peak 163,400 Percent of Peak 0.8% Gflop")
    t.check("its tab's name", run(t, "tablewait;frame;tabsdump", p), "Compute: vadd")
    t.check("the kernels, the most time first, each one's share", run(t, "tablewait;tabledump:kernels", p),
            "All kernels 4 8.00 µs 100.0% | vector_add 3 6.00 µs 75.0% | reduce_sum(float const*, float*, int) 1 2.00 µs 25.0%")
    t.check("every block, in the report's order (2.1.10 after 2.1.2)", run(t, "tablewait;tabledump:blocks", p),
            "2 System Speed-of-Light / Speed-of-Light 3 | 7 Wavefront / Wavefront Launch Stats 1 | 10 Compute Units - Instruction Mix / Overall Instruction Mix 2")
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
            " ;; at 10.1.0 VALU Avg 12 Min 4 Max 20 Instr per wave ;; at 2.1.0 VALU FLOPs Avg 1,234.50 Peak 163,400 Percent of Peak 0.8% Gflop"
            " ;; at 10.1.1 SALU Avg 3.50 Min 2 Max 5 Instr per wave ;; No block 9")
    got = run(t, "tablewait;key:Tab;key:shift+K;tabledump:desc;key:Escape;tabledump:desc;key:shift+G;key:shift+K;tabledump:desc", p)
    t.check("K: the metric's description from the database; Esc hides it", got,
            "2.1.0 VALU FLOPs / The total floating-point operations executed per second on the / VALU. ;; no description shown ;; 10.1.1 SALU / No description in the database")
    got = run(t, "tablewait;key:Tab;key:y;tabledump:clip;key:Tab;key:j;key:y;tabledump:clip", p)
    t.check("y: the metric's row, or the kernel's whole name", got,
            "copied: 2.1.0 VALU FLOPs Avg 1,234.50 Peak 163,400 Percent of Peak 0.8% Gflop ;; copied: vector_add(float const*, float const*, float*, int)")


def test_tables_and_sql(t):
    t.init(INIT)
    p = make_analysis(t.path("rocprof_compute_vadd.db"))
    got = run(t, "tablewait;key:BackSpace;frame;tabledump;key:BackSpace;frame;tabledump", p)
    t.check("Backspace: its tables; again: the Compute tab", " ;; ".join(l.split(" | cursor")[0] for l in got.split(" ;; ")),
            "rocprof_compute_vadd.db 8 rows 4 cols tables ;; compute vadd | MI300X gfx942 SPX NPS1 | ROCm 10.2.0 | rocprof-compute 3.10.0 schema 2.5.0 | kernels 2 dispatches 4 8.00 µs | kernel All kernels | list | at 2.1.0 VALU FLOPs Avg 1,234.50 Peak 163,400 Percent of Peak 0.8% Gflop")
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
    got = run(t, "remotewait;frame;tablewait;frame;tabledump;key:j;tablewait;tabledump", "ssh://box" + T + "/work/rocprof_compute_vadd.db")
    t.check("another machine's analysis, fetched and read here", " ;; ".join(l.split(" | ")[5] for l in got.split(" ;; ")), "kernel All kernels ;; kernel vector_add")

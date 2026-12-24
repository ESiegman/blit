"""Data files in the table view (datafile.cpp): NumPy's .npy read by blit
itself (one dimension a column, two its rows and columns, more a slice of
the leading axes at a time, stepped through with ] and [; text and
complex values; a picture's shape still opening in the inspector), an
.npz's arrays listed and each opened with Enter; and the files read
through an engine where they are: Parquet through duckdb (a stand-in here,
on the PATH) or Python's pyarrow, polars or pandas; a workbook's sheets
through openpyxl; an HDF5 file's datasets through h5py (each where that
Python module is installed, else skipped).
"""

import io
import re
import os
import shutil
import struct
import subprocess
import zipfile

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"


def npy(descr, shape, data, fortran=False):
    """An .npy's bytes, as numpy.save writes them (version 1)."""
    s = "(" + ", ".join(str(n) for n in shape) + ("," if len(shape) == 1 else "") + ")"
    h = "{'descr': '%s', 'fortran_order': %s, 'shape': %s, }" % (descr, "True" if fortran else "False", s)
    h += " " * (63 - (10 + len(h)) % 64) + "\n"
    return b"\x93NUMPY\x01\x00" + struct.pack("<H", len(h)) + h.encode() + data


def run(t, script, path, size="1400x700", said=False, **kw):
    """What the script printed, joined by " ;; " (blit's own messages too where `said`)."""
    return " ;; ".join(l for l in t.once(script, path, size=size, **kw) if not l.startswith("[") and (said or not l.startswith("blit: ")))


def has_module(name):
    py = shutil.which("python3")
    return py and subprocess.run([py, "-c", "import " + name], capture_output=True).returncode == 0


def test_npy_one_dimension(t):
    t.init(INIT)
    p = t.write("v.npy", npy("<f8", (3,), struct.pack("<3d", 1.5, 2, -3)))
    t.check("one dimension: a column of values", run(t, "tablewait;frame;tabledump", p), "v.npy 3 rows 1 cols npy <f8 (3,) | cursor 1,1 | cols value. | rows 1:1.5 2:2 3:-3")
    b = t.write("b.npy", npy(">i2", (2,), struct.pack(">2h", -2, 300)))
    t.check("big-endian whole numbers", run(t, "tablewait;frame;tabledump", b).split(" | rows ")[1], "1:-2 2:300")


def test_npy_slices(t):
    t.init(INIT)
    p = t.write("c.npy", npy("<i4", (2, 2, 5), struct.pack("<20i", *range(20))))
    got = run(t, "tablewait;frame;tabledump;key:];tablewait;frame;tabledump;key:];tablewait;frame;tabledump;key:[;tablewait;frame;tabledump", p)
    t.check("three dimensions: a slice at a time, ] and [ (the last slice said so)", got,
            "c.npy 2 rows 5 cols npy <i4 (2, 2, 5) [0, :, :] | cursor 1,1 | cols 0# 1# 2# 3# 4# | rows 1:0,1,2,3,4 2:5,6,7,8,9"
            " ;; c.npy 2 rows 5 cols npy <i4 (2, 2, 5) [1, :, :] | cursor 1,1 | cols 0# 1# 2# 3# 4# | rows 1:10,11,12,13,14 2:15,16,17,18,19"
            " ;; c.npy 2 rows 5 cols npy <i4 (2, 2, 5) [1, :, :] | cursor 1,1 | cols 0# 1# 2# 3# 4# | rows 1:10,11,12,13,14 2:15,16,17,18,19 | The last slice"
            " ;; c.npy 2 rows 5 cols npy <i4 (2, 2, 5) [0, :, :] | cursor 1,1 | cols 0# 1# 2# 3# 4# | rows 1:0,1,2,3,4 2:5,6,7,8,9")
    f = t.write("f.npy", npy("<i4", (2, 3), struct.pack("<6i", 0, 3, 1, 4, 2, 5), fortran=True))
    t.check("two dimensions of numbers, a few: a table (in Fortran's order)", run(t, "tablewait;frame;tabledump", f).split(" | rows ")[1], "1:0,1,2 2:3,4,5")
    g = t.write("g.npy", npy("|u1", (64, 80), bytes(range(256)) * 20))
    got = run(t, "frame;imagewait;frame;imagedump", g)
    t.check("bytes of a picture's shape: a picture, in the inspector", got.split(" ")[0:3], ["g.npy:", "inspect", "ready"])


def test_npy_text_and_complex(t):
    t.init(INIT)
    u = "".join(s.ljust(3, "\0") for s in ["ab", "c", "ddd", "é"]).encode("utf-32-le")
    p = t.write("s.npy", npy("<U3", (2, 2), u))
    t.check("text (UCS-4) in two dimensions: a table", run(t, "tablewait;frame;tabledump", p), "s.npy 2 rows 2 cols npy <U3 (2, 2) | cursor 1,1 | cols 0T 1T | rows 1:ab,c 2:ddd,é")
    c = t.write("z.npy", npy("<c8", (2,), struct.pack("<4f", 1, 2, 0.5, -1)))
    t.check("complex values", run(t, "tablewait;frame;tabledump", c).split(" | rows ")[1], "1:1+2j 2:0.5-1j")
    o = t.write("o.npy", npy("|O", (2,), b""))
    t.check("Python objects: not read, and why", run(t, "tablewait;frame;tabledump", o), "o.npy: an array of |O (Python objects, dates or another type that is not read)")


def test_npz(t):
    t.init(INIT)
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("a.npy", npy("<f8", (3,), struct.pack("<3d", 1, 2, 3)))
        z.writestr("b.npy", npy("<i4", (2, 2), struct.pack("<4i", 1, 2, 3, 4)))
    p = t.write("z.npz", buf.getvalue())
    got = run(t, "tablewait;frame;tabledump;key:j;key:Return;tablewait;frame;tabledump;tabledump:opened;key:BackSpace;frame;tabledump", p)
    t.check("an .npz: its arrays listed, Enter one, Backspace back to the list", got,
            "z.npz 2 rows 3 cols npz | cursor 1,1 | cols arrayT typeT shapeT | rows 1:a,<f8,(3,) 2:b,<i4,(2, 2)"
            " ;; z.npz 2 rows 2 cols npy <i4 (2, 2) | cursor 1,1 | cols 0# 1# | rows 1:1,2 2:3,4 ;; opened: member b"
            " ;; z.npz 2 rows 3 cols npz | cursor 2,1 | cols arrayT typeT shapeT | rows 1:a,<f8,(3,) 2:b,<i4,(2, 2)")


def test_parquet_through_duckdb(t):
    t.init(INIT)
    log = t.path("duckdb.log")
    t.write("bin/duckdb", "#!/bin/sh\nprintf '%%s\\n' \"$*\" >>%s\nprintf 'blit_total\\n7\\nx,name\\n1,ada\\n2,bob\\n'\n" % log, mode=0o755)
    p = t.write("d.parquet", b"PAR1 not really PAR1")
    env = dict(t.env)
    env["PATH"] = t.path("bin") + os.pathsep + os.environ.get("PATH", "")
    got = run(t, "tablewait;frame;tabledump", p, env=env)
    t.check("Parquet through duckdb: its rows, and how many in all", got, "d.parquet 2 rows 2 cols ',' | cursor 1,1 | cols x# nameT | rows 1:1,ada 2:2,bob | The first 2 of 7 rows")
    with open(log) as f:
        asked = f.read().strip()
    t.check("what duckdb was asked", asked, "-csv -c SELECT count(*) AS blit_total FROM read_parquet('%s'); SELECT * FROM read_parquet('%s') LIMIT 1000000" % (p, p))


def test_parquet_through_python(t):
    t.init(INIT)
    if not has_module("pyarrow"):
        t.skip("pyarrow not installed on " + t.machine)
    p = t.path("d.parquet")
    subprocess.run([shutil.which("python3"), "-c", "import pyarrow as pa, pyarrow.parquet as pq, sys; pq.write_table(pa.table({'x': [1, 2], 'n': ['a', 'b']}), sys.argv[1])", p], check=True)
    env = dict(t.env)
    env["PATH"] = os.pathsep.join(d for d in os.environ.get("PATH", "").split(os.pathsep) if not os.path.exists(os.path.join(d, "duckdb")))
    t.check("Parquet through pyarrow where there is no duckdb", run(t, "tablewait;frame;tabledump", p, env=env), "d.parquet 2 rows 2 cols ',' | cursor 1,1 | cols x# nT | rows 1:1,a 2:2,b")


def test_workbook(t):
    t.init(INIT)
    if not has_module("openpyxl"):
        t.skip("openpyxl not installed on " + t.machine)
    p = t.path("w.xlsx")
    subprocess.run([shutil.which("python3"), "-c",
                    "import openpyxl, sys\nwb = openpyxl.Workbook(); ws = wb.active; ws.title = 'one'\nfor r in [('k', 'v'), (1, 'a'), (2, 'b')]: ws.append(r)\n"
                    "ws2 = wb.create_sheet('two'); ws2.append(('z',))\nwb.save(sys.argv[1])", p], check=True)
    got = run(t, "tablewait;frame;tabledump;key:Return;tablewait;frame;tabledump", p)
    t.check("a workbook: its sheets, Enter one", got,
            "w.xlsx 2 rows 3 cols ',' | cursor 1,1 | cols sheetT rows# columns# | rows 1:one,3,2 2:two,1,1 ;; w.xlsx 2 rows 2 cols ',' | cursor 1,1 | cols k# vT | rows 1:1,a 2:2,b")


def test_hdf5(t):
    t.init(INIT)
    if not has_module("h5py"):
        t.skip("h5py not installed on " + t.machine)
    p = t.path("f.h5")
    subprocess.run([shutil.which("python3"), "-c",
                    "import h5py, numpy as np, sys\nf = h5py.File(sys.argv[1], 'w'); f.attrs['run'] = 7\ng = f.create_group('g')\n"
                    "d = g.create_dataset('m', data=np.arange(12, dtype='i4').reshape(2, 2, 3)); d.attrs['unit'] = 'mV'\n"
                    "f.create_dataset('v', data=np.array([0.5, 1.5]))\nf.close()", p], check=True)
    got = run(t, "tablewait;frame;tabledump;key:j;key:Return;tablewait;frame;tabledump;key:j;key:Return;tablewait;frame;tabledump;key:];tablewait;frame;tabledump", p)
    t.check("HDF5: groups and datasets with their attributes; a group says so; a dataset's slices", got,
            "f.h5 4 rows 5 cols ',' | cursor 1,1 | cols nameT kindT shapeT typeT attributesT | rows 1:/,group,,,run=7 2:/g,group,,, 3:/g/m,dataset,(2, 2, 3),int32,unit=mV 4:/v,dataset,(2,),float64,"
            " ;; f.h5 4 rows 5 cols ',' | cursor 2,1 | cols nameT kindT shapeT typeT attributesT | rows 1:/,group,,,run=7 2:/g,group,,, 3:/g/m,dataset,(2, 2, 3),int32,unit=mV 4:/v,dataset,(2,),float64, | /g is a group: its datasets are listed under it"
            " ;; f.h5 2 rows 3 cols ',' | cursor 1,1 | cols 0# 1# 2# | rows 1:0,1,2 2:3,4,5"
            " ;; f.h5 2 rows 3 cols ',' | cursor 1,1 | cols 0# 1# 2# | rows 1:6,7,8 2:9,10,11")


MAT73 = r"""import sys
import h5py, numpy as np
p = sys.argv[1]
f = h5py.File(p, "w", userblock_size=512)
A = np.array([[1, 2, 3], [4, 5, 6]], dtype=float)  # MATLAB 2x3
d = f.create_dataset("A", data=A.T); d.attrs["MATLAB_class"] = np.bytes_("double")
d = f.create_dataset("s", data=np.array([[ord(c) for c in "hello"]], dtype=np.uint16).T); d.attrs["MATLAB_class"] = np.bytes_("char")
d = f.create_dataset("v", data=np.array([[1.5, 2.5, 3.5, 4.5]]).T); d.attrs["MATLAB_class"] = np.bytes_("double")
d = f.create_dataset("L", data=np.array([[1, 0]], dtype=np.uint8).T); d.attrs["MATLAB_class"] = np.bytes_("logical")
r = f.create_group("#refs#")
a_ = r.create_dataset("a", data=np.array([[ord(c) for c in "hi"]], dtype=np.uint16).T); a_.attrs["MATLAB_class"] = np.bytes_("char")
b_ = r.create_dataset("b", data=np.array([[5.0]])); b_.attrs["MATLAB_class"] = np.bytes_("double")
c = f.create_dataset("c", (2, 1), dtype=h5py.ref_dtype); c[0, 0] = a_.ref; c[1, 0] = b_.ref; c.attrs["MATLAB_class"] = np.bytes_("cell")
d = f.create_dataset("str", data=np.array([[0xDD000000, 2, 1, 3, 1, 1]], dtype=np.uint32).T); d.attrs["MATLAB_class"] = np.bytes_("string"); d.attrs["MATLAB_object_decode"] = np.int32(3)
f.create_group("#subsystem#")
d = f.create_dataset("E", data=np.array([0, 3], dtype=np.uint64)); d.attrs["MATLAB_class"] = np.bytes_("double"); d.attrs["MATLAB_empty"] = np.uint8(1)
d = f.create_dataset("P", data=np.arange(24, dtype=float).reshape(4, 3, 2)); d.attrs["MATLAB_class"] = np.bytes_("double")  # MATLAB 2x3x4
g = f.create_group("st"); g.attrs["MATLAB_class"] = np.bytes_("struct")
d = g.create_dataset("x", data=np.array([[7.0]])); d.attrs["MATLAB_class"] = np.bytes_("double")
f.close()
with open(p, "r+b") as h:
    h.write(b"MATLAB 7.3 MAT-file, Platform: GLNXA64, Created on: Mon Dec  7 12:00:00 2026 HDF5 schema 1.00 .".ljust(116) + b"\0" * 8 + b"\x00\x02IM")
"""


def test_mat_73(t):
    # A MAT-file of MATLAB 7.3 (HDF5): its variables listed as MATLAB has
    # them (sizes not reversed, #refs# and #subsystem# left out), a matrix
    # the right way round, text as text, a row vector as a column, a cell's
    # items through their references, and a string array (MCOS) said for
    # what it is.
    t.init(INIT)
    if not has_module("h5py"):
        t.skip("h5py not installed on " + t.machine)
    p = t.path("t.mat")
    subprocess.run([shutil.which("python3"), t.write("make.py", MAT73), p], check=True)
    got = run(t, "tablewait;frame;tabledump;key:shift+G;frame;tabledump", p, size="1400x330")  # (a dump says five rows: the first, then the last)
    t.check("listed as MATLAB has them", ("1:/A,dataset,2x3,double," in got, "/P,dataset,2x3x4,double" in got, "/str,object,1x3,string" in got, "#refs#" in got, "#subsystem#" in got), (True, True, True, False, False))
    row = lambda name: "key:j;" * ["/A", "/E", "/L", "/P", "/c", "/s", "/st", "/st/x", "/str", "/v"].index(name) + "key:Return;tablewait;frame;tabledump"
    t.check("a matrix the right way round", run(t, "tablewait;" + row("/A"), p).split(" | rows ")[-1], "1:1.0,2.0,3.0 2:4.0,5.0,6.0")
    t.check("its pages: (:,:,1)", run(t, "tablewait;" + row("/P"), p).split(" | rows ")[-1], "1:0.0,2.0,4.0 2:1.0,3.0,5.0")
    t.check("text", run(t, "tablewait;" + row("/s"), p).split(" | rows ")[-1], "1:hello")
    t.check("a row vector as a column", run(t, "tablewait;" + row("/v"), p).split(" | rows ")[-1], "1:1.5 2:2.5 3:3.5 4:4.5")
    t.check("a cell's items", run(t, "tablewait;" + row("/c"), p).split(" | rows ")[-1], "1:hi 2:5.0")
    t.check("logical", run(t, "tablewait;" + row("/L"), p).split(" | rows ")[-1], "1:true 2:false")
    got = run(t, "tablewait;" + row("/str"), p)
    t.check("a string array with no subsystem: its class and size, and that its values could not be read", got.split(" | rows ")[-1].startswith("1:string,1x3,its class and size: the file's MATLAB-only part (#subsystem#) could not be read"), True)


def test_mat_73_objects(t):
    # MATLAB's newer objects in a v7.3 file MATLAB R2026b wrote (the same
    # values as objects_v7.mat): read from #subsystem#/MCOS, shown as MATLAB
    # shows them, as the v7 file's are.
    t.init(INIT)
    if not has_module("h5py"):
        t.skip("h5py not installed on " + t.machine)
    p = t.path("objects_v73.mat")
    shutil.copy(os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "matlab", "objects_v73.mat"), p)
    names = ["/c1", "/c2", "/ce", "/d1", "/d2", "/d3", "/d4", "/du", "/s0", "/s1", "/s2", "/st", "/st/name", "/st/when", "/t1"]
    got = " ;; ".join(run(t, "tablewait;frame;tabledump;key:j;key:j;key:j;key:j;key:j;key:j;key:j;key:j;key:j;frame;tabledump;key:shift+G;frame;tabledump", p, size="1400x330").split(" ;; "))
    for want in ('/s1,object,1x1,string,"hello"', "/d1,object,1x1,datetime,15-Mar-2024 13:45:30", "/d3,object,1x1,datetime,30-Jun-2021 12:00:00", "/d4,object,1x1,datetime,02/01/2024",
                 "/c2,object,4x1,categorical,[lo; hi; mid; <undefined>]", "/du,object,1x1,duration,01:30:15", "/t1,object,3x5,table,variables: n, s, c, d, cel"):
        t.check("listed: " + want.split(",")[0], want in got, True)
    row = lambda name: "key:j;" * names.index(name) + "key:Return;tablewait;frame;tabledump"
    t.check("a string array", run(t, "tablewait;" + row("/s2"), p).split(" | rows ")[-1], '1:"a","bc" 2:<missing>,"déjà"')
    t.check("a datetime array", run(t, "tablewait;" + row("/d2"), p).split(" | rows ")[-1], "1:01-Jan-2020 00:00:00,NaT 2:30-Jun-2021 00:00:00,31-Dec-1999 23:59:59")
    t.check("a table", run(t, "tablewait;" + row("/t1"), p).split(" | rows ")[-1], "1:r1,1.0,\"x\",a,01-Jan-2024,{'p'} 2:r2,2.0,\"y\",b,02-Jan-2024,{'q'} 3:r3,3.0,\"z\",a,03-Jan-2024,{'r'}")
    t.check("a cell's objects", run(t, "tablewait;" + row("/ce"), p).split(" | rows ")[-1], '1:"cellstr" 2:03-Feb-2001 3:k')


def make_db(path):
    import sqlite3
    db = sqlite3.connect(path)
    for q in ("CREATE TABLE people (name TEXT, score REAL, city TEXT)",
              "INSERT INTO people VALUES ('ada', 3.5, 'Paris'), ('bob', 12, 'Rome'), ('cy', NULL, 'Oslo'), ('dee', 7, 'Rome')",
              "CREATE VIEW romans AS SELECT name, score FROM people WHERE city = 'Rome'"):
        db.execute(q)
    db.commit()
    db.close()
    return path


ENTER = "key:cmd+Return" if __import__("sys").platform == "darwin" else "key:ctrl+Return"


def test_query_buffer(t):
    t.init(INIT)
    p = make_db(t.path("people.db"))
    got = run(t, "tablewait;key:shift+Q;frame;dump;docdump:0;%s;tablewait;frame;tabledump;dump" % ENTER, p)
    t.check("Q: the database's query buffer beside it, its first statement run into the table tab (the keyboard staying in the buffer)",
            [re.sub(r"people\.db-[0-9]+\.sql", "people.db-N.sql", l) for l in got.split(" ;; ") if l],
            ["H([people.db*] | >[people.db-N.sql*])0.50", "> |SELECT name, type FROM sqlite_schema ORDER BY name;",
             "people.db 2 rows 2 cols SELECT name, type FROM sqlite_schema ORDER BY name | cursor 1,1 | cols nameT typeT | rows 1:people,table 2:romans,view",
             "H([people.db*] | >[people.db-N.sql*])0.50"])


def test_query_buffer_statements(t):
    t.init(INIT)
    p = make_db(t.path("people.db"))
    q = t.write("q.sql", "-- blit: query %s\nselect 1 as a; -- one; two\nselect 'x;y' as b, /* ; */ 2 as c;\n\nselect city, count(*) n from people group by city order by n desc, city;\n" % p)
    got = run(t, "key:Down;key:End;%s;tablewait;frame;tabledump;dump;key:Down;key:Down;key:Home;%s;tablewait;frame;tabledump;key:Down;%s;tablewait;frame;tabledump" % (ENTER, ENTER, ENTER), q)
    t.check("a file whose first line names a database: the statement at the cursor (; in quotes and comments not ending one, the comments taken out; a blank line: the one before), its tab made under it",
            got.split(" ;; "),
            ["people.db 1 rows 1 cols select 1 as a | cursor 1,1 | cols a# | rows 1:1",
             "V(>[q.sql*] / [people.db*])0.50",
             "people.db 1 rows 2 cols select 'x;y' as b,   2 as c | cursor 1,1 | cols bT c# | rows 1:x;y,2",
             "people.db 3 rows 2 cols select city, count(*) n from people group by city order by n desc, city | cursor 1,1 | cols cityT n# | rows 1:Rome,2 2:Oslo,1 3:Paris,1"])
    w = t.write("w.sql", "-- blit: query %s\ndelete from people;\n" % p)
    got = run(t, "key:Down;%s;tablewait;asked" % ENTER, w)
    import sqlite3
    t.check("one that writes: asked about first (nobody here to ask: yes), then run", ("Run this on people.db? It writes to the database." in got, "every row is changed" in got, sqlite3.connect(p).execute("select count(*) from people").fetchone()), (True, True, (0,)))


JSON = '{"name": "blit", "modules": {"top": {"cells": [1, 2, {"a": true}]}, "x y": null}, "list": [{"id": 1, "n": "a"}, {"id": 2, "n": "b", "extra": 3.5}]}\n'


def tree(got):
    return [re.sub(r" \((jq|blit)\)", " (ENGINE)", l) for l in got.split(" ;; ")]


def test_json_tree(t):
    t.init(INIT)
    p = t.write("j.json", JSON)
    got = run(t, "command:Show as a tree;settle;resultsdump;key:Down;key:Down;key:Return;resultsdump;key:Down;key:z;key:o;key:Down;key:y;key:p;jsondump;resultsdump", p)
    t.check("a JSON file as a tree: its first level, Enter opens, zo, the line's path (yp)", tree(got),
            ['JSON: j.json: >▾ j.json: {…} 3 keys|    name: "blit"|  ▸ modules: {…} 2 keys|  ▸ list: […] 2 items',
             'JSON: j.json: ▾ j.json: {…} 3 keys|    name: "blit"|>  ▾ modules: {…} 2 keys|    ▸ top: {…} 1 key|      x y: null|  ▸ list: […] 2 items',
             'copied: $.modules.top.cells | at: $.modules.top.cells',
             'JSON: j.json: ▾ j.json: {…} 3 keys|    name: "blit"|  ▾ modules: {…} 2 keys|    ▾ top: {…} 1 key|>      ▸ cells: […] 3 items|      x y: null|  ▸ list: […] 2 items'])
    got = run(t, "command:Show as a tree;settle;key:z;key:shift+R;resultsdump;key:z;key:shift+M;resultsdump", p)
    t.check("zR opens all, zM closes all", tree(got),
            ['JSON: j.json: >▾ j.json: {…} 3 keys|    name: "blit"|  ▾ modules: {…} 2 keys|    ▾ top: {…} 1 key|      ▾ cells: […] 3 items|          [0]: 1|          [1]: 2|'
             '        ▾ [2]: {…} 1 key|            a: true|      x y: null|  ▾ list: […] 2 items|    ▾ [0]: {…} 2 keys|        id: 1|        n: "a"|    ▾ [1]: {…} 3 keys|        id: 2|        n: "b"|        extra: 3.5',
             'JSON: j.json: >▾ j.json: {…} 3 keys|    name: "blit"|  ▸ modules: {…} 2 keys|  ▸ list: […] 2 items'])


def test_json_filter_and_table(t):
    t.init(INIT)
    p = t.write("j.json", JSON)
    got = run(t, "command:Show as a tree;settle;key:f;text:.list[].n;key:Return;settle;resultsdump;key:shift+F;resultsdump;key:f;text:.modules[\"x y\"];key:Return;settle;resultsdump", p)
    t.check("f: a filter (jq where it is installed, else blit's paths); F the whole file again", tree(got),
            ['JSON: j.json: >▾ .list[].n  · 2 results (ENGINE): […] 2 items|    [0]: "a"|    [1]: "b"',
             'JSON: j.json: >▾ j.json: {…} 3 keys|    name: "blit"|  ▸ modules: {…} 2 keys|  ▸ list: […] 2 items',
             'JSON: j.json: >  .modules["x y"]  · 1 result (ENGINE): null'])
    got = run(t, "command:Show as a tree;settle;key:Down;key:Down;key:Down;key:t;tablewait;frame;tabledump", p)
    t.check("t: an array of objects as a table, their keys its columns", got, "j.json $.list 2 rows 3 cols json | cursor 1,1 | cols id# nT extra. | rows 1:1,a, 2:2,b,3.5")
    bad = t.write("bad.json", '{"a": [1, 2\n')
    got = run(t, "command:Show as a tree;settle;messagewait:not JSON", bad, said=True)
    t.check("a file that is not JSON: said", "bad.json is not JSON" in got, True)


LINUX_LOG = [
    '{"__REALTIME_TIMESTAMP":"1764800000000000","PRIORITY":"6","SYSLOG_IDENTIFIER":"sshd","_PID":"42","MESSAGE":"Accepted key"}',
    '{"__REALTIME_TIMESTAMP":"1764800001000000","PRIORITY":"5","SYSLOG_IDENTIFIER":"kernel","MESSAGE":"disk nearly full"}',
    '{"__REALTIME_TIMESTAMP":"1764800002000000","PRIORITY":"3","_COMM":"app","_PID":"7","MESSAGE":[104,105]}',
]
MAC_LOG = [
    "Filtering the log data using \"type != 1024\"",
    '{"timestamp":"2026-12-03 12:34:56.789012-0800","messageType":"Info","processImagePath":"/usr/sbin/sshd","processID":42,"eventMessage":"Accepted key"}',
    '{"timestamp":"2026-12-03 12:34:57.000000-0800","messageType":"Default","processImagePath":"/kernel","processID":0,"eventMessage":"disk nearly full"}',
    '{"timestamp":"2026-12-03 12:34:58.000000-0800","messageType":"Error","processImagePath":"/Applications/app","processID":7,"eventMessage":"hi"}',
]


def test_system_log(t):
    t.init(INIT)
    mac = __import__("sys").platform == "darwin"
    name, lines = ("log", MAC_LOG) if mac else ("journalctl", LINUX_LOG)
    args = t.path("args")
    t.write("bin/" + name, "#!/bin/sh\nprintf '%%s\\n' \"$*\" >%s\ncat <<'EOF'\n%s\nEOF\nexec sleep 60\n" % (args, "\n".join(lines)), mode=0o755)
    env = dict(t.env)
    env["PATH"] = t.path("bin") + os.pathsep + os.environ.get("PATH", "")
    got = run(t, "command:Show the system log;logwait:3;logdump;key:v;key:v;logdump;key:v;key:v;key:f;text:disk;key:Return;logdump;key:shift+F;key:Up;key:Up;key:Return;docdump:0", t.write("x.txt", "x\n"), env=env)
    parts = got.split(" ;; ")
    t.check("the system log followed: each entry's level, process and message; v the levels shown; f only those with some text",
            parts[:3],
            ["3 kept | info sshd[42] Accepted key | notice kernel disk nearly full | error app[7] hi",
             "3 kept | error app[7] hi",
             "3 kept | notice kernel disk nearly full"])
    t.check("Enter: an entry whole, in a tab to read", [re.sub(r"[0-9][0-9]:[0-9][0-9]:[0-9][0-9]\.[0-9]{3}", "TIME", l) for l in parts[3:]],
            ["sshd TIME", "> |TIME  info  sshd[42]"])
    with open(args) as f:
        asked = f.read().strip()
    t.check("what was run", asked, "stream --style ndjson --level info" if mac else "-f -o json -n 200")


def test_a_file_as_a_log(t):
    # A log file read as a log: each line's level from its words, the time it
    # starts with apart, a line led by spaces with the one before's level;
    # v the levels shown, f only some text, Enter the line in the file.
    t.init(INIT)
    log = t.write("sim.log", "2026-12-03 12:00:01 INFO start\n12:00:02.5 WARN slow clock\nUVM_ERROR tb.sv(12) mismatch\n  at cycle 40\nplain line\n")
    got = run(t, "command:Read the file as a log;logwait:5;logdump;key:v;key:v;logdump;key:v;key:v;key:f;text:clock;key:Return;logdump;key:shift+F;key:Up;key:Up;key:Return;settle;docdump:0", log)
    parts = got.split(" ;; ")
    t.check("a file as a log: line, level, time and text; v the levels; f some text",
            parts[:3],
            ["5 kept | 1 info 2026-12-03 12:00:01 INFO start | 2 warning 12:00:02.5 WARN slow clock | 3 error UVM_ERROR tb.sv(12) mismatch | 4 error   at cycle 40 | 5 info plain line",
             "5 kept | 2 warning 12:00:02.5 WARN slow clock | 3 error UVM_ERROR tb.sv(12) mismatch | 4 error   at cycle 40",
             "5 kept | 2 warning 12:00:02.5 WARN slow clock"])
    t.check("Enter: the line in the file", "> |UVM_ERROR tb.sv(12) mismatch" in parts[3:], True)


def test_a_structured_log(t):
    # JSON lines as a table: the loggers' time, level and message, the other
    # fields as columns, the time between rows, a line that is not JSON kept;
    # followed as it grows; v, f on the fields, t, c, o and Enter.
    t.init(INIT)
    lines = ['{"time":"2026-12-03T12:00:00.000Z","level":"info","app":"web","msg":"start","status":200}',
             '{"time":"2026-12-03T12:00:00.250Z","level":"warn","app":"web","msg":"slow","status":200,"took":812.5}',
             "Traceback (most recent call last):",
             '{"time":"2026-12-03T12:00:02.250Z","level":"error","app":"web","msg":"failed","status":503,"req":{"path":"/api/v2"}}']
    log = t.write("app.jsonl", "\n".join(lines) + "\n")
    b = t.blit(log, size="1600x700")
    b("command:Read the file as a log;logwait:4;settle")
    got = b.one("docdump:20")
    t.check("the heading: what every row has said once", "in every row: app=web" in got, True)
    rows = [l.strip("> ").replace("|", "") for l in b("key:Up;docdump:20") if "00Z" in l or "50Z" in l or "Traceback" in l or "since" in l]
    t.check("the table", [" ".join(r.split()) for r in rows],
            ["2026-12-03 since level status took req.path message",
             "1 12:00:00.000Z info 200 start",
             "2 12:00:00.250Z +250 ms warning 200 812.5 slow",
             "3 warning Traceback (most recent call last):",
             "4 12:00:02.250Z +2.00 s error 503 /api/v2 failed"])
    with open(log, "a") as f:
        f.write('{"time":1796299205000,"level":50,"app":"web","msg":"again","status":500}\nnot JSON either\n')
    dump = lambda: b.last("logdump")
    b("logwait:6")
    t.check("it follows the file as it grows, whatever the line", dump().split(" | ")[-2:], ["5 error " + TIME_OF(1796299205) + " again app=web status=500", "6 error not JSON either"])
    b("key:f;text:status>=500 !again;key:Return")
    t.check("f: by a field, and text it has not", dump(), "6 kept | 4 error 2026-12-03T12:00:02.250Z failed app=web status=503 req.path=/api/v2")
    b("key:f;key:cmd+A;text:path~^/api;key:Return")
    t.check("f: a field by the end of its name, by a pattern", dump().count(" | "), 1)
    t.check("f: a pattern that is not one, said", "The filter: not a regular expression: (" in " ".join(b("key:f;key:cmd+A;text:path~(;key:Return")), True)
    b("key:shift+F;key:v;key:v")
    t.check("v: warnings and errors", [r.split()[0] for r in dump().split(" | ")[1:]], ["2", "3", "4", "5", "6"])
    b("key:v;key:v;key:c;key:cmd+A;text:took;key:Return;key:pageup;key:pageup;key:Down;key:Down;key:Down;key:t")
    rows = [" ".join(l.strip("> ").replace("|", "").split()) for l in b("docdump:20")]
    t.check("c: the columns asked for; t: times counted from the row", [r for r in rows if r.startswith(("2026", "1 ", "4 "))],
            ["2026-12-03 since level took message", "1 12:00:00.000Z -250 ms info start status=200", "4 12:00:02.250Z +2.00 s error failed status=503 req.path=/api/v2"])
    t.check("o: the entry whole", [l.strip("> |") for l in b("key:o;docdump:20")],
            ["app.jsonl:2", "Line 2  2026-12-03T12:00:00.250Z  warning", "", "slow", "", "app     web", "status  200", "took    812.5", ""])
    b("command:Close the tab")
    t.check("Enter: the line in the file", '> |{"time":"2026-12-03T12:00:00.250Z"' in b.one("settle;key:Return;settle;docdump:0"), True)


def TIME_OF(s):
    return __import__("time").strftime("%Y-%m-%d %H:%M:%S.000", __import__("time").localtime(s))


def test_a_pattern_in_each_engine(t):
    # "Try a regular expression in each engine…": stand-ins for node, cargo
    # and a C++ compiler with RE2, each printing an answer of its own; the
    # page says where they differ. Then none of them here: each named.
    t.init(INIT)
    f = t.write("rx/a.txt", "one end\ntwo end\n")
    t.write("bin/node", "#!/bin/sh\ntest -r \"$1\" && test \"$(cat \"$2\")\" = 'end$' && printf 'v Node.js 99.0\\n'\n", 0o755)
    t.write("bin/pkg-config", "#!/bin/sh\ncase $1 in --modversion) echo 11.0;; *) echo -lre2;; esac\n", 0o755)
    program = "cat >\"$out\" <<'EOF'\n#!/bin/sh\n[ $# = 0 ] && exit 0\necho 'm %s'\nEOF\nchmod +x \"$out\"\n"
    t.write("bin/c++", "#!/bin/sh\nwhile [ $# -gt 0 ]; do [ \"$1\" = -o ] && out=$2; shift; done\n" + program % "12 15", 0o755)
    t.write("bin/cargo", "#!/bin/sh\n[ \"$1\" = build ] || exit 1\nmkdir -p target/release\nprintf '[[package]]\\nname = \"regex\"\\nversion = \"1.99\"\\n' >Cargo.lock\nout=target/release/run\n" + program % "4 7", 0o755)
    ask = "command:Try a regular expression in each engine…;text:end$;key:Return;cppwait;settle;frame;docdump:60"
    page = [" ".join(l.strip("> |").split()) for l in t.once(ask, f, env={"PATH": t.path("bin") + ":" + t.env.get("PATH", os.environ["PATH"])})]
    row = lambda name: [l.split("|") and l for l in page if l.startswith(name + " ")][:1]
    t.check("ECMAScript's, by node", "Node.js 99.0" in str(row("ECMAScript")) and "no match" in str(row("ECMAScript")), True)
    t.check("RE2's", "RE2 11.0" in str(row("RE2")) and "1 match" in str(row("RE2")), True)
    t.check("Rust's", "regex 1.99" in str(row("Rust")) and "1 match" in str(row("Rust")), True)
    t.check("Python's own", "1 match" in str(row("Python")), True)
    t.check("said in a message, and where they differ", any("The engines differ: 3 answers" in l for l in page) and any("Where they differ" in l for l in page), True)
    bare = t.path("bare")
    os.system('. "%s/without.sh" && without "%s" node bun deno cargo c++ g++ clang++' % (t.here, bare))
    page = " ".join(t.once(ask, f, env={"PATH": bare, "BLIT_CACHE_DIR": t.path("cache2")}))
    t.check("none of them here: each named", [w in page for w in ("it needs node, bun or deno", "it needs cargo", "it needs the RE2 library")], [True] * 3)
    t.check("and Python's answer still given", "Matches (Python" in page, True)


def test_system_log_none(t):
    t.init(INIT)
    if __import__("sys").platform == "darwin":
        t.skip("macOS always has log")
    env = dict(t.env)
    env["PATH"] = t.path("empty")
    os.makedirs(env["PATH"], exist_ok=True)
    got = run(t, "command:Show the system log;logwait:1;logdump", t.write("x.txt", "x\n"), env=env)
    t.check("no journalctl (nor log): said, in the tab", got, "0 kept | ended: neither journalctl nor log is on this machine")

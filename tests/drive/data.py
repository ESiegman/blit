"""Data files in the table view (datafile.cpp): NumPy's .npy read by blit
itself (one dimension a column, two its rows and columns, more a slice of
the leading axes at a time, stepped through with ] and [; text and
complex values; a picture's shape still opening in the inspector), an
.npz's arrays listed and each opened with Enter; and the files read
through an engine where they are: Parquet through duckdb (a stand-in here,
on the PATH) or Python's pyarrow, polars or pandas; a workbook's sheets
through openpyxl (each where that Python module is installed, else skipped).
Files of arrays (arraystore.hpp) as a tree, its groups folding, an array as
a table read as it is shown: netCDF's and Zarr's by blit, HDF5's through h5py
(tests/arrays has one of each, tests/arraystore_test.cpp checks their cells).
"""

import io
import re
import os
import shutil
import struct
import subprocess
import sys
import threading
import time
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


def test_npy_shapes(t):
    """A shape whose product does not fit, or with no elements: said, or an empty table; nothing past the file is read."""
    t.init(INIT)
    for name, descr, shape in (("over", "<f8", (2**61, 8)), ("wrap", "<f8", (2**32, 2**32)), ("wrapped", "|u1", (2**32, 2**32 + 1, 3)), ("long", "<U4611686018427387904", (4,)), ("slices", "<f4", (2**62, 2, 4))):
        p = t.write(name + ".npy", npy(descr, shape, bytes(64)))
        got = run(t, "tablewait;frame;key:shift+g;frame;tabledump", p)
        t.check(name + ": said, no rows", got.startswith(name + ".npy") and " rows " not in got.split(" | ")[0], True)
    for name, shape in (("none", (0,)), ("rows", (0, 5)), ("cols", (5, 0)), ("deep", (0, 480, 640)), ("inner", (3, 0, 5))):
        p = t.write(name + ".npy", npy("<f8", shape, b""))
        got = run(t, "tablewait;frame;key:shift+g;key:];frame;key:l;key:y;key:p;frame;tabledump", p)
        t.check(name + ": empty, still running", got.split(" ;; ")[-1].startswith(name + ".npy"), True)


def unlike(a, b):
    """Where two pictures of a window (.bmp) differ: "" for nowhere."""
    if a == b:
        return ""
    at, w, h = struct.unpack_from("<I4xii", a, 10)
    bits, = struct.unpack_from("<H", a, 28)
    if len(a) != len(b) or a[:at] != b[:at]:
        return "not of one size"
    row = (w * bits // 8 + 3) // 4 * 4
    down = [y for y in range(abs(h)) if a[at + y * row:at + (y + 1) * row] != b[at + y * row:at + (y + 1) * row]]
    across = [i * 8 // bits for y in down for i in range(row) if a[at + y * row + i] != b[at + y * row + i]]
    top, bottom = (h - 1 - down[-1], h - 1 - down[0]) if h > 0 else (down[0], down[-1])
    return "from %d,%d to %d,%d, %d bytes" % (min(across), top, max(across), bottom, len(across))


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
    # Written again at another size while it is open: drawn as if opened so.
    # (And read before the next frame, which the sleep sees to: no frame says
    # Reading in between, and its line under it has the new size too.)
    for what, shape in (("larger", (100, 140)), ("smaller", (40, 50))):
        n = t.write("n.npy", npy("|u1", shape, bytes((i * 7) % 256 for i in range(shape[0] * shape[1]))))
        look = "frame;imagewait;frame;settle;key:0;frame;settle;frame;shotnow:%s"
        t.once("frame;imagewait;frame;settle;lua:blit.fs.write('%s', blit.fs.read('%s'));reload;lua:os.execute('sleep 0.3');imagewait;settle;%s" % (g, n, look % t.path("again.bmp")), g, size="800x600")
        os.rename(g, g + ".was")
        os.rename(n, g)
        t.once(look % t.path("fresh.bmp"), g, size="800x600")
        with open(t.path("again.bmp"), "rb") as a, open(t.path("fresh.bmp"), "rb") as b:
            t.check("written again %s: the same picture as opened afresh" % what, unlike(a.read(), b.read()), "")
        os.replace(g + ".was", g)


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


def test_npz_picture(t):
    """P on an .npz's array: written out and opened as a picture, off the main thread."""
    t.init(INIT)
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("b.npy", npy("<f4", (2, 2), struct.pack("<4f", 1, 2, 3, 4)))
    p = t.write("z.npz", buf.getvalue())
    t.check("in the list: what to do first, said", run(t, "tablewait;frame;frame;key:shift+P;frame;tabledump:widths", p).split("| ")[-1], "Open an array first (Enter)")
    got = run(t, "tablewait;key:Return;tablewait;key:shift+P;tablewait;settle;frame;tabsdump", p)
    t.check("the picture's tab", "z.npz-b" in got or got, True)


def test_workbook_through_duckdb(t):
    """No openpyxl, DuckDB there: a workbook's sheets listed from the file, each read by its name; one sheet shown at once."""
    t.init(INIT)
    log = t.path("duckdb.log")
    t.write("bin/duckdb", "#!/bin/sh\nprintf '%%s\\n' \"$3\" >>%s\ncase \"$3\" in *\"sheet = 'P&L | 2'\"*) printf 'a | b | c,n\\nx;y,2\\n';; *) printf 'k\\n1\\n';; esac\n" % log, mode=0o755)
    t.write("bin/python3", "#!/bin/sh\necho 'blit-missing openpyxl' >&2\nexit 3\n", mode=0o755)
    env = dict(t.env)
    env["PATH"] = t.path("bin") + os.pathsep + os.environ.get("PATH", "")

    def book(name, sheets):
        buf = io.BytesIO()
        with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as z:
            z.writestr("xl/workbook.xml", '<?xml version="1.0"?><workbook xmlns="m" xmlns:r="r"><sheets>%s</sheets></workbook>' % "".join('<sheet name="%s" sheetId="%d" r:id="rId%d"/>' % (s, i + 1, i + 1) for i, s in enumerate(sheets)))
        return t.write(name, buf.getvalue())
    got = run(t, "tablewait;frame;tabledump;key:j;key:Return;tablewait;frame;tabledump", book("two.xlsx", ["one", "P&amp;L | 2"]), env=env)
    t.check("its sheets, Enter one (its headers' own | no separator)", got,
            "two.xlsx 2 rows 1 cols ',' | cursor 1,1 | cols sheetT | rows 1:one 2:P&L | 2 ;; two.xlsx 1 rows 2 cols ',' | cursor 1,1 | cols a | b | cT n# | rows 1:x;y,2")
    t.check("the sheet asked for", "sheet = 'P&L | 2'" in open(log).read().splitlines()[-1], True)
    got = run(t, "tablewait;frame;tabledump", book("one.xlsx", ["only"]), env=env)
    t.check("one sheet: its rows", got, "one.xlsx 1 rows 1 cols ',' | cursor 1,1 | cols k# | rows 1:1")


def test_arrow_stream(t):
    """Arrow's stream format (no index at its end) in a file named .arrow."""
    t.init(INIT)
    if not has_module("pyarrow"):
        t.skip("pyarrow not installed on " + t.machine)
    p = t.path("s.arrow")
    subprocess.run([shutil.which("python3"), "-c", "import pyarrow as pa, sys\nt = pa.table({'x': [1, 2], 'n': ['a', 'b']})\nwith pa.OSFile(sys.argv[1], 'wb') as f, pa.ipc.new_stream(f, t.schema) as w: w.write_table(t)", p], check=True)
    t.check("read", run(t, "tablewait;frame;tabledump", p), "s.arrow 2 rows 2 cols ',' | cursor 1,1 | cols x# nT | rows 1:1,a 2:2,b")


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


def test_the_users_own_packages(t):
    """A module in the user's site-packages (pip install --user) is found, the one in blit's folder or PYTHONPATH still not."""
    t.init(INIT)
    py = shutil.which("python3")
    if not py or sys.prefix != sys.base_prefix:
        t.skip("no python3 outside a virtual environment")
    env = dict(t.env)
    env.update(PYTHONUSERBASE=t.path("base"), PYTHONPATH=t.path("other"))
    folder = subprocess.run([py, "-c", "import site; print(site.getusersitepackages())"], env={**os.environ, **env}, capture_output=True, text=True).stdout.strip()
    fake = "class Sheet:\n    title = 'one'\n    max_row, max_column = 2, 1\n    sheet_state = 'visible'\n    dimensions = 'A1:A2'\n    def iter_rows(self, **k): return iter([('%s',), (1,)])\n" \
           "class Book:\n    sheetnames = ['one']\n    worksheets = [Sheet()]\n    def __getitem__(self, n): return self.worksheets[0]\n    def close(self): pass\n" \
           "def load_workbook(*a, **k): return Book()\n"
    if has_module("openpyxl"):
        t.skip("openpyxl is installed for everyone here")
    for d, what in ((folder, "mine"), (t.path("other"), "wrong")):
        os.makedirs(d, exist_ok=True)
        with open(d + "/openpyxl.py", "w") as f:
            f.write(fake % what)
    p = t.write("b.xlsx", "PK")
    got = run(t, "tablewait;frame;key:Return;tablewait;frame;tabledump", p, env=env)
    t.check("read through the user's openpyxl", "mine" in got and "wrong" not in got or got, True)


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


ARRAYS = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "arrays")
READ = "tablewait;settle;frame;tabledump"


def arrays(t, name, unzipped=None):
    """One of tests/arrays, copied to the test's folder (`unzipped`: a store's folder, taken out of its zip)."""
    if unzipped:
        with zipfile.ZipFile(os.path.join(ARRAYS, name)) as z:
            z.extractall(t.path(unzipped))
        return t.path(unzipped)
    return shutil.copy(os.path.join(ARRAYS, name), t.path(name))


def rows(dump):
    return dump.split(" | rows ")[1].replace("\u00a0", " ")


def place(dump):
    """What an array's table says it is of ("/t [time 0, :, :]")."""
    return dump.split(" cols ", 1)[1].split(" | ")[0]


def steps(t, script, path, size="2600x900", **kw):
    """The table as it opens, then after each step (keys: "j", or "j;key:Return")."""
    keys = "".join(";key:" + k + ";" + READ for k in script)
    return run(t, READ + keys, path, size=size, **kw).split(" ;; ")


def test_netcdf(t):
    t.init(INIT)
    p = arrays(t, "ocean2.nc")
    tree = steps(t, [], p)[0]
    t.check("a netCDF file as a tree: arrays, and a dimension with none", rows(tree),
            "1:▾ /,,,,,,title=A small ocean,/ 2:  flag,(3,),time (grows),byte,by record,,,/flag 3:  lat,(4,),lat,double,one piece,,units=degrees_north,/lat"
            " 4:  spare,(9,),,dimension,,,,/spare 5:  station,(4, 6),lat, name,char,one piece,,,/station")
    down = "j;key:j;key:j"
    got = steps(t, [down, "Return"], p)
    t.check("a dimension on its own has nothing to open", got[2].split(" | ")[-1], "spare is a dimension: a length with a name, and no values of its own")
    got = steps(t, [down + ";key:j;key:j;key:j;key:Return", "]", "j", "r", "r", "BackSpace"], p)
    t.check("an array: a slice of its last two axes, its numbers worked out, a missing one empty", [place(got[1]), rows(got[1])],
            ["/temp [time 0, :, :] (degC)", "1:,10.5,11,11.5,12 2:15,15.5,16,16.5,17 3:20,20.5,21,21.5,22 4:25,25.5,26,26.5,27"])
    t.check("the next slice", [place(got[2]), rows(got[2]).split(" ")[0]], ["/temp [time 1, :, :] (degC)", "1:60,60.5,61,61.5,62"])
    t.check("as they are stored, the cursor where it was", [place(got[4]), rows(got[4]).split(" ")[0], "cursor 2,1" in got[4]], ["/temp [time 1, :, :] (degC) as stored", "1:100,101,102,103,104", True])
    t.check("and worked out again", rows(got[5]), rows(got[3]))
    t.check("back in the tree, at the array", "array tree | cursor 7,1" in got[6], True)


def test_larger_than_memory(t):
    """A netCDF file of 64 GB (nearly all of it never written, so it takes no room): opened, and read at its end."""
    t.init(INIT)
    name = lambda s: struct.pack(">I", len(s)) + s.encode().ljust((len(s) + 3) // 4 * 4, b"\0")
    head = b"CDF\x02" + struct.pack(">I", 0) + struct.pack(">II", 10, 2) + name("row") + struct.pack(">I", 2000000000) + name("x") + struct.pack(">I", 8)
    head += struct.pack(">II", 0, 0) + struct.pack(">II", 11, 1) + name("v") + struct.pack(">III", 2, 0, 1) + struct.pack(">II", 0, 0) + struct.pack(">II", 4, 0xffffffff)
    head += struct.pack(">Q", len(head) + 8)
    p = t.path("large.nc")
    with open(p, "wb") as f:
        f.write(head)
        f.seek(len(head) + 2000000000 * 32 - 32)
        f.write(struct.pack(">8i", *range(1, 9)))
    got = steps(t, ["j;key:Return", "shift+g"], p, size="1400x330")
    t.check("its rows", got[1].split(" cols")[0], "large.nc 2000000000 rows 8")
    t.check("its last row", rows(got[2]).split(" ")[-1], "2000000000:1,2,3,4,5,6,7,8")


def test_zarr(t):
    t.init(INIT)
    p = arrays(t, "three.zarr.zip", "three.zarr")
    got = steps(t, ["j", "Return", "Return"], p)
    t.check("a Zarr folder: its groups open", rows(got[0]).split(" 4:")[0], "1:▾ /,,,,,,title=Version 3,/ 2:  ▾ deep,,,,,,,/deep 3:    t_shards_part,(4, 6),,float32,1 × 2,zstd,,/deep/t_shards_part")
    t.check("one folded", rows(got[2]).split(" 4:")[0], "1:▾ /,,,,,,title=Version 3,/ 2:  ▸ deep,,,,,,,/deep 3:  t_big,(5, 6, 7),,int32,2 × 4 × 3,zstd,,/t_big")
    t.check("and unfolded", rows(got[3]), rows(got[0]))
    z = arrays(t, "two.zarr.zip")
    got = steps(t, ["/;frame;text:t_half;key:Return", "Return", "s"], z)
    t.check("a zipped one: found, opened, what was never written its fill value", [place(got[2]), rows(got[2])],
            ["/sub/t_half", "1:0,1,2,-1.5,-1.5,-1.5 2:10,11,12,-1.5,-1.5,-1.5 3:-1.5,-1.5,-1.5,-1.5,-1.5,-1.5 4:-1.5,-1.5,-1.5,-1.5,-1.5,-1.5"])
    t.check("sorted, every cell waited for", rows(got[3]).split(" ")[0:2], ["3:-1.5,-1.5,-1.5,-1.5,-1.5,-1.5", "4:-1.5,-1.5,-1.5,-1.5,-1.5,-1.5"])
    got = steps(t, ["/;frame;text:t_bz2;key:Return", "Return"], z)
    t.check("a packer blit has no reader for is named", "bz2" in got[2], True)


def test_arrays_page(t):
    """c: an array's chunks, what reading it costs, and what to do about it; P its picture."""
    t.init(INIT)
    p = arrays(t, "three.zarr.zip", "three.zarr")
    got = t.once("workdir:%s;%s;key:/;frame;text:t_blosc;key:Return;settle;settle;command:Show the array's chunks and compression;settle;frame;settle;frame;docdump:80" % (t.dir, READ), p, size="1400x700")
    text = "\n".join(got)
    for what, part in (("its chunks", "Chunks: 2 × 60 × 100, 46.9 KB each unpacked; 2 in all"), ("its packing", "blosc zstd"), ("the costs", "| Reading "),
                       ("the advice", "## Advice"), ("the command", "rechunk((2, 90, 100))")):
        t.check("the page: " + what, part in text or text, True)
    got = run(t, READ + ";key:/;frame;text:t_blosc;key:Return;settle;settle;key:Return;" + READ + ";key:shift+p;settle;imagewait;frame;settle;frame;imagedump", p)
    t.check("a slice as a picture", re.search(r"npy <i4 \(90, 100\) 100x90", got) is not None or got, True)


def test_arrays_by_folder(t):
    """A folder of arrays not named .zarr, opened by the command; a .nc that is text."""
    t.init(INIT)
    p = arrays(t, "three.zarr.zip", "store")
    ask = "workdir:%s;command:Open a folder of arrays (Zarr)…;key:Return;"
    got = run(t, ask % p + READ, t.write("a.txt", "x\n"), size="2600x900")
    t.check("a folder of arrays by the command", got.startswith("store 11 rows 8 cols array tree") or got, True)
    empty = t.path("empty")
    os.makedirs(empty)
    got = run(t, ask % empty + "settle;frame;toastdump", t.write("a.txt", "x\n"), said=True)
    t.check("one with none: said", "it has no zarr.json, .zgroup or .zarray" in got or got, True)
    g = t.write("part.nc", "G21 G90\nG0 X10 Y5\n")
    got = run(t, "settle;frame;docdump:4", g)
    t.check("G-code named .nc is text", "G0 X10 Y5" in got or got, True)


def test_arrays_on_another_machine(t):
    """The same there: only what is shown fetched, and a .nc of text its text."""
    t.init(INIT)
    T = t.path("fake")
    os.makedirs(T + "/work")
    shutil.copy(os.path.join(ARRAYS, "ocean1.nc"), T + "/work/ocean1.nc")
    shutil.copytree(arrays(t, "three.zarr.zip", "three.zarr"), T + "/work/three.zarr")
    with open(T + "/work/part.nc", "w") as f:
        f.write("G21 G90\nG0 X10 Y5\n")
    t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": T})
    there = "ssh://box" + T + "/work/"
    ready = "remotewait;frame;" + READ
    got = run(t, ready + ";key:/;frame;text:temp;key:Return;settle;key:Return;" + READ, there + "ocean1.nc", size="2600x900").split(" ;; ")
    t.check("netCDF there", [place(got[1]), rows(got[1]).split(" ")[1]], ["/temp [time 0, :, :] (degC)", "2:15,15.5,16,16.5,17"])
    got = run(t, ready + ";key:/;frame;text:t_shards;key:Return;settle;key:n;settle;key:Return;" + READ, there + "three.zarr", size="2600x900").split(" ;; ")
    t.check("a Zarr folder there", [got[0].split(" cols")[0], rows(got[1]).split(" ")[1]], ["three.zarr 11 rows 8", "2:10,11,12,13,14,15,16"])
    got = run(t, "remotewait;frame;settle;frame;remotewait;settle;frame;docdump:4", there + "part.nc")
    t.check("text there named .nc", "G0 X10 Y5" in got or got, True)
    if has_module("h5py"):
        shutil.copy(os.path.join(ARRAYS, "ocean4.nc"), T + "/work/ocean4.nc")
        t.check("netCDF-4 there, by the Python there", run(t, ready, there + "ocean4.nc").split(" cols")[0], "ocean4.nc 6 rows 8")


def test_hdf5(t):
    t.init(INIT)
    if not has_module("h5py"):
        t.skip("h5py not installed on " + t.machine)
    p = t.path("f.h5")
    subprocess.run([shutil.which("python3"), "-c",
                    "import h5py, numpy as np, sys\nf = h5py.File(sys.argv[1], 'w'); f.attrs['run'] = 7\ng = f.create_group('g')\n"
                    "d = g.create_dataset('m', data=np.arange(12, dtype='i4').reshape(2, 2, 3)); d.attrs['unit'] = 'mV'\n"
                    "f.create_dataset('v', data=np.array([0.5, 1.5]))\nf.close()", p], check=True)
    got = steps(t, ["j;key:j;key:Return", "]"], p)
    t.check("HDF5: groups and datasets with their attributes", rows(got[0]), "1:▾ /,,,,,,run=7,/ 2:  ▾ g,,,,,,,/g 3:    m,(2, 2, 3),,int32,one piece,,unit=mV,/g/m 4:  v,(2,),,float64,one piece,,,/v")
    t.check("a dataset's slices", [place(got[1]), rows(got[1]), place(got[2]), rows(got[2])], ["/g/m [0, :, :]", "1:0,1,2 2:3,4,5", "/g/m [1, :, :]", "1:6,7,8 2:9,10,11"])
    p = arrays(t, "ocean4.nc")
    got = steps(t, ["j;key:j;key:Return", "7;key:]"], p)
    t.check("a netCDF-4 file, HDF5 inside: its array's numbers worked out", [place(got[1]), rows(got[1]).split(" ")[1].split(",")[:3]], ["/deep/temp [time 0, :, :] (degC)", ["2:5", "5.5", "6"]])
    t.check("a count before ] stops at the last", place(got[2]), "/deep/temp [time 5, :, :] (degC)")
    page = "\n".join(t.once(READ + ";key:j;key:j;key:c;settle;frame;settle;frame;docdump:80", p, size="1400x700"))
    for what, part in (("its chunks", "Chunks: 1 × 20 × 25, 1000 B each unpacked; 24 in all"), ("its packing", "Packing: shuffle, gzip 4"), ("the command", "nccopy -c deep/temp:")):
        t.check("the page: " + what, part in page or page, True)


def test_hdf5_without_h5py(t):
    """No h5py where the file is: named, with what to install, and the other formats still open."""
    t.init(INIT)
    t.write("bin/python3", "#!%s\nimport sys\nsys.modules['h5py'], sys.executable = None, sys.argv[0]  # (as where it is not installed)\nat = sys.argv.index('-c')\ncode, sys.argv = sys.argv[at + 1], ['-c'] + sys.argv[at + 2:]\n"
            "exec(compile(code, '-c', 'exec'), {'__name__': '__main__'})\n" % shutil.which("python3"), mode=0o755)
    env = dict(t.env)
    env["PATH"] = t.path("bin") + os.pathsep + os.environ.get("PATH", "")
    got = run(t, "tablewait;settle;frame;tabledump", arrays(t, "ocean4.nc"), env=env)
    t.check("said, and what to install", "h5py" in got and "install" in got or got, True)
    t.check("netCDF's own format needs none", steps(t, [], arrays(t, "ocean1.nc"), env=env)[0].split(" cols")[0], "ocean1.nc 8 rows 8")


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
    t.check("a table", run(t, "tablewait;" + row("/t1"), p).split(" | rows ")[-1], "1:r1,1,\"x\",a,01-Jan-2024,{'p'} 2:r2,2,\"y\",b,02-Jan-2024,{'q'} 3:r3,3,\"z\",a,03-Jan-2024,{'r'}")
    t.check("a cell's objects", run(t, "tablewait;" + row("/ce"), p).split(" | rows ")[-1], '1:"cellstr" 2:03-Feb-2001 3:k')
    # d2 made 100000x3 (its values the first item past the subsystem's 9th):
    # listed by its size, its numbers then sent only to the tab that shows them.
    subprocess.run([shutil.which("python3"), "-c", """import sys, h5py, numpy as np
f = h5py.File(sys.argv[1], "r+"); m = f["#subsystem#/MCOS"]; refs = m[()]; was = f[refs.ravel()[9]]
a = np.zeros((3, 100000), was.dtype); a["real"] = np.arange(300000).reshape(3, 100000) * 86400000.0
d = f["#refs#"].create_dataset("large", data=a); d.attrs["MATLAB_class"] = np.bytes_("double")
refs.ravel()[9] = d.ref; m[...] = refs; r = f["d2"][()]; r.ravel()[2:4] = (100000, 3); f["d2"][...] = r
""", p], check=True)
    got = run(t, "tablewait;frame;tabledump", p, size="1400x330")
    t.check("a large one listed by its size", ("/d2,object,100000x3,datetime,100000x3 datetime" in got, "/d1,object,1x1,datetime,15-Mar-2024 13:45:30" in got), (True, True))
    got = run(t, "tablewait;" + row("/d2"), p)
    t.check("and opened whole", ("100000 rows 3 cols" in got, got.split(" | rows ")[-1].split(" ")[0]), (True, "1:01-Jan-1970,17-Oct-2243,01-Aug-2517"))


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
    # Closed from a value in it: its own container, found by where it is, not by its path's dots and brackets.
    deep = t.write("deep.json", '{"a": {"b": {"c": 1}}, "d.e": {"f[0]": 2}}\n')
    got = run(t, "command:Show as a tree;settle;key:z;key:shift+R;key:Down;key:Down;key:Down;resultsdump;key:z;key:c;resultsdump;key:z;key:a;resultsdump", deep)
    t.check("zc on a value closes the object it is in; za opens it again", tree(got),
            ['JSON: deep.json: ▾ deep.json: {…} 2 keys|  ▾ a: {…} 1 key|    ▾ b: {…} 1 key|>        c: 1|  ▾ d.e: {…} 1 key|      f[0]: 2',
             'JSON: deep.json: ▾ deep.json: {…} 2 keys|  ▾ a: {…} 1 key|>    ▸ b: {…} 1 key|  ▾ d.e: {…} 1 key|      f[0]: 2',
             'JSON: deep.json: ▾ deep.json: {…} 2 keys|  ▾ a: {…} 1 key|>    ▾ b: {…} 1 key|        c: 1|  ▾ d.e: {…} 1 key|      f[0]: 2'])
    got = run(t, "command:Show as a tree;settle;key:z;key:shift+R;key:Down;key:Down;key:Down;key:Down;key:Return;resultsdump;key:Down;key:z;key:c;resultsdump", deep)
    t.check("and with dots and brackets in the keys", tree(got)[0], 'JSON: deep.json: ▾ deep.json: {…} 2 keys|  ▾ a: {…} 1 key|    ▾ b: {…} 1 key|        c: 1|>  ▸ d.e: {…} 1 key')
    got = run(t, "command:Show as a tree;settle;key:z;key:shift+R;key:Down;key:Down;key:Down;key:z;key:shift+M;resultsdump", deep)
    t.check("zM from a value: the cursor on the nearest line left", tree(got), ['JSON: deep.json: ▾ deep.json: {…} 2 keys|>  ▸ a: {…} 1 key|  ▸ d.e: {…} 1 key'])


def test_json_filter_and_table(t):
    t.init(INIT)
    p = t.write("j.json", JSON)
    got = run(t, "command:Show as a tree;settle;key:f;text:.list[].n;key:Return;settle;resultsdump;key:shift+F;resultsdump;key:f;text:.modules[\"x y\"];key:Return;settle;resultsdump", p)
    t.check("f: a filter (jq where it is installed, else blit's paths); F the whole file again", tree(got),
            ['JSON: j.json: >▾ .list[].n  · 2 results (ENGINE): […] 2 items|    [0]: "a"|    [1]: "b"',
             'JSON: j.json: >▾ j.json: {…} 3 keys|    name: "blit"|  ▸ modules: {…} 2 keys|  ▸ list: […] 2 items',
             'JSON: j.json: >  .modules["x y"]  · 1 result (ENGINE): null'])
    got = run(t, "command:Show as a tree;settle;key:Down;key:Down;key:Down;key:t;settle;tablewait;frame;tabledump", p)
    t.check("t: an array of objects as a table, their keys its columns", got, "j.json $.list 2 rows 3 cols json | cursor 1,1 | cols id# nT extra. | rows 1:1,a, 2:2,b,3.5")
    # A filter slower than the one asked for after it, or than F: its answer is dropped.
    t.write("bin/jq", "#!/bin/sh\ncat >/dev/null\ncase \"$2\" in .slow) trap '' TERM; sleep 2; echo '\"slow\"';; *) echo '\"fast\"';; esac\n", mode=0o755)
    env = dict(t.env)
    env["PATH"] = t.path("bin") + os.pathsep + os.environ.get("PATH", "")
    got = run(t, "command:Show as a tree;settle;key:f;text:.slow;key:Return;key:f;text:.fast;key:Return;settle;resultsdump;key:shift+F;key:f;text:.slow;key:Return;key:shift+F;settle;resultsdump", p, env=env)
    t.check("the last asked for stays, and F's whole file", tree(got),
            ['JSON: j.json: >  .fast  \u00b7 1 result (ENGINE): "fast"', 'JSON: j.json: >\u25be j.json: {\u2026} 3 keys|    name: "blit"|  \u25b8 modules: {\u2026} 2 keys|  \u25b8 list: [\u2026] 2 items'])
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


def test_a_log_come_back_to(t):
    # What was written while the log's tab was not in front is there when it
    # is again, with nothing more written since.
    t.init(INIT)
    log = t.write("app.log", "one\n")
    b = t.blit(log, size="1400x700")
    try:
        b("frame;command:Read the file as a log;logwait:1;frame")
        b("open:%s;frame" % t.write("x.txt", "x\n"))
        with open(log, "a") as f:
            f.write("two\nthree\n")
        time.sleep(2.5)  # (deliberate: tail -F's own second, and its lines come and taken while the tab is not on show)
        b("frame;settle;frame")
        got = b("command:Go to the previous tab;frame;docdump:5")
        t.check("the lines written meanwhile", [w for w in ("two", "three") if any(w in l for l in got)], ["two", "three"])
    finally:
        b.close()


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


def test_a_log_file_started_over(t):
    # A log file followed as it grows, then cut short and written again
    # (logrotate's copytruncate), then another put in its place (its create):
    # the new lines come, numbered from 1, and Enter goes to theirs. Many
    # lines at once are drawn a few times a second, not once each time they come.
    t.init(INIT)
    log = t.write("sim.log", "INFO one\nINFO two\nINFO three\nWARN last")
    b = t.blit(log)
    dump = lambda: b.last("logdump").split(" | ")
    b("command:Read the file as a log;logwait:3;settle")  # (the last line has no end yet)
    with open(log, "w") as f:  # (shorter; the line before it had no end)
        f.write("INFO again one\nWARN again two\n")
    b("logwait:6")
    t.check("cut short, and written again: its lines, from 1", dump()[1:], ["1 info INFO one", "2 info INFO two", "3 info INFO three", "4 warning WARN last", "1 info INFO again one", "2 warning WARN again two"])
    t.write("next.log", "INFO other one\nINFO other two\nERROR other three\nINFO other four\n")
    os.replace(t.path("next.log"), log)
    b("logwait:10")
    t.check("another file in its place: the same", dump()[-4:], ["1 info INFO other one", "2 info INFO other two", "3 error ERROR other three", "4 info INFO other four"])
    with open(log, "a") as f:
        f.write("ERROR other five\n")
    b("logwait:11")
    t.check("and followed on", dump()[-1], "5 error ERROR other five")
    t.check("Enter: that line of the file there is now", "> |ERROR other three" in b("key:shift+F;key:Up;key:Up;key:Return;settle;docdump:0"), True)
    b("command:Close the tab;logwait:11;settle")  # (back to the log's tab, with its 11 lines)
    drawn = int(b.last("logfills"))
    began = time.monotonic()
    with open(log, "a") as f:
        for i in range(300):
            f.write("INFO quick %d\n" % i)
            f.flush()
            time.sleep(0.005)
    b("logwait:311;settle")
    took = time.monotonic() - began
    drawn = int(b.last("logfills")) - drawn
    t.check("a log that is written fast: drawn at most ten times a second (%d in %.1f s)" % (drawn, took), 1 <= drawn <= took * 10 + 2, True)
    t.check("and its last line is there", b.last("docdump:3").count("quick 299") + b.last("logdump").count("quick 299") >= 1, True)


def test_a_structured_log(t):
    # JSON lines in the table tab: the loggers' time, level and message first,
    # the other fields after them, the time between rows, a line that is not
    # JSON kept; followed as it grows; v, f on the fields, t, c, o and Enter.
    t.init(INIT)
    lines = ['{"time":"2026-12-03T12:00:00.000Z","level":"info","app":"web","msg":"start","status":200}',
             '{"time":"2026-12-03T12:00:00.250Z","level":"warn","app":"web","msg":"slow","status":200,"took":812.5}',
             "Traceback (most recent call last):",
             '{"time":"2026-12-03T12:00:02.250Z","level":"error","app":"web","msg":"failed","status":503,"req":{"path":"/api/v2"}}']
    log = t.write("app.jsonl", "\n".join(lines) + "\n")
    b = t.blit(log, size="1600x700")
    b("command:Read the file as a log;logwait:4;settle;frame")
    table = lambda: dict(zip(("name", "cursor", "cols", "rows"), [p for p in b.last("frame;tabledump").split(" | ") if not p.startswith(("sorted", "filter"))]))
    got = table()
    t.check("the table: its rows, the cursor on the last", (got["name"], got["cursor"]), ("Log: app.jsonl 4 rows 8 cols log", "cursor 4,1"))
    t.check("the rows above it on show too", "start" in got["rows"], True)
    t.check("the columns: not the one that says the same in every row", got["cols"], "cols timeT since. levelT messageT status# took. req.pathT")
    t.check("the rows", got["rows"],
            "rows 1:12:00:00.000Z,,info,start,200,, 2:12:00:00.250Z,+250 ms,warning,slow,200,812.5, "
            "3:,,warning,Traceback (most recent call last):,,, 4:12:00:02.250Z,+2 s,error,failed,503,,/api/v2")
    with open(log, "a") as f:
        f.write('{"time":1796299205000,"level":50,"app":"web","msg":"again","status":500}\nnot JSON either\n')
    dump = lambda: b.last("logdump")
    b("logwait:6")
    t.check("it follows the file as it grows, whatever the line", dump().split(" | ")[-2:], ["5 error " + TIME_OF(1796299205) + " again app=web status=500", "6 error not JSON either"])
    t.check("the cursor on the last row still", table()["cursor"], "cursor 6,1")
    b("key:f;text:status>=500 !again;key:Return;tablewait")
    t.check("f: by a field, and text it has not", dump(), "6 kept | 4 error 2026-12-03T12:00:02.250Z failed app=web status=503 req.path=/api/v2")
    b("key:f;key:cmd+A;text:path~^/api;key:Return;tablewait")
    t.check("f: a field by the end of its name, by a pattern", dump().count(" | "), 1)
    t.check("f: a pattern that is not one, said under the line", b("key:f;key:cmd+A;text:path~(;key:Return;frame;findfoot")[-1], "not a regular expression: (")
    b("key:End;text:api);key:Return;tablewait")
    t.check("and the line stays, to be put right", dump().count(" | "), 1)
    b("key:v;key:v;key:v;tablewait;key:shift+F;tablewait")
    t.check("F: all again, but for the levels v left out", [r.split()[0] for r in dump().split(" | ")[1:]], ["4", "5", "6"])
    b("key:v;key:v;key:v;tablewait")
    t.check("v: warnings and errors", [r.split()[0] for r in dump().split(" | ")[1:]], ["2", "3", "4", "5", "6"])
    b("key:v;key:v;tablewait;key:c;key:cmd+A;text:took;key:Return;key:g;key:g;key:Down;key:t;tablewait")
    got = table()
    t.check("c: the columns asked for; t: times counted from the row", (got["cols"], got["rows"].split(" 3:")[0], got["rows"].split(" 4:")[1].split(" 5:")[0]),
            ("cols timeT since. levelT messageT took.", "rows 1:12:00:00.000Z,-250 ms,info,start, 2:12:00:00.250Z,0,warning,slow,812.5", "12:00:02.250Z,+2 s,error,failed,"))
    t.check("o: the entry whole", [l.strip("> |") for l in b("key:o;docdump:20")],
            ["app.jsonl:2", "Line 2  2026-12-03T12:00:00.250Z  warning", "", "slow", "", "app     web", "status  200", "took    812.5", ""])
    b("command:Close the tab")
    t.check("Enter: the line in the file", '> |{"time":"2026-12-03T12:00:00.250Z"' in b.one("settle;key:Return;settle;docdump:0"), True)
    # Rows that come while a filter hides others: Enter is still the entry's own line.
    b("command:Close the tab;settle;key:f;text:level>=error and status!=null;key:Return;tablewait;key:g;key:g")
    with open(log, "a") as f:
        f.write('{"time":1796299206000,"level":30,"app":"web","msg":"hidden"}\n{"time":1796299207000,"level":50,"app":"web","msg":"later","status":502}\n')
    b("logwait:8;settle")
    t.check("a row that comes and passes", dump().split(" | ")[-1].split()[0], "8")
    t.check("the cursor where it was", table()["cursor"].split(",")[0], "cursor 1")
    t.check("Enter after it: the same entry", '"msg":"failed"' in b.one("key:Return;settle;docdump:0"), True)


def test_a_structured_log_as_any_table(t):
    # Sorted, grouped, plotted and saved as any table is, while it is written.
    t.init(INIT)
    line = lambda i, level, path, took: '{"time":%d,"level":"%s","msg":"request %d","path":"%s","took":%s}\n' % (1796299200000 + i * 500, level, i, path, took)
    log = t.write("web.jsonl", "".join(line(i, ("info", "warn", "info", "error")[i % 4], ("/a", "/b", "/a")[i % 3], (i * 7) % 10) for i in range(12)))
    b = t.blit(log, size="1600x900")
    shown = lambda: [int(r.split(" request ")[1].split()[0]) for r in b.last("logdump").split(" | ")[1:]]
    def more(i, *rest):
        with open(log, "a") as f:
            f.write(line(i, *rest))
        b("logwait:%d;tablewait" % (i + 1))
    b("command:Read the file as a log;logwait:12;settle;frame;key:0;key:l;key:l;key:s;key:s;tablewait")
    t.check("sorted by level, the most serious first", shown(), [3, 7, 11, 1, 5, 9, 0, 2, 4, 6, 8, 10])
    b("key:g;key:g")
    more(12, "fault", "/c", 99)
    t.check("a row that comes is put where it belongs", shown()[:3], [12, 3, 7])
    t.check("and the cursor stays on its row", b.last("tabledump").split(" | ")[1], "cursor 2,3")
    more(13, "error", "/a", 1.5)
    t.check("after those equal to it", shown()[:6], [12, 3, 7, 11, 13, 1])
    b("key:f;text:path=/a;key:Return;tablewait")
    t.check("filtered, in the same order", shown(), [3, 11, 13, 5, 9, 0, 2, 6, 8])
    more(14, "info", "/b", 1)
    more(15, "error", "/a", 4)
    t.check("the rows that come, filtered too", shown(), [3, 11, 13, 15, 5, 9, 0, 2, 6, 8])
    out = t.path("shown.csv")
    b("command:Save the rows shown as CSV…;key:cmd+A;text:%s;key:Return;tablewait" % out)
    with open(out) as f:
        saved = f.read().splitlines()
    t.check("saved: the columns and rows on show, the time since in seconds", (saved[0], len(saved), saved[1].split(",")[1:]), ("time,since,level,message,path,took", 11, ["0.5", "error", "request 3", "/a", "1"]))
    b("key:shift+F;tablewait;key:0;key:l;key:l;key:l;key:l;key:l;key:p;tablewait")
    plot = b.last("frame;tabledump:plot")
    t.check("plotted", "took" in plot, True)
    more(16, "info", "/b", 8)
    t.check("and again with what comes", b.last("frame;tablewait;frame;tabledump:plot") != plot, True)
    b("key:p;key:h;key:g;key:b;tablewait")
    got = b.last("frame;tabledump")
    t.check("grouped by path, its numbers added up", ("path in Log: web.jsonl" in got, "1:/a," in got, "sum of took" in got), (True, True, True))


def test_a_log_of_a_million_lines(t):
    # A million lines opened, then 1,000 more a second, sorted and filtered
    # too: none lost, the window never held up. (The bounds are for a
    # busy machine; what was measured is printed.)
    t.init(INIT + "blit.opt.diag.slow_ms = 1\n")
    log = t.path("big.jsonl")
    levels = ("info", "info", "warn", "info", "debug", "info", "info", "error")
    line = lambda i: '{"time":%d,"level":"%s","msg":"request %d done","status":%d,"took":%d.5,"path":"/api/v%d","app":"web"}\n' % (1796299200000 + i, levels[i % 8], i, 503 if i % 97 == 0 else 200, i * 7919 % 1000, i % 4)
    total = 1_000_000 // (t.slowdown if t.slowdown > 1 else 1)
    with open(log, "w") as f:
        for at in range(0, total, 10_000):
            f.write("".join(map(line, range(at, at + 10_000))))
    b = t.blit(log, size="1600x900")
    hud = "command:Performance HUD (on or off)"

    def frames(what, events):
        """The longest the main thread was held at once while the events ran,
        in ms (a frame, a worker's news: blit's own list of them). Printed
        beside it: all its work from one frame to the next, of many turns."""
        b("%s;frame" % hud)
        began = time.strftime("%H:%M:%S")
        b(events)
        lines = b("perfdump")
        got = [l for l in lines if l.startswith("| frame  last ")][-1]
        b("%s;frame" % hud)
        held = re.findall(r"(\d\d:\d\d:\d\d)\S*\s+(\d+) ms  (.*)", "\n".join(b("command:Show blit's own state;settle;docdump:400")))
        b("command:Close the tab;settle;frame")
        held = [(int(ms), by) for at, ms, by in held if at >= began]
        drawn = sorted(ms for ms, by in held if by == "drawing a frame")
        print("    %s: held at most %s; %d frames of 1 ms or more, %s" % (what, max(held, default=(0, "")), len(drawn), drawn[-8:]))
        print("    work between frames: " + got[2:])
        print("    " + [l for l in lines if l.startswith("| memory  resident ")][-1][2:])
        return max(held, default=(0, ""))[0]

    def follow(seconds):
        """1,000 lines a second, 50 at a time, on a thread."""
        def write():
            nonlocal total
            began = time.monotonic()
            with open(log, "a") as f:
                for step in range(seconds * 20):
                    f.write("".join(map(line, range(total, total + 50))))
                    f.flush()
                    total += 50
                    time.sleep(max(0, began + (step + 1) / 20 - time.monotonic()))
        writer = threading.Thread(target=write)
        writer.start()
        return writer

    def there(say):
        end = time.monotonic() + 60
        while int(b.last("frame;tabledump").split(" rows ")[0].split()[-1]) < total and time.monotonic() < end:
            b("wait:100")
        b("tablewait")
        t.check(say, b.last("frame;tabledump").split(" rows ")[0].split()[-1], str(total))

    began = time.monotonic()
    opening = frames("opening", "command:Read the file as a log;wait:3000")
    there("every line of it is there")
    print("    a million lines (%d MB) read in %.1f s" % (os.path.getsize(log) >> 20, time.monotonic() - began))
    t.check("the window drew as it was read", opening < 250 * t.slowdown, True)
    frames("for comparison, paged through and nothing written", ";".join(["key:ctrl+U;wait:100"] * 40) + ";key:shift+G")
    for what, keys in (("followed", ""), ("sorted by took", "key:0;key:l;key:l;key:l;key:l;key:l;key:s;tablewait"), ("and filtered", "key:f;text:status>=500 or path=/api/v1;key:Return;tablewait")):
        if keys:
            b(keys)
        writer = follow(4)
        got = frames(what + ", 1,000 lines a second", "wait:4000")
        writer.join()
        there(what + ": every line that came")
        t.check(what + ": no frame held up", got < 100 * t.slowdown, True)
    b("key:shift+F;tablewait")
    b("key:s;key:s;tablewait;key:shift+G;key:f;text:path=/api/v3;key:Return;tablewait")
    rows = b.last("frame;tabledump").split(" | rows ")[1]
    t.check("filtered with the cursor on the last row: those above it on show too", len(re.findall(r"(?:^| )\d+:\d\d:", rows)), 5)
    b("key:shift+F;tablewait")
    t.check("the last line, by its number", b.last("frame;tabledump").split(" | ")[0].split(" rows")[0], "Log: big.jsonl %d" % total)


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
    # The lines selected in Visual mode: those are tried, not the whole file.
    t.write("vim.lua", INIT.replace("blit.opt.editor.modal = false", "blit.opt.editor.modal = true"))
    env = {"PATH": t.path("bin") + ":" + t.env.get("PATH", os.environ["PATH"]), "BLIT_INIT": t.path("vim.lua")}
    page = [" ".join(l.strip("> |").split()) for l in t.once("vim:jV;" + ask.replace("end$", "end"), t.write("rx/b.txt", "one end\ntwo end\nthree end\n"), env=env)]
    t.check("Visual mode's lines alone", "1 match" in str(row("Python")) and "3 matches" not in str(row("Python")), True)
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

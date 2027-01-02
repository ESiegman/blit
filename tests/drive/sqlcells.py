"""SQL cells: DuckDB run in the kernel that has the data, over the data
frames of all of a note's kernels, each in one buffer that they and blit
map rather than copy.

DuckDB is a stand-in (DUCK below: SQLite, in what of duckdb's Python blit
uses), which writes down where in memory the frames it was given are. The
other language is one too: an R of a Jupyter kernel (noterun.py's FAKE)
that answers what blit's R code would. The buffers are real Arrow files, so
the cases need pyarrow. The kernels' own code was tried with the real
things: DuckDB, pandas, Polars, R. Which kernel runs a query is
tests/kernelsql_test.cpp, a file read in place tests/arrowtable_test.cpp.

A cell that names a database (-- blit: query ADDRESS) is run there instead,
with no Python at all: on SQLite, on sql.py's stand-in for psql, and on a
PostgreSQL server of the test's own where one is installed.
"""

import glob
import json
import os
import re
import sys
import time

import celltools
import data
import noterun
import sql
from noterun import DUMP, at, cell, cells, kernels, read, run

DUCK = r'''
import json, os, re, sqlite3
import pyarrow


def said(**what):
    with open(os.environ["DUCK_LOG"], "a") as f:
        f.write(json.dumps(what) + "\n")


class Relation:
    def __init__(self, con, cursor):
        self.con, self.cursor, self.columns = con, cursor, [c[0] for c in cursor.description]

    def fetchall(self):
        return self.cursor.fetchall()

    def to_arrow_reader(self, size):
        rows = self.cursor.fetchall()
        return pyarrow.table({c: [r[i] for r in rows] for i, c in enumerate(self.columns)}).to_reader()


class Connection:
    def __init__(self):
        self.db, self.given = sqlite3.connect(":memory:", check_same_thread=False, isolation_level=None), []

    def register(self, name, table):
        said(given=name, at=[b.address for c in table.columns for b in c.chunk(0).buffers() if b is not None and b.size > 1000])
        self.db.execute("CREATE TEMP TABLE %s (%s)" % (name, ", ".join(table.column_names)))
        self.db.executemany("INSERT INTO %s VALUES (%s)" % (name, ", ".join("?" * table.num_columns)), zip(*[c.to_pylist() for c in table.columns]))
        self.given.append(name)

    def unregister(self, name):
        self.db.execute("DROP TABLE temp." + name)
        self.given.remove(name)

    def execute(self, sql):
        if "duckdb_tables()" in sql:
            return self.db.execute("SELECT name FROM main.sqlite_master")
        said(ran=sql, pid=os.getpid())
        try:
            if re.match(r"(?i)\s*(insert|update|delete)", sql):  # (DuckDB says how many as a row)
                return self.db.execute("SELECT %d" % self.db.execute(sql).rowcount)
            return self.db.execute(sql)
        except sqlite3.Error as e:
            raise RuntimeError("Catalog Error: %s" % e)

    def sql(self, sql):
        c = self.execute(sql)
        return Relation(self, c) if c.description else None

    def interrupt(self):
        self.db.interrupt()


def connect():
    return Connection()
'''

# What blit's R code answers, by R's stand-in: its frames are pyarrow's.
R = r'''
def frame(**columns):
    import pyarrow
    return pyarrow.table(columns)


def blit_data(kernel, code):
    import json, os, pyarrow
    if ".blit_data(" not in code:  # (its definition)
        return ""
    op, line = json.loads("[" + code[code.index(".blit_data(") + 11 : code.rindex(")")] + "]")
    msg, names = json.loads(line), kernel.names
    if op == "frames":
        has = {n: {"bytes": names[n].nbytes, "bound": n in kernel.bound} for n in msg["names"] if isinstance(names.get(n), pyarrow.Table)}
        out = {"frames": has, "tables": [], "missing": ["duckdb"]}
    elif op == "share":
        path = os.path.join(msg["into"][0], msg["name"] + ".arrow")
        with pyarrow.OSFile(path, "wb") as f, pyarrow.ipc.new_file(f, names[msg["name"]].schema) as w:
            w.write_table(names[msg["name"]])
        out = {"path": path}
    elif op == "bind":
        names[msg["name"]] = pyarrow.ipc.open_file(pyarrow.memory_map(msg["path"])).read_all()
        kernel.bound.add(msg["name"])
        out = {}
    else:
        return json.dumps({"ok": False, "error": "R was asked for " + op})
    return json.dumps(dict(out, ok=True))
'''


def swapped(text, old, new):
    assert text.count(old) == 1, old
    return text.replace(old, new)


def tools(t):
    """The stand-ins on the path of every Python started, and the shared
    buffers' folder in the test's own: the environment for blit."""
    if not data.has_module("pyarrow"):
        t.skip("pyarrow not installed on " + t.machine)
    env = noterun.jupyter(t)
    fake = swapped(noterun.FAKE, "\ndef start_new_kernel", R + "\n\ndef start_new_kernel")
    fake = swapped(fake, "self.session = ", "self.bound = set()\n        self.session = ")
    fake = swapped(fake, 'eval(value, {"readline"', 'eval(value, {"frame": frame, "readline"')
    fake = swapped(fake, '            if not m["content"].get("store_history"):',
                   '            if ".blit_data" in code:\n                tell("stream", {"name": "stdout", "text": blit_data(self, code)})\n            elif not m["content"].get("store_history"):')
    t.write("fake/jupyter_client/__init__.py", fake)
    t.write("fake/duckdb.py", DUCK)
    os.makedirs(t.path("shared"), exist_ok=True)
    return dict(env, DUCK_LOG=t.path("duck.log"), BLIT_DATA_IN=t.path("shared"))


def duck(t):
    """What the stand-in wrote down."""
    if not os.path.exists(t.path("duck.log")):
        return []
    with open(t.path("duck.log")) as f:
        return [json.loads(l) for l in f]


def on(path, text):
    """To the line of a note, as it is saved now, that has this text."""
    return at(read(path).split("\n").index(text) + 1)


FRAMES = """```python
import pyarrow as pa
n = [1, 2, 4] * 1000
sales = pa.table({"city": ["Oslo", "Rome", "Oslo"] * 1000, "n": n})
parts = [b for c in sales.columns for b in c.chunk(0).buffers()]
print([b.address for b in parts if b and b.size > 1000])
```

```r
people <- frame(city=["Oslo", "Rome"], size=[700, 2800])
```

"""

TOTALS = """```sql
-- blit: as totals
SELECT sales.city, sum(n) AS total, size FROM sales JOIN people USING (city) GROUP BY sales.city ORDER BY sales.city
```
"""


def test_two_languages(t):
    # A frame of Python's joined with one of R's: run where the big one is,
    # over the memory it is in; the rows then in both languages by a name.
    env = tools(t)
    p = noterun.setup(t, FRAMES + TOTALS + "\n```python\nprint(totals.column_names, totals.num_rows, pa.total_allocated_bytes() < 100000)\n```\n\n```r\nsay(totals.to_pylist()[1]['total'])\n```\n", bare=False)
    out = run(t, "command:Run all the cells;" + DUMP + ";noterundump:marks", p, env=env)
    text = read(p)
    t.check("the rows, and what they are kept as", cell(text, "sql", 0),
            "```output md run:X\n| city | total | size |\n| --- | ---: | ---: |\n| Oslo | 5000 | 700 |\n| Rome | 2000 | 2800 |\n```\n```output\n2 rows × 3 columns, kept as totals\n```\n")
    given = {g["given"]: g["at"] for g in duck(t) if "given" in g}
    t.check("DuckDB had Python's frame where it was", str(given.get("sales")), cell(text, "python", 0).split("\n")[1])
    t.check("the query ran once, in Python's kernel", len([g for g in duck(t) if "ran" in g]), 1)
    t.check("the rows in R", cell(text, "r", 1), "```output run:X\nir says 2000\n```\n")
    t.check("and in Python", cell(text, "python", 1).split("\n")[1].rsplit(" ", 1)[0], "['city', 'total', 'size'] 2")
    t.check("no kernel of SQL's own", [k for k in kernels(out) if k.startswith("sql")], ["sql none idle Python"])
    time.sleep(3)
    t.check("the buffers went with the kernels", glob.glob(t.path("shared", "*")), [])


def test_every_row(t):
    # The value at the cursor in a SQL cell: all of its rows, read by blit
    # from the buffer they are in. A frame's: from its kernel.
    env = tools(t)
    p = noterun.setup(t, FRAMES + "```sql\nSELECT n, city FROM sales\n```\n", bare=False)
    out = run(t, "command:Run all the cells;noterunwait;save;frame;%s;command:Show the value at the cursor;noterunwait;tablewait;frame;tabledump" % at(20), p, env=env)
    t.check("every row, from the buffer", [re.sub(r"rows 1:.*", "", l) for l in out if "3000 rows" in l][-1:], ["SQL: SELECT n, city FROM sales 3000 rows 2 cols arrow | cursor 1,1 | cols n# cityT | "])
    # pyarrow's own table, kept in the kernel: sorted by two columns and grouped there.
    more = "tablewait;frame;key:s;tablewait;key:l;key:shift+s;tablewait;key:shift+s;tablewait;key:g;key:g;frame;tablewait;frame;tabledump;key:0;key:g;key:b;tablewait;frame;tabledump"
    out = run(t, "command:Run all the cells;noterunwait;frame;vim:/^sales = <CR>;command:Show the value at the cursor;noterunwait;" + more, p, env=env)
    t.check("a frame sorted by two columns, and grouped", [l.split(" | ", 2)[2] for l in out if " | cols " in l],
            ["sorted city up, n down | cols cityT n# | rows 3:Oslo,4 6:Oslo,4 9:Oslo,4 12:Oslo,4 15:Oslo,4", "cols cityT rows# sum of n# | rows 1:Oslo,2000,5000 2:Rome,1000,2000"])
    out = run(t, on(p, "SELECT n, city FROM sales") + ";command:Show the value at the cursor;noterunwait;frame", p, env=env)
    t.check("not run yet: said", any("Run the SQL cell first" in l for l in out), True)


def test_out_of_date(t):
    # A frame's cell changed: the query's rows are out of date, and what was
    # worked out from them; "Run the cells out of date" runs those again.
    env = tools(t)
    p = noterun.setup(t, FRAMES + TOTALS + "\n```python\nprint(totals.column('total').to_pylist())\n```\n\n```sh\necho hi\n```\n", bare=False)
    run(t, "command:Run all the cells;" + DUMP, p, env=env)
    out = run(t, at(3, 7) + ";text:1;frame;noterundump:cells", p, env=env)
    stale = [l.split()[1] for l in cells(out) if " stale" in l]
    t.check("out of date", stale, ["python1", "sql1", "python2"])
    # The query changed, in kernels started since: the frames it reads are
    # made again first, the rows it gives go on to Python, the shell waits.
    out = run(t, on(p, "SELECT sales.city, sum(n) AS total, size FROM sales JOIN people USING (city) GROUP BY sales.city ORDER BY sales.city")
              + ";key:End;text: DESC;command:Run the stale cells;" + DUMP + ";toastdump", p, env=env)
    t.check("run again: those it needs, not the shell", any("Running 4 cells; 1 is as it was" in l for l in out), True)
    t.check("none is out of date", [l.split()[1] for l in cells(out) if " stale" in l], [])
    t.check("Python has the new rows", cell(read(p), "python", 1), "```output run:X\n[2000, 5000]\n```\n")


def test_changes_and_errors(t):
    env = tools(t)
    p = noterun.setup(t, "```python\nimport pyarrow as pa\nfew = pa.table({'a': [1, 2, 3]})\n```\n\n```sql\nCREATE TABLE kept AS SELECT * FROM few;\nINSERT INTO kept SELECT a + 10 FROM few\n```\n\n"
                      "```sql\nSELECT count(*) AS n FROM kept\n```\n\n```sql\nSELECT * FROM nowhere\n```\n\n```sql\n-- blit: as 2x\nSELECT 1\n```\n", bare=False)
    out = run(t, "command:Run all the cells;" + DUMP, p, env=env)
    text = read(p)
    t.check("rows changed: how many", cell(text, "sql", 0), "```output run:X\n3 rows changed\n```\n")
    t.check("a table of DuckDB's own, in a later cell", "| 6 |" in cell(text, "sql", 1), True)
    t.check("an error: DuckDB's words", "no such table: nowhere" in cell(text, "sql", 2), True)
    t.check("and the cells after it are not run", cell(text, "sql", 3), "")
    out = run(t, on(p, "-- blit: as 2x") + ";command:Run the cell and stay;" + DUMP + ";noterundump:marks", p, env=env)
    t.check("a name that is none: said on the block", [l for l in out if "2x" in l and "name" in l] != [], True)


def test_interrupt(t):
    env = tools(t)
    p = noterun.setup(t, "```python\nx = 1\n```\n\n```sql\nWITH RECURSIVE c(n) AS (SELECT 1 UNION ALL SELECT n + 1 FROM c) SELECT count(*) AS n FROM c\n```\n\n```sql\nSELECT 5 AS five\n```\n", bare=False)
    out = run(t, on(p, "SELECT 5 AS five") + ";command:Run the cell and stay;noterunwait;%s;command:Run the cell and stay;settle:1500;command:Interrupt the kernel;" % at(6) + DUMP, p, env=env, timeout=50)
    text = read(p)
    t.check("a query stopped", "nterrupt" in cell(text, "sql", 0), True)
    t.check("the one after it runs", "| 5 |" in cell(text, "sql", 1), True)


def test_without_duckdb(t):
    # What is missing is named, and the note's other cells carry on.
    p = noterun.setup(t, "```sql\nSELECT 1\n```\n\n```python\nprint('on')\n```\n")
    run(t, "%s;command:Run the cell and stay;noterunwait;%s;command:Run the cell and stay;" % (at(6), at(2)) + DUMP, p)
    text = read(p)
    t.check("said", "SQL cells are run by DuckDB, in Python. Missing: duckdb and pyarrow. To install it: " in cell(text, "sql", 0), True)
    t.check("Python's run", cell(text, "python", 0), "```output run:X\non\n```\n")


def test_beside_lua(t):
    # Cells of a language without data frames, run while SQL is: neither is
    # asked for the other's names, nor out of date by it.
    env = tools(t)
    p = noterun.setup(t, "```python\nimport pyarrow as pa\nt = pa.table({'a': [3, 4]})\n```\n\n```lua\nt = 5\n```\n\n```sql\n-- blit: as u\nSELECT sum(a) AS s FROM t\n```\n\n```lua\nprint(t, u)\n```\n", bare=False)
    run(t, "command:Run all the cells;" + DUMP, p, env=env)
    text = read(p)
    t.check("SQL", "| 7 |" in cell(text, "sql", 0), True)
    t.check("Lua", cell(text, "lua", 1), "```output run:X\n5\tnil\n```\n")
    out = run(t, "%s;key:End;text:5;frame;noterundump:cells" % on(p, "t = 5"), p, env=env)
    t.check("a Lua cell changed: only Lua's are out of date", [l.split()[1] for l in cells(out) if " stale" in l], ["lua2"])


def test_notebook(t):
    # A notebook's cell that starts with %%sql, over its kernel's frames.
    env = tools(t)
    noterun.setup(t, bare=False)
    code = lambda s: {"cell_type": "code", "execution_count": None, "metadata": {}, "outputs": [], "source": s}
    nb = {"cells": [code("import pyarrow as pa\nt = pa.table({'a': [3, 4]})"), code("%%sql\n-- blit: as twice\nSELECT a * 2 AS b FROM t"), code("print(twice.column('b').to_pylist())")],
          "metadata": {}, "nbformat": 4, "nbformat_minor": 5}
    p = t.write("Notes/n.ipynb", json.dumps(nb))
    t.once("frame;command:Run all the cells;nbwait;frame;save", p, env=env)
    with open(p) as f:
        outs = [c["outputs"] for c in json.load(f)["cells"]]
    t.check("its rows", ["<td style=\"text-align: right;\">8</td>" in "".join(outs[1][0]["data"]["text/html"]), "".join(outs[1][1]["text"])] if len(outs[1]) == 2 else outs[1], [True, "2 rows × 1 column, kept as twice\n"])
    t.check("used in the next cell", "".join(outs[2][0]["text"]) if outs[2] else outs, "[6, 8]\n")


def db_cell(address, query, fence="sql"):
    return "```%s\n-- blit: query %s\n%s\n```\n\n" % (fence, address, query)


def notebook(t, name, *codes):
    """A notebook of these code cells: its path."""
    code = [{"cell_type": "code", "execution_count": None, "metadata": {}, "outputs": [], "source": s} for s in codes]
    return t.write("Notes/" + name, json.dumps({"cells": code, "metadata": {}, "nbformat": 4, "nbformat_minor": 5}))


def outs(path):
    """What is saved under each of a notebook's cells: a table's text, a stream's, an error's."""
    with open(path) as f:
        cs = [c for c in json.load(f)["cells"] if c["cell_type"] == "code"]
    return ["".join("".join(o.get("text", "") or o.get("data", {}).get("text/plain", "") or o.get("evalue", "")) + "\n" for o in c["outputs"]) for c in cs]


def on_each(t, address, env, ask, name, missing):
    """Rows, several statements, a write, an error and the cells after it, in
    a note and in a notebook, and a column completed in both: what every
    database does."""
    ordered = "SELECT c.name, count(*) AS n FROM people p JOIN cities c ON c.id = p.city_id GROUP BY c.name ORDER BY c.name"
    p = noterun.setup(t, db_cell(address, ordered) + db_cell(address, "INSERT INTO cities VALUES (4, 'Bonn');\nSELECT count(*) AS n FROM cities")
                      + db_cell(address, "UPDATE people SET score = 1 WHERE id < 3") + db_cell(address, "SELECT 1;\nSELECT nme FROM cities") + db_cell(address, "SELECT 2 AS two"))
    out = run(t, "command:Run all the cells;" + DUMP + ";asked", p, env=env)
    text = read(p)
    t.check("a note: the rows under the cell", cell(text, "sql", 0), "```output md run:X\n| name | n |\n| --- | ---: |\n| Oslo | 1 |\n| Paris | 1 |\n| Rome | 2 |\n```\n```output\n3 rows × 2 columns\n```\n")
    t.check("several statements: the last one's", cell(text, "sql", 1), "```output md run:X\n| n |\n| ---: |\n| 4 |\n```\n```output\n1 row × 1 column\n```\n")
    t.check("rows changed: how many", cell(text, "sql", 2), "```output run:X\n2 rows changed\n```\n")
    t.check("asked before each that writes, and of no other", ["\n".join(out).count(w) for w in ("on %s? It writes to the database." % name, "UPDATE people SET score = 1", "ORDER BY c.name")], [1, 1, 0])
    t.check("and done", (ask("SELECT count(*) FROM cities"), ask("SELECT count(*) FROM people WHERE score = 1")), ("4", "2"))
    t.check("an error: its line, in the database's words, and what ran before it", ["%s, line 3: %s" % (name, missing) in cell(text, "sql", 3), "1 statement before it ran" in cell(text, "sql", 3)], [True, True])
    t.check("the cell after it: not run", cell(text, "sql", 4), "")
    t.check("no kernel started", [k for k in kernels(out) if not k.startswith("database none ")], [])

    q = notebook(t, "db.ipynb", "%%sql\n-- blit: query " + address + "\n" + ordered, "%%sql\n-- blit: query " + address + "\nDELETE FROM cities WHERE id = 4",
                 "%%sql\n-- blit: query " + address + "\nSELECT nme FROM cities", "%%sql\n-- blit: query " + address + "\nSELECT 2 AS two")
    out = t.once("frame;command:Run all the cells;nbwait;frame;nbkernel;save;asked", q, env=env)
    got = outs(q)
    t.check("a notebook: the same", got[:2], ["name   n\nOslo   1\nParis  1\nRome   2\n3 rows × 2 columns\n\n", "1 row changed\n\n"])
    t.check("its error, and the cell after it", ("%s, line 3: %s" % (name, missing) in got[2], got[3]), (True, ""))
    t.check("its write asked about, and done", ("DELETE FROM cities WHERE id = 4" in "\n".join(out), ask("SELECT count(*) FROM cities")), (True, "3"))

    typed = "key:End;text: p.;frame;compdump"
    p = t.write("Notes/Typed.md", "Text\n\n" + db_cell(address, "SELECT 1 FROM people p WHERE"))
    # (Not by Down: a long address wraps, and a row is not a line.)
    out = run(t, "vim:/WHERE<CR>;settle;sqldump;" + typed, p, env=env)
    t.check("a note's cell: its columns completed", [x.split()[0] for x in out[-1].split(" | ")], ["id", "name", "score", "city_id"])
    q = notebook(t, "typed.ipynb", "x = 1", "%%sql\n-- blit: query " + address + "\nSELECT 1 FROM people p WHERE")
    out = t.once("frame;vim:/WHERE<CR>;settle;sqldump;" + typed, q, env=env)
    t.check("a notebook's: the same", [x.split()[0] for x in out[-1].split(" | ")], ["id", "name", "score", "city_id"])


def asker(t, path):
    return lambda q: str(sql.rows(t, path, q)[0][0])


def test_on_sqlite(t):
    noterun.setup(t)
    p = sql.sqlite(t, "Notes/shop.db")
    on_each(t, "shop.db", None, asker(t, p), "shop.db", "no such column: nme")


def test_through_psql(t):
    noterun.setup(t)
    env, address = sql.fake_psql(t)
    on_each(t, address, env, asker(t, env["FAKE_PG"]), "shop on shop.example", 'column "nme" does not exist')
    with open(env["FAKE_PG"] + ".args") as f:
        t.check("what reads is asked read only", "default_transaction_read_only" in f.read(), True)
    # One that the database says writes, and one that takes too long.
    p = noterun.setup(t, db_cell(address, "SELECT nextval('s') AS n") + db_cell(address, "SELECT 5 AS five") + db_cell(address, "SELECT pg_sleep(60)"))
    out = run(t, at(2) + ";command:Run the cell and stay;" + DUMP + ";asked", p, env=env)
    t.check("a SELECT the database says writes: asked about, then run", ("PostgreSQL says it writes to the database." in "\n".join(out), "| 7 |" in cell(read(p), "sql", 0)), (True, True))
    script = "%s;command:Run the cell and stay;settle:500;command:Interrupt the kernel;noterunwait;%s;command:Run the cell and stay;"
    run(t, script % (on(p, "SELECT pg_sleep(60)"), on(p, "SELECT 5 AS five")) + DUMP, p, env=env, timeout=50)
    t.check("one interrupted, and the next run", ("interrupted" in cell(read(p), "sql", 2), "| 5 |" in cell(read(p), "sql", 1)), (True, True))
    q = notebook(t, "slow.ipynb", "%%sql\n-- blit: query " + address + "\nSELECT pg_sleep(60)")
    t.once("frame;command:Run all the cells;settle:500;command:Interrupt the kernel;nbwait;frame;save", q, env=env, timeout=50)
    t.check("a notebook's interrupted", "interrupted" in outs(q)[0], True)


def test_on_postgres(t):
    noterun.setup(t)
    s = sql.Server(t)
    try:
        s.ask(sql.CITIES)
        on_each(t, s.address, None, s.ask, "postgres", 'column "nme" does not exist')
    finally:
        s.stop()


def test_a_write_refused(t):
    # Cancelled: nothing is done, what the cell gave before stays, and the
    # cells run with it do not run.
    p = noterun.setup(t, db_cell("shop.db", "SELECT count(*) AS n FROM cities") + db_cell("shop.db", "SELECT 3 AS three"))
    db = sql.sqlite(t, "Notes/shop.db")
    run(t, at(2) + ";command:Run the cell and stay;" + DUMP, p)
    before = read(p).replace("SELECT count(*) AS n FROM cities", "DELETE FROM cities")
    with open(p, "w") as f:
        f.write(before)
    out = run(t, "answer:no;command:Run all the cells;" + DUMP + ";asked;toastdump", p)
    t.check("asked", "every row is deleted" in "\n".join(out) or "DELETE FROM cities" in "\n".join(out), True)
    t.check("said", "Not run: it writes to shop.db" in "\n".join(out), True)
    t.check("nothing done, nothing changed in the note", (sql.rows(t, db, "SELECT count(*) FROM cities"), read(p)), ([(3,)], before))
    q = notebook(t, "no.ipynb", "%%sql\n-- blit: query shop.db\nDELETE FROM cities", "%%sql\n-- blit: query shop.db\nSELECT 1")
    t.once("frame;answer:no;command:Run all the cells;nbwait;frame;save", q)
    t.check("a notebook: the same", (sql.rows(t, db, "SELECT count(*) FROM cities"), outs(q)), ([(3,)], ["", ""]))


def test_another_machine_not_asked(t):
    # A note of a folder that is not trusted: the cursor in its cell does not
    # ask another machine's database for its tables. Running the cell does.
    noterun.setup(t)
    env, address = sql.fake_psql(t)
    env["BLIT_TRUST_PROJECTS"] = "1"
    p = t.write("clone/c.md", db_cell(address, "SELECT name FROM cities"))
    log = env["FAKE_PG"] + ".args"
    out = run(t, at(3) + ";settle;sqldump", p, env=env)
    t.check("not asked by itself", (out[-1], os.path.exists(log)), ("sql cell: PostgreSQL shop on shop.example", False))
    out = run(t, at(3) + ";command:Run the cell and stay;noterunwait;sqldump", p, env=env)
    t.check("once the cell has been run there: it is", (out[-1], os.path.exists(log)), ("sql cell: PostgreSQL shop on shop.example 2 tables", True))


def test_a_name_refused(t):
    p = noterun.setup(t, "```sql\n-- blit: as few\n-- blit: query shop.db\nSELECT 1\n```\n")
    sql.sqlite(t, "Notes/shop.db")
    out = run(t, at(4) + ";command:Run the cell and stay;" + DUMP + ";toastdump", p)
    t.check("a name for a database's rows: why not", ("rows stay under its cell" in "\n".join(out), cell(read(p), "sql", 0)), (True, ""))


def test_beside_a_language_server(t):
    # A notebook that Python's server completes: the SQL cell's words are its
    # database's, the Python cell's the server's.
    celltools.setup(t)
    t.write("Notes/.root", "")
    sql.sqlite(t, "Notes/shop.db")
    q = notebook(t, "served.ipynb", "x = 1", "%%sql\n-- blit: query shop.db\nSELECT 1 FROM people p WHERE")
    b = t.blit(q)
    b("frame;lspwait;vim:/WHERE<CR>;key:End;settle;sqldump")
    first = b("text: p.;lspwait;frame;compdump")[-1]
    t.check("typed in the SQL cell: the database's columns", [x.split()[0] for x in first.split(" | ")], ["id", "name", "score", "city_id"])
    asked = b("key:Escape;frame;key:ctrl+space;lspwait;frame;compdump")[-1]
    t.check("asked for there: the same", [x.split()[0] for x in asked.split(" | ")], ["id", "name", "score", "city_id"])
    there = b("key:Escape;frame;vim:/x = 1<CR>;key:End;key:Return;text:al;lspwait;frame;compdump")[-1]
    t.check("in the Python cell: the server's", "alpha" in there, True)


def test_between_the_kernel_s(t):
    # Between a notebook's Python cells: each in its turn, and a kernel's
    # restart leaves no cell of it running.
    noterun.setup(t)
    sql.sqlite(t, "Notes/shop.db")
    q = notebook(t, "mixed.ipynb", "x = 20\nprint('a')", "%%sql\n-- blit: query shop.db\nSELECT count(*) AS n FROM people", "print(x + 1)")
    out = t.once("frame;command:Run all the cells;nbwait;frame;nbcells;save;command:Close the tab;frame;nbwait", q)
    t.check("each in its turn", outs(q), ["a\n\n", "n\n4\n1 row × 1 column\n\n", "21\n\n"])
    with open(q) as f:
        t.check("the kernel counts its own", [c["execution_count"] for c in json.load(f)["cells"]], [1, None, 2])
    env, address = sql.fake_psql(t)
    q = notebook(t, "slow.ipynb", "print('a')", "%%sql\n-- blit: query " + address + "\nSELECT pg_sleep(60)", "print('b')")
    out = t.once("frame;command:Run all the cells;settle:1500;command:Restart the kernel;nbwait;frame;nbcells;save", q, env=env, timeout=50)
    t.check("restarted while one runs on a database: that one ended too, the next not run", (outs(q)[1:], [l for l in out if "[*]" in l]), (["", ""], []))


def test_all_its_rows(t):
    p = noterun.setup(t, db_cell("shop.db", "WITH RECURSIVE c(n) AS (SELECT 1 UNION ALL SELECT n + 1 FROM c WHERE n < 300) SELECT n FROM c"))
    sql.sqlite(t, "Notes/shop.db")
    show = "command:Show the value at the cursor;tablewait;frame;tabledump"
    out = run(t, at(3) + ";command:Run the cell and stay;noterunwait;frame;" + show + ";save", p)
    t.check("20 under the cell, every one in a table", ("300 rows × 1 column" in cell(read(p), "sql", 0) or read(p), any("300 rows 1 cols" in l for l in out) or out), (True, True))
    q = notebook(t, "all.ipynb", "%%sql\n-- blit: query shop.db\nWITH RECURSIVE c(n) AS (SELECT 1 UNION ALL SELECT n + 1 FROM c WHERE n < 300) SELECT n FROM c")
    out = t.once("frame;command:Run all the cells;nbwait;frame;vim:/SELECT<CR>;" + show, q)
    t.check("a notebook's too", any("300 rows 1 cols" in l for l in out) or out, True)


def test_out_of_date_on_a_database(t):
    # A cell that writes changed: those that read the same database are out
    # of date, not one on another, nor Python's. What wrote before this blit
    # began is not done again for one that reads.
    p = noterun.setup(t, "```python\nx = 1\n```\n\n" + db_cell("shop.db", "INSERT INTO cities VALUES (4, 'Bonn')") + db_cell("shop.db", "SELECT count(*) AS n FROM cities") + db_cell("other.db", "SELECT 1 AS one") + "```python\nprint(x)\n```\n")
    db = sql.sqlite(t, "Notes/shop.db")
    sql.sqlite(t, "Notes/other.db")
    run(t, "command:Run all the cells;" + DUMP, p)
    t.check("the cells ran in their order", "| 4 |" in cell(read(p), "sql", 1), True)
    out = run(t, on(p, "SELECT count(*) AS n FROM cities") + ";key:End;text: WHERE id > 1;command:Run the stale cells;" + DUMP, p)
    t.check("the reading cell alone run again", (sql.rows(t, db, "SELECT count(*) FROM cities"), "| 3 |" in cell(read(p), "sql", 1)), ([(4,)], True))
    out = run(t, on(p, "INSERT INTO cities VALUES (4, 'Bonn')") + ";key:End;text:,(5,1);frame;noterundump:cells", p)
    t.check("the writing one changed: it and the one that reads what it wrote", len([l for l in cells(out) if " stale" in l]), 2)

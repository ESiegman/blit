"""SQL in the editor (src/app/appsql.cpp): a .sql file whose first line names
its database completed with its tables, checked by it before anything runs,
its statements run, one or the whole file, and what writes asked about
first. The same on SQLite, on a stand-in for psql (SQLite's rows with
psql's words around them), and on a real PostgreSQL server of the test's
own where one is installed (never a server that is there already).
"""

import glob
import os
import pwd
import re
import shutil
import sqlite3
import subprocess
import tempfile

import drive

ENTER = "key:cmd+Return" if drive.sys.platform == "darwin" else "key:ctrl+Return"
INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
CITIES = """CREATE TABLE cities (id integer PRIMARY KEY, name text NOT NULL);
CREATE TABLE people (id integer PRIMARY KEY, name text, score real, city_id integer);
INSERT INTO cities VALUES (1, 'Paris'), (2, 'Rome'), (3, 'Oslo');
INSERT INTO people VALUES (1, 'ada', 3.5, 1), (2, 'bob', 12, 2), (3, 'cy', NULL, 3), (4, 'dee', 7, 2);
"""
JOIN = "SELECT c.name, count(*) AS n, max(p.score) AS best FROM people p JOIN cities c ON c.id = p.city_id GROUP BY c.name ORDER BY n DESC, c.name;"
JOINED = "cols nameT n# best. | rows 1:Rome,2,12"

# psql, as blit runs it: a SQLite file asked, with PostgreSQL's words for what comes of it.
PSQL = r'''#!/usr/bin/env python3
import csv, io, os, re, sqlite3, sys, time
args, commands, var, to = sys.argv[1:], [], {}, ""
open(os.environ["FAKE_PG"] + ".args", "a").write(" ".join(args).replace("\n", " ") + "\n")
i = 0
while i < len(args):
    if args[i] == "-c": commands.append(args[i + 1]); i += 1
    elif args[i] == "-v": k, _, v = args[i + 1].partition("="); var[k] = v; i += 1
    elif args[i] == "-d": to = args[i + 1]; i += 1
    i += 1
if "nowhere" in to:
    sys.exit(sys.stderr.write('psql: error: could not translate host name "nowhere" to address: Name or service not known\n') and 2)
if "locked" in to and os.environ.get("PGPASSWORD") != "s3cret":
    sys.exit(sys.stderr.write('psql: error: connection to server at "locked", port 5432 failed: fe_sendauth: no password supplied\n') and 2)
db = sqlite3.connect(os.environ["FAKE_PG"], isolation_level=None)
only = False
def out(s):
    sys.stdout.write(s); sys.stdout.flush()
def fail(code, message, command, word):
    sys.stderr.write("ERROR:  %s: %s\n" % (code, message))
    at = -1 if not word else command.index(word)
    if at >= 0:
        lines = command[:at].split("\n")
        head = "LINE %d: " % len(lines)
        sys.stderr.write(head + command.split("\n")[len(lines) - 1].replace("\t", " ") + "\n" + " " * (len(head) + len(lines[-1])) + "^\n")
    sys.stderr.write("LOCATION:  somewhere, stand_in.c:1\n"); sys.stderr.flush()
    if var.get("ON_ERROR_STOP") == "1": sys.exit(3)
def wrong(e, command):
    m = re.search(r"no such column: (\S+)", str(e))
    if m: return fail("42703", 'column %s does not exist' % (m[1] if "." in m[1] else '"%s"' % m[1]), command, m[1])
    m = re.search(r"no such table: (\S+)", str(e))
    if m: return fail("42P01", 'relation "%s" does not exist' % m[1], command, m[1])
    m = re.search(r'near "(\S+)": syntax', str(e))
    if m: return fail("42601", 'syntax error at or near "%s"' % m[1], command, m[1])
    fail("23505", str(e), command, "")
for c in commands:
    w = c.split()[0].upper()
    if c.startswith("\\echo"): out(c[6:] + "\n")
    elif c.startswith("\\warn"): sys.stderr.write(c[6:] + "\n"); sys.stderr.flush()
    elif c.startswith("SET default_transaction_read_only"): only = True; out("SET\n")
    elif w in ("BEGIN", "SAVEPOINT", "ROLLBACK", "COMMIT", "DEALLOCATE"): out(w + "\n")
    elif "pg_catalog.pg_class" in c:
        w = csv.writer(sys.stdout, lineterminator="\n")
        w.writerow(["nspname", "relname", "case", "pg_table_is_visible", "attname", "format_type"])
        for (n, k) in db.execute("select name, type from sqlite_schema where type in ('table', 'view') order by name").fetchall():
            for r in db.execute("pragma table_info(%s)" % n).fetchall(): w.writerow(["public", n, k, "t", r[1], r[2].lower()])
        sys.stdout.flush()
    elif c.startswith("PREPARE blit_check AS\n"):
        try: db.execute("explain " + c.split("\n", 1)[1]); out("PREPARE\n")
        except sqlite3.Error as e: wrong(e, c)
    elif c.endswith("blit_not_run"): fail("42601", 'syntax error at or near "blit_not_run"', c, "blit_not_run")
    elif "pg_sleep" in c: time.sleep(60)
    elif only and w not in ("SELECT", "WITH", "VALUES"): fail("25006", "cannot execute %s in a read-only transaction" % w, c, "")
    elif only and "nextval" in c: fail("25006", "cannot execute nextval() in a read-only transaction", c, "")
    else:
        try:
            cur = db.execute(c.replace("nextval('s')", "7"))
            if cur.description:
                w2 = csv.writer(sys.stdout, lineterminator="\n")
                w2.writerow([d[0] for d in cur.description])
                for r in cur.fetchall(): w2.writerow(["" if v is None else int(v) if isinstance(v, float) and v == int(v) else v for v in r])
                sys.stdout.flush()
            else: out({"INSERT": "INSERT 0 %d", "UPDATE": "UPDATE %d", "DELETE": "DELETE %d"}.get(w, " ".join(c.split()[:2]).upper().replace("%", "%%") + "%.0s") % cur.rowcount + "\n")
        except sqlite3.Error as e: wrong(e, c)
'''


def run(t, script, path, said=False, **kw):
    """What the script printed, joined by " ;; " (blit's own messages too where `said`)."""
    return " ;; ".join(l for l in t.once(script, path, size="1400x800", **kw) if not l.startswith("[") and (said or not l.startswith("blit: ")))


def sqlite(t, name="shop.db"):
    db = sqlite3.connect(t.path(name))
    db.executescript(CITIES)
    db.close()
    return t.path(name)


def fake_psql(t):
    """The stand-in's environment and its address."""
    t.write("bin/psql", PSQL, mode=0o755)
    return dict(t.env, PATH=t.path("bin") + os.pathsep + os.environ.get("PATH", ""), FAKE_PG=sqlite(t, "fake.db")), "postgresql://ada@shop.example/shop"


def rows(t, path, sql):
    db = sqlite3.connect(path)
    got = db.execute(sql).fetchall()
    db.close()
    return got


class Server:
    """A PostgreSQL server of the test's own: a folder of the test's, a socket in it, no port."""

    def __init__(self, t):
        self.dir = None
        bins = sorted(glob.glob("/usr/lib/postgresql/*/bin")) + ([os.path.dirname(os.path.realpath(shutil.which("initdb")))] if shutil.which("initdb") else [])
        bins = [b for b in bins if os.path.exists(b + "/initdb") and os.path.exists(b + "/pg_ctl")]
        if not bins or not shutil.which("psql"):
            t.skip("no PostgreSQL")
        self.bin = bins[-1]
        self.dir = tempfile.mkdtemp(prefix="pg")  # (short: a socket's path may be 100 letters)
        env = dict(os.environ)
        try:
            pwd.getpwuid(os.getuid())
        except KeyError:  # (CI's container runs as a number with no name, and initdb asks for one)
            with open(self.dir + "/passwd", "w") as f:
                f.write("tester:x:%d:%d::%s:/bin/sh\n" % (os.getuid(), os.getgid(), self.dir))
            with open(self.dir + "/group", "w") as f:
                f.write("tester:x:%d:\n" % os.getgid())
            env.update(LD_PRELOAD="libnss_wrapper.so", NSS_WRAPPER_PASSWD=self.dir + "/passwd", NSS_WRAPPER_GROUP=self.dir + "/group")
        self.env = env
        self.sh("initdb", "-D", self.dir + "/data", "-U", "tester", "-A", "trust", "-E", "UTF8", "--locale=C", "--no-sync")
        self.sh("pg_ctl", "-w", "-D", self.dir + "/data", "-o", "-c listen_addresses= -k %s -F" % self.dir, "-l", self.dir + "/log", "start")
        self.address = "postgresql://tester@/postgres?host=" + self.dir

    def sh(self, name, *args):
        r = subprocess.run([self.bin + "/" + name, *args], env=self.env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, text=True, timeout=60)
        if r.returncode:
            raise drive.Failed("%s: %s" % (name, r.stdout[-600:]))

    def ask(self, sql):
        return subprocess.run(["psql", "-X", "-At", "-v", "ON_ERROR_STOP=1", "-d", self.address, "-c", sql], capture_output=True, text=True, check=True).stdout.strip()

    def stop(self):
        try:
            self.sh("pg_ctl", "-D", self.dir + "/data", "-m", "immediate", "stop")
        finally:
            shutil.rmtree(self.dir, ignore_errors=True)


def same_everywhere(t, address, env, tab, wrong):
    """The join, and a wrong column marked before running: what every database does."""
    q = t.write("join.sql", "-- blit: query %s\n%s\n\nSELECT nme FROM people;\n" % (address, JOIN))
    got = run(t, "sqldump;key:Down;%s;tablewait;frame;tabledump;dump" % ENTER, q, env=env).split(" ;; ")
    t.check("a wrong column marked before anything is run", got[0], "sql: %s | 4:8 'nme' %s" % (tab[0], wrong))
    t.check("the join's rows", got[1].split(" | ", 2)[2].replace("12.0", "12").replace("3:Paris,1,3.5", "3:P"), JOINED + " 2:Oslo,1, 3:P")
    t.check("in a table under the file", got[2], "V(>[join.sql*] / [%s*])0.50" % tab[1])


def test_the_same_on_sqlite(t):
    t.init(INIT)
    p = sqlite(t)
    same_everywhere(t, p, None, ("SQLite shop.db 2 tables", "shop.db"), "no such column: nme")


def test_the_same_through_psql(t):
    t.init(INIT)
    env, address = fake_psql(t)
    same_everywhere(t, address, env, ("PostgreSQL shop on shop.example 2 tables", "shop on shop.example: " + JOIN[:40] + "…"), 'column "nme" does not exist')


def test_the_same_on_postgres(t):
    t.init(INIT)
    s = Server(t)
    try:
        s.ask(CITIES)
        same_everywhere(t, s.address, None, ("PostgreSQL postgres 2 tables", "postgres: " + JOIN[:40] + "…"),
                        'column "nme" does not exist. Perhaps you meant to reference the column "people.name".')
        w = t.write("w.sql", "-- blit: query %s\nDELETE FROM people WHERE name = 'cy';\nCREATE TABLE more (a int);\nINSERT INTO more VALUES (1), (2) RETURNING a;\n" % s.address)
        got = run(t, "key:Down;%s;settle;tablewait;asked;messagewait:changed" % ENTER, w)
        t.check("a statement that writes: asked about, then run", ("Run this on postgres? It writes to the database." in got, "DELETE FROM people WHERE name = 'cy'" in got, s.ask("SELECT count(*) FROM people")),
                (True, True, "3"))
        run(t, "command:Run the SQL file;settle;tablewait", w)
        t.check("the file: every statement of it", s.ask("SELECT sum(a) FROM more"), "3")
    finally:
        s.stop()


def test_checked_as_typed(t):
    t.init(INIT)
    p = sqlite(t)
    q = t.write("q.sql", "-- blit: query shop.db\nSELECT name FROM people;\n\nSELECT * FORM people;\nCREATE TABLE made (a, b);\nSELECT b, c FROM made;\n")
    t.check("a path from the file's folder; a syntax error, a column missing from a table the file makes, that table itself known", run(t, "sqldump", q),
            "sql: SQLite shop.db 2 tables | 4:10 'FORM' near \"FORM\": syntax error | 6:11 'c' no such column: c")
    t.check("and nothing of it done", rows(t, p, "select count(*) from sqlite_schema where name = 'made'"), [(0,)])
    t.check("mended as it is typed", run(t, "sqldump;key:Down;key:End;key:Left;text: WHERE nam = 1;sqldump;key:ctrl+z;sqldump" if drive.sys.platform != "darwin" else
                                         "sqldump;key:Down;key:End;key:Left;text: WHERE nam = 1;sqldump;key:cmd+z;sqldump", q).split(" ;; ")[1].split(" | ")[1], "2:31 'nam' no such column: nam")
    t.init(INIT + "blit.opt.sql.check = false\n")
    t.check("sql.check off: not asked", run(t, "sqldump", q), "sql: SQLite shop.db")
    t.init(INIT)
    n = t.write("n.sql", "-- blit: query gone.db\nSELECT 1;\n")
    t.check("a database that is not there: said by its name", run(t, "sqldump", n), "sql: SQLite gone.db | not checked: No such file or directory")
    plain = t.write("p.sql", "SELECT nme FROM people;\n")
    t.check("a file that names none: left alone", run(t, "sqldump", plain), "sql: no database")


def test_colours(t):
    t.init(INIT)
    q = t.write("q.sql", "-- cities\nSELECT count(*), 'x', 12, c.name FROM cities c WHERE a::integer = $1;\nCREATE FUNCTION f() RETURNS int AS $$ SELECT 1 $$ LANGUAGE sql;\n")
    got = run(t, "frame;tokensdump", q).split(" ;; ")[-1]
    t.check("coloured by blit's own grammar", [k for k in ("comment", "keyword", "string", "number", "function", "type") if not re.search(r" %s(\.\w+)*" % k, got)], [])


def test_completion(t):
    t.init(INIT)
    sqlite(t)
    # (By its name alone: a word of the temporary folder's random one can match what is typed.)
    q = t.write("q.sql", "-- blit: query shop.db\n\n")
    end = "key:ctrl+End" if drive.sys.platform != "darwin" else "key:cmd+Down"

    def comp(typed, then="compdump"):
        return run(t, "sqldump;%s;text:%s;frame;%s" % (end, typed, then), q).split(" ;; ")[-1]
    t.check("after FROM: the tables", comp("SELECT * FROM p").split(" | ")[0].split("  ")[0], "people")
    t.check("an alias's columns, after its dot", [x.split()[0] for x in comp("SELECT * FROM people p WHERE p.").split(" | ")], ["id", "name", "score", "city_id"])
    t.check("Tab: put in", comp("SELECT * FROM people p WHERE p.sc", "key:Tab;lsptext").split(" / ")[-1], "SELECT * FROM people p WHERE p.score")
    t.check("Return: a new line, but for one gone to in the list", (comp("SELECT * FROM peo", "key:Return;lsptext").split(" / ")[-1], comp("SELECT * FROM peo", "key:Down;key:Up;key:Return;lsptext").split(" / ")[-1]),
            ("", "SELECT * FROM people"))
    t.check("Ctrl+Space, Return: the first", comp("SELECT * FROM ", "key:ctrl+space;frame;key:Return;lsptext").split(" / ")[-1], "SELECT * FROM cities")
    t.check("in a string: nothing", comp("SELECT 'peo"), "no completions")
    t.check("and in a file with no database: its own tables", run(t, "%s;text:SELECT * FROM shi;frame;compdump" % end, t.write("own.sql", "CREATE TABLE ships (a int);\n")).split("  ")[0], "ships")


def test_writes_asked(t):
    t.init(INIT)
    p = sqlite(t)
    q = t.write("q.sql", "-- blit: query %s\nUPDATE people SET score = 1;\nDROP TABLE cities;\nINSERT INTO cities VALUES (4, 'Bonn') RETURNING id;\n" % p)
    got = run(t, "key:Down;%s;asked;settle;tablewait" % ENTER, q, said=True)
    t.check("an UPDATE with no WHERE: what it is, on what, and that it is every row", [x in got for x in ("Run this on shop.db? It writes to the database.", "UPDATE people SET score = 1", "every row is changed", "4 rows changed in shop.db")], [True] * 4)
    t.check("and done", rows(t, p, "select sum(score) from people"), [(4.0,)])
    got = run(t, "open:%s;tablewait;frame;tabledump;open:%s;key:Down;key:Down;key:Down;%s;tablewait;frame;tabledump;key:Up;%s;tablewait;settle" % (p, q, ENTER, ENTER), q)
    t.check("RETURNING's rows, in the database's tab", got.split(" ;; ")[1].split(" | rows ")[1], "1:4")
    t.check("a table dropped", rows(t, p, "select name from sqlite_schema"), [("people",)])


def test_a_file_run(t):
    t.init(INIT)
    p = sqlite(t)
    q = t.write("q.sql", "-- blit: query shop.db\nCREATE TABLE t (a);\nINSERT INTO t VALUES (1), (2);\n\nSELECT a FROM t;\nSELECT count(*) FROM people;\n")
    got = run(t, "command:Run the SQL file;settle;tablewait;frame;tabledump;asked", q)
    t.check("each statement a row, with what it gave", got.split(" | rows ")[1].split(" ;; ")[0],
            "1:1,2,CREATE TABLE t (a),done 2:2,3,INSERT INTO t VALUES (1), (2),2 rows changed 3:3,5,SELECT a FROM t,2 rows 4:4,6,SELECT count(*) FROM people,1 row")
    t.check("asked about once, how many write and from where", "Run 4 statements on shop.db? 2 write to the database, from line 2 on:" in got, True)
    r = t.write("r.sql", "-- blit: query shop.db\nSELECT name FROM cities;\nSELECT a FROM t;\n")
    got = run(t, "command:Run the SQL file;settle;tablewait;frame;command:Go to the split below;key:Return;tablewait;frame;dump;command:Go to the split below;command:Close the other splits;frame;tabledump", r)
    t.check("Enter on one: its rows", got.split(" ;; ")[-1].split(" SELECT ")[0:2][-1].startswith("name FROM cities 3 rows 1 cols"), True)
    bad = t.write("bad.sql", "-- blit: query shop.db\nINSERT INTO t VALUES (3);\nINSERT INTO cities VALUES (1, 'x');\nDELETE FROM t;\n")
    got = run(t, "command:Run the SQL file;settle;tablewait;frame;tabledump;sqldump", bad, said=True)
    t.check("up to the one that fails: where it is, and what stays", ("shop.db, line 3: UNIQUE constraint failed: cities.id. 1 statement before it ran, and what was written stays" in got,
                                                                      got.split(" | rows ")[1].split(" ;; ")[0].split(" ")[-2:], rows(t, p, "select count(*) from t")), (True, ["t,not", "run"], [(3,)]))
    t.check("marked in the file", " | 3:1 'INSERT' UNIQUE constraint failed: cities.id" in got, True)


def test_a_database_chosen(t):
    t.init(INIT)
    p = sqlite(t)
    q = t.write("q.sql", "SELECT name FROM cities;\n")
    got = run(t, "command:Query a database…;settle;text:SQLite;key:Return;settle;key:%s;text:%s;key:Return;settle;lsptext;sqldump;command:Query a database…;settle;text:shop;key:Return;settle;lsptext"
              % ("cmd+a" if drive.sys.platform == "darwin" else "ctrl+a", p), q)
    t.check("a file with none: its first line made, the path from its folder, and checked at once; chosen again, that line changed", got.split(" ;; "),
            ["-- blit: query shop.db / SELECT name FROM cities; / ", "sql: SQLite shop.db 2 tables", "-- blit: query shop.db / SELECT name FROM cities; / "])


def test_psql_stand_in(t):
    t.init(INIT)
    env, address = fake_psql(t)
    x = t.write("x.txt", "x\n")
    log = env["FAKE_PG"] + ".args"
    choose = "command:Query a database…;settle;text:PostgreSQL;key:Return;settle;text:%s;key:Return;settle"
    got = run(t, choose % "ada:s3cret@locked/shop" + ";sqldump;%s;tablewait;frame;tabledump;dump" % ENTER, x, env=env, said=True)
    t.check("a password in the address: used", "sql: PostgreSQL shop on locked 2 tables" in got, True)
    made = [os.path.join(d, f) for d, _, fs in os.walk(t.path()) for f in fs if f.endswith(".sql")]
    t.check("and written nowhere: not in the buffer, not on psql's command line", (len(made), ["s3cret" in open(f).read() for f in made + [log]]), (1, [False, False]))
    n = t.write("n.sql", "-- blit: query postgresql://ada@locked/shop\nSELECT 1 AS a;\n")
    got = run(t, "key:Down;%s;settle;messagewait:pgpass" % ENTER, n, env=env, said=True)
    t.check("without it: why, and where it goes", "no password supplied. Put it in ~/.pgpass" in got, True)
    w = t.write("w.sql", "-- blit: query %s\nSELECT nextval('s') AS n;\nSELECT pg_sleep(60);\n" % address)
    got = run(t, "key:Down;%s;settle;tablewait;asked;tablewait;frame;tabledump" % ENTER, w, env=env)
    t.check("a SELECT the database says writes: asked about, then run", ("PostgreSQL says it writes to the database." in got, got.split(" | rows ")[-1]), (True, "1:7"))
    got = run(t, "key:Down;key:Down;%s;frame;command:Stop the SQL that runs;tablewait;messagewait:Stopped" % ENTER, w, env=env, said=True)
    t.check("one that takes too long: stopped", "Stopped" in got and "nothing said" not in got, True)
    gone = dict(env, PATH=t.path("empty"))
    os.makedirs(t.path("empty"), exist_ok=True)
    if not any(os.path.exists(d + "/psql") for d in ("/usr/bin", "/usr/local/bin", "/opt/homebrew/bin", "/opt/homebrew/opt/libpq/bin", "/usr/local/opt/libpq/bin")):  # (found off the PATH too)
        got = run(t, "sqldump", w, env=gone)
        t.check("no psql: said, the rest of the file as it was", got, "sql: PostgreSQL shop on shop.example | not checked: psql, PostgreSQL's own client, is not installed")


def test_another_machine_not_asked(t):
    t.init(INIT)
    env, address = fake_psql(t)
    env["BLIT_TRUST_PROJECTS"] = "1"
    q = t.write("clone/q.sql", "-- blit: query %s\nSELECT nme FROM people;\n" % address)
    log = env["FAKE_PG"] + ".args"
    got = run(t, "sqldump", q, env=env)
    t.check("a folder not trusted: its file's database on another machine is not asked by itself", (got, os.path.exists(log)),
            ("sql: PostgreSQL shop on shop.example | not checked: run a statement here to ask shop on shop.example", False))
    got = run(t, "sqldump;key:Down;%s;settle;tablewait;sqldump" % ENTER, q, env=env)
    t.check("once something is run there: it is", got.split(" ;; ")[-1], "sql: PostgreSQL shop on shop.example 2 tables | 2:8 'nme' column \"nme\" does not exist")

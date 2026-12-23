// The databases SQL is run on (sqldb.hpp): whose an address is, a password
// kept out of it, SQLite's files checked without being touched and run on,
// and what psql prints read (its answers and errors as PostgreSQL 18's gives them).
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unistd.h>

#include "sqldb.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    got:  %s\n    want: %s\n", what, got.c_str(), want.c_str());
    ++failed;
}

static std::string kind(const char* a) {
    const SqlKind* k = sql_kind_of(a);
    return k ? std::string(k->name) + " " + k->shown(a) : "none";
}

static std::string bare(const char* a) {
    std::string pass;
    const std::string b = sql_address_bare(a, &pass);
    return b + " [" + pass + "]";
}

static std::string table(const SqlAnswer& a) {
    std::string out = a.changed >= 0 ? "changed " + std::to_string(a.changed) : "";
    if (!a.rows) return out.empty() ? "nothing" : out;
    if (!out.empty()) out += " ";
    for (const TableColumn& c : a.rows->columns()) out += c.name + (c.type == ColType::kInt ? "#" : c.type == ColType::kFloat ? "." : "T") + " ";
    std::vector<std::string> cells;
    for (u64 r = 0; r < a.rows->rows(); ++r) {
        a.rows->row(r, cells);
        out += "|";
        for (const std::string& c : cells) out += " <" + c + ">";
    }
    return out + (a.cut ? " ..." : "");
}

static std::string faults(const SqlLook& l, const std::string& text) {
    std::string out = l.why;
    const std::vector<SqlStatement> all = sql_statements(text);
    for (const SqlFault& f : l.faults) out += (out.empty() ? "" : "; ") + std::to_string(f.at + 1) + " '" + text.substr(all[f.at].from + f.from, f.to - f.from) + "' " + f.message;
    return out;
}

static SqlRun run(const SqlKind& k, const std::string& address, const std::string& text, bool write, u64 most = 100) {
    std::vector<std::string> each;
    for (const SqlStatement& s : sql_statements(text)) each.push_back(text.substr(s.from, s.to - s.from));
    return k.run({address, {}}, each, write, most, {});
}

static std::string ran(const SqlRun& r) {
    std::string out = r.why;
    for (const SqlAnswer& a : r.answers) out += (out.empty() ? "" : "; ") + table(a);
    if (r.failed) out += (out.empty() ? "" : "; ") + ("failed " + std::to_string(r.fault.at + 1) + " " + std::to_string(r.fault.from) + "-" + std::to_string(r.fault.to)) + (r.writes ? " writes" : " " + r.fault.message);
    return out;
}

// psql's words on an error: "MESSAGE | what is marked in the statement | state | notices".
static std::string fault(const char* err, const std::string& statement, int before = 0) {
    SqlFault f;
    std::string state, said;
    const bool bad = psql_fault(err, statement, before, &f, &state, &said);
    return (bad ? f.message + " | " + statement.substr(f.from, f.to - f.from) : std::string("none")) + " | " + state + " | " + said;
}

int main() {
    check("whose an address is", kind("/tmp/a b/people.db") + ", " + kind("postgresql://ada@db.lan:5433/shop?sslmode=require") + ", " + kind("postgres://localhost/shop") + ", " + kind("service=shop") + ", " +
                                     kind("host=/tmp/x dbname='my shop'") + ", " + kind("ssh://box/srv/a.db") + ", " + kind("/tmp/host=1/a.db") + ", " + kind("mysql://x/y"),
          "SQLite people.db, PostgreSQL shop on db.lan:5433, PostgreSQL shop, PostgreSQL shop, PostgreSQL my shop, SQLite a.db, SQLite a.db, none");
    check("a password kept out", bare("postgresql://ada:p%40ss@db/shop") + " " + bare("postgresql://ada@db/shop?password=x&sslmode=require") + " " + bare("postgresql://db/a?sslmode=require&password=x") + " " +
                                     bare("host=db password='a b' user=ada") + " " + bare("host=db password=x") + " " + bare("/tmp/password=x.db") + " " + bare("postgresql://db:5432/shop"),
          "postgresql://ada@db/shop [p@ss] postgresql://ada@db/shop?sslmode=require [x] postgresql://db/a?sslmode=require [x] host=db user=ada [a b] host=db [x] /tmp/password=x.db [] postgresql://db:5432/shop []");

    // SQLite, a file of its own.
    std::string path = std::string(std::getenv("TMPDIR") ? std::getenv("TMPDIR") : "/tmp") + "/blit-sqldb-XXXXXX";
    ::close(::mkstemp(path.data()));
    const std::string make = "create table cities (id integer primary key, name text); create table people (name text, score real, city_id integer);\n"
                             "insert into cities values (1, 'Paris'), (2, 'Rome'); insert into people values ('ada', 3.5, 1), ('bob', 12, 2), ('dee', null, 2);\n"
                             "create view romans as select p.name from people p join cities c on c.id = p.city_id where c.name = 'Rome'";
    check("what writes is not run read only", ran(run(kSqliteKind, path, make, false)), "failed 1 0-0 writes");
    check("SQLite: tables made, rows put in", ran(run(kSqliteKind, path, make, true)), "nothing; nothing; changed 2; changed 3; nothing");
    const std::string join = "select c.name, count(*) n, max(score) from people p join cities c on c.id = p.city_id group by c.name order by n desc";
    check("SQLite: a join", ran(run(kSqliteKind, path, join, false)), "nameT n# max(score). | <Rome> <2> <12.0>| <Paris> <1> <3.5>");
    check("SQLite: the first rows", ran(run(kSqliteKind, path, "select name from people", false, 2)), "nameT | <ada>| <bob> ...");
    check("SQLite: up to the one that fails", ran(run(kSqliteKind, path, "update people set score = 1 where name = 'ada'; select nme from people; delete from people", true)), "changed 1; failed 2 7-10 no such column: nme");
    const std::string text = "select nme from people;\nselect p.nme, 1 from people p;\nselect * form people;\ncreate table t (a, b);\ninsert into t (a, c) values (1, 2);\nselect a, name from t, romans;\n"
                             "alter table t add column c;\nselect c from t;\ndrop table t;\nselect * from t;\ndelete from people;\ncreate table r as with recursive n(i) as (select 1 union all select i + 1 from n) select i from n;\nselect 1 +";
    const SqlLook l = kSqliteKind.look({path, {}}, text, sql_statements(text), true, {});
    check("SQLite: checked without being run, what the file makes known to what follows", faults(l, text),
          "1 'nme' no such column: nme; 2 'p.nme' no such column: p.nme; 3 'form' near \"form\": syntax error; 5 'c' table t has no column named c; 10 't' no such table: t; 13 '+' incomplete input");
    check("SQLite: what a file makes is there once it has been run", faults(kSqliteKind.look({path, {}}, make, sql_statements(make), true, {}), make), "");
    std::string tables;
    for (const SqlTableInfo& t : l.schema->tables) tables += t.kind + " " + t.name + " " + std::to_string(t.columns.size()) + " ";
    check("SQLite: its tables", tables, "table cities 2 table people 3 view romans 1 ");
    check("SQLite: and nothing of it reached the file", ran(run(kSqliteKind, path, "select count(*) n, (select count(*) from sqlite_schema) t from people", false)), "n# t# | <3> <3>");
    ::unlink(path.c_str());
    check("SQLite: no such file", ran(run(kSqliteKind, path, "select 1", false)), "No such file or directory");

    // psql's answers.
    check("psql: rows", table(psql_answer("name,n,max\nRome,2,12.5\n\"a, \"\"b\"\"\nc\",1,\n", "select 1", 100)), "nameT n# max. | <Rome> <2> <12.5>| <a, \"b\"\nc> <1> <>");
    check("psql: no rows; one column of nulls", table(psql_answer("name\n", "select 1", 100)) + " / " + table(psql_answer("x\n\n\n", "select null as x from t", 100)), "nameT  / xT | <>| <>");
    check("psql: only so many", table(psql_answer("n\n1\n2\n3\n", "select 1", 2)), "n# | <1>| <2> ...");
    check("psql: what was done", table(psql_answer("INSERT 0 3\n", "insert into t", 9)) + "; " + table(psql_answer("CREATE TABLE\n", "create table t", 9)) + "; " +
                                     table(psql_answer("id,name\n9,Nice\nINSERT 0 1\n", "insert into t returning *", 9)) + "; " + table(psql_answer("UPDATE 12\n", "with x as (select 1) update t set a = 1", 9)) + "; " +
                                     table(psql_answer("?column?\nUPDATE 12\n", "select 'UPDATE 12'", 9)),
          "changed 3; nothing; changed 1 id# nameT | <9> <Nice>; changed 12; ?column?T | <UPDATE 12>");
    check("psql: an error, where it is", fault("ERROR:  42703: column p.nme does not exist\nLINE 2: SELECT p.nme, c.name FROM people p\n               ^\nHINT:  Perhaps you meant to reference the column \"p.name\".\nLOCATION:  errorMissingColumn, parse_relation.c:3854\n",
                                               "SELECT p.nme, c.name FROM people p", 1),
          "column p.nme does not exist. Perhaps you meant to reference the column \"p.name\". | p.nme | 42703 | ");
    check("psql: on a line of its own, tabs and wide letters before it",
          fault("ERROR:  42703: column \"zz\" does not exist\nLINE 3:   'é日', zz\n                 ^\n", "SELECT name,\n\t\n\t 'é日', zz\nFROM people"), "column \"zz\" does not exist | zz | 42703 | ");
    check("psql: a long line, cut at both ends",
          fault("FEHLER:  42P01: missing FROM-clause entry for table \"y\"\nLINE 1: ...aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa' AND y.nope > 3...\n                                                             ^\n",
                "SELECT 'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa' AND y.nope > 3 AND name LIKE 'x'"),
          "missing FROM-clause entry for table \"y\" | y.nope | 42P01 | ");
    check("psql: at the end", fault("ERROR:  42601: syntax error at end of input\nLINE 1: SELECT 1 +\n                  ^\n", "SELECT 1 +"), "syntax error at end of input | + | 42601 | ");
    check("psql: with no place; a detail", fault("ERROR:  23505: duplicate key value violates unique constraint \"t_pkey\"\nDETAIL:  Key (id)=(1) already exists.\nSCHEMA NAME:  public\n", "INSERT INTO t VALUES (1)"),
          "duplicate key value violates unique constraint \"t_pkey\". Key (id)=(1) already exists. |  | 23505 | ");
    check("psql: notices are not errors", fault("NOTICE:  42P07: relation \"t\" already exists, skipping\nLOCATION:  transformCreateStmt, parse_utilcmd.c:207\nWARNING:  01000: careful\nNOTICE:  00000: hello\n", "x"),
          "none |  | relation \"t\" already exists, skipping\ncareful\nhello");
    std::printf(failed ? "%d failed\n" : "sqldb: all passed\n", failed);
    return failed ? 1 : 0;
}

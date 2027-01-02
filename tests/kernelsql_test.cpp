// Where a SQL cell runs (kernelsql.hpp): the cell read, the kernels' answers,
// the one chosen, and what the others share with it first.
#include <cstdio>
#include <string>

#include "kernelsql.hpp"
#include "json.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    got:  %s\n    want: %s\n", what, got.c_str(), want.c_str());
    ++failed;
}

static std::string read(const char* code) {
    KernelSql q;
    std::string why, out;
    if (!kernel_sql_read(code, &q, &why)) return why;
    for (const std::string& s : q.statements) out += "<" + s + ">";
    for (const std::string& n : q.names) out += " " + n;
    return out + (q.as.empty() ? "" : " as " + q.as) + (q.changes ? " changes" : "") + (q.counts ? " counts" : "");
}

// What each kernel said of a, b and c, asked for `names`: "0 b<1" (run in the first, b shared by the second).
static std::string plan(std::vector<const char*> said, const std::vector<std::string>& names, i64 last = -1, i64 otherwise = -1) {
    std::vector<SqlHolder> kernels;
    for (const char* s : said) kernels.push_back(sql_holder(s));
    const SqlPlan p = sql_plan(kernels, names, last, otherwise);
    std::string out = std::to_string(p.host);
    for (const SqlPlan::Share& s : p.shares) out += " " + s.name + "<" + std::to_string(s.from);
    return out;
}

// A cell on a database, as it is asked to run it: each statement and the line it is on.
static std::string on_database(const char* code) {
    DatabaseSql q;
    std::string why, out;
    if (!database_sql_read(code, &q, &why)) return why;
    for (size_t i = 0; i < q.all.size(); ++i) out += " " + std::to_string(q.line(q.all[i].from)) + "<" + q.statements[i] + ">";
    return q.address + out;
}

// What it gave, as its outputs: a table's HTML and text, text, an error's.
static std::string gave(const char* code, const SqlRun& got, bool write = false) {
    DatabaseSql q;
    std::string why, out;
    if (!database_sql_read(code, &q, &why)) return why;
    for (const std::string& o : database_outputs(q, "shop.db", got, write)) {
        json::Doc d;
        if (!d.parse(o)) return "not JSON: " + o;
        const json::Value v = d.root();
        out += (out.empty() ? "" : " ;; ") + std::string(v["output_type"].str()) + ": ";
        if (v["output_type"].str() == "error") out += v["evalue"].str();
        else if (v["output_type"].str() == "stream") out += v["text"].str();
        else out += std::string(v["data"]["text/html"].str()) + " ;; " + std::string(v["data"]["text/plain"].str());
    }
    return out;
}

static SqlAnswer rows_of(std::vector<std::string> names, const std::vector<std::vector<std::string>>& rows, const std::vector<u8>& kinds) {
    SqlAnswer a;
    a.rows = std::make_shared<SqlTable>(std::move(names));
    for (size_t c = 0; c < kinds.size(); ++c) a.rows->saw(c, kinds[c]);
    for (const auto& r : rows) a.rows->add(r);
    a.rows->done();
    return a;
}

static void databases() {
    check("a cell on a database: where its statements are", on_database("%%sql\n-- blit: query shop.db\nselect 1;\n\nselect 2"), "shop.db 3<select 1> 5<select 2>");
    check("nothing in it", on_database("-- blit: query shop.db\n"), "no SQL in this cell");
    const std::string no = "a database's rows stay under its cell: \"-- blit: as NAME\" is for a query of data frames";
    check("a name for its rows: said why not, on either line", on_database("-- blit: query shop.db\n-- blit: as t\nselect 1") + "|" + on_database("-- blit: as t\n-- blit: query shop.db\nselect 1"), no + "|" + no);

    SqlRun got;
    got.answers = {SqlAnswer(), rows_of({"name", "n"}, {{"a<b", "1"}, {"", "12"}}, {4, 1})};
    check("the last one's rows, numbers to the right", gave("-- blit: query shop.db\nselect 0; select name, n from t", got),
          "display_data: <table class=\"dataframe\"><thead><tr><th style=\"text-align: left;\">name</th><th style=\"text-align: right;\">n</th></tr></thead><tbody><tr><td style=\"text-align: left;\">a&lt;b</td>"
          "<td style=\"text-align: right;\">1</td></tr><tr><td style=\"text-align: left;\"></td><td style=\"text-align: right;\">12</td></tr></tbody></table> ;; name   n\na<b    1\n      12 ;; stream: 2 rows \xC3\x97 2 columns\n");
    std::vector<std::vector<std::string>> many(1200, {"7"});
    got.answers = {rows_of({"n"}, many, {1})};
    const std::string all = gave("-- blit: query shop.db\nselect n from t", got);
    size_t shown = 0;
    for (size_t at = 0; (at = all.find("<td", at)) != std::string::npos; ++at) ++shown;
    got.answers[0].cut = true;
    const std::string cut = gave("-- blit: query shop.db\nselect n from t", got);
    check("the first 20 of them, and how many", std::to_string(shown) + all.substr(all.rfind(": ")) + cut.substr(cut.rfind(": ")), "20: 1,200 rows \xC3\x97 1 column\n: the first 1,200 rows \xC3\x97 1 column (blit keeps no more of them)\n");
    SqlAnswer changed;
    changed.changed = 1;
    changed.said = "a notice";
    got.answers = {changed};
    check("rows changed, and what the database said", gave("-- blit: query shop.db\nupdate t set a = 1", got, true), "stream: 1 row changed\na notice\n");
    got.answers = {SqlAnswer(), changed};
    check("a transaction left open", gave("-- blit: query shop.db\nbegin; update t set a = 1", got, true),
          "stream: 1 row changed\na notice\nThe transaction has no COMMIT: what was written in it was not kept\n");

    got.answers = {SqlAnswer()};
    got.failed = true;
    got.fault = {1, 7, 10, "no such column: nme"};
    check("one that fails: its line, and what stays of those before it", gave("-- blit: query shop.db\ndelete from u;\nselect nme from t", got, true) + " ;; " + gave("-- blit: query shop.db\nselect 1;\nselect\n nme from t", got),
          "error: shop.db, line 3: no such column: nme\n1 statement before it ran, and what was written stays ;; error: shop.db, line 4: no such column: nme\n1 statement before it ran");
    SqlRun gone;
    gone.why = "No such file or directory";
    check("a database that cannot be asked", gave("-- blit: query shop.db\nselect 1", gone), "error: shop.db: No such file or directory");
}

int main() {
    databases();
    check("a cell", read("-- blit: as totals\nselect a from t;\n"), "<select a from t> t as totals");
    check("a notebook's", read("%%sql\nselect 1"), "<select 1>");
    check("several statements", read("create table z as select * from a; insert into z from b; select * from z"), "<create table z as select * from a><insert into z from b><select * from z> z a b");
    check("one that gives no rows", read("create table z as from a") + " / " + read("insert into z values (1)") + " / " + read("insert into z values (1) returning *") + " / " + read("with q as (from a) delete from z"),
          "<create table z as from a> z a changes / <insert into z values (1)> z changes counts / <insert into z values (1) returning *> z counts / <with q as (from a) delete from z> a z changes counts");
    check("nothing in it", read("-- only a comment\n") + " / " + read("%%sql"), "no SQL in this cell / no SQL in this cell");
    check("a bad name", read("-- blit: as a b\nselect 1"), "\"a b\" is no name to keep the rows as: letters, digits and _");
    check("a notebook's SQL cell", std::string() + (is_sql_magic("%%sql\nselect 1") ? '1' : '0') + (is_sql_magic("\n%%sql duckdb://\nx") ? '1' : '0') + (is_sql_magic("%%sqlite x") ? '1' : '0') + (is_sql_magic("%sql select 1") ? '1' : '0') + (is_sql_magic("x") ? '1' : '0'), "11000");
    check("what its table is called", sql_rows_title("totals", "") + " / " + sql_rows_title("", "select a\n  from t") + " / " + sql_rows_title("", "select a_long_name, another_long_name, and_one_more from t"),
          "SQL: totals / SQL: select a from t / SQL: select a_long_name, another_long_name,\xE2\x80\xA6");

    const char* big = R"({"frames": {"a": {"bytes": 1000, "bound": false}}, "tables": [], "missing": []})";
    const char* small = R"({"frames": {"b": {"bytes": 10, "bound": false}}, "tables": [], "missing": []})";
    const char* none = R"({"frames": {}, "tables": [], "missing": []})";
    check("where the frame is", plan({none, big}, {"a"}, 0, 0), "1");
    check("where most of it is, the rest shared", plan({small, big}, {"a", "b"}), "1 b<0");
    check("an empty frame counts too", plan({none, R"({"frames": {"a": {"bytes": 0, "bound": false}}, "tables": [], "missing": []})"}, {"a"}, 0), "1");
    check("none of its tables a frame: the last, else the one said, else any", plan({none, none}, {"x"}, 1, 0) + " / " + plan({none, none}, {"x"}, -1, 1) + " / " + plan({none, none}, {}), "1 / 1 / 0");
    check("one that cannot run SQL shares what it has", plan({R"({"frames": {"a": {"bytes": 1000, "bound": false}}, "tables": [], "missing": ["duckdb"]})", none}, {"a"}, 0), "1 a<0");
    check("none can", plan({R"({"frames": {"a": {"bytes": 9, "bound": false}}, "tables": [], "missing": ["duckdb"]})", R"({"ok": false, "error": "no"})", ""}, {"a"}, 0, 1), "-1 a<0");
    check("a DuckDB with the table made there", plan({big, R"({"frames": {}, "tables": ["z"], "missing": []})"}, {"a", "z"}, 0), "1 a<0");
    const char* bound = R"({"frames": {"a": {"bytes": 1000, "bound": true}, "b": {"bytes": 1, "bound": false}}, "tables": [], "missing": []})";
    check("rows of a buffer are as near everywhere", plan({bound, small}, {"a", "b"}), "1 a<0");
    check("the host's own of a name both have", plan({big, big}, {"a"}, 1), "0");
    check("a name bound in one, its own in another", plan({bound, big}, {"a", "b"}), "1 b<0");

    if (!failed) std::printf("kernelsql: ok\n");
    return failed != 0;
}

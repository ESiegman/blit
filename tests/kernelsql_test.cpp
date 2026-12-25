// Where a SQL cell runs (kernelsql.hpp): the cell read, the kernels' answers,
// the one chosen, and what the others share with it first.
#include <cstdio>
#include <string>

#include "kernelsql.hpp"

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

int main() {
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

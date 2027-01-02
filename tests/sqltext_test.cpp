// SQL as text (sqltext.hpp): a file cut into statements, the one at the
// cursor, what writes, the tables a file makes, and what completes a word
// in each clause: SQLite's and PostgreSQL's SQL.
#include <cstdio>
#include <string>

#include "sqltext.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    got:  %s\n    want: %s\n", what, got.c_str(), want.c_str());
    ++failed;
}

static std::string cut(const std::string& text) {
    std::string out;
    for (const SqlStatement& s : sql_statements(text)) out += "<" + text.substr(s.from, s.to - s.from) + ">";
    return out;
}

// The statement at the | in a text, on a line.
static std::string at(std::string text) {
    const size_t c = text.find('|');
    text.erase(c, 1);
    const std::vector<SqlStatement> all = sql_statements(text);
    const i64 i = sql_statement_index(text, all, c);
    if (i < 0) return "none";
    const SqlStatement& s = all[static_cast<size_t>(i)];
    return sql_shown(std::string_view(text).substr(s.from, s.to - s.from));
}

static const SqlDialect& dialect(bool pg) {
    static constexpr std::string_view kF[] = {"count", "coalesce", "sum"};
    static constexpr std::string_view kS[] = {"PRAGMA"};
    static const SqlDialect lite{kF, kS, false}, post{kF, {}, true};
    return pg ? post : lite;
}

static const SqlSchema& shop() {
    static const SqlSchema s{{
        {"public", "people", "table", true, {{"id", "integer"}, {"name", "text"}, {"city_id", "integer"}, {"Order Date", "date"}}},
        {"public", "cities", "table", true, {{"id", "integer"}, {"country", "text"}}},
        {"audit", "log", "table", false, {{"at", "timestamp"}, {"what", "text"}}},
    }};
    return s;
}

// The first few of what is offered at the |.
static std::string offers(std::string text, bool asked = false, bool pg = false, size_t most = 6) {
    const size_t c = text.find('|');
    text.erase(c, 1);
    size_t from = 0;
    std::string out;
    size_t n = 0;
    for (const SqlOffer& o : sql_offers(text, c, shop(), dialect(pg), asked, &from)) {
        if (n++ >= most) break;
        out += (out.empty() ? "" : ", ") + o.insert + (o.detail.empty() ? "" : " (" + o.detail + ")");
    }
    return out;
}

static std::string made(const std::string& text) {
    std::string out;
    for (const SqlTableInfo& t : sql_tables_made(text, sql_statements(text))) {
        out += (out.empty() ? "" : "; ") + t.kind + " " + (t.schema.empty() ? "" : t.schema + ".") + t.name + ":";
        for (const SqlColumn& c : t.columns) out += " " + c.name + (c.type.empty() ? "" : "[" + c.type + "]");
    }
    return out;
}

int main() {
    check("cut at each ; outside quotes and comments", cut("-- a; b\nselect 'x;y', \"p;q\", `r;s`, [t;u] /* ; */ ; ;\nselect 2 -- end;\n"),
          "<select 'x;y', \"p;q\", `r;s`, [t;u]><select 2>");
    check("quotes in quotes, PostgreSQL's strings", cut("select 'it''s;', e'it\\'s;', $$a;b$$, $f$ $1; $$ ; $f$, $1, a[1]; select a[2]"),
          "<select 'it''s;', e'it\\'s;', $$a;b$$, $f$ $1; $$ ; $f$, $1, a[1]><select a[2]>");
    check("a trigger's body is the trigger's",
          cut("create trigger t after insert on a begin update b set c = case when 1 then 2 end; delete from d; end; select 1; begin; commit"),
          "<create trigger t after insert on a begin update b set c = case when 1 then 2 end; delete from d; end><select 1><begin><commit>");
    check("a function's BEGIN ATOMIC", cut("create function f() returns int begin atomic select 1; select 2; end; select 3"),
          "<create function f() returns int begin atomic select 1; select 2; end><select 3>");
    check("nothing in it", cut(" -- only this\n"), "");

    check("the one the cursor is in", at("select 1; sel|ect 2; select 3"), "select 2");
    check("after its ; on its line", at("select 1; -- one; two|\nselect 2"), "select 1");
    check("a blank line: the one before", at("select 1;\n|\nselect 2"), "select 1");
    check("on the next line: that one", at("select 1;\n|select 2"), "select 2");
    check("before them all", at("|-- a\nselect 1"), "select 1");
    check("none", at("-- a|"), "none");
    check("shown without its comments", at("select a, /* b */ c -- d\nfrom t|"), "select a,   c  from t");

    std::string w;
    for (const char* s : {"select 1", "insert into t values (1)", "with x as (select 1) select * from x", "with x as (select 1) delete from t", "explain delete from t", "explain analyze delete from t",
                          "select * from t for update", "begin", "begin read write", "set default_transaction_read_only = off", "vacuum", "create table t (a)", "(select 1)",
                          "with x as (delete from t returning *) select * from x", "pragma table_info(t)"})
        w += sql_writes(s) ? '1' : '0';
    check("what surely writes", w, "010101001111010");
    check("every row", std::string() + (sql_every_row("delete from t") ? '1' : '0') + (sql_every_row("update t set a = (select 1 where 1)") ? '1' : '0') + (sql_every_row("delete from t where a = 1") ? '1' : '0') +
                           (sql_every_row("insert into t values (1)") ? '1' : '0'),
          "1100");
    auto open = [](const char* s) { return std::string(sql_left_open(s, sql_statements(s)) ? "open" : "closed"); };
    check("a transaction left open", open("begin; delete from t") + " " + open("begin; rollback") + " " + open("begin; rollback to a") + " " + open("select 1"), "open closed open closed");

    auto named = [](const char* s) {
        std::string out;
        for (const std::string& n : sql_tables_named(s)) out += (out.empty() ? "" : " ") + n;
        return out;
    };
    check("the tables a query names", named("select a, b from sales s, \"Other One\" as o join cities using (id) left join cities c on c.x = s.x where s.y in (select y from inner_t) order by a, b"),
          "sales Other One cities inner_t");
    check("not a WITH's, a function's, a schema's, a file's",
          named("with recursive big(n) as (select 1 from base), small as not materialized (select * from big) select * from small, range(5), main.t, read_csv('a.csv'), 'b.parquet' where a is distinct from b"), "base");
    check("those it writes", named("insert into z (a, b) select x, y from w") + " / " + named("update t set a = 1 from u") + " / " + named("create table if not exists made as from sales") + " / " +
                                named("delete from t using a, b where true"),
          "z w / t u / made sales / t a b");
    check("DuckDB's own words", named("summarize sales") + " / " + named("describe t") + " / " + named("pivot sales on city using sum(n)") + " / " + named("from (sales join t on a = b) select c"), "sales / t / sales / sales t");
    auto kept = [](const char* s) {
        std::string name, why;
        return sql_result_name(s, &name, &why) ? "<" + name + ">" : why;
    };
    check("the name a cell's rows are kept under", kept("-- blit: as totals \nselect 1") + kept("%%sql\n-- blit: as t_2\nselect 1") + kept("select 1\n-- blit: as x") + kept("-- blit: query a.db"), "<totals><t_2><><>");
    check("one that is no name", kept("-- blit: as my rows\nselect 1") + " / " + kept("-- blit: as 2x"),
          "\"my rows\" is no name to keep the rows as: letters, digits and _ / \"2x\" is no name to keep the rows as: letters, digits and _");

    check("the database a file names", sql_header("-- blit: query /tmp/a b.db \r\nselect 1") + "|" + sql_header("-- blit: run\n") + "|" + sql_header("select 1"), "/tmp/a b.db||");
    const auto cell = [](const char* code) { return std::to_string(sql_cell_start(code)) + " " + sql_cell_database(code); };
    check("the database a cell names: a note's, a notebook's under its %%sql, either side of the name for its rows",
          cell("-- blit: query shop.db\nselect 1") + "|" + cell("\n%%sql\n-- blit: query postgresql://ada@db/shop\nselect 1") + "|" + cell("-- blit: as t\n-- blit: query shop.db\nselect 1"),
          "0 shop.db|7 postgresql://ada@db/shop|0 shop.db");
    check("none: another line first, no address, an extension's own %%sql line", cell("select 1\n-- blit: query shop.db") + "|" + cell("-- blit: query \nselect 1") + "|" + cell("%%sql sqlite://\nselect 1") + "|" + cell("%%sql"),
          "0 |0 |16 |5 ");
    check("names in quotes where they need them", sql_name("a_1", dialect(false)) + " " + sql_name("Name", dialect(false)) + " " + sql_name("Name", dialect(true)) + " " + sql_name("order", dialect(false)) + " " +
                                                      sql_name("a \"b\"", dialect(false)) + " " + sql_name("1a", dialect(false)),
          "a_1 Name \"Name\" \"order\" \"a \"\"b\"\"\" \"1a\"");
    check("the tables a file makes",
          made("create table if not exists a (id integer primary key, n numeric(10, 2) not null default (1 + 2), check (n > 0), \"x y\" text);\ncreate temp table s.b as select 1 as one, a.n, a.id + 1 two from a;\n"
               "create view v as select * from a;\ninsert into a values (1)"),
          "table a: id[integer] n[numeric(10, 2)] x y[text]; table s.b: one n[numeric(10, 2)] two; view v: id[integer] n[numeric(10, 2)] x y[text]");

    check("a table after FROM", offers("select * from pe|"), "people (table)");
    check("the tables, asked for; another schema's by its whole name", offers("select * from |", true), "people (table), cities (table), audit.log (table), public (schema), audit (schema)");
    check("not asked for, no letter typed", offers("select * from |"), "");
    check("JOIN, and after a comma", offers("select * from people join ci|") + " / " + offers("select * from people p, ci|"), "cities (table) / cities (table)");
    check("the columns of the table named after the cursor", offers("select na| from people"), "name (text \xC2\xB7 people), natural join");
    check("a table's alias, and its columns after the dot", offers("select p.| from people p join cities c"), "id (integer), name (text), city_id (integer), \"Order Date\" (date)");
    check("a schema's tables", offers("select * from audit.|"), "log (table)");
    check("a column two of them have: with its table", offers("select * from people p join cities c on i|"), "p.id (integer \xC2\xB7 p), c.id (integer \xC2\xB7 c), city_id (integer \xC2\xB7 p)");
    check("small letters give small words", offers("select * from people wh|"), "where, when");
    check("a word inside a name", offers("select * from people where cit|"), "city_id (integer \xC2\xB7 people)");
    check("INSERT's columns", offers("insert into cities (|) values (1)", true), "id (integer), country (text)");
    check("UPDATE's", offers("update people set nam| = 'x'"), "name (text \xC2\xB7 people)");
    check("a WITH's name, and its columns", offers("with big as (select id as big_id, name from people) select * from bi|") + " / " + offers("with big as (select id as big_id, name from people) select b| from big"),
          "big (WITH) / big_id (big), big");
    check("a subquery's columns", offers("select s.| from (select count(*) as n, p.name from people p) s"), "n, name (text)");
    check("the outer query's table, from inside", offers("select * from people p where exists (select 1 from cities c where c.id = p.|)"), "id (integer), name (text), city_id (integer), \"Order Date\" (date)");
    check("the inner ones first", offers("select * from people where city_id in (select c| from cities)", false, false, 3), "country (text \xC2\xB7 cities), city_id (integer \xC2\xB7 people), cities");
    check("a new name after AS: nothing", offers("select id as na| from people"), "");
    check("in a string or a comment: nothing", offers("select 'na|' from people") + offers("select 1 -- na|") + offers("select 12|"), "");
    check("a statement's first word", offers("sel|") + " / " + offers("select 1; pra|") + " / " + offers("select 1;\ndel|\nselect 2;"), "select / pragma / delete from");
    check("the next statement's tables are not this one's", offers("select na|; select * from cities", false, false, 1), "name (people)");
    check("a function", offers("select coa| from people"), "coalesce (function)");
    check("PostgreSQL's quotes", offers("select p.or| from people p", false, true), "\"Order Date\" (date)");
    check("typed whole already: nothing more", offers("select * from people|"), "");
    check("FROM not a source in EXTRACT", offers("select extract(year from at), wh| from audit.log", false, false, 1), "what (text \xC2\xB7 log)");

    auto place = [](const char* s, const char* m) {
        const auto [a, b] = sql_error_place(s, m);
        return std::to_string(a) + "-" + std::to_string(b);
    };
    check("where an error is, by its words", place("select p.nme from people p", "no such column: p.nme") + " " + place("select * form t", "near \"form\": syntax error") + " " + place("select * from \"no t\"", "no such table: main.no t") + " " +
                                                 place("select 1", "out of memory") + " " + place("select 1 +", "incomplete input") + " " +
                                                 place("insert into t (a, c) values (1, 2)", "table t has no column named c"),
          "7-12 9-13 14-20 0-0 9-10 18-19");
    check("a name whole", std::to_string(sql_token_end("select p.\"n m\" + 1", 7)) + " " + std::to_string(sql_token_end("select p . a", 7)) + " " + std::to_string(sql_token_end("a +", 2)), "14 12 3");

    // A page of SQL half typed, cut anywhere: read to its end each time.
    const std::string page = "with a(b) as (select [x, 'y' from (z) q, lateral f(1) g) insert into t (a, $$b$$ select e'\\' /* c */ from t where (1 = (select case when)) ; create table u (v w(1,2), as";
    for (size_t i = 0; i <= page.size(); ++i) {
        size_t from = 0;
        (void)sql_offers(page, i, shop(), dialect(false), true, &from);
        (void)sql_offers(std::string_view(page).substr(0, i), i, shop(), dialect(true), true, &from);
        (void)sql_tables_made(std::string_view(page).substr(i), sql_statements(std::string_view(page).substr(i)));
    }
    std::printf(failed ? "%d failed\n" : "sqltext: all passed\n", failed);
    return failed ? 1 : 0;
}

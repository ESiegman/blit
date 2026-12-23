// SQLite as sqldb.hpp has databases: a file here, or on another machine
// (asked there by blit's agent, and only read). Its statements are checked
// in a copy of the database that has its tables and none of their rows,
// where the file's own CREATE TABLEs are made as they are come to, so that
// what follows them is checked too and nothing reaches the database.
#include <algorithm>
#include <tuple>

#include "remote.hpp"
#include "sqldb.hpp"

namespace blit {

namespace {

constexpr std::string_view kFunctions[] = {
    "abs", "avg", "char", "coalesce", "concat", "concat_ws", "count", "cume_dist", "date", "datetime", "dense_rank", "first_value", "format", "glob", "group_concat", "hex",
    "ifnull", "iif", "instr", "json", "json_array", "json_each", "json_extract", "json_group_array", "json_group_object", "json_object", "julianday", "lag", "last_insert_rowid",
    "last_value", "lead", "length", "like", "lower", "ltrim", "max", "min", "nth_value", "ntile", "nullif", "percent_rank", "printf", "quote", "random", "rank", "replace", "round",
    "row_number", "rtrim", "sign", "strftime", "string_agg", "substr", "sum", "time", "timediff", "total", "trim", "typeof", "unicode", "unixepoch", "upper"};
constexpr std::string_view kStatements[] = {"PRAGMA", "EXPLAIN QUERY PLAN", "CREATE TRIGGER", "CREATE VIRTUAL TABLE", "REPLACE INTO", "ATTACH DATABASE", "VACUUM", "ANALYZE"};

std::shared_ptr<SqlDb> opened(const std::string& path, bool write, std::string* why) {
    if (!is_remote(path)) return SqlDb::open_file(path, why, write);
    if (write) return *why = "blit writes only to databases on this machine", nullptr;
    std::string there;
    std::shared_ptr<Remote> r = remote_for(path, &there, 30'000);
    if (!r) return *why = remote_error(path), nullptr;
    if (r->agent_level() < 7) return *why = "blit's agent there is too old to be asked in SQL", nullptr;
    return SqlDb::on(std::move(r), there, why);
}

bool owns(std::string_view address) { return address.find("://") == std::string_view::npos || is_remote(address); }

std::string shown(std::string_view address) { return std::string(address.substr(address.find_last_of('/') + 1)); }

bool reaches(std::string_view address) { return is_remote(address); }

// A statement for the copy: one that makes, changes or drops a table, a view, an index or a trigger.
bool makes(std::string_view statement) {
    const std::string w = sql_first_word(statement);
    return w == "create" || w == "drop" || w == "alter";
}

SqlLook look(const SqlTarget& to, std::string_view text, const std::vector<SqlStatement>& all, bool, std::stop_token stop) {
    SqlLook out;
    const std::shared_ptr<SqlDb> db = opened(to.address, false, &out.why);
    if (!db) return out;
    std::unique_ptr<SqlDb> copy = SqlDb::from_bytes({}, &out.why);
    if (!copy) return out;
    copy->time_limit(500);
    // (The tables first, then what is over them.)
    SqlSaid said;
    const auto made = db->ask("SELECT sql, name, type FROM sqlite_schema WHERE sql IS NOT NULL AND name NOT LIKE 'sqlite!_%' ESCAPE '!' "
                              "ORDER BY CASE type WHEN 'table' THEN 0 WHEN 'index' THEN 1 WHEN 'view' THEN 2 ELSE 3 END, rowid",
                              ~0ull, stop, {}, false, &said);
    if (!made) return out.why = said.why, out;
    std::vector<std::string> not_copied;
    for (u64 r = 0; r < made->rows() && !stop.stop_requested(); ++r) {
        SqlSaid s;
        if (!copy->ask(made->cell(r, 0), 0, stop, {}, true, &s) && s.why.find("already exists") == std::string::npos) not_copied.push_back(made->cell(r, 1));  // (a virtual table of a module blit has not)
    }
    auto schema = std::make_shared<SqlSchema>();
    if (const auto t = copy->ask("SELECT s.name, s.type, c.name, c.type FROM sqlite_schema s, pragma_table_info(s.name) c WHERE s.type IN ('table', 'view') "
                                 "AND s.name NOT LIKE 'sqlite!_%' ESCAPE '!' ORDER BY s.type, s.name, c.cid",
                                 ~0ull, stop, {}, false, &said)) {
        for (u64 r = 0; r < t->rows(); ++r) {
            const std::string name = t->cell(r, 0);
            if (schema->tables.empty() || schema->tables.back().name != name) schema->tables.push_back({{}, name, t->cell(r, 1), true, {}});
            schema->tables.back().columns.push_back({t->cell(r, 2), t->cell(r, 3)});
        }
    }
    out.schema = schema;
    bool attached = false;
    for (size_t i = 0; i < all.size() && !stop.stop_requested(); ++i) {
        const std::string_view s = text.substr(all[i].from, all[i].to - all[i].from);
        SqlSaid err;
        const std::string first = sql_first_word(s);
        if (first == "attach") attached = true;
        // (What it makes is made in the copy, from tables with no rows; one
        // that goes on past the limit all the same is not wrong for that.)
        bool good = copy->check(s, &err);
        if (good && makes(s)) good = copy->ask(s, 0, stop, {}, true, &err) != nullptr || err.why.empty() || err.why == "interrupted";
        if (good) continue;
        if (attached && (err.why.starts_with("no such table") || err.why.starts_with("unknown database"))) continue;
        if (err.why.starts_with("no such table: sqlite_")) continue;
        if (std::ranges::any_of(not_copied, [&](const std::string& n) { return err.why.find(n) != std::string::npos; })) continue;
        if (err.why.find("already exists") != std::string::npos) continue;  // (the file has been run: what it makes is there)
        SqlFault f{i, 0, 0, err.why};
        if (err.at >= 0 && static_cast<size_t>(err.at) < s.size()) f.from = static_cast<size_t>(err.at), f.to = sql_token_end(s, f.from);
        else std::tie(f.from, f.to) = sql_error_place(s, err.why);
        out.faults.push_back(std::move(f));
    }
    return out;
}

SqlRun run(const SqlTarget& to, const std::vector<std::string>& statements, bool write, u64 most, std::stop_token stop) {
    SqlRun out;
    const std::shared_ptr<SqlDb> db = opened(to.address, write, &out.why);
    if (!db) return out;
    for (size_t i = 0; i < statements.size(); ++i) {
        SqlSaid said;
        std::shared_ptr<SqlTable> t = db->ask(statements[i], most, stop, sql_shown(statements[i]), write, &said);
        if (!t) {
            if (stop.stop_requested()) return out;
            out.failed = true, out.writes = said.writes;
            out.fault = {i, 0, 0, said.why};
            if (said.at >= 0 && static_cast<size_t>(said.at) < statements[i].size()) out.fault.from = static_cast<size_t>(said.at), out.fault.to = sql_token_end(statements[i], out.fault.from);
            else std::tie(out.fault.from, out.fault.to) = sql_error_place(statements[i], said.why);
            return out;
        }
        SqlAnswer a;
        if (!t->columns().empty()) a.rows = std::move(t);
        a.cut = said.cut;
        const std::string w = sql_first_word(statements[i]);
        if (said.changed > 0 || w == "insert" || w == "update" || w == "delete" || w == "replace") a.changed = said.changed;
        out.answers.push_back(std::move(a));
    }
    return out;
}

}  // namespace

constinit const SqlKind kSqliteKind = {
    .name = "SQLite", .program = nullptr, .pick = "A SQLite file", .typed = "", .example = "a SQLite file's path", .dialect = {kFunctions, kStatements, false}, .starter = "SELECT name, type FROM sqlite_schema ORDER BY name;",
    .owns = owns, .shown = shown, .reaches = reaches, .look = look, .run = run,
};

}  // namespace blit

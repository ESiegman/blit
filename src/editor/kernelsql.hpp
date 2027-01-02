#pragma once
// Where a SQL cell is run, and over what: the cell read (its statements, the
// tables they name, the name its rows are kept under), and the kernel chosen
// for it from what each said it holds (kerneldata.hpp's "frames"). A query
// goes to the data: the kernel with most of what it names runs it, and only
// frames of other kernels cross, each through a buffer both have mapped.
// A cell that names a database (-- blit: query ADDRESS) is none of theirs: it
// is read here for the SQL feature to run (appsql.hpp), and what it gave
// written as the outputs a kernel would have sent.
// Pure: nothing is asked or run here.
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "kernel.hpp"
#include "sqldb.hpp"

namespace blit {

// The cell's code (a notebook's %%sql line on it or not) as a kernel is
// asked to run it. False, and why: nothing in it to run, or its name is none.
bool kernel_sql_read(std::string_view code, KernelSql* out, std::string* why);
std::string sql_rows_title(std::string_view name, std::string_view code);  // what a table of its rows is called: "SQL: totals", else the query's start
bool is_sql_magic(std::string_view code);  // a notebook's cell that starts with %%sql

// What one kernel answered when asked which of the names are frames there.
struct SqlHolder {
    struct Frame {
        u64 bytes = 0;
        bool bound = false;  // of a buffer already: its rows are not that kernel's own
    };
    std::map<std::string, Frame> frames;
    std::vector<std::string> tables;   // those of its DuckDB's own
    std::vector<std::string> missing;  // what it would need to run SQL
    bool answered = false;
};
SqlHolder sql_holder(std::string_view answer);  // (the answer's JSON)

struct SqlPlan {
    i64 host = -1;  // the kernel that runs it, of those given; -1: none can, one is to be started
    struct Share {
        size_t from = 0;
        std::string name;
    };
    std::vector<Share> shares;  // the frames written to buffers first
};
// `last`: the kernel that ran SQL last (its DuckDB has the tables made
// there), -1 none; `otherwise`: the one to run it when nothing says where,
// -1 none.
SqlPlan sql_plan(std::span<const SqlHolder> kernels, const std::vector<std::string>& names, i64 last, i64 otherwise);

// A cell on a database (sql_cell_database), read.
struct DatabaseSql {
    std::string address, code;
    std::vector<SqlStatement> all;  // (their places in the code)
    std::vector<std::string> statements;
    size_t line(size_t at) const;   // the line of the cell a byte of it is in, from 1
};
// False, and why: nothing in it to run, or it has a name for its rows, which
// a database's do not get.
bool database_sql_read(std::string_view code, DatabaseSql* out, std::string* why);
// What running it gave, as Jupyter's outputs: the last statement's first rows
// and how many there are, or how many it changed; or why it failed. `shown`:
// the database's short name; `write`: it was let write.
std::vector<std::string> database_outputs(const DatabaseSql& q, std::string_view shown, const SqlRun& got, bool write);

// What came of one asked to run.
struct DatabaseSaid {
    std::string why;                   // it was not run
    bool ok = false;
    std::vector<std::string> outputs;
    std::shared_ptr<TableSource> rows; // all those kept (null: it gives none), and what a table of them is called
    std::string title;
    double ms = 0;
};
// One asked to run. `began` is told the database's short name once it is sent
// there, `done` how it ended, both on the main thread, never before the call
// that asks has returned; `done` once, however it ends (but as blit quits).
struct DatabaseAsk {
    std::string code;
    std::string path;       // the file it is in: a database's path is from its folder
    std::stop_source stop;  // (asked to: it ends, and says so)
    std::function<void(const std::string& shown)> began;
    std::function<void(const DatabaseSaid& said)> done;
};

}  // namespace blit

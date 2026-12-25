#pragma once
// Where a SQL cell is run, and over what: the cell read (its statements, the
// tables they name, the name its rows are kept under), and the kernel chosen
// for it from what each said it holds (kerneldata.hpp's "frames"). A query
// goes to the data: the kernel with most of what it names runs it, and only
// frames of other kernels cross, each through a buffer both have mapped.
// Pure: nothing is asked or run here.
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "kernel.hpp"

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

}  // namespace blit

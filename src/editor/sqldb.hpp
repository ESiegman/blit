#pragma once
// The databases blit runs SQL on, each kind an adapter: SqlKind says which
// addresses are its own, and how its tables are listed, a file's statements
// checked without running them, and statements run. One file each
// (sqldb_sqlite.cpp: a file, through the SQLite linked in; sqldb_postgres.cpp:
// PostgreSQL, through its own psql), and the list of them in sqldb.cpp: a new
// kind is a file and a line there. What asks (src/app/appsql.cpp) names no
// kind. Every call may take as long as the database does: never on the main
// thread.
#include <memory>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "sql.hpp"
#include "sqltext.hpp"

namespace blit {

// Which database: its address as a file's first line has it (a file's whole
// path, postgresql://...), and a password said in this session (never written
// down).
struct SqlTarget {
    std::string address, password;
};

// What is wrong with a statement (`at` its place in the list), and where in
// it (from == to: the whole of it).
struct SqlFault {
    size_t at = 0;
    size_t from = 0, to = 0;
    std::string message;
};

// A file's statements looked at.
struct SqlLook {
    std::string why;               // the database could not be asked ("" : it was)
    bool missing = false;          // (its program is not installed: SqlKind::program)
    std::shared_ptr<const SqlSchema> schema;  // (null: not asked for)
    std::vector<SqlFault> faults;
};

// One statement's answer.
struct SqlAnswer {
    std::shared_ptr<SqlTable> rows;  // (null: it gives none)
    bool cut = false;                // (there were more)
    i64 changed = -1;                // rows it inserted, changed or deleted (-1: not that kind)
    std::string said;                // what the database said of it (a notice)
};

struct SqlRun {
    std::vector<SqlAnswer> answers;  // the statements done, in order
    std::string why;                 // the database could not be asked
    bool missing = false;
    bool failed = false;
    SqlFault fault;                  // (failed) the one that stopped it
    bool writes = false;             // (failed) it was run read only, and it writes: nothing was written
};

struct SqlKind {
    const char* name;     // "SQLite"
    const char* program;  // what it needs installed (install.hpp's key; null: nothing)
    const char* pick;     // what choosing one is called ("A SQLite file")
    const char* typed;    // how its address starts, to be typed on ("": it is a file, picked, and its tables open in a table tab)
    const char* example;  // an address, to be said to the user
    SqlDialect dialect;
    const char* starter;  // a new query buffer's statement
    bool (*owns)(std::string_view address);
    std::string (*shown)(std::string_view address);  // its short name ("people.db", "shop on db.lan")
    bool (*reaches)(std::string_view address);       // asking it reaches another machine
    // The statements checked, none of them run (but for what makes tables,
    // in a copy that has only the database's empty tables, where the kind
    // has one); `schema`: its tables listed too.
    SqlLook (*look)(const SqlTarget& to, std::string_view text, const std::vector<SqlStatement>& all, bool schema, std::stop_token stop);
    // The statements run in order in one session, up to the first that
    // fails; read only unless `write`. Up to `most` rows of each kept.
    SqlRun (*run)(const SqlTarget& to, const std::vector<std::string>& statements, bool write, u64 most, std::stop_token stop);
};

std::span<const SqlKind* const> sql_kinds();
const SqlKind* sql_kind_of(std::string_view address);  // (null: no kind's)

extern const SqlKind kSqliteKind, kPostgresKind;

// An address as it may be written down: a password in it taken out, into
// *password.
std::string sql_address_bare(std::string_view address, std::string* password);

// psql's answers, read (sqldb_postgres.cpp; here for its tests).
// Its output for one statement (--csv, and the line saying what was done).
SqlAnswer psql_answer(std::string_view out, std::string_view statement, u64 most);
// Its errors (VERBOSITY verbose) for one statement: the last one; what is
// said apart from errors into *said; the state ("42703") into *state.
// `before`: the lines blit put before the statement. False: there is none.
bool psql_fault(std::string_view err, std::string_view statement, int before, SqlFault* fault, std::string* state, std::string* said);

}  // namespace blit

#pragma once
// SQL as text: a file cut into its statements, what one is (whether it
// writes, to every row), the database a file names on its first line, and
// what completes the word at the cursor (tables after FROM, the columns of
// those the statement names, their aliases, functions, keywords). Pure:
// text in, data out. The databases themselves are sqldb.hpp's; this reads
// SQLite's and PostgreSQL's SQL alike ("a", `a`, [a], '' and E'\'', $$...$$,
// comments, a trigger's BEGIN ... END).
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct SqlToken {
    enum Kind : u8 { kWord, kQuoted, kString, kNumber, kPunct, kComment } kind = kPunct;
    size_t a = 0, b = 0;  // its bytes
};
std::vector<SqlToken> sql_tokens(std::string_view text);

// A statement: from its first word to its last (its ; and the comments
// around it left out), and the part of the text that is its own (to after its ;).
struct SqlStatement {
    size_t from = 0, to = 0;
    size_t part_from = 0, part_to = 0;
};
std::vector<SqlStatement> sql_statements(std::string_view text);
// The one the cursor is in (its place in the list): on a blank line between
// two, or after a ; on its line, the one before. -1: there is none.
i64 sql_statement_index(std::string_view text, const std::vector<SqlStatement>& all, size_t at);
// A statement on one line of words to be shown: its comments a space each.
std::string sql_shown(std::string_view statement);

// Whether a statement surely writes, by its words (INSERT, CREATE, a WITH
// that ends in DELETE, BEGIN READ WRITE): asked about before it is run. The
// database has the last word: what is not known here runs read only, and is
// asked about when the database says that it writes.
bool sql_writes(std::string_view statement);
// An UPDATE or DELETE with no WHERE.
bool sql_every_row(std::string_view statement);
// Its first word, in small letters.
std::string sql_first_word(std::string_view statement);
// Whether these statements, run in order, end inside a transaction (BEGIN with no COMMIT).
bool sql_left_open(std::string_view text, const std::vector<SqlStatement>& all);

// The names a statement reads rows from or writes them to as tables (after
// FROM, JOIN, INTO, UPDATE, TABLE, DuckDB's DESCRIBE and SUMMARIZE...), each
// once: not those of its own WITH, not functions, nor names in a schema.
std::vector<std::string> sql_tables_named(std::string_view statement);
// "-- blit: as NAME", a SQL cell's first line (or the one after a notebook's
// %%sql): what its rows are kept as ("": not said). False, and why, for one
// that is no name.
bool sql_result_name(std::string_view text, std::string* name, std::string* why);

// "-- blit: query ADDRESS", a file's first line: the address ("": none).
std::string sql_header(std::string_view text);
std::string sql_header_line(std::string_view address);

// A SQL cell's (a notebook's, a note's): where its SQL starts, past a
// notebook's %%sql line; and the address that names its database, in the same
// words on its first line (or the one after "-- blit: as NAME"). "": none,
// and it is a query of data frames.
size_t sql_cell_start(std::string_view code);
std::string sql_cell_database(std::string_view code);

// A database's tables, as completion needs them.
struct SqlColumn {
    std::string name, type;
};
struct SqlTableInfo {
    std::string schema, name, kind;  // kind: "table", "view"
    bool bare = true;                // its name alone finds it (it is on the search path)
    std::vector<SqlColumn> columns;
};
struct SqlSchema {
    std::vector<SqlTableInfo> tables;
};
// The tables a file's own CREATE TABLE and CREATE VIEW statements make.
std::vector<SqlTableInfo> sql_tables_made(std::string_view text, const std::vector<SqlStatement>& all);

// What one database's SQL has of its own.
struct SqlDialect {
    std::span<const std::string_view> functions, statements;  // (statements: the words one starts with, besides everyone's)
    bool folds_lower = false;  // a name with a capital in it needs quotes (PostgreSQL's)
};
// A name as SQL has it: in quotes where it needs them.
std::string sql_name(std::string_view name, const SqlDialect& dialect);

struct SqlOffer {
    enum Kind : u8 { kColumn, kTable, kSchema, kAlias, kFunction, kKeyword } kind = kKeyword;
    std::string label, insert, detail;
};
// What completes the word that ends at `at` in the text, the best first;
// *from: where it starts. `asked`: with no letter typed yet, too.
std::vector<SqlOffer> sql_offers(std::string_view text, size_t at, const SqlSchema& schema, const SqlDialect& dialect, bool asked, size_t* from);

// Where in a statement an error is that the database gave no place for: the
// name or the word its message quotes (from, to; both 0: not found).
std::pair<size_t, size_t> sql_error_place(std::string_view statement, std::string_view message);
// The end of the name (p.name whole) or other token at a place in a statement.
size_t sql_token_end(std::string_view statement, size_t at);

}  // namespace blit

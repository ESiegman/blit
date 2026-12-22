#pragma once
// SQLite, linked in (third_party/sqlite, compiled as C): a database opened
// read only (or to be written to, where the user said so) and asked in SQL, its answers kept as a table's rows
// (table.hpp). SQLite is built multi-threaded, not serialized: a
// connection is one thread's at a time (each call holds it whole, so two
// threads may ask one database in turn), and a stop token interrupts what
// it is doing.
#include <memory>
#include <mutex>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "table.hpp"

struct sqlite3;

namespace blit {
class Remote;
}

namespace blit {

// An answer's rows, held whole: each row's cells one after another, each
// its length and its text (a null as an empty cell, a blob as hex).
class SqlTable final : public TableSource {
public:
    explicit SqlTable(std::vector<std::string> names, std::string what = {});
    const std::vector<TableColumn>& columns() const override { return cols_; }
    u64 rows() const override { return starts_.size() - 1; }
    void row(u64 r, std::vector<std::string>& out) const override;
    std::string cell(u64 r, u32 c) const override;
    std::string kind() const override { return what_; }

    void add(const std::vector<std::string>& cells);  // (a row)
    // (a cell's kind, for done's types, where the rows come from elsewhere: 1 a whole number, 2 another number, 4 text)
    void saw(size_t col, u8 kind) {
        if (col < seen_.size()) seen_[col] |= kind;
    }
    void done();                                      // (the columns' types, from the values' kinds seen)

private:
    friend class SqlDb;
    std::vector<TableColumn> cols_;
    std::string what_;
    std::string data_;
    std::vector<u64> starts_{0};
    std::vector<u8> seen_;  // (each column's: 1 a whole number seen, 2 another number, 4 text)
};

// What came of a statement besides its rows.
struct SqlSaid {
    std::string why;      // why it failed (empty and no rows: it was stopped)
    i64 at = -1;          // the byte of it the error is at (-1: not known)
    bool writes = false;  // (it failed) it writes, and what reads was asked for
    bool cut = false;     // there were more rows
    i64 changed = -1;     // the rows it inserted, changed or deleted (-1: none could be)
};

class SqlDb {
public:
    ~SqlDb();
    SqlDb(const SqlDb&) = delete;
    SqlDb& operator=(const SqlDb&) = delete;

    // A file here, read only, or a database's bytes (fetched from another
    // machine). Null with *why when it is not a SQLite database.
    static std::unique_ptr<SqlDb> open_file(const std::string& path, std::string* why, bool write = false);
    static std::unique_ptr<SqlDb> from_bytes(std::string_view bytes, std::string* why);
    // One on another machine, asked there by blit's agent (kQuery): only
    // answers cross. Null with *why when it is not a SQLite database.
    static std::unique_ptr<SqlDb> on(std::shared_ptr<Remote> remote, std::string there, std::string* why);
    bool remote() const { return remote_ != nullptr; }

    // The answer to `sql`, up to `most` rows (*cut: there were more); null
    // with *why when it fails, or stopped (*why empty). `what` names it on
    // the tests' dumps.
    std::unique_ptr<SqlTable> query(std::string_view sql, u64 most, std::stop_token stop, std::string_view what, bool* cut, std::string* why);
    // The same, and what came of it; `write`: one that writes may run (of
    // a database opened to be written to). Not of another machine's, which
    // is only read. A statement with no columns gives a table of none.
    std::unique_ptr<SqlTable> ask(std::string_view sql, u64 most, std::stop_token stop, std::string_view what, bool write, SqlSaid* said);
    // A statement checked, not run: whether it is right as the database is now.
    bool check(std::string_view sql, SqlSaid* said);
    // Whether a transaction a statement began is still open.
    bool in_transaction() const;
    // The most each statement may take from here on (0: no limit); past it, it fails, "interrupted".
    void time_limit(u32 ms) { limit_ms_ = ms; }
    // Its tables and views: name, kind, rows (a table's, counted), columns.
    std::unique_ptr<SqlTable> objects(std::stop_token stop, std::string* why);

    static std::string quoted(std::string_view name);  // ("a name" in SQL)

private:
    SqlDb() = default;
    std::unique_ptr<SqlTable> run(std::string_view sql, u64 most, std::stop_token stop, std::string_view what, bool write, SqlSaid* said);
    std::unique_ptr<SqlTable> run(std::string_view sql, u64 most, std::stop_token stop, std::string_view what, bool* cut, std::string* why);
    sqlite3* db_ = nullptr;
    std::shared_ptr<Remote> remote_;  // (asked there: no db_)
    std::string there_;
    u32 limit_ms_ = 0;
    std::mutex mu_;
};

bool is_db_path(std::string_view path);  // .db, .db3, .sqlite, .sqlite3

}  // namespace blit

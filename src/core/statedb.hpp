#pragma once
// blit's own state kept in SQLite (third_party/sqlite): one database for
// each scope (blit's own, state.db in its state folder; a project's,
// beside its other state), opened in WAL mode (synchronous=NORMAL, a busy
// timeout, the WAL file kept small), its tables made and changed by
// numbered migrations (PRAGMA user_version), each capped table kept under
// its rows and bytes (the oldest rows going first) and the whole file
// under a size, pages freed given back. A file that is not a database, or
// is damaged, is moved aside (".broken-TIME") and a new one started. One
// connection, guarded: any thread may call it, one at a time.
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

struct sqlite3;

namespace blit {

// A value bound into a statement, or read from a row.
struct StateValue {
    enum Kind : u8 { kNull, kInt, kReal, kText, kBlob };
    Kind kind = kNull;
    i64 i = 0;
    double r = 0;
    std::string s;  // (kText's and kBlob's)

    StateValue() = default;
    StateValue(i64 v) : kind(kInt), i(v) {}
    StateValue(int v) : kind(kInt), i(v) {}
    StateValue(u64 v) : kind(kInt), i(static_cast<i64>(v)) {}
    StateValue(double v) : kind(kReal), r(v) {}
    StateValue(std::string_view v) : kind(kText), s(v) {}
    StateValue(const char* v) : kind(kText), s(v) {}
    StateValue(std::string v) : kind(kText), s(std::move(v)) {}
    static StateValue blob(std::string_view bytes) {
        StateValue v(bytes);
        v.kind = kBlob;
        return v;
    }
    i64 integer() const { return kind == kInt ? i : kind == kReal ? static_cast<i64>(r) : 0; }
    const std::string& text() const { return s; }
};
using StateRow = std::vector<StateValue>;

class StateDb;

// One step of the schema: `sql` run, then `also` (data moved in from the
// files kept before), all in one transaction that sets user_version to
// `version`. `then` is run once that is kept, on the disk too: what `also`
// moved in is taken away there, never before. Steps are numbered from 1, in
// order, never changed once released: a change is a new step.
struct StateMigration {
    int version = 0;
    std::string sql;
    std::function<bool(StateDb&, std::string* why)> also;
    std::function<void()> then = {};
};

// A table kept small: its oldest rows (by `oldest`, then rowid) dropped
// while it has more than `rows` or their sizes (`size`, an expression of a
// row's columns, in bytes) add up to more than `bytes`. 0: no such limit.
// The table must have a rowid. `spare`: an expression true of the rows that
// stay whatever comes (they count for no limit).
struct StateCap {
    std::string table, oldest, size;
    u64 rows = 0, bytes = 0;
    std::string spare = {};
};

struct StateSchema {
    std::string name;                         // (said in messages: "blit's state")
    std::vector<StateMigration> migrations;   // in order, from version 1
    std::vector<StateCap> caps;
    bool keep_before = false;  // a copy of the file made before a newer blit's steps change it (FILE.vN): what a blit gone back to opens
    u64 file_bytes = 0;  // the pages in use at most this (0: no limit): the capped tables' oldest rows go first
};

// SQL that is not blit's own (a plugin's: blit.db), and what came of it. It
// reads and writes the database it is asked of and no other file, and
// leaves its settings and the transaction it runs in alone.
struct StateGuest {
    std::string sql;                                        // one statement, or several with no values bound
    std::vector<StateValue> args;                           // its ?s, in turn
    std::vector<std::pair<std::string, StateValue>> named;  // or its :names (without the colon)
    std::string keep;                                       // a table it may read but not change ("": none)
    u64 until = 0;                                          // (now_ns()) stopped then; 0: no limit
    std::function<void(const std::vector<std::string>&)> columns;  // told the answer's columns, before its rows
    std::function<bool(const StateRow&)> row;               // each row (false: no more wanted)

    enum End : u8 { kDone, kFailed, kFull, kStopped };  // (kFull: past the database's cap; kStopped: past `until`)
    i64 changes = 0;  // rows written
    i64 last_id = 0;  // the last row put in
};

class StateDb {
public:
    ~StateDb();
    StateDb(const StateDb&) = delete;
    StateDb& operator=(const StateDb&) = delete;

    // Opened (made, with its folder, if not there) and brought up to the
    // schema's last version. A file that is not a database, or is damaged,
    // is moved aside and a new one made (*note says so). Null, with why:
    // it cannot be opened or made, a migration failed (the file is left as
    // it was), or a newer blit made it (a version this one does not know)
    // and left no copy from before (keep_before: that one is opened).
    static std::unique_ptr<StateDb> open(const std::string& path, const StateSchema& schema, std::string* why, std::string* note = nullptr);

    const std::string& path() const { return path_; }
    int version();

    // A statement run, ? bound to args in turn. A damaged database found on
    // the way is moved aside and started again (the call fails).
    bool exec(std::string_view sql, const std::vector<StateValue>& args = {}, std::string* why = nullptr);
    // One run once for each of `rows` (its ?s bound to it in turn), read by
    // SQLite only once: for many rows at a time, in a transaction. Stops at
    // the first that fails.
    bool exec_each(std::string_view sql, const std::vector<StateRow>& rows, std::string* why = nullptr);
    // Each row of its answer to `row` (false: no more wanted).
    bool query(std::string_view sql, const std::vector<StateValue>& args, const std::function<bool(const StateRow&)>& row, std::string* why = nullptr);
    // The first column of the first row (none: no row, or it failed).
    std::optional<StateValue> one(std::string_view sql, const std::vector<StateValue>& args = {});
    i64 last_id();

    // All that `fn` does or none of it (false from fn, or a failure, rolls
    // it back). Nested, it is part of the outer one.
    bool transaction(const std::function<bool()>& fn, std::string* why = nullptr);
    // The same in two halves, for one whose middle is not a function here
    // (a script's): begun (nested too), then kept or undone. How many are open.
    bool begin(std::string* why = nullptr);
    bool end(bool keep, std::string* why = nullptr);
    int depth() const { return depth_; }

    // A guest's SQL run (see StateGuest).
    StateGuest::End ask(StateGuest& g, std::string* why);
    // The most the file may come to (0: no limit): a write past it fails and
    // changes nothing. A file larger than that already grows no more.
    void cap(u64 bytes);

    // The caps kept: each capped table's oldest rows over its own limits
    // dropped, then, while the pages in use are over file_bytes, the oldest
    // quarter of each capped table's, and the pages freed given back. The
    // rows dropped.
    u64 trim();
    // The bytes of the pages in use (not those free).
    u64 used_bytes();
    // The WAL written into the database and emptied.
    void checkpoint();

    // (Tests: whether it was found damaged and started again since opened.)
    u32 restarts() const { return restarts_; }

private:
    StateDb() = default;
    bool start(std::string* why, std::string* note);
    bool migrate(std::string* why);
    void copy_before(int have);
    bool restart(const std::string& reason);
    bool damaged(int code) const;
    bool undone(std::string* why) const;
    bool run(std::string_view sql, const std::vector<StateValue>& args, const std::function<bool(const StateRow&)>* row, std::string* why);
    u64 trim_table(const StateCap& c);
    void put_cap();

    std::recursive_mutex mu_;
    sqlite3* db_ = nullptr;
    std::string path_;
    StateSchema schema_;
    int depth_ = 0;  // (transactions open, nested)
    u32 restarts_ = 0;
    u64 cap_ = 0;
};

// The file a damaged database at `path` is moved aside to, at `when`
// (seconds since 1970): path.broken-YYYYMMDD-HHMMSS.
std::string state_broken_name(const std::string& path, i64 when);

// The copy of a database at `path` made before it left `version` (StateSchema::keep_before).
std::string state_before_name(const std::string& path, int version);

}  // namespace blit

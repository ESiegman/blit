// blit's own state in SQLite (statedb.hpp).
#include "statedb.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>

#include "fsio.hpp"
#include "sqlite3.h"

namespace blit {

namespace {
constexpr int kBusyMs = 3000;  // how long another connection's writes are waited for
}

std::string state_broken_name(const std::string& path, i64 when) {
    const std::time_t t = static_cast<std::time_t>(when);
    std::tm tm{};
#if defined(_WIN32)
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    char stamp[32];
    std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tm);
    return path + ".broken-" + stamp;
}

std::string state_before_name(const std::string& path, int version) { return path + ".v" + std::to_string(version); }

StateDb::~StateDb() {
    if (db_) sqlite3_close_v2(db_);
}

std::unique_ptr<StateDb> StateDb::open(const std::string& path, const StateSchema& schema, std::string* why, std::string* note) {
    std::unique_ptr<StateDb> db(new StateDb());
    db->path_ = path;
    db->schema_ = schema;
    std::string err;
    if (const std::string dir = parent_of(path); !dir.empty() && fs_kind(dir) == 0 && !fs_mkdirs(dir, &err)) {
        *why = "cannot make " + dir + ": " + err;
        return nullptr;
    }
    if (!db->start(why, note)) return nullptr;
    if (!db->migrate(why)) return nullptr;
    return db;
}

bool StateDb::damaged(int code) const {
    const int primary = code & 0xff;
    return primary == SQLITE_CORRUPT || primary == SQLITE_NOTADB;
}

// The connection opened and set up: WAL, its writes synced at checkpoints,
// a wait for another blit's writes, pages freed given back as asked (set
// before the first table). A file that is not a database is moved aside.
bool StateDb::start(std::string* why, std::string* note) {
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (db_) sqlite3_close_v2(db_), db_ = nullptr;
        const int rc = sqlite3_open_v2(path_.c_str(), &db_, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
        if (rc != SQLITE_OK) {
            *why = "cannot open " + path_ + ": " + (db_ ? sqlite3_errmsg(db_) : sqlite3_errstr(rc));
            if (db_) sqlite3_close_v2(db_), db_ = nullptr;
            return false;
        }
        sqlite3_busy_timeout(db_, kBusyMs);
        sqlite3_extended_result_codes(db_, 1);
        int bad = SQLITE_OK;
        auto pragma = [&](const char* sql) {
            if (bad != SQLITE_OK) return;
            char* msg = nullptr;
            int r = sqlite3_exec(db_, sql, nullptr, nullptr, &msg);
            // (Two making a new file WAL at once: one is refused straight
            // away, whatever the wait set above, so it asks again.)
            for (int waited = 0; (r & 0xff) == SQLITE_BUSY && waited < kBusyMs; waited += 5) {
                sqlite3_free(msg), msg = nullptr;
                sqlite3_sleep(5);
                r = sqlite3_exec(db_, sql, nullptr, nullptr, &msg);
            }
            if (r != SQLITE_OK) {
                bad = r;
                *why = std::string(sql) + ": " + (msg ? msg : sqlite3_errstr(r));
            }
            sqlite3_free(msg);
        };
        // (A database with no pages yet: pages freed are given back when asked.)
        sqlite3_stmt* st = nullptr;
        int pages = -1;
        if (const int r = sqlite3_prepare_v2(db_, "PRAGMA page_count", -1, &st, nullptr); r == SQLITE_OK) {
            const int s = sqlite3_step(st);
            if (s == SQLITE_ROW) pages = sqlite3_column_int(st, 0);
            else bad = s;
        } else {
            bad = r;
        }
        sqlite3_finalize(st);
        if (bad == SQLITE_OK && pages == 0) pragma("PRAGMA auto_vacuum = INCREMENTAL");
        pragma("PRAGMA journal_mode = WAL");
        pragma("PRAGMA synchronous = NORMAL");
        pragma("PRAGMA journal_size_limit = 8388608");
        pragma("PRAGMA foreign_keys = ON");
        pragma("SELECT count(*) FROM sqlite_schema");  // (reads the schema: a file that is not a database says so here)
        if (bad == SQLITE_OK) return true;
        if (!damaged(bad) || attempt > 0) {
            if (!damaged(bad)) *why = "cannot open " + path_ + ": " + *why;
            sqlite3_close_v2(db_), db_ = nullptr;
            return false;
        }
        // (Not a database, or damaged: moved aside, and a new one.)
        sqlite3_close_v2(db_), db_ = nullptr;
        const std::string aside = state_broken_name(path_, static_cast<i64>(std::time(nullptr)));
        if (std::rename(path_.c_str(), aside.c_str()) != 0) {
            *why = "cannot move the damaged " + path_ + " aside";
            return false;
        }
        std::rename((path_ + "-wal").c_str(), (aside + "-wal").c_str());
        std::remove((path_ + "-shm").c_str());
        if (note) *note = (schema_.name.empty() ? path_ : schema_.name) + " was damaged: moved aside to " + aside + ", and started again";
        ++restarts_;
    }
    return false;
}

int StateDb::version() {
    const std::optional<StateValue> v = one("PRAGMA user_version");
    return v ? static_cast<int>(v->integer()) : 0;
}

// The database as it is at version `have`, copied whole to PATH.vN (made
// apart, then renamed, so a copy there is a whole one), and those of
// versions before it taken away. Failing is no reason to stop: without the
// copy, a blit gone back to starts with none of this state.
void StateDb::copy_before(int have) {
    const std::string to = state_before_name(path_, have), fresh = to + ".new";
    std::remove(fresh.c_str());
    // (Another blit may have brought the file up to date meanwhile: then its copy is the one.)
    if (exec("VACUUM INTO ?", {StateValue(fresh)}) && version() == have) std::rename(fresh.c_str(), to.c_str());
    std::remove(fresh.c_str());
    for (int n = 1; n < have; ++n) std::remove(state_before_name(path_, n).c_str());
}

bool StateDb::migrate(std::string* why) {
    std::lock_guard lock(mu_);
    const int have = version();
    const int newest = schema_.migrations.empty() ? 0 : schema_.migrations.back().version;
    if (have > newest && schema_.keep_before && fs_kind(state_before_name(path_, newest)) == 1) {
        // (This blit was gone back to: its own copy, from before the newer one, is what it goes on with.)
        sqlite3_close_v2(db_), db_ = nullptr;
        path_ = state_before_name(path_, newest);
        return start(why, nullptr) && migrate(why);
    }
    if (have > newest) {
        *why = path_ + " was made by a newer blit (its version " + std::to_string(have) + ", this blit's " + std::to_string(newest) + ")";
        return false;
    }
    if (schema_.keep_before && have > 0 && have < newest) copy_before(have);
    for (const StateMigration& m : schema_.migrations) {
        if (m.version <= have) continue;
        std::string err;
        const bool ok = transaction(
            [&] {
                if (version() >= m.version) return true;  // (another connection opened it too, and did this one while this waited)
                char* msg = nullptr;
                if (sqlite3_exec(db_, m.sql.c_str(), nullptr, nullptr, &msg) != SQLITE_OK) {
                    err = msg ? msg : "failed";
                    sqlite3_free(msg);
                    return false;
                }
                if (m.also && !m.also(*this, &err)) return false;
                return exec("PRAGMA user_version = " + std::to_string(m.version), {}, &err);
            },
            &err);
        if (!ok) {
            *why = "cannot bring " + path_ + " up to version " + std::to_string(m.version) + ": " + err;
            return false;
        }
        // (Out of the WAL, whose last commits a power cut may lose. Where that
        // cannot be done now, another blit reading it, the old files stay.)
        if (!m.then) continue;
        if (const std::optional<StateValue> busy = one("PRAGMA wal_checkpoint(FULL)"); busy && busy->integer() == 0) m.then();
    }
    return true;
}

// Found damaged while in use: moved aside, and started again, its schema
// made anew.
bool StateDb::restart(const std::string& reason) {
    (void)reason;
    std::string why, note;
    depth_ = 0;
    if (db_) sqlite3_close_v2(db_), db_ = nullptr;
    const std::string aside = state_broken_name(path_, static_cast<i64>(std::time(nullptr)));
    if (std::rename(path_.c_str(), aside.c_str()) == 0) {
        std::rename((path_ + "-wal").c_str(), (aside + "-wal").c_str());
        std::remove((path_ + "-shm").c_str());
    }
    ++restarts_;
    if (!start(&why, &note)) return false;
    put_cap();
    return migrate(&why);
}

static int bind_one(sqlite3_stmt* st, int at, const StateValue& v) {
    switch (v.kind) {
        case StateValue::kNull: return sqlite3_bind_null(st, at);
        case StateValue::kInt: return sqlite3_bind_int64(st, at, v.i);
        case StateValue::kReal: return sqlite3_bind_double(st, at, v.r);
        case StateValue::kText: return sqlite3_bind_text64(st, at, v.s.data(), v.s.size(), SQLITE_TRANSIENT, SQLITE_UTF8);
        case StateValue::kBlob: return sqlite3_bind_blob64(st, at, v.s.data(), v.s.size(), SQLITE_TRANSIENT);
    }
    return SQLITE_MISUSE;
}

// A statement's ?s bound to these in turn: SQLite's answer.
static int bind_all(sqlite3_stmt* st, const std::vector<StateValue>& args) {
    int rc = SQLITE_OK;
    for (size_t k = 0; k < args.size() && rc == SQLITE_OK; ++k) rc = bind_one(st, static_cast<int>(k + 1), args[k]);
    return rc;
}

// The row a statement is at.
static void read_row(sqlite3_stmt* st, StateRow& out) {
    const int n = sqlite3_column_count(st);
    out.assign(static_cast<size_t>(n), StateValue());
    for (int c = 0; c < n; ++c) {
        StateValue& v = out[static_cast<size_t>(c)];
        switch (sqlite3_column_type(st, c)) {
            case SQLITE_INTEGER: v = StateValue(static_cast<i64>(sqlite3_column_int64(st, c))); break;
            case SQLITE_FLOAT: v = StateValue(sqlite3_column_double(st, c)); break;
            case SQLITE_TEXT: {
                const unsigned char* p = sqlite3_column_text(st, c);
                v = StateValue(std::string_view(reinterpret_cast<const char*>(p), static_cast<size_t>(sqlite3_column_bytes(st, c))));
                break;
            }
            case SQLITE_BLOB: {
                const void* p = sqlite3_column_blob(st, c);
                v = StateValue::blob(std::string_view(static_cast<const char*>(p), static_cast<size_t>(sqlite3_column_bytes(st, c))));
                break;
            }
            default: break;
        }
    }
}

bool StateDb::exec_each(std::string_view sql, const std::vector<StateRow>& rows, std::string* why) {
    std::lock_guard lock(mu_);
    if (rows.empty()) return true;
    if (!db_) {
        if (why) *why = "the database is not open";
        return false;
    }
    sqlite3_stmt* st = nullptr;
    int rc = sqlite3_prepare_v2(db_, sql.data(), static_cast<int>(sql.size()), &st, nullptr);
    for (size_t k = 0; k < rows.size() && rc == SQLITE_OK; ++k) {
        rc = bind_all(st, rows[k]);
        if (rc != SQLITE_OK) break;
        do rc = sqlite3_step(st);
        while (rc == SQLITE_ROW);
        if (rc == SQLITE_DONE) rc = sqlite3_reset(st);
    }
    if (rc != SQLITE_OK && why) *why = sqlite3_errmsg(db_);
    sqlite3_finalize(st);
    if (rc != SQLITE_OK && damaged(rc)) restart(why ? *why : std::string());
    return rc == SQLITE_OK;
}

// SQLite undoes a whole transaction by itself where it must (a full disk, a
// file at its cap): what follows in it must not be written on its own.
bool StateDb::undone(std::string* why) const {
    if (depth_ == 0 || !sqlite3_get_autocommit(db_)) return false;
    if (why) *why = "the transaction was undone by what failed in it";
    return true;
}

bool StateDb::run(std::string_view sql, const std::vector<StateValue>& args, const std::function<bool(const StateRow&)>* row, std::string* why) {
    std::lock_guard lock(mu_);
    if (!db_) {
        if (why) *why = "the database is not open";
        return false;
    }
    if (undone(why)) return false;
    sqlite3_stmt* st = nullptr;
    int rc = sqlite3_prepare_v2(db_, sql.data(), static_cast<int>(sql.size()), &st, nullptr);
    auto fail = [&](int code) {
        if (why) *why = sqlite3_errmsg(db_);
        sqlite3_finalize(st);
        if (damaged(code)) restart(why ? *why : std::string());
        return false;
    };
    if (rc != SQLITE_OK) return fail(rc);
    rc = bind_all(st, args);
    if (rc != SQLITE_OK) return fail(rc);
    StateRow out;
    for (;;) {
        rc = sqlite3_step(st);
        if (rc == SQLITE_DONE) break;
        if (rc != SQLITE_ROW) return fail(rc);
        if (!row) continue;
        read_row(st, out);
        if (!(*row)(out)) break;
    }
    sqlite3_finalize(st);
    return true;
}

bool StateDb::exec(std::string_view sql, const std::vector<StateValue>& args, std::string* why) { return run(sql, args, nullptr, why); }

bool StateDb::query(std::string_view sql, const std::vector<StateValue>& args, const std::function<bool(const StateRow&)>& row, std::string* why) {
    return run(sql, args, &row, why);
}

std::optional<StateValue> StateDb::one(std::string_view sql, const std::vector<StateValue>& args) {
    std::optional<StateValue> out;
    const std::function<bool(const StateRow&)> take = [&](const StateRow& r) {
        if (!r.empty()) out = r[0];
        return false;
    };
    if (!run(sql, args, &take, nullptr)) return std::nullopt;
    return out;
}

i64 StateDb::last_id() {
    std::lock_guard lock(mu_);
    return db_ ? static_cast<i64>(sqlite3_last_insert_rowid(db_)) : 0;
}

bool StateDb::begin(std::string* why) {
    std::lock_guard lock(mu_);
    if (!exec(depth_ == 0 ? "BEGIN IMMEDIATE" : "SAVEPOINT s" + std::to_string(depth_), {}, why)) return false;
    ++depth_;
    return true;
}

bool StateDb::end(bool keep, std::string* why) {
    std::lock_guard lock(mu_);
    if (depth_ == 0) {
        if (why) *why = "no transaction is open";
        return false;
    }
    --depth_;
    const std::string point = "s" + std::to_string(depth_);
    bool kept = false;
    if (keep) {
        std::string err;
        kept = exec(depth_ == 0 ? "COMMIT" : "RELEASE " + point, {}, &err);
        if (!kept && why) *why = err;
    }
    if (!kept) {
        if (depth_ == 0) (void)exec("ROLLBACK");
        else (void)exec("ROLLBACK TO " + point), (void)exec("RELEASE " + point);
    }
    return kept == keep;
}

bool StateDb::transaction(const std::function<bool()>& fn, std::string* why) {
    std::lock_guard lock(mu_);
    if (!begin(why)) return false;
    const bool ok = fn();
    if (depth_ == 0) return false;  // (found damaged inside: started again, nothing of it kept)
    return end(ok, why) && ok;
}

// ---------------------------------------------------------------- a guest's

namespace {

bool same_name(const char* a, const std::string& b) { return a && !b.empty() && sqlite3_stricmp(a, b.c_str()) == 0; }

// What a guest's statement may do, asked by SQLite as it reads it.
int guest_may(void* of, int action, const char* a, const char* b, const char*, const char*) {
    const StateGuest& g = *static_cast<const StateGuest*>(of);
    switch (action) {
        // (Other files; the transaction, which is begun and ended by begin
        // and end alone; tables beside the database, which no cap holds.)
        case SQLITE_ATTACH: case SQLITE_DETACH: case SQLITE_TRANSACTION: case SQLITE_SAVEPOINT:
        case SQLITE_CREATE_TEMP_INDEX: case SQLITE_CREATE_TEMP_TABLE: case SQLITE_CREATE_TEMP_TRIGGER: case SQLITE_CREATE_TEMP_VIEW:
            return SQLITE_DENY;
        case SQLITE_PRAGMA:  // (those that only say what is there)
            for (const char* fine : {"table_info", "table_xinfo", "table_list", "index_list", "index_info", "index_xinfo", "foreign_key_list", "foreign_key_check", "quick_check", "integrity_check", "data_version"})
                if (sqlite3_stricmp(a, fine) == 0) return SQLITE_OK;
            return SQLITE_DENY;
        case SQLITE_INSERT: case SQLITE_UPDATE: case SQLITE_DELETE: case SQLITE_DROP_TABLE:
            return same_name(a, g.keep) ? SQLITE_DENY : SQLITE_OK;
        case SQLITE_ALTER_TABLE: case SQLITE_CREATE_INDEX: case SQLITE_CREATE_TRIGGER: case SQLITE_DROP_INDEX: case SQLITE_DROP_TRIGGER:
            return same_name(b, g.keep) ? SQLITE_DENY : SQLITE_OK;
        default: return SQLITE_OK;
    }
}

int guest_late(void* of) { return now_ns() > static_cast<const StateGuest*>(of)->until; }

}  // namespace

StateGuest::End StateDb::ask(StateGuest& g, std::string* why) {
    std::lock_guard lock(mu_);
    if (!db_) return *why = "the database is not open", StateGuest::kFailed;
    if (undone(why)) return StateGuest::kFailed;
    sqlite3_set_authorizer(db_, guest_may, &g);
    if (g.until) sqlite3_progress_handler(db_, 1000, guest_late, &g);
    const i64 before = sqlite3_total_changes64(db_);
    sqlite3_stmt* st = nullptr;
    int rc = SQLITE_OK;
    std::string wrong;
    const bool bound = !g.args.empty() || !g.named.empty();
    const char* at = g.sql.c_str();
    const char* const end = at + g.sql.size();
    bool any = false;
    while (at < end && rc == SQLITE_OK && wrong.empty()) {
        const char* next = nullptr;
        rc = sqlite3_prepare_v2(db_, at, static_cast<int>(end - at), &st, &next);
        if (rc != SQLITE_OK) break;
        at = next;
        if (!st) continue;  // (a comment, or nothing)
        if (any && bound) {
            wrong = "one statement at a time where values are given";
            break;
        }
        any = true;
        const int wants = sqlite3_bind_parameter_count(st);
        if (g.named.empty()) {
            if (static_cast<size_t>(wants) != g.args.size()) wrong = "it has " + std::to_string(wants) + (wants == 1 ? " value" : " values") + " to fill in, and " + std::to_string(g.args.size()) + " given";
            else rc = bind_all(st, g.args);
        } else {
            for (int k = 1; k <= wants && rc == SQLITE_OK && wrong.empty(); ++k) {
                const char* name = sqlite3_bind_parameter_name(st, k);
                const auto it = std::ranges::find_if(g.named, [&](const auto& v) { return name && v.first == name + 1; });
                if (!name) wrong = "a ? among named values";
                else if (it != g.named.end()) rc = bind_one(st, k, it->second);  // (one not given: null)
            }
        }
        if (rc != SQLITE_OK || !wrong.empty()) break;
        const int cols = sqlite3_column_count(st);
        if (cols > 0 && g.columns) {
            std::vector<std::string> names;
            for (int c = 0; c < cols; ++c) {
                const char* n = sqlite3_column_name(st, c);
                names.emplace_back(n ? n : "");
            }
            g.columns(names);
        }
        StateRow row;
        while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
            if (!g.row) continue;
            read_row(st, row);
            if (!g.row(row)) break;
        }
        if (rc == SQLITE_ROW || rc == SQLITE_DONE) rc = SQLITE_OK;
        if (rc == SQLITE_OK) sqlite3_finalize(st), st = nullptr;
    }
    if (rc != SQLITE_OK) wrong = sqlite3_errmsg(db_);
    sqlite3_finalize(st);
    sqlite3_set_authorizer(db_, nullptr, nullptr);
    sqlite3_progress_handler(db_, 0, nullptr, nullptr);
    g.changes = sqlite3_total_changes64(db_) - before;
    g.last_id = static_cast<i64>(sqlite3_last_insert_rowid(db_));
    if (rc == SQLITE_OK && wrong.empty()) return StateGuest::kDone;
    *why = wrong;
    if (damaged(rc)) restart(wrong);
    const int primary = rc & 0xff;
    return primary == SQLITE_FULL ? StateGuest::kFull : primary == SQLITE_INTERRUPT ? StateGuest::kStopped : StateGuest::kFailed;
}

void StateDb::cap(u64 bytes) {
    std::lock_guard lock(mu_);
    if (bytes == cap_) return;
    cap_ = bytes;
    put_cap();
}

void StateDb::put_cap() {
    if (!db_) return;
    const std::optional<StateValue> size = one("PRAGMA page_size");
    const u64 page = size && size->integer() > 0 ? static_cast<u64>(size->integer()) : 4096;
    const u64 most = cap_ ? std::max<u64>(1, cap_ / page) : 0xfffffffeull;
    (void)exec("PRAGMA max_page_count = " + std::to_string(most));
}

u64 StateDb::trim_table(const StateCap& c) {
    u64 dropped = 0;
    const std::string order = c.oldest + " DESC, rowid DESC", rows = c.table + (c.spare.empty() ? "" : " WHERE NOT (" + c.spare + ")");
    if (c.rows && exec("DELETE FROM " + c.table + " WHERE rowid IN (SELECT rowid FROM " + rows + " ORDER BY " + order + " LIMIT -1 OFFSET ?)", {c.rows}))
        dropped += static_cast<u64>(sqlite3_changes64(db_));
    if (c.bytes && !c.size.empty() &&
        exec("DELETE FROM " + c.table + " WHERE rowid IN (SELECT r FROM (SELECT rowid AS r, sum(" + c.size + ") OVER (ORDER BY " + order + " ROWS UNBOUNDED PRECEDING) AS run FROM " +
                 rows + ") WHERE run > ?)",
             {c.bytes}))
        dropped += static_cast<u64>(sqlite3_changes64(db_));
    return dropped;
}

u64 StateDb::used_bytes() {
    const std::optional<StateValue> pages = one("PRAGMA page_count"), free = one("PRAGMA freelist_count"), size = one("PRAGMA page_size");
    if (!pages || !free || !size) return 0;
    return static_cast<u64>(std::max<i64>(0, pages->integer() - free->integer())) * static_cast<u64>(size->integer());
}

u64 StateDb::trim() {
    std::lock_guard lock(mu_);
    if (!db_) return 0;
    u64 dropped = 0;
    for (const StateCap& c : schema_.caps) dropped += trim_table(c);
    for (int round = 0; schema_.file_bytes && round < 16 && used_bytes() > schema_.file_bytes; ++round) {
        u64 now = 0;
        for (const StateCap& c : schema_.caps) {
            const std::string rows = c.table + (c.spare.empty() ? "" : " WHERE NOT (" + c.spare + ")");
            if (exec("DELETE FROM " + c.table + " WHERE rowid IN (SELECT rowid FROM " + rows + " ORDER BY " + c.oldest + ", rowid LIMIT (SELECT (count(*) + 3) / 4 FROM " + rows + "))"))
                now += static_cast<u64>(sqlite3_changes64(db_));
        }
        dropped += now;
        if (now == 0) break;
    }
    if (dropped && depth_ == 0) {
        (void)exec("PRAGMA incremental_vacuum");
        checkpoint();
    }
    return dropped;
}

void StateDb::checkpoint() {
    std::lock_guard lock(mu_);
    if (db_ && depth_ == 0) sqlite3_wal_checkpoint_v2(db_, nullptr, SQLITE_CHECKPOINT_TRUNCATE, nullptr, nullptr);
}

}  // namespace blit

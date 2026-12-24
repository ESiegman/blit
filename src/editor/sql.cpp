#include "sql.hpp"

#include <sqlite3.h>

#include "protocol.hpp"
#include "remote.hpp"

#include <cstdio>
#include <cstring>
#include <unordered_map>

namespace blit {

namespace {

constexpr int kStepsBetweenLooks = 10'000;  // (SQLite's steps between looks for a stop)
constexpr u32 kBlobShown = 32;              // (a blob's first bytes, as hex)

enum Seen : u8 { kSeenInt = 1, kSeenFloat = 2, kSeenText = 4 };

void put_len(std::string& s, u64 n) {
    while (n >= 0x80) {
        s += static_cast<char>((n & 0x7f) | 0x80);
        n >>= 7;
    }
    s += static_cast<char>(n);
}

u64 get_len(const char*& p) {
    u64 n = 0;
    for (u32 shift = 0;; shift += 7) {
        const u8 b = static_cast<u8>(*p++);
        n |= static_cast<u64>(b & 0x7f) << shift;
        if (!(b & 0x80)) return n;
    }
}

bool ends_with_nocase(std::string_view s, std::string_view tail) {
    if (s.size() < tail.size()) return false;
    for (size_t i = 0; i < tail.size(); ++i) {
        char c = s[s.size() - tail.size() + i];
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (c != tail[i]) return false;
    }
    return true;
}

constexpr char kMagic[] = "SQLite format 3";  // (and its nul: the file's first 16 bytes)

struct Until {
    const std::stop_token* stop;
    u64 ns;  // (0: no limit)
};
int stop_asked(void* p) {
    const auto* u = static_cast<const Until*>(p);
    return u->stop->stop_requested() || (u->ns && now_ns() > u->ns) ? 1 : 0;
}

std::string said(sqlite3* db) {
    std::string s = db ? sqlite3_errmsg(db) : "out of memory";
    return s;
}

// One value of a step's row, as text, and what kind it was.
std::string value_text(sqlite3_stmt* st, int c, u8* seen) {
    switch (sqlite3_column_type(st, c)) {
        case SQLITE_NULL: return {};
        case SQLITE_INTEGER: *seen |= kSeenInt; break;
        case SQLITE_FLOAT: *seen |= kSeenFloat; break;
        case SQLITE_BLOB: {
            *seen |= kSeenText;
            const auto* b = static_cast<const u8*>(sqlite3_column_blob(st, c));
            const int n = sqlite3_column_bytes(st, c);
            std::string s = "x'";
            char h[3];
            for (int i = 0; i < n && i < static_cast<int>(kBlobShown); ++i) {
                std::snprintf(h, sizeof h, "%02x", b[i]);
                s += h;
            }
            s += n > static_cast<int>(kBlobShown) ? "\xE2\x80\xA6' (" + std::to_string(n) + " bytes)" : std::string("'");
            return s;
        }
        default: *seen |= kSeenText; break;
    }
    const auto* t = reinterpret_cast<const char*>(sqlite3_column_text(st, c));
    return t ? std::string(t, static_cast<size_t>(sqlite3_column_bytes(st, c))) : std::string();
}

}  // namespace

bool is_db_path(std::string_view path) {
    return ends_with_nocase(path, ".db") || ends_with_nocase(path, ".db3") || ends_with_nocase(path, ".sqlite") || ends_with_nocase(path, ".sqlite3");
}

SqlTable::SqlTable(std::vector<std::string> names, std::string what) : what_(std::move(what)) {
    cols_.reserve(names.size());
    for (std::string& n : names) cols_.push_back({std::move(n), ColType::kText, 0});
    seen_.assign(cols_.size(), 0);
}

void SqlTable::add(const std::vector<std::string>& cells) {
    for (size_t c = 0; c < cols_.size(); ++c) {
        const std::string empty;
        const std::string& s = c < cells.size() ? cells[c] : empty;
        put_len(data_, s.size());
        data_ += s;
    }
    starts_.push_back(data_.size());
}

void SqlTable::done() {
    for (size_t c = 0; c < cols_.size(); ++c) {
        const u8 s = seen_[c];
        cols_[c].type = (s & kSeenText) || !s ? ColType::kText : (s & kSeenFloat) ? ColType::kFloat : ColType::kInt;
    }
}

void SqlTable::row(u64 r, std::vector<std::string>& out) const {
    out.resize(cols_.size());
    const char* p = data_.data() + starts_[r];
    for (std::string& s : out) {
        const u64 n = get_len(p);
        s.assign(p, n);
        p += n;
    }
}

std::string SqlTable::cell(u64 r, u32 c) const {
    if (c >= cols_.size()) return {};
    const char* p = data_.data() + starts_[r];
    for (u32 i = 0; i < c; ++i) p += get_len(p);
    const u64 n = get_len(p);
    return std::string(p, n);
}

SqlDb::~SqlDb() {
    if (db_) sqlite3_close_v2(db_);
}

std::unique_ptr<SqlDb> SqlDb::open_file(const std::string& path, std::string* why, bool write) {
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        char head[16] = {};
        const size_t n = std::fread(head, 1, sizeof head, f);
        std::fclose(f);
        if (n != 0 && (n < sizeof head || std::memcmp(head, kMagic, sizeof kMagic) != 0)) return *why = "not a SQLite database", nullptr;
    } else {
        return *why = std::strerror(errno), nullptr;
    }
    std::unique_ptr<SqlDb> d(new SqlDb);
    if (sqlite3_open_v2(path.c_str(), &d->db_, write ? SQLITE_OPEN_READWRITE : SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) return *why = said(d->db_), nullptr;
    if (write && sqlite3_db_readonly(d->db_, "main") == 1) return *why = "the file cannot be written to", nullptr;
    sqlite3_busy_timeout(d->db_, write ? 5000 : 1000);
    return d;
}

std::unique_ptr<SqlDb> SqlDb::from_bytes(std::string_view bytes, std::string* why) {
    if (!bytes.empty() && (bytes.size() < 100 || std::memcmp(bytes.data(), kMagic, sizeof kMagic) != 0)) return *why = "not a SQLite database", nullptr;
    std::unique_ptr<SqlDb> d(new SqlDb);
    if (sqlite3_open_v2(":memory:", &d->db_, SQLITE_OPEN_READWRITE, nullptr) != SQLITE_OK) return *why = said(d->db_), nullptr;
    if (bytes.empty()) return d;
    auto* buf = static_cast<u8*>(sqlite3_malloc64(bytes.size()));
    if (!buf) return *why = "out of memory", nullptr;
    std::memcpy(buf, bytes.data(), bytes.size());
    buf[18] = buf[19] = 1;  // (a database in WAL mode read as a plain one: its bytes are all there is)
    const auto n = static_cast<sqlite3_int64>(bytes.size());
    if (sqlite3_deserialize(d->db_, "main", buf, n, n, SQLITE_DESERIALIZE_FREEONCLOSE | SQLITE_DESERIALIZE_READONLY) != SQLITE_OK) return *why = said(d->db_), nullptr;
    return d;
}

std::unique_ptr<SqlDb> SqlDb::on(std::shared_ptr<Remote> remote, std::string there, std::string* why) {
    std::unique_ptr<SqlDb> d(new SqlDb);
    d->remote_ = std::move(remote);
    d->there_ = std::move(there);
    // (asked once: a file that is not a database says so now, as open_file does)
    bool cut = false;
    if (!d->query("SELECT 1 FROM sqlite_schema LIMIT 1", 1, {}, {}, &cut, why)) return nullptr;
    return d;
}

std::string SqlDb::quoted(std::string_view name) {
    std::string q = "\"";
    for (const char c : name) q += c == '"' ? std::string("\"\"") : std::string(1, c);
    return q + "\"";
}

std::unique_ptr<SqlTable> SqlDb::query(std::string_view sql, u64 most, std::stop_token stop, std::string_view what, bool* cut, std::string* why) {
    std::lock_guard lock(mu_);
    return run(sql, most, stop, what, cut, why);
}

std::unique_ptr<SqlTable> SqlDb::ask(std::string_view sql, u64 most, std::stop_token stop, std::string_view what, bool write, SqlSaid* said) {
    std::lock_guard lock(mu_);
    return run(sql, most, stop, what, write, said);
}

bool SqlDb::check(std::string_view sql, SqlSaid* out) {
    std::lock_guard lock(mu_);
    *out = {};
    if (!db_) return true;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v3(db_, sql.data(), static_cast<int>(sql.size()), 0, &st, nullptr) != SQLITE_OK) return out->why = said(db_), out->at = sqlite3_error_offset(db_), false;
    sqlite3_finalize(st);
    return true;
}

bool SqlDb::in_transaction() const { return db_ && !sqlite3_get_autocommit(db_); }

std::unique_ptr<SqlTable> SqlDb::run(std::string_view sql, u64 most, std::stop_token stop, std::string_view what, bool* cut, std::string* why) {
    SqlSaid said;
    auto t = run(sql, most, stop, what, false, &said);
    *cut = said.cut;
    *why = std::move(said.why);
    return t;
}

std::unique_ptr<SqlTable> SqlDb::run(std::string_view sql, u64 most, std::stop_token stop, std::string_view what, bool write, SqlSaid* out_said) {
    *out_said = {};
    std::string* const why = &out_said->why;
    bool* const cut = &out_said->cut;
    if (remote_) {  // (asked there: the agent's answer read into a table)
        if (stop.stop_requested()) return nullptr;
        std::string a;
        if (!remote_->query(there_, std::string(sql), most, &a, stop)) {
            if (!stop.stop_requested()) *why = "blit's agent on " + remote_->host() + " did not answer";
            return nullptr;
        }
        if (stop.stop_requested()) return nullptr;
        blit_wire::Reader r(a.data(), a.size());
        const u8 status = r.u8();
        const std::string err = r.str();
        if (status != 0) return out_said->writes = err == "only what reads", *why = err.empty() ? std::string("it could not be asked") : err, nullptr;
        *cut = r.u8() != 0;
        std::vector<std::string> names(r.u32());
        for (std::string& n : names) n = r.str();
        const u64 rows = r.u64();
        auto out = std::make_unique<SqlTable>(std::move(names), std::string(what));
        std::vector<std::string> cells(out->cols_.size());
        for (u64 i = 0; i < rows && r.ok; ++i) {
            for (std::string& c : cells) c = r.str();
            out->add(cells);
        }
        for (u8& k : out->seen_) k = r.u8();
        if (!r.ok) return *why = "blit's agent sent a broken answer", nullptr;
        out->done();
        return out;
    }
    Until until{&stop, limit_ms_ ? now_ns() + limit_ms_ * 1'000'000ull : 0};
    sqlite3_progress_handler(db_, kStepsBetweenLooks, stop_asked, &until);
    struct Unhook {
        sqlite3* db;
        ~Unhook() { sqlite3_progress_handler(db, 0, nullptr, nullptr); }
    } unhook{db_};
    sqlite3_stmt* st = nullptr;
    const char* tail = nullptr;
    if (sqlite3_prepare_v3(db_, sql.data(), static_cast<int>(sql.size()), 0, &st, &tail) != SQLITE_OK) {
        if (!stop.stop_requested()) *why = said(db_), out_said->at = sqlite3_error_offset(db_);
        return nullptr;
    }
    std::unique_ptr<sqlite3_stmt, int (*)(sqlite3_stmt*)> hold(st, sqlite3_finalize);
    if (!st) return *why = "no statement", nullptr;
    for (const char* p = tail; p && p < sql.data() + sql.size(); ++p)
        if (*p != ' ' && *p != '\n' && *p != '\t' && *p != '\r' && *p != ';') return *why = "one statement at a time", nullptr;
    if (!write && !sqlite3_stmt_readonly(st)) return out_said->writes = true, *why = "only what reads", nullptr;
    const i64 changed = sqlite3_total_changes64(db_);
    const int n = sqlite3_column_count(st);
    std::vector<std::string> names;
    for (int c = 0; c < n; ++c) {
        const char* name = sqlite3_column_name(st, c);
        names.emplace_back(name ? name : "");
    }
    auto out = std::make_unique<SqlTable>(std::move(names), std::string(what));
    std::vector<std::string> cells(static_cast<size_t>(n));
    for (;;) {
        const int rc = sqlite3_step(st);
        if (rc == SQLITE_DONE) break;
        if (rc != SQLITE_ROW) {
            if (!stop.stop_requested()) *why = said(db_);
            return nullptr;
        }
        if (out->rows() >= most) {
            *cut = true;
            break;
        }
        for (int c = 0; c < n; ++c) cells[static_cast<size_t>(c)] = value_text(st, c, &out->seen_[static_cast<size_t>(c)]);
        out->add(cells);
    }
    if (!sqlite3_stmt_readonly(st)) out_said->changed = sqlite3_total_changes64(db_) == changed ? 0 : sqlite3_changes64(db_);
    out->done();
    return out;
}

std::unique_ptr<SqlTable> SqlDb::objects(std::stop_token stop, std::string* why) {
    // (In two questions, whether here or there: the list with each one's
    // columns, then every table's rows counted at once, a few hundred to a
    // question. A view whose tables are gone has no columns: then none are
    // said.)
    std::lock_guard lock(mu_);
    bool cut = false;
    const std::string where = " FROM sqlite_schema s WHERE type IN ('table', 'view') AND name NOT LIKE 'sqlite!_%' ESCAPE '!' ORDER BY type = 'view', name";
    std::string err;
    auto list = run("SELECT name, type, (SELECT count(*) FROM pragma_table_info(s.name))" + where, ~0ull, stop, {}, &cut, &err);
    const bool cols = list != nullptr;
    if (!list) list = run("SELECT name, type, ''" + where, ~0ull, stop, {}, &cut, why);
    if (!list) return nullptr;
    std::unordered_map<std::string, std::string> counts;
    std::vector<std::string> tables;
    for (u64 r = 0; r < list->rows(); ++r)
        if (list->cell(r, 1) == "table") tables.push_back(list->cell(r, 0));
    constexpr size_t kAtOnce = 400;  // (SQLite's compound selects: 500 at most)
    for (size_t at = 0; at < tables.size(); at += kAtOnce) {
        if (stop.stop_requested()) return nullptr;
        std::string q;
        for (size_t i = at; i < std::min(tables.size(), at + kAtOnce); ++i) {
            std::string lit = "'";
            for (const char c : tables[i]) lit += c == '\'' ? std::string("''") : std::string(1, c);
            q += (q.empty() ? "" : " UNION ALL ") + ("SELECT " + lit + "', count(*) FROM " + quoted(tables[i]));
        }
        if (auto c = run(q, ~0ull, stop, {}, &cut, &err))
            for (u64 r = 0; r < c->rows(); ++r) counts[c->cell(r, 0)] = c->cell(r, 1);
    }
    auto out = std::make_unique<SqlTable>(std::vector<std::string>{"name", "kind", "rows", "columns"}, "tables");
    for (u64 r = 0; r < list->rows(); ++r) {
        const std::string name = list->cell(r, 0);
        const bool table = list->cell(r, 1) == "table";
        const auto it = counts.find(name);
        const std::string rows = table && it != counts.end() ? it->second : std::string();
        std::string ncols = cols ? list->cell(r, 2) : std::string();
        if (ncols == "0") ncols.clear();
        out->seen_[2] |= rows.empty() ? 0 : kSeenInt;
        out->seen_[3] |= ncols.empty() ? 0 : kSeenInt;
        out->add({name, table ? "table" : "view", rows, ncols});
    }
    out->seen_[0] = out->seen_[1] = kSeenText;
    out->done();
    return out;
}

}  // namespace blit

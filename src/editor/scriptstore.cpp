// What a script keeps between runs (scriptstore.hpp).
#include "scriptstore.hpp"

#include <algorithm>

namespace blit {

namespace {
constexpr const char* kTable = "blit_store";
}

std::string script_store_name(std::string_view plugin) {
    if (plugin.empty()) return "init.db";
    std::string out = "plugins/";
    for (const char c : plugin) out += c == '/' ? std::string("%2F") : c == '%' ? std::string("%25") : std::string(1, c);
    return out + ".db";
}

std::unique_ptr<ScriptStore> ScriptStore::open(const std::string& path, u64 cap, std::string* why, std::string* note) {
    StateSchema schema;
    schema.name = "What " + (path.empty() ? std::string("the script") : path) + " kept";
    schema.migrations.push_back({1, "CREATE TABLE blit_store(key TEXT PRIMARY KEY NOT NULL, value BLOB NOT NULL)", {}});
    std::unique_ptr<ScriptStore> s(new ScriptStore());
    s->db_ = StateDb::open(path.empty() ? ":memory:" : path, schema, why, note);
    if (!s->db_) return nullptr;
    s->cap(cap);
    return s;
}

void ScriptStore::cap(u64 bytes) {
    cap_ = bytes;
    db_->cap(bytes);
}

std::optional<std::string> ScriptStore::get(std::string_view key) {
    std::optional<StateValue> v = db_->one("SELECT value FROM blit_store WHERE key = ?", {StateValue(key)});
    if (!v) return std::nullopt;
    return std::move(v->s);
}

ScriptStore::End ScriptStore::set(std::string_view key, std::string_view bytes, std::string* why) {
    StateGuest g;
    g.sql = "INSERT INTO blit_store(key, value) VALUES (?, ?) ON CONFLICT(key) DO UPDATE SET value = excluded.value";
    g.args = {StateValue(key), StateValue::blob(bytes)};
    return db_->ask(g, why);
}

ScriptStore::End ScriptStore::remove(std::string_view key, bool* had, std::string* why) {
    StateGuest g;
    g.sql = "DELETE FROM blit_store WHERE key = ?";
    g.args = {StateValue(key)};
    const End e = db_->ask(g, why);
    *had = g.changes > 0;
    return e;
}

std::vector<std::string> ScriptStore::keys() {
    std::vector<std::string> out;
    (void)db_->query("SELECT key FROM blit_store ORDER BY key", {}, [&](const StateRow& r) { return out.push_back(r[0].s), true; });
    return out;
}

bool ScriptStore::clear(std::string* why) {
    // (Its tables may refer to each other: not checked as they go, which
    // SQLite takes no word of inside a transaction.)
    if (db_->depth() > 0) return *why = "not inside a transaction", false;
    if (!db_->exec("PRAGMA foreign_keys = OFF", {}, why)) return false;
    const bool ok = db_->transaction(
        [&] {
            std::vector<std::pair<std::string, std::string>> all;  // (what, and its name: the views, then virtual tables, whose own tables go with them)
            if (!db_->query("SELECT type, name FROM sqlite_schema WHERE type IN ('table', 'view') AND name NOT LIKE 'sqlite\\_%' ESCAPE '\\' AND name <> 'blit_store' "
                            "ORDER BY type = 'table', sql NOT LIKE 'CREATE VIRTUAL%'",
                            {}, [&](const StateRow& r) { return all.emplace_back(r[0].s, r[1].s), true; }, why))
                return false;
            for (const auto& [type, name] : all) {
                std::string quoted;
                for (const char c : name) quoted += c == '"' ? std::string("\"\"") : std::string(1, c);
                if (!db_->exec("DROP " + type + " IF EXISTS \"" + quoted + "\"", {}, why)) return false;
            }
            return db_->exec("DELETE FROM blit_store", {}, why);
        },
        why);
    (void)db_->exec("PRAGMA foreign_keys = ON");
    if (ok) {
        (void)db_->exec("PRAGMA incremental_vacuum");
        db_->checkpoint();
    }
    return ok;
}

ScriptStore::End ScriptStore::ask(StateGuest& g, std::string* why) {
    g.keep = kTable;
    return db_->ask(g, why);
}

u64 ScriptStore::begin(std::string* why) {
    if (!db_->begin(why)) return 0;
    open_.push_back(next_++);
    return open_.back();
}

bool ScriptStore::end(u64 id, bool keep, std::string* why) {
    if (open_.empty() || open_.back() != id) return *why = "it is no longer open", false;
    open_.pop_back();
    return db_->end(keep, why);
}

bool ScriptStore::leave() {
    const bool any = !open_.empty();
    for (; !open_.empty(); open_.pop_back()) (void)db_->end(false);
    return any;
}

}  // namespace blit

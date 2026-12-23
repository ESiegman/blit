#pragma once
// What one script keeps between runs (blit.store, blit.db): a SQLite
// database of its own (statedb.hpp, as blit's own state is), with its
// stored values in the table blit_store and whatever tables it makes beside
// it, all of it under one cap. It knows nothing of Lua: values are bytes
// here (luapack.hpp).
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "statedb.hpp"

namespace blit {

class ScriptStore {
public:
    // The database at `path`, made if it is not there; "" keeps it in
    // memory alone. Null with why when it cannot be opened; *note: what
    // opening it had to say (a damaged one moved aside).
    static std::unique_ptr<ScriptStore> open(const std::string& path, u64 cap, std::string* why, std::string* note);

    using End = StateGuest::End;

    std::optional<std::string> get(std::string_view key);
    End set(std::string_view key, std::string_view bytes, std::string* why);
    End remove(std::string_view key, bool* had, std::string* why);
    std::vector<std::string> keys();  // in order
    // Everything let go: the values and every table.
    bool clear(std::string* why);

    // A script's own SQL (its `keep` set here: blit_store is changed by the
    // functions above alone).
    End ask(StateGuest& g, std::string* why);

    // A transaction, by its number: begun (inside another too), then kept
    // or undone. One that is not the last still open cannot be ended (it
    // was undone when the call that began it stopped).
    u64 begin(std::string* why);  // (0: it could not be)
    bool end(u64 id, bool keep, std::string* why);
    bool leave();  // those still open undone: whether there were any

    u64 used() { return db_->used_bytes(); }
    u64 cap() const { return cap_; }
    void cap(u64 bytes);

private:
    ScriptStore() = default;
    std::unique_ptr<StateDb> db_;
    u64 cap_ = 0;
    std::vector<u64> open_;
    u64 next_ = 1;
};

// The file a plugin's is in, below the scripts' folder: "plugins/NAME.db",
// any / in the name written %2F ("" is init.lua's own: "init.db").
std::string script_store_name(std::string_view plugin);

}  // namespace blit

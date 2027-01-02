// blit's own databases (blitstate.hpp).
#include "blitstate.hpp"

#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <utility>

#include "fsio.hpp"
#include "hops.hpp"
#include "remote.hpp"

namespace blit {

namespace {

// The undo files kept before (path, a line; the hash of its text, a line;
// then the history) moved in, the oldest first, and named in *done.
using MovedIn = std::vector<std::string>;
bool undo_move_in(StateDb& db, const std::string& dir, MovedIn* done, std::string* why) {
    if (dir.empty() || fs_kind(dir) != 2) return true;
    for (const FsEntry& f : fs_list(dir)) {
        if (f.dir || !f.name.ends_with(".undo")) continue;
        const std::string file = dir + "/" + f.name;
        std::string kept;
        struct stat st;
        if (::stat(file.c_str(), &st) != 0 || !fs_read(file, &kept, 8u << 20)) continue;
        const size_t a = kept.find('\n'), b = a == std::string::npos ? a : kept.find('\n', a + 1);
        if (b != std::string::npos &&
            !db.exec("INSERT OR REPLACE INTO undo(path, hash, history, written) VALUES (?, ?, ?, ?)",
                     {StateValue(kept.substr(0, a)), StateValue(kept.substr(a + 1, b - a - 1)), StateValue::blob(std::string_view(kept).substr(b + 1)), StateValue(static_cast<i64>(st.st_mtime))},
                     why))
            return false;
        done->push_back(file);
    }
    return true;
}

bool runs_move_in(StateDb& db, const std::string& file, MovedIn* done, std::string* why) {
    std::string text;
    if (file.empty() || fs_kind(file) != 1 || !fs_read(file, &text, 64u << 20)) return true;
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        if (end > at && !db.exec("INSERT INTO runs(line) VALUES (?)", {StateValue(std::string_view(text).substr(at, end - at))}, why)) return false;
        at = end + 1;
    }
    done->push_back(file);
    return true;
}

// The commands run lately from the command search, kept before as a file of
// names, the latest first: each counted once, from the search.
bool commands_move_in(StateDb& db, const std::string& file, MovedIn* done, std::string* why) {
    std::string text;
    struct stat st;
    if (file.empty() || fs_kind(file) != 1 || ::stat(file.c_str(), &st) != 0 || !fs_read(file, &text, 1u << 20)) return true;
    i64 when = static_cast<i64>(st.st_mtime) * 1000;
    for (size_t at = 0; at < text.size();) {
        const size_t end = std::min(text.find('\n', at), text.size());
        if (end > at && !db.exec("INSERT OR IGNORE INTO command_use(title, runs, by_key, by_search, last, picked) VALUES (?, 1, 0, 1, ?, ?)",
                                 {StateValue(std::string_view(text).substr(at, end - at)), StateValue(when), StateValue(when)}, why))
            return false;
        --when;
        at = end + 1;
    }
    done->push_back(file);
    return true;
}

// A step that moves what files held into the tables (`in` names those it
// took): they are taken away once the step is kept, and their folder with
// them if nothing else is in it.
StateMigration moving_in(int version, std::string sql, std::function<bool(StateDb&, MovedIn*, std::string*)> in, const std::string& folder = {}) {
    auto done = std::make_shared<MovedIn>();
    return {version, std::move(sql),
            [done, in = std::move(in)](StateDb& db, std::string* why) {
                done->clear();
                return in(db, done.get(), why);
            },
            [done, folder] {
                for (const std::string& file : *done) std::remove(file.c_str());
                done->clear();
                if (!folder.empty()) ::rmdir(folder.c_str());
            }};
}

std::mutex g_mu;
std::string g_path, g_old_undo, g_old_commands, g_note;
bool g_tried = false;
std::unique_ptr<StateDb> g_db;
std::map<std::string, std::shared_ptr<StateDb>> g_projects;

}  // namespace

StateSchema blit_state_schema(const std::string& old_undo_dir, const std::string& old_commands) {
    StateSchema s;
    s.name = "blit's state";
    s.keep_before = true;
    s.migrations.push_back(moving_in(1,
                            "CREATE TABLE undo(path TEXT PRIMARY KEY, hash TEXT NOT NULL, history BLOB NOT NULL, written INTEGER NOT NULL);"
                            "CREATE INDEX undo_written ON undo(written);",
                            [old_undo_dir](StateDb& db, MovedIn* done, std::string* why) { return undo_move_in(db, old_undo_dir, done, why); }, old_undo_dir));
    s.migrations.push_back({2,
                            "CREATE TABLE file_tx(id INTEGER PRIMARY KEY, made INTEGER NOT NULL, undone INTEGER NOT NULL DEFAULT 0, what TEXT NOT NULL, tx BLOB NOT NULL);",
                            {}});
    // (How often each command is run, commanduse.hpp; the answers given to blit's questions, askhistory.hpp.)
    s.migrations.push_back(moving_in(3,
                            "CREATE TABLE command_use(title TEXT PRIMARY KEY, runs INTEGER NOT NULL, by_key INTEGER NOT NULL, by_search INTEGER NOT NULL,"
                            " last INTEGER NOT NULL, picked INTEGER NOT NULL);"
                            "CREATE TABLE ask_history(id INTEGER PRIMARY KEY, prompt TEXT NOT NULL, command TEXT NOT NULL, answer TEXT NOT NULL, at INTEGER NOT NULL);"
                            "CREATE INDEX ask_history_prompt ON ask_history(prompt, command);",
                            [old_commands](StateDb& db, MovedIn* done, std::string* why) { return commands_move_in(db, old_commands, done, why); }));
    // (Lines kept by the user with a note, bookmarks.hpp: never dropped for room.)
    s.migrations.push_back({4,
                            "CREATE TABLE bookmarks(id INTEGER PRIMARY KEY, path TEXT NOT NULL, line INTEGER NOT NULL, note TEXT NOT NULL, text TEXT NOT NULL,"
                            " above TEXT NOT NULL, above_n INTEGER NOT NULL, below TEXT NOT NULL, below_n INTEGER NOT NULL, lost INTEGER NOT NULL, made INTEGER NOT NULL);",
                            {}});
    // (How often each row of a right-click menu, and each kind of fix, is picked: commanduse.hpp.)
    s.migrations.push_back({5,
                            "CREATE TABLE item_use(title TEXT PRIMARY KEY, runs INTEGER NOT NULL, by_key INTEGER NOT NULL, by_search INTEGER NOT NULL,"
                            " last INTEGER NOT NULL, picked INTEGER NOT NULL);",
                            {}});
    // (Notes taken off the list of those about where one is, noteshere.hpp: file "", everywhere.)
    s.migrations.push_back({6, "CREATE TABLE notes_hidden(folder TEXT NOT NULL, note TEXT NOT NULL, file TEXT NOT NULL, PRIMARY KEY(folder, note, file)) WITHOUT ROWID;", {}});
    // (Files written out of a note's code blocks, as they were when the two last agreed: literate.hpp.)
    s.migrations.push_back({7, "CREATE TABLE literate(file TEXT PRIMARY KEY, note TEXT NOT NULL, text BLOB NOT NULL, before BLOB NOT NULL, at INTEGER NOT NULL);"
                               // (Runs of a note's cells that gave nothing to save there, by their hashes: noteoutput.hpp.)
                               "CREATE TABLE note_ran(note TEXT NOT NULL, run TEXT NOT NULL, at INTEGER NOT NULL, PRIMARY KEY(note, run));", {}});
    // (How each test went last, by project: testresults.hpp.)
    s.migrations.push_back({8,
                            "CREATE TABLE test_results(id INTEGER PRIMARY KEY, root TEXT NOT NULL, key TEXT NOT NULL, result INTEGER NOT NULL, message TEXT NOT NULL,"
                            " seconds REAL NOT NULL, fail_path TEXT NOT NULL, fail_line INTEGER NOT NULL, failure_output TEXT NOT NULL, failure_text TEXT NOT NULL,"
                            " waves TEXT NOT NULL, flaky INTEGER NOT NULL, stats TEXT NOT NULL, bytes INTEGER NOT NULL, at INTEGER NOT NULL, UNIQUE(root, key));",
                            {}});
    // (A tab as it was left, by its file, the kind of tab and the part of the file it shows: keptviews.hpp.)
    s.migrations.push_back({9,
                            "CREATE TABLE tab_views(kind TEXT NOT NULL, file TEXT NOT NULL, part TEXT NOT NULL, view TEXT NOT NULL, at INTEGER NOT NULL, PRIMARY KEY(kind, file, part));",
                            {}});
    s.caps.push_back({"undo", "written", "length(history)", 0, 64u << 20});
    s.caps.push_back({"file_tx", "id", "length(tx)", 200, 64u << 20});
    s.caps.push_back({"literate", "at", "length(text) + length(before)", 5000, 32u << 20});
    s.caps.push_back({"note_ran", "at", "length(note)", 20'000, 0});
    s.caps.push_back({"command_use", "last", "length(title)", 2000, 0});
    s.caps.push_back({"item_use", "last", "length(title)", 2000, 0});
    s.caps.push_back({"ask_history", "at", "length(answer)", 2000, 1u << 20});
    s.caps.push_back({"test_results", "at", "bytes", 100'000, 32u << 20});
    s.caps.push_back({"tab_views", "at", "length(view)", 5000, 64u << 20});
    s.file_bytes = 192u << 20;
    return s;
}

StateSchema project_state_schema(const std::string& old_runs) {
    StateSchema s;
    s.name = "the project's state";
    s.keep_before = true;
    s.migrations.push_back(moving_in(1, "CREATE TABLE runs(id INTEGER PRIMARY KEY, line TEXT NOT NULL);",
                                     [old_runs](StateDb& db, MovedIn* done, std::string* why) { return runs_move_in(db, old_runs, done, why); }));
    // (The Recent Runs feed and the numbers kept at each commit: runfeed.hpp.)
    s.migrations.push_back({2,
                            "CREATE TABLE feed(id INTEGER PRIMARY KEY, kind TEXT NOT NULL, name TEXT NOT NULL, cmd TEXT NOT NULL, dir TEXT NOT NULL,"
                            " commit_id TEXT NOT NULL, branch TEXT NOT NULL, started INTEGER NOT NULL, ended INTEGER NOT NULL, seconds REAL NOT NULL,"
                            " status INTEGER NOT NULL, stopped INTEGER NOT NULL, errors INTEGER NOT NULL, warnings INTEGER NOT NULL, summary TEXT NOT NULL, log TEXT NOT NULL);"
                            "CREATE INDEX feed_commit ON feed(commit_id);"
                            "CREATE TABLE telemetry(id INTEGER PRIMARY KEY, commit_id TEXT NOT NULL, branch TEXT NOT NULL, run_id INTEGER NOT NULL, at INTEGER NOT NULL,"
                            " metric TEXT NOT NULL, value REAL NOT NULL, unit TEXT NOT NULL);"
                            "CREATE INDEX telemetry_commit ON telemetry(commit_id, metric);",
                            {}});
    // (Each file's compile time at each commit: compiletimes.hpp.)
    s.migrations.push_back({3,
                            "CREATE TABLE compile_times(id INTEGER PRIMARY KEY, commit_id TEXT NOT NULL, at INTEGER NOT NULL, dir TEXT NOT NULL, output TEXT NOT NULL,"
                            " ms REAL NOT NULL, UNIQUE(dir, output, commit_id));",
                            {}});
    // (Each FPGA build's numbers and modules at its sources' commit: fpgahistory.hpp.)
    s.migrations.push_back({4,
                            "CREATE TABLE fpga_runs(id INTEGER PRIMARY KEY, task TEXT NOT NULL, commit_id TEXT NOT NULL, sources TEXT NOT NULL, at INTEGER NOT NULL,"
                            " numbers TEXT NOT NULL, modules TEXT NOT NULL);",
                            {}});
    // (Runs that are no task's: what runs them again. Runs pinned, and the
    // files runs made: runresults.hpp.)
    s.migrations.push_back({5,
                            "ALTER TABLE feed ADD COLUMN maker TEXT NOT NULL DEFAULT '';"
                            "ALTER TABLE feed ADD COLUMN ask TEXT NOT NULL DEFAULT '';"
                            "ALTER TABLE feed ADD COLUMN pinned INTEGER NOT NULL DEFAULT 0;"
                            "CREATE TABLE run_files(id INTEGER PRIMARY KEY, run_id INTEGER NOT NULL, name TEXT NOT NULL, path TEXT NOT NULL, bytes INTEGER NOT NULL, state INTEGER NOT NULL);"
                            "CREATE INDEX run_files_run ON run_files(run_id);",
                            {}});
    // (How far each number kept at a commit may be off, and its runs as
    // doubles' bytes, where they are known: numberchange.hpp tells by them.)
    s.migrations.push_back({6,
                            "ALTER TABLE telemetry ADD COLUMN error REAL NOT NULL DEFAULT -1;"
                            "ALTER TABLE telemetry ADD COLUMN samples BLOB NOT NULL DEFAULT x'';",
                            {}});
    // (The configuration chosen of each of the project's files of them: namedconfigs.hpp.)
    s.migrations.push_back({7, "CREATE TABLE chosen(file TEXT PRIMARY KEY, name TEXT NOT NULL);", {}});
    s.caps.push_back({"runs", "id", "length(line)", 1000, 0});
    s.caps.push_back({"feed", "id", "length(log) + length(cmd) + length(ask)", 2000, 32u << 20, "pinned"});
    s.caps.push_back({"telemetry", "id", "length(samples)", 50000, 16u << 20});
    s.caps.push_back({"compile_times", "at", "", 200000, 0});
    s.caps.push_back({"fpga_runs", "id", "length(modules) + length(sources)", 1000, 32u << 20});
    s.file_bytes = 128u << 20;
    return s;
}

void blit_state_use(const std::string& path, const std::string& old_undo_dir, const std::string& old_commands) {
    std::lock_guard lock(g_mu);
    const char* own = std::getenv("BLIT_STATE_DB");
    g_path = own && *own ? std::string(own) : path;
    g_old_undo = old_undo_dir;
    g_old_commands = old_commands;
    g_tried = false;
    g_db.reset();
}

StateDb* blit_state() {
    std::lock_guard lock(g_mu);
    if (!g_tried) {
        g_tried = true;
        if (g_path.empty())
            if (const char* own = std::getenv("BLIT_STATE_DB"); own && *own) g_path = own;  // (a run that never said: the tests' own)
        if (!g_path.empty()) {
            std::string why, note;
            g_db = StateDb::open(g_path, blit_state_schema(g_old_undo, g_old_commands), &why, &note);
            g_note = g_db ? note : "blit's state is not kept: " + why;
        }
    }
    return g_db.get();
}

std::string blit_state_note() {
    std::lock_guard lock(g_mu);
    return std::exchange(g_note, {});
}

std::shared_ptr<StateDb> project_state_db(const std::string& root) { return is_remote(root) ? nullptr : project_runs_db(root); }

std::shared_ptr<StateDb> project_runs_db(const std::string& root) {
    if (root.empty() || throwaway_path(root)) return nullptr;
    const auto file = [&](std::string_view what) { return is_remote(root) ? project_state_here(root, what) : project_state(root, what); };
    std::lock_guard lock(g_mu);
    if (auto it = g_projects.find(root); it != g_projects.end()) return it->second;
    std::string why;
    std::shared_ptr<StateDb> db;
    if (const std::string at = file("state.db"); !at.empty()) db = StateDb::open(at, project_state_schema(file("runs") + "/runs.jsonl"), &why);
    g_projects[root] = db;  // (null too: not tried again)
    return db;
}

}  // namespace blit

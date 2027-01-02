// The result files of finished runs (runresults.hpp): rows of the project's
// state.db (run_files), and a folder for each run beside it.
#include "runresults.hpp"

#include <algorithm>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <set>
#include <string>
#include <system_error>
#include <utility>

#include "amount.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "statedb.hpp"

namespace blit {

namespace {

namespace fs = std::filesystem;

constexpr i64 kOldSeconds = 30 * 86400;
constexpr i64 kWritingSeconds = 86400;  // (after so long, one still "being written" is not)
constexpr const char* kOfRun = "(SELECT 1 FROM feed WHERE feed.id = run_files.run_id)";
constexpr const char* kPinnedRun = "COALESCE((SELECT pinned FROM feed WHERE feed.id = run_files.run_id), 0)";

// A name that is one file's in a folder, whatever was asked for.
std::string file_name_of(const std::string& name) {
    std::string out;
    for (const char c : name) out += c == '/' || c == '\\' || static_cast<unsigned char>(c) < 0x20 ? '_' : c;
    return out.empty() || out == "." || out == ".." ? std::string("result") : out;
}

u64 bytes_of(const fs::path& p) {
    std::error_code ec;
    if (fs::is_regular_file(p, ec)) {
        const u64 n = fs::file_size(p, ec);
        return ec ? 0 : n;
    }
    u64 all = 0;
    for (auto it = fs::recursive_directory_iterator(p, fs::directory_options::skip_permission_denied, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        std::error_code e;
        if (it->is_regular_file(e) && !it->is_symlink(e))
            if (const u64 n = it->file_size(e); !e) all += n;
    }
    return all;
}

u64 sum(StateDb& db, const std::string& where) {
    const std::optional<StateValue> v = db.one("SELECT COALESCE(SUM(bytes), 0) FROM run_files WHERE " + where);
    return v ? static_cast<u64>(std::max<i64>(0, v->integer())) : 0;
}

const std::string kIsKept = "state = " + std::to_string(RunFile::kKept);

// The folder of a run's files: its rows' path up to the slash.
std::string folder_in(const std::string& path) { return path.substr(0, path.find('/')); }

bool removed(const std::string& folder, const std::string& name, std::string* why) {
    if (name.empty() || name == "." || name == ".." || name.find('/') != std::string::npos) return true;
    std::error_code ec;
    fs::remove_all(fs::path(folder) / name, ec);
    if (ec && why && why->empty()) *why = "cannot delete " + folder + "/" + name + ": " + ec.message();
    return !ec;
}

// A run's files let go, unless it has been pinned meanwhile (another blit's
// pin counts too: it is asked in the one statement). The bytes.
u64 let_go(StateDb& db, const std::string& folder, i64 run, std::string* why) {
    std::set<std::string> names;
    u64 bytes = 0;
    const bool ok = db.transaction([&] {
        (void)db.query("SELECT path, bytes FROM run_files WHERE run_id = ? AND " + kIsKept + " AND NOT " + kPinnedRun, {StateValue(run)}, [&](const StateRow& row) {
            names.insert(folder_in(row[0].text())), bytes += static_cast<u64>(row[1].integer());
            return true;
        });
        return names.empty() || db.exec("UPDATE run_files SET state = ? WHERE run_id = ? AND " + kIsKept, {StateValue(static_cast<int>(RunFile::kLetGo)), StateValue(run)}, why);
    }, why);
    if (!ok || names.empty()) return 0;
    for (const std::string& n : names) (void)removed(folder, n, why);  // (what cannot be: a stray now, offered to be cleaned up)
    return bytes;
}

// The files of runs the feed has dropped: gone with them.
u64 dropped_runs(StateDb& db, const std::string& folder, std::string* why) {
    std::set<std::string> names;
    u64 bytes = 0;
    (void)db.query(std::string("SELECT path, bytes, state FROM run_files WHERE NOT EXISTS ") + kOfRun, {}, [&](const StateRow& row) {
        names.insert(folder_in(row[0].text()));
        if (row[2].integer() == RunFile::kKept) bytes += static_cast<u64>(row[1].integer());
        return true;
    });
    for (const std::string& n : names)
        if (removed(folder, n, why)) (void)db.exec("DELETE FROM run_files WHERE (path = ?1 OR path LIKE ?1 || '/%') AND NOT EXISTS " + std::string(kOfRun), {StateValue(n)});
    return names.empty() ? 0 : bytes;
}

// What is in the folder and is no run's: its names. Those being written now are not among them.
std::vector<std::string> strays(StateDb& db, const std::string& folder, i64 now) {
    std::vector<std::string> found;
    std::error_code ec;
    for (auto it = fs::directory_iterator(folder, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) found.push_back(it->path().filename().string());
    // (Asked after the folder was read: a run's rows are there before its files are.)
    std::set<std::string> known;
    const bool asked = db.query("SELECT path FROM run_files LEFT JOIN feed ON feed.id = run_id WHERE state = ? OR (state = ? AND COALESCE(ended, 0) > ?)",
                                {StateValue(static_cast<int>(RunFile::kKept)), StateValue(static_cast<int>(RunFile::kUnfinished)), StateValue(now - kWritingSeconds)}, [&](const StateRow& row) {
                                    known.insert(folder_in(row[0].text()));
                                    return true;
                                });
    if (!asked) return {};
    std::erase_if(found, [&](const std::string& n) { return known.contains(n); });
    return found;
}

std::vector<i64> runs_to_clean(StateDb& db, ResultsClean which, i64 now) {
    std::vector<i64> runs;
    if (which == ResultsClean::kStrays) return runs;
    const i64 before = which == ResultsClean::kAll ? INT64_MAX : now - kOldSeconds;
    (void)db.query("SELECT DISTINCT run_id FROM run_files JOIN feed ON feed.id = run_id WHERE " + kIsKept + " AND pinned = 0 AND ended < ? ORDER BY run_id", {StateValue(before)}, [&](const StateRow& row) {
        runs.push_back(row[0].integer());
        return true;
    });
    return runs;
}

// A file or a folder moved: renamed, or where that cannot be (another disk)
// copied whole and then taken away.
bool move_whole(const std::string& from, const std::string& to, std::string* why) {
    std::error_code ec;
    fs::rename(from, to, ec);
    if (!ec) return true;
    ec.clear();
    fs::copy(from, to, fs::copy_options::recursive | fs::copy_options::copy_symlinks, ec);
    std::error_code left;
    if (ec) {
        *why = "cannot move " + from + ": " + ec.message();
        fs::remove_all(to, left);
        return false;
    }
    fs::remove_all(from, left);
    return true;
}

}  // namespace

std::string results_folder(const StateDb& db) { return parent_of(db.path()) + "/results"; }

bool results_keep(StateDb& db, i64 run, std::vector<RunResult> files, u64 limit, const std::stop_token& stop, std::string* why) {
    if (files.empty()) return true;
    for (RunResult& f : files)
        if (f.make) f.text = f.make(), f.make = {};
    const std::string folder = results_folder(db);
    // (A name of its own, also where a new state.db counts runs from 1 again.)
    char stamp[32];
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    ::localtime_r(&now, &tm);
    std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S-", &tm);
    const std::string own = stamp + std::to_string(run);

    u64 size = 0;
    std::vector<std::pair<std::string, u64>> named;  // (each one's name there, and its size)
    for (const RunResult& f : files) {
        std::string name = file_name_of(f.name);
        for (int n = 2; std::ranges::any_of(named, [&](const auto& x) { return x.first == name; }); ++n) name = std::to_string(n) + "-" + file_name_of(f.name);
        const u64 bytes = !f.from.empty() && !is_remote(f.from) ? bytes_of(f.from) : f.text.size();
        named.emplace_back(name, bytes), size += bytes;
    }
    const auto rows = [&](RunFile::State state) {
        return db.transaction([&] {
            if (!db.exec("DELETE FROM run_files WHERE run_id = ?", {StateValue(run)}, why)) return false;
            for (const auto& [name, bytes] : named)
                if (!db.exec("INSERT INTO run_files(run_id, name, path, bytes, state) VALUES (?, ?, ?, ?, ?)",
                             {StateValue(run), StateValue(name), StateValue(own + "/" + name), StateValue(bytes), StateValue(static_cast<int>(state))}, why))
                    return false;
            return true;
        }, why);
    };
    const auto room = [&] {
        const u64 pinned = sum(db, kIsKept + " AND " + kPinnedRun);
        if (size > limit) {
            *why = limit ? "they are " + size_text(size) + ", and the limit is " + size_text(limit) : "the limit is 0 (build.results_mb)";
        } else if (pinned + size > limit) {
            *why = "they are " + size_text(size) + ", and the pinned runs' take " + size_text(pinned) + " of the " + size_text(limit) + " there are";
        } else {
            return true;
        }
        (void)rows(RunFile::kNoRoom);
        return false;
    };
    if (!room()) {
        // (Without what is to be moved, which is the large one and stays where it is, there may be.)
        std::vector<RunResult> rest = files;
        if (!std::erase_if(rest, [](const RunResult& f) { return f.moved; }) || rest.empty()) return false;
        std::string left;
        for (const RunResult& f : files)
            if (f.moved) left += (left.empty() ? "" : ", ") + f.from;
        const std::string full = *why;
        if (results_keep(db, run, std::move(rest), limit, stop, why)) *why = full + ". Left where it was: " + left;
        return false;
    }
    if (!rows(RunFile::kUnfinished)) return false;

    std::string err;
    // What was copied or written is taken away again, and what was moved put back.
    size_t moved = 0;
    const auto undone = [&] {
        std::string lost;
        bool back = true;
        for (size_t i = 0; i < moved; ++i)
            if (files[i].moved && !move_whole(folder + "/" + own + "/" + named[i].first, files[i].from, &lost)) back = false;
        if (back) (void)removed(folder, own, nullptr);
    };
    bool ok = fs_mkdirs(folder + "/" + own, &err);
    for (size_t i = 0; ok && i < files.size(); ++i) {
        const std::string to = folder + "/" + own + "/" + named[i].first;
        if (files[i].moved) {
            if (stop.stop_requested()) ok = false;
            else if (ok = move_whole(files[i].from, to, &err); ok) moved = i + 1;
            continue;
        }
        ok = files[i].from.empty() ? fs_write(to, files[i].text, &err) : fs_copy(files[i].from, to, &err, stop);
        if (ok && !files[i].from.empty()) size += bytes_of(to) - named[i].second, named[i].second = bytes_of(to);
    }
    if (ok && stop.stop_requested()) ok = false, err = "blit was closing";
    if (!ok) {
        undone();  // (the rows stay: the run says that its files are not whole)
        *why = err;
        return false;
    }
    if (!room() || !rows(RunFile::kKept)) {  // (they grew as they were copied, or another blit pinned more meanwhile)
        undone();
        return false;
    }
    (void)results_trim(db, limit);
    return true;
}

std::vector<RunFile> results_of(StateDb& db, i64 run) {
    std::vector<RunFile> out;
    const std::string folder = results_folder(db) + "/";
    (void)db.query("SELECT id, run_id, name, path, bytes, state FROM run_files WHERE run_id = ? ORDER BY id", {StateValue(run)}, [&](const StateRow& row) {
        if (row[3].text().find("..") != std::string::npos && ("/" + row[3].text() + "/").find("/../") != std::string::npos) return true;  // (a state.db in the project's own folder is anyone's)
        out.push_back({row[0].integer(), row[1].integer(), row[2].text(), folder + row[3].text(), static_cast<u64>(row[4].integer()), static_cast<RunFile::State>(row[5].integer())});
        return true;
    });
    return out;
}

bool run_pin(StateDb& db, i64 run, bool pinned, std::string* why) { return db.exec("UPDATE feed SET pinned = ? WHERE id = ?", {StateValue(pinned ? 1 : 0), StateValue(run)}, why); }

u64 results_trim(StateDb& db, u64 limit, std::string* why) {
    const std::string folder = results_folder(db);
    u64 gone = dropped_runs(db, folder, why);
    u64 kept = sum(db, kIsKept);
    if (kept <= limit) return gone;
    std::vector<i64> runs;  // (the oldest first)
    (void)db.query("SELECT DISTINCT run_id FROM run_files WHERE " + kIsKept + " AND NOT " + kPinnedRun + " ORDER BY run_id", {}, [&](const StateRow& row) {
        runs.push_back(row[0].integer());
        return true;
    });
    for (const i64 run : runs) {
        if (kept <= limit) break;
        const u64 went = let_go(db, folder, run, why);
        gone += went, kept -= std::min(kept, went);
    }
    return gone;
}

ResultsUse results_use(StateDb& db, u64 limit) {
    ResultsUse u;
    u.limit = limit;
    const auto count = [&](const std::string& where) {
        const std::optional<StateValue> v = db.one("SELECT COUNT(DISTINCT run_id) FROM run_files WHERE " + where);
        return v ? static_cast<u32>(v->integer()) : 0;
    };
    const std::string pinned = kIsKept + " AND " + kPinnedRun;
    u.kept = sum(db, kIsKept), u.pinned = sum(db, pinned);
    u.runs = count(kIsKept), u.pinned_runs = count(pinned);
    u.strays = results_cleanable(db, ResultsClean::kStrays, static_cast<i64>(std::time(nullptr)));
    return u;
}

u64 results_cleanable(StateDb& db, ResultsClean which, i64 now) {
    u64 bytes = 0;
    const std::string folder = results_folder(db);
    for (const std::string& n : strays(db, folder, now)) bytes += bytes_of(fs::path(folder) / n);
    for (const i64 run : runs_to_clean(db, which, now)) bytes += sum(db, kIsKept + " AND run_id = " + std::to_string(run));
    return bytes;
}

u64 results_clean(StateDb& db, ResultsClean which, i64 now, std::string* why) {
    const std::string folder = results_folder(db);
    u64 gone = dropped_runs(db, folder, why);
    for (const std::string& n : strays(db, folder, now)) {
        const u64 bytes = bytes_of(fs::path(folder) / n);
        if (removed(folder, n, why)) gone += bytes;
    }
    for (const i64 run : runs_to_clean(db, which, now)) gone += let_go(db, folder, run, why);
    return gone;
}

std::string run_file_words(const RunFile& f) {
    const char* const end = f.state == RunFile::kLetGo ? ", let go" : f.state == RunFile::kNoRoom ? ", not kept: no room" : f.state == RunFile::kUnfinished ? ", not written whole" : "";
    return f.name + " (" + size_text(f.bytes) + end + ")";
}

}  // namespace blit

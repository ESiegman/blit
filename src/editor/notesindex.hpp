#pragma once
// The notes' index (notesdb.hpp) kept as the files are, off the main
// thread: the folder looked through as it starts, then watched (watch.hpp),
// a note changed by blit or by another program read again a moment after;
// and asked. An index lost or damaged while it is used is made again.
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "jobqueue.hpp"
#include "notesdb.hpp"

namespace blit {

class DirWatch;

class NotesIndex {
public:
    // The notes of `folder` (whole path), in the file db_path. `changed` is
    // called on a worker thread whenever a question may have another answer,
    // or status() has.
    NotesIndex(std::string folder, std::string db_path, std::function<void()> changed);
    ~NotesIndex();
    NotesIndex(const NotesIndex&) = delete;
    NotesIndex& operator=(const NotesIndex&) = delete;

    const std::string& folder() const { return folder_; }
    // The whole folder looked through again.
    void look();
    // A file blit has just written (any file: one that is no note of the
    // folder is nothing), without waiting for the system to say so.
    void saved(const std::string& path);
    // Still behind the files: looking through them, or reading some.
    bool busy() const { return lane_.busy(); }
    // "1,204 notes", or what is under way: "Reading the notes (300 of
    // 1,204)"; and what went wrong last, if something did.
    std::string status() const;

    // The index asked on a worker, `ask` given it there (null: it cannot be
    // opened). A question under way or waiting is dropped for a newer one.
    void ask(std::function<void(NotesDb*)> ask);
    // The same, but each asked in its turn and none dropped: what must be
    // answered though something else is asked (a rename's links).
    void look_up(std::function<void(NotesDb*)> ask);
    // `then` called on a worker once what is being read now has been (at
    // once, if nothing is): for a question whose answer should have it all.
    void read(std::function<void()> then);
    bool asking() const { return asks_.busy(); }

private:
    enum What : u8 { kWhole, kDirs, kFile };
    void post(What what, std::string path = {});
    void answer(std::unique_ptr<NotesDb>& db, const std::function<void(NotesDb*)>& ask, const CancelToken& token);
    void run(What what, const std::string& path, const CancelToken& token);
    NotesDb* opened(std::unique_ptr<NotesDb>& db, bool* fresh, std::string* why) const;
    void say(std::string doing, std::string wrong);

    std::string folder_, db_path_;
    std::function<void()> changed_;
    mutable std::mutex mu_;      // (the three below)
    std::string doing_, wrong_;
    u32 count_ = 0;
    std::atomic<bool> heard_{false};     // (a look at what the watcher heard is posted)
    std::unique_ptr<DirWatch> watch_;    // (lane_'s)
    std::unique_ptr<NotesDb> writer_;    // (lane_'s)
    std::unique_ptr<NotesDb> reader_;    // (asks_'s)
    std::unique_ptr<NotesDb> looker_;    // (looks_'s)
    JobLane lane_{"notes"}, asks_{"notes asked"}, looks_{"notes looked up"};
};

// A file of the notes folder by its name alone, wherever it is in it (""
// none; a worker's call).
std::string notes_file_named(const std::string& folder, std::string_view name);

// The same for one who asks again and again, on any thread: the folder's
// names kept, and read again for one that is not there (every 2 seconds at
// most).
class NotesFiles {
public:
    std::string named(const std::string& folder, std::string_view name);

private:
    std::mutex mu_;
    std::string folder_;
    std::unordered_map<std::string, std::string> at_;  // (a name: the file nearest the top)
    u64 read_ns_ = 0;
};

}  // namespace blit

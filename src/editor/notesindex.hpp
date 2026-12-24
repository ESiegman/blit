#pragma once
// The notes' indexes (notesdb.hpp), one for each folder open, kept as the
// files are, off the main thread: a folder looked through as it starts, then
// watched (watch.hpp), a note changed by blit or by another program read
// again a moment after; and asked, all of them as one (notesall.hpp). An
// index lost or damaged while it is used is made again.
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "jobqueue.hpp"
#include "notefolders.hpp"
#include "notesall.hpp"

namespace blit {

class NotesIndex {
public:
    // The notes of `folders`, the index of each in the cache folder `cache`
    // (notes_db_path). `changed` is called on a worker thread whenever a
    // question may have another answer, or status() has.
    NotesIndex(NoteFolders folders, std::string cache, std::function<void()> changed);
    ~NotesIndex();
    NotesIndex(const NotesIndex&) = delete;
    NotesIndex& operator=(const NotesIndex&) = delete;

    const NoteFolders& folders() const { return folders_; }  // (of the thread that sets them)
    // Other folders from here on: one that was there already is not read
    // again, one new is, one gone is let go of.
    void set(NoteFolders folders);
    // Every folder looked through again.
    void look();
    // A file blit has just written (any file: one that is no note of the
    // folders is nothing), without waiting for the system to say so.
    void saved(const std::string& path);
    // Still behind the files: looking through them, or reading some.
    bool busy() const;
    // "1,204 notes", "1,204 notes in 2 folders", or what is under way:
    // "Reading the notes (300 of 1,204)"; and what went wrong last, if
    // something did.
    std::string status() const;

    // The indexes asked on a worker, `ask` given them there (null: none can
    // be opened). A question under way or waiting is dropped for a newer one.
    void ask(std::function<void(NotesAll*)> ask);
    // The same, but each asked in its turn and none dropped: what must be
    // answered though something else is asked (a rename's links).
    void look_up(std::function<void(NotesAll*)> ask);
    // The same for the queries on show: they do not wait for what is looked
    // up (the links of a large folder take longer than all of them do).
    void query(std::function<void(NotesAll*)> ask);
    // `then` called on a worker once what is being read now has been (at
    // once, if nothing is): for a question whose answer should have it all.
    void read(std::function<void()> then);
    bool asking() const { return asks_.busy(); }

private:
    struct Shelf;  // a folder: its index, what reads and what watches it
    using Shelves = std::vector<std::shared_ptr<Shelf>>;
    using Readers = std::map<std::string, std::unique_ptr<NotesDb>>;  // (by the folder: a lane's own)
    void answer(Readers& readers, const NoteFolders& folders, const Shelves& shelves, const std::function<void(NotesAll*)>& ask, const CancelToken& token);

    NoteFolders folders_;
    std::string cache_;
    std::function<void()> changed_;
    Shelves shelves_;  // (one for each of folders_)
    std::shared_ptr<std::atomic<bool>> gone_ = std::make_shared<std::atomic<bool>>(false);  // (this has: read's `then` is not called)
    Readers reader_, looker_, answerer_;  // (asks_'s, looks_'s, queries_')
    JobLane asks_{"notes asked"}, looks_{"notes looked up"}, queries_{"notes queried"};
};

// A file of a notes folder by its name alone, wherever it is in it (""
// none; a worker's call).
std::string notes_file_named(const std::string& folder, std::string_view name);

// The same for one who asks again and again, on any thread: each folder's
// names kept, and read again for one that is not there (every 2 seconds at
// most).
class NotesFiles {
public:
    std::string named(const std::string& folder, std::string_view name);

private:
    struct Names {
        std::unordered_map<std::string, std::string> at;  // (a name: the file nearest the top)
        u64 read_ns = 0;
    };
    std::mutex mu_;
    std::map<std::string, Names> of_;  // (by the folder)
};

}  // namespace blit

#pragma once
// Files on other machines, read, written and listed off the main thread
// (remotefiles.cpp; remote.hpp has the connections): a worker reads files
// (opened, looked at again, compared), a saver writes them in the order
// asked, a lister lists folders for the box that opens files, and errands
// run other work that waits on a connection. Nothing here waits for the
// network on the main thread, and a machine still being connected to holds
// up only what is for it; what the threads have done is taken from
// here (take_*) and wakes the main loop as Wake::kRemote. The app
// (appremote.cpp) fills its tabs in from it.
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "buffer.hpp"
#include "common.hpp"
#include "remote.hpp"

namespace blit {

// Work done on a thread of its own that waits on a connection; what it
// gives back is run on the main thread.
using RemoteErrand = std::function<std::function<void()>(std::stop_token)>;

class RemoteFiles {
public:
    static constexpr u64 kKeepMost = 16u << 20;  // (Save::keep: as large as the local history keeps)
    static constexpr int kCapture = 8;  // (a Done's status, past Remote::fetch's own: an ILA capture's CSV, not read)
    static constexpr int kTable = 9;    // (a CSV or TSV too large to fetch, not read: its table reads it there, remotetable.hpp)

    // A file read: as Remote::fetch's status (6: a folder; kCapture, kTable), its
    // bytes or why not, and its time there.
    struct Done {
        u64 doc = 0;
        std::string path;
        int status = 0;
        std::string bytes, error;
        i64 modified = 0;
        bool reload = false;
        i64 known = 0;  // (a reload: the time of the file it was asked against)
        bool compare = false;
        bool revert = false;  // (a compare's: read to be the tab's text)
    };
    // A save asked for: the text as it was (its pieces, which stay as they
    // are while the document is open; or a copy), the document's place in
    // its history, the name it had (Save as), and the time of the file
    // there it was read from (0: there was none). What is there then is
    // looked at as it is written (Remote::write_over): a file that has
    // changed, gone or been made read-only since is left as it is. `text` is
    // held until it is written, or the app has it back (Saved::text).
    struct Save {
        u64 id = 0;  // (given by save())
        u64 doc = 0;
        std::string path;
        std::vector<Piece> pieces;
        std::shared_ptr<const std::string> text;
        std::shared_ptr<const std::string> bytes;  // what is written, where that is not the text itself (it is in another encoding)
        u64 point = 0;
        std::optional<std::string> was;
        i64 known = 0;
        i64 stamp = 0;  // (the time of the file there as the tab had it, whether it is minded or not; 0: none, or not read)
        u64 revision = 0;  // (the document's, when it was asked for)
        bool keep = false;  // (written whatever is there, a text nobody read here: that is wanted, see Saved)
        bool fresh = false;  // (a new name: not written if a file of that name is there)
        bool over = false;   // (asked for whatever is there: :w!)
        bool force = false;  // (a read-only file too: :w!, Save anyway)
        bool after = false;  // (save()'s: a save of the same file was under way, whose time `known` is from before)
        u64 since = 0;       // (the saver's: when its machine was first waited for)
    };
    // A save written, or not (moved: the file there changed since it was
    // read; gone: and is no longer there; read_only: made so).
    struct Saved {
        u64 id = 0, doc = 0;
        std::string path;
        u64 point = 0;
        bool ok = false;
        std::string error;
        i64 modified = 0;
        std::optional<std::string> was;
        bool moved = false, gone = false, read_only = false;
        bool fresh = false, force = false;  // (as the Save had them)
        bool kept = false;  // (Save::keep) what was there before it
        std::string there_was;
        std::shared_ptr<const std::string> text, bytes;  // what was to be written
        i64 known = 0, stamp = 0;  // (as the Save had them)
        bool offline = false;  // (not written: its machine could not be reached, or the connection went as it was written)
    };
    // A text on its way there, not known to be written yet (no text: its
    // document still holds it, as pieces).
    struct Unwritten {
        u64 id = 0;  // the save's
        u64 doc = 0;
        std::string path;
        i64 stamp = 0;
        std::shared_ptr<const std::string> text;
    };

    RemoteFiles();
    ~RemoteFiles();  // (the connections closed for good, those the agents keep working kept as keep_working says)
    RemoteFiles(const RemoteFiles&) = delete;
    RemoteFiles& operator=(const RemoteFiles&) = delete;
    void keep_working(bool keep);

    void errand(RemoteErrand work);
    // (One asked for already is not asked again. as_text: a CSV or TSV's text is wanted, however large.)
    void load(u64 doc, const std::string& path, bool reload, i64 known, bool as_text);
    void compare(u64 doc, const std::string& path, bool revert = false);  // (revert: for "Revert to disk")
    void save(Save s);  // (a save of the same document under the same name still waiting its turn gives way)
    // A document's text is about to go: a save copying it now finishes the
    // copy first, and one waiting its turn takes a copy of its own now.
    void forget(u64 doc);
    // A folder listed: true with what is in it (nothing, if it could not be
    // listed) once it has been; false while that is on its way (or there is
    // no connection: not asked again until listing_again).
    bool listing(const std::string& dir, std::vector<RemoteEntry>* out);
    bool listing_busy() const;
    void listing_again();

    // (Main thread.) Saves under way: of a document, of any, the text the
    // last of a document's took (as its revision), and their paths (doc 0: all).
    bool saving(u64 doc) const;
    bool saving_any() const;
    bool saving_all(u64 doc, u64 revision) const;
    std::vector<std::string> saving_paths(u64 doc) const;
    // The texts of the saves asked for and not yet taken back as written
    // (take_saved). copies: a copy made now of those still in pieces.
    std::vector<Unwritten> unwritten(bool copies);

    // What the threads have done since last asked.
    std::vector<Done> take_done();
    std::vector<Saved> take_saved();  // (and those documents' saves under way counted down)
    std::vector<std::function<void()>> take_errands();
    bool busy() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace blit

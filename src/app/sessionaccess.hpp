#pragma once
// SessionAccess: the session's files and window: saving (as root, in a pane,
// to a path), files on other machines and a shared session, files changed or
// renamed on disk, many files written at once and their undo, quitting, the
// window, the folder worked in, background work and the messages kept.
// One of the interfaces AppCore is made of (appcore.hpp): a feature that
// needs no more than these takes them, not the whole of AppCore. App lends
// it (App::Lent, appcore.cpp); calls are from the main thread.
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "config.hpp"
#include "filetx.hpp"

namespace blit {

struct Doc;
struct Pane;  // (a split: a token here, kept and given back)
struct InstanceAsk;     // (instance.hpp)
struct RemoteAsk;       // (remote.hpp)

// A change made to many files at once (Replace in files, a rename's
// workspace edit, a folder edited as text, a patch, :cdo...): what it did
// to the files on disk not open in a tab (a FileTx: texts, moves, files
// made or deleted, in order, all or none), and the undo states of each
// open one it changed, so that "Undo the last change to files" and "Redo
// the last change to files" take all of it back or do it again, as one
// (appfiletx.cpp). Kept in blit's state, it outlasts a restart.
struct FilesUndo {
    FileTx tx;  // (tx.what: "the replace in files", "the rename")
    struct Open {
        u64 doc = 0, before = 0, after = 0;  // (its undo states before and after)
        bool saved = false;                  // (and saved after, as it had no changes of its own)
        std::string path;                    // (its file, whole)
        bool texts = false;                  // (its texts kept, when small: the tab closed, or blit started again, it is undone as a file)
        std::string text_before, text_after;
    };
    std::vector<Open> open;
    std::shared_ptr<i64> row;  // (its row in blit's state, once written there)
    bool empty() const { return tx.empty() && open.empty(); }
};

// A change to make to many files, all or none (files_apply): what whoever
// makes it has worked out, the files not open as steps and the open ones by
// what is done in their tabs; and, once made, what came of it.
struct FilesChange {
    FileTx tx;             // (tx.what: as FilesUndo's)
    bool written = false;  // its steps are done already (on a worker)
    struct Tab {
        u64 doc = 0;
        std::function<u64(Doc&)> change;  // makes the change there, and says how many places it changed
    };
    std::vector<Tab> tabs;
    std::vector<std::string> failed;  // the files that cannot be changed, and why: one, and none is
    bool save = true;  // the open files saved after, but for those with changes of their own
    // Kept for "Undo the last change to files", also when it changed one
    // open file and nothing else (false: not then, its own undo is enough).
    bool keep = true;
    std::string moved_from, moved_to;  // the move it belongs to, if one: undone with it, as one
    std::function<void(const FileTx&)> wrote;  // told once the steps are done

    u64 places = 0, files = 0;  // how much was changed (what the steps change: counted by who made them)
    std::string unsaved;        // the open files not saved, in words to add to what is said ("" none)
    std::string why;            // not made: "as 2 files cannot be changed: a.c (read only) and b.c (vendored)"

    // An open file as one of them: how it is changed, or, where it may not be, why not (`name`: what it is called there).
    void tab(const Doc& d, const std::string& name, std::function<u64(Doc&)> change);
};

class SessionAccess {
public:
    virtual ~SessionAccess() = default;

    // A folder opened to work in (true: its session came back); a port
    // forwarded from a machine (as typed in "Forward a port").
    virtual bool open_project(const std::string& dir) = 0;
    virtual void forward_port(const std::string& host, const std::string& typed) = 0;

    // Every open file that changed on disk read again.
    virtual void reload_changed() = 0;

    // Tabs saved by their numbers, as Save All saves them.
    virtual void save_docs(const std::vector<u64>& ids) = 0;

    // Whether the window is on show (not hidden, minimised or covered; true
    // with no window).
    virtual bool window_shown() = 0;

    // A state file written on the session's writer (beside itself, then in its
    // place).
    virtual void state_write(std::string file, std::string text) = 0;
    // One that another blit may write too: read again and written there, one
    // blit at a time, `with` making what to write of what it has.
    virtual void state_merge(std::string file, std::function<std::string(std::string_view)> with) = 0;
    // `f` run on that writer in its turn: for what is kept in blit's state (blitstate.hpp).
    virtual void state_run(std::function<void()> f) = 0;
    // A setting written into overrides.conf, as the settings screen writes it,
    // and in effect at once (what is wrong with it said). The folder the
    // window's session is of ("": none is open).
    virtual void setting_write(const std::string& key, const ConfigValue& v) = 0;
    virtual std::string session_folder() = 0;

    // A dialog box saying `what` (level: 0 information, 1 a warning, 2 an
    // error; a scripted run writes it to stderr instead).
    virtual void tell(int level, const std::string& what) = 0;

    // The system told a long job is done (a notification, if blit is behind
    // another window and the job took longer than the settings' least; `doc`:
    // the tab it brings to the front when clicked, started_ns: when it began).
    virtual void job_notify(const std::string& title, const std::string& body, u64 doc, u64 started_ns) = 0;

    // For the files a later `blit` hands over: a script's ask (blit
    // --remote-*) answered, as a line of JSON; the window brought to the front
    // (restored, raised, the app made active), if there is one.
    virtual std::string script_answer(const InstanceAsk& ask) = 0;
    virtual void window_raise() = 0;

    // For a shared session: whether the text's font is made (nothing is laid
    // out before); a tab's text put in place of what it has, as a file read
    // again is (its colours made again, the cursor kept on its line; false: it
    // is not open; bytes: it is a file's, in whatever encoding they are).
    virtual bool text_ready() = 0;
    virtual bool reread_only(u64 id, const std::string& text, bool bytes = false) = 0;
    // A tab whose file's bytes are its text: the encoding they are in found,
    // and the text as that (a notebook's cells are UTF-8 already).
    virtual void encoding_detect(Doc& d) = 0;

    // For files on other machines (appremote.cpp): the status bar's word on
    // the connections and the files on their way drawn anew; a file come from
    // there put in its tab in `split` as an opened file is (its line gone to,
    // its colours, its server, the session's place in it, the recent files,
    // the scripts told; fresh: a new file, not there yet); a folder there
    // opened to work in, the file tree shown; what was asked of a file there
    // and has no answer yet told that it cannot be had (a session's tab:
    // false, it goes quietly; why: "" not there); a file's text as it is on
    // disk there compared with the tab's; a file changed on disk under its own
    // changes (a notice, the next save asks).
    virtual void remote_news() = 0;
    virtual void file_came(Pane* split, Doc& d, bool fresh) = 0;
    virtual void folder_shown(const std::string& path) = 0;
    virtual bool session_dropped(u64 doc, const std::string& why) = 0;
    virtual void disk_compare_show(u64 doc, std::string_view disk) = 0;
    virtual void disk_reverted(u64 doc, std::string_view disk, i64 stamp) = 0;  // (a file's text there put in its tab: "Revert to disk")
    virtual void disk_changed_under(Doc& d) = 0;

    // Saves there and what waits for them: a save that found its file
    // changed there asked about (save over it, or compare), the tab then
    // closed (then_close) or quitting going on (then_quit) once it is
    // answered; what waited for saves going on once they are written, the
    // box that said so closed (quitting, `asked`: what is still not saved
    // asked about first; else the tab `doc` closed, its changes since asked
    // about); blit quitting at once; quitting that waited on the box called
    // off; a Save as that failed (the tab named `path` again, its language
    // server following); what a save here sets going, for a file written
    // there (`path`; its server told, git, the scripts' BufWritePost, the
    // run configurations and the project's files read again).
    virtual void save_conflict(u64 doc, bool then_close, bool then_quit) = 0;
    virtual void saves_done(bool quit, bool asked, u64 doc) = 0;
    virtual void quit_now() = 0;
    virtual void quit_called_off() = 0;
    // A text that could not be written to its file on another machine, its
    // tab closed since: put back in a tab of that file, changed and not
    // saved (stamp: the file's time as that tab had it), or held for the
    // review of recovered text if the file is not as it was. Quitting that
    // waited for the save is called off, and its box closed.
    virtual void unwritten_back(const std::string& path, std::string text, i64 stamp) = 0;
    // What of such a text's file could not be read (or is no file): the text in a new tab.
    virtual void unwritten_alone(const std::string& path) = 0;
    virtual void quit_stays() = 0;
    virtual void doc_named_back(Doc& d, const std::string& path) = 0;
    virtual void doc_written(Doc& d, const std::string& path) = 0;

    // ssh's question in the box: the one shown (0: none), the box's taken
    // down, one asked (hidden as it is typed if it is secret).
    virtual u64 question_shown() = 0;
    virtual void question_drop() = 0;
    virtual void question_ask(const RemoteAsk& a) = 0;

    // The box that saves opened at `typed` for a copy of `from` (here: on this
    // machine).
    virtual void ask_copy_to(const std::string& typed, const std::string& from, bool here) = 0;

    // The project's machine's listening ports watched.
    virtual void ports_watch() = 0;

    // A file of blit's own beside `recent` ("": this run keeps none). (Work on
    // a thread of its own: copy_thread.)
    virtual std::string kept_file(const char* name) = 0;

    // "Edit the folder as text" (appdired.hpp): `work` run on a thread of its
    // own, of the copies' kind (stopped and joined as blit goes); files
    // renamed on disk (each from, to) whose tabs go by their new names,
    // watched by them; the tab a file a workspace edit changes is open in
    // (null: none).
    virtual void copy_thread(std::function<void(std::stop_token)> work) = 0;
    virtual void files_renamed(const std::vector<std::pair<std::string, std::string>>& moved) = 0;
    virtual Doc* edit_doc(const std::string& path) = 0;

    // What is working in the background (each its words, and whether it can be
    // stopped from here).
    virtual std::vector<std::pair<std::string, bool>> jobs_working() = 0;

    // The folder worked in changed.
    virtual void set_workdir(const std::string& dir) = 0;

    // For living on a desktop (appdesktop.hpp): a document's text as a save
    // writes it (a notebook's JSON; in its file's encoding, false with why
    // where that cannot hold it); whether a save as root of the document in
    // front goes on now, its file as blit last knew it (over: written
    // whatever is there), or has been asked about; its local history told a save comes, and
    // one made as root (history, git, the language server, init.lua's
    // BufWritePost); a document saved to a path.
    virtual bool text_to_save(Doc& d, std::string* out, std::string* err) = 0;
    virtual bool sudo_goes_on(Doc& d, bool over) = 0;
    virtual void history_before_save(Doc& d, bool over) = 0;
    virtual void history_saved_over(Doc& d, std::string was, std::string now) = 0;  // (another machine's: HistoryFeature::saved_over)
    virtual void saved_as_root(Doc& d) = 0;
    // A save on another machine refused (why: what it said; over: it was to
    // be written whatever is there): saving as root offered. False: that was
    // not why, it was saved by itself, or a box is open.
    virtual bool save_denied(Doc& d, bool over, const std::string& why) = 0;
    virtual void save_named(const std::string& path, u64 doc) = 0;

    // The tab in front to a window of its own.
    virtual void window_new() = 0;

    // Changes to many files (FilesUndo): what it does to files on disk done,
    // all or none (*failed: those that could not be, and why; their open
    // tabs read again, moved files' tabs following them); the whole change
    // kept for "Undo the last change to files"; both of those and the open
    // files changed too, saved and kept (false: none was, c.why); file names
    // said ("a, b and c").
    virtual bool files_do(FileTx& tx, std::vector<std::string>* failed) = 0;
    virtual void files_undo_keep(FilesUndo undo) = 0;
    virtual bool files_apply(FilesChange& c) = 0;
    virtual std::string files_said(const std::vector<std::string>& names) = 0;

    // Messages starting so taken away; a folder trusted; blit's messages kept.
    virtual void unnotify_starting(const std::string& start) = 0;
    virtual void trust_folder(const std::string& root) = 0;
    // What trusting a folder lets run, all of it, for a box that asks.
    virtual std::string trust_lets(const std::string& root) = 0;
    virtual const std::vector<std::string>* messages_kept() = 0;

    // A local address on another machine reached here and opened.
    virtual void forward_browse(const std::string& host, u16 port, const std::string& url) = 0;
};

}  // namespace blit

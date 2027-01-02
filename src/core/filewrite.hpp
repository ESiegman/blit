#pragma once
// One file written for the user: what a save under a name somebody typed
// and a file blit makes have in common (writeaccess.hpp asks about it, on
// the main thread, and keeps it for "Undo the last change to files").
//
// In order: look() says what is there now; whoever writes it, having asked
// where it must, puts the text there with put(), or writes part() and has it
// put in place with put_part() (both may be on a worker); the change is then
// in `tx`, to be undone. A program of its own that writes the file where it
// is goes between hold() and held(). What is written over is the file as
// look() found it (safewrite.hpp's FileWant): one changed or made since is
// left as it is, and the write refused.
//
// What was there is never lost: small, it is kept as its text; large, it
// goes to the Trash, from where undoing takes it back (and the new file
// goes there in turn).
//
// Whether the file there is one blit wrote, and nobody has changed since, is
// told by its seal: a file with a line that says blit wrote it ("Written by
// blit from ...") has a sum of its text at that line's end.
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "filetx.hpp"
#include "safewrite.hpp"

namespace blit {

// Whose the file is that is there already (each less blit's than the one before).
enum class FileOrigin : u8 {
    kOurs,      // blit's, as blit wrote it
    kEdited,    // blit's, changed since
    kUnknown,   // nothing says
    kNotOurs,   // it has not the line blit's has
};

// A text with its sum in the line that says blit wrote it (as it is, where
// it has no such line), without it, and what a file's says of it. Line ends
// do not count: git may have made them others.
std::string file_sealed(std::string_view text);
std::string file_unsealed(std::string_view text);
FileOrigin file_seal_origin(std::string_view text);

// The question about files of those names (as they are said; one, or several
// written as one change, origin then the least blit's).
std::string file_taken_question(const std::vector<std::string>& names, FileOrigin origin);

struct FileWrite {
    static constexpr u64 kWhole = 4u << 20;  // kept as texts up to this, the old and the new
    enum Ask : u8 {
        kTaken,    // somebody typed the name: asked about whenever it is taken
        kChanged,  // blit chose it: asked about unless the file is as blit wrote it
    };

    FileWrite() = default;
    FileWrite(std::string to, std::string said, Ask when = kTaken) : path(std::move(to)), what(std::move(said)), ask(when) {}
    // One of a WriteAccess::write_files: a text blit makes, with its mark and sum.
    static FileWrite generated(std::string to, std::string made) {
        FileWrite w(std::move(to), {}, kChanged);
        w.text = std::move(made), w.sealed = true;
        return w;
    }

    std::string path;
    std::string what;  // for the list of changes to files: "the waves' CSV"
    Ask ask = kTaken;
    bool sealed = false;  // its text has the line, and gets its sum (WriteAccess::write_files)
    // For a file whose mark cannot have a sum (a PDF's): whether a text is one blit wrote.
    std::function<bool(std::string_view)> marked;
    std::string called;  // a thing of blit's own, as the question says it: The workspace "one" ("": a file, by its name)
    std::string text;    // (WriteAccess::write_files' alone)
    bool folder = false;  // (and its alone: a folder made for it goes too when it is undone)
    u64 tab = 0;         // the tab that is saved there, whose own changes are not in the way

    // What is there, as look() found it: 0 nothing, 1 a file, 2 a folder (or something else).
    int there = 0;
    u64 size = 0;
    FileWant want;
    // To the Trash, and where in it that is (this machine's is the editor's:
    // WriteAccess::write_ask sets it).
    std::function<bool(const std::string& path, std::string* into, std::string* why)> trash;
    FileTx tx;  // what was done, once it was

    // False, and why, when it cannot be told.
    bool look(std::string* why);
    // The text written there. False, and why: nothing is changed.
    bool put(std::string text, std::string* why);
    // A file beside it (same ending) for a writer that makes it a part at a
    // time, and that one put in its place; or dropped, the write given up.
    const std::string& part();
    bool put_part(std::string* why);
    void drop_part();
    // Around a writer that writes the file itself: what is there kept first,
    // and then what came of it (ok: it was written).
    bool hold(std::string* why);
    void held(bool ok);

private:
    std::string part_, aside_, before_;
    bool still(std::string* why) const;
};

}  // namespace blit

#pragma once
// A folder as text (appdired.cpp): its entries a line each, folders first
// and ending in "/". The text edited and saved, what changed is done: a
// line whose name changed where it stands, a rename (a name with a "/" in
// it, a move into that folder, made if it is not there); a line gone, to the
// Trash; a new line, a new file (or a folder, ending in "/").
#include <string>
#include <vector>

#include "common.hpp"
#include "editor.hpp"
#include "filetx.hpp"
#include "fsio.hpp"

namespace blit {

struct DirOp {
    enum Kind : u8 { kRename, kCreate, kTrash };
    Kind kind = kCreate;
    std::string from, to;  // names in the folder ("sub/" for a folder); from: kRename's and kTrash's, to: kRename's and kCreate's
    bool operator==(const DirOp&) const = default;
};

// The folder's entries as its text: folders first, each ending in "/",
// then files, each sorted by name as fs_list has them; a line each.
std::string dired_text(const std::vector<FsEntry>& entries);

// An entry as it was listed, and the line of the text it is on now (kDirGone:
// its line deleted).
struct DirLine {
    std::string name;
    u64 line = 0;
};
constexpr u64 kDirGone = ~0ull;

// What the text `now` asks of the folder whose entries were `was`, in the
// order they are to be done (trashed first, then renamed, then made): an
// entry's line with another name, a rename; its line gone (or emptied), to
// the Trash, unless its name is on a line of its own again (put back, or
// moved: nothing done); a line that is no entry's, made. False, and why, when
// it cannot be done as asked: a name twice, a name that is not one (".", "..",
// from the root), two entries' lines made one, a file made a folder by a
// rename, a name taken, names that change places.
bool dired_plan(const std::vector<DirLine>& was, const std::string& now, std::vector<DirOp>* ops, std::string* why);

// Each listed entry's line, kept through the edits of the tab's text (undone
// ones too): which line it is on now, or that it went.
class DirMarks final : public EditListener {
public:
    // The text just read into `ed`: a mark on each of its lines, kept from now on.
    void take(Editor* ed, const std::string& text);
    void let_go();  // (the tab going: no longer kept)
    std::vector<DirLine> where() const;

    void before_edit(u64 off, u64 remove_len) override;
    void on_edit(const TextEdit& e) override;

private:
    struct Mark {
        std::string name;
        u64 at = 0;  // an offset in its line
        bool gone = false;
    };
    Editor* ed_ = nullptr;
    std::vector<Mark> marks_;
};

// All of them as one change to files (filetx.hpp), in their order: each
// rename a move, each new line a file (or folder) made, each line gone a
// step to the Trash. Done all or none (filetx_trash_last puts the Trash's
// last), and taken back as one but for what went to the Trash.
FileTx dired_tx(const std::string& dir, const std::vector<DirOp>& ops);

// The files as the folder's edit does them: here, or another machine's
// through its agent, with the system's Trash (that machine's, there).
class DirDisk final : public FileDisk {
public:
    bool trash(const std::string& path, std::string* into, std::string* why) override;
};

// How it is said in the question asked before they are done: "Rename a.txt to b.txt".
std::string dired_said(const DirOp& op);

}  // namespace blit

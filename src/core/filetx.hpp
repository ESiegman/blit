#pragma once
// A change to many files as one transaction: its steps (a file's text
// changed, a file or folder moved, one made, one deleted, one sent to the
// Trash) done in order, all of them or none (a step that fails has those
// done before it put back, the last first), and taken back or done again
// as a whole, each step first checked to be as it was left (a file changed
// since stops it, and nothing is changed). Kept as bytes, so that blit's
// state (statedb.hpp) can keep it through a restart. What the steps are
// done to is a TxDisk: the files here and on other machines (FileDisk), or
// the tests' own.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct FileStep {
    enum Kind : u8 {
        kText,     // path's text from `before` to `after`
        kMove,     // path moved to `to` (a file or a folder)
        kMake,     // path made, a file with `after` in it
        kMakeDir,  // path made, a folder
        kDelete,   // path, a file with `before` in it, deleted (made again when taken back)
        kTrash,    // path sent to the Trash, last of all; `to`: where in it (once done), from where it is taken back (if not known, it is not)
        kCopy,     // path copied to `to` (a file or a folder and all under it); taken back, the copy goes to the Trash
    };
    Kind kind = kText;
    std::string path, to, before, after;
    bool operator==(const FileStep&) const = default;
};

struct FileTx {
    std::string what;  // ("the replace in files", "the rename")
    i64 when = 0;      // (seconds since 1970)
    std::vector<FileStep> steps;
    bool empty() const { return steps.empty(); }
    u64 bytes() const;  // (its texts' sizes: what keeping it costs)
};

// What the steps are done to. Each call says why when it fails.
class TxDisk {
public:
    virtual ~TxDisk() = default;
    virtual int kind(const std::string& path) = 0;  // 0 nothing there, 1 a file, 2 a folder
    // Whether two names are one file, on a disk that does not tell case
    // apart: "readme.md" moved to "README.md" has nothing in its way.
    virtual bool same(const std::string& from, const std::string& to) {
        (void)from, (void)to;
        return false;
    }
    virtual bool read(const std::string& path, std::string* text, std::string* why) = 0;
    virtual bool write(const std::string& path, const std::string& text, std::string* why) = 0;
    virtual bool move(const std::string& from, const std::string& to, std::string* why) = 0;
    // (A file, or a folder and all under it; `to` is free.)
    virtual bool copy(const std::string& from, const std::string& to, std::string* why) {
        (void)from, (void)to;
        return *why = "cannot be copied here", false;
    }
    virtual bool make_dir(const std::string& path, std::string* why) = 0;
    virtual bool remove(const std::string& path, std::string* why) = 0;  // (a file, or an empty folder)
    // (*into: where in the Trash it went, if that is known: else it is not
    // taken back, and stays in the Trash.)
    virtual bool trash(const std::string& path, std::string* into, std::string* why) {
        (void)path, (void)into;
        return *why = "there is no Trash here", false;
    }
    // What trash sent to the Trash, at `into` in it, moved back to `path`
    // (which must be free), and the Trash's note of it (a desktop's
    // info/NAME.trashinfo) let go. (By default: move, then remove the note.)
    virtual bool untrash(const std::string& into, const std::string& path, std::string* why);
    // (May it be written? Asked of each text first, so that a read-only file
    // stops it before anything is changed.)
    virtual bool writable(const std::string& path, std::string* why) {
        (void)path, (void)why;
        return true;
    }
};

// The files themselves: here, and on other machines through blit's agent
// (fsio.hpp, remote.hpp). The Trash of another machine (its agent's) but
// not this one's (trash here: the editor's, tree.hpp).
class FileDisk : public TxDisk {
public:
    int kind(const std::string& path) override;
    bool same(const std::string& from, const std::string& to) override;
    bool read(const std::string& path, std::string* text, std::string* why) override;
    bool write(const std::string& path, const std::string& text, std::string* why) override;
    bool move(const std::string& from, const std::string& to, std::string* why) override;
    bool copy(const std::string& from, const std::string& to, std::string* why) override;
    bool make_dir(const std::string& path, std::string* why) override;
    bool remove(const std::string& path, std::string* why) override;
    bool writable(const std::string& path, std::string* why) override;
    bool trash(const std::string& path, std::string* into, std::string* why) override;
    bool untrash(const std::string& into, const std::string& path, std::string* why) override;
};

enum class TxWay : u8 { kDo, kUndo, kRedo };

// The steps done (kDo: the first time, kRedo: again, each checked to be as
// it was before; kUndo: taken back, the last first, each checked to be as
// it was left). All or none: when one cannot be, those done are put back,
// and *failed says which and why ("main.cpp (changed since)"). A step to
// the Trash is done last (kDo, kRedo), and where it went kept in its `to`;
// undone first, moved back from there (its desktop note of where it came
// from let go). One whose place in the Trash is not known (sent there by
// an older agent on another machine) stays there: not taken back, nor done
// again.
bool filetx_run(FileTx& tx, TxWay way, TxDisk& disk, std::vector<std::string>* failed);
inline bool filetx_run(const FileTx& tx, TxWay way, TxDisk& disk, std::vector<std::string>* failed) {
    FileTx t = tx;
    return filetx_run(t, way, disk, failed);
}

// Whether each step is as it should be for `way` (texts as they were, a
// move's source there and its place free...), as far as can be told
// before any is done: those that are not, and why.
bool filetx_check(const FileTx& tx, TxWay way, TxDisk& disk, std::vector<std::string>* failed);

// The steps reordered so that those to the Trash come last (they cannot be
// put back if a later one fails): one whose name a later step needs (moved
// to, made, or a folder above one) is first moved aside, next to itself,
// and that is sent to the Trash at the end. The rest keep their order.
FileTx filetx_trash_last(const FileTx& tx);

// Kept as bytes, and read back (false: not one).
std::string filetx_encode(const FileTx& tx);
bool filetx_decode(std::string_view bytes, FileTx* tx);

// How it is said: "the rename: 3 files changed, 1 moved".
std::string filetx_said(const FileTx& tx);

}  // namespace blit

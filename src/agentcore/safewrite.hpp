#pragma once
// A file written safely: every save of a file on this machine (Buffer's,
// fs_write's, the settings screen's init.lua, blit's agent's on another
// machine) goes through here.
//
// The text goes into a new file beside it, made under a name no other file
// can have taken (O_EXCL, never through a link: O_NOFOLLOW, a random part in
// its name) and that only its owner can read (0600) until it has the
// original's owner, attributes and mode, which it is given before any text
// is in it. Its data is put on disk (fsync) before it takes the original's
// place (rename), and the folder's entry after. So a crash or a full disk
// never leaves half a file, nobody else reads the text as it is written, and
// nobody can plant a link that makes the save write somewhere else.
//
// It is written where it is instead (which cannot be all or nothing) where
// putting a new file in its place would lose something: a file with more
// than one name (a hard link: the others would keep the old text), one
// owned by another user or group that the new file could not be given (a
// shared file), one whose folder cannot be written in but which itself can,
// and one that is not a plain file (a FIFO, a device).
//
// A link is written through, to the file it names (made, if it is not
// there yet), and stays a link. A read-only file (file_read_only) is
// refused (kReadOnly) unless kForce is given: then it is written, keeping
// its mode.
//
// A save that knows the file it goes over says so (FileWant): looked at as
// the writing begins and again just before the new text takes its place, and
// one that has changed, has gone, is there where none was to be, was made
// read-only, or cannot be looked at any more is left as it is, the save
// refused with which of them it was. A file where none was to be is made
// without ever taking the place of another (but where the file system has no
// hard links, and on Windows). What is left is the moment between the last
// look and the rename: a file system has no "rename if it is still that
// file". A change is seen by the file's time, so one that keeps the time
// (made before the writing began, or within the clock's step) is not.
#include <cstdint>
#include <string>
#include <string_view>

namespace blit {

// What a save takes to be there: anything (whatever it is, it is written
// over), the file as it was at `modified` (its change time, ns: mtime_ns), or
// nothing.
struct FileWant {
    enum Kind : std::uint8_t { kAny = 0, kVersion = 1, kNone = 2 };
    Kind kind = kAny;
    std::int64_t modified = 0;
};

class SafeWrite {
public:
    // (The last three: what is there is not what was wanted. Sent by blit's
    // agent as they are: protocol.hpp.)
    enum : int { kOpen = 0, kReadOnly = 1, kFailed = 2, kChanged = 3, kGone = 4, kExists = 5 };
    enum : unsigned { kForce = 1 };

    SafeWrite() = default;
    ~SafeWrite();
    SafeWrite(const SafeWrite&) = delete;
    SafeWrite& operator=(const SafeWrite&) = delete;

    // Ready to write path: kOpen, or why not (nothing done): kFailed has its why().
    int begin(std::string_view path, unsigned flags = 0, FileWant want = {});
    // Whether it is written where it is (begin() said so): a caller whose
    // text may be the very file's pages makes it its own first.
    bool in_place() const { return in_place_; }
    // The file written: the one a link names.
    const std::string& path() const { return path_; }
    // More of its text (false once a write has failed; the rest is dropped).
    bool add(std::string_view data);
    // Written: on disk, in its place. False with why() if not (the
    // original is then as it was, except where it is written in place).
    bool commit();
    // How it went, as begin's answer (commit's false too: which it was).
    int how() const { return how_; }
    // The change time of the file commit() wrote; of the one found there, for
    // kChanged and kExists.
    std::int64_t modified() const { return modified_; }
    // Given up: the new file taken away, the original as it was.
    void abort();
    // Why it failed: the system's words ("Permission denied"), or "it is
    // read-only".
    const std::string& why() const { return why_; }

private:
    bool flush();
    bool put(std::string_view data);  // (written now, past what is gathered in buf_)
    bool fail();
    int refuse(int how, const char* why);
    int look(bool again);
    bool take_place();
    std::string asked_, path_, tmp_, why_, buf_;  // (asked_: the name as it was given, a link's too)
    FileWant want_;
    struct {
        unsigned long long dev = 0, ino = 0;
        long long size = 0;
    } was_;  // (what look() found as the writing began)
    std::int64_t modified_ = 0;
    unsigned flags_ = 0;
    int fd_ = -1, how_ = kOpen;
    bool in_place_ = false, plain_ = true, failed_ = false;
    unsigned long long written_ = 0;
};

// The whole text at once: kOpen (written), kReadOnly or kFailed, with why
// in *err.
int safe_write(std::string_view path, std::string_view data, std::string* err, unsigned flags = 0);

// Whether a file here was made read-only: no write permission for anyone
// (so for root too, as Vim has it), or none for its owner when that is this
// user. False for one that is not there. (Another user's file this one
// cannot write is not: saving it fails, and saving as root is offered.)
bool file_read_only(std::string_view path);

// Whether this user can write a read-only file anyway (kForce): its folder
// can be written in, so a new file can take its place, or the file itself
// can be (root). False where only root could (a read-only file in /etc):
// saving it as root is what is offered then.
bool read_only_writable(std::string_view path);

}  // namespace blit

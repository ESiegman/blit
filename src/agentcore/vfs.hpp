#pragma once
// Files and folders on this machine, as blit and its agent both work on
// them (one of each, for both): a file read whole or in part with its
// change time, folders made, a path's folder, the freedesktop trash, and
// what a folder polled is seen to hold (a file system inotify does not
// hear another machine's changes on). Plain POSIX: the agent is built with
// it too.
#include <sys/stat.h>
#include <sys/types.h>

#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

// A file's change time, in nanoseconds.
i64 mtime_ns(const struct stat& st);

// How a read went (as the agent's kRead tells it, protocol.hpp).
enum : u8 {
    kReadOk = 0,
    kReadNone = 1,     // nothing there
    kReadNotFile = 2,  // not a file (or, with text_only, not text)
    kReadTooBig = 3,   // larger than was asked for
    kReadFailed = 4,   // it could not be read
};

// A file whole into `out` (no more than `most` bytes), and its change time
// into `modified`. With text_only, a file with a zero byte in its first 8 KB
// is not read further (kReadNotFile).
u8 read_whole(const std::string& path, u64 most, std::string* out, i64* modified, bool text_only = false);
// A part of a file into `out`: from offset, no more than length bytes (none
// past its end); its whole size and change time. More than `most` bytes
// to read: kReadTooBig, and nothing read.
u8 read_part(const std::string& path, u64 offset, u64 length, std::string* out, u64* size, i64* modified, u64 most = ~0ull);

// A folder made, with `mode` (with `parents`, those it is in too, with
// `parent_mode`, and one already there will do): 0, or errno's reason.
// (The modes as mkdir has them: less the umask.)
int make_dirs(const std::string& path, bool parents, mode_t mode = 0755, mode_t parent_mode = 0755);
// A path's folder: "/" for one at the top, "." for a bare name.
std::string dir_of(const std::string& path);

// A file system whose changes inotify does not hear when another machine
// makes them (it hears only this one's): network ones, and FUSE's (sshfs,
// rclone, gvfs), whose server may be anywhere. Linux's, by statfs's
// f_type; false elsewhere.
bool network_fs(const std::string& dir);
// What a folder holds, as one number: each entry's name, kind, size and
// time (a file in it written changes it, as a name made or taken away
// does); a file's own; 0 for none there. (For folders polled.)
u64 fs_signature(const std::string& path, bool file);

// A path as a URL writes it (a .trashinfo's Path=): every byte but
// letters, digits, "-._~" and "/" as %XX.
std::string url_escaped(std::string_view path);
// A trash: the things themselves in `files`, a note of where each came
// from in `info` (freedesktop's files/ and info/); with no `info`, no
// notes (a Mac's ~/.Trash, the tests' folder).
struct TrashBin {
    std::string files, info;
};
// `path` moved into a trash (its folders made if need be) under a name not
// taken there ("notes.txt", "notes 2.txt"...; `plain`: the whole name is
// the stem, a folder's), with a note that it came from `noted`: 0, or
// errno's reason it could not be moved (EXDEV: another file system).
// `into`: where in the trash it went (what trash_take_back moves it from).
int trash_into(const TrashBin& bin, const std::string& path, const std::string& noted, bool plain = false, std::string* into = nullptr);
// `path` (whole) moved into the user's freedesktop trash
// ($XDG_DATA_HOME/Trash, else ~/.local/share/Trash), as file managers do;
// what is on another file system than that goes into that one's own trash,
// .Trash-UID at its top (with its path from the top noted, as the spec
// has it), whose path and reason are put in `volume` and `volume_why` when
// that was tried and failed too. 0, or errno's reason; `into`, where it went.
// (The other file system's own trash is used only if it, and its files/ and
// info/, are folders of this user's: its top may be one everyone writes in.)
int trash_freedesktop(const std::string& path, bool plain, std::string* volume = nullptr, int* volume_why = nullptr, std::string* into = nullptr);
// The same on a Mac: into `home`'s .Trash, which the Finder shows (one that
// macOS keeps from this program: the freedesktop one), or, from another
// volume, into that one's own as above.
int trash_mac(const std::string& home, const std::string& path, bool plain, std::string* volume = nullptr, int* volume_why = nullptr, std::string* into = nullptr);
// The second of those: `path` moved into the trash at `top`, the top of the
// file system it is on (*volume: that trash's folder).
int trash_on_volume(const std::string& top, const std::string& path, bool plain, std::string* volume = nullptr, std::string* into = nullptr);
// What a trash holds at `into` (as trash_into said) moved back to `path`,
// which must be free (EEXIST), and the trash's note of it (info/NAME.trashinfo
// beside files/NAME), if it has one, let go. 0, or errno's reason.
int trash_take_back(const std::string& into, const std::string& path);

}  // namespace blit

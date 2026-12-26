#pragma once
// Archives read as folders (the Files tab, a CI run's artefacts): zip and
// what is a zip under another name (.whl, .jar, a CMSIS .pack), tar, and a
// tar packed by gzip (.tar.gz, .tgz) or zstd (.tar.zst). What each holds,
// listed; one file of it, or all of it, taken out. Nothing here knows about
// windows or other machines: an archive is its bytes.
#include <functional>
#include <set>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

// Whether a file's name is one of those (by its ending, any case).
bool is_archive_name(std::string_view name);

struct ArchiveEntry {
    std::string path;  // inside the archive, '/' between folders, no '/' at either end
    bool dir = false;
    u64 size = 0;      // its bytes, taken out
    // (where it is: a zip's local header, or a tar's data, in the bytes it was read from)
    u64 at = 0, packed = 0;
    u16 method = 0;    // a zip's: 0 stored, 8 deflated
    std::string link;  // (a filesystem's: what a symbolic link leads to; it is listed, not taken out)
};

struct Archive {
    std::string kind;  // "zip", "tar", "tar.gz", "tar.zst"
    // Every file and folder (a folder a file is in is listed even when the
    // archive names only the file), in the order the archive has them.
    std::vector<ArchiveEntry> entries;
    // The bytes the entries are in: the zip's own, or the tar's (unpacked).
    std::string bytes;
    // A filesystem's or an image's (nest.hpp): how a file of it is taken out
    // ({}: from `bytes`, as above).
    std::function<bool(const ArchiveEntry& e, std::string* out, std::string* why)> take;
};

// The archive in `bytes` (the file's), read: false, and why, if it is not
// one of those or is damaged. A packed tar is unpacked here (to at most
// `most` bytes).
bool archive_read(std::string bytes, std::string_view name, Archive* out, std::string* why, u64 most = 1ull << 30);

// What is directly in a folder of it ("": its top), each once: folders
// first, then files, each by name.
std::vector<const ArchiveEntry*> archive_folder(const Archive& a, std::string_view folder);

// One file of it, taken out.
bool archive_take(const Archive& a, const ArchiveEntry& e, std::string* out, std::string* why);

// The part of it at `under` ("": all of it; a folder: that folder and all
// in it; a file: that file), each entry with where it lands, from the folder
// it is taken out to (the folder or file itself at the top of it), but what
// would land outside that ("../", a drive's name: "C:/x"), whose files' names
// go into *left_out.
std::vector<std::pair<const ArchiveEntry*, std::string>> archive_part(const Archive& a, std::string_view under, std::vector<std::string>* left_out = nullptr);
// Those, as a message says them ("2 files left out, ..."); "" where there are none.
std::string archive_left_out(const Archive& a, std::string_view under);

// Files (each its path and its bytes) packed as a .tar.gz any tar unpacks:
// no owner, no time of theirs, names of any length ("" and why: zlib failed).
std::string archive_pack(const std::vector<std::pair<std::string, std::string>>& files, std::string* why);

// The same packed as a .zip, in the order given (deflated where that is
// smaller, the names UTF-8, no times: the same files are the same bytes).
std::string archive_zip(const std::vector<std::pair<std::string, std::string>>& files, std::string* why);

// Whether that part is no more than blit writes out (by what the archive
// says each file is, which archive_take holds it to): asked before any of
// it is written.
bool archive_fits(const Archive& a, std::string_view under, std::string* why);

// The files of that part which are in the folder already (here, or on another
// machine): to ask about before they are written over.
std::vector<std::string> archive_clashes(const Archive& a, std::string_view under, const std::string& dir);
// What to ask then, and the two answers.
struct ArchiveAsk {
    std::string question, keep, replace;
};
ArchiveAsk archive_ask(const std::vector<std::string>& there, const std::string& dir);
// A folder's name nothing has yet: "x", or "x 2", "x 3".
std::string archive_folder_free(const std::string& folder);

// That part written under `dir` (made where it is not), but what is in
// `leave` (where each lands, as archive_part has it); a file already there is
// written over. The files written count up in *n. Asked to stop, it ends
// before the next file (false, *why "stopped").
bool archive_extract(const Archive& a, std::string_view under, const std::string& dir, u32* n, std::string* why, const std::set<std::string>& leave = {}, std::stop_token stop = {});

}  // namespace blit

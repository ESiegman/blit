#pragma once
// Trees that are no folder on any disk, browsed as another machine's are: a
// commit's files (git://) and what is inside a firmware image (fw://).
//
// An address names one: "git://REV@REPOSITORY/path/in/it" and
// "fw://IMAGE/path/in/it", with REPOSITORY and IMAGE whole paths written as
// one part of the address ('/' as %2F), so that a file's path in the tree is
// what follows the first slash, as after a machine's name. They may be on
// another machine, or an image a file of another such tree. is_remote() is
// true of an address, and Remote answers for it (stat, read, list, walk,
// grep) from the TreeHost here in place of a connection; everything that
// would change it, or run a program in it, is refused there. So whatever
// works on another machine's files works on these.
//
// Which TreeHost serves an address is asked of set_tree_maker's function
// (src/editor/gittree.*, fwtree.*); a new kind of tree is a scheme here, a
// TreeHost there.
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct FileIndex;
struct FindHit;
struct FinderOptions;
struct RemoteEntry;
struct RemoteStat;

// ---------------------------------------------------------------- addresses

// Whether a path is such an address; whether a Remote's host is ("git://REV@..." with no path).
bool tree_address(std::string_view path);
// One whose repository or image is on this machine: what is asked of it waits for no network.
bool tree_here(std::string_view path);

struct TreeAddress {
    std::string scheme;  // "git", "fw"
    std::string rev;     // a git one's: a hash, or any revision git knows
    std::string of;      // the repository, or the image (whole)
    std::string path;    // in the tree, from its "/"
};
bool tree_address_read(std::string_view address, TreeAddress* out);
std::string git_address(std::string_view repo, std::string_view rev, std::string_view path = "/");
std::string fw_address(std::string_view image, std::string_view path = "/");
// One as a person types it, made whole: "fw:///home/me/router.bin/etc" (or
// from the current folder, "fw://router.bin"), "git:///home/me/blit@v1.2/src",
// "git://v1.2/src" (the repository the current folder is in). One that is
// whole already, or names nothing there is, as it is. Looks at the disk.
std::string tree_address_whole(const std::string& typed);
// Its tree as a person reads it: "blit at 1a2b3c4d5e", "router.bin"; and a
// path in it: "blit at 1a2b3c4d5e/src/app.cpp". (Any other path as it is.)
std::string tree_label(std::string_view address);
std::string tree_shown(std::string_view path);

// ---------------------------------------------------------------- a tree

class TreeHost {
public:
    enum Kind : u8 { kFile, kFolder, kLink };
    struct Entry {
        std::string path;  // from the top, no slash at either end
        Kind kind = kFile;
        u32 top = 0;       // a link's: how much of its path is the top that "/" in it means
        u64 id = 0;        // the source's own number for it
        std::string link;  // a link's: where it leads
    };

    virtual ~TreeHost() = default;
    // Everything in it read (a worker's call): false, and why not.
    virtual bool open(std::stop_token stop, std::string* why) = 0;
    // What it was read from has changed since: it is to be opened again.
    virtual bool stale() { return false; }

    // As Remote's calls of these names, the paths from "/". Any thread's,
    // several at once, once it is open.
    bool stat(const std::string& path, RemoteStat* out);
    int read(const std::string& path, u64 offset, u64 length, u64 most, std::string* out, std::stop_token stop);
    bool list(const std::string& path, std::vector<RemoteEntry>* out) const;
    std::string realpath(const std::string& path) const;
    // The files under a folder that the options let in, into *ix (its root
    // is the caller's): the number each has in entries(), for grep.
    bool walk(const std::string& root, const FinderOptions& o, FileIndex* ix, std::vector<u32>* files) const;
    // The lines of those files with every word typed on them (too_big: how
    // many were passed over as larger than most_bytes).
    void grep(const std::vector<u32>& files, const std::vector<u32>* only, const std::string& typed, u64 most_bytes, u32 most_lines, bool no_generated, std::vector<FindHit>* hits,
              std::vector<u32>* hit_files, bool* capped, u64* too_big, const std::function<bool()>& stopped);

    // Every entry, a folder before what is in it.
    const std::vector<Entry>& entries() const { return entries_; }
    // The files under a folder, links as links (a comparison's).
    std::vector<const Entry*> under(const std::string& folder) const;
    // Many files' bytes, each given to `got` as it is read (null: it could
    // not be, or has more than `most` bytes); false from it stops.
    using Got = std::function<bool(const Entry& e, const std::string* bytes)>;
    virtual void take_all(const std::vector<const Entry*>& files, u64 most, const Got& got, std::stop_token stop);
    // What tells a file's contents from another's without reading either (a
    // blob's hash; "": nothing does), and what the files of a folder on a
    // disk would have, by their paths from it ({}: that cannot be told).
    virtual std::string mark(const Entry&) const { return {}; }
    virtual std::vector<std::string> marks_of(const std::string& folder, const std::vector<std::string>& files, std::stop_token stop) const {
        return (void)folder, (void)files, (void)stop, std::vector<std::string>();
    }

protected:
    virtual bool take(const Entry& e, std::string* out, std::string* why, std::stop_token stop) = 0;
    virtual u64 size(const Entry& e) = 0;
    // Of files, those that may have all these words on a line, any case
    // (for a source that can tell sooner than by reading them all).
    virtual std::vector<const Entry*> with_words(std::vector<const Entry*> files, const std::vector<std::string>& words, std::stop_token stop) {
        return (void)words, (void)stop, files;
    }
    // What open() fills in, in any order; ready() puts it in order, and adds the folders nothing named.
    void ready();
    std::vector<Entry> entries_;
    i64 modified_ns_ = 0;  // every file's time

private:
    const Entry* find(std::string_view path, int* links = nullptr) const;  // (links on the way followed)
    std::pair<size_t, size_t> range(std::string_view folder) const;  // what is under it ("": all)
    const Entry* exact(std::string_view path) const;
};

// Who serves a host: null, for a scheme nobody does.
void set_tree_maker(std::function<std::shared_ptr<TreeHost>(const TreeAddress& a)> make);
std::shared_ptr<TreeHost> make_tree(const std::string& host);

}  // namespace blit

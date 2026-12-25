#pragma once
// Which files were made, changed or taken away, from the folders a watcher
// (watch.hpp) says something changed in: each folder's entries as last
// seen, compared with what is there now. For the language servers that ask
// to hear of files changing (workspace/didChangeWatchedFiles). Another
// machine's folders ("ssh://host/..."), through its agent (kSnapshot).
#include <map>
#include <set>
#include <stop_token>
#include <string>
#include <vector>

#include "common.hpp"

namespace blit {

struct FileChange {
    enum Type : u8 { kCreated = 1, kChanged = 2, kDeleted = 3 };  // (the protocol's numbers)
    std::string path;
    Type type = kChanged;
    bool dir = false;  // (a folder: told only by snapshots that tell them)
};

class FileSnapshots {
public:
    // folders: tells of folders made and taken away too, not only files.
    explicit FileSnapshots(bool folders = false) : tell_dirs_(folders) {}
    // Every folder under root seen as it is now (not .git's, nor folders
    // named in `skip`), at most `most` entries in all: what is made there
    // later is looked into under the same limits.
    void seed(const std::string& root, const std::vector<std::string>& skip, size_t most, std::stop_token stop = {});
    // What changed in these folders since they were last seen. A folder
    // made is looked into (its files made); one taken away, its files as
    // last seen taken away. A folder not seen before tells only the files
    // in it changed since the snapshots began. The file a save of blit's is
    // written in until it takes the original's place (safewrite.hpp) is not told of.
    // A folder that cannot be read now, though nothing says it is gone (its
    // machine cannot be reached, a disk fails), is not taken for one taken
    // away: it stays as last seen, and is looked at again at the next look
    // (missed: there are such, so a look is wanted before anything is heard).
    std::vector<FileChange> look(const std::vector<std::string>& dirs);
    // This folder seen with nothing in it (it was just made): what is there
    // at the next look was made since. The limits are seed's.
    void seen_empty(const std::string& dir, const std::vector<std::string>& skip, size_t most);
    bool missed() const { return !missed_.empty(); }
    size_t folders() const { return dirs_.size(); }
    // The folders seen under `dir` (with it), for a watcher that lost track there.
    std::vector<std::string> under(const std::string& dir) const;

private:
    struct Stamp {
        i64 mtime = 0, size = 0;
        bool dir = false;
    };
    using Entries = std::map<std::string, Stamp>;
    struct Root {  // (a folder seeded)
        std::vector<std::string> skip;
        size_t most = 0, entries = 0;  // (entries: those of its folders in dirs_)
    };
    // (kShut: it is there, and this user may not read it, which trying again does not change.)
    enum Read : u8 { kRead, kGone, kShut, kMissed };
    static Read read(const std::string& dir, Entries* out);
    static bool read_there(const std::string& dir, bool deep, const std::vector<std::string>& skip, size_t most, std::map<std::string, Entries>* out);
    void look_one(const std::string& dir, std::vector<FileChange>* out, int depth);
    void look_into(const std::string& dir, std::vector<FileChange>* out, int depth);
    void gone(const std::string& dir, std::vector<FileChange>* out);
    Root* root_of(const std::string& dir);
    void keep(const std::string& dir, Entries e);
    std::map<std::string, Entries> dirs_;
    std::map<std::string, Root> roots_;
    std::set<std::string> missed_;
    bool tell_dirs_ = false;
    i64 since_ = 0;  // (ns: when the first was seen)
};

}  // namespace blit

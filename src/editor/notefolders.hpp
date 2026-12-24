#pragma once
// Several folders of notes open at once: the first (notes.folder's, or the
// Notes window's own) and those opened beside it, each with a name and what
// it is allowed. A note is known by its place: its path from its folder,
// with the folder's name before it where that is not the first
// ("math/Groups.md", "Papers:math/Groups.md"). A note names one of another
// folder the same way, [[Papers:Groups]]; [[Groups]] is always one of its
// own folder. A folder that may not link out sees none of the others: its
// notes' links, embeds and completions stop at it, whatever they say. Pure
// but for note_folders_made, which asks where a folder really is: the list
// is kept by appnotes.cpp, the links read by notelinks.hpp.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct NoteFolder {
    std::string path;    // whole
    std::string name;    // what a link to a note in it says before the ':'
    bool runs = false;   // its notes may have programs run for them: their cells, and their cells' tools
    bool links = false;  // its notes may link to the other folders' notes, and show them
    bool beside = false; // opened beside the first (else only what it is allowed is kept: a folder with a window of its own)
    std::string real = {};  // with every link in it followed ("": it is not known)
};

class NoteFolders {
public:
    NoteFolders() = default;
    NoteFolders(std::string path);  // one, by itself (it may do both)
    NoteFolders(const char* path) : NoteFolders(std::string(path)) {}
    explicit NoteFolders(std::vector<NoteFolder> all) : all_(std::move(all)) {}

    const std::vector<NoteFolder>& all() const { return all_; }
    size_t size() const { return all_.size(); }
    const std::string& path() const;  // the first's

    // The folder a place is in; what its places start with ("", "Papers:");
    // the place without that.
    size_t of(std::string_view place) const;
    std::string key(size_t folder) const { return folder && folder < all_.size() ? all_[folder].name + ":" : std::string(); }
    std::string_view inner(std::string_view place) const { return place.substr(key(of(place)).size()); }
    // A place's file, its whole path; and a file's place, "" for one in none of them.
    std::string whole(std::string_view place) const;
    std::string place(std::string_view path) const;
    // The place as a note of the folder `in` is in names it: without the
    // folder's name in that folder, with it in any other.
    std::string from(std::string_view place, std::string_view in) const;
    // And as the user is shown it, without .md: with its folder's name wherever there are several.
    std::string shown(std::string_view place) const;
    // The same by its title alone, not its whole path: "Groups", "Papers:Groups".
    std::string titled(std::string_view place) const;

    // Whether the notes of one may link to those of another, and show them.
    bool sees(size_t from, size_t to) const { return from == to || (from < all_.size() && all_[from].links); }
    // The same folders, each of which may.
    NoteFolders all_linked() const;

    // A [[link]]'s target taken apart, from a note in `in`: the folder it
    // names (its own, where it names none), and the note in that.
    struct Target {
        size_t folder = 0;
        std::string_view rest;
        bool named = false;
    };
    Target target(std::string_view target, std::string_view in) const;

    bool operator==(const NoteFolders& o) const;

private:
    std::vector<NoteFolder> all_;
};

// The list as it is kept: a line for each folder, its path, its name and
// what it is allowed, with tabs between them.
std::vector<NoteFolder> note_folders_read(std::string_view text);
std::string note_folders_text(const std::vector<NoteFolder>& all);

// What a new folder is called: its own name, less what a link cannot say,
// and another where one of `others` has that.
std::string note_folder_name(std::string_view path, const std::vector<NoteFolder>& others);
// Why a folder cannot be called that ("": it can).
std::string note_folder_name_wrong(std::string_view name, const std::vector<NoteFolder>& others);

// The folders open: `first`, and (`alone`: nothing more) those kept that are
// opened beside it and are there. `main`: the first is notes.folder's, which
// may do both until it is said not to; any other may do neither until it is
// said to.
NoteFolders note_folders_made(const std::string& first, bool main, bool alone, const std::vector<NoteFolder>& kept);

}  // namespace blit

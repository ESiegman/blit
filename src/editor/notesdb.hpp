#pragma once
// Every note of the notes folder in one SQLite index (over statedb.hpp and
// notemd.hpp): each note's text for searching by words (FTS5's), its
// links, tags, tasks and names. It is a copy of what the files say, kept
// in blit's cache: a file is read again only when its size or time has
// changed, one gone is taken out, and an index lost or damaged is made
// again from the files. Everything here waits for the disk, so it is for
// worker threads: notesindex.hpp runs it, hears of changes and answers the
// window.
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "common.hpp"
#include "notecards.hpp"
#include "notemd.hpp"

namespace blit {

class NoteNames;
struct CodeNotePlace;
struct NoteHere;
struct NotePlace;
class StateDb;
struct NoteTagAt;

// What is typed to find notes, taken apart: words (each anywhere in the
// note, the last as the start of one, as it is being typed; "in quotes": as
// they stand), tag:NAME (the tag or one nested in it), path:TEXT (in the
// note's path from the notes folder, in either case) and folder:TEXT (in the
// name of the notes folder it is in, where several are open), all of which a
// note must have.
struct NotesQuery {
    std::string words;               // as FTS5 reads it, "" none
    std::vector<std::string> tags;   // in small letters, without #
    std::vector<std::string> paths;  // in small letters
    std::vector<std::string> folders;  // in small letters: of folder:NAME, for the one who asks several (notesall.hpp)
    std::vector<std::string> said;     // each word (or what is in quotes) by itself, in small letters
    bool typing_tag = false;         // the last tag is what is being typed: the start of one will do, if no tag is it exactly
    bool empty() const { return words.empty() && tags.empty() && paths.empty() && folders.empty(); }
};
NotesQuery notes_query(std::string_view typed);

// A line found: the note (its path from the notes folder), the line and the
// byte in it (from 0), and the line's text, trimmed and cut round what was
// found, with where that is in it. A note found by its name or its path
// alone: line 0 and no text.
struct NoteHit {
    std::string path;
    u32 line = 0, col = 0;
    std::string text;
    std::vector<std::pair<u32, u32>> marks;  // [from, to) of text
    i64 order = 0;  // where its note goes among those of other folders, the least first
};

struct NoteInfo {
    std::string path;
    std::vector<std::string> aliases;
    std::string date;
    i64 modified = 0;  // (ns)
};
struct NoteTagUse {
    std::string name;
    u32 notes = 0;  // how many notes have it
};
struct NoteTaskIn {
    std::string path;
    NoteTask task;
};

struct NoteCardIn {
    std::string path;
    NoteCard card;
};
// A note whose front matter says code:, the projects its requirements are
// for, and its blocks that are one (each with its line, id and text).
struct NoteCoded {
    std::string path;
    std::vector<std::string> code;
    std::vector<NoteBlock> requirements;
};

// A note as a query (notequery.hpp) asks of it.
struct NoteRecord {
    struct Tag {
        std::string key;     // in small letters
        u32 line = 0;
        bool front = false;  // in its front matter
    };
    struct Prop {
        std::string key;  // in small letters
        std::vector<std::string> values;
    };
    std::string path;
    i64 modified = 0;  // (ns)
    std::vector<Tag> tags;
    std::vector<Prop> props;
};
// One of a note's text.
NoteRecord note_record(const std::string& path, const Note& note);
struct NotePropUse {
    std::string name;
    u32 notes = 0;  // how many have it
};

class NotesDb {
public:
    // The index of `folder` in the file `db_path`, made if it is not there.
    // Null, with why.
    static std::unique_ptr<NotesDb> open(const std::string& folder, const std::string& db_path, std::string* why);
    ~NotesDb();
    NotesDb(const NotesDb&) = delete;
    NotesDb& operator=(const NotesDb&) = delete;

    // What its notes' paths have before them from here on, asked and told:
    // "Papers:" for a folder that is not the first of several (notefolders.hpp).
    void known_as(std::string key) { key_ = std::move(key); }

    // Whether its file is still the one it opened (not deleted, nor moved
    // aside as damaged): otherwise it is to be opened again.
    bool there() const;

    // How a look at the files goes and went.
    struct Look {
        std::function<bool()> stop;                    // asked between files: true ends it (what was read is kept)
        std::function<void(const std::string&)> dir;   // told each folder before it is listed (to watch it)
        std::function<void(u32 read, u32 of)> read;    // told as the changed notes are kept
        u32 changed = 0, gone = 0;                     // the notes read, and taken out
        std::string why;                               // what went wrong: a file or folder that could not be read, the index not written
    };
    // The whole folder looked through: notes new or changed read, those
    // gone taken out. False: it could not be (the folder is not there: the
    // index is left as it was), or was stopped.
    bool scan(Look* look);
    // Only these folders (whole paths), and not those in them: for when
    // something changed there. (Folders made or gone there: the whole.)
    bool scan_dirs(const std::vector<std::string>& dirs, Look* look);
    // One file, just written (its whole path; not a note of this folder: nothing).
    bool scan_file(const std::string& path, Look* look);

    // The notes that have all of what was asked, the best first (the words
    // in a name count most), up to kHitLines lines of each: those with the
    // most of the words. Asked for no words: by when they changed, the
    // last first (each at its tag). False: the index could not be read.
    static constexpr u32 kHitLines = 3;
    bool find(const NotesQuery& q, size_t most_notes, std::vector<NoteHit>* hits);

    // Every note that has all of what was asked, by path, with those of its
    // properties named here (in small letters), and its tags if they are
    // wanted. False: the index could not be read.
    bool records(const NotesQuery& q, const std::vector<std::string>& props, bool tags, std::vector<NoteRecord>* out);
    std::vector<NotePropUse> props();                // by name
    // What the notes have for one (by its name in small letters), the most used first.
    std::vector<NotePropUse> prop_values(const std::string& prop, size_t most);

    u32 count();
    std::vector<NoteInfo> notes();                   // by path
    std::vector<NoteTagUse> tags();                  // by name
    std::vector<NoteTaskIn> tasks(bool open_only);   // by due day (none: last), then path and line (open_only: and those done that have an id, which others may wait for)
    std::vector<NoteCardIn> cards();                 // by path and line
    std::vector<NoteCoded> coded();                  // by path
    std::vector<NoteLink> links(const std::string& path);  // a note's, in order (without what a rename needs: read the note for that)

    // Every link to a page of a PDF ("ds/RM0090.pdf#page=47..."), with its note and when that changed.
    void each_pdf_link(const std::function<void(const std::string& path, i64 modified, const NoteLink& link)>& each);

    // For notelinks.hpp and notehealth.hpp. Every link of every note, told
    // with the note's path (without what a rename needs); each place a tag is written, by tag, then note.
    void each_link(const std::function<void(const std::string& path, const NoteLink& link)>& each);
    std::vector<NoteTagAt> tags_at();
    // And those to a comment's place in code (codenotes.hpp), by note, each with its line.
    void code_links(const std::function<void(const std::string& path, u32 line, const CodeNotePlace& to)>& each);
    // Every note's text (size: its file's; more than 0 with no text: it could
    // not be read as a note), until `each` says false; and one note's.
    void each_text(const std::function<bool(const std::string& path, std::string_view text, i64 size)>& each);
    std::string text(const std::string& path);
    // The lines of other notes with a link to this one, by note; and those
    // that say its name, or another it goes by, with no link there (`most`
    // at most, *more: there are others). A line once, its first marked.
    std::vector<NoteHit> links_to(const std::string& path, const NoteNames& names);
    std::vector<NoteHit> mentions(const std::string& path, const NoteNames& names, size_t most, bool* more);

    // The notes about a place (noteshere.hpp), each with why, the strongest
    // reason first: those that link to its file, name it or what the cursor
    // is in, or have one of its tags. A file that is no note has the tags of
    // the notes that link to it too. names: read for a note's place, else
    // only its folder. False: the index could not be read.
    static constexpr size_t kMostNaming = 200;  // (the notes looked into for its names: those that say them most)
    static constexpr size_t kMostTagged = 50;   // (the notes there for a tag alone: those with the most of them)
    bool here(const NotePlace& place, const NoteNames& names, std::vector<NoteHere>* out);
    // Its two halves, for several folders' asked together (notesall.hpp): the
    // notes with a link or a name, adding the tags they give the place; then
    // those there for a tag alone, every folder's `out` of the first known.
    // Each tag in small letters, with the note that gave it ("" the file).
    using TagsFrom = std::vector<std::pair<std::string, std::string>>;
    bool here_named(const NotePlace& place, const NoteNames& names, std::vector<NoteHere>* out, TagsFrom* tags);
    bool here_tagged(const NotePlace& place, const NoteNames& names, const TagsFrom& tags, std::vector<NoteHere>* out, std::vector<NoteHere>* tagged);
    static void here_sorted(std::vector<NoteHere>* out, std::vector<NoteHere> tagged);

private:
    struct File {
        std::string path, dir;  // from the notes folder ("" its top)
        i64 modified = 0, size = 0;
    };
    struct Have {
        i64 modified = 0, size = 0;
    };
    using Known = std::unordered_map<std::string, Have>;
    NotesDb() = default;
    void walk(const std::string& dir, int depth, std::vector<File>* files, Look* look);
    bool list(const std::string& dir, std::vector<File>* files, std::vector<std::string>* dirs, Look* look);
    bool known(const std::string* dir, Known* out, std::string* why);
    bool update(const std::vector<File>& files, Known& have, Look* look);
    // (A place in another folder: "", no note of this one.)
    std::string own(const std::string& place) const { return place.starts_with(key_) ? place.substr(key_.size()) : std::string(); }
    std::string whole(const std::string& rel) const { return rel.empty() ? folder_ : folder_ + "/" + rel; }

    std::string key_;
    std::string folder_, real_;  // as it was given, and with every link in it followed
    std::unique_ptr<StateDb> db_;
    u64 dev_ = 0, ino_ = 0;      // the database's file
    u32 restarts_ = 0;
    std::set<std::string> dirs_;     // (the folders seen by the last whole look)
    std::vector<std::string> shut_;  // (and those that could not be read: what is known of them is kept)
    std::set<std::pair<u64, u64>> seen_;  // (while walking: a folder linked to from inside itself is not gone round)
};

// Where a folder's index is kept: under blit's cache, by the folder's name
// and a hash of its path ("" with no cache).
std::string notes_db_path(const std::string& cache, const std::string& folder);

}  // namespace blit

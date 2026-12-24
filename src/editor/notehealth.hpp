#pragma once
// What is wrong in the notes folder ("Check the notes for problems"): links
// that go nowhere, notes nothing links to, pictures no note shows, tags that
// are nearly the same, notes with nothing in them; each with the ways to put
// it right, those chosen written as edits, and all of it as one list with a
// checkbox each. Over what the index has (notesdb.hpp) and the folder's
// other files; nothing here changes a file: appnotehealth.cpp shows the
// edits as a preview, and makes them there.
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "common.hpp"
#include "notelinks.hpp"

namespace blit {

class NotesAll;

// A file of the notes' folders that is no note, and what tells it from any
// other however its name is written (its inode; 0: not known).
struct NoteOtherFile {
    std::string path;  // its place (notefolders.hpp)
    u64 id = 0;
};

// What is asked of the disk, on a worker.
struct NoteDisk {
    // What is at a whole path: false for nothing. *id: as NoteOtherFile's.
    std::function<bool(const std::string& path, u64* id)> there;
    std::function<bool(std::string_view path)> picture;  // whether a file of this name is a picture
    std::function<bool()> stop;                          // (asked now and then: true gives up)
};
std::vector<NoteOtherFile> note_other_files(const NoteFolders& folders);
bool note_file_there(const std::string& path, u64* id);

// A way to put a problem right.
struct NoteFix {
    enum How : u8 {
        kAim,       // the link made to go to the note, or the file, `to`
        kHeading,   // its heading made `to` ("": no heading, the link to all of the note)
        kText,      // the link's text left, the link taken away (an embed: all of it)
        kMake,      // the note `to` made
        kMention,   // the first place that says the note's name made a link to it (in the note `to`)
        kLinkIn,    // a link to it put at the end of a note, asked for as the fixes are shown
        kDelete,    // the file deleted
        kUnlink,    // the same, and the links to it left as their text
        kTag        // the other tags made `to`
    };
    How how = kText;
    std::string to;
};

struct NoteProblem {
    enum Kind : u8 { kLink, kOrphan, kPicture, kTag, kEmpty, kKinds };
    Kind kind = kLink;
    std::string path;                // the note (kPicture: the picture; kTag: the first note with one of them)
    u32 line = 0;                    // where in it, from 0
    std::string what;                // the link as it is written, the tags, the file
    std::string why;                 // what is wrong with it
    NoteLink link;                   // (kLink: every link of the note that says the same is one problem)
    std::vector<std::string> in;     // (kEmpty: the notes that link to it; kTag: those with one of the tags)
    std::vector<std::string> tags;   // (kTag: in small letters, the most used first)
    std::vector<NoteFix> fixes;      // the first is the one offered; none: only by hand
    u32 fix = 0;                     // the one chosen
    bool on = false;                 // ticked
    // The same problem in a list made again.
    std::string key() const;
};

struct NoteHealth {
    NoteNames names;  // (and the folders)
    std::vector<NoteProblem> problems;  // by kind, then by path
    u32 notes = 0;
    std::vector<std::string> unread;    // notes too large to be read, or that are no text: what they link to is not known
    std::string wrong;                  // why there is no answer ("": there is)
};
// The folders checked, as one: what the index has, but for the notes in `open`,
// which are as their text there (not saved yet) says. (The
// daily notes, templates, Inbox.md, README.md and index.md are nobody's to
// link to; templates are not checked. A link to a folder its own may not link
// to is told of, with nothing to put it right: allowing it may be what is
// wanted. No fix offered for a note names one of such a folder.)
NoteHealth note_health(NotesAll& db, const std::map<std::string, std::string>& open, const std::vector<NoteOtherFile>& files, const std::string& today, const NoteDisk& disk);

// Whether a note says nothing: its front matter (tags, other names and a
// date), one heading and empty items at the most.
bool note_says_nothing(std::string_view text);
// Whether two names, or tags, are likely meant to be one: the same but for
// capitals, spaces, - and _, an s at the end, or one or two letters of a
// long one; never with other digits in them ("week 1", "week 2").
bool note_near(std::string_view a, std::string_view b);
// The tags as sets of near ones, each in small letters, the most used
// first: {tag, how many notes}. (math-s/algebra is not one more beside maths/algebra once math-s is one with maths.)
std::vector<std::vector<std::string>> note_near_tags(const std::map<std::string, u32>& tags);

// The fixes chosen, of the problems given, as what they change.
struct NoteFixes {
    std::vector<std::pair<std::string, std::vector<NoteLinkEdit>>> edits;  // by note, in the order of its text
    std::vector<std::string> make, remove;                                 // notes to make; files to delete
    std::vector<std::string> unread;                                       // notes that could not be read: nothing in them is changed
    size_t passed = 0;                                                     // problems that are no more, as the notes say now
};
// `link_in`: the note kLinkIn's links go into. `read`: a note's text as it is now.
NoteFixes note_health_fixes(const NoteHealth& health, const std::vector<const NoteProblem*>& of, const std::string& link_in, const std::function<bool(const std::string& path, std::string* text)>& read);

// The list: a line of how much there is, two of the keys, then each kind
// under its heading, a checkbox for each problem and what is to be done.
struct NoteHealthRow {
    i32 problem = -1;
    i32 kind = -1;  // a heading's, or the problem's
};
struct NoteHealthPage {
    std::string text;
    std::vector<u32> off;   // runs of colour: from off[i] on, style[i]
    std::vector<u8> style;  // (0 plain, 1 what is to be done, 2 what is wrong, 3 a heading, 4 quieter)
    std::vector<NoteHealthRow> rows;
};
NoteHealthPage note_health_page(const NoteHealth& health);
inline constexpr u32 kNoteHealthBox = 2;  // the byte a problem's checkbox starts at in its row, three bytes long

}  // namespace blit

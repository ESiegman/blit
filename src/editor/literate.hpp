#pragma once
// Literate code: a note's code blocks written out to source files, and what
// was edited in those brought back to the blocks. A file is the blocks that
// name it (```cpp file=src/lexer.cpp), in order, with those they include
// (noteblocks.hpp) in their places. blit keeps the text each file had when
// it and its note last agreed (LitKept, in its state), so it knows which
// of the two has changed since: a file changed by hand is never written over
// without being asked about, and where both have changed they are merged.
// Bringing back is checked by writing out again: a change that a note's
// blocks cannot hold exactly is said, with its line, and not made. Pure, but
// for the last part, which reads and writes blit's state.
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "noteblocks.hpp"

namespace blit {

class StateDb;

struct LitFile {
    std::string name;  // as its blocks say it, tidied ("src/lexer.cpp" of "./src//lexer.cpp")
    u32 line = 0;      // its first block's, of the note
    std::vector<u32> blocks;
    NoteCodeOut code;
};
struct Literate {
    NoteCode code;
    std::string base;            // the folder its files are from, where the note's front matter says one (code: ~/Dev/uart); "" the note's own
    std::vector<LitFile> files;  // in the order of the note
    const LitFile* file(std::string_view name) const;
};
Literate literate_read(std::string_view note);

// A file's whole path: from the note's folder, or its `base`. `home`: what ~ is.
std::string literate_path(const std::string& name, const std::string& note_folder, const std::string& base, const std::string& home);
// Whether a whole path is in that folder.
bool literate_inside(std::string_view path, std::string_view folder);

// A text's lines, with no line ends (a \r is one too); and whether two texts
// say the same: blanks at the end of an empty line, line ends and the last
// line's end aside.
std::vector<std::string> lit_lines(std::string_view text);
bool lit_same(const std::vector<std::string>& a, const std::vector<std::string>& b);

// What has changed since the file and its note last agreed.
enum class LitState : u8 {
    kSame,     // neither
    kMissing,  // there is no such file
    kNote,     // the note: the file can be written
    kFile,     // the file, by hand
    kBoth,     // both, or it is not known (a file that was there before the note wrote one)
};
LitState literate_state(const std::vector<std::string>& note, const std::string* file, const std::string* kept);

// Both sides' changes since `kept` in one text; where both changed the same
// lines, the file's (or the note's) are taken. *conflicts: how often.
// (kept null: there is nothing to merge by, and it is that side's whole.)
std::vector<std::string> literate_merge(const std::string* kept, const std::vector<std::string>& note, const std::vector<std::string>& file, bool take_file, u32* conflicts);

// Lines of a text to be put in place of others: [from, to) made `lines`.
struct LitEdit {
    u32 from = 0, to = 0;
    std::vector<std::string> lines;
};
std::vector<LitEdit> lit_edits(const std::vector<std::string>& was, const std::vector<std::string>& now);
// A text with them made, its line ends kept as they are ("\r\n" where its first is).
std::string lit_edited(std::string_view text, const std::vector<LitEdit>& edits);

// A file's text put back in the note's blocks: the changes to the note, and
// what the file then is (another than `wanted` where a block that is in it
// more than once was changed in one place).
struct LitBack {
    std::vector<LitEdit> note;
    std::vector<std::string> file;
    std::string why;  // it cannot be: why, and the file's line (from 0)
    u32 line = 0;
};
LitBack literate_back(std::string_view note, const std::string& name, const std::vector<std::string>& wanted);

// The line of the note a line of the file came from (from 0), the file as it
// is now: for one put in by hand, the one before it; and by how many bytes
// a place in it is further on in the note's line (fewer: negative).
struct LitPlace {
    u32 line = 0;
    i32 shift = 0;
};
std::optional<LitPlace> literate_place(std::string_view note, const LitFile& file, const std::vector<std::string>& now, u32 line);
// The other way: a line of the note, in the file as it is now.
std::optional<u32> literate_line(const LitFile& file, const std::vector<std::string>& now, u32 note_line);

// What is kept of a file: the note that writes it, its text when they last agreed.
// `before`: the code the note had before an edit to the file was brought back
// to it ("" none was). A note that has that again (the change undone, or never
// saved) has not changed since: the file has, by hand.
struct LitKept {
    std::string note, text, before;
    const std::string& agreed(const std::vector<std::string>& note_lines) const;
};
std::optional<LitKept> literate_kept(StateDb& db, const std::string& file);
std::string literate_note(StateDb& db, const std::string& file);  // the note that writes it ("" none)
void literate_keep(StateDb& db, const std::string& file, const LitKept& kept);
// The runs of a note's cells that gave nothing to be saved in it, by their
// hashes (noteoutput.hpp): what says that they need not run again.
std::vector<std::string> note_ran(StateDb& db, const std::string& note);
void note_ran_keep(StateDb& db, const std::string& note, const std::string& run);
// A file, a note or a folder of them renamed (whole paths): both kept for its new name.
void literate_moved(StateDb& db, const std::string& from, const std::string& to);

}  // namespace blit

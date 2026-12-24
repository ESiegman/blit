#pragma once
// A patch edited by hand: a patch file's hunk headings made to count the
// lines under them as they are now, and one hunk of a diff edited and made
// into a patch of the index that applies whatever was typed in it, since
// what it takes for the old text is always the old text. Pure: text in, the
// edits or the patch out (appgithunk.cpp has the tab and runs git).
#include <string>
#include <string_view>
#include <vector>

#include "git.hpp"

namespace blit {

// A file read as a patch: by its name (.patch, .diff, .rej).
bool patch_path(std::string_view path);

// The edits that put a patch's headings right ("@@ -12,3 +12,4 @@"): how
// many lines of the old and the new text are under each, and where the new
// text's are, moved by what the hunks before it in the file add and take
// away. Only the numbers that are wrong are changed; the old text's line is
// taken as it is written. Empty when every heading is right.
std::vector<LineEdit> patch_recount(std::string_view text);

// A hunk of a diff as it was edited (`edited`: its heading and its lines),
// for `git apply --cached --unidiff-zero`. A line taken out of it, or a
// context line changed, never makes it miss: one the file has and the edit
// lost is kept as it is in the file, a context line typed over is that line
// changed, and one added with no sign before it is added.
struct HunkEdit {
    std::string patch;  // "": the index stays as it is
    u32 kept = 0;       // lines of the old text the edit had lost or changed, put right
    std::string why;    // it cannot be staged: why ("": it can, or there is nothing to)
};
// `staged`: the diff is of what is staged (--cached), so that the index has
// the hunk's new text now; else it has the old.
HunkEdit hunk_edited(std::string_view source, const GitDiff& diff, size_t hunk, std::string_view edited, bool staged);

}  // namespace blit

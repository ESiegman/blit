#pragma once
// Bookmarks: a line of a file with a note, kept in blit's own database
// (blitstate.hpp) with what the line says and the lines around it, by which
// it is found again in a text changed outside blit. The features that show
// them and move them as the text is edited: src/app/appbookmarks.cpp.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "statedb.hpp"

namespace blit {

// What a line says and the three lines before it and after it, nearest
// first, each without the blanks at its ends and cut to 200 bytes. (Fewer
// near the file's start and end.)
struct BookmarkAnchor {
    std::string text;
    std::vector<std::string> before, after;
    bool operator==(const BookmarkAnchor&) const = default;
};

struct Bookmark {
    i64 id = 0;
    std::string path;  // in full (here or on another machine)
    u64 line = 0;      // from 0
    std::string note;
    BookmarkAnchor anchor;
    bool lost = false;  // its line has gone from the file: `line` is where it was
};

// A text's lines, as asked: how many, and each one's text (its line break
// may be left on).
struct BookmarkLines {
    u64 count = 0;
    std::function<std::string_view(u64)> line;
};
// A whole text's (the string is to outlive them).
std::vector<std::string_view> bookmark_split(std::string_view text);
BookmarkLines bookmark_lines(const std::vector<std::string_view>& lines);

std::string bookmark_trim(std::string_view line);
BookmarkAnchor bookmark_anchor(const BookmarkLines& text, u64 line);

// Where a bookmark's line is in a text that may have changed since: the line
// that says the same with the most of its neighbours around it, else the one
// changed in its place, between the same neighbours. sure false: it is in
// neither place (the line nearest to where it was).
struct BookmarkFound {
    u64 line = 0;
    bool sure = false;
};
BookmarkFound bookmark_find(const BookmarkLines& text, const BookmarkAnchor& anchor, u64 was);

// A place in a text that a bookmark follows as it is edited: a byte of its
// line. Told of each change, before it (the text as it was) and after it.
// Its line taken out whole, it waits where the line was, and goes to the
// line again if it is put back (an undo, a cut line pasted elsewhere, a
// file formatted whole).
struct BookmarkPlace {
    i64 id = 0;
    u64 at = 0;
    bool lost = false;
    bool going = false;  // (between the two: the change takes its line out)
};
// `line_start`, `line_end`: its line's in the text as it is before the
// change (without its line break); `text_at`: its first byte not blank.
void bookmark_before(BookmarkPlace* p, u64 off, u64 remove_len, u64 line_start, u64 line_end, u64 text_at);
// `put`: the text put in, from the start of the line the change starts on to
// the end of the one it ends on, `put_at` the byte it starts at; `text`: what
// the bookmark's line says.
void bookmark_after(BookmarkPlace* p, u64 start, u64 old_end, u64 new_end, std::string_view put, u64 put_at, std::string_view text);

// The drawer's rows: under each file (its path from `root`; those outside it
// only with `all`, in full), its bookmarks in the order of their lines.
struct BookmarkRow {
    bool heading = false;
    std::string text;   // a heading's: the file
    size_t mark = 0;    // else which bookmark
    size_t count = 0;   // a heading's: how many are under it
};
std::vector<BookmarkRow> bookmark_rows(const std::vector<Bookmark>& marks, const std::string& root, bool all);

// Kept in blit's state.db (the table bookmarks): all of them read; one put
// in (id 0: its id given) or its row written again; one taken out.
std::vector<Bookmark> bookmarks_read(StateDb& db);
bool bookmark_keep(StateDb& db, Bookmark* b, i64 now);
bool bookmark_forget(StateDb& db, i64 id);

}  // namespace blit

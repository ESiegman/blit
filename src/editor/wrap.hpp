#pragma once
// Soft wrap: a view's map between its rows and the document's lines when
// lines longer than the view's width go on in the rows under them, broken
// after the last space that fits (or, with none, where the width ends).
// Each row is a part of a line: the line, and the display column it starts
// at. Lines folded away (folds.hpp) take no rows. Notes put in between
// characters (inlay hints) take room in the rows as the text does. Kept for
// a width; made again line by line as the text changes (it hears each edit).
#include <span>
#include <vector>

#include "buffer.hpp"
#include "editor.hpp"

namespace blit {

class Folds;

// What draws some of a text's lines otherwise than as they are written (a
// note shown finished as it is edited: appnotelive.hpp), which so take
// other rows than their text would.
class LineLook {
public:
    static constexpr u32 kNoText = ~0u - 1;  // where a row starts that shows none of its line's text
    virtual ~LineLook() = default;
    // The rows `line` takes in `width` columns (none: it is drawn with the
    // lines before it), and where each after its first starts in its text;
    // and the fewest columns it is known to take one row in, if that is all
    // it takes (~0u: not known). False: it is drawn as it is written.
    virtual bool line_look(u64 line, u32 width, u32* rows, std::vector<u32>* starts, u32* fit) = 0;
};

class Wrap final : public EditListener, public LineSkip {
public:
    Wrap() = default;
    Wrap(const Wrap&) = delete;
    Wrap& operator=(const Wrap&) = delete;
    ~Wrap();

    // For an editor's text, `width` columns wide: made (again) when any of
    // these is other than what it was made for. It then hears the editor's
    // edits until it is let go of or made for another.
    void set(Editor* ed, u64 doc, const Folds* folds, u64 folds_gen, u32 width, u32 tab);
    void detach();
    // A note between characters (an inlay hint): the byte it goes before,
    // and how many columns it takes.
    struct Hint {
        u64 off = 0;
        u32 width = 0;
        bool operator==(const Hint&) const = default;
    };
    // The notes, in order of place, that the rows make room for, and what
    // the caller made them from (its key). Lines whose notes change are
    // measured again; meanwhile each edit moves them as it moves the text
    // (and takes one inside what it replaced with it), as the language
    // server's own are moved. Let go of with the text.
    // (True if any line's room changed.)
    bool set_hints(std::vector<Hint> hints, u64 key);
    u64 hints_key() const { return hints_key_; }
    // What draws some lines otherwise (null: nothing does): every line is
    // measured again. It is asked as lines are measured: at once for those
    // an edit touches, when it may not know the text as it is now yet, so
    // `touched` gives them, [first, last], for it to have them measured again.
    // (again: those lines, in any order; true if any's rows changed.)
    void set_look(LineLook* look);
    const LineLook* look() const { return look_; }
    bool touched(u64* first, u64* last);
    bool again(std::span<const u64> lines);
    u64 doc() const { return doc_; }
    u32 width() const { return width_; }

    u64 rows() const;                          // how many the text takes
    u64 row_of(u64 line) const;                // a line's first (a hidden one's: its fold header's)
    u64 line_at(u64 row) const;                // the line a row shows (past the last: the last)
    u32 start_col(u64 row) const;              // the display column a row starts at
    u32 end_col(u64 row) const;                // where the next row of its line starts (~0u: its line ends in it)
    u64 row_at(u64 line, u32 col) const;       // the row a place is shown in
    u32 rows_of(u64 line) const { return line < count_.size() ? count_[line] : 1; }
    // The rows from `top` on, n of them, walked once (for a view): each
    // one's line (~0 past the end), start column and end column.
    void walk(u64 top, u32 n, u64* lines, u32* cols, u32* ends) const;

    // Where a line's rows start (after its first, which starts at 0): the
    // breaks for `text` in `width` columns, with room for the notes in it
    // (their places from the text's start). (Public for the tests.)
    static void breaks(std::string_view text, u32 width, u32 tab, std::vector<u32>* out, std::span<const Hint> notes = {});
    // How many rows a line takes, and its breaks (in `starts`).
    static u32 line_rows(const Editor& ed, u64 line, u32 width, u32 tab, std::vector<u32>* starts, std::span<const Hint> notes = {});

    // A view's top as a line and the part through it (5.5: halfway through
    // line 5's rows), from rows of the map (fractional: part of a row), and
    // back.
    double top_line(double rows) const;
    double top_rows(double line) const;
    // The same with no map made (a file not in front has none): the lines
    // walked from the first, as far as the top.
    static double walk_line(const Editor& ed, const Folds* folds, u32 width, u32 tab, double rows);
    static double walk_rows(const Editor& ed, const Folds* folds, u32 width, u32 tab, double line);

    // LineSkip: the editor's moves up and down go by rows, at the column
    // along the row.
    u64 skip_row(u64 line) const override { return row_of(line); }
    u64 skip_line(u64 row) const override { return line_at(row); }
    u64 skip_rows() const override { return rows(); }
    u64 skip_row_at(u64 line, u32 col) const override { return row_at(line, col); }
    u32 skip_col(u64 row) const override { return start_col(row); }
    u32 skip_end(u64 row) const override { return end_col(row); }

    void on_edit(const TextEdit& e) override;

private:
    void measure(u64 line);   // one line's rows and breaks, from the text
    void tree();              // the sums made again from the counts
    void tree_from(u64 line);  // and those of the counts from that line on (the ones before it the same)
    u32 fits_in(u64 line) const;  // (measure's: fit_ for a line it found one row)
    void add(u64 line, i64 by);
    u64 sum_before(u64 line) const;  // rows of the lines before it

    Editor* ed_ = nullptr;
    void let_go();
    LineLook* look_ = nullptr;
    u64 touched_first_ = ~0ull, touched_last_ = 0;
    const Folds* folds_ = nullptr;
    u64 doc_ = 0, opened_ = 0, folds_gen_ = ~0ull;
    u32 width_ = 0, tab_ = 4;
    std::vector<u32> count_;                // each line's rows (0: folded away)
    std::vector<std::vector<u32>> starts_;  // each line's breaks (empty: one row)
    std::vector<u32> fit_;                  // the fewest columns each line is known to fit in one row in (~0u: not known), so a width change measures only those that may not
    std::vector<u64> fen_;                  // a Fenwick tree of the counts (1-based)
    // The notes, by line and their bytes in it (an edit within a line, as
    // typing is, moves none but that line's).
    struct Note {
        u64 line = 0;
        u32 at = 0, width = 0;
        bool operator==(const Note&) const = default;
        auto operator<=>(const Note& o) const { return line != o.line ? line <=> o.line : at <=> o.at; }
    };
    std::vector<Note> notes_;
    u64 hints_key_ = ~0ull;
    std::vector<Hint> line_hints_;  // (measure(): one line's, from its start)
};

}  // namespace blit

#pragma once
// A terminal's commands as blocks (the marks of its shell, OSC 133:
// term.hpp's TermCommand): a command's output folded away or filtered to
// the lines that match, which leaves out rows of what is shown and nothing
// of what is kept; how long it took, in words; its line and its output as
// text. No window and no drawing here: termtabs.cpp draws the rows and has
// the keys, appterms.cpp the commands.
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "fieldfilter.hpp"
#include "term.hpp"

namespace blit {

// "340 ms", "1.4 s", "3 min 20 s", "2 h 5 min" ("<1 ms" for less).
std::string term_took_text(u64 ns);
// A text's first `most` characters, and … where there were more; how many it has.
std::string text_cut(std::string_view s, size_t most);
size_t text_chars(std::string_view s);
// 1234567 as "1,234,567".
std::string term_count_text(u64 n);

// The rows from line `from` to line `to` (not with it), counted from the
// oldest kept, as text: a row the width wrapped joined to the next, blanks
// at a line's end left off, a line break after each line.
std::string term_lines_text(const Term& t, u64 from, u64 to);
// The same from a cell to a cell (not with it), as what is selected is
// copied: no line break after the last line.
std::string term_part_text(const Term& t, u64 line0, u32 col0, u64 line1, u32 col1);
// What was typed: as the shell said it, else read off the screen from the
// prompt's end to the output ("" when that has gone).
std::string term_command_line(const Term& t, const TermCommand& c);
// Its output's rows, counted from the oldest kept: from its first (still
// kept) to the row after its last: its end, the next prompt, or, while it
// runs, the cursor's row (and that too with something on it). False: it
// printed nothing, or nothing of it is kept. `cut`: its start has gone.
bool term_output_rows(const Term& t, size_t command, u64* from, u64* to, bool* cut = nullptr);

// What a filter keeps: the lines it takes, in the language of every filter
// (fieldfilter.hpp; the fields are "text", the line, and what a line prints
// as fields itself, "size=3"), or, written /.../, those a pattern matches.
class TermFilter {
public:
    // Null, and why, for what is no filter.
    static std::shared_ptr<const TermFilter> make(const std::string& typed, std::string* why);
    const std::string& typed() const { return typed_; }
    bool matches(std::string_view line) const;

private:
    std::string typed_;
    FieldFilter filter_;
};

// Which of a terminal's rows its view shows: all but those a folded or
// filtered output leaves out. Rows are counted from the oldest kept, the
// history's and then the screen's ("index"); those shown, from 0 ("place").
// A command's rows up to its output are always shown (when they have gone
// from the history, its output's first is), and so is the cursor's.
class TermBlocks {
public:
    struct Fold {
        u64 id = 0;                                // the command's
        std::shared_ptr<const TermFilter> filter;  // none: all of its output is folded
        u64 lines = 0, kept = 0;                   // its output's lines, and those that match
        bool active = false;                       // (it has rows to leave out, or a filter)

    private:
        friend class TermBlocks;
        // What was found on lines that no longer change (the history's),
        // counted from the first the terminal ever had.
        std::vector<std::pair<u64, u64>> shown;
        u64 looked = 0, done_lines = 0, done_kept = 0;
        size_t done_shown = 0;
        bool started = false;
    };

    // Folded, or filtered, or as it was printed again (open).
    void fold(u64 id, std::shared_ptr<const TermFilter> filter = nullptr);
    void open(u64 id);
    void open_all();
    const Fold* find(u64 id) const;
    bool any() const { return !folds_.empty(); }
    u64 generation() const { return gen_; }  // counts up with every change asked for

    // Taken again from the terminal, if it or the folds have changed: to be
    // called before the rest is asked.
    void update(const Term& t);

    u64 count() const { return places(rows_); }  // rows shown
    // The place of the row with this index (of a hidden one: the next shown's); the index at a place.
    u64 places(u64 index) const;
    u64 index(u64 place) const;
    bool hidden(u64 index) const;
    // The fold that hides this row (0: none does): its command.
    u64 hider(u64 index) const;

private:
    struct Gap {
        u64 from, to;    // rows left out [from, to), by index
        u64 before;      // how many are left out before it
        u64 id;
    };
    void look(const Term& t, Fold& f, u64 from, u64 to);
    std::vector<Fold> folds_;
    std::vector<Gap> gaps_;
    struct Seen {  // what the gaps were made from
        u64 term = ~0ull, commands = 0, folds = 0, rows = 0;
        bool alt = false;
        bool operator==(const Seen&) const = default;
    } seen_;
    u64 rows_ = 0, gen_ = 0, rewraps_ = 0;
};

// The rows of a command its fold and time are said on: from its prompt to
// the row before its output (its output's first, when those have gone).
bool term_head_rows(const Term& t, size_t command, u64* from, u64* to);

}  // namespace blit

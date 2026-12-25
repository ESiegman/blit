#pragma once
// The notes as a table, each in a tab of its own (appnotetable.cpp, over
// noteview.hpp): a row for a note, a task or a heading, a column for a
// property; sorted, filtered, grouped and folded, each of which changes the
// query the table is, and a cell changed where its note says it, undone as
// one. A table kept under a name is a query in the folder's Views.md,
// written there as it changes. A feature of its own, through the parts of
// AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "bufferaccess.hpp"
#include "frameaccess.hpp"
#include "inputaccess.hpp"
#include "noteview.hpp"
#include "panelhost.hpp"
#include "status.hpp"
#include "taskrunner.hpp"

namespace blit {

class Font;
class NoteMoveFeature;
class NotesFeature;
class UiPaint;
struct FrameDesc;
struct Theme;

class NoteTableFeature {
public:
    NoteTableFeature(NotesFeature& notes, NoteMoveFeature& moves, BufferAccess& docs, PanelHost& panels, Status& status, InputAccess& input, FrameAccess& frame, TaskRunner& tasks);
    ~NoteTableFeature();
    NoteTableFeature(const NoteTableFeature&) = delete;
    NoteTableFeature& operator=(const NoteTableFeature&) = delete;

    void choose();   // "Show notes as a table…": the tables kept, the query at the cursor, all the notes…
    void outline();  // "Show this note's outline as a table"

    bool key(const SDL_KeyboardEvent& k);
    bool typing_key(const SDL_KeyboardEvent& k);  // (while a cell is typed in: before the tab's other keys, and Vim's)
    bool text(const char* typed);                 // (true: it went into the cell)
    bool wheel(const SDL_MouseWheelEvent& w);
    bool mouse_down(const SDL_MouseButtonEvent& b);
    void marks(FrameDesc& fd, UiPaint& ui, const Theme& theme, const Font& font, float scale);  // (each frame) the table painted under the text's lines
    void tick();  // each time round: asked again if a note, or the day, is another now

    bool busy() const;  // (the tests)
    std::string dump(const std::string& arg);

private:
    using Name = NoteQuery::Name;
    // A cell being typed in: its row as it was, wherever that is by now.
    struct Typing {
        NoteQueryAnswer::Row row;
        size_t col = 0;
        Name name;
        NoteField field;
        std::string text;
        size_t caret = 0;
        int left = 0;  // (pixels of it out of view)
        int x = 0, y = 0, from = 0, to = 0;  // where it was painted: its text, its box
        float pt = 0;
    };
    struct Table {
        u64 doc = 0;
        std::string block, in;  // its query; the place of the note that is in
        std::string from;       // (the query as it was opened)
        std::string kept;       // the title it is kept under in Views.md ("": it is not)
        NoteQueryAnswer answer;
        std::vector<NotePropTypes> types;  // (by folder)
        std::vector<std::string> folded;
        std::vector<NoteTableLine> lines;
        std::vector<NoteQuery::Sort> sort;
        std::vector<Name> group;
        size_t line = 0, col = 0;   // where the cursor is
        size_t top = 0, left = 0;   // the first line in view; the first column past the frozen one
        bool follow = true;         // (the cursor to be in view)
        std::optional<Typing> typing;
        std::string find;
        std::string text;           // (its top lines, as they were put)
        u64 asked = 0, told = 0, stamp = 0;
        bool stale = false, once = false;  // (to be asked again; it has been answered)
        const void* reading = nullptr;     // (the index asked)
        // As it was painted last (pixels).
        u64 laid = 0, gen = 1;      // (the answer and the size its columns' widths are for)
        float laid_pt = 0;
        std::vector<int> width;     // (the frozen one first)
        struct Column { size_t col; int x, w; };
        std::vector<Column> shown;
        int x = 0, w = 0, head_y = 0, y = 0, row = 0, end = 0;
        bool painted = false;
    };

    Table* front();
    Table* of(u64 doc);
    Table* open(const std::string& block, const std::string& in, const std::string& kept);
    void read(Table& t);
    void answered(Table& t, NoteQueryAnswer a);
    void lined(Table& t);
    void fill(Table& t);
    std::string views_place(const Table& t) const;
    std::string views_text(const std::string& place) const;

    // The query changed to `block`, written to Views.md if the table is kept there.
    void put(Table& t, std::string block);
    bool keep(Table& t, const std::string& title);
    void save(Table& t);
    void sort(Table& t, size_t col, bool more);
    void filter(Table& t);
    void unfilter(Table& t);
    void group(Table& t);
    void fold(Table& t);
    void add_column(Table& t);
    void hide_column(Table& t);
    void move_column(Table& t, int by);
    void find_part(Table& t);
    void edit_query(Table& t);

    size_t columns(const Table& t) const { return t.answer.columns.size() + 1; }
    Name name_of(const Table& t, size_t col) const;  // (0: the row's own)
    std::string head_of(const Table& t, size_t col) const;
    std::string cell_text(const Table& t, const NoteQueryAnswer::Row& row, size_t col, const std::string& today) const;
    std::string wrong_of(const Table& t, const NoteQueryAnswer::Row& row, size_t col) const;
    NotePropType::Kind like(const Table& t, size_t col) const;
    const NoteQueryAnswer::Row* row(const Table& t) const;
    std::string title_of(const Table& t) const;

    void go(Table& t, i64 line, i64 col);
    void open_row(Table& t);
    std::optional<NoteField> field(Table& t, std::string* text);
    void edit(Table& t, bool choose, bool empty);
    void edit_choice(Table& t, const NoteField& f);
    void edit_link(Table& t, const NoteField& f);
    void turn(Table& t);
    bool cell_put(Table& t, const NoteQueryAnswer::Row& row, size_t col, const Name& name, const std::string& typed);
    bool commit(Table& t);
    void undo(Table& t);
    void copy(Table& t, bool whole_row);
    void find_next(Table& t, int by);
    void widths(Table& t, UiPaint& ui, float pt, int px, int row);

    NotesFeature& notes_;
    NoteMoveFeature& moves_;
    BufferAccess& docs_;
    PanelHost& panels_;
    Status& status_;
    InputAccess& input_;
    FrameAccess& frame_;
    TaskRunner& tasks_;

    std::vector<std::unique_ptr<Table>> tables_;
    std::string today_;
    u64 asks_ = 0;
    u32 undos_ = 0;       // (changes made here, not undone)
    bool asking_ = false; // (what may be chosen)
    char begun_ = 0;      // (g, waiting for the key after it)
};

}  // namespace blit

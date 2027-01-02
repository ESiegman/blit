#pragma once
// Cursor, selection, movement, edits and undo on top of a Buffer.
// Knows nothing about windows, pixels or the GPU.
#include <algorithm>
#include <atomic>
#include <functional>
#include <memory>
#include <span>
#include <stop_token>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "buffer.hpp"

namespace blit {

// One change to the text, in the terms an incremental parser wants: byte
// offsets, plus (row, column) with the column counted in bytes.
struct TextEdit {
    u64 start = 0, old_end = 0, new_end = 0;
    u32 start_row = 0, start_col = 0;
    u32 old_end_row = 0, old_end_col = 0;
    u32 new_end_row = 0, new_end_col = 0;
};

// Rows of a view that are not one line each (lines folded away under the
// line before them; long lines wrapped onto the rows under them): what
// moves up and down count in, set while there are any.
struct LineSkip {
    virtual u64 skip_row(u64 line) const = 0;   // the row a line is on (a hidden one: its fold's header's)
    virtual u64 skip_line(u64 row) const = 0;   // the line a row shows
    virtual u64 skip_rows() const = 0;          // how many rows the text takes
    // With rows that are parts of lines: the row a place is in, the column a
    // row starts at, and where the next row of its line starts (~0u: none).
    virtual u64 skip_row_at(u64 line, u32 /*col*/) const { return skip_row(line); }
    virtual u32 skip_col(u64 /*row*/) const { return 0; }
    virtual u32 skip_end(u64 /*row*/) const { return ~0u; }

protected:
    ~LineSkip() = default;
};

// Told about every edit: before it is applied (while the text to be removed
// can still be read) if it cares to know, and after.
struct EditListener {
    virtual void before_edit(u64 /*off*/, u64 /*remove_len*/) {}
    virtual void on_edit(const TextEdit& e) = 0;
    // The whole text goes for another (the file opened again, a page's next
    // text): before, while the old bytes are still there, and after. For
    // whoever reads them on a thread of its own.
    virtual void before_replace() {}
    virtual void replaced(const Buffer& /*buf*/) {}

protected:
    ~EditListener() = default;
};

// Told where the text changed, after every edit and every undo: the bytes
// [start, old_end) became [start, new_end). For whoever keeps places in
// the text (marks) that are to move with it.
struct EditWatch {
    virtual void edited(u64 start, u64 old_end, u64 new_end) = 0;

protected:
    ~EditWatch() = default;
};

// Asked before each edit (undo and redo aside, which only bring back a text
// that was let be): whether it may be made. For a text with parts that are
// not to be changed here. It may make what is taken out shorter.
struct EditGuard {
    virtual bool allow(u64 off, u64* remove_len, std::string_view text) = 0;

protected:
    ~EditGuard() = default;
};

class Editor {
public:
    Buffer buf;
    // Threads reading a copy of the buffer's pieces (buf.snapshot: the
    // session's unsaved snapshots, written on its writer's thread; the
    // widest line of a big file, looked for on a thread of its own): the
    // bytes they point at are let go (the file opened again, the editor
    // gone) only once each has said it is done. Taken with hold() on the
    // main thread as the snapshot is; let go on the reader's thread.
    struct PieceReaders {
        std::shared_ptr<std::atomic<int>> n = std::make_shared<std::atomic<int>>(0);
        PieceReaders() = default;
        PieceReaders(const PieceReaders&) : PieceReaders() {}  // (a copy's readers are not the original's)
        PieceReaders& operator=(const PieceReaders&) { return *this; }
        ~PieceReaders() { wait(); }
        // One more reader; the token lets it go when it is destroyed (or reset).
        std::shared_ptr<void> hold() const {
            n->fetch_add(1);
            return std::shared_ptr<void>(nullptr, [n = n](void*) { n->fetch_sub(1); });
        }
        void wait() const;
    };
    PieceReaders piece_readers;  // (after buf: gone, waited for, before it)
    std::string path;
    u32 tab_width = 4;  // columns between tab stops
    // The most undo steps a text keeps (editor.undo_levels, Vim's
    // 'undolevels'): past it the oldest go (and the branches that fork
    // from them), and with them the deleted text only they held.
    static inline u32 undo_levels = 1000;
    EditWatch* watch = nullptr;
    // A second one, for the other splits that show this text: each keeps its
    // own cursor while one of them has the editor (see App::place_view()).
    EditWatch* views = nullptr;
    EditGuard* keeper = nullptr;  // (what may be changed, for a text with parts that are not to be)
    const LineSkip* skip = nullptr;  // (what is folded: up and down go by rows)

    // Listeners hear about edits (syntax highlighting, the language
    // server, the debugger's breakpoints, what is folded, and the soft wrap
    // of each split that shows the text), as many as there are, in the
    // order they started listening; one that asks to be first goes before
    // them all (what is folded: what else hears of an edit, the soft wrap,
    // goes by what the folds hide once the edit has moved them).
    void listen(EditListener* l, bool first = false) {
        unlisten(l);
        listeners_.insert(first ? listeners_.begin() : listeners_.end(), l);
    }
    void unlisten(EditListener* l) { std::erase(listeners_, l); }

    // Up to this size a file is read as it is opened, its text the editor's
    // own from then on. A larger one is mapped, so that it opens at once,
    // and until its first edit the text is what the file holds now: another
    // program that writes over it where it is (cp, > file) changes it with
    // no edit heard of, and what was made from the text before (its lines,
    // the wrapped rows, the syntax) no longer fits it.
    static constexpr u64 kOwnMost = 16u << 20;
    bool open(const char* file, std::string* err);
    // Whether the text is still the file's own pages: what it was before
    // another program wrote the file cannot be told from it.
    bool shows_file() const { return mapped_ && revision_ == opened_revision_; }
    // The file's bytes, read already (from another machine: see remote.hpp).
    void open_bytes(const std::string& file, std::string_view bytes);
    // (*modified_ns: when the file was written, for one on another machine.)
    bool save(std::string* err, i64* modified_ns = nullptr, unsigned flags = 0);  // (flags: SafeWrite's, kForce a read-only file)
    bool modified() const { return state_id() != saved_id_; }
    bool crlf() const { return crlf_; }  // its lines end in "\r\n" (as its first line did)
    void crlf_from_text();  // (its first line's, as it is now: what is read from its file in place)
    void set_crlf(bool on) { crlf_ = on; }  // (once they have all been made to: Enter puts that in)
    // Calls the text as it is now the saved state (for text that was put
    // there to be shown, not typed).
    void mark_saved() {
        if (!undo_.empty()) undo_.back().sealed = true;
        saved_id_ = state_id();
        note_save();
    }
    // A save made elsewhere (a copy of the text written on another thread,
    // while typing goes on): where the history is as the copy is taken (what
    // is typed next is a step of its own), and, once that copy has been
    // written, the text as it was there is the saved state.
    u64 save_point() {
        if (!undo_.empty()) undo_.back().sealed = true;
        return state_id();
    }
    void mark_saved_at(u64 point) {
        saved_id_ = point;
        note_save();
    }
    // Changes whenever the text changes; the renderer keys its caches on it.
    u64 revision() const { return revision_; }
    // How many times a text was opened in it. (Listeners hear of edits, not
    // of another text put in the place of this one.)
    u64 openings() const { return openings_; }
    // Where the text changed, revision by revision (the last 64).
    const EditLog& edit_log() const { return edits_; }

    // The cursor, the selection's other end and the column vertical moves
    // keep: a view's own, for a text two splits show.
    struct Caret {
        u64 cursor = 0, anchor = 0;
        u32 want_col = ~0u;
    };
    Caret caret() const { return {cursor_, anchor_, want_col_}; }
    void set_caret(const Caret& c) {
        const u64 n = buf.size();
        cursor_ = c.cursor < n ? c.cursor : n;
        anchor_ = c.anchor < n ? c.anchor : n;
        want_col_ = c.want_col;
    }

    // Other carets than the one above (the primary, which the view follows
    // and the rest of the editor speaks of): each with its own selection.
    // They move with every edit as marks do; each_caret() runs a command at
    // every caret in turn, the primary among them, as one undo step, and
    // then those that meet are merged. An undo or a redo leaves only the
    // primary, as does opening a file.
    const std::vector<Caret>& carets() const { return carets_; }
    bool multi() const { return !carets_.empty(); }
    void add_caret(const Caret& c) {
        carets_.push_back(c);
        merge_carets();
    }
    // The caret given becomes the primary, the primary one of the others.
    void add_primary(const Caret& c) {
        carets_.push_back(caret());
        set_caret(c);
        merge_carets();
    }
    void clear_carets() { carets_.clear(); }
    // Many at once (merged once), and the one at `at` taken away (false: none there).
    void add_carets(std::span<const Caret> cs) {
        carets_.insert(carets_.end(), cs.begin(), cs.end());
        merge_carets();
    }
    bool remove_caret_at(u64 at) {
        for (size_t i = 0; i < carets_.size(); ++i)
            if (carets_[i].cursor == at) {
                carets_.erase(carets_.begin() + static_cast<std::ptrdiff_t>(i));
                return true;
            }
        return false;
    }
    // In each_caret(): whether the caret at work now is the primary (outside it, true).
    bool on_primary() const { return active_ < 0 || active_ == primary_at_; }

    // Ranges kept in step with the text (a snippet's tab stops): an insert
    // before one moves it, one inside it makes it longer, and one at its start
    // or its end is the `sticky` one's, the stop being filled in (an empty one
    // there stays before it if it comes before it in the list); what is taken out of one is gone from
    // it. An undo or a redo, or opening a file, drops them all.
    struct Span {
        u64 a = 0, b = 0;
        bool sticky = false;
    };
    std::vector<Span> spans;
    // What a change at the primary replaces, `before` just before it and
    // `after` just after it, as it is at the cursor now (in each_caret()):
    // [first, second), or nothing (both the cursor) where the text there is another.
    std::pair<u64, u64> same_around(std::string_view before, std::string_view after) const;
    // Every caret, the primary among them, in the order of the text; *primary: which it is.
    std::vector<Caret> all_carets(size_t* primary = nullptr) const;
    template <class F>
    void each_caret(F&& f) {
        if (carets_.empty()) return f();
        const size_t step_from = group_depth_ == 0 ? undo_.size() : ~size_t{0};
        const u64 trimmed = trimmed_;
        begin_group();
        work_carets(true, f);
        end_group();
        // (The oldest steps may just have been let go of: the new one starts that much earlier.)
        if (const u64 gone = trimmed_ - trimmed; step_from != ~size_t{0} && step_from >= gone) caret_typing_join(step_from - static_cast<size_t>(gone));
    }
    // The same at every caret but the primary (and any where it is), the
    // primary left as it is: a change made at the primary, made again at
    // the others.
    template <class F>
    void each_other_caret(F&& f) {
        if (carets_.empty()) return;
        begin_group();
        std::erase_if(carets_, [&](const Caret& c) { return c.cursor == cursor_; });
        work_carets(false, f);
        end_group();
    }

    u64 cursor() const { return cursor_; }
    u64 anchor() const { return anchor_; }
    bool has_selection() const { return cursor_ != anchor_; }
    u64 sel_min() const { return cursor_ < anchor_ ? cursor_ : anchor_; }
    u64 sel_max() const { return cursor_ < anchor_ ? anchor_ : cursor_; }

    // Geometry in display columns (tabs expand, wide characters take two).
    u64 line_end(u64 line) const;  // offset of the line terminator, or size()
    u32 col_between(u64 line_start, u64 off) const;
    // The widest line of a text given as its pieces, in display columns.
    // Safe on another thread (the text behind a piece never changes); it
    // gives up early, with what it has, when asked to stop.
    static u64 widest_columns(std::span<const Piece> pieces, u32 tab_width, std::stop_token stop = {});
    // Columns per level of indentation, guessed from the first few thousand
    // lines: the tab width if lines start with tabs, else the commonest
    // step by which the leading spaces of one line exceed the last one's.
    // *tabs: whether lines are indented with tabs (also said of a text
    // with no indentation to go by: a tab is what the Tab key puts in).
    u32 guess_indent(bool* tabs = nullptr, bool* known = nullptr) const;  // (known: an indented line was seen)
    u32 col_of(u64 off) const;
    u64 off_at(u64 line, u32 col, bool nearest = false) const;
    // The next and the previous character: a grapheme cluster, so a letter
    // and the marks on it, or an emoji and what is joined to it, are one.
    u64 next_char(u64 off) const;
    u64 prev_char(u64 off) const;
    bool joins_back(u64 from, u32 before, u32 cp) const;  // (prev_char's rules that look back past one character)

    // Movement. `select` keeps the anchor in place.
    void move_to(u64 off, bool select);
    void left(bool select);
    void right(bool select);
    void up(bool select) { vertical(-1, select); }
    void down(bool select) { vertical(1, select); }
    void vertical(i64 lines, bool select);
    void word_left(bool select);
    void word_right(bool select);
    void home(bool select);
    void end(bool select);
    void doc_start(bool select) { move_to(0, select); }
    void doc_end(bool select) { move_to(buf.size(), select); }
    void select_all();
    void select_word(u64 off);
    void select_line(u64 off);

    // Edits. All of them replace the selection when there is one.
    void insert(std::string_view text);
    // Replaces [start, end) with text, as one undo step. (Undone, the
    // cursor goes back to where it was before, not to the range.) False:
    // the text's guard refused it, and the text is as it was.
    bool replace(u64 start, u64 end, std::string_view text);
    // The whole text made `text`, as one step: only what is between what is
    // the same at both ends is replaced, and the cursor stays by its line.
    // False: it is that already, or it cannot be changed.
    bool become(std::string_view text);
    // An edit someone else made (a shared session's, appshare.cpp): the
    // text changes and every listener hears of it as of any edit, the
    // cursors and marks move with it, but it is no step of this editor's
    // undo: undo goes back through the edits made here, and stops at one
    // the other's edit has overlapped (what came before it is let go of).
    // The text counts as changed since it was saved.
    void apply_remote(u64 off, u64 remove_len, std::string_view text);
    // Whether that would let go of undo steps.
    bool remote_cuts(u64 off, u64 remove_len) const;
    // The text counts as it is saved, the undo history left as it is (a
    // shared file's copy at a guest, whose saving is the host's).
    void mark_clean() { saved_id_ = state_id(); }
    void newline();
    void backspace();
    // In the spaces that start a line: back to the indent level before
    // (Vim's 'softtabstop'), `width` columns a level; else backspace().
    void backspace_indent(u32 width);
    void del();
    void backspace_word();
    void delete_word();
    std::string selection_text() const { return buf.text(sel_min(), sel_max() - sel_min()); }
    bool undo();
    bool redo();
    // Where the text changed in the last undo() or redo(): the first place, if there were several.
    u64 changed_at() const { return changed_at_; }
    // Where the cursor was when the last step there is to undo began (what
    // undo() puts back); 0 if there is none.
    u64 step_cursor() const {
        size_t i = undo_.size();
        if (i == 0) return 0;
        const u64 group = undo_[--i].group;
        while (group && i > 0 && undo_[i - 1].group == group) --i;
        return undo_[i].cursor0;
    }
    // Edits made between begin_group() and end_group() are undone and
    // redone together, as one step (a command that changes several places,
    // everything typed in one go). The calls nest. `from`, if given, is
    // where the cursor counts as having been before them (where the command
    // they are began, before it moved the cursor): undone, they put it there.
    void begin_group(u64 from = ~0ull) {
        if (group_depth_++ > 0) return;
        group_from_ = undo_.size();
        group_cursor_ = from == ~0ull ? from : std::min(from, buf.size());
        if (!undo_.empty()) undo_.back().sealed = true;
    }
    void end_group() {
        if (group_depth_ == 0 || --group_depth_ > 0) return;
        if (undo_.size() > group_from_ + 1) {
            const u64 g = next_group_++;
            for (size_t i = group_from_; i < undo_.size(); ++i) undo_[i].group = g;
        }
        if (!undo_.empty()) undo_.back().sealed = true;
        undo_trim();
    }

    // The edits made since save_point() gave `point`, taken out as if they
    // had never been made (not undone: there is nothing to redo), the cursor
    // back where it was, and a group begun that goes on with the step they
    // were part of: what is made in their place, then end_group(), is undone
    // with the rest of that step, or as one step of its own. (A paste changed
    // for another.) False: nothing done, no group begun; they are not the
    // last edits made any more.
    bool retake(u64 point);

    // The undo tree. An edit made after some undos does not lose what was
    // undone: those steps are kept as a branch, from the place they forked
    // off. Each state the text has been in is one step on from the state
    // it came from; it is named by the number of its last edit (0: the text
    // as it was opened). The first is the text as it was opened, or as far
    // back as the steps kept go.
    struct UndoState {
        u64 id = 0, parent = 0;
        u32 step = 0;         // steps from the start
        i64 when_ms = 0;      // when its last edit was made
        u64 bytes = 0;        // what that step put in and took out
        bool current = false;  // the text is in it now
        bool saved = false;    // and as it was saved
        bool on_path = false;  // undo and redo go through it (the branch the text is on)
    };
    std::vector<UndoState> undo_states() const;
    // Undo in a region alone (Azurite's selective undo): the newest edit
    // whose text, where it is now after the edits made since, meets
    // [start, end) (a deletion: is at a place in it) put back as it was, the
    // edits since kept; as a new edit, so Undo takes it back. 1: one was;
    // 0: none there; -1: none that later edits did not write over.
    int undo_in(u64 start, u64 end);
    // The text brought to that state (by undos and redos, through the
    // branch point): false if there is none so named.
    bool undo_to(u64 id);
    size_t undo_branches() const { return branches_.size(); }
    // The text in every state of the tree, with the document left as it is
    // (UndoTexts, below): taken on the main thread, gone through on any; and
    // one state's (false: there is none so named).
    class UndoTexts;
    UndoTexts undo_texts() const;
    bool undo_text(u64 id, std::string* text) const;
    // The text taken through its states in the order they were made,
    // whatever branch each is on, as Vim's g-, g+, :earlier and :later
    // do: n back (n < 0) or on, counted in states (unit 0), in seconds
    // ('s': to the newest state made at most that long before or after
    // the one it is in), or in saves ('f': to the nth saved state, the
    // text as opened past the first, the newest past the last). False:
    // nowhere to go.
    bool undo_time(i64 n, char unit = 0);
    // All of the undo history, as bytes to keep in a file (no more than
    // `most`: the branches go first, then the oldest steps), and read back.
    // undo_load is for the text it was kept with: the caller makes sure of
    // that; false if it is not one (or not this version's).
    std::string undo_save(size_t most) const;
    bool undo_load(std::string_view blob);

private:
    void before_replace();
    void opened(const std::string& file);  // (after loading: the cursor and history start again)
    enum Kind : u8 { kOther, kTyping, kBackspace, kDelete };
    // One undo step: `cur_len` bytes at `off` are what this step put in the
    // document; `stash` is what it took out. Undo and redo both swap the two.
    struct Edit {
        u64 off = 0;
        u64 cur_len = 0;
        std::vector<Piece> stash;
        u64 cursor0 = 0, anchor0 = 0, cursor1 = 0;
        u64 id = 0;
        u64 group = 0;  // edits with the same number (not 0) are one undo step
        Kind kind = kOther;
        bool sealed = false;
        bool reversed = false;  // stash holds its pieces last-to-first
        i64 when_ms = 0;        // when it was made (the undo tree shows it)
    };
    // Steps undone and then left for an edit made instead: the redo stack
    // they were, forked off the path from the start that `parent` (-1: the
    // one the text is on, undo_ and redo_) has at `depth` edits.
    struct Branch {
        i64 parent = -1;
        size_t depth = 0;
        std::vector<Edit> redo;
    };
    std::vector<Branch> branches_;
    void branch_front(size_t b);  // that branch made the one undo and redo go through
    void branches_prune();        // (the empty ones gone, and the oldest past the most kept)
    // The ids and groups of the edits along a branch's path from the start, in order.
    void branch_path(i64 b, std::vector<std::pair<u64, u64>>* out, std::vector<i64>* when = nullptr, std::vector<u64>* bytes = nullptr) const;

    bool apply(u64 off, u64 remove_len, std::string_view text, Kind kind);
    void swap_edit(Edit& e);
    TextEdit begin_edit(u64 off, u64 remove_len) const;
    void end_edit(TextEdit& e, u64 insert_len);
    u64 word_edge(u64 off, int dir) const;
    u64 cluster_edge(u64 off, u64 limit) const;
    u64 state_id() const { return undo_.empty() ? base_id_ : undo_.back().id; }
    u32 tab_stop(u32 col) const { return (col / tab_width + 1) * tab_width; }

    bool listening() const { return !listeners_.empty(); }
    void merge_carets();
    // f at every caret in the order of the text (at_primary: the primary
    // too), then those that met merged. The carets after the one at work
    // move by what its edits add, all at once: see shift_carets. Typing at
    // 20,000 carets is then not 20,000 moves for each of them.
    template <class F>
    void work_carets(bool at_primary, F& f) {
        carets_.push_back(caret());
        const size_t primary = carets_.size() - 1;
        primary_at_ = static_cast<i64>(primary);
        caret_order_.resize(carets_.size());
        for (size_t i = 0; i < caret_order_.size(); ++i) caret_order_[i] = i;
        std::ranges::sort(caret_order_, [&](size_t x, size_t y) { return carets_[x].cursor < carets_[y].cursor; });
        lazy_begin();
        for (size_t k = 0; k < caret_order_.size(); ++k) {
            const size_t i = caret_order_[k];
            caret_next_ = k + 1;
            carets_[i].cursor += caret_lazy_, carets_[i].anchor += caret_lazy_;
            if (at_primary || i != primary) {
                active_ = static_cast<i64>(i);
                set_caret(carets_[i]);
                f();
                carets_[i] = caret();
            }
            caret_done_max_ = std::max({caret_done_max_, carets_[i].cursor, carets_[i].anchor});
        }
        caret_lazy_on_ = false;
        active_ = -1;
        const Caret p = carets_[primary];
        carets_.pop_back();
        set_caret(p);
        merge_carets();
    }
    void caret_typing_join(size_t from);  // (typing at several carets: a key's step joined to the one before, as one caret's run is)
    void undo_trim();                     // (the oldest steps let go of, past undo_levels)
    void shift_carets(u64 off, u64 remove_len, u64 insert_len);
    void shift_spans(u64 off, u64 remove_len, u64 insert_len);

    std::vector<EditListener*> listeners_;
    u64 cursor_ = 0;
    u64 anchor_ = 0;
    std::vector<Caret> carets_;
    i64 primary_at_ = -1;  // (each_caret: which of carets_ the primary is, for the while)
    i64 active_ = -1;  // (each_caret: the one of carets_ in cursor_ now, which edits do not move)
    // (each_caret's, while it works: the carets in the order worked at, the
    // index of the first not yet worked at, what all those have moved by
    // since it began (wrapping) and the smallest start of each run of them
    // to the end before that, and the largest end of those worked at.)
    std::vector<size_t> caret_order_;
    std::vector<u64> caret_rest_min_;
    size_t caret_next_ = 0;
    u64 caret_lazy_ = 0, caret_done_max_ = 0;
    bool caret_lazy_on_ = false;
    void lazy_begin();
    void lazy_rest_min();
    u32 want_col_ = ~0u;  // column kept across vertical moves
    u64 revision_ = 0, openings_ = 0;
    bool read_own(const char* file);
    u64 opened_revision_ = 0;  // (revision_ as the text was opened: none edited since, while they are the same)
    bool mapped_ = false;      // (opened as a mapping of its file, not read)
    EditLog edits_;
    // Where col_between() last stopped on a long line, to go on from there
    // (the cursor's column is asked for every key and every frame; on a line
    // of millions of columns, walking it from its start each time was most
    // of a key's cost), and an older place at least 4 KB before that one,
    // which Backspace leaves standing. Each holds through edits after it.
    struct ColMemo {
        u64 line_start = ~0ull, off = 0, revision = 0;
        u32 col = 0, tab_width = 0;
    };
    mutable ColMemo col_near_, col_far_;
    u64 next_id_ = 1;
    u64 base_id_ = 0;  // the state with nothing left to undo: 0 the text as opened, else the last step let go of (undo_trim)
    u64 trimmed_ = 0;  // how many edits undo_trim() has let go of
    u64 saved_id_ = 0;
    std::vector<u64> saves_;  // (each state the text was saved in, oldest first: :earlier Nf)
    void note_save() {
        if (saves_.empty() || saves_.back() != saved_id_) saves_.push_back(saved_id_);
        if (saves_.size() > 1000) saves_.erase(saves_.begin());
    }
    bool crlf_ = false;
    std::vector<Edit> undo_;
    std::vector<Edit> redo_;
    std::map<u64, u64> reverted_;  // (undo_in: an edit's id, and the id of the edit that put it back)
    u64 changed_at_ = 0;
    size_t group_from_ = 0;
    u64 group_cursor_ = ~0ull;  // begin_group()'s `from` (~0: none)
    u64 next_group_ = 1;
    int group_depth_ = 0;
};

// The undo tree's steps as they were when this was taken, and the text then:
// what each state's text is made from. The bytes are the buffer's, so a
// thread that goes through it holds the editor's piece_readers meanwhile.
class Editor::UndoTexts {
public:
    // Each state by its id, its text as pieces (`nl` is not counted in them),
    // from the one the text was in back to the first, then on, then the
    // branches; until `see` says false.
    void each(const std::function<bool(u64 id, std::span<const Piece> text)>& see) const;
    // The text the document had.
    std::span<const Piece> now() const { return now_; }

private:
    friend class Editor;
    std::vector<Piece> now_;
    std::vector<Edit> undo_, redo_;
    std::vector<Branch> branches_;
    u64 base_ = 0;
};

}  // namespace blit

#pragma once
// The box that finds things (appfind.cpp draws it): what it is for, what
// is typed, its rows, its fields and toggles, what it last found, and its
// cells. App's (App::find_), lent to the features through
// InputAccess::find_state: finding in the file in front and Search in
// files' files and replacing (FindFeature, appfind.hpp) work on it, the box
// itself is App's.
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_rect.h>

#include "actionrank.hpp"
#include "askanswer.hpp"
#include "buffer.hpp"
#include "finder.hpp"
#include "fuzzy.hpp"
#include "grid.hpp"
#include "regex.hpp"
#include "termtabs.hpp"
#include "textbox.hpp"
#include "vim.hpp"

namespace blit {

struct FindPreview;     // (appfind.cpp: the chosen row's file, read and coloured on a thread of its own)
struct FindPreviewGot;  // (and what it read)

// A search's replace, for a results tab's "Replace in the hits left"
// (appresults.cpp): what is found, what replaces it, and whether by :s's
// rules (\1, &, \n).
struct ResultReplace {
    VimPattern pattern;
    std::string with;
    bool rules = false;
    std::string passed_over;  // (and with no replace too) what the search did not look in: "1 file over 8 MB not searched"
};

// What a list's owner shows of the row chosen (a script's picker): a file
// from a line (from 0; -1: its top), or text in a language, called `path`;
// or `note`, why there is nothing.
struct ListPreview {
    std::string path, text, lang, note;
    i64 line = -1;
    bool given = false;  // `text` is what is shown, not the file
};

struct FindBox {
    // What the box is for (App::kFind*, the same), the toggles
    // (App::kToggle*) and Search in files' scopes (App::kScope*).
    enum : int { kFindNames, kFindText, kFindOpen, kFindSave, kFindFolder, kFindPick, kFindInput, kFindAsk, kFindCommand, kFindFile, kFindAll };
    enum : int { kToggleRegex, kToggleCase, kToggleWord, kToggleKeepCase, kToggleVendor, kToggleSel };
    enum : int { kScopeAll, kScopeChanged, kScopeOpen, kScopeFolder };
    static constexpr u32 kPreviewInks = 16;  // the syntax colours the preview has (the palette's swatch inks)
    static constexpr u32 kInkSwatch = 2, kSwatchInks = kInkSyntaxEnd - kInkSwatch;  // (a list's swatches: inks of the box's palette after the chosen row's muted one)

    int mode = kFindNames;
    std::string typed;
    u32 sel = 0, top = 0;
    int hover = -1;

    // Names and text: the worker, the folder it looks under, the search
    // last asked for and the answer on show.
    std::unique_ptr<Finder> engine;  // made when the box is first opened: it has a thread of its own
    std::string root;
    u64 serial = 0;
    std::shared_ptr<const FindResults> shown;
    // The folder is read again only when it may have changed: another one,
    // other settings, the window came back to the front, or the last reading
    // is a while old. Until then the list there is is searched at once.
    u64 walked_ns = 0;
    bool stale = true;
    FinderOptions walked_opt;
    const FileIndex* unlisted = nullptr;  // (another machine's that could not be listed, and has been asked for again)

    // A path: the folder typed so far (in full, with its slash), what is
    // in it, and of that what the rest of what is typed matches.
    struct Entry {
        enum : u8 { kPlain, kHere, kParent, kNew };
        std::string name;
        bool dir = false;
        u8 kind = kPlain;
        int score = 0;
        u32 index = 0;  // kFindPick: which of the items
    };
    std::string dir, leaf, listed;
    std::vector<Entry> listing, entries;
    u64 save_doc = 0;       // kFindSave: the document a name is wanted for
    std::string copy_from;  // kFindSave: or the file a copy of is to be saved (on another machine, or this one from one)
    bool any_name = false;  // kFindOpen with chose: a name not there is an answer too (where to write: Save the memory shown to)
    bool copy_here = false;  // (that copy on this machine: what is typed is this machine's path)

    // A script's picker (kFindPick) or line to type (kFindInput): what it
    // offers, and the word that says what it is for.
    std::vector<std::string> items;
    std::string prompt;
    std::string question;  // (a list of blit's own: what it asks, in the footer: find_ask_footer)
    bool question_warns = false;  // (or what went wrong getting its rows)
    bool script() const { return mode == kFindPick || mode == kFindInput; }
    // ssh's question (kFindAsk): which, from where, whether it is hidden as
    // typed, and the box that was open before it (to open again after).
    u64 ask_id = 0;
    std::string ask_host;
    // A program's question (git's, ssh's, sudo's, through the askpass), not
    // ssh's connecting; a key's passphrase may be kept in the keychain
    // (Tab), and whether it is to be.
    bool ask_program = false, ask_keep = false, ask_keeping = false;
    // Asked for by blit itself (the Profile tab): what is chosen or typed
    // goes here instead of being opened (a path) or to a script (a line).
    AskTake chose;
    std::function<void(int)> chose_item;  // (a list of blit's own, kFindPick: which of the items)
    std::function<void(std::vector<int>)> chose_marked;  // (one several of whose rows can be taken: find_on_mark)
    // The rows marked (Tab, or Option+M where Tab means something else, or
    // Cmd and a click), in the order they were: Enter takes them all. Kept
    // by what they are rather than by their place, so that they stay marked
    // as what is typed changes; gone when the box shuts.
    struct Mark {
        std::string key;   // what tells it from the others
        std::string path;  // (a file, whole; a list of blit's own: empty)
        std::string rel;   // (Search in files: from the folder searched)
        FindHit hit;       // (and its line)
        int item = -1;     // (a list of blit's own: which of its items)
    };
    std::vector<Mark> marks;
    size_t mark_at(std::string_view key) const {  // (marks.size(): not marked)
        size_t i = 0;
        while (i < marks.size() && marks[i].key != key) ++i;
        return i;
    }
    // Search in files' marked lines as a search's answer (null: none marked):
    // what F4, the quickfix list and a results tab then have.
    std::shared_ptr<const FindResults> marked_hits() const;
    // Search in files: what a search passed over for its size, in words
    // ("2 files over 8 MB not searched"; "" nothing).
    std::string too_big_said(const FindResults& r) const;

    // What is typed, read (fuzzy.hpp): the filters in it, which the footer
    // says; and for Search in files, the text to look for without them.
    std::vector<FuzzyTerm> filters;
    std::string words;
    // "@" or "#" typed first in Go to file or Search everywhere: the symbols
    // of the file in front, or the project's, have been asked for (the sign;
    // 0: not), and what the list says until they come, or why none do. Their
    // list, when it opens, has what was typed after the sign, and Backspace
    // with nothing left there goes back to the finder it came from.
    char sigil = 0;
    std::string sigil_note;
    int back_to = -1;
    // The last finder shut ("Reopen the last finder"): its kind, what was
    // typed and the row it was on; a list of blit's own with its rows and
    // what choosing one does (one whose rows come as it is typed asks again).
    struct Last {
        int mode = -1;
        std::string typed, prompt;
        u32 sel = 0, top = 0;
        std::vector<std::string> items, notes, reasons;
        std::vector<bool> heads;
        std::function<void(int)> chose_item;
        std::function<void(const std::string&)> typed_changed;
        std::function<void(std::vector<int>)> chose_marked;
        std::function<bool(SDL_Keycode)> on_alt;
        bool as_given = false;
    };
    Last resume;
    std::function<void(const std::string&)> typed_changed;  // (one whose rows come as it is typed: find_live_items)
    bool as_given = false;  // (and its rows shown as they come, in their order: find_live_rows)
    std::string waiting;    // (a list whose rows are on their way: what its empty box says meanwhile, find_wait)
    std::function<void(const std::string&)> on_tab;  // (a line to type whose Tab completes it: find_on_tab)
    AskTake chose_typed;  // (a list of blit's own that takes what is typed when no row has it: find_take_typed)
    std::string typed_asked;
    // A list of blit's own whose rows are tried out as the choice moves
    // (find_preview_item): the row last tried, and what Esc puts back.
    std::function<void(int)> moved;
    std::function<void()> cancelled;
    // A list that is a tree (find_on_side): Right and Left on a row, with
    // nothing typed, open it a level or close it. True: it was.
    std::function<bool(int, bool)> on_side;
    int moved_at = -1;
    u64 into_pane = 0;  // Go to file for a split just made (find_for_split): what is chosen opens there
    // The command search (kFindCommand): each command's keys and what is
    // searched (its name and its keys, in words), and whether the next keys
    // pressed are to be looked up rather than acted on.
    std::vector<std::string> item_keys, item_search, item_syms;  // (item_syms: the keys as the box shows them, ⇧⌘P)
    std::vector<u32> item_ids;
    std::vector<ActionPlace> item_places;  // (where each goes among the rest, and why; empty: in their own order)
    bool capture = false, chord_query = false;  // (and whether what is typed is keys pressed)
    std::string chord_note;  // (keys looked up that are not the editor's in the tab in front: whose, and the command's key that works)
    bool drop_text = false;  // (the text a key looked up brings is not typed too)
    bool drop_option = false;  // (nor the character Option and a letter types, after a toggle: "®")
    bool secret = false;
    // The box a question came over, whole: what it was for, what is typed and
    // what choosing does (App::find_hold), put back once that is answered.
    struct Held {
        int mode = 0, back_to = -1;
        std::string typed, prompt, question, waiting, copy_from;
        u32 sel = 0, top = 0;
        bool question_warns = false, any_name = false, as_given = false, copy_here = false, secret = false, all = false;
        bool replacing = false, in_with = false, with_all = false, in_globs = false, globs_all = false, show_first = false, in_sel = false, pv_own = false, pv_tall = false;
        u64 into_pane = 0, file_doc = 0, file_from = 0, sel_lo = 0, sel_hi = 0;
        int moved_at = -1;
        std::vector<std::string> items, item_notes, item_reasons;
        std::vector<bool> item_heads;
        std::vector<u8> swatch;
        std::vector<Mark> marks;
        AskTake chose, chose_typed;
        std::function<void(const std::string&)> typed_changed, on_tab;
        std::function<void(int)> chose_item, moved;
        std::function<void(std::vector<int>)> chose_marked;
        std::function<void()> cancelled;
        std::function<bool(int, bool)> on_side;
        std::function<bool(SDL_Keycode)> on_alt;
        std::function<std::string(const std::string&)> filter_by;
        // (A script's own: it hears that nothing was chosen if this does not come back.)
        bool script() const { return (mode == kFindPick || mode == kFindInput) && !chose && !chose_item; }
    };
    std::optional<Held> held;
    Held now() const;  // (the box as it is)
    // An answer being given: the box it was typed in, whole, for the same
    // question again if it will not do (App::find_give), and what takes the
    // answer back out of those kept.
    struct Given {
        Held box;
        u64 typed_times = 0;  // (App::typed_times_ then: the user types elsewhere since)
        std::function<void()> take_back;
        Given() = default;
        Given(const Given&) = delete;
        Given& operator=(const Given&) = delete;
        ~Given();  // (a secret typed in it: not left behind)
    };
    std::shared_ptr<Given> giving;
    bool path() const { return mode == kFindOpen || mode == kFindSave || mode == kFindFolder; }

    // Go to file with nothing typed: the files open (the one in front
    // last), then those opened lately, each kind under its heading. What is
    // looked for is what is typed without the line (and column) on its end.
    struct Near {
        enum : u8 { kFile, kSymbol, kCommand, kSetting, kNote };
        std::string heading;  // a heading's words; empty: a row (kNote: why a kind is missing, never chosen either)
        std::string full, name, folder;  // (Search everywhere's other kinds: the name, and in folder what it is)
        u8 kind = kFile;
        u32 index = 0;  // (a symbol's or a command's)
        u32 pin = 0;    // (a pinned file: its number, from 1)
    };
    std::vector<Near> near;
    // Search everywhere (kFindAll): its rows are near, each kind under its
    // heading; the settings that have what is typed (the commands are in
    // entries), and whether a key has moved the choice off the first row.
    std::vector<Entry> settings_found;
    bool moved_all = false;
    std::string query;
    u64 go_line = 0, go_col = 0;  // (from 1; 0: none)
    bool nearby() const { return mode == kFindNames && query.empty() && !go_line && typed != ":" && !near.empty(); }
    bool line_only() const { return mode == kFindNames && query.empty() && (go_line || typed == ":"); }  // (":" alone: the status bar's Ln, Col)
    bool everywhere() const { return mode == kFindAll; }
    bool sections() const { return nearby() || everywhere(); }  // (the rows are near's, under headings)
    bool heading(size_t i) const {
        if (sections()) return i < near.size() && !near[i].heading.empty();
        return mode == kFindPick && i < entries.size() && entries[i].index < item_heads.size() && item_heads[entries[i].index];
    }
    // A list of blit's own: which items are headings (find_headings), what
    // Option and a key do there (find_on_alt), and the part of what is typed
    // its rows are matched with (find_filter_by).
    std::vector<bool> item_heads;
    std::function<bool(SDL_Keycode)> on_alt;
    std::function<std::string(const std::string&)> filter_by;

    // What was looked for before, kept for each box (App::find_kept,
    // appcmduse.cpp): Option+Up and Option+Down in a field go through it.
    // What the box opened with is looked for only once a key goes to a match.
    std::string opened_with;
    bool used = false;      // (a match gone to, or replaced)
    bool has_kept = false;  // (there is something to bring back: the footer says how)

    bool beside = false;  // what is chosen opens in the split to the right (Cmd+Enter)
    bool all = false;     // what is typed is selected: typing replaces it

    // Finding in the file in front (kFindFile), and replacing there and in
    // files (kFindText): the toggles (kept from one opening to the next),
    // the second field, and what is typed read as a pattern.
    bool regex = false, exact = false;
    bool word = false;       // whole words only (Option+W)
    bool keep_case = false;  // replacing: what replaces a match takes its case (Option+P: foo to bar, Foo to Bar, FOO to BAR)
    // Search in files: which files. The globs in a third field, In files
    // (Option+G shows it: "*.cpp src/ !test/"), the scope (Option+S: every
    // file, the changed ones, the open ones, a folder) and vendored code
    // left out (Option+V); each kept from one search to the next.
    bool globs_on = false, in_globs = false, globs_all = false;
    std::string globs;
    int scope = kScopeAll;
    std::string scope_folder;  // (kScopeFolder: from the folder searched, with its slash)
    std::string scope_tree;    // (kScopeFolder: in a commit or an image, that one's top; "": in the project)
    bool vendor_out = false;
    std::string scope_note;    // (why the scope has no files: not a git repository)
    // (The changed or open files as last listed, and the open files' texts:
    // the same lists kept while nothing in them changes, so that a search
    // typed onto another is still narrowed to the files that one found.)
    std::shared_ptr<const std::vector<std::string>> scope_only;
    std::shared_ptr<const std::vector<std::pair<std::string, std::string>>> scope_texts;
    std::string scope_texts_key;
    u32 keep_case_col = 0;   // where "Ab" is drawn in the Replace with row (0: not drawn)
    bool replacing = false;  // "Replace with" is there
    bool in_with = false;    // and has the keyboard
    std::string with;
    bool with_all = false;   // what is in it is selected
    Vim::Pattern pattern;    // what is typed, read (kFindFile; kFindText's lines lit and previewed)
    u64 file_doc = 0, file_from = 0;  // kFindFile: the document, and where its cursor was when the box opened
    // Only in the selection (Option+L): what was selected when the box
    // opened (a match chosen is selected in its place), its end moved as
    // matches in it are replaced. Off again each time the box opens.
    bool in_sel = false;
    u64 sel_lo = 0, sel_hi = 0;
    // The part of a text of `size` bytes that is searched: a match starts in
    // [lo, top) and ends at `end` at the latest. (After the line break that a
    // selection of whole lines ends with, nothing starts.)
    struct Part {
        u64 lo, top, end;
    };
    Part part(const Buffer& text) const;
    // The match on show, selected in the document, and the text it was found in.
    RegexMatch cur{};
    u64 cur_rev = ~0ull;
    bool cur_ok = false;
    // Where the matches in the file start ("3 of 12"), for the text and pattern they were counted for.
    std::vector<u64> starts;
    bool starts_capped = false, counted = false;
    u64 starts_key = 0;
    Vim::Pattern last_file;  // what kFindFile looked for last (Cmd+G with the box shut)
    // Finding in a terminal (kFindFile with its tab in front): its stored
    // lines as they were at the last key typed in the box, searched in
    // place of a file's text (taken again, as keys are typed, only if they
    // have changed); a count that goes up each time they are; and where
    // each match counted ends, to light them.
    TermLines term;
    Buffer term_text;
    u64 term_rev = 0;
    std::vector<u64> ends;
    // Replacing in files: the question asked first.
    bool asking = false;
    bool show_first = false;     // Cmd+Enter with "Replace with" there shows each change in a tab, to be ticked (apprefactor.cpp)
    u64 ask_hits = 0, ask_files = 0;
    u32 toggle_col = 0;  // where ".*" is drawn in the field ("Aa" three columns on, "W" six, and finding in a file "Sel" eight)
    bool toggle_sel = false;  // ("Sel" is drawn too)
    u32 fields() const { return 1 + (replacing && (mode == kFindText || mode == kFindFile) ? 1 : 0) + (globs_shown() ? 1 : 0); }
    bool globs_shown() const { return mode == kFindText && (globs_on || !globs.empty()); }
    u32 globs_row() const { return fields() - 1; }
    bool file() const { return mode == kFindFile; }
    // Search in files: what was last searched for (it is there again the
    // next time), and the hits last shown, to go through without the box
    // (find_step): which of them was last gone to (-1: none yet).
    std::string last_text;
    std::shared_ptr<const FindResults> last;
    i64 last_at = -1;
    void keep_hits() {  // (the hits on show, as the box shuts or turns to something else: from the first, unless one was chosen; those marked alone, if any are)
        std::shared_ptr<const FindResults> some = mode == kFindText ? marked_hits() : nullptr;
        if (!some && (mode != kFindText || !shown || !shown->text || shown->hits.empty() || shown == last)) return;
        last = some ? some : shown;
        last_at = -1;
        last_pattern = pattern;  // (and what replaces them: a results tab's replace)
        last_with = with;
        last_replacing = replacing;
        last_regex = regex;
    }
    Vim::Pattern last_pattern;
    std::string last_with;
    std::string where_text() const;  // (Search in files: where it looks, for the footer)
    bool last_replacing = false, last_regex = false;

    // The preview of the chosen row's file (FindPreview): its reader, what
    // was last asked of it and what it gave, and the palette's inks for
    // its syntax colours (by style; 0: plain).
    std::shared_ptr<FindPreview> preview;
    std::shared_ptr<const FindPreviewGot> pv;
    u64 pv_serial = 0;
    std::string pv_path;
    i64 pv_line = -2;
    std::string pv_note;  // (no file to read: why, in place of its lines)
    bool pv_own = false;  // a list whose preview its owner gives (App::find_preview_given), row by row
    bool pv_tall = false;  // (under the rows, it takes more of a window that has the height)
    std::shared_ptr<const ListPreview> pv_given;  // (what it gave last)
    u32 pv_given_rows = 0;  // so many rows of it have been asked for (0: not yet)
    std::vector<u8> pv_ink;
    float pv_rgb[kPreviewInks][4] = {};
    const FindPreviewGot* pv_inked = nullptr;
    u64 pv_theme = ~0ull;
    u32 list_cols = 0;  // the rows' columns, with a preview beside them (0: the box's)
    std::vector<u16> code_from;  // (each row's: where what is in the code font starts, Popup::code_from)
    std::vector<u16> right_from;  // (and its note or keys at the right, Popup::right_from)
    u32 pv_rows = 0;    // the preview's rows (beside: the list's; under it, its own)
    bool pv_beside = false;

    // The cells, and what they were made from.
    TextBox box;
    SDL_Rect rect{};
    u32 list_rows = 0;
    std::string foot;  // (what the footer says, whole)
    u64 state = 1, drawn = 0;
    u32 drawn_font = ~0u, drawn_cap = 0, drawn_rows = 0;
    u32 seen_cols = 0;  // the widest it has needed since it opened: it grows to fit, and does not shrink back and forth as rows come and go
    float tones[8][4] = {};
    float palette[32][4] = {};  // the theme's inks, the chosen row's muted (kInkChosenMuted) and the swatches' (kInkSwatch on)
    u64 palette_gen = ~0ull;    // the theme they were made from
    // A list of blit's own with a colour before each row (find_swatches):
    // each item's swatch, as an ink (0: none), and the colours of those inks.
    std::vector<u8> swatch;
    std::vector<std::string> item_reasons;  // (find_reasons: why each row is where it is, said under the list while it is chosen)
    std::vector<std::string> item_notes;  // (a list of blit's own, find_notes: a muted word at the right of each row, where a command's keys go)
    float swatch_rgb[kSwatchInks][4] = {};
    void touch() { ++state; }

    size_t count() const {
        if (mode == kFindFile || sigil) return 0;
        if (sections()) return near.size();
        if (line_only()) return 0;
        if (mode == kFindNames || mode == kFindText) return shown ? shown->hits.size() : 0;
        return entries.size();
    }

    static Vim::Pattern pattern_of(const FindBox& f);  // what is typed, read as a pattern with the toggles
};

}  // namespace blit

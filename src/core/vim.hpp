#pragma once
// Modal editing, the way Vim and Neovim do it: Normal, Insert, Replace,
// Visual, Visual Line and Visual Block modes and a command line, with counts, operators,
// motions, text objects, registers, marks, macros, search and "." to
// repeat. The keys are Neovim's defaults.
//
// This is all on top of Editor (a cursor between characters, replace a
// range, undo) and knows nothing of windows or of SDL: keys come in as
// VimKey, and what is not the text's business (save, close, another split)
// goes out as a VimRequest for the application to carry out.
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "editor.hpp"
#include "structedit.hpp"
#include "vimpattern.hpp"
#include "regex.hpp"

namespace blit {

// How a language's lines open and close a level of indentation, for
// Enter and o, and for a closer typed at the start of a line (in Insert
// mode, or without Vim). The words are between spaces.
struct IndentRules {
    bool brackets = false;      // a line that ends in ( [ or { opens a level; one that starts with ) ] or } closes one
    bool colon = false;         // a line that ends in ":" opens one (Python)
    const char* first = "";     // words that open a level when they start a line
    const char* last = "";      // and when they end one
    const char* anywhere = "";  // and wherever they are in it (Lua's function), unless it ends in a closer
    const char* closers = "";   // words that close one when they start a line
    const char* enders = "";    // words whose line is the last of its level (Python's return)
    // C's family: "if (x)", "for (...)", "while (...)", "else", "do" with no
    // brace open a level for the one statement under them (a "{" alone on
    // the next line goes back to theirs), and a label, "public:", "case 1:",
    // "default:", goes as far out as its block and opens a level for what
    // comes under it.
    bool c_like = false;
};

// The rules at work, in Vim's Insert mode and without Vim. `unit` is a
// level of indentation (a tab, or so many spaces), `marker` what starts a
// comment (one at the end of a line is not its code).
//
// How far in the line after `line` starts: a level further than `indent`
// (that line's) if its code up to `end` opens one, a level less if it ends
// its level (Python's return).
std::string indent_after(const IndentRules& r, const Editor& ed, u64 line, u64 end, std::string indent, std::string_view unit, std::string_view marker);
// Whether `ch`, a sign or a blank typed at `sign`, makes a closer of the
// start of its line: it is "}" there, or it comes after "end" or "else"
// there. (It reads only the few bytes before the sign.)
bool closer_typed(const IndentRules& r, const Editor& ed, u64 sign, u32 ch);
// How far in a line that starts with a closer goes (*want), if that is
// further out than it is: a level out from the code line above, or as far
// in as that line if it opened the level.
bool closer_indent(const IndentRules& r, const Editor& ed, u64 line, std::string_view unit, std::string_view marker, std::string* want);
// That done to the line, the cursor and `follow` (a place, if given)
// moving with its text. True if it moved.
bool indent_closer(const IndentRules& r, Editor& ed, u64 line, std::string_view unit, std::string_view marker, u64* follow = nullptr);

struct VimKey {
    enum : u8 { kChar, kEsc, kEnter, kBackspace, kTab, kLeft, kRight, kUp, kDown, kHome, kEnd, kPageUp, kPageDown, kDelete };
    u8 kind = kChar;
    u32 ch = 0;         // kChar: the character (for a Ctrl combination, the letter in lower case)
    bool ctrl = false;
};

struct VimRequest {
    enum : u8 {
        kSave,        // :w   (then_close: :wq, :x, ZZ)
        kSaveAll,     // :wa  (then_close: :wqa, :xa)
        kClose,       // :q, ZQ, <C-w>c  (force: without asking about changes)
        kQuitAll,     // :qa
        kOpen,        // :e FILE (n 1: gf, the name under the cursor)
        kTab,         // n: +1 the next tab, -1 the one before; 0 a new one; arg "first" or "last": that one
        kSplit,       // n: 0 to the right, 1 below, showing the file (or arg); 2, 3 the same with an empty one (:vnew, :new)
        kFocus,       // n: 0 left, 1 right, 2 up, 3 down: the keyboard to that split
        kScroll,      // n: the line to bring to the top of the view
        kDefinition,  // gd
        kHover,       // K
        kBack,        // <C-o>
        kNoHighlight, // :noh
        kDiagnostic,  // ]d [d: n diagnostics on (or back); arg "first" or "last": ]D [D
        kFind,        // :find NAME (n 0) and :grep WORDS (n 1): the box that finds files and text, with that typed
        kEx,          // a command that is not Vim's own (:lua, :set, a script's): name, arg, force for "!", the lines if ranged
        kReferences,  // grr: the references to the name at the cursor
        kPlaces,      // gD (n 2: the declaration), gy (n 1: the type definition)
        kOutline,     // gO: the file's outline
        kFormat,      // gq: the lines line0 to line1, formatted by the language server
        kFold,        // zc zo za (n 0, 1, 2: the fold at the cursor closed, opened, switched), zM zR (n 3, 4: all closed, all opened)
                      // zf zF (n 5: a fold of one's own made of lines line0 to line1), zd zE (n 6, 7: the one at the cursor, every one, taken away)
        kReload,      // :e!: the file read again, its changes here dropped
        kCommand,     // gS gL gX gC: a command of the editor's, by its name (arg; kVimCommands)
        kLink,        // gx: the link at the cursor (arg: the address or name written there, if any)
        kAlternate,   // <C-^>, :e #, :b#: the file shown here before this one (n: the count, 0 none)
        kShell,       // :!CMD (arg; ranged: the lines line0 to line1 filtered through it, their text in `name`), the ! operator
        kChange,      // ]c [c: n git changes on (or back)
        kRename,      // grn: the name at the cursor renamed, everywhere the language server knows it
        kActions,     // gra: the fixes and refactorings at the cursor, in a menu
        kCmdWindow,   // q: q/ q? and <C-f> on the command line: the command-line window, for kind n (':' '/' '?'), arg what was typed so far
        kGlobalMark,  // 'A `A: a mark with a capital letter set in another file (arg the letter; n 1: to its line's first character), global_mark says where
    };
    u8 kind = 0;
    std::string arg;
    i64 n = 0;
    bool force = false, then_close = false;
    std::string name{};
    u64 line0 = 0, line1 = 0;  // from 0
    bool ranged = false;
};

// The editor's daily commands that have keys in Normal mode: g and a
// capital Vim and Neovim leave free (the rest are in the command search).
struct VimCommandKey {
    char key;  // after g
    std::string_view title;
};
inline constexpr VimCommandKey kVimCommands[] = {
    {'S', "Git: Stage the change at the cursor"},
    {'L', "Git: The file's history"},
    {'X', "Run the tests"},
    {'C', "Reconnect to the servers that dropped"},
    {'B', "Flash the board"},
    {'W', "Open the last run's waves"},
    {'1', "Go to pinned file 1"},
    {'2', "Go to pinned file 2"},
    {'3', "Go to pinned file 3"},
    {'4', "Go to pinned file 4"},
};

// An edit of the code's structure (Vim::structure, below).
enum class StructEdit : u8 { kNext, kPrevious, kSplit, kBlock, kUnblock, kFormat };

class Vim final : public EditWatch {
public:
    enum Mode : u8 { kNormal, kInsert, kReplace, kVisual, kVisualLine, kCommand, kVisualBlock };
    enum : u32 {
        kHandled = 1,  // the key was Vim's
        kTyped = 2,    // and put text into the document: typed() says what
    };

    // One key. In Insert mode a key that is not Vim's comes back as 0, for
    // whoever would have had it otherwise.
    u32 feed(Editor& ed, const VimKey& k);
    // Keys in Vim's own notation: "dw", "3j", "<Esc>", "<CR>", "<C-r>",
    // "<BS>", "<lt>" for a "<". For tests and for mappings.
    void keys(Editor& ed, std::string_view notation);

    Mode mode() const { return mode_; }
    bool visual() const { return mode_ == kVisual || mode_ == kVisualLine || mode_ == kVisualBlock; }
    // Visual Block mode's rectangle: lines line0..line1 and display columns
    // [col0, col1). False in any other mode.
    bool block(const Editor& ed, u64* line0, u64* line1, u32* col0, u32* col1) const;
    bool pending() const { return op_ != 0; }  // an operator waits for its motion
    // The bytes Visual mode has selected, [lo, hi).
    void visual_range(const Editor& ed, u64* lo, u64* hi) const;
    // What the bottom line of the window says: the mode, the command line
    // being typed, or the last message. And at its right: the keys of the
    // command under way.
    std::string status() const;
    std::string showcmd() const;
    // Where the command line's cursor is, in the cells status() takes up (a wide character two, a mark none); -1 when no command line is open.
    int status_cursor() const;
    const std::string& typed() const { return typed_; }
    // A count typed before the keys of a mapping (0: none), and dropping it
    // with whatever else of a command was under way.
    u32 count() const { return counted_ ? count_ : 0; }
    void cancel() { clear_pending(); }
    // The next key is the character a command waits for (after f, r, m, ",
    // q, @, and Ctrl-R, Ctrl-V or Ctrl-K in Insert mode): no mapping applies to it.
    bool awaiting_char() const {
        return await_ == kFindChar || await_ == kReplaceChar || await_ == kRegisterName || await_ == kMarkSet || await_ == kMarkJump || await_ == kMacroStart ||
               await_ == kMacroPlay || await_ == kInsertRegister || await_ == kInsertLiteral || await_ == kInsertDigraph || await_ == kSurroundAdd || await_ == kSurroundName ||
               await_ == kSurroundDelete || await_ == kSurroundChange || await_ == kSurroundChangeTo || await_ == kJumpChars;
    }
    // Normal mode with no command begun.
    bool idle() const { return mode_ == kNormal && !op_ && !counted_ && !reg_ && await_ == kNothing; }
    // Runs a command line, as typed after ":" (for scripts).
    void ex(Editor& ed, std::string_view line) { run_command(ed, std::string(line)); }
    std::vector<VimRequest> take() { return std::exchange(requests_, {}); }
    // What :reg and :marks list (only those named in `which`, if any), a line each, a heading first.
    std::vector<std::string> registers_list(std::string_view which) const;
    // The command line's history (kind ':') or the searches' ('/' or '?':
    // both kinds), the oldest first.
    std::vector<std::string> history_of(char kind) const;
    std::vector<std::string> marks_list(const Editor& ed, std::string_view which) const;
    std::vector<std::string> changes_list(const Editor& ed) const;  // :changes

    // What a project keeps of Vim from one run to the next (its state file,
    // appsession.cpp): the registers, the macros, the command line's and
    // search's history, and the marks as places in files. `where` gives a
    // document's file and the line and byte in it of an offset (false: it has
    // no file, and its marks are not kept).
    using MarkWhere = std::function<bool(u64 buffer, u64 off, std::string* path, u64* line, u64* col)>;
    std::string state_text(const MarkWhere& where) const;
    // A state file read: what it has takes the place of what there is. Its
    // marks are given to each file's document as it comes in front (marks_for).
    void state_take(std::string_view text);
    // The marks kept for the file `path`, given to its document (`off`: a
    // line and a byte in it as an offset there).
    void marks_for(u64 buffer, const std::string& path, const std::function<u64(u64 line, u64 col)>& off);
    // A document closed: its marks kept by its file, for when it is opened
    // again; what was shelved for it (jumps, changes) let go.
    void marks_away(u64 buffer, const MarkWhere& where);
    // A mark with a capital letter (one in all the files, as Vim's are):
    // the document it is in and where (`buffer`, `off`), else the file a
    // closed one is kept for (`path`, its line and byte, `buffer` 0).
    bool global_mark(char c, u64* buffer, u64* off, std::string* path, u64* line, u64* col) const;

    // Another document comes to the front. suspend() is for the one that
    // was there (Insert mode ends in it); forget() instead, if it has gone;
    // then resume() for the new one, in Normal mode.
    void suspend(Editor& ed);
    void forget();
    void resume(Editor& ed);
    // A selection made with the mouse becomes Visual mode; a plain click
    // leaves it.
    void adopt_selection(Editor& ed);
    // Where Visual mode began (each of several carets has its own: the
    // application keeps them, and puts each back before that caret's key).
    u64 visual_start() const { return vstart_; }
    void set_visual_start(u64 at) { vstart_ = at; }
    // (kept: an error said is kept for :messages too; false for one that is there already.)
    void say(std::string message, bool kept = true) {
        if (kept) message_ = std::move(message);
        else message_.text = std::move(message);
    }
    const std::string& message() const { return message_.text; }
    // The errors said since the application last took them (E492 and the
    // like), for :messages.
    std::vector<std::string> take_errors() { return std::exchange(message_.errors, {}); }
    // The cursor to another place in the document, as a jump (<C-o> comes back).
    void jump(Editor& ed, u64 off);
    // Whether the cursor has jumped (a search, G, %, a mark) since the
    // application last asked: the view shows where it went a third of the
    // way down, rather than at the edge it came in at.
    bool take_jumped() { return std::exchange(jumped_, false); }
    // And whether that was to a mark (' and `).
    bool take_marked() { return std::exchange(marked_, false); }
    // Set: the application keeps the jump list, across files. It hears where each long move starts, and <C-o> and <C-i> ask it (kBack, n back or forward).
    std::function<void(u64 from)> on_jump;
    // Marks, the jump list and the like stay with their text when it
    // changes: the document in front has its Editor::watch set to this.
    void edited(u64 start, u64 old_end, u64 new_end) override;

    // What Vim needs to know of its surroundings, set before feed().
    u64 view_top = 0;    // the first line on screen
    u32 view_rows = 24;  // how many lines fit
    u64 buffer_id = 0;   // marks belong to a document
    bool read_only = false;
    std::string read_only_why;  // (what a refused change says, in place of E21: vendored code)
    std::string shift = "    ";  // what > puts before a line and < takes away
    // Vim's 'ignorecase' and 'smartcase': a search typed finds either case,
    // unless (with smart_case) it has a capital in it. \c and \C still decide.
    bool ignore_case = false, smart_case = false;
    // What goes before and after a line to make a comment of it (gc): "// "
    // and "", or "<!-- " and " -->". Both empty: the language has none.
    void toggle_comment(Editor& ed, u64 line0, u64 line1);  // gc over those lines (the App's Cmd+/ too, with no modes)
    std::string comment_left, comment_right;
    // How its lines indent (none: each new line as far in as the one before).
    const IndentRules* indent_rules = nullptr;
    // Whether a command whose name starts with a capital is a script's
    // (it is then asked for with kEx, even if Vim has one of that name).
    std::function<bool(std::string_view)> has_user_command;
    // What p and P do to what they put: whole lines moved in or out to the
    // cursor's line's indentation (]p does it always), and prompts taken off
    // (Python's >>> and ... when `paste_python`, a shell's $).
    bool paste_reindent = false, paste_prompts = true, paste_python = false;
    std::function<std::string()> clipboard_get;
    std::function<void(const std::string&)> clipboard_set;
    // Vim's 'clipboard' (editor.clipboard): what y, d, c and p with no
    // register use besides "": 1 "* (unnamed), 2 "+ (unnamedplus), 3 both.
    // p takes the clipboard's text when it is not what was last put there.
    u8 clipboard = 0;
    // "* where there is a PRIMARY selection (Linux): else it is the clipboard, as "+ is.
    std::function<std::string()> primary_get;
    std::function<void(const std::string&)> primary_set;
    // What a register holds.
    struct Register {
        std::string text;
        bool linewise = false;
        bool blockwise = false;  // a rectangle: its lines go side by side with the text, not between
    };
    // Told of each yank (the clipboard history keeps them).
    std::function<void(const Register&)> on_yank;
    // Told of each put (p, P, ]p, one over a selection ...), once it is made:
    // what went in, the editor's save_point() before it, and how to make it
    // again at the same place with something else (`fit`: lines moved to
    // where that place is indented), the text there as it was before it.
    using PutAgain = std::function<void(Editor& ed, const Register& what, bool fit)>;
    std::function<void(const Editor& ed, u64 point, const std::shared_ptr<const Register>& what, PutAgain again)> on_put;
    // [y and ]y: what was just put changed for the copy so many before it (or
    // after). False: there is none, or nothing was just put.
    std::function<bool(i64 by)> put_other;
    // A register given text (from the clipboard history): it and "" hold it.
    void set_register(char name, std::string text, bool linewise, bool blockwise = false);
    // The macros recorded (q), by name, each as its keys in Vim's notation;
    // and one's keys put in place of what it had (none: it is forgotten).
    // Line breaks in the keys are left out (a macro's Enter is <CR>). False,
    // with why: they are not all keys a macro can hold; it is as it was.
    std::vector<std::pair<char, std::string>> macros() const;
    bool set_macro(char name, std::string_view keys, std::string* why);
    // The word that pairs with one at `at` (SystemVerilog's begin and end,
    // module and endmodule): % goes to where it starts.
    std::function<bool(u64 at, u64* to)> word_mate;
    // The count-th pair of such words around `at` (1: the innermost), each
    // word's start and end: aB and iB take it where it is nearer in than
    // the braces around.
    std::function<bool(u64 at, u32 count, u64* open, u64* open_end, u64* close, u64* close_end)> word_block;
    // The definitions the syntax tree knows of around the window and the
    // cursor (functions, classes), in the order they start: af, ic, ]m.
    // `kind` as a language server's symbols have it (12 a function, 6 a
    // method, 5 a class...).
    struct Scope {
        u64 start = 0, end = 0, name_at = 0;
        u8 kind = 0;
    };
    std::function<void(std::vector<Scope>*)> scopes;
    // The syntax tree's nodes around the bytes [lo, hi), the smallest
    // first, each larger than the one before (an and in, Neovim's).
    std::function<bool(u64 lo, u64 hi, std::vector<std::pair<u64, u64>>*)> nodes_around;
    // The blocks of statements around a byte as the tree has them (g) and
    // g( on a statement), and the facts of the language's text that the
    // edits by structure go by (structedit.hpp; never null).
    std::function<bool(u64 at, std::vector<CodeStatements>*)> statements;
    // The bytes that are one text of code with the one at `at` (a cell of a
    // note's, whose code its prose is not); false: all of it.
    std::function<bool(u64 at, u64* lo, u64* hi)> code_around;
    // Enter in Insert mode where a line's start means something (a Markdown
    // list's item, a quote): the next line made with it by the application,
    // the cursor put on it, `from` where the text first changed. False: it
    // is an Enter as any other.
    std::function<bool(Editor& ed, u64* from)> prose_enter;
    // Every fold there is, open or shut, by its first and last lines (from
    // 0; a shut one's are both its first): zj zk [z ]z.
    std::function<void(std::vector<std::pair<u64, u64>>*)> folds;
    const CodeStyle* code = &code_style({});
    // The edits by structure as Normal mode's keys do them, for a caller
    // with no modes: g) and g( (count places on), g| (a list split or
    // joined), ysse (a block, with `header` where the language's has one,
    // around the bytes [lo, hi)'s lines), dse, and a string that takes
    // values made of [lo, hi) or, with nothing there, of the string at the
    // cursor or the word. One step to undo. False: message() says why not.
    bool structure(Editor& ed, StructEdit what, u32 count = 1, u64 lo = 0, u64 hi = 0, std::string_view header = {});
    // What makes the string at the cursor one that takes values: cs"F or its like; else the word there: ysiwF.
    std::string format_keys(const Editor& ed) const;

    // The search pattern whose matches are to be shown (hlsearch), or empty.
    // A pattern with nothing special in it is looked for as text (the
    // fastest way); any other is a regular expression (regex.hpp).
    using Pattern = VimPattern;  // (vimpattern.hpp)
    const Pattern& highlight() const {
        static const Pattern none;
        return highlight_on_ ? pattern_ : none;
    }
    const Pattern& searched() const { return pattern_; }  // the last search's (n's), shown or not
    // The next place the pattern is, from `from` (not at it), or ~0. No more
    // than `reach` bytes are looked at, wrapping round included. *m, if
    // given, gets the whole match.
    static u64 find(const Buffer& buf, const Pattern& p, u64 from, bool forward, bool wrap, bool* wrapped = nullptr, u64 reach = ~0ull, RegexMatch* m = nullptr);
    // Calls hit(at) with the start of each match that starts in [lo, hi), in
    // order (overlapping ones too), until it returns true; returns where
    // that was, or ~0.
    static u64 each_match(const Buffer& buf, const Pattern& p, u64 lo, u64 hi, const std::function<bool(u64)>& hit);
    // The matches that start in [lo, hi) one after another, none inside
    // the one before, as :s and the highlighting take them (with
    // per_line, only the first on each line), until fn returns false.
    static void each_whole(const Buffer& buf, const Pattern& p, u64 lo, u64 hi, bool per_line, const std::function<bool(const RegexMatch&)>& fn);
    static void each_whole(std::string_view text, const Pattern& p, u64 lo, u64 hi, bool per_line, const std::function<bool(const RegexMatch&)>& fn);
    // What is typed, as Vim's / reads it.
    static Pattern parse_pattern(std::string_view typed, const std::string& last_sub = {});
    // What a box that finds things reads: a regular expression (`regex`) or
    // text as it stands; with smart case, as typed when it has a capital,
    // else in either case (`smart_case` off: in either case whatever it
    // has); or exactly as typed.
    static Pattern make_pattern(std::string_view typed, bool regex, bool exact_case, bool whole_word = false, bool smart_case = true);
    // Where the pattern is in a piece of text, at or after `from`; npos if nowhere.
    static size_t match_in(std::string_view hay, const Pattern& p, size_t from, RegexMatch* m = nullptr);
    // What a match becomes: by :s's rules (& \1 \r ...), or as it stands.
    // `nl` is what \r puts in: the line break of the text.
    static void replacement(const RegexMatch& m, std::string_view with, bool rules, const std::function<std::string(u64, u64)>& text, std::string* out, std::string_view nl = "\n");
    // What replaces a match given the match's case: all capitals (two
    // letters or more) all capitals, all small letters all small; any other
    // mix its first letter a capital or small as the match's is. Words joined
    // by _ or -, as many in both, take theirs each ("Foo_Bar", "FOO_bar").
    static void match_case(std::string_view matched, std::string* made);
    // Every match in [lo, hi) of the document replaced (by :s's rules, or
    // as it stands), all in one undo step; how many. *lines gets how many
    // lines had one, *last where the last one's replacement starts now.
    static u64 replace_all(Editor& ed, const Pattern& p, std::string_view with, bool rules, u64 lo, u64 hi, bool per_line = false, u64* lines = nullptr,
                           u64* last = nullptr);
    // The same in a text (a file not open); *count gets how many.
    static std::string replace_text(std::string_view text, const Pattern& p, std::string_view with, bool rules, u64* count);
    // The same, each match told as it is found: its bytes, and what replaces them.
    static void replace_each(std::string_view text, const Pattern& p, std::string_view with, bool rules, const std::function<void(u64 start, u64 end, std::string&& now)>& each);
    // The command line opened with `text` on it, as if it had been typed
    // (a search: the cursor goes to the first match), and selected if asked:
    // the first character typed then takes its place, Backspace clears it.
    void open_command(Editor& ed, char kind, std::string_view text, bool selected);
    bool command_selected() const { return mode_ == kCommand && cmd_selected_; }
    // :s with the c flag is asking about a match.
    bool confirming() const { return confirm_.on; }
    // What a box found in the file becomes the last search (n and N go on with it).
    void set_search(const Pattern& p) {
        pattern_ = p;
        highlight_on_ = true;
        search_forward_ = true;
    }
    // :s being typed on the command line, its pattern and replacement
    // complete enough to show what it would do (Neovim's 'inccommand'):
    // the matches on lines line0..line1 (the first of each line unless
    // `all`), each to become `with` by :s's rules.
    struct SubPreview {
        bool on = false;
        Pattern p;
        std::string with;
        u64 line0 = 0, line1 = 0;
        bool all = false;
    };
    // Multiple cursors, Neovim's way (Q, zq, {Visual}Q, q=, CTRL-L, gQ,
    // g CTRL-A, ]C [C). What a command asks of the carets is kept until
    // the application has run the command at each caret it runs it at,
    // and then done once (apply_carets()).
    struct CaretOp {
        enum Kind : u8 { kToggle, kAdd, kClear, kRestore, kCounter, kFollow } kind = kToggle;
        u64 at = 0;
        i64 n = 0;
        std::vector<u64> list;
    };
    std::vector<CaretOp> take_caret_ops() { return std::exchange(caret_ops_, {}); }
    void apply_carets(Editor& ed, const std::vector<CaretOp>& ops);
    // The carets ended (Esc, CTRL-L): where they were kept for gQ and ]C.
    void end_carets(Editor& ed);
    // 'follow' (q=): every key at every caret, motions too. Off (after Q),
    // keys move the primary alone and what a command changes is changed
    // again at each of the others.
    bool follow = true;
    // A cursor Q placed where the primary still is (it becomes a caret of
    // its own when the primary moves away), or kNone.
    u64 placed() const { return placed_; }
    // Jump labels (gs and what is typed after it): each place on screen
    // the typed text is, and the letter that goes there (0: none, too many).
    struct JumpLabel {
        u64 at = 0;
        char label = 0;
    };
    const std::vector<JumpLabel>& jump_labels() const { return labels_; }
    size_t jump_typed() const { return jump_typed_.size(); }
    // The text cx marked, waiting for the second (shown lit).
    bool exchange_marked(u64* lo, u64* hi) const {
        *lo = exchange_.lo, *hi = exchange_.hi;
        return exchange_.set;
    }
    const SubPreview& sub_preview() const { return preview_; }

private:
    struct Motion {
        u64 to = 0;
        bool ok = true;
        bool linewise = false;
        bool inclusive = false;
        bool line_end = false;     // $ and g_: on an empty line they end at its end, not before its start (exclusive_trim)
        bool keep_column = false;  // an up or down move: the column wanted stays as it was
        bool jump = false;         // a long way: where it started is worth going back to (<C-o>)
    };
    enum Await : u8 { kNothing, kFindChar, kReplaceChar, kRegisterName, kMarkSet, kMarkJump, kMacroStart, kMacroPlay, kObject, kPrefixG, kPrefixZ, kPrefixWindow, kInsertRegister, kPrefixBracket, kInsertLiteral, kInsertDigraph, kSurroundAdd, kSurroundName, kSurroundDelete, kSurroundChange, kSurroundChangeTo, kJumpChars, kPrefixGr, kExprRegister };

    u32 normal_key(Editor& ed, const VimKey& k);
    u32 insert_key(Editor& ed, const VimKey& k);
    u32 literal_key(Editor& ed, const VimKey& k);
    u32 digraph_key(Editor& ed, const VimKey& k);
    u32 command_key(Editor& ed, const VimKey& k);
    void incsearch(Editor& ed);
    bool motion(Editor& ed, u32 c, bool ctrl, u32 count, bool counted, Motion* out);
    bool text_object(Editor& ed, u32 c, bool around, u32 count, u64* lo, u64* hi, bool* linewise);
    void operate(Editor& ed, char op, u64 lo, u64 hi, bool linewise);
    void reindent(Editor& ed, u64 line0, u64 line1);
    // What the edits by structure read: the text (of a huge file, what is
    // around the cursor: from `base` on).
    struct Around {
        std::string text;
        u64 base = 0;
        StructText in;
    };
    void around(const Editor& ed, u64 cur, Around* a) const;
    bool carry_out(Editor& ed, const StructPlan& p, u64 base);
    void surround_add(Editor& ed, u32 ch);
    bool surround_find(Editor& ed, u32 ch, u32 count, u64* olo, u64* ohi, u64* clo, u64* chi);
    void surround_change(Editor& ed, u32 ch, bool to_new);
    void exchange(Editor& ed, u64 lo, u64 hi);
    void place_by_motion(Editor& ed, u32 c, bool ctrl, u32 count, bool counted);
    bool scope_object(Editor& ed, const Scope& s, bool around, u64* lo, u64* hi, bool* linewise);
    bool argument_object(Editor& ed, bool around, u32 count, u64* lo, u64* hi);
    bool indent_object(Editor& ed, bool around, bool below, u32 count, u64* lo, u64* hi, bool* linewise);
    void operate_lines(Editor& ed, char op, u64 line0, u64 line1, bool keep_column = false);
    bool commented(const Editor& ed, u64 line) const;
    void put(Editor& ed, bool before, u32 count, bool then_after = false, bool reindent = false);
    void put_in(Editor& ed, const Register& r, bool before, u32 count, bool then_after, bool reindent, bool fit);
    void put_over(Editor& ed, u64 lo, u64 hi, bool linewise, const Register& r, bool fit);
    void put_told(Editor& ed, u64 point, const std::shared_ptr<const Register>& what, PutAgain again);
    void enter_insert(Editor& ed, u32 count, Mode mode = kInsert);
    void leave_insert(Editor& ed);
    bool drop_indent(Editor& ed, u64 at);
    void indent_closer(Editor& ed, u64 line);
    void leave_visual(Editor& ed);
    void run_command(Editor& ed, std::string line);
    void preview_command(Editor& ed);
    // A :s read (sub_read): its pattern, what each match becomes ("~" filled
    // in), its flags ("&" filled in), or why it cannot be run.
    struct SubAsk {
        Pattern p;
        std::string with, flags, error;
        bool replaces = false;  // (its pattern has been ended: what follows is what it becomes)
        bool has(char flag) const { return flags.find(flag) != std::string::npos; }
    };
    SubAsk sub_read(std::string_view rest, bool flags, const Pattern& last) const;
    SubPreview preview_;
    bool previewed_ = false;      // the preview has put its pattern in the search's place (Esc puts it back)
    bool saved_highlight_ = false;
    void run_one(Editor& ed, std::string line);
    // An Ex address at line[*at] (a number, . $ 'x /pat/ ?pat?, then +N -N),
    // as a line number from 1 (0: before the first). False: none there;
    // *error then says if it was one that could not be found.
    bool ex_address(Editor& ed, const std::string& line, size_t* at, u64 here, i64* out, std::string* error);
    // The range a command line starts with at line[*at] ("%", "2,5", "/a/;+3"),
    // as its first and last line; with none (false), the cursor's line twice.
    // *error says so if an address in it could not be found.
    bool ex_range(Editor& ed, const std::string& line, size_t* at, u64* line0, u64* line1, std::string* error);
    // What is typed as a search, by 'ignorecase' and 'smartcase' (`icase`: 1
    // or 0 in place of both, as :s's flags i and I say).
    Pattern typed_pattern(std::string_view typed, bool smart = true, int icase = -1) const;
    std::string visual_area_atoms(const Editor& ed, std::string_view typed) const;
    const Editor* ed_now_ = nullptr;  // the document a key or a command line is for, while it runs (\%V reads its last selection)
    void ex_global(Editor& ed, u64 line0, u64 line1, std::string_view rest, bool invert);
    void ex_normal(Editor& ed, bool ranged, u64 line0, u64 line1, std::string_view keys);
    void ex_sort(Editor& ed, u64 line0, u64 line1, std::string_view arg, bool reverse);
    void ex_move(Editor& ed, u64 line0, u64 line1, std::string_view arg, bool copy);
    // Lines that :g and :normal are to visit, by their start and line break,
    // moved by edits (edited()); a line taken away is passed over. In order,
    // so an edit finds by halving the few it cuts across, and moves all
    // those after it at once: what each has moved by is kept in a Fenwick
    // tree, not added to each (an edit on every one of 80,000 lines would
    // otherwise move every line after it, each time).
    // (One list for each :g and :normal under way, the innermost last.)
    struct LineMarks {
        std::vector<u64> ls, nl;  // each line's start and line break, less what shift() adds
        std::vector<u64> moved;   // (Fenwick: what each from an index on has moved by, wrapping)
        std::vector<bool> gone;
        size_t next = 0;    // the first not visited yet
        bool here = false;  // (:normal with no range: once, where the cursor is)
        void add(u64 start, u64 nl_at);
        u64 shift(size_t k) const;
        void move_from(size_t k, u64 by);
        void edited(u64 start, u64 old_end, u64 new_end);
        bool take(u64* start);  // the next line's start (~0 for one gone, or the cursor's place), visited; false: none left
    };
    std::vector<LineMarks> line_marks_;
    int ex_depth_ = 0;
    bool in_global_ = false;
    void substitute(Editor& ed, u64 line0, u64 line1, std::string_view rest, bool flags = true);
    u32 confirm_key(Editor& ed, const VimKey& k);
    void confirm_next(Editor& ed);
    void confirm_end(Editor& ed);
    bool search(Editor& ed, bool forward, u32 count);
    void clamp(Editor& ed);
    void go(Editor& ed, u64 off, bool keep_column = false);
    void clear_pending();
    void store(char name, std::string text, bool linewise, bool yank, const char* nl, bool blockwise = false);  // (nl: the text's line break, for "A to join with)
    void remember_jump(const Editor& ed, u64 off);
    void note_change(const Editor& ed, u64 off);
    void note_line_change(const Editor& ed);
    void list_jump(const Editor& ed, u64 off);
    void block_do(Editor& ed, char what, u32 arg = 0);
    // (Never null. A register's text is shared, not copied, between the
    // registers that hold it: "", "1 and the rest.)
    std::shared_ptr<const Register> fetch(char name);
    bool refuse();  // true (with a message) if the document is not to be changed
    u64 lines_of(const Editor& ed);

    Mode mode_ = kNormal;
    // The command being put together.
    u32 count_ = 0, op_count_ = 0;
    bool counted_ = false;
    char op_ = 0;       // d c y < > and ~ u U for g~ gu gU
    char reg_ = 0;
    u64 op_from_ = ~0ull;  // where the motion an operator is given went from or to, whichever is first (~0: lo)
    Await await_ = kNothing;
    char await_key_ = 0;  // f F t T; i or a
    std::string shown_;   // its keys, as typed

    u64 vstart_ = 0;  // where Visual mode began
    bool vis_eol_ = false;  // Visual mode after "$": the end of the line is selected with its last character
    u64 last_vstart_ = ~0ull, last_vend_ = ~0ull;  // the last selection (~0: none yet)
    Mode last_vmode_ = kVisual;
    u32 want_col_ = 0;
    char find_key_ = 0;
    u32 find_char_ = 0;
    bool repeat_find_ = false;  // the find under way is ; or , and not f t F T themselves

    std::unordered_map<char, std::shared_ptr<const Register>> regs_;
    std::unordered_map<u64, u64> marks_;  // buffer id * 256 + the mark's letter -> offset
    // Marks of files with no document open (a state file's, a closed one's): letter, line, byte in it.
    struct FileMark {
        char name = 0;
        u64 line = 0, col = 0;
    };
    std::map<std::string, std::vector<FileMark>> file_marks_;

    // Insert mode.
    u32 insert_count_ = 1;
    u64 insert_from_ = 0;
    bool insert_plain_ = true;  // nothing but typing so far: the text can be repeated for a count
    u8 insert_once_ = 0;        // <C-o>: one Normal command, then back (2: just asked for, 1: the command is under way)
    Mode once_mode_ = kInsert;  // the mode <C-o> goes back to (Insert or Replace)
    bool once_eol_ = false;     // <C-o> was pressed with the cursor after the end of line once_line_
    u64 once_line_ = 0;
    std::string insert_prefix_; // o and O with a count: what starts each further line
    bool auto_indent_ = false;  // the line's indent was put there (o, O, cc, S, Enter) and nothing has been typed after it
    std::string last_inserted_; // the "." register
    u64 last_insert_at_ = ~0ull;  // where Insert mode was last left (gi; ~0: it has not been)
    std::vector<std::string> replaced_;  // Replace mode: what each character typed went over, for Backspace
    std::vector<VimKey> insert_keys_;    // the keys typed in Insert mode, which a count types again ("3i<CR><Esc>")
    bool retyping_ = false;              // and they are being typed again
    // <C-v> in Insert mode: the number typed after it so far, its digits,
    // and its kind (x hex, o octal, u or U Unicode; none of them, decimal).
    u32 literal_ = 0;
    u8 literal_digits_ = 0;
    bool literal_hex_ = false, literal_octal_ = false;
    char literal_unicode_ = 0;
    u32 digraph_ = 0;  // <C-k>: the first of its two characters (0: not typed yet)
    // Visual Block mode: I, A and c type on the first line, and Esc puts the same on the others.
    struct BlockInsert {
        bool on = false;
        u64 line0 = 0, line1 = 0;
        u32 col = 0;
        bool append = false, to_end = false;
        i64 home = -1;  // I and A: the block's left edge, where the cursor goes afterwards
    } block_insert_;
    std::string last_sub_;       // the last :s, for &
    std::string last_flags_;     // its flags, for :s with &
    std::string last_with_;      // what it put in, for ~
    // :s with the c flag: the match being asked about, and what is left.
    struct Confirm {
        bool on = false;
        Pattern p;
        std::string with;
        u64 at = 0, end = 0;     // the match asked about; the end of the lines it may be on
        u64 next = 0;            // where the next is looked for
        u64 last_end = ~0ull;    // where the last one taken ended (an empty match is not taken there)
        bool per_line = false;
        u64 count = 0, lines = 0, last_line = ~0ull;
        RegexMatch m;
    } confirm_;
    // Places in the document in front. They move with its text (edited()),
    // and are put by while another document is in front.
    struct Exchange {  // cx: the first text marked, kept in step with edits
        bool set = false;
        u64 lo = 0, hi = 0;
    };
    struct Places {
        std::vector<u64> jumps;  // where long moves started from
        size_t jump_at = 0;
        u64 prev_jump = 0, last_change = ~0ull, last_insert_at = ~0ull, last_vstart = ~0ull, last_vend = ~0ull;
        Mode last_vmode = kVisual;
        std::vector<u64> changes;
        size_t change_at = 0;
        // Where the next keys would edit: good only while the text is as it was.
        Exchange exchange{};
        u64 placed = ~0ull;
        std::vector<u64> saved_carets{};
        u64 revision = 0;
    };
    std::vector<u64> jumps_;
    size_t jump_at_ = 0;     // which of them the cursor went back to; jumps_.size() when it has not gone back
    u64 prev_jump_ = 0;      // the '' mark
    u64 last_change_ = ~0ull;  // the '. mark
    std::vector<u64> changes_;  // the change list (g; g,), the newest last
    size_t change_at_ = 0;      // where g; and g, have gone to in it (changes_.size(): nowhere yet)
    // U: the line last changed (its start; ~0 none) and its text before the
    // changes made on it one after another; and the cursor's line as each
    // command began, to be that text.
    u64 uline_at_ = ~0ull;
    std::string uline_text_;
    u64 pre_line_ = ~0ull, pre_lines_ = 0;
    std::string pre_text_;
    // An operator's motion forced (dv} dV} d<C-v>}): 'v' characterwise, 'V' linewise, 'b' blockwise; 0 none.
    char force_ = 0;
    std::unordered_map<u64, Places> shelved_;  // by buffer id

    // The command line.
    Mode cmd_return_ = kNormal;      // the mode a search was begun in, to go back to
    char cmd_op_ = 0, cmd_reg_ = 0;  // "d/word": the operator a search is the motion of
    std::string expr_;      // (<C-r>= in Insert mode: the expression typed so far)
    std::string clip_put_;  // (what an unnamed yank or delete last put on the clipboard, with 'clipboard')
    u32 cmd_count_ = 1;              // "3/word": the count a search was begun with
    // A search's offset (Vim's search-offset): /pat/+N /pat/-N lines on
    // (linewise), /pat/e+N from its end (inclusive), /pat/s-N /pat/b+N from
    // its start; kept with the pattern for n and N.
    struct SearchOffset {
        char kind = 0;  // 0 none, 'l' lines, 'e' end, 's' start
        i64 n = 0;
    };
    SearchOffset search_off_;
    // Where a search's offset starts in what was typed (after the first `/`,
    // or `?`, not escaped nor in a [] collection): npos for none.
    static size_t search_offset_at(std::string_view typed, char sep);
    // The offset (false: not one), and a search after it (;/pat).
    static bool parse_search_offset(std::string_view s, SearchOffset* o, std::string_view* chain);
    void retab(Editor& ed, u64 line0, u64 line1, bool bang, std::string_view arg);  // :retab[!] [N]
    void let(Editor& ed, std::string_view arg);  // :let @r = 'text'
    char cmd_kind_ = ':';
    std::string cmd_;
    size_t cmd_at_ = std::string::npos;  // where on it the cursor is (a byte; npos: at its end, as it is mostly)
    size_t cmd_cursor() const { return std::min(cmd_at_, cmd_.size()); }
    void put_on_command(std::string_view text);
    bool cmd_selected_ = false;  // what is on it is selected: typing takes its place
    bool cmd_ctrl_r_ = false;     // <C-r> typed on it: the next key names what goes in (a register, <C-w> the word at the cursor)
    u64 cmd_origin_ = 0;  // where the cursor was when a search began
    // What the bottom line says. An error ("E486: Pattern not found") is
    // kept as well, until the application takes it for :messages.
    struct Said {
        std::string text;
        std::vector<std::string> errors;
        Said& operator=(std::string s) {
            if (s.size() > 2 && s[0] == 'E' && s[1] >= '0' && s[1] <= '9') {
                if (errors.size() >= 64) errors.erase(errors.begin());
                errors.push_back(s);
            }
            text = std::move(s);
            return *this;
        }
        void clear() { text.clear(); }
    } message_;
    std::vector<std::string> history_;
    size_t history_at_ = 0;
    bool jumped_ = false;  // (see take_jumped())
    bool marked_ = false;  // (and take_marked())

    // Search.
    Pattern pattern_, saved_pattern_;
    // What incsearch last looked for and found, while the pattern is typed:
    // a pattern typed onto is looked for from there on.
    Pattern inc_pattern_;
    u64 inc_hit_ = 0, inc_rev_ = ~0ull;
    bool search_forward_ = true;
    bool highlight_on_ = false;

    // "." and macros: the keys of commands, to feed again.
    std::vector<VimKey> current_, dot_;
    bool changing_ = false, replaying_ = false;
    char macro_into_ = 0, macro_last_ = 0, macro_rec_ = 0;
    bool macro_append_ = false;  // "qA": what is recorded goes on the end of the macro in a
    bool failed_ = false;        // the command under way did not work (a motion, search or find that found nothing): a macro stops
    u64 cmd_from_ = 0;           // where the cursor was when the command under way began (undone, its change goes back there)
    std::vector<VimKey> macro_keys_;
    std::unordered_map<char, std::vector<VimKey>> macros_;
    int macro_depth_ = 0;

    u64 lines_rev_ = ~0ull, lines_size_ = ~0ull, lines_ = 1;
    const Editor* lines_buf_ = nullptr;
    std::string typed_;
    std::vector<VimRequest> requests_;
    // Surround (ys, yS, ds, cs, Visual S): the text an operator went over,
    // waiting for the character to put around it; or what is around the
    // cursor being changed (cs), and a tag's or a function's name typed.
    struct Surround {
        bool waiting = false;       // (an operator just went over it: kSurroundAdd next)
        bool line_content = false;  // yss: the line's text, its blanks at either end left out
        bool own_lines = false, indent = false;
        u64 lo = 0, hi = 0;
        char kind = 0;  // 't' a tag, 'f' a function call, 'e' a block's header, being typed
        char from = 0;  // cs: what is around now
        bool change = false;
        std::string name;
    } surround_;
    Exchange exchange_;
    std::vector<JumpLabel> labels_;
    std::string jump_typed_;
    void jump_find(const Editor& ed);
    std::vector<CaretOp> caret_ops_;
    u64 placed_ = ~0ull;
    std::vector<u64> saved_carets_;  // the last carets' places, the primary's first (gQ, ]C)
    u64 place_lo_ = ~0ull, place_hi_ = ~0ull;  // zq in Visual mode: the range it places in
    void caret_op(const Editor& ed, CaretOp op) {
        if (ed.on_primary()) caret_ops_.push_back(std::move(op));
    }
    std::vector<std::pair<u64, u64>> node_history_;  // what each "an" in Visual mode grew from ("in" goes back)
};

}  // namespace blit

// Modal editing in the window (appvim.hpp): keys and typed text on their
// way to Vim (vim.cpp), carets more than one, the line at the bottom of the
// window that shows the command being typed and Vim's messages (and the
// mode, when there is no status bar to show it), the search matches, the
// Visual Block rectangle, :s's preview and gs's labels lit up in the text,
// <C-^>, :!CMD, Tab on the command line and the command-line window. What
// Vim asks for after keys (a save, a split, :ls ...) is App's (appvim.cpp).
#include "appvim.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <mutex>
#include <optional>
#include <unordered_map>

#include <SDL3/SDL.h>

#include "applsp.hpp"
#include "config.hpp"
#include "doc.hpp"
#include "engine.hpp"
#include "findbox.hpp"
#include "font.hpp"
#include "frame.hpp"
#include "fsio.hpp"
#include "grammars.hpp"
#include "keymods.hpp"
#include "look.hpp"
#include "paths.hpp"
#include "remote.hpp"
#include "scripthooks.hpp"
#include "textbox.hpp"
#include "utf8.hpp"
#include "vim.hpp"
#include "wake.hpp"

namespace blit {

// Ctrl with a letter: Vim's, or the application's? On a Mac the
// application's keys are Cmd's, and every Ctrl key Vim knows is Vim's.
// Where Ctrl is the application's key too (kCtrlShared) they are still
// Vim's while the text has the keyboard (vim_owns_key()), but for Ctrl+N
// and Ctrl+P outside Insert mode, which there are only j and k by other
// names: those stay a new file and Go to file.
bool vim_takes_ctrl(SDL_Keycode key, bool insert) {
    if (key == SDLK_LEFTBRACKET) return true;
    if (key == SDLK_RIGHTBRACKET || key == SDLK_6 || key == SDLK_CARET) return !insert;  // (<C-^>: Ctrl+6, the alternate file)
    if (key < SDLK_A || key > SDLK_Z) return false;
    const char c = static_cast<char>('a' + (key - SDLK_A));
    if (kCtrlShared && !insert && (c == 'n' || c == 'p')) return false;
    return std::strchr(insert ? "wuhrojmnpctdavqey" : "rdufbeyowaxvhjmnpciltk", c) != nullptr;
}

namespace {

// What makes a comment of a line in a language (Neovim's 'commentstring'
// for it), for gc. Nothing for a language without comments, or one not known.
void comment_marks(const std::string& lang, std::string* left, std::string* right) {
    static const struct {
        const char* left;
        const char* right;
        const char* langs;  // names between spaces
    } table[] = {
        {"// ", "", " c cpp cuda hip rust go zig java kotlin swift c_sharp javascript typescript tsx json5 scss php glsl hlsl wgsl slang metal "
                    "systemverilog verilog veryl scala devicetree "},
        {"# ", "", " python ruby bash toml yaml cmake make graphql tcl kconfig "},
        {"-- ", "", " lua sql "},
        {"<!-- ", " -->", " html xml markdown vue svelte astro dtd "},
        {"/* ", " */", " css linkerscript asm "},  // (GNU as reads /* */ on every machine, and so does the C preprocessor before it)
        {"% ", "", " matlab "},
        {"\" ", "", " vim "},
        {"; ", "", " query "},
    };
    left->clear();
    right->clear();
    if (lang.empty()) return;
    const std::string name = " " + lang + " ";
    for (const auto& t : table)
        if (std::strstr(t.langs, name.c_str())) {
            *left = t.left;
            *right = t.right;
            return;
        }
}

// The comment markers a grammar's `comment` gives: "/* %s */" both ends,
// as Vim's 'commentstring' writes them; "//" only what starts one.
void comment_from(std::string_view given, std::string* left, std::string* right) {
    const size_t at = given.find("%s");
    *left = given.substr(0, at);
    *right = at == std::string_view::npos ? std::string() : std::string(given.substr(at + 2));
    if (at == std::string_view::npos && !left->ends_with(' ')) *left += ' ';
}

// How a language's lines indent, beside its comment markers: the first
// column of its structure (what opens a level and what closes one), for
// Enter, o and a closer typed. None for a language not known, or prose:
// each line then starts as far in as the one before.
const IndentRules* indent_rules(const std::string& lang) {
    static const IndentRules kBrackets{.brackets = true};
    static const IndentRules kCLike{.brackets = true, .c_like = true};
    static const IndentRules kPython{.brackets = true, .colon = true, .closers = "else elif except finally", .enders = "return pass raise break continue"};
    static const IndentRules kLua{.brackets = true, .last = "then do else repeat", .anywhere = "function", .closers = "end else elseif until"};
    static const IndentRules kShell{.brackets = true, .last = "then do else in", .closers = "fi done esac else elif"};
    static const IndentRules kRuby{.brackets = true, .first = "def class module if unless while until case begin for", .last = "do", .closers = "end else elsif when rescue ensure"};
    static const IndentRules kCmake{.brackets = true,
                                    .first = "if elseif else foreach while function macro block",
                                    .closers = "endif elseif else endforeach endwhile endfunction endmacro endblock"};
    static const IndentRules kVerilog{
        .brackets = true,
        .first = "module macromodule interface package program class function task case casex casez randcase generate covergroup property sequence "
                 "clocking checker config specify primitive table unique unique0 priority",
        .last = "begin fork",
        .closers = "end endmodule endinterface endpackage endprogram endclass endfunction endtask endcase endgenerate endgroup endproperty "
                   "endsequence endclocking endchecker endconfig endspecify endprimitive endtable join join_any join_none"};
    // (MATLAB's switch as Ruby's case: each case as far in as the switch, its lines a level in.)
    static const IndentRules kMatlab{.brackets = true,
                                     .first = "function if for parfor while switch try classdef methods properties events enumeration arguments spmd case otherwise "
                                              "else elseif catch",
                                     .closers = "end else elseif case otherwise catch"};
    static const struct {
        const IndentRules* rules;
        const char* langs;  // names between spaces
    } table[] = {
        {&kCLike, " c cpp cuda hip objc java c_sharp javascript typescript tsx php glsl hlsl slang metal dart "},
        {&kBrackets, " rust go zig kotlin swift json json5 jsonc css scss wgsl scala veryl tcl devicetree linkerscript "},
        {&kPython, " python "},
        {&kLua, " lua "},
        {&kShell, " bash sh zsh "},
        {&kRuby, " ruby "},
        {&kCmake, " cmake "},
        {&kVerilog, " systemverilog verilog "},
        {&kMatlab, " matlab "},
    };
    if (lang.empty()) return nullptr;
    const std::string name = " " + lang + " ";
    for (const auto& t : table)
        if (std::strstr(t.langs, name.c_str())) return t.rules;
    return nullptr;
}

}  // namespace

struct VimFeature::Ui {
    // Carets without 'follow': the command being typed at the primary, Vim
    // as it was before it, the text's revision then, and the undo group
    // open over it (and in which file).
    std::vector<VimKey> mc_keys;
    std::optional<Vim> mc_before;
    u64 mc_revision = 0;
    Editor* mc_group = nullptr;
    // The line at the bottom, and what it was drawn from.
    TextBox line;
    std::string status, right;
    int cursor = -2;
    bool selected = false;  // (the command line's text is selected)
    u32 font = ~0u;
    // The file the comment markers were looked up for, and its language as chosen.
    u64 comment_doc = ~0ull;
    std::string comment_path, comment_lang, comment_cell;
    // Search matches on screen and Visual Block mode's rectangle, with
    // whatever else underlines the text.
    std::vector<GridDeco> marks, block, all;
    u64 marks_key = 0;
    // A pattern that took the backtracker past its budget while lighting
    // its matches: not looked for again on every frame.
    std::shared_ptr<const VimRegex> marks_gave_up;
    // The document each split showed before the one in front (<C-^>), by the split's id.
    std::unordered_map<u64, u64> alt;
    // Commands run from the command line (:!CMD, :{range}!CMD, :w !, :r !), until each has ended.
    struct Shell {
        std::mutex mu;
        bool done = false;
        std::string out, err;
        EngineExit exit;
    };
    struct ShellRun {
        std::shared_ptr<Shell> state;
        std::shared_ptr<Engine> engine;
        VimRequest q;
        u64 doc = 0, rev = 0;
    };
    std::vector<ShellRun> shells;
    // Tab on the command line: what it offers for the word being typed, and the line it last made.
    std::vector<std::string> complete;
    size_t complete_at = 0;
    std::string complete_head, complete_made;
    // :s's preview: what each match on show would become, between the characters after it.
    std::vector<GridNote> preview_notes, preview_all;
    std::vector<GridNote> label_notes;  // (gs: each label over the place it goes to, and the notes there were)
    std::vector<u32> label_cells;
    std::vector<u32> preview_cells;
};

VimFeature::VimFeature(BufferAccess& docs, Status& status, Workspace& workspace, LspAccess& code, ScriptAccess& scripts, FrameAccess& frame,
                       LayoutAccess& layout, InputAccess& input)
    : docs_(docs), status_(status), workspace_(workspace), code_(code), scripts_(scripts), frame_(frame), layout_(layout), input_(input),
      ui_(std::make_unique<Ui>()) {}
VimFeature::~VimFeature() = default;

Vim& VimFeature::vim() { return input_.vim_engine(); }

Doc& VimFeature::front() { return *docs_.front_doc(); }

u64 VimFeature::alternate_of(u64 split) const {
    const auto it = ui_->alt.find(split);
    return it == ui_->alt.end() ? 0 : it->second;
}

// Vim works on the document in front. When that has become another one,
// the old one is left tidily (Insert mode ends there) and the new one is
// taken up in Normal mode. Also tells Vim what it needs to know of the view.
namespace {

// Where an offset in a document is, as a state file keeps a mark: its
// file, the line and the byte in it (false: a document with no file).
bool mark_place(const Doc& d, u64 off, std::string* path, u64* line, u64* col) {
    if (d.ed.path.empty() || !d.title.empty() || d.loading) return false;
    const Buffer& b = d.ed.buf;
    off = std::min(off, b.size());
    *path = full_path(d.ed.path);
    *line = b.line_of(off);
    *col = off - b.line_start(*line);
    return true;
}

}  // namespace

std::string VimFeature::state_text() {
    return vim().state_text([this](u64 buffer, u64 off, std::string* path, u64* line, u64* col) {
        const Doc* d = docs_.find_doc(buffer);
        return d && mark_place(*d, off, path, line, col);
    }) + input_.jumps_text();
}

void VimFeature::state_take(std::string_view text) {
    vim().state_take(text);
    input_.jumps_take(text);
    layout_.each_tab([&](Doc& d, bool) { marks_in(d); });  // (the documents open: their marks from the file now)
}

void VimFeature::marks_in(Doc& d) {
    if (d.ed.path.empty() || !d.title.empty() || d.loading || d.term) return;
    vim().marks_for(d.id, full_path(d.ed.path), [&](u64 line, u64 col) {
        const Buffer& b = d.ed.buf;
        const u64 l = std::min<u64>(line, b.line_count() ? b.line_count() - 1 : 0), start = b.line_start(l);
        return std::min(start + col, d.ed.line_end(l));
    });
}

// A document closed: its marks kept by its file.
void VimFeature::doc_closed(const Doc& d) {
    vim().marks_away(d.id, [&](u64, u64 off, std::string* path, u64* line, u64* col) { return mark_place(d, off, path, line, col); });
}

void VimFeature::attach() {
    if (!workspace_.config().modal || !frame_.font_ready()) return;
    Doc& d = front();
    if (doc_ != d.id || split_ != layout_.front_split_id()) {
        if (Ui& u = *ui_; u.mc_group) {  // (a command at the primary left half typed: its undo step closed where it was open)
            if (Doc* old = docs_.find_doc(doc_); old && &old->ed == u.mc_group) old->ed.end_group();
            u.mc_group = nullptr;
            u.mc_keys.clear();
            u.mc_before.reset();
        }
        if (Doc* old = docs_.find_doc(doc_); old && old != &d) {
            vim().suspend(old->ed);
            old->ed.watch = nullptr;
        } else if (old == &d) {  // (the same file, in another split: left, and taken up there)
            vim().suspend(d.ed);
        } else {
            vim().forget();
        }
        if (split_ == layout_.front_split_id() && doc_ != d.id && docs_.find_doc(doc_)) ui_->alt[layout_.front_split_id()] = doc_;  // (for <C-^>)
        doc_ = d.id;
        split_ = layout_.front_split_id();
        vim().buffer_id = d.id;  // (before resume(): the places kept for this document come back)
        vim().resume(d.ed);
        d.ed.watch = &vim();     // marks and the like move with the text
        marks_in(d);  // (the marks a state file kept for its file, or a closed tab of it had)
        layout_.split_stale(input_.keys_split());
    }
    vim().buffer_id = d.id;
    vim().read_only = d.read_only || d.vendor_locked();
    vim().read_only_why = d.vendor_locked() ? std::string(d.vendored == "generated" ? "This file says it was generated" : d.vendored == "binary" ? "A binary file (it has NUL bytes)" : "Vendored code (" + d.vendored + ")") +
                                                 ": not changed here (\"Allow editing this vendored file\" lets you change it)"
                                           : std::string();
    const u64 ch = static_cast<u64>(frame_.text_ch());
    vim().view_top = static_cast<u64>(std::max(0.0, frame_.front_target_y())) / ch;
    vim().view_rows = static_cast<u32>(std::max(1, frame_.visible_rows()));
    vim().shift = input_.indent_unit();
    vim().paste_reindent = workspace_.config().paste_reindent;
    vim().paste_prompts = workspace_.config().paste_strip_prompts;
    vim().paste_python = docs_.code_language() == "python";
    vim().ignore_case = workspace_.config().ignore_case;
    vim().smart_case = workspace_.config().smart_case;
    language();
}

// The comment markers and indentation rules of the document in front's
// language, for Vim (and for Enter and a closer typed without it):
// looked up again for another document, file or language.
void VimFeature::language() {
    const Doc& d = front();
    Ui& u = *ui_;
    // (At the cursor: a note's cell has its own.)
    const LspCell* cell = docs_.front_cell();
    const std::string& cell_lang = cell ? cell->language : std::string();
    if (u.comment_doc != d.id || u.comment_path != d.ed.path || u.comment_lang != d.lang || u.comment_cell != cell_lang) {
        u.comment_doc = d.id;
        u.comment_path = d.ed.path;
        u.comment_lang = d.lang;
        u.comment_cell = cell_lang;
        // (The settings' comment for the language first; for an alias, what
        // the language whose grammar it uses has, where it has none.)
        const std::string lang = docs_.code_language();
        const std::vector<GrammarSource> list = grammar_list(workspace_.config().grammars);
        const GrammarSource* g = find_grammar(list, lang);
        const std::string parser = grammar_parser(list, lang);
        if (g && !g->comment.empty()) comment_from(g->comment, &vim().comment_left, &vim().comment_right);
        else comment_marks(lang, &vim().comment_left, &vim().comment_right);
        if (vim().comment_left.empty() && parser != lang) comment_marks(parser, &vim().comment_left, &vim().comment_right);
        vim().indent_rules = indent_rules(lang);
        if (!vim().indent_rules) vim().indent_rules = indent_rules(parser);
        vim().code = &code_style(lang);
        if (!*vim().code->langs) vim().code = &code_style(parser);
    }
}

bool VimFeature::selection(u64* lo, u64* hi) {
    // (Visual Block mode's rectangle is no run of text: vim_marks() draws it.)
    if (!workspace_.config().modal || !vim().visual() || vim().mode() == Vim::kVisualBlock || front().id != doc_ || layout_.front_split_id() != split_) return false;
    vim().visual_range(front().ed, lo, hi);
    return true;
}

// Where Ctrl is the editor's key and Vim's alike: whether this one is
// Vim's before any of the editor's shortcuts look at it. It is when modes
// are on, the text has the keyboard (not a box, the side panel or a tab of
// another kind), and Vim has a use for it in the mode it is in. A command
// run from the command search is the editor's whatever its keys, and so
// are Ctrl+N and Ctrl+P while a completion list is open (they go through
// it, as Vim's would through its own).
bool VimFeature::owns_key(const SDL_KeyboardEvent& k) {
    if (!kCtrlShared || !workspace_.config().modal || input_.command_sending()) return false;
    if (!(k.mod & SDL_KMOD_CTRL) || (k.mod & (SDL_KMOD_SHIFT | SDL_KMOD_ALT | SDL_KMOD_GUI))) return false;
    if (status_.find_open() || layout_.panel_has_keyboard()) return false;
    const Doc& d = front();
    if (d.drawn_over()) return false;
    if ((k.key == SDLK_N || k.key == SDLK_P) && code_.lsp_completing()) return false;
    attach();
    return vim_takes_ctrl(k.key, vim().mode() == Vim::kInsert || vim().mode() == Vim::kReplace);
}

std::string VimFeature::key_taken_by(const SDL_KeyboardEvent& k) {
    if (!kCtrlShared || !(k.mod & SDL_KMOD_CTRL) || (k.mod & (SDL_KMOD_SHIFT | SDL_KMOD_GUI))) return {};
    const Doc& d = front();
    if (d.term) {  // (termtabs.cpp's TermTabs::key: Ctrl and Ctrl+Alt with a character are the program's)
        return k.key < 128 && !editors_in_terminal(k.key, true, k.mod & SDL_KMOD_ALT, false) ? "the terminal program's" : "";
    }
    if (!workspace_.config().modal || (k.mod & SDL_KMOD_ALT) || d.drawn_over()) return {};
    attach();
    const Vim::Mode m = vim().mode();
    const bool insert = m == Vim::kInsert || m == Vim::kReplace;
    if (!vim_takes_ctrl(k.key, insert)) return {};
    return insert ? "Vim's in Insert mode" : vim().visual() ? "Vim's in Visual mode" : "Vim's in Normal mode";
}

// A key press. True if it was Vim's (or is nobody's: outside Insert mode a
// key Vim has no use for does nothing).
bool VimFeature::key(const SDL_KeyboardEvent& k) {
    if (!workspace_.config().modal || (k.mod & SDL_KMOD_GUI)) return false;
    attach();
    const bool ctrl = k.mod & SDL_KMOD_CTRL, alt = k.mod & SDL_KMOD_ALT, shift = k.mod & SDL_KMOD_SHIFT;
    const bool insert = vim().mode() == Vim::kInsert || vim().mode() == Vim::kReplace;
    VimKey v;
    bool moving = false;
    switch (k.key) {
        case SDLK_ESCAPE: v.kind = VimKey::kEsc; break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER: v.kind = VimKey::kEnter; break;
        case SDLK_BACKSPACE: v.kind = VimKey::kBackspace, moving = true; break;
        case SDLK_TAB:
            if (ctrl) return false;
            v.kind = VimKey::kTab;
            break;
        case SDLK_LEFT: v.kind = VimKey::kLeft, moving = true; break;
        case SDLK_RIGHT: v.kind = VimKey::kRight, moving = true; break;
        case SDLK_UP: v.kind = VimKey::kUp, moving = true; break;
        case SDLK_DOWN: v.kind = VimKey::kDown, moving = true; break;
        case SDLK_HOME: v.kind = VimKey::kHome, moving = true; break;
        case SDLK_END: v.kind = VimKey::kEnd, moving = true; break;
        case SDLK_PAGEUP: v.kind = VimKey::kPageUp; break;
        case SDLK_PAGEDOWN: v.kind = VimKey::kPageDown; break;
        case SDLK_DELETE: v.kind = VimKey::kDelete, moving = true; break;
        default:
            // (Ctrl+Shift with a letter is the editor's: paste, copy, select all.
            // Ctrl+Shift+6 is how some keyboards type Ctrl+^.)
            if (ctrl && !alt && !(shift && k.key >= SDLK_A && k.key <= SDLK_Z) && vim_takes_ctrl(k.key, insert)) {
                v.ch = k.key == SDLK_LEFTBRACKET ? '[' : k.key == SDLK_RIGHTBRACKET ? ']' : k.key == SDLK_6 || k.key == SDLK_CARET ? '^' : static_cast<u32>('a' + (k.key - SDLK_A));
                v.ctrl = true;
                break;
            }
            // A character: it arrives as typed text. Other keys are not Vim's.
            return !insert && !ctrl && !alt && k.key < 0x40000000;
    }
    // In Insert mode, Shift and Option with the arrows select and move by
    // words, as they do without Vim.
    if (insert && moving && (shift || alt)) return false;
    // Ctrl+Home and Ctrl+End, the document's ends where Ctrl is the editor's
    // key: Vim's gg and G outside Insert mode (as Vim has them), the
    // editor's in it.
    if (kCtrlShared && ctrl && (k.key == SDLK_HOME || k.key == SDLK_END)) {
        if (insert) return false;
        if (!shift && !alt) {
            vim().keys(front().ed, k.key == SDLK_HOME ? "gg" : "G");
            input_.vim_after(Vim::kHandled);
        }
        return true;
    }
    if (v.kind == VimKey::kEnter && !shift && !alt && !ctrl && (vim().idle() || insert) && cmdwin_run()) return true;
    if (!insert) code_.lsp_pop(LspFeature::kPopHover);
    const u32 r = feed(v);
    input_.vim_after(r);
    if (insert && r) code_.lsp_after_key(k.key);
    return r != 0 || !insert;
}

// A key to Vim; with more carets than one, to each in turn, Vim as it was
// before the key for every one (its Visual mode beginning where that caret
// has it), and as the last one left it after. What is not about a place in
// the text runs once, at the primary: what is typed on the command line or
// in a search, undo and redo (which leave one caret), a macro begun or
// played.
u32 VimFeature::feed(const VimKey& v) {
    Editor& ed = front().ed;
    Ui& u = *ui_;
    const bool fresh = !vim().pending() && vim().showcmd().empty() && !vim().awaiting_char();
    const bool normal = vim().mode() == Vim::kNormal;
    const bool typing = vim().mode() == Vim::kInsert || vim().mode() == Vim::kReplace;
    const bool once = !ed.multi() || vim().mode() == Vim::kCommand ||
                      (fresh && normal && !v.kind && ((v.ch == 'u' && !v.ctrl) || (v.ch == 'r' && v.ctrl) || v.ch == 'q' || v.ch == '@' || v.ch == ':' || v.ch == '/' || v.ch == '?'));
    std::vector<Vim::CaretOp> ops;
    auto finish = [&](u32 r) {
        for (Vim::CaretOp& op : vim().take_caret_ops()) ops.push_back(std::move(op));
        vim().apply_carets(ed, ops);
        return r;
    };
    if (once && u.mc_keys.empty()) return finish(vim().feed(ed, v));
    if (!vim().follow && !typing && vim().mode() != Vim::kCommand) {
        // Without 'follow': the keys go to the primary alone, and a command
        // that changed the text (or went on into Insert mode) is done again
        // at each of the other carets, Vim as it was before it there, all
        // one step to undo.
        if (u.mc_keys.empty()) {
            u.mc_before = vim();
            u.mc_revision = ed.revision();
            ed.begin_group(ed.cursor());
            u.mc_group = &ed;
        }
        u.mc_keys.push_back(v);
        const u32 r = vim().feed(ed, v);
        for (Vim::CaretOp& op : vim().take_caret_ops()) ops.push_back(std::move(op));
        const bool now_typing = vim().mode() == Vim::kInsert || vim().mode() == Vim::kReplace;
        if (!vim().idle() && !now_typing && vim().mode() != Vim::kCommand) return finish(r);
        if ((ed.revision() != u.mc_revision || now_typing) && ops.empty()) {
            const Vim after = vim();
            ed.each_other_caret([&] {
                vim() = *u.mc_before;
                for (const VimKey& k : u.mc_keys) vim().feed(ed, k);
                Editor::Caret c = ed.caret();
                c.anchor = c.cursor;
                ed.set_caret(c);
            });
            vim() = after;
        }
        u.mc_keys.clear();
        u.mc_before.reset();
        if (u.mc_group == &ed) ed.end_group();
        u.mc_group = nullptr;
        return finish(r);
    }
    const Vim before = vim();
    Vim after = vim();
    u32 r = 0;
    ed.each_caret([&] {
        vim() = before;
        if (vim().visual()) vim().set_visual_start(ed.anchor());
        r |= vim().feed(ed, v);
        for (Vim::CaretOp& op : vim().take_caret_ops()) ops.push_back(std::move(op));
        // (The caret keeps where its Visual mode began as its anchor; out of it, none.)
        Editor::Caret c = ed.caret();
        c.anchor = vim().visual() ? vim().visual_start() : c.cursor;
        ed.set_caret(c);
        after = vim();
    });
    vim() = after;
    if (vim().visual()) vim().set_visual_start(ed.anchor());
    return finish(r);
}

// Typed text: in Insert mode it goes into the document, elsewhere each
// character is a command.
void VimFeature::text(const char* text) {
    attach();
    if (vim().mode() != Vim::kInsert && vim().mode() != Vim::kReplace) code_.lsp_pop(LspFeature::kPopHover);
    const u8* p = reinterpret_cast<const u8*>(text);
    const size_t n = std::strlen(text);
    u32 all = 0;
    std::string typed;
    for (size_t i = 0; i < n;) {
        const Decoded d = decode_utf8(p + i, n - i);
        i += d.len;
        VimKey v;
        v.ch = d.cp;
        const u32 r = feed(v);
        all |= r;
        if (r & Vim::kTyped) typed += vim().typed();
        scripts_.script_mode_note();  // (each change of mode, for the scripts' handlers)
    }
    input_.vim_after(all);
    if (!typed.empty()) code_.lsp_typed(typed);
}

// After the mouse has put the cursor somewhere or dragged out a selection.
void VimFeature::mouse() {
    if (!workspace_.config().modal) return;
    attach();
    vim().adopt_selection(front().ed);
    layout_.split_stale(input_.keys_split());
    status_.redraw();
}

// ---------------------------------------------------------------- drawing

int VimFeature::px() {
    if (!workspace_.config().modal || !frame_.font_ready() || !frame_.chrome_here()) return 0;
    return frame_.font().cell_h() + frame_.font().cell_h() / 4;
}

// The line at the bottom of the window, just above the status bar and
// coloured as it is, so that the two read as one: the command line or a
// message on the left (and the mode, when there is no status bar to show
// it), the keys of a command under way and the cursor's place on the right.
void VimFeature::layout(int w, int h, FrameDesc& fd) {
    const int tall = px();
    if (!tall || fd.popup_count >= std::size(fd.popups)) return;
    Ui& u = *ui_;
    const int cw = frame_.font().cell_w(), ch = frame_.font().cell_h();
    const int x = std::min(frame_.chrome_left_px(), w), width = std::max(1, w - x - frame_.right_px()), pad_x = frame_.look().edge;
    const u32 cols = static_cast<u32>(std::max(1, (width - 2 * pad_x) / cw));
    const bool command = vim().mode() == Vim::kCommand;
    std::string status = vim().status();
    // The status bar names the mode: "-- INSERT --" is not said again here
    // (what else there is, "recording @q", stays).
    if (frame_.status_px() && !command && vim().message().empty() && status.starts_with("-- ")) {
        const size_t end = status.find(" --", 3);
        if (end != std::string::npos) status.erase(0, status.find_first_not_of(' ', end + 3));
    }
    std::string right = vim().showcmd() + scripts_.script_pending_keys();  // (a count, then what a mapping waits on: "2<Space>f")
    // (With the status bar, the cursor's place and a script's text are there.)
    if (!frame_.status_px()) {
        right.resize(std::max<size_t>(right.size(), 10), ' ');
        if (!scripts_.script_status().empty()) right = scripts_.script_status() + "   " + right;  // (blit.ui.status)
        right += std::to_string(frame_.front_split().cur_line + 1) + "," + std::to_string(frame_.front_cur_col() + 1);
    }
    const int cursor = vim().status_cursor();
    const bool selected = vim().command_selected();
    if (status != u.status || right != u.right || cursor != u.cursor || selected != u.selected || u.line.cols != cols || u.font != frame_.font().generation()) {
        u.status = status;
        u.right = right;
        u.cursor = cursor;
        u.selected = selected;
        u.font = frame_.font().generation();
        u.line.resize(cols, 1);
        Font& font = frame_.font();
        const std::string_view said(status);
        if (command && !said.empty()) {
            // The command line: what kind it is (":", "/" or "?") in the accent, what is typed plain.
            put(u.line, font, 0, put(u.line, font, 0, 0, said.substr(0, 1), ink::kAccent), said.substr(1), ink::kText);
        } else {
            const bool error = status.size() > 2 && status[0] == 'E' && std::isdigit(static_cast<unsigned char>(status[1]));
            const bool mode = status.starts_with("-- ");
            put(u.line, font, 0, 0, said, error ? ink::kError : mode ? ink::kStrong : ink::kText);
        }
        const u32 need = width_of(right);
        if (cols > need + width_of(status) + 2) put(u.line, font, 0, cols - need, right, ink::kMuted);
        if (selected) {  // what Cmd+F put there, lit as a selection is: typing takes its place
            for (u32 k = 1; k < static_cast<u32>(std::max(cursor, 1)) && k < cols; ++k) u.line.cells[k] |= kCellSelected;
        } else if (cursor >= 0 && static_cast<u32>(cursor) < cols) {
            u.line.cells[static_cast<size_t>(cursor)] |= kCellSelected;
        }
    }
    Popup& p = fd.popups[fd.popup_count++];
    p.x = x;
    p.y = h - frame_.status_px() - tall;
    p.w = width;
    p.h = tall;
    p.pad_x = pad_x;
    p.pad_y = (tall - ch) / 2;
    p.cols = u.line.cols;
    p.rows = 1;
    p.cells = u.line.cells.data();
    p.border_px = 0;
    // With something to show (the command line, a message, a recording) it
    // has the status bar's colour, one block with it; empty, the text's, so
    // that no empty band sits over the status bar.
    if (status.empty() && right.empty()) p.bg = frame_.theme_bg();
}

// Lights up the matches of the last search in the split that has the
// keyboard (Vim's hlsearch, or what the find box is looking for in the
// file), worked out again only when the text, the view or the pattern has
// changed; and shows Visual Block mode's rectangle.
void VimFeature::marks(FrameDesc& fd) {
    if (frame_.focus_view() >= fd.view_count) return;
    Ui& u = *ui_;
    GridSpec& grid = fd.views[frame_.focus_view()].grid;
    const Editor& ed = front().ed;
    u.block.clear();
    u64 line0, line1;
    u32 col0, col1;
    if (workspace_.config().modal && front().id == doc_ && layout_.front_split_id() == split_ && vim().block(ed, &line0, &line1, &col0, &col1)) {
        // (On each line the grid shows as much of it as the line has text for.)
        for (u64 line = std::max(line0, grid.top_line); line <= line1 && line < grid.bottom(); ++line) u.block.push_back({line, col0, col1, kDecoSelect});
        if (!u.block.empty()) fd.views[frame_.focus_view()].sel_radius = frame_.look().sel;  // its corners are rounded like any selection's
    }
    // The text cx marked, lit as a match is until the second cx.
    if (u64 lo, hi; workspace_.config().modal && front().id == doc_ && vim().exchange_marked(&lo, &hi) && hi > lo && hi <= ed.buf.size()) {
        const u64 l0 = std::max(ed.buf.line_of(lo), grid.top_line), l1 = std::min(ed.buf.line_of(hi - 1), grid.bottom());
        for (u64 line = l0; line <= l1 && line < ed.buf.line_count(); ++line) {
            const u64 s = ed.buf.line_start(line), a = std::max(lo, s), b = std::min(hi, ed.line_end(line));
            if (b > a) u.block.push_back({line, ed.col_between(s, a), ed.col_between(s, b), kDecoMatch});
        }
    }
    // :s being typed: after each match on show in its lines, what it would become.
    if (const Vim::SubPreview& sp = vim().sub_preview(); workspace_.config().modal && sp.on && front().id == doc_ && layout_.front_split_id() == split_) {
        u.preview_notes.clear();
        u.preview_cells.clear();
        std::vector<std::pair<size_t, u32>> spans;
        const u64 lines = ed.buf.line_count();
        const u64 first = std::max(sp.line0, grid.top_line), last = std::min({sp.line1, grid.bottom() - 1, lines - 1});
        const char* nl = ed.crlf() ? "\r\n" : "\n";
        TextBox box;
        for (u64 line = first; line <= last && line >= first && u.preview_notes.size() < 2000; ++line) {
            const u64 start = ed.buf.line_start(line), end = ed.line_end(line);
            Vim::each_whole(ed.buf, sp.p, start, end + 1, !sp.all, [&](const RegexMatch& m) {
                if (m.start > end) return false;
                std::string with;
                Vim::replacement(m, sp.with, true, [&](u64 a, u64 b) { return ed.buf.text(a, b - a); }, &with, nl);
                for (char& c : with)
                    if (c == '\n' || c == '\r') c = ' ';  // (a line break it would put in, shown as a space)
                if (with.empty()) with = "\xE2\x88\x85";  // (∅: the match would go)
                box.resize(std::max<u32>(1, width_of(with)), 1);
                put(box, frame_.font(), 0, 0, with, ink::kAdded);
                u.preview_notes.push_back({line, ed.col_between(start, std::min(m.end, end)), nullptr, box.cols});
                spans.push_back({u.preview_cells.size(), box.cols});
                u.preview_cells.insert(u.preview_cells.end(), box.cells.begin(), box.cells.begin() + box.cols);
                return true;
            });
        }
        for (size_t i = 0; i < u.preview_notes.size(); ++i) u.preview_notes[i].cells = u.preview_cells.data() + spans[i].first;
        if (!u.preview_notes.empty()) {
            u.preview_all.assign(grid.inserts.begin(), grid.inserts.end());
            u.preview_all.insert(u.preview_all.end(), u.preview_notes.begin(), u.preview_notes.end());
            std::stable_sort(u.preview_all.begin(), u.preview_all.end(), [](const GridNote& a, const GridNote& b) { return a.line != b.line ? a.line < b.line : a.col < b.col; });
            grid.inserts = u.preview_all;
        }
    }
    // gs: each place lit, its label's letter over its first character.
    if (const std::vector<Vim::JumpLabel>& labels = vim().jump_labels(); workspace_.config().modal && !labels.empty() && front().id == doc_ && layout_.front_split_id() == split_) {
        u.label_cells.clear();
        u.label_notes.assign(grid.notes.begin(), grid.notes.end());
        const size_t own = u.label_notes.size();
        u.label_cells.reserve(labels.size());
        for (const Vim::JumpLabel& l : labels) {
            if (l.at > ed.buf.size()) continue;
            const u64 line = ed.buf.line_of(l.at);
            const u32 col = ed.col_between(ed.buf.line_start(line), l.at);
            const u32 len = static_cast<u32>(std::max<size_t>(1, vim().jump_typed()));
            u.block.push_back({line, col, col + len, kDecoMatch});
            if (!l.label) continue;
            for (u32 r = 0; r < grid.rows; ++r) {
                if (grid.line_at(r) != line || col < grid.col_at(r) || col >= grid.end_at(r)) continue;
                u.label_cells.push_back(static_cast<u32>(static_cast<u8>(l.label)) | (kInkAccent << kCellInkShift));
                u.label_notes.push_back({line, col - grid.col_at(r), nullptr, 1, static_cast<i32>(r)});
                break;
            }
        }
        for (size_t i = own; i < u.label_notes.size(); ++i) u.label_notes[i].cells = u.label_cells.data() + (i - own);
        grid.notes = u.label_notes;
    }
    static const Vim::Pattern kNoPattern{};
    const Vim::Pattern* boxed = input_.find_highlight();
    const Vim::Pattern& pat = boxed ? *boxed : workspace_.config().modal ? vim().highlight() : kNoPattern;
    if (pat.empty() || pat.bad()) {
        if (u.block.empty()) return;
        u.all.assign(grid.decos.begin(), grid.decos.end());
        u.all.insert(u.all.end(), u.block.begin(), u.block.end());
        grid.decos = u.all;
        return;
    }
    u64 key = 1469598103934665603ull;
    auto mix = [&](u64 v) { key = (key ^ v) * 1099511628211ull; };
    mix(front().id);
    mix(ed.revision());
    mix(grid.top_line);
    mix(grid.rows);
    mix(grid.rows_key);
    mix(ed.tab_width);
    mix(std::hash<std::string>{}(pat.text));
    mix(reinterpret_cast<u64>(pat.re.get()));
    mix((pat.ignore_case ? 1u : 0u) | (pat.word ? 2u : 0u));
    // (The box may look only in what was selected: nothing outside is lit.)
    const FindBox::Part part = boxed ? input_.find_state().part(ed.buf) : FindBox::Part{0, ed.buf.size() + 1, ed.buf.size()};
    mix(part.lo);
    mix(part.end);
    if (key != u.marks_key && pat.re && pat.re == u.marks_gave_up) {
        u.marks_key = key;
        u.marks.clear();
    } else if (key != u.marks_key) {
        u.marks_key = key;
        u.marks.clear();
        const u32 runs = pat.re ? pat.re->overruns() : 0;
        auto gave_up = [&] {
            if (!pat.re || pat.re->overruns() == runs) return false;
            u.marks_gave_up = pat.re;
            return true;
        };
        constexpr u64 kLineBytes = 8192;  // a longer line is looked at this far
        constexpr size_t kMost = 4000;
        const u64 lines = ed.buf.line_count(), bottom = std::min<u64>(grid.bottom(), lines);
        // A match, a piece on each line of the view it is on. (One of
        // nothing, "^" or "\zs" alone, is not lit.)
        auto mark = [&](u64 a, u64 b) {
            if (b <= a || a < part.lo || b > part.end) return;
            for (u64 line = std::max(ed.buf.line_of(a), grid.top_line); line < bottom && u.marks.size() < kMost; ++line) {
                const u64 start = ed.buf.line_start(line);
                if (start >= b) break;
                const u64 end = ed.line_end(line);
                const u32 c0 = a > start ? ed.col_between(start, std::min(a, end)) : 0;
                const u32 c1 = b > end ? ed.col_between(start, end) + 1 : ed.col_between(start, b);
                u.marks.push_back({line, c0, std::max(c1, c0 + 1), kDecoMatch});
            }
        };
        if (!pat.re) {
            for (u64 line = grid.top_line; line < bottom && u.marks.size() < kMost; ++line) {
                const u64 start = ed.buf.line_start(line);
                const std::string text = ed.buf.text(start, std::min(ed.line_end(line) - start, kLineBytes));
                for (size_t at = Vim::match_in(text, pat, part.lo > start ? std::min<u64>(part.lo - start, text.size()) : 0); at != std::string::npos; at = Vim::match_in(text, pat, at + pat.text.size())) {
                    if (start + at + pat.text.size() > part.end) break;
                    const u32 c0 = ed.col_between(start, start + at), c1 = ed.col_between(start, start + at + pat.text.size());
                    u.marks.push_back({line, c0, std::max(c1, c0 + 1), kDecoMatch});
                }
            }
        } else if (!pat.re->multiline()) {  // line by line, a very long one as far as kLineBytes
            for (u64 line = grid.top_line; line < bottom && u.marks.size() < kMost && !gave_up(); ++line) {
                const u64 start = ed.buf.line_start(line), len = ed.line_end(line) - start;
                Vim::each_whole(ed.buf, pat, std::max(start, part.lo), std::min(start + std::min(len, kLineBytes) + 1, part.top), false, [&](const RegexMatch& m) {
                    mark(m.start, m.end);
                    return u.marks.size() < kMost;
                });
            }
        } else if (grid.top_line < bottom) {  // (a match may run from one line into the next)
            const u64 lo = ed.buf.line_start(grid.top_line), hi = ed.line_end(bottom - 1) + 1;
            Vim::each_whole(ed.buf, pat, std::max(lo, part.lo), std::min(hi, part.top), false, [&](const RegexMatch& m) {
                mark(m.start, m.end);
                return u.marks.size() < kMost;
            });
            gave_up();
        }
    }
    if (u.marks.empty() && u.block.empty()) return;
    // With whatever the language server has underlined.
    u.all.assign(grid.decos.begin(), grid.decos.end());
    u.all.insert(u.all.end(), u.marks.begin(), u.marks.end());
    u.all.insert(u.all.end(), u.block.begin(), u.block.end());
    grid.decos = u.all;
}

// The bottom line as last drawn, for the tests: what is on its left, and
// on its right (the keys of a command or a mapping under way).
std::string VimFeature::line_dump() const { return ui_->status + " | " + ui_->right; }

// Where things stand, on one line (for the tests): the mode, the bottom
// line, the cursor's line and column, and the text of the cursor's line.
std::string VimFeature::dump() {
    attach();
    static const char* const modes[] = {"NORMAL", "INSERT", "REPLACE", "VISUAL", "V-LINE", "COMMAND", "V-BLOCK"};
    const Editor& ed = front().ed;
    const u64 line = ed.buf.line_of(ed.cursor()), start = ed.buf.line_start(line);
    std::string status = vim().status();
    if (vim().command_selected()) status = status.substr(0, 1) + "[" + status.substr(1) + "]";  // (what Cmd+F put there, selected)
    return std::string(modes[vim().mode()]) + " | " + status + " | " + std::to_string(line + 1) + ":" + std::to_string(ed.cursor() - start + 1) + " | " +
           ed.buf.text(start, std::min<u64>(ed.line_end(line) - start, 200));
}

// <C-^>: the document this split showed before the one in front (with a
// count, its tab of that number), if it is still one of the split's.
void VimFeature::alternate(i64 n) {
    const std::vector<Doc*> tabs = layout_.split_tabs(input_.keys_split());
    if (n > 0) {
        if (static_cast<size_t>(n) > tabs.size()) return vim().say("E86: Buffer " + std::to_string(n) + " does not exist");
        return layout_.tab_focus_at(input_.keys_split(), static_cast<size_t>(n - 1));
    }
    const auto it = ui_->alt.find(layout_.front_split_id());
    if (it != ui_->alt.end())
        for (size_t i = 0; i < tabs.size(); ++i)
            if (tabs[i]->id == it->second) return layout_.tab_focus_at(input_.keys_split(), i);
    vim().say("E23: No alternate file");
}

// A box of lines over the text (:ls and the like, what :!CMD printed), Esc closes it.
void VimFeature::float_box(std::string title, std::vector<std::string> lines) {
    if (!scripts_.script_ensure()) return;
    ScriptUi& s = *scripts_.script_ui();
    ScriptUi::Float f;
    f.id = s.next_float++;
    f.lines = std::move(lines);
    if (f.lines.size() > 400) f.lines.erase(f.lines.begin(), f.lines.end() - 400);  // (the end of a long output)
    f.title = std::move(title);
    f.at = kAtCenter;
    f.doc = front().id;
    f.cursor = front().ed.cursor();
    s.floats.push_back(std::move(f));
    status_.redraw();
}

std::string VimFeature::float_dump() {
    if (!scripts_.script_ui() || scripts_.script_ui()->floats.empty()) return "no box";
    const ScriptUi::Float& f = scripts_.script_ui()->floats.back();
    std::string out = f.title;
    for (const std::string& l : f.lines) out += " / " + l;
    return out;
}

// What a filter printed, its lines ended as the file's are. A \r before a
// line break is part of the break where the file's lines, or all of these,
// end in one; any other is the text's.
static std::string shell_lines(const std::string& out, std::string_view nl) {
    const auto breaks = std::ranges::count(out, '\n');
    size_t both = 0;
    for (size_t at = out.find("\r\n"); at != std::string::npos; at = out.find("\r\n", at + 2)) ++both;
    const bool cr = nl.size() == 2 || (breaks > 0 && both == static_cast<size_t>(breaks));
    std::string text;
    for (size_t at = 0; at < out.size();) {
        const size_t e = std::min(out.find('\n', at), out.size());
        text.append(out, at, e - at - (cr && e > at && out[e - 1] == '\r' ? 1 : 0)).append(nl);
        at = e + 1;
    }
    return text;
}

// :!CMD and the rest, run by the shell in the file's folder (on its
// machine), off the main thread: what it prints is shown, or takes the
// place of the lines given to it, or goes under the line, when it ends.
void VimFeature::shell(const VimRequest& q) {
    Doc& d = front();
    std::string host, there;
    const std::string full = d.ed.path.empty() ? std::string() : full_path(d.ed.path);
    const bool remote = !full.empty() && split_remote(full, &host, &there);
    const std::string file = remote ? there : full;
    EngineSpec spec;
    spec.host = host;
    spec.argv = {"/bin/sh", "-c", q.arg};
    if (!file.empty()) spec.cwd = parent_of(file);
    else if (const std::string root = layout_.panel_root_dir(); !root.empty() && !is_remote(root)) spec.cwd = root;
    spec.input = q.name;
    spec.raw = q.ranged || q.n == 2;  // (what goes into the text goes there as it was printed)
    spec.timeout_ms = 10 * 60'000;
    Ui::ShellRun run;
    run.state = std::make_shared<Ui::Shell>();
    run.q = q;
    run.doc = d.id;
    run.rev = d.ed.revision();
    std::shared_ptr<Ui::Shell> st = run.state;
    run.engine = Engine::run(
        std::move(spec),
        [st](std::string_view line, Engine::Stream s) {
            std::lock_guard l(st->mu);
            (s == Engine::kErr ? st->err : st->out).append(line).push_back('\n');
        },
        [st](const EngineExit& x) {
            {
                std::lock_guard l(st->mu);
                st->exit = x;
                st->done = true;
            }
            post_wake(Wake::kShell);
        });
    ui_->shells.push_back(std::move(run));
    vim().say(":!" + q.arg);
}

bool VimFeature::shell_busy() const { return !ui_->shells.empty(); }

void VimFeature::shell_done() {
    std::vector<Ui::ShellRun>& runs = ui_->shells;
    for (size_t i = 0; i < runs.size();) {
        Ui::ShellRun& r = runs[i];
        std::string out, err;
        EngineExit ex;
        {
            std::lock_guard l(r.state->mu);
            if (!r.state->done) {
                ++i;
                continue;
            }
            out = std::move(r.state->out);
            err = std::move(r.state->err);
            ex = r.state->exit;
        }
        const VimRequest q = std::move(r.q);
        const u64 doc_id = r.doc, rev = r.rev;
        runs.erase(runs.begin() + static_cast<std::ptrdiff_t>(i));
        const std::string title = ":!" + q.arg;
        if (!ex.started) {
            vim().say("E282: " + (ex.error.empty() ? std::string("the shell could not be started") : ex.error));
            status_.keep_message(vim().message(), 0);
            continue;
        }
        Doc* d = docs_.find_doc(doc_id);
        if ((q.ranged || q.n == 2) && d) {
            // The lines given to it replaced by what it printed (:r !: put under the line).
            if (ex.code != 0 && out.empty()) {
                std::string why = err;
                while (!why.empty() && why.back() == '\n') why.pop_back();
                vim().say("shell returned " + std::to_string(ex.code) + (why.empty() ? std::string() : ": " + why.substr(why.rfind('\n') + 1)));
                status_.keep_message(vim().message(), 0);
                continue;
            }
            if (d->ed.revision() != rev) {
                vim().say(title + ": the file changed while it ran, and was left as it is");
                continue;
            }
            Editor& ed = d->ed;
            const char* nl = ed.crlf() ? "\r\n" : "\n";
            std::string text = shell_lines(out, nl);
            const u64 l0 = std::min<u64>(q.line0, ed.buf.line_count() - 1), l1 = std::min<u64>(q.line1, ed.buf.line_count() - 1);
            ed.begin_group();
            u64 lo, hi;
            if (q.n == 2) {  // under line l1
                lo = hi = l1 + 1 < ed.buf.line_count() ? ed.buf.line_start(l1 + 1) : ed.buf.size();
                if (hi == ed.buf.size() && (ed.buf.size() == 0 || ed.buf.text(ed.buf.size() - 1, 1) != "\n")) text = nl + text.substr(0, text.size() - std::strlen(nl));
            } else {
                lo = ed.buf.line_start(l0);
                hi = l1 + 1 < ed.buf.line_count() ? ed.buf.line_start(l1 + 1) : ed.buf.size();
                if (hi == ed.buf.size() && !q.name.ends_with('\n') && text.ends_with(nl)) text.resize(text.size() - std::strlen(nl));  // (a last line with no line break: still none)
            }
            ed.replace(lo, hi, text);
            ed.end_group();
            const u64 lines = static_cast<u64>(std::count(out.begin(), out.end(), '\n'));
            if (d == docs_.front_doc()) {
                const u64 to = q.n == 2 ? std::min<u64>(l1 + 1, ed.buf.line_count() - 1) : l0;
                vim().jump(ed, ed.buf.line_start(to));
                vim().say(q.n == 2 ? std::to_string(lines) + (lines == 1 ? " line" : " lines") + " read" : std::to_string(l1 - l0 + 1) + (l1 == l0 ? " line" : " lines") + " filtered");
            }
            status_.redraw();
            continue;
        }
        // What it printed, in a box (nothing: a word on the bottom line).
        std::vector<std::string> lines = split_lines(out);
        for (std::string& l : split_lines(err)) lines.push_back(std::move(l));
        while (!lines.empty() && lines.back().empty()) lines.pop_back();
        if (ex.code != 0) lines.push_back("shell returned " + std::to_string(ex.code));
        if (lines.empty()) vim().say(title);
        else if (lines.size() == 1) vim().say(lines[0]), status_.keep_message(lines[0], 0);
        else float_box(title, std::move(lines));
        status_.redraw();
    }
}

// Tab on the command line (after :set's own, applua.cpp): the command's
// name being typed, then a file's name for the commands that take one,
// from the project's folder (a folder's with "/" after it, to go on into).
// Tab again goes on to the next, Shift+Tab back. False: not a ":" line.
bool VimFeature::complete(int by) {
    const std::string line = vim().status();
    if (line.size() < 1 || line[0] != ':' || vim().mode() != Vim::kCommand) return false;
    Ui& u = *ui_;
    if (line != u.complete_made || u.complete.empty()) {
        u.complete.clear();
        const std::string typed = line.substr(1);
        // Past the range ("%", "'<,'>", "3,5"), the name.
        size_t at = 0;
        while (at < typed.size() && std::strchr(" :%.,;$+-0123456789", typed[at])) ++at;
        if (at + 1 < typed.size() && typed[at] == '\'') at += 2;
        while (at < typed.size() && std::strchr(" ,;'<>+-0123456789", typed[at])) ++at;
        size_t end = at;
        while (end < typed.size() && std::isalpha(static_cast<u8>(typed[end]))) ++end;
        const std::string name = typed.substr(at, end - at);
        if (end == typed.size()) {
            static constexpr const char* kNames[] = {
                "buffers", "close", "copy", "delete", "display", "edit", "enew", "exit", "files", "find", "global", "grep", "join", "jumps", "ls", "lua", "luafile", "mark",
                "marks", "messages", "move", "new", "nohlsearch", "normal", "print", "quit", "quitall", "read", "redo", "registers", "set", "sort", "source", "split",
                "substitute", "tabedit", "tabnew", "tabnext", "tabprevious", "undo", "vglobal", "vimgrep", "vsplit", "wall", "write", "wq", "wqall", "xall", "yank"};
            for (const char* n : kNames)
                if (std::string_view(n).starts_with(name)) u.complete.push_back(n);
            if (scripts_.script_ui())
                for (const ScriptUi::Command& c : scripts_.script_ui()->commands)
                    if (c.name.starts_with(name)) u.complete.push_back(c.name);
            std::sort(u.complete.begin(), u.complete.end());
            u.complete_head = typed.substr(0, at);
        } else {
            static constexpr const char* kFiles[] = {"e", "edit", "tabe", "tabedit", "tabnew", "new", "sp", "split", "vs", "vsp", "vsplit", "w", "write", "wq", "x",
                                                     "r", "read", "so", "source", "luafile", "fin", "find"};
            if (std::none_of(std::begin(kFiles), std::end(kFiles), [&](const char* f) { return name == f; })) return true;
            const size_t start = typed.rfind(' ') + 1;
            if (start <= end) return true;
            const std::string word = typed.substr(start);
            const size_t slash = word.rfind('/');
            const std::string dir_part = slash == std::string::npos ? std::string() : word.substr(0, slash + 1), leaf = word.substr(dir_part.size());
            std::string base;
            if (!dir_part.empty() && dir_part[0] == '/') base = dir_part;
            else if (dir_part.starts_with("~/")) base = from_tilde(dir_part);
            else {
                const std::string root = layout_.panel_root_dir();
                base = (!root.empty() ? root : workspace_.default_workdir()) + "/" + dir_part;
            }
            if (is_remote(base)) return true;  // (another machine's folders: not listed from here)
            for (const FsEntry& e : fs_list(base)) {
                if (!e.name.starts_with(leaf) || (e.name[0] == '.' && (leaf.empty() || leaf[0] != '.'))) continue;
                u.complete.push_back(dir_part + e.name + (e.dir ? "/" : ""));
            }
            u.complete_head = typed.substr(0, start);
        }
        if (u.complete.empty()) return true;  // (nothing fits: the Tab is no use to the line either)
        u.complete_at = by > 0 ? 0 : u.complete.size() - 1;
    } else {
        const size_t n = u.complete.size();
        u.complete_at = (u.complete_at + n + (by > 0 ? 1 : n - 1)) % n;
    }
    const std::string text = u.complete_head + u.complete[u.complete_at];
    vim().open_command(front().ed, ':', text, false);
    u.complete_made = ":" + text;
    status_.redraw();
    return true;
}


// ---------------------------------------------------------------- the command-line window

// q:, q/ and q? (and <C-f> on the command line): the history of commands or
// of searches in a split below, a line each, the oldest first and the line
// being typed last, the cursor on it. It is text to edit like any other;
// Enter (in Normal or Insert mode) runs the line it is on, in the split the
// window was opened from, and the window goes; :q closes it.
void VimFeature::cmdwin_open(char kind, const std::string& typed) {
    if (!input_.keys_split() || !docs_.front_doc() || layout_.split_floating(input_.keys_split())) return;
    bool open = false;  // (one at a time: Vim's E11)
    layout_.each_tab([&](Doc& d, bool) { open = open || d.cmdwin; });
    if (open) {
        vim().say("E11: Invalid in command-line window; <CR> executes, CTRL-C quits");
        return;
    }
    const char which = kind == ':' || kind == '?' ? kind : '/';  // (q?'s searches backward)
    const u64 from = layout_.front_split_id();
    Doc* d = layout_.split_under_new(0.72f);  // (a few lines high, as Vim's)
    if (!d) return;
    d->cmdwin = which;
    d->cmdwin_from = from;
    d->title = which == ':' ? "Command-line history" : "Search history";
    std::string text;
    for (const std::string& h : vim().history_of(which)) text += h + "\n";
    text += typed;
    d->ed.insert(text);
    d->ed.mark_saved();
    layout_.tab_focus_at(input_.keys_split(), 0);
    d->ed.move_to(d->ed.buf.line_start(d->ed.buf.line_count() - 1), false);
    attach();
    if (!typed.empty()) vim().keys(d->ed, "$");
    status_.redraw();
}

bool VimFeature::cmdwin_run() {
    if (!input_.keys_split() || !docs_.front_doc() || !front().cmdwin) return false;
    Doc& d = front();
    const char kind = d.cmdwin;
    const u64 from = d.cmdwin_from;
    const u64 line = d.ed.buf.line_of(d.ed.cursor());
    const u64 ls = d.ed.buf.line_start(line);
    std::string text = d.ed.buf.text(ls, d.ed.line_end(line) - ls);
    if (vim().mode() == Vim::kInsert || vim().mode() == Vim::kReplace) vim().keys(d.ed, "<Esc>");
    d.ed.mark_saved();
    layout_.tab_close_here(d.id);
    layout_.split_focus_id(from);
    if (!input_.keys_split() || !docs_.front_doc()) return true;
    attach();
    if (text.empty()) return true;
    vim().open_command(front().ed, kind, text, false);
    VimKey enter;
    enter.kind = VimKey::kEnter;
    input_.vim_after(feed(enter));
    return true;
}

}  // namespace blit

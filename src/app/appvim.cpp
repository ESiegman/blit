// Modal editing in the application: keys and typed text on their way to Vim
// (vim.cpp), what Vim asks for in return (save, close, another split), the
// line at the bottom of the window that shows the command being typed and
// Vim's messages (and the mode, when there is no status bar to show it),
// and the search matches lit up in the text.
#include <algorithm>
#include <cmath>
#include <cstring>

#include <SDL3/SDL.h>

#include "app.hpp"
#include "appfind.hpp"
#include "applsp.hpp"
#include "appgit.hpp"
#include "appremote.hpp"
#include "appdocs.hpp"
#include "applibrary.hpp"
#include "appnumber.hpp"
#include "builds.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "grammars.hpp"
#include "lsp.hpp"
#include "safewrite.hpp"
#include "scripthooks.hpp"
#include "engine.hpp"
#include "vim.hpp"
#include "wake.hpp"
#include "filelist.hpp"
#include "buildscan.hpp"
#include "look.hpp"
#include "remote.hpp"
#include "textbox.hpp"
#include "utf8.hpp"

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
                    "systemverilog verilog devicetree "},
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
        {&kBrackets, " rust go zig kotlin swift json json5 jsonc css scss wgsl scala tcl devicetree linkerscript "},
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

struct App::VimUi {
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
    std::string comment_path, comment_lang;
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

void App::vim_create() {
    vimui_ = std::make_shared<VimUi>();
    vim_->clipboard_get = [] {
        char* t = SDL_GetClipboardText();
        std::string s = t ? t : "";
        SDL_free(t);
        return s;
    };
    vim_->clipboard_set = [this](const std::string& s) { clip_set(s); };
    vim_->on_yank = [this](const std::string& s, bool linewise) { clip_note(s, linewise); };  // (the clipboard history)
#if defined(__linux__)
    vim_->primary_get = [this]() -> std::string {
        if (!cfg_.primary_selection) return clip_get();
        char* t = SDL_GetPrimarySelectionText();
        std::string s = t ? t : "";
        SDL_free(t);
        return s;
    };
    vim_->primary_set = [this](const std::string& s) {
        if (!cfg_.primary_selection) return clip_set(s);
        SDL_SetPrimarySelectionText(s.c_str());
        primary_last_ = s;
    };
#endif
    // (Commands with a capital: the scripts', and blit's own for plugins, which make a Lua state when there is none.)
    vim_->has_user_command = [this](std::string_view name) {
        static constexpr std::string_view kPlug[] = {"PlugInstall", "PlugUpdate", "PlugList", "PlugRestore", "PlugLoad", "PlugReload", "PlugUnload", "Calc", "Undotree", "Hex", "Scratch", "Clipboard"};
        if (std::ranges::find(kPlug, name) != std::end(kPlug)) return true;
        return script_has_command(name);
    };
    vim_->word_mate = [this](u64 at, u64* to) { return pane_ && pane_->doc && pane_->doc->syntax.active() && pane_->doc->syntax.structure().word_mate(at, to); };
    vim_->word_block = [this](u64 at, u32 count, u64* open, u64* open_end, u64* close, u64* close_end) {
        if (!pane_ || !pane_->doc || !pane_->doc->syntax.active()) return false;
        const SyntaxWords* w = pane_->doc->syntax.structure().word_block(at, count);
        if (!w) return false;
        *open = w->open, *open_end = w->open_end, *close = w->close, *close_end = w->close_end;
        return true;
    };
    vim_->scopes = [this](std::vector<Vim::Scope>* out) {
        if (!pane_ || !pane_->doc || !pane_->doc->syntax.active()) return;
        for (const SyntaxScope& s : pane_->doc->syntax.structure().scopes) out->push_back({s.start, s.end, s.name_at, s.kind});
    };
    vim_->nodes_around = [this](u64 lo, u64 hi, std::vector<std::pair<u64, u64>>* out) {
        return pane_ && pane_->doc && pane_->doc->syntax.active() && pane_->doc->syntax.ask_around(pane_->doc->ed.buf, lo, hi, out);
    };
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

std::string App::vim_state_text() {
    return vim_->state_text([this](u64 buffer, u64 off, std::string* path, u64* line, u64* col) {
        const Doc* d = find_doc(buffer);
        return d && mark_place(*d, off, path, line, col);
    }) + jumps_text();
}

void App::vim_state_take(std::string_view text) {
    vim_->state_take(text);
    jumps_take(text);
    for (const std::unique_ptr<Pane>& p : panes_)  // (the documents open: their marks from the file now)
        for (const std::shared_ptr<Doc>& d : p->docs) vim_marks_in(*d);
}

void App::vim_marks_in(Doc& d) {
    if (d.ed.path.empty() || !d.title.empty() || d.loading || d.term) return;
    vim_->marks_for(d.id, full_path(d.ed.path), [&](u64 line, u64 col) {
        const Buffer& b = d.ed.buf;
        const u64 l = std::min<u64>(line, b.line_count() ? b.line_count() - 1 : 0), start = b.line_start(l);
        return std::min(start + col, d.ed.line_end(l));
    });
}

// A document closed: its marks kept by its file.
void App::vim_doc_closed(const Doc& d) {
    vim_->marks_away(d.id, [&](u64, u64 off, std::string* path, u64* line, u64* col) { return mark_place(d, off, path, line, col); });
}

void App::vim_attach() {
    if (!cfg_.modal || !font_) return;
    Doc& d = *pane_->doc;
    if (vim_doc_ != d.id || vim_pane_ != pane_->id) {
        if (VimUi& u = *vimui_; u.mc_group) {  // (a command at the primary left half typed: its undo step closed where it was open)
            if (Doc* old = find_doc(vim_doc_); old && &old->ed == u.mc_group) old->ed.end_group();
            u.mc_group = nullptr;
            u.mc_keys.clear();
            u.mc_before.reset();
        }
        if (Doc* old = find_doc(vim_doc_); old && old != &d) {
            vim_->suspend(old->ed);
            old->ed.watch = nullptr;
        } else if (old == &d) {  // (the same file, in another split: left, and taken up there)
            vim_->suspend(d.ed);
        } else {
            vim_->forget();
        }
        if (vim_pane_ == pane_->id && vim_doc_ != d.id && find_doc(vim_doc_)) vimui_->alt[pane_->id] = vim_doc_;  // (for <C-^>)
        vim_doc_ = d.id;
        vim_pane_ = pane_->id;
        vim_->buffer_id = d.id;  // (before resume(): the places kept for this document come back)
        vim_->resume(d.ed);
        d.ed.watch = vim_.get();     // marks and the like move with the text
        vim_marks_in(d);  // (the marks a state file kept for its file, or a closed tab of it had)
        pane_->cache_rev = ~0ull;
    }
    vim_->buffer_id = d.id;
    vim_->read_only = d.read_only || d.vendor_locked();
    vim_->read_only_why = d.vendor_locked() ? std::string(d.vendored == "generated" ? "This file says it was generated" : d.vendored == "binary" ? "A binary file (it has NUL bytes)" : "Vendored code (" + d.vendored + ")") +
                                                 ": not changed here (\"Allow editing this vendored file\" lets you change it)"
                                           : std::string();
    const u64 ch = static_cast<u64>(text_ch());
    vim_->view_top = static_cast<u64>(std::max(0.0, pane_->target_y)) / ch;
    vim_->view_rows = static_cast<u32>(std::max(1, visible_rows()));
    vim_->shift = indent_unit();
    vim_->paste_reindent = cfg_.paste_reindent;
    vim_->paste_prompts = cfg_.paste_strip_prompts;
    vim_->paste_python = file_language() == "python";
    vim_->ignore_case = cfg_.ignore_case;
    vim_->smart_case = cfg_.smart_case;
    vim_language();
}

// The comment markers and indentation rules of the document in front's
// language, for Vim (and for Enter and a closer typed without it):
// looked up again for another document, file or language.
void App::vim_language() {
    const Doc& d = *pane_->doc;
    VimUi& u = *vimui_;
    if (u.comment_doc != d.id || u.comment_path != d.ed.path || u.comment_lang != d.lang) {
        u.comment_doc = d.id;
        u.comment_path = d.ed.path;
        u.comment_lang = d.lang;
        // (The settings' comment for the language first; for an alias, what
        // the language whose grammar it uses has, where it has none.)
        const std::string lang = file_language();
        const std::vector<GrammarSource> list = grammar_list(cfg_.grammars);
        const GrammarSource* g = find_grammar(list, lang);
        const std::string parser = grammar_parser(list, lang);
        if (g && !g->comment.empty()) comment_from(g->comment, &vim_->comment_left, &vim_->comment_right);
        else comment_marks(lang, &vim_->comment_left, &vim_->comment_right);
        if (vim_->comment_left.empty() && parser != lang) comment_marks(parser, &vim_->comment_left, &vim_->comment_right);
        vim_->indent_rules = indent_rules(lang);
        if (!vim_->indent_rules) vim_->indent_rules = indent_rules(parser);
    }
}

// A level of indentation in the document in front: a tab, or so many spaces.
std::string App::indent_unit() {
    const u32 step = indent_step();  // (first: it may guess whether the file has tabs)
    return pane_->doc->indent_tabs ? std::string("\t") : std::string(step, ' ');
}

bool App::vim_selection(u64* lo, u64* hi) const {
    // (Visual Block mode's rectangle is no run of text: vim_marks() draws it.)
    if (!cfg_.modal || !vim_->visual() || vim_->mode() == Vim::kVisualBlock || pane_->doc->id != vim_doc_ || pane_->id != vim_pane_) return false;
    vim_->visual_range(pane_->doc->ed, lo, hi);
    return true;
}

// Where Ctrl is the editor's key and Vim's alike: whether this one is
// Vim's before any of the editor's shortcuts look at it. It is when modes
// are on, the text has the keyboard (not a box, the side panel or a tab of
// another kind), and Vim has a use for it in the mode it is in. A command
// run from the command search is the editor's whatever its keys, and so
// are Ctrl+N and Ctrl+P while a completion list is open (they go through
// it, as Vim's would through its own).
bool App::vim_owns_key(const SDL_KeyboardEvent& k) {
    if (!kCtrlShared || !cfg_.modal || command_sending_) return false;
    if (!(k.mod & SDL_KMOD_CTRL) || (k.mod & (SDL_KMOD_SHIFT | SDL_KMOD_ALT | SDL_KMOD_GUI))) return false;
    if (find_open_ || panel_has_keyboard()) return false;
    const Doc& d = *pane_->doc;
    if (d.drawn_over()) return false;
    if ((k.key == SDLK_N || k.key == SDLK_P) && lsp().lsp_completing()) return false;
    vim_attach();
    return vim_takes_ctrl(k.key, vim_->mode() == Vim::kInsert || vim_->mode() == Vim::kReplace);
}

std::string App::key_taken_by(const SDL_KeyboardEvent& k) {
    if (!kCtrlShared || !(k.mod & SDL_KMOD_CTRL) || (k.mod & (SDL_KMOD_SHIFT | SDL_KMOD_GUI))) return {};
    const Doc& d = *pane_->doc;
    if (d.term) {  // (termtabs.cpp's TermTabs::key: Ctrl and Ctrl+Alt with a character are the program's)
        const bool arrow = k.key == SDLK_LEFT || k.key == SDLK_RIGHT || k.key == SDLK_UP || k.key == SDLK_DOWN;
        return k.key < 128 && !arrow ? "the terminal program's" : "";
    }
    if (!cfg_.modal || (k.mod & SDL_KMOD_ALT) || d.drawn_over()) return {};
    vim_attach();
    const Vim::Mode m = vim_->mode();
    const bool insert = m == Vim::kInsert || m == Vim::kReplace;
    if (!vim_takes_ctrl(k.key, insert)) return {};
    return insert ? "Vim's in Insert mode" : vim_->visual() ? "Vim's in Visual mode" : "Vim's in Normal mode";
}

// A key press. True if it was Vim's (or is nobody's: outside Insert mode a
// key Vim has no use for does nothing).
bool App::vim_key(const SDL_KeyboardEvent& k) {
    if (!cfg_.modal || (k.mod & SDL_KMOD_GUI)) return false;
    vim_attach();
    const bool ctrl = k.mod & SDL_KMOD_CTRL, alt = k.mod & SDL_KMOD_ALT, shift = k.mod & SDL_KMOD_SHIFT;
    const bool insert = vim_->mode() == Vim::kInsert || vim_->mode() == Vim::kReplace;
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
            if (ctrl && !alt && vim_takes_ctrl(k.key, insert)) {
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
            vim_->keys(pane_->doc->ed, k.key == SDLK_HOME ? "gg" : "G");
            vim_after(Vim::kHandled);
        }
        return true;
    }
    if (v.kind == VimKey::kEnter && !shift && !alt && !ctrl && (vim_->idle() || insert) && vim_cmdwin_run()) return true;
    if (!insert) lsp().lsp_close(LspFeature::kPopHover);
    const u32 r = vim_feed(v);
    vim_after(r);
    if (insert && r) lsp().lsp_after_key(k.key);
    return r != 0 || !insert;
}

// A key to Vim; with more carets than one, to each in turn, Vim as it was
// before the key for every one (its Visual mode beginning where that caret
// has it), and as the last one left it after. What is not about a place in
// the text runs once, at the primary: what is typed on the command line or
// in a search, undo and redo (which leave one caret), a macro begun or
// played.
u32 App::vim_feed(const VimKey& v) {
    Editor& ed = pane_->doc->ed;
    VimUi& u = *vimui_;
    const bool fresh = !vim_->pending() && vim_->showcmd().empty() && !vim_->awaiting_char();
    const bool normal = vim_->mode() == Vim::kNormal;
    const bool typing = vim_->mode() == Vim::kInsert || vim_->mode() == Vim::kReplace;
    const bool once = !ed.multi() || vim_->mode() == Vim::kCommand ||
                      (fresh && normal && !v.kind && ((v.ch == 'u' && !v.ctrl) || (v.ch == 'r' && v.ctrl) || v.ch == 'q' || v.ch == '@' || v.ch == ':' || v.ch == '/' || v.ch == '?'));
    std::vector<Vim::CaretOp> ops;
    auto finish = [&](u32 r) {
        for (Vim::CaretOp& op : vim_->take_caret_ops()) ops.push_back(std::move(op));
        vim_->apply_carets(ed, ops);
        return r;
    };
    if (once && u.mc_keys.empty()) return finish(vim_->feed(ed, v));
    if (!vim_->follow && !typing && vim_->mode() != Vim::kCommand) {
        // Without 'follow': the keys go to the primary alone, and a command
        // that changed the text (or went on into Insert mode) is done again
        // at each of the other carets, Vim as it was before it there, all
        // one step to undo.
        if (u.mc_keys.empty()) {
            u.mc_before = *vim_;
            u.mc_revision = ed.revision();
            ed.begin_group(ed.cursor());
            u.mc_group = &ed;
        }
        u.mc_keys.push_back(v);
        const u32 r = vim_->feed(ed, v);
        for (Vim::CaretOp& op : vim_->take_caret_ops()) ops.push_back(std::move(op));
        const bool now_typing = vim_->mode() == Vim::kInsert || vim_->mode() == Vim::kReplace;
        if (!vim_->idle() && !now_typing && vim_->mode() != Vim::kCommand) return finish(r);
        if ((ed.revision() != u.mc_revision || now_typing) && ops.empty()) {
            const Vim after = *vim_;
            ed.each_other_caret([&] {
                *vim_ = *u.mc_before;
                for (const VimKey& k : u.mc_keys) vim_->feed(ed, k);
                Editor::Caret c = ed.caret();
                c.anchor = c.cursor;
                ed.set_caret(c);
            });
            *vim_ = after;
        }
        u.mc_keys.clear();
        u.mc_before.reset();
        if (u.mc_group == &ed) ed.end_group();
        u.mc_group = nullptr;
        return finish(r);
    }
    const Vim before = *vim_;
    Vim after = *vim_;
    u32 r = 0;
    ed.each_caret([&] {
        *vim_ = before;
        if (vim_->visual()) vim_->set_visual_start(ed.anchor());
        r |= vim_->feed(ed, v);
        for (Vim::CaretOp& op : vim_->take_caret_ops()) ops.push_back(std::move(op));
        // (The caret keeps where its Visual mode began as its anchor; out of it, none.)
        Editor::Caret c = ed.caret();
        c.anchor = vim_->visual() ? vim_->visual_start() : c.cursor;
        ed.set_caret(c);
        after = *vim_;
    });
    *vim_ = after;
    if (vim_->visual()) vim_->set_visual_start(ed.anchor());
    return finish(r);
}

// Typed text: in Insert mode it goes into the document, elsewhere each
// character is a command.
void App::vim_text(const char* text) {
    vim_attach();
    if (vim_->mode() != Vim::kInsert && vim_->mode() != Vim::kReplace) lsp().lsp_close(LspFeature::kPopHover);
    const u8* p = reinterpret_cast<const u8*>(text);
    const size_t n = std::strlen(text);
    u32 all = 0;
    std::string typed;
    for (size_t i = 0; i < n;) {
        const Decoded d = decode_utf8(p + i, n - i);
        i += d.len;
        VimKey v;
        v.ch = d.cp;
        const u32 r = vim_feed(v);
        all |= r;
        if (r & Vim::kTyped) typed += vim_->typed();
        if (script_modes_) script_mode_seen();  // (each change of mode, for the scripts' handlers)
    }
    vim_after(all);
    if (!typed.empty()) lsp().lsp_typed(typed);
}

// gf: the file named under the cursor; "path:line[:col]", as a compiler
// or a log writes it, at that line. A name that is not a whole path is
// looked for beside the file in front first (where a quoted include is
// from), then in the working folder. One that is in neither is said so,
// rather than opened as a new, empty file. (On another machine it cannot
// be looked for here: it is asked for beside the file, and said so there
// if it is not.)
void App::open_named(std::string name) {
    // In a Verilog file list (.f), a word names a path as the list says it
    // ("+incdir+rtl/inc", "-Iinc", "-F sub.f"), from the list's own folder.
    if (const std::string& me = pane_->doc->ed.path; me.ends_with(".f") || me.ends_with("verible.filelist")) {
        const std::string self = full_path(me);
        std::string host, there;
        const bool far = split_remote(self, &host, &there);
        const std::string mine = far ? there : self;
        const std::string path = filelist_path_at(name, mine.substr(0, mine.rfind('/')));
        if (path.empty()) return vim_->say(name + " names no file");
        const std::string full = far ? self.substr(0, self.size() - there.size()) + path : path;
        SDL_PathInfo info;
        if (!far && SDL_GetPathInfo(full.c_str(), &info) && info.type == SDL_PATHTYPE_DIRECTORY) return vim_->say(full + " is a folder");
        if (!far && !SDL_GetPathInfo(full.c_str(), &info)) return vim_->say("No file " + full);
        lsp().remember_place();
        open_path(full.c_str(), true);
        return;
    }
    if (!name.empty() && name[0] == '~' && SDL_getenv("HOME")) name = std::string(SDL_getenv("HOME")) + name.substr(1);
    while (name.size() > 1 && name.back() == ':') name.pop_back();
    u32 at[2] = {0, 0};
    int numbers = 0;
    for (; numbers < 2; ++numbers) {
        const size_t colon = name.rfind(':');
        if (colon == std::string::npos || colon == 0 || colon + 1 == name.size() || name.size() - colon > 9 ||
            !std::all_of(name.begin() + static_cast<std::ptrdiff_t>(colon) + 1, name.end(), [](char c) { return c >= '0' && c <= '9'; }))
            break;
        at[numbers] = static_cast<u32>(std::atoi(name.c_str() + colon + 1));
        name.resize(colon);
    }
    const u32 line = numbers == 2 ? at[1] : at[0], col = numbers == 2 ? at[0] : 0;
    // A folder and the name in it, each on its machine ("ssh://host" and the path there).
    auto join = [&](const std::string& dir) {
        std::string host, there;
        if (!split_remote(dir, &host, &there)) return tidy_path(name[0] == '/' ? name : dir + "/" + name);
        return dir.substr(0, dir.size() - there.size()) + tidy_path(name[0] == '/' ? name : there + "/" + name);
    };
    std::vector<std::string> dirs;
    const std::string here = full_path(pane_->doc->ed.path);  // (a file named from its own folder is "a.frag")
    if (const size_t slash = here.rfind('/'); slash != std::string::npos) dirs.push_back(here.substr(0, slash));
    if (name.empty()) return;
    if (name[0] != '/' || dirs.empty()) {
        const std::string* root = panel_root();
        dirs.push_back(root ? *root : default_workdir());
    }
    std::string path;
    for (const std::string& dir : dirs) {
        const std::string full = join(dir);
        SDL_PathInfo info;
        if (is_remote(full) || (SDL_GetPathInfo(full.c_str(), &info) && info.type == SDL_PATHTYPE_FILE)) {
            path = full;
            break;
        }
    }
    if (path.empty() && !is_remote(dirs.back())) path = path_mapped(name);  // (a path printed somewhere else: a container's, CI's; paths.map)
    if (path.empty()) {
        vim_->say("No file " + name);
        return;
    }
    if (line) {
        go_to_place(path, line, col);
        return;
    }
    lsp().remember_place();
    open_path(path.c_str(), true);
}

// After Vim has had keys: carry out what it asked for, follow the cursor.
void App::vim_after(u32 result) {
    (void)result;
    if (vim_->visual()) clip_primary_note();  // (Linux: what Visual mode selects is PRIMARY)
    if (vim_->mode() != Vim::kInsert && vim_->mode() != Vim::kReplace) lsp().lsp_close(LspFeature::kPopCompletion | LspFeature::kPopSignature);
    pane_->cache_rev = ~0ull;  // (the selection may have changed with the cursor where it was)
    bool scrolled = false;
    auto keep_errors = [&] {  // (what Vim said was wrong, for :messages)
        for (const std::string& e : vim_->take_errors()) keep_message(e, kError);
    };
    keep_errors();
    for (const VimRequest& q : vim_->take()) {
        switch (q.kind) {
            case VimRequest::kSave: {
                if (q.n == 2) {  // :saveas, no name: asked for
                    save_as();
                    break;
                }
                // (:w!: written over what changed on disk, or a read-only
                // file, without asking; let go of after, whatever the save did.)
                const u64 id = pane_->doc->id;
                if (q.force) pane_->doc->save_over = pane_->doc->save_read_only = true;
                struct Unforce {
                    App& a;
                    u64 id;
                    ~Unforce() {
                        if (Doc* d = a.find_doc(id)) d->save_over = d->save_read_only = false;
                    }
                } unforce{*this, id};
                if (!q.arg.empty()) {  // :w NAME, from the project folder when it is not a whole path
                    std::string path = q.arg;
                    if (path[0] == '~' && SDL_getenv("HOME")) path = std::string(SDL_getenv("HOME")) + path.substr(1);
                    if (path[0] != '/' && !is_remote(path)) {
                        const std::string* root = panel_root();
                        path = (root ? *root : default_workdir()) + "/" + path;
                    }
                    save_named(path, pane_->doc->id);
                    break;
                }
                if (pane_->doc->rebase) {  // (:w in the rebase tab: the rebase, as Cmd+S starts it)
                    git().rebase_start();
                    break;
                }
                if (q.then_close) save();  // (:wq: written before the tab goes, formatted or not)
                else save_key();           // (:w: formatted first without waiting, with format.on_save)
                if (q.then_close && (!pane_->doc->ed.modified() || remote().saving(pane_->doc->id))) tab_close(pane_->tab);  // (another machine's: once written)
                else if (q.then_close && (pane_->doc->disk_moved || (!is_remote(pane_->doc->ed.path) && file_read_only(full_path(pane_->doc->ed.path)) && read_only_writable(full_path(pane_->doc->ed.path))))) close_after_ask_ = pane_->doc->id;  // (asked first: closed once saved over what is on disk, or the read-only file written)
                break;
            }
            case VimRequest::kSaveAll:
                save_all();
                if (q.then_close) request_quit();
                break;
            case VimRequest::kClose: tab_close(pane_->tab, q.force, true); break;  // (:q in the last window quits, as in Vim)
            case VimRequest::kQuitAll:
                if (q.force) running_ = false;
                else request_quit();
                break;
            case VimRequest::kOpen: {
                if (q.n == 1) {  // gf
                    open_named(q.arg);
                    break;
                }
                // A name that is not a whole path is taken from the working directory.
                std::string path = q.arg;
                if (!path.empty() && path[0] == '~' && SDL_getenv("HOME")) path = std::string(SDL_getenv("HOME")) + path.substr(1);
                if (!path.empty() && path[0] != '/') {
                    const std::string* root = panel_root();
                    path = (root ? *root : default_workdir()) + "/" + path;
                }
                // A new file is made when it is saved (its folders too, as
                // :w ++p would), but not over a folder.
                if (SDL_PathInfo info; !is_remote(path) && SDL_GetPathInfo(path.c_str(), &info) && info.type == SDL_PATHTYPE_DIRECTORY) {
                    vim_->say(path + " is a folder");
                    break;
                }
                if (!open_path(path.c_str())) break;
                if (SDL_PathInfo info; !is_remote(path) && !SDL_GetPathInfo(path.substr(0, path.rfind('/')).c_str(), &info)) vim_->say("A new file: its folder is made when it is saved");
                break;
            }
            case VimRequest::kReload: {  // :e!, as Vim has it: the file as it is on disk, what was typed in it gone
                Doc& d = *pane_->doc;
                if (d.ed.path.empty() || d.read_only) vim_->say("E32: No file name");
                else if (is_remote(d.ed.path)) vim_->say("Not read again: " + d.ed.path + " is on another machine");
                else if (SDL_PathInfo info; !SDL_GetPathInfo(d.ed.path.c_str(), &info) || info.type != SDL_PATHTYPE_FILE) vim_->say("No file " + d.ed.path);
                else {
                    d.disk_stamp = static_cast<i64>(info.modify_time);
                    reread(*pane_, d, nullptr);
                }
                break;
            }
            case VimRequest::kTab:
                if (q.arg == "first") tab_show(0);
                else if (q.arg == "last") tab_show(pane_->docs.size() - 1);
                else if (q.n == 0) tab_new();
                else tab_step(static_cast<int>(q.n % static_cast<i64>(pane_->docs.size())));
                break;
            case VimRequest::kDiagnostic: {
                // To the diagnostic after the cursor (or before it), going
                // round at the ends of the file as Neovim's ]d and [d do.
                std::vector<u64> at;
                if (lsp().followed() == pane_->doc)
                    for (const Diagnostic& d : lsp_->diagnostics()) at.push_back(d.start);
                if (at.empty()) {
                    vim_->say("No diagnostics in this file");
                    break;
                }
                std::sort(at.begin(), at.end());
                at.erase(std::unique(at.begin(), at.end()), at.end());
                const u64 cur = pane_->doc->ed.cursor();
                const i64 count = static_cast<i64>(at.size());
                i64 i;
                if (q.arg == "first") i = 0;
                else if (q.arg == "last") i = count - 1;
                else if (q.n > 0) i = (std::upper_bound(at.begin(), at.end(), cur) - at.begin()) + (q.n - 1);
                else i = (std::lower_bound(at.begin(), at.end(), cur) - at.begin()) + q.n;
                vim_->jump(pane_->doc->ed, at[static_cast<size_t>(((i % count) + count) % count)]);
                break;
            }
            case VimRequest::kSplit: {
                // (As Vim's: Ctrl-W v and :vsplit show the same file in the
                // new split, :vnew an empty one.)
                const std::string here = q.n < 2 && q.arg.empty() ? pane_->doc->ed.path : q.arg;
                if (Pane* fresh = split_pane(pane_, q.n % 2 == 0 ? kEdgeRight : kEdgeBottom)) {
                    focus_pane(fresh);
                    add_doc(0);
                    tab_show(0);
                    if (!here.empty()) open_path(here.c_str());
                }
                break;
            }
            case VimRequest::kFocus:
                if (q.n < 4) {
                    focus_towards(static_cast<Edge>(q.n == 0 ? kEdgeLeft : q.n == 1 ? kEdgeRight : q.n == 2 ? kEdgeTop : kEdgeBottom));
                } else {  // the next split, round and round
                    for (size_t i = 0; i < panes_.size(); ++i)
                        if (panes_[i].get() == pane_) {
                            focus_pane(panes_[(i + 1) % panes_.size()].get());
                            break;
                        }
                }
                break;
            case VimRequest::kScroll: {
                const double ch = text_ch();
                pane_->target_y = std::clamp(static_cast<double>(row_of_line(static_cast<u64>(std::max<i64>(q.n, 0)))) * ch, 0.0, std::max(max_scroll_y(), 0.0));
                if (!animating_) last_step_ns_ = now_ns() - 8'000'000;
                animating_ = true;
                scrolled = true;
                break;
            }
            case VimRequest::kFind: find_open(q.n == 0 ? kFindNames : kFindText, q.arg); break;
            case VimRequest::kEx:
                if (!qf_ex(q) && !vim_list(q)) script_ex(q);  // :lua, :set, :map, a script's command (applua.cpp)
                break;
            case VimRequest::kAlternate: vim_alternate(q.n); break;
            case VimRequest::kGlobalMark: {  // ('A: the file a capital mark is in, at it)
                u64 buffer = 0, off = 0, line = 0, col = 0;
                std::string path;
                if (q.arg.empty() || !vim_->global_mark(q.arg[0], &buffer, &off, &path, &line, &col)) break;
                if (buffer) {
                    Doc* d = find_doc(buffer);
                    if (!d || d->ed.path.empty()) break;
                    path = full_path(d->ed.path);
                    off = std::min(off, d->ed.buf.size());
                    line = d->ed.buf.line_of(off), col = off - d->ed.buf.line_start(line);
                    if (q.n == 1) {  // ('A: the line's first character that is not a blank)
                        const std::string t = d->ed.buf.text(d->ed.buf.line_start(line), d->ed.line_end(line) - d->ed.buf.line_start(line));
                        col = std::min(t.find_first_not_of(" \t"), t.size());
                    }
                }
                go_to_place(path, static_cast<u32>(line + 1), static_cast<u32>(col + 1));
                break;
            }
            case VimRequest::kShell: vim_shell(q); break;
            case VimRequest::kCmdWindow: vim_cmdwin_open(static_cast<char>(q.n), q.arg); break;
            case VimRequest::kDefinition:  // (asked for, as F12 asks: the jump comes with the answer)
                if (lsp_->ready()) lsp_->definition(pane_->doc->ed.cursor());
                else lsp().goto_definition();  // (which says why there is nobody to ask)
                break;
            case VimRequest::kHover:  // (K: in the Docs tab, the man page named; a second K on the same place, the hover there)
                if (!docs().k() && !lsp().hover_to_docs() && !doc_library().k()) lsp().show_hover(pane_->doc->ed.cursor(), true);
                break;
            case VimRequest::kLink: lsp().lsp_link(pane_->doc->ed.cursor(), q.arg, false); break;
            case VimRequest::kReferences: lsp().lsp_references(); break;
            case VimRequest::kRename: lsp().lsp_rename(); break;
            case VimRequest::kActions: lsp().lsp_actions(); break;
            case VimRequest::kPlaces: lsp().lsp_places(static_cast<Lsp::PlaceKind>(q.n)); break;
            case VimRequest::kOutline: lsp().lsp_outline(); break;
            case VimRequest::kCommand:
                for (const PaletteItem& it : palette_items())
                    if (it.title == q.arg) {
                        palette_run(it.id);
                        break;
                    }
                break;
            case VimRequest::kFold:
                if (q.n == 0) fold_close();
                else if (q.n == 1) fold_open();
                else if (q.n == 2) fold_toggle();
                else if (q.n == 5) fold_make(q.line0, q.line1);
                else if (q.n == 6 || q.n == 7) fold_unmake(q.n == 7);
                else fold_all(q.n == 3);
                break;
            case VimRequest::kFormat: lsp().lsp_format_lines(q.line0, q.line1); break;
            case VimRequest::kChange: git().change_go(q.n); break;
            case VimRequest::kBack: jump_walk(q.n ? q.n : -1); break;  // (<C-o> and <C-i>: the jumps across files, app.cpp)
            default: break;
        }
    }
    keep_errors();  // (and what the application said was wrong in doing what was asked)
    vim_attach();  // (what was asked for may have brought another document to the front)
    const bool jumped = vim_->take_jumped();
    if (!scrolled) scroll_to_cursor(jumped);
    if (script_modes_) script_mode_seen();
    dirty_ = true;
}

// After the mouse has put the cursor somewhere or dragged out a selection.
void App::vim_mouse() {
    if (!cfg_.modal) return;
    vim_attach();
    vim_->adopt_selection(pane_->doc->ed);
    pane_->cache_rev = ~0ull;
    dirty_ = true;
}

// ---------------------------------------------------------------- drawing

int App::vim_px() const {
    if (!cfg_.modal || !font_ || !chrome_here()) return 0;
    return font_->cell_h() + font_->cell_h() / 4;
}

// The line at the bottom of the window, just above the status bar and
// coloured as it is, so that the two read as one: the command line or a
// message on the left (and the mode, when there is no status bar to show
// it), the keys of a command under way and the cursor's place on the right.
void App::vim_layout(int w, int h, FrameDesc& fd) {
    const int tall = vim_px();
    if (!tall || fd.popup_count >= std::size(fd.popups)) return;
    VimUi& u = *vimui_;
    const int cw = font_->cell_w(), ch = font_->cell_h();
    const int x = std::min(chrome_left(), w), width = std::max(1, w - x - right_px()), pad_x = look().edge;
    const u32 cols = static_cast<u32>(std::max(1, (width - 2 * pad_x) / cw));
    const bool command = vim_->mode() == Vim::kCommand;
    std::string status = vim_->status();
    // The status bar names the mode: "-- INSERT --" is not said again here
    // (what else there is, "recording @q", stays).
    if (status_px() && !command && vim_->message().empty() && status.starts_with("-- ")) {
        const size_t end = status.find(" --", 3);
        if (end != std::string::npos) status.erase(0, status.find_first_not_of(' ', end + 3));
    }
    std::string right = vim_->showcmd() + script_pending_keys();  // (a count, then what a mapping waits on: "2<Space>f")
    // (With the status bar, the cursor's place and a script's text are there.)
    if (!status_px()) {
        right.resize(std::max<size_t>(right.size(), 10), ' ');
        if (!script_status_.empty()) right = script_status_ + "   " + right;  // (blit.ui.status)
        right += std::to_string(pane_->cur_line + 1) + "," + std::to_string(pane_->cur_col + 1);
    }
    const int cursor = vim_->status_cursor();
    const bool selected = vim_->command_selected();
    if (status != u.status || right != u.right || cursor != u.cursor || selected != u.selected || u.line.cols != cols || u.font != font_->generation()) {
        u.status = status;
        u.right = right;
        u.cursor = cursor;
        u.selected = selected;
        u.font = font_->generation();
        u.line.resize(cols, 1);
        Font& font = *font_;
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
    p.y = h - status_px() - tall;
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
    if (status.empty() && right.empty()) p.bg = theme_.bg;
}

// Lights up the matches of the last search in the split that has the
// keyboard (Vim's hlsearch, or what the find box is looking for in the
// file), worked out again only when the text, the view or the pattern has
// changed; and shows Visual Block mode's rectangle.
void App::vim_marks(FrameDesc& fd) {
    if (focus_view_ >= fd.view_count) return;
    VimUi& u = *vimui_;
    GridSpec& grid = fd.views[focus_view_].grid;
    const Editor& ed = pane_->doc->ed;
    u.block.clear();
    u64 line0, line1;
    u32 col0, col1;
    if (cfg_.modal && pane_->doc->id == vim_doc_ && pane_->id == vim_pane_ && vim_->block(ed, &line0, &line1, &col0, &col1)) {
        // (On each line the grid shows as much of it as the line has text for.)
        for (u64 line = std::max(line0, grid.top_line); line <= line1 && line < grid.bottom(); ++line) u.block.push_back({line, col0, col1, kDecoSelect});
        if (!u.block.empty()) fd.views[focus_view_].sel_radius = look().sel;  // its corners are rounded like any selection's
    }
    // The text cx marked, lit as a match is until the second cx.
    if (u64 lo, hi; cfg_.modal && pane_->doc->id == vim_doc_ && vim_->exchange_marked(&lo, &hi) && hi > lo && hi <= ed.buf.size()) {
        const u64 l0 = std::max(ed.buf.line_of(lo), grid.top_line), l1 = std::min(ed.buf.line_of(hi - 1), grid.bottom());
        for (u64 line = l0; line <= l1 && line < ed.buf.line_count(); ++line) {
            const u64 s = ed.buf.line_start(line), a = std::max(lo, s), b = std::min(hi, ed.line_end(line));
            if (b > a) u.block.push_back({line, ed.col_between(s, a), ed.col_between(s, b), kDecoMatch});
        }
    }
    // :s being typed: after each match on show in its lines, what it would become.
    if (const Vim::SubPreview& sp = vim_->sub_preview(); cfg_.modal && sp.on && pane_->doc->id == vim_doc_ && pane_->id == vim_pane_) {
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
                put(box, *font_, 0, 0, with, ink::kAdded);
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
    if (const std::vector<Vim::JumpLabel>& labels = vim_->jump_labels(); cfg_.modal && !labels.empty() && pane_->doc->id == vim_doc_ && pane_->id == vim_pane_) {
        u.label_cells.clear();
        u.label_notes.assign(grid.notes.begin(), grid.notes.end());
        const size_t own = u.label_notes.size();
        u.label_cells.reserve(labels.size());
        for (const Vim::JumpLabel& l : labels) {
            if (l.at > ed.buf.size()) continue;
            const u64 line = ed.buf.line_of(l.at);
            const u32 col = ed.col_between(ed.buf.line_start(line), l.at);
            const u32 len = static_cast<u32>(std::max<size_t>(1, vim_->jump_typed()));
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
    const Vim::Pattern* boxed = finding().highlight();
    const Vim::Pattern& pat = boxed ? *boxed : cfg_.modal ? vim_->highlight() : kNoPattern;
    if (pat.empty() || pat.bad()) {
        if (u.block.empty()) return;
        u.all.assign(grid.decos.begin(), grid.decos.end());
        u.all.insert(u.all.end(), u.block.begin(), u.block.end());
        grid.decos = u.all;
        return;
    }
    u64 key = 1469598103934665603ull;
    auto mix = [&](u64 v) { key = (key ^ v) * 1099511628211ull; };
    mix(pane_->doc->id);
    mix(ed.revision());
    mix(grid.top_line);
    mix(grid.rows);
    mix(grid.rows_key);
    mix(ed.tab_width);
    mix(std::hash<std::string>{}(pat.text));
    mix(reinterpret_cast<u64>(pat.re.get()));
    mix((pat.ignore_case ? 1u : 0u) | (pat.word ? 2u : 0u));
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
            if (b <= a) return;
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
                for (size_t at = Vim::match_in(text, pat, 0); at != std::string::npos; at = Vim::match_in(text, pat, at + pat.text.size())) {
                    const u32 c0 = ed.col_between(start, start + at), c1 = ed.col_between(start, start + at + pat.text.size());
                    u.marks.push_back({line, c0, std::max(c1, c0 + 1), kDecoMatch});
                }
            }
        } else if (!pat.re->multiline()) {  // line by line, a very long one as far as kLineBytes
            for (u64 line = grid.top_line; line < bottom && u.marks.size() < kMost && !gave_up(); ++line) {
                const u64 start = ed.buf.line_start(line), len = ed.line_end(line) - start;
                Vim::each_whole(ed.buf, pat, start, start + std::min(len, kLineBytes) + 1, false, [&](const RegexMatch& m) {
                    mark(m.start, m.end);
                    return u.marks.size() < kMost;
                });
            }
        } else if (grid.top_line < bottom) {  // (a match may run from one line into the next)
            const u64 lo = ed.buf.line_start(grid.top_line), hi = ed.line_end(bottom - 1) + 1;
            Vim::each_whole(ed.buf, pat, lo, hi, false, [&](const RegexMatch& m) {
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
std::string App::vim_line_dump() const { return vimui_->status + " | " + vimui_->right; }

// Where things stand, on one line (for the tests): the mode, the bottom
// line, the cursor's line and column, and the text of the cursor's line.
std::string App::vim_dump() {
    vim_attach();
    static const char* const modes[] = {"NORMAL", "INSERT", "REPLACE", "VISUAL", "V-LINE", "COMMAND", "V-BLOCK"};
    const Editor& ed = pane_->doc->ed;
    const u64 line = ed.buf.line_of(ed.cursor()), start = ed.buf.line_start(line);
    std::string status = vim_->status();
    if (vim_->command_selected()) status = status.substr(0, 1) + "[" + status.substr(1) + "]";  // (what Cmd+F put there, selected)
    return std::string(modes[vim_->mode()]) + " | " + status + " | " + std::to_string(line + 1) + ":" + std::to_string(ed.cursor() - start + 1) + " | " +
           ed.buf.text(start, std::min<u64>(ed.line_end(line) - start, 200));
}

// <C-^>: the document this split showed before the one in front (with a
// count, its tab of that number), if it is still one of the split's.
void App::vim_alternate(i64 n) {
    if (n > 0) {
        if (static_cast<size_t>(n) > pane_->docs.size()) return vim_->say("E86: Buffer " + std::to_string(n) + " does not exist");
        return tab_show(static_cast<size_t>(n - 1));
    }
    const auto it = vimui_->alt.find(pane_->id);
    if (it != vimui_->alt.end())
        for (size_t i = 0; i < pane_->docs.size(); ++i)
            if (pane_->docs[i]->id == it->second) return tab_show(i);
    vim_->say("E23: No alternate file");
}

// A box of lines over the text (:ls and the like, what :!CMD printed), Esc closes it.
void App::vim_float(std::string title, std::vector<std::string> lines) {
    if (!script_ensure()) return;
    ScriptUi& s = *script_;
    ScriptUi::Float f;
    f.id = s.next_float++;
    f.lines = std::move(lines);
    if (f.lines.size() > 400) f.lines.erase(f.lines.begin(), f.lines.end() - 400);  // (the end of a long output)
    f.title = std::move(title);
    f.at = kAtCenter;
    f.doc = pane_->doc->id;
    f.cursor = pane_->doc->ed.cursor();
    s.floats.push_back(std::move(f));
    dirty_ = true;
}

std::string App::vim_float_dump() const {
    if (!script_ || script_->floats.empty()) return "no box";
    const ScriptUi::Float& f = script_->floats.back();
    std::string out = f.title;
    for (const std::string& l : f.lines) out += " / " + l;
    return out;
}

// :ls (:buffers, :files), :reg (:display), :marks, :jumps.
bool App::vim_list(const VimRequest& q) {
    const std::string& name = q.name;
    auto is = [&](std::initializer_list<const char*> names) {
        for (const char* x : names)
            if (name == x) return true;
        return false;
    };
    // blit's own, for Vim's command line: :Calc EXPR, :Undotree, :Hex, :Scratch, :Clipboard.
    if (is({"Calc"})) return number_tools().calc_open(q.arg), true;
    if (is({"Undotree"})) return undo_tree_show(), true;
    if (is({"Hex"})) return hex_open(q.arg), true;
    if (is({"Scratch"})) return tab_new(), true;
    if (is({"Clipboard"})) return clip_history_show(), true;
    if (is({"ls", "buffers", "files"})) {
        // The split's tabs: % the one in front, # the alternate, + changed, - not to be changed.
        std::vector<std::string> lines;
        const auto alt = vimui_->alt.find(pane_->id);
        for (size_t i = 0; i < pane_->docs.size(); ++i) {
            const Doc& d = *pane_->docs[i];
            char head[32];
            const bool front = &d == pane_->doc, other = alt != vimui_->alt.end() && alt->second == d.id;
            std::snprintf(head, sizeof head, "%3zu %c%c%c ", i + 1, front ? '%' : other ? '#' : ' ', front ? 'a' : ' ', d.read_only ? '-' : d.ed.modified() ? '+' : ' ');
            std::string line = head;
            std::string shown = d.ed.path.empty() ? std::string("untitled") : d.ed.path;
            if (const std::string* root = panel_root(); root && shown.size() > root->size() + 1 && shown.starts_with(*root) && shown[root->size()] == '/') shown.erase(0, root->size() + 1);
            line += "\"" + shown + "\"";
            const u64 l = d.ed.buf.line_of(&d == pane_->doc ? d.ed.cursor() : (pane_->places.count(d.id) ? pane_->places.at(d.id).caret.cursor : d.ed.cursor()));
            line.resize(std::max<size_t>(line.size() + 2, 40), ' ');
            line += "line " + std::to_string(l + 1);
            lines.push_back(std::move(line));
        }
        vim_float("Buffers", std::move(lines));
        return true;
    }
    if (is({"G", "Git"})) {
        // git with what follows, in a terminal of the terminals' split, in
        // the repository's folder (its editor, for :G commit, is blit).
        const std::string dir = git().folder();
        if (dir.empty()) return notify("Not in a git repository", 1), true;
        if (Pane* dock = dock_show(pane_)) focus_pane(dock);
        term_open(dir, "git " + (q.arg.empty() ? std::string("status") : q.arg), "git " + (q.arg.empty() ? std::string("status") : q.arg));
        return true;
    }
    if (is({"b", "bu", "buf", "buffer", "sb", "sbuffer"})) {
        // :b N, the tab :ls numbers N; :b NAME, the one tab whose path has
        // NAME in it (the end of its name before the rest of its path).
        const std::string& a = q.arg;
        Doc* to = nullptr;
        if (std::all_of(a.begin(), a.end(), [](char c) { return std::isdigit(static_cast<u8>(c)); })) {
            const size_t n = std::strtoul(a.c_str(), nullptr, 10);
            if (n >= 1 && n <= pane_->docs.size()) to = pane_->docs[n - 1].get();
            else return notify("E86: Buffer " + a + " does not exist", 1), true;
        } else {
            std::vector<Doc*> named, inside;
            for (const std::shared_ptr<Doc>& d : pane_->docs) {
                const std::string shown = d->ed.path.empty() ? d->title : d->ed.path;
                const std::string base = shown.substr(shown.find_last_of('/') + 1);
                if (base == a || base.starts_with(a)) named.push_back(d.get());
                else if (shown.find(a) != std::string::npos) inside.push_back(d.get());
            }
            const std::vector<Doc*>& pick = named.empty() ? inside : named;
            if (pick.size() == 1) to = pick[0];
            else return notify(pick.empty() ? "E94: No matching buffer for " + a : "E93: More than one match for " + a, 1), true;
        }
        if (is({"sb", "sbuffer"}) && !to->ed.path.empty()) {  // (in a new split below, as :split NAME)
            const std::string path = to->ed.path;
            if (Pane* fresh = split_pane(pane_, kEdgeBottom)) {
                focus_pane(fresh);
                add_doc(0);
                tab_show(0);
                open_path(path.c_str());
                return true;
            }
        }
        for (size_t i = 0; i < pane_->docs.size(); ++i)
            if (pane_->docs[i].get() == to) tab_show(i);
        return true;
    }
    if (is({"reg", "registers", "di", "display"})) {
        vim_float("Registers", vim_->registers_list(q.arg));
        return true;
    }
    if (is({"marks"})) {
        vim_float("Marks", vim_->marks_list(pane_->doc->ed, q.arg));
        return true;
    }
    if (is({"ju", "jumps"})) {
        vim_float("Jumps", jump_lines());
        return true;
    }
    if (is({"changes"})) {
        vim_float("Changes", vim_->changes_list(pane_->doc->ed));
        return true;
    }
    if (is({"pw", "pwd"})) {  // the folder worked in (relative names are from it)
        const std::string* root = panel_root();
        notify(root ? *root : full_path("."));
        return true;
    }
    if (is({"cd", "chd", "chdir", "lcd", "lch", "lchdir", "tcd", "tch", "tchdir"})) {
        // :cd DIR: that folder worked in, as Open a folder does (a relative
        // one from the folder worked in now; none, home; -, the one before).
        static std::string before;
        const std::string* root = panel_root();
        const std::string now = root ? *root : full_path(".");
        const char* home = std::getenv("HOME");
        std::string to = q.arg;
        if (to.empty() || to == "~") to = home ? home : "";
        else if (to.starts_with("~/") && home) to = home + to.substr(1);
        else if (to == "-") to = before;
        else if (to[0] != '/' && !is_remote(to)) to = now + (now.ends_with("/") ? "" : "/") + to;
        while (to.size() > 1 && to.ends_with("/")) to.pop_back();
        SDL_PathInfo info;
        if (to.empty()) return notify(q.arg == "-" ? "E186: No previous directory" : "E472: Command failed", 1), true;
        if (!is_remote(to) && (!SDL_GetPathInfo(to.c_str(), &info) || info.type != SDL_PATHTYPE_DIRECTORY)) return notify("E344: Can't find directory \"" + q.arg + "\"", 1), true;
        before = now;
        project_open(to);
        return true;
    }
    if (is({"te", "ter", "term", "terminal"})) {  // a terminal (with a command, running it), in the terminals' split
        const std::string* root = panel_root();
        if (q.arg.empty()) return term_new(), true;
        if (Pane* dock = dock_show(pane_)) focus_pane(dock);
        term_open(root ? *root : std::string(), q.arg, q.arg);
        return true;
    }
    if (is({"mak", "make"})) {  // the build task; with arguments, make with them in a terminal
        if (q.arg.empty()) return builds().build_run(-1), true;
        const std::string* root = panel_root();
        if (Pane* dock = dock_show(pane_)) focus_pane(dock);
        term_open(root ? *root : std::string(), "make " + q.arg, "make " + q.arg);
        return true;
    }
    if (is({"windo", "wind", "bufdo", "bufd", "tabdo", "tabd"})) {
        // :windo CMD: the command in each split, on the file in front of it;
        // :bufdo (and :tabdo) in each tab of this split. Stopped by an error
        // (but not by a pattern not found); left in the last one, as Vim.
        if (q.arg.empty()) return notify("E471: Argument required", 1), true;
        const bool splits = name.starts_with("wind");
        std::vector<std::pair<u64, u64>> where;  // (each split's id and the file's)
        if (splits) {
            for (const std::unique_ptr<Pane>& p : panes_)
                if (p->doc && !p->doc->term) where.push_back({p->id, p->doc->id});
        } else {
            for (const std::shared_ptr<Doc>& d : pane_->docs)
                if (!d->term) where.push_back({pane_->id, d->id});
        }
        const std::string cmd = q.arg;
        for (const auto& [pane_id, doc_id] : where) {
            Pane* p = nullptr;
            for (const std::unique_ptr<Pane>& x : panes_)
                if (x->id == pane_id) p = x.get();
            if (!p) continue;
            focus_pane(p);
            bool shown = false;
            for (size_t i = 0; i < pane_->docs.size(); ++i)
                if (pane_->docs[i]->id == doc_id) tab_show(i), shown = true;
            if (!shown || pane_->doc->loading) continue;
            vim_attach();
            vim_->say({});
            vim_->ex(pane_->doc->ed, cmd);
            vim_after(Vim::kHandled);
            const std::string& said = vim_->message();
            if (said.size() > 2 && said[0] == 'E' && std::isdigit(static_cast<u8>(said[1])) && !said.starts_with("E486")) break;
        }
        return true;
    }
    return false;
}

// :!CMD and the rest, run by the shell in the file's folder (on its
// machine), off the main thread: what it prints is shown, or takes the
// place of the lines given to it, or goes under the line, when it ends.
void App::vim_shell(const VimRequest& q) {
    Doc& d = *pane_->doc;
    std::string host, there;
    const std::string full = d.ed.path.empty() ? std::string() : full_path(d.ed.path);
    const bool remote = !full.empty() && split_remote(full, &host, &there);
    const std::string file = remote ? there : full;
    EngineSpec spec;
    spec.host = host;
    spec.argv = {"/bin/sh", "-c", q.arg};
    if (!file.empty()) spec.cwd = parent_of(file);
    else if (const std::string* root = panel_root(); root && !is_remote(*root)) spec.cwd = *root;
    spec.input = q.name;
    spec.timeout_ms = 10 * 60'000;
    VimUi::ShellRun run;
    run.state = std::make_shared<VimUi::Shell>();
    run.q = q;
    run.doc = d.id;
    run.rev = d.ed.revision();
    std::shared_ptr<VimUi::Shell> st = run.state;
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
    vimui_->shells.push_back(std::move(run));
    vim_->say(":!" + q.arg);
}

bool App::vim_shell_busy() const { return vimui_ && !vimui_->shells.empty(); }

void App::vim_shell_done() {
    std::vector<VimUi::ShellRun>& runs = vimui_->shells;
    for (size_t i = 0; i < runs.size();) {
        VimUi::ShellRun& r = runs[i];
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
            vim_->say("E282: " + (ex.error.empty() ? std::string("the shell could not be started") : ex.error));
            keep_message(vim_->message());
            continue;
        }
        Doc* d = find_doc(doc_id);
        if ((q.ranged || q.n == 2) && d) {
            // The lines given to it replaced by what it printed (:r !: put under the line).
            if (ex.code != 0 && out.empty()) {
                std::string why = err;
                while (!why.empty() && why.back() == '\n') why.pop_back();
                vim_->say("shell returned " + std::to_string(ex.code) + (why.empty() ? std::string() : ": " + why.substr(why.rfind('\n') + 1)));
                keep_message(vim_->message());
                continue;
            }
            if (d->ed.revision() != rev) {
                vim_->say(title + ": the file changed while it ran, and was left as it is");
                continue;
            }
            Editor& ed = d->ed;
            const char* nl = ed.crlf() ? "\r\n" : "\n";
            std::string text;
            for (size_t at = 0; at < out.size();) {
                const size_t e = std::min(out.find('\n', at), out.size());
                text.append(out, at, e - at).append(nl);
                at = e + 1;
            }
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
            if (d == pane_->doc) {
                const u64 to = q.n == 2 ? std::min<u64>(l1 + 1, ed.buf.line_count() - 1) : l0;
                vim_->jump(ed, ed.buf.line_start(to));
                vim_->say(q.n == 2 ? std::to_string(lines) + (lines == 1 ? " line" : " lines") + " read" : std::to_string(l1 - l0 + 1) + (l1 == l0 ? " line" : " lines") + " filtered");
            }
            dirty_ = true;
            continue;
        }
        // What it printed, in a box (nothing: a word on the bottom line).
        std::vector<std::string> lines = split_lines(out);
        for (std::string& l : split_lines(err)) lines.push_back(std::move(l));
        while (!lines.empty() && lines.back().empty()) lines.pop_back();
        if (ex.code != 0) lines.push_back("shell returned " + std::to_string(ex.code));
        if (lines.empty()) vim_->say(title);
        else if (lines.size() == 1) vim_->say(lines[0]), keep_message(lines[0]);
        else vim_float(title, std::move(lines));
        dirty_ = true;
    }
}

// Tab on the command line (after :set's own, applua.cpp): the command's
// name being typed, then a file's name for the commands that take one,
// from the project's folder (a folder's with "/" after it, to go on into).
// Tab again goes on to the next, Shift+Tab back. False: not a ":" line.
bool App::vim_complete(int by) {
    const std::string line = vim_->status();
    if (line.size() < 1 || line[0] != ':' || vim_->mode() != Vim::kCommand) return false;
    VimUi& u = *vimui_;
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
            if (script_)
                for (const ScriptUi::Command& c : script_->commands)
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
            else if (dir_part.starts_with("~/") && SDL_getenv("HOME")) base = std::string(SDL_getenv("HOME")) + dir_part.substr(1);
            else {
                const std::string* root = panel_root();
                base = (root ? *root : default_workdir()) + "/" + dir_part;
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
    vim_->open_command(pane_->doc->ed, ':', text, false);
    u.complete_made = ":" + text;
    dirty_ = true;
    return true;
}


// ---------------------------------------------------------------- the command-line window

// q:, q/ and q? (and <C-f> on the command line): the history of commands or
// of searches in a split below, a line each, the oldest first and the line
// being typed last, the cursor on it. It is text to edit like any other;
// Enter (in Normal or Insert mode) runs the line it is on, in the split the
// window was opened from, and the window goes; :q closes it.
void App::vim_cmdwin_open(char kind, const std::string& typed) {
    if (!pane_ || !pane_->doc || pane_->floating) return;
    for (const std::unique_ptr<Pane>& p : panes_)  // (one at a time: Vim's E11)
        for (const std::shared_ptr<Doc>& d : p->docs)
            if (d->cmdwin) {
                vim_->say("E11: Invalid in command-line window; <CR> executes, CTRL-C quits");
                return;
            }
    const char which = kind == ':' ? ':' : '/';
    const u64 from = pane_->id;
    Pane* fresh = split_pane(pane_, kEdgeBottom);
    if (!fresh) return;
    split_share(fresh, 0.72f);  // (a few lines high, as Vim's)
    focus_pane(fresh);
    Doc* d = add_doc(0);
    d->cmdwin = which;
    d->cmdwin_from = from;
    d->title = which == ':' ? "Command-line history" : "Search history";
    std::string text;
    for (const std::string& h : vim_->history_of(which)) text += h + "\n";
    text += typed;
    d->ed.insert(text);
    d->ed.mark_saved();
    tab_show(0);
    d->ed.move_to(d->ed.buf.line_start(d->ed.buf.line_count() - 1), false);
    vim_attach();
    if (!typed.empty()) vim_->keys(d->ed, "$");
    dirty_ = true;
}

bool App::vim_cmdwin_run() {
    if (!pane_ || !pane_->doc || !pane_->doc->cmdwin) return false;
    Doc& d = *pane_->doc;
    const char kind = d.cmdwin;
    const u64 from = d.cmdwin_from;
    const u64 line = d.ed.buf.line_of(d.ed.cursor());
    const u64 ls = d.ed.buf.line_start(line);
    std::string text = d.ed.buf.text(ls, d.ed.line_end(line) - ls);
    if (vim_->mode() == Vim::kInsert || vim_->mode() == Vim::kReplace) vim_->keys(d.ed, "<Esc>");
    d.ed.mark_saved();
    tab_close(pane_->tab, true);
    for (const std::unique_ptr<Pane>& p : panes_)
        if (p->id == from) focus_pane(p.get());
    if (!pane_ || !pane_->doc) return true;
    vim_attach();
    if (text.empty()) return true;
    vim_->open_command(pane_->doc->ed, kind, text, false);
    VimKey enter;
    enter.kind = VimKey::kEnter;
    vim_after(vim_feed(enter));
    return true;
}

}  // namespace blit

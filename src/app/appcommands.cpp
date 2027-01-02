// The command list: every command blit has, with its keys, gathered from
// each area's BLIT_COMMANDS block. It is what the command search
// (Cmd+Shift+P) lists and runs, and what makes the whole editor work from
// the keyboard.
//
// Each area adds its own commands, in a BLIT_COMMANDS block at the end of
// its file (appcommands.hpp says how; the areas whose code is a feature of
// its own, through AppCore, have theirs in appcommands_*.cpp). A command
// whose keys an older part of blit already handles (Cmd+P in appfind.cpp,
// Ctrl+Tab in apptabs.cpp ...) is run from the search by sending those very
// keys through on_key, so the list cannot say a key does something it does
// not. The others (moving a tab to another split, resizing splits ...) have
// their keys handled here, by command_key. The keys that shadow one another
// are reported here too, and the menu bar is made from the list here.
#include <SDL3/SDL.h>

#include <algorithm>
#include <map>
#include <cmath>
#include <cctype>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <unordered_map>

#include "app.hpp"
#include "appbinary.hpp"
#include "appcommands.hpp"
#include "perfhud.hpp"
#include "appdesktop.hpp"
#include "appdiag.hpp"
#include "appdoctor.hpp"
#include "appdired.hpp"
#include "appfind.hpp"
#include "appgit.hpp"
#include "appleader.hpp"
#include "applsp.hpp"
#include "appnetpad.hpp"
#include "appsql.hpp"
#include "apptable.hpp"
#include "appserial.hpp"
#include "appupdate.hpp"
#include "appvim.hpp"
#include "imagetabs.hpp"
#include "builds.hpp"
#include "paths.hpp"
#include "scripthooks.hpp"
#include "strutil.hpp"
#include "utf8.hpp"
#include "tabletabs.hpp"
#include "vim.hpp"
#if defined(__APPLE__)
#include "macapp.h"
#endif

namespace blit {

namespace {

u8 mods_of(SDL_Keymod m) {
    u8 out = 0;
    if (m & kPrimaryMod) out |= kP;
    if (m & SDL_KMOD_SHIFT) out |= kS;
    if (m & SDL_KMOD_ALT) out |= kA;
    if ((m & SDL_KMOD_CTRL) && kPrimaryMod != SDL_KMOD_CTRL) out |= kC;
    return out;
}

SDL_Keymod keymod_of(u8 mods) {
    int m = 0;
    if (mods & kP) m |= kPrimaryMod;
    if (mods & kS) m |= SDL_KMOD_SHIFT;
    if (mods & kA) m |= SDL_KMOD_ALT;
    if (mods & kC) m |= SDL_KMOD_CTRL;
    return static_cast<SDL_Keymod>(m);
}

// A key as the list names it. The bracket, = and - keys go by where they
// are: with Shift or Option held, a system may report what they type ("{",
// "“", "+") instead.
SDL_Keycode key_of(const SDL_KeyboardEvent& k) {
    if (k.scancode == SDL_SCANCODE_LEFTBRACKET) return SDLK_LEFTBRACKET;
    if (k.scancode == SDL_SCANCODE_RIGHTBRACKET) return SDLK_RIGHTBRACKET;
    if (k.scancode == SDL_SCANCODE_EQUALS) return SDLK_EQUALS;
    if (k.scancode == SDL_SCANCODE_MINUS) return SDLK_MINUS;
    return k.key;
}

// The word at a place in the text (the one ending there, if it is between two).
std::string word_at(const Buffer& buf, u64 off) {
    // (By code point: an em dash or a curly quote is no part of a word.)
    auto letter = [&](u64 at, u64* next) {
        u8 b[4] = {};
        const u64 n = buf.read(at, reinterpret_cast<char*>(b), 4);
        if (n == 0) return false;
        const Decoded d = decode_utf8(b, static_cast<size_t>(n));
        *next = at + d.len;
        return word_class(d.cp) >= 2;
    };
    u64 w0 = off, w1 = off, next = 0;
    while (w0 > 0 && off - w0 < 200) {
        u64 at = w0 - 1;
        for (char b; at > 0 && w0 - at < 4 && buf.read(at, &b, 1) == 1 && is_cont(static_cast<u8>(b));) --at;
        if (!letter(at, &next) || next != w0) break;
        w0 = at;
    }
    while (w1 < buf.size() && w1 - off < 200 && letter(w1, &next)) w1 = next;
    return buf.text(w0, w1 - w0);
}

}  // namespace

// The words of the names a command had (CommandReg::renamed) that its name now has
// not, after a space each: the command search finds it by them too
// ("toggle soft wrap"), and only by them, the longer ones (not by every
// letter of the old name over again, which fuzzy matching finds too much in).
std::string command_former_names(std::string_view title) {
    auto words = [](std::string_view s) {
        std::vector<std::string> out;
        std::string w;
        for (const char ch : s) {
            if (std::isalnum(static_cast<unsigned char>(ch))) w += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            else if (!w.empty()) out.push_back(std::move(w)), w.clear();
        }
        if (!w.empty()) out.push_back(std::move(w));
        return out;
    };
    const std::vector<std::string> has = words(title);
    std::string out;
    for (const auto& [was, now] : commands_renamed())
        if (now == title)
            for (const std::string& w : words(was))
                if (w.size() > 3 && std::ranges::find(has, w) == has.end() && out.find(" " + w) == std::string::npos) out += " " + w;  // (not "or not": short words find too much)
    return out;
}

// A chord in words, as the docs (docs/commands.md) write them: "Cmd+Shift+P", "Ctrl+`".
std::string App::chord_text(SDL_Keycode key, SDL_Keymod mod) {
    const bool mac = kPrimaryMod == SDL_KMOD_GUI;
    const u8 m = mods_of(mod);
    std::string s;
    if (!mac && (mod & SDL_KMOD_GUI)) s += "Super+";  // (no command has it: keys looked up in the command search may)
    if (m & kP) s += mac ? "Cmd+" : "Ctrl+";
    if (m & kC) s += "Ctrl+";
    if (m & kA) s += mac ? "Option+" : "Alt+";
    if (m & kS) s += "Shift+";
    std::string name = SDL_GetKeyName(key);
    if (name == "Return") name = "Enter";
    else if (name == "Escape") name = "Esc";
    else if (name == "PageUp") name = "PageUp";
    s += name.empty() ? "?" : name;
    return s;
}

// A side panel tab's key shows that tab, and pressed again while that tab
// has the keyboard, gives the keyboard back to the text (as Cmd+Shift+E does
// for the Files tab).
void App::Commands::show_tab(App& a, int tab, bool toggle) {
    if (toggle && a.panel_has_keyboard() && a.panel_tab() == static_cast<u32>(tab) + 1) {
        a.panel_focus(false);
        return;
    }
    switch (tab) {
        case kProblems: a.panel_show_problems(); break;
        case kGit: a.panel_show_git(); break;
        case kProfile: a.panel_show_profile(); break;
        case kDebug: a.panel_show_debug(); break;
        default: a.panel_show_build(); break;
    }
}

// Whether there is a repository for git's commands to act on; if not, the
// bottom line says why.
bool App::Commands::git_ready(App& a) {
    if (!a.cfg_.git) a.notify("Git is off (git.enabled in Settings)");
    else if (const GitSummary s = a.git().summary(); !s.repo) s.missing.empty() ? a.notify("The project folder is not a Git or Jujutsu repository") : a.notify(s.missing, 1);
    else return true;
    return false;
}

// The next (or previous) match of what was looked for in the file: Vim's n
// and N with modes; without them, what the find box looked for, from the
// selection on, round the ends, and chosen.
void App::Commands::find_next(App& a, bool forward) {
    Doc& d = *a.pane_->doc;
    if (!d.has_own_text()) return;
    if (a.panel_has_keyboard()) a.panel_focus(false);
    Editor& ed = d.ed;
    a.lsp().lsp_close(LspFeature::kPopAll);
    if (a.cfg_.modal) {
        a.vim_attach();
        const char* keys = forward ? "n" : "N";
        if (a.vim_->mode() == Vim::kCommand) {
            // A search being typed is looked for (Enter); a command line is left alone.
            const std::string line = a.vim_->status();
            if (line.empty() || (line[0] != '/' && line[0] != '?')) return;
            keys = forward ? "<CR>" : "<CR>N";
        } else if (a.vim_->mode() == Vim::kInsert || a.vim_->mode() == Vim::kReplace) {
            keys = forward ? "<C-o>n" : "<C-o>N";  // (and on typing there)
        }
        a.vim_->keys(ed, keys);
        a.vim_after(Vim::kHandled);
        return;
    }
    a.finding().file_step(forward ? 1 : -1);
}

App::Commands::Command& App::CommandReg::git_action(std::string title, std::string_view action) {
    return own(std::move(title), {}, [a = &app, action] {
        if (!Commands::git_ready(*a)) return;
        Commands::show_tab(*a, Commands::kGit, false);
        a->git().command(action, {});
    });
}

App::Commands::Command& App::CommandReg::git_named(std::string title, std::string prompt, std::string_view action) {
    return own(std::move(title), {}, [a = &app, prompt = std::move(prompt), action] {
        if (!Commands::git_ready(*a)) return;
        a->find_choose(kFindInput, prompt, {}, [a, action](const std::string& name) {
            if (name.empty()) return;
            Commands::show_tab(*a, Commands::kGit, false);
            a->git().command(action, name);
        });
    });
}

void App::commands_create() {
    commands_ = std::make_shared<Commands>();
    std::vector<Commands::Command>& c = commands_->all;
    // Each area's commands (BLIT_COMMANDS in its file), in the order of
    // their numbers, then their names.
    std::vector<Commands::Area> areas = Commands::areas();
    std::ranges::sort(areas, [](const Commands::Area& x, const Commands::Area& y) { return x.order != y.order ? x.order < y.order : std::string_view(x.name) < y.name; });
    CommandReg reg{*this, *commands_};
    for (const Commands::Area& area : areas) area.add(*this, reg);
    for (u32 i = 0; i < c.size(); ++i) commands_->by_title.emplace(c[i].title, i);  // (the first of a title, as the search finds it)
    // What an area said of another's commands (CommandReg::need and
    // state), and the wave tab's, the terminals' and the cells' as their
    // helpers made them.
    for (const auto& [title, needs] : commands_->needs_later)
        if (const auto it = commands_->by_title.find(title); it != commands_->by_title.end()) c[it->second].needs |= needs;
    for (const auto& [title, on] : commands_->states_later)
        if (const auto it = commands_->by_title.find(title); it != commands_->by_title.end()) c[it->second].state = on;
    for (Commands::Command& cmd : c) cmd.needs |= (cmd.waves ? kNeedWaves : 0u) | (cmd.term ? kNeedTerm : 0u) | (cmd.cells ? kNeedCells : 0u);
    for (Commands::Command& cmd : c) cmd.builtin = cmd.keys;
    for (const auto& [was, now] : commands_renamed())  // (a name it had finds it too)
        if (const auto it = commands_->by_title.find(now); it != commands_->by_title.end()) commands_->by_title.emplace(was, it->second);
    // init.lua ran before there were commands: the keys it gave them.
    if (script_)
        for (CommandAsk& a : script_->command_asks) {
            if (a.how != "blit.keys") continue;
            const std::string wrong = command_keys_set(a.title, &a.chords, &a.error);
            if (!wrong.empty()) notify((a.where.empty() ? std::string() : a.where + ": ") + wrong, kError);
        }
}

bool vim_takes_ctrl(SDL_Keycode key, bool insert);  // (appvim.cpp)

// A chord in Vim's notation, as init.lua's blit.keys writes it: "<C-S-y>",
// "<D-k>" (Cmd on a Mac; Ctrl, the editor's own key, elsewhere), "<A-z>",
// "<F5>". False, saying why in *err, if it is not one key with its mods.
static bool chord_of(std::string_view notation, Chord* out, std::string* err) {
    std::vector<MapKey> keys;
    if (!parse_keys(notation, "\\", &keys, err)) return false;
    if (keys.size() != 1) return *err = "\"" + std::string(notation) + "\" is not one key (a run of keys is a mapping's: blit.map)", false;
    const MapKey& k = keys[0];
    int mod = 0;
    if (k.mods & MapKey::kCmd) mod |= kPrimaryMod;
    if (k.mods & MapKey::kCtrl) mod |= SDL_KMOD_CTRL;
    if (k.mods & MapKey::kAlt) mod |= SDL_KMOD_ALT;
    if (k.mods & MapKey::kShift) mod |= SDL_KMOD_SHIFT;
    SDL_Keycode key = 0;
    switch (k.kind) {
        case MapKey::kEsc: key = SDLK_ESCAPE; break;
        case MapKey::kEnter: key = SDLK_RETURN; break;
        case MapKey::kBackspace: key = SDLK_BACKSPACE; break;
        case MapKey::kTab: key = SDLK_TAB; break;
        case MapKey::kLeft: key = SDLK_LEFT; break;
        case MapKey::kRight: key = SDLK_RIGHT; break;
        case MapKey::kUp: key = SDLK_UP; break;
        case MapKey::kDown: key = SDLK_DOWN; break;
        case MapKey::kHome: key = SDLK_HOME; break;
        case MapKey::kEnd: key = SDLK_END; break;
        case MapKey::kPageUp: key = SDLK_PAGEUP; break;
        case MapKey::kPageDown: key = SDLK_PAGEDOWN; break;
        case MapKey::kDelete: key = SDLK_DELETE; break;
        case MapKey::kFn: key = k.ch >= 1 && k.ch <= 12 ? static_cast<SDL_Keycode>(SDLK_F1 + k.ch - 1) : 0; break;
        default:
            if (k.ch >= 'A' && k.ch <= 'Z') key = static_cast<SDL_Keycode>(k.ch - 'A' + 'a'), mod |= SDL_KMOD_SHIFT;  // (a capital: Shift and its letter)
            else if (k.ch > ' ' && k.ch < 0x7F) key = static_cast<SDL_Keycode>(k.ch);
            else if (k.ch == ' ') key = SDLK_SPACE;
    }
    if (!key) return *err = "\"" + std::string(notation) + "\" is not a key a command can have", false;
    if (!(mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) && k.kind != MapKey::kFn)
        return *err = "\"" + std::string(notation) + "\" has no Ctrl, Alt or Cmd: it is the text's (give it one, or map it with blit.map)", false;
    out->key = key;
    out->mods = mods_of(static_cast<SDL_Keymod>(mod));
    return true;
}

// init.lua's blit.keys["Show Build"] = "<C-S-y>" (or a list of them, or
// false for none): the command's keys, wherever they are shown, and the
// keys that run it; another command that had one of them no longer does.
// "" if done, else what was wrong.
std::string App::command_keys_set(std::string_view title, const std::vector<std::string>* chords, std::string* chord_error) {
    if (!commands_) return "the commands are not made yet";
    const u32 id = command_id(title);
    if (id == ~0u) return "blit.keys: " + command_name_wrong(title, command_names(false));
    std::vector<Chord> keys;
    for (const std::string& n : chords ? *chords : std::vector<std::string>()) {
        Chord ch;
        std::string err;
        if (!chord_of(n, &ch, &err) && chord_error) *chord_error = err;
        if (!err.empty()) return "blit.keys[\"" + std::string(title) + "\"]: " + err;
        keys.push_back(ch);
    }
    auto same = [](const Chord& a, const Chord& b) { return a.key == b.key && a.mods == b.mods; };
    for (Commands::Command& c : commands_->all) {  // (one key, one command)
        const size_t had = c.keys.size();
        std::erase_if(c.keys, [&](const Chord& o) { return std::ranges::any_of(keys, [&](const Chord& k) { return same(k, o); }); });
        if (c.keys.size() != had) c.user = true;
    }
    Commands::Command& c = commands_->all[id];
    c.keys = std::move(keys);
    c.user = commands_->rebound = true;
    menu_keys_sync();
    ++debug_gen_;  // (the Debug tab writes its commands' keys)
    dirty_ = true;
    return {};
}

// init.lua read again: every command's keys blit's own once more.
void App::command_keys_reset() {
    if (!commands_ || !commands_->rebound) return;
    for (Commands::Command& c : commands_->all) c.keys = c.builtin, c.user = false;
    commands_->rebound = false;
    menu_keys_sync();
    ++debug_gen_;
}

u32 App::command_needs(std::string_view title) const {
    const u32 id = command_id(title);
    return id == ~0u ? 0 : commands_->all[id].needs;
}

std::string App::command_needs_check() const {
    std::string out;
    for (const auto& [title, needs] : commands_->needs_later)
        if (command_id(title) == ~0u) out += "needs: no command \"" + title + "\"\n";
    for (const auto& [title, on] : commands_->states_later)
        if (command_id(title) == ~0u) out += "state: no command \"" + title + "\"\n";
    return out + command_table_check(command_names(false));  // (titles twice, old names that lead nowhere)
}

std::string App::command_keys_all(std::string_view title) const {
    std::string keys;
    if (const u32 id = command_id(title); id != ~0u)
        for (const Chord& ch : commands_->all[id].keys) keys += (keys.empty() ? "" : ", ") + chord_text(ch.key, keymod_of(ch.mods));
    return keys;
}

CommandNames App::command_names(bool scripts) const {
    CommandNames n;
    if (commands_)
        for (const Commands::Command& c : commands_->all) n.titles.push_back(c.title);
    if (scripts && script_)
        for (const ScriptUi::Command& c : script_->commands)
            if (!c.title.empty()) n.titles.push_back(c.title);
    for (const auto& [was, now] : commands_renamed()) n.renamed.emplace_back(was, now);
    return n;
}

// Who has a chord before a command it is given to, and where.
std::string App::chord_shadowed(const std::string& notation) const {
    Chord ch;
    std::string err;
    if (!chord_of(notation, &ch, &err)) return {};
    const SDL_Keymod mod = keymod_of(ch.mods);
    if (!(mod & SDL_KMOD_CTRL) || (mod & (SDL_KMOD_SHIFT | SDL_KMOD_GUI))) return {};
    std::string whose;
    // (On a Mac init.lua's keys come before Vim's; where Ctrl is both's, Vim's come first.)
    if (kCtrlShared && cfg_.modal && !(mod & SDL_KMOD_ALT)) {
        const bool normal = vim_takes_ctrl(ch.key, false), insert = vim_takes_ctrl(ch.key, true);
        if (normal || insert) whose = normal && insert ? "Vim's in its modes" : normal ? "Vim's in Normal mode" : "Vim's in Insert mode";
    }
    if (ch.key < 128) whose += (whose.empty() ? "" : ", and ") + std::string("the program's where a terminal has the keyboard");
    return whose;
}

// What is in front (and open) that commands need: CommandNeed's bits.
u32 App::front_have() const {
    const Doc& front = *pane_->doc;
    u32 have = 0;
    if (front.wave) have |= kNeedWaves;
    if (front.term) have |= kNeedTerm;
    const std::string lang = front.term ? std::string() : file_language();
    if (front.nb || lang == "python" || lang == "julia" || lang == "r" || lang == "matlab") have |= kNeedCells | kNeedRunCells;
    if (lang == "markdown") have |= kNeedRunCells;
    if (front.pdf) have |= kNeedPdf;
    const std::string& path = front.ed.path;
    if (front.jtree || (front.has_own_text() && (path.ends_with(".json") || path.ends_with(".geojson") || path.ends_with(".ipynb") || lang == "json"))) have |= kNeedJson;
    if (front.pcap) have |= kNeedCapture;
    if (front.table && TableTabs::is_db_path(path)) have |= kNeedDb;
    if (front.table && const_cast<App&>(*this).tables().arrays_front()) have |= kNeedArrays;
    if (SqlFeature::sql_doc(&front)) have |= kNeedSql;
    if (NetPadFeature::net_doc(&front)) have |= kNeedHttp;
    if (!path.empty() && TableTabs::is_table_path(path)) have |= kNeedCsv;
    if (front.image || (!path.empty() && (ImageTabs::is_picture_path(path) || ImageTabs::is_data_path(path)))) have |= kNeedPicture;
    App& self = const_cast<App&>(*this);  // (asking changes nothing)
    if (front.hex || front.fields || self.binary().hex_in_front()) have |= kNeedHex;
    if (self.serial_mon().here(nullptr, false)) have |= kNeedSerial | kNeedStream;
    else if (self.serial_mon().stream_here(nullptr, false)) have |= kNeedStream;
    if (front.has_own_text()) have |= kNeedText;
    return have;
}

bool App::command_offered(std::string_view title) const { return lab_allows(title) && command_here(title); }

u32 App::command_id(std::string_view title) const {
    if (!commands_) return ~0u;
    const auto it = commands_->by_title.find(title);
    return it == commands_->by_title.end() ? ~0u : it->second;
}

size_t App::command_count() const { return commands_ ? commands_->all.size() : 0; }

const std::string& App::command_title(size_t id) const { return commands_->all[id].title; }

bool App::command_here(std::string_view title) const {
    const u32 id = command_id(title);
    if (id == ~0u) return true;  // (a plugin's: wherever it is)
    const u32 front = commands_->all[id].needs & ~(kNeedProject | kNeedReady);
    return !front || (front & ~front_have()) == 0;
}

// Cmd+F: a search in the file in front, starting from the selection (its
// first line) or else the word at the cursor, which is put there selected,
// so that typing replaces it. With modes it is Vim's / with that typed (as
// a pattern that finds it as it stands); without, and for Cmd+Option+F in
// either case, the box that finds (and replaces) in the file.
void App::comment_lines() {
    Doc& d = *pane_->doc;
    if (!d.has_own_text() || d.settings) return;
    if (panel_has_keyboard()) panel_focus(false);
    vim_attach();
    vim_language();  // (the file's comment syntax)
    if (vim_->comment_left.empty()) return notify("No comment syntax is known for " + (code_language().empty() ? std::string("this file") : code_language()));
    Editor& ed = d.ed;
    if (cfg_.modal && vim_->mode() != Vim::kInsert && vim_->mode() != Vim::kReplace) {  // (as gc and gcc are, Visual mode left)
        const bool visual = vim_->mode() == Vim::kVisual || vim_->mode() == Vim::kVisualLine || vim_->mode() == Vim::kVisualBlock;
        vim_->keys(ed, visual ? "gc" : "gcc");
        vim_after(Vim::kHandled);
        dirty_ = true;
        return;
    }
    const u64 lo = ed.sel_min(), hi = ed.sel_max();
    const u64 l0 = ed.buf.line_of(lo);
    u64 l1 = ed.buf.line_of(hi);
    if (hi > lo && l1 > l0 && hi == ed.buf.line_start(l1)) --l1;  // (a selection that ends where a line starts leaves that line be)
    vim_->toggle_comment(ed, l0, l1);
    if (!vim_->message().empty()) notify(vim_->message());
    vim_after(Vim::kHandled);
    dirty_ = true;
}

void App::find_in_file(bool replace) {
    Doc& d = *pane_->doc;
    if (d.term) {  // a terminal: the box, over the lines it keeps (never Vim's /: its keys are the program's)
        if (panel_has_keyboard()) panel_focus(false);
        lsp().lsp_close(LspFeature::kPopAll);
        finding().file_open(false, {});
        return;
    }
    if (!d.has_own_text() || d.ed.buf.size() == 0) return;  // (the start screen's empty file too)
    if (panel_has_keyboard()) panel_focus(false);
    Editor& ed = d.ed;
    u64 lo = ed.sel_min(), hi = ed.sel_max();
    if (cfg_.modal) {
        vim_attach();
        if (!vim_selection(&lo, &hi)) lo = hi = 0;
    }
    std::string what = hi > lo ? ed.buf.text(lo, std::min<u64>(hi - lo, 400)) : std::string();
    what.resize(std::min(what.size(), what.find_first_of("\r\n")));
    if (what.empty()) what = word_at(ed.buf, ed.cursor());
    lsp().lsp_close(LspFeature::kPopAll);
    if (cfg_.modal && !replace) {
        if (find_open_) find_close(false);
        vim_->open_command(ed, '/', regex_escape(what), true);
        vim_after(Vim::kHandled);
        return;
    }
    finding().file_open(replace, what, lo, hi);
}

// The commands' keys this file handles (the others are their owners').
bool App::command_key(const SDL_KeyboardEvent& k) {
    if (!commands_) return false;
    // The box a change's mark offers and its old text's (appgit.cpp); the
    // settings screen's keys, a folder's listing's, and a merge's, a
    // rebase's, a blame's or a diff tab's own (appgit.cpp).
    if (git().boxes_key(k)) return true;
    const bool text_keys = !find_open_ && !panel_has_keyboard();
    if (text_keys && pane_->doc->settings) {
        if (settings_key(k)) return true;
    } else if (text_keys && pane_->doc->dired) {
        if (dired().key(k)) return true;
    } else if (text_keys && doctor_tools().key(k)) {  // (Enter on an absent program in the toolchains' report)
        return true;
    } else if (git().view_key(k)) {
        return true;
    }
    const u8 m = mods_of(k.mod);
    const SDL_Keycode key = key_of(k);
    // init.lua's keys (blit.keys) first, whoever had them before; and a key
    // blit gives a command that init.lua took away (or gave to another)
    // does nothing (Vim, a terminal and a mapping that want it have had it).
    if (commands_->rebound && !command_sending_) {
        for (u32 i = 0; i < commands_->all.size(); ++i) {
            const Commands::Command& c = commands_->all[i];
            if (!c.user) continue;
            for (const Chord& ch : c.keys)
                if (ch.key == key && ch.mods == m) {
                    palette_run(i, RunBy::kKey);
                    return true;
                }
        }
        for (const Commands::Command& c : commands_->all) {
            if (!c.user) continue;
            for (const Chord& ch : c.builtin)
                if (ch.key == key && ch.mods == m && std::ranges::none_of(c.keys, [&](const Chord& o) { return o.key == key && o.mods == m; })) return true;
        }
    }
    // (The panel's own keys for another of its tabs: which tab a command
    // showed last no longer says which has the keyboard.)
    for (const Commands::Command& c : commands_->all) {
        if (!c.here) continue;
        for (const Chord& ch : c.keys)
            if (ch.key == key && ch.mods == m) {
                command_ran(c.title, RunBy::kKey);
                command_depth(1);
                command_ns_ = now_ns();
                c.run();
                command_depth(-1);
                return true;
            }
    }
    return false;
}

// Whether init.lua's blit.keys has a chord: given to a command, or taken
// from the one blit gives it to. It is that before it is the panel's or a
// tab's own (command_key).
bool App::command_key_moved(const Chord& k) const {
    if (!commands_ || !commands_->rebound) return false;
    auto has = [&](const std::vector<Chord>& keys) { return std::ranges::any_of(keys, [&](const Chord& o) { return o.key == k.key && o.mods == k.mods; }); };
    return std::ranges::any_of(commands_->all, [&](const Commands::Command& c) { return c.user && (has(c.keys) || has(c.builtin)); });
}

// A key of a command handled elsewhere (on_key's own, the panel's, the
// splits', a language server's ...), about to be: counted as that command run.
void App::command_key_elsewhere(const SDL_KeyboardEvent& k) {
    if (!commands_ || command_sending_ || find_open_) return;
    const u8 m = mods_of(k.mod);
    const SDL_Keycode key = key_of(k);
    if (!(m & ~kS) && !(key >= SDLK_F1 && key <= SDLK_F12)) return;  // (Space and Escape in one view: not a command's anywhere else)
    const u32 have = front_have();
    for (const Commands::Command& c : commands_->all) {
        if (c.here || c.user || (c.needs & ~(kNeedProject | kNeedReady) & ~have)) continue;
        for (const Chord& ch : c.keys)
            if (ch.key == key && ch.mods == m) return command_ran(c.title, RunBy::kKey);
    }
}

// Whether a key is one of the commands' chords (any command's, whoever
// handles it), without running it.
bool App::command_has_key(const SDL_KeyboardEvent& k) const {
    if (!commands_) return false;
    const u8 m = mods_of(k.mod);
    const SDL_Keycode key = key_of(k);
    for (const Commands::Command& c : commands_->all)
        for (const Chord& ch : c.keys)
            if (ch.key == key && ch.mods == m) return true;
    return false;
}

// The commands a chord is a key of (any command's, whoever handles it).
std::vector<std::string> App::commands_with_key(const SDL_KeyboardEvent& k) const {
    std::vector<std::string> out;
    if (!commands_) return out;
    const u8 m = mods_of(k.mod);
    const SDL_Keycode key = key_of(k);
    for (const Commands::Command& c : commands_->all)
        for (const Chord& ch : c.keys)
            if (ch.key == key && ch.mods == m) {
                out.push_back(c.title);
                break;
            }
    return out;
}

// Commands that were renamed (CommandReg::renamed): an init.lua, a plugin or a key
// mapping written with the old name still finds the command.
namespace {
std::string_view command_renamed(std::string_view title) {
    for (const auto& [was, now] : commands_renamed())
        if (title == was) return now;
    return title;
}
}  // namespace

// A command by its name, as the command search lists it (else one whose
// name starts so, any case): run as the search would. False if none is.
bool App::command_run_named(std::string_view title, RunBy by) {
    if (title.empty()) return false;  // (every name starts so)
    title = command_renamed(title);
    const std::vector<PaletteItem> items = palette_items();
    const std::string want = str_lower(title);
    for (int pass = 0; pass < 3; ++pass)
        for (const PaletteItem& it : items)
            if (pass == 0 ? it.title == title : pass == 1 ? str_lower(it.title) == want : str_lower(it.title).starts_with(want)) {
                palette_run(it.id, by);
                dirty_ = true;
                return true;
            }
    // (One not offered here, by its whole name or a name it had: run all the same, to say why it cannot.)
    if (command_by_title(title, by)) {
        dirty_ = true;
        return true;
    }
    return false;
}

bool App::debug_step_key(const SDL_KeyboardEvent& k) const {
    if (!commands_) return false;
    const u8 m = mods_of(k.mod);
    const SDL_Keycode key = key_of(k);
    return std::ranges::any_of(commands_->all, [&](const Commands::Command& c) { return c.steps && std::ranges::any_of(c.keys, [&](const Chord& ch) { return ch.key == key && ch.mods == m; }); });
}

// For the tests: each chord that two commands have (on this system's list),
// with the commands' names; "" when there is none.
std::string App::command_clashes() {
    std::string out;
    if (!commands_) return out;
    const std::vector<Commands::Command>& all = commands_->all;
    for (size_t i = 0; i < all.size(); ++i)
        for (const Chord& ch : all[i].keys)
            for (size_t j = i + 1; j < all.size(); ++j)
                for (const Chord& other : all[j].keys)
                    if (ch.key == other.key && ch.mods == other.mods)
                        out += chord_text(ch.key, keymod_of(ch.mods)) + ": " + all[i].title + " / " + all[j].title + "\n";
    return out;
}

bool App::command_key_now(std::string_view title, SDL_KeyboardEvent* out) {
    if (!commands_) return false;
    const Commands::Command* found = nullptr;
    for (int pass = 0; pass < 2 && !found; ++pass)
        for (const Commands::Command& c : commands_->all)
            if (pass == 0 ? c.title == title : std::string_view(c.title).starts_with(title)) {
                found = &c;
                break;
            }
    if (!found || found->keys.empty()) return false;
    auto event = [](const Chord& ch) {
        SDL_KeyboardEvent e{};
        e.type = SDL_EVENT_KEY_DOWN;
        e.key = ch.key;
        e.mod = keymod_of(ch.mods);
        e.down = true;
        return e;
    };
    *out = event(found->keys[0]);
    if (!pane_ || !pane_->doc) return true;  // (asked while a split is being made: nothing in it for Vim yet)
    for (const Chord& ch : found->keys)
        if (const SDL_KeyboardEvent e = event(ch); !modal().owns_key(e)) {
            *out = e;
            break;
        }
    return true;
}

bool App::command_exists(std::string_view title) const {
    title = command_renamed(title);
    if (script_)  // (a plugin's command, by its title)
        for (const ScriptUi::Command& c : script_->commands)
            if (!c.title.empty() && c.title == title) return true;
    return command_id(title) != ~0u;  // (a name it had too)
}

bool App::command_builtin(std::string_view title) const {
    return commands_ && std::ranges::any_of(commands_->all, [&](const Commands::Command& c) { return c.title == title; });
}

bool App::command_by_title(std::string_view title, RunBy by) {
    title = command_renamed(title);
    if (script_)
        for (u32 i = 0; i < script_->commands.size(); ++i)
            if (!script_->commands[i].title.empty() && script_->commands[i].title == title) {
                palette_run(0x80000000u | i, by);
                return true;
            }
    if (const u32 id = command_id(title); id != ~0u) {  // (by a name it had too)
        palette_run(id, by);
        return true;
    }
    return false;
}

std::string App::command_keys(std::string_view title, size_t which) {
    if (!commands_ || !font_) return {};
    for (const Commands::Command& c : commands_->all)
        if (c.title == title && !c.keys.empty()) {
            const auto& k = c.keys[std::min(which, c.keys.size() - 1)];
            return key_symbols(chord_text(k.key, keymod_of(k.mods)), *font_);
        }
    return {};
}

// A command's key that works where the keyboard is now (not one Vim's
// modes have here), as the hints write it; "" if it has none.
std::string App::command_keys_now(std::string_view title) {
    SDL_KeyboardEvent e{};
    if (!font_ || !command_key_now(title, &e)) return {};
    return key_symbols(chord_text(e.key, e.mod), *font_);
}

// A mapping, and a script's command, as the command search lists them.
static std::string mapping_title(const Keymaps::Map& m) {
    std::string modes;
    for (const auto& [bit, letter] : {std::pair{Keymaps::kNormal, 'n'}, {Keymaps::kInsert, 'i'}, {Keymaps::kVisual, 'v'}, {Keymaps::kPending, 'o'}, {Keymaps::kCommand, 'c'}})
        if (m.modes & bit) modes += letter;
    const std::string what = m.fn >= 0 ? (m.desc.empty() ? std::string("<function>") : m.desc) : m.keys + (m.desc.empty() ? "" : "  " + m.desc);
    return "Mapping " + key_notation(m.lhs) + " (" + modes + "): " + what;
}
static std::string script_title(const ScriptUi::Command& c) { return !c.title.empty() ? c.title : ":" + c.name + (c.desc.empty() ? "" : "  " + c.desc); }  // (a plugin's, by the name it gave it)

std::vector<App::PaletteItem> App::palette_items(bool all) {
    std::vector<PaletteItem> out;
    if (!commands_) return out;
    // (Those for what is in front: the waves', a terminal's, a cell's, a
    // PDF's ... only with it there. The project's kinds: Find leaves out.)
    const u32 have = front_have();
    for (u32 i = 0; i < commands_->all.size(); ++i) {
        const Commands::Command& c = commands_->all[i];
        if (const u32 front = c.needs & ~(kNeedProject | kNeedReady); !all && (front & ~have)) continue;
        PaletteItem it{c.title, {}, i, c.state ? c.state() : -1};
        // (The keys that work in the tab in front first: Ctrl+W is Vim's in
        // Normal mode, so Close the tab shows Ctrl+F4 first there.)
        std::vector<Chord> keys = c.keys;
        if (kCtrlShared) std::ranges::stable_partition(keys, [&](const Chord& ch) {
                SDL_KeyboardEvent e{};
                e.type = SDL_EVENT_KEY_DOWN;
                e.key = ch.key;
                e.mod = keymod_of(ch.mods);
                e.down = true;
                return modal().key_taken_by(e).empty();
            });
        for (const Chord& ch : keys) it.keys += (it.keys.empty() ? "" : "  ") + chord_text(ch.key, keymod_of(ch.mods));
        if (cfg_.modal)  // (and its keys in Normal mode, for a daily one)
            for (const VimCommandKey& v : kVimCommands)
                if (c.title == v.title) it.keys += (it.keys.empty() ? "g" : "  g") + std::string(1, v.key);
        out.push_back(std::move(it));
    }
    // The scripts' commands (:Name), run as Vim's command line would.
    if (script_)
        for (u32 i = 0; i < script_->commands.size(); ++i) {
            const auto& sc = script_->commands[i];
            out.push_back({script_title(sc), sc.title.empty() ? std::string() : ":" + sc.name, 0x80000000u | i});
        }
    // The scripts' mappings of one chord (Cmd+B, F5, Alt+J...), which take
    // that key from a command in their modes: keys looked up find them too.
    if (script_)
        for (u32 i = 0; i < script_->maps.all().size(); ++i) {
            const Keymaps::Map& m = script_->maps.all()[i];
            if (m.lhs.size() != 1 || (m.lhs[0].kind == MapKey::kChar && !(m.lhs[0].mods & (MapKey::kCtrl | MapKey::kAlt | MapKey::kCmd)))) continue;
            const SDL_KeyboardEvent press = press_of(m.lhs[0]);
            out.push_back({mapping_title(m), chord_text(press.key, press.mod), kMappingItem | i});
        }
    return out;
}

// (What it changed in the arrangement of the splits is a step of its own.)
void App::palette_run(u32 id, RunBy by) {
    palette_do(id, by);
    layout_tick();
}

void App::palette_do(u32 id, RunBy by) {
    const AskedScope asked(user_asked_, true);
    command_ns_ = now_ns();
    struct Under {  // (what it runs is part of it)
        App& a;
        int n = 0;
        ~Under() { a.command_depth(-n); }
    } under{*this};
    const auto ran = [&](std::string_view title) { command_ran(title, by), command_depth(under.n = 1); };
    if ((id & 0xC0000000u) == kMappingItem) {  // a mapping, as its key would run it
        const u32 i = id & ~kMappingItem;
        if (!script_ || i >= script_->maps.all().size()) return;
        const Keymaps::Map m = script_->maps.all()[i];
        ran(mapping_title(m));
        script_run_map(m);
        dirty_ = true;
        return;
    }
    if (id & 0x80000000u) {
        const u32 i = id & 0x7FFFFFFFu;
        if (!script_ || i >= script_->commands.size()) return;
        VimRequest q;
        q.kind = VimRequest::kEx;
        q.name = script_->commands[i].name;
        ran(script_title(script_->commands[i]));
        script_ex(q);
        dirty_ = true;
        return;
    }
    if (!commands_ || id >= commands_->all.size()) return;
    const Commands::Command& c = commands_->all[id];
    ran(c.title);
    if (c.run) {
        c.run();
    } else if (!c.builtin.empty()) {  // the very key blit gives it, through the handlers that own it
        SDL_KeyboardEvent ev{};
        ev.type = SDL_EVENT_KEY_DOWN;
        ev.key = c.builtin[0].key;
        ev.mod = keymod_of(c.builtin[0].mods);
        ev.down = true;
        command_sending_ = true;  // (the editor's, even where Vim has the key)
        on_key(ev);
        command_sending_ = false;
    }
    dirty_ = true;
}

// ---------------------------------------------------------------- what the new keys do

// The tab in front, one place left or right among its split's tabs.
void App::tab_shift(int by) {
    const size_t n = pane_->docs.size(), at = pane_->tab;
    if (by < 0 && at > 0) move_doc(pane_, at, pane_, at - 1);
    else if (by > 0 && at + 1 < n) move_doc(pane_, at, pane_, at + 2);
}

// The tab in front, into the split on that side (made, if there is none).
void App::tab_to_split(Edge edge) {
    Pane* const from = pane_;
    maximize_off(from->win);  // (among the others, where it is)
    const int cx = (from->x0 + from->x1) / 2, cy = (from->y0 + from->y1) / 2;
    Pane* to = edge == kEdgeLeft    ? split_at(from->x0 - 4, cy)
               : edge == kEdgeRight ? split_at(from->x1 + 4, cy)
               : edge == kEdgeTop   ? split_at(cx, from->y0 - 4)
                                    : split_at(cx, from->y1 + 4);
    if (to == from) to = nullptr;
    if (!to && from->docs.size() < 2) {
        // Its only tab is the split: the split itself goes to that side of
        // the one next to it (the terminals' below the file: beside it), as
        // dragging the tab to that edge does.
        const bool across = edge == kEdgeLeft || edge == kEdgeRight;
        Pane* next = across ? split_at(cx, from->y0 - 4) : split_at(from->x0 - 4, cy);
        if (!next || next == from) next = across ? split_at(cx, from->y1 + 4) : split_at(from->x1 + 4, cy);
        if (!next || next == from) return notify("Its only tab, in the only split: nowhere to move it");
        pane_beside(from, next, edge);
        focus_pane(from);
        return;
    }
    if (!to) {
        to = split_pane(from, edge);
        if (!to) return;
        move_doc(from, from->tab, to, 0);
        // The split was made with a new empty file in it: that goes.
        for (size_t i = 0; i < to->docs.size(); ++i) {
            const Doc& d = *to->docs[i];
            if (to->docs.size() > 1 && d.ed.path.empty() && !d.ed.modified() && d.ed.buf.size() == 0 && d.has_own_text() && d.title.empty()) {
                Pane* const keep = pane_;
                pane_ = to;
                tab_close(i, true);
                pane_ = keep;
                break;
            }
        }
    } else {
        move_doc(from, from->tab, to, to->docs.size());
    }
    focus_pane(to);
    dirty_ = true;
}

// The focused split, wider (or narrower), or taller (or shorter): the
// nearest division of the window the right way round moves, by a twentieth.
void App::split_grow(bool across, int by) {
    // The path from the root to the focused pane's leaf.
    std::vector<SplitNode*> path;
    std::function<bool(SplitNode*)> find = [&](SplitNode* n) {
        if (!n) return false;
        path.push_back(n);
        if (n->pane == pane_) return true;
        if (find(n->a.get()) || find(n->b.get())) return true;
        path.pop_back();
        return false;
    };
    maximize_off(pane_->win);
    if (!find(tree_of(pane_).get())) return;
    for (size_t i = path.size() - 1; i-- > 0;) {
        SplitNode* n = path[i];
        if (!n->a || !n->b || n->side_by_side != across) continue;
        const bool first = n->a.get() == path[i + 1];
        const float d = 0.05f * static_cast<float>(by) * (first ? 1.0f : -1.0f);
        split_sizes().divide(*n, std::clamp(n->share + d, 0.1f, 0.9f));  // (one locked: locked at its new size)
        layout_run(pane_->id * 2 + (across ? 1 : 0) + 2);  // (again and again: one step to undo)
        place_panes(px_w_, px_h_);
        for (const std::unique_ptr<Pane>& p : panes_) p->cache_rev = ~0ull;
        dirty_ = true;
        return;
    }
}

// Ctrl-W =: the splits of each row and column made the same size (the
// terminals' split along the bottom kept as it is, and any size locked).
void App::splits_equal() {
    auto terms = [](const SplitNode* n) {
        std::function<bool(const SplitNode*)> all = [&](const SplitNode* m) -> bool {
            if (!m) return true;
            if (m->pane) return !m->pane->docs.empty() && std::ranges::all_of(m->pane->docs, [](const std::shared_ptr<Doc>& d) { return static_cast<bool>(d->term); });
            return all(m->a.get()) && all(m->b.get());
        };
        return all(n);
    };
    maximize_off(pane_->win);
    split_sizes().even(*tree_of(pane_), [&](const SplitNode& n) { return terms(n.a.get()) || terms(n.b.get()); });
    place_panes(px_w_, px_h_);
    for (const std::unique_ptr<Pane>& p : panes_) p->cache_rev = ~0ull;
    dirty_ = true;
}

}  // namespace blit

// ---------------------------------------------------------------- the menu bar

#if defined(__APPLE__)
namespace blit {

namespace {

// The commands clicked in the menu bar, for the main loop to run (a click
// comes while SDL reads events, on the main thread).
std::vector<u32>& menu_clicked() {
    static std::vector<u32> ids;
    return ids;
}

// The commands in the menu bar (by id), and which of them were shown last.
std::vector<int>& menu_ids() {
    static std::vector<int> ids;
    return ids;
}
std::string& menu_shown() {
    static std::string s;
    return s;
}
std::string& menu_stamp() {  // (what the shown ones were said for)
    static std::string s;
    return s;
}

void menu_click(int id) {
    menu_clicked().push_back(static_cast<u32>(id));
    post_wake(Wake::kMenu);
}

// A chord as Cocoa writes a key equivalent: its character (0: none it can
// show) and its modifiers (1 Cmd, 2 Shift, 4 Option, 8 Control).
unsigned menu_key(const Chord& c, unsigned* mods) {
    *mods = (c.mods & kP ? 1u : 0u) | (c.mods & kS ? 2u : 0u) | (c.mods & kA ? 4u : 0u) | (c.mods & kC ? 8u : 0u);
    const SDL_Keycode k = c.key;
    if (k >= SDLK_F1 && k <= SDLK_F12) return 0xF704 + static_cast<unsigned>(k - SDLK_F1);
    switch (k) {
        case SDLK_UP: return 0xF700;
        case SDLK_DOWN: return 0xF701;
        case SDLK_LEFT: return 0xF702;
        case SDLK_RIGHT: return 0xF703;
        case SDLK_HOME: return 0xF729;
        case SDLK_END: return 0xF72B;
        case SDLK_PAGEUP: return 0xF72C;
        case SDLK_PAGEDOWN: return 0xF72D;
        case SDLK_DELETE: return 0xF728;
        case SDLK_BACKSPACE: return 0x7F;
        case SDLK_RETURN: return '\r';
        case SDLK_TAB: return '\t';
        case SDLK_ESCAPE: return 0x1B;
        default: break;
    }
    if (k >= 0x20 && k < 0x7F) return static_cast<unsigned>(k);
    return 0;
}

}  // namespace

// blit's commands in the system's menu bar, as a Mac app has them: every
// command of the command menu's (\), each menu one or more of its groups
// (their own groups submenus), the ones a Mac app puts first first, each
// with its keys. The keys stay the window's (blit runs a key as where it
// was pressed has it); a click runs the command as the command search
// would. Each command is in one place (Help's few aside).
void App::menu_create() {
    if (!commands_) return;
    static const struct Top {
        const char* name;
        const char* groups;  // the command menu's groups, by their keys: "f" its items here, ">R" a submenu; "^" the top's own
        std::vector<const char*> head;  // first, in this order ("-": a line between)
    } kTops[] = {
        {"File", "f q >R >N",
         {"New file", "Open a file\xE2\x80\xA6", "Open a folder\xE2\x80\xA6", "New project\xE2\x80\xA6", "Connect to a server\xE2\x80\xA6", "-", "Save", "Save as\xE2\x80\xA6", "Save with sudo",
          "Save all", "Revert to disk", "-", "Close the tab", "Close the other tabs", "Close all tabs", "Reopen the closed tab"}},
        {"Edit", "E", {"Undo", "Redo", "-", "Cut", "Copy", "Paste", "Select all", "-", "Find in this file", "Replace in this file"}},
        {"View", "u >x >w >W",
         {"Open the command menu", "Command search", "-", "Show or hide the side panel", "Show Files", "Show Problems", "Show Git", "Show Build", "Show Tests", "Show Targets",
          "Show or hide the Inspector", "Show Debug", "Show Profile", "Show or hide the terminal", "-", "Make the text bigger", "Make the text smaller", "Reset text size", "Make the interface bigger", "Make the interface smaller", "Reset the interface size",
          "Make this split's text bigger", "Make this split's text smaller", "Reset this split's text size", "Soft wrap (on or off)", "Distraction-free mode (on or off)",
          "Choose a theme\xE2\x80\xA6"}},
        {"Search", "s", {"Search in files", "Replace in files", "Search everywhere"}},
        {"Go", "^ b",
         {"Go to file", "Show the file's outline", "-", "Go to the definition", "Find references", "Go back", "Go forward", "-", "Go to the next problem",
          "Go to the previous problem", "-", "Go to the next tab", "Go to the previous tab"}},
        {"Code", "c >C >y >n >m", {}},
        {"Git", "g", {}},
        {"Run", "r >p",
         {"Build the project", "Run the chosen task", "Stop the build", "Edit the run configurations", "-", "Run the tests", "Run the test at the cursor", "Debug the test at the cursor", "-",
          "Record a profile of the Profile tab's program"}},
        {"Debug", "d",
         {"Start or continue debugging", "Stop debugging", "Restart debugging", "Pause the program being debugged", "Add or remove a breakpoint", "Step over", "Step into",
          "Step out"}},
        {"Terminal", "t", {}},
        {"Hardware", "h",
         {"Flash the board", "Attach to the running board", "Read the flash back and compare", "Choose the probe\xE2\x80\xA6", "Show the devices", "Show the board farm", "-", "Open the board's serial monitor",
          "Open the board's RTT", "Show the peripherals", "Show the fault report", "Show the RTOS's tasks and queues", "Show the stack depth", "-",
          "Program the FPGA (SRAM)", "Program the FPGA's flash", "Show the timing paths", "Show the pins", "Open the last run's waves", "Run the simulation\xE2\x80\xA6", "Debug the simulation line by line\xE2\x80\xA6",
          "Run a regression\xE2\x80\xA6", "Open a simulation log\xE2\x80\xA6"}},
    };
    // A group's submenu: its name as a Mac menu says it (none of them "Window", the system's).
    static const std::pair<const char*, const char*> kNames[] = {
        {"R", "Remote"}, {"N", "Notes"}, {"RS", "Share and pair"}, {"x", "Problems"}, {"w", "Splits"}, {"W", "Waves"}, {"C", "C and C++"}, {"y", "Python"},
        {"n", "Notebook cells"}, {"m", "MATLAB"}, {"p", "Profile"}, {"gG", "Pull requests and CI"}, {"gK", "Git LFS"}, {"gv", "Bisect"}, {"g@", "Jujutsu"}, {"dR", "rr"}, {"dg", "GPU"},
        {"dM", "Memory"}, {"he", "ESP32"}, {"h,", "Registers and memory"}, {"h;", "Instruction trace"}, {"hq", "CAN bus"}, {"h*", "Packets, timing and pinouts"}, {"hV", "Device updates and TrustZone"}, {"hH", "Filesystem images"}, {"hh", "Bench, USB, BLE and simulation"}, {"ho", "RTOS"}, {"hP", "Power and battery"}, {"bW", "Working set"}, {"hv", "FPGA and Vivado"}, {"hu", "Simulation and UVM"}, {"hi", "Serial port"}, {"sQ", "Quickfix"},
    };
    // The File menu's rarer commands in submenus of their own, by what they
    // are for (the menu alone: their keys in the command menu stay as they
    // are), so that what is used every day is not lost in fifty items.
    static const std::pair<const char*, const char*> kFileSubs[] = {
        {"Add a folder beside the project\xE2\x80\xA6", "Folders"},
        {"Remove a folder added beside the project\xE2\x80\xA6", "Folders"},
        {"Open a folder in a new window\xE2\x80\xA6", "Folders"},
        {"Open a folder on this machine\xE2\x80\xA6", "Folders"},
        {"Edit the folder as text", "Folders"},
        {"Reveal in the file manager", "Folders"},
        {"Extract the archive chosen in Files to\xE2\x80\xA6", "Folders"},
        {"Trust this folder", "Folders"},
        {"Stop trusting this folder", "Folders"},
        {"Open the project's private settings (.blit/local.lua)", "Folders"},
        {"Open a project settings file\xE2\x80\xA6", "Folders"},
        {"Compare with disk", "Compare"},
        {"Compare with another file\xE2\x80\xA6", "Compare"},
        {"Compare the bytes with another file\xE2\x80\xA6", "Compare"},
        {"Compare two folders\xE2\x80\xA6", "Compare"},
        {"Compare the picture with another\xE2\x80\xA6", "Compare"},
        {"Compare the firmware image with another build\xE2\x80\xA6", "Compare"},
        {"Open the file as hex", "View the file as"},
        {"Open with the system's app", "View the file as"},
        {"Inspect a binary\xE2\x80\xA6", "View the file as"},
        {"Show a tab of the binary inspector\xE2\x80\xA6", "View the file as"},
        {"Open a file as audio\xE2\x80\xA6", "View the file as"},
        {"Work out checksums\xE2\x80\xA6", "View the file as"},
        {"Look inside the file\xE2\x80\xA6", "View the file as"},
        {"Browse the files inside an image\xE2\x80\xA6", "View the file as"},
        {"List the parts (SBOM)\xE2\x80\xA6", "View the file as"},
        {"Go to an offset in the hex view\xE2\x80\xA6", "View the file as"},
        {"Find bytes in the hex view\xE2\x80\xA6", "View the file as"},
        {"Find the next bytes in the hex view", "View the file as"},
        {"Find the previous bytes in the hex view", "View the file as"},
        {"Save the rows shown as CSV\xE2\x80\xA6", "View the file as"},
        {"Group the table's rows by this column", "View the file as"},
        {"Copy the picture", "View the file as"},
        {"Show as a tree", "View the file as"},
        {"Read the bytes as messages\xE2\x80\xA6", "View the file as"},
        {"Show the CSV or TSV file as a table, or as text", "View the file as"},
        {"Query this database in a buffer", "View the file as"},
        {"Go to page\xE2\x80\xA6", "View the file as"},
        {"Show the file's local history", "View the file as"},
        {"Show the undo tree", "View the file as"},
        {"Show the TODOs", "View the file as"},
        {"Change the encoding\xE2\x80\xA6", "Encoding and line endings"},
        {"Change the line endings\xE2\x80\xA6", "Encoding and line endings"},
        {"Allow editing this vendored file", "Encoding and line endings"},
        {"Save with sudo", "Save a copy"},
        {"Save a copy on this machine\xE2\x80\xA6", "Save a copy"},
        {"Save a copy on another machine\xE2\x80\xA6", "Save a copy"},
        {"Open init.lua", "Setup"},
        {"Open this machine's own settings (machines/NAME.lua)", "Setup"},
        {"Start a temporary session", "Setup"},
        {"End the temporary session", "Setup"},
        {"Show what each file set up", "Setup"},
        {"Choose a theme\xE2\x80\xA6", "Setup"},
        {"Choose a font\xE2\x80\xA6", "Setup"},
        {"Install the grammar for this file's language", "Setup"},
        {"Install a missing program\xE2\x80\xA6", "Setup"},
        {"Put the blit command on the PATH", "Setup"},
        {"Check for updates", "Setup"},
        {"Skip this update", "Setup"},
        {"Go back to the blit before", "Setup"},
    };
    auto file_sub = [&](const std::string& title) -> const char* {
        for (const auto& [t, sub] : kFileSubs)
            if (title == t) return sub;
        return nullptr;
    };
    const std::vector<LeaderFeature::CommandLeaf> tree = LeaderFeature::command_tree();
    auto group_name = [&](const std::string& keys) {
        for (const auto& [k, n] : kNames)
            if (keys == k) return std::string(n);
        for (const LeaderFeature::CommandLeaf& l : tree)
            if (l.group && l.keys == keys) {
                std::string n = l.label;
                for (char& ch : n)
                    if (ch == '/') ch = ',';
                if (!n.empty()) n[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(n[0])));
                return n;
            }
        return keys;
    };
    auto is_group = [&](const std::string& keys) { return std::ranges::any_of(tree, [&](const LeaderFeature::CommandLeaf& l) { return l.group && l.keys == keys; }); };

    const auto& all = commands_->all;
    std::vector<char> used(all.size(), 0);
    for (const char* t : {"Settings", "Quit"})
        if (const u32 id = command_id(t); id != ~0u) used[id] = 1;  // (the application menu's)
    blit_mac_menu_handler(menu_click);
    menu_ids().clear();
    menu_shown().clear();
    menu_stamp().clear();
    bool line = false;  // (a line waits for the next item, so none ends a menu or comes twice)
    std::string at;     // (the menu the last item went in)
    auto add = [&](const std::string& menu, const std::string& title, bool again) {
        const u32 id = command_id(title);
        if (id == ~0u || (used[id] && !again)) return;
        used[id] = 1;
        if (menu != at) line = false, at = menu;
        if (line) blit_mac_menu_add(menu.c_str(), "-", 0, 0, 0);
        line = false;
        unsigned key = 0, mods = 0;
        if (!all[id].keys.empty()) key = menu_key(all[id].keys.front(), &mods);
        if (!key) mods = 0;
        blit_mac_menu_add(menu.c_str(), title.c_str(), static_cast<int>(id), key, mods);
        menu_ids().push_back(static_cast<int>(id));
    };
    auto rule = [&](const std::string& menu) {
        if (at == menu) line = true;
    };
    for (const Top& top : kTops) {
        const std::string name = top.name;
        for (const char* t : top.head) {
            if (std::strcmp(t, "-") == 0) rule(name);
            else add(name, t, false);
        }
        rule(name);
        // Its groups: each one's own items here (or in its submenu), its groups' in theirs.
        std::string_view gs = top.groups;
        while (!gs.empty()) {
            const size_t sp = gs.find(' ');
            std::string g(gs.substr(0, sp));
            gs = sp == std::string_view::npos ? std::string_view() : gs.substr(sp + 1);
            const bool sub = g.starts_with('>');
            if (sub) g.erase(0, 1);
            const bool root = g == "^";
            const std::string base = sub ? name + "/" + group_name(g) : name;
            for (const LeaderFeature::CommandLeaf& l : tree) {
                if (l.group) continue;
                if (root ? l.keys.size() != 1 : (l.keys.size() <= g.size() || !l.keys.starts_with(g))) continue;
                std::string menu = base;
                for (size_t n = g.size() + 1; !root && n < l.keys.size(); ++n)
                    if (const std::string pre = l.keys.substr(0, n); is_group(pre)) menu += "/" + group_name(pre);
                if (const char* fs = name == "File" && !sub ? file_sub(l.command) : nullptr) menu = name + "/" + fs;
                add(menu, l.command, false);
            }
            rule(name);
        }
    }
    for (const char* t : {"Open the manual", "Show the keys", "-", "Open the command menu", "Command search", "Command search: find by keys", "-", "Search the documentation\xE2\x80\xA6",
                          "Open a man page\xE2\x80\xA6", "Show the messages", "-", "Check for updates", "About blit"}) {
        if (std::strcmp(t, "-") == 0) rule("Help");
        else add("Help", t, true);
    }
    if (const u32 id = command_id("Settings"); id != ~0u) blit_mac_menu_app_item("Settings", static_cast<int>(id));
    if (const u32 id = command_id("Quit"); id != ~0u) blit_mac_menu_app_item("Quit", static_cast<int>(id));
    blit_mac_menu_done();
    menu_filter();
}

// The menu bar's items as the command search has them: one for a kind of
// target the project does not have (an FPGA's without HDL and its
// constraints, a board's without firmware, a GPU's without kernels), or
// for a place the keyboard is not (the waves' without waves in front, a
// terminal's without one), is hidden, as it is left out everywhere else.
// Said again when what that turns on changes (looked at every tick, so
// only what is cheap to look at).
void App::menu_filter() {
    std::string stamp = lab_scanned() ? (lab_busy() ? "b" : "s") : "-";
    for (int k = 0; k < 16; ++k) stamp += lab_has(k) ? '1' : '0';
    const Doc& front = *pane_->doc;
    stamp += std::to_string(reinterpret_cast<uintptr_t>(&front)) + "/" + std::to_string(front_have()) + "/" + std::to_string(lab_have(false)) + "/" + std::to_string(lab_have(true)) + front.ed.path;
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const auto& d : p->docs) stamp += "|" + std::to_string(reinterpret_cast<uintptr_t>(d.get()));
    if (stamp == menu_stamp()) return;
    menu_stamp() = stamp;
    std::string now(commands_->all.size(), '0');
    for (const int id : menu_ids()) {
        const std::string& t = commands_->all[static_cast<size_t>(id)].title;
        now[static_cast<size_t>(id)] = command_offered(t) ? '1' : '0';
    }
    std::string& was = menu_shown();
    if (now == was) return;
    was = now;
    blit_mac_menu_show_all(now.c_str());
}

void App::menu_take() {
    std::vector<u32> ids;
    ids.swap(menu_clicked());
    for (const u32 id : ids) palette_run(id, RunBy::kButton);
    dirty_ = true;
}

// The menu bar's keys as the commands have them now (init.lua's blit.keys).
void App::menu_keys_sync() {
    if (!commands_) return;
    for (const int id : menu_ids()) {
        const auto& keys = commands_->all[static_cast<size_t>(id)].keys;
        unsigned key = 0, mods = 0;
        if (!keys.empty()) key = menu_key(keys.front(), &mods);
        blit_mac_menu_key(id, key, key ? mods : 0);
    }
}

}  // namespace blit
#else
namespace blit {
void App::menu_create() {}
void App::menu_keys_sync() {}
void App::menu_take() {}
void App::menu_filter() {}
}  // namespace blit
#endif

namespace blit {

// Every command's keys, as they are on this system now (and with the
// changes init.lua's blit.keys made), in a tab of their own: the key
// reference that never goes out of date.
void App::keys_show() {
    std::string out = "Keys of " + build_line() + "\n";
    out += std::string(kPrimaryMod == SDL_KMOD_GUI ? "" : "(Ctrl is the editor's own key here, where a Mac has Cmd.)\n");
    out += "Every command is also in the command search (" + chord_text(SDLK_P, static_cast<SDL_Keymod>(kPrimaryMod | SDL_KMOD_SHIFT)) +
           ") and in the command menu (\\ in Normal mode, or " + chord_text(SDLK_SEMICOLON, static_cast<SDL_Keymod>(kPrimaryMod)) + ").\n\n";
    std::vector<std::pair<std::string, std::string>> rows;
    size_t widest = 0;
    for (const PaletteItem& it : palette_items(true)) {
        if (it.keys.empty() || (it.id & 0xC0000000u)) continue;
        rows.emplace_back(it.keys, it.title);
        widest = std::max<size_t>(widest, width_of(it.keys));
    }
    for (const auto& [keys, title] : rows) out += keys + std::string(widest + 3 - width_of(keys), ' ') + title + "\n";
    text_tab("Keys", out);
}

// ---------------------------------------------------------------- a tab of text, and the keys' conflicts

SDL_KeyboardEvent press_of(const MapKey& m);  // (applua.cpp)

// A tab of text to read, made again in place when one of that title is
// already open (a report asked for twice is one tab).
void App::text_tab(const std::string& title, const std::string& text) {
    for (const std::unique_ptr<Pane>& p : panes_)
        for (size_t i = 0; i < p->docs.size(); ++i)
            if (p->docs[i]->read_only && p->docs[i]->title == title && p->docs[i]->ed.path.empty()) {
                Doc& d = *p->docs[i];
                d.ed.open_bytes({}, text);
                d.ed.mark_saved();
                focus_pane(p.get());
                tab_show(i);
                dirty_ = true;
                return;
            }
    Doc* d = add_doc(pane_->tab + 1);
    d->title = title;
    d->read_only = d->report = d->no_numbers = true;  // (a report: read as one)
    d->ed.open_bytes({}, text);
    d->ed.mark_saved();
    tab_show(pane_->tab + 1);
}

namespace {

std::string modes_text(u8 modes) {
    std::string out;
    for (const auto& [bit, letter] : {std::pair{Keymaps::kNormal, 'n'}, {Keymaps::kInsert, 'i'}, {Keymaps::kVisual, 'v'}, {Keymaps::kPending, 'o'}, {Keymaps::kCommand, 'c'}})
        if (modes & bit) out += letter;
    return out;
}

std::string who(const std::string& owner) { return ScriptUi::is_setup(owner) ? ScriptUi::owner_said(owner) : owner.empty() ? std::string("init.lua") : "plugin " + owner; }

std::string where(const Keymaps::Map& m) {
    std::string w = m.context.empty() ? modes_text(m.modes) : "in " + m.context;
    if (m.buf) w += ", one buffer's";
    return w;
}

std::string what(const Keymaps::Map& m) {
    if (m.fn >= 0) return m.desc.empty() ? std::string("a function") : m.desc;
    return m.keys + (m.desc.empty() ? "" : "  (" + m.desc + ")");
}

}  // namespace

// Every binding that shadows another, by kind: the mappings (init.lua's,
// the plugins', a project's) against one another, against blit's commands
// and Vim's own keys, and the \ menu's keys. Each section's, those with none left out.
// scripts: only what the scripts made (the rest has no line of theirs).
std::vector<std::pair<const char*, std::vector<KeyConflict>>> App::key_conflicts(bool scripts) {
    std::vector<std::pair<const char*, std::vector<KeyConflict>>> out;
    auto section = [&](const char* title, std::vector<KeyConflict> body) {
        if (!body.empty()) out.emplace_back(title, std::move(body));
    };
    auto lines_of = [](const std::string& all) {  // (blit's own, a line each)
        std::vector<KeyConflict> body;
        for (size_t at = 0; at < all.size();) {
            const size_t nl = std::min(all.find('\n', at), all.size());
            if (const std::string_view line = str_trim(std::string_view(all).substr(at, nl - at)); !line.empty()) body.push_back({{}, std::string(line), {}, false, {}, {}});
            at = nl + 1;
        }
        return body;
    };
    std::vector<Keymaps::Map> maps;
    std::vector<Keymaps::Replaced> replaced;
    if (script_) maps = script_->maps.all(), replaced = script_->maps.replaced();
    // What the scripts named: commands that are none, chords that are none or
    // never come, the same one given twice (commandcheck.hpp).
    {
        const CommandNames names = command_names(true);
        std::vector<CommandAsk> asks;
        if (script_) asks = script_->command_asks;
        for (CommandAsk& a : asks)
            if (a.how == "blit.keys" && a.error.empty() && command_id(a.title) == ~0u && std::ranges::find(names.titles, a.title) != names.titles.end())
                a.error = "it is a plugin's command, and blit.keys gives keys to blit's own: map one to it with blit.map";
        CommandFindings f = command_asks_check(asks, names, kMac, [this](const std::string& chord) { return chord_shadowed(chord); });
        auto from = [](const Keymaps::Map& m) { return (m.where.empty() ? who(m.owner) : m.owner.empty() ? m.where : m.where + " (" + who(m.owner) + ")") + ": "; };
        for (const Keymaps::Map& m : maps) {
            if (const std::string never = chord_never(key_notation(m.lhs), kMac); !never.empty()) f.chords.push_back({from(m), "blit.map " + key_notation(m.lhs) + " never comes: " + never, m.where, false, {}, {}});
            // (":Name<CR>" in what it types, a name with a capital: a script's command, or one of blit's own.)
            size_t at = m.fn >= 0 ? std::string::npos : m.keys.starts_with(":") ? 1 : m.keys.starts_with("<cmd>") || m.keys.starts_with("<Cmd>") ? 5 : std::string::npos;
            if (at == std::string::npos) continue;
            size_t end = at;
            while (end < m.keys.size() && std::isalnum(static_cast<unsigned char>(m.keys[end]))) ++end;
            const std::string name = m.keys.substr(at, end - at);
            if (name.empty() || !std::isupper(static_cast<unsigned char>(name[0])) || (vim_->has_user_command && vim_->has_user_command(name))) continue;
            std::vector<std::string> have;
            for (const ScriptUi::Command& c : script_->commands) have.push_back(c.name);
            const std::string near = command_nearest(name, have);
            f.names.push_back({from(m), "blit.map " + key_notation(m.lhs) + " types :" + name + ", and there is no such command" + (near.empty() ? std::string() : " (the nearest: :" + near + ")"), m.where, false, {}, {}});
        }
        section("Names that are no command, or an old name", std::move(f.names));
        section("Keys that cannot be read, or never come", std::move(f.chords));
        section("A key given to two commands", std::move(f.twice));
        section("Keys given to a command that something else has first", std::move(f.shadowed));
        std::vector<KeyConflict> body;
        std::map<std::string, std::string> whose;
        if (commands_)
            for (const Commands::Command& c : commands_->all) whose.emplace(c.title, "blit's own");
        if (script_)
            for (const ScriptUi::Command& c : script_->commands)
                if (!c.title.empty())
                    if (const auto [it, fresh] = whose.emplace(c.title, who(c.owner) + "'s"); !fresh)
                        body.push_back({{}, "\"" + c.title + "\" is " + who(c.owner) + "'s and " + it->second, {}, false, {}, {}});
        section("Commands with the same title", std::move(body));
    }
    // Mappings of the same keys made over one another (the later one is the one left).
    {
        std::vector<KeyConflict> body;
        for (const Keymaps::Replaced& r : replaced) {
            const std::string keys = key_notation(r.lhs);
            KeyConflict c;
            c.text = keys + " (" + (r.context.empty() ? modes_text(r.modes) : "in " + r.context) + ")  " +
                     (r.now == r.was ? r.now_where + " over " + r.was_where : who(r.now) + " over " + who(r.was)) + (r.was_desc.empty() ? "" : " (it was: " + r.was_desc + ")");
            // (At the one that has them now; that one typed in, at the one that lost them.)
            c.where = r.now_where.empty() ? r.was_where : r.now_where;
            if (!r.now_where.empty()) c.other_where = r.was_where, c.other = keys + " was mapped here first";
            body.push_back(std::move(c));
        }
        section("Mappings made over another's", std::move(body));
    }
    // A mapping that is the start of a longer one waits for the next key
    // (keys.timeout_ms) before it runs.
    {
        std::vector<KeyConflict> body;
        for (const Keymaps::Map& a : maps)
            for (const Keymaps::Map& b : maps) {
                if (&a == &b || a.lhs.size() >= b.lhs.size() || a.context != b.context || (a.buf && b.buf && a.buf != b.buf)) continue;
                if (a.context.empty() && !(a.modes & b.modes)) continue;
                if (!std::equal(a.lhs.begin(), a.lhs.end(), b.lhs.begin())) continue;
                char ms[32];
                std::snprintf(ms, sizeof ms, "%g", static_cast<double>(cfg_.key_timeout_ms));
                body.push_back({{}, key_notation(a.lhs) + " (" + where(a) + ", " + who(a.owner) + ") waits " + ms + " ms for " + key_notation(b.lhs) + " (" + who(b.owner) + ")", a.where, false,
                                b.where, key_notation(b.lhs) + " is mapped here"});
            }
        section("Mappings that start longer ones", std::move(body));
    }
    // A mapping's first key that is one of blit's commands: the mapping has it first.
    {
        std::vector<KeyConflict> body;
        for (const Keymaps::Map& m : maps) {
            const MapKey& k = m.lhs.front();
            if (k.kind == MapKey::kChar && !(k.mods & (MapKey::kCtrl | MapKey::kAlt | MapKey::kCmd))) continue;
            const SDL_KeyboardEvent e = press_of(k);
            const std::vector<std::string> cmds = commands_with_key(e);
            if (cmds.empty()) continue;
            std::string names;
            for (const std::string& c : cmds) names += (names.empty() ? "" : ", ") + ("\"" + c + "\"");
            body.push_back({{}, key_notation(m.lhs) + " (" + where(m) + ", " + who(m.owner) + ": " + what(m) + ") over blit's " + chord_text(e.key, e.mod) + ": " + names, m.where, true, {}, {}});
        }
        section("Mappings over blit's commands", std::move(body));
    }
    // Over Vim's own keys (with modes on): a character's command in Normal
    // mode, a Ctrl key Vim has.
    if (cfg_.modal) {
        std::vector<KeyConflict> body;
        for (const Keymaps::Map& m : maps) {
            if (!m.context.empty() || m.lhs.size() != 1) continue;
            const MapKey& k = m.lhs.front();
            for (const auto& [bit, insert] : {std::pair{Keymaps::kNormal, false}, {Keymaps::kInsert, true}}) {
                if (!(m.modes & bit)) continue;
                bool vims = false;
                if (k.kind == MapKey::kChar && k.mods == MapKey::kCtrl) vims = vim_takes_ctrl(static_cast<SDL_Keycode>(k.ch), insert);
                else if (!insert && k.kind == MapKey::kChar && !k.mods && k.ch > ' ' && k.ch < 127 && !std::strchr("\\_", static_cast<char>(k.ch)))
                    vims = true;  // (in Normal mode nearly every character is one of Vim's commands)
                if (vims) body.push_back({{}, key_notation(m.lhs) + " (" + (insert ? "Insert" : "Normal") + " mode, " + who(m.owner) + ": " + what(m) + ") over Vim's own " + key_notation(m.lhs), m.where, true, {}, {}});
            }
        }
        section("Mappings over Vim's keys", std::move(body));
    }
    // The \ menu: the plugins' keys over blit's, and mappings that start with
    // the menu's key (the menu opens first: they never run).
    section("The command menu (\\)", leader().conflicts());
    if (scripts) return out;
    // blit's own: two commands on one chord (one of them runs where the other is not handled).
    section("blit's commands sharing a chord", lines_of(command_clashes()));
    // The desktop's and the input method's keys over blit's (GNOME's workspaces, IBus's emoji).
    section("The desktop's keys (blit never sees these)", lines_of(desktop().key_clashes()));
    return out;
}

// The report, as "Show the key conflicts" shows it.
std::string App::keys_conflict_text(const std::vector<std::pair<const char*, std::vector<KeyConflict>>>& found) {
    std::string out = "Key conflicts: what each binding below takes from another. (The one named first wins.)\n";
    for (const auto& [title, body] : found) {
        out += "\n" + std::string(title) + "\n";
        for (const KeyConflict& c : body) out += "  " + c.line() + "\n";
    }
    if (found.empty()) out += "\nNo binding shadows another.\n";
    out += "\nTo give a command other keys, or none: blit.keys[\"Show Build\"] = \"<C-S-y>\" (or false) in init.lua.\n";
    out += "\nContexts: blit.map(mode, keys, what, { context = \"terminal\" }) maps keys only where that has the keyboard (see the manual's Keys).\n";
    return out;
}

void App::keys_conflicts() {
    const auto found = key_conflicts(false);
    text_tab("Key conflicts", keys_conflict_text(found));
    keys_listed_ = true;
    keys_problems(found);
}

// The conflicts in Problems too, at the lines that made them, in place of
// those there. Once the report was asked for, those that are as good as
// always meant are among them.
void App::keys_problems(const std::vector<std::pair<const char*, std::vector<KeyConflict>>>& found) {
    std::vector<KeyConflict> all;
    for (const auto& [title, body] : found) all.insert(all.end(), body.begin(), body.end());
    std::vector<BuildProblem> problems = key_problems(all, keys_listed_, [&](const std::string& name) {  // (ScriptUi::chunk_name, back again)
        if (name.starts_with('/') || name.starts_with('~')) return from_tilde(name);
        if (script_)
            for (const std::string* dir : {&script_->config_dir, &script_->data_dir})
                if (!dir->empty() && fs_kind(*dir + "/" + name) == 1) return full_path(*dir + "/" + name);
        return std::string();
    });
    if (problems.empty() && !keys_set_) return;
    if (keys_set_) build_forget(keys_set_);
    else keys_set_ = next_doc_id_++;
    builds().build_crashes(keys_set_, "Key conflicts", std::move(problems));
}

// init.lua or a plugin's file was saved here, and run again.
void App::keys_changed() {
    if (!script_ || script_->init_failed) return;  // (what it makes now is not what the file says)
    if (!commands_) commands_create();
    keys_problems(key_conflicts(true));
}

BLIT_COMMANDS(Core, 100) {
    cmds.sent("New file", {key(SDLK_N, kP), key(SDLK_T, kP)});
    cmds.sent("Open a file\xE2\x80\xA6", also({key(SDLK_O, kP)}, {key(SDLK_O, kA)}));
    cmds.sent("Save", {key(SDLK_S, kP)});
    cmds.sent("Close the tab", also({key(SDLK_W, kP)}, {key(SDLK_F4, kP)}));
    cmds.sent("Quit", {key(SDLK_Q, kP)});
    cmds.own("Command search", {key(SDLK_P, kP | kS)}, [this] { palette_open(); });
    cmds.push({"Command search: find by keys", {key(SDLK_K, kA)}, false, [this] { palette_keys(); }});  // (its key is the box's own)
    cmds.sent("Undo", {key(SDLK_Z, kP)});
    cmds.sent("Redo", {key(SDLK_Z, kP | kS), key(SDLK_Y, kP)});
    cmds.sent("Cut", also({key(SDLK_X, kP)}, {key(SDLK_X, kP | kS)}));
    cmds.sent("Copy", also({key(SDLK_C, kP)}, {key(SDLK_C, kP | kS)}));
    cmds.sent("Paste", also({key(SDLK_V, kP)}, {key(SDLK_V, kP | kS)}));
    cmds.sent("Select all", also({key(SDLK_A, kP)}, {key(SDLK_A, kP | kS)}));
}

BLIT_COMMANDS(Help, 1900) {
    // blit's own help: its manual, its keys as they are now, what it is.
    cmds.own("Open the manual", {key(SDLK_F1)}, [this] { updates().manual_open({}); });
    cmds.own("Show the keys", {}, [this] { keys_show(); });
    cmds.own("About blit", {}, [this] { updates().about_show(); });
    cmds.own("Show the key conflicts", {}, [this] { keys_conflicts(); });
    cmds.own("Show blit's own state", {}, [this] { diag().state_show(); });
    cmds.own("Show the network log", {}, [this] { diag().net_log_show(); });
    cmds.own("Show the language servers", {}, [this] { diag().servers_show(); });
    cmds.own("Show a language server's log\xE2\x80\xA6", {}, [this] { diag().servers_choose(); });
    cmds.own("Show the files the language servers could not read", {}, [this] { diag().failures_show(); });
    cmds.own("Show the toolchains and PATH", {}, [this] { doctor_tools().toolchains_show(); });
}

BLIT_COMMANDS(CommandMenu, 9900) {
    // The command menu, opened in any mode (Vim's \ opens it in Normal mode too).
    cmds.own("Open the command menu", {key(SDLK_SEMICOLON, kP)}, [this] { leader().toggle(); });
}

}  // namespace blit

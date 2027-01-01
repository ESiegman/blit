// The side panel: a strip down the left of the window with a row of tabs at
// the top and, below it, whatever the chosen tab shows. "Files" is a tree of
// the project folder; "Problems" lists what the language server reports.
//
// The panel is one more grid of cells, drawn like a popup. Its cells are
// rebuilt only when something it shows has changed, and the text view is
// simply told to start further right.
#include <algorithm>
#include <filesystem>
#include <cctype>
#include <climits>
#include <cstdlib>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <set>
#include <unordered_set>
#include <sys/stat.h>

#include <SDL3/SDL.h>

#include "app.hpp"
#include "appcommands.hpp"
#include "apppanel.hpp"
#include "appfind.hpp"
#include "appplugins.hpp"
#include "applsp.hpp"
#include "appkanban.hpp"
#include "appimage.hpp"
#include "appgit.hpp"
#include "appremote.hpp"
#include "appprofile.hpp"
#include "apppdf.hpp"
#include "apptable.hpp"
#include "apptest.hpp"
#include "apppython.hpp"
#include "apparch.hpp"
#include "apprefactorsteps.hpp"
#include "appsecrets.hpp"
#include "appvulns.hpp"
#include "apparchive.hpp"
#include "appbinary.hpp"
#include "archive.hpp"
#include "appbusregs.hpp"
#include "apprefactor.hpp"
#include "appvalidusage.hpp"
#include "builds.hpp"
#include "cmakeproj.hpp"
#include "appbazel.hpp"
#include "bazel.hpp"
#include "paths.hpp"
#include "strutil.hpp"
#include "cxxtext.hpp"
#include "datafile.hpp"
#include "debugger.hpp"
#include "carry.hpp"
#include "problemfilter.hpp"
#include "utf16units.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "lsp.hpp"
#include "remotewatch.hpp"
#include "utf8.hpp"
#include "vfs.hpp"
#include "watch.hpp"
#include "look.hpp"
#include "loosefile.hpp"
#include "paintnote.hpp"
#include "strutil.hpp"
#include "remote.hpp"
#include "scripthooks.hpp"
#include "treehost.hpp"
#include "textbox.hpp"
#include "uipaint.hpp"
#include "tracecpu.hpp"
#include "tree.hpp"
#include "wake.hpp"

namespace blit {

namespace {

// The tabs are the areas' own (BLIT_PANEL, apppanel.hpp), in the order of
// their numbers: Files is the first (its block is at the end of this file).
// A plugin's tab (blit.panel) is numbered one past them all (Side::plugin_tab).
constexpr u32 kTabFiles = 0;
constexpr u32 kHeadRows = 2;  // the tab bar and the line under it that names the project folder
constexpr u64 kAheadNs = 1'000'000'000;  // letters typed ahead in the tree within this of each other make one name

const char* const kMenu[] = {"New file", "New folder", "Rename", "Duplicate", "Move to Trash", "Copy the path", "Copy the path in the project", "Make it the project folder",
                             "Go to the parent folder", "Choose a folder\xE2\x80\xA6", "Refresh", "Extract to\xE2\x80\xA6", "Search in this folder",
                             "Reveal in the file manager", "Open with the system's app", "Browse the files inside"};
// (The tree's own keys, while it has the keyboard: panel_key. New file's is its command's.)
struct MenuKey {
    const char* text = "";
    Chord chord{};
};
const MenuKey kMenuKeys[] = {{}, {"Cmd+Shift+N", {SDLK_N, kP | kS}}, {"F2", {SDLK_F2, 0}}, {"Cmd+D", {SDLK_D, kP}}, kCtrlShared ? MenuKey{"Delete", {SDLK_DELETE, 0}} : MenuKey{"Cmd+Backspace", {SDLK_BACKSPACE, kP}}, {}, {}, {}, {"Cmd+Up", {SDLK_UP, kP}}, {}, {"Cmd+R", {SDLK_R, kP}}, {}, {}, {}, {}, {}};
enum : u32 { kMenuNewFile, kMenuNewFolder, kMenuRename, kMenuDuplicate, kMenuTrash, kMenuCopyPath, kMenuCopyInProject, kMenuSetRoot, kMenuParent, kMenuChoose, kMenuRefresh, kMenuExtract, kMenuSearch, kMenuReveal, kMenuOpenOut, kMenuInside, kMenuCount };

constexpr u32 kNoCell = 0;  // the one cell of a box that is all margin (a line)
constexpr u32 kFieldTone = 1;  // the background of a field typed into (Popup::tones; the Git tab's message)

// A row that is picked: lit as selected while the panel has the keyboard,
// in the quieter tone of the mouse's while it does not.
void light_row(TextBox& box, u32 row, bool focused) {
    if (focused) return box.select_row(row);
    if (row >= box.rows) return;
    for (u32 c = 0; c < box.cols; ++c) box.cells[static_cast<size_t>(row) * box.cols + c] |= kCellHover;
}

// The Problems tab's rows under its first line. With problems from the
// build: each run's (and a file's read) in a group, the first's heading on
// the first line and each other's on a row after a blank one; in a group,
// each file's name and its problems. Then (when the language servers report
// any) a blank row and their heading, and their problems, every file's they
// have reported on (open or not): each file's name and its problems. Under
// a problem that is open, its notes.
struct ProblemRow {
    enum Kind : u8 { kFile, kBuild, kGap, kRun, kWhy, kHead, kLspFile, kDiag, kNote, kMore, kFilter } kind;
    u32 index;    // kFile: its first problem; kBuild: the problem; kRun, kWhy: its group; kLspFile: the file; kDiag: the language servers' problem (counted across files); kNote: its problem (the build's first, then the language servers')
    u32 sub = 0;  // kNote: which of its problem's notes; kMore: the first it leaves out
    // (kFilter: the first row of all while there is a filter: what it is, and how many it hides)
    u32 more = 0;  // kMore: how many notes it stands for (a long chain of "required from", shut)
};

// How the tab lists them: a build problem's long chains of template
// instantiation notes shut (but those open), and the build's and the
// language servers' problems in one list by file, the same problem said
// by both once ("merged").
struct ProblemView {
    const std::unordered_set<u64>* chains = nullptr;  // the problems whose chains are open (problem_key)
    bool merged = false;
    const std::vector<u8>* built = nullptr;  // which of the build's problems the filter shows (null: all, there is no filter)
    bool shows(u32 i) const { return !built || (i < built->size() && (*built)[i]); }
    // How many of a run's problems are shown.
    u32 count(const BuildGroup& g) const {
        if (!built) return g.count;
        u32 n = 0;
        for (u32 i = g.first; i < g.first + g.count; ++i) n += shows(i);
        return n;
    }
};

// A problem the build and a language server both say: on the same line,
// saying much the same (the quotes and the case aside).
bool same_problem(std::string_view a, std::string_view b) {
    auto norm = [](std::string_view x) {
        std::string o;
        for (size_t i = 0; i < x.size() && o.size() < 200; ++i) {
            const unsigned char c = static_cast<unsigned char>(x[i]);
            if (c == 0xE2 && i + 2 < x.size() && static_cast<unsigned char>(x[i + 1]) == 0x80) {  // (‘ ’ “ ”)
                o += '\'';
                i += 2;
            } else if (c == '"' || c == '`') {
                o += '\'';
            } else if (c == '\n') {
                break;
            } else {
                o += static_cast<char>(std::tolower(c));
            }
        }
        return o;
    };
    const std::string x = norm(a), y = norm(b);
    if (x.empty() || y.empty()) return false;
    const std::string& shorter = x.size() < y.size() ? x : y;
    const std::string& longer = x.size() < y.size() ? y : x;
    return longer.find(shorter.substr(0, std::min<size_t>(shorter.size(), 32))) != std::string::npos;
}

size_t count_problems(const std::vector<ProblemFile>& files) {
    size_t n = 0;
    for (const ProblemFile& f : files) n += f.items.size();
    return n;
}

// The language servers' problem i (counted across files), and its file.
const ProblemFile::Item* lsp_problem(const std::vector<ProblemFile>& files, size_t i, const ProblemFile** file) {
    for (const ProblemFile& f : files) {
        if (i < f.items.size()) {
            *file = &f;
            return &f.items[i];
        }
        i -= f.items.size();
    }
    return nullptr;
}

// A problem's note as the tab shows it: a compiler's note, a header of an
// include chain, a frame of a sanitizer's stack. Its place, if it has one
// (line from 1; 0: none), and what it says.
struct ProblemNote {
    const std::string* path = nullptr;
    u32 line = 0, col = 0;
    const std::string* message = nullptr;
    bool utf16 = false;  // (col: as a server that counts UTF-16 units has it)
};

// Problem i's notes (the build's first, then the language servers': their
// related places): how many, and one of them; and the problem's own file.
size_t note_count(const std::vector<BuildProblem>& b, const std::vector<ProblemFile>& files, size_t i) {
    if (i < b.size()) return b[i].notes.size();
    const ProblemFile* file = nullptr;
    const ProblemFile::Item* it = lsp_problem(files, i - b.size(), &file);
    return it ? it->related.size() : 0;
}

ProblemNote note_of(const std::vector<BuildProblem>& b, const std::vector<ProblemFile>& files, size_t i, size_t k) {
    if (i < b.size()) {
        if (k >= b[i].notes.size()) return {};
        const BuildNote& n = b[i].notes[k];
        return {&n.path, n.path.empty() ? 0 : n.line, n.col, &n.message};
    }
    const ProblemFile* file = nullptr;
    const ProblemFile::Item* it = lsp_problem(files, i - b.size(), &file);
    if (!it || k >= it->related.size()) return {};
    const DiagRelated& r = it->related[k];
    return {&r.path, r.path.empty() ? 0 : r.line + 1, r.col + 1, &r.message, r.utf16};
}

const std::string* problem_path(const std::vector<BuildProblem>& b, const std::vector<ProblemFile>& files, size_t i) {
    if (i < b.size()) return &b[i].path;
    const ProblemFile* file = nullptr;
    return lsp_problem(files, i - b.size(), &file) ? &file->path : nullptr;
}

// What a problem is known by while it is open (its notes shown): its file,
// what it says and where (a build's, its line: the same problem the next run).
u64 problem_key(const std::vector<BuildProblem>& b, const std::vector<ProblemFile>& files, size_t i) {
    const std::hash<std::string_view> h;
    if (i < b.size()) return h(b[i].path) * 31 + h(b[i].message) * 7 + b[i].line;
    const ProblemFile* file = nullptr;
    const ProblemFile::Item* it = lsp_problem(files, i - b.size(), &file);
    return it ? ((h(file->path) * 31 + h(it->message) * 7 + it->line) * 31 + it->col) ^ 1 : 0;
}

// (A run that failed with none is a group too: under its heading, why.)
std::vector<ProblemRow> problem_rows(const std::vector<BuildGroup>& groups, const std::vector<BuildProblem>& b, const std::vector<ProblemFile>& files, const std::unordered_set<u64>& open,
                                     ProblemView view = {}) {
    std::vector<ProblemRow> rows;
    if (view.built) rows.push_back({ProblemRow::kFilter, 0});
    auto notes = [&](size_t i) {
        const size_t n = note_count(b, files, i);
        const u64 key = problem_key(b, files, i);
        if (!n || !open.contains(key)) return;
        if (i >= b.size() || (view.chains && view.chains->contains(key))) {
            for (u32 k = 0; k < n; ++k) rows.push_back({ProblemRow::kNote, static_cast<u32>(i), k});
            return;
        }
        // (A run of more than four "required from": its first and its last, the rest in a row that opens them.)
        const std::vector<BuildNote>& ns = b[i].notes;
        for (u32 k = 0; k < n;) {
            u32 e = k;
            while (e < n && instantiation_note(ns[e].message)) ++e;
            if (e - k > 4) {
                rows.push_back({ProblemRow::kNote, static_cast<u32>(i), k});
                rows.push_back({ProblemRow::kMore, static_cast<u32>(i), k + 1, e - k - 2});
                rows.push_back({ProblemRow::kNote, static_cast<u32>(i), e - 1});
                k = e;
            } else if (e > k) {
                for (; k < e; ++k) rows.push_back({ProblemRow::kNote, static_cast<u32>(i), k});
            } else {
                rows.push_back({ProblemRow::kNote, static_cast<u32>(i), k++});
            }
        }
    };
    if (view.merged) {
        // By file (the build's files first, in their order), by line; a
        // language server's problem the build says too, once.
        std::vector<std::string> order;
        std::unordered_map<std::string, std::vector<std::pair<u32, u32>>> by;  // file -> (line, problem)
        std::unordered_map<std::string, u32> lsp_file;
        for (u32 i = 0; i < b.size(); ++i) {
            if (!view.shows(i)) continue;
            auto [it, fresh] = by.try_emplace(b[i].path);
            if (fresh) order.push_back(b[i].path);
            it->second.emplace_back(b[i].line, i);
        }
        u32 n = 0;
        for (u32 f = 0; f < files.size(); ++f)
            for (const ProblemFile::Item& x : files[f].items) {
                const u32 global = static_cast<u32>(b.size()) + n++;
                auto [it, fresh] = by.try_emplace(files[f].path);
                if (fresh) order.push_back(files[f].path);
                lsp_file.try_emplace(files[f].path, f);
                const bool twice = std::ranges::any_of(it->second, [&](const std::pair<u32, u32>& e) {
                    return e.second < b.size() && e.first == x.line + 1 && same_problem(b[e.second].message, x.message);
                });
                if (!twice) it->second.emplace_back(x.line + 1, global);
            }
        for (const std::string& path : order) {
            auto& list = by[path];
            std::ranges::stable_sort(list, [](const auto& p, const auto& q) { return p.first < q.first; });
            if (list.front().second < b.size()) rows.push_back({ProblemRow::kFile, list.front().second});
            else rows.push_back({ProblemRow::kLspFile, lsp_file[path]});
            for (const auto& [line, i] : list) {
                if (i < b.size()) rows.push_back({ProblemRow::kBuild, i});
                else rows.push_back({ProblemRow::kDiag, static_cast<u32>(i - b.size())});
                if (!open.empty()) notes(i);
            }
        }
        return rows;
    }
    for (u32 g = 0; g < groups.size(); ++g) {
        if (g > 0) {
            rows.push_back({ProblemRow::kGap, 0});
            rows.push_back({ProblemRow::kRun, g});
        }
        if (!groups[g].why.empty()) rows.push_back({ProblemRow::kWhy, g});
        u32 last = ~0u;  // (the one before it that is shown)
        for (u32 i = groups[g].first; i < groups[g].first + groups[g].count; ++i) {
            if (!view.shows(i)) continue;
            if (last == ~0u || b[i].group != b[last].group) rows.push_back({ProblemRow::kFile, i});
            rows.push_back({ProblemRow::kBuild, i});
            last = i;
            if (!open.empty()) notes(i);
        }
    }
    if (!groups.empty() && count_problems(files)) {
        rows.push_back({ProblemRow::kGap, 0});
        rows.push_back({ProblemRow::kHead, 0});
    }
    u32 n = 0;
    for (u32 f = 0; f < files.size(); ++f) {
        if (files[f].items.empty()) continue;
        rows.push_back({ProblemRow::kLspFile, f});
        for (size_t i = 0; i < files[f].items.size(); ++i) {
            rows.push_back({ProblemRow::kDiag, n++});
            if (!open.empty()) notes(b.size() + n - 1);
        }
    }
    return rows;
}

// A note's place as its row starts with it: the line (and column), after
// the file's name where that is not its problem's file; "" for none.
std::string note_place(const ProblemNote& n, const std::string* problem) {
    if (!n.line) return {};
    std::string out;
    if (!problem || *n.path != *problem) out = n.path->substr(n.path->rfind('/') + 1) + ":";
    out += std::to_string(n.line);
    if (n.col) out += ":" + std::to_string(n.col);
    return out;
}

// A tab whose text a language server could have (not a terminal, a
// profile, a preview, a picture or a PDF).
bool server_text_doc(const Doc& d) { return !d.read_only && !d.app && d.has_own_text(); }

// The row of a problem (numbered the build's first, then the language
// server's), or of one of its notes (note >= 0); 0, a file's or the
// filter's row, if it is not listed.
u32 row_of_problem(const std::vector<ProblemRow>& rows, u32 problem, size_t builds, i32 note = -1) {
    for (u32 r = 0; r < rows.size(); ++r) {
        if (note >= 0) {
            if (rows[r].kind == ProblemRow::kNote && rows[r].index == problem && rows[r].sub == static_cast<u32>(note)) return r;
            if (rows[r].kind == ProblemRow::kMore && rows[r].index == problem && static_cast<u32>(note) >= rows[r].sub && static_cast<u32>(note) < rows[r].sub + rows[r].more) return r;
        } else if ((rows[r].kind == ProblemRow::kBuild && rows[r].index == problem) || (rows[r].kind == ProblemRow::kDiag && rows[r].index + builds == problem)) {
            return r;
        }
    }
    return 0;
}

// A group's heading as the tests have it: its title, how many, and how its
// run goes ("make 3 · failed (exit 2)"; one with none, not how many).
std::string group_words(const BuildGroup& g, u32 count) {
    return g.title + (count ? " " + std::to_string(count) : "") + (g.state.empty() ? "" : " \xC2\xB7 " + g.state);
}

// What said a build problem, as the merged list tags it: its run's name ("build", "clang-tidy").
std::string build_tag(const std::vector<BuildGroup>& groups, u32 i) {
    for (const BuildGroup& g : groups)
        if (i >= g.first && i < g.first + g.count) {
            std::string t = g.title.substr(0, 24);
            return t.empty() ? std::string("build") : t;
        }
    return "build";
}

// What the tree says in place of its rows when there are none: not read
// yet, read and empty, or (another machine's, with no connection) why not.
std::string tree_word(const FileTree& tree) {
    if (!tree.listed()) return "Listing\xE2\x80\xA6";
    return tree.unread().empty() ? "This folder is empty" : tree.unread();
}

}  // namespace

struct App::Side {
    bool open = false, focus = false;
    int cols = 32;       // width, in cells
    u32 tab = kTabFiles;
    // The areas' tabs (BLIT_PANEL), in the bar's order: a tab's number is its
    // place here. A plugin's tab is numbered one past them (which one is
    // App::panel_script_id_).
    std::vector<PanelTab> tabs;
    u32 plugin_tab() const { return static_cast<u32>(tabs.size()); }
    PanelTab* shown() { return tab < tabs.size() ? &tabs[tab] : nullptr; }
    void was_shown() {
        if (PanelTab* t = shown(); t && t->shown) t->shown();
    }
    // A name being typed (for a new file or folder, or a rename): text typed goes to it.
    bool name_typed(std::string_view text);
    int tab_scroll = 0;  // cells the tab bar is scrolled left by
    int tabs_width = 0;  // cells all the tab labels take
    // Where each tab's label starts and how wide it is, as last drawn (cells,
    // before the scroll); and the tab and width the bar was last scrolled
    // for, so that the tab shown is brought into view when either changes.
    std::vector<int> tab_x, tab_w;  // (the built-in tabs, then the plugins')
    u32 tab_seen = ~0u, tab_cols = 0;
    bool g_pending = false;  // a g was pressed: another goes to the top of the list

    FileTree tree;
    bool rooted = false;   // a working directory has been chosen
    std::string selected;  // path of the selected row; paths, not nodes: nodes come and go
    std::string next_selected;  // the row selected once what is on its way to another machine's Trash is in it
    std::vector<std::string> open_down;  // files whose folders are opened as they are read (the working set narrowed to)
    std::vector<std::string> chosen;  // more than one chosen (Cmd+click, Shift+click): their paths, the selected one among them
    u32 top = 0;           // first row shown
    u32 body_rows = 0;     // rows the last layout had room for

    // Typing a name, for a new file or folder or a rename.
    enum Input : u8 { kNoInput, kNewFile, kNewFolder, kRename } input = kNoInput;
    static constexpr size_t kNameMost = 255;
    std::string input_text;
    std::string input_at;  // the folder the new thing goes in, or the path being renamed
    // Where typing goes in it (bytes), and what of it is selected: [from,
    // caret) or [caret, from). A rename starts with the name selected, not
    // its extension, as Finder has it.
    size_t input_caret = 0, input_from = 0;
    void input_put(std::string_view text) {
        const size_t a = std::min(input_caret, input_from), b = std::max(input_caret, input_from);
        input_text.replace(a, b - a, text);
        input_caret = input_from = a + text.size();
    }

    // What the menu a right click opens is for (the menu itself: context_open, appplugin.cpp).
    std::string menu_target;

    u32 problem = 0, problem_top = 0;  // the problem picked (the build's first, then the language server's), the first row shown
    i32 problem_note = -1;             // and which of its notes (-1: the problem's own row)
    bool problem_show = false;         // the one picked is brought into view at the next drawing
    std::unordered_set<u64> problem_open;  // the problems whose notes are shown (problem_key)
    std::unordered_set<u64> problem_chain_open;  // and those whose long chains of "required from" are shown whole
    bool problems_merged = false;          // the build's and the language servers' problems in one list, by file
    // What the tab and F8 leave out, and what is left by it, made again
    // when it, the problems or the file in front change (problem_files).
    ProblemFilter problem_filter;
    struct Filtered {
        ProblemFilter by;  // (none on: nothing here is used)
        u64 lsp_gen = 0, build_gen = 0, front = 0;
        std::string front_path;
        size_t builds = 0, hidden = 0;
        std::vector<u8> built;           // the build's problems: which are shown
        std::vector<ProblemFile> files;  // the language servers' that are
    } filtered;
    u64 text_front = 0;           // the file in front, or the last one that was (a terminal in front leaves it so): its tab,
    std::string text_front_path;  // and its full path
    ProblemView problem_view() const { return {&problem_chain_open, problems_merged, filtered.by.on() ? &filtered.built : nullptr}; }

    bool resizing = false;
    int chosen_w = 0;  // how wide the window was when the panel's width was dragged to what it is (0: the session's or the settings')
    int hover_row = -1, hover_tab = -1;  // the row and the tab (of the panel's own) the mouse is over

    // The cells as last drawn, and what they were drawn from.
    TextBox box;
    // In the studio frame, names drawn in the UI typeface over the cells
    // (left empty): a row, a column, how many columns it may take.
    struct Label {
        u32 row = 0, col = 0, most = 0;
        std::string text;
        Ink in;
        int icon = -1;  // (UiIcon) an icon in place of text, in the palette's `in.ink`
    };
    std::vector<Label> labels;
    float tones[8][4] = {};  // Popup::tones: [kFieldTone] the fields'
    float values[32][4] = {};  // Popup::palette for a tab that shows values (PanelTab::palette: the Debug tab's): the theme's, and its values' inks
    u64 drawn_script = 0;  // (the plugins' panels' generation: their tabs, and the rows of the one shown)
    u64 state = 1, drawn_state = 0, drawn_tree = ~0ull;
    std::string drawn_made;  // (the program the build made, which a tab may offer: PanelTab::program)
    u32 drawn_font = ~0u, drawn_rows = 0, drawn_cols = 0;
    std::string drawn_file;
    // The open file's full path, worked out when the file changes rather
    // than every frame (asking for the current directory is a system call).
    std::string file_as_given = "\x01", file_full;
    void touch() { ++state; }

    // Type-ahead in the tree: the letters typed lately, when the last one
    // was, and whether the text a key brings is not to be taken as one (j,
    // k and g moved instead).
    std::string ahead;
    u64 ahead_ns = 0;
    bool ahead_drop = false;
    // The file in front shown in the tree: the file its folders are being
    // opened down to (as each is read).
    std::string reveal;
    // "Rename the file…" from the text: the file whose name is typed once
    // its row is on show, and the panel as it was, to go back to.
    std::string rename_at;
    struct Back {
        bool open = false;
        u32 tab = 0;
        std::string script;  // (a plugin's tab: its id)
    };
    std::optional<Back> back;
    // What the tree marks, by path (the tree's): a file's git letter and
    // problems, and a folder's dot, in the ink of what matters most under
    // it (rank: 1 added, 2 changed or removed, 3 a warning, 4 a conflict, 5
    // an error); and the paths .gitignore leaves out (a folder, all of it),
    // dimmed. Made again when git, the problems or the folder change.
    struct Mark {
        char git = 0;
        u32 git_ink = 0;
        u32 errors = 0, warnings = 0;
        u32 dot_ink = 0;
        int rank = 0;
    };
    std::unordered_map<std::string, Mark> marks;
    std::unordered_set<std::string> ignored;
    u64 marks_git = ~0ull, marks_diag = ~0ull, marks_bprob = ~0ull, marks_script = ~0ull;
    std::string marks_root = "\x01";
};

bool App::Side::name_typed(std::string_view text) {
    if (input == kNoInput || input_text.size() >= kNameMost) return false;
    input_put(text);
    touch();
    return true;
}

// The panel, and its tabs: each area's (BLIT_PANEL), in the order of their numbers.
void App::panel_create() {
    side_ = std::make_shared<Side>();
    for (const PanelArea& area : PanelArea::sorted()) {
        PanelTab& tab = side_->tabs.emplace_back();
        tab.name = area.name;
        area.add(*this, tab);
    }
    side_->tree.set_notify([] {  // on the tree's reader thread: wake the event loop
        post_wake(Wake::kTree);
    });
}

// ---------------------------------------------------------------- state

// The panel's width in pixels; 0 while it is closed.
int App::panel_px() const {
    const Side& s = *side_;
    if (!s.open || !font_ || focus_mode_ || !chrome_here()) return 0;
    const int cw = font_->cell_w();
    const int room = px_w_ - strip_px() - rstrip_px();  // (the window inside the frame's strips)
    int most = room - 8 * cw;
    // A width not dragged to in a window this wide takes half of it at most
    // (two fifths, if it is wider than the settings', a session's from a
    // wider window), and never less than 20 columns: the editor keeps the
    // most of a narrow window.
    if (!s.chosen_w || px_w_ < s.chosen_w)
        most = std::min(most, std::max(room * (s.cols > cfg_.panel_width ? 2 : 1) / (s.cols > cfg_.panel_width ? 5 : 2), 20 * cw + 2 * look().edge));
    return std::min(s.cols * cw + 2 * look().edge, std::max(0, most));
}

// The settings decide the width, and at startup whether the panel shows;
// after that Cmd+B does.
void App::panel_apply_config(bool at_start) {
    Side& s = *side_;
    if (s.cols != std::clamp(cfg_.panel_width, 12, 200)) {
        s.cols = std::clamp(cfg_.panel_width, 12, 200);
        s.touch();
        pane_->cache_rev = ~0ull;
        dirty_ = true;
    }
    if (at_start && cfg_.panel_open && !s.open) {
        const OpenScope why(*this, OpenBy::kStart, {}, "blit.opt.panel.open = false");
        panel_toggle();
    }
}

std::string App::panel_selected() const { return side_ ? side_->selected : std::string(); }

// Reads the open folders again: files may have come and gone.
void App::panel_refresh() {
    if (side_->open && side_->rooted) side_->tree.refresh();
}

// The folder a file tree starts from when none was chosen: the project the
// open file belongs to, else the file's own folder, else where blit was
// started. A project is the nearest folder above the file under version
// control, or failing that the nearest one with a build file in it. The
// home folder is never taken for a project (some people keep theirs under
// version control), nor anything above it.
std::string App::default_workdir() const {
    const std::string home = home_dir();
    if (pane_ && pane_->doc && !pane_->doc->file().empty()) {  // (none while a split is being made: a terminal dock opening)
        const std::string dir = parent_of(full_path(pane_->doc->file()));
        if (is_remote(dir)) return dir;  // (another machine's: its own folder, without a round trip for each one above it)
        // (Asked every frame while no folder is open: the folders above are
        // looked at again for the same file once two seconds have passed.)
        const u64 now = now_ns();
        if (dir == workdir_for_ && now - workdir_ns_ < 2'000'000'000ull) return workdir_found_;
        workdir_for_ = dir;
        workdir_ns_ = now;
        workdir_found_ = [&] {
        static const char* const build_files[] = {"CMakeLists.txt", "meson.build", "Makefile", "configure.ac", "pyproject.toml", "setup.py"};
        std::string by_build_file;
        std::string at = dir;
        for (int up = 0; up < 40 && at.size() > 1 && at != home; ++up) {
            SDL_PathInfo info;
            for (const char* vc : {"/.git", "/.jj", "/.hg", "/.svn"})
                if (SDL_GetPathInfo((at + vc).c_str(), &info)) return at;
            if (by_build_file.empty())
                for (const char* f : build_files)
                    if (SDL_GetPathInfo((at + "/" + f).c_str(), &info)) by_build_file = at;
            at = parent_of(at);
        }
        return by_build_file.empty() ? dir : by_build_file;
        }();
        return workdir_found_;
    }
    char* cwd = SDL_GetCurrentDirectory();
    std::string out = cwd ? cwd : "";
    SDL_free(cwd);
    while (out.size() > 1 && out.back() == '/') out.pop_back();
    if (out.empty() || out == "/") out = home;
    return out;
}

void App::panel_set_workdir(const std::string& path) {
    Side& s = *side_;
    if (path.empty()) return;
    if (tree_address(path)) return browse_tree(path);  // (nothing is worked in there: beside the project)
    workspace_follow(path);  // (its workspace: settings of its own, its perspectives; appworkspaces.cpp)
    if (script_) script_dir(path);  // (DirChanged, at the next tick)
    s.tree.set_root(path);
    s.rooted = true;
    lsp_pending_ = true;  // (a Verilog project's file list there, for its servers: lsp_reconcile)
    s.selected.clear();
    s.top = 0;
    s.input = Side::kNoInput;
    s.touch();
    dirty_ = true;
    if (pane_ && pane_->doc && !pane_->doc->ed.path.empty()) bus_regs().agree_file(pane_->doc->ed.path, false);  // (a source open before its project was)
}

// (Distraction-free and presentation modes draw no panel: asked for, it
// brings back what they hide, and is shown, open as it was or opened.)
void App::panel_toggle() {
    Side& s = *side_;
    if (focus_mode_ != kFocusNone) {
        focus_toggle(focus_mode_);
        if (s.open) return;
    }
    s.open = !s.open;
    if (s.open && !s.rooted) panel_set_workdir(default_workdir());
    if (!s.open) s.focus = false, plugins().context_close("tree");
    s.touch();
    pane_->cache_rev = ~0ull;
    scroll_to_cursor();  // the text area changed width
    dirty_ = true;
}

void App::panel_focus(bool on) {
    Side& s = *side_;
    if (on && (!s.open || focus_mode_ != kFocusNone)) panel_toggle();
    if (s.focus == on) return;
    s.focus = on;
    if (!on) s.input = Side::kNoInput, s.back.reset(), s.rename_at.clear(), plugins().context_close("tree");
    if (on) lsp().lsp_close(LspFeature::kPopAll);
    s.touch();
    dirty_ = true;
}

// Shift+F10 is the menu of what is picked, not the debugger's step back, and
// in the file tree Cmd+D copies it (unless init.lua gave that key to something).
bool App::panel_owns_key(const SDL_KeyboardEvent& k) const {
    if (!panel_has_keyboard()) return false;
    const bool files = side_->tab == kTabFiles;
    if (k.key == SDLK_F10 && (k.mod & SDL_KMOD_SHIFT)) return files || static_cast<int>(side_->tab) == panel_tab_numbered("Problems");
    return files && k.key == SDLK_D && (k.mod & kPrimaryMod) && !(k.mod & (SDL_KMOD_SHIFT | SDL_KMOD_ALT)) && !command_key_moved({SDLK_D, kP});
}

bool App::panel_has_keyboard() const { return side_->open && side_->focus; }
u32 App::panel_tab() const { return side_->tab <= side_->plugin_tab() ? side_->tab : kTabFiles; }

std::string App::panel_tab_name(u32 tab) const { return tab < side_->tabs.size() ? side_->tabs[tab].name : std::string(); }

int App::panel_tab_numbered(std::string_view name, bool lower) const {
    for (size_t i = 0; i < side_->tabs.size(); ++i) {
        std::string n = side_->tabs[i].name;
        if (lower) std::ranges::transform(n, n.begin(), [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
        if (n == name) return static_cast<int>(i);
    }
    return -1;
}

// A tab shown, by its name, with the keyboard (an area's panel_show_*).
void App::panel_show_named(std::string_view name) {
    Side& s = *side_;
    const int t = panel_tab_numbered(name);
    if (t < 0) return;
    if (!panel_tab_here(static_cast<u32>(t)))
        return notify(opt_.notes ? "The Notes window has no " + std::string(name) + " tab: a code window has it" : "The " + std::string(name) + " tab is the Notes window's", 1);
    s.tab = static_cast<u32>(t);
    panel_focus(true);
    s.was_shown();
    s.touch();
    dirty_ = true;
}
bool App::panel_is_open() const { return side_ && side_->open; }

// A file or folder shown in the Files tab (the disk use's r): the tab
// shown, then each folder down to it opened as it is read (panel_reveal).
void App::panel_reveal_path(const std::string& path) {
    if (!side_) return;
    panel_show_named(panel_tab_name(kTabFiles));
    side_->reveal = path;
    panel_reveal();
}

// (The Notes window: Files, Problems, Git, Bookmarks and Notes, not the tabs of building,
// debugging and boards; and the notes' own, which a code window has not.)
bool App::panel_tab_here(u32 tab) const {
    if (tab >= side_->plugin_tab()) return true;
    const std::string& name = side_->tabs[tab].name;
    if (name == "Links" || name == "Tags" || name == "Tasks") return opt_.notes;
    return !opt_.notes || name == "Files" || name == "Problems" || name == "Git" || name == "Bookmarks" || name == "Notes";
}

// Every tab, in the bar's order: the built-in ones, then the plugins' (their ids).
std::vector<std::pair<u32, std::string>> App::panel_tab_list() const {
    std::vector<std::pair<u32, std::string>> out;
    for (u32 t = 0; t < side_->plugin_tab(); ++t)
        if (panel_tab_here(t)) out.emplace_back(t, std::string());
    for (u32 i = 0, n = plugins().script_panel_count(false); i < n; ++i) out.emplace_back(side_->plugin_tab(), plugins().script_panel_id(false, i));
    return out;
}

// A plugin's tab: shown (the panel opened if it was not), with the keyboard if asked.
void App::panel_open_script(const std::string& id, bool focus) {
    Side& s = *side_;
    if (!s.open) panel_toggle();
    s.tab = s.plugin_tab();
    panel_script_id_ = id;
    if (focus) panel_focus(true);
    s.touch();
    dirty_ = true;
}

// A plugin's tab, if it is the one shown, gives way to Files (and with `hide` the panel shuts).
void App::panel_close_script(const std::string& id, bool hide) {
    Side& s = *side_;
    if (s.tab != s.plugin_tab() || panel_script_id_ != id) return;
    s.tab = kTabFiles;
    panel_script_id_.clear();
    if (hide && s.open) panel_toggle();
    s.touch();
    dirty_ = true;
}

bool App::panel_script_showing(const std::string& id) const { return side_->open && side_->tab == side_->plugin_tab() && panel_script_id_ == id; }

// The working directory: the folder the Files tab shows. There is none
// until the panel has been opened or a folder chosen.
const std::string* App::panel_root() const { return side_->rooted ? &side_->tree.root() : nullptr; }
std::vector<std::string> App::panel_extras() const { return side_->tree.extras(); }
bool App::panel_has_extras() const { return !side_->tree.extras().empty(); }
std::string App::panel_extras_top(const std::string& path) const { return side_->rooted ? side_->tree.top_of(path) : std::string(); }
std::string App::front_folder() const {
    const std::string* root = panel_root();
    if (!root) return {};
    if (side_->tree.extras().empty()) return *root;
    if (pane_ && pane_->doc) {
        const Doc& d = *pane_->doc;
        if (!d.file().empty() && (d.title.empty() || !d.page_of.empty())) {
            const std::string full = full_path(d.file());
            if (!front_file_.empty() && full == front_file_ && !front_top_.empty() && side_->tree.top_of(front_top_) == front_top_) return front_top_;
            front_file_ = full;
            // (Not a commit's or an image's: git, the build and the servers stay the project's.)
            if (std::string top = side_->tree.top_of(full); !top.empty() && !tree_address(top)) front_top_ = std::move(top);
        }
    }
    if (front_top_.empty() || side_->tree.top_of(front_top_) != front_top_) front_top_ = *root;
    return front_top_;
}
void App::panel_extras_set(const std::vector<std::string>& paths) {
    Side& s = *side_;
    if (!s.rooted && !paths.empty()) panel_set_workdir(default_workdir());
    s.tree.set_extras(paths);
    s.touch();
    dirty_ = true;
}

void App::browse_tree(const std::string& address) {
    if (!side_->rooted) panel_set_workdir(default_workdir());
    remote().browse(full_path(address));
}

// The panel open at a tab (a click on the tool strip): the keyboard stays where it is.
void App::panel_show_tab(u32 tab) {
    Side& s = *side_;
    if (tab >= s.plugin_tab() || !panel_tab_here(tab)) return;
    if (!s.open) panel_toggle();
    s.tab = tab;
    panel_script_id_.clear();
    s.was_shown();
    s.touch();
    dirty_ = true;
}

// Shows the Problems tab and gives it the keyboard.
void App::panel_show_problems() { panel_show_named("Problems"); }

// The Problems tab's row for a problem gone to (by F8, or from the tab):
// picked, and brought into view.
void App::panel_problem_seen(size_t i) {
    Side& s = *side_;
    s.problem = static_cast<u32>(i);
    s.problem_note = -1;
    s.problem_show = true;
    s.touch();
    dirty_ = true;
}

size_t App::panel_problem() const { return side_->problem; }

// F8 (Shift+F8, back): the next of the build's problems, across files;
// with none, the next of the language servers', from the cursor on, across
// files (in the order the Problems tab has them), round the ends.
void App::problem_step(int by) {
    const std::vector<ProblemFile>& files = problem_files();
    const ProblemView view = side_->problem_view();
    if (builds().build_step(by, view.built ? [view](size_t i) { return view.shows(static_cast<u32>(i)); } : std::function<bool(size_t)>())) return;
    const size_t n = count_problems(files);
    if (n == 0) {
        if (view.built && side_->filtered.hidden) notify("No problems shown: " + std::to_string(side_->filtered.hidden) + " hidden (" + side_->filtered.by.said() + ")");
        else if (const std::string failed = builds().build_failure(); !failed.empty()) notify(failed, 1);
        else notify("No problems");
        return;
    }
    // Where the cursor is, among them: the file in front's place in the
    // list, and the line and byte in it.
    const Doc& doc = *pane_->doc;
    const Buffer& buf = doc.ed.buf;
    const u64 cur = doc.ed.cursor(), cur_line = buf.line_of(cur), cur_col = cur - buf.line_start(cur_line);
    const std::string here = doc.ed.path.empty() || is_remote(doc.ed.path) ? doc.ed.path : full_path(doc.ed.path);
    size_t pick = n, at = 0, before = 0;  // (before: how many are in the files before this one, by name, as they are listed)
    bool found_file = false;
    for (size_t f = 0; f < files.size() && pick == n; ++f) {
        const ProblemFile& pf = files[f];
        const bool this_one = pf.key == doc.id || (!pf.key && pf.path == here);
        if (this_one) {
            found_file = true;
            if (by > 0) {
                for (size_t i = 0; i < pf.items.size() && pick == n; ++i)
                    if (pf.items[i].line > cur_line || (pf.items[i].line == cur_line && pf.items[i].col > cur_col)) pick = at + i;
                if (pick == n) pick = (at + pf.items.size()) % n;  // (the next file's first)
            } else {
                for (size_t i = pf.items.size(); i-- > 0 && pick == n;)
                    if (pf.items[i].line < cur_line || (pf.items[i].line == cur_line && pf.items[i].col < cur_col)) pick = at + i;
                if (pick == n) pick = (at + n - 1) % n;  // (the file before's last)
            }
        }
        at += pf.items.size();
        if (pf.path < here) before = at;
    }
    if (!found_file) pick = (by > 0 ? before : before + n - 1) % n;  // (a file with none: the next file's first, the file before's last)
    const ProblemFile* file = nullptr;
    const ProblemFile::Item* it = lsp_problem(files, pick, &file);
    const std::string say = it ? it->message.substr(0, it->message.find('\n')) : std::string();  // (the list may be made again as the file comes to the front)
    lsp_go_problem(pick);
    panel_problem_seen(builds().build_problems().size() + pick);
    if (it) notify("Problem " + std::to_string(pick + 1) + " of " + std::to_string(n) + ": " + say);
}

// The language servers' problem i, counted across files: its file comes to
// the front (opened, if it is not), at its line.
void App::lsp_go_problem(size_t i) {
    const std::vector<ProblemFile>& files = problem_files();
    const ProblemFile* file = nullptr;
    const ProblemFile::Item* it = lsp_problem(files, i, &file);
    if (!it) return;
    const std::string path = file->path;
    const u64 key = file->key;
    const u32 line = it->line, col = it->col;
    const bool utf16 = it->utf16;
    Pane* where = nullptr;
    size_t at = 0;
    if (key && find_doc(key, &where, &at)) {
        if (pane_->doc->id != key) {
            lsp().remember_place();
            focus_pane(where);
            tab_show(at);
        }
        show_place(line, col);
    } else {
        lsp().lsp_go_place(path, line, col, utf16);
    }
}

// (Tests.) The Run button's words, and the Problems tab's rows as text: a
// file's name, its problems ("E 3 message"), the one picked marked ">";
// one with notes marked "▸" (or "▾", open, with its notes after it: "
// b.cpp:2:6 declared here").
std::string App::problems_dump() {
    term_sync();
    const std::vector<BuildProblem>& bp = builds().build_problems();
    const std::vector<BuildGroup>& groups = builds().build_groups();
    const std::vector<ProblemFile>& files = problem_files();
    const size_t n = count_problems(files);
    const Side& s = *side_;
    const ProblemView view = s.problem_view();
    std::string out = "button: " + build_label() + " | " + (!groups.empty() ? group_words(groups[0], view.count(groups[0])) : "file " + std::to_string(n));
    auto mark = [&](size_t i) -> std::string {
        if (!note_count(bp, files, i)) return "";
        return s.problem_open.contains(problem_key(bp, files, i)) ? "\xE2\x96\xBE" : "\xE2\x96\xB8";
    };
    for (const ProblemRow& row : problem_rows(groups, bp, files, s.problem_open, s.problem_view())) {
        out += " | ";
        if (row.kind == ProblemRow::kFile) out += bp[row.index].path.empty() ? std::string("no file") : "file " + short_path(bp[row.index].path, panel_root());
        else if (row.kind == ProblemRow::kRun) out += group_words(groups[row.index], view.count(groups[row.index]));
        else if (row.kind == ProblemRow::kFilter) out += "filter: " + s.filtered.by.said() + ", hides " + std::to_string(s.filtered.hidden);
        else if (row.kind == ProblemRow::kWhy) out += groups[row.index].why;
        else if (row.kind == ProblemRow::kHead) out += "Problems " + std::to_string(n);
        else if (row.kind == ProblemRow::kLspFile) out += "file " + short_path(files[row.index].path, panel_root()) + (files[row.index].key ? "" : " (not open)");
        else if (row.kind == ProblemRow::kBuild) {
            const BuildProblem& p = bp[row.index];
            out += std::string(row.index == s.problem && s.problem_note < 0 ? ">" : "") + mark(row.index) + (s.problems_merged ? "[" + build_tag(groups, row.index) + "] " : "") + (p.severity == 1 ? "E " : "W ") +
                   (p.path.empty() ? "" : std::to_string(p.line) + (p.col ? ":" + std::to_string(p.col) : "") + " ") + p.message +
                   (p.count > 1 ? " \xC3\x97" + std::to_string(p.count) : "");
        } else if (row.kind == ProblemRow::kDiag) {
            const ProblemFile* file = nullptr;
            const ProblemFile::Item* it = lsp_problem(files, row.index, &file);
            static const char* const letter[] = {"E ", "W ", "I ", "H "};
            out += std::string(row.index + bp.size() == s.problem && s.problem_note < 0 ? ">" : "") + mark(row.index + bp.size()) + (s.problems_merged ? "[" + it->source + "] " : "") + letter[(it->severity - 1) & 3] +
                   std::to_string(it->line + 1) + " " + it->message.substr(0, it->message.find('\n'));
        } else if (row.kind == ProblemRow::kNote) {
            const ProblemNote note = note_of(bp, files, row.index, row.sub);
            const std::string place = note_place(note, problem_path(bp, files, row.index));
            out += std::string(row.index == s.problem && s.problem_note == static_cast<i32>(row.sub) ? ">" : "") + "  " + place + (place.empty() ? "" : " ") + *note.message;
        } else if (row.kind == ProblemRow::kMore) {
            out += std::string(row.index == s.problem && s.problem_note >= static_cast<i32>(row.sub) && s.problem_note < static_cast<i32>(row.sub + row.more) ? ">" : "") + "  \xE2\x8B\xAF " +
                   std::to_string(row.more) + " more";
        }
    }
    return out;
}

// Whether the panel shows, its tab (by name: a session outlives the order
// of the tabs) and its width in cells, as a session keeps them; and the
// same brought back. It comes back without the keyboard.
void App::panel_session(bool* open, std::string* tab, int* cols) const {
    const Side& s = *side_;
    *open = s.open;
    *tab = s.tab == s.plugin_tab() ? "plugin:" + panel_script_id_ : s.tabs[s.tab < s.plugin_tab() ? s.tab : kTabFiles].name;
    *cols = s.cols;
}

void App::panel_session_set(bool open, const std::string& tab, int cols) {
    Side& s = *side_;
    if (const int t = panel_tab_numbered(tab); t >= 0 && panel_tab_here(static_cast<u32>(t))) s.tab = static_cast<u32>(t);
    if (tab.starts_with("plugin:")) s.tab = s.plugin_tab(), panel_script_id_ = tab.substr(7);  // (shown once its plugin makes it)
    if (cols > 0) s.cols = std::clamp(cols, 12, 200);
    s.focus = false;
    plugins().context_close("tree");
    if (open && !s.rooted) panel_set_workdir(default_workdir());
    s.open = open;  // (not panel_toggle(): the views stay where the session put them)
    s.was_shown();
    s.touch();
    pane_->cache_rev = ~0ull;
    dirty_ = true;
}

// Takes in folders the tree has finished reading, and what changes made to
// another machine's files came to: one that failed says why on the bottom
// line; a file or folder renamed there takes its open files' tabs with it.
void App::sync_panel() {
    Side& s = *side_;
    if (s.tree.poll()) {
        dirty_ = dirty_ || s.open;
        find_stale();  // (a folder read: it may have news)
        watch_follow();  // (a folder read: watched too)
    }
    std::vector<std::pair<std::string, std::string>> moved;  // (another machine's, done there now)
    FileTx trashed{"the move to the Trash in the file tree", 0, {}}, made{"what the file tree made", 0, {}};
    for (FileTree::Change& c : s.tree.take_changes()) {
        if (!c.error.empty() && c.kind == FileTree::Change::kTrashed && !c.forever) {
            // (Another machine's that its Trash would not take: deleted for good, if wanted.)
            if (FileTree::Node* n = s.tree.find(c.path); n && confirm(c.error + ".\n\nDelete \"" + n->name + "\" for good? This cannot be undone.", "Delete")) {
                std::string err;
                if (!s.tree.trash(n, &err, true) && !err.empty()) notify(err, 1);
            }
        } else if (!c.error.empty()) {
            notify(c.error);
        } else if (c.kind == FileTree::Change::kRenamed) {
            renamed_on_disk(c.path, c.to);
            if (s.selected == c.path) s.selected = c.to;
            moved.emplace_back(c.path, c.to);
        } else if (c.kind == FileTree::Change::kTrashed) {
            if (s.selected == c.path) s.selected = s.tree.find(s.next_selected) ? s.next_selected : std::string();
            if (!c.forever) trashed.steps.push_back({FileStep::kTrash, c.path, c.to, {}, {}});
        } else {
            made.steps.push_back({c.folder ? FileStep::kMakeDir : FileStep::kMake, c.path, {}, {}, {}});
        }
        s.touch();
        dirty_ = true;
    }
    if (!moved.empty()) panel_moved(std::move(moved), "the move in the file tree");
    files_keep(FilesUndo{std::move(made), {}, {}});
    files_keep(FilesUndo{std::move(trashed), {}, {}});
}

// Files or folders renamed or moved in the tree: a change to files that
// "Undo the last change to files" takes back (appfiletx.cpp), and what
// named them (#includes, imports) made to follow, once asked (apprefactor.cpp).
void App::panel_moved(std::vector<std::pair<std::string, std::string>> moves, const std::string& what) {
    FileTx tx{what, 0, {}};
    for (const auto& [from, to] : moves) tx.steps.push_back({FileStep::kMove, from, to, {}, {}});
    files_keep(FilesUndo{std::move(tx), {}, {}});
    refactors().files_moved(std::move(moves));
}

bool App::panel_busy() const { return side_->tree.busy() || panel_copies_ > 0; }

// ---------------------------------------------------------------- the disk watched

// The working folder watched (on this machine), and each folder the tree
// has read, for what changes in them.
void App::watch_follow() {
    Side& s = *side_;
    if (!watch_) {
        watch_ = std::make_unique<DirWatch>();
        watch_->set_notify([] {
            post_wake(Wake::kWatch);
        });
    }
    // (On another machine: its agent watches it, else it is looked at now and then.)
    const std::string there = s.rooted && is_remote(s.tree.root()) && cfg_.watch ? s.tree.root() : std::string();
    if (!there.empty() || rwatch_) {
        if (!rwatch_) {
            rwatch_ = std::make_unique<RemoteWatch>();
            rwatch_->set_notify([] {
                post_wake(Wake::kWatch);
            });
        }
        rwatch_->set_poll_ms(cfg_.remote_poll * 1000);
        rwatch_->watch(there);
        if (!there.empty()) {
            for (const FileTree::Row& r : s.tree.rows())
                if (r.node->dir && r.node->open && !r.node->archive) rwatch_->add(s.tree.path_of(r.node));
            watch_there(nullptr);
        }
    }
    const std::string root = s.rooted && !is_remote(s.tree.root()) && cfg_.watch ? s.tree.root() : std::string();
    // (Folders on NFS or sshfs, or all of them, looked at every 2 s: panel.watch_poll; BLIT_WATCH_POLL_MS for the tests.)
    const char* every = SDL_getenv("BLIT_WATCH_POLL_MS");
    watch_->set_poll(cfg_.watch_poll == "always" ? DirWatch::kPollAlways : cfg_.watch_poll == "never" ? DirWatch::kPollNever : DirWatch::kPollNetwork,
                     every && *every ? std::atoi(every) : 2000);
    if (root != watch_->root()) {
        watch_->watch(root);
        // (The system names folders by their real paths: /private/tmp for /tmp.)
        char real[PATH_MAX];
        watch_real_ = !root.empty() && ::realpath(root.c_str(), real) ? real : root;
        project_files_check();  // (what it has now: what a change is told from)
    }
    if (!root.empty()) {
        for (const FileTree::Row& r : s.tree.rows())
            if (r.node->dir && r.node->open && !r.node->archive) watch_->add(s.tree.path_of(r.node));
        watch_->add(root);
        for (const std::string& dir : refactor_steps().folders())
            if (path_within(dir, root)) watch_->add(dir);  // (their steps counted as other programs write)
        if (const std::string ops = path_join(root, ".jj/repo/op_heads/heads"); cfg_.git && fs_kind(ops) == 2) watch_->add(ops);  // (Jujutsu's: every action of it, a terminal's too, changes this)
    }
    watch_files();
    if (const std::string why = watch_->warning(); !why.empty()) notify(why, 1);  // (inotify's watches ran out: the rest polled, and how to raise the limit)
}

// The files open from the other machine watched there, and no others: not
// the ones whose tabs have closed (`going`: one about to).
void App::watch_there(const Doc* going) {
    if (!rwatch_ || rwatch_->root().empty()) return;
    std::vector<std::string> open;
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& d : p->docs)
            if (d.get() != going && is_remote(d->ed.path)) open.push_back(d->ed.path);  // (one on another host is not this one's: let be)
    rwatch_->files(open);
}

// Every open file on this machine watched by itself, wherever it is: in a
// folder the tree has not read (or with the panel closed), outside the
// project, with no project at all. A file written by another program is
// read again (or, with changes here, the next save asks first) without
// waiting for the window to be focused again. Asked again after each save
// and each time the open files are looked at, since a file put in the
// place of another (a save, a formatter's) is another file to watch; and
// once a tab has closed, whose file is let go of.
void App::watch_files() {
    if (!cfg_.watch) return;
    if (!watch_) return watch_follow();  // (made there, and back here)
    std::set<std::string> files;
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& d : p->docs)
            if (!d->ed.path.empty() && (!d->read_only || d->wave) && !is_remote(d->ed.path)) files.insert(d->ed.path);  // (a dump: heard as it is written)
    watch_->only_files(files);
    watch_there(nullptr);  // (one saved under another name, moved there)
}

namespace {

// Git's own folder (.git under the top folder), or a folder in it: not one
// whose name only starts so (.github), nor a .git above the top folder.
bool in_git_dir(std::string_view dir, std::string_view root) {
    if (root.size() > 1 && dir.starts_with(root)) dir.remove_prefix(root.size());
    for (size_t at = dir.find("/.git"); at != std::string_view::npos; at = dir.find("/.git", at + 1))
        if (at + 5 == dir.size() || dir[at + 5] == '/') return true;
    return false;
}

// Jujutsu's own folder likewise (.jj): kJjSays for where each of its actions
// leaves its mark, kJjQuiet for the rest, its locks among it, which a mere
// look at the repository touches (blit's own look, over and over).
enum : u8 { kJjNot, kJjQuiet, kJjSays };
u8 in_jj_dir(std::string_view dir, std::string_view root) {
    if (root.size() > 1 && dir.starts_with(root)) dir.remove_prefix(root.size());
    const std::string at = std::string(dir) + "/";
    if (at.find("/.jj/") == std::string::npos) return kJjNot;
    return at.find("/.jj/repo/op_heads/") != std::string::npos ? kJjSays : kJjQuiet;
}

// A folder git's last status says .gitignore leaves out (a build's output,
// a cache): what is written there changes nothing git says.
bool git_ignores(const GitStatus* st, std::string_view dir) {
    if (!st || st->root.empty() || !dir.starts_with(st->root) || dir.size() <= st->root.size() + 1 || dir[st->root.size()] != '/') return false;
    const std::string_view rel = dir.substr(st->root.size() + 1);
    for (const std::string& e : st->ignored) {
        if (!e.ends_with('/')) continue;  // (a file of its own: not a folder written into)
        const std::string_view folder = std::string_view(e).substr(0, e.size() - 1);
        if (rel == folder || (rel.starts_with(folder) && rel[folder.size()] == '/')) return true;
    }
    return false;
}

}  // namespace

// Something changed on disk: the folders it changed in read again (those
// the tree has read; where the system lost track, every open one under
// it); the open files and git looked at again a moment later, once it has
// settled. (Not what tools write to their caches in the project's .cache
// folder, clangd's index among them, for minutes on end as it is built:
// only read again if the tree has that folder open.)
void App::watch_take() {
    if (!watch_) return;
    Side& s = *side_;
    const std::string root = s.tree.root();
    DirWatch::Changed heard = watch_->take();
    if (rwatch_) {  // (another machine's: its paths as the tree has them)
        DirWatch::Changed there = rwatch_->take();
        heard.dirs.insert(heard.dirs.end(), there.dirs.begin(), there.dirs.end());
        heard.trees.insert(heard.trees.end(), there.trees.begin(), there.trees.end());
    }
    if (heard.dirs.empty() && heard.trees.empty()) return;
    const std::string cache = path_join(root, ".cache");
    const GitStatus* st = cfg_.git ? git().status_known() : nullptr;
    bool files = false, shown = false;
    // What a build writes, which git's status and the files open do not
    // care about: a folder .gitignore leaves out, or one builds write to
    // (build/, out/, cmake-build-*/, Vivado's .Xil, *.runs and *.cache).
    // A change there reads again only the tree's folders that are open,
    // and runs no `git status` (a build writes thousands of files: that
    // would be three times a second for as long as it runs).
    // (With no top folder, only the open files' own folders are watched:
    // none of them is a build's.)
    const auto quiet = [&](const std::string& dir) {
        if (!path_within(dir, root)) return false;
        for (std::string at = dir; at.size() > root.size() && at.starts_with(root); at = parent_of(at)) {
            if (side_->ignored.contains(at)) return true;
            const std::string_view name = std::string_view(at).substr(at.find_last_of('/') + 1);
            if (name == ".Xil" || name.ends_with(".runs") || name.ends_with(".cache")) return true;
            if (parent_of(at) == root && (name == "build" || name == "out" || name.starts_with("cmake-build-"))) return true;
        }
        return false;
    };
    const auto open_in = [&](const std::string& dir, bool tree) {  // (a file open there: read again if another program wrote it)
        for (const std::unique_ptr<Pane>& p : panes_)
            for (const std::shared_ptr<Doc>& d : p->docs) {
                if (d->ed.path.empty() || d->term) continue;
                const std::string path = full_path(d->ed.path);
                if (tree ? path_within(path, dir) : parent_of(path) == dir) return true;
            }
        return false;
    };
    // Whether a folder is in the repository git was last asked about (it
    // names its top by its real path). None yet: it may be.
    const auto in_repo = [&](const std::string& dir) {
        if (!st || st->root.empty() || dir == st->root || path_within(dir, st->root)) return true;
        char real[PATH_MAX];
        if (is_remote(dir) || !::realpath(dir.c_str(), real)) return false;
        return st->root == real || path_within(real, st->root);
    };
    std::vector<std::string> lsp_dirs, lsp_trees;  // (for the servers that watch files)
    for (std::vector<std::string>* list : {&heard.dirs, &heard.trees}) {
        const bool tree = list == &heard.trees;
        for (std::string dir : *list) {
            if (!watch_real_.empty() && watch_real_ != root && (dir == watch_real_ || path_within(dir, watch_real_))) dir = dir == watch_real_ ? root : path_join(root, path_below(dir, watch_real_));
            if (const u8 jj = in_jj_dir(dir, root)) {
                if (jj == kJjSays) watch_git_ = std::max<u8>(watch_git_, 1);
                continue;
            }
            python().heard(dir);  // (a venv made or taken away: the project's Python looked for again)
            if (dir == cache || path_within(dir, cache)) {
                FileTree::Node* node = s.tree.find(dir);
                if (!node || !node->dir || !node->loaded) continue;
                if (tree) s.tree.refresh_under(node);
                else s.tree.refresh(node);
                shown = true;
                continue;
            }
            if (tree && (path_within(root, dir) || dir == "/")) {  // (above the top folder: all of it)
                files = true;
                watch_git_ = 2;
                s.tree.refresh();
                continue;
            }
            // (Not a build's output, nor a folder that is no part of the
            // project: a log another program writes to all day long.)
            const bool ours = root.empty() || !s.tree.top_of(dir).empty();
            const bool looked = (ours && !quiet(dir)) || open_in(dir, tree);  // (the files' look)
            if (looked) files = true;
            if (looked && !in_git_dir(dir, root)) arch().heard(dir), refactor_steps().heard(dir);  // (the architecture's rules checked again, what the refactors have left counted)
            const std::string_view below = path_below(dir, root);
            if (dir == root || below == ".blit" || below == ".vscode" || below == "build" || (below.starts_with("build/") && below.find('/', 6) == std::string_view::npos))  // (build/<preset>: a database written there)
                project_heard_ = true;
            if (in_git_dir(dir, root)) {  // (git's own: what it says may have changed)
                watch_git_ = std::max<u8>(watch_git_, 1);
                continue;
            }
            // (Not what .gitignore leaves out: git is asked again, and lists
            // what it leaves out again too, as a file just written may be.
            // A build writing into an ignored folder asks nothing of git.)
            if (looked && !git_ignores(st, dir) && (ours || in_repo(dir))) watch_git_ = 2;
            (tree ? lsp_trees : lsp_dirs).push_back(dir);
            FileTree::Node* node = s.tree.find(dir);
            if (!node || !node->dir || !node->loaded) continue;
            if (tree) s.tree.refresh_under(node);
            else s.tree.refresh(node);
            shown = true;
        }
    }
    lsp().lsp_files_heard(lsp_dirs, lsp_trees);
    // (A database written in build/<preset>, a quiet folder, is looked for
    // too, without the files' look: open files read again, git's status.)
    if ((files || project_heard_ || watch_git_) && !watch_due_ns_) watch_due_ns_ = now_ns() + 300'000'000ull;
    watch_files_ |= files;
    if (!files && !shown) return;
    ++watch_events_;
    dirty_ = true;
}

void App::watch_tick() {
    if (ran_due_ns_ && now_ns() >= ran_due_ns_) {  // (what ran on other machines, see ran_there)
        ran_due_ns_ = 0;
        ++ran_looks_;
        const std::vector<std::string> hosts = std::exchange(ran_hosts_, {});
        const auto on = [&](const std::string& path) {
            std::string host, there;
            return split_remote(path, &host, &there) && std::ranges::find(hosts, host) != hosts.end();
        };
        if (on(side_->tree.root())) panel_refresh();
        for (const std::unique_ptr<Pane>& p : panes_)
            for (const std::shared_ptr<Doc>& d : p->docs)
                if (!d->read_only && on(d->ed.path)) remote().load(*d, true);  // (looked at on a thread, read again if it changed)
        images().recheck();
        pdfs().recheck();
        wave_recheck();
        if (cfg_.git && on(git().folder())) git().command("look", {});  // (a repository made there too)
        dirty_ = true;
    }
    if (!front_ && behind_due_ns_ && now_ns() >= behind_due_ns_) {
        behind_due_ns_ = now_ns() + 2'000'000'000ull;
        reload_behind();
    }
    if (std::exchange(watch_closed_, false)) watch_files();
    if (!watch_due_ns_ || now_ns() < watch_due_ns_) return;
    watch_due_ns_ = 0;
    if (std::exchange(watch_files_, false)) reload_changed(), kanban().changed();  // (an open file another program wrote; what the project board shows)
    if (const u8 g = std::exchange(watch_git_, 0); cfg_.git && g) git_->refresh(g == 2 ? static_cast<u32>(Git::kRefreshIgnored) : 0u);
    if (std::exchange(project_heard_, false)) project_files_check();
}

// Behind other windows, the open files on this machine looked at every two
// seconds: those outside the project (init.lua, a log in /tmp) have no
// watcher, and focus coming back was all that read them again. Only a tab
// with no edits of its own is read again; the rest wait for focus, which
// asks.
void App::reload_behind() {
    bool any = false;
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& d : p->docs) {
            if (d->ed.path.empty() || d->read_only || d->gone || is_remote(d->ed.path) || d->ed.modified()) continue;
            const i64 stamp = file_stamp(d->ed.path);
            if (!stamp || stamp == d->disk_stamp) continue;
            d->disk_stamp = stamp;
            reread(*p, *d, nullptr);
            any = true;
        }
    if (any) dirty_ = true;
}

void App::project_files_check(const std::string& saved) {
    const std::string* root = panel_root();
    if (!root || root->empty() || is_remote(*root)) return;
    // (What the project runs on looked for again: a constraints file, an
    // FPGA's folder, a board's sources made or taken away. apptargets.cpp)
    {
        static const char* const kTargetEnds[] = {".xdc", ".pcf", ".lpf", ".cst", ".qsf", ".sv", ".v", ".vhd", ".ioc", "sdkconfig", ".hip", ".cu", "CMakeLists.txt", ".xpr"};
        bool rescan = saved.empty();
        for (const char* e : kTargetEnds) rescan = rescan || saved.ends_with(e);
        if (rescan) lab_rescan();
    }
    // (A new C, C++ or Python file in a folder that is no project: one more
    // that "Run the file" runs, or the first.)
    if (loose_file(saved) && path_dir(saved) == *root && build_loose_unlisted(saved)) build_changed();
    static const char* const kNames[] = {"CMakeLists.txt", "CMakePresets.json", "CMakeUserPresets.json", "meson.build", "Makefile", "makefile", "GNUmakefile",
                                         "Cargo.toml", "package.json", "pyproject.toml", "setup.py", "configure.ac", "platformio.ini", "justfile", "Justfile",
                                         ".blit/run.json", ".blit/tasks.json", ".blit/init.lua", ".vscode/tasks.json", ".vscode/launch.json", ".git", ".jj", "pytest.ini", "tox.ini",
                                         // (what a Python project's tasks are read from too: uv sync makes uv.lock and .venv)
                                         "uv.lock", ".venv", "venv", "requirements.txt", "setup.cfg", "conftest.py", "main.py",
                                         "MODULE.bazel", "WORKSPACE.bazel", "WORKSPACE", "BUILD.bazel", "BUILD", "spack.yaml", "spack.lock"};
    std::string sig;
    for (const char* name : kNames) {
        struct stat st {};
        if (::stat(path_join(*root, name).c_str(), &st) != 0) continue;
        sig += std::string(name) + ":" + std::to_string(mtime_ns(st)) + "." + std::to_string(static_cast<long long>(st.st_size)) + ";";
    }
    // (clangd's database: there or not, wherever it would be found. Its
    // changes clangd reads itself; one that appears, it does not.)
    std::string db;
    for (const char* name : {"compile_commands.json", "build/compile_commands.json"})
        if (fs_kind(path_join(*root, name)) == 1) db += name, db += ";";
    // (And a preset's folder's, build/<preset>: where a configure writes the
    // one a template's .clangd names, after the folder was opened. Those
    // folders are listened to, inotify's watch added as each appears.)
    // (No watcher yet, when a file is saved before the folder is watched, or
    // in a run that never watches: the folders are not listened to then.)
    if (watch_ && fs_kind(*root + "/build") == 2) {
        watch_->add(*root + "/build");
        for (const FsEntry& e : fs_list(*root + "/build")) {
            if (!e.dir) continue;
            watch_->add(*root + "/build/" + e.name);
            if (fs_kind(*root + "/build/" + e.name + "/compile_commands.json") == 1) db += "build/" + e.name + "/compile_commands.json;";
        }
    }
    if (const std::string dir = cmake_active_build(*root); !dir.empty() && fs_kind(dir + "/compile_commands.json") == 1) db += dir;
    if (const std::string dir = bazel_db_made(*root); !dir.empty()) db += dir;
    // (One of them saved by blit: changed, whatever was known of it.)
    const bool own = path_within(saved, *root) &&
                     (std::ranges::any_of(kNames, [&](const char* n) { return path_below(saved, *root) == n; }) || (bazel_file(path_base(saved)) && bazel_workspace(*root)));  // (a package's BUILD file, in any folder)
    if (own) bazel().saved(saved);
    if (project_sig_root_ != *root && !own) {  // (the folder's first look: what is there now is what it starts from)
        project_sig_root_ = *root;
        project_sig_ = std::move(sig);
        project_db_ = std::move(db);
        return;
    }
    project_sig_root_ = *root;
    if (sig != project_sig_ || own) {
        const auto repos = [](const std::string& s) { return s.contains(".git:") + 2 * s.contains(".jj:"); };
        const int git_was = repos(project_sig_), git_now = repos(sig);
        project_sig_ = std::move(sig);
        build_changed();  // (its tasks and run configurations read again)
        testing().find();      // (its tests found again)
        if (cfg_.git && git_was != git_now) git().command("look", {});  // (a repository made there: git init, or jj, in a terminal)
    }
    if (db != project_db_) {
        const bool appeared = project_db_.empty() && !db.empty();
        project_db_ = std::move(db);
        if (appeared) cdb_forget();  // (what said there was none is put away, and asked again)
        if (appeared && cfg_.lsp) lsp().lsp_restart();  // (clangd given the commands it guessed without)
    }
}

// A task (a run configuration, the tests), a debug session or a kernel's
// cell that ran on another machine has ended. Nothing watches the disk
// there, so what it wrote is looked for a moment later: the tree's open
// folders there read again, the open files there looked at (on a thread)
// and git there asked again; once for all that end meanwhile. False: the
// path is this machine's, whose watcher tells of what changed.
bool App::ran_there(const std::string& path) {
    std::string host, there;
    if (!split_remote(path, &host, &there)) return false;
    if (std::ranges::find(ran_hosts_, host) == ran_hosts_.end()) ran_hosts_.push_back(host);
    if (!ran_due_ns_) ran_due_ns_ = now_ns() + 300'000'000ull;
    return true;
}

// For the tests: the tree's rows, each a path under the top folder (a
// folder's ending in /) and where its middle is in the window; "*" chosen,
// ">" selected.
std::string App::tree_dump() {
    Side& s = *side_;
    std::string out = "tree:";
    const std::string root = s.tree.root();
    const int ch = font_->cell_h();
    const std::vector<FileTree::Row>& rows = s.tree.rows();
    for (size_t i = s.top; i < rows.size(); ++i) {
        const std::string path = s.tree.path_of(rows[i].node);
        std::string name = path_within(path, root) ? std::string(path_below(path, root)) : path;
        if (rows[i].node->dir) name += "/";
        const int y = panel_y0() + look().pad_y + static_cast<int>(kHeadRows + i - s.top) * ch + ch / 2;
        out += " ";
        if (path == s.selected) out += ">";
        if (std::ranges::find(s.chosen, path) != s.chosen.end()) out += "*";
        out += name + "@" + std::to_string(static_cast<int>(y / density_));
    }
    if (rows.empty()) out += " (" + tree_word(s.tree) + ")";  // (what it says in their place)
    return out;
}

// The rows on show with what the tree marks on them (tests): each row's
// name from the folder, "~" before it if .gitignore leaves it out, and its
// marks as drawn after it in brackets ("[M]", "[2 M]", "[•]").
std::string App::tree_marks_dump() {
    Side& s = *side_;
    panel_marks();
    std::string out = "marks:";
    const std::string root = s.tree.root();
    const std::vector<FileTree::Row>& rows = s.tree.rows();
    for (size_t i = s.top; i < rows.size(); ++i) {
        const FileTree::Node* n = rows[i].node;
        const std::string path = s.tree.path_of(n);
        std::string name = path_within(path, root) ? std::string(path_below(path, root)) : path;
        if (n->dir) name += "/";
        bool dim = false;
        const std::string top = s.tree.top_of(path);
        for (std::string at = path; !dim && path_within(at, top); at = parent_of(at)) dim = s.ignored.contains(at);
        out += std::string(" ") + (dim ? "~" : "") + name;
        if (const auto it = s.marks.find(path); it != s.marks.end()) {
            const Side::Mark& m = it->second;
            std::string text;
            if (n->dir) {
                if (m.git) text = std::string(1, m.git);
                else if (m.rank) text = "\xE2\x80\xA2";
            } else {
                if (m.errors || m.warnings) text = std::to_string(m.errors ? m.errors : m.warnings) + (m.errors ? "e" : "w");
                if (m.git) text += (text.empty() ? "" : " ") + std::string(1, m.git);
            }
            if (!text.empty()) out += "[" + text + "]";
        }
        if (const ScriptTreeDeco* d = plugins().script_tree_deco(path)) out += "{" + d->text + "}";
    }
    return out;
}

// What the tree marks: git's letter on each changed file (U untracked, A
// added, M changed, R renamed, D removed, ! a conflict) and how many
// problems it has (the language servers' and the last build's), a dot on
// each folder with any of those under it, and what .gitignore leaves out.
// Made again only when one of those has changed.
void App::panel_marks() {
    Side& s = *side_;
    const std::string& root = s.tree.root();
    const u64 diag = lsp_->problems_generation(), bprob = build_counts_.prob_gen;
    if (s.marks_git == git().gen() && s.marks_diag == diag && s.marks_bprob == bprob && s.marks_root == root && s.marks_script == plugins().script_tree_gen()) return;
    s.marks_git = git().gen(), s.marks_diag = diag, s.marks_bprob = bprob, s.marks_root = root, s.marks_script = plugins().script_tree_gen();
    s.marks.clear();
    s.ignored.clear();
    s.touch();
    if (!s.rooted || root.empty()) return;
    // A path as the tree has it (git names the top of the tree by its real
    // path, which may not be the one the folder was opened by: /tmp, a link).
    // (Each top folder, those beside the first one too.)
    std::vector<std::pair<std::string, std::string>> tops{{root, root}};
    for (const std::string& top : s.tree.extras()) tops.emplace_back(top, top);
    for (auto& [top, real] : tops)
        if (char buf[PATH_MAX]; !is_remote(top) && ::realpath(top.c_str(), buf)) real = buf;
    auto in_tree = [&](std::string p) -> std::string {
        while (p.size() > 1 && p.back() == '/') p.pop_back();
        for (const auto& [top, real] : tops)
            if (path_within(p, top)) return p;
        for (const auto& [top, real] : tops)
            if (path_within(p, real)) return path_join(top, path_below(p, real));
        return {};
    };
    auto up = [&](const std::string& path, u32 ink, int rank) {  // (each folder above it, to the top's)
        const std::string top = s.tree.top_of(path);
        for (std::string at = parent_of(path); path_within(at, top); at = parent_of(at)) {
            Side::Mark& m = s.marks[at];
            if (rank > m.rank) m.rank = rank, m.dot_ink = ink;
        }
    };
    if (const GitStatus* st = git().status_known()) {
        for (const GitEntry& e : st->entries) {
            const std::string p = in_tree(path_join(st->root, e.path));
            if (p.empty()) continue;
            char c = 'M';
            u32 ink = kInkChanged;
            int rank = 2;
            if (e.conflict) c = '!', ink = kInkDiagnostic, rank = 4;
            else if (e.index == '?') c = 'U', ink = kInkAdded, rank = 1;
            else if (const char x = e.work != '.' ? e.work : e.index; x == 'A' || x == 'C') c = 'A', ink = kInkAdded, rank = 1;
            else if (x == 'D') c = 'D', ink = kInkDiagnostic, rank = 2;
            else if (x == 'R') c = 'R';
            Side::Mark& m = s.marks[p];
            m.git = c;
            m.git_ink = ink;
            if (e.path.ends_with('/') && rank > m.rank) m.rank = rank, m.dot_ink = ink;  // (a folder git names whole: untracked, all of it)
            up(p, ink, rank);
        }
        for (const std::string& ig : st->ignored)
            if (std::string p = in_tree(path_join(st->root, ig)); !p.empty()) s.ignored.insert(std::move(p));
    }
    auto problems = [&](const std::string& path, u8 severity) {
        if (severity > 2) return;
        const std::string p = in_tree(path);
        if (p.empty()) return;
        Side::Mark& m = s.marks[p];
        ++(severity == 1 ? m.errors : m.warnings);
        up(p, severity == 1 ? kInkDiagnostic : kInkDiagnostic + 1, severity == 1 ? 5 : 3);
    };
    for (const ProblemFile& f : lsp_->problems())
        for (const ProblemFile::Item& it : f.items) problems(f.path, it.severity);
    for (const BuildProblem& b : builds().build_problems()) problems(b.path, b.severity);
}

int App::watch_wait_ms() const {
    u64 due = watch_due_ns_ && ran_due_ns_ ? std::min(watch_due_ns_, ran_due_ns_) : watch_due_ns_ | ran_due_ns_;
    if (!front_ && behind_due_ns_) due = due ? std::min(due, behind_due_ns_) : behind_due_ns_;
    if (!due) return -1;
    const u64 now = now_ns();
    return due <= now ? 0 : static_cast<int>((due - now) / 1'000'000 + 1);
}

// ---------------------------------------------------------------- the file tree

namespace {

// How far down a list of `count` rows may be scrolled where `room` of them
// fit: until its last row is the bottom one, and not at all if they all fit.
u32 last_top(size_t count, u32 room) { return count > room ? static_cast<u32>(count - room) : 0; }

// Why a run failed, on as many of the panel's rows as it takes.
std::vector<std::string> why_lines(const std::string& why, u32 cols) { return wrap_words(why, cols > 2 ? cols - 2 : 1); }

// The same for the Problems tab, whose last row may take more than one: why
// a run failed, where nothing comes after it.
u32 problems_last_top(const std::vector<ProblemRow>& rows, const std::vector<BuildGroup>& groups, u32 cols, u32 room) {
    if (rows.empty()) return 0;
    size_t tall = rows.size();
    if (rows.back().kind == ProblemRow::kWhy) tall += std::max<size_t>(why_lines(groups[rows.back().index].why, cols).size(), 1) - 1;
    return std::min(last_top(tall, room), static_cast<u32>(rows.size() - 1));
}

// Index of the row for a path, or -1.
int row_of(const std::vector<FileTree::Row>& rows, FileTree& tree, const std::string& path) {
    if (path.empty()) return -1;
    const FileTree::Node* node = tree.find(path);
    if (!node) return -1;
    for (size_t i = 0; i < rows.size(); ++i)
        if (rows[i].node == node) return static_cast<int>(i);
    return -1;
}

}  // namespace

// Another file has come to the front (use_note): shown in the tree. Not
// the same one moved or renamed, so that a file dragged into a folder in
// the tree leaves that folder as it was.
void App::panel_front(const std::string& full) {
    if (side_) side_->reveal = cfg_.panel_reveal ? full : std::string();
}

// The file in front shown in the tree (unless panel.reveal is off): each
// folder down to it opened, as each is read (another machine's may take a
// moment), then the tree scrolled to it. Which row is selected stays as it
// was; the file's name is lit, as the file in front's always is.

void App::panel_reveal() {
    Side& s = *side_;
    if (!s.rooted) return;
    if (!s.rename_at.empty() && s.rename_at != s.reveal) s.rename_at.clear(), s.back.reset();  // (another file has come to the front)
    if (s.reveal.empty() || !s.open) return;
    // (No row for it though its folder is read, one the tree leaves out:
    // its name is asked for in the box instead.)
    auto no_row = [&] {
        if (s.rename_at.empty()) return;
        const std::string path = s.rename_at;
        s.reveal.clear();
        panel_input_back();
        file_rename_ask(path);
    };
    const std::string top = s.tree.top_of(s.reveal);
    if (!path_within(s.reveal, top)) return s.reveal.clear();
    if (!panel_open_top(top)) return;
    for (size_t at = top.size();;) {
        const size_t slash = s.reveal.find('/', at + 1);
        if (slash == std::string::npos) break;  // (down to the file's own folder)
        const std::string dir = s.reveal.substr(0, slash);
        FileTree::Node* node = s.tree.find(dir);
        if (!node || s.tree.path_of(node) != dir) {  // (not read yet: when it is)
            const FileTree::Node* const in = s.tree.find(s.reveal.substr(0, at));
            if (in && in->loaded) no_row();
            return;
        }
        if (!node->dir) return s.reveal.clear();
        if (!node->open) {
            s.tree.toggle(node);
            s.touch();
            dirty_ = true;
        }
        if (!node->loaded) return;
        at = slash;
    }
    const std::vector<FileTree::Row>& rows = s.tree.rows();
    const int row = row_of(rows, s.tree, s.reveal);
    if (row < 0) {  // (not read yet, or not there: it waits for the next file)
        const FileTree::Node* const in = s.tree.find(parent_of(s.reveal));
        if (in && in->loaded) no_row();
        return;
    }
    const std::string rename = std::exchange(s.rename_at, {});
    if (!rename.empty()) s.selected = rename;
    s.reveal.clear();
    if (s.body_rows > 0 && (static_cast<u32>(row) < s.top || static_cast<u32>(row) >= s.top + s.body_rows))
        s.top = static_cast<u32>(row) > s.body_rows / 3 ? static_cast<u32>(row) - s.body_rows / 3 : 0;  // (a third of the way down)
    if (!rename.empty()) panel_begin_input(Side::kRename);
    s.touch();
    dirty_ = true;
}

// A top folder beside the first one has a row of its own, which is opened as
// any folder's is: true once it is read.
bool App::panel_open_top(const std::string& top) {
    Side& s = *side_;
    FileTree::Node* node = s.tree.find(top);
    if (!s.tree.is_extra(node)) return true;  // (the first one is always open)
    if (!node->open) {
        s.tree.toggle(node);
        s.touch();
        dirty_ = true;
    }
    return node->loaded;
}

// The folders down to a file opened, as they are read: true once they are
// (or it is not under the tree's top).
bool App::panel_open_down(const std::string& path) {
    Side& s = *side_;
    const std::string top = s.tree.top_of(path);
    if (!path_within(path, top)) return true;
    if (!panel_open_top(top)) return false;
    for (size_t at = top.size();;) {
        const size_t slash = path.find('/', at + 1);
        if (slash == std::string::npos) return true;
        FileTree::Node* node = s.tree.find(path.substr(0, slash));
        if (!node || s.tree.path_of(node) != path.substr(0, slash)) return false;  // (not read yet)
        if (!node->dir) return true;
        if (!node->open) {
            s.tree.toggle(node);
            s.touch();
            dirty_ = true;
        }
        if (!node->loaded) return false;
        at = slash;
    }
}

// The tree narrowed to these files (full paths) and the folders that hold
// them, those folders opened; none: everything again. The panel shown.
void App::panel_narrow(const std::vector<std::string>& files, bool on) {
    Side& s = *side_;
    if (!on) {
        s.tree.set_only(nullptr);
        s.open_down.clear();
    } else {
        auto keep = std::make_shared<std::vector<std::string>>(files);
        s.tree.set_only([keep](const std::string& path, bool dir) {
            for (const std::string& f : *keep)
                if (f == path || (dir && path_within(f, path))) return true;
            return false;
        });
        s.open_down = files;
        panel_show_tab(kTabFiles);
    }
    s.top = 0;
    s.touch();
    dirty_ = true;
}

bool App::panel_narrowed() const { return side_ && side_->tree.narrowed(); }

void App::panel_select(int row) {
    Side& s = *side_;
    const std::vector<FileTree::Row>& rows = s.tree.rows();
    if (rows.empty()) return;
    row = std::clamp(row, 0, static_cast<int>(rows.size()) - 1);
    s.selected = s.tree.path_of(rows[static_cast<size_t>(row)].node);
    // Keep it in view (once a frame has said how many rows there are).
    if (static_cast<u32>(row) < s.top) s.top = static_cast<u32>(row);
    if (s.body_rows > 0 && static_cast<u32>(row) >= s.top + s.body_rows) s.top = static_cast<u32>(row) - s.body_rows + 1;
    s.touch();
    dirty_ = true;
}

// Opens the file, or opens or closes the folder, at a path in the tree.
void App::panel_activate(const std::string& path) {
    Side& s = *side_;
    FileTree::Node* node = s.tree.find(path);
    if (!node) return;
    if (node->dir) {
        s.tree.toggle(node);
        s.touch();
        dirty_ = true;
        return;
    }
    if (node->archive) return archives().open_file(path);  // (in an archive: taken out to the cache, and opened there)
    open_path(path.c_str());  // its tab, or a new one
    panel_focus(false);
}

void App::panel_begin_input(u8 kind, bool from_menu) {
    Side& s = *side_;
    FileTree::Node* node = s.tree.find(from_menu ? s.menu_target : s.selected);
    if (const std::string at = s.tree.path_of(node); node && tree_address(at)) return notify(tree_label(at) + " is only to read", 1);
    if (kind == Side::kRename) {
        if (!node) return;
        s.input_at = s.tree.path_of(node);
        s.input_text = node->name;
        const size_t dot = node->dir ? std::string::npos : node->name.rfind('.');
        s.input_from = 0;
        s.input_caret = dot == std::string::npos || dot == 0 ? node->name.size() : dot;
    } else {
        // In the selected folder, or beside the selected file.
        FileTree::Node* folder = node && node->dir ? node : node ? node->parent : nullptr;
        s.input_at = s.tree.path_of(folder);
        if (folder && folder->dir && !folder->open) s.tree.toggle(folder);
        s.input_text.clear();
        s.input_caret = s.input_from = 0;
    }
    s.input = static_cast<Side::Input>(kind);
    s.focus = true;
    s.touch();
    dirty_ = true;
}

std::vector<std::string> App::panel_tops() const {
    std::vector<std::string> out;
    if (!side_ || !side_->rooted) return out;
    out.push_back(side_->tree.root());
    out.insert(out.end(), side_->tree.extras().begin(), side_->tree.extras().end());
    return out;
}

// The file in front renamed: its row in the tree brought on show, its name
// there to type over (panel_reveal, once the folders down to it are read);
// one the tree has no row for is asked about in the box.
void App::file_rename() {
    Side& s = *side_;
    const std::string path = file_front();
    if (path.empty()) return;
    if (tree_address(path)) return notify(tree_label(path) + " is only to read", 1);
    if (!is_remote(path) && fs_kind(path) != 1) return notify(base_name(path) + " is not on disk yet: save it first", 1);
    if (s.input != Side::kNoInput) s.input = Side::kNoInput, s.back.reset();
    const Side::Back was{s.open && focus_mode_ == kFocusNone, s.tab, panel_script_id_};
    if (!s.rooted) panel_set_workdir(default_workdir());
    if (!path.starts_with(s.tree.root() + "/")) return file_rename_ask(path);
    s.rename_at = path;
    s.back = was;
    panel_reveal_path(path);
}

void App::panel_input_back() {
    Side& s = *side_;
    s.rename_at.clear();
    if (!s.back) return;
    const Side::Back was = *std::exchange(s.back, std::nullopt);
    panel_focus(false);
    s.tab = was.tab;
    panel_script_id_ = was.script;
    if (!was.open && s.open) return panel_toggle();
    s.was_shown();
    s.touch();
    dirty_ = true;
}

// A file or folder of the tree at `at` renamed to what was typed, which is the path `to`.
void App::panel_rename(const std::string& at, const std::string& typed, const std::string& to) {
    Side& s = *side_;
    std::string err;
    FileTree::Node* node = s.tree.find(at);
    s.touch();
    dirty_ = true;
    if (bool far = false; !node || !s.tree.rename(node, typed, &err, &far)) {
        if (far) return panel_move_far({{at, to}}, "the rename in the file tree");
        if (!err.empty()) tell(SDL_MESSAGEBOX_ERROR, err.c_str());
        return;
    }
    if (is_remote(at)) return;  // (another machine's is renamed on the tree's thread: see sync_panel)
    renamed_on_disk(at, to);    // an open file, or a folder above one, may be what was renamed
    s.selected = to;
    if (str_lower(at) != str_lower(to))  // (a change to files that "Undo the last change to files" takes back, appfiletx.cpp; not one of case alone, one file on some disks)
        panel_moved({{at, to}}, "the rename in the file tree");
    else refactors().files_moved({{at, to}});
}

void App::panel_commit_input() {
    Side& s = *side_;
    const Side::Input kind = s.input;
    s.input = Side::kNoInput;
    s.touch();
    dirty_ = true;
    std::string err;
    bool ok = true;
    if (kind == Side::kRename) {
        std::string to = s.input_text.starts_with('/') ? s.input_text : path_join(parent_of(s.input_at), s.input_text);
        if (!is_remote(to) && s.input_text.find('/') != std::string::npos) {  // (a path typed, "../x.c": a move, to where it leads)
            to = std::filesystem::path(to).lexically_normal().string();
            while (to.size() > 1 && to.back() == '/') to.pop_back();
        }
        // (The language servers asked of it first; then renamed.)
        lsp().lsp_files_moving({{s.input_at, to}}, [this, at = s.input_at, typed = s.input_text, to] { panel_rename(at, typed, to); });
        panel_input_back();
    } else if (kind != Side::kNoInput) {
        // (What it makes, the folders on the way too, is a change to files
        // that "Undo the last change to files" takes back; another machine's
        // once it is made there, sync_panel.)
        const std::string to = path_join(s.input_at, s.input_text);
        FileTx tx{kind == Side::kNewFolder ? "the new folder in the file tree" : "the new file in the file tree", 0, {}};
        for (size_t at = s.input_at.size() + 1; !is_remote(to) && (at = to.find('/', at)) != std::string::npos; ++at)
            if (fs_kind(to.substr(0, at)) == 0) tx.steps.push_back({FileStep::kMakeDir, to.substr(0, at), {}, {}, {}});
        ok = s.tree.create(s.tree.find(s.input_at), s.input_text, kind == Side::kNewFolder, &err);
        if (ok) s.selected = to;
        if (ok && !is_remote(to)) {
            tx.steps.push_back({kind == Side::kNewFolder ? FileStep::kMakeDir : FileStep::kMake, to, {}, {}, {}});
            files_keep(FilesUndo{std::move(tx), {}, {}});
        }
        if (ok && kind == Side::kNewFile) {  // (a new file opened, the keyboard the editor's: what is typed next is its)
            open_path(s.selected.c_str());
            panel_focus(false);
        }
    }
    if (!ok && !err.empty()) tell(SDL_MESSAGEBOX_ERROR, err.c_str());
}

void App::panel_trash(const std::string& path) {
    Side& s = *side_;
    FileTree::Node* node = s.tree.find(path);
    if (!node || path == s.tree.root()) return;
    if (tree_address(path)) return notify(tree_label(path) + " is only to read", 1);
    const bool bin = FileTree::has_trash();
    // Several chosen (the one asked about among them): all of them.
    std::vector<std::string> all = std::ranges::find(s.chosen, path) != s.chosen.end() && s.chosen.size() > 1 ? s.chosen : std::vector<std::string>{path};
    const std::string who = all.size() > 1 ? std::to_string(all.size()) + " items" : "\"" + node->name + "\"";
    const std::string what = (bin ? "Move " : "Delete ") + who + (bin ? " to the Trash?" : "? This cannot be undone.");
    const SDL_MessageBoxButtonData buttons[] = {
        {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, bin ? "Move to Trash" : "Delete"},
        {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Cancel"},
    };
    SDL_MessageBoxData box{};
    box.flags = SDL_MESSAGEBOX_WARNING;
    box.window = win_;
    box.title = "blit";
    box.message = what.c_str();
    box.numbuttons = 2;
    box.buttons = buttons;
    int hit = 0;
#if BLIT_DEV
    if (!win_) hit = 1;  // scripted runs have nobody to ask
    else
#endif
    SDL_ShowMessageBox(&box, &hit);
    if (hit != 1) return;
    // (The row to select once they are gone: the one after the selected, else
    // the one before it, that stays.)
    std::string next;
    {
        const std::vector<FileTree::Row>& rows = s.tree.rows();
        auto goes = [&](const std::string& p) { return std::ranges::any_of(all, [&](const std::string& a) { return p == a || p.starts_with(a + "/"); }); };
        const int at = row_of(rows, s.tree, s.tree.find(s.selected) ? s.selected : path), n = static_cast<int>(rows.size());
        for (const int step : {1, -1})
            for (int i = at; at >= 0 && next.empty() && i >= 0 && i < n; i += step)
                if (rows[static_cast<size_t>(i)].node)
                    if (const std::string p = s.tree.path_of(rows[static_cast<size_t>(i)].node); !goes(p)) next = p;
    }
    FileTx tx{"the move to the Trash in the file tree", 0, {}};  // (what "Undo the last change to files" takes back)
    std::string err;
    for (const std::string& p : all) {
        // (One in a folder chosen with it goes with that folder, where it is in it.)
        if (std::ranges::any_of(all, [&](const std::string& other) { return p.starts_with(other + "/"); })) continue;
        FileTree::Node* n = s.tree.find(p);
        if (!n || p == s.tree.root()) continue;
        if (std::string into; s.tree.trash(n, &err, false, &into)) {
            if (bin && !is_remote(p) && !into.empty()) tx.steps.push_back({FileStep::kTrash, p, into, {}, {}});
        } else {
            // (The Trash would not take it, on another file system than any
            // Trash's, say: deleted for good, if that is what is wanted.)
            if (bin && !err.empty() && confirm(err + ".\n\nDelete \"" + n->name + "\" for good? This cannot be undone.", "Delete")) {
                err.clear();
                if (s.tree.trash(n, &err, true)) continue;
            }
            if (!err.empty()) tell(SDL_MESSAGEBOX_ERROR, err.c_str());
            break;
        }
    }
    files_keep(FilesUndo{std::move(tx), {}, {}});
    s.chosen.clear();
    s.next_selected = next;
    if (!is_remote(path) && !s.tree.find(s.selected)) s.selected = next;  // (another machine's: once it is in the Trash there, see sync_panel)
    s.touch();
    dirty_ = true;
}

void App::panel_menu_do(u32 item) {
    Side& s = *side_;
    const std::string target = s.menu_target;
    FileTree::Node* node = s.tree.find(target);
    switch (item) {
        case kMenuNewFile: return panel_begin_input(Side::kNewFile, true);
        case kMenuNewFolder: return panel_begin_input(Side::kNewFolder, true);
        case kMenuRename: return panel_begin_input(Side::kRename, true);
        default: break;
    }
    s.touch();
    dirty_ = true;
    switch (item) {
        case kMenuDuplicate: panel_duplicate(target); break;
        case kMenuTrash: panel_trash(target); break;
        case kMenuSetRoot:
            if (node && !(node->archive == 2)) {
                panel_set_workdir(node->dir && !node->archive ? target : parent_of(target));
                recent_add(node->dir && !node->archive ? target : parent_of(target), true);
            }
            break;
        case kMenuExtract: archives().extract_to(target); break;
        case kMenuSearch:  // (Search in files, in it alone; a file's own folder)
            if (node && !node->archive) finding().scope(kScopeFolder, node->dir ? target : parent_of(target));
            break;
        case kMenuCopyPath:
        case kMenuCopyInProject:
            // Several chosen (the one asked about among them): each on a line.
            if (std::ranges::find(s.chosen, target) != s.chosen.end() && s.chosen.size() > 1) {
                std::string text;
                for (const std::string& path : s.chosen) text += (text.empty() ? "" : "\n") + path_shown(path, item == kMenuCopyInProject);
                clip_set(text);
                notify("Copied " + std::to_string(s.chosen.size()) + " paths");
            } else {
                copy_path(target, item == kMenuCopyInProject);
            }
            break;
        case kMenuReveal: reveal_in_file_manager(target); break;
        case kMenuOpenOut: open_with_system(target); break;
        case kMenuInside: browse_tree(fw_address(full_path(target))); break;
        case kMenuParent:
            if (const std::string up = parent_of(s.tree.root()); !up.empty()) panel_set_workdir(up);  // (at the top there is none)
            break;
        case kMenuChoose: find_open(kFindFolder); break;  // typed, with the folders listed (appfind.cpp)
        case kMenuRefresh: s.tree.refresh(); break;
        default: break;
    }
}

// ---------------------------------------------------------------- input

// A key press while the panel has the keyboard (or one of the panel's own
// shortcuts). True if it was used.
bool App::panel_key(const SDL_KeyboardEvent& k) {
    Side& s = *side_;
    const bool cmd = k.mod & kPrimaryMod, shift = k.mod & SDL_KMOD_SHIFT;
    // Show or hide (with Option too it is git's blame column). Where Vim may
    // have Ctrl+B (kCtrlShared), Alt+B as well.
    const bool alt_only = (k.mod & SDL_KMOD_ALT) && !(k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI));
    if (k.key == SDLK_B && !shift && ((cmd && !(k.mod & SDL_KMOD_ALT)) || (kCtrlShared && alt_only))) {
        panel_toggle();
        return true;
    }
    if (cmd && shift && k.key == SDLK_E) {  // to the file tree, or back to the text
        const bool to_panel = !(s.focus && s.tab == kTabFiles);
        if (to_panel) s.tab = kTabFiles;
        panel_focus(to_panel);
        return true;
    }
    if (!s.open || !s.focus) return false;

    if (s.input != Side::kNoInput) {
        switch (k.key) {
            case SDLK_RETURN:
            case SDLK_KP_ENTER: panel_commit_input(); return true;
            case SDLK_ESCAPE:
                s.input = Side::kNoInput;
                panel_input_back();
                break;
            case SDLK_BACKSPACE:
            case SDLK_DELETE:
                if (s.input_caret == s.input_from) {  // a character, back or forward
                    size_t& at = k.key == SDLK_BACKSPACE ? s.input_from : s.input_caret;
                    if (k.key == SDLK_BACKSPACE) {
                        while (at > 0 && is_cont(static_cast<u8>(s.input_text[at - 1]))) --at;
                        if (at > 0) --at;
                    } else if (at < s.input_text.size()) {
                        ++at;
                        while (at < s.input_text.size() && is_cont(static_cast<u8>(s.input_text[at]))) ++at;
                    }
                }
                s.input_put({});
                break;
            case SDLK_LEFT:
            case SDLK_RIGHT: {
                const bool left = k.key == SDLK_LEFT;
                size_t at = s.input_caret;
                if (s.input_caret != s.input_from && !shift) {  // the selection let go of, at its end that way
                    at = left ? std::min(s.input_caret, s.input_from) : std::max(s.input_caret, s.input_from);
                } else if (cmd) {
                    at = left ? 0 : s.input_text.size();
                } else if (left && at > 0) {
                    --at;
                    while (at > 0 && is_cont(static_cast<u8>(s.input_text[at]))) --at;
                } else if (!left && at < s.input_text.size()) {
                    ++at;
                    while (at < s.input_text.size() && is_cont(static_cast<u8>(s.input_text[at]))) ++at;
                }
                s.input_caret = at;
                if (!shift) s.input_from = at;
                break;
            }
            case SDLK_HOME:
            case SDLK_END:
                s.input_caret = k.key == SDLK_HOME ? 0 : s.input_text.size();
                if (!shift) s.input_from = s.input_caret;
                break;
            case SDLK_A:
                if (!cmd) return true;  // (typed: a letter)
                s.input_from = 0, s.input_caret = s.input_text.size();
                break;
            case SDLK_C:
            case SDLK_X:
                if (!cmd || shift || (k.mod & SDL_KMOD_ALT)) return !cmd;
                if (const size_t a = std::min(s.input_caret, s.input_from), b = std::max(s.input_caret, s.input_from); a != b) {
                    clip_set(s.input_text.substr(a, b - a));
                    if (k.key == SDLK_X) s.input_put({});
                }
                break;
            case SDLK_V: {  // (a name is one line)
                if (!cmd || shift || (k.mod & SDL_KMOD_ALT)) return !cmd;
                std::string put = clip_get();
                put.resize(std::min(put.find_first_of("\r\n"), put.size()));
                std::erase_if(put, [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; });
                const size_t room = Side::kNameMost - std::min(Side::kNameMost, s.input_text.size() - (std::max(s.input_caret, s.input_from) - std::min(s.input_caret, s.input_from)));
                if (put.size() > room) {
                    size_t cut = room;
                    while (cut > 0 && is_cont(static_cast<u8>(put[cut]))) --cut;
                    put.resize(cut);
                }
                if (!put.empty()) s.input_put(put);
                break;
            }
            case SDLK_Z:
            case SDLK_Y: return true;  // (the name's keys: not an undo in the file behind it)
            default: return !cmd;  // typing goes to the name; shortcuts still work
        }
        s.touch();
        dirty_ = true;
        return true;
    }
    if (PanelTab* t = s.shown(); t && t->key_first && t->key_first(k)) return true;  // (Git's: Esc there may mean "not this message", and letters are the message's)
    if (k.key == SDLK_ESCAPE) {
        panel_focus(false);
        return true;
    }
    if (k.key == SDLK_TAB && (k.mod & SDL_KMOD_CTRL)) {  // the panel's next tab, or with Shift the one before
        const std::vector<std::pair<u32, std::string>> all = panel_tab_list();
        size_t at = 0;
        for (size_t i = 0; i < all.size(); ++i)
            if (all[i].first == s.tab && (s.tab != s.plugin_tab() || all[i].second == panel_script_id_)) at = i;
        at = (at + (shift ? all.size() - 1 : 1)) % all.size();
        s.tab = all[at].first;
        panel_script_id_ = all[at].second;
        s.was_shown();
        s.touch();
        dirty_ = true;
        return true;
    }
    // Every list here also goes down and up with j and k, and to its top
    // and bottom with gg and G, as with Down, Up, Home and End. (Not while a
    // name or a message is typed: those took the keys above.)
    // (In the file tree, once a letter has started a name typed ahead, j, k
    // and g are letters of it too, for as long as it goes on.)
    const bool typing_ahead = s.tab == kTabFiles && !s.ahead.empty() && now_ns() - s.ahead_ns < kAheadNs;
    s.ahead_drop = false;
    if (!(k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT)) && !typing_ahead) {
        const bool g_before = s.g_pending;
        s.g_pending = false;
        SDL_KeyboardEvent to = k;
        to.mod = 0;
        // (Moved by j, k or g, the text the key brings is not typed ahead.)
        const auto moved = [&](SDL_Keycode to_key) {
            to.key = to_key;
            const bool r = panel_key(to);
            s.ahead_drop = true;
            return r;
        };
        switch (k.key) {
            case SDLK_J: return moved(SDLK_DOWN);
            case SDLK_K: return moved(SDLK_UP);
            case SDLK_G:
                if (!shift && !g_before) {
                    s.g_pending = true;
                    s.ahead_drop = true;
                    return true;
                }
                return moved(shift ? SDLK_END : SDLK_HOME);
            default: break;
        }
    }
    if (s.tab == s.plugin_tab()) return plugins().script_panel_key(panel_script_id_, k) || !cmd;
    if (PanelTab* t = s.shown(); t && t->key) return t->key(k) || !cmd;
    // Other shortcuts (save, quit, zoom) still reach the editor; plain keys
    // do not type into the text while the panel has the keyboard.
    return !cmd;
}

// Typed text while the panel has the keyboard. True if it was used.
bool App::panel_text(std::string_view text) {
    Side& s = *side_;
    if (!s.open || !s.focus) return false;
    if (s.tab == s.plugin_tab()) {
        if (std::exchange(s.ahead_drop, false)) return true;  // (j, k or g, which moved)
        plugins().script_panel_text(panel_script_id_, text);
        return true;
    }
    if (PanelTab* t = s.shown(); t && t->text) return t->text(text);
    if (s.name_typed(text)) dirty_ = true;
    return true;
}

// Type-ahead in the file tree: the next row (round the end) whose name
// starts with the letters typed within a second of each other, either
// case. The same letter again goes on to the next row it starts.
void App::panel_type_ahead(std::string_view text) {
    Side& s = *side_;
    const u64 now = now_ns();
    if (s.ahead.empty() || now - s.ahead_ns >= kAheadNs) s.ahead.clear();
    s.ahead_ns = now;
    s.ahead += text;
    if (s.ahead.size() > 64) s.ahead.erase(0, s.ahead.size() - 64);
    const bool same = std::ranges::all_of(s.ahead, [&](char c) { return c == s.ahead[0]; });
    const std::string_view want = same ? std::string_view(s.ahead).substr(0, 1) : std::string_view(s.ahead);
    const std::vector<FileTree::Row>& rows = s.tree.rows();
    if (rows.empty()) return;
    const int at = row_of(rows, s.tree, s.selected), n = static_cast<int>(rows.size());
    const int from = at < 0 ? 0 : same ? at + 1 : at;  // (more letters: this row, if it still fits)
    for (int k = 0; k < n; ++k) {
        const int i = (from + k) % n;
        const std::string& name = rows[static_cast<size_t>(i)].node->name;
        if (name.size() >= want.size() && SDL_strncasecmp(name.c_str(), want.data(), want.size()) == 0) return panel_select(i);
    }
}

// The folder of the Files tab's row at a point of the window (a file's: the
// folder it is in; below the rows, the tree's own), for a file dropped
// there; "" when the point is not on the tab.
std::string App::panel_folder_at(float x, float y) {
    if (!side_) return {};
    Side& s = *side_;
    if (!s.open || s.tab != kTabFiles || !font_) return {};
    const int px = static_cast<int>(x * density_) - panel_x0(), py = static_cast<int>(y * density_) - panel_y0();
    if (px < 0 || px >= panel_px() || py < 0) return {};
    const int row = (py - look().pad_y) / font_->cell_h();
    const std::vector<FileTree::Row>& rows = s.tree.rows();
    const int index = row - static_cast<int>(kHeadRows) + static_cast<int>(s.top);
    if (row < static_cast<int>(kHeadRows) || index < 0 || index >= static_cast<int>(rows.size())) return s.tree.root();
    const FileTree::Node* n = rows[static_cast<size_t>(index)].node;
    const std::string path = s.tree.path_of(n);
    return n->dir ? path : parent_of(path);
}

bool App::panel_mouse_down(const SDL_MouseButtonEvent& b) {
    Side& s = *side_;
    if (!s.open) return false;
    // (In the panel's own pixels: it starts right of the tool strip, under the toolbar.)
    const int wx = static_cast<int>(b.x * density_), wy = static_cast<int>(b.y * density_);
    const int px = wx - panel_x0(), py = wy - panel_y0();
    const int cw = font_->cell_w(), ch = font_->cell_h(), width = panel_px();
    const Look l = look();

    // The few pixels either side of the panel's edge drag its width.
    if (b.button == SDL_BUTTON_LEFT && std::abs(px - width) <= std::max(3, static_cast<int>(3 * scale_))) {
        s.resizing = true;
        return true;
    }
    if (px >= width || px < 0 || py < 0) {
        if (s.focus && px >= width) panel_focus(false);
        return false;
    }
    if (b.button != SDL_BUTTON_LEFT && b.button != SDL_BUTTON_RIGHT) return true;
    s.focus = true;
    lsp().lsp_close(LspFeature::kPopAll);
    s.touch();
    dirty_ = true;
    if (s.input != Side::kNoInput) {
        // A click elsewhere finishes the name being typed. It is not also a
        // click on a row: that line had pushed the rows under it down by one.
        panel_commit_input();
        return true;
    }
    const int row = (py - l.pad_y) / ch, col = static_cast<int>(std::floor(static_cast<double>(px - l.edge) / cw));

    if (row == 0 && b.button == SDL_BUTTON_LEFT) {  // the tab bar: a tab is as wide as its rounded bar
        const int at = col + s.tab_scroll;
        const std::vector<std::pair<u32, std::string>> all = panel_tab_list();
        for (size_t t = 0; t < all.size() && t < s.tab_x.size(); ++t)
            if (at >= s.tab_x[t] - 1 && at <= s.tab_x[t] + s.tab_w[t]) s.tab = all[t].first, panel_script_id_ = all[t].second;
        s.was_shown();
        if (s.tab == s.plugin_tab()) plugins().script_panels_seen();
        return true;
    }
    if (s.tab == s.plugin_tab()) {
        plugins().script_panel_click(panel_script_id_, row, col, b);
        return true;
    }
    if (PanelTab* t = s.shown(); t && t->click) return t->click(row, col, b);
    return true;
}

// What was dragged from the tree (and the others chosen with it), let go
// over the tree: moved into the folder it was let go on (a file's: its
// folder), or with Option (Alt; off a Mac Ctrl too) held then copied into
// it. False if it was not let go over a row of the tree.
bool App::panel_drop(const std::string& path, float x, float y) {
    Side& s = *side_;
    if (!s.open || s.tab != kTabFiles) return false;
    const int px = static_cast<int>(x * density_) - panel_x0(), py = static_cast<int>(y * density_) - panel_y0();
    if (px >= panel_px() || px < 0) return false;
    const std::vector<FileTree::Row>& rows = s.tree.rows();
    const int row = (py - look().pad_y) / font_->cell_h();
    const int index = row - static_cast<int>(kHeadRows) + static_cast<int>(s.top);
    FileTree::Node* into = nullptr;
    if (row >= static_cast<int>(kHeadRows) && index >= 0 && index < static_cast<int>(rows.size())) {
        FileTree::Node* n = rows[static_cast<size_t>(index)].node;
        into = n->dir ? n : n->parent;
    } else if (row >= static_cast<int>(kHeadRows)) {
        into = s.tree.find(s.tree.root());  // (below the last row: the top folder)
    }
    if (!into) return true;
    std::vector<std::string> moving = std::ranges::find(s.chosen, path) != s.chosen.end() ? s.chosen : std::vector<std::string>{path};
    const std::string dest = s.tree.path_of(into), into_name = into->name;
    if (SDL_GetModState() & (kCtrlShared ? SDL_KMOD_ALT | SDL_KMOD_CTRL : SDL_KMOD_ALT)) return panel_copy(moving, dest), true;
    std::vector<std::pair<std::string, std::string>> asked;
    for (const std::string& from : moving)
        if (parent_of(from) != dest) asked.emplace_back(from, path_join(dest, path_base(from)));
    lsp().lsp_files_moving(asked, [this, moving, dest, into_name] { panel_move(moving, dest, into_name); });  // (the language servers asked of it first)
    return true;
}

// Files and folders of the tree moved into its folder `dest`.
void App::panel_move(const std::vector<std::string>& moving, const std::string& dest, const std::string& into_name) {
    Side& s = *side_;
    // Each that can be moved is; those that cannot are said in one notice
    // (with how many were, when some were).
    std::vector<std::string> failed;
    std::vector<std::pair<std::string, std::string>> done;  // (those on this machine; another's come when they are done there: sync_panel)
    std::vector<std::pair<std::string, std::string>> across;  // (those to another disk)
    size_t moved = 0;
    for (const std::string& from : moving) {
        FileTree::Node* node = s.tree.find(from);
        FileTree::Node* into = s.tree.find(dest);
        if (!node || !into || node == into || parent_of(from) == dest) continue;
        // (One in a folder chosen with it goes with that folder, where it is in it.)
        if (std::ranges::any_of(moving, [&](const std::string& other) { return path_within(from, other); })) continue;
        std::string err;
        if (bool far = false; !s.tree.move(node, into, &err, &far)) {
            if (far) across.emplace_back(from, path_join(dest, path_base(from)));
            else if (!err.empty()) failed.push_back(std::move(err));
            continue;
        }
        ++moved;
        const std::string to = path_join(dest, path_base(from));
        renamed_on_disk(from, to);  // (an open file, or one in a folder moved, follows it)
        if (!is_remote(from)) done.emplace_back(from, to);
        if (s.selected == from) s.selected = to;
    }
    s.chosen.clear();
    if (!done.empty()) panel_moved(std::move(done), "the move in the file tree");
    if (!across.empty()) panel_move_far(std::move(across), "the move in the file tree");
    if (!failed.empty()) {
        std::string say = moved ? std::to_string(moved) + " of " + std::to_string(moved + failed.size()) + " moved into " + into_name + "; not moved:" : "";
        for (const std::string& why : failed) say += (say.empty() ? "" : "\n") + why;
        tell(SDL_MESSAGEBOX_ERROR, say.c_str());
    }
    s.touch();
    dirty_ = true;
}

// To another disk, which a rename does not reach: each copied there and
// then deleted here, on a thread, and what is open of it follows once it is there.
void App::panel_move_far(std::vector<std::pair<std::string, std::string>> moves, const std::string& what) {
    ++panel_copies_;
    const std::string named = moves.size() == 1 ? base_name(moves[0].first) : std::to_string(moves.size()) + " files and folders";
    notify("Moving " + named + " to another disk\xE2\x80\xA6");
    copy_thread([this, moves = std::move(moves), what, named](std::stop_token stop) {
        std::vector<std::pair<std::string, std::string>> done;
        std::string failed;
        for (const auto& [from, to] : moves) {
            std::string why;
            if (stop.stop_requested()) break;
            if (move_across(from, to, &why, stop)) done.emplace_back(from, to);
            else failed += (failed.empty() ? "" : "\n") + ("cannot move \"" + base_name(from) + "\": " + why);
        }
        main_.post([this, moves, done = std::move(done), failed = std::move(failed), what, named] {
            Side& s = *side_;
            --panel_copies_;
            for (const auto& [from, to] : done) {
                renamed_on_disk(from, to);
                if (s.selected == from) s.selected = to;
            }
            for (const auto& [from, to] : moves)
                for (const std::string& dir : {parent_of(from), parent_of(to)})
                    if (FileTree::Node* n = s.tree.find(dir)) s.tree.refresh(n);
            if (!done.empty()) panel_moved(done, what);
            if (failed.empty()) notify("Moved " + named + " to " + tilde_path(parent_of(moves[0].second)));
            else tell(SDL_MESSAGEBOX_ERROR, failed.c_str());
            s.touch();
            dirty_ = true;
        });
    });
}

// Files and folders copied into the folder `dest`, on a thread: under their
// own names where those are free there, else numbered ("a (2).txt"). A
// change to files that "Undo the last change to files" takes back.
void App::panel_copy(const std::vector<std::string>& from, const std::string& dest, bool open) {
    Side& s = *side_;
    if (const FileTree::Node* into = s.tree.find(dest); tree_address(dest) || (into && into->archive)) return notify(tree_label(dest) + " is only to read", 1);
    std::vector<std::string> copying;
    bool unsaved = false;
    for (const std::string& path : from) {
        // (One in a folder chosen with it goes with that folder, where it is in it.)
        if (std::ranges::any_of(from, [&](const std::string& other) { return other != path && path_within(path, other); })) continue;
        if (const FileTree::Node* n = s.tree.find(path); tree_address(path) || (n && n->archive == 2)) return notify(base_name(path) + " is in an archive or a commit: Extract to\xE2\x80\xA6 takes it out", 1);
        if (dest == path || path_within(dest, path)) return notify("\"" + base_name(path) + "\" cannot be copied into itself", 1);
        copying.push_back(path);
        for (const std::unique_ptr<Pane>& p : panes_)
            for (const std::shared_ptr<Doc>& d : p->docs)
                if (const std::string file = !d->ed.path.empty() && d->ed.modified() ? full_path(d->ed.path) : std::string(); !file.empty()) unsaved = unsaved || file == path || path_within(file, path);
    }
    if (copying.empty()) return;
    s.chosen.clear();
    ++panel_copies_;
    copy_thread([this, copying = std::move(copying), dest, open, unsaved](std::stop_token stop) {
        FileTx tx{"the copy in the file tree", 0, {}};
        size_t left_out = 0;
        std::string failed;
        for (const std::string& path : copying) {
            const std::string base = base_name(path);
            std::string why, name = base;
            int kind = 0, taken = 0;
            bool ok = carry_there(path, &kind, &why, stop) && carry_there(path_join(dest, base), &taken, &why, stop);
            if (ok && !kind) ok = false, why = "it is not there any more";
            if (ok && taken) {
                // (A copy copied is the next one: "a (3).txt" from "a (2).txt", where a.txt is there.)
                int first = 0;
                const std::string plain = carry_unnumbered(base, kind == 2);
                const bool copy = !plain.empty() && carry_there(path_join(dest, plain), &first, &why, stop) && first == kind;
                name = carry_free(dest, copy ? plain : base, kind == 2, &why, stop);
                ok = !name.empty();
            }
            const std::string to = path_join(dest, name);
            if (ok && (is_remote(path) || is_remote(to))) {
                Carried done;
                ok = carry(path, to, &done, &why, stop);
                left_out += done.left_out;
            } else if (ok) {
                size_t left = 0;
                ok = copy_here(path, to, &left, &why, stop);
                left_out += left;
            }
            if (ok) tx.steps.push_back({FileStep::kCopy, path, to, {}, {}});
            else failed += (failed.empty() ? "" : "\n") + ("cannot copy \"" + base + "\": " + why);
            if (stop.stop_requested()) break;
        }
        main_.post([this, tx = std::move(tx), left_out, failed = std::move(failed), dest, open, unsaved] {
            Side& u = *side_;
            --panel_copies_;
            if (FileTree::Node* n = u.tree.find(dest)) u.tree.refresh(n);
            if (!tx.steps.empty()) {
                const FileStep first = tx.steps[0];
                const std::string base = base_name(first.path), name = base_name(first.to);
                std::string said = tx.steps.size() > 1 ? "Copied " + std::to_string(tx.steps.size()) + " files and folders" : "Copied " + base + (name == base ? "" : " as " + name);
                if (parent_of(first.path) != dest) said += " into " + tilde_path(dest);
                if (unsaved) said += " (as last saved, without the changes since)";
                if (left_out) said += "; left out: " + std::to_string(left_out) + (left_out == 1 ? " special file or link" : " special files or links");
                files_keep(FilesUndo{tx, {}, {}});
                u.selected = first.to;
                notify(said);
                if (open) open_path(first.to.c_str());
            }
            if (!failed.empty()) tell(SDL_MESSAGEBOX_ERROR, failed.c_str());
            u.touch();
            dirty_ = true;
        });
    });
}

void App::panel_duplicate(const std::string& path) {
    Side& s = *side_;
    // Several chosen (the one asked about among them): each beside itself, so in one folder's copies.
    std::vector<std::string> all = std::ranges::find(s.chosen, path) != s.chosen.end() ? s.chosen : std::vector<std::string>{path};
    std::vector<std::pair<std::string, std::vector<std::string>>> by_folder;
    for (const std::string& one : all) {
        const FileTree::Node* n = s.tree.find(one);
        if (!n || one == s.tree.root() || s.tree.is_extra(n)) continue;  // (a whole project is not copied beside itself)
        if (std::ranges::any_of(all, [&](const std::string& other) { return other != one && path_within(one, other); })) continue;
        const std::string dir = parent_of(one);
        auto it = std::ranges::find(by_folder, dir, &std::pair<std::string, std::vector<std::string>>::first);
        if (it == by_folder.end()) it = by_folder.insert(by_folder.end(), {dir, {}});
        it->second.push_back(one);
    }
    for (const auto& [dir, files] : by_folder) panel_copy(files, dir);
}

void App::file_duplicate() {
    const Side& s = *side_;
    if (s.open && s.focus && s.tab == kTabFiles && !s.selected.empty()) return panel_duplicate(s.selected);
    const std::string path = file_front();
    if (path.empty()) return;
    if (tree_address(path)) return notify(tree_label(path) + " is only to read", 1);
    if (!is_remote(path) && fs_kind(path) != 1) return notify(base_name(path) + " is not on disk yet: save it first", 1);
    panel_copy({path}, parent_of(path), true);
}

// True while the mouse is the panel's business (resizing, or over it).
bool App::panel_mouse_motion(const SDL_MouseMotionEvent& m) {
    Side& s = *side_;
    if (!s.open) return false;
    const int wx = static_cast<int>(m.x * density_), px = wx - panel_x0(), cw = font_->cell_w();
    if (s.resizing && !(m.state & SDL_BUTTON_LMASK)) s.resizing = false;  // (the button went up where this window did not see it)
    if (s.resizing) {
        const int cols = std::clamp((px - 2 * look().edge) / cw, 12, std::max(12, (px_w_ - 12 * cw) / cw));
        s.chosen_w = px_w_;
        if (cols != s.cols) {
            s.cols = cols;
            s.touch();
            pane_->cache_rev = ~0ull;
            dirty_ = true;
        }
        return true;
    }
    return px >= 0 && px < panel_px() && static_cast<int>(m.y * density_) >= panel_y0();
}

void App::panel_mouse_up() { side_->resizing = false; }

bool App::panel_wheel(const SDL_MouseWheelEvent& w) {
    Side& s = *side_;
    if (!s.open) return false;
    if (mouse_x_ < 0) return false;
    const int px = static_cast<int>(mouse_x_ * density_) - panel_x0(), py = static_cast<int>(mouse_y_ * density_) - panel_y0();
    if (px >= panel_px() || px < 0 || py < 0) return false;
    const int row = (py - look().pad_y) / font_->cell_h();
    if (row == 0) {
        // Over the tab bar either wheel direction slides the tabs.
        const float d = std::fabs(w.x) > std::fabs(w.y) ? w.x : -w.y;
        s.tab_scroll = std::clamp(s.tab_scroll + static_cast<int>(std::lround(d * 3)), 0, std::max(0, s.tabs_width - static_cast<int>(s.box.cols)));
    } else if (PanelTab* t = s.shown(); t && t->wheel) {
        t->wheel(w.y);
    }
    s.touch();
    dirty_ = true;
    return true;
}

// ---------------------------------------------------------------- drawing

// Adds the panel to a frame. Its cells are made again only when something
// they show has changed.
void App::panel_layout(int w, int h, FrameDesc& fd) {
    Side& s = *side_;
    (void)w;
    if (!s.open || fd.popup_count >= std::size(fd.popups)) return;
    const int ox = panel_x0(), oy = panel_y0();
    h = std::max(1, h - oy);
    const int cw = font_->cell_w(), ch = font_->cell_h();
    const Look lk = look();
    const int pad_x = lk.edge, pad_y = lk.pad_y, width = panel_px();
    const u32 cols = static_cast<u32>(std::max(1, (width - 2 * pad_x) / cw)), rows = static_cast<u32>(std::max(1, (h - 2 * pad_y) / ch));
    s.body_rows = rows > kHeadRows ? rows - kHeadRows : 0;

    if (s.file_as_given != pane_->doc->ed.path) {
        s.file_as_given = pane_->doc->ed.path;
        s.file_full = full_path(pane_->doc->ed.path);
    }
    const std::string& open_file = s.file_full;
    panel_reveal();
    std::erase_if(s.open_down, [this](const std::string& f) { return panel_open_down(f); });
    PanelTab* const shown = s.shown();
    if (shown && shown->frame) shown->frame();
    // (A tab may offer the program the build made: drawn again as that changes.)
    const std::string made = shown && shown->program ? build_program_seen() : std::string();
    const bool stale = made != s.drawn_made || s.drawn_state != s.state || s.drawn_tree != s.tree.generation() || s.drawn_font != font_->generation() ||
                       s.drawn_rows != rows || s.drawn_cols != cols || s.drawn_file != open_file ||
                       (shown && shown->gen && shown->gen() != shown->drawn) ||
                       (s.drawn_script != plugins().script_panels_gen());
    if (stale) {
        s.drawn_state = s.state;
        s.drawn_tree = s.tree.generation();
        s.drawn_font = font_->generation();
        s.drawn_rows = rows;
        s.drawn_cols = cols;
        s.drawn_file = open_file;
        for (PanelTab& t : s.tabs)
            if (t.gen) t.drawn = t.gen();
        s.drawn_made = made;
        s.drawn_script = plugins().script_panels_gen();
        TextBox& box = s.box;
        box.resize(cols, rows);
        Font& font = *font_;
        s.labels.clear();
        const bool ui_names = ui_ && studio_on();
        // A name: in the UI typeface in the studio frame, else in cells.
        auto name_at = [&](u32 r, u32 c, const std::string& text, u32 fits, Ink in) {
            if (ui_names) {
                s.labels.push_back({r, c, fits, text, in});
                return;
            }
            if (width_of(text) <= fits) put(box, font, r, c, text, in);
            else put(box, font, r, c, fit_text(text, fits), in);
        };
        // Words at a column, cut to `fits` columns: the column after them.
        auto words_at = [&](u32 r, u32 c, std::string_view text, Ink in, u32 fits) -> u32 {
            if (c >= cols || !fits) return c;
            if (!ui_names) return put(box, font, r, c, fit_text(text, fits), in);
            const int px = ui_->text_w(text, 13, (in.style & Font::kBold) != 0);
            s.labels.push_back({r, c, fits, std::string(text), in});
            return c + std::min(fits, static_cast<u32>((px + cw - 1) / cw));
        };
        auto icon_at = [&](u32 r, u32 c, UiIcon which, Ink in) { s.labels.push_back({r, c, 2, {}, in, static_cast<int>(which)}); };

        // The tabs, the one shown on a rounded bar. When their names do not
        // all fit, the others shrink to an icon (or a mark); when even that
        // is too wide they slide, the one shown is kept in view, and a mark
        // at either end says there are more.
        const int room = static_cast<int>(cols);
        // (A plugin's tab whose id is gone: Files.)
        if (s.tab == s.plugin_tab() && !plugins().script_panel_count(false)) s.tab = kTabFiles;
        const std::vector<std::pair<u32, std::string>> all = panel_tab_list();
        if (s.tab == s.plugin_tab() && std::ranges::find(all, std::pair<u32, std::string>{s.plugin_tab(), panel_script_id_}) == all.end()) s.tab = kTabFiles, panel_script_id_.clear();
        const u32 n_tabs = static_cast<u32>(all.size());
        u32 shown_tab = s.tab;
        for (u32 t = 0; t < n_tabs; ++t)
            if (all[t].first == s.tab && (s.tab != s.plugin_tab() || all[t].second == panel_script_id_)) shown_tab = t;
        // (Its place in the bar, and which of blit's own it is: the Notes window leaves some out.)
        auto own_tab = [&](u32 t) -> const PanelTab* { return all[t].first < s.plugin_tab() ? &s.tabs[all[t].first] : nullptr; };
        auto tab_name = [&](u32 t) { return own_tab(t) ? std::string(own_tab(t)->name) : plugins().script_panel_title(all[t].second); };
        // A plugin's tab shrunk: its icon if it is a character or two, else its first letter.
        auto tab_mark = [&](u32 t) {
            const std::string icon = plugins().script_panel_icon(all[t].second);
            if (!icon.empty() && width_of(icon) <= 2 && ui_icon_named(icon) < 0) return icon;
            const std::string name = tab_name(t);
            return name.empty() ? std::string("?") : std::string(utf8_head(name, 1));
        };
        int names = -2;
        for (u32 t = 0; t < n_tabs; ++t) names += static_cast<int>(width_of(tab_name(t))) + 2;
        const bool compact = names > room;
        bool icons = true;
        for (const PanelTab& t : s.tabs) icons = icons && font.has(t.icon);
        std::vector<std::string> labels(n_tabs);
        s.tab_x.assign(n_tabs, 0);
        s.tab_w.assign(n_tabs, 0);
        for (u32 t = 0, x = 0; t < n_tabs; ++t) {
            if (!compact) labels[t] = tab_name(t);
            else if (!own_tab(t)) labels[t] = t != shown_tab ? tab_mark(t) : tab_mark(t) + " " + tab_name(t);
            else if (t != shown_tab) labels[t] = icons ? utf8_of(own_tab(t)->icon) : std::string(own_tab(t)->mark);
            else labels[t] = icons ? utf8_of(own_tab(t)->icon) + " " + own_tab(t)->name : std::string(own_tab(t)->name);
            s.tab_x[t] = static_cast<int>(x);
            s.tab_w[t] = static_cast<int>(width_of(labels[t]));
            x += static_cast<u32>(s.tab_w[t]) + 2;
        }
        s.tabs_width = s.tab_x[n_tabs - 1] + s.tab_w[n_tabs - 1];
        if (shown_tab != s.tab_seen || cols != s.tab_cols) {  // (a cell to spare at either end, for the marks)
            s.tab_seen = shown_tab;
            s.tab_cols = cols;
            const int a0 = s.tab_x[shown_tab], a1 = a0 + s.tab_w[shown_tab];
            if (a0 - s.tab_scroll < 1) s.tab_scroll = a0 - 1;
            if (a1 - s.tab_scroll > room - 1) s.tab_scroll = a1 - room + 1;
        }
        s.tab_scroll = std::clamp(s.tab_scroll, 0, std::max(0, s.tabs_width - room));
        for (u32 t = 0; t < n_tabs; ++t) {
            const int at = s.tab_x[t] - s.tab_scroll, len = s.tab_w[t];
            if (at + len <= 0 || at >= room) continue;
            const Ink in = t == shown_tab ? ink::kAccentStrong : ink::kMuted;
            std::string_view label = labels[t];
            int col = at;
            if (compact && icons && own_tab(t)) {  // (the icon one cell wide, as the file tree's are)
                if (col >= 0) box.cells[static_cast<size_t>(col)] = (font.glyph(own_tab(t)->icon) & (Font::kWide - 1)) | (in.ink << kCellInkShift);
                label.remove_prefix(utf8_of(own_tab(t)->icon).size());
                ++col;
            }
            // (Cut at the left edge by whole characters.)
            while (col < 0 && !label.empty()) {
                const Decoded d = decode_utf8(reinterpret_cast<const u8*>(label.data()), label.size());
                col += static_cast<int>(cp_width(d.cp));
                label.remove_prefix(std::max<size_t>(d.len, 1));
            }
            if (!label.empty() && col < room) put(box, font, 0, static_cast<u32>(std::max(col, 0)), label, in);
            // The one shown on a rounded bar, and the one under the mouse on a fainter one.
            if (t == shown_tab || static_cast<int>(t) == s.hover_tab)
                for (int c = std::max(at - 1, 0); c <= at + len && c < room; ++c) box.cells[static_cast<size_t>(c)] |= t == shown_tab ? kCellSelected : kCellHover;
        }
        if (s.tab_scroll > 0) put(box, font, 0, 0, "\xE2\x80\xB9", ink::kMuted);  // a left-pointing mark
        if (s.tabs_width - s.tab_scroll > room) put(box, font, 0, cols - 1, "\xE2\x80\xBA", ink::kMuted);
        if (ui_names) std::fill(box.cells.begin(), box.cells.begin() + cols, 0u);  // (the studio frame's header is over them: its tool strip picks the tab)

        const bool nerd = font.has(0xE5FF) && font.has(0xE61D);  // the font brings file icons of its own
        auto icon = [&](u32 row, u32 col, const FileIcon& ic) {
            if (col + 2 > cols) return;
            u32* cell = box.cells.data() + static_cast<size_t>(row) * cols + col;
            if (nerd) {
                cell[0] = (font.glyph(ic.nerd) & (Font::kWide - 1)) | (ic.ink << kCellInkShift);
            } else {
                const u32 slot = font.icon(ic.drawn);
                cell[0] = slot | (ic.ink << kCellInkShift);
                cell[1] = (slot + 1) | (ic.ink << kCellInkShift);
            }
        };

        if (s.tab == s.plugin_tab()) {
            std::vector<ScriptIcon> script_icons;
            plugins().script_panel_draw(panel_script_id_, box, s.focus, ui_names ? &script_icons : nullptr);
            for (const ScriptIcon& i : script_icons) icon_at(i.row, i.col, static_cast<UiIcon>(i.icon), Ink{i.ink, 0});
        } else if (PanelTab* t = s.shown(); t && t->draw) {
            PanelDraw d{box, font, cols, rows, s.focus, ui_names, open_file, name_at, words_at, icon_at, icon};
            t->draw(d);
        }
        // The row under the mouse, if there is something on it and it is not the selected one.
        if (s.hover_row >= static_cast<int>(kHeadRows) && s.hover_row < static_cast<int>(rows)) {
            u32* row = box.cells.data() + static_cast<size_t>(s.hover_row) * cols;
            bool any = false, selected = false;
            for (u32 c = 0; c < cols; ++c) any = any || row[c] != 0, selected = selected || (row[c] & kCellSelected);
            for (const Side::Label& l : s.labels) any = any || static_cast<int>(l.row) == s.hover_row;  // (the studio frame's words, not in the cells)
            if (any && !selected)
                for (u32 c = 0; c < cols; ++c) row[c] |= kCellHover;
        }
        // (A tab shrunk to its icon, under the mouse: its name, under it, over the row there.)
        if (compact && !ui_names && s.hover_tab >= 0 && s.hover_tab != static_cast<int>(shown_tab) && s.hover_tab < static_cast<int>(n_tabs) && rows > 1) {
            const std::string name = " " + tab_name(static_cast<u32>(s.hover_tab)) + " ";
            const int nw = static_cast<int>(width_of(name));
            if (nw <= room) {
                const int c0 = std::clamp(s.tab_x[s.hover_tab] - s.tab_scroll - 1, 0, room - nw);
                u32* row1 = box.cells.data() + cols;
                for (int c = c0; c < c0 + nw; ++c) row1[c] = 0;
                put(box, font, 1, static_cast<u32>(c0), name, ink::kText);
                for (int c = c0; c < c0 + nw; ++c) row1[c] |= kCellHover;
            }
        }
    }

    Popup& p = fd.popups[fd.popup_count++];
    p.x = ox;
    p.y = oy;
    p.w = width;
    p.h = h;
    p.pad_x = pad_x;
    p.pad_y = pad_y;
    p.cols = s.box.cols;
    p.rows = s.box.rows;
    p.cells = s.box.cells.data();
    paint_sites(p, s.box);
    p.border_px = 0;
    p.ui = true;  // (in the UI face, in the studio frame: App::ui_cells)
    p.code_from = s.box.code_rows();
    if (PanelTab* t = s.shown(); t && t->palette) {  // (its values each in their kind's ink)
        t->palette(s.values);
        p.palette = &s.values[0][0];
    }
    // A field typed into is a tone of its own: the text's background, where
    // that is not the panel's; else a little of the way to the text's colour.
    float apart = 0;
    for (int c = 0; c < 3; ++c) apart += std::fabs(theme_.bg[c] - theme_.popup_bg[c]);
    for (int c = 0; c < 3; ++c) s.tones[kFieldTone][c] = apart > 0.03f ? theme_.bg[c] : theme_.popup_bg[c] + (theme_.fg[c] - theme_.popup_bg[c]) * 0.05f;
    s.tones[kFieldTone][3] = 1;
    p.tones = &s.tones[0][0];
    // Lit rows and tabs are rounded bars that reach into the margin, to the
    // inset from the panel's edge; the panel casts a soft shadow on what is
    // beside it, and a line marks its edge.
    const int line = lk.hair;
    // (Its rows, those of words drawn over their cells too; its tabs, row 0, in the plain frame; and its edge, a few pixels either side.)
    paint_ground(fd, PaintPart::kPanel, {ox, oy, ox + width, oy + h}, "side panel");
    paint_rows(fd, PaintPart::kPanel, p, ch, "row");
    for (const Side::Label& l : s.labels) paint_hit(fd, PaintPart::kPanel, {ox, oy + pad_y + static_cast<int>(l.row) * ch, ox + width, oy + pad_y + static_cast<int>(l.row + 1) * ch}, "row", l.text);
    const int grip = std::max(3, static_cast<int>(3 * scale_));
    paint_hit(fd, PaintPart::kPanel, {ox + width - grip, oy, ox + width + grip + 1, oy + h}, "edge, which a drag moves");
    if (lk.pill > 0) {
        p.pill = lk.pill;
        p.pill_dx = static_cast<float>(line);
        p.pill_dy = std::round(0.5f * scale_);
        p.pill_out = std::max(0.0f, static_cast<float>(pad_x - lk.inset));
    }
    if (lk.shadow > 0 && !studio_on()) {  // (in the studio frame the panel is docked: flat, a line at its edge)
        p.shadow = std::round(lk.shadow * 0.55f);
        p.shadow_dx = std::round(p.shadow * 0.3f);
        p.shadow_alpha = 0.7f;
    }
    if (fd.popup_count < std::size(fd.popups)) {
        Popup& edge = fd.popups[fd.popup_count++];
        edge.x = ox + width - line;
        edge.y = oy;
        edge.w = line;
        edge.h = h;
        edge.cols = edge.rows = 1;
        edge.pad_x = edge.w;  // no cell shows: the box is all margin, in the border's colour
        edge.cells = &kNoCell;
        edge.border_px = 0;
        edge.bg = theme_.popup_border;
    }
    if (ui_ && studio_on() && !s.labels.empty()) {
        UiPaint& ui = *ui_;
        ui.over_popups();
        ui.clip(ox, oy, ox + width - line, oy + h);
        const float size = 13;
        const int icon_px = std::min(ch, static_cast<int>(std::lround(14 * scale_)));
        for (const Side::Label& l : s.labels) {
            const int x = ox + pad_x + static_cast<int>(l.col) * cw, y = oy + pad_y + static_cast<int>(l.row) * ch;
            if (l.icon >= 0) {
                const int is = l.icon == static_cast<int>(UiIcon::kChevronDown) || l.icon == static_cast<int>(UiIcon::kChevronRight) ? icon_px * 3 / 4 : icon_px;
                ui.icon(static_cast<UiIcon>(l.icon), x + (static_cast<int>(l.most) * cw - is) / 2, y + (ch - is) / 2, is, theme_.palette[l.in.ink]);
                continue;
            }
            ui.text(x, y, ch, l.text, size, theme_.palette[l.in.ink], (l.in.style & Font::kBold) != 0, static_cast<int>(l.most) * cw);
        }
        ui.unclip();
    }
    if (s.tab == s.plugin_tab()) {  // (its plots, over their cells)
        const int clip[4] = {ox, oy, ox + width - line, oy + h};
        plugins().script_panel_pictures(panel_script_id_, fd, ox + pad_x, oy + pad_y, cw, ch, clip);
    }
    if (PanelTab* t = s.shown(); t && t->paint) t->paint(ox, oy + pad_y + ch, width - line, h - pad_y - ch, s.focus);
}

// ---------------------------------------------------------------- a tab drawn as a tool tab

// An area's tab by its name (nullptr: none, one with no rows of its own,
// or the file tree, whose rows are the panel's: its scroll and its height).
App::PanelTab* App::panel_tab_of(std::string_view name) {
    for (size_t i = 0; i < side_->tabs.size(); ++i)
        if (side_->tabs[i].name == name) return side_->tabs[i].draw && i != kTabFiles ? &side_->tabs[i] : nullptr;
    return nullptr;
}

// Its rows drawn into a tool tab's box (appreference.cpp), as the panel
// draws them but every word in cells (no UI typeface: a split's tab is not
// the studio frame's header). Row 0, the panel's tab bar, is left blank.
void App::panel_tool_draw(PanelTab& t, TextBox& box, bool focus) {
    Font& font = *font_;
    const u32 cols = box.cols;
    if (t.frame) t.frame();
    auto name_at = [&](u32 r, u32 c, const std::string& text, u32 fits, Ink in) { put(box, font, r, c, width_of(text) <= fits ? text : fit_text(text, fits), in); };
    auto words_at = [&](u32 r, u32 c, std::string_view text, Ink in, u32 fits) -> u32 { return c >= cols || !fits ? c : put(box, font, r, c, fit_text(text, fits), in); };
    auto icon_at = [](u32, u32, UiIcon, Ink) {};  // (the studio frame's icons: words alone here)
    const bool nerd = font.has(0xE5FF) && font.has(0xE61D);
    auto icon = [&](u32 row, u32 col, const FileIcon& ic) {
        if (col + 2 > cols || row >= box.rows) return;
        u32* cell = box.cells.data() + static_cast<size_t>(row) * cols + col;
        if (nerd) {
            cell[0] = (font.glyph(ic.nerd) & (Font::kWide - 1)) | (ic.ink << kCellInkShift);
        } else {
            const u32 slot = font.icon(ic.drawn);
            cell[0] = slot | (ic.ink << kCellInkShift);
            cell[1] = (slot + 1) | (ic.ink << kCellInkShift);
        }
    };
    const std::string& open_file = side_->file_full;
    PanelDraw d{box, font, cols, box.rows, focus, false, open_file, name_at, words_at, icon_at, icon};
    t.draw(d);
    if (box.rows > 0) std::fill(box.cells.begin(), box.cells.begin() + cols, 0u);  // (no tab bar here: the split's own names it)
}

// The box a tool tab is drawn in: as the panel's, its fields' tone and (a
// tab that shows values) its palette; `tones` and `values` are kept by the
// caller for as long as the frame is drawn.
void App::panel_tool_look(const PanelTab& t, Popup& p, float (&tones)[8][4], float (&values)[32][4]) {
    float apart = 0;
    for (int c = 0; c < 3; ++c) apart += std::fabs(theme_.bg[c] - theme_.popup_bg[c]);
    for (int c = 0; c < 3; ++c) tones[kFieldTone][c] = apart > 0.03f ? theme_.bg[c] : theme_.popup_bg[c] + (theme_.fg[c] - theme_.popup_bg[c]) * 0.05f;
    tones[kFieldTone][3] = 1;
    p.tones = &tones[0][0];
    if (t.palette) {
        t.palette(values);
        p.palette = &values[0][0];
    }
    const Look lk = look();
    if (lk.pill > 0) {
        p.pill = lk.pill;
        p.pill_dx = static_cast<float>(lk.hair);
        p.pill_dy = std::round(0.5f * scale_);
    }
}

// The menu a right click on the tree opens (or Shift+F10): what is done
// to the file or folder, then the plugins' items (blit.menu.context "tree").
void App::panel_menu_open(const std::string& target, int x, int y) {
    Side& s = *side_;
    s.menu_target = target;
    std::vector<ContextItem> items;
    const FileTree::Node* node = s.tree.find(target);
    const bool read = tree_address(target);  // (in a commit or an image: only what looks at it)
    // (As they are now: init.lua's blit.keys may have moved New file, or taken one of the tree's.)
    auto menu_key = [this](u32 i) {
        if (i == kMenuNewFile) return command_keys_now("New file");
        const MenuKey& k = kMenuKeys[i];
        return !font_ || !*k.text || command_key_moved(k.chord) ? std::string() : key_symbols(k.text, *font_);
    };
    for (u32 i = 0; i < kMenuCount; ++i) {
        if (read && (i == kMenuNewFile || i == kMenuNewFolder || i == kMenuRename || i == kMenuDuplicate || i == kMenuTrash || i == kMenuSetRoot || i == kMenuReveal)) continue;
        if (i == kMenuDuplicate && (!node || node->archive == 2 || node == s.tree.find(s.tree.root()) || s.tree.is_extra(node))) continue;  // (a whole project is not copied beside itself)
        if (i == kMenuOpenOut && (read || !node || node->dir || is_remote(target))) continue;  // (a file here)
        if (i == kMenuInside && !(node && !node->dir && (is_archive_name(target) || (is_remote(target) && !tree_here(target)) || binary().opens(target)))) continue;  // (elsewhere it is not read to know)
        items.push_back({i == kMenuTrash && !FileTree::has_trash() ? "Delete" : kMenu[i], menu_key(i), [this, i] { panel_menu_do(i); }});
    }
    if (node && node->dir && (is_remote(target) ? data_kind(target) == DataKind::kArrays : is_array_folder(target)))  // (a Zarr store)
        items.push_back({"Open its arrays", {}, [this, target] { tables().arrays_open(target); }, {}, kFitHere, "the folder holds arrays"});
    if (node && node->dir && uftrace_folder_of(target) == target)  // (a uftrace recording)
        items.push_back({"Open its trace", {}, [this, target] { profiling().trace_open(target); }, {}, kFitHere, "the folder is a recording"});
    std::vector<ContextItem> more = plugins().script_context("tree", {{"path", target}, {"dir", node && node->dir}, {"root", s.tree.root()}});
    if (!more.empty()) {
        items.push_back({});
        for (ContextItem& m : more) items.push_back(std::move(m));
    }
    s.touch();
    plugins().context_open("tree", x, y, std::move(items));
}

// Notes what of the panel the mouse is over (px < 0: nothing): one of its
// tabs, or a row. True if that changed.
bool App::panel_hover(int px, int py) {
    Side& s = *side_;
    int row = -1, tab = -1;
    if (px >= 0) px -= panel_x0(), py -= panel_y0();
    if (s.open && px >= 0 && py >= 0 && px < panel_px() && !plugins().context_is({}) && !s.resizing && font_) {
        const Look l = look();
        const int cw = font_->cell_w(), ch = font_->cell_h();
        const int r = (py - l.pad_y) / ch, col = static_cast<int>(std::floor(static_cast<double>(px - l.edge) / cw));
        if (py >= l.pad_y && r == 0) {
            const int at = col + s.tab_scroll;
            for (size_t t = 0; t < s.tab_x.size(); ++t)
                if (at >= s.tab_x[t] - 1 && at <= s.tab_x[t] + s.tab_w[t]) tab = static_cast<int>(t);
        } else if (py >= l.pad_y && r >= static_cast<int>(kHeadRows)) {
            row = r;
        }
    }
    if (row == s.hover_row && tab == s.hover_tab) return false;
    s.hover_row = row;
    s.hover_tab = tab;
    s.touch();
    return true;
}

}  // namespace blit

namespace blit {

i64 App::problem_picked() const {
    const Side& s = *side_;
    if (!s.open || !s.focus || static_cast<int>(s.tab) != panel_tab_numbered("Problems") || s.problem_note >= 0 || s.problem >= builds().build_problems().size()) return -1;
    return s.problem;
}

const std::vector<ProblemFile>& App::problem_files() {
    Side& s = *side_;
    const std::vector<ProblemFile>& all = lsp_->problems();
    Side::Filtered& f = s.filtered;
    if (const Doc& d = *pane_->doc; server_text_doc(d) || (!d.term && !d.ed.path.empty())) {
        if (s.text_front != d.id || !s.text_front_path.ends_with(path_base(d.ed.path))) s.text_front_path = d.ed.path.empty() ? std::string() : full_path(d.ed.path);
        s.text_front = d.id;
    }
    const bool was_on = f.by.on(), on = s.problem_filter.on();
    if (!was_on && !on) return all;
    const std::vector<BuildProblem>& bp = builds().build_problems();
    const u64 lsp_gen = lsp_->problems_generation(), build_gen = build_counts_.prob_gen;
    const bool same_problems = f.lsp_gen == lsp_gen && f.build_gen == build_gen && f.builds == bp.size();
    const bool same_file = !s.problem_filter.here || (f.front == s.text_front && f.front_path == s.text_front_path);
    if (was_on && on && f.by == s.problem_filter && same_problems && same_file) return f.files;
    // (The one picked stays so while the problems are the same: what is
    // listed is numbered from its first.)
    std::optional<u64> picked;
    if ((!was_on || same_problems) && s.problem < bp.size() + count_problems(was_on ? f.files : all)) picked = problem_key(bp, was_on ? f.files : all, s.problem);
    f.by = s.problem_filter;
    f.lsp_gen = lsp_gen, f.build_gen = build_gen, f.builds = bp.size();
    f.front = s.text_front, f.front_path = s.text_front_path;
    f.hidden = 0;
    f.built.clear();
    f.files.clear();
    if (on) {
        f.built.reserve(bp.size());
        for (const BuildProblem& p : bp) {
            f.built.push_back(f.by.shows(p.severity, problem_rule_of(p.code, p.message), !p.path.empty() && p.path == f.front_path));
            f.hidden += !f.built.back();
        }
        for (const ProblemFile& file : all) {
            const bool in_front = file.key ? file.key == f.front : file.path == f.front_path;
            ProblemFile left{file.path, file.key, {}};
            for (const ProblemFile::Item& x : file.items) {
                if (f.by.shows(x.severity, problem_rule_of(x.code, x.message), in_front)) left.items.push_back(x);
                else ++f.hidden;
            }
            if (!left.items.empty()) f.files.push_back(std::move(left));
        }
    }
    const std::vector<ProblemFile>& now = on ? f.files : all;
    if (picked) {
        const ProblemView view = s.problem_view();
        const u32 n = static_cast<u32>(bp.size() + count_problems(now));
        u32 i = 0;
        while (i < n && !((i >= bp.size() || view.shows(i)) && problem_key(bp, now, i) == *picked)) ++i;
        if (i == n) s.problem_note = -1;
        s.problem = i == n ? 0 : i;  // (none such: the first listed, once drawn)
    }
    return now;
}

void App::problems_filter(const ProblemFilter& f) {
    Side& s = *side_;
    s.problem_filter = f;
    (void)problem_files();
    s.problem_show = true;
    s.touch();
    dirty_ = true;
    if (!f.on()) return notify("Showing every problem");
    notify("Problems: " + f.said() + (s.filtered.hidden ? "; " + std::to_string(s.filtered.hidden) + " left out" : ""));
}

void App::problems_filter_severity(u8 most) {
    ProblemFilter f = side_->problem_filter;
    f.most = most;
    problems_filter(f);
}

i64 App::problem_at_hand() {
    const Side& s = *side_;
    const std::vector<BuildProblem>& bp = builds().build_problems();
    const std::vector<ProblemFile>& files = problem_files();
    const ProblemView view = s.problem_view();
    const size_t n = bp.size() + count_problems(files);
    const auto listed = [&](size_t i) { return i < n && (i >= bp.size() || view.shows(static_cast<u32>(i))); };
    if (!(s.open && s.focus && static_cast<int>(s.tab) == panel_tab_numbered("Problems")) && !pane_->doc->term) {
        const Doc& d = *pane_->doc;
        const u64 line = d.ed.buf.line_of(d.ed.cursor());
        const std::string path = d.ed.path.empty() ? std::string() : full_path(d.ed.path);
        for (size_t i = 0; i < bp.size(); ++i)
            if (!path.empty() && bp[i].path == path && bp[i].line == line + 1 && view.shows(static_cast<u32>(i))) return static_cast<i64>(i);
        size_t at = bp.size();
        for (const ProblemFile& f : files)
            for (const ProblemFile::Item& x : f.items) {
                if ((f.key ? f.key == d.id : f.path == path) && x.line == line) return static_cast<i64>(at);
                ++at;
            }
    }
    if (listed(s.problem)) return s.problem;
    for (size_t i = 0; i < n; ++i)
        if (listed(i)) return static_cast<i64>(i);
    return -1;
}

std::string App::problem_rule(size_t i) {
    const std::vector<BuildProblem>& bp = builds().build_problems();
    if (i < bp.size()) return problem_rule_of(bp[i].code, bp[i].message);
    const ProblemFile* file = nullptr;
    const ProblemFile::Item* it = lsp_problem(problem_files(), i - bp.size(), &file);
    return it ? problem_rule_of(it->code, it->message) : std::string();
}

void App::problem_hide_rule() {
    const i64 i = problem_at_hand();
    if (i < 0) return notify("No problem to hide");
    ProblemFilter f = side_->problem_filter;
    if (!f.toggle(problem_rule(static_cast<size_t>(i)))) return notify("This problem has no rule's name or number to hide it by", 1);
    problems_filter(f);
}

void App::problem_copy() {
    const Side& s = *side_;
    const i64 i = problem_at_hand();
    if (i < 0) return notify("No problem to copy");
    const std::vector<BuildProblem>& bp = builds().build_problems();
    const std::vector<ProblemFile>& files = problem_files();
    const size_t at = static_cast<size_t>(i);
    std::string path, message;
    u32 line = 0, col = 0;
    bool utf16 = false;
    if (s.problem_note >= 0 && s.problem == at && s.focus && static_cast<size_t>(s.problem_note) < note_count(bp, files, at)) {
        const ProblemNote note = note_of(bp, files, at, static_cast<size_t>(s.problem_note));
        path = note.line ? *note.path : std::string(), line = note.line, col = note.col, message = *note.message, utf16 = note.utf16;
    } else if (at < bp.size()) {
        path = bp[at].path, line = bp[at].line, col = bp[at].col, message = bp[at].message;
    } else {
        const ProblemFile* file = nullptr;
        const ProblemFile::Item& it = *lsp_problem(files, at - bp.size(), &file);
        path = file->path, line = it.line + 1, col = it.col + 1, message = it.message, utf16 = it.utf16;
    }
    // (Columns are bytes, as compilers count: a file's that is not open are as its server has them.)
    if (std::string text; utf16 && col > 1 && !is_remote(path) && fs_kind(path) == 1 && fs_read(path, &text)) {
        std::string_view rest = text;
        for (u32 l = 1; l < line && !rest.empty(); ++l) rest.remove_prefix(std::min(rest.find('\n'), rest.size() - 1) + 1);
        col = static_cast<u32>(utf16_bytes(rest.substr(0, rest.find('\n')), col - 1)) + 1;
    }
    clip_set(problem_copied(path.empty() ? path : path_shown(path, true), line, col, message));
    notify("Copied the problem's place and message");
}

// The menu a right click on the Problems tab opens (or Shift+F10): what is
// picked copied, and what is left out.
void App::problem_menu(int x, int y) {
    const i64 i = problem_at_hand();
    const ProblemFilter f = side_->problem_filter;
    std::vector<ContextItem> items;
    if (i >= 0) {
        items.push_back({"Copy the message", font_ ? key_symbols("Cmd+C", *font_) : std::string(), [this] { problem_copy(); }});
        if (const std::string rule = problem_rule(static_cast<size_t>(i)); !rule.empty())
            items.push_back({"Hide " + rule, command_keys("Hide the problem's rule"), [this] { problem_hide_rule(); }});
        if (const std::vector<BuildProblem>& built = builds().build_problems(); static_cast<size_t>(i) < built.size() && (secrets().has(built[static_cast<size_t>(i)]) || vulns().has(built[static_cast<size_t>(i)]))) {
            constexpr const char* kAccept = "Accept the secret or the advisory\xE2\x80\xA6";
            items.push_back({"Accept it\xE2\x80\xA6", command_keys(kAccept), [this] { (void)command_run_named(kAccept); }});
        }
        items.push_back({});
    }
    const auto kind = [&](const char* label, u8 most) {
        if (f.most != most) items.push_back({label, {}, [this, most] { problems_filter_severity(most); }});
    };
    kind("Show errors only", ProblemFilter::kErrors);
    kind("Show errors and warnings", ProblemFilter::kWarnings);
    kind("Show every severity", ProblemFilter::kAll);
    items.push_back({f.here ? "Show every file's" : "Show this file's only", command_keys("Show only this file's problems, or every file's"), [this] {
                         ProblemFilter to = side_->problem_filter;
                         to.here = !to.here;
                         problems_filter(to);
                     }});
    if (!f.hidden.empty()) items.push_back({});
    for (size_t k = f.hidden.size() > 8 ? f.hidden.size() - 8 : 0; k < f.hidden.size(); ++k)  // (the last few)
        items.push_back({"Show " + f.hidden[k] + " again", {}, [this, rule = f.hidden[k]] {
                             ProblemFilter to = side_->problem_filter;
                             if (std::ranges::find(to.hidden, rule) != to.hidden.end()) (void)to.toggle(rule);
                             problems_filter(to);
                         }});
    if (f.on()) items.push_back({"Show every problem", command_keys("Show every problem again"), [this] { problems_filter({}); }});
    side_->touch();
    plugins().context_open("problems", x, y, std::move(items));
}

bool App::problem_built_shown(size_t i) const { return side_->problem_view().shows(static_cast<u32>(i)); }

std::string App::problems_kept() const { return side_->problem_filter.kept(); }

void App::problems_keep(const std::string& kept) {
    side_->problem_filter = ProblemFilter::read(kept);
    side_->touch();
}

void App::problems_merge_toggle() {
    Side& s = *side_;
    s.problems_merged = !s.problems_merged;
    s.problem_note = -1;
    s.touch();
    panel_show_problems();
    notify(s.problems_merged ? "Problems: the build's and the language servers' in one list, by file (each tagged with what said it)" : "Problems: by run, then the language servers'");
    dirty_ = true;
}

BLIT_COMMANDS(SidePanel, 500) {
    cmds.sent("Show or hide the side panel", also({key(SDLK_B, kP)}, {key(SDLK_B, kA)})).state = [this] { return panel_px() > 0 ? 1 : 0; };
    cmds.sent("Show Files", {key(SDLK_E, kP | kS)});
    cmds.tab("Show Problems", {key(SDLK_M, kP | kS)}, Commands::kProblems);
    cmds.tab("Show Git", {key(SDLK_G, ctl() | kS)}, Commands::kGit);
    cmds.tab("Show Profile", {key(SDLK_R, kP | kS)}, Commands::kProfile);
    cmds.own("Go to the next problem", {key(SDLK_F8)}, [this] { problem_step(1); });
    cmds.own("Go to the previous problem", {key(SDLK_F8, kS)}, [this] { problem_step(-1); });
    cmds.own("Merge the build's and the language servers' problems, or keep them apart", {}, [this] { problems_merge_toggle(); });
    cmds.own("Copy the problem's message", {}, [this] { problem_copy(); });
    cmds.own("Hide the problem's rule", {}, [this] { problem_hide_rule(); });
    cmds.own("Show fewer kinds of problems", {}, [this] {
        ProblemFilter f = side_->problem_filter;
        f.fewer();
        problems_filter(f);
    });
    cmds.own("Show only this file's problems, or every file's", {}, [this] {
        ProblemFilter f = side_->problem_filter;
        f.here = !f.here;
        problems_filter(f);
    });
    cmds.own("Show every problem again", {}, [this] { problems_filter({}); });
}

// The Files tab: the project folder's tree (and a name typed in it, for a
// new file or folder or a rename).
BLIT_PANEL(Files, 100) {
    tab.icon = 0xE5FF;  // (a folder)
    tab.mark = "F";
    tab.frame = [this] { panel_marks(); };
    tab.key_first = [this](const SDL_KeyboardEvent& k) {  // (Esc: what was chosen let go of, the selected row kept; then the editor's)
        Side& s = *side_;
        if (k.key != SDLK_ESCAPE || s.chosen.empty()) return false;
        s.chosen.clear();
        s.touch();
        dirty_ = true;
        return true;
    };
    tab.key = [this](const SDL_KeyboardEvent& k) {
        Side& s = *side_;
        [[maybe_unused]] const bool cmd = k.mod & kPrimaryMod, shift = k.mod & SDL_KMOD_SHIFT;
        const std::vector<FileTree::Row>& rows = s.tree.rows();
        const int at = row_of(rows, s.tree, s.selected), page = std::max(1, static_cast<int>(s.body_rows) - 1);
        FileTree::Node* node = at >= 0 ? rows[static_cast<size_t>(at)].node : nullptr;
        if (cmd && k.key == SDLK_UP) {  // the folder above the working directory
            s.menu_target = s.tree.root();
            panel_menu_do(kMenuParent);
            return true;
        }
        const int cw = font_->cell_w(), ch = font_->cell_h();
        switch (k.key) {
            case SDLK_UP: panel_select(at < 0 ? 0 : at - 1); return true;
            case SDLK_DOWN: panel_select(at + 1); return true;
            case SDLK_PAGEUP: panel_select(at - page); return true;
            case SDLK_PAGEDOWN: panel_select(std::max(at, 0) + page); return true;
            case SDLK_HOME: panel_select(0); return true;
            case SDLK_END: panel_select(static_cast<int>(rows.size()) - 1); return true;
            case SDLK_RIGHT:
                if (node && node->dir && !node->open) panel_activate(s.selected);
                else if (node && node->dir) panel_select(at + 1);
                return true;
            case SDLK_LEFT:
                if (node && node->dir && node->open) panel_activate(s.selected);
                else if (node && node->parent && !s.tree.path_of(node->parent).empty() && s.tree.path_of(node->parent) != s.tree.root())
                    panel_select(row_of(rows, s.tree, s.tree.path_of(node->parent)));
                return true;
            case SDLK_RETURN:
            case SDLK_KP_ENTER:
                if (node) panel_activate(s.selected);
                return true;
            case SDLK_F2:
                if (node) panel_begin_input(Side::kRename);
                return true;
            case SDLK_D:
                if (cmd && !shift && node) return panel_duplicate(s.selected), true;
                break;
            case SDLK_N:
                if (cmd) return panel_begin_input(shift ? Side::kNewFolder : Side::kNewFile), true;
                break;
            case SDLK_DELETE:
                if (node) panel_trash(s.selected);
                return true;
            case SDLK_BACKSPACE:
                if (cmd && node) panel_trash(s.selected);
                else if (!cmd && !s.selected.empty()) {  // (nothing selected: a new file or folder goes at the folder's top)
                    s.selected.clear();
                    s.chosen.clear();
                    notify("Nothing selected: a new file or folder goes at the top of the folder");
                    s.touch();
                    dirty_ = true;
                }
                return true;
            case SDLK_R:
                if (cmd) return s.tree.refresh(), true;
                break;
            case SDLK_F10:
            case SDLK_APPLICATION:  // the menu a right click opens, for the row chosen (Shift+F10, or the Menu key)
                if (k.key == SDLK_F10 && !shift) break;
                {
                    const int row = at >= 0 ? at - static_cast<int>(s.top) + static_cast<int>(kHeadRows) : static_cast<int>(kHeadRows);
                    panel_menu_open(node ? s.selected : s.tree.root(), panel_x0() + cw * 4, panel_y0() + std::max(0, row + 1) * ch + ch / 4);
                }
                return true;
            default: break;
        }
        // Other shortcuts (save, quit, zoom) still reach the editor; plain keys
        // do not type into the text while the panel has the keyboard.
        return !cmd;
    };
    tab.text = [this](std::string_view text) {
        Side& s = *side_;
        if (s.name_typed(text)) dirty_ = true;
        if (s.input == Side::kNoInput && !plugins().context_is("tree")) {
            if (std::exchange(s.ahead_drop, false)) return true;  // (j, k or g, which moved)
            panel_type_ahead(text);
        }
        return true;
    };
    tab.click = [this](int row, int col, const SDL_MouseButtonEvent& b) {
        Side& s = *side_;
        [[maybe_unused]] const int wx = static_cast<int>(b.x * density_), wy = static_cast<int>(b.y * density_);
        (void)col;
        const std::vector<FileTree::Row>& rows = s.tree.rows();
        const int index = row - static_cast<int>(kHeadRows) + static_cast<int>(s.top);
        const bool on_row = row >= static_cast<int>(kHeadRows) && index >= 0 && index < static_cast<int>(rows.size());
        if (b.button == SDL_BUTTON_RIGHT) {
            if (on_row) s.selected = s.tree.path_of(rows[static_cast<size_t>(index)].node);
            panel_menu_open(on_row ? s.selected : s.tree.root(), wx, wy);
            return true;
        }
        if (row == 1) {  // the working directory's line: choose another
            s.menu_target = s.tree.root();
            panel_menu_do(kMenuChoose);
            return true;
        }
        if (on_row) {
            const FileTree::Node* node = rows[static_cast<size_t>(index)].node;
            const std::string path = s.tree.path_of(node);
            const SDL_Keymod mods = SDL_GetModState();
            // Cmd+click: one more chosen (or one fewer); Shift+click: the rows
            // from the one selected to this one.
            if (mods & kPrimaryMod) {
                if (s.chosen.empty() && !s.selected.empty()) s.chosen.push_back(s.selected);
                if (const auto it = std::ranges::find(s.chosen, path); it == s.chosen.end()) {
                    s.chosen.push_back(path);
                    s.selected = path;
                } else {  // (one fewer: the last of the others selected; one left, just it)
                    s.chosen.erase(it);
                    if (!s.chosen.empty()) s.selected = s.chosen.back();
                    if (s.chosen.size() == 1) s.chosen.clear();
                }
                return true;
            }
            if ((mods & SDL_KMOD_SHIFT) && !s.selected.empty()) {
                const int from = row_of(rows, s.tree, s.selected);
                if (from >= 0) {
                    s.chosen.clear();
                    for (int k = std::min(from, index); k <= std::max(from, index); ++k) s.chosen.push_back(s.tree.path_of(rows[static_cast<size_t>(k)].node));
                    s.selected = path;
                    return true;
                }
            }
            if (std::ranges::find(s.chosen, path) == s.chosen.end()) s.chosen.clear();  // (a plain click on one of those chosen keeps them, to drag)
            s.selected = path;
            // A file is opened, a folder opened or closed, when the button
            // comes up, unless by then it has been dragged: off to a split (a
            // file), or onto a folder of the tree (moved or copied there: see panel_drop).
            drag_arm(kDragFile, 0, s.selected, b.x, b.y);
        }
        return true;
    };
    tab.wheel = [this](float dy) {
        Side& s = *side_;
        // (A name being typed for something new is one more row.)
        const size_t rows = s.tree.rows().size() + (s.input == Side::kNewFile || s.input == Side::kNewFolder ? 1 : 0);
        const i64 top = static_cast<i64>(s.top) - static_cast<i64>(std::lround(dy * 3));
        s.top = static_cast<u32>(std::clamp<i64>(top, 0, last_top(rows, s.body_rows)));
    };
    tab.draw = [this](PanelDraw& d) {
        Side& s = *side_;
        TextBox& box = d.box;
        Font& font = d.font;
        [[maybe_unused]] const u32 cols = d.cols, rows = d.rows;
        [[maybe_unused]] const bool ui_names = d.ui_names;
        [[maybe_unused]] const std::string& open_file = d.open_file;
        [[maybe_unused]] const auto& name_at = d.name_at;
        [[maybe_unused]] const auto& words_at = d.words_at;
        [[maybe_unused]] const auto& icon_at = d.icon_at;
        [[maybe_unused]] const auto& icon = d.icon;
        [[maybe_unused]] const int cw = font_->cell_w(), ch = font_->cell_h();
        // The working directory, then its tree.
        const std::string& root = s.tree.root();
        const size_t slash = root.find_last_of('/');
        if (ui_names) {
            std::error_code ec;
            std::string dir = is_remote(root) ? root : std::filesystem::absolute(root, ec).lexically_normal().string();  // ("." named by the folder it is)
            while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
            s.labels.push_back({1, 0, 2, {}, Ink{file_icon("", true, true).ink, 0}, static_cast<int>(UiIcon::kFolderOpen)});
            name_at(1, 3, dir.size() == 1 ? dir : dir.substr(dir.find_last_of('/') + 1), cols > 3 ? cols - 3 : 0, ink::kStrong);
        } else {
            icon(1, 0, file_icon("", true, true));
            name_at(1, 3, slash == std::string::npos || root.size() == 1 ? root : root.substr(slash + 1), cols > 3 ? cols - 3 : 0, ink::kStrong);
        }

        const std::vector<FileTree::Row>& tree_rows = s.tree.rows();
        // A name being typed for something new takes a line of its own,
        // right under the folder it will be in.
        int input_after = -2;  // -1: before the first row
        u32 input_depth = 0;
        if (s.input == Side::kNewFile || s.input == Side::kNewFolder) {
            input_after = row_of(tree_rows, s.tree, s.input_at);
            input_depth = input_after >= 0 ? tree_rows[static_cast<size_t>(input_after)].depth + 1 : 0;
        }
        s.top = std::min(s.top, last_top(tree_rows.size() + (input_after != -2 ? 1 : 0), s.body_rows));
        if (input_after == -1) s.top = 0;
        if (input_after >= 0) {  // keep that line, and the folder above it, in view
            const u32 after = static_cast<u32>(input_after);
            if (s.body_rows > 1 && after + 2 > s.top + s.body_rows) s.top = after + 2 - s.body_rows;
            s.top = std::min(s.top, after);
        }
        const int selected = row_of(tree_rows, s.tree, s.selected);
        auto input_line = [&](u32 r, u32 depth, bool folder) {
            const u32 c0 = depth * 2 + 2;
            icon(r, c0, file_icon(s.input_text, folder, false));
            const size_t a = std::min({s.input_caret, s.input_from, s.input_text.size()}), b = std::min(std::max(s.input_caret, s.input_from), s.input_text.size());
            const u32 at_a = box.put(font, r, c0 + 3, std::string_view(s.input_text).substr(0, a), 0);
            const u32 at_b = box.put(font, r, at_a, std::string_view(s.input_text).substr(a, b - a), 0);
            box.put(font, r, at_b, std::string_view(s.input_text).substr(b), 0);
            u32* cells = box.cells.data() + static_cast<size_t>(r) * cols;
            if (a < b) {
                for (u32 c = at_a; c < at_b && c < cols; ++c) cells[c] |= kCellSelected;  // (typing replaces it)
            } else if (at_a < cols) {
                cells[at_a] |= kCellSelected;  // where the next letter goes
            }
        };
        u32 r = kHeadRows;
        if (input_after == -1 && s.top == 0 && r < rows) input_line(r++, 0, s.input == Side::kNewFolder);
        // (The rows are told apart by their nodes: no path is put together for each.)
        auto node_of = [&](const std::string& path) -> const FileTree::Node* {
            const FileTree::Node* n = path.empty() ? nullptr : s.tree.find(path);
            return n && s.tree.path_of(n) == path ? n : nullptr;  // (that very path, not one that starts the same)
        };
        const FileTree::Node* const open_node = node_of(open_file);
        const FileTree::Node* const renamed = s.input == Side::kRename ? node_of(s.input_at) : nullptr;
        for (size_t i = s.top; i < tree_rows.size() && r < rows; ++i) {
            const FileTree::Node* n = tree_rows[i].node;
            const u32 depth = tree_rows[i].depth, c0 = depth * 2;
            if (renamed && n == renamed) {
                input_line(r, depth, n->dir);
            } else {
                const bool is_open = open_node && n == open_node;
                if (ui_names) {  // (the studio frame's: a chevron, and a folder or a page in the file's colour)
                    if (n->dir) s.labels.push_back({r, c0, 2, {}, ink::kMuted, static_cast<int>(n->open ? UiIcon::kChevronDown : UiIcon::kChevronRight)});
                    const FileIcon fi = file_icon(n->name, n->dir && n->archive != 1, n->open);
                    const UiIcon shape = n->dir && n->archive != 1 ? (n->open ? UiIcon::kFolderOpen : UiIcon::kFolder) : UiIcon::kFile;
                    s.labels.push_back({r, c0 + 2, 2, {}, Ink{fi.ink, 0}, static_cast<int>(shape)});
                } else {
                    if (n->dir) put(box, font, r, c0, n->open ? "\xE2\x96\xBE" : "\xE2\x96\xB8", ink::kMuted);  // a small triangle, down or right
                    icon(r, c0 + 2, file_icon(n->name, n->dir && n->archive != 1, n->open));  // (an archive: its own icon)
                }
                // Its marks at the right (a file's problems and git's
                // letter, a folder's dot), and dimmed if .gitignore
                // leaves it out (or a folder above it).
                bool dim = false;
                u32 marks_w = 0;
                const ScriptTreeDeco* deco = nullptr;  // (a plugin's: blit.tree.decorate)
                if (!s.marks.empty() || !s.ignored.empty() || plugins().script_tree_gen() > 1) {
                    const std::string path = s.tree.path_of(n);
                    const std::string top = s.ignored.empty() ? std::string() : s.tree.top_of(path);
                    for (std::string at = path; !dim && path_within(at, top); at = parent_of(at)) dim = s.ignored.contains(at);
                    deco = plugins().script_tree_deco(path);
                    const auto it = s.marks.find(path);
                    if (it != s.marks.end() || (deco && !deco->text.empty())) {
                        std::string count, letter;
                        Ink count_ink = ink::kError, letter_ink{};
                        if (it != s.marks.end()) {
                            const Side::Mark& m = it->second;
                            letter_ink = Ink{m.git_ink, 0};
                            if (n->dir) {
                                if (m.git) letter = std::string(1, m.git);
                                else if (m.rank) letter = font.can_draw(0x2022) ? "\xE2\x80\xA2" : "*", letter_ink = Ink{m.dot_ink, 0};
                            } else {
                                if (m.errors || m.warnings) count = std::to_string(m.errors ? m.errors : m.warnings), count_ink = m.errors ? ink::kError : ink::kWarning;
                                if (m.git) letter = std::string(1, m.git);
                            }
                        }
                        const std::string extra = deco ? deco->text : std::string();
                        const u32 extra_w = width_of(extra), own_w = width_of(count) + width_of(letter) + (!count.empty() && !letter.empty() ? 1 : 0);
                        marks_w = extra_w + own_w + (extra_w && own_w ? 1 : 0);
                        if (marks_w && cols > c0 + 5 + marks_w + 4) {
                            u32 c = cols - marks_w;
                            if (!extra.empty()) c = put(box, font, r, c, extra, Ink{deco->ink, deco->style}) + (own_w ? 1 : 0);
                            if (!count.empty()) c = put(box, font, r, c, count, count_ink) + (letter.empty() ? 0 : 1);
                            if (!letter.empty()) put(box, font, r, c, letter, letter_ink);
                        } else {
                            marks_w = 0;
                        }
                    }
                }
                const u32 fits = cols > c0 + 5 + (marks_w ? marks_w + 1 : 0) ? cols - c0 - 5 - (marks_w ? marks_w + 1 : 0) : 0;
                const bool top = s.tree.is_extra(n);  // (another of the session's folders: as the first's heading is)
                const Ink in = is_open ? ink::kAccentStrong : top ? ink::kStrong : deco && deco->name ? Ink{deco->name_ink, deco->name_style} : dim ? ink::kMuted : ink::kText;
                name_at(r, c0 + 5, n->name, fits, in);
                if (static_cast<int>(i) == selected) light_row(box, r, s.focus);
                else if (!s.chosen.empty() && std::ranges::find(s.chosen, s.tree.path_of(n)) != s.chosen.end()) light_row(box, r, false);
            }
            ++r;
            if (input_after == static_cast<int>(i) && r < rows) input_line(r++, input_depth, s.input == Side::kNewFolder);
        }
        if (tree_rows.empty() && s.input == Side::kNoInput && rows > kHeadRows)  // (or not read yet: another machine's may take a while)
            put(box, font, kHeadRows, 0, fit_text(tree_word(s.tree), cols), ink::kMuted);
    };
}

// The Problems tab: what the build and the language servers report.
BLIT_PANEL(Problems, 200) {
    tab.icon = 0xF071;  // (a warning)
    tab.mark = "!";
    tab.gen = [this] { return std::array<u64, 2>{lsp_->problems_generation(), build_counts_.prob_gen}; };
    tab.key = [this](const SDL_KeyboardEvent& k) {
        Side& s = *side_;
        [[maybe_unused]] const bool cmd = k.mod & kPrimaryMod, shift = k.mod & SDL_KMOD_SHIFT;
        // Up and Down go through the problems and the notes of those open;
        // as in the Files tab, Right opens a problem's notes (and, open,
        // goes to the first), Left goes from a note to its problem and
        // closes an open one.
        const std::vector<BuildProblem>& bp = builds().build_problems();
        const std::vector<ProblemFile>& files = problem_files();
        const u32 nb = static_cast<u32>(bp.size()), n = nb + static_cast<u32>(count_problems(files));
        const auto notes = [&](u32 i) { return static_cast<i32>(i < n ? note_count(bp, files, i) : 0); };
        const auto is_open = [&](u32 i) { return notes(i) > 0 && s.problem_open.contains(problem_key(bp, files, i)); };
        i32& note = s.problem_note;
        if (note >= 0 && (!is_open(s.problem) || note >= notes(s.problem))) note = -1;
        // (Up and Down go by the rows as listed: merged, or with a chain shut, not in the problems' own order.)
        const std::vector<ProblemRow> pr = problem_rows(builds().build_groups(), bp, files, s.problem_open, s.problem_view());
        const auto selectable = [](const ProblemRow& r) {
            return r.kind == ProblemRow::kBuild || r.kind == ProblemRow::kDiag || r.kind == ProblemRow::kNote || r.kind == ProblemRow::kMore;
        };
        const auto pick = [&](const ProblemRow& r) {
            s.problem = r.kind == ProblemRow::kDiag ? nb + r.index : r.index;
            note = r.kind == ProblemRow::kNote || r.kind == ProblemRow::kMore ? static_cast<i32>(r.sub) : -1;
        };
        const u32 at_row = n ? row_of_problem(pr, s.problem, nb, note) : 0;
        const bool on_more = at_row < pr.size() && pr[at_row].kind == ProblemRow::kMore;
        switch (k.key) {
            case SDLK_C:
                if (!cmd || shift) return !cmd;
                problem_copy();
                return true;
            case SDLK_F10:
            case SDLK_APPLICATION:  // the menu a right click opens (Shift+F10, or the Menu key)
                if (k.key == SDLK_F10 && !shift) return true;
                problem_menu(panel_x0() + font_->cell_w() * 4, panel_y0() + (std::max(0, static_cast<int>(at_row) - static_cast<int>(s.problem_top)) + static_cast<int>(kHeadRows) + 1) * font_->cell_h());
                return true;
            case SDLK_UP:
                for (u32 i = at_row; i-- > 0;)
                    if (selectable(pr[i])) {
                        pick(pr[i]);
                        break;
                    }
                break;
            case SDLK_DOWN:
                for (u32 i = at_row + 1; i < pr.size(); ++i)
                    if (selectable(pr[i])) {
                        pick(pr[i]);
                        break;
                    }
                break;
            case SDLK_HOME:
                for (const ProblemRow& r : pr)
                    if (selectable(r)) {
                        pick(r);
                        break;
                    }
                break;
            case SDLK_END:
                for (size_t i = pr.size(); i-- > 0;)
                    if (selectable(pr[i])) {
                        pick(pr[i]);
                        break;
                    }
                break;
            case SDLK_RIGHT:
                if (note >= 0 || !notes(s.problem)) return true;
                if (is_open(s.problem)) note = 0;
                else s.problem_open.insert(problem_key(bp, files, s.problem));
                break;
            case SDLK_LEFT:
                if (note >= 0) note = -1;
                else if (is_open(s.problem)) s.problem_open.erase(problem_key(bp, files, s.problem));
                break;
            case SDLK_RETURN:
            case SDLK_KP_ENTER:
                if (on_more) {  // (the chain shut: open)
                    s.problem_chain_open.insert(problem_key(bp, files, s.problem));
                    break;
                }
                if (note >= 0) {  // a note with a place: there
                    const ProblemNote it = note_of(bp, files, s.problem, static_cast<size_t>(note));
                    if (it.line) {
                        const std::string path = *it.path;
                        if (it.utf16 ? lsp().lsp_go_place(path, it.line - 1, it.col - 1, true) : go_to_place(path, it.line, it.col)) panel_focus(false);
                    }
                } else if (s.problem < nb) {
                    if (!valid_usage().row(s.problem)) builds().build_go(s.problem);  // (a Vulkan message with no place: the spec's statement of its VUID)
                    panel_focus(false);
                } else if (s.problem < n) {
                    lsp_go_problem(s.problem - nb);
                    panel_focus(false);
                }
                return true;
            default: return !cmd && k.key != SDLK_ESCAPE;  // (Esc in the drawer closes it: appdrawer.cpp)
        }
        s.problem_show = true;
        s.touch();
        dirty_ = true;
        return true;
    };
    tab.click = [this](int row, int col, const SDL_MouseButtonEvent& b) {
        Side& s = *side_;
        const std::vector<BuildProblem>& bp = builds().build_problems();
        const std::vector<ProblemFile>& files = problem_files();
        const std::vector<ProblemRow> pr = problem_rows(builds().build_groups(), bp, files, s.problem_open, s.problem_view());
        const u32 i = s.problem_top + static_cast<u32>(std::max(0, row - static_cast<int>(kHeadRows)));
        if (row >= static_cast<int>(kHeadRows) && i < pr.size()) {
            ProblemRow r = pr[i];
            if (r.kind == ProblemRow::kLspFile && i + 1 < pr.size()) r = pr[i + 1];  // (a file's row: its first)
            const u32 problem = r.kind == ProblemRow::kDiag ? static_cast<u32>(bp.size()) + r.index : r.index;
            if (b.button == SDL_BUTTON_RIGHT || r.kind == ProblemRow::kFilter) {  // the one there picked, and its menu
                if (r.kind == ProblemRow::kFile || r.kind == ProblemRow::kBuild || r.kind == ProblemRow::kDiag) s.problem = problem, s.problem_note = -1;
                if (r.kind == ProblemRow::kNote || r.kind == ProblemRow::kMore) s.problem = r.index, s.problem_note = static_cast<i32>(r.sub);
                problem_menu(static_cast<int>(b.x * density_), static_cast<int>(b.y * density_));
                return true;
            }
            if ((r.kind == ProblemRow::kBuild || r.kind == ProblemRow::kDiag) && col < 2 && note_count(bp, files, problem)) {  // its mark: its notes shown, or hidden
                const u64 key = problem_key(bp, files, problem);
                if (!s.problem_open.erase(key)) s.problem_open.insert(key);
                s.problem = problem;
                s.problem_note = -1;
            } else if (r.kind == ProblemRow::kMore) {  // a chain shut: open
                s.problem = r.index;
                s.problem_note = static_cast<i32>(r.sub);
                s.problem_chain_open.insert(problem_key(bp, files, r.index));
            } else if (r.kind == ProblemRow::kNote) {  // a note: picked, and its place gone to
                s.problem = r.index;
                s.problem_note = static_cast<i32>(r.sub);
                const ProblemNote it = note_of(bp, files, r.index, r.sub);
                if (it.line) {
                    const std::string path = *it.path;
                    if (it.utf16) lsp().lsp_go_place(path, it.line - 1, it.col - 1, true);
                    else go_to_place(path, it.line, it.col);
                }
            } else if (r.kind == ProblemRow::kFile || r.kind == ProblemRow::kBuild) {  // (a file's row: its first)
                if (!valid_usage().row(r.index)) builds().build_go(r.index);
            } else if (r.kind == ProblemRow::kDiag) {
                s.problem = static_cast<u32>(bp.size()) + r.index;
                s.problem_note = -1;
                lsp_go_problem(r.index);
            }
        } else if (b.button == SDL_BUTTON_RIGHT) {
            problem_menu(static_cast<int>(b.x * density_), static_cast<int>(b.y * density_));
        }
        return true;
    };
    tab.wheel = [this](float dy) {
        Side& s = *side_;
        const i64 top = static_cast<i64>(s.problem_top) - static_cast<i64>(std::lround(dy * 3));
        s.problem_top = static_cast<u32>(std::clamp<i64>(top, 0, problems_last_top(problem_rows(builds().build_groups(), builds().build_problems(), problem_files(), s.problem_open, s.problem_view()), builds().build_groups(), s.drawn_cols, s.body_rows)));
    };
    tab.draw = [this](PanelDraw& d) {
        Side& s = *side_;
        TextBox& box = d.box;
        Font& font = d.font;
        [[maybe_unused]] const u32 cols = d.cols, rows = d.rows;
        [[maybe_unused]] const bool ui_names = d.ui_names;
        [[maybe_unused]] const std::string& open_file = d.open_file;
        [[maybe_unused]] const auto& name_at = d.name_at;
        [[maybe_unused]] const auto& words_at = d.words_at;
        [[maybe_unused]] const auto& icon_at = d.icon_at;
        [[maybe_unused]] const auto& icon = d.icon;
        [[maybe_unused]] const int cw = font_->cell_w(), ch = font_->cell_h();
        // The build's problems, each open run's under its heading, across
        // files, then what the language servers report, across files too.
        const std::vector<BuildProblem>& bp = builds().build_problems();
        const std::vector<BuildGroup>& groups = builds().build_groups();
        const std::vector<ProblemFile>& files = problem_files();
        const size_t nl = count_problems(files);
        auto heading = [&](u32 r, const std::string& title, size_t n) {  // a name, and how many
            const std::string count = std::to_string(n);
            const u32 wide = static_cast<u32>(count.size()) + 1;  // (a digit in the interface's font can be wider than a cell)
            const u32 c = words_at(r, 0, title, ink::kHeading, cols > wide + 1 ? cols - wide - 1 : 0);
            return words_at(r, c + 1, count, ink::kMuted, wide);
        };
        auto lsp_heading = [&](u32 r) {
            if (nl) heading(r, "Problems", nl);
            else if (!lsp_->attached() && server_text_doc(*pane_->doc)) words_at(r, 0, "No language server for this file", ink::kMuted, cols);
            else words_at(r, 0, s.filtered.by.on() && s.filtered.hidden ? "No problems shown" : "No problems", ink::kMuted, cols);
        };
        // A run's heading: its name, how many, and how it goes (in the
        // error's ink when it failed). One that failed with no error
        // found says why under it, never "No problems" under a red
        // button.
        auto run_heading = [&](u32 r, const BuildGroup& g) {
            const u32 shown = s.problem_view().count(g);
            const std::string count = shown ? std::to_string(shown) : std::string();
            const u32 state = g.state.empty() ? 0 : std::min<u32>(width_of(g.state) + 3, cols / 2);  // (the name has the room it can)
            const u32 wide = static_cast<u32>(count.size()) + 1;
            const u32 name = cols > wide + 1 + state ? cols - wide - 1 - state : 1;
            u32 c = words_at(r, 0, g.title, ink::kHeading, name);
            if (!count.empty()) c = words_at(r, c + 1, count, ink::kMuted, wide);
            if (state && c + 4 < cols) c = words_at(r, c + 1, "\xC2\xB7 " + g.state, g.failed ? ink::kError : ink::kMuted, cols - c - 1);
            return c;
        };
        const std::vector<ProblemRow> pr = problem_rows(groups, bp, files, s.problem_open, s.problem_view());
        if (groups.empty()) lsp_heading(1);
        else run_heading(1, groups[0]);
        const u32 n = static_cast<u32>(bp.size() + nl);
        s.problem = n ? std::min(s.problem, n - 1) : 0;
        if (s.filtered.by.on() && !row_of_problem(pr, s.problem, bp.size()))  // (hidden: the first that is not)
            for (const ProblemRow& x : pr)
                if (x.kind == ProblemRow::kBuild || x.kind == ProblemRow::kDiag) {
                    s.problem = x.kind == ProblemRow::kDiag ? static_cast<u32>(bp.size()) + x.index : x.index;
                    break;
                }
        const bool picked_open = n && note_count(bp, files, s.problem) && s.problem_open.contains(problem_key(bp, files, s.problem));
        if (!picked_open || s.problem_note >= static_cast<i32>(note_count(bp, files, s.problem))) s.problem_note = -1;
        s.problem_top = std::min(s.problem_top, problems_last_top(pr, groups, cols, s.body_rows));
        if ((s.focus || s.problem_show) && n) {  // the chosen one stays in view (a file's first, with its file)
            u32 at = row_of_problem(pr, s.problem, bp.size(), s.problem_note);
            if (at > 0 && (pr[at - 1].kind == ProblemRow::kFile || pr[at - 1].kind == ProblemRow::kLspFile)) --at;
            if (at < s.problem_top) s.problem_top = at;
            const u32 bottom = row_of_problem(pr, s.problem, bp.size(), s.problem_note);
            if (s.body_rows > 0 && bottom >= s.problem_top + s.body_rows) s.problem_top = bottom - s.body_rows + 1;
        }
        // A problem with notes: a small triangle before it, right (shut) or down (open).
        auto mark = [&](u32 r, size_t i) {
            if (!note_count(bp, files, i)) return;
            const bool open = s.problem_open.contains(problem_key(bp, files, i));
            if (ui_names) icon_at(r, 0, open ? UiIcon::kChevronDown : UiIcon::kChevronRight, ink::kMuted);
            else put(box, font, r, 0, open ? "\xE2\x96\xBE" : "\xE2\x96\xB8", ink::kMuted);
        };
        s.problem_show = false;
        const std::string* root = panel_root();
        auto file_row = [&](u32 r, const std::string& path, bool open) {  // its icon, its name, and its folder
            if (path.empty()) {  // (the build's problems with no place: a Vulkan message's)
                words_at(r, 3, "No file", ink::kMuted, cols > 3 ? cols - 3 : 0);
                return;
            }
            const std::string shown = short_path(path, root);
            const size_t sl = shown.rfind('/');
            const std::string file = sl == std::string::npos ? shown : shown.substr(sl + 1);
            if (ui_names) icon_at(r, 0, UiIcon::kFile, Ink{file_icon(file, false, false).ink, 0});
            else icon(r, 0, file_icon(file, false, false));
            const u32 c = words_at(r, 3, file, open ? Ink{0, Font::kBold} : ink::kMuted, cols > 3 ? cols - 3 : 0);
            if (sl != std::string::npos && sl > 0 && c + 3 < cols) {
                if (ui_names) words_at(r, c + 1, shown.substr(0, sl), ink::kMuted, cols - c - 1);
                else put(box, font, r, c + 1, fit_text(shown.substr(0, sl), cols - c - 1, true), ink::kMuted);
            }
        };
        // The columns a tag at a row's end takes: in the interface's font its
        // words can be wider than as many cells ("make").
        const auto cells_of = [&](const std::string& text) {
            const u32 plain = static_cast<u32>(width_of(text));
            return ui_names ? std::max(plain, static_cast<u32>((ui_->text_w(text, 13, false) + cw - 1) / cw)) : plain;
        };
        u32 r = kHeadRows;
        for (size_t i = s.problem_top; i < pr.size() && r < rows; ++i, ++r) {
            const ProblemRow& row = pr[i];
            if (row.kind == ProblemRow::kFilter) {
                const std::string hides = std::to_string(s.filtered.hidden) + " hidden:";
                const u32 c = words_at(r, 0, hides, ink::kMuted, cols);
                words_at(r, c + 1, s.filtered.by.said(), ink::kAccent, cols > c + 1 ? cols - c - 1 : 0);
            } else if (row.kind == ProblemRow::kFile) {
                file_row(r, bp[row.index].path, true);
            } else if (row.kind == ProblemRow::kBuild) {  // under it: how bad, the line, what
                const BuildProblem& p = bp[row.index];
                mark(r, row.index);
                if (ui_names) icon_at(r, 2, p.severity == 1 ? UiIcon::kError : UiIcon::kWarning, Ink{kInkDiagnostic + p.severity - 1u, 0});
                else box.put(font, r, 2, p.severity == 1 ? "E" : "W", kInkDiagnostic + p.severity - 1, Font::kBold);
                const u32 c = p.path.empty() ? 3 : ui_names ? words_at(r, 5, std::to_string(p.line), ink::kMuted, 6) : put(box, font, r, 4, std::to_string(p.line), ink::kMuted);
                const std::string_view message = std::string_view(p.message).substr(0, p.message.find('\n'));
                // (Said again and again, every frame: how many times, at the row's end.)
                const std::string times = (p.count > 1 ? "\xC3\x97" + std::to_string(p.count) : std::string()) + (s.problems_merged ? (p.count > 1 ? " " : "") + build_tag(groups, row.index) : std::string());
                const u32 tw = times.empty() ? 0 : cells_of(times) + 1;  // (and a space before it)
                words_at(r, c + 1, message, ink::kText, cols > c + 1 + tw ? cols - c - 1 - tw : 0);
                if (tw && cols > tw) words_at(r, cols - tw + 1, times, ink::kMuted, tw - 1);
                if (row.index == s.problem && s.problem_note < 0) light_row(box, r, s.focus);
            } else if (row.kind == ProblemRow::kNote) {  // further in: its place, and what it says
                const ProblemNote note = note_of(bp, files, row.index, row.sub);
                const std::string place = note_place(note, problem_path(bp, files, row.index));
                u32 c = 6;
                if (!place.empty()) c = words_at(r, c, place, ink::kMuted, cols > c ? cols - c : 0) + 1;
                words_at(r, c, *note.message, place.empty() ? ink::kMuted : ink::kText, cols > c ? cols - c : 0);
                if (row.index == s.problem && static_cast<i32>(row.sub) == s.problem_note) light_row(box, r, s.focus);
            } else if (row.kind == ProblemRow::kMore) {
                words_at(r, 6, "\xE2\x8B\xAF " + std::to_string(row.more) + " more \"required from\" (Enter shows them)", ink::kMuted, cols > 6 ? cols - 6 : 0);
                if (row.index == s.problem && s.problem_note >= static_cast<i32>(row.sub) && s.problem_note < static_cast<i32>(row.sub + row.more)) light_row(box, r, s.focus);
            } else if (row.kind == ProblemRow::kRun) {
                run_heading(r, groups[row.index]);
            } else if (row.kind == ProblemRow::kWhy) {  // (where nothing comes after it, on the rows under it too: the end is often what matters, "cmake is not installed on this Mac")
                const std::string& why = groups[row.index].why;
                if (i + 1 < pr.size() || width_of(why) + 2 <= cols) {
                    put(box, font, r, 2, fit_text(why, cols > 2 ? cols - 2 : 0), ink::kError);
                } else {
                    for (const std::string& line : why_lines(why, cols))
                        if (r < rows) put(box, font, r++, 2, line, ink::kError);
                    --r;
                }
            } else if (row.kind == ProblemRow::kHead) {
                lsp_heading(r);
            } else if (row.kind == ProblemRow::kLspFile) {
                file_row(r, files[row.index].path, files[row.index].key != 0);
            } else if (row.kind == ProblemRow::kDiag) {
                const ProblemFile* file = nullptr;
                const ProblemFile::Item& x = *lsp_problem(files, row.index, &file);
                const u32 sev = (x.severity - 1u) & 3u;
                static const char* const letter[] = {"E", "W", "I", "H"};
                mark(r, row.index + bp.size());
                static constexpr UiIcon shapes[] = {UiIcon::kError, UiIcon::kWarning, UiIcon::kBell, UiIcon::kDot};
                if (ui_names) icon_at(r, 2, shapes[sev], Ink{kInkDiagnostic + sev, 0});
                else box.put(font, r, 2, letter[sev], kInkDiagnostic + sev, Font::kBold);
                const u32 c = ui_names ? words_at(r, 5, std::to_string(x.line + 1), ink::kMuted, 6) : put(box, font, r, 4, std::to_string(x.line + 1), ink::kMuted);
                const std::string_view message = std::string_view(x.message).substr(0, x.message.find('\n'));
                const std::string tag = s.problems_merged ? x.source : std::string();
                const u32 tw = cells_of(tag);
                words_at(r, c + 1, message, ink::kText, cols > c + 2 + tw ? cols - c - 2 - tw : 0);
                if (tw && cols > tw + 1) words_at(r, cols - tw, tag, ink::kMuted, tw);
                if (row.index + bp.size() == s.problem && s.problem_note < 0) light_row(box, r, s.focus);
            }
        }
    };
}
}  // namespace blit

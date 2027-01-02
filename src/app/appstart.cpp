// The start screen: what blit shows when it starts with no file to open.
// Two tabs: Start, and New project (a kind of project, chosen and set up,
// then made: see project.cpp; init.lua may add kinds with blit.project.add).
// Its name, what can be done first (a new file, a file opened by its path,
// a file found by name or by what is in it, a folder to work in, the
// settings, quitting), and the files and folders opened lately. Each has a
// key of its own; the arrows and Enter, or the mouse, do as well. Esc, or
// "New file", leaves an empty file to type into. It goes for good once its
// empty file is no longer the one in front (something was opened, or typed).
//
// The files and folders opened lately are kept in blit's data folder
// (`recent` beside the grammars and plugins), but only by a blit with a
// window of its own: scripted and benchmark runs neither read nor write
// it, unless BLIT_RECENT_FILE names a file for them to use instead.
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <stop_token>
#include <string>
#include <vector>

#include <SDL3/SDL.h>

#include "amdtools.hpp"
#include "armtools.hpp"
#include "app.hpp"
#include "appremote.hpp"
#include "appinstance.hpp"
#include "appleader.hpp"
#include "appnotes.hpp"
#include "build.hpp"
#include "builds.hpp"
#include "espidf.hpp"
#include "flash.hpp"
#include "fnv.hpp"
#include "fpgaboards.hpp"
#include "mcuboards.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "grammars.hpp"
#include "hops.hpp"
#include "libraries.hpp"
#include "look.hpp"
#include "matlab.hpp"
#include "install.hpp"
#include "missing.hpp"
#include "notefolders.hpp"
#include "notemd.hpp"
#include "paintnote.hpp"
#include "paths.hpp"
#include "remote.hpp"
#include "textbox.hpp"
#include "throwaway.hpp"
#include "tree.hpp"
#include "trust.hpp"
#include "scripthooks.hpp"
#include "strutil.hpp"
#include "uipaint.hpp"
#include "utf8.hpp"
#include "wake.hpp"

namespace blit {

namespace {

enum Act : u8 { kNew, kProject, kOpen, kFind, kSearch, kFolder, kRemote, kNotes, kSettings, kQuit, kRecent, kNote };

// The New project tab's rows.
enum Form : u8 { kFormKind, kFormName, kFormWhere, kFormGit, kFormField, kFormCreate };

// The New project tab's sections, in the order they are shown. Each of a
// kind's fields goes in one by what it is about (by the keys project.cpp
// gives them); one about none of these (init.lua's own) goes under
// Options, right after the project's own rows.
enum Section : u8 { kSecProject, kSecOptions, kSecBuild, kSecChecks, kSecFiles, kSecAfter, kSections };
constexpr std::string_view kSectionNames[kSections] = {"Project", "Options", "Build", "Checks", "Files", "After"};

Section section_of(const ProjectField& f) {
    if (f.label.find("once made") != std::string::npos) return kSecAfter;  // (configuring, installing the packages)
    if (f.kind == ProjectField::kLibraries) return kSecBuild;
    static constexpr std::string_view checks[] = {"warnings", "sanitizers", "hardening", "tuning", "lto", "ruff", "types"};
    static constexpr std::string_view files[] = {"presets", "clangd", "tidy", "format", "readme", "profiling"};
    static constexpr std::string_view build[] = {"build",  "manager",    "type",        "target", "gpu",   "std",       "python",
                                                 "layout", "backend_uv", "backend_pip", "cli",    "tests", "generator", "install",
                                                 "openmp", "pymodule"};
    for (const std::string_view k : checks)
        if (f.key == k) return kSecChecks;
    for (const std::string_view k : files)
        if (f.key == k) return kSecFiles;
    for (const std::string_view k : build)
        if (f.key == k) return kSecBuild;
    return kSecOptions;
}

// A choice of more than these is searched for in the box (project_edit).
constexpr size_t kStepped = 12;

// What a field is for, on the line above the keys while its row is the
// chosen one: those of project.cpp's kinds by their keys, libraries by
// where they come from, and a choice of init.lua's by its choices.
std::string field_note(const ProjectField& f, Font& font) {
    if (f.kind == ProjectField::kLibraries) {
        const std::string enter = key_symbols("Enter", font);
        if (f.source == "vcpkg") return enter + " searches vcpkg's ports: each one chosen goes in vcpkg.json";
        if (f.source == "rocm") return enter + " searches the ROCm packages installed, linked to the GPU code";
        if (f.source == "pkg-config") return enter + " searches pkg-config's modules";
        if (f.source == "pypi") return enter + " searches PyPI's most downloaded packages, or any by its name";
        return enter + " searches them";
    }
    if (f.key == "board" && f.choices.size() > kStepped) return key_symbols("Enter", font) + " searches the " + std::to_string(f.choices.size()) + " boards by name or part; Left and Right step through them";
    if (f.key == "install" && section_of(f) == kSecAfter) return "Makes its environment and installs into it once made (network)";
    static constexpr std::pair<std::string_view, std::string_view> notes[] = {
        {"build", "The build system that builds it"},
        {"flow", "The tools that make its bitstream: AMD's, or the open-source ones (openXC7)"},
        {"manager", "What makes its environment and installs its packages"},
        {"type", "An application, a library, or a script of one file (PEP 723)"},
        {"target", "A program is a library and a small main, so its tests can link it"},
        {"gpu", "The GPUs to compile for: this machine's, from rocm_agent_enumerator"},
        {"std", "The language standard it is compiled as"},
        {"python", "The oldest Python it runs on"},
        {"layout", "Its package in src/, or at the top of the folder"},
        {"backend_uv", "What builds it into a package (pyproject.toml's build-system)"},
        {"backend_pip", "What builds it into a package (pyproject.toml's build-system)"},
        {"cli", "A command that runs it, and python -m"},
        {"tests", "A first test, and how the tests are run"},
        {"generator", "What CMake writes the build in"},
        {"install", "Rules for cmake --install: the library, its headers, a CMake package"},
        {"openmp", "OpenMP's pragmas compiled in, and its runtime linked (find_package(OpenMP))"},
        {"pymodule", "A Python module of the library's functions, built by CMake (fetched pybind11 or nanobind)"},
        {"warnings", "How much the compiler warns of"},
        {"sanitizers", "Run-time checks built into the debug build"},
        {"hardening", "_FORTIFY_SOURCE and the stack protector in optimized builds"},
        {"tuning", "Release builds for any machine, or for this one alone (-march=native)"},
        {"lto", "Link-time optimization for release builds, where the compiler has it"},
        {"ruff", "Ruff, set up to lint and format it"},
        {"types", "The type checker it is set up for"},
        {"presets", "Presets for debug, release and ci (where warnings are errors)"},
        {"clangd", "So that clangd knows how each file is compiled"},
        {"tidy", "A .clang-tidy with bugprone, cert, performance and other checks"},
        {"format", "A .clang-format in this style"},
        {"readme", "A README.md with the commands that build and test it"},
        {"profiling", "scripts/profile.sh: the program profiled with rocprofv3"},
        {"configure", "Configures it in the Build tab's terminal once the files are written"},
    };
    for (const auto& [key, note] : notes)
        if (f.key == key) return std::string(note);
    std::string choices;
    if (f.kind == ProjectField::kChoice)
        for (const std::string& c : f.choices) choices += (choices.empty() ? "" : ", ") + c;
    return choices;
}

// The column both tabs are laid out in: kLookPageCols wide (less in a
// narrow window), in the middle, the same for both so that going from one
// to the other does not move it. A lit row's bar reaches a column further
// each way (see in_column).
void page_column(u32 cols, u32& left, u32& width) {
    width = std::min<u32>(kLookPageCols, cols > 4 ? cols - 4 : cols);
    left = (cols - width) / 2;
}

// A list ("a, b, c") in at most `most` lines of `room` columns, broken
// between its items; what does not fit is counted at the end ("+3 more").
std::vector<std::string> listed(const std::vector<std::string>& items, u32 room, size_t most) {
    std::vector<std::string> lines;
    size_t i = 0;
    while (i < items.size() && lines.size() < most) {
        const bool last = lines.size() + 1 == most;
        std::string line;
        u32 w = 0;
        while (i < items.size()) {
            const u32 sep = line.empty() ? 0 : 2, iw = width_of(items[i]);
            // (Room kept for what ends the line: a comma, or the count of the rest.)
            const size_t after = items.size() - i - 1;
            const u32 tail = after == 0 ? 0 : last ? 2 + width_of("+" + std::to_string(after) + " more") : 1;
            if (w + sep + iw + tail > room) break;
            if (sep) line += ", ";
            line += items[i++];
            w += sep + iw;
        }
        if (line.empty() && !last) line = fit_text(items[i++], room > 1 ? room - 1 : room);  // (one longer than a line)
        if (i < items.size()) {
            if (last) line += (line.empty() ? "+" : ", +") + std::to_string(items.size() - i) + " more";
            else line += ",";
        }
        lines.push_back(std::move(line));
    }
    return lines;
}

// Text in at most `most` lines of `room` columns, broken at spaces; the
// last cut with an ellipsis if there is more still.
std::vector<std::string> wrapped(std::string_view text, u32 room, size_t most) {
    std::vector<std::string> lines;
    if (room == 0) return lines;
    while (!text.empty() && lines.size() < most) {
        if (width_of(text) <= room || lines.size() + 1 == most) {
            lines.push_back(fit_text(text, room));
            break;
        }
        const u8* p = reinterpret_cast<const u8*>(text.data());
        size_t at = 0, cut = std::string_view::npos;
        u32 w = 0;
        while (at < text.size()) {
            const Decoded d = decode_utf8(p + at, text.size() - at);
            const u32 dw = cp_width(d.cp);
            if (w + dw > room) break;
            if (d.cp == ' ') cut = at;
            w += dw;
            at += d.len ? d.len : 1;
        }
        if (cut == std::string_view::npos || cut == 0) cut = at > 0 ? at : std::max<size_t>(decode_utf8(p, text.size()).len, 1);  // (no space to break at)
        lines.emplace_back(text.substr(0, cut));
        text.remove_prefix(cut);
        while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
    }
    return lines;
}

struct Recent {
    bool dir = false;
    std::string path;
    // Whether it is still there: asked of the file system once for each
    // change of the list (-1: not yet), not as the mouse moves.
    std::int8_t there = -1;
};

bool exists(const std::string& path, bool dir) {
    if (is_remote(path)) return true;  // (another machine's: not asked about until it is opened)
    struct stat st;
    return ::stat(path.c_str(), &st) == 0 && (dir ? S_ISDIR(st.st_mode) : S_ISREG(st.st_mode));
}

bool still_there(Recent& r) {
    if (r.there < 0) r.there = exists(r.path, r.dir) ? 1 : 0;
    return r.there > 0;
}

// (On a worker thread.) The machine a path is on, reachable: another one's
// connection waited for as a worker may (it may be coming up), but not once
// it has failed, nor past a request to stop. This machine's always is.
bool reached(const std::string& path, std::stop_token stop = {}) {
    std::string host, there;
    if (!split_remote(path, &host, &there)) return true;
    const std::shared_ptr<Remote> r = Remote::get(host);  // (made now if it is not there, or again if it failed a while ago)
    for (int waited = 0; waited < kRemoteWaitMs && !stop.stop_requested(); waited += 200) {
        if (r->wait_ready(200)) return true;
        if (r->state() == Remote::kFailed) return false;
    }
    return false;
}

void wake() {
    post_wake(Wake::kStart);  // (start_sync)
}

}  // namespace

// A project made on a worker (on another machine each file is a round
// trip): what it is to make, then what it did.
struct App::ProjectMade {
    std::string kind, name, dir;
    bool git = true;
    bool scripted = false;  // init.lua's: its create function makes it, once the folder is made (on the main thread)
    ProjectValues values;
    std::function<ProjectPlan(const ProjectValues&)> plan;
    std::vector<std::pair<std::string, std::string>> usages;  // (source, library): its usage notes, read there
    std::string vcpkg_access, rocm_access;
    std::string open, then, error;  // (what it did)
};

constexpr u64 kFactsAgainNs = 5'000'000'000ull;
// The least room (pt) the studio frame's welcome page is laid out in.
constexpr float kStudioWide = 424, kStudioHigh = 300;

struct App::StartUi {
    bool on = false;
    u64 doc = 0;  // the empty document it stands in front of
    std::vector<Recent> recent;  // the latest first (all that are kept; those still there are shown)
    std::vector<Recent> notes;   // and the last few notes the Notes window had open, in notes_folders
    NoteFolders notes_folders;
    void notes_read(std::vector<Recent> list) {
        notes.clear();
        for (Recent& r : list)
            if (notes.size() < 3 && !r.dir && note_file(r.path) && !notes_folders.place(r.path).empty() && still_there(r)) notes.push_back(std::move(r));
    }
    // The lit rows as last put in the cells.
    size_t lit_sel = ~size_t{0};
    int lit_hover = -2;
    // What is on it: each thing that can be chosen, and the row it is on.
    struct Item {
        Act act;
        std::string label, key, shortcut;
        Recent recent;
        u32 row = 0;
    };
    std::vector<Item> items;
    size_t sel = 0;
    int hover = -1;
    u32 left = 0, width = 0;  // the page's column (page_column): where its text starts, and how wide it is
    // A column a lit row takes: the page's, and one more each side.
    bool in_column(u32 col) const { return col + 1 >= left && col < left + width + 1; }
    // Its cells, and what they were made for.
    TextBox box;
    u64 key = 0;
    int x = 0, y = 0, pad_x = 0, pad_y = 0;
    bool folder_asked = false;  // the folder box was opened from here: the panel shows the folder chosen
    bool summoned = false;      // shown again later (the New project command), in a tab of its own
    std::string root_seen;      // the working directory as last seen ("" while there is none)
    bool root_known = false;
    u32 tabs_row = 0, tab_c[4] = {};  // the tabs Start and New project: their row, and their columns [c0, c1) each
    u32 create_c[2] = {};             // the Create button's columns [c0, c1)
    // The studio frame's welcome page: where each thing on it was put (px),
    // an item's index, or a template's (kind) as kTemplate + its index.
    static constexpr int kTemplate = 1000;
    struct Spot {
        int x0, y0, x1, y1, what;
    };
    std::vector<Spot> spots;
    std::vector<std::pair<std::string, std::string>> templates;  // (kind, what it is)
    u64 templates_of = 0;  // (the kinds init.lua and the plugins added or hid when they were listed)
    // The keys on that page: `sel` is a spot's `what` there (a template's
    // too). Until the keys or the mouse choose something, New Project is
    // the one chosen. A run of Up and Down keeps to the columns of the one
    // it began on (as the cursor in text keeps to its column), a run of
    // Left and Right to its rows: [goal0, goal1) in px, goal0 -1 for none.
    bool placed = false;
    int goal0 = -1, goal1 = -1;
    bool goal_vertical = false;
    int spot_of(size_t what) const {
        for (size_t i = 0; i < spots.size(); ++i)
            if (static_cast<size_t>(spots[i].what) == what) return static_cast<int>(i);
        return -1;
    }
    bool move_on_page(int dx, int dy);
    bool step_on_page(int by);

    // The New project tab: the kinds of project, the one chosen, what was
    // set for each, and the rows of the form.
    int page = 0;  // 0: Start, 1: New project
    std::vector<ProjectKind> kinds;
    size_t kind = 0;
    std::map<std::string, ProjectValues> values;  // by kind
    std::string name, where;
    bool git = true;
    struct Row {
        Form what;
        u32 field = 0;  // kFormField: which of the kind's
        u32 row = 0;    // on the screen (~0: scrolled out of sight)
    };
    std::vector<Row> form;  // section by section (each field in its kind's order), Create last
    size_t form_sel = 0;
    std::string note_rows;  // (the chosen row's note as drawn under it, its lines joined by " / ": for the tests)
    size_t form_top = 0;  // the first line of the form shown, the sections' headings and the blank lines counted
    std::string error, made;
    u64 gen = 1;  // counts up whenever the form changes
    // What the machine the project is to go on has, found on a thread of its
    // own (there, each look is a round trip): vcpkg (its folder as that machine
    // has it and as blit reads it, its ports, the commit it is at), ROCm (the
    // same, and the packages it has), its GPUs, uv, pkg-config's modules.
    struct Facts {
        std::string for_where;
        std::string vcpkg_root, vcpkg_access, vcpkg_baseline;
        std::vector<VcpkgPort> vcpkg_ports;
        std::string rocm_root, rocm_access;
        std::vector<VcpkgPort> rocm_packages;
        std::string gpus, uv_version;
        bool uv = false;
        std::string uv_missing;  // ("uv is not installed on lab": pip is the manager then)
        std::vector<VcpkgPort> pkgconfig;
        std::string pkgconfig_missing;  // (none, as it is not installed there: that, not "no modules")
        // The board and hardware kinds' tools found there (" vivado matlab
        // iverilog verilator arm-none-eabi-gcc dfu-util probe-rs ", each
        // with a space either side), and why ESP-IDF cannot be used there
        // (and what blit can install to mend it: missing_note's key).
        std::string tools, idf_missing, idf_needs;
        // (The machine could not be reached, and why: nothing is known of what
        // it has, which is not that it lacks it. Looked for again once
        // kFactsAgainNs have gone by, when something wants it.)
        std::string unreached;
        u64 found_ns = 0;
        bool done = false, applied = false;
        bool stale() const { return done && !unreached.empty() && now_ns() > found_ns + kFactsAgainNs; }
    };
    // (What project_lacks last found missing, each by its program and by the
    // name it is known by, and where; those offered to be installed already:
    // "PROGRAM\nHOST".)
    std::vector<std::pair<std::string, std::string>> lacking;
    std::string lacking_host;
    std::set<std::string> offered;
    Facts facts;
    // The worker looking now. One looking for a Location changed since is told
    // to stop, and what it finds is not taken: nothing waits for it.
    std::stop_source facts_stop;
    // Enter on a row of libraries before the facts have come: its search
    // opens when they do (if that row is still the chosen one).
    bool libraries_wanted = false;
    std::string libraries_key, libraries_typed;
    bool creating = false;       // Create was pressed: "Creating…" until it is made, or is not
    bool create_wanted = false;  // (and the facts are waited for first, if they have not come)

    std::vector<VcpkgPort> pypi;  // PyPI's most downloaded packages, once looked up
    // Its list comes from a thread of its own (a download); one that failed is not tried again this session.
    bool pypi_loading = false, pypi_failed = false, pypi_wanted = false;  // wanted: the list is to open when it comes
    std::string pypi_why;  // (failed: why, said where the list would be)
    std::vector<std::string> touched;  // "kind\tkey": set by hand, so what is found leaves it alone

    std::string unreached_said() const { return tilde_path(where) + " is not reached, so what is there is not known: " + facts.unreached; }
    const ProjectKind* chosen() const { return kind < kinds.size() ? &kinds[kind] : nullptr; }
    ProjectValues& kind_values() { return values[kinds[kind].name]; }
    // The rows there are now (a field may be shown only for some values of
    // another), in the order they are shown: section by section.
    void rows_again() {
        std::vector<Row> rows = {{kFormKind}, {kFormName}, {kFormWhere}, {kFormGit}};
        if (const ProjectKind* k = chosen()) {
            const ProjectValues& v = values[k->name];
            for (u32 sec = kSecOptions; sec < kSections; ++sec)
                for (u32 i = 0; i < k->fields.size(); ++i)
                    if (section_of(k->fields[i]) == sec && k->fields[i].shown(v)) rows.push_back({kFormField, i});
        }
        rows.push_back({kFormCreate});
        const Row was = form_sel < form.size() ? form[form_sel] : Row{kFormKind};
        form = std::move(rows);
        form_sel = 0;
        for (size_t i = 0; i < form.size(); ++i)
            if (form[i].what == was.what && form[i].field == was.field) form_sel = i;
        ++gen;
    }
};

// An arrow on the welcome page: to the nearest thing that way of the one
// chosen, of those level with it (overlapping it across the way it goes);
// of those as near, the one lined up best with the one the run of keys
// began on: an edge of it in line with that one's same edge (so Down from
// New Project is New File, under its left edge, and from Connect to Server
// the template under its right edge), then its middle nearest. With
// nothing that way it stays: the rows and the grids end where they are
// seen to end. False if there is no page to move on.
bool App::StartUi::move_on_page(int dx, int dy) {
    if (spots.empty()) return false;
    placed = true;
    const int at = spot_of(sel);
    if (at < 0) {
        sel = static_cast<size_t>(spots[0].what);
        goal0 = -1;
        return true;
    }
    const Spot r = spots[static_cast<size_t>(at)];
    const bool vertical = dy != 0;
    const int b0 = vertical ? r.x0 : r.y0, b1 = vertical ? r.x1 : r.y1;
    if (goal0 < 0 || goal_vertical != vertical) goal0 = b0, goal1 = b1, goal_vertical = vertical;
    const int rc = vertical ? r.y0 + r.y1 : r.x0 + r.x1;  // (its middle, twice)
    int best = -1, best_gap = 0, best_off = 0, best_mid = 0;
    for (size_t i = 0; i < spots.size(); ++i) {
        const Spot& c = spots[i];
        const int cc = vertical ? c.y0 + c.y1 : c.x0 + c.x1;
        if (static_cast<int>(i) == at || (dx + dy > 0 ? cc <= rc : cc >= rc)) continue;  // (not that way)
        const int a0 = vertical ? c.x0 : c.y0, a1 = vertical ? c.x1 : c.y1;
        if (a1 <= b0 || a0 >= b1) continue;  // (not level with it)
        const int gap = std::max(0, dx > 0 ? c.x0 - r.x1 : dx < 0 ? r.x0 - c.x1 : dy > 0 ? c.y0 - r.y1 : r.y0 - c.y1);
        const int off = std::min(std::abs(a0 - goal0), std::abs(a1 - goal1)), mid = std::abs(a0 + a1 - goal0 - goal1);
        if (best < 0 || gap < best_gap || (gap == best_gap && (off < best_off || (off == best_off && mid < best_mid))))
            best = static_cast<int>(i), best_gap = gap, best_off = off, best_mid = mid;
    }
    if (best >= 0) sel = static_cast<size_t>(spots[static_cast<size_t>(best)].what);
    return true;
}

// Tab, Shift+Tab (and on a Mac Ctrl+N, Ctrl+P) on the welcome page: on to
// the next in the order it reads in (the big buttons, the small ones, the
// recent projects, the templates row by row), round to the first.
bool App::StartUi::step_on_page(int by) {
    if (spots.empty()) return false;
    placed = true;
    goal0 = -1;
    const int n = static_cast<int>(spots.size()), at = spot_of(sel);
    const int next = at < 0 ? (by > 0 ? 0 : n - 1) : ((at + by) % n + n) % n;
    sel = static_cast<size_t>(spots[static_cast<size_t>(next)].what);
    return true;
}

// Where the list of files and folders opened lately is kept, or nothing if
// this run keeps none (see the top of the file).
std::string recent_of_notes(const std::string& recent) {
    if (recent.empty()) return {};
    const size_t slash = recent.find_last_of('/');
    return (slash == std::string::npos ? std::string("notes") : recent.substr(0, slash) + "/notes") + "/recent";
}

// (theirs: the code windows', in the Notes window too.)
static std::string recent_file(const Options& opt, bool windowed, bool theirs = false) {
    if (opt.notes && !theirs) return recent_of_notes(recent_file(opt, windowed, true));
    if (const char* p = SDL_getenv("BLIT_RECENT_FILE"); p && *p) return p;
    if (!windowed || opt.bench || opt.script || opt.shot || opt.off_w > 0) return {};
    return grammar_dir() + "/recent";
}

std::string App::kept_file(const char* name) const {
    const std::string recent = recent_file(opt_, win_ != nullptr);
    if (recent.empty()) return {};
    const size_t slash = recent.find_last_of('/');
    return (slash == std::string::npos ? std::string(".") : recent.substr(0, slash)) + "/" + name;
}

// The list kept in `file`, the latest first: a line for each, "d" or "f", a
// tab, the path.
static std::vector<Recent> recent_read(const std::string& file) {
    std::vector<Recent> out;
    size_t n = 0;
    if (char* text = file.empty() ? nullptr : static_cast<char*>(SDL_LoadFile(file.c_str(), &n))) {
        std::string_view all(text, n);
        while (!all.empty()) {
            const size_t nl = all.find('\n');
            const std::string_view line = all.substr(0, nl);
            all = nl == std::string_view::npos ? std::string_view{} : all.substr(nl + 1);
            if (line.size() > 2 && line[1] == '\t' && (line[0] == 'd' || line[0] == 'f')) out.push_back({line[0] == 'd', std::string(line.substr(2))});
        }
        SDL_free(text);
    }
    return out;
}

// `blit --notes`: the folder it is for (named, or notes.folder, made if it
// is not there), and that folder's one window: one already open is handed
// the notes to open and this blit goes (handed_over_); else this one listens
// from here on, before it has a window, so that a second one started
// meanwhile finds it. False: gone over, or *err.
bool App::notes_begin(std::string* err) {
    LeaderFeature::for_notes();
    std::string why;
    const std::string folder = opt_.notes_dir.empty() ? notes().made_folder(&why) : full_path(opt_.notes_dir);
    if (folder.empty()) return *err = why, false;
    if (is_remote(folder) || fs_kind(folder) != 2) return *err = "--notes: there is no folder " + opt_.notes_dir, false;
    char real[PATH_MAX];
    notes_dir_ = ::realpath(folder.c_str(), real) ? real : folder;
    opt_.file = notes_dir_.c_str();
    const bool scripted = opt_.bench || opt_.script || opt_.shot || opt_.drive || opt_.off_w > 0;
    if (opt_.alone || (scripted && !std::getenv("BLIT_INSTANCE_SOCKET"))) return true;
    InstanceAsk ask;
    ask.files = opt_.more;
    const std::string socket = instance_socket(notes_dir_);
    for (int tries = 0; tries < 2; ++tries) {  // (one that began listening between the two: asked again)
        if (instance_hand_over(ask, instance_front, socket) >= 0) return handed_over_ = true, false;
        if (instances().start(socket)) break;
    }
    return true;
}

void App::start_init() {
    if (!start_) start_ = std::make_shared<StartUi>();
    StartUi& s = *start_;
    s.recent = recent_read(recent_file(opt_, win_ != nullptr));
    s.on = cfg_.start_screen && !opt_.file && !opt_.info;
    if (s.on) {  // (the notes opened lately in the Notes window, of the folders it opens now)
        s.notes_folders = notes().folders();
        s.notes_read(recent_read(recent_of_notes(recent_file(opt_, win_ != nullptr))));
    }
    s.doc = pane_->doc->id;
    if (s.on) session_tabs({}, true);  // (the folders' tab counts, read while the window started)
}

// A list of what was opened lately, as it is on disk.
static bool recent_write(const std::string& file, const std::vector<Recent>& list, std::string* err) {
    std::string out;
    for (const Recent& r : list) out += std::string(r.dir ? "d\t" : "f\t") + r.path + "\n";
    return fs_write(file, out, err);  // (beside it, then in its place)
}

// Delete on one of those opened lately: off its list (it stays on disk),
// the one after it chosen, or before it at the list's end.
void App::recent_drop(size_t item) {
    StartUi& s = *start_;
    const StartUi::Item it = s.items[item];
    const bool note = it.act == kNote;
    const std::string mine = recent_file(opt_, win_ != nullptr), file = note ? recent_of_notes(mine) : mine;
    std::vector<Recent> list = file.empty() ? s.recent : recent_read(file);  // (another blit may have added to it)
    std::erase_if(list, [&](const Recent& r) { return r.path == it.recent.path; });
    if (std::string err; !file.empty() && !recent_write(file, list, &err)) return notify("Cannot write the list of what was opened lately: " + err, 2);
    if (note) s.notes_read(std::move(list));
    else s.recent = std::move(list);
    auto like = [&](size_t i) { return i < s.items.size() && s.items[i].act == it.act; };
    if (!like(item + 1)) s.sel = like(item - 1) ? item - 1 : 0;
    s.key = 0;  // (shown afresh)
    dirty_ = true;
    notify("Took " + base_name(it.recent.path) + " off the list (it is still on disk)");
}

void App::recent_add(const std::string& path, bool dir) {
    if (!start_ || path.empty() || restoring_) return;  // (the files a session brings back are not opened by hand)
    const std::string file = recent_file(opt_, win_ != nullptr);
    if (file.empty()) return;
    StartUi& s = *start_;
    const std::string full = full_path(path);
    if (throwaway_path(full)) return;  // (gone when it is closed)
    if (std::vector<Recent> kept = recent_read(file); !kept.empty()) s.recent = std::move(kept);  // (another blit may have added to it since this one read it)
    std::erase_if(s.recent, [&](const Recent& r) { return r.path == full; });
    s.recent.insert(s.recent.begin(), {dir, full});
    if (s.recent.size() > 30) s.recent.resize(30);
    const size_t slash = file.find_last_of('/');
    if (slash != std::string::npos) SDL_CreateDirectory(file.substr(0, slash).c_str());
    std::string err;
    (void)recent_write(file, s.recent, &err);
    for (Recent& r : s.recent) r.there = -1;  // (the list has changed: each is asked about again when next wanted)
    s.key = 0;  // (shown afresh)
}

// The files (not folders) opened lately that are still there, the latest
// first, their full paths: Go to file shows them before anything is typed.
// Whether each is there comes from the start screen's answers, so the file
// system is asked once for each change of the list, not on every call.
std::vector<std::string> App::recent_files(size_t most) const {
    std::vector<std::string> out;
    if (!start_) return out;
    for (Recent& r : start_->recent) {
        if (out.size() >= most) break;
        if (!r.dir && still_there(r)) out.push_back(r.path);
    }
    return out;
}

std::vector<std::string> App::recent_folders() const {
    std::vector<std::string> out;
    for (Recent& r : recent_read(recent_file(opt_, win_ != nullptr, true)))
        if (r.dir && !is_remote(r.path) && still_there(r)) out.push_back(std::move(r.path));
    return out;
}

std::vector<std::string> App::recent_remote_folders() const {
    std::vector<std::string> out;
    if (!start_) return out;
    for (const Recent& r : start_->recent)
        if (r.dir && is_remote(r.path)) out.push_back(r.path);
    return out;
}

// The folder on this machine opened last that is still there: where a
// terminal on this machine starts from a folder on another.
std::string App::recent_local_folder() const {
    if (!start_) return {};
    for (Recent& r : start_->recent)
        if (r.dir && !is_remote(r.path) && still_there(r)) return r.path;
    return {};
}

bool App::start_shown() {
    if (!start_ || !start_->on) return false;
    if (pane_->floating) return false;  // (the drawer over it: back after)
    StartUi& s = *start_;
    const Doc& d = *pane_->doc;
    if (d.id != s.doc || !d.ed.path.empty() || d.ed.buf.size() > 0 || d.ed.modified() || (panes_.size() != 1 && !s.summoned)) s.on = false;  // (for good)
    return s.on;
}

int App::start_grid_y() {
    if (!start_shown()) return -1;
    const StartUi& s = *start_;
    return s.box.cells.empty() ? -1 : s.y + s.pad_y;
}

// Something chosen on it.
void App::start_do(size_t i) {
    StartUi& s = *start_;
    s.placed = true;
    s.goal0 = -1;
    if (i >= static_cast<size_t>(StartUi::kTemplate)) {  // a template on the welcome page
        if (i - static_cast<size_t>(StartUi::kTemplate) < s.templates.size()) start_template(s.templates[i - static_cast<size_t>(StartUi::kTemplate)].first);
        return;
    }
    if (i >= s.items.size()) return;
    const StartUi::Item it = s.items[i];
    dirty_ = true;
    switch (it.act) {
        case kNew: s.on = false; break;
        case kProject: project_page(true); break;
        case kOpen: find_open(kFindOpen); break;
        case kFind: find_open(kFindNames); break;
        case kSearch: find_open(kFindText); break;
        case kFolder:
            s.folder_asked = true;
            find_open(kFindFolder);
            break;
        case kRemote:  // a folder on another machine: the list of them, ssh's hosts first
            s.folder_asked = true;
            remote().machines_open(MachineGroup::kServers);
            break;
        case kNotes: notes().open(); break;  // (a window of its own: the page stays)
        case kNote: notes().open(it.recent.path); break;
        case kSettings: settings_open(); break;
        case kQuit: request_quit(); break;
        case kRecent:
            if (it.recent.dir) {
                const bool back = project_open(it.recent.path);  // (its session, if it has one)
                s.sel = static_cast<size_t>(kRecent);  // (it is the first of those opened lately now; the actions come before it)
                if (!back && !panel_px()) panel_toggle();  // (the folder chosen, shown)
            } else {
                open_path(it.recent.path.c_str());
            }
            break;
    }
}

// Whether a key is the application's, not the start screen's: its
// shortcuts by the primary modifier (but for Ctrl+N and Ctrl+P alone,
// which move through the list: Ctrl+Shift+P is still Command search where
// Ctrl is the shortcut key), and a command's chord with Alt (Alt+Shift+B,
// Flash the board, there; any other Alt chord, Option's letters on a Mac,
// stays the page's), and a command's function key: a folder just opened shows
// this screen, and F5 there debugs its program or board, which the Debug
// tab beside it says it does.
static bool start_passes(const SDL_KeyboardEvent& k, bool a_command) {
    const bool ctrl = k.mod & SDL_KMOD_CTRL, shift = k.mod & SDL_KMOD_SHIFT, alt = k.mod & SDL_KMOD_ALT;
    // (Ctrl+N and Ctrl+P move on the list where Ctrl is no command's key: on
    // a Mac. Where it is, they are New file and Go to file, as everywhere.)
    const bool moves = !kCtrlShared && ctrl && !shift && !alt && (k.key == SDLK_N || k.key == SDLK_P);
    const bool function = (k.key >= SDLK_F1 && k.key <= SDLK_F12) || (k.key >= SDLK_F13 && k.key <= SDLK_F24);
    return ((k.mod & kPrimaryMod) && !moves) || ((alt || function) && a_command);
}

bool App::start_key(const SDL_KeyboardEvent& k) {
    if (find_open_ || panel_has_keyboard() || !start_shown()) return false;
    StartUi& s = *start_;
    const bool ctrl = k.mod & SDL_KMOD_CTRL;
    if (k.key == SDLK_TAB && ctrl) {  // the other tab
        project_page(s.page == 0);
        return true;
    }
    if (s.page == 1) {
        const bool cmd = k.mod & kPrimaryMod;
        if (cmd && (k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER)) {
            project_create();
            return true;
        }
        if (start_passes(k, command_has_key(k))) return false;
        const size_t n = s.form.size();  // (in the order shown, section by section: rows_again)
        auto move = [&](i64 by) {
            if (n) s.form_sel = static_cast<size_t>(((static_cast<i64>(s.form_sel) + by) % static_cast<i64>(n) + static_cast<i64>(n)) % static_cast<i64>(n));
            ++s.gen;
            dirty_ = true;
        };
        switch (k.key) {
            case SDLK_ESCAPE: project_page(false); break;
            case SDLK_UP: move(-1); break;
            case SDLK_DOWN: move(1); break;
            case SDLK_TAB: move(k.mod & SDL_KMOD_SHIFT ? -1 : 1); break;
            case SDLK_N:
                if (ctrl) move(1);
                break;
            case SDLK_P:
                if (ctrl) move(-1);
                break;
            case SDLK_HOME: move(-static_cast<i64>(s.form_sel)); break;
            case SDLK_END: move(static_cast<i64>(n) - 1 - static_cast<i64>(s.form_sel)); break;
            case SDLK_LEFT: project_change(-1); break;
            case SDLK_RIGHT: project_change(1); break;
            case SDLK_BACKSPACE:
            case SDLK_DELETE:  // a library taken away (the last), a line of text emptied
                if (s.form_sel < n && s.form[s.form_sel].what == kFormField) {
                    const ProjectField& f = s.chosen()->fields[s.form[s.form_sel].field];
                    std::string& v = s.kind_values()[f.key];
                    if (f.kind == ProjectField::kLibraries) {
                        const size_t sp = v.find_last_of(' ');
                        v = sp == std::string::npos ? std::string() : v.substr(0, sp);
                    } else if (f.kind == ProjectField::kText) {
                        v.clear();
                    }
                    if (f.kind == ProjectField::kLibraries || f.kind == ProjectField::kText) s.touched.push_back(s.chosen()->name + "\t" + f.key);
                    ++s.gen;
                    dirty_ = true;
                }
                break;
            case SDLK_SPACE: project_change(1); break;
            case SDLK_RETURN:
            case SDLK_KP_ENTER:
                if (s.form_sel < n && s.form[s.form_sel].what == kFormCreate) project_create();
                else project_edit();
                break;
            default: break;  // (letters: start_text())
        }
        return true;
    }
    if (kPrimaryMod == SDL_KMOD_GUI && (k.mod & SDL_KMOD_GUI) && !(k.mod & (SDL_KMOD_SHIFT | SDL_KMOD_ALT)) && k.key == SDLK_N) {  // (where Ctrl is the shortcut key, Ctrl+N moves down the list)  // (Cmd+N here is the page's own New file: the empty file it stands in front of)
        s.on = false;
        dirty_ = true;
        return true;
    }
    if (start_passes(k, command_has_key(k))) return false;
    if (k.key == SDLK_GRAVE && ctrl && !(k.mod & SDL_KMOD_GUI)) return false;  // and Ctrl+`, the terminals (appterm.cpp), with Alt the drawer (appdrawer.cpp)
    switch (k.key) {
        case SDLK_ESCAPE:
            s.on = false;
            dirty_ = true;
            break;
        case SDLK_UP: start_arrow(0, -1); break;
        case SDLK_DOWN: start_arrow(0, 1); break;
        case SDLK_LEFT: start_arrow(-1, 0); break;
        case SDLK_RIGHT: start_arrow(1, 0); break;
        case SDLK_TAB: start_step(k.mod & SDL_KMOD_SHIFT ? -1 : 1); break;
        case SDLK_N:
            if (ctrl) start_step(1);
            break;
        case SDLK_P:
            if (ctrl) start_step(-1);
            break;
        case SDLK_HOME:
        case SDLK_END: {
            const bool home = k.key == SDLK_HOME;
            if (!s.spots.empty()) s.sel = static_cast<size_t>((home ? s.spots.front() : s.spots.back()).what), s.placed = true, s.goal0 = -1;
            else s.sel = home || s.items.empty() ? 0 : s.items.size() - 1;
            dirty_ = true;
            break;
        }
        case SDLK_BACKSPACE:
        case SDLK_DELETE:  // (off the list of what was opened lately)
            if (s.sel < s.items.size() && (s.items[s.sel].act == kRecent || s.items[s.sel].act == kNote)) recent_drop(s.sel);
            break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER: start_do(s.sel); break;
        default: break;  // (a letter's text comes next: start_text())
    }
    return true;
}

// The arrows (and j k, h l) on the page: on the welcome page, to the thing
// beside the one chosen that way (StartUi::move_on_page); in the one column
// of the plain frame, up and down it, round from the last to the first.
void App::start_arrow(int dx, int dy) {
    StartUi& s = *start_;
    dirty_ = true;
    if (s.move_on_page(dx, dy) || !dy) return;
    const size_t n = s.items.size();
    if (n) s.sel = (s.sel + (dy > 0 ? 1 : n - 1)) % n;
}

// Tab and Shift+Tab: the next or the one before in the order the page reads in.
void App::start_step(int by) {
    StartUi& s = *start_;
    dirty_ = true;
    if (s.step_on_page(by)) return;
    const size_t n = s.items.size();
    if (n) s.sel = (s.sel + (by > 0 ? 1 : n - 1)) % n;
}

bool App::start_text(const char* text) {
    if (find_open_ || panel_has_keyboard() || !start_shown()) return false;
    StartUi& s = *start_;
    const std::string_view t(text);
    if (s.page == 1) {  // typed on a row of text: that text, typed into it afresh
        if (t != " " && s.form_sel < s.form.size()) project_edit(std::string(t));
        return true;
    }
    if (t == "j" || t == "k") {
        start_arrow(0, t == "j" ? 1 : -1);
        return true;
    }
    if ((t == "h" || t == "l") && !s.spots.empty()) {  // (on the welcome page, where there is a left and a right)
        start_arrow(t == "h" ? -1 : 1, 0);
        return true;
    }
    for (size_t i = 0; i < s.items.size(); ++i)
        if (!s.items[i].key.empty() && t == s.items[i].key) {
            s.sel = i;
            start_do(i);
            break;
        }
    return true;  // (nothing else typed goes anywhere while it shows)
}

// The item at a point of the window, or -1.
int App::start_item_at(int px, int py) const {
    const StartUi& s = *start_;
    if (!s.spots.empty() && s.page == 0) {
        for (const StartUi::Spot& o : s.spots)
            if (px >= o.x0 && px < o.x1 && py >= o.y0 && py < o.y1) return o.what;
        return -1;
    }
    const int cw = font_->cell_w(), ch = font_->cell_h();
    if (px < s.x + s.pad_x || py < s.y + s.pad_y) return -1;
    const u32 col = static_cast<u32>((px - s.x - s.pad_x) / cw), row = static_cast<u32>((py - s.y - s.pad_y) / ch);
    if (!s.in_column(col)) return -1;
    for (size_t i = 0; i < s.items.size(); ++i)
        if (s.items[i].row == row) return static_cast<int>(i);
    return -1;
}

bool App::start_mouse_down(const SDL_MouseButtonEvent& b) {
    if (!start_shown()) return false;
    const int px = static_cast<int>(b.x * density_), py = static_cast<int>(b.y * density_);
    if (pane_at(px, py) != pane_ || py < pane_->y0) return false;
    StartUi& s = *start_;
    const int cw = font_->cell_w(), ch = font_->cell_h();
    if (b.button == SDL_BUTTON_LEFT && s.page == 0 && !s.spots.empty()) {
        if (const int i = start_item_at(px, py); i >= StartUi::kTemplate) {
            if (static_cast<size_t>(i - StartUi::kTemplate) < s.templates.size()) start_template(s.templates[static_cast<size_t>(i - StartUi::kTemplate)].first);
        } else if (i >= 0) {
            s.sel = static_cast<size_t>(i);
            start_do(static_cast<size_t>(i));
        }
    } else if (b.button == SDL_BUTTON_LEFT && px >= s.x + s.pad_x && py >= s.y + s.pad_y) {
        const u32 col = static_cast<u32>((px - s.x - s.pad_x) / cw), row = static_cast<u32>((py - s.y - s.pad_y) / ch);
        if (row == s.tabs_row && col >= s.tab_c[0] && col < s.tab_c[1]) project_page(false);
        else if (row == s.tabs_row && col >= s.tab_c[2] && col < s.tab_c[3]) project_page(true);
        else if (s.page == 1) {
            for (size_t i = 0; i < s.form.size(); ++i)
                if (s.form[i].row == row && s.in_column(col)) {
                    if (s.form[i].what == kFormCreate && (col < s.create_c[0] || col >= s.create_c[1])) break;  // (the button, not the row)
                    s.form_sel = i;
                    ++s.gen;
                    if (s.form[i].what == kFormCreate) project_create();
                    else project_edit();  // (as Enter on it)
                    break;
                }
        } else if (const int i = start_item_at(px, py); i >= StartUi::kTemplate) {
            if (static_cast<size_t>(i - StartUi::kTemplate) < s.templates.size()) start_template(s.templates[static_cast<size_t>(i - StartUi::kTemplate)].first);
        } else if (i >= 0) {
            s.sel = static_cast<size_t>(i);
            start_do(static_cast<size_t>(i));
        }
    }
    dirty_ = true;
    return true;
}

bool App::start_mouse_motion(const SDL_MouseMotionEvent& m) {
    if (!start_shown()) return false;
    const int px = static_cast<int>(m.x * density_), py = static_cast<int>(m.y * density_);
    if (pane_at(px, py) != pane_) return false;
    const int i = start_->page == 0 ? start_item_at(px, py) : -1;
    if (i != start_->hover) {
        start_->hover = i;
        dirty_ = true;
    }
    return true;
}

void App::start_layout(FrameDesc& fd) {
    if (!start_shown() || fd.popup_count >= std::size(fd.popups)) return;
    StartUi& s = *start_;
    Font& font = *font_;
    const int cw = font.cell_w(), ch = font.cell_h();
    const Pane& p = *pane_;
    const int w = p.x1 - p.x0, h = p.y1 - p.y0;
    if (w < cw * 8 || h < ch * 4) return;
    const u32 cols = static_cast<u32>(w / cw), rows = static_cast<u32>(h / ch);
    // A folder chosen in the box opened from here: the side panel shows it.
    // (The working directory is looked at, not copied, frame by frame.)
    const std::string* root_now = panel_root();
    const std::string_view root = root_now ? std::string_view(*root_now) : std::string_view();
    if (s.folder_asked && s.root_known && root != s.root_seen && !find_open_) {
        s.folder_asked = false;
        if (!panel_px()) panel_toggle();
    }
    if (!s.root_known || root != s.root_seen) s.root_seen.assign(root), s.root_known = true;

    // The studio frame's welcome page, where there is room for it: else the
    // plain one, which shows as much as fits.
    const bool studio = s.page == 0 && ui_ && studio_on() && w >= pt(kStudioWide) && h >= pt(kStudioHigh);

    u64 key = kFnvStart;
    auto mix = [&](u64 v) { key = fnv1a_step(key, v); };
    mix(cols);
    mix(rows);
    mix(font.generation());
    mix(s.recent.size());
    mix(static_cast<u64>(s.page));
    mix(studio);
    mix(s.gen);
    mix(cfg_.modal);  // (the line saying it starts in Normal mode)
    mix(session_gen_);  // (the tabs each folder brings back)
    if (s.page == 1) {  // (what the machine has, once it is found)
        mix(s.facts.done);
    }
    bool rebuilt = false;
    if (s.page == 1 && (key != s.key || s.items.empty())) {
        s.key = key;
        s.box.resize(cols, rows);
        project_cells(cols, rows);
    } else if (key != s.key || s.items.empty()) {
        s.key = key;
        rebuilt = true;
        // Each thing to do, its key, and its shortcut from anywhere (as
        // the command search and the manual write it, in the platform's
        // symbols).
        auto chord = [&](SDL_Keycode k, int mods) { return key_symbols(chord_text(k, static_cast<SDL_Keymod>(kPrimaryMod | mods)), font); };
        s.items.clear();
        s.items.push_back({kNew, "New file", "n", chord(SDLK_N, 0), {}});
        s.items.push_back({kProject, "New project\xE2\x80\xA6", "p", chord(SDLK_N, SDL_KMOD_ALT), {}});
        s.items.push_back({kOpen, "Open a file\xE2\x80\xA6", "o", chord(SDLK_O, 0), {}});
        s.items.push_back({kFind, "Go to file", "f", chord(SDLK_P, 0), {}});
        s.items.push_back({kSearch, "Search in files", "s", chord(SDLK_F, SDL_KMOD_SHIFT), {}});
        s.items.push_back({kFolder, "Open a folder\xE2\x80\xA6", "d", chord(SDLK_O, SDL_KMOD_SHIFT), {}});
        s.items.push_back({kRemote, "Connect to a server\xE2\x80\xA6", "r", "", {}});
        s.items.push_back({kNotes, "Notes", "N", "", {}});
        s.items.push_back({kSettings, "Settings", "c", chord(SDLK_COMMA, 0), {}});
        s.items.push_back({kQuit, "Quit", "q", chord(SDLK_Q, 0), {}});
        const size_t actions = s.items.size();
        u32 shown = 0;
        for (Recent& r : s.recent) {
            if (shown == 9) break;
            if (still_there(r)) s.items.push_back({kRecent, "", std::to_string(++shown), "", r});
        }

        // How it is laid out, top to bottom: the name, what it is, what to
        // do, what was opened lately; and the keys along the bottom of the
        // column. What goes when there is not room, the least useful first:
        // what it is, the name in large letters (it is written small), the
        // keys, and last the oldest of what was opened lately.
        bool logo = font.has(0x2588) && font.has(0x2580) && font.has(0x2584);
        bool tagline = true, hint = true, name = true;
        u32 recent_room = shown, notes_room = static_cast<u32>(s.notes.size());
        auto need = [&] { return (logo ? 3 : name ? 1 : 0) + (tagline ? 2 : 0) + 1 + static_cast<u32>(actions) + (recent_room ? recent_room + 2 : 0) + (notes_room ? notes_room + 2 : 0); };
        u32 room = rows > 6 ? rows - 6 : 0;  // (below the tabs and a blank row; above a blank row, the keys and a blank row)
        if (need() > room) tagline = false;
        if (need() > room) logo = false;
        if (need() > room) name = false;  // (the window's title says it: the keys are worth more)
        if (need() > room) hint = false, room = rows > 4 ? rows - 4 : 0;
        while (need() > room && notes_room > 0) --notes_room;
        while (need() > room && recent_room > 0) --recent_room;
        if (studio) recent_room = shown, notes_room = static_cast<u32>(s.notes.size());  // (the studio frame's page lays them out itself: all kept, for their keys)
        s.items.resize(actions + recent_room);
        for (u32 i = 0; i < notes_room; ++i) s.items.push_back({kNote, "", "", "", s.notes[i]});
        if (s.sel >= static_cast<size_t>(StartUi::kTemplate)) {  // (a template is chosen only on the welcome page)
            if (!studio) s.sel = 0;
        } else {
            s.sel = std::min(s.sel, s.items.size() - 1);
        }
        page_column(cols, s.left, s.width);
        s.box.resize(cols, rows);
        u32 r = 3 + (room > need() ? (room - need()) / 2 : 0);
        auto centred = [&](u32 row, std::string_view text, Ink in) {
            const u32 n = width_of(text);
            put(s.box, font, row, cols > n ? (cols - n) / 2 : 0, text, in);
        };
        if (logo) {  // the name, in blocks of half a cell
            centred(r++, "█   █ ▀ ▄█▄", ink::kAccent);  // █   █ ▀ ▄█▄
            centred(r++, "█▀▄ █ █  █ ", ink::kAccent);    // █▀▄ █ █  █
            centred(r++, "█▄▀ █ █  █▄", ink::kAccent);  // █▄▀ █ █  █▄
        } else if (name) {
            centred(r++, "blit", ink::kAccentStrong);
        }
        if (tagline) {
            centred(r + 1, "a fast IDE", ink::kMuted);
            r += 2;
        }
        r += 1;
        // One left column for every row: the key that does it, then what it
        // is (a file or folder with its icon, as in the side panel), and the
        // shortcut against the right of the column; with too little room the
        // shortcuts go, and then the labels are cut.
        const u32 key_col = s.left, label_col = s.left + 3, right = s.left + s.width;
        u32 label_w = 0, cut_w = 0;
        for (size_t i = 0; i < actions; ++i) {
            label_w = std::max(label_w, width_of(s.items[i].label));
            cut_w = std::max(cut_w, width_of(s.items[i].shortcut));
        }
        const bool with_cuts = label_col + label_w + 3 + cut_w <= right;
        const u32 label_room = (with_cuts ? right - cut_w - 3 : right) - label_col;
        const bool nerd = font.has(0xE5FF) && font.has(0xE61D);  // the font brings file icons of its own
        auto icon = [&](u32 row, u32 col, const FileIcon& ic) {
            if (row >= rows || col + 2 > cols) return;
            u32* cell = s.box.cells.data() + static_cast<size_t>(row) * cols + col;
            if (nerd) {
                cell[0] = (font.glyph(ic.nerd) & (Font::kWide - 1)) | (ic.ink << kCellInkShift);
            } else {
                const u32 slot = font.icon(ic.drawn);
                cell[0] = slot | (ic.ink << kCellInkShift);
                cell[1] = (slot + 1) | (ic.ink << kCellInkShift);
            }
        };
        for (size_t i = 0; i < s.items.size(); ++i) {
            StartUi::Item& it = s.items[i];
            if (i == actions || (i > actions && it.act == kNote && s.items[i - 1].act != kNote)) {  // the heading of those opened lately, and of the notes
                put(s.box, font, r + 1, key_col, it.act == kNote ? "Recent notes" : "Recent", ink::kHeading);
                r += 2;
            }
            it.row = r;
            put(s.box, font, r, key_col, it.key, ink::kAccent);
            if (it.act == kRecent || it.act == kNote) {
                // Its name, and the folder it is in (cut from its start if it is long).
                const std::string& path = it.recent.path;
                const size_t slash = path.find_last_of('/');
                std::string base = slash == std::string::npos ? path : path.substr(slash + 1);
                if (base.empty()) base = path;
                std::string where = tilde_path(slash == std::string::npos ? std::string() : path.substr(0, std::max<size_t>(slash, 1)));
                if (const int tabs = it.recent.dir ? session_tabs(path) : 0; tabs > 0)  // (what opening it brings back)
                    where += " \xC2\xB7 " + std::to_string(tabs) + (tabs == 1 ? " tab" : " tabs");
                icon(r, label_col, file_icon(base, it.recent.dir, false));
                const u32 name_col = label_col + 3;
                const u32 end = put(s.box, font, r, name_col, fit_text(base, right > name_col ? right - name_col : 0), ink::kText);
                if (!where.empty() && end + 2 + 4 <= right) put(s.box, font, r, end + 2, fit_text(where, right - end - 2, true), ink::kMuted);
            } else {
                put(s.box, font, r, label_col, fit_text(it.label, label_room), ink::kText);
                if (with_cuts && !it.shortcut.empty()) put(s.box, font, r, right - width_of(it.shortcut), it.shortcut, ink::kMuted);
            }
            ++r;
        }
        if (hint) {  // the keys, as many as there is room for
            static constexpr Hint hints[] = {{"Enter", "open"}, {"j k", "move"}, {"1-9", "a recent one"}, {"Delete", "off the list"}, {"Ctrl+Tab", "new project"}};
            std::vector<Hint> some(std::begin(hints), std::end(hints));
            if (!recent_room) some.erase(some.begin() + 2, some.begin() + 4);
            put_hints(s.box, font, rows - 2, s.left, fit_hints(some, s.width, font));
        }
    }
    if (s.page == 0 && s.box.cols == cols && !s.items.empty() && (rebuilt || s.lit_sel != s.sel || s.lit_hover != s.hover)) {  // the lit rows: the one chosen, the one under the mouse
        const u32 c0 = s.left > 0 ? s.left - 1 : 0, c1 = std::min(cols, s.left + s.width + 1);
        for (size_t i = 0; i < s.items.size(); ++i) {
            const u32 row = s.items[i].row;
            if (row >= rows) continue;
            const u32 lit = i == s.sel ? kCellSelected : static_cast<int>(i) == s.hover ? kCellHover : 0;
            for (u32 c = c0; c < c1; ++c) {
                u32& cell = s.box.cells[static_cast<size_t>(row) * cols + c];
                cell = (cell & ~(kCellSelected | kCellHover)) | lit;
            }
        }
        s.lit_sel = s.sel;
        s.lit_hover = s.hover;
    }
    if (s.box.cols == cols && rows > 2) {  // the tabs, along the top
        const char* const names[2] = {"Start", "New project"};
        const u32 total = width_of(names[0]) + 4 + width_of(names[1]);
        u32 c = cols > total ? (cols - total) / 2 : 0;
        s.tabs_row = 1;
        for (int t = 0; t < 2; ++t) {
            const u32 n = width_of(names[t]);
            for (u32 x = c > 0 ? c - 1 : 0; x < c + n + 1 && x < cols; ++x) s.box.cells[cols + x] &= ~(kCellSelected | kCellHover);
            put(s.box, font, 1, c, names[t], t == s.page ? ink::kAccentStrong : ink::kMuted);
            if (t == s.page)
                for (u32 x = c > 0 ? c - 1 : 0; x < c + n + 1 && x < cols; ++x) s.box.cells[cols + x] |= kCellSelected;
            s.tab_c[2 * t] = c > 0 ? c - 1 : 0;
            s.tab_c[2 * t + 1] = c + n + 1;
            c += n + 4;
        }
    }
    s.x = p.x0;
    s.y = p.y0;
    s.pad_x = (w - static_cast<int>(cols) * cw) / 2;
    s.pad_y = (h - static_cast<int>(rows) * ch) / 2;
    Popup& q = fd.popups[fd.popup_count++];
    q.x = p.x0;
    q.y = p.y0;
    q.w = w;
    q.h = h;
    q.pad_x = s.pad_x;
    q.pad_y = s.pad_y;
    q.cols = s.box.cols;
    q.rows = s.box.rows;
    q.cells = s.box.cells.data();
    paint_sites(q, s.box);
    paint_ground(fd, PaintPart::kStart, {q.x, q.y, q.x + q.w, q.y + q.h}, "start screen");
    q.border_px = 0;
    q.bg = theme_.bg;
    // (Its cells in the UI's face, but under the studio frame's welcome
    // page, which covers them: drawn in that face, they were drawn after
    // the page, over it.)
    q.ui = !studio;
    q.code_from = s.box.code_rows();
    const Look lk = look();
    if (lk.pill > 0) {  // (the lit row a rounded bar, as in the side panel)
        q.pill = lk.pill;
        // A lit row is lit from the column before its text: its bar starts
        // inside that column, as far before the text as in a floating box
        // (the edge less the inset), or at the column's start if that is
        // nearer.
        q.pill_dx = static_cast<float>(std::max(0, cw - (lk.edge - lk.inset)));
        q.pill_dy = std::round(0.5f * scale_);
    }
    s.spots.clear();
    if (studio) start_studio(fd);
}

// The New project tab, with a kind chosen (a template on the welcome page).
void App::start_template(const std::string& kind) {
    StartUi& s = *start_;
    project_page(true);
    for (size_t i = 0; i < s.kinds.size(); ++i)
        if (s.kinds[i].name == kind) s.kind = i;
    s.rows_again();
    s.form_sel = 1;  // (its name, next)
    s.key = 0;
    dirty_ = true;
}

// The studio frame's welcome page, painted over the start screen's cells
// (which stay, for the keys and the tests): a greeting, the things to do
// first as buttons (with their keys), the projects and files opened lately,
// and the kinds of project to start from.
void App::start_studio(FrameDesc& fd) {
    StartUi& s = *start_;
    UiPaint& ui = *ui_;
    const Chrome c = chrome();
    const Pane& pn = *pane_;
    const int X0 = pn.x0, Y0 = pn.y0, X1 = pn.x1, Y1 = pn.y1;
    ui.over_popups();
    ui.clip(X0, Y0, X1, Y1);
    ui.rect(X0, Y0, X1 - X0, Y1 - Y0, c.bg);
    u64 of = kFnvStart;  // (listed again once a script has added a kind or hidden one)
    auto mix = [&](std::string_view what) { of = fnv1a_step(of, std::hash<std::string_view>{}(what)); };
    if (script_) {
        for (const ScriptUi::ProjectHook& k : script_->project_hooks) mix(k.name), mix(k.description);
        mix("\n");
        for (const ScriptUi::Hidden& h : script_->project_hidden) mix(h.name);
    }
    if (s.templates.empty() || of != s.templates_of) {
        s.templates_of = of;
        s.templates.clear();
        for (const ProjectKind& k : script_project_kinds()) s.templates.emplace_back(k.name, k.description);
        if (s.sel >= static_cast<size_t>(StartUi::kTemplate) + s.templates.size()) s.sel = 0, s.placed = false;
    }
    auto item_of = [&](Act a) -> int {
        for (size_t i = 0; i < s.items.size(); ++i)
            if (s.items[i].act == a) return static_cast<int>(i);
        return -1;
    };
    if (!s.placed)  // (New Project, the main button, is where the keys start)
        if (const int i = item_of(kProject); i >= 0) s.sel = static_cast<size_t>(i);
    auto spot = [&](int x0, int y0, int x1, int y1, int what, PaintSite at = PaintSite::current()) {
        s.spots.push_back({x0, y0, x1, y1, what});
        paint_hit(fd, PaintPart::kStart, {x0, y0, x1, y1}, "item", {}, {}, at);
    };
    auto lit = [&](int what) { return s.hover == what; };
    auto chosen = [&](int what) { return what >= 0 && static_cast<size_t>(what) == s.sel; };
    const int W = std::min(X1 - X0 - pt(64), pt(980));
    const int x0 = X0 + (X1 - X0 - W) / 2;
    size_t recents = 0;
    for (const StartUi::Item& it : s.items) recents += it.act == kRecent;
    const int tiles_rows = static_cast<int>((s.templates.size() + 1) / 2);
    const int notes_h = s.notes.empty() ? 0 : pt(28 + 18) + static_cast<int>(s.notes.size()) * pt(26);
    const int list_h = pt(34) + std::max(static_cast<int>(std::max<size_t>(recents, 2)) * pt(46), notes_h + tiles_rows * pt(58));
    const int total = pt(64) + pt(30) + pt(76) + pt(14) + pt(30) + pt(36) + list_h;
    int y = Y0 + std::max(pt(36), (Y1 - Y0 - pt(36) - total) / 2);

    // The greeting.
    {
        // The wordmark: "blit" set large, its caret a block of the theme's
        // accent; beside it, plainly, where things stand.
        const int ww = ui.text(x0 - pt(2), y, pt(56), "blit", 44, c.text, true);
        ui.rect(x0 + ww + pt(2), y + pt(12), pt(14), pt(36), c.accent);
        const int fx = x0 + ww + pt(34);
        ui.rect(fx - pt(16), y + pt(10), std::max(1, pt(1)), pt(40), c.line);
        size_t n_recent = 0;
        for (const StartUi::Item& it : s.items) n_recent += it.act == kRecent;
        ui.text(fx, y + pt(8), pt(20), "No project open", 13, c.text, true);
        ui.text(fx, y + pt(28), pt(20), std::to_string(n_recent) + (n_recent == 1 ? " recent project \xC2\xB7 " : " recent projects \xC2\xB7 ") + std::to_string(s.templates.size()) + " templates", 12, c.muted, false, W - (fx - x0));
        y += pt(64) + pt(30);
    }
    // The things to do first, as buttons: New project the main one.
    {
        struct Big {
            Act act;
            UiIcon icon;
            const char* title;
            const char* what;
        };
        static constexpr Big bigs[] = {{kProject, UiIcon::kPlus, "New project", "From a template"},
#if defined(__APPLE__)
                                       {kFolder, UiIcon::kFolderOpen, "Open a folder", "A project on this Mac"},
#else
                                       {kFolder, UiIcon::kFolderOpen, "Open a folder", "A project on this machine"},
#endif
                                       {kOpen, UiIcon::kFile, "Open a file", "By its path"},
                                       {kRemote, UiIcon::kServer, "Connect to a server", "Over SSH, or a container"},
                                       {kNotes, UiIcon::kBook, "Notes", "In their own window"}};
        const int n_bigs = static_cast<int>(std::size(bigs)), gap = pt(12), bw = (W - gap * (n_bigs - 1)) / n_bigs, bh = pt(76);
        int x = x0;
        for (const Big& b : bigs) {
            const int i = item_of(b.act);
            const bool main = b.act == kProject;
            // (The first filled with the theme's accent, its words in what
            // reads on it; the others ruled boxes on the ground. The one the
            // keys are on has a rule along its top in the accent.)
            const float* fill = main ? c.accent : lit(i) ? c.hover : c.bg;
            const float* ink = main ? c.on_accent : c.text;
            const float* quiet = main ? c.on_accent : c.muted;
            ui.frame(x, y, bw, bh, main ? c.accent : c.line, fill, 0, std::max(1, pt(1)));
            if (chosen(i)) ui.rect(x, y - pt(5), bw, pt(3), c.accent);
            const float* hues[] = {c.on_accent, c.blue, c.green, c.purple, c.amber};
            static_assert(std::size(hues) == std::size(bigs));
            ui.icon(b.icon, x + pt(14), y + pt(14), pt(18), hues[&b - bigs]);
            if (i >= 0 && !s.items[static_cast<size_t>(i)].shortcut.empty() && ui.text_w(s.items[static_cast<size_t>(i)].shortcut, 11.5f) + pt(12 + 6) <= bw - pt(14 + 18))  // (none where it would lie over the icon)
                ui.text_end(x + bw - pt(12), y + pt(12), pt(20), s.items[static_cast<size_t>(i)].shortcut, 11.5f, quiet);
            ui.text(x + pt(14), y + pt(40), pt(18), b.title, 13.5f, ink, true, bw - pt(28));
            ui.text(x + pt(14), y + pt(56), pt(16), b.what, 11.5f, quiet, false, bw - pt(28));
            if (i >= 0) spot(x, y, x + bw, y + bh, i);
            x += bw + gap;
        }
        y += bh + pt(14);
    }
    // The rest, as smaller buttons in a row.
    {
        struct Small {
            Act act;
            UiIcon icon;
            const char* title;
        };
        static constexpr Small smalls[] = {{kNew, UiIcon::kPlus, "New file"}, {kFind, UiIcon::kSearch, "Go to file"}, {kSearch, UiIcon::kList, "Search in files"},
                                           {kSettings, UiIcon::kGear, "Settings"}, {kQuit, UiIcon::kClose, "Quit"}};
        int x = x0 - pt(8);
        const int bh = pt(30);
        for (const Small& b : smalls) {
            const int i = item_of(b.act);
            if (i < 0) continue;
            const std::string& cut = s.items[static_cast<size_t>(i)].shortcut;
            const int bw = pt(8) + pt(14) + pt(7) + ui.text_w(b.title, 12.5f) + (cut.empty() ? 0 : pt(8) + ui.text_w(cut, 11.5f)) + pt(10);
            if (x + bw > x0 + W) break;
            if (chosen(i)) ui.rect(x, y + bh - pt(2), bw, pt(2), c.accent);
            else if (lit(i)) ui.rect(x, y, bw, bh, c.hover, static_cast<float>(pt(7)));
            ui.icon(b.icon, x + pt(8), y + (bh - pt(14)) / 2, pt(14), c.muted);
            const int tx = x + pt(8) + pt(14) + pt(7);
            const int tw = ui.text(tx, y, bh, b.title, 12.5f, c.text);
            if (!cut.empty()) ui.text(tx + tw + pt(8), y, bh, cut, 11.5f, c.faint);
            spot(x, y, x + bw, y + bh, i);
            x += bw + pt(6);
        }
        y += bh + pt(36);
    }
    // Opened lately, and the templates beside them.
    const int lw = W * 56 / 100, rx = x0 + lw + pt(36), rw = x0 + W - rx;
    {
        int ly = y;
        ui.text(x0, ly, pt(22), "Recent projects", 13, c.text, true);
        ly += pt(34);
        if (!recents) {
            ui.frame(x0, ly, lw, pt(84), c.line, c.bg, static_cast<float>(pt(10)), std::max(1, pt(1) / 2));
            ui.text_mid(x0 + lw / 2, ly + pt(18), pt(22), "Nothing opened yet", 13, c.muted, true);
            ui.text_mid(x0 + lw / 2, ly + pt(42), pt(20), "Folders and files you open are listed here.", 12, c.muted);
        }
        const int rh = pt(46);
        for (size_t i = 0; i < s.items.size(); ++i) {
            const StartUi::Item& it = s.items[i];
            if (it.act != kRecent) continue;
            if (ly + rh > Y1 - pt(40)) break;
            const int what = static_cast<int>(i);
            if (chosen(what)) ui.rect(x0 - pt(8), ly, lw + pt(16), rh, c.sel, static_cast<float>(pt(8)));
            else if (lit(what)) ui.rect(x0 - pt(8), ly, lw + pt(16), rh, c.hover, static_cast<float>(pt(8)));
            const std::string& path = it.recent.path;
            const size_t slash = path.find_last_of('/');
            std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
            if (name.empty()) name = path;
            std::string where = tilde_path(slash == std::string::npos ? std::string() : path.substr(0, std::max<size_t>(slash, 1)));
            const FileIcon fi = file_icon(name, it.recent.dir, false);
            // A project's tile: its initial on a colour of its own.
            const int t = pt(30), ty = ly + (rh - t) / 2;
            if (it.recent.dir) {
                // (A project's mark: its first two letters in one of the
                // theme's hues, by its name, on a square tinted with it.)
                const float* hues[] = {c.blue, c.purple, c.green, c.amber, c.red, c.key, c.accent};
                const float* hue = hues[std::hash<std::string>{}(name) % std::size(hues)];
                float tile[4];
                for (int k = 0; k < 3; ++k) tile[k] = c.bg[k] + (hue[k] - c.bg[k]) * 0.16f;
                tile[3] = 1;
                ui.rect(x0, ty, t, t, tile, static_cast<float>(pt(3)));
                std::string initial(utf8_head(name, 2));
                if (!initial.empty() && initial[0] >= 'a' && initial[0] <= 'z') initial[0] = static_cast<char>(initial[0] - 32);
                ui.text_mid(x0 + t / 2, ty, t, initial, 12, hue, true);
            } else {
                ui.rect(x0, ty, t, t, c.chrome, static_cast<float>(pt(7)));
                ui.icon(UiIcon::kFile, x0 + (t - pt(16)) / 2, ty + (t - pt(16)) / 2, pt(16), theme_.palette[fi.ink]);
            }
            const int tx = x0 + t + pt(12);
            std::string right = it.key;
            if (const int tabs = it.recent.dir ? session_tabs(path) : 0; tabs > 0) where += "  \xC2\xB7  " + std::to_string(tabs) + (tabs == 1 ? " tab" : " tabs");
            const int kw = pt(20);
            ui.text(tx, ly + pt(5), pt(20), name, 13, c.text, true, lw - t - pt(12) - kw - pt(8));
            ui.text(tx, ly + pt(23), pt(18), where, 11.5f, c.muted, false, lw - t - pt(12) - kw - pt(8));
            ui.frame(x0 + lw - kw, ly + (rh - kw) / 2, kw, kw, c.line, c.bg, static_cast<float>(pt(5)), std::max(1, pt(1) / 2));
            ui.text_mid(x0 + lw - kw / 2, ly + (rh - kw) / 2, kw, right, 11, c.muted);
            spot(x0 - pt(8), ly, x0 + lw + pt(8), ly + rh, what);
            ly += rh;
        }
    }
    {
        int ty = y;
        // The notes opened lately, under the Notes button (only where some were).
        bool notes_heading = false;
        for (size_t i = 0; i < s.items.size(); ++i) {
            const StartUi::Item& it = s.items[i];
            const int rh = pt(26);
            if (it.act != kNote || ty + rh > Y1 - pt(40)) continue;
            if (!notes_heading) ui.text(rx, ty, pt(22), "Recent notes", 13, c.text, true), ty += pt(28), notes_heading = true;
            const int what = static_cast<int>(i);
            if (chosen(what)) ui.rect(rx - pt(8), ty, rw + pt(16), rh, c.sel, static_cast<float>(pt(6)));
            else if (lit(what)) ui.rect(rx - pt(8), ty, rw + pt(16), rh, c.hover, static_cast<float>(pt(6)));
            ui.icon(UiIcon::kFile, rx, ty + (rh - pt(14)) / 2, pt(14), c.amber);
            const std::string place = s.notes_folders.place(it.recent.path), in(s.notes_folders.inner(place));
            // (Where it is: in another folder than the notes', that one's name first.)
            std::string folder = s.notes_folders.key(s.notes_folders.of(place)) + (in.contains('/') ? in.substr(0, in.find_last_of('/')) : std::string());
            if (folder.ends_with(':')) folder.pop_back();
            const int nx = rx + pt(22), nw = ui.text(nx, ty, rh, std::string(note_title(in)), 13, c.text, false, rw - pt(22));
            if (!folder.empty() && nw + pt(50) < rw) ui.text(nx + nw + pt(8), ty, rh, folder, 11.5f, c.muted, false, rw - pt(30) - nw);
            spot(rx - pt(8), ty, x0 + W + pt(8), ty + rh, what);
            ty += rh;
        }
        if (notes_heading) ty += pt(18);
        ui.text(rx, ty, pt(22), "Start from a template", 13, c.text, true);
        ty += pt(34);
        // (Each kind's icon in one of the theme's hues.)
        struct Look1 {
            const char* kind;
            UiIcon icon;
            const float* hue;
        };
        const Look1 looks[] = {{"C++", UiIcon::kCube, c.blue},     {"C", UiIcon::kFile, c.key},          {"HIP", UiIcon::kGpu, c.red},
                               {"Python", UiIcon::kFlask, c.amber}, {"Verilog", UiIcon::kWave, c.purple}, {"FPGA", UiIcon::kChip, c.purple},
                               {"STM32", UiIcon::kChip, c.amber},   {"ESP-IDF", UiIcon::kBolt, c.green},  {"MATLAB", UiIcon::kChart, c.accent},
                               {"FreeRTOS", UiIcon::kChip, c.green},
                               {"Arduino", UiIcon::kChip, c.blue},  {"PlatformIO", UiIcon::kChip, c.key}, {"Zephyr", UiIcon::kChip, c.purple}};
        const int gap = pt(10), tw = (rw - gap) / 2, th = pt(50);
        for (size_t j = 0; j < s.templates.size(); ++j) {
            const int tx = rx + static_cast<int>(j % 2) * (tw + gap), yy = ty + static_cast<int>(j / 2) * (th + pt(8));
            if (yy + th > Y1 - pt(40)) break;
            const std::string& kind = s.templates[j].first;
            UiIcon icon = UiIcon::kCube;
            const float* hue = c.muted;
            for (const Look1& l : looks)
                if (kind == l.kind) icon = l.icon, hue = l.hue;
            const int what = StartUi::kTemplate + static_cast<int>(j);
            ui.frame(tx, yy, tw, th, chosen(what) ? c.accent : c.line, lit(what) ? c.hover : c.bg, 0, std::max(1, pt(1)));
            const int sq = pt(32), sy = yy + (th - sq) / 2;
            float sqf[4];
            for (int k = 0; k < 3; ++k) sqf[k] = c.bg[k] + (hue[k] - c.bg[k]) * 0.14f;
            sqf[3] = 1;
            ui.rect(tx + pt(9), sy, sq, sq, sqf, static_cast<float>(pt(3)));
            ui.icon(icon, tx + pt(9) + (sq - pt(18)) / 2, sy + (sq - pt(18)) / 2, pt(18), hue);
            const int nx = tx + pt(9) + sq + pt(10);
            ui.text(nx, yy + pt(7), pt(18), kind, 13, c.text, true, tx + tw - nx - pt(8));
            ui.text(nx, yy + pt(25), pt(16), s.templates[j].second, 11, c.muted, false, tx + tw - nx - pt(8));
            spot(tx, yy, tx + tw, yy + th, what);
        }
    }
    // The keys, along the bottom.
    {
        // (Written as the rest of blit writes keys here: the Mac's symbols
        // there, words elsewhere; the recent ones' numbers only with some.)
        const bool listed = s.sel < s.items.size() && (s.items[s.sel].act == kRecent || s.items[s.sel].act == kNote);  // (one of those opened lately is chosen: what else can be done with it)
        const std::string keys = key_symbols("Enter", *font_) + "  Open      \xE2\x86\x90\xE2\x86\x91\xE2\x86\x93\xE2\x86\x92  Move      " +
                                 (listed ? key_symbols("Delete", *font_) + "  Off the list      " : recents ? std::string("1\xE2\x80\x93") + std::to_string(std::min<size_t>(9, recents)) + "  Recent      " : std::string()) +
                                 key_symbols("Ctrl+Tab", *font_) + "  New project      Esc  Empty file" +
                                 (command_keys_now("Open the manual").empty() ? std::string() : "      " + command_keys_now("Open the manual") + "  The manual");
        ui.text_mid((X0 + X1) / 2, Y1 - pt(34), pt(22), keys, 11.5f, c.muted);
    }
    ui.unclip();
}

// ---------------------------------------------------------------- the New project tab

// The New project tab from anywhere (Cmd+Option+N): the start screen again,
// in a new empty tab, at that tab.
void App::project_anywhere() {
    if (!start_) return;
    StartUi& s = *start_;
    if (!start_shown()) {
        tab_new();
        s.doc = pane_->doc->id;
        s.on = s.summoned = true;
    }
    project_page(true);
}

void App::project_page(bool on) {
    StartUi& s = *start_;
    s.page = on ? 1 : 0;
    if (on) {
        // The kinds there are now (init.lua may have added some since), each with what was set for it.
        const std::string was = s.chosen() ? s.chosen()->name : std::string();
        s.kinds = script_project_kinds();
        s.kind = 0;
        for (size_t i = 0; i < s.kinds.size(); ++i) {
            if (s.kinds[i].name == was) s.kind = i;
            ProjectValues& v = s.values[s.kinds[i].name];
            for (const auto& [k, d] : project_defaults(s.kinds[i].fields)) v.try_emplace(k, d);
        }
        if (s.where.empty()) {
            // (The folder the window has open, or the one a repository open
            // there is in; else the folder blit was started in (from Finder
            // or `open` that is /): where that is one of the user's and no
            // repository's own, a folder to make projects in. Else ~/Dev,
            // else home.)
            const std::string home = home_dir();
            const std::string h = !home.empty() ? home : "/";
            auto fits = [&](const std::string& d) { return h != "/" && d.starts_with(h + "/") && fs_kind(d) == 2 && fs_kind(d + "/.git") == 0 && fs_kind(d + "/.jj") == 0; };
            std::string open = panel_root() && !is_remote(*panel_root()) ? *panel_root() : std::string();
            while (open.size() > 1 && open.ends_with('/')) open.pop_back();
            if (!open.empty() && (fs_kind(open + "/.git") != 0 || fs_kind(open + "/.jj") != 0)) open = open.substr(0, open.rfind('/'));
            char here[4096];
            const std::string cwd = ::getcwd(here, sizeof here) ? here : "";
            if (fits(open)) s.where = open;
            else if (fits(cwd)) s.where = cwd;
            else s.where = fs_kind(h + "/Dev") == 2 ? h + "/Dev" : h;
        }
        // (A name already made into a project there: not offered again; and
        // the form opens at its first row, the kind.)
        if (!s.name.empty() && fs_kind(s.where + "/" + s.name) != 0) s.name.clear();
        s.rows_again();
        s.form_sel = 0;
        project_facts();
    } else if (s.create_wanted) {  // (left before what Create waits for had come: not made then, with the page gone)
        s.create_wanted = s.creating = false;
    }
    s.error.clear();
    s.key = 0;
    dirty_ = true;
}

// The chosen row's value a step along: the next choice (or the one before), a switch the other way.
void App::project_change(int by) {
    StartUi& s = *start_;
    if (s.form_sel >= s.form.size() || s.kinds.empty()) return;
    const StartUi::Row row = s.form[s.form_sel];
    auto step = [&](const std::vector<std::string>& choices, std::string& v) {
        if (choices.empty()) return;
        size_t at = 0;
        for (size_t i = 0; i < choices.size(); ++i)
            if (choices[i] == v) at = i;
        const i64 n = static_cast<i64>(choices.size());
        v = choices[static_cast<size_t>(((static_cast<i64>(at) + by) % n + n) % n)];
    };
    switch (row.what) {
        case kFormKind: {
            const i64 n = static_cast<i64>(s.kinds.size());
            s.kind = static_cast<size_t>(((static_cast<i64>(s.kind) + by) % n + n) % n);
            break;
        }
        case kFormGit: s.git = !s.git; break;
        case kFormField: {
            const ProjectField& f = s.chosen()->fields[row.field];
            std::string& v = s.kind_values()[f.key];
            if (f.kind == ProjectField::kSwitch) v = v == "true" ? "false" : "true";
            else if (f.kind == ProjectField::kChoice) step(f.choices, v);
            else return;
            s.touched.push_back(s.chosen()->name + "\t" + f.key);
            break;
        }
        default: return;
    }
    s.error.clear();
    s.rows_again();
    dirty_ = true;
}

// A row of text, typed into (in the box along the top): typed, if given, is what it starts with.
void App::project_edit(const std::string& typed) {
    StartUi& s = *start_;
    if (s.form_sel >= s.form.size() || s.kinds.empty()) return;
    const StartUi::Row row = s.form[s.form_sel];
    auto done = [this](std::string key) {
        return [this, key](const std::string& v) {
            project_set(key, v);
            dirty_ = true;
        };
    };
    switch (row.what) {
        case kFormName: find_choose(kFindInput, "Name", typed.empty() ? s.name : typed, done("name"), !typed.empty()); break;
        case kFormWhere: {  // a folder: the box that opens folders, starting where it is set
            std::string start = typed.empty() ? tilde_path(s.where) + "/" : typed;
            find_choose(kFindFolder, "Make it in", start, done("where"));
            break;
        }
        case kFormField: {
            const ProjectField& f = s.chosen()->fields[row.field];
            if (f.kind == ProjectField::kLibraries) {
                project_libraries(typed);
                return;
            }
            if (f.kind == ProjectField::kChoice && f.choices.size() > kStepped) {  // (more than one steps through: the box that searches them)
                std::vector<std::string> items;
                items.reserve(f.choices.size());
                for (const std::string& c : f.choices) {
                    const FpgaBoard* b = f.key == "board" ? fpga_board_named(c) : nullptr;
                    const McuBoard* mcu = f.key == "board" && !b ? mcu_board_named(c) : nullptr;
                    items.push_back(b ? c + " \xC2\xB7 " + b->part : mcu ? c + " \xC2\xB7 " + mcu->chip : c);
                }
                find_choose_item(f.label, std::move(items), [set = done(f.key), choices = f.choices](int i) {
                    if (i >= 0 && static_cast<size_t>(i) < choices.size()) set(choices[static_cast<size_t>(i)]);
                }, typed);
                break;
            }
            if (f.kind != ProjectField::kText) {
                if (typed.empty()) project_change(1);
                return;
            }
            find_choose(kFindInput, f.label, typed.empty() ? s.kind_values()[f.key] : typed, done(f.key), !typed.empty());
            break;
        }
        case kFormKind:
        case kFormGit:
            if (typed.empty()) project_change(1);
            break;
        case kFormCreate: break;
    }
}

// What the machine the project goes on has: looked for on a thread of its
// own (on another machine, round trips, once its connection is up), and
// never waited for here: what wants it (the libraries' search, Create)
// goes on when it has come (start_sync).
void App::project_facts() {
    StartUi& s = *start_;
    if (s.facts.for_where == s.where && !s.facts.stale()) return;  // (looked for already, or being looked for)
    s.facts = {};
    s.facts.for_where = s.where;
    s.facts_stop.request_stop();  // (the one looking for the last Location: what it finds is not wanted)
    s.facts_stop = cpp_job([where = s.where](const std::stop_token& stop) -> std::function<void(App&)> {
        StartUi::Facts f;
        f.for_where = where;
        std::string host, there;
        const bool remote = split_remote(where, &host, &there);
        auto access = [&](const std::string& path) { return path.empty() ? path : remote ? remote_path(host, path) : path; };
        // (Each a round trip or more there: one no longer wanted stops between them.)
        auto go = [&] { return !stop.stop_requested(); };
        if (!reached(where, stop)) {
            f.unreached = remote_error(where);
        } else if (go()) {
            f.vcpkg_root = vcpkg_root(where);
            f.vcpkg_access = access(f.vcpkg_root);
            if (go()) f.vcpkg_ports = vcpkg_ports(f.vcpkg_access, !remote);  // (a description each: a file each, too many round trips there)
            if (go()) f.vcpkg_baseline = vcpkg_baseline(f.vcpkg_access);
            if (go()) f.rocm_root = rocm_root(where);
            f.rocm_access = access(f.rocm_root);
            if (go()) f.rocm_packages = rocm_packages(f.rocm_access);
            const std::string dir = remote ? where : std::string();
            if (go() && !f.rocm_root.empty()) f.gpus = gpu_targets(dir, f.rocm_root);
            std::string out;
            if (go() && fs_run(dir, "command -v uv >/dev/null 2>&1 || { echo blit-no-uv; exit 1; }; uv --version", &out, 5000, stop) && out.starts_with("uv ")) {
                f.uv = true;
                f.uv_version = out.substr(3, out.find_first_of(" \n", 3) - 3);
            } else if (out.starts_with("blit-no-uv")) {
                f.uv_missing = not_installed("uv", host);
            }
            bool pkgconfig = true;
            if (go()) f.pkgconfig = pkgconfig_modules(dir, &pkgconfig);
            if (!pkgconfig) f.pkgconfig_missing = not_installed("pkg-config", host);
            // (The kinds' tools, in one round trip: on the PATH, Vivado and
            // MATLAB where they install themselves too, as blit finds them.)
            if (go()) {
                f.tools = " ";
                out.clear();
                // (In sh, whatever the login shell is: zsh stops at a pattern that matches nothing.)
                fs_run(dir,
                       "/bin/sh -c '" + amd_function() +
                       "there() { for f in \"$@\"; do [ -x \"$f\" ] && return 0; done; return 1; }; "
                       "for p in iverilog verilator dfu-util probe-rs yosys nextpnr-ice40 icepack nextpnr-ecp5 ecppack nextpnr-himbaechel gowin_pack nextpnr-xilinx xc7frames2bit arduino-cli; do command -v $p >/dev/null 2>&1 && echo \"have $p\"; done; "
                       // (Arm's GCC where the STM32 kind's toolchain file looks for it too.)
                       "{ command -v arm-none-eabi-gcc >/dev/null 2>&1 || there " + arm_gcc_patterns() + "; } && echo \"have arm-none-eabi-gcc\"; "
                       "{ command -v vivado >/dev/null 2>&1 || [ -n \"$(amd vivado)\" ]; } && echo \"have vivado\"; "
                       // (Where Quartus's installer puts it, as the project's Makefile looks.)
                       "{ command -v quartus_sh >/dev/null 2>&1 || there ~/intelFPGA*/*/quartus/bin/quartus_sh ~/altera*/*/quartus/bin/quartus_sh /opt/intelFPGA*/*/quartus/bin/quartus_sh "
                       "/opt/altera*/*/quartus/bin/quartus_sh; } && echo \"have quartus_sh\"; "
                       // (Where their own installers put them, as the builds look.)
                       "{ command -v pio >/dev/null 2>&1 || there ~/.platformio/penv/bin/pio ~/.local/bin/pio; } && echo \"have pio\"; "
                       "{ command -v west >/dev/null 2>&1 || there ~/zephyrproject/.venv/bin/west ~/.local/bin/west; } && echo \"have west\"; "
                       "command -v nextpnr-himbaechel-gowin >/dev/null 2>&1 && echo \"have nextpnr-himbaechel\"; "
                       "{ command -v matlab >/dev/null 2>&1 || there " + matlab_patterns() + "; } && echo \"have matlab\"; true'",
                       &out, 10'000, stop);
                for (size_t at = 0; at < out.size();) {
                    const size_t nl = std::min(out.find('\n', at), out.size());
                    std::string_view line(out.data() + at, nl - at);
                    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.remove_suffix(1);
                    if (line.starts_with("have ")) f.tools += std::string(line.substr(5)) + " ";
                    at = nl + 1;
                }
                if (!remote && f.tools.find(" vivado ") == std::string::npos && !vivado_installed("").empty()) f.tools += "vivado ";
                if (!remote && f.tools.find(" matlab ") == std::string::npos && !matlab_runner().program.empty()) f.tools += "matlab ";  // (or Octave, in its place)
            }
            if (go()) f.idf_missing = esp_idf_missing(where, {}, &f.idf_needs);
            if (go() && !reached(where, stop)) {  // (it went while it was asked: what it did not answer is not known either)
                f = {};
                f.for_where = where;
                f.unreached = remote_error(where);
            }
        }
        f.found_ns = now_ns();
        f.done = go();
        return [f = std::move(f)](App& app) mutable {  // (the form takes what was found)
            if (!f.done || app.start_->facts.for_where != f.for_where) return;
            app.start_->facts = std::move(f);
            app.start_sync();
        };
    });
    ++s.gen;
}

// The facts waited for (for the tests: 60 s at most), and taken.
void App::project_facts_wait() {
    StartUi& s = *start_;
    project_facts();
    settle_until([&] { return s.facts.done; }, 60'000);
    start_sync();
}

// Something a thread of the start screen has found: the facts become
// defaults (and what waited for them goes on: the libraries' search, or
// making the project).
void App::start_sync() {
    if (!start_) return;
    StartUi& s = *start_;
    project_facts_apply();
    const bool facts = s.facts.done;
    if (facts && s.create_wanted) {
        s.create_wanted = false;
        s.creating = false;
        project_create();
    }
    if (facts && s.libraries_wanted) {
        s.libraries_wanted = false;
        const bool still = start_shown() && s.page == 1 && !find_open_ && s.form_sel < s.form.size() && s.form[s.form_sel].what == kFormField &&
                           s.chosen()->fields[s.form[s.form_sel].field].key == s.libraries_key;
        if (still) project_libraries(s.libraries_typed);
    }
    ++s.gen;
    dirty_ = true;
}

// PyPI's most downloaded packages, fetched (none: why not): their list
// opens if it was asked for.
void App::pypi_listed(std::vector<VcpkgPort> got, std::string why) {
    StartUi& s = *start_;
    s.pypi_loading = false;
    s.pypi_failed = got.empty();
    s.pypi = std::move(got), s.pypi_why = std::move(why);
    if (std::exchange(s.pypi_wanted, false)) {
        s.error.clear();
        if (start_shown()) project_libraries();
    }
    ++s.gen;
    dirty_ = true;
}

// What was found, as defaults: the GPUs there, uv if it is there (for the
// fields not set by hand).
void App::project_facts_apply() {
    StartUi& s = *start_;
    if (!s.facts.done || s.facts.applied) return;
    s.facts.applied = true;
    if (!s.facts.unreached.empty()) return;  // (nothing found, and nothing found missing)
    auto set = [&](const std::string& kind, const std::string& key, const std::string& value) {
        if (value.empty() || std::find(s.touched.begin(), s.touched.end(), kind + "\t" + key) != s.touched.end()) return;
        if (const auto it = s.values.find(kind); it != s.values.end()) it->second[key] = value;
    };
    set("HIP", "gpu", s.facts.gpus);
    set("Python", "manager", s.facts.uv ? "uv" : "pip");
    s.rows_again();  // (the fields a value shows: pip's build backends, not uv's)
}

// A row of libraries: those of its source to choose from, those chosen
// ticked; choosing one adds it (or takes it away), and the list comes back
// for the next.
void App::project_libraries(const std::string& typed) {
    StartUi& s = *start_;
    if (s.form_sel >= s.form.size() || s.form[s.form_sel].what != kFormField) return;
    const ProjectField& field = s.chosen()->fields[s.form[s.form_sel].field];
    const std::string key = field.key, source = field.source;
    if (source != "pypi") {  // (what the machine has: until it has been looked at, the form says so, and the search opens when it has)
        if (!s.facts.done || s.facts.stale()) {
            project_facts();
            s.libraries_wanted = true;
            s.libraries_key = key;
            s.libraries_typed = typed;
            s.error.clear();
            s.key = 0;
            ++s.gen;
            dirty_ = true;
            return;
        }
    }
    const std::vector<VcpkgPort>* list = nullptr;
    std::string prompt, missing;
    if (source != "pypi" && !s.facts.unreached.empty()) missing = s.unreached_said();
    if (source == "vcpkg") {
        list = &s.facts.vcpkg_ports, prompt = "Library (vcpkg)";
        if (missing.empty() && s.facts.vcpkg_root.empty()) missing = "vcpkg is not to be found: VCPKG_ROOT says where it is (or clone it to ~/vcpkg).";
    } else if (source == "rocm") {
        list = &s.facts.rocm_packages, prompt = "ROCm library";
        if (missing.empty() && s.facts.rocm_root.empty()) missing = "ROCm is not to be found: ROCM_PATH says where it is (else /opt/rocm).";
    } else if (source == "pkg-config") {
        list = &s.facts.pkgconfig, prompt = "pkg-config module";
        std::string host, there;
        split_remote(s.where, &host, &there);
        if (!missing.empty()) {}  // (said already)
        else if (!s.facts.pkgconfig_missing.empty()) missing = s.facts.pkgconfig_missing + ".";
        else if (list->empty()) missing = "pkg-config has no modules on " + machine_name(host) + ".";
    } else if (source == "pypi") {
        if (s.pypi.empty() && !s.pypi_failed) {  // (fetched on a thread: the list opens when it comes)
            if (!s.pypi_loading) {
                s.pypi_loading = true;
                cpp_job([cache = grammar_dir() + "/cache"](const std::stop_token& stop) -> std::function<void(App&)> {
                    std::string why;
                    std::vector<VcpkgPort> got = pypi_top(cache, &why, stop);
                    return [got = std::move(got), why = std::move(why)](App& app) mutable { app.pypi_listed(std::move(got), std::move(why)); };
                });
            }
            s.pypi_wanted = true;
            s.error = "Fetching PyPI's most downloaded packages\xE2\x80\xA6";
            s.key = 0;
            dirty_ = true;
            return;
        }
        list = &s.pypi, prompt = "PyPI package";
    }
    if (!list || !missing.empty()) {
        s.error = list ? missing : "No lookup called " + source + ".";
        s.key = 0;
        dirty_ = true;
        return;
    }
    // (PyPI's list is its most downloaded: any other is named as it is. One
    // chosen may say which versions, or extras: it is known by its name.)
    const bool by_name = source == "pypi";
    std::vector<std::string> chosen = by_name ? pypi_requirements(s.kind_values()[key]) : str_owned(str_words(s.kind_values()[key], " "));
    if (by_name)
        for (std::string& c : chosen) c = pypi_name(c);
    std::vector<std::string> items;
    items.reserve(list->size() + 1);
    if (by_name) items.push_back("  Another package, by its exact name\xE2\x80\xA6");
    for (const VcpkgPort& p : *list) {
        const bool on = std::find(chosen.begin(), chosen.end(), by_name ? pypi_name(p.name) : p.name) != chosen.end();
        items.push_back(std::string(on ? "\xE2\x9C\x93 " : "  ") + p.name + (p.version.empty() ? "" : "  " + p.version) + (p.description.empty() ? "" : "  \xE2\x80\x94 " + p.description));
    }
    auto toggle = [this, key, by_name](const std::vector<std::string>& some) {
        StartUi& t = *start_;
        std::vector<std::string> have = by_name ? pypi_requirements(t.kind_values()[key]) : str_owned(str_words(t.kind_values()[key], " "));
        for (const std::string& one : some) {
            const auto at = std::ranges::find_if(have, [&](const std::string& h) { return by_name ? pypi_name(h) == pypi_name(one) : h == one; });
            if (at == have.end()) have.push_back(one);
            else if (*at == one || one.find_first_of("[<>=!~") == std::string::npos) have.erase(at);
            else *at = one;  // (other versions of it, or extras, asked for)
        }
        std::string names;
        for (const std::string& h : have) names += (names.empty() ? "" : " ") + h;
        project_set(key, names);
        project_libraries();  // (the next)
    };
    auto chose = [this, list, by_name, toggle](const std::vector<int>& some) {
        if (by_name && some.size() == 1 && some[0] == 0) {
            find_choose(kFindInput, "PyPI package", "", [toggle](const std::string& asked) -> std::string {
                std::vector<std::string> packages = pypi_requirements(asked);
                for (std::string& one : packages) {
                    const std::string wanted = pypi_requirement(one);
                    if (wanted.empty()) return "\"" + one + "\" is not a package's name, as numpy, pandas[excel] or pandas>=2,<3 are";
                    one = wanted;
                }
                if (!packages.empty()) toggle(packages);
                return {};
            });
            return;
        }
        std::vector<std::string> names;
        for (const int i : some)
            if (const int at = i - (by_name ? 1 : 0); at >= 0 && static_cast<size_t>(at) < list->size()) names.push_back((*list)[static_cast<size_t>(at)].name);
        if (!names.empty()) toggle(names);
    };
    find_choose_item(prompt, std::move(items), [chose](int i) {
        if (i >= 0) chose({i});
    }, typed);
    find_on_mark(chose);
    // (PyPI's list not had: why, under where it would be.)
    if (by_name && s.pypi.empty() && !s.pypi_why.empty()) find_ask_footer(s.pypi_why, true);
}

// What is wrong, said on the form.
void App::project_wrong(std::string why) {
    StartUi& s = *start_;
    s.error = std::move(why);
    s.key = 0;
    ++s.gen;
    dirty_ = true;
}

// A value set by its key: kind, name, where, git, or one of the kind's fields.
void App::project_set(const std::string& key, const std::string& value) {
    StartUi& s = *start_;
    if (s.kinds.empty()) project_page(true);
    if (key == "kind") {
        for (size_t i = 0; i < s.kinds.size(); ++i)
            if (s.kinds[i].name == value) s.kind = i;
    } else if (key == "name") {
        s.name = value;
    } else if (key == "where") {
        std::string w = from_tilde(value);
        while (w.size() > 1 && w.back() == '/') w.pop_back();
        s.where = w;
        project_facts();
    } else if (key == "git") {
        s.git = value == "true" || value == "on" || value == "1";
    } else if (const ProjectKind* k = s.chosen()) {
        for (const ProjectField& f : k->fields)
            if (f.key == key) {
                ProjectValues& v = s.kind_values();
                v[key] = f.kind == ProjectField::kSwitch ? (value == "true" || value == "on" || value == "1" ? "true" : "false") : value;
                s.touched.push_back(k->name + "\t" + key);
                // (How CMake uses each of vcpkg's or ROCm's libraries, from its usage notes, is read when the project is made, on its thread.)
            }
    }
    s.error.clear();
    s.rows_again();
    s.key = 0;
    dirty_ = true;
}

namespace {

// A name a folder (and the build systems' targets) can have.
bool good_name(const std::string& n) {
    if (n.empty() || !std::isalnum(static_cast<unsigned char>(n[0]))) return false;
    for (const char c : n)
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_' && c != '.') return false;
    return true;
}

}  // namespace

// The project made: its folder and files written on a thread of its own
// (the form says "Creating…" meanwhile, and goes on answering), then
// project_created opens it. What the machine has is waited for first (what
// is made depends on it), if it has not come. False: not started (the
// form says why), or one is under way.
bool App::project_create() {
    StartUi& s = *start_;
    const ProjectKind* k = s.chosen();
    s.key = 0;
    dirty_ = true;
    if (s.creating) return false;
    s.error.clear();
    if (!k) return false;
    if (!good_name(s.name)) {
        s.error = s.name.empty() ? "It needs a name first." : "A name of letters, digits, '-', '_' and '.', starting with a letter or digit.";
        return false;
    }
    if (k->wrong)
        if (std::string why = k->wrong(s.kind_values()); !why.empty()) {
            s.error = std::move(why);
            return false;
        }
    ++s.gen;
    s.creating = true;
    if (!s.facts.done || s.facts.stale()) {
        s.create_wanted = true;  // (made when they come: start_sync)
        project_facts();
        return true;
    }
    if (!s.facts.unreached.empty()) {  // (nothing can be written there)
        s.creating = false;
        project_wrong("Cannot make " + tilde_path(path_join(s.where, s.name)) + ": " + s.facts.unreached);
        if (!start_shown() || s.page != 1) notify(s.error);
        return false;
    }
    project_facts_apply();
    ProjectMade c;
    c.kind = k->name;
    c.name = s.name;
    c.dir = s.where + "/" + s.name;
    c.git = s.git;
    c.scripted = k->scripted;
    if (!k->scripted) c.plan = k->plan;
    c.values = s.kind_values();
    c.values["name"] = s.name;
    c.values["git"] = s.git ? "true" : "false";
    c.values["vcpkg_root"] = s.facts.vcpkg_root;
    c.values["vcpkg_baseline"] = s.facts.vcpkg_baseline;
    c.values["rocm_root"] = s.facts.rocm_root;
    c.values["uv_version"] = s.facts.uv_version;
    c.vcpkg_access = s.facts.vcpkg_access;
    c.rocm_access = s.facts.rocm_access;
    for (const ProjectField& f : k->fields)  // (the libraries of vcpkg's and ROCm's chosen, for their usage notes)
        if (f.kind == ProjectField::kLibraries && (f.source == "vcpkg" || f.source == "rocm") && f.shown(c.values)) {
            std::string word;
            for (const char ch : c.values[f.key] + " ") {
                if (ch != ' ') word += ch;
                else if (!word.empty()) c.usages.emplace_back(f.source, std::move(word)), word.clear();
            }
        }
    cpp_job([asked = std::move(c)](const std::stop_token& stop) -> std::function<void(App&)> {
        ProjectMade made = asked;
        const std::string& dir = made.dir;
        std::string err;
        if (!reached(dir, stop)) made.error = "Cannot make " + tilde_path(dir) + ": " + remote_error(dir);
        if (made.error.empty()) {
            const int there = fs_kind(dir);
            if (there == 1 || (there == 2 && !fs_list(dir).empty())) made.error = tilde_path(dir) + " is there already.";
        }
        if (made.error.empty())
            for (const auto& [source, lib] : made.usages)
                if (!made.values.contains("usage:" + lib)) made.values["usage:" + lib] = source == "rocm" ? rocm_usage(made.rocm_access, lib) : vcpkg_usage(made.vcpkg_access, lib);
        if (made.error.empty() && !fs_mkdirs(dir, &err)) made.error = "Cannot make " + tilde_path(dir) + ": " + err;
        if (made.error.empty() && !made.scripted) {
            const ProjectPlan plan = made.plan(made.values);
            std::vector<std::string> folders = {dir};  // (the folders made: each once)
            for (const ProjectFile& f : plan.files) {
                const std::string path = dir + "/" + f.path, folder = path.substr(0, path.find_last_of('/'));
                if (!std::ranges::contains(folders, folder)) {
                    if (!fs_mkdirs(folder, &err)) {
                        made.error = "Cannot write " + tilde_path(path) + ": " + err;
                        break;
                    }
                    folders.push_back(folder);
                }
                if (!fs_write(path, f.text, &err)) {
                    made.error = "Cannot write " + tilde_path(path) + ": " + err;
                    break;
                }
            }
            if (!plan.open.empty()) made.open = dir + "/" + plan.open;
            made.then = plan.then;
        }
        made.plan = nullptr;
        return [made = std::move(made)](App& app) { app.project_created(made); };
    });
    return true;
}

// The project made (or not), as its thread left it: the folder made the one
// worked in, its main file opened, and what it runs once made run in the
// build's output terminal (init.lua's kind: its create function makes it
// first, in the folder made for it). Or the form says why not.
void App::project_created(const ProjectMade& made) {
    StartUi& s = *start_;
    ProjectMade c = made;
    s.creating = false;
    ++s.gen;
    s.key = 0;
    dirty_ = true;
    std::string open = c.open, then = c.then;
    if (c.error.empty() && c.scripted) {
        if (!script_project_create(c.kind, c.dir, c.values, &open, &then, &c.error)) open.clear();
        else if (!open.empty() && open[0] != '/' && !is_remote(open)) open = c.dir + "/" + open;
    }
    if (!c.error.empty()) {
        s.error = c.error;
        if (!start_shown() || s.page != 1) notify(c.error);  // (the form is not there to say so)
        return;
    }
    if (c.git) then = "git init -q" + (then.empty() ? std::string() : "; " + then);
    folder_trust(c.dir);
    folder_scripts_approve(c.dir, folder_scripts(c.dir));  // (made here, by the user: its own files theirs, trust.hpp)
    s.made = c.dir;
    if (!project_open(c.dir) && !panel_px()) panel_toggle();  // (the window's session is the new project's from here)
    if (!open.empty()) open_path(open.c_str());
    s.on = false;
    if (!then.empty()) builds().build_command(c.dir, then, "Setting up " + c.name);
    build_changed();
}

// What the form waits for (for the tests: 60 s at most): the project being
// made, or the facts a search of libraries waits for.
void App::project_wait() {
    settle_until([&] { return !project_busy(); }, 60'000);
}

// The New project tab's cells (start_layout): the form, section by
// section; under it, what it writes and what it runs then; along the
// bottom, what the chosen row is for (or what went wrong), and the keys.
void App::project_cells(u32 cols, u32 rows) {
    StartUi& s = *start_;
    project_facts_apply();
    Font& font = *font_;
    TextBox& box = s.box;
    page_column(cols, s.left, s.width);
    const ProjectKind* k = s.chosen();
    if (!k) {
        put(box, font, 3, s.left, "No kinds of project (init.lua removed them all).", ink::kMuted);
        return;
    }
    const ProjectValues& v = s.values[k->name];
    const bool dots = font.has(0x25CF) && font.has(0x25CB), quotes = font.has(0x2039) && font.has(0x203A);
    const std::string enter = key_symbols("Enter", font), create_keys = chord_text(SDLK_RETURN, kPrimaryMod), create = key_symbols(create_keys, font);
    auto label_of = [&](const StartUi::Row& r) -> std::string {
        switch (r.what) {
            case kFormKind: return "Kind";
            case kFormName: return "Name";
            case kFormWhere: return "Location";
            case kFormGit: return "Git repository";
            case kFormField: return k->fields[r.field].label;
            case kFormCreate: return {};
        }
        return {};
    };
    auto section_of_row = [&](const StartUi::Row& r) -> int {
        return r.what == kFormCreate ? -1 : r.what == kFormField ? static_cast<int>(section_of(k->fields[r.field])) : static_cast<int>(kSecProject);
    };

    // The columns: the labels from the page's left edge (taking a little
    // over half of it at most), then one column where every value starts,
    // after room for the chooser's mark, so that no value moves when its
    // row is chosen.
    const u32 right = s.left + s.width;
    // (The labels of every kind measured, not this one's alone: the values
    // stay where they are as the kind changes.)
    u32 label_w = width_of("Git repository");
    for (const ProjectKind& kind : s.kinds)
        for (const ProjectField& f : kind.fields) label_w = std::max(label_w, width_of(f.label));
    label_w = std::min(label_w, s.width * 11 / 20);
    const u32 chooser_col = s.left + label_w + 2, value_col = chooser_col + 2;
    const u32 value_room = right > value_col ? right - value_col : 0;
    // A value that Left and Right change is between ‹ and ›, on the chosen row alone.
    const std::string_view lq = quotes ? "\xE2\x80\xB9" : "<", rq = quotes ? "\xE2\x80\xBA" : ">";
    auto marks = [&](u32 row, u32 end) {
        put(box, font, row, chooser_col, lq, ink::kMuted);
        put(box, font, row, end + 1, rq, ink::kMuted);
    };
    auto put_switch = [&](u32 row, bool on, bool chosen) {
        const u32 end = put(box, font, row, value_col, dots ? (on ? "\xE2\x97\x8F on" : "\xE2\x97\x8B off") : (on ? "[x] on" : "[ ] off"), on ? ink::kText : ink::kMuted);
        if (chosen) marks(row, end);
    };
    // (What the kind needs that is not there, as ROCm for HIP: said beside
    // the kind, once what is there has been looked at, and under it.)
    const std::string lacks = project_lacks();
    const std::string installs = project_offer();
    auto put_choice = [&](u32 row, const std::string& value, bool chosen) {
        const u32 end = put(box, font, row, value_col, fit_text(value, value_room > 2 ? value_room - 2 : 0), ink::kText);
        if (chosen) marks(row, end);
        return end;
    };

    // What will be made, for the lines under the form: the files listed
    // between their names (and counted past two lines), the commands broken
    // between words.
    std::vector<std::string> writes;
    std::string then;
    if (!k->scripted) {
        ProjectValues full = v;
        full["name"] = s.name.empty() ? "name" : s.name;
        full["git"] = s.git ? "true" : "false";
        const ProjectPlan plan = k->plan(full);
        for (const ProjectFile& f : plan.files) writes.push_back(f.path);
        then = plan.then;
    }
    if (s.git) then = "git init -q" + (then.empty() ? std::string() : "; " + then);
    const u32 text_col = s.left + 8, text_room = right > text_col ? right - text_col : 1;
    const std::vector<std::string> write_lines = k->scripted ? std::vector<std::string>{"What init.lua's create function writes"} : listed(writes, text_room, 2);
    const std::vector<std::string> run_lines = wrapped(then, text_room, 2);
    const u32 summary_h = static_cast<u32>(std::max<size_t>(write_lines.size(), 1) + std::max<size_t>(run_lines.size(), 1));

    // Where it goes: the form under the tabs, then a blank row and what it
    // writes and runs; along the bottom a blank row, the line about the
    // chosen row, the keys, and a blank row under them. In a window too
    // short for that, what it writes and runs goes first, then the bottom.
    const u32 top = 3;
    const bool foot = rows >= top + 9;
    const u32 msg_row = rows - 3, hint_row = rows - 2;
    const u32 end = foot ? msg_row - 1 : rows;  // (the form and what is under it stay above this row)
    bool summary = true;
    u32 body = end > top + 1 + summary_h ? end - top - 1 - summary_h : 0;
    if (body < 4) summary = false, body = end > top ? end - top : 1;

    // What the chosen row is for, in full: shown under it.
    std::string note;
    Ink note_ink = ink::kMuted;
    if (s.form_sel < s.form.size()) {
        const StartUi::Row& r = s.form[s.form_sel];
        switch (r.what) {
            case kFormKind:
                note = k->description;
                if (!lacks.empty())
                    note = lacks + (k->name == "HIP" ? ": a Location of ssh://host/\xE2\x80\xA6 makes it where ROCm is"
                                                       : std::string(": it can be made anyway, or made where ") + (lacks.find(" are not ") != std::string::npos ? "they are" : "it is") + " with a Location of ssh://host/\xE2\x80\xA6") +
                                   (installs.empty() ? "" : " (\"Install a missing program\xE2\x80\xA6\" installs " + installs + ")"),
                    note_ink = ink::kWarning;
                break;
            case kFormName: note = "The name of its folder and targets: letters, digits, '-', '_' and '.'"; break;
            case kFormWhere:
                note = "The folder it goes in; ssh://host/\xE2\x80\xA6 makes it on another machine";
                if (!s.facts.unreached.empty()) note = s.unreached_said(), note_ink = ink::kWarning;
                break;
            case kFormGit: note = "Runs git init once the files are written, with a .gitignore"; break;
            case kFormField: {
                note = field_note(k->fields[r.field], font);
                if (k->fields[r.field].key == "manager" && !s.facts.uv_missing.empty())  // (what is beside it, in full)
                    note = s.facts.uv_missing + (v.contains("manager") && v.at("manager") == "uv" ? "" : ", so pip is used"), note_ink = ink::kWarning;
                break;
            }
            case kFormCreate: note = "Makes " + tilde_path(s.where + "/" + (s.name.empty() ? std::string("\xE2\x80\xA6") : s.name)) + " and opens its main file"; break;
        }
    }

    // The form's lines: each section's heading over its rows, a blank line
    // between sections, and one before Create.
    // Under the chosen row, its note (three lines at most, set in a little
    // from the labels): what it is for, or what it lacks.
    enum : u8 { kLineBlank, kLineHeading, kLineRow, kLineNote };
    struct Line {
        u8 what;
        u32 at;  // kLineHeading: the section; kLineRow: the row of the form; kLineNote: the note's line
    };
    const u32 note_col = s.left + 2;
    const std::vector<std::string> note_lines = wrapped(note, right > note_col ? right - note_col : 0, 3);
    std::vector<Line> lines;
    lines.reserve(s.form.size() + 2 * kSections + 2);
    size_t sel_line = 0;
    int section = -2;
    for (size_t i = 0; i < s.form.size(); ++i) {
        if (const int sec = section_of_row(s.form[i]); sec != section) {
            if (!lines.empty()) lines.push_back({kLineBlank, 0});
            if (sec >= 0) lines.push_back({kLineHeading, static_cast<u32>(sec)});
            section = sec;
        }
        if (i == s.form_sel) sel_line = lines.size();
        lines.push_back({kLineRow, static_cast<u32>(i)});
        if (i == s.form_sel)
            for (size_t l = 0; l < note_lines.size(); ++l) lines.push_back({kLineNote, static_cast<u32>(l)});
    }
    // As many lines as fit, the chosen row's always (and its section's
    // heading, when that is just above it).
    const size_t n = lines.size();
    const size_t first = sel_line > 0 && lines[sel_line - 1].what == kLineHeading ? sel_line - 1 : sel_line;
    if (first < s.form_top) s.form_top = first;
    const size_t sel_last = sel_line + note_lines.size();  // (its note seen with it)
    if (sel_last >= s.form_top + body) s.form_top = sel_last >= body ? sel_last - body + 1 : 0;
    if (sel_line < s.form_top) s.form_top = sel_line;  // (in a window too short for both, the row)
    if (s.form_top + body > n) s.form_top = n > body ? n - body : 0;
    for (StartUi::Row& r : s.form) r.row = ~0u;
    s.note_rows.clear();
    const u32 lit0 = s.left > 0 ? s.left - 1 : 0, lit1 = std::min(cols, right + 1);
    u32 y = top;
    for (size_t li = s.form_top; li < n && y < top + body; ++li, ++y) {
        const Line& line = lines[li];
        if (line.what == kLineHeading) put(box, font, y, s.left, kSectionNames[line.at], ink::kHeading);
        if (line.what == kLineNote) {
            put(box, font, y, note_col, note_lines[line.at], note_ink);
            if (s.note_rows.empty()) {  // (for the tests: the row it is under, if it is right under it)
                const StartUi::Row& sel = s.form[s.form_sel];
                s.note_rows = (sel.row + 1 == y ? "under " + (sel.what == kFormCreate ? std::string("Create") : label_of(sel)) : std::string("not under its row")) + ": ";
            } else {
                s.note_rows += " / ";
            }
            s.note_rows += note_lines[line.at];
        }
        if (line.what != kLineRow) continue;
        const size_t i = line.at;
        StartUi::Row& r = s.form[i];
        r.row = y;
        const bool chosen = i == s.form_sel;
        if (r.what == kFormCreate) {  // a button, in the value column, on a bar of its own: lit when it is chosen
            u32 c = s.creating ? put(box, font, y, value_col, "Creating\xE2\x80\xA6", ink::kMuted) : put(box, font, y, value_col, "Create", ink::kAccentStrong);
            if (!s.creating) c = put(box, font, y, c + 2, create, ink::kAccent);
            s.create_c[0] = value_col - 1;
            s.create_c[1] = std::min(cols, c + 1);
            for (u32 x = s.create_c[0]; x < s.create_c[1]; ++x) box.cells[static_cast<size_t>(y) * cols + x] |= chosen ? kCellSelected : kCellHover;
            continue;
        }
        put(box, font, y, s.left, fit_text(label_of(r), label_w), ink::kText);
        switch (r.what) {
            case kFormKind: {
                const u32 after = put_choice(y, k->name, chosen);
                if (!lacks.empty() && !chosen && right > after + 4) put(box, font, y, after + 3, fit_text(lacks, right - after - 4), ink::kWarning);  // (chosen: in full under it)
                break;
            }
            case kFormName:
                if (s.name.empty()) put(box, font, y, value_col, "Type a name", ink::kMuted);
                else put(box, font, y, value_col, fit_text(s.name, value_room), ink::kText);
                break;
            case kFormWhere: put(box, font, y, value_col, fit_text(tilde_path(s.where), value_room, true), ink::kText); break;
            case kFormGit: put_switch(y, s.git, chosen); break;
            case kFormField: {
                const ProjectField& f = k->fields[r.field];
                const auto it = v.find(f.key);
                const std::string val = it == v.end() ? std::string() : it->second;
                if (f.kind == ProjectField::kSwitch) {
                    put_switch(y, val == "true", chosen);
                } else if (f.kind == ProjectField::kChoice) {
                    const u32 after = put_choice(y, val, chosen);
                    const std::string uv_missing = f.key == "manager" ? s.facts.uv_missing : std::string();
                    if (!uv_missing.empty() && right > after + 4) {  // (pip in its place, said where there is room; uv chosen anyway, the same in red)
                        const std::string full = uv_missing + ", so pip is used";
                        const std::string& said = val != "uv" && width_of(full) <= right - after - 4 ? full : uv_missing;
                        put(box, font, y, after + 3, fit_text(said, right - after - 4), val == "uv" ? ink::kError : ink::kWarning);
                    }
                } else if (f.kind == ProjectField::kLibraries) {
                    std::string names;
                    for (const char c : val) names += c == ' ' ? std::string(", ") : std::string(1, c);
                    const StartUi::Facts& fa = s.facts;
                    const std::string none = f.source != "pypi" && !fa.unreached.empty()         ? "Not known (not reached)"
                                             : f.source == "vcpkg" && fa.vcpkg_root.empty()     ? "vcpkg not found (VCPKG_ROOT)"
                                             : f.source == "rocm" && fa.rocm_root.empty()       ? "ROCm not found (ROCM_PATH)"
                                             : f.source == "pkg-config" && fa.pkgconfig.empty() ? (fa.pkgconfig_missing.empty() ? "pkg-config has no modules" : fa.pkgconfig_missing)
                                                                                                 : std::string();
                    if (!names.empty()) put(box, font, y, value_col, fit_text(names, value_room), ink::kText);
                    else if (!fa.done && f.source != "pypi") put(box, font, y, value_col, "Looking\xE2\x80\xA6", ink::kMuted);
                    else if (!none.empty()) put(box, font, y, value_col, fit_text(none, value_room), ink::kMuted);  // (optional: it does not stop Create, so not in red)
                    else put(box, font, y, value_col, fit_text("None (" + enter + " looks them up)", value_room), ink::kMuted);
                } else if (val.empty()) {
                    put(box, font, y, value_col, "None", ink::kMuted);
                } else {
                    put(box, font, y, value_col, fit_text(val, value_room), ink::kText);
                }
                break;
            }
            default: break;
        }
        if (chosen)
            for (u32 c = lit0; c < lit1; ++c) box.cells[static_cast<size_t>(y) * cols + c] |= kCellSelected;
    }
    if (right < cols) {  // (more above, more below: in the margin, past the values)
        if (s.form_top > 0) put(box, font, top, right, "\xE2\x86\x91", ink::kMuted);
        if (s.form_top + body < n) put(box, font, top + body - 1, right, "\xE2\x86\x93", ink::kMuted);
    }

    // Under the form, after a blank row: what it writes, what it runs then.
    if (summary) {
        y += 1;
        put(box, font, y, s.left, "Writes", ink::kMuted);
        if (write_lines.empty()) put(box, font, y++, text_col, "Nothing", ink::kMuted);
        for (const std::string& line : write_lines) put(box, font, y++, text_col, line, k->scripted ? ink::kMuted : ink::kText);
        put(box, font, y, s.left, "Runs", ink::kMuted);
        if (run_lines.empty()) put(box, font, y, text_col, "Nothing", ink::kMuted);
        for (const std::string& line : run_lines) put(box, font, y++, text_col, line, ink::kText);
    }

    if (!foot) return;
    // What the chosen row is for, in full (or what went wrong, or what is
    // being waited for), then the keys, as many as there is room for.
    std::string host, there;
    const bool remote = split_remote(s.where, &host, &there);
    if (!s.error.empty()) {
        const bool waiting = s.pypi_loading && s.pypi_wanted;  // (PyPI's list on its way: not a problem)
        put(box, font, msg_row, s.left, fit_text(s.error, s.width), waiting ? ink::kMuted : ink::kError);
    } else if (s.creating) {  // (on its thread: and first, what the machine has, if that has not come)
        const std::string what = "Creating " + s.name + (remote ? " on " + hop_label(host) : " in " + tilde_path(s.where)) +
                                 (s.create_wanted ? ": looking at what " + std::string(remote ? "it" : "this machine") + " has first" : std::string());
        put(box, font, msg_row, s.left, fit_text(what + "\xE2\x80\xA6", s.width), ink::kMuted);
    } else if (s.libraries_wanted) {
        put(box, font, msg_row, s.left, fit_text("Looking at what " + (remote ? host : std::string("this machine")) + " has\xE2\x80\xA6", s.width), ink::kMuted);
    }
    const Hint hints[] = {{"Up Down", "move"}, {"Left Right", "change"}, {"Enter", "edit"}, {create_keys, "create"}, {"Esc", "back"}};
    put_hints(box, font, hint_row, s.left, fit_hints(hints, s.width, font));
}

// What the machine the project goes on was found to have (for the tests).
std::string App::project_facts_dump() {
    StartUi& s = *start_;
    if (s.kinds.empty()) project_page(true);
    project_facts_wait();
    const StartUi::Facts& f = s.facts;
    return "vcpkg=" + tilde_path(f.vcpkg_root) + " ports=" + std::to_string(f.vcpkg_ports.size()) + " baseline=" + f.vcpkg_baseline.substr(0, 10) +
           " rocm=" + f.rocm_root + " gpus=" + f.gpus + " uv=" + f.uv_version + " pkg-config=" + std::to_string(f.pkgconfig.size()) +
           (f.uv_missing.empty() && f.pkgconfig_missing.empty() ? "" : " | missing:") + (f.uv_missing.empty() ? "" : " " + f.uv_missing + ";") +
           (f.pkgconfig_missing.empty() ? "" : " " + f.pkgconfig_missing + ";");
}

// What the chosen kind needs to be built, tested and run that the machine
// it goes on has not got, once that has been looked at: "No ROCm on this
// Mac", "Vivado is not installed on lab". Said beside the kind and under
// it; the project is made all the same (to be built where they are).
std::string App::project_note() { return start_->note_rows; }

std::string App::project_lacks() {
    StartUi& s = *start_;
    const ProjectKind* k = s.chosen();
    if (!k) return {};
    const ProjectValues& v = s.values[k->name];
    auto value = [&](const std::string& key) {
        const auto it = v.find(key);
        return it == v.end() ? std::string() : it->second;
    };
    std::string host, there;
    split_remote(s.where, &host, &there);
    const StartUi::Facts& f = s.facts;
    s.lacking.clear();
    s.lacking_host = host;
    if (!f.done || !f.unreached.empty()) return {};
    if (k->name == "HIP") return f.rocm_root.empty() ? "No ROCm on " + machine_name(host) : std::string();
    if (k->name == "ESP-IDF") {
        if (IdfWanted w; !f.idf_missing.empty() && idf_wanted(f.idf_needs, &w)) {
            w.target = value("chip");
            s.lacking.emplace_back(idf_key(w), idf_title(w));
        }
        return f.idf_missing;
    }
    std::vector<std::string> lacking;  // (each by the name it is known by)
    auto need = [&](const char* program, const char* name) {
        if (f.tools.find(std::string(" ") + program + " ") == std::string::npos) lacking.emplace_back(name), s.lacking.emplace_back(program, name);
    };
    auto simulator = [&] {
        const std::string sim = value("sim");
        if (sim == "Icarus Verilog") need("iverilog", "Icarus Verilog");
        if (sim == "Vivado xsim" && k->name != "FPGA") need("vivado", "Vivado (for xsim)");  // (xsim comes with Vivado, beside it)
        if (sim == "Verilator" || value("lint") == "true") need("verilator", "Verilator");
    };
    if (k->name == "FPGA") {
        if (const FpgaBoard* b = fpga_board_named(value("board")))
            for (const auto& [program, name] : fpga_tools(*b, fpga_open_too(*b) && value("flow") == kOpenFlow)) need(program, name);
        simulator();
    }
    else if (k->name == "Verilog") simulator();
    else if (k->name == "STM32") {
        need("arm-none-eabi-gcc", "arm-none-eabi-gcc");
        need(value("flash").starts_with("ST-LINK") ? "probe-rs" : "dfu-util", value("flash").starts_with("ST-LINK") ? "probe-rs" : "dfu-util");
    } else if (k->name == "MATLAB") need("matlab", "MATLAB");
    else if (k->name == "Arduino") need("arduino-cli", "arduino-cli");
    else if (k->name == "PlatformIO") need("pio", "PlatformIO");
    else if (k->name == "Zephyr") need("west", "Zephyr's west");
    if (lacking.empty()) return {};
    std::string names;
    for (size_t i = 0; i < lacking.size(); ++i) names += (i == 0 ? "" : i + 1 == lacking.size() ? " and " : ", ") + lacking[i];
    return names + (lacking.size() == 1 ? " is" : " are") + " not installed on " + machine_name(host);
}

// Those of them that blit can install (install.hpp) offered, as any missing
// tool is: a message with Install on it, once for each while the tab is
// open. What "Install a missing program…" can install of them: "it", "them",
// or the names of those it knows. (No message while the row chosen is one of
// many choices, as the FPGA boards are: each one stepped past would offer its tools.)
std::string App::project_offer() {
    StartUi& s = *start_;
    bool choosing = false;
    if (const ProjectKind* k = s.chosen(); k && s.form_sel < s.form.size())
        if (const StartUi::Row& r = s.form[s.form_sel]; r.what == kFormField) choosing = k->fields[r.field].kind == ProjectField::kChoice && k->fields[r.field].choices.size() > kStepped;
    std::string names;
    size_t known = 0;
    for (const auto& [program, name] : s.lacking) {
        if (!install_known(program)) continue;
        names += (known++ == 0 ? "" : ", ") + name;
        if (choosing) continue;
        if (!s.offered.insert(program + "\n" + s.lacking_host).second) continue;
        missing_note(program, s.lacking_host);
        wake();  // (the offer is made at the loop's next turn)
    }
    if (known == s.lacking.size() && known > 0) return known == 1 ? "it" : "them";
    return names;
}

// What the New project tab holds, on one line (for the tests): the fields
// shown, in their kind's order (not the sections' order the form has),
// and which row of the form is chosen.
std::string App::project_dump() {
    StartUi& s = *start_;
    project_facts_apply();
    const ProjectKind* k = s.chosen();
    if (!k) return "no kinds";
    std::string out = "kind=" + k->name + " name=" + s.name + " where=" + tilde_path(s.where) + " git=" + (s.git ? "on" : "off") + " |";
    const ProjectValues& v = s.values[k->name];
    for (const ProjectField& f : k->fields)
        if (f.shown(v)) {
            const auto it = v.find(f.key);
            out += " " + f.key + "=" + (it == v.end() ? std::string() : it->second);
        }
    if (s.form_sel < s.form.size()) out += " | at " + std::to_string(s.form_sel);
    if (s.creating) out += " | creating";
    if (s.libraries_wanted) out += " | looking";
    if (!s.error.empty()) out += " | error: " + s.error;
    if (!s.made.empty()) out += " | made " + tilde_path(s.made);
    if (const std::string lacks = project_lacks(); !lacks.empty()) out += " | lacks: " + lacks;
    return out;
}

// What it shows, on one line (for the tests): each item, the chosen one marked.
std::string App::start_dump() {
    if (!start_shown()) return "no start screen";
    StartUi& s = *start_;
    if (s.page == 1) return "new project: " + project_dump();
    std::string out = "start";
    for (size_t i = 0; i < s.items.size(); ++i) {
        const StartUi::Item& it = s.items[i];
        out += std::string(i == s.sel ? " >" : " ") + it.key + ":" + (it.act == kRecent || it.act == kNote ? tilde_path(it.recent.path) + (it.recent.dir ? "/" : "") : it.label);
        if (const int tabs = it.act == kRecent && it.recent.dir ? session_tabs(it.recent.path) : 0; tabs > 0) out += "(" + std::to_string(tabs) + ")";
    }
    if (s.sel >= static_cast<size_t>(StartUi::kTemplate) && s.sel - static_cast<size_t>(StartUi::kTemplate) < s.templates.size())  // (a template chosen on the welcome page)
        out += " >template:" + s.templates[s.sel - static_cast<size_t>(StartUi::kTemplate)].first;
    return out;
}

bool App::project_busy() const { return start_ && (start_->creating || start_->libraries_wanted || start_->pypi_loading); }

}  // namespace blit

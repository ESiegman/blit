// The Pro Studio frame: what makes the window read as an IDE's rather than
// an editor's, in the school of CLion, Visual Studio and Xcode, where what
// can be done is on show and can be clicked, and every key still works.
//
//  - The toolbar along the top: the project (a click: open another), the
//    branch (switch), an activity field that says how the last build went,
//    the run chooser in two halves as Xcode has it (the task, the target:
//    this machine, an STM32, an ESP32, the Basys 3, a HIP GPU), Build, Run,
//    Debug, Flash and Stop with their states, Search everywhere, and the
//    layout's switches.
//  - The tool window strips: down the left the side panel's tool windows
//    (Project, Git, Problems, Build, Debug, Tests, Profile) and, at its foot,
//    the bottom ones (Terminal, Serial, Console); down the right, Outline,
//    History and Messages. Each a labelled icon, lit while its window shows,
//    with a badge for what it counts.
//  - Each tool window's header: its name and its actions.
//
// All of it is drawn by UiPaint (uipaint.hpp) in the UI face, and laid out
// in points; what a click does is the commands' own.
//
// A feature of its own (appstudio.hpp): it reaches the rest of blit only
// through AppCore. The frame's sizes and colours, and a split's tab bar,
// are App's (appchrome.cpp).
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <initializer_list>
#include <set>
#include <tuple>

#include "appstudio.hpp"
#include "doc.hpp"
#include "builds.hpp"
#include "debugger.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "keymap.hpp"
#include "look.hpp"
#include "lsp.hpp"
#include "paintnote.hpp"
#include "remote.hpp"
#include "render.hpp"
#include "strutil.hpp"
#include "utf8.hpp"
#include "tabbar.hpp"
#include "tree.hpp"
#include "uipaint.hpp"

namespace blit {

namespace {

enum Hit : u16 {
    kHNone, kHProject, kHBranch, kHActivity, kHTask, kHTarget, kHBuild, kHRun, kHDebug, kHFlash, kHStop, kHSearch, kHPanel,
    kHBottom, kHSettings, kHStrip, kHHeadNew, kHHeadRefresh, kHHeadHide, kHMenuRow, kHMenuFoot, kHMenuBack, kHDockHide, kHDockNew, kHStripMore,
    kHNewWindow,  // the tab in front to a window of its own (appwindows.cpp)
    kHSwitch,  // to the target the open file belongs to
    kHCommands,  // every command: the command menu, as a click opens it (appleader.cpp)
    kHScriptStrip, kHScriptAct, kHScriptButton  // a plugin's panel's button on a strip (arg: left i, or kRightPanels + i), its header's buttons, its toolbar button
};
constexpr int kRightPanels = 1000;  // (kHScriptStrip's arg for the right strip's: from here)

// The tool windows the strips offer.
enum Tool : u8 {
    kTProject, kTGit, kTProblems, kTBuild, kTDebug, kTTests, kTProfile,  // the side panel's
    kTTerminal, kTSerial, kTConsole,                                     // the bottom's
    kTOutline, kTHistory, kTMessages,                                    // the right's
    kTTargets, kTInspector,                                              // (apptargets.cpp)
    kTRuns,                                                              // the side panel's Runs (appruns.cpp)
    kTLinks, kTTags, kTTasks,                                            // and the Notes window's (appnotelinks.cpp, appnotetasks.cpp)
    kTBookmarks,                                                         // the side panel's Bookmarks (appbookmarks.cpp)
    kTNotes,                                                             // and its Notes, those about where the cursor is (appnoteshere.cpp)
    kTools
};
struct ToolDef {
    const char* name;
    UiIcon icon;
    int panel_tab;  // the side panel's tab, or -1
};
constexpr ToolDef kToolDefs[kTools] = {
    {"Files", UiIcon::kFolder, 0},   {"Git", UiIcon::kBranch, 2},       {"Problems", UiIcon::kWarning, 1}, {"Build", UiIcon::kHammer, 5},
    {"Debug", UiIcon::kBug, 4},      {"Tests", UiIcon::kFlask, 6},      {"Profile", UiIcon::kChart, 3},    {"Terminal", UiIcon::kTerminal, -1},
    {"Serial", UiIcon::kPlug, -1},   {"Console", UiIcon::kList, -1},    {"Outline", UiIcon::kList, -1},    {"History", UiIcon::kHistory, -1},
    {"Messages", UiIcon::kBell, -1},  {"Targets", UiIcon::kChip, 7},     {"Inspector", UiIcon::kInspect, -1}, {"Runs", UiIcon::kHistory, 8},
    {"Links", UiIcon::kLink, 9},      {"Tags", UiIcon::kTag, 10},          {"Tasks", UiIcon::kCheck, 11},
    {"Bookmarks", UiIcon::kBookmark, 12},
    {"Notes", UiIcon::kBook, 13},
};
constexpr Tool kLeftTop[] = {kTProject, kTTargets, kTGit, kTProblems, kTBuild, kTDebug, kTTests, kTProfile, kTRuns, kTBookmarks, kTNotes};
constexpr Tool kLeftFoot[] = {kTTerminal, kTSerial, kTConsole};
constexpr Tool kRight[] = {kTInspector, kTOutline, kTHistory, kTMessages};
// (The Notes window's: none of building, debugging or boards.)
constexpr Tool kNotesLeft[] = {kTProject, kTTasks, kTLinks, kTTags, kTGit, kTProblems, kTBookmarks, kTNotes};
constexpr Tool kNotesFoot[] = {kTTerminal};
constexpr Tool kNotesRight[] = {kTOutline, kTHistory, kTMessages};

// The targets a project can be run on (the Targets tool window's list).
enum Target : u8 { kHost, kStm32, kEsp32, kFpga, kHip, kRemote };  // (as apptargets.cpp numbers them)
struct FoundTarget {
    Target kind;
    std::string name, detail;
};

void mix(float* out, const float* a, const float* b, float k) {
    for (int i = 0; i < 3; ++i) out[i] = a[i] + (b[i] - a[i]) * k;
    out[3] = 1;
}
void copy4(float* out, const float* in) { std::memcpy(out, in, 4 * sizeof(float)); }

}  // namespace


struct StudioFeature::Studio {
    UiPaint ui;
    struct Spot {
        int x0, y0, x1, y1;
        Hit hit;
        int arg;
        std::string tip;
    };
    std::vector<Spot> spots;  // this frame's
    Hit hover = kHNone;
    int hover_arg = -1;
    bool opened = false;   // (the painter given the UI face)
    bool tip_off = false;  // (clicked: its tooltip not drawn again until the mouse is over something else)
    bool in_status = false;  // the mouse is over the status bar (its parts light under it)
    // The run chooser: which half is open (0 none, 1 the task, 2 the target),
    // its rows, the one lit, and where it hangs from.
    struct Row {
        UiIcon icon;
        std::string title, detail, key;  // key: the task's (build_choose), or the target's number
        bool heading = false, current = false;
    };
    int menu = 0;  // 1 the task, 2 the target, 3 a Targets card's, 4 the strip's "More"
    std::vector<Row> rows;
    std::vector<Tool> strip_more;  // the strip's tools that did not fit
    int sel = 0;
    int ax = 0, ay = 0;
    // The targets found in the project, and the one chosen.
    std::vector<FoundTarget> targets;
    size_t target = 0;
    RunPlace place;  // where what Run runs takes place
    UiChrome ink{};
    float shadow_bg[4] = {};
    std::vector<std::vector<u32>> cells;  // (ui_cells: the chrome popups' cells, their words taken out)
    int words_h = 0, row_h = 0;  // the words of the boxes last drawn and the rows they are in, in pixels (0: no box)
    std::vector<u32> page[kMaxViews];     // (ui_view_layout: each view's cells)
};

namespace {

// What the bottom panel shows for a strip's button (App::dock_tool()).
int dock_code(Tool t) { return t == kTTerminal ? 1 : t == kTSerial ? 2 : t == kTConsole ? 3 : -1; }

// A kind of target's colour: one of the theme's hues each.
template <class C>
const float* target_ink(const C& c, Target t) {
    switch (t) {
        case kHost: return c.blue;
        case kStm32: return c.amber;
        case kEsp32: return c.green;
        case kFpga: return c.purple;
        case kHip: return c.red;
        case kRemote: return c.key;
    }
    return c.muted;
}

UiIcon target_icon(Target t) {
    switch (t) {
        case kStm32:
        case kEsp32: return UiIcon::kChip;
        case kFpga: return UiIcon::kCube;
        case kHip: return UiIcon::kGpu;
        case kRemote: return UiIcon::kServer;
        default: return UiIcon::kMonitor;
    }
}

}  // namespace

StudioFeature::StudioFeature(BufferAccess& docs, PanelHost& panels, Status& status, Workspace& workspace, BuildAccess& build, GitAccess& repo,
                             DebugAccess& debug, BoardAccess& board, ScriptAccess& scripts, TermAccess& terms, FrameAccess& frame,
                             LayoutAccess& layout, InputAccess& input, SessionAccess& session)
    : docs_(docs), panels_(panels), status_(status), workspace_(workspace), build_(build), repo_(repo), debug_(debug), board_(board),
      scripts_(scripts), terms_(terms), frame_(frame), layout_(layout), input_(input), session_(session) {}
StudioFeature::~StudioFeature() = default;
int StudioFeature::win_w() {
    int w = 0, h = 0;
    frame_.window_px(&w, &h);
    return w;
}
int StudioFeature::win_h() {
    int w = 0, h = 0;
    frame_.window_px(&w, &h);
    return h;
}

// ---------------------------------------------------------------- drawing

void StudioFeature::studio_begin(int w, int h, FrameDesc& fd) {
    if (!studio_) studio_ = std::make_shared<Studio>();
    Studio& s = *studio_;
    if (!s.opened && frame_.font_ready()) {
        s.ui.open(frame_.font().path());
        s.opened = true;
        frame_.ui_painter_set(&s.ui);
    }
    s.ui.begin(&frame_.renderer(), &fd, frame_.text_scale() * workspace_.config().ui_scale, w, h);
    s.spots.clear();
    s.ink = frame_.chrome();
}

void StudioFeature::studio_end(int w, int h, FrameDesc& fd) {
    (void)w, (void)h;
    if (!studio_) return;
    ui_cells(fd);
    studio_->ui.end();
}

// A page of blit's own (Settings) in the UI face: its text view's cells,
// filled as the view fills them, in a popup over it, which ui_cells then
// draws in the UI face; the cursor's line lit as a chosen row is.
void StudioFeature::ui_view_layout(FrameDesc& fd, const TextView& v) {
    if (!frame_.studio_on() || !studio_ || !v.buf || !v.grid.cols || !v.grid.rows || fd.popup_count >= std::size(fd.popups) || fd.view_count == 0) return;
    std::vector<u32>& cells = studio_->page[fd.view_count - 1];
    cells.assign(static_cast<size_t>(v.grid.cols) * v.grid.rows, 0);
    GridSpec g = v.grid;
    g.pict_rows = nullptr;
    g.has_sel = false;
    fill_grid(*v.buf, frame_.font(), g, cells.data());
    const Editor& ed = docs_.front_doc()->ed;
    const i64 row = g.row_of(ed.buf.line_of(ed.cursor()));
    if (row >= 0 && static_cast<u32>(row) < g.rows)
        for (u32 c = 0; c < g.cols; ++c) cells[static_cast<size_t>(row) * g.cols + c] |= kCellSelected;
    Popup& p = fd.popups[fd.popup_count++];
    p = Popup{};
    p.x = v.x, p.y = v.y, p.w = v.w, p.h = v.h;
    p.pad_x = -static_cast<int>(v.origin[0]);
    p.pad_y = -static_cast<int>(v.origin[1]);
    p.cols = g.cols;
    p.rows = g.rows;
    p.cells = cells.data();
    p.border_px = 0;
    p.bg = frame_.frame_theme().bg;
    p.ui = true;
    p.code_inks = 0;
    const Look lk = frame_.look();
    if (lk.pill > 0) p.pill = lk.pill;
}

// The chrome's popups in the UI face: each run of words in a row (one ink,
// one weight, single spaces inside it) drawn as a label at its first
// cell's column, and taken out of the cells, which keep their backgrounds,
// what is chosen and under the mouse. Columns stay where the grid has them,
// so lists and tables line up as they did. What is code stays in the code
// font: rows flagged so, the syntax inks, box drawing and geometric shapes,
// icons of the font's own, and anything that is not one character a cell.
void StudioFeature::ui_cells(FrameDesc& fd) {
    Studio& s = *studio_;
    if (!s.ui.ok() || !frame_.font_ready() || !frame_.studio_on()) return;
    UiPaint& ui = s.ui;
    Font& font = frame_.font();
    const int cw = font.cell_w(), ch = font.cell_h();
    // (In points of the interface's own size. The rows are the text's, as
    // high as it is: a larger interface's words grow as far as they fit in one.)
    const float usual = std::clamp(font.px() / std::max(frame_.text_scale(), 0.5f) * 0.94f, 10.0f, 16.0f), point = static_cast<float>(frame_.pt(100)) / 100;
    const float larger = point / std::max(frame_.text_scale(), 0.5f), size = larger > 1 ? std::min(usual, std::max(usual / larger, static_cast<float>(ch) / (1.2f * point))) : usual;
    s.words_h = 0;
    size_t used = 0;
    constexpr u32 kHalf = 0xFFFFFFFFu;  // (the right half of a wide character)
    struct Run {
        u32 c0, last, ink;
        bool bold;
        u32 gap;       // blank cells before it, since the run before
        bool barrier;  // a glyph that stays (an icon) is between it and the run before
        std::string text;
    };
    std::vector<Run> runs;
    auto blank = [](u32 cell) {
        const u32 slot = cell & 0xFFFF;
        return slot == 0 || (slot < 4 * 128 && (slot & 127) == ' ');
    };
    for (u32 i = 0; i < fd.popup_count; ++i) {
        Popup& p = fd.popups[i];
        if (!p.ui || !p.cells || !p.cols || !p.rows || p.opacity <= 0) continue;
        if (used == s.cells.size()) s.cells.emplace_back();
        s.words_h = static_cast<int>(std::lround(1.2f * size * point)), s.row_h = ch;
        std::vector<u32>& out = s.cells[used++];
        out.assign(p.cells, p.cells + static_cast<size_t>(p.cols) * p.rows);
        const float* inks = p.palette ? p.palette : &fd.theme.palette[0][0];
        ui.after(i + 1);
        ui.clip(std::max(p.x, 0), std::max(p.y, 0), p.x + p.w, p.y + p.h);
        u32 code = p.cols;  // (this row's)
        // (The line that wrote a cell, for the inspector: its words are that one's, not this one's.)
        auto by = [&]([[maybe_unused]] size_t cell) {
#if BLIT_DEV
            if (p.sites && p.sites[cell].line()) return p.sites[cell];
            return fd.popups.site(i);
#else
            return PaintSite::current();
#endif
        };
        // A cell's character for the UI face; 0: it stays a glyph; ' ': blank.
        auto take = [&](u32 cell, bool* bold, u32 at) -> u32 {
            if (blank(cell)) return ' ';
            if (at >= code) return 0;
            const u32 ink = (cell >> kCellInkShift) & 31;
            if (p.code_inks >> ink & 1) return 0;
            if (font.colour_mark(cell & (Font::kPict - 1))) return 0;  // (an emoji's picture)
            const u32 sc = font.slot_char(cell);
            if (sc & Font::kRightHalf) return kHalf;
            const u32 cp = sc & 0x1FFFFF;
            // (Box drawing and the geometric shapes beside it: a graph's
            // lines and its commits' dots, a cell each, side by side.)
            if (!cp || cp < 0x20 || (cp >= 0x2500 && cp <= 0x25FF) || (cp >= 0x2800 && cp <= 0x28FF) || (cp >= 0xE000 && cp <= 0xF8FF) || cp >= 0xF0000) return 0;
            *bold = ((sc >> 21) & Font::kBold) != 0;
            return cp;
        };
        for (u32 r = 0; r < p.rows; ++r) {
            code = p.code_from ? std::min<u32>(p.code_from[r], p.cols) : p.cols;
            if (code == 0) continue;
            u32* row = out.data() + static_cast<size_t>(r) * p.cols;
            const int y = p.y + p.pad_y + static_cast<int>(r) * ch;
            if (y + ch <= p.y || y >= p.y + p.h) continue;
            // The row's runs: one ink, one weight, through single spaces.
            runs.clear();
            u32 gap = 0;
            bool barrier = false;
            for (u32 c = 0; c < p.cols;) {
                bool bold = false;
                const u32 cp = take(row[c], &bold, c);
                if (cp == ' ') {
                    ++gap, ++c;
                    continue;
                }
                if (cp == 0 || cp == kHalf) {
                    barrier = true, gap = 0, ++c;
                    continue;
                }
                Run run{c, c, (row[c] >> kCellInkShift) & 31, bold, gap, barrier, {}};
                u32 k = c;
                while (k < p.cols) {
                    bool b = false;
                    const u32 q = take(row[k], &b, k);
                    if (q == kHalf) {
                        ++k;
                        continue;
                    }
                    if (q == ' ') {
                        bool b2 = false;
                        const u32 next = k + 1 < p.cols ? take(row[k + 1], &b2, k + 1) : 0;
                        if (next == 0 || next == ' ' || next == kHalf || ((row[k + 1] >> kCellInkShift) & 31) != run.ink || b2 != run.bold) break;
                        run.text += ' ';
                        ++k;
                        continue;
                    }
                    if (!q || ((row[k] >> kCellInkShift) & 31) != run.ink || b != run.bold) break;
                    append_utf8(&run.text, q);
                    run.last = k++;
                }
                runs.push_back(std::move(run));
                gap = 0, barrier = false;
                c = k;
            }
            const int space = ui.text_w(" ", size);  // (the regular weight's: the semibold face's is wider than it reads)
            // Drawn in segments: runs a space or less apart follow one
            // another as the face spaces them; one further off (a column)
            // starts at its own cell.
            const int left = p.x + p.pad_x;
            for (size_t a = 0; a < runs.size();) {
                size_t e = a + 1;
                while (e < runs.size() && runs[e].gap <= 1 && !runs[e].barrier) ++e;
                // Room: to the next cell that is not blank after the segment.
                u32 to = runs[e - 1].last + 1;
                if (to < p.cols && (font.slot_char(row[to]) & Font::kRightHalf)) ++to;
                while (to < p.cols && blank(row[to])) ++to;
                const int limit = left + static_cast<int>(to) * cw - (to < p.cols ? cw / 2 : 0);
                int pen = left + static_cast<int>(runs[a].c0) * cw;
                // What ends at the row's end (keys, counts), or is said to, is set flush right.
                const bool said = p.right_from && runs[a].c0 == p.right_from[r];
                if (said || (to >= p.cols && runs[e - 1].last + 2 >= p.cols && runs[a].c0 * 2 > p.cols)) {
                    int width = 0;
                    for (size_t j = a; j < e; ++j) width += ui.text_w(runs[j].text, size, runs[j].bold) + (j > a && runs[j].gap ? space : 0);
                    pen = std::max(pen - cw * 2, left + static_cast<int>(runs[e - 1].last + 1) * cw - width);
                }
                for (size_t j = a; j < e && pen < limit; ++j) {
                    const Run& run = runs[j];
                    if (j > a) pen += run.gap ? space : 0;
                    pen += ui.text(pen, y, ch, run.text, size, inks + static_cast<size_t>(run.ink) * 4, run.bold, std::max(limit - pen, cw), by(static_cast<size_t>(r) * p.cols + run.c0));
                }
                for (size_t j = a; j < e; ++j)
                    for (u32 c = runs[j].c0; c <= runs[j].last + 1 && c < p.cols; ++c)
                        if (c <= runs[j].last || (font.slot_char(row[c]) & Font::kRightHalf)) row[c] = (row[c] & ~0xFFFFu) | ' ';
                a = e;
            }
        }
        p.cells = out.data();
    }
    ui.unclip();
}

// The toolbar, the strips and the side panel's header (after the panel is laid out).
void StudioFeature::studio_layout(int w, int h, FrameDesc& fd) {
    if (!frame_.studio_on() || !studio_ || !studio_->ui.ok()) return;
    Studio& s = *studio_;
    UiPaint& ui = s.ui;
    const UiChrome& c = s.ink;
    const int tb = frame_.toolbar_px(), sw = frame_.strip_px(), rw = frame_.rstrip_px(), bottom = h - frame_.status_px();
    auto spot = [&](int x0, int y0, int x1, int y1, Hit hit, int arg = 0, std::string tip = {}, PaintSite at = PaintSite::current()) {
        paint_hit(fd, PaintPart::kFrame, {x0, y0, x1, y1}, "button", tip, {}, at);
        s.spots.push_back({x0, y0, x1, y1, hit, arg, std::move(tip)});
    };
    paint_ground(fd, PaintPart::kFrame, {0, 0, w, tb}, "toolbar");
    paint_ground(fd, PaintPart::kFrame, {0, tb, sw, bottom}, "left strip");
    paint_ground(fd, PaintPart::kFrame, {w - rw, tb, w, bottom}, "right strip");
    auto hovered = [&](Hit hit, int arg = 0) { return s.hover == hit && (s.hover_arg == arg || arg < 0); };

    // Project folder and its targets.
    const std::string rooted = layout_.panel_root_dir();
    const std::string root_dir = !rooted.empty() ? rooted : workspace_.default_workdir();
    s.targets.clear();  // (the Targets tool window's: this machine alone until its folder has been looked through)
    for (const TargetChoice& t : build_.lab_choices()) s.targets.push_back({static_cast<Target>(t.kind), t.name, t.detail});
    s.target = std::min(build_.lab_selected(), s.targets.empty() ? size_t(0) : s.targets.size() - 1);
    s.place = build_.run_place();

    // ------------------------------------------------ the toolbar
    ui.unclip();
    ui.rect(0, 0, w, tb, c.toolbar);
    ui.rect(0, tb - 1, w, 1, c.line);
    const int bh = frame_.pt(28), by = (tb - bh) / 2;
    const float title_pt = 13, small_pt = 11.5f;
    int x = frame_.pt(10);
    // The wordmark: "blit" and the caret after it, a block in the accent
    // (full while something runs, as a terminal's cursor is lit).
    {
        const int ww = ui.text(x + frame_.pt(2), 0, tb, "blit", 15, c.text, true);
        const int cx = x + frame_.pt(2) + ww + frame_.pt(2), ch = frame_.pt(13);
        float idle[4];
        mix(idle, c.toolbar, c.accent, 0.55f);
        ui.rect(cx, (tb - ch) / 2 + frame_.pt(1), frame_.pt(6), ch, build_.build_live() || debug_.debug_running() ? c.accent : idle);
        x = cx + frame_.pt(6) + frame_.pt(8);
        ui.rect(x, frame_.pt(10), std::max(1, frame_.pt(1)), tb - frame_.pt(20), c.line);
        x += frame_.pt(4);
    }
    // Every command: the command menu, a click at a time (its chord, or \ in Normal mode, by key).
    // (Narrow, and the gaps beside it taken from the wordmark's: the run chooser keeps its room.)
    {
        const int bw = frame_.pt(24);
        if (input_.leader_open()) ui.rect(x, by, bw, bh, c.wash, frame_.pt(6));
        else if (hovered(kHCommands)) ui.rect(x, by, bw, bh, c.hover, frame_.pt(6));
        ui.icon(UiIcon::kMenu, x + (bw - frame_.pt(16)) / 2, by + (bh - frame_.pt(16)) / 2, frame_.pt(16), input_.leader_open() ? c.accent : c.muted);
        spot(x, by, x + bw, by + bh, kHCommands, 0, "Every command  " + input_.command_keys_shown("Open the command menu"));
        x += bw;
    }
    // What the right side takes (its buttons, the search field), so the
    // project and its branch are cut to what is left rather than drawn under
    // them: a narrow window has the search as a button, then the branch's
    // name shorter, then none.
    const bool running = build_.build_live(), debugging = debug_.debug_running();
    const Target tk = s.target < s.targets.size() ? s.targets[s.target].kind : kHost;
    const bool board = tk == kStm32 || tk == kEsp32 || tk == kFpga;
    const bool notes = !workspace_.notes_window().empty();  // (the Notes window: nothing to run, so no buttons, chooser or activity for it)
    const bool flash_button = !notes && board && build_.lab_ready(static_cast<int>(tk));
    const int right_fixed = frame_.pt(10) + (notes ? 4 : 8 + (flash_button ? 1 : 0)) * frame_.pt(30) + frame_.pt(8) + frame_.pt(14) + frame_.pt(6);
    int search_w = std::clamp(w / 6, frame_.pt(150), frame_.pt(250));
    int left_room = w - right_fixed - search_w - x - frame_.pt(10);
    if (left_room < frame_.pt(200)) search_w = 0, left_room = w - right_fixed - frame_.pt(28) - x - frame_.pt(10);
    // The project: its name, a click to open another. (No room for a few letters of it: left out, not drawn under the buttons.)
    if (left_room >= frame_.pt(42)) {
        std::error_code ec;
        std::string dir = is_remote(root_dir) ? root_dir : std::filesystem::absolute(root_dir, ec).lexically_normal().string();  // ("." named by the folder it is)
        while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
        std::string name = dir.substr(dir.find_last_of('/') + 1);
        if (name.empty()) name = "blit";
        const bool welcome = rooted.empty() && layout_.start_shown();  // (no folder yet: the welcome page)
        if (welcome) name = "Open a Project";
        // (Where you are, as a path: the project, then its branch, no widgets.
        // The mouse over either rules it underneath: a click changes it.)
        const int cap = std::min(left_room - frame_.pt(2), frame_.pt(200));
        const int tw = std::min(ui.text_w(name, title_pt, true), cap);
        const int x1 = x + frame_.pt(6) + tw + frame_.pt(6);
        left_room -= x1 - x;
        if (hovered(kHProject)) ui.rect(x + frame_.pt(6), by + bh - frame_.pt(5), tw, std::max(1, frame_.pt(1)), c.muted);
        ui.text(x + frame_.pt(6), by, bh, name, title_pt, welcome ? c.muted : c.text, true, cap);
        spot(x, by, x1, by + bh, kHProject, 0, "Open a folder\xE2\x80\xA6");
        x = x1;
    }
    // The branch.
    if (const GitSummary g = repo_.git_summary(); g.repo && !(rooted.empty() && layout_.start_shown()) && left_room >= frame_.pt(14) + frame_.pt(16) + frame_.pt(40) + frame_.pt(14)) {
        const std::string br = g.branch.empty() ? "(" + g.head + ")" : g.branch;
        const int cap = std::min(frame_.pt(160), left_room - frame_.pt(14) - frame_.pt(16) - frame_.pt(14));
        const int tw = std::min(ui.text_w(br, title_pt), cap);
        ui.text(x, by, bh, "/", title_pt, c.faint);
        const int bx = x + frame_.pt(14);
        const int x1 = bx + frame_.pt(16) + tw + frame_.pt(6);
        if (hovered(kHBranch)) ui.rect(bx + frame_.pt(16), by + bh - frame_.pt(5), tw, std::max(1, frame_.pt(1)), c.muted);
        ui.icon(UiIcon::kBranch, bx, by + (bh - frame_.pt(13)) / 2, frame_.pt(13), c.purple);
        ui.text(bx + frame_.pt(16), by, bh, br, title_pt, c.muted, false, cap);
        spot(bx, by, x1, by + bh, kHBranch, 0, "Switch branch\xE2\x80\xA6");
        x = x1 + frame_.pt(8);
    }
    const int left_end = x;

    // From the right: settings, the layout's switches, the search field.
    int r = w - frame_.pt(10);
    auto button = [&](UiIcon icon, Hit hit, const float* ink, bool lit, bool enabled, const std::string& tip, int size = 16, PaintSite at = PaintSite::current()) {
        const int bw = frame_.pt(28);
        r -= bw;
        if (lit) ui.rect(r, by, bw, bh, c.wash, frame_.pt(6));
        else if (hovered(hit) && enabled) ui.rect(r, by, bw, bh, c.hover, frame_.pt(6));
        const float dim[4] = {ink[0], ink[1], ink[2], 0.35f};
        ui.icon(icon, r + (bw - frame_.pt(static_cast<float>(size))) / 2, by + (bh - frame_.pt(static_cast<float>(size))) / 2, frame_.pt(static_cast<float>(size)), enabled ? ink : dim, at);
        if (enabled) spot(r, by, r + bw, by + bh, hit, 0, tip, at);
        r -= frame_.pt(2);
    };
    button(UiIcon::kGear, kHSettings, c.muted, false, true, "Settings  " + input_.command_keys_shown("Settings"));
    button(UiIcon::kPanelBottom, kHBottom, c.muted, layout_.dock_pane() != nullptr, true, "Show or hide the bottom panel  " + input_.command_keys_shown("Show or hide the terminal"));
    button(UiIcon::kSidebar, kHPanel, c.muted, layout_.panel_px() > 0, true, "Show or hide the side panel  " + input_.command_keys_shown("Show or hide the side panel"));
    button(UiIcon::kMonitor, kHNewWindow, c.muted, false, docs_.front_doc() != nullptr, "Move the tab to a new window (or drag it out of the window)");
    // The plugins' buttons (blit.toolbar): an icon of blit's, or a glyph, or words; lit, or not to be clicked, as they say.
    {
        const std::vector<ScriptButton> own = scripts_.script_buttons();
        if (!own.empty()) r -= frame_.pt(8);
        for (size_t i = own.size(); i-- > 0;) {
            const ScriptButton& sb = own[i];
            const int icon = ui_icon_named(sb.icon);
            const std::string words = icon >= 0 ? sb.text : (sb.icon.empty() ? sb.text : sb.icon + (sb.text.empty() ? "" : " " + sb.text));
            const int tw = words.empty() ? 0 : ui.text_w(words, small_pt + 0.5f);
            const int bw = (icon >= 0 ? frame_.pt(28) : frame_.pt(12)) + (tw ? tw + (icon >= 0 ? frame_.pt(2) : 0) : 0);
            if (r - bw < left_end + frame_.pt(200)) break;  // (no room: the ones at the left go first)
            r -= bw;
            const float* ink = sb.ink == kInkAccent ? c.accent : sb.ink == kInkDiagnostic ? c.red : sb.ink == kInkDiagnostic + 1 ? c.amber : sb.ink == kInkAdded ? c.green : sb.ink == kInkDiagnostic + 2 ? c.blue : c.muted;
            const float dim[4] = {ink[0], ink[1], ink[2], 0.35f};
            if (sb.lit) ui.rect(r, by, bw, bh, c.wash, frame_.pt(6));
            else if (hovered(kHScriptButton, static_cast<int>(i)) && sb.enabled) ui.rect(r, by, bw, bh, c.hover, frame_.pt(6));
            int tx = r + frame_.pt(6);
            if (icon >= 0) {
                ui.icon(static_cast<UiIcon>(icon), r + frame_.pt(6), by + (bh - frame_.pt(16)) / 2, frame_.pt(16), sb.enabled ? (sb.lit ? c.accent : ink) : dim);
                tx = r + frame_.pt(26);
            }
            if (tw) ui.text(tx, by, bh, words, small_pt + 0.5f, sb.enabled ? (sb.lit ? c.text : c.muted) : dim, sb.lit);
            if (sb.enabled) spot(r, by, r + bw, by + bh, kHScriptButton, static_cast<int>(i), sb.tip);
            r -= frame_.pt(2);
        }
    }
    r -= frame_.pt(8);
    // (Its keys as they work where the keyboard is: in a terminal Cmd+K
    // clears it, as a Mac's terminals do, and Cmd+Shift+K is the search's.)
    // (Elsewhere, the first of its keys that works here: in Normal mode
    // Ctrl+K is Vim's off a Mac, so Ctrl+Shift+K is shown.)
    const std::string search_keys =
        docs_.front_doc() && docs_.front_doc()->term && !layout_.panel_keys() ? input_.command_keys_shown("Search everywhere", 1) : input_.command_keys_now("Search everywhere");
    if (search_w == 0) {
        button(UiIcon::kSearch, kHSearch, c.muted, false, true, "Search everywhere  " + search_keys, 15);
        r -= frame_.pt(12);
    } else {
        const int fw = search_w;
        r -= fw;
        const bool hot = hovered(kHSearch);
        ui.frame(r, by, fw, bh, hot ? c.faint : c.line, c.field, frame_.pt(7), std::max(1, frame_.pt(1)));
        ui.icon(UiIcon::kSearch, r + frame_.pt(9), by + (bh - frame_.pt(13)) / 2, frame_.pt(13), c.muted);
        const std::string& keys = search_keys;
        const int kw = keys.empty() ? 0 : ui.text_w(keys, small_pt);
        // (Too narrow for its words whole: "Search", never cut mid-word.)
        const int room = fw - frame_.pt(36) - kw;
        ui.text(r + frame_.pt(28), by, bh, ui.text_w("Search everywhere", title_pt) <= room ? "Search everywhere" : "Search", title_pt, c.muted, false, room);
        if (!keys.empty()) ui.text_end(r + fw - frame_.pt(9), by, bh, keys, small_pt, c.muted);
        spot(r, by, r + fw, by + bh, kHSearch, 0, {});
        r -= frame_.pt(14);
    }
    // Run, debug, flash, stop.
    if (!notes) {
        button(UiIcon::kStop, kHStop, c.red, false, running || debugging, debugging ? "Stop debugging" : "Stop the build  " + input_.command_keys_shown("Stop the build"), 14);
        // (Flash, or Program, only for a board the project has: no gap for one it has not.)
        if (flash_button) button(UiIcon::kBolt, kHFlash, c.amber, false, true, tk == kFpga ? "Program the FPGA" : "Flash the board  " + input_.command_keys_shown("Flash the board"));
        button(UiIcon::kBug, kHDebug, c.green, debugging, true, "Debug  " + input_.command_keys_shown("Start or continue debugging"));
        button(UiIcon::kPlay, kHRun, c.green, false, true, "Run  " + input_.command_keys_shown("Run the chosen task"), 15);
        button(UiIcon::kHammer, kHBuild, c.blue, running, true, "Build", 16);
        r -= frame_.pt(6);
        // The run chooser: what Run does and to what, then the machine it is
        // done on (and what the Flash button does), as one field in two
        // halves. Both are of what is chosen, whatever file is in front.
        {
            const RunPlace& p = s.place;
            const std::string chosen = build_.build_chosen(), system = chosen.substr(0, chosen.find('\t'));
            const std::string action = !p.verb.empty() ? p.verb + (p.what.empty() ? "" : " " + p.what) : p.up ? "No task" : "Not connected";
            // (A board beside the machine: what the Flash button does, shorter and then left out where there is no room.)
            const std::string other = p.board.empty() || p.board_on.host == p.on.host ? std::string() : " on " + p.board_on.name;
            const std::string kernels = tk == kHip ? " \xC2\xB7 " + s.targets[s.target].name : std::string();
            const std::string wheres[] = {p.on.name + (p.board.empty() ? kernels : " \xC2\xB7 " + p.board + other), p.on.name + (p.board.empty() ? std::string() : " \xC2\xB7 " + s.targets[s.target].name), p.on.name};
            const bool away = !p.on.host.empty(), elsewhere = !p.whose.empty();
            const int side = frame_.pt(10) + frame_.pt(14) + frame_.pt(7), chevron = frame_.pt(6) + frame_.pt(9) + frame_.pt(8);
            const int most1 = frame_.pt(170), most2 = frame_.pt(230);
            const std::string to = "Switch to " + p.whose;
            const int sw_icon = frame_.pt(8) + frame_.pt(14) + frame_.pt(8), sw_whole = sw_icon + std::min(ui.text_w(to, title_pt), frame_.pt(170)) + frame_.pt(4);
            const int room = r - left_end - frame_.pt(10);
            // (The longest of each that fits. The switch's words go first, then
            // the board's, what the task is of, the chevrons, what Run
            // does but its icon, and last the end of the machine's name: where a run takes place is shown in any
            // window that has room for a few letters of it.)
            struct Form {
                std::string does, where;
                int end, tail;  // the room after each half's words, and the switch's
            };
            std::vector<Form> forms;
            for (const int tail : {sw_whole, sw_icon})
                for (const std::string& words : wheres) forms.push_back({action, words, chevron, tail});
            const std::string verb = p.verb.empty() ? action : p.verb;
            forms.push_back({verb, p.on.name, chevron, sw_icon});
            forms.push_back({verb, p.on.name, frame_.pt(10), sw_icon});
            forms.push_back({{}, p.on.name, frame_.pt(10), sw_icon});
            std::string does, where;
            int tw1 = 0, tw2 = 0, end = 0, half1 = 0, half2 = 0, half3 = 0;
            for (const Form& f : forms) {
                does = f.does, where = f.where, end = f.end, half3 = elsewhere ? f.tail : 0;
                tw1 = std::min(ui.text_w(does, title_pt), most1), tw2 = std::min(ui.text_w(where, title_pt), most2);
                half1 = side + tw1 + end, half2 = side + tw2 + end;
                if (half1 + half2 + half3 < room) break;
            }
            if (const int over = half1 + half2 + half3 - room + 1; over > 0) tw2 -= over, half2 -= over;
            if (tw2 >= std::min(frame_.pt(40), ui.text_w(where, title_pt))) {
                const int x0 = r - half1 - half2 - half3;
                r = x0;
                const int mid = x0 + half1, tail = mid + half2;
                const int hair = std::max(1, frame_.pt(1));
                ui.frame(x0, by, half1 + half2 + half3, bh, elsewhere || !p.held.empty() ? c.amber : c.line, c.field, frame_.pt(7), hair);
                if (hovered(kHTask) || s.menu == 1) ui.rect(x0 + frame_.pt(1), by + frame_.pt(1), half1 - frame_.pt(1), bh - frame_.pt(2), c.hover, frame_.pt(6));
                if (hovered(kHTarget) || s.menu == 2) ui.rect(mid, by + frame_.pt(1), half2 - frame_.pt(1), bh - frame_.pt(2), c.hover, frame_.pt(6));
                ui.rect(mid, by + frame_.pt(6), hair, bh - frame_.pt(12), c.line);
                const UiIcon ticon = p.verb == "Test" ? UiIcon::kFlask : p.verb == "Flash" || p.verb == "Program" ? UiIcon::kBolt : p.verb == "Run" ? UiIcon::kPlay : UiIcon::kHammer;
                ui.icon(ticon, x0 + frame_.pt(10), by + (bh - frame_.pt(14)) / 2, frame_.pt(14), c.muted);
                ui.text(x0 + side, by, bh, does, title_pt, p.verb.empty() ? c.muted : c.text, false, tw1);
                if (end == chevron) ui.icon(UiIcon::kChevronDown, x0 + side + tw1 + frame_.pt(6), by + (bh - frame_.pt(9)) / 2, frame_.pt(9), c.muted);
                // (Another machine: its server and its name, in its colour; a warning where nothing can be run on it.)
                const float* const hue = p.on.tinted ? p.on.rgb : c.key;
                ui.icon(!p.held.empty() ? UiIcon::kWarning : away ? UiIcon::kServer : target_icon(kHost), mid + frame_.pt(10), by + (bh - frame_.pt(14)) / 2, frame_.pt(14), !p.held.empty() ? c.amber : away ? hue : target_ink(c, kHost));
                ui.text(mid + side, by, bh, where, title_pt, c.text, false, tw2);
                if (away && p.on.tinted) ui.rect(mid + side, by + bh - frame_.pt(4), std::min(tw2, ui.text_w(p.on.name, title_pt)), frame_.pt(2), hue, static_cast<float>(hair));
                if (end == chevron) ui.icon(UiIcon::kChevronDown, mid + side + tw2 + frame_.pt(6), by + (bh - frame_.pt(9)) / 2, frame_.pt(9), c.muted);
                spot(x0, by, mid, by + bh, kHTask, 0, p.verb.empty() ? std::string("The task Run runs") : "Run does \"" + action + "\" on " + p.on.name + " (" + system + ")");
                spot(mid, by, tail, by + bh, kHTarget, 0, !p.held.empty() ? p.held : "Run runs on " + p.on.name + (p.board.empty() ? "" : "; the bolt: " + p.board + " from " + p.board_on.name));
                if (elsewhere) {
                    if (hovered(kHSwitch)) ui.rect(tail, by + frame_.pt(1), half3 - frame_.pt(1), bh - frame_.pt(2), c.hover, frame_.pt(6));
                    ui.rect(tail, by + frame_.pt(6), hair, bh - frame_.pt(12), c.line);
                    ui.icon(UiIcon::kWarning, tail + frame_.pt(8), by + (bh - frame_.pt(14)) / 2, frame_.pt(14), c.amber);
                    if (half3 > sw_icon) ui.text(tail + sw_icon - frame_.pt(2), by, bh, to, title_pt, c.text, false, frame_.pt(170));
                    spot(tail, by, tail + half3, by + bh, kHSwitch, 0, p.file + " belongs to " + p.whose + ". Run stays on " + p.on.name + " until you switch  " + input_.command_keys_shown("Switch to the open file's target"));
                }
                r -= frame_.pt(10);
            }
        }
        // The activity field, between: the last run, as Xcode's.
        {
            const int aw = std::min(frame_.pt(420), r - left_end - frame_.pt(20));
            if (aw > frame_.pt(160)) {
                const int ax = left_end + (r - left_end - aw) / 2;
                ui.frame(ax, by, aw, bh, c.line, c.field, frame_.pt(7), std::max(1, frame_.pt(1)));
                std::string label = build_.build_activity();
                const bool busy_now = running;
                for (const char* lead : {"\xE2\x96\xB6 ", "\xE2\x96\xA0 "})
                    if (label.starts_with(lead)) label.erase(0, std::strlen(lead));
                std::string what, how;
                const size_t dot = label.find(" \xC2\xB7 ");
                if (busy_now) what = s.place.last.host.empty() ? std::string("Running") : "Running on " + s.place.last.name, how = label;
                else if (dot != std::string::npos) what = label.substr(0, dot), how = label.substr(dot + 4);
                else what = label.empty() ? std::string("Ready") : label, how = label.empty() ? std::string() : "Ready";
                bool failed_run = false;
                if (const std::string failed = build_.lab_failed_note(); !busy_now && !failed.empty()) what = (what.empty() || what == "Ready" ? std::string("Build") : what) + " failed", how = failed, failed_run = true;  // (Problems has come forward: a click there too)
                const bool bad = how.find("error") != std::string::npos || how.find("failed") != std::string::npos || failed_run;
                const bool warn = !bad && how.find("warning") != std::string::npos;
                // Its lamp, a small square: dark while idle, the signal colour while
                // something runs, red when it failed, amber with warnings.
                const float* ink = busy_now ? c.accent : bad ? c.red : warn ? c.amber : build_.lab_built_ok() ? c.green : c.faint;
                int tx = ax + frame_.pt(10);
                ui.rect(tx, by + (bh - frame_.pt(8)) / 2, frame_.pt(8), frame_.pt(8), ink);
                tx += frame_.pt(18);
                const int ww = ui.text(tx, by, bh, what, small_pt + 0.5f, c.text, true, aw / 2);
                if (!how.empty()) ui.text(tx + ww + frame_.pt(8), by, bh, how, small_pt + 0.5f, c.muted, false, ax + aw - frame_.pt(10) - (tx + ww + frame_.pt(8)));
                spot(ax, by, ax + aw, by + bh, kHActivity, 0, failed_run ? "Show the problems" : "Show the Build window");
                // While it runs, a thin bar along the field's foot.
                if (busy_now) {
                    const double t = static_cast<double>(now_ns() % 1'600'000'000ull) / 1.6e9;
                    const int bw = aw / 4, bx = ax + static_cast<int>((aw - bw) * (0.5 - 0.5 * std::cos(t * 6.283185307)));
                    ui.rect(bx, by + bh - frame_.pt(2), bw, frame_.pt(2), c.accent, frame_.pt(1));
                    status_.redraw();
                }
            }
        }
    }

    // ------------------------------------------------ the strips
    const std::span<const Tool> left_top = notes ? std::span<const Tool>(kNotesLeft) : kLeftTop, left_foot = notes ? std::span<const Tool>(kNotesFoot) : kLeftFoot, right_tools = notes ? std::span<const Tool>(kNotesRight) : kRight;
    auto strip = [&](int x0, int width, bool right_side) {
        ui.rect(x0, tb, width, bottom - tb, c.chrome);
        ui.rect(right_side ? x0 : x0 + width - 1, tb, 1, bottom - tb, c.line);
        const int bw = width - frame_.pt(8), gap = frame_.pt(2);
        // The buttons a strip has; when the window is too short for all of
        // them, they are made shorter, and then their names go (icons alone),
        // so that none is below the status bar (what still does not fit, on
        // the left, under a "More" button at the foot).
        const int count = right_side ? static_cast<int>(right_tools.size() + scripts_.script_panel_count(true)) : static_cast<int>(left_top.size() + left_foot.size() + scripts_.script_panel_count(false));
        const int room = (bottom - tb - frame_.pt(12) - (right_side ? 0 : frame_.pt(16))) / std::max(1, count) - gap;  // (the left: room for the rule above its foot)
        const int bhh = std::clamp(room, frame_.pt(26), frame_.pt(46));
        const bool named = bhh >= frame_.pt(40);
        auto tool_button = [&](Tool t, int y) {
            const ToolDef& d = kToolDefs[t];
            bool lit = false;
            if (d.panel_tab >= 0) lit = layout_.panel_px() > 0 && static_cast<int>(layout_.panel_tab()) == d.panel_tab;
            else if (t == kTTerminal || t == kTSerial || t == kTConsole) lit = layout_.dock_tool() == dock_code(t) || (t == kTSerial && board_.serial_dock_on());
            else if (t == kTInspector) lit = build_.lab_inspector_on();
            else if (t == kTOutline) lit = layout_.right_tool() == kRightOutline;
            else if (t == kTHistory) lit = layout_.right_tool() == kRightHistory;
            else if (t == kTMessages) lit = layout_.right_tool() == kRightMessages;
            const int bx = x0 + (width - bw) / 2;
            // The tool on show: a rule in the accent along the strip's outer
            // edge and the accent faint behind it, its icon in the accent.
            if (lit) {
                ui.rect(bx, y, bw, bhh, c.wash, static_cast<float>(frame_.pt(3)));
                ui.rect(right_side ? x0 + width - frame_.pt(3) : x0, y + frame_.pt(4), frame_.pt(3), bhh - frame_.pt(8), c.accent);
            } else if (hovered(kHStrip, t)) {
                ui.rect(bx, y, bw, bhh, c.hover, static_cast<float>(frame_.pt(3)));
            }
            const int is = frame_.pt(18);
            ui.icon(d.icon, bx + (bw - is) / 2, named ? y + frame_.pt(6) : y + (bhh - is) / 2, is, lit ? c.accent : c.muted);
            if (named) ui.text_mid(bx + bw / 2, y + frame_.pt(27), frame_.pt(14), d.name, 9.5f, lit ? c.text : c.muted, lit);
            // A badge: how many problems, files changed; a dot while a build runs.
            std::string badge;
            const float* bink = c.muted;
            if (t == kTProblems) {
                // (The build's and the language servers', one both found, in the
                // same file on the same line as serious, counted once, as the
                // status bar counts them: worked out again as either changes.)
                const auto [errors, warnings] = build_.problem_counts();
                if (errors) badge = std::to_string(errors), bink = c.red;
                else if (warnings) badge = std::to_string(warnings), bink = c.amber;
            } else if (t == kTGit) {
                if (const GitSummary g = repo_.git_summary(); g.repo && g.changed) badge = std::to_string(g.changed);
            } else if (t == kTBuild && running) {
                badge = " ";
            } else if (t == kTDebug && debugging) {
                badge = " ", bink = c.green;
            }
            if (!badge.empty()) {
                const int bw2 = std::max(frame_.pt(14), ui.text_w(badge, 8.5f, true) + frame_.pt(8)), bh2 = frame_.pt(14);
                const int bx2 = bx + bw / 2 + frame_.pt(3), by2 = y + frame_.pt(2);
                ui.rect(bx2 - frame_.pt(1), by2 - frame_.pt(1), bw2 + frame_.pt(2), bh2 + frame_.pt(2), c.chrome, frame_.pt(8));
                ui.rect(bx2, by2, badge == " " ? bh2 : bw2, bh2, bink, frame_.pt(7));
                if (badge != " ") ui.text_mid(bx2 + bw2 / 2, by2, bh2, badge, 8.5f, c.on_accent, true);
            }
            spot(bx, y, bx + bw, y + bhh, kHStrip, t, d.name);
        };
        const int space = bottom - tb - frame_.pt(12);
        // A plugin's panel's button: its icon (blit's, by name, or a glyph), its title, its badge.
        auto script_button = [&](const std::string& id, int arg, int y) {
            const bool lit = scripts_.script_panel_shown(id);
            const int bx = x0 + (width - bw) / 2;
            if (lit) {
                ui.rect(bx, y, bw, bhh, c.wash, static_cast<float>(frame_.pt(3)));
                ui.rect(right_side ? x0 + width - frame_.pt(3) : x0, y + frame_.pt(4), frame_.pt(3), bhh - frame_.pt(8), c.accent);
            } else if (hovered(kHScriptStrip, arg)) {
                ui.rect(bx, y, bw, bhh, c.hover, static_cast<float>(frame_.pt(3)));
            }
            const int is = frame_.pt(18);
            const std::string icon = scripts_.script_panel_icon(id), title = scripts_.script_panel_title(id);
            const int iy = named ? y + frame_.pt(6) : y + (bhh - is) / 2;
            if (const int ic = ui_icon_named(icon); ic >= 0) ui.icon(static_cast<UiIcon>(ic), bx + (bw - is) / 2, iy, is, lit ? c.accent : c.muted);
            else ui.text_mid(bx + bw / 2, iy - frame_.pt(2), is + frame_.pt(2), icon.empty() ? std::string(utf8_head(title, 1)) : icon, 14, lit ? c.accent : c.muted, true);
            if (named) ui.text_mid(bx + bw / 2, y + frame_.pt(27), frame_.pt(14), title, 9.5f, lit ? c.text : c.muted, lit);
            u32 bink = kInkAccent;
            if (const std::string badge = scripts_.script_panel_badge(id, &bink); !badge.empty()) {
                const float* bi = bink == kInkDiagnostic ? c.red : bink == kInkDiagnostic + 1 ? c.amber : bink == kInkAdded ? c.green : bink == kInkMuted ? c.muted : c.accent;
                const int bw2 = std::max(frame_.pt(14), ui.text_w(badge, 8.5f, true) + frame_.pt(8)), bh2 = frame_.pt(14);
                const int bx2 = bx + bw / 2 + frame_.pt(3), by2 = y + frame_.pt(2);
                ui.rect(bx2 - frame_.pt(1), by2 - frame_.pt(1), bw2 + frame_.pt(2), bh2 + frame_.pt(2), c.chrome, frame_.pt(8));
                ui.rect(bx2, by2, bw2, bh2, bi, frame_.pt(7));
                ui.text_mid(bx2 + bw2 / 2, by2, bh2, badge, 8.5f, c.on_accent, true);
            }
            spot(bx, y, bx + bw, y + bhh, kHScriptStrip, arg, title);
        };
        if (!right_side) {
            s.strip_more.clear();
            std::vector<Tool> top(left_top.begin(), left_top.end()), foot;
            for (Tool t : left_foot)
                if (t != kTSerial || build_.lab_allows("Open the board's serial monitor")) foot.push_back(t);  // (a board's monitor only with a board)
            const int plugin_panels = static_cast<int>(scripts_.script_panel_count(false));
            const int n = static_cast<int>(top.size() + foot.size()) + plugin_panels;
            std::vector<Tool> more;
            if (n * (bhh + gap) + frame_.pt(16) > space) {
                // (Those that fit, less one for "More", which has the rest, and the plugins' buttons.)
                const size_t fit = static_cast<size_t>(std::max(1, space / (bhh + gap) - 1 - plugin_panels));
                for (Tool t : top) more.push_back(t);
                for (Tool t : foot) more.push_back(t);
                top.assign(more.begin(), more.begin() + static_cast<std::ptrdiff_t>(std::min(fit, more.size())));
                more.erase(more.begin(), more.begin() + static_cast<std::ptrdiff_t>(top.size()));
                foot.clear();
            }
            int y = tb + frame_.pt(6);
            for (Tool t : top) tool_button(t, y), y += bhh + gap;
            for (u32 i = 0, scripts = scripts_.script_panel_count(false); i < scripts; ++i) script_button(scripts_.script_panel_id(false, i), static_cast<int>(i), y), y += bhh + gap;
            if (!more.empty()) {
                const int bx = x0 + (width - bw) / 2;
                bool lit = false;
                for (Tool t : more)
                    if (const ToolDef& d = kToolDefs[t]; d.panel_tab >= 0 && layout_.panel_px() > 0 && static_cast<int>(layout_.panel_tab()) == d.panel_tab) lit = true;
                if (hovered(kHStripMore) || s.menu == 4) ui.rect(bx, y, bw, bhh, c.hover, static_cast<float>(frame_.pt(3)));
                ui.icon(UiIcon::kMore, bx + (bw - frame_.pt(18)) / 2, y + (bhh - frame_.pt(18)) / 2, frame_.pt(18), lit ? c.accent : c.muted);
                std::string names;
                for (Tool t : more) names += (names.empty() ? "" : ", ") + std::string(kToolDefs[t].name);
                spot(bx, y, bx + bw, y + bhh, kHStripMore, 0, "More: " + names);
                s.strip_more.assign(more.begin(), more.end());
                y += bhh + gap;
            }
            const int top_end = y;
            y = bottom - frame_.pt(6) - static_cast<int>(foot.size()) * (bhh + gap);
            if (!foot.empty() && y > top_end + frame_.pt(10)) {
                ui.rect(x0 + frame_.pt(14), y - frame_.pt(6), width - frame_.pt(28), std::max(1, frame_.pt(1)), c.line);
                for (Tool t : foot) tool_button(t, y), y += bhh + gap;
            }
        } else {
            int y = tb + frame_.pt(6);
            for (Tool t : right_tools)
                if (y + bhh <= bottom) tool_button(t, y), y += bhh + gap;
            for (u32 i = 0, n = scripts_.script_panel_count(true); i < n; ++i)
                if (y + bhh <= bottom) script_button(scripts_.script_panel_id(true, i), kRightPanels + static_cast<int>(i), y), y += bhh + gap;
        }
    };
    strip(0, sw, false);
    strip(w - rw, rw, true);

    // ------------------------------------------------ the side panel's header
    if (const int pw = layout_.panel_px(); pw > 0) {
        const int hx = frame_.panel_x0(), hy = tb, hh = frame_.head_px();
        ui.over_popups();
        ui.rect(hx, hy, pw, hh, c.chrome);
        paint_ground(fd, PaintPart::kFrame, {hx, hy, hx + pw, hy + hh}, "side panel's header");
        ui.rect(hx + pw - std::max(1, frame_.look().hair), hy, std::max(1, frame_.look().hair), hh, c.line);  // (the panel's edge, as under it)
        const u32 tab = layout_.panel_tab();
        const std::string name = layout_.panel_tab_name(tab);
        const bool own = name.empty();  // (a plugin's tab)
        const std::string head = own ? scripts_.script_panel_title(scripts_.panel_script_id()) : name;
        ui.text(hx + frame_.pt(12), hy, hh, head, 12.5f, c.text, true, pw - frame_.pt(110));
        int ax = hx + pw - frame_.pt(8);
        auto act = [&](UiIcon icon, Hit hit, const std::string& tip, PaintSite at = PaintSite::current()) {
            const int b = frame_.pt(22);
            ax -= b;
            const int ay = hy + (hh - b) / 2;
            if (hovered(hit)) ui.rect(ax, ay, b, b, c.hover, frame_.pt(5));
            ui.icon(icon, ax + (b - frame_.pt(14)) / 2, ay + (b - frame_.pt(14)) / 2, frame_.pt(14), c.muted, at);
            spot(ax, ay, ax + b, ay + b, hit, 0, tip, at);
            ax -= frame_.pt(2);
        };
        act(UiIcon::kMinus, kHHeadHide, "Hide  " + input_.command_keys_shown("Show or hide the side panel"));
        if (own) {  // (a plugin's own buttons, in place of Refresh)
            std::vector<std::pair<std::string, std::string>> acts;
            scripts_.script_panel_actions(scripts_.panel_script_id(), &acts);
            for (size_t i = 0; i < acts.size(); ++i) {
                const int b = frame_.pt(22);
                ax -= b;
                const int ay = hy + (hh - b) / 2;
                if (hovered(kHScriptAct, static_cast<int>(i))) ui.rect(ax, ay, b, b, c.hover, frame_.pt(5));
                if (const int ic = ui_icon_named(acts[i].first); ic >= 0) ui.icon(static_cast<UiIcon>(ic), ax + (b - frame_.pt(14)) / 2, ay + (b - frame_.pt(14)) / 2, frame_.pt(14), c.muted);
                else ui.text_mid(ax + b / 2, ay, b, acts[i].first.empty() ? std::string("?") : acts[i].first, 11.5f, c.muted);
                spot(ax, ay, ax + b, ay + b, kHScriptAct, static_cast<int>(i), acts[i].second);
                ax -= frame_.pt(2);
            }
        } else {
            act(UiIcon::kRefresh, kHHeadRefresh, "Refresh");
        }
        if (tab == 0) act(UiIcon::kPlus, kHHeadNew, "New file");
        // Build's and Debug's machine, where it is another: its server and its name, in its colour.
        if (const MachineShown& m = tab == 4 ? s.place.debug : s.place.on; (tab == 4 || tab == 5) && !m.host.empty()) {
            const float* const hue = m.tinted ? m.rgb : c.muted;
            const int nx = hx + frame_.pt(12) + ui.text_w(head, 12.5f, true) + frame_.pt(10), nw = ax - nx - frame_.pt(18);
            if (nw > frame_.pt(20)) {
                ui.icon(UiIcon::kServer, nx, hy + (hh - frame_.pt(13)) / 2, frame_.pt(13), hue);
                const int got = ui.text(nx + frame_.pt(18), hy, hh, m.name, 12, c.text, false, nw);
                if (m.tinted) ui.rect(nx, hy + hh - frame_.pt(4), frame_.pt(18) + got, frame_.pt(2), hue, static_cast<float>(frame_.pt(1)));
            }
        }
        ui.rect(hx, hy + hh - 1, pw - 1, 1, c.line);
    }

    // ------------------------------------------------ the bottom panel's actions (the terminals' split)
    if (int dx0 = 0, dy0 = 0, dx1 = 0, tabs = frame_.tabs_px(); tabs && layout_.dock_edges(&dx0, &dy0, &dx1)) {
        ui.over_popups();
        const int b = frame_.pt(22), ay = dy0 + (tabs - b) / 2;
        int ax = dx1 - frame_.pt(8) - b;
        auto act = [&](UiIcon icon, Hit hit, const std::string& tip, PaintSite at = PaintSite::current()) {
            ui.rect(ax - frame_.pt(4), dy0 + frame_.pt(2), b + frame_.pt(6), tabs - frame_.pt(4), c.chrome);
            if (hovered(hit)) ui.rect(ax, ay, b, b, c.hover, frame_.pt(5));
            ui.icon(icon, ax + (b - frame_.pt(14)) / 2, ay + (b - frame_.pt(14)) / 2, frame_.pt(14), c.muted, at);
            spot(ax, ay, ax + b, ay + b, hit, 0, tip, at);
            ax -= b + frame_.pt(2);
        };
        act(UiIcon::kChevronDown, kHDockHide, "Hide  " + input_.command_keys_shown("Show or hide the terminal"));
        act(UiIcon::kPlus, kHDockNew, "New terminal  " + input_.command_keys_shown("New terminal"));
        ui.rect(dx0, dy0, dx1 - dx0, 1, c.line);
    }
    ui.unclip();
}

// The chooser and the tooltip: over everything else, so laid out last.
void StudioFeature::studio_end_layout(int w, int h, FrameDesc& fd) {
    if (!frame_.studio_on() || !studio_ || !studio_->ui.ok()) return;
    Studio& s = *studio_;
    UiPaint& ui = s.ui;
    const UiChrome& c = s.ink;
    if (s.menu && !s.rows.empty() && fd.popup_count < std::size(fd.popups)) {
        const float title_pt = 13, small_pt = 11.5f;
        const int rh = frame_.pt(30), hh = frame_.pt(24), pad = frame_.pt(6);
        int mw = frame_.pt(260);
        for (const Studio::Row& r : s.rows) mw = std::max(mw, frame_.pt(44) + ui.text_w(r.title, title_pt) + frame_.pt(16) + ui.text_w(r.detail, small_pt) + frame_.pt(16));
        mw = std::min(mw, w - frame_.pt(20));
        const bool foot = s.menu != 4;  // (the strip's "More" has none)
        int mh = pad * 2 + (foot ? frame_.pt(36) : 0);
        for (const Studio::Row& r : s.rows) mh += r.heading ? hh : rh;
        const int mx = std::clamp(s.ax, frame_.pt(6), w - mw - frame_.pt(6)), my = s.ay;
        static constexpr u32 kNone = 0;
        Popup& q = fd.popups[fd.popup_count++];
        q = Popup{};
        q.x = mx, q.y = my, q.w = mw, q.h = std::min(mh, h - my - frame_.pt(6));
        q.cols = q.rows = 1;
        q.cells = &kNone;
        q.pad_x = q.w;
        q.border_px = static_cast<float>(std::max(1, frame_.pt(1)));
        copy4(s.shadow_bg, c.chrome);
        q.bg = s.shadow_bg;
        q.radius = frame_.look().pill;
        q.shadow = frame_.look().shadow > 0 ? static_cast<float>(frame_.pt(6)) : 0;
        q.shadow_dy = q.shadow * 0.3f;
        ui.over_popups();
        ui.clip(mx, my, mx + mw, my + q.h);
        // (Anything else the click lands on closes it: under the menu's
        // rows, which are looked for first, as the last laid out are.)
        s.spots.push_back({0, 0, w, h, kHMenuBack, 0, {}});
        paint_ground(fd, PaintPart::kChooser, {0, 0, w, h}, "closes it");
        int y = my + pad;
        for (size_t i = 0; i < s.rows.size(); ++i) {
            const Studio::Row& r = s.rows[i];
            if (r.heading) {
                ui.text(mx + frame_.pt(14), y + frame_.pt(2), hh, r.title, 10.5f, c.muted, true);
                y += hh;
                continue;
            }
            const bool lit = static_cast<int>(i) == s.sel;
            if (lit) ui.rect(mx + pad, y, mw - 2 * pad, rh, c.sel, frame_.pt(3));
            ui.icon(r.icon, mx + frame_.pt(16), y + (rh - frame_.pt(15)) / 2, frame_.pt(15), r.current ? c.accent : c.muted);
            const int tw = ui.text(mx + frame_.pt(42), y, rh, r.title, title_pt, c.text, r.current, mw - frame_.pt(60));
            if (!r.detail.empty()) ui.text(mx + frame_.pt(42) + tw + frame_.pt(10), y, rh, r.detail, small_pt, c.muted, false, mw - frame_.pt(70) - tw - frame_.pt(16));
            if (r.current) ui.icon(UiIcon::kCheck, mx + mw - frame_.pt(30), y + (rh - frame_.pt(13)) / 2, frame_.pt(13), c.accent);
            s.spots.push_back({mx, y, mx + mw, y + rh, kHMenuRow, static_cast<int>(i), {}});
            paint_hit(fd, PaintPart::kChooser, {mx, y, mx + mw, y + rh}, "row", r.title);
            y += rh;
        }
        if (foot) {
            ui.rect(mx + pad, y + frame_.pt(4), mw - 2 * pad, std::max(1, frame_.pt(1)), c.line);
            const bool foot_hot = s.hover == kHMenuFoot;
            if (foot_hot) ui.rect(mx + pad, y + frame_.pt(8), mw - 2 * pad, frame_.pt(26), c.hover, frame_.pt(6));
            ui.icon(UiIcon::kGear, mx + frame_.pt(16), y + frame_.pt(8) + (frame_.pt(26) - frame_.pt(14)) / 2, frame_.pt(14), c.muted);
            ui.text(mx + frame_.pt(42), y + frame_.pt(8), frame_.pt(26), s.menu == 1 ? "Edit the run configurations\xE2\x80\xA6" : "Look for targets again", 12.5f, c.text);
            s.spots.push_back({mx, y + frame_.pt(8), mx + mw, y + frame_.pt(34), kHMenuFoot, 0, {}});
            paint_hit(fd, PaintPart::kChooser, {mx, y + frame_.pt(8), mx + mw, y + frame_.pt(34)}, "foot");
        }
        ui.unclip();
    }
    // A tooltip under what the mouse is over, in the toolbar and the strips.
    if (!s.menu && !s.tip_off && s.hover != kHNone && s.hover != kHMenuBack && frame_.mouse_in_window() && fd.popup_count < std::size(fd.popups)) {
        const Studio::Spot* at = nullptr;
        for (const Studio::Spot& sp : s.spots)
            if (sp.hit == s.hover && sp.arg == std::max(0, s.hover_arg) && !sp.tip.empty()) at = &sp;
        const bool strip_tool = at && at->hit == kHStrip;
        if (at && !strip_tool) {
            std::string tip = at->tip;
            while (!tip.empty() && tip.back() == ' ') tip.pop_back();
            const size_t two = tip.find("  ");
            const std::string words = tip.substr(0, two), keys = two == std::string::npos ? std::string() : tip.substr(two + 2);
            const int tw = ui.text_w(words, 12) + (keys.empty() ? 0 : frame_.pt(10) + ui.text_w(keys, 12));
            const int bw = tw + frame_.pt(20), bh = frame_.pt(26);
            const int bx = std::clamp((at->x0 + at->x1) / 2 - bw / 2, frame_.pt(4), w - bw - frame_.pt(4)), by = at->y1 + frame_.pt(6);
            static constexpr u32 kNone = 0;
            Popup& q = fd.popups[fd.popup_count++];
            q = Popup{};
            q.x = bx, q.y = by, q.w = bw, q.h = bh;
            q.cols = q.rows = 1;
            q.cells = &kNone;
            q.pad_x = q.w;
            q.border_px = static_cast<float>(std::max(1, frame_.pt(1)));
            q.radius = frame_.look().pill;
            q.shadow = frame_.look().shadow > 0 ? static_cast<float>(frame_.pt(4)) : 0;
            q.shadow_dy = static_cast<float>(frame_.pt(2));
            ui.over_popups();
            const int ww = ui.text(bx + frame_.pt(10), by, bh, words, 12, c.text);
            if (!keys.empty()) ui.text(bx + frame_.pt(10) + ww + frame_.pt(10), by, bh, keys, 12, c.muted);
        }
    }
}

// ---------------------------------------------------------------- the run chooser

void StudioFeature::studio_chooser(int which) {
    if (!studio_) studio_ = std::make_shared<Studio>();
    Studio& s = *studio_;
    s.rows.clear();
    s.menu = which;
    if (which == 1) {
        const std::string chosen = build_.build_chosen();
        std::string system;
        for (const BuildTask& t : build_.build_tasks()) {
            const std::string heading = t.config ? std::string("Run configurations") : t.system;
            if (heading != system) s.rows.push_back({UiIcon::kDot, system = heading, "", "", true});
            const std::string key = t.system + "\t" + t.name;
            UiIcon icon = t.config ? UiIcon::kPlay : UiIcon::kHammer;
            if (t.name.find("Test") != std::string::npos || t.name.find("test") != std::string::npos) icon = UiIcon::kFlask;
            else if (t.name.find("Clean") != std::string::npos) icon = UiIcon::kClose;
            else if (t.name.find("onfigure") != std::string::npos) icon = UiIcon::kGear;
            std::string detail = t.config ? t.program.substr(t.program.find_last_of('/') + 1) : t.cmd;
            if (utf8_head(detail, 48).size() < detail.size()) detail = std::string(utf8_head(detail, 47)) + "\xE2\x80\xA6";
            s.rows.push_back({icon, t.name, detail, key, false, key == chosen});
        }
        if (s.rows.empty()) s.rows.push_back({UiIcon::kWarning, "No build system found", "open a folder with one", "", false, false});
    } else {
        s.rows.push_back({UiIcon::kDot, "Run on", "", "", true});
        for (size_t i = 0; i < s.targets.size(); ++i)
            s.rows.push_back({target_icon(s.targets[i].kind), s.targets[i].name, s.targets[i].detail, std::to_string(i), false, i == s.target});
    }
    s.sel = 0;
    for (size_t i = 0; i < s.rows.size(); ++i)
        if (s.rows[i].current || (s.sel == 0 && s.rows[s.sel].heading && !s.rows[i].heading)) s.sel = static_cast<int>(i);
    // Under its half of the field.
    for (const Studio::Spot& sp : s.spots)
        if (sp.hit == (which == 1 ? kHTask : kHTarget)) s.ax = sp.x0, s.ay = sp.y1 + frame_.pt(4);
    status_.redraw();
}

bool StudioFeature::studio_key(const SDL_KeyboardEvent& k) {
    if (!studio_ || !studio_->menu) return false;
    Studio& s = *studio_;
    auto step = [&](int by) {
        const int n = static_cast<int>(s.rows.size());
        int i = s.sel;
        for (int tries = 0; tries < n; ++tries) {
            i = (i + by + n) % n;
            if (!s.rows[static_cast<size_t>(i)].heading) break;
        }
        s.sel = i;
    };
    switch (k.key) {
        case SDLK_ESCAPE: s.menu = 0; break;
        case SDLK_UP:
        case SDLK_K: step(-1); break;
        case SDLK_DOWN:
        case SDLK_J: step(1); break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER: studio_choose(s.sel); break;
        default: break;
    }
    status_.redraw();
    return true;
}

void StudioFeature::studio_choose(int i) {
    Studio& s = *studio_;
    if (i < 0 || static_cast<size_t>(i) >= s.rows.size() || s.rows[static_cast<size_t>(i)].heading) return;
    const Studio::Row r = s.rows[static_cast<size_t>(i)];
    const int which = s.menu;
    s.menu = 0;
    if (which == 1 && !r.key.empty()) build_.build_choose(r.key);
    if (which == 2 && !r.key.empty()) {
        s.target = static_cast<size_t>(std::stoul(r.key));
        build_.lab_select(s.target);  // (the Targets cards pick the same)
    }
    if (which == 3 && !r.key.empty()) build_.lab_run(r.key);
    if (which == 4 && !r.key.empty()) studio_tool(std::stoi(r.key));
    status_.redraw();
}

// A Targets card's menu: everything its kind of target can do.
void StudioFeature::studio_card_menu(size_t card, int x, int y) {
    if (!studio_) studio_ = std::make_shared<Studio>();
    Studio& s = *studio_;
    s.rows.clear();
    s.menu = 3;
    const std::vector<TargetChoice> all = build_.lab_choices();
    s.rows.push_back({UiIcon::kDot, card < all.size() ? all[card].name : std::string("Target"), "", "", true});
    for (const auto& [label, command] : build_.lab_menu(card)) {
        UiIcon icon = UiIcon::kPlay;
        if (command.find("build task") != std::string::npos) icon = UiIcon::kHammer;
        else if (command.find("Flash") != std::string::npos || command.find("Program") != std::string::npos) icon = UiIcon::kBolt;
        else if (command.find("debug") != std::string::npos || command.find("Attach") != std::string::npos) icon = UiIcon::kBug;
        else if (command.find("monitor") != std::string::npos || command.find("RTT") != std::string::npos || command.find("Tcl") != std::string::npos) icon = UiIcon::kTerminal;
        else if (command.find("waves") != std::string::npos || command.find("ILA") != std::string::npos) icon = UiIcon::kWave;
        else if (command.find("timing") != std::string::npos || command.find("Profile") != std::string::npos || command.find("profile") != std::string::npos || command.find("bytes") != std::string::npos) icon = UiIcon::kChart;
        else if (command.find("tests") != std::string::npos) icon = UiIcon::kFlask;
        else if (command.find("\xE2\x80\xA6") != std::string::npos || command.find("Kconfig") != std::string::npos) icon = UiIcon::kGear;
        else if (command.find("Show") != std::string::npos) icon = UiIcon::kList;
        const std::string keys = input_.command_keys_shown(command);
        s.rows.push_back({icon, label, keys, command, false, false});
    }
    s.sel = 1;
    s.ax = x - frame_.pt(260);
    s.ay = y + frame_.pt(4);
    status_.redraw();
}

// A strip's button, or the row of its "More" menu: its tool shown, or
// hidden when it is on show.
void StudioFeature::studio_tool(int arg) {
    const Tool t = static_cast<Tool>(arg);
    const ToolDef& d = kToolDefs[t];
    if (d.panel_tab >= 0) {
        if (layout_.panel_px() > 0 && static_cast<int>(layout_.panel_tab()) == d.panel_tab) layout_.panel_toggle();  // (its button again: the panel hides)
        else layout_.panel_show_tab(static_cast<u32>(d.panel_tab));
    } else if (t == kTSerial && board_.serial_dock_on()) {
        board_.serial_dock_show(false);  // (its button again: the picker goes)
    } else if ((t == kTTerminal || t == kTSerial || t == kTConsole) && layout_.dock_tool() == dock_code(t)) {
        layout_.dock_hide();  // (its button again: the bottom panel goes)
    } else if (t == kTTerminal) {
        terms_.dock_terminal();
    } else if (t == kTSerial) {
        input_.command_by_title("Open the board's serial monitor");
    } else if (t == kTConsole) {
        debug_.debug_console(false);
    } else if (t == kTOutline) {
        layout_.right_toggle(kRightOutline);
    } else if (t == kTHistory) {
        layout_.right_toggle(kRightHistory);
    } else if (t == kTMessages) {
        layout_.right_toggle(kRightMessages);
    } else if (t == kTInspector) {
        build_.lab_toggle_inspector();
    }
}

// ---------------------------------------------------------------- the mouse

bool StudioFeature::studio_mouse_motion(const SDL_MouseMotionEvent& m) {
    if (!studio_) return false;
    Studio& s = *studio_;
    const int px = static_cast<int>(m.x * frame_.density()), py = static_cast<int>(m.y * frame_.density());
    build_.lab_hover(px, py);  // (a Targets card's button, the Inspector's)
    layout_.right_hover(px, py);  // (the Outline's, History's, Messages')
    board_.serial_dock_hover(px, py);
    Hit hit = kHNone;
    int arg = -1;
    for (auto it = s.spots.rbegin(); it != s.spots.rend(); ++it)  // (the last laid out is on top)
        if (px >= it->x0 && px < it->x1 && py >= it->y0 && py < it->y1) {
            if (it->hit == kHMenuBack) break;
            hit = it->hit, arg = it->arg;
            break;
        }
    const bool in_status = frame_.status_px() && py >= win_h() - frame_.status_px();
    if (in_status || in_status != s.in_status) s.in_status = in_status, status_.redraw();
    if (s.menu && hit == kHMenuRow && arg != s.sel) s.sel = arg, status_.redraw();
    if (hit != s.hover || arg != s.hover_arg) {
        s.hover = hit, s.hover_arg = arg;
        s.tip_off = false;
        status_.redraw();
    }
    return hit != kHNone || s.menu;
}

bool StudioFeature::studio_mouse_down(const SDL_MouseButtonEvent& b) {
    if (!frame_.studio_on() || !studio_) return false;
    Studio& s = *studio_;
    const int px = static_cast<int>(b.x * frame_.density()), py = static_cast<int>(b.y * frame_.density());
    if (!s.menu && b.button == SDL_BUTTON_LEFT && build_.lab_mouse_down(px, py)) return true;  // the Inspector (apptargets.cpp)
    if (!s.menu && b.button == SDL_BUTTON_LEFT && layout_.right_mouse_down(px, py, b.clicks)) return true;  // the Outline, History, Messages (appright.cpp)
    if (!s.menu && b.button == SDL_BUTTON_LEFT && board_.serial_dock_mouse_down(px, py, b.clicks)) return true;  // the serial picker (appserial.cpp)
    const Studio::Spot* at = nullptr;
    for (auto it = s.spots.rbegin(); it != s.spots.rend(); ++it)
        if (px >= it->x0 && px < it->x1 && py >= it->y0 && py < it->y1) {
            at = &*it;
            break;
        }
    // Over the toolbar and the strips, nothing else has the click.
    const bool frame = py < frame_.toolbar_px() || px < frame_.strip_px() || px >= win_w() - frame_.rstrip_px() || (layout_.panel_px() > 0 && px >= frame_.panel_x0() && px < frame_.panel_x0() + layout_.panel_px() && py < frame_.toolbar_px() + frame_.head_px());
    if (!at) {
        if (s.menu) s.menu = 0, status_.redraw();
        return frame && py < win_h() - frame_.status_px();
    }
    if (b.button != SDL_BUTTON_LEFT) return true;
    const Hit hit = at->hit;
    const int arg = at->arg;
    status_.redraw();
    s.tip_off = true;  // (what it opens, a dialog, a menu, is what the user looks at now)
    if (s.menu && hit != kHMenuRow && hit != kHMenuFoot) {
        const int was = s.menu;
        s.menu = 0;
        if ((hit == kHTask && was == 1) || (hit == kHTarget && was == 2) || (hit == kHStripMore && was == 4) || hit == kHMenuBack) return true;
    }
    switch (hit) {
        case kHProject: input_.find_box(kBoxFolder); break;
        case kHBranch: input_.command_by_title("Git: Switch branch\xE2\x80\xA6"); break;
        case kHActivity: layout_.panel_show_tab(build_.lab_failed_note().empty() ? 5 : 1); break;
        case kHTask: studio_chooser(1); break;
        case kHTarget: studio_chooser(2); break;
        case kHBuild:
            // (Its folder's tasks not read yet, or its machine out of reach: not waited for, build_run says so.)
            if (!build_.built_for(workspace_.build_root()) || !build_.run_held("Build", RunWait::kNone).empty() || !build_.build_run_named("Build")) build_.build_run(-1);
            break;
        case kHRun: build_.build_run(-1); break;
        case kHSwitch: build_.run_place_switch(); break;
        case kHDebug: input_.command_by_title("Start or continue debugging"); break;
        case kHFlash: {
            const Target tk = s.target < s.targets.size() ? s.targets[s.target].kind : kHost;
            input_.command_by_title(tk == kFpga ? "Program the FPGA (SRAM)" : "Flash the board");
            break;
        }
        case kHStop:
            if (debug_.debug_running()) input_.command_by_title("Stop debugging");
            else build_.build_stop();
            break;
        case kHSearch: input_.find_box(kBoxAll); break;
        case kHPanel: layout_.panel_toggle(); break;
        case kHBottom: input_.command_by_title("Show or hide the terminal"); break;
        case kHSettings: layout_.settings_open(); break;
        case kHCommands: input_.leader_toggle(); break;
        case kHNewWindow: session_.window_new(); break;
        case kHStrip: studio_tool(arg); break;
        case kHStripMore: {
            s.rows.clear();
            s.menu = 4;
            for (Tool t : s.strip_more) s.rows.push_back({kToolDefs[t].icon, kToolDefs[t].name, "", std::to_string(static_cast<int>(t)), false, false});
            s.sel = 0;
            s.ax = at->x1 + frame_.pt(4);
            s.ay = std::max(frame_.toolbar_px(), at->y1 - static_cast<int>(s.rows.size()) * frame_.pt(30) - frame_.pt(12));
            break;
        }
        case kHHeadNew: input_.command_by_title("New file in the project\xE2\x80\xA6") || (layout_.panel_show_tab(0), panels_.panel_focus(true), layout_.panel_begin_input(1), true); break;
        case kHHeadRefresh:
            panels_.panel_refresh();
            if (layout_.panel_tab() == 2) repo_.git_refresh();
            break;
        case kHHeadHide: layout_.panel_toggle(); break;
        case kHScriptStrip: {
            const std::string id = arg >= kRightPanels ? scripts_.script_panel_id(true, static_cast<u32>(arg - kRightPanels)) : scripts_.script_panel_id(false, static_cast<u32>(arg));
            if (scripts_.script_panel_shown(id)) scripts_.script_panel_hide(id);  // (its button again: it hides)
            else scripts_.script_panel_show(id, false);
            break;
        }
        case kHScriptAct: scripts_.script_panel_act(scripts_.panel_script_id(), arg); break;
        case kHScriptButton: scripts_.script_toolbar_click(static_cast<u32>(arg)); break;
        case kHDockHide: input_.command_by_title("Show or hide the terminal"); break;
        case kHDockNew: input_.command_by_title("New terminal"); break;
        case kHMenuRow:
            studio_choose(arg);
            break;
        case kHMenuFoot:
            if (s.menu == 1) {
                s.menu = 0;
                input_.command_by_title("Edit the run configurations");
            } else {
                s.menu = 0;
                build_.lab_rescan();
            }
            break;
        default: break;
    }
    return true;
}


std::string StudioFeature::studio_dump() {
    if (!studio_) return "no studio";
    Studio& s = *studio_;
    std::string out = "task: " + build_.build_chosen() + " | target: " + (s.target < s.targets.size() ? s.targets[s.target].name : "-") + " | targets:";
    for (const FoundTarget& f : s.targets) out += " " + f.name;
    // (Where to click, in window coordinates as a script's click: takes:
    // the chooser's halves, and the open menu's rows.)
    auto mid = [&](const Studio::Spot& sp) {
        return std::to_string(std::lround((sp.x0 + sp.x1) / 2 / frame_.density())) + "," + std::to_string(std::lround((sp.y0 + sp.y1) / 2 / frame_.density()));
    };
    for (const Studio::Spot& sp : s.spots) {
        if (sp.hit == kHTask) out += " | task@" + mid(sp);
        if (sp.hit == kHTarget) out += " | target@" + mid(sp);
        if (sp.hit == kHCommands) out += " | commands@" + mid(sp);
        if (sp.hit == kHSwitch) out += " | switch@" + mid(sp);
        if (sp.hit == kHBuild) out += " | build@" + mid(sp);
    }
    const RunPlace& p = s.place;
    out += " | action: " + (p.verb.empty() ? std::string("none") : p.verb + (p.what.empty() ? "" : " " + p.what)) + " on " + p.on.name + " | host: " + p.on.name;
    if (!p.board.empty()) out += " | board: " + p.board + " from " + p.board_on.name;
    if (!p.held.empty()) out += " | held: " + p.held;
    if (!p.whose.empty()) out += " | elsewhere: " + p.file + " belongs to " + p.whose;
    if (!p.last.host.empty()) out += " | last on: " + p.last.name;
    if (!p.debug.host.empty()) out += " | debug on: " + p.debug.name;
    // (What is between the project's name or its branch and the buttons at the right: less than nothing, and they are over it.)
    int left = -1, right = -1;
    for (const Studio::Spot& sp : s.spots) {
        if (sp.hit == kHProject || sp.hit == kHBranch) left = std::max(left, sp.x1);
        if (sp.hit == kHBuild) right = sp.x0;
    }
    if (left >= 0 && right >= 0) out += " | room " + std::to_string(std::lround((right - left) / frame_.density()));
    if (s.words_h) out += " | words " + std::to_string(s.words_h) + " in " + std::to_string(s.row_h);
    if (s.menu) {
        out += " | menu " + std::to_string(s.menu) + ":";
        for (const Studio::Spot& sp : s.spots)
            if (sp.hit == kHMenuRow && static_cast<size_t>(sp.arg) < s.rows.size()) out += " " + s.rows[static_cast<size_t>(sp.arg)].title + "@" + mid(sp);
    }
    return out;
}

// Where things are, in window coordinates (what a script's click: takes),
// so the tests click on them wherever the frame puts them: a line for the
// frame's bands, the side panel, the bottom panel's dock, and one for each
// split (its box, where its text starts, its tab bar and the middle of
// each tab, its "+", and its minimap if it has one; "*" before the split
// with the keyboard).
}  // namespace blit

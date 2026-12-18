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
#include <fstream>
#include <regex>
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
#include "remote.hpp"
#include "render.hpp"
#include "tabbar.hpp"
#include "tree.hpp"
#include "uipaint.hpp"

namespace blit {

namespace {

enum Hit : u16 {
    kHNone, kHProject, kHBranch, kHActivity, kHTask, kHTarget, kHBuild, kHRun, kHDebug, kHFlash, kHStop, kHSearch, kHPanel,
    kHBottom, kHSettings, kHStrip, kHHeadNew, kHHeadRefresh, kHHeadHide, kHMenuRow, kHMenuFoot, kHMenuBack, kHDockHide, kHDockNew, kHStripMore,
    kHNewWindow,  // the tab in front to a window of its own (appwindows.cpp)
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
    {"Messages", UiIcon::kBell, -1},  {"Targets", UiIcon::kChip, 7},     {"Inspector", UiIcon::kInspect, -1},
};
constexpr Tool kLeftTop[] = {kTProject, kTTargets, kTGit, kTProblems, kTBuild, kTDebug, kTTests, kTProfile};
constexpr Tool kLeftFoot[] = {kTTerminal, kTSerial, kTConsole};
constexpr Tool kRight[] = {kTInspector, kTOutline, kTHistory, kTMessages};
const char* const kPanelTitles[] = {"Files", "Problems", "Git", "Profile", "Debug", "Build", "Tests", "Targets"};

// The targets a project can be run on, found from its files.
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
// WCAG's contrast ratio of two colours, 1 to 21.
std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// The first bytes of a file, lower case.
std::string head_of(const std::filesystem::path& p, size_t n = 8192) {
    std::ifstream f(p, std::ios::binary);
    std::string s(n, '\0');
    f.read(s.data(), static_cast<std::streamsize>(n));
    s.resize(static_cast<size_t>(std::max<std::streamsize>(0, f.gcount())));
    return lower(s);
}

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
    std::string targets_root = "\x01";
    size_t target = 0;
    UiChrome ink{};
    float shadow_bg[4] = {};
    std::vector<std::vector<u32>> cells;  // (ui_cells: the chrome popups' cells, their words taken out)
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

// What the project can run on: this machine, and the boards and devices its files are for.
std::vector<FoundTarget> find_targets(const std::string& root) {
    std::vector<FoundTarget> out;
    if (std::string host, there; split_remote(root, &host, &there)) {  // (the machine the project is on)
        out.push_back({kHost, host, "the project's machine"});
        return out;
    }
#if defined(__APPLE__)
    out.push_back({kHost, "My Mac", "this machine"});
#else
    out.push_back({kHost, "This machine", "the host"});
#endif
    if (root.empty() || is_remote(root)) return out;
    namespace fs = std::filesystem;
    std::error_code ec;
    bool stm = false, esp = false, fpga = false, hip = false;
    std::string stm_chip, esp_chip, board, hip_file;
    int seen = 0;
    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; it != end && seen < 4000; it.increment(ec)) {
        if (ec) break;
        ++seen;
        const fs::path& p = it->path();
        const std::string name = lower(p.filename().string());
        if (it->is_directory(ec)) {
            if (name.starts_with(".") || name == "build" || name.starts_with("build-") || name == "node_modules" || name.starts_with("cmake-build") || it.depth() > 4)
                it.disable_recursion_pending();
            continue;
        }
        const std::string ext = lower(p.extension().string());
        const std::string dir = lower(p.parent_path().string());
        if (ext == ".ioc" || ((dir.find("stm32") != std::string::npos || name.find("stm32") != std::string::npos) && (ext == ".c" || ext == ".ld" || ext == ".s"))) {
            stm = true;
            if (stm_chip.empty()) {
                const std::string h = head_of(p);
                for (const char* chip : {"h743", "h750", "f407", "f411", "f103", "g474", "l476", "u575", "h723", "f746"})
                    if (h.find(chip) != std::string::npos || name.find(chip) != std::string::npos) stm_chip = std::string("STM32") + chip;
            }
        } else if (name == "sdkconfig" || name == "sdkconfig.defaults" || name == "idf_component.yml") {
            esp = true;
            const std::string h = head_of(p, 65536);
            for (const char* chip : {"esp32s3", "esp32s2", "esp32c3", "esp32c6", "esp32"})
                if (esp_chip.empty() && h.find(std::string("config_idf_target_") + chip + "=y") != std::string::npos) esp_chip = chip;
        } else if (ext == ".xdc") {
            fpga = true;
            if (name.find("basys") != std::string::npos) board = "Basys 3";
            else if (name.find("arty") != std::string::npos) board = "Arty A7";
            else if (name.find("nexys") != std::string::npos) board = "Nexys A7";
        } else if (ext == ".hip") {
            hip = true;
            if (hip_file.empty()) hip_file = p.filename().string();
        }
    }
    // (A board the project's run configurations name: .blit/run.json's "chip", when no file said one.)
    if (std::string run; !stm && !esp && fs_read(root + "/.blit/run.json", &run)) {
        std::smatch m;
        if (std::regex_search(run, m, std::regex(R"re("chip"\s*:\s*"([^"]+)")re"))) {
            const std::string chip = lower(m[1].str());
            if (chip.starts_with("stm32")) stm = true, stm_chip = chip.substr(0, 9);
            else if (chip.starts_with("esp32")) esp = true, esp_chip = chip;
        }
    }
    for (char& c : stm_chip) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (stm) out.push_back({kStm32, stm_chip.empty() ? "STM32" : stm_chip, "flash over ST-Link or DFU"});
    if (esp) {
        std::string chip = esp_chip.empty() ? "ESP32" : esp_chip;
        for (char& c : chip) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if (chip.size() > 5 && chip[5] != '-') chip.insert(5, "-");
        out.push_back({kEsp32, chip, "flash with esptool"});
    }
    if (fpga) out.push_back({kFpga, board.empty() ? "FPGA" : board, "bitstream through Vivado"});
    if (hip) out.push_back({kHip, "AMD GPU (HIP)", hip_file});
    return out;
}

}  // namespace

StudioFeature::StudioFeature(AppCore& core) : core_(core) {}
StudioFeature::~StudioFeature() = default;
int StudioFeature::win_w() {
    int w = 0, h = 0;
    core_.window_px(&w, &h);
    return w;
}
int StudioFeature::win_h() {
    int w = 0, h = 0;
    core_.window_px(&w, &h);
    return h;
}

// ---------------------------------------------------------------- drawing

void StudioFeature::studio_begin(int w, int h, FrameDesc& fd) {
    if (!studio_) studio_ = std::make_shared<Studio>();
    Studio& s = *studio_;
    if (!s.opened && core_.font_ready()) {
        s.ui.open(core_.font().path());
        s.opened = true;
        core_.ui_painter_set(&s.ui);
    }
    s.ui.begin(&core_.renderer(), &fd, core_.text_scale() * core_.config().ui_scale, w, h);
    s.spots.clear();
    s.ink = core_.chrome();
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
    if (!core_.studio_on() || !studio_ || !v.buf || !v.grid.cols || !v.grid.rows || fd.popup_count >= std::size(fd.popups) || fd.view_count == 0) return;
    std::vector<u32>& cells = studio_->page[fd.view_count - 1];
    cells.assign(static_cast<size_t>(v.grid.cols) * v.grid.rows, 0);
    GridSpec g = v.grid;
    g.pict_rows = nullptr;
    g.has_sel = false;
    fill_grid(*v.buf, core_.font(), g, cells.data());
    const Editor& ed = core_.front_doc()->ed;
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
    p.bg = core_.frame_theme().bg;
    p.ui = true;
    p.code_inks = 0;
    const Look lk = core_.look();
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
    if (!s.ui.ok() || !core_.font_ready() || !core_.studio_on()) return;
    UiPaint& ui = s.ui;
    Font& font = core_.font();
    const int cw = font.cell_w(), ch = font.cell_h();
    const float size = std::clamp(font.px() / std::max(core_.text_scale(), 0.5f) * 0.94f, 10.0f, 16.0f);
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
        std::vector<u32>& out = s.cells[used++];
        out.assign(p.cells, p.cells + static_cast<size_t>(p.cols) * p.rows);
        const float* inks = p.palette ? p.palette : &fd.theme.palette[0][0];
        ui.after(i + 1);
        ui.clip(std::max(p.x, 0), std::max(p.y, 0), p.x + p.w, p.y + p.h);
        u32 code = p.cols;  // (this row's)
        // A cell's character for the UI face; 0: it stays a glyph; ' ': blank.
        auto take = [&](u32 cell, bool* bold, u32 at) -> u32 {
            if (blank(cell)) return ' ';
            if (at >= code) return 0;
            const u32 ink = (cell >> kCellInkShift) & 31;
            if (p.code_inks >> ink & 1) return 0;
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
                // What ends at the row's end (keys, counts) is set flush right.
                if (to >= p.cols && runs[e - 1].last + 2 >= p.cols && runs[a].c0 * 2 > p.cols) {
                    int width = 0;
                    for (size_t j = a; j < e; ++j) width += ui.text_w(runs[j].text, size, runs[j].bold) + (j > a && runs[j].gap ? space : 0);
                    pen = std::max(pen - cw * 2, left + static_cast<int>(runs[e - 1].last + 1) * cw - width);
                }
                for (size_t j = a; j < e && pen < limit; ++j) {
                    const Run& run = runs[j];
                    if (j > a) pen += run.gap ? space : 0;
                    pen += ui.text(pen, y, ch, run.text, size, inks + static_cast<size_t>(run.ink) * 4, run.bold, std::max(limit - pen, cw));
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
    (void)fd;
    if (!core_.studio_on() || !studio_ || !studio_->ui.ok()) return;
    Studio& s = *studio_;
    UiPaint& ui = s.ui;
    const UiChrome& c = s.ink;
    const int tb = core_.toolbar_px(), sw = core_.strip_px(), rw = core_.rstrip_px(), bottom = h - core_.status_px();
    auto spot = [&](int x0, int y0, int x1, int y1, Hit hit, int arg = 0, std::string tip = {}) { s.spots.push_back({x0, y0, x1, y1, hit, arg, std::move(tip)}); };
    auto hovered = [&](Hit hit, int arg = 0) { return s.hover == hit && (s.hover_arg == arg || arg < 0); };

    // Project folder and its targets.
    const std::string rooted = core_.panel_root_dir();
    const std::string root_dir = !rooted.empty() ? rooted : core_.default_workdir();
    if (core_.lab_scanned()) {  // (the Targets tool window's, once its folder has been looked through: one list)
        s.targets.clear();
        for (const TargetChoice& t : core_.lab_choices()) s.targets.push_back({static_cast<Target>(t.kind), t.name, t.detail});
        s.target = std::min(core_.lab_selected(), s.targets.empty() ? size_t(0) : s.targets.size() - 1);
        s.targets_root = root_dir;
    } else if (root_dir != s.targets_root) {
        s.targets_root = root_dir;
        const std::string was = s.target < s.targets.size() ? s.targets[s.target].name : std::string();
        s.targets = find_targets(root_dir);
        s.target = 0;
        // (A run configuration that flashes and debugs a board: that board, not this machine.)
        if (const BuildTask* rc = core_.run_config(); rc && rc->board.set && s.targets.size() > 1)
            for (size_t i = 1; i < s.targets.size(); ++i)
                if (s.targets[i].kind == kStm32 || s.targets[i].kind == kEsp32) {
                    s.target = i;
                    break;
                }
        for (size_t i = 0; i < s.targets.size(); ++i)
            if (s.targets[i].name == was) s.target = i;
    }

    // ------------------------------------------------ the toolbar
    ui.unclip();
    ui.rect(0, 0, w, tb, c.toolbar);
    ui.rect(0, tb - 1, w, 1, c.line);
    const int bh = core_.pt(28), by = (tb - bh) / 2;
    const float title_pt = 13, small_pt = 11.5f;
    int x = core_.pt(10);
    // The wordmark: "blit" and the caret after it, a block in the accent
    // (full while something runs, as a terminal's cursor is lit).
    {
        const int ww = ui.text(x + core_.pt(2), 0, tb, "blit", 15, c.text, true);
        const int cx = x + core_.pt(2) + ww + core_.pt(2), ch = core_.pt(13);
        float idle[4];
        mix(idle, c.toolbar, c.accent, 0.55f);
        ui.rect(cx, (tb - ch) / 2 + core_.pt(1), core_.pt(6), ch, core_.build_live() || core_.debug_running() ? c.accent : idle);
        x = cx + core_.pt(6) + core_.pt(8);
        ui.rect(x, core_.pt(10), std::max(1, core_.pt(1)), tb - core_.pt(20), c.line);
        x += core_.pt(4);
    }
    // Every command: the command menu, a click at a time (its chord, or \ in Normal mode, by key).
    // (Narrow, and the gaps beside it taken from the wordmark's: the run chooser keeps its room.)
    {
        const int bw = core_.pt(24);
        if (core_.leader_open()) ui.rect(x, by, bw, bh, c.wash, core_.pt(6));
        else if (hovered(kHCommands)) ui.rect(x, by, bw, bh, c.hover, core_.pt(6));
        ui.icon(UiIcon::kMenu, x + (bw - core_.pt(16)) / 2, by + (bh - core_.pt(16)) / 2, core_.pt(16), core_.leader_open() ? c.accent : c.muted);
        spot(x, by, x + bw, by + bh, kHCommands, 0, "Every command  " + core_.command_keys_shown("Open the command menu"));
        x += bw;
    }
    // What the right side takes (its buttons, the search field), so the
    // project and its branch are cut to what is left rather than drawn under
    // them: a narrow window has the search as a button, then the branch's
    // name shorter, then none.
    const bool running = core_.build_live(), debugging = core_.debug_running();
    const Target tk = s.target < s.targets.size() ? s.targets[s.target].kind : kHost;
    const bool board = tk == kStm32 || tk == kEsp32 || tk == kFpga;
    const bool flash_button = board && (!core_.lab_scanned() || core_.lab_ready(static_cast<int>(tk)));
    const int right_fixed = core_.pt(10) + (7 + (flash_button ? 1 : 0)) * core_.pt(30) + core_.pt(8) + core_.pt(14) + core_.pt(6);
    int search_w = std::clamp(w / 6, core_.pt(150), core_.pt(250));
    int left_room = w - right_fixed - search_w - x - core_.pt(10);
    if (left_room < core_.pt(200)) search_w = 0, left_room = w - right_fixed - core_.pt(28) - x - core_.pt(10);
    // The project: its name, a click to open another.
    {
        std::error_code ec;
        std::string dir = is_remote(root_dir) ? root_dir : std::filesystem::absolute(root_dir, ec).lexically_normal().string();  // ("." named by the folder it is)
        while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
        std::string name = dir.substr(dir.find_last_of('/') + 1);
        if (name.empty()) name = "blit";
        const bool welcome = rooted.empty() && core_.start_shown();  // (no folder yet: the welcome page)
        if (welcome) name = "Open a Project";
        // (Where you are, as a path: the project, then its branch, no widgets.
        // The mouse over either rules it underneath: a click changes it.)
        const int cap = std::clamp(left_room - core_.pt(12), core_.pt(40), core_.pt(200));
        const int tw = std::min(ui.text_w(name, title_pt, true), cap);
        const int x1 = x + core_.pt(6) + tw + core_.pt(6);
        left_room -= x1 - x;
        if (hovered(kHProject)) ui.rect(x + core_.pt(6), by + bh - core_.pt(5), tw, std::max(1, core_.pt(1)), c.muted);
        ui.text(x + core_.pt(6), by, bh, name, title_pt, welcome ? c.muted : c.text, true, cap);
        spot(x, by, x1, by + bh, kHProject, 0, "Open a folder\xE2\x80\xA6");
        x = x1;
    }
    // The branch.
    if (const GitSummary g = core_.git_summary(); g.repo && !(rooted.empty() && core_.start_shown()) && left_room >= core_.pt(14) + core_.pt(16) + core_.pt(40) + core_.pt(14)) {
        const std::string br = g.branch.empty() ? "(" + g.head + ")" : g.branch;
        const int cap = std::min(core_.pt(160), left_room - core_.pt(14) - core_.pt(16) - core_.pt(14));
        const int tw = std::min(ui.text_w(br, title_pt), cap);
        ui.text(x, by, bh, "/", title_pt, c.faint);
        const int bx = x + core_.pt(14);
        const int x1 = bx + core_.pt(16) + tw + core_.pt(6);
        if (hovered(kHBranch)) ui.rect(bx + core_.pt(16), by + bh - core_.pt(5), tw, std::max(1, core_.pt(1)), c.muted);
        ui.icon(UiIcon::kBranch, bx, by + (bh - core_.pt(13)) / 2, core_.pt(13), c.purple);
        ui.text(bx + core_.pt(16), by, bh, br, title_pt, c.muted, false, cap);
        spot(bx, by, x1, by + bh, kHBranch, 0, "Switch branch\xE2\x80\xA6");
        x = x1 + core_.pt(8);
    }
    const int left_end = x;

    // From the right: settings, the layout's switches, the search field.
    int r = w - core_.pt(10);
    auto button = [&](UiIcon icon, Hit hit, const float* ink, bool lit, bool enabled, const std::string& tip, int size = 16) {
        const int bw = core_.pt(28);
        r -= bw;
        if (lit) ui.rect(r, by, bw, bh, c.wash, core_.pt(6));
        else if (hovered(hit) && enabled) ui.rect(r, by, bw, bh, c.hover, core_.pt(6));
        const float dim[4] = {ink[0], ink[1], ink[2], 0.35f};
        ui.icon(icon, r + (bw - core_.pt(static_cast<float>(size))) / 2, by + (bh - core_.pt(static_cast<float>(size))) / 2, core_.pt(static_cast<float>(size)), enabled ? ink : dim);
        if (enabled) spot(r, by, r + bw, by + bh, hit, 0, tip);
        r -= core_.pt(2);
    };
    button(UiIcon::kGear, kHSettings, c.muted, false, true, "Settings  " + core_.command_keys_shown("Settings"));
    button(UiIcon::kPanelBottom, kHBottom, c.muted, core_.dock_pane() != nullptr, true, "Show or hide the bottom panel  " + core_.command_keys_shown("Show or hide the terminal"));
    button(UiIcon::kSidebar, kHPanel, c.muted, core_.panel_px() > 0, true, "Show or hide the side panel  " + core_.command_keys_shown("Show or hide the side panel"));
    button(UiIcon::kMonitor, kHNewWindow, c.muted, false, core_.front_doc() != nullptr, "Move the tab to a new window (or drag it out of the window)");
    // The plugins' buttons (blit.toolbar): an icon of blit's, or a glyph, or words; lit, or not to be clicked, as they say.
    {
        const std::vector<ScriptButton> own = core_.script_buttons();
        if (!own.empty()) r -= core_.pt(8);
        for (size_t i = own.size(); i-- > 0;) {
            const ScriptButton& sb = own[i];
            const int icon = ui_icon_named(sb.icon);
            const std::string words = icon >= 0 ? sb.text : (sb.icon.empty() ? sb.text : sb.icon + (sb.text.empty() ? "" : " " + sb.text));
            const int tw = words.empty() ? 0 : ui.text_w(words, small_pt + 0.5f);
            const int bw = (icon >= 0 ? core_.pt(28) : core_.pt(12)) + (tw ? tw + (icon >= 0 ? core_.pt(2) : 0) : 0);
            if (r - bw < left_end + core_.pt(200)) break;  // (no room: the ones at the left go first)
            r -= bw;
            const float* ink = sb.ink == kInkAccent ? c.accent : sb.ink == kInkDiagnostic ? c.red : sb.ink == kInkDiagnostic + 1 ? c.amber : sb.ink == kInkAdded ? c.green : sb.ink == kInkDiagnostic + 2 ? c.blue : c.muted;
            const float dim[4] = {ink[0], ink[1], ink[2], 0.35f};
            if (sb.lit) ui.rect(r, by, bw, bh, c.wash, core_.pt(6));
            else if (hovered(kHScriptButton, static_cast<int>(i)) && sb.enabled) ui.rect(r, by, bw, bh, c.hover, core_.pt(6));
            int tx = r + core_.pt(6);
            if (icon >= 0) {
                ui.icon(static_cast<UiIcon>(icon), r + core_.pt(6), by + (bh - core_.pt(16)) / 2, core_.pt(16), sb.enabled ? (sb.lit ? c.accent : ink) : dim);
                tx = r + core_.pt(26);
            }
            if (tw) ui.text(tx, by, bh, words, small_pt + 0.5f, sb.enabled ? (sb.lit ? c.text : c.muted) : dim, sb.lit);
            if (sb.enabled) spot(r, by, r + bw, by + bh, kHScriptButton, static_cast<int>(i), sb.tip);
            r -= core_.pt(2);
        }
    }
    r -= core_.pt(8);
    // (Its keys as they work where the keyboard is: in a terminal Cmd+K
    // clears it, as a Mac's terminals do, and Cmd+Shift+K is the search's.)
    // (Elsewhere, the first of its keys that works here: in Normal mode
    // Ctrl+K is Vim's off a Mac, so Ctrl+Shift+K is shown.)
    const std::string search_keys =
        core_.front_doc() && core_.front_doc()->term && !core_.panel_keys() ? core_.command_keys_shown("Search everywhere", 1) : core_.command_keys_now("Search everywhere");
    if (search_w == 0) {
        button(UiIcon::kSearch, kHSearch, c.muted, false, true, "Search everywhere  " + search_keys, 15);
        r -= core_.pt(12);
    } else {
        const int fw = search_w;
        r -= fw;
        const bool hot = hovered(kHSearch);
        ui.frame(r, by, fw, bh, hot ? c.faint : c.line, c.field, core_.pt(7), std::max(1, core_.pt(1)));
        ui.icon(UiIcon::kSearch, r + core_.pt(9), by + (bh - core_.pt(13)) / 2, core_.pt(13), c.muted);
        const std::string& keys = search_keys;
        const int kw = keys.empty() ? 0 : ui.text_w(keys, small_pt);
        // (Too narrow for its words whole: "Search", never cut mid-word.)
        const int room = fw - core_.pt(36) - kw;
        ui.text(r + core_.pt(28), by, bh, ui.text_w("Search everywhere", title_pt) <= room ? "Search everywhere" : "Search", title_pt, c.muted, false, room);
        if (!keys.empty()) ui.text_end(r + fw - core_.pt(9), by, bh, keys, small_pt, c.muted);
        spot(r, by, r + fw, by + bh, kHSearch, 0, {});
        r -= core_.pt(14);
    }
    // Run, debug, flash, stop.
    button(UiIcon::kStop, kHStop, c.red, false, running || debugging, debugging ? "Stop debugging" : "Stop the build  " + core_.command_keys_shown("Stop the build"), 14);
    // (Flash, or Program, only for a board the project has: no gap for one it has not.)
    if (flash_button) button(UiIcon::kBolt, kHFlash, c.amber, false, true, tk == kFpga ? "Program the FPGA" : "Flash the board  " + core_.command_keys_shown("Flash the board"));
    button(UiIcon::kBug, kHDebug, c.green, debugging, true, "Debug  " + core_.command_keys_shown("Start or continue debugging"));
    button(UiIcon::kPlay, kHRun, c.green, false, true, "Run  " + core_.command_keys_shown("Run the chosen task"), 15);
    button(UiIcon::kHammer, kHBuild, c.blue, running, true, "Build", 16);
    r -= core_.pt(6);
    // The run chooser: the task, then the target, as one field in two halves.
    {
        const std::string chosen = core_.build_chosen();
        std::string task = chosen.empty() ? std::string("No task") : chosen.substr(chosen.find('\t') + 1);
        const std::string system = chosen.empty() ? std::string() : chosen.substr(0, chosen.find('\t'));
        const std::string tname = s.target < s.targets.size() ? s.targets[s.target].name : std::string("My Mac");
        const int tw1 = std::min(ui.text_w(task, title_pt), core_.pt(150)), tw2 = std::min(ui.text_w(tname, title_pt), core_.pt(130));
        const int half1 = core_.pt(10) + core_.pt(14) + core_.pt(7) + tw1 + core_.pt(6) + core_.pt(9) + core_.pt(8), half2 = core_.pt(10) + core_.pt(14) + core_.pt(7) + tw2 + core_.pt(6) + core_.pt(9) + core_.pt(8);
        const int x0 = r - half1 - half2;
        if (x0 > left_end + core_.pt(10)) {
            r = x0;
            const int mid = x0 + half1;
            ui.frame(x0, by, half1 + half2, bh, c.line, c.field, core_.pt(7), std::max(1, core_.pt(1)));
            if (hovered(kHTask) || s.menu == 1) ui.rect(x0 + core_.pt(1), by + core_.pt(1), half1 - core_.pt(1), bh - core_.pt(2), c.hover, core_.pt(6));
            if (hovered(kHTarget) || s.menu == 2) ui.rect(mid, by + core_.pt(1), half2 - core_.pt(1), bh - core_.pt(2), c.hover, core_.pt(6));
            ui.rect(mid, by + core_.pt(6), std::max(1, core_.pt(1)), bh - core_.pt(12), c.line);
            UiIcon ticon = UiIcon::kHammer;
            if (system == "Run" || task.find("Test") != std::string::npos) ticon = task.find("Test") != std::string::npos ? UiIcon::kFlask : UiIcon::kPlay;
            ui.icon(ticon, x0 + core_.pt(10), by + (bh - core_.pt(14)) / 2, core_.pt(14), c.muted);
            ui.text(x0 + core_.pt(31), by, bh, task, title_pt, c.text, false, core_.pt(150));
            ui.icon(UiIcon::kChevronDown, x0 + core_.pt(31) + tw1 + core_.pt(6), by + (bh - core_.pt(9)) / 2, core_.pt(9), c.muted);
            ui.icon(target_icon(tk), mid + core_.pt(10), by + (bh - core_.pt(14)) / 2, core_.pt(14), target_ink(c, tk));
            ui.text(mid + core_.pt(31), by, bh, tname, title_pt, c.text, false, core_.pt(130));
            ui.icon(UiIcon::kChevronDown, mid + core_.pt(31) + tw2 + core_.pt(6), by + (bh - core_.pt(9)) / 2, core_.pt(9), c.muted);
            spot(x0, by, mid, by + bh, kHTask, 0, system.empty() ? std::string("The task Run runs") : "The " + system + " task Run runs");
            spot(mid, by, mid + half2, by + bh, kHTarget, 0, "What it runs on");
            r -= core_.pt(10);
        }
    }
    // The activity field, between: the last run, as Xcode's.
    {
        const int aw = std::min(core_.pt(420), r - left_end - core_.pt(20));
        if (aw > core_.pt(160)) {
            const int ax = left_end + (r - left_end - aw) / 2;
            ui.frame(ax, by, aw, bh, c.line, c.field, core_.pt(7), std::max(1, core_.pt(1)));
            std::string label = core_.build_activity();
            const bool busy_now = running;
            for (const char* lead : {"\xE2\x96\xB6 ", "\xE2\x96\xA0 "})
                if (label.starts_with(lead)) label.erase(0, std::strlen(lead));
            std::string what, how;
            const size_t dot = label.find(" \xC2\xB7 ");
            if (busy_now) what = "Running", how = label;
            else if (dot != std::string::npos) what = label.substr(0, dot), how = label.substr(dot + 4);
            else what = label.empty() ? std::string("Ready") : label, how = label.empty() ? std::string() : "Ready";
            bool failed_run = false;
            if (const std::string failed = core_.lab_failed_note(); !busy_now && !failed.empty()) what = (what.empty() || what == "Ready" ? std::string("Build") : what) + " failed", how = failed, failed_run = true;  // (Problems has come forward: a click there too)
            const bool bad = how.find("error") != std::string::npos || how.find("failed") != std::string::npos || failed_run;
            const bool warn = !bad && how.find("warning") != std::string::npos;
            // Its lamp, a small square: dark while idle, the signal colour while
            // something runs, red when it failed, amber with warnings.
            const float* ink = busy_now ? c.accent : bad ? c.red : warn ? c.amber : core_.lab_built_ok() ? c.green : c.faint;
            int tx = ax + core_.pt(10);
            ui.rect(tx, by + (bh - core_.pt(8)) / 2, core_.pt(8), core_.pt(8), ink);
            tx += core_.pt(18);
            const int ww = ui.text(tx, by, bh, what, small_pt + 0.5f, c.text, true, aw / 2);
            if (!how.empty()) ui.text(tx + ww + core_.pt(8), by, bh, how, small_pt + 0.5f, c.muted, false, ax + aw - core_.pt(10) - (tx + ww + core_.pt(8)));
            spot(ax, by, ax + aw, by + bh, kHActivity, 0, failed_run ? "Show the problems" : "Show the Build window");
            // While it runs, a thin bar along the field's foot.
            if (busy_now) {
                const double t = static_cast<double>(now_ns() % 1'600'000'000ull) / 1.6e9;
                const int bw = aw / 4, bx = ax + static_cast<int>((aw - bw) * (0.5 - 0.5 * std::cos(t * 6.283185307)));
                ui.rect(bx, by + bh - core_.pt(2), bw, core_.pt(2), c.accent, core_.pt(1));
                core_.redraw();
            }
        }
    }

    // ------------------------------------------------ the strips
    auto strip = [&](int x0, int width, bool right_side) {
        ui.rect(x0, tb, width, bottom - tb, c.chrome);
        ui.rect(right_side ? x0 : x0 + width - 1, tb, 1, bottom - tb, c.line);
        const int bw = width - core_.pt(8), gap = core_.pt(2);
        // The buttons a strip has; when the window is too short for all of
        // them, they are made shorter, and then their names go (icons alone),
        // so that none is below the status bar (what still does not fit, on
        // the left, under a "More" button at the foot).
        const int count = right_side ? static_cast<int>(std::size(kRight) + core_.script_panel_count(true)) : static_cast<int>(std::size(kLeftTop) + std::size(kLeftFoot) + core_.script_panel_count(false));
        const int room = (bottom - tb - core_.pt(12) - (right_side ? 0 : core_.pt(16))) / std::max(1, count) - gap;  // (the left: room for the rule above its foot)
        const int bhh = std::clamp(room, core_.pt(26), core_.pt(46));
        const bool named = bhh >= core_.pt(40);
        auto tool_button = [&](Tool t, int y) {
            const ToolDef& d = kToolDefs[t];
            bool lit = false;
            if (d.panel_tab >= 0) lit = core_.panel_px() > 0 && static_cast<int>(core_.panel_tab()) == d.panel_tab;
            else if (t == kTTerminal || t == kTSerial || t == kTConsole) lit = core_.dock_tool() == dock_code(t) || (t == kTSerial && core_.serial_dock_on());
            else if (t == kTInspector) lit = core_.lab_inspector_on();
            else if (t == kTOutline) lit = core_.right_tool() == kRightOutline;
            else if (t == kTHistory) lit = core_.right_tool() == kRightHistory;
            else if (t == kTMessages) lit = core_.right_tool() == kRightMessages;
            const int bx = x0 + (width - bw) / 2;
            // The tool on show: a rule in the accent along the strip's outer
            // edge and the accent faint behind it, its icon in the accent.
            if (lit) {
                ui.rect(bx, y, bw, bhh, c.wash, static_cast<float>(core_.pt(3)));
                ui.rect(right_side ? x0 + width - core_.pt(3) : x0, y + core_.pt(4), core_.pt(3), bhh - core_.pt(8), c.accent);
            } else if (hovered(kHStrip, t)) {
                ui.rect(bx, y, bw, bhh, c.hover, static_cast<float>(core_.pt(3)));
            }
            const int is = core_.pt(18);
            ui.icon(d.icon, bx + (bw - is) / 2, named ? y + core_.pt(6) : y + (bhh - is) / 2, is, lit ? c.accent : c.muted);
            if (named) ui.text_mid(bx + bw / 2, y + core_.pt(27), core_.pt(14), d.name, 9.5f, lit ? c.text : c.muted, lit);
            // A badge: how many problems, files changed; a dot while a build runs.
            std::string badge;
            const float* bink = c.muted;
            if (t == kTProblems) {
                // (The build's and the language servers', one both found, in the
                // same file on the same line as serious, counted once, as the
                // status bar counts them: worked out again as either changes.)
                const auto [errors, warnings] = core_.problem_counts();
                if (errors) badge = std::to_string(errors), bink = c.red;
                else if (warnings) badge = std::to_string(warnings), bink = c.amber;
            } else if (t == kTGit) {
                if (const GitSummary g = core_.git_summary(); g.repo && g.changed) badge = std::to_string(g.changed);
            } else if (t == kTBuild && running) {
                badge = " ";
            } else if (t == kTDebug && debugging) {
                badge = " ", bink = c.green;
            }
            if (!badge.empty()) {
                const int bw2 = std::max(core_.pt(14), ui.text_w(badge, 8.5f, true) + core_.pt(8)), bh2 = core_.pt(14);
                const int bx2 = bx + bw / 2 + core_.pt(3), by2 = y + core_.pt(2);
                ui.rect(bx2 - core_.pt(1), by2 - core_.pt(1), bw2 + core_.pt(2), bh2 + core_.pt(2), c.chrome, core_.pt(8));
                ui.rect(bx2, by2, badge == " " ? bh2 : bw2, bh2, bink, core_.pt(7));
                if (badge != " ") ui.text_mid(bx2 + bw2 / 2, by2, bh2, badge, 8.5f, c.on_accent, true);
            }
            spot(bx, y, bx + bw, y + bhh, kHStrip, t, d.name);
        };
        const int space = bottom - tb - core_.pt(12);
        // A plugin's panel's button: its icon (blit's, by name, or a glyph), its title, its badge.
        auto script_button = [&](const std::string& id, int arg, int y) {
            const bool lit = core_.script_panel_shown(id);
            const int bx = x0 + (width - bw) / 2;
            if (lit) {
                ui.rect(bx, y, bw, bhh, c.wash, static_cast<float>(core_.pt(3)));
                ui.rect(right_side ? x0 + width - core_.pt(3) : x0, y + core_.pt(4), core_.pt(3), bhh - core_.pt(8), c.accent);
            } else if (hovered(kHScriptStrip, arg)) {
                ui.rect(bx, y, bw, bhh, c.hover, static_cast<float>(core_.pt(3)));
            }
            const int is = core_.pt(18);
            const std::string icon = core_.script_panel_icon(id), title = core_.script_panel_title(id);
            const int iy = named ? y + core_.pt(6) : y + (bhh - is) / 2;
            if (const int ic = ui_icon_named(icon); ic >= 0) ui.icon(static_cast<UiIcon>(ic), bx + (bw - is) / 2, iy, is, lit ? c.accent : c.muted);
            else ui.text_mid(bx + bw / 2, iy - core_.pt(2), is + core_.pt(2), icon.empty() ? title.substr(0, 1) : icon, 14, lit ? c.accent : c.muted, true);
            if (named) ui.text_mid(bx + bw / 2, y + core_.pt(27), core_.pt(14), title, 9.5f, lit ? c.text : c.muted, lit);
            u32 bink = kInkAccent;
            if (const std::string badge = core_.script_panel_badge(id, &bink); !badge.empty()) {
                const float* bi = bink == kInkDiagnostic ? c.red : bink == kInkDiagnostic + 1 ? c.amber : bink == kInkAdded ? c.green : bink == kInkMuted ? c.muted : c.accent;
                const int bw2 = std::max(core_.pt(14), ui.text_w(badge, 8.5f, true) + core_.pt(8)), bh2 = core_.pt(14);
                const int bx2 = bx + bw / 2 + core_.pt(3), by2 = y + core_.pt(2);
                ui.rect(bx2 - core_.pt(1), by2 - core_.pt(1), bw2 + core_.pt(2), bh2 + core_.pt(2), c.chrome, core_.pt(8));
                ui.rect(bx2, by2, bw2, bh2, bi, core_.pt(7));
                ui.text_mid(bx2 + bw2 / 2, by2, bh2, badge, 8.5f, c.on_accent, true);
            }
            spot(bx, y, bx + bw, y + bhh, kHScriptStrip, arg, title);
        };
        if (!right_side) {
            s.strip_more.clear();
            std::vector<Tool> top(std::begin(kLeftTop), std::end(kLeftTop)), foot;
            for (Tool t : kLeftFoot)
                if (t != kTSerial || core_.lab_allows("Open the board's serial monitor")) foot.push_back(t);  // (a board's monitor only with a board)
            const int plugin_panels = static_cast<int>(core_.script_panel_count(false));
            const int n = static_cast<int>(top.size() + foot.size()) + plugin_panels;
            std::vector<Tool> more;
            if (n * (bhh + gap) + core_.pt(16) > space) {
                // (Those that fit, less one for "More", which has the rest, and the plugins' buttons.)
                const size_t fit = static_cast<size_t>(std::max(1, space / (bhh + gap) - 1 - plugin_panels));
                for (Tool t : top) more.push_back(t);
                for (Tool t : foot) more.push_back(t);
                top.assign(more.begin(), more.begin() + static_cast<std::ptrdiff_t>(std::min(fit, more.size())));
                more.erase(more.begin(), more.begin() + static_cast<std::ptrdiff_t>(top.size()));
                foot.clear();
            }
            int y = tb + core_.pt(6);
            for (Tool t : top) tool_button(t, y), y += bhh + gap;
            for (u32 i = 0, scripts = core_.script_panel_count(false); i < scripts; ++i) script_button(core_.script_panel_id(false, i), static_cast<int>(i), y), y += bhh + gap;
            if (!more.empty()) {
                const int bx = x0 + (width - bw) / 2;
                bool lit = false;
                for (Tool t : more)
                    if (const ToolDef& d = kToolDefs[t]; d.panel_tab >= 0 && core_.panel_px() > 0 && static_cast<int>(core_.panel_tab()) == d.panel_tab) lit = true;
                if (hovered(kHStripMore) || s.menu == 4) ui.rect(bx, y, bw, bhh, c.hover, static_cast<float>(core_.pt(3)));
                ui.icon(UiIcon::kMore, bx + (bw - core_.pt(18)) / 2, y + (bhh - core_.pt(18)) / 2, core_.pt(18), lit ? c.accent : c.muted);
                std::string names;
                for (Tool t : more) names += (names.empty() ? "" : ", ") + std::string(kToolDefs[t].name);
                spot(bx, y, bx + bw, y + bhh, kHStripMore, 0, "More: " + names);
                s.strip_more.assign(more.begin(), more.end());
                y += bhh + gap;
            }
            const int top_end = y;
            y = bottom - core_.pt(6) - static_cast<int>(foot.size()) * (bhh + gap);
            if (!foot.empty() && y > top_end + core_.pt(10)) {
                ui.rect(x0 + core_.pt(14), y - core_.pt(6), width - core_.pt(28), std::max(1, core_.pt(1)), c.line);
                for (Tool t : foot) tool_button(t, y), y += bhh + gap;
            }
        } else {
            int y = tb + core_.pt(6);
            for (Tool t : kRight)
                if (y + bhh <= bottom) tool_button(t, y), y += bhh + gap;
            for (u32 i = 0, n = core_.script_panel_count(true); i < n; ++i)
                if (y + bhh <= bottom) script_button(core_.script_panel_id(true, i), kRightPanels + static_cast<int>(i), y), y += bhh + gap;
        }
    };
    strip(0, sw, false);
    strip(w - rw, rw, true);

    // ------------------------------------------------ the side panel's header
    if (const int pw = core_.panel_px(); pw > 0) {
        const int hx = core_.panel_x0(), hy = tb, hh = core_.head_px();
        ui.over_popups();
        ui.rect(hx, hy, pw, hh, c.chrome);
        ui.rect(hx + pw - std::max(1, core_.look().hair), hy, std::max(1, core_.look().hair), hh, c.line);  // (the panel's edge, as under it)
        const u32 tab = core_.panel_tab();
        const bool own = tab == std::size(kPanelTitles);  // (a plugin's tab: kTabScript)
        const std::string head = own ? core_.script_panel_title(core_.panel_script_id()) : kPanelTitles[tab < std::size(kPanelTitles) ? tab : 0];
        ui.text(hx + core_.pt(12), hy, hh, head, 12.5f, c.text, true, pw - core_.pt(110));
        int ax = hx + pw - core_.pt(8);
        auto act = [&](UiIcon icon, Hit hit, const std::string& tip) {
            const int b = core_.pt(22);
            ax -= b;
            const int ay = hy + (hh - b) / 2;
            if (hovered(hit)) ui.rect(ax, ay, b, b, c.hover, core_.pt(5));
            ui.icon(icon, ax + (b - core_.pt(14)) / 2, ay + (b - core_.pt(14)) / 2, core_.pt(14), c.muted);
            spot(ax, ay, ax + b, ay + b, hit, 0, tip);
            ax -= core_.pt(2);
        };
        act(UiIcon::kMinus, kHHeadHide, "Hide  " + core_.command_keys_shown("Show or hide the side panel"));
        if (own) {  // (a plugin's own buttons, in place of Refresh)
            std::vector<std::pair<std::string, std::string>> acts;
            core_.script_panel_actions(core_.panel_script_id(), &acts);
            for (size_t i = 0; i < acts.size(); ++i) {
                const int b = core_.pt(22);
                ax -= b;
                const int ay = hy + (hh - b) / 2;
                if (hovered(kHScriptAct, static_cast<int>(i))) ui.rect(ax, ay, b, b, c.hover, core_.pt(5));
                if (const int ic = ui_icon_named(acts[i].first); ic >= 0) ui.icon(static_cast<UiIcon>(ic), ax + (b - core_.pt(14)) / 2, ay + (b - core_.pt(14)) / 2, core_.pt(14), c.muted);
                else ui.text_mid(ax + b / 2, ay, b, acts[i].first.empty() ? std::string("?") : acts[i].first, 11.5f, c.muted);
                spot(ax, ay, ax + b, ay + b, kHScriptAct, static_cast<int>(i), acts[i].second);
                ax -= core_.pt(2);
            }
        } else {
            act(UiIcon::kRefresh, kHHeadRefresh, "Refresh");
        }
        if (tab == 0) act(UiIcon::kPlus, kHHeadNew, "New file");
        ui.rect(hx, hy + hh - 1, pw - 1, 1, c.line);
    }

    // ------------------------------------------------ the bottom panel's actions (the terminals' split)
    if (int dx0 = 0, dy0 = 0, dx1 = 0, tabs = core_.tabs_px(); tabs && core_.dock_edges(&dx0, &dy0, &dx1)) {
        ui.over_popups();
        const int b = core_.pt(22), ay = dy0 + (tabs - b) / 2;
        int ax = dx1 - core_.pt(8) - b;
        auto act = [&](UiIcon icon, Hit hit, const std::string& tip) {
            ui.rect(ax - core_.pt(4), dy0 + core_.pt(2), b + core_.pt(6), tabs - core_.pt(4), c.chrome);
            if (hovered(hit)) ui.rect(ax, ay, b, b, c.hover, core_.pt(5));
            ui.icon(icon, ax + (b - core_.pt(14)) / 2, ay + (b - core_.pt(14)) / 2, core_.pt(14), c.muted);
            spot(ax, ay, ax + b, ay + b, hit, 0, tip);
            ax -= b + core_.pt(2);
        };
        act(UiIcon::kChevronDown, kHDockHide, "Hide  " + core_.command_keys_shown("Show or hide the terminal"));
        act(UiIcon::kPlus, kHDockNew, "New terminal  " + core_.command_keys_shown("New terminal"));
        ui.rect(dx0, dy0, dx1 - dx0, 1, c.line);
    }
    ui.unclip();
}

// The chooser and the tooltip: over everything else, so laid out last.
void StudioFeature::studio_end_layout(int w, int h, FrameDesc& fd) {
    if (!core_.studio_on() || !studio_ || !studio_->ui.ok()) return;
    Studio& s = *studio_;
    UiPaint& ui = s.ui;
    const UiChrome& c = s.ink;
    if (s.menu && !s.rows.empty() && fd.popup_count < std::size(fd.popups)) {
        const float title_pt = 13, small_pt = 11.5f;
        const int rh = core_.pt(30), hh = core_.pt(24), pad = core_.pt(6);
        int mw = core_.pt(260);
        for (const Studio::Row& r : s.rows) mw = std::max(mw, core_.pt(44) + ui.text_w(r.title, title_pt) + core_.pt(16) + ui.text_w(r.detail, small_pt) + core_.pt(16));
        mw = std::min(mw, w - core_.pt(20));
        const bool foot = s.menu != 4;  // (the strip's "More" has none)
        int mh = pad * 2 + (foot ? core_.pt(36) : 0);
        for (const Studio::Row& r : s.rows) mh += r.heading ? hh : rh;
        const int mx = std::clamp(s.ax, core_.pt(6), w - mw - core_.pt(6)), my = s.ay;
        static constexpr u32 kNone = 0;
        Popup& q = fd.popups[fd.popup_count++];
        q = Popup{};
        q.x = mx, q.y = my, q.w = mw, q.h = std::min(mh, h - my - core_.pt(6));
        q.cols = q.rows = 1;
        q.cells = &kNone;
        q.pad_x = q.w;
        q.border_px = static_cast<float>(std::max(1, core_.pt(1)));
        copy4(s.shadow_bg, c.chrome);
        q.bg = s.shadow_bg;
        q.radius = static_cast<float>(core_.pt(3));
        q.shadow = static_cast<float>(core_.pt(6));
        q.shadow_dy = q.shadow * 0.3f;
        ui.over_popups();
        ui.clip(mx, my, mx + mw, my + q.h);
        // (Anything else the click lands on closes it: under the menu's
        // rows, which are looked for first, as the last laid out are.)
        s.spots.push_back({0, 0, w, h, kHMenuBack, 0, {}});
        int y = my + pad;
        for (size_t i = 0; i < s.rows.size(); ++i) {
            const Studio::Row& r = s.rows[i];
            if (r.heading) {
                ui.text(mx + core_.pt(14), y + core_.pt(2), hh, r.title, 10.5f, c.muted, true);
                y += hh;
                continue;
            }
            const bool lit = static_cast<int>(i) == s.sel;
            if (lit) ui.rect(mx + pad, y, mw - 2 * pad, rh, c.sel, core_.pt(3));
            ui.icon(r.icon, mx + core_.pt(16), y + (rh - core_.pt(15)) / 2, core_.pt(15), r.current ? c.accent : c.muted);
            const int tw = ui.text(mx + core_.pt(42), y, rh, r.title, title_pt, c.text, r.current, mw - core_.pt(60));
            if (!r.detail.empty()) ui.text(mx + core_.pt(42) + tw + core_.pt(10), y, rh, r.detail, small_pt, c.muted, false, mw - core_.pt(70) - tw - core_.pt(16));
            if (r.current) ui.icon(UiIcon::kCheck, mx + mw - core_.pt(30), y + (rh - core_.pt(13)) / 2, core_.pt(13), c.accent);
            s.spots.push_back({mx, y, mx + mw, y + rh, kHMenuRow, static_cast<int>(i), {}});
            y += rh;
        }
        if (foot) {
            ui.rect(mx + pad, y + core_.pt(4), mw - 2 * pad, std::max(1, core_.pt(1)), c.line);
            const bool foot_hot = s.hover == kHMenuFoot;
            if (foot_hot) ui.rect(mx + pad, y + core_.pt(8), mw - 2 * pad, core_.pt(26), c.hover, core_.pt(6));
            ui.icon(UiIcon::kGear, mx + core_.pt(16), y + core_.pt(8) + (core_.pt(26) - core_.pt(14)) / 2, core_.pt(14), c.muted);
            ui.text(mx + core_.pt(42), y + core_.pt(8), core_.pt(26), s.menu == 1 ? "Edit the run configurations\xE2\x80\xA6" : "Look for targets again", 12.5f, c.text);
            s.spots.push_back({mx, y + core_.pt(8), mx + mw, y + core_.pt(34), kHMenuFoot, 0, {}});
        }
        ui.unclip();
    }
    // A tooltip under what the mouse is over, in the toolbar and the strips.
    if (!s.menu && !s.tip_off && s.hover != kHNone && s.hover != kHMenuBack && core_.mouse_in_window() && fd.popup_count < std::size(fd.popups)) {
        const Studio::Spot* at = nullptr;
        for (const Studio::Spot& sp : s.spots)
            if (sp.hit == s.hover && sp.arg == std::max(0, s.hover_arg) && !sp.tip.empty()) at = &sp;
        const bool strip_tool = at && at->hit == kHStrip;
        if (at && !strip_tool) {
            std::string tip = at->tip;
            while (!tip.empty() && tip.back() == ' ') tip.pop_back();
            const size_t two = tip.find("  ");
            const std::string words = tip.substr(0, two), keys = two == std::string::npos ? std::string() : tip.substr(two + 2);
            const int tw = ui.text_w(words, 12) + (keys.empty() ? 0 : core_.pt(10) + ui.text_w(keys, 12));
            const int bw = tw + core_.pt(20), bh = core_.pt(26);
            const int bx = std::clamp((at->x0 + at->x1) / 2 - bw / 2, core_.pt(4), w - bw - core_.pt(4)), by = at->y1 + core_.pt(6);
            static constexpr u32 kNone = 0;
            Popup& q = fd.popups[fd.popup_count++];
            q = Popup{};
            q.x = bx, q.y = by, q.w = bw, q.h = bh;
            q.cols = q.rows = 1;
            q.cells = &kNone;
            q.pad_x = q.w;
            q.border_px = static_cast<float>(std::max(1, core_.pt(1)));
            q.radius = static_cast<float>(core_.pt(3));
            q.shadow = static_cast<float>(core_.pt(4));
            q.shadow_dy = static_cast<float>(core_.pt(2));
            ui.over_popups();
            const int ww = ui.text(bx + core_.pt(10), by, bh, words, 12, c.text);
            if (!keys.empty()) ui.text(bx + core_.pt(10) + ww + core_.pt(10), by, bh, keys, 12, c.muted);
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
        const std::string chosen = core_.build_chosen();
        std::string system;
        for (const BuildTask& t : core_.build_tasks()) {
            const std::string heading = t.config ? std::string("Run configurations") : t.system;
            if (heading != system) s.rows.push_back({UiIcon::kDot, system = heading, "", "", true});
            const std::string key = t.system + "\t" + t.name;
            UiIcon icon = t.config ? UiIcon::kPlay : UiIcon::kHammer;
            if (t.name.find("Test") != std::string::npos || t.name.find("test") != std::string::npos) icon = UiIcon::kFlask;
            else if (t.name.find("Clean") != std::string::npos) icon = UiIcon::kClose;
            else if (t.name.find("onfigure") != std::string::npos) icon = UiIcon::kGear;
            std::string detail = t.config ? t.program.substr(t.program.find_last_of('/') + 1) : t.cmd;
            if (detail.size() > 48) detail = detail.substr(0, 47) + "\xE2\x80\xA6";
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
        if (sp.hit == (which == 1 ? kHTask : kHTarget)) s.ax = sp.x0, s.ay = sp.y1 + core_.pt(4);
    core_.redraw();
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
    core_.redraw();
    return true;
}

void StudioFeature::studio_choose(int i) {
    Studio& s = *studio_;
    if (i < 0 || static_cast<size_t>(i) >= s.rows.size() || s.rows[static_cast<size_t>(i)].heading) return;
    const Studio::Row r = s.rows[static_cast<size_t>(i)];
    const int which = s.menu;
    s.menu = 0;
    if (which == 1 && !r.key.empty()) core_.build_choose(r.key);
    if (which == 2 && !r.key.empty()) {
        s.target = static_cast<size_t>(std::stoul(r.key));
        core_.lab_select(s.target);  // (the Targets cards pick the same)
    }
    if (which == 3 && !r.key.empty()) core_.lab_run(r.key);
    if (which == 4 && !r.key.empty()) studio_tool(std::stoi(r.key));
    core_.redraw();
}

// A Targets card's menu: everything its kind of target can do.
void StudioFeature::studio_card_menu(size_t card, int x, int y) {
    if (!studio_) studio_ = std::make_shared<Studio>();
    Studio& s = *studio_;
    s.rows.clear();
    s.menu = 3;
    const std::vector<TargetChoice> all = core_.lab_choices();
    s.rows.push_back({UiIcon::kDot, card < all.size() ? all[card].name : std::string("Target"), "", "", true});
    for (const auto& [label, command] : core_.lab_menu(card)) {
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
        const std::string keys = core_.command_keys_shown(command);
        s.rows.push_back({icon, label, keys, command, false, false});
    }
    s.sel = 1;
    s.ax = x - core_.pt(260);
    s.ay = y + core_.pt(4);
    core_.redraw();
}

// A strip's button, or the row of its "More" menu: its tool shown, or
// hidden when it is on show.
void StudioFeature::studio_tool(int arg) {
    const Tool t = static_cast<Tool>(arg);
    const ToolDef& d = kToolDefs[t];
    if (d.panel_tab >= 0) {
        if (core_.panel_px() > 0 && static_cast<int>(core_.panel_tab()) == d.panel_tab) core_.panel_toggle();  // (its button again: the panel hides)
        else core_.panel_show_tab(static_cast<u32>(d.panel_tab));
    } else if (t == kTSerial && core_.serial_dock_on()) {
        core_.serial_dock_show(false);  // (its button again: the picker goes)
    } else if ((t == kTTerminal || t == kTSerial || t == kTConsole) && core_.dock_tool() == dock_code(t)) {
        core_.dock_hide();  // (its button again: the bottom panel goes)
    } else if (t == kTTerminal) {
        core_.dock_terminal();
    } else if (t == kTSerial) {
        core_.command_by_title("Open the board's serial monitor");
    } else if (t == kTConsole) {
        core_.debug_console(false);
    } else if (t == kTOutline) {
        core_.right_toggle(kRightOutline);
    } else if (t == kTHistory) {
        core_.right_toggle(kRightHistory);
    } else if (t == kTMessages) {
        core_.right_toggle(kRightMessages);
    } else if (t == kTInspector) {
        core_.lab_toggle_inspector();
    }
}

// ---------------------------------------------------------------- the mouse

bool StudioFeature::studio_mouse_motion(const SDL_MouseMotionEvent& m) {
    if (!studio_) return false;
    Studio& s = *studio_;
    const int px = static_cast<int>(m.x * core_.density()), py = static_cast<int>(m.y * core_.density());
    core_.lab_hover(px, py);  // (a Targets card's button, the Inspector's)
    core_.right_hover(px, py);  // (the Outline's, History's, Messages')
    core_.serial_dock_hover(px, py);
    Hit hit = kHNone;
    int arg = -1;
    for (auto it = s.spots.rbegin(); it != s.spots.rend(); ++it)  // (the last laid out is on top)
        if (px >= it->x0 && px < it->x1 && py >= it->y0 && py < it->y1) {
            if (it->hit == kHMenuBack) break;
            hit = it->hit, arg = it->arg;
            break;
        }
    const bool in_status = core_.status_px() && py >= win_h() - core_.status_px();
    if (in_status || in_status != s.in_status) s.in_status = in_status, core_.redraw();
    if (s.menu && hit == kHMenuRow && arg != s.sel) s.sel = arg, core_.redraw();
    if (hit != s.hover || arg != s.hover_arg) {
        s.hover = hit, s.hover_arg = arg;
        s.tip_off = false;
        core_.redraw();
    }
    return hit != kHNone || s.menu;
}

bool StudioFeature::studio_mouse_down(const SDL_MouseButtonEvent& b) {
    if (!core_.studio_on() || !studio_) return false;
    Studio& s = *studio_;
    const int px = static_cast<int>(b.x * core_.density()), py = static_cast<int>(b.y * core_.density());
    if (!s.menu && b.button == SDL_BUTTON_LEFT && core_.lab_mouse_down(px, py)) return true;  // the Inspector (apptargets.cpp)
    if (!s.menu && b.button == SDL_BUTTON_LEFT && core_.right_mouse_down(px, py, b.clicks)) return true;  // the Outline, History, Messages (appright.cpp)
    if (!s.menu && b.button == SDL_BUTTON_LEFT && core_.serial_dock_mouse_down(px, py, b.clicks)) return true;  // the serial picker (appserial.cpp)
    const Studio::Spot* at = nullptr;
    for (auto it = s.spots.rbegin(); it != s.spots.rend(); ++it)
        if (px >= it->x0 && px < it->x1 && py >= it->y0 && py < it->y1) {
            at = &*it;
            break;
        }
    // Over the toolbar and the strips, nothing else has the click.
    const bool frame = py < core_.toolbar_px() || px < core_.strip_px() || px >= win_w() - core_.rstrip_px() || (core_.panel_px() > 0 && px >= core_.panel_x0() && px < core_.panel_x0() + core_.panel_px() && py < core_.toolbar_px() + core_.head_px());
    if (!at) {
        if (s.menu) s.menu = 0, core_.redraw();
        return frame && py < win_h() - core_.status_px();
    }
    if (b.button != SDL_BUTTON_LEFT) return true;
    const Hit hit = at->hit;
    const int arg = at->arg;
    core_.redraw();
    s.tip_off = true;  // (what it opens, a dialog, a menu, is what the user looks at now)
    if (s.menu && hit != kHMenuRow && hit != kHMenuFoot) {
        const int was = s.menu;
        s.menu = 0;
        if ((hit == kHTask && was == 1) || (hit == kHTarget && was == 2) || (hit == kHStripMore && was == 4) || hit == kHMenuBack) return true;
    }
    switch (hit) {
        case kHProject: core_.find_box(kBoxFolder); break;
        case kHBranch: core_.command_by_title("Git: Switch branch\xE2\x80\xA6"); break;
        case kHActivity: core_.panel_show_tab(core_.lab_failed_note().empty() ? 5 : 1); break;
        case kHTask: studio_chooser(1); break;
        case kHTarget: studio_chooser(2); break;
        case kHBuild:
            if (!core_.build_run_named("Build")) core_.build_run(-1);
            break;
        case kHRun: core_.build_run(-1); break;
        case kHDebug: core_.command_by_title("Start or continue debugging"); break;
        case kHFlash: {
            const Target tk = s.target < s.targets.size() ? s.targets[s.target].kind : kHost;
            core_.command_by_title(tk == kFpga ? "Program the FPGA (SRAM)" : "Flash the board");
            break;
        }
        case kHStop:
            if (core_.debug_running()) core_.command_by_title("Stop debugging");
            else core_.build_stop();
            break;
        case kHSearch: core_.find_box(kBoxAll); break;
        case kHPanel: core_.panel_toggle(); break;
        case kHBottom: core_.command_by_title("Show or hide the terminal"); break;
        case kHSettings: core_.settings_open(); break;
        case kHCommands: core_.leader_toggle(); break;
        case kHNewWindow: core_.window_new(); break;
        case kHStrip: studio_tool(arg); break;
        case kHStripMore: {
            s.rows.clear();
            s.menu = 4;
            for (Tool t : s.strip_more) s.rows.push_back({kToolDefs[t].icon, kToolDefs[t].name, "", std::to_string(static_cast<int>(t)), false, false});
            s.sel = 0;
            s.ax = at->x1 + core_.pt(4);
            s.ay = std::max(core_.toolbar_px(), at->y1 - static_cast<int>(s.rows.size()) * core_.pt(30) - core_.pt(12));
            break;
        }
        case kHHeadNew: core_.command_by_title("New file in the project\xE2\x80\xA6") || (core_.panel_show_tab(0), core_.panel_focus(true), core_.panel_begin_input(1), true); break;
        case kHHeadRefresh:
            core_.panel_refresh();
            if (core_.panel_tab() == 2) core_.git_refresh();
            break;
        case kHHeadHide: core_.panel_toggle(); break;
        case kHScriptStrip: {
            const std::string id = arg >= kRightPanels ? core_.script_panel_id(true, static_cast<u32>(arg - kRightPanels)) : core_.script_panel_id(false, static_cast<u32>(arg));
            if (core_.script_panel_shown(id)) core_.script_panel_hide(id);  // (its button again: it hides)
            else core_.script_panel_show(id, false);
            break;
        }
        case kHScriptAct: core_.script_panel_act(core_.panel_script_id(), arg); break;
        case kHScriptButton: core_.script_toolbar_click(static_cast<u32>(arg)); break;
        case kHDockHide: core_.command_by_title("Show or hide the terminal"); break;
        case kHDockNew: core_.command_by_title("New terminal"); break;
        case kHMenuRow:
            studio_choose(arg);
            break;
        case kHMenuFoot:
            if (s.menu == 1) {
                s.menu = 0;
                core_.command_by_title("Edit the run configurations");
            } else {
                s.menu = 0;
                s.targets_root = "\x01";
                core_.lab_rescan();
            }
            break;
        default: break;
    }
    return true;
}


std::string StudioFeature::studio_dump() {
    if (!studio_) return "no studio";
    Studio& s = *studio_;
    std::string out = "task: " + core_.build_chosen() + " | target: " + (s.target < s.targets.size() ? s.targets[s.target].name : "-") + " | targets:";
    for (const FoundTarget& f : s.targets) out += " " + f.name;
    // (Where to click, in window coordinates as a script's click: takes:
    // the chooser's halves, and the open menu's rows.)
    auto mid = [&](const Studio::Spot& sp) {
        return std::to_string(std::lround((sp.x0 + sp.x1) / 2 / core_.density())) + "," + std::to_string(std::lround((sp.y0 + sp.y1) / 2 / core_.density()));
    };
    for (const Studio::Spot& sp : s.spots) {
        if (sp.hit == kHTask) out += " | task@" + mid(sp);
        if (sp.hit == kHTarget) out += " | target@" + mid(sp);
        if (sp.hit == kHCommands) out += " | commands@" + mid(sp);
    }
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

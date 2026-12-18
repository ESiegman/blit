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

#include "app.hpp"
#include "appplugins.hpp"
#include "appleader.hpp"
#include "appserial.hpp"
#include "appgit.hpp"
#include "appremote.hpp"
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
float ratio(const float* a, const float* b) {
    auto lum = [](const float* c) {
        auto lin = [](float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); };
        return 0.2126f * lin(c[0]) + 0.7152f * lin(c[1]) + 0.0722f * lin(c[2]);
    };
    const float x = lum(a), y = lum(b);
    return (std::max(x, y) + 0.05f) / (std::min(x, y) + 0.05f);
}

// A colour moved toward `toward` (the text's) by the least that makes it
// read at `want`:1 or better on each of the surfaces given.
void lift(float* c, const float* toward, std::initializer_list<const float*> on, float want) {
    auto worst = [&](const float* x) {
        float w = 21;
        for (const float* s : on) w = std::min(w, ratio(x, s));
        return w;
    };
    if (worst(c) >= want) return;
    float from[4];
    copy4(from, c);
    for (int step = 1; step <= 40; ++step) {
        mix(c, from, toward, static_cast<float>(step) / 40.0f);
        if (worst(c) >= want) return;
    }
}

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

struct App::Studio {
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
    Chrome ink{};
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

// ---------------------------------------------------------------- sizes

bool App::studio_on() const { return font_ && focus_mode_ == kFocusNone && cfg_.tab_bar && cfg_.toolbar; }
// (Times look.ui_scale: the interface bigger or smaller, the text as it is.)
int App::pt(float points) const { return static_cast<int>(std::lround(points * scale_ * cfg_.ui_scale)); }
int App::toolbar_px() const { return studio_on() && chrome_here() ? pt(40) : 0; }
int App::strip_px() const { return studio_on() && chrome_here() ? pt(52) : 0; }
int App::rstrip_px() const { return studio_on() && chrome_here() ? pt(52) : 0; }
int App::head_px() const {
    if (!font_) return 0;
    return std::max(pt(32), font_->cell_h() + look().pad_y);
}
int App::chrome_left() const { return strip_px() + panel_px(); }
int App::panel_x0() const { return strip_px(); }
int App::panel_y0() const {
    if (!studio_on()) return 0;
    return toolbar_px() + head_px() - font_->cell_h() - look().pad_y;
}

App::Chrome App::chrome() const {
    // Every colour of the frame is the theme's (the one the settings pick):
    // its surfaces stepped from its background and its popups', its accent
    // for what is lit (the tool, the tab, the button, the keys), its
    // selection for what is chosen, and its own hues for kinds of thing.
    Chrome c{};
    copy4(c.bg, theme_.bg);
    copy4(c.chrome, theme_.popup_bg);
    copy4(c.line, theme_.popup_border);
    copy4(c.text, theme_.fg);
    copy4(c.muted, theme_.palette[kInkMuted]);
    copy4(c.accent, theme_.palette[kInkAccent]);
    copy4(c.sel, theme_.sel);
    c.dark = theme_.bg[0] * 0.3f + theme_.bg[1] * 0.59f + theme_.bg[2] * 0.11f < 0.5f;
    mix(c.faint, c.chrome, c.muted, 0.55f);
    mix(c.hover, c.chrome, c.text, c.dark ? 0.07f : 0.06f);
    mix(c.active, c.chrome, c.text, c.dark ? 0.12f : 0.10f);
    mix(c.wash, c.chrome, c.accent, c.dark ? 0.16f : 0.14f);
    mix(c.toolbar, c.chrome, c.text, c.dark ? 0.045f : 0.035f);
    if (c.dark) mix(c.field, c.chrome, c.bg, 0.6f);
    else copy4(c.field, c.bg);
    // What is read reads (WCAG): the quieter text 4.5:1 on the frame's
    // surfaces and the text's, the faint (rules, icons at rest, what is
    // off) 3:1; a theme's own that already does is left as it is.
    lift(c.muted, c.text, {c.chrome, c.bg, c.toolbar, c.field}, 4.5f);
    lift(c.faint, c.text, {c.chrome, c.bg, c.toolbar}, 3.0f);
    // Words on the accent: the background or the text, whichever reads better there.
    copy4(c.on_accent, ratio(theme_.bg, c.accent) >= ratio(theme_.fg, c.accent) ? theme_.bg : theme_.fg);
    copy4(c.green, theme_.palette[kInkAdded]);
    copy4(c.red, theme_.palette[kInkDiagnostic]);
    copy4(c.amber, theme_.palette[kInkDiagnostic + 1]);
    lift(c.amber, c.text, {c.chrome, c.bg}, 3.0f);  // (a warning's lamp and words: amber on white is pale)
    lift(c.red, c.text, {c.chrome, c.bg}, 4.5f);    // (an error's words)
    copy4(c.blue, theme_.palette[kInkDiagnostic + 2]);
    copy4(c.purple, theme_.palette[kInkDiagnostic + 3]);
    {
        const Rgb k = cfg_.theme(dark()).syntax_color("keyword");
        const float kk[4] = {k.r, k.g, k.b, 1};
        copy4(c.key, kk);
    }
    // A shadow: the background, darker, as the theme says how dark.
    for (int i = 0; i < 3; ++i) c.shadow[i] = theme_.bg[i] * 0.25f;
    c.shadow[3] = theme_.shadow * (c.dark ? 0.8f : 0.6f);
    return c;
}

// For the tests: how well the frame's quieter colours read, the worst
// contrast of each on the frame's surfaces (muted, faint, amber, red).
std::string App::contrast_dump() const {
    const Chrome c = chrome();
    auto worst = [&](const float* x) {
        float w = 21;
        for (const float* s : {c.chrome, c.bg, c.toolbar}) w = std::min(w, ratio(x, s));
        char buf[16];
        std::snprintf(buf, sizeof buf, "%.2f", static_cast<double>(w));
        return std::string(buf);
    };
    return "muted " + worst(c.muted) + " faint " + worst(c.faint) + " amber " + worst(c.amber) + " red " + worst(c.red);
}

// ---------------------------------------------------------------- drawing

void App::studio_begin(int w, int h, FrameDesc& fd) {
    if (!studio_) studio_ = std::make_shared<Studio>();
    Studio& s = *studio_;
    if (!ui_ && font_) {
        s.ui.open(font_->path());
        ui_ = &s.ui;
    }
    s.ui.begin(gpu_.get(), &fd, scale_ * cfg_.ui_scale, w, h);
    s.spots.clear();
    s.ink = chrome();
}

void App::studio_end(int w, int h, FrameDesc& fd) {
    (void)w, (void)h;
    if (!studio_) return;
    ui_cells(fd);
    studio_->ui.end();
}

// A page of blit's own (Settings) in the UI face: its text view's cells,
// filled as the view fills them, in a popup over it, which ui_cells then
// draws in the UI face; the cursor's line lit as a chosen row is.
void App::ui_view_layout(FrameDesc& fd, const TextView& v) {
    if (!studio_on() || !studio_ || !v.buf || !v.grid.cols || !v.grid.rows || fd.popup_count >= std::size(fd.popups) || fd.view_count == 0) return;
    std::vector<u32>& cells = studio_->page[fd.view_count - 1];
    cells.assign(static_cast<size_t>(v.grid.cols) * v.grid.rows, 0);
    GridSpec g = v.grid;
    g.pict_rows = nullptr;
    g.has_sel = false;
    fill_grid(*v.buf, *font_, g, cells.data());
    const Editor& ed = pane_->doc->ed;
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
    p.bg = theme_.bg;
    p.ui = true;
    p.code_inks = 0;
    const Look lk = look();
    if (lk.pill > 0) p.pill = lk.pill;
}

// The chrome's popups in the UI face: each run of words in a row (one ink,
// one weight, single spaces inside it) drawn as a label at its first
// cell's column, and taken out of the cells, which keep their backgrounds,
// what is chosen and under the mouse. Columns stay where the grid has them,
// so lists and tables line up as they did. What is code stays in the code
// font: rows flagged so, the syntax inks, box drawing and geometric shapes,
// icons of the font's own, and anything that is not one character a cell.
void App::ui_cells(FrameDesc& fd) {
    Studio& s = *studio_;
    if (!s.ui.ok() || !font_ || !studio_on()) return;
    UiPaint& ui = s.ui;
    Font& font = *font_;
    const int cw = font.cell_w(), ch = font.cell_h();
    const float size = std::clamp(font.px() / std::max(scale_, 0.5f) * 0.94f, 10.0f, 16.0f);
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
void App::studio_layout(int w, int h, FrameDesc& fd) {
    (void)fd;
    if (!studio_on() || !studio_ || !studio_->ui.ok()) return;
    Studio& s = *studio_;
    UiPaint& ui = s.ui;
    const Chrome& c = s.ink;
    const int tb = toolbar_px(), sw = strip_px(), rw = rstrip_px(), bottom = h - status_px();
    auto spot = [&](int x0, int y0, int x1, int y1, Hit hit, int arg = 0, std::string tip = {}) { s.spots.push_back({x0, y0, x1, y1, hit, arg, std::move(tip)}); };
    auto hovered = [&](Hit hit, int arg = 0) { return s.hover == hit && (s.hover_arg == arg || arg < 0); };

    // Project folder and its targets.
    const std::string* root = panel_root();
    const std::string root_dir = root ? *root : default_workdir();
    if (lab_scanned()) {  // (the Targets tool window's, once its folder has been looked through: one list)
        s.targets.clear();
        for (const TargetChoice& t : lab_choices()) s.targets.push_back({static_cast<Target>(t.kind), t.name, t.detail});
        s.target = std::min(lab_selected(), s.targets.empty() ? size_t(0) : s.targets.size() - 1);
        s.targets_root = root_dir;
    } else if (root_dir != s.targets_root) {
        s.targets_root = root_dir;
        const std::string was = s.target < s.targets.size() ? s.targets[s.target].name : std::string();
        s.targets = find_targets(root_dir);
        s.target = 0;
        // (A run configuration that flashes and debugs a board: that board, not this machine.)
        if (const BuildTask* rc = run_config(); rc && rc->board.set && s.targets.size() > 1)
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
    const int bh = pt(28), by = (tb - bh) / 2;
    const float title_pt = 13, small_pt = 11.5f;
    int x = pt(10);
    // The wordmark: "blit" and the caret after it, a block in the accent
    // (full while something runs, as a terminal's cursor is lit).
    {
        const int ww = ui.text(x + pt(2), 0, tb, "blit", 15, c.text, true);
        const int cx = x + pt(2) + ww + pt(2), ch = pt(13);
        float idle[4];
        mix(idle, c.toolbar, c.accent, 0.55f);
        ui.rect(cx, (tb - ch) / 2 + pt(1), pt(6), ch, build_live() || dbg().debug_running() ? c.accent : idle);
        x = cx + pt(6) + pt(8);
        ui.rect(x, pt(10), std::max(1, pt(1)), tb - pt(20), c.line);
        x += pt(4);
    }
    // Every command: the command menu, a click at a time (its chord, or \ in Normal mode, by key).
    // (Narrow, and the gaps beside it taken from the wordmark's: the run chooser keeps its room.)
    {
        const int bw = pt(24);
        if (leader().open()) ui.rect(x, by, bw, bh, c.wash, pt(6));
        else if (hovered(kHCommands)) ui.rect(x, by, bw, bh, c.hover, pt(6));
        ui.icon(UiIcon::kMenu, x + (bw - pt(16)) / 2, by + (bh - pt(16)) / 2, pt(16), leader().open() ? c.accent : c.muted);
        spot(x, by, x + bw, by + bh, kHCommands, 0, "Every command  " + command_keys("Open the command menu"));
        x += bw;
    }
    // What the right side takes (its buttons, the search field), so the
    // project and its branch are cut to what is left rather than drawn under
    // them: a narrow window has the search as a button, then the branch's
    // name shorter, then none.
    const bool running = build_live(), debugging = dbg().debug_running();
    const Target tk = s.target < s.targets.size() ? s.targets[s.target].kind : kHost;
    const bool board = tk == kStm32 || tk == kEsp32 || tk == kFpga;
    const bool flash_button = board && (!lab_scanned() || lab_ready(static_cast<int>(tk)));
    const int right_fixed = pt(10) + (7 + (flash_button ? 1 : 0)) * pt(30) + pt(8) + pt(14) + pt(6);
    int search_w = std::clamp(w / 6, pt(150), pt(250));
    int left_room = w - right_fixed - search_w - x - pt(10);
    if (left_room < pt(200)) search_w = 0, left_room = w - right_fixed - pt(28) - x - pt(10);
    // The project: its name, a click to open another.
    {
        std::error_code ec;
        std::string dir = is_remote(root_dir) ? root_dir : std::filesystem::absolute(root_dir, ec).lexically_normal().string();  // ("." named by the folder it is)
        while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
        std::string name = dir.substr(dir.find_last_of('/') + 1);
        if (name.empty()) name = "blit";
        const bool welcome = !root && start_shown();  // (no folder yet: the welcome page)
        if (welcome) name = "Open a Project";
        // (Where you are, as a path: the project, then its branch, no widgets.
        // The mouse over either rules it underneath: a click changes it.)
        const int cap = std::clamp(left_room - pt(12), pt(40), pt(200));
        const int tw = std::min(ui.text_w(name, title_pt, true), cap);
        const int x1 = x + pt(6) + tw + pt(6);
        left_room -= x1 - x;
        if (hovered(kHProject)) ui.rect(x + pt(6), by + bh - pt(5), tw, std::max(1, pt(1)), c.muted);
        ui.text(x + pt(6), by, bh, name, title_pt, welcome ? c.muted : c.text, true, cap);
        spot(x, by, x1, by + bh, kHProject, 0, "Open a folder\xE2\x80\xA6");
        x = x1;
    }
    // The branch.
    if (const GitSummary g = git().summary(); g.repo && !(!root && start_shown()) && left_room >= pt(14) + pt(16) + pt(40) + pt(14)) {
        const std::string br = g.branch.empty() ? "(" + g.head + ")" : g.branch;
        const int cap = std::min(pt(160), left_room - pt(14) - pt(16) - pt(14));
        const int tw = std::min(ui.text_w(br, title_pt), cap);
        ui.text(x, by, bh, "/", title_pt, c.faint);
        const int bx = x + pt(14);
        const int x1 = bx + pt(16) + tw + pt(6);
        if (hovered(kHBranch)) ui.rect(bx + pt(16), by + bh - pt(5), tw, std::max(1, pt(1)), c.muted);
        ui.icon(UiIcon::kBranch, bx, by + (bh - pt(13)) / 2, pt(13), c.purple);
        ui.text(bx + pt(16), by, bh, br, title_pt, c.muted, false, cap);
        spot(bx, by, x1, by + bh, kHBranch, 0, "Switch branch\xE2\x80\xA6");
        x = x1 + pt(8);
    }
    const int left_end = x;

    // From the right: settings, the layout's switches, the search field.
    int r = w - pt(10);
    auto button = [&](UiIcon icon, Hit hit, const float* ink, bool lit, bool enabled, const std::string& tip, int size = 16) {
        const int bw = pt(28);
        r -= bw;
        if (lit) ui.rect(r, by, bw, bh, c.wash, pt(6));
        else if (hovered(hit) && enabled) ui.rect(r, by, bw, bh, c.hover, pt(6));
        const float dim[4] = {ink[0], ink[1], ink[2], 0.35f};
        ui.icon(icon, r + (bw - pt(static_cast<float>(size))) / 2, by + (bh - pt(static_cast<float>(size))) / 2, pt(static_cast<float>(size)), enabled ? ink : dim);
        if (enabled) spot(r, by, r + bw, by + bh, hit, 0, tip);
        r -= pt(2);
    };
    button(UiIcon::kGear, kHSettings, c.muted, false, true, "Settings  " + command_keys("Settings"));
    button(UiIcon::kPanelBottom, kHBottom, c.muted, dock_pane() != nullptr, true, "Show or hide the bottom panel  " + command_keys("Show or hide the terminal"));
    button(UiIcon::kSidebar, kHPanel, c.muted, panel_px() > 0, true, "Show or hide the side panel  " + command_keys("Show or hide the side panel"));
    button(UiIcon::kMonitor, kHNewWindow, c.muted, false, pane_ && pane_->doc, "Move the tab to a new window (or drag it out of the window)");
    // The plugins' buttons (blit.toolbar): an icon of blit's, or a glyph, or words; lit, or not to be clicked, as they say.
    {
        const std::vector<ScriptButton> own = plugins().script_buttons();
        if (!own.empty()) r -= pt(8);
        for (size_t i = own.size(); i-- > 0;) {
            const ScriptButton& sb = own[i];
            const int icon = ui_icon_named(sb.icon);
            const std::string words = icon >= 0 ? sb.text : (sb.icon.empty() ? sb.text : sb.icon + (sb.text.empty() ? "" : " " + sb.text));
            const int tw = words.empty() ? 0 : ui.text_w(words, small_pt + 0.5f);
            const int bw = (icon >= 0 ? pt(28) : pt(12)) + (tw ? tw + (icon >= 0 ? pt(2) : 0) : 0);
            if (r - bw < left_end + pt(200)) break;  // (no room: the ones at the left go first)
            r -= bw;
            const float* ink = sb.ink == kInkAccent ? c.accent : sb.ink == kInkDiagnostic ? c.red : sb.ink == kInkDiagnostic + 1 ? c.amber : sb.ink == kInkAdded ? c.green : sb.ink == kInkDiagnostic + 2 ? c.blue : c.muted;
            const float dim[4] = {ink[0], ink[1], ink[2], 0.35f};
            if (sb.lit) ui.rect(r, by, bw, bh, c.wash, pt(6));
            else if (hovered(kHScriptButton, static_cast<int>(i)) && sb.enabled) ui.rect(r, by, bw, bh, c.hover, pt(6));
            int tx = r + pt(6);
            if (icon >= 0) {
                ui.icon(static_cast<UiIcon>(icon), r + pt(6), by + (bh - pt(16)) / 2, pt(16), sb.enabled ? (sb.lit ? c.accent : ink) : dim);
                tx = r + pt(26);
            }
            if (tw) ui.text(tx, by, bh, words, small_pt + 0.5f, sb.enabled ? (sb.lit ? c.text : c.muted) : dim, sb.lit);
            if (sb.enabled) spot(r, by, r + bw, by + bh, kHScriptButton, static_cast<int>(i), sb.tip);
            r -= pt(2);
        }
    }
    r -= pt(8);
    // (Its keys as they work where the keyboard is: in a terminal Cmd+K
    // clears it, as a Mac's terminals do, and Cmd+Shift+K is the search's.)
    // (Elsewhere, the first of its keys that works here: in Normal mode
    // Ctrl+K is Vim's off a Mac, so Ctrl+Shift+K is shown.)
    const std::string search_keys =
        pane_ && pane_->doc && pane_->doc->term && !panel_has_keyboard() ? command_keys("Search everywhere", 1) : command_keys_now("Search everywhere");
    if (search_w == 0) {
        button(UiIcon::kSearch, kHSearch, c.muted, false, true, "Search everywhere  " + search_keys, 15);
        r -= pt(12);
    } else {
        const int fw = search_w;
        r -= fw;
        const bool hot = hovered(kHSearch);
        ui.frame(r, by, fw, bh, hot ? c.faint : c.line, c.field, pt(7), std::max(1, pt(1)));
        ui.icon(UiIcon::kSearch, r + pt(9), by + (bh - pt(13)) / 2, pt(13), c.muted);
        const std::string& keys = search_keys;
        const int kw = keys.empty() ? 0 : ui.text_w(keys, small_pt);
        // (Too narrow for its words whole: "Search", never cut mid-word.)
        const int room = fw - pt(36) - kw;
        ui.text(r + pt(28), by, bh, ui.text_w("Search everywhere", title_pt) <= room ? "Search everywhere" : "Search", title_pt, c.muted, false, room);
        if (!keys.empty()) ui.text_end(r + fw - pt(9), by, bh, keys, small_pt, c.muted);
        spot(r, by, r + fw, by + bh, kHSearch, 0, {});
        r -= pt(14);
    }
    // Run, debug, flash, stop.
    button(UiIcon::kStop, kHStop, c.red, false, running || debugging, debugging ? "Stop debugging" : "Stop the build  " + command_keys("Stop the build"), 14);
    // (Flash, or Program, only for a board the project has: no gap for one it has not.)
    if (flash_button) button(UiIcon::kBolt, kHFlash, c.amber, false, true, tk == kFpga ? "Program the FPGA" : "Flash the board  " + command_keys("Flash the board"));
    button(UiIcon::kBug, kHDebug, c.green, debugging, true, "Debug  " + command_keys("Start or continue debugging"));
    button(UiIcon::kPlay, kHRun, c.green, false, true, "Run  " + command_keys("Run the chosen task"), 15);
    button(UiIcon::kHammer, kHBuild, c.blue, running, true, "Build", 16);
    r -= pt(6);
    // The run chooser: the task, then the target, as one field in two halves.
    {
        const std::string chosen = build_chosen();
        std::string task = chosen.empty() ? std::string("No task") : chosen.substr(chosen.find('\t') + 1);
        const std::string system = chosen.empty() ? std::string() : chosen.substr(0, chosen.find('\t'));
        const std::string tname = s.target < s.targets.size() ? s.targets[s.target].name : std::string("My Mac");
        const int tw1 = std::min(ui.text_w(task, title_pt), pt(150)), tw2 = std::min(ui.text_w(tname, title_pt), pt(130));
        const int half1 = pt(10) + pt(14) + pt(7) + tw1 + pt(6) + pt(9) + pt(8), half2 = pt(10) + pt(14) + pt(7) + tw2 + pt(6) + pt(9) + pt(8);
        const int x0 = r - half1 - half2;
        if (x0 > left_end + pt(10)) {
            r = x0;
            const int mid = x0 + half1;
            ui.frame(x0, by, half1 + half2, bh, c.line, c.field, pt(7), std::max(1, pt(1)));
            if (hovered(kHTask) || s.menu == 1) ui.rect(x0 + pt(1), by + pt(1), half1 - pt(1), bh - pt(2), c.hover, pt(6));
            if (hovered(kHTarget) || s.menu == 2) ui.rect(mid, by + pt(1), half2 - pt(1), bh - pt(2), c.hover, pt(6));
            ui.rect(mid, by + pt(6), std::max(1, pt(1)), bh - pt(12), c.line);
            UiIcon ticon = UiIcon::kHammer;
            if (system == "Run" || task.find("Test") != std::string::npos) ticon = task.find("Test") != std::string::npos ? UiIcon::kFlask : UiIcon::kPlay;
            ui.icon(ticon, x0 + pt(10), by + (bh - pt(14)) / 2, pt(14), c.muted);
            ui.text(x0 + pt(31), by, bh, task, title_pt, c.text, false, pt(150));
            ui.icon(UiIcon::kChevronDown, x0 + pt(31) + tw1 + pt(6), by + (bh - pt(9)) / 2, pt(9), c.muted);
            ui.icon(target_icon(tk), mid + pt(10), by + (bh - pt(14)) / 2, pt(14), target_ink(c, tk));
            ui.text(mid + pt(31), by, bh, tname, title_pt, c.text, false, pt(130));
            ui.icon(UiIcon::kChevronDown, mid + pt(31) + tw2 + pt(6), by + (bh - pt(9)) / 2, pt(9), c.muted);
            spot(x0, by, mid, by + bh, kHTask, 0, system.empty() ? std::string("The task Run runs") : "The " + system + " task Run runs");
            spot(mid, by, mid + half2, by + bh, kHTarget, 0, "What it runs on");
            r -= pt(10);
        }
    }
    // The activity field, between: the last run, as Xcode's.
    {
        const int aw = std::min(pt(420), r - left_end - pt(20));
        if (aw > pt(160)) {
            const int ax = left_end + (r - left_end - aw) / 2;
            ui.frame(ax, by, aw, bh, c.line, c.field, pt(7), std::max(1, pt(1)));
            std::string label = build_activity();
            const bool busy_now = running;
            for (const char* lead : {"\xE2\x96\xB6 ", "\xE2\x96\xA0 "})
                if (label.starts_with(lead)) label.erase(0, std::strlen(lead));
            std::string what, how;
            const size_t dot = label.find(" \xC2\xB7 ");
            if (busy_now) what = "Running", how = label;
            else if (dot != std::string::npos) what = label.substr(0, dot), how = label.substr(dot + 4);
            else what = label.empty() ? std::string("Ready") : label, how = label.empty() ? std::string() : "Ready";
            bool failed_run = false;
            if (const std::string failed = lab_failed_note(); !busy_now && !failed.empty()) what = (what.empty() || what == "Ready" ? std::string("Build") : what) + " failed", how = failed, failed_run = true;  // (Problems has come forward: a click there too)
            const bool bad = how.find("error") != std::string::npos || how.find("failed") != std::string::npos || failed_run;
            const bool warn = !bad && how.find("warning") != std::string::npos;
            // Its lamp, a small square: dark while idle, the signal colour while
            // something runs, red when it failed, amber with warnings.
            const float* ink = busy_now ? c.accent : bad ? c.red : warn ? c.amber : lab_built_ok() ? c.green : c.faint;
            int tx = ax + pt(10);
            ui.rect(tx, by + (bh - pt(8)) / 2, pt(8), pt(8), ink);
            tx += pt(18);
            const int ww = ui.text(tx, by, bh, what, small_pt + 0.5f, c.text, true, aw / 2);
            if (!how.empty()) ui.text(tx + ww + pt(8), by, bh, how, small_pt + 0.5f, c.muted, false, ax + aw - pt(10) - (tx + ww + pt(8)));
            spot(ax, by, ax + aw, by + bh, kHActivity, 0, failed_run ? "Show the problems" : "Show the Build window");
            // While it runs, a thin bar along the field's foot.
            if (busy_now) {
                const double t = static_cast<double>(now_ns() % 1'600'000'000ull) / 1.6e9;
                const int bw = aw / 4, bx = ax + static_cast<int>((aw - bw) * (0.5 - 0.5 * std::cos(t * 6.283185307)));
                ui.rect(bx, by + bh - pt(2), bw, pt(2), c.accent, pt(1));
                dirty_ = true;
            }
        }
    }

    // ------------------------------------------------ the strips
    auto strip = [&](int x0, int width, bool right_side) {
        ui.rect(x0, tb, width, bottom - tb, c.chrome);
        ui.rect(right_side ? x0 : x0 + width - 1, tb, 1, bottom - tb, c.line);
        const int bw = width - pt(8), gap = pt(2);
        // The buttons a strip has; when the window is too short for all of
        // them, they are made shorter, and then their names go (icons alone),
        // so that none is below the status bar (what still does not fit, on
        // the left, under a "More" button at the foot).
        const int count = right_side ? static_cast<int>(std::size(kRight) + plugins().script_panel_count(true)) : static_cast<int>(std::size(kLeftTop) + std::size(kLeftFoot) + plugins().script_panel_count(false));
        const int room = (bottom - tb - pt(12) - (right_side ? 0 : pt(16))) / std::max(1, count) - gap;  // (the left: room for the rule above its foot)
        const int bhh = std::clamp(room, pt(26), pt(46));
        const bool named = bhh >= pt(40);
        auto tool_button = [&](Tool t, int y) {
            const ToolDef& d = kToolDefs[t];
            bool lit = false;
            if (d.panel_tab >= 0) lit = panel_px() > 0 && static_cast<int>(panel_tab()) == d.panel_tab;
            else if (t == kTTerminal || t == kTSerial || t == kTConsole) lit = dock_tool() == dock_code(t) || (t == kTSerial && serial_mon().dock_on());
            else if (t == kTInspector) lit = lab_inspector_on();
            else if (t == kTOutline) lit = right_tool() == kRightOutline;
            else if (t == kTHistory) lit = right_tool() == kRightHistory;
            else if (t == kTMessages) lit = right_tool() == kRightMessages;
            const int bx = x0 + (width - bw) / 2;
            // The tool on show: a rule in the accent along the strip's outer
            // edge and the accent faint behind it, its icon in the accent.
            if (lit) {
                ui.rect(bx, y, bw, bhh, c.wash, static_cast<float>(pt(3)));
                ui.rect(right_side ? x0 + width - pt(3) : x0, y + pt(4), pt(3), bhh - pt(8), c.accent);
            } else if (hovered(kHStrip, t)) {
                ui.rect(bx, y, bw, bhh, c.hover, static_cast<float>(pt(3)));
            }
            const int is = pt(18);
            ui.icon(d.icon, bx + (bw - is) / 2, named ? y + pt(6) : y + (bhh - is) / 2, is, lit ? c.accent : c.muted);
            if (named) ui.text_mid(bx + bw / 2, y + pt(27), pt(14), d.name, 9.5f, lit ? c.text : c.muted, lit);
            // A badge: how many problems, files changed; a dot while a build runs.
            std::string badge;
            const float* bink = c.muted;
            if (t == kTProblems) {
                // (The build's and the language servers', one both found, in the
                // same file on the same line as serious, counted once, as the
                // status bar counts them: worked out again as either changes.)
                static u64 seen_lsp = ~0ull, seen_build = ~0ull;
                static u32 lsp_errors = 0, lsp_warnings = 0;
                if (seen_lsp != lsp_->diagnostics_generation() || seen_build != build_counts_.prob_gen) {
                    seen_lsp = lsp_->diagnostics_generation(), seen_build = build_counts_.prob_gen;
                    lsp_errors = lsp_warnings = 0;
                    std::multiset<std::tuple<std::string, u32, u8>> built;
                    for (const BuildProblem& p : builds().build_problems()) built.emplace(p.path, p.line, p.severity);
                    for (const ProblemFile& f : lsp_->problems())
                        for (const ProblemFile::Item& it : f.items) {
                            if (it.severity > 2) continue;
                            if (const auto b = built.find({f.path, it.line + 1, it.severity}); b != built.end()) {
                                built.erase(b);
                                continue;
                            }
                            ++(it.severity == 1 ? lsp_errors : lsp_warnings);
                        }
                }
                u32 errors = build_counts_.errors + lsp_errors, warnings = build_counts_.warnings + lsp_warnings;
                if (errors) badge = std::to_string(errors), bink = c.red;
                else if (warnings) badge = std::to_string(warnings), bink = c.amber;
            } else if (t == kTGit) {
                if (const GitSummary g = git().summary(); g.repo && g.changed) badge = std::to_string(g.changed);
            } else if (t == kTBuild && running) {
                badge = " ";
            } else if (t == kTDebug && debugging) {
                badge = " ", bink = c.green;
            }
            if (!badge.empty()) {
                const int bw2 = std::max(pt(14), ui.text_w(badge, 8.5f, true) + pt(8)), bh2 = pt(14);
                const int bx2 = bx + bw / 2 + pt(3), by2 = y + pt(2);
                ui.rect(bx2 - pt(1), by2 - pt(1), bw2 + pt(2), bh2 + pt(2), c.chrome, pt(8));
                ui.rect(bx2, by2, badge == " " ? bh2 : bw2, bh2, bink, pt(7));
                if (badge != " ") ui.text_mid(bx2 + bw2 / 2, by2, bh2, badge, 8.5f, c.on_accent, true);
            }
            spot(bx, y, bx + bw, y + bhh, kHStrip, t, d.name);
        };
        const int space = bottom - tb - pt(12);
        // A plugin's panel's button: its icon (blit's, by name, or a glyph), its title, its badge.
        auto script_button = [&](const std::string& id, int arg, int y) {
            const bool lit = plugins().script_panel_shown(id);
            const int bx = x0 + (width - bw) / 2;
            if (lit) {
                ui.rect(bx, y, bw, bhh, c.wash, static_cast<float>(pt(3)));
                ui.rect(right_side ? x0 + width - pt(3) : x0, y + pt(4), pt(3), bhh - pt(8), c.accent);
            } else if (hovered(kHScriptStrip, arg)) {
                ui.rect(bx, y, bw, bhh, c.hover, static_cast<float>(pt(3)));
            }
            const int is = pt(18);
            const std::string icon = plugins().script_panel_icon(id), title = plugins().script_panel_title(id);
            const int iy = named ? y + pt(6) : y + (bhh - is) / 2;
            if (const int ic = ui_icon_named(icon); ic >= 0) ui.icon(static_cast<UiIcon>(ic), bx + (bw - is) / 2, iy, is, lit ? c.accent : c.muted);
            else ui.text_mid(bx + bw / 2, iy - pt(2), is + pt(2), icon.empty() ? title.substr(0, 1) : icon, 14, lit ? c.accent : c.muted, true);
            if (named) ui.text_mid(bx + bw / 2, y + pt(27), pt(14), title, 9.5f, lit ? c.text : c.muted, lit);
            u32 bink = kInkAccent;
            if (const std::string badge = plugins().script_panel_badge(id, &bink); !badge.empty()) {
                const float* bi = bink == kInkDiagnostic ? c.red : bink == kInkDiagnostic + 1 ? c.amber : bink == kInkAdded ? c.green : bink == kInkMuted ? c.muted : c.accent;
                const int bw2 = std::max(pt(14), ui.text_w(badge, 8.5f, true) + pt(8)), bh2 = pt(14);
                const int bx2 = bx + bw / 2 + pt(3), by2 = y + pt(2);
                ui.rect(bx2 - pt(1), by2 - pt(1), bw2 + pt(2), bh2 + pt(2), c.chrome, pt(8));
                ui.rect(bx2, by2, bw2, bh2, bi, pt(7));
                ui.text_mid(bx2 + bw2 / 2, by2, bh2, badge, 8.5f, c.on_accent, true);
            }
            spot(bx, y, bx + bw, y + bhh, kHScriptStrip, arg, title);
        };
        if (!right_side) {
            s.strip_more.clear();
            std::vector<Tool> top(std::begin(kLeftTop), std::end(kLeftTop)), foot;
            for (Tool t : kLeftFoot)
                if (t != kTSerial || lab_allows("Open the board's serial monitor")) foot.push_back(t);  // (a board's monitor only with a board)
            const int plugin_panels = static_cast<int>(plugins().script_panel_count(false));
            const int n = static_cast<int>(top.size() + foot.size()) + plugin_panels;
            std::vector<Tool> more;
            if (n * (bhh + gap) + pt(16) > space) {
                // (Those that fit, less one for "More", which has the rest, and the plugins' buttons.)
                const size_t fit = static_cast<size_t>(std::max(1, space / (bhh + gap) - 1 - plugin_panels));
                for (Tool t : top) more.push_back(t);
                for (Tool t : foot) more.push_back(t);
                top.assign(more.begin(), more.begin() + static_cast<std::ptrdiff_t>(std::min(fit, more.size())));
                more.erase(more.begin(), more.begin() + static_cast<std::ptrdiff_t>(top.size()));
                foot.clear();
            }
            int y = tb + pt(6);
            for (Tool t : top) tool_button(t, y), y += bhh + gap;
            for (u32 i = 0, scripts = plugins().script_panel_count(false); i < scripts; ++i) script_button(plugins().script_panel_id(false, i), static_cast<int>(i), y), y += bhh + gap;
            if (!more.empty()) {
                const int bx = x0 + (width - bw) / 2;
                bool lit = false;
                for (Tool t : more)
                    if (const ToolDef& d = kToolDefs[t]; d.panel_tab >= 0 && panel_px() > 0 && static_cast<int>(panel_tab()) == d.panel_tab) lit = true;
                if (hovered(kHStripMore) || s.menu == 4) ui.rect(bx, y, bw, bhh, c.hover, static_cast<float>(pt(3)));
                ui.icon(UiIcon::kMore, bx + (bw - pt(18)) / 2, y + (bhh - pt(18)) / 2, pt(18), lit ? c.accent : c.muted);
                std::string names;
                for (Tool t : more) names += (names.empty() ? "" : ", ") + std::string(kToolDefs[t].name);
                spot(bx, y, bx + bw, y + bhh, kHStripMore, 0, "More: " + names);
                s.strip_more.assign(more.begin(), more.end());
                y += bhh + gap;
            }
            const int top_end = y;
            y = bottom - pt(6) - static_cast<int>(foot.size()) * (bhh + gap);
            if (!foot.empty() && y > top_end + pt(10)) {
                ui.rect(x0 + pt(14), y - pt(6), width - pt(28), std::max(1, pt(1)), c.line);
                for (Tool t : foot) tool_button(t, y), y += bhh + gap;
            }
        } else {
            int y = tb + pt(6);
            for (Tool t : kRight)
                if (y + bhh <= bottom) tool_button(t, y), y += bhh + gap;
            for (u32 i = 0, n = plugins().script_panel_count(true); i < n; ++i)
                if (y + bhh <= bottom) script_button(plugins().script_panel_id(true, i), kRightPanels + static_cast<int>(i), y), y += bhh + gap;
        }
    };
    strip(0, sw, false);
    strip(w - rw, rw, true);

    // ------------------------------------------------ the side panel's header
    if (const int pw = panel_px(); pw > 0) {
        const int hx = panel_x0(), hy = tb, hh = head_px();
        ui.over_popups();
        ui.rect(hx, hy, pw, hh, c.chrome);
        ui.rect(hx + pw - std::max(1, look().hair), hy, std::max(1, look().hair), hh, c.line);  // (the panel's edge, as under it)
        const u32 tab = panel_tab();
        const bool own = tab == std::size(kPanelTitles);  // (a plugin's tab: kTabScript)
        const std::string head = own ? plugins().script_panel_title(panel_script_id_) : kPanelTitles[tab < std::size(kPanelTitles) ? tab : 0];
        ui.text(hx + pt(12), hy, hh, head, 12.5f, c.text, true, pw - pt(110));
        int ax = hx + pw - pt(8);
        auto act = [&](UiIcon icon, Hit hit, const std::string& tip) {
            const int b = pt(22);
            ax -= b;
            const int ay = hy + (hh - b) / 2;
            if (hovered(hit)) ui.rect(ax, ay, b, b, c.hover, pt(5));
            ui.icon(icon, ax + (b - pt(14)) / 2, ay + (b - pt(14)) / 2, pt(14), c.muted);
            spot(ax, ay, ax + b, ay + b, hit, 0, tip);
            ax -= pt(2);
        };
        act(UiIcon::kMinus, kHHeadHide, "Hide  " + command_keys("Show or hide the side panel"));
        if (own) {  // (a plugin's own buttons, in place of Refresh)
            std::vector<std::pair<std::string, std::string>> acts;
            plugins().script_panel_actions(panel_script_id_, &acts);
            for (size_t i = 0; i < acts.size(); ++i) {
                const int b = pt(22);
                ax -= b;
                const int ay = hy + (hh - b) / 2;
                if (hovered(kHScriptAct, static_cast<int>(i))) ui.rect(ax, ay, b, b, c.hover, pt(5));
                if (const int ic = ui_icon_named(acts[i].first); ic >= 0) ui.icon(static_cast<UiIcon>(ic), ax + (b - pt(14)) / 2, ay + (b - pt(14)) / 2, pt(14), c.muted);
                else ui.text_mid(ax + b / 2, ay, b, acts[i].first.empty() ? std::string("?") : acts[i].first, 11.5f, c.muted);
                spot(ax, ay, ax + b, ay + b, kHScriptAct, static_cast<int>(i), acts[i].second);
                ax -= pt(2);
            }
        } else {
            act(UiIcon::kRefresh, kHHeadRefresh, "Refresh");
        }
        if (tab == 0) act(UiIcon::kPlus, kHHeadNew, "New file");
        ui.rect(hx, hy + hh - 1, pw - 1, 1, c.line);
    }

    // ------------------------------------------------ the bottom panel's actions (the terminals' split)
    if (Pane* dock = dock_pane(); dock && tabs_px()) {
        ui.over_popups();
        const int b = pt(22), ay = dock->y0 + (tabs_px() - b) / 2;
        int ax = dock->x1 - pt(8) - b;
        auto act = [&](UiIcon icon, Hit hit, const std::string& tip) {
            ui.rect(ax - pt(4), dock->y0 + pt(2), b + pt(6), tabs_px() - pt(4), c.chrome);
            if (hovered(hit)) ui.rect(ax, ay, b, b, c.hover, pt(5));
            ui.icon(icon, ax + (b - pt(14)) / 2, ay + (b - pt(14)) / 2, pt(14), c.muted);
            spot(ax, ay, ax + b, ay + b, hit, 0, tip);
            ax -= b + pt(2);
        };
        act(UiIcon::kChevronDown, kHDockHide, "Hide  " + command_keys("Show or hide the terminal"));
        act(UiIcon::kPlus, kHDockNew, "New terminal  " + command_keys("New terminal"));
        ui.rect(dock->x0, dock->y0, dock->x1 - dock->x0, 1, c.line);
    }
    ui.unclip();
}

// The chooser and the tooltip: over everything else, so laid out last.
void App::studio_end_layout(int w, int h, FrameDesc& fd) {
    if (!studio_on() || !studio_ || !studio_->ui.ok()) return;
    Studio& s = *studio_;
    UiPaint& ui = s.ui;
    const Chrome& c = s.ink;
    if (s.menu && !s.rows.empty() && fd.popup_count < std::size(fd.popups)) {
        const float title_pt = 13, small_pt = 11.5f;
        const int rh = pt(30), hh = pt(24), pad = pt(6);
        int mw = pt(260);
        for (const Studio::Row& r : s.rows) mw = std::max(mw, pt(44) + ui.text_w(r.title, title_pt) + pt(16) + ui.text_w(r.detail, small_pt) + pt(16));
        mw = std::min(mw, w - pt(20));
        const bool foot = s.menu != 4;  // (the strip's "More" has none)
        int mh = pad * 2 + (foot ? pt(36) : 0);
        for (const Studio::Row& r : s.rows) mh += r.heading ? hh : rh;
        const int mx = std::clamp(s.ax, pt(6), w - mw - pt(6)), my = s.ay;
        static constexpr u32 kNone = 0;
        Popup& q = fd.popups[fd.popup_count++];
        q = Popup{};
        q.x = mx, q.y = my, q.w = mw, q.h = std::min(mh, h - my - pt(6));
        q.cols = q.rows = 1;
        q.cells = &kNone;
        q.pad_x = q.w;
        q.border_px = static_cast<float>(std::max(1, pt(1)));
        copy4(s.shadow_bg, c.chrome);
        q.bg = s.shadow_bg;
        q.radius = static_cast<float>(pt(3));
        q.shadow = static_cast<float>(pt(6));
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
                ui.text(mx + pt(14), y + pt(2), hh, r.title, 10.5f, c.muted, true);
                y += hh;
                continue;
            }
            const bool lit = static_cast<int>(i) == s.sel;
            if (lit) ui.rect(mx + pad, y, mw - 2 * pad, rh, c.sel, pt(3));
            ui.icon(r.icon, mx + pt(16), y + (rh - pt(15)) / 2, pt(15), r.current ? c.accent : c.muted);
            const int tw = ui.text(mx + pt(42), y, rh, r.title, title_pt, c.text, r.current, mw - pt(60));
            if (!r.detail.empty()) ui.text(mx + pt(42) + tw + pt(10), y, rh, r.detail, small_pt, c.muted, false, mw - pt(70) - tw - pt(16));
            if (r.current) ui.icon(UiIcon::kCheck, mx + mw - pt(30), y + (rh - pt(13)) / 2, pt(13), c.accent);
            s.spots.push_back({mx, y, mx + mw, y + rh, kHMenuRow, static_cast<int>(i), {}});
            y += rh;
        }
        if (foot) {
            ui.rect(mx + pad, y + pt(4), mw - 2 * pad, std::max(1, pt(1)), c.line);
            const bool foot_hot = s.hover == kHMenuFoot;
            if (foot_hot) ui.rect(mx + pad, y + pt(8), mw - 2 * pad, pt(26), c.hover, pt(6));
            ui.icon(UiIcon::kGear, mx + pt(16), y + pt(8) + (pt(26) - pt(14)) / 2, pt(14), c.muted);
            ui.text(mx + pt(42), y + pt(8), pt(26), s.menu == 1 ? "Edit the run configurations\xE2\x80\xA6" : "Look for targets again", 12.5f, c.text);
            s.spots.push_back({mx, y + pt(8), mx + mw, y + pt(34), kHMenuFoot, 0, {}});
        }
        ui.unclip();
    }
    // A tooltip under what the mouse is over, in the toolbar and the strips.
    if (!s.menu && !s.tip_off && s.hover != kHNone && s.hover != kHMenuBack && mouse_x_ >= 0 && fd.popup_count < std::size(fd.popups)) {
        const Studio::Spot* at = nullptr;
        for (const Studio::Spot& sp : s.spots)
            if (sp.hit == s.hover && sp.arg == std::max(0, s.hover_arg) && !sp.tip.empty()) at = &sp;
        const bool strip_tool = at && at->hit == kHStrip;
        if (at && !strip_tool) {
            std::string tip = at->tip;
            while (!tip.empty() && tip.back() == ' ') tip.pop_back();
            const size_t two = tip.find("  ");
            const std::string words = tip.substr(0, two), keys = two == std::string::npos ? std::string() : tip.substr(two + 2);
            const int tw = ui.text_w(words, 12) + (keys.empty() ? 0 : pt(10) + ui.text_w(keys, 12));
            const int bw = tw + pt(20), bh = pt(26);
            const int bx = std::clamp((at->x0 + at->x1) / 2 - bw / 2, pt(4), w - bw - pt(4)), by = at->y1 + pt(6);
            static constexpr u32 kNone = 0;
            Popup& q = fd.popups[fd.popup_count++];
            q = Popup{};
            q.x = bx, q.y = by, q.w = bw, q.h = bh;
            q.cols = q.rows = 1;
            q.cells = &kNone;
            q.pad_x = q.w;
            q.border_px = static_cast<float>(std::max(1, pt(1)));
            q.radius = static_cast<float>(pt(3));
            q.shadow = static_cast<float>(pt(4));
            q.shadow_dy = static_cast<float>(pt(2));
            ui.over_popups();
            const int ww = ui.text(bx + pt(10), by, bh, words, 12, c.text);
            if (!keys.empty()) ui.text(bx + pt(10) + ww + pt(10), by, bh, keys, 12, c.muted);
        }
    }
}

// ---------------------------------------------------------------- the run chooser

void App::studio_chooser(int which) {
    if (!studio_) studio_ = std::make_shared<Studio>();
    Studio& s = *studio_;
    s.rows.clear();
    s.menu = which;
    if (which == 1) {
        const std::string chosen = build_chosen();
        std::string system;
        for (const BuildTask& t : builds().build_tasks()) {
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
        if (sp.hit == (which == 1 ? kHTask : kHTarget)) s.ax = sp.x0, s.ay = sp.y1 + pt(4);
    dirty_ = true;
}

bool App::studio_key(const SDL_KeyboardEvent& k) {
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
    dirty_ = true;
    return true;
}

void App::studio_choose(int i) {
    Studio& s = *studio_;
    if (i < 0 || static_cast<size_t>(i) >= s.rows.size() || s.rows[static_cast<size_t>(i)].heading) return;
    const App::Studio::Row r = s.rows[static_cast<size_t>(i)];
    const int which = s.menu;
    s.menu = 0;
    if (which == 1 && !r.key.empty()) builds().build_choose(r.key);
    if (which == 2 && !r.key.empty()) {
        s.target = static_cast<size_t>(std::stoul(r.key));
        lab_select(s.target);  // (the Targets cards pick the same)
    }
    if (which == 3 && !r.key.empty()) lab_run(r.key);
    if (which == 4 && !r.key.empty()) studio_tool(std::stoi(r.key));
    dirty_ = true;
}

// A Targets card's menu: everything its kind of target can do.
void App::studio_card_menu(size_t card, int x, int y) {
    if (!studio_) studio_ = std::make_shared<Studio>();
    Studio& s = *studio_;
    s.rows.clear();
    s.menu = 3;
    const std::vector<TargetChoice> all = lab_choices();
    s.rows.push_back({UiIcon::kDot, card < all.size() ? all[card].name : std::string("Target"), "", "", true});
    for (const auto& [label, command] : lab_menu(card)) {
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
        const std::string keys = command_keys(command);
        s.rows.push_back({icon, label, keys, command, false, false});
    }
    s.sel = 1;
    s.ax = x - pt(260);
    s.ay = y + pt(4);
    dirty_ = true;
}

// A strip's button, or the row of its "More" menu: its tool shown, or
// hidden when it is on show.
void App::studio_tool(int arg) {
    const Tool t = static_cast<Tool>(arg);
    const ToolDef& d = kToolDefs[t];
    if (d.panel_tab >= 0) {
        if (panel_px() > 0 && static_cast<int>(panel_tab()) == d.panel_tab) panel_toggle();  // (its button again: the panel hides)
        else panel_show_tab(static_cast<u32>(d.panel_tab));
    } else if (t == kTSerial && serial_mon().dock_on()) {
        serial_mon().dock_show(false);  // (its button again: the picker goes)
    } else if ((t == kTTerminal || t == kTSerial || t == kTConsole) && dock_tool() == dock_code(t)) {
        dock_hide();  // (its button again: the bottom panel goes)
    } else if (t == kTTerminal) {
        dock_terminal();
    } else if (t == kTSerial) {
        command_by_title("Open the board's serial monitor");
    } else if (t == kTConsole) {
        debug_console(false);
    } else if (t == kTOutline) {
        right_toggle(kRightOutline);
    } else if (t == kTHistory) {
        right_toggle(kRightHistory);
    } else if (t == kTMessages) {
        right_toggle(kRightMessages);
    } else if (t == kTInspector) {
        lab_toggle_inspector();
    }
}

// ---------------------------------------------------------------- the mouse

bool App::studio_mouse_motion(const SDL_MouseMotionEvent& m) {
    if (!studio_) return false;
    Studio& s = *studio_;
    const int px = static_cast<int>(m.x * density_), py = static_cast<int>(m.y * density_);
    lab_hover(px, py);  // (a Targets card's button, the Inspector's)
    right_hover(px, py);  // (the Outline's, History's, Messages')
    serial_mon().dock_hover(px, py);
    Hit hit = kHNone;
    int arg = -1;
    for (auto it = s.spots.rbegin(); it != s.spots.rend(); ++it)  // (the last laid out is on top)
        if (px >= it->x0 && px < it->x1 && py >= it->y0 && py < it->y1) {
            if (it->hit == kHMenuBack) break;
            hit = it->hit, arg = it->arg;
            break;
        }
    const bool in_status = status_px() && py >= px_h_ - status_px();
    if (in_status || in_status != s.in_status) s.in_status = in_status, dirty_ = true;
    if (s.menu && hit == kHMenuRow && arg != s.sel) s.sel = arg, dirty_ = true;
    if (hit != s.hover || arg != s.hover_arg) {
        s.hover = hit, s.hover_arg = arg;
        s.tip_off = false;
        dirty_ = true;
    }
    return hit != kHNone || s.menu;
}

bool App::studio_mouse_down(const SDL_MouseButtonEvent& b) {
    if (!studio_on() || !studio_) return false;
    Studio& s = *studio_;
    const int px = static_cast<int>(b.x * density_), py = static_cast<int>(b.y * density_);
    if (!s.menu && b.button == SDL_BUTTON_LEFT && lab_mouse_down(px, py)) return true;  // the Inspector (apptargets.cpp)
    if (!s.menu && b.button == SDL_BUTTON_LEFT && right_mouse_down(px, py, b.clicks)) return true;  // the Outline, History, Messages (appright.cpp)
    if (!s.menu && b.button == SDL_BUTTON_LEFT && serial_mon().dock_mouse_down(px, py, b.clicks)) return true;  // the serial picker (appserial.cpp)
    const Studio::Spot* at = nullptr;
    for (auto it = s.spots.rbegin(); it != s.spots.rend(); ++it)
        if (px >= it->x0 && px < it->x1 && py >= it->y0 && py < it->y1) {
            at = &*it;
            break;
        }
    // Over the toolbar and the strips, nothing else has the click.
    const bool frame = py < toolbar_px() || px < strip_px() || px >= px_w_ - rstrip_px() || (panel_px() > 0 && px >= panel_x0() && px < panel_x0() + panel_px() && py < toolbar_px() + head_px());
    if (!at) {
        if (s.menu) s.menu = 0, dirty_ = true;
        return frame && py < px_h_ - status_px();
    }
    if (b.button != SDL_BUTTON_LEFT) return true;
    const Hit hit = at->hit;
    const int arg = at->arg;
    dirty_ = true;
    s.tip_off = true;  // (what it opens, a dialog, a menu, is what the user looks at now)
    if (s.menu && hit != kHMenuRow && hit != kHMenuFoot) {
        const int was = s.menu;
        s.menu = 0;
        if ((hit == kHTask && was == 1) || (hit == kHTarget && was == 2) || (hit == kHStripMore && was == 4) || hit == kHMenuBack) return true;
    }
    switch (hit) {
        case kHProject: find_open(kFindFolder); break;
        case kHBranch: command_by_title("Git: Switch branch\xE2\x80\xA6"); break;
        case kHActivity: panel_show_tab(lab_failed_note().empty() ? 5 : 1); break;
        case kHTask: studio_chooser(1); break;
        case kHTarget: studio_chooser(2); break;
        case kHBuild:
            if (!builds().build_run_named("Build")) builds().build_run(-1);
            break;
        case kHRun: builds().build_run(-1); break;
        case kHDebug: command_by_title("Start or continue debugging"); break;
        case kHFlash: {
            const Target tk = s.target < s.targets.size() ? s.targets[s.target].kind : kHost;
            command_by_title(tk == kFpga ? "Program the FPGA (SRAM)" : "Flash the board");
            break;
        }
        case kHStop:
            if (dbg().debug_running()) command_by_title("Stop debugging");
            else builds().build_stop();
            break;
        case kHSearch: find_open(kFindAll); break;
        case kHPanel: panel_toggle(); break;
        case kHBottom: command_by_title("Show or hide the terminal"); break;
        case kHSettings: settings_open(); break;
        case kHCommands: leader().toggle(); break;
        case kHNewWindow: window_new(); break;
        case kHStrip: studio_tool(arg); break;
        case kHStripMore: {
            s.rows.clear();
            s.menu = 4;
            for (Tool t : s.strip_more) s.rows.push_back({kToolDefs[t].icon, kToolDefs[t].name, "", std::to_string(static_cast<int>(t)), false, false});
            s.sel = 0;
            s.ax = at->x1 + pt(4);
            s.ay = std::max(toolbar_px(), at->y1 - static_cast<int>(s.rows.size()) * pt(30) - pt(12));
            break;
        }
        case kHHeadNew: command_by_title("New file in the project\xE2\x80\xA6") || (panel_show_tab(0), panel_focus(true), panel_begin_input(1), true); break;
        case kHHeadRefresh:
            panel_refresh();
            if (panel_tab() == 2 && cfg_.git) git_->refresh();
            break;
        case kHHeadHide: panel_toggle(); break;
        case kHScriptStrip: {
            const std::string id = arg >= kRightPanels ? plugins().script_panel_id(true, static_cast<u32>(arg - kRightPanels)) : plugins().script_panel_id(false, static_cast<u32>(arg));
            if (plugins().script_panel_shown(id)) plugins().script_panel_hide(id);  // (its button again: it hides)
            else plugins().script_panel_show(id, false);
            break;
        }
        case kHScriptAct: plugins().script_panel_act(panel_script_id_, arg); break;
        case kHScriptButton: plugins().script_toolbar_click(static_cast<u32>(arg)); break;
        case kHDockHide: command_by_title("Show or hide the terminal"); break;
        case kHDockNew: command_by_title("New terminal"); break;
        case kHMenuRow:
            studio_choose(arg);
            break;
        case kHMenuFoot:
            if (s.menu == 1) {
                s.menu = 0;
                command_by_title("Edit the run configurations");
            } else {
                s.menu = 0;
                s.targets_root = "\x01";
                lab_rescan();
            }
            break;
        default: break;
    }
    return true;
}

// ---------------------------------------------------------------- a split's tab bar

void App::studio_tabs(FrameDesc& fd, bool focused, bool keys) {
    (void)fd, (void)focused;
    if (!studio_) return;
    Studio& s = *studio_;
    UiPaint& ui = s.ui;
    const Chrome& c = s.ink;
    TabBar& t = *pane_->bar;
    const int bar = std::min(tabs_px(), pane_->y1 - pane_->y0), cw = font_->cell_w(), pad_x = look().edge;
    const int x0 = pane_->x0, y0 = pane_->y0, x1 = pane_->x1;
    const bool dock = pane_ == dock_pane();
    ui.over_popups();
    ui.clip(x0, y0, x1, y0 + bar);
    ui.rect(x0, y0 + bar - std::max(1, pt(1)), x1 - x0, std::max(1, pt(1)), c.line);
    const std::vector<std::string> labels = tab_labels(*pane_);
    auto col_x = [&](int col) { return x0 + pad_x + (col - t.scroll) * cw; };
    ui.clip(x0, y0, x1 - (dock ? pt(64) : 0), y0 + bar);
    for (size_t i = 0; i < pane_->docs.size() && i < t.spans.size(); ++i) {
        const TabBar::Span& sp = t.spans[i];
        const int a = col_x(sp.x0), b = col_x(sp.x1);
        if (b <= x0 || a >= x1) continue;
        const Doc& d = *pane_->docs[i];
        const bool front = i == pane_->tab, under = static_cast<int>(i) == t.hover;
        if (front) {
            ui.rect(a, y0, b - a, bar - std::max(1, pt(1)), c.bg);
            ui.rect(a, y0, b - a, pt(2), keys ? c.accent : c.faint);  // (the tab in front: a rule along its top, in the accent while its split has the keys)
        } else if (under) {
            ui.rect(a, y0 + pt(3), b - a, bar - pt(6), c.hover, pt(5));
        }
        // Its kind's icon, in its file's colour.
        UiIcon icon = UiIcon::kFile;
        const float* ink = c.muted;
        const std::string& name = d.title.empty() ? d.ed.path : d.title;
        if (d.term) {
            const bool built = name.find("Build") != std::string::npos || name.find("build") != std::string::npos || name.find("make") != std::string::npos;
            icon = built ? UiIcon::kHammer : UiIcon::kTerminal;
            ink = built ? c.blue : c.green;
        } else if (d.wave) {
            icon = UiIcon::kWave, ink = c.purple;
        } else if (d.prof || d.trace) {
            icon = UiIcon::kChart, ink = c.amber;
        } else if (d.gitview || d.merge) {
            icon = UiIcon::kBranch, ink = c.purple;
        } else {
            ink = theme_.palette[file_icon(std::string_view(name).substr(name.find_last_of('/') + 1), false, false).ink];
        }
        const int is = pt(14);
        // A tab on another machine: that machine's colour in a rule along
        // its foot (remote.host_colors).
        if (float rgb[4] = {0, 0, 0, 1}; remote().host_rgb(RemoteFeature::doc_host(d), rgb)) ui.rect(a + pt(4), y0 + bar - pt(3), b - a - pt(8), pt(2), rgb, static_cast<float>(pt(1)));
        ui.icon(icon, col_x(sp.x0 + 1), y0 + (bar - is) / 2, is, ink);
        ui.text(col_x(sp.x0 + 4) - cw / 2, y0, bar, labels[i], 12.5f, front && keys ? c.text : front ? c.text : c.muted, false);
        const int mx = col_x(sp.mark) + cw / 2;
        if (d.ed.modified() && !under) {
            ui.icon(UiIcon::kDot, mx - pt(5), y0 + (bar - pt(10)) / 2, pt(10), c.accent);
        } else if (front || under) {
            ui.icon(UiIcon::kClose, mx - pt(6), y0 + (bar - pt(12)) / 2, pt(12), c.muted);
        }
    }
    // The "+" after the last tab.
    {
        const int px = col_x(t.plus) + cw / 2;
        if (t.hover == static_cast<int>(t.spans.size())) ui.rect(px - pt(11), y0 + (bar - pt(22)) / 2, pt(22), pt(22), c.hover, pt(5));
        ui.icon(UiIcon::kPlus, px - pt(6), y0 + (bar - pt(12)) / 2, pt(12), c.muted);
    }
    ui.unclip();
}

std::string App::studio_dump() {
    if (!studio_) return "no studio";
    Studio& s = *studio_;
    std::string out = "task: " + build_chosen() + " | target: " + (s.target < s.targets.size() ? s.targets[s.target].name : "-") + " | targets:";
    for (const FoundTarget& f : s.targets) out += " " + f.name;
    // (Where to click, in window coordinates as a script's click: takes:
    // the chooser's halves, and the open menu's rows.)
    auto mid = [&](const Studio::Spot& sp) {
        return std::to_string(std::lround((sp.x0 + sp.x1) / 2 / density_)) + "," + std::to_string(std::lround((sp.y0 + sp.y1) / 2 / density_));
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
std::string App::ui_cut_dump() {
    std::string out;
    if (ui_)
        for (const std::string& t : ui_->cut()) out += (out.empty() ? "" : " | ") + t;
    return out.empty() ? "none cut" : out;
}

std::string App::layout_dump() {
    auto w = [&](int px) { return std::to_string(static_cast<int>(std::lround(px / density_))); };
    std::string out = "window " + w(px_w_) + "x" + w(px_h_) + " | toolbar 0-" + w(toolbar_px()) + " | strip 0-" + w(strip_px()) + " | right " + w(px_w_ - right_px()) + "-" + w(px_w_) +
                      " | panel " + (panel_px() > 0 ? w(panel_x0()) + "-" + w(panel_x0() + panel_px()) + " from " + w(panel_y0()) : std::string("none"));
    for (const std::unique_ptr<Pane>& up : panes_) {
        const Pane& p = *up;
        out += "\n" + std::string(&p == pane_ ? "*" : "") + "split " + w(p.x0) + "," + w(p.y0) + "-" + w(p.x1) + "," + w(p.y1) + " text " + w(p.text_x) + "," + w(p.text_y);
        out += " cell " + std::to_string(pane_font(p).cell_w()) + "x" + std::to_string(pane_font(p).cell_h());  // (its text's cell, in pixels: a zoomed split's own)
        const int bar = tabs_px() ? std::min(tabs_px(), p.y1 - p.y0) : 0;
        if (bar && p.bar) {
            const TabBar& t = *p.bar;
            const int cw = font_->cell_w(), pad_x = studio_on() ? look().edge : 0;
            auto col_x = [&](int col) { return p.x0 + pad_x + (col - t.scroll) * cw; };
            out += " bar " + w(p.y0) + "-" + w(p.y0 + bar) + " tabs";
            const std::vector<std::string> labels = tab_labels(p);
            for (size_t i = 0; i < t.spans.size() && i < labels.size(); ++i)  // (each tab's left and right edges, and its close mark's middle)
                out += " " + labels[i] + "@" + w(col_x(t.spans[i].x0)) + "-" + w(col_x(t.spans[i].x1)) + "~" + w(col_x(t.spans[i].mark) + cw / 2);
            out += " +@" + w(col_x(t.plus) + cw / 2);
        }
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0, lp = 0;
        double top = 0;
        if (minimap_place(p, &x0, &y0, &x1, &y1, &top, &lp)) out += " map " + w(x0) + "," + w(y0) + "-" + w(x1) + "," + w(y1);
    }
    return out;
}

}  // namespace blit

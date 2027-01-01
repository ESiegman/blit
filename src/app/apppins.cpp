// The Pins tab (native-fpga.md 10, pins.hpp): the top module's ports, a
// row a bit, with what the project's constraint files set for each (pin,
// I/O standard, bank, drive, slew, and the line that set its pin), the
// checks as problems (in the Problems tab too), and the part's package as
// a grid of balls (a BGA's rows and columns; another package's pins a
// list), each a cell: a port's initial where one is assigned, a dot where
// a user I/O is free, + and - for power and ground, coloured by bank.
// Enter on a port goes to the line that set its pin; `a` on a port chooses
// it to assign (and on a ball asks for the port), and Enter on a ball then puts it there (the constraint
// line changed, or added, in the editor's buffer: one undo, in the diff).
// h j k l (and the arrows) move over the balls; the line under the grid
// says what the ball at the cursor is. The package is the part's
// package_pins.csv in blit's cache (prjxray-db's form): a 7-series part's
// fetched from prjxray-db (f4pga's, on GitHub) the first time the part is
// shown, any part's read from Vivado's Tcl session ("Read the part's pins
// from Vivado"). BLIT_PRJXRAY_URL names another prjxray-db (the tests: a
// file:// one).
#include <SDL3/SDL.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>
#include <memory>
#include <set>

#include "apppins.hpp"
#include "doc.hpp"
#include "grid.hpp"
#include "builds.hpp"
#include "lsp.hpp"
#include "build.hpp"
#include "buildscan.hpp"
#include "constraints.hpp"
#include "filelist.hpp"
#include "fsio.hpp"
#include "hdlindex.hpp"
#include "pins.hpp"
#include "project.hpp"
#include "remote.hpp"
#include "simrun.hpp"
#include "strutil.hpp"
#include "taskrunner.hpp"
#include "tclsession.hpp"
#include "vim.hpp"
#include "webget.hpp"

namespace blit {

namespace {

// ("xc7a35t...", an automotive "xa..." or a defence-grade "xq...": the parts Vivado and prjxray-db have.)
bool amd_part(std::string_view part) { return part.starts_with("xc") || part.starts_with("xa") || part.starts_with("xq"); }

// The part the project builds for: the first Xilinx part name in its
// Vivado project, its Tcl scripts or its tasks ("xc7a35tcpg236-1").
std::string part_in(std::string_view text) {
    for (size_t at = text.find("xc"); at != std::string_view::npos; at = text.find("xc", at + 2)) {
        if (at > 0 && (std::isalnum(static_cast<unsigned char>(text[at - 1])) || text[at - 1] == '_')) continue;
        size_t e = at;
        while (e < text.size() && (std::isalnum(static_cast<unsigned char>(text[e])) || text[e] == '-')) ++e;
        const std::string_view w = text.substr(at, e - at);
        // (a digit just after the "xc": xc7a35t, xcvu9p, xczu3eg)
        const bool digit = std::ranges::any_of(w.substr(2, 3), [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; });
        if (w.size() >= 10 && w.find('-') != std::string_view::npos && digit) return std::string(w);
    }
    return {};
}

// A file's name without its folder and its ending.
std::string stem_of(std::string_view path) {
    path.remove_prefix(path.rfind('/') + 1);  // (none: from the start)
    return std::string(path.substr(0, path.rfind('.')));
}

bool part_file(std::string_view name) { return name.ends_with(".xpr") || name.ends_with(".tcl") || name == "tasks.json" || name == "Makefile"; }

constexpr u8 kStyleBank = 10;  // (styles 10 to 17: the banks' colours)
// (Inks a theme always has: the syntax's are set only as a file on show uses them.)
constexpr u32 kBankInks[] = {kInkAccent, kInkAdded, kInkDiagnostic + 1, kInkChanged, kInkDiagnostic + 3, kInkDiagnostic + 2, kInkMuted, 0};

}  // namespace

std::string fpga_project_part(const std::string& root) {
    std::string text;
    if (is_remote(root)) return {};
    if (fs_read(root + "/.blit/tasks.json", &text, 1u << 20))
        if (std::string p = part_in(text); !p.empty()) return p;
    for (const std::string& f : files_under(root, {".xpr", ".tcl", "Makefile"}, 3, 32))
        if (fs_read(f, &text, 4u << 20))
            if (std::string p = part_in(text); !p.empty()) return p;
    // (Another maker's, as the run configuration has it.)
    if (fs_read(root + "/.blit/run.json", &text, 1u << 20))
        for (const FpgaBoard& b : fpga_boards())
            if (text.find("\"" + b.part + "\"") != std::string::npos) return b.part;
    return {};
}

// A board's element drawn in the tab: its pin, its silkscreen name, where.
struct PinCell {
    std::string pin, label;
    u64 line = 0;
    u32 col = 0;
};

struct PinsFeature::PinsUi {
    u64 doc = 0, problems_id = 0;
    std::string top, part, root;
    std::vector<std::string> files;  // the constraint files read
    std::vector<PinSetting> settings;
    std::vector<PackagePin> package;
    std::vector<PinRow> rows;
    std::vector<PinProblem> problems;
    // (the tab's lines: a port's row, a ball's line of the grid)
    u64 first_row = 0, grid_line = 0, info_line = 0;
    u32 grid_rows = 0, grid_cols = 0;
    std::map<std::pair<u32, u32>, size_t> balls;  // (row, col) to the package's pin
    std::vector<u32> marks;  // (each cell's mark's byte in its line, row by row: a free pin's dot is two bytes)
    u64 mark_at(u32 row, u32 col) const { return marks[static_cast<size_t>(row) * grid_cols + col]; }
    // The board the project is for (its run configuration's, its constraint
    // file's name, else the first with its part), drawn above the package:
    // each element a cell (u.cells), by the line it is on and its column.
    const FpgaBoard* board = nullptr;
    std::vector<PinCell> cells;
    std::string chosen;  // the port chosen to assign
    bool asking = false;
    std::string fetching;          // the part whose pins are being fetched from prjxray-db
    std::set<std::string> fetched;  // (the parts asked for this time blit runs: once each)
};

void PinsFeature::show() {
    if (hdl_tools_.hdl_wait_far([this] { show(); })) return;
    std::string why;
    if (!prepare(&why)) return status_.notify(why, 1);
    PinsUi& u = *pinsui_;
    if (u.doc && panels_.tab_open(u.doc)) {
        docs_.show_doc(u.doc);
    } else {
        Doc* d = panels_.view_open(&u.doc, "Pins");
        d->no_numbers = true;
    }
    read_all();
    if (u.package.empty() && !u.part.empty() && !u.fetched.contains(u.part)) fetch(u.part);
    fill(-1);
}

// A constraint file opened or saved (an .xdc, .sdc, .pcf...): the checks
// made again, in the Problems tab (and the Pins tab, if it is open), as
// "Show the pins" makes them. A working folder on this machine's alone
// (another's are looked through when the Pins tab is shown).
void PinsFeature::saved(const std::string& path) {
    if (!pins_constraint_file(path)) return;
    const std::string* root = workspace_.open_folder();
    if (!root || is_remote(*root) || !full_path(path).starts_with(*root + "/")) return;
    if (hdl_tools_.hdl_wait_far([this, path] { saved(path); })) return;
    std::string why;
    if (!prepare(&why)) return;
    read_all();
    if (panels_.tab_open(pinsui_->doc)) fill(-1);
}

// The top, the constraint files and the part, looked for under the
// working folder. False (and why) where there is no design to check.
bool PinsFeature::prepare(std::string* why) {
    if (!pinsui_) pinsui_ = std::make_shared<PinsUi>();
    PinsUi& u = *pinsui_;
    const std::string* root = workspace_.open_folder();
    if (!root) return *why = "Open a folder first", false;
    u.root = *root;
    const std::shared_ptr<const HdlIndex> ix = hdl_tools_.hdl_index_now();
    if (!ix || ix->modules.empty()) return *why = "No Verilog sources found: no file list (files.f) in the working folder", false;
    std::string list;
    const std::shared_ptr<const FileList> fl = hdl_tools_.hdl_project_list(&list);
    u.top = hdl_design_top(*ix, fl ? fl->top : std::string());
    if (!ix->modules.contains(u.top)) return *why = "The top, " + u.top + ", is not in the sources", false;
    // (the constraint files, and the part, under the working folder)
    std::vector<SimDump> found, parts, cores;
    std::string host, there;
    if (split_remote(u.root, &host, &there)) {
        std::string out;
        if (fs_run(u.root, files_written_command(-1, {"*.xdc", "*.sdc", "*.pcf", "*.lpf", "*.pdc", "*.fdc", "*.ldc", "*.cst", "*.qsf"}), &out, 20'000)) found = sim_find_read(out, -1);
        if (fs_run(u.root, files_written_command(-1, {"*.xpr", "*.tcl", "Makefile"}), &out, 20'000)) parts = sim_find_read(out, -1);
        if (fs_run(u.root, files_written_command(-1, {"*.xci"}), &out, 20'000)) cores = sim_find_read(out, -1);
    } else {
        found = files_written_here(u.root, 0, pins_constraint_file);
        parts = files_written_here(u.root, 0, part_file);
        cores = files_written_here(u.root, 0, pins_core_file);
    }
    std::vector<std::string> core_files;
    for (const SimDump& c : cores) core_files.push_back(u.root + "/" + c.path);
    u.files.clear();
    for (const SimDump& f : found) u.files.push_back(u.root + "/" + f.path);
    u.files = pins_project_files(std::move(u.files), core_files);
    std::ranges::sort(u.files);
    u.part.clear();
    {
        std::string text;
        if (fs_read(u.root + "/.blit/tasks.json", &text, 1u << 20)) u.part = part_in(text);
        for (size_t k = 0; k < parts.size() && u.part.empty() && k < 32; ++k)
            if (fs_read(u.root + "/" + parts[k].path, &text, 4u << 20)) u.part = part_in(text);
    }
    u.board = nullptr;
    {
        std::string run;
        fs_read(u.root + "/.blit/run.json", &run, 1u << 20);
        for (const FpgaBoard& b : fpga_boards())
            for (const std::string& f : u.files)  // (made for it by New project: its part, and its file)
                if (!u.board && run.find("\"" + b.part + "\"") != std::string::npos && stem_of(f) == b.file) u.board = &b;
        for (const FpgaBoard& b : fpga_boards())
            if (!u.board && !b.ofl.empty() && run.find("\"" + b.ofl + "\"") != std::string::npos) u.board = &b;
        for (const FpgaBoard& b : fpga_boards())
            for (const std::string& f : u.files)
                if (!u.board && stem_of(f) == b.file && b.part == u.part) u.board = &b;
        // (Else as the constraint files say it, in their names or their first comments.)
        for (const std::string& f : u.files) {
            std::string text;
            if (u.board || !fs_read(f, &text, 8u << 20)) continue;
            const FpgaBoard* b = fpga_board_in(stem_of(f), text);
            if (b && b->mhz && (u.part.empty() || b->part == u.part)) u.board = b;
        }
        for (const FpgaBoard& b : fpga_boards())
            if (!u.board && b.mhz && b.part == u.part) u.board = &b;
        if (u.board && u.part.empty()) u.part = u.board->part;
    }
    return true;
}

// The board's elements, a group a line, as its silkscreen names them: the
// LEDs and switches the highest first, as they sit on the board.
static std::vector<std::pair<std::string, std::vector<std::pair<std::string, std::string>>>> board_groups(const FpgaBoard& b) {
    std::vector<std::pair<std::string, std::vector<std::pair<std::string, std::string>>>> g;
    auto add = [&](const std::string& title, const FpgaBus& of, auto label, bool reverse) {
        const std::vector<FpgaPin>& pins = of.pins;
        if (pins.empty()) return;
        std::vector<std::pair<std::string, std::string>> one;
        for (size_t i = 0; i < pins.size(); ++i) {
            one.emplace_back(pins[i].ball, label(i));
        }
        if (reverse) std::ranges::reverse(one);
        g.emplace_back(title, std::move(one));
    };
    auto n = [](const char* pre) { return [pre](size_t i) { return pre + std::to_string(i); }; };
    add("LEDs", b.led, n("LD"), true);
    add("Switches", b.sw, n("SW"), true);
    static const char* const kFive[] = {"BTNC", "BTNU", "BTNL", "BTNR", "BTND"};
    add("Buttons", b.btn, [&](size_t i) { return b.cross ? std::string(kFive[i]) : "BTN" + std::to_string(i); }, false);
    if (!b.seg.empty()) {
        FpgaBus pins = b.seg;
        pins.pins.push_back(b.dp);
        add("7-segment", pins, [](size_t i) { return i < 7 ? std::string("C") + static_cast<char>('A' + i) : std::string("DP"); }, false);
        add("Digits", b.an, n("AN"), true);
    }
    for (size_t d = b.hex.size(); d-- > 0;) add("Digit " + std::to_string(d), b.hex[d], [](size_t i) { return i < 7 ? std::string("S") + static_cast<char>('A' + i) : std::string("DP"); }, false);
    if (!b.uart_rx.ball.empty()) add("UART", FpgaBus{{b.uart_rx, b.uart_tx}, false}, [](size_t i) { return std::string(i ? "TX" : "RX"); }, false);
    if (!b.vga_r.empty()) {
        FpgaBus pins = b.vga_r;
        const size_t wide = pins.size();  // (each colour's)
        pins.pins.insert(pins.pins.end(), b.vga_g.pins.begin(), b.vga_g.pins.end());
        pins.pins.insert(pins.pins.end(), b.vga_b.pins.begin(), b.vga_b.pins.end());
        pins.pins.push_back(b.vga_hs), pins.pins.push_back(b.vga_vs);
        add("VGA", pins, [wide](size_t i) { return i < 3 * wide ? std::string(1, "RGB"[i / wide]) + std::to_string(i % wide) : std::string(i == 3 * wide ? "HS" : "VS"); }, false);
    }
    const std::string pm = b.pmod_name;
    add("Pmod " + pm, b.pmod, [pm](size_t i) { return pm + std::to_string(i < 4 ? i + 1 : i + 3); }, false);
    return g;
}

// A 7-series part's package_pins.csv from prjxray-db, into blit's cache
// (the part's own speed grade, or another's: the pins are the same).
void PinsFeature::fetch(const std::string& part) {
    const std::vector<std::string> paths = pins_prjxray_paths(part);
    if (paths.empty() || !pinsui_) return;
    pinsui_->fetched.insert(part);
    pinsui_->fetching = part;
    const char* own = std::getenv("BLIT_PRJXRAY_URL");
    const std::string base = own && *own ? own : "https://raw.githubusercontent.com/f4pga/prjxray-db/master";
    std::vector<std::string> urls;
    for (const std::string& p : paths) urls.push_back(base + "/" + p);
    tasks_.job([this, part, urls](std::stop_token stop) -> std::function<void()> {
        std::string csv, why;
        size_t n = 0;
        for (const std::string& u : urls)  // (another speed grade's where the part's own is not there)
            if (web_text({.what = "FPGA pin database", .url = u, .protocols = "=https,file"}, &csv, &why, stop) || stop.stop_requested()) break;
        if (!csv.empty() && (n = pins_package_csv(csv).size()) == 0) why = "what it sent is no table of pins";
        const std::string dir = cache_dir() + "/parts";
        std::string failed;
        if (n && (!fs_mkdirs(dir, &failed) || !fs_write(dir + "/" + part + ".csv", csv, &failed))) n = 0;
        else if (!n) failed = "Could not fetch " + part + "'s pins from prjxray-db" + (why.empty() ? "" : ": " + why);
        return [this, part, n, failed] {
            if (!pinsui_) return;
            pinsui_->fetching.clear();
            if (!n) status_.notify(failed, 1);
            else status_.notify(part + ": " + std::to_string(n) + " pins, from prjxray-db");
            if (panels_.tab_open(pinsui_->doc)) {
                read_all();
                fill(-1);
            }
        };
    });
}

// The constraints (an open file's text as it is in its tab) and the package read again; the rows and the checks made.
void PinsFeature::read_all() {
    PinsUi& u = *pinsui_;
    u.settings.clear();
    for (const std::string& f : u.files) {
        std::string text;
        bool open = false;
        for (Doc* d : docs_.open_docs())
            if (!d->loading && !d->ed.path.empty() && full_path(d->ed.path) == f) text = d->ed.buf.text(0, d->ed.buf.size()), open = true;
        if (!open && !fs_read(f, &text, 8u << 20)) continue;
        for (PinSetting& s : pins_read(f, text)) u.settings.push_back(std::move(s));
    }
    u.package.clear();
    if (!u.part.empty()) {
        std::string text;
        if (fs_read(cache_dir() + "/parts/" + u.part + ".csv", &text, 8u << 20)) u.package = pins_package_csv(text);
    }
    const std::shared_ptr<const HdlIndex> ix = hdl_tools_.hdl_index_now();
    std::vector<PinPort> ports;
    const HdlModule* m = nullptr;
    if (ix)
        if (const auto it = ix->modules.find(u.top); it != ix->modules.end()) m = &it->second;
    if (m && m->vhdl) pins_of_vhdl(&u.settings);
    if (m)
        for (const HdlPort& p : m->ports)
            for (PinPort& b : pins_of_port(*m, p, u.settings)) ports.push_back(std::move(b));
    u.rows = pins_rows(ports, u.settings, u.package);
    u.problems = pins_check(u.top, u.rows, u.settings, u.package);
    // (as problems: those with no line at the port's declaration)
    std::vector<BuildProblem> found;
    for (const PinProblem& p : u.problems) {
        BuildProblem b;
        b.path = p.file, b.line = std::max<u32>(1, p.line), b.severity = p.warning ? 2 : 1, b.message = p.message;
        if (b.path.empty() && m) {
            const std::string name = p.message.substr(0, p.message.find_first_of(" ["));
            const auto s = m->signals.find(name);
            const HdlPlace& at = s != m->signals.end() ? s->second : m->at;
            b.path = at.file, b.line = std::max<u32>(1, at.line), b.col = at.col;
        }
        if (!b.path.empty()) found.push_back(std::move(b));
    }
    if (u.problems_id) build_.forget_problems(u.problems_id);
    panels_.problems(&u.problems_id, "Pins: " + u.top, std::move(found));
}

void PinsFeature::fill(i64 line) {
    PinsUi& u = *pinsui_;
    Doc* d = docs_.find_doc(u.doc);
    if (!d) return;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    auto add = [&](std::string_view s, u8 st) {
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(st);
        text += s;
    };
    u64 lines = 0;
    auto nl = [&] {
        add("\n", 0);
        ++lines;
    };
    auto pad = [](std::string s, size_t w) {
        if (s.size() < w) s += std::string(w - s.size(), ' ');
        return s + " ";
    };
    d->title = "Pins: " + u.top + (u.part.empty() ? std::string() : " \xC2\xB7 " + u.part);
    std::map<std::string, u8> bank_style;
    auto bank_of = [&](const std::string& bank) -> u8 {
        if (bank.empty()) return 4;
        const auto [it, fresh] = bank_style.try_emplace(bank, static_cast<u8>(kStyleBank + bank_style.size() % 8));
        return it->second;
    };
    for (const PackagePin& p : u.package) bank_of(p.bank);
    size_t wide = 4;
    for (const PinRow& r : u.rows) wide = std::max(wide, r.port.name.size());
    std::string cfile;
    add(pad("Port", wide) + pad("Dir", 3) + pad("Pin", 5) + pad("I/O standard", 12) + pad("Bank", 4) + pad("Drive", 5) + pad("Slew", 4) + "Set at", 4);
    nl();
    u.first_row = lines;
    for (const PinRow& r : u.rows) {
        const bool chosen = r.port.name == u.chosen;
        add(pad(r.port.name, wide), chosen ? 3 : 0);
        add(pad(r.port.dir == "input" ? "in" : r.port.dir == "output" ? "out" : "io", 3), 4);
        add(pad(r.pin.empty() ? "-" : r.pin, 5), r.pin.empty() ? 2 : 0);
        add(pad(r.iostd, 12) + pad(r.bank, 4), r.bank.empty() ? 0 : bank_of(r.bank));
        add(pad(r.drive, 5) + pad(r.slew, 4), 0);
        add(r.file.empty() ? std::string() : r.file.substr(r.file.rfind('/') + 1) + ":" + std::to_string(r.line), 4);
        nl();
    }
    if (u.rows.empty()) {
        add("No ports in " + u.top, 4);
        nl();
    }
    nl();
    if (u.problems.empty()) {
        add(u.files.empty() ? "No constraint files (.xdc, .pcf, .lpf, .pdc, .cst, .qsf) in the working folder" : "No problems", 4);
        nl();
    }
    for (const PinProblem& p : u.problems) {
        add(p.message, p.warning ? 0 : 2);
        if (!p.file.empty()) add("  " + p.file.substr(p.file.rfind('/') + 1) + ":" + std::to_string(p.line), 4);
        nl();
    }
    nl();
    // The board: a line a group of its elements, each a cell (a port's
    // initial where one is on its pin, else a dot), as the package's balls are.
    u.cells.clear();
    if (u.board) {
        std::map<std::string, const PinRow*> by_pin;
        for (const PinRow& r : u.rows)
            if (!r.pin.empty()) by_pin.try_emplace(r.pin, &r);
        add(std::string(u.board->name) + (u.chosen.empty() ? std::string() : " \xC2\xB7 choosing a pin for " + u.chosen), u.chosen.empty() ? 4 : 3);
        nl();
        for (const auto& [title, elems] : board_groups(*u.board)) {
            add(pad("  " + title, 11), 4);
            for (size_t i = 0; i < elems.size(); ++i) {
                const auto o = by_pin.find(elems[i].first);
                add(" ", 0);
                const size_t nl_at = text.rfind('\n');
                u.cells.push_back({elems[i].first, elems[i].second, lines, static_cast<u32>(text.size() - (nl_at == std::string::npos ? 0 : nl_at + 1))});  // (its byte in the line: a dot is two)
                add(o != by_pin.end() ? std::string(1, o->second->port.name[0]) : std::string("\xC2\xB7"), o != by_pin.end() ? 3 : 0);
            }
            nl();
        }
        nl();
    }
    // The package: a BGA's grid, rows lettered, columns numbered.
    u.balls.clear(), u.marks.clear();
    u.grid_rows = u.grid_cols = 0;
    u.grid_line = u.info_line = 0;
    std::map<std::string, const PinRow*> on;
    for (const PinRow& r : u.rows)
        if (!r.pin.empty()) on.try_emplace(r.pin, &r);
    for (size_t k = 0; k < u.package.size(); ++k) {
        u32 row = 0, col = 0;
        if (!pins_ball(u.package[k].pin, &row, &col)) continue;
        u.balls[{row, col}] = k;
        u.grid_rows = std::max(u.grid_rows, row + 1), u.grid_cols = std::max(u.grid_cols, col + 1);
    }
    if (u.package.empty()) {
        add(u.part.empty()                ? "No part found (a Vivado project, a Tcl script or a task that names one)"
            : !amd_part(u.part)           ? "(The package is drawn for AMD's parts alone)"
            : u.fetching == u.part        ? "Fetching " + u.part + "'s pins from prjxray-db\xE2\x80\xA6"
                                          : "No package for " + u.part + ": Read the part's pins from Vivado",
            4);
        nl();
    } else if (u.balls.empty()) {
        add(u.part + ": " + std::to_string(u.package.size()) + " pins", 4);
        nl();
    } else {
        add(u.part + (u.chosen.empty() ? std::string() : " \xC2\xB7 choosing a ball for " + u.chosen), u.chosen.empty() ? 4 : 3);
        nl();
        // (columns two cells wide: from 10 on, the tens on a line above the units, so that numbers do not run together)
        if (u.grid_cols >= 10) {
            std::string tens = "    ";
            for (u32 c = 0; c < u.grid_cols; ++c) tens += c + 1 >= 10 ? " " + std::to_string((c + 1) / 10 % 10) : std::string("  ");
            add(tens, 4);
            nl();
        }
        std::string head = "    ";
        for (u32 c = 0; c < u.grid_cols; ++c) head += " " + std::to_string((c + 1) % 10);
        add(head, 4);
        nl();
        u.grid_line = lines;
        for (u32 r = 0; r < u.grid_rows; ++r) {
            const std::string name = pins_row_name(r);
            add(std::string(3 - std::min<size_t>(3, name.size()), ' ') + name + " ", 4);
            const size_t row_at = text.rfind('\n') + 1;
            for (u32 c = 0; c < u.grid_cols; ++c) {
                u.marks.push_back(static_cast<u32>(text.size() - row_at) + 1);  // (after its space)
                const auto it = u.balls.find({r, c});
                if (it == u.balls.end()) {
                    add("  ", 0);
                    continue;
                }
                const PackagePin& p = u.package[it->second];
                const auto o = on.find(p.pin);
                std::string mark = o != on.end() ? std::string(1, o->second->port.name[0]) : p.user() ? "\xC2\xB7" : p.function.starts_with("GND") ? "-" : p.function.starts_with("VCC") ? "+" : "o";
                add(" ", 0);
                add(mark, o != on.end() ? 3 : bank_of(p.bank));
            }
            nl();
        }
        // (What the marks mean: a port's first letter on its ball, a free
        // user pin, power, ground, another; a free pin coloured by its bank.)
        add("    a port's initial: on it  \xC2\xB7 free I/O (by bank)  o other  + power  - ground", 4);
        nl();
        nl();
        u.info_line = lines;
        add(" ", 4);  // (what the ball at the cursor is: pins_info)
    }
    if (!u.info_line && !u.cells.empty()) {
        nl();
        u.info_line = lines;
        add(" ", 4);  // (what the board's element at the cursor is)
    }
    for (u8 k = 0; k < 8; ++k) d->style_bits[kStyleBank + k] = kBankInks[k] << kCellInkShift;
    d->style_bits[2] = kInkDiagnostic << kCellInkShift;
    panels_.view_fill(d->id, std::move(text), std::move(off), std::move(style), line, 0);
    info();
}

// The ball at the cursor (in the grid), or none.
bool PinsFeature::ball_here(u32* row, u32* col) {
    const PinsUi& u = *pinsui_;
    const Doc* d = docs_.find_doc(u.doc);
    if (!d || !u.grid_line) return false;
    const u64 at = d->ed.cursor(), line = d->ed.buf.line_of(at), c = at - d->ed.buf.line_start(line);
    if (line < u.grid_line || line >= u.grid_line + u.grid_rows || at >= d->ed.line_end(line)) return false;
    // (The last cell that starts, with the space before its mark, at the cursor or before it.)
    const u32 r = static_cast<u32>(line - u.grid_line);
    u32 k = 0;
    while (k < u.grid_cols && u.mark_at(r, k) <= c + 1) ++k;
    if (!k) return false;
    *row = r, *col = k - 1;
    return true;
}

// The board's element at a place in the tab (its cell, or the space before it), or null.
const PinCell* PinsFeature::cell_at(u64 off) {
    const PinsUi& u = *pinsui_;
    const Doc* d = docs_.find_doc(u.doc);
    if (!d || u.cells.empty()) return nullptr;
    const u64 line = d->ed.buf.line_of(off), c = off - d->ed.buf.line_start(line);
    for (const PinCell& cell : u.cells)
        if (cell.line == line && (c == cell.col || c + 1 == cell.col)) return &cell;
    return nullptr;
}

// The line under the grid: what the ball (or the board's element) at the cursor is.
void PinsFeature::info() {
    PinsUi& u = *pinsui_;
    Doc* d = docs_.find_doc(u.doc);
    if (!d || !u.info_line || u.info_line >= d->ed.buf.line_count()) return;
    std::string s = " ";
    u32 r = 0, c = 0;
    if (const PinCell* cell = cell_at(d->ed.cursor())) {
        s = cell->label + " \xC2\xB7 " + cell->pin;
        for (const PinRow& row : u.rows)
            if (row.pin == cell->pin) s += " \xC2\xB7 " + row.port.name;
    } else if (ball_here(&r, &c)) {
        if (const auto it = u.balls.find({r, c}); it != u.balls.end()) {
            const PackagePin& p = u.package[it->second];
            s = p.pin + " \xC2\xB7 " + p.function + (p.bank.empty() ? std::string() : " \xC2\xB7 bank " + p.bank);
            for (const PinRow& row : u.rows)
                if (row.pin == p.pin) s += " \xC2\xB7 " + row.port.name;
        } else {
            s = pins_row_name(r) + std::to_string(c + 1) + ": no ball";
        }
    }
    Editor& ed = d->ed;
    const u64 cur = ed.cursor(), start = ed.buf.line_start(u.info_line);
    ed.replace(start, ed.line_end(u.info_line), s);
    ed.mark_saved();
    ed.move_to(std::min<u64>(cur, ed.buf.size()), false);
    if (d->marks) d->marks->end = ed.buf.size();
    status_.redraw();
}

bool PinsFeature::is_tab(const Doc& d) const { return pinsui_ && pinsui_->doc && d.id == pinsui_->doc; }

// The chosen port put on the ball at the cursor: its pin's line changed (or one added) in its constraint file's tab.
void PinsFeature::assign_here(std::string pin, std::string port, bool asked) {
    PinsUi& u = *pinsui_;
    if (port.empty()) port = std::exchange(u.chosen, {});
    const auto r = std::ranges::find_if(u.rows, [&](const PinRow& x) { return x.port.name == port; });
    // (A pin another port is on already: asked first, to swap them or put
    // this one there too, as one Enter is easily on the wrong ball.)
    if (const auto other = std::ranges::find_if(u.rows, [&](const PinRow& x) { return x.pin == pin && x.port.name != port; }); !asked && other != u.rows.end()) {
        const std::string had = r != u.rows.end() ? r->pin : std::string(), them = other->port.name;
        std::vector<std::string> items;
        if (!had.empty()) items.push_back("Swap them: " + them + " to " + had);
        items.push_back("Put " + port + " on " + pin + " anyway (both on it)");
        items.push_back("Leave it");
        const bool swap = !had.empty();
        status_.choose(pin + " has " + them + " on it", std::move(items), [this, pin, port, had, them, swap](int i) {
            if (i < 0 || (swap && i == 2) || (!swap && i == 1)) return;
            assign_here(pin, port, true);
            if (swap && i == 0) assign_here(had, them, true);
        });
        return;
    }
    std::string file = r != u.rows.end() ? r->file : std::string();
    if (file.empty() && !u.files.empty()) file = u.files.front();
    if (file.empty()) return status_.notify("No constraint file to put it in: add an .xdc (or .pcf, .lpf, .pdc, .cst, .qsf) to the project", 1);
    const u64 keep = docs_.front_id();
    if (!docs_.open_file(file.c_str(), true)) return;
    Doc* d = docs_.front_doc();
    Editor& ed = d->ed;
    const PinEdit e = pins_assign(file, ed.buf.text(0, ed.buf.size()), port, pin);
    if (e.line && e.line <= ed.buf.line_count()) {
        const u64 l = e.line - 1;
        ed.replace(ed.buf.line_start(l), ed.line_end(l), e.text);
        ed.move_to(ed.buf.line_start(l), false);
    } else {
        const u64 end = ed.buf.size();
        const bool nl = end > 0 && ed.buf.text(end - 1, 1) != "\n";
        ed.replace(end, end, (nl ? "\n" : "") + e.text + "\n");
        ed.move_to(ed.buf.line_start(ed.buf.line_of(ed.buf.size() - 1)), false);
    }
    docs_.cursor_shown();
    // (the Pins tab again, with the keyboard)
    docs_.show_doc(panels_.tab_open(u.doc) ? u.doc : keep);
    read_all();
    fill(-1);
    status_.notify(port + " on " + pin + " in " + file.substr(file.rfind('/') + 1));
}

// A pin of the package, or a board's element, given a port: the one chosen, else one asked for.
void PinsFeature::assign_at(const std::string& pin) {
    PinsUi& u = *pinsui_;
    if (!u.chosen.empty()) return assign_here(pin);
    std::vector<std::string> names, items;
    for (const PinRow& r : u.rows) names.push_back(r.port.name), items.push_back(r.port.name + (r.pin.empty() ? std::string("  (no pin yet)") : "  (on " + r.pin + ")"));
    if (items.empty()) return status_.notify("No port to put on " + pin, 1);
    status_.choose("The port to put on " + pin, std::move(items), [this, pin, names](int i) {
        if (pinsui_ && i >= 0 && static_cast<size_t>(i) < names.size()) assign_here(pin, names[static_cast<size_t>(i)]);
    });
}

// A drag in the tab from a port's row onto a ball or a board's element
// (the mouse let go there): the port put on that pin, as `a` then Enter
// puts it. False if the drag was not one.
bool PinsFeature::mouse_up() {
    if (!docs_.front_doc() || !is_tab(*docs_.front_doc()) || !pinsui_) return false;
    PinsUi& u = *pinsui_;
    Editor& ed = docs_.front_doc()->ed;
    const u64 from = ed.buf.line_of(ed.anchor()), to = ed.cursor();
    if (from == ed.buf.line_of(to) || from < u.first_row || from >= u.first_row + u.rows.size()) return false;
    std::string pin;
    if (const PinCell* cell = cell_at(to)) {
        pin = cell->pin;
    } else {
        u32 r = 0, c = 0;
        if (!ball_here(&r, &c)) return false;
        const auto it = u.balls.find({r, c});
        if (it == u.balls.end()) return false;
        if (!u.package[it->second].user()) {
            status_.notify(u.package[it->second].pin + " is " + u.package[it->second].function + ", not a user I/O", 1);
            return true;
        }
        pin = u.package[it->second].pin;
    }
    u.chosen = u.rows[from - u.first_row].port.name;
    ed.move_to(to, false);  // (the drag's selection let go)
    assign_here(pin);
    return true;
}

// Keys in the tab: Enter, a; h j k l and the arrows over the balls.
bool PinsFeature::key(const SDL_KeyboardEvent& k) {
    if (!docs_.front_doc() || !is_tab(*docs_.front_doc()) || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT))) return false;
    if (!panels_.view_keys()) return false;
    PinsUi& u = *pinsui_;
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    Editor& ed = docs_.front_doc()->ed;
    const u64 line = ed.buf.line_of(ed.cursor());
    const bool on_row = line >= u.first_row && line < u.first_row + u.rows.size();
    u32 br = 0, bc = 0;
    const bool on_ball = ball_here(&br, &bc);
    auto to_ball = [&](u32 r, u32 c) {
        ed.move_to(ed.buf.line_start(u.grid_line + r) + u.mark_at(r, c), false);
        docs_.cursor_shown();
        info();
    };
    if (shift) return false;
    if (const PinCell* cell = cell_at(ed.cursor()); cell && (k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER)) {  // (a board's element: as a ball)
        panels_.key_taken();
        if (!u.chosen.empty()) {
            assign_here(cell->pin);
            return true;
        }
        for (const PinRow& r : u.rows)
            if (r.pin == cell->pin && !r.file.empty()) {
                docs_.go_to(r.file, r.line, 0);
                return true;
            }
        status_.notify(cell->label + " (" + cell->pin + ") has no port on it", 1);
        return true;
    }
    if (const PinCell* cell = cell_at(ed.cursor()); cell && k.key == SDLK_A) return panels_.key_taken(), assign_at(cell->pin), true;
    if (on_ball) {
        int dr = 0, dc = 0;
        if (k.key == SDLK_H || k.key == SDLK_LEFT) dc = -1;
        if (k.key == SDLK_L || k.key == SDLK_RIGHT) dc = 1;
        if (k.key == SDLK_K || k.key == SDLK_UP) dr = -1;
        if (k.key == SDLK_J || k.key == SDLK_DOWN) dr = 1;
        if ((dr || dc) && !(dr < 0 && br == 0)) {
            const i64 r = static_cast<i64>(br) + dr, c = std::clamp<i64>(static_cast<i64>(bc) + dc, 0, u.grid_cols - 1);
            if (r >= static_cast<i64>(u.grid_rows)) return false;
            to_ball(static_cast<u32>(r), static_cast<u32>(c));
            panels_.key_taken();
            return true;
        }
        if (k.key == SDLK_A) {
            panels_.key_taken();
            const auto it = u.balls.find({br, bc});
            if (it == u.balls.end()) return true;
            const PackagePin& p = u.package[it->second];
            if (p.user()) assign_at(p.pin);
            else status_.notify(p.pin + " is " + p.function + ", not a user I/O", 1);
            return true;
        }
        if (k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) {
            panels_.key_taken();
            const auto it = u.balls.find({br, bc});
            if (it == u.balls.end()) return true;
            const PackagePin& p = u.package[it->second];
            if (!u.chosen.empty()) {
                if (!p.user()) {
                    status_.notify(p.pin + " is " + p.function + ", not a user I/O", 1);
                    return true;
                }
                assign_here(p.pin);
                return true;
            }
            for (const PinRow& r : u.rows)
                if (r.pin == p.pin && !r.file.empty()) {
                    docs_.go_to(r.file, r.line, 0);
                    return true;
                }
            return true;
        }
    }
    if (on_row) {
        const PinRow& r = u.rows[line - u.first_row];
        if (k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) {
            panels_.key_taken();
            if (!r.file.empty()) docs_.go_to(r.file, r.line, 0);
            else status_.notify(r.port.name + " is set nowhere", 1);
            return true;
        }
        if (k.key == SDLK_A) {  // (chosen to assign: to the grid, at its ball or the first)
            panels_.key_taken();
            if (!u.grid_line && u.cells.empty()) {
                status_.notify(amd_part(u.part) || u.part.empty() ? "No package to choose a ball in: Read the part's pins from Vivado" : "No package to choose a ball in: only AMD's parts are drawn", 1);
                return true;
            }
            u.chosen = r.port.name;
            fill(-1);
            if (!u.grid_line) {  // (no package: the board's elements, at its pin's or the first)
                const auto cell = std::ranges::find(u.cells, r.pin, &PinCell::pin);
                const PinCell& to = cell != u.cells.end() ? *cell : u.cells.front();
                ed.move_to(ed.buf.line_start(to.line) + to.col, false);
                docs_.cursor_shown();
                info();
                return true;
            }
            u32 rr = 0, cc = 0;
            if (!pins_ball(r.pin, &rr, &cc) || !u.balls.contains({rr, cc})) rr = u.balls.begin()->first.first, cc = u.balls.begin()->first.second;
            to_ball(rr, cc);
            return true;
        }
    }
    if (k.key == SDLK_ESCAPE && !u.chosen.empty()) {
        u.chosen.clear();
        fill(-1);
        return false;
    }
    return false;
}

// "Read the part's pins from Vivado": its package's pins, from the Tcl
// session (Vivado's, started if none is), kept in blit's cache.
void PinsFeature::from_vivado() {
    if (!pinsui_ || pinsui_->part.empty()) return status_.notify("No part found: show the pins first (a Vivado project, a Tcl script or a task that names the part)", 1);
    if (!amd_part(pinsui_->part)) return status_.notify(pinsui_->part + " is not a part of AMD's: Vivado has no pins of it", 1);
    if (!hdl_tools_.tcl_vivado()) return;
    const std::string part = pinsui_->part;
    pinsui_->asking = true;
    // (get_package_pins needs an open design, and takes no part for -of_objects: a design of the part linked
    // with no sources when none is open, about 6 s; Vivado 2026.2 on the box, Dec 2026)
    const std::string cmd = "set ::blit_p [get_parts -quiet " + tcl_quote(part) + "]; if {$::blit_p eq \"\"} {error {no such part}}; "
                            "set ::blit_new 0; if {[catch {current_design} ::blit_d] || $::blit_d eq {}} {link_design -quiet -part $::blit_p; set ::blit_new 1} "
                            "elseif {[get_property PART $::blit_d] ne $::blit_p} {error \"the design open is for [get_property PART $::blit_d]\"}; "
                            "set ::blit_o \"pin,bank,site,tile,pin_function\\n\"; "
                            "foreach p [get_package_pins] {append ::blit_o \"[get_property NAME $p],[get_property BANK $p],,,[get_property PIN_FUNC $p]\\n\"}; "
                            // (closed again: left open, it is the design in front of all that reads one from Vivado, and has nothing in it)
                            "if {$::blit_new} {close_design}; "
                            "set ::blit_o";
    hdl_tools_.tcl_send(cmd, [this, part](const TclEvent& e) {
        if (!pinsui_) return;
        pinsui_->asking = false;
        if (!e.ok) return status_.notify("Vivado could not say " + part + "'s pins: " + e.result, 1);
        std::string err;
        if (!fs_mkdirs(cache_dir() + "/parts", &err) || !fs_write(cache_dir() + "/parts/" + part + ".csv", e.result, &err)) return status_.notify(err, 1);
        if (panels_.tab_open(pinsui_->doc)) {
            read_all();
            fill(-1);
        }
        status_.notify(part + ": " + std::to_string(pins_package_csv(e.result).size()) + " pins, from Vivado");
    });
}

bool PinsFeature::busy() const { return pinsui_ && (pinsui_->asking || !pinsui_->fetching.empty()); }

std::string PinsFeature::pintab_dump() {
    if (!pinsui_) return "no pins";
    const Doc* d = docs_.find_doc(pinsui_->doc);
    if (!d) return "no tab";
    std::string t = d->title + " | " + d->ed.buf.text(0, d->ed.buf.size());
    for (size_t at = 0; (at = t.find('\n', at)) != std::string::npos;) t.replace(at, 1, " | ");
    return t;
}

// ---------------------------------------------------------------- XDC and the RTL

namespace {

bool xdc_path(const std::string& p) { return p.ends_with(".xdc") || p.ends_with(".sdc"); }

}  // namespace

// The design's top module (hdl_design_top), for a constraint file's names;
// null if there is none.
const HdlModule* PinsFeature::xdc_top(std::shared_ptr<const HdlIndex>* keep) {
    *keep = hdl_tools_.hdl_index_now();
    if (!*keep || (*keep)->modules.empty()) return nullptr;
    const std::shared_ptr<const FileList> fl = hdl_tools_.hdl_project_list();
    const auto it = (*keep)->modules.find(hdl_design_top(**keep, fl ? fl->top : std::string()));
    return it == (*keep)->modules.end() ? nullptr : &it->second;
}

// The top's port named at `off` in a constraint file (`sw` in `[get_ports
// {sw[3]}]`): what it is, a line each (its declaration as its source has
// it; where), and its place. False where the word there is no port of the top.
bool PinsFeature::xdc_port_info(u64 off, std::vector<std::string>* lines, HdlPlace* at) {
    const Doc* d = docs_.front_doc();
    if (!d || !constraint_file(d->ed.path)) return false;
    const Buffer& b = d->ed.buf;
    const u64 line = b.line_of(std::min<u64>(off, b.size())), start = b.line_start(line);
    const std::string text = b.text(start, std::min<u64>(d->ed.line_end(line) - start, 4000));
    const size_t c = static_cast<size_t>(std::min<u64>(off - start, text.size()));
    auto ident = [](char x) { return std::isalnum(static_cast<unsigned char>(x)) || x == '_'; };
    size_t w0 = c, w1 = c;
    while (w0 > 0 && ident(text[w0 - 1])) --w0;
    while (w1 < text.size() && ident(text[w1])) ++w1;
    if (w1 == w0) return false;
    const std::string word = text.substr(w0, w1 - w0);
    std::shared_ptr<const HdlIndex> keep;
    const HdlModule* top = xdc_top(&keep);
    if (!top) return false;
    const std::string name = top->vhdl ? str_lower(word) : word;  // (VHDL's names are in lower case here)
    const auto p = std::ranges::find(top->ports, name, &HdlPort::name);
    if (p == top->ports.end()) return false;
    const auto s = top->signals.find(name);
    const HdlPlace place = s != top->signals.end() ? s->second : top->at;
    if (at) *at = place;
    if (lines) {
        lines->push_back(p->dir + (p->type.empty() ? "" : " " + p->type) + (p->range.empty() ? "" : " " + p->range) + " " + p->name + "  (a port of " + top->name + ")");
        std::string src;
        if (hdl_tools_.hdl_text(place.file, &src)) {
            size_t ls = 0;
            for (u32 l = 1; l < place.line && ls != std::string::npos; ++l) ls = src.find('\n', ls) == std::string::npos ? std::string::npos : src.find('\n', ls) + 1;
            if (ls != std::string::npos) {
                std::string decl = src.substr(ls, src.find('\n', ls) - ls);
                decl.erase(0, decl.find_first_not_of(" \t") == std::string::npos ? decl.size() : decl.find_first_not_of(" \t"));
                if (!decl.empty()) lines->push_back(decl);
            }
        }
        lines->push_back(place.file.substr(place.file.rfind('/') + 1) + ":" + std::to_string(place.line));
    }
    return true;
}

// "Go to the port's declaration" (and gd in a constraint file with no server):
// the top's port named at the cursor, in its source.
bool PinsFeature::xdc_goto_port(bool say) {
    HdlPlace at;
    if (!xdc_port_info(docs_.front_doc()->ed.cursor(), nullptr, &at)) {
        if (say) status_.notify("The cursor is on no port of the design's top", 1);
        return false;
    }
    input_.jump_record();
    return docs_.go_to(at.file, at.line, at.col);
}

// What a constraint file completes with, where no server completes it:
// the top's ports, then (in an XDC or SDC file) the constraint commands, properties and values
// Vivado's XDC has.
void PinsFeature::xdc_items(std::vector<CompletionItem>* out) {
    if (!docs_.front_doc() || !constraint_file(docs_.front_doc()->ed.path)) return;
    auto item = [&](const std::string& label, const std::string& detail, u8 kind) {
        CompletionItem it;
        it.label = it.filter = it.insert = label;
        it.detail = detail;
        it.kind = kind;
        out->push_back(std::move(it));
    };
    std::shared_ptr<const HdlIndex> keep;
    if (const HdlModule* top = xdc_top(&keep))
        for (const HdlPort& p : top->ports) item(p.name, p.dir + (p.range.empty() ? "" : " " + p.range) + " \xC2\xB7 " + top->name, 5);  // (Field)
    if (!xdc_path(docs_.front_doc()->ed.path)) return;  // (another tool's file: its own commands are not these)
    for (const char* c : {"set_property", "create_clock", "create_generated_clock", "get_ports", "get_pins", "get_nets", "get_cells", "get_clocks", "current_design",
                          "set_input_delay", "set_output_delay", "set_false_path", "set_max_delay", "set_min_delay", "set_multicycle_path", "set_clock_groups",
                          "set_input_jitter", "set_clock_uncertainty", "set_case_analysis", "all_inputs", "all_outputs", "all_clocks"})
        item(c, "XDC command", 3);  // (Function)
    for (const char* c : {"PACKAGE_PIN", "IOSTANDARD", "DRIVE", "SLEW", "PULLUP", "PULLDOWN", "PULLTYPE", "IN_TERM", "DIFF_TERM", "IOB", "CLOCK_DEDICATED_ROUTE",
                          "MARK_DEBUG", "ASYNC_REG", "CONFIG_VOLTAGE", "CFGBVS", "CONFIG_MODE", "BITSTREAM.GENERAL.COMPRESS", "BITSTREAM.CONFIG.CONFIGRATE"})
        item(c, "property", 10);  // (Property)
    for (const char* c : {"LVCMOS33", "LVCMOS25", "LVCMOS18", "LVCMOS15", "LVCMOS12", "LVTTL", "SSTL15", "SSTL135", "LVDS_25", "TMDS_33", "DIFF_SSTL15", "FAST", "SLOW", "VCCO", "SPIx4"})
        item(c, "value", 12);  // (Value)
}

}  // namespace blit

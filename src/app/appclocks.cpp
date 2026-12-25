// A clock worked out (appclocks.hpp): the PLLs are clockcalc.cpp's (its data
// files, a maker's each) and the project's own (.blit/clocks.json), those of
// the board's chip or the design's FPGA first; the clock in is the one the
// project's CubeMX file says, where there is one. What is written is a
// Verilog module (clk_mmcm.v...) beside the source, added to the file list,
// with an instance of it at the cursor; or C at the cursor.
#include "appclocks.hpp"

#include <algorithm>
#include <cstdlib>
#include <vector>

#include "build.hpp"
#include "clockcalc.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "hdlindex.hpp"
#include "project.hpp"

namespace blit {

namespace {
constexpr const char* kFile = ".blit/clocks.json";

std::string lower(std::string s) {
    for (char& x : s) x = x >= 'A' && x <= 'Z' ? static_cast<char>(x + 32) : x;
    return s;
}
bool ends_in(const std::string& path, std::initializer_list<const char*> ends) {
    return std::ranges::any_of(ends, [&](const char* e) { return path.ends_with(e); });
}
bool verilog(const std::string& path) { return ends_in(path, {".v", ".sv"}); }
bool c_source(const std::string& path) { return ends_in(path, {".c", ".cc", ".cpp", ".cxx", ".h", ".hpp", ".ino"}); }

std::string file_name(const std::string& path) { return path.substr(path.rfind('/') + 1); }

// How well a PLL is the chip's: the longest of its names the chip's starts with.
size_t fits(const ClockUnit& u, const std::string& chip) {
    size_t best = 0;
    for (const std::string& s : u.chips)
        if (!chip.empty() && chip.starts_with(s)) best = std::max(best, s.size());
    return best;
}

// The grade a part's name says ("xc7a35tcpg236-2": "-2"; "" for none).
std::string grade_of(const ClockUnit& u, const std::string& chip) {
    for (const ClockSetup& s : u.setups) {
        if (s.grade.empty()) continue;
        const size_t at = chip.rfind(lower(s.grade));
        if (at == std::string::npos || !fits(u, chip)) continue;
        const size_t end = at + s.grade.size();
        if (end >= chip.size() || chip[end] < '0' || chip[end] > '9') return s.grade;
    }
    return {};
}

std::string ioc_text(const std::string& root) {
    std::string text;
    if (const std::vector<std::string> found = files_under(root, {".ioc"}, 2, 2); found.size() != 1 || !fs_read(found.front(), &text)) return {};
    return "\n" + text;
}
std::string ioc_value(const std::string& text, const std::string& key) {
    const size_t at = text.find("\n" + key + "=");
    if (at == std::string::npos) return {};
    const size_t from = at + key.size() + 2;
    return text.substr(from, text.find_first_of("\r\n", from) - from);
}
}  // namespace

struct ClockFeature::Ui {
    Asked asked;  // (its unit: the answer's ways point into it)
    ClockAnswer answer;
    size_t chosen = 0;
    std::vector<TimingLine> lines;
    u64 tab = 0;
};

// The chip the project is for: its run configuration's, its CubeMX file's or
// its FPGA design's.
static std::string project_chip(const std::string& root, const BuildTask* config) {
    std::string chip = config ? config->board.chip : std::string();
    if (chip.empty() && !root.empty()) chip = ioc_value(ioc_text(root), "Mcu.UserName");
    if (chip.empty() && !root.empty()) chip = fpga_project_part(root);
    return lower(chip);
}

void ClockFeature::pick(bool make) {
    std::vector<std::shared_ptr<const ClockUnit>> units;
    const auto add = [&](ClockUnit u) {
        if (!make || std::ranges::any_of(u.setups, [](const ClockSetup& s) { return s.code && s.code->verilog; })) units.push_back(std::make_shared<const ClockUnit>(std::move(u)));
    };
    const std::string root = workspace_.build_root();
    std::string own;
    if (!root.empty() && fs_read(root + "/" + kFile, &own)) {
        std::vector<std::string> errors;
        for (ClockUnit& u : clock_units_read(own, &errors)) add(std::move(u));
        if (!errors.empty()) status_.notify(std::string(kFile) + ": " + errors.front(), 1);
    }
    for (const ClockUnit& u : clock_units()) add(u);
    // (the chip's own first; else those whose kind of constraints file the project has)
    const std::string chip = project_chip(root, root.empty() ? nullptr : build_.board_config());
    std::ranges::stable_sort(units, std::greater{}, [&](const auto& u) { return fits(*u, chip); });
    const bool known = !units.empty() && fits(*units.front(), chip);
    const auto has_file = [&](const std::shared_ptr<const ClockUnit>& u) { return std::ranges::any_of(u->files, [&](const std::string& f) { return !files_under(root, {f}, 3, 1).empty(); }); };
    if (!known && !root.empty()) std::ranges::stable_partition(units, has_file);
    std::vector<std::string> items;
    for (const auto& u : units) items.push_back(u->name + (fits(*u, chip) ? "  \xC2\xB7 this project's " + chip : ""));
    const Asked a{nullptr, make, docs_.front_id()};
    status_.choose("The PLL that makes the clock", items, [this, units, a](int i) {
        if (i < 0 || static_cast<size_t>(i) >= units.size()) return;
        Asked chosen = a;
        chosen.unit = units[static_cast<size_t>(i)];
        ask(chosen);
    });
}

std::string ClockFeature::usual(const ClockUnit& u) const {
    const std::string root = workspace_.build_root();
    double hz = u.setups.empty() ? 0 : u.setups.front().hz;
    if (!u.ioc.empty() && !root.empty()) {
        const std::string text = ioc_text(root);
        for (const std::string& key : u.ioc)
            if (const double v = std::strtod(ioc_value(text, key).c_str(), nullptr); v > 0) hz = v;
    }
    std::string outs = u.usual;
    for (size_t at = outs.find(' '); at != std::string::npos; at = outs.find(' ', at + 2)) outs.replace(at, 1, ", ");
    const std::string grade = grade_of(u, project_chip(root, root.empty() ? nullptr : build_.board_config()));
    return clock_mhz(hz) + " -> " + outs + (grade.empty() ? "" : " grade=" + grade);
}

void ClockFeature::ask(const Asked& a) {
    std::string typed = typed_[a.unit->name];
    if (typed.empty()) typed = usual(*a.unit);
    status_.ask("Clock in -> clocks out, in MHz (100 -> 25, 148.5)" + std::string(a.make ? "" : ", or d= m= and dividers to check"), typed, [this, a](const std::string& text) {
        if (text.empty()) return;
        ClockAsk asked;
        std::string why;
        if (!clock_ask_read(text, *a.unit, &asked, &why)) return status_.notify(why, 1);
        typed_[a.unit->name] = text;
        const ClockAnswer answer = clock_solve(*a.unit, asked);
        if (a.make) {
            if (answer.ways.empty()) return status_.notify("No setting of the " + a.unit->name + " for that: " + answer.why, 1);
            return write(answer.ways.front(), a.doc);
        }
        if (!ui_) ui_ = std::make_shared<Ui>();
        ui_->asked = a, ui_->answer = answer, ui_->chosen = 0;
        fill(true);
    });
}

void ClockFeature::fill(bool front) {
    Ui& u = *ui_;
    u.lines = clock_page(*u.asked.unit, u.answer, u.chosen);
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    i64 first = 0;
    for (size_t i = 0; i < u.lines.size(); ++i) {
        const TimingLine& l = u.lines[i];
        off.push_back(static_cast<u32>(text.size())), style.push_back(l.style);
        text += l.text + "\n";
        if (!first && l.way >= 0) first = static_cast<i64>(i);
    }
    if (front) panels_.view_open(&u.tab, "Clock");
    panels_.view_fill(u.tab, std::move(text), std::move(off), std::move(style), front ? first : -1, 0);
}

void ClockFeature::write(const ClockWay& w, u64 doc) {
    if (!w.wrong.empty()) return status_.notify("Not written: " + w.wrong.front(), 1);
    if (!w.setup->code) return status_.notify("There is no code to write for this PLL: its settings are in the tab", 1);
    if (w.setup->code->verilog) return write_module(w, doc);
    Doc* const d = doc ? docs_.find_doc(doc) : nullptr;
    const std::string code = clock_code(w, w.setup->file);
    if (!d || d->read_only || !c_source(d->ed.path)) {
        input_.clip_set(code);
        return status_.notify("No C source was in front to write it in: the code is on the clipboard");
    }
    Editor& ed = d->ed;
    const u64 line = ed.buf.line_of(ed.cursor()), at = ed.buf.line_start(line);
    ed.replace(at, at, code);
    ed.move_to(at, false);
    docs_.show_doc(doc);
    docs_.cursor_shown();
    status_.redraw();
    status_.notify("The clock's code is in " + file_name(ed.path));
}

void ClockFeature::write_module(const ClockWay& w, u64 doc) {
    if (hdl_tools_.hdl_wait_far([this, w, doc] { write_module(w, doc); })) return;
    Doc* const d = doc ? docs_.find_doc(doc) : nullptr;
    const std::string here = d && !d->ed.path.empty() ? full_path(d->ed.path) : std::string();
    const std::string* const root = workspace_.open_folder();
    const std::string dir = !here.empty() && fs_kind(here) ? parent_of(here) : root ? *root : std::string();
    if (dir.empty()) return status_.notify("Open the project's folder first", 1);
    std::string name = w.setup->file;
    for (int k = 2; fs_kind(dir + "/" + name + ".v") != 0; ++k) name = w.setup->file + "_" + std::to_string(k);
    const std::string path = dir + "/" + name + ".v";
    std::string err;
    if (!fs_write(path, clock_code(w, name), &err)) return status_.notify("Could not write " + path + ": " + err, 1);
    std::string said = name + ".v:";
    for (size_t i = 0; i < w.outs.size(); ++i) said += (i ? ", " : " ") + clock_mhz(w.outs[i].hz);
    said += " MHz (the VCO at " + clock_mhz(w.vco) + ")";
    std::string list, text;
    hdl_tools_.hdl_project_list(&list);
    if (!list.empty() && !fs_read_whole(list, &text, &err, 64u << 20, {})) {  // (all of it, as all of it is written back)
        said += "; not added to " + file_name(list) + ": " + err;
    } else if (!list.empty() && text.find(name + ".v") == std::string::npos) {
        const std::string at = parent_of(list) + "/";
        if (!text.empty() && !text.ends_with('\n')) text += '\n';
        if (!fs_write(list, text + (path.starts_with(at) ? path.substr(at.size()) : path) + "\n", &err)) said += "; not added to " + file_name(list) + ": " + err;
    }
    if (!d || d->read_only || !verilog(d->ed.path)) {
        docs_.open_file(path, true);
        return status_.notify(said);
    }
    // An instance of it at the cursor's line, as Insert an instance writes one.
    Editor& ed = d->ed;
    const u64 line = ed.buf.line_of(ed.cursor()), start = ed.buf.line_start(line), end = ed.line_end(line);
    const std::string cur = ed.buf.text(start, end - start);
    const bool blank = cur.find_first_not_of(" \t") == std::string::npos;
    const std::string ind = blank ? std::string("    ") : cur.substr(0, cur.find_first_not_of(" \t"));
    // (its clock in: the clock input of the module around the cursor)
    std::string clk = "clk";
    const HdlModule* around = nullptr;
    const std::shared_ptr<const HdlIndex> ix = hdl_tools_.hdl_index_now();
    if (ix)
        for (const auto& [n, m] : ix->modules)
            if (m.at.file == here && m.at.line <= line + 1 && (!around || m.at.line > around->at.line)) around = &m;
    if (around)
        for (const HdlPort& p : around->ports)
            if (p.dir == "input" && (p.name.find("clk") != std::string::npos || p.name.find("clock") != std::string::npos)) {
                clk = p.name;
                break;
            }
    const u64 after = std::min<u64>(end + 1, ed.buf.size());
    const u64 at = blank ? start : after;
    ed.replace(at, after, clock_instance(w, name, ind, clk));
    ed.move_to(at + ind.size(), false);
    docs_.show_doc(doc);
    docs_.cursor_shown();
    status_.redraw();
    status_.notify(said);
}

bool ClockFeature::key(const SDL_KeyboardEvent& k) {
    if (!ui_ || !ui_->tab || !panels_.tab_in_front(ui_->tab) || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT)) || !panels_.view_keys()) return false;
    const auto& ways = ui_->answer.ways;
    switch (k.key) {
        case SDLK_RETURN: {
            panels_.key_taken();
            const i64 at = panels_.tab_cursor_line(ui_->tab);
            if (at < 0 || static_cast<size_t>(at) >= ui_->lines.size() || ui_->lines[static_cast<size_t>(at)].way < 0) return true;
            ui_->chosen = static_cast<size_t>(ui_->lines[static_cast<size_t>(at)].way);
            fill(false);
            return true;
        }
        case SDLK_R: return panels_.key_taken(), ask(ui_->asked), true;
        case SDLK_O: return panels_.key_taken(), pick(false), true;
        case SDLK_W:
            panels_.key_taken();
            if (!ways.empty()) write(ways[std::min(ui_->chosen, ways.size() - 1)], ui_->asked.doc);
            return true;
        case SDLK_Y: {
            panels_.key_taken();
            if (ways.empty()) return true;
            const ClockWay& w = ways[std::min(ui_->chosen, ways.size() - 1)];
            std::string code = clock_code(w, w.setup->file);
            if (code.empty())
                for (const auto& [name, v] : w.set) code += name + " = " + v + "\n";
            input_.clip_set(code);
            status_.notify(w.setup->code ? "Code copied" : "Settings copied");
            return true;
        }
        default: return false;
    }
}

}  // namespace blit

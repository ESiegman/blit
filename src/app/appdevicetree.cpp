// A board's devicetree, as its sources and overlays make it (dtfind.hpp
// finds the trees of a folder and reads one, devicetree.hpp is the reader,
// dtview.hpp the tabs' text):
//
//   - "Show the devicetree": the final tree, each property with the file
//     and line that set it and what it was before;
//   - "Show the devicetree's pins": the pins each device that is on takes
//     (dtpins.hpp), where an overlay moved them, and those taken twice; a
//     puts one on another pin (dtassign.hpp);
//   - "Check the devicetree against the schematic (KiCad)": the same table
//     with the net each pin is on (dtschematic.hpp).
//
// What is wrong is in the Problems list, at the line that made it so. The
// tree is made anew as one of its files is saved, with no build.
#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <utility>

#include "appdevicetree.hpp"
#include "appkicad.hpp"
#include "buildscan.hpp"
#include "doc.hpp"
#include "dtassign.hpp"
#include "dtfind.hpp"
#include "dtpinload.hpp"
#include "dtview.hpp"
#include "fsio.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr const char* kTitles[] = {"Devicetree", "Devicetree pins"};

bool devicetree_file(std::string_view p) {
    return std::ranges::any_of(std::initializer_list<std::string_view>{".dts", ".dtsi", ".dtso", ".overlay", ".dtb", ".dtbo"}, [&](std::string_view e) { return p.ends_with(e); });
}
bool under(std::string_view path, const std::string& dir) { return !dir.empty() && path.starts_with(dir + "/"); }

}  // namespace

struct DevicetreeFeature::Ui {
    std::array<u64, kViews> doc{};
    std::array<std::vector<DtRow>, kViews> rows;
    DtShow show;

    std::string root;  // the folder it was asked for in
    DtSource source;  // (no files and nothing built: none is chosen)
    std::map<std::string, std::string> boards;  // an overlay, and the board it was shown on
    std::string from;  // the file the tree was asked for from, and its line: the cursor starts there
    u32 from_line = 0;
    std::array<bool, kViews> wanted{};  // (to be opened once it is read)

    // The tree, as read last.
    std::shared_ptr<const DtPinsLoaded> read = std::make_shared<DtPinsLoaded>();

    // The schematic it is held against.
    std::string sch;
    std::shared_ptr<const KicadDesign> design;
    std::optional<DtBoard> board;

    u64 problems = 0;
    u64 asked = 0;   // (an answer that is not of the last is dropped)
    u32 busy = 0;

    void in(const std::string& folder) {
        if (std::exchange(root, folder) != folder) source = {}, sch.clear(), design = nullptr, board.reset();  // (they were another project's)
    }
    void hold() {  // (the pins against the schematic's)
        board.reset();
        if (!design || !read->tree.ok) return;
        board = dt_board(read->tree.tree, read->pins, *design);
        board->schematic = path_base(sch);
    }
    bool chosen() const { return !source.files.empty() || !source.made.empty(); }
    bool made_of(const std::string& path) const {
        return std::ranges::find(source.files, path) != source.files.end() || std::ranges::find(read->tree.tree.files, path) != read->tree.tree.files.end();
    }
};

DevicetreeFeature::DevicetreeFeature(KicadFeature& kicad, BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, DebugAccess& debug)
    : kicad_(kicad), docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), debug_(debug), ui_(std::make_unique<Ui>()) {}
DevicetreeFeature::~DevicetreeFeature() = default;

bool DevicetreeFeature::busy() const { return ui_->busy > 0; }
void DevicetreeFeature::tree() { show(kTree); }
void DevicetreeFeature::pins() { show(kPins); }
void DevicetreeFeature::against_schematic() {
    kicad_.root([this](const std::string& sch) {
        ui_->in(workspace_.build_root());
        ui_->sch = sch, ui_->design = nullptr, ui_->board.reset();
        show(kPins);
    });
}

// The tree that is meant: of the file in front, else the one shown already, else one of the folder's.
void DevicetreeFeature::show(View v) {
    Ui& ui = *ui_;
    DtAsk ask{workspace_.build_root(), docs_.front_file()};
    // (A compiled one is on show as its bytes.)
    if (const std::string at = docs_.front_path(); ask.front.empty() && (at.ends_with(".dtb") || at.ends_with(".dtbo"))) ask.front = at;
    if (is_remote(ask.front) || is_remote(ask.root)) return status_.notify("A devicetree is read from files on this machine: open a copy of the folder here", 1);
    ui.from = devicetree_file(ask.front) ? ask.front : "";
    ui.from_line = static_cast<u32>(docs_.front_cursor_line()) + 1;
    ui.in(ask.root);
    if (ui.chosen() && (ui.from.empty() || ui.made_of(ui.from))) {
        ui.wanted[v] = true;
        return load(false);
    }
    ++ui.busy;
    tasks_.job([this, ask, v, n = ++ui.asked](std::stop_token stop) -> std::function<void()> {
        std::string why;
        std::vector<DtSource> found = dt_sources(ask, stop, &why);
        return [this, found = std::move(found), why, v, n] {
            --ui_->busy;
            if (n != ui_->asked) return;
            if (found.empty()) return status_.notify(why, 1);
            pick(found, v);
        };
    });
}

void DevicetreeFeature::pick(std::vector<DtSource> found, View v) {
    const std::string& from = ui_->from;
    // (Those the file in front is a part of, where there are any.)
    if (!from.empty() && std::ranges::any_of(found, [&](const DtSource& s) { return std::ranges::find(s.files, from) != s.files.end(); }))
        std::erase_if(found, [&](const DtSource& s) { return std::ranges::find(s.files, from) == s.files.end(); });
    if (found.size() == 1) return take(std::move(found[0]), v);
    std::vector<std::string> names;
    for (const DtSource& s : found) names.push_back(s.name);
    status_.choose("Devicetree", names, [this, found = std::move(found), v](int i) {
        if (i >= 0 && static_cast<size_t>(i) < found.size()) take(found[static_cast<size_t>(i)], v);
    });
}

// One chosen: an overlay alone first gets its board.
void DevicetreeFeature::take(DtSource s, View v) {
    Ui& ui = *ui_;
    const auto go = [this, v](DtSource with) {
        ui_->source = std::move(with), ui_->wanted[v] = true;
        load(false);
    };
    if (!s.overlay) return go(std::move(s));
    const std::string overlay = s.files.front();
    const auto on = [this, go, overlay](const std::string& board) {
        ui_->boards[overlay] = board;
        DtSource b = dt_source_of(board);
        b.files.push_back(overlay);
        go(std::move(b));
    };
    if (const auto it = ui.boards.find(overlay); it != ui.boards.end() && fs_kind(it->second) == 1) return on(it->second);
    ++ui.busy;
    tasks_.job([this, on, overlay, root = workspace_.build_root(), n = ++ui.asked](std::stop_token) -> std::function<void()> {
        std::vector<std::string> boards = dt_boards_for(overlay, root);
        return [this, on, overlay, root, n, boards = std::move(boards)] {
            --ui_->busy;
            if (n != ui_->asked) return;
            const std::string name(path_base(overlay));
            if (boards.empty()) return status_.notify("No board's .dts here to lay " + name + " over", 1);
            // (Named for the board: imx8mm-evk-camera.dtso is imx8mm-evk.dts's.)
            const std::string_view first = path_base(boards[0]);
            if (boards.size() == 1 || name.starts_with(first.substr(0, first.rfind('.')))) return on(boards[0]);
            std::vector<std::string> names;
            for (const std::string& b : boards) names.push_back(under(b, root) ? b.substr(root.size() + 1) : b);
            status_.choose("The board " + name + " is for", names, [on, boards](int i) {
                if (i >= 0 && static_cast<size_t>(i) < boards.size()) on(boards[static_cast<size_t>(i)]);
            });
        };
    });
}

// Read on a worker; `again`: as a file was saved, with nothing said and no tab opened.
void DevicetreeFeature::load(bool again) {
    Ui& ui = *ui_;
    ++ui.busy;
    tasks_.job([this, s = ui.source, root = workspace_.build_root(), again, n = ++ui.asked](std::stop_token stop) -> std::function<void()> {
        auto r = std::make_shared<const DtPinsLoaded>(dt_load_pins(s, root, stop));
        return [this, r, again, n] {
            Ui& now = *ui_;
            --now.busy;
            if (n != now.asked) return;
            const bool lost = !r->tree.ok;
            if (lost && !again && !r->tree.missing.empty()) status_.notify(not_installed(r->tree.missing, "") + " (" + r->tree.why + ")", 1);
            else if (lost && !again) status_.notify("Cannot read " + now.source.name + ": " + r->tree.why, 1);
            if (!lost && !r->rules_why.empty() && !again) status_.notify(".blit/pins.json: " + r->rules_why, 1);
            now.read = r;
            now.hold();
            if (lost && !panels_.tab_open(now.doc[kTree]) && !panels_.tab_open(now.doc[kPins])) {
                now.wanted.fill(false), now.source = {};
                return;
            }
            problems();
            for (const View v : {kTree, kPins}) {
                const bool fresh = std::exchange(now.wanted[v], false);
                if (!fresh && !panels_.tab_open(now.doc[v])) continue;
                i64 line = -1;
                if (fresh) {
                    open(v);
                    const auto it = std::ranges::find(now.read->tree.tree.files, now.from);
                    if (v == kTree && !now.from.empty() && it != now.read->tree.tree.files.end()) line = -2 - (it - now.read->tree.tree.files.begin());
                }
                fill(v, line);
            }
            if (!now.sch.empty() && !now.design && !lost) schematic(now.sch);
        };
    });
}

void DevicetreeFeature::open(View v) {
    panels_.view_open(&ui_->doc[v], kTitles[v]);
    debug_.view_faults(ui_->doc[v]);  // (what is wrong in the colour of an error)
}

// A tab's text made anew. `line`: where the cursor goes; -1: it stays on what it was on; -2 and less: the row of the asked line of file -2 - line.
void DevicetreeFeature::fill(View v, i64 line) {
    Ui& ui = *ui_;
    if (!panels_.tab_open(ui.doc[v])) return;
    const std::vector<DtRow> was = std::move(ui.rows[v]);
    const i64 at = std::max<i64>(0, panels_.tab_cursor_line(ui.doc[v]));
    ChipText t;
    std::vector<DtRow>& rows = ui.rows[v];
    rows.clear();
    if (!ui.read->tree.ok) {
        t.put(ui.source.name), t.end();
        t.put(ui.read->tree.why, 5), t.end();
        rows.resize(2);
    } else {
        DtHead head{ui.source.name, ui.read->tree.notes, ui.read->pins.clashes.size(), ui.read->tree.tree.problems.size()};
        if (!ui.read->rules_why.empty()) head.notes.push_back(".blit/pins.json: " + ui.read->rules_why);
        if (v == kTree) dt_tree_text(&t, &rows, ui.read->tree.tree, head, ui.show);
        else dt_pins_text(&t, &rows, ui.read->tree.tree, ui.read->pins, ui.read->tree.board.nodes.empty() ? nullptr : &ui.read->tree.board, ui.read->tree.board.nodes.empty() ? nullptr : &ui.read->before, ui.board ? &*ui.board : nullptr, head);
    }
    if (line <= -2) {
        line = dt_row_at(rows, static_cast<int>(-2 - line), ui.from_line);
    } else if (line == -1) {
        line = at;
        // (The same place of the sources, or the nearest before it there.)
        if (static_cast<size_t>(at) < was.size() && was[static_cast<size_t>(at)].at.there())
            if (const DtPlace& p = was[static_cast<size_t>(at)].at; true)
                if (const i64 same = dt_row_at(rows, p.file, p.line); same >= 0) line = same;
    }
    const i64 last = static_cast<i64>(rows.size());
    panels_.view_fill(ui.doc[v], std::move(t.text), std::move(t.off), std::move(t.style), std::clamp<i64>(line, 0, std::max<i64>(0, last - 1)), 0);
}

void DevicetreeFeature::problems() {
    Ui& ui = *ui_;
    std::vector<BuildProblem> out;
    const DtTree& t = ui.read->tree.tree;
    const std::string root = workspace_.build_root();
    const bool rooted = !ui.source.files.empty() && under(ui.source.files.back(), root);
    const auto say = [&](const DtPlace& at, u8 severity, std::string message) {
        if (at.file < 0 || static_cast<size_t>(at.file) >= t.files.size() || t.files[static_cast<size_t>(at.file)].empty()) return;
        BuildProblem p;
        p.path = t.files[static_cast<size_t>(at.file)], p.line = std::max(1u, at.line);
        // (A file that is not the user's own, a board of Zephyr's: worth knowing, not theirs to mend.)
        const bool theirs = under(p.path, ui.source.system) || (rooted && !under(p.path, root));
        p.severity = severity == 2 && theirs ? 3 : severity;
        p.message = std::move(message), p.code = "devicetree";
        out.push_back(std::move(p));
    };
    for (const DtProblem& p : t.problems) say(p.at, 1, p.message);
    for (const DtClash& c : ui.read->pins.clashes) say(c.at, c.shared ? 3 : 2, c.message);
    if (ui.board && !ui.board->ref.empty())
        for (size_t i = 0; i < ui.board->uses.size(); ++i) {
            const DtWire& w = ui.board->uses[i];
            const DtPinUse& u = ui.read->pins.uses[i];
            if (w.severity) say(u.pin, static_cast<u8>(w.severity), u.name + ", " + t.title(u.node) + (u.signal.empty() || u.signal == t.title(u.node) ? "'s " + u.by : "'s " + u.signal) + ": " + w.note + " (" + ui.board->schematic + ", " + ui.board->ref + ")");
        }
    panels_.problems(&ui.problems, "Devicetree", std::move(out));
}

void DevicetreeFeature::schematic(const std::string& sch) {
    kicad_.design(sch, false, [this, sch](const KicadDesign& d, const KicadDrawn&) {
        Ui& ui = *ui_;
        if (ui.sch != sch || !ui.read->tree.ok) return;
        ui.design = std::make_shared<const KicadDesign>(d);
        ui.hold();
        problems();
        fill(kPins);
        if (ui.board->ref.empty()) return status_.notify(ui.board->schematic + ": " + ui.board->why, 1);
        const auto n = std::ranges::count_if(ui.board->uses, [](const DtWire& w) { return w.severity == 2; });
        status_.notify(n ? ui.board->schematic + " and the devicetree: " + std::to_string(n) + (n == 1 ? " pin to look at" : " pins to look at") : ui.board->schematic + " and the devicetree agree on " + ui.board->ref + "'s pins", n ? 1 : 0);
    });
}

void DevicetreeFeature::saved(const std::string& path) {
    Ui& ui = *ui_;
    if (!ui.chosen()) return;
    // (The application's overlay, written since: the build takes it in.)
    if (path == ui.source.app_overlay && !ui.source.files.empty() && std::ranges::find(ui.source.files, path) == ui.source.files.end()) ui.source.files.push_back(path);
    if (!ui.sch.empty() && ui.design && path.ends_with(".kicad_sch")) return schematic(ui.sch);
    // (One it could not find may be this one.)
    const bool lacked = devicetree_file(path) || path.ends_with(".h") ? !ui.read->tree.ok || !ui.read->tree.tree.problems.empty() : false;
    if (lacked || ui.made_of(path) || path == workspace_.build_root() + "/.blit/pins.json") load(true);
}

// An overlay laid over the tree, or one of those on it taken off.
void DevicetreeFeature::lay() {
    Ui& ui = *ui_;
    if (ui.source.blob || ui.source.files.empty()) return status_.notify(ui.source.blob ? "Overlays are laid over a tree's sources: open its .dts" : "This build does not say its sources, so nothing can be laid over them", 1);
    ++ui.busy;
    tasks_.job([this, s = ui.source, root = workspace_.build_root(), n = ++ui.asked](std::stop_token) -> std::function<void()> {
        std::vector<std::string> all(s.files.begin() + 1, s.files.end());
        const size_t on = all.size();
        for (std::string& o : dt_overlays_near(s, root))
            if (std::ranges::find(s.files, o) == s.files.end()) all.push_back(std::move(o));
        return [this, all = std::move(all), on, root, n] {
            --ui_->busy;
            if (n != ui_->asked) return;
            if (all.empty()) return status_.notify("No overlay (.overlay, .dtso) in the folder", 1);
            std::vector<std::string> names;
            for (size_t i = 0; i < all.size(); ++i) names.push_back((i < on ? "Take off " : "Lay on ") + (under(all[i], root) ? all[i].substr(root.size() + 1) : all[i]));
            status_.choose("Overlay", names, [this, all, on](int i) {
                if (i < 0 || static_cast<size_t>(i) >= all.size()) return;
                std::vector<std::string>& files = ui_->source.files;
                const std::string& o = all[static_cast<size_t>(i)];
                if (static_cast<size_t>(i) < on) std::erase(files, o);
                else files.push_back(o);
                load(true);
            });
        };
    });
}

std::optional<DtSource> DevicetreeFeature::chosen(const std::string& root) const { return ui_->chosen() && ui_->root == root ? std::optional(ui_->source) : std::nullopt; }

// Where a pin is set by the project's own file, that line is changed; in
// one of the system's (a board of Zephyr's), the property is set again in
// the application's overlay. In the file's tab, to be looked at and saved.
void DevicetreeFeature::assign(std::shared_ptr<const DtPinsLoaded> read, const DtSource& source, size_t use) {
    const DtTree& t = read->tree.tree;
    const DtPinMove move = dt_pin_move(t, read->rules(), read->pins, use);
    const std::string file = move.at.there() && static_cast<size_t>(move.at.file) < t.files.size() ? t.files[static_cast<size_t>(move.at.file)] : std::string();
    if (move.choices.empty()) {
        if (!file.empty() && use < read->pins.uses.size()) docs_.go_to(file, move.at.line, 1);
        return status_.notify(move.why, 1);
    }
    if (file.empty()) return status_.notify("No source is known for this pin, so it cannot be changed", 1);
    const std::string root = workspace_.build_root();
    const bool own = under(file, root) && !under(file, source.system);
    const std::string overlay = own ? std::string() : source.app_overlay;
    if (!own && !under(overlay, root)) {
        docs_.go_to(file, move.at.line, 1);
        return status_.notify(std::string(path_base(file)) + " is not the project's own, and no overlay of the project is known to set the pin in: lay one over it first", 1);
    }
    const DtPinUse& u = read->pins.uses[use];
    std::vector<std::string> items;
    for (const DtPinChoice& c : move.choices) items.push_back(c.pin + "  (" + c.ref + (c.number.empty() ? "" : " " + c.number) + (c.used.empty() ? ")" : ", has " + c.used + " on it)"));
    status_.choose(move.device + (move.signal.empty() || move.signal == move.device ? "" : " " + move.signal) + " is on " + u.name + ": put it on", std::move(items), [this, read, move, file, overlay](int i) {
        if (i < 0 || static_cast<size_t>(i) >= move.choices.size()) return;
        const DtPinChoice& to = move.choices[static_cast<size_t>(i)];
        const std::string& into = overlay.empty() ? file : overlay;
        if (overlay.empty() ? !docs_.go_to(file, move.at.line, 1) : !docs_.open_file(into)) return;
        Doc* const d = docs_.front_doc();
        if (!d || d->ed.path != into || docs_.vendor_refuse(*d)) return;
        Editor& ed = d->ed;
        if (overlay.empty()) {
            const u64 line = move.at.line - 1, from = line < ed.buf.line_count() ? ed.buf.line_start(line) : 0, end = line < ed.buf.line_count() ? ed.line_end(line) : 0;
            const std::string with = dt_move_line(ed.buf.text(from, end - from), move, to);
            if (with.empty()) return status_.notify("Not changed: &" + move.ref + " is not on this line any more. Save the file, so that it is read again", 1);
            ed.replace(from, end, with);
            ed.move_to(from, false);
        } else {
            const u64 end = ed.buf.size();
            const std::string before = !end ? "" : ed.buf.text(end - 1, 1) == "\n" ? "\n" : "\n\n";
            ed.replace(end, end, before + dt_move_overlay(read->tree.tree, move, to));
            ed.move_to(end + before.size(), false);
        }
        docs_.cursor_shown();
        status_.notify(move.device + " is put on " + to.pin + " in " + std::string(path_base(into)) + ": save it to keep it");
    });
}

bool DevicetreeFeature::key(const SDL_KeyboardEvent& k) {
    Ui& ui = *ui_;
    const View v = ui.doc[kTree] && panels_.tab_in_front(ui.doc[kTree]) ? kTree : kPins;
    if (!ui.doc[v] || !panels_.tab_in_front(ui.doc[v]) || k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT) || !panels_.view_keys()) return false;
    const i64 line = panels_.tab_cursor_line(ui.doc[v]);
    const DtRow row = line >= 0 && static_cast<size_t>(line) < ui.rows[v].size() ? ui.rows[v][static_cast<size_t>(line)] : DtRow{};
    const auto go = [&](const DtPlace& at, const char* none) {
        const std::vector<std::string>& files = ui.read->tree.tree.files;
        if (!at.there() || static_cast<size_t>(at.file) >= files.size()) return status_.notify(none, 1);
        docs_.go_to(files[static_cast<size_t>(at.file)], at.line, 1);
    };
    // The other tab, on the same device.
    const auto cross = [&](View to) {
        open(to);
        fill(to);
        const auto it = std::ranges::find_if(ui.rows[to], [&](const DtRow& r) { return row.node > 0 && r.node == row.node && (to == kPins || r.prop.empty()); });
        if (it != ui.rows[to].end()) fill(to, it - ui.rows[to].begin());
    };
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER: panels_.key_taken(), go(row.at, "No source is known for this line"); return true;
        case SDLK_B: panels_.key_taken(), go(row.before, v == kTree ? "Nothing set it before" : "No source is known for what takes it"); return true;
        case SDLK_L: panels_.key_taken(), lay(); return true;
        case SDLK_A:
            panels_.key_taken();
            if (v == kTree) return lay(), true;
            if (row.use >= 0) assign(ui.read, ui.source, static_cast<size_t>(row.use));
            else status_.notify("No pin of a device is on this line", 1);
            return true;
        case SDLK_O:
        case SDLK_E:
            if (v != kTree) return false;
            panels_.key_taken();
            if (bool& what = k.key == SDLK_O ? ui.show.overlays : ui.show.on; true) what = !what;
            fill(v);
            return true;
        case SDLK_P:
            if (v != kTree) return false;
            panels_.key_taken(), cross(kPins);
            return true;
        case SDLK_T:
            if (v != kPins) return false;
            panels_.key_taken(), cross(kTree);
            return true;
        case SDLK_S:
            if (v != kPins) return false;
            panels_.key_taken();
            if (ui.board) ui.board.reset(), ui.design = nullptr, ui.sch.clear(), problems(), fill(kPins);
            else kicad_.root([this](const std::string& sch) { ui_->sch = sch, schematic(sch); });
            return true;
        default: return false;
    }
}

std::string DevicetreeFeature::dump(const std::string& what) const {
    const Ui& ui = *ui_;
    if (what == "dtcursor") {
        for (const u64 id : ui.doc)
            if (id && panels_.tab_in_front(id)) return panels_.tab_cursor_text(id);
        return "no devicetree tab in front";
    }
    const u64 id = ui.doc[what == "dtpins" ? kPins : kTree];
    if (!id || !panels_.tab_open(id)) return "no such tab";
    std::string s = panels_.tab_text(id);
    std::ranges::replace(s, '\n', '|');
    return s;
}

}  // namespace blit

// The board's tab, a signal's way across it, and the link with a running
// KiCad (appkicadprobe.hpp). The project is read on a worker: the schematic
// and the layout, the HDL design's constraints, the firmware's sources and
// its .ioc; and again when one of them is saved. The board tab's keys: Tab
// the next drawing (the layout, then each sheet); / a net, a part or a
// signal by name; Enter (gd) its place in the sources; t its way as a
// diagram; z only what is round it; L the link with KiCad; r read again;
// Esc lets go of what is chosen. A click chooses.
#include "appkicadprobe.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <chrono>
#include <map>
#include <set>
#include <utility>

#include "appkicad.hpp"
#include "boardsketch.hpp"
#include "doc.hpp"
#include "filelist.hpp"
#include "flowpage.hpp"
#include "frame.hpp"
#include "fsio.hpp"
#include "fwpins.hpp"
#include "hdlindex.hpp"
#include "imagetabs.hpp"
#include "ioc.hpp"
#include "kicad.hpp"
#include "kicadlink.hpp"
#include "kicadpcb.hpp"
#include "look.hpp"
#include "mainqueue.hpp"
#include "pins.hpp"
#include "project.hpp"
#include "remote.hpp"
#include "signalchain.hpp"
#include "simrun.hpp"
#include "strutil.hpp"

namespace blit {

void md_ink_colours(const ThemeColors& tc, const float* bg, float (*ink)[3]);  // (appmarkdown.cpp)

namespace {

constexpr u64 kMostText = 64u << 20, kMostSource = 1u << 20;
constexpr size_t kMostSources = 3000;
constexpr const char* kFirmware = "firmware";

using TextMap = std::map<std::string, std::string>;

bool wanted_text(std::string_view p) { return pins_constraint_file(p) || fw_source_name(p) || p.ends_with(".ioc"); }

i64 written(const std::string& path) {
    struct stat st{};
    return !path.empty() && ::stat(path.c_str(), &st) == 0 ? static_cast<i64>(st.st_mtime) * 1000 + st.st_size % 1000 : 0;
}

std::vector<std::string> found(const std::string& root, bool (*want)(std::string_view)) {
    std::vector<std::string> out;
    for (const SimDump& f : files_written_here(root, 0, want)) out.push_back(root + "/" + f.path);
    std::ranges::sort(out);
    return out;
}

// The design's top-level ports, and the pins its constraints put them on.
ChainSource rtl_source(const std::string& root, const HdlIndex& ix, const std::string& top, const std::function<bool(const std::string&, std::string*)>& read) {
    ChainSource s;
    s.name = top, s.by_number = true, s.part = fpga_project_part(root);
    const auto m = ix.modules.find(top);
    if (m == ix.modules.end()) return s;
    std::vector<PinSetting> settings;
    for (const std::string& f : found(root, pins_constraint_file))
        if (std::string text; read(f, &text))
            for (PinSetting& p : pins_read(f, text)) settings.push_back(std::move(p));
    std::map<std::string, const HdlPort*> of;
    std::vector<PinPort> ports;
    for (const HdlPort& p : m->second.ports)
        for (PinPort& b : pins_bits(p.name, p.dir, p.ranged, p.msb, p.lsb)) of[b.name] = &p, ports.push_back(std::move(b));
    for (const PinRow& r : pins_rows(ports, settings, {})) {
        ChainSignal g;
        const std::string& port = of[r.port.name]->name;
        g.name = r.port.name, g.words = {port};
        g.detail = r.port.dir + (r.iostd.empty() ? "" : ", " + r.iostd);
        if (!r.pin.empty()) g.pins = {r.pin}, g.set_file = r.file, g.set_line = r.line;
        const auto at = m->second.signals.find(port);
        const HdlPlace& place = at != m->second.signals.end() ? at->second : m->second.at;
        g.file = place.file, g.line = place.line;
        s.signals.push_back(std::move(g));
    }
    return s;
}

// The pins the firmware's sources name, and its CubeMX project's.
ChainSource firmware_source(const std::string& root, const std::function<bool(const std::string&, std::string*)>& read) {
    ChainSource s;
    s.name = kFirmware;
    std::vector<std::pair<std::string, std::string>> files;
    for (const std::string& f : found(root, fw_source_name)) {
        if (files.size() == kMostSources) break;
        std::string text;
        if (read(f, &text) && text.size() <= kMostSource) files.emplace_back(f, std::move(text));
    }
    for (FwPin& p : fw_pins(files)) {
        ChainSignal g;
        g.name = p.name, g.words = std::move(p.words), g.pins = std::move(p.pins), g.file = std::move(p.file), g.line = p.line;
        s.signals.push_back(std::move(g));
    }
    for (const std::string& f : found(root, [](std::string_view p) { return p.ends_with(".ioc"); })) {
        std::string text, why;
        Ioc ioc;
        if (!read(f, &text) || !ioc.read(text, &why)) continue;
        s.part = ioc.part();
        for (const IocPin& p : ioc.pins()) {
            const std::string pin = kicad_port_pin(p.name);
            if (p.virt || p.signal.empty() || pin.empty()) continue;
            const size_t at = text.find("\n" + p.name + ".Signal=");
            const u32 line = at == std::string::npos ? 1 : static_cast<u32>(std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(at), '\n')) + 2;
            // (A name the sources have for the pin is the same signal, set here.)
            bool had = false;
            for (ChainSignal& g : s.signals)
                if (std::ranges::find(g.pins, pin) != g.pins.end()) had = true, g.detail = p.signal, g.set_file = f, g.set_line = line;
            if (had) continue;
            ChainSignal g;
            g.name = p.label.empty() ? p.signal : p.label, g.detail = p.label.empty() ? std::string() : p.signal;
            g.words = {g.name}, g.pins = {pin}, g.set_file = f, g.set_line = line;
            s.signals.push_back(std::move(g));
        }
        break;
    }
    return s;
}

// The top's port a module's port (or a wire joined to it) comes out at,
// through the instances above it ("": none).
std::string top_port(const HdlIndex& ix, const std::string& top, std::string module, std::string name) {
    for (int up = 0; up < 16; ++up) {
        if (module == top) return name;
        bool found = false;
        for (const auto& [n, m] : ix.modules) {
            for (const HdlInstance& i : m.instances) {
                if (i.module != module) continue;
                for (const HdlConn& c : i.conns) {
                    if (c.port != name) continue;
                    const std::string to = c.expr.substr(0, c.expr.find_first_of("[ "));
                    if (to.empty() || !m.signals.contains(to)) continue;
                    module = n, name = to, found = true;
                    break;
                }
                if (!found && i.wildcard && m.signals.contains(name)) module = n, found = true;
                if (found) break;
            }
            if (found) break;
        }
        if (!found) return {};
    }
    return {};
}

std::string words_at(const KicadDesign& d, const BoardPick& p) {
    if (!p.part.empty()) {
        std::string s = p.part + (p.pin.empty() ? "" : " pin " + p.pin);
        for (const KicadPart& k : d.parts)
            if (k.ref == p.part && !k.value.empty()) s += " \xC2\xB7 " + k.value;
        return p.net.empty() ? s : s + " \xC2\xB7 " + p.net;
    }
    return p.net;
}

}  // namespace

// The project as it was last read.
struct KicadProbeFeature::Loaded {
    std::string name, sch, pcb, root;  // "led"; the files ("" none)
    i64 sch_written = 0, pcb_written = 0;
    KicadDesign design;
    KicadBoard layout;
    std::vector<BoardSketch> drawings;  // the layout, then the sheets
    ChainBoard board;                   // (points into this)
    std::shared_ptr<const HdlIndex> ix;
    std::string top;
};

// Where the cursor was as a signal was asked for.
struct KicadProbeFeature::Asked {
    std::string path, line, word;
    u32 row = 0;  // from 1
    size_t col = 0;
    bool board = false;  // (in the board's tab: what is chosen there)
};

struct KicadProbeFeature::Ui {
    std::shared_ptr<const Loaded> at;
    u64 load_gen = 0, paint_gen = 0;
    int busy = 0;  // readings and paintings
    // The board's tab.
    u64 doc = 0;
    size_t drawing = 0;
    BoardPick pick;
    std::vector<std::pair<size_t, size_t>> on;  // the signals on what is chosen, and through its series parts
    bool around = false, to_view = false, g = false;
    SketchAt drawn;
    int w = 0, h = 0;
    std::string picture;
    u64 theme = 0;
    float px = 0;
    std::chrono::steady_clock::time_point looked{};
    // The signal's tab, and what it follows.
    u64 chain_doc = 0;
    size_t chain_source = 0;
    std::vector<std::string> chain_signals;
    std::string chain_net;
    std::unique_ptr<KicadLink> link;
    std::string linked;
    SketchShown shown() const {
        SketchShown s;
        s.pick = pick, s.around = around;
        if (at)
            if (const KicadNet* n = kicad_net_named(at->design, pick.net))
                for (const KicadNode& k : n->nodes) s.pins.emplace_back(k.ref, k.pin);
        return s;
    }
};

KicadProbeFeature::~KicadProbeFeature() = default;

KicadProbeFeature::Ui& KicadProbeFeature::ui() {
    if (!ui_) ui_ = std::make_shared<Ui>();
    return *ui_;
}

bool KicadProbeFeature::busy() const { return ui_ && ui_->busy > 0; }

// ---- the project read

// A layout with no schematic beside it: the one in front, or the folder's only.
std::string KicadProbeFeature::lone_board() const {
    auto lone = [](const std::string& pcb) { return fs_kind(pcb) == 1 && fs_kind(pcb.substr(0, pcb.size() - 4) + "_sch") != 1; };
    if (const std::string p = docs_.front_path(); p.ends_with(".kicad_pcb")) return lone(p) ? p : std::string();
    if (docs_.front_path().ends_with(".kicad_sch")) return {};
    const std::string root = workspace_.build_root();
    if (root.empty() || is_remote(root)) return {};
    std::string only;
    for (const std::string& pcb : files_under(root, {".kicad_pcb"}, 4, 40)) {
        if (!lone(pcb) || !only.empty()) return {};
        only = pcb;
    }
    return only;
}

void KicadProbeFeature::load(std::function<void()> then) {
    if (hdl_tools_.hdl_wait_far([this, then] { load(then); })) return;
    if (const std::string pcb = lone_board(); !pcb.empty()) return read({}, pcb, nullptr, std::move(then));
    kicad_.root([this, then = std::move(then)](const std::string& sch) {
        const std::string pcb = sch.substr(0, sch.size() - 4) + "_pcb";
        kicad_.design(sch, false, [this, sch, pcb, then](const KicadDesign& d, bool, const std::string&) { read(sch, pcb, std::make_shared<KicadDesign>(d), then); });
    });
}

void KicadProbeFeature::read(const std::string& sch, const std::string& pcb, std::shared_ptr<KicadDesign> design, std::function<void()> then) {
    Ui& u = ui();
    auto texts = std::make_shared<TextMap>();
    for (Doc* d : docs_.open_docs())
        if (!d->loading && !d->ed.path.empty() && wanted_text(d->ed.path)) (*texts)[full_path(d->ed.path)] = d->ed.buf.text(0, d->ed.buf.size());
    auto l = std::make_shared<Loaded>();
    l->sch = sch, l->pcb = pcb;
    const std::string file = sch.empty() ? pcb : sch;
    l->name = std::string(path_base(file)).substr(0, path_base(file).rfind('.'));
    const std::string root = workspace_.build_root();
    l->root = root.empty() || is_remote(root) ? parent_of(file) : root;
    if (!root.empty()) {
        l->ix = hdl_tools_.hdl_index_now();
        const std::shared_ptr<const FileList> fl = hdl_tools_.hdl_project_list();
        if (l->ix && !l->ix->modules.empty()) l->top = fl && !fl->top.empty() ? fl->top : !l->ix->tops.empty() ? l->ix->tops.front() : l->ix->modules.begin()->first;
    }
    const u64 gen = ++u.load_gen;
    ++u.busy;
    std::weak_ptr<Ui> weak = ui_;
    tasks_.job([this, weak, gen, l, texts, design, then = std::move(then)](std::stop_token) -> std::function<void()> {
        auto text_of = [&](const std::string& p, std::string* t) {
            if (const auto it = texts->find(p); it != texts->end()) return *t = it->second, true;
            return fs_read(p, t, kMostText);
        };
        std::string text;
        l->sch_written = written(l->sch), l->pcb_written = written(l->pcb);
        if (!l->pcb.empty() && fs_read(l->pcb, &text, kMostText)) l->layout = kicad_board(text);
        if (l->layout.ok) l->drawings.push_back(l->layout.sketch);
        if (!l->sch.empty() && fs_read(l->sch, &text, kMostText)) {
            std::vector<BoardSketch> sheets;
            const std::string folder = parent_of(l->sch);
            KicadDesign d = kicad_schematic(text, [&folder](const std::string& f) {
                std::string t;
                fs_read(f.starts_with("/") ? f : folder + "/" + f, &t, kMostText);
                return t;
            }, &sheets);
            l->design = design ? std::move(*design) : std::move(d);
            for (BoardSketch& s : sheets) l->drawings.push_back(std::move(s));
        } else if (l->layout.ok) {
            l->design = kicad_board_design(l->layout);
        }
        std::vector<ChainSource> sources;
        if (l->ix && !l->top.empty())
            if (ChainSource s = rtl_source(l->root, *l->ix, l->top, text_of); !s.signals.empty()) sources.push_back(std::move(s));
        if (ChainSource s = firmware_source(l->root, text_of); !s.signals.empty()) sources.push_back(std::move(s));
        l->board = chain_board(l->design, l->layout.ok ? &l->layout : nullptr, std::move(sources));
        return [this, weak, gen, l, then] {
            const std::shared_ptr<Ui> owner = weak.lock();
            if (!owner) return;
            --owner->busy;
            if (gen != owner->load_gen) return;
            if (l->drawings.empty()) return status_.notify("Cannot read " + (l->sch.empty() ? l->pcb : l->sch), 1);
            const bool other = owner->at && owner->at->sch + owner->at->pcb != l->sch + l->pcb;
            owner->at = l;
            if (other) owner->pick = {}, owner->on.clear(), owner->drawing = 0;
            owner->drawing = std::min(owner->drawing, l->drawings.size() - 1);
            then();
            status_.redraw();
        };
    });
}

void KicadProbeFeature::saved(const std::string& path) {
    if (!ui_ || !ui_->at) return;
    const bool board = panels_.tab_open(ui_->doc), chain = panels_.tab_open(ui_->chain_doc);
    if (!(board || chain) || !(wanted_text(path) || hdl_source_name(path) || path.ends_with(".kicad_sch") || path.ends_with(".kicad_pcb"))) return;
    const std::string sch = ui_->at->sch, pcb = ui_->at->pcb;
    auto then = [this] {
        if (panels_.tab_open(ui_->doc)) choose(ui_->pick, true);
        if (panels_.tab_open(ui_->chain_doc)) chain_tab(true);
    };
    if (sch.empty() || !path.ends_with(".kicad_sch")) return read(sch, pcb, sch.empty() ? nullptr : std::make_shared<KicadDesign>(ui_->at->design), then);
    kicad_.design(sch, false, [this, sch, pcb, then](const KicadDesign& d, bool, const std::string&) { read(sch, pcb, std::make_shared<KicadDesign>(d), then); });
}

// ---- a signal followed

KicadProbeFeature::Asked KicadProbeFeature::asked() {
    Asked a;
    const Doc* const d = docs_.front_doc();
    if (!d) return a;
    a.board = ui_ && ui_->doc && d->id == ui_->doc && !ui_->pick.empty();
    if (d->ed.path.empty()) return a;
    a.path = full_path(d->ed.path);
    const Buffer& b = d->ed.buf;
    const u64 at = std::min<u64>(d->ed.cursor(), b.size()), row = b.line_of(at), start = b.line_start(row);
    a.row = static_cast<u32>(row) + 1;
    a.line = b.text(start, std::min<u64>(d->ed.line_end(row) - start, 4000));
    a.col = static_cast<size_t>(at - start);
    auto word = [&](size_t k) { return k < a.line.size() && (std::isalnum(static_cast<unsigned char>(a.line[k])) || a.line[k] == '_'); };
    size_t from = std::min(a.col, a.line.size()), to = from;
    while (from > 0 && word(from - 1)) --from;
    while (word(to)) ++to;
    a.word = a.line.substr(from, to - from);
    return a;
}

void KicadProbeFeature::follow() {
    const Asked a = asked();
    load([this, a] { follow_now(a); });
}

void KicadProbeFeature::follow_now(const Asked& a) {
    Ui& u = *ui_;
    const Loaded& l = *u.at;
    const std::vector<ChainSource>& sources = l.board.sources;
    auto go = [this](size_t source, std::vector<std::string> names) {
        ui_->chain_source = source, ui_->chain_signals = std::move(names), ui_->chain_net.clear();
        chain_tab(false);
    };
    if (a.board) {
        u.chain_net = u.pick.net, u.chain_signals.clear();
        if (u.chain_net.empty()) return status_.notify("Choose a net or a pin first: a part alone has more than one", 1);
        return chain_tab(false);
    }
    if (sources.empty()) return status_.notify("No top-level ports and no firmware pins found to follow (a constraint file, or #define LED_PIN ...)", 1);
    // The line that sets a pin: a constraint, or the .ioc's.
    if (pins_constraint_file(a.path) || a.path.ends_with(".ioc")) {
        const std::string pin = a.path.ends_with(".ioc") ? kicad_port_pin(a.line) : std::string();
        for (size_t s = 0; s < sources.size(); ++s)
            for (const ChainSignal& g : sources[s].signals)
                if (g.set_file == a.path && (g.set_line == a.row || (!pin.empty() && std::ranges::find(g.pins, pin) != g.pins.end()))) return go(s, {g.name});
    }
    // An HDL source: the top's port, or one of a module's that comes out at one.
    if (l.ix && !sources[0].signals.empty() && sources[0].by_number && hdl_source_name(a.path) && !a.word.empty()) {
        const HdlModule* in = nullptr;
        for (const auto& [n, m] : l.ix->modules)
            if (m.at.file == a.path && m.at.line <= a.row && (!in || m.at.line > in->at.line)) in = &m;
        const std::string port = in ? top_port(*l.ix, l.top, in->name, a.word) : a.word;
        std::vector<std::string> bits;
        for (const ChainSignal& g : sources[0].signals)
            if (!port.empty() && g.words.front() == port) bits.push_back(g.name);
        if (!bits.empty()) return go(0, std::move(bits));
    }
    // A firmware's: a name that is a pin, else the pin the line uses.
    if (const ChainSource& fw = sources.back(); !fw.by_number && fw_source_name(a.path)) {
        for (const ChainSignal& g : fw.signals)
            if (std::ranges::find(g.words, a.word) != g.words.end() || (g.file == a.path && g.line == a.row)) return go(sources.size() - 1, {g.name});
        if (const FwPin p = fw_pin_on_line(a.line, a.col); !p.name.empty())
            for (const ChainSignal& g : fw.signals)
                if (std::ranges::find_first_of(g.pins, p.pins) != g.pins.end()) return go(sources.size() - 1, {g.name});
    }
    // Else one of them all.
    std::vector<std::string> rows;
    std::vector<std::pair<size_t, std::string>> which;
    for (size_t s = 0; s < sources.size(); ++s)
        for (const ChainSignal& g : sources[s].signals) {
            const KicadNet* n = nullptr;
            const KicadNode* k = chain_pin(l.design, l.board.chips[s], sources[s], g, &n);
            rows.push_back(g.name + "  " + sources[s].name + (k ? "  " + k->ref + " pin " + k->pin + "  " + n->name : g.pins.empty() ? "  no pin set" : "  " + g.pins.front() + ", not on the board"));
            which.emplace_back(s, g.name);
        }
    status_.choose("Signal to follow", std::move(rows), [which, go](int i) {
        if (i >= 0 && static_cast<size_t>(i) < which.size()) go(which[static_cast<size_t>(i)].first, {which[static_cast<size_t>(i)].second});
    });
}

// The chosen signal's (or net's) way, in its tab; its net lit on the board and in KiCad too.
void KicadProbeFeature::chain_tab(bool again) {
    Ui& u = *ui_;
    const Loaded& l = *u.at;
    SignalChain c;
    if (u.chain_signals.empty()) {
        c = chain_net(l.board, u.chain_net);
    } else if (u.chain_source < l.board.sources.size()) {
        std::vector<size_t> at;
        const std::vector<ChainSignal>& all = l.board.sources[u.chain_source].signals;
        for (size_t i = 0; i < all.size(); ++i)
            if (std::ranges::find(u.chain_signals, all[i].name) != u.chain_signals.end()) at.push_back(i);
        c = chain_signals(l.board, u.chain_source, at);
    }
    if (c.steps.empty()) {
        if (!again) status_.notify(c.why.empty() ? "Nothing to follow on the board" : c.why, 1);
        return;
    }
    DiagramPage page = chain_page(c, l.name, l.root);
    if (again) return panels_.diagram_again(u.chain_doc, std::move(page));
    if (panels_.tab_open(u.chain_doc)) panels_.diagram_again(u.chain_doc, std::move(page)), docs_.show_doc(u.chain_doc);
    else u.chain_doc = panels_.open_diagram(std::move(page));
    if (!c.nets.empty() && (panels_.tab_open(u.doc) || u.link)) choose({c.nets.front(), {}, {}}, false);
    if (!c.notes.empty()) status_.notify(c.notes.front(), 1);
}

// ---- the board's tab

void KicadProbeFeature::show() {
    // (The signal at the cursor is lit in it.)
    const Asked a = asked();
    load([this, a] {
        open_board();
        const Loaded& l = *ui_->at;
        if (a.word.empty() || !ui_->pick.empty()) return;
        for (size_t s = 0; s < l.board.sources.size(); ++s)
            for (const ChainSignal& g : l.board.sources[s].signals) {
                if (std::ranges::find(g.words, a.word) == g.words.end()) continue;
                const KicadNet* n = nullptr;
                if (chain_pin(l.design, l.board.chips[s], l.board.sources[s], g, &n)) return choose({n->name, {}, {}}, false);
            }
    });
}

void KicadProbeFeature::open_board() {
    Ui& u = *ui_;
    if (!u.doc || !panels_.tab_open(u.doc)) {
        Doc* const d = docs_.new_doc();
        d->read_only = true;
        u.doc = d->id;
        u.picture = "board:0";
        static const u8 kClear[4] = {0, 0, 0, 0};
        panels_.picture_made(u.picture, kClear, 1, 1);
        d->image = panels_.picture_view(u.picture);
    }
    docs_.show_doc(u.doc);
    footer();
    paint();
}

// What is chosen: a net, a part or a pin, lit in the tab and (chosen here) in KiCad.
void KicadProbeFeature::choose(BoardPick p, bool from_kicad) {
    Ui& u = *ui_;
    const Loaded& l = *u.at;
    // (A pin is of its net; a net named as only the layout has it is found by its pads.)
    if (!p.part.empty() && !p.pin.empty()) {
        const KicadNet* n = kicad_net_at(l.design, p.part, p.pin);
        p.net = n ? n->name : std::string();
    } else if (!p.net.empty() && !kicad_net_named(l.design, p.net)) {
        if (const KicadCopper* c = l.layout.net(p.net))
            for (const KicadNode& k : c->pads)
                if (const KicadNet* n = kicad_net_at(l.design, k.ref, k.pin)) {
                    p.net = n->name;
                    break;
                }
    }
    u.pick = p;
    u.on.clear();
    if (!p.net.empty())
        for (const std::string& name : chain_net(l.board, p.net).nets)
            if (const KicadNet* n = kicad_net_named(l.design, name); n && (name == p.net || !chain_power(*n)))
                for (const auto& s : chain_on_net(l.board, *n))
                    if (std::ranges::find(u.on, s) == u.on.end()) u.on.push_back(s);
    if (!from_kicad && u.link) {
        std::vector<std::string> ids;
        if (!p.pin.empty()) {
            for (const auto& [id, of] : l.layout.items)
                if (of.part == p.part && of.pin == p.pin) ids.push_back(id);
        } else if (!p.part.empty()) {
            if (const KicadPlaced* k = l.layout.part(p.part); k && !k->id.empty()) ids = {k->id};
        } else if (const KicadNet* n = kicad_net_named(l.design, p.net)) {
            bool there = false;
            for (const KicadNode& k : n->nodes)
                if (const KicadCopper* c = l.layout.net(l.layout.net_at(k.ref, k.pin, &there))) {
                    ids = c->ids;
                    break;
                }
        }
        u.link->choose(p, std::move(ids));
    }
    if (!panels_.tab_open(u.doc)) return;
    const SketchShown shown = u.shown();
    if (!p.empty() && !sketch_has(l.drawings[u.drawing], shown))
        for (size_t i = 0; i < l.drawings.size(); ++i)
            if (sketch_has(l.drawings[i], shown)) {
                u.drawing = i;
                break;
            }
    u.to_view = !p.empty();
    footer();
    paint();
    status_.redraw();
}

// The picture made again, on a worker, as the tab now stands.
void KicadProbeFeature::paint() {
    Ui& u = *ui_;
    Doc* const tab = docs_.find_doc(u.doc);
    if (!u.at || !tab || !tab->image) return;
    const TabLooks lk = panels_.tab_looks();
    u.theme = lk.theme_gen, u.px = lk.font->px();
    SketchStyle st;
    md_ink_colours(*lk.colours, lk.theme->bg, st.palette.ink);
    std::copy(lk.theme->bg, lk.theme->bg + 3, st.palette.bg);
    st.density = std::max(1.0f, lk.density);
    st.size = lk.font->px() / st.density;
    const u64 gen = ++u.paint_gen;
    ++u.busy;
    SketchShown shown = u.shown();
    const BoardSketch& s = u.at->drawings[u.drawing];
    shown.heading = u.at->name + " \xC2\xB7 " + (s.layout ? "layout" : s.name == "/" ? "schematic" : "sheet " + s.name) + (u.pick.empty() ? "" : " \xC2\xB7 " + words_at(u.at->design, u.pick));
    tab->title = "Board: " + u.at->name;
    std::weak_ptr<Ui> weak = ui_;
    tasks_.job([this, weak, gen, st, shown = std::move(shown), at = u.at, drawing = u.drawing, path = lk.font->path(), index = lk.font->index(), fallbacks = font_fallbacks()](std::stop_token) mutable -> std::function<void()> {
        DiagramFont font;
        font.open(path, index, fallbacks);
        st.font = &font;
        auto where = std::make_shared<SketchAt>();
        auto img = std::make_shared<RasterImage>(sketch_draw(at->drawings[drawing], shown, st, where.get()));
        return [this, weak, gen, img, where] {
            const std::shared_ptr<Ui> owner = weak.lock();
            if (!owner) return;
            Ui& o = *owner;
            --o.busy;
            Doc* const d = docs_.find_doc(o.doc);
            if (gen != o.paint_gen || !d || !d->image) return;
            o.picture = "board:" + std::to_string(gen) + "/" + d->title;  // (the picture tab's bottom row shows what is after the slash)
            panels_.picture_made(o.picture, img->pixels().data(), img->w(), img->h(), true);
            ImageTabs::repoint(*d->image, o.picture);
            o.drawn = *where, o.w = img->w(), o.h = img->h();
            ImageTabs::drawn(*d->image, static_cast<double>(where->scale), 0);
            if (RasterPoint m; std::exchange(o.to_view, false) && sketch_middle(o.at->drawings[o.drawing], o.drawn, o.shown(), &m))
                ImageTabs::reveal(*d->image, static_cast<double>(m.x / o.drawn.w), static_cast<double>(m.y / o.drawn.h));
            views_.pictures_unmade([&](const std::string& n) { return !n.starts_with("board:") || n == o.picture; });
            status_.redraw();
        };
    });
}

void KicadProbeFeature::sync() {
    if (!ui_ || !ui_->at || !panels_.tab_open(ui_->doc)) return;
    Ui& u = *ui_;
    const TabLooks lk = panels_.tab_looks();
    if (u.theme != lk.theme_gen || u.px != lk.font->px()) paint();
    // (KiCad has saved the schematic or the layout.)
    const auto now = std::chrono::steady_clock::now();
    if (u.busy || kicad_.busy() || now - u.looked < std::chrono::seconds(1)) return;
    u.looked = now;
    if (written(u.at->sch) != u.at->sch_written) saved(u.at->sch);
    else if (written(u.at->pcb) != u.at->pcb_written) saved(u.at->pcb);
}

// The bottom row: what is chosen, whose signal it is, how it is routed; and its keys.
void KicadProbeFeature::footer() {
    Ui& u = *ui_;
    const Doc* const d = docs_.find_doc(u.doc);
    if (!d || !d->image || !u.at) return;
    const Loaded& l = *u.at;
    std::string info;
    if (u.pick.empty()) {
        info = flow_count(l.design.parts.size(), "part", "parts") + ", " + flow_count(l.design.nets.size(), "net", "nets");
    } else {
        info = words_at(l.design, u.pick);
        for (size_t i = 0; i < u.on.size() && i < 3; ++i) {
            const ChainSource& s = l.board.sources[u.on[i].first];
            const ChainSignal& g = s.signals[u.on[i].second];
            info += " \xC2\xB7 " + g.name + " (" + s.name + (g.pins.empty() ? "" : ", " + g.pins.front()) + ")";
        }
        if (const KicadCopper* c = u.pick.part.empty() ? l.layout.net(u.pick.net) : nullptr) info += " \xC2\xB7 " + kicad_copper_words(*c);
    }
    if (u.link) info += u.linked.empty() ? " \xC2\xB7 no KiCad running yet" : " \xC2\xB7 linked";
    std::vector<std::pair<std::string, std::string>> keys;
    if (l.drawings.size() > 1) keys.push_back({"Tab", "next drawing"});
    keys.push_back({"/", "find"});
    if (!u.pick.empty()) {
        if (!u.on.empty()) keys.push_back({"Enter", "its source"});
        if (!u.pick.net.empty()) keys.push_back({"t", "follow it"});
        keys.push_back({"z", u.around ? "all of it" : "round it"});
    }
    keys.push_back({"L", u.link ? "unlink KiCad" : "link KiCad"});
    keys.push_back({"+ - 0", "zoom"});
    ImageTabs::footer(*d->image, info, std::move(keys));
}

void KicadProbeFeature::find() {
    const Loaded& l = *ui_->at;
    std::vector<std::string> rows;
    std::vector<BoardPick> picks;
    for (const KicadNet& n : l.design.nets) {
        if (kicad_unconnected(n)) continue;
        std::string row = n.name;
        for (const auto& [s, g] : chain_on_net(l.board, n)) row += "  " + l.board.sources[s].signals[g].name + " (" + l.board.sources[s].name + ")";
        rows.push_back(std::move(row)), picks.push_back({n.name, {}, {}});
    }
    for (const KicadPart& p : l.design.parts) rows.push_back(p.ref + "  " + p.value), picks.push_back({{}, p.ref, {}});
    status_.choose("Net or part", std::move(rows), [this, picks](int i) {
        if (ui_ && ui_->at && i >= 0 && static_cast<size_t>(i) < picks.size()) choose(picks[static_cast<size_t>(i)], false);
    });
}

// The sources' place of the signal on what is chosen.
void KicadProbeFeature::source() {
    const Ui& u = *ui_;
    if (u.pick.empty()) return status_.notify("Choose a net first: a click, or /");
    if (u.on.empty()) return status_.notify("No port or firmware pin is on " + words_at(u.at->design, u.pick), 1);
    std::vector<std::string> rows;
    std::vector<std::pair<std::string, u32>> places;
    for (const auto& [s, g] : u.on) {
        const ChainSignal& of = u.at->board.sources[s].signals[g];
        const bool declared = !of.file.empty();
        places.emplace_back(declared ? of.file : of.set_file, declared ? of.line : of.set_line);
        rows.push_back(of.name + "  " + u.at->board.sources[s].name + "  " + std::string(path_base(places.back().first)) + ":" + std::to_string(places.back().second));
    }
    auto go = [this, places](int i) {
        if (i >= 0 && static_cast<size_t>(i) < places.size()) docs_.go_to(places[static_cast<size_t>(i)].first, places[static_cast<size_t>(i)].second, 1);
    };
    if (places.size() == 1) return go(0);
    status_.choose("Go to", std::move(rows), go);
}

bool KicadProbeFeature::click(Doc& d, float px, float py) {
    if (!ui_ || !ui_->at || d.id != ui_->doc || !d.image) return false;
    double ix = 0, iy = 0;
    if (!ImageTabs::picture_at(*d.image, px, py, &ix, &iy)) return false;
    const SketchAt& at = ui_->drawn;
    const BoardPick p = sketch_hit(ui_->at->drawings[ui_->drawing], at, static_cast<float>(ix) / at.scale, static_cast<float>(iy) / at.scale);
    if (p.empty()) return false;
    choose(p, false);
    ui_->to_view = false;  // (it is where the mouse is)
    return false;  // (the press may still move the picture)
}

bool KicadProbeFeature::key(const SDL_KeyboardEvent& k) {
    if (!ui_ || !ui_->at || !ui_->doc || !panels_.tab_in_front(ui_->doc)) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
    Ui& u = *ui_;
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    const auto take = [&] { panels_.key_taken(); };
    if (std::exchange(u.g, false) && k.key == SDLK_D && !shift) return take(), source(), true;
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER: return take(), source(), true;
        case SDLK_G:
            if (shift) return false;
            u.g = true;
            return take(), true;
        case SDLK_TAB: {
            take();
            const size_t n = u.at->drawings.size();
            u.drawing = (u.drawing + (shift ? n - 1 : 1)) % n;
            u.to_view = !u.pick.empty();
            break;
        }
        case SDLK_SLASH: return take(), find(), true;
        case SDLK_T:
            if (shift) return false;
            take();
            follow_now(asked());
            return true;
        case SDLK_Z:
            if (shift) return false;
            take();
            if (u.pick.empty()) return status_.notify("Choose a net or a part first: a click, or /"), true;
            u.around = !u.around;
            break;
        case SDLK_L:
            if (!shift) return false;
            take();
            link();
            return true;
        case SDLK_R:
            if (shift) return false;
            take();
            load([this] { choose(ui_->pick, true); });
            return true;
        case SDLK_ESCAPE:
            if (u.pick.empty()) return false;
            take();
            u.around = false;
            choose({}, false);
            return true;
        default: return false;
    }
    footer();
    paint();
    status_.redraw();
    return true;
}

// ---- the link

void KicadProbeFeature::link() {
    Ui& u = ui();
    if (u.link) {
        u.link.reset();
        u.linked.clear();
        footer();
        status_.redraw();
        return status_.notify("No longer linked with KiCad");
    }
    load([this] {
        Ui& at = *ui_;
        if (at.link) return;
        if (!panels_.tab_open(at.doc)) open_board();
        std::weak_ptr<Ui> weak = ui_;
        at.link = std::make_unique<KicadLink>(kicad_link_options(at.at->pcb), [this, weak, main = tasks_.main_queue().handle()] {
            main.post([this, weak] {
                if (!weak.expired()) heard();
            });
        });
        if (!at.pick.empty()) choose(at.pick, false);
        footer();
    });
}

void KicadProbeFeature::heard() {
    Ui& u = *ui_;
    if (!u.link || !u.at) return;
    const Loaded& l = *u.at;
    for (const KicadEvent& e : u.link->take()) {
        if (e.kind == KicadEvent::kState) {
            u.linked = e.words;
            status_.notify(e.words.empty() ? "No KiCad to link with yet: start its schematic or layout editor on its own, or enable its API (Preferences, Plugins)" : "Linked with " + e.words, e.words.empty() ? 1 : 0);
            footer();
            continue;
        }
        BoardPick p = e.pick;
        if (e.kind == KicadEvent::kIds) {
            // One thing selected is it; more, their net where they are of one.
            size_t known = 0;
            for (const std::string& id : e.ids) {
                const auto it = l.layout.items.find(id);
                if (it == l.layout.items.end()) continue;
                if (++known == 1 || p.empty()) p = it->second;
                else if (!p.net.empty() && it->second.net == p.net) p = {p.net, {}, {}};
                else break;
            }
            if (!known && !e.ids.empty()) {
                status_.notify("What is selected in KiCad is not in the layout's file yet: save it there", 1);
                continue;
            }
        }
        if (p == u.pick) continue;
        choose(p, true);
        if (!p.empty() && !panels_.tab_in_front(u.doc)) {
            std::string s = "KiCad: " + words_at(l.design, u.pick);
            for (const auto& [src, g] : u.on) s += " \xC2\xB7 " + l.board.sources[src].signals[g].name + " (" + l.board.sources[src].name + ")";
            status_.notify(s);
        }
    }
    status_.redraw();
}

// ---- as the tests see it

std::string KicadProbeFeature::dump() const {
    if (!ui_ || !ui_->at) return "no board";
    const Ui& u = *ui_;
    const Loaded& l = *u.at;
    const BoardSketch& s = l.drawings[u.drawing];
    std::string out = l.name + " | " + (s.layout ? "layout" : "sheet " + s.name) + " | " + std::to_string(l.drawings.size()) + " drawings";
    for (size_t i = 0; i < l.board.sources.size(); ++i)
        out += " | " + l.board.sources[i].name + " " + (l.board.chips[i].ref.empty() ? "nowhere" : l.board.chips[i].ref) + " " + std::to_string(l.board.chips[i].found) + "/" + std::to_string(l.board.chips[i].asked);
    if (!u.pick.empty()) out += " | chosen " + words_at(l.design, u.pick) + (sketch_has(s, u.shown()) ? "" : " (not here)");
    for (const auto& [src, g] : u.on) out += " | " + l.board.sources[src].signals[g].name + " (" + l.board.sources[src].name + ")";
    if (u.around) out += " | round it";
    if (u.link) out += " | link: " + (u.linked.empty() ? "nothing" : u.linked);
    return out;
}

bool KicadProbeFeature::window_at(const std::string& what, float* px, float* py) const {
    if (!ui_ || !ui_->at) return false;
    const Doc* const d = docs_.find_doc(ui_->doc);
    if (!d || !d->image) return false;
    SketchShown s;
    const size_t dot = what.find('.');
    if (kicad_net_named(ui_->at->design, what)) s.pick.net = what;
    else s.pick.part = what.substr(0, dot), s.pick.pin = dot == std::string::npos ? std::string() : what.substr(dot + 1);
    RasterPoint m;
    if (!sketch_middle(ui_->at->drawings[ui_->drawing], ui_->drawn, s, &m)) return false;
    return ImageTabs::window_at(*d->image, static_cast<double>(m.x * ui_->drawn.scale), static_cast<double>(m.y * ui_->drawn.scale), px, py);
}

}  // namespace blit

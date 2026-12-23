// The flash's layout and the memory regions' use (appflashlayout.hpp), read
// on a worker: for "Show the flash layout", which opens its picture (and
// gives an open one its page again), and as a build ends. What is wrong is in
// the Problems list, in place of the last build's; a message says it once,
// and again only when it has changed.
#include "appflashlayout.hpp"

#include <algorithm>
#include <initializer_list>
#include <memory>
#include <utility>
#include <vector>

#include "build.hpp"
#include "buildscan.hpp"
#include "config.hpp"
#include "flashfind.hpp"
#include "flashlayout.hpp"
#include "memmap.hpp"
#include "regionuse.hpp"
#include "remote.hpp"

namespace blit {

struct FlashLayoutFeature::Ui {
    struct Read {
        std::vector<FlashLayout> layouts;
        RegionRead regions;
        std::string root;
        bool built = false;  // (its layout was read too: the build went well)
    };
    int busy = 0;
    u64 tab = 0;
    Read last;
    std::string said;  // the message last given
    u64 layout_problems = 0, region_problems = 0;  // (their sets in the Problems list)
};

namespace {

// What only runs a program, or writes the board, builds nothing.
bool may_build(const std::string& kind) {
    return std::ranges::none_of(std::initializer_list<std::string_view>{"flash", "program", "monitor", "simulation", "test"}, [&](std::string_view k) { return kind == k; });
}

BuildProblem problem(u8 severity, const std::string& text, const std::string& file, u32 line, const std::string& otherwise) {
    BuildProblem b;
    b.path = file.empty() ? otherwise : file, b.line = std::max(line, 1u), b.severity = severity, b.message = text;
    return b;
}

}  // namespace

FlashLayoutFeature::FlashLayoutFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), ui_(std::make_unique<Ui>()) {}
FlashLayoutFeature::~FlashLayoutFeature() = default;

bool FlashLayoutFeature::busy() const { return ui_->busy > 0; }

FlashAsk FlashLayoutFeature::ask() const {
    FlashAsk a;
    a.root = workspace_.build_root();
    const BuildTask* c = build_.board_config();
    if (!c) c = build_.run_config();
    if (c) {
        a.board = c->board;
        a.elf = !c->board.elf.empty() ? c->board.elf : c->program;
    }
    for (const BuildTask& t : build_.build_tasks())
        if (!t.config && !t.cmd.empty()) a.commands.push_back(t.cmd);
    return a;
}

void FlashLayoutFeature::show() {
    const std::string root = workspace_.build_root();
    if (root.empty()) return status_.notify("Open a folder first");
    if (!build_.built_for(root)) return build_.when_built([this] { show(); });
    ++ui_->busy;
    tasks_.job([this, a = ask()](std::stop_token stop) mutable -> std::function<void()> {
        Ui::Read r;
        r.root = a.root, r.built = true;
        r.regions = regions_read(a.root, a.elf, {}, 0, stop);
        a.regions = r.regions.regions;
        r.layouts = flash_layouts(a, stop);
        return [this, r = std::move(r)]() mutable {
            --ui_->busy;
            ui_->last = std::move(r);
            if (ui_->last.layouts.empty())
                return status_.notify("Nothing says what the flash holds: a build of ESP-IDF or Zephyr, a Makefile or script that writes it, or \"parts\" in run.json's board (docs/embedded.md, \"What the flash will hold\")", 1);
            problems(true);
            const int full = workspace_.config().region_warn;
            DiagramPage page = flash_page(ui_->last.layouts, full, ui_->last.root);
            if (ui_->tab && docs_.find_doc(ui_->tab)) panels_.diagram_again(ui_->tab, page);
            ui_->tab = panels_.open_diagram(std::move(page));
        };
    });
}

void FlashLayoutFeature::built(const std::string& kind, const std::string& log, int status, i64 started_at) {
    if (!may_build(kind)) return;
    const std::string root = workspace_.build_root();
    if (root.empty() || !build_.built_for(root)) return;
    // (Only a project with a board, or one whose linker says how full its regions are, is looked at.)
    const bool said = log.find("Memory region") != std::string::npos || log.find("overflowed by ") != std::string::npos;
    const BuildTask* const c = build_.board_config();
    if (!said && !c && !ui_->tab) return;
    ++ui_->busy;
    tasks_.job([this, a = ask(), log = said ? log : std::string(), status, started_at](std::stop_token stop) mutable -> std::function<void()> {
        Ui::Read r;
        r.root = a.root, r.built = status == 0;
        r.regions = regions_read(a.root, a.elf, log, started_at, stop);
        if (r.built) {
            a.regions = r.regions.regions.empty() ? regions_read(a.root, a.elf, {}, 0, stop).regions : r.regions.regions;
            r.layouts = flash_layouts(a, stop);
        }
        return [this, r = std::move(r)]() mutable {
            --ui_->busy;
            // (Nothing linked by this run: the last one's regions stand.)
            const bool linked = !r.regions.regions.empty();
            if (!linked) r.regions = std::move(ui_->last.regions);
            if (!r.built) r.layouts = std::move(ui_->last.layouts);
            ui_->last = std::move(r);
            problems(false);
            if (ui_->tab && !docs_.find_doc(ui_->tab)) ui_->tab = 0;
            if (ui_->tab && ui_->last.built && !ui_->last.layouts.empty()) panels_.diagram_again(ui_->tab, flash_page(ui_->last.layouts, workspace_.config().region_warn, ui_->last.root));
        };
    });
}

// What was read last, in the Problems list; a message for the worst of it (quiet: none).
void FlashLayoutFeature::problems(bool quiet) {
    Ui& u = *ui_;
    const int full = workspace_.config().region_warn;
    std::vector<BuildProblem> regions, layout;
    std::string worst, all;
    u8 severity = 3;
    size_t count = 0;
    auto hear = [&](u8 s, const std::string& text) {
        all += text + "\n", ++count;
        if (s < severity) severity = s, worst = text;
    };
    for (const RegionWarning& w : region_warnings(u.last.regions.regions, full)) {
        regions.push_back(problem(w.severity, w.text, w.file, w.line, u.last.regions.map.empty() ? u.last.root : u.last.regions.map));
        hear(w.severity, w.text);
    }
    for (const FlashLayout& l : u.last.layouts)
        for (const FlashIssue& i : flash_check(l, full)) {
            layout.push_back(problem(i.severity, i.text, i.file, i.line, u.last.root + "/.blit/run.json"));
            hear(i.severity, i.text);
        }
    auto list = [&](u64* set, const char* title, std::vector<BuildProblem> found) {
        if (*set) build_.forget_problems(*set);
        if (!found.empty()) panels_.problems(set, title, std::move(found));
    };
    list(&u.region_problems, "Memory regions", std::move(regions));
    list(&u.layout_problems, "Flash layout", std::move(layout));
    if (all == u.said) return;
    u.said = all;
    if (quiet || worst.empty()) return;
    const std::string text = worst + (count > 1 ? " (and " + std::to_string(count - 1) + " more in the Problems tab)" : "");
    if (u.last.layouts.empty()) status_.notify(text, severity == 1 ? 2 : 1, all);
    else status_.notify_act(text, severity == 1 ? 2 : 1, "Show the flash", [this] { show(); });
}

std::string FlashLayoutFeature::dump() const {
    std::string out;
    const int full = workspace_.config().region_warn;
    auto from_root = [&](const std::string& p) { return p.starts_with(ui_->last.root + "/") ? p.substr(ui_->last.root.size() + 1) : p; };
    auto place = [&](const std::string& file, u32 line) { return file.empty() ? std::string() : " [" + from_root(file) + ":" + std::to_string(line) + "]"; };
    for (const RegionUse& r : ui_->last.regions.regions)
        out += "region " + r.name + " " + mem_words(r.used) + " of " + mem_words(r.length) + (r.over ? ", over by " + mem_words(r.over) : "") + place(r.file, r.line) + "\n";
    for (const RegionWarning& w : region_warnings(ui_->last.regions.regions, full)) out += (w.severity == 1 ? "error " : "warning ") + w.text + "\n";
    for (const FlashLayout& l : ui_->last.layouts) {
        out += "flash " + l.name + " " + (l.size ? mem_words(l.size) : "?") + " from " + l.source + "\n";
        for (const FlashSlot& s : l.slots) out += "  slot " + s.name + " " + mem_hex(s.at) + "+" + mem_hex(s.size) + place(s.file, s.line) + "\n";
        for (const FlashPiece& p : l.pieces) out += "  piece " + p.name + " " + mem_hex(p.at) + "+" + mem_hex(p.size) + (p.what.empty() ? "" : " (" + p.what + ")") + place(p.file, p.line) + "\n";
        for (const FlashIssue& i : flash_check(l, full)) out += (i.severity == 1 ? "  error " : "  warning ") + i.text + place(i.file, i.line) + "\n";
        for (const std::string& n : l.notes) out += "  note " + n + "\n";
    }
    return out.empty() ? "no layout" : out;
}

}  // namespace blit

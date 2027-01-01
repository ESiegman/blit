// "Show the GPIO pins": one list of what each pin is for. The names come
// from the folder's project (pinproject.hpp: its .ioc, its devicetree, its
// sources, its constraints), read on a worker as the tab is opened and as
// one of those files is saved; the modes and levels from the GPIO
// registers of a stopped board (embcheck.hpp), read at each stop. A pin in
// another mode than the one it is set to is marked. Enter goes to the line
// that sets a pin, a assigns it: in the .ioc (appioc.cpp) or the devicetree
// (appdevicetree.cpp).
#include "apppinlist.hpp"

#include <algorithm>
#include <map>
#include <utility>

#include "appdevicetree.hpp"
#include "appioc.hpp"
#include "build.hpp"
#include "embcheck.hpp"
#include "pinlist.hpp"
#include "pinproject.hpp"
#include "pinuse.hpp"
#include "remote.hpp"

namespace blit {

struct PinListFeature::Ui {
    u64 doc = 0;
    std::string root, front;  // where the project was read, and the file in front as it was asked for
    std::shared_ptr<const PinProject> project;
    bool reading = false;
    u64 read_gen = 0, regs_gen = 0;
    std::map<char, GpioRegs> ports;  // at the last stop
    std::string regs_why;            // why there are none
    PinList shown;
    std::vector<PinListRow> rows;
};

PinListFeature::PinListFeature(IocFeature& cubemx, DevicetreeFeature& devicetree, BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DebugAccess& debug)
    : cubemx_(cubemx), devicetree_(devicetree), docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), debug_(debug), ui_(std::make_shared<Ui>()) {
    cubemx_.on_written([this](const std::string& path) { saved(path); });
}
PinListFeature::~PinListFeature() = default;

void PinListFeature::show() {
    Ui& ui = *ui_;
    if (ui.root != workspace_.build_root()) ui.front.clear(), ui.project.reset(), ui.ports.clear();  // (they were another project's)
    if (const std::string front = docs_.front_file(); !front.empty()) ui.front = front;  // (none: this tab is the one in front)
    if (!panels_.view_open(&ui.doc, "GPIO")) return;
    debug_.view_faults(ui.doc);  // (a pin in the wrong mode in the colour of an error)
    read();
    registers();
}

void PinListFeature::read() {
    Ui& ui = *ui_;
    ui.root = workspace_.build_root();
    if (ui.root.empty() || is_remote(ui.root)) return ui.reading = false, ui.project.reset(), fill();
    ui.reading = true;
    PinAsk ask{ui.root, is_remote(ui.front) ? std::string() : ui.front, devicetree_.chosen(ui.root)};
    std::weak_ptr<Ui> weak = ui_;
    tasks_.job([this, weak, ask = std::move(ask), gen = ++ui.read_gen](std::stop_token stop) -> std::function<void()> {
        auto p = std::make_shared<const PinProject>(pin_project(ask, stop));
        return [this, weak, p, gen] {
            const std::shared_ptr<Ui> u = weak.lock();
            if (!u || gen != u->read_gen) return;
            u->reading = false, u->project = p;
            fill();
        };
    });
}

void PinListFeature::registers() {
    Ui& ui = *ui_;
    const BuildTask* c = build_.debug_board_config();
    if (!c) c = build_.board_config();
    const std::string chip = c ? c->board.chip : std::string();
    const auto none = [&](std::string why) { ui.regs_why = std::move(why), fill(); };
    if (!debug_.board_stopped()) return none("No board is stopped: the pins are read at each stop (F5 starts a session)");
    const std::map<char, u64> at = gpio_ports(debug_.svd(), chip);
    if (at.empty()) return none(chip.empty() ? "The board's chip is not known (its run configuration's chip): its GPIO's addresses are not" : "The GPIO's addresses of " + chip + " are not known");
    const u64 gen = ++ui.regs_gen;
    auto ports = std::make_shared<std::map<char, GpioRegs>>();
    auto pending = std::make_shared<size_t>(at.size());
    std::weak_ptr<Ui> weak = ui_;
    for (const auto& [port, base] : at)
        debug_.read_memory(base, kGpioBytes, [this, weak, gen, port, ports, pending](std::string bytes, u64) {
            const std::shared_ptr<Ui> u = weak.lock();
            if (!u || gen != u->regs_gen) return;
            if (bytes.size() >= kGpioBytes) ports->emplace(port, gpio_regs(bytes));
            if (--*pending) return;
            u->ports = std::move(*ports);
            u->regs_why = u->ports.empty() ? "No port could be read" : "";
            fill();
        });
}

void PinListFeature::stopped() {
    if (ui_->doc && docs_.find_doc(ui_->doc)) registers();
}

void PinListFeature::saved(const std::string& path) {
    if (ui_->doc && panels_.tab_open(ui_->doc) && (!ui_->project || ui_->project->made_of(path))) read();
}

// The tab's text made anew, the cursor on the pin it was on.
void PinListFeature::fill() {
    Ui& ui = *ui_;
    if (!panels_.tab_open(ui.doc)) return;
    const i64 at = std::max<i64>(0, panels_.tab_cursor_line(ui.doc));
    const PinListRow was = static_cast<size_t>(at) < ui.rows.size() ? ui.rows[static_cast<size_t>(at)] : PinListRow{};
    ui.shown = ui.project ? ui.project->list : PinList{};
    for (const auto& [port, regs] : ui.ports) pins_live(&ui.shown, port, regs);
    ui.shown.sort();
    PinListHead head;
    if (ui.project) head.from = ui.project->from, head.notes = ui.project->notes;
    if (!ui.regs_why.empty()) head.notes.push_back(ui.regs_why);
    head.live = !ui.ports.empty(), head.reading = ui.reading && !ui.project;
    ChipText t;
    ui.rows.clear();
    pin_list_text(&t, &ui.rows, ui.shown, head);
    i64 line = at;
    if (!was.pin.empty())
        if (const auto it = std::ranges::find_if(ui.rows, [&](const PinListRow& r) { return r.pin == was.pin && r.fpga == was.fpga; }); it != ui.rows.end()) line = it - ui.rows.begin();
    if (!t.text.empty()) t.text.pop_back();
    panels_.view_fill(ui.doc, std::move(t.text), std::move(t.off), std::move(t.style), std::clamp<i64>(line, 0, std::max<i64>(0, static_cast<i64>(ui.rows.size()) - 1)), 0);
}

void PinListFeature::assign(const std::string& pin, bool fpga) {
    Ui& ui = *ui_;
    const ChipPin* p = ui.shown.find(pin, fpga);
    if (!p || !ui.project) return;
    const auto of = [&](PinUse::From from) -> const PinUse* {
        const auto it = std::ranges::find(p->uses, from, &PinUse::from);
        return it == p->uses.end() ? nullptr : &*it;
    };
    if (fpga) return status_.notify("An FPGA's pins are assigned in its own tab: \"Show the pins\"", 1);
    const PinUse* const dt = of(PinUse::kDevicetree);
    if (dt && !of(PinUse::kCubeMx)) return devicetree_.assign(ui.project->tree, ui.project->source, dt->index);
    if (!ui.project->ioc.empty()) return cubemx_.assign(ui.project->ioc, p->name);
    if (ui.project->tree && !p->set()) return status_.notify(p->name + " is free: a on the pin of a device puts that on another, this one too", 1);
    if (p->set()) return status_.notify("Only the sources name " + p->name + ": Enter goes to the line that does", 1);
    status_.notify("No CubeMX project and no devicetree here to assign " + p->name + " in", 1);
}

bool PinListFeature::key(const SDL_KeyboardEvent& k) {
    Ui& ui = *ui_;
    if (!ui.doc || !panels_.tab_in_front(ui.doc) || k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT) || !panels_.view_keys()) return false;
    const i64 line = panels_.tab_cursor_line(ui.doc);
    const PinListRow row = line >= 0 && static_cast<size_t>(line) < ui.rows.size() ? ui.rows[static_cast<size_t>(line)] : PinListRow{};
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER: {
            panels_.key_taken();
            const ChipPin* p = row.pin.empty() ? nullptr : ui.shown.find(row.pin, row.fpga);
            if (!p) return true;
            const PinUse* u = p->set();
            if (!u) return status_.notify(p->name + " is set nowhere", 1), true;
            if (u->file.empty()) return status_.notify("No source is known for " + p->name, 1), true;
            if (u->from == PinUse::kCubeMx) cubemx_.go_to_line(u->file, u->line);
            else docs_.go_to(u->file, u->line, 1);
            return true;
        }
        case SDLK_A:
            panels_.key_taken();
            if (!row.pin.empty()) assign(row.pin, row.fpga);
            return true;
        case SDLK_R: panels_.key_taken(), read(), registers(); return true;
        default: return false;
    }
}

std::string PinListFeature::dump() const {
    if (!ui_->doc || !panels_.tab_open(ui_->doc)) return "no such tab";
    std::string s = panels_.tab_text(ui_->doc);
    std::ranges::replace(s, '\n', '|');
    return s;
}

}  // namespace blit

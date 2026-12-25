// ESP-IDF's and PlatformIO's tasks that are blit's own (buildsdk.cpp's
// finders give them: BuildTask::action): Flash runs "Flash the board" on
// the project's firmware (appflash.cpp), Monitor opens its board's serial
// port in a serial tab (appserial.cpp's), at the speed the project says.
// The board is the run configuration's that has one, if one does (the
// probe and port chosen for it), with what it leaves unsaid taken from the
// project (its ELF, chip, speed and tools); else the project's alone. A
// board with no port known is looked for among the USB devices plugged in,
// on a worker: the one port that a board of its chip could be on is opened,
// several are offered to choose from (the choice kept for the folder while
// blit runs), and none is said.
#include <SDL3/SDL.h>

#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>

#include "appfirmware.hpp"
#include "build.hpp"
#include "config.hpp"
#include "doc.hpp"
#include "flash.hpp"
#include "missing.hpp"
#include "probes.hpp"
#include "remote.hpp"
#include "serial.hpp"
#include "serialtab.hpp"
#include "termtabs.hpp"
#include "usb.hpp"
#include "wake.hpp"

namespace blit {

namespace {

void wake() {
    post_wake(Wake::kFirmware);
}

// The family a chip is of, as the ports are chosen by.
bool rp_chip(std::string_view chip) { return chip.starts_with("rp2") || chip.starts_with("RP2"); }

}  // namespace

std::vector<ProbeRow> board_ports(const Board& b, const std::vector<UsbDevice>& devices) {
    std::vector<ProbeRow> out;
    const bool esp = esp_chip(b.chip), rp = rp_chip(b.chip);
    for (ProbeRow& r : probe_rows(devices)) {
        if (r.port.empty()) continue;
        const bool fits = esp ? r.kind == "esp-usb-jtag" || r.kind == "esp-usb-bridge" || r.kind == "cp210x" || r.kind == "ch340" : rp && r.usb.starts_with("2e8a:");
        if (fits) out.push_back(std::move(r));
    }
    return out;
}

std::string esp_port_here(std::string_view chip, const std::string& port) {
    if (!port.empty()) return port;
    Board b;
    b.chip = esp_chip(chip) ? std::string(chip) : std::string("esp32");
    const std::vector<ProbeRow> ports = board_ports(b, usb_list());
    return ports.size() == 1 ? ports.front().port : std::string();
}

struct FirmwareFeature::FirmwareUi {
    std::mutex mu;
    // The ports listed for a Monitor (mu): the task, and the rows.
    struct Listed {
        BuildTask task;
        std::vector<ProbeRow> ports;
    };
    std::optional<Listed> listed;
    bool busy = false;
    std::unordered_map<std::string, std::string> chosen;  // by folder: the port chosen from several
    // A task run on the board by a tool of its own: the board borrowed for
    // it (devicedesk.hpp), how it leaves it, and its run.
    u64 loan = 0;
    DeviceClaim want;
    DeviceLeft left;
    u64 holding = 0;
    bool asking = false;  // (those who have the board are letting go of it)
    // Last, so that it is joined first, while all it uses is still there.
    std::jthread worker;
};

BuildTask FirmwareFeature::board(const BuildTask& task) {
    BuildTask c = task;
    const BuildTask* user = build_.board_config();  // (the Run button's run configuration if it has a board, else the first that has one)
    // (The port chosen for its Monitor, from several, where nothing names one:
    // its Flash's too, so that a serial tab on it lets go of it for the flash.)
    auto chosen_port = [this](Board* b) {
        if (!b->port.empty() || !b->probe.empty() || !firmwareui_) return;
        if (const auto it = firmwareui_->chosen.find(workspace_.build_root()); it != firmwareui_->chosen.end()) b->port = it->second;
    };
    if (!user || !user->config) {
        chosen_port(&c.board);
        return c;
    }
    Board b = user->board;  // (its word first)
    const Board& own = task.board;
    if (b.elf.empty()) b.elf = own.elf;
    if (b.chip.empty()) b.chip = own.chip;
    if (b.flash.empty() && b.probe.empty() && b.probe_kind.empty()) b.flash = own.flash;
    if (b.baud <= 0) b.baud = own.baud;
    b.tool_dirs = own.tool_dirs;
    b.touch = own.touch && (b.flash.empty() || b.flash == "picotool");
    chosen_port(&b);
    c.board = std::move(b);
    c.crash = user->crash;
    return c;
}

void FirmwareFeature::monitor(const BuildTask& task) {
    const BuildTask c = board(task);
    const std::string root = workspace_.build_root();
    std::string host, there;
    split_remote(root, &host, &there);  // (a board on another machine: its port opened there, by blit's agent)
    if (!firmwareui_) firmwareui_ = std::make_shared<FirmwareUi>();
    FirmwareUi& u = *firmwareui_;
    // Its port, as SerialTab::is takes it: its own (or the one chosen
    // before: firmware_board), else the probe's serial number (its first port).
    SerialPortId id;
    id.path = c.board.port;
    id.host = host;
    if (id.path.empty()) id.serial = c.board.probe;
    if (id.path.empty() && id.serial.empty()) {  // (looked for among those plugged in: a worker's)
        if (u.busy) return;
        if (u.worker.joinable()) u.worker.join();
        u.busy = true;
        u.worker = std::jthread([&u, c, root] {
            std::vector<UsbDevice> devices;
            std::string why;
            usb_list_at(root, &devices, &why);  // (none, when another machine's cannot be listed: said as none plugged in there)
            FirmwareUi::Listed l{c, board_ports(c.board, devices)};
            {
                std::lock_guard lock(u.mu);
                u.listed = std::move(l);
            }
            wake();
        });
        return;
    }
    // (Open already: its tab shown.)
    for (const auto& [d, s] : board_.serial_tabs())
        if (s->is(id.serial, id.path, host)) return terms_.tab_show_docked(d->id, true);
    SerialConfig cfg;
    cfg.baud = c.board.baud > 0 ? static_cast<u32>(c.board.baud) : workspace_.config().serial_baud;
    SerialReturn ret = SerialReturn::kCR;
    serial_return_parse(workspace_.config().serial_line_end, &ret);
    board_.serial_open(id, cfg, ret, &c);  // (its crash dumps decoded with its ELF)
}

void FirmwareFeature::sync() {
    if (!firmwareui_) return;
    FirmwareUi& u = *firmwareui_;
    std::optional<FirmwareUi::Listed> l;
    {
        std::lock_guard lock(u.mu);
        l.swap(u.listed);
    }
    if (!l) return;
    u.busy = false;
    const std::string root = workspace_.build_root();
    std::string host, there;
    split_remote(root, &host, &there);
    auto open = [this, root, task = l->task](const std::string& port) {
        if (!firmwareui_) return;
        firmwareui_->chosen[root] = port;
        monitor(task);
    };
    if (l->ports.empty()) {
        const std::string family = esp_chip(l->task.board.chip) ? "an ESP32's" : rp_chip(l->task.board.chip) ? "an RP2040's" : std::string();
        return status_.notify(family.empty() ? l->task.firmware + "'s board has no serial port (a run configuration's board.serial says it)"
                                     : "No serial port of " + family + " is plugged in to " + machine_name(host),
                      1);
    }
    if (l->ports.size() == 1) return open(l->ports.front().port);
    std::vector<std::string> items;
    for (const ProbeRow& r : l->ports) items.push_back(r.port.substr(r.port.rfind('/') + 1) + "  " + r.name + (r.serial.empty() ? "" : "  " + r.serial));
    status_.choose("Serial port", std::move(items), [ports = l->ports, open](int i) {
        if (i >= 0 && static_cast<size_t>(i) < ports.size()) open(ports[static_cast<size_t>(i)].port);
    });
}

void FirmwareFeature::borrow(const BuildTask& task, std::function<void()> go) {
    if (!firmwareui_) firmwareui_ = std::make_shared<FirmwareUi>();
    FirmwareUi& u = *firmwareui_;
    const BuildTask c = board(task);
    const DeviceClaim want = board_claim(c.board, workspace_.build_root(), "running " + task.name);
    DeviceLeft left = DeviceAfter::kUnknown;
    if (task.kind == "flash") {
        const std::string root = workspace_.build_root();
        std::string elf = c.board.elf;
        if (!elf.empty() && elf[0] != '/' && !is_remote(elf)) elf = root + "/" + elf;
        left = {DeviceAfter::kNewProgram, elf};
    }
    // (The same task run again: the run it replaces ends as this one starts, the board kept.)
    if (u.loan && device_clash(u.want, want)) {
        u.holding = 0, u.want = want, u.left = left;
        return go();
    }
    if (u.asking) return;
    u.asking = true;
    devices_.devices().borrow(want, [this, want, left, name = task.name, go = std::move(go)](u64 loan, const std::string& why) {
        FirmwareUi& v = *firmwareui_;
        v.asking = false;
        if (!loan) return status_.notify(name + " was not run: " + why, 1);
        if (v.loan) devices_.devices().give_back(v.loan, DeviceAfter::kUnknown);  // (another board's, whose run this one replaces)
        v.loan = loan, v.holding = 0, v.want = want, v.left = left;
        go();
    });
}

void FirmwareFeature::running(u64 doc) {
    if (!firmwareui_ || !firmwareui_->loan) return;
    firmwareui_->holding = doc;
    if (!doc) devices_.devices().give_back(std::exchange(firmwareui_->loan, 0), DeviceAfter::kAsWas);
}

void FirmwareFeature::ended(u64 doc, bool well) {
    if (!firmwareui_ || !doc || firmwareui_->holding != doc) return;
    firmwareui_->holding = 0;
    devices_.devices().give_back(std::exchange(firmwareui_->loan, 0), well ? firmwareui_->left : DeviceLeft(DeviceAfter::kUnknown));
}

void FirmwareFeature::settle() {
    if (firmwareui_) tasks_.settle_until([&] { return !firmwareui_->busy; }, 30'000);
}

bool FirmwareFeature::busy() const { return firmwareui_ && (firmwareui_->busy || firmwareui_->asking); }

}  // namespace blit

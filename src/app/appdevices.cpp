// The Devices tab ("Show the devices"): the hardware on this machine, on the
// project's and on others (devices.machines, a machine a serial tab or a
// debugger is on, one added with `a`) in one list, each device with the run
// configurations whose board it is and who is using it, blit's own (the
// desk's claims, devicedesk.hpp) and programs outside it. Rows and text are
// made in devicelist.cpp; here each machine is asked on a thread of its own:
// its USB devices (this one's from the system, another's from blit's agent),
// who has them open, which are not the user's to open, and, when the tab is opened and nobody is using an FPGA
// cable there, which FPGAs openFPGALoader finds. While the tab is on show
// this machine is looked at again every three seconds, and another every
// ten while blit is connected to it.
//
// Enter lists what a device can do, x asks its user to let go of it, r looks
// at every machine again, a adds a machine.
#include <SDL3/SDL.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <map>
#include <utility>

#include "appdevices.hpp"
#include "boards.hpp"
#include "build.hpp"
#include "config.hpp"
#include "devicelist.hpp"
#include "fsio.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "serial.hpp"
#include "strutil.hpp"
#include "usb.hpp"

namespace blit {

namespace {

constexpr const char* kHolder = "devices";
constexpr u64 kHereNs = 3'000'000'000, kThereNs = 10'000'000'000;

bool connected(const std::string& host) {
    return std::ranges::any_of(Remote::all(), [&](const std::shared_ptr<Remote>& r) { return r->host() == host && r->state() == Remote::kReady; });
}

std::string leaf(const std::string& path) { return std::string(path_base(path)); }

std::string host_name(const std::string& host) { return machine_name(host); }

}  // namespace

DeviceHost DevicesFeature::look_at(const std::string& host, int ms) {
    DeviceHost h;
    h.host = host;
    const std::string root = host.empty() ? std::string("/") : remote_prefix(host) + "/";
    if (host.empty()) h.usb = usb_list();
    else if (!usb_list_at(root, &h.usb, &h.why)) return h;
    if (const std::string script = device_outside_script(h.usb); !script.empty()) {
        std::string out;
        if (fs_run(root, script, &out, ms)) {
            h.outside = device_outside_read(out, h.usb, host.empty() ? std::vector<i32>{static_cast<i32>(::getpid())} : std::vector<i32>{});
            h.shut = device_shut_read(out);
        }
    }
    return h;
}

struct DevicesFeature::DevicesUi {
    struct Machine {
        DeviceHost seen;
        bool heard = false;    // (asked once at least, and answered)
        bool looking = false;
        bool by_hand = false;  // (opened, or r: busy until it answers)
        bool want_fpga = false;  // the FPGAs on its cables to be asked for once its devices are listed
        bool fpga_looking = false;
        std::vector<DeviceClaim> asking;  // the cables openFPGALoader is on now
        std::vector<std::function<void(std::string)>> gone;  // those waiting for them
        u64 due_ns = 0;
    };
    u64 tab = 0;
    std::vector<std::string> more;  // machines added with `a`
    std::map<std::string, Machine> machines;
    std::vector<DeviceRow> rows;
    std::vector<int> row_of;
    std::string text, claims;  // as last shown
};

DevicesFeature::DevicesFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build,
                               BoardAccess& board, InputAccess& input, DeviceAccess& devices)
    : panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), board_(board), input_(input), devices_(devices) {
    // (openFPGALoader has a cable to itself while it asks what is on it: a
    // moment, which whoever wants the cable next waits for.)
    devices_.devices().holder({
        .name = kHolder,
        .claims =
            [this] {
                std::vector<DeviceClaim> out;
                if (ui_)
                    for (const auto& [host, m] : ui_->machines) out.insert(out.end(), m.asking.begin(), m.asking.end());
                return out;
            },
        .let_go =
            [this](const DeviceClaim& c, std::function<void(std::string)> gone) {
                const auto m = ui_ ? ui_->machines.find(c.device.host) : std::map<std::string, DevicesUi::Machine>::iterator{};
                if (!ui_ || m == ui_->machines.end() || !m->second.fpga_looking) return gone({});
                m->second.gone.push_back(std::move(gone));
            },
        .take_back = [](const DeviceClaim&, const DeviceLeft&) {},
    });
}

// "Show the devices": the tab, every machine looked at anew.
void DevicesFeature::open() {
    if (!ui_) ui_ = std::make_shared<DevicesUi>();
    input_.keys_to_main(false);  // (a wide list: beside the code, not under it with a serial monitor)
    panels_.view_open(&ui_->tab, "Devices");
    look(true);
    fill();
    // (The run configurations, whose boards the devices are, once they are read.)
    if (const std::string root = workspace_.build_root(); !root.empty() && !build_.built_for(root)) build_.when_built([this] { fill(true); });
}

// This machine, the project's, those named in the settings or added here,
// and any with something of blit's on it, each once.
std::vector<std::string> DevicesFeature::machines() const {
    std::vector<std::string> out;
    auto add = [&](const std::string& h) {
        if (std::ranges::find(out, h) == out.end()) out.push_back(h);
    };
    if (const std::string h = device_host(workspace_.build_root()); !h.empty()) add(h);
    add({});
    for (const std::string& f : workspace_.extra_folders()) add(device_host(f));
    for (const std::string& h : workspace_.config().devices_machines) add(h);
    if (ui_)
        for (const std::string& h : ui_->more) add(h);
    for (const std::string& h : board_.serial_hosts()) add(h);
    return out;
}

std::vector<DeviceBoard> DevicesFeature::boards() const {
    std::vector<DeviceBoard> out;
    const std::string root = workspace_.build_root();
    if (root.empty() || !build_.built_for(root)) return out;
    for (const BuildTask& t : build_.build_tasks())
        if (t.board.set) out.push_back({t.name, t.board.chip, board_device(t.board, device_host(build_.boards_root()))});
    return out;
}

// The machines asked again: all of them, by hand, or those that are due.
void DevicesFeature::look(bool all) {
    DevicesUi& u = *ui_;
    for (const std::string& host : machines()) {
        DevicesUi::Machine& m = u.machines[host];
        if (m.looking) {
            m.by_hand |= all;
            m.want_fpga |= all;
            continue;
        }
        if (!all && (now_ns() < m.due_ns || (m.heard && !host.empty() && !connected(host)))) continue;
        m.looking = true;
        m.by_hand |= all || !m.heard;
        m.want_fpga |= all || !m.heard;
        tasks_.job([this, host](std::stop_token) -> std::function<void()> {
            return [this, host, h = look_at(host)]() mutable {
                DevicesUi::Machine& at = ui_->machines[host];
                at.looking = at.by_hand = false;
                at.due_ns = now_ns() + (host.empty() ? kHereNs : kThereNs);
                // (A cable plugged in since: which FPGA is on it.)
                auto cables = [](const DeviceHost& x) {
                    std::vector<std::string> out;
                    for (const ProbeRow& p : probe_rows(x.usb, x.host))
                        if (p.role == ProbeRole::kFpga) out.push_back(p.usb + p.serial);
                    return out;
                };
                at.want_fpga |= at.heard && h.why.empty() && cables(h) != cables(at.seen);
                at.heard = true;
                h.fpga = std::move(at.seen.fpga);
                at.seen = std::move(h);
                if (std::exchange(at.want_fpga, false)) ask_fpga(host);
                fill(true);
            };
        });
    }
}

// Which FPGAs are on a machine's cables: asked where there is a cable, and
// only while nobody has one (openFPGALoader opens each of them), nor is one
// a microcontroller's debugger.
void DevicesFeature::ask_fpga(const std::string& host) {
    DevicesUi::Machine& m = ui_->machines[host];
    if (m.fpga_looking) return;
    m.seen.fpga.clear();
    const std::vector<ProbeRow> native = probe_rows(m.seen.usb, host);
    std::vector<DeviceClaim> cables;
    for (const ProbeRow& p : native) {
        if (p.role != ProbeRole::kFpga) continue;
        DeviceClaim c;
        c.device = {.host = host, .usb = p.usb, .serial = p.serial, .kind = p.kind, .ports = {}, .address = {}};
        c.part = DevicePart::kDebug;
        c.what = "being asked which FPGA is on it";
        c.holder = kHolder;
        cables.push_back(std::move(c));
    }
    if (cables.empty()) return;
    for (const DeviceClaim& c : cables)
        if (!devices_.devices().in_the_way(c, kHolder).empty()) return;
    const std::string root = workspace_.build_root();
    if (!root.empty() && device_host(build_.boards_root()) == host && build_.built_for(root))
        for (const BuildTask& t : build_.build_tasks())
            if (t.board.set && board_mcu(t.board) && std::ranges::any_of(cables, [&](const DeviceClaim& c) { return same_device(c.device, board_device(t.board, host)); })) return;
    for (const DeviceRow& r : device_rows({m.seen}, {}, {}))
        if (r.kind == DeviceKind::kFpga && std::ranges::any_of(r.outside, [](const DeviceOutside& o) { return o.port.empty(); })) return;
    m.fpga_looking = true;
    m.asking = std::move(cables);
    tasks_.job([this, host, native](std::stop_token) -> std::function<void()> {
        return [this, host, found = fpga_boards(host, native, 15'000)] {
            ui_->machines[host].seen.fpga = found;
            fpga_asked(host);
            fill(true);
        };
    });
}

// It has let go of the cables: those waiting for them told.
void DevicesFeature::fpga_asked(const std::string& host) {
    DevicesUi::Machine& m = ui_->machines[host];
    m.fpga_looking = false;
    m.asking.clear();
    for (const auto& gone : std::exchange(m.gone, {})) gone({});
}

// The tab's text made again (quiet: left as it is where nothing changed).
void DevicesFeature::fill(bool quiet) {
    if (!ui_ || !panels_.tab_open(ui_->tab)) return;
    DevicesUi& u = *ui_;
    std::vector<DeviceHost> hosts;
    std::vector<std::string> looking;
    for (const std::string& h : machines()) {
        const DevicesUi::Machine& m = u.machines[h];
        if (m.heard) hosts.push_back(m.seen);
        if (m.looking && (m.by_hand || !m.heard)) looking.push_back(h);
    }
    std::vector<DeviceRow> rows = device_rows(hosts, boards(), devices_.devices().claims());
    // (The cursor stays on its device as others come and go above it.)
    i64 line = -1;
    if (const i64 at = panels_.tab_cursor_line(u.tab); at >= 0 && static_cast<size_t>(at) < u.row_of.size() && u.row_of[static_cast<size_t>(at)] >= 0) {
        const DeviceRow& was = u.rows[static_cast<size_t>(u.row_of[static_cast<size_t>(at)])];
        for (size_t i = 0; i < rows.size() && line < 0; ++i)
            if (rows[i].id.host == was.id.host && rows[i].name == was.name && rows[i].location == was.location && rows[i].id.serial == was.id.serial) line = static_cast<i64>(i);
    }
    DevicePage p = device_page(rows, hosts, looking, host_name);
    if (line >= 0) {
        const auto it = std::ranges::find(p.row_of, static_cast<int>(line));
        line = it == p.row_of.end() ? -1 : it - p.row_of.begin();
    } else if (u.text.empty() || u.rows.empty()) {  // (the first devices: the cursor on the first)
        const auto it = std::ranges::find_if(p.row_of, [](int r) { return r >= 0; });
        if (it != p.row_of.end()) line = it - p.row_of.begin();
    }
    u.rows = std::move(rows);
    u.row_of = std::move(p.row_of);
    if (quiet && p.text == u.text) return;
    u.text = p.text;
    panels_.view_fill(u.tab, std::move(p.text), std::move(p.off), std::move(p.style), line, 0);
    status_.redraw();
}

bool DevicesFeature::busy() const {
    return ui_ && std::ranges::any_of(ui_->machines, [](const auto& m) { return (m.second.looking && m.second.by_hand) || m.second.fpga_looking; });
}

int DevicesFeature::wait_ms() const {
    if (!ui_ || !panels_.on_show(ui_->tab)) return -1;
    u64 due = ~0ull;
    for (const auto& [host, m] : ui_->machines)
        if (!m.looking && (host.empty() || connected(host))) due = std::min(due, m.due_ns);
    if (due == ~0ull) return -1;
    const u64 now = now_ns();
    return due <= now ? 0 : static_cast<int>((due - now) / 1'000'000 + 1);
}

void DevicesFeature::tick() {
    if (!ui_ || !panels_.on_show(ui_->tab)) return;
    look(false);
    std::string claims;
    for (const DeviceClaim& c : devices_.devices().claims()) claims += c.holder + "\t" + std::to_string(c.key) + "\t" + c.what + (c.waiting ? "\tw\n" : "\n");
    if (claims != ui_->claims) {
        ui_->claims = std::move(claims);
        fill(true);
    }
}

// ---------------------------------------------------------------- keys

const DeviceRow* DevicesFeature::row() const {
    const i64 at = panels_.tab_cursor_line(ui_->tab);
    if (at < 0 || static_cast<size_t>(at) >= ui_->row_of.size() || ui_->row_of[static_cast<size_t>(at)] < 0) return nullptr;
    return &ui_->rows[static_cast<size_t>(ui_->row_of[static_cast<size_t>(at)])];
}

bool DevicesFeature::key(const SDL_KeyboardEvent& k) {
    if (!ui_ || !ui_->tab || !panels_.tab_in_front(ui_->tab) || !panels_.view_keys()) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI | SDL_KMOD_ALT | SDL_KMOD_SHIFT)) return false;
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            act();
            return true;
        case SDLK_X:
            if (const DeviceRow* r = row()) let_go(*r);
            break;
        case SDLK_R:
            look(true);
            fill();
            break;
        case SDLK_A: add_machine(); break;
        default: return false;
    }
    panels_.key_taken();
    return true;
}

// What a device can do, by what it is: its ports' monitors, the board it is
// flashed, it made a run configuration's probe, its instrument's tab, traces
// and supply rails; what is not the user's to open, how to change that.
void DevicesFeature::act() {
    const DeviceRow* at = row();
    if (!at) return;
    const DeviceRow r = *at;
    std::vector<std::string> items;
    std::vector<std::function<void()>> does;
    auto add = [&](std::string text, std::function<void()> f) {
        items.push_back(std::move(text));
        does.push_back(std::move(f));
    };
    // (First, as nothing else works until it is: the fix for what is shut.)
    if (!r.shut.empty())
        add("Not yours to open: how to change that\xE2\x80\xA6", [this, here = r.id.host.empty(), why = device_shut_why(r)] {
            if (here) input_.command_by_title("Check the probe and serial port permissions");
            else status_.notify(why, 1);
        });
    // (Its device as the USB list has it: its interfaces' numbers, its descriptors.)
    UsbDevice usb;
    if (const auto m = ui_->machines.find(r.id.host); m != ui_->machines.end())
        for (const UsbDevice& d : m->second.seen.usb)
            if (!r.location.empty() && d.location == r.location) usb = d;
    for (const std::string& port : r.id.ports) {
        SerialPortId id;
        id.path = port, id.host = r.id.host, id.name = r.name;
        id.serial = usb.serial;  // (as the system has it: the list writes an ST-LINK V2's binary one in hex)
        id.vid = usb.vid, id.pid = usb.pid;
        for (const UsbPort& p : usb.ports)
            if (p.path == port) id.iface = p.iface;
        if (r.there && r.kind != DeviceKind::kMeter) add("Serial monitor on " + leaf(port), [this, id] { board_.serial_monitor(id); });
        // (Not the port a probe's GDB server is on. Over this machine's ports alone.)
        if (r.there && r.kind != DeviceKind::kMeter && r.id.host.empty() && port != r.probe.gdb) add("Device images and updates on " + leaf(port), [this, id] { board_.device_images(id); });
    }
    if (r.there)
        for (const DeviceBoard& b : r.boards)
            add("Flash " + b.config, [this, name = b.config] {
                if (build_.run_config_choose(name)) board_.flash_board({});
            });
    const std::string root = workspace_.build_root();
    if (r.there && !r.probe.kind.empty() && !root.empty() && device_host(build_.boards_root()) == r.id.host) {
        if (r.fpga.empty()) add("Use it for the run configuration's board", [this, p = r.probe] { board_.probe_use(p); });
        for (const ProbeRow& f : r.fpga) add("Use it for the run configuration's board: " + f.name, [this, f] { board_.probe_use(f); });
    }
    if (r.id.kind == "ppk2" && r.id.host.empty()) add("Record the board's current", [this] { input_.command_by_title("Record the board's current with a PPK2\xE2\x80\xA6"); });
    if (r.kind == DeviceKind::kInstrument && r.id.host.empty()) {
        std::string address = r.id.address;
        if (usb.vid) {
            char ids[32];
            std::snprintf(ids, sizeof ids, "USB0::0x%04X::0x%04X::", usb.vid, usb.pid);
            address = ids + usb.serial + "::INSTR";
        }
        if (!address.empty() && r.used.empty()) add("Connect to it (SCPI)", [this, address] { board_.instrument_connect(address); });
        // (Whoever has it lends it to these: an instrument's tab.)
        if (!address.empty()) {
            add("Capture its traces (an oscilloscope)\xE2\x80\xA6", [this, address] { board_.scope_capture(address); });
            add("Show the supply rails on it", [this, address] { board_.rails_show(address); });
        }
    }
    for (const DeviceClaim& c : r.used)
        add("Let go of it: " + c.what, [this, c] {
            devices_.devices().end(c, [this, what = c.what](const std::string& why) { if (!why.empty()) status_.notify("Not let go of (" + what + "): " + why, 1); });
        });
    if (!r.outside.empty()) add("Who holds a port or device\xE2\x80\xA6", [this] { input_.command_by_title("Who holds a port or device\xE2\x80\xA6"); });
    if (usb.vid && r.id.host.empty()) add("Its USB descriptors", [this, usb] { board_.usb_descriptors_show(usb); });
    if (items.empty()) return status_.notify(r.there ? r.name + " has nothing blit can do" : r.name + " is not plugged in");
    status_.choose(r.name, std::move(items), [does = std::move(does)](int i) {
        if (i >= 0 && static_cast<size_t>(i) < does.size()) does[static_cast<size_t>(i)]();
    });
}

// x: blit's own user of a device asked to let go of it (one of several chosen).
void DevicesFeature::let_go(const DeviceRow& r) {
    const std::vector<DeviceClaim> used = r.used;
    auto end = [this](const DeviceClaim& c) {
        devices_.devices().end(c, [this, what = c.what](const std::string& why) {
            if (!why.empty()) status_.notify("Not let go of (" + what + "): " + why, 1);
            fill(true);
        });
    };
    if (used.empty()) return status_.notify(r.outside.empty() ? r.name + " is free" : r.name + " is held by " + r.users() + ", which is not blit's", r.outside.empty() ? 0 : 1);
    if (used.size() == 1) return end(used.front());
    std::vector<std::string> items;
    for (const DeviceClaim& c : used) items.push_back(c.what);
    status_.choose("Let go of " + r.name, std::move(items), [used, end](int i) {
        if (i >= 0 && static_cast<size_t>(i) < used.size()) end(used[static_cast<size_t>(i)]);
    });
}

void DevicesFeature::add_machine() {
    status_.ask("Machine, as ssh names it (devices.machines keeps one)", {}, [this](const std::string& typed) {
        std::string host, there;
        std::string name(str_trim(typed));
        if (split_remote(name, &host, &there)) name = host;
        if (name.empty()) return;
        if (const std::vector<std::string> all = machines(); std::ranges::find(all, name) == all.end()) ui_->more.push_back(name);
        ui_->machines[name].due_ns = 0;
        look(false);
        fill();
    });
}

}  // namespace blit

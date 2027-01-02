// Device updates (appdeviceupdate.hpp). "Device images and updates…" lists
// this machine's serial ports (the board's first) and, scanned for, the
// Bluetooth devices that answer SMP; the one chosen says what images it has
// in a tab: u sends one, has the next reset try it, resets and says what
// runs then; l only sends it; t has the one at the cursor tried at the next
// reset; c keeps the one that runs; b goes back to the other; e erases a
// slot; x resets; r asks again; o another device.
//
// What is said to the device is SmpSession's; here are its two links: a
// serial port held by an HwLink, let go of while something else needs it
// (devicedesk.hpp), and a BLE device held by blit's helper (blehelper.hpp),
// started again when a reset has cut it off.
#include "appdeviceupdate.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <deque>
#include <thread>
#include <utility>
#include <vector>

#include <SDL3/SDL.h>

#include "ble.hpp"
#include "bleending.hpp"
#include "blehelper.hpp"
#include "build.hpp"
#include "config.hpp"
#include "fsio.hpp"
#include "hwgate.hpp"
#include "hwlink.hpp"
#include "mainqueue.hpp"
#include "mcuboot.hpp"
#include "missing.hpp"
#include "portrows.hpp"
#include "smpsession.hpp"
#include "strutil.hpp"
#include "threadstart.hpp"
#include "wake.hpp"

namespace blit {

namespace {

constexpr const char* kLooking = "Looking for serial ports\xE2\x80\xA6";
constexpr const char* kScanning = "Scanning for Bluetooth devices (5 s)\xE2\x80\xA6";
constexpr const char* kPrompt = "The device to update, by its serial port or Bluetooth";
constexpr size_t kMostFile = 64u << 20;
constexpr size_t kLogMost = 200;
constexpr u64 kAgain = 1'000'000'000;  // ns between two tries to reach a BLE device again

std::string leaf(const std::string& p) { return std::string(path_base(p)); }

// Whether a port is the board's: the one its run configuration names, else
// one of the probe it names.
bool boards_port(const std::string& port, const std::string& probe, const SerialPortId& id) {
    if (!port.empty()) return id.path == port || serial_device(id.path) == serial_device(port);
    return !probe.empty() && id.serial == probe;
}

std::string unhex(std::string_view h) {
    std::string out;
    const auto v = [](char c) { return c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10; };
    for (size_t i = 0; i + 1 < h.size(); i += 2) out += static_cast<char>(v(h[i]) << 4 | (v(h[i + 1]) & 15));
    return out;
}
std::string hex(std::string_view b) {
    std::string out;
    char x[3];
    for (const char c : b) std::snprintf(x, sizeof x, "%02x", static_cast<u8>(c)), out += x;
    return out;
}
std::string pad(std::string s, size_t n) {
    if (s.size() < n) s.resize(n, ' ');
    return s;
}

}  // namespace

struct DeviceUpdateFeature::Ui {
    std::string name, link;  // "ttyACM0", "serial, 115200 8N1"
    DeviceClaim claim;
    std::shared_ptr<HwLink> port;  // the serial one
    // The BLE one:
    std::string addr;
    BleHelperAt at;
    std::unique_ptr<BleHelper> helper;
    BleLink ble;
    i64 handle = 0;  // SMP's characteristic's
    bool notifying = false, lent = false;
    u64 tried_at = 0;

    std::unique_ptr<SmpSession> session;
    std::shared_ptr<const HwGate> gate;  // what the last thing asked for may write by (hwgate.hpp)
    std::string gone;                    // why there is no link any more, for good
    u64 tab = 0;
    std::vector<int> image_of_line;  // (an index into the session's images, -1 none)
    std::string text;                // as last filled
    std::deque<SmpSession::Said> log;
    std::atomic<bool> ticking{false};
    std::jthread ticker;  // last: joined first
};

DeviceUpdateFeature::DeviceUpdateFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DeviceAccess& devices)
    : panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), devices_(devices), ending_(std::make_unique<BleEnding>(tasks)) {
    devices_.devices().holder({
        .name = "device update",
        .claims =
            [this] {
                std::vector<DeviceClaim> out = ending_->claims();
                if (!ui_ || !(ui_->port ? ui_->port->held() : ui_->helper || ui_->session->busy()) || ui_->lent) return out;
                DeviceClaim c = ui_->claim;
                if (ui_->session->busy() && ui_->session->known()) c.busy = "it is being updated";
                out.push_back(std::move(c));
                return out;
            },
        .let_go =
            [this](const DeviceClaim&, std::function<void(std::string)> gone) {
                if (!ui_) return ending_->when_free([gone = std::move(gone)] { gone({}); });
                ui_->session->stop("the device was needed for something else");
                ui_->session->down(now_ns());
                if (ui_->port) return ui_->port->let_go([main = tasks_.main_queue().handle(), gone = std::move(gone)] { main.post([gone] { gone({}); }); });
                ending_->end(std::move(ui_->helper), ui_->claim);
                ui_->lent = true;
                fill();
                ending_->when_free([gone = std::move(gone)] { gone({}); });
            },
        .take_back =
            [this](const DeviceClaim&, const DeviceLeft&) {
                if (!ui_) return;
                if (ui_->port) return ui_->port->open();
                ui_->lent = false;
                ending_->when_free([this, w = std::weak_ptr<Ui>(ui_)] {
                    if (ui_ && w.lock() == ui_ && !ui_->helper && !ui_->lent) ble_start();
                });
            },
    });
}

DeviceUpdateFeature::~DeviceUpdateFeature() = default;

bool DeviceUpdateFeature::busy() const {
    if (asked_ || ending_->any()) return true;
    if (!ui_ || !ui_->gone.empty()) return false;
    return ui_->session->busy() || (ui_->port ? !ui_->port->settled() && !ui_->session->known() : ui_->helper && (ui_->helper->waiting() || (!ui_->notifying && !ui_->helper->ended())));
}

// ---------------------------------------------------------- which device

void DeviceUpdateFeature::open() {
    then_update_ = false;
    pick();
}

void DeviceUpdateFeature::pick() {
    if (!status_.hardware_armed("talk to a device")) return;
    if (asked_) return;
    ++asked_;
    status_.notify(kLooking);
    const BuildTask* const c = workspace_.build_root().empty() ? nullptr : build_.board_config();
    const std::string mine = c ? c->board.port : std::string(), serial_no = c ? c->board.probe : std::string();
    const std::string board = c ? c->name : std::string();
    const u32 baud = c && c->board.baud > 0 ? static_cast<u32>(c->board.baud) : 0;
    tasks_.job([this, mine, serial_no, board, baud](std::stop_token) -> std::function<void()> {
        std::vector<PortRow> rows = port_rows(usb_list(), {});
        const auto is_mine = [&](const PortRow& r) { return boards_port(mine, serial_no, r.id); };
        const auto rest = std::ranges::stable_partition(rows, is_mine);
        const size_t boards = static_cast<size_t>(rest.begin() - rows.begin());
        return [this, rows = std::move(rows), boards, board, baud] {
            --asked_;
            status_.unnotify(kLooking);
            std::vector<std::string> items;
            for (size_t i = 0; i < rows.size(); ++i) items.push_back(rows[i].text + (i < boards ? "  \xC2\xB7 " + board + "'s board" : ""));
            items.push_back("Scan for Bluetooth devices\xE2\x80\xA6");
            status_.choose(kPrompt, items, [this, rows, boards, baud](int i) {
                if (i < 0) return;
                const size_t n = static_cast<size_t>(i);
                if (n >= rows.size()) return scan();
                SerialConfig cfg;
                cfg.baud = n < boards && baud ? baud : workspace_.config().serial_baud;
                serial(rows[n].id, cfg);
            });
            status_.choose_typed([this](const std::string& text) { typed(text); });
            status_.find_ask_footer("A port's path may be typed too, with a speed: /dev/ttyAMA0 921600");
        };
    });
}

void DeviceUpdateFeature::open_on(const SerialPortId& id) {
    then_update_ = false;
    const BuildTask* const c = workspace_.build_root().empty() ? nullptr : build_.board_config();
    SerialConfig cfg;
    cfg.baud = c && c->board.baud > 0 && boards_port(c->board.port, c->board.probe, id) ? static_cast<u32>(c->board.baud) : workspace_.config().serial_baud;
    serial(id, cfg);
}

// "/dev/ttyAMA0", "/dev/ttyUSB0 921600", "ble:C0:FF:EE:00:11:22".
void DeviceUpdateFeature::typed(const std::string& text) {
    std::string t(str_trim(text));
    if (t.empty()) return;
    if (t.starts_with("ble:")) return ble(t.substr(4), {});
    SerialConfig cfg;
    cfg.baud = workspace_.config().serial_baud;
    if (const size_t sp = t.find(' '); sp != std::string::npos) {
        if (!serial_parse(t.substr(sp + 1), &cfg)) return status_.refuse("Not a serial port's speed: " + t.substr(sp + 1));
        t.resize(sp);
    }
    SerialPortId id;
    id.path = t;
    serial(id, cfg);
}

void DeviceUpdateFeature::scan() {
    if (!status_.hardware_armed("talk to a device")) return;
    BleHelperAt at;
    if (const std::string why = ble_helper(&at); !why.empty()) return status_.notify(why, 1);
    ++asked_;
    status_.notify(kScanning);
    tasks_.host_run({}, {at.python, "-u", at.script, "scan", "5"}, at.dir, [this](int code, const std::string& out, const std::string& err) {
        --asked_;
        status_.unnotify(kScanning);
        BleScan found = ble_scan_read(out);
        if (code == 3) missing_note("blit-ble:python", "");
        if (!found.error.empty() || code) return status_.notify("Bluetooth: " + (!found.error.empty() ? found.error : err.empty() ? "the scan failed" : err.substr(0, err.find('\n'))), 1);
        if (found.devices.empty()) return status_.notify("No Bluetooth devices are advertising nearby", 1);
        // (Those that say they answer SMP first. Many do not: an advertisement has little room.)
        const auto smp = [](const BleDevice& d) { return d.services.find(std::string(kSmpBleService).substr(0, 8)) != std::string::npos; };
        std::ranges::stable_sort(found.devices, [&](const BleDevice& a, const BleDevice& b) { return smp(a) != smp(b) ? smp(a) : a.rssi > b.rssi; });
        std::vector<std::string> items;
        for (const BleDevice& d : found.devices)
            items.push_back((d.name.empty() ? std::string("(no name)") : d.name) + "  \xC2\xB7 " + d.addr + "  \xC2\xB7 " + std::to_string(d.rssi) + " dBm" + (smp(d) ? "  \xC2\xB7 answers SMP" : ""));
        status_.choose("The Bluetooth device to update", items, [this, all = found.devices](int i) {
            if (i >= 0 && static_cast<size_t>(i) < all.size()) ble(all[static_cast<size_t>(i)].addr, all[static_cast<size_t>(i)].name);
        });
    });
}

// ------------------------------------------------------------- the links

// The last device let go of, and a new one's tab (the same tab).
void DeviceUpdateFeature::begin(const std::string& name, const std::string& link) {
    const u64 tab = ui_ ? ui_->tab : 0;
    let_go();
    ui_ = std::make_shared<Ui>();
    ui_->tab = tab;
    ui_->name = name, ui_->link = link;
    ui_->gate = status_.hardware_gate_here();
    panels_.view_open(&ui_->tab, ("Images: " + name).c_str());
}

void DeviceUpdateFeature::let_go() {
    if (!ui_) return;
    devices_.devices().forget("device update");
    if (ui_->port) ui_->port->close();
    ending_->end(std::move(ui_->helper), ui_->claim);
    ui_.reset();
}

void DeviceUpdateFeature::serial(const SerialPortId& id, const SerialConfig& config) {
    if (!status_.hardware_armed("talk to a device")) return;
    if (ui_ && ui_->port && ui_->port->held() && ui_->claim.device.ports.front() == id.path) {  // (the same one: asked again)
        panels_.view_open(&ui_->tab, ("Images: " + ui_->name).c_str());
        if (!ui_->session->busy()) did(ui_->session->list());
        return;
    }
    begin(leaf(id.path), "serial, " + serial_text(config));
    Ui& u = *ui_;
    u.session = std::make_unique<SmpSession>("serial");
    HwLinkSpec spec;
    spec.kind = HwLinkSpec::kSerial, spec.name = u.name, spec.port = id, spec.config = config;
    spec.gate = u.gate;
    spec.notify = [] { post_wake(Wake::kDeviceUpdate); };
    u.port = std::make_shared<HwLink>(std::move(spec));
    u.claim.device.ports = {id.path}, u.claim.device.serial = id.serial;
    u.claim.part = DevicePart::kPort, u.claim.what = "the images tab of " + u.name, u.claim.holder = "device update";
    fill();
    devices_.devices().take(u.claim, [link = u.port](const std::string& no) {
        if (no.empty()) link->open();
        else link->close(no);
    });
}

void DeviceUpdateFeature::ble(const std::string& addr, const std::string& name) {
    if (!status_.hardware_armed("talk to a device")) return;
    BleHelperAt at;
    if (const std::string why = ble_helper(&at); !why.empty()) return status_.notify(why, 1);
    begin(name.empty() ? addr : name, "Bluetooth, " + addr);
    Ui& u = *ui_;
    u.session = std::make_unique<SmpSession>("BLE");
    u.addr = addr, u.at = at;
    u.claim.device.address = "ble:" + addr;
    u.claim.what = "the images tab of " + u.name, u.claim.holder = "device update";
    fill();
    ending_->when_free([this, w = std::weak_ptr<Ui>(ui_)] {
        if (!ui_ || w.lock() != ui_) return;
        devices_.devices().take(ui_->claim, [this, w](const std::string& no) {
            if (!ui_ || w.lock() != ui_) return;
            if (!no.empty()) ui_->gone = no;
            else ble_start();
            fill();
        });
    });
}

void DeviceUpdateFeature::ble_start() {
    Ui& u = *ui_;
    u.ble = {}, u.handle = 0, u.notifying = false;
    u.tried_at = now_ns();
    std::string why;
    u.helper = BleHelper::connect(u.at, u.addr, [] { post_wake(Wake::kDeviceUpdate); }, &why);
    if (!u.helper) u.gone = "blit's Bluetooth helper did not start: " + why;
}

// What the link has brought, and whether it is there.
void DeviceUpdateFeature::pump_link(u64 now) {
    Ui& u = *ui_;
    SmpSession& s = *u.session;
    if (u.port) {
        const HwLink::Look l = u.port->take();
        if (l.state == HwLink::kOpen && !s.is_up()) s.up(0, now);
        else if (l.state != HwLink::kOpen && s.is_up()) s.down(now);
        if (!l.data.empty()) s.take(l.data, now);
        if (l.state == HwLink::kClosed && u.gone.empty()) u.gone = l.why, s.stop(l.why);
        return;
    }
    if (!u.helper) {
        // (Cut off by a reset, or lost in the middle of something: found again.)
        if (u.gone.empty() && !u.lent && !ending_->any() && s.busy() && now > u.tried_at + kAgain) ble_start();
        return;
    }
    const BleHelper::Look l = u.helper->take();
    for (const std::string& line : l.lines) {
        (void)ble_take(&u.ble, line);
        if (line.starts_with("{\"connected\":")) {
            for (const BleChar& c : u.ble.chars)
                if (c.uuid == kSmpBleChar) u.handle = c.handle;
            if (!u.handle) {
                u.gone = "it has no SMP service (" + std::string(kSmpBleService) + "): is MCUmgr's Bluetooth transport in its firmware?";
                s.stop(u.gone);
                ending_->end(std::move(u.helper), u.claim);
                return;
            }
            u.helper->send("notify " + std::to_string(u.handle));
        } else if (const BleChar* const c = u.handle ? u.ble.find(u.handle) : nullptr) {
            if (c->notifying && !u.notifying) u.notifying = true, s.up(c->room, now);
            else if (line.starts_with("{\"value\":")) s.take(unhex(c->value), now);
        }
    }
    if (!l.ended) return;
    if (l.code == 3) {
        missing_note("blit-ble:python", "");
        u.gone = "bleak is not installed";
    } else if (!s.busy()) {
        u.gone = u.ble.state.starts_with("connected") || u.notifying ? "disconnected" : u.ble.state;
    }
    if (!u.gone.empty()) s.stop(u.gone);
    if (s.is_up()) s.down(now);
    u.helper.reset();
    u.notifying = false, u.tried_at = now;
}

void DeviceUpdateFeature::sync() {
    if (ui_ && !panels_.tab_open(ui_->tab)) let_go();
}

void DeviceUpdateFeature::done() {
    sync();
    if (ui_) pump();
}

void DeviceUpdateFeature::pump() {
    const std::shared_ptr<Ui> hold = ui_;
    Ui& u = *hold;
    SmpSession& s = *u.session;
    const u64 now = now_ns();
    pump_link(now);
    for (const std::string& w : s.due(now)) {
        if (!u.gate->open()) {  // (asked for by a script, and hardware no longer armed)
            s.stop("hardware is no longer armed for scripts");
            break;
        }
        if (u.port) u.port->send(w);
        else if (u.helper) u.helper->send("writenr " + std::to_string(u.handle) + " " + hex(w));
    }
    for (SmpSession::Said& x : s.said()) {
        const SmpImage* const runs = smp_running(s.images(), 0);
        const bool on_test = runs && runs->active && !runs->confirmed;
        if (!x.level && on_test && !s.busy()) status_.notify_act(u.name + ": " + x.text, 0, "Confirm", [this] { confirm(); });
        else status_.notify(u.name + ": " + x.text, x.level);
        u.log.push_back(std::move(x));
        if (u.log.size() > kLogMost) u.log.pop_front();
    }
    fill();
    // (Time has to pass for an answer that does not come: looked at again.)
    if (!s.busy()) {
        u.ticking = false;
    } else if (!u.ticking.exchange(true)) {
        u.ticker = jthread_start([&on = u.ticking](std::stop_token stop) {
            while (!stop.stop_requested() && on) {
                SDL_Delay(50);
                post_wake(Wake::kDeviceUpdate);
            }
        });
    }
    if (then_update_ && s.known() && !s.busy()) then_update_ = false, send_file(false);
}

// ---------------------------------------------------------------- the tab

void DeviceUpdateFeature::fill() {
    if (!ui_ || !panels_.tab_open(ui_->tab)) return;
    Ui& u = *ui_;
    const SmpSession& s = *u.session;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    std::vector<int> rows;
    const auto put = [&](const std::string& l, u8 st, int row = -1) {
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(st);
        text += l + "\n";
        rows.push_back(row);
    };
    const char* const dot = "  \xC2\xB7 ";
    put(u.name + dot + u.link + dot + (!u.gone.empty() ? u.gone : u.lent ? "let go of" : s.is_up() ? "connected" : s.known() ? "not there now" : "connecting\xE2\x80\xA6"), 3);
    put("", 0);
    i64 first = 0;
    if (s.known()) {
        for (std::string rest = smp_state_text(s.images()); !rest.empty();) {  // a sentence a line
            const size_t end = std::min(rest.find(". "), rest.size() - 1) + 1;
            put(rest.substr(0, end), 0);
            rest.erase(0, end + 1);
        }
        put("", 0);
        bool several = false;
        for (const SmpImage& i : s.images()) several |= i.image != 0;
        put(pad(several ? "Image and slot" : "Slot", several ? 18 : 8) + pad("Version", 16) + pad("Hash", 12) + "What it is", 4);
        first = static_cast<i64>(rows.size());
        for (size_t n = 0; n < s.images().size(); ++n) {
            const SmpImage& i = s.images()[n];
            const std::string where = several ? std::to_string(i.image) + ", slot " + std::to_string(i.slot) : std::to_string(i.slot);
            put(pad(where, several ? 18 : 8) + pad(i.version.empty() ? "?" : i.version, 16) + pad(hex(std::string_view(i.hash).substr(0, 4)), 12) + smp_image_words(s.images(), i), 0, static_cast<int>(n));
        }
        put("", 0);
    }
    if (s.busy() && s.known()) {
        std::string l = s.doing();
        if (const double k = s.progress(); k >= 0) {
            constexpr int kWide = 30;
            const int full = static_cast<int>(k * kWide);
            l += "  ";
            for (int i = 0; i < kWide; ++i) l += i < full ? "\xE2\x96\x88" : "\xE2\x96\x91";
            l += "  " + std::to_string(static_cast<int>(k * 100)) + "%, " + s.sent_text(now_ns());
        } else l += "\xE2\x80\xA6";
        put(l, 3);
        put("Esc stops", 4);
        put("", 0);
    } else if (s.known()) {
        put("u update: send, try at a reset, check     c confirm what runs", 4);
        put("b roll back     x reset     l send only     r read again", 4);
        put("t try the image here at the next reset     e erase the slot here", 4);
        put("o another device", 4);
        put("", 0);
    }
    if (!u.log.empty()) put("What was done", 3);
    for (const SmpSession::Said& x : u.log) put((x.level ? "! " : "  ") + x.text, x.level ? 0 : 4);
    // (The cursor stays on its image's row, wherever that now is.)
    const i64 at = panels_.tab_cursor_line(u.tab);
    const int on = at >= 0 && static_cast<size_t>(at) < u.image_of_line.size() ? u.image_of_line[static_cast<size_t>(at)] : -1;
    const auto now = on < 0 ? rows.end() : std::ranges::find(rows, on);
    const i64 keep = now == rows.end() || now - rows.begin() == at ? -1 : now - rows.begin();
    u.image_of_line = std::move(rows);
    if (text == u.text) return;
    const bool begun = u.text.empty() || (first && u.text.find("What it is") == std::string::npos);
    u.text = text;
    panels_.view_fill(u.tab, std::move(text), std::move(off), std::move(style), begun ? first : keep, 0);
}

// The images' row the cursor is on.
const SmpImage* DeviceUpdateFeature::row_here() const {
    if (!ui_) return nullptr;
    const i64 line = panels_.tab_cursor_line(ui_->tab);
    if (line < 0 || static_cast<size_t>(line) >= ui_->image_of_line.size()) return nullptr;
    const int n = ui_->image_of_line[static_cast<size_t>(line)];
    return n >= 0 && static_cast<size_t>(n) < ui_->session->images().size() ? &ui_->session->images()[static_cast<size_t>(n)] : nullptr;
}
u32 DeviceUpdateFeature::image_here() const {
    const SmpImage* const i = row_here();
    return i ? i->image : 0;
}

// ---------------------------------------------------------- what is asked

bool DeviceUpdateFeature::may(const char* what) {
    if (!status_.hardware_armed(what)) return false;
    if (!ui_ || !ui_->gone.empty() || !panels_.tab_open(ui_->tab)) {
        status_.notify("No device is connected: Device images and updates\xE2\x80\xA6 chooses one", 1);
        return false;
    }
    ui_->gate = status_.hardware_gate_here();
    return true;
}

void DeviceUpdateFeature::did(const std::string& why) {
    if (!why.empty()) status_.notify(why, 1);
    pump();
}

void DeviceUpdateFeature::update() {
    if (!status_.hardware_armed("update the device")) return;
    if (!ui_ || !ui_->gone.empty() || !panels_.tab_open(ui_->tab)) {
        then_update_ = true;
        return pick();
    }
    send_file(false);
}

// The image to send: one signed in the project, the newest first, or a file picked.
void DeviceUpdateFeature::send_file(bool only_send) {
    struct Found {
        std::string path, text;
        i64 when = 0;
    };
    std::vector<Found> found;
    const std::string* const folder = workspace_.open_folder();
    const std::string root = !workspace_.build_root().empty() ? workspace_.build_root() : folder ? *folder : std::string();
    if (!root.empty())
        for (const std::string& f : files_under(root, {".signed.bin", ".signed.confirmed.bin", "-signed.bin", "_signed.bin", "app_update.bin"}, 6, 50)) {
            std::string head;
            std::string why;
            i64 when = 0;
            if (!fs_read_range(f, 0, 64, 64, &head, &why, {}, {}, &when)) continue;
            const McubootImage img = mcuboot_image(head, false);
            if (!img.ok) continue;
            found.push_back({f, f.substr(root.size() + 1) + "  \xC2\xB7 " + img.version(), when});
        }
    std::ranges::stable_sort(found, std::ranges::greater{}, &Found::when);
    if (found.empty()) return status_.ask_file("The signed image to send", root.empty() ? root : root + "/", [this, only_send](const std::string& path) { send(path, only_send); });
    std::vector<std::string> items;
    for (const Found& f : found) items.push_back(f.text);
    status_.choose("The signed image to send", items, [this, found, only_send](int i) {
        if (i >= 0 && static_cast<size_t>(i) < found.size()) send(found[static_cast<size_t>(i)].path, only_send);
    });
    status_.choose_typed([this, only_send](const std::string& path) { send(path, only_send); });
}

void DeviceUpdateFeature::send(const std::string& path, bool only_send) {
    if (!may("update the device")) return;
    std::string bytes, why;
    if (!fs_read_whole(path, &bytes, &why, kMostFile, {})) return status_.refuse("Cannot read " + path + ": " + why);
    SmpFile f;
    if (why = smp_file(leaf(path), std::move(bytes), &f); !why.empty()) return status_.refuse(why);
    did(only_send ? ui_->session->upload(std::move(f), image_here()) : ui_->session->update(std::move(f), image_here()));
}

void DeviceUpdateFeature::confirm() {
    if (may("confirm the device's image")) did(ui_->session->confirm(image_here()));
}
void DeviceUpdateFeature::roll_back() {
    if (may("roll the device back")) did(ui_->session->roll_back(image_here()));
}

bool DeviceUpdateFeature::key(const SDL_KeyboardEvent& k) {
    if (!ui_ || !panels_.tab_in_front(ui_->tab) || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT))) return false;
    Ui& u = *ui_;
    const auto here = [this]() -> const SmpImage* {
        const SmpImage* const i = row_here();
        if (!i) status_.notify("Put the cursor on an image's row first");
        return i;
    };
    switch (k.key) {
        case SDLK_U: return panels_.key_taken(), update(), true;
        case SDLK_L:
            panels_.key_taken();
            if (may("send an image to the device")) send_file(true);
            return true;
        case SDLK_T:
            panels_.key_taken();
            if (const SmpImage* const i = here(); i && may("mark the device's image")) did(u.session->test(*i));
            return true;
        case SDLK_C: return panels_.key_taken(), confirm(), true;
        case SDLK_B: return panels_.key_taken(), roll_back(), true;
        case SDLK_X:
            panels_.key_taken();
            if (may("reset the device")) did(u.session->reset());
            return true;
        case SDLK_E: {
            panels_.key_taken();
            const SmpImage* const i = here();
            if (!i || !may("erase the device's slot")) return true;
            const SmpImage it = *i;
            if (!it.active && !status_.confirm("Erase slot " + std::to_string(it.slot) + (it.version.empty() ? "" : " (" + it.version + ")") + " of " + u.name + "?", "Erase")) return true;
            did(u.session->erase(it));
            return true;
        }
        case SDLK_R:
            panels_.key_taken();
            if (!u.gone.empty()) {  // (the link itself again)
                if (!status_.hardware_armed("talk to a device")) return true;
                if (!u.port) return ble(std::string(u.addr), u.name == u.addr ? std::string() : std::string(u.name)), true;
                return pick(), true;
            }
            if (may("talk to a device")) did(u.session->list());
            return true;
        case SDLK_O: return panels_.key_taken(), open(), true;
        case SDLK_ESCAPE:
            if (!u.session->busy() || !u.session->known()) return false;
            panels_.key_taken();
            u.session->stop("stopped");
            pump();
            return true;
        default: return false;
    }
}

}  // namespace blit

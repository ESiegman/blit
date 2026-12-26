// A BLE explorer: "Scan for BLE devices…" lists those advertising (name,
// address, signal, the services they advertise), and the one picked is
// connected to in a tab of its services and characteristics; in it, Enter
// (or r) reads the characteristic at the cursor, w writes one (bytes in hex,
// or "text"), n turns its notifications on or off, its values coming in as
// they change. For checking an ESP32's or a Pico W's GATT server from here.
//
// The radio is reached through blit's helper (blehelper.hpp).

#include <algorithm>
#include <cstdio>
#include <deque>
#include <memory>

#include "appble.hpp"
#include "ble.hpp"
#include "bleending.hpp"
#include "blehelper.hpp"
#include "missing.hpp"
#include "wake.hpp"

namespace blit {

struct BleFeature::BleUi {
    std::string addr, name;
    u64 tab = 0;
    std::unique_ptr<BleHelper> helper;
    BleLink link;  // what it said
    int asked = 0;  // (the main thread's: commands written whose answer, one each, has not come yet: what settle waits for)
    std::vector<i64> char_of_line;
    std::deque<BleLogLine> log;  // (the main thread's: the last kLogMost lines each way, for sequence)
    static constexpr size_t kLogMost = 2000;
    void logged(bool sent, const std::string& line) {
        if (log.size() >= kLogMost) log.pop_front();
        log.push_back({now_ns(), sent, line});
    }
};

// The device connected to is held as an update of it would (appdeviceupdate.cpp): one or the other has it.
BleFeature::~BleFeature() = default;

BleFeature::BleFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, DeviceAccess& devices)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), devices_(devices), ending_(std::make_unique<BleEnding>(tasks)) {
    devices_.devices().holder({
        .name = "ble",
        .claims =
            [this] {
                std::vector<DeviceClaim> out = ending_->claims();
                if (ui_ && ui_->helper && !ui_->helper->ended()) out.push_back(claim(ui_->addr, ui_->name));
                return out;
            },
        .let_go =
            [this](const DeviceClaim&, std::function<void(std::string)> gone) {
                if (ui_ && ui_->helper) {
                    ending_->end(std::move(ui_->helper), claim(ui_->addr, ui_->name));
                    ui_->link.state = "let go of: something else has it";
                    fill();
                }
                ending_->when_free([gone = std::move(gone)] { gone({}); });
            },
        .take_back =
            [this](const DeviceClaim&, const DeviceLeft&) {
                if (ui_ && !ui_->helper && panels_.tab_open(ui_->tab)) connect(std::string(ui_->addr), std::string(ui_->name));
            },
    });
}

DeviceClaim BleFeature::claim(const std::string& addr, const std::string& name) const {
    DeviceClaim c;
    c.device.address = "ble:" + addr;
    c.what = "the BLE tab of " + (name.empty() ? addr : name), c.holder = "ble";
    return c;
}

bool BleFeature::helper_ready(BleHelperAt* at) {
    bool missing = false;
    const std::string why = ble_helper(at, &missing);
    if (why.empty()) return true;
    if (missing) missing_note("blit-ble:python", "");
    status_.notify(why, 1);
    return false;
}

void BleFeature::scan() {
    BleHelperAt at;
    if (!helper_ready(&at)) return;
    status_.notify("Scanning for BLE devices (5 s)\xE2\x80\xA6");
    tasks_.host_run({}, {at.python, "-u", at.script, "scan", "5"}, at.dir, [this](int code, const std::string& out, const std::string& err) {
        status_.unnotify("Scanning for BLE devices (5 s)\xE2\x80\xA6");
        BleScan scan = ble_scan_read(out);
        std::vector<BleDevice>& devs = scan.devices;
        const std::string& error = scan.error;
        if (code == 3) missing_note("blit-ble:python", "");
        if (devs.empty())
            return status_.notify(!error.empty() ? "BLE: " + error : code != 0 ? "The BLE scan failed" + (err.empty() ? std::string() : ": " + err.substr(0, err.find('\n'))) : "No BLE devices are advertising nearby", error.empty() && code == 0 ? 0 : 1);
        std::stable_sort(devs.begin(), devs.end(), [](const BleDevice& a, const BleDevice& b) { return a.rssi > b.rssi; });
        std::vector<std::string> items;
        for (const BleDevice& d : devs)
            items.push_back((d.name.empty() ? std::string("(no name)") : d.name) + "  \xC2\xB7 " + d.addr + "  \xC2\xB7 " + std::to_string(d.rssi) + " dBm" +
                            (d.services.empty() ? "" : "  \xC2\xB7 " + d.services));
        status_.choose("BLE device", items, [this, devs](int i) {
            if (i >= 0 && static_cast<size_t>(i) < devs.size()) connect(devs[static_cast<size_t>(i)].addr, devs[static_cast<size_t>(i)].name);
        });
    });
}

void BleFeature::connect(const std::string& addr, const std::string& name) {
    BleHelperAt at;
    if (!helper_ready(&at)) return;
    if (ui_ && ui_->addr == addr && ui_->helper && !ui_->helper->ended()) {
        panels_.view_open(&ui_->tab, ("BLE: " + (name.empty() ? addr : name)).c_str());
        return;
    }
    u64 tab = ui_ ? ui_->tab : 0;
    if (ui_) ending_->end(std::move(ui_->helper), claim(ui_->addr, ui_->name));  // (one device at a time: the last one let go)
    auto u = std::make_shared<BleUi>();
    u->addr = addr, u->name = name, u->tab = tab;
    ui_ = u;
    ending_->when_free([this, u, at] {
        if (ui_ != u) return;
        devices_.devices().take(claim(u->addr, u->name), [this, u, at](const std::string& no) {
            if (ui_ != u) return;
            std::string why = no;
            if (no.empty()) u->helper = BleHelper::connect(at, u->addr, [] { post_wake(Wake::kBle); }, &why);
            if (u->helper) return;
            u->link.state = why;
            status_.notify("BLE: not connected: " + why, 1);
            fill();
        });
    });
    panels_.view_open(&u->tab, ("BLE: " + (name.empty() ? addr : name)).c_str());
    fill();
}

void BleFeature::fill() {
    if (!ui_) return;
    BleUi& u = *ui_;
    if (!panels_.tab_open(u.tab)) return;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    u.char_of_line.clear();
    auto put = [&](const std::string& l, u8 st, i64 ch) {
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(st);
        text += l + "\n";
        u.char_of_line.push_back(ch);
    };
    put((u.name.empty() ? u.addr : u.name + "  \xC2\xB7 " + u.addr) + "  \xC2\xB7 " + u.link.state + "  \xC2\xB7 Enter reads, w writes, n notifies", 3, 0);
    std::string service;
    for (const BleChar& c : u.link.chars) {
        if (c.service != service) {
            service = c.service;
            std::string desc;
            for (const auto& [uuid, dsc] : u.link.services)
                if (uuid == service) desc = dsc;
            put("", 0, 0);
            put("Service " + service + (desc.empty() || desc == "Unknown" ? std::string() : "  " + desc), 3, 0);
        }
        std::string props;
        for (const std::string& p : c.props) props += (props.empty() ? "" : ", ") + p;
        put("  " + c.uuid + (c.desc.empty() || c.desc == "Unknown" ? std::string() : "  " + c.desc) + "  [" + props + "]" + (c.notifying ? "  (notifying)" : ""), 0, c.handle);
        if (!c.value.empty() || c.changes) put("      = " + ble_printable(c.value) + (c.changes > 1 ? "  (" + std::to_string(c.changes) + " values)" : ""), 0, c.handle);
        if (!c.error.empty()) put("      ! " + c.error, 4, c.handle);
    }
    const i64 line = panels_.tab_in_front(u.tab) ? static_cast<i64>(docs_.front_cursor_line()) : (u.link.chars.empty() ? 0 : 3);
    panels_.view_fill(u.tab, std::move(text), std::move(off), std::move(style), line, 0);
}

void BleFeature::done() {
    if (!ui_) return;
    BleUi& u = *ui_;
    if (!u.helper) return;
    const auto [got, ended, code] = u.helper->take();
    if (!panels_.tab_open(u.tab)) {  // (its tab closed: the device let go)
        ending_->end(std::move(u.helper), claim(u.addr, u.name));
        ui_.reset();
        return;
    }
    for (const std::string& line : got) {
        // (The helper's answer to a command, one for each: {"read": H, ...},
        // "wrote", "notifying", "stopped", or "error"; a notification's
        // "value" answers none.)
        for (const char* k : {"{\"read\":", "{\"wrote\":", "{\"notifying\":", "{\"stopped\":", "{\"error\":"})
            if (line.starts_with(k) && u.asked > 0) {
                --u.asked;
                break;
            }
        u.logged(false, line);
        if (const std::string said = ble_take(&u.link, line); !said.empty()) status_.notify(said);
    }
    if (ended) {
        if (code == 3) missing_note("blit-ble:python", ""), u.link.state = "bleak is not installed";
        else if (u.link.state.starts_with("Connecting") || u.link.state == "connected") u.link.state = code == 0 ? "disconnected" : "the helper ended (status " + std::to_string(code) + ")";
    }
    fill();
}

bool BleFeature::busy() const {
    if (ending_->any()) return true;
    if (!ui_ || !ui_->helper) return false;
    return ui_->helper->waiting() || (!ui_->helper->ended() && (ui_->asked > 0 || ui_->link.state.starts_with("Connecting")));
}

void BleFeature::command(const std::string& line) {
    if (!ui_ || !ui_->helper || ui_->helper->ended()) return status_.notify("Not connected to a BLE device", 1);
    if (line != "quit" && !status_.hardware_armed("send to the BLE device")) return;
    if (!ui_->helper->send(line)) return status_.notify("BLE: the helper is not listening", 1);
    ui_->logged(true, line);
    if (line != "quit") ++ui_->asked;
}

void BleFeature::sequence() {
    if (!ui_ || ui_->log.empty()) return status_.notify("Nothing said with a BLE device yet: scan for one and connect first", 1);
    const BleUi& u = *ui_;
    const std::string device = u.name.empty() ? u.addr : u.name;
    panels_.open_diagram(seq_page("BLE: sequence",
                               "BLE: " + device + " as a sequence diagram",
                               seq_mermaid({"blit", device}, ble_sequence({u.log.begin(), u.log.end()}, device, u.link))));
}

bool BleFeature::key(const SDL_KeyboardEvent& k) {
    if (!ui_ || !panels_.tab_in_front(ui_->tab) || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT))) return false;
    BleUi& u = *ui_;
    const u64 line = docs_.front_cursor_line();
    const i64 h = line < u.char_of_line.size() ? u.char_of_line[line] : 0;
    const BleChar* c = nullptr;
    for (const BleChar& x : u.link.chars)
        if (x.handle == h) c = &x;
    auto has = [c](const char* p) { return c && std::ranges::find(c->props, std::string(p)) != c->props.end(); };
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
        case SDLK_R:
            if (!c) return k.key == SDLK_R;
            panels_.key_taken();
            if (!has("read")) return status_.notify(c->uuid.substr(0, 8) + " cannot be read (" + (c->props.empty() ? std::string("no properties") : "it is " + c->props.front()) + ")", 1), true;
            command("read " + std::to_string(h));
            return true;
        case SDLK_W: {
            if (!c) return false;
            panels_.key_taken();
            if (!has("write") && !has("write-without-response")) return status_.notify(c->uuid.substr(0, 8) + " cannot be written", 1), true;
            const bool nr = !has("write");
            status_.ask("Write to " + c->uuid.substr(0, 8) + " (bytes in hex: 01ff, or \"text\")", {}, [this, h, nr](const std::string& typed) {
                std::string hex;
                if (typed.size() >= 2 && typed.front() == '"' && typed.back() == '"') {
                    char b[4];
                    for (size_t i = 1; i + 1 < typed.size(); ++i) std::snprintf(b, sizeof b, "%02x", static_cast<u8>(typed[i])), hex += b;
                } else {
                    for (const char ch : typed)
                        if (std::isxdigit(static_cast<unsigned char>(ch))) hex += ch;
                        else if (ch != ' ' && ch != ':') return status_.notify("Not bytes in hex: " + typed, 1);
                    if (hex.size() % 2) return status_.notify("An odd number of hex digits: " + typed, 1);
                }
                command(std::string(nr ? "writenr " : "write ") + std::to_string(h) + " " + hex);
            });
            return true;
        }
        case SDLK_N:
            if (!c) return false;
            panels_.key_taken();
            if (!has("notify") && !has("indicate")) return status_.notify(c->uuid.substr(0, 8) + " has no notifications", 1), true;
            command(std::string(c->notifying ? "stop " : "notify ") + std::to_string(h));
            return true;
        default: return false;
    }
}

}  // namespace blit

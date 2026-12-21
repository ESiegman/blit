// A BLE explorer: "Scan for BLE devices…" lists those advertising (name,
// address, signal, the services they advertise), and the one picked is
// connected to in a tab of its services and characteristics; in it, Enter
// (or r) reads the characteristic at the cursor, w writes one (bytes in hex,
// or "text"), n turns its notifications on or off, its values coming in as
// they change. For checking an ESP32's or a Pico W's GATT server from here.
//
// The radio is reached through bleak (MIT) in blit's helper, blit_ble.py,
// run with a Python of blit's own venv (~/.local/share/blit/venvs/blit-ble),
// installed only once it is asked for (install.cpp's "blit-ble:python").
// blit writes the helper and its requirements.txt to
// ~/.local/share/blit/ble/ each time it starts it. The helper speaks JSON
// lines out, and takes commands a line each on its input.

#include <memory>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>

#include "appble.hpp"
#include "ble.hpp"
#include "fsio.hpp"
#include "missing.hpp"
#include "process.hpp"
#include "wake.hpp"

namespace blit {

namespace {

constexpr const char* kHelper = R"PY(# blit_ble: a BLE device scanned for, or connected to, through bleak (blit's
# appble.cpp starts it). Out: a JSON object a line. In (when connected):
# "read H", "write H HEX", "writenr H HEX", "notify H", "stop H", "quit",
# a line each (H: a characteristic's handle).
import asyncio
import json
import sys
import time


def say(**kw):
    sys.stdout.write(json.dumps(kw) + "\n")
    sys.stdout.flush()


try:
    from bleak import BleakClient, BleakScanner
except ImportError as e:
    say(error="bleak is not installed: " + str(e))
    sys.exit(3)


async def scan(seconds):
    found = await BleakScanner.discover(timeout=seconds, return_adv=True)
    for addr, (dev, adv) in found.items():
        say(device=addr, name=adv.local_name or dev.name or "", rssi=adv.rssi,
            services=list(adv.service_uuids or []),
            manufacturer={str(k): v.hex() for k, v in (adv.manufacturer_data or {}).items()})
    say(done=True)


async def lines():
    loop = asyncio.get_running_loop()
    reader = asyncio.StreamReader()
    await loop.connect_read_pipe(lambda: asyncio.StreamReaderProtocol(reader), sys.stdin)
    while True:
        line = await reader.readline()
        if not line:
            return
        yield line.decode().strip()


async def connect(addr):
    gone = asyncio.Event()
    async with BleakClient(addr, disconnected_callback=lambda c: gone.set()) as client:
        services = []
        chars = {}
        for s in client.services:
            cs = []
            for c in s.characteristics:
                chars[c.handle] = c
                cs.append({"uuid": c.uuid, "handle": c.handle, "description": c.description, "properties": list(c.properties)})
            services.append({"uuid": s.uuid, "handle": s.handle, "description": s.description, "chars": cs})
        say(connected=addr, mtu=client.mtu_size, services=services)

        def notified(h):
            return lambda _c, data: say(value=h, hex=bytes(data).hex(), t=time.time())

        async def commands():
            async for line in lines():
                words = line.split()
                if not words:
                    continue
                if words[0] == "quit":
                    return
                try:
                    h = int(words[1])
                    c = chars[h]
                    if words[0] == "read":
                        say(read=h, hex=bytes(await client.read_gatt_char(c)).hex())
                    elif words[0] in ("write", "writenr"):
                        await client.write_gatt_char(c, bytes.fromhex(words[2] if len(words) > 2 else ""), response=words[0] == "write")
                        say(wrote=h)
                    elif words[0] == "notify":
                        await client.start_notify(c, notified(h))
                        say(notifying=h)
                    elif words[0] == "stop":
                        await client.stop_notify(c)
                        say(stopped=h)
                except Exception as e:
                    say(error=str(e) or type(e).__name__, handle=int(words[1]) if len(words) > 1 and words[1].isdigit() else None)

        done, _ = await asyncio.wait([asyncio.create_task(commands()), asyncio.create_task(gone.wait())], return_when=asyncio.FIRST_COMPLETED)
        if gone.is_set():
            say(disconnected=True)


def main():
    try:
        if sys.argv[1] == "scan":
            asyncio.run(scan(float(sys.argv[2]) if len(sys.argv) > 2 else 5.0))
        else:
            asyncio.run(connect(sys.argv[2]))
    except Exception as e:
        say(error=str(e) or type(e).__name__)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
)PY";

constexpr const char* kRequirements = "bleak==3.1.0\n";

std::string helper_dir() {
    const char* home = std::getenv("HOME");
    return home && *home ? std::string(home) + "/.local/share/blit/ble" : std::string();
}

// The Python with bleak: blit's venv's (BLIT_BLE_PYTHON, for the tests: another).
std::string helper_python() {
    if (const char* p = std::getenv("BLIT_BLE_PYTHON"); p && *p) return p;
    const char* home = std::getenv("HOME");
    return home && *home ? std::string(home) + "/.local/share/blit/venvs/blit-ble/bin/python3" : std::string();
}

}  // namespace

struct BleFeature::BleUi {
    std::string addr, name;
    u64 tab = 0;
    // The helper:
    pid_t pid = -1;
    int to = -1;
    std::thread reader;
    std::mutex mu;
    std::deque<std::string> got;  // (its lines, not yet read)
    bool posted = false, ended = false;
    int code = 0;
    BleLink link;  // what it said
    int asked = 0;  // (the main thread's: commands written whose answer, one each, has not come yet: what settle waits for)
    std::vector<i64> char_of_line;
    std::deque<BleLogLine> log;  // (the main thread's: the last kLogMost lines each way, for sequence)
    static constexpr size_t kLogMost = 2000;
    void logged(bool sent, const std::string& line) {
        if (log.size() >= kLogMost) log.pop_front();
        log.push_back({now_ns(), sent, line});
    }
    ~BleUi() {
        if (to >= 0) {
            (void)!::write(to, "quit\n", 5);
            ::close(to);
        }
        if (pid > 0) {
            for (int i = 0; i < 20 && ::waitpid(pid, nullptr, WNOHANG) == 0; ++i) ::usleep(50000);
            ::kill(pid, SIGTERM);
        }
        // (its last holder may be the reader itself, for a moment: then it is let go)
        if (reader.joinable()) reader.get_id() == std::this_thread::get_id() ? reader.detach() : reader.join();
        if (pid > 0) ::waitpid(pid, nullptr, 0);
    }
};

bool BleFeature::helper_ready(std::string* python) {
    const std::string dir = helper_dir();
    *python = helper_python();
    std::string why;
    if (dir.empty() || !fs_mkdirs(dir, &why) || !fs_write(dir + "/blit_ble.py", kHelper, &why) || !fs_write(dir + "/requirements.txt", kRequirements, &why)) {
        status_.notify("Cannot write the BLE helper: " + why, 1);
        return false;
    }
    if (::access(python->c_str(), X_OK) != 0) {
        missing_note("blit-ble:python", "");
        status_.notify("The BLE helper's Python package is not installed (bleak: blit offers to install it)", 1);
        return false;
    }
    return true;
}

void BleFeature::scan() {
    std::string python;
    if (!helper_ready(&python)) return;
    status_.notify("Scanning for BLE devices (5 s)\xE2\x80\xA6");
    tasks_.host_run({}, {python, "-u", helper_dir() + "/blit_ble.py", "scan", "5"}, helper_dir(), [this](int code, const std::string& out, const std::string& err) {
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
    std::string python;
    if (!helper_ready(&python)) return;
    if (ui_ && ui_->addr == addr && !ui_->ended) {
        panels_.view_open(&ui_->tab, ("BLE: " + (name.empty() ? addr : name)).c_str());
        return;
    }
    u64 tab = ui_ ? ui_->tab : 0;
    ui_.reset();  // (one device at a time: the last one let go)
    auto u = std::make_shared<BleUi>();
    u->addr = addr, u->name = name, u->tab = tab;
    const std::string script = helper_dir() + "/blit_ble.py";
    ProcessSpec spec;
    spec.argv = {python, "-u", script, "connect", addr};
    spec.in = spec.out = Stdio::kPipe, spec.err = Stdio::kInherit;
    Process p;
    if (std::string why; !process_start(spec, &p, &why)) return status_.notify("BLE: could not start its helper: " + why, 1);
    u->pid = p.pid, u->to = p.in;
    std::weak_ptr<BleUi> w = u;
    u->reader = std::thread([w, fd = p.out] {
        std::string buf;
        char chunk[4096];
        for (;;) {
            const ssize_t n = ::read(fd, chunk, sizeof chunk);
            if (n < 0 && errno == EINTR) continue;
            const std::shared_ptr<BleUi> ui = w.lock();
            if (!ui) break;
            bool post = false;
            {
                std::lock_guard l(ui->mu);
                if (n > 0) {
                    buf.append(chunk, static_cast<size_t>(n));
                    for (size_t nl; (nl = buf.find('\n')) != std::string::npos;) ui->got.push_back(buf.substr(0, nl)), buf.erase(0, nl + 1);
                } else {
                    int status = 0;
                    if (ui->pid > 0 && ::waitpid(ui->pid, &status, 0) == ui->pid) ui->code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status), ui->pid = -1;
                    ui->ended = true;
                }
                post = !ui->posted;
                ui->posted = true;
            }
            if (post) post_wake(Wake::kBle);
            if (n <= 0) break;
        }
        ::close(fd);
    });
    ui_ = u;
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
    std::deque<std::string> got;
    bool ended;
    int code;
    {
        std::lock_guard l(u.mu);
        got.swap(u.got);
        u.posted = false;
        ended = u.ended, code = u.code;
    }
    if (!panels_.tab_open(u.tab)) {  // (its tab closed: the device let go)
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
    if (!ui_) return false;
    std::lock_guard l(ui_->mu);
    return ui_->posted || (!ui_->ended && (ui_->asked > 0 || ui_->link.state.starts_with("Connecting")));
}

void BleFeature::command(const std::string& line) {
    if (!ui_ || ui_->to < 0 || ui_->ended) return status_.notify("Not connected to a BLE device", 1);
    if (line != "quit" && !status_.hardware_armed("send to the BLE device")) return;
    const std::string l = line + "\n";
    if (::write(ui_->to, l.data(), l.size()) != static_cast<ssize_t>(l.size())) return status_.notify("BLE: the helper is not listening", 1);
    ui_->logged(true, line);
    if (line != "quit") ++ui_->asked;
}

void BleFeature::sequence() {
    if (!ui_ || ui_->log.empty()) return status_.notify("Nothing said with a BLE device yet: scan for one and connect first", 1);
    const BleUi& u = *ui_;
    const std::string device = u.name.empty() ? u.addr : u.name;
    panels_.open_diagram(seq_page("BLE: sequence",
                               "BLE: " + device + " as a sequence diagram",
                               "What blit asked of the device (reads, writes, notifications turned on and off), its answers and the values it notified, the last " +
                                   std::to_string(u.log.size()) + " lines, each after the first by its time.",
                               seq_mermaid({"blit", device}, ble_sequence({u.log.begin(), u.log.end()}, device))));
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

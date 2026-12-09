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

#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>

#include "app.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "missing.hpp"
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

std::string printable(const std::string& hex) {
    std::string bytes;
    for (size_t i = 0; i + 1 < hex.size(); i += 2) bytes += static_cast<char>(std::strtol(hex.substr(i, 2).c_str(), nullptr, 16));
    std::string out = hex.empty() ? std::string("(empty)") : hex;
    bool text = !bytes.empty();
    for (const char c : bytes) text &= (c >= 32 && c < 127);
    if (text) out += "  \"" + bytes + "\"";
    if (bytes.size() >= 1 && bytes.size() <= 4) {
        u32 v = 0;
        for (size_t i = 0; i < bytes.size(); ++i) v |= static_cast<u32>(static_cast<u8>(bytes[i])) << (8 * i);
        out += "  = " + std::to_string(v);
    }
    return out;
}

}  // namespace

struct App::BleUi {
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
    // What it said:
    struct Char {
        std::string service, uuid, desc;
        i64 handle = 0;
        std::vector<std::string> props;
        std::string value, error;
        bool notifying = false;
        u64 changes = 0;
    };
    std::vector<Char> chars;
    std::vector<std::pair<std::string, std::string>> services;  // (uuid, description)
    std::vector<i64> char_of_line;
    std::string state = "Connecting\xE2\x80\xA6";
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

bool App::ble_helper_ready(std::string* python) {
    const std::string dir = helper_dir();
    *python = helper_python();
    std::string why;
    if (dir.empty() || !fs_mkdirs(dir, &why) || !fs_write(dir + "/blit_ble.py", kHelper, &why) || !fs_write(dir + "/requirements.txt", kRequirements, &why)) {
        notify("Cannot write the BLE helper: " + why, 1);
        return false;
    }
    if (::access(python->c_str(), X_OK) != 0) {
        missing_note("blit-ble:python", "");
        notify("The BLE helper's Python package is not installed (bleak: blit offers to install it)", 1);
        return false;
    }
    return true;
}

void App::ble_scan() {
    std::string python;
    if (!ble_helper_ready(&python)) return;
    notify("Scanning for BLE devices (5 s)\xE2\x80\xA6");
    host_run({}, {python, "-u", helper_dir() + "/blit_ble.py", "scan", "5"}, helper_dir(), [this](int code, const std::string& out, const std::string& err) {
        unnotify("Scanning for BLE devices (5 s)\xE2\x80\xA6");
        struct Dev {
            std::string addr, name, services;
            i64 rssi;
        };
        std::vector<Dev> devs;
        std::string error;
        for (size_t at = 0; at < out.size();) {
            size_t nl = out.find('\n', at);
            if (nl == std::string::npos) nl = out.size();
            json::Doc doc;
            if (doc.parse(out.substr(at, nl - at))) {
                const json::Value v = doc.root();
                if (v["device"].is_string()) {
                    Dev d{std::string(v["device"].str()), std::string(v["name"].str()), {}, v["rssi"].integer()};
                    for (const json::Value s : v["services"]) d.services += (d.services.empty() ? "" : ", ") + std::string(s.str()).substr(0, 8);
                    devs.push_back(std::move(d));
                } else if (v["error"].is_string()) {
                    error = v["error"].str();
                }
            }
            at = nl + 1;
        }
        if (code == 3) missing_note("blit-ble:python", "");
        if (devs.empty())
            return notify(!error.empty() ? "BLE: " + error : code != 0 ? "The BLE scan failed" + (err.empty() ? std::string() : ": " + err.substr(0, err.find('\n'))) : "No BLE devices are advertising nearby", error.empty() && code == 0 ? 0 : 1);
        std::stable_sort(devs.begin(), devs.end(), [](const Dev& a, const Dev& b) { return a.rssi > b.rssi; });
        std::vector<std::string> items;
        for (const Dev& d : devs)
            items.push_back((d.name.empty() ? std::string("(no name)") : d.name) + "  \xC2\xB7 " + d.addr + "  \xC2\xB7 " + std::to_string(d.rssi) + " dBm" +
                            (d.services.empty() ? "" : "  \xC2\xB7 " + d.services));
        find_choose_item("BLE device", items, [this, devs](int i) {
            if (i >= 0 && static_cast<size_t>(i) < devs.size()) ble_connect(devs[static_cast<size_t>(i)].addr, devs[static_cast<size_t>(i)].name);
        });
    });
}

void App::ble_connect(const std::string& addr, const std::string& name) {
    std::string python;
    if (!ble_helper_ready(&python)) return;
    if (ble_ && ble_->addr == addr && !ble_->ended) {
        debug_tab(ble_->tab, ("BLE: " + (name.empty() ? addr : name)).c_str());
        return;
    }
    u64 tab = ble_ ? ble_->tab : 0;
    ble_.reset();  // (one device at a time: the last one let go)
    auto u = std::make_shared<BleUi>();
    u->addr = addr, u->name = name, u->tab = tab;
    int in[2], out[2];
    if (::pipe(in) != 0 || ::pipe(out) != 0) return notify("BLE: no pipes", 1);
    const std::string script = helper_dir() + "/blit_ble.py";
    const pid_t pid = ::fork();
    if (pid == 0) {
        ::dup2(in[0], 0), ::dup2(out[1], 1);
        ::close(in[0]), ::close(in[1]), ::close(out[0]), ::close(out[1]);
        ::execl(python.c_str(), python.c_str(), "-u", script.c_str(), "connect", addr.c_str(), static_cast<char*>(nullptr));
        ::_exit(127);
    }
    ::close(in[0]), ::close(out[1]);
    if (pid < 0) {
        ::close(in[1]), ::close(out[0]);
        return notify("BLE: could not start its helper", 1);
    }
    ::fcntl(in[1], F_SETFD, FD_CLOEXEC);
    ::fcntl(out[0], F_SETFD, FD_CLOEXEC);
    u->pid = pid, u->to = in[1];
    std::weak_ptr<BleUi> w = u;
    u->reader = std::thread([w, fd = out[0]] {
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
    ble_ = u;
    Doc* d = debug_tab(u->tab, ("BLE: " + (name.empty() ? addr : name)).c_str());
    (void)d;
    ble_fill();
}

void App::ble_fill() {
    if (!ble_) return;
    BleUi& u = *ble_;
    Doc* d = find_doc(u.tab);
    if (!d) return;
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
    put((u.name.empty() ? u.addr : u.name + "  \xC2\xB7 " + u.addr) + "  \xC2\xB7 " + u.state + "  \xC2\xB7 Enter reads, w writes, n notifies", 3, 0);
    std::string service;
    for (const BleUi::Char& c : u.chars) {
        if (c.service != service) {
            service = c.service;
            std::string desc;
            for (const auto& [uuid, dsc] : u.services)
                if (uuid == service) desc = dsc;
            put("", 0, 0);
            put("Service " + service + (desc.empty() || desc == "Unknown" ? std::string() : "  " + desc), 3, 0);
        }
        std::string props;
        for (const std::string& p : c.props) props += (props.empty() ? "" : ", ") + p;
        put("  " + c.uuid + (c.desc.empty() || c.desc == "Unknown" ? std::string() : "  " + c.desc) + "  [" + props + "]" + (c.notifying ? "  (notifying)" : ""), 0, c.handle);
        if (!c.value.empty() || c.changes) put("      = " + printable(c.value) + (c.changes > 1 ? "  (" + std::to_string(c.changes) + " values)" : ""), 0, c.handle);
        if (!c.error.empty()) put("      ! " + c.error, 4, c.handle);
    }
    const i64 line = pane_->doc && pane_->doc->id == u.tab ? static_cast<i64>(d->ed.buf.line_of(d->ed.cursor())) : (u.chars.empty() ? 0 : 3);
    debug_tab_fill(*d, std::move(text), std::move(off), std::move(style), line, 0);
}

void App::ble_done() {
    if (!ble_) return;
    BleUi& u = *ble_;
    std::deque<std::string> got;
    bool ended;
    int code;
    {
        std::lock_guard l(u.mu);
        got.swap(u.got);
        u.posted = false;
        ended = u.ended, code = u.code;
    }
    if (!find_doc(u.tab)) {  // (its tab closed: the device let go)
        ble_.reset();
        return;
    }
    auto find = [&u](i64 h) -> BleUi::Char* {
        for (BleUi::Char& c : u.chars)
            if (c.handle == h) return &c;
        return nullptr;
    };
    for (const std::string& line : got) {
        json::Doc doc;
        if (!doc.parse(line)) continue;
        const json::Value v = doc.root();
        if (v["connected"].is_string()) {
            u.state = "connected";
            if (v["mtu"].integer()) u.state += ", MTU " + std::to_string(v["mtu"].integer());
            u.chars.clear(), u.services.clear();
            for (const json::Value s : v["services"]) {
                u.services.emplace_back(s["uuid"].str(), s["description"].str());
                for (const json::Value c : s["chars"]) {
                    BleUi::Char ch;
                    ch.service = s["uuid"].str(), ch.uuid = c["uuid"].str(), ch.desc = c["description"].str(), ch.handle = c["handle"].integer();
                    for (const json::Value p : c["properties"]) ch.props.emplace_back(p.str());
                    u.chars.push_back(std::move(ch));
                }
            }
        } else if (v["read"].is_number() || v["value"].is_number()) {
            if (BleUi::Char* c = find(v["read"].is_number() ? v["read"].integer() : v["value"].integer())) c->value = v["hex"].str(), c->error.clear(), ++c->changes;
        } else if (v["wrote"].is_number()) {
            if (BleUi::Char* c = find(v["wrote"].integer())) c->error.clear(), notify("Wrote " + c->uuid.substr(0, 8));
        } else if (v["notifying"].is_number() || v["stopped"].is_number()) {
            if (BleUi::Char* c = find(v["notifying"].is_number() ? v["notifying"].integer() : v["stopped"].integer())) c->notifying = v["notifying"].is_number(), c->error.clear();
        } else if (v["disconnected"].boolean()) {
            u.state = "disconnected";
        } else if (v["error"].is_string()) {
            if (BleUi::Char* c = v["handle"].is_number() ? find(v["handle"].integer()) : nullptr) c->error = v["error"].str();
            else u.state = "failed: " + std::string(v["error"].str());
        }
    }
    if (ended) {
        if (code == 3) missing_note("blit-ble:python", ""), u.state = "bleak is not installed";
        else if (u.state.starts_with("Connecting") || u.state == "connected") u.state = code == 0 ? "disconnected" : "the helper ended (status " + std::to_string(code) + ")";
    }
    ble_fill();
}

bool App::ble_busy() const {
    if (!ble_) return false;
    std::lock_guard l(ble_->mu);
    return ble_->posted;
}

void App::ble_command(const std::string& line) {
    if (!ble_ || ble_->to < 0 || ble_->ended) return notify("Not connected to a BLE device", 1);
    const std::string l = line + "\n";
    if (::write(ble_->to, l.data(), l.size()) != static_cast<ssize_t>(l.size())) notify("BLE: the helper is not listening", 1);
}

bool App::ble_key(const SDL_KeyboardEvent& k) {
    if (!ble_ || !pane_->doc || pane_->doc->id != ble_->tab || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT))) return false;
    BleUi& u = *ble_;
    const u64 line = pane_->doc->ed.buf.line_of(pane_->doc->ed.cursor());
    const i64 h = line < u.char_of_line.size() ? u.char_of_line[line] : 0;
    const BleUi::Char* c = nullptr;
    for (const BleUi::Char& x : u.chars)
        if (x.handle == h) c = &x;
    auto has = [c](const char* p) { return c && std::ranges::find(c->props, std::string(p)) != c->props.end(); };
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
        case SDLK_R:
            if (!c) return k.key == SDLK_R;
            term_drop_text_ = true;
            if (!has("read")) return notify(c->uuid.substr(0, 8) + " cannot be read (" + (c->props.empty() ? std::string("no properties") : "it is " + c->props.front()) + ")", 1), true;
            ble_command("read " + std::to_string(h));
            return true;
        case SDLK_W: {
            if (!c) return false;
            term_drop_text_ = true;
            if (!has("write") && !has("write-without-response")) return notify(c->uuid.substr(0, 8) + " cannot be written", 1), true;
            const bool nr = !has("write");
            find_choose(kFindInput, "Write to " + c->uuid.substr(0, 8) + " (bytes in hex: 01ff, or \"text\")", {}, [this, h, nr](const std::string& typed) {
                std::string hex;
                if (typed.size() >= 2 && typed.front() == '"' && typed.back() == '"') {
                    char b[4];
                    for (size_t i = 1; i + 1 < typed.size(); ++i) std::snprintf(b, sizeof b, "%02x", static_cast<u8>(typed[i])), hex += b;
                } else {
                    for (const char ch : typed)
                        if (std::isxdigit(static_cast<unsigned char>(ch))) hex += ch;
                        else if (ch != ' ' && ch != ':') return notify("Not bytes in hex: " + typed, 1);
                    if (hex.size() % 2) return notify("An odd number of hex digits: " + typed, 1);
                }
                ble_command(std::string(nr ? "writenr " : "write ") + std::to_string(h) + " " + hex);
            });
            return true;
        }
        case SDLK_N:
            if (!c) return false;
            term_drop_text_ = true;
            if (!has("notify") && !has("indicate")) return notify(c->uuid.substr(0, 8) + " has no notifications", 1), true;
            ble_command(std::string(c->notifying ? "stop " : "notify ") + std::to_string(h));
            return true;
        default: return false;
    }
}

}  // namespace blit

// A CAN bus (can.hpp): "Watch the CAN bus…" runs candump on a SocketCAN
// interface (can0, vcan0), or python-can's logger for an adapter named
// INTERFACE:CHANNEL (slcan:/dev/tty.usbmodem1, pcan:PCAN_USBBUS1,
// gs_usb:0), and "Open a CAN log…" reads a log candump, python-can or
// Vector's ASC wrote. Either way the frames go through the project's DBC
// (the one there is, or the one picked) into a tab with a row for each
// message, its count, its period and its signals decoded, and into a VCD
// beside it in a wave tab, each signal a trace. "Send a CAN frame…" sends
// one (cansend, or python-can), on the bus watched.

#include <unistd.h>

#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <mutex>

#include "app.hpp"
#include "build.hpp"
#include "can.hpp"
#include "fsio.hpp"
#include "job.hpp"
#include "missing.hpp"
#include "wake.hpp"

namespace blit {

struct App::CanUi {
    Dbc dbc;
    std::string dbc_name;  // (its file's name; "" for none)
    std::unique_ptr<CanVcd> vcd;
    std::string vcd_path, source, iface;  // (source: the log's name, or the interface watched)
    struct Row {
        u64 count = 0;
        double first = 0, last = 0, period = 0;
        std::string data;
        bool extended = false;
        std::vector<CanValue> values;
    };
    std::map<std::pair<bool, u32>, Row> rows;  // (standard ids first, then extended ones)
    u64 frames = 0, unread = 0;
    u64 tab = 0;
    // A watch:
    std::unique_ptr<Jobs> jobs;
    u64 job = 0;
    bool running = false, starting = false;
    std::mutex mu;
    std::string pending, err;  // (what it wrote, not yet read; its errors)
    bool ended = false, posted = false;
    int code = 0;
};

namespace {

// A python-can interface: "slcan:/dev/ttyACM0" -> {slcan, /dev/ttyACM0}; a
// SocketCAN one ("can0") has no colon.
bool python_can(const std::string& iface, std::string* interface, std::string* channel) {
    const size_t colon = iface.find(':');
    if (colon == std::string::npos) return false;
    *interface = iface.substr(0, colon), *channel = iface.substr(colon + 1);
    return true;
}

std::string period_text(double s) {
    char b[32];
    if (s <= 0) return "";
    if (s < 1) std::snprintf(b, sizeof b, "%.1f ms", s * 1000);
    else std::snprintf(b, sizeof b, "%.2f s", s);
    return b;
}

std::string hex_text(std::string_view data) {
    std::string out;
    char b[4];
    for (const char c : data) {
        std::snprintf(b, sizeof b, "%s%02X", out.empty() ? "" : " ", static_cast<u8>(c));
        out += b;
    }
    return out;
}

}  // namespace

// The project's DBC: the one there is, else the one picked (none: the
// frames shown raw), then fn.
void App::can_dbc_then(std::function<void()> fn) {
    if (!can_) can_ = std::make_shared<CanUi>();
    const std::string* root = panel_root();
    std::vector<std::string> found = root ? files_under(*root, {".dbc", ".DBC"}, 4, 50) : std::vector<std::string>{};
    auto use = [this, fn](const std::string& path) {
        CanUi& u = *can_;
        u.dbc = Dbc{}, u.dbc_name.clear();
        if (!path.empty()) {
            std::string text;
            if (!fs_read(path, &text)) {
                notify("Cannot read " + path, 1);
            } else {
                std::vector<std::string> errors;
                u.dbc = dbc_read(text, &errors);
                u.dbc_name = path.substr(path.rfind('/') + 1);
                if (!errors.empty())
                    notify(u.dbc_name + ": " + std::to_string(errors.size()) + (errors.size() == 1 ? " line" : " lines") + " not read (" + errors.front() + ")", 1);
            }
        }
        fn();
    };
    if (found.size() <= 1) return use(found.empty() ? std::string() : found.front());
    std::vector<std::string> items;
    for (const std::string& f : found) items.push_back(f.substr(root->size() + 1));
    find_choose_item("DBC", items, [found, use](int i) {
        if (i >= 0 && static_cast<size_t>(i) < found.size()) use(found[static_cast<size_t>(i)]);
    });
}

// A fresh tab and VCD for frames from `source`.
bool App::can_begin(const std::string& source) {
    CanUi& u = *can_;
    u.rows.clear(), u.frames = 0, u.unread = 0, u.source = source;
    u.vcd = std::make_unique<CanVcd>(u.dbc);
    const std::string dir = cache_dir() + "/numbers";
    std::string why;
    if (cache_dir().empty() || !fs_mkdirs(dir, &why)) {
        notify("Nowhere to keep the bus's VCD" + (why.empty() ? std::string() : ": " + why), 1);
        return false;
    }
    static u32 made = 0;
    u.vcd_path = dir + "/can-" + std::to_string(::getpid()) + "-" + std::to_string(++made) + ".vcd";
    return fs_write(u.vcd_path, u.vcd->header(), &why) || (notify("Cannot write " + u.vcd_path + ": " + why, 1), false);
}

// Lines of frames: the rows and the VCD.
void App::can_feed(std::string_view text) {
    CanUi& u = *can_;
    std::string vcd;
    double last = -1;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        CanFrame f;
        const std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        if (!can_frame_read(line, &f) || f.remote) {
            if (!line.empty() && !f.remote) ++u.unread;
            continue;
        }
        if (f.time < last) f.time = last;  // (a VCD's times only go on)
        last = f.time;
        CanUi::Row& r = u.rows[{f.extended, f.id}];
        if (r.count) r.period = (f.time - r.first) / static_cast<double>(r.count);
        else r.first = f.time;
        ++r.count, r.last = f.time, r.data = f.data, r.extended = f.extended;
        if (const DbcMessage* m = u.dbc.find(f.id, f.extended)) r.values = can_decode(*m, f.data);
        ++u.frames;
        vcd += u.vcd->frame(f);
    }
    if (!vcd.empty() && !u.vcd_path.empty()) {
        if (FILE* fp = std::fopen(u.vcd_path.c_str(), "ab")) {
            std::fwrite(vcd.data(), 1, vcd.size(), fp);
            std::fclose(fp);
        }
    }
}

void App::can_fill(bool front) {
    CanUi& u = *can_;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    auto put = [&](const std::string& l, u8 st) {
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(st);
        text += l + "\n";
    };
    put("CAN: " + u.source + (u.running ? " (watching)" : "") + "  \xC2\xB7 " + (u.dbc_name.empty() ? std::string("no DBC") : u.dbc_name) + "  \xC2\xB7 " +
            std::to_string(u.frames) + (u.frames == 1 ? " frame, " : " frames, ") + std::to_string(u.rows.size()) + (u.rows.size() == 1 ? " id" : " ids") +
            (u.unread ? ", " + std::to_string(u.unread) + " lines not frames" : std::string()) + (u.running ? "  \xC2\xB7 s sends a frame, x stops" : "  \xC2\xB7 s sends a frame"),
        3);
    for (const auto& [key, r] : u.rows) {
        const DbcMessage* m = u.dbc.find(key.second, key.first);
        char count[32];
        std::snprintf(count, sizeof count, "%6llu", static_cast<unsigned long long>(r.count));
        put("", 0);
        put(can_id_text(key.second, key.first) + "  " + (m ? m->name : std::string("?")) + "  \xC3\x97" + count + "  " + period_text(r.period) + "  [" +
                std::to_string(r.data.size()) + "] " + hex_text(r.data),
            m ? 3 : 4);
        for (const CanValue& v : r.values) put("    " + v.name + " = " + v.text, 0);
    }
    if (u.rows.empty()) put(u.running ? "(no frames yet)" : "(no frames)", 4);
    // (one on show filled where it is, its cursor kept; else a tab in front)
    Doc* d = u.tab && !front ? find_doc(u.tab) : nullptr;
    const i64 line = d ? static_cast<i64>(d->ed.buf.line_of(d->ed.cursor())) : 0;
    if (!d) d = debug_tab(u.tab, "CAN bus");
    debug_tab_fill(*d, std::move(text), std::move(off), std::move(style), line, 0);
}

void App::can_open_log() {
    const std::string* root = panel_root();
    find_choose(kFindOpen, "CAN log", root ? *root + "/" : std::string(), [this](const std::string& p) {
        if (p.empty()) return;
        const std::string path = full_path(p);
        std::string text;
        if (!fs_read(path, &text, 256u << 20)) return notify("Cannot read " + path, 1);
        can_dbc_then([this, path, text = std::move(text)] {
            if (can_->running) return notify("Stop watching the bus first (x in its tab)", 1);
            if (!can_begin(path.substr(path.rfind('/') + 1))) return;
            can_feed(text);
            wave_show(can_->vcd_path, false, false);
            can_fill(true);  // (in front of the wave)
            if (!can_->frames) notify("No CAN frames in " + path + " (candump's, python-can's or an ASC log's)", 1);
        });
    });
}

void App::can_watch() {
    if (can_ && can_->running) return notify("Already watching " + can_->iface + " (x in its tab stops it)");
    std::string typed = can_ && !can_->iface.empty() ? can_->iface : std::string("can0");
    find_choose(kFindInput, "CAN interface (can0, or slcan:/dev/ttyACM0, pcan:PCAN_USBBUS1)", typed, [this](const std::string& iface) {
        if (iface.empty()) return;
        can_dbc_then([this, iface] { can_start(iface); });
    });
}

void App::can_start(const std::string& iface) {
    CanUi& u = *can_;
    std::string interface, channel;
    JobSpec spec;
    if (python_can(iface, &interface, &channel)) spec.argv = {"python3", "-m", "can.logger", "-i", interface, "-c", channel};
    else spec.argv = {"candump", "-L", iface};
    if (!can_begin(iface)) return;
    u.iface = iface;
    if (!u.jobs) u.jobs = std::make_unique<Jobs>();
    {
        std::lock_guard lock(u.mu);
        u.pending.clear(), u.err.clear(), u.ended = false, u.posted = false, u.code = 0;
    }
    spec.stream_out = spec.stream_err = true;
    std::weak_ptr<CanUi> w = can_;
    spec.sink = [w](JobEvent&& e) {
        const std::shared_ptr<CanUi> ui = w.lock();
        if (!ui) return;
        bool post = false;
        {
            std::lock_guard lock(ui->mu);
            if (e.kind == JobEvent::kOut) ui->pending += e.out;
            else if (e.kind == JobEvent::kErr) ui->err += e.out + e.err;
            else ui->ended = true, ui->code = e.code, ui->err += e.err;
            post = !ui->posted;
            ui->posted = true;
        }
        if (post) post_wake(Wake::kCan);
    };
    u.job = u.jobs->start(std::move(spec));
    u.running = u.starting = true;
    wave_show(u.vcd_path, false, false);
    can_fill(true);  // (in front of the wave)
    notify("Watching " + iface + (u.dbc_name.empty() ? std::string() : " through " + u.dbc_name) + "\xE2\x80\xA6");
}

void App::can_stop() {
    if (!can_ || !can_->running) return notify("The CAN bus is not being watched");
    can_->jobs->stop(can_->job);
}

// What the watch wrote: whole lines read, the tab and the wave read on.
void App::can_done() {
    if (!can_) return;
    CanUi& u = *can_;
    std::string got, err;
    bool ended = false;
    int code = 0;
    {
        std::lock_guard lock(u.mu);
        const size_t nl = u.pending.rfind('\n');
        if (nl != std::string::npos) got = u.pending.substr(0, nl + 1), u.pending.erase(0, nl + 1);
        if (u.ended) {
            ended = true, u.ended = false, code = u.code, err = u.err;
            got += u.pending, u.pending.clear();
        }
        u.posted = false;
    }
    u.starting = false;
    if (!got.empty()) {
        can_feed(got);
        wave_changed(u.vcd_path);
    }
    if (ended) u.running = false;
    can_fill();
    if (!ended) return;
    while (!err.empty() && (err.back() == '\n' || err.back() == '\r')) err.pop_back();
    if (const size_t nl = err.rfind('\n'); nl != std::string::npos) err = err.substr(nl + 1);
    std::string interface, channel;
    const bool py = python_can(u.iface, &interface, &channel);
    if (code == -1 || code == 127) notify(py ? "python3 could not start, or has no python-can (pip install python-can)" : not_installed("candump", "") + " (can-utils)", 1);
    else if (code != 0 && code != 128 + 15 && code != 128 + 2) notify("Watching " + u.iface + " stopped" + (err.empty() ? " (status " + std::to_string(code) + ")" : ": " + err), 1);
    else notify("Stopped watching " + u.iface + ": " + std::to_string(u.frames) + (u.frames == 1 ? " frame" : " frames"));
}

bool App::can_busy() const { return can_ && can_->jobs && (can_->starting || can_->posted); }

// One frame sent ("123#DEADBEEF", "18FEF100#01", "123#R"), on the bus
// watched (else the one typed).
void App::can_send() {
    std::string iface = can_ && !can_->iface.empty() ? can_->iface : std::string("can0");
    find_choose(kFindInput, "Send on " + iface + " (ID#DATA, e.g. 123#DEADBEEF; IFACE ID#DATA for another bus)", {}, [this, iface](const std::string& typed) {
        std::string bus = iface, frame = typed;
        if (const size_t sp = typed.rfind(' '); sp != std::string::npos) bus = typed.substr(0, sp), frame = typed.substr(sp + 1);
        CanFrame f;
        if (!can_frame_read("(0) x " + frame, &f)) return notify("Not a frame: " + frame + " (ID#DATA, the id and bytes in hex)", 1);
        std::string interface, channel;
        std::vector<std::string> argv;
        if (python_can(bus, &interface, &channel)) {
            char id[16];
            std::snprintf(id, sizeof id, "%u", f.id);
            argv = {"python3", "-c",
                    "import can,sys\n"
                    "b=can.Bus(interface=sys.argv[1],channel=sys.argv[2])\n"
                    "b.send(can.Message(arbitration_id=int(sys.argv[3]),is_extended_id=sys.argv[4]=='1',is_remote_frame=sys.argv[5]=='1',data=bytes.fromhex(sys.argv[6])))\n"
                    "b.shutdown()\n",
                    interface, channel, id, f.extended ? "1" : "0", f.remote ? "1" : "0", hex_text(f.data)};
            std::erase(argv.back(), ' ');
        } else {
            argv = {"cansend", bus, frame};
        }
        const std::string* root = panel_root();
        host_run({}, argv, root ? *root : std::string(), [this, bus, frame](int code, const std::string& out, const std::string& err) {
            if (code == 0) return notify("Sent " + frame + " on " + bus);
            std::string why = err.empty() ? out : err;
            while (!why.empty() && (why.back() == '\n' || why.back() == '\r')) why.pop_back();
            if (const size_t nl = why.rfind('\n'); nl != std::string::npos) why = why.substr(nl + 1);
            notify("Could not send " + frame + " on " + bus + (why.empty() ? " (status " + std::to_string(code) + ")" : ": " + why), 1);
        });
    });
}

bool App::can_key(const SDL_KeyboardEvent& k) {
    if (!can_ || !can_->tab || pane_->doc->id != can_->tab || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT))) return false;
    if (k.key == SDLK_S) {
        term_drop_text_ = true;
        can_send();
        return true;
    }
    if (k.key == SDLK_X && can_->running) {
        term_drop_text_ = true;
        can_stop();
        return true;
    }
    return false;
}

}  // namespace blit

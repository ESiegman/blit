// A CAN bus (can.hpp): "Watch the CAN bus…" runs candump on a SocketCAN
// interface (can0, vcan0), or python-can's logger for an adapter named
// INTERFACE:CHANNEL (slcan:/dev/tty.usbmodem1, pcan:PCAN_USBBUS1,
// gs_usb:0), and "Open a CAN log…" reads a log candump, python-can or
// Vector's ASC wrote. Either way the frames go through the project's DBC or
// KCD file (the one there is, or the one picked) into a tab with a row for
// each message, its count, its period, its bytes (those that change lit) and
// its signals decoded, and into a VCD beside it in a wave tab, each signal a
// trace. On a J1939 bus (j1939.hpp) a message is found by its parameter
// group, and one of several frames has a row of its own once they are
// joined. "Send a CAN frame…" sends one (cansend, or python-can), on the bus
// watched; "Replay a CAN log…" is appcanreplay.cpp's.

#include <unistd.h>

#include <cmath>
#include <cstdio>
#include <deque>
#include <map>
#include <memory>
#include <mutex>

#include "appcan.hpp"
#include "appcanreplay.hpp"
#include "devicelist.hpp"
#include "build.hpp"
#include "can.hpp"
#include "canbits.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "grid.hpp"
#include "j1939.hpp"
#include "job.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "wake.hpp"

namespace blit {

struct CanFeature::CanUi {
    Dbc dbc;
    std::string dbc_name;  // (its file's name; "" for none)
    std::unique_ptr<CanVcd> vcd;
    std::string vcd_path, source, iface;  // (source: the log's name, or the interface watched)
    struct Row {
        u64 count = 0;
        double first = 0, last = 0, period = 0;
        u32 packets = 0;
        std::string data;
        CanBits bits;
    };
    enum Kind : u8 { kStandard, kExtended, kJoined };
    std::map<std::pair<Kind, u32>, Row> rows;  // (in that order; kJoined: J1939 messages of several frames)
    J1939Join join;
    bool show_bits = false;
    double latest = 0;     // the last frame's time
    std::string log_path;  // (source is a log: the file)
    u64 frames = 0, unread = 0;
    std::deque<CanFrame> trail;  // the last kTrailMost frames (sequence)
    static constexpr size_t kTrailMost = 2000;
    u64 tab = 0;
    u64 finding = 0;     // (what is read on another machine, a log or a database: the newest one's number)
    size_t reading = 0;  // (how many are under way)
    // A watch:
    std::unique_ptr<Jobs> jobs;
    u64 job = 0;
    bool running = false, starting = false;
    std::mutex mu;
    std::string pending, err;  // (what it wrote, not yet read; its errors)
    bool ended = false, posted = false;
    int code = 0;
    std::vector<std::function<void(std::string)>> gone;  // (told once the watch has ended: devicedesk.hpp)
};

namespace {

std::string period_text(double s) {
    char b[32];
    if (s <= 0) return "";
    if (s < 1) std::snprintf(b, sizeof b, "%.1f ms", s * 1000);
    else std::snprintf(b, sizeof b, "%.2f s", s);
    return b;
}

}  // namespace

namespace {
DeviceClaim can_claim(const std::string& iface) {
    DeviceClaim c = can_bus_claim(iface);
    c.what = "watching the CAN bus " + iface;
    c.busy = "its frames are being watched";
    return c;
}
}  // namespace

CanFeature::CanFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, DeviceAccess& devices)
    : panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), devices_(devices), replay_(std::make_unique<CanReplay>(panels, tasks, status, devices, [this](const CanFrame& f) { return say(f); })) {
    devices_.devices().holder({
        .name = "can",
        .claims =
            [this] {
                std::vector<DeviceClaim> out;
                if (ui_ && ui_->running) out.push_back(can_claim(ui_->iface));
                return out;
            },
        .let_go =
            [this](const DeviceClaim&, std::function<void(std::string)> gone) {
                if (!ui_ || !ui_->running) return gone({});
                ui_->gone.push_back(std::move(gone));
                stop();
            },
        .take_back = {},
    });
}

CanFeature::~CanFeature() = default;

void CanFeature::use_network(const std::string& name, CanNetwork network, const std::function<void()>& fn) {
    ui_->dbc = std::move(network.dbc);
    ui_->dbc_name = name + (network.name.empty() ? std::string() : ": " + network.name);
    fn();
}

// The project's DBC or KCD file: the one there is, else the one picked
// (none: the frames shown raw), then fn. Of a KCD file of several buses,
// the one picked. A folder on another machine is looked through, and its
// file read, on a worker: each folder of it is a wait for the network.
void CanFeature::dbc_then(std::function<void()> fn) {
    if (!ui_) ui_ = std::make_shared<CanUi>();
    const std::string* root = workspace_.open_folder();
    const auto look = [](const std::string& dir) { return files_under(dir, {".dbc", ".DBC", ".kcd", ".KCD"}, 4, 50); };
    if (!root || !is_remote(*root)) return dbc_use(root ? *root : std::string(), root ? look(*root) : std::vector<std::string>{}, std::move(fn));
    const std::string note = "Looking for a CAN database in the folder\u2026";
    status_.notify(note);
    ++ui_->reading;
    tasks_.job([this, look, note, fn = std::move(fn), dir = *root, n = ++ui_->finding](std::stop_token) -> std::function<void()> {
        return [this, note, fn, dir, n, found = look(dir)]() mutable {
            --ui_->reading;
            status_.unnotify(note);
            if (n != ui_->finding) return;  // (asked again since)
            dbc_use(dir, std::move(found), std::move(fn));
        };
    });
}

// A file read, at once or, one of another machine's, on a worker, then fn
// (unless another has been asked for since).
void CanFeature::read_then(const std::string& path, u64 most, std::function<void(bool read, const std::string& text)> fn) {
    if (!ui_) ui_ = std::make_shared<CanUi>();
    if (!is_remote(path)) {
        std::string text;
        const bool read = fs_read(path, &text, most);
        return fn(read, text);
    }
    ++ui_->reading;
    tasks_.job([this, path, most, fn = std::move(fn), n = ++ui_->finding](std::stop_token) -> std::function<void()> {
        std::string text;
        const bool read = fs_read(path, &text, most);
        return [this, fn, n, read, text = std::move(text)] {
            --ui_->reading;
            if (n == ui_->finding) fn(read, text);
        };
    });
}

void CanFeature::dbc_use(const std::string& root, std::vector<std::string> found, std::function<void()> fn) {
    auto take = [this, fn](const std::string& path, bool read, const std::string& text) {
        if (!read) {
            status_.notify("Cannot read " + path, 1);
            return use_network({}, {}, fn);
        }
        const std::string name = path.substr(path.rfind('/') + 1);
        std::vector<std::string> errors;
        auto networks = std::make_shared<std::vector<CanNetwork>>(can_networks(text, &errors));
        if (!errors.empty())
            status_.notify(name + ": " + std::to_string(errors.size()) + (errors.size() == 1 ? " part" : " parts") + " not read (" + errors.front() + ")", 1);
        if (networks->empty()) return use_network({}, {}, fn);
        if (networks->size() == 1) return use_network(name, std::move(networks->front()), fn);
        std::vector<std::string> buses;
        for (const CanNetwork& n : *networks) buses.push_back(n.name + ": " + std::to_string(n.dbc.messages.size()) + (n.dbc.messages.size() == 1 ? " message" : " messages"));
        status_.choose("Which bus of " + name, buses, [this, networks, name, fn](int i) {
            if (i >= 0 && static_cast<size_t>(i) < networks->size()) use_network(name, std::move((*networks)[static_cast<size_t>(i)]), fn);
        });
    };
    auto use = [this, fn, take](const std::string& path) {
        if (path.empty()) return use_network({}, {}, fn);
        read_then(path, 4u << 20, [take, path](bool read, const std::string& text) { take(path, read, text); });
    };
    if (found.size() <= 1) return use(found.empty() ? std::string() : found.front());
    std::vector<std::string> items;
    for (const std::string& f : found) items.push_back(f.substr(root.size() + 1));
    status_.choose("CAN database", items, [found, use](int i) {
        if (i >= 0 && static_cast<size_t>(i) < found.size()) use(found[static_cast<size_t>(i)]);
    });
}

// A fresh tab and VCD for frames from `source`.
bool CanFeature::begin(const std::string& source) {
    CanUi& u = *ui_;
    u.rows.clear(), u.frames = 0, u.unread = 0, u.source = source;
    u.join = {}, u.latest = 0, u.log_path.clear();
    u.trail.clear();
    u.vcd = std::make_unique<CanVcd>(u.dbc);
    const std::string dir = cache_dir() + "/numbers";
    std::string why;
    if (cache_dir().empty() || !fs_mkdirs(dir, &why)) {
        status_.notify("Nowhere to keep the bus's VCD" + (why.empty() ? std::string() : ": " + why), 1);
        return false;
    }
    static u32 made = 0;
    u.vcd_path = dir + "/can-" + std::to_string(::getpid()) + "-" + std::to_string(++made) + ".vcd";
    return fs_write(u.vcd_path, u.vcd->header(), &why) || (status_.notify("Cannot write " + u.vcd_path + ": " + why, 1), false);
}

// A frame of the bus, or a message joined from several: its row, its bits,
// the wave and the diagram.
void CanFeature::count(CanFrame f, std::string* vcd) {
    CanUi& u = *ui_;
    CanUi::Row& r = u.rows[{f.packets ? CanUi::kJoined : f.extended ? CanUi::kExtended : CanUi::kStandard, f.id}];
    if (r.count) r.period = (f.time - r.first) / static_cast<double>(r.count);
    else r.first = f.time;
    ++r.count, r.last = f.time, r.data = f.data, r.packets = f.packets;
    r.bits.frame(f.time, f.data);
    *vcd += u.vcd->frame(f);
    if (u.trail.size() >= CanUi::kTrailMost) u.trail.pop_front();
    u.trail.push_back(std::move(f));
}

std::string CanFeature::say(const CanFrame& f) const {
    const DbcMessage* m = ui_ ? ui_->dbc.find(f.id, f.extended) : nullptr;
    if (!m || f.remote) return m ? m->name : std::string();
    std::string out = m->name;
    const char* sep = " ";
    for (const CanValue& v : can_decode(*m, f.data, ui_->dbc.j1939)) out += std::exchange(sep, ", ") + v.name + "=" + v.text;
    return out;
}

// Lines of frames: the rows and the VCD.
void CanFeature::feed(std::string_view text) {
    CanUi& u = *ui_;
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
        u.latest = last = f.time;
        ++u.frames;
        CanFrame whole;
        const bool joined = u.join.feed(f, &whole);
        count(std::move(f), &vcd);
        if (!joined) continue;
        u.dbc.j1939 = true;  // (nothing else sends messages so)
        count(std::move(whole), &vcd);
    }
    if (!vcd.empty() && !u.vcd_path.empty()) {
        if (FILE* fp = std::fopen(u.vcd_path.c_str(), "ab")) {
            std::fwrite(vcd.data(), 1, vcd.size(), fp);
            std::fclose(fp);
        }
    }
}

void CanFeature::fill(bool front) {
    CanUi& u = *ui_;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    auto put = [&](const std::string& l, u8 st) {
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(st);
        text += l + "\n";
    };
    // The bytes and bits of a row: those that changed lit, one no signal of
    // the database has in another colour, the last half second's on a lit background.
    enum : u8 { kStill = 4, kChanges = 5, kUnknown = 6, kJustNow = 2 };  // (+ kJustNow)
    constexpr double kLately = 0.5;
    auto span = [&](const std::string& s, u8 st) {
        if (style.empty() || style.back() != st) off.push_back(static_cast<u32>(text.size())), style.push_back(st);
        text += s;
    };
    auto lit = [&](const CanUi::Row& r, const std::vector<bool>& known, u32 bit, u32 n) {
        u8 st = kStill;
        for (u32 b = bit; b < bit + n; ++b) {
            if (!r.bits.changes(b)) continue;
            const bool now = st >= kChanges + kJustNow || r.bits.changed_since(b, u.latest - kLately);
            const bool unknown = st == kUnknown || st == kUnknown + kJustNow || b >= known.size() || !known[b];
            st = static_cast<u8>((unknown ? kUnknown : kChanges) + (now ? kJustNow : 0));
        }
        return st;
    };
    put("CAN: " + u.source + (u.running ? " (watching)" : "") + "  \xC2\xB7 " + (u.dbc_name.empty() ? std::string("no DBC") : u.dbc_name) + (u.dbc.j1939 ? "  \xC2\xB7 J1939" : "") + "  \xC2\xB7 " +
            std::to_string(u.frames) + (u.frames == 1 ? " frame, " : " frames, ") + std::to_string(u.rows.size()) + (u.rows.size() == 1 ? " id" : " ids") +
            (u.unread ? ", " + std::to_string(u.unread) + " lines not frames" : std::string()) +
            (u.join.cut() ? ", " + std::to_string(u.join.cut()) + (u.join.cut() == 1 ? " J1939 message" : " J1939 messages") + " cut short" : std::string()),
        3);
    put(std::string(u.show_bits ? "b no bits" : "b bits") + ", c forget changes, j J1939 " + (u.dbc.j1939 ? "off" : "on") + ", s send" + (u.running ? ", x stop" : u.log_path.empty() ? "" : ", r replay"), 4);
    for (const auto& [key, r] : u.rows) {
        const bool extended = key.first != CanUi::kStandard;
        const DbcMessage* m = u.dbc.find(key.second, extended);
        const J1939Id group = j1939_id(key.second);
        std::string name = m ? m->name : std::string();
        if (name.empty() && extended && u.dbc.j1939) name = j1939_name(group.group);
        std::vector<bool> known;
        if (m)
            for (const DbcSignal& s : m->signals)
                for (const u32 b : can_signal_bits(s)) {
                    if (b >= known.size()) known.resize(b + 1);
                    known[b] = true;
                }
        char b[48];
        std::snprintf(b, sizeof b, "%6llu", static_cast<unsigned long long>(r.count));
        put("", 0);
        const u8 head = m ? 3 : 4;
        span(can_id_text(key.second, extended) + "  " + (name.empty() ? "?" : name) + "  \xC3\x97" + b + "  " + period_text(r.period) + "  [" + std::to_string(r.data.size()) + "]", head);
        constexpr size_t kMostBytes = 64;  // (of a long J1939 message, on its row)
        for (u32 i = 0; i < std::min(r.data.size(), kMostBytes); ++i) {
            span(" ", head);
            std::snprintf(b, sizeof b, "%02X", static_cast<u8>(r.data[i]));
            span(b, lit(r, known, i * 8, 8));
        }
        span(r.data.size() > kMostBytes ? " \xE2\x80\xA6\n" : "\n", head);
        if (extended && u.dbc.j1939) put("    " + j1939_text(group) + (r.packets ? ", in " + std::to_string(r.packets) + " frames" : std::string()), 4);
        if (u.show_bits) {
            for (u32 i = 0; i < r.data.size(); ++i) {
                if (i % 8 == 0) std::snprintf(b, sizeof b, "%s    %-3u", i ? "\n" : "", i), span(b, 4);
                span(" ", 4);
                for (u32 k = 8; k-- > 0;) span(static_cast<u8>(r.data[i]) >> k & 1 ? "1" : "0", lit(r, known, i * 8 + k, 1));
            }
            if (!r.data.empty()) span("\n", 4);
            std::string fields;
            for (const CanBits::Field& f : r.bits.unknown(known))
                fields += (fields.empty() ? "" : ", ") + std::to_string(f.start) + "|" + std::to_string(f.length) + " (" + std::to_string(f.changes) + (f.changes == 1 ? " change)" : " changes)");
            if (!fields.empty()) put((m ? "    changes, in no signal: " : "    changes: ") + fields, kUnknown);
        }
        if (!m) continue;
        for (const CanValue& v : can_decode(*m, r.data, u.dbc.j1939)) put("    " + v.name + " = " + v.text, v.none ? 4 : 0);
    }
    if (u.rows.empty()) put(u.running ? "(no frames yet)" : "(no frames)", 4);
    // (one on show filled where it is, its cursor kept; else a tab in front)
    const i64 at = u.tab && !front ? panels_.tab_cursor_line(u.tab) : -1;
    if (at < 0)
        if (Doc* d = panels_.view_open(&u.tab, "CAN bus")) {
            const u32 changes = kInkAdded << kCellInkShift, unknown = (kInkDiagnostic + 1) << kCellInkShift, now = kCellOverlay | kDecoMatch << kCellDecoShift;
            d->style_bits[kChanges] = changes, d->style_bits[kUnknown] = unknown;
            d->style_bits[kChanges + kJustNow] = changes | now, d->style_bits[kUnknown + kJustNow] = unknown | now;
        }
    panels_.view_fill(u.tab, std::move(text), std::move(off), std::move(style), at < 0 ? 0 : at, 0);
}

void CanFeature::open_log() {
    const std::string* root = workspace_.open_folder();
    status_.ask_file("CAN log", root ? *root + "/" : std::string(), [this](const std::string& p) {
        if (p.empty()) return;
        const std::string path = full_path(p);
        read_then(path, 256u << 20, [this, path](bool read, const std::string& text) {
            if (!read) return status_.notify("Cannot read " + path, 1);
            dbc_then([this, path, text] {
                if (ui_->running) return status_.notify("Stop watching the bus first (x in its tab)", 1);
                if (!begin(path.substr(path.rfind('/') + 1))) return;
                ui_->log_path = path;
                feed(text);
                panels_.show_waves(ui_->vcd_path, false, false);
                fill(true);  // (in front of the wave)
                if (!ui_->frames) status_.notify("No CAN frames in " + path + " (candump's, python-can's or an ASC log's)", 1);
            });
        });
    });
}

void CanFeature::bits() {
    if (!ui_ || !ui_->tab) return status_.notify("No CAN frames yet: watch the bus or open a log first", 1);
    ui_->show_bits = !ui_->show_bits;
    fill();
}

void CanFeature::forget() {
    if (!ui_ || !ui_->tab) return status_.notify("No CAN frames yet: watch the bus or open a log first", 1);
    for (auto& [key, r] : ui_->rows) r.bits.forget();
    fill();
}

void CanFeature::j1939() {
    if (!ui_ || !ui_->tab) return status_.notify("No CAN frames yet: watch the bus or open a log first", 1);
    ui_->dbc.j1939 = !ui_->dbc.j1939;
    fill();
}

void CanFeature::replay() {
    if (!status_.hardware_armed("replay a CAN log onto a bus")) return;
    if (!ui_) ui_ = std::make_shared<CanUi>();
    const std::string* root = workspace_.open_folder();
    status_.ask_file("Replay which CAN log", !ui_->log_path.empty() ? ui_->log_path : root ? *root + "/" : std::string(), [this](const std::string& p) {
        if (p.empty()) return;
        auto open = [this, path = full_path(p)] { replay_->open(path, ui_->iface); };
        // (The database of the tab that is open, if it has one: a watch goes on through it.)
        if (ui_->running || !ui_->dbc_name.empty()) return open();
        dbc_then(open);
    });
}

void CanFeature::replay_pause() { replay_->pause(); }
void CanFeature::replay_step() { replay_->step(); }
void CanFeature::replay_stop() { replay_->stop(); }

void CanFeature::sequence() {
    if (!ui_ || ui_->trail.empty()) return status_.notify("No CAN frames yet: watch the bus or open a log first", 1);
    const CanUi& u = *ui_;
    std::vector<std::string> nodes;
    const std::vector<SeqMessage> msgs = can_sequence({u.trail.begin(), u.trail.end()}, u.dbc, &nodes);
    panels_.open_diagram(seq_page("CAN bus: sequence",
                               "CAN bus: " + u.source + " as a sequence diagram",
                               seq_mermaid(nodes, msgs)));
}

void CanFeature::watch() {
    if (ui_ && ui_->running) return status_.notify("Already watching " + ui_->iface + " (x in its tab stops it)");
    std::string typed = ui_ && !ui_->iface.empty() ? ui_->iface : std::string("can0");
    status_.ask("CAN interface (can0, or slcan:/dev/ttyACM0, pcan:PCAN_USBBUS1)", typed, [this](const std::string& iface) {
        if (iface.empty()) return;
        dbc_then([this, iface] { start(iface); });
    });
}

void CanFeature::start(const std::string& iface) {
    CanUi& u = *ui_;
    std::string interface, channel;
    JobSpec spec;
    spec.argv = can_watch_argv(iface);
    if (const std::string who = devices_.devices().in_the_way(can_claim(iface), "can"); !who.empty()) return status_.notify(iface + " is in use: " + who, 1);
    if (!begin(iface)) return;
    u.iface = iface;
    if (!u.jobs) u.jobs = std::make_unique<Jobs>();
    {
        std::lock_guard lock(u.mu);
        u.pending.clear(), u.err.clear(), u.ended = false, u.posted = false, u.code = 0;
    }
    spec.stream_out = spec.stream_err = true;
    std::weak_ptr<CanUi> w = ui_;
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
    panels_.show_waves(u.vcd_path, false, false);
    fill(true);  // (in front of the wave)
    status_.notify("Watching " + iface + (u.dbc_name.empty() ? std::string() : " through " + u.dbc_name) + "\xE2\x80\xA6");
}

void CanFeature::stop() {
    if (!ui_ || !ui_->running) return status_.notify("The CAN bus is not being watched");
    ui_->jobs->stop(ui_->job);
}

// What the watch wrote: whole lines read, the tab and the wave read on.
void CanFeature::done() {
    replay_->done();
    if (!ui_ || !ui_->jobs) return;
    CanUi& u = *ui_;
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
        feed(got);
        panels_.waves_changed(u.vcd_path);
    }
    if (ended) u.running = false;
    fill();
    if (!ended) return;
    for (const auto& gone : std::exchange(u.gone, {})) gone({});
    while (!err.empty() && (err.back() == '\n' || err.back() == '\r')) err.pop_back();
    if (const size_t nl = err.rfind('\n'); nl != std::string::npos) err = err.substr(nl + 1);
    std::string interface, channel;
    const bool py = can_python(u.iface, &interface, &channel);
    if (code == -1 || code == 127) status_.notify(py ? "python3 could not start, or has no python-can (pip install python-can)" : not_installed("candump", "") + " (can-utils)", 1);
    else if (code != 0 && code != 128 + 15 && code != 128 + 2) status_.notify("Watching " + u.iface + " stopped" + (err.empty() ? " (status " + std::to_string(code) + ")" : ": " + err), 1);
    else status_.notify("Stopped watching " + u.iface + ": " + std::to_string(u.frames) + (u.frames == 1 ? " frame" : " frames"));
}

bool CanFeature::busy() const { return replay_->busy() || (ui_ && ui_->reading) || (ui_ && ui_->jobs && (ui_->starting || ui_->posted)); }

// One frame sent ("123#DEADBEEF", "18FEF100#01", "123#R"), on the bus
// watched (else the one typed).
void CanFeature::send() {
    if (!status_.hardware_armed("send on the CAN bus")) return;
    std::string iface = ui_ && !ui_->iface.empty() ? ui_->iface : std::string("can0");
    status_.ask("Send on " + iface + " (ID#DATA, e.g. 123#DEADBEEF; IFACE ID#DATA for another bus)", {}, [this, iface](const std::string& typed) {
        std::string bus = iface, frame = typed;
        if (const size_t sp = typed.rfind(' '); sp != std::string::npos) bus = typed.substr(0, sp), frame = typed.substr(sp + 1);
        if (!status_.hardware_armed("send on the CAN bus")) return;  // (typed by a script's keys)
        const std::vector<std::string> argv = can_send_argv(bus, frame);
        if (argv.empty()) return status_.notify("Not a frame: " + frame + " (ID#DATA, the id and bytes in hex)", 1);
        const std::string* root = workspace_.open_folder();
        tasks_.host_run({}, argv, root ? *root : std::string(), [this, bus, frame](int code, const std::string& out, const std::string& err) {
            if (code == 0) return status_.notify("Sent " + frame + " on " + bus);
            std::string why = err.empty() ? out : err;
            while (!why.empty() && (why.back() == '\n' || why.back() == '\r')) why.pop_back();
            if (const size_t nl = why.rfind('\n'); nl != std::string::npos) why = why.substr(nl + 1);
            status_.notify("Could not send " + frame + " on " + bus + (why.empty() ? " (status " + std::to_string(code) + ")" : ": " + why), 1);
        });
    });
}

bool CanFeature::key(const SDL_KeyboardEvent& k) {
    if (replay_->key(k)) return true;
    if (!ui_ || !ui_->tab || !panels_.tab_in_front(ui_->tab) || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT)) || !panels_.view_keys()) return false;
    void (CanFeature::*act)() = nullptr;
    if (k.key == SDLK_S) act = &CanFeature::send;
    else if (k.key == SDLK_B) act = &CanFeature::bits;
    else if (k.key == SDLK_C) act = &CanFeature::forget;
    else if (k.key == SDLK_J) act = &CanFeature::j1939;
    else if (k.key == SDLK_X && ui_->running) act = &CanFeature::stop;
    else if (k.key == SDLK_R && !ui_->log_path.empty()) act = &CanFeature::replay;
    else return false;
    panels_.key_taken();
    (this->*act)();
    return true;
}

}  // namespace blit

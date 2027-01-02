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
#include <stop_token>

#include "amount.hpp"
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

// Frames counted: a row for each message, and the VCD of them. A log's are
// read and counted on a worker, and go to the tab whole.
struct CanFeature::CanFrames {
    Dbc dbc;
    std::string dbc_name;  // (its file's name; "" for none)
    std::unique_ptr<CanVcd> vcd;
    std::string vcd_path, source;  // (source: the log's name, or the interface watched)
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
    double latest = 0;     // the last frame's time
    std::string log_path;  // (source is a log: the file)
    bool cut = false;      // (its first kLogMost bytes only)
    u64 frames = 0, unread = 0;
    std::deque<CanFrame> trail;  // the last kTrailMost frames (sequence)
    static constexpr size_t kTrailMost = 2000;
    static constexpr u64 kLogMost = 256u << 20;

    bool begin(std::string* why);  // the VCD's header written
    void feed(std::string_view text, const std::stop_token& stop = {});
    void count(CanFrame f, std::string* to);
};

struct CanFeature::CanUi {
    std::shared_ptr<CanFrames> on = std::make_shared<CanFrames>();  // (those of the tab)
    std::string iface;                                             // (the one watched last)
    bool show_bits = false;
    u64 tab = 0;
    u64 finding = 0;           // (what is read, a log or a database: the newest one's number)
    size_t reading = 0;        // (how many are under way)
    std::stop_source counting;  // (a log's)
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

std::string period_text(double s) { return s > 0 ? time_text(s * 1e9) : ""; }

}  // namespace

namespace {
DeviceClaim can_claim(const std::string& iface) {
    DeviceClaim c = can_bus_claim(iface);
    c.what = "watching the CAN bus " + iface;
    c.busy = "its frames are being watched";
    return c;
}
}  // namespace

CanFeature::CanFeature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, DeviceAccess& devices, PythonAccess& python)
    : panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), devices_(devices), python_(python), replay_(std::make_unique<CanReplay>(panels, tasks, status, devices, python, workspace, [this](const CanFrame& f) { return say(f); })) {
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

// The project's DBC or KCD file: the one there is, else the one picked
// (none: the frames shown raw), its name the one to show, to fn. Of a KCD file of several buses,
// the one picked. A folder on another machine is looked through, and its
// file read, on a worker: each folder of it is a wait for the network.
void CanFeature::dbc_then(std::function<void(CanNetwork)> fn) {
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

// A file read on a worker, then fn (unless another has been asked for
// since): null when it cannot be read.
void CanFeature::read_then(const std::string& path, u64 most, std::function<void(std::shared_ptr<std::string> text)> fn) {
    if (!ui_) ui_ = std::make_shared<CanUi>();
    const std::string note = "Reading " + path.substr(path.rfind('/') + 1) + "\u2026";
    status_.notify(note);
    ++ui_->reading;
    tasks_.job([this, path, most, note, fn = std::move(fn), n = ++ui_->finding](std::stop_token) -> std::function<void()> {
        auto text = std::make_shared<std::string>();
        if (!fs_read(path, text.get(), most)) text.reset();
        return [this, fn, note, n, text] {
            --ui_->reading;
            status_.unnotify(note);
            if (n == ui_->finding) fn(text);
        };
    });
}

void CanFeature::dbc_use(const std::string& root, std::vector<std::string> found, std::function<void(CanNetwork)> fn) {
    auto named = [](const std::string& name, CanNetwork network) {
        network.name = name + (network.name.empty() ? std::string() : ": " + network.name);
        return network;
    };
    auto take = [this, fn, named](const std::string& path, const std::string* text) {
        if (!text) {
            status_.notify("Cannot read " + path, 1);
            return fn({});
        }
        const std::string name = path.substr(path.rfind('/') + 1);
        std::vector<std::string> errors;
        auto networks = std::make_shared<std::vector<CanNetwork>>(can_networks(*text, &errors));
        if (!errors.empty())
            status_.notify(name + ": " + std::to_string(errors.size()) + (errors.size() == 1 ? " part" : " parts") + " not read (" + errors.front() + ")", 1);
        if (networks->empty()) return fn({});
        if (networks->size() == 1) return fn(named(name, std::move(networks->front())));
        std::vector<std::string> buses;
        for (const CanNetwork& n : *networks) buses.push_back(n.name + ": " + std::to_string(n.dbc.messages.size()) + (n.dbc.messages.size() == 1 ? " message" : " messages"));
        status_.choose("Which bus of " + name, buses, [networks, name, named, fn](int i) {
            if (i >= 0 && static_cast<size_t>(i) < networks->size()) fn(named(name, std::move((*networks)[static_cast<size_t>(i)])));
        });
    };
    auto use = [this, fn, take](const std::string& path) {
        if (path.empty()) return fn({});
        read_then(path, 4u << 20, [take, path](const std::shared_ptr<std::string>& text) { take(path, text.get()); });
    };
    if (found.size() <= 1) return use(found.empty() ? std::string() : found.front());
    std::vector<std::string> items;
    for (const std::string& f : found) items.push_back(f.substr(root.size() + 1));
    status_.choose("CAN database", items, [found, use](int i) {
        if (i >= 0 && static_cast<size_t>(i) < found.size()) use(found[static_cast<size_t>(i)]);
    });
}

// Frames of nothing yet, of `source`, through that database.
std::shared_ptr<CanFeature::CanFrames> CanFeature::fresh(const std::string& source, CanNetwork network) {
    auto f = std::make_shared<CanFrames>();
    f->dbc = std::move(network.dbc), f->dbc_name = std::move(network.name), f->source = source;
    f->vcd = std::make_unique<CanVcd>(f->dbc);
    static u32 made = 0;
    if (!cache_dir().empty()) f->vcd_path = cache_dir() + "/numbers/can-" + std::to_string(::getpid()) + "-" + std::to_string(++made) + ".vcd";
    return f;
}

bool CanFeature::CanFrames::begin(std::string* why) {
    if (vcd_path.empty() || !fs_mkdirs(vcd_path.substr(0, vcd_path.rfind('/')), why)) {
        *why = "Nowhere to keep the bus's VCD" + (why->empty() ? std::string() : ": " + *why);
        return false;
    }
    if (fs_write(vcd_path, vcd->header(), why)) return true;
    *why = "Cannot write " + vcd_path + ": " + *why;
    return false;
}

// A frame of the bus, or a message joined from several: its row, its bits,
// the wave and the diagram.
void CanFeature::CanFrames::count(CanFrame f, std::string* to) {
    Row& r = rows[{f.packets ? kJoined : f.extended ? kExtended : kStandard, f.id}];
    if (r.count) r.period = (f.time - r.first) / static_cast<double>(r.count);
    else r.first = f.time;
    ++r.count, r.last = f.time, r.data = f.data, r.packets = f.packets;
    r.bits.frame(f.time, f.data);
    *to += vcd->frame(f);
    if (trail.size() >= kTrailMost) trail.pop_front();
    trail.push_back(std::move(f));
}

std::string CanFeature::say(const CanFrame& f) const {
    const DbcMessage* m = ui_ ? ui_->on->dbc.find(f.id, f.extended) : nullptr;
    if (!m || f.remote) return m ? m->name : std::string();
    std::string out = m->name;
    const char* sep = " ";
    for (const CanValue& v : can_decode(*m, f.data, ui_->on->dbc.j1939)) out += std::exchange(sep, ", ") + v.name + "=" + v.text;
    return out;
}

// Lines of frames: the rows and the VCD (it a part at a time).
void CanFeature::CanFrames::feed(std::string_view text, const std::stop_token& stop) {
    std::string wave;
    auto write = [&] {
        if (wave.empty() || vcd_path.empty()) return;
        if (FILE* fp = std::fopen(vcd_path.c_str(), "ab")) {
            std::fwrite(wave.data(), 1, wave.size(), fp);
            std::fclose(fp);
        }
        wave.clear();
    };
    double last_time = -1;
    for (size_t at = 0; at < text.size() && !stop.stop_requested();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        CanFrame f;
        const std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        if (!can_frame_read(line, &f) || f.remote) {
            if (!line.empty() && !f.remote) ++unread;
            continue;
        }
        if (f.time < last_time) f.time = last_time;  // (a VCD's times only go on)
        latest = last_time = f.time;
        ++frames;
        CanFrame whole;
        const bool joined = join.feed(f, &whole);
        count(std::move(f), &wave);
        if (joined) {
            dbc.j1939 = true;  // (nothing else sends messages so)
            count(std::move(whole), &wave);
        }
        if (wave.size() > 1u << 20) write();
    }
    write();
}

// The tab's text, where it is open; `front`: in front, opened again if it
// was closed.
void CanFeature::fill(bool front) {
    CanUi& ui = *ui_;
    if (!front && !panels_.tab_open(ui.tab)) return;  // (closed: a watch goes on without it)
    const CanFrames& u = *ui_->on;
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
    auto lit = [&](const CanFrames::Row& r, const std::vector<bool>& known, u32 bit, u32 n) {
        u8 st = kStill;
        for (u32 b = bit; b < bit + n; ++b) {
            if (!r.bits.changes(b)) continue;
            const bool now = st >= kChanges + kJustNow || r.bits.changed_since(b, u.latest - kLately);
            const bool unknown = st == kUnknown || st == kUnknown + kJustNow || b >= known.size() || !known[b];
            st = static_cast<u8>((unknown ? kUnknown : kChanges) + (now ? kJustNow : 0));
        }
        return st;
    };
    put("CAN: " + u.source + (ui.running ? " (watching)" : "") + "  \xC2\xB7 " + (u.dbc_name.empty() ? std::string("no DBC") : u.dbc_name) + (u.dbc.j1939 ? "  \xC2\xB7 J1939" : "") + "  \xC2\xB7 " +
            std::to_string(u.frames) + (u.frames == 1 ? " frame, " : " frames, ") + std::to_string(u.rows.size()) + (u.rows.size() == 1 ? " id" : " ids") +
            (u.unread ? ", " + std::to_string(u.unread) + " lines not frames" : std::string()) + (u.cut ? ", of its first " + std::to_string(CanFrames::kLogMost >> 20) + " MB" : std::string()) +
            (u.join.cut() ? ", " + std::to_string(u.join.cut()) + (u.join.cut() == 1 ? " J1939 message" : " J1939 messages") + " cut short" : std::string()),
        3);
    put(std::string(ui.show_bits ? "b no bits" : "b bits") + ", c forget changes, j J1939 " + (u.dbc.j1939 ? "off" : "on") + ", s send" + (ui.running ? ", x stop" : u.log_path.empty() ? "" : ", r replay"), 4);
    for (const auto& [key, r] : u.rows) {
        const bool extended = key.first != CanFrames::kStandard;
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
        if (ui.show_bits) {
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
    if (u.rows.empty()) put(ui.running ? "(no frames yet)" : "(no frames)", 4);
    // (one on show filled where it is, its cursor kept; else a tab in front)
    const i64 at = !front ? panels_.tab_cursor_line(ui.tab) : -1;
    if (at < 0)
        if (Doc* d = panels_.view_open(&ui.tab, "CAN bus")) {
            const u32 changes = kInkAdded << kCellInkShift, unknown = (kInkDiagnostic + 1) << kCellInkShift, now = kCellOverlay | kDecoMatch << kCellDecoShift;
            d->style_bits[kChanges] = changes, d->style_bits[kUnknown] = unknown;
            d->style_bits[kChanges + kJustNow] = changes | now, d->style_bits[kUnknown + kJustNow] = unknown | now;
        }
    panels_.view_fill(ui.tab, std::move(text), std::move(off), std::move(style), at < 0 ? 0 : at, 0);
}

bool CanFeature::watched() {
    if (!ui_ || !ui_->running) return false;
    status_.notify("Stop watching the bus first (x in its tab)", 1);
    return true;
}

// Read and counted on a worker: a log can have millions of frames. What is
// on show stays until then.
void CanFeature::open_log() {
    if (watched()) return;
    const std::string* root = workspace_.open_folder();
    status_.ask_file("CAN log", root ? *root + "/" : std::string(), [this](const std::string& p) {
        if (p.empty() || watched()) return;
        const std::string path = full_path(p);
        read_then(path, CanFrames::kLogMost + 1, [this, path](const std::shared_ptr<std::string>& text) {
            if (!text) return status_.notify("Cannot read " + path, 1);
            dbc_then([this, path, text](CanNetwork network) {
                if (watched()) return;
                count_log(path, text, std::move(network));
            });
        });
    });
}

void CanFeature::count_log(const std::string& path, const std::shared_ptr<std::string>& text, CanNetwork network) {
    const std::shared_ptr<CanFrames> frames = fresh(path.substr(path.rfind('/') + 1), std::move(network));
    frames->log_path = path;
    const std::string note = "Reading the frames of " + frames->source + "\u2026";
    status_.notify(note);
    ++ui_->reading;
    ui_->counting.request_stop();  // (another log's)
    ui_->counting = tasks_.job([this, frames, text, note, n = ++ui_->finding](std::stop_token stop) -> std::function<void()> {
        auto why = std::make_shared<std::string>();
        const bool begun = frames->begin(why.get());
        if (text->size() > CanFrames::kLogMost) frames->cut = true, text->resize(text->rfind('\n', CanFrames::kLogMost - 1) + 1);
        if (begun) frames->feed(*text, stop);
        return [this, frames, note, n, begun, why] {
            --ui_->reading;
            status_.unnotify(note);
            if (n != ui_->finding || !begun) {  // (another asked for, or the bus watched, since)
                ::unlink(frames->vcd_path.c_str());
                if (!begun) status_.notify(*why, 1);
                return;
            }
            ui_->on = frames;
            panels_.show_waves(frames->vcd_path, false, false);
            fill(true);  // (in front of the wave)
            const std::string& file = frames->log_path;
            if (!frames->frames) status_.notify("No CAN frames in " + file + " (candump's, python-can's or an ASC log's)", 1);
            else if (frames->cut) status_.notify(file + " is over " + std::to_string(CanFrames::kLogMost >> 20) + " MB: only the frames of its first part are shown", 1);
        };
    });
}

// The tab, for a command about its frames: shown again where it was closed.
bool CanFeature::shown() {
    if (!ui_ || !ui_->tab) return status_.notify("No CAN frames yet: watch the bus or open a log first", 1), false;
    return true;
}

void CanFeature::bits() {
    if (!shown()) return;
    ui_->show_bits = !ui_->show_bits;
    fill(!panels_.tab_open(ui_->tab));
}

void CanFeature::forget() {
    if (!shown()) return;
    for (auto& [key, r] : ui_->on->rows) r.bits.forget();
    fill(!panels_.tab_open(ui_->tab));
}

void CanFeature::j1939() {
    if (!shown()) return;
    ui_->on->dbc.j1939 = !ui_->on->dbc.j1939;
    fill(!panels_.tab_open(ui_->tab));
}

void CanFeature::replay() {
    if (!status_.hardware_armed("replay a CAN log onto a bus")) return;
    if (!ui_) ui_ = std::make_shared<CanUi>();
    const std::string* root = workspace_.open_folder();
    status_.ask_file("Replay which CAN log", !ui_->on->log_path.empty() ? ui_->on->log_path : root ? *root + "/" : std::string(), [this](const std::string& p) {
        if (p.empty()) return;
        auto open = [this, path = full_path(p)] { replay_->open(path, ui_->iface); };
        // (The database of the tab that is open, if it has one: a watch goes on through it.)
        if (ui_->running || !ui_->on->dbc_name.empty()) return open();
        dbc_then([this, open](CanNetwork network) {
            ui_->on->dbc = std::move(network.dbc), ui_->on->dbc_name = std::move(network.name);
            open();
        });
    });
}

void CanFeature::replay_pause() { replay_->pause(); }
void CanFeature::replay_step() { replay_->step(); }
void CanFeature::replay_stop() { replay_->stop(); }

void CanFeature::sequence() {
    if (!ui_ || ui_->on->trail.empty()) return status_.notify("No CAN frames yet: watch the bus or open a log first", 1);
    const CanFrames& u = *ui_->on;
    std::vector<std::string> nodes;
    const std::vector<SeqMessage> msgs = can_sequence({u.trail.begin(), u.trail.end()}, u.dbc, &nodes);
    panels_.open_diagram(seq_page("CAN bus: sequence",
                               "CAN bus: " + u.source + " as a sequence diagram",
                               seq_mermaid(nodes, msgs)));
}

void CanFeature::watch() {
    if (ui_ && ui_->running) {
        fill(true);  // (closed, or behind others)
        return status_.notify("Already watching " + ui_->iface + " (x in its tab stops it)");
    }
    std::string typed = ui_ && !ui_->iface.empty() ? ui_->iface : std::string("can0");
    status_.ask("CAN interface (can0, or slcan:/dev/ttyACM0, pcan:PCAN_USBBUS1)", typed, [this](const std::string& iface) {
        if (iface.empty()) return;
        dbc_then([this, iface](CanNetwork network) {
            with_python(iface, [this, iface, network = std::move(network)] { start(iface, network); });
        });
    });
}

// `then` once the project's Python is known, for a bus that python-can speaks to.
void CanFeature::with_python(const std::string& bus, std::function<void()> then) {
    if (std::string interface, channel; !can_python(bus, &interface, &channel)) return then();
    const std::string* const root = workspace_.open_folder();
    python_.python_exe_when(root ? *root : std::string(), [this, then = std::move(then)](const std::string& exe) {
        exe_ = exe;
        then();
    });
}

std::string CanFeature::no_python_can() const { return python_not_installed("python-can", exe_.empty() ? "python3" : exe_, ""); }

void CanFeature::start(const std::string& iface, CanNetwork network) {
    CanUi& u = *ui_;
    if (u.running) return;
    std::string interface, channel;
    JobSpec spec;
    spec.argv = can_watch_argv(iface);
    if (can_python(iface, &interface, &channel)) spec.argv = python_argv(std::move(spec.argv), exe_, "can");
    if (const std::string who = devices_.devices().in_the_way(can_claim(iface), "can"); !who.empty()) return status_.notify(iface + " is in use: " + who, 1);
    const std::shared_ptr<CanFrames> frames = fresh(iface, std::move(network));
    if (std::string why; !frames->begin(&why)) return status_.notify(why, 1);
    ++u.finding, u.counting.request_stop();  // (a log being read: not over the watch)
    u.on = frames;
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
    panels_.show_waves(frames->vcd_path, false, false);
    fill(true);  // (in front of the wave)
    running_jobs().begin({.name = "Watching the CAN bus " + iface, .kind = "recording", .note = "Watching " + iface + (frames->dbc_name.empty() ? std::string() : " through " + frames->dbc_name) + "\xE2\x80\xA6", .key = "can watch", .live = [w] {
        const std::shared_ptr<CanUi> ui = w.lock();
        return ui && ui->running;
    }, .stop = [this] { stop(); }});
    status_.notify("Watching " + iface + (frames->dbc_name.empty() ? std::string() : " through " + frames->dbc_name) + "\xE2\x80\xA6");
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
        u.on->feed(got);
        panels_.waves_changed(u.on->vcd_path);
    }
    if (ended) u.running = false;
    fill();
    if (!ended) return;
    for (const auto& gone : std::exchange(u.gone, {})) gone({});
    while (!err.empty() && (err.back() == '\n' || err.back() == '\r')) err.pop_back();
    const bool no_can = python_lacks(err, "can");
    if (const size_t nl = err.rfind('\n'); nl != std::string::npos) err = err.substr(nl + 1);
    std::string interface, channel;
    const bool py = can_python(u.iface, &interface, &channel);
    if (code == -1 || code == 127) status_.notify(py ? not_installed("python3", "") : not_installed("candump", "") + " (can-utils)", 1);
    else if (code != 0 && no_can) status_.notify("Watching " + u.iface + ": " + no_python_can(), 1);
    else if (code != 0 && code != 128 + 15 && code != 128 + 2) status_.notify("Watching " + u.iface + " stopped" + (err.empty() ? " (status " + std::to_string(code) + ")" : ": " + err), 1);
    else status_.notify("Stopped watching " + u.iface + ": " + std::to_string(u.on->frames) + (u.on->frames == 1 ? " frame" : " frames"));
}

bool CanFeature::busy() const { return replay_->busy() || (ui_ && ui_->reading) || (ui_ && ui_->jobs && (ui_->starting || ui_->posted)); }

// One frame sent ("123#DEADBEEF", "18FEF100#01", "123#R"), on the bus
// watched (else the one typed).
void CanFeature::send() {
    if (!status_.hardware_armed("send on the CAN bus")) return;
    std::string iface = ui_ && !ui_->iface.empty() ? ui_->iface : std::string("can0");
    status_.ask("Send on " + iface + " (ID#DATA, e.g. 123#DEADBEEF; IFACE ID#DATA for another bus)", {}, [this, iface](const std::string& typed) -> std::string {
        std::string bus = iface, frame = typed;
        if (const size_t sp = typed.rfind(' '); sp != std::string::npos) bus = typed.substr(0, sp), frame = typed.substr(sp + 1);
        if (!status_.hardware_armed("send on the CAN bus")) return {};  // (typed by a script's keys)
        const std::vector<std::string> argv = can_send_argv(bus, frame);
        if (argv.empty()) return "Not a frame: " + frame + " (ID#DATA, the id and bytes in hex)";
        with_python(bus, [this, bus, frame, argv] { send(bus, frame, argv); });
        return {};
    });
}

void CanFeature::send(const std::string& bus, const std::string& frame, std::vector<std::string> argv) {
    std::string interface, channel;
    const bool py = can_python(bus, &interface, &channel);
    if (py) argv = python_argv(std::move(argv), exe_, "can");
    const std::string* const root = workspace_.open_folder();
    tasks_.host_run({}, std::move(argv), root ? *root : std::string(), [this, bus, frame, py](int code, const std::string& out, const std::string& err) {
        if (code == 0) return status_.notify("Sent " + frame + " on " + bus);
        std::string why = err.empty() ? out : err;
        while (!why.empty() && (why.back() == '\n' || why.back() == '\r')) why.pop_back();
        if (py && python_lacks(why, "can")) why = no_python_can();
        else if (code == -1 || code == 127) why = not_installed(py ? "python3" : "cansend", "") + (py ? "" : " (can-utils)");
        else if (const size_t nl = why.rfind('\n'); nl != std::string::npos) why = why.substr(nl + 1);
        status_.notify("Could not send " + frame + " on " + bus + (why.empty() ? " (status " + std::to_string(code) + ")" : ": " + why), 1);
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
    else if (k.key == SDLK_R && !ui_->on->log_path.empty()) act = &CanFeature::replay;
    else return false;
    panels_.key_taken();
    (this->*act)();
    return true;
}

}  // namespace blit

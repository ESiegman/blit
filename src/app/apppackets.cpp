// Packets by their fields (apppackets.hpp). The tab has each packet of
// .blit/packets.json with its fields, their values and the bytes they make,
// then the sequences, then what was sent and what came: Enter on a field
// changes its value, s sends the packet there, Enter or r on a sequence runs
// it, x stops one, d lets go of the devices, e opens the file.
//
// One packet sent is a sequence of one step (packetrun.hpp), so there is one
// way out. The devices are HwLinks (hwlink.hpp), each had from the desk
// (devicedesk.hpp) and kept while the tab is open, or until something else
// needs it; how each kind is spoken to is packetlink.hpp's. A script's
// packets go by the scripts' gate, asked right before each write.
#include "apppackets.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <atomic>
#include <deque>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

#include "amount.hpp"
#include "build.hpp"
#include "config.hpp"
#include "fsio.hpp"
#include "hwgate.hpp"
#include "hwlink.hpp"
#include "mainqueue.hpp"
#include "missing.hpp"
#include "packet.hpp"
#include "packetlink.hpp"
#include "packetrun.hpp"
#include "strutil.hpp"
#include "threadstart.hpp"
#include "trust.hpp"
#include "vfs.hpp"
#include "wake.hpp"

namespace blit {

namespace {

constexpr const char* kFile = ".blit/packets.json";
constexpr size_t kLogMost = 300;
constexpr u64 kSecond = 1'000'000'000;
constexpr u64 kLookEvery = kSecond / 2;    // the file, looked at for changes
constexpr u64 kQuiet = kSecond / 20;       // a serial port quiet for this long has ended what it said
constexpr const char* kNotArmed = "hardware is not armed for scripts";

i64 mtime_of(const std::string& path) {
    struct stat st{};
    return ::stat(path.c_str(), &st) ? -1 : mtime_ns(st) + static_cast<i64>(st.st_size);
}

std::string pad(std::string s, size_t n) {
    if (s.size() < n) s.resize(n, ' ');
    return s + "  ";
}

std::string clock_now() {
    timespec t{};
    ::clock_gettime(CLOCK_REALTIME, &t);
    tm l{};
    ::localtime_r(&t.tv_sec, &l);
    char b[32];
    std::snprintf(b, sizeof b, "%02d:%02d:%02d.%03ld", l.tm_hour, l.tm_min, l.tm_sec, t.tv_nsec / 1'000'000);
    return b;
}

std::string step_words(const PacketStep& s) {
    std::string out;
    if (!s.send.empty()) {
        out = "send " + s.send;
        for (const auto& [f, v] : s.with) out += (out.ends_with(s.send) ? " with " : ", ") + f + " = " + v;
    }
    if (!s.expect.empty()) {
        out += (out.empty() ? "expect " : ", expect ") + s.expect;
        for (size_t i = 0; i < s.where.size(); ++i) {
            out += (i ? ", " : " where ") + s.where[i].first + " = ";
            for (size_t k = 0; k < s.where[i].second.size(); ++k) out += (k ? " or " : "") + s.where[i].second[k];
        }
        out += " within " + std::to_string(s.timeout_ms) + " ms";
        if (s.retries) out += ", tried again " + std::to_string(s.retries) + (s.retries == 1 ? " time" : " times");
        for (const auto& [as, f] : s.keep) out += ", " + f + " kept as $" + as;
    }
    if (s.wait_ms) out += (out.empty() ? "wait " : ", then wait ") + std::to_string(s.wait_ms) + " ms";
    return out;
}

}  // namespace

struct PacketsFeature::Row {
    enum Kind : u8 { kNone, kPacket, kField, kSequence } kind = kNone;
    std::string name, field;
    bool operator==(const Row&) const = default;
};

struct PacketsFeature::Ui {
    std::string file;
    i64 stamp = -1;
    u64 looked = 0;
    PacketBook book;
    std::vector<std::string> errors;
    std::string python;      // the project's, for the links a Python package speaks to ("": the PATH's python3)
    bool finding = false;    // it is being looked for
    std::map<std::string, PacketValues> values;  // a packet's fields as changed here
    u64 tab = 0;
    std::vector<Row> rows;  // (by the tab's lines)
    std::string text;       // as last filled

    struct Open {
        std::shared_ptr<HwLink> link;  // (null: a program run for each packet)
        PacketWay way;
        PacketLink is;
        std::string text;    // what it said that is not a whole line yet
        u64 open_at = 0, came_at = 0;
        bool ready = false, lent = false, in_run = false;
        std::deque<u32> asked;   // (the numbers of the sends it has not said it did)
        std::string quiet;       // (serial: what came, until the port is quiet; in_run: some of it during a sequence)
        std::optional<PacketFrame> echo;
        std::string why;         // closed for good
    };
    std::map<std::string, Open> open;
    std::unique_ptr<PacketRun> run;
    bool one = false, begun = false;
    u32 runs = 0;  // (which one it is: what a program run for an earlier one says is not this one's)
    std::shared_ptr<const HwGate> gate;
    struct Line {
        char way;  // '>' sent, '<' came, '!' wrong, '=' how a sequence went
        std::string at, text;
    };
    std::deque<Line> log;
    std::atomic<bool> ticking{false};
    std::jthread ticker;  // last: joined first
};

PacketsFeature::PacketsFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DeviceAccess& devices, PythonAccess& python)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), devices_(devices), python_(python) {
    const auto of = [this](const DeviceClaim& c) -> Ui::Open* {
        if (ui_)
            for (auto& [name, o] : ui_->open)
                if (o.way.claim.key == c.key) return &o;
        return nullptr;
    };
    devices_.devices().holder({
        .name = "packets",
        .claims =
            [this] {
                std::vector<DeviceClaim> out;
                if (!ui_) return out;
                for (const auto& [name, o] : ui_->open)
                    if (o.link && o.link->held()) {
                        out.push_back(o.way.claim);
                        if (ui_->run && !ui_->one) out.back().busy = "a sequence of packets is being run";
                    }
                return out;
            },
        .let_go =
            [this, of](const DeviceClaim& c, std::function<void(std::string)> gone) {
                Ui::Open* const o = of(c);
                if (!o || !o->link) return gone({});
                o->lent = true, o->ready = false;
                o->link->let_go([main = tasks_.main_queue().handle(), gone = std::move(gone)] { main.post([gone] { gone({}); }); });
            },
        .take_back =
            [of](const DeviceClaim& c, const DeviceLeft&) {
                Ui::Open* const o = of(c);
                if (!o || !o->link) return;
                o->lent = false, o->open_at = 0;
                o->link->open();
            },
    });
}

PacketsFeature::~PacketsFeature() {
    if (ui_)
        for (auto& [name, o] : ui_->open)
            if (o.link) o.link->close();
}

bool PacketsFeature::busy() const { return ui_ && (ui_->run || ui_->finding); }

// ---------------------------------------------------------------- the file

std::string PacketsFeature::path() const {
    const std::string root = workspace_.build_root();
    return root.empty() ? std::string() : root + "/" + kFile;
}

bool PacketsFeature::load() {
    const std::string file = path();
    if (file.empty()) return status_.notify(std::string("No folder is open: a project's packets are in its ") + kFile, 1), false;
    if (!ui_) ui_ = std::make_shared<Ui>();
    Ui& u = *ui_;
    const i64 stamp = mtime_of(file);
    if (file == u.file && stamp == u.stamp && stamp >= 0) return true;
    std::string text;
    if (stamp < 0 || !fs_read(file, &text, 4u << 20)) return offer(), false;
    if (file != u.file) u.values.clear();
    u.file = file, u.stamp = stamp;
    u.errors.clear();
    u.book = packet_book_read(text, &u.errors);
    // (A link written otherwise now is another device: opened anew.)
    if (!u.run)
        for (auto it = u.open.begin(); it != u.open.end();) {
            const PacketLink* const l = u.book.link(it->first);
            const PacketLink& o = it->second.is;
            if (l && l->kind == o.kind && l->at == o.at && l->command == o.command && l->framing == o.framing && l->hz == o.hz && l->mode == o.mode && l->cs == o.cs) {
                ++it;
                continue;
            }
            if (it->second.link) it->second.link->close();
            it = u.open.erase(it);
        }
    return true;
}

void PacketsFeature::offer() {
    status_.choose(std::string("No ") + kFile + " here yet: it says the project's links, packets and sequences", {"Write one to begin with"}, [this](int i) {
        const std::string file = path();
        if (i != 0 || file.empty()) return;
        std::string why;
        if (!fs_mkdirs(file.substr(0, file.rfind('/')), &why) || !fs_write(file, packet_book_example(), &why)) return status_.notify("Cannot write " + file + ": " + why, 1);
        (void)docs_.open_file(file, true);
        status_.notify("Say your packets here, then Build and send packets");
    });
}

void PacketsFeature::show() {
    if (!load()) return;
    panels_.view_open(&ui_->tab, "Packets");
    fill();
}

void PacketsFeature::send_pick() {
    if (!status_.hardware_armed("send a packet") || !load()) return;
    if (ui_->book.packets.empty()) return show();
    std::vector<std::string> items, names;
    for (const PacketSpec& p : ui_->book.packets) {
        if (p.link.empty()) continue;  // (only read, in captures)
        std::string bytes, why;
        if (!packet_build(p, ui_->values[p.name], {}, &bytes, &why)) bytes.clear();
        items.push_back(p.name + "  \xC2\xB7 " + p.link + "  " + (why.empty() ? packet_hex(bytes) : why)), names.push_back(p.name);
    }
    if (items.empty()) return show();
    status_.choose("Send a packet", items, [this, names](int i) {
        if (i >= 0 && static_cast<size_t>(i) < names.size()) send(names[static_cast<size_t>(i)]);
    });
}

void PacketsFeature::sequence_pick() {
    if (!status_.hardware_armed("run a packet sequence") || !load()) return;
    if (ui_->book.sequences.empty()) {
        show();
        return status_.notify(std::string("No sequences in ") + kFile + (ui_->errors.empty() ? "" : ": " + ui_->errors.front()), 1);
    }
    std::vector<std::string> items, names;
    for (const PacketSequence& s : ui_->book.sequences)
        items.push_back(s.name + "  \xC2\xB7 " + std::to_string(s.steps.size()) + (s.steps.size() == 1 ? " step" : " steps") + (s.times > 1 ? ", " + std::to_string(s.times) + " times" : "")), names.push_back(s.name);
    status_.choose("Run a packet sequence", items, [this, names](int i) {
        if (i < 0 || static_cast<size_t>(i) >= names.size() || !load()) return;
        if (const PacketSequence* const s = ui_->book.sequence(names[static_cast<size_t>(i)])) run(*s, false);
    });
}

// ---------------------------------------------------------------- sending

void PacketsFeature::send(const std::string& packet) {
    const PacketSpec* const p = load() ? ui_->book.packet(packet) : nullptr;
    if (!p) return;
    if (p->link.empty()) return status_.notify(packet + " has no \"link\" to send it by: it is only read, in packet captures", 1);
    PacketSequence s;
    s.name = packet;
    s.steps.emplace_back();
    s.steps.front().send = packet;
    s.steps.front().with = ui_->values[packet];
    run(std::move(s), true);
}

void PacketsFeature::run(PacketSequence s, bool one) {
    if (!status_.hardware_armed(one ? "send the packet " + s.name : "run the packet sequence " + s.name) || ui_->finding) return;
    // (The gate of who asked: a script's, or the user's own.)
    const std::shared_ptr<const HwGate> gate = status_.hardware_gate_here();
    if (std::ranges::none_of(ui_->book.links, [](const PacketLink& l) { return packet_uses_python(l); })) return begin(std::move(s), one, gate);
    ui_->finding = true;
    python_.python_exe_when(workspace_.build_root(), [this, s = std::move(s), one, gate](const std::string& exe) {
        ui_->python = exe, ui_->finding = false;
        begin(s, one, gate);
    });
}

void PacketsFeature::begin(PacketSequence s, bool one, std::shared_ptr<const HwGate> gate) {
    Ui& u = *ui_;
    if (u.run) return status_.notify(u.run->sequence().name + " is still under way (x stops it)", 1);
    u.gate = std::move(gate);
    u.one = one, u.begun = false;
    ++u.runs;
    if (!panels_.tab_open(u.tab) || !one) panels_.view_open(&u.tab, "Packets");
    u.run = std::make_unique<PacketRun>(u.book, std::move(s));
    if (!one) say('=', u.run->sequence().name);
    running_jobs().begin({.name = "Packets: " + u.run->sequence().name, .kind = "sequence", .key = "packets", .progress = [this] {
        const PacketRun* const r = ui_ ? ui_->run.get() : nullptr;
        if (!r || r->sequence().steps.size() < 2) return std::string();
        return "step " + std::to_string(std::min(r->step() + 1, r->sequence().steps.size())) + " of " + std::to_string(r->sequence().steps.size()) + (r->sequence().times > 1 ? ", round " + std::to_string(r->round()) : "");
    }, .live = [this] { return busy(); }, .stop = [this] { stop(); }, .waits = {"packets"}, .quiet = one});
    for (const std::string& l : u.run->links())
        if (!open_link(l)) {
            u.run.reset();
            return fill();
        }
    pump();
}

bool PacketsFeature::open_link(const std::string& name) {
    Ui& u = *ui_;
    const PacketLink l = *u.book.link(name);
    // (One a script opened writes by the scripts' gate: the user's own is another.)
    if (const auto it = u.open.find(name); it != u.open.end()) {
        if (it->second.why.empty() && it->second.way.link.gate == u.gate) return true;
        if (it->second.link) it->second.link->close();
        u.open.erase(it);
    }
    const auto no = [&](const std::string& why) {
        say('!', name + ": " + why);
        status_.notify(name + ": " + why, 1);
        return false;
    };
    if (!l.command.empty() && folder_held_back(workspace_.build_root())) return no("its command is run only in a folder you trust (Trust this folder)");
    SerialPortId port;
    SerialConfig cfg;
    cfg.baud = workspace_.config().serial_baud;
    if (l.kind == PacketLink::kSerial) {
        if (l.at == "board") {
            const BuildTask* const c = build_.board_config();
            if (!c || (c->board.port.empty() && c->board.probe.empty())) return no("the run configuration's board says no serial port (serial.port in .blit/run.json)");
            port.path = c->board.port;
            if (port.path.empty()) port.serial = c->board.probe;
            if (c->board.baud > 0) cfg.baud = static_cast<u32>(c->board.baud);
        } else {
            port.path = l.at;
        }
        if (!l.framing.empty() && !serial_parse(l.framing, &cfg)) return no("not a serial port's speed: " + l.framing);
    }
    Ui::Open o;
    o.is = l;
    std::string why;
    if (!packet_way(l, port, cfg, &o.way, &why)) return no(why);
    if (!o.way.module.empty()) o.way.link.argv = python_argv(std::move(o.way.link.argv), u.python, o.way.module);
    static u64 keys = 0;
    o.way.claim.holder = "packets", o.way.claim.key = ++keys;
    o.way.link.gate = u.gate;
    o.way.link.notify = [] { post_wake(Wake::kPackets); };
    if (o.way.holds) {
        o.link = std::make_shared<HwLink>(o.way.link);
    } else {
        o.ready = true;
    }
    const DeviceClaim claim = o.way.claim;
    const std::shared_ptr<HwLink> link = o.link;
    u.open[name] = std::move(o);
    if (!link) return true;
    devices_.devices().take(claim, [link](const std::string& refused) {
        if (refused.empty()) link->open();
        else link->close(refused);
    });
    return true;
}

void PacketsFeature::close_links() {
    if (!ui_) return;
    devices_.devices().forget("packets");
    for (auto& [name, o] : ui_->open)
        if (o.link) o.link->close();
    ui_->open.clear();
}

void PacketsFeature::stop() {
    if (!ui_ || !ui_->run) return status_.notify("No packets are being sent");
    ui_->run->stop("stopped", now_ns());
    pump();
}

void PacketsFeature::say(char way, const std::string& text) {
    ui_->log.push_back({way, clock_now(), text});
    if (ui_->log.size() > kLogMost) ui_->log.pop_front();
}

void PacketsFeature::done() {
    if (ui_) pump();
}

void PacketsFeature::sync() {
    if (!ui_ || !ui_->tab) return;
    if (!panels_.tab_open(ui_->tab)) {
        ui_->run.reset();
        close_links();
        ui_->tab = 0;
        return;
    }
    if (!panels_.tab_in_front(ui_->tab) || now_ns() - ui_->looked < kLookEvery) return;
    ui_->looked = now_ns();
    if (path() == ui_->file && mtime_of(ui_->file) != ui_->stamp && mtime_of(ui_->file) >= 0 && load()) fill();
}

// A packet sent by a program run for it.
void PacketsFeature::run_for(u32 number, const std::string& link, const std::vector<std::string>& argv) {
    tasks_.host_run({}, argv, workspace_.build_root(), [this, w = std::weak_ptr<Ui>(ui_), number, run = ui_->runs, link, tool = argv.front()](int code, const std::string& out, const std::string& err) {
        const std::shared_ptr<Ui> at = w.lock();
        if (!at || at != ui_ || !at->run || at->runs != run) return;
        std::string why;
        if (code == 127 || code == -1) {
            why = tool + " is not installed";
            missing_note(tool, "");
        } else if (code) {
            why = std::string(str_trim(err.empty() ? out : err));
            if (const size_t nl = why.rfind('\n'); nl != std::string::npos) why.erase(0, nl + 1);
            if (why.empty()) why = tool + " ended with status " + std::to_string(code);
        } else if (const auto o2 = at->open.find(link); o2 != at->open.end() && !o2->second.way.holds) {
            o2->second.text += out + "\n";  // (what an SPI program read)
        }
        // (What it read is taken before the news that it went out: pump looks at the text first.)
        pump();
        if (at->run) at->run->sent(number, why, now_ns());
        pump();
    });
}

// What the links brought, what is to go out, and how the run went.
void PacketsFeature::pump() {
    const std::shared_ptr<Ui> hold = ui_;
    Ui& u = *hold;
    const u64 now = now_ns();
    bool all_ready = true, waiting = false;
    for (auto& [name, o] : u.open) {
        if (o.link) {
            const HwLink::Look l = o.link->take();
            if (l.state == HwLink::kOpen && !o.open_at) o.open_at = now;
            else if (l.state != HwLink::kOpen) o.open_at = 0, o.ready = false;
            if (o.open_at && !o.way.says_ready && now >= o.open_at + static_cast<u64>(o.way.settle_ms) * 1'000'000) o.ready = true;
            o.text += l.data;
            if (!l.refused.empty()) {
                if (u.run) u.run->stop(l.refused, now);
                o.asked.clear();
            }
            if (l.state == HwLink::kClosed && o.why.empty()) {
                o.why = l.why.empty() ? "closed" : l.why;
                if (!o.way.module.empty() && python_lacks(o.why, o.way.module)) o.why = python_not_installed(o.way.package, u.python.empty() ? "python3" : u.python, "");
                say('!', name + ": " + o.why);
                if (u.run && std::ranges::count(u.run->links(), name)) u.run->stop(name + ": " + o.why, now);
                else status_.notify("Packets: " + name + ": " + o.why, 1);
            }
            // (A serial port has no word of its own: it is sent once nothing is left to write.)
            if (o.is.kind == PacketLink::kSerial && !l.unsent && u.run)
                for (; !o.asked.empty(); o.asked.pop_front()) u.run->sent(o.asked.front(), {}, now);
        }
        PacketCame c = packet_came(o.is, &o.text);
        if (c.ready) o.ready = true;
        for (const PacketFrame& f : c.frames) {
            if (o.echo && o.echo->id == f.id && o.echo->bytes == f.bytes) {
                o.echo.reset();
                continue;
            }
            if (o.is.kind == PacketLink::kSerial) {
                o.quiet += f.bytes, o.came_at = now, o.in_run |= u.run && !u.one;
            } else {
                // (Said as the packet it is, where it is one.)
                std::string words;
                for (const PacketSpec& p : u.book.packets) {
                    PacketRead r;
                    std::string why;
                    if (o.is.kind != PacketLink::kCan || p.link != name || p.id != f.id || p.extended != f.extended || !packet_read(p, f.bytes, &r, &why)) continue;
                    words = "  " + p.name + (r.fields.empty() ? "" : "  " + r.words());
                    break;
                }
                char id[16] = "";
                if (o.is.kind == PacketLink::kCan) std::snprintf(id, sizeof id, f.extended ? "%08X  " : "%03X  ", f.id);
                say('<', name + "  " + id + packet_hex(f.bytes) + words);
            }
            if (u.run) u.run->came(name, f.bytes, f.id, f.extended, now);
        }
        for (int i = 0; i < c.sent && !o.asked.empty(); ++i, o.asked.pop_front())
            if (u.run) u.run->sent(o.asked.front(), {}, now);
        if (!c.why.empty()) {
            if (u.run && !o.asked.empty()) u.run->sent(o.asked.front(), c.why, now);
            else say('!', name + ": " + c.why);
            if (!o.asked.empty()) o.asked.pop_front();
        }
        if (!o.quiet.empty() && (now >= o.came_at + kQuiet || o.quiet.size() > 256)) {
            const std::string all = std::exchange(o.quiet, {});
            say('<', name + "  " + packet_hex(all));
            // (And the packets there are in it: a sequence says its replies itself.)
            for (const PacketSpec& p : u.book.packets) {
                if (o.in_run || p.link != name || p.frame.start.empty()) continue;
                FrameDecoder d(p.frame);
                std::vector<FrameRow> found;
                d.feed(all, now, &found);
                PacketRead r;
                std::string why;
                for (const FrameRow& f : found)
                    if (packet_read(p, f.raw, &r, &why)) say('<', name + "  " + p.name + "  " + r.words());
            }
            o.in_run = false;
        }
        waiting |= !o.quiet.empty();
        if (u.run && std::ranges::count(u.run->links(), name)) all_ready &= o.ready;
    }
    if (u.run && all_ready) {
        PacketRun& r = *u.run;
        if (!u.begun) u.begun = true, r.start(now);
        r.look(now);
        if (PacketRun::Send s; r.next(now, &s)) {
            Ui::Open& o = u.open.at(s.link);
            const PacketFrame f{s.bytes, s.id, s.extended};
            char id[16] = "";
            if (o.is.kind == PacketLink::kCan) std::snprintf(id, sizeof id, f.extended ? "%08X  " : "%03X  ", f.id);
            say('>', s.link + "  " + id + packet_hex(s.bytes) + "  " + s.packet);
            if (std::string no = packet_refused(o.is, f); !no.empty() || !u.gate->open()) {
                r.sent(s.number, no.empty() ? kNotArmed : no, now);
            } else if (!o.way.runs) {
                o.asked.push_back(s.number);
                o.link->send(packet_wire(o.is, f));
            } else {
                if (o.way.echoes) o.echo = f;
                run_for(s.number, s.link, packet_run_argv(o.is, f));
            }
        }
    }
    if (u.run) {
        for (const PacketRun::Said& x : u.run->said()) say(x.level ? '!' : '<', x.text);
        if (u.run->over()) {
            const std::unique_ptr<PacketRun> r = std::move(u.run);
            const std::string& name = r->sequence().name;
            const std::string ms = time_text(static_cast<double>(r->took()));
            if (r->passed()) {
                const std::string done = name + (u.one ? " sent" : " passed: " + std::to_string(r->sequence().steps.size()) + (r->sequence().steps.size() == 1 ? " step" : " steps") +
                                                                       (r->sequence().times > 1 ? ", " + std::to_string(r->sequence().times) + " times" : "") + ", in " + ms);
                if (!u.one) say('=', done);
                status_.notify(done);
            } else {
                std::string why = r->failure();
                if (u.one && why.starts_with("step 1: ")) why.erase(0, 8);
                say('!', (u.one ? "" : name + " failed at ") + why);
                status_.notify(name + (u.one ? " was not sent: " : " failed at ") + why, 1);
            }
        }
    }
    fill();
    // (Time has to pass for a reply that does not come: looked at again.)
    if (!u.run && !waiting) {
        u.ticking = false;
    } else if (!u.ticking.exchange(true)) {
        u.ticker = jthread_start([&on = u.ticking](std::stop_token stop) {
            while (!stop.stop_requested() && on) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                post_wake(Wake::kPackets);
            }
        });
    }
}

// ---------------------------------------------------------------- the tab

void PacketsFeature::fill() {
    if (!ui_ || !panels_.tab_open(ui_->tab)) return;
    Ui& u = *ui_;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    std::vector<Row> rows;
    const auto put = [&](const std::string& l, u8 st, Row row = {}) {
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(st);
        text += l + "\n";
        rows.push_back(std::move(row));
    };
    const char* const dot = "  \xC2\xB7 ";
    put("Enter changes a value     s sends the packet     r runs the sequence", 4);
    put("x stops     d lets go of the devices     e edits " + std::string(kFile), 4);
    put("", 0);
    for (const std::string& e : u.errors) put("! " + e, 3);
    if (!u.errors.empty()) put("", 0);
    i64 first = 0;
    for (const PacketSpec& p : u.book.packets) {
        const PacketLink nowhere;
        const PacketLink* const has = u.book.link(p.link);
        const PacketLink& l = has ? *has : nowhere;
        const auto open = u.open.find(p.link);
        const std::string at = l.command.empty() ? l.at : l.command.front();
        char id[24] = "";
        if (l.kind == PacketLink::kCan) std::snprintf(id, sizeof id, p.extended ? "id %08X, " : "id %03X, ", p.id);
        if (!first) first = static_cast<i64>(rows.size());
        put(p.name + dot + id + (open != u.open.end() && open->second.why.empty() ? open->second.way.what + (open->second.ready ? " (open)" : "") : !has ? "port " + std::to_string(p.port) + ", read in packet captures" : p.link + " (" + at + ")"), 3, {Row::kPacket, p.name, {}});
        size_t wide = 4, types = 4;
        for (const PacketField& f : p.fields) wide = std::max(wide, f.frame.name.size()), types = std::max(types, packet_type(f.frame).size());
        const PacketValues& mine = u.values[p.name];
        std::string bytes, why;
        const bool ok = packet_build(p, mine, {}, &bytes, &why);
        PacketRead r;
        std::string no;
        if (ok) (void)packet_read(p, bytes, &r, &no);
        for (const PacketField& f : p.fields) {
            if (f.frame.kind == 's') continue;
            const PacketRead::Field* const now = r.field(f.frame.name);
            const auto it = mine.find(f.frame.name);
            std::string v = now ? now->text : it != mine.end() ? it->second : f.value;
            if (now && now->raw != now->text) v += " (" + now->raw + ")";
            put("    " + pad(f.frame.name, wide) + pad(packet_type(f.frame), types) + v + (f.frame.length ? "  counted" : f.fixed ? "  fixed" : ""), 0, {Row::kField, p.name, f.frame.name});
        }
        put("    " + (ok ? packet_hex(bytes) + (p.frame.crc.bits ? "  (" + p.frame.crc.name + ")" : "") : "! " + why), 4, {Row::kPacket, p.name, {}});
        put("", 0);
    }
    for (const PacketSequence& s : u.book.sequences) {
        const bool runs = u.run && !u.one && u.run->sequence().name == s.name;
        put(s.name + dot + "sequence" + (s.times > 1 ? ", " + std::to_string(s.times) + " times" : "") + (runs ? ", running" + (s.times > 1 ? " (round " + std::to_string(u.run->round()) + ")" : std::string()) : ""), 3, {Row::kSequence, s.name, {}});
        for (size_t i = 0; i < s.steps.size(); ++i) put((runs && u.run->step() == i ? "  \xE2\x96\xB8 " : "    ") + std::to_string(i + 1) + "  " + step_words(s.steps[i]), 0, {Row::kSequence, s.name, {}});
        put("", 0);
    }
    if (u.book.packets.empty()) put("No packets in " + std::string(kFile), 4);
    // (The newest first: a run's end is on show while it goes on.)
    if (!u.log.empty()) put("What went by, the newest first", 3);
    for (auto l = u.log.rbegin(); l != u.log.rend(); ++l)
        put(l->at + (l->way == '>' ? "  \xE2\x86\x92 " : l->way == '<' ? "  \xE2\x86\x90 " : l->way == '!' ? "  ! " : "    ") + l->text, l->way == '!' ? 3 : l->way == '=' ? 0 : 4);
    if (text == u.text) return;
    // (The cursor stays on its packet's or sequence's row, wherever that is now.)
    const i64 at = panels_.tab_cursor_line(u.tab);
    i64 keep = u.text.empty() ? first : -1;
    if (at >= 0 && static_cast<size_t>(at) < u.rows.size() && u.rows[static_cast<size_t>(at)].kind != Row::kNone && (static_cast<size_t>(at) >= rows.size() || !(rows[static_cast<size_t>(at)] == u.rows[static_cast<size_t>(at)])))
        if (const auto it = std::ranges::find(rows, u.rows[static_cast<size_t>(at)]); it != rows.end()) keep = it - rows.begin();
    u.text = text, u.rows = std::move(rows);
    panels_.view_fill(u.tab, std::move(text), std::move(off), std::move(style), keep, 0);
}

const PacketsFeature::Row* PacketsFeature::here() const {
    const i64 at = panels_.tab_cursor_line(ui_->tab);
    return at >= 0 && static_cast<size_t>(at) < ui_->rows.size() && ui_->rows[static_cast<size_t>(at)].kind != Row::kNone ? &ui_->rows[static_cast<size_t>(at)] : nullptr;
}

// The value of the field the cursor is on asked for.
void PacketsFeature::change() {
    const Row* const row = here();
    if (!row || row->kind != Row::kField) return status_.notify("Put the cursor on a field first");
    const Row at = *row;
    const PacketSpec* const p = ui_->book.packet(at.name);
    const PacketField* const f = p ? p->field(at.field) : nullptr;
    if (!f) return;
    if (f->frame.length) return status_.notify(at.field + " counts the bytes after it: blit works it out");
    if (f->fixed) return status_.notify(at.field + " is always " + f->value + " in a " + at.name + " (\"is\" in " + kFile + ")");
    const PacketValues& mine = ui_->values[at.name];
    const auto it = mine.find(at.field);
    std::string names;
    for (const auto& [n, v] : f->names) names += (names.empty() ? ": " : ", ") + n;
    status_.ask(at.field + " (" + packet_type(f->frame) + names + ")", it != mine.end() ? it->second : f->value, [this, at](const std::string& typed) -> std::string {
        const PacketSpec* const spec = ui_ ? ui_->book.packet(at.name) : nullptr;
        if (!spec || !spec->field(at.field)) return {};
        PacketValues with = ui_->values[at.name];
        with[at.field] = typed;
        std::string bytes, why;
        if (!packet_build(*spec, with, {}, &bytes, &why)) return why;
        ui_->values[at.name] = std::move(with);
        fill();
        return {};
    });
}

bool PacketsFeature::key(const SDL_KeyboardEvent& k) {
    if (!ui_ || !ui_->tab || !panels_.tab_in_front(ui_->tab) || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT)) || !panels_.view_keys()) return false;
    const Row* const row = here();
    switch (k.key) {
        case SDLK_RETURN:
            panels_.key_taken();
            if (row && row->kind == Row::kSequence) {
                if (const PacketSequence* const s = ui_->book.sequence(row->name)) run(*s, false);
            } else {
                change();
            }
            return true;
        case SDLK_S:
            panels_.key_taken();
            if (row && row->kind != Row::kSequence) send(std::string(row->name));
            else status_.notify("Put the cursor on a packet first");
            return true;
        case SDLK_R: {
            panels_.key_taken();
            const PacketSequence* const s = row && row->kind == Row::kSequence ? ui_->book.sequence(row->name) : nullptr;
            if (s) run(*s, false);
            else sequence_pick();
            return true;
        }
        case SDLK_X: return panels_.key_taken(), stop(), true;
        case SDLK_D:
            panels_.key_taken();
            if (ui_->run) return status_.notify("x stops " + ui_->run->sequence().name + " first", 1), true;
            status_.notify(ui_->open.empty() ? "No device is open" : "The devices are let go of");
            close_links();
            fill();
            return true;
        case SDLK_E: return panels_.key_taken(), (void)docs_.open_file(ui_->file, true), true;
        default: return false;
    }
}

}  // namespace blit

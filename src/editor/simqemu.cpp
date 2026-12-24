// QEMU as a board script's simulator (boardsim.hpp): its own machine for
// the board, stopped at its first instruction until all is linked. Which
// of its devices is which of the board's is found by their addresses, in
// QEMU's own tree of objects (QMP's qom-list). Pins and memory go through
// its test socket (-qtest), which works beside a running program; serial
// ports are a socket each, the supply is a reset over memory filled with
// anything, and a stuck bit of memory is a watchpoint of its gdb stub that
// puts the bit back after each write.
#include <poll.h>

#include <algorithm>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>

#include "boarddebug.hpp"
#include "boardsim.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "process.hpp"
#include "simlink.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr int kRiscv = 243;

std::string hex(u64 v) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%llx", static_cast<unsigned long long>(v));
    return b;
}
std::string bare_hex(u64 v) { return hex(v).substr(2); }

class QemuDriver final : public BoardDriver {
public:
    ~QemuDriver() override { end(); }

    bool start(const SimSetup& s, std::vector<std::string>* notes, std::string* why) override {
        setup_ = &s;
        ram_ = sim_board(*s.tree, s.rows, {}).memories;
        QemuStart q;
        q.machine = !s.machine.empty() ? s.machine : sim_qemu_machine(*s.tree, s.rows);
        if (q.machine.empty()) return *why = "blit knows no machine of QEMU's for this board: the script can say one (\"machine mps2-an385\"), as qemu-system-arm -M help names them", false;
        const std::vector<std::string> programs = qemu_programs(s.elf_machine, s.wide);
        if (programs.empty()) return *why = "QEMU has no processor for this program", false;
        q.elf = s.elf, q.dir = s.dir, q.bare = s.elf_machine == kRiscv;
        machine_ = q.machine;
        if (const std::string w = qemu_map_check(q.machine, s.elf); !w.empty()) notes->push_back(w);
        if (!launch(programs, q, why)) return false;
        // A sensor QEMU has is put on the bus the board has it on, whose
        // name only the machine itself knows: started once more with it.
        std::vector<std::pair<int, std::string>> buses;
        for (const int n : s.plan->sensors) {
            const SimModel* m = sim_model_of(*s.tree, n, s.rows, {});
            const DtProp* reg = s.tree->nodes[static_cast<size_t>(n)].prop("reg");
            if (!m || m->qemu.empty() || !reg || reg->cells().empty()) continue;
            const int bus_node = s.tree->nodes[static_cast<size_t>(n)].parent;
            const std::string owner = owner_of(bus_node);
            std::string bus;
            json::Doc d;
            if (!owner.empty() && qmp("qom-list", "\"path\":" + json::quoted(owner), &d))
                for (const json::Value v : d.root()["return"])
                    if (v["type"].str() == "child<i2c-bus>") bus = std::string(v["name"].str());
            if (bus.empty()) return *why = "QEMU's " + q.machine + " has no I2C bus where " + s.tree->title(bus_node) + " is", false;
            buses.emplace_back(n, owner + "/" + bus);
            q.devices.push_back(m->qemu + ",id=blit" + std::to_string(n) + ",bus=" + bus + ",address=" + hex(reg->cells()[0].v));
        }
        if (!q.devices.empty()) {
            end();
            if (!launch(programs, q, why)) return false;
        }
        // (Of buses of the same name, QEMU takes its own first.)
        for (const auto& [n, bus] : buses)
            if (const std::string on = get("/machine/peripheral/blit" + std::to_string(n), "parent_bus"); on != bus)
                return *why = "QEMU's " + q.machine + " has more than one bus called " + bus.substr(bus.rfind('/') + 1) + ", and puts a device on " + on + " alone, which is not where " + s.tree->title(n) + " is", false;
        uarts_.resize(s.plan->uarts.size());
        for (size_t i = 0; i < uarts_.size(); ++i) {
            const std::string owner = owner_of(s.plan->uarts[i]);
            const std::string port = owner.empty() ? std::string() : get(owner, "chardev");
            if (port.empty()) return *why = "QEMU's " + q.machine + " has no serial port where " + s.plan->uart_names[i] + " is", false;
            uarts_[i] = std::make_unique<SimLink>();
            if (!uarts_[i]->dial_unix(s.dir + "/" + port, 2000, [this] { return alive(); })) return *why = "QEMU's serial port " + port + " does not answer", false;
        }
        return true;
    }

    bool act(const SimAction& a, std::string* said, std::string* why) override {
        switch (a.kind) {
            case SimAction::kPin: {
                std::string& at = ports_[a.node];
                if (at.empty()) {
                    const std::string owner = owner_of(a.node);
                    if (owner.empty()) return *why = "QEMU's " + machine_ + " has no " + setup_->tree->title(a.node), false;
                    at = pins_of(owner, a.pin);
                    if (at.empty()) return *why = "QEMU's " + setup_->tree->title(a.node) + " takes no levels from outside", false;
                }
                return qtest("set_irq_in " + at + " unnamed-gpio-in " + std::to_string(a.pin) + (a.high ? " 1" : " 0"), why);
            }
            case SimAction::kSend: {
                const auto it = std::ranges::find(setup_->plan->uarts, a.node);
                const size_t i = static_cast<size_t>(it - setup_->plan->uarts.begin());
                if (i >= uarts_.size()) return *why = "QEMU has no such serial port", false;
                uarts_[i]->post(a.text);
                sent_ = now_ns();
                return true;
            }
            case SimAction::kChannel: {
                json::Doc d;
                char v[40];
                std::snprintf(v, sizeof v, "%.0f", a.value);
                if (!qmp("qom-set", "\"path\":\"/machine/peripheral/blit" + std::to_string(a.node) + "\",\"property\":" + json::quoted(a.text) + ",\"value\":" + v, &d)) return *why = "QEMU: " + error_, false;
                return true;
            }
            case SimAction::kWrite: return qtest("writel " + hex(a.at) + " " + hex(static_cast<u64>(a.value) & 0xffffffff), why);
            case SimAction::kStick: case SimAction::kFree: return stick(a, why);
            case SimAction::kPowerOff: {
                json::Doc d;
                off_ = true;
                return qmp("stop", "", &d) ? true : (*why = "QEMU: " + error_, false);
            }
            case SimAction::kPowerOn: return power_on(why);
            case SimAction::kMonitor: {
                json::Doc d;
                if (!qmp("human-monitor-command", "\"command-line\":" + json::quoted(a.text), &d)) return *why = "QEMU: " + error_, false;
                *said = std::string(str_trim(d.root()["return"].str()));
                return true;
            }
            // (Not planned for QEMU: SimCan.)
            case SimAction::kRegister: case SimAction::kDrop: case SimAction::kPlug: break;
        }
        return *why = "QEMU cannot do this", false;
    }

    bool run(u64 until, SimHeard* heard, std::string* why) override {
        if (!began_) {
            began_ = now_ns();
            if (!go(why)) return false;
        }
        const u64 at = now();
        const int ms = until <= at ? 0 : static_cast<int>(std::min<u64>((until - at + 999'999) / 1'000'000, 20));
        // Some of its serial ports take a byte only as its loop goes round,
        // which nothing makes it do: a question on the test socket does.
        if (sent_ && now_ns() - sent_ > 1'000'000'000) sent_ = 0;
        if (sent_ && !qtest("endianness", why)) return false;
        std::vector<pollfd> p{{qmp_.fd(), POLLIN, 0}};
        for (const auto& u : uarts_) p.push_back({u->fd(), static_cast<short>(u->pending() ? POLLIN | POLLOUT : POLLIN), 0});
        if (gdb_.open()) p.push_back({gdb_.fd(), POLLIN, 0});
        ::poll(p.data(), static_cast<nfds_t>(p.size()), sent_ ? std::min(ms, 1) : ms);
        for (size_t i = 0; i < uarts_.size(); ++i) {
            uarts_[i]->flush();
            uarts_[i]->fill();
            if (!uarts_[i]->in.empty()) heard->emplace_back(i, std::exchange(uarts_[i]->in, {}));
        }
        if (gdb_.open() && !gdb_look(why)) return false;
        const bool open = qmp_.fill();
        qmp_.in.erase(0, qmp_.in.rfind('\n') == std::string::npos ? 0 : qmp_.in.rfind('\n') + 1);  // (its events)
        if (!open || !alive()) return *why = "QEMU ended" + last_words(), false;
        return true;
    }
    u64 now() const override { return began_ ? now_ns() - began_ : 0; }
    std::string title() const override { return "QEMU " + version_ + " (" + machine_ + ")"; }

private:
    bool alive() const { return process_.pid > 0 && process_wait(process_.pid, 0) == kProcessRunning; }
    std::string last_words() const {
        std::string log;
        fs_read(setup_->dir + "/qemu.log", &log);
        std::string_view s = str_trim(log);
        s = s.substr(0, s.find('\n'));
        return s.empty() ? std::string() : ": " + std::string(s.substr(0, 400));
    }
    void end() {
        uarts_.clear(), ports_.clear(), regions_.clear();
        gdb_.close(), test_.close(), qmp_.close();
        if (process_.pid <= 0) return;
        process_kill(process_, SIGTERM);
        if (process_wait(process_.pid, 1500) == kProcessRunning) process_kill(process_, SIGKILL), process_wait(process_.pid, 2000);
        process_ = {};
    }

    bool launch(const std::vector<std::string>& programs, QemuStart q, std::string* why) {
        ProcessSpec spec;
        spec.cwd = q.dir;
        spec.out = Stdio::kNull, spec.err = Stdio::kAppend, spec.log = q.dir + "/qemu.log", spec.session = true;
        bool started = false;
        for (const std::string& name : programs) {
            q.program = name;
            spec.argv = qemu_argv(q);
            if ((started = process_start(spec, &process_))) break;
        }
        if (!started) return *why = programs[0] + " is not here: QEMU's package has it (qemu-system-arm, qemu-system-riscv...; brew install qemu)", false;
        const auto living = [this] { return alive(); };
        json::Doc d;
        if (!qmp_.dial_unix(q.dir + "/qmp", 10000, living) || !test_.dial_unix(q.dir + "/qtest", 5000, living) || !reply(&d, 5000)) return *why = "QEMU did not start" + last_words(), false;
        const json::Value v = d.root()["QMP"]["version"]["qemu"];
        version_ = std::to_string(v["major"].integer()) + "." + std::to_string(v["minor"].integer()) + "." + std::to_string(v["micro"].integer());
        if (!qmp("qmp_capabilities", "", &d)) return *why = "QEMU: " + error_, false;
        if (!walk("/machine", 0)) return *why = "QEMU did not say what its " + q.machine + " has: " + error_, false;
        return true;
    }

    // ---- QMP

    // The next message that is an answer (an event is not).
    bool reply(json::Doc* d, int ms) {
        for (const i64 until = process_now_ms() + ms;;) {
            for (size_t end; (end = qmp_.in.find('\n')) != std::string::npos;) {
                const std::string line = qmp_.in.substr(0, end);
                qmp_.in.erase(0, end + 1);
                if (d->parse(line) && !d->root()["event"].exists()) return true;
            }
            if (process_now_ms() > until || (setup_->stop && *setup_->stop)) return error_ = "no answer", false;
            qmp_.wait(50);
            if (!qmp_.fill() && !qmp_.in.contains('\n')) return error_ = "it has ended" + last_words(), false;
        }
    }
    bool qmp(const std::string& command, const std::string& arguments, json::Doc* d) {
        if (!qmp_.send("{\"execute\":\"" + command + "\",\"arguments\":{" + arguments + "}}\n") || !reply(d, 10000)) return false;
        if (const json::Value e = d->root()["error"]; e.exists()) return error_ = std::string(e["desc"].str()), false;
        return true;
    }
    std::string get(const std::string& path, std::string_view property) {
        json::Doc d;
        if (!qmp("qom-get", "\"path\":" + json::quoted(path) + ",\"property\":" + json::quoted(property), &d)) return {};
        const json::Value v = d.root()["return"];
        return v.is_number() ? std::to_string(static_cast<u64>(v.number())) : std::string(v.str());
    }
    // Every region of registers in the machine, and where it is.
    bool walk(const std::string& path, int depth) {
        if (depth > 12) return true;
        json::Doc d;
        if (!qmp("qom-list", "\"path\":" + json::quoted(path), &d)) return depth > 0 && error_ != "no answer" && alive();
        std::vector<std::pair<std::string, std::string>> children;
        for (const json::Value v : d.root()["return"])
            if (const std::string_view type = v["type"].str(); type.starts_with("child<")) children.emplace_back(v["name"].str(), type.substr(6, type.size() - 7));
        for (const auto& [name, type] : children) {
            const std::string at = path + "/" + name;
            if (!type.ends_with("memory-region")) {
                if (!walk(at, depth + 1)) return false;
                continue;
            }
            QemuRegion r;
            r.path = at;
            r.size = std::strtoull(get(at, "size").c_str(), nullptr, 0);
            // (Its place is in the region that holds it, which may be in another.)
            std::string in = at;
            bool placed = false;
            for (int k = 0; k < 8 && !in.empty(); ++k) {
                r.base += std::strtoull(get(in, "addr").c_str(), nullptr, 0);
                in = get(in, "container");
                placed = placed || !in.empty();
            }
            if (placed && r.size) regions_.push_back(std::move(r));
        }
        return true;
    }
    std::string owner_of(int node) const {
        for (const DtReg& r : dt_regs(*setup_->tree, node))
            if (const std::string at = qemu_at(regions_, r.base); !at.empty()) return at;
        return {};
    }
    // The device that takes a port's levels: the port itself, or the chip
    // that holds it, where the port has handed its inputs on to that (they
    // are links there, to the port's own).
    std::string pins_of(const std::string& port, u32 pin) {
        const std::string name = "/unnamed-gpio-in[" + std::to_string(pin) + "]";
        json::Doc d;
        if (!qmp("qom-list", "\"path\":" + json::quoted(port), &d)) return {};
        bool has = false;
        for (const json::Value v : d.root()["return"]) has = has || v["name"].str() == std::string_view(name).substr(1);
        if (!has) return {};
        std::string at = port;
        for (std::string up = at; (up = up.substr(0, up.rfind('/'))).size() > 1;) {
            if (get(up, std::string_view(name).substr(1)) != port + name) break;
            at = up;
        }
        return at;
    }

    // ---- the test socket

    bool qtest(const std::string& command, std::string* why) {
        if (!test_.send(command + "\n")) return *why = "QEMU ended" + last_words(), false;
        for (const i64 until = process_now_ms() + 10000;;) {
            if (const size_t end = test_.in.find('\n'); end != std::string::npos) {
                const std::string line = test_.in.substr(0, end);
                test_.in.erase(0, end + 1);
                if (line.starts_with("IRQ ")) continue;
                if (line.starts_with("OK")) return true;
                return *why = "QEMU: " + line + " (" + command + ")", false;
            }
            if (process_now_ms() > until || !alive()) return *why = "QEMU ended at \"" + command + "\"" + last_words(), false;
            test_.wait(50);
            test_.fill();
        }
    }

    // ---- the supply

    bool go(std::string* why) {
        if (gdb_.open()) return gdb_send("c") ? true : (*why = "QEMU's gdb stub has closed", false);
        json::Doc d;
        return qmp("cont", "", &d) ? true : (*why = "QEMU: " + error_, false);
    }
    bool power_on(std::string* why) {
        for (const SimMemory& m : ram_)
            if (!m.keeps && !qtest("memset " + hex(m.base) + " " + hex(std::min<u64>(m.size, 64u << 20)) + " 0xa5", why)) return false;
        json::Doc d;
        if (!qmp("system_reset", "", &d)) return *why = "QEMU: " + error_, false;
        bool changed = false;
        if (gdb_.open() && !put_back(&changed, why)) return false;
        off_ = false;
        return go(why);
    }

    // ---- bits of memory that are stuck

    bool gdb_send(std::string_view body) { return gdb_.send(gdb_packet(body)); }
    bool gdb_reply(std::string* body, std::string* why) {
        for (const i64 until = process_now_ms() + 5000;;) {
            if (gdb_next(&gdb_.in, body)) return true;
            gdb_.wait(50);
            if ((!gdb_.fill() && !gdb_.in.contains('#')) || process_now_ms() > until) return *why = "QEMU's gdb stub does not answer" + last_words(), false;
        }
    }
    bool gdb_ask(std::string_view body, std::string* answer, std::string* why) { return gdb_send(body) ? gdb_reply(answer, why) : (*why = "QEMU's gdb stub has closed", false); }
    static bool stopped(std::string_view body) { return body.starts_with("T") || body.starts_with("S"); }

    std::set<u64> stuck_bytes() const {
        std::set<u64> out;
        for (const auto& [bit, high] : stuck_) out.insert(bit.first);
        return out;
    }
    bool watch(u64 at, bool on, std::string* why) {
        std::string body;
        if (!gdb_ask((on ? "Z2," : "z2,") + bare_hex(at) + ",1", &body, why)) return false;
        return body == "OK" ? true : (*why = "QEMU cannot watch " + hex(at), false);
    }
    // The bytes as their stuck bits have them (the program is stopped).
    bool put_back(bool* changed, std::string* why) {
        for (const u64 at : stuck_bytes()) {
            std::string now;
            if (!gdb_ask("m" + bare_hex(at) + ",1", &now, why)) return false;
            const u32 had = static_cast<u32>(std::strtoul(now.c_str(), nullptr, 16));
            u32 v = had;
            for (const auto& [bit, high] : stuck_)
                if (bit.first == at) v = high ? v | 1u << bit.second : v & ~(1u << bit.second);
            if (v == had) continue;
            char b[8];
            std::snprintf(b, sizeof b, ",1:%02x", v);
            if (!gdb_ask("M" + bare_hex(at) + b, &now, why)) return false;
            *changed = true;
        }
        return true;
    }
    // Whether the program stopped at a write to a byte with a stuck bit:
    // that is put back, and it goes on. Most processors stop before the
    // write (the byte is as it was left), some after it.
    bool gdb_look(std::string* why) {
        const bool open = gdb_.fill();
        std::string body;
        bool stop = false;
        while (gdb_next(&gdb_.in, &body)) stop = stop || stopped(body);
        if (!open) return *why = "QEMU's gdb stub has closed" + last_words(), false;
        if (!stop || off_) return true;
        bool after = false;
        if (!put_back(&after, why)) return false;
        if (!after) {
            for (const u64 at : stuck_bytes())
                if (!watch(at, false, why)) return false;
            if (!gdb_ask("s", &body, why) || !put_back(&after, why)) return false;
            for (const u64 at : stuck_bytes())
                if (!watch(at, true, why)) return false;
        }
        return go(why);
    }
    bool stick(const SimAction& a, std::string* why) {
        std::string body;
        if (!gdb_.open()) {
            if (a.kind == SimAction::kFree) return true;
            json::Doc d;
            const std::string path = setup_->dir + "/gdb";
            if (!qmp("human-monitor-command", "\"command-line\":" + json::quoted("gdbserver unix:" + path + ",server=on,wait=off"), &d)) return *why = "QEMU: " + error_, false;
            // (Linked, it stops the program.)
            if (!gdb_.dial_unix(path, 5000, [this] { return alive(); }) || !gdb_ask("QStartNoAckMode", &body, why)) return *why = "QEMU's gdb stub does not answer", false;
            gdb_.send("+");
            if (!gdb_ask("?", &body, why)) return false;
        } else if (began_ && !off_) {
            if (!gdb_.send("\x03")) return *why = "QEMU's gdb stub has closed", false;
            do {
                if (!gdb_reply(&body, why)) return false;
            } while (!stopped(body));
        }
        const bool watched = stuck_bytes().contains(a.at);
        if (a.kind == SimAction::kStick) stuck_[{a.at, a.bit}] = a.high;
        else stuck_.erase({a.at, a.bit});
        const bool wanted = stuck_bytes().contains(a.at);
        bool changed = false;
        if ((watched != wanted && !watch(a.at, wanted, why)) || !put_back(&changed, why)) return false;
        return !began_ || off_ || go(why);
    }

    const SimSetup* setup_ = nullptr;
    Process process_;
    SimLink qmp_, test_, gdb_;
    std::vector<std::unique_ptr<SimLink>> uarts_;
    std::vector<QemuRegion> regions_;
    std::vector<SimMemory> ram_;
    std::map<int, std::string> ports_;  // the device that takes each GPIO port's levels
    std::map<std::pair<u64, int>, bool> stuck_;
    std::string machine_, version_, error_;
    u64 began_ = 0, sent_ = 0;  // (when a serial port was last sent something, for the last second)
    bool off_ = false;
};

}  // namespace

std::unique_ptr<BoardDriver> sim_qemu() { return std::make_unique<QemuDriver>(); }

std::string qemu_at(const std::vector<QemuRegion>& regions, u64 address) {
    const QemuRegion* best = nullptr;
    for (const QemuRegion& r : regions)
        if (address >= r.base && address - r.base < r.size && (!best || r.size < best->size)) best = &r;
    return best ? best->path.substr(0, best->path.rfind('/')) : std::string();
}

std::vector<std::string> qemu_argv(const QemuStart& s) {
    std::vector<std::string> a{s.program, "-M", s.machine, "-display", "none", "-monitor", "none"};
    if (s.bare) a.insert(a.end(), {"-bios", "none"});
    a.insert(a.end(), {"-kernel", s.elf, "-S", "-qmp", "unix:" + s.dir + "/qmp,server=on,wait=off", "-qtest", "unix:" + s.dir + "/qtest,server=on,wait=off", "-qtest-log", "none"});
    for (int i = 0; i < s.serials; ++i) {
        const std::string name = "blit" + std::to_string(i);
        a.insert(a.end(), {"-chardev", "socket,id=" + name + ",path=" + s.dir + "/" + name + ",server=on,wait=off", "-serial", "chardev:" + name});
    }
    for (const std::string& d : s.devices) a.insert(a.end(), {"-device", d});
    return a;
}

std::string gdb_packet(std::string_view body) {
    u32 sum = 0;
    for (const char c : body) sum += static_cast<unsigned char>(c);
    char end[8];
    std::snprintf(end, sizeof end, "#%02x", sum & 0xff);
    return "$" + std::string(body) + end;
}

bool gdb_next(std::string* in, std::string* body) {
    const size_t open = in->find('$');
    if (open == std::string::npos) return in->clear(), false;  // (acknowledgements)
    const size_t end = in->find('#', open);
    if (end == std::string::npos || end + 2 >= in->size()) return false;
    *body = in->substr(open + 1, end - open - 1);
    in->erase(0, end + 3);
    return true;
}

}  // namespace blit

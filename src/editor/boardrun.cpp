#include "boardrun.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

#include "strutil.hpp"

namespace blit {

namespace {

bool plain_number(std::string_view s, u64* out) {
    const std::string t(s);
    if (t.empty() || !std::isdigit(static_cast<unsigned char>(t[0]))) return false;
    char* end = nullptr;
    *out = std::strtoull(t.c_str(), &end, 0);
    return !*end;
}

std::string hex(u64 v) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%llx", static_cast<unsigned long long>(v));
    return b;
}

struct Planner {
    const SimScript& s;
    const DtTree& t;
    const std::vector<const SimModels*>& rows;
    const SimBoard& board;
    const SimCan& can;
    const SimLook& look;
    SimPlan out{};
    u32 line = 0;
    std::string why{};

    bool fail(const std::string& w) {
        if (why.empty()) why = w;
        return false;
    }
    const DtNode& node(int n) const { return t.nodes[static_cast<size_t>(n)]; }
    std::string of(int n) const {
        const DtProp* c = node(n).prop("compatible");
        return t.title(n) + (c ? " (" + c->string() + ")" : "");
    }

    // The pin a list of cells says first: a controller, its number, its flags.
    bool pin_of(const DtProp& p, SimPlan::Pin* pin) {
        const std::vector<DtCell> c = p.cells();
        const int to = c.empty() ? -1 : t.target(c[0]);
        if (to < 0 || c.size() < 2) return false;
        pin->node = to, pin->pin = static_cast<u32>(c[1].v);
        pin->active_low = c.size() > 2 && (c[2].v & 1);
        return true;
    }
    // "gpioc.13", "sw0" (what has `gpios`), "hts221.drdy-gpios".
    bool pin(const std::string& word, SimPlan::Pin* p) {
        const size_t dot = word.rfind('.');
        const std::string first = word.substr(0, dot), second = dot == std::string::npos ? std::string() : word.substr(dot + 1);
        const int n = dt_named(t, first);
        if (n < 0) return fail("the devicetree has no " + first);
        u64 number = 0;
        if (second.empty()) {
            const DtProp* g = node(n).prop("gpios");
            if (!g || !pin_of(*g, p)) return fail(of(n) + " is on no pin: a pin is said as \"gpioc.13\", or by a node that has `gpios`");
        } else if (plain_number(second, &number)) {
            p->node = n, p->pin = static_cast<u32>(number);
        } else {
            const DtProp* g = node(n).prop(second);
            if (!g) g = node(n).prop(second + "-gpios");
            if (!g || !pin_of(*g, p)) return fail(of(n) + " has no " + second);
        }
        const SimModel* m = sim_model_of(t, p->node, rows, {});
        if (!node(p->node).prop("gpio-controller") && !(m && m->kind == SimModel::kGpio)) return fail(of(p->node) + " is no GPIO port");
        const u64 most = t.number(p->node, "ngpios", m && m->pins ? m->pins : 32);
        if (p->pin >= most) return fail(t.title(p->node) + " has pins 0 to " + std::to_string(most - 1));
        if (can.parts) {
            const SimPart* part = board.of(p->node);
            if (!part) return fail(of(p->node) + " is not on this board: its status is not \"okay\"");
            if (!part->model || part->model->kind != SimModel::kGpio) return fail("blit has no " + std::string(can.title) + " model of " + of(p->node));
        }
        return true;
    }
    bool uart(const std::string& word, size_t* index) {
        const int n = dt_named(t, word);
        if (n < 0) return fail("the devicetree has no " + word);
        return uart(n, index);
    }
    bool uart(int n, size_t* index) {
        const SimModel* m = sim_model_of(t, n, rows, {});
        const SimPart* part = board.of(n);
        if (can.parts && !(part && part->model && part->model->uart()))
            return fail(!t.on(n) ? of(n) + " is not on this board: its status is not \"okay\"" : m && m->uart() ? of(n) + " has no registers of its own" : of(n) + " is no serial port blit has a " + std::string(can.title) + " model of");
        if (!can.parts && dt_regs(t, n).empty()) return fail(of(n) + " is no serial port");
        const auto it = std::ranges::find(out.uarts, n);
        *index = static_cast<size_t>(it - out.uarts.begin());
        if (it == out.uarts.end()) out.uarts.push_back(n), out.uart_names.push_back(t.title(n));
        return true;
    }
    int device(const std::string& word) const {
        const auto it = std::ranges::find(s.devices, word, &SimDevice::name);
        return it == s.devices.end() ? -1 : static_cast<int>(it - s.devices.begin());
    }
    // A device on an I2C (or SPI) bus.
    bool sensor(const std::string& word, int* n) {
        *n = dt_named(t, word);
        if (*n < 0) return fail("the devicetree has no " + word + (s.devices.empty() ? "" : ", and the script no device of that name"));
        const SimPart* p = board.of(*n);
        const SimModel* m = sim_model_of(t, *n, rows, {});
        const bool there = can.parts ? p && p->address >= 0 : m && m->kind == SimModel::kSensor;
        if (!there) return fail(!t.on(*n) ? of(*n) + " is not on this board: its status is not \"okay\"" : of(*n) + " is no device on a bus that " + std::string(can.title) + " has here");
        if (std::ranges::find(out.sensors, *n) == out.sensors.end()) out.sensors.push_back(*n);
        return true;
    }
    // "0x40021000", "usart2+0x1c", "counter", "state+4".
    bool address(const std::string& word, u64* at) {
        if (plain_number(word, at)) return true;
        const size_t plus = word.find('+');
        const std::string first = word.substr(0, plus);
        u64 offset = 0;
        if (plus != std::string::npos && !plain_number(word.substr(plus + 1), &offset)) return fail("\"" + word.substr(plus + 1) + "\" is no offset");
        if (const std::optional<u64> v = look.symbol ? look.symbol(first) : std::nullopt) return *at = *v + offset, true;
        const int n = dt_named(t, first);
        const std::vector<DtReg> r = n < 0 ? std::vector<DtReg>() : dt_regs(t, n);
        if (r.empty() || !r[0].size) return fail("no address, no variable of the program and no device: " + first);
        *at = r[0].base + offset;
        return true;
    }
    bool bit(SimPlan::Op* op) {
        if (!address(op->step.what, &op->at)) return false;
        op->at += static_cast<u64>(op->step.bit / 8), op->bit = op->step.bit % 8;
        const bool memory = std::ranges::any_of(board.memories, [&](const SimMemory& m) { return op->at >= m.base && op->at < m.base + m.size; });
        if (!memory && !can.registers) return fail(std::string(can.title) + " can hold a bit of memory, not a register's: " + hex(op->at) + " is in none of the board's memories");
        return true;
    }
    bool channel(SimPlan::Op* op) {
        std::string& name = op->step.channel;
        if (!name.empty()) name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
        const SimModel* m = sim_model_of(t, op->node, rows, {});
        if (can.parts) {
            if (!m || m->type.empty()) return fail("blit has no " + std::string(can.title) + " model of " + of(op->node) + ": say its registers (\"set " + op->step.what + " 0x00 = 1f 80\")");
            return true;
        }
        if (m->qemu.empty()) return fail(std::string(can.title) + " has no " + of(op->node));
        const auto it = m->channels.find(name);
        if (it == m->channels.end()) {
            std::string all;
            for (const auto& [n, c] : m->channels) all += (all.empty() ? "" : ", ") + n;
            return fail(std::string(can.title) + "'s " + m->qemu + " has " + all + ", not " + name);
        }
        name = it->second.first, op->step.value *= it->second.second;
        for (double& v : op->rows) v *= it->second.second;
        return true;
    }

    bool resolve(SimPlan::Op* op) {
        BoardStep& st = op->step;
        SimPlan::Pin p;
        const auto on_pin = [&] {
            if (!pin(st.what, &p)) return false;
            op->node = p.node, op->pin = p.pin, op->active_low = p.active_low;
            return true;
        };
        switch (st.kind) {
            case BoardStep::kPress: case BoardStep::kRelease: case BoardStep::kStickPin: case BoardStep::kFreePin: return on_pin();
            case BoardStep::kSet:
                if (st.channel.empty()) return on_pin();
                return sensor(st.what, &op->node) && channel(op);
            case BoardStep::kRegister: {
                if (!sensor(st.what, &op->node)) return false;
                const SimModel* m = sim_model_of(t, op->node, rows, {});
                if (!can.registers) return fail(std::string(can.title) + " takes no registers for a device: say its channels");
                if (m && !m->type.empty()) return fail(of(op->node) + " has a model of its own: say its channels (\"set " + st.what + " Temperature 21.5\")");
                return true;
            }
            case BoardStep::kWrite: return address(st.what, &op->at);
            case BoardStep::kFeed: {
                std::string text, w;
                if (!look.read || !look.read(st.text, &text, &w)) return fail(st.text + ": " + (w.empty() ? "it cannot be read" : w));
                const int n = dt_named(t, st.what);
                const SimModel* m = sim_model_of(t, n, rows, {});
                if (st.channel.empty() && n >= 0 && ((m && m->uart()) || (!m && !node(n).prop("gpios") && !st.what.contains('.')))) {
                    if (!uart(n, &op->uart)) return false;
                    for (const std::string_view l : str_split(text, '\n'))
                        if (!str_trim(l).empty()) op->lines.emplace_back(l.ends_with('\r') ? l.substr(0, l.size() - 1) : l);
                    return op->lines.empty() ? fail(st.text + ": it is empty") : true;
                }
                if (!sim_column(text, st.column, &op->rows, &w)) return fail(st.text + ": " + w);
                if (st.channel.empty()) return on_pin();
                return sensor(st.what, &op->node) && channel(op);
            }
            case BoardStep::kSend: return uart(st.what, &op->uart);
            case BoardStep::kDrop: case BoardStep::kUnplug: case BoardStep::kPlug:
                if (op->device = device(st.what); op->device >= 0) return true;
                if (!sensor(st.what, &op->node)) return false;
                if (!can.bus_faults) return fail(std::string(can.title) + " has no faults on a bus: " + of(op->node) + " always answers there");
                return board.of(op->node)->model && board.of(op->node)->model->spi && bus_of(op->node) == SimModel::kSpi ? fail(of(op->node) + " is on an SPI bus, where nothing tells a reply from its absence") : true;
            case BoardStep::kStickBit: case BoardStep::kFreeBit: return bit(op);
            case BoardStep::kExpect: case BoardStep::kNever:
                if (st.what.empty()) return out.uarts.empty() ? fail("the board has no console: say the port (\"on usart1\")") : true;
                return uart(st.what, &op->uart);
            default: return true;
        }
    }
    SimModel::Kind bus_of(int n) const {
        const SimPart* p = board.of(n);
        const SimModel* m = p ? sim_model_of(t, p->bus, rows, {}) : nullptr;
        return m ? m->kind : SimModel::kDevice;
    }

    void run() {
        out.problems = s.problems;
        out.devices = s.devices;
        size_t i = 0;
        if (const int n = sim_console(t, rows, s.console); n >= 0) {
            if (!uart(n, &i)) out.problems.push_back({0, "the console: " + why});
        } else if (!s.console.empty()) {
            out.problems.push_back({0, "the devicetree has no " + s.console + " (the console)"});
        }
        why.clear();
        for (const SimDevice& d : s.devices) {
            if (!uart(d.uart, &i)) out.problems.push_back({d.line, why});
            out.device_uart.push_back(i);
            why.clear();
        }
        for (const BoardStep& st : s.steps) {
            if (!st.only.empty() && st.only != can.name) continue;
            SimPlan::Op op;
            op.step = st;
            if (!resolve(&op)) out.problems.push_back({st.line, why});
            why.clear();
            out.ops.push_back(std::move(op));
        }
        // The buttons a person would find: none is down when the board starts.
        for (size_t k = 0; k < t.nodes.size(); ++k) {
            const int n = static_cast<int>(k);
            const DtNode& at = t.nodes[k];
            if (at.gone || at.parent < 0 || !t.on(n) || !node(at.parent).prop("compatible") || !t.is(at.parent, "gpio-keys")) continue;
            const DtProp* g = at.prop("gpios");
            SimPlan::Pin p;
            if (!g || !pin_of(*g, &p)) continue;
            const SimPart* part = board.of(p.node);
            if (can.parts && !(part && part->model && part->model->kind == SimModel::kGpio)) continue;
            out.buttons.push_back(p);
        }
        std::ranges::stable_sort(out.problems, {}, &SimProblem::line);
    }
};

}  // namespace

int sim_console(const DtTree& t, const std::vector<const SimModels*>& rows, std::string_view named) {
    if (!named.empty()) return dt_named(t, named);
    for (const std::string_view w : {"zephyr,console", "stdout-path", "zephyr,shell-uart"})
        if (const int n = dt_named(t, w); n >= 0) return n;
    for (size_t i = 0; i < t.nodes.size(); ++i) {
        const int n = static_cast<int>(i);
        if (t.nodes[i].gone || !t.on(n)) continue;
        if (const SimModel* m = sim_model_of(t, n, rows, {}); m && m->uart()) return n;
    }
    return -1;
}

SimPlan sim_plan(const SimScript& s, const DtTree& t, const std::vector<const SimModels*>& rows, const SimBoard& board, const SimCan& can, const SimLook& look) {
    Planner p{s, t, rows, board, can, look};
    p.run();
    return std::move(p.out);
}

// ---- the run

BoardRun::BoardRun(SimPlan plan) : plan_(std::move(plan)), heard_(plan_.uarts.size()), playing_(plan_.devices.size()) {}

void BoardRun::level(int node, u32 pin, bool high, u32 line) {
    Level& l = pins_[{node, pin}];
    l.high = high;
    if (!l.stuck && powered_) actions_.push_back({.kind = SimAction::kPin, .line = line, .node = node, .pin = pin, .high = high, .text = {}});
}

void BoardRun::stick(int node, u32 pin, std::optional<bool> high, u32 line) {
    Level& l = pins_[{node, pin}];
    l.stuck = high;
    if (powered_) actions_.push_back({.kind = SimAction::kPin, .line = line, .node = node, .pin = pin, .high = high.value_or(l.high), .text = {}});
}

void BoardRun::channel(int node, const std::string& name, double value, u32 line) {
    channels_[{node, name}] = value;
    if (powered_) actions_.push_back({.kind = SimAction::kChannel, .line = line, .node = node, .text = name, .value = value});
}

void BoardRun::send(size_t uart, std::string bytes, u32 line) {
    if (powered_) actions_.push_back({.kind = SimAction::kSend, .line = line, .node = plan_.uarts[uart], .text = std::move(bytes)});
}

std::vector<SimAction> BoardRun::actions() { return std::exchange(actions_, {}); }
std::vector<BoardRun::Said> BoardRun::said() { return std::exchange(said_, {}); }

void BoardRun::start(u64 now) {
    for (const SimPlan::Pin& p : plan_.buttons) level(p.node, p.pin, p.active_low, 0);
    since_ = now;
    step(now);
}

u64 BoardRun::next() const { return over_ || due_.empty() ? ~u64{0} : due_.begin()->first; }

void BoardRun::look(u64 now) {
    while (!over_ && !due_.empty() && due_.begin()->first <= now) {
        const auto what = std::move(due_.begin()->second);
        const u64 when = due_.begin()->first;
        due_.erase(due_.begin());
        what(std::max(when, since_));
    }
    if (!over_) step(now);
}

// What the firmware printed, a line at a time (`all`: the last one too).
void BoardRun::show(size_t uart, bool all, u64 now) {
    Heard& h = heard_[uart];
    while (h.shown < h.text.size()) {
        const size_t end = h.text.find('\n', h.shown);
        if (end == std::string::npos && !all) break;
        std::string line = h.text.substr(h.shown, end == std::string::npos ? end : end - h.shown);
        h.shown = end == std::string::npos ? h.text.size() : end + 1;
        while (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty()) say(Said::kFirmware, 0, (uart ? plan_.uart_names[uart] + ": " : "") + sim_shown(line), now);
    }
}

void BoardRun::finish(bool failed, u64 now) {
    if (over_) return;
    over_ = true, failed_ = failed;
    for (size_t i = 0; i < heard_.size(); ++i) show(i, true, now);
}

void BoardRun::stop(const std::string& why, u64 now) {
    if (over_) return;
    say(Said::kBad, at_ < plan_.ops.size() ? plan_.ops[at_].step.line : 0, why, now);
    finish(true, now);
}

void BoardRun::heard(size_t uart, std::string_view bytes, u64 now) {
    if (over_ || uart >= heard_.size() || bytes.empty()) return;
    Heard& h = heard_[uart];
    const size_t before = h.text.size();
    h.text += bytes;
    // A device on this port answers what it knows.
    bool played = false;
    for (size_t d = 0; d < plan_.devices.size(); ++d) {
        if (plan_.device_uart[d] != uart) continue;
        played = true;
        Playing& p = playing_[d];
        if (p.out) continue;
        p.buffer += bytes;
        for (bool again = true; again;) {
            again = false;
            // (The rule heard first; of two at one place the longer: "AT" and "AT+CSQ".)
            const SimDevice::Rule* rule = nullptr;
            size_t place = std::string::npos;
            for (const SimDevice::Rule& r : plan_.devices[d].rules)
                if (const size_t at = p.buffer.find(r.when); at != std::string::npos && (at < place || (at == place && r.when.size() > rule->when.size()))) rule = &r, place = at;
            if (!rule) break;
            p.buffer.erase(0, place + rule->when.size());
            again = true;
            if (rule->reply.empty()) continue;
            if (p.drop) {
                --p.drop;
                say(Said::kDone, rule->line, plan_.devices[d].name + ": a reply dropped, \"" + sim_shown(rule->reply) + "\"" + (p.drop ? ", " + std::to_string(p.drop) + " to go" : ""), now);
                continue;
            }
            later(now + rule->after, [this, d, uart, reply = rule->reply, line = rule->line](u64) {
                if (!playing_[d].out) send(uart, reply, line);
            });
        }
        if (p.buffer.size() > 65536) p.buffer.erase(0, p.buffer.size() - 32768);
    }
    if (played) h.shown = h.text.size();  // (that is between the two of them)
    else show(uart, false, now);
    for (const Never& n : never_)
        if (n.uart == uart && h.text.find(n.text, before > n.text.size() ? before - n.text.size() : 0) != std::string::npos) {
            show(uart, true, now);
            say(Said::kBad, n.line, "\"" + sim_shown(n.text) + "\" came, which it never should", now);
            finish(true, now);
            return;
        }
    look(now);
}

bool BoardRun::matched(u64 now) {
    const SimPlan::Op& op = plan_.ops[at_];
    Heard& h = heard_[op.uart];
    const size_t at = h.text.find(op.step.text, h.from);
    if (at == std::string::npos) return false;
    h.from = at + op.step.text.size();
    show(op.uart, true, now);
    say(Said::kGood, op.step.line, "\"" + sim_shown(op.step.text) + "\" came, after " + sim_time_text((now - asked_) / 1'000'000 * 1'000'000), now);
    return true;
}

void BoardRun::step(u64 now) {
    while (!over_) {
        if (expecting_) {
            if (!matched(now)) return;
            expecting_ = waiting_ = false;
            ++turn_, ++at_;
        }
        if (waiting_) return;
        if (at_ >= plan_.ops.size()) return finish(false, now);
        const SimPlan::Op& op = plan_.ops[at_];
        const BoardStep& s = op.step;
        switch (s.kind) {
            case BoardStep::kWait: case BoardStep::kAt: {
                const u64 when = s.kind == BoardStep::kAt ? since_ + s.time : now + s.time;
                if (when < now) say(Said::kDone, s.line, "it is " + sim_time_text(now - since_) + " already", now);
                waiting_ = true;
                later(std::max(when, now), [this](u64) { waiting_ = false, ++at_; });
                return;
            }
            case BoardStep::kExpect:
                expecting_ = waiting_ = true;
                asked_ = now;  // (since when it is waited for)
                later(now + s.time, [this, turn = turn_](u64 at) {
                    if (turn != turn_ || !expecting_) return;
                    const SimPlan::Op& o = plan_.ops[at_];
                    show(o.uart, true, at);
                    say(Said::kBad, o.step.line, "\"" + sim_shown(o.step.text) + "\" did not come within " + sim_time_text(o.step.time), at);
                    finish(true, at);
                });
                break;
            default:
                run(op, now);
                ++at_;
        }
    }
}

void BoardRun::feed(size_t i, size_t row, u64 now) {
    const SimPlan::Op& op = plan_.ops[i];
    const size_t n = op.lines.empty() ? op.rows.size() : op.lines.size();
    if (row >= n) return;
    if (!op.lines.empty()) send(op.uart, op.lines[row] + "\r\n", op.step.line);
    else if (op.step.channel.empty()) level(op.node, op.pin, op.rows[row] != 0, op.step.line);
    else channel(op.node, op.step.channel, op.rows[row], op.step.line);
    later(now + op.step.every, [this, i, row](u64 at) { feed(i, row + 1, at); });
}

void BoardRun::plug(const SimPlan::Op& op, bool in, u64 now) {
    say(Said::kDone, op.step.line, op.step.what + (in ? " plugged in" : " unplugged"), now);
    if (op.device >= 0) {
        playing_[static_cast<size_t>(op.device)] = {{}, 0, !in};
        return;
    }
    actions_.push_back({.kind = SimAction::kPlug, .line = op.step.line, .node = op.node, .high = in, .text = {}});
}

void BoardRun::run(const SimPlan::Op& op, u64 now) {
    const BoardStep& s = op.step;
    const bool lasts = s.time > 0;
    const std::string how_long = lasts && s.kind != BoardStep::kBrownout ? " for " + sim_time_text(s.time) : "";
    switch (s.kind) {
        case BoardStep::kPress: case BoardStep::kRelease: {
            const bool down = s.kind == BoardStep::kPress;
            say(Said::kDone, s.line, s.what + (down ? " pressed" : " released") + how_long, now);
            level(op.node, op.pin, down != op.active_low, s.line);
            if (lasts) later(now + s.time, [this, n = op.node, p = op.pin, h = down == op.active_low, l = s.line](u64) { level(n, p, h, l); });
            break;
        }
        case BoardStep::kSet:
            if (s.channel.empty()) {
                // (high and low are the pin's; on and off what it means.)
                const bool meant = s.text == "on" || s.text == "off";
                say(Said::kDone, s.line, s.what + " " + s.text, now);
                level(op.node, op.pin, meant ? (s.text == "on") != op.active_low : s.high, s.line);
                break;
            }
            say(Said::kDone, s.line, std::string(str_trim(s.said)), now);
            channel(op.node, s.channel, s.value, s.line);
            break;
        case BoardStep::kRegister:
            say(Said::kDone, s.line, std::string(str_trim(s.said)), now);
            actions_.push_back({.kind = SimAction::kRegister, .line = s.line, .node = op.node, .text = s.bytes, .at = s.at});
            break;
        case BoardStep::kWrite:
            say(Said::kDone, s.line, s.what + " = " + hex(static_cast<u64>(s.value)), now);
            actions_.push_back({.kind = SimAction::kWrite, .line = s.line, .text = {}, .value = s.value, .at = op.at});
            break;
        case BoardStep::kFeed:
            say(Said::kDone, s.line, s.what + (s.channel.empty() ? "" : " " + s.channel) + ": " + std::to_string(std::max(op.rows.size(), op.lines.size())) + (op.lines.empty() ? " values from " : " lines from ") + s.text, now);
            feed(static_cast<size_t>(&op - plan_.ops.data()), 0, now);
            break;
        case BoardStep::kSend:
            say(Said::kDone, s.line, s.what + " gets \"" + sim_shown(s.text) + "\"", now);
            send(op.uart, s.text, s.line);
            break;
        case BoardStep::kDrop:
            say(Said::kDone, s.line, s.what + ": the next " + (s.count == 1 ? std::string("reply") : std::to_string(s.count) + " replies") + " dropped", now);
            if (op.device >= 0) playing_[static_cast<size_t>(op.device)].drop += s.count;
            else actions_.push_back({.kind = SimAction::kDrop, .line = s.line, .node = op.node, .text = {}, .count = s.count});
            break;
        case BoardStep::kUnplug: case BoardStep::kPlug:
            plug(op, s.kind == BoardStep::kPlug, now);
            if (lasts) later(now + s.time, [this, &op](u64 at) { plug(op, true, at); });
            break;
        case BoardStep::kStickPin:
            say(Said::kDone, s.line, s.what + " stuck " + (s.high ? "high" : "low") + how_long, now);
            stick(op.node, op.pin, s.high, s.line);
            if (lasts)
                later(now + s.time, [this, &op](u64 at) {
                    say(Said::kDone, op.step.line, op.step.what + " free again", at);
                    stick(op.node, op.pin, std::nullopt, op.step.line);
                });
            break;
        case BoardStep::kFreePin:
            say(Said::kDone, s.line, s.what + " free again", now);
            stick(op.node, op.pin, std::nullopt, s.line);
            break;
        case BoardStep::kStickBit: case BoardStep::kFreeBit: {
            const std::string name = "bit " + std::to_string(s.bit) + " of " + s.what;
            const auto act = [this, &op](SimAction::Kind k) { actions_.push_back({.kind = k, .line = op.step.line, .high = op.step.high, .text = {}, .at = op.at, .bit = op.bit}); };
            if (s.kind == BoardStep::kFreeBit) {
                say(Said::kDone, s.line, name + " free again", now);
                act(SimAction::kFree);
                break;
            }
            say(Said::kDone, s.line, name + " stuck " + (s.high ? "high" : "low") + how_long, now);
            act(SimAction::kStick);
            if (lasts)
                later(now + s.time, [this, act, name, line = s.line](u64 at) {
                    say(Said::kDone, line, name + " free again", at);
                    act(SimAction::kFree);
                });
            break;
        }
        case BoardStep::kFreeAll: {
            say(Said::kDone, s.line, "nothing is stuck", now);
            for (auto& [pin, l] : pins_)
                if (l.stuck) stick(pin.first, pin.second, std::nullopt, s.line);
            // (Bits by the lines that stuck them; freeing one that is free does nothing.)
            for (const SimPlan::Op& o : plan_.ops) {
                if (&o == &op) break;
                if (o.step.kind == BoardStep::kStickBit) actions_.push_back({.kind = SimAction::kFree, .line = s.line, .text = {}, .at = o.at, .bit = o.bit});
            }
            break;
        }
        case BoardStep::kBrownout:
            say(Said::kDone, s.line, "brown-out: the supply is gone for " + sim_time_text(s.time), now);
            if (powered_) actions_.push_back({.kind = SimAction::kPowerOff, .line = s.line, .text = {}});
            powered_ = false;
            // (What was printed before is not what an `expect` after it is about.)
            for (Heard& h : heard_) h.from = h.text.size();
            for (Playing& p : playing_) p.buffer.clear();
            waiting_ = true;
            later(now + s.time, [this, line = s.line](u64 at) {
                say(Said::kDone, line, "the supply is back: the board starts again", at);
                powered_ = true, waiting_ = false;
                actions_.push_back({.kind = SimAction::kPowerOn, .line = line, .text = {}});
                for (const auto& [pin, l] : pins_) actions_.push_back({.kind = SimAction::kPin, .line = line, .node = pin.first, .pin = pin.second, .high = l.stuck.value_or(l.high), .text = {}});
                // (What a sensor measures is still there, though its model has forgotten it.)
                for (const auto& [of, value] : channels_) actions_.push_back({.kind = SimAction::kChannel, .line = line, .node = of.first, .text = of.second, .value = value});
            });
            break;
        case BoardStep::kNever: never_.push_back({op.uart, s.text, s.line}); break;
        case BoardStep::kMonitor:
            say(Said::kDone, s.line, "monitor: " + s.text, now);
            actions_.push_back({.kind = SimAction::kMonitor, .line = s.line, .text = s.text});
            break;
        case BoardStep::kWait: case BoardStep::kAt: case BoardStep::kExpect: break;
    }
}

}  // namespace blit

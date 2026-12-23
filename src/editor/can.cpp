// CAN frames and DBC files (can.hpp).

#include "can.hpp"
#include "strutil.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace blit {

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

// The words of a line, a quoted string one word (its quotes off).
std::vector<std::string> words(std::string_view l) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < l.size()) {
        while (i < l.size() && (l[i] == ' ' || l[i] == '\t')) ++i;
        if (i >= l.size()) break;
        if (l[i] == '"') {
            const size_t end = l.find('"', i + 1);
            out.emplace_back(l.substr(i + 1, (end == std::string_view::npos ? l.size() : end) - i - 1));
            i = end == std::string_view::npos ? l.size() : end + 1;
            continue;
        }
        const size_t s = i;
        while (i < l.size() && l[i] != ' ' && l[i] != '\t') ++i;
        out.emplace_back(l.substr(s, i - s));
    }
    return out;
}

int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool hex_u32(std::string_view s, u32* out) {
    if (s.empty() || s.size() > 8) return false;
    u32 v = 0;
    for (const char c : s) {
        const int h = hexval(c);
        if (h < 0) return false;
        v = v << 4 | static_cast<u32>(h);
    }
    *out = v;
    return true;
}

bool hex_bytes(std::string_view s, std::string* out) {
    if (s.size() % 2) return false;
    for (size_t i = 0; i < s.size(); i += 2) {
        const int a = hexval(s[i]), b = hexval(s[i + 1]);
        if (a < 0 || b < 0) return false;
        *out += static_cast<char>(a << 4 | b);
    }
    return true;
}

std::string number_text(double v) {
    char b[48];
    if (v == std::floor(v) && std::fabs(v) < 1e15) std::snprintf(b, sizeof b, "%.0f", v);
    else std::snprintf(b, sizeof b, "%.6g", v);
    return b;
}

std::string vcd_code(size_t n) {
    std::string out;
    do {
        out += static_cast<char>(33 + n % 94);
        n /= 94;
    } while (n);
    return out;
}

}  // namespace

const DbcMessage* Dbc::find(u32 id, bool extended) const {
    for (const DbcMessage& m : messages)
        if (m.id == id && m.extended == extended) return &m;
    return nullptr;
}

Dbc dbc_read(std::string_view text, std::vector<std::string>* errors) {
    Dbc dbc;
    DbcMessage* cur = nullptr;
    int line_no = 0;
    for (size_t at = 0; at <= text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view l = trim(text.substr(at, nl - at));
        at = nl + 1;
        ++line_no;
        auto err = [&](const std::string& w) { errors->push_back("line " + std::to_string(line_no) + ": " + w); };
        if (l.starts_with("BO_ ")) {
            // BO_ 291 EngineData: 8 ECU
            const std::vector<std::string> w = words(l);
            if (w.size() < 4) {
                err("a message with fewer than its id, name and length");
                cur = nullptr;
                continue;
            }
            DbcMessage m;
            const u64 raw = std::strtoull(w[1].c_str(), nullptr, 10);
            m.extended = raw & 0x80000000u;
            m.id = static_cast<u32>(raw & 0x1FFFFFFFu);
            m.name = w[2];
            if (m.name.ends_with(':')) m.name.pop_back();
            m.length = static_cast<u32>(std::atoi(w[3].c_str()));
            if (w.size() > 4) m.sender = w[4];
            dbc.messages.push_back(std::move(m));
            cur = &dbc.messages.back();
        } else if (l.starts_with("SG_ ")) {
            if (!cur) {
                err("a signal outside a message");
                continue;
            }
            // SG_ Name [M|mN] : start|len@order sign (factor,offset) [min|max] "unit" receivers
            const size_t colon = l.find(" : ");
            if (colon == std::string_view::npos) {
                err("a signal with no ':'");
                continue;
            }
            const std::vector<std::string> head = words(l.substr(4, colon - 4));
            DbcSignal s;
            if (head.empty()) continue;
            s.name = head[0];
            if (head.size() > 1) {
                if (head[1] == "M") s.multiplexer = true;
                else if (head[1].size() > 1 && head[1][0] == 'm') s.mux = std::atoi(head[1].c_str() + 1);
            }
            const std::string_view rest = trim(l.substr(colon + 3));
            unsigned start = 0, len = 0;
            char order = 0, sign = 0;
            double f = 1, o = 0, lo = 0, hi = 0;
            if (std::sscanf(std::string(rest).c_str(), "%u|%u@%c%c (%lf,%lf) [%lf|%lf]", &start, &len, &order, &sign, &f, &o, &lo, &hi) < 6 || len == 0 || len > 64) {
                err("signal " + s.name + ": not START|LENGTH@ORDER± (FACTOR,OFFSET)");
                continue;
            }
            s.start = start, s.length = len, s.intel = order == '1', s.is_signed = sign == '-', s.factor = f, s.offset = o, s.min = lo, s.max = hi;
            if (const size_t q = rest.find('"'); q != std::string_view::npos) {
                const size_t q2 = rest.find('"', q + 1);
                if (q2 != std::string_view::npos) {
                    s.unit = std::string(rest.substr(q + 1, q2 - q - 1));
                    // The nodes that read it, after the unit: "ECU1,Dash" or "ECU1 Dash".
                    std::string_view rx = rest.substr(q2 + 1);
                    while (!rx.empty()) {
                        const size_t e = rx.find_first_of(", \t");
                        const std::string_view n = rx.substr(0, e);
                        if (!n.empty() && n != "Vector__XXX") s.receivers.emplace_back(n);
                        if (e == std::string_view::npos) break;
                        rx.remove_prefix(e + 1);
                    }
                }
            }
            cur->signals.push_back(std::move(s));
        } else if (l.starts_with("VAL_ ")) {
            // VAL_ 291 Gear 0 "Park" 1 "Reverse" ;
            const std::vector<std::string> w = words(l);
            if (w.size() < 3) continue;
            const u64 raw = std::strtoull(w[1].c_str(), nullptr, 10);
            for (DbcMessage& m : dbc.messages)
                if (m.id == static_cast<u32>(raw & 0x1FFFFFFFu) && m.extended == static_cast<bool>(raw & 0x80000000u))
                    for (DbcSignal& s : m.signals)
                        if (s.name == w[2])
                            for (size_t k = 3; k + 1 < w.size(); k += 2) s.values[std::strtoll(w[k].c_str(), nullptr, 10)] = w[k + 1];
        } else if (!l.empty()) {
            cur = nullptr;  // (a message's signals end at the next statement)
        }
    }
    return dbc;
}

std::vector<SeqMessage> can_sequence(const std::vector<CanFrame>& frames, const Dbc& dbc, std::vector<std::string>* participants) {
    std::vector<SeqMessage> out;
    std::vector<std::string> seen;
    auto meet = [&](const std::string& n) {
        if (std::find(seen.begin(), seen.end(), n) == seen.end()) seen.push_back(n);
    };
    for (const CanFrame& f : frames) {
        if (f.remote) continue;
        const DbcMessage* m = dbc.find(f.id, f.extended);
        std::string text;
        std::vector<std::string> to;
        std::string from = m && !m->sender.empty() && m->sender != "Vector__XXX" ? m->sender : std::string("?");
        if (m) {
            text = m->name;
            std::string values;
            for (const CanValue& v : can_decode(*m, f.data)) values += (values.empty() ? " " : ", ") + v.name + "=" + v.text;
            text += values;
            for (const DbcSignal& s : m->signals)
                for (const std::string& r : s.receivers)
                    if (r != from && std::find(to.begin(), to.end(), r) == to.end()) to.push_back(r);
        } else {
            text = can_id_text(f.id, f.extended) + " [" + std::to_string(f.data.size()) + "]";
            static const char kHex[] = "0123456789ABCDEF";
            for (const char c : f.data) text += ' ', text += kHex[static_cast<u8>(c) >> 4], text += kHex[static_cast<u8>(c) & 15];
        }
        if (to.empty()) to.push_back(f.iface.empty() ? std::string("bus") : f.iface);
        meet(from);
        const u64 ns = f.time > 0 ? static_cast<u64>(f.time * 1e9) : 0;
        for (const std::string& r : to) {
            meet(r);
            out.push_back({ns, from, r, text, kSeqAsync});
        }
    }
    if (participants) *participants = std::move(seen);
    return out;
}

std::string can_id_text(u32 id, bool extended) {
    char b[16];
    std::snprintf(b, sizeof b, extended ? "%08X" : "%03X", id);
    return b;
}

bool can_frame_read(std::string_view line, CanFrame* out) {
    std::string_view l = trim(line);
    *out = CanFrame{};
    if (l.starts_with('(')) {  // candump -L: (time) iface ID#DATA
        const size_t close = l.find(')');
        if (close == std::string_view::npos) return false;
        out->time = std::atof(std::string(l.substr(1, close - 1)).c_str());
        const std::vector<std::string> w = words(l.substr(close + 1));
        if (w.size() < 2) return false;
        out->iface = w[0];
        const std::string& f = w[1];
        const size_t hash = f.find('#');
        if (hash == std::string::npos || !hex_u32(f.substr(0, hash), &out->id)) return false;
        out->extended = hash == 8;
        std::string data = f.substr(hash + 1);
        if (data.starts_with('#')) out->fd = true, data = data.size() > 2 ? data.substr(2) : std::string();  // (##F: CAN FD's flags)
        if (data.starts_with('R')) return out->remote = true;
        return hex_bytes(data, &out->data);
    }
    if (l.starts_with("Timestamp:")) {  // python-can
        const std::vector<std::string> w = words(l);
        bool data = false;
        for (size_t i = 0; i < w.size(); ++i) {
            if (w[i] == "Timestamp:" && i + 1 < w.size()) out->time = std::atof(w[i + 1].c_str()), ++i;
            else if (w[i] == "ID:" && i + 1 < w.size()) {
                if (!hex_u32(w[i + 1], &out->id)) return false;
                ++i;
            } else if (w[i] == "X") out->extended = true;
            else if (w[i] == "R") out->remote = true;
            else if (w[i] == "F") out->fd = true;
            else if (w[i] == "DL:" && i + 1 < w.size()) data = true, ++i;
            else if (w[i] == "Channel:" && i + 1 < w.size()) out->iface = w[i + 1], data = false, ++i;
            else if (data && w[i].size() == 2 && !hex_bytes(w[i], &out->data)) data = false;
        }
        return true;
    }
    const std::vector<std::string> w = words(l);
    // candump's own: iface ID [N] B1 B2 ...
    if (w.size() >= 3 && w[2].size() >= 3 && w[2].front() == '[' && w[2].back() == ']') {
        out->iface = w[0];
        if (!hex_u32(w[1], &out->id)) return false;
        out->extended = w[1].size() == 8;
        if (w.size() > 3 && w[3] == "remote") return out->remote = true;
        for (size_t i = 3; i < w.size(); ++i)
            if (!hex_bytes(w[i], &out->data)) return false;
        return true;
    }
    // Vector ASC: time channel ID[x] Rx|Tx d DLC bytes...
    if (w.size() >= 6 && (w[3] == "Rx" || w[3] == "Tx") && w[4] == "d") {
        char* end = nullptr;
        out->time = std::strtod(w[0].c_str(), &end);
        if (!end || *end) return false;
        out->iface = "ch" + w[1];
        std::string id = w[2];
        if (id.ends_with('x') || id.ends_with('X')) out->extended = true, id.pop_back();
        if (!hex_u32(id, &out->id)) return false;
        const int n = std::atoi(w[5].c_str());
        for (int i = 0; i < n && 6 + static_cast<size_t>(i) < w.size(); ++i)
            if (!hex_bytes(w[6 + static_cast<size_t>(i)], &out->data)) return false;
        return true;
    }
    return false;
}

u64 can_raw(const DbcSignal& s, std::string_view data) {
    u64 raw = 0;
    auto bit = [&](u32 pos) -> u64 {
        const size_t byte = pos / 8;
        return byte < data.size() ? (static_cast<u8>(data[byte]) >> (pos % 8)) & 1u : 0;
    };
    if (s.intel) {
        for (u32 i = 0; i < s.length; ++i) raw |= bit(s.start + i) << i;
    } else {
        u32 pos = s.start;
        for (u32 i = 0; i < s.length; ++i) {
            raw = raw << 1 | bit(pos);
            pos = pos % 8 == 0 ? pos + 15 : pos - 1;  // (Motorola: down a byte's bits, then the next byte's top)
        }
    }
    return raw;
}

std::vector<CanValue> can_decode(const DbcMessage& m, std::string_view data) {
    std::vector<CanValue> out;
    i64 mux = -1;
    for (const DbcSignal& s : m.signals)
        if (s.multiplexer) mux = static_cast<i64>(can_raw(s, data));
    for (const DbcSignal& s : m.signals) {
        if (s.mux >= 0 && s.mux != mux) continue;
        const u64 raw = can_raw(s, data);
        i64 sraw = static_cast<i64>(raw);
        if (s.is_signed && s.length < 64 && (raw >> (s.length - 1)) & 1) sraw = static_cast<i64>(raw | (~0ull << s.length));
        CanValue v;
        v.name = s.name, v.unit = s.unit;
        v.value = static_cast<double>(s.is_signed ? sraw : static_cast<i64>(raw)) * s.factor + s.offset;
        if (const auto it = s.values.find(s.is_signed ? sraw : static_cast<i64>(raw)); it != s.values.end()) v.text = it->second;
        else v.text = number_text(v.value) + (s.unit.empty() ? "" : " " + s.unit);
        out.push_back(std::move(v));
    }
    return out;
}

CanVcd::CanVcd(const Dbc& dbc) : dbc_(dbc) {
    size_t n = 0;
    id_code_ = vcd_code(n++), len_code_ = vcd_code(n++), data_code_ = vcd_code(n++);
    decls_ = "$scope module can $end\n$var wire 29 " + id_code_ + " id $end\n$var wire 7 " + len_code_ + " length $end\n$var wire 512 " + data_code_ + " data $end\n";
    for (const DbcMessage& m : dbc.messages) {
        if (m.signals.empty()) continue;
        decls_ += "$scope module " + m.name + " $end\n";
        for (const DbcSignal& s : m.signals) {
            const std::string code = vcd_code(n++);
            codes_[{m.id | (m.extended ? 0x80000000u : 0u), s.name}] = code;
            decls_ += "$var real 64 " + code + " " + s.name + " $end\n";
        }
        decls_ += "$upscope $end\n";
    }
    decls_ += "$upscope $end\n";
}

std::string CanVcd::header() const { return "$timescale 1us $end\n" + decls_ + "$enddefinitions $end\n"; }

std::string CanVcd::frame(const CanFrame& f) {
    if (t0_ < 0) t0_ = f.time;
    std::string out = "#" + std::to_string(static_cast<u64>(std::llround(std::max(0.0, f.time - t0_) * 1e6))) + "\n";
    auto bits = [](u64 v, int width) {
        std::string b;
        for (int i = width - 1; i >= 0; --i) b += (v >> i) & 1 ? '1' : '0';
        const size_t one = b.find('1');
        return one == std::string::npos ? std::string("0") : b.substr(one);
    };
    out += "b" + bits(f.id, 29) + " " + id_code_ + "\n";
    out += "b" + bits(f.data.size(), 7) + " " + len_code_ + "\n";
    std::string data;
    for (const char c : f.data)
        for (int i = 7; i >= 0; --i) data += (static_cast<u8>(c) >> i) & 1 ? '1' : '0';
    const size_t one = data.find('1');
    out += "b" + (one == std::string::npos ? std::string("0") : data.substr(one)) + " " + data_code_ + "\n";
    if (const DbcMessage* m = dbc_.find(f.id, f.extended))
        for (const CanValue& v : can_decode(*m, f.data))
            if (const auto it = codes_.find({m->id | (m->extended ? 0x80000000u : 0u), v.name}); it != codes_.end()) {
                char b[48];
                std::snprintf(b, sizeof b, "r%.10g ", v.value);
                out += b + it->second + "\n";
            }
    return out;
}

bool can_python(const std::string& bus, std::string* interface, std::string* channel) {
    const size_t colon = bus.find(':');
    if (colon == std::string::npos) return false;
    *interface = bus.substr(0, colon), *channel = bus.substr(colon + 1);
    return true;
}

std::vector<std::string> can_watch_argv(const std::string& bus) {
    std::string interface, channel;
    if (can_python(bus, &interface, &channel)) return {"python3", "-m", "can.logger", "-i", interface, "-c", channel};
    return {"candump", "-L", bus};
}

std::vector<std::string> can_send_argv(const std::string& bus, const std::string& frame) {
    CanFrame f;
    if (bus.empty() || bus.starts_with('-') || !can_frame_read("(0) x " + frame, &f)) return {};
    std::string interface, channel;
    if (!can_python(bus, &interface, &channel)) return {"cansend", bus, frame};
    std::string bytes;
    char b[16];
    for (const char c : f.data) std::snprintf(b, sizeof b, "%02X", static_cast<u8>(c)), bytes += b;
    std::snprintf(b, sizeof b, "%u", f.id);
    return {"python3", "-c",
            "import can,sys\n"
            "b=can.Bus(interface=sys.argv[1],channel=sys.argv[2])\n"
            "b.send(can.Message(arbitration_id=int(sys.argv[3]),is_extended_id=sys.argv[4]=='1',is_remote_frame=sys.argv[5]=='1',data=bytes.fromhex(sys.argv[6])))\n"
            "b.shutdown()\n",
            interface, channel, b, f.extended ? "1" : "0", f.remote ? "1" : "0", bytes};
}

}  // namespace blit

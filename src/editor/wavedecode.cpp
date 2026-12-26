#include "wavedecode.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <complex>
#include <deque>
#include <map>
#include <numbers>

#include "fft.hpp"
#include "regspace.hpp"
#include "strutil.hpp"
#include "wave.hpp"

namespace blit {

namespace {

std::string hex_of(u64 v, u32 bits) {
    static constexpr char kDigits[] = "0123456789abcdef";
    const u32 n = std::max<u32>(1, (bits + 3) / 4);
    std::string s(n, '0');
    for (u32 i = 0; i < n; ++i) s[n - 1 - i] = kDigits[(v >> (4 * i)) & 15];
    return "0x" + s;
}

// A signal a decoder reads: a lane, or one bit of it.
struct Sig {
    const Lane* lane = nullptr;
    i32 bit = -1;  // (-1: all of it)
    u32 width = 0;
    std::string path;
    bool given() const { return lane != nullptr; }
    u32 bits() const { return bit >= 0 ? 1 : width; }
    std::vector<u64> times() const {
        std::vector<u64> t(lane->size());
        lane->times(0, t);
        return t;
    }
    // 0, 1, or -1 for x or z (a bus: its lowest bit, or the bit named).
    int level(u64 i) const {
        const Bit b = lane->bit(i, bit < 0 ? 0 : static_cast<u32>(bit));
        return b == Bit::k0 ? 0 : b == Bit::k1 ? 1 : -1;
    }
    int at(u64 t) const {
        const u64 i = lane->at(t);
        return i == ~0ull ? -1 : level(i);
    }
    // In force just before t: what a flop clocked at t sees.
    int before(u64 t) const {
        const u64 n = lane->count_before(t);
        return n == 0 ? -1 : level(n - 1);
    }
    bool value_before(u64 t, u64* v) const {
        const u64 n = lane->count_before(t);
        if (n == 0) return false;
        if (bit >= 0) {
            const int l = level(n - 1);
            *v = static_cast<u64>(l);
            return l >= 0;
        }
        const u32 k = std::min<u32>(64, width);
        if (lane->xz(n - 1, 0, k)) return false;
        *v = lane->bits(n - 1, 0, k);
        return true;
    }
    // The same, a byte a lane, as a bus's data (BusAccess::kUnknown: one with an x or z in it).
    std::vector<i32> bytes_before(u64 t) const {
        std::vector<i32> out((width + 7) / 8, BusAccess::kUnknown);
        const u64 n = lane->count_before(t);
        for (u32 b = 0; n && b < out.size(); ++b) {
            const u32 k = std::min<u32>(8, width - b * 8);
            if (!lane->xz(n - 1, b * 8, k)) out[b] = static_cast<i32>(lane->bits(n - 1, b * 8, k));
        }
        return out;
    }
    std::string hex_before(u64 t) const {
        const u64 n = lane->count_before(t);
        if (n == 0) return "x";
        if (bit >= 0) return std::string(1, "01zx"[static_cast<u32>(lane->bit(n - 1, static_cast<u32>(bit)))]);
        if (width <= 64) {
            u64 v = 0;
            if (value_before(t, &v)) return hex_of(v, width);
        }
        // (Wider: a hex digit a nibble, from the top; x where any of its bits is.)
        std::string s;
        for (u32 d = (width + 3) / 4; d-- > 0;) {
            const u32 from = d * 4, k = std::min<u32>(4, width - from);
            s += lane->xz(n - 1, from, k) ? 'x' : "0123456789abcdef"[lane->bits(n - 1, from, k)];
        }
        return "0x" + s;
    }
};

// A signal by its path (or the end of one: one lane's, aliases being one;
// a bit as path[3]).
bool resolve(const Wave& w, std::string_view key, std::string_view spec, bool one_bit, Sig* s, std::string* why) {
    std::string path(spec);
    i32 bit = -1;
    auto lookup = [&](const std::string& p) -> i64 {
        if (const i64 v = w.find(p); v >= 0) return v;
        i64 found = -1;
        for (u32 v = 0; v < w.vars.size(); ++v) {
            // (Most are not it by their own name, without making the path.)
            if (const std::string& own = w.vars[v].name; !p.ends_with(own) && !own.ends_with(p)) continue;
            const std::string full = w.path(v);
            if (full == p || (full.size() > p.size() && full.ends_with(p) && full[full.size() - p.size() - 1] == '.')) {
                if (found >= 0 && w.vars[static_cast<size_t>(found)].lane != w.vars[v].lane) return -2;
                if (found < 0) found = v;
            }
        }
        return found;
    };
    i64 v = lookup(path);
    if (v == -1 && path.ends_with(']')) {
        const size_t open = path.rfind('[');
        if (open != std::string::npos) {
            int b = 0;
            const auto r = std::from_chars(path.data() + open + 1, path.data() + path.size() - 1, b);
            if (r.ec == std::errc() && r.ptr == path.data() + path.size() - 1) {
                v = lookup(path.substr(0, open));
                bit = b;
            }
        }
    }
    if (v == -2) return *why = key.empty() ? "" : std::string(key) + "=" + std::string(spec) + ": more than one signal's path ends so; give more of it", false;
    if (v < 0) return *why = std::string(key) + "=" + std::string(spec) + ": no such signal in the dump", false;
    const WaveVar& var = w.vars[static_cast<size_t>(v)];
    if (var.lane >= w.lanes.size() || w.lanes[var.lane].kind() != LaneKind::kBits)
        return *why = std::string(key) + "=" + std::string(spec) + ": not a signal of bits", false;
    s->lane = &w.lanes[var.lane];
    s->width = s->lane->width();
    s->path = w.path(static_cast<u32>(v));
    if (bit >= 0) {
        // (A bit by its index in the declared range: [7:0]'s [3] is bit 3.)
        const i32 lo = var.ranged ? std::min(var.msb, var.lsb) : 0;
        bit -= lo;
        if (bit < 0 || static_cast<u32>(bit) >= s->width) return *why = std::string(key) + "=" + std::string(spec) + ": no such bit", false;
        s->bit = bit;
    }
    if (one_bit && s->bits() != 1)
        return *why = std::string(key) + "=" + std::string(spec) + " is " + std::to_string(s->width) + " bits wide: name one bit of it (" + std::string(spec) + "[0])", false;
    return true;
}

// The rising edges of a clock (or falling: `rise` false).
std::vector<u64> edges(const Sig& clk, bool rise) {
    std::vector<u64> t = clk.times(), out;
    int was = -1;
    for (u64 i = 0; i < t.size(); ++i) {
        const int l = clk.level(i);
        if (was == (rise ? 0 : 1) && l == (rise ? 1 : 0)) out.push_back(t[i]);
        was = l;
    }
    return out;
}

// A row being written: each value a box until the next, "" idle. Two
// boxes with the same text one after the other are told apart by a space
// after the second (a lane keeps a value it has as no change).
struct Out {
    WaveDecoded d;
    std::string last;
    bool idle = true;
    void put(u64 t, std::string s) {
        if (!s.empty() && s == last && !idle) s += ' ';  // (and the third of a run is as the first: it differs from the second)
        d.lane.add_text(t, s);
        last = s;
        idle = s.empty();
        if (!s.empty()) ++d.count;
    }
    void end(u64 t) {
        if (!idle) put(t, "");
    }
};

std::string leaf(const std::string& path) {
    const size_t dot = path.find_last_of('.');
    return dot == std::string::npos ? path : path.substr(dot + 1);
}

bool need(const WaveDecode& d, std::string_view key, std::string* why) {
    if (!d.get(key).empty()) return true;
    *why = d.protocol + " needs " + std::string(key) + "= (a signal's path)";
    return false;
}

// ---------------------------------------------------------------- UART

bool uart(const Wave& w, const WaveDecode& d, std::vector<WaveDecoded>* out, std::string* why) {
    const std::string key = !d.get("rx").empty() ? "rx" : "tx";
    if (!need(d, key == "rx" && d.get("rx").empty() ? "rx" : key, why)) return false;
    Sig rx;
    if (!resolve(w, key, d.get(key), true, &rx, why)) return false;
    double baud = 0, bits = 8, stop = 1, invert = 0, rate = 0;
    if (!d.num("baud", 0, &baud) || baud <= 0) return *why = "uart needs baud= (bits a second: 115200)", false;
    if (!d.num("bits", 8, &bits) || bits < 5 || bits > 9) return *why = "bits= is 5 to 9", false;
    if (!d.num("stop", 1, &stop) || (stop != 1 && stop != 1.5 && stop != 2)) return *why = "stop= is 1, 1.5 or 2", false;
    d.num("invert", 0, &invert);
    const std::string parity = str_lower(d.get("parity").empty() ? "none" : d.get("parity"));
    if (parity != "none" && parity != "even" && parity != "odd") return *why = "parity= is none, even or odd", false;
    // A bit's length in the dump's time.
    double unit_s = 0;
    if (w.samples) {
        if (!d.num("rate", 0, &rate) || rate <= 0) return *why = "a capture counts samples: give its rate= (samples a second)", false;
        unit_s = 1 / rate;
    } else {
        unit_s = w.unit_mult * std::pow(10.0, w.unit_exp);
    }
    const double bt = 1 / (baud * unit_s);
    if (bt < 2) return *why = "a bit at " + std::to_string(static_cast<u64>(baud)) + " baud is shorter than two of the dump's time units", false;
    constexpr int idle = 1;  // (of the levels as read: the other way up where inverted)
    auto lvl = [&](double t) {
        const int l = rx.at(static_cast<u64>(std::llround(t)));
        return l < 0 ? -1 : (invert != 0 ? 1 - l : l);
    };
    const u32 nb = static_cast<u32>(bits);
    const u32 np = parity == "none" ? 0 : 1;
    Out o;
    o.d.name = "uart:" + leaf(rx.path);
    const std::vector<u64> t = rx.times();
    double free = 0;
    int was = -1;
    for (u64 i = 0; i < t.size(); ++i) {
        if (d.stop.stop_requested()) return *why = "stopped", false;
        const int l0 = rx.level(i);
        const int l = l0 < 0 ? -1 : (invert != 0 ? 1 - l0 : l0);
        const bool start = was == idle && l == 1 - idle;
        was = l;
        if (!start || static_cast<double>(t[i]) < free) continue;
        const double t0 = static_cast<double>(t[i]);
        u64 v = 0;
        bool bad = false;
        u32 ones = 0;
        for (u32 k = 0; k < nb; ++k) {
            const int b = lvl(t0 + bt * (1.5 + k));
            if (b < 0) bad = true;
            if (b == 1) v |= u64{1} << k, ++ones;
        }
        std::string text = bad ? "x" : hex_of(v, nb);
        if (!bad && nb <= 8 && v >= 0x20 && v < 0x7f) text += std::string(" '") + static_cast<char>(v) + "'";
        if (np) {
            const int p = lvl(t0 + bt * (1.5 + nb));
            const bool even = ((ones + (p == 1 ? 1 : 0)) % 2) == 0;
            if (p < 0 || even != (parity == "even")) text += " parity!";
        }
        if (lvl(t0 + bt * (1.5 + nb + np)) != idle) text += " frame!";
        o.put(t[i], text);
        const double end = t0 + bt * (1 + nb + np + stop);
        o.put(static_cast<u64>(std::llround(end)), "");
        free = t0 + bt * (1.5 + nb + np);  // (the next start: after the middle of the stop bit)
    }
    out->push_back(std::move(o.d));
    return true;
}

// ---------------------------------------------------------------- SPI

bool spi(const Wave& w, const WaveDecode& d, std::vector<WaveDecoded>* out, std::string* why) {
    Sig sclk, mosi, miso, cs;
    const std::string clk_key = !d.get("sclk").empty() ? "sclk" : !d.get("sck").empty() ? "sck" : "sclk";
    if (!need(d, clk_key, why)) return false;
    if (!resolve(w, clk_key, d.get(clk_key), true, &sclk, why)) return false;
    if (d.get("mosi").empty() && d.get("miso").empty()) return *why = "spi needs mosi= or miso= (or both)", false;
    if (!d.get("mosi").empty() && !resolve(w, "mosi", d.get("mosi"), true, &mosi, why)) return false;
    if (!d.get("miso").empty() && !resolve(w, "miso", d.get("miso"), true, &miso, why)) return false;
    if (!d.get("cs").empty() && !resolve(w, "cs", d.get("cs"), true, &cs, why)) return false;
    double mode = 0, cpol = 0, cpha = 0, bits = 8, active = 0;
    if (!d.num("mode", 0, &mode) || mode < 0 || mode > 3) return *why = "mode= is 0 to 3", false;
    cpol = static_cast<int>(mode) >> 1, cpha = static_cast<int>(mode) & 1;
    d.num("cpol", cpol, &cpol);
    d.num("cpha", cpha, &cpha);
    if (!d.num("bits", 8, &bits) || bits < 1 || bits > 64) return *why = "bits= is 1 to 64", false;
    d.num("cs_active", 0, &active);
    const bool lsb = str_lower(d.get("order")) == "lsb";
    const bool rise = (cpol != 0) == (cpha != 0);
    const u32 nb = static_cast<u32>(bits);
    Out om, oi;
    om.d.name = "spi:" + (mosi.given() ? leaf(mosi.path) : std::string("mosi"));
    oi.d.name = "spi:" + (miso.given() ? leaf(miso.path) : std::string("miso"));
    const std::vector<u64> ct = sclk.times();
    // Each sample edge: its bit shifted in, while the chip is selected.
    u32 n = 0;
    u64 vm = 0, vi = 0, first = 0, epoch = ~0ull;
    bool xm = false, xi = false;
    int was = -1;
    auto selected = [&](u64 t) { return !cs.given() || cs.at(t) == static_cast<int>(active); };
    // (The chip select's own edges: where it is one bit of a bus, not the other bits'.)
    std::vector<u64> cs_edges;
    if (cs.given()) {
        const std::vector<u64> all = cs.times();
        for (u64 i = 0; i < all.size(); ++i)
            if (i == 0 || cs.level(i) != cs.level(i - 1)) cs_edges.push_back(all[i]);
    }
    // (The last of them at or before t: ~0, none.)
    auto cs_edge = [&](u64 t) { return static_cast<u64>(std::ranges::upper_bound(cs_edges, t) - cs_edges.begin()) - 1; };
    auto finish_at = [&](u64 t) {
        om.end(t);
        oi.end(t);
    };
    for (u64 i = 0; i < ct.size(); ++i) {
        if (d.stop.stop_requested()) return *why = "stopped", false;
        const int l = sclk.level(i);
        const bool edge = was == (rise ? 0 : 1) && l == (rise ? 1 : 0);
        was = l;
        if (!edge) {
            // (The edge after a word's last: where its box ends.)
            if (n == 0 && (!om.idle || !oi.idle) && l >= 0) finish_at(ct[i]);
            continue;
        }
        const u64 t = ct[i];
        const u64 e = cs.given() ? cs_edge(t) : 0;
        if (!selected(t)) {
            n = 0;
            continue;
        }
        if (e != epoch) {
            // (Selected anew: a word begun before is dropped, and the last box ends where the chip was let go.)
            if (epoch != ~0ull && epoch + 1 < cs_edges.size() && cs_edges[epoch + 1] <= t) finish_at(cs_edges[epoch + 1]);
            n = 0;
            epoch = e;
        }
        if (n == 0) {
            first = t;
            vm = vi = 0;
            xm = xi = false;
        }
        const u32 at = lsb ? n : nb - 1 - n;
        if (mosi.given()) {
            const int b = mosi.before(t);
            if (b < 0) xm = true;
            if (b == 1) vm |= u64{1} << at;
        }
        if (miso.given()) {
            const int b = miso.before(t);
            if (b < 0) xi = true;
            if (b == 1) vi |= u64{1} << at;
        }
        if (++n == nb) {
            if (mosi.given()) om.put(first, xm ? "x" : hex_of(vm, nb));
            if (miso.given()) oi.put(first, xi ? "x" : hex_of(vi, nb));
            n = 0;
        }
    }
    if (epoch != ~0ull && epoch + 1 < cs_edges.size()) finish_at(cs_edges[epoch + 1]);
    if (mosi.given()) out->push_back(std::move(om.d));
    if (miso.given()) out->push_back(std::move(oi.d));
    return true;
}

// ---------------------------------------------------------------- I2C

bool i2c(const Wave& w, const WaveDecode& d, std::vector<WaveDecoded>* out, std::string* why) {
    Sig scl, sda;
    if (!need(d, "scl", why) || !need(d, "sda", why)) return false;
    if (!resolve(w, "scl", d.get("scl"), true, &scl, why) || !resolve(w, "sda", d.get("sda"), true, &sda, why)) return false;
    const std::vector<u64> ct = scl.times(), dt = sda.times();
    Out o;
    o.d.name = "i2c:" + leaf(sda.path);
    bool in = false;  // (between a start and a stop)
    u32 n = 0, byte_no = 0;
    u64 v = 0, first = 0, half = 0, last_scl = 0;
    bool x = false;
    size_t a = 0, b = 0;
    int scl_was = -1, sda_was = -1;
    // The two signals' changes in time order (scl's first at a time both change: a start or stop needs scl high already).
    while (a < ct.size() || b < dt.size()) {
        if (d.stop.stop_requested()) return *why = "stopped", false;
        const bool take_scl = b >= dt.size() || (a < ct.size() && ct[a] <= dt[b]);
        if (take_scl) {
            const u64 t = ct[a];
            const int l = scl.level(a++);
            if (last_scl && t > last_scl) half = t - last_scl;
            last_scl = t;
            if (scl_was == 0 && l == 1 && in) {
                const int bit = sda.at(t);
                if (n == 0) first = t, v = 0, x = false;
                if (n < 8) {
                    if (bit < 0) x = true;
                    v = (v << 1) | static_cast<u64>(bit == 1);
                    ++n;
                } else {
                    // The ninth: ACK (low) or NACK.
                    std::string text;
                    if (x) text = "x";
                    else if (byte_no == 0) text = hex_of(v >> 1, 7) + ((v & 1) ? " R" : " W");
                    else text = hex_of(v, 8);
                    text += bit == 0 ? " ACK" : " NACK";
                    o.put(first, text);
                    ++byte_no;
                    n = 0;
                }
            } else if (scl_was == 1 && l == 0 && in && n == 0 && !o.idle && o.last != "S" && o.last != "Sr") {
                o.put(t, "");  // (the byte's box ends with its ACK's clock)
            }
            scl_was = l;
        } else {
            const u64 t = dt[b];
            const int l = sda.level(b++);
            if (scl.at(t) == 1 && sda_was >= 0 && l >= 0 && l != sda_was) {
                if (l == 0) {
                    o.put(t, in ? "Sr" : "S");
                    in = true;
                    n = 0, byte_no = 0;
                } else if (in) {
                    o.put(t, "P");
                    o.put(t + std::max<u64>(1, half), "");
                    in = false;
                    n = 0;
                }
            }
            sda_was = l;
        }
    }
    out->push_back(std::move(o.d));
    return true;
}

// ---------------------------------------------------------------- AXI

// A signal by key=, else prefix + key (or prefix + another name for it): false, and why, if `must`.
bool by_prefix(const Wave& w, const WaveDecode& d, std::string_view key, std::initializer_list<std::string_view> names, bool one_bit, bool must, Sig* s,
               std::string* why) {
    if (!d.get(key).empty()) return resolve(w, key, d.get(key), one_bit, s, why);
    const std::string prefix = d.get("prefix");
    if (!prefix.empty())
        for (std::string_view n : names) {
            std::string ignored;
            if (resolve(w, key, prefix + std::string(n), one_bit, s, &ignored)) return true;
            std::string up = prefix + std::string(n);
            for (size_t i = prefix.size(); i < up.size(); ++i) up[i] = static_cast<char>(std::toupper(static_cast<unsigned char>(up[i])));
            if (resolve(w, key, up, one_bit, s, &ignored)) return true;
        }
    if (!must) return true;
    *why = d.protocol + " needs " + std::string(key) + "= (or prefix= such that " + (prefix.empty() ? "PREFIX" : prefix) + std::string(*names.begin()) + " is a signal)";
    return false;
}

std::string resp_text(u64 r) {
    static constexpr const char* kResp[] = {"OKAY", "EXOKAY", "SLVERR", "DECERR"};
    return kResp[r & 3];
}

bool axis(const Wave& w, const WaveDecode& d, std::vector<WaveDecoded>* out, std::string* why) {
    Sig clk, valid, ready, data, last;
    if (!by_prefix(w, d, "clk", {"aclk", "clk"}, true, false, &clk, why)) return false;
    if (!clk.given()) {
        // (The clock of the stream's scope: a sibling named aclk or clk.)
        const std::string prefix = d.get("prefix");
        const std::string scope = prefix.substr(0, prefix.find_last_of('.') + 1);
        std::string ignored;
        for (std::string_view n : {"aclk", "clk", "ACLK", "CLK"})
            if (resolve(w, "clk", scope + std::string(n), true, &clk, &ignored)) break;
        if (!clk.given()) return *why = "axis needs clk= (the stream's clock)", false;
    }
    if (!by_prefix(w, d, "tvalid", {"tvalid"}, true, true, &valid, why)) return false;
    if (!by_prefix(w, d, "tdata", {"tdata"}, false, true, &data, why)) return false;
    if (!by_prefix(w, d, "tready", {"tready"}, true, false, &ready, why)) return false;
    if (!by_prefix(w, d, "tlast", {"tlast"}, true, false, &last, why)) return false;
    Out o;
    const std::string prefix = d.get("prefix");
    std::string name = prefix.empty() ? leaf(data.path) : leaf(prefix.back() == '_' ? prefix.substr(0, prefix.size() - 1) : prefix);
    o.d.name = "axis:" + name;
    for (const u64 t : edges(clk, true)) {
        if (d.stop.stop_requested()) return *why = "stopped", false;
        const bool beat = valid.before(t) == 1 && (!ready.given() || ready.before(t) == 1);
        if (!beat) {
            o.end(t);
            continue;
        }
        std::string text = data.hex_before(t);
        if (last.given() && last.before(t) == 1) text += " last";
        o.put(t, text);
    }
    out->push_back(std::move(o.d));
    return true;
}

// The clock of a bus: clk=, one named with its prefix, else one of these in its scope.
bool bus_clock(const Wave& w, const WaveDecode& d, std::initializer_list<std::string_view> names, Sig* clk, std::string* why) {
    if (!by_prefix(w, d, "clk", {"aclk", "clk", "clk_i"}, true, false, clk, why)) return false;
    if (clk->given()) return true;
    const std::string prefix = d.get("prefix");
    const std::string scope = prefix.substr(0, prefix.find_last_of('.') + 1);
    std::string ignored;
    for (std::string_view n : names)
        if (resolve(w, "clk", scope + std::string(n), true, clk, &ignored)) return true;
    return *why = d.protocol + " needs clk= (the bus's clock)", false;
}

// A transfer on a bus of registers, a beat each: what it is said as by its
// address, and what it was, to be said by its registers.
struct Beat {
    u64 t = 0;
    bool placed = false;  // (its address is known)
    std::string plain, tail;  // ("W 0x010 0xdeadbeef"; " SLVERR")
    BusAccess a;
};

// The peripheral regs= names (null: all of them), or the address the bus
// starts at, and whether it names any.
bool bus_registers(const WaveDecode& d, const RegSpace* regs, const SvdPeripheral** port, u64* base, bool* on, std::string* why) {
    const std::string want = d.get("regs");
    *on = !want.empty() && regs && !regs->empty();
    if (!*on || str_lower(want) == "all") return true;
    if (want[0] >= '0' && want[0] <= '9') {
        char* end = nullptr;
        *base = std::strtoull(want.c_str(), &end, 0);
        if (*end) *why = "regs=" + want + ": not an address";
        return !*end;
    }
    *port = regs->peripheral(want);
    if (!*port) *why = "regs=" + want + ": no such peripheral in the project's register maps (regs=all: the bus has the system's addresses)";
    return *port != nullptr;
}

// A bus's beats, in the order of time, as its two rows: each a box from its
// clock edge to the next.
bool bus_rows(const WaveDecode& d, const std::string& name, const std::vector<u64>& edge, std::vector<Beat> beats, bool writes, bool reads, const RegSpace* regs,
              std::vector<WaveDecoded>* out, std::string* why) {
    const SvdPeripheral* port = nullptr;
    bool named = false;
    u64 base = 0;
    if (!bus_registers(d, regs, &port, &base, &named, why)) return false;
    std::ranges::stable_sort(beats, {}, &Beat::t);
    Out row[2];
    row[0].d.name = name + (name.find(':') == std::string::npos ? ":write" : ".write");
    row[1].d.name = name + (name.find(':') == std::string::npos ? ":read" : ".read");
    std::map<const SvdRegister*, u64> seen;
    u64 due[2] = {~0ull, ~0ull};  // (when the box on show ends)
    for (Beat& b : beats) {
        if (d.stop.stop_requested()) return *why = "stopped", false;
        Out& o = row[b.a.write ? 0 : 1];
        b.a.address += base;
        u64& ends = due[b.a.write ? 0 : 1];
        std::string text = b.plain;
        if (named && b.placed)
            if (const std::string words = bus_words(*regs, port, b.a, &seen); !words.empty()) text = std::string(b.a.write ? "W " : "R ") + words;
        if (ends < b.t) o.end(ends);
        o.put(b.t, text + b.tail);
        const auto next = std::ranges::upper_bound(edge, b.t);
        ends = next == edge.end() ? ~0ull : *next;
    }
    for (int k = 0; k < 2; ++k)
        if (due[k] != ~0ull) row[k].end(due[k]);
    if (writes) out->push_back(std::move(row[0].d));
    if (reads) out->push_back(std::move(row[1].d));
    return true;
}

std::string bus_name(const WaveDecode& d) {
    const std::string prefix = d.get("prefix");
    const std::string own = prefix.substr(0, prefix.find_last_not_of("_.") + 1);
    return own.empty() ? d.protocol : d.protocol + ":" + leaf(own);
}

bool axi(const Wave& w, const WaveDecode& d, const RegSpace* regs, std::vector<WaveDecoded>* out, std::string* why) {
    if (d.get("prefix").empty() && d.get("awaddr").empty() && d.get("araddr").empty()) return *why = "axi needs prefix= (tb.dut.s_axi_: its signals' paths but for awaddr, wdata, ...)", false;
    Sig clk;
    if (!bus_clock(w, d, {"aclk", "clk", "ACLK", "CLK", "s_axi_aclk", "m_axi_aclk"}, &clk, why)) return false;
    // An address channel: its burst's shape too, where the bus has one (AXI4-Lite has not).
    struct Channel {
        Sig addr, valid, ready, id, len, size, burst;
    } aw, ar;
    Sig wdata, wvalid, wready, wlast, wstrb, bvalid, bready, bresp, rdata, rvalid, rready, rresp, rlast, rid;
    for (auto [key, sig, bit] : {std::tuple{"awaddr", &aw.addr, false}, {"awvalid", &aw.valid, true}, {"awready", &aw.ready, true}, {"awlen", &aw.len, false},
                                 {"awsize", &aw.size, false}, {"awburst", &aw.burst, false}, {"wdata", &wdata, false}, {"wstrb", &wstrb, false},
                                 {"wvalid", &wvalid, true}, {"wready", &wready, true}, {"wlast", &wlast, true}, {"bvalid", &bvalid, true},
                                 {"bready", &bready, true}, {"bresp", &bresp, false}, {"araddr", &ar.addr, false}, {"arvalid", &ar.valid, true},
                                 {"arready", &ar.ready, true}, {"arid", &ar.id, false}, {"arlen", &ar.len, false}, {"arsize", &ar.size, false},
                                 {"arburst", &ar.burst, false}, {"rdata", &rdata, false}, {"rvalid", &rvalid, true}, {"rready", &rready, true},
                                 {"rresp", &rresp, false}, {"rlast", &rlast, true}, {"rid", &rid, false}})
        if (!by_prefix(w, d, key, {key}, bit, false, sig, why)) return false;
    const bool writes = aw.addr.given() && aw.valid.given() && wdata.given() && wvalid.given();
    const bool reads = ar.addr.given() && ar.valid.given() && rdata.given() && rvalid.given();
    if (!writes && !reads) return *why = "axi found neither a write channel (awaddr, awvalid, wdata, wvalid) nor a read one (araddr, arvalid, rdata, rvalid)", false;
    auto hs = [](const Sig& v, const Sig& r, u64 t) { return v.before(t) == 1 && (!r.given() || r.before(t) == 1); };
    struct Burst {
        std::string text = "?";
        u64 addr = 0, size = 0, len = 1, kind = 1;
        bool known = false;
        // Where its beat n is.
        u64 at(u64 n) const {
            const u64 aligned = addr & ~(size - 1);
            if (n == 0 || kind == 0) return addr;
            if (kind == 2) {  // (wrapping at a multiple of its own length)
                const u64 round = size * len;
                return addr / round * round + (addr % round + n * size) % round;
            }
            return aligned + n * size;
        }
    };
    auto burst_of = [&](const Channel& c, const Sig& data, u64 t) {
        Burst b;
        b.text = c.addr.hex_before(t);
        b.known = c.addr.value_before(t, &b.addr);
        b.size = std::bit_floor(std::max<u64>(1, data.width / 8));
        if (u64 v = 0; c.size.given() && c.size.value_before(t, &v)) b.size = std::min(b.size, u64{1} << (v & 7));
        if (u64 v = 0; c.len.given() && c.len.value_before(t, &v)) b.len = v + 1;
        if (u64 v = 0; c.burst.given() && c.burst.value_before(t, &v)) b.kind = v & 3;
        return b;
    };
    // A beat's bytes on the bus: the lanes its size takes in from its address on.
    auto place = [](Beat& x, const Burst& b, u64 n) {
        x.placed = b.known;
        const u64 at = b.at(n), wide = std::max<u64>(1, x.a.bytes.size()), base = at & ~(std::bit_ceil(wide) - 1);
        x.a.address = base;
        for (u64 i = 0; i < x.a.bytes.size(); ++i)
            if (base + i < at || base + i >= (at & ~(b.size - 1)) + b.size) x.a.bytes[i] = BusAccess::kIdle;
    };
    std::vector<Beat> beats;
    std::vector<Burst> written;                           // (the write addresses, in order)
    std::vector<std::array<u64, 3>> of;                   // (a write beat: which it is, its burst, its number in it: its address may come after it)
    std::map<u64, std::deque<std::pair<Burst, u64>>> asked;  // (the read addresses not answered yet, by ID, each with its beats so far)
    u64 burst = 0, beat = 0;
    const std::vector<u64> e = edges(clk, true);
    for (const u64 t : e) {
        if (d.stop.stop_requested()) return *why = "stopped", false;
        if (writes) {
            if (hs(aw.valid, aw.ready, t)) written.push_back(burst_of(aw, wdata, t));
            bool now = false;
            if (hs(wvalid, wready, t)) {
                Beat x;
                x.t = t, x.plain = wdata.hex_before(t);
                x.a.write = true, x.a.bytes = wdata.bytes_before(t);
                if (u64 strobes = 0; wstrb.given() && wstrb.value_before(t, &strobes))
                    for (size_t i = 0; i < x.a.bytes.size() && i < 64; ++i)
                        if (!(strobes >> i & 1)) x.a.bytes[i] = BusAccess::kIdle;
                of.push_back({beats.size(), burst, beat});
                beats.push_back(std::move(x));
                now = true;
                if (!wlast.given() || wlast.before(t) == 1) ++burst, beat = 0;
                else ++beat;
            }
            if (u64 r = 0; bvalid.given() && hs(bvalid, bready, t) && bresp.given() && bresp.value_before(t, &r) && r != 0) {
                if (now) {
                    beats.back().tail = "  B " + resp_text(r);
                } else {
                    Beat x;
                    x.t = t, x.plain = "B " + resp_text(r), x.a.write = true;
                    beats.push_back(std::move(x));
                }
            }
        }
        if (reads) {
            u64 id = 0;
            const bool ids = ar.id.given() && rid.given();
            if (hs(ar.valid, ar.ready, t)) {
                if (ids) ar.id.value_before(t, &id);
                asked[id].emplace_back(burst_of(ar, rdata, t), 0);
            }
            if (hs(rvalid, rready, t)) {
                id = 0;
                if (ids) rid.value_before(t, &id);
                auto& queue = asked[id];
                if (queue.empty()) queue.emplace_back(Burst{}, 0), queue.front().first.size = 1;
                auto& [b, n] = queue.front();
                Beat x;
                x.t = t, x.a.bytes = rdata.bytes_before(t);
                x.plain = "R " + (n == 0 ? b.text : std::string("..")) + " " + rdata.hex_before(t);
                if (u64 r = 0; rresp.given() && rresp.value_before(t, &r) && r != 0) x.tail = " " + resp_text(r);
                place(x, b, n++);
                beats.push_back(std::move(x));
                if (!rlast.given() || rlast.before(t) == 1) queue.pop_front();
            }
        }
    }
    for (const auto& [i, b, n] : of) {
        Beat& x = beats[i];
        x.plain = "W " + (n ? std::string("..") : b < written.size() ? written[b].text : std::string("?")) + " " + x.plain;
        if (b < written.size()) place(x, written[b], n);
    }
    return bus_rows(d, bus_name(d), e, std::move(beats), writes, reads, regs, out, why);
}

// ---------------------------------------------------------------- Wishbone

// Classic and registered-feedback cycles (each edge with an ack is a
// transfer), and pipelined ones (a bus with a stall: requests taken while it
// is low, answered in order).
bool wishbone(const Wave& w, const WaveDecode& d, const RegSpace* regs, std::vector<WaveDecoded>* out, std::string* why) {
    if (d.get("prefix").empty() && d.get("adr").empty()) return *why = "wb needs prefix= (tb.dut.wb_: its signals' paths but for adr, stb, ack, ...)", false;
    Sig clk, cyc, stb, we, adr, ack, err, rty, sel, stall, dw, dr;
    if (!bus_clock(w, d, {"clk", "clk_i", "wb_clk_i", "wb_clk", "sys_clk", "clock", "CLK"}, &clk, why)) return false;
    // (OpenCores' names say a direction, a slave's or a master's: which side
    // this is says which of dat_i and dat_o is written.)
    std::string ignored;
    Sig side;
    const std::string prefix = d.get("prefix");
    const bool master = !prefix.empty() && (resolve(w, "stb", prefix + "stb_o", true, &side, &ignored) || resolve(w, "stb", prefix + "STB_O", true, &side, &ignored));
    if (!by_prefix(w, d, "stb", {"stb", "stb_i", "stb_o"}, true, true, &stb, why) || !by_prefix(w, d, "adr", {"adr", "adr_i", "adr_o", "addr", "addr_i", "addr_o"}, false, true, &adr, why) ||
        !by_prefix(w, d, "ack", {"ack", "ack_o", "ack_i"}, true, true, &ack, why))
        return false;
    if (!by_prefix(w, d, "cyc", {"cyc", "cyc_i", "cyc_o"}, true, false, &cyc, why) || !by_prefix(w, d, "we", {"we", "we_i", "we_o"}, true, false, &we, why) ||
        !by_prefix(w, d, "sel", {"sel", "sel_i", "sel_o"}, false, false, &sel, why) || !by_prefix(w, d, "err", {"err", "err_o", "err_i"}, true, false, &err, why) ||
        !by_prefix(w, d, "rty", {"rty", "rty_o", "rty_i"}, true, false, &rty, why) || !by_prefix(w, d, "stall", {"stall", "stall_o", "stall_i"}, true, false, &stall, why) ||
        !by_prefix(w, d, "dat_w", {"dat_w", "dat_mosi", "wdat", "data_w", "dat_m2s", master ? "dat_o" : "dat_i"}, false, false, &dw, why) ||
        !by_prefix(w, d, "dat_r", {"dat_r", "dat_miso", "rdat", "data_r", "dat_s2m", master ? "dat_i" : "dat_o"}, false, false, &dr, why))
        return false;
    if (!dw.given() && !dr.given()) return *why = "wb found no data: dat_w= and dat_r= (or prefix= such that " + prefix + "dat_w or dat_i is a signal)", false;
    // An address counts bytes, or the bus's words (LiteX's, and any whose
    // range leaves the low bits out): addr= says it where its width does not.
    const u32 wide = std::max(dw.given() ? dw.width : 0, dr.given() ? dr.width : 0) / 8;
    const u32 low = static_cast<u32>(std::bit_width(std::max(1u, wide)) - 1);
    const std::string counts = str_lower(d.get("addr"));
    if (!counts.empty() && counts != "word" && counts != "byte") return *why = "addr= is word or byte (what the bus's address counts)", false;
    i32 lsb = 0;
    for (const WaveVar& v : w.vars)
        if (v.lane < w.lanes.size() && &w.lanes[v.lane] == adr.lane && v.ranged) lsb = std::max(lsb, std::min(v.msb, v.lsb));
    const std::vector<u64> e = edges(clk, true);
    // (Nor does its width: words, if a whole word is asked for at an address that is no word's in bytes.)
    const auto odd = [&](u64 t) {
        u64 a = 0, lanes = ~u64{0};
        if (stb.before(t) != 1 || (cyc.given() && cyc.before(t) != 1) || !adr.value_before(t, &a) || !(a & (std::max(1u, wide) - 1))) return false;
        if (sel.given() && !sel.value_before(t, &lanes)) return false;
        const u64 all = (u64{1} << std::min(63u, wide)) - 1;
        return (lanes & all) == all;
    };
    const u32 shift = counts == "byte" ? 0 : counts == "word" ? low : lsb > 0 ? static_cast<u32>(lsb) : adr.width + low == 32 || adr.width + low == 64 || std::ranges::any_of(e, odd) ? low : 0;

    struct Ask {
        bool write = false, known = false;
        u64 address = 0;
        std::string text;
        std::vector<i32> bytes;
        std::string data;
        u64 lanes = ~0ull;
    };
    const auto ask = [&](u64 t) {
        Ask a;
        a.write = we.given() && we.before(t) == 1;
        a.known = adr.value_before(t, &a.address);
        a.address <<= shift;
        a.text = a.known ? hex_of(a.address, adr.width + shift) : adr.hex_before(t);
        if (sel.given()) sel.value_before(t, &a.lanes);
        if (a.write && dw.given()) a.bytes = dw.bytes_before(t), a.data = dw.hex_before(t);
        return a;
    };
    std::deque<Ask> waiting;
    std::vector<Beat> beats;
    for (const u64 t : e) {
        if (d.stop.stop_requested()) return *why = "stopped", false;
        if (cyc.given() && cyc.before(t) != 1) {
            waiting.clear();
            continue;
        }
        const bool strobe = stb.before(t) == 1;
        if (stall.given() && strobe && stall.before(t) != 1) waiting.push_back(ask(t));
        const bool failed = err.given() && err.before(t) == 1, again = rty.given() && rty.before(t) == 1;
        if (ack.before(t) != 1 && !failed && !again) continue;
        Ask a;
        if (!stall.given()) {
            if (!strobe) continue;
            a = ask(t);
        } else {
            if (waiting.empty()) continue;
            a = std::move(waiting.front());
            waiting.pop_front();
        }
        if (!a.write && dr.given()) a.bytes = dr.bytes_before(t), a.data = dr.hex_before(t);
        Beat x;
        x.t = t, x.placed = a.known;
        x.plain = std::string(a.write ? "W " : "R ") + a.text + " " + (a.data.empty() ? "?" : a.data);
        x.tail = failed ? " ERR" : again ? " RTY" : "";
        x.a.write = a.write, x.a.bytes = std::move(a.bytes);
        x.a.address = a.address & ~(std::bit_ceil(std::max<u64>(1, wide)) - 1);
        for (size_t i = 0; i < x.a.bytes.size() && i < 64; ++i)
            if (!(a.lanes >> i & 1)) x.a.bytes[i] = BusAccess::kIdle;
        beats.push_back(std::move(x));
    }
    return bus_rows(d, bus_name(d), e, std::move(beats), dw.given(), dr.given(), regs, out, why);
}

// ---------------------------------------------------------------- guesses

// The variables of the scope `var` is in, then every other, by leaf name.
i64 near(const Wave& w, i64 var, std::initializer_list<std::string_view> names, bool one_bit) {
    auto fits = [&](u32 v) {
        const std::string n = str_lower(w.vars[v].name);
        for (std::string_view want : names)
            if (n == want) return !one_bit || w.vars[v].width == 1;
        return false;
    };
    if (var >= 0 && static_cast<size_t>(var) < w.vars.size())
        for (const u32 v : w.scopes[w.vars[static_cast<size_t>(var)].scope].vars)
            if (fits(v)) return v;
    for (u32 v = 0; v < w.vars.size(); ++v)
        if (fits(v)) return v;
    return -1;
}

// A prefix shared by the signal and its fellows: tb.dut.s_axi_awaddr -> tb.dut.s_axi_.
std::string prefix_of(const Wave& w, i64 var, std::initializer_list<std::string_view> ends) {
    auto try_one = [&](u32 v) -> std::string {
        const std::string p = w.path(v), lp = str_lower(p);
        for (std::string_view e : ends)
            if (lp.ends_with(e)) return p.substr(0, p.size() - e.size());
        return "";
    };
    if (var >= 0 && static_cast<size_t>(var) < w.vars.size())
        if (std::string p = try_one(static_cast<u32>(var)); !p.empty()) return p;
    for (u32 v = 0; v < w.vars.size(); ++v)
        if (std::string p = try_one(v); !p.empty()) return p;
    return "";
}

}  // namespace

std::string WaveDecode::get(std::string_view key) const {
    for (const auto& [k, v] : args)
        if (k == key) return v;
    return "";
}

bool WaveDecode::num(std::string_view key, double dflt, double* out) const {
    std::string s = get(key);
    if (s.empty()) return *out = dflt, true;
    // (115200, 1.5, 1M, 400k, 0x10)
    double mult = 1;
    if (!s.empty() && (s.back() == 'k' || s.back() == 'K')) mult = 1e3, s.pop_back();
    else if (!s.empty() && s.back() == 'M') mult = 1e6, s.pop_back();
    if (s.starts_with("0x")) {
        u64 v = 0;
        const auto r = std::from_chars(s.data() + 2, s.data() + s.size(), v, 16);
        if (r.ec != std::errc() || r.ptr != s.data() + s.size()) return false;
        return *out = static_cast<double>(v) * mult, true;
    }
    double v = 0;
    const auto r = std::from_chars(s.data(), s.data() + s.size(), v);
    if (r.ec != std::errc() || r.ptr != s.data() + s.size()) return false;
    *out = v * mult;
    return true;
}

void WaveDecode::set(std::string_view key, std::string value) {
    for (auto& [k, v] : args)
        if (k == key) {
            v = std::move(value);
            return;
        }
    args.emplace_back(std::string(key), std::move(value));
}

bool wave_decode_parse(std::string_view text, WaveDecode* out, std::string* why) {
    *out = {};
    size_t i = 0;
    auto word = [&]() -> std::string_view {
        while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) ++i;
        const size_t s = i;
        while (i < text.size() && text[i] != ' ' && text[i] != '\t') ++i;
        return text.substr(s, i - s);
    };
    const std::string p = str_lower(word());
    bool known = false;
    for (const WaveProtocol& k : kWaveProtocols) known |= k.word == p;
    if (p == "axi-stream" || p == "axi4-stream" || p == "wishbone") known = true;
    if (!known) {
        *why = p.empty() ? "a protocol first: uart, spi, i2c, axis, axi or wb" : "no decoder for " + p + " (uart, spi, i2c, axis, axi, wb)";
        return false;
    }
    out->protocol = p == "axi-stream" || p == "axi4-stream" ? "axis" : p == "wishbone" ? "wb" : p;
    for (std::string_view w = word(); !w.empty(); w = word()) {
        const size_t eq = w.find('=');
        if (eq == std::string_view::npos || eq == 0) return *why = std::string(w) + ": words after the protocol are key=value", false;
        out->set(str_lower(w.substr(0, eq)), std::string(w.substr(eq + 1)));
    }
    return true;
}

std::string wave_decode_text(const WaveDecode& d) {
    std::string s = d.protocol;
    for (const auto& [k, v] : d.args) s += " " + k + "=" + v;
    return s;
}

std::string wave_decode_guess(const Wave& w, std::string_view protocol, i64 var, const RegSpace* regs) {
    WaveDecode d;
    d.protocol = std::string(protocol);
    auto put = [&](std::string_view key, i64 v) {
        if (v >= 0) d.set(key, w.path(static_cast<u32>(v)));
    };
    if (protocol == "uart") {
        const bool one = var >= 0 && static_cast<size_t>(var) < w.vars.size() && w.vars[static_cast<size_t>(var)].width == 1;
        put("rx", one ? var : near(w, var, {"rx", "tx", "uart_rx", "uart_tx", "rxd", "txd", "serial_out", "serial_in"}, true));
        d.set("baud", "115200");
        if (w.samples) d.set("rate", "100M");
    } else if (protocol == "spi") {
        put("sclk", near(w, var, {"sclk", "sck", "spi_clk", "spi_sck", "clk_spi", "sclk_o"}, true));
        put("mosi", near(w, var, {"mosi", "copi", "sdo", "spi_mosi", "mosi_o", "sdi_slave"}, true));
        put("miso", near(w, var, {"miso", "cipo", "sdi", "spi_miso", "miso_i"}, true));
        put("cs", near(w, var, {"cs", "cs_n", "csn", "ss", "ss_n", "ssn", "nss", "spi_cs", "cs_o"}, true));
        d.set("mode", "0");
    } else if (protocol == "i2c") {
        put("scl", near(w, var, {"scl", "i2c_scl", "scl_i", "scl_o", "scl_io"}, true));
        put("sda", near(w, var, {"sda", "i2c_sda", "sda_i", "sda_o", "sda_io"}, true));
    } else if (protocol == "axis") {
        const std::string p = prefix_of(w, var, {"tvalid", "tdata", "tready", "tlast"});
        if (!p.empty()) d.set("prefix", p);
        put("clk", near(w, var, {"aclk", "clk", "axis_aclk", "s_axis_aclk", "m_axis_aclk"}, true));
    } else if (protocol == "axi") {
        const std::string p = prefix_of(w, var, {"awaddr", "awvalid", "wdata", "wvalid", "araddr", "arvalid", "rdata", "rvalid", "bresp", "bvalid"});
        if (!p.empty()) d.set("prefix", p);
        put("clk", near(w, var, {"aclk", "clk", "s_axi_aclk", "m_axi_aclk"}, true));
    } else if (protocol == "wb") {
        const std::string p = prefix_of(w, var, {"cyc", "cyc_i", "cyc_o", "stb", "stb_i", "stb_o", "adr", "adr_i", "adr_o", "ack", "ack_i", "ack_o", "dat_i", "dat_o", "dat_w", "dat_r", "dat_mosi", "dat_miso"});
        if (!p.empty()) d.set("prefix", p);
        put("clk", near(w, var, {"clk", "clk_i", "wb_clk_i", "wb_clk", "sys_clk", "clock"}, true));
    }
    if ((protocol == "axi" || protocol == "wb") && regs && !regs->empty()) {
        // (A bus in the scope of an instance named for a peripheral is its own port.)
        const std::string scopes = "." + str_lower(d.get("prefix"));
        std::string of = "all";
        size_t longest = 0;
        for (const SvdPeripheral& p : regs->svd()->peripherals) {
            const std::string n = str_lower(p.name);
            for (const std::string& scope : {"." + n + ".", ".u_" + n + ".", ".i_" + n + ".", "." + n + "_i."})
                if (n.size() > longest && scopes.find(scope) != std::string::npos) of = p.name, longest = n.size();
        }
        d.set("regs", of);
    }
    return wave_decode_text(d);
}

bool wave_decode_run(const Wave& w, const WaveDecode& d, std::vector<WaveDecoded>* out, std::string* why, const RegSpace* regs) {
    out->clear();
    if (d.protocol == "uart") return uart(w, d, out, why);
    if (d.protocol == "spi") return spi(w, d, out, why);
    if (d.protocol == "i2c") return i2c(w, d, out, why);
    if (d.protocol == "axis") return axis(w, d, out, why);
    if (d.protocol == "axi") return axi(w, d, regs, out, why);
    if (d.protocol == "wb") return wishbone(w, d, regs, out, why);
    *why = "no decoder for " + d.protocol;
    return false;
}

// ---------------------------------------------------------------- spectrum

bool wave_spectrum(const Wave& w, const Lane& lane, bool (*values)(const Lane&, u64, const void*, double*), const void* ctx, u64 t0, u64 t1,
                   WaveSpectrum* out, std::string* why) {
    *out = {};
    if (t1 <= t0) return *why = "no stretch of time to take a spectrum of", false;
    const u64 span = t1 - t0;
    // As many points as changes there are (twice over), a power of two, at
    // most 65536 and at most one a unit of the dump's time.
    const u64 changes = lane.count_through(t1) - std::min(lane.count_through(t1), lane.count_before(t0));
    u64 n = 8;
    while (n < 65536 && n < changes * 2) n *= 2;
    while (n > 8 && n > span) n /= 2;
    if (n < 8 || span < 8) return *why = "fewer than 8 points in the stretch", false;
    std::vector<std::complex<double>> x(n);
    double sum = 0, held = 0;
    bool have = false;
    u64 good = 0;
    for (u64 k = 0; k < n; ++k) {
        const u64 t = t0 + static_cast<u64>(static_cast<double>(span) * static_cast<double>(k) / static_cast<double>(n));
        const u64 i = lane.at(t);
        double v = 0;
        if (i != ~0ull && values(lane, i, ctx, &v)) held = v, have = true, ++good;
        x[k] = have ? held : 0.0;
        sum += x[k].real();
    }
    if (good < 8) return *why = "fewer than 8 points with a value (x, z) in the stretch", false;
    const double mean = sum / static_cast<double>(n);
    double wsum = 0;
    for (u64 k = 0; k < n; ++k) {
        const double hann = 0.5 - 0.5 * std::cos(2 * std::numbers::pi * static_cast<double>(k) / static_cast<double>(n - 1));
        x[k] = (x[k].real() - mean) * hann;
        wsum += hann;
    }
    Fft(n).run(x.data());
    out->per_sample = w.samples;
    const double seconds = w.samples ? static_cast<double>(span) : static_cast<double>(span) * w.unit_mult * std::pow(10.0, w.unit_exp);
    const double fs = static_cast<double>(n) / seconds;
    out->points = n;
    out->peak_db = -1e300;
    for (u64 k = 0; k <= n / 2; ++k) {
        const double mag = std::abs(x[k]) * (k == 0 || k == n / 2 ? 1 : 2) / wsum;
        const double db = mag > 0 ? 20 * std::log10(mag) : -300;
        out->hz.push_back(static_cast<double>(k) * fs / static_cast<double>(n));
        out->db.push_back(std::max(db, -300.0));
        if (k > 0 && db > out->peak_db) out->peak_db = db, out->peak_hz = out->hz.back();
    }
    return true;
}

bool spectrum_tone(std::span<const double> samples, double rate_hz, WaveTone* out, std::string* why) {
    *out = {};
    u64 n = 1;
    while (n * 2 <= samples.size() && n < 65536) n *= 2;
    if (n < 64) return *why = "fewer than 64 evenly spaced samples", false;
    // (The last n: the newest of a capture.)
    samples = samples.subspan(samples.size() - n);
    double mean = 0;
    for (double v : samples) mean += v;
    mean /= static_cast<double>(n);
    // A 7-term Blackman-Harris window: its side lobes 180 dB down, so a tone
    // that is not a whole number of cycles leaks nothing a 20-bit ADC's
    // noise would not hide; its main lobe 8 bins each side.
    static constexpr double kBh[] = {0.27105140069342, 0.43329793923448, 0.21812299954311, 0.06592544638803, 0.01081174209837, 0.00077658482522, 0.00001388721735};
    std::vector<std::complex<double>> x(n);
    double wsum = 0;
    for (u64 k = 0; k < n; ++k) {
        double win = 0;
        for (size_t j = 0; j < std::size(kBh); ++j) win += (j % 2 ? -1 : 1) * kBh[j] * std::cos(2 * std::numbers::pi * static_cast<double>(j * k) / static_cast<double>(n));
        x[k] = (samples[k] - mean) * win;
        wsum += win;
    }
    Fft(n).run(x.data());
    // Each bin's power, one-sided.
    const u64 half = n / 2;
    std::vector<double> p(half + 1);
    for (u64 k = 0; k <= half; ++k) p[k] = std::norm(x[k]) * (k == 0 || k == half ? 1 : 2);
    constexpr u64 kLobe = 8, kDc = 8;  // (bins each side of a tone that are its, under the window; bins next to 0 left out)
    u64 k0 = kDc + 1;
    for (u64 k = kDc + 1; k <= half; ++k)
        if (p[k] > p[k0]) k0 = k;
    // (A tone of fewer cycles than those bins: what is above them is only its leakage.)
    if (*std::max_element(p.begin() + 1, p.begin() + kDc + 1) > p[k0]) return *why = "the tone is too near 0 Hz (fewer than " + std::to_string(kDc + 1) + " cycles in the stretch)", false;
    if (k0 + kLobe > half) return *why = "the tone is too near half the sample rate", false;
    std::vector<u8> taken(half + 1, 0);
    for (u64 k = 0; k <= kDc; ++k) taken[k] = 1;
    auto lobe = [&](u64 c, u8 mark) {
        double sum = 0;
        for (u64 k = c > kLobe ? c - kLobe : 0; k <= std::min(half, c + kLobe); ++k)
            if (!taken[k]) sum += p[k], taken[k] = mark;
        return sum;
    };
    const double fund = lobe(k0, 2);
    double harm = 0;
    for (u64 h = 2; h <= 6; ++h) {
        u64 k = (h * k0) % n;
        if (k > half) k = n - k;
        if (k <= kDc) continue;
        harm += lobe(k, 3);
    }
    double noise = 0, spur = 0;
    for (u64 k = 0; k <= half; ++k) {
        if (taken[k] == 0) noise += p[k];
        if (taken[k] != 2 && k > kDc) spur = std::max(spur, p[k]);
    }
    if (fund <= 0) return *why = "no tone", false;
    auto db = [](double v) { return 10 * std::log10(std::max(v, 1e-300)); };
    out->points = n;
    out->rate_hz = rate_hz;
    // (Its frequency: the lobe's centre of power, finer than a bin.)
    double kw = 0, pw = 0;
    for (u64 k = k0 - kLobe; k <= k0 + kLobe; ++k) kw += static_cast<double>(k) * p[k], pw += p[k];
    out->hz = kw / pw * rate_hz / static_cast<double>(n);
    out->db = db(2 * p[k0]) - 20 * std::log10(wsum);  // (a sine of amplitude 1 at 0 dB: the window's gain taken out)
    out->snr = db(fund) - db(noise);
    out->thd = db(harm) - db(fund);
    out->sinad = db(fund) - db(noise + harm);
    out->sfdr = db(p[k0]) - db(spur);
    out->enob = (out->sinad - 1.76) / 6.02;
    return true;
}

bool wave_tone(const Wave& w, const Lane& lane, bool (*values)(const Lane&, u64, const void*, double*), const void* ctx, u64 t0, u64 t1, WaveTone* out,
               std::string* why) {
    *out = {};
    // The changes in [t0, t1], and the value in force at t0.
    const u64 from = lane.count_before(t0), to = lane.count_through(t1);
    if (to < from + 8) return *why = "fewer than 8 changes in the stretch", false;
    std::vector<u64> times(to - from);
    times.resize(lane.times(from, times));
    // The samples' period: the least gap between changes; each gap a whole
    // number of them (a value that came again is no change in a dump).
    u64 period = ~0ull;
    for (size_t i = 1; i < times.size(); ++i)
        if (times[i] > times[i - 1]) period = std::min(period, times[i] - times[i - 1]);
    if (period == ~0ull || period == 0) return *why = "the changes are all at one time", false;
    std::vector<double> samples;
    double held = 0;
    for (size_t i = 0; i < times.size(); ++i) {
        double v = 0;
        if (!values(lane, from + i, ctx, &v)) return *why = "a value in the stretch is not a number (x, z)", false;
        if (i > 0) {
            const u64 gap = times[i] - times[i - 1];
            const u64 m = (gap + period / 2) / period;
            if (m == 0 || gap * 10 < m * period * 9 || gap * 10 > m * period * 11)
                return *why = "the samples are not evenly spaced (a gap of " + std::to_string(gap) + " beside a period of " + std::to_string(period) + ")", false;
            if (samples.size() + m > (1u << 20)) break;
            for (u64 r = 1; r < m; ++r) samples.push_back(held);
        }
        samples.push_back(v);
        held = v;
    }
    const double unit = w.samples ? 1.0 : w.unit_mult * std::pow(10.0, w.unit_exp);
    return spectrum_tone(samples, 1.0 / (static_cast<double>(period) * unit), out, why);
}


}  // namespace blit

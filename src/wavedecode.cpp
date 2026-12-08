#include "wavedecode.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <complex>
#include <deque>
#include <numbers>

#include "wave.hpp"

namespace blit {

namespace {

std::string lower(std::string_view s) {
    std::string o(s);
    for (char& c : o) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return o;
}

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
    const std::string parity = lower(d.get("parity").empty() ? "none" : d.get("parity"));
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
    const int idle = invert != 0 ? 0 : 1;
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
    const bool lsb = lower(d.get("order")) == "lsb";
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
    auto finish_at = [&](u64 t) {
        om.end(t);
        oi.end(t);
    };
    for (u64 i = 0; i < ct.size(); ++i) {
        const int l = sclk.level(i);
        const bool edge = was == (rise ? 0 : 1) && l == (rise ? 1 : 0);
        was = l;
        if (!edge) {
            // (The edge after a word's last: where its box ends.)
            if (n == 0 && (!om.idle || !oi.idle) && l >= 0) finish_at(ct[i]);
            continue;
        }
        const u64 t = ct[i];
        const u64 e = cs.given() ? cs.lane->at(t) : 0;
        if (!selected(t)) {
            n = 0;
            continue;
        }
        if (e != epoch) {
            // (Selected anew: a word begun before is dropped, and the last box ends where the chip was let go.)
            if (epoch != ~0ull && cs.given()) {
                u64 off = 0;
                if (cs.lane->next_change(cs.lane->time(epoch), &off) && off <= t) finish_at(off);
            }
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
    if (cs.given() && epoch != ~0ull) {
        u64 off = 0;
        if (cs.lane->next_change(cs.lane->time(epoch), &off)) finish_at(off);
    }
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

bool axi(const Wave& w, const WaveDecode& d, std::vector<WaveDecoded>* out, std::string* why) {
    if (d.get("prefix").empty() && d.get("awaddr").empty() && d.get("araddr").empty()) return *why = "axi needs prefix= (tb.dut.s_axi_: its signals' paths but for awaddr, wdata, ...)", false;
    Sig clk;
    if (!by_prefix(w, d, "clk", {"aclk", "clk"}, true, false, &clk, why)) return false;
    if (!clk.given()) {
        const std::string prefix = d.get("prefix");
        const std::string scope = prefix.substr(0, prefix.find_last_of('.') + 1);
        std::string ignored;
        for (std::string_view n : {"aclk", "clk", "ACLK", "CLK", "s_axi_aclk", "m_axi_aclk"})
            if (resolve(w, "clk", scope + std::string(n), true, &clk, &ignored)) break;
        if (!clk.given()) return *why = "axi needs clk= (the bus's clock)", false;
    }
    Sig awaddr, awvalid, awready, wdata, wvalid, wready, wlast, bvalid, bready, bresp, araddr, arvalid, arready, rdata, rvalid, rready, rresp, rlast;
    for (auto [key, sig, bit] : {std::tuple{"awaddr", &awaddr, false}, {"awvalid", &awvalid, true}, {"awready", &awready, true}, {"wdata", &wdata, false},
                                 {"wvalid", &wvalid, true}, {"wready", &wready, true}, {"wlast", &wlast, true}, {"bvalid", &bvalid, true},
                                 {"bready", &bready, true}, {"bresp", &bresp, false}, {"araddr", &araddr, false}, {"arvalid", &arvalid, true},
                                 {"arready", &arready, true}, {"rdata", &rdata, false}, {"rvalid", &rvalid, true}, {"rready", &rready, true},
                                 {"rresp", &rresp, false}, {"rlast", &rlast, true}})
        if (!by_prefix(w, d, key, {key}, bit, false, sig, why)) return false;
    const bool writes = awaddr.given() && awvalid.given() && wdata.given() && wvalid.given();
    const bool reads = araddr.given() && arvalid.given() && rdata.given() && rvalid.given();
    if (!writes && !reads) return *why = "axi found neither a write channel (awaddr, awvalid, wdata, wvalid) nor a read one (araddr, arvalid, rdata, rvalid)", false;
    auto hs = [](const Sig& v, const Sig& r, u64 t) { return v.before(t) == 1 && (!r.given() || r.before(t) == 1); };
    const std::string prefix = d.get("prefix");
    const std::string base = prefix.empty() ? "axi" : "axi:" + leaf(prefix.back() == '_' ? prefix.substr(0, prefix.size() - 1) : prefix);
    Out ow, orr;
    ow.d.name = base + (base == "axi" ? ":write" : ".write");
    orr.d.name = base + (base == "axi" ? ":read" : ".read");
    std::deque<std::string> aw, ar;  // addresses whose data has not come
    std::deque<std::string> wq;      // write data come before its address: its time and text
    bool wfirst = true, rfirst = true;
    std::string wburst, rburst;
    const std::vector<u64> e = edges(clk, true);
    // (Data come before its address is shown once the address comes: kept as text until then.)
    std::vector<std::pair<u64, std::string>> waiting;
    for (const u64 t : e) {
        bool wb = false, rb = false;
        if (writes) {
            if (hs(awvalid, awready, t)) aw.push_back(awaddr.hex_before(t));
            if (hs(wvalid, wready, t)) {
                const bool lastbeat = !wlast.given() || wlast.before(t) == 1;
                std::string addr;
                if (wfirst) {
                    if (!aw.empty()) addr = aw.front(), aw.pop_front();
                    else addr = "?";
                    wburst = addr;
                }
                ow.put(t, "W " + (wfirst ? wburst : std::string("..")) + " " + wdata.hex_before(t));
                wb = true;
                wfirst = lastbeat;
            }
            if (bvalid.given() && hs(bvalid, bready, t)) {
                u64 r = 0;
                if (bresp.given() && bresp.value_before(t, &r) && r != 0) ow.put(t, "B " + resp_text(r)), wb = true;
            }
        }
        if (reads) {
            if (hs(arvalid, arready, t)) ar.push_back(araddr.hex_before(t));
            if (hs(rvalid, rready, t)) {
                const bool lastbeat = !rlast.given() || rlast.before(t) == 1;
                if (rfirst) {
                    rburst = ar.empty() ? "?" : ar.front();
                    if (!ar.empty()) ar.pop_front();
                }
                std::string text = "R " + (rfirst ? rburst : std::string("..")) + " " + rdata.hex_before(t);
                u64 r = 0;
                if (rresp.given() && rresp.value_before(t, &r) && r != 0) text += " " + resp_text(r);
                orr.put(t, text);
                rb = true;
                rfirst = lastbeat;
            }
        }
        if (!wb) ow.end(t);
        if (!rb) orr.end(t);
    }
    (void)wq;
    (void)waiting;
    if (writes) out->push_back(std::move(ow.d));
    if (reads) out->push_back(std::move(orr.d));
    return true;
}

// ---------------------------------------------------------------- guesses

// The variables of the scope `var` is in, then every other, by leaf name.
i64 near(const Wave& w, i64 var, std::initializer_list<std::string_view> names, bool one_bit) {
    auto fits = [&](u32 v) {
        const std::string n = lower(w.vars[v].name);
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
        const std::string p = w.path(v), lp = lower(p);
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
    const std::string p = lower(word());
    bool known = false;
    for (const WaveProtocol& k : kWaveProtocols) known |= k.word == p;
    if (p == "axi-stream" || p == "axi4-stream") known = true;
    if (!known) {
        *why = p.empty() ? "a protocol first: uart, spi, i2c, axis or axi" : "no decoder for " + p + " (uart, spi, i2c, axis, axi)";
        return false;
    }
    out->protocol = p == "axi-stream" || p == "axi4-stream" ? "axis" : p;
    for (std::string_view w = word(); !w.empty(); w = word()) {
        const size_t eq = w.find('=');
        if (eq == std::string_view::npos || eq == 0) return *why = std::string(w) + ": words after the protocol are key=value", false;
        out->set(lower(w.substr(0, eq)), std::string(w.substr(eq + 1)));
    }
    return true;
}

std::string wave_decode_text(const WaveDecode& d) {
    std::string s = d.protocol;
    for (const auto& [k, v] : d.args) s += " " + k + "=" + v;
    return s;
}

std::string wave_decode_guess(const Wave& w, std::string_view protocol, i64 var) {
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
    }
    return wave_decode_text(d);
}

bool wave_decode_run(const Wave& w, const WaveDecode& d, std::vector<WaveDecoded>* out, std::string* why) {
    out->clear();
    if (d.protocol == "uart") return uart(w, d, out, why);
    if (d.protocol == "spi") return spi(w, d, out, why);
    if (d.protocol == "i2c") return i2c(w, d, out, why);
    if (d.protocol == "axis") return axis(w, d, out, why);
    if (d.protocol == "axi") return axi(w, d, out, why);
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
    // (Radix 2, in place.)
    for (u64 i = 1, j = 0; i < n; ++i) {
        u64 bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(x[i], x[j]);
    }
    for (u64 len = 2; len <= n; len <<= 1) {
        const double a = -2 * std::numbers::pi / static_cast<double>(len);
        const std::complex<double> wl(std::cos(a), std::sin(a));
        for (u64 i = 0; i < n; i += len) {
            std::complex<double> wk(1, 0);
            for (u64 j = 0; j < len / 2; ++j) {
                const std::complex<double> u = x[i + j], v = x[i + j + len / 2] * wk;
                x[i + j] = u + v;
                x[i + j + len / 2] = u - v;
                wk *= wl;
            }
        }
    }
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

}  // namespace blit

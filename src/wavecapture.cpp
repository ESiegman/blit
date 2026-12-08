#include "wavecapture.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <map>
#include <vector>

#include "archive.hpp"
#include "common.hpp"

namespace blit {

namespace {

std::string trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '"')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '"')) s.remove_suffix(1);
    return std::string(s);
}

// VCD's identifier codes: '!' to '~', more than one where there are more than 94.
std::string code_of(size_t i) {
    std::string c;
    do {
        c += static_cast<char>('!' + i % 94);
        i /= 94;
    } while (i);
    return c;
}

// A name a VCD can declare: no spaces.
std::string vcd_name(std::string s) {
    for (char& c : s)
        if (c == ' ' || c == '\t' || c == '$') c = '_';
    return s.empty() ? std::string("_") : s;
}

std::string real_text(double v) {
    char buf[40];
    const auto r = std::to_chars(buf, buf + sizeof buf, v);
    return std::string(buf, r.ptr);
}

struct Header {
    std::string out;
    void start(std::string_view scope) {
        out += "$date captured $end\n$version blit capture $end\n$timescale 1ps $end\n$scope module ";
        out += scope;
        out += " $end\n";
    }
    void var(bool real, const std::string& name, const std::string& code) {
        out += real ? "$var real 64 " : "$var wire 1 ";
        out += code + " " + vcd_name(name) + " $end\n";
    }
    void end() { out += "$upscope $end\n$enddefinitions $end\n"; }
};

// "24 MHz", "500 kHz", "1 GHz", "200 Hz", "24000000": in Hz (0: not one).
double rate_of(std::string_view s) {
    std::string t = trim(s);
    double mult = 1;
    auto strip = [&](std::string_view unit, double m) {
        if (t.size() >= unit.size() && t.compare(t.size() - unit.size(), unit.size(), unit) == 0) {
            t = trim(std::string_view(t).substr(0, t.size() - unit.size()));
            mult = m;
            return true;
        }
        return false;
    };
    strip("GHz", 1e9) || strip("MHz", 1e6) || strip("kHz", 1e3) || strip("Hz", 1);
    double v = 0;
    const auto r = std::from_chars(t.data(), t.data() + t.size(), v);
    if (r.ec != std::errc() || v <= 0) return 0;
    return v * mult;
}

}  // namespace

bool is_saleae_csv(std::string_view head) {
    const std::string_view first = head.substr(0, head.find('\n'));
    const std::string f = trim(first.substr(0, first.find(',')));
    return f.starts_with("Time") && f.find("[s]") != std::string::npos && first.find(',') != std::string_view::npos;
}

bool sigrok_to_vcd(std::string zip, std::string* vcd, std::string* why) {
    Archive a;
    if (!archive_read(std::move(zip), "capture.sr", &a, why)) return false;
    auto take = [&](std::string_view path, std::string* out) {
        for (const ArchiveEntry& e : a.entries)
            if (e.path == path) return archive_take(a, e, out, why);
        return false;
    };
    std::string meta;
    if (!take("metadata", &meta)) return *why = why->empty() ? "not a sigrok session (it has no metadata)" : *why, false;
    // The first device's section.
    std::map<std::string, std::string> kv;
    bool in = false, seen = false;
    for (size_t at = 0; at < meta.size();) {
        size_t nl = meta.find('\n', at);
        if (nl == std::string::npos) nl = meta.size();
        const std::string line = trim(std::string_view(meta).substr(at, nl - at));
        at = nl + 1;
        if (line.starts_with("[")) {
            if (in) break;
            in = line.starts_with("[device");
            seen |= in;
            continue;
        }
        if (!in) continue;
        const size_t eq = line.find('=');
        if (eq != std::string::npos) kv[trim(std::string_view(line).substr(0, eq))] = trim(std::string_view(line).substr(eq + 1));
    }
    if (!seen) return *why = "the session's metadata names no device", false;
    const double rate = rate_of(kv["samplerate"]);
    if (rate <= 0) return *why = "the session's metadata gives no samplerate", false;
    const u64 ps = std::max<u64>(1, static_cast<u64>(std::llround(1e12 / rate)));
    int unitsize = 1, probes = 0, analogs = 0;
    std::from_chars(kv["unitsize"].data(), kv["unitsize"].data() + kv["unitsize"].size(), unitsize);
    std::from_chars(kv["total probes"].data(), kv["total probes"].data() + kv["total probes"].size(), probes);
    std::from_chars(kv["total analog"].data(), kv["total analog"].data() + kv["total analog"].size(), analogs);
    const std::string capture = kv.contains("capturefile") ? kv["capturefile"] : "logic-1";
    // The logic samples: its chunks in order (or the one file of an older session).
    std::string logic;
    {
        std::vector<std::pair<int, const ArchiveEntry*>> chunks;
        for (const ArchiveEntry& e : a.entries) {
            if (e.path == capture) chunks.emplace_back(0, &e);
            else if (e.path.starts_with(capture + "-")) {
                int n = 0;
                const std::string_view tail = std::string_view(e.path).substr(capture.size() + 1);
                if (std::from_chars(tail.data(), tail.data() + tail.size(), n).ec == std::errc()) chunks.emplace_back(n, &e);
            }
        }
        std::sort(chunks.begin(), chunks.end(), [](auto& x, auto& y) { return x.first < y.first; });
        for (auto& [n, e] : chunks) {
            std::string part;
            if (!archive_take(a, *e, &part, why)) return false;
            logic += part;
        }
    }
    struct Probe {
        int index;  // (probe1 is bit 0)
        std::string name;
    };
    std::vector<Probe> ps_;
    for (int k = 1; k <= std::max(probes, 64); ++k) {
        const auto it = kv.find("probe" + std::to_string(k));
        if (it != kv.end()) ps_.push_back({k - 1, it->second});
    }
    if (unitsize < 1 || unitsize > 8) return *why = "unitsize " + std::to_string(unitsize) + " is not one blit reads", false;
    // Analog channels: analogN=name, their samples in analog-1-N-M chunks.
    struct Analog {
        int ch;
        std::string name;
        std::string data;
    };
    std::vector<Analog> an;
    for (const auto& [k, v] : kv)
        if (k.starts_with("analog") && k.size() > 6) {
            int ch = 0;
            if (std::from_chars(k.data() + 6, k.data() + k.size(), ch).ec == std::errc()) an.push_back({ch, v, {}});
        }
    for (Analog& c : an) {
        std::vector<std::pair<int, const ArchiveEntry*>> chunks;
        const std::string pre = "analog-1-" + std::to_string(c.ch) + "-";
        for (const ArchiveEntry& e : a.entries)
            if (e.path.starts_with(pre)) {
                int n = 0;
                const std::string_view tail = std::string_view(e.path).substr(pre.size());
                if (std::from_chars(tail.data(), tail.data() + tail.size(), n).ec == std::errc()) chunks.emplace_back(n, &e);
            }
        std::sort(chunks.begin(), chunks.end(), [](auto& x, auto& y) { return x.first < y.first; });
        for (auto& [n, e] : chunks) {
            std::string part;
            if (!archive_take(a, *e, &part, why)) return false;
            c.data += part;
        }
    }
    (void)analogs;
    if (ps_.empty() && an.empty()) return *why = "the session has no channels", false;
    Header h;
    h.start("capture");
    size_t code = 0;
    std::vector<std::string> codes, acodes;
    for (const Probe& p : ps_) h.var(false, p.name, codes.emplace_back(code_of(code++)));
    for (const Analog& c : an) h.var(true, c.name, acodes.emplace_back(code_of(code++)));
    h.end();
    std::string& o = *vcd;
    o = std::move(h.out);
    const u64 n = logic.size() / static_cast<size_t>(unitsize);
    u64 na = 0;
    for (const Analog& c : an) na = std::max<u64>(na, c.data.size() / 4);
    const u64 total = std::max(n, na);
    u64 last = ~0ull;
    std::vector<float> aprev(an.size(), std::nanf(""));
    auto sample = [&](u64 i) {
        u64 v = 0;
        std::memcpy(&v, logic.data() + i * static_cast<size_t>(unitsize), static_cast<size_t>(unitsize));
        return v;
    };
    std::string line;
    for (u64 i = 0; i < total; ++i) {
        const u64 v = i < n ? sample(i) : last;
        line.clear();
        if (i < n && (i == 0 || v != last))
            for (size_t p = 0; p < ps_.size(); ++p) {
                const u64 bit = (v >> ps_[p].index) & 1;
                if (i == 0 || ((last >> ps_[p].index) & 1) != bit) line += (bit ? "1" : "0") + codes[p] + "\n";
            }
        for (size_t c = 0; c < an.size(); ++c)
            if (i < an[c].data.size() / 4) {
                float f = 0;
                std::memcpy(&f, an[c].data.data() + i * 4, 4);
                if (i == 0 || f != aprev[c]) line += "r" + real_text(f) + " " + acodes[c] + "\n", aprev[c] = f;
            }
        if (i < n) last = v;
        if (!line.empty()) o += "#" + std::to_string(i * ps) + "\n" + line;
    }
    o += "#" + std::to_string(total * ps) + "\n";
    return true;
}

bool saleae_to_vcd(std::string_view csv, std::string* vcd, std::string* why) {
    std::vector<std::string_view> lines;
    for (size_t at = 0; at < csv.size();) {
        size_t nl = csv.find('\n', at);
        if (nl == std::string_view::npos) nl = csv.size();
        std::string_view l = csv.substr(at, nl - at);
        if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
        if (!l.empty()) lines.push_back(l);
        at = nl + 1;
    }
    if (lines.empty() || !is_saleae_csv(lines[0])) return *why = "not a Saleae export (its first line is not Time [s],...)", false;
    auto split = [](std::string_view l) {
        std::vector<std::string> f;
        for (size_t at = 0;;) {
            const size_t c = l.find(',', at);
            f.push_back(trim(l.substr(at, c == std::string_view::npos ? std::string_view::npos : c - at)));
            if (c == std::string_view::npos) break;
            at = c + 1;
        }
        return f;
    };
    const std::vector<std::string> names = split(lines[0]);
    const size_t nc = names.size() - 1;
    if (nc == 0) return *why = "the export has no channels", false;
    struct Row {
        double t;
        std::vector<double> v;
    };
    std::vector<Row> rows;
    std::vector<bool> analog(nc, false);
    for (size_t i = 1; i < lines.size(); ++i) {
        const std::vector<std::string> f = split(lines[i]);
        if (f.size() < names.size()) return *why = "line " + std::to_string(i + 1) + " has " + std::to_string(f.size()) + " fields, not " + std::to_string(names.size()), false;
        Row r;
        if (std::from_chars(f[0].data(), f[0].data() + f[0].size(), r.t).ec != std::errc()) return *why = "line " + std::to_string(i + 1) + ": " + f[0] + " is not a time", false;
        for (size_t c = 0; c < nc; ++c) {
            double v = 0;
            if (std::from_chars(f[c + 1].data(), f[c + 1].data() + f[c + 1].size(), v).ec != std::errc())
                return *why = "line " + std::to_string(i + 1) + ": " + f[c + 1] + " is not a level", false;
            if (v != 0 && v != 1) analog[c] = true;
            r.v.push_back(v);
        }
        rows.push_back(std::move(r));
    }
    if (rows.empty()) return *why = "the export has no samples", false;
    const double t0 = rows.front().t;
    Header h;
    h.start("capture");
    for (size_t c = 0; c < nc; ++c) h.var(analog[c], names[c + 1], code_of(c));
    h.end();
    std::string& o = *vcd;
    o = std::move(h.out);
    std::vector<double> prev(nc, std::nan(""));
    u64 last_t = 0;
    for (size_t i = 0; i < rows.size(); ++i) {
        const u64 t = static_cast<u64>(std::max<long long>(0, std::llround((rows[i].t - t0) * 1e12)));
        std::string line;
        for (size_t c = 0; c < nc; ++c) {
            const double v = rows[i].v[c];
            if (i > 0 && v == prev[c]) continue;
            prev[c] = v;
            line += analog[c] ? "r" + real_text(v) + " " + code_of(c) + "\n" : (v != 0 ? "1" : "0") + code_of(c) + "\n";
        }
        if (!line.empty() || i == 0) o += "#" + std::to_string(t) + "\n" + line;
        last_t = t;
    }
    (void)last_t;
    return true;
}

}  // namespace blit

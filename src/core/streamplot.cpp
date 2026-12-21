// The numbers in a device's lines, plotted: see streamplot.hpp.
#include "streamplot.hpp"

#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstring>

namespace blit {

namespace {

bool space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

std::string_view trim(std::string_view s) {
    while (!s.empty() && space(s.front())) s.remove_prefix(1);
    while (!s.empty() && space(s.back())) s.remove_suffix(1);
    return s;
}

bool number(std::string_view s, double* out) {
    s = trim(s);
    if (!s.empty() && s.front() == '+') s.remove_prefix(1);
    if (s.empty()) return false;
    const auto r = std::from_chars(s.data(), s.data() + s.size(), *out);
    return r.ec == std::errc() && r.ptr == s.data() + s.size() && std::isfinite(*out);
}

// A name as a VCD's variable has it: no spaces, nor dots (which part scopes).
std::string name_of(std::string_view s) {
    s = trim(s);
    std::string out(s.substr(0, 64));
    for (char& c : out)
        if (space(c) || c == '.' || static_cast<u8>(c) < 0x20) c = '_';
    return out;
}

void shortest(double v, std::string* out) {
    char buf[32];
    const auto r = std::to_chars(buf, buf + sizeof buf, v);
    out->append(buf, r.ptr);
}

}  // namespace

bool plot_parse(std::string_view line, std::vector<std::pair<std::string, double>>* out) {
    out->clear();
    std::string plain;
    if (line.find('\x1b') != std::string_view::npos) {
        // (ESC [ ... a letter: a colour, the cursor moved; dropped.)
        for (size_t i = 0; i < line.size(); ++i) {
            if (line[i] != '\x1b') {
                plain.push_back(line[i]);
                continue;
            }
            if (i + 1 < line.size() && line[i + 1] == '[') {
                i += 2;
                while (i < line.size() && !(line[i] >= 0x40 && line[i] <= 0x7E)) ++i;
            }
        }
        line = plain;
    }
    line = trim(line);
    if (line.empty()) return false;
    if (line.front() == '>') {
        // Teleplot's: >name:value, >name:time:value (several points ';' apart: the last), a unit after '§', flags after '|'.
        line.remove_prefix(1);
        if (const size_t bar = line.find('|'); bar != std::string_view::npos) line = line.substr(0, bar);
        if (const size_t unit = line.find("\xC2\xA7"); unit != std::string_view::npos) line = line.substr(0, unit);
        const size_t colon = line.find(':');
        if (colon == std::string_view::npos || colon == 0) return false;
        const std::string name = name_of(line.substr(0, colon));
        std::string_view rest = line.substr(colon + 1);
        if (const size_t semi = rest.rfind(';'); semi != std::string_view::npos) rest = rest.substr(semi + 1);
        if (const size_t c2 = rest.rfind(':'); c2 != std::string_view::npos) rest = rest.substr(c2 + 1);
        double v;
        if (name.empty() || !number(rest, &v)) return false;
        out->emplace_back(name, v);
        return true;
    }
    // The Arduino IDE's: numbers apart by spaces, tabs or commas, each
    // alone or after a label and ':' (or '='; a space after either).
    std::vector<std::string_view> tokens;
    size_t i = 0;
    while (i < line.size()) {
        while (i < line.size() && (space(line[i]) || line[i] == ',')) ++i;
        const size_t b = i;
        while (i < line.size() && !space(line[i]) && line[i] != ',') ++i;
        if (i > b) tokens.push_back(line.substr(b, i - b));
    }
    if (tokens.empty() || tokens.size() > 64) return false;
    u32 place = 0;
    for (size_t k = 0; k < tokens.size(); ++k) {
        ++place;
        std::string_view t = tokens[k];
        const size_t sep = t.find_first_of(":=");
        double v;
        if (sep == std::string_view::npos) {
            if (!number(t, &v)) return false;
            out->emplace_back("value" + std::to_string(place), v);
            continue;
        }
        if (sep == 0) return false;
        std::string_view val = t.substr(sep + 1);
        if (val.empty() && k + 1 < tokens.size()) val = tokens[++k];  // ("label: 3")
        if (!number(val, &v)) return false;
        const std::string name = name_of(t.substr(0, sep));
        if (name.empty() || (name[0] >= '0' && name[0] <= '9' && number(name, &v))) return false;  // ("12:30:05": a time, not a label)
        number(val, &v);
        out->emplace_back(name, v);
    }
    return true;
}

StreamPlot::StreamPlot(std::string path, std::string scope, u64 origin_ns) : path_(std::move(path)), scope_(name_of(scope)), origin_(origin_ns) {
    if (scope_.empty()) scope_ = "plot";
    if (origin_) t0_ = origin_, started_ = true;
    if (std::FILE* f = std::fopen(path_.c_str(), "wb")) std::fclose(f);
    else error_ = std::string("cannot write ") + path_ + ": " + std::strerror(errno);
}

StreamPlot::~StreamPlot() {
    if (out_) std::fclose(out_);
}

std::string StreamPlot::id_of(u32 var) const {
    // (VCD's identifiers: letters alone, as many as it takes; none starts as
    // a time's '#' or a keyword's '$' does.)
    static constexpr char kLetters[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
    std::string id;
    u32 n = var;
    do {
        id.push_back(kLetters[n % 52]);
        n /= 52;
    } while (n);
    return id;
}

void StreamPlot::line(std::string_view text, u64 wall_ns) {
    std::vector<std::pair<std::string, double>> parsed;
    {
        std::lock_guard lock(mu_);
        if (!plot_parse(text, &parsed_)) return;
        parsed.swap(parsed_);
    }
    values(parsed, wall_ns);
    std::lock_guard lock(mu_);
    parsed.swap(parsed_);  // (its room kept for the next line)
}

void StreamPlot::restart() {
    std::lock_guard lock(mu_);
    rows_.clear();
    dropped_ = 0;
    started_ = origin_ != 0;  // (from the same origin, where it has one)
    t0_ = origin_;
    write_whole();
}

void StreamPlot::values(const std::vector<std::pair<std::string, double>>& parsed_vals, u64 wall_ns) {
    std::lock_guard lock(mu_);
    const auto& parsed = parsed_vals;
    if (!started_) t0_ = wall_ns, started_ = true;
    Row r;
    r.us = wall_ns > t0_ ? (wall_ns - t0_) / 1000 : 0;
    if (last_us_ != ~0ull && r.us < last_us_) r.us = last_us_;
    bool fresh = false;
    for (const auto& [name0, v] : parsed) {
        const std::string name = name_of(name0);
        u32 var = 0;
        while (var < names_.size() && names_[var] != name) ++var;
        if (var == names_.size()) {
            if (names_.size() >= 256) continue;  // (enough)
            names_.push_back(name);
            fresh = true;
        }
        r.vals.emplace_back(var, v);
    }
    ++lines_;
    rows_.push_back(std::move(r));
    if (rows_.size() > kKept) {
        const size_t drop = kKept / 10;
        rows_.erase(rows_.begin(), rows_.begin() + static_cast<std::ptrdiff_t>(drop));
        dropped_ += drop;
    }
    if (fresh || !out_) {
        write_whole();
        return;
    }
    write_row(rows_.back());
    std::fflush(out_);
    written_.store(true, std::memory_order_release);
}

bool StreamPlot::write_whole() {
    if (out_) std::fclose(out_), out_ = nullptr;
    last_us_ = ~0ull;
    // (Written beside it, then put in its place: the tab reads the new one whole.)
    const std::string tmp = path_ + ".new";
    out_ = std::fopen(tmp.c_str(), "wb");
    if (!out_) {
        error_ = std::string("cannot write ") + tmp + ": " + std::strerror(errno);
        return false;
    }
    // (Its numbers at the top, in no scope: named as the lines name them,
    // the port they come from the tab's name.)
    std::string head = "$version blit plot $end\n$timescale 1us $end\n";
    if (origin_) head += "$comment unix_ns=" + std::to_string(origin_) + " $end\n";  // (its time 0 by the wall clock: the time bus's, vcd_time_origin)
    for (u32 v = 0; v < names_.size(); ++v) head += "$var real 64 " + id_of(v) + " " + names_[v] + " $end\n";
    head += "$enddefinitions $end\n";
    std::fwrite(head.data(), 1, head.size(), out_);
    for (const Row& r : rows_) write_row(r);
    std::fflush(out_);
    if (std::rename(tmp.c_str(), path_.c_str()) != 0) {
        error_ = std::string("cannot write ") + path_ + ": " + std::strerror(errno);
        std::fclose(out_), out_ = nullptr;
        return false;
    }
    written_.store(true, std::memory_order_release);
    return true;
}

void StreamPlot::write_row(const Row& r) {
    std::string s;
    if (r.us != last_us_) {
        s = "#" + std::to_string(r.us) + "\n";
        last_us_ = r.us;
    }
    for (const auto& [var, v] : r.vals) {
        s += 'r';
        shortest(v, &s);
        s += ' ';
        s += id_of(var);
        s += '\n';
    }
    if (out_) std::fwrite(s.data(), 1, s.size(), out_);
}

std::vector<std::string> StreamPlot::names() const {
    std::lock_guard lock(mu_);
    return names_;
}

u64 StreamPlot::lines() const {
    std::lock_guard lock(mu_);
    return lines_;
}

std::string StreamPlot::error() const {
    std::lock_guard lock(mu_);
    return error_;
}

std::string StreamPlot::csv() const {
    std::lock_guard lock(mu_);
    std::string out = "seconds";
    for (const std::string& n : names_) out += "," + n;
    out += "\n";
    std::vector<const double*> at(names_.size());
    for (const Row& r : rows_) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "%.6f", static_cast<double>(r.us) / 1e6);
        out += buf;
        std::fill(at.begin(), at.end(), nullptr);
        for (const auto& [var, v] : r.vals) at[var] = &v;
        for (const double* p : at) {
            out += ',';
            if (p) shortest(*p, &out);
        }
        out += '\n';
    }
    return out;
}

}  // namespace blit

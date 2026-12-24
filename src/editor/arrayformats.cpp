#include "arrayformats.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::string_view kSays = "==blit== ";
constexpr size_t kWorst = 10;

// The formats a page always tells of.
constexpr std::string_view kShown[] = {"f16", "bf16", "e4m3", "e5m2"};

std::string num(double v, int digits = 9) {
    char b[48];
    std::snprintf(b, sizeof b, "%.*g", digits, v);
    return b;
}
std::string percent(u64 part, u64 all) { return num(all ? 100.0 * static_cast<double>(part) / static_cast<double>(all) : 0.0, 3) + "%"; }
std::string share(u64 part, u64 all) { return part ? std::to_string(part) + " (" + percent(part, all) + ")" : "0"; }
std::string decibels(double v) { return std::isinf(v) ? (v > 0 ? "exact" : "-") : num(v, 3) + " dB"; }

double nearest(double v, const NumFormat& f, bool* fits) {
    u64 raw = 0;
    num_encode({true, 0, v}, f, NumRound::kNearest, false, &raw, fits);
    return num_value(raw, f);
}

// The two sums a ratio is made of, the values brought near 1 first (a
// square of 1e200 is no double).
struct Ratio {
    double unit = 1, signal = 0, noise = 0;
    explicit Ratio(const std::vector<double>& full) {
        double most = 0;
        for (const double v : full)
            if (std::isfinite(v)) most = std::max(most, std::fabs(v));
        if (most > 0) unit = std::ldexp(1.0, -std::clamp(std::ilogb(most), -1000, 1000));
    }
    void add(double v, double error) {
        v *= unit, error *= unit;
        signal += v * v, noise += error * error;
    }
    double decibels() const {
        const double inf = std::numeric_limits<double>::infinity();
        return noise == 0 ? inf : signal == 0 ? -inf : 10 * std::log10(signal / noise);
    }
};

// Words as sh would part them, of quotes alone.
std::vector<std::string> words_of(std::string_view s) {
    std::vector<std::string> out;
    std::string w;
    bool in = false;
    char quote = 0;
    for (const char c : s) {
        if (quote ? c == quote : c == '"' || c == '\'') quote = quote ? '\0' : c, in = true;
        else if (!quote && (c == ' ' || c == '\t')) {
            if (in) out.push_back(std::move(w)), w.clear();
            in = false;
        } else w += c, in = true;
    }
    if (in) out.push_back(std::move(w));
    return out;
}

bool float_format(std::string_view s, NumFormat* f, std::string* why) {
    if (num_format_parse(s, f, why) && f->kind == NumFormat::kFloat) return true;
    *why = "\"" + std::string(s) + "\" is no floating-point format: f16, bf16, e4m3, e5m2, e4m3fnuz, e5m2fnuz, f32, f64";
    return false;
}

}  // namespace

bool format_files_parse(std::string_view text, std::vector<FormatFile>* out, std::string* full_type, std::string* why) {
    out->clear(), full_type->clear();
    for (const std::string& w : words_of(text)) {
        const size_t eq = w.find('=');
        if (eq == std::string::npos || eq + 1 == w.size()) return *why = "\"" + w + "\": a format and its file, bf16=result.npy", false;
        if (w.starts_with("dtype=")) {
            *full_type = w.substr(6);
            continue;
        }
        FormatFile f;
        if (!float_format(w.substr(0, eq), &f.format, why)) return false;
        f.path = w.substr(eq + 1);
        out->push_back(std::move(f));
    }
    return true;
}

double format_scale(const std::vector<double>& full, const NumFormat& f) {
    double most = 0;
    for (const double v : full)
        if (std::isfinite(v)) most = std::max(most, std::fabs(v));
    if (most == 0) return 1;
    const double fits = num_float_max(f);
    int k = std::ilogb(fits) - std::ilogb(most) + 1;
    while (std::ldexp(most, k) > fits) --k;
    return std::ldexp(1.0, std::clamp(k, -1000, 1000));
}

FormatLoss format_rounded(const std::vector<double>& full, const NumFormat& f, double scale) {
    FormatLoss r;
    r.scale = scale;
    Ratio ratio(full);
    double sum = 0;
    for (u64 i = 0; i < full.size(); ++i) {
        const double v = full[i];
        if (!std::isfinite(v)) continue;
        ++r.n;
        bool fits = true;
        const double x = v * scale, y = nearest(x, f, &fits), error = std::fabs(y - x);
        if (!fits) ++r.beyond;
        else ++r.nearest;
        if (x != 0 && y == 0) ++r.lost;
        else if (x != 0 && std::fabs(x) < num_float_normal(f)) ++r.subnormal;
        const double steps = error / num_float_step(x, f);
        if (steps > r.worst) r.worst = steps, r.at = i;
        if (v != 0) r.worst_rel = std::max(r.worst_rel, error / std::fabs(x));
        sum += steps;
        ratio.add(v, error / scale);
    }
    r.mean = r.n ? sum / static_cast<double>(r.n) : 0;
    r.snr = ratio.decibels();
    return r;
}

FormatLoss format_computed(const std::vector<double>& full, const std::vector<double>& got, const NumFormat& f) {
    FormatLoss r;
    Ratio ratio(full);
    std::vector<std::pair<double, u64>> worst;  // (a heap: the least of them first)
    double sum = 0;
    u64 summed = 0;
    for (u64 i = 0; i < std::min(full.size(), got.size()); ++i) {
        const double x = full[i], y = got[i];
        if (!std::isfinite(x)) continue;
        ++r.n;
        bool fits = true;
        const double best = nearest(x, f, &fits);
        if (!fits) ++r.beyond;
        double steps = std::numeric_limits<double>::infinity();
        if (std::isfinite(y)) {
            if (y == best) ++r.nearest;
            if (bool in = true; nearest(y, f, &in) != y) ++r.foreign;
            if (x != 0 && y == 0) ++r.lost;
            else if (y != 0 && std::fabs(y) < num_float_normal(f)) ++r.subnormal;
            const double error = std::fabs(y - x);
            steps = error / num_float_step(x, f);
            sum += steps, ++summed;
            if (x != 0) r.worst_rel = std::max(r.worst_rel, error / std::fabs(x));
            ratio.add(x, error);
        } else {
            ++r.broken;
        }
        if (steps <= 0.5) continue;  // (as good as the format can be)
        if (worst.size() == kWorst && steps <= worst.front().first) continue;
        if (worst.size() == kWorst) std::ranges::pop_heap(worst, std::greater<>{}), worst.pop_back();
        worst.emplace_back(steps, i);
        std::ranges::push_heap(worst, std::greater<>{});
    }
    std::ranges::sort(worst, [](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
    for (const auto& w : worst) r.worst_at.push_back(w.second);
    if (!worst.empty()) r.worst = worst[0].first, r.at = worst[0].second;
    r.mean = summed ? sum / static_cast<double>(summed) : 0;
    r.snr = ratio.decibels();
    return r;
}

namespace {

std::string scale_text(double scale) {
    const int k = std::ilogb(scale);
    return " \xC3\x97 2^" + std::to_string(k);
}

void rounding_rows(std::string* md, const std::vector<double>& full, const NumFormat& f) {
    const auto row = [&](const FormatLoss& r) {
        *md += "| " + f.text() + (r.scale == 1 ? "" : scale_text(r.scale)) + " | " + num(num_float_max(f), 6) + " | " + share(r.beyond, r.n) + " | " + share(r.lost, r.n) + " | " + share(r.subnormal, r.n) + " | " +
               num(r.worst_rel, 3) + " | " + decibels(r.snr) + " |\n";
    };
    const FormatLoss r = format_rounded(full, f);
    row(r);
    // (Eight bits are seldom used without a scale for the tensor; the others where they overflow.)
    if (f.bits > 8 && !r.beyond) return;
    if (const double s = format_scale(full, f); s != 1) row(format_rounded(full, f, s));
}

std::string verdict(const FormatResult& x, const FormatLoss& got, const FormatLoss& alone) {
    std::string s = "- **" + x.format.text() + "** (" + x.name + "): ";
    if (got.n && got.nearest == got.n) return s + "every value is the nearest " + x.format.text() + " number to the full one: no better is possible.\n";
    s += percent(got.nearest, got.n) + " of its values are the nearest " + x.format.text() + " numbers";
    if (got.broken) s += "; " + share(got.broken, got.n) + " became NaN or infinite";
    if (std::isfinite(got.worst) && got.worst > 0) s += "; the worst is " + num(got.worst, 3) + " steps off (rounding alone: at most a half)";
    if (std::isfinite(alone.snr) && std::isfinite(got.snr)) {
        const double more = alone.snr - got.snr;
        s += more >= 1 ? "; computing in it lost " + num(more, 3) + " dB more than rounding" : "; its error is no more than rounding's";
    }
    s += ".\n";
    if (got.foreign) s += "  " + share(got.foreign, got.n) + " of them are no " + x.format.text() + " numbers: they were kept, or computed, in a wider format.\n";
    return s;
}

}  // namespace

std::string formats_markdown(const std::string& name, const NumArray& full, const std::vector<FormatResult>& results) {
    std::string md = "# " + name + " in lower precisions\n\n- **Full precision** " + name + ": " + full.what + "\n";
    u64 bad = 0;
    for (const double v : full.v) bad += std::isfinite(v) ? 0 : 1;
    if (bad) md += "- " + std::to_string(bad) + " of its values are NaN or infinite, and left out.\n";
    if (!results.empty()) {
        md += "\n## What was computed\n\n";
        std::string table = "\n| Format | Nearest possible | NaN or infinite | Worst, in steps | At | Mean, in steps | Signal to error | Rounding alone |\n|---|---|---|---|---|---|---|---|\n", worst;
        for (const FormatResult& x : results) {
            if (x.got.v.size() != full.v.size()) {
                md += "- **" + x.format.text() + "** (" + x.name + ") has " + std::to_string(x.got.v.size()) + " values, not " + std::to_string(full.v.size()) + ": not compared.\n";
                continue;
            }
            const FormatLoss got = format_computed(full.v, x.got.v, x.format), alone = format_rounded(full.v, x.format);
            md += verdict(x, got, alone);
            table += "| " + x.format.text() + " | " + share(got.nearest, got.n) + " | " + share(got.broken, got.n) + " | " + (std::isinf(got.worst) ? "-" : num(got.worst, 3)) + " | " + (got.worst_at.empty() ? "" : array_index(full.shape, got.at)) + " | " +
                     num(got.mean, 3) + " | " + decibels(got.snr) + " | " + decibels(alone.snr) + " |\n";
            if (got.worst_at.empty()) continue;
            worst += "### The worst in " + x.format.text() + "\n\n| Index | Full | Computed | Nearest possible | Steps off |\n|---|---|---|---|---|\n";
            for (const u64 i : got.worst_at) {
                bool fits = true;
                const double best = nearest(full.v[i], x.format, &fits);
                worst += "| " + array_index(full.shape, i) + " | " + num(full.v[i]) + " | " + num(x.got.v[i]) + " | " + num(best) + (fits ? "" : " (its largest)") + " | " +
                         (std::isfinite(x.got.v[i]) ? num(std::fabs(x.got.v[i] - full.v[i]) / num_float_step(full.v[i], x.format), 3) : "-") + " |\n";
            }
            worst += "\n";
        }
        md += table + "\n" + worst + "A step is the distance between two numbers of the format, at the full value.\n";
    }
    md += "\n## What rounding alone costs\n\nEach value rounded to the nearest number of the format, and held at its largest.\n\n"
          "| Format | Largest | Beyond it | Lost to 0 | Fewer digits (subnormal) | Worst relative error | Signal to error |\n|---|---|---|---|---|---|---|\n";
    std::vector<NumFormat> formats;
    const auto add = [&](const NumFormat& f) {
        if (std::ranges::find(formats, f) == formats.end()) formats.push_back(f);
    };
    for (const std::string_view s : kShown) {
        NumFormat f;
        std::string why;
        if (num_format_parse(s, &f, &why)) add(f);
    }
    for (const FormatResult& x : results) add(x.format);
    for (const NumFormat& f : formats) rounding_rows(&md, full.v, f);
    return md + "\nA row with \xC3\x97 2^n is of the values scaled by that before they are rounded, as an 8-bit format's tensors usually are.\n";
}

std::string format_file_type(u64 bytes, u64 n, const NumFormat& f) {
    if (n && bytes != n * f.bits / 8) {
        if (bytes == n * 4) return "f4";
        if (bytes == n * 8) return "f8";
    }
    return f.bits == 32 ? "f4" : f.bits == 64 ? "f8" : f.text();
}

// ---- a command run in each format

bool format_run_parse(const std::string& command, const std::string& result, std::string_view formats, FormatRunAsk* out, std::string* why) {
    FormatRunAsk a{std::string(str_trim(command)), std::string(str_trim(result)), {}};
    if (a.command.find("{format}") == std::string::npos) return *why = "Write {format} in the command, where it is told the number format", false;
    if (a.result.empty()) return *why = "Name the file the command writes its result to", false;
    for (const std::string& w : words_of(formats)) {
        FormatRunAsk::One one;
        const size_t eq = w.find('=');
        one.as = eq == std::string::npos ? w : w.substr(eq + 1);
        if (!float_format(w.substr(0, eq), &one.format, why)) return false;
        a.formats.push_back(std::move(one));
    }
    if (a.formats.size() < 2) return *why = "Two formats or more: the full one first (f32 f16 bf16)", false;
    if (a.formats[0].format.bits < 32) return *why = "The first format is the one the others are compared with: f32 or f64", false;
    *out = std::move(a);
    return true;
}

std::string format_run_script(const FormatRunAsk& ask) {
    const auto with = [](std::string s, const std::string& name) {
        for (size_t at = 0; (at = s.find("{format}", at)) != std::string::npos; at += name.size()) s.replace(at, 8, name);
        return s;
    };
    std::string s = "d=\"${XDG_CACHE_HOME:-$HOME/.cache}/blit/formats\"\nrm -rf \"$d\"; mkdir -p \"$d\" || exit 1\n"
                    "f=; put_back() { [ -z \"$f\" ] || [ ! -e \"$d/before\" ] || { rm -f \"$f\"; mv \"$d/before\" \"$f\"; }; }\n"
                    "trap put_back EXIT\ntrap 'exit 143' TERM INT HUP\n"
                    "say() { printf '\\n" + std::string(kSays) + "%s\\n' \"$*\"; }\n";
    for (size_t i = 0; i < ask.formats.size(); ++i) {
        const FormatRunAsk::One& one = ask.formats[i];
        const std::string file = with(ask.result, one.as), n = std::to_string(i);
        // (A name of its own: its ending says how it is read.)
        s += "say run " + n + "\nf=" + sh_word(file) + "; [ ! -e \"$f\" ] || mv \"$f\" \"$d/before\"\n(" + with(ask.command, one.as) + "\n) </dev/null 2>&1; s=$?\n" +
             "[ $s = 0 ] || { say failed " + n + " $s; exit 0; }\n[ -f \"$f\" ] || { say missing " + n + "; exit 0; }\n" +
             "mv \"$f\" \"$d/" + n + "-\"" + sh_word(std::string(path_base(file))) + " || { say missing " + n + "; exit 0; }\nput_back; say result " + n + " \"$d/" + n + "-\"" + sh_word(std::string(path_base(file))) + "\n";
    }
    return s + "say end\n";
}

void FormatRunSaid::line(std::string_view l, const FormatRunAsk& ask) {
    if (!l.starts_with(kSays)) {
        if (!str_trim(l).empty()) last_ = str_trim(l);
        return;
    }
    l.remove_prefix(kSays.size());
    const std::vector<std::string_view> w = str_split(l, ' ');
    if (w.size() < 2) return;
    const size_t i = static_cast<size_t>(std::strtoull(std::string(w[1]).c_str(), nullptr, 10));
    if (i >= ask.formats.size()) return;
    const std::string name = ask.formats[i].as;
    if (w[0] == "run") running = name, last_.clear();
    if (w[0] == "result") files.push_back({ask.formats[i].format, std::string(l.substr(w[0].size() + w[1].size() + 2))});
    if (w[0] == "failed") failed = "The command failed with " + name + (w.size() > 2 ? " (status " + std::string(w[2]) + ")" : "") + (last_.empty() ? "" : ": " + last_);
    if (w[0] == "missing") failed = "With " + name + " the command wrote no file named as given" + (last_.empty() ? "" : ". It said: " + last_);
}

}  // namespace blit

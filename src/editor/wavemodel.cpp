#include "wavemodel.hpp"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <tuple>

#include "strutil.hpp"
#include "wave.hpp"

namespace blit {

namespace {

constexpr double kUnknown = std::numeric_limits<double>::quiet_NaN();
constexpr u64 kMostSamples = 1u << 22;
constexpr u64 kMostDelay = 4096;
constexpr u64 kStopEvery = 4096;  // (samples between two looks at whether to stop)

std::string number(double x, int digits = 4) {
    char b[48];
    std::snprintf(b, sizeof b, "%.*g", std::abs(x) < 1e7 ? std::max(digits, 1 + static_cast<int>(std::log10(std::max(1.0, std::abs(x))))) : digits, x);  // (1201, not 1.2e+03)
    return b;
}

// A signal as it is just before an edge: what a register clocked there takes.
struct Taker {
    const Lane* lane = nullptr;
    WaveFormat f;
    double before(u64 t) const {
        const u64 n = lane->count_before(t);
        double x = 0;
        return n && wave_number(*lane, n - 1, f, &x) ? x : kUnknown;
    }
};

// The one signal a word names.
bool one(const Wave& w, const WaveLine& l, std::string_view key, i64* var, std::string* why) {
    *var = -1;
    std::vector<u32> vars;
    if (!wave_line_vars(w, l, key, &vars, why)) return false;
    if (vars.size() > 1) return *why = std::string(key) + "= is one signal", false;
    if (!vars.empty()) *var = vars[0];
    return true;
}

// How many samples `lag` is behind `lead`, 0 or more: the delay the two
// differ least at, and the mean of the squares there (infinite: none fits).
struct Fit {
    u64 delay = 0;
    double mean = std::numeric_limits<double>::infinity();
};
Fit fit(const std::vector<double>& lead, const std::vector<double>& lag, const std::stop_token& stopping) {
    const u64 n = lag.size(), m = lead.size();
    Fit best;
    // (Over a stretch of the first's from its first sample that is not what
    // it began as: the quiet before says nothing.)
    u64 a = 0;
    while (a < m && (lead[a] == lead[0] || std::isnan(lead[a]))) ++a;
    if (a >= m) a = 0;
    a -= std::min<u64>(a, 1);
    const u64 many = std::min<u64>(4096, m - a);
    for (u64 d = 0; d <= kMostDelay && a + d < n && !stopping.stop_requested(); ++d) {
        double sum = 0;
        u64 c = 0;
        const u64 stop = std::min(many, n - a - d);
        if (d && stop < std::min<u64>(many, n) / 2) break;
        for (u64 i = 0; i < stop; ++i) {
            const double e = lag[a + i + d] - lead[a + i];
            if (!std::isnan(e)) sum += e * e, ++c;
        }
        // (Samples not known count against a delay, each as the model's own size: fewer compared is no better a fit.)
        if (c * 2 < stop || c == 0) continue;
        const double mean = sum / static_cast<double>(c);
        if (mean < best.mean * (1 - 1e-9)) best = {d, mean};
    }
    return best;
}

}  // namespace

WaveModelKind wave_model_kind(std::string_view file) {
    constexpr std::pair<std::string_view, WaveModelKind> kKinds[] = {
        {".py", WaveModelKind::kPython},   {".m", WaveModelKind::kMatlab},    {".txt", WaveModelKind::kNumbers}, {".csv", WaveModelKind::kNumbers},
        {".dat", WaveModelKind::kNumbers}, {".hex", WaveModelKind::kNumbers}, {".mem", WaveModelKind::kNumbers},
    };
    const std::string name = str_lower(path_base(file));
    for (const auto& [ext, kind] : kKinds)
        if (name.ends_with(ext)) return kind;
    return WaveModelKind::kNone;
}

bool wave_format_named(std::string_view text, u32 width, WaveFormat* out, std::string* why) {
    WaveFormat f;
    if (WaveFormat::parse_q(text, width, &f)) {
        f.radix = WaveRadix::kFixed;
    } else if (text == "signed") {
        f.radix = WaveRadix::kSigned;
    } else if (text == "unsigned") {
        f.radix = WaveRadix::kUnsigned;
    } else if (text == "float" && (width == 16 || width == 32 || width == 64)) {
        f.radix = WaveRadix::kFloat;
    } else {
        return *why = "\"" + std::string(text) + "\" is no format for " + std::to_string(width) + " bits (Q1." + std::to_string(width > 1 ? width - 1 : 1) + ", UQ0." + std::to_string(width) + ", signed, unsigned or float)", false;
    }
    *out = f;
    return true;
}

std::string wave_format_name(const WaveFormat& f, u32 width) {
    return f.radix == WaveRadix::kFixed ? f.q_text(width) : f.radix == WaveRadix::kSigned ? "signed" : f.radix == WaveRadix::kFloat ? "float" : "unsigned";
}

bool wave_same_numbers(const WaveFormat& a, const WaveFormat& b) {
    const auto kind = [](const WaveFormat& f) {
        const bool fixed = f.radix == WaveRadix::kFixed;
        return std::tuple(f.radix == WaveRadix::kFloat, fixed ? f.sign : f.radix == WaveRadix::kSigned, fixed ? f.frac : u8{0}, f.bit);
    };
    return kind(a) == kind(b);
}

bool wave_model_take(const Wave& w, const WaveLine& l, WaveModelTaken* out, std::string* why, const std::stop_token& stop, const WaveFormat* as) {
    *out = {};
    i64 ov = -1, cv = -1, iv = -1, qv = -1;
    std::vector<u32> ins;
    if (!one(w, l, "out", &ov, why) || !one(w, l, "clk", &cv, why) || !one(w, l, "in_valid", &iv, why) || !one(w, l, "out_valid", &qv, why) || !wave_line_vars(w, l, "in", &ins, why)) return false;
    if (ov < 0) return *why = "out= is missing: the signal the model is compared with", false;
    const auto lane_of = [&](i64 v) -> const Lane& { return w.lanes[w.vars[static_cast<size_t>(v)].lane]; };
    const auto taker = [&](i64 v, const std::string& format, Taker* t) {
        t->lane = &lane_of(v);
        if (!wave_plottable(*t->lane)) return *why = w.path(static_cast<u32>(v)) + " has no numbers (a real or a bus is wanted)", false;
        return t->lane->kind() == LaneKind::kReal || wave_format_named(format.empty() ? "signed" : format, t->lane->width(), &t->f, why);
    };
    const std::string format = l.get("format"), in_format = l.get("in_format").empty() ? format : l.get("in_format");
    Taker of;
    if (as) {
        of.f = *as, of.lane = &lane_of(ov);
        if (!wave_plottable(*of.lane)) return *why = w.path(static_cast<u32>(ov)) + " has no numbers (a real or a bus is wanted)", false;
        const u32 width = of.lane->width();
        if (of.lane->kind() == LaneKind::kBits && as->radix == WaveRadix::kFloat && width != 16 && width != 32 && width != 64) return *why = w.path(static_cast<u32>(ov)) + " is no float: it is " + std::to_string(width) + " bits", false;
    } else if (!taker(ov, format, &of)) {
        return false;
    }
    std::vector<Taker> in(ins.size());
    for (size_t k = 0; k < ins.size(); ++k)
        if (!taker(ins[k], in_format, &in[k])) return false;
    out->out_var = static_cast<u32>(ov), out->out_path = w.path(out->out_var), out->script = std::string(path_base(l.what));
    out->format = of.f;
    if (of.lane->kind() == LaneKind::kBits && of.f.radix != WaveRadix::kFloat) out->step = std::ldexp(1.0, of.f.radix == WaveRadix::kFixed ? -static_cast<int>(of.f.frac) : 0);
    out->whole = std::ranges::all_of(in, [](const Taker& t) { return t.lane->kind() == LaneKind::kBits && (t.f.radix == WaveRadix::kSigned || t.f.radix == WaveRadix::kUnsigned); });
    // The edges it is sampled at: a clock's rises, or a capture's samples.
    std::vector<u64> edges;
    if (cv >= 0) {
        const Lane& c = lane_of(cv);
        if (c.kind() != LaneKind::kBits || c.width() != 1) return *why = l.get("clk") + " is no clock: it is not one bit", false;
        for (u64 i = 1; i < c.size() && !out->cut; ++i) {
            if (i % kStopEvery == 0 && stop.stop_requested()) return *why = "stopped", false;
            if (c.bit(i, 0) != Bit::k1 || c.bit(i - 1, 0) != Bit::k0) continue;
            if (edges.size() < kMostSamples) edges.push_back(c.time(i));
            else out->cut = true;
        }
        if (edges.size() < 2) return *why = l.get("clk") + " never rises twice", false;
    } else if (w.samples) {
        for (u64 t = w.start + 1; t <= w.end + 1 && edges.size() < kMostSamples; ++t) edges.push_back(t);  // (the value of each sample: just before the next)
        out->cut = w.end >= w.start && w.end - w.start >= kMostSamples;
    } else {
        return *why = "clk= is missing: the clock the samples are taken at", false;
    }
    const auto valid = [&](i64 v, u64 t) {
        if (v < 0) return true;
        const Lane& a = lane_of(v);
        const u64 n = a.count_before(t);
        return n > 0 && a.kind() == LaneKind::kBits && a.bit(n - 1, 0) == Bit::k1;
    };
    // (From the first edge at which each input is known: a reset's before it is no sample.)
    out->inputs.resize(in.size());
    bool begun = in.empty();
    std::vector<double> now(in.size());
    for (size_t e = 0; e < edges.size(); ++e) {
        if (e % kStopEvery == 0 && stop.stop_requested()) return *why = "stopped", false;
        const u64 t = edges[e];
        const bool takes = valid(iv, t);
        if (!in.empty() && (takes || !begun)) {
            for (size_t k = 0; k < in.size(); ++k) now[k] = in[k].before(t);
            if (!begun && takes) begun = std::ranges::none_of(now, [](double x) { return std::isnan(x); });
            if (begun && takes)
                for (size_t k = 0; k < in.size(); ++k) out->inputs[k].push_back(now[k]);
        }
        if (!begun || !valid(qv, t)) continue;
        out->out.push_back(of.before(t));
        // (From when it came, if it is new since the edge before: a register's delay after it.)
        const u64 n = of.lane->count_before(t), edge = e ? edges[e - 1] : w.start;
        out->from.push_back(n ? std::max(edge, of.lane->time(n - 1)) : edge);
        out->end = t;
    }
    if (!begun) return *why = l.get("in") + (ins.size() > 1 ? " are" : " is") + " never known at an edge" + (iv >= 0 ? " where " + l.get("in_valid") + " is 1" : std::string()), false;
    if (out->out.empty()) return *why = "no sample of " + out->out_path + (qv >= 0 ? ": " + l.get("out_valid") + " is never 1 at an edge" : std::string()), false;
    return true;
}

bool wave_model_compare(const Wave& w, const WaveModelTaken& t, const std::vector<double>& model, const WaveLine& l, WaveModelGot* out, std::string* why, const std::stop_token& stop) {
    if (model.empty()) return *why = t.script + " gave no samples", false;
    const u64 n = t.out.size(), m = model.size();
    // How many samples the design is behind: given, or the delay the two differ least at.
    if (const std::string said = l.get("delay"); !said.empty() && said != "auto") {
        char* end = nullptr;
        out->delay = std::strtoll(said.c_str(), &end, 10);
        if (*end || (said[0] == '-' && !t.run)) return *why = "delay=" + said + " is no number of samples", false;
        if (out->delay >= static_cast<i64>(n)) return *why = "delay=" + said + ": there are only " + std::to_string(n) + " samples of " + t.out_path, false;
        if (out->delay <= -static_cast<i64>(m)) return *why = "delay=" + said + ": there are only " + std::to_string(m) + " samples in " + t.script, false;
    } else {
        const Fit behind = fit(model, t.out, stop);
        out->delay = static_cast<i64>(behind.delay);
        // (Two runs: the other may be the one behind. Of two that fit about
        // as well, as in a signal that repeats itself, the shorter delay.)
        if (t.run) {
            const Fit ahead = fit(t.out, model, stop);
            const bool alike = ahead.mean <= 2 * behind.mean && behind.mean <= 2 * ahead.mean;
            if (alike ? ahead.delay < behind.delay : ahead.mean < behind.mean) out->delay = -static_cast<i64>(ahead.delay);
        }
    }
    double tol = -1;
    if (const std::string s = l.get("tol"); !s.empty()) {
        char* end = nullptr;
        tol = std::strtod(s.c_str(), &end);
        if (*end || !(tol >= 0)) return *why = "tol=" + s + " is no size for an error", false;
        if (t.step > 0) tol *= t.step;
    }
    double sum = 0, power = 0;
    bool drawn = false;  // (nothing before the model's first)
    for (u64 i = 0; i < n; ++i) {
        if (i % kStopEvery == 0 && stop.stop_requested()) return *why = "stopped", false;
        const i64 at = static_cast<i64>(i) - out->delay;
        const bool both = at >= 0 && at < static_cast<i64>(m);  // (either has a sample here)
        const double x = both ? model[static_cast<size_t>(at)] : kUnknown;
        const double e = t.out[i] - x;
        if (t.run && both && std::isnan(x) != std::isnan(t.out[i]) && out->unknown++ == 0) out->unknown_at = t.from[i];
        if (std::isnan(x) && !drawn) continue;
        out->model.add_real(t.from[i], x);
        out->error.add_real(t.from[i], e);
        if (!std::isnan(x)) out->lo = drawn ? std::min(out->lo, x) : x, out->hi = drawn ? std::max(out->hi, x) : x, drawn = true;
        if (std::isnan(e)) continue;
        ++out->compared;
        sum += e * e, power += x * x;
        if (std::fabs(e) > out->worst) out->worst = std::fabs(e), out->worst_at = t.from[i];
        if (tol >= 0 && std::fabs(e) > tol * (1 + 1e-12) && out->over++ == 0) out->over_at = t.from[i];
    }
    if (!out->compared) return *why = "no sample of " + t.out_path + " is known where " + t.script + " has one", false;
    // (After the last sample nothing is compared.)
    if (t.end > t.from.back()) out->error.add_real(t.end, kUnknown), out->model.add_real(t.end, kUnknown);
    out->rms = std::sqrt(sum / static_cast<double>(out->compared));
    out->snr = sum > 0 && power > 0 ? 10 * std::log10(power / sum) : 0;
    const auto size = [&](double e) { return number(e) + (t.step > 0 && t.step != 1 ? " (" + number(e / t.step, 3) + " LSB)" : ""); };
    std::string& s = out->said;
    s = t.out_path + " against " + t.script + ": " + std::to_string(out->compared) + (out->compared == 1 ? " sample, " : " samples, ") + std::to_string(std::llabs(out->delay)) + (std::llabs(out->delay) == 1 ? " sample" : " samples") + (out->delay < 0 ? " ahead of it" : " behind it");
    if (out->worst == 0) s += ", no difference";
    else {
        s += "; largest error " + size(out->worst) + " at " + w.time_text(out->worst_at) + ", rms " + number(out->rms);
        if (out->snr > 0) s += ", signal to error " + number(std::round(out->snr * 10) / 10) + " dB";
    }
    if (tol >= 0) s += out->over ? "; " + std::to_string(out->over) + " beyond " + size(tol) + ", the first at " + w.time_text(out->over_at) : "; none beyond " + size(tol);
    if (out->unknown) s += "; " + std::to_string(out->unknown) + " known in one of the two only, the first at " + w.time_text(out->unknown_at);
    if (const i64 last = static_cast<i64>(m) + out->delay; t.run && last < static_cast<i64>(n)) s += "; compared up to " + w.time_text(t.from[static_cast<size_t>(last)]) + ", where " + t.script + " ends";
    if (t.cut) s += "; only the first " + std::to_string(kMostSamples) + " edges were looked at";
    return true;
}

WaveLine wave_model_guess(const Wave& w, const std::string& what, i64 var, const WaveFormat& row) {
    WaveLine l;
    l.kind = WaveLine::kModel;
    l.what = what;
    if (var < 0 || static_cast<size_t>(var) >= w.vars.size()) return l.set("in", ""), l.set("out", ""), l.set("clk", ""), l;
    const WaveVar& out = w.vars[static_cast<size_t>(var)];
    // The signal of the output's scope (or one above it) called by one of these names, the first best.
    const auto near = [&](std::initializer_list<std::string_view> names, bool bit) -> i64 {
        for (u32 s = out.scope;; s = w.scopes[s].parent) {
            for (const std::string_view n : names)
                for (const u32 v : w.scopes[s].vars)
                    if (static_cast<i64>(v) != var && str_lower(w.vars[v].name) == n && (w.vars[v].width == 1) == bit && w.lanes[w.vars[v].lane].kind() != LaneKind::kText) return v;
            if (s == 0) return -1;
        }
    };
    const auto put = [&](std::string_view key, i64 v) {
        if (v >= 0) l.set(key, w.path(static_cast<u32>(v)));
    };
    const i64 in = near({"x", "x_in", "in_data", "data_in", "din", "i_data", "sample_in", "s_axis_tdata", "s_axis_data_tdata", "in", "d", "a"}, false);
    l.set("in", in >= 0 ? w.path(static_cast<u32>(in)) : "");
    l.set("out", w.path(static_cast<u32>(var)));
    if (!w.samples) l.set("clk", ""), put("clk", near({"clk", "clock", "aclk", "clk_i", "i_clk", "sys_clk"}, true));
    put("in_valid", near({"in_valid", "valid_in", "din_valid", "i_valid", "s_axis_tvalid", "s_axis_data_tvalid"}, true));
    put("out_valid", near({"out_valid", "valid_out", "dout_valid", "o_valid", "m_axis_tvalid", "m_axis_data_tvalid"}, true));
    if (w.lanes[out.lane].kind() == LaneKind::kBits) {
        const bool said = row.radix == WaveRadix::kFixed || row.radix == WaveRadix::kUnsigned || row.radix == WaveRadix::kFloat;
        l.set("format", said ? wave_format_name(row, out.width) : "signed");
        if (in >= 0 && w.vars[static_cast<size_t>(in)].width != out.width && w.lanes[w.vars[static_cast<size_t>(in)].lane].kind() == LaneKind::kBits) l.set("in_format", "signed");
    }
    return l;
}

bool wave_model_numbers(std::string_view text, std::string_view file, const WaveFormat& f, u32 width, std::vector<double>* out, std::string* why) {
    out->clear();
    const std::string name = str_lower(file);
    const bool hex = name.ends_with(".hex") || name.ends_with(".mem");
    size_t line = 0;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        std::string_view l = text.substr(at, nl - at);
        at = nl + 1, ++line;
        for (const std::string_view c : {"#", "%", "//"}) l = l.substr(0, l.find(c));
        for (size_t i = 0; i < l.size();) {
            const size_t b = l.find_first_not_of(" \t\r,;", i);
            if (b == std::string_view::npos) break;
            i = std::min(l.find_first_of(" \t\r,;", b), l.size());
            const std::string tok(l.substr(b, i - b));
            char* end = nullptr;
            double x = 0;
            if (hex) {
                if (tok[0] == '@') continue;  // ($readmemh's address)
                std::vector<u64> raw(width / 64 + 1, 0);  // (its lowest bits, as many as the signal has)
                const char* c = tok.c_str() + (tok.starts_with("0x") || tok.starts_with("0X") ? 2 : 0);
                const char* past = c;
                for (; std::isxdigit(static_cast<unsigned char>(*past)); ++past) {
                    for (size_t k = raw.size(); k-- > 0;) raw[k] = raw[k] << 4 | (k ? raw[k - 1] >> 60 : 0);
                    raw[0] |= static_cast<u64>(*past <= '9' ? *past - '0' : (*past | 0x20) - 'a' + 10);
                }
                Lane one(LaneKind::kBits, width);
                one.add_bits(0, raw.data(), nullptr);
                end = const_cast<char*>(past == c ? tok.c_str() : past);
                if (!*end && !wave_number(one, 0, f, &x)) x = kUnknown;
            } else {
                x = std::strtod(tok.c_str(), &end);
            }
            if (*end || end == tok.c_str()) {
                if (out->empty() && !hex) break;  // (a heading)
                return *why = std::string(path_base(file)) + ":" + std::to_string(line) + ": \"" + tok.substr(0, 40) + "\" is no number", false;
            }
            out->push_back(x);
            if (out->size() > kMostSamples) return *why = std::string(path_base(file)) + " has more than " + std::to_string(kMostSamples) + " numbers", false;
        }
    }
    if (out->empty()) return *why = "no numbers in " + std::string(path_base(file)), false;
    return true;
}

std::string wave_model_columns(const std::vector<std::vector<double>>& inputs) {
    std::string s;
    char b[40];
    for (size_t i = 0; !inputs.empty() && i < inputs[0].size(); ++i)
        for (size_t k = 0; k < inputs.size(); ++k) {
            std::snprintf(b, sizeof b, std::isfinite(inputs[k][i]) ? "%.17g" : "NaN", inputs[k][i]);
            s += b;
            s += k + 1 < inputs.size() ? ' ' : '\n';
        }
    return s;
}

std::string wave_model_statement(const std::string& file, size_t inputs, const std::string& in, const std::string& out) {
    const auto text = [](const std::string& s) {
        std::string q = "'";
        for (const char c : s) q += c == '\'' ? std::string("''") : std::string(1, c);
        return q + "'";
    };
    const size_t slash = file.rfind('/');
    std::string name = file.substr(slash == std::string::npos ? 0 : slash + 1);
    name.resize(name.size() - 2);
    std::string s = "addpath(" + text(slash == std::string::npos ? "." : file.substr(0, std::max<size_t>(slash, 1))) + "); ";
    std::string args;
    for (size_t k = 1; k <= inputs; ++k) args += (k > 1 ? ", " : "") + std::string("blit_in(:, ") + std::to_string(k) + ")";
    if (inputs) s += "blit_file = fopen(" + text(in) + "); blit_in = fscanf(blit_file, '%f', [" + std::to_string(inputs) + " Inf])'; fclose(blit_file); ";
    // (double(): a fi object's value; real(): what a filter of real samples gives, whatever its type says.)
    s += "blit_out = double(" + name + "(" + args + ")); blit_file = fopen(" + text(out) + ", 'w'); fprintf(blit_file, '%.17g\\n', real(blit_out)); fclose(blit_file);";
    return s;
}

bool wave_m_function(std::string_view text) {
    bool block = false;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::string_view l = str_trim(text.substr(at, nl - at), kIsSpace);
        at = nl + 1;
        if (l == "%{") block = true;
        else if (l == "%}") block = false;
        else if (!block && !l.empty() && l[0] != '%' && l[0] != '#') return l.starts_with("function");
    }
    return false;
}

}  // namespace blit

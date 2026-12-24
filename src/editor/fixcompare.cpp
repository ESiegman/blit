#include "fixcompare.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>

#include "csv.hpp"
#include "json.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string brief(double v) {
    char b[40];
    std::snprintf(b, sizeof b, "%.4g", v);
    return b;
}

// The step the values of a fixed-point signal are whole numbers of: the
// largest power of two there is (0: they are of no such type). Values
// written with six digits, as a table may have them, are on it only to
// within those: one so found has to stand well clear of what they left off.
// A few values (a signal that hardly moves) say nothing of it.
double step_seen(const std::vector<double>& v) {
    std::set<double> several;
    for (size_t i = 0; i < v.size() && several.size() < 8; ++i)
        if (std::isfinite(v[i])) several.insert(v[i]);
    if (several.size() < 8) return 0;
    double most = 0;
    for (const double x : v)
        if (std::isfinite(x)) most = std::max(most, std::abs(x));
    auto on = [&](double k, double off) {
        return std::ranges::all_of(v, [&](double x) { return !std::isfinite(x) || std::abs(x * k - std::round(x * k)) <= std::max(1e-9, off * std::abs(x * k)); });
    };
    for (int bits = 0; bits <= 40 && std::ldexp(most, bits) < 0x1p32; ++bits)
        if (on(std::ldexp(1.0, bits), 1e-12)) return std::ldexp(1.0, -bits);
    constexpr double kSixDigits = 5e-6;
    for (int bits = 0; bits <= 40 && std::ldexp(most, bits) * kSixDigits < 1.0 / 16; ++bits)
        if (on(std::ldexp(1.0, bits), kSixDigits)) return std::ldexp(1.0, -bits);
    return 0;
}

// Whether an error grows with time, more than it moves about: the line that
// fits its size best (from the `from`th on) rises by more than what is left
// either side of it.
bool grows(const std::vector<double>& t, const std::vector<double>& e, size_t from) {
    double n = 0, st = 0, se = 0;
    for (size_t i = from; i < t.size(); ++i)
        if (std::isfinite(e[i])) n += 1, st += t[i], se += std::abs(e[i]);
    if (n < 4) return false;
    double tt = 0, te = 0, ee = 0;
    for (size_t i = from; i < t.size(); ++i) {
        if (!std::isfinite(e[i])) continue;
        const double a = t[i] - st / n, b = std::abs(e[i]) - se / n;
        tt += a * a, te += a * b, ee += b * b;
    }
    if (tt <= 0 || te <= 0) return false;
    const double rise = te / tt * (t.back() - t[from]), left = std::sqrt(std::max(0.0, (ee - te * te / tt) / n));
    return rise > 2 * left;
}

}  // namespace

bool fix_tolerance_read(std::string_view text, FixTolerance* out) {
    const std::string t = str_lower(str_trim(text));
    char* end = nullptr;
    const double v = std::strtod(t.c_str(), &end);
    if (end == t.c_str() || !std::isfinite(v) || v < 0) return false;
    const std::string_view unit = str_trim(std::string_view(end));
    out->by = v;
    if (unit.empty()) out->kind = FixTolerance::kValue;
    else if (unit == "%") out->kind = FixTolerance::kPart, out->by = v / 100;
    else if (unit == "step" || unit == "steps" || unit == "lsb" || unit == "lsbs") out->kind = FixTolerance::kSteps;
    else return false;
    return true;
}

FixResult fix_compare(const FixSignal& s, const FixTolerance& tol) {
    FixResult r;
    r.points = std::min(s.t.size(), s.v.size());
    const size_t fn = std::min(s.ft.size(), s.fv.size());
    if (!r.points || !fn) return r.points = 0, r;
    r.t.assign(s.t.begin(), s.t.begin() + static_cast<std::ptrdiff_t>(r.points));
    // (The floating value there was at each time, held from its last. A time
    // that differs only in its last digits is the same one.)
    const double near = std::max(1e-12, (s.t[r.points - 1] - s.t[0]) * 1e-9);
    double peak = 0;
    for (size_t i = 0, k = 0; i < r.points; ++i) {
        while (k + 1 < fn && s.ft[k + 1] <= s.t[i] + near) ++k;
        r.held.push_back(s.fv[k]);
        r.error.push_back(s.v[i] - s.fv[k]);
        if (std::isfinite(s.fv[k])) peak = std::max(peak, std::abs(s.fv[k]));
    }
    r.step = s.step > 0 ? s.step : s.type.empty() ? step_seen(s.v) : 0;
    r.may = tol.kind == FixTolerance::kValue ? tol.by : tol.kind == FixTolerance::kPart ? tol.by * peak : r.step > 0 ? tol.by * r.step : 0.001 * peak;
    auto past = [&](size_t i) {
        if (std::isnan(r.held[i]) || std::isnan(s.v[i])) return std::isnan(r.held[i]) != std::isnan(s.v[i]);
        return s.v[i] != r.held[i] && !(std::abs(r.error[i]) <= r.may * (1 + 1e-9));
    };
    size_t first = r.points, count = 0, ends = 0;
    for (size_t i = 0; i < r.points; ++i) {
        const double e = std::isnan(r.error[i]) ? 0 : std::abs(r.error[i]);
        if (e > r.worst) r.worst = e, r.worst_t = s.t[i];
        if (!past(i)) continue;
        first = std::min(first, i), ++count;
        const bool low = s.v[i] <= s.lo + r.step && r.held[i] < s.lo, high = s.v[i] >= s.hi - r.step && r.held[i] > s.hi;
        ends += low || high;
    }
    if (first == r.points) return r;
    r.first_t = s.t[first];
    const double range = s.hi - s.lo;
    if (ends * 2 >= count) r.how = FixResult::kSaturates;
    else if (range > 0 && r.worst >= range * 0.5) r.how = FixResult::kWraps;
    else r.how = grows(r.t, r.error, first) ? FixResult::kDrifts : FixResult::kApart;
    return r;
}

std::string fix_said(const FixSignal& s, const FixResult& r) {
    if (!r.points) return "not in both runs";
    std::string apart = brief(r.worst) + " apart at most";
    const std::string steps = r.step > 0 ? brief(r.worst / r.step) : std::string();
    if (r.step > 0) apart += " (" + steps + (steps == "1" ? " step of " : " steps of ") + (s.type.empty() ? brief(r.step) : s.type) + ")";
    const std::string from = s.counted ? " from row " + brief(r.first_t + 1) + ": " : " from " + brief(r.first_t) + " s: ";
    switch (r.how) {
        case FixResult::kDrifts: return "drifts" + from + apart;
        case FixResult::kSaturates: return "is at the end of its range" + from + apart;
        case FixResult::kWraps: return "goes round its range" + from + apart;
        case FixResult::kApart: return "is too far apart" + from + apart;
        default: return r.worst == 0 ? "the same in both" : "agrees: " + apart;
    }
}

bool fix_table_read(std::string_view text, FixTable* out, std::string* why) {
    *out = {};
    char split = 0;
    bool& timed = out->timed;
    size_t row = 0;
    for (std::string_view line : str_split(text, '\n')) {
        ++row;
        line = str_trim_right(line, "\r\n ");
        if (str_trim(line).empty() || line.starts_with('#') || line.starts_with('%')) continue;
        if (!split) split = line.find(',') != std::string_view::npos ? ',' : line.find(';') != std::string_view::npos ? ';' : '\t';
        std::vector<std::string> fields;
        if (split == ',') fields = csv_fields(line);
        else
            for (const std::string_view f : str_split(line, split)) fields.emplace_back(f);
        if (out->names.empty()) {
            for (std::string& f : fields) f = std::string(str_trim(str_trim(f), "\""));
            char* end = nullptr;
            (void)std::strtod(fields[0].c_str(), &end);
            if (!fields[0].empty() && !*end) return *why = "its first row has no names, only numbers", false;
            const std::string first = str_lower(fields[0]);
            timed = first == "t" || first == "time" || first.starts_with("time ") || first.starts_with("time(") || first.starts_with("time_") || first == "seconds";
            out->names.assign(fields.begin() + (timed ? 1 : 0), fields.end());
            out->columns.resize(out->names.size());
            if (out->names.empty()) return *why = "it has a time and no signals", false;
            continue;
        }
        if (fields.size() < out->names.size() + (timed ? 1 : 0)) return *why = "line " + std::to_string(row) + " has " + std::to_string(fields.size()) + " of its " + std::to_string(out->names.size() + (timed ? 1 : 0)) + " columns", false;
        for (size_t k = 0; k < out->names.size() + (timed ? 1 : 0); ++k) {
            const std::string f(str_trim(fields[k]));
            char* end = nullptr;
            double v = std::strtod(f.c_str(), &end);
            if (f.empty()) v = std::numeric_limits<double>::quiet_NaN();
            else if (*end) return *why = "line " + std::to_string(row) + ": \"" + f.substr(0, 40) + "\" is not a number", false;
            if (timed && k == 0) out->t.push_back(v);
            else out->columns[k - (timed ? 1 : 0)].push_back(v);
        }
        if (!timed) out->t.push_back(static_cast<double>(out->t.size()));
    }
    if (out->t.empty()) return *why = "it has no rows of numbers", false;
    return true;
}

std::vector<FixSignal> fix_tables(const FixTable& fixed, const FixTable& floating) {
    std::vector<FixSignal> out;
    for (size_t k = 0; k < fixed.names.size(); ++k) {
        const auto it = std::ranges::find(floating.names, fixed.names[k]);
        if (it == floating.names.end()) continue;
        FixSignal s;
        s.name = fixed.names[k];
        s.counted = !fixed.timed;
        s.t = fixed.t, s.v = fixed.columns[k];
        s.ft = floating.t, s.fv = floating.columns[static_cast<size_t>(it - floating.names.begin())];
        out.push_back(std::move(s));
    }
    return out;
}

bool fix_run_read(std::string_view json, std::string_view numbers, std::vector<FixSignal>* out, std::string* why) {
    json::Doc doc;
    if (!doc.parse(std::string(json))) return *why = "the list of its signals could not be read", false;
    const u64 all = numbers.size() / sizeof(double);
    const json::Value list = doc.root()["signals"];
    auto one = [&](const json::Value s) {
        FixSignal f;
        f.sid = std::string(s["sid"].str());
        f.port = static_cast<u32>(std::max<i64>(1, s["port"].integer()));
        f.name = std::string(s["name"].str());
        f.type = std::string(s["type"].str());
        f.step = s["step"].number();
        if (s["lo"].is_number() && s["hi"].is_number()) f.lo = s["lo"].number(), f.hi = s["hi"].number();
        const i64 at = s["at"].integer(), n = s["n"].integer(), fn = s["fn"].integer();
        if (at < 0 || n < 0 || fn < 0 || static_cast<u64>(at) > all || static_cast<u64>(n) > all / 2 || static_cast<u64>(fn) > all / 2 || static_cast<u64>(at) + 2 * static_cast<u64>(n) + 2 * static_cast<u64>(fn) > all) return false;
        size_t from = static_cast<size_t>(at);
        auto take = [&](std::vector<double>* v, i64 count) {
            v->resize(static_cast<size_t>(count));
            if (count) std::memcpy(v->data(), numbers.data() + from * sizeof(double), static_cast<size_t>(count) * sizeof(double));
            from += static_cast<size_t>(count);
        };
        take(&f.t, n), take(&f.v, n), take(&f.ft, fn), take(&f.fv, fn);
        out->push_back(std::move(f));
        return true;
    };
    // (jsonencode writes a list of one as the one.)
    bool whole = true;
    if (list.is_object()) whole = one(list);
    else
        for (const json::Value s : list) whole = whole && one(s);
    if (!whole) return *why = "its numbers are cut short", false;
    return true;
}

}  // namespace blit

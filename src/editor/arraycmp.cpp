#include "arraycmp.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

#include "numformat.hpp"

namespace blit {

namespace {

std::string ext_of(const std::string& name) {
    const size_t dot = name.find_last_of('.');
    if (dot == std::string::npos || name.find('/', dot) != std::string::npos) return {};
    std::string e = name.substr(dot + 1);
    for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return e;
}

template <typename T>
T load(const char* p, bool swap) {
    T v;
    char b[sizeof(T)];
    std::memcpy(b, p, sizeof(T));
    if (swap) std::reverse(b, b + sizeof(T));
    std::memcpy(&v, b, sizeof(T));
    return v;
}

// Values of a kind and size from bytes.
bool values(std::string_view b, char kind, u32 size, bool swap, u64 count, std::vector<double>* out, std::string* why) {
    if (b.size() / std::max<u32>(size, 1) < count) return *why = "cut short: " + std::to_string(b.size()) + " bytes for " + std::to_string(count) + " values", false;
    out->resize(count);
    const char* p = b.data();
    for (u64 i = 0; i < count; ++i, p += size) {
        double v = 0;
        if (kind == 'f' && size == 4) v = load<float>(p, swap);
        else if (kind == 'f' && size == 8) v = load<double>(p, swap);
        else if (kind == 'f' && size == 2) {
            const u16 h = load<u16>(p, swap);
            const int e = (h >> 10) & 31, m = h & 1023;
            v = (e == 0 ? std::ldexp(m, -24) : e == 31 ? (m ? NAN : INFINITY) : std::ldexp(m + 1024, e - 25)) * ((h & 0x8000) ? -1 : 1);
        } else if ((kind == 'i' || kind == 'u' || kind == 'b') && size == 1) v = kind == 'i' ? static_cast<double>(static_cast<signed char>(*p)) : static_cast<double>(static_cast<u8>(*p));
        else if (kind == 'i' && size == 2) v = load<std::int16_t>(p, swap);
        else if (kind == 'u' && size == 2) v = load<u16>(p, swap);
        else if (kind == 'i' && size == 4) v = load<i32>(p, swap);
        else if (kind == 'u' && size == 4) v = load<u32>(p, swap);
        else if (kind == 'i' && size == 8) v = static_cast<double>(load<i64>(p, swap));
        else if (kind == 'u' && size == 8) v = static_cast<double>(load<u64>(p, swap));
        else return *why = std::string("values of a kind blit does not compare (") + kind + std::to_string(size) + ")", false;
        (*out)[i] = v;
    }
    return true;
}

// Values of a float format NumPy has no kind for (bf16, e4m3).
bool format_values(std::string_view b, const NumFormat& f, bool swap, u64 count, std::vector<double>* out, std::string* why) {
    const u32 size = f.bits / 8;
    if (b.size() / size < count) return *why = "cut short: " + std::to_string(b.size()) + " bytes for " + std::to_string(count) + " values", false;
    out->resize(count);
    for (u64 i = 0; i < count; ++i) (*out)[i] = num_value(size == 1 ? static_cast<u8>(b[i]) : load<u16>(b.data() + i * 2, swap), f);
    return true;
}
bool small_float(const std::string& name, NumFormat* f) {
    std::string why;
    return num_format_parse(name, f, &why) && f->kind == NumFormat::kFloat && f->bits <= 16;
}

bool read_npy(std::string_view b, const std::string& dtype, NumArray* out, std::string* why) {
    if (b.size() < 10 || b.substr(0, 6) != "\x93NUMPY") return *why = "not a NumPy array (.npy)", false;
    const int major = static_cast<u8>(b[6]);
    size_t hlen = 0, at = 0;
    if (major == 1) hlen = static_cast<u8>(b[8]) | (static_cast<size_t>(static_cast<u8>(b[9])) << 8), at = 10;
    else if (b.size() >= 12) hlen = static_cast<u8>(b[8]) | (static_cast<size_t>(static_cast<u8>(b[9])) << 8) | (static_cast<size_t>(static_cast<u8>(b[10])) << 16) | (static_cast<size_t>(static_cast<u8>(b[11])) << 24), at = 12;
    if (at + hlen > b.size()) return *why = "the .npy's header is cut short", false;
    const std::string_view h = b.substr(at, hlen);
    const size_t d = h.find("'descr'");
    const size_t q1 = d == std::string_view::npos ? d : h.find('\'', d + 7);
    const size_t q2 = q1 == std::string_view::npos ? q1 : h.find('\'', q1 + 1);
    if (q2 == std::string_view::npos) return *why = "the .npy's header names no type", false;
    const std::string descr(h.substr(q1 + 1, q2 - q1 - 1));
    if (h.find("'fortran_order': True") != std::string_view::npos) return *why = "a Fortran-ordered .npy (save it with order='C')", false;
    const size_t s = h.find("'shape'"), o = s == std::string_view::npos ? s : h.find('(', s), c = o == std::string_view::npos ? o : h.find(')', o);
    if (c == std::string_view::npos) return *why = "the .npy's header gives no shape", false;
    NumArray a;
    for (size_t i = o + 1; i < c;) {
        while (i < c && !std::isdigit(static_cast<unsigned char>(h[i]))) ++i;
        if (i >= c) break;
        a.shape.push_back(std::strtoull(std::string(h.substr(i, c - i)).c_str(), nullptr, 10));
        while (i < c && std::isdigit(static_cast<unsigned char>(h[i]))) ++i;
    }
    if (descr.size() < 3) return *why = "the .npy's type is not one blit reads: " + descr, false;
    a.kind = descr[1];
    a.size = static_cast<u32>(std::atoi(descr.c_str() + 2));
    const bool little = std::endian::native == std::endian::little;
    const bool swap = (descr[0] == '<' && !little) || (descr[0] == '>' && little);
    u64 count = 1;
    for (const u64 n : a.shape) count *= n;
    if (a.kind == 'b') a.kind = 'u';
    std::string type = descr;
    if (a.kind == 'V' || (a.kind == 'f' && a.size == 1)) {
        // (As ml_dtypes writes them: V2 a bfloat16, V1 an 8-bit float it does not say which, f1 an e5m2.)
        NumFormat f;
        if (!small_float(dtype.empty() && a.kind == 'f' ? "e5m2" : dtype, &f)) return *why = "the .npy does not say which float of " + std::to_string(a.size * 8) + " bits it holds: add dtype=" + (a.size == 2 ? "bf16" : "e4m3 or dtype=e5m2"), false;
        if (f.bits != a.size * 8) return *why = "the .npy holds values of " + std::to_string(a.size * 8) + " bits, not " + f.text(), false;
        if (!format_values(b.substr(at + hlen), f, swap, count, &a.v, why)) return false;
        a.kind = 'f', type = f.text();
    } else if (!values(b.substr(at + hlen), a.kind, a.size, swap, count, &a.v, why)) {
        return false;
    }
    std::string shape = "(";
    for (size_t i = 0; i < a.shape.size(); ++i) shape += (i ? ", " : "") + std::to_string(a.shape[i]);
    a.what = "npy " + type + " " + shape + (a.shape.size() == 1 ? ",)" : ")");
    *out = std::move(a);
    return true;
}

bool read_text(std::string_view b, NumArray* out, std::string* why) {
    NumArray a;
    u64 rows = 0, cols = 0;
    bool ragged = false;
    if (b.starts_with("\xEF\xBB\xBF")) b.remove_prefix(3);  // (a byte order mark, as Excel writes: not part of the first number)
    for (size_t at = 0; at < b.size();) {
        size_t nl = b.find('\n', at);
        if (nl == std::string_view::npos) nl = b.size();
        std::string line(b.substr(at, nl - at));
        at = nl + 1;
        if (const size_t hash = line.find('#'); hash != std::string::npos) line.erase(hash);
        u64 n = 0;
        const char* p = line.c_str();
        while (*p) {
            while (*p && (*p == ' ' || *p == '\t' || *p == ',' || *p == ';' || *p == '\r')) ++p;
            if (!*p) break;
            char* end = nullptr;
            const double v = std::strtod(p, &end);
            if (end == p) {
                if (rows == 0 && a.v.empty()) {  // (a header line: skipped)
                    n = 0;
                    break;
                }
                return *why = "not a number at line " + std::to_string(rows + 1) + ": " + std::string(p).substr(0, 20), false;
            }
            a.v.push_back(v);
            ++n;
            p = end;
        }
        if (!n) continue;
        if (cols && n != cols) ragged = true;
        cols = std::max(cols, n);
        ++rows;
    }
    if (a.v.empty()) return *why = "no numbers in it", false;
    a.shape = ragged || cols == 1 ? std::vector<u64>{a.v.size()} : std::vector<u64>{rows, cols};
    a.what = "text (" + std::to_string(a.shape[0]) + (a.shape.size() == 2 ? ", " + std::to_string(a.shape[1]) + ")" : ",)");
    *out = std::move(a);
    return true;
}

}  // namespace

bool array_read(const std::string& name, std::string_view bytes, const std::string& dtype, NumArray* out, std::string* why) {
    const std::string e = ext_of(name);
    if (e == "npy" || bytes.substr(0, 6) == "\x93NUMPY") return read_npy(bytes, dtype, out, why);
    if (e == "csv" || e == "txt" || e == "tsv" || e == "dat") return read_text(bytes, out, why);
    std::string t = dtype;
    if (t.empty()) t = e == "f64" || e == "double" ? "f8" : e == "f16" ? "f2" : "f4";
    if (NumFormat f; small_float(t, &f)) {
        NumArray a;
        a.kind = 'f', a.size = f.bits / 8;
        if (bytes.size() % a.size) return *why = std::to_string(bytes.size()) + " bytes is not a whole number of " + t + " values", false;
        const u64 count = bytes.size() / a.size;
        if (!format_values(bytes, f, false, count, &a.v, why)) return false;
        a.shape = {count}, a.what = "raw " + f.text() + " (" + std::to_string(count) + ",)";
        *out = std::move(a);
        return true;
    }
    if (t.size() < 2 || !std::strchr("fiu", t[0])) return *why = "a raw file's type: f4, f8, i4, u2 ...", false;
    NumArray a;
    a.kind = t[0];
    a.size = static_cast<u32>(std::atoi(t.c_str() + 1));
    if (!a.size) return *why = "a raw file's type: f4, f8, i4, u2 ...", false;
    if (bytes.size() % a.size) return *why = std::to_string(bytes.size()) + " bytes is not a whole number of " + t + " values", false;
    const u64 count = bytes.size() / a.size;
    if (!values(bytes, a.kind, a.size, false, count, &a.v, why)) return false;
    a.shape = {count};
    a.what = "raw " + t + " (" + std::to_string(count) + ",)";
    *out = std::move(a);
    return true;
}

bool read_tolerance(std::string_view text, ArrayTolerance* out, std::string* why) {
    ArrayTolerance t;
    std::string s(text);
    for (char& c : s)
        if (c == ',') c = ' ';
    size_t at = 0;
    while (at < s.size()) {
        while (at < s.size() && s[at] == ' ') ++at;
        if (at >= s.size()) break;
        const size_t end = std::min(s.find(' ', at), s.size());
        const std::string w = s.substr(at, end - at);
        at = end;
        const size_t eq = w.find('=');
        if (eq == std::string::npos) return *why = "\"" + w + "\": rtol=, atol= or ulp=", false;
        const std::string k = w.substr(0, eq), v = w.substr(eq + 1);
        char* e = nullptr;
        const double d = std::strtod(v.c_str(), &e);
        if (v.empty() || (e && *e)) return *why = "\"" + v + "\" is not a number", false;
        if (k == "rtol") t.rtol = d;
        else if (k == "atol") t.atol = d;
        else if (k == "ulp" || k == "ulps") t.ulp = static_cast<i64>(d);
        else if (k == "nan") t.nan_equal = d != 0;
        else return *why = "\"" + k + "\": rtol, atol, ulp or nan", false;
    }
    *out = t;
    return true;
}

namespace {

// The distance in ULPs of two floats of a size (their bits as ordered integers).
u64 ulps_apart(double a, double b, u32 size) {
    if (size == 4) {
        auto key = [](float f) -> i64 { const i32 i = std::bit_cast<i32>(f); return i < 0 ? -static_cast<i64>(i & 0x7fffffff) : static_cast<i64>(i); };
        const i64 x = key(static_cast<float>(a)), y = key(static_cast<float>(b));
        return static_cast<u64>(x > y ? x - y : y - x);
    }
    // (Unsigned, both zeros at the middle: the difference is exact, and fits.)
    auto key = [](double f) -> u64 { const u64 i = std::bit_cast<u64>(f), half = u64{1} << 63; return i & half ? half - (i & ~half) : half + i; };
    const u64 x = key(a), y = key(b);
    return x > y ? x - y : y - x;
}

}  // namespace

bool array_compare(const NumArray& a, const NumArray& b, const ArrayTolerance& tol, ArrayDiff* out, std::string* why) {
    if (a.v.size() != b.v.size()) return *why = "they have different counts of values: " + std::to_string(a.v.size()) + " and " + std::to_string(b.v.size()), false;
    ArrayDiff d;
    d.n = a.v.size();
    d.ulps = a.kind == 'f' && b.kind == 'f' && a.size == b.size && (a.size == 4 || a.size == 8);
    if (tol.ulp >= 0 && !d.ulps) return *why = "ULPs need both to be floats of one size (float32 or float64)", false;
    d.diff.resize(d.n);
    std::vector<std::pair<double, u64>> bad;
    double sum = 0;
    for (u64 i = 0; i < d.n; ++i) {
        const double x = a.v[i], y = b.v[i];
        const bool nx = std::isnan(x), ny = std::isnan(y);
        if (nx || ny) {
            d.diff[i] = NAN;
            if (nx && ny && tol.nan_equal) continue;
            ++d.differ;
            if (nx != ny) ++d.nan_only_one;
            bad.emplace_back(INFINITY, i);
            continue;
        }
        const double ad = x == y ? 0 : std::fabs(x - y);  // (inf against the same inf: 0)
        d.diff[i] = static_cast<float>(ad);
        sum += std::isfinite(ad) ? ad : 0;
        const double rel = ad == 0 || std::isinf(ad) ? ad : ad / std::max(std::fabs(y), std::numeric_limits<double>::min());
        if (ad > d.max_abs) d.max_abs = ad, d.at_abs = i;
        if (rel > d.max_rel) d.max_rel = rel, d.at_rel = i;
        u64 u = 0;
        if (d.ulps) d.max_ulp = std::max(d.max_ulp, u = ulps_apart(x, y, a.size));
        const bool close = tol.ulp >= 0 ? u <= static_cast<u64>(tol.ulp) : ad == 0 || (std::isfinite(y) && ad <= tol.atol + tol.rtol * std::fabs(y));  // (of an infinity, only itself)
        if (!close) {
            ++d.differ;
            bad.emplace_back(ad, i);
        }
    }
    d.mean_abs = d.n ? sum / static_cast<double>(d.n) : 0;
    std::ranges::stable_sort(bad, [](const auto& p, const auto& q) { return p.first > q.first; });
    for (size_t i = 0; i < bad.size() && i < 20; ++i) d.worst.push_back(bad[i].second);
    *out = std::move(d);
    return true;
}

std::string array_index(const std::vector<u64>& shape, u64 flat) {
    if (shape.size() <= 1) return "[" + std::to_string(flat) + "]";
    std::vector<u64> idx(shape.size());
    for (size_t k = shape.size(); k-- > 0;) {
        const u64 n = std::max<u64>(shape[k], 1);
        idx[k] = flat % n;
        flat /= n;
    }
    std::string s = "[";
    for (size_t k = 0; k < idx.size(); ++k) s += (k ? ", " : "") + std::to_string(idx[k]);
    return s + "]";
}

namespace {
std::string g(double v) {
    char b[40];
    std::snprintf(b, sizeof b, "%.9g", v);
    return b;
}
}  // namespace

std::string array_report_markdown(const ArrayReport& r, const ArrayTolerance& tol) {
    std::string md = "# " + r.a_name + " against " + r.b_name + "\n\n";
    md += "- **A** " + r.a_name + ": " + r.a_what + "\n- **B** " + r.b_name + ": " + r.b_what + " (the reference: relative differences are of B)\n";
    md += "- Tolerance: " + (tol.ulp >= 0 ? "within " + std::to_string(tol.ulp) + " ULPs" : "|A - B| \xE2\x89\xA4 " + g(tol.atol) + " + " + g(tol.rtol) + " \xC2\xB7 |B|") + (tol.nan_equal ? ", NaN equal to NaN" : "") + "\n\n";
    char pct[32];
    std::snprintf(pct, sizeof pct, "%.4g%%", r.seen ? 100.0 * static_cast<double>(r.differ) / static_cast<double>(r.seen) : 0.0);
    const std::string n = std::to_string(r.seen);
    md += r.differ == 0 ? "**All " + n + " values agree.**" : "**" + std::to_string(r.differ) + " of " + n + " values differ (" + pct + ").**" + (r.nan_only_one ? " " + std::to_string(r.nan_only_one) + (r.nan_only_one == 1 ? " of them is" : " of them are") + " NaN in one and not the other." : std::string());
    if (r.seen < r.n) md += " There was no time for more: the arrays have " + std::to_string(r.n) + ", and those compared are spread over them.";
    md += "\n\n| | Largest | At | A | B |\n|---|---|---|---|---|\n";
    for (const auto& [name, m] : {std::pair{"Absolute", &r.abs}, std::pair{"Relative", &r.rel}}) md += "| " + std::string(name) + " difference | " + g(m->value) + " | " + m->at + " | " + m->a + " | " + m->b + " |\n";
    if (!r.max_ulp.empty()) md += "| ULPs apart | " + r.max_ulp + " | | | |\n";
    md += "\nMean absolute difference: " + g(r.mean_abs) + ".\n\n";
    if (r.worst.empty()) return md;
    const bool ulps = !r.max_ulp.empty();
    md += "## The worst\n\n| Index | A | B | \\|A - B\\| |" + std::string(ulps ? " ULPs |" : "") + "\n|---|---|---|---|" + (ulps ? "---|" : "") + "\n";
    for (const ArrayReport::Worst& w : r.worst) md += "| " + w.at + " | " + w.a + " | " + w.b + " | " + g(w.abs) + " |" + (ulps ? " " + w.ulp + " |" : "") + "\n";
    return md + "\n";
}

std::string array_compare_markdown(const std::string& a_name, const NumArray& a, const std::string& b_name, const NumArray& b, const ArrayTolerance& tol, const ArrayDiff& d) {
    ArrayReport r;
    r.a_name = a_name, r.b_name = b_name, r.a_what = a.what, r.b_what = b.what;
    r.n = r.seen = d.n, r.differ = d.differ, r.nan_only_one = d.nan_only_one;
    auto most = [&](double value, u64 at) { return ArrayReport::Most{value, array_index(a.shape, at), d.n ? g(a.v[at]) : "", d.n ? g(b.v[at]) : ""}; };
    r.abs = most(d.max_abs, d.at_abs), r.rel = most(d.max_rel, d.at_rel);
    r.mean_abs = d.mean_abs;
    if (d.ulps) r.max_ulp = std::to_string(d.max_ulp);
    for (const u64 i : d.worst)
        r.worst.push_back({array_index(a.shape, i), g(a.v[i]), g(b.v[i]), std::fabs(a.v[i] - b.v[i]), std::isnan(a.v[i]) || std::isnan(b.v[i]) ? std::string("-") : std::to_string(ulps_apart(a.v[i], b.v[i], a.size))});
    return array_report_markdown(r, tol);
}

std::string npy_f32(const std::vector<u64>& shape, const std::vector<float>& v) {
    std::string s = "(";
    for (size_t i = 0; i < shape.size(); ++i) s += (i ? ", " : "") + std::to_string(shape[i]);
    s += shape.size() == 1 ? ",)" : ")";
    std::string h = "{'descr': '<f4', 'fortran_order': False, 'shape': " + s + ", }";
    while ((10 + h.size() + 1) % 64) h += ' ';
    h += '\n';
    std::string out = "\x93NUMPY";
    out += '\x01';
    out += '\x00';
    out += static_cast<char>(h.size() & 0xff);
    out += static_cast<char>((h.size() >> 8) & 0xff);
    out += h;
    for (const float f : v) {
        u32 bits = std::bit_cast<u32>(f);
        if constexpr (std::endian::native == std::endian::big) bits = ((bits & 0xff) << 24) | ((bits & 0xff00) << 8) | ((bits >> 8) & 0xff00) | (bits >> 24);
        char b[4];
        std::memcpy(b, &bits, 4);
        out.append(b, 4);
    }
    return out;
}

}  // namespace blit

#include "filterquant.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <numbers>

#include "strutil.hpp"

namespace blit {

namespace {

using Complex = std::complex<double>;

// The most a section's coefficients are shifted by, either way (a shift is
// written as a signed byte).
constexpr int kShiftMost = 64;
constexpr double kFloorDb = 160;

std::string number(double v, int digits) {
    char s[40];
    std::snprintf(s, sizeof s, "%.*g", digits, v);
    return s;
}

std::vector<double> multiplied(const std::vector<double>& x, const std::vector<double>& y) {
    std::vector<double> out(x.size() + y.size() - 1);
    for (size_t i = 0; i < x.size(); ++i)
        for (size_t k = 0; k < y.size(); ++k) out[i + k] += x[i] * y[k];
    return out;
}

// The denominator with its 1, no zeros at its end.
std::vector<double> denominator(const FilterSection& s) {
    std::vector<double> a = {1};
    a.insert(a.end(), s.a.begin(), s.a.end());
    while (a.size() > 1 && a.back() == 0) a.pop_back();
    return a;
}

// The roots of p[0] z^n + p[1] z^(n-1) ... (its first and last not 0), all
// at once (Aberth's iteration).
std::vector<Complex> roots(const std::vector<double>& p) {
    const size_t n = p.size() - 1;
    std::vector<Complex> z(n);
    if (n == 0) return z;
    if (n == 1) return z[0] = -p[1] / p[0], z;
    if (n == 2) {
        const double b = p[1] / p[0] / 2, c = p[2] / p[0], d = b * b - c;
        if (d < 0) return z = {{-b, std::sqrt(-d)}, {-b, -std::sqrt(-d)}}, z;
        const double far = -b - std::copysign(std::sqrt(d), b);  // (nothing cancelled)
        return z = {far, c / far}, z;
    }
    const double size = std::pow(std::fabs(p[n] / p[0]), 1.0 / static_cast<double>(n));
    for (size_t i = 0; i < n; ++i) z[i] = std::polar(size, 2 * std::numbers::pi * (static_cast<double>(i) + 0.35) / static_cast<double>(n));
    for (int turn = 0; turn < 500; ++turn) {
        double moved = 0;
        for (size_t i = 0; i < n; ++i) {
            Complex v = p[0], d = 0;
            for (size_t k = 1; k <= n; ++k) d = d * z[i] + v, v = v * z[i] + p[k];
            if (v == Complex(0)) continue;
            Complex others = 0;
            for (size_t k = 0; k < n; ++k)
                if (k != i && z[k] != z[i]) others += 1.0 / (z[i] - z[k]);
            const Complex by = 1.0 / (d / v - others);
            if (!std::isfinite(by.real()) || !std::isfinite(by.imag())) continue;
            z[i] -= by;
            moved = std::max(moved, std::abs(by) / std::max(std::abs(z[i]), 1e-300));
        }
        if (moved < 1e-15) break;
    }
    return z;
}

// Up to two roots as a factor in z^-1: a pair of complex ones, or real ones.
struct Factor {
    std::vector<double> c;
    Complex root = 0;  // one of a pair, or the one furthest from 0
};

// A real polynomial's roots, two by two.
std::vector<Factor> factors(std::vector<Complex> z) {
    std::vector<Factor> out;
    std::vector<double> real;
    while (!z.empty()) {
        const auto one = std::ranges::max_element(z, {}, [](Complex c) { return std::fabs(c.imag()); });
        const Complex r = *one;
        z.erase(one);
        const auto mate = std::ranges::min_element(z, {}, [&](Complex c) { return std::abs(c - std::conj(r)); });
        if (r.imag() == 0 || mate == z.end() || std::abs(*mate - std::conj(r)) >= std::fabs(r.imag())) {
            real.push_back(r.real());
            continue;
        }
        const Complex both = (r + std::conj(*mate)) / 2.0;
        z.erase(mate);
        out.push_back({{1, -2 * both.real(), std::norm(both)}, both});
    }
    std::ranges::sort(real, std::greater<>{}, [](double v) { return std::fabs(v); });
    for (size_t i = 0; i < real.size(); i += 2) {
        if (i + 1 < real.size()) out.push_back({{1, -real[i] - real[i + 1], real[i] * real[i + 1]}, real[i]});
        else out.push_back({{1, -real[i]}, real[i]});
    }
    return out;
}

// Delays put with them, two by two: the factor z^-1 each.
void delayed(std::vector<Factor>* f, size_t delays) {
    for (Factor& one : *f)
        if (one.c.size() == 2 && delays) one.c.insert(one.c.begin(), 0), --delays;
    for (; delays >= 2; delays -= 2) f->push_back({{0, 0, 1}, 0});
    if (delays) f->push_back({{0, 1}, 0});
}

// Makes the factors' product closer to p (its first not 0). Roots that lie
// together (a Butterworth filter's zeros all do) are each found only
// roughly, and what counts is that the product is right: its coefficients'
// errors taken down together (Levenberg and Marquardt's way).
void polish(std::vector<Factor>* f, const std::vector<double>& p) {
    const size_t n = p.size() - 1;
    auto product = [&](size_t without) {
        std::vector<double> v = {1};
        for (size_t i = 0; i < f->size(); ++i)
            if (i != without) v = multiplied(v, (*f)[i].c);
        return v;
    };
    auto errors = [&] {
        std::vector<double> v = product(f->size());
        for (size_t i = 0; i <= n; ++i) v[i] = p[i] / p[0] - v[i];
        v.erase(v.begin());
        return v;
    };
    auto size = [](const std::vector<double>& v) {
        double s = 0;
        for (const double x : v) s += x * x;
        return s;
    };
    std::vector<double> off = errors();
    double damp = 1e-9;
    for (int turn = 0; turn < 80 && size(off) > 0 && damp < 1e9; ++turn) {
        // (A row for each coefficient of the product, a column for each of the factors'.)
        std::vector<std::vector<double>> by;
        for (size_t i = 0; i < f->size(); ++i) {
            const std::vector<double> rest = product(i);
            for (size_t k = 1; k < (*f)[i].c.size(); ++k) {
                std::vector<double>& col = by.emplace_back(n, 0.0);
                for (size_t r = 0; r < rest.size() && r + k <= n; ++r) col[r + k - 1] = rest[r];
            }
        }
        std::vector<std::vector<double>> m(n, std::vector<double>(n + 1));
        double most = 0;
        for (size_t r = 0; r < n; ++r) {
            for (size_t c = 0; c < n; ++c)
                for (size_t k = 0; k < n; ++k) m[r][c] += by[r][k] * by[c][k];
            for (size_t k = 0; k < n; ++k) m[r][n] += by[r][k] * off[k];
            most = std::max(most, m[r][r]);
        }
        for (size_t r = 0; r < n; ++r) m[r][r] += damp * most;
        for (size_t c = 0; c < n; ++c)  // (positive definite: no rows to swap)
            for (size_t r = c + 1; r < n; ++r) {
                const double times = m[r][c] / m[c][c];
                for (size_t k = c; k <= n; ++k) m[r][k] -= times * m[c][k];
            }
        std::vector<double> step(n);
        for (size_t r = n; r-- > 0;) {
            step[r] = m[r][n];
            for (size_t k = r + 1; k < n; ++k) step[r] -= m[r][k] * step[k];
            step[r] /= m[r][r];
        }
        const std::vector<Factor> was = *f;
        size_t at = 0;
        for (Factor& one : *f)
            for (size_t k = 1; k < one.c.size(); ++k) one.c[k] += step[at++];
        std::vector<double> now = errors();
        if (size(now) < size(off)) off = std::move(now), damp = std::max(damp / 10, 1e-15);
        else *f = was, damp *= 10;
    }
    for (Factor& one : *f) one.root = roots(one.c)[0];
}

void scaled(std::vector<double>& v, double by) {
    for (double& x : v) x *= by;
}

// Sections made of them: each pair of poles with the zeros nearest it, those
// nearest the unit circle last; the first scaled by k.
std::vector<FilterSection> paired(std::vector<Factor> zeros, std::vector<Factor> poles, double k) {
    std::vector<FilterSection> out;
    std::ranges::stable_sort(poles, std::greater<>{}, [](const Factor& p) { return std::abs(p.root); });
    for (const Factor& p : poles) {
        FilterSection s{{1}, {p.c.begin() + 1, p.c.end()}};
        if (!zeros.empty()) {
            const auto z = std::ranges::min_element(zeros, {}, [&](const Factor& q) { return std::min(std::abs(q.root - p.root), std::abs(q.root - std::conj(p.root))); });
            s.b = std::move(z->c);
            zeros.erase(z);
        }
        out.push_back(std::move(s));
    }
    for (Factor& z : zeros) out.push_back({std::move(z.c), {}});
    if (out.empty()) out.push_back({{1}, {}});
    std::ranges::reverse(out);
    scaled(out[0].b, k);
    if (!poles.empty())
        for (FilterSection& s : out) s.b.resize(3), s.a.resize(2);
    return out;
}

// A denominator's poles are all nearer to 0 than r (Schur and Cohn's test:
// taken down an order at a time).
bool poles_within(const std::vector<double>& a, double r) {
    std::vector<double> c = a;
    double by = 1;
    for (double& v : c) v *= by, by /= r;
    for (size_t m = c.size() - 1; m > 0; --m) {
        const double k = c[m];
        if (!(std::fabs(k) < 1)) return false;
        const std::vector<double> was = c;
        for (size_t i = 1; i < m; ++i) c[i] = (was[i] - k * was[m - i]) / (1 - k * k);
        c.resize(m);
    }
    return true;
}

double radius_of(const std::vector<double>& a) {
    if (a.size() < 2) return 0;
    double lo = 0, hi = 1;
    if (!poles_within(a, 1)) {
        for (lo = 1, hi = 2; !poles_within(a, hi) && hi < 1e300; hi *= 2) lo = hi;
    }
    for (int i = 0; i < 60; ++i) {
        const double mid = (lo + hi) / 2;
        if (mid == lo || mid == hi) break;
        (poles_within(a, mid) ? hi : lo) = mid;
    }
    return lo >= 1 ? lo : std::min(hi, std::nextafter(1.0, 0.0));  // (which side of 1 is the test's to say)
}

// |H| of a section at w radians a sample.
double gain_at(const FilterSection& s, double w) {
    const Complex z = std::polar(1.0, -w);
    Complex b = 0, a = 0;
    for (size_t i = s.b.size(); i-- > 0;) b = b * z + s.b[i];
    for (size_t i = s.a.size(); i-- > 0;) a = (a + s.a[i]) * z;
    return std::abs(b) / std::abs(1.0 + a);
}

double gain_at(const Filter& f, double w) {
    double g = 1;
    for (const FilterSection& s : f.sections) g *= gain_at(s, w);
    if (std::isfinite(g)) return g;
    // A pole right on the circle: the gain just beside it (nearer than grid() goes).
    g = 1;
    for (const FilterSection& s : f.sections) g *= gain_at(s, w + 1e-6);
    return std::isfinite(g) ? g : 0;
}

// Frequencies from 0 to pi: evenly spaced, and many near each angle a pole
// or zero is at, as close as it is to the circle.
std::vector<double> grid(const Filter& f) {
    const size_t taps = f.order() + 1, n = std::clamp<size_t>(taps * 8, 2048, 16384);
    std::vector<double> w;
    for (size_t i = 0; i <= n; ++i) w.push_back(std::numbers::pi * static_cast<double>(i) / static_cast<double>(n));
    auto near = [&](std::vector<double> p) {
        while (!p.empty() && p.front() == 0) p.erase(p.begin());
        while (!p.empty() && p.back() == 0) p.pop_back();
        if (p.size() < 2 || p.size() > 33) return;
        for (const Complex r : roots(p)) {
            const double at = std::fabs(std::arg(r)), wide = std::clamp(std::fabs(1 - std::abs(r)), 1e-5, 0.05);
            for (int i = -12; i <= 12; ++i)
                if (const double x = at + wide * i / 4; x >= 0 && x <= std::numbers::pi) w.push_back(x);
        }
    };
    for (const FilterSection& s : f.sections) near(s.b), near(denominator(s));
    std::ranges::sort(w);
    w.erase(std::ranges::unique(w).begin(), w.end());
    return w;
}

// Each section's output made to peak at 1, the last given what is left.
bool scale_peaks(Filter* f) {
    const std::vector<double> w = grid(*f);
    std::vector<double> so_far(w.size(), 1);
    double left = 1;
    for (size_t i = 0; i < f->sections.size(); ++i) {
        FilterSection& s = f->sections[i];
        if (i + 1 == f->sections.size()) return scaled(s.b, left), true;
        double peak = 0;
        for (size_t k = 0; k < w.size(); ++k) {
            so_far[k] *= gain_at(s, w[k]);
            if (std::isfinite(so_far[k])) peak = std::max(peak, so_far[k]);
        }
        if (peak <= 0) return false;
        scaled(s.b, 1 / peak);
        for (double& g : so_far) g /= peak;
        left *= peak;
    }
    return true;
}

// Coefficients in the format, each divided by 2^*shift: the least shift that
// all of them fit with, if one is wanted.
std::vector<u64> encoded(const std::vector<double>& v, const FilterAsk& ask, int* shift, size_t* clipped) {
    std::vector<u64> raw(v.size());
    auto put = [&](int s) {
        size_t out = 0;
        for (size_t i = 0; i < v.size(); ++i) {
            bool fits = true;
            num_encode({true, 0, std::ldexp(v[i], -s)}, ask.format, ask.round, false, &raw[i], &fits);
            out += !fits;
        }
        return out;
    };
    double most = 0;
    for (const double x : v) most = std::max(most, std::fabs(x));
    *shift = 0;
    if (ask.shift && ask.format.kind != NumFormat::kFloat && most > 0) {
        // (Rounding up can take the largest past the end: one more, then.)
        const int whole = static_cast<int>(ask.format.bits - ask.format.frac) - 1;
        *shift = std::clamp(std::ilogb(most) - whole, -kShiftMost, kShiftMost);
        while (put(*shift) && *shift < kShiftMost) ++*shift;
    }
    *clipped += put(*shift);
    return raw;
}

std::vector<double> decoded(const std::vector<u64>& raw, const NumFormat& f, int shift) {
    std::vector<double> v;
    for (const u64 r : raw) v.push_back(std::ldexp(num_value(r, f), shift));
    return v;
}

}  // namespace

bool Filter::fir() const {
    return std::ranges::all_of(sections, [](const FilterSection& s) { return std::ranges::all_of(s.a, [](double v) { return v == 0; }); });
}

size_t Filter::order() const {
    size_t n = 0;
    for (const FilterSection& s : sections) n += std::max(s.b.empty() ? 0 : s.b.size() - 1, s.a.size());
    return n;
}

Filter filter_joined(const Filter& f) {
    Filter out = f;
    std::vector<double> b = {1}, a = {1};
    for (const FilterSection& s : f.sections) b = multiplied(b, s.b), a = multiplied(a, denominator(s));
    while (b.size() > 1 && b.back() == 0) b.pop_back();
    a.erase(a.begin());
    out.sections = {{std::move(b), std::move(a)}};
    return out;
}

bool filter_split(const Filter& f, Filter* out, std::string* why) {
    if (std::ranges::all_of(f.sections, [](const FilterSection& s) { return s.b.size() <= 3 && s.a.size() <= 2; })) return *out = f, true;
    const Filter whole = filter_joined(f);
    std::vector<double> b = whole.sections[0].b;
    const std::vector<double> a = denominator(whole.sections[0]);
    size_t delays = 0;
    while (delays < b.size() && b[delays] == 0) ++delays;
    if (delays == b.size()) return *why = "all of its b are 0", false;
    b.erase(b.begin(), b.begin() + static_cast<std::ptrdiff_t>(delays));
    std::vector<Factor> zeros = factors(roots(b)), poles = factors(roots(a));
    polish(&zeros, b), polish(&poles, a);
    delayed(&zeros, delays);
    Filter made = f;
    made.sections = paired(std::move(zeros), std::move(poles), b[0]);

    // (Whether the parts do make the whole.)
    const FilterSection again = filter_joined(made).sections[0];
    auto far = [](std::vector<double> x, std::vector<double> y) {
        x.resize(std::max(x.size(), y.size())), y.resize(x.size());
        double most = 0, off = 0;
        for (size_t i = 0; i < x.size(); ++i) most = std::max(most, std::fabs(y[i])), off = std::max(off, std::fabs(x[i] - y[i]));
        return !(off <= most * 1e-8);
    };
    if (far(again.b, whole.sections[0].b) || far(again.a, whole.sections[0].a))
        return *why = "its order is too high to split accurately: design it as sections (output='sos' in SciPy, zp2sos in MATLAB), or form=direct", false;
    *out = std::move(made);
    return true;
}

bool filter_from_zeros(const std::vector<Complex>& zeros, const std::vector<Complex>& poles, double k, Filter* out) {
    auto real = [](const std::vector<Complex>& v) {  // (whether their polynomial is)
        return std::ranges::all_of(v, [&](Complex r) {
            return r.imag() == 0 || std::ranges::any_of(v, [&](Complex c) { return std::abs(c - std::conj(r)) <= 1e-6 * std::abs(r); });
        });
    };
    if (zeros.size() > poles.size() || !real(zeros) || !real(poles)) return false;
    std::vector<Factor> z = factors(zeros);
    delayed(&z, poles.size() - zeros.size());
    out->sections = paired(std::move(z), factors(poles), k);
    return true;
}

double filter_radius(const Filter& f) {
    double most = 0;
    for (const FilterSection& s : f.sections) most = std::max(most, radius_of(denominator(s)));
    return most;
}

std::string filter_name(std::string_view from) {
    std::string out;
    for (const char c : from) {
        const bool good = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        if (good) out += c;
        else if (!out.empty() && out.back() != '_') out += '_';  // (VHDL takes no two in a row)
    }
    while (out.ends_with('_')) out.pop_back();
    if (out.empty() || (out[0] >= '0' && out[0] <= '9')) out = "filter" + (out.empty() ? "" : "_" + out);
    return out;
}

namespace {

// What each option may say, the first its default.
struct Choice {
    std::string_view key;
    std::vector<std::string_view> values;
};
const Choice kAs{"as", {"c", "verilog", "vhdl"}};
const Choice kForm{"form", {"auto", "sections", "direct"}};
const Choice kScale{"scale", {"none", "peak"}};
const Choice kShift{"shift", {"none", "auto"}};
const Choice kRound{"round", {"nearest", "floor", "zero"}};

bool chosen(const Choice& c, std::string_view value, size_t* out, std::string* why) {
    const auto it = std::ranges::find(c.values, value);
    *out = static_cast<size_t>(it - c.values.begin());
    if (it != c.values.end()) return true;
    *why = std::string(c.key) + " is ";
    for (size_t i = 0; i < c.values.size(); ++i) *why += (i == 0 ? "" : i + 1 == c.values.size() ? " or " : ", ") + std::string(c.values[i]);
    return false;
}

}  // namespace

std::string FilterAsk::text() const {
    auto say = [](const Choice& c, size_t i) { return " " + std::string(c.key) + "=" + std::string(c.values[i]); };
    return "format=" + format.text() + say(kAs, static_cast<size_t>(as)) + say(kForm, form) + say(kScale, peak) + say(kShift, shift) + say(kRound, static_cast<size_t>(round)) + " name=" + name;
}

bool filter_ask_parse(std::string_view line, FilterAsk* out, std::string* why) {
    FilterAsk ask = *out;
    for (const std::string_view word : str_split(line, ' ')) {
        if (word.empty()) continue;
        const size_t eq = word.find('=');
        const std::string_view key = word.substr(0, eq), value = eq == std::string_view::npos ? std::string_view{} : word.substr(eq + 1);
        size_t i = 0;
        if (key == "format") {
            if (!num_format_parse(value, &ask.format, why)) return false;
            if (ask.format.kind == NumFormat::kUnsigned) return *why = "coefficients have signs: Q1.15 or i16, not " + ask.format.text(), false;
            if (ask.format.bits < 2) return *why = "a coefficient has 2 to 64 bits", false;
        } else if (key == "as") {
            if (!chosen(kAs, value, &i, why)) return false;
            ask.as = static_cast<FilterAs>(i);
        } else if (key == "form") {
            if (!chosen(kForm, value, &i, why)) return false;
            ask.form = static_cast<FilterAsk::Form>(i);
        } else if (key == "scale") {
            if (!chosen(kScale, value, &i, why)) return false;
            ask.peak = i == 1;
        } else if (key == "shift") {
            if (!chosen(kShift, value, &i, why)) return false;
            ask.shift = i == 1;
        } else if (key == "round") {
            if (!chosen(kRound, value, &i, why)) return false;
            ask.round = static_cast<NumRound>(i);
        } else if (key == "name") {
            if (value.empty() || filter_name(value) != value) return *why = "a name is letters, digits and single _, a letter first", false;
            ask.name = value;
        } else {
            return *why = "\"" + std::string(word) + "\": the options are format, as, form, scale, shift, round and name", false;
        }
    }
    *out = std::move(ask);
    return true;
}

bool filter_quantize(const Filter& f, const FilterAsk& ask, QuantFilter* out, std::string* why) {
    QuantFilter q;
    q.ask = ask;
    for (const FilterSection& s : f.sections)
        for (const std::vector<double>* v : {&s.b, &s.a})
            if (!std::ranges::all_of(*v, [](double x) { return std::isfinite(x); })) return *why = "it has a coefficient that is not a number", false;
    if (f.sections.empty() || std::ranges::any_of(f.sections, [](const FilterSection& s) { return std::ranges::all_of(s.b, [](double v) { return v == 0; }); }))
        return *why = "it passes nothing: all of a section's b are 0", false;
    const bool one_fir = f.fir() && f.sections.size() == 1;
    if (ask.form == FilterAsk::kDirect) q.before = filter_joined(f);
    else if (one_fir) {
        if (ask.form == FilterAsk::kSections) return *why = "an FIR filter is one section: form=direct", false;
        q.before = f;
    } else if (!filter_split(f, &q.before, why)) return false;
    if (q.before.fir() && q.before.sections.size() == 1) q.before.sections[0].a.clear();
    if (ask.peak && !scale_peaks(&q.before)) return *why = "it passes nothing", false;

    q.after = q.before;
    for (FilterSection& s : q.after.sections) {
        QuantSection& w = q.sections.emplace_back();
        w.b = encoded(s.b, ask, &w.b_shift, &q.clipped);
        w.a = encoded(s.a, ask, &w.a_shift, &q.clipped);
        s.b = decoded(w.b, ask.format, w.b_shift);
        s.a = decoded(w.a, ask.format, w.a_shift);
    }
    q.radius_before = filter_radius(q.before);
    q.radius_after = filter_radius(q.after);
    *out = std::move(q);
    return true;
}

FilterResponse filter_response(const QuantFilter& q) {
    FilterResponse r;
    r.hertz = q.before.fs > 0;
    const std::vector<double> w = grid(q.before);
    std::vector<double> x, y;
    double peak = 0, most = 0;
    for (const double at : w) {
        r.at.push_back(at / std::numbers::pi * (r.hertz ? q.before.fs / 2 : 1));
        x.push_back(gain_at(q.before, at));
        y.push_back(gain_at(q.after, at));
        peak = std::max(peak, x.back());
        most = std::max(most, y.back());
    }
    r.silent = most == 0;
    const double least = peak * std::pow(10, -kFloorDb / 20);
    auto db = [&](double g) { return 20 * std::log10(std::max(g, least > 0 ? least : 1e-300)); };
    for (size_t i = 0; i < w.size(); ++i) {
        r.before.push_back(db(x[i]));
        r.after.push_back(db(y[i]));
        if (const double off = std::fabs(r.after[i] - r.before[i]); x[i] >= peak * std::numbers::sqrt2 / 2 && off > r.off) r.off = off, r.off_at = r.at[i];
    }
    return r;
}

std::string filter_said(const QuantFilter& q, const FilterResponse& r, bool* bad) {
    const std::string format = q.ask.format.text();
    const size_t n = q.sections.size();
    *bad = true;
    // (Enough digits that the two differ, and that 1 is not said of less.)
    auto pole = [](double v) {
        for (int digits = 4; digits < 17; ++digits)
            if (const std::string s = number(v, digits); (std::stod(s) >= 1) == (v >= 1) && (std::stod(s) == 1) == (v == 1)) return s;
        return number(v, 17);
    };
    std::string s = q.ask.name + " in " + format + (q.before.fir() && n == 1 ? ", " + std::to_string(q.sections[0].b.size()) + " taps" : ", " + std::to_string(n) + (n == 1 ? " section" : " sections"));
    if (q.broken()) {
        s += ": rounding makes it UNSTABLE (its furthest pole goes from " + pole(q.radius_before) + " to " + pole(q.radius_after) + "). Give it more bits";
        if (n == 1 && q.before.order() > 2) s += ", or form=sections";
        if (!q.ask.shift && q.clipped) s += ", or shift=auto";
    } else if (q.unstable()) {
        s += ": unstable, and it was before rounding (its furthest pole is at " + pole(q.radius_before) + ")";
    } else if (r.silent) {
        s += ": it passes nothing, every b of a section is rounded to 0";
    } else {
        *bad = q.clipped > 0;
        s += ": at most " + number(r.off, 2) + " dB off in its passband" + (r.off > 0 ? " (at " + number(r.off_at, 4) + (r.hertz ? " Hz)" : " of half the sample rate)") : "");
    }
    if (q.clipped) s += "; " + std::to_string(q.clipped) + (q.clipped == 1 ? " coefficient does" : " coefficients do") + " not fit in " + format;
    return s;
}

}  // namespace blit

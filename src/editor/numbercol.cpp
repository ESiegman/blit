#include "numbercol.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "calc.hpp"

namespace blit {

namespace {

using Wide = __int128;

bool digit10(char c) { return c >= '0' && c <= '9'; }
bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool in_word(char c) { return digit10(c) || letter(c) || c == '_' || static_cast<unsigned char>(c) >= 0x80; }

std::string digits_of(u64 v, int base, bool upper) {
    std::string out;
    do {
        const int d = static_cast<int>(v % static_cast<u64>(base));
        out += static_cast<char>(d < 10 ? '0' + d : (upper ? 'A' : 'a') + d - 10);
        v /= static_cast<u64>(base);
    } while (v);
    std::ranges::reverse(out);
    return out;
}

std::string grouped(const std::string& digits, const NumberStyle& s) {
    if (!s.sep || !s.group) return digits;
    std::string out;
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i && (digits.size() - i) % s.group == 0) out += s.sep;
        out += digits[i];
    }
    return out;
}

// An integer written in a style. False: it does not fit the style's size,
// or 64 bits.
bool write_int(Wide v, const NumberStyle& s, std::string* out, std::string* why) {
    const bool neg = v < 0;
    const Wide mag = neg ? -v : v;
    if (mag > static_cast<Wide>(~0ull)) {
        *why = "a result is larger than 64 bits";
        return false;
    }
    const u64 m = static_cast<u64>(mag);
    std::string digits = digits_of(m, s.base, s.upper);
    if (s.bits > 0 && (neg || (s.bits < 64 && m >> s.bits))) {
        *why = std::string(neg ? "-" : "") + digits_of(m, 10, false) + " does not fit in " + std::to_string(s.bits) + " bits";
        return false;
    }
    if (digits.size() < s.width) digits.insert(0, s.width - digits.size(), '0');
    *out = (neg ? "-" : "") + s.prefix + grouped(digits, s) + s.suffix;
    return true;
}

// The shortest that reads back as v.
std::string shortest(double v) {
    char b[64];
    for (int p = 1; p <= 17; ++p) {
        std::snprintf(b, sizeof b, "%.*g", p, v);
        if (std::strtod(b, nullptr) == v) break;
    }
    return b;
}

// The digits after the point in the shortest writing of v (-1: it takes an exponent).
int decimals_of(double v) {
    const std::string s = shortest(v);
    if (s.contains('e')) return -1;
    const size_t p = s.find('.');
    return p == std::string::npos ? 0 : static_cast<int>(s.size() - p - 1);
}

// A floating-point number in a style, with at least the style's digits
// after the point, and `most` where it needs them.
std::string write_real(double v, const NumberStyle& s, int most) {
    std::string out;
    if (s.exponent || most < 0 || most > 15) {
        out = shortest(v);
        if (!out.contains('.') && !out.contains('e')) out += ".0";
    } else {
        char b[400];
        std::snprintf(b, sizeof b, "%.*f", std::max(most, s.decimals), v);
        out = b;
        if (const size_t p = out.find('.'); p != std::string::npos) {
            const size_t least = p + 1 + static_cast<size_t>(std::max(s.decimals, 0));
            while (out.size() > least && out.back() == '0') out.pop_back();
            if (out.back() == '.' && s.decimals < 0) out.pop_back();
        } else if (s.decimals == 0) {
            out += '.';  // (1. stays a floating-point number)
        }
        if (out.starts_with('-') && std::strtod(out.c_str(), nullptr) == 0) out.erase(0, 1);  // (-0.0)
    }
    const size_t sign = out.starts_with('-') ? 1 : 0;
    size_t whole = std::min(out.find_first_of(".e"), out.size()) - sign;
    if (s.bare_point && whole == 1 && out[sign] == '0' && out.size() > sign + 1) {
        out.erase(sign, 1);
    } else {
        std::string head = out.substr(sign, whole);
        if (head.size() < s.width) head.insert(0, s.width - head.size(), '0');
        out = out.substr(0, sign) + s.prefix + grouped(head, s) + out.substr(sign + whole);
    }
    return out + s.suffix;
}

// The number at line[i], a digit or a point, its sign left out; false: none.
bool read_at(std::string_view line, size_t i, bool c_octal, ColumnNumber* out) {
    NumberLit n;
    ColumnNumber c;
    size_t shift = 0;
    std::string with;
    if (line[i] == '.') {  // (.5: read as 0.5)
        with = "0" + std::string(line.substr(i, 64));
        shift = 1;
        if (!number_at(with, 0, &n, false) || !n.is_float) return false;
        c.style.bare_point = true;
    } else if (!number_at(line, i, &n, c_octal) || n.start != i) {
        return false;
    }
    const std::string_view from = shift ? std::string_view(with) : line;
    c.start = i;
    c.end = (shift ? i : 0) + n.end - shift;  // (`with` starts at i)
    if (n.end < from.size() && (in_word(from[n.end]) || (from[n.end] == '.' && n.is_float))) return false;
    std::string_view body = from.substr(n.start, n.end - n.start);
    NumberStyle& s = c.style;
    s.base = n.base;
    if (n.verilog) {
        s.prefix = n.width + n.suffix;
        s.bits = n.width.empty() ? 0 : std::atoi(n.width.c_str());
        if (s.bits > 64) s.bits = 0;
    } else {
        s.suffix = n.suffix;
        body.remove_suffix(n.suffix.size());
        if (!n.is_float && n.base != 10) s.prefix = std::string(body.substr(0, n.base == 8 && digit10(body[1]) ? 1 : 2));
    }
    body.remove_prefix(s.prefix.size());
    if (n.is_float) {
        c.is_real = true;
        c.real = n.fvalue;
        const size_t e = body.find_first_of("eE"), p = body.find('.');
        if (std::ranges::count(body, '.') > 1) return false;
        s.exponent = e != std::string_view::npos;
        s.decimals = p == std::string_view::npos ? -1 : static_cast<int>(std::min(e, body.size()) - p - 1);
        body = body.substr(0, std::min({p, e, body.size()}));
    }
    std::string digits;
    size_t last_sep = std::string_view::npos;
    for (size_t k = 0; k < body.size(); ++k) {
        if (body[k] == '\'' || body[k] == '_') s.sep = body[k], last_sep = k;
        else digits += body[k];
        if (body[k] >= 'A' && body[k] <= 'F') s.upper = true;
    }
    if (last_sep != std::string_view::npos) s.group = body.size() - last_sep - 1;
    if (digits.size() > 1 && digits[0] == '0') s.width = digits.size();
    if (!c.is_real) {
        Wide v = 0;
        for (const char d : digits) {
            const int x = digit10(d) ? d - '0' : (d | 0x20) - 'a' + 10;
            v = v * s.base + x;
            if (v > static_cast<Wide>(~0ull)) {
                c.too_large = true;
                break;
            }
        }
        c.value = static_cast<u64>(v);
    }
    *out = c;
    return true;
}

Wide signed_value(const ColumnNumber& n) { return n.negative ? -static_cast<Wide>(n.value) : static_cast<Wide>(n.value); }
double real_value(const ColumnNumber& n) { return n.is_real ? n.real : static_cast<double>(signed_value(n)); }

bool too_large(const std::vector<ColumnNumber>& numbers, std::string* why) {
    if (!std::ranges::any_of(numbers, &ColumnNumber::too_large)) return false;
    *why = "a number there is larger than 64 bits";
    return true;
}

}  // namespace

std::vector<ColumnNumber> numbers_in(std::string_view line, size_t from, size_t to, bool c_octal) {
    std::vector<ColumnNumber> out;
    to = std::min(to, line.size());
    for (size_t i = from; i < to;) {
        const char before = i ? line[i - 1] : ' ';
        // (Not a printf format's precision: %.2f.)
        const bool point = line[i] == '.' && before != '%' && i + 1 < to && digit10(line[i + 1]);
        if (!in_word(line[i]) && !point) {
            ++i;
            continue;
        }
        ColumnNumber n;
        if (!in_word(before) && before != '.' && read_at(line, i, c_octal, &n) && n.end <= to) {
            // A sign of its own: after nothing a number could be taken from.
            if (before == '-' && i - 1 >= from) {
                size_t k = i - 1;
                const bool apart = k > 0 && (line[k - 1] == ' ' || line[k - 1] == '\t');
                const char left = k ? line[k - 1] : ' ';
                if (apart || k == 0 || !(in_word(left) || left == ')' || left == ']' || left == '}' || left == '.' || left == '\'' || left == '"' || left == '-')) {
                    n.negative = true;
                    n.real = -n.real;
                    n.start = k;
                }
            }
            i = n.end;
            out.push_back(std::move(n));
            continue;
        }
        // Not a number: past the word it is in, its points with it.
        while (i < line.size() && (in_word(line[i]) || (line[i] == '.' && i + 1 < line.size() && digit10(line[i + 1])))) ++i;
    }
    return out;
}

bool numbers_changed(const std::vector<ColumnNumber>& numbers, bool multiply, std::string_view amount, std::vector<std::string>* out, std::string* why) {
    out->clear();
    CalcValue by;
    if (!calc_eval(amount, &by, why)) return false;
    if (too_large(numbers, why)) return false;
    if (by.is_float && !std::isfinite(by.f)) {
        *why = "that is not a number";
        return false;
    }
    const double x = by.is_float ? by.f : static_cast<double>(by.i);
    const int by_decimals = by.is_float ? decimals_of(by.f) : 0;
    // How the column's numbers of a base are written, for one that does not
    // show it itself (0x10 beside 0x0F: two digits; 0x10 beside 0xFF: capitals).
    auto column = [&](const NumberStyle& s, bool* padded, bool* upper) {
        bool lower = false;
        for (const ColumnNumber& n : numbers) {
            if (n.is_real || n.style.base != s.base || n.style.prefix != s.prefix) continue;
            *padded = *padded || n.style.width;
            *upper = *upper || n.style.upper;
            lower = lower || (!n.style.upper && !n.style.width && digits_of(n.value, n.style.base, false).find_first_of("abcdef") != std::string::npos);
        }
        *upper = *upper && !lower;
    };
    for (const ColumnNumber& n : numbers) {
        NumberStyle s = n.style;
        std::string text;
        if (!n.is_real) {
            bool padded = false, upper = false;
            column(s, &padded, &upper);
            s.upper = s.upper || upper;
            if (padded && !s.width && s.base != 10) s.width = digits_of(n.value, s.base, false).size();
            Wide r = 0;
            bool whole = !by.is_float;
            if (whole) {
                r = multiply ? signed_value(n) * by.i : signed_value(n) + by.i;
            } else {
                const double v = multiply ? real_value(n) * x : real_value(n) + x;
                if (std::abs(v) < 9e15 && v == std::rint(v)) whole = true, r = static_cast<Wide>(v);
            }
            if (whole) {
                if (!write_int(r, s, &text, why)) return false;
            } else if (s.base != 10 || !s.suffix.empty() || !s.prefix.empty()) {
                *why = "a result is not a whole number, and " + std::string(s.base != 10 ? "only a decimal one" : "a number written so") + (s.base != 10 ? " can have a fraction" : " has no fraction");
                return false;
            } else {
                text = write_real(multiply ? real_value(n) * x : real_value(n) + x, s, by_decimals);
            }
        } else {
            const double v = multiply ? n.real * x : n.real + x;
            if (!std::isfinite(v)) {
                *why = "a result is too large";
                return false;
            }
            const int own = std::max(s.decimals, 0);
            text = write_real(v, s, by_decimals < 0 ? -1 : multiply ? own + by_decimals : std::max(own, by_decimals));
        }
        out->push_back(std::move(text));
    }
    return true;
}

bool numbers_sum(const std::vector<ColumnNumber>& numbers, std::vector<std::string>* rows, std::string* why) {
    rows->clear();
    if (numbers.empty()) {
        *why = "no numbers there";
        return false;
    }
    if (too_large(numbers, why)) return false;
    if (std::ranges::any_of(numbers, &ColumnNumber::is_real)) {
        long double sum = 0;
        NumberStyle s;
        s.decimals = 0;
        for (const ColumnNumber& n : numbers) {
            sum += static_cast<long double>(real_value(n));
            s.decimals = std::max(s.decimals, n.style.decimals);
            s.exponent = s.exponent || n.style.exponent;
        }
        rows->push_back(write_real(static_cast<double>(sum), s, s.decimals));
        return true;
    }
    Wide sum = 0;
    for (const ColumnNumber& n : numbers) sum += signed_value(n);
    NumberStyle dec, hex, bin;
    hex.base = 16, hex.prefix = "0x";
    bin.base = 2, bin.prefix = "0b";
    const int base = numbers[0].style.base;
    const bool same = std::ranges::all_of(numbers, [&](const ColumnNumber& n) { return n.style.base == base; });
    if (same) hex.upper = std::ranges::any_of(numbers, [](const ColumnNumber& n) { return n.style.upper; });
    std::vector<NumberStyle> ways = {dec, hex, bin};
    if (same && base == 16) std::swap(ways[0], ways[1]);
    if (same && base == 2) std::rotate(ways.begin(), ways.begin() + 2, ways.end());
    for (const NumberStyle& s : ways) {
        std::string text;
        if (!write_int(sum, s, &text, why)) return false;
        rows->push_back(std::move(text));
    }
    return true;
}

bool number_written(const NumberStyle& s, bool negative, u64 value, std::string* out, std::string* why) {
    return write_int(negative ? -static_cast<Wide>(value) : static_cast<Wide>(value), s, out, why);
}

std::string number_written(const NumberStyle& s, double value) { return write_real(value, s, decimals_of(value)); }

bool number_sequence(std::string_view typed, size_t count, std::vector<std::string>* out, std::string* why) {
    out->clear();
    std::vector<std::string> words;
    for (size_t i = 0; i < typed.size();) {
        if (typed[i] == ' ' || typed[i] == '\t' || typed[i] == ',') {
            ++i;
            continue;
        }
        const size_t e = std::min(typed.find_first_of(" \t,", i), typed.size());
        words.emplace_back(typed.substr(i, e - i));
        i = e;
    }
    if (words.empty() || words.size() > 4) {
        *why = words.empty() ? "no start given" : "a start, a step, a base and a width are all it takes";
        return false;
    }
    // (001 counts 008, 009, 010: not octal here.)
    auto number = [&](const std::string& w, ColumnNumber* n) {
        const std::string_view bare = std::string_view(w).substr(w.starts_with('+') ? 1 : 0);
        const std::vector<ColumnNumber> found = numbers_in(bare, 0, bare.size(), false);
        if (found.size() == 1 && found[0].start == 0 && found[0].end == bare.size() && !found[0].too_large) return *n = found[0], true;
        *why = "\"" + w + "\" is not a number";
        return false;
    };
    ColumnNumber start, step;
    step.value = 1;
    if (!number(words[0], &start) || (words.size() > 1 && !number(words[1], &step))) return false;
    NumberStyle s = start.style;
    const bool real = start.is_real || step.is_real;
    if (words.size() > 2) {
        const std::string& w = words[2];
        std::string low = w;
        for (char& c : low) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
        int base = 0;
        std::string prefix;
        if (low == "hex" || low == "h") base = 16;
        else if (low == "dec" || low == "d") base = 10;
        else if (low == "oct" || low == "o") base = 8;
        else if (low == "bin" || low == "b") base = 2;
        else if (low == "0x") base = 16, prefix = w;
        else if (low == "0b") base = 2, prefix = w;
        else if (low == "0o") base = 8, prefix = w;
        else if (std::ranges::all_of(low, digit10) && low.size() <= 2) base = std::atoi(low.c_str());
        if (base < 2 || base > 36) {
            *why = "\"" + w + "\" is not a base: 2 to 36, hex, dec, oct, bin, 0x, 0b or 0o";
            return false;
        }
        if (real && base != 10) {
            *why = "only decimal numbers have a fraction";
            return false;
        }
        if (base != s.base || !prefix.empty()) {
            const bool upper = s.upper;
            s = {};
            s.base = base;
            s.prefix = prefix;
            s.upper = upper;
        }
        if (w == "HEX" || w == "H") s.upper = true;
    }
    if (words.size() > 3) {
        const std::string& w = words[3];
        const int width = std::ranges::all_of(w, digit10) && w.size() <= 2 ? std::atoi(w.c_str()) : -1;
        if (width < 0 || width > 64) {
            *why = "\"" + w + "\" is not a width: 0 to 64 digits";
            return false;
        }
        s.width = static_cast<size_t>(width);
    }
    for (size_t i = 0; i < count; ++i) {
        std::string text;
        if (real) {
            const int a = start.is_real ? start.style.decimals : 0, b = step.is_real ? step.style.decimals : 0;
            NumberStyle r = s;
            r.exponent = r.exponent || step.style.exponent;
            r.decimals = std::max(a, b);
            text = write_real(real_value(start) + static_cast<double>(i) * real_value(step), r, r.decimals);
        } else {
            if (!write_int(signed_value(start) + static_cast<Wide>(i) * signed_value(step), s, &text, why)) return out->clear(), false;
        }
        out->push_back(std::move(text));
    }
    return true;
}

}  // namespace blit

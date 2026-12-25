#include "cellslider.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>

#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kNone = std::string_view::npos;

bool number(std::string_view s, double* out) {
    s = str_trim(s);
    if (s.starts_with('+')) s.remove_prefix(1);
    const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), *out);
    return !s.empty() && ec == std::errc() && end == s.data() + s.size() && std::isfinite(*out);
}

// How many decimals a step takes to be written.
int decimals_of(double v) {
    double x = std::fabs(v);
    for (int d = 0; d < 12; ++d, x *= 10)
        if (std::fabs(x - std::round(x)) < 1e-6 * std::max(1.0, x)) return d;
    return 12;
}

bool whole(std::string_view literal) { return literal.find_first_of(".eE") == kNone; }

// The number at the end of what is before a comment, given to a name.
bool given(std::string_view code, size_t* at, size_t* end) {
    code = str_trim_right(code);
    while (code.ends_with(';') || code.ends_with(',')) code = str_trim_right(code.substr(0, code.size() - 1));
    size_t from = code.size();
    while (from && ((code[from - 1] >= '0' && code[from - 1] <= '9') || code[from - 1] == '.' || code[from - 1] == 'e' || code[from - 1] == 'E' ||
                    ((code[from - 1] == '-' || code[from - 1] == '+') && (from == code.size() || code[from] != ' '))))
        --from;
    double v = 0;
    if (from == code.size() || !number(code.substr(from), &v)) return false;
    // (n = 5, n: int = 5, n := 5, n <- 5; not n == 5, n <= 5.)
    const std::string_view before = str_trim_right(code.substr(0, from));
    const bool gives = before.ends_with("<-") || (before.ends_with('=') && before.size() > 1 && std::string_view("=<>!~+-*/%").find(before[before.size() - 2]) == kNone);
    if (!gives || str_trim(before.substr(0, before.size() - (before.ends_with("<-") ? 2 : 1))).empty()) return false;
    *at = from, *end = code.size();
    return true;
}

// Where the comment that starts with `word` ("@slider") starts; and what is after the word.
size_t comment_with(std::string_view line, std::string_view word, std::string_view* after) {
    const size_t w = line.rfind(word);
    if (w == kNone || (w + word.size() < line.size() && line[w + word.size()] != ' ' && line[w + word.size()] != '\t' && line[w + word.size()] != '{')) return kNone;
    const std::string_view before = str_trim_right(line.substr(0, w));
    *after = str_trim(line.substr(w + word.size()));
    for (const std::string_view mark : {"//", "--", "#", "%"})
        if (before.ends_with(mark)) {
            size_t at = before.size() - mark.size();
            while (at && line[at - 1] == mark[0]) --at;  // (## or %% too)
            return at;
        }
    return kNone;
}

// A value of Colab's {type:"slider", min:0, max:10}: its text, without quotes.
std::string_view field(std::string_view in, std::string_view name) {
    for (std::string_view part : str_split(in, ',')) {
        const size_t colon = part.find(':');
        if (colon == kNone) continue;
        const auto bare = [](std::string_view s) {
            s = str_trim(s);
            if (s.size() >= 2 && (s[0] == '"' || s[0] == '\'') && s.back() == s[0]) s = s.substr(1, s.size() - 2);
            return s;
        };
        if (bare(part.substr(0, colon)) == name) return bare(part.substr(colon + 1));
    }
    return {};
}

std::string plain(double v) {
    char b[64];
    std::snprintf(b, sizeof b, "%.*f", decimals_of(v), v);
    return b;
}

// The first of 1, 2, 5, 10, 20... that is no less.
double round_up(double v) {
    const double ten = std::pow(10, std::floor(std::log10(v) + 1e-9));
    for (const double k : {1.0, 2.0, 5.0})
        if (v <= k * ten * (1 + 1e-9)) return k * ten;
    return 10 * ten;
}

}  // namespace

std::optional<CellSlider> cell_slider(std::string_view line) {
    if (line.size() > 4096 || line.find('@') == kNone) return {};
    if (const std::string_view code = str_trim(line); code.starts_with('#') || code.starts_with("//") || code.starts_with("--") || code.starts_with('%')) return {};  // (commented out)
    std::string_view said, low, high, step;
    size_t comment = comment_with(line, "@slider", &said);
    if (comment != kNone) {
        const size_t dots = said.find("..");
        if (dots == kNone) return {};
        low = str_trim(said.substr(0, dots)), high = str_trim(said.substr(dots + 2));
        if (const size_t s = high.find("step"); s != kNone) step = str_trim(high.substr(s + 4)), high = str_trim(high.substr(0, s));
    } else {
        comment = comment_with(line, "@param", &said);
        const size_t open = said.find('{'), shut = said.find('}');
        if (comment == kNone || open == kNone || shut == kNone || shut < open) return {};
        said = said.substr(open + 1, shut - open - 1);
        if (field(said, "type") != "slider") return {};
        low = field(said, "min"), high = field(said, "max"), step = field(said, "step");
        if (low.empty()) low = "0";
        if (high.empty()) high = "100";
    }
    CellSlider out;
    if (!given(line.substr(0, comment), &out.at, &out.end)) return {};
    const std::string_view literal = line.substr(out.at, out.end - out.at);
    if (!number(literal, &out.value) || !number(low, &out.low) || !number(high, &out.high) || !(out.high > out.low)) return {};
    if (step.empty()) out.step = whole(literal) && whole(low) && whole(high) ? 1 : std::pow(10, std::floor(std::log10((out.high - out.low) / 100) + 1e-9));
    else if (!number(step, &out.step) || !(out.step > 0)) return {};
    out.decimals = std::max(decimals_of(out.step), decimals_of(out.low));
    if (!whole(literal)) out.decimals = std::max(out.decimals, 1);  // (5.0 stays a number with a point)
    out.name = str_trim(line.substr(0, out.at));
    out.comment = comment;
    return out;
}

std::string slider_text(const CellSlider& s, double value) {
    const double steps = std::floor((s.high - s.low) / s.step + 1e-9);
    // (The range's end is on it, though no step from its start may be.)
    double v = value >= s.high ? s.high : s.low + std::clamp(std::round((value - s.low) / s.step), 0.0, steps) * s.step;
    if (std::fabs(v) < s.step * 1e-6) v = 0;  // (no -0)
    char b[400];
    std::snprintf(b, sizeof b, "%.*f", v == s.high ? std::max(s.decimals, decimals_of(s.high)) : s.decimals, v);
    return b;
}

double slider_part(const CellSlider& s) { return std::clamp((s.value - s.low) / (s.high - s.low), 0.0, 1.0); }
double slider_value(const CellSlider& s, double part) { return s.low + std::clamp(part, 0.0, 1.0) * (s.high - s.low); }

std::string slider_comment(std::string_view line, std::string_view comment) {
    size_t at = 0, end = 0;
    double v = 0;
    if (comment.empty() || line.size() > 4096 || !given(line, &at, &end)) return {};
    if (line.substr(0, at).find(comment) != kNone) return {};  // (the number is in a comment)
    const std::string_view literal = line.substr(at, end - at);
    if (!number(literal, &v)) return {};
    const double size = std::fabs(v);
    double high = size > 0 ? round_up(2 * size) : whole(literal) ? 10 : 1;
    if (whole(literal)) high = std::max(high, 10.0);
    if (!(high < 1e12) || high < 1e-9) return {};
    std::string text = "  " + std::string(comment) + " @slider " + (v < 0 ? "-" + plain(high) : "0") + ".." + plain(high);
    return text;
}

}  // namespace blit

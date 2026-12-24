#include "colourvalue.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numbers>
#include <utility>

namespace blit {

namespace {

// CSS's names, in order.
constexpr struct {
    std::string_view name;
    u32 rgb;
} kNames[] = {
    {"aliceblue", 0xf0f8ff}, {"antiquewhite", 0xfaebd7}, {"aqua", 0x00ffff}, {"aquamarine", 0x7fffd4}, {"azure", 0xf0ffff}, {"beige", 0xf5f5dc},
    {"bisque", 0xffe4c4}, {"black", 0x000000}, {"blanchedalmond", 0xffebcd}, {"blue", 0x0000ff}, {"blueviolet", 0x8a2be2}, {"brown", 0xa52a2a},
    {"burlywood", 0xdeb887}, {"cadetblue", 0x5f9ea0}, {"chartreuse", 0x7fff00}, {"chocolate", 0xd2691e}, {"coral", 0xff7f50}, {"cornflowerblue", 0x6495ed},
    {"cornsilk", 0xfff8dc}, {"crimson", 0xdc143c}, {"cyan", 0x00ffff}, {"darkblue", 0x00008b}, {"darkcyan", 0x008b8b}, {"darkgoldenrod", 0xb8860b},
    {"darkgray", 0xa9a9a9}, {"darkgreen", 0x006400}, {"darkgrey", 0xa9a9a9}, {"darkkhaki", 0xbdb76b}, {"darkmagenta", 0x8b008b}, {"darkolivegreen", 0x556b2f},
    {"darkorange", 0xff8c00}, {"darkorchid", 0x9932cc}, {"darkred", 0x8b0000}, {"darksalmon", 0xe9967a}, {"darkseagreen", 0x8fbc8f}, {"darkslateblue", 0x483d8b},
    {"darkslategray", 0x2f4f4f}, {"darkslategrey", 0x2f4f4f}, {"darkturquoise", 0x00ced1}, {"darkviolet", 0x9400d3}, {"deeppink", 0xff1493},
    {"deepskyblue", 0x00bfff}, {"dimgray", 0x696969}, {"dimgrey", 0x696969}, {"dodgerblue", 0x1e90ff}, {"firebrick", 0xb22222}, {"floralwhite", 0xfffaf0},
    {"forestgreen", 0x228b22}, {"fuchsia", 0xff00ff}, {"gainsboro", 0xdcdcdc}, {"ghostwhite", 0xf8f8ff}, {"gold", 0xffd700}, {"goldenrod", 0xdaa520},
    {"gray", 0x808080}, {"green", 0x008000}, {"greenyellow", 0xadff2f}, {"grey", 0x808080}, {"honeydew", 0xf0fff0}, {"hotpink", 0xff69b4}, {"indianred", 0xcd5c5c},
    {"indigo", 0x4b0082}, {"ivory", 0xfffff0}, {"khaki", 0xf0e68c}, {"lavender", 0xe6e6fa}, {"lavenderblush", 0xfff0f5}, {"lawngreen", 0x7cfc00},
    {"lemonchiffon", 0xfffacd}, {"lightblue", 0xadd8e6}, {"lightcoral", 0xf08080}, {"lightcyan", 0xe0ffff}, {"lightgoldenrodyellow", 0xfafad2},
    {"lightgray", 0xd3d3d3}, {"lightgreen", 0x90ee90}, {"lightgrey", 0xd3d3d3}, {"lightpink", 0xffb6c1}, {"lightsalmon", 0xffa07a}, {"lightseagreen", 0x20b2aa},
    {"lightskyblue", 0x87cefa}, {"lightslategray", 0x778899}, {"lightslategrey", 0x778899}, {"lightsteelblue", 0xb0c4de}, {"lightyellow", 0xffffe0},
    {"lime", 0x00ff00}, {"limegreen", 0x32cd32}, {"linen", 0xfaf0e6}, {"magenta", 0xff00ff}, {"maroon", 0x800000}, {"mediumaquamarine", 0x66cdaa},
    {"mediumblue", 0x0000cd}, {"mediumorchid", 0xba55d3}, {"mediumpurple", 0x9370db}, {"mediumseagreen", 0x3cb371}, {"mediumslateblue", 0x7b68ee},
    {"mediumspringgreen", 0x00fa9a}, {"mediumturquoise", 0x48d1cc}, {"mediumvioletred", 0xc71585}, {"midnightblue", 0x191970}, {"mintcream", 0xf5fffa},
    {"mistyrose", 0xffe4e1}, {"moccasin", 0xffe4b5}, {"navajowhite", 0xffdead}, {"navy", 0x000080}, {"oldlace", 0xfdf5e6}, {"olive", 0x808000},
    {"olivedrab", 0x6b8e23}, {"orange", 0xffa500}, {"orangered", 0xff4500}, {"orchid", 0xda70d6}, {"palegoldenrod", 0xeee8aa}, {"palegreen", 0x98fb98},
    {"paleturquoise", 0xafeeee}, {"palevioletred", 0xdb7093}, {"papayawhip", 0xffefd5}, {"peachpuff", 0xffdab9}, {"peru", 0xcd853f}, {"pink", 0xffc0cb},
    {"plum", 0xdda0dd}, {"powderblue", 0xb0e0e6}, {"purple", 0x800080}, {"rebeccapurple", 0x663399}, {"red", 0xff0000}, {"rosybrown", 0xbc8f8f},
    {"royalblue", 0x4169e1}, {"saddlebrown", 0x8b4513}, {"salmon", 0xfa8072}, {"sandybrown", 0xf4a460}, {"seagreen", 0x2e8b57}, {"seashell", 0xfff5ee},
    {"sienna", 0xa0522d}, {"silver", 0xc0c0c0}, {"skyblue", 0x87ceeb}, {"slateblue", 0x6a5acd}, {"slategray", 0x708090}, {"slategrey", 0x708090}, {"snow", 0xfffafa},
    {"springgreen", 0x00ff7f}, {"steelblue", 0x4682b4}, {"tan", 0xd2b48c}, {"teal", 0x008080}, {"thistle", 0xd8bfd8}, {"tomato", 0xff6347}, {"turquoise", 0x40e0d0},
    {"violet", 0xee82ee}, {"wheat", 0xf5deb3}, {"white", 0xffffff}, {"whitesmoke", 0xf5f5f5}, {"yellow", 0xffff00}, {"yellowgreen", 0x9acd32},
};

bool digit(char c) { return c >= '0' && c <= '9'; }
bool alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
bool word(char c) { return alpha(c) || digit(c); }
int hex_of(char c) { return digit(c) ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}
double unit(double v) { return std::clamp(v, 0.0, 1.0); }
u32 byte_of(double v) { return static_cast<u32>(std::lround(unit(v) * 255)); }
double turn(double degrees) {
    const double h = std::fmod(degrees, 360.0);
    return h < 0 ? h + 360 : h;
}

// ---------------------------------------------------------------- the spaces

double linear(double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); }
double gamma(double v) { return v <= 0.0031308 ? v * 12.92 : 1.055 * std::pow(v, 1 / 2.4) - 0.055; }

using Three = std::array<double, 3>;

Three to_hsl(const Colour& c) {
    const double hi = std::max({c.r, c.g, c.b}), lo = std::min({c.r, c.g, c.b}), l = (hi + lo) / 2;
    const double s = hi - lo < 1e-9 ? 0 : (hi - lo) / (1 - std::abs(2 * l - 1));
    return {colour_hsv(c).h, unit(s), l};
}
Colour from_hsl(double h, double s, double l) {
    const double v = l + s * std::min(l, 1 - l);
    return hsv_colour({h, v <= 0 ? 0 : 2 * (1 - l / v), v}, 1);
}

// (Björn Ottosson's Oklab.)
Three to_oklab(const Colour& c) {
    const double r = linear(c.r), g = linear(c.g), b = linear(c.b);
    const double l = std::cbrt(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b);
    const double m = std::cbrt(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b);
    const double s = std::cbrt(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b);
    return {0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s, 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s,
            0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s};
}
Colour from_oklab(double L, double A, double B) {
    const double l = std::pow(L + 0.3963377774 * A + 0.2158037573 * B, 3), m = std::pow(L - 0.1055613458 * A - 0.0638541728 * B, 3),
                 s = std::pow(L - 0.0894841775 * A - 1.2914855480 * B, 3);
    return {unit(gamma(4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s)), unit(gamma(-1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s)),
            unit(gamma(-0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s)), 1};
}
Three to_oklch(const Colour& c) {
    const Three lab = to_oklab(c);
    const double chroma = std::hypot(lab[1], lab[2]);
    return {lab[0], chroma < 5e-5 ? 0 : chroma, chroma < 5e-5 ? 0 : turn(std::atan2(lab[2], lab[1]) * 180 / std::numbers::pi)};
}

// A colour's first three numbers in a form's own terms, and back. (Percent
// signs and units are laid over these.)
Three form_values(ColourForm f, const Colour& c) {
    switch (f) {
        case ColourForm::kRgb:
        case ColourForm::kInts: return {c.r * 255, c.g * 255, c.b * 255};
        case ColourForm::kHsl: {
            const Three h = to_hsl(c);
            return {h[0], h[1] * 100, h[2] * 100};
        }
        case ColourForm::kHwb: return {colour_hsv(c).h, std::min({c.r, c.g, c.b}) * 100, (1 - std::max({c.r, c.g, c.b})) * 100};
        case ColourForm::kOklab: return to_oklab(c);
        case ColourForm::kOklch: return to_oklch(c);
        default: return {c.r, c.g, c.b};
    }
}
Colour form_colour(ColourForm f, const Three& v) {
    switch (f) {
        case ColourForm::kRgb:
        case ColourForm::kInts: return {unit(v[0] / 255), unit(v[1] / 255), unit(v[2] / 255), 1};
        case ColourForm::kHsl: return from_hsl(turn(v[0]), unit(v[1] / 100), unit(v[2] / 100));
        case ColourForm::kHwb: {
            double w = unit(v[1] / 100), k = unit(v[2] / 100);
            if (w + k > 1) {
                const double sum = w + k;
                w /= sum, k /= sum;
            }
            return hsv_colour({turn(v[0]), k >= 1 ? 0 : 1 - w / (1 - k), 1 - k}, 1);
        }
        case ColourForm::kOklab: return from_oklab(v[0], v[1], v[2]);
        case ColourForm::kOklch: return from_oklab(v[0], v[1] * std::cos(v[2] * std::numbers::pi / 180), v[1] * std::sin(v[2] * std::numbers::pi / 180));
        default: return {unit(v[0]), unit(v[1]), unit(v[2]), 1};
    }
}

// What 100% is of a form's number (0: an angle, which has none).
double whole(ColourForm f, size_t channel) {
    if (channel == 3) return 1;
    switch (f) {
        case ColourForm::kRgb: return 255;
        case ColourForm::kHsl:
        case ColourForm::kHwb: return channel == 0 ? 0 : 100;
        case ColourForm::kOklab: return channel == 0 ? 1 : 0.4;
        case ColourForm::kOklch: return channel == 0 ? 1 : channel == 1 ? 0.4 : 0;
        default: return 1;
    }
}

// ---------------------------------------------------------------- numbers

std::string fixed(double v, int decimals) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f", decimals, v);
    std::string s = buf;
    if (s.starts_with('-') && s.find_first_of("123456789") == std::string::npos) s.erase(0, 1);  // (-0.00)
    return s;
}
// The same with the zeros at its end dropped, but for `least` decimals.
std::string trimmed(double v, int decimals, int least) {
    std::string s = fixed(v, decimals);
    const size_t dot = s.find('.');
    if (dot == std::string::npos) return s;
    while (s.back() == '0' && s.size() - dot - 1 > static_cast<size_t>(least)) s.pop_back();
    if (s.back() == '.') s.pop_back();
    return s;
}

// ---------------------------------------------------------------- finding them

// The word of a line that says its numbers are a colour's: a part of a name
// (bgColor, clear_colour, kRgbTint), not of another word (accolored is one
// too, and does no harm).
bool colour_word(std::string_view low) {
    static constexpr std::string_view kThem[] = {"color", "colour", "rgb", "bgr", "tint", "palette", "albedo", "background", "foreground", "emissive", "diffuse", "specular", "ambient", "swatch"};
    return std::ranges::any_of(kThem, [&](std::string_view w) { return low.contains(w); });
}

struct Reader {
    std::string_view s;
    std::string low;  // the line in lower case
    std::string_view lang;
    bool sheet = false;  // a style sheet
    bool said = false;   // the line says colour somewhere
};

ColourOrder order_said(const Reader& r, bool number) {
    if (r.low.contains("argb")) return ColourOrder::kArgb;
    if (r.low.contains("abgr")) return ColourOrder::kAbgr;
    if (r.low.contains("bgra")) return ColourOrder::kBgra;
    if (r.low.contains("rgba")) return ColourOrder::kRgba;
    // (Qt's and Android's: #AARRGGBB.)
    if (r.lang == "qml" || r.lang == "xml" || r.lang == "kotlin") return ColourOrder::kArgb;
    return number ? ColourOrder::kArgb : ColourOrder::kRgba;
}

// Which part of the colour each two digits are, by the order.
std::array<u8, 4> places(ColourOrder o, bool eight) {
    switch (o) {
        case ColourOrder::kRgba: return {0, 1, 2, 3};
        case ColourOrder::kArgb: return eight ? std::array<u8, 4>{3, 0, 1, 2} : std::array<u8, 4>{0, 1, 2, 3};
        case ColourOrder::kAbgr: return eight ? std::array<u8, 4>{3, 2, 1, 0} : std::array<u8, 4>{2, 1, 0, 3};
        case ColourOrder::kBgra: return {2, 1, 0, 3};
    }
    return {0, 1, 2, 3};
}

Colour hex_colour(std::string_view digits, ColourOrder order) {
    const bool small = digits.size() <= 4;
    const size_t n = small ? digits.size() : digits.size() / 2;
    const std::array<u8, 4> at = places(order, n == 4);
    double v[4] = {0, 0, 0, 1};
    for (size_t i = 0; i < n; ++i) v[at[i]] = (small ? hex_of(digits[i]) * 17 : hex_of(digits[2 * i]) * 16 + hex_of(digits[2 * i + 1])) / 255.0;
    return {v[0], v[1], v[2], v[3]};
}

std::string hex_digits(const Colour& c, ColourOrder order, size_t digits, bool upper) {
    const double v[4] = {c.r, c.g, c.b, c.a};
    const bool four = digits == 4 || digits == 8;
    const std::array<u8, 4> at = places(order, four);
    std::string out;
    bool small = digits <= 4;
    for (size_t i = 0; i < (four ? 4u : 3u); ++i) {
        char buf[8];
        std::snprintf(buf, sizeof buf, upper ? "%02X" : "%02x", byte_of(v[at[i]]));
        out += buf;
        small = small && buf[0] == buf[1];
    }
    if (small) {
        std::string half;
        for (size_t i = 0; i < out.size(); i += 2) half += out[i];
        return half;
    }
    return out;
}

// #ff8800 at `at` (the #), or 0xFF8800 (the 0).
bool read_hex(const Reader& r, size_t at, ColourLit* out) {
    const std::string_view s = r.s;
    const bool number = s[at] == '0';
    if (number && (at + 2 >= s.size() || (s[at + 1] != 'x' && s[at + 1] != 'X'))) return false;
    const char before = at ? s[at - 1] : ' ';
    if (word(before) || before == '&' || before == '#' || (number && before == '.')) return false;  // (a#b, &#123;)
    const size_t from = at + (number ? 2 : 1);
    size_t to = from;
    while (to < s.size() && hex_of(s[to]) >= 0) ++to;
    const size_t n = to - from;
    if (number ? n != 6 && n != 8 : n != 3 && n != 4 && n != 6 && n != 8) return false;
    size_t past = to;
    if (number)
        while (past < s.size() && (s[past] == 'u' || s[past] == 'U' || s[past] == 'l' || s[past] == 'L')) ++past;
    if (past < s.size() && (word(s[past]) || (!number && s[past] == '-'))) return false;
    const std::string_view digits = s.substr(from, n);
    out->start = at, out->end = to;
    out->form = number ? ColourForm::kNumber : ColourForm::kHex;
    out->digits = n;
    out->upper = std::ranges::any_of(digits, [](char c) { return c >= 'A' && c <= 'F'; });
    if (std::ranges::all_of(digits, digit)) out->upper = number;  // (no letter to say)
    out->order = order_said(r, number);
    out->colour = hex_colour(digits, out->order);
    if (number) {
        out->sure = r.said;
        return true;
    }
    // (An issue's #123, a word of a comment's #facade: only where something says it is one.)
    size_t p = at;
    while (p > 0 && (s[p - 1] == ' ' || s[p - 1] == '\t')) --p;
    const char lead = p ? s[p - 1] : ' ';
    const bool value = lead == '"' || lead == '\'' || lead == '`' || lead == ':' || lead == '=' || lead == ',' || lead == '(' || lead == '[' || lead == '{' || lead == '>';
    const bool letters = !std::ranges::any_of(digits, digit), numbers = std::ranges::all_of(digits, digit);
    out->sure = r.sheet || r.said || (n >= 6 ? value || (!letters && !numbers) : before == '"' || before == '\'' || before == '`');
    return true;
}

// A number at `at` ("-0.5", ".5", "1e-3"): where it ends (`at`: none).
size_t number_end(std::string_view s, size_t at) {
    size_t i = at;
    if (i < s.size() && (s[i] == '-' || s[i] == '+')) ++i;
    const size_t from = i;
    size_t digits = 0;
    while (i < s.size() && digit(s[i])) ++i, ++digits;
    if (i < s.size() && s[i] == '.') {
        ++i;
        while (i < s.size() && digit(s[i])) ++i, ++digits;
    }
    if (!digits || (i == from + 2 && s[from] == '0' && i < s.size() && s[i] == 'x')) return at;
    if (i + 1 < s.size() && (s[i] == 'e' || s[i] == 'E') && (digit(s[i + 1]) || (s[i + 1] == '-' && i + 2 < s.size() && digit(s[i + 2])))) {
        i += 2;
        while (i < s.size() && digit(s[i])) ++i;
    }
    return i;
}

// The numbers between an opening bracket and its closer. False: something
// else is there, or not three or four of them.
struct Numbers {
    std::vector<ColourLit::Part> parts;
    std::vector<double> values;  // (as written, percent and unit not yet taken in)
    bool commas = false, dots = false, names = false, slash = false;
    size_t end = 0;  // past the closer
};
bool read_numbers(std::string_view s, size_t open, bool css, Numbers* out) {
    const char closer = s[open] == '(' ? ')' : s[open] == '{' ? '}' : ']';
    size_t i = open + 1;
    auto space = [&] {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    };
    for (;;) {
        space();
        if (i < s.size() && s[i] == closer && out->parts.size() >= 3) {
            out->end = i + 1;
            return true;
        }
        if (out->parts.size() == 4) return false;
        ColourLit::Part p;
        p.channel = static_cast<u8>(out->parts.size());
        if (!css && i < s.size() && ((s[i] == '.' && i + 1 < s.size() && alpha(s[i + 1])) || s[i] == '"' || alpha(s[i]))) {  // (its name: "red: 0.5", ".r = 0.5f", "r=1")
            size_t j = i;
            const bool quoted = s[j] == '"';
            if (s[j] == '.' || quoted) ++j;
            const size_t from = j;
            while (j < s.size() && word(s[j])) ++j;
            const std::string name = lower(s.substr(from, j - from));
            static constexpr std::string_view kLong[] = {"red", "green", "blue", "alpha"}, kShort[] = {"r", "g", "b", "a"};
            if (name != kLong[p.channel] && name != kShort[p.channel] && !(p.channel == 3 && name == "opacity")) return false;
            if (quoted && (j >= s.size() || s[j++] != '"')) return false;
            while (j < s.size() && s[j] == ' ') ++j;
            if (j >= s.size() || (s[j] != ':' && s[j] != '=')) return false;
            i = j + 1;
            out->names = true;
            space();
        }
        p.at = i;
        if (css && s.substr(i).starts_with("none")) {
            i += 4;
            out->values.push_back(0);
        } else {
            i = number_end(s, i);
            if (i == p.at) return false;
            const std::string_view text = s.substr(p.at, i - p.at);
            const size_t dot = text.find('.'), exp = text.find_first_of("eE");
            if (dot != std::string_view::npos) {
                p.decimals = static_cast<u8>(std::min<size_t>(9, std::min(exp, text.size()) - dot - 1));
                p.bare_dot = dot == 0 || text[dot - 1] == '-' || text[dot - 1] == '+';
                out->dots = true;
            }
            out->values.push_back(std::strtod(std::string(text).c_str(), nullptr));
        }
        p.end = i;
        if (i < s.size() && s[i] == '%') p.percent = true, ++i;
        else if (css) {
            const size_t from = i;
            while (i < s.size() && alpha(s[i])) ++i;
            const std::string_view u = s.substr(from, i - from);
            if (u == "turn") p.unit = 360;
            else if (u == "rad") p.unit = 180 / std::numbers::pi;
            else if (u == "grad") p.unit = 0.9;
            else if (!u.empty() && u != "deg") return false;
        } else {
            const size_t from = i;
            while (i < s.size() && word(s[i])) ++i;  // (f, F, h, u, _f32)
            const std::string u = lower(s.substr(from, i - from));
            if (!u.empty() && u != "f" && u != "h" && u != "u" && u != "lf" && u != "d" && u != "f32" && u != "f64" && u != "_f32" && u != "_f64" && u != "u8" && u != "_u8") return false;
        }
        out->parts.push_back(p);
        const size_t gap = i;
        space();
        if (i < s.size() && s[i] == ',') out->commas = true, ++i;
        else if (css && i < s.size() && s[i] == '/' && out->parts.size() == 3) out->slash = true, ++i;
        else if (i < s.size() && s[i] != closer && (i == gap || (!css && s[open] != '['))) return false;  // (only a list of MATLAB's, or CSS, has spaces alone)
    }
}

// rgb(255 136 0 / 50%), hsl(...) ..., the name at `at`.
bool read_function(const Reader& r, size_t at, size_t open, ColourLit* out) {
    const std::string_view name = std::string_view(r.low).substr(at, open - at);
    ColourForm form{};
    if (name == "rgb" || name == "rgba") form = ColourForm::kRgb;
    else if (name == "hsl" || name == "hsla") form = ColourForm::kHsl;
    else if (name == "hwb") form = ColourForm::kHwb;
    else if (name == "oklab") form = ColourForm::kOklab;
    else if (name == "oklch") form = ColourForm::kOklch;
    else return false;
    Numbers n;
    if (!read_numbers(r.s, open, true, &n)) return false;
    // (A shader's or a toolkit's rgb(1.0, 0.5, 0.2): parts of one, which the next reader has.)
    if (form == ColourForm::kRgb && n.dots && std::ranges::none_of(n.parts, &ColourLit::Part::percent) && std::ranges::all_of(n.values, [](double v) { return v <= 1; })) return false;
    // (hsl(0.5, 1.0, 0.5): someone else's, its hue a part of one.)
    if (form == ColourForm::kHsl && !n.parts[1].percent && n.dots && std::ranges::all_of(n.values, [](double v) { return v <= 1; })) return false;
    Three v{};
    double a = 1;
    for (size_t i = 0; i < n.parts.size(); ++i) {
        const ColourLit::Part& p = n.parts[i];
        const double full = whole(form, i);
        const double x = p.percent ? n.values[i] / 100 * (full > 0 ? full : 360) : full == 0 ? n.values[i] * p.unit : n.values[i];
        if (i < 3) v[i] = x;
        else a = unit(x);
    }
    out->start = at, out->end = n.end;
    out->form = form;
    out->colour = form_colour(form, v);
    out->colour.a = a;
    out->sure = true;
    out->commas = n.commas;
    out->parts = std::move(n.parts);
    return true;
}

// vec3(1.0, 0.5, 0.0), Color{255, 136, 0, 255}, [0.2 0.4 1], {.r = 1, ...}:
// three or four numbers in brackets, and the name before them (from `name`).
bool read_tuple(const Reader& r, size_t name, size_t open, ColourLit* out) {
    Numbers n;
    if (!read_numbers(r.s, open, false, &n)) return false;
    if (std::ranges::any_of(n.parts, &ColourLit::Part::percent) || std::ranges::any_of(n.values, [](double v) { return v < 0; })) return false;
    const std::string callee(std::string_view(r.low).substr(name, open - name));
    const bool named = n.names || colour_word(callee);
    const double top = *std::ranges::max_element(n.values);
    if (n.dots) {
        if (top > 1) {
            // (Whole numbers to 255 and an opacity of one: "(255, 136, 0, 0.5)".)
            const bool css = n.values.size() == 4 && n.values[3] <= 1 && !n.parts[0].decimals && !n.parts[1].decimals && !n.parts[2].decimals && top <= 255;
            if (!css) return false;
            out->form = ColourForm::kInts;
        } else {
            out->form = ColourForm::kFloats;
        }
    } else {
        if (top > 255) return false;
        out->form = top <= 1 && named && n.names ? ColourForm::kFloats : ColourForm::kInts;
        out->alpha_255 = out->form == ColourForm::kInts;
    }
    out->colour = form_colour(out->form, {n.values[0], n.values[1], n.values[2]});
    if (n.values.size() == 4) out->colour.a = unit(n.values[3] / (out->alpha_255 ? 255 : 1));
    out->start = name, out->end = n.end;
    out->commas = n.commas;
    out->sure = named || (r.said && (out->form == ColourForm::kFloats || top > 15 || top == 0));
    out->parts = std::move(n.parts);
    return true;
}

// A CSS name: a word of a value in a style sheet, or all of a string on a
// line that says colour.
bool read_name(const Reader& r, size_t at, size_t end, ColourLit* out) {
    const std::string_view s = r.s;
    const char before = at ? s[at - 1] : ' ', after = end < s.size() ? s[end] : ' ';
    if (r.sheet) {
        if (before == '-' || before == '.' || before == '#' || before == '$' || before == '@' || before == '/' || before == '"' || before == '\'' || after == '-' || after == '(' || after == ':' || after == '.') return false;
        const size_t colon = s.substr(0, at).rfind(':');
        if (colon == std::string_view::npos || s.substr(colon, at - colon).find_first_of(";{}") != std::string_view::npos) return false;
        if (s.find('{', end) != std::string_view::npos && s.find('{', end) < s.find(';', end)) return false;  // (a:hover red {)
    } else if (!r.said || (before != '"' && before != '\'') || after != before) {
        return false;
    }
    const std::optional<u32> rgb = css_colour(std::string_view(r.low).substr(at, end - at));
    if (!rgb) return false;
    out->start = at, out->end = end;
    out->form = ColourForm::kName;
    out->colour = {(*rgb >> 16) / 255.0, ((*rgb >> 8) & 255) / 255.0, (*rgb & 255) / 255.0, 1};
    out->sure = true;
    return true;
}

}  // namespace

bool ColourLit::has_alpha() const {
    if (form == ColourForm::kHex || form == ColourForm::kNumber) return digits == 4 || digits == 8;
    return parts.size() == 4;
}

const char* colour_order_name(ColourOrder o) {
    static constexpr const char* kThem[] = {"RGBA", "ARGB", "ABGR", "BGRA"};
    return kThem[static_cast<size_t>(o)];
}

bool colour_sheet(std::string_view lang) { return lang == "css" || lang == "scss" || lang == "less" || lang == "sass"; }

std::string colour_lang(std::string_view path) {
    static constexpr std::pair<std::string_view, std::string_view> kThem[] = {
        {"css", "css"}, {"scss", "scss"}, {"sass", "sass"}, {"less", "less"}, {"glsl", "glsl"}, {"vert", "glsl"}, {"frag", "glsl"}, {"geom", "glsl"},
        {"comp", "glsl"}, {"tesc", "glsl"}, {"tese", "glsl"}, {"hlsl", "hlsl"}, {"fx", "hlsl"}, {"metal", "metal"}, {"qml", "qml"}, {"xml", "xml"}, {"kt", "kotlin"},
    };
    const size_t dot = path.find_last_of("./");
    if (dot == std::string_view::npos || path[dot] != '.') return {};
    const std::string ext = lower(path.substr(dot + 1));
    const auto it = std::ranges::find(kThem, std::string_view(ext), &std::pair<std::string_view, std::string_view>::first);
    return it == std::end(kThem) ? std::string() : std::string(it->second);
}

std::optional<u32> css_colour(std::string_view name) {
    const auto it = std::ranges::lower_bound(kNames, name, {}, [](const auto& n) { return n.name; });
    if (it == std::end(kNames) || it->name != name) return std::nullopt;
    return it->rgb;
}

std::vector<ColourLit> colours_in(std::string_view line, std::string_view lang) {
    std::vector<ColourLit> out;
    Reader r{line, lower(line), lang, colour_sheet(lang), false};
    r.said = colour_word(r.low);
    for (size_t i = 0; i < line.size();) {
        const char c = line[i];
        ColourLit lit;
        if (c == '#' || c == '0') {
            if (read_hex(r, i, &lit)) {
                i = lit.end;
                out.push_back(std::move(lit));
                continue;
            }
            if (c == '#') {
                ++i;
                continue;
            }
        }
        if (word(c)) {
            size_t end = i;
            while (end < line.size() && word(line[end])) ++end;
            if (!digit(c)) {
                // (glm::vec4, ui.Color: the last word of the name is enough.)
                const bool call = end < line.size() && (line[end] == '(' || line[end] == '{');
                if (call ? read_function(r, i, end, &lit) || read_tuple(r, i, end, &lit) : read_name(r, i, end, &lit)) end = lit.end, out.push_back(std::move(lit));
            }
            i = end;
            continue;
        }
        if ((c == '(' || c == '{' || c == '[') && read_tuple(r, i, i, &lit)) {
            i = lit.end;
            out.push_back(std::move(lit));
            continue;
        }
        ++i;
    }
    return out;
}

std::optional<ColourLit> colour_at(std::string_view line, size_t at, std::string_view lang) {
    std::optional<ColourLit> found;
    for (ColourLit& l : colours_in(line, lang))
        if (at >= l.start && at <= l.end && (!found || at < l.end)) found = std::move(l);
    return found;
}

// ---------------------------------------------------------------- writing them

std::string colour_text(ColourForm form, const Colour& c) {
    const bool clear = byte_of(c.a) != 255;
    const std::string a = clear ? " / " + trimmed(unit(c.a), 3, 0) : "";
    const Three v = form_values(form, c);
    switch (form) {
        case ColourForm::kHex: return "#" + hex_digits(c, ColourOrder::kRgba, clear ? 8 : 6, false);
        case ColourForm::kNumber: return "0x" + hex_digits(c, ColourOrder::kArgb, clear ? 8 : 6, true);
        case ColourForm::kRgb: return "rgb(" + fixed(v[0], 0) + " " + fixed(v[1], 0) + " " + fixed(v[2], 0) + a + ")";
        case ColourForm::kHsl: return "hsl(" + trimmed(v[0], 1, 0) + " " + trimmed(v[1], 1, 0) + "% " + trimmed(v[2], 1, 0) + "%" + a + ")";
        case ColourForm::kHwb: return "hwb(" + trimmed(v[0], 1, 0) + " " + trimmed(v[1], 1, 0) + "% " + trimmed(v[2], 1, 0) + "%" + a + ")";
        case ColourForm::kOklab: return "oklab(" + trimmed(v[0], 4, 0) + " " + trimmed(v[1], 4, 0) + " " + trimmed(v[2], 4, 0) + a + ")";
        case ColourForm::kOklch: return "oklch(" + trimmed(v[0], 4, 0) + " " + trimmed(v[1], 4, 0) + " " + trimmed(v[2], 2, 0) + a + ")";
        case ColourForm::kFloats: return "(" + trimmed(v[0], 3, 1) + ", " + trimmed(v[1], 3, 1) + ", " + trimmed(v[2], 3, 1) + (clear ? ", " + trimmed(unit(c.a), 3, 1) : "") + ")";
        case ColourForm::kInts: return "(" + fixed(v[0], 0) + ", " + fixed(v[1], 0) + ", " + fixed(v[2], 0) + (clear ? ", " + std::to_string(byte_of(c.a)) : "") + ")";
        case ColourForm::kName: {
            const u32 rgb = byte_of(c.r) << 16 | byte_of(c.g) << 8 | byte_of(c.b);
            if (!clear)
                for (const auto& n : kNames)
                    if (n.rgb == rgb) return std::string(n.name);
            return {};
        }
    }
    return {};
}

const std::vector<ColourForm>& colour_forms() {
    static const std::vector<ColourForm> kThem = {ColourForm::kHex, ColourForm::kRgb, ColourForm::kHsl, ColourForm::kHwb, ColourForm::kOklab, ColourForm::kOklch, ColourForm::kNumber, ColourForm::kFloats, ColourForm::kInts, ColourForm::kName};
    return kThem;
}

const char* colour_form_name(ColourForm f) {
    static constexpr const char* kThem[] = {"Hex", "Number", "RGB", "HSL", "HWB", "Oklab", "OKLCH", "0 to 1", "0 to 255", "Name"};
    return kThem[static_cast<size_t>(f)];
}

std::string colour_rewritten(const ColourLit& lit, std::string_view line, const Colour& c) {
    const std::string_view was = line.substr(lit.start, lit.end - lit.start);
    const bool clear = byte_of(c.a) != 255;
    if (lit.form == ColourForm::kName) {
        std::string name = colour_text(ColourForm::kName, c);
        if (const std::optional<u32> now = css_colour(lower(was)); now && !clear && *now == (byte_of(c.r) << 16 | byte_of(c.g) << 8 | byte_of(c.b))) return std::string(was);
        return name.empty() ? colour_text(ColourForm::kHex, c) : name;
    }
    if (lit.form == ColourForm::kHex || lit.form == ColourForm::kNumber) {
        size_t digits = lit.digits;
        if (clear && !lit.has_alpha()) digits = digits == 3 ? 4 : 8;
        // (0xFF8800 on a line that said nothing of eight digits: as numbers are.)
        return std::string(was.substr(0, lit.form == ColourForm::kHex ? 1 : 2)) + hex_digits(c, lit.order, digits, lit.upper);
    }
    const Three v = form_values(lit.form, c), old = form_values(lit.form, lit.colour);
    const bool gray = std::max({c.r, c.g, c.b}) - std::min({c.r, c.g, c.b}) < 1e-6;
    std::string out;
    size_t from = lit.start;
    for (const ColourLit::Part& p : lit.parts) {
        out += line.substr(from, p.at - from);
        from = p.end;
        const std::string_view text = line.substr(p.at, p.end - p.at);
        const double full = whole(lit.form, p.channel);
        auto shown = [&](double x) {
            if (p.channel == 3) return unit(x) * (p.percent ? 100 : lit.alpha_255 ? 255 : 1);
            return p.percent ? x / (full > 0 ? full : 360) * 100 : full == 0 ? x / p.unit : x;
        };
        // How finely it is written: as it was, and enough for the 256 steps a screen has.
        const double range = p.percent ? 100 : p.channel == 3 ? (lit.alpha_255 ? 255 : 1) : lit.form == ColourForm::kFloats ? 1 : lit.form == ColourForm::kInts || full == 255 ? 255 : full;
        const int enough = full == 0 && p.channel < 3 ? (lit.form == ColourForm::kOklch ? 2 : 1) + (p.unit > 2 ? 3 : 0) : range <= 1 ? (lit.form == ColourForm::kOklab || lit.form == ColourForm::kOklch ? 4 : 3) : range < 100 ? 2 : range == 100 && p.channel < 3 ? 1 : 0;
        const int decimals = std::max<int>(p.decimals, enough);
        const double now = shown(p.channel == 3 ? c.a : v[p.channel]), then = shown(p.channel == 3 ? lit.colour.a : old[p.channel]);
        // (A gray has no hue: the one written stays.)
        const bool hue = full == 0 && p.channel < 3;
        if (fixed(now, decimals) == fixed(then, decimals) || (hue && gray)) {
            out += text;
            continue;
        }
        std::string made = trimmed(now, decimals, p.decimals);
        if (p.bare_dot && made.starts_with("0.")) made.erase(0, 1);
        out += made;
    }
    // An opacity it did not say: CSS's forms can.
    if (clear && lit.parts.size() == 3 && lit.takes_alpha()) {
        out += line.substr(from, lit.end - 1 - from);
        while (out.ends_with(' ')) out.pop_back();
        out += (lit.commas ? ", " : " / ") + trimmed(unit(c.a), 3, 0) + ")";
        const size_t open = out.find('(');
        const std::string name = out.substr(0, open);
        if (lit.commas && (name == "rgb" || name == "hsl")) out.insert(open, "a");
        return out;
    }
    out += line.substr(from, lit.end - from);
    return out;
}

Colour colour_digits(std::string_view digits, ColourOrder order) { return hex_colour(digits, order); }

std::optional<Colour> colour_typed(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == ';')) text.remove_suffix(1);
    if (text.empty()) return std::nullopt;
    if (const std::optional<u32> n = css_colour(lower(text))) return Colour{(*n >> 16) / 255.0, ((*n >> 8) & 255) / 255.0, (*n & 255) / 255.0, 1};
    if ((text.size() == 3 || text.size() == 4 || text.size() == 6 || text.size() == 8) && std::ranges::all_of(text, [](char c) { return hex_of(c) >= 0; })) return hex_colour(text, ColourOrder::kRgba);
    for (const std::string& t : {std::string(text), "(" + std::string(text) + ")"})
        if (const std::vector<ColourLit> all = colours_in(t, ""); all.size() == 1 && all[0].start == 0 && all[0].end == t.size()) return all[0].colour;
    return std::nullopt;
}

// ---------------------------------------------------------------- hue, and contrast

Hsv colour_hsv(const Colour& c) {
    const double hi = std::max({c.r, c.g, c.b}), d = hi - std::min({c.r, c.g, c.b});
    if (d < 1e-9) return {0, 0, hi};
    const double h = hi == c.r ? (c.g - c.b) / d : hi == c.g ? (c.b - c.r) / d + 2 : (c.r - c.g) / d + 4;
    return {turn(h * 60), d / hi, hi};
}

Colour hsv_colour(const Hsv& h, double alpha) {
    auto f = [&](double n) {
        const double k = std::fmod(n + turn(h.h) / 60, 6.0);
        return unit(h.v - h.v * h.s * std::clamp(std::min(k, 4 - k), 0.0, 1.0));
    };
    return {f(5), f(3), f(1), alpha};
}

double colour_contrast(const Colour& on_top, const Colour& under) {
    auto light = [](double r, double g, double b) { return 0.2126 * linear(r) + 0.7152 * linear(g) + 0.0722 * linear(b); };
    const double a = unit(on_top.a);
    const double top = light(on_top.r * a + under.r * (1 - a), on_top.g * a + under.g * (1 - a), on_top.b * a + under.b * (1 - a)), low = light(under.r, under.g, under.b);
    return (std::max(top, low) + 0.05) / (std::min(top, low) + 0.05);
}

const char* contrast_grade(double ratio) { return ratio >= 7 ? "AAA" : ratio >= 4.5 ? "AA" : ratio >= 3 ? "AA large" : "fails"; }

std::optional<Colour> css_partner(std::string_view text, size_t at) {
    if (at > text.size()) return std::nullopt;
    const size_t open = text.substr(0, at).find_last_of("{}");
    const size_t from = open == std::string_view::npos ? 0 : open + 1, to = std::min(text.find_first_of("{}", at), text.size());
    // The declaration's property: back to the ; or { before it.
    auto property = [&](size_t start, size_t end) {
        std::string_view d = text.substr(start, end - start);
        while (!d.empty() && static_cast<unsigned char>(d.front()) <= ' ') d.remove_prefix(1);
        return lower(d.substr(0, d.find_first_of(": \t")));
    };
    size_t mine = text.substr(from, at - from).rfind(';');
    mine = mine == std::string_view::npos ? from : from + mine + 1;
    const std::string is = property(mine, at);
    const bool ink = is == "color", ground = is == "background" || is == "background-color";
    if (!ink && !ground) return std::nullopt;
    for (size_t s = from; s < to;) {
        const size_t e = std::min(text.find(';', s), to);
        const std::string p = property(s, e);
        if (ink ? p == "background" || p == "background-color" : p == "color") {
            std::string d(text.substr(s, e - s));
            std::ranges::replace(d, '\n', ' ');
            if (const std::vector<ColourLit> found = colours_in(d, "css"); !found.empty()) return found.front().colour;
        }
        s = e + 1;
    }
    return std::nullopt;
}

}  // namespace blit

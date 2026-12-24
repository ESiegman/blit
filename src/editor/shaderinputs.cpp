// A shader's inputs named, started, changed and packed (shaderinputs.hpp).
#include "shaderinputs.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>

#include "strutil.hpp"

namespace blit {

namespace {

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }
bool upper(char c) { return c >= 'A' && c <= 'Z'; }

// "params.light[2]": its last name, "light".
std::string_view last_name(std::string_view s) {
    if (const size_t dot = s.rfind('.'); dot != std::string_view::npos) s.remove_prefix(dot + 1);
    return s.substr(0, s.find('['));
}

// iTime, u_time, uTime and time as "time".
std::string plain_name(std::string_view s) {
    s = last_name(s);
    if (s.size() > 2 && (s[0] == 'u' || s[0] == 'g' || s[0] == 'i') && s[1] == '_') s.remove_prefix(2);
    else if (s.size() > 1 && (s[0] == 'i' || s[0] == 'u' || s[0] == 'g') && upper(s[1])) s.remove_prefix(1);
    std::string out;
    for (const char c : str_lower(s))
        if (c != '_') out += c;
    return out;
}

struct Named {
    const char* name;
    ShaderAuto is;
};
constexpr Named kNames[] = {
    {"time", ShaderAuto::kTime}, {"seconds", ShaderAuto::kTime}, {"elapsed", ShaderAuto::kTime}, {"elapsedtime", ShaderAuto::kTime}, {"globaltime", ShaderAuto::kTime},
    {"timedelta", ShaderAuto::kDelta}, {"deltatime", ShaderAuto::kDelta}, {"frame", ShaderAuto::kFrame}, {"framecount", ShaderAuto::kFrame}, {"frameindex", ShaderAuto::kFrame},
    {"framenumber", ShaderAuto::kFrame}, {"framerate", ShaderAuto::kRate}, {"resolution", ShaderAuto::kSize}, {"screensize", ShaderAuto::kSize}, {"viewportsize", ShaderAuto::kSize},
    {"windowsize", ShaderAuto::kSize}, {"imagesize", ShaderAuto::kSize}, {"rendersize", ShaderAuto::kSize}, {"outputsize", ShaderAuto::kSize}, {"mouse", ShaderAuto::kMouse},
    {"mousepos", ShaderAuto::kMouse}, {"mouseposition", ShaderAuto::kMouse}, {"date", ShaderAuto::kDate}};

// The numbers in a text, the digits of names left out ("vec3(1, .5, 0)").
std::vector<double> numbers(std::string_view s) {
    std::vector<double> out;
    for (size_t i = 0; i < s.size();) {
        const bool sign = (s[i] == '-' || s[i] == '+') && i + 1 < s.size();
        const size_t d = sign ? i + 1 : i;
        const bool digit = std::isdigit(static_cast<unsigned char>(s[d])) || (s[d] == '.' && d + 1 < s.size() && std::isdigit(static_cast<unsigned char>(s[d + 1])));
        if (digit && (!d || !word_char(s[d - 1]))) {
            const std::string rest(s.substr(i));
            char* end = nullptr;
            out.push_back(std::strtod(rest.c_str(), &end));
            i += static_cast<size_t>(end - rest.c_str());
            while (i < s.size() && word_char(s[i])) ++i;  // (1.0f, 2u)
        } else if (word_char(s[i])) {
            while (i < s.size() && word_char(s[i])) ++i;
        } else {
            ++i;
        }
    }
    return out;
}

// Where a line of a shader declares `name`: what is before it (its type),
// its start, and the line's comment.
struct Declared {
    std::string_view type, start, comment;
};
bool declared(std::string_view text, std::string_view name, Declared* out) {
    for (const std::string_view line : str_split(text, '\n')) {
        const size_t slashes = line.find("//");
        const std::string_view code = line.substr(0, slashes);
        for (size_t at = code.find(name); at != std::string_view::npos; at = code.find(name, at + 1)) {
            const size_t end = at + name.size();
            if ((at && word_char(code[at - 1])) || (end < code.size() && word_char(code[end]))) continue;
            const std::string_view before = str_trim(code.substr(0, at)), after = str_trim_left(code.substr(end));
            if (before.empty() || !(word_char(before.back()) || before.back() == ',' || before.back() == '>') || after.empty() || !std::string_view(";=[,:").contains(after[0])) continue;
            const size_t from = before.find_last_of("{;");
            const std::string_view type = str_trim(from == std::string_view::npos ? before : before.substr(from + 1));
            if (type.empty() || type.starts_with("return") || type.contains('=') || type.contains('(')) continue;
            *out = {type, {}, slashes == std::string_view::npos ? std::string_view() : line.substr(slashes + 2)};
            if (const size_t eq = after.find('='); eq != std::string_view::npos && eq < after.find(';')) out->start = after.substr(eq + 1, after.find(';') - eq - 1);
            return true;
        }
    }
    return false;
}

std::string number_text(double v, bool whole) {
    char b[32];
    if (whole) std::snprintf(b, sizeof b, "%lld", static_cast<long long>(std::llround(v)));
    else std::snprintf(b, sizeof b, "%.4g", v);
    return std::string_view(b) == "-0" ? "0" : b;
}

double kept(const ShaderInput& in, double v) {
    if (in.type != 'f') v = std::round(v);
    if (in.type == 'u' || in.colour) v = std::max(v, 0.0);
    return in.ranged || in.colour ? std::clamp(v, in.low, in.high) : v;
}

}  // namespace

bool ShaderInput::changed() const {
    if (picture) return !file.empty();
    return !automatic && (is != ShaderAuto::kNone || !std::equal(v, v + count, start));
}

void shader_input_read(ShaderInput& in, std::string_view text) {
    if (in.picture) return;
    const std::string plain = plain_name(in.name);
    for (const auto& [name, is] : kNames)
        if (plain == name) in.is = is;
    // (A name alone does not make a time of a matrix.)
    const bool pair = in.is == ShaderAuto::kSize || in.is == ShaderAuto::kMouse || in.is == ShaderAuto::kDate;
    if (in.is != ShaderAuto::kNone && (pair ? in.count < 2 : in.count != 1)) in.is = ShaderAuto::kNone;
    in.automatic = in.is != ShaderAuto::kNone;

    Declared d;
    const bool said = declared(text, last_name(in.name), &d);
    const bool real = in.type == 'f';
    in.on_off = in.type == 'b' || (said && !real && in.count == 1 && (d.type.ends_with("bool") || d.type.ends_with("BOOL")));
    const bool rows = said && real && in.name.ends_with(']') && in.count > 1 && (d.type.contains("mat") || d.type.ends_with("x2") || d.type.ends_with("x3") || d.type.ends_with("x4"));
    in.colour = real && !rows && in.count >= 3 && (plain.contains("color") || plain.contains("colour") || plain.contains("tint") || plain.contains("albedo"));
    std::fill(std::begin(in.start), std::end(in.start), in.on_off ? 0.0 : 1.0);
    if (rows) {
        // (A matrix: the one that changes nothing.)
        const int row = std::atoi(in.name.c_str() + in.name.rfind('[') + 1);
        for (int i = 0; i < 4; ++i) in.start[i] = i == row;
    } else if (real && in.count == 2) {
        in.start[0] = in.start[1] = 0;
    }
    bool given = false;
    const auto starts = [&](std::string_view from) {
        const std::vector<double> n = numbers(from);
        if (n.empty() && !in.on_off) return;
        if (in.on_off) in.start[0] = from.contains("true") || (!n.empty() && n[0] != 0);
        else for (size_t i = 0; i < 4; ++i) in.start[i] = n.size() == 1 ? n[0] : i < n.size() ? n[i] : 0;
        given = true;
    };
    if (said && !in.name.ends_with(']')) starts(d.start);
    if (said && !d.comment.empty()) {
        // [low, high], or low..high; = its start.
        std::string_view c = d.comment;
        const size_t eq = c.find('=');
        if (const size_t open = c.find('['); open != std::string_view::npos && c.find(']', open) != std::string_view::npos) {
            if (const auto n = numbers(c.substr(open, c.find(']', open) - open)); n.size() == 2 && n[0] < n[1]) in.low = n[0], in.high = n[1], in.ranged = true;
        } else if (const size_t dots = c.find(".."); dots != std::string_view::npos) {
            const auto a = numbers(c.substr(0, dots)), b = numbers(c.substr(dots + 2, eq == std::string_view::npos || eq < dots ? eq : eq - dots - 2));
            if (a.size() == 1 && !b.empty() && a[0] < b[0]) in.low = a[0], in.high = b[0], in.ranged = true;
        }
        if (in.ranged || str_trim_left(c).starts_with('=')) {
            if (eq != std::string_view::npos) starts(c.substr(eq + 1));
        }
        if (real && in.count >= 3 && (c.contains("colour") || c.contains("color"))) in.colour = true;
    }
    if (!in.ranged) {
        double most = 0;
        bool below = false;
        for (int i = 0; i < in.count; ++i) most = std::max(most, std::fabs(in.start[i])), below = below || in.start[i] < 0;
        in.high = in.colour || in.on_off ? 1 : real ? (most > 0 ? 2 * most : 1) : std::max(10.0, 2 * most);
        in.low = below || (real && in.count == 2 && !given) ? -in.high : 0;
    } else if (!given) {
        // (A range and no start: 1 if that is in it, else its middle.)
        for (double& s : in.start) s = in.low <= s && s <= in.high ? s : real ? (in.low + in.high) / 2 : std::round((in.low + in.high) / 2);
    }
    std::copy(std::begin(in.start), std::end(in.start), in.v);
}

void shader_inputs_keep(std::vector<ShaderInput>& now, const std::vector<ShaderInput>& before) {
    for (ShaderInput& in : now)
        for (const ShaderInput& was : before) {
            if (was.name != in.name || was.picture != in.picture || (!in.picture && (was.count != in.count || (was.type == 'f') != (in.type == 'f')))) continue;
            in.file = was.file;
            if (!in.picture && was.changed()) {
                in.automatic = false;
                std::copy(std::begin(was.v), std::end(was.v), in.v);
                for (int i = 0; i < in.count; ++i) in.v[i] = kept(in, in.v[i]);
            }
            break;
        }
}

void shader_inputs_named(std::vector<ShaderInput>& in, const std::vector<std::pair<int, std::string>>& blocks) {
    std::vector<size_t> twice;
    for (size_t i = 0; i < in.size(); ++i)
        if (std::ranges::any_of(in, [&](const ShaderInput& o) { return &o != &in[i] && o.name == in[i].name; })) twice.push_back(i);
    for (const size_t i : twice)
        for (const auto& [slot, name] : blocks)
            if (!in[i].picture && in[i].slot == slot && !name.empty()) in[i].name = name + "." + in[i].name;
}

std::string shader_input_bytes(const ShaderInput& in, const ShaderMoment& now) {
    double v[4];
    std::copy(std::begin(in.v), std::end(in.v), v);
    if (in.automatic) switch (in.is) {
            case ShaderAuto::kNone: break;
            case ShaderAuto::kTime: v[0] = now.time; break;
            case ShaderAuto::kDelta: v[0] = now.delta; break;
            case ShaderAuto::kFrame: v[0] = static_cast<double>(now.frame); break;
            case ShaderAuto::kRate: v[0] = now.rate; break;
            case ShaderAuto::kSize: v[0] = now.w, v[1] = now.h, v[2] = 1, v[3] = 0; break;
            case ShaderAuto::kMouse: std::copy(now.mouse, now.mouse + 4, v); break;
            case ShaderAuto::kDate: std::copy(now.date, now.date + 4, v); break;
        }
    std::string out;
    for (int i = 0; i < in.count; ++i) {
        if (in.type == 'b') {
            out += static_cast<char>(v[i] != 0);
            continue;
        }
        char b[4];
        if (const float f = static_cast<float>(v[i]); in.type == 'f') std::memcpy(b, &f, 4);
        else if (const i32 n = static_cast<i32>(std::clamp(std::round(v[i]), -2147483648.0, 2147483647.0)); in.type == 'i') std::memcpy(b, &n, 4);
        else {
            const u32 u = static_cast<u32>(std::clamp(std::round(v[i]), 0.0, 4294967295.0));
            std::memcpy(b, &u, 4);
        }
        out.append(b, 4);
    }
    return out;
}

std::string shader_input_text(const ShaderInput& in) {
    if (in.on_off) return in.v[0] != 0 ? "on" : "off";
    std::string out;
    if (in.colour) {
        char b[16];
        const auto part = [&](int i) { return static_cast<unsigned>(std::lround(std::clamp(in.v[i], 0.0, 1.0) * 255)); };
        std::snprintf(b, sizeof b, "#%02x%02x%02x", part(0), part(1), part(2));
        out = b;
        if (in.count == 4) out += ", " + number_text(in.v[3], false);
        return out;
    }
    for (int i = 0; i < in.count; ++i) out += (i ? ", " : "") + number_text(in.v[i], in.type != 'f');
    return out;
}

bool shader_input_parse(std::string_view typed, ShaderInput& in) {
    typed = str_trim(typed);
    if (in.on_off) {
        const std::string s = str_lower(typed);
        if (s != "on" && s != "off" && s != "true" && s != "false" && s != "1" && s != "0") return false;
        in.v[0] = s == "on" || s == "true" || s == "1";
        in.automatic = false;
        return true;
    }
    double v[4];
    std::copy(std::begin(in.v), std::end(in.v), v);
    if (typed.starts_with('#') && in.type == 'f' && in.count >= 3) {
        std::string hex(typed.substr(1, typed.find_first_of(", ") - 1));
        const std::vector<double> more = typed.size() > hex.size() + 1 ? numbers(typed.substr(hex.size() + 1)) : std::vector<double>();
        if (hex.size() == 3) hex = {hex[0], hex[0], hex[1], hex[1], hex[2], hex[2]};
        if (hex.size() != 6 || !std::ranges::all_of(hex, [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; })) return false;
        const unsigned long rgb = std::strtoul(hex.c_str(), nullptr, 16);
        for (int i = 0; i < 3; ++i) v[i] = static_cast<double>(rgb >> (16 - 8 * i) & 0xFF) / 255;
        if (in.count == 4 && !more.empty()) v[3] = more[0];
    } else {
        for (const char c : typed)
            if (!std::isdigit(static_cast<unsigned char>(c)) && !std::string_view("+-.eE, \t").contains(c)) return false;
        const std::vector<double> n = numbers(typed);
        if (n.size() != 1 && n.size() != static_cast<size_t>(in.count)) return false;
        for (size_t i = 0; i < static_cast<size_t>(in.count); ++i) v[i] = n[n.size() == 1 ? 0 : i];
    }
    // (One typed may be past the range the text gives: its slider ends there.)
    for (int i = 0; i < in.count; ++i) in.v[i] = in.type == 'f' ? v[i] : in.type == 'u' ? std::max(0.0, std::round(v[i])) : std::round(v[i]);
    in.automatic = false;
    return true;
}

void shader_input_step(ShaderInput& in, double steps) {
    if (in.picture) return;
    in.automatic = false;
    if (in.on_off) return void(in.v[0] = steps > 0);
    const double by = in.type == 'f' ? (in.high - in.low) / 100 * steps : steps;
    for (int i = 0; i < in.count; ++i) in.v[i] = kept(in, in.v[i] + by);
}

double shader_input_part(const ShaderInput& in) { return in.high > in.low ? std::clamp((in.v[0] - in.low) / (in.high - in.low), 0.0, 1.0) : 0; }

void shader_input_set_part(ShaderInput& in, double part) {
    if (in.picture) return;
    in.automatic = false;
    if (in.on_off) return void(in.v[0] = part >= 0.5);
    const double to = in.low + std::clamp(part, 0.0, 1.0) * (in.high - in.low), by = kept(in, to) - in.v[0];
    for (int i = 0; i < in.count; ++i) in.v[i] = i ? kept(in, in.v[i] + by) : kept(in, to);
}

}  // namespace blit

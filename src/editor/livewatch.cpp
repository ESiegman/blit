#include "livewatch.hpp"

#include <poll.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "strutil.hpp"
#include "json.hpp"

namespace blit {

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, kSpace); }

bool starts_word(std::string_view s, std::string_view w) { return s.starts_with(w) && (s.size() == w.size() || s[w.size()] == ' '); }

u64 le(std::string_view b, size_t at, u32 n) {
    u64 v = 0;
    for (u32 i = 0; i < n && at + i < b.size(); ++i) v |= static_cast<u64>(static_cast<u8>(b[at + i])) << (8 * i);
    return v;
}

std::string hex_of(u64 v, u32 bytes) { return hex_u64(v, static_cast<int>(bytes * 2)); }

// One element's words.
std::string element(const LiveType& t, std::string_view b, size_t at, u32 n, bool hex) {
    const u64 raw = le(b, at, n);
    switch (t.kind) {
    case LiveType::kFloat: {
        if (hex) return hex_of(raw, n);
        char out[40];
        if (n == 4) {
            float f;
            const u32 r = static_cast<u32>(raw);
            std::memcpy(&f, &r, 4);
            std::snprintf(out, sizeof out, "%.7g", static_cast<double>(f));
        } else if (n == 8) {
            double d;
            std::memcpy(&d, &raw, 8);
            std::snprintf(out, sizeof out, "%.15g", d);
        } else {
            return hex_of(raw, n);
        }
        return out;
    }
    case LiveType::kBool:
        return hex ? hex_of(raw, n) : raw ? "true" : "false";
    case LiveType::kPointer:
        return hex_of(raw, n);
    case LiveType::kSigned:
    case LiveType::kChar:
    case LiveType::kEnum: {
        if (hex) return hex_of(raw, n);
        i64 v = static_cast<i64>(raw);
        if (!t.char_unsigned && n < 8 && (raw >> (8 * n - 1)) & 1) v = static_cast<i64>(raw | (~u64{0} << (8 * n)));  // (sign-extended)
        if (t.kind == LiveType::kEnum) {
            for (const auto& [value, name] : t.names)
                if (value == v) return name + " (" + std::to_string(v) + ")";
            return std::to_string(v);
        }
        if (t.kind == LiveType::kChar && v >= 32 && v < 127) return std::to_string(v) + " '" + static_cast<char>(v) + "'";
        return std::to_string(v);
    }
    case LiveType::kUnsigned:
        return hex ? hex_of(raw, n) : std::to_string(raw);
    case LiveType::kBytes:
        break;
    }
    // (A struct's or a union's bytes: in words of four, as memory shows them.)
    std::string out;
    for (u32 i = 0; i < n; i += 4) out += (out.empty() ? "" : " ") + hex_of(le(b, at + i, std::min<u32>(4, n - i)), std::min<u32>(4, n - i));
    return out;
}

}  // namespace

std::vector<double> live_numbers(const LiveType& t, std::string_view b) {
    std::vector<double> out;
    if (t.kind == LiveType::kBytes || t.kind == LiveType::kPointer) return out;
    const u32 n = t.elem ? t.elem : static_cast<u32>(b.size());
    if (!n || n > 8) return out;
    for (size_t at = 0; at + n <= b.size() && out.size() < 64; at += n) {
        const u64 raw = le(b, at, n);
        if (t.kind == LiveType::kFloat) {
            if (n == 4) {
                float f;
                const u32 r = static_cast<u32>(raw);
                std::memcpy(&f, &r, 4);
                out.push_back(static_cast<double>(f));
            } else if (n == 8) {
                double d;
                std::memcpy(&d, &raw, 8);
                out.push_back(d);
            } else {
                return {};
            }
        } else if (t.kind == LiveType::kUnsigned || t.kind == LiveType::kBool) {
            out.push_back(static_cast<double>(raw));
        } else {
            i64 v = static_cast<i64>(raw);
            if (!t.char_unsigned && n < 8 && (raw >> (8 * n - 1)) & 1) v = static_cast<i64>(raw | (~u64{0} << (8 * n)));
            out.push_back(static_cast<double>(v));
        }
    }
    return out;
}

bool live_trigger_parse(std::string_view text, LiveTrigger* out, std::string* why) {
    LiveTrigger t;
    std::vector<std::string_view> w;
    for (size_t at = 0; at < text.size();) {
        while (at < text.size() && (text[at] == ' ' || text[at] == '\t')) ++at;
        const size_t e = std::min(text.find_first_of(" \t", at), text.size());
        if (e > at) w.push_back(text.substr(at, e - at));
        at = e;
    }
    if (w.empty()) return *out = t, true;  // (none: it rolls)
    // (The expression is everything up to the edge's word: "s.speed[1] rises 100".)
    size_t edge = 0;
    while (edge < w.size() && w[edge] != "rises" && w[edge] != "falls" && w[edge] != "crosses") ++edge;
    if (edge == 0 || edge + 1 >= w.size()) return *why = "say it as EXPR rises|falls|crosses LEVEL [pre N] [post N] [single]", false;
    for (size_t i = 0; i < edge; ++i) t.expr += (i ? " " : "") + std::string(w[i]);
    t.edge = w[edge] == "rises" ? LiveTrigger::kRising : w[edge] == "falls" ? LiveTrigger::kFalling : LiveTrigger::kEither;
    const std::string level(w[edge + 1]);
    char* end = nullptr;
    t.level = std::strtod(level.c_str(), &end);
    if (!end || *end) return *why = "the level is not a number: " + level, false;
    t.mode = LiveTrigger::kNormal;
    for (size_t i = edge + 2; i < w.size(); ++i) {
        if (w[i] == "single") {
            t.mode = LiveTrigger::kSingle;
        } else if (w[i] == "normal") {
            t.mode = LiveTrigger::kNormal;
        } else if ((w[i] == "pre" || w[i] == "post") && i + 1 < w.size()) {
            const std::string n(w[i + 1]);
            const long v = std::strtol(n.c_str(), &end, 10);
            if (!end || *end || v < 0 || v > 100000 || (w[i] == "post" && v < 1)) return *why = "not a number of samples: " + n, false;
            (w[i] == "pre" ? t.pre : t.post) = static_cast<u32>(v);
            ++i;
        } else {
            return *why = "not understood: " + std::string(w[i]), false;
        }
    }
    *out = std::move(t);
    return true;
}

std::string live_trigger_words(const LiveTrigger& t) {
    if (t.mode == LiveTrigger::kRoll) return "rolling";
    char level[32];
    std::snprintf(level, sizeof level, "%g", t.level);
    return t.expr + (t.edge == LiveTrigger::kRising ? " rises " : t.edge == LiveTrigger::kFalling ? " falls " : " crosses ") + level + ", " + std::to_string(t.pre) +
           " before, " + std::to_string(t.post) + " after" + (t.mode == LiveTrigger::kSingle ? ", single" : "");
}

void LiveScope::arm() {
    state_ = kArmed;
    before_.clear(), taking_.clear();
    have_last_ = false;
}

bool LiveScope::take(const LiveSample& s) {
    if (state_ == kDone) return false;
    const double v = t_.channel < s.v.size() ? s.v[t_.channel] : std::nan("");
    if (state_ == kArmed) {
        bool hit = false;
        if (!std::isnan(v) && have_last_) {
            const bool up = last_ < t_.level && v >= t_.level, down = last_ > t_.level && v <= t_.level;
            hit = t_.edge == LiveTrigger::kRising ? up : t_.edge == LiveTrigger::kFalling ? down : up || down;
        }
        if (!std::isnan(v)) last_ = v, have_last_ = true;
        if (!hit) {
            before_.push_back(s);
            if (before_.size() > t_.pre) before_.erase(before_.begin(), before_.begin() + static_cast<std::ptrdiff_t>(before_.size() - t_.pre));
            return false;
        }
        taking_ = std::move(before_);
        before_.clear();
        trigger_at_ = taking_.size();
        state_ = kTriggered;
    }
    taking_.push_back(s);
    if (taking_.size() - trigger_at_ < t_.post) return false;
    capture_ = std::move(taking_);
    taking_.clear();
    ++captures_;
    if (t_.mode == LiveTrigger::kSingle) {
        state_ = kDone;
    } else {
        state_ = kArmed;
        have_last_ = false;  // (the edge is looked for afresh: not the capture's own last sample's)
    }
    return true;
}

namespace {

// "unsigned int * const": without the pointer's own qualifiers.
std::string_view without_qualifiers(std::string_view s) {
    for (bool again = true; again;) {
        again = false;
        for (const std::string_view q : {"const", "volatile", "restrict", "_Atomic"})
            if (s.size() > q.size() && s.ends_with(q) && (s[s.size() - q.size() - 1] == ' ' || s[s.size() - q.size() - 1] == '*')) s = trim(s.substr(0, s.size() - q.size())), again = true;
    }
    return s;
}

// "void (*)(int)", "void (* const)(int)".
bool points_at_function(std::string_view s) {
    const size_t at = s.find("(*");
    if (at == std::string_view::npos) return false;
    const size_t end = s.find(')', at);
    return end != std::string_view::npos && without_qualifiers(s.substr(at, end - at)) == "(*";
}

}  // namespace

std::string live_char_ask(const std::string& expr, const LiveType& t) {
    if (!t.fields.empty()) return "((char)255) < 0";  // (a member's)
    std::string one = "(" + expr + ")";
    for (u32 i = 0; i < t.dims; ++i) one += "[0]";
    return "((__typeof__(" + one + "))255) < 0";
}

namespace {

// A line of ptype/o's: "/*     60: 1   |       4 */    unsigned int state : 3;",
// a union's member "/*       4 */    int i;" (with no offset of its own).
struct LayoutLine {
    std::string_view code;
    u32 at = 0, bit = 0, size = 0;
    bool placed = false;  // (its offset said)
    bool member = false;  // (its size said)
};
LayoutLine layout_line(std::string_view l) {
    LayoutLine r;
    l = trim(l);
    const size_t end = l.starts_with("/*") ? l.find("*/") : std::string_view::npos;
    if (end == std::string_view::npos) return r.code = l, r;
    r.code = trim(l.substr(end + 2));
    std::vector<u32> n;
    std::string marks;
    for (size_t i = 2; i < end; ++i) {
        const char c = l[i];
        if (c >= '0' && c <= '9') {
            u32 v = 0;
            for (; i < end && l[i] >= '0' && l[i] <= '9'; ++i) v = v * 10 + static_cast<u32>(l[i] - '0');
            n.push_back(v), --i;
        } else if (c == ':' || c == '|') {
            marks += c;
        } else if (c != ' ') {
            return r;  // ("XXX  3-byte hole", "total size (bytes): 8")
        }
    }
    if (marks == "|" && n.size() == 2) r.at = n[0], r.size = n[1], r.placed = true;
    else if (marks == ":|" && n.size() == 3) r.at = n[0], r.bit = n[1], r.size = n[2], r.placed = true;
    else if (marks.empty() && n.size() == 1) r.size = n[0];
    else return r;
    r.member = true;
    return r;
}

// "uint16_t samples[8]": its name, and its type in ptype's words ("uint16_t [8]").
std::string declared(std::string_view d, std::string* type) {
    const auto word = [](char c) { return c == '_' || c == '$' || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
    const size_t fn = d.find("(*");
    size_t end = fn != std::string_view::npos ? d.find_first_of(")[", fn) : std::min(d.find('['), d.size());
    if (end == std::string_view::npos) end = d.size();
    size_t at = end;
    while (at > 0 && word(d[at - 1])) --at;
    *type = std::string(trim(d.substr(0, at)));
    if (end < d.size()) *type += (d[end] == '[' ? " " : "") + std::string(d.substr(end));
    return std::string(d.substr(at, end - at));
}

// The members of the struct whose "{" was just read, up to its "}", whose
// line's rest ("one;", "[3]", "*") is given back.
std::string_view layout_fields(std::string_view* text, u32 base, std::vector<LiveField>* out, bool* plain_char, int depth) {
    while (!text->empty()) {
        const size_t nl = std::min(text->find('\n'), text->size());
        const LayoutLine l = layout_line(text->substr(0, nl));
        text->remove_prefix(std::min(text->size(), nl + 1));
        if (l.code.starts_with("}")) return trim(l.code.substr(1));
        if (!l.member) continue;
        LiveField f;
        f.at = l.placed ? l.at : base, f.size = l.size, f.bit = l.bit;
        if (l.code.ends_with("{")) {
            std::vector<LiveField> in;
            std::string_view rest = depth < 16 ? layout_fields(text, f.at, &in, plain_char, depth + 1) : std::string_view();
            if (rest.ends_with(";")) rest.remove_suffix(1);
            std::string type;
            f.name = declared(rest, &type);
            f.type = live_type(type.empty() ? "struct" : "struct " + type, f.size);
            if (f.type.kind == LiveType::kBytes) f.type.fields = std::move(in);
        } else {
            std::string_view d = l.code;
            if (d.ends_with(";")) d.remove_suffix(1);
            if (const size_t colon = d.rfind(" : "); colon != std::string_view::npos) f.bits = static_cast<u32>(std::atoi(std::string(d.substr(colon + 3)).c_str())), d = trim(d.substr(0, colon));
            std::string type;
            f.name = declared(d, &type);
            f.type = live_type(type, f.size);
            *plain_char |= f.type.plain_char;
        }
        out->push_back(std::move(f));
    }
    return {};
}

}  // namespace

LiveType live_type(std::string_view ptype, u32 size) {
    LiveType t;
    std::string_view s = trim(ptype);
    if (const size_t at = s.find("type = "); at != std::string_view::npos && (at == 0 || s.starts_with("/*"))) s.remove_prefix(at + 7);
    // (A struct's members follow on lines of their own, as an enum's names do
    // under ptype/o; what is after the closing brace says an array or a pointer.)
    std::string whole;
    std::string_view first = trim(s.substr(0, s.find('\n')));
    if (first.ends_with("{") && first.size() < s.size()) {
        std::string_view text = s.substr(s.find('\n') + 1);
        if (first.find("enum") != std::string_view::npos) {
            for (const char c : s) whole += c == '\n' ? ' ' : c;
            first = whole;
        } else {
            bool plain = false;
            const std::string_view rest = layout_fields(&text, 0, &t.fields, &plain, 0);
            const std::string_view name = trim(first.substr(0, first.size() - 1));
            if (rest.starts_with("*") || rest.starts_with("[")) whole = std::string(name) + " " + std::string(rest), first = whole;
            if (first.ends_with("*") || rest.find('*') != std::string_view::npos) t.fields.clear();
            if (!t.fields.empty()) t.plain_char = plain;
        }
    }
    std::string_view ty = first;
    for (bool again = true; again;) {
        again = false;
        for (const std::string_view q : {"const ", "volatile ", "static ", "register "})
            if (ty.starts_with(q)) ty.remove_prefix(q.size()), again = true;
    }
    // (An array: "float [3]", "unsigned char [4][2]": its elements of the base type.)
    std::string_view base = ty;
    u32 count = 1;
    if (const size_t br = ty.find(" ["); br != std::string_view::npos && ty.back() == ']' && ty.find('{') == std::string_view::npos) {
        base = trim(ty.substr(0, br));
        for (size_t at = br + 1; at < ty.size() && ty[at] == '[';) {
            const size_t end = ty.find(']', at);
            if (end == std::string_view::npos) break;
            count *= static_cast<u32>(std::max(1ll, std::atoll(std::string(ty.substr(at + 1, end - at - 1)).c_str())));
            at = end + 1, ++t.dims;
        }
    }
    base = without_qualifiers(base);
    t.count = count;
    t.elem = count > 1 && size % count == 0 ? size / count : 0;
    const u32 n = t.elem ? t.elem : size;
    if (base.ends_with("*") || points_at_function(base)) {
        t.kind = LiveType::kPointer;
    } else if (starts_word(base, "enum") || base.starts_with("enum ")) {
        t.kind = LiveType::kEnum;
        // ("enum mode {IDLE, RUN = 4, STOP}": its names and their values, each the one before's and one where not said.)
        const size_t open = base.find('{'), close = base.rfind('}');
        i64 next = 0;
        if (open != std::string_view::npos && close != std::string_view::npos && close > open) {
            std::string_view body = base.substr(open + 1, close - open - 1);
            while (!body.empty()) {
                size_t comma = body.find(',');
                if (comma == std::string_view::npos) comma = body.size();
                std::string_view e = trim(body.substr(0, comma));
                body.remove_prefix(std::min(body.size(), comma + 1));
                if (e.empty()) continue;
                if (const size_t eq = e.find('='); eq != std::string_view::npos) {
                    next = std::strtoll(std::string(trim(e.substr(eq + 1))).c_str(), nullptr, 0);
                    e = trim(e.substr(0, eq));
                }
                t.names.push_back({next++, std::string(e)});
            }
            base = trim(base.substr(0, open));
        }
    } else if (base.starts_with("struct") || base.starts_with("union") || base.starts_with("class") || base.find('{') != std::string_view::npos) {
        t.kind = LiveType::kBytes;
        if (const size_t open = base.find('{'); open != std::string_view::npos) base = trim(base.substr(0, open));
    } else if (base.find("float") != std::string_view::npos || base.find("double") != std::string_view::npos) {
        t.kind = n == 4 || n == 8 ? LiveType::kFloat : LiveType::kBytes;
    } else if (base == "_Bool" || base == "bool") {
        t.kind = LiveType::kBool;
    } else if (base == "char" || base == "signed char" || base == "unsigned char") {
        t.kind = base == "unsigned char" ? LiveType::kUnsigned : LiveType::kChar;
        t.plain_char = base == "char";
    } else if (base.find("unsigned") != std::string_view::npos || base.starts_with("uint") || base.starts_with("u8") || base.starts_with("u16") || base.starts_with("u32") ||
               base.starts_with("u64") || base == "size_t") {
        t.kind = LiveType::kUnsigned;
    } else if (base.find("int") != std::string_view::npos || base.find("short") != std::string_view::npos || base.find("long") != std::string_view::npos ||
               base.find("char") != std::string_view::npos) {
        t.kind = LiveType::kSigned;
    }
    if (t.kind != LiveType::kBytes && (n == 0 || n > 8)) t.kind = LiveType::kBytes;
    t.shown = std::string(base) + (count > 1 ? std::string(ty.substr(ty.find(" ["))) : std::string());
    return t;
}

namespace {

// A struct's members by name, from the bytes of the outermost one it is in
// (whose first is at `from`).
std::string fields_text(const LiveType& t, std::string_view b, size_t from, bool hex, bool char_unsigned) {
    std::string out = "{";
    size_t shown = 0;
    for (const LiveField& f : t.fields) {
        if (shown == 24) {
            out += ", \xE2\x80\xA6";
            break;
        }
        const size_t at = from + f.at;
        if (!f.size || at + f.size > b.size()) continue;
        out += (shown++ ? ", " : "") + (f.name.empty() ? std::string() : f.name + " = ");
        if (f.bits && f.size <= 8) {
            const u64 v = (le(b, at, f.size) >> f.bit) & (f.bits >= 64 ? ~u64{0} : (u64{1} << f.bits) - 1);
            const bool negative = f.type.kind == LiveType::kSigned && f.bits < 64 && (v >> (f.bits - 1)) & 1;
            out += hex ? hex_of(v, (f.bits + 7) / 8) : negative ? std::to_string(static_cast<i64>(v | (~u64{0} << f.bits))) : std::to_string(v);
        } else if (!f.type.fields.empty()) {
            out += fields_text(f.type, b, from, hex, char_unsigned);  // (its members count from the outermost's start)
        } else if (f.type.plain_char && char_unsigned) {
            LiveType c = f.type;
            c.char_unsigned = true;
            out += live_format(c, b.substr(at, f.size), hex);
        } else {
            out += live_format(f.type, b.substr(at, f.size), hex);
        }
    }
    return out + "}";
}

}  // namespace

std::string live_format(const LiveType& t, std::string_view bytes, bool hex) {
    if (!t.fields.empty() && t.count <= 1) return fields_text(t, bytes, 0, hex, t.char_unsigned);
    if (t.count > 1 && t.elem) {
        std::string out = "{";
        for (u32 i = 0; i < t.count && static_cast<size_t>(i) * t.elem < bytes.size(); ++i) {
            if (i == 16) {
                out += ", \xE2\x80\xA6";
                break;
            }
            out += (i ? ", " : "") + (t.fields.empty() ? element(t, bytes, static_cast<size_t>(i) * t.elem, t.elem, hex) : fields_text(t, bytes, static_cast<size_t>(i) * t.elem, hex, t.char_unsigned));
        }
        return out + "}";
    }
    return element(t, bytes, 0, static_cast<u32>(bytes.size()), hex);
}

std::vector<LiveSpan> live_spans(std::vector<LiveSpan> vars, u32 gap, u32 most) {
    std::erase_if(vars, [](const LiveSpan& s) { return s.len == 0; });
    std::ranges::sort(vars, {}, &LiveSpan::addr);
    std::vector<LiveSpan> out;
    for (const LiveSpan& v : vars) {
        if (!out.empty()) {
            LiveSpan& o = out.back();
            const u64 end = o.addr + o.len, vend = v.addr + v.len;
            if (v.addr <= end + gap && std::max(end, vend) - o.addr <= most) {
                o.len = static_cast<u32>(std::max(end, vend) - o.addr);
                continue;
            }
        }
        out.push_back(v);
    }
    return out;
}

namespace {
// A value of `width` bits into the bytes, little-endian; false: it is wider.
bool live_put(unsigned long long v, u32 width, std::string* out) {
    if (width < 64 && v >> width) return false;
    for (u32 b = 0; b < width; b += 8) out->push_back(static_cast<char>(v >> b));
    return true;
}
}  // namespace

namespace {
constexpr std::string_view kTclMark = "blit: ";
// What OpenOCD 0.12.0 logs each time blit asks for the board's RTT before
// the program has made its block (apprtt.cpp asks until it has).
constexpr std::string_view kRttAsked[] = {"Info : rtt: Searching for control block", "Info : rtt: No control block found", "rtt: Control block not available"};
}

// Its log's level, kept in blit_d, then LOG_LVL_OUTPUT, below what a command
// answers (LOG_LVL_USER, -1). `debug_level` alone answers "debug_level: 2",
// or "2" after 0.12. (Not kept where another of blit's connections has it
// quiet already: it would be left so.)
constexpr std::string_view kTclHush = "set blit_l [lindex [debug_level] end]; if {$blit_l > -2} {set blit_d $blit_l}; debug_level -2; ";
constexpr std::string_view kTclLoud = "debug_level $blit_d; list";  // (`list`, of nothing: it answers nothing)

std::string live_tcl_ask(u64 addr, u32 width, u32 count) {
    char s[160];
    std::snprintf(s, sizeof s, "catch {read_memory 0x%llx %u %u} blit_r; set blit_r \"blit: $blit_r\"\x1a", static_cast<unsigned long long>(addr), width, count);
    return std::string(kTclHush) + s + std::string(kTclLoud);
}

std::string live_tcl_quiet(std::string_view command) { return std::string(kTclHush) + "catch {" + std::string(command) + "}; " + std::string(kTclLoud); }

void live_tcl_unsaid(std::string* words, bool* within) {
    std::string kept;
    for (size_t at = 0; at < words->size();) {
        const size_t nl = words->find('\n', at), end = nl == std::string::npos ? words->size() : nl + 1;
        const std::string_view line = std::string_view(*words).substr(at, end - at);
        const bool ours = *within || line.starts_with(kTclMark) || std::ranges::any_of(kRttAsked, [&](std::string_view a) { return line.starts_with(a); });
        if (!ours) kept += line;
        *within = ours && nl == std::string::npos;
        at = end;
    }
    *words = std::move(kept);
}

bool live_tcl_bytes(std::string_view answer, u32 n, std::string* out, std::string* why, u32 width) {
    out->clear();
    if (answer.starts_with(kTclMark)) answer.remove_prefix(kTclMark.size());
    std::string_view a = trim(answer);
    while (!a.empty()) {
        const size_t sp = a.find_first_of(" \t\r\n");
        const std::string w(a.substr(0, sp));
        a = sp == std::string_view::npos ? std::string_view() : trim(a.substr(sp));
        char* end = nullptr;
        const unsigned long long v = std::strtoull(w.c_str(), &end, 0);
        if (w.empty() || !end || *end || !live_put(v, width, out)) {
            *why = std::string(trim(answer));
            if (why->empty()) *why = "OpenOCD answered nothing";
            return false;
        }
    }
    if (out->size() != n) return *why = "OpenOCD answered " + std::to_string(out->size()) + " bytes of " + std::to_string(n), false;
    return true;
}

bool live_xp_bytes(std::string_view answer, u64 addr, u32 n, std::string* out, std::string* why, u32 width) {
    out->clear();
    for (size_t at = 0; at < answer.size();) {
        size_t nl = answer.find('\n', at);
        if (nl == std::string_view::npos) nl = answer.size();
        const std::string_view line = trim(answer.substr(at, nl - at));
        at = nl + 1;
        const size_t colon = line.find(": ");
        if (colon == std::string_view::npos) continue;
        char* end = nullptr;
        const std::string head(line.substr(0, colon));
        const u64 a = std::strtoull(head.c_str(), &end, 16);
        if (!end || *end || a != addr + out->size()) continue;
        std::string_view rest = line.substr(colon + 2);
        while (!rest.empty()) {
            const size_t sp = rest.find(' ');
            const std::string w(rest.substr(0, sp));
            rest = sp == std::string_view::npos ? std::string_view() : trim(rest.substr(sp));
            const unsigned long long v = std::strtoull(w.c_str(), &end, 16);
            if (w.empty() || !end || *end || !live_put(v, width, out)) break;
        }
    }
    if (out->size() != n) {
        *why = std::string(trim(answer));
        if (why->empty() || out->size()) *why = "QEMU answered " + std::to_string(out->size()) + " bytes of " + std::to_string(n);
        return false;
    }
    return true;
}

std::string live_halted_only(std::string_view chip) {
    std::string c;  // (as esptool names it: "ESP32-S3" is "esp32s3")
    for (const char k : chip)
        if (k != '-' && k != '_' && k != ' ') c += static_cast<char>(k >= 'A' && k <= 'Z' ? k + 32 : k);
    const char* name = c == "esp32" ? "ESP32" : c == "esp32s2" ? "ESP32-S2" : c == "esp32s3" ? "ESP32-S3" : nullptr;
    if (!name) return {};
    return "an " + std::string(name) + "'s memory can be read only while its program is stopped: pause it to see the values as they are then";
}

LiveLink::LiveLink(std::string kind, LoopbackEnd end, LoopbackDial dial) : kind_(std::move(kind)), end_(std::move(end)), dial_(std::move(dial)) {}

LiveLink::~LiveLink() { drop(); }

void LiveLink::drop() {
    if (conn_.out >= 0 && conn_.out != conn_.in) ::close(conn_.out);
    if (conn_.in >= 0) ::close(conn_.in);
    conn_ = {};
    buf_.clear();
}

bool LiveLink::connect(std::string* why) {
    if (conn_.in >= 0) return true;
    conn_ = dial_ ? dial_(end_, why, {}) : loopback_dial_tcp(end_, why);
    if (conn_.in < 0) {
        if (why->empty()) *why = "cannot reach " + end_.text();
        return false;
    }
    if (kind_ == "qemu") {  // (QMP: its greeting, then capabilities negotiated)
        std::string answer;
        if (!ask("{\"execute\":\"qmp_capabilities\"}\r\n", &answer, why, 1000)) return false;
    }
    return true;
}

// A request sent, and its answer waited for: OpenOCD's ends at 0x1a; QMP's
// is the next line with "return" or "error" (its greeting and events,
// lines of their own, passed over).
bool LiveLink::ask(const std::string& request, std::string* answer, std::string* why, int ms) {
    const int out = conn_.out >= 0 ? conn_.out : conn_.in;
    const u64 until = now_ns() + static_cast<u64>(ms) * 1'000'000ull;
    for (size_t sent = 0; sent < request.size();) {
        const ssize_t w = ::write(out, request.data() + sent, request.size() - sent);
        if (w > 0) {
            sent += static_cast<size_t>(w);
            continue;
        }
        if (w < 0 && !would_block(errno) && errno != EINTR) {
            *why = std::strerror(errno);
            drop();
            return false;
        }
        const i64 left = static_cast<i64>(until) - static_cast<i64>(now_ns());
        pollfd p{out, POLLOUT, 0};
        if (left <= 0 || ::poll(&p, 1, static_cast<int>(left / 1'000'000) + 1) <= 0) {
            *why = "it took too long to answer";
            drop();
            return false;
        }
    }
    for (;;) {
        if (kind_ == "openocd") {
            // (An answer for each command; the first's is the one wanted.)
            size_t z = buf_.find('\x1a');
            const size_t first = z;
            for (i64 more = std::ranges::count(request, '\x1a') - 1; more > 0 && z != std::string::npos; --more) z = buf_.find('\x1a', z + 1);
            if (z != std::string::npos) {
                *answer = buf_.substr(0, first);
                buf_.erase(0, z + 1);
                return true;
            }
        } else {
            for (size_t nl; (nl = buf_.find('\n')) != std::string::npos;) {
                const std::string line = buf_.substr(0, nl);
                buf_.erase(0, nl + 1);
                json::Doc d;
                if (!d.parse(line)) continue;
                const json::Value r = d.root();
                if (r["return"].exists()) {
                    *answer = r["return"].is_string() ? std::string(r["return"].str()) : std::string();
                    return true;
                }
                if (r["error"].exists()) {
                    *why = std::string(r["error"]["desc"].str());
                    if (why->empty()) *why = "QEMU said no";
                    return false;
                }
            }
        }
        const i64 left = static_cast<i64>(until) - static_cast<i64>(now_ns());
        pollfd p{conn_.in, POLLIN, 0};
        if (left <= 0 || ::poll(&p, 1, static_cast<int>(left / 1'000'000) + 1) <= 0) {
            *why = "it took too long to answer";
            drop();
            return false;
        }
        char chunk[4096];
        const ssize_t r = ::read(conn_.in, chunk, sizeof chunk);
        if (r > 0) {
            buf_.append(chunk, static_cast<size_t>(r));
        } else if (r == 0 || (!would_block(errno) && errno != EINTR)) {
            *why = r == 0 ? "closed by the other end" : std::strerror(errno);
            drop();
            return false;
        }
    }
}

bool LiveLink::read(u64 addr, u32 n, std::string* out, std::string* why, int ms, u32 width) {
    if (halted_ && !*halted_) return *why = halted_why_, false;
    if (!connect(why)) return false;
    char req[160];
    std::string answer;
    if (kind_ == "openocd") {
        if (!ask(live_tcl_ask(addr, width, n / (width / 8)) + '\x1a', &answer, why, ms)) return false;  // (rtt.hpp's tcl_command)
        return live_tcl_bytes(answer, n, out, why, width);
    }
    std::snprintf(req, sizeof req, "{\"execute\":\"human-monitor-command\",\"arguments\":{\"command-line\":\"xp /%ux%c 0x%llx\"}}\r\n", n / (width / 8), width == 8 ? 'b' : width == 16 ? 'h' : 'w', static_cast<unsigned long long>(addr));
    if (!ask(req, &answer, why, ms)) return false;
    return live_xp_bytes(answer, addr, n, out, why, width);
}

bool LiveLink::write(u64 addr, std::string_view bytes, std::string* why, int ms, u32 width) {
    if (kind_ != "openocd") return *why = "memory cannot be written through it", false;
    if (!connect(why)) return false;
    // (write_memory ADDRESS WIDTH {VALUES}: OpenOCD 0.12 src/target/target.c,
    // target_jim_write_memory; it answers nothing when it is done.)
    char b[64];
    std::snprintf(b, sizeof b, "write_memory 0x%llx %u {", static_cast<unsigned long long>(addr), width);
    std::string req = b, answer;
    for (size_t i = 0; i + width / 8 <= bytes.size(); i += width / 8) {
        u32 v = 0;
        for (u32 k = 0; k < width / 8; ++k) v |= static_cast<u32>(static_cast<u8>(bytes[i + k])) << (8 * k);
        std::snprintf(b, sizeof b, i ? " 0x%x" : "0x%x", v);
        req += b;
    }
    if (!ask(req + "}" + '\x1a', &answer, why, ms)) return false;
    if (answer.empty()) return true;
    *why = "OpenOCD: " + answer.substr(0, answer.find('\n'));
    return false;
}

}  // namespace blit

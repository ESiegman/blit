// Veryl for the adapter (hdlgen.hpp). Its compiler writes a source map
// (version 3, as JavaScript's) beside each .sv file, whose segments say
// where every word came from. A module's own names are as its source has
// them; the module's has its project's before it (counter_Counter).
#include <algorithm>
#include <array>

#include "hdlbuild.hpp"
#include "hdlgen.hpp"
#include "json.hpp"

namespace blit {

namespace {

// One number of a map's mappings (base 64, five bits each, the sign in the
// lowest); false at the end of a segment.
bool vlq(std::string_view s, size_t* at, i64* out) {
    static const std::array<int, 128> kValue = [] {
        std::array<int, 128> v{};
        v.fill(-1);
        const std::string_view digits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        for (size_t i = 0; i < digits.size(); ++i) v[static_cast<size_t>(digits[i])] = static_cast<int>(i);
        return v;
    }();
    u64 value = 0;
    u32 shift = 0;
    while (*at < s.size() && static_cast<unsigned char>(s[*at]) < 128 && shift < 60) {
        const int d = kValue[static_cast<size_t>(s[*at])];
        if (d < 0) return false;
        ++*at;
        value |= static_cast<u64>(d & 31) << shift;
        shift += 5;
        if (d & 32) continue;
        *out = (value & 1) ? -static_cast<i64>(value >> 1) : static_cast<i64>(value >> 1);
        return true;
    }
    return false;
}

std::vector<HdlMark> marks(std::string_view, std::string_view map) {
    std::vector<HdlMark> out;
    json::Doc d;
    if (map.empty() || !d.parse(std::string(map)) || d.root()["version"].integer() != 3) return out;
    std::vector<std::string> sources;
    std::vector<u32> breaks;  // (each name's line breaks: a block of another language is one segment, copied as it is)
    const std::string root(d.root()["sourceRoot"].str());
    for (json::Value v : d.root()["sources"]) sources.push_back(root + (root.empty() || root.ends_with('/') ? "" : "/") + std::string(v.str()));
    for (json::Value v : d.root()["names"]) breaks.push_back(static_cast<u32>(std::ranges::count(v.str(), '\n')));
    const std::string mappings(d.root()["mappings"].str());
    i64 src = 0, line = 0, col = 0, name = 0, made_col = 0;
    u32 made = 1;
    for (size_t i = 0; i < mappings.size();) {
        if (mappings[i] == ';' || mappings[i] == ',') {
            if (mappings[i] == ';') ++made, made_col = 0;
            ++i;
            continue;
        }
        i64 by = 0;
        if (!vlq(mappings, &i, &by)) return out;
        made_col += by;
        bool placed = false, named = false;
        if (vlq(mappings, &i, &by)) {
            src += by;
            placed = vlq(mappings, &i, &by);
            line += placed ? by : 0;
            if (placed && vlq(mappings, &i, &by)) col += by;
            if (placed && vlq(mappings, &i, &by)) name += by, named = true;
        }
        if (!placed || src < 0 || static_cast<size_t>(src) >= sources.size() || line < 0 || col < 0 || made_col < 0) continue;
        HdlMark m;
        m.line = m.last = made, m.col = static_cast<u32>(made_col) + 1;
        m.from = {sources[static_cast<size_t>(src)], static_cast<u32>(line) + 1, static_cast<u32>(col) + 1};
        if (named && name >= 0 && static_cast<size_t>(name) < breaks.size() && breaks[static_cast<size_t>(name)])
            m.copied = true, m.last = made + breaks[static_cast<size_t>(name)];
        out.push_back(std::move(m));
    }
    return out;
}

// The index after the bracket that closes the one at t[at].
size_t after_group(const std::vector<GenTok>& t, size_t at) {
    int deep = 0;
    for (; at < t.size() && t[at].kind != GenTok::kEnd; ++at) {
        if (t[at].kind != GenTok::kMark) continue;
        const char c = t[at].text[0];
        if (c == '(' || c == '[' || c == '{') ++deep;
        else if ((c == ')' || c == ']' || c == '}') && --deep == 0) return at + 1;
    }
    return at;
}

bool is(const std::vector<GenTok>& t, size_t i, std::string_view text) { return i < t.size() && t[i].kind != GenTok::kString && t[i].text == text; }

std::vector<HdlOriginal> read(const std::string& path, std::string_view text) {
    const std::vector<GenTok> t = gen_tokens(text, {.comment = "//", .blocks = true, .embedded = true});
    std::vector<HdlOriginal> out;
    for (size_t i = 0; i + 1 < t.size(); ++i) {
        if (!(is(t, i, "module") || is(t, i, "interface") || is(t, i, "package")) || t[i + 1].kind != GenTok::kIdent) continue;
        HdlOriginal o;
        o.name = t[i + 1].text, o.at = {path, t[i + 1].line, t[i + 1].col};
        o.hardware = is(t, i, "module");
        auto add = [&](size_t k, std::string of = {}) {
            if (k < t.size() && t[k].kind == GenTok::kIdent && !std::ranges::any_of(o.names, [&](const HdlOriginal::Name& n) { return n.made == t[k].text; }))
                o.names.push_back({t[k].text, t[k].text, {path, t[k].line, t[k].col}, 0, 0, std::move(of)});
        };
        // Its header: #( param NAME: ... ), then ( NAME: direction type, ... ).
        size_t k = i + 2;
        while (k < t.size() && t[k].kind != GenTok::kEnd && !is(t, k, "{") && !is(t, k, ";")) {
            if (!is(t, k, "(")) {
                ++k;
                continue;
            }
            const size_t end = after_group(t, k);
            for (size_t p = k + 1, start = 1; p < end; ++p) {
                if (is(t, p, "#") && is(t, p + 1, "[")) {  // (an attribute)
                    p = after_group(t, p + 1) - 1;
                    continue;
                }
                if (start && t[p].kind == GenTok::kIdent) {
                    if (is(t, p, "param") || is(t, p, "const")) ++p;
                    if (is(t, p + 1, ":")) add(p);
                    start = 0;
                } else if (is(t, p, ",")) {
                    start = 1;
                } else if (is(t, p, "(") || is(t, p, "[") || is(t, p, "{")) {
                    p = after_group(t, p) - 1;
                }
            }
            k = end;
        }
        if (is(t, k, "{")) {
            const size_t end = after_group(t, k);
            for (size_t p = k + 1; p < end; ++p) {
                if (is(t, p, "inst")) {  // inst NAME: project::Module
                    size_t q = p + 3;
                    std::string of;
                    while (is(t, p + 2, ":") && q < end && t[q].kind == GenTok::kIdent) {
                        of = t[q].text;
                        if (!(is(t, q + 1, ":") && is(t, q + 2, ":"))) break;
                        q += 3;
                    }
                    add(p + 1, std::move(of));
                } else if (is(t, p, "var") || is(t, p, "let") || is(t, p, "const") || is(t, p, "param") || is(t, p, "gen")) {
                    size_t q = p + 1;
                    if (is(t, q, "'")) q += 2;  // (its clock domain: let 'a x)
                    if (is(t, q, "mut")) ++q;
                    add(q);
                }
            }
            k = end ? end - 1 : k;
        }
        o.last = t[std::min(k, t.size() - 1)].line;
        i = k;
        out.push_back(std::move(o));
    }
    return out;
}

bool wrote(std::string_view verilog) {
    const std::string map = hdl_map_path("x", verilog);
    return map.ends_with(".sv.map") || map.ends_with(".v.map");
}

// `#[test(NAME)]`, and in the module after it the string its $assert or
// $error gives (what the message's numbers were put into: up to its first %).
bool test_at(std::string_view text, std::string_view test, std::string_view message, HdlPlace* at) {
    const std::vector<GenTok> t = gen_tokens(text, {.comment = "//", .blocks = true, .embedded = false});
    auto is = [&](size_t k, std::string_view s) { return k < t.size() && t[k].kind != GenTok::kString && t[k].text == s; };
    for (size_t k = 0; k < t.size(); ++k) {
        if (!is(k, "test") || !is(k + 1, "(") || !is(k + 2, test)) continue;
        at->line = t[k + 2].line, at->col = t[k + 2].col;
        size_t most = 0;  // (the longest of those that match)
        for (size_t q = k + 3; q < t.size() && !(is(q, "test") && is(q + 1, "(")); ++q) {
            if (t[q].kind != GenTok::kString || message.empty()) continue;
            const std::string_view said = std::string_view(t[q].text).substr(0, t[q].text.find('%'));
            if (said.size() <= most || !message.starts_with(said)) continue;
            most = said.size(), at->line = t[q].line, at->col = t[q].col;
        }
        return true;
    }
    return false;
}

}  // namespace

HdlFrontend hdl_veryl() {
    return {.name = "Veryl",
            .endings = {".veryl"},
            .own = nullptr,
            .project = veryl_project,
            .wrote = wrote,
            .marks = marks,
            .read = read,
            .exact = true,
            .attributes = false,
            .comment = "//",
            .top = "",
            .join = "_",
            .assign = "",
            .make = "veryl build",
            .test_at = test_at};
}

}  // namespace blit

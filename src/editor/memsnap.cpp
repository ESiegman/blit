#include "memsnap.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

#include "json.hpp"

namespace blit {

namespace {

std::string hex(u64 v, int digits) {
    char b[24];
    std::snprintf(b, sizeof b, "%0*llx", digits, static_cast<unsigned long long>(v));
    return b;
}

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

std::string bytes_words(u64 n) { return std::to_string(n) + (n == 1 ? " byte" : " bytes"); }

}  // namespace

std::string memsnap_text(const MemSnapshot& s) {
    return "{\"blit\":\"memory snapshot\",\"name\":" + json::quoted(s.name) + ",\"when\":" + json::quoted(s.when) + ",\"address\":\"0x" + hex(s.addr, 8) + "\",\"length\":" + std::to_string(s.bytes.size()) + "}\n" + s.bytes;
}

bool memsnap_head(std::string_view file, MemSnapshot* out, u64* length) {
    const size_t nl = file.find('\n');
    if (nl == std::string_view::npos || nl > 4096) return false;
    json::Doc doc;
    if (!doc.parse(std::string(file.substr(0, nl))) || doc.root()["blit"].str() != "memory snapshot") return false;
    const json::Value r = doc.root();
    const i64 n = r["length"].integer(-1);
    if (n < 0) return false;
    *length = static_cast<u64>(n);
    out->name = std::string(r["name"].str());
    out->when = std::string(r["when"].str());
    out->addr = std::strtoull(std::string(r["address"].str()).c_str(), nullptr, 0);
    return true;
}

bool memsnap_read(std::string_view file, MemSnapshot* out) {
    u64 length = 0;
    if (!memsnap_head(file, out, &length)) return false;
    file.remove_prefix(file.find('\n') + 1);
    if (file.size() != length) return false;
    out->bytes = std::string(file);
    return true;
}

bool memsnap_number(std::string_view said, u64* value) {
    said = trimmed(said);
    const size_t eq = said.find(" = ");
    if (!said.starts_with("$") || eq == std::string_view::npos) return false;
    const std::string v(said.substr(eq + 3));
    char* end = nullptr;
    if (v.empty() || !std::isdigit(static_cast<unsigned char>(v[0]))) return false;
    *value = std::strtoull(v.c_str(), &end, 0);
    return !*end || *end == ' ';  // (" <rx_buf>" after an address)
}

bool memsnap_ask(std::string_view typed, std::string* expr, u64* len, std::string* why) {
    *len = 0;
    std::string_view e = trimmed(typed);
    // (The last comma outside brackets: "f(a, b)" and "m[1]" have their own.)
    size_t comma = std::string_view::npos;
    int deep = 0;
    for (size_t i = 0; i < e.size(); ++i) {
        if (e[i] == '(' || e[i] == '[') ++deep;
        else if (e[i] == ')' || e[i] == ']') --deep;
        else if (e[i] == ',' && !deep) comma = i;
    }
    if (comma != std::string_view::npos) {
        const std::string n(trimmed(e.substr(comma + 1)));
        e = trimmed(e.substr(0, comma));
        char* end = nullptr;
        *len = n.empty() || !std::isdigit(static_cast<unsigned char>(n[0])) ? 0 : std::strtoull(n.c_str(), &end, 0);
        std::string_view unit = end ? trimmed(end) : std::string_view();
        if (*len && !unit.empty()) {
            const char u = static_cast<char>(std::toupper(static_cast<unsigned char>(unit[0])));
            unit.remove_prefix(1);
            if (unit == "B" || unit == "iB") unit = {};
            if ((u == 'K' || u == 'M') && unit.empty() && *len <= kMemSnapMost) *len <<= u == 'K' ? 10 : 20;
            else if (u != 'B' || !unit.empty()) *len = 0;
        }
        if (!*len) return *why = "\"" + n + "\" is no length: 256, 0x100 or 4K", false;
    }
    if (e.empty()) return *why = "an address or an expression, then its length: rx_buf, or 0x20000000, 4K", false;
    if (*len > kMemSnapMost) return *why = "a snapshot holds 16 MB at most", false;
    *expr = std::string(e);
    return true;
}

MemDiff mem_diff(const MemSnapshot& a, const MemSnapshot& b) {
    MemDiff d;
    const u64 a1 = a.addr + a.bytes.size(), b1 = b.addr + b.bytes.size();
    const u64 from = std::max(a.addr, b.addr), to = std::min(a1, b1);
    d.by_address = from < to;
    if (d.by_address) d.a = from - a.addr, d.b = from - b.addr, d.len = to - from;
    else d.len = std::min(a.bytes.size(), b.bytes.size());
    for (u64 i = 0; i < d.len; ++i) {
        if (a.bytes[static_cast<size_t>(d.a + i)] == b.bytes[static_cast<size_t>(d.b + i)]) continue;
        if (!d.runs.empty() && d.runs.back().at + d.runs.back().len == i) ++d.runs.back().len;
        else d.runs.push_back({i, 1});
        ++d.differ;
    }
    return d;
}

std::string memsnap_words(const MemSnapshot& s, u64 length) {
    const std::string at = "0x" + hex(s.addr, 8);
    return s.when + "  " + (s.name == at ? "" : s.name + "  ") + at + ", " + bytes_words(length);
}

MemDiffText mem_diff_text(const MemSnapshot& a, const MemSnapshot& b, const MemDiff& d, bool whole) {
    MemDiffText out;
    const auto add = [&](std::string_view s, u8 st) {
        if (s.empty()) return;
        if (out.style.empty() ? st != 0 : out.style.back() != st) out.off.push_back(static_cast<u32>(out.text.size())), out.style.push_back(st);
        out.text += s;
    };
    const auto line = [&](std::string_view s, u8 st) {
        add(s, st), add("\n", 0);
        out.addrs.push_back(~u64{0});
    };
    if (!d.len) line("The two hold no bytes to compare", 0);
    else if (!d.differ) line("The same: " + bytes_words(d.len), 0);
    else line(bytes_words(d.differ) + (d.differ == 1 ? " differs" : " differ") + " of " + std::to_string(d.len) + ", in " + std::to_string(d.runs.size()) + (d.runs.size() == 1 ? " place" : " places"), 0);
    line("left   " + memsnap_words(a), 4);
    line("right  " + memsnap_words(b), 4);
    if (!d.by_address && d.len) line("They are of different places: compared from the start of each, at the right one's addresses", 4);
    if (const u64 left = a.bytes.size() - d.len, right = b.bytes.size() - d.len; left || right)
        line("Only what both hold is compared (" + bytes_words(left) + " of the left and " + bytes_words(right) + " of the right are not)", 4);
    line("", 0);
    if (!d.len) return out;

    // (Rows start where the addresses are a multiple of 16, as a memory view's do.)
    const u64 base = b.addr + d.b, first = base & ~u64{15}, end = base + d.len;
    const int digits = end > 0xffffffffull ? 16 : 8;
    size_t run = 0;
    u64 same = 0;
    const auto folded = [&] {
        if (same) line("          \xE2\x80\xA6 " + bytes_words(same) + " the same", 4);
        same = 0;
    };
    for (u64 row = first; row < end; row += 16) {
        const u64 r0 = std::max(row, base) - base, r1 = std::min(row + 16, end) - base;
        while (run < d.runs.size() && d.runs[run].at + d.runs[run].len <= r0) ++run;
        const bool differs = run < d.runs.size() && d.runs[run].at < r1;
        if (!differs && !whole) {
            same += r1 - r0;
            continue;
        }
        folded();
        const auto is = [&](u64 i) { return a.bytes[static_cast<size_t>(d.a + i)] != b.bytes[static_cast<size_t>(d.b + i)]; };
        const auto side = [&](const MemSnapshot& s, u64 from) {
            for (u64 k = 0; k < 16; ++k) {
                if (k == 8) add(" ", 0);
                const u64 at = row + k;
                if (at < base || at >= end) add("   ", 0);
                else add(" ", 0), add(hex(static_cast<u8>(s.bytes[static_cast<size_t>(from + at - base)]), 2), is(at - base) ? 3 : 0);
            }
            add("  ", 0);
            for (u64 k = 0; k < 16; ++k) {
                const u64 at = row + k;
                if (at < base || at >= end) {
                    add(" ", 0);
                    continue;
                }
                const char c = s.bytes[static_cast<size_t>(from + at - base)];
                add(std::string(1, c >= 0x20 && c < 0x7f ? c : '.'), is(at - base) ? 3 : 4);
            }
        };
        add(hex(row, digits), 4);
        add(" ", 0);
        side(a, d.a);
        add("  \xE2\x94\x82", 4);
        side(b, d.b);
        add("\n", 0);
        if (differs) out.differing.push_back(static_cast<u32>(out.addrs.size()));
        out.addrs.push_back(std::max(row, base));
    }
    folded();
    return out;
}

}  // namespace blit

#include "hexdiff.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>

#include "elf.hpp"
#include "elfdiff.hpp"
#include "fnv.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

constexpr u64 kPrime = kFnvPrime;  // (the rolling hash's base)
constexpr u64 kMerge = 8;                 // (changes closer than this are one)
constexpr u64 kShift = 64;                // (bytes changed, put in or taken out, tried first)
constexpr u64 kConfirm = 32;              // (bytes after them that must be the same)
constexpr u64 kSame = 64u << 10;          // (bytes looked at in one go while they are the same)
constexpr u64 kRowsMost = 32;             // (rows of each side of a change shown)
constexpr size_t kHunksMost = 2000;       // (changes laid out)
constexpr size_t kSymbolsMost = 40;       // (symbols listed whose size changed)
constexpr u64 kElfMost = 512ull << 20;    // (an ELF read for its sections, at most)

u64 hash_of(std::string_view s, u64 at, u64 k) {
    u64 h = 0;
    for (u64 i = 0; i < k; ++i) h = h * kPrime + static_cast<u8>(s[at + i]);
    return h;
}

struct Anchor {
    u64 hash;
    u64 at;
    bool operator<(const Anchor& o) const { return hash != o.hash ? hash < o.hash : at < o.at; }
};

std::string hex8(u64 v) {
    char b[24];
    std::snprintf(b, sizeof b, "%08llx", static_cast<unsigned long long>(v));
    return b;
}

// A name in a column `width` characters wide: the rest left out, or blanks after it.
std::string column(std::string_view s, size_t width) {
    std::string out(utf8_head(s, width));
    out.append(width - utf8_count(out), ' ');
    return out;
}

std::string signed_text(i64 v) { return (v > 0 ? "+" : "") + std::to_string(v); }

// A row of a table of sizes: a name, what it was and what it is (-1: not there).
std::string size_row(std::string_view name, i64 was, i64 now) {
    char sizes[80];
    std::snprintf(sizes, sizeof sizes, " %10s  %10s  ", was < 0 ? "(none)" : std::to_string(was).c_str(), now < 0 ? "(none)" : std::to_string(now).c_str());
    return "  " + column(name, 34) + sizes + (was < 0 ? "new" : now < 0 ? "gone" : signed_text(now - was)) + "\n";
}

}  // namespace

std::vector<HexHunk> hex_diff(std::string_view a, std::string_view b, std::stop_token stop) {
    std::vector<HexHunk> out;
    const u64 na = a.size(), nb = b.size();
    // (blocks of 16 bytes, larger for a large file: no more than 16M of them)
    u64 k = 16;
    while (na / k > (16u << 20)) k *= 2;
    std::vector<Anchor> anchors;  // (made for the first change that needs them: a few bytes changed here and there need none)
    u64 top = 1;  // (kPrime to the power k - 1, for taking a byte out of the hash)
    for (u64 i = 1; i < k; ++i) top *= kPrime;
    u64 pa = 0, pb = 0;
    for (;;) {
        // (what is the same from here)
        while (std::min(na - pa, nb - pb) >= kSame && std::memcmp(a.data() + pa, b.data() + pb, kSame) == 0) {
            if (stop.stop_requested()) return {};
            pa += kSame, pb += kSame;
        }
        while (pa < na && pb < nb && a[pa] == b[pb]) ++pa, ++pb;
        if (pa == na && pb == nb) break;
        if (pa == na || pb == nb) {
            out.push_back({pa, na - pa, pb, nb - pb});
            break;
        }
        // (a few bytes changed, put in or taken out: the bytes after them the
        // same for a while, tried first, in the order the sizes suggest)
        bool found = false;
        auto agree = [&](u64 i, u64 j) {
            if (i > na || j > nb) return false;
            const u64 n = std::min<u64>({kConfirm, na - i, nb - j});
            if (n < kConfirm && !(i + n == na && j + n == nb)) return false;
            return a.compare(i, n, b.substr(j, n)) == 0;
        };
        for (u64 d = 1; d <= kShift && !found; ++d) {
            const std::pair<u64, u64> tries[3][3] = {
                {{d, d}, {0, d}, {d, 0}},  // (the same size: a change in place first)
                {{0, d}, {d, d}, {d, 0}},  // (the second larger: bytes put in)
                {{d, 0}, {d, d}, {0, d}},  // (smaller: taken out)
            };
            for (const auto& [da, db] : tries[na == nb ? 0 : nb > na ? 1 : 2])
                if (agree(pa + da, pb + db)) {
                    out.push_back({pa, da, pb, db});
                    pa += da, pb += db;
                    found = true;
                    break;
                }
        }
        if (found) continue;
        // (the next place a block of the first is in the second, after
        // here in both: of several, the one nearest the line they were on)
        if (nb - pb >= k && na - pa >= k) {
            if (anchors.empty()) {
                anchors.reserve((na - pa) / k + 1);
                for (u64 i = (pa + k - 1) / k * k; i + k <= na; i += k) {  // (those before here are of no use any more)
                    if ((i & 0xfffff) == 0 && stop.stop_requested()) return {};
                    anchors.push_back({hash_of(a, i, k), i});
                }
                std::sort(anchors.begin(), anchors.end());
            }
            u64 h = hash_of(b, pb, k);
            for (u64 j = pb;; ++j) {
                if ((j & 0xffff) == 0 && stop.stop_requested()) return {};
                if (j > pb) h = (h - static_cast<u8>(b[j - 1]) * top) * kPrime + static_cast<u8>(b[j + k - 1]);
                auto lo = std::lower_bound(anchors.begin(), anchors.end(), Anchor{h, 0});
                if (lo != anchors.end() && lo->hash == h) {
                    const u64 want = pa + (j - pb);
                    auto near = std::lower_bound(lo, anchors.end(), Anchor{h, want});
                    u64 best = ~0ull, dist = ~0ull;
                    auto consider = [&](std::vector<Anchor>::iterator it) {
                        if (it == anchors.end() || it->hash != h || it->at < pa) return;
                        if (a.compare(it->at, k, b.substr(j, k)) != 0) return;
                        const u64 d = it->at > want ? it->at - want : want - it->at;
                        if (d < dist) dist = d, best = it->at;
                    };
                    consider(near);
                    if (near != lo) consider(std::prev(near));
                    if (best != ~0ull) {
                        u64 i = best, jj = j;
                        while (i > pa && jj > pb && a[i - 1] == b[jj - 1]) --i, --jj;
                        out.push_back({pa, i - pa, pb, jj - pb});
                        pa = i, pb = jj;
                        found = true;
                        break;
                    }
                }
                if (j + k >= nb) break;
            }
        }
        if (!found) {
            out.push_back({pa, na - pa, pb, nb - pb});
            break;
        }
    }
    // (changes a few bytes apart: one)
    std::vector<HexHunk> merged;
    for (const HexHunk& h : out) {
        if (!merged.empty()) {
            HexHunk& m = merged.back();
            const u64 gap = h.a - (m.a + m.an);
            if (gap < kMerge && h.b - (m.b + m.bn) == gap) {
                m.an = h.a + h.an - m.a, m.bn = h.b + h.bn - m.b;
                continue;
            }
        }
        merged.push_back(h);
    }
    return merged;
}

HexDiffText hex_diff_lay(std::string_view a, std::string_view b, const std::vector<HexHunk>& hunks, const std::string& name_a, const std::string& name_b) {
    HexDiffText t;
    u8 now = 255;
    auto style = [&](u8 s) {
        if (s == now) return;
        t.off.push_back(static_cast<u32>(t.text.size()));
        t.style.push_back(s);
        now = s;
    };
    u64 lines = 0;  // (put so far)
    auto put = [&](const std::string& s, u8 st) {
        style(st);
        t.text += s;
        lines += static_cast<u64>(std::ranges::count(s, '\n'));
    };
    u64 differ_a = 0, differ_b = 0;
    for (const HexHunk& h : hunks) differ_a += h.an, differ_b += h.bn;
    put(name_a + " \xE2\x87\x84 " + name_b + "  \xC2\xB7 ", 4);
    if (hunks.empty()) put(a.size() == b.size() ? "the same " + std::to_string(a.size()) + " bytes\n" : "the same\n", 3);
    else
        put(std::to_string(hunks.size()) + (hunks.size() == 1 ? " change" : " changes") + "  \xC2\xB7 " + std::to_string(differ_a) + " bytes of " + std::to_string(a.size()) + " differ in " + name_a + ", " +
                std::to_string(differ_b) + " of " + std::to_string(b.size()) + " in " + name_b + "\n",
            4);
    t.summary = std::to_string(hunks.size()) + (hunks.size() == 1 ? " change, " : " changes, ") + std::to_string(differ_a) + " and " + std::to_string(differ_b) + " bytes";

    // Two ELF files: their sections' and symbols' sizes, and where each change is.
    std::shared_ptr<const Elf> ea, eb;
    if (is_elf(a) && is_elf(b) && a.size() <= kElfMost && b.size() <= kElfMost) {
        std::string why;
        ea = Elf::read(std::string(a), &why);
        eb = ea ? Elf::read(std::string(b), &why) : nullptr;
        if (!eb) ea = nullptr;
    }
    if (ea) {
        const std::string ida = ea->build_id(), idb = eb->build_id();
        put("ELF " + ea->machine_name() + (ida.empty() && idb.empty() ? std::string() : ida == idb ? "  \xC2\xB7 the same build id" : "  \xC2\xB7 build id " + (ida.empty() ? std::string("none") : ida.substr(0, 12)) + " \xE2\x86\x92 " + (idb.empty() ? std::string("none") : idb.substr(0, 12))) + "\n", 4);
        put("\n", 0);
        put("Sections                              " + column(name_a, 10) + "  " + column(name_b, 10) + "  change\n", 3);
        std::map<std::string, std::pair<i64, i64>> secs;  // (by name: each file's size, -1 none)
        std::vector<std::string> order;
        for (const ElfSection& s : ea->sections())
            if (!s.name.empty()) {
                auto [it, made] = secs.try_emplace(std::string(s.name), std::pair<i64, i64>{-1, -1});
                if (made) order.emplace_back(s.name);
                it->second.first = std::max<i64>(it->second.first, 0) + static_cast<i64>(s.size);  // (several of one name: added up)
            }
        for (const ElfSection& s : eb->sections())
            if (!s.name.empty()) {
                auto [it, made] = secs.try_emplace(std::string(s.name), std::pair<i64, i64>{-1, -1});
                if (made) order.emplace_back(s.name);
                it->second.second = std::max<i64>(it->second.second, 0) + static_cast<i64>(s.size);
            }
        size_t changed = 0;
        for (const std::string& n : order) {
            const auto [sa, sb] = secs[n];
            if (sa == sb) continue;
            ++changed;
            put(size_row(n, sa, sb), 0);
        }
        if (!changed) put("  each of the " + std::to_string(order.size()) + " sections the same size\n", 4);
        // (One made from another file with the same name is another symbol.)
        const std::map<std::string, ElfSymbolSize> syms_a = elf_symbol_sizes(*ea), syms_b = elf_symbol_sizes(*eb);
        struct Change {
            std::string_view name;
            i64 sa, sb;
        };
        std::vector<Change> ch;
        for (const auto& [n, s] : syms_a) {
            const auto it = syms_b.find(n);
            if (it == syms_b.end()) ch.push_back({n, static_cast<i64>(s.size), -1});
            else if (it->second.size != s.size) ch.push_back({n, static_cast<i64>(s.size), static_cast<i64>(it->second.size)});
        }
        for (const auto& [n, s] : syms_b)
            if (!syms_a.contains(n)) ch.push_back({n, -1, static_cast<i64>(s.size)});
        auto by = [](const Change& c) { return c.sa < 0 ? c.sb : c.sb < 0 ? c.sa : c.sb > c.sa ? c.sb - c.sa : c.sa - c.sb; };
        std::sort(ch.begin(), ch.end(), [&](const Change& x, const Change& y) { return by(x) != by(y) ? by(x) > by(y) : x.name < y.name; });
        put("\n", 0);
        put("Symbols whose size changed\n", 3);
        if (ch.empty()) put("  none of the " + std::to_string(syms_a.size()) + "\n", 4);
        for (size_t i = 0; i < ch.size() && i < kSymbolsMost; ++i) {
            const Change& c = ch[i];
            std::string n(c.name);
            if (utf8_count(n) > 34) {  // (its file kept)
                const size_t file = n.ends_with(')') ? std::min<size_t>(utf8_count(std::string_view(n).substr(std::min(n.rfind(" ("), n.size()))), 20) : 0;
                n = std::string(utf8_head(n, 32 - file)) + ".." + std::string(utf8_tail(n, file));
            }
            put(size_row(n, c.sa, c.sb), 0);
        }
        if (ch.size() > kSymbolsMost) put("  and " + std::to_string(ch.size() - kSymbolsMost) + " more\n", 4);
        t.summary += " | sections changed " + std::to_string(changed) + " | symbols changed " + std::to_string(ch.size());
    }

    // Where an offset of the first file is: its section, and the function at it.
    auto where = [&](u64 off) -> std::string {
        if (!ea) return {};
        const ElfSection* in = nullptr;
        for (const ElfSection& s : ea->sections())
            if (s.type != 8 && s.size && off >= s.offset && off < s.offset + s.size && (!in || s.size < in->size)) in = &s;
        if (!in) return off < 64 ? "  \xC2\xB7 the ELF header" : std::string();
        std::string w = "  \xC2\xB7 " + std::string(in->name.empty() ? std::string_view("(a section)") : in->name);
        if ((in->flags & 2) && in->addr) {  // (SHF_ALLOC: in memory, where its symbols are)
            u64 into = 0;
            if (const ElfSymbol* f = ea->function_at(in->addr + (off - in->offset), &into); f && !f->name.empty()) {
                char plus[24];
                std::snprintf(plus, sizeof plus, "+0x%llx", static_cast<unsigned long long>(into));
                w += "  \xC2\xB7 in " + std::string(f->name) + (into ? plus : "");
            }
        }
        return w;
    };

    // Rows of 16 bytes: offset, the bytes in hex (those in the change in the
    // accent), the bytes as text.
    auto rows = [&](char sign, std::string_view s, u64 from, u64 n, u64 other_from, std::string_view other) {
        if (!n) {
            put(std::string(1, sign) + " (none)\n", 4);
            return;
        }
        const u64 first = from / 16 * 16, last = (from + n + 15) / 16 * 16;
        u64 shown = 0;
        for (u64 r = first; r < last && r < s.size(); r += 16, ++shown) {
            if (shown == kRowsMost) {
                put(std::string(1, sign) + " \xE2\x80\xA6 " + std::to_string(from + n - r) + " more bytes\n", 4);
                break;
            }
            put(std::string(1, sign) + " " + hex8(r) + "  ", 4);
            std::string text;
            for (u64 i = r; i < r + 16; ++i) {
                if (i == r + 8) put(" ", 0);
                if (i >= s.size()) {
                    put("   ", 0);
                    continue;
                }
                const u8 c = static_cast<u8>(s[i]);
                const bool in = i >= from && i < from + n;
                // (a byte the same as the other's at the same place in the change: plain)
                const bool same = in && n && other_from + (i - from) < other.size() && other[other_from + (i - from)] == s[i];
                char hx[4];
                std::snprintf(hx, sizeof hx, "%02x ", c);
                put(hx, in ? (same ? 0 : 3) : 4);
                text += c >= 0x20 && c < 0x7f ? static_cast<char>(c) : '.';
            }
            put(" " + text + "\n", 4);
        }
    };

    u64 at_a = 0;
    size_t laid = 0;
    for (const HexHunk& h : hunks) {
        if (laid == kHunksMost) {
            put("\n", 0);
            put("\xE2\x80\xA6 and " + std::to_string(hunks.size() - kHunksMost) + " more changes\n", 4);
            break;
        }
        ++laid;
        put("\n", 0);
        if (h.a > at_a) put("  \xE2\x8B\xAF " + std::to_string(h.a - at_a) + " bytes the same\n", 4);
        t.hunk_lines.push_back(lines);
        put("@@ " + name_a + " 0x" + hex8(h.a) + " (" + std::to_string(h.an) + (h.an == 1 ? " byte" : " bytes") + ")  " + name_b + " 0x" + hex8(h.b) + " (" + std::to_string(h.bn) + (h.bn == 1 ? " byte" : " bytes") + ")" + where(h.a) + "\n", 3);
        rows('-', a, h.a, h.an, h.b, b);
        rows('+', b, h.b, h.bn, h.a, a);
        at_a = h.a + h.an;
    }
    if (!hunks.empty() && at_a < a.size() && laid == hunks.size()) {
        put("\n", 0);
        put("  \xE2\x8B\xAF " + std::to_string(a.size() - at_a) + " bytes the same\n", 4);
    }
    if (!t.text.empty() && t.text.back() == '\n') t.text.pop_back();
    return t;
}

}  // namespace blit

// A heap's map kept as a file, and two compared (heapkept.hpp).
#include "heapkept.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <map>
#include <tuple>
#include <unordered_map>
#include <utility>

#include "amount.hpp"

namespace blit {

namespace {

constexpr std::string_view kMagic = "blit heap map ";  // (then its version and a line's end)
constexpr int kVersion = 1;
constexpr std::string_view kEnd = "end\n";
constexpr u64 kMostAddress = 1ull << 57;  // (the most any of today's processors has)
constexpr u64 kMostArena = 1ull << 46;

std::string right(std::string s, size_t w) { return s.size() < w ? std::string(w - s.size(), ' ') + s : s; }

// Numbers seven bits a byte, the lowest first; a text once, and then by its
// number (a program's stacks have the same functions over and over).
class Out {
public:
    std::string text;
    void number(u64 n) {
        for (; n >= 0x80; n >>= 7) text += static_cast<char>(n | 0x80);
        text += static_cast<char>(n);
    }
    void with_sign(i64 n) { number((static_cast<u64>(n) << 1) ^ static_cast<u64>(n >> 63)); }
    void words(const std::string& s) {
        const auto [at, fresh] = seen_.try_emplace(s, seen_.size());
        number(at->second);
        if (fresh) number(s.size()), text += s;
    }
    void place(const HeapPlace& p) { words(p.name), words(p.file), number(p.line); }

private:
    std::unordered_map<std::string, size_t> seen_;
};

class In {
public:
    explicit In(std::string_view text) : text_(text) {}
    bool ok = true;
    std::string_view rest() const { return text_.substr(at_); }
    u64 number() {
        u64 n = 0;
        for (int shift = 0; shift < 64; shift += 7) {
            if (at_ >= text_.size()) break;
            const u8 b = static_cast<u8>(text_[at_++]);
            n |= static_cast<u64>(b & 0x7f) << shift;
            if (!(b & 0x80)) return n;
        }
        ok = false;
        return 0;
    }
    i64 with_sign() {
        const u64 n = number();
        return static_cast<i64>((n >> 1) ^ (~(n & 1) + 1));
    }
    // So many records follow, each of a byte at the least: no more than there are bytes.
    size_t count() {
        const u64 n = number();
        if (n > text_.size() - at_) ok = false;
        return ok ? static_cast<size_t>(n) : 0;
    }
    std::string words() {
        const u64 n = number();
        if (n < seen_.size()) return std::string(seen_[static_cast<size_t>(n)]);
        const size_t size = count();
        if (n != seen_.size()) ok = false;
        if (!ok) return {};
        seen_.push_back(text_.substr(at_, size));
        at_ += size;
        return std::string(seen_.back());
    }
    HeapPlace place() {
        HeapPlace p;
        p.name = words();
        p.file = words();
        p.line = static_cast<u32>(number());
        return p;
    }

private:
    std::string_view text_;
    size_t at_ = 0;
    std::vector<std::string_view> seen_;
};

}  // namespace

std::string heap_blocks(u64 n) {
    std::string s = std::to_string(n);
    for (size_t at = s.size(); at > 3; at -= 3) s.insert(at - 3, ",");
    return s + (n == 1 ? " block" : " blocks");
}

std::string heap_kept_text(const HeapKeptMap& m) {
    const HeapView& v = m.view;
    Out o;
    o.text = std::string(kMagic) + std::to_string(kVersion) + "\n";
    o.words(m.command), o.words(m.dir), o.with_sign(m.started), o.words(m.how);
    o.words(v.title), o.words(v.allocator), o.words(v.note), o.number((v.ended ? 1 : 0) | (v.broken ? 2 : 0));
    o.number(v.now), o.number(v.per_ms), o.number(v.most), o.with_sign(v.made), o.with_sign(v.freed), o.with_sign(v.least_free);
    // (The blocks outside every arena are put in one of their own again as it is read: heap_arrange.)
    o.number(static_cast<u64>(std::ranges::count(v.arenas, false, &HeapArena::apart)));
    for (const HeapArena& a : v.arenas)
        if (!a.apart) o.words(a.name), o.number(a.lo), o.number(a.hi - a.lo), o.number(a.gap), o.number(a.head), o.number(a.ahead), o.number(a.align);
    o.number(v.groups.size());
    for (const HeapGroup& g : v.groups) {
        o.words(g.key), o.place(g.place), o.number(g.stacks), o.with_sign(g.made), o.with_sign(g.freed);
        o.number(g.growth.grows ? 1 : 0), o.with_sign(g.growth.bytes), o.with_sign(g.growth.count), o.number(g.growth.ms), o.words(g.trend);
        o.number(g.stack.size());
        for (const HeapPlace& p : g.stack) o.place(p);
    }
    std::vector<HeapBlock> blocks = v.blocks;
    std::ranges::sort(blocks, {}, &HeapBlock::at);
    o.number(blocks.size());
    u64 at = 0;
    for (const HeapBlock& b : blocks) {
        o.number(b.at - at), o.number(b.size), o.number(b.asked ? b.size - std::min(b.asked, b.size) + 1 : 0), o.number(b.group), o.number(b.born);
        at = b.at;
    }
    o.text += kEnd;
    return std::move(o.text);
}

bool heap_kept_read(std::string_view text, HeapKeptMap* out, std::string* why) {
    *out = {};
    const size_t line = text.substr(0, 64).find('\n');
    if (!text.starts_with(kMagic) || line == std::string_view::npos) return *why = "it is not a heap map blit kept", false;
    const int version = std::atoi(std::string(text.substr(kMagic.size(), line - kMagic.size())).c_str());
    if (version > kVersion) return *why = "a newer blit wrote it (its form is " + std::to_string(version) + ", this blit reads up to " + std::to_string(kVersion) + ")", false;
    if (version < 1) return *why = "it is not a heap map blit kept", false;
    if (!text.ends_with(kEnd)) return *why = "it was cut short", false;
    In in(text.substr(line + 1, text.size() - kEnd.size() - line - 1));
    HeapView& v = out->view;
    out->command = in.words(), out->dir = in.words(), out->started = in.with_sign(), out->how = in.words();
    v.title = in.words(), v.allocator = in.words(), v.note = in.words();
    const u64 flags = in.number();
    v.ended = flags & 1, v.broken = flags & 2;
    v.now = in.number(), v.per_ms = static_cast<u32>(in.number()), v.most = in.number(), v.made = in.with_sign(), v.freed = in.with_sign(), v.least_free = in.with_sign();
    bool sound = v.per_ms > 0;
    u64 arenas = 0;
    for (size_t n = in.count(); n > 0 && in.ok && sound; --n) {
        HeapArena a;
        a.name = in.words();
        a.lo = in.number();
        const u64 size = in.number();
        a.gap = static_cast<u32>(in.number()), a.head = static_cast<u32>(in.number()), a.ahead = static_cast<u32>(in.number()), a.align = static_cast<u32>(in.number());
        arenas += std::min(size, kMostArena);
        sound = a.lo < kMostAddress && size > 0 && size <= kMostArena && arenas <= kMostArena && a.align > 0 && (v.arenas.empty() || v.arenas.back().hi <= a.lo);
        a.hi = a.lo + size;
        v.arenas.push_back(std::move(a));
    }
    for (size_t n = in.count(); n > 0 && in.ok && sound; --n) {
        HeapGroup& g = v.groups.emplace_back();
        g.key = in.words(), g.place = in.place(), g.stacks = static_cast<size_t>(in.number()), g.made = in.with_sign(), g.freed = in.with_sign();
        g.growth.grows = in.number() & 1, g.growth.bytes = in.with_sign(), g.growth.count = in.with_sign(), g.growth.ms = in.number(), g.trend = in.words();
        for (size_t k = in.count(); k > 0 && in.ok; --k) g.stack.push_back(in.place());
    }
    u64 at = 0, held = 0;
    for (size_t n = in.count(); n > 0 && in.ok && sound; --n) {
        HeapBlock b;
        const u64 from = in.number();
        b.size = in.number();
        const u64 spare = in.number();
        b.group = static_cast<u32>(in.number()), b.born = in.number();
        sound = from < kMostAddress && at + from < kMostAddress && b.size > 0 && b.size <= kMostArena && spare <= b.size + 1 && b.group < v.groups.size();
        held += std::min(b.size, kMostArena);
        sound = sound && held <= kMostArena;
        at += from, b.at = at, b.asked = spare ? b.size - (spare - 1) : 0;
        v.blocks.push_back(b);
    }
    if (!in.ok || !sound || !in.rest().empty()) {
        *out = {};
        return *why = "it is damaged", false;
    }
    heap_arrange(&v);
    return true;
}

// ---------------------------------------------------------------- two compared

HeapDiff heap_diff(const HeapView& before, const HeapView& now) {
    using At = std::tuple<std::string, std::string, u32>;
    struct Pair {
        const HeapGroup *was = nullptr, *is = nullptr;
    };
    std::map<At, Pair> all;
    const auto at = [](const HeapGroup& g) { return At(g.place.name, g.place.file, g.place.line); };
    for (const HeapGroup& g : before.groups) all[at(g)].was = &g;
    for (const HeapGroup& g : now.groups) all[at(g)].is = &g;
    // (The lines of a function one side alone has: where each has one, it moved.)
    struct Left {
        std::vector<At> was, is;
    };
    std::map<std::pair<std::string, std::string>, Left> left;
    for (const auto& [k, p] : all) {
        if ((p.was && p.is) || std::get<1>(k).empty()) continue;
        Left& l = left[{std::get<0>(k), std::get<1>(k)}];
        (p.was ? l.was : l.is).push_back(k);
    }
    std::map<At, u32> moved;
    for (const auto& [name, l] : left) {
        if (l.was.size() != 1 || l.is.size() != 1) continue;
        all[l.is[0]].was = all[l.was[0]].was;
        all.erase(l.was[0]);
        moved[l.is[0]] = std::get<2>(l.was[0]);
    }

    HeapDiff d;
    d.bytes_was = before.bytes, d.bytes = now.bytes, d.count_was = before.blocks.size(), d.count = now.blocks.size();
    const NumberRule rule = number_rule("heap", "B");
    const auto verdict = [&](u64 a, u64 b) { return number_change({static_cast<double>(a)}, {static_cast<double>(b)}, rule).verdict; };
    for (const auto& [k, p] : all) {
        HeapChange c;
        c.place = (p.is ? p.is : p.was)->place;
        if (const auto m = moved.find(k); m != moved.end()) c.line_was = m->second;
        if (p.was) c.bytes_was = p.was->bytes, c.count_was = p.was->count;
        if (p.is) c.bytes = p.is->bytes, c.count = p.is->count, c.grows = p.is->growth.grows;
        if (!c.count_was && !c.count) continue;  // (it gave all of it back, both times)
        c.verdict = verdict(c.bytes_was, c.bytes);
        if (!number_changed(c.verdict)) c.verdict = verdict(c.count_was, c.count);
        d.rows.push_back(std::move(c));
    }
    const auto by = [](const HeapChange& c) { return c.bytes > c.bytes_was ? c.bytes - c.bytes_was : c.bytes_was - c.bytes; };
    std::ranges::stable_sort(d.rows, [&](const HeapChange& x, const HeapChange& y) {
        if (x.grows != y.grows) return x.grows;
        if (number_changed(x.verdict) != number_changed(y.verdict)) return number_changed(x.verdict);
        if (by(x) != by(y)) return by(x) > by(y);
        return x.bytes > y.bytes;
    });
    return d;
}

namespace {

// "+1.2 MB", "-88 B", "" for none.
std::string bytes_moved(u64 was, u64 is) { return is == was ? std::string() : is > was ? "+" + size_text(is - was) : "-" + size_text(was - is); }
std::string blocks_moved(u64 was, u64 is) { return is == was ? std::string() : is > was ? "+" + std::to_string(is - was) : "-" + std::to_string(was - is); }

std::string at_line(const HeapPlace& p) { return p.file.empty() ? std::string() : p.file.substr(p.file.find_last_of('/') + 1) + (p.line ? ":" + std::to_string(p.line) : ""); }

}  // namespace

std::string heap_diff_sum(const HeapDiff& d) {
    if (d.bytes == d.bytes_was && d.count == d.count_was) return "In all: as much, " + size_text(d.bytes) + " in " + heap_blocks(d.count);
    const std::string bytes = bytes_moved(d.bytes_was, d.bytes);
    return "In all: " + (bytes.empty() ? "as many bytes" : bytes) + ", " + (d.count == d.count_was ? "as many blocks" : d.count > d.count_was ? "+" + heap_blocks(d.count - d.count_was) : "-" + heap_blocks(d.count_was - d.count));
}

std::string heap_diff_columns() { return "  " + right("bytes", 10) + right("before", 10) + right("now", 10) + right("blocks", 11) + right("before", 10) + right("now", 10) + "   held by"; }

std::string heap_diff_words(const HeapChange& c) {
    std::string s = "  " + right(bytes_moved(c.bytes_was, c.bytes), 10) + right(size_text(c.bytes_was), 10) + right(size_text(c.bytes), 10);
    s += right(blocks_moved(c.count_was, c.count), 11) + right(std::to_string(c.count_was), 10) + right(std::to_string(c.count), 10) + "   ";
    if (c.grows) s += "grows: ";
    s += c.place.name;
    if (const std::string at = at_line(c.place); !at.empty()) s += "  " + at;
    if (c.line_was) s += " (line " + std::to_string(c.line_was) + " before)";
    return s;
}

std::string heap_kept_log(const HeapView& v, size_t holders) {
    std::string out;
    for (const std::string& l : heap_lines(v)) out += l + "\n";
    if (const std::string grows = heap_growth_words(v); !grows.empty()) out += grows + "\n";
    if (!v.note.empty()) out += v.note + "\n";
    const std::vector<u32> order = heap_order(v);
    if (order.empty()) return out + "Nothing is held\n";
    out += heap_columns(v) + "\n";
    for (size_t i = 0; i < std::min(order.size(), holders); ++i) out += heap_group_words(v, v.groups[order[i]]) + "\n";
    if (order.size() > holders) out += "  and " + std::to_string(order.size() - holders) + " more\n";
    return out;
}

}  // namespace blit

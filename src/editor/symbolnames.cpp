#include "symbolnames.hpp"

#include <zlib.h>

#include <algorithm>
#include <charconv>

#include "compat.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

#if BLIT_HAS_EMBED
constexpr u8 kPacked[] = {
#embed "symbolnames/names.z"
};
#else
constexpr u8 kPacked[] = {0};  // (a compiler without #embed, as an older clangd: no names)
#endif

struct Table {
    std::string text;
    std::vector<Symbol> all;
};

// names.z read: symbolnames/generate.mjs says what its lines are.
Table unpack() {
    Table t;
    t.text.resize(2u << 20);
    for (;;) {
        uLongf size = static_cast<uLongf>(t.text.size());
        const int r = uncompress(reinterpret_cast<Bytef*>(t.text.data()), &size, kPacked, static_cast<uLong>(sizeof kPacked));
        if (r == Z_BUF_ERROR && t.text.size() < (64u << 20)) {
            t.text.resize(t.text.size() * 2);
            continue;
        }
        t.text.resize(r == Z_OK ? static_cast<size_t>(size) : 0);
        break;
    }
    t.text.shrink_to_fit();
    t.all.reserve(static_cast<size_t>(std::ranges::count(t.text, '\n')));
    u32 cp = 0;
    const char* p = t.text.data();
    const char* const end = p + t.text.size();
    while (p < end) {
        const char* const stop = std::find(p, end, '\n');
        u32 by = 0;
        p = std::from_chars(p, stop, by, 16).ptr;
        cp += by;
        if (p < stop) t.all.push_back({cp, *p == '=', *p == '+', std::string_view(p + 1, static_cast<size_t>(stop - p - 1))});
        p = stop == end ? end : stop + 1;
    }
    return t;
}

bool in_set(const Symbol& s, SymbolSet set) {
    switch (set) {
        case SymbolSet::kAll: return true;
        case SymbolSet::kUnicode: return !s.nerd;
        case SymbolSet::kMath: return s.math;
        case SymbolSet::kNerd: return s.nerd;
    }
    return true;
}

bool part(char c) { return c != ' ' && c != '-' && c != '_'; }

// How well a word typed is found in a name: 0 not at all, 1 inside a word,
// 2 at a word's start, 3 all of a word.
int found(std::string_view name, std::string_view w) {
    int best = 0;
    for (size_t at = name.find(w); at != std::string_view::npos && best < 3; at = name.find(w, at + 1)) {
        const bool start = at == 0 || !part(name[at - 1]), whole = start && (at + w.size() == name.size() || !part(name[at + w.size()]));
        best = std::max(best, whole ? 3 : start ? 2 : 1);
    }
    return best;
}

}  // namespace

const char* symbol_set_name(SymbolSet s) {
    static constexpr const char* kThem[] = {"all", "Unicode", "math", "Nerd Fonts"};
    return kThem[static_cast<size_t>(s)];
}

const std::vector<Symbol>& symbols_all() {
    static const Table kTable = unpack();
    return kTable.all;
}

const Symbol* symbol_of(u32 cp) {
    const std::vector<Symbol>& all = symbols_all();
    const auto it = std::ranges::lower_bound(all, cp, {}, &Symbol::cp);
    return it == all.end() || it->cp != cp ? nullptr : &*it;
}

std::vector<const Symbol*> symbols_find(std::string_view typed, SymbolSet set, size_t most) {
    const std::vector<Symbol>& all = symbols_all();
    std::string low;
    for (const char c : typed) low += c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    if (const size_t at = low.find("lamda"); at != std::string::npos) low.insert(at + 3, 1, 'b');  // (Unicode's own spelling; the names here have the usual one)
    std::vector<std::string_view> words;
    for (size_t i = 0; i < low.size();) {
        if (!part(low[i])) {
            ++i;
            continue;
        }
        const size_t from = i;
        while (i < low.size() && part(low[i])) ++i;
        words.push_back(std::string_view(low).substr(from, i - from));
    }
    std::vector<const Symbol*> out;
    if (words.empty()) {
        for (const Symbol& s : all) {
            if (out.size() == most) break;
            if (in_set(s, set) && (set != SymbolSet::kAll || s.cp >= 0xA1)) out.push_back(&s);  // (past what a keyboard has)
        }
        return out;
    }
    // A number, or the character itself: that one, whatever the set.
    if (words.size() == 1) {
        const std::string_view w = words[0];
        u32 cp = 0;
        if (w.starts_with("u+") || w.starts_with("0x")) {
            const auto r = std::from_chars(w.data() + 2, w.data() + w.size(), cp, 16);
            if (r.ec != std::errc{} || r.ptr != w.data() + w.size()) cp = 0;
        } else if (static_cast<u8>(w[0]) >= 0x80) {
            const Decoded d = decode_utf8(reinterpret_cast<const u8*>(w.data()), w.size());
            if (d.len == w.size()) cp = d.cp;
        }
        if (cp) {
            for (auto it = std::ranges::lower_bound(all, cp, {}, &Symbol::cp); it != all.end() && it->cp == cp && out.size() < most; ++it) out.push_back(&*it);
            return out;
        }
    }
    std::vector<std::pair<int, const Symbol*>> hits;
    for (const Symbol& s : all) {
        if (!in_set(s, set)) continue;
        int score = 0;
        bool every = true;
        for (const std::string_view w : words) {
            const int f = found(s.name, w);
            if (!(every = f > 0)) break;
            score += f == 3 ? 40 : f == 2 ? 34 : 12;
        }
        if (!every) continue;
        score -= 12 * static_cast<int>(std::ranges::count_if(s.name, [](char c) { return !part(c); }));  // (each word more says it is something else)
        score -= static_cast<int>(s.name.size() / 2);
        if (s.nerd && set == SymbolSet::kAll) score -= 18;                             // (Unicode's own before a font's)
        if (s.name.starts_with("combining ") && !low.contains("combin")) score -= 40;  // (nothing to see alone)
        hits.emplace_back(score, &s);
    }
    const size_t n = std::min(most, hits.size());
    std::ranges::partial_sort(hits, hits.begin() + static_cast<std::ptrdiff_t>(n), [](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
    for (size_t i = 0; i < n; ++i) out.push_back(hits[i].second);
    return out;
}

}  // namespace blit

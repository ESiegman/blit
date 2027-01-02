#include "bindiff.hpp"

#include <algorithm>
#include <map>
#include <memory>
#include <set>
#include <tuple>

#include "binmoved.hpp"

namespace blit {

namespace {

// Those of one name: how much they take, and which they are.
struct Kept {
    u64 size = 0;
    std::vector<u32> at;
};
using ByName = std::map<std::string, Kept, std::less<>>;

ByName sections_of(const BinFile& f) {
    ByName out;
    for (u32 i = 0; i < f.sections.size(); ++i) {
        Kept& k = out[bin_section_name(f, f.sections[i])];
        k.size += f.sections[i].size, k.at.push_back(i);
    }
    return out;
}

ByName symbols_of(const BinFile& f) {
    ByName out;
    for (u32 i = 0; i < f.symbols.size(); ++i) {
        const BinSymbol& s = f.symbols[i];
        if (s.needed || s.name.empty() || bin_made_up(f, s.name)) continue;
        Kept& k = out[symbol_key(s.name, s.bind == BinSymbol::kLocal ? std::string_view(f.places[s.source]) : std::string_view())];
        k.size += s.size, k.at.push_back(i);
    }
    // (An archive's, one in each of several members: in the members' order of names, the same in both.)
    for (auto& [name, k] : out)
        if (k.at.size() > 1) std::ranges::stable_sort(k.at, {}, [&](u32 i) { return std::tuple(std::string_view(f.places[f.symbols[i].from]), f.symbols[i].section); });
    return out;
}

BinTotal total_of(const ByName& all) {
    BinTotal t{all.size(), 0};
    for (const auto& [name, k] : all) t.bytes += k.size;
    return t;
}

// What differs between the two lists, by name; `same`: whether two of one name and size are.
template <class Same>
void differ(const ByName& before, const ByName& now, BinChange::Of of, std::stop_token stop, std::vector<BinChange>* out, Same&& same) {
    const auto put = [&](const std::string& name, const Kept* p, const Kept* q, BinChange::How how) {
        BinChange c;
        c.of = of, c.how = how, c.name = name;
        if (p) c.before = p->size, c.was_at = p->at.front();
        if (q) c.now = q->size, c.at = q->at.front();
        out->push_back(std::move(c));
    };
    u32 done = 0;
    for (auto p = before.begin(), q = now.begin(); p != before.end() || q != now.end();) {
        if (!(++done & 255) && stop.stop_requested()) return;
        if (q == now.end() || (p != before.end() && p->first < q->first)) {
            put(p->first, &p->second, nullptr, BinChange::kGone), ++p;
        } else if (p == before.end() || q->first < p->first) {
            put(q->first, nullptr, &q->second, BinChange::kNew), ++q;
        } else {
            const Kept &x = p->second, &y = q->second;
            if (x.size != y.size) put(p->first, &x, &y, BinChange::kSize);
            else if (x.at.size() != y.at.size() || !std::ranges::equal(x.at, y.at, same)) put(p->first, &x, &y, BinChange::kBytes);
            ++p, ++q;
        }
    }
}

}  // namespace

size_t BinDiff::count(BinChange::Of of) const {
    return static_cast<size_t>(std::ranges::count(changes, of, &BinChange::of));
}
size_t BinDiff::count(BinChange::Of of, BinChange::How how) const {
    return static_cast<size_t>(std::ranges::count_if(changes, [&](const BinChange& c) { return c.of == of && c.how == how; }));
}

BinDiff bin_diff(const BinFile& before, const BinFile& now, std::stop_token stop) {
    BinDiff d;
    {
        const ByName p = sections_of(before), q = sections_of(now);
        d.sections_before = total_of(p), d.sections_now = total_of(q);
        differ(p, q, BinChange::kSection, stop, &d.changes, [&](u32 i, u32 j) { return before.sections[i].bytes == now.sections[j].bytes; });
        for (BinChange& c : d.changes) c.loaded = c.at != ~0u ? now.sections[c.at].loaded : before.sections[c.was_at].loaded;
    }
    {
        const ByName p = symbols_of(before), q = symbols_of(now);
        d.symbols_before = total_of(p), d.symbols_now = total_of(q);
        const BinSame same(before, now);
        const size_t from = d.changes.size();
        differ(p, q, BinChange::kSymbol, stop, &d.changes, [&](u32 i, u32 j) { return before.symbols[i].size == now.symbols[j].size && same.symbol(i, j); });
        for (size_t i = from; i < d.changes.size(); ++i) {
            BinChange& c = d.changes[i];
            const BinFile& f = c.at != ~0u ? now : before;
            const u32 at = c.at != ~0u ? c.at : c.was_at;
            const BinSymbol& s = f.symbols[at];
            c.kind = s.kind;
            c.shown = symbol_key(f.name_of(at), s.bind == BinSymbol::kLocal ? std::string_view(f.places[s.source]) : std::string_view());
        }
    }
    std::set<std::string_view> p, q;
    for (const BinLibrary& l : before.needs) p.insert(l.name);
    for (const BinLibrary& l : now.needs) q.insert(l.name);
    for (const std::string_view l : q)
        if (!p.contains(l)) d.changes.push_back({.of = BinChange::kLibrary, .how = BinChange::kNew, .name = std::string(l), .shown = {}});
    for (const std::string_view l : p)
        if (!q.contains(l)) d.changes.push_back({.of = BinChange::kLibrary, .how = BinChange::kGone, .name = std::string(l), .shown = {}});
    return d;
}

std::shared_ptr<const BinFile> bin_program(std::string_view bytes) {
    const std::string_view head = bytes.substr(0, 4096);
    if (!elf_is({}, head) && !macho_is({}, head) && !ar_is({}, head)) return nullptr;
    BinInput in;
    in.name = "program";
    in.bytes = std::make_shared<const std::string>(bytes);
    std::string why;
    return bin_read(std::move(in), &why);
}

}  // namespace blit

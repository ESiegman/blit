#include "addrsrc.hpp"

#include <cxxabi.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <unordered_map>

#include "dwarf.hpp"
#include "rustname.hpp"

namespace blit {

using namespace dwarf;

namespace {

constexpr u32 kMaxHops = 8;  // abstract origins and specifications followed for a name, at most

struct Line {
    u64 addr = 0;
    u32 line = 0;
    u16 file = 0, col = 0;
};
struct Seq {
    u64 lo = 0, hi = 0;
    u32 first = 0, count = 0;
};
struct Func {
    u32 parent = ~0u;
    u32 depth = 0;
    u32 ranges_first = 0, ranges_count = 0;
    bool inlined = false;
    std::string_view name, linkage;
    u64 origin = kNone, spec = kNone;
    u32 call_file = 0, call_line = 0, call_col = 0;
};

// A unit's lines and functions, once read.
struct Tables {
    std::vector<std::string> files;  // by the number its line table gives (DWARF 5 from 0; before it, from 1, and 0 is the unit's own file)
    std::vector<Line> rows;
    std::vector<Seq> seqs;  // (by lo)
    std::vector<Func> funcs;
    std::vector<std::pair<u64, u64>> ranges;
};

struct Unit : Head {
    std::unique_ptr<Tables> tables;
};

}  // namespace

struct AddrSource::Impl : Reader {
    const Elf* elf = nullptr;
    mutable std::vector<Unit> units;  // (by offset; their tables read when first needed)
    // Each unit's code, by where it starts: a unit's DIE ranges (or, with
    // none, its line table's sequences); maxhi[i] the highest end of those
    // up to i, so that every range holding an address is found going back
    // from it.
    struct UnitRange {
        u64 lo = 0, hi = 0;
        u32 unit = 0;
    };
    std::vector<UnitRange> unit_ranges;
    std::vector<u64> maxhi;
    // The sections the program has in memory, as [lo, hi): an address in
    // none of them is no place in it (what a linker dropped is at 0).
    std::vector<std::pair<u64, u64>> loaded;
    mutable std::mutex mu;

    // Reading the units' headers and first entries (the constructor's).
    void read_units() {
        Cursor c{s.info, 0, little};
        Unit u;
        for (bool fine = false; next_unit(c, false, &u, &fine); u = Unit{}) {
            if (!fine || u.is_type()) continue;
            std::vector<std::pair<u64, u64>> code;
            const u32 index = static_cast<u32>(units.size());
            if (own_entry(u, &code)) {
                for (const auto& [lo, hi] : code) unit_ranges.push_back({lo, hi, index});
                if (code.empty() && u.stmt_list != kNone) {
                    // No ranges said: those of its line table's sequences.
                    Tables t;
                    rows_of(u, &t);
                    for (const Seq& q : t.seqs) unit_ranges.push_back({q.lo, q.hi, index});
                }
            }
            units.push_back(std::move(u));
        }
    }

    // A unit's line table: its files, and its rows in sequences.
    void rows_of(const Head& u, Tables* t) const {
        size_t first = 0;
        read_lines(u, &t->files, [&](const LineRow& r) {
            if (r.file <= 0xffff) t->rows.push_back({r.addr, r.line, static_cast<u16>(r.file), static_cast<u16>(std::min<u32>(r.col, 0xffff))});
            if (!(r.flags & LineRow::kEnd)) return;
            if (const size_t n = t->rows.size() - first; n) {
                std::stable_sort(t->rows.begin() + static_cast<std::ptrdiff_t>(first), t->rows.end(), [](const Line& a, const Line& b) { return a.addr < b.addr; });
                const u64 lo = t->rows[first].addr;
                if (r.addr > lo) t->seqs.push_back({lo, r.addr, static_cast<u32>(first), static_cast<u32>(n)});
                else t->rows.resize(first);  // (empty, or going backwards: no sequence)
            }
            first = t->rows.size();
        });
        t->rows.resize(first);  // (a sequence not ended: dropped)
        std::ranges::sort(t->seqs, {}, &Seq::lo);
    }

    // A unit's functions and the functions inlined into them, each with the
    // ranges of its code and its place in the tree.
    void read_funcs(const Unit& u, Tables* t) const {
        const AbbrevTable& ab = abbrev(u.abbrev_off);
        Cursor c{s.info.substr(0, u.end), u.die, little};
        std::vector<std::pair<u32, u32>> stack;  // (depth, function) of the functions the entries are in
        u32 depth = 0;
        std::vector<std::pair<u64, u64>> code;
        while (c.ok && c.at < u.end) {
            const u64 code_n = c.uleb();
            if (code_n == 0) {
                if (depth) --depth;
                continue;
            }
            const AbbrevTable::Entry* e = ab.find(code_n);
            if (!e) return;  // (damaged: nothing more can be read)
            const bool fn = e->tag == kTagSubprogram || e->tag == kTagInlined;
            Func f;
            Val low, high, ranges;
            for (u32 i = 0; i < e->count; ++i) {
                const AbbrevTable::Spec& sp = ab.specs[e->first + i];
                Val v;
                if (!value(c, sp.form, sp.implicit, u, &v)) return;
                if (!fn) continue;
                switch (sp.name) {
                case kAtName: f.name = string(u, v); break;
                case kAtLinkageName:
                case kAtMipsLinkageName: f.linkage = string(u, v); break;
                case kAtLowPc: low = v; break;
                case kAtHighPc: high = v; break;
                case kAtRanges: ranges = v; break;
                case kAtAbstractOrigin: if (v.kind == Val::kRef) f.origin = v.u; break;
                case kAtSpecification: if (v.kind == Val::kRef) f.spec = v.u; break;
                case kAtCallFile: f.call_file = static_cast<u32>(std::min<u64>(v.u, 0xffffffffu)); break;
                case kAtCallLine: f.call_line = static_cast<u32>(std::min<u64>(v.u, 0xffffffffu)); break;
                case kAtCallColumn: f.call_col = static_cast<u32>(std::min<u64>(v.u, 0xffffffffu)); break;
                default: break;
                }
            }
            while (!stack.empty() && stack.back().first >= depth) stack.pop_back();
            if (fn) {
                code.clear();
                pc_ranges(u, low, high, ranges, &code);
                if (!code.empty()) {
                    f.inlined = e->tag == kTagInlined;
                    f.depth = depth;
                    f.parent = stack.empty() ? ~0u : stack.back().second;
                    f.ranges_first = static_cast<u32>(t->ranges.size());
                    f.ranges_count = static_cast<u32>(code.size());
                    t->ranges.insert(t->ranges.end(), code.begin(), code.end());
                    stack.emplace_back(depth, static_cast<u32>(t->funcs.size()));
                    t->funcs.push_back(f);
                }
            }
            if (e->children) ++depth;
        }
    }

    Tables& tables(Unit& u) const {
        if (!u.tables) {
            auto t = std::make_unique<Tables>();
            rows_of(u, t.get());
            read_funcs(u, t.get());
            u.tables = std::move(t);
        }
        return *u.tables;
    }

    // The unit an offset into .debug_info is in.
    const Unit* unit_at(u64 off) const {
        auto it = std::ranges::upper_bound(units, off, {}, &Unit::offset);
        if (it == units.begin()) return nullptr;
        --it;
        return off >= it->die && off < it->end ? &*it : nullptr;
    }

    // A function's name: its linkage name (demangled) where it or what it
    // stands for (its abstract origin, its specification) has one, else
    // its name.
    std::string name_of(const Func& f, bool* linkage = nullptr) const {
        std::string_view link = f.linkage, name = f.name;
        u64 next = f.origin != kNone ? f.origin : f.spec;
        for (u32 hop = 0; hop < kMaxHops && link.empty() && next != kNone; ++hop) {
            const Unit* u = unit_at(next);
            if (!u) break;
            const AbbrevTable& ab = abbrev(u->abbrev_off);
            Cursor c{s.info.substr(0, u->end), next, little};
            const AbbrevTable::Entry* e = ab.find(c.uleb());
            if (!e) break;
            next = kNone;
            u64 spec = kNone;
            for (u32 i = 0; i < e->count; ++i) {
                const AbbrevTable::Spec& sp = ab.specs[e->first + i];
                Val v;
                if (!value(c, sp.form, sp.implicit, *u, &v)) break;
                if (sp.name == kAtName && name.empty()) name = string(*u, v);
                else if ((sp.name == kAtLinkageName || sp.name == kAtMipsLinkageName) && link.empty()) link = string(*u, v);
                else if (sp.name == kAtAbstractOrigin && v.kind == Val::kRef) next = v.u;
                else if (sp.name == kAtSpecification && v.kind == Val::kRef) spec = v.u;
            }
            if (next == kNone) next = spec;
        }
        if (linkage) *linkage = !link.empty();
        return !link.empty() ? demangled(link) : std::string(name);
    }

    // The row of a unit's line table that holds an address.
    const Line* row_at(const Tables& t, u64 addr) const {
        // (Sequences may overlap: code a linker dropped keeps its rows at 0.)
        auto it = std::ranges::upper_bound(t.seqs, addr, {}, &Seq::lo);
        while (it != t.seqs.begin()) {
            --it;
            if (addr < it->hi) {
                const Line* first = t.rows.data() + it->first;
                const Line* last = first + it->count;
                const Line* r = std::upper_bound(first, last, addr, [](u64 a, const Line& l) { return a < l.addr; });
                if (r != first) return r - 1;
            }
        }
        return nullptr;
    }

    // The innermost function whose code holds an address (the deepest in
    // the tree; of two as deep, the one with less code).
    const Func* func_at(const Tables& t, u64 addr) const {
        const Func* best = nullptr;
        u64 best_size = 0;
        for (const Func& f : t.funcs) {
            for (u32 i = 0; i < f.ranges_count; ++i) {
                const auto& [lo, hi] = t.ranges[f.ranges_first + i];
                if (addr < lo || addr >= hi) continue;
                if (!best || f.depth > best->depth || (f.depth == best->depth && hi - lo < best_size)) best = &f, best_size = hi - lo;
                break;
            }
        }
        return best;
    }
};

AddrSource::AddrSource(std::shared_ptr<const Elf> elf) : elf_(std::move(elf)), impl_(std::make_unique<Impl>()) {
    Impl& m = *impl_;
    m.elf = elf_.get();
    m.little = elf_->little();
    m.s.info = elf_->data(".debug_info");
    m.s.abbrev = elf_->data(".debug_abbrev");
    m.s.str = elf_->data(".debug_str");
    m.s.line = elf_->data(".debug_line");
    m.s.line_str = elf_->data(".debug_line_str");
    m.s.str_offsets = elf_->data(".debug_str_offsets");
    m.s.addr = elf_->data(".debug_addr");
    m.s.ranges = elf_->data(".debug_ranges");
    m.s.rnglists = elf_->data(".debug_rnglists");
    for (const ElfSection& sec : elf_->sections())
        if ((sec.flags & 2) && sec.size) m.loaded.emplace_back(sec.addr, sec.addr + sec.size);  // (SHF_ALLOC)
    std::ranges::sort(m.loaded);
    std::lock_guard lock(m.mu);
    m.read_units();
    std::ranges::sort(m.unit_ranges, {}, &Impl::UnitRange::lo);
    m.maxhi.reserve(m.unit_ranges.size());
    u64 hi = 0;
    for (const Impl::UnitRange& r : m.unit_ranges) m.maxhi.push_back(hi = std::max(hi, r.hi));
}

AddrSource::~AddrSource() = default;

bool AddrSource::has_debug() const { return !impl_->units.empty(); }
size_t AddrSource::units() const { return impl_->units.size(); }

void AddrSource::read_all() const {
    std::lock_guard lock(impl_->mu);
    for (Unit& u : impl_->units) impl_->tables(u);
}

std::vector<std::string> AddrSource::files() const {
    std::vector<std::string> out;
    {
        std::lock_guard lock(impl_->mu);
        for (Unit& u : impl_->units) {
            const std::vector<std::string>& of = impl_->tables(u).files;
            out.insert(out.end(), of.begin(), of.end());
        }
    }
    std::ranges::sort(out);
    out.erase(std::ranges::unique(out).begin(), out.end());
    return out;
}

std::vector<u64> AddrSource::line_code(std::string_view file, u32* line) const {
    std::vector<u64> all;
    u32 at = ~0u;
    {
        std::lock_guard lock(impl_->mu);
        for (Unit& u : impl_->units) {
            const Tables& t = impl_->tables(u);
            std::vector<bool> is(t.files.size());
            for (size_t i = 0; i < is.size(); ++i) {
                // ("/build/../src/app.c", "./app.c"; and either may be the end of the other.)
                const std::string f = std::filesystem::path(t.files[i]).lexically_normal().string();
                const auto end_of = [](std::string_view whole, std::string_view end) { return whole.ends_with(end) && whole.size() > end.size() && whole[whole.size() - end.size() - 1] == '/'; };
                is[i] = f == file || end_of(f, file) || (!f.empty() && end_of(file, f));
            }
            for (const Seq& q : t.seqs) {
                // (Code a linker dropped keeps its rows, at no place in memory.)
                if (std::ranges::none_of(impl_->loaded, [&](const std::pair<u64, u64>& r) { return q.lo >= r.first && q.lo < r.second; })) continue;
                for (u32 i = q.first; i < q.first + q.count; ++i) {
                    const Line& r = t.rows[i];
                    if (r.file >= is.size() || !is[r.file] || r.line < *line || r.line > at) continue;
                    if (r.line < at) at = r.line, all.clear();
                    all.push_back(r.addr);
                }
            }
        }
    }
    std::ranges::sort(all);
    std::vector<u64> out;
    const ElfSymbol* in = nullptr;
    for (const u64 a : all) {
        const ElfSymbol* f = elf_->function_at(a);
        if (out.empty() || !f || f != in) out.push_back(a);
        in = f;
    }
    if (!out.empty()) *line = at;
    return out;
}

std::vector<SourceFrame> AddrSource::lookup(u64 addr) const {
    const Impl& m = *impl_;
    if (elf_->machine() == 40) addr &= ~1ull;  // (Thumb's bit)
    std::vector<SourceFrame> out;
    const bool loaded = std::ranges::any_of(m.loaded, [&](const std::pair<u64, u64>& r) { return addr >= r.first && addr < r.second; });
    if (!loaded && !m.loaded.empty()) return out;
    std::lock_guard lock(m.mu);
    // The units whose code holds it, the latest starting first.
    auto it = std::ranges::upper_bound(m.unit_ranges, addr, {}, &Impl::UnitRange::lo);
    for (size_t i = static_cast<size_t>(it - m.unit_ranges.begin()); i-- > 0 && m.maxhi[i] > addr;) {
        const Impl::UnitRange& r = m.unit_ranges[i];
        if (addr >= r.hi) continue;
        Unit& u = m.units[r.unit];
        const Tables& t = m.tables(u);
        const Line* row = m.row_at(t, addr);
        const Func* f = m.func_at(t, addr);
        if (!row && !f) continue;
        auto file = [&](u32 n) { return n < t.files.size() ? t.files[n] : std::string(); };
        SourceFrame first;
        if (row) first.path = file(row->file), first.line = row->line, first.col = row->col;
        if (f) {
            // (A function of a language whose names are mangled (C++) that
            // the debug information gives no linkage name: the symbol
            // table's name, as binutils takes it, when a symbol starts where
            // its code does. Of an inlined one, that is the function it was
            // inlined into, binutils' way.)
            bool linkage = false;
            first.function = m.name_of(*f, &linkage);
            if (!linkage && u.mangled && f->ranges_count)
                if (const ElfSymbol* y = elf_->function_at(addr); y && y->value == t.ranges[f->ranges_first].first) first.function = demangled(y->name);
        } else if (const ElfSymbol* y = elf_->function_at(addr)) {
            first.function = demangled(y->name);
            if (first.path.empty()) first.path = y->file, first.unnamed_file = y->unnamed_file;
        }
        out.push_back(std::move(first));
        // Out through what it was inlined into: each at the line of the call.
        for (u32 hops = 0; f && f->inlined && f->parent < t.funcs.size() && hops < 256; ++hops) {
            out.back().inlined = true;
            const Func& p = t.funcs[f->parent];
            SourceFrame g;
            g.function = m.name_of(p);
            g.path = file(f->call_file);
            g.line = f->call_line;
            g.col = f->call_col;
            out.push_back(std::move(g));
            f = &p;
        }
        return out;
    }
    // No debug information there: the symbol table's function.
    if (const ElfSymbol* y = elf_->function_at(addr)) {
        SourceFrame f;
        f.function = demangled(y->name);
        f.path = y->file;
        f.unnamed_file = y->unnamed_file;
        out.push_back(std::move(f));
    }
    return out;
}

std::string demangled(std::string_view name) {
    if (name.starts_with("_R"))
        if (std::string rust = rust_demangled(name); !rust.empty()) return rust;
    if (!name.starts_with("_Z") || name.size() > 4096) return std::string(name);
    const std::string n(name);
    int status = 0;
    char* d = abi::__cxa_demangle(n.c_str(), nullptr, nullptr, &status);
    if (!d || status != 0) {
        std::free(d);
        return n;
    }
    std::string out(d);
    std::free(d);
    return out;
}

std::string frame_words(const SourceFrame& f, bool inlined_by) {
    std::string out = inlined_by ? " (inlined by) " : "";
    out += f.function.empty() ? "??" : f.function;
    out += " at ";
    out += f.path.empty() && !f.unnamed_file ? "??" : f.path;  // (a nameless file binutils writes as nothing)
    out += ':';
    out += f.line ? std::to_string(f.line) : f.path.empty() && f.function.empty() ? "0" : "?";
    return out;
}

}  // namespace blit

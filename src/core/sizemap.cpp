#include "sizemap.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <set>
#include <unordered_map>

#include "addrsrc.hpp"
#include "amount.hpp"
#include "elf.hpp"
#include "runfeed.hpp"
#include "squarify.hpp"
#include "strutil.hpp"

namespace blit {

std::string SizeTree::path(u32 n) const {
    std::string p;
    while (n != 0 && n < nodes.size()) {
        p = nodes[n].name + (p.empty() ? "" : "/" + p);
        n = nodes[n].parent;
    }
    return p;
}

u32 SizeTree::add(u32 parent, SizeNode n) {
    n.parent = parent;
    nodes.push_back(std::move(n));
    const u32 id = static_cast<u32>(nodes.size() - 1);
    nodes[parent].kids.push_back(id);
    return id;
}

namespace {

// How a Mach-O linker's map starts: the program, as the linker was told to write it.
constexpr std::string_view kMachoMap = "# Path: ";

bool hexnum(std::string_view s, u64* v, bool need_0x = true) {
    if (s.starts_with("0x") || s.starts_with("0X")) s.remove_prefix(2);
    else if (need_0x) return false;
    if (s.empty() || s.size() > 16) return false;
    u64 n = 0;
    for (const char c : s) {
        const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) return false;
        n = n << 4 | static_cast<u64>(d);
    }
    *v = n;
    return true;
}

// A file as the tree names it: its last part ("libc.a(printf.o)" for an
// archive's member), or the whole of it where two files' last parts are
// the same.
struct Names {
    std::map<std::string, std::set<std::string>> by_base;
    static std::string base(std::string_view f) {
        const size_t paren = f.find('(');
        const std::string_view outer = f.substr(0, paren);
        const size_t slash = outer.rfind('/');
        return std::string(slash == std::string_view::npos ? f : f.substr(slash + 1));
    }
    void see(std::string_view f) { by_base[base(f)].insert(std::string(f)); }
    std::string name(std::string_view f) const {
        const std::string b = base(f);
        const auto it = by_base.find(b);
        return it != by_base.end() && it->second.size() > 1 ? std::string(f) : b;
    }
};

bool debug_only(std::string_view name) {
    return name.starts_with(".debug") || name.starts_with(".zdebug") || name == ".comment" || name.starts_with(".ARM.attributes") || name.starts_with(".stab") ||
           name == ".riscv.attributes" || name == ".xtensa.info" || name.starts_with(".gnu.attributes") || name == ".symtab" || name == ".strtab" || name == ".shstrtab";
}

// Regions where the map gives none: one for each cluster of addresses
// (sections within 16 MB of the one before), named by where it starts.
void guess_regions(SizeTree* t, const std::vector<std::pair<u64, u64>>& spans) {
    std::vector<std::pair<u64, u64>> s = spans;
    std::ranges::sort(s);
    for (const auto& [a, n] : s) {
        if (!t->regions.empty() && a <= t->regions.back().origin + t->regions.back().length + (16u << 20)) {
            SizeRegion& r = t->regions.back();
            r.length = std::max(r.length, a + n - r.origin);
            continue;
        }
        char b[32];
        std::snprintf(b, sizeof b, "0x%08llx", static_cast<unsigned long long>(a));
        t->regions.push_back({b, a, n, 0});
    }
}

int region_of(const SizeTree& t, u64 addr) {
    for (size_t i = 0; i < t.regions.size(); ++i)
        if (addr >= t.regions[i].origin && addr - t.regions[i].origin < std::max<u64>(t.regions[i].length, 1)) return static_cast<int>(i);
    return -1;
}

// The output sections found, before they are put in regions.
struct OutSec {
    std::string name;
    u64 addr = 0, size = 0, lma = 0;
    bool has_lma = false;
    struct In {
        std::string name, file;
        u64 addr = 0, size = 0;
        bool fill = false;
        std::vector<std::pair<u64, std::string>> syms;
        bool symbol = false;  // (the map lists symbols, not input sections)
    };
    std::vector<In> ins;
};

// The regions, the output sections in them (and their load copies), and
// below each its objects, input sections and symbols.
void build(SizeTree* t, std::vector<OutSec>& outs, const std::vector<OutSec::In>& discarded, const std::map<std::string, std::string>& whys, const Elf* elf) {
    t->nodes.assign(1, SizeNode{});
    t->nodes[0].name = "all";
    Names names;
    for (const OutSec& o : outs)
        for (const OutSec::In& i : o.ins)
            if (!i.fill) names.see(i.file);
    for (const OutSec::In& i : discarded) names.see(i.file);
    // (The ELF's: which sections take no room where they are stored, and the symbols' sizes.)
    std::set<std::string> nobits;
    std::map<std::pair<u64, std::string>, u64> sym_size;
    if (elf) {
        for (const ElfSection& s : elf->sections())
            if (s.type == 8) nobits.insert(std::string(s.name));
        for (const ElfSymbol& s : elf->symbols()) sym_size[{s.value, std::string(s.name)}] = s.size;
    }
    std::erase_if(outs, [&](const OutSec& o) { return o.size == 0 || (debug_only(o.name) && o.addr == 0); });
    if (t->regions.empty()) {
        std::vector<std::pair<u64, u64>> spans;
        for (const OutSec& o : outs) {
            spans.push_back({o.addr, o.size});
            if (o.has_lma && o.lma != o.addr && !nobits.contains(o.name)) spans.push_back({o.lma, o.size});
        }
        guess_regions(t, spans);
    }
    std::vector<u32> region_node(t->regions.size(), 0);
    auto region = [&](u64 addr) -> u32 {
        int r = region_of(*t, addr);
        if (r < 0) {  // (in none the map names: one of its own)
            char b[32];
            std::snprintf(b, sizeof b, "0x%08llx", static_cast<unsigned long long>(addr));
            t->regions.push_back({b, addr, 0, 0});
            region_node.push_back(0);
            r = static_cast<int>(t->regions.size() - 1);
        }
        if (!region_node[static_cast<size_t>(r)]) {
            SizeNode n;
            n.name = t->regions[static_cast<size_t>(r)].name, n.kind = SizeNode::kRegion, n.addr = t->regions[static_cast<size_t>(r)].origin;
            region_node[static_cast<size_t>(r)] = t->add(0, std::move(n));
        }
        return region_node[static_cast<size_t>(r)];
    };
    for (const OutSec& o : outs) {
        const u32 rn = region(o.addr);
        SizeNode sn;
        sn.name = o.name, sn.kind = SizeNode::kSection, sn.addr = o.addr, sn.size = o.size;
        const u32 sec = t->add(rn, std::move(sn));
        // (Stored apart from where it runs, and not NOBITS: a load copy where it is stored. A NOLOAD .bss
        // says a load address too; without the ELF, .bss and .noinit by name are not stored.)
        const bool stored = !nobits.contains(o.name) && !(nobits.empty() && (o.name.starts_with(".bss") || o.name.starts_with(".noinit") || o.name.starts_with(".heap") || o.name.starts_with(".stack") || o.name.starts_with("._user_heap")));
        if (o.has_lma && o.lma != o.addr && stored && region_of(*t, o.lma) != region_of(*t, o.addr)) {
            SizeNode c;
            c.name = o.name + " (its load copy)", c.kind = SizeNode::kLoadCopy, c.addr = o.lma, c.size = o.size;
            t->add(region(o.lma), std::move(c));
        }
        std::map<std::string, u32> objects;
        u32 fill = 0;
        for (const OutSec::In& i : o.ins) {
            if (i.size == 0) continue;
            if (i.fill) {
                if (!fill) {
                    SizeNode f;
                    f.name = "*fill*", f.kind = SizeNode::kFill;
                    fill = t->add(sec, std::move(f));
                }
                t->nodes[fill].size += i.size;
                continue;
            }
            const std::string on = names.name(i.file);
            auto [it, fresh] = objects.try_emplace(on, 0);
            if (fresh) {
                SizeNode n;
                n.name = on, n.kind = SizeNode::kObject, n.addr = i.addr;
                if (const auto w = whys.find(i.file); w != whys.end()) {  // ("FILE (SYMBOL)": the file named as the tree names files)
                    const size_t sp = w->second.rfind(" (");
                    n.why = sp == std::string::npos ? w->second : names.name(w->second.substr(0, sp)) + w->second.substr(sp);
                }
                it->second = t->add(sec, std::move(n));
            }
            const u32 obj = it->second;
            t->nodes[obj].size += i.size;
            SizeNode in;
            in.name = i.name, in.kind = i.symbol ? SizeNode::kSymbol : SizeNode::kInput, in.addr = i.addr, in.size = i.size;
            const u32 inn = t->add(obj, std::move(in));
            // (Its symbols, where it has more than one: each to the next, or as the ELF sizes it.)
            if (i.syms.size() >= 2) {
                std::vector<std::pair<u64, std::string>> s;
                {
                    std::vector<std::pair<u64, std::string>> all = i.syms;
                    std::ranges::stable_sort(all, {}, &std::pair<u64, std::string>::first);
                    for (auto& e : all) {  // (names of one address, one symbol: "snprintf, sniprintf")
                        if (!s.empty() && s.back().first == e.first) s.back().second += ", " + e.second;
                        else s.push_back(std::move(e));
                    }
                }
                for (size_t k = 0; k < s.size(); ++k) {
                    u64 sz = (k + 1 < s.size() ? s[k + 1].first : i.addr + i.size) - s[k].first;
                    const std::string first = s[k].second.substr(0, s[k].second.find(", "));
                    if (const auto e = sym_size.find({s[k].first & ~u64{1}, first}); e != sym_size.end() && e->second) sz = std::min(e->second, sz ? sz : e->second);
                    if (sz == 0) continue;
                    SizeNode y;
                    y.name = s[k].second, y.kind = SizeNode::kSymbol, y.addr = s[k].first, y.size = sz;
                    t->add(inn, std::move(y));
                }
            }
        }
    }
    for (size_t r = 0; r < region_node.size(); ++r) {
        if (!region_node[r]) continue;
        u64 used = 0;
        for (const u32 k : t->nodes[region_node[r]].kids) used += t->nodes[k].size;
        t->nodes[region_node[r]].size = used;
        t->regions[r].used = used;
        t->nodes[0].size += used;
    }
    if (!discarded.empty()) {
        SizeNode d;
        d.name = "Discarded input sections", d.kind = SizeNode::kDiscarded;
        const u32 dn = t->add(0, std::move(d));
        std::map<std::string, u32> objects;
        for (const OutSec::In& i : discarded) {
            if (i.size == 0 || debug_only(i.name)) continue;
            const std::string on = names.name(i.file);
            auto [it, fresh] = objects.try_emplace(on, 0);
            if (fresh) {
                SizeNode n;
                n.name = on, n.kind = SizeNode::kObject;
                it->second = t->add(dn, std::move(n));
            }
            t->nodes[it->second].size += i.size;
            t->nodes[dn].size += i.size;
            SizeNode in;
            in.name = i.name, in.kind = i.symbol ? SizeNode::kSymbol : SizeNode::kInput, in.size = i.size;
            t->add(it->second, std::move(in));
        }
        if (t->nodes[dn].kids.empty()) {
            t->nodes[0].kids.pop_back();
            t->nodes.pop_back();
        }
    }
}

bool read_gnu(const std::vector<std::string_view>& ls, const Elf* elf, SizeTree* t, std::string* why) {
    enum Part { kNone, kArchive, kDiscard, kMemory, kMap } part = kNone;
    std::map<std::string, std::string> whys;
    std::vector<OutSec> outs;
    std::vector<OutSec::In> discarded;
    std::string member;
    std::string pending_out, pending_in;  // (a name alone on its line: its numbers on the next)
    bool saw_map = false;
    for (size_t li = 0; li < ls.size(); ++li) {
        const std::string_view l = ls[li];
        if (l.starts_with("Archive member included")) { part = kArchive; continue; }
        if (l.starts_with("Discarded input sections")) { part = kDiscard; continue; }
        if (l.starts_with("Memory Configuration")) { part = kMemory; continue; }
        if (l.starts_with("Linker script and memory map")) { part = kMap, saw_map = true; continue; }
        if (l.starts_with("Allocating common symbols") || l.starts_with("Cross Reference Table")) { part = kNone; continue; }
        if (part == kArchive) {
            if (l.empty()) continue;
            if (l[0] != ' ') {
                member = std::string(l);
                // (A short one has its reason beside it, from the 31st column on.)
                constexpr size_t kReason = 30;
                if (l.size() <= kReason || l[kReason - 1] != ' ' || l[kReason] == ' ') continue;
                const std::string_view head = str_trim(l.substr(0, kReason));
                if (head.ends_with(')')) whys[std::string(head)] = std::string(l.substr(kReason)), member.clear();
            } else if (!member.empty()) whys[member] = std::string(str_words(l).empty() ? std::string_view() : l.substr(l.find_first_not_of(' ')));
            continue;
        }
        const std::vector<std::string_view> w = str_words(l);
        if (part == kMemory) {
            u64 o = 0, n = 0;
            if (w.size() >= 3 && w[0] != "Name" && w[0] != "*default*" && hexnum(w[1], &o) && hexnum(w[2], &n)) t->regions.push_back({std::string(w[0]), o, n, 0});
            continue;
        }
        if (part == kDiscard) {
            if (l.starts_with(" ") && !l.starts_with("  ") && w.size() == 1) {
                pending_in = std::string(w[0]);
                continue;
            }
            u64 a = 0, n = 0;
            std::vector<std::string_view> v = w;
            std::string name;
            if (!pending_in.empty() && l.starts_with("  ") && v.size() >= 3) name = pending_in;
            else if (l.starts_with(" ") && !l.starts_with("  ") && v.size() >= 4) name = std::string(v[0]), v.erase(v.begin());
            pending_in.clear();
            if (!name.empty() && hexnum(v[0], &a) && hexnum(v[1], &n)) {
                std::string file(l.substr(l.find(v[2])));
                discarded.push_back({name, file, a, n, false, {}});
            }
            continue;
        }
        if (part != kMap || l.empty()) continue;
        // An output section: at the line's start, with its address and size (on this line or the next).
        if (l[0] != ' ') {
            if (w.empty() || w[0] == "LOAD" || w[0] == "OUTPUT" || w[0] == "START" || w[0] == "END" || w[0].starts_with("/DISCARD/") || l.find('=') != std::string_view::npos) {
                pending_out.clear();
                continue;
            }
            u64 a = 0, n = 0;
            if (w.size() >= 3 && hexnum(w[1], &a) && hexnum(w[2], &n)) {
                OutSec o;
                o.name = std::string(w[0]), o.addr = a, o.size = n;
                if (w.size() >= 6 && w[3] == "load" && w[4] == "address" && hexnum(w[5], &o.lma)) o.has_lma = true;
                outs.push_back(std::move(o));
                pending_out.clear();
            } else if (w.size() == 1) {
                pending_out = std::string(w[0]);
            }
            continue;
        }
        if (!pending_out.empty()) {  // (its numbers, the name on the line before)
            u64 a = 0, n = 0;
            if (w.size() >= 2 && hexnum(w[0], &a) && hexnum(w[1], &n)) {
                OutSec o;
                o.name = pending_out, o.addr = a, o.size = n;
                if (w.size() >= 5 && w[2] == "load" && w[3] == "address" && hexnum(w[4], &o.lma)) o.has_lma = true;
                outs.push_back(std::move(o));
            }
            pending_out.clear();
            continue;
        }
        if (outs.empty()) continue;
        OutSec& o = outs.back();
        // *fill*
        if (l.starts_with(" *fill*")) {
            u64 a = 0, n = 0;
            if (w.size() >= 3 && hexnum(w[1], &a) && hexnum(w[2], &n)) o.ins.push_back({"*fill*", "", a, n, true, {}});
            continue;
        }
        if (l.starts_with(" *")) continue;  // (the script's patterns: *(.text*))
        // An input section: one space in, its name, address, size and file (on this line or the next).
        if (l[1] != ' ') {
            u64 a = 0, n = 0;
            if (w.size() >= 4 && hexnum(w[1], &a) && hexnum(w[2], &n)) {
                o.ins.push_back({std::string(w[0]), std::string(l.substr(l.find(w[3], l.find(w[2]) + w[2].size()))), a, n, false, {}});
            } else if (w.size() == 1) {
                pending_in = std::string(w[0]);
            } else {
                pending_in.clear();
            }
            continue;
        }
        // Deeper: the input section's numbers (its name above), or a symbol in it, or an assignment.
        u64 a = 0, n = 0;
        if (!pending_in.empty()) {
            if (w.size() >= 3 && hexnum(w[0], &a) && hexnum(w[1], &n)) o.ins.push_back({pending_in, std::string(l.substr(l.find(w[2], l.find(w[1]) + w[1].size()))), a, n, false, {}});
            else if (w.size() == 2 && hexnum(w[0], &a) && hexnum(w[1], &n)) o.ins.push_back({pending_in, "", a, n, false, {}});
            pending_in.clear();
            continue;
        }
        if (w.size() == 2 && hexnum(w[0], &a) && !o.ins.empty() && !o.ins.back().fill && l.find('=') == std::string_view::npos && l.find('(') == std::string_view::npos)
            o.ins.back().syms.push_back({a, std::string(w[1])});
    }
    if (!saw_map) return *why = "no memory map in it (Linker script and memory map)", false;
    t->from = "GNU ld map";
    build(t, outs, discarded, whys, elf);
    return true;
}

bool read_lld(const std::vector<std::string_view>& ls, const Elf* elf, SizeTree* t, std::string* why) {
    std::vector<OutSec> outs;
    // (The columns: VMA LMA Size Align, then Out, In (8 further in), Symbol (8 more); where the header says.)
    const std::string_view head = ls[0];
    const size_t out_col = head.find("Out");
    if (out_col == std::string_view::npos) return *why = "not a map LLD writes", false;
    for (size_t li = 1; li < ls.size(); ++li) {
        const std::string_view l = ls[li];
        if (l.size() <= out_col) continue;
        const std::vector<std::string_view> w = str_words(l.substr(0, out_col));
        u64 vma = 0, lma = 0, size = 0;
        if (w.size() < 4 || !hexnum(w[0], &vma, false) || !hexnum(w[1], &lma, false) || !hexnum(w[2], &size, false)) continue;
        const std::string_view rest = l.substr(out_col);
        const size_t indent = rest.find_first_not_of(' ');
        if (indent == std::string_view::npos) continue;
        const std::string_view text = rest.substr(indent);
        if (indent == 0) {
            OutSec o;
            o.name = std::string(text), o.addr = vma, o.size = size, o.lma = lma, o.has_lma = lma != vma;
            outs.push_back(std::move(o));
        } else if (indent <= 8 && !outs.empty()) {
            if (text.find(" = ") != std::string_view::npos || text.starts_with("ASSERT") || text.starts_with("PROVIDE")) continue;
            const size_t c = text.rfind(":(");
            std::string file = c == std::string_view::npos ? std::string(text) : std::string(text.substr(0, c));
            std::string sec = c == std::string_view::npos ? std::string() : std::string(text.substr(c + 2, text.size() - c - 3));
            if (file == "<internal>") file = "(the linker's)";
            outs.back().ins.push_back({sec.empty() ? std::string(text) : sec, file, vma, size, false, {}});
        } else if (!outs.empty() && !outs.back().ins.empty()) {
            if (text == "$t" || text == "$d" || text == "$a" || text == "$x" || text.starts_with("$t.") || text.starts_with("$d.") || text.find(" = ") != std::string_view::npos) continue;
            outs.back().ins.back().syms.push_back({vma & ~u64{1}, std::string(text)});
        }
    }
    t->from = "LLD map";
    build(t, outs, {}, {}, elf);
    return true;
}

// Apple's ld (-map), and LLD for Mach-O: "# Object files:", numbered, then
// "# Sections:" and "# Symbols:", each symbol with its file's number, and
// after "# Dead Stripped Symbols:" those that were left out.
bool read_macho(const std::vector<std::string_view>& ls, SizeTree* t, std::string* why) {
    std::map<std::string, std::string, std::less<>> files;
    std::vector<OutSec> outs;
    std::vector<OutSec::In> discarded;
    enum { kNone, kFiles, kSections, kSymbols, kDead } part = kNone;
    size_t last = 0;  // (the section the symbol before is in: they are in order of address)
    for (const std::string_view l : ls) {
        if (l.starts_with("# ")) {
            if (l.starts_with("# Object files:")) part = kFiles;
            else if (l.starts_with("# Sections:")) part = kSections;
            else if (l.starts_with("# Symbols:")) part = kSymbols;
            else if (l.starts_with("# Dead Stripped Symbols:")) part = kDead;
            continue;
        }
        if (part == kSections) {
            const std::vector<std::string_view> w = str_words(l);
            OutSec o;
            if (w.size() < 4 || !hexnum(w[0], &o.addr) || !hexnum(w[1], &o.size) || !o.size) continue;
            o.name = w[3];
            // (A region for each segment, from its first section to its last.)
            auto r = std::ranges::find(t->regions, w[2], &SizeRegion::name);
            if (r == t->regions.end()) r = t->regions.insert(r, SizeRegion{std::string(w[2]), o.addr, 0, 0});
            if (o.addr >= r->origin) r->length = std::max(r->length, o.addr - r->origin + o.size);
            outs.push_back(std::move(o));
            continue;
        }
        // "[  2] help.o", or a symbol's address and size before that.
        const size_t open = l.find('['), close = l.find(']', open == std::string_view::npos ? l.size() : open);
        if (part == kNone || close == std::string_view::npos) continue;
        std::string number(l.substr(open + 1, close - open - 1));
        std::erase(number, ' ');
        const std::string_view name = close + 2 <= l.size() ? l.substr(close + 2) : std::string_view();
        if (part == kFiles) {
            // (An archive's member with its processor and its place there: "libhelp.a[arm64][2](help.o)".)
            const size_t member = name.rfind('('), extra = name.find('[');
            files[number] = member != std::string_view::npos && extra < member ? std::string(name.substr(0, extra)) + std::string(name.substr(member)) : std::string(name);
            continue;
        }
        const std::vector<std::string_view> w = str_words(l.substr(0, open));
        OutSec::In i;
        if (w.size() < 2 || !hexnum(w[1], &i.size) || !i.size) continue;
        i.name = demangled(name.substr(name.starts_with('_') ? 1 : 0));  // (the format's own, before a C name)
        i.symbol = true;
        const auto f = files.find(number);
        i.file = number == "0" || f == files.end() ? "(the linker's)" : f->second;
        if (part == kDead) {
            discarded.push_back(std::move(i));
            continue;
        }
        if (!hexnum(w[0], &i.addr)) continue;
        const auto in = [&](const OutSec& o) { return i.addr >= o.addr && i.addr - o.addr < o.size; };
        if (last >= outs.size() || !in(outs[last])) last = static_cast<size_t>(std::ranges::find_if(outs, in) - outs.begin());
        if (last < outs.size()) outs[last].ins.push_back(std::move(i));
    }
    if (outs.empty()) return *why = "no sections in it", false;
    t->from = "Mach-O linker map";
    build(t, outs, discarded, {}, nullptr);
    for (SizeRegion& r : t->regions) r.length = 0;  // (where a segment ends is not how much it may hold)
    return true;
}

}  // namespace

bool size_from_map(std::string_view map, const Elf* elf, SizeTree* out, std::string* why) {
    const std::vector<std::string_view> ls = str_lines(map);
    *out = {};
    if (ls.empty()) return *why = "it is empty", false;
    const std::vector<std::string_view> w = str_words(ls[0]);
    if (w.size() >= 4 && w[0] == "VMA" && w[1] == "LMA") return read_lld(ls, elf, out, why);
    if (map.find("Linker script and memory map") != std::string_view::npos || map.find("Memory Configuration") != std::string_view::npos) return read_gnu(ls, elf, out, why);
    if (ls[0].starts_with(kMachoMap)) return read_macho(ls, out, why);
    return *why = "not a linker map GNU ld, LLD or Apple's ld writes", false;
}

std::string_view size_map_program(std::string_view map) {
    if (map.starts_with(kMachoMap)) return map.substr(kMachoMap.size(), map.find_first_of("\r\n") - kMachoMap.size());
    constexpr std::string_view kOutput = "OUTPUT(";
    const size_t at = map.rfind(kOutput);
    if (at == std::string_view::npos) return {};
    map.remove_prefix(at + kOutput.size());
    return map.substr(0, map.find_first_of(" )"));
}

bool size_from_elf(const Elf& elf, SizeTree* t, std::string* why) {
    *t = {};
    std::vector<OutSec> outs;
    const auto& secs = elf.sections();
    std::vector<int> out_of(secs.size(), -1);
    for (size_t i = 0; i < secs.size(); ++i) {
        const ElfSection& s = secs[i];
        if (!(s.flags & 2) || s.size == 0) continue;  // (SHF_ALLOC)
        OutSec o;
        o.name = std::string(s.name), o.addr = s.addr, o.size = s.size;
        for (const ElfSegment& g : elf.segments())
            if (g.type == 1 && s.addr >= g.vaddr && s.addr < g.vaddr + std::max(g.memsz, u64{1}) && g.paddr != g.vaddr && s.type != 8) {
                o.lma = g.paddr + (s.addr - g.vaddr), o.has_lma = true;
                break;
            }
        // (No objects in an ELF: the section's symbols, as one "input" of the section's own name.)
        o.ins.push_back({o.name, "(symbols)", o.addr, o.size, false, {}});
        out_of[i] = static_cast<int>(outs.size());
        outs.push_back(std::move(o));
    }
    if (outs.empty()) return *why = "no sections that take room in memory", false;
    for (const ElfSymbol& s : elf.symbols())
        if (s.shndx < out_of.size() && out_of[s.shndx] >= 0 && s.size > 0 && (s.type == 1 || s.type == 2)) outs[static_cast<size_t>(out_of[s.shndx])].ins[0].syms.push_back({s.value, std::string(s.name)});
    build(t, outs, {}, {}, &elf);
    // (The one "(symbols)" object and its one input taken away: the symbols straight under their section.)
    for (u32 n = 1; n < t->nodes.size(); ++n) {
        SizeNode& sec = t->nodes[n];
        if (sec.kind != SizeNode::kSection || sec.kids.size() != 1 || t->nodes[sec.kids[0]].name != "(symbols)") continue;
        const SizeNode& obj = t->nodes[sec.kids[0]];
        std::vector<u32> syms = obj.kids.size() == 1 ? t->nodes[obj.kids[0]].kids : std::vector<u32>{};
        for (const u32 k : syms) t->nodes[k].parent = n;
        sec.kids = std::move(syms);
    }
    t->from = "ELF";
    return true;
}

void size_compare(SizeTree* now, const SizeTree& before) {
    std::unordered_map<std::string, u32> at;
    for (u32 i = 1; i < now->nodes.size(); ++i) at[now->path(i)] = i;
    for (u32 i = 0; i < now->nodes.size(); ++i) now->nodes[i].before = 0 == i ? static_cast<i64>(before.nodes.empty() ? 0 : before.nodes[0].size) : -1;
    // (Walk before's tree: each node found by its path, its size kept; one gone added at size 0 under its parent's.)
    std::function<void(u32, u32)> walk = [&](u32 b, u32 n) {
        for (const u32 k : before.nodes[b].kids) {
            const std::string p = before.path(k);
            u32 m = 0;
            if (const auto it = at.find(p); it != at.end()) {
                m = it->second;
            } else {
                SizeNode gone = before.nodes[k];
                gone.kids.clear();
                gone.size = 0;
                m = now->add(n, std::move(gone));
                at[p] = m;
            }
            now->nodes[m].before = static_cast<i64>(before.nodes[k].size);
            walk(k, m);
        }
    };
    if (!before.nodes.empty()) walk(0, 0);
    for (SizeNode& x : now->nodes)
        if (x.before < 0) x.before = 0;  // (new since: from nothing)
}

void size_sort(SizeTree* t, bool by_name, bool by_growth) {
    for (SizeNode& n : t->nodes) {
        auto growth = [&](u32 k) { return static_cast<i64>(t->nodes[k].size) - std::max<i64>(t->nodes[k].before, 0); };
        std::ranges::stable_sort(n.kids, [&](u32 a, u32 b) {
            const bool da = t->nodes[a].kind == SizeNode::kDiscarded, db = t->nodes[b].kind == SizeNode::kDiscarded;
            if (da != db) return db;  // (what the linker threw away: after the memory)
            if (by_name) return t->nodes[a].name < t->nodes[b].name;
            if (by_growth && growth(a) != growth(b)) return std::abs(growth(a)) > std::abs(growth(b));
            return t->nodes[a].size > t->nodes[b].size;
        });
    }
}

namespace {

// The squarified layout (squarify.hpp) of a node's children, and of
// theirs inside each, `depth` levels down.
void squarify_nodes(const SizeTree& t, const std::vector<u32>& items, float x, float y, float w, float h, int level, int depth, std::vector<SizeBox>* out) {
    std::vector<double> sizes;
    sizes.reserve(items.size());
    for (const u32 k : items) sizes.push_back(static_cast<double>(t.nodes[k].size));
    for (const SquareBox& s : squarify(sizes, x, y, w, h)) {
        SizeBox b;
        b.node = items[s.item], b.level = level;
        b.x = s.x, b.y = s.y, b.w = s.w, b.h = s.h;
        out->push_back(b);
        if (level < depth && !t.nodes[b.node].kids.empty()) {
            const float pad = 3, top = 16;  // (room for its name at its top)
            if (b.w > 2 * pad + 8 && b.h > top + pad + 8) squarify_nodes(t, t.nodes[b.node].kids, b.x + pad, b.y + top, b.w - 2 * pad, b.h - top - pad, level + 1, depth, out);
        }
    }
}

}  // namespace

std::vector<SizeBox> size_treemap(const SizeTree& t, u32 node, float w, float h, int depth) {
    std::vector<SizeBox> out;
    if (node >= t.nodes.size()) return out;
    std::vector<u32> kids = t.nodes[node].kids;  // (what the linker threw away takes no room: not in the memory's map)
    std::erase_if(kids, [&](u32 k) { return t.nodes[k].kind == SizeNode::kDiscarded; });
    squarify_nodes(t, kids, 0, 0, w, h, 1, depth, &out);
    return out;
}

std::vector<FeedMetric> size_metrics(const SizeTree& t) {
    std::vector<FeedMetric> m;
    for (const SizeRegion& r : t.regions)
        if (r.used) m.push_back({"size: " + r.name, static_cast<double>(r.used), "B"});
    if (m.empty() && !t.nodes.empty()) m.push_back({"size: total", static_cast<double>(t.nodes[0].size), "B"});
    return m;
}

}  // namespace blit

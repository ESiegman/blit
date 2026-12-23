// The binary inspector's Size tab (bininspect.hpp): where the bytes are, as
// a tree of memory region, output section, object or archive member, input
// section and symbol (sizemap.hpp reads a linker's map, or an ELF's
// sections and symbols; bin_sizes any other file's), and beside it the
// treemap of the node chosen. Against an earlier build's (appbinsize.cpp),
// each node has its growth, the biggest movers first.
#include <sys/stat.h>

#include <algorithm>
#include <cstdio>
#include <functional>
#include <set>

#include "bininspect.hpp"
#include "elf.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

bool bin_sizes(const BinFile& f, SizeTree* t, std::string* why) {
    if (f.elf && f.kind != "object") return size_from_elf(*f.elf, t, why);
    *t = {};
    t->from = f.format;
    t->nodes.emplace_back();
    // Its loaded sections, each one's symbols by address.
    std::vector<std::vector<const BinSymbol*>> in(f.sections.size());
    for (const BinSymbol& s : f.symbols)
        if (!s.needed && s.size && s.section < in.size()) in[s.section].push_back(&s);
    std::unordered_map<std::string, u32> groups;  // (an archive's members, a Mach-O's segments)
    u64 whole = 0;
    for (size_t i = 0; i < f.sections.size(); ++i) {
        const BinSection& s = f.sections[i];
        if (!s.loaded || !s.size) continue;
        whole += s.size;
        std::string group = s.part < f.parts.size() ? f.parts[s.part].name : std::string(), name = s.name;
        if (const size_t comma = name.find(','); group.empty() && comma != std::string::npos) group = name.substr(0, comma), name = name.substr(comma + 1);
        u32 under = 0;
        if (!group.empty()) {
            const auto [it, added] = groups.try_emplace(group, 0);
            if (added) {
                SizeNode g;
                g.name = group, g.kind = SizeNode::kRegion;
                it->second = t->add(0, std::move(g));
            }
            under = it->second;
            t->nodes[under].size += s.size;
        }
        SizeNode n;
        n.name = name, n.size = s.size, n.addr = s.addr, n.kind = SizeNode::kSection;
        const u32 section = t->add(under, std::move(n));
        std::unordered_map<u32, u32> objects;
        u64 end = s.addr, named = 0;
        for (const BinSymbol* y : in[i]) {
            if (y->addr < end && end != s.addr) continue;  // (another name of the bytes the last one had)
            const u64 room = s.addr + s.size > y->addr ? std::min(y->size, s.addr + s.size - y->addr) : 0;
            if (!room) continue;
            end = y->addr + room, named += room;
            u32 of = section;
            if (y->from && s.part >= f.parts.size()) {
                const auto [it, added] = objects.try_emplace(y->from, 0);
                if (added) {
                    SizeNode o;
                    o.name = f.places[y->from], o.kind = SizeNode::kObject;
                    it->second = t->add(section, std::move(o));
                }
                of = it->second;
                t->nodes[of].size += room;
            }
            SizeNode leaf;
            leaf.name = std::string(f.name_of(static_cast<size_t>(y - f.symbols.data())));
            leaf.size = room, leaf.addr = y->addr, leaf.kind = SizeNode::kSymbol;
            t->add(of, std::move(leaf));
        }
        if (named && named < s.size) {
            SizeNode rest;
            rest.name = "(no symbol)", rest.size = s.size - named, rest.kind = SizeNode::kFill;
            t->add(section, std::move(rest));
        }
    }
    t->nodes[0].size = whole;
    if (!whole) return *why = "no sections that take room in memory", false;
    return true;
}

std::string bin_map_beside(const std::string& program) {
    const std::string dir = parent_of(program), base(path_base(program));
    const std::string stem = base.substr(0, base.rfind('.'));
    for (const std::string& c : {dir + "/" + stem + ".map", program + ".map"})
        if (fs_kind(c) == 1) return c;
    std::string best;
    i64 when = -1;
    for (const FsEntry& e : fs_list(dir)) {
        if (e.dir || !e.name.ends_with(".map")) continue;
        struct stat st{};
        if (::stat((dir + "/" + e.name).c_str(), &st) == 0 && static_cast<i64>(st.st_mtime) > when) when = st.st_mtime, best = dir + "/" + e.name;
    }
    return best;
}

bool bin_map_of(const std::string& program, const BinFile& f, SizeTree* t, std::string* name, std::stop_token stop) {
    if (program.empty() || is_remote(program) || !f.elf || f.kind == "object") return false;
    const std::string map = bin_map_beside(program), base(path_base(program));
    std::string text, why;
    if (map.empty() || !fs_read_whole(map, &text, &why, u64{1} << 30, stop)) return false;
    const std::string_view of = path_base(map);
    const size_t dot = base.rfind('.');
    if (of != base + ".map" && of != base.substr(0, dot) + ".map") {
        const size_t at = text.rfind("OUTPUT(");
        if (at == std::string::npos || path_base(std::string_view(text).substr(at + 7, text.find_first_of(" )", at + 7) - at - 7)) != base) return false;
    }
    *name = of;
    return size_from_map(text, f.elf.get(), t, &why);
}

namespace {

std::string share(u64 part, u64 whole) {
    if (!whole) return {};
    char b[16];
    std::snprintf(b, sizeof b, "%.1f%%", 100.0 * static_cast<double>(part) / static_cast<double>(whole));
    return b;
}

class Size : public BinSizeTab {
public:
    using BinSizeTab::BinSizeTab;

    std::string keys() const override {
        return "Enter opens and shuts, or goes to the source \xC2\xB7 Backspace the treemap out \xC2\xB7 t the treemap " + std::string(map_ == 0 ? "over it all" : map_ == 1 ? "away" : "beside") + " \xC2\xB7 s sorts \xC2\xB7 / filters";
    }

    void carry(const BinTab& tab) override {
        const auto& was = static_cast<const Size&>(tab);
        by_name_ = was.by_name_, map_ = was.map_, filter_ = was.filter_;
    }

    const BinSizes* sizes() const override { return s_.tree ? &s_ : nullptr; }

    void expect() override { asked_ = true, failed_.clear(), s_ = {}; }

    void failed(const std::string& why) override {
        failed_ = why;
        if (v_.front() == "Size") v_.refresh(BinView::kHead);
    }

    void put(BinSizes s) override {
        take(std::move(s));
        if (v_.front() == "Size") v_.refresh(BinView::kHead);
    }

    void fill(BinPage& p) override {
        if (!s_.tree) {
            read();
            if (!s_.tree) return p.line_of(failed_.empty() ? "Reading where the bytes are\xE2\x80\xA6" : failed_, kBinMuted);
        }
        const SizeTree& t = *s_.tree;
        if (map_ != 2) p.tree = s_.tree, p.node = zoom_;
        p.tree_whole = map_ == 1;
        std::string head;
        for (const SizeRegion& r : t.regions) {
            if (!r.used) continue;
            head += (head.empty() ? "" : " \xC2\xB7 ") + r.name + " " + size_words(r.used);
            if (r.length && r.length < (u64{1} << 40)) head += " of " + size_words(r.length) + " (" + share(r.used, r.length) + ")";
        }
        if (head.empty()) head = size_words(t.nodes[0].size) + " in memory";
        p.line_of(head, kBinName);
        p.line_of("from " + (s_.from.empty() ? v_.name : s_.from) + " (" + t.from + ")" + (s_.compared.empty() ? "" : ", compared with " + s_.compared) + (filter_.empty() ? "" : " \xC2\xB7 \"" + filter_ + "\"") + (by_name_ ? " \xC2\xB7 by name" : ""), kBinMuted);
        // (Under a filter: the nodes whose name has it, and those above them, open.)
        std::vector<char> shown(t.nodes.size(), filter_.empty() ? 1 : 0);
        if (!filter_.empty())
            for (u32 i = 1; i < t.nodes.size(); ++i)
                if (bin_has(t.nodes[i].name, filter_))
                    for (u32 k = i; k != 0 && !shown[k]; k = t.nodes[k].parent) shown[k] = 1;
        const bool cmp = !s_.compared.empty();
        const auto walk = [&](const auto& self, u32 n, size_t depth) -> void {
            const SizeNode& of = t.nodes[n];
            for (const u32 k : of.kids) {
                if (!shown[k]) continue;
                const SizeNode& x = t.nodes[k];
                const bool open = filter_.empty() ? open_.contains(k) : std::ranges::any_of(x.kids, [&](u32 c) { return shown[c] != 0; });
                const u8 st = x.kind == SizeNode::kDiscarded || x.kind == SizeNode::kFill || x.kind == SizeNode::kLoadCopy ? kBinMuted : kBinPlain;
                p.add(std::string(depth * 2, ' ') + (x.kids.empty() ? "  " : open ? "\xE2\x96\xBE " : "\xE2\x96\xB8 ") + x.name, st);
                p.add("  " + size_words(x.size));
                if (const std::string s = share(x.size, of.size); !s.empty() && of.kind != SizeNode::kRoot) p.add("  " + s, kBinMuted);
                if (cmp)
                    if (const i64 g = static_cast<i64>(x.size) - std::max<i64>(x.before, 0); g != 0) p.add("  " + bin_change(g) + (x.before == 0 ? " (new)" : x.size == 0 ? " (gone)" : ""), kBinAccent);
                p.end(k);
                if (goto_ == k) p.line = p.lines() - 1, goto_ = 0;
                if (x.kind == SizeNode::kObject && !x.why.empty() && open) p.line_of(std::string(depth * 2 + 4, ' ') + "pulled in by " + x.why, kBinMuted, k);
                if (open) self(self, k, depth + 1);
            }
        };
        walk(walk, 0, 0);
    }

    bool key(const BinKey& k) override {
        if (!s_.tree || (k.shift && k.key != '/')) return false;
        const SizeTree& t = *s_.tree;
        switch (k.key) {
            case BinKey::kEnter: {
                if (k.ref >= t.nodes.size()) return true;
                const SizeNode& x = t.nodes[k.ref];
                if (!x.kids.empty()) {
                    if (!open_.erase(k.ref)) open_.insert(k.ref), zoom_ = k.ref;
                    else zoom_ = x.parent;
                    goto_ = k.ref;
                    return v_.refresh(), true;
                }
                // (A leaf: where the debug information says its code is from.)
                const BinSymbol* s = x.addr ? v_.file->symbol_at(x.addr) : nullptr;
                if (s) v_.to_source(static_cast<u32>(s - v_.file->symbols.data()));
                else v_.host.say(x.name + ": the file says nothing of where it is from");
                return true;
            }
            case BinKey::kBack:
                if (zoom_) zoom_ = t.nodes[zoom_].parent, v_.refresh();
                return true;
            case 't':
                map_ = (map_ + 1) % 3;
                return v_.refresh(), true;
            case 's': {
                by_name_ = !by_name_;
                auto sorted = std::make_shared<SizeTree>(t);  // (its own copy: a linker map's tree is the file's)
                size_sort(sorted.get(), by_name_, !s_.compared.empty());
                s_.tree = std::move(sorted);
                goto_ = k.ref == BinPage::kNoRef ? 0 : k.ref;
                return v_.refresh(), true;
            }
            case '/':
                v_.host.ask("Filter the sizes by name (nothing: all)", filter_, [this](const std::string& typed) { filter_ = typed, v_.refresh(BinView::kHead); });
                return true;
            default: return false;
        }
    }

    // A box of the treemap: into it, and its line shown (one with nothing
    // in it: its line alone).
    void node(u32 n) override {
        if (!s_.tree || n >= s_.tree->nodes.size()) return;
        const SizeTree& t = *s_.tree;
        if (!t.nodes[n].kids.empty()) zoom_ = n;
        for (u32 up = n; up; up = t.nodes[up].parent)
            if (!t.nodes[up].kids.empty()) open_.insert(up);
        filter_.clear();
        goto_ = n;
        v_.refresh();
    }

private:
    // Its own sizes, read when the tab is first shown: a linker map's, or
    // by the map beside the program, else by its sections and symbols.
    void read() {
        if (asked_) return;
        asked_ = true;
        if (v_.file->tree) {
            auto t = std::make_shared<SizeTree>(*v_.file->tree);
            return take({std::move(t), v_.name, {}});
        }
        v_.host.work([this, file = v_.file, path = v_.path](std::stop_token stop) -> std::function<void()> {
            auto t = std::make_shared<SizeTree>();
            std::string why, from;
            if (!bin_map_of(path, *file, t.get(), &from, stop)) {
                *t = {}, from.clear();
                if (!bin_sizes(*file, t.get(), &why)) t = nullptr;
            }
            if (t) size_sort(t.get(), false, false);
            return [this, t, from, why] {
                if (s_.tree) return;  // (given meanwhile)
                if (t) return put({t, from, {}});
                failed(why);
            };
        });
    }

    void take(BinSizes s) {
        s_ = std::move(s);
        asked_ = true, failed_.clear();
        open_ = {0}, zoom_ = 0;
        for (const u32 k : s_.tree->nodes[0].kids)  // (the regions open, their sections shown; what was thrown away shut)
            if (s_.tree->nodes[k].kind != SizeNode::kDiscarded) open_.insert(k);
    }

    BinSizes s_;
    bool asked_ = false;
    std::string failed_;
    std::set<u32> open_;
    u32 zoom_ = 0, goto_ = 0;  // (the node whose children the treemap shows; the one the cursor goes to)
    bool by_name_ = false;
    int map_ = 0;  // (the treemap: beside the tree, over it all, not shown)
    std::string filter_;
};

}  // namespace

std::unique_ptr<BinTab> bin_tab_size(BinView& v) { return std::make_unique<Size>(v); }

}  // namespace blit

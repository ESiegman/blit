// The binary inspector's Size tab (bininspect.hpp): where the bytes are, as
// a tree of memory region, output section, object or archive member, input
// section and symbol (sizemap.hpp reads a linker's map, or an ELF's
// sections and symbols; bin_sizes any other file's), and beside it the
// treemap of the node chosen. Then every byte of the file added up in other
// ways: by section, source file, symbol or template (binbreak.hpp). Against
// another build's (one chosen here, or a board's earlier one that
// appbinsize.cpp reads), each node has its growth, the biggest movers first.
#include <sys/stat.h>

#include <algorithm>
#include <cstdio>
#include <functional>
#include <set>
#include <utility>

#include "amount.hpp"
#include "binbreak.hpp"
#include "bindiff.hpp"
#include "bininspect.hpp"
#include "debuginfo.hpp"
#include "elf.hpp"
#include "fsio.hpp"
#include "fuzzy.hpp"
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
    i64 when = 0;
    for (const FsEntry& e : fs_list(dir)) {
        if (e.dir || !e.name.ends_with(".map")) continue;
        const std::string map = dir + "/" + e.name;
        if (const i64 made = file_stamp(map); made > when) when = made, best = map;
    }
    return best;
}

// Whether a linker made it, so that a map can be of it: not an object, a
// library of them, or bytes alone.
static bool linked(const BinFile& f) { return f.kind != "object" && !f.ranges && f.parts.empty() && !f.sections.empty(); }

std::string bin_own_map(const std::string& program, std::string* text, std::stop_token stop) {
    if (program.empty() || is_remote(program)) return {};
    const std::string map = bin_map_beside(program), base(path_base(program));
    if (map.empty()) return {};
    const std::string_view of = path_base(map);
    const bool named = of == base + ".map" || of == base.substr(0, base.rfind('.')) + ".map";
    if (named && !text) return map;
    std::string held, why;
    std::string* const to = text ? text : &held;
    if (!fs_read_whole(map, to, &why, u64{1} << 30, stop)) return {};
    return named || path_base(size_map_program(*to)) == base ? map : std::string();
}

bool bin_map_of(const std::string& program, const BinFile& f, SizeTree* t, std::string* name, std::stop_token stop) {
    if (!linked(f)) return false;
    std::string text, why;
    const std::string map = bin_own_map(program, &text, stop);
    if (map.empty()) return false;
    *name = path_base(map);
    return size_from_map(text, f.elf.get(), t, &why);
}

namespace {

std::string share(u64 part, u64 whole) {
    if (!whole) return {};
    char b[16];
    std::snprintf(b, sizeof b, "%.1f%%", 100.0 * static_cast<double>(part) / static_cast<double>(whole));
    return b;
}

constexpr size_t kMost = 20'000;  // (rows under one node)

// Another build, to set a file's sizes against: its file, or the linker's
// map alone that was kept of it.
struct Other {
    std::string path, map, name;
    std::shared_ptr<const BinFile> file;
    bool none() const { return path.empty() && map.empty(); }
};

// A file's bytes, each given to what it is, once for all the ways to add
// them up. (On a worker.)
std::shared_ptr<const BinSpans> spans_of(const std::string& path, const BinFile& f, const DebugInfo* info, std::stop_token stop) {
    std::vector<std::string> objects;
    SizeTree map;
    std::string name;
    if (bin_map_of(path, f, &map, &name, stop)) objects = bin_map_objects(f, map);
    return std::make_shared<const BinSpans>(bin_spans(f, info, objects));
}

class Size : public BinSizeTab {
public:
    using BinSizeTab::BinSizeTab;

    std::string keys() const override {
        std::string k = "Enter opens and shuts, or goes to the source \xC2\xB7 ";
        if (ways()) k += "b by " + std::string(kBy[next()]) + " \xC2\xB7 ";
        if (compares()) k += other_.none() ? "c against another build \xC2\xB7 " : "c by itself \xC2\xB7 ";
        return k + "t the treemap " + (map_ == 0 ? "over it all" : map_ == 1 ? "away" : "beside") + " \xC2\xB7 Backspace it out \xC2\xB7 s sorts \xC2\xB7 / filters \xC2\xB7 T as a table";
    }

    void carry(const BinTab& tab) override {
        const auto& was = static_cast<const Size&>(tab);
        by_name_ = was.by_name_, map_ = was.map_, filter_ = was.filter_, by_ = was.by_;
        if (by_ != 0 && !bin_breaks(*v_.file)) by_ = 0;
        other_.path = was.other_.path, other_.map = was.other_.map, other_.name = was.other_.name;  // (read again: it may be another by now)
    }

    const BinSizes* sizes() const override { return s_.tree ? &s_ : nullptr; }

    void expect() override { ways_[0] = {}, ways_[0].asked = true, by_ = 0, other_ = {}, s_ = {}; }

    // Every way read again, against another build (none: by itself).
    void against(const EarlierBuild& b) override {
        other_ = {b.path, b.path.empty() ? b.map : std::string(), b.name, nullptr};
        other_spans_ = nullptr;
        for (Way& w : ways_) w = {};
        s_ = {};
        if (!other_.map.empty()) by_ = 0;
        if (v_.front() == "Size") v_.refresh(BinView::kHead);
    }

    void failed(const std::string& why) override {
        ways_[0].failed = why;
        if (v_.front() == "Size") v_.refresh(BinView::kHead);
    }

    void put(BinSizes s) override {
        by_ = 0;
        take(std::move(s));
        if (v_.front() == "Size") v_.refresh(BinView::kHead);
    }

    void fill(BinPage& p) override {
        // (A program of debug information alone has nothing in memory.)
        if (by_ == 0 && !ways_[0].asked && !v_.file->tree && !v_.file->loaded()) by_ = 1;
        Way& w = ways_[by_];
        if (!w.tree) {
            read();
            if (!w.tree) return p.line_of(w.failed.empty() ? "Reading where the bytes are\xE2\x80\xA6" : w.failed, kBinMuted);
        }
        const SizeTree& t = *w.tree;
        if (map_ != 2) p.tree = w.tree, p.node = w.zoom;
        p.tree_whole = map_ == 1;
        if (w.memory) p.tree_from = other_.none() ? 55 : 68;  // (the numbers, and enough of the names after them)
        const std::string against = by_ == 0 ? s_.compared : other_.none() ? std::string() : other_.name;
        const bool cmp = !against.empty();
        std::string head;
        for (const SizeRegion& r : t.regions) {
            if (!r.used) continue;
            head += (head.empty() ? "" : " \xC2\xB7 ") + r.name + " " + size_text(r.used);
            if (r.length && r.length < (u64{1} << 40)) head += " of " + size_text(r.length) + " (" + share(r.used, r.length) + ")";
        }
        const auto all = [&](const SizeTree& of) { return size_text(of.nodes[0].size) + (cmp ? " (" + change(of, 0) + ")" : "") + " in "; };
        if (w.memory) head = all(t) + "the file \xC2\xB7 " + all(*w.memory) + "memory";
        else if (head.empty()) head = all(t) + "memory";
        p.line_of(head, kBinName);
        p.line_of((w.memory ? "by " + std::string(kBy[by_]) : "from " + (s_.from.empty() ? v_.name : s_.from) + " (" + t.from + ")") + (cmp ? ", compared with " + against : "") + (filter_.empty() ? "" : " \xC2\xB7 \"" + filter_ + "\"") + (by_name_ ? " \xC2\xB7 by name" : ""), kBinMuted);
        if (w.memory) p.line_of(bin_right("File", 10) + bin_right("", 7) + bin_right("Memory", 10) + (cmp ? bin_right("Change", 13) : ""), kBinName);
        // (Under a filter: the nodes whose name has it, and those above them, open.)
        const RowFilter filter = row_filter(filter_);
        std::vector<char> shown = matches(t, filter);
        if (!filter.empty())
            for (u32 i = 1; i < t.nodes.size(); ++i)
                if (shown[i] == 2)
                    for (u32 k = t.nodes[i].parent; k != 0 && !shown[k]; k = t.nodes[k].parent) shown[k] = 1;
        const auto walk = [&](const auto& self, u32 n, size_t depth) -> void {
            const SizeNode& of = t.nodes[n];
            size_t rows = 0, left = 0;
            u64 left_size = 0;
            for (const u32 k : of.kids) {
                if (!shown[k]) continue;
                const SizeNode& x = t.nodes[k];
                if (++rows > kMost) {
                    ++left, left_size += x.size;
                    continue;
                }
                const bool open = filter.words.empty() ? w.open.contains(k) : std::ranges::any_of(x.kids, [&](u32 c) { return shown[c] != 0; });
                const u8 st = x.kind == SizeNode::kDiscarded || x.kind == SizeNode::kFill || x.kind == SizeNode::kLoadCopy ? kBinMuted : kBinPlain;
                const std::string name = std::string(depth * 2, ' ') + (x.kids.empty() ? "  " : open ? "\xE2\x96\xBE " : "\xE2\x96\xB8 ") + x.name;
                const i64 grown = cmp ? growth(t, k) : 0;
                if (w.memory) {
                    // (Its numbers first, in columns: how deep a name is does not move them.)
                    const u64 memory = w.memory->nodes[k].size;
                    p.add(bin_right(x.size ? size_text(x.size) : "", 10));
                    p.add(bin_right(x.size ? share(x.size, t.nodes[0].size) : "", 7), kBinMuted);
                    p.add(bin_right(memory ? size_text(memory) : "", 10), kBinMuted);
                    const i64 by = grown ? grown : cmp ? growth(*w.memory, k) : 0;
                    if (cmp) p.add(bin_right(by ? bin_change(by) : w.is_edited(k) ? "other bytes" : "", 13), kBinAccent);
                    p.add("  " + name, st);
                    if (cmp && by) p.add(news(x, w.memory->nodes[k]), kBinAccent);
                } else {
                    p.add(name, st);
                    p.add("  " + size_text(x.size));
                    if (const std::string s = share(x.size, of.size); !s.empty() && of.kind != SizeNode::kRoot) p.add("  " + s, kBinMuted);
                    if (grown) p.add("  " + bin_change(grown) + news(x, x), kBinAccent);
                }
                p.end(k);
                if (goto_ == k) p.line = p.lines() - 1, goto_ = 0;
                if (x.kind == SizeNode::kObject && !x.why.empty() && open) p.line_of(std::string(depth * 2 + 4, ' ') + "pulled in by " + x.why, kBinMuted, k);
                if (open) self(self, k, depth + 1);
            }
            if (left) p.line_of(std::string(depth * 2 + 2, ' ') + std::to_string(left) + " more, " + size_text(left_size) + " in all: / finds them", kBinMuted);
        };
        walk(walk, 0, 0);
    }

    bool key(const BinKey& k) override {
        if (k.key == 'b' && !k.shift && ways()) {
            by_ = next();
            return v_.refresh(BinView::kHead), true;
        }
        if (k.key == 'c' && !k.shift && compares()) {
            if (!other_.none()) return against({}), true;
            return v_.host.earlier("Size", "Compare the sizes of " + v_.name + " with"), true;
        }
        Way& w = ways_[by_];
        if (!w.tree) return false;
        if (k.key == 't' && k.shift) return as_table(w), true;
        if (k.shift && k.key != '/') return false;
        const SizeTree& t = *w.tree;
        switch (k.key) {
            case BinKey::kEnter: {
                if (k.ref >= t.nodes.size()) return true;
                const SizeNode& x = t.nodes[k.ref];
                if (!x.kids.empty()) {
                    if (!w.open.erase(k.ref)) w.open.insert(k.ref), w.zoom = k.ref;
                    else w.zoom = x.parent;
                    goto_ = k.ref;
                    return v_.refresh(), true;
                }
                // (A leaf: where the debug information says its code is from.)
                const BinSymbol* s = k.ref < w.symbol.size() && w.symbol[k.ref] != ~0u ? &v_.file->symbols[w.symbol[k.ref]] : x.addr && !w.memory ? v_.file->symbol_at(x.addr) : nullptr;
                if (s) v_.to_source(static_cast<u32>(s - v_.file->symbols.data()));
                else v_.host.say(x.name + ": the file says nothing of where it is from");
                return true;
            }
            case BinKey::kBack:
                if (w.zoom) w.zoom = t.nodes[w.zoom].parent, v_.refresh();
                return true;
            case 't':
                map_ = (map_ + 1) % 3;
                return v_.refresh(), true;
            case 's': {
                by_name_ = !by_name_;
                for (Way& each : ways_)
                    if (each.tree) sort(each, &each != ways_);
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
        Way& w = ways_[by_];
        if (!w.tree || n >= w.tree->nodes.size()) return;
        const SizeTree& t = *w.tree;
        if (!t.nodes[n].kids.empty()) w.zoom = n;
        for (u32 up = n; up; up = t.nodes[up].parent)
            if (!t.nodes[up].kids.empty()) w.open.insert(up);
        filter_.clear();
        goto_ = n;
        v_.refresh();
    }

private:
    static constexpr size_t kWays = 5;  // (BinBy's)
    static constexpr const char* kBy[] = {"memory region", "section", "source file", "symbol", "template"};

    // One way to add the bytes up, once read.
    struct Way {
        std::shared_ptr<const SizeTree> tree, memory;  // (memory: null for the regions', which is that)
        std::vector<u32> symbol;                       // (by node; those of another build have none)
        std::set<u32> edited;                          // the symbols of the other build's size, with other bytes (bindiff.hpp)
        // Whether a node is one of those.
        bool is_edited(u32 node) const { return node < symbol.size() && edited.contains(symbol[node]); }
        std::string failed;
        bool asked = false;
        std::set<u32> open;
        u32 zoom = 0;  // (the node whose children the treemap shows)
    };

    bool ways() const { return bin_breaks(*v_.file) && other_.map.empty(); }  // (against a map alone there are only the regions)
    size_t next() const {
        const size_t n = (by_ + 1) % kWays;
        return n || v_.file->loaded() ? n : 1;
    }
    bool compares() const { return !v_.file->tree && !v_.file->sections.empty(); }

    // Which nodes the filter takes (2, else 0; all are 1 with none): what a
    // "!word" leaves out goes with all that is in it.
    static std::vector<char> matches(const SizeTree& t, const RowFilter& f) {
        std::vector<char> out(t.nodes.size(), f.empty() ? 1 : 0);
        if (f.empty()) return out;
        const auto walk = [&](const auto& self, u32 n) -> void {
            for (const u32 k : t.nodes[n].kids) {
                if (!f.lets({t.nodes[k].name})) continue;
                if (f.has_words({t.nodes[k].name})) out[k] = 2;
                self(self, k);
            }
        };
        walk(walk, 0);
        return out;
    }

    static i64 growth(const SizeTree& t, u32 k) { return static_cast<i64>(t.nodes[k].size) - std::max<i64>(t.nodes[k].before, 0); }
    static std::string change(const SizeTree& t, u32 k) { return bin_change(growth(t, k)); }
    static const char* news(const SizeNode& file, const SizeNode& memory) { return file.before <= 0 && memory.before <= 0 ? " (new)" : !file.size && !memory.size ? " (gone)" : ""; }

    void sort(Way& w, bool own) const {
        auto sorted = std::make_shared<SizeTree>(*w.tree);  // (its own copy: a linker map's tree is the file's, the page has the last)
        size_sort(sorted.get(), by_name_, own ? !other_.none() : !s_.compared.empty());
        // (Those edited at one size come before those that are the same.)
        if (own && !by_name_ && !w.edited.empty())
            for (SizeNode& n : sorted->nodes)
                std::ranges::stable_sort(n.kids, {}, [&](u32 k) { return growth(*sorted, k) ? 0 : w.is_edited(k) ? 1 : 2; });
        w.tree = std::move(sorted);
    }

    // The way in front, read when it is first shown. The regions: a linker
    // map's own, or by the map beside the program, else by its sections and
    // symbols.
    void read() {
        Way& w = ways_[by_];
        if (w.asked) return;
        w.asked = true;
        if (by_ == 0 && v_.file->tree) return take({std::make_shared<SizeTree>(*v_.file->tree), v_.name, {}});
        filling_ = true;
        // (Who added each byte is asked of the debug information.)
        if (by_ == 0) start(nullptr);
        else v_.with_info([this, by = by_] { start(v_.info(), by); });
        filling_ = false;
    }

    void start(std::shared_ptr<const DebugInfo> info, size_t by = 0) {
        v_.host.work([this, by, info = std::move(info), file = v_.file, path = v_.path, spans = spans_, other = other_, other_spans = other_spans_](std::stop_token stop) mutable -> std::function<void()> {
            std::string why, from;
            auto done = std::make_shared<Way>();
            done->asked = true;
            if (!other.path.empty() && !other.file) {
                std::string bytes;
                if (fs_read_whole(other.path, &bytes, &why, Elf::kMaxFile, stop)) {
                    BinInput in;
                    in.path = other.path, in.bytes = std::make_shared<const std::string>(std::move(bytes));
                    other.file = bin_read(std::move(in), &why);
                }
                if (other.file && by && !bin_breaks(*other.file)) why = "its bytes are not laid out as a program's", other.file = nullptr;
                if (!other.file) why = other.name + ": " + why;
            }
            if (why.empty() && by == 0) regions(*file, path, other, done.get(), &from, &why, stop);
            if (why.empty() && by != 0) {
                if (!spans) spans = spans_of(path, *file, info.get(), stop);
                BinTotals t = bin_totals(*file, *spans, static_cast<BinBy>(by));
                if (other.file) {
                    std::string apart, no;
                    if (!other_spans) other_spans = spans_of(other.path, *other.file, bin_debug_info(other.path, other.file, &apart, &no, stop).get(), stop);
                    const BinTotals was = bin_totals(*other.file, *other_spans, static_cast<BinBy>(by));
                    size_compare(t.file.get(), *was.file), size_compare(t.memory.get(), *was.memory);
                    for (const BinChange& c : bin_diff(*other.file, *file, stop).changes)
                        if (c.of == BinChange::kSymbol && c.how == BinChange::kBytes) done->edited.insert(c.at);
                }
                done->tree = t.file, done->memory = t.memory, done->symbol = std::move(t.symbol);
            }
            return [this, by, done, from, why, spans, other, other_spans] {
                if (other.path != other_.path || other.map != other_.map) return;  // (another was chosen meanwhile)
                Way& to = ways_[by];
                if (to.tree) return;  // (given meanwhile)
                spans_ = spans, other_.file = other.file, other_spans_ = other_spans;
                if (!why.empty()) {
                    to.failed = why;
                } else if (by == 0) {
                    take({std::make_shared<SizeTree>(*done->tree), from, other.none() ? std::string() : other.name});
                    sort(to, false);
                } else {
                    to = std::move(*done);
                    sort(to, true);
                }
                if (!filling_ && v_.front() == "Size" && by_ == by) v_.refresh(BinView::kHead);
            };
        });
    }

    // Both by their linkers' maps, or neither: the same names on both sides.
    static void regions(const BinFile& f, const std::string& path, const Other& other, Way* done, std::string* from, std::string* why, std::stop_token stop) {
        auto t = std::make_shared<SizeTree>();
        SizeTree was;
        std::string unused;
        bool mapped = bin_map_of(path, f, t.get(), from, stop);
        if (!other.map.empty()) {
            std::string text;
            if (!mapped) return void(*why = std::string(path_base(path)) + " has no linker's map to set beside the one kept of that build");
            if (!fs_read_whole(other.map, &text, why, u64{1} << 30, stop) || !size_from_map(text, f.elf.get(), &was, why)) return void(*why = other.name + ": " + *why);
            size_compare(t.get(), was);
            return void(done->tree = std::move(t));
        }
        if (mapped && other.file) mapped = bin_map_of(other.path, *other.file, &was, &unused, stop);
        if (!mapped) {
            *t = {}, was = {}, from->clear();
            if (!bin_sizes(f, t.get(), why)) return;
            if (other.file && !bin_sizes(*other.file, &was, why)) return void(*why = other.name + ": " + *why);
        }
        if (other.file) size_compare(t.get(), was);
        done->tree = std::move(t);
    }

    // The regions' tree, which the window's commands give too.
    void take(BinSizes s) {
        s_ = std::move(s);
        Way& w = ways_[0];
        w = {};
        w.asked = true, w.tree = s_.tree, w.open = {0};
        for (const u32 k : s_.tree->nodes[0].kids)  // (the regions open, their sections shown; what was thrown away shut)
            if (s_.tree->nodes[k].kind != SizeNode::kDiscarded) w.open.insert(k);
    }

    void as_table(const Way& w) {
        const SizeTree& t = *w.tree;
        static constexpr const char* kKinds[] = {"all", "region", "section", "object", "part", "symbol", "rest", "discarded", "load copy"};
        const bool cmp = by_ == 0 ? !s_.compared.empty() : !other_.none();
        std::string out = std::string("Name\tIn\tKind\t") + (w.memory ? "File\tMemory" : "Size") + (cmp ? "\tBefore\tChange" : "") + "\n";
        const std::vector<char> shown = matches(t, row_filter(filter_));
        const auto walk = [&](const auto& self, u32 n) -> void {
            for (const u32 k : t.nodes[n].kids) {
                const SizeNode& x = t.nodes[k];
                if (shown[k]) {
                    out += bin_cell(x.name) + "\t" + bin_cell(n ? t.path(n) : std::string()) + "\t" + (w.memory && x.kind == SizeNode::kObject ? by_ == static_cast<size_t>(BinBy::kTemplate) ? "template" : "source" : kKinds[x.kind]) + "\t" + std::to_string(x.size);
                    if (w.memory) out += "\t" + std::to_string(w.memory->nodes[k].size);
                    if (cmp) out += "\t" + std::to_string(std::max<i64>(x.before, 0)) + "\t" + std::to_string(growth(t, k));
                    out += "\n";
                }
                self(self, k);
            }
        };
        walk(walk, 0);
        v_.host.table(v_.name + " by " + kBy[by_], std::move(out));
    }

    BinSizes s_;
    Way ways_[kWays];
    size_t by_ = 0;
    Other other_;
    std::shared_ptr<const BinSpans> spans_, other_spans_;
    bool filling_ = false;  // (the page is being made: what is read at once need not make it again)
    u32 goto_ = 0;          // (the node the cursor goes to)
    bool by_name_ = false;
    int map_ = 0;  // (the treemap: beside the tree, over it all, not shown)
    std::string filter_;
};

}  // namespace

std::unique_ptr<BinTab> bin_tab_size(BinView& v) { return std::make_unique<Size>(v); }

}  // namespace blit

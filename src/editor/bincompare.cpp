// The binary inspector's Compare tab (bininspect.hpp): this file against
// another, an earlier build or a board's flash read back: the sections,
// symbols and libraries that came, went or changed size, and the bytes in
// memory that differ, each to be opened where it is.
#include <algorithm>
#include <cstdlib>
#include <map>
#include <set>

#include "amount.hpp"
#include "bininspect.hpp"
#include "elfdiff.hpp"
#include "fsio.hpp"
#include "fwimage.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kMost = 20'000;                // (rows of a kind)
constexpr u64 kMostBytes = u64{64} << 20;       // (compared byte by byte)
constexpr u64 kShown = u64{4} << 10;            // (of a difference, both files' bytes)

struct Change {
    enum Kind : u8 { kSection, kSymbol, kLibrary } kind = kSection;
    std::string name;
    u64 before = 0, now = 0;
    u32 index = ~0u;  // the section or the symbol in this file (~0u: it is gone)
};

struct Compared {
    std::string name;  // the other's
    std::shared_ptr<const BinFile> other;
    std::vector<Change> changes;
    i64 in_memory = 0;  // (how much more this one takes)
    bool bytes = false;
    FwImage a, b;       // (this one's bytes in memory, the other's)
    std::vector<FwDiff> diffs;
};

// By name (one more than once added up): what each has, and where in f.
struct Sized {
    u64 size = 0;
    u32 index = ~0u;
};
std::map<std::string, Sized, std::less<>> sizes_of(const BinFile& f, bool sections) {
    std::map<std::string, Sized, std::less<>> out;
    const auto put = [&](std::string name, u64 size, size_t i) {
        Sized& s = out[std::move(name)];
        s.size += size;
        if (s.index == ~0u) s.index = static_cast<u32>(i);
    };
    if (sections) {
        for (size_t i = 0; i < f.sections.size(); ++i)
            if (f.sections[i].loaded && f.sections[i].size) put(bin_section_name(f, f.sections[i]), f.sections[i].size, i);
    } else {
        for (size_t i = 0; i < f.symbols.size(); ++i)
            if (const BinSymbol& s = f.symbols[i]; !s.needed && s.kind != BinSymbol::kLabel && s.size && !s.name.empty())
                put(symbol_key(f.name_of(i), s.bind == BinSymbol::kLocal ? std::string_view(f.places[s.source]) : std::string_view()), s.size, i);
    }
    return out;
}

std::shared_ptr<Compared> compare(const BinFile& f, std::string name, std::shared_ptr<const BinFile> other) {
    auto c = std::make_shared<Compared>();
    c->name = std::move(name);
    // (Of an image, and of a program with no symbols, there is less to say:
    // what both have is set against each other.)
    const bool named = !f.ranges && !other->ranges;
    if (f.ranges == other->ranges) c->in_memory = static_cast<i64>(f.loaded()) - static_cast<i64>(other->loaded());
    for (const bool sections : {true, false}) {
        if (!named) break;
        const auto now = sizes_of(f, sections), was = sizes_of(*other, sections);
        if (now.empty() || was.empty()) continue;
        std::set<std::string_view> names;
        for (const auto& [n, _] : now) names.insert(n);
        for (const auto& [n, _] : was) names.insert(n);
        const size_t from = c->changes.size();
        for (const std::string_view n : names) {
            const auto a = now.find(n), b = was.find(n);
            const u64 q = a == now.end() ? 0 : a->second.size, p = b == was.end() ? 0 : b->second.size;
            if (p != q) c->changes.push_back({sections ? Change::kSection : Change::kSymbol, std::string(n), p, q, a == now.end() ? ~0u : a->second.index});
        }
        std::ranges::stable_sort(c->changes.begin() + static_cast<std::ptrdiff_t>(from), c->changes.end(), std::greater<>(), [](const Change& x) { return x.now > x.before ? x.now - x.before : x.before - x.now; });
    }
    std::set<std::string_view> a, b;
    if (named) {
        for (const BinLibrary& l : f.needs) a.insert(l.name);
        for (const BinLibrary& l : other->needs) b.insert(l.name);
    }
    for (const std::string_view l : a)
        if (!b.contains(l)) c->changes.push_back({Change::kLibrary, std::string(l), 0, 1, 0});
    for (const std::string_view l : b)
        if (!a.contains(l)) c->changes.push_back({Change::kLibrary, std::string(l), 1, 0, 0});
    // The bytes each puts in memory (an archive's or an object's are not placed yet).
    const auto placed = [](const BinFile& x) { return x.parts.empty() && x.kind != "object" && x.loaded() <= kMostBytes; };
    if (placed(f) && placed(*other)) {
        c->a = bin_image(f), c->b = bin_image(*other);
        c->bytes = !c->a.ranges.empty() && !c->b.ranges.empty();
        if (c->bytes) c->diffs = fw_compare(c->a, c->b);
    }
    c->other = std::move(other);
    return c;
}

class Compare : public BinCompareTab {
public:
    using BinCompareTab::BinCompareTab;

    std::string keys() const override {
        return "c " + std::string(c_ ? "another file" : "chooses the other file") + " \xC2\xB7 Enter opens a difference \xC2\xB7 o opens the other \xC2\xB7 / filters \xC2\xB7 T as a table";
    }

    void put(std::string name, std::shared_ptr<const BinFile> other) override {
        reading_ = "Comparing with " + name + "\xE2\x80\xA6", failed_.clear();
        other_path_.clear(), filter_.clear();
        start(std::move(name), std::move(other), {});
    }

    void put_file(const std::string& path) override {
        const std::string name(path_base(path));
        reading_ = "Reading " + name + "\xE2\x80\xA6", failed_.clear();
        other_path_ = path, filter_.clear();
        start(name, nullptr, path);
    }

    void carry(const BinTab& tab) override {
        const auto& was = static_cast<const Compare&>(tab);
        if (!was.other_path_.empty()) put_file(was.other_path_);
        else if (was.c_) put(was.c_->name, was.c_->other);
        filter_ = was.filter_;
    }

    void fill(BinPage& p) override {
        const BinFile& f = *v_.file;
        rows_.clear();
        if (!reading_.empty() || !failed_.empty()) p.line_of(reading_.empty() ? failed_ : reading_, kBinMuted);
        if (!c_) {
            if (reading_.empty()) p.line_of("c chooses the file to compare " + v_.name + " with: an earlier build of it, another image", kBinMuted);
            return;
        }
        const Compared& c = *c_;
        const bool same = c.changes.empty() && c.diffs.empty();
        p.add(v_.name + " \xE2\x87\x84 " + c.name, kBinAccent);
        p.add(same ? c.bytes ? ": the same" : ": the same sections, symbols and libraries" : "");
        if (c.in_memory) p.add("  " + bin_change(c.in_memory) + " in memory", c.in_memory > 0 ? kBinAccent : kBinPlain);
        p.end();
        p.line_of(describe(v_.name, f) + " \xC2\xB7 " + describe(c.name, *c.other), kBinMuted);
        if (f.machine != c.other->machine && !f.machine.empty() && !c.other->machine.empty()) p.line_of("Not for the same processor", kBinBad);
        static constexpr const char* kTitles[] = {"Sections", "Symbols", "Libraries"};
        for (int kind = 0; kind < 3; ++kind) {
            std::vector<u32> in;
            for (u32 i = 0; i < c.changes.size(); ++i)
                if (c.changes[i].kind == kind && bin_has(c.changes[i].name, filter_)) in.push_back(i);
            if (in.empty()) continue;
            p.end();
            const std::string count = "  " + std::to_string(in.size()) + (filter_.empty() ? "" : " \xC2\xB7 \"" + filter_ + "\"") + (in.size() > kMost ? ", the first " + std::to_string(kMost) : "");
            size_t w = 8;
            if (in.size() > kMost) in.resize(kMost);
            for (const u32 i : in) w = std::max(w, std::min<size_t>(c.changes[i].name.size(), 56));
            const std::string_view title = kTitles[kind];
            p.add(title, kBinName), p.add(kind == Change::kLibrary ? count : bin_pad(count, std::max(w + 4 - title.size(), count.size() + 1)) + bin_right("Before", 10) + "  " + bin_right("Now", 10) + "  " + bin_right("Change", 11), kBinMuted), p.end();
            for (const u32 i : in) {
                const Change& x = c.changes[i];
                const bool more = x.now > x.before;
                p.add("  " + bin_pad(x.name, w + 2));
                if (x.kind == Change::kLibrary) {
                    p.add(more ? "needed now" : "not needed any more", more ? kBinAccent : kBinMuted);
                } else {
                    p.add(bin_right(x.before ? size_text(x.before) : "-", 10) + "  " + bin_right(x.now ? size_text(x.now) : "-", 10), kBinMuted);
                    p.add("  " + bin_right(bin_change(static_cast<i64>(x.now) - static_cast<i64>(x.before)), 11), more ? kBinAccent : kBinPlain);
                    if (!x.before || !x.now) p.add(x.now ? "  new" : "  gone", kBinMuted);
                }
                rows_.push_back({false, i});
                p.end(static_cast<u32>(rows_.size() - 1));
            }
        }
        if (!c.bytes) return;
        p.end();
        p.add("Bytes in memory", kBinName);
        p.add(c.diffs.empty() ? "  the same (" + size_text(c.a.total()) + " in " + std::to_string(c.a.ranges.size()) + (c.a.ranges.size() == 1 ? " range)" : " ranges)")
                              : "  " + std::to_string(c.diffs.size()) + (c.diffs.size() == 1 ? " difference" : " differences"),
              kBinMuted);
        p.end();
        for (u32 i = 0; i < c.diffs.size() && i < kMost; ++i) {
            const FwDiff& d = c.diffs[i];
            p.add(std::string("  ") + (i == open_ ? "\xE2\x96\xBE " : "\xE2\x96\xB8 ") + bin_span(d.addr, d.len) + "  " + size_text(d.len) + "  ");
            p.add(d.kind == 0 ? "differ" : "only in " + (d.kind == 1 ? v_.name : c.name));
            if (const BinSymbol* s = f.symbol_at(d.addr)) p.add("  " + std::string(f.name_of(static_cast<size_t>(s - f.symbols.data()))), kBinMuted);
            rows_.push_back({true, i});
            p.end(static_cast<u32>(rows_.size() - 1));
            if (i == open_) both(p, d);
        }
    }

    bool key(const BinKey& k) override {
        if (k.key == 't' && k.shift && c_) return as_table(), true;
        if (k.shift && k.key != '/') return false;
        switch (k.key) {
            case 'c':
                v_.host.ask_file("Compare " + v_.name + " with", [this](const std::string& path) {
                    if (!path.empty()) put_file(path);
                });
                return true;
            case 'o':
                if (!other_path_.empty()) v_.host.open(other_path_);
                else if (c_) v_.host.say(c_->name + " is no file here to open", 1);
                return true;
            case '/':
                v_.host.ask("Filter what differs by name (nothing: all)", filter_, [this](const std::string& typed) { filter_ = typed, v_.refresh(BinView::kHead); });
                return true;
            case BinKey::kEnter:
            case 'x':
            case 'd': break;
            default: return false;
        }
        if (k.ref >= rows_.size()) return true;
        const Row r = rows_[k.ref];
        if (r.bytes) {
            if (k.key == 'x') return v_.show("Hex", {BinGoal::kRange, 0, c_->diffs[r.index].addr, c_->diffs[r.index].len}), true;
            if (k.key == 'd') return v_.show("Instructions", {BinGoal::kRange, 0, c_->diffs[r.index].addr, 0}), true;
            open_ = open_ == r.index ? ~0u : r.index;
            return v_.refresh(), true;
        }
        const Change& x = c_->changes[r.index];
        if (x.kind == Change::kLibrary) return true;
        if (x.index == ~0u) return v_.host.say(x.name + " is only in " + c_->name, 1), true;
        const BinGoal goal{x.kind == Change::kSection ? BinGoal::kSection : BinGoal::kSymbol, x.index, 0, 0};
        v_.show(k.key == 'd' ? "Instructions" : k.key == 'x' ? "Hex" : x.kind == Change::kSection ? "Sections" : "Symbols", goal);
        return true;
    }

private:
    struct Row {
        bool bytes = false;  // (of diffs; else of changes)
        u32 index = 0;
    };

    static std::string describe(const std::string& name, const BinFile& f) { return name + ": " + f.format + (f.machine.empty() ? "" : ", " + f.machine) + ", " + size_text(f.loaded()); }

    // The other file read, where it is one still to read, and the two compared.
    void start(std::string name, std::shared_ptr<const BinFile> other, std::string path) {
        const u64 asked = ++asked_;
        if (v_.front() == "Compare") v_.refresh();
        v_.host.work([this, asked, file = v_.file, name = std::move(name), other = std::move(other), path = std::move(path)](std::stop_token stop) mutable -> std::function<void()> {
            std::string why;
            if (!other) {
                BinInput in;
                in.path = path, in.name = name;
                std::string bytes;
                if (fs_read_whole(path, &bytes, &why, u64{4} << 30, stop)) in.bytes = std::make_shared<const std::string>(std::move(bytes)), other = bin_read(std::move(in), &why);
            }
            std::shared_ptr<const Compared> c;
            if (other) c = compare(*file, name, std::move(other));
            return [this, asked, c, why = name + ": " + why] {
                if (asked != asked_) return;
                reading_.clear();
                if (c) c_ = c, open_ = ~0u;
                else failed_ = why;
                if (v_.front() == "Compare") v_.refresh(BinView::kHead);
            };
        });
    }

    // Both files' bytes at a difference, a row before and after it.
    void both(BinPage& p, const FwDiff& d) const {
        const u64 from = d.addr > 16 ? (d.addr - 16) & ~u64{15} : 0, n = std::min<u64>(std::max<u64>(d.len + 32, 64), kShown);
        const auto one = [&](const std::string& name, const FwImage& img) {
            p.line_of("      " + name, kBinMuted);
            const std::string rows = fw_hex(img, from, n);
            for (const std::string_view l : str_split(rows, '\n'))
                if (!l.empty()) p.line_of("      " + std::string(l));
        };
        one(v_.name, c_->a);
        one(c_->name, c_->b);
        if (d.len > kShown) p.line_of("      (the first " + size_text(kShown) + " of " + size_text(d.len) + ": x shows this file's)", kBinMuted);
    }

    void as_table() const {
        std::string t = "Kind\tName\tBefore\tAfter\tChange\n";
        static constexpr const char* kKinds[] = {"section", "symbol", "library"};
        for (const Change& x : c_->changes) {
            const i64 d = static_cast<i64>(x.now) - static_cast<i64>(x.before);
            t += std::string(kKinds[x.kind]) + "\t" + bin_cell(x.name) + "\t" + (x.before ? std::to_string(x.before) : "-") + "\t" + (x.now ? std::to_string(x.now) : "-") + "\t" + (d > 0 ? "+" : "") + std::to_string(d) + "\n";
        }
        for (const FwDiff& d : c_->diffs) t += "bytes\t" + bin_span(d.addr, d.len) + "\t" + (d.kind == 1 ? "-" : std::to_string(d.len)) + "\t" + (d.kind == 2 ? "-" : std::to_string(d.len)) + "\t\n";
        v_.host.table(c_->name + " \xE2\x86\x92 " + v_.name, std::move(t));
    }

    std::shared_ptr<const Compared> c_;
    std::string reading_, failed_, filter_, other_path_;
    std::vector<Row> rows_;
    u32 open_ = ~0u;
    u64 asked_ = 0;
};

}  // namespace

std::unique_ptr<BinTab> bin_tab_compare(BinView& v) { return std::make_unique<Compare>(v); }

}  // namespace blit

// The binary inspector's Overview and Sections tabs (bininspect.hpp): what
// a file is, the libraries it needs, the files it is made of and what it
// puts in memory; and its sections, as a strip coloured by how random
// their bytes are and as a list.
#include <algorithm>
#include <cstdio>

#include "amount.hpp"
#include "bininspect.hpp"
#include "fwimage.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string bits(float entropy) {
    char b[16];
    std::snprintf(b, sizeof b, "%.1f", static_cast<double>(entropy));
    return b;
}

class Overview : public BinTab {
public:
    using BinTab::BinTab;

    std::string keys() const override { return "Enter opens a library, a member or a range's bytes \xC2\xB7 r reads the file again \xC2\xB7 Tab or 1-9 and 0 another tab"; }

    void fill(BinPage& p) override {
        const BinFile& f = *v_.file;
        rows_.clear();
        std::string head = v_.name + " \xC2\xB7 " + f.format;
        for (const std::string& s : {f.kind, f.machine})
            if (!s.empty()) head += " \xC2\xB7 " + s;
        if (const u64 n = f.loaded()) head += " \xC2\xB7 " + size_text(n) + " in memory";
        if (f.bytes) head += " \xC2\xB7 " + size_text(f.bytes->size()) + " file";
        if (f.has_entry) head += " \xC2\xB7 entry " + bin_hex(f.entry);
        p.line_of(head, kBinAccent);
        std::string facts;
        for (const std::string& s : f.facts) facts += (facts.empty() ? "" : " \xC2\xB7 ") + s;
        if (!facts.empty()) p.line_of(facts, kBinMuted);
        size_t wide = 0;
        for (const auto& [name, what] : f.notes) wide = std::max(wide, name.size());
        for (const auto& [name, what] : f.notes) p.add("  " + bin_pad(name, wide + 2), kBinMuted), p.add(what), p.end();
        p.end();
        bin_strip(f, &p, BinPage::kNoRef);

        if (!f.needs.empty()) {
            title(p, "Libraries it needs", f.needs.size());
            for (size_t i = 0; i < f.needs.size(); ++i) {
                const BinLibrary& l = f.needs[i];
                p.add("  " + l.name);
                if (!l.path.empty() && l.path != l.name) p.add("  " + l.path, kBinMuted);
                else if (l.path.empty()) p.add("  not found here", kBinMuted);
                if (!l.note.empty()) p.add("  " + l.note, kBinMuted);
                row(p, {Row::kLibrary, static_cast<u32>(i)});
            }
            for (const std::string& s : f.search) p.line_of("  looked for in " + s, kBinMuted);
            p.end();
        }
        if (!f.parts.empty()) {
            title(p, "Files in it", f.parts.size());
            size_t w = 0;
            for (const BinPart& s : f.parts) w = std::max(w, std::min<size_t>(s.name.size(), 48));
            for (size_t i = 0; i < f.parts.size(); ++i) {
                const BinPart& s = f.parts[i];
                p.add("  " + bin_pad(s.name, w + 2) + bin_right(size_text(s.size), 10));
                p.add("  " + s.what, kBinMuted);
                row(p, {Row::kPart, static_cast<u32>(i)});
            }
            p.end();
        }
        // What a flasher writes: a file that is one processor's, not one of many.
        if (f.loaded() && f.parts.empty() && f.kind != "object") {
            if (!imaged_) {
                imaged_ = true;
                for (const FwRange& r : bin_image(f).ranges) ranges_.push_back({r.addr, r.bytes.size(), r.from});
            }
            if (!ranges_.empty()) {
                title(p, "Ranges", ranges_.size());
                for (size_t i = 0; i < ranges_.size(); ++i) {
                    const Range& r = ranges_[i];
                    p.add("  " + bin_span(r.addr, r.size) + "  " + size_text(r.size));
                    if (!r.from.empty()) p.add("  " + r.from, kBinMuted);
                    row(p, {Row::kRange, static_cast<u32>(i)});
                }
                p.end();
            }
        }
        if (!f.segments.empty()) {
            title(p, "Segments", f.segments.size());
            size_t w = 0;
            for (const BinSegment& s : f.segments) w = std::max(w, s.name.size());
            for (size_t i = 0; i < f.segments.size(); ++i) {
                const BinSegment& s = f.segments[i];
                p.add("  " + bin_pad(s.name, w + 2) + bin_hex(s.addr));
                if (s.stored != s.addr) p.add(" (stored at " + bin_hex(s.stored) + ")", kBinMuted);
                p.add("  file " + size_text(s.file_size) + "  memory " + size_text(s.size) + "  " + s.flags);
                row(p, {Row::kSegment, static_cast<u32>(i)});
            }
        }
    }

    bool key(const BinKey& k) override {
        const BinFile& f = *v_.file;
        if (k.key == 't' && k.shift) return rows_table(), true;
        if (k.key != BinKey::kEnter || k.shift) return false;
        if (k.ref >= rows_.size()) return true;
        const Row r = rows_[k.ref];
        switch (r.kind) {
            case Row::kLibrary:
                if (f.needs[r.index].path.empty()) v_.host.say(f.needs[r.index].name + " is not found on this machine", 1);
                else v_.host.open(f.needs[r.index].path);
                break;
            case Row::kPart:
                if (f.parts[r.index].opens) v_.host.open_part(r.index);
                else v_.show("Hex", {BinGoal::kWhole, 0, f.parts[r.index].offset, 0});
                break;
            case Row::kRange: v_.show("Hex", {BinGoal::kRange, 0, ranges_[r.index].addr, ranges_[r.index].size}); break;
            case Row::kSegment: v_.show("Hex", {BinGoal::kRange, 0, f.segments[r.index].addr, f.segments[r.index].file_size}); break;
        }
        return true;
    }

    void block(u32 ref) override { v_.show("Sections", {BinGoal::kSection, ref, 0, 0}); }

private:
    struct Row {
        enum Kind : u8 { kLibrary, kPart, kRange, kSegment } kind = kLibrary;
        u32 index = 0;
    };
    struct Range {
        u64 addr, size;
        std::string from;
    };

    void title(BinPage& p, std::string_view words, size_t n) { p.add(words, kBinName), p.add("  " + std::to_string(n), kBinMuted), p.end(); }

    void row(BinPage& p, Row r) {
        rows_.push_back(r);
        p.end(static_cast<u32>(rows_.size() - 1));
    }

    // Everything of it in one table, a kind of row each: to sort, filter and copy.
    void rows_table() {
        const BinFile& f = *v_.file;
        std::string t = "Kind\tName\tAddress\tSize\tType\tFlags\n";
        for (const BinSection& s : f.sections)
            t += "section\t" + bin_cell(bin_section_name(f, s)) + "\t" + hex_u64(s.addr) + "\t" + std::to_string(s.size) + "\t" + s.type + "\t" + s.flags + "\n";
        for (const BinSegment& s : f.segments)
            t += "segment\t" + bin_cell(s.name) + "\t" + hex_u64(s.addr) + "\t" + std::to_string(s.size) + "\tfile " + std::to_string(s.file_size) + "\t" + s.flags + "\n";
        for (const BinLibrary& l : f.needs) t += "needs\t" + bin_cell(l.name) + "\t\t\t\t\n";
        for (const BinPart& s : f.parts) t += "part\t" + bin_cell(s.name) + "\t" + hex_u64(s.offset) + "\t" + std::to_string(s.size) + "\t" + bin_cell(s.what) + "\t\n";
        std::vector<u32> syms;
        for (u32 i = 0; i < f.symbols.size(); ++i)
            if (f.symbols[i].kind != BinSymbol::kLabel) syms.push_back(i);
        std::ranges::stable_sort(syms, std::greater<>(), [&](u32 i) { return f.symbols[i].size; });
        if (syms.size() > 20000) syms.resize(20000);
        for (const u32 i : syms) {
            const BinSymbol& s = f.symbols[i];
            t += "symbol\t" + bin_cell(std::string(f.name_of(i))) + "\t" + hex_u64(s.addr) + "\t" + std::to_string(s.size) + "\t" + bin_kind(s.kind) + "\t" + (s.needed ? "needed" : bin_bind(s)) + "\n";
        }
        v_.host.table(v_.name, std::move(t));
    }

    std::vector<Row> rows_;
    bool imaged_ = false;
    std::vector<Range> ranges_;
};

class Sections : public BinTab {
public:
    using BinTab::BinTab;

    std::string keys() const override { return "Enter its bytes \xC2\xB7 d its instructions \xC2\xB7 y its symbols \xC2\xB7 c its checksums \xC2\xB7 s sorts \xC2\xB7 / filters \xC2\xB7 T as a table"; }

    void show(const BinGoal& g) override {
        if (g.what == BinGoal::kSection) chosen_ = g.index, filter_.clear(), goto_ = true;
    }

    void fill(BinPage& p) override {
        const BinFile& f = *v_.file;
        bin_strip(f, &p, chosen_);
        std::vector<u32> order;
        for (u32 i = 0; i < f.sections.size(); ++i)
            if (bin_has(bin_section_name(f, f.sections[i]), filter_)) order.push_back(i);
        if (sort_ == 1) std::ranges::stable_sort(order, std::greater<>(), [&](u32 i) { return f.sections[i].size; });
        if (sort_ == 2) std::ranges::stable_sort(order, std::greater<>(), [&](u32 i) { return f.sections[i].entropy; });
        if (sort_ == 3) std::ranges::stable_sort(order, {}, [&](u32 i) { return f.sections[i].addr; });
        static constexpr const char* kBy[] = {"as in the file", "biggest first", "most random first", "by address"};
        p.line_of(std::to_string(order.size()) + (order.size() == 1 ? " section, " : " sections, ") + kBy[sort_] + (filter_.empty() ? "" : " \xC2\xB7 \"" + filter_ + "\""), kBinMuted);
        const size_t wide = bin_address_width(f);
        size_t name = 4, type = 4;
        for (const u32 i : order) name = std::max(name, std::min<size_t>(bin_section_name(f, f.sections[i]).size(), 40)), type = std::max(type, std::min<size_t>(f.sections[i].type.size(), 16));
        p.line_of("  " + bin_pad("Name", name + 2) + bin_pad("Address", wide) + bin_right("Size", 10) + "  " + bin_pad("Use", 11) + bin_pad("Flags", 7) + bin_pad("Type", type + 2) + "Bits a byte", kBinName);
        for (const u32 i : order) {
            const BinSection& s = f.sections[i];
            p.add("  " + bin_pad(bin_section_name(f, s), name + 2));
            p.add(bin_pad(s.loaded ? bin_hex(s.addr) : "", wide), kBinMuted);
            p.add(bin_right(size_text(s.size), 10) + "  " + bin_pad(bin_use(s.use), 11));
            p.add(bin_pad(s.flags, 7) + bin_pad(s.type, type + 2), kBinMuted);
            if (!s.bytes.empty()) p.add(bits(s.entropy) + "  "), p.add(bin_spark(s.heat, 24), kBinAccent);
            p.end(i);
            if (goto_ && i == chosen_) p.line = p.lines() - 1;
        }
        goto_ = false;
    }

    bool key(const BinKey& k) override {
        const BinFile& f = *v_.file;
        if (k.key == 't' && k.shift) {
            std::string t = "Name\tAddress\tSize\tOffset\tUse\tFlags\tType\tBits a byte\n";
            for (const BinSection& s : f.sections)
                t += bin_cell(bin_section_name(f, s)) + "\t" + hex_u64(s.addr) + "\t" + std::to_string(s.size) + "\t" + hex_u64(s.offset) + "\t" + bin_use(s.use) + "\t" + s.flags + "\t" + s.type + "\t" + (s.bytes.empty() ? "" : bits(s.entropy)) + "\n";
            return v_.host.table(v_.name + " sections", std::move(t)), true;
        }
        if (k.shift && k.key != '/') return false;
        if (k.key == 's') {
            sort_ = (sort_ + 1) % 4;
            if (k.ref != BinPage::kNoRef) chosen_ = k.ref, goto_ = true;
            return v_.refresh(k.line), true;
        }
        if (k.key == '/') {
            v_.host.ask("Filter the sections by name (nothing: all)", filter_, [this](const std::string& typed) { filter_ = typed, v_.refresh(BinView::kHead); });
            return true;
        }
        if (k.key != BinKey::kEnter && k.key != 'c' && k.key != 'd' && k.key != 'y' && k.key != 'x') return false;
        if (k.ref >= f.sections.size()) return true;
        const BinSection& s = f.sections[k.ref];
        chosen_ = k.ref;
        if (k.key == 'y') v_.show("Symbols", {BinGoal::kSection, k.ref, 0, 0});
        else if (s.bytes.empty()) v_.host.say(s.name + (s.use == BinSection::kZeroed ? " takes no room in the file: it is zeroed when the program starts" : " has no bytes in the file"), 1);
        else if (k.key == 'c') v_.show("Checksums", {BinGoal::kSection, k.ref, 0, 0});
        else if (k.key != 'd') v_.show("Hex", {BinGoal::kSection, k.ref, 0, 0});
        else if (s.use != BinSection::kCode && s.use != BinSection::kOther) v_.host.say(s.name + " holds no instructions", 1);
        else v_.show("Instructions", {BinGoal::kSection, k.ref, 0, 0});
        return true;
    }

    void carry(const BinTab& tab) override {
        const auto& was = static_cast<const Sections&>(tab);
        sort_ = was.sort_, filter_ = was.filter_;
    }

    void block(u32 ref) override {
        chosen_ = ref, goto_ = true, filter_.clear();
        v_.refresh();
    }

private:
    u32 chosen_ = BinPage::kNoRef;
    bool goto_ = false;
    int sort_ = 0;
    std::string filter_;
};

}  // namespace

std::unique_ptr<BinTab> bin_tab_overview(BinView& v) { return std::make_unique<Overview>(v); }
std::unique_ptr<BinTab> bin_tab_sections(BinView& v) { return std::make_unique<Sections>(v); }

}  // namespace blit

// The binary inspector's Symbols tab (bininspect.hpp): each symbol with
// its place, its size and the object or library it is from; those needed
// with what gives them. What the file itself does not say of where a
// symbol is from is read, once the tab is shown, from the linker's map
// beside it and its debug information.
#include <algorithm>

#include "addrsrc.hpp"
#include "amount.hpp"
#include "bininspect.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kMost = 20'000;  // (rows)

class Symbols : public BinTab {
public:
    using BinTab::BinTab;

    std::string keys() const override {
        return "Enter its source \xC2\xB7 x its bytes \xC2\xB7 d its instructions \xC2\xB7 v " + std::string(kViews[(view_ + 1) % 4]) + " \xC2\xB7 s sorts \xC2\xB7 / filters \xC2\xB7 T as a table";
    }

    void show(const BinGoal& g) override {
        if (g.what == BinGoal::kSection) section_ = g.index, view_ = 0, filter_.clear();
        if (g.what == BinGoal::kSymbol) section_ = ~0u, view_ = 0, filter_.clear(), goto_ = g.index;
    }

    void carry(const BinTab& tab) override {
        const auto& was = static_cast<const Symbols&>(tab);
        sort_ = was.sort_, view_ = was.view_, filter_ = was.filter_;
    }

    void fill(BinPage& p) override {
        const BinFile& f = *v_.file;
        look();
        const std::vector<u32> rows = rows_of();
        const size_t shown = std::min(rows.size(), kMost);
        std::string head = std::to_string(rows.size()) + " " + (view_ == 0 ? "symbols" : view_ == 1 ? "defined" : view_ == 2 ? "exported" : "needed");
        if (rows.size() > shown) head += ", the first " + std::to_string(shown) + " shown";
        static constexpr const char* kBy[] = {"biggest first", "by address", "by name"};
        head += std::string(" \xC2\xB7 ") + kBy[sort_];
        if (section_ < f.sections.size()) head += " \xC2\xB7 in " + bin_section_name(f, f.sections[section_]) + " (Backspace: all)";
        if (!filter_.empty()) head += " \xC2\xB7 \"" + filter_ + "\"";
        if (looking_) head += " \xC2\xB7 reading where each is from\xE2\x80\xA6";
        p.line_of(head, kBinMuted);
        const size_t wide = bin_address_width(f);
        size_t name = 12, section = 7;
        for (size_t i = 0; i < shown; ++i) {
            const BinSymbol& s = f.symbols[rows[i]];
            name = std::max(name, std::min<size_t>(f.name_of(rows[i]).size(), 52));
            if (s.section < f.sections.size()) section = std::max(section, std::min<size_t>(bin_section_name(f, f.sections[s.section]).size(), 24));
        }
        p.line_of("  " + bin_pad("Name", name + 2) + bin_pad("Address", wide) + bin_right("Size", 10) + "  " + bin_pad("Kind", 10) + bin_pad("Binding", 10) + bin_pad("Section", section + 2) + "From", kBinName);
        for (size_t n = 0; n < shown; ++n) {
            const u32 i = rows[n];
            const BinSymbol& s = f.symbols[i];
            p.add("  " + bin_pad(std::string(f.name_of(i)), name + 2), s.needed ? kBinAccent : kBinPlain);
            p.add(bin_pad(s.needed ? "" : bin_hex(s.addr), wide), kBinMuted);
            p.add(bin_right(s.size ? size_text(s.size) : "", 10) + "  " + bin_pad(s.needed ? "needed" : bin_kind(s.kind), 10));
            p.add(bin_pad(bin_bind(s), 10) + bin_pad(s.section < f.sections.size() ? bin_section_name(f, f.sections[s.section]) : "", section + 2), kBinMuted);
            const std::string from(from_of(i)), source(source_of(i));
            if (s.needed) {
                p.add(from.empty() ? "not known" : from, from.empty() ? kBinMuted : kBinPlain);
                if (!source.empty()) p.add("  for " + source, kBinMuted);
            } else {
                p.add(short_of(from));
                if (!source.empty() && source != from) p.add((from.empty() ? "" : "  ") + short_of(source), kBinMuted);
            }
            p.end(i);
            if (goto_ == i) p.line = p.lines() - 1;
        }
        goto_ = ~0u;
    }

    bool key(const BinKey& k) override {
        const BinFile& f = *v_.file;
        if (k.key == 't' && k.shift) return as_table(), true;
        if (k.shift && k.key != '/') return false;
        switch (k.key) {
            case 's':
                sort_ = (sort_ + 1) % 3, goto_ = k.ref;
                return v_.refresh(k.line), true;
            case 'v':
                view_ = (view_ + 1) % 4;
                return v_.refresh(BinView::kHead), true;
            case '/':
                v_.host.ask("Filter the symbols by name, or by what they are from (nothing: all)", filter_, [this](const std::string& typed) { filter_ = typed, v_.refresh(BinView::kHead); });
                return true;
            case BinKey::kBack:
                section_ = ~0u, goto_ = k.ref;
                return v_.refresh(BinView::kHead), true;
            case BinKey::kEnter:
            case 'x':
            case 'd': break;
            default: return false;
        }
        if (k.ref >= f.symbols.size()) return true;
        const BinSymbol& s = f.symbols[k.ref];
        const std::string name(f.name_of(k.ref));
        if (s.needed) {
            // (Enter on one needed: the library that gives it, or the member.)
            const std::string from(from_of(k.ref));
            for (const BinLibrary& l : f.needs)
                if (k.key == BinKey::kEnter && !from.empty() && !l.path.empty() && (l.name == from || path_base(l.name) == from)) return v_.host.open(l.path), true;
            for (size_t i = 0; i < f.parts.size(); ++i)
                if (k.key == BinKey::kEnter && f.parts[i].name == from && f.parts[i].opens) return v_.host.open_part(i), true;
            v_.host.say(name + " is not in this file: " + (from.empty() ? "nothing here says what gives it" : from + " gives it"), 1);
            return true;
        }
        if (k.key == BinKey::kEnter) return v_.to_source(k.ref), true;
        if (s.section >= f.sections.size() || f.sections[s.section].bytes.empty()) return v_.host.say(name + " has no bytes in the file", 1), true;
        if (k.key == 'x') return v_.show("Hex", {BinGoal::kSymbol, k.ref, 0, 0}), true;
        if (f.sections[s.section].use != BinSection::kCode) return v_.host.say(name + " is no code: x shows its bytes", 1), true;
        return v_.show("Instructions", {BinGoal::kSymbol, k.ref, 0, 0}), true;
    }

private:
    static constexpr const char* kViews[] = {"all", "those defined", "those exported", "those needed"};

    std::string_view from_of(u32 i) const {
        const BinFile& f = *v_.file;
        if (i < from_.size() && !from_[i].empty()) return from_[i];
        return f.places[f.symbols[i].from];
    }
    std::string_view source_of(u32 i) const {
        const BinFile& f = *v_.file;
        if (i < source_.size() && !source_[i].empty()) return source_[i];
        return f.places[f.symbols[i].source];
    }
    // A path by its last two names: "drivers/uart.o", "libc_nano.a(lib_a-puts.o)".
    static std::string short_of(std::string_view path) {
        if (path.starts_with("./")) path.remove_prefix(2);
        const size_t last = path.substr(0, path.find('(')).rfind('/');
        const size_t before = last == std::string_view::npos || !last ? last : path.rfind('/', last - 1);
        return std::string(before == std::string_view::npos ? path : path.substr(path.find('(') != std::string_view::npos ? last + 1 : before + 1));
    }

    std::vector<u32> rows_of() const {
        const BinFile& f = *v_.file;
        std::vector<u32> rows;
        const std::string typed = str_lower(filter_);
        for (u32 i = 0; i < f.symbols.size(); ++i) {
            const BinSymbol& s = f.symbols[i];
            if (section_ != ~0u && s.section != section_) continue;
            if ((view_ == 1 && s.needed) || (view_ == 2 && !s.exported) || (view_ == 3 && !s.needed)) continue;
            if (!typed.empty() && !bin_has(f.name_of(i), typed) && !bin_has(s.name, typed) && !bin_has(from_of(i), typed) && !bin_has(source_of(i), typed)) continue;
            rows.push_back(i);
        }
        if (sort_ == 0) std::ranges::stable_sort(rows, std::greater<>(), [&](u32 i) { return f.symbols[i].size; });
        if (sort_ == 2) std::ranges::stable_sort(rows, {}, [&](u32 i) { return f.name_of(i); });
        return rows;
    }

    // Where the rest are from, read once: the map beside the file, then
    // its debug information.
    void look() {
        const BinFile& f = *v_.file;
        if (looked_ || v_.path.empty() || is_remote(v_.path) || f.symbols.empty() || f.kind == "object") return;
        looked_ = looking_ = true;
        v_.host.work([this, file = v_.file, path = v_.path, debug = v_.debug()](std::stop_token stop) -> std::function<void()> {
            std::vector<std::string> from, source(file->symbols.size());
            std::string name;
            SizeTree map;
            if (bin_map_of(path, *file, &map, &name, stop)) from = bin_map_objects(*file, map);
            for (size_t i = 0; debug && i < file->symbols.size() && !stop.stop_requested(); ++i) {
                const BinSymbol& s = file->symbols[i];
                if (s.needed) break;
                if (s.kind != BinSymbol::kFunction || s.section == ~0u) continue;
                if (std::vector<SourceFrame> at = debug->lookup(s.addr); !at.empty()) source[i] = std::move(at.back().path);
            }
            return [this, from = std::move(from), source = std::move(source)]() mutable {
                from_ = std::move(from), source_ = std::move(source);
                looking_ = false;
                if (v_.front() == "Symbols") v_.refresh();
            };
        });
    }

    void as_table() const {
        const BinFile& f = *v_.file;
        std::string t = "Name\tAddress\tSize\tKind\tBinding\tSection\tFrom\tSource\n";
        const std::vector<u32> rows = rows_of();
        for (const u32 i : rows) {
            const BinSymbol& s = f.symbols[i];
            t += bin_cell(std::string(f.name_of(i))) + "\t" + (s.needed ? "" : hex_u64(s.addr)) + "\t" + std::to_string(s.size) + "\t" + (s.needed ? "needed" : bin_kind(s.kind)) + "\t" + bin_bind(s) + "\t" +
                 (s.section < f.sections.size() ? bin_cell(bin_section_name(f, f.sections[s.section])) : "") + "\t" + bin_cell(std::string(from_of(i))) + "\t" + bin_cell(std::string(source_of(i))) + "\n";
        }
        v_.host.table(v_.name + " symbols", std::move(t));
    }

    int view_ = 0, sort_ = 0;
    u32 section_ = ~0u, goto_ = ~0u;
    std::string filter_;
    bool looked_ = false, looking_ = false;
    std::vector<std::string> from_, source_;  // (what the map and the debug information say, by symbol)
};

}  // namespace

std::unique_ptr<BinTab> bin_tab_symbols(BinView& v) { return std::make_unique<Symbols>(v); }

}  // namespace blit

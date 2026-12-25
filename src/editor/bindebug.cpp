// The binary inspector's Debug info tab (bininspect.hpp): what a program's
// debug information holds (debuginfo.hpp), in five views gone between with
// a key: how much of it each source file added, the types and where their
// bytes are, the variables and functions with where each is, and a source
// file's line table.
#include <algorithm>
#include <cstdio>
#include <iterator>
#include <set>

#include "amount.hpp"
#include "bininspect.hpp"
#include "debuginfo.hpp"
#include "sizemap.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kMost = 20'000;  // (rows)
constexpr const char* kDot = " \xC2\xB7 ";

std::string share(u64 part, u64 whole) {
    if (!whole) return {};
    char b[16];
    std::snprintf(b, sizeof b, "%.1f%%", 100.0 * static_cast<double>(part) / static_cast<double>(whole));
    return b;
}

std::string count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

class Debug : public BinTab {
public:
    using BinTab::BinTab;

    std::string keys() const override {
        std::string k = view_ == kFiles ? "Enter opens and shuts \xC2\xB7 o its types, variables and functions alone \xC2\xB7 l its lines" : view_ == kTypes ? "Enter opens and shuts, or goes to a member's type \xC2\xB7 g its source" : view_ == kVariables ? "Enter its source \xC2\xB7 x its bytes" : view_ == kFunctions ? "Enter opens and shuts \xC2\xB7 g its source \xC2\xB7 d its instructions" : "Enter the source line \xC2\xB7 d the instructions \xC2\xB7 x the bytes \xC2\xB7 Backspace the files";
        k += std::string(kDot) + "v " + kViews[(view_ + 1) % kCount];
        if (view_ != kLines) k += std::string(kDot) + "s sorts";
        return k + kDot + "/ filters" + kDot + "T as a table";
    }

    void carry(const BinTab& tab) override {
        const auto& was = static_cast<const Debug&>(tab);
        view_ = was.view_, filter_ = was.filter_;
        std::ranges::copy(was.sort_, sort_);
        if (was.v_.info() && was.only_ < was.v_.info()->units().size()) only_name_ = was.v_.info()->units()[was.only_].name;
        if (was.v_.info() && was.lines_of_ < was.v_.info()->units().size()) lines_name_ = was.v_.info()->units()[was.lines_of_].name;
    }

    void fill(BinPage& p) override {
        rows_.clear();
        if (!asked_) {
            asked_ = filling_ = true;
            v_.with_info([this] {
                find_again();
                if (!filling_ && v_.front() == "Debug info") v_.refresh(BinView::kHead);
            });
            filling_ = false;
        }
        const DebugInfo* const d = v_.info().get();
        if (!d) return p.line_of(v_.info_why().empty() ? "Reading the debug information\xE2\x80\xA6" : v_.name + ": " + v_.info_why(), kBinMuted);
        head(p, *d);
        switch (view_) {
            case kFiles: files(p, *d); break;
            case kTypes: types(p, *d); break;
            case kVariables: variables(p, *d); break;
            case kFunctions: functions(p, *d); break;
            default: lines(p, *d); break;
        }
    }

    bool key(const BinKey& k) override {
        const DebugInfo* const d = v_.info().get();
        if (!d) return false;
        if (k.key == 't' && k.shift) return as_table(*d), true;
        if (k.shift && k.key != '/') return false;
        const Row r = k.ref < rows_.size() ? rows_[k.ref] : Row{};
        switch (k.key) {
            case 'v':
                // (To the lines of the file the cursor is on.)
                if (r.kind == Row::kUnit) lines_of_ = r.index;
                view_ = (view_ + 1) % kCount;
                return v_.refresh(BinView::kHead), true;
            case 's':
                if (view_ == kLines) return false;
                sort_[view_] = (sort_[view_] + 1) % 3, goto_ = r;
                return v_.refresh(k.line), true;
            case '/':
                v_.host.ask(std::string("Filter the ") + kViews[view_] + " by name (nothing: all)", filter_, [this](const std::string& typed) { filter_ = typed, v_.refresh(BinView::kHead); });
                return true;
            case BinKey::kBack:
                if (view_ == kLines) view_ = kFiles, goto_ = {Row::kUnit, lines_of_};
                else if (only_ != ~0u) only_ = ~0u, goto_ = r;
                else return true;
                return v_.refresh(BinView::kHead), true;
            case 'l':
            case 'o':
                if (view_ != kFiles) return false;
                if (r.kind != Row::kUnit) return true;
                if (k.key == 'l') view_ = kLines, lines_of_ = r.index;
                else view_ = kTypes, only_ = r.index;
                return v_.refresh(BinView::kHead), true;
            case BinKey::kEnter: return enter(*d, r), true;
            case 'g': return to_source(*d, r), true;
            case 'x':
            case 'd': return to_bytes(*d, r, k.key == 'd'), true;
            default: return false;
        }
    }

private:
    enum : u32 { kFiles, kTypes, kVariables, kFunctions, kLines, kCount };
    static constexpr const char* kViews[] = {"files", "types", "variables", "functions", "lines"};

    struct Row {
        enum Kind : u8 { kNone, kUnit, kType, kMember, kVariable, kFunction, kLocal, kLine } kind = kNone;
        u32 index = ~0u;  // (which of the list; a member's, a local's: what it is in)
        u64 at = 0;       // a member's type, an address
        u32 line = 0;
    };

    void end(BinPage& p, Row r) {
        rows_.push_back(r);
        p.end(static_cast<u32>(rows_.size() - 1));
        if (goto_.kind != Row::kNone && r.kind == goto_.kind && r.index == goto_.index) p.line = p.lines() - 1, goto_ = {};
    }

    // The same file's again, once the file has been read again.
    void find_again() {
        const DebugInfo* const d = v_.info().get();
        for (u32 i = 0; d && i < d->units().size(); ++i) {
            if (!only_name_.empty() && d->units()[i].name == only_name_) only_ = i, only_name_.clear();
            if (!lines_name_.empty() && d->units()[i].name == lines_name_) lines_of_ = i, lines_name_.clear();
        }
    }

    void head(BinPage& p, const DebugInfo& d) const {
        size_t files = 0, missing = 0;
        std::string first;
        std::set<u16> versions;
        for (const DebugUnit& u : d.units()) files += !u.types && !u.joined, missing += u.missing, first = u.missing && first.empty() ? u.split : first, versions.insert(u.version);
        u64 stored = 0;
        for (const DebugSection& s : d.sections()) stored += s.stored;
        std::string said = size_text(d.total()) + " of debug information for " + count(files, "file", "files") + kDot + "DWARF ";
        for (auto it = versions.begin(); it != versions.end(); ++it) said += (it == versions.begin() ? "" : std::next(it) == versions.end() ? " and " : ", ") + std::to_string(*it);
        if (stored != d.total()) said += std::string(kDot) + "packed in " + size_text(stored);
        if (d.file().bytes) said += std::string(kDot) + share(stored, d.file().bytes->size()) + " of the file";
        p.line_of(said, kBinAccent);
        if (!v_.info_from().empty()) p.line_of("read from " + v_.info_from(), kBinMuted);
        if (missing) p.line_of("The types, variables and functions of " + count(missing, "file", "files") + " are in .dwo files that are not here (" + first + (missing > 1 ? ", \xE2\x80\xA6)" : ")"), kBinAccent);
        for (u32 i = 0; i < kCount; ++i) p.add(i ? "  " : ""), p.add(kViews[i], i == view_ ? kBinName : kBinMuted);
        if (only_ < d.units().size() && view_ != kFiles && view_ != kLines) p.add(std::string(kDot) + "of " + d.units()[only_].name + " alone (Backspace: all)", kBinAccent);
        if (!filter_.empty()) p.add(std::string(kDot) + "\"" + filter_ + "\"", kBinMuted);
        p.end();
    }

    void more(BinPage& p, size_t rows, size_t shown) const {
        if (rows > shown) p.line_of("  the first " + std::to_string(shown) + " of " + std::to_string(rows) + ": / finds the others", kBinMuted);
    }

    bool mine(const DebugInfo& d, u32 unit) const { return only_ == ~0u || (unit < d.units().size() && d.units()[unit].owner == only_); }
    // "motor.c:12", the folder left out.
    static std::string from(const DebugInfo& d, u32 unit, u32 file, u32 line) {
        const std::string path = d.path(unit, file);
        return path.empty() ? std::string() : std::string(path_base(path)) + (line ? ":" + std::to_string(line) : "");
    }

    // ---- How much of it each file added.

    std::vector<u32> unit_rows(const DebugInfo& d) const {
        std::vector<u32> rows;
        for (u32 i = 0; i < d.units().size(); ++i)
            if (d.units()[i].owner == i && bin_has(d.units()[i].name, filter_)) rows.push_back(i);
        if (sort_[kFiles] == 0) std::ranges::stable_sort(rows, std::greater<>(), [&](u32 i) { return d.units()[i].total(); });
        if (sort_[kFiles] == 1) std::ranges::stable_sort(rows, {}, [&](u32 i) -> const std::string& { return d.units()[i].name; });
        return rows;
    }

    void files(BinPage& p, const DebugInfo& d) {
        const std::vector<u32> rows = unit_rows(d);
        static constexpr const char* kBy[] = {"the most first", "by name", "as linked"};
        p.line_of(count(rows.size(), "file, ", "files, ") + kBy[sort_[kFiles]], kBinMuted);
        std::string titles = "  " + bin_right("Total", 10) + bin_right("", 7);
        for (size_t i = 0; i < kDebugParts; ++i) titles += bin_right(debug_part(static_cast<DebugPart>(i)), 10);
        p.line_of(titles + bin_right("code", 10) + "  File", kBinName);
        const u64 whole = d.total();
        const auto sizes = [&](const std::array<u64, kDebugParts>& by) {
            u64 n = 0;
            for (const u64 b : by) n += b;
            p.add(bin_right(size_text(n), 10));
            p.add(bin_right(share(n, whole), 7), kBinMuted);
            for (const u64 b : by) p.add(bin_right(b ? size_text(b) : "", 10));
        };
        const size_t shown = std::min(rows.size(), kMost);
        for (size_t n = 0; n < shown; ++n) {
            const u32 i = rows[n];
            const DebugUnit& u = d.units()[i];
            const bool open = open_[kFiles].contains(i);
            p.add(open ? "\xE2\x96\xBE " : "\xE2\x96\xB8 ");
            sizes(u.bytes);
            p.add(bin_right(u.code_size ? size_text(u.code_size) : "", 10), kBinMuted);
            p.add("  " + u.name);
            end(p, {Row::kUnit, i});
            if (open) about(p, d, i);
        }
        more(p, rows.size(), shown);
        if (!filter_.empty()) return;
        const auto rest = [&](const std::array<u64, kDebugParts>& by, const char* what) {
            if (std::ranges::all_of(by, [](u64 b) { return !b; })) return;
            p.add("  "), sizes(by);
            p.line_of(std::string(12, ' ') + what, kBinMuted);
        };
        rest(d.shared(), "used by several files, kept once");
        rest(d.nobody(), "of no one file");
    }

    void about(BinPage& p, const DebugInfo& d, u32 i) {
        const DebugUnit& u = d.units()[i];
        const auto fact = [&](const char* name, const std::string& what) {
            if (what.empty()) return;
            p.add("      " + bin_pad(name, 22), kBinMuted), p.add(what), end(p, {Row::kUnit, i});
        };
        fact("written in", u.language + (u.language.empty() ? "" : ", ") + "DWARF " + std::to_string(u.version));
        fact("compiled by", u.producer);
        fact("in the folder", u.dir);
        fact("the rest is in", u.split);
        size_t kept = 0;
        for (const DebugUnit& t : d.units()) kept += t.types && !t.joined && t.owner == i;
        if (kept) fact("types", std::to_string(kept) + " kept once for all the files that use them, counted here");
        for (const DebugSection& s : d.sections()) {
            u64 n = 0;
            for (const DebugSpan& x : s.spans)
                if (x.unit == i) n += x.size;
            if (n) fact(s.name.c_str(), size_text(n) + " of " + size_text(s.size));
        }
    }

    // ---- Types.

    std::vector<u32> type_rows(const DebugInfo& d) const {
        std::vector<u32> rows;
        for (u32 i = 0; i < d.types().size(); ++i) {
            const DebugType& t = d.types()[i];
            // (A type by another name, and the language's own: when they are asked for.)
            if (t.declared || (t.kind >= DebugType::kTypedef && filter_.empty()) || !mine(d, t.unit) || !bin_has(t.name, filter_)) continue;
            rows.push_back(i);
        }
        if (sort_[kTypes] == 0) std::ranges::stable_sort(rows, std::greater<>(), [&](u32 i) { return d.types()[i].size; });
        if (sort_[kTypes] == 1) std::ranges::stable_sort(rows, {}, [&](u32 i) -> const std::string& { return d.types()[i].name; });
        if (sort_[kTypes] == 2) std::ranges::stable_sort(rows, std::greater<>(), [&](u32 i) { return d.types()[i].copies; });
        return rows;
    }

    void types(BinPage& p, const DebugInfo& d) {
        const std::vector<u32> rows = type_rows(d);
        static constexpr const char* kBy[] = {"biggest first", "by name", "described the most times first"};
        p.line_of(count(rows.size(), "type, ", "types, ") + kBy[sort_[kTypes]] + (filter_.empty() ? std::string(kDot) + "a filter finds typedefs and basic types too" : ""), kBinMuted);
        const size_t shown = std::min(rows.size(), kMost);
        size_t name = 12;
        for (size_t n = 0; n < shown; ++n) name = std::max(name, std::min<size_t>(d.types()[rows[n]].name.size(), 64));
        p.line_of("  " + bin_right("Size", 10) + "  " + bin_pad("Kind", 9) + bin_pad("Name", name + 2) + bin_right("Copies", 7) + "  Source", kBinName);
        for (size_t n = 0; n < shown; ++n) {
            const u32 i = rows[n];
            const DebugType& t = d.types()[i];
            const bool open = open_[kTypes].contains(i);
            p.add(open ? "\xE2\x96\xBE " : "\xE2\x96\xB8 ");
            p.add(bin_right(t.size ? size_text(t.size) : "", 10) + "  "), p.add(bin_pad(debug_kind(t.kind), 9), kBinMuted);
            p.add(bin_pad(t.name, name + 2)), p.add(bin_right(t.copies > 1 ? std::to_string(t.copies) : "", 7) + "  " + from(d, t.unit, t.file, t.line), kBinMuted);
            end(p, {Row::kType, i});
            if (open) members(p, d, i);
        }
        more(p, rows.size(), shown);
    }

    void members(BinPage& p, const DebugInfo& d, u32 i) {
        const DebugType& t = d.types()[i];
        const std::vector<DebugMember> all = d.members(t);
        size_t wide = 4;
        for (const DebugMember& m : all) wide = std::max(wide, std::min<size_t>(m.type.size(), 40));
        u64 lost = 0;  // (in bits)
        for (const DebugMember& m : all) {
            p.add("      ");
            if (m.kind == DebugMember::kEnumerator) {
                p.add(bin_pad(m.name, 34)), p.add(std::to_string(static_cast<i64>(m.at)), kBinFieldA);
            } else if (t.kind == DebugType::kTypedef) {
                p.add("another name of ", kBinMuted), p.add(m.type, kBinFieldA);
            } else {
                const std::string bits = m.bits ? "bit " + std::to_string(m.bit) + (m.bits > 1 ? "\xE2\x80\x93" + std::to_string(m.bit + m.bits - 1) : "") : std::string();
                p.add(bin_pad(m.kind == DebugMember::kStatic ? "static" : "+" + hex_u64(m.at, 2), 9) + bin_right(m.bits ? bits : size_text(m.size), 10) + "  ", kBinMuted);
                if (m.kind == DebugMember::kHole) p.add("nothing uses these", kBinBad), lost += m.bits ? m.bits : m.size * 8;
                else p.add(bin_pad(m.type, wide + 2), kBinFieldA), p.add(m.kind == DebugMember::kBase ? "(what it is made from)" : m.name.empty() ? "(no name)" : m.name, m.kind == DebugMember::kBase || m.name.empty() ? kBinMuted : kBinPlain);
            }
            end(p, {Row::kMember, i, m.of});
        }
        if (all.empty()) p.add("      nothing in it", kBinMuted), end(p, {Row::kMember, i, 0});
        if (lost) p.add("      " + (lost % 8 ? std::to_string(lost) + " bits" : size_text(lost / 8)) + " of " + size_text(t.size) + " used by nothing", kBinMuted), end(p, {Row::kMember, i, 0});
    }

    // ---- Variables and functions.

    template <class List>
    std::vector<u32> placed_rows(const DebugInfo& d, const List& all, const std::vector<u64>& sizes, u32 sort) const {
        std::vector<u32> rows;
        for (u32 i = 0; i < all.size(); ++i)
            if (mine(d, all[i].unit) && bin_has(all[i].name, filter_)) rows.push_back(i);
        if (sort == 0) std::ranges::stable_sort(rows, std::greater<>(), [&](u32 i) { return sizes[i]; });
        if (sort == 1) std::ranges::stable_sort(rows, {}, [&](u32 i) { return all[i].addr; });
        if (sort == 2) std::ranges::stable_sort(rows, {}, [&](u32 i) -> const std::string& { return all[i].name; });
        return rows;
    }
    std::vector<u32> variable_rows(const DebugInfo& d) {
        if (sizes_.size() != d.variables().size())
            for (const DebugVariable& v : d.variables()) sizes_.push_back(d.size_of(v.entry));
        return placed_rows(d, d.variables(), sizes_, sort_[kVariables]);
    }
    std::vector<u32> function_rows(const DebugInfo& d) const {
        std::vector<u64> sizes;
        for (const DebugFunction& f : d.functions()) sizes.push_back(f.size);
        return placed_rows(d, d.functions(), sizes, sort_[kFunctions]);
    }
    static constexpr const char* kPlacedBy[] = {"biggest first", "by address", "by name"};

    void variables(BinPage& p, const DebugInfo& d) {
        const std::vector<u32> rows = variable_rows(d);
        p.line_of(count(rows.size(), "variable with a place of its own, ", "variables with a place of their own, ") + kPlacedBy[sort_[kVariables]] + kDot + "a function's are in the functions", kBinMuted);
        const size_t shown = std::min(rows.size(), kMost);
        size_t name = 12, type = 8, place = 10;
        std::vector<std::string> typed(shown), at(shown);
        for (size_t n = 0; n < shown; ++n) {
            const DebugVariable& v = d.variables()[rows[n]];
            typed[n] = d.type_of(v.entry), at[n] = d.where(v);
            name = std::max(name, std::min<size_t>(v.name.size(), 48)), type = std::max(type, std::min<size_t>(typed[n].size(), 40)), place = std::max(place, std::min<size_t>(at[n].size(), 40));
        }
        p.line_of("  " + bin_pad("Place", place + 2) + bin_right("Size", 10) + "  " + bin_pad("Name", name + 2) + bin_pad("Type", type + 2) + "Source", kBinName);
        for (size_t n = 0; n < shown; ++n) {
            const u32 i = rows[n];
            const DebugVariable& v = d.variables()[i];
            p.add("  " + bin_pad(at[n], place + 2), kBinMuted), p.add(bin_right(sizes_[i] ? size_text(sizes_[i]) : "", 10) + "  " + bin_pad(v.name, name + 2));
            p.add(bin_pad(typed[n], type + 2), kBinFieldA), p.add(from(d, v.unit, v.file, v.line) + (v.exported ? "" : "  static"), kBinMuted);
            end(p, {Row::kVariable, i, v.addr});
        }
        more(p, rows.size(), shown);
    }

    void functions(BinPage& p, const DebugInfo& d) {
        const std::vector<u32> rows = function_rows(d);
        p.line_of(count(rows.size(), "function, ", "functions, ") + kPlacedBy[sort_[kFunctions]], kBinMuted);
        const size_t shown = std::min(rows.size(), kMost);
        size_t name = 12, place = 10;
        for (size_t n = 0; n < shown; ++n) {
            const DebugFunction& f = d.functions()[rows[n]];
            name = std::max(name, std::min<size_t>(f.name.size(), 72)), place = std::max(place, std::min<size_t>(d.place(f.addr).size(), 40));
        }
        p.line_of("  " + bin_pad("Address", place + 2) + bin_right("Size", 10) + "  " + bin_pad("Name", name + 2) + "Source", kBinName);
        for (size_t n = 0; n < shown; ++n) {
            const u32 i = rows[n];
            const DebugFunction& f = d.functions()[i];
            const bool open = open_[kFunctions].contains(i);
            p.add(open ? "\xE2\x96\xBE " : "\xE2\x96\xB8 "), p.add(bin_pad(d.place(f.addr), place + 2), kBinMuted);
            p.add(bin_right(size_text(f.size), 10) + "  " + bin_pad(f.name, name + 2)), p.add(from(d, f.unit, f.file, f.line), kBinMuted);
            end(p, {Row::kFunction, i, f.addr});
            if (open) locals(p, d, i);
        }
        more(p, rows.size(), shown);
    }

    void locals(BinPage& p, const DebugInfo& d, u32 i) {
        const DebugFunction& f = d.functions()[i];
        const std::vector<DebugLocal> all = d.locals(f);
        bool framed = false;
        size_t name = 8, type = 6;
        for (const DebugLocal& l : all) {
            for (const DebugLocal::Place& x : l.places) framed = framed || x.where.find("frame") != std::string::npos;
            if (l.kind != DebugLocal::kInlined) name = std::max(name, std::min<size_t>(l.name.size() + 2 * size_t{l.depth}, 32)), type = std::max(type, std::min<size_t>(l.type.size(), 36));
        }
        if (all.empty()) p.add("      no parameters or variables", kBinMuted), end(p, {Row::kLocal, i, f.addr});
        if (const std::string base = framed ? d.frame(f) : std::string(); !base.empty()) p.add("      frame is " + base, kBinMuted), end(p, {Row::kLocal, i, f.addr});
        static constexpr const char* kWhat[] = {"parameter", "variable", "constant", "inlined"};
        for (const DebugLocal& l : all) {
            const std::string in(size_t{l.depth} * 2, ' ');
            p.add("      "), p.add(bin_pad(kWhat[l.kind], 11), kBinMuted);
            const u64 at = l.places.empty() || l.places[0].always ? f.addr : l.places[0].lo;
            if (l.kind == DebugLocal::kInlined) {
                p.add(in + l.name + "  ", kBinAccent);
                if (!l.places.empty()) p.add(span(d, l.places[0]) + (l.places.size() > 1 ? " and " + std::to_string(l.places.size() - 1) + " more" : ""), kBinMuted);
                if (l.line) p.add("  line " + std::to_string(l.line), kBinMuted);
                end(p, {Row::kLocal, i, at, l.line});
                continue;
            }
            p.add(bin_pad(in + l.name, name + 2)), p.add(bin_pad(l.type, type + 2), kBinFieldA);
            if (l.places.empty()) p.add("optimized out", kBinMuted);
            for (size_t n = 0; n < l.places.size(); ++n) {
                const DebugLocal::Place& x = l.places[n];
                if (n) end(p, {Row::kLocal, i, l.places[n - 1].always ? f.addr : l.places[n - 1].lo, l.line}), p.add(std::string(6 + 11 + name + 2 + type + 2, ' '));
                p.add(x.where);
                if (!x.always) p.add("  " + span(d, x), kBinMuted);
            }
            end(p, {Row::kLocal, i, l.places.empty() || l.places.back().always ? f.addr : l.places.back().lo, l.line});
        }
    }
    static std::string span(const DebugInfo& d, const DebugLocal::Place& x) { return d.place(x.lo) + "\xE2\x80\x93" + d.place(x.hi - 1); }

    // ---- A file's line table.

    static std::string marks(const dwarf::LineRow& r) {
        std::string out;
        const auto mark = [&](bool on, const std::string& word) {
            if (on) out += (out.empty() ? "" : ", ") + word;
        };
        mark(r.flags & dwarf::LineRow::kPrologueEnd, "its prologue is over");
        mark(r.flags & dwarf::LineRow::kEpilogue, "its epilogue starts");
        mark(!(r.flags & dwarf::LineRow::kStatement), "no place to stop");
        mark(r.flags & dwarf::LineRow::kBlock, "a block starts");
        mark(r.discriminator, "path " + std::to_string(r.discriminator));
        return out;
    }

    std::vector<DebugLine> line_rows(const DebugInfo& d) {
        // (None chosen yet: the first that has any.)
        for (u32 i = 0; lines_of_ == ~0u && i < d.units().size(); ++i)
            if (d.units()[i].code_size) lines_of_ = i;
        std::vector<DebugLine> all = d.lines(lines_of_);
        if (!filter_.empty()) std::erase_if(all, [&](const DebugLine& l) { return !bin_has(d.path(lines_of_, l.row.file) + ":" + std::to_string(l.row.line) + " ", filter_); });
        return all;
    }

    void lines(BinPage& p, const DebugInfo& d) {
        const std::vector<DebugLine> all = line_rows(d);
        if (lines_of_ >= d.units().size()) return p.line_of("No file here has code", kBinMuted);
        p.line_of(d.units()[lines_of_].name + ": " + count(all.size(), "row", "rows") + ", as the compiler wrote them" + kDot + "l on another of the files shows its own", kBinMuted);
        const size_t shown = std::min(all.size(), kMost);
        size_t place = 10, at = 8;
        for (size_t n = 0; n < shown; ++n) place = std::max(place, std::min<size_t>(d.place(all[n].row.addr).size(), 40)), at = std::max(at, std::min<size_t>(from(d, lines_of_, all[n].row.file, all[n].row.line).size() + 4, 48));
        p.line_of("  " + bin_pad("Address", place + 2) + bin_right("Size", 8) + "  " + bin_pad("Source", at + 2) + "Marks", kBinName);
        for (size_t n = 0; n < shown; ++n) {
            const dwarf::LineRow& r = all[n].row;
            p.add("  " + bin_pad(d.place(r.addr), place + 2), kBinMuted);
            if (r.flags & dwarf::LineRow::kEnd) {
                p.add(std::string(10, ' ') + "the end of a run of code", kBinMuted), p.end();
                continue;
            }
            p.add(bin_right(all[n].size ? size_text(all[n].size) : "", 8) + "  ");
            p.add(bin_pad(r.line ? from(d, lines_of_, r.file, r.line) + (r.col ? ":" + std::to_string(r.col) : "") : "(of no line)", at + 2)), p.add(marks(r), kBinMuted);
            end(p, {Row::kLine, r.file, r.addr, r.line});
        }
        more(p, all.size(), shown);
    }

    // ---- What a key does on a row.

    void enter(const DebugInfo& d, const Row& r) {
        switch (r.kind) {
            case Row::kUnit:
            case Row::kType:
            case Row::kFunction:
                if (!open_[view_].erase(r.index)) open_[view_].insert(r.index);
                goto_ = r;
                return v_.refresh();
            case Row::kMember: {
                const DebugType* const t = r.at ? d.type_at(r.at) : nullptr;
                if (!t) return v_.host.say("Nothing more is said of that", 0);
                goto_ = {Row::kType, static_cast<u32>(t - d.types().data())};
                open_[kTypes].insert(goto_.index);
                if (!bin_has(t->name, filter_)) filter_.clear();
                if (!mine(d, t->unit)) only_ = ~0u;
                return v_.refresh();
            }
            case Row::kVariable:
            case Row::kLocal:
            case Row::kLine: return to_source(d, r);
            case Row::kNone: return;
        }
    }

    void to_source(const DebugInfo& d, const Row& r) {
        std::string path, name;
        u32 line = 0;
        const auto of = [&](const auto& x) { path = d.path(x.unit, x.file), line = x.line, name = x.name.substr(0, x.name.find('(')); };
        switch (r.kind) {
            case Row::kUnit: path = d.units()[r.index].name, line = 1; break;
            case Row::kType:
            case Row::kMember: of(d.types()[r.index]); break;
            case Row::kVariable: of(d.variables()[r.index]); break;
            case Row::kFunction: of(d.functions()[r.index]); break;
            case Row::kLocal:
                of(d.functions()[r.index]);
                if (r.line) line = r.line;
                break;
            case Row::kLine: path = d.path(lines_of_, r.index), line = r.line; break;
            case Row::kNone: return;
        }
        if (path.empty() || !line) return v_.host.say("The debug information says no line for that", 1);
        if (!v_.host.source(path, line, name)) v_.host.say("It is at " + path + ":" + std::to_string(line) + ", not found here", 1);
    }

    void to_bytes(const DebugInfo& d, const Row& r, bool code) {
        const bool placed = r.kind == Row::kVariable || r.kind == Row::kFunction || r.kind == Row::kLocal || r.kind == Row::kLine;
        if (!placed) return v_.host.say("That has no place in the program: a variable, a function or a line has", 1);
        if (r.kind == Row::kVariable && (code || d.variables()[r.index].thread)) return v_.host.say(d.variables()[r.index].name + (code ? " is no code: x shows its bytes" : " is made anew for each thread: it has no bytes of its own"), 1);
        u64 own = 0;
        const u32 section = d.section_of(r.at, &own);
        const BinFile& f = *v_.file;
        // (The debug information may be of a file apart: the same addresses, the sections by their names.)
        const u32 here = section == ~0u ? ~0u : &d.file() == &f ? section : bin_section_at(f, own);
        if (here == ~0u) return v_.host.say("Nothing of " + v_.name + " is at " + d.place(r.at), 1);
        if (f.sections[here].bytes.empty()) return v_.host.say(f.sections[here].name + " has no bytes in the file: it is zeroed when the program starts", 1);
        const u64 size = r.kind == Row::kVariable ? sizes_[r.index] : r.kind == Row::kFunction ? d.functions()[r.index].size : 1;
        // (An object's sections are all at one address: the symbol says which.)
        for (u32 i = 0; i < f.symbols.size(); ++i)
            if (const BinSymbol& s = f.symbols[i]; s.section == here && s.addr == own && s.size && !s.needed) return v_.show(code ? "Instructions" : "Hex", {BinGoal::kSymbol, i, 0, 0});
        v_.show(code ? "Instructions" : "Hex", {BinGoal::kRange, here, own, size});
    }

    void as_table(const DebugInfo& d) {
        std::string t;
        const auto cells = [&](std::initializer_list<std::string> row) {
            bool first = true;
            for (const std::string& c : row) t += (first ? "" : "\t") + bin_cell(c), first = false;
            t += "\n";
        };
        const auto at = [&](u32 unit, u32 file, u32 line) { return d.path(unit, file) + (line ? ":" + std::to_string(line) : ""); };
        const auto s = [](u64 n) { return std::to_string(n); };
        switch (view_) {
            case kFiles: {
                cells({"File", "Total", "Entries", "Lines", "Names", "Places", "Other", "Code", "DWARF", "Language", "Compiler"});
                for (const u32 i : unit_rows(d)) {
                    const DebugUnit& u = d.units()[i];
                    cells({u.name, s(u.total()), s(u.bytes[0]), s(u.bytes[1]), s(u.bytes[2]), s(u.bytes[3]), s(u.bytes[4]), s(u.code_size), s(u.version), u.language, u.producer});
                }
                const auto rest = [&](const char* what, const std::array<u64, kDebugParts>& b) { cells({what, s(b[0] + b[1] + b[2] + b[3] + b[4]), s(b[0]), s(b[1]), s(b[2]), s(b[3]), s(b[4]), "", "", "", ""}); };
                if (filter_.empty()) rest("(used by several files)", d.shared()), rest("(of no one file)", d.nobody());
                break;
            }
            case kTypes:
                cells({"Name", "Kind", "Size", "Copies", "Source"});
                for (const u32 i : type_rows(d))
                    if (const DebugType& x = d.types()[i]; true) cells({x.name, debug_kind(x.kind), s(x.size), s(x.copies), at(x.unit, x.file, x.line)});
                break;
            case kVariables:
                cells({"Name", "Type", "Place", "Size", "Seen by", "Source"});
                for (const u32 i : variable_rows(d))
                    if (const DebugVariable& x = d.variables()[i]; true) cells({x.name, d.type_of(x.entry), d.where(x), s(sizes_[i]), x.exported ? "all" : "its file", at(x.unit, x.file, x.line)});
                break;
            case kFunctions:
                cells({"Name", "Address", "Size", "Source"});
                for (const u32 i : function_rows(d))
                    if (const DebugFunction& x = d.functions()[i]; true) cells({x.name, d.place(x.addr), s(x.size), at(x.unit, x.file, x.line)});
                break;
            default:
                cells({"Address", "Size", "File", "Line", "Column", "Marks"});
                for (const DebugLine& l : line_rows(d))
                    if (!(l.row.flags & dwarf::LineRow::kEnd)) cells({d.place(l.row.addr), s(l.size), d.path(lines_of_, l.row.file), s(l.row.line), s(l.row.col), marks(l.row)});
                break;
        }
        v_.host.table(v_.name + " " + kViews[view_], std::move(t));
    }

    u32 view_ = kFiles;
    u32 sort_[kCount] = {};
    std::string filter_;
    std::set<u32> open_[kCount];
    u32 only_ = ~0u, lines_of_ = ~0u;       // (units)
    std::string only_name_, lines_name_;    // (the same, of the file as it was read before)
    std::vector<u64> sizes_;                // (the variables')
    std::vector<Row> rows_;
    Row goto_;
    bool asked_ = false, filling_ = false;
};

}  // namespace

std::unique_ptr<BinTab> bin_tab_debug(BinView& v) { return std::make_unique<Debug>(v); }

}  // namespace blit

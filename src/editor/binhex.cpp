// The binary inspector's Hex tab (bininspect.hpp): a section's bytes at
// their addresses, a range of memory's, or the whole file's, with the
// symbols that start in each row; and a C struct laid over them, its
// fields coloured in the rows and listed with their values.
#include <algorithm>

#include "amount.hpp"
#include "bininspect.hpp"
#include "bytevalues.hpp"
#include "calc.hpp"
#include "fwimage.hpp"
#include "hexfind.hpp"
#include "hexrows.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u64 kWindow = u64{64} << 10;  // (shown at once: 4096 rows)

class Hex : public BinTab {
public:
    explicit Hex(BinView& v) : BinTab(v) {
        // (The first section with bytes: its code, where it has some.)
        const std::vector<BinSection>& all = v_.file->sections;
        for (u32 i = 0; i < all.size() && section_ == ~0u; ++i)
            if (all[i].use == BinSection::kCode && !all[i].bytes.empty()) section_ = i;
        for (u32 i = 0; i < all.size() && section_ == ~0u; ++i)
            if (!all[i].bytes.empty()) section_ = i;
        whole_ = section_ == ~0u;
    }

    std::string keys() const override {
        return "n p the next, the one before \xC2\xB7 a an address \xC2\xB7 f finds bytes, . , the next, the one before \xC2\xB7 w " + std::string(whole_ ? "a section" : "the whole file") +
               " \xC2\xB7 o lays a struct" + (laid_.fields.empty() ? "" : ", u takes it off") + " \xC2\xB7 ~ swaps the byte order \xC2\xB7 d instructions \xC2\xB7 e edits the file's bytes";
    }

    void show(const BinGoal& g) override {
        const BinFile& f = *v_.file;
        if (g.what == BinGoal::kNothing) return;
        from_ = 0, want_ = ~0ull, mark_ = 0;
        const u32 was = section_;
        whole_ = false, run_ = {}, run_bytes_ = {};
        switch (g.what) {
            case BinGoal::kNothing:
            case BinGoal::kPiece: break;
            case BinGoal::kWhole:
                if (!f.bytes) break;
                whole_ = true, at(g.addr, g.len);
                break;
            case BinGoal::kSection:
                if (g.index >= f.sections.size() || f.sections[g.index].bytes.empty()) break;
                section_ = g.index;
                break;
            case BinGoal::kSymbol: {
                if (g.index >= f.symbols.size() || f.symbols[g.index].section >= f.sections.size()) break;
                const BinSymbol& s = f.symbols[g.index];
                section_ = s.section, at(s.addr - f.sections[s.section].addr, s.size);
                break;
            }
            case BinGoal::kRange:
                if (!range(g.addr, std::max<u64>(g.len, 1), was)) v_.host.say("Nothing in " + v_.name + " has bytes at " + bin_hex(g.addr), 1);
                break;
        }
        if (in_section() && section_ == ~0u) whole_ = true;  // (it has none)
    }

    void carry(const BinTab& tab) override {
        const auto& was = static_cast<const Hex&>(tab);
        if (was.bytes().empty()) return;
        last_ = was.last_, last_find_ = was.last_find_, find_ = was.find_;
        if (was.whole_) show({BinGoal::kWhole, 0, was.from_, 0});
        else if (const u32 in = was.in_section() ? bin_same_section(*was.v_.file, was.section_, *v_.file) : ~0u; in != ~0u) show({BinGoal::kSection, in, 0, 0}), from_ = was.from_;
        else show({BinGoal::kRange, 0, was.base() + was.from_, 1});
        mark_ = 0, want_ = ~0ull;  // (the cursor stays on its line)
        if (bytes().size() > was.laid_at_ && base() == was.base()) laid_ = was.laid_, laid_at_ = was.laid_at_;
        big_ = was.big_;
    }

    void fill(BinPage& p) override {
        const BinFile& f = *v_.file;
        const std::string_view all = bytes();
        const u64 base = this->base();
        bin_strip(f, &p, in_section() ? section_ : BinPage::kNoRef);
        from_ = std::min<u64>(from_, all.empty() ? 0 : (all.size() - 1) / 16 * 16);
        const u64 len = std::min<u64>(kWindow, all.size() - from_);
        p.add(whole_ ? "The whole file" : in_section() ? bin_section_name(f, f.sections[section_]) : run_.name, kBinAccent);
        p.add("  " + (all.empty() ? std::string("no bytes") : bin_span(base, all.size())) + "  " + size_text(all.size()));
        if (in_section() && !all.empty()) p.add(std::string("  ") + bin_use(f.sections[section_].use), kBinMuted);
        if (len < all.size()) p.add("  shown: " + bin_span(base + from_, len) + " (n the next, p the one before)", kBinMuted);
        p.end();
        if (!laid_.fields.empty()) fields(p, all, base);
        p.end();
        first_row_ = p.lines();
        // (The symbols that start in the window, by address.)
        const std::vector<BinSymbol>& syms = f.symbols;
        const auto end = std::ranges::partition_point(syms, [](const BinSymbol& s) { return !s.needed; });
        auto next = whole_ ? end : std::ranges::lower_bound(syms.begin(), end, base + from_, {}, &BinSymbol::addr);
        std::vector<u8> style;
        for (u64 row = from_; row < from_ + len; row += 16) {
            const std::string_view in = all.substr(static_cast<size_t>(row), 16);
            const std::string text = hex_row(in, base + row);
            const size_t wide = text.find(' ') - 8;  // (an address past 32 bits is longer, and moves the rest)
            const size_t bar = text.find('|');
            style.assign(text.size(), kBinPlain);
            std::fill_n(style.begin(), static_cast<std::ptrdiff_t>(8 + wide), static_cast<u8>(kBinMuted));
            auto tint = [&](u64 a, u64 n, u8 st) {
                for (u64 b = std::max(a, row); b < std::min(a + n, row + in.size()); ++b) {
                    const size_t i = static_cast<size_t>(b - row), c = wide + hex_column(i);
                    style[c] = style[c + 1] = style[bar + 1 + i] = st;
                    if (b + 1 < std::min(a + n, row + in.size())) std::fill(style.begin() + static_cast<std::ptrdiff_t>(c), style.begin() + static_cast<std::ptrdiff_t>(wide + hex_column(i + 1)), st);
                }
            };
            if (mark_) tint(want_mark_, mark_, kBinAccent);
            std::string said;
            if (!laid_.fields.empty()) {
                const StructRow over = struct_row(laid_, under(all), static_cast<i64>(row) - static_cast<i64>(laid_at_), static_cast<u32>(in.size()));
                for (const StructRow::Run& r : over.runs) tint(row + r.from, r.to - r.from, r.field % 2 ? kBinFieldB : kBinFieldA);
                for (const auto& note : over.notes) said += "  " + note.second;
            }
            for (size_t i = 0; i < text.size();) {
                size_t j = i + 1;
                while (j < text.size() && style[j] == style[i]) ++j;
                p.add(std::string_view(text).substr(i, j - i), style[i]);
                i = j;
            }
            int named = 0;
            for (; next != end && next->addr < base + row + 16; ++next)
                if ((!in_section() || next->section == section_) && next->section != ~0u && ++named <= 3 && said.empty())
                    p.add((named == 1 ? "  " : ", ") + std::string(f.name_of(static_cast<size_t>(next - syms.begin()))), kBinMuted);
            p.add(said, kBinAccent);
            p.end(static_cast<u32>(row / 16));
            if (want_ != ~0ull && want_ >= row && want_ < row + 16) p.line = p.lines() - 1, p.col = static_cast<u32>(wide + hex_column(static_cast<size_t>(want_ - row)));
        }
        want_ = ~0ull;
        if (!len) p.line_of("  nothing in the file", kBinMuted);
    }

    bool key(const BinKey& k) override {
        const BinFile& f = *v_.file;
        if (k.key == '~') {
            big_ = laid_.big_endian = !big_;
            want_ = byte_at(k.line, k.col);
            return v_.refresh(), true;
        }
        if (k.shift) return false;
        switch (k.key) {
            case 'n':
            case 'p': return step(k.key == 'n' ? 1 : -1), true;
            case 'w':
                if (!f.bytes) return v_.host.say("What was read back from a board has no file", 1), true;
                if (whole_ && section_ == ~0u) return v_.host.say(v_.name + " has no sections", 1), true;
                whole_ = !whole_, run_ = {}, from_ = 0, mark_ = 0;
                return take_off(), v_.refresh(BinView::kHead), true;
            case 'a':
                v_.host.ask(whole_ ? "Go to the byte at (0x40 or 64)" : "Go to the address, or a symbol", {}, [this](const std::string& typed) {
                    if (!typed.empty()) go(typed);
                });
                return true;
            case '.':
            case ',':
                if (!find_.bytes.empty()) {
                    if (const std::string why = found(k, k.key == ',', false); !why.empty()) v_.host.say(why, 1);
                    return true;
                }
                [[fallthrough]];  // (nothing to find again: asked for)
            case 'f':
                v_.host.ask("Find bytes (7f 45 ?? 46, or \"text\")", last_find_, [this, k](const std::string& typed) -> std::string {
                    if (typed.empty()) return {};
                    HexPattern p;
                    std::string why;
                    if (!hex_pattern_parse(typed, &p, &why)) return "Find bytes: " + why;
                    last_find_ = typed, find_ = std::move(p);
                    return found(k, false, true);
                });
                return true;
            case 'o':
                v_.host.ask("Struct (its name, or struct { u32 magic; u16 ver; }; after it: big, 32, 64)", last_, [this, line = k.line, col = k.col](const std::string& typed) {
                    if (!typed.empty()) lay(typed, line, col);
                });
                return true;
            case 'u': return lay({}, k.line, k.col);
            case 'd':
                if (whole_) return v_.host.say("The instructions of a section: w shows one", 1), true;
                v_.show("Instructions", {BinGoal::kRange, section_, base() + byte_at(k.line, k.col), 0});
                return true;
            case 'e': {
                const u64 byte = byte_at(k.line, k.col), at = whole_ ? byte : in_section() ? bin_file_offset(f, f.sections[section_], byte) : in_file(byte);
                if (v_.path.empty()) v_.host.say(v_.name + " is no file of its own to edit", 1);
                else if (at == ~0ull) v_.host.say("These bytes are not in the file as they are here (it packs them, or writes them as text)", 1);
                else v_.host.edit_bytes(at);
                return true;
            }
            default: return false;
        }
    }

    void block(u32 ref) override {
        show({BinGoal::kSection, ref, 0, 0});
        take_off();
        v_.refresh(BinView::kHead);
    }

    // "Go to an offset…", and `a`: a number (from the section's start with
    // a + before it), or a symbol's name.
    bool go(const std::string& where) {
        std::string_view w = str_trim(where);
        const bool from_start = w.starts_with('+');
        if (from_start) w.remove_prefix(1);
        const std::string digits(w);
        const BinFile& f = *v_.file;
        CalcValue v;
        std::string why;
        const bool number = calc_eval(w, &v, &why) && !v.is_float && v.i >= 0;  // (0x40, 1024 + 16)
        const u64 n = number ? static_cast<u64>(v.i) : 0;
        if (!number) {
            const std::string called = digits + "(";  // (a C++ function, by its name alone)
            for (u32 i = 0; i < f.symbols.size(); ++i)
                if (!f.symbols[i].needed && (f.symbols[i].name == digits || f.name_of(i) == digits || f.name_of(i).starts_with(called))) return v_.show("Hex", {BinGoal::kSymbol, i, 0, 0}), true;
            return v_.host.ask_again()("No symbol " + digits + " in " + v_.name + ", and it is no number"), true;
        }
        if (whole_ || from_start) {
            if (n >= bytes().size()) return v_.host.ask_again()("It has " + std::to_string(bytes().size()) + " bytes"), true;
            at(n, 1);
            return v_.refresh(), true;
        }
        v_.show("Hex", {BinGoal::kRange, 0, n, 1});
        return true;
    }

    // The bytes asked for, from the one under the cursor (or, again, after
    // it or before it) in the section or the file on show.
    // (Why there are none, where the bytes are only now typed.)
    std::string found(const BinKey& k, bool back, bool fresh) {
        const std::string_view in = bytes();
        const u64 here = byte_at(k.line, k.col);
        bool around = false;
        const bool on_it = mark_ == find_.bytes.size() && want_mark_ == here;
        u64 to = fresh && !on_it ? hex_pattern_find(in, find_, here) : ~0ull;
        if (to == ~0ull) to = hex_pattern_next(in, find_, here, back, &around);
        if (to == ~0ull) return "Not found in " + (whole_ ? std::string("the file") : "these bytes (w shows the whole file)") + ": " + last_find_;
        at(to, find_.bytes.size());
        v_.refresh();
        v_.host.say("Found at " + bin_hex(base() + to) + (!around ? "" : back ? " (searched on from the end)" : " (searched on from the start)"));
        return {};
    }

    // A struct laid from the byte under the cursor ("": taken off).
    bool lay(const std::string& spec, u32 line, u32 col) {
        const u64 keep = byte_at(line, col);
        if (spec.empty()) {
            take_off();
        } else {
            last_ = spec;
            v_.host.layout(spec, [this, refuse = v_.host.ask_again(), keep, whole = whole_, section = section_, from = run_.addr](const StructLayout* s, const std::string& why) {
                if (!s) return refuse(why);
                if (whole_ != whole || section_ != section || run_.addr != from) return;  // (other bytes are on show by now)
                laid_ = *s, laid_at_ = keep, big_ = s->big_endian;
                want_ = keep;
                v_.refresh();
            });
            return true;
        }
        want_ = keep;
        v_.refresh();
        return true;
    }

    bool bytes_at(u32 line, u32 col, BytesHere* out, bool* on) const override {
        const std::string_view all = bytes();
        if (line < first_row_ || from_ + (u64{line} - first_row_) * 16 >= all.size()) return false;
        const u64 row = from_ + (u64{line} - first_row_) * 16, byte = byte_at(line, col);
        const std::string text = hex_row(all.substr(static_cast<size_t>(row), 16), base() + row);
        const size_t wide = text.find(' ') - 8, bar = text.find('|'), i = static_cast<size_t>(byte - row);
        *on = col == bar + 1 + i || (col >= wide + hex_column(i) && col < wide + hex_column(i) + 2);
        *out = {std::string(all.substr(static_cast<size_t>(byte), 8)), base() + byte, big_, !laid_.fields.empty()};
        return true;
    }

private:
    // The bytes from the struct's first one on.
    std::string_view under(std::string_view all) const { return all.substr(static_cast<size_t>(std::min<u64>(laid_at_, all.size()))); }
    bool in_section() const { return !whole_ && !run_.size; }
    std::string_view bytes() const {
        if (whole_) return v_.file->bytes ? std::string_view(*v_.file->bytes) : std::string_view();
        return in_section() ? v_.file->sections[section_].bytes : run_.bytes;
    }
    u64 base() const { return whole_ ? 0 : in_section() ? v_.file->sections[section_].addr : run_.addr; }

    // A range of memory: in the section that has it all, else the segment
    // (its headers, several sections), else what a flasher writes there
    // (where it is stored, not where it runs).
    bool range(u64 addr, u64 len, u32 prefer) {
        const BinFile& f = *v_.file;
        const auto has = [&](u64 from, std::string_view bytes) { return addr >= from && addr - from < bytes.size() && len <= bytes.size() - (addr - from); };
        const u32 in = bin_section_at(f, addr, prefer);
        if (in != ~0u && has(f.sections[in].addr, f.sections[in].bytes)) return section_ = in, at(addr - f.sections[in].addr, len), true;
        for (const BinSegment& s : f.segments)
            if (has(s.addr, s.bytes)) return run_ = s, at(addr - s.addr, len), true;
        if (f.loaded() <= u64{64} << 20)
            for (FwRange& r : bin_image(f).ranges)
                if (has(r.addr, r.bytes)) {
                    run_bytes_ = std::make_shared<const std::string>(std::move(r.bytes));
                    run_.name = "Written to memory", run_.addr = r.addr, run_.size = run_bytes_->size(), run_.bytes = *run_bytes_;
                    return at(addr - r.addr, len), true;
                }
        if (in == ~0u || f.sections[in].bytes.empty()) return false;
        return section_ = in, at(addr - f.sections[in].addr, len), true;  // (as much of it as the section has)
    }

    // A segment's byte in the file (~0: what a flasher writes is a copy).
    u64 in_file(u64 byte) const {
        const std::string_view all = v_.file->bytes ? std::string_view(*v_.file->bytes) : std::string_view();
        if (run_bytes_ || run_.bytes.data() < all.data() || run_.bytes.data() >= all.data() + all.size()) return ~0ull;
        return static_cast<u64>(run_.bytes.data() - all.data()) + byte;
    }

    void at(u64 byte, u64 len) {
        from_ = byte / kWindow * kWindow;
        want_ = want_mark_ = byte, mark_ = len;
    }

    void take_off() { laid_ = {}; }

    // The window after this one or before it, then the section's neighbour.
    void step(int by) {
        const std::vector<BinSection>& all = v_.file->sections;
        mark_ = 0;
        if (by > 0 ? from_ + kWindow < bytes().size() : from_ >= kWindow) {
            from_ = by > 0 ? from_ + kWindow : from_ - kWindow;
            return v_.refresh(BinView::kHead);
        }
        if (whole_) return v_.host.say(by > 0 ? "The end of the file" : "The start of the file");
        if (!in_section()) return v_.host.say(by > 0 ? "The range's end" : "The range's start");
        for (i64 i = static_cast<i64>(section_) + by; i >= 0 && i < static_cast<i64>(all.size()); i += by) {
            if (all[static_cast<size_t>(i)].bytes.empty()) continue;
            section_ = static_cast<u32>(i), from_ = 0;
            take_off();
            return v_.refresh(BinView::kHead);
        }
        v_.host.say(by > 0 ? "The last section" : "The first section");
    }

    // The byte a place on the page is (the nearest there is).
    u64 byte_at(u32 line, u32 col) const {
        const u64 n = bytes().size();
        if (!n) return 0;
        if (line < first_row_) return from_;
        const u64 row = from_ + (u64{line} - first_row_) * 16;
        const size_t digits = bin_hex(base() + row).size() - 2;
        const size_t wide = digits - 8;
        size_t i = 0;
        while (i < 15 && col >= wide + hex_column(i + 1)) ++i;
        const size_t bar = wide + hex_column(15) + 4;
        if (col > bar) i = std::min<size_t>(col - bar - 1, 15);
        return std::min(row + i, n - 1);
    }

    void fields(BinPage& p, std::string_view all, u64 base) const {
        p.line_of(struct_title(laid_, "at " + bin_hex(base + laid_at_)), kBinName);
        for (const StructLine& l : struct_lines(laid_, under(all))) {
            const bool padding = l.field < 0;
            p.add("  " + l.at + l.type, kBinMuted);
            p.add(l.name, padding ? kBinMuted : l.field % 2 ? kBinFieldB : kBinFieldA);
            p.add(l.value, padding ? kBinMuted : kBinPlain);
            p.end();
        }
    }

    bool whole_ = false;
    BinSegment run_;  // (a range that is no section's; size 0: none)
    std::shared_ptr<const std::string> run_bytes_;
    u32 section_ = ~0u;
    u64 from_ = 0;                          // the window's first byte
    u64 want_ = ~0ull;                      // the byte the cursor goes to
    u64 want_mark_ = 0, mark_ = 0;          // what was asked for, coloured
    u32 first_row_ = 0;
    StructLayout laid_;
    bool big_ = false;  // (the order the bytes are read in, the struct's fields too)
    u64 laid_at_ = 0;
    std::string last_find_;  // ("Find bytes": as typed last, and its pattern)
    HexPattern find_;
    std::string last_;
};

}  // namespace

std::unique_ptr<BinTab> bin_tab_hex(BinView& v) { return std::make_unique<Hex>(v); }

}  // namespace blit

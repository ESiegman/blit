// The binary inspector's Checksums tab (bininspect.hpp): what a file has
// stored of its own, checked, and those found by looking (checksum.hpp),
// then every CRC, sum and hash of the file or of a range chosen, one of
// them picked out by a value pasted in.
#include <algorithm>
#include <charconv>

#include "amount.hpp"
#include "bininspect.hpp"
#include "checksum.hpp"
#include "fwimage.hpp"
#include "sizemap.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u32 kStoredRef = 1000;  // (a line's number: below it a kind's, from it a stored one's)

class Checksums : public BinTab {
public:
    using BinTab::BinTab;

    std::string keys() const override {
        return "a a range \xC2\xB7 w " + std::string(range_.is == Range::kFlashed ? "the file" : "the image as flashed") + " \xC2\xB7 v finds a value you paste \xC2\xB7 Enter the bytes of one stored \xC2\xB7 T as a table";
    }

    void show(const BinGoal& g) override {
        const BinFile& f = *v_.file;
        Range r;
        switch (g.what) {
            case BinGoal::kNothing: return;
            case BinGoal::kWhole: break;
            case BinGoal::kSection:
                if (g.index >= f.sections.size() || f.sections[g.index].bytes.empty()) return;
                r.is = Range::kView, r.name = bin_section_name(f, f.sections[g.index]), r.view = f.sections[g.index].bytes, r.addr = f.sections[g.index].addr;
                break;
            case BinGoal::kSymbol:
                if (g.index >= f.symbols.size() || v_.bytes_of(f.symbols[g.index]).empty()) return v_.host.say("It has no bytes in the file", 1);
                r.is = Range::kView, r.name = f.name_of(g.index), r.view = v_.bytes_of(f.symbols[g.index]), r.addr = f.symbols[g.index].addr;
                break;
            case BinGoal::kRange: {
                const std::string why = addresses(g.addr, g.len, &r);
                if (!why.empty()) return v_.host.say(why, 1);
                break;
            }
            case BinGoal::kPiece: {
                const std::vector<BinPiece> pieces = bin_pieces(f);
                if (g.index >= pieces.size() || g.addr > pieces[g.index].bytes.size()) return;
                r.is = Range::kView, r.view = pieces[g.index].bytes.substr(static_cast<size_t>(g.addr), static_cast<size_t>(g.len)), r.addr = pieces[g.index].addr + g.addr;
                r.name = bin_span(r.addr, r.view.size());
                break;
            }
        }
        range_ = r, asked_ = false;
    }

    void fill(BinPage& p) override {
        if (!stored_asked_) read_stored();
        if (!asked_) work();
        p.add(range_.name.empty() ? "The whole file" : range_.name, kBinAccent);
        const std::string_view b = bytes();
        p.line_of("  " + (range_.is == Range::kView ? bin_span(range_.addr, b.size()) + "  " : "") + size_text(b.size()) + (range_.is == Range::kFlashed && filled_ ? "  " + size_text(filled_) + " of gaps filled with 0xFF" : ""), kBinMuted);
        if (!typed_.empty()) {
            const std::vector<const CheckKind*> is = matches();
            p.add("  " + typed_text_, kBinName);
            if (values_.empty()) p.add("  working\xE2\x80\xA6", kBinMuted);
            else if (is.empty()) p.add("  is none of these, whichever end comes first", kBinBad);
            else
                for (const CheckKind* k : is) p.add(std::string(k == is[0] ? "  is its " : ", and its ") + k->name, kBinAdded);
            p.end();
        }
        p.end();

        const size_t bad = static_cast<size_t>(std::ranges::count(stored_, StoredCheck::kBad, &StoredCheck::says));
        p.add("Stored in the file", kBinName);
        if (stored_busy_) p.add("  looking\xE2\x80\xA6", kBinMuted);
        else if (stored_.empty()) p.add("  none that its format, or an image in it, says where to find", kBinMuted);
        else p.add("  " + std::to_string(stored_.size()) + (bad ? ", " + std::to_string(bad) + " wrong" : ", all right"), bad ? kBinBad : kBinMuted);
        p.end();
        for (u32 i = 0; i < stored_.size(); ++i) line(p, stored_[i], kStoredRef + i, false);
        p.end();
        p.add("Found by looking", kBinName);
        const std::vector<StoredCheck> found = unsaid();
        p.line_of(search_busy_ ? "  for a CRC, a sum or a hash of these bytes\xE2\x80\xA6" : found.empty() ? "  no CRC, sum or hash of these bytes, or of the first or the last of them, is in the file" : "  " + std::to_string(found.size()) + ", of these bytes or the first or the last of them", kBinMuted);
        for (u32 i = 0; i < found.size(); ++i) line(p, found[i], kStoredRef + static_cast<u32>(stored_.size()) + i, true);
        p.end();
        p.add("Of these bytes", kBinName);
        if (values_.empty()) p.add("  working\xE2\x80\xA6", kBinMuted);
        p.end();
        const std::vector<const CheckKind*> is_typed = matches();
        for (u32 i = 0; i < values_.size(); ++i) {
            const CheckKind& k = check_kinds()[i];
            if (i && k.is != check_kinds()[i - 1].is) p.end();
            const bool is = std::ranges::count(is_typed, &k) > 0;
            p.add("  " + bin_pad(k.name, 26), is ? kBinAdded : kBinPlain);
            p.add(bin_pad(values_[i].empty() ? "needs whole 32-bit words" : check_text(k, values_[i]), k.is == CheckKind::kHash ? 0 : 26), values_[i].empty() ? kBinMuted : is ? kBinAdded : kBinPlain);
            if (k.is != CheckKind::kHash) p.add(k.used, kBinMuted);
            p.end(i);
        }
    }

    bool key(const BinKey& k) override {
        if (k.key == 't' && k.shift) return table(), true;
        if (k.shift) return false;
        if (k.key == 'a') {
            v_.host.ask("Checksums of: a section, a symbol, FROM..TO or FROM+LENGTH (addresses; with @ before, places in the file; nothing: all of it)", range_.typed, [this](const std::string& t) { return choose(t); });
            return true;
        }
        if (k.key == 'w') {
            if (range_.is == Range::kFlashed) return show({BinGoal::kWhole, 0, 0, 0}), v_.refresh(BinView::kHead), true;
            if (flashed()) v_.refresh(BinView::kHead);
            return true;
        }
        if (k.key == 'v') {
            v_.host.ask("Which of these is (a value as hex, or a line of a checksum file; nothing: none)", typed_text_, [this](const std::string& t) -> std::string {
                const std::string text(str_trim(t));
                const auto value = check_typed(t);
                if (value.empty() && !text.empty()) return text + " is not a value in hex";
                typed_ = value, typed_text_ = text;
                v_.refresh(BinView::kHead);
                return {};
            });
            return true;
        }
        if (k.key != BinKey::kEnter) return false;
        const std::vector<StoredCheck> found = unsaid();
        const size_t at = k.ref == BinPage::kNoRef || k.ref < kStoredRef ? ~size_t{0} : k.ref - kStoredRef;
        if (at >= stored_.size() + found.size()) return true;
        const StoredCheck& c = at < stored_.size() ? stored_[at] : found[at - stored_.size()];
        const bool ours = at < stored_.size() || inside_;
        if (whole_view() && ours) v_.show("Hex", {BinGoal::kWhole, 0, c.at, std::max<u64>(c.size, 1)});
        else v_.show("Hex", {BinGoal::kRange, 0, ours ? address(c.at) : found_at(c.at), std::max<u64>(c.size, 1)});
        return true;
    }

    void carry(const BinTab& tab) override {
        const auto& was = static_cast<const Checksums&>(tab);
        typed_ = was.typed_, typed_text_ = was.typed_text_;
        if (was.range_.is == Range::kFlashed) flashed();
        else if (!was.range_.typed.empty()) (void)choose(was.range_.typed, true);
        else if (const u32 s = section_named(was.range_.name); s != ~0u) show({BinGoal::kSection, s, 0, 0});
    }

private:
    struct Range {
        enum Is : u8 { kFile, kView, kFlashed } is = kFile;
        std::string name, typed;
        std::string_view view;  // (into the file, or `flash_`)
        u64 addr = 0;
    };

    // The bytes that stored values are looked for in: the file, or, of one
    // written as text or in blocks, what it holds, one range after another.
    std::string_view all() {
        const std::vector<BinPiece> pieces = bin_pieces(*v_.file);
        if (pieces.size() == 1) return pieces[0].bytes;
        if (joined_.empty())
            for (const BinPiece& p : pieces) joined_ += p.bytes;
        return joined_;
    }
    bool whole_view() const { return v_.file->bytes && bin_pieces(*v_.file)[0].name.empty(); }
    // Where a byte of all() is in memory.
    u64 address(u64 at) const {
        for (const BinPiece& p : bin_pieces(*v_.file)) {
            if (at < p.bytes.size()) return p.addr + at;
            at -= p.bytes.size();
        }
        return at;
    }
    // And one found in the range, which may be none of the file's own (a
    // section unpacked, an image as flashed).
    u64 found_at(u64 at) const { return inside_ ? address(at) : range_.addr + at; }
    std::string_view bytes() { return range_.is == Range::kFile ? all() : range_.is == Range::kFlashed ? std::string_view(*flash_) : range_.view; }

    u32 section_named(const std::string& name) const {
        const BinFile& f = *v_.file;
        for (u32 i = 0; i < f.sections.size(); ++i)
            if (!name.empty() && !f.sections[i].bytes.empty() && (f.sections[i].name == name || bin_section_name(f, f.sections[i]) == name)) return i;
        return ~0u;
    }

    // Addresses in one section ("" is right, else why not).
    std::string addresses(u64 addr, u64 len, Range* r) const {
        const BinFile& f = *v_.file;
        const u32 s = bin_section_at(f, addr);
        if (s == ~0u || addr - f.sections[s].addr >= f.sections[s].bytes.size()) return "Nothing in " + v_.name + " has bytes at " + bin_hex(addr);
        const BinSection& in = f.sections[s];
        if (len > in.bytes.size() - (addr - in.addr)) return bin_span(addr, len) + " runs past the end of " + in.name + " (w: the image as flashed, whole)";
        r->is = Range::kView, r->view = in.bytes.substr(static_cast<size_t>(addr - in.addr), static_cast<size_t>(len)), r->addr = addr;
        r->name = bin_span(addr, len);
        return {};
    }

    // (Why what is typed is no range of it, and nothing changed.)
    std::string choose(const std::string& typed, bool quiet = false) {
        const std::string t(str_trim(typed));
        const BinFile& f = *v_.file;
        const auto done = [&] {
            range_.typed = t;
            if (!quiet) v_.refresh(BinView::kHead);
            return std::string();
        };
        if (t.empty()) return show({BinGoal::kWhole, 0, 0, 0}), done();
        if (const u32 s = section_named(t); s != ~0u) return show({BinGoal::kSection, s, 0, 0}), done();
        for (u32 i = 0; i < f.symbols.size(); ++i)
            if (!f.symbols[i].needed && f.symbols[i].size && (f.symbols[i].name == t || f.name_of(i) == t)) return show({BinGoal::kSymbol, i, 0, 0}), done();
        std::string_view s = t;
        const bool places = s.starts_with('@');
        if (places) s.remove_prefix(1);
        const size_t dots = s.find(".."), plus = s.find('+');
        u64 from = 0, to = 0;
        const auto number = [](std::string_view n, u64* v) {
            n = str_trim(n, " @");
            const bool hex = n.starts_with("0x") || n.starts_with("0X");
            if (hex) n.remove_prefix(2);
            const auto r = std::from_chars(n.data(), n.data() + n.size(), *v, hex ? 16 : 10);
            return !n.empty() && r.ec == std::errc() && r.ptr == n.data() + n.size();
        };
        const size_t cut = dots != std::string_view::npos ? dots : plus;
        if (cut == std::string_view::npos || !number(s.substr(0, cut), &from) || !number(s.substr(cut + (cut == dots ? 2 : 1)), &to)) return "No section or symbol is called " + t + ", and it is no range (0x100..0x1ff, 0x100+256)";
        if (cut == dots && to < from) return "A range ends after it starts: " + t;
        const u64 len = cut == dots ? to - from + 1 : to;
        if (!len || from + len < from) return "A range has at least one byte: " + t;
        Range r;
        if (places) {
            const std::string_view b = whole_view() ? std::string_view(*f.bytes) : all();
            if (from >= b.size() || len > b.size() - from) return t + " runs past the end of the file, " + hex_u64(b.size()) + " bytes long";
            r.is = Range::kView, r.view = b.substr(static_cast<size_t>(from), static_cast<size_t>(len)), r.addr = from, r.name = "in the file, " + bin_span(from, len);
        } else if (const std::string why = addresses(from, len, &r); !why.empty()) {
            return why;
        }
        range_ = r, asked_ = false;
        return done();
    }

    // What a flasher writes, from its first address to its last, the gaps
    // as erased flash has them.
    bool flashed() {
        const BinFile& f = *v_.file;
        const FwImage img = bin_image(f);
        constexpr u64 kMostGap = u64{64} << 20;
        if (img.ranges.empty()) return v_.host.say(v_.name + " puts nothing in memory", 1), false;
        std::string b;
        u64 filled = 0;
        const u64 first = img.ranges[0].addr;
        for (const FwRange& r : img.ranges) {
            const u64 at = r.addr - first;
            if (at < b.size() || at - b.size() > kMostGap) return v_.host.say("Its ranges are too far apart to be one image: a takes one of them by its name or addresses", 1), false;
            filled += at - b.size();
            b.resize(static_cast<size_t>(at), '\xFF');
            b += r.bytes;
        }
        filled_ = filled;
        flash_ = std::make_shared<const std::string>(std::move(b));
        range_ = {};
        range_.is = Range::kFlashed, range_.name = "The image as flashed, " + bin_span(first, flash_->size()), range_.addr = first, range_.view = *flash_;
        asked_ = false;
        return true;
    }

    void read_stored() {
        stored_asked_ = stored_busy_ = true;
        const std::string_view b = all();
        v_.host.work([this, b, file = v_.file](std::stop_token stop) -> std::function<void()> {
            auto found = check_stored(b, stop);
            return [this, found] { stored_ = found, stored_busy_ = false, again(); };
        });
    }

    // The values of the range, then what of it is stored somewhere.
    void work() {
        asked_ = search_busy_ = true;
        values_.clear(), found_.clear();
        const u32 turn = ++turn_;
        const std::string_view b = bytes(), whole = all();
        inside_ = b.data() >= whole.data() && b.data() + b.size() <= whole.data() + whole.size();
        v_.host.work([this, turn, b, keep = flash_, file = v_.file](std::stop_token stop) -> std::function<void()> {
            std::vector<std::string> v;
            for (const CheckKind& k : check_kinds()) v.push_back(check_work(k, b, stop));
            return [this, turn, v] {
                if (turn == turn_) values_ = v, again();
            };
        });
        v_.host.work([this, turn, b, whole, inside = inside_, keep = flash_, file = v_.file](std::stop_token stop) -> std::function<void()> {
            auto found = inside ? check_search(whole, static_cast<u64>(b.data() - whole.data()), b.size(), stop) : check_search(b, 0, b.size(), stop);
            return [this, turn, found] {
                if (turn == turn_) found_ = found, search_busy_ = false, again();
            };
        });
    }
    // Those found that the formats did not say already.
    std::vector<StoredCheck> unsaid() const {
        std::vector<StoredCheck> out = found_;
        std::erase_if(out, [&](const StoredCheck& c) { return std::ranges::any_of(stored_, [&](const StoredCheck& s) { return s.at == c.at && s.size == c.size && s.says == StoredCheck::kGood; }); });
        return out;
    }
    std::vector<const CheckKind*> matches() const {
        std::vector<const CheckKind*> out;
        const std::string turned(typed_.rbegin(), typed_.rend());
        for (size_t i = 0; i < values_.size(); ++i)
            if (!typed_.empty() && (values_[i] == typed_ || (check_kinds()[i].is != CheckKind::kHash && values_[i] == turned))) out.push_back(&check_kinds()[i]);
        return out;
    }

    void line(BinPage& p, const StoredCheck& c, u32 ref, bool found) {
        const auto at = [&](u64 a) { return found ? found_at(a) : address(a); };
        p.add(c.says == StoredCheck::kGood ? "  \xE2\x9C\x93 " : c.says == StoredCheck::kBad ? "  \xE2\x9C\x97 " : "  ? ", c.says == StoredCheck::kGood ? kBinAdded : c.says == StoredCheck::kBad ? kBinBad : kBinMuted);
        p.add(c.what + "  ");
        p.add(c.kind, kBinAccent);
        const auto cut = [](const std::string& s) { return s.size() > 24 ? s.substr(0, 24) + "\xE2\x80\xA6" : s; };
        if (!c.stored.empty()) p.add("  " + cut(c.stored));
        if (c.size) p.add("  at " + bin_hex(at(c.at)), kBinMuted);
        if (c.says == StoredCheck::kBad && !c.worked.empty()) p.add("  the bytes give " + cut(c.worked), kBinBad);
        if (c.len && c.note.find("unpacked") == std::string::npos) p.add("  of " + bin_span(at(c.from), c.len), kBinMuted);
        if (!c.note.empty()) p.add("  " + c.note, kBinMuted);
        p.end(ref);
    }

    void table() {
        std::string t = "What\tKind\tValue\tAt\tFrom\tLength\tRight\n";
        const auto rows = [&](const std::vector<StoredCheck>& all, bool found) {
            const auto at = [&](u64 a) { return hex_u64(found ? found_at(a) : address(a)); };
            for (const StoredCheck& c : all)
                t += bin_cell(c.what) + "\t" + c.kind + "\t" + c.stored + "\t" + at(c.at) + "\t" + at(c.from) + "\t" + std::to_string(c.len) + "\t" + (c.says == StoredCheck::kGood ? "yes" : c.says == StoredCheck::kBad ? "no: " + bin_cell(c.worked) : "not checked") + "\n";
        };
        rows(stored_, false), rows(unsaid(), true);
        for (size_t i = 0; i < values_.size(); ++i) t += bin_cell(range_.name.empty() ? "the whole file" : range_.name) + "\t" + check_kinds()[i].name + "\t" + check_text(check_kinds()[i], values_[i]) + "\t\t\t" + std::to_string(bytes().size()) + "\t\n";
        v_.host.table(v_.name + " checksums", std::move(t));
    }

    Range range_;
    std::shared_ptr<const std::string> flash_ = std::make_shared<const std::string>();
    u64 filled_ = 0;
    std::string joined_;
    std::vector<StoredCheck> stored_, found_;
    std::vector<std::string> values_;  // (check_kinds()'s order)
    std::string typed_, typed_text_;
    u32 turn_ = 0;
    bool asked_ = false, stored_asked_ = false, stored_busy_ = false, search_busy_ = false, inside_ = true;
};

}  // namespace

std::unique_ptr<BinTab> bin_tab_checksums(BinView& v) { return std::make_unique<Checksums>(v); }

}  // namespace blit

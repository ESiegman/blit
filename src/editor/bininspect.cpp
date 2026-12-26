#include "bininspect.hpp"

#include <algorithm>
#include <utility>
#include <cstdio>

#include "addrsrc.hpp"
#include "amount.hpp"
#include "binabi.hpp"
#include "debuginfo.hpp"
#include "elf.hpp"
#include "fsio.hpp"
#include "fuzzy.hpp"
#include "strutil.hpp"
#include "textbox.hpp"

namespace blit {

const std::vector<BinTabKind>& bin_tabs() {
    static const auto any = [](const BinView&) { return true; };
    static const auto sections = [](const BinView& v) { return !v.file->sections.empty(); };
    static const auto symbols = [](const BinView& v) { return !v.file->symbols.empty(); };
    static const auto debug = [](const BinView& v) {
        return DebugInfo::has(*v.file) || std::ranges::any_of(debug_files_of(v.path, *v.file), [](const std::string& p) { return fs_kind(p) == 1; });
    };
    static const auto bytes = [](const BinView& v) { return !bin_pieces(*v.file).empty() && !v.file->tree; };  // (a linker map is text about another file)
    static const std::vector<BinTabKind> kTabs = {
        {"Overview", any, bin_tab_overview},
        {"Sections", sections, bin_tab_sections},
        {"Hex", [](const BinView& v) { return v.file->bytes || !v.file->sections.empty(); }, bin_tab_hex},
        {"Symbols", symbols, bin_tab_symbols},
        {"Size", [](const BinView& v) { return v.file->tree || v.file->loaded() > 0 || !v.file->extents.empty(); }, bin_tab_size},
        {"Instructions", sections, bin_tab_code},
        {"Compare", sections, bin_tab_compare},
        {"ABI", [](const BinView& v) { return !v.path.empty() && abi_reads(*v.file); }, bin_tab_abi},
        {"Debug info", debug, bin_tab_debug},
        {"Contents", bytes, bin_tab_contents},
        {"Checksums", bytes, bin_tab_checksums},
        {"Parts", bytes, bin_tab_parts},
    };
    return kTabs;
}

// ---------------------------------------------------------------- a page

void BinPage::add(std::string_view s, u8 st) {
    if (s.empty()) return;
    if (style.empty() ? st != 0 : style.back() != st) off.push_back(static_cast<u32>(text.size())), style.push_back(st);
    text += s;
}

void BinPage::end(u32 ref) {
    text += '\n';
    refs.push_back(ref);
}

i64 BinPage::of_ref(u32 ref) const {
    const auto it = std::ranges::find(refs, ref);
    return it == refs.end() ? -1 : it - refs.begin();
}

// ---------------------------------------------------------------- the view

BinView::BinView(BinHost& h, std::string p, std::string n, std::shared_ptr<const BinFile> f) : host(h), path(std::move(p)), name(std::move(n)), file(std::move(f)) {
    const auto& all = bin_tabs();
    made_.resize(all.size());
    lines_.assign(all.size(), -1);
    for (size_t i = 0; i < all.size(); ++i)
        if (all[i].fits(*this)) tabs_.push_back(i);
    if (file->holds)  // (what is in it is what it is for)
        for (const size_t i : tabs_)
            if (all[i].name == std::string_view("Contents")) at_ = i;
}
BinView::~BinView() = default;

BinTab& BinView::front_tab() {
    if (!made_[at_]) made_[at_] = bin_tabs()[at_].make(*this);
    return *made_[at_];
}

void BinTab::again() {
    if (&v_.front_tab() == this) v_.refresh();
}

BinTab* BinView::tab(std::string_view want) {
    for (const size_t i : tabs_)
        if (want == bin_tabs()[i].name) {
            if (!made_[i]) made_[i] = bin_tabs()[i].make(*this);
            return made_[i].get();
        }
    return nullptr;
}

void BinView::show(std::string_view want, const BinGoal& goal) {
    BinTab* const t = tab(want);
    if (!t) return host.say(name + ": nothing for the " + std::string(want) + " tab in this file", 1);
    for (const size_t i : tabs_)
        if (made_[i].get() == t) at_ = i;
    if (goal.what != BinGoal::kNothing) t->show(goal);
    refresh(goal.what == BinGoal::kNothing && lines_[at_] >= 0 ? lines_[at_] : static_cast<i64>(kHead));
}

void BinView::choose_tab() {
    std::vector<std::string> names;
    for (const size_t i : tabs_) names.push_back(bin_tabs()[i].name);
    host.choose("Tab of " + name, std::move(names), [this](int i) {
        if (i >= 0 && static_cast<size_t>(i) < tabs_.size()) show(bin_tabs()[tabs_[static_cast<size_t>(i)]].name);
    });
}

void BinView::carry(const BinView& was) {
    for (const size_t i : tabs_) {
        lines_[i] = was.lines_[i];
        if (!was.made_[i]) continue;
        tab(bin_tabs()[i].name)->carry(*was.made_[i]);
        if (i == was.at_) at_ = i;
    }
}

void BinView::refresh(i64 line) {
    // (Asked for by what the page asked for as it was filled, done at once.)
    if (filling_) return void(again_ = true);
    filling_ = true;
    page_ = {};
    words_.clear();
    u32 col = 0;
    for (size_t n = 0; n < tabs_.size(); ++n) {
        // (Past the tenth there is no digit: Tab, a press or its command.)
        const std::string word = " " + (n < 10 ? std::to_string((n + 1) % 10) + " " : "") + bin_tabs()[tabs_[n]].name + " ";
        words_.emplace_back(col, col + static_cast<u32>(word.size()));
        page_.add(word, tabs_[n] == at_ ? kBinAccent : kBinMuted);
        col += static_cast<u32>(word.size());
    }
    page_.end();
    page_.line_of(" " + front_tab().keys(), kBinMuted);
    page_.end();
    page_.line = line;
    front_tab().fill(page_);
    filling_ = false;
    if (std::exchange(again_, false)) return refresh(page_.line);  // (where the first of them put the cursor)
    if (page_.line >= 0) page_.line = std::min<i64>(page_.line, std::max<i64>(page_.lines(), 1) - 1);
    host.filled();
}

bool BinView::key(BinKey k) {
    k.ref = k.line < page_.refs.size() ? page_.refs[k.line] : BinPage::kNoRef;
    lines_[at_] = k.line;
    const auto here = std::ranges::find(tabs_, at_) - tabs_.begin();
    const auto count = static_cast<std::ptrdiff_t>(tabs_.size());
    if (k.key == BinKey::kTab) return show(bin_tabs()[tabs_[static_cast<size_t>((here + (k.shift ? count - 1 : 1)) % count)]].name), true;
    if (k.key >= '0' && k.key <= '9' && !k.shift) {
        const int n = k.key == '0' ? 9 : k.key - '1';  // (0: the tenth)
        if (n < count) show(bin_tabs()[tabs_[static_cast<size_t>(n)]].name);
        return true;
    }
    return front_tab().key(k);
}

bool BinView::click(u32 line, u32 col, int clicks) {
    if (line == 0) {
        for (size_t n = 0; n < words_.size(); ++n)
            if (col >= words_[n].first && col < words_[n].second) return show(bin_tabs()[tabs_[n]].name), true;
        return false;
    }
    if (clicks != 2 || line >= page_.refs.size() || page_.refs[line] == BinPage::kNoRef) return false;
    return key({BinKey::kEnter, false, line, col});  // (twice on a line: as Enter there)
}

std::shared_ptr<AddrSource> BinView::debug() {
    if (!debug_asked_) {
        debug_asked_ = true;
        if (file->elf) debug_ = std::make_shared<AddrSource>(file->elf);
    }
    return debug_ && debug_->has_debug() ? debug_ : nullptr;
}

std::shared_ptr<const DebugInfo> bin_debug_info(const std::string& path, std::shared_ptr<const BinFile> f, std::string* from, std::string* why, std::stop_token stop) {
    from->clear();
    const auto file_at = [&](const std::string& p) -> std::shared_ptr<const BinFile> {
        std::string bytes, no;
        if (fs_kind(p) != 1 || !fs_read_whole(p, &bytes, &no, Elf::kMaxFile, stop)) return nullptr;
        BinInput in;
        in.path = p, in.bytes = std::make_shared<const std::string>(std::move(bytes));
        return bin_read(std::move(in), &no);
    };
    // (What -gsplit-dwarf puts apart: where the compiler wrote it, else beside the program.)
    const DebugSplit dwo = [&](const std::string& dir, const std::string& name) {
        std::shared_ptr<const BinFile> d = file_at(name.starts_with('/') || dir.empty() ? name : dir + "/" + name);
        const std::string beside(path_dir(path));
        return d ? d : file_at((beside.empty() ? "" : beside + "/") + std::string(path_base(name)));
    };
    if (!DebugInfo::has(*f)) {
        for (const std::string& p : debug_files_of(path, *f)) {
            const std::shared_ptr<const BinFile> apart = file_at(p);
            if (!apart || apart->id != f->id || !DebugInfo::has(*apart)) continue;  // (another build's)
            *from = p;
            return DebugInfo::read(apart, stop, why, dwo);
        }
    }
    return DebugInfo::read(std::move(f), stop, why, dwo);
}

void BinView::with_info(std::function<void()> then) {
    if (info_state_ == kRead) return then();
    info_waits_.push_back(std::move(then));
    if (info_state_ == kReading) return;
    info_state_ = kReading;
    host.work([this, f = file, p = path](std::stop_token stop) -> std::function<void()> {
        std::string from, why;
        std::shared_ptr<const DebugInfo> d = bin_debug_info(p, f, &from, &why, stop);
        return [this, d = std::move(d), from = std::move(from), why = std::move(why)] {
            info_ = d, info_from_ = from, info_why_ = why, info_state_ = kRead;
            const std::vector<std::function<void()>> waits = std::exchange(info_waits_, {});
            for (const std::function<void()>& w : waits) w();
        };
    });
}

std::string_view BinView::bytes_of(const BinSymbol& s) const {
    if (s.section >= file->sections.size()) return {};
    const BinSection& in = file->sections[s.section];
    if (s.addr < in.addr || s.addr - in.addr > in.bytes.size() || s.size > in.bytes.size() - (s.addr - in.addr)) return {};
    return in.bytes.substr(static_cast<size_t>(s.addr - in.addr), static_cast<size_t>(s.size));
}

void BinView::to_source(u32 symbol) {
    const BinSymbol& s = file->symbols[symbol];
    const std::string shown(file->name_of(symbol));
    std::string at;
    u32 line = 0;
    if (const auto d = debug(); d && s.section != ~0u) {
        const std::vector<SourceFrame> frames = d->lookup(s.addr);
        for (auto f = frames.rbegin(); f != frames.rend() && at.empty(); ++f)
            if (!f->path.empty() && f->line) at = f->path, line = f->line;
    }
    if (at.empty()) at = file->places[s.source];
    if (!at.empty() && host.source(at, line, shown.substr(0, shown.find('(')))) return;
    if (!at.empty()) return host.say(shown + " is at " + at + (line ? ":" + std::to_string(line) : "") + ", not found here: its bytes (x)", 1);
    host.say((debug() ? "The debug information does not place " + shown : "No debug information in " + name + " (built without -g?)") + ": x shows its bytes, d its instructions", 1);
}

// ---------------------------------------------------------------- words

std::string bin_hex(u64 v) { return hex_u64(v, 8); }

size_t bin_address_width(const BinFile& f) {
    u64 most = 0;
    for (const BinSection& s : f.sections)
        if (s.loaded) most = std::max(most, s.addr);
    return bin_hex(most).size() + 2;
}

std::string bin_span(u64 at, u64 len) { return len <= 1 ? bin_hex(at) : bin_hex(at) + "\xE2\x80\x93" + bin_hex(at + len - 1); }

std::string bin_change(i64 d) { return d == 0 ? "\xC2\xB1" "0" : (d > 0 ? "+" : "\xE2\x88\x92") + size_text(static_cast<u64>(d > 0 ? d : -d)); }

namespace {

// Cut to `width` columns with an ellipsis; *w: how wide it then is.
std::string cut_to(std::string s, size_t width, size_t* w) {
    *w = width_of(s);
    if (*w <= width || !width) return s;
    size_t at = 0, n = 0;
    while (at < s.size() && n + 1 < width) {
        ++at;
        while (at < s.size() && (static_cast<u8>(s[at]) & 0xC0) == 0x80) ++at;
        ++n;
    }
    s.resize(at);
    s += "\xE2\x80\xA6";
    *w = width_of(s);
    return s;
}

}  // namespace

std::string bin_pad(std::string s, size_t width) {
    size_t w = width_of(s);
    if (w > width) s = cut_to(std::move(s), width - 1, &w);  // (what is next to it stays apart)
    if (w < width) s.append(width - w, ' ');
    return s;
}

std::string bin_right(std::string s, size_t width) {
    size_t w = 0;
    s = cut_to(std::move(s), width, &w);
    if (w < width) s.insert(0, width - w, ' ');
    return s;
}

std::string bin_cell(std::string s) {
    for (char& c : s)
        if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    return s;
}

bool bin_has(std::string_view name, std::string_view typed) {
    if (typed.empty()) return true;
    // (Asked of every row with the same words: read once.)
    thread_local std::string last;
    thread_local RowFilter filter;
    if (typed != last) filter = row_filter(typed), last = typed;
    return filter.takes({name});
}

const char* bin_use(BinSection::Use u) {
    static constexpr const char* kWords[] = {"other", "code", "data", "read-only", "zeroed", "debug"};
    return kWords[u];
}
const char* bin_kind(BinSymbol::Kind k) {
    static constexpr const char* kWords[] = {"label", "function", "object"};
    return kWords[k];
}
const char* bin_bind(const BinSymbol& s) {
    if (s.bind == BinSymbol::kLocal) return "local";
    if (s.bind == BinSymbol::kWeak) return "weak";
    return s.exported ? "exported" : "global";
}

std::string bin_spark(const std::vector<u8>& heat, size_t cells) {
    std::string out;
    if (heat.empty()) return out;
    const size_t n = std::min(cells, heat.size());
    for (size_t i = 0; i < n; ++i) {
        const size_t from = heat.size() * i / n, to = std::max(heat.size() * (i + 1) / n, from + 1);
        u32 sum = 0;
        for (size_t k = from; k < to; ++k) sum += heat[k];
        out += level_block(static_cast<int>(1 + sum / static_cast<u32>(to - from) / 32));
    }
    return out;
}

std::string bin_section_name(const BinFile& f, const BinSection& s) { return s.part < f.parts.size() ? f.parts[s.part].name + " " + s.name : s.name; }

u32 bin_section_at(const BinFile& f, u64 addr, u32 prefer) {
    const auto in = [&](u32 i) { return i < f.sections.size() && f.sections[i].loaded && addr >= f.sections[i].addr && addr - f.sections[i].addr < f.sections[i].size; };
    if (in(prefer)) return prefer;
    u32 empty = ~0u;
    for (u32 i = 0; i < f.sections.size(); ++i) {
        if (!in(i)) continue;
        if (!f.sections[i].bytes.empty()) return i;
        if (empty == ~0u) empty = i;
    }
    return empty;
}

u32 bin_same_section(const BinFile& f, u32 section, const BinFile& other) {
    const std::string name = bin_section_name(f, f.sections[section]);
    for (u32 i = 0; i < other.sections.size(); ++i)
        if (bin_section_name(other, other.sections[i]) == name) return i;
    return ~0u;
}

u64 bin_file_offset(const BinFile& f, const BinSection& s, u64 byte) {
    if (!f.bytes || s.bytes.empty() || byte >= s.bytes.size() || s.offset > f.bytes->size()) return ~0ull;
    return f.bytes->compare(static_cast<size_t>(s.offset), s.bytes.size(), s.bytes) == 0 ? s.offset + byte : ~0ull;
}

void bin_strip(const BinFile& f, BinPage* p, u32 chosen) {
    p->strip = {};
    p->strip.at = p->lines(), p->strip.rows = 3;
    p->strip.chosen = chosen;
    for (size_t i = 0; i < f.sections.size(); ++i) {
        const BinSection& s = f.sections[i];
        if (!s.size || (s.bytes.empty() && !s.loaded)) continue;
        const std::string name = bin_section_name(f, s);
        p->strip.blocks.push_back({name, s.bytes.empty() ? 0 : s.size, s.bytes.empty() ? nullptr : &s.heat, static_cast<u32>(i), name + (s.loaded && s.addr ? "  " + bin_hex(s.addr) : "") + "  " + size_text(s.size)});
    }
    for (int i = 0; i < 4; ++i) p->end();
}

std::string bin_block_says(const BinPage::Block& b, double along) {
    if (!b.heat || b.heat->empty()) return b.what + "  \xC2\xB7  only room, zeroed at startup";
    const size_t n = b.heat->size(), i = std::min(n - 1, static_cast<size_t>(std::max(along, 0.0) * static_cast<double>(n)));
    const double bits = (*b.heat)[i] * 8 / 255.0;
    char at[96];
    std::snprintf(at, sizeof at, "  \xC2\xB7  at +0x%llx: %.1f bits a byte, ", static_cast<unsigned long long>(b.size * i / n), bits);
    return b.what + at + (bits < 1 ? "nearly all the same" : bits < 5 ? "as text and tables are" : bits < 6.9 ? "as code is" : "as packed or encrypted bytes are");
}

std::vector<int> bin_edges(const std::vector<BinPage::Block>& blocks, int width, int least) {
    std::vector<int> out{0};
    if (blocks.empty()) return out;
    const int n = static_cast<int>(blocks.size());
    least = std::clamp(width / n / 2, 0, least);
    double whole = 0;
    for (const BinPage::Block& b : blocks) whole += static_cast<double>(b.size);
    const double room = width - least * n;
    double done = 0;
    for (int i = 0; i < n; ++i) {
        done += whole > 0 ? static_cast<double>(blocks[static_cast<size_t>(i)].size) / whole : 1.0 / n;
        out.push_back(least * (i + 1) + static_cast<int>(room * done + 0.5));
    }
    out.back() = width;
    return out;
}

}  // namespace blit

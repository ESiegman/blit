#include "memtext.hpp"

#include <algorithm>
#include <bit>
#include <format>

#include "amount.hpp"
#include "elf.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

bool space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v'; }

// A digit's value; 16: x, z or ? (unknown); -1: none.
int digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return c == 'x' || c == 'X' || c == 'z' || c == 'Z' || c == '?' ? 16 : -1;
}

u32 digit_bits(u32 radix) { return radix == 16 ? 4 : 1; }

std::string on_line(std::string_view text, size_t at, const std::string& what) {
    return std::format("line {}: {}", 1 + std::ranges::count(text.substr(0, at), '\n'), what);
}

// A comment's end when one starts at `i` ($readmemh's // and /* */); else i.
size_t past_comment(std::string_view t, size_t i) {
    if (t.substr(i, 2) == "//") return std::min(t.find('\n', i), t.size());
    if (t.substr(i, 2) == "/*") {
        const size_t end = t.find("*/", i + 2);
        return end == std::string_view::npos ? t.size() : end + 2;
    }
    return i;
}

// Digits (with _ between) as bytes, the high one first, `bytes` of them;
// false: a digit that is not the radix's, or (binary and hex) none.
bool value_of(std::string_view digits, u32 radix, size_t bytes, std::string* out, bool* unknown) {
    out->assign(bytes, '\0');
    bool any = false;
    if (radix == 10) {
        for (const char c : digits) {
            if (c == '_') continue;
            if (c < '0' || c > '9') return false;
            any = true;
            u32 carry = static_cast<u32>(c - '0');
            for (size_t i = out->size(); i-- > 0;) {
                carry += static_cast<u8>((*out)[i]) * 10u;
                (*out)[i] = static_cast<char>(carry & 0xff), carry >>= 8;
            }
            if (carry) return false;
        }
        return any;
    }
    const u32 each = digit_bits(radix);
    size_t bit = 0;
    for (size_t i = digits.size(); i-- > 0;) {
        if (digits[i] == '_') continue;
        const int d = digit(digits[i]);
        if (d < 0 || (d < 16 && d >= static_cast<int>(radix))) return false;
        any = true;
        if (d == 16) *unknown = true;
        else if (d) {
            const size_t byte = bit / 8;
            if (byte >= bytes) return false;
            char& b = (*out)[bytes - 1 - byte];
            b = static_cast<char>(static_cast<u8>(b) | static_cast<u32>(d) << (bit % 8));
        }
        bit += each;
    }
    return any;
}

// A value's highest bit set, counted from 1 (0: it is 0).
u32 width_of(const std::string& value) {
    for (size_t i = 0; i < value.size(); ++i)
        if (const u8 b = static_cast<u8>(value[i])) return static_cast<u32>((value.size() - 1 - i) * 8) + static_cast<u32>(std::bit_width(b));
    return 0;
}

// The words' values, once their widths are known.
bool values(std::string_view text, MemText* m, std::string* why) {
    u32 widest = 0;
    for (const MemWord& w : m->words) widest = std::max(widest, w.len - static_cast<u32>(std::ranges::count(text.substr(w.at, w.len), '_')));
    if (m->radix == 10) {
        for (MemWord& w : m->words) {
            if (!value_of(text.substr(w.at, w.len), 10, 8, &w.value, &w.unknown)) return *why = on_line(text, w.at, "\"" + std::string(text.substr(w.at, std::min(w.len, 40u))) + "\" is no decimal number of 64 bits or fewer"), false;
            m->bits = std::max(m->bits, width_of(w.value));
        }
        m->bits = m->bits <= 8 ? 8 : m->bits <= 16 ? 16 : m->bits <= 32 ? 32 : 64;
        for (MemWord& w : m->words) w.value.erase(0, 8 - m->bytes());
        return true;
    }
    m->bits = widest * digit_bits(m->radix);
    if (m->bits > 4096) return *why = "a word of " + std::to_string(widest) + " digits: not a memory's contents", false;
    for (MemWord& w : m->words)
        if (!value_of(text.substr(w.at, w.len), m->radix, m->bytes(), &w.value, &w.unknown))
            return *why = on_line(text, w.at, "\"" + std::string(text.substr(w.at, std::min(w.len, 40u))) + "\" is no " + (m->radix == 2 ? "binary" : "hex") + " number"), false;
    return true;
}

bool read_readmem(std::string_view t, MemText* m, std::string* why) {
    u64 at = 0;
    for (size_t i = 0; i < t.size();) {
        if (space(t[i])) {
            ++i;
            continue;
        }
        if (const size_t past = past_comment(t, i); past != i) {
            i = past;
            continue;
        }
        if (t[i] == ':') return *why = on_line(t, i, "this is Intel HEX (records that start with a colon), not a memory's words"), false;
        const size_t from = i;
        while (i < t.size() && !space(t[i]) && t.substr(i, 2) != "//" && t.substr(i, 2) != "/*") ++i;
        const std::string_view word = t.substr(from, i - from);
        if (word[0] == '@') {
            u64 v = 0;
            for (const char c : word.substr(1)) {
                const int d = digit(c);
                if (d < 0 || d > 15 || v >> 60) return *why = on_line(t, from, "\"" + std::string(word.substr(0, 40)) + "\" is no address"), false;
                v = v * 16 + static_cast<u64>(d);
            }
            if (word.size() == 1) return *why = on_line(t, from, "an @ with no address"), false;
            at = v;
            continue;
        }
        if (m->words.size() >= kMemMostWords) return *why = std::format("more than {} words", kMemMostWords), false;
        m->words.push_back({at++, static_cast<u32>(from), static_cast<u32>(word.size()), {}, false});
    }
    return values(t, m, why);
}

bool read_coe(std::string_view t, MemText* m, std::string* why) {
    // (A ; ends a statement; one that starts a line is a comment.)
    const auto skip = [&](size_t i) {
        while (i < t.size()) {
            if (space(t[i])) {
                ++i;
                continue;
            }
            if (t[i] != ';') break;
            size_t b = i;
            while (b > 0 && (t[b - 1] == ' ' || t[b - 1] == '\t')) --b;
            if (b > 0 && t[b - 1] != '\n') break;
            i = std::min(t.find('\n', i), t.size());
        }
        return i;
    };
    m->radix = 0;
    size_t i = skip(0);
    while (i < t.size()) {
        const size_t from = i, eq = t.find('=', i);
        if (eq == std::string_view::npos) return *why = on_line(t, from, "not a .coe file's \"name = value;\""), false;
        const std::string name = str_lower(str_trim(t.substr(from, eq - from)));
        i = eq + 1;
        if (name == "memory_initialization_radix") {
            const size_t end = t.find(';', i);
            const std::string_view v = str_trim(t.substr(i, std::min(end, t.size()) - i));
            m->radix = v == "2" ? 2 : v == "10" ? 10 : v == "16" ? 16 : 0;
            if (!m->radix || end == std::string_view::npos) return *why = on_line(t, from, "memory_initialization_radix is 2, 10 or 16, then a ;"), false;
            i = skip(end + 1);
            continue;
        }
        if (name != "memory_initialization_vector") return *why = on_line(t, from, "\"" + name.substr(0, 60) + "\" is not a memory's: a .coe for block RAM has memory_initialization_radix and memory_initialization_vector"), false;
        if (!m->radix) return *why = on_line(t, from, "memory_initialization_radix comes before the vector"), false;
        for (;;) {
            i = skip(i);
            if (i >= t.size()) break;  // (the last ; left out: Vivado takes it so)
            if (t[i] == ';') return values(t, m, why);
            if (t[i] == ',') {
                ++i;
                continue;
            }
            const size_t w = i;
            while (i < t.size() && !space(t[i]) && t[i] != ',' && t[i] != ';') ++i;
            if (m->words.size() >= kMemMostWords) return *why = std::format("more than {} words", kMemMostWords), false;
            m->words.push_back({m->words.size(), static_cast<u32>(w), static_cast<u32>(i - w), {}, false});
        }
        return values(t, m, why);
    }
    return *why = "no memory_initialization_vector in it", false;
}

}  // namespace

MemForm mem_form(std::string_view name, std::string_view text) {
    if (str_lower(name).ends_with(".coe")) return MemForm::kCoe;
    size_t words = 0;
    for (size_t i = 0; i < text.size() && words < 64;) {
        if (space(text[i])) {
            ++i;
            continue;
        }
        if (const size_t past = past_comment(text, i); past != i) {
            i = past;
            continue;
        }
        const size_t from = i;
        size_t digits = 0;
        bool two = true;
        for (; i < text.size() && !space(text[i]) && text[i] != '/'; ++i) {
            const int d = digit(text[i]);
            if (text[i] != '_') ++digits, two = two && (d == 0 || d == 1 || d == 16);
        }
        if (i == from) return MemForm::kHex;  // (a stray /)
        if (text[from] == '@') continue;
        if (!two || digits < 16) return MemForm::kHex;
        ++words;
    }
    return words ? MemForm::kBinary : MemForm::kHex;
}

bool mem_read(std::string_view text, MemForm form, MemText* out, std::string* why) {
    *out = {};
    out->form = form;
    out->radix = form == MemForm::kBinary ? 2 : 16;
    if (text.size() > 0xffff'ffffu) return *why = "too large a file", false;
    return form == MemForm::kCoe ? read_coe(text, out, why) : read_readmem(text, out, why);
}

std::vector<std::string> mem_named(std::string_view s) {
    std::vector<std::string> out;
    for (size_t i = 0; i < s.size();) {
        if (const size_t past = past_comment(s, i); past != i) {
            i = past;
            continue;
        }
        if (s.substr(i, 8) != "$readmem") {
            if (s[i] == '"')  // (a string: what is in it is no comment)
                for (++i; i < s.size() && s[i] != '"' && s[i] != '\n'; ++i)
                    if (s[i] == '\\') ++i;
            ++i;
            continue;
        }
        i += 8;
        if (i >= s.size() || (s[i] != 'h' && s[i] != 'b')) continue;
        ++i;
        while (i < s.size() && (space(s[i]) || s[i] == '(')) ++i;
        if (i >= s.size() || s[i] != '"') continue;
        const size_t end = s.find('"', i + 1);
        if (end == std::string_view::npos) break;
        std::string name(s.substr(i + 1, end - i - 1));
        if (!name.empty() && std::ranges::find(out, name) == out.end()) out.push_back(std::move(name));
        i = end + 1;
    }
    return out;
}

std::string mem_digits(const MemText& m, const std::string& value, bool upper) {
    std::string out;
    if (m.radix == 10) {
        u64 v = 0;
        for (const char c : value) v = v << 8 | static_cast<u8>(c);
        return std::to_string(v);
    }
    const u32 each = digit_bits(m.radix);
    for (u32 n = m.bits / each; n-- > 0;) {
        const size_t bit = static_cast<size_t>(n) * each, byte = bit / 8;
        const u32 v = byte < value.size() ? static_cast<u8>(value[value.size() - 1 - byte]) >> (bit % 8) & ((1u << each) - 1) : 0;
        out += (upper ? "0123456789ABCDEF" : "0123456789abcdef")[v];
    }
    return out;
}

bool mem_change(const MemText& m, std::string_view text, size_t index, std::string_view typed, std::vector<TextChange>* changes, std::string* why) {
    changes->clear();
    if (index > m.words.size() || !m.bits) return *why = "the file has no words", false;
    const bool upper = std::ranges::any_of(m.words, [&](const MemWord& w) { return std::ranges::any_of(text.substr(w.at, w.len), [](char c) { return c >= 'A' && c <= 'F'; }); });
    std::string added;
    const char* const between = m.form == MemForm::kCoe ? ",\n" : "\n";
    size_t n = 0;
    for (size_t i = 0; i < typed.size();) {
        if (space(typed[i]) || typed[i] == ',') {
            ++i;
            continue;
        }
        const size_t from = i;
        while (i < typed.size() && !space(typed[i]) && typed[i] != ',') ++i;
        std::string_view word = typed.substr(from, i - from);
        const std::string said = "\"" + std::string(word.substr(0, 40)) + "\"";
        const bool hex = word.starts_with("0x") || word.starts_with("0X");
        if (hex) word.remove_prefix(2);
        const u32 radix = hex ? 16 : m.radix;
        std::string value;
        bool unknown = false;
        // (Read wider than the memory, to say that it is too wide.)
        if (!value_of(word, radix, std::max<size_t>(m.bytes(), word.size() / 2 + 8), &value, &unknown)) return *why = said + " is no " + (radix == 16 ? "hex" : radix == 2 ? "binary" : "decimal") + " number", false;
        if (width_of(value) > m.bits) return *why = said + " does not fit in " + std::to_string(m.bits) + " bits", false;
        value.erase(0, value.size() - m.bytes());
        std::string digits = mem_digits(m, value, upper);
        if (unknown && radix == m.radix && radix != 10) {  // (x and z as they were typed)
            std::string as;
            for (const char c : word)
                if (c != '_') as += c;
            if (as.size() < digits.size()) as.insert(0, digits.size() - as.size(), '0');
            digits = as.substr(as.size() - digits.size());
        }
        const size_t k = index + n++;
        if (k < m.words.size()) {
            if (k > index && m.words[k].address != m.words[k - 1].address + 1)
                return *why = std::format("the file has no word at {:x}, after {:x}: {} words typed, {} there", m.words[k - 1].address + 1, m.words[k - 1].address, n, k - index), false;
            if (m.words[k].at < (changes->empty() ? 0 : changes->back().to)) return *why = "the file's words are not in order", false;
            changes->push_back({m.words[k].at, m.words[k].at + m.words[k].len, digits});
        } else {
            added += between + digits;
        }
    }
    if (!n) return *why = "no value typed", false;
    if (!added.empty()) {
        const u64 end = m.words.empty() ? 0 : m.words.back().at + m.words.back().len;
        if (!changes->empty() && changes->back().to == end) changes->back().with += added;
        else changes->push_back({end, end, added});
    }
    return true;
}

bool mem_dense(const MemText& m, size_t words, std::vector<std::string>* out, std::string* why) {
    u64 most = words;
    for (const MemWord& w : m.words) most = std::max(most, w.address + 1);
    if (most > kMemMostWords) return *why = std::format("its last address, {:x}, is past the {} words blit fills in", most - 1, kMemMostWords), false;
    out->assign(static_cast<size_t>(most), std::string(m.bytes(), '\0'));
    for (const MemWord& w : m.words) (*out)[static_cast<size_t>(w.address)] = w.value;
    return true;
}

std::string mem_hex(const std::vector<std::string>& words, u32 bits, std::optional<u64> at) {
    MemText m;
    m.bits = (bits + 3) / 4 * 4;
    std::string out;
    out.reserve(words.size() * (m.bits / 4 + 1) + 16);
    if (at) out += std::format("@{:08X}\n", *at);
    for (const std::string& w : words) out += mem_digits(m, w), out += '\n';
    return out;
}

std::vector<std::string> mem_random(u32 bits, size_t count, u64 seed) {
    std::vector<std::string> out(count, std::string((bits + 7) / 8, '\0'));
    u64 x = seed ? seed : 0x9e3779b97f4a7c15ull;
    for (std::string& w : out) {
        for (char& c : w) {  // (xorshift64*: its high bits)
            x ^= x >> 12, x ^= x << 25, x ^= x >> 27;
            c = static_cast<char>((x * 0x2545f4914f6cdd1dull) >> 56);
        }
        if (bits % 8) w[0] = static_cast<char>(static_cast<u8>(w[0]) & ((1u << bits % 8) - 1));
    }
    return out;
}

namespace {

// What it puts in memory, by where it is stored.
std::vector<std::pair<u64, std::string_view>> loads_of(const Elf& elf) {
    std::vector<std::pair<u64, std::string_view>> out;
    for (const ElfSegment& s : elf.segments())
        if (s.type == 1 && s.filesz && s.offset < elf.bytes().size() && s.filesz <= elf.bytes().size() - s.offset)
            out.emplace_back(s.paddr, elf.bytes().substr(static_cast<size_t>(s.offset), static_cast<size_t>(s.filesz)));
    std::ranges::sort(out, {}, &std::pair<u64, std::string_view>::first);
    return out;
}

}  // namespace

std::optional<u64> mem_base(const Elf& elf, u64 size) {
    const auto loads = loads_of(elf);
    if (loads.empty() || !size) return {};
    return loads.front().first / std::bit_ceil(size) * std::bit_ceil(size);
}

bool mem_from_elf(const Elf& elf, u32 bits, size_t count, std::optional<u64> base, MemProgram* out, std::string* why) {
    *out = {};
    if (!bits || bits % 8) return *why = std::format("a program goes into words of whole bytes, and the memory's have {} bits", bits), false;
    const u64 bytes = bits / 8, size = count * bytes;
    const auto loads = loads_of(elf);
    if (loads.empty()) return *why = "it loads nothing", false;
    out->base = base ? *base : *mem_base(elf, size);
    out->words.assign(count, std::string(static_cast<size_t>(bytes), '\0'));
    const std::string room = std::format("the block RAM (0x{:x} to 0x{:x}, {} words of {} bits)", out->base, out->base + size - 1, count, bits);
    for (const auto& [at, data] : loads) {
        const u64 end = at + data.size();
        if (end <= out->base || at >= out->base + size) {
            const std::string part = std::format("{} bytes at 0x{:x}", data.size(), at);
            if (!base) return *why = "it loads " + part + ", outside " + room, false;
            out->left += (out->left.empty() ? "" : ", ") + part;
            continue;
        }
        if (at < out->base || end > out->base + size) return *why = std::format("its bytes 0x{:x} to 0x{:x} do not fit in ", at, end - 1) + room, false;
        for (size_t i = 0; i < data.size(); ++i) {
            const u64 off = at + i - out->base, in = off % bytes;
            out->words[static_cast<size_t>(off / bytes)][static_cast<size_t>(elf.little() ? bytes - 1 - in : in)] = data[i];
        }
        out->used += data.size();
    }
    if (!out->used) return *why = "it loads nothing into " + room + ": " + out->left, false;
    return true;
}

bool mem_whole_elf(const Elf& elf, u32 bits, std::optional<u64> base, MemProgram* out, std::string* why) {
    const u64 bytes = std::max(1u, bits / 8);
    u64 low = ~u64{0}, end = 0;
    for (const auto& [at, data] : loads_of(elf)) low = std::min(low, at), end = std::max(end, at + data.size());
    // (What is not there, or not in words of whole bytes, mem_from_elf says.)
    if (!end) return mem_from_elf(elf, bits, 1, base, out, why);
    if (!base && end - low <= kMemMostWords * bytes) base = mem_base(elf, end - low);
    const u64 from = base.value_or(low);
    const u64 count = end > from ? (end - from + bytes - 1) / bytes : 1;
    if (count > kMemMostWords)
        return *why = std::format("it loads bytes from 0x{:x} to 0x{:x}, too far apart for one memory: say where the memory starts and how many words it has", low, end - 1), false;
    return mem_from_elf(elf, bits, static_cast<size_t>(count), from, out, why);
}

std::vector<std::pair<u64, std::string>> mem_runs(const MemText& m, u64 base, bool little) {
    std::vector<std::pair<u64, std::string>> out;
    const u64 each = m.bytes();
    std::vector<const MemWord*> words;
    words.reserve(m.words.size());
    for (const MemWord& w : m.words) words.push_back(&w);
    std::ranges::stable_sort(words, {}, &MemWord::address);
    u64 next = 0;
    for (const MemWord* w : words) {
        if (!out.empty() && w->address + 1 == next) {  // (given twice: the last one counts)
            out.back().second.resize(out.back().second.size() - each);
        } else if (out.empty() || w->address != next) {
            out.emplace_back(base + w->address * each, std::string());
        }
        out.back().second.append(little ? std::string(w->value.rbegin(), w->value.rend()) : w->value);
        next = w->address + 1;
    }
    return out;
}

MemRows mem_rows(const MemText& m, const MemRowsLook& look) {
    MemRows r;
    const auto put = [&](std::string_view s, u8 style) {
        if (r.style.empty() ? style != 0 : r.style.back() != style) r.off.push_back(static_cast<u32>(r.text.size())), r.style.push_back(style);
        r.text += s;
    };
    const auto end = [&](i64 word) { put("\n", 0), r.words.push_back(word); };
    const u64 each = m.bytes(), size = m.words.size() * each;
    put(look.name, 3);
    put(std::format(" \xC2\xB7 {} word{} of {} bits \xC2\xB7 {}{}", m.words.size(), m.words.size() == 1 ? "" : "s", m.bits, size_text(size),
                    look.about.empty() ? "" : " \xC2\xB7 " + look.about),
        0);
    end(-1);
    put("Enter changes a word (several typed: those after it too)  u undoes  s saves  b base address  a processor  f hex or binary", 4);
    end(-1);
    u64 last = 0;
    for (const MemWord& w : m.words) last = std::max(last, w.address);
    const size_t wide_n = std::max<size_t>(4, std::format("{:x}", last).size()), wide_a = std::max<size_t>(8, std::format("{:x}", look.base + last * each).size());
    size_t wide_w = 4;
    if (m.radix == 10) {
        for (const MemWord& w : m.words) wide_w = std::max(wide_w, mem_digits(m, w.value).size());
    } else {
        wide_w = std::max<size_t>(4, mem_digits(m, {}).size());
    }
    // (Columns padded here: a width that is itself an argument is a format string clang refuses with GCC's library.)
    const auto left = [](std::string t, size_t wide) { return t.append(wide > t.size() ? wide - t.size() : 0, ' '); };
    const auto hex = [](u64 v, size_t wide) {
        const std::string t = std::format("{:x}", v);
        return std::string(wide > t.size() ? wide - t.size() : 0, '0') + t;
    };
    put(left("word", wide_n) + "  " + left("address", wide_a) + "  " + left("value", std::max<size_t>(wide_w, 5)) + "  " + left("text", std::max<size_t>(each, 4)) + (look.code ? "  instruction" : ""), 4);
    end(-1);
    u64 next = m.words.empty() ? 0 : m.words[0].address;
    for (size_t i = 0; i < m.words.size(); ++i) {
        const MemWord& w = m.words[i];
        if (i >= look.most) {
            put(std::format("(the first {} of {} words)", look.most, m.words.size()), 4);
            end(-1);
            break;
        }
        if (w.address != next) {
            put(w.address > next ? std::format("({} words not given)", w.address - next) : std::format("(back to {:x})", w.address), 4);
            end(-1);
        }
        next = w.address + 1;
        const u64 at = look.base + w.address * each;
        put(hex(w.address, wide_n) + "  " + hex(at, wide_a) + "  ", 4);
        const std::string digits = mem_digits(m, w.value);
        put(digits, w.unknown ? 3 : 0);
        std::string text(std::max<size_t>(wide_w, 5) - digits.size() + 2, ' ');
        for (size_t k = 0; k < each; ++k) {
            const u8 c = static_cast<u8>(w.value[look.little ? each - 1 - k : k]);
            text += c >= 0x20 && c < 0x7f ? static_cast<char>(c) : '.';
        }
        std::string code;
        if (look.code)
            for (auto it = look.code->lower_bound(at); it != look.code->end() && it->first < at + each; ++it) code += (code.empty() ? "" : "; ") + it->second;
        if (w.unknown) code = "(x or z digits: read as 0)";
        if (!code.empty()) text.append(std::max<size_t>(each, 4) - each + 2, ' ');
        put(text, 4);
        if (!code.empty()) put(code, w.unknown ? 4 : 0);
        end(static_cast<i64>(i));
    }
    if (m.words.size() <= look.most) {
        put("(Enter here adds words)", 4);
        end(static_cast<i64>(m.words.size()));
    }
    return r;
}

}  // namespace blit

// LZMA and LZMA2 unpacked (unpack.hpp): the .lzma files of before, and .xz
// with the filters in front that make a processor's branches pack better
// (x86, PowerPC, Arm, Thumb, AArch64, SPARC, delta).
// The format is the LZMA SDK's lzma-specification.txt and the .xz file
// format 1.2.
#include <zlib.h>

#include <algorithm>
#include <array>
#include <cstring>

#include "unpack.hpp"

namespace blit {

namespace {

// The range coder and its probabilities, over one std::string that is both
// what is made and the dictionary.
class Lzma {
public:
    Lzma(std::string* out, u64 most) : out_(*out), start_(out->size()), most_(most) {}

    bool props(u8 p) {
        if (p >= 225) return false;
        lc_ = p % 9, p /= 9;
        lp_ = p % 5, pb_ = p / 5u;
        literal_.assign(size_t{0x300} << (lc_ + lp_), 1024);
        return true;
    }
    void dictionary(u64 n) { dict_ = std::max<u64>(n, 4096); }
    // (LZMA2's: the matches of what follows reach back no further.)
    void forget() { start_dict_ = out_.size(); }
    void reset() {
        state_ = 0, rep_ = {};
        const auto even = [](auto& a) { std::fill(a.begin(), a.end(), u16{1024}); };
        std::ranges::fill(literal_, u16{1024});
        even(match_), even(rep0_), even(rep1_), even(rep2_), even(is_rep_), even(rep0_long_), even(align_), even(special_);
        for (auto& s : slot_) even(s);
        for (Length* l : {&len_, &rep_len_}) {
            l->choice = l->choice2 = 1024;
            for (auto& x : l->low) even(x);
            for (auto& x : l->mid) even(x);
            even(l->high);
        }
        bytes_ = 0;
    }

    // `in` decoded until `size` bytes are made (~0: until its end marker);
    // *used: how many of them it took.
    enum Result : u8 { kDone, kDamaged, kShort, kLarge };
    Result run(std::string_view in, u64 size, u64* used) {
        in_ = in, at_ = 0, short_ = false;
        if (in.size() < 5) return kShort;
        if (in[0] != 0) return kDamaged;
        range_ = ~0u, code_ = 0;
        for (int i = 1; i < 5; ++i) code_ = code_ << 8 | static_cast<u8>(in[static_cast<size_t>(i)]);
        at_ = 5;
        const u64 from = out_.size();
        for (;;) {
            if (short_) return kShort;
            if (size != ~0ull && out_.size() - from == size) {
                // (An end marker may follow all the same.)
                normalize();
                if (code_ != 0) {
                    const size_t back = at_;
                    const u32 r = range_, c = code_;
                    if (!marker()) at_ = back, range_ = r, code_ = c;
                }
                short_ = false;
                return *used = at_, kDone;
            }
            const u32 pos = static_cast<u32>(bytes_) & ((1u << pb_) - 1);
            if (!bit(match_[state_ * 16 + pos])) {
                if (out_.size() - start_ >= most_) return kLarge;
                literal();
                state_ = state_ < 4 ? 0 : state_ < 10 ? state_ - 3 : state_ - 6;
                continue;
            }
            u32 length;
            if (bit(is_rep_[state_])) {
                if (out_.size() == start_dict_) return kDamaged;
                if (!bit(rep0_[state_])) {
                    if (!bit(rep0_long_[state_ * 16 + pos])) {
                        state_ = state_ < 7 ? 9 : 11;
                        if (rep_[0] >= out_.size() - start_dict_) return kDamaged;
                        if (out_.size() - start_ >= most_) return kLarge;
                        out_.push_back(out_[out_.size() - rep_[0] - 1]), ++bytes_;
                        continue;
                    }
                } else {
                    u32 d;
                    if (!bit(rep1_[state_])) {
                        d = rep_[1];
                    } else {
                        if (!bit(rep2_[state_])) d = rep_[2];
                        else d = rep_[3], rep_[3] = rep_[2];
                        rep_[2] = rep_[1];
                    }
                    rep_[1] = rep_[0], rep_[0] = d;
                }
                length = read_length(rep_len_, pos);
                state_ = state_ < 7 ? 8 : 11;
            } else {
                rep_[3] = rep_[2], rep_[2] = rep_[1], rep_[1] = rep_[0];
                length = read_length(len_, pos);
                state_ = state_ < 7 ? 7 : 10;
                rep_[0] = distance(length);
                if (rep_[0] == ~0u) {
                    if (short_) return kShort;
                    if (size != ~0ull) return kDamaged;
                    normalize();
                    return *used = at_, code_ == 0 ? kDone : kDamaged;
                }
            }
            length += 2;
            if (short_) return kShort;
            if (rep_[0] >= out_.size() - start_dict_ || rep_[0] >= dict_) return kDamaged;
            if (size != ~0ull && length > size - (out_.size() - from)) return kDamaged;
            if (length > most_ - (out_.size() - start_)) return kLarge;
            for (u32 i = 0; i < length; ++i) out_.push_back(out_[out_.size() - rep_[0] - 1]);
            bytes_ += length;
        }
    }

private:
    struct Length {
        u16 choice = 1024, choice2 = 1024;
        std::array<std::array<u16, 8>, 16> low{}, mid{};
        std::array<u16, 256> high{};
    };

    void normalize() {
        if (range_ >= 1u << 24) return;
        range_ <<= 8;
        if (at_ >= in_.size()) short_ = true;
        code_ = code_ << 8 | (at_ < in_.size() ? static_cast<u8>(in_[at_]) : 0);
        ++at_;
    }
    u32 bit(u16& p) {
        normalize();
        const u32 bound = (range_ >> 11) * p;
        if (code_ < bound) return range_ = bound, p = static_cast<u16>(p + ((2048 - p) >> 5)), 0;
        range_ -= bound, code_ -= bound;
        p = static_cast<u16>(p - (p >> 5));
        return 1;
    }
    template <size_t N>
    u32 tree(std::array<u16, N>& p, u32 bits) {
        u32 m = 1;
        for (u32 i = 0; i < bits; ++i) m = m << 1 | bit(p[m]);
        return m - (1u << bits);
    }
    u32 read_length(Length& l, u32 pos) {
        if (!bit(l.choice)) return tree(l.low[pos], 3);
        if (!bit(l.choice2)) return 8 + tree(l.mid[pos], 3);
        return 16 + tree(l.high, 8);
    }
    u32 distance(u32 length) {
        const u32 slot = tree(slot_[std::min(length, 3u)], 6);
        if (slot < 4) return slot;
        const u32 direct = (slot >> 1) - 1;
        u32 d = (2 | (slot & 1)) << direct;
        if (slot < 14) {
            const u32 base = d - slot;
            u32 m = 1;
            for (u32 i = 0; i < direct; ++i) {
                const u32 b = bit(special_[base + m]);
                m = m << 1 | b, d |= b << i;
            }
            return d;
        }
        for (u32 i = direct - 4; i > 0; --i) {
            normalize();
            range_ >>= 1;
            const u32 t = code_ >= range_;
            if (t) code_ -= range_;
            d |= t << (i + 3);
        }
        u32 m = 1;
        for (u32 i = 0; i < 4; ++i) {
            const u32 b = bit(align_[m]);
            m = m << 1 | b, d |= b << i;
        }
        return d;
    }
    void literal() {
        const u32 before = out_.size() > start_dict_ ? static_cast<u8>(out_.back()) : 0;
        const size_t base = size_t{0x300} * (((bytes_ & ((1u << lp_) - 1)) << lc_) + (before >> (8 - lc_)));
        u32 m = 1;
        if (state_ >= 7 && rep_[0] < out_.size() - start_dict_) {
            u32 match = static_cast<u8>(out_[out_.size() - rep_[0] - 1]);
            while (m < 0x100) {
                const u32 want = match >> 7 & 1;
                match <<= 1;
                const u32 b = bit(literal_[base + ((1 + want) << 8) + m]);
                m = m << 1 | b;
                if (b != want) break;
            }
        }
        while (m < 0x100) m = m << 1 | bit(literal_[base + m]);
        out_.push_back(static_cast<char>(m)), ++bytes_;
    }
    bool marker() {
        const u32 pos = static_cast<u32>(bytes_) & ((1u << pb_) - 1);
        if (!bit(match_[state_ * 16 + pos]) || bit(is_rep_[state_])) return false;
        const u32 length = read_length(len_, pos);
        if (distance(length) != ~0u || short_) return false;
        normalize();
        return !short_ && code_ == 0;
    }

    std::string& out_;
    u64 start_, start_dict_ = start_, most_, dict_ = ~0ull, bytes_ = 0;
    std::string_view in_;
    size_t at_ = 0;
    bool short_ = false;
    u32 range_ = 0, code_ = 0;
    u32 lc_ = 0, lp_ = 0, pb_ = 0;
    size_t state_ = 0;
    std::array<u32, 4> rep_{};
    std::vector<u16> literal_;
    std::array<u16, 192> match_{}, rep0_long_{};
    std::array<u16, 12> is_rep_{}, rep0_{}, rep1_{}, rep2_{};
    std::array<std::array<u16, 64>, 4> slot_{};
    std::array<u16, 128> special_{};
    std::array<u16, 16> align_{};
    Length len_, rep_len_;
};

bool said(Lzma::Result r, std::string* why) {
    if (r == Lzma::kDone) return true;
    *why = r == Lzma::kLarge ? "larger than blit unpacks" : r == Lzma::kShort ? "cut short" : "damaged";
    return false;
}

bool lzma2(std::string_view in, u64 dict, u64 most, std::string* out, u64* used, std::string* why) {
    PackedBytes b{in, false};
    const size_t start = out->size();
    Lzma l(out, most);
    l.dictionary(dict);
    bool props = false, begun = false;
    u64 at = 0;
    for (;;) {
        const u32 control = static_cast<u32>(b.at(at, 1));
        if (!b.ok) return *why = "cut short", false;
        ++at;
        if (!control) return *used = at, true;
        if (control >= 0xE0 || control == 1) l.forget(), begun = true;
        if (!begun) return *why = "damaged", false;
        if (control < 0x80) {
            if (control > 2) return *why = "damaged", false;
            const u64 n = b.at(at, 2) + 1;
            if (!b.ok || !b.has(at + 2, n)) return *why = "cut short", false;
            if (n > most - (out->size() - start)) return *why = "larger than blit unpacks", false;
            out->append(b.cut(at + 2, n)), at += 2 + n;
            continue;
        }
        const u64 size = ((control & 0x1F) << 16) + b.at(at, 2) + 1, packed = b.at(at + 2, 2) + 1;
        at += 4;
        if (control >= 0xC0) {
            if (!l.props(static_cast<u8>(b.at(at, 1)))) return *why = "damaged", false;
            ++at, props = true;
        }
        if (!props) return *why = "damaged", false;
        if (control >= 0xA0) l.reset();
        if (!b.ok || !b.has(at, packed)) return *why = "cut short", false;
        u64 took = 0;
        if (!said(l.run(b.cut(at, packed), size, &took), why)) return false;
        at += packed;
    }
}

// ---------------------------------------------------------------- the filters before it

u32 le(const std::string& b, size_t at) { return static_cast<u8>(b[at]) | u32{static_cast<u8>(b[at + 1])} << 8 | u32{static_cast<u8>(b[at + 2])} << 16 | u32{static_cast<u8>(b[at + 3])} << 24; }
u32 be(const std::string& b, size_t at) { return __builtin_bswap32(le(b, at)); }
void put_le(std::string* b, size_t at, u32 v) {
    for (int i = 0; i < 4; ++i) (*b)[at + static_cast<size_t>(i)] = static_cast<char>(v >> (8 * i));
}
void put_be(std::string* b, size_t at, u32 v) { put_le(b, at, __builtin_bswap32(v)); }

void x86(std::string* b, size_t from) {
    // (A call's or a jump's distance, made one from the file's start: undone
    // where the bytes before do not look like one's own.)
    static constexpr bool kAllowed[8] = {true, true, true, false, true, false, false, false};
    static constexpr u8 kBit[8] = {0, 1, 2, 2, 3, 3, 3, 3};
    const size_t n = b->size() - from;
    if (n < 5) return;
    char* const p = b->data() + from;
    const auto edge = [](char c) { return c == 0 || c == '\xFF'; };
    size_t before = ~size_t{0};
    u32 mask = 0;
    for (size_t i = 0; i + 4 < n; ++i) {
        if ((static_cast<u8>(p[i]) & 0xFE) != 0xE8) continue;
        const size_t gap = i - before;
        if (gap > 3) {
            mask = 0;
        } else {
            mask = (mask << (gap - 1)) & 7;
            if (mask && (!kAllowed[mask] || edge(p[i + 4 - kBit[mask]]))) {
                before = i, mask = mask << 1 | 1;
                continue;
            }
        }
        before = i;
        if (!edge(p[i + 4])) {
            mask = mask << 1 | 1;
            continue;
        }
        u32 v = le(*b, from + i + 1);
        for (;;) {
            v -= static_cast<u32>(i) + 5;
            if (!mask) break;
            const u32 k = kBit[mask] * 8u;
            if (!edge(static_cast<char>(v >> (24 - k)))) break;
            v ^= (1u << (32 - k)) - 1;
        }
        v &= 0x1FFFFFF;
        v |= 0u - (v & 0x1000000);
        put_le(b, from + i + 1, v);
        i += 4;
    }
}

struct Filter {
    u64 id;
    const char* name;
    void (*undo)(std::string* b, size_t from);
};
constexpr Filter kFilters[] = {
    {4, "x86", x86},
    {5, "PowerPC",
     [](std::string* b, size_t from) {
         for (size_t i = from; i + 4 <= b->size(); i += 4)
             if (const u32 v = be(*b, i); (v & 0xFC000003) == 0x48000001) put_be(b, i, 0x48000001 | ((v - static_cast<u32>(i - from)) & 0x03FFFFFC));
     }},
    {7, "Arm",
     [](std::string* b, size_t from) {
         for (size_t i = from; i + 4 <= b->size(); i += 4)
             if (const u32 v = le(*b, i); v >> 24 == 0xEB) put_le(b, i, 0xEB000000 | ((((v & 0xFFFFFF) << 2) - static_cast<u32>(i - from) - 8) >> 2 & 0xFFFFFF));
     }},
    {8, "Thumb",
     [](std::string* b, size_t from) {
         for (size_t i = from; i + 4 <= b->size(); i += 2) {
             const u32 v = le(*b, i);
             if ((v & 0xF800F800) != 0xF800F000) continue;
             const u32 to = ((((v & 0x7FF) << 11 | (v >> 16 & 0x7FF)) << 1) - static_cast<u32>(i - from) - 4) >> 1;
             put_le(b, i, 0xF800F000 | (to >> 11 & 0x7FF) | (to & 0x7FF) << 16);
             i += 2;
         }
     }},
    {9, "SPARC",
     [](std::string* b, size_t from) {
         for (size_t i = from; i + 4 <= b->size(); i += 4) {
             const u32 v = be(*b, i);
             if (v >> 22 != 0x100 && v >> 22 != 0x1FF) continue;
             const u32 to = ((v << 2) - static_cast<u32>(i - from)) >> 2;
             put_be(b, i, ((0 - (to >> 22 & 1)) << 22 & 0x3FFFFFFF) | (to & 0x3FFFFF) | 0x40000000);
         }
     }},
    {10, "AArch64",
     [](std::string* b, size_t from) {
         for (size_t i = from; i + 4 <= b->size(); i += 4) {
             const u32 v = le(*b, i), pc = static_cast<u32>(i - from);
             if (v >> 26 == 0x25) {
                 put_le(b, i, 0x94000000 | ((v - (pc >> 2)) & 0x03FFFFFF));
             } else if ((v & 0x9F000000) == 0x90000000) {
                 const u32 at = (v >> 29 & 3) | (v >> 3 & 0x1FFFFC);
                 if ((at + 0x020000) & 0x1C0000) continue;
                 const u32 to = at - (pc >> 12);
                 put_le(b, i, (v & 0x9000001F) | (to & 3) << 29 | (to & 0x03FFFC) << 3 | ((0 - (to & 0x020000)) & 0xE00000));
             }
         }
     }},
};

u64 vli(PackedBytes& b, u64* at) {
    u64 v = 0;
    for (u32 shift = 0; shift < 63; shift += 7) {
        const u64 c = b.at((*at)++, 1);
        v |= (c & 0x7F) << shift;
        if (!(c & 0x80)) return v;
    }
    return b.ok = false, 0;
}

u64 crc64(std::string_view s) {
    static const std::array<u64, 256> kTable = [] {
        std::array<u64, 256> t{};
        for (u64 i = 0; i < 256; ++i) {
            u64 c = i;
            for (int k = 0; k < 8; ++k) c = c & 1 ? c >> 1 ^ 0xC96C5795D7870F42 : c >> 1;
            t[i] = c;
        }
        return t;
    }();
    u64 c = ~0ull;
    for (const char ch : s) c = c >> 8 ^ kTable[(c ^ static_cast<u8>(ch)) & 0xFF];
    return ~c;
}

u32 crc32_of(std::string_view s) { return static_cast<u32>(crc32_z(0, reinterpret_cast<const Bytef*>(s.data()), s.size())); }

}  // namespace

bool unpack_lzma(std::string_view in, u64 most, std::string* out, u64* used, std::string* why) {
    PackedBytes b{in};
    const u32 dict = b.u32_at(1);
    const u64 size = b.at(5, 8);
    if (!b.ok) return *why = "cut short", false;
    if (size != ~0ull && size > most) return *why = "larger than blit unpacks", false;
    Lzma l(out, most);
    if (!l.props(static_cast<u8>(in[0]))) return *why = "damaged", false;
    l.reset(), l.dictionary(dict);
    if (!said(l.run(in.substr(13), size, used), why)) return false;
    return *used += 13, true;
}

bool unpack_xz(std::string_view in, u64 most, std::string* out, u64* used, std::string* why) {
    PackedBytes b{in};
    const size_t start = out->size();
    u64 at = 0;
    const auto damaged = [&] { return *why = b.ok ? "damaged" : "cut short", false; };
    for (bool first = true;; first = false) {
        using namespace std::string_view_literals;
        if (!in.substr(static_cast<size_t>(at)).starts_with("\xFD"
                                                            "7zXZ\0"sv)) {
            if (first) return *why = "not an xz stream", false;
            return *used = at, true;
        }
        const u32 check = static_cast<u32>(b.at(at + 7, 1)) & 15;
        if (crc32_of(b.cut(at + 6, 2)) != b.u32_at(at + 8)) return damaged();
        at += 12;
        for (;;) {
            const u64 head = (b.at(at, 1) + 1) * 4;
            if (!b.ok) return damaged();
            if (head == 4) break;  // (the index)
            if (!b.has(at, head) || crc32_of(b.cut(at, head - 4)) != b.u32_at(at + head - 4)) return damaged();
            const u32 flags = static_cast<u32>(b.at(at + 1, 1));
            u64 f = at + 2;
            if (flags & 0x40) vli(b, &f);
            if (flags & 0x80) vli(b, &f);
            std::vector<std::pair<const Filter*, u32>> before;  // (null: delta, by so many bytes)
            u64 dict = 0;
            for (u32 i = 0; i <= (flags & 3); ++i) {
                const u64 id = vli(b, &f), n = vli(b, &f);
                const u64 p = f;
                f += n;
                if (!b.ok || f > at + head - 4) return damaged();
                if (i == (flags & 3)) {
                    if (id != 0x21 || n != 1) return *why = "packed in a way blit does not unpack", false;
                    const u32 d = static_cast<u32>(b.at(p, 1));
                    if (d > 40) return damaged();
                    dict = d == 40 ? ~0u : u64{2 | (d & 1)} << (d / 2 + 11);
                } else if (id == 3 && n == 1) {
                    before.emplace_back(nullptr, static_cast<u32>(b.at(p, 1)) + 1);
                } else {
                    const Filter* const it = std::ranges::find(kFilters, id, &Filter::id);
                    if (it == std::end(kFilters)) return *why = "packed after a filter blit does not undo (number " + std::to_string(id) + ")", false;
                    if (n) return *why = "packed after a filter that starts elsewhere", false;
                    before.emplace_back(it, 0);
                }
            }
            const u64 data = at + head;
            const size_t from = out->size();
            u64 took = 0;
            if (!lzma2(in.substr(static_cast<size_t>(std::min<u64>(data, in.size()))), dict, most - (from - start), out, &took, why)) return false;
            for (auto it = before.rbegin(); it != before.rend(); ++it) {
                if (it->first) it->first->undo(out, from);
                else
                    for (size_t i = from + it->second; i < out->size(); ++i) (*out)[i] = static_cast<char>((*out)[i] + (*out)[i - it->second]);
            }
            at = data + (took + 3) / 4 * 4;
            const std::string_view made = std::string_view(*out).substr(from);
            if ((check == 1 && b.u32_at(at) != crc32_of(made)) || (check == 4 && b.at(at, 8) != crc64(made))) return *why = b.ok ? "damaged: its checksum does not match" : "cut short", false;
            static constexpr u8 kSizes[16] = {0, 4, 4, 4, 8, 8, 8, 16, 16, 16, 32, 32, 32, 64, 64, 64};
            at += kSizes[check];
        }
        const u64 index = at++;
        const u64 records = vli(b, &at);
        for (u64 i = 0; i < records && b.ok; ++i) vli(b, &at), vli(b, &at);
        at = index + (at - index + 3) / 4 * 4 + 4;
        if (!b.has(at, 12) || b.cut(at + 10, 2) != "YZ") return damaged();
        at += 12;
        // (Streams one after another, with zeroes between, are one file.)
        u64 next = at;
        while (b.has(next, 4) && !b.u32_at(next)) next += 4;
        if (in.substr(static_cast<size_t>(next)).starts_with("\xFD"
                                                             "7zXZ"))
            at = next;
    }
}

}  // namespace blit

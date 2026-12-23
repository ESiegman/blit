#include "rtlwidth.hpp"

#include <algorithm>

namespace blit {

namespace {

constexpr u64 kMost = 1ull << 40;  // (more than any signal has: a range worked out wrong)

// Whether an operand is missing (`WIDTH-1 with its macro left out by the
// reader is -1): not a number to work out.
bool lacks_operand(std::string_view s) {
    char before = '(';
    for (const char c : s) {
        if (c == ' ') continue;
        if ((c == '-' || c == '+' || c == '*' || c == '/') && std::string_view("(+-*/<>:?,").find(before) != std::string_view::npos) return true;
        before = c;
    }
    return false;
}

// How many a range spans: "7:0", "W-1 downto 0", "0 to 15"; "16" (an array's, [16]) as many.
std::optional<u64> span(const std::string& range, const HdlExpr::Lookup& value) {
    size_t cut = std::string::npos, len = 0;
    int depth = 0;
    for (size_t i = 0; i < range.size() && cut == std::string::npos; ++i) {
        const char c = range[i];
        if (c == '(' || c == '[' || c == '{') ++depth;
        else if (c == ')' || c == ']' || c == '}') --depth;
        else if (depth == 0 && c == ':') cut = i, len = 1;
        else if (depth == 0 && range.compare(i, 8, " downto ") == 0) cut = i, len = 8;
        else if (depth == 0 && range.compare(i, 4, " to ") == 0) cut = i, len = 4;
    }
    auto number = [&](const std::string& text) -> std::optional<u64> {
        HdlExpr e;
        std::string why;
        u64 v = 0;
        if (lacks_operand(text) || !e.parse(text, &why) || !e.eval(value, &v)) return std::nullopt;
        return v;
    };
    if (cut == std::string::npos) return number(range);
    const std::optional<u64> a = number(range.substr(0, cut)), b = number(range.substr(cut + len));
    if (!a || !b) return std::nullopt;
    const i64 d = static_cast<i64>(*a) - static_cast<i64>(*b);  // ([-1:0], a width of 0: two's complement)
    const u64 n = static_cast<u64>(d < 0 ? -d : d) + 1;
    return n > kMost ? std::nullopt : std::optional(n);
}

std::optional<RtlBits> bits_of(const RtlWidth& w, const std::map<std::string, RtlWidth>& types, const HdlExpr::Lookup& value, int depth) {
    if (depth > 16) return std::nullopt;
    RtlBits out;
    if (!w.fields.empty()) {
        out.bits = 0;
        for (const RtlWidth& f : w.fields) {
            const std::optional<RtlBits> b = bits_of(f, types, value, depth + 1);
            if (!b) return std::nullopt;
            u64 n = b->bits;
            for (const u64 a : b->array) n *= std::min(a, kMost);
            out.bits += std::min(n, kMost);
        }
    } else if (!w.type.empty()) {
        static const std::map<std::string, u64, std::less<>> kOwn = {
            {"logic", 1}, {"reg", 1}, {"bit", 1}, {"byte", 8}, {"shortint", 16}, {"int", 32}, {"integer", 32}, {"longint", 64}, {"time", 64},
            {"std_logic", 1}, {"std_ulogic", 1}, {"boolean", 1}};
        // (VHDL's vectors: as many as the range says, and nothing without one)
        static constexpr std::string_view kVectors[] = {"std_logic_vector", "std_ulogic_vector", "unsigned", "signed", "u_unsigned", "u_signed", "bit_vector"};
        if (const auto t = types.find(w.type); t != types.end()) {
            const std::optional<RtlBits> b = bits_of(t->second, types, value, depth + 1);
            if (!b) return std::nullopt;
            out = *b;
        } else if (const auto own = kOwn.find(w.type); own != kOwn.end()) {
            out.bits = own->second;
        } else if (std::ranges::find(kVectors, w.type) == std::end(kVectors) || w.packed.empty()) {
            return std::nullopt;
        }
    }
    for (const std::string& r : w.packed) {
        const std::optional<u64> n = span(r, value);
        if (!n || out.bits * *n > kMost) return std::nullopt;
        out.bits *= *n;
    }
    std::vector<u64> array;
    for (const std::string& r : w.array) {
        const std::optional<u64> n = span(r, value);
        if (!n) return std::nullopt;
        array.push_back(*n);
    }
    out.array.insert(out.array.begin(), array.begin(), array.end());
    return out;
}

}  // namespace

std::optional<RtlBits> rtl_bits(const RtlWidth& w, const std::map<std::string, RtlWidth>& types, const HdlExpr::Lookup& value) { return bits_of(w, types, value, 0); }

std::string rtl_bits_text(const RtlBits& b) {
    std::string out;
    for (const u64 n : b.array) out += std::to_string(n) + " \xC3\x97 ";
    return out + std::to_string(b.bits) + (b.bits == 1 ? " bit" : " bits");
}

}  // namespace blit

#include "bytevalues.hpp"

#include <algorithm>
#include <cstdio>

#include "hexrows.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::string_view kPastEnd = "(past the end)";

std::string padded(std::string s, size_t width) {
    if (s.size() < width) s.resize(width, ' ');
    return s;
}

std::string value_of(const StructField& f, std::string_view bytes, bool big) {
    if (f.offset > bytes.size() || f.bytes() > bytes.size() - f.offset) return std::string(kPastEnd);
    return struct_value(f, reinterpret_cast<const u8*>(bytes.data()) + f.offset, big);
}

// Padding's own bytes, the first eight.
std::string padding_of(std::string_view bytes, u64 from, u64 count) {
    if (from > bytes.size() || count > bytes.size() - from) return std::string(kPastEnd);
    std::string out;
    char b[8];
    for (u64 i = 0; i < count && i < 8; ++i) {
        std::snprintf(b, sizeof b, i ? " %02x" : "%02x", static_cast<unsigned>(static_cast<u8>(bytes[static_cast<size_t>(from + i)])));
        out += b;
    }
    return out + (count > 8 ? " \xE2\x80\xA6" : "");
}

// "0x2a (42)" as "0x2a", in an array too: the list has both.
std::string shortened(std::string s) {
    for (size_t cut = s.find(" ("); cut != std::string::npos; cut = s.find(" (", cut)) {
        const size_t close = s.find(')', cut);
        if (close == std::string::npos) break;
        const std::string_view in = std::string_view(s).substr(cut + 2, close - cut - 2);
        if (!in.empty() && in.find_first_not_of("-0123456789") == std::string_view::npos) s.erase(cut, close + 1 - cut);
        else cut = close;
    }
    return s;
}

}  // namespace

std::string struct_title(const StructLayout& s, std::string_view where) { return (s.name.empty() ? std::string("struct ") : "struct " + s.name + " ") + std::string(where) + " (" + s.said() + ")"; }

std::vector<StructLine> struct_lines(const StructLayout& s, std::string_view bytes) {
    std::vector<StructLine> out;
    const auto line = [&](u64 offset, std::string type, std::string name, std::string value, int field) {
        out.push_back({"+" + hex_u64(offset, 4), std::move(type), std::move(name), std::move(value), field});
    };
    u64 end = 0;  // (of the bytes the fields so far are in)
    const auto pad_to = [&](u64 to) {
        if (to > end) line(end, std::to_string(to - end) + (to - end == 1 ? " byte" : " bytes"), "(padding)", padding_of(bytes, end, to - end), -1);
    };
    for (size_t i = 0; i < s.fields.size(); ++i) {
        const StructField& f = s.fields[i];
        pad_to(f.offset);
        line(f.offset, f.type, f.name, value_of(f, bytes, s.big_endian), static_cast<int>(i));
        if (f.bits) out.back().at += "." + std::to_string(f.bit);
        end = std::max(end, f.offset + f.bytes());
    }
    pad_to(s.size);
    size_t at = 0, type = 4, name = 4;
    for (const StructLine& l : out) at = std::max(at, l.at.size()), type = std::max(type, l.type.size()), name = std::max(name, l.name.size());
    for (StructLine& l : out) l.at = padded(std::move(l.at), at + 2), l.type = padded(std::move(l.type), type + 2), l.name = padded(std::move(l.name), name + 2);
    return out;
}

void StructPage::add(std::string_view line, u8 in) {
    off.push_back(static_cast<u32>(text.size()));
    style.push_back(in);
    text += line;
}

StructPage struct_page(const StructLayout& s, std::string_view where, std::string_view bytes) {
    StructPage p;
    p.add(struct_title(s, where) + "\n", 3);
    for (const StructLine& l : struct_lines(s, bytes)) {
        p.add(l.at, 4);
        p.add(l.type + l.name + l.value + "\n", l.field < 0 ? 4 : 0);
    }
    return p;
}

StructRow struct_row(const StructLayout& s, std::string_view bytes, i64 row, u32 count) {
    StructRow out;
    const i64 stop = row + static_cast<i64>(count);
    if (stop <= 0 || (row > 0 && static_cast<u64>(row) >= s.size)) return out;
    std::vector<size_t> whose(count, s.fields.size());
    for (size_t i = 0; i < s.fields.size(); ++i) {
        const StructField& f = s.fields[i];
        const i64 from = static_cast<i64>(f.offset), to = from + static_cast<i64>(f.bytes());
        for (i64 b = std::max(from, row); b < std::min(to, stop); ++b)
            if (size_t& w = whose[static_cast<size_t>(b - row)]; w == s.fields.size()) w = i;
        if (from >= row && from < stop) out.notes.emplace_back(i, f.name + "=" + shortened(value_of(f, bytes, s.big_endian)));
    }
    for (u32 b = 0; b < count; ++b) {
        if (whose[b] == s.fields.size()) continue;
        if (!out.runs.empty() && out.runs.back().to == b && out.runs.back().field == whose[b]) ++out.runs.back().to;
        else out.runs.push_back({b, b + 1, whose[b]});
    }
    return out;
}

std::vector<ValueRow> byte_values(const BytesHere& here) {
    std::vector<ValueRow> out;
    if (here.bytes.empty()) return out;
    // The first n bytes as a literal in one order, and the hover's forms of it.
    const auto read = [&](size_t n, bool big) {
        std::string text = "0x";
        char b[4];
        for (size_t i = 0; i < n; ++i) std::snprintf(b, sizeof b, "%02x", static_cast<unsigned>(static_cast<u8>(here.bytes[big ? i : n - 1 - i]))), text += b;
        DecodedValue v;
        if (!value_decode(text, 2, {}, &v) || v.kind != DecodedValue::kNumber) v = {};
        v.forms.push_back({"word", std::move(text), 0});
        return v;
    };
    const auto form = [](const DecodedValue& v, std::string_view name) -> std::string {
        const auto it = std::ranges::find(v.forms, name, &ValueForm::name);
        return it == v.forms.end() ? std::string() : it->text;
    };
    constexpr size_t kName = 8, kValue = 32;
    const auto row = [&](const std::string& name, const std::string& one, const std::string& other, bool muted = false) {
        std::string text = padded(name, kName) + padded(one, other.empty() ? 0 : kValue) + other;
        out.push_back({std::move(text), -1, muted});
    };
    const std::string_view order[] = {"little-endian", "big-endian"};
    out.push_back({"at " + hex_u64(here.at, 1) + ", read " + std::string(order[here.big]) + " (~ swaps the order)", -1, false});
    const DecodedValue byte = read(1, false);
    std::string said = form(byte, "word") + "  " + form(byte, "decimal");
    if (const std::string i = form(byte, "i8"); !i.empty()) said += "  i8 " + i;
    if (const std::string c = form(byte, "character"); !c.empty()) said += "  '" + c + "'";
    row("byte", said, {});
    row({}, std::string(order[here.big]), std::string(order[!here.big]), true);
    std::vector<ValueRow> times;
    for (const size_t n : {size_t{2}, size_t{4}, size_t{8}}) {
        const std::string bits = std::to_string(n * 8);
        if (here.bytes.size() < n) {
            row(bits + "-bit", std::string(kPastEnd), {}, true);
            break;
        }
        const DecodedValue a = read(n, here.big), b = read(n, !here.big);
        row(bits + "-bit", form(a, "word"), form(b, "word"));
        row("u" + bits, form(a, "decimal"), form(b, "decimal"));
        const std::string ia = form(a, "i" + bits), ib = form(b, "i" + bits);  // (said where it is not the same as the unsigned one)
        if (!ia.empty() || !ib.empty()) row("i" + bits, ia.empty() ? form(a, "decimal") : ia, ib.empty() ? form(b, "decimal") : ib);
        // (With what the number does not say: which NaN it is, or that it is a subnormal.)
        const auto real = [&](const DecodedValue& v) {
            std::string shown = form(v, "f" + bits), why;
            const std::vector<NumFormat> all = value_floats();
            const auto f = std::ranges::find(all, "f" + bits, &NumFormat::text);
            u64 raw = 0;
            if (f == all.end() || !value_float_bits(form(v, "word"), *f, &raw, &why)) return shown;
            const FloatClass c = num_float_class(raw, *f);
            if (c == FloatClass::kSubnormal) shown += shown.size() + 10 < kValue ? " subnormal" : " subn.";
            if (c == FloatClass::kQuietNan || c == FloatClass::kSignalNan) shown += (c == FloatClass::kQuietNan ? " quiet " : " signaling ") + hex_u64(raw & ((1ull << (f->frac - 1)) - 1), 1);
            return shown;
        };
        row("f" + bits, real(a), real(b));
        for (const bool other : {false, true})
            if (const std::string t = form(other ? b : a, "time, UTC"); !t.empty()) times.push_back({padded("time", kName) + t + "  (u" + bits + ", " + std::string(order[other != here.big]) + ")", -1, false});
    }
    out.insert(out.end(), times.begin(), times.end());
    return out;
}

}  // namespace blit

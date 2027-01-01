#include "vecregs.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <ranges>

#include "json.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr LaneType kTypes[] = {
    {"f32", "floats", 4, 'f'},     {"f64", "doubles", 8, 'f'},    {"f16", "half floats", 2, 'f'}, {"bf16", "bfloats", 2, 'b'},
    {"i8", "signed", 1, 'i'},      {"i16", "signed", 2, 'i'},     {"i32", "signed", 4, 'i'},      {"i64", "signed", 8, 'i'},
    {"u8", "unsigned", 1, 'u'},    {"u16", "unsigned", 2, 'u'},   {"u32", "unsigned", 4, 'u'},    {"u64", "unsigned", 8, 'u'},
    {"x8", "in hex", 1, 'x'},      {"x16", "in hex", 2, 'x'},     {"x32", "in hex", 4, 'x'},      {"x64", "in hex", 8, 'x'},
    {"x128", "in hex", 16, 'x'},
};

int nibble(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

// Hex digits, two to a byte ("3f80"); "" where it is anything else.
std::string bytes_of(std::string_view s) {
    std::string out;
    if (s.size() % 2) return out;
    for (size_t i = 0; i < s.size(); i += 2) {
        const int hi = nibble(s[i]), lo = nibble(s[i + 1]);
        if (hi < 0 || lo < 0) return {};
        out += static_cast<char>(hi * 16 + lo);
    }
    return out;
}

double half(u16 v) {
    const int e = (v >> 10) & 31, m = v & 1023;
    const double sign = v & 0x8000 ? -1 : 1;
    if (e == 31) return m ? std::nan("") : sign * HUGE_VAL;
    return sign * (e ? std::ldexp(1024 + m, e - 25) : std::ldexp(m, -24));
}

std::string float_text(double v, int digits) {
    if (std::isnan(v)) return "nan";
    if (std::isinf(v)) return v < 0 ? "-inf" : "inf";
    char b[40];
    std::snprintf(b, sizeof b, "%.*g", digits, v);
    return b;
}

// "rip = 0x0000555555555139  main + 4": what is after the "=".
std::string_view value_in_line(std::string_view said) {
    const size_t eq = said.find(" = ");
    if (eq == std::string_view::npos) return {};
    said = str_trim(said.substr(eq + 3));
    return said.substr(0, said.find_first_of(" \r\n"));
}

}  // namespace

std::span<const LaneType> lane_types() { return kTypes; }

const LaneType* lane_type(std::string_view name) {
    for (const LaneType& t : kTypes)
        if (name == t.name) return &t;
    return nullptr;
}

std::vector<const LaneType*> lane_types_for(size_t size) {
    std::vector<const LaneType*> out;
    for (const LaneType& t : kTypes)
        if (size >= t.size && size % t.size == 0) out.push_back(&t);
    return out;
}

std::string lane_type_words(const LaneType& t, size_t size) {
    const size_t n = size / t.size;
    return std::string(t.name) + " \xC2\xB7 " + std::to_string(n) + (n == 1 ? " lane, " : " lanes, ") + t.what;
}

std::string lane_text(const LaneType& t, std::string_view bytes, bool big) {
    if (bytes.size() < t.size) return "?";
    u64 v = 0;
    std::string hex;
    for (size_t i = 0; i < t.size; ++i) {
        const u8 c = static_cast<u8>(bytes[big ? i : t.size - 1 - i]);
        v = v << 8 | c;
        if (t.kind == 'x') hex += "0123456789abcdef"[c >> 4], hex += "0123456789abcdef"[c & 15];
    }
    switch (t.kind) {
        case 'x': return hex;
        case 'u': return std::to_string(v);
        case 'i': return std::to_string(static_cast<i64>(v << (64 - 8 * t.size)) >> (64 - 8 * t.size));
        case 'b': return float_text(static_cast<double>(std::bit_cast<float>(static_cast<u32>(v) << 16)), 4);
        default: break;
    }
    if (t.size == 2) return float_text(half(static_cast<u16>(v)), 5);
    return t.size == 4 ? float_text(static_cast<double>(std::bit_cast<float>(static_cast<u32>(v))), 7) : float_text(std::bit_cast<double>(v), 10);
}

// A register's type is made of lanes where it is a vector, or a union with
// one among its members (how a target description gives the same register as
// floats, as bytes...). Its bytes: the value's own where this gdb has them,
// else those of the member whose lanes are bytes.
// (A register that is numbered, once: a matrix's rows and columns, a
// thousand of them, have two numbers. Its type has lanes in it, however
// deep: Arm's is a union of unions, of each width and then of each kind of
// number. gdb before 15 has no Value.bytes: read as the lanes of a byte.)
std::string vec_gdb_python() {
    return "import gdb, json, re\n"
           "def _blit_vec():\n"
           "    def rows(t, n=None):\n"
           "        t = t.strip_typedefs()\n"
           "        if t.code == gdb.TYPE_CODE_ARRAY:\n"
           "            of = t.target().strip_typedefs()\n"
           "            return [] if of.code != gdb.TYPE_CODE_ARRAY and n in (None, of.sizeof) else None\n"
           "        if t.code in (gdb.TYPE_CODE_UNION, gdb.TYPE_CODE_STRUCT):\n"
           "            for f in t.fields():\n"
           "                way = rows(f.type, n)\n"
           "                if way is not None:\n"
           "                    return [f] + way\n"
           "        return None\n"
           "    def raw(v):\n"
           "        if hasattr(v, 'bytes'):\n"
           "            return v.bytes\n"
           "        way = rows(v.type, 1)\n"
           "        if way is None:\n"
           "            return b''\n"
           "        for f in way:\n"
           "            v = v[f]\n"
           "        a, b = v.type.strip_typedefs().range()\n"
           "        return bytes(int(v[i]) & 255 for i in range(a, b + 1))\n"
           "    frame = gdb.selected_frame()\n"
           "    out = []\n"
           "    for r in frame.architecture().registers():\n"
           "        if not re.fullmatch('[^0-9]+[0-9]+', r.name):\n"
           "            continue\n"
           "        try:\n"
           "            v = frame.read_register(r.name)\n"
           "            if rows(v.type) is not None:\n"
           "                out.append([r.name, raw(v).hex()])\n"
           "        except (gdb.error, RuntimeError, ValueError, TypeError):\n"
           "            pass\n"
           "    print(json.dumps({'big': 'big endian' in gdb.execute('show endian', to_string=True), 'regs': out}))\n"
           "_blit_vec()\n";
}

bool vec_read_gdb(std::string_view said, VecRegs* out, std::string* why) {
    out->regs.clear();
    const size_t at = said.find("{\"big\"");
    json::Doc doc;
    if (at == std::string_view::npos || !doc.parse(std::string(said.substr(at)))) {
        *why = said.empty() ? "gdb did not say what its registers are" : std::string(str_trim(said));
        return false;
    }
    out->big = doc.root()["big"].boolean();
    for (const json::Value r : doc.root()["regs"]) {
        std::string bytes = bytes_of(r.at(1).str());
        if (!bytes.empty()) out->regs.push_back({std::string(r.at(0).str()), std::move(bytes)});
    }
    if (!out->regs.empty()) return true;
    *why = "This target has no vector registers, or they cannot be read in this frame";
    return false;
}

bool vec_read_lldb(std::string_view all, std::string_view pc_hex, std::string_view pc_bytes, VecRegs* out, std::string* why) {
    out->regs.clear();
    // (The same number in hex, its highest byte first, and as it is in memory.)
    std::string_view hex = value_in_line(pc_hex);
    if (hex.starts_with("0x")) hex.remove_prefix(2);
    const std::string high_first = bytes_of(hex), as_kept = bytes_of(value_in_line(pc_bytes));
    out->big = !as_kept.empty() && as_kept == high_first && !std::ranges::equal(high_first, high_first | std::views::reverse);
    for (size_t p = 0; p < all.size();) {
        const size_t nl = std::min(all.find('\n', p), all.size());
        const std::string_view line = all.substr(p, nl - p);
        p = nl + 1;
        const size_t eq = line.find(" = {");
        if (eq == std::string_view::npos) {
            // (Where the description has it as a union of lanes, lldb writes one
            // number, wider than any other register's: its highest byte first.)
            const size_t is = line.find(" = 0x");
            std::string wide = is == std::string_view::npos ? std::string() : bytes_of(str_trim(line.substr(is + 5)));
            if (wide.size() < 16) continue;
            if (!out->big) std::ranges::reverse(wide);
            out->regs.push_back({std::string(str_trim(line.substr(0, is))), std::move(wide)});
            continue;
        }
        std::string bytes;
        for (std::string_view rest = line.substr(eq + 4); !(rest = str_trim_left(rest)).empty() && rest[0] != '}';) {
            const std::string_view word = rest.substr(0, rest.find_first_of(" }"));
            const std::string one = word.starts_with("0x") ? bytes_of(word.substr(2)) : std::string();
            if (one.size() != 1) {
                bytes.clear();
                break;
            }
            bytes += one;
            rest.remove_prefix(word.size());
        }
        // (An 80-bit float's ten bytes are braced so too: no lanes in it.)
        if (bytes.empty() || (bytes.size() > 8 && bytes.size() % 8)) continue;
        out->regs.push_back({std::string(str_trim(line.substr(0, eq))), std::move(bytes)});
    }
    if (!out->regs.empty()) return true;
    *why = all.find(" = ") == std::string_view::npos && !str_trim(all).empty() ? std::string(str_trim(all)) : "This target has no vector registers, or they cannot be read in this frame";
    return false;
}

std::vector<VecBank> vec_banks(const VecRegs& r) {
    std::vector<VecBank> out;
    for (size_t i = 0; i < r.regs.size(); ++i) {
        const std::string& n = r.regs[i].name;
        size_t digits = n.size();
        while (digits > 0 && n[digits - 1] >= '0' && n[digits - 1] <= '9') --digits;
        const std::string prefix = n.substr(0, digits);
        // (Not one of many alike: a mask of them all, a matrix or a row of it.)
        if (digits == n.size() || std::ranges::any_of(prefix, [](char c) { return c >= '0' && c <= '9'; })) continue;
        auto b = std::ranges::find_if(out, [&](const VecBank& x) { return x.prefix == prefix && x.size == r.regs[i].bytes.size(); });
        if (b == out.end()) b = out.insert(out.end(), {n, prefix, r.regs[i].bytes.size(), {}});
        b->regs.push_back(i);
    }
    for (VecBank& b : out)
        if (b.regs.size() > 1) b.name = r.regs[b.regs.front()].name + "\xE2\x80\x93" + r.regs[b.regs.back()].name;
    std::ranges::stable_sort(out, [](const VecBank& a, const VecBank& b) { return std::pair(a.regs.size() > 1, a.size) > std::pair(b.regs.size() > 1, b.size); });
    // (Their low parts, where no bank is that wide: gdb has no name for an
    // AVX-512 machine's 256 bits.)
    for (size_t i = 0, banks = out.size(); i < banks && !r.big; ++i)
        for (size_t half = out[i].size / 2; out[i].regs.size() > 1 && half >= 16; half /= 2) {
            if (std::ranges::any_of(out, [&](const VecBank& x) { return x.size == half && x.regs.size() >= out[i].regs.size(); })) continue;
            VecBank low = out[i];
            low.size = half, low.name += ", the low " + std::to_string(half * 8) + " bits";
            out.push_back(std::move(low));
        }
    return out;
}

void vec_text(ViewText* out, const VecRegs& r, const VecBank& bank, const LaneType& t, const std::map<std::string, std::string>& before, const std::string& where,
              std::vector<VecCell>* places) {
    const size_t lanes = bank.size / t.size;
    out->put("Vector registers " + bank.name, 3);
    out->put(" \xC2\xB7 " + std::to_string(bank.size * 8) + " bits, " + lane_type_words(t, bank.size) + (where.empty() ? "" : " \xC2\xB7 " + where));
    out->end();
    out->put("t: the lanes' type \xC2\xB7 b: other registers \xC2\xB7 in the accent: changed since the last stop", 4);
    out->end(), out->end();
    size_t name = 4;
    std::vector<std::vector<std::string>> cells;
    std::vector<size_t> width(lanes);
    for (size_t l = 0; l < lanes; ++l) width[l] = std::to_string(l).size();
    for (const size_t i : bank.regs) {
        const VecReg& reg = r.regs[i];
        name = std::max(name, reg.name.size());
        std::vector<std::string>& row = cells.emplace_back();
        for (size_t l = 0; l < lanes; ++l) {
            row.push_back(lane_text(t, std::string_view(reg.bytes).substr(l * t.size, t.size), r.big));
            width[l] = std::max(width[l], row.back().size());
        }
    }
    // (One width for all: a column is a lane, and lanes are told apart by where they are.)
    const size_t w = lanes ? std::ranges::max(width) + 2 : 0;
    out->left("lane", name, 4);
    for (size_t l = 0; l < lanes; ++l) out->right(std::to_string(l), w, 4);
    out->end();
    for (size_t k = 0; k < bank.regs.size(); ++k) {
        const VecReg& reg = r.regs[bank.regs[k]];
        const auto was = before.find(reg.name);
        const bool known = was != before.end() && was->second.size() == reg.bytes.size();
        out->left(reg.name, name);
        for (size_t l = 0; l < lanes; ++l) {
            out->right(cells[k][l], w, known && was->second.compare(l * t.size, t.size, reg.bytes, l * t.size, t.size) != 0 ? 3 : 0);
            const u32 to = static_cast<u32>(out->text.size());
            if (places) places->push_back({to - static_cast<u32>(cells[k][l].size()), to, bank.regs[k], l});
        }
        out->end();
    }
}

}  // namespace blit

#include "regsource.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <set>
#include <utility>

namespace blit {

namespace {

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

std::string upper(std::string_view s) {
    std::string o(s);
    for (char& c : o) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return o;
}

bool same_nocase(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::ranges::equal(a, b, [](char x, char y) { return std::toupper(static_cast<unsigned char>(x)) == std::toupper(static_cast<unsigned char>(y)); });
}

using Token = RegToken;

// (Comments and strings left out.)
std::vector<Token> tokens_of(std::string_view s) {
    std::vector<Token> out;
    for (size_t i = 0; i < s.size();) {
        const char c = s[i];
        if (std::isspace(static_cast<unsigned char>(c))) {
            ++i;
            continue;
        }
        if (s.substr(i, 2) == "//") break;
        if (s.substr(i, 2) == "/*") {
            const size_t e = s.find("*/", i + 2);
            if (e == std::string_view::npos) break;
            i = e + 2;
            continue;
        }
        size_t e = i + 1;
        if (c == '"' || c == '\'') {
            // (A Rust lifetime ('a) or a digit's separator is no string: no quote to end it.)
            size_t q = i + 1;
            while (q < s.size() && s[q] != c) q += s[q] == '\\' ? 2 : 1;
            if (q >= s.size() && c == '\'') {
                i = e;
                continue;
            }
            i = std::min(q, s.size() - 1) + 1;
            continue;
        }
        if (word_char(c)) {
            while (e < s.size() && (word_char(s[e]) || (s[e] == '\'' && std::isdigit(static_cast<unsigned char>(c)) && e + 1 < s.size() && std::isxdigit(static_cast<unsigned char>(s[e + 1]))))) ++e;
        } else if (const std::string_view two = s.substr(i, 2); two == "->" || two == "::" || two == "<<" || two == ">>") {
            e = i + 2;
        }
        out.push_back({std::string(s.substr(i, e - i)), static_cast<u32>(i), static_cast<u32>(e)});
        i = e;
    }
    return out;
}

// A C or Rust number: 0x40020014UL, 1_000.
std::optional<u64> number_of(std::string_view t) {
    std::string d;
    for (const char c : t)
        if (c != '_' && c != '\'') d += c;
    int base = 10;
    size_t at = 0;
    if (d.starts_with("0x") || d.starts_with("0X")) base = 16, at = 2;
    else if (d.starts_with("0b") || d.starts_with("0B")) base = 2, at = 2;
    char* end = nullptr;
    const u64 v = std::strtoull(d.c_str() + at, &end, base);
    if (end == d.c_str() + at) return {};
    for (; *end; ++end)  // (its suffix)
        if (!std::isalnum(static_cast<unsigned char>(*end))) return {};
    return v;
}

// A sum, product or shift of numbers from token i on ("(0x40020000UL +
// 0x14)"), i left after it: false when it is something else.
struct Sum {
    const std::vector<Token>& t;
    size_t i;
    int depth = 0;
    std::optional<u64> atom() {
        if (i >= t.size() || depth > 32) return {};
        if (t[i].number()) return number_of(t[i++].text);
        if (t[i].text == "(") {
            // (A cast before a number: "(uint32_t)0x10", "(unsigned long)(...)".)
            size_t c = i + 1;
            while (c < t.size() && (t[c].name() || t[c].text == "*")) ++c;
            if (c > i + 1 && c < t.size() && t[c].text == ")" && c + 1 < t.size() && (t[c + 1].number() || t[c + 1].text == "(")) {
                i = c + 1;
                ++depth;
                const std::optional<u64> v = atom();
                --depth;
                return v;
            }
            ++i, ++depth;
            const std::optional<u64> v = sum();
            --depth;
            if (!v || i >= t.size() || t[i].text != ")") return {};
            ++i;
            return v;
        }
        return {};
    }
    std::optional<u64> term() {
        std::optional<u64> v = atom();
        while (v && i < t.size() && t[i].text == "*") {
            ++i;
            const std::optional<u64> w = atom();
            if (!w) return {};
            v = *v * *w;
        }
        return v;
    }
    std::optional<u64> sum() {
        std::optional<u64> v = term();
        while (v && i < t.size() && (t[i].text == "+" || t[i].text == "-" || t[i].text == "|" || t[i].text == "<<")) {
            const std::string op = t[i++].text;
            const std::optional<u64> w = term();
            if (!w) return {};
            v = op == "+" ? *v + *w : op == "-" ? *v - *w : op == "|" ? *v | *w : *w < 64 ? *v << *w : 0;
        }
        return v;
    }
};

// How a register is written in source, a row for each: the pieces between
// blanks, P where the peripheral's name goes and R where the register's
// does (each between "_" or the piece's ends), the rest as it is but for
// upper and lower case.
struct Spelling {
    std::string_view of, form;
    bool rust = false;    // (only in Rust)
    bool exact = false;   // (the peripheral as the SVD writes it, or in capitals: "timer.count" is most likely a variable's member)
};
constexpr Spelling kSpellings[] = {
    {"CMSIS", "P -> R"},
    {"CMSIS on ARMv8-M", "P_NS -> R"},
    {"CMSIS on ARMv8-M", "P_S -> R"},
    {"Nordic's MDK", "NRF_P -> R"},
    {"the Pico SDK", "P_hw -> R"},
    {"the Pico SDK's secure and non-secure blocks", "P_ns_hw -> R"},
    {"Rust's PAC crates, through a pointer", "P :: ptr ( ) ) . R", true},
    {"Rust's PAC crates", "P . R", true},
    {"ESP-IDF's register structs", "P . R", false, true},
    {"ESP-IDF", "P_R_REG"},
    {"TI's TivaWare", "P_R_R"},
    {"LiteX", "P_R_write"},
    {"LiteX", "P_R_read"},
    {"LiteX", "CSR_P_R_ADDR"},
    {"OpenTitan's and PULP's regtool", "P_R_REG_OFFSET"},
    {"Vivado's IP drivers, PeakRDL's headers", "P_R_OFFSET"},
    {"a header of addresses", "P_R_ADDR"},
    {"SiFive", "P_REG ( R )"},
    {"GigaDevice", "R ( P )"},
    {"a header of one name a register", "P_R", false, true},
};

// The functions a register is read or written through by its address, and
// which of their arguments that is.
struct Accessor {
    std::string_view of, name;
    size_t address = 0;
};
constexpr Accessor kAccessors[] = {
    {"Xilinx", "Xil_Out8"}, {"Xilinx", "Xil_Out16"}, {"Xilinx", "Xil_Out32"}, {"Xilinx", "Xil_Out64"},
    {"Xilinx", "Xil_In8"}, {"Xilinx", "Xil_In16"}, {"Xilinx", "Xil_In32"}, {"Xilinx", "Xil_In64"},
    {"LiteX", "csr_write_simple", 1}, {"LiteX", "csr_read_simple"},
    {"Linux, Zephyr", "writeb", 1}, {"Linux", "writew", 1}, {"Linux", "writel", 1}, {"Linux", "writeq", 1}, {"Linux", "writel_relaxed", 1},
    {"Linux", "readb"}, {"Linux", "readw"}, {"Linux", "readl"}, {"Linux", "readq"}, {"Linux", "readl_relaxed"},
    {"Linux", "iowrite8", 1}, {"Linux", "iowrite16", 1}, {"Linux", "iowrite32", 1}, {"Linux", "ioread8"}, {"Linux", "ioread16"}, {"Linux", "ioread32"},
    {"Zephyr", "sys_write8", 1}, {"Zephyr", "sys_write16", 1}, {"Zephyr", "sys_write32", 1}, {"Zephyr", "sys_read8"}, {"Zephyr", "sys_read16"}, {"Zephyr", "sys_read32"},
    {"Arm's Trusted Firmware", "mmio_write_32"}, {"Arm's Trusted Firmware", "mmio_read_32"},
    {"Altera", "IOWR_32DIRECT"}, {"Altera", "IORD_32DIRECT"},
};

struct Pattern {
    const Spelling* row = nullptr;
    std::vector<std::string> pieces;
};

const std::vector<Pattern>& patterns() {
    static const std::vector<Pattern> all = [] {
        std::vector<Pattern> out;
        for (const Spelling& s : kSpellings) {
            Pattern p;
            p.row = &s;
            for (size_t at = 0; at < s.form.size();) {
                const size_t sp = std::min(s.form.find(' ', at), s.form.size());
                p.pieces.emplace_back(s.form.substr(at, sp - at));
                at = sp + 1;
            }
            out.push_back(std::move(p));
        }
        return out;
    }();
    return all;
}

// A piece of a pattern split at its "_": which parts are holes.
std::vector<std::string_view> parts_of(std::string_view piece) {
    std::vector<std::string_view> out;
    for (size_t at = 0; at <= piece.size();) {
        const size_t u = std::min(piece.find('_', at), piece.size());
        out.push_back(piece.substr(at, u - at));
        at = u + 1;
    }
    return out;
}

// What a name gives a piece's holes: every way to cut it (a "P_R" may be cut
// at each of its "_"), as (peripheral, register).
struct Cut {
    std::string_view p, r;
};
std::vector<Cut> cuts_of(std::string_view piece, std::string_view name) {
    const std::vector<std::string_view> parts = parts_of(piece);
    const auto hole = [](std::string_view s) { return s == "P" || s == "R"; };
    size_t first = 0, last = parts.size();
    while (first < last && !hole(parts[first])) {  // (what is before the holes: "CSR_")
        const std::string_view lit = parts[first];
        if (name.size() <= lit.size() + 1 || !same_nocase(name.substr(0, lit.size()), lit) || name[lit.size()] != '_') return {};
        name.remove_prefix(lit.size() + 1);
        ++first;
    }
    while (last > first && !hole(parts[last - 1])) {
        const std::string_view lit = parts[last - 1];
        if (name.size() <= lit.size() + 1 || !same_nocase(name.substr(name.size() - lit.size()), lit) || name[name.size() - lit.size() - 1] != '_') return {};
        name.remove_suffix(lit.size() + 1);
        --last;
    }
    if (first == last) return {};
    if (last - first == 1) return parts[first] == "P" ? std::vector<Cut>{{name, {}}} : std::vector<Cut>{{{}, name}};
    std::vector<Cut> out;  // ("P_R")
    for (size_t u = name.find('_', 1); u != std::string_view::npos && u + 1 < name.size(); u = name.find('_', u + 1)) out.push_back({name.substr(0, u), name.substr(u + 1)});
    return out;
}

// The line's names with the project's macros in their places, each piece
// where the macro was; macros in macros too, a few levels down.
void expand(const std::vector<Token>& in, const RegMacros& macros, int depth, std::vector<Token>* out) {
    constexpr size_t kMost = 4096;
    for (size_t i = 0; i < in.size() && out->size() < kMost; ++i) {
        const Token& t = in[i];
        const auto it = depth < 12 && t.name() ? macros.find(t.text) : macros.end();
        if (it == macros.end() || it->second.body.empty()) {
            out->push_back(t);
            continue;
        }
        const RegMacro& m = it->second;
        u32 end = t.end;
        std::vector<std::vector<Token>> args;
        if (m.call) {
            size_t j = i + 1;
            if (j >= in.size() || in[j].text != "(") {
                out->push_back(t);
                continue;
            }
            int deep = 0;
            args.emplace_back();
            for (; j < in.size(); ++j) {
                const std::string& x = in[j].text;
                if (x == "(" && deep++ == 0) continue;
                if (x == ")" && --deep == 0) break;
                if (x == "," && deep == 1) args.emplace_back();
                else args.back().push_back(in[j]);
            }
            if (j >= in.size()) {  // (its ")" is on another line)
                out->push_back(t);
                continue;
            }
            end = in[j].end;
            i = j;
        }
        std::vector<Token> body;
        for (Token& b : tokens_of(m.body)) {
            const auto p = std::ranges::find(m.params, b.text);
            if (m.call && p != m.params.end() && static_cast<size_t>(p - m.params.begin()) < args.size()) {
                for (Token a : args[static_cast<size_t>(p - m.params.begin())]) a.begin = t.begin, a.end = end, body.push_back(std::move(a));
            } else {
                b.begin = t.begin, b.end = end;
                body.push_back(std::move(b));
            }
        }
        // (A macro that names itself is not expanded again: its own name is left out of what is looked up.)
        if (std::ranges::any_of(body, [&](const Token& b) { return b.text == t.text; })) {
            out->insert(out->end(), body.begin(), body.end());
            continue;
        }
        expand(body, macros, depth + 1, out);
    }
}

// "*(volatile uint32_t *)0x40020014" and "*(...)(BASE + 0x14)" from token i
// (the "*"): the address, `end` the last token's.
std::optional<u64> cast_address(const std::vector<Token>& t, size_t i, size_t* end) {
    if (t[i].text != "*") return {};
    size_t j = i + 1, open = 0;
    while (j < t.size() && t[j].text == "(") ++j, ++open;  // ("*((volatile u32 *)0x...)")
    if (!open || j >= t.size() || !t[j].name()) return {};
    size_t names = 0;
    while (j < t.size() && t[j].name()) ++j, ++names;
    if (!names || j >= t.size() || t[j].text != "*") return {};
    ++j;
    while (j < t.size() && t[j].name()) ++j;  // ("* const")
    if (j >= t.size() || t[j].text != ")") return {};
    Sum s{t, j + 1};
    const std::optional<u64> v = open > 1 ? s.sum() : s.atom();
    if (!v) return {};
    *end = s.i;
    return v;
}

// "Xil_Out32(0x40000000 + 0x4, 1)" from token i (the accessor's name): the
// address it is given, `end` the token after its argument.
std::optional<u64> accessor_address(const std::vector<Token>& t, size_t i, size_t* end) {
    if (i + 2 >= t.size() || t[i + 1].text != "(") return {};
    const auto row = std::ranges::find(kAccessors, t[i].text, &Accessor::name);
    if (row == std::end(kAccessors)) return {};
    size_t at = i + 2, arg = 0;
    for (int deep = 0; arg < row->address && at < t.size(); ++at) {
        const std::string& x = t[at].text;
        if (x == "(") ++deep;
        else if (x == ")" && deep-- == 0) return {};
        else if (x == "," && deep == 0) ++arg;
    }
    Sum s{t, at};
    std::optional<u64> v = s.sum();
    if (!v || s.i >= t.size()) return {};
    if (row->name.ends_with("DIRECT") && t[s.i].text == ",") {  // (a base, and an offset)
        Sum o{t, s.i + 1};
        const std::optional<u64> by = o.sum();
        if (!by || o.i >= t.size()) return {};
        v = *v + *by, s.i = o.i;
    }
    if (t[s.i].text != "," && t[s.i].text != ")") return {};
    *end = s.i;
    return v;
}

// A name with the digits it ends in taken off ("GPIO0", "UART1").
std::string_view undigited(std::string_view s) {
    while (!s.empty() && std::isdigit(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

}  // namespace

std::vector<RegToken> reg_tokens(std::string_view line) { return tokens_of(line); }
std::vector<RegToken> reg_expanded(const std::vector<RegToken>& tokens, const RegMacros& macros) {
    std::vector<RegToken> out;
    expand(tokens, macros, 0, &out);
    return out;
}
std::optional<u64> reg_number(std::string_view text) { return number_of(text); }
bool reg_accessor(std::string_view name) { return std::ranges::find(kAccessors, name, &Accessor::name) != std::end(kAccessors); }

void reg_macros(std::string_view text, RegMacros* out, std::vector<std::string>* includes) {
    for (size_t at = 0; at < text.size();) {
        size_t nl = std::min(text.find('\n', at), text.size());
        std::string_view l = text.substr(at, nl - at);
        const size_t from = l.find_first_not_of(" \t");
        if (from == std::string_view::npos || l[from] != '#') {
            at = nl + 1;
            continue;
        }
        std::string whole;  // (its lines joined where each ends in a backslash)
        for (;;) {
            while (!l.empty() && l.back() == '\r') l.remove_suffix(1);
            const bool more = !l.empty() && l.back() == '\\';
            if (more) l.remove_suffix(1);
            whole += l;
            at = nl + 1;
            if (!more || at >= text.size()) break;
            nl = std::min(text.find('\n', at), text.size());
            l = text.substr(at, nl - at);
        }
        std::string_view d(whole);
        d.remove_prefix(d.find('#') + 1);
        while (!d.empty() && (d[0] == ' ' || d[0] == '\t')) d.remove_prefix(1);
        const auto skip = [&](std::string_view w) {
            if (!d.starts_with(w) || (d.size() > w.size() && word_char(d[w.size()]))) return false;
            d.remove_prefix(w.size());
            while (!d.empty() && (d[0] == ' ' || d[0] == '\t')) d.remove_prefix(1);
            return true;
        };
        if (skip("include")) {
            if (includes && d.size() > 2 && (d[0] == '"' || d[0] == '<')) {
                const size_t e = d.find(d[0] == '"' ? '"' : '>', 1);
                if (e != std::string_view::npos) includes->emplace_back(d.substr(1, e - 1));
            }
            continue;
        }
        if (!skip("define")) continue;
        size_t n = 0;
        while (n < d.size() && word_char(d[n])) ++n;
        if (!n) continue;
        const std::string name(d.substr(0, n));
        d.remove_prefix(n);
        RegMacro m;
        if (!d.empty() && d[0] == '(') {
            const size_t close = d.find(')');
            if (close == std::string_view::npos) continue;
            m.call = true;
            std::string p;
            for (const char c : d.substr(1, close - 1)) {
                if (c == ',') m.params.push_back(std::exchange(p, {}));
                else if (word_char(c)) p += c;
            }
            if (!p.empty()) m.params.push_back(std::move(p));
            d.remove_prefix(close + 1);
        }
        while (!d.empty() && std::isspace(static_cast<unsigned char>(d[0]))) d.remove_prefix(1);
        while (!d.empty() && std::isspace(static_cast<unsigned char>(d.back()))) d.remove_suffix(1);
        if (d.size() > 4000) continue;  // (no register's)
        m.body = std::string(d);
        (*out)[name] = std::move(m);
    }
}

RegIndex::RegIndex(std::shared_ptr<const Svd> svd) : svd_(std::move(svd)) {
    // (The names as the SVD writes them first, then what else each may go by, where no other has that name.)
    for (const SvdPeripheral& p : svd_->peripherals) peripherals_.emplace(upper(p.name), &p);
    std::map<std::string, std::vector<const SvdPeripheral*>, std::less<>> numbered;  // ("UART": UART0, UART1)
    for (const SvdPeripheral& p : svd_->peripherals) {
        const std::string n = upper(p.name);
        for (const std::string_view end : {"_NS", "_S"})  // (a security state's own copy, as some name them)
            if (n.ends_with(end)) peripherals_.emplace(n.substr(0, n.size() - end.size()), &p);
        numbered[std::string(undigited(n))].push_back(&p);
    }
    for (const auto& [bare, those] : numbered) {
        if (!bare.empty()) families_.emplace(bare, those[0]);
        if (bare.empty() || those.size() != 1) continue;  // ("GPIO" for the only GPIO0, and "GPIO0" for the only GPIO)
        peripherals_.emplace(bare, those[0]);
        peripherals_.emplace(bare + "0", those[0]);
    }
    for (const SvdPeripheral& p : svd_->peripherals) {
        auto& regs = regs_[&p];
        for (const SvdRegister& r : p.registers) {
            regs.emplace(upper(r.name), &r);
            by_address_.emplace(r.address, At{&p, &r});
        }
        // ("RCC_CSR" in RCC, "UARTDR" in UART0: also by what is after the
        // peripheral's or its group's name; "ISER[0]" and "BRR.BRR0" also
        // as ISER0 and BRR0.)
        const std::string n = upper(p.name), g = upper(p.group);
        for (const SvdRegister& r : p.registers) {
            const std::string full = upper(r.name);
            for (const std::string_view before : {std::string_view(n), std::string_view(g), undigited(n)}) {
                if (before.empty() || full.size() <= before.size() || !full.starts_with(before)) continue;
                std::string_view rest = std::string_view(full).substr(before.size());
                if (rest[0] == '_') rest.remove_prefix(1);
                if (!rest.empty() && !std::isdigit(static_cast<unsigned char>(rest[0]))) regs.emplace(std::string(rest), &r);
            }
            std::string flat;
            for (const char c : full)
                if (c == '.') flat += '_';
                else if (c != '[' && c != ']') flat += c;
            regs.emplace(flat, &r);
        }
    }
}

RegIndex::At RegIndex::look(std::string_view peripheral, std::string_view reg, bool exact, bool family) const {
    auto p = peripherals_.find(upper(peripheral));
    if (p == peripherals_.end() && family) {
        if (const auto f = families_.find(upper(peripheral)); f != families_.end()) p = peripherals_.find(upper(f->second->name)), exact = false;
    }
    if (p == peripherals_.end()) return {};
    if (exact && peripheral != p->second->name && peripheral != upper(peripheral)) return {};
    const auto& regs = regs_.at(p->second);
    const std::string name = upper(reg);
    if (const auto r = regs.find(name); r != regs.end()) return {p->second, r->second};
    // (The register with the family's name before it: "GPIO_OCTL" of GPIOA,
    // "UART_REG_TXCTRL" of UART0.)
    const std::string full = upper(p->second->name), group = upper(p->second->group);
    for (size_t u = name.find('_', 2); u != std::string::npos && u + 1 < name.size(); u = name.find('_', u + 1)) {
        std::string_view before(name.data(), u);
        const bool reg_word = before.ends_with("_REG");
        if (reg_word) before.remove_suffix(4);
        if (before == full || before == group || full.starts_with(before)) {
            if (const auto r = regs.find(name.substr(u + 1)); r != regs.end()) return {p->second, r->second};
        }
    }
    return {};
}

const SvdRegister* RegIndex::named(std::string_view peripheral, std::string_view reg, const SvdPeripheral** of) const {
    const At a = look(peripheral, reg, false);
    if (of) *of = a.peripheral;
    return a.reg;
}

namespace {

// The bits a line shifts something into ("1 << 5", "(3u << (5 * 2))"), and
// the names on it.
struct LineNames {
    std::vector<std::string> names;
    u64 bits = 0;
};

LineNames names_on(const std::vector<Token>& raw, const std::vector<Token>& expanded) {
    LineNames out;
    for (const Token& t : raw)
        if (t.name()) out.names.push_back(upper(t.text));
    for (size_t i = 0; i + 2 < expanded.size(); ++i) {
        if (!expanded[i].number() || expanded[i + 1].text != "<<") continue;
        const std::optional<u64> v = number_of(expanded[i].text);
        Sum s{expanded, i + 2};
        const std::optional<u64> by = s.atom();
        if (v && by && *by < 64) out.bits |= *v << *by;
    }
    return out;
}

bool field_named(const SvdRegister& r, const SvdField& f, const LineNames& on) {
    if ((on.bits & f.mask()) && !(f.width >= r.size)) return true;
    const std::string n = upper(f.name);
    if (n.empty() || f.width >= r.size || n == upper(r.name)) return false;
    for (std::string_view w : on.names) {
        for (const std::string_view end : {"_MSK", "_POS", "_MASK", "_SHIFT", "_BIT", "_BITS", "_LSB", "_M", "_S", "_V"})
            if (w.size() > end.size() && w.ends_with(end)) {
                w.remove_suffix(end.size());
                break;
            }
        if (w == n) return true;
        if (w.size() > n.size() + 1 && w.ends_with(n) && w[w.size() - n.size() - 1] == '_') return true;
        // (A value of it: USART_CR2_STOP_1, GPIO_MODER_MODER5_0.)
        const std::string_view bare = undigited(w);
        if (bare.size() < w.size() && bare.size() > n.size() + 1 && bare.back() == '_') {
            const std::string_view v = bare.substr(0, bare.size() - 1);
            if (v.size() > n.size() + 1 && v.ends_with(n) && v[v.size() - n.size() - 1] == '_') return true;
        }
    }
    return false;
}

}  // namespace

std::vector<RegUse> RegIndex::find(std::string_view line, const RegMacros& macros, std::string_view language) const { return find_in(line, macros, language, false); }

std::vector<RegUse> RegIndex::find_in(std::string_view line, const RegMacros& macros, std::string_view language, bool family) const {
    std::vector<RegUse> out;
    if (line.find_first_not_of(" \t") == std::string_view::npos) return out;
    const bool rust = language == "rust";
    if (!rust && line[line.find_first_not_of(" \t")] == '#') return out;  // (a macro's own definition, an #if)
    const std::vector<Token> raw = tokens_of(line);
    std::vector<Token> open;
    if (!macros.empty()) expand(raw, macros, 0, &open);

    const auto add = [&](u32 begin, u32 end, At a) {
        if (std::ranges::any_of(out, [&](const RegUse& u) { return u.reg == a.reg; })) return;
        out.push_back({begin, end, a.peripheral, a.reg, {}});
    };
    const auto scan = [&](const std::vector<Token>& t) {
        for (size_t i = 0; i < t.size();) {
            size_t next = i + 1;
            if (size_t end = 0; const std::optional<u64> a = cast_address(t, i, &end)) {
                if (const auto it = by_address_.find(*a); it != by_address_.end()) add(t[i].begin, t[end - 1].end, it->second);
                i = end;
                continue;
            }
            if (size_t end = 0; const std::optional<u64> a = accessor_address(t, i, &end)) {
                if (const auto it = by_address_.find(*a); it != by_address_.end()) add(t[i].begin, t[end - 1].end, it->second);
            }
            for (const Pattern& p : patterns()) {
                if ((p.row->rust && !rust) || i + p.pieces.size() > t.size()) continue;
                if (p.row->of.starts_with("ESP-IDF") && rust) continue;
                std::vector<Cut> cuts{{}};
                bool fits = true;
                for (size_t k = 0; k < p.pieces.size() && fits; ++k) {
                    const Token& tok = t[i + k];
                    const std::string& piece = p.pieces[k];
                    if (!word_char(piece[0])) {
                        fits = tok.text == piece;
                    } else if (!tok.name()) {
                        fits = false;
                    } else if (piece == "ptr") {
                        fits = tok.text == piece || tok.text == "PTR";
                    } else {
                        std::vector<Cut> with;
                        for (const Cut& c : cuts_of(piece, tok.text))
                            for (const Cut& had : cuts) with.push_back({c.p.empty() ? had.p : c.p, c.r.empty() ? had.r : c.r});
                        cuts = std::move(with);
                        fits = !cuts.empty();
                    }
                }
                if (!fits) continue;
                size_t last = i + p.pieces.size() - 1;
                At a;
                for (const Cut& c : cuts) {
                    // (One of an array: "NVIC->ISER[1]", "ISER1" or "ISER[1]" in the SVD; one with no number known is not one register.)
                    if (last + 3 < t.size() && t[last + 1].text == "[" && t[last + 3].text == "]") {
                        if (const std::optional<u64> n = t[last + 2].number() ? number_of(t[last + 2].text) : std::nullopt) a = look(c.p, std::string(c.r) + std::to_string(*n), p.row->exact, family);
                        if (a.reg) last += 3;
                    }
                    if (!a.reg) a = look(c.p, c.r, p.row->exact, family);
                    if (a.reg) break;
                }
                if (!a.reg) continue;
                add(t[i].begin, t[last].end, a);
                next = last + 1;
                break;
            }
            i = next;
        }
    };
    scan(raw);
    if (!open.empty()) scan(open);
    std::ranges::stable_sort(out, {}, &RegUse::begin);
    if (out.empty()) return out;
    const LineNames on = names_on(raw, open.empty() ? raw : open);
    for (RegUse& u : out)
        for (const SvdField& f : u.reg->fields)
            if (field_named(*u.reg, f, on)) u.fields.push_back(&f);
    return out;
}

std::optional<RegUse> RegIndex::at(std::string_view line, size_t col, const RegMacros& macros, std::string_view language) const {
    // (A macro's definition: read as if its name were used.)
    size_t from = line.find_first_not_of(" \t");
    const bool defines = language != "rust" && from != std::string_view::npos && line[from] == '#';
    const std::vector<RegUse> uses = find_in(line, macros, language, true);
    for (const RegUse& u : uses)
        if (col >= u.begin && col < u.end) return u;
    const std::vector<Token> t = tokens_of(line);
    const Token* here = nullptr;
    for (const Token& x : t)
        if (x.name() && col >= x.begin && col <= x.end) here = &x;
    if (defines && (!here || here->text == "define")) here = t.size() > 2 && t[1].text == "define" ? &t[2] : nullptr;
    if (here) {
        const auto of = [&](At a) { return RegUse{here->begin, here->end, a.peripheral, a.reg, {}}; };
        // Its value an address.
        std::vector<Token> open;
        expand({*here}, macros, 0, &open);
        if (!(open.size() == 1 && open[0].name())) {
            Sum s{open, 0};
            if (const std::optional<u64> v = s.sum(); v && s.i == open.size())
                if (const auto it = by_address_.find(*v); it != by_address_.end()) return of(it->second);
        }
        // Its name a register's, or one of its fields'.
        for (const RegMacros& with : {macros, RegMacros{}})
            if (const std::vector<RegUse> named = find_in(here->text, with, language, true); !named.empty()) return of({named[0].peripheral, named[0].reg});
        std::string n = upper(here->text);
        for (const std::string_view end : {"_MSK", "_POS", "_MASK", "_SHIFT", "_BIT", "_BITS", "_LSB", "_OFFSET", "_WIDTH", "_RESET", "_FIELD", "_BM", "_BP"})
            if (n.size() > end.size() && n.ends_with(end)) {
                n.resize(n.size() - end.size());
                break;
            }
        for (size_t cut = n.rfind('_'); cut != std::string::npos && cut > 0; cut = n.rfind('_', cut - 1)) {
            const std::string_view field = std::string_view(n).substr(cut + 1), head = std::string_view(n).substr(0, cut);
            for (size_t u = head.find('_', 1); u != std::string_view::npos && u + 1 < head.size(); u = head.find('_', u + 1)) {
                const At a = look(head.substr(0, u), head.substr(u + 1), false, true);
                if (!a.reg) continue;
                for (const SvdField& f : a.reg->fields)
                    if (upper(f.name) == field) {
                        RegUse r = of(a);
                        r.fields.push_back(&f);
                        return r;
                    }
            }
        }
    }
    if (uses.size() == 1) return uses[0];
    return {};
}

bool RegIndex::names(std::string_view line, const RegMacros& macros, std::string_view language, const std::vector<const SvdRegister*>& those, RegUse* use) const {
    const size_t from = line.find_first_not_of(" \t");
    if (from == std::string_view::npos) return false;
    const auto wanted = [&](const RegUse& u) { return std::ranges::find(those, u.reg) != those.end(); };
    // (One of a family the line does not say which of: the one of its name among those wanted.)
    const auto alike = [&](const RegUse& u) {
        return std::ranges::any_of(those, [&](const SvdRegister* r) {
            if (r->name != u.reg->name) return false;
            const auto it = by_address_.find(r->address);
            return it != by_address_.end() && upper(undigited(it->second.peripheral->name)) == upper(undigited(u.peripheral->name));
        });
    };
    if (language != "rust" && line[from] == '#') {
        const std::vector<Token> t = tokens_of(line);
        // (A peripheral's base is its first register's address too: not that register's name.)
        if (t.size() < 3 || t[1].text != "define" || upper(t[2].text).ends_with("BASE")) return false;
        const std::optional<RegUse> u = at(line, t[2].begin, macros, language);
        if (!u || !(wanted(*u) || alike(*u))) return false;
        return *use = *u, true;
    }
    const std::vector<RegUse> own = find_in(line, macros, language, false);
    for (const RegUse& u : own)
        if (wanted(u)) return *use = u, true;
    if (!own.empty()) return false;
    for (const RegUse& u : find_in(line, macros, language, true))
        if (alike(u)) return *use = u, true;
    return false;
}

bool reg_each_file(const std::vector<RegText>& files, const std::vector<RegMacros>* own, const std::function<bool()>& stop, const std::function<void(size_t, const RegMacros&)>& with) {
    // Each file's own macros and includes, and where a header's name leads.
    struct Read {
        RegMacros macros;
        std::vector<std::string> includes;
    };
    std::vector<Read> read(files.size());
    std::multimap<std::string, size_t, std::less<>> by_leaf;
    const auto leaf = [](std::string_view p) { return p.substr(p.rfind('/') == std::string_view::npos ? 0 : p.rfind('/') + 1); };
    for (size_t i = 0; i < files.size(); ++i) {
        if (files[i].language == "rust") continue;
        reg_macros(files[i].text, &read[i].macros, &read[i].includes);
        if (own) read[i].macros = (*own)[i];
        by_leaf.emplace(std::string(leaf(files[i].path)), i);
    }
    const auto resolve = [&](std::string_view name, const std::string& from) -> size_t {
        const std::string_view dir = std::string_view(from).substr(0, from.size() - leaf(from).size());
        size_t best = files.size(), shared = 0;
        const auto [a, b] = by_leaf.equal_range(leaf(name));
        for (auto it = a; it != b; ++it) {  // (of several of the name, the one nearest the file that includes it)
            const std::string_view p = files[it->second].path;
            if (p != name && !p.ends_with("/" + std::string(name)) && name.find("..") == std::string_view::npos) continue;
            const size_t same = static_cast<size_t>(std::ranges::mismatch(p, dir).in1 - p.begin()) + 1;
            if (same > shared) best = it->second, shared = same;
        }
        return best;
    };
    for (size_t i = 0; i < files.size(); ++i) {
        if (stop && stop()) return false;
        RegMacros macros = read[i].macros;
        std::set<size_t> seen{i};
        std::vector<size_t> todo{i};
        while (!todo.empty()) {
            const size_t f = todo.back();
            todo.pop_back();
            for (const std::string& inc : read[f].includes)
                if (const size_t h = resolve(inc, files[f].path); h < files.size() && seen.insert(h).second) {
                    macros.insert(read[h].macros.begin(), read[h].macros.end());
                    todo.push_back(h);
                }
        }
        with(i, macros);
    }
    return true;
}

std::vector<RegHit> reg_hits(const RegIndex& index, const std::vector<RegText>& files, const std::vector<const SvdRegister*>& those, const std::function<bool()>& stop) {
    std::vector<RegHit> uses, defines;
    const auto one = [&](size_t i, const RegMacros& macros) {
        const std::string_view text = files[i].text;
        u32 line = 0;
        for (size_t at = 0; at < text.size(); ++line) {
            const size_t nl = std::min(text.find('\n', at), text.size());
            std::string_view l = text.substr(at, nl - at);
            at = nl + 1;
            while (!l.empty() && l.back() == '\r') l.remove_suffix(1);
            // (Nothing on it that could name one.)
            if (l.size() > 2000 || (l.find('_') == l.npos && l.find("->") == l.npos && l.find('.') == l.npos && l.find('*') == l.npos && l.find('(') == l.npos)) continue;
            if ((line & 1023) == 0 && stop && stop()) return;
            RegUse u;
            if (!index.names(l, macros, files[i].language, those, &u)) continue;
            const bool def = l[l.find_first_not_of(" \t")] == '#' && files[i].language != "rust";
            (def ? defines : uses).push_back({files[i].path, std::string(l), line, u.begin, u.end - u.begin, def});
        }
    };
    if (!reg_each_file(files, nullptr, stop, one)) return {};
    uses.insert(uses.end(), std::make_move_iterator(defines.begin()), std::make_move_iterator(defines.end()));
    return uses;
}

std::string reg_name(const RegUse& use, bool full) { return full ? use.peripheral->name + "." + use.reg->name : use.reg->name; }

std::vector<RegWord> reg_words(const RegUse& use, u64 value, const u64* before, bool full, size_t most) {
    const SvdRegister& r = *use.reg;
    std::vector<RegWord> out;
    out.push_back({reg_name(use, full) + " = ", RegWord::kQuiet});
    char b[24];
    std::snprintf(b, sizeof b, "0x%0*llx", static_cast<int>(std::min<u32>((r.size + 3) / 4, 16)), static_cast<unsigned long long>(value));
    out.push_back({b, before && *before != value ? RegWord::kChanged : RegWord::kValue});
    std::vector<const SvdField*> shown = use.fields;
    size_t left = 0;
    if (shown.empty()) {
        std::vector<const SvdField*> others;
        for (const SvdField& f : r.fields) {
            if (f.width >= r.size) continue;  // (the whole of it: the value says it)
            if (before && svd_field_value(f, *before) != svd_field_value(f, value)) shown.push_back(&f);
            else if (svd_field_value(f, value)) others.push_back(&f);
        }
        shown.insert(shown.end(), others.begin(), others.end());
    }
    if (shown.size() > most) left = shown.size() - most, shown.resize(most);
    std::ranges::stable_sort(shown, std::greater{}, &SvdField::lsb);
    for (const SvdField* f : shown) {
        const u64 v = svd_field_value(*f, value);
        std::string said = svd_value_name(*f, v);
        if (said.size() > 24) said.resize(24);
        // (A name that only repeats the number ("0", "B_0x1") says no more than it.)
        if (said.empty() || std::isdigit(static_cast<unsigned char>(said[0])) || said.starts_with("B_0x")) {
            std::snprintf(b, sizeof b, v > 9 ? "0x%llx" : "%llu", static_cast<unsigned long long>(v));
            said = b;
        }
        out.push_back({"  " + f->name + "=", RegWord::kQuiet});
        out.push_back({said, before && svd_field_value(*f, *before) != v ? RegWord::kChanged : RegWord::kValue});
    }
    if (left) out.push_back({"  +" + std::to_string(left), RegWord::kQuiet});
    return out;
}

std::string reg_unread(const SvdRegister& r) {
    if (r.read_clears) return "not read: reading it changes it";
    if (r.access == "write-only" || r.access == "writeOnce") return "write only";
    return {};
}

std::vector<LiveSpan> reg_spans(const std::vector<const SvdRegister*>& regs, u32 most) {
    std::vector<LiveSpan> all;
    for (const SvdRegister* r : regs) {
        const u32 bits = r->size <= 8 ? 8 : r->size <= 16 ? 16 : 32;  // (a 64-bit one in two halves: a 32-bit bus has no wider access)
        all.push_back({r->address, r->size <= 32 ? bits / 8 : r->size / 8, bits});
    }
    std::ranges::sort(all, [](const LiveSpan& a, const LiveSpan& b) { return a.addr != b.addr ? a.addr < b.addr : a.len > b.len; });
    std::vector<LiveSpan> out;
    for (const LiveSpan& s : all) {
        if (!out.empty()) {
            LiveSpan& o = out.back();
            if (s.addr + s.len <= o.addr + o.len) continue;  // (the same one again)
            if (s.width == o.width && s.addr == o.addr + o.len && o.len + s.len <= most) {
                o.len += s.len;
                continue;
            }
        }
        out.push_back(s);
    }
    return out;
}

bool reg_from(const std::map<u64, std::string>& got, const SvdRegister& r, u64* value) {
    const u32 len = std::min<u32>(std::max<u32>(r.size / 8, 1), 8);
    auto it = got.upper_bound(r.address);
    if (it == got.begin()) return false;
    --it;
    const u64 at = r.address - it->first;
    if (at + len > it->second.size()) return false;
    u64 v = 0;
    for (u32 i = len; i-- > 0;) v = v << 8 | static_cast<u8>(it->second[static_cast<size_t>(at) + i]);
    *value = v;
    return true;
}

}  // namespace blit

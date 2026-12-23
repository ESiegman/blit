// The firmware held against the register maps (regagree.hpp): the constants
// its headers name for a register (its offset or address, its reset value,
// its fields' masks and places), the structs laid over a peripheral, and
// what its code does with each register. How a constant's name says what it
// is, how a type says its size and its access, and how a function's name
// says which way it goes are rows of tables, whoever wrote the header.
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <optional>
#include <set>
#include <unordered_map>
#include <utility>

#include "regagree.hpp"
#include "regsource.hpp"

namespace blit {

namespace {

using What = RegDiffer::What;
using Tokens = std::vector<RegToken>;

std::string upper(std::string_view s) {
    std::string o(s);
    for (char& c : o) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return o;
}
bool is_word(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

std::string hex(u64 v) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%llx", static_cast<unsigned long long>(v));
    return b;
}

// A name as its words, whatever it is written like: "TIMER__CTRL__EN",
// "kTimerCtrlEn" and "chan[2].ctrl" are TIMER_CTRL_EN and CHAN2_CTRL.
std::string words_of(std::string_view name) {
    std::string o;
    const bool k = name.size() > 2 && name[0] == 'k' && std::isupper(static_cast<unsigned char>(name[1]));
    for (size_t i = k ? 1 : 0; i < name.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(name[i]);
        if (c == '[' || c == ']') continue;
        if (!std::isalnum(c)) {
            if (!o.empty() && o.back() != '_') o += '_';
            continue;
        }
        if (i && std::isupper(c) && std::islower(static_cast<unsigned char>(name[i - 1])) && !o.empty() && o.back() != '_') o += '_';
        o += static_cast<char>(std::toupper(c));
    }
    while (!o.empty() && o.back() == '_') o.pop_back();
    return o;
}
bool has_words(std::string_view name, std::string_view word) {
    for (size_t at = name.find(word); at != name.npos; at = name.find(word, at + 1))
        if ((!at || name[at - 1] == '_') && (at + word.size() == name.size() || name[at + word.size()] == '_')) return true;
    return false;
}

// ---------------------------------------------------------------- what is said

// What a constant's name says it is, by how it ends. The same end may be of
// a register or of a field ("_OFFSET"): each has the rows for it.
enum class Is : u8 { kAddress, kBase, kReset, kWidth, kMask, kShift, kBare };
struct Ending {
    std::string_view end;
    Is of_reg, of_field;
};
constexpr Ending kEndings[] = {
    {"_REG_OFFSET", Is::kAddress, Is::kBare},  // OpenTitan's regtool
    {"_FIELD_OFFSET", Is::kBare, Is::kShift},
    {"_FIELD_MASK", Is::kBare, Is::kMask},
    {"_FIELD_WIDTH", Is::kBare, Is::kWidth},
    {"_RESET_VALUE", Is::kReset, Is::kReset},
    {"_BASE_ADDRESS", Is::kBase, Is::kBare},
    {"_BASE_ADDR", Is::kBase, Is::kBare},
    {"_BASEADDR", Is::kBase, Is::kBare},      // Vivado's xparameters.h
    {"_BASE", Is::kBase, Is::kBare},
    {"_OFFSET", Is::kAddress, Is::kShift},    // (a field's: LiteX)
    {"_ADDRESS", Is::kAddress, Is::kBare},
    {"_ADDR", Is::kAddress, Is::kBare},
    {"_OFFS", Is::kAddress, Is::kShift},
    {"_OFS", Is::kAddress, Is::kShift},
    {"_REG", Is::kAddress, Is::kBare},
    {"_RESVAL", Is::kReset, Is::kReset},      // OpenTitan
    {"_RESET", Is::kReset, Is::kReset},       // PeakRDL, blit
    {"_DEFAULT", Is::kReset, Is::kReset},
    {"_RST", Is::kReset, Is::kReset},
    {"_WIDTH", Is::kWidth, Is::kWidth},
    {"_BITS", Is::kWidth, Is::kWidth},
    {"_BW", Is::kWidth, Is::kWidth},          // PeakRDL
    {"_SIZE", Is::kBare, Is::kWidth},         // LiteX (a register's counts words)
    {"_MASK", Is::kMask, Is::kMask},
    {"_MSK", Is::kMask, Is::kMask},           // CMSIS
    {"_BM", Is::kMask, Is::kMask},            // PeakRDL, AVR
    {"_SHIFT", Is::kBare, Is::kShift},
    {"_POS", Is::kBare, Is::kShift},          // CMSIS
    {"_LSB", Is::kBare, Is::kShift},
    {"_BP", Is::kBare, Is::kShift},           // PeakRDL, AVR
    {"_BIT", Is::kBare, Is::kShift},
};
// What a generator or a project writes before every name of its own.
constexpr std::string_view kBefore[] = {"CSR_", "XPAR_", "REG_", "SOC_", "HW_"};

// A type's bits, and how it may be used where it says so.
struct TypeRow {
    std::string_view name;
    u32 bits;            // 0: it says none itself
    bool no_write = false, no_read = false;
};
constexpr TypeRow kTypes[] = {
    {"uint8_t", 8}, {"int8_t", 8}, {"u8", 8}, {"char", 8}, {"i8", 8}, {"bool", 8}, {"vu8", 8}, {"byte", 8},
    {"uint16_t", 16}, {"int16_t", 16}, {"u16", 16}, {"short", 16}, {"i16", 16}, {"vu16", 16},
    {"uint32_t", 32}, {"int32_t", 32}, {"u32", 32}, {"int", 32}, {"unsigned", 32}, {"long", 32}, {"i32", 32}, {"vu32", 32}, {"alt_u32", 32},
    {"uint64_t", 64}, {"int64_t", 64}, {"u64", 64}, {"i64", 64}, {"vu64", 64},
    {"io_rw_8", 8}, {"io_rw_16", 16}, {"io_rw_32", 32}, {"io_ro_8", 8, true}, {"io_ro_16", 16, true}, {"io_ro_32", 32, true}, {"io_wo_8", 8, false, true}, {"io_wo_16", 16, false, true}, {"io_wo_32", 32, false, true},  // the Pico SDK
    {"RoReg8", 8, true}, {"RoReg", 32, true}, {"WoReg8", 8, false, true}, {"WoReg", 32, false, true}, {"RwReg8", 8}, {"RwReg", 32},  // Atmel
    {"volatile", 0}, {"const", 0, true}, {"signed", 0}, {"struct", 0}, {"union", 0}, {"mut", 0}, {"pub", 0},
    {"__I", 0, true}, {"__IM", 0, true}, {"__O", 0, false, true}, {"__OM", 0, false, true}, {"__IO", 0}, {"__IOM", 0},  // CMSIS
    {"__R", 0, true}, {"__W", 0, false, true}, {"__RW", 0},
    {"ReadOnly", 0, true}, {"RO", 0, true}, {"ReadPure", 0, true}, {"WriteOnly", 0, false, true}, {"WO", 0, false, true}, {"ReadWrite", 0}, {"RW", 0}, {"Volatile", 0}, {"VolatileCell", 0}, {"ReadPureWrite", 0},  // Rust's
};

// Which way a function goes, by a word of its name ("Xil_Out32", "timer0_load_write").
enum class Way : u8 { kNone, kRead, kWrite, kChange };
struct WayRow {
    std::string_view word;
    Way way;
};
constexpr WayRow kWays[] = {
    {"WRITE", Way::kWrite}, {"OUT", Way::kWrite}, {"STORE", Way::kWrite}, {"PUT", Way::kWrite}, {"POKE", Way::kWrite}, {"WR", Way::kWrite}, {"SET", Way::kWrite}, {"IOWR", Way::kWrite},
    {"READ", Way::kRead}, {"IN", Way::kRead}, {"LOAD", Way::kRead}, {"GET", Way::kRead}, {"PEEK", Way::kRead}, {"RD", Way::kRead}, {"IORD", Way::kRead},
    {"MODIFY", Way::kChange}, {"UPDATE", Way::kChange}, {"RMW", Way::kChange}, {"SETBITS", Way::kChange}, {"CLRBITS", Way::kChange},
};
Way way_of(std::string_view function) {
    const std::string w = upper(function);
    // ("writel", "ioread32": the word may have more after it.)
    const bool reads = w.find("READ") != w.npos, writes = w.find("WRITE") != w.npos;
    if (reads && writes) return Way::kChange;
    if (reads || writes) return reads ? Way::kRead : Way::kWrite;
    Way got = Way::kNone;
    std::string words = words_of(function) + "_", one;
    size_t n = 0;
    for (const char c : words) {
        if (c != '_') {
            if (!std::isdigit(static_cast<unsigned char>(c))) one += c;
            continue;
        }
        if (const auto* row = std::ranges::find(kWays, one, &WayRow::word); row != std::end(kWays)) {
            // ("set_bits" and "clear_bits" keep the others.)
            got = row->way == Way::kWrite && (words.find("BIT") != words.npos) ? Way::kChange : row->way;
            ++n;
        }
        one.clear();
    }
    return n == 1 ? got : Way::kNone;
}

// ---------------------------------------------------------------- numbers

// A constant's value, with C's operators in their order.
class Calc {
public:
    explicit Calc(const Tokens& t) : t_(t) {}
    std::optional<u64> all() {
        const std::optional<u64> v = level(0);
        return i_ == t_.size() ? v : std::nullopt;
    }
    std::optional<u64> next() { return level(0); }  // (what follows it is left)

private:
    bool is(std::string_view s, size_t k = 0) const { return i_ + k < t_.size() && t_[i_ + k].text == s; }
    std::optional<u64> level(int n) {
        static constexpr std::string_view kOps[][2] = {{"|", ""}, {"^", ""}, {"&", ""}, {"<<", ">>"}, {"+", "-"}, {"*", "/"}};
        if (n == 6) return one();
        std::optional<u64> v = level(n + 1);
        while (v && i_ < t_.size() && (is(kOps[n][0]) || (!kOps[n][1].empty() && is(kOps[n][1])))) {
            const char op = t_[i_++].text[0];
            const std::optional<u64> w = level(n + 1);
            if (!w || (op == '/' && !*w)) return {};
            switch (op) {
                case '|': v = *v | *w; break;
                case '^': v = *v ^ *w; break;
                case '&': v = *v & *w; break;
                case '<': v = *w < 64 ? *v << *w : 0; break;
                case '>': v = *w < 64 ? *v >> *w : 0; break;
                case '+': v = *v + *w; break;
                case '-': v = *v - *w; break;
                case '*': v = *v * *w; break;
                default: v = *v / *w; break;
            }
        }
        return v;
    }
    std::optional<u64> one() {
        if (i_ >= t_.size() || ++deep_ > 200) return {};
        std::optional<u64> v;
        const RegToken& t = t_[i_];
        if (t.number()) {
            v = reg_number(t.text), ++i_;
        } else if (t.text == "~" || t.text == "-" || t.text == "+") {
            ++i_;
            v = one();
            if (v) v = t.text == "~" ? ~*v : t.text == "-" ? 0 - *v : *v;
        } else if (t.text == "(") {
            // (A cast: only words and stars in it, and a value after it.)
            size_t c = i_ + 1;
            while (c < t_.size() && (t_[c].name() || t_[c].text == "*")) ++c;
            if (c > i_ + 1 && c + 1 < t_.size() && t_[c].text == ")" && (t_[c + 1].number() || t_[c + 1].name() || t_[c + 1].text == "(" || t_[c + 1].text == "~")) {
                i_ = c + 1;
                v = one();
            } else {
                ++i_;
                v = level(0);
                if (!is(")")) return {};
                ++i_;
            }
        } else if (t.name() && is("(", 1)) {  // (what every C library has, where no header among the files says it)
            const std::string name = t.text;
            i_ += 2;
            const std::optional<u64> a = level(0);
            std::optional<u64> b;
            if (is(",")) {
                ++i_;
                if (name == "_AC" || name == "_UL") {
                    while (i_ < t_.size() && !is(")")) ++i_;
                } else
                    b = level(0);
            }
            if (!a || !is(")")) return {};
            ++i_;
            if (name == "BIT" || name == "_BV" || name == "BIT_ULL" || name == "_BITUL") v = *a < 64 ? u64{1} << *a : 0;
            else if ((name == "GENMASK" || name == "GENMASK_ULL") && b && *a >= *b && *a < 64) v = (~u64{0} >> (63 - *a)) & (~u64{0} << *b);
            else if (name == "UINT32_C" || name == "UINT64_C" || name == "U" || name == "UL" || name == "_AC" || name == "_UL" || name == "_u") v = a;
        }
        while (v && is("as") && i_ + 1 < t_.size()) i_ += 2;  // (Rust's cast)
        --deep_;
        return v;
    }
    const Tokens& t_;
    size_t i_ = 0;
    int deep_ = 0;
};

// ---------------------------------------------------------------- a source

// A text with what is no code as blanks (comments, strings, and a
// preprocessor's lines), every byte where it was.
std::string code_of(std::string_view s, bool rust) {
    std::string o(s);
    const auto blank = [&](size_t from, size_t to) {
        for (size_t k = from; k < std::min(to, o.size()); ++k)
            if (o[k] != '\n') o[k] = ' ';
    };
    bool fresh = true;  // (nothing on the line yet)
    for (size_t i = 0; i < s.size();) {
        size_t e = i + 1;
        const std::string_view rest = s.substr(i);
        if (rest.starts_with("//")) blank(i, e = std::min(s.find('\n', i), s.size()));
        else if (rest.starts_with("/*")) e = s.find("*/", i + 2), e = e == s.npos ? s.size() : e + 2, blank(i, e);
        else if (s[i] == '#' && fresh && !rust) {
            for (e = i; e < s.size() && s[e] != '\n'; ++e)
                if (s[e] == '\\' && e + 1 < s.size()) e += s[e + 1] == '\r' ? 2 : 1;
            blank(i, e);
        } else if (s[i] == '"' || (s[i] == '\'' && !(i && is_word(s[i - 1])))) {
            size_t q = i + 1;
            while (q < s.size() && s[q] != s[i] && s[q] != '\n') q += s[q] == '\\' ? 2 : 1;
            if (q < s.size() && s[q] == s[i] && !(rust && s[i] == '\'' && q > i + 4)) blank(i, e = q + 1);
        }
        fresh = i < s.size() && (s[i] == '\n' || (fresh && std::isspace(static_cast<unsigned char>(s[i]))));
        i = e;
    }
    return o;
}

struct Lines {
    std::vector<size_t> starts{0};
    explicit Lines(std::string_view s) {
        for (size_t i = 0; i < s.size(); ++i)
            if (s[i] == '\n') starts.push_back(i + 1);
    }
    HdlPlace at(const std::string& file, size_t byte) const {
        const size_t l = static_cast<size_t>(std::ranges::upper_bound(starts, byte) - starts.begin());
        return {file, static_cast<u32>(l), static_cast<u32>(byte - starts[l - 1]) + 1};
    }
};

// A constant a source gives a value to.
struct Constant {
    std::string name;
    RegMacro value;
    size_t at = 0;
};

size_t matching(const Tokens& t, size_t open) {  // (the bracket that closes one; the end where none does)
    const std::string& a = t[open].text;
    const std::string_view b = a == "(" ? ")" : a == "[" ? "]" : a == "{" ? "}" : ">";
    int deep = 0;
    for (size_t k = open; k < t.size(); ++k) {
        if (t[k].text == a) ++deep;
        else if (t[k].text == b && --deep == 0) return k;
    }
    return t.size();
}

// Those of its #define lines, and of its code: "constexpr uint32_t kCtrl =
// 0x4;", an enum's, Rust's "const CTRL: usize = 0x4;".
std::vector<Constant> constants_of(std::string_view text, const std::string& code, const Tokens& t, bool rust) {
    std::vector<Constant> out;
    for (size_t at = 0; !rust && at < text.size();) {
        size_t end = at;
        while (end < text.size() && text[end] != '\n') {
            if (text[end] == '\\' && end + 1 < text.size()) end += text[end + 1] == '\r' ? 2 : 1;
            ++end;
        }
        end = std::min(end, text.size());
        const std::string_view line = text.substr(at, end - at);
        const size_t hash = line.find_first_not_of(" \t"), def = line.find("define");
        if (hash != line.npos && line[hash] == '#' && def != line.npos && line.find_first_not_of(" \t", hash + 1) == def) {
            RegMacros one;
            reg_macros(line, &one);
            for (auto& [name, m] : one) out.push_back({name, std::move(m), at + line.find(name, def + 6)});
        }
        at = end + 1;
    }
    const auto body = [&](size_t from, size_t to) {  // (the source between two tokens)
        return from < to ? code.substr(t[from].begin, t[to - 1].end - t[from].begin) : std::string();
    };
    for (size_t i = 0; i < t.size(); ++i) {
        const std::string& w = t[i].text;
        if (w == "enum") {
            size_t open = i + 1;
            while (open < t.size() && t[open].text != "{" && t[open].text != ";") ++open;
            if (open >= t.size() || t[open].text != "{") continue;
            const size_t close = matching(t, open);
            std::string before;
            for (size_t k = open + 1; k < close;) {
                const size_t name = k;
                int deep = 0;
                while (k < close && !(t[k].text == "," && !deep)) deep += t[k].text == "(" ? 1 : t[k].text == ")" ? -1 : 0, ++k;
                if (t[name].name()) {
                    std::string value = name + 1 < k && t[name + 1].text == "=" ? body(name + 2, k) : before.empty() ? "0" : "((" + before + ") + 1)";
                    if (value.size() > 4000) break;
                    out.push_back({t[name].text, {false, {}, value}, t[name].begin});
                    before = std::move(value);
                }
                ++k;
            }
            i = std::min(close, t.size() - 1);
        } else if (w == "const" || w == "constexpr") {
            if (i && t[i - 1].text == "*") continue;
            size_t eq = i + 1;
            while (eq < t.size() && (t[eq].name() || t[eq].text == "::" || t[eq].text == ":" || t[eq].text == "<" || t[eq].text == ">")) ++eq;
            if (eq >= t.size() || t[eq].text != "=" || eq == i + 1) continue;
            size_t end = eq + 1;
            while (end < t.size() && t[end].text != ";" && t[end].text != "{") ++end;
            const size_t name = rust ? i + 1 : eq - 1;
            if (end >= t.size() || t[end].text != ";" || !t[name].name() || end - eq > 64) continue;
            out.push_back({t[name].text, {false, {}, body(eq + 1, end)}, t[name].begin});
            i = end;
        }
    }
    return out;
}

// ---------------------------------------------------------------- whose a name is

struct Target {
    const SvdPeripheral* p = nullptr;
    const SvdRegister* r = nullptr;
    const SvdField* f = nullptr;
};

// The maps' names, by their words: "TIMER_CTRL" is timer0's and timer1's.
struct Names {
    std::unordered_map<std::string, std::vector<Target>> of;                 // with the peripheral's
    std::map<std::string, std::unordered_map<std::string, std::vector<Target>>> bare;  // by the peripheral's: without it
    std::vector<std::string> families;                                       // every peripheral's, and its family's

    static std::vector<std::string> of_peripheral(const SvdPeripheral& p) {
        std::vector<std::string> out{words_of(p.name)};
        std::string family = out[0];
        while (!family.empty() && (std::isdigit(static_cast<unsigned char>(family.back())) || family.back() == '_')) family.pop_back();
        if (family.size() > 1 && family != out[0]) out.push_back(family);
        return out;
    }
    static std::string without(std::string name, const std::vector<std::string>& before) {
        for (const std::string& b : before)
            if (name.size() > b.size() + 1 && name.starts_with(b + "_")) return name.substr(b.size() + 1);
        return name;
    }

    explicit Names(const RegSpace& space) {
        for (const SvdPeripheral& p : space.svd()->peripherals) {
            const std::vector<std::string> own = of_peripheral(p);
            for (const std::string& n : own) {
                if (!std::ranges::contains(families, n)) families.push_back(n);
                of[n].push_back({&p, nullptr, nullptr});
            }
            for (const SvdRegister& r : p.registers) {
                const std::string reg = words_of(r.name), rest = without(reg, own);
                std::set<std::string> names{reg, rest};
                if (r.name.ends_with(']') && r.name.find('[') != r.name.npos) names.insert(words_of(r.name.substr(0, r.name.rfind('['))) + "_" + r.name.substr(r.name.rfind('[') + 1, r.name.size() - r.name.rfind('[') - 2));
                const auto add = [&](const std::string& name, const Target& t) {
                    for (const std::string& n : own) {
                        std::vector<Target>& all = of[n + "_" + name];
                        if (std::ranges::none_of(all, [&](const Target& x) { return x.r == t.r && x.f == t.f; })) all.push_back(t);
                        std::vector<Target>& b = bare[n][name];
                        if (std::ranges::none_of(b, [&](const Target& x) { return x.r == t.r && x.f == t.f; })) b.push_back(t);
                    }
                };
                for (const std::string& n : names) add(n, {&p, &r, nullptr});
                for (const SvdField& f : r.fields) {
                    const std::string field = words_of(f.name);
                    for (const std::string& n : names) {
                        std::string own_field = without(field, own);
                        own_field = without(own_field, {n});
                        add(n + "_" + own_field, {&p, &r, &f});
                    }
                }
            }
        }
    }

    // Those a name is for. `within`: the peripheral a file is named for, whose names it may leave out.
    const std::vector<Target>* find(std::string name, const std::string& within, bool* had) const {
        *had = true;
        for (size_t k = 0; k <= std::size(kBefore); ++k) {
            std::string_view n = name;
            if (k) {
                if (!n.starts_with(kBefore[k - 1])) continue;
                n.remove_prefix(kBefore[k - 1].size());
            }
            if (const auto it = of.find(std::string(n)); it != of.end()) return &it->second;
        }
        *had = false;
        if (!within.empty())
            if (const auto b = bare.find(within); b != bare.end())
                if (const auto it = b->second.find(name); it != b->second.end()) return &it->second;
        return nullptr;
    }

    // The peripheral (or its family) a path or a type is named for: the longest of them.
    std::string within(std::string_view name) const {
        const std::string words = words_of(name);
        std::string best;
        for (const std::string& f : families)
            if (f.size() > best.size() && has_words(words, f)) best = f;
        return best;
    }
};

// Whether a field may be read, or written; a register: whether any of it may.
bool may(const SvdRegister& r, const SvdField* f, bool write) {
    const auto one = [&](const std::string& own) {
        const std::string& a = own.empty() ? r.access : own;
        return write ? a != "read-only" : a != "write-only" && a != "writeOnce";
    };
    if (f) return one(f->access);
    if (r.fields.empty()) return one({});
    return std::ranges::any_of(r.fields, [&](const SvdField& x) { return one(x.access); });
}

// ---------------------------------------------------------------- the firmware

struct Firmware {
    const RegSpace& space;
    const std::vector<RegText>& files;
    const RegStop& stop;
    Names names;
    RegIndex index;
    RegSide out;
    std::map<const SvdRegister*, HdlPlace> seen;     // (named by something that was checked)
    std::set<const SvdRegister*> wrong;
    std::set<std::pair<std::string, u32>> said;      // (one problem a line and register)

    Firmware(const RegSpace& s, const std::vector<RegText>& f, const RegStop& st) : space(s), files(f), stop(st), names(s), index(s.svd()) {}

    static std::string shown(const Target& t) {
        if (!t.r) return t.p->name;
        return reg_full({t.p, t.r}) + (t.f && t.f->name != t.r->name ? "." + t.f->name : "");
    }
    void differ(What what, const Target& t, std::string message, HdlPlace at) {
        const SvdRegister* r = t.r ? t.r : t.p->registers.empty() ? nullptr : t.p->registers.data();
        if (t.r) wrong.insert(t.r);
        if (!said.insert({at.file + ":" + message, at.line}).second) return;
        out.differ.push_back({what, t.r ? reg_full({t.p, t.r}) : t.p->name, std::move(message), std::move(at), r ? reg_map_place(space, *r) : HdlPlace{}});
    }
    void good(const Target& t, const HdlPlace& at) {
        if (t.r) seen.try_emplace(t.r, at);
    }
    // (The base of a map that was given none is not known: only the offsets are.)
    static bool placed(const SvdPeripheral& p) { return p.base != 0; }

    // ------------------------------------------------------------ constants

    // How a header writes the places of a peripheral's registers.
    enum class Form : u8 { kOffset, kAddress, kWord };
    static bool fits(Form form, const Target& t, u64 v, std::optional<u64> base) {
        const u64 offset = t.r->address - t.p->base;
        switch (form) {
            case Form::kOffset: return v == offset;
            case Form::kAddress: return placed(*t.p) ? v == t.r->address : base && v == *base + offset;
            case Form::kWord: return v == offset / std::max(1u, t.r->size / 8);
        }
        return false;
    }

    struct Read {
        const Constant* c;
        Is is;
        const std::vector<Target>* those;
        std::optional<u64> value;
        HdlPlace at;
        bool sure;   // (its name says what it is)
        std::string stem;  // (its words without what says that)
    };

    void constants(size_t file, const std::vector<Constant>& all, const RegMacros& macros, const Lines& lines) {
        const std::string within = names.within(std::string_view(files[file].path).substr(files[file].path.rfind('/') == std::string::npos ? 0 : files[file].path.rfind('/') + 1));
        std::vector<Read> reads;
        std::set<std::string> every;
        std::vector<std::pair<std::string, u64>> bases_said;
        for (const Constant& c : all) {
            const std::string name = words_of(c.name);
            every.insert(name);
            if (c.value.call || !name.ends_with("_BASE")) continue;
            const Tokens open = reg_expanded(reg_tokens(c.value.body), macros);
            if (const std::optional<u64> v = Calc(open).all()) bases_said.emplace_back(name, *v);
        }
        for (const Constant& c : all) {
            const std::string name = words_of(c.name);
            // (CRC_CR_RESET with a CRC_CR_RESET_Msk is a bit's name, not CR's reset.)
            const bool field = std::ranges::any_of(kEndings, [&](const Ending& e) { return (e.of_field == Is::kMask || e.of_field == Is::kShift) && every.contains(name + std::string(e.end)); });
            std::vector<Read> one;
            const auto take = [&](const std::string& stem, const Ending* e) {
                bool whose = false;
                const std::vector<Target>* those = names.find(stem, within, &whose);
                if (!those) return;
                const Target& t = (*those)[0];
                std::string own = stem;
                for (const std::string_view b : kBefore)
                    if (!t.r && own != words_of(t.p->name) && own.starts_with(b)) own.erase(0, b.size());
                const Is is = !e ? Is::kBare : t.f ? e->of_field : t.r ? e->of_reg : e->of_reg == Is::kBase ? Is::kBase : Is::kBare;
                if ((e && is == Is::kBare) || (!t.r && is != Is::kBase)) return;
                one.push_back({&c, is, those, {}, lines.at(files[file].path, c.at), e != nullptr, std::move(own)});
            };
            take(name, nullptr);
            for (const Ending& e : kEndings)
                if (!field && name.size() > e.end.size() && name.ends_with(e.end)) take(name.substr(0, name.size() - e.end.size()), &e);
            if (one.empty()) continue;
            if (c.value.call || c.value.body.empty()) continue;
            Tokens open = reg_expanded(reg_tokens(c.value.body), macros);
            // (A register as a value, "(*(volatile uint32_t *)0x40000000)", is its address; one of a struct's says nothing here.)
            const bool deref = std::ranges::any_of(open, [](const RegToken& t) { return t.text == "*"; }) && std::ranges::any_of(open, [&](const RegToken& t) { return std::ranges::find(kTypes, t.text, &TypeRow::name) != std::end(kTypes); });
            if (std::ranges::any_of(open, [](const RegToken& t) { return t.text == "->" || t.text == "."; })) continue;
            if (deref) {
                size_t star = 0;
                while (star < open.size() && open[star].text == "(") ++star;
                if (star < open.size() && open[star].text == "*") open.erase(open.begin() + static_cast<std::ptrdiff_t>(star));
            }
            const std::optional<u64> v = open.empty() ? std::nullopt : Calc(open).all();
            for (Read& r : one) {
                r.value = v;
                if (deref && r.is == Is::kBare && (*r.those)[0].r && !(*r.those)[0].f) r.is = Is::kAddress, r.sure = true;
            }
            // (It may be read more than one way, CTRL_RESET the reset of ctrl or the bit RESET in it: whichever is right.)
            const auto right = std::ranges::find_if(one, [&](const Read& r) { return r.value && r.is != Is::kAddress && r.sure && std::ranges::any_of(*r.those, [&](const Target& t) { return !wrong_with(r, t).has_value(); }); });
            reads.push_back(right != one.end() ? *right : one.size() > 1 && !one[0].sure ? one[1] : one[0]);
        }

        // The registers' places: how most of the file's of a peripheral are written says how all are.
        std::map<std::string, std::vector<const Read*>> places;
        for (const Read& r : reads)
            if (const Target& t = (*r.those)[0]; t.r && !t.f && (r.is == Is::kAddress || r.is == Is::kBare)) places[words_of(t.p->name) + (r.sure ? "" : "?")].push_back(&r);
        std::set<const Read*> done;
        for (const auto& [whose, group] : places) {
            const bool sure = group[0]->sure;
            // (Where the map has no base: the one most of them are from.)
            std::map<u64, size_t> bases;
            for (const Read* r : group)
                if (const Target& t = (*r->those)[0]; r->value && *r->value >= t.r->address - t.p->base) ++bases[*r->value - (t.r->address - t.p->base)];
            std::optional<u64> base;
            size_t most = 0;
            for (const auto& [b, n] : bases)
                if (n > most && b) base = b, most = n;
            size_t votes[3] = {}, told = 0;
            for (const Read* r : group) {
                told += r->value.has_value();
                for (const Form f : {Form::kOffset, Form::kAddress, Form::kWord})
                    votes[static_cast<size_t>(f)] += r->value && std::ranges::any_of(*r->those, [&](const Target& t) { return fits(f, t, *r->value, base); });
            }
            size_t best = 0;
            for (size_t f = 1; f < 3; ++f)
                if (votes[f] > votes[best]) best = f;
            const Form form = static_cast<Form>(best);
            // (Names that do not say what they are: only where most of them are the registers' places.)
            if (!sure && (votes[best] < 2 || votes[best] * 2 <= told)) continue;
            for (const Read* r : group) {
                done.insert(r);
                const Target& t = (*r->those)[0];
                if (!r->value) {
                    if (sure) unread(t, kNoValue, r->at);
                    continue;
                }
                const auto ok = [&](const Target& x) { return fits(form, x, *r->value, base) || (sure && form != Form::kWord && (fits(Form::kOffset, x, *r->value, base) || fits(Form::kAddress, x, *r->value, base))); };
                if (std::ranges::any_of(*r->those, ok)) {
                    for (const Target& x : *r->those) good(x, r->at);
                    continue;
                }
                if (form == Form::kAddress && !placed(*t.p) && votes[best] < 2) continue;  // (an address, of a map with no base)
                // (One alone, of a peripheral that nothing places: an address in the system.)
                if (!placed(*t.p) && told == 1 && *r->value > 0xffff) continue;
                const u64 offset = t.r->address - t.p->base;
                const std::string there = form == Form::kAddress && placed(*t.p) ? hex(t.r->address) : form == Form::kWord ? "word " + std::to_string(offset / std::max(1u, t.r->size / 8)) : "offset " + hex(offset);
                differ(What::kAddress, t, r->c->name + " is " + hex(*r->value) + "; the map has " + shown(t) + " at " + there, r->at);
            }
        }

        // One-bit fields whose names do not say whether they are a mask or a place: as most of the register's are.
        std::map<const SvdRegister*, std::pair<size_t, size_t>> bits;
        const auto one_bit = [](const Read& r) { return r.is == Is::kBare && (*r.those)[0].f && r.value && (*r.those)[0].f->width == 1; };
        for (const Read& r : reads)
            if (one_bit(r)) {
                const Target& t = (*r.those)[0];
                bits[t.r].first += *r.value == t.f->mask() && t.f->lsb > 1, bits[t.r].second += *r.value == t.f->lsb && t.f->lsb > 1;
            }
        for (const Read& r : reads) {
            const Target& t = (*r.those)[0];
            if (done.contains(&r) || (t.r && !t.f && (r.is == Is::kAddress || r.is == Is::kBare))) continue;
            if (r.is == Is::kBare) {
                if (!one_bit(r)) continue;  // (it may be a value for the field)
                const auto& [masks, at] = bits[t.r];
                const u64 v = *r.value;
                const bool is = v == t.f->mask() || v == t.f->lsb;
                if (is ? (v == t.f->mask() || !masks || at) : (v <= 1 && !masks)) {
                    if (is) good(t, r.at);
                    continue;
                }
                differ(What::kWidth, t, r.c->name + " is " + hex(v) + "; the map has " + shown(t) + " at bit " + std::to_string(t.f->lsb) + " (" + hex(t.f->mask()) + ")", r.at);
                continue;
            }
            if (!r.value) {
                if (t.r) unread(t, kNoValue, r.at);
                continue;
            }
            std::optional<std::pair<What, std::string>> bad;
            bool ok = false;
            for (const Target& x : *r.those) {
                const auto w = wrong_with(r, x);
                if (!w) ok = true, good(x, r.at);
                else if (!bad) bad = w;
            }
            // (FLASH_BASE may be the memory's, and FLASH_R_BASE the registers'; ADC_BASE what ADC1 and ADC2 share.)
            if (!ok && r.is == Is::kBase) {
                const std::string whose = words_of(t.p->name);
                ok = r.stem != whose || std::ranges::any_of(bases_said, [&](const auto& b) { return b.second == t.p->base && b.first.starts_with(whose); });
            }
            if (!ok && bad) differ(bad->first, t, bad->second, r.at);
        }
    }

    static u64 fields_of(const SvdRegister& r) {
        u64 fields = 0;
        for (const SvdField& f : r.fields) fields |= f.mask();
        return fields;
    }
    // What is wrong with a constant that says what it is.
    std::optional<std::pair<What, std::string>> wrong_with(const Read& r, const Target& t) const {
        const u64 v = *r.value;
        const auto is = [&](What what, const std::string& of) { return std::optional(std::pair{what, r.c->name + " is " + hex(v) + "; the map " + of}); };
        const u64 all = !t.r || t.r->size >= 64 ? ~u64{0} : (u64{1} << t.r->size) - 1;
        switch (r.is == Is::kWidth && v > 64 ? Is::kMask : r.is) {  // (the Pico SDK's _BITS is a mask)
            case Is::kBase:
                if (!placed(*t.p) || v == t.p->base || !v) return std::nullopt;  // (0: of a header made from one peripheral's map, which knows no other)
                return is(What::kAddress, "has " + t.p->name + " at " + hex(t.p->base));
            case Is::kReset:
                if (!t.r) return std::nullopt;
                if (t.f) {
                    const u64 mask = t.f->mask() >> t.f->lsb;
                    if (!(t.r->reset_mask & t.f->mask()) || v == (t.r->reset >> t.f->lsb & mask) || v == (t.r->reset & t.f->mask())) return std::nullopt;
                    return is(What::kReset, "resets " + shown(t) + " to " + hex(t.r->reset >> t.f->lsb & mask));
                }
                if (!((v ^ t.r->reset) & t.r->reset_mask & all)) return std::nullopt;
                return is(What::kReset, "resets " + shown(t) + " to " + hex(t.r->reset));
            case Is::kWidth: {
                const u32 bits = t.f ? t.f->width : t.r->size;
                if (v == bits || (t.f && v == t.f->mask())) return std::nullopt;
                if (!t.f) {  // (or as many as its fields have, or bytes)
                    u32 top = 0;
                    for (const SvdField& f : t.r->fields) top = std::max(top, f.lsb + f.width);
                    if (v == top || v == bits / 8 || v == fields_of(*t.r)) return std::nullopt;
                }
                return std::optional(std::pair{What::kWidth, r.c->name + " is " + std::to_string(v) + "; the map has " + shown(t) + " " + std::to_string(bits) + (bits == 1 ? " bit" : " bits") + " wide"});
            }
            case Is::kMask: {
                if (!t.f) {  // (all of its fields', or all of it)
                    const u64 fields = fields_of(*t.r);
                    if ((v & all) == all || (v & all) == fields || t.r->fields.empty()) return std::nullopt;
                    return is(What::kWidth, "has fields at " + hex(fields) + " of " + shown(t));
                }
                if ((v & all) == t.f->mask() || v == t.f->mask() >> t.f->lsb || (~v & all) == t.f->mask()) return std::nullopt;
                return is(What::kWidth, "has " + shown(t) + " at " + hex(t.f->mask()));
            }
            case Is::kShift:
                if (!t.f || v == t.f->lsb) return std::nullopt;
                return std::optional(std::pair{What::kWidth, r.c->name + " is " + std::to_string(v) + "; the map has " + shown(t) + " at bit " + std::to_string(t.f->lsb)});
            case Is::kAddress:
            case Is::kBare: return std::nullopt;
        }
        return std::nullopt;
    }
    std::map<std::string, std::vector<std::pair<const SvdRegister*, HdlPlace>>> not_told;  // by the reason
    static constexpr const char* kNoValue = "the value of a constant named for it cannot be told";
    void unread(const Target& t, const std::string& why, const HdlPlace& at) {
        if (t.r) not_told[why].emplace_back(t.r, at);
    }

    // ------------------------------------------------------------ structs

    struct Type {
        u32 bits = 0;
        bool no_write = false, no_read = false;
    };
    struct Member {
        std::string name;
        u64 at = 0;           // bytes
        u32 bits = 0;         // one of it
        u32 count = 1;        // (an array's)
        i32 bit = -1;         // (a bit field: its place in what is at `at`)
        Type type;
        size_t byte = 0;      // in the source
        std::string in;       // (the struct in it that it is of: "CTRL_b")
        bool list = false;
    };
    struct Overlay {
        std::vector<Member> members;
        u64 size = 0, align = 1;
        std::string stuck;    // (what was not understood)
        size_t stuck_at = 0;
    };
    std::map<std::string, u32> typedefs;     // a type of a file's own: its bits
    std::map<std::string, Overlay> structs;  // the structs that others may have in them

    static std::optional<u64> number(const Tokens& t, size_t from, size_t to, const RegMacros& macros) {
        const Tokens open = reg_expanded(Tokens(t.begin() + static_cast<std::ptrdiff_t>(from), t.begin() + static_cast<std::ptrdiff_t>(to)), macros);
        return open.empty() ? std::nullopt : Calc(open).all();
    }

    // The members between two braces.
    Overlay members(const Tokens& t, size_t from, size_t to, bool either, bool packed, const RegMacros& macros, bool rust, int deep = 0) {
        Overlay o;
        u64 at = 0;
        i32 bit = 0;          // (in the bit fields' unit)
        u32 unit = 0;
        const auto place = [&](Member m, u64 size, u64 align) {
            if (packed) align = 1;
            o.align = std::max(o.align, align);
            if (either) {
                m.at = 0, o.size = std::max(o.size, size);
            } else {
                at = (at + align - 1) / align * align;
                m.at = at, at += size, o.size = at;
            }
            o.members.push_back(std::move(m));
        };
        const auto stuck = [&](std::string why, size_t k) { o.stuck = std::move(why), o.stuck_at = t[std::min(k, t.size() - 1)].begin; };
        for (size_t i = from; i < to && o.stuck.empty() && deep < 8;) {
            size_t end = i;  // (its ; or, in Rust, its ,)
            for (int level = 0; end < to; ++end) {
                const std::string& x = t[end].text;
                if (x == "{" || x == "(" || x == "[" || (rust && x == "<")) ++level;
                else if (x == "}" || x == ")" || x == "]" || (rust && x == ">")) --level;
                else if (!level && x == (rust ? "," : ";")) break;
            }
            if (end == i) {
                ++i;
                continue;
            }
            size_t k = i;
            i = end + 1;
            while (k < end && t[k].text == "#") k = k + 1 < end && t[k + 1].text == "[" ? matching(t, k + 1) + 1 : k + 1;  // (Rust's attributes)
            // A struct or union in it.
            size_t open = k;
            bool nested_union = false, nested_packed = packed;
            while (open < end && t[open].text != "{" && (t[open].name() || t[open].text == "(" || t[open].text == ")")) nested_union |= t[open].text == "union", nested_packed |= t[open].text.find("packed") != std::string::npos, ++open;
            if (!rust && open < end && t[open].text == "{") {
                const size_t close = matching(t, open);
                Overlay in = members(t, open + 1, close, nested_union, nested_packed, macros, false, deep + 1);
                if (!in.stuck.empty()) return o.stuck = in.stuck, o.stuck_at = in.stuck_at, o;
                std::string name;
                u64 count = 1;
                bool list = false;
                for (size_t q = close + 1; q < end; ++q) {
                    if (t[q].text == "[") {
                        const size_t c = matching(t, q);
                        const std::optional<u64> n = number(t, q + 1, std::min(c, end), macros);
                        if (!n) return stuck("the length of an array in it has no value that can be told", q), o;
                        count = *n, list = true, q = c;
                    } else if (t[q].name() && !t[q].text.starts_with("__") && t[q].text != "volatile") name = t[q].text;
                    else if (t[q].text == "(") q = matching(t, q);
                }
                const u64 size = (in.size + in.align - 1) / in.align * in.align;
                Member first;
                first.name = name, first.byte = t[open].begin, first.count = 0;
                place(first, size * count, in.align);
                const u64 base = o.members.back().at;
                o.members.pop_back();
                for (u64 n = 0; n < std::min<u64>(count, 256); ++n)
                    for (Member m : in.members) {
                        m.at += base + n * size;
                        // ("chan[2].ctrl" is the map's name for one of an array's.)
                        if (!name.empty()) m.in = name + (list ? std::to_string(n) : "") + (m.in.empty() ? "" : "_" + m.in);
                        o.members.push_back(std::move(m));
                    }
                bit = 0, unit = 0;
                continue;
            }
            // Its type: words, up to the name.
            Type type;
            size_t name = end, colon = end;
            if (rust) {
                while (k < end && t[k].text != ":") {
                    if (t[k].text == "(") k = matching(t, k);
                    else if (t[k].name() && t[k].text != "pub") name = k;
                    ++k;
                }
                if (name == end) continue;
                std::vector<u64> counts;
                bool known = false;
                for (size_t q = k + 1; q < end; ++q) {
                    if (t[q].text == ";") {
                        size_t c = q + 1;
                        while (c < end && t[c].text != "]") ++c;
                        const std::optional<u64> n = number(t, q + 1, c, macros);
                        if (!n) return stuck("the length of " + t[name].text + " has no value that can be told", q), o;
                        counts.push_back(*n), q = c;
                    }
                    if (const auto* row = std::ranges::find(kTypes, t[q].text, &TypeRow::name); row != std::end(kTypes)) {
                        type.no_write |= row->no_write, type.no_read |= row->no_read;
                        if (row->bits) type.bits = row->bits, known = true;
                    }
                }
                if (!known) return stuck("the type of " + t[name].text + " is not known", name), o;
                Member m;
                m.name = t[name].text, m.bits = type.bits, m.type = type, m.byte = t[name].begin;
                for (const u64 n : counts) m.count = static_cast<u32>(std::min<u64>(m.count * n, 1 << 20)), m.list = true;
                place(m, u64{m.bits} / 8 * m.count, m.bits / 8);
                continue;
            }
            size_t shorts = 0;
            const Overlay* whole = nullptr;
            std::string unknown;
            for (; k < end; ++k) {
                if (t[k].text == "(") {
                    k = matching(t, k);
                    continue;
                }
                if (t[k].text == "*") return stuck("it has a pointer in it", k), o;
                if (!t[k].name()) break;
                const bool last = k + 1 >= end || !(t[k + 1].name() || t[k + 1].text == "*" || t[k + 1].text == "::");
                if (last) {
                    name = k;
                    break;
                }
                const Tokens open_ = reg_expanded({t[k]}, macros);  // (a macro of the header's own: "#define RW volatile uint32_t")
                for (const RegToken& w : open_) {
                    const auto* row = std::ranges::find(kTypes, w.text, &TypeRow::name);
                    if (row != std::end(kTypes)) {
                        type.no_write |= row->no_write, type.no_read |= row->no_read;
                        if (row->bits && !(w.text == "int" && type.bits)) shorts += w.text == "long", type.bits = shorts > 1 ? 64 : row->bits;
                    } else if (const auto d = typedefs.find(w.text); d != typedefs.end()) type.bits = d->second;
                    else if (const auto s = structs.find(w.text); s != structs.end()) whole = &s->second;
                    else if (w.name() && !w.text.starts_with("__") && w.text != "std") unknown = w.text;
                }
            }
            for (size_t q = k; q < end; ++q)
                if (t[q].text == ":") colon = q;
            if (colon < end && !type.bits) type.bits = 32;
            if (!type.bits && !whole) return stuck(unknown.empty() ? "a member of it is not understood" : "the type " + unknown + " is not known", name < end ? name : i - 1), o;
            if (colon < end) {  // (a bit field)
                const std::optional<u64> n = number(t, colon + 1, end, macros);
                if (!n || *n > 64) return stuck("the width of a bit field has no value that can be told", colon), o;
                if (!unit || !*n || bit + static_cast<i32>(*n) > static_cast<i32>(unit)) {
                    Member u;
                    u.count = 0;
                    if (*n) place(u, type.bits / 8, type.bits / 8), o.members.pop_back();
                    unit = *n ? type.bits : 0, bit = 0;
                }
                if (!*n) continue;
                if (name < end) {
                    Member m;
                    m.name = t[name].text, m.at = either ? 0 : at - unit / 8, m.bits = static_cast<u32>(*n), m.bit = bit, m.type = type, m.byte = t[name].begin;
                    o.members.push_back(std::move(m));
                }
                bit += static_cast<i32>(*n);
                continue;
            }
            bit = 0, unit = 0;
            // Its names, each with its own array: "uint32_t CTRL, LOAD, pad[2];".
            for (size_t q = name; q < end; ++q) {
                if (!t[q].name() || t[q].text.starts_with("__attribute")) {
                    if (t[q].text == "(") q = matching(t, q);
                    continue;
                }
                Member m;
                m.name = t[q].text, m.byte = t[q].begin, m.type = type;
                while (q + 1 < end && t[q + 1].text == "[") {
                    const size_t c = matching(t, q + 1);
                    const std::optional<u64> n = number(t, q + 2, std::min(c, end), macros);
                    if (!n) return stuck("the length of " + m.name + " has no value that can be told", q), o;
                    m.count = static_cast<u32>(std::min<u64>(m.count * *n, 1 << 20)), m.list = true, q = c;
                }
                if (whole) {
                    const u64 size = (whole->size + whole->align - 1) / whole->align * whole->align;
                    Member first = m;
                    place(first, size * m.count, whole->align);
                    const u64 base = o.members.back().at;
                    o.members.pop_back();
                    for (u64 n = 0; n < std::min<u64>(m.count, 256); ++n)
                        for (Member x : whole->members) {
                            x.at += base + n * size, x.in = m.name + (m.list ? std::to_string(n) : "") + (x.in.empty() ? "" : "_" + x.in);
                            o.members.push_back(std::move(x));
                        }
                    if (whole->members.empty()) o.members.push_back(first), o.members.back().at = base, o.members.back().bits = static_cast<u32>(size * 8);
                    continue;
                }
                m.bits = type.bits;
                place(m, u64{m.bits} / 8 * m.count, m.bits / 8);
            }
        }
        return o;
    }

    // The structs of a file. `check`: they are held against the maps; else
    // only what others are made of is kept.
    void overlays(size_t file, const Tokens& t, const RegMacros& macros, const Lines& lines, bool check) {
        const bool rust = files[file].language == "rust";
        for (size_t i = 0; i < t.size(); ++i) {
            if (!rust && (t[i].text == "typedef" || t[i].text == "using")) {  // ("typedef volatile uint32_t reg32_t;", "using reg32 = ...")
                size_t end = i;
                bool plain = true;
                u32 bits = 0;
                for (; end < t.size() && t[end].text != ";" && plain; ++end) {
                    plain = t[end].text != "{" && t[end].text != "*" && t[end].text != "(" && t[end].text != "struct" && t[end].text != "union";
                    if (const auto* row = std::ranges::find(kTypes, t[end].text, &TypeRow::name); row != std::end(kTypes) && row->bits) bits = row->bits;
                }
                const size_t name = t[i].text == "using" ? i + 1 : end - 1;
                if (plain && bits && end < t.size() && name < t.size()) typedefs[t[name].text] = bits, i = end;
                continue;
            }
            const bool either = t[i].text == "union";
            if (t[i].text != "struct" && !either) continue;
            size_t open = i + 1;
            bool packed = false;
            std::string tag;
            while (open < t.size() && t[open].text != "{" && t[open].text != ";" && t[open].text != "=" && t[open].text != ")" && t[open].text != "," && t[open].text != "*") {
                packed |= t[open].text.find("packed") != std::string::npos;
                if (t[open].text == "(") {
                    const size_t c = matching(t, open);
                    for (size_t q = open; q < std::min(c, t.size()); ++q) packed |= t[q].text.find("packed") != std::string::npos;
                    open = c;
                } else if (t[open].name() && !t[open].text.starts_with("__") && tag.empty()) tag = t[open].text;
                if (rust && t[open].text == "<") open = matching(t, open);
                ++open;
            }
            if (open >= t.size() || t[open].text != "{") continue;
            const size_t close = matching(t, open);
            if (close >= t.size()) return;
            // (Rust orders a struct's members as it likes unless it says otherwise.)
            if (rust) {
                bool repr = false;
                for (size_t q = i > 40 ? i - 40 : 0; q + 2 < i; ++q) repr |= t[q].text == "repr" && (t[q + 2].text == "C" || t[q + 2].text == "transparent");
                if (!repr) continue;
            }
            std::string name = tag;
            size_t word = i;  // ("typedef volatile struct")
            while (word && (t[word - 1].text == "volatile" || t[word - 1].text == "const")) --word;
            const bool defined = word && t[word - 1].text == "typedef";
            size_t after = close + 1;
            for (; !rust && after < t.size() && t[after].text != ";" && t[after].text != "{" && t[after].text != "}"; ++after) {
                if (t[after].text == "__attribute__" && after + 1 < t.size()) {
                    const size_t c = matching(t, after + 1);
                    for (size_t q = after; q < std::min(c, t.size()); ++q) packed |= t[q].text.find("packed") != std::string::npos;
                    after = c;
                } else if (t[after].name() && defined && !t[after].text.starts_with("__")) name = t[after].text;
            }
            Overlay o = members(t, open + 1, close, either, packed, macros, rust);
            if (check) held(o, name, tag, lines, files[file].path);
            if (o.stuck.empty()) {
                if (!tag.empty()) structs[tag] = o;
                if (!name.empty()) structs[name] = std::move(o);
            }
            i = close;
        }
    }

    void held(const Overlay& o, const std::string& name, const std::string& tag, const Lines& lines, const std::string& path) {
        std::string whose = names.within(name);
        if (whose.empty()) whose = names.within(tag);
        if (whose.empty()) return;
        const auto all = names.of.find(whose);
        const auto bare = names.bare.find(whose);
        if (all == names.of.end() || bare == names.bare.end()) return;
        const auto target = [&](const Member& m) -> const std::vector<Target>* {
            const std::string own = words_of(m.name), full = m.in.empty() ? own : words_of(m.in) + "_" + own;
            for (const std::string* n : {&full, &own})
                if (const auto it = bare->second.find(*n); it != bare->second.end() && !it->second[0].f) return &it->second;
            return nullptr;
        };
        // One register's fields: its name has the register's, "pwm__ctrl_t", "TIMER_CTRL_Type".
        std::string words = words_of(name.empty() ? tag : name);
        for (const std::string_view end : {"_T", "_TYPE", "_BITS", "_REG", "_S", "_U", "_BF"})
            if (words.size() > end.size() && words.ends_with(end)) {
                words.resize(words.size() - end.size());
                break;
            }
        bool had = false;
        if (const std::vector<Target>* r = names.find(words, {}, &had); r && (*r)[0].r && !(*r)[0].f) {
            for (const Member& m : o.members) bit_field(m, (*r)[0], 0, lines, path);
            return;
        }
        size_t ours = 0;
        for (const Member& m : o.members) ours += m.bit < 0 && target(m) != nullptr;
        const size_t registers = (*all).second[0].p->registers.size();
        if (!o.stuck.empty()) {
            if (ours || o.members.empty())
                for (const SvdRegister& r : all->second[0].p->registers) not_told["the struct " + (name.empty() ? tag : name) + " is not followed: " + o.stuck].emplace_back(&r, lines.at(path, o.stuck_at));
            return;
        }
        if (ours < 2 && ours < registers) return;
        // (A member out of place moves all after it: said once.)
        i64 off = 0, wrong_by = 0;
        // (A part of the peripheral by its name, FSMC_Bank2_3_TypeDef: from where its first register is.)
        std::string rest = words_of(name.empty() ? tag : name);
        if (const size_t k = rest.find(whose); k != rest.npos) rest = rest.substr(k + whose.size());
        static const std::set<std::string_view> kPlain = {"", "T", "S", "TYPE", "TYPEDEF", "TYPE_DEF", "REG", "REGS", "REGS_T", "REG_T", "REGS_S", "REGISTERS", "REGISTERS_T", "HW", "HW_T", "DEV_T", "MAP", "MAP_T", "CSR", "CSR_T", "REG_BLOCK", "REGISTER_BLOCK", "REGISTER_MAP"};
        while (!rest.empty() && (rest[0] == '_' || std::isdigit(static_cast<unsigned char>(rest[0])))) rest.erase(0, 1);
        if (!kPlain.contains(rest))
            for (const Member& m : o.members)
                if (const std::vector<Target>* t = m.bit < 0 && !m.list ? target(m) : nullptr) {
                    off = std::min<i64>(0, static_cast<i64>(m.at) - static_cast<i64>((*t)[0].r->address - (*t)[0].p->base));
                    break;
                }
        for (const Member& m : o.members) {
            if (m.bit >= 0) {
                // (In "CTRL_b", "ctrl_bits" beside a register's member, or a union of it.)
                std::string in = words_of(m.in);
                for (const std::string_view end : {"_B", "_BITS", "_BIT", "_F"})
                    if (in.size() > end.size() && in.ends_with(end)) in.resize(in.size() - end.size());
                if (const auto it = bare->second.find(in); it != bare->second.end() && it->second[0].r && !it->second[0].f && off == 0) bit_field(m, it->second[0], it->second[0].r->address - it->second[0].p->base, lines, path);
                continue;
            }
            const std::vector<Target>* those = m.list ? nullptr : target(m);
            for (u32 n = 0; n < (m.list ? std::min(m.count, 1024u) : 1); ++n) {
                if (m.list) {  // (EXTICR[0] is EXTICR0 or, where the map counts from 1, EXTICR1)
                    Member one = m;
                    one.name = m.name + "0";
                    one.name = m.name + std::to_string(n + (target(one) ? 0 : 1));
                    those = target(one);
                }
                if (!those) continue;
                const Target& t = (*those)[0];
                const u64 there = m.at + u64{n} * (m.bits / 8), offset = t.r->address - t.p->base;
                const HdlPlace here = lines.at(path, m.byte);
                const std::string shown_ = m.name + (m.list ? "[" + std::to_string(n) + "]" : "");
                const i64 by = static_cast<i64>(there) - static_cast<i64>(offset);
                if (by != off && std::ranges::none_of(*those, [&](const Target& x) { return there == x.r->address - x.p->base; })) {
                    differ(What::kAddress, t, (name.empty() ? tag : name) + " has " + shown_ + " at offset " + hex(there) + "; the map has " + shown(t) + " at " + hex(offset) + (o.members.back().at > m.at ? " (what follows it is moved too)" : ""), here);
                    off = by, wrong_by = by;
                    continue;
                }
                if (by && by == off && wrong_by != 0) {
                    if (wrong.insert(t.r).second && !out.differ.empty()) out.differ.back().also.push_back(reg_full({t.p, t.r}));
                    continue;
                }
                off = by;
                u32 top = 0;
                for (const SvdField& f : t.r->fields) top = std::max(top, f.lsb + f.width);
                if (m.bits > t.r->size || (m.bits < t.r->size && (!top || top > m.bits))) {
                    differ(What::kWidth, t, shown_ + " is " + std::to_string(m.bits) + " bits; the map has " + shown(t) + " " + std::to_string(t.r->size) + " bits wide", here);
                    continue;
                }
                if (m.type.no_write && !m.type.no_read && may(*t.r, nullptr, true) && !may_other(*t.r, false)) {
                    differ(What::kAccess, t, shown_ + " is declared read-only; the map has " + shown(t) + " written too", here);
                    continue;
                }
                if (m.type.no_read && !m.type.no_write && may(*t.r, nullptr, false)) {
                    differ(What::kAccess, t, shown_ + " is declared write-only; the map has " + shown(t) + " read too", here);
                    continue;
                }
                for (const Target& x : *those) good(x, here);
            }
        }
    }
    // Another register at the same address that may be read, or written: a
    // UART's data, one to write and one to read.
    bool may_other(const SvdRegister& r, bool write) const {
        for (const RegSpace::At& a : space.among(r.address, 1))
            if (a.reg != &r && may(*a.reg, nullptr, write)) return true;
        return false;
    }

    // One of a register's bit fields; `from`: where the register is in the struct.
    void bit_field(const Member& m, const Target& t, u64 from, const Lines& lines, const std::string& path) {
        if (m.bit < 0 || m.at < from || m.at >= from + std::max(1u, t.r->size / 8)) return;
        const std::string own = words_of(m.name);
        for (const SvdField& f : t.r->fields) {
            const std::string name = words_of(f.name);
            if (name != own && !name.ends_with("_" + own)) continue;
            const u32 lsb = static_cast<u32>(m.bit) + static_cast<u32>(m.at - from) * 8;
            const Target x{t.p, t.r, &f};
            const HdlPlace here = lines.at(path, m.byte);
            if (lsb != f.lsb) differ(What::kWidth, x, m.name + " is at bit " + std::to_string(lsb) + "; the map has " + shown(x) + " at bit " + std::to_string(f.lsb), here);
            else if (m.bits != f.width) differ(What::kWidth, x, m.name + " is " + std::to_string(m.bits) + (m.bits == 1 ? " bit" : " bits") + "; the map has " + shown(x) + " " + std::to_string(f.width) + " wide", here);
            else good(t, here);
            return;
        }
    }

    // ------------------------------------------------------------ what the code does

    struct Use {
        Way way = Way::kNone;
        u32 bits = 0;  // (as wide as it is used, 0 not said)
    };

    // What is done with a register a statement names from byte `begin` to `end`.
    Use use_of(const Tokens& t, u32 begin, u32 end, const RegMacros& macros, bool rust) const {
        Use u;
        size_t a = 0, b = 0;  // (its tokens, b past the last)
        while (a < t.size() && t[a].begin < begin) ++a;
        b = a;
        while (b < t.size() && t[b].end <= end) ++b;
        if (a >= t.size() || b == a) return u;
        const auto type_in = [&](const Tokens& x) {  // ("(volatile uint8_t *)")
            for (size_t k = 0; k + 1 < x.size(); ++k)
                if (x[k + 1].text == "*")
                    if (const auto* row = std::ranges::find(kTypes, x[k].text, &TypeRow::name); row != std::end(kTypes) && row->bits) return row->bits;
            return u32{0};
        };
        const auto bits_in = [](std::string_view name) -> u32 {  // (Xil_Out16, writeb)
            for (const u32 n : {8u, 16u, 32u, 64u})
                if (name.ends_with(std::to_string(n))) return n;
            if (!name.starts_with("read") && !name.starts_with("write")) return 0;
            return name.back() == 'b' ? 8 : name.back() == 'w' ? 16 : name.back() == 'l' ? 32 : name.back() == 'q' ? 64 : 0;
        };
        // A function of its own: timer0_load_write(1), Xil_Out32(address, 1).
        if (t[a].name() && b < t.size() + 1 && (b == a + 1 ? b < t.size() && t[b].text == "(" : t[a + 1].text == "(") && !macros.contains(t[a].text)) {
            const std::string name = upper(t[a].text);
            if (reg_accessor(t[a].text) || name.ends_with("_WRITE") || name.ends_with("_READ")) return {name.ends_with("_WRITE") ? Way::kWrite : name.ends_with("_READ") ? Way::kRead : way_of(t[a].text), bits_in(t[a].text)};
        }
        Tokens open = reg_expanded(Tokens(t.begin() + static_cast<std::ptrdiff_t>(a), t.begin() + static_cast<std::ptrdiff_t>(b)), macros);
        // (A macro that is a function's call.)
        if (!open.empty() && open.size() > 1 && open[1].text == "(" && reg_accessor(open[0].text)) return {way_of(open[0].text), bits_in(open[0].text)};
        const auto stars = [&](const Tokens& x) {  // (what it is made of follows a pointer)
            size_t k = 0;
            while (k < x.size() && x[k].text == "(") ++k;
            return k < x.size() && x[k].text == "*";
        };
        bool is = stars(open) || std::ranges::any_of(open, [](const RegToken& x) { return x.text == "->" || x.text == "."; });
        if (is) u.bits = type_in(open);
        for (int level = 0; level < 6 && !is; ++level) {
            if (a && t[a - 1].text == "*" && (a < 2 || !(t[a - 2].name() || t[a - 2].number() || t[a - 2].text == ")" || t[a - 2].text == "]"))) {
                --a, is = true;
                break;
            }
            // Outwards: the bracket it is in.
            int deep = 0;
            size_t o = a;
            while (o > 0) {
                const std::string& x = t[o - 1].text;
                if (x == ")" || x == "]") ++deep;
                else if ((x == "(" || x == "[") && deep-- == 0) break;
                --o;
            }
            if (!o) return u;
            --o;
            const size_t c = matching(t, o);
            if (c >= t.size()) return u;
            b = c + 1;
            if (t[o].text == "[") {
                a = o ? o - 1 : o, is = true;
                break;
            }
            if (o && t[o - 1].text == ")") {  // (a cast)
                size_t q = o - 1;
                for (int d = 0; q > 0; --q) {
                    if (t[q].text == ")") ++d;
                    else if (t[q].text == "(" && --d == 0) break;
                }
                a = q, u.bits = type_in(Tokens(t.begin() + static_cast<std::ptrdiff_t>(q), t.begin() + static_cast<std::ptrdiff_t>(o)));
            } else if (o && t[o - 1].name() && t[o - 1].text != "if" && t[o - 1].text != "while" && t[o - 1].text != "for" && t[o - 1].text != "return" && t[o - 1].text != "switch" && t[o - 1].text != "sizeof") {
                const std::string& f = t[o - 1].text;
                const auto m = macros.find(f);
                const Tokens body = m == macros.end() ? Tokens{} : reg_expanded(reg_tokens(m->second.body), macros);
                if (!stars(body)) return {way_of(f), bits_in(f)};
                a = o - 1, is = true, u.bits = type_in(body);
            } else {
                a = o;
            }
        }
        if (!is) return u;
        while (a && b < t.size() && t[a - 1].text == "(" && t[b].text == ")" && !(a > 1 && t[a - 2].name())) --a, ++b;
        if (a && t[a - 1].text == "&" && (a < 2 || !(t[a - 2].name() || t[a - 2].number() || t[a - 2].text == ")" || t[a - 2].text == "]" || t[a - 2].text == "&"))) return {};  // (its address)
        if (rust && b + 1 < t.size() && t[b].text == ".") {
            const std::string& f = t[b + 1].text;
            u.way = f == "read" || f == "get" ? Way::kRead : f == "write" || f == "set" || f == "reset" ? Way::kWrite : f == "modify" || f == "set_bits" || f == "clear_bits" || f == "toggle_bits" ? Way::kChange : Way::kNone;
            return u;
        }
        static constexpr std::string_view kChanges[] = {"|", "&", "^", "+", "-", "<<", ">>"};
        const auto next = [&](size_t k) { return b + k < t.size() ? std::string_view(t[b + k].text) : std::string_view(); };
        const auto joined = [&](size_t k) { return b + k + 1 < t.size() && t[b + k].end == t[b + k + 1].begin; };
        if (next(0) == "." || next(0) == "->") return {};  // (a field of a struct of the project's own)
        if (next(0) == "=" && !(joined(0) && next(1) == "=")) u.way = Way::kWrite;
        else if (std::ranges::contains(kChanges, next(0)) && joined(0) && next(1) == "=" && !(b + 2 < t.size() && joined(1) && next(2) == "=")) u.way = Way::kChange;
        else if ((next(0) == "+" && next(1) == "+") || (next(0) == "-" && next(1) == "-")) u.way = Way::kChange;
        else u.way = Way::kRead;
        return u;
    }

    void accesses(size_t file, const std::string& code, const RegMacros& macros, const Lines& lines) {
        const bool rust = files[file].language == "rust";
        size_t n = 0;
        for (size_t from = 0; from < code.size();) {
            size_t to = std::min(code.find_first_of(";{}", from), code.size());
            const size_t next = to + 1;
            if ((++n & 255) == 0 && stop && stop()) return;
            std::string all = code.substr(from, to - from);
            const size_t start = std::exchange(from, next);
            if (all.size() > 8000 || all.find_first_of("_.>*(") == all.npos) continue;
            std::ranges::replace(all, '\n', ' ');
            std::ranges::replace(all, '\r', ' ');
            // (What is given, and what gives it, each on its own: a register may be in both.)
            size_t eq = all.npos;
            int deep = 0;
            for (size_t i = 0; i < all.size() && eq == all.npos; ++i) {
                if (all[i] == '(' || all[i] == '[') ++deep;
                else if (all[i] == ')' || all[i] == ']') --deep;
                else if (all[i] == '=' && !deep && i && i + 1 < all.size()) {
                    if (all[i + 1] == '=') ++i;
                    else if (all[i - 1] != '!' && !((all[i - 1] == '<' || all[i - 1] == '>') && (i < 2 || all[i - 2] != all[i - 1]))) eq = i;
                }
            }
            for (const auto& [a, b] : {std::pair{size_t{0}, eq == all.npos ? all.size() : eq + 1}, std::pair{eq == all.npos ? all.size() : eq + 1, all.size()}}) {
                if (a >= b) continue;
                const std::string s = all.substr(a, b - a);
                const std::vector<RegUse> uses = index.find_alike(s, macros, files[file].language);
                if (uses.empty()) continue;
                const Tokens t = reg_tokens(s);
                for (const RegUse& u : uses) one_use(use_of(t, u.begin, u.end, macros, rust), {u.peripheral, u.reg, nullptr}, lines.at(files[file].path, start + a + u.begin));
            }
        }
    }

    void one_use(const Use& u, const Target& t, const HdlPlace& at) {
        if (u.way == Way::kNone) return;
        const std::string name = shown(t);
        const bool writes = u.way != Way::kRead, reads = u.way != Way::kWrite;
        const auto either = [&](bool write) { return may(*t.r, nullptr, write) || may_other(*t.r, write); };
        if (writes && !either(true)) return differ(What::kAccess, t, "this writes " + name + ", which the map has read-only", at);
        if (reads && !either(false)) return differ(What::kAccess, t, (writes ? "this reads " + name + " to change it" : "this reads " + name) + ", which the map has write-only", at);
        if (u.bits > t.r->size) return differ(What::kWidth, t, "this is " + std::to_string(u.bits) + " bits wide; the map has " + name + " " + std::to_string(t.r->size), at);
        // (What is read back as ones is written back as ones: |= clears every flag there is.)
        if (u.way == Way::kChange) {
            const auto clears = [&](const SvdField& f) { return (f.modified.empty() ? t.r->modified : f.modified) == "oneToClear" && may(*t.r, &f, false) && may(*t.r, &f, true); };
            const auto f = std::ranges::find_if(t.r->fields, clears);
            if (f != t.r->fields.end()) return differ(What::kAccess, t, "this writes back the ones it reads from " + name + ": the map has " + f->name + " cleared by writing 1, so every flag that is set is cleared", at);
        }
        good(t, at);
    }

    // ------------------------------------------------------------ all of it

    void run() {
        struct Source {
            std::string code;
            Tokens t;
            std::vector<Constant> constants;
        };
        std::vector<Source> all(files.size());
        std::vector<RegMacros> own(files.size());
        for (size_t i = 0; i < files.size(); ++i) {
            if (stop && stop()) return;
            const bool rust = files[i].language == "rust";
            all[i].code = code_of(files[i].text, rust);
            all[i].t = reg_tokens(all[i].code);
            all[i].constants = constants_of(files[i].text, all[i].code, all[i].t, rust);
            for (const Constant& c : all[i].constants) own[i].insert_or_assign(c.name, c.value);
        }
        for (const bool check : {false, true}) {
            const bool went = reg_each_file(files, &own, stop, [&](size_t i, const RegMacros& macros) {
                const Lines lines(files[i].text);
                overlays(i, all[i].t, macros, lines, check);
                if (!check) return;
                constants(i, all[i].constants, macros, lines);
                accesses(i, all[i].code, macros, lines);
            });
            if (!went) return;
        }
        for (const auto& [r, at] : seen)
            if (!wrong.contains(r))
                if (const RegSpace::At a = space.at(r->address); a.reg) out.agree.try_emplace(reg_full(a.reg == r ? a : whole(r)), at);
        rest();
    }
    RegSpace::At whole(const SvdRegister* r) const {
        for (const SvdPeripheral& p : space.svd()->peripherals)
            for (const SvdRegister& x : p.registers)
                if (&x == r) return {&p, &x};
        return {};
    }
    // What was not told, and what no source names.
    void rest() {
        const auto say = [&](const std::string& why, const std::vector<std::pair<const SvdRegister*, HdlPlace>>& those) {
            if (those.empty()) return;
            std::map<const SvdPeripheral*, std::vector<std::pair<const SvdRegister*, HdlPlace>>> by;
            for (const auto& x : those) by[whole(x.first).peripheral].push_back(x);
            for (const auto& [p, regs] : by) {
                if (!p) continue;
                std::set<const SvdRegister*> once;
                for (const auto& [r, at] : regs) once.insert(r);
                const std::string first = reg_full({p, regs[0].first});
                out.unread.push_back({once.size() == p->registers.size() && once.size() > 1 ? p->name : once.size() > 1 ? first + " and " + std::to_string(once.size() - 1) + " more" : first, why, regs[0].second, reg_map_place(space, *regs[0].first), once.size()});
            }
        };
        std::set<const SvdRegister*> told = wrong;
        for (const auto& [r, at] : seen) told.insert(r);
        for (const auto& [why, those] : not_told) {
            std::vector<std::pair<const SvdRegister*, HdlPlace>> left;
            for (const auto& x : those)
                if (!seen.contains(x.first)) left.push_back(x);
            say(why, left);
            for (const auto& [r, at] : those) told.insert(r);
        }
        std::vector<std::pair<const SvdRegister*, HdlPlace>> none;
        for (const SvdPeripheral& p : space.svd()->peripherals)
            for (const SvdRegister& r : p.registers)
                if (!told.contains(&r)) none.emplace_back(&r, HdlPlace{});
        say("nothing in the firmware names it", none);
    }
};

}  // namespace

RegSide regs_in_firmware(const RegSpace& space, const std::vector<RegText>& files, const RegStop& stop) {
    if (!space.svd()) return {};
    Firmware f(space, files, stop);
    f.run();
    if (stop && stop()) return {};
    return std::move(f.out);
}

}  // namespace blit

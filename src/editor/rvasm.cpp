#include "rvasm.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <iterator>
#include <map>
#include <optional>

#include "calc.hpp"
#include "custominsn.hpp"
#include "rvinsn.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u16 kRiscv = 243;  // (an ELF's e_machine: the sets of custominsn.hpp go by it)
constexpr size_t kMostFaults = 50;

bool name_char(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '$'; }
bool digit(char c) { return c >= '0' && c <= '9'; }

// The character a \ and what follows it stand for.
char escaped(std::string_view s, size_t* i) {
    const char c = s[*i];
    if (c == 'x') {
        u32 v = 0;
        while (*i + 1 < s.size() && number_digit(s[*i + 1]) < 16) v = v * 16 + static_cast<u32>(number_digit(s[++*i]));
        return static_cast<char>(v);
    }
    if (c >= '0' && c <= '7') {
        u32 v = static_cast<u32>(c - '0');
        for (int n = 0; n < 2 && *i + 1 < s.size() && s[*i + 1] >= '0' && s[*i + 1] <= '7'; ++n) v = v * 8 + static_cast<u32>(s[++*i] - '0');
        return static_cast<char>(v);
    }
    switch (c) {
        case 'n': return '\n';
        case 't': return '\t';
        case 'r': return '\r';
        case 'b': return '\b';
        case 'f': return '\f';
        default: return c;
    }
}

// ---------------------------------------------------------------- expressions

// What a name is worth (false: not known).
struct Names {
    virtual ~Names() = default;
    virtual bool find(std::string_view name, i64* out) const = 0;
};

// Numbers, characters and names with C's operators.
class Expression {
public:
    Expression(std::string_view s, const Names& names) : s_(s), names_(names) {}
    bool read(i64* out, std::string* why) {
        const i64 v = level(0);
        if (why_.empty() && (space(), i_ < s_.size())) why_ = "\"" + std::string(s_.substr(i_)) + "\" is not understood";
        if (!why_.empty()) return *why = why_, false;
        return *out = v, true;
    }

private:
    void space() {
        while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t')) ++i_;
    }
    bool eat(std::string_view op) {
        space();
        if (!s_.substr(i_).starts_with(op)) return false;
        return i_ += op.size(), true;
    }
    i64 level(size_t l) {
        static constexpr std::array<std::array<std::string_view, 3>, 6> kLevels = {{{"|"}, {"^"}, {"&"}, {"<<", ">>"}, {"+", "-"}, {"*", "/", "%"}}};
        if (l == kLevels.size()) return one();
        i64 a = level(l + 1);
        while (why_.empty()) {
            std::string_view op;
            for (const std::string_view o : kLevels[l])
                if (op.empty() && !o.empty() && eat(o)) op = o;
            if (op.empty()) break;
            const i64 b = level(l + 1);
            if (!why_.empty()) break;
            CalcValue v;
            if (!calc_op(op[0], {false, a, 0}, {false, b, 0}, false, &v, &why_)) break;
            a = v.i;
        }
        return a;
    }
    i64 one() {
        if (++deep_ > 200) return why_ = "too many brackets", 0;
        i64 v = 0;
        if (eat("-")) v = static_cast<i64>(0 - static_cast<u64>(one()));
        else if (eat("+")) v = one();
        else if (eat("~")) v = ~one();
        else if (eat("(")) {
            v = level(0);
            if (why_.empty() && !eat(")")) why_ = "a ) is missing";
        } else {
            v = word();
        }
        --deep_;
        return v;
    }
    i64 word() {
        space();
        if (i_ < s_.size() && s_[i_] == '\'') {
            size_t at = i_ + 1;
            if (at >= s_.size()) return why_ = "a character is missing after '", 0;
            char c = s_[at];
            if (c == '\\' && at + 1 < s_.size()) c = escaped(s_, &++at);
            i_ = at + 1;
            if (i_ < s_.size() && s_[i_] == '\'') ++i_;
            return static_cast<u8>(c);
        }
        const size_t from = i_;
        while (i_ < s_.size() && name_char(s_[i_])) ++i_;
        const std::string_view w = s_.substr(from, i_ - from);
        if (w.empty()) return why_ = from < s_.size() ? "\"" + std::string(s_.substr(from)) + "\" is not understood" : "a value is missing", 0;
        i64 v = 0;
        NumberLit n;
        if (digit(w[0]) && number_whole(w, NumberWay::kC, &n)) {
            if (n.too_large) why_ = std::string(w) + " has more than 64 bits";
            return static_cast<i64>(n.value);
        }
        if (!names_.find(w, &v)) why_ = "there is no label or name \"" + std::string(w) + "\"";
        return v;
    }

    std::string_view s_;
    const Names& names_;
    size_t i_ = 0;
    int deep_ = 0;
    std::string why_;
};

// ---------------------------------------------------------------- statements

struct Statement {
    u32 line = 0;
    std::string label, word;        // "loop" (or one, of the two), "addi"
    std::string rest;               // what is after the word, as written
    std::vector<std::string> args;  // the same, at its commas
};

std::vector<std::string> split_args(std::string_view s) {
    std::vector<std::string> out;
    size_t from = 0;
    int deep = 0;
    char in = 0;
    for (size_t i = 0; i <= s.size(); ++i) {
        const char c = i < s.size() ? s[i] : ',';
        if (i < s.size() && in) {
            if (c == '\\') ++i;
            else if (c == in) in = 0;
            continue;
        }
        if (c == '"') in = c;
        if (c == '\'' && i + 1 < s.size()) {  // ('a' or 'a)
            i += s[i + 1] == '\\' ? 2 : 1;
            if (i + 1 < s.size() && s[i + 1] == '\'') ++i;
            continue;
        }
        if (c == '(') ++deep;
        if (c == ')') --deep;
        if (c != ',' || (deep > 0 && i < s.size())) continue;
        const std::string_view a = str_trim(s.substr(std::min(from, s.size()), std::min(i, s.size()) - std::min(from, s.size())));
        if (!a.empty() || i < s.size() || !out.empty()) out.emplace_back(a);
        from = i + 1;
    }
    return out;
}

// The text's statements, comments taken out (# and //, and /* */ over lines).
std::vector<Statement> statements(std::string_view text) {
    std::vector<Statement> out;
    bool comment = false;
    u32 line = 0;
    const auto take = [&](std::string_view s) {
        for (;;) {
            s = str_trim(s);
            size_t n = 0;
            while (n < s.size() && name_char(s[n])) ++n;
            size_t colon = n;
            while (colon < s.size() && s[colon] == ' ') ++colon;
            if (!n || colon >= s.size() || s[colon] != ':') break;
            out.push_back({line, std::string(s.substr(0, n)), {}, {}, {}});
            s.remove_prefix(colon + 1);
        }
        if (s.empty()) return;
        Statement st;
        st.line = line;
        size_t n = 0;
        while (n < s.size() && name_char(s[n])) ++n;
        std::string_view rest = str_trim(s.substr(n));
        if (n && rest.starts_with('=') && !rest.starts_with("==")) {  // (NAME = VALUE: .set)
            st.word = ".set", st.rest = std::string(s);
            st.args = {std::string(s.substr(0, n)), std::string(str_trim(rest.substr(1)))};
        } else {
            if (!n) n = s.size(), rest = {};  // (not a word at all: said as it is)
            st.word = str_lower(s.substr(0, n)), st.rest = std::string(rest), st.args = split_args(rest);
        }
        out.push_back(std::move(st));
    };
    for (const std::string_view l : str_lines(text)) {
        ++line;
        std::string kept;
        char in = 0;
        for (size_t i = 0; i < l.size(); ++i) {
            if (comment) {
                if (l.substr(i).starts_with("*/")) comment = false, ++i, kept += ' ';
                continue;
            }
            const char c = l[i];
            if (in) {
                kept += c;
                if (c == '\\' && i + 1 < l.size()) kept += l[++i];
                else if (c == in) in = 0;
                continue;
            }
            if (c == '#' || l.substr(i).starts_with("//")) break;
            if (l.substr(i).starts_with("/*")) {
                comment = true, ++i;
                continue;
            }
            if (c == '\'' && i + 1 < l.size()) {  // (a character, which may be a # or a ;)
                kept += c, kept += l[++i];
                if (l[i] == '\\' && i + 1 < l.size()) kept += l[++i];
                if (i + 1 < l.size() && l[i + 1] == '\'') kept += l[++i];
                continue;
            }
            if (c == '"') in = c;
            if (c == ';') {
                take(kept), kept.clear();
                continue;
            }
            kept += c;
        }
        take(kept);
    }
    return out;
}

// ---------------------------------------------------------------- the short forms

// One that is a single instruction: its operands put in place ($0, $1, ...).
struct Short {
    const char* word;
    u32 args;
    const char* op;
    std::array<const char*, 3> as;
};
constexpr Short kShorts[] = {
    {"nop", 0, "addi", {"zero", "zero", "0"}},   {"mv", 2, "addi", {"$0", "$1", "0"}},        {"not", 2, "xori", {"$0", "$1", "-1"}},
    {"neg", 2, "sub", {"$0", "zero", "$1"}},     {"seqz", 2, "sltiu", {"$0", "$1", "1"}},     {"snez", 2, "sltu", {"$0", "zero", "$1"}},
    {"sltz", 2, "slt", {"$0", "$1", "zero"}},    {"sgtz", 2, "slt", {"$0", "zero", "$1"}},    {"beqz", 2, "beq", {"$0", "zero", "$1"}},
    {"bnez", 2, "bne", {"$0", "zero", "$1"}},    {"blez", 2, "bge", {"zero", "$0", "$1"}},    {"bgez", 2, "bge", {"$0", "zero", "$1"}},
    {"bltz", 2, "blt", {"$0", "zero", "$1"}},    {"bgtz", 2, "blt", {"zero", "$0", "$1"}},    {"bgt", 3, "blt", {"$1", "$0", "$2"}},
    {"ble", 3, "bge", {"$1", "$0", "$2"}},       {"bgtu", 3, "bltu", {"$1", "$0", "$2"}},     {"bleu", 3, "bgeu", {"$1", "$0", "$2"}},
    {"j", 1, "jal", {"zero", "$0", nullptr}},    {"jal", 1, "jal", {"ra", "$0", nullptr}},    {"call", 1, "jal", {"ra", "$0", nullptr}},
    {"tail", 1, "jal", {"zero", "$0", nullptr}}, {"jr", 1, "jalr", {"zero", "$0", nullptr}},  {"jalr", 1, "jalr", {"ra", "$0", nullptr}},
    {"ret", 0, "jalr", {"zero", "ra", nullptr}}, {"sgt", 3, "slt", {"$0", "$2", "$1"}},       {"sgtu", 3, "sltu", {"$0", "$2", "$1"}},
};

// The M extension's: assembled, so that the core can be seen to halt at one
// (or to run it, by a model of the project's).
constexpr const char* kMultiplies[] = {"mul", "mulh", "mulhsu", "mulhu", "div", "divu", "rem", "remu"};

// Directives that say nothing the core needs.
constexpr std::string_view kPassed[] = {".globl", ".global", ".local", ".weak", ".type", ".size", ".file", ".loc", ".ident", ".option", ".attribute", ".addrsig", ".addrsig_sym", ".p2alignl", ".end"};

// ---------------------------------------------------------------- the assembler

class Assembler final : public Names {
public:
    Assembler(std::string_view text, const InsnBook* book) : all_(statements(text)), book_(book) {}

    RvProgram run() {
        sizes_.resize(all_.size());
        // First how long each section is, then what each name is worth, then the bytes.
        for (pass_ = 0; pass_ < 3; ++pass_) {
            emit_ = pass_ == 2;
            at_ = kText;
            u32 from = kRvText;
            for (size_t s = 0; s < sections_.size(); ++s) {
                if (s == kData) from = kRvData;
                from = (from + sections_[s].align - 1) / sections_[s].align * sections_[s].align;
                sections_[s].from = from;
                from += static_cast<u32>(sections_[s].bytes.size());
            }
            for (Section& s : sections_) s.bytes.clear();
            for (i_ = 0; i_ < all_.size() && p_.faults.size() < kMostFaults; ++i_) statement(all_[i_]);
        }
        if (!p_.faults.empty()) {
            std::ranges::stable_sort(p_.faults, {}, &RvFault::line);
            return std::move(p_);
        }
        Section& code = sections_[kText];
        code.bytes.resize((code.bytes.size() + 3) / 4 * 4);
        p_.text = std::move(code.bytes);
        p_.lines = std::move(lines_);
        p_.lines.resize(p_.text.size() / 4);
        for (size_t s = kData; s < sections_.size(); ++s) {
            if (sections_[s].bytes.empty()) continue;
            p_.data.resize(sections_[s].from - kRvData);
            p_.data += sections_[s].bytes;
        }
        for (const auto& [name, l] : labels_)
            if (!l.value) p_.labels.emplace_back(name, address(l));
        std::ranges::stable_sort(p_.labels, {}, &std::pair<std::string, u32>::second);
        if (p_.text.empty() && p_.faults.empty()) p_.faults.push_back({1, "there are no instructions here"});
        if (!p_.find("_start", &p_.entry) && !p_.find("main", &p_.entry)) p_.entry = kRvText;
        return std::move(p_);
    }

    bool find(std::string_view name, i64* out) const override {
        if (name == ".") return moves_ = true, *out = here(), true;
        if (digit(name[0]) && (name.back() == 'f' || name.back() == 'b')) {  // (1f: the next 1:, 1b: the last)
            const auto it = numbered_.find(std::string(name.substr(0, name.size() - 1)));
            if (it == numbered_.end()) return false;
            const Label* to = nullptr;
            for (const auto& [i, l] : it->second)
                if (name.back() == 'b' ? i <= i_ : i > i_ && !to) to = &l;
            return to && (moves_ = true, *out = address(*to), true);
        }
        const auto it = labels_.find(name);
        if (it == labels_.end()) return false;
        moves_ = moves_ || it->second.moves || !it->second.value;
        return *out = it->second.value ? *it->second.value : address(it->second), true;
    }

private:
    enum At : u8 { kText, kData, kConst, kZero, kSections };
    struct Section {
        std::string bytes;
        u32 from = 0, align = 4;
    };
    struct Label {
        At in = kText;
        u32 at = 0;
        bool moves = false;          // (an .equ's: worked out from an address)
        std::optional<i64> value{};  // .equ's
    };

    u32 address(const Label& l) const { return sections_[l.in].from + l.at; }
    u32 here() const { return sections_[at_].from + static_cast<u32>(sections_[at_].bytes.size()); }

    void fault(const std::string& says) {
        if (std::ranges::none_of(p_.faults, [&](const RvFault& f) { return f.line == line_ && f.says == says; })) p_.faults.push_back({line_, says});
    }
    // Room left in the section for so many bytes.
    bool room(u64 n) {
        u64 used = 0;
        for (size_t s = at_ == kText ? kText : kData; s < (at_ == kText ? static_cast<size_t>(kData) : sections_.size()); ++s) used += sections_[s].bytes.size();
        const u64 most = at_ == kText ? kRvData - kRvText : (kRvMemory - kRvData) / 4 * 3;
        if (used + n <= most) return true;
        if (!full_) fault((at_ == kText ? "the instructions" : "the data") + std::string(" take more than the ") + std::to_string(most) + " bytes this core has for them");
        return full_ = true, false;
    }
    void put(u64 v, u32 bytes) {
        if (!room(bytes)) return;
        for (u32 i = 0; i < bytes; ++i) sections_[at_].bytes += static_cast<char>(v >> (8 * i) & 0xff);
    }
    // A value: in the first pass one not known yet is 0, and no fault.
    bool value(std::string_view s, i64* out, bool must = false) {
        *out = 0;
        std::string_view inner = s;
        int part = 0;
        if (s.starts_with('%')) {
            const size_t open = s.find('(');
            const std::string_view fn = s.substr(0, open);
            if ((fn != "%hi" && fn != "%lo") || open == std::string_view::npos || !s.ends_with(')')) return fault("only %hi(...) and %lo(...) are known, not " + std::string(s)), false;
            part = fn == "%hi" ? 1 : 2;
            inner = s.substr(open + 1, s.size() - open - 2);
        }
        std::string why;
        i64 v = 0;
        moves_ = false;
        if (!Expression(inner, *this).read(&v, &why)) {
            if (emit_ || must) fault(why);
            return false;
        }
        if (part == 1) v = (v + 0x800) >> 12 & 0xfffff;
        if (part == 2) v = static_cast<i32>(static_cast<u32>(v) << 20) >> 20;
        return *out = v, true;
    }
    int reg(std::string_view s) {
        const int r = rv_register_of(s);
        if (r < 0) fault("\"" + std::string(s) + "\" is no register of RV32I (x0 to x31, or a0, t1, sp...)");
        return r;
    }

    // ------------------------------------------------ a statement

    void statement(const Statement& s) {
        line_ = s.line;
        if (!s.label.empty()) return label(s.label);
        if (s.word.starts_with('.')) return directive(s);
        instruction(s);
    }

    void label(const std::string& name) {
        const Label l{at_, static_cast<u32>(sections_[at_].bytes.size()), false, {}};
        if (std::ranges::all_of(name, digit)) {
            std::vector<std::pair<size_t, Label>>& all = numbered_[name];
            if (!pass_) all.emplace_back(i_, l);
            return;
        }
        if (pass_) return;
        if (!labels_.emplace(name, l).second) fault("the label " + name + " is there twice");
    }

    void directive(const Statement& s) {
        const std::string& w = s.word;
        if (std::ranges::find(kPassed, w) != std::end(kPassed) || w.starts_with(".cfi_")) return;
        if (w == ".text") return void(at_ = kText);
        if (w == ".data" || w == ".sdata") return void(at_ = kData);
        if (w == ".rodata") return void(at_ = kConst);
        if (w == ".bss" || w == ".sbss") return void(at_ = kZero);
        if (w == ".section" || w == ".pushsection") {
            const std::string_view n = s.args.empty() ? std::string_view() : std::string_view(s.args[0]);
            const auto is = [&](std::string_view of) { return n == of || n.starts_with(std::string(of) + "."); };
            if (is(".text") || is(".init")) at_ = kText;
            else if (is(".rodata") || is(".srodata")) at_ = kConst;
            else if (is(".bss") || is(".sbss")) at_ = kZero;
            else if (is(".data") || is(".sdata")) at_ = kData;
            else if (n.starts_with(".note") || n.starts_with(".comment")) at_ = kConst;
            else fault("this core has the sections .text, .data, .rodata and .bss, not " + std::string(n.empty() ? "one with no name" : n));
            return;
        }
        if (w == ".align" || w == ".p2align" || w == ".balign") {
            i64 n = 0;
            if (s.args.empty()) return fault(w + " needs how much");
            if (!value(s.args[0], &n, true)) return;
            const bool power = w != ".balign";
            if (n < 0 || n > (power ? 12 : 4096) || (!power && !std::has_single_bit(static_cast<u64>(n)))) return fault(w + " " + s.args[0] + ": up to 4096 bytes, a power of two");
            const u32 each = power ? 1u << n : static_cast<u32>(n);
            Section& in = sections_[at_];
            in.align = std::max(in.align, each);
            const u32 more = (each - static_cast<u32>(in.bytes.size()) % each) % each;
            for (u32 k = 0; k < more && !full_; ++k) put(0, 1);
            return;
        }
        if (w == ".set" || w == ".equ" || w == ".equiv") {
            if (s.args.size() != 2) return fault(w + " takes a name and its value");
            i64 v = 0;
            // (One of a label that comes later is known the next time through.)
            if (!value(s.args[1], &v)) return;
            Label l;
            l.value = v, l.moves = moves_;
            labels_.insert_or_assign(s.args[0], l);
            return;
        }
        static constexpr std::pair<std::string_view, u32> kNumbers[] = {{".byte", 1}, {".half", 2}, {".short", 2}, {".hword", 2}, {".2byte", 2}, {".word", 4}, {".long", 4}, {".4byte", 4}, {".dword", 8}, {".quad", 8}, {".8byte", 8}};
        if (const auto d = std::ranges::find(kNumbers, w, &std::pair<std::string_view, u32>::first); d != std::end(kNumbers)) {
            for (const std::string& a : s.args) {
                i64 v = 0;
                (void)value(a, &v);
                const u32 bits = d->second * 8;
                if (emit_ && bits < 64 && (v < -(i64{1} << (bits - 1)) || v >= i64{1} << bits)) fault(a + " does not fit in " + w + "'s " + std::to_string(d->second) + (d->second == 1 ? " byte" : " bytes"));
                mark_line();
                put(static_cast<u64>(v), d->second);
            }
            return;
        }
        if (w == ".ascii" || w == ".asciz" || w == ".string") {
            for (const std::string& a : s.args) {
                if (a.size() < 2 || a.front() != '"' || a.back() != '"') return fault(w + " takes text in \"quotes\"");
                const std::string_view in = std::string_view(a).substr(0, a.size() - 1);
                for (size_t k = 1; k < in.size() && !full_; ++k) put(static_cast<u8>(in[k] == '\\' && k + 1 < in.size() ? escaped(in, &++k) : in[k]), 1);
                if (w != ".ascii") put(0, 1);
            }
            return;
        }
        if (w == ".space" || w == ".zero" || w == ".skip" || w == ".comm" || w == ".lcomm") {
            const bool common = w.ends_with("comm");
            i64 n = 0, with = 0;
            if (s.args.size() < (common ? 2u : 1u)) return fault(w + " needs how many bytes");
            if (!value(s.args[common ? 1 : 0], &n, true) || (!common && s.args.size() > 1 && !value(s.args[1], &with))) return;
            if (n < 0) return fault(w + " of less than nothing");
            const At was = at_;
            if (common) {
                at_ = kZero;
                while (sections_[at_].bytes.size() % 4 && room(1)) put(0, 1);
                label(s.args[0]);
            }
            if (room(static_cast<u64>(n))) sections_[at_].bytes.append(static_cast<size_t>(n), static_cast<char>(with));
            at_ = was;
            return;
        }
        if (w == ".insn" && s.args.size() == 2 && s.args[0] == "4") {
            i64 v = 0;
            (void)value(s.args[1], &v);
            return word(static_cast<u32>(v));
        }
        fault("the directive " + w + " is not one this assembler knows");
    }

    // ------------------------------------------------ an instruction

    void mark_line() {
        if (!emit_ || at_ != kText) return;
        const size_t n = sections_[kText].bytes.size() / 4;
        if (lines_.size() <= n) lines_.resize(n + 1);
        if (!lines_[n]) lines_[n] = line_;
    }
    void word(u32 w) {
        if (at_ != kText) {
            if (!full_) fault("an instruction in the data: .text goes before it");
            return;
        }
        if (sections_[kText].bytes.size() % 4) return fault("an instruction's address is a multiple of 4: .align 2 before it");
        mark_line();
        put(w, 4);
    }
    void make(const RvOp& op, int rd, int rs1, int rs2, i64 imm) {
        std::string why;
        if (rd < 0 || rs1 < 0 || rs2 < 0) return word(0);
        if (emit_ && !rv_fits(op, imm, &why)) fault(why), imm = 0;
        word(rv_word(op, static_cast<u32>(rd), static_cast<u32>(rs1), static_cast<u32>(rs2), static_cast<i32>(imm)));
    }
    static const RvOp* op_of(std::string_view name) {
        const std::vector<RvOp>& all = rv_ops();
        const auto it = std::ranges::find_if(all, [&](const RvOp& o) { return name == o.name; });
        return it == all.end() ? nullptr : &*it;
    }

    // "12(sp)": its two parts (false: it is not so written).
    static bool place(std::string_view s, std::string_view* offset, std::string_view* base) {
        const size_t open = s.rfind('(');
        if (open == std::string_view::npos || !s.ends_with(')')) return false;
        *offset = str_trim(s.substr(0, open)), *base = str_trim(s.substr(open + 1, s.size() - open - 2));
        return !offset->starts_with('%') || offset->ends_with(')');
    }
    // An address made in two: auipc into `via`, and the rest in `op`.
    void far(const RvOp& op, int value_reg, int via, std::string_view to) {
        i64 at = 0;
        const u32 pc = here();
        if (!value(to, &at) && emit_) return;
        const i64 away = at - pc;
        make(*op_of("auipc"), via, 0, 0, (away + 0x800) & ~i64{0xfff});
        const i64 low = static_cast<i32>(static_cast<u32>(away) << 20) >> 20;
        if (op.form == RvForm::kS) make(op, 0, via, value_reg, low);
        else make(op, value_reg, via, 0, low);
    }

    void instruction(const Statement& s) {
        std::string name = s.word;
        std::vector<std::string> a = s.args;
        for (const Short& r : kShorts) {
            if (name != r.word || a.size() != r.args) continue;
            std::vector<std::string> as;
            for (const char* t : r.as)
                if (t) as.push_back(t[0] == '$' ? a[static_cast<size_t>(t[1] - '0')] : std::string(t));
            name = r.op, a = std::move(as);
            break;
        }
        if (name == "li" || name == "la" || name == "lla") {
            if (a.size() != 2) return fault(name + " takes a register and a value");
            const int rd = reg(a[0]);
            if (name != "li") return far(*op_of("addi"), rd, rd, a[1]);
            i64 v = 0;
            const bool known = value(a[1], &v);
            if (v < -(i64{1} << 31) || v >= i64{1} << 32) return fault(a[1] + " has more than 32 bits");
            v = static_cast<i32>(static_cast<u32>(v));
            // (One or two instructions, and as many the next time through: two where it may yet change.)
            u8& size = sizes_[i_];
            if (!pass_) size = !known || moves_ ? 2 : (v >= -2048 && v <= 2047) || !(v & 0xfff) ? 1 : 2;
            const i64 low = static_cast<i32>(static_cast<u32>(v) << 20) >> 20;
            if (size == 1 && v >= -2048 && v <= 2047) return make(*op_of("addi"), rd, 0, 0, v);
            make(*op_of("lui"), rd, 0, 0, (v + 0x800) & ~i64{0xfff});
            if (size == 2) make(*op_of("addi"), rd, rd, 0, low);
            return;
        }
        const RvOp* op = op_of(name);
        if (!op) {
            if (custom(s)) return;
            const auto m = std::ranges::find_if(kMultiplies, [&](const char* n) { return name == n; });
            if (m != std::end(kMultiplies) && a.size() == 3) {
                const int rd = reg(a[0]), rs1 = reg(a[1]), rs2 = reg(a[2]);
                return make({*m, RvForm::kR, RvDoes::kAlu, 0x02000033u | static_cast<u32>(m - std::begin(kMultiplies)) << 12, 0xfe00707f}, rd, rs1, rs2, 0);
            }
            fault("RV32I has no instruction \"" + name + "\", and no model in the project's " + std::string(kInsnFile) + " has that name");
            return word(0);
        }
        const auto takes = [&](size_t n, const char* form) {
            if (a.size() == n) return true;
            return fault(name + " is written " + name + " " + form), word(0), false;
        };
        i64 v = 0;
        std::string_view offset, base;
        switch (op->form) {
            case RvForm::kR: {
                if (!takes(3, "rd, rs1, rs2")) return;
                const int rd = reg(a[0]), rs1 = reg(a[1]), rs2 = reg(a[2]);
                return make(*op, rd, rs1, rs2, 0);
            }
            case RvForm::kShift:
            case RvForm::kI: {
                if (op->does == RvDoes::kAlu) {
                    if (!takes(3, "rd, rs1, value")) return;
                    const int rd = reg(a[0]), rs1 = reg(a[1]);
                    (void)value(a[2], &v);
                    return make(*op, rd, rs1, 0, v);
                }
                if (op->does == RvDoes::kJumpTo && a.size() == 3) a = {a[0], a[2] + "(" + a[1] + ")"};
                if (!takes(2, "rd, offset(rs1)")) return;
                const int rd = reg(a[0]);
                if (!place(a[1], &offset, &base)) {
                    if (op->does == RvDoes::kLoad) return far(*op, rd, rd, a[1]);
                    offset = {}, base = a[1];
                }
                const int rs1 = reg(base);
                if (!offset.empty()) (void)value(offset, &v);
                return make(*op, rd, rs1, 0, v);
            }
            case RvForm::kS: {
                if (a.size() == 3) {
                    const int from = reg(a[0]), via = reg(a[2]);
                    return far(*op, from, via, a[1]);
                }
                if (!takes(2, "rs2, offset(rs1)")) return;
                if (!place(a[1], &offset, &base)) return fault(name + " to a label needs a register to make its address in: " + name + " " + a[0] + ", " + a[1] + ", t0"), word(0);
                const int rs1 = reg(base), rs2 = reg(a[0]);
                if (!offset.empty()) (void)value(offset, &v);
                return make(*op, 0, rs1, rs2, v);
            }
            case RvForm::kB: {
                if (!takes(3, "rs1, rs2, label")) return;
                const int rs1 = reg(a[0]), rs2 = reg(a[1]);
                if (value(a[2], &v)) v -= here();
                return make(*op, 0, rs1, rs2, v);
            }
            case RvForm::kU: {
                if (!takes(2, "rd, value")) return;
                const int rd = reg(a[0]);
                (void)value(a[1], &v);
                if (emit_ && (v < -(1 << 19) || v >= 1 << 20)) fault(name + " takes the upper 20 bits, 0 to 0xfffff, not " + a[1]);
                return make(*op, rd, 0, 0, v << 12);
            }
            case RvForm::kJ: {
                if (!takes(2, "rd, label")) return;
                const int rd = reg(a[0]);
                if (value(a[1], &v)) v -= here();
                return make(*op, rd, 0, 0, v);
            }
            case RvForm::kFence: {
                const auto set = [](std::string_view of) {
                    i64 b = 0;
                    for (const char c : of) b |= c == 'i' ? 8 : c == 'o' ? 4 : c == 'r' ? 2 : 1;
                    return b;
                };
                return word(rv_word(*op, 0, 0, 0, static_cast<i32>(a.size() == 2 ? set(a[0]) << 4 | set(a[1]) : 0xff)));
            }
            case RvForm::kAlone: return word(op->match);
        }
    }

    // ------------------------------------------------ the project's own

    // The operands as the syntax has them ("{rd}, {imm}({rs1})"), or at
    // commas alone, as the macros of its header are written (custominsn.hpp).
    static bool operands(const CustomInsn& c, const Statement& s, std::map<std::string, std::string>* out) {
        std::string want, got;
        for (const char ch : std::string_view(c.syntax).substr(std::min(c.syntax.size(), c.syntax.find(' '))))
            if (ch != ' ' && ch != '\t') want += ch;
        for (const char ch : s.rest)
            if (ch != ' ' && ch != '\t') got += ch;
        std::vector<std::string> names;
        size_t g = 0;
        bool same = true;
        for (size_t i = 0; i < want.size(); ++i) {
            if (want[i] != '{') {
                same = same && g < got.size() && got[g] == want[i], ++g;
                continue;
            }
            const size_t close = want.find('}', i);
            if (close == std::string::npos) return false;
            names.push_back(want.substr(i + 1, close - i - 1));
            i = close;
            if (!same) continue;
            size_t end = i + 1 < want.size() ? got.find(want[i + 1], g) : got.size();
            if (end == std::string::npos || g > end) end = got.size(), same = i + 1 == want.size();
            if (same) (*out)[names.back()] = got.substr(g, end - g);
            g = end;
        }
        if (same && g == got.size()) return true;
        if (s.args.size() != names.size()) return false;
        out->clear();
        for (size_t i = 0; i < names.size(); ++i) (*out)[names[i]] = s.args[i];
        return true;
    }

    bool custom(const Statement& s) {
        if (!book_) return false;
        const auto c = std::ranges::find_if(book_->insns(), [&](const CustomInsn& x) {
            return x.set->machine == kRiscv && x.is.bits == 32 && str_lower(std::string_view(x.syntax).substr(0, x.syntax.find(' '))) == s.word;
        });
        if (c == book_->insns().end()) return false;
        std::map<std::string, std::string> given;
        if (!operands(*c, s, &given)) return fault("it is written " + c->syntax), word(0), true;
        u64 w = c->is.match;
        for (const InsnOperand& o : c->operands) {
            const auto it = given.find(o.name);
            if (it == given.end()) continue;  // (its syntax does not say it)
            const std::string& said = it->second;
            i64 v = 0;
            if (o.kind == InsnOperand::kRegister) {
                const InsnRegisters& file = c->set->files.at(o.file);
                v = o.file == "x" ? rv_register_of(said) : std::ranges::find(file.names, said) - file.names.begin();
                if (v < 0 || v >= static_cast<i64>(file.names.size())) fault("\"" + said + "\" is no register of " + o.file), v = 0;
            } else if (const auto n = std::ranges::find(o.names, said); o.kind == InsnOperand::kNamed && n != o.names.end()) {
                v = n - o.names.begin();
            } else {
                if (!value(said, &v)) continue;
                if (o.kind == InsnOperand::kPcRelative) v -= here();
                v -= o.plus;
                const bool whole = v % static_cast<i64>(o.scale) == 0;
                v /= static_cast<i64>(o.scale);
                const bool sign = o.kind == InsnOperand::kSigned || o.kind == InsnOperand::kPcRelative;
                const i64 high = o.width > 62 ? i64{1} << 62 : i64{1} << (sign ? o.width - 1 : o.width);
                u64 low = ~0ull;
                for (const InsnOperand::Piece& p : o.pieces) low = std::min<u64>(low, p.from);
                if (emit_ && (!whole || v < (sign ? -high : 0) || v >= high || (static_cast<u64>(v) & ((1ull << low) - 1)))) fault(said + " does not fit " + o.name), v = 0;
            }
            for (const InsnOperand::Piece& p : o.pieces) w |= (static_cast<u64>(v) >> p.from & ((1ull << p.width) - 1)) << p.at;
        }
        return word(static_cast<u32>(w)), true;
    }

    std::vector<Statement> all_;
    const InsnBook* book_;
    RvProgram p_;
    std::array<Section, kSections> sections_;
    std::map<std::string, Label, std::less<>> labels_;
    std::map<std::string, std::vector<std::pair<size_t, Label>>> numbered_;
    std::vector<u32> lines_;
    std::vector<u8> sizes_;  // (li's: how many instructions it is)
    size_t i_ = 0;
    u32 line_ = 0;
    At at_ = kText;
    int pass_ = 0;
    bool emit_ = false, full_ = false;
    mutable bool moves_ = false;  // (the value just read has an address in it)
};

struct Labels final : Names {
    explicit Labels(const RvProgram& p) : p_(p) {}
    bool find(std::string_view name, i64* out) const override {
        u32 at = 0;
        return p_.find(name, &at) && (*out = at, true);
    }
    const RvProgram& p_;
};

}  // namespace

std::string RvProgram::label(u32 at) const {
    const auto it = std::ranges::lower_bound(labels, at, {}, &std::pair<std::string, u32>::second);
    return it != labels.end() && it->second == at ? it->first : std::string();
}

bool RvProgram::find(std::string_view name, u32* at) const {
    const auto it = std::ranges::find(labels, name, &std::pair<std::string, u32>::first);
    return it != labels.end() && (*at = it->second, true);
}

RvProgram rv_assemble(std::string_view text, const InsnBook* book) { return Assembler(text, book).run(); }

bool rv_value(std::string_view text, const RvProgram& p, i64* out, std::string* why) { return Expression(text, Labels(p)).read(out, why); }

}  // namespace blit

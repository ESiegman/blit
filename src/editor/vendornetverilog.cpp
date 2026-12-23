// A structural Verilog netlist as a Netlist (vendornet.hpp): modules of
// instances, wires and assigns, as synthesis and place-and-route tools
// write them. A module with behaviour in it (a primitive's simulation model
// written along) is a primitive: its ports only. Where a cell comes from
// in the sources is read from what each tool puts beside it: an attribute
// ((* src = "top.v:12.3-12.9" *)), a comment after it
// ("// c:/work/top.v(29[10] 38[6])", Lattice's LSE), or one before it that
// counts in a table of files ("// @5:12", Synplify).
#include <algorithm>
#include <cctype>
#include <optional>
#include <utility>

#include "vendornet.hpp"

namespace blit {

namespace {

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$'; }

class Lexer {
public:
    enum Kind : u8 { kEnd, kWord, kNumber, kString, kPunct };
    explicit Lexer(std::string_view t) : t_(t) { next(); }

    Kind kind = kEnd;
    std::string_view text;  // (an escaped name's: without its backslash)
    bool escaped = false;
    std::string_view after;   // the comment on the same line as the token before this one
    std::string_view before;  // the last comment before this one
    std::vector<std::pair<int, std::string_view>> files;  // Synplify's table

    bool is(std::string_view p) const { return kind == kPunct && text == p; }
    bool word(std::string_view w) const { return kind == kWord && !escaped && text == w; }
    size_t line() const { return 1 + static_cast<size_t>(std::ranges::count(t_.substr(0, at_), '\n')); }

    void next() {
        skip();
        escaped = false;
        if (at_ >= t_.size()) return void(kind = kEnd);
        const size_t from = at_;
        const char c = t_[at_];
        if (c == '\\') {
            while (at_ < t_.size() && !std::isspace(static_cast<unsigned char>(t_[at_]))) ++at_;
            kind = kWord, escaped = true;
            text = t_.substr(from + 1, at_ - from - 1);
            return;
        }
        if (c == '"') {
            ++at_;
            while (at_ < t_.size() && t_[at_] != '"') at_ += t_[at_] == '\\' ? 2 : 1;
            at_ = std::min(at_, t_.size());
            kind = kString;
            text = t_.substr(from + 1, at_ - from - 1);
            at_ = std::min(at_ + 1, t_.size());
            return;
        }
        if (std::isdigit(static_cast<unsigned char>(c)) || c == '\'') {
            while (at_ < t_.size() && (word_char(t_[at_]) || (t_[at_] == '.' && at_ + 1 < t_.size() && std::isdigit(static_cast<unsigned char>(t_[at_ + 1]))))) ++at_;
            size_t p = at_;
            while (p < t_.size() && t_[p] == ' ') ++p;
            if (p < t_.size() && t_[p] == '\'') {
                at_ = p + 1;
                if (at_ < t_.size() && (t_[at_] == 's' || t_[at_] == 'S')) ++at_;
                if (at_ < t_.size()) ++at_;  // (its base)
                while (at_ < t_.size() && t_[at_] == ' ') ++at_;
                while (at_ < t_.size() && (word_char(t_[at_]) || t_[at_] == '?')) ++at_;
            }
            kind = kNumber;
            text = t_.substr(from, at_ - from);
            return;
        }
        if (word_char(c)) {
            while (at_ < t_.size() && word_char(t_[at_])) ++at_;
            kind = kWord;
            text = t_.substr(from, at_ - from);
            return;
        }
        kind = kPunct;
        at_ += t_.substr(at_).starts_with("(*") && !t_.substr(at_).starts_with("(*)") ? 2 : t_.substr(at_).starts_with("*)") ? 2 : 1;
        text = t_.substr(from, at_ - from);
    }
    // Past a word of its own, anywhere ahead: "endmodule" (false: none).
    bool past(std::string_view w) {
        while (kind != kEnd && !word(w)) next();
        const bool found = kind != kEnd;
        if (found) next();
        return found;
    }

private:
    std::string_view rest_of_line() {
        const size_t end = std::min(t_.find('\n', at_), t_.size());
        const std::string_view l = t_.substr(at_, end - at_);
        at_ = end;
        return l;
    }
    void skip() {
        after = before = {};
        bool same_line = true;
        while (at_ < t_.size()) {
            const char c = t_[at_];
            if (c == '\n') same_line = false;
            if (std::isspace(static_cast<unsigned char>(c))) {
                ++at_;
                continue;
            }
            const std::string_view rest = t_.substr(at_, 2);
            if (rest == "//") {
                const std::string_view l = rest_of_line();
                (same_line ? after : before) = l;
                table(l);
                continue;
            }
            if (rest == "/*") {
                const size_t end = t_.find("*/", at_ + 2);
                at_ = end == std::string_view::npos ? t_.size() : end + 2;
                continue;
            }
            if (c == '`') {
                directive();
                continue;
            }
            return;
        }
    }
    // // file 5 "c:\work\top.v "
    void table(std::string_view l) {
        l.remove_prefix(2);
        while (l.starts_with(' ')) l.remove_prefix(1);
        if (!l.starts_with("file ")) return;
        l.remove_prefix(5);
        int n = 0;
        size_t i = 0;
        while (i < l.size() && std::isdigit(static_cast<unsigned char>(l[i]))) n = n * 10 + (l[i++] - '0');
        const size_t a = l.find('"', i), b = l.rfind('"');
        if (i == 0 || i > 6 || a == std::string_view::npos || b <= a) return;
        l = l.substr(a + 1, b - a - 1);
        if (l.starts_with('\\')) l.remove_prefix(1);  // (its names are escaped, as a Verilog name is)
        while (l.ends_with(' ')) l.remove_suffix(1);
        files.emplace_back(n, l);
    }
    // `timescale and the like: the line. `ifdef: as if nothing were defined.
    void directive() {
        std::string_view l = rest_of_line();
        auto starts = [&](std::string_view w) { return l.starts_with(w) && (l.size() == w.size() || !word_char(l[w.size()])); };
        if (starts("`pragma") && l.find("begin_protected") != std::string_view::npos) {
            const size_t end = t_.find("end_protected", at_);
            at_ = end == std::string_view::npos ? t_.size() : end;
            (void)rest_of_line();
            return;
        }
        // (a `else come to was after the part kept: that is left out)
        const bool out = starts("`ifdef") || starts("`else") || starts("`elsif");
        if (!out) return;
        for (int depth = 1; at_ < t_.size() && depth > 0;) {
            while (at_ < t_.size() && std::isspace(static_cast<unsigned char>(t_[at_]))) ++at_;
            const bool from_if = l.starts_with("`ifdef");
            std::string_view n = rest_of_line();
            if (n.starts_with("`ifdef") || n.starts_with("`ifndef")) ++depth;
            else if (n.starts_with("`endif")) --depth;
            else if (n.starts_with("`else") && depth == 1 && from_if) return;
        }
    }

    std::string_view t_;
    size_t at_ = 0;
};

// A sized number's bits, the least significant first (4'hA, 8'b0101xx01, 12).
std::vector<i64> number_bits(std::string_view s) {
    const size_t q = s.find('\'');
    if (q == std::string_view::npos || q + 1 >= s.size()) {
        const u64 v = std::strtoull(std::string(s).c_str(), nullptr, 10);
        std::vector<i64> out(32);
        for (size_t i = 0; i < 32; ++i) out[i] = (v >> i) & 1 ? kBit1 : kBit0;
        return out;
    }
    const size_t width = std::clamp<size_t>(q ? std::strtoull(std::string(s.substr(0, q)).c_str(), nullptr, 10) : 32, 1, 1u << 16);
    size_t at = q + 1;
    if (s[at] == 's' || s[at] == 'S') ++at;
    const char base = at < s.size() ? static_cast<char>(std::tolower(static_cast<unsigned char>(s[at]))) : 'b';
    std::string digits;
    for (const char c : s.substr(std::min(at + 1, s.size())))
        if (c != '_' && c != ' ') digits += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    std::vector<i64> out;
    if (base == 'd') {
        const u64 v = std::strtoull(digits.c_str(), nullptr, 10);
        for (size_t i = 0; i < 64; ++i) out.push_back((v >> i) & 1 ? kBit1 : kBit0);
    } else {
        const int per = base == 'h' ? 4 : base == 'o' ? 3 : 1;
        for (size_t i = digits.size(); i-- > 0;) {
            const char c = digits[i];
            const int v = c >= 'a' && c <= 'f' ? c - 'a' + 10 : std::isdigit(static_cast<unsigned char>(c)) ? c - '0' : -1;
            for (int b = 0; b < per; ++b) out.push_back(v < 0 ? (c == 'z' || c == '?' ? kBitZ : kBitX) : (v >> b) & 1 ? kBit1 : kBit0);
        }
    }
    const i64 fill = !out.empty() && out.back() <= kBitX ? out.back() : kBit0;
    out.resize(width, fill);
    return out;
}

// LSE's comment after a cell: "// c:/work/top.v(29[10] 38[6])".
std::string place_after(std::string_view c) {
    if (c.size() < 6) return {};
    c.remove_prefix(2);
    while (c.starts_with(' ')) c.remove_prefix(1);
    const size_t open = c.rfind('(');
    if (open == std::string_view::npos || open == 0) return {};
    const std::string_view path = c.substr(0, open);
    if (path.find('.') == std::string_view::npos) return {};
    std::string line, col;
    size_t i = open + 1;
    while (i < c.size() && std::isdigit(static_cast<unsigned char>(c[i]))) line += c[i++];
    if (line.empty() || i >= c.size() || c[i] != '[') return {};
    ++i;
    while (i < c.size() && std::isdigit(static_cast<unsigned char>(c[i]))) col += c[i++];
    std::string out = std::string(path) + ":" + line + "." + (col.empty() ? "0" : col);
    std::ranges::replace(out, '\\', '/');
    return out;
}

struct Wire {
    std::vector<i64> bits;  // the least significant first
    i64 left = 0, right = 0;
    std::string src;
    bool escaped = false;
};

struct Later {  // a cell's pin to be settled once every module is read
    u32 module, cell, conn;
    int place;  // (its place where it was given by place, else -1)
};

class Reader {
public:
    explicit Reader(std::string_view text) : l_(text) {}

    bool read(Netlist* out, std::string* why) {
        out_ = out;
        while (l_.kind != Lexer::kEnd) {
            if (l_.is("(*")) {
                (void)attributes(nullptr);
                continue;
            }
            if (l_.word("module") || l_.word("macromodule")) {
                if (!module()) return *why = "line " + std::to_string(l_.line()) + ": a module that is not as a netlist writes one", false;
                continue;
            }
            if (l_.word("primitive") && !l_.past("endprimitive")) break;
            if (l_.kind != Lexer::kEnd) l_.next();
        }
        if (out->modules.empty()) return *why = "no module in it", false;
        if (cut_) return *why = "it ends in the middle of a module: the tool may still be writing it", false;
        settle();
        return true;
    }

private:
    std::string attributes(std::vector<std::pair<std::string, std::string>>* all) {  // at "(*": past "*)"; its src
        std::string src;
        l_.next();
        while (l_.kind != Lexer::kEnd && !l_.is("*)")) {
            const std::string key(l_.text);
            l_.next();
            if (l_.is("=")) {
                l_.next();
                if (key == "src") src = l_.text;
                else if (all) all->emplace_back(key, std::string(l_.text));
                l_.next();
            }
            if (l_.is(",")) l_.next();
        }
        l_.next();
        return src;
    }

    std::optional<std::pair<i64, i64>> range() {  // at "[": past "]"
        if (!l_.is("[")) return std::nullopt;
        l_.next();
        auto number = [&] {
            const bool minus = l_.is("-");
            if (minus) l_.next();
            const i64 v = l_.kind == Lexer::kNumber ? std::atoll(std::string(l_.text).c_str()) : 0;
            l_.next();
            return minus ? -v : v;
        };
        const i64 a = number();
        i64 b = a;
        if (l_.is(":")) l_.next(), b = number();
        while (l_.kind != Lexer::kEnd && !l_.is("]")) l_.next();
        l_.next();
        return std::pair{a, b};
    }

    Wire& wire(std::string_view name, std::optional<std::pair<i64, i64>> r = std::nullopt) {
        const auto [it, fresh] = wires_.try_emplace(name);
        Wire& w = it->second;
        if (fresh) order_.push_back(name);
        if (fresh || (r && w.bits.size() == 1 && r->first != r->second)) {
            if (r) w.left = r->first, w.right = r->second;
            const u64 n = std::min<u64>(static_cast<u64>(w.left > w.right ? w.left - w.right : w.right - w.left) + 1, 1u << 20);
            while (w.bits.size() < n) w.bits.push_back(fresh_bit());
        }
        return w;
    }
    i64 fresh_bit() {
        parent_.push_back(static_cast<i64>(parent_.size()));
        return static_cast<i64>(parent_.size()) - 1;
    }
    i64 root(i64 b) {
        while (b >= 0 && parent_[static_cast<size_t>(b)] != b) {
            i64& up = parent_[static_cast<size_t>(b)];
            if (up >= 0) up = parent_[static_cast<size_t>(up)];
            b = up;
        }
        return b;
    }

    // An operand's bits, the least significant first; *plain false where
    // there is more to it than names, parts, numbers and concatenations.
    std::vector<i64> operand(bool* plain) {
        if (l_.is("{")) {
            l_.next();
            std::vector<std::vector<i64>> parts;
            while (l_.kind != Lexer::kEnd && !l_.is("}")) {
                if (l_.kind == Lexer::kNumber && l_.text.find('\'') == std::string_view::npos) {  // ({4{x}})
                    const u64 times = std::min<u64>(std::strtoull(std::string(l_.text).c_str(), nullptr, 10), 1u << 16);
                    l_.next();
                    if (l_.is("{")) {
                        const std::vector<i64> once = operand(plain);
                        for (u64 k = 0; k < times && parts.size() < (1u << 16); ++k) parts.push_back(once);
                    }
                } else {
                    parts.push_back(expression(plain));
                }
                if (l_.is(",")) l_.next();
                else if (!l_.is("}")) *plain = false, l_.next();
            }
            l_.next();
            std::vector<i64> out;
            for (size_t i = parts.size(); i-- > 0;) out.insert(out.end(), parts[i].begin(), parts[i].end());
            return out;
        }
        if (l_.is("(")) {
            l_.next();
            std::vector<i64> in = expression(plain);
            if (l_.is(")")) l_.next();
            return in;
        }
        if (l_.kind == Lexer::kNumber) {
            std::vector<i64> out = number_bits(l_.text);
            l_.next();
            return out;
        }
        if (l_.kind == Lexer::kWord) {
            const std::string_view name = l_.text;
            l_.next();
            if (!l_.is("[")) return wire(name).bits;
            const auto r = range();
            const Wire& w = wire(name);
            std::vector<i64> out;
            const i64 step = w.left >= w.right ? 1 : -1;
            const i64 lo = (r->second - w.right) * step, hi = (r->first - w.right) * step;
            for (i64 k = std::min(lo, hi); k <= std::max(lo, hi) && out.size() < (1u << 20); ++k)
                out.push_back(k >= 0 && static_cast<size_t>(k) < w.bits.size() ? w.bits[static_cast<size_t>(k)] : kBitX);
            return out;
        }
        *plain = false;
        if (l_.kind != Lexer::kEnd && !l_.is(";") && !l_.is(")") && !l_.is("}") && !l_.is(",")) l_.next();
        return {};
    }
    std::vector<i64> expression(bool* plain) {
        std::vector<i64> out;
        bool first = true;
        while (l_.kind != Lexer::kEnd && !l_.is(";") && !l_.is(")") && !l_.is("}") && !l_.is(",")) {
            if (l_.kind == Lexer::kPunct && !l_.is("{") && !l_.is("(")) {  // (an operator)
                *plain = false;
                l_.next();
                continue;
            }
            std::vector<i64> more = operand(plain);
            if (first) out = std::move(more);
            else out.insert(out.end(), more.begin(), more.end()), *plain = false;
            first = false;
        }
        return out;
    }

    void to_semicolon() {
        while (l_.kind != Lexer::kEnd && !l_.is(";")) l_.next();
        l_.next();
    }

    // "input [3:0] a, b": after its first word. In a module's head it goes on to the next direction.
    void ports(NlDir dir, bool head) {
        std::optional<std::pair<i64, i64>> r;
        while (l_.kind != Lexer::kEnd) {
            if (l_.is("[")) {
                r = range();
            } else if (l_.is("(*")) {
                (void)attributes(nullptr);
            } else if (l_.kind == Lexer::kWord) {
                if (!l_.escaped && (l_.text == "wire" || l_.text == "reg" || l_.text == "logic" || l_.text == "tri" || l_.text == "signed")) {
                    l_.next();
                    continue;
                }
                if (head && !l_.escaped && (l_.text == "input" || l_.text == "output" || l_.text == "inout")) return;
                (void)wire(l_.text, r);
                dirs_[l_.text] = dir;
                if (head) port_order_.push_back(l_.text);
                l_.next();
            } else if (l_.is(",")) {
                l_.next();
            } else {
                break;
            }
        }
    }

    bool module() {
        wires_.clear(), order_.clear(), dirs_.clear(), port_order_.clear();
        parent_.assign(2, 0), parent_[1] = 1;
        cell_at_.clear();
        params_.clear();
        l_.next();
        if (l_.kind != Lexer::kWord) return false;
        NlModule m;
        m.name = m.shown = std::string(l_.text);
        const u32 me = static_cast<u32>(out_->modules.size());
        std::unordered_map<std::string_view, Lexer> said;  // (the ports given as an expression, where that is)
        l_.next();
        if (l_.is("#")) {  // (its parameters)
            l_.next();
            for (int depth = 0; l_.kind != Lexer::kEnd; l_.next()) {
                depth += l_.is("(") ? 1 : l_.is(")") ? -1 : 0;
                if (depth == 0) break;
            }
            l_.next();
        }
        if (l_.is("(")) {
            l_.next();
            while (l_.kind != Lexer::kEnd && !l_.is(")")) {
                if (l_.is("(*")) {
                    (void)attributes(nullptr);
                } else if (l_.word("input") || l_.word("output") || l_.word("inout")) {
                    const NlDir d = l_.text == "output" ? NlDir::kOut : l_.text == "inout" ? NlDir::kInOut : NlDir::kIn;
                    l_.next();
                    ports(d, true);
                } else if (l_.is(".")) {  // (.a({\a[1] ,\a[0] }): read once its parts are declared)
                    l_.next();
                    const std::string_view name = l_.text;
                    l_.next();
                    port_order_.push_back(name);
                    said.emplace(name, l_);
                    for (int depth = 0; l_.kind != Lexer::kEnd; l_.next()) {
                        depth += l_.is("(") ? 1 : l_.is(")") ? -1 : 0;
                        if (depth == 0) break;
                    }
                    l_.next();
                } else {
                    if (l_.kind == Lexer::kWord) port_order_.push_back(l_.text);
                    l_.next();
                }
            }
            l_.next();
        }
        if (!l_.is(";")) return false;
        l_.next();
        bool behaviour = false, logic = false, closed = false;
        while (l_.kind != Lexer::kEnd) {
            if (l_.word("endmodule")) {
                l_.next();
                closed = true;
                break;
            }
            const std::string_view before = l_.before;
            std::string src;
            if (l_.is("(*")) {
                src = attributes(&params_);
                if (l_.is("(*") || l_.kind == Lexer::kEnd) continue;
            }
            if (l_.is(";")) {
                l_.next();
                continue;
            }
            if (l_.kind != Lexer::kWord) {
                behaviour = true;
                l_.next();
                continue;
            }
            if (src.empty()) src = place_before(before);
            if (l_.escaped) {
                if (!instance(&m, me, std::move(src))) behaviour = true;
                continue;
            }
            const std::string_view w = l_.text;
            if (w == "input" || w == "output" || w == "inout") {
                l_.next();
                ports(w == "output" ? NlDir::kOut : w == "inout" ? NlDir::kInOut : NlDir::kIn, false);
                to_semicolon();
            } else if (w == "wire" || w == "tri" || w == "tri0" || w == "tri1" || w == "wand" || w == "wor" || w == "reg" || w == "logic" || w == "supply0" || w == "supply1") {
                l_.next();
                wires(w, std::move(src));
            } else if (w == "assign") {
                l_.next();
                assign(&m, std::move(src), &logic);
            } else if (w == "defparam") {
                l_.next();
                defparam(&m);
            } else if (w == "parameter" || w == "localparam" || w == "genvar" || w == "integer" || w == "real" || w == "time" || w == "event") {
                to_semicolon();
            } else if (behaviour_word(w)) {
                behaviour = true;
                if (!l_.past("endmodule")) break;
                closed = true;
                break;
            } else if (!instance(&m, me, std::move(src))) {
                behaviour = true;
            }
            params_.clear();
        }
        cut_ = cut_ || !closed;
        for (const std::string_view p : port_order_) {
            if (const auto x = said.find(p); x != said.end()) {
                const Lexer here = std::exchange(l_, x->second);
                NlPort np;
                np.name = std::string(p);
                bool plain = true;
                np.bits = operand(&plain);
                Lexer in = x->second;
                while (in.kind != Lexer::kEnd && in.kind != Lexer::kWord) in.next();
                if (const auto d = dirs_.find(in.text); d != dirs_.end()) np.dir = d->second;
                l_ = here;
                m.ports.push_back(std::move(np));
                continue;
            }
            const auto it = wires_.find(p);
            if (it == wires_.end()) continue;
            NlPort np;
            np.name = std::string(p);
            if (const auto d = dirs_.find(p); d != dirs_.end()) np.dir = d->second;
            const Wire& w = it->second;
            np.offset = std::min(w.left, w.right), np.upto = w.left < w.right;
            np.bits = w.bits;
            m.ports.push_back(std::move(np));
        }
        m.blackbox = behaviour || (m.cells.empty() && !joined_) || (logic && !instances_);
        joined_ = instances_ = false;
        if (m.blackbox) {
            m.cells.clear();
        } else {
            for (NlPort& p : m.ports)
                for (i64& b : p.bits) b = root(b);
            for (NlCell& c : m.cells)
                for (NlConn& k : c.conns)
                    for (i64& b : k.bits) b = root(b);
            for (const std::string_view name : order_) {
                Wire& w = wires_.at(name);
                NlNet n;
                n.name = std::string(name), n.src = std::move(w.src);
                n.bits = std::move(w.bits);
                for (i64& b : n.bits) b = root(b);
                m.nets.push_back(std::move(n));
            }
        }
        if (m.blackbox) std::erase_if(later_, [&](const Later& x) { return x.module == me; });
        out_->modules.push_back(std::move(m));
        return true;
    }

    static bool behaviour_word(std::string_view w) {
        for (const std::string_view k : {"always", "always_ff", "always_comb", "always_latch", "initial", "specify", "function", "task", "generate", "if", "for", "case", "buf", "not", "and", "or", "xor",
                                         "nand", "nor", "xnor", "bufif0", "bufif1", "notif0", "notif1", "nmos", "pmos", "cmos", "tran", "tranif0", "tranif1", "pullup", "pulldown"})
            if (w == k) return true;
        return false;
    }

    // "// @5:12" before a cell, 5 a file of the table.
    std::string place_before(std::string_view c) const {
        const size_t at = c.find('@');
        if (at == std::string_view::npos || !c.starts_with("//")) return {};
        const std::string_view r = c.substr(at + 1);
        const size_t colon = r.find(':');
        if (colon == std::string_view::npos || colon == 0 || colon + 1 >= r.size() || !std::isdigit(static_cast<unsigned char>(r[0])) || !std::isdigit(static_cast<unsigned char>(r[colon + 1]))) return {};
        const int file = std::atoi(std::string(r.substr(0, colon)).c_str()), line = std::atoi(std::string(r.substr(colon + 1)).c_str());
        for (const auto& [n, path] : l_.files)
            if (n == file) {
                std::string out = std::string(path) + ":" + std::to_string(line);
                std::ranges::replace(out, '\\', '/');
                return out;
            }
        return {};
    }

    void wires(std::string_view what, std::string src) {
        std::optional<std::pair<i64, i64>> r;
        std::vector<std::string_view> made;
        while (l_.kind != Lexer::kEnd && !l_.is(";")) {
            if (l_.is("[")) {
                r = range();
            } else if (l_.is("=")) {  // (wire x = y)
                l_.next();
                bool plain = true;
                const std::vector<i64> from = expression(&plain);
                if (!made.empty() && plain) join(wire(made.back()).bits, from);
            } else if (l_.kind == Lexer::kWord && !(!l_.escaped && (l_.text == "signed" || l_.text == "wire"))) {
                Wire& w = wire(l_.text, r);
                if (w.src.empty()) w.src = src;
                if (what.starts_with("supply"))
                    for (const i64 b : w.bits) parent_[static_cast<size_t>(root(b))] = what == "supply1" ? kBit1 : kBit0;
                made.push_back(l_.text);
                l_.next();
            } else {
                l_.next();
            }
        }
        l_.next();
        if (const std::string at = place_after(l_.after); !at.empty())
            for (const std::string_view n : made)
                if (Wire& w = wire(n); w.src.empty()) w.src = at;
    }

    void join(const std::vector<i64>& to, const std::vector<i64>& from) {
        for (size_t i = 0; i < std::min(to.size(), from.size()); ++i) {
            const i64 a = root(to[i]), b = root(from[i]);
            if (a == b) continue;
            if (a >= 0) parent_[static_cast<size_t>(a)] = b;
            else if (b >= 0) parent_[static_cast<size_t>(b)] = a;
        }
        joined_ = true;
    }

    void assign(NlModule* m, std::string src, bool* logic) {
        while (l_.kind != Lexer::kEnd && !l_.is(";")) {
            if (l_.is("#")) {  // (a delay)
                l_.next();
                bool any = true;
                (void)operand(&any);
            }
            bool plain = true;
            const std::vector<i64> to = operand(&plain);
            if (l_.is("=")) l_.next();
            const bool inverted = l_.is("~") || l_.is("!");
            if (inverted) l_.next();
            const std::vector<i64> from = expression(&plain);
            if (plain && !inverted) {
                join(to, from);
            } else {  // (logic written out: a cell of its own)
                *logic = *logic || !plain;
                NlCell c;
                c.name = "$assign$" + std::to_string(m->cells.size());
                c.hidden = true;
                c.type = plain ? "$not" : "$logic";
                c.src = src;
                c.conns = {{"A", NlDir::kIn, from}, {"Y", NlDir::kOut, to}};
                m->cells.push_back(std::move(c));
            }
            if (l_.is(",")) l_.next();
            else break;
        }
        to_semicolon();
    }

    std::string value() {  // a parameter's: up to the , ) or ; after it
        std::string v;
        for (int depth = 0; l_.kind != Lexer::kEnd; l_.next()) {
            if (depth == 0 && (l_.is(",") || l_.is(")") || l_.is(";"))) break;
            depth += l_.is("(") || l_.is("{") ? 1 : l_.is(")") || l_.is("}") ? -1 : 0;
            v += l_.text;
        }
        return v;
    }

    void defparam(NlModule* m) {
        while (l_.kind != Lexer::kEnd && !l_.is(";")) {
            const auto c = cell_at_.find(l_.text);
            l_.next();
            std::string key;
            while (l_.is(".")) {
                l_.next();
                key = std::string(l_.text);
                l_.next();
            }
            if (l_.is("=")) l_.next();
            std::string v = value();
            if (c != cell_at_.end() && !key.empty()) m->cells[c->second].params.emplace_back(std::move(key), std::move(v));
            if (l_.is(",")) l_.next();
        }
        l_.next();
    }

    // "LUT4 #(.INIT(16'h8000)) u1 (.A(x), .B(y));", one or more names after the type.
    bool instance(NlModule* m, u32 me, std::string src) {
        const std::string type(l_.text);
        l_.next();
        std::vector<std::pair<std::string, std::string>> params = std::exchange(params_, {});
        if (l_.is("#")) {
            l_.next();
            if (l_.is("(")) {
                l_.next();
                while (l_.kind != Lexer::kEnd && !l_.is(")")) {
                    if (l_.is(".")) {
                        l_.next();
                        std::string key(l_.text);
                        l_.next();
                        if (l_.is("(")) l_.next();
                        params.emplace_back(std::move(key), value());
                        if (l_.is(")")) l_.next();
                    } else {
                        const std::string v = value();
                        if (!v.empty()) params.emplace_back(std::string(), v);
                    }
                    if (l_.is(",")) l_.next();
                    else if (!l_.is(")") && !l_.is(".")) l_.next();
                }
            }
            l_.next();
        }
        const size_t first = m->cells.size();
        while (l_.kind == Lexer::kWord) {
            NlCell c;
            c.type = type, c.src = src, c.params = params;
            const std::string_view name = l_.text;
            c.name = std::string(name);
            l_.next();
            if (l_.is("[")) (void)range();
            if (!l_.is("(")) return to_semicolon(), false;
            l_.next();
            int place = 0;
            const u32 at = static_cast<u32>(m->cells.size());
            while (l_.kind != Lexer::kEnd && !l_.is(")") && !l_.is(";")) {
                NlConn k;
                bool plain = true, by_place = !l_.is(".");
                if (!by_place) {
                    l_.next();
                    k.port = std::string(l_.text);
                    l_.next();
                    if (l_.is("(")) {
                        l_.next();
                        k.bits = expression(&plain);
                        if (l_.is(")")) l_.next();
                    }
                } else {
                    k.bits = expression(&plain);
                }
                if (!k.bits.empty()) {
                    later_.push_back({me, at, static_cast<u32>(c.conns.size()), by_place ? place : -1});
                    c.conns.push_back(std::move(k));
                }
                ++place;
                if (l_.is(",")) l_.next();
                else if (!l_.is(")")) l_.next();
            }
            if (l_.is(")")) l_.next();
            cell_at_[name] = at;
            m->cells.push_back(std::move(c));
            instances_ = true;
            if (l_.is(",")) l_.next();
        }
        const bool whole = l_.is(";");
        if (!whole) return to_semicolon(), false;
        l_.next();
        if (src.empty())
            if (const std::string at = place_after(l_.after); !at.empty())
                for (size_t i = first; i < m->cells.size(); ++i) m->cells[i].src = at;
        return true;
    }

    void settle() {
        std::unordered_map<std::string_view, u32> by_name;
        for (u32 i = 0; i < out_->modules.size(); ++i) by_name.try_emplace(out_->modules[i].name, i);
        std::vector<std::unordered_map<std::string_view, u32>> ports(out_->modules.size());
        std::vector<VendorUnsure> unsure;
        for (const Later& x : later_) {
            NlCell& c = out_->modules[x.module].cells[x.cell];
            NlConn& k = c.conns[x.conn];
            const auto t = by_name.find(c.type);
            if (t == by_name.end()) {
                if (x.place >= 0) k.port = std::to_string(x.place + 1);
                unsure.push_back({x.module, x.cell, x.conn});
                continue;
            }
            const NlModule& def = out_->modules[t->second];
            auto& names = ports[t->second];
            if (names.empty())
                for (u32 i = 0; i < def.ports.size(); ++i) names[def.ports[i].name] = i;
            if (x.place >= 0 && static_cast<size_t>(x.place) < def.ports.size()) k.port = def.ports[static_cast<size_t>(x.place)].name;
            if (const auto p = names.find(k.port); p != names.end()) k.dir = def.ports[p->second].dir;
            else unsure.push_back({x.module, x.cell, x.conn});
        }
        vendor_finish(out_, unsure);
    }

    Lexer l_;
    Netlist* out_ = nullptr;
    bool cut_ = false, joined_ = false, instances_ = false;
    std::vector<Later> later_;
    // The module being read.
    std::unordered_map<std::string_view, Wire> wires_;
    std::vector<std::string_view> order_, port_order_;
    std::unordered_map<std::string_view, NlDir> dirs_;
    std::unordered_map<std::string_view, u32> cell_at_;
    std::vector<i64> parent_;  // (each bit's: the one it is assigned from)
    std::vector<std::pair<std::string, std::string>> params_;  // (the attributes before the next instance)
};

}  // namespace

bool vendor_read_verilog(std::string_view text, Netlist* out, std::string* why) { return Reader(text).read(out, why); }

}  // namespace blit

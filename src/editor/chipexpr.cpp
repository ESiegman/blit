#include "chipexpr.hpp"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cstdlib>

namespace blit {

namespace {

bool word_start(char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0 || c == '_'; }
bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; }

// How tightly a binary operator binds (0: it is none), C's order.
struct Binary {
    std::string_view text;
    char what;
    int binds;
};
constexpr Binary kBinaries[] = {
    {"||", 'o', 1}, {"&&", 'a', 2}, {"==", 'e', 6}, {"!=", 'n', 6}, {"<<", 'l', 8}, {">>", 'r', 8}, {"<=", 'L', 7}, {">=", 'G', 7},
    {"|", '|', 3},  {"^", '^', 4},  {"&", '&', 5},  {"<", '<', 7},  {">", '>', 7},  {"+", '+', 9},  {"-", '-', 9},  {"*", '*', 10}, {"/", '/', 10}, {"%", '%', 10},
};

void name_kept(std::vector<std::string>* names, const std::string& n) {
    if (std::ranges::find(*names, n) == names->end()) names->push_back(n);
}

}  // namespace

struct ChipExpr::Reader {
    ChipExpr& e;
    std::string_view s;
    size_t i = 0;
    int deep = 0;
    std::string why{};

    void space() {
        while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    }
    bool take(char c) {
        space();
        if (i >= s.size() || s[i] != c) return false;
        return ++i, true;
    }
    int fail(const std::string& w) {
        if (why.empty()) why = w;
        return -1;
    }
    int missing(char c) { return fail(std::string("'") + c + "' is missing"); }
    int add(Node n) {
        e.nodes_.push_back(std::move(n));
        return static_cast<int>(e.nodes_.size()) - 1;
    }

    int choose() {
        const int c = binary(1);
        if (c < 0 || !take('?')) return c;
        const int yes = whole();
        if (yes < 0) return -1;
        if (!take(':')) return missing(':');
        const int no = whole();
        return no < 0 ? -1 : add({kChoose, 0, 0, {}, {c, yes, no}});
    }
    int whole() {
        if (++deep > 64) return fail("it is nested too deep");
        const int n = choose();
        return --deep, n;
    }
    int binary(int least) {
        int left = unary();
        while (left >= 0) {
            space();
            const Binary* op = nullptr;
            for (const Binary& b : kBinaries)
                if (!op && s.substr(i).starts_with(b.text)) op = &b;
            if (!op || op->binds < least) break;
            i += op->text.size();
            const int right = binary(op->binds + 1);
            if (right < 0) return -1;
            left = add({kBinary, op->what, 0, {}, {left, right}});
        }
        return left;
    }
    int unary() {
        if (++deep > 64) return fail("it is nested too deep");
        space();
        int n;
        if (i < s.size() && (s[i] == '!' || s[i] == '~' || s[i] == '-')) {
            const char what = s[i++];
            n = unary();
            if (n >= 0) n = add({kUnary, what, 0, {}, {n}});
        } else {
            n = bits(primary());
        }
        return --deep, n;
    }
    // (x[7:4], x[3], as often as they come.)
    int bits(int n) {
        while (n >= 0 && take('[')) {
            const int hi = whole();
            int lo = hi;
            if (hi >= 0 && take(':')) lo = whole();
            if (hi < 0 || lo < 0) return -1;
            if (!take(']')) return missing(']');
            n = add({kBits, 0, 0, {}, {n, hi, lo}});
        }
        return n;
    }
    std::string word() {
        const size_t from = i;
        while (i < s.size() && word_char(s[i])) ++i;
        return std::string(s.substr(from, i - from));
    }
    int primary() {
        space();
        if (i >= s.size()) return fail("a value is missing at its end");
        const char c = s[i];
        if (std::isdigit(static_cast<unsigned char>(c))) {
            const std::string t = word();
            char* end = nullptr;
            const u64 v = std::strtoull(t.c_str(), &end, t.starts_with("0b") ? 10 : 0);
            if (t.starts_with("0b") && t.size() > 2) {
                u64 b = 0;
                for (const char d : t.substr(2)) {
                    if (d != '0' && d != '1') return fail("\"" + t + "\" is no number");
                    b = b << 1 | static_cast<u64>(d - '0');
                }
                return add({kNumber, 0, b, {}, {}});
            }
            return *end ? fail("\"" + t + "\" is no number") : add({kNumber, 0, v, {}, {}});
        }
        if (take('(')) {
            const int n = whole();
            return n < 0 ? -1 : take(')') ? n : missing(')');
        }
        if (take('@')) {
            const int n = primary();
            return n < 0 ? -1 : add({kWord, 0, 0, {}, {n}});
        }
        if (take('$')) {
            if (i >= s.size() || !word_start(s[i])) return fail("'$' needs a register's name");
            Node n{kCore, 0, 0, word(), {}};
            if (i < s.size() && s[i] == '{') {
                ++i;
                const int k = whole();
                if (k < 0) return -1;
                if (!take('}')) return missing('}');
                n.on.push_back(k);
            }
            return add(std::move(n));
        }
        if (!word_start(c)) return fail(std::string("'") + c + "' is not expected there");
        const std::string name = word();
        if (!take('(')) {
            name_kept(&e.names_, name);
            return add({kName, 0, 0, name, {}});
        }
        Node n;
        n.op = name == "has" ? kHas : name == "known" ? kHasRegister : name == "pick" ? kPick : name == "ones" ? kOnes : kNumber;
        if (n.op == kNumber) return fail("there is no \"" + name + "()\"");
        do {
            const int a = whole();
            if (a < 0) return -1;
            n.on.push_back(a);
        } while (take(','));
        if (!take(')')) return missing(')');
        if (n.op == kPick ? n.on.size() < 2 : n.on.size() != 1) return fail("\"" + name + "()\" is given " + std::to_string(n.on.size()) + " values");
        return add(std::move(n));
    }
};

bool ChipExpr::parse(std::string_view text, std::string* why) {
    nodes_.clear(), names_.clear();
    Reader r{*this, text};
    root_ = r.whole();
    r.space();
    if (root_ >= 0 && r.i < text.size()) root_ = r.fail("\"" + std::string(text.substr(r.i, 12)) + "\" is not expected there");
    if (root_ >= 0) return true;
    nodes_.clear();
    *why = "\"" + std::string(text) + "\": " + r.why;
    return false;
}

ChipValue ChipExpr::eval(ChipScope& scope) const { return root_ < 0 || nodes_.empty() ? ChipValue{0, ChipValue::kFailed} : eval(scope, root_); }

ChipValue ChipExpr::eval(ChipScope& scope, int at) const {
    const Node& n = nodes_[static_cast<size_t>(at)];
    const auto yes = [](u64 v) { return ChipValue{v, ChipValue::kKnown}; };
    // (Of two that are not both known: still wanted if either is.)
    const auto lacks = [](const ChipValue& a, const ChipValue& b) {
        return ChipValue{0, a.state == ChipValue::kWanted || b.state == ChipValue::kWanted ? ChipValue::kWanted : a.known() && b.known() ? ChipValue::kKnown : ChipValue::kFailed};
    };
    switch (n.op) {
        case kNumber: return yes(n.v);
        case kName: return scope.name(n.text);
        case kWord: {
            const ChipValue a = eval(scope, n.on[0]);
            return a.known() ? scope.word(a.v) : a;
        }
        case kCore: {
            if (n.on.empty()) return scope.core(n.text);
            const ChipValue k = eval(scope, n.on[0]);
            return k.known() ? scope.core(n.text + std::to_string(k.v)) : k;
        }
        case kUnary: {
            ChipValue a = eval(scope, n.on[0]);
            if (a.known()) a.v = n.what == '!' ? !a.v : n.what == '~' ? ~a.v : u64{0} - a.v;
            return a;
        }
        case kBinary: {
            const ChipValue a = eval(scope, n.on[0]);
            // (The left alone settles it, or is needed first.)
            if (n.what == 'a' || n.what == 'o') {
                if (!a.known()) return a;
                if ((a.v != 0) == (n.what == 'o')) return yes(n.what == 'o');
                const ChipValue b = eval(scope, n.on[1]);
                return b.known() ? yes(b.v != 0) : b;
            }
            const ChipValue b = eval(scope, n.on[1]);
            if (!a.known() || !b.known()) return lacks(a, b);
            switch (n.what) {
                case 'l': return yes(b.v < 64 ? a.v << b.v : 0);
                case 'r': return yes(b.v < 64 ? a.v >> b.v : 0);
                case 'e': return yes(a.v == b.v);
                case 'n': return yes(a.v != b.v);
                case 'L': return yes(a.v <= b.v);
                case 'G': return yes(a.v >= b.v);
                case '<': return yes(a.v < b.v);
                case '>': return yes(a.v > b.v);
                case '|': return yes(a.v | b.v);
                case '^': return yes(a.v ^ b.v);
                case '&': return yes(a.v & b.v);
                case '+': return yes(a.v + b.v);
                case '-': return yes(a.v - b.v);
                case '*': return yes(a.v * b.v);
                case '/': return b.v ? yes(a.v / b.v) : ChipValue{0, ChipValue::kFailed};
                default: return b.v ? yes(a.v % b.v) : ChipValue{0, ChipValue::kFailed};
            }
        }
        case kChoose: {
            const ChipValue c = eval(scope, n.on[0]);
            return c.known() ? eval(scope, n.on[c.v ? 1 : 2]) : c;
        }
        case kBits: {
            const ChipValue x = eval(scope, n.on[0]), hi = eval(scope, n.on[1]), lo = n.on[2] == n.on[1] ? hi : eval(scope, n.on[2]);
            if (!x.known() || !hi.known() || !lo.known()) return lacks(x, lacks(hi, lo));
            if (hi.v > 63 || lo.v > hi.v) return {0, ChipValue::kFailed};
            const u64 width = hi.v - lo.v + 1;
            return yes(x.v >> lo.v & (width >= 64 ? ~u64{0} : (u64{1} << width) - 1));
        }
        case kHas: {
            const ChipValue a = eval(scope, n.on[0]);
            return a.state == ChipValue::kWanted ? a : yes(a.known());
        }
        case kHasRegister: {
            const ChipValue a = eval(scope, n.on[0]);
            return a.known() ? yes(scope.has_register(a.v)) : a;
        }
        case kPick: {
            const ChipValue a = eval(scope, n.on[0]);
            if (!a.known()) return a;
            return a.v + 1 < n.on.size() ? eval(scope, n.on[a.v + 1]) : ChipValue{0, ChipValue::kFailed};
        }
        case kOnes: {
            ChipValue a = eval(scope, n.on[0]);
            if (a.known()) a.v = static_cast<u64>(std::popcount(a.v));
            return a;
        }
    }
    return {0, ChipValue::kFailed};
}

bool ChipWords::parse(std::string_view text, std::string* why) {
    parts_.clear(), names_.clear();
    while (!text.empty()) {
        const size_t open = std::min(text.find('{'), text.size());
        Part p;
        p.text = std::string(text.substr(0, open));
        text.remove_prefix(open);
        if (!text.empty()) {
            // (To its own }: a core register's index has braces too.)
            size_t end = 0;
            for (int deep = 0; end < text.size(); ++end) {
                deep += text[end] == '{' ? 1 : text[end] == '}' ? -1 : 0;
                if (!deep) break;
            }
            if (end >= text.size()) return *why = "\"" + std::string(text) + "\": '}' is missing", false;
            if (!p.value.parse(text.substr(1, end - 1), why)) return false;
            for (const std::string& n : p.value.names()) name_kept(&names_, n);
            text.remove_prefix(end + 1);
        }
        parts_.push_back(std::move(p));
    }
    return true;
}

std::string ChipWords::say(ChipScope& scope) const {
    std::string out;
    for (const Part& p : parts_) {
        out += p.text;
        if (p.value.empty()) continue;
        const ChipValue v = p.value.eval(scope);
        out += v.known() ? std::to_string(v.v) : "?";
    }
    return out;
}

}  // namespace blit

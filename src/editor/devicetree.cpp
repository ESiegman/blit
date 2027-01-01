#include "devicetree.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <set>
#include <utility>

#include "strutil.hpp"

namespace blit {

namespace {

bool name_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || std::string_view(",._+*#?@-").contains(c); }
bool label_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// What a value in < > is worked out with: C's operators on unsigned 64-bit
// numbers, as dtc has them.
class DtMath {
public:
    DtMath(std::string_view s, size_t at) : s_(s), i_(at) {}
    // The ( ) that starts here.
    bool parens(u64* out) {
        ++i_;
        *out = choose();
        space();
        if (at() != ')') return false;
        ++i_;
        return ok_;
    }
    bool literal(u64* out) {
        *out = one();
        return ok_;
    }
    size_t end() const { return i_; }

private:
    char at(size_t n = 0) const { return i_ + n < s_.size() ? s_[i_ + n] : '\0'; }
    void space() {
        while (i_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[i_]))) ++i_;
    }
    u64 choose() {
        const u64 c = binary(0);
        space();
        if (at() != '?') return c;
        ++i_;
        const u64 a = choose();
        space();
        if (at() != ':') return ok_ = false, 0;
        ++i_;
        const u64 b = choose();
        return c ? a : b;
    }
    struct Op {
        std::string_view text;
        int level;
    };
    std::optional<Op> op() const {
        static constexpr Op kOps[] = {{"||", 0}, {"&&", 1}, {"<<", 7}, {">>", 7}, {"<=", 6}, {">=", 6}, {"==", 5}, {"!=", 5}, {"|", 2}, {"^", 3}, {"&", 4}, {"<", 6}, {">", 6}, {"+", 8}, {"-", 8}, {"*", 9}, {"/", 9}, {"%", 9}};
        for (const Op& o : kOps)
            if (s_.substr(i_).starts_with(o.text)) return o;
        return std::nullopt;
    }
    u64 binary(int level) {
        u64 a = unary();
        while (ok_) {
            space();
            const std::optional<Op> o = op();
            if (!o || o->level < level) break;
            i_ += o->text.size();
            const u64 b = binary(o->level + 1);
            const std::string_view t = o->text;
            if ((t == "/" || t == "%") && !b) return ok_ = false, 0;
            a = t == "||" ? (a || b) : t == "&&" ? (a && b) : t == "<<" ? (b > 63 ? 0 : a << b) : t == ">>" ? (b > 63 ? 0 : a >> b) : t == "<=" ? a <= b : t == ">=" ? a >= b : t == "==" ? a == b : t == "!=" ? a != b
                : t == "|" ? a | b : t == "^" ? a ^ b : t == "&" ? a & b : t == "<" ? a < b : t == ">" ? a > b : t == "+" ? a + b : t == "-" ? a - b : t == "*" ? a * b : t == "/" ? a / b : a % b;
        }
        return a;
    }
    u64 unary() {
        space();
        if (++deep_ > 200) return ok_ = false, 0;
        u64 v = 0;
        const char c = at();
        if (c == '-' || c == '~' || c == '!' || c == '+') {
            ++i_;
            const u64 x = unary();
            v = c == '-' ? ~x + 1 : c == '~' ? ~x : c == '!' ? !x : x;
        } else if (c == '(') {
            u64 x = 0;
            if (!parens(&x)) ok_ = false;
            v = x;
        } else {
            v = one();
        }
        --deep_;
        return v;
    }
    u64 one() {
        if (at() == '\'') {
            ++i_;
            char c = at();
            if (c == '\\') {
                ++i_;
                const char e = at();
                c = e == 'n' ? '\n' : e == 't' ? '\t' : e == 'r' ? '\r' : e == '0' ? '\0' : e;
            }
            ++i_;
            if (at() != '\'') return ok_ = false, 0;
            ++i_;
            return static_cast<unsigned char>(c);
        }
        if (!std::isdigit(static_cast<unsigned char>(at()))) return ok_ = false, 0;
        const std::string digits(s_.substr(i_, 40));
        char* end = nullptr;
        const u64 v = std::strtoull(digits.c_str(), &end, 0);
        i_ += static_cast<size_t>(end - digits.c_str());
        while (at() == 'u' || at() == 'U' || at() == 'l' || at() == 'L') ++i_;
        return v;
    }
    std::string_view s_;
    size_t i_;
    int deep_ = 0;
    bool ok_ = true;
};

class DtReader {
public:
    DtReader(DtTree* t, const DtRead& how) : t_(*t), how_(how) {
        t_.nodes.emplace_back();
        file_ = file_of(how.name);
    }

    void read(std::string_view text) {
        s_ = text;
        if (t_.layers.empty()) t_.layers.push_back(t_.files[static_cast<size_t>(file_)]);
        top();
    }

    void finish() {
        fragments();
        drop_unused();
        refs_checked();
    }

private:
    // ---- the text

    char at(size_t n = 0) const { return i_ + n < s_.size() ? s_[i_ + n] : '\0'; }
    bool more() const { return i_ < s_.size(); }
    int file_of(const std::string& name) {
        const auto it = std::ranges::find(t_.files, name);
        if (it != t_.files.end()) return static_cast<int>(it - t_.files.begin());
        t_.files.push_back(name);
        return static_cast<int>(t_.files.size()) - 1;
    }
    DtPlace here() { return {file_, line_, ++order_, layer_}; }
    void say(std::string message, DtPlace at) {
        if (t_.problems.size() < 200) t_.problems.push_back({std::move(message), at});
    }

    // The preprocessor's own names, and the empty file its command compiles, are no source.
    static bool no_source(std::string_view name) { return name.starts_with('<') || name == "/dev/null" || name.ends_with("/empty_file.c"); }

    // `# 12 "file" 1`: where what follows is from. 1: a file gone into, 2: come back from one.
    bool marker() {
        size_t i = i_ + 1;
        if (s_.substr(i_).starts_with("#line")) i = i_ + 5;
        while (i < s_.size() && (s_[i] == ' ' || s_[i] == '\t')) ++i;
        if (i >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[i]))) return false;
        u32 n = 0;
        while (i < s_.size() && std::isdigit(static_cast<unsigned char>(s_[i]))) n = n * 10 + static_cast<u32>(s_[i++] - '0');
        size_t end = s_.find('\n', i);
        if (end == std::string_view::npos) end = s_.size();
        const std::string_view rest = s_.substr(i, end - i);
        const size_t open = rest.find('"'), close = rest.rfind('"');
        if (open != std::string_view::npos && close > open) {
            const std::string name(rest.substr(open + 1, close - open - 1));
            const std::string_view flags = rest.substr(close + 1);
            if (flags.contains('2') && inside_.size() > 1) inside_.pop_back();
            if (flags.contains('1')) inside_.push_back(name);
            else if (inside_.empty()) inside_.push_back(name);
            else inside_.back() = name;
            if (!no_source(name)) {
                file_ = file_of(name);
                const auto first = std::ranges::find_if(inside_, [](const std::string& x) { return !no_source(x); });
                if (!marked_) t_.layers.clear(), marked_ = true;
                const auto layer = std::ranges::find(t_.layers, *first);
                layer_ = static_cast<int>(layer - t_.layers.begin());
                if (layer == t_.layers.end()) t_.layers.push_back(*first);
                if (how_.board_only && layer_ > 0) {
                    s_ = s_.substr(0, i_);
                    return false;
                }
            }
        }
        i_ = std::min(end + 1, s_.size());
        line_ = n;
        return true;
    }
    void step() {
        if (at() == '\n') {
            ++line_, ++i_;
            while (at() == '#' && marker()) {}
            return;
        }
        ++i_;
    }
    void step(size_t n) {
        while (n--) step();
    }
    void space() {
        if (i_ == 0 && at() == '#')
            while (at() == '#' && marker()) {}
        while (more()) {
            if (at() == '/' && at(1) == '*') {
                const size_t e = s_.find("*/", i_ + 2);
                const size_t stop = e == std::string_view::npos ? s_.size() : e + 2;
                while (i_ < stop) step();
            } else if (at() == '/' && at(1) == '/') {
                while (more() && at() != '\n') step();
            } else if (std::isspace(static_cast<unsigned char>(at()))) {
                step();
            } else {
                return;
            }
        }
    }
    bool take(std::string_view word) {
        if (!s_.substr(i_).starts_with(word)) return false;
        i_ += word.size();
        return true;
    }
    std::string name() {
        const size_t from = i_;
        while (name_char(at())) ++i_;
        return std::string(s_.substr(from, i_ - from));
    }
    std::string ref() {  // (after the &)
        if (at() == '{') {
            const size_t e = s_.find('}', i_);
            if (e == std::string_view::npos) return {};
            std::string p(str_trim(s_.substr(i_ + 1, e - i_ - 1)));
            i_ = e + 1;
            return p;
        }
        const size_t from = i_;
        while (label_char(at())) ++i_;
        return std::string(s_.substr(from, i_ - from));
    }
    std::string quoted() {  // (at the ")
        std::string out;
        ++i_;
        while (more() && at() != '"') {
            if (at() == '\\' && i_ + 1 < s_.size()) {
                const char e = at(1);
                out += e == 'n' ? '\n' : e == 't' ? '\t' : e == 'r' ? '\r' : e == '0' ? '\0' : e;
                step(2);
                continue;
            }
            out += at();
            step();
        }
        if (more()) ++i_;
        return out;
    }
    // On to what follows the next ; (or before the } that ends the node).
    void skip() {
        int deep = 0;
        while (more()) {
            space();
            const char c = at();
            if (c == '"') {
                (void)quoted();
                continue;
            }
            if (c == '{') ++deep;
            if (c == '}' && deep-- == 0) return;
            step();
            if (c == ';' && deep <= 0) return;
        }
    }
    bool semicolon(const char* after) {
        const DtPlace p = here();
        space();
        if (at() == ';') return ++i_, true;
        say(std::string("; missing after ") + after, p);
        return false;
    }

    // ---- nodes

    DtNode& node(int n) { return t_.nodes[static_cast<size_t>(n)]; }
    int child(int parent, const std::string& name) {
        for (const int c : node(parent).children)
            if (node(c).name == name) return c;
        // (A node may be named without its address, where only one has that name: dtc does so in a path.)
        return -1;
    }
    int opened(int parent, const std::string& name, DtPlace p) {
        if (const int c = child(parent, name); c >= 0) {
            DtNode& n = node(c);
            if (n.gone) n.gone = false, n.props.clear(), n.children.clear(), n.also.clear(), n.at = p;
            else n.also.push_back(p);
            return c;
        }
        const int c = static_cast<int>(t_.nodes.size());
        DtNode n;
        n.name = name, n.parent = parent, n.at = p;
        t_.nodes.push_back(std::move(n));
        node(parent).children.push_back(c);
        return c;
    }
    void labelled(int n, const std::string& label) {
        if (label.empty()) return;
        if (std::ranges::find(node(n).labels, label) == node(n).labels.end()) node(n).labels.push_back(label);
        t_.labels[label] = n;
    }
    void deleted(int n, DtPlace p) {
        if (n <= 0) return;
        DtNode& x = node(n);
        x.gone = true, x.at = p;
        std::erase_if(t_.labels, [&](const auto& l) { return l.second == n; });
        for (const int c : x.children)
            if (!node(c).gone) deleted(c, p);
    }
    void set(int n, DtProp p) {
        for (DtProp& was : node(n).props) {
            if (was.name != p.name) continue;
            p.before = std::move(was.before);
            p.before.insert(p.before.begin(), {std::move(was.values), was.at, was.gone});
            was = std::move(p);
            return;
        }
        if (!p.gone) node(n).props.push_back(std::move(p));
    }

    // What /include/ names, read in its place.
    void include() {
        const DtPlace p = here();
        space();
        const std::string name = at() == '"' ? quoted() : std::string();
        const std::string& from = t_.files[static_cast<size_t>(file_)];
        const std::string path = name.starts_with('/') || !from.contains('/') ? name : std::string(path_dir(from)) + "/" + name;
        std::string text;
        if (name.empty() || !how_.read || depth_ >= 32 || !how_.read(path, &text)) return say("/include/ \"" + name + "\" could not be read", p);
        const std::string_view s = s_;
        const size_t i = i_;
        const u32 line = line_;
        const int file = file_;
        ++depth_;
        s_ = text, i_ = 0, line_ = 1, file_ = file_of(path);
        nest_ ? body(nest_node_) : top();
        --depth_;
        s_ = s, i_ = i, line_ = line, file_ = file;
    }

    void top() {
        nest_ = false;
        while (true) {
            space();
            if (!more()) return;
            if (at() == ';' || at() == '}') {
                step();
                continue;
            }
            const DtPlace p = here();
            if (take("/dts-v1/") || take("/plugin/")) {
                (void)semicolon("it");
            } else if (take("/memreserve/")) {
                skip();
            } else if (take("/include/")) {
                include();
                nest_ = false;
            } else if (take("/delete-node/")) {
                delete_node(0, p);
            } else if (take("/omit-if-no-ref/")) {
                space();
                if (at() == '&') {
                    ++i_;
                    if (const int n = t_.find(ref()); n >= 0) node(n).if_used = true;
                    (void)semicolon("/omit-if-no-ref/");
                } else {
                    omit_ = true;
                }
            } else if (at() == '/' && (at(1) == ' ' || at(1) == '{' || std::isspace(static_cast<unsigned char>(at(1))))) {
                ++i_;
                braces(0, p);
            } else if (at() == '&' || label_char(at())) {
                std::vector<std::string> labels;
                while (label_char(at())) {
                    std::string l = ref();
                    space();
                    if (at() != ':') break;
                    ++i_;
                    labels.push_back(std::move(l));
                    space();
                }
                if (at() == '/') {  // (a label of the root's)
                    ++i_;
                    braces(0, p);
                    continue;
                }
                if (at() != '&') {
                    say("a node, or a reference to one, was expected here", p);
                    skip();
                    continue;
                }
                ++i_;
                const std::string r = ref();
                int n = t_.find(r);
                if (n < 0) {
                    // (Kept to be looked at, under what it asked for.)
                    say("no node " + (r.starts_with('/') ? r : "has the label " + r) + " to change here", p);
                    n = opened(0, "&" + r, p);
                    missing_.insert(n);
                } else {
                    node(n).also.push_back(p);
                }
                for (const std::string& l : labels) labelled(n, l);
                if (std::exchange(omit_, false)) node(n).if_used = true;
                braces(n, p);
            } else {
                say("this is not part of a devicetree", p);
                step();
                skip();
            }
        }
    }

    void braces(int n, DtPlace p) {
        space();
        if (at() != '{') {
            say("{ was expected here", p);
            return skip();
        }
        ++i_;
        const bool nest = std::exchange(nest_, true);
        const int was = std::exchange(nest_node_, n);
        if (++deep_ < 128) body(n);
        else i_ = s_.size();
        --deep_;
        nest_ = nest, nest_node_ = was;
        (void)semicolon("this node's }");
    }

    void delete_node(int in, DtPlace p) {
        space();
        int n = -1;
        std::string what;
        const bool by_ref = at() == '&';
        if (by_ref) {
            ++i_;
            what = ref();
            n = t_.find(what);
        } else {
            what = name();
            n = child(in, what);
        }
        // (One not there, asked for by its name, dtc takes as done.)
        if (n >= 0 && !node(n).gone) deleted(n, p);
        else if (by_ref) say("no node has the label " + what + " to delete it here", p);
        (void)semicolon("/delete-node/");
    }

    // A node's inside, up to its } (or the end of a file it includes).
    void body(int n) {
        while (true) {
            space();
            if (!more()) {
                if (!depth_) say("a } is missing at the end", here());
                return;
            }
            if (at() == '}') {
                ++i_;
                return;
            }
            if (at() == ';') {
                ++i_;
                continue;
            }
            const DtPlace p = here();
            if (take("/include/")) {
                include();
                nest_ = true, nest_node_ = n;
                continue;
            }
            if (take("/delete-node/")) {
                delete_node(n, p);
                continue;
            }
            if (take("/delete-property/")) {
                space();
                DtProp gone;
                gone.name = name(), gone.at = p, gone.gone = true;
                if (node(n).prop(gone.name)) set(n, std::move(gone));
                (void)semicolon("/delete-property/");
                continue;
            }
            const bool omit = take("/omit-if-no-ref/");
            if (omit) space();
            std::vector<std::string> labels;
            std::string word;
            while (true) {
                word = name();
                space();
                if (at() != ':' || word.empty()) break;
                ++i_;
                labels.push_back(std::move(word));
                space();
            }
            if (word.empty()) {
                say("a property or a node was expected here", p);
                step();
                skip();
                continue;
            }
            if (at() == '{') {
                const int c = opened(n, word, p);
                for (const std::string& l : labels) labelled(c, l);
                if (omit) node(c).if_used = true;
                braces(c, p);
                continue;
            }
            DtProp made;
            made.name = std::move(word), made.at = p;
            if (at() == '=') {
                ++i_;
                if (!values(&made.values)) {
                    say("the value of " + made.name + " cannot be read", {file_, line_, ++order_, layer_});
                    set(n, std::move(made));
                    skip();
                    continue;
                }
            }
            const std::string what = made.name;
            set(n, std::move(made));
            space();
            if (at() != ';') {
                say("; missing after " + what, p);
                continue;
            }
            ++i_;
        }
    }

    bool values(std::vector<DtValue>* out) {
        while (true) {
            space();
            DtValue v;
            v.line = line_;
            // (A label on a value.)
            while (label_char(at())) {
                const size_t from = i_;
                (void)ref();
                space();
                if (at() != ':') return i_ = from, false;
                ++i_;
                space();
            }
            if (take("/bits/")) {
                space();
                u64 bits = 0;
                DtMath m(s_, i_);
                if (!m.literal(&bits)) return false;
                i_ = m.end();
                v.bits = static_cast<int>(bits);
                space();
            }
            if (at() == '"') {
                v.kind = DtValue::kString, v.text = quoted();
            } else if (at() == '<') {
                ++i_;
                if (!cells(&v)) return false;
            } else if (at() == '[') {
                v.kind = DtValue::kBytes;
                ++i_;
                while (more() && at() != ']') {
                    space();
                    if (std::isxdigit(static_cast<unsigned char>(at()))) v.text += static_cast<char>(std::tolower(static_cast<unsigned char>(at()))), ++i_;
                    else if (at() != ']') return false;
                }
                ++i_;
            } else if (at() == '&') {
                ++i_;
                v.kind = DtValue::kPath, v.text = ref();
            } else if (take("/incbin/")) {
                space();
                const size_t e = s_.find(')', i_);
                if (at() != '(' || e == std::string_view::npos) return false;
                v.kind = DtValue::kString, v.text = "/incbin/" + std::string(s_.substr(i_, e + 1 - i_));
                i_ = e + 1;
            } else {
                return false;
            }
            out->push_back(std::move(v));
            space();
            while (label_char(at())) {  // (a label after it)
                (void)ref();
                space();
                if (at() == ':') ++i_;
                space();
            }
            if (at() != ',') return true;
            ++i_;
        }
    }
    bool cells(DtValue* v) {
        while (true) {
            space();
            if (at() == '>') return ++i_, true;
            if (!more()) return false;
            DtCell c;
            c.line = line_;
            if (at() == '&') {
                ++i_;
                c.ref = ref();
                if (c.ref.empty()) return false;
            } else if (at() == '(') {
                // (Its line markers, where it goes over lines, are not part of it.)
                int deep = 0;
                size_t e = i_;
                for (; e < s_.size(); ++e) {
                    if (s_[e] == '\'' && e + 2 < s_.size()) {
                        e += s_[e + 1] == '\\' ? 3 : 2;
                        continue;
                    }
                    deep += s_[e] == '(' ? 1 : s_[e] == ')' ? -1 : 0;
                    if (!deep) break;
                }
                if (e >= s_.size()) return false;
                std::string sum;
                for (std::string_view l : str_split(s_.substr(i_, e + 1 - i_), '\n'))
                    if (!l.starts_with('#')) sum += std::string(l) + " ";
                DtMath m(sum, 0);
                if (!m.parens(&c.v)) return false;
                c.hex = sum.contains("0x") || sum.contains("0X") || sum.contains("<<") || sum.contains('|');  // (bits put together, not a count)
                while (i_ <= e) step();
            } else if (std::isdigit(static_cast<unsigned char>(at())) || at() == '\'') {
                DtMath m(s_, i_);
                if (!m.literal(&c.v)) return false;
                c.hex = at() == '0' && (at(1) == 'x' || at(1) == 'X');
                i_ = m.end();
            } else if (label_char(at())) {  // (a label in the middle of it, or a name nothing defines)
                const std::string word = ref();
                if (at() != ':') return say(word + " is defined nowhere", here()), false;
                ++i_;
                continue;
            } else {
                return false;
            }
            if (v->bits < 64 && v->bits > 0) c.v &= (u64{1} << v->bits) - 1;
            v->cells.push_back(std::move(c));
        }
    }

    // ---- at the end

    void merge(int to, int from) {
        const std::vector<DtProp> props = node(from).props;
        for (const DtProp& p : props) set(to, p);
        for (const std::string& l : std::vector<std::string>(node(from).labels)) labelled(to, l);
        for (const int c : std::vector<int>(node(from).children)) {
            if (node(c).gone) continue;
            merge(opened(to, node(c).name, node(c).at), c);
        }
    }
    // An overlay's fragments (`fragment@0 { target = <&uart0>; __overlay__ { ... }; }`) laid where they say.
    void fragments() {
        for (const int f : std::vector<int>(node(0).children)) {
            const int over = node(f).gone ? -1 : child(f, "__overlay__");
            if (over < 0) continue;
            int to = -1;
            std::string what;
            if (const DtProp* p = node(f).prop("target"); p && !p->cells().empty()) {
                const DtCell c = p->cells().front();
                to = t_.target(c), what = c.ref;
            } else if (const DtProp* by_path = node(f).prop("target-path")) {
                what = by_path->string();
                if (what.empty() && !by_path->values.empty()) what = by_path->values.front().text;
                to = t_.find(what);
            }
            if (to < 0) {
                say(what.empty() ? "this fragment says no target" : "no node " + (what.starts_with('/') ? what : "has the label " + what) + " to change here", node(f).at);
                continue;
            }
            node(to).also.push_back(node(over).at);
            merge(to, over);
            // (It is not in the tree itself; its nodes' labels are now those of where it went.)
            std::erase(node(0).children, f);
        }
    }
    void drop_unused() {
        for (bool again = true; again;) {
            again = false;
            std::set<int> used;
            for (const DtNode& n : t_.nodes) {
                if (n.gone) continue;
                for (const DtProp& p : n.props) {
                    if (p.gone) continue;
                    for (const DtValue& v : p.values) {
                        if (v.kind == DtValue::kPath) used.insert(t_.find(v.text));
                        for (const DtCell& c : v.cells)
                            if (!c.ref.empty()) used.insert(t_.find(c.ref));
                    }
                }
            }
            for (size_t i = 1; i < t_.nodes.size(); ++i) {
                DtNode& n = t_.nodes[i];
                if (!n.if_used || n.gone || used.contains(static_cast<int>(i))) continue;
                deleted(static_cast<int>(i), n.at);
                n.left_out = true;
                std::erase(node(n.parent).children, static_cast<int>(i));
                again = true;
            }
        }
    }
    void refs_checked() {
        for (size_t i = 0; i < t_.nodes.size(); ++i) {
            const DtNode& n = t_.nodes[i];
            if (n.gone || missing_.contains(static_cast<int>(i)) || !in_tree(static_cast<int>(i))) continue;
            for (const DtProp& p : n.props) {
                if (p.gone) continue;
                for (const DtValue& v : p.values) {
                    const auto check = [&](const std::string& r, u32 line) {
                        if (r.empty() || t_.find(r) >= 0) return;
                        DtPlace at = p.at;
                        at.line = line ? line : at.line;
                        say(p.name + " names " + (r.starts_with('/') ? r : "&" + r) + ", which no node " + (r.starts_with('/') ? "is" : "has as its label"), at);
                    };
                    if (v.kind == DtValue::kPath) check(v.text, v.line);
                    for (const DtCell& c : v.cells) check(c.ref, c.line);
                }
            }
        }
    }
    bool in_tree(int n) {
        for (; n > 0; n = node(n).parent)
            if (std::ranges::find(node(node(n).parent).children, n) == node(node(n).parent).children.end()) return false;
        return true;
    }

    DtTree& t_;
    const DtRead& how_;
    std::string_view s_;
    size_t i_ = 0;
    u32 line_ = 1, order_ = 0;
    int file_ = 0, layer_ = 0, depth_ = 0, deep_ = 0;
    bool marked_ = false, omit_ = false, nest_ = false;
    int nest_node_ = 0;
    std::vector<std::string> inside_;  // the files being read, the outermost first
    std::set<int> missing_;            // (nodes that stand for a label no node has)
};

}  // namespace

std::vector<DtCell> DtProp::cells() const {
    std::vector<DtCell> out;
    for (const DtValue& v : values) out.insert(out.end(), v.cells.begin(), v.cells.end());
    return out;
}
std::vector<std::string> DtProp::strings() const {
    std::vector<std::string> out;
    for (const DtValue& v : values)
        if (v.kind == DtValue::kString) out.push_back(v.text);
    return out;
}
std::string DtProp::string() const {
    for (const DtValue& v : values)
        if (v.kind == DtValue::kString) return v.text;
    return {};
}
const DtProp* DtNode::prop(std::string_view want) const {
    for (const DtProp& p : props)
        if (p.name == want) return p.gone ? nullptr : &p;
    return nullptr;
}

std::string DtTree::path(int node) const {
    if (node <= 0) return "/";
    std::string out;
    for (; node > 0; node = nodes[static_cast<size_t>(node)].parent) out = "/" + nodes[static_cast<size_t>(node)].name + out;
    return out;
}
std::string DtTree::title(int node) const {
    if (node < 0) return {};
    const DtNode& n = nodes[static_cast<size_t>(node)];
    return !n.labels.empty() ? n.labels.front() : node == 0 ? "/" : n.name;
}
int DtTree::find(std::string_view ref) const {
    if (!ref.starts_with('/')) {
        // (A path may start at a label or an alias: "uart0/bluetooth".)
        const size_t slash = ref.find('/');
        const auto it = labels.find(ref.substr(0, slash));
        if (it == labels.end()) return -1;
        if (slash == std::string_view::npos) return it->second;
        return find(path(it->second) + std::string(ref.substr(slash)));
    }
    int at = 0;
    for (const std::string_view part : str_split(ref.substr(1), '/')) {
        if (part.empty()) continue;
        int next = -1;
        for (const int c : nodes[static_cast<size_t>(at)].children) {
            const DtNode& n = nodes[static_cast<size_t>(c)];
            if (n.gone) continue;
            if (n.name == part) {
                next = c;
                break;
            }
            if (next < 0 && !part.contains('@') && std::string_view(n.name).substr(0, n.name.find('@')) == part) next = c;
        }
        if (next < 0) return -1;
        at = next;
    }
    return at;
}
int DtTree::target(const DtCell& c) const {
    if (!c.ref.empty()) return find(c.ref);
    if (!c.v) return -1;
    for (size_t i = 0; i < nodes.size(); ++i)
        if (!nodes[i].gone)
            if (const DtProp* p = nodes[i].prop("phandle"))
                if (const std::vector<DtCell> v = p->cells(); v.size() == 1 && v[0].v == c.v) return static_cast<int>(i);
    return -1;
}
const DtProp* DtTree::status(int node) const {
    const DtProp* own = nullptr;
    for (int n = node; n >= 0; n = nodes[static_cast<size_t>(n)].parent) {
        const DtProp* const p = nodes[static_cast<size_t>(n)].prop("status");
        if (!p) continue;
        if (!own) own = p;
        if (const std::string s = p->string(); s != "okay" && s != "ok") return p;
    }
    return own;
}
bool DtTree::on(int node) const {
    const DtProp* const p = status(node);
    if (!p) return true;
    const std::string s = p->string();
    return s == "okay" || s == "ok";
}
bool dt_fits(std::string_view s, std::string_view pattern) {
    const size_t star = pattern.find('*');
    if (star == std::string_view::npos) return s == pattern;
    if (!s.starts_with(pattern.substr(0, star))) return false;
    s.remove_prefix(star), pattern.remove_prefix(star + 1);
    for (size_t i = 0; i <= s.size(); ++i)
        if (dt_fits(s.substr(i), pattern)) return true;
    return false;
}
bool DtTree::is(int node, std::string_view pattern) const {
    if (node < 0) return false;
    const DtProp* const p = nodes[static_cast<size_t>(node)].prop("compatible");
    return p && std::ranges::any_of(p->values, [&](const DtValue& v) { return v.kind == DtValue::kString && dt_fits(v.text, pattern); });
}
u64 DtTree::number(int node, std::string_view prop, u64 none) const {
    const DtProp* const p = node < 0 ? nullptr : nodes[static_cast<size_t>(node)].prop(prop);
    if (!p) return none;
    const std::vector<DtCell> v = p->cells();
    return v.empty() || !v[0].ref.empty() ? none : v[0].v;
}

DtTree dt_read(std::string_view text, const DtRead& how) {
    DtTree t;
    DtReader r(&t, how);
    r.read(text);
    r.finish();
    return t;
}

// ---------------------------------------------------------------- compiled

bool dt_read_blob(std::string_view b, DtTree* out, std::string* why) {
    const auto word = [&](size_t at) -> u32 {
        if (at + 4 > b.size()) return 0;
        u32 v = 0;
        for (size_t i = 0; i < 4; ++i) v = v << 8 | static_cast<unsigned char>(b[at + i]);
        return v;
    };
    if (b.size() < 40 || word(0) != 0xd00dfeed) return *why = "it is no compiled devicetree", false;
    const size_t body = word(8), names = word(12), names_size = word(32), body_size = word(36);
    if (body > b.size() || body_size > b.size() - body || names > b.size() || names_size > b.size() - names) return *why = "it is cut off", false;
    const auto text_at = [&](size_t at, size_t end) { return at >= end ? std::string_view() : b.substr(at, std::min(b.find('\0', at), end) - at); };
    DtTree t;
    int in = -1;
    for (size_t at = body, end = body + body_size; at + 4 <= end;) {
        const u32 tag = word(at);
        at += 4;
        if (tag == 1) {
            const std::string_view name = text_at(at, end);
            at = (at + name.size() + 4) & ~size_t{3};
            if (in < 0 && !t.nodes.empty()) return *why = "it has more than one root", false;
            const int n = static_cast<int>(t.nodes.size());
            t.nodes.emplace_back();
            t.nodes.back().name = std::string(name), t.nodes.back().parent = in;
            if (in >= 0) t.nodes[static_cast<size_t>(in)].children.push_back(n);
            in = n;
        } else if (tag == 2) {
            if (in < 0) return *why = "its nodes do not match", false;
            in = t.nodes[static_cast<size_t>(in)].parent;
        } else if (tag == 3) {
            const size_t len = word(at), name = word(at + 4);
            at += 8;
            if (in < 0 || at > end || len > end - at) return *why = "it is cut off", false;
            const std::string_view v = b.substr(at, len);
            at = (at + len + 3) & ~size_t{3};
            DtProp p;
            p.name = std::string(text_at(names + name, names + names_size));
            // What kind of value it is, a compiled tree does not say: text where all of it reads as text.
            bool text = len > 1 && v.back() == '\0' && v.front() != '\0' && !v.contains(std::string_view("\0\0", 2));
            for (const char c : v) text = text && (c == '\0' || (static_cast<unsigned char>(c) >= 0x20 && static_cast<unsigned char>(c) < 0x7f));
            if (text) {
                for (const std::string_view s : str_split(v.substr(0, v.size() - 1), '\0')) p.values.push_back({.kind = DtValue::kString, .text = std::string(s)});
            } else if (len && len % 4 == 0) {
                DtValue c;
                for (size_t i = 0; i < len; i += 4) c.cells.push_back({.v = word(at - ((len + 3) & ~size_t{3}) + i), .hex = true});
                p.values.push_back(std::move(c));
            } else if (len) {
                DtValue bytes{.kind = DtValue::kBytes};
                for (const char c : v) {
                    char two[3];
                    std::snprintf(two, sizeof two, "%02x", static_cast<unsigned>(static_cast<unsigned char>(c)));
                    bytes.text += two;
                }
                p.values.push_back(std::move(bytes));
            }
            t.nodes[static_cast<size_t>(in)].props.push_back(std::move(p));
        } else if (tag == 9) {
            break;
        } else if (tag != 4) {
            return *why = "it has a part of no known kind", false;
        }
    }
    if (t.nodes.empty()) return *why = "it is empty", false;
    // Its labels, where it was compiled to have overlays laid over it (dtc -@).
    if (const int s = t.find("/__symbols__"); s > 0)
        for (const DtProp& p : t.nodes[static_cast<size_t>(s)].props)
            if (const int n = t.find(p.string()); n > 0 && !p.string().empty()) t.labels[p.name] = n, t.nodes[static_cast<size_t>(n)].labels.push_back(p.name);
    *out = std::move(t);
    return true;
}

// ---------------------------------------------------------------- as text

std::vector<std::string> dt_parts(const std::vector<DtValue>& values) {
    std::vector<std::string> out;
    for (const DtValue& v : values) {
        std::string s;
        if (v.kind == DtValue::kString) {
            if (v.text.starts_with("/incbin/")) {
                s = v.text;
            } else {
                s = "\"";
                for (const char c : v.text) {
                    if (c == '"' || c == '\\') s += '\\', s += c;
                    else if (c == '\n') s += "\\n";
                    else if (c == '\t') s += "\\t";
                    else if (static_cast<unsigned char>(c) < 0x20) s += "\\" + std::to_string(static_cast<int>(c));
                    else s += c;
                }
                s += '"';
            }
        } else if (v.kind == DtValue::kBytes) {
            s = "[";
            for (size_t i = 0; i < v.text.size(); i += 2) s += (i ? " " : "") + v.text.substr(i, 2);
            s += "]";
        } else if (v.kind == DtValue::kPath) {
            s = v.text.starts_with('/') ? "&{" + v.text + "}" : "&" + v.text;
        } else {
            if (v.bits != 32) s = "/bits/ " + std::to_string(v.bits) + " ";
            s += "<";
            for (const DtCell& c : v.cells) {
                if (s.back() != '<') s += ' ';
                if (!c.ref.empty()) s += c.ref.starts_with('/') ? "&{" + c.ref + "}" : "&" + c.ref;
                else s += c.hex && c.v > 9 ? hex_u64(c.v) : std::to_string(c.v);
            }
            s += ">";
        }
        out.push_back(std::move(s));
    }
    return out;
}
std::string dt_text(const std::vector<DtValue>& values) {
    std::string out;
    for (const std::string& p : dt_parts(values)) out += (out.empty() ? "" : ", ") + p;
    return out;
}

}  // namespace blit

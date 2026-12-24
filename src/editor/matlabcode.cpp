#include "matlabcode.hpp"

#include <algorithm>
#include <cctype>

#include "strutil.hpp"

namespace blit {

namespace {

constexpr int kDeep = 120;        // brackets and blocks inside each other
constexpr u16 kTall = 400;        // operators one after another (a tree of a + b + c + ...)

struct Tok {
    enum Kind : u8 { kEof, kLine, kName, kWord, kNumber, kText, kOp, kCommand };  // (kLine: a line's end; kWord: a keyword)
    Kind kind = kEof;
    bool space = false;  // (a blank before it)
    u32 line = 1, col = 1, at = 0, to = 0;
    std::string text, words;
    bool op(std::string_view t) const { return kind == kOp && text == t; }
    bool word(std::string_view t) const { return kind == kWord && text == t; }
};

bool name_start(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; }
bool name_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }
bool digit(char c) { return c >= '0' && c <= '9'; }

template <size_t N>
bool one_of(std::string_view s, const std::string_view (&list)[N]) { return std::ranges::find(list, s) != std::end(list); }

constexpr std::string_view kWords[] = {
    "if", "elseif", "else", "for", "parfor", "while", "switch", "case", "otherwise", "try", "catch", "end", "function", "return", "break",
    "continue", "global", "persistent", "spmd", "classdef",
    // Octave's own.
    "endif", "endfor", "endparfor", "endwhile", "endswitch", "end_try_catch", "endfunction", "do", "until", "unwind_protect", "unwind_protect_cleanup",
    "end_unwind_protect", "endclassdef", "endmethods", "endproperties",
};
constexpr std::string_view kEnds[] = {"end", "endif", "endfor", "endparfor", "endwhile", "endswitch", "end_try_catch", "endfunction", "end_unwind_protect",
                                      "endclassdef", "endmethods", "endproperties"};
// After these a statement may follow on the same line.
constexpr std::string_view kThen[] = {"else", "try", "otherwise", "do", "unwind_protect", "unwind_protect_cleanup"};
constexpr std::string_view kOpens[] = {"if", "for", "parfor", "while", "switch", "try", "spmd", "classdef", "unwind_protect"};

class Lexer {
public:
    Lexer(std::string_view s, std::vector<MatOk>& oks) : s_(s), oks_(oks) {}

    std::vector<Tok> run() {
        while (i_ < s_.size()) step();
        add(Tok::kLine, i_, i_);
        add(Tok::kEof, i_, i_);
        return std::move(out_);
    }

private:
    char ch(size_t n = 0) const { return i_ + n < s_.size() ? s_[i_ + n] : '\0'; }
    bool matrix() const { return !open_.empty() && open_.back() != '('; }
    bool starts() const {  // (a statement starts here)
        if (!open_.empty()) return false;
        if (out_.empty()) return true;
        const Tok& t = out_.back();
        return t.kind == Tok::kLine || t.op(";") || t.op(",") || (t.kind == Tok::kWord && one_of(t.text, kThen));
    }
    bool value_before() const {
        if (out_.empty()) return false;
        const Tok& t = out_.back();
        return t.kind == Tok::kName || t.kind == Tok::kNumber || t.kind == Tok::kText || t.op(")") || t.op("]") || t.op("}") || t.op("'") || t.op(".'") ||
               (t.word("end") && !open_.empty());
    }
    void add(Tok::Kind k, size_t from, size_t to, std::string text = {}) {
        Tok t;
        t.kind = k, t.space = space_, t.line = line_, t.col = static_cast<u32>(from - bol_ + 1), t.at = static_cast<u32>(from), t.to = static_cast<u32>(to);
        t.text = std::move(text);
        out_.push_back(std::move(t));
        space_ = false;
    }
    void newline() {  // (at a \n)
        ++i_, ++line_, bol_ = i_;
    }
    size_t line_end() const { return std::min(s_.find('\n', i_), s_.size()); }

    void comment() {
        const size_t end = line_end();
        std::string_view c = s_.substr(i_, end - i_);
        // %{ alone on its line: a block, to its %}.
        const bool alone = str_trim(s_.substr(bol_, end - bol_)) == std::string(1, c[0]) + "{";
        if (alone) {
            int deep = 0;
            while (i_ < s_.size()) {
                const size_t e = line_end();
                const std::string_view l = str_trim(s_.substr(i_, e - i_));
                if (l == "%{" || l == "#{") ++deep;
                if (l == "%}" || l == "#}") --deep;
                i_ = e;
                if (deep <= 0) return;
                if (i_ < s_.size()) newline();
            }
            return;
        }
        if (c.starts_with("%#ok")) {
            c.remove_prefix(4);
            const size_t to = c.starts_with("<") ? c.find('>') : std::string_view::npos;
            if (to == std::string_view::npos) oks_.push_back({line_, {}});
            else
                for (std::string_view id : str_split(c.substr(1, to - 1), ',')) {
                    id = str_trim(id);
                    const bool file = id.starts_with("*");
                    if (file) id.remove_prefix(1);
                    if (!id.empty()) oks_.push_back({file ? 0 : line_, str_lower(id)});
                }
        }
        i_ = end;
    }

    // `hold on`: a name, a blank, and what no expression goes on with.
    bool command(size_t after) {
        size_t j = after;
        while (j < s_.size() && (s_[j] == ' ' || s_[j] == '\t')) ++j;
        if (j == after || j >= s_.size()) return false;
        const char c = s_[j], n = j + 1 < s_.size() ? s_[j + 1] : '\0';
        const bool goes_on = n && n != ' ' && n != '\t' && n != '\n' && n != '\r' && n != '=';
        if (!(name_char(c) || c == '\'' || c == '"' || (c == '-' && name_start(n)) || (c == '.' && (n == '.' || n == '/') && s_.substr(j, 3) != "...") ||
              ((c == '~' || c == '/' || c == '*') && goes_on && n != '(')))
            return false;
        size_t e = j;
        for (char q = 0; e < s_.size() && s_[e] != '\n'; ++e) {
            if (q) q = s_[e] == q ? '\0' : q;
            else if (s_[e] == '\'' || s_[e] == '"') q = s_[e];
            else if (s_[e] == ';' || s_[e] == ',' || s_[e] == '%') break;
        }
        const std::string name(s_.substr(i_, after - i_));
        add(Tok::kCommand, i_, e, name);
        out_.back().words = str_trim(s_.substr(j, e - j));
        i_ = e;
        return true;
    }

    void number() {
        const size_t from = i_;
        if (ch() == '0' && (ch(1) == 'x' || ch(1) == 'X' || ch(1) == 'b' || ch(1) == 'B')) {
            i_ += 2;
            while (std::isalnum(static_cast<unsigned char>(ch()))) ++i_;
        } else {
            while (digit(ch())) ++i_;
            const char n = ch(1);
            if (ch() == '.' && n != '*' && n != '/' && n != '\\' && n != '^' && n != '\'' && s_.substr(i_, 3) != "...") {
                ++i_;
                while (digit(ch())) ++i_;
            }
            if (ch() == 'e' || ch() == 'E' || ch() == 'd' || ch() == 'D') {
                const size_t k = ch(1) == '+' || ch(1) == '-' ? 2 : 1;
                if (digit(ch(k))) {
                    i_ += k;
                    while (digit(ch())) ++i_;
                }
            }
            if ((ch() == 'i' || ch() == 'j') && !name_char(ch(1))) ++i_;
        }
        add(Tok::kNumber, from, i_, std::string(s_.substr(from, i_ - from)));
    }

    void text(char q) {
        const size_t from = i_++;
        std::string t;
        while (i_ < s_.size() && s_[i_] != '\n') {
            if (s_[i_] == q) {
                if (ch(1) != q) break;
                ++i_;
            }
            t += s_[i_++];
        }
        if (ch() == q) ++i_;
        add(Tok::kText, from, i_, std::move(t));
        out_.back().words = std::string(1, q);
    }

    void step() {
        const char c = ch();
        if (c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v') return space_ = true, void(++i_);
        if (c == '\n') {
            // (In parentheses a line goes on, unless the next is plainly a statement: one was left open.)
            size_t j = i_ + 1;
            while (j < s_.size() && (s_[j] == ' ' || s_[j] == '\t')) ++j;
            size_t e = j;
            while (e < s_.size() && name_char(s_[e])) ++e;
            const std::string_view w = s_.substr(j, e - j);
            if (!open_.empty() && (w == "function" || w == "for" || w == "if" || w == "while" || (w == "end" && open_.back() == '('))) open_.clear();
            if (open_.empty() || matrix()) add(Tok::kLine, i_, i_ + 1);
            space_ = true;
            return newline();
        }
        if (c == '%' || c == '#') return comment();
        if (s_.substr(i_, 3) == "...") {
            i_ = line_end();
            if (i_ < s_.size()) newline();
            space_ = true;
            return;
        }
        if (c == '!' && starts() && ch(1) != '=') return void(i_ = line_end());  // (a shell's command)
        if (name_start(c)) {
            size_t e = i_;
            while (e < s_.size() && name_char(s_[e])) ++e;
            const std::string_view w = s_.substr(i_, e - i_);
            const bool field = !out_.empty() && out_.back().op(".") && !space_;
            const bool word = !field && one_of(w, kWords) && (open_.empty() || w == "end");
            if (!word && starts() && command(e)) return;
            add(word ? Tok::kWord : Tok::kName, i_, e, std::string(w));
            i_ = e;
            return;
        }
        if (digit(c) || (c == '.' && digit(ch(1)))) return number();
        if (c == '"') return text('"');
        if (c == '\'' && !(value_before() && !(space_ && matrix()))) return text('\'');
        if (c == '(' || c == '[' || c == '{') open_ += c;
        if ((c == ')' || c == ']' || c == '}') && !open_.empty()) open_.pop_back();
        static constexpr std::string_view kOps[] = {"==", "~=", "!=", "<=", ">=", "&&", "||", ".*", "./", ".\\", ".^", ".'", "+=", "-=", "*=", "/=", "^=", "|=", "&=", "**"};
        for (const std::string_view op : kOps)
            if (s_.substr(i_).starts_with(op)) {
                const bool sets = op.size() == 2 && op[1] == '=' && op[0] != '=' && op[0] != '~' && op[0] != '!' && op[0] != '<' && op[0] != '>';
                if (sets && !open_.empty()) continue;
                add(Tok::kOp, i_, i_ + op.size(), op == "!=" ? "~=" : op == "**" ? "^" : std::string(op));
                i_ += op.size();
                return;
            }
        if ((c == '+' || c == '-') && ch(1) == c && open_.empty()) {  // (x++ on its own, Octave's)
            size_t j = i_ + 2;
            while (j < s_.size() && (s_[j] == ' ' || s_[j] == '\t')) ++j;
            if (j >= s_.size() || s_[j] == ';' || s_[j] == ',' || s_[j] == '\n' || s_[j] == '\r') {
                add(Tok::kOp, i_, i_ + 2, std::string(2, c));
                i_ += 2;
                return;
            }
        }
        add(Tok::kOp, i_, i_ + 1, std::string(1, c == '!' ? '~' : c));
        ++i_;
    }

    std::string_view s_;
    std::vector<MatOk>& oks_;
    std::vector<Tok> out_;
    std::string open_;  // (the brackets open here)
    size_t i_ = 0, bol_ = 0;
    u32 line_ = 1;
    bool space_ = false;
};

class Parser {
public:
    Parser(std::string_view s, std::vector<Tok> toks, MatSource& f) : s_(s), t_(std::move(toks)), f_(f) {}

    void run() {
        functions_end();
        MatFunction script;
        while (!eof()) {
            const size_t was = p_;
            if (cur().word("function")) function(false);
            else if (cur().word("classdef")) class_body();
            else statements(script.body, true);
            if (p_ == was) ++p_;  // (an end too many)
        }
        if (!script.body.empty()) f_.functions.insert(f_.functions.begin(), std::move(script));
    }

private:
    const Tok& cur() const { return t_[p_]; }
    const Tok& next(size_t n = 1) const { return t_[std::min(p_ + n, t_.size() - 1)]; }
    bool eof() const { return cur().kind == Tok::kEof; }
    void take() { if (!eof()) ++p_; }
    bool eat(std::string_view op) { return cur().op(op) && (take(), true); }
    bool stop() const { return eof() || cur().kind == Tok::kLine || cur().op(";") || cur().op(","); }
    bool at_end() const { return cur().kind == Tok::kWord && one_of(cur().text, kEnds); }
    void to_line() { while (!eof() && cur().kind != Tok::kLine) take(); }

    // Whether the file's functions are closed by an end of their own (all
    // are, or none): as many ends as things opened, functions counted.
    void functions_end() {
        long open = 0, functions = 0;
        std::string in;
        for (size_t i = 0; i < t_.size(); ++i) {
            const Tok& t = t_[i];
            if (t.kind == Tok::kOp && (t.text == "(" || t.text == "[" || t.text == "{")) in += t.text;
            if (t.kind == Tok::kOp && (t.text == ")" || t.text == "]" || t.text == "}") && !in.empty()) in.pop_back();
            if (t.kind == Tok::kLine && (in.empty() || in.back() == '(')) in.clear();
            if (!in.empty()) continue;
            if (t.kind == Tok::kWord && one_of(t.text, kEnds)) --open;
            else if (t.word("function")) ++functions;
            else if ((t.kind == Tok::kWord && one_of(t.text, kOpens)) || section(i)) ++open;
        }
        ends_ = open + functions <= functions / 2;
    }
    // A class's or a function's section, whose name is no keyword elsewhere.
    bool section(size_t i) const {
        const Tok& t = t_[i];
        if (t.kind != Tok::kName || (i && t_[i - 1].kind != Tok::kLine)) return false;
        if (t.text != "properties" && t.text != "methods" && t.text != "events" && t.text != "enumeration" && t.text != "arguments") return false;
        size_t j = i + 1;
        if (t_[j].op("(")) {
            while (j < t_.size() && t_[j].kind != Tok::kLine && !t_[j].op(")")) ++j;
            ++j;
        }
        return j < t_.size() && t_[j].kind == Tok::kLine;
    }

    void class_body() {
        to_line();
        while (!eof()) {
            if (at_end()) return take();
            if (!section(p_)) {
                if (cur().word("function")) return;  // (not a class's)
                take();
                continue;
            }
            const bool methods = cur().text == "methods";
            to_line();
            while (!eof() && !at_end()) {
                if (methods && cur().word("function")) function(false);
                else take();
            }
            take();
        }
    }

    // function [a, b] = name(c, d)
    void function(bool nested) {
        MatFunction fn;
        fn.line = cur().line, fn.shares = nested;
        take();
        auto names = [&](std::string_view close, std::vector<std::string>& to) {
            while (!eof() && cur().kind != Tok::kLine && !cur().op(close)) {
                if (cur().kind == Tok::kName || cur().op("~")) to.push_back(cur().text);
                take();
                if (!cur().op("=")) continue;
                int open = 0;  // (Octave's default: options = struct ())
                for (; !eof() && cur().kind != Tok::kLine && (open || (!cur().op(",") && !cur().op(close))); take())
                    open += cur().op("(") || cur().op("[") || cur().op("{") ? 1 : cur().op(")") || cur().op("]") || cur().op("}") ? -1 : 0;
            }
            eat(close);
        };
        if (eat("[")) {
            names("]", fn.out);
            eat("=");
        } else if (cur().kind == Tok::kName && next().op("=")) {
            fn.out.push_back(cur().text);
            take(), take();
        }
        while (cur().kind == Tok::kName || cur().op(".")) fn.name += cur().text.empty() ? "." : cur().text, take();  // (a class's get.x)
        if (eat("(")) names(")", fn.in);
        while (cur().kind == Tok::kLine || cur().op(";") || cur().op(",")) take();
        while (section(p_) && cur().text == "arguments") arguments(fn);
        const size_t at = f_.functions.size();
        f_.functions.emplace_back();  // (its place, before those nested in it)
        std::vector<MatStmt> body;
        while (!eof()) {
            const size_t was = p_;
            statements(body, false);
            if (cur().word("function") && ends_ && depth_ < kDeep) {
                fn.shares = true, ++depth_;
                function(true);
                --depth_;
                continue;
            }
            if (at_end() && !ends_) {  // (one too many)
                take();
                continue;
            }
            if (p_ == was || cur().word("function") || at_end()) break;
        }
        if (ends_ && at_end()) take();
        fn.body = std::move(body);
        f_.functions[at] = std::move(fn);
    }

    // arguments: each parameter's size, where one is given.
    void arguments(MatFunction& fn) {
        to_line();
        while (!eof() && !at_end()) {
            if (cur().kind == Tok::kLine) {
                take();
                continue;
            }
            if (cur().kind == Tok::kName && next().op("(") && next(3).op(",") && next(5).op(")"))
                fn.sizes.push_back({cur().text, next(2).text, next(4).text});
            to_line();
        }
        take();
        while (cur().kind == Tok::kLine || cur().op(";")) take();
    }

    void block(std::vector<MatStmt>& to) {
        if (depth_ >= kDeep) {  // (too deep to walk: passed over)
            long open = 0;
            for (; !eof(); take()) {
                if (cur().kind != Tok::kWord) continue;
                if (one_of(cur().text, kOpens)) ++open;
                else if (at_end() && open-- == 0) return;
            }
            return;
        }
        ++depth_;
        statements(to, false);
        --depth_;
    }

    // Statements up to a word that ends or divides a block.
    void statements(std::vector<MatStmt>& to, bool top) {
        while (!eof()) {
            if (stop()) {
                take();
                continue;
            }
            const Tok& t = cur();
            if (at_end() || t.word("function") || (top && t.word("classdef")) || t.word("else") || t.word("elseif") || t.word("case") || t.word("otherwise") || t.word("catch") ||
                t.word("until") || t.word("unwind_protect_cleanup")) {
                if (!top || at_end() || t.word("function") || t.word("classdef")) return;
                take();
                continue;
            }
            const size_t was = p_;
            MatStmt s;
            s.line = t.line, s.col = t.col;
            if (statement(s)) to.push_back(std::move(s));
            if (p_ == was) take();
        }
    }

    bool statement(MatStmt& s) {
        if (cur().kind == Tok::kCommand) {
            s.kind = MatStmt::kCommand, s.op = cur().text, s.words = cur().words;
            take();
            return true;
        }
        if (cur().kind == Tok::kWord) return keyword(s);
        simple(s);
        // (What the expression does not take: to the statement's end.)
        while (!stop()) take();
        return true;
    }

    void close() { if (at_end()) take(); }

    bool keyword(MatStmt& s) {
        const std::string w = cur().text;
        take();
        if (w == "break" || w == "continue" || w == "return") {
            s.kind = w == "break" ? MatStmt::kBreak : w == "continue" ? MatStmt::kContinue : MatStmt::kReturn;
            return true;
        }
        if (w == "global" || w == "persistent") {
            s.kind = w == "global" ? MatStmt::kGlobal : MatStmt::kPersistent;
            for (; !stop(); take())
                if (cur().kind == Tok::kName) s.to.push_back(leaf(MatExpr::kName));
            return true;
        }
        if (w == "for" || w == "parfor") {
            s.kind = MatStmt::kFor, s.parallel = w == "parfor";
            const bool paren = cur().op("(");
            if (paren) take();
            s.to.push_back(postfix());
            eat("=");
            s.value = expr();
            if (paren) {
                while (!eof() && cur().kind != Tok::kLine && !cur().op(")")) take();  // (parfor (i = 1:n, workers))
                eat(")");
            }
            s.blocks.emplace_back();
            block(s.blocks.back().body);
            close();
            return true;
        }
        if (w == "while") {
            s.kind = MatStmt::kWhile, s.value = expr();
            s.blocks.emplace_back();
            block(s.blocks.back().body);
            close();
            return true;
        }
        if (w == "do") {
            s.kind = MatStmt::kWhile;
            s.blocks.emplace_back();
            block(s.blocks.back().body);
            if (cur().word("until")) take(), s.value = expr();
            return true;
        }
        if (w == "if") {
            s.kind = MatStmt::kIf;
            for (bool more = true; more;) {
                MatBlock b;
                const bool last = cur().word("else");
                if (last) take();
                else b.when = expr();
                block(b.body);
                s.blocks.push_back(std::move(b));
                more = !last && (cur().word("elseif") || cur().word("else"));
                if (more && cur().word("elseif")) take();
            }
            close();
            return true;
        }
        if (w == "switch") {
            s.kind = MatStmt::kSwitch, s.value = expr();
            while (stop() && !eof()) take();
            while (cur().word("case") || cur().word("otherwise")) {
                MatBlock b;
                const bool other = cur().word("otherwise");
                take();
                if (!other) b.when = expr();
                block(b.body);
                s.blocks.push_back(std::move(b));
            }
            close();
            return true;
        }
        if (w == "try" || w == "unwind_protect") {
            s.kind = MatStmt::kTry;
            s.blocks.resize(2);
            block(s.blocks[0].body);
            if (cur().word("catch") || cur().word("unwind_protect_cleanup")) {
                const u32 line = cur().line;
                take();
                if (cur().kind == Tok::kName && cur().line == line && next().kind == Tok::kLine) s.to.push_back(leaf(MatExpr::kName)), take();
                block(s.blocks[1].body);
            }
            close();
            return true;
        }
        if (w == "spmd") {
            s.kind = MatStmt::kSpmd;
            to_line();
            s.blocks.emplace_back();
            block(s.blocks.back().body);
            close();
            return true;
        }
        return false;
    }

    // An expression alone, or an assignment.
    void simple(MatStmt& s) {
        if (cur().op("[")) {  // [a, ~, c.d] = ...
            int open = 0;
            size_t j = p_;
            for (; j < t_.size() && t_[j].kind != Tok::kEof; ++j) {
                if (t_[j].op("[") || t_[j].op("(") || t_[j].op("{")) ++open;
                if ((t_[j].op("]") || t_[j].op(")") || t_[j].op("}")) && --open == 0) break;
            }
            if (j + 1 < t_.size() && t_[j].op("]") && t_[j + 1].op("=")) {
                take();
                const bool was = matrix_;
                matrix_ = true;
                while (p_ < j) {
                    if (cur().op(",") || cur().kind == Tok::kLine) {
                        take();
                        continue;
                    }
                    const size_t at = p_;
                    if (cur().op("~")) s.to.push_back(leaf(MatExpr::kUnknown)), take();
                    else s.to.push_back(postfix());
                    if (p_ == at) take();
                }
                matrix_ = was;
                p_ = j + 2;
                s.kind = MatStmt::kAssign, s.value = expr();
                return;
            }
        }
        MatExpr e = expr();
        if (cur().op("++") || cur().op("--")) {
            s.kind = MatStmt::kAssign, s.op = cur().text.substr(0, 1);
            s.value = leaf(MatExpr::kNumber), s.value.text = "1";
            s.to.push_back(std::move(e));
            take();
            return;
        }
        const bool sets = cur().kind == Tok::kOp && cur().text.size() == 2 && cur().text[1] == '=' && std::string_view("+-*/^|&").find(cur().text[0]) != std::string_view::npos;
        if (!sets && !cur().op("=")) return void(s.value = std::move(e));
        s.kind = MatStmt::kAssign;
        if (sets) s.op = cur().text.substr(0, 1);
        take();
        s.to.push_back(std::move(e));
        s.value = expr();
        while (cur().op("=")) take(), s.value = expr();  // (a = b = c, Octave's)
    }

    // ---- expressions

    MatExpr leaf(MatExpr::Kind k) const {
        MatExpr e;
        e.kind = k, e.line = cur().line, e.col = cur().col, e.at = cur().at, e.to = cur().to, e.text = cur().text;
        return e;
    }
    // A node over the ones given, from the first's place.
    MatExpr over(MatExpr::Kind k, std::string text, std::vector<MatExpr> kids) const {
        MatExpr e;
        e.kind = k, e.text = std::move(text);
        if (!kids.empty()) e.line = kids[0].line, e.col = kids[0].col, e.at = kids[0].at;
        e.to = p_ ? t_[p_ - 1].to : 0;
        u16 h = 0;
        for (const MatExpr& c : kids) h = std::max(h, c.height);
        if (h >= kTall) e.kind = MatExpr::kUnknown, e.text.clear();  // (its kids let go)
        else e.height = static_cast<u16>(h + 1), e.kids = std::move(kids);
        return e;
    }
    static std::vector<MatExpr> pair(MatExpr a, MatExpr b) {
        std::vector<MatExpr> v;
        v.push_back(std::move(a)), v.push_back(std::move(b));
        return v;
    }

    MatExpr expr() { return binary(0); }

    // The operators, the loosest first; a level's are taken left to right.
    static int level_of(const Tok& t) {
        if (t.kind != Tok::kOp) return -1;
        static constexpr struct { std::string_view op; int level; } kLevels[] = {
            {"||", 0}, {"&&", 1}, {"|", 2}, {"&", 3}, {"==", 4}, {"~=", 4}, {"<", 4}, {"<=", 4}, {">", 4}, {">=", 4},
            {"+", 6}, {"-", 6}, {"*", 7}, {"/", 7}, {"\\", 7}, {".*", 7}, {"./", 7}, {".\\", 7},
        };
        for (const auto& l : kLevels)
            if (t.text == l.op) return l.level;
        return -1;
    }
    // In [a -b] the - starts another element; in [a - b] it does not.
    bool another() const { return matrix_ && cur().space && !next().space && (cur().op("+") || cur().op("-")); }

    MatExpr binary(int level) {
        if (level == 5) return range();
        if (level == 8) return unary();
        MatExpr a = binary(level + 1);
        while (level_of(cur()) == level && !another()) {
            const std::string op = cur().text;
            take();
            MatExpr b = binary(level + 1);
            a = over(MatExpr::kBinary, op, pair(std::move(a), std::move(b)));
        }
        return a;
    }
    MatExpr range() {
        MatExpr a = binary(6);
        if (!cur().op(":") || next().op(")") || next().op(",")) return a;
        std::vector<MatExpr> v;
        v.push_back(std::move(a));
        while (v.size() < 3 && eat(":")) v.push_back(binary(6));
        return over(MatExpr::kRange, {}, std::move(v));
    }
    MatExpr unary() {
        if (!(cur().op("-") || cur().op("+") || cur().op("~")) || depth_ >= kDeep) return power();
        MatExpr e = leaf(MatExpr::kUnary);
        take();
        ++depth_;
        MatExpr of = unary();
        --depth_;
        e.height = static_cast<u16>(of.height + 1), e.to = of.to;
        e.kids.push_back(std::move(of));
        return e;
    }
    MatExpr power() {
        MatExpr a = postfix();
        while (cur().op("^") || cur().op(".^")) {
            const std::string op = cur().text;
            take();
            MatExpr b = cur().op("-") || cur().op("+") || cur().op("~") ? unary() : postfix();
            a = over(MatExpr::kBinary, op, pair(std::move(a), std::move(b)));
        }
        return a;
    }

    // (b, c) or {b, c}, the bracket not taken yet, after `a`.
    MatExpr index(MatExpr a, bool cell) {
        take();
        const std::string_view shut = cell ? "}" : ")";
        const bool was = matrix_;
        matrix_ = false;
        ++depth_, ++index_;
        std::vector<MatExpr> v;
        v.push_back(std::move(a));
        while (!eof() && !cur().op(shut)) {
            if (cur().kind == Tok::kLine) {
                if (!cell) break;
                take();
                continue;
            }
            if (cur().op(",")) {
                take();
                continue;
            }
            const size_t at = p_;
            if (cur().op(":") && (next().op(",") || next().op(shut))) v.push_back(leaf(MatExpr::kColon)), take();
            else if (cur().kind == Tok::kName && next().op("=")) {  // (name=value)
                MatExpr name = leaf(MatExpr::kText);
                v.push_back(std::move(name));
                take(), take();
                continue;
            } else v.push_back(expr());
            if (p_ == at) take();
        }
        --depth_, --index_;
        matrix_ = was;
        eat(shut);
        return over(cell ? MatExpr::kCell : MatExpr::kCall, {}, std::move(v));
    }

    MatExpr postfix() {
        MatExpr a = primary();
        while (!eof()) {
            const Tok& t = cur();
            if (matrix_ && t.space && !t.op(".'")) break;  // ([a (1)]: two)
            if (t.op("(") && depth_ < kDeep) a = index(std::move(a), false);
            else if (t.op("{") && depth_ < kDeep) a = index(std::move(a), true);
            else if (t.op("'") || t.op(".'")) {
                const std::string op = t.text;
                take();
                std::vector<MatExpr> v;
                v.push_back(std::move(a));
                a = over(MatExpr::kPostfix, op, std::move(v));
            } else if (t.op(".") && next().kind == Tok::kName) {
                take();
                const std::string name = cur().text;
                take();
                std::vector<MatExpr> v;
                v.push_back(std::move(a));
                a = over(MatExpr::kField, name, std::move(v));
            } else if (t.op(".") && next().op("(") && depth_ < kDeep) {
                take(), take();
                const bool was = matrix_;
                matrix_ = false, ++depth_;
                MatExpr by = expr();
                matrix_ = was, --depth_;
                eat(")");
                a = over(MatExpr::kField, {}, pair(std::move(a), std::move(by)));
            } else break;
        }
        return a;
    }

    MatExpr primary() {
        const Tok& t = cur();
        if (t.kind == Tok::kNumber || t.kind == Tok::kText || t.kind == Tok::kName) {
            MatExpr e = leaf(t.kind == Tok::kNumber ? MatExpr::kNumber : t.kind == Tok::kText ? MatExpr::kText : MatExpr::kName);
            take();
            return e;
        }
        if (t.word("end")) {
            // (Only in an index: a statement's own end is not the expression's.)
            if (!index_) return leaf(MatExpr::kUnknown);
            MatExpr e = leaf(MatExpr::kEnd);
            take();
            return e;
        }
        if (depth_ >= kDeep) return leaf(MatExpr::kUnknown);
        if (t.op("(")) {
            const Tok open = t;
            take();
            const bool was = matrix_;
            matrix_ = false, ++depth_;
            MatExpr e = expr();
            matrix_ = was, --depth_;
            while (!eof() && cur().kind != Tok::kLine && !cur().op(")")) take();
            e.to = cur().to;
            eat(")");
            e.line = open.line, e.col = open.col, e.at = open.at;
            return e;
        }
        if (t.op("[") || t.op("{")) return matrix(t.op("{"));
        if (t.op("@")) return at_sign();
        if (t.op(":")) {
            MatExpr e = leaf(MatExpr::kColon);
            take();
            return e;
        }
        return leaf(MatExpr::kUnknown);
    }
    MatExpr matrix(bool cell) {
        MatExpr m = leaf(cell ? MatExpr::kCellArray : MatExpr::kMatrix);
        m.text.clear();
        take();
        const std::string_view shut = cell ? "}" : "]";
        const bool was = matrix_;
        matrix_ = true, ++depth_;
        u16 h = 0;
        MatExpr row;
        auto end_row = [&] {
            if (row.kids.empty()) return;
            row.kind = MatExpr::kRow, row.line = row.kids[0].line, row.col = row.kids[0].col, row.at = row.kids[0].at, row.to = row.kids.back().to;
            m.kids.push_back(std::move(row));
            row = MatExpr();
        };
        while (!eof() && !cur().op(shut)) {
            if (cur().op(";") || cur().kind == Tok::kLine) {
                end_row();
                take();
                continue;
            }
            if (cur().op(",")) {
                take();
                continue;
            }
            const size_t at = p_;
            row.kids.push_back(expr());
            h = std::max(h, row.kids.back().height);
            if (p_ == at) {
                if (cur().word("end") || cur().op(")")) break;  // (left open)
                take();
            }
        }
        end_row();
        matrix_ = was, --depth_;
        m.to = cur().to;
        eat(shut);
        m.height = static_cast<u16>(std::min<int>(h + 2, kTall));
        return m;
    }

    MatExpr at_sign() {
        MatExpr e = leaf(MatExpr::kAnon);
        e.text.clear();
        take();
        if (!cur().op("(")) {
            e.kind = MatExpr::kHandle;
            while (cur().kind == Tok::kName || (cur().op(".") && next().kind == Tok::kName)) {
                e.text += cur().text, e.to = cur().to;
                take();
            }
            return e;
        }
        take();
        std::vector<MatExpr> names;
        for (; !eof() && cur().kind != Tok::kLine && !cur().op(")"); take())
            if (cur().kind == Tok::kName) names.push_back(leaf(MatExpr::kName));
        eat(")");
        ++depth_;
        MatExpr body = expr();
        --depth_;
        e.to = body.to, e.height = static_cast<u16>(std::min<int>(body.height + 1, kTall));
        e.kids.push_back(std::move(body));
        for (MatExpr& n : names) e.kids.push_back(std::move(n));
        return e;
    }

    std::string_view s_;
    std::vector<Tok> t_;
    MatSource& f_;
    size_t p_ = 0;
    int depth_ = 0;
    int index_ = 0;        // (the indexes open: an end in one is its last)
    bool matrix_ = false;  // (the innermost bracket is a matrix's: blanks divide)
    bool ends_ = true;
};

}  // namespace

MatSource matlab_read(std::string_view text) {
    MatSource f;
    if (text.size() > (16u << 20)) return f;
    Lexer lex(text, f.oks);
    std::vector<Tok> toks = lex.run();
    Parser(text, std::move(toks), f).run();
    return f;
}

void mat_names(const MatExpr& e, std::vector<const MatExpr*>& to) {
    if (e.kind == MatExpr::kName) return to.push_back(&e);
    if (e.kind != MatExpr::kAnon) {
        for (const MatExpr& k : e.kids) mat_names(k, to);
        return;
    }
    std::vector<const MatExpr*> in;
    if (!e.kids.empty()) mat_names(e.kids[0], in);
    for (const MatExpr* n : in)
        if (std::none_of(e.kids.begin() + 1, e.kids.end(), [&](const MatExpr& p) { return p.text == n->text; })) to.push_back(n);
}

bool mat_mentions(const MatExpr& e, std::string_view name) {
    std::vector<const MatExpr*> v;
    mat_names(e, v);
    return std::ranges::any_of(v, [&](const MatExpr* n) { return n->text == name; });
}

std::string mat_base(const MatExpr& e) {
    const MatExpr* a = &e;
    while ((a->kind == MatExpr::kCall || a->kind == MatExpr::kCell || a->kind == MatExpr::kField) && !a->kids.empty()) a = &a->kids[0];
    return a->kind == MatExpr::kName ? a->text : std::string();
}

void mat_targets(std::span<const MatStmt> body, const std::function<void(const MatExpr&, const MatStmt&)>& f) {
    for (const MatStmt& s : body) {
        for (const MatExpr& e : s.to) f(e, s);
        for (const MatBlock& b : s.blocks) mat_targets(b.body, f);
    }
}

}  // namespace blit

// Verilog and SystemVerilog read into rtlmodel.hpp's processes and
// assignments: always blocks, assign, and nets declared with a value.
// Functions, tasks, initial blocks, classes and assertions are passed over.
#include <algorithm>
#include <cctype>
#include <utility>

#include "hdltokens.hpp"
#include "rtlmodel.hpp"

namespace blit {

namespace {

using Tok = HdlTok;
using Op = RtlExpr::Op;

// What a module's names are, as its reader finds them.
struct Names {
    std::map<std::string, u32> dims;  // a signal's ranges, [7:0] or [0:255] each one; 0: one bit
    std::set<std::string> consts;     // parameters, genvars, an enum's values
};

struct Reader {
    const std::vector<Tok>& t;
    const Names& names;
    size_t stop;
    bool function = false;  // (a function's body: its variables' first values are statements of it)

    bool is(size_t i, std::string_view w) const { return i < stop && t[i].text == w; }
    bool opens(size_t i) const { return is(i, "(") || is(i, "[") || is(i, "{"); }
    size_t past(size_t i) const { return opens(i) ? std::min(hdl_skip_group(t, i), stop - 1) + 1 : i + 1; }
    size_t to(size_t i, std::string_view w) const {
        while (i < stop && !is(i, w)) i = past(i);
        return std::min(i, stop);
    }

    // ------------------------------------------------------ expressions

    // The tokens [i, end) as one expression.
    RtlExpr expr(size_t i, size_t end) const {
        end = std::min(end, stop);
        size_t k = i;
        RtlExpr e = choice(k, end);
        if (k >= end) return e;
        // (more than was read, a macro's use among it: only what it reads is known)
        std::vector<RtlExpr> kids;
        kids.push_back(std::move(e));
        while (k < end) {
            const size_t was = k;
            kids.push_back(choice(k, end));
            if (k == was) ++k;
        }
        const bool repeat = kids.size() == 2 && k == end && is(end - 1, "}");  // ({8{x}}'s inside)
        RtlExpr all = rtl_make(Op::kUnknown, std::move(kids));
        if (repeat) all.mark = "repeat";
        return all;
    }

    RtlExpr choice(size_t& k, size_t end) const {
        RtlExpr c = binary(k, end, 0);
        if (k >= end || !is(k, "?")) return c;
        ++k;
        RtlExpr a = choice(k, end);
        if (k < end && is(k, ":")) ++k;
        RtlExpr b = choice(k, end);
        std::vector<RtlExpr> kids;
        kids.push_back(std::move(c)), kids.push_back(std::move(a)), kids.push_back(std::move(b));
        return rtl_make(Op::kChoose, std::move(kids));
    }

    RtlExpr binary(size_t& k, size_t end, int least) const {
        RtlExpr a = unary(k, end);
        while (k < end) {
            size_t len = 1;
            const int p = verilog_operator(t, k, std::min(end, stop), &len);
            if (!p || p <= least) break;
            std::string op;
            const size_t at = k;
            while (k < at + len) op += t[k++].text;
            RtlExpr b = binary(k, end, p);
            if (p == 6) {
                a = rtl_equal(std::move(a), std::move(b), op[0] == '=');
                continue;
            }
            const Op what = p == 1 || (p == 3 && is(at, "|")) ? Op::kOr : p == 2 || p == 5 ? Op::kAnd : Op::kOther;
            std::vector<RtlExpr> kids;
            kids.push_back(std::move(a)), kids.push_back(std::move(b));
            a = rtl_make(what, std::move(kids));
            a.mark = std::move(op);
        }
        return a;
    }

    RtlExpr unary(size_t& k, size_t end) const {
        if (k >= end) return {};
        const std::string& w = t[k].text;
        if (w == "!" || w == "~") {
            const bool reduces = w == "~" && (is(k + 1, "&") || is(k + 1, "|") || is(k + 1, "^"));
            const std::string mark = reduces ? "1~" + t[k + 1].text : w;
            k += reduces ? 2 : 1;
            RtlExpr a = unary(k, end);
            // (!count, ~|count: a comparison with 0, not an inverse, where it is of more than a bit)
            const bool many = a.op == Op::kSignal && a.wide && (reduces || w == "!");
            std::vector<RtlExpr> kids;
            kids.push_back(std::move(a));
            RtlExpr e = rtl_make(many ? Op::kOther : Op::kNot, std::move(kids));
            e.mark = mark;
            return e;
        }
        if (w == "&" || w == "|" || w == "^") {
            ++k;
            RtlExpr a = unary(k, end);
            if (a.op == Op::kSignal && !a.wide) return a;
            std::vector<RtlExpr> kids;
            kids.push_back(std::move(a));
            RtlExpr e = rtl_make(Op::kOther, std::move(kids));
            e.mark = "1" + w;
            return e;
        }
        if (w == "+" || w == "-") {
            ++k;
            std::vector<RtlExpr> kids;
            kids.push_back(unary(k, end));
            RtlExpr e = rtl_make(Op::kOther, std::move(kids));
            e.mark = "1" + w;
            return e;
        }
        return primary(k, end);
    }

    // A list's items, each an expression ((a, b), {a, b}, '{x: a}): what they read.
    // `names`: what each is given to there.
    std::vector<RtlExpr> items(size_t open, std::vector<std::string>* names = nullptr) const {
        std::vector<RtlExpr> out;
        const size_t close = std::min(hdl_skip_group(t, open), stop);
        size_t from = open + 1;
        for (size_t k = open + 1; k <= close; k = k == close ? k + 1 : past(k)) {
            if (k != close && !is(k, ",")) continue;
            if (k > from) {
                size_t first = from;
                if (is(from, ".")) {  // (.port(x))
                    first = from + 2;
                } else if (!is(open, "(")) {  // ('{field: x})
                    bool ask = false;
                    for (size_t q = from; q < k; q = past(q)) {
                        ask |= is(q, "?");
                        if (is(q, ":") && !ask && !is(q + 1, ":") && !is(q - 1, ":")) {
                            first = q + 1;
                            break;
                        }
                    }
                }
                if (first < k) out.push_back(expr(first, k));
                if (first < k && names) {
                    std::string name;
                    for (size_t q = from; q + 1 < first; ++q) name += t[q].text;
                    names->push_back(name == "default" ? "others" : name);
                }
            }
            from = k + 1;
        }
        return out;
    }

    RtlExpr primary(size_t& k, size_t end) const {
        RtlExpr e;
        if (k >= end) return e;
        const Tok& a = t[k];
        e.line = a.line, e.col = a.col;
        const char c = a.text[0];
        if (std::isdigit(static_cast<unsigned char>(c)) || c == '\'') {
            std::string number = a.text;
            ++k;
            while (k < end && (t[k].text[0] == '\'' || (t[k].text == "?" && t[k].off == t[k - 1].end))) number += t[k++].text;  // (8 'hff, 2'b1?)
            if (number.back() == '\'' && k < end && opens(k)) {  // (4'(x), '{a, b})
                e.op = Op::kUnknown;
                e.mark = is(k, "{") ? "each" : "cast";
                if (is(k, "(")) e.path = number.substr(0, number.size() - 1);
                e.kids = items(k, is(k, "{") ? &e.names : nullptr);
                k = past(k);
                return e;
            }
            e.op = Op::kConst, e.shown = number;
            const std::string_view digits = std::string_view(number).substr(number.rfind('\'') == std::string::npos ? 0 : number.rfind('\'') + 1);
            const std::string_view value = digits.size() == 2 && std::isalpha(static_cast<unsigned char>(digits[0])) ? digits.substr(1) : digits;
            e.bit = value == "0" || value == "1", e.one = value == "1";
            return e;
        }
        if (is(k, "(")) {
            const size_t close = std::min(hdl_skip_group(t, k), end);
            RtlExpr in = expr(k + 1, close);
            k = close + 1;
            return in;
        }
        if (is(k, "{")) {
            e.kids = items(k);
            k = past(k);
            if (e.kids.size() == 1 && e.kids[0].op == Op::kSignal) return RtlExpr(e.kids[0]);  // ({a})
            e.op = Op::kJoin;
            return e;
        }
        if (!a.ident && c != '$') return e;  // (not an operand: what it is, nobody knows)
        const size_t from = k;
        ++k;
        bool scoped = false;
        while (k + 2 < end && is(k, ":") && is(k + 1, ":") && t[k + 2].ident) k += 3, scoped = true;  // (pkg::NAME)
        std::string path = t[k - 1].text;
        u32 used = 0;
        bool field = false;
        std::string part;
        while (k < end) {
            if (is(k, ".") && k + 1 < end && t[k + 1].ident) {
                path += "." + t[k + 1].text, field = true;
                k += 2;
            } else if (is(k, "[")) {
                const size_t close = std::min(hdl_skip_group(t, k), end - 1);
                bool range = false;
                for (size_t q = k; q <= close; ++q) {
                    part += t[q].text;
                    range |= t[q].text == ":";
                }
                size_t cut = k + 1;
                while (cut < close && !is(cut, ":")) cut = past(cut);
                size_t low = cut < close && (is(cut - 1, "+") || is(cut - 1, "-")) ? cut - 1 : cut;
                RtlExpr at = expr(k + 1, low);
                e.moving |= rtl_reads_signal(at);
                e.kids.push_back(std::move(at));
                if (range && !field) e.wide = true;
                ++used;
                k = close + 1;
            } else {
                break;
            }
        }
        e.shown = path + part;
        if (k < end && is(k, "'")) {  // (state_t'(x))
            ++k;
            e.path = std::move(path);
            if (k < end && opens(k)) {
                e.mark = is(k, "{") ? "each" : "cast";
                if (is(k, "{")) {
                    e.kids = items(k, &e.names);
                    k = past(k);
                    return e;
                }
                for (RtlExpr& x : items(k)) e.kids.push_back(std::move(x));
                k = past(k);
            }
            return e;
        }
        if (k < end && is(k, "(")) {  // (a call: what it is given is read)
            e.path = std::move(path), e.mark = "call";
            for (RtlExpr& x : items(k)) e.kids.push_back(std::move(x));
            k = past(k);
            return e;
        }
        e.path = std::move(path), e.part = std::move(part);
        if (scoped) return e;
        const std::string& root = t[from].text;
        if (names.consts.contains(root)) {
            e.op = Op::kConst;
            return e;
        }
        const auto d = names.dims.find(root);
        if (d == names.dims.end()) return e;
        e.op = Op::kSignal;
        e.wide = !field && (e.wide || used < d->second);
        return e;
    }

    // ------------------------------------------------------- statements

    std::string text(size_t from, size_t to) const {
        std::string out;
        for (size_t k = from; k < std::min(to, stop); ++k) out += (k > from && t[k].ident && t[k - 1].ident ? " " : "") + t[k].text;
        return out;
    }
    // A for's head, "int i = 0; i < 4; i++": its parts from `from`, after the ; at a and at b, to `close`.
    void over(size_t from, size_t a, size_t b, size_t close, RtlStmt::Over* o) const {
        size_t eq = from;
        while (eq < a && !is(eq, "=")) ++eq;
        if (eq == from || eq >= a || b >= close) return;
        o->name = t[eq - 1].text, o->first = text(eq + 1, a), o->until = text(a + 1, b);
        size_t n = b + 1;
        while (n < close && t[n].text != o->name) ++n;  // (++i)
        if (n > b + 1 || is(n + 1, "+") || is(n + 1, "-")) {
            const size_t op = n > b + 1 ? b + 1 : n + 1;
            const bool by = n == b + 1 && is(n + 2, "=");
            o->next = o->name + t[op].text + (by ? "(" + text(n + 3, close) + ")" : "1");
        } else if (is(n + 1, "=")) {
            o->next = text(n + 2, close);
        }
    }

    // The statement at i, onto `out`; the token after it.
    size_t stmt(size_t i, std::vector<RtlStmt>* out, bool* timed) const {
        if (i >= stop) return stop;
        const std::string& w = t[i].text;
        if (w == ";") return i + 1;
        if (w == "begin" || w == "fork") {
            size_t k = i + 1;
            if (is(k, ":")) k += 2;
            while (k < stop && !is(k, "end") && !is(k, "join") && !is(k, "join_any") && !is(k, "join_none")) k = std::max(stmt(k, out, timed), k + 1);
            ++k;
            return is(k, ":") ? k + 2 : k;
        }
        if (w == "unique" || w == "priority" || w == "unique0") {
            const size_t before = out->size();
            const size_t k = stmt(i + 1, out, timed);
            if (w != "unique0" && out->size() > before) out->back().full = true;
            return k;
        }
        if (w == "#" || w == "@") {
            *timed = true;
            return stmt(is(i + 1, "*") ? i + 2 : past(i + 1), out, timed);
        }
        if (w == "wait") {
            *timed = true;
            return stmt(past(i + 1), out, timed);
        }
        RtlStmt s;
        s.line = t[i].line, s.col = t[i].col;
        if (w == "if") {
            s.kind = RtlStmt::Kind::kIf;
            size_t k = i;
            while (is(k, "if")) {
                RtlArm arm;
                const size_t close = opens(k + 1) ? std::min(hdl_skip_group(t, k + 1), stop) : k + 1;
                arm.when.push_back(expr(k + 2, close));
                k = stmt(close + 1, &arm.body, timed);
                s.arms.push_back(std::move(arm));
                if (!is(k, "else")) break;
                ++k;
                if (is(k, "if")) continue;
                RtlArm last;
                k = stmt(k, &last.body, timed);
                s.arms.push_back(std::move(last));
                break;
            }
            out->push_back(std::move(s));
            return k;
        }
        if (w == "case" || w == "casez" || w == "casex") {
            s.kind = RtlStmt::Kind::kCase, s.mark = w;
            size_t k = past(i + 1);
            s.reads.push_back(expr(i + 2, k - 1));
            if (is(k, "inside")) ++k;
            while (k < stop && !is(k, "endcase")) {
                RtlArm arm;
                if (is(k, "default")) {
                    ++k;
                    if (is(k, ":")) ++k;
                    s.full = true;
                } else {
                    size_t from = k;
                    while (k < stop && !is(k, "endcase")) {
                        const bool ends = is(k, ":") && !is(k + 1, ":") && !is(k - 1, ":");
                        if (ends || is(k, ",")) {
                            arm.when.push_back(expr(from, k));
                            from = k + 1;
                        }
                        if (ends) break;
                        k = past(k);
                    }
                    ++k;
                }
                const size_t was = k;
                k = stmt(k, &arm.body, timed);
                if (k == was) ++k;
                s.arms.push_back(std::move(arm));
            }
            out->push_back(std::move(s));
            return k + 1;
        }
        if (w == "for" || w == "while" || w == "repeat" || w == "foreach" || w == "forever" || w == "do") {
            s.kind = RtlStmt::Kind::kLoop;
            RtlArm arm;
            size_t k = i + 1;
            if (is(k, "(")) {
                const size_t close = std::min(hdl_skip_group(t, k), stop);
                if (w == "for") {  // (its first assignment before it, the last one in it)
                    const size_t a = to(k + 1, ";"), b = to(a + 1, ";");
                    Reader head = *this;
                    head.stop = std::min(a + 1, stop);
                    head.stmt(k + 1, out, timed);
                    if (a < close && b <= close) s.reads.push_back(expr(a + 1, b));
                    over(k + 1, a, b, close, &s.over);
                } else if (w != "foreach") {
                    s.reads.push_back(expr(k + 1, close));
                }
                k = close + 1;
            }
            k = stmt(k, &arm.body, timed);
            if (w == "do" && is(k, "while")) k = to(k, ";") + 1;
            s.arms.push_back(std::move(arm));
            out->push_back(std::move(s));
            return k;
        }
        if (w == "assert" || w == "assume" || w == "cover") {  // (assert (x) else $error(...);)
            size_t k = i + 1;
            while (k < stop && !opens(k) && !is(k, ";")) ++k;
            k = past(k);
            std::vector<RtlStmt> unused;
            bool any = false;
            if (!is(k, "else")) k = stmt(k, &unused, &any);
            if (is(k, "else")) k = stmt(k + 1, &unused, &any);
            return k;
        }
        // To its ;: an assignment, a variable of the block's own, a call.
        size_t end = i, op = 0;
        for (; end < stop && !is(end, ";") && !is(end, "end") && !is(end, "endcase"); end = past(end))
            if (!op && is(end, "=") && end > i && !(is(end + 1, "=") && t[end + 1].off == t[end].end)) op = end;
        const size_t after = is(end, ";") ? end + 1 : std::max(end, i + 1);
        s.at_once = true;
        size_t left = op;
        if (op && op > i + 1 && t[op - 1].end == t[op].off && t[op - 1].text.size() == 1 && std::string_view("<+-*/%&|^>").find(t[op - 1].text[0]) != std::string_view::npos) {
            left = op - 1;
            if (is(left, "<")) s.at_once = false;
            while (left > i + 1 && (is(left - 1, "<") || is(left - 1, ">")) && t[left - 1].end == t[left].off) --left, s.at_once = true;  // (<<=)
        }
        if (left != op && s.at_once)
            for (size_t k = left; k < op; ++k) s.mark += t[k].text;
        if (!op) {
            if (i + 1 < end && (is(i + 1, "+") || is(i + 1, "-"))) return after;  // (i++)
            if (w == "return" && i + 1 < end) {
                s.kind = RtlStmt::Kind::kReturn;
                s.reads.push_back(expr(i + 1, end));
                out->push_back(std::move(s));
                return after;
            }
            if (!t[i].ident || verilog_keyword(w)) return after;
            s.kind = RtlStmt::Kind::kCall;
            s.reads.push_back(expr(i, end));
            out->push_back(std::move(s));
            return after;
        }
        if (is(i, "{")) {
            s.targets = items(i);
        } else if (t[i].ident && !verilog_keyword(w)) {
            size_t k = i;
            RtlExpr target = primary(k, left);
            if (k < left) return after;  // (state_t x = y;: the block's own)
            s.targets.push_back(std::move(target));
        } else {
            if (!function || !t[left - 1].ident) return after;  // (int i = 0;)
            size_t k = left - 1;
            s.targets.push_back(primary(k, left));
        }
        size_t from = op + 1;
        if (is(from, "#")) from = past(from + 1);  // (q <= #1 d)
        s.reads.push_back(expr(from, end));
        if (left != op && s.at_once) s.reads.push_back(s.targets.front());  // (x += y)
        out->push_back(std::move(s));
        return after;
    }

    size_t process(size_t i, RtlProcess* p) const {
        const std::string& w = t[i].text;
        p->line = t[i].line, p->col = t[i].col;
        size_t k = i + 1;
        if (w == "always_comb" || w == "always_latch") {
            p->list = RtlProcess::List::kAll;
        } else if (is(k, "@") && (is(k + 1, "*") || (is(k + 1, "(") && is(k + 2, "*")))) {
            p->list = RtlProcess::List::kAll;
            k = is(k + 1, "*") ? k + 2 : past(k + 1);
        } else if (is(k, "@")) {
            p->list = RtlProcess::List::kGiven;
            const bool group = is(k + 1, "(");
            const size_t close = group ? std::min(hdl_skip_group(t, k + 1), stop) : k + 2;
            size_t from = group ? k + 2 : k + 1;
            for (size_t q = from; q <= close; q = q == close ? q + 1 : past(q)) {
                if (q != close && !is(q, ",") && !is(q, "or")) continue;
                RtlEvent ev;
                if (is(from, "posedge") || is(from, "negedge")) ev.edge = is(from, "posedge") ? RtlEvent::Edge::kRising : RtlEvent::Edge::kFalling, ++from;
                size_t end = from;
                while (end < q && !is(end, "iff")) end = past(end);
                if (end > from) ev.on = expr(from, end), p->events.push_back(std::move(ev));
                from = q + 1;
            }
            k = group ? close + 1 : k + 2;
        } else {
            p->timed = true;  // (always #5 clk = ~clk;)
        }
        return stmt(k, &p->body, &p->timed);
    }
};

bool net_word(std::string_view w) { return w == "wire" || w == "tri" || w == "wand" || w == "wor"; }
bool type_word(std::string_view w) {
    return w == "logic" || w == "reg" || w == "bit" || w == "var" || w == "signed" || w == "unsigned" || w == "byte" || w == "int" || w == "integer" || w == "shortint" ||
           w == "longint" || w == "real" || w == "time" || net_word(w);
}
bool number_word(std::string_view w) { return w == "byte" || w == "int" || w == "integer" || w == "shortint" || w == "longint" || w == "real" || w == "time"; }

// The blocks that hold no logic of the module's own: past the one at i, or i where none starts there.
size_t past_block(const std::vector<Tok>& t, size_t i, size_t stop) {
    static constexpr std::pair<std::string_view, std::string_view> kBlocks[] = {
        {"function", "endfunction"}, {"task", "endtask"}, {"class", "endclass"}, {"property", "endproperty"}, {"sequence", "endsequence"},
        {"covergroup", "endgroup"}, {"specify", "endspecify"}, {"clocking", "endclocking"}};
    for (const auto& [open, close] : kBlocks) {
        if (t[i].text != open) continue;
        if (i > 0 && (t[i - 1].text == "import" || t[i - 1].text == "export" || t[i - 1].text == "extern" || t[i - 1].text == "assert" || t[i - 1].text == "assume" ||
                      t[i - 1].text == "cover" || t[i - 1].text == "default"))
            return i;
        size_t k = i + 1;
        while (k < stop && t[k].text != close) ++k;
        return k < stop ? k + 1 : i;
    }
    return i;
}

// A range as written, without its brackets: "W-1:0".
std::string range_text(const Reader& r, size_t open) {
    std::string out;
    for (size_t k = open + 1; k + 1 < r.past(open); ++k) out += r.t[k].text;
    return out;
}

// A declaration's names from t[k], after its type: each with its own ranges
// (`packed` before the names, written as `width`), a net's value an assignment. Where it ends.
size_t declared(const Reader& r, size_t k, u32 packed, const RtlWidth& width, bool header, bool input, Names* names, RtlModule* m, std::vector<std::pair<size_t, std::pair<size_t, size_t>>>* values) {
    const std::vector<Tok>& t = r.t;
    while (k < r.stop && t[k].ident && !verilog_keyword(t[k].text)) {
        const size_t name = k++;
        u32 dims = packed;
        RtlWidth own = width;
        while (r.is(k, "[")) ++dims, own.array.push_back(range_text(r, k)), k = r.past(k);
        names->dims.try_emplace(t[name].text, dims);
        if (RtlWidth& w = m->widths.try_emplace(t[name].text, own).first->second; w.type.empty() && w.packed.empty()) w = std::move(own);  // (output q; reg [3:0] q;)
        if (input) m->inputs.insert(t[name].text);
        if (r.is(k, "=")) {
            const size_t from = k + 1;
            while (k < r.stop && !r.is(k, ",") && !r.is(k, ";") && !r.is(k, ")")) k = r.past(k);
            if (values) values->push_back({name, {from, k}});
        }
        if (!r.is(k, ",")) break;
        if (header && k + 2 < r.stop && t[k + 1].ident && t[k + 2].ident) break;  // (the next port has a type of its own)
        ++k;
    }
    return k;
}

RtlWidth type_at(const Reader& r, size_t* at);

// Another declaration of a name: its width, or "?" where they differ.
void local_width(std::map<std::string, RtlWidth>* to, const std::string& name, const RtlWidth& w) {
    const auto [it, fresh] = to->try_emplace(name, w);
    if (!fresh && (it->second.type != w.type || it->second.packed != w.packed || it->second.array != w.array)) it->second = {"?", {}, {}, {}};
}

// The constants declared from t[k], after `localparam` or `parameter`: each
// with the type before it (or the one before it in the list's), and its
// value's tokens [from, to).
template <class F>
void constants_at(const Reader& r, size_t k, F each) {
    RtlWidth width;
    bool typed = true;  // (a type may stand here)
    while (k < r.stop && !r.is(k, ";") && !r.is(k, ")")) {
        if (r.is(k, "parameter") || r.is(k, "localparam")) {
            ++k, width = {}, typed = true;
            continue;
        }
        if (r.is(k, "type")) return;  // (a type's own parameter)
        if (typed && !(r.t[k].ident && (r.is(k + 1, "=") || r.is(k + 1, ",")))) width = type_at(r, &k);
        typed = false;
        if (k >= r.stop || !r.t[k].ident) return;
        const size_t name = k++;
        RtlWidth own = width;
        while (r.is(k, "[")) own.array.push_back(range_text(r, k)), k = r.past(k);
        const size_t from = r.is(k, "=") ? k + 1 : k;
        while (k < r.stop && !r.is(k, ",") && !r.is(k, ";") && !r.is(k, ")")) k = r.past(k);
        each(name, own, std::min(from, k), k);
        if (r.is(k, ",")) ++k, typed = k + 1 < r.stop && !r.is(k + 1, "=");
    }
}

// The variables blocks and subprograms declare for themselves, in [k, end).
void locals_in(const Reader& r, size_t k, size_t end, std::map<std::string, RtlWidth>* to) {
    for (; k < end; ++k) {
        if (!type_word(r.t[k].text) || r.t[k].text == "signed" || r.t[k].text == "unsigned") continue;
        const RtlWidth w = type_at(r, &k);
        while (k < end && r.t[k].ident && !verilog_keyword(r.t[k].text)) {
            const std::string& name = r.t[k++].text;
            RtlWidth own = w;
            while (r.is(k, "[")) own.array.push_back(range_text(r, k)), k = r.past(k);
            if (!r.is(k, "(")) local_width(to, name, own);  // (a function's own name)
            while (k < end && r.is(k, "=")) while (k < end && !r.is(k, ",") && !r.is(k, ";") && !r.is(k, ")")) k = r.past(k);
            if (!r.is(k, ",") || (k + 2 < end && r.t[k + 1].ident && r.t[k + 2].ident)) break;
            ++k;
        }
        --k;
    }
}

// The function whose word is at i, `past` after its end.
void function_at(const Reader& all, size_t i, size_t past, std::map<std::string, RtlFunction>* to) {
    Reader r = all;
    r.function = true, r.stop = past - 1;  // (endfunction)
    const std::vector<Tok>& t = r.t;
    RtlFunction f;
    size_t k = i + 1;
    while (r.is(k, "automatic") || r.is(k, "static")) ++k;
    if (!(t[k].ident && !type_word(t[k].text) && (r.is(k + 1, "(") || r.is(k + 1, ";")))) f.gives = type_at(r, &k);
    if (k >= r.stop || !t[k].ident) return;
    const std::string name = t[k++].text;
    // Its arguments, in its ( ) or each `input` with a ; after it.
    const auto takes = [&](size_t q, size_t end) {
        RtlWidth w;
        while (q < end) {
            bool typed = false;
            while (q < end && (r.is(q, "input") || r.is(q, "output") || r.is(q, "ref") || r.is(q, "const") || r.is(q, "var"))) ++q, w = {}, typed = true;
            if (q < end && !(t[q].ident && !type_word(t[q].text) && (q + 1 >= end || r.is(q + 1, ",") || r.is(q + 1, "[")))) w = type_at(r, &q), typed = true;
            (void)typed;
            if (q >= end || !t[q].ident) return;
            RtlWidth own = w;
            const std::string& arg = t[q++].text;
            while (r.is(q, "[")) own.array.push_back(range_text(r, q)), q = r.past(q);
            f.takes.emplace_back(arg, std::move(own));
            while (q < end && !r.is(q, ",")) q = r.past(q);
            ++q;
        }
    };
    if (r.is(k, "(")) takes(k + 1, hdl_skip_group(t, k)), k = r.past(k);
    if (r.is(k, ";")) ++k;
    locals_in(r, k, r.stop, &f.locals);
    bool timed = false;
    while (k < r.stop) {
        if (r.is(k, "input")) {
            const size_t end = r.to(k, ";");
            takes(k, end);
            k = end + 1;
            continue;
        }
        k = std::max(r.stmt(k, &f.body, &timed), k + 1);
    }
    rtl_join_ifs(&f.body);
    for (const auto& [arg, w] : f.takes) f.locals.erase(arg);
    if (!timed) to->try_emplace(name, std::move(f));
}

RtlModule module_at(const std::vector<Tok>& t, size_t name, size_t stop) {
    RtlModule m;
    m.name = t[name].text;
    Names names;
    const Reader r{t, names, stop};
    std::vector<std::pair<size_t, std::pair<size_t, size_t>>> nets, starts;  // (wire a = b;: its name, its value; reg a = b;)
    // Its names first, wherever they are declared.
    size_t header = name + 1;
    while (header < stop && !r.is(header, ";")) header = r.past(header);
    bool start = false;  // (a statement may start here)
    for (size_t i = name + 1; i < stop; ++i) {
        if (const size_t past = past_block(t, i, stop); past != i) {
            if (t[i].text == "function" || t[i].text == "task") locals_in(r, i + 1, past, &m.locals);
            i = past - 1, start = true;
            continue;
        }
        const std::string& w = t[i].text;
        const bool was_start = std::exchange(start, w == ";" || w == "begin" || w == "end" || w == "generate" || w == "else");
        if (w == "initial" || w == "final" || w.starts_with("always")) {  // (its own variables are not the module's)
            size_t k = i + 1;
            std::vector<RtlStmt> unused;
            bool timed = false;
            if (r.is(k, "@")) k = r.is(k + 1, "*") ? k + 2 : r.past(k + 1);
            const size_t past = std::max(r.stmt(k, &unused, &timed), i + 1);
            locals_in(r, k, std::min(past, stop), &m.locals);
            i = past - 1, start = true;
            continue;
        }
        if (w == "parameter" || w == "localparam") {
            if (i == 0 || t[i - 1].text != ",")
                constants_at(r, i, [&](size_t n, const RtlWidth& own, size_t from, size_t to) {
                    local_width(&m.locals, t[n].text, own);
                    if (from < to) m.values.try_emplace(t[n].text, r.text(from, to));
                });
            for (size_t k = i + 1; k < stop && !r.is(k, ";") && !r.is(k, ")"); k = r.past(k))
                if (t[k].ident && !verilog_keyword(t[k].text) && (r.is(k + 1, "=") || r.is(k + 1, "[") || r.is(k + 1, ","))) names.consts.insert(t[k].text);
            continue;
        }
        if (w == "genvar") {
            for (size_t k = i + 1; k < stop && !r.is(k, ";") && !r.is(k, "="); ++k)
                if (t[k].ident) names.consts.insert(t[k].text);
            continue;
        }
        if (w == "enum" || w == "struct" || w == "union") {
            const bool type = i > 0 && t[i - 1].text == "typedef";
            size_t k = i + 1;
            while (k < stop && !r.is(k, "{") && !r.is(k, ";")) k = r.past(k);
            if (!r.is(k, "{")) continue;
            const size_t close = hdl_skip_group(t, k);
            if (w == "enum")
                for (size_t q = k + 1; q < close; q = r.past(q))
                    if (t[q].ident && (r.is(q - 1, "{") || r.is(q - 1, ","))) names.consts.insert(t[q].text);
            k = i;
            const RtlWidth own = type_at(r, &k);
            if (!type) k = declared(r, k, 1, own, false, false, &names, &m, &starts);
            else k = r.to(k, ";");
            i = k - 1;
            continue;
        }
        if (w == "typedef") continue;
        const bool port = w == "input" || w == "output" || w == "inout";
        if (port || type_word(w)) {
            size_t k = i;
            bool net = false, number = false;
            RtlWidth width;
            if (port) ++k;
            while (k < stop && type_word(t[k].text)) {
                net |= net_word(t[k].text);
                if (number_word(t[k].text)) number = true, width.type = t[k].text;
                ++k;
            }
            if (net && r.is(k, "#")) k = r.past(k + 1);  // (wire #1 a = b;)
            u32 packed = number ? 1 : 0;
            if (r.is(k, "enum") || r.is(k, "struct")) {
                i = k - 1;
                continue;
            }
            if (k + 1 < stop && t[k].ident && !verilog_keyword(t[k].text) && (t[k + 1].ident || r.is(k + 1, "["))) {  // (input state_t s, input pkg::t s)
                size_t q = k + 1;
                while (r.is(q, "[")) q = r.past(q);
                if (q < stop && t[q].ident && !verilog_keyword(t[q].text)) width.type = t[k].text, k = q, packed = 1;
            } else if (k + 4 < stop && r.is(k + 1, ":") && r.is(k + 2, ":")) {
                width.type = t[k + 3].text;
                k += 4, packed = 1;
            }
            while (r.is(k, "[")) ++packed, width.packed.push_back(range_text(r, k)), k = r.past(k);
            k = declared(r, k, packed, width, i < header, w == "input", &names, &m, net ? &nets : &starts);
            i = std::max(k, i + 1) - 1;
            continue;
        }
        if (!was_start || !t[i].ident || verilog_keyword(w)) continue;
        // state_t state, next; pkg::state_t s;
        size_t k = i;
        if (k + 3 < stop && r.is(k + 1, ":") && r.is(k + 2, ":")) k += 3;
        const std::string& type = t[k++].text;
        RtlWidth own{type, {}, {}, {}};
        while (r.is(k, "[")) own.packed.push_back(range_text(r, k)), k = r.past(k);
        if (k + 1 < stop && t[k].ident && !verilog_keyword(t[k].text) && (r.is(k + 1, ";") || r.is(k + 1, ",") || r.is(k + 1, "=") || r.is(k + 1, "[")))
            i = declared(r, k, 1, own, false, false, &names, &m, &starts) - 1;
    }
    for (const auto& [n, d] : names.dims) m.signals.emplace(n, d > 0);
    // Then what it does.
    for (const auto& [at, value] : nets) {
        size_t k = at;
        RtlAssign a;
        a.target = r.primary(k, at + 1);
        a.value = r.expr(value.first, value.second);
        m.assigns.push_back(std::move(a));
    }
    for (const auto& [at, value] : starts) m.starts.try_emplace(t[at].text, r.expr(value.first, value.second));
    for (size_t i = header; i < stop; ++i) {
        if (const size_t past = past_block(t, i, stop); past != i) {
            if (t[i].text == "function") function_at(r, i, past, &m.functions);
            i = past - 1;
            continue;
        }
        const std::string& w = t[i].text;
        if (w == "initial" || w == "final") {
            std::vector<RtlStmt> unused;
            bool timed = false;
            i = std::max(r.stmt(i + 1, &unused, &timed), i + 1) - 1;
            for (const RtlStmt& s : unused)
                if (s.kind == RtlStmt::Kind::kAssign && s.targets.size() == 1 && s.targets[0].op == Op::kSignal && s.targets[0].part.empty() && !s.reads.empty() && !rtl_reads_signal(s.reads[0]))
                    m.starts.try_emplace(s.targets[0].path, s.reads[0]);
        } else if (w == "always" || w == "always_comb" || w == "always_ff" || w == "always_latch") {
            RtlProcess p;
            i = std::max(r.process(i, &p), i + 1) - 1;
            rtl_join_ifs(&p.body);
            m.processes.push_back(std::move(p));
        } else if (w == "assign") {
            size_t k = i + 1;
            if (r.is(k, "#")) k = r.past(k + 1);
            while (k < stop && !r.is(k, ";")) {
                size_t eq = k, end = k;
                while (eq < stop && !r.is(eq, "=") && !r.is(eq, ";")) eq = r.past(eq);
                end = eq;
                while (end < stop && !r.is(end, ",") && !r.is(end, ";")) end = r.past(end);
                if (r.is(eq, "=")) {
                    RtlAssign a;
                    size_t q = k;
                    a.target = r.primary(q, eq);
                    a.value = r.expr(eq + 1, end);
                    m.assigns.push_back(std::move(a));
                }
                k = r.is(end, ",") ? end + 1 : end;
            }
            i = k;
        }
    }
    return m;
}

// A type as a typedef or a struct's field writes it, from t[k]: a type
// word or a name with its ranges, an enum's base, a struct's fields. *k: past it.
RtlWidth type_at(const Reader& r, size_t* at) {
    const std::vector<Tok>& t = r.t;
    size_t k = *at;
    RtlWidth w;
    if (r.is(k, "enum") || r.is(k, "struct") || r.is(k, "union")) {
        const std::string what = t[k++].text;
        size_t open = k;
        while (open < r.stop && !r.is(open, "{") && !r.is(open, ";")) open = r.past(open);
        if (what == "enum") {
            if (open > k) w = type_at(r, &k);
            else w.type = "int";
        } else if (r.is(open, "{")) {
            w.either = what == "union";
            for (size_t q = k; q < open; ++q) w.side_by_side |= r.is(q, "packed");
            const size_t close = hdl_skip_group(t, open);
            for (size_t q = open + 1; q < close;) {
                const RtlWidth field = type_at(r, &q);
                while (q < close && t[q].ident) {
                    RtlWidth f = field;
                    f.name = t[q++].text;
                    while (r.is(q, "[")) f.array.push_back(range_text(r, q)), q = r.past(q);
                    w.fields.push_back(std::move(f));
                    if (!r.is(q, ",")) break;
                    ++q;
                }
                q = r.to(q, ";") + 1;
            }
        } else {
            w.type = what;
        }
        k = r.is(open, "{") ? r.past(open) : open;
        while (r.is(k, "[")) w.packed.push_back(range_text(r, k)), k = r.past(k);
        *at = k;
        return w;
    }
    while (k < r.stop && type_word(t[k].text)) {
        if (number_word(t[k].text)) w.type = t[k].text;
        ++k;
    }
    if (k == *at && k < r.stop && t[k].ident) {
        while (r.is(k + 1, ":") && r.is(k + 2, ":")) k += 3;  // (pkg::state_t)
        w.type = t[k++].text;
    }
    while (r.is(k, "[")) w.packed.push_back(range_text(r, k)), k = r.past(k);
    *at = std::max(k, *at + 1);
    return w;
}

RtlExpr verilog_expr(const RtlModule& m, std::string_view text) {
    const std::vector<Tok> t = verilog_tokens(text);
    Names names;
    for (const auto& [n, wide] : m.signals) names.dims.emplace(n, wide ? 1 : 0);
    return Reader{t, names, t.size()}.expr(0, t.size());
}

}  // namespace

void verilog_defines(std::string_view text, std::map<std::string, std::string, std::less<>>* out) {
    for (size_t at = text.find("`define"); at != std::string_view::npos; at = text.find("`define", at + 1)) {
        const size_t line = text.rfind('\n', at) + 1;
        if (text.substr(line, at - line).find("//") != std::string_view::npos) continue;
        size_t k = at + 7;
        while (k < text.size() && (text[k] == ' ' || text[k] == '\t')) ++k;
        const size_t name = k;
        while (k < text.size() && (std::isalnum(static_cast<unsigned char>(text[k])) || text[k] == '_')) ++k;
        if (k == name || k >= text.size() || text[k] == '(') continue;
        std::string_view body = text.substr(k, std::min(text.find('\n', k), text.size()) - k);
        body = body.substr(0, std::min(body.find("//"), body.find("/*")));
        while (!body.empty() && std::isspace(static_cast<unsigned char>(body.front()))) body.remove_prefix(1);
        while (!body.empty() && std::isspace(static_cast<unsigned char>(body.back()))) body.remove_suffix(1);
        if (body.empty() || body.back() == '\\') continue;
        (*out)[std::string(text.substr(name, k - name))] = std::string(body);
    }
}

std::string verilog_expanded(std::string_view text, const std::map<std::string, std::string, std::less<>>& defines) {
    std::string out(text);
    if (defines.empty()) return out;
    for (int deep = 0; deep < 8; ++deep) {
        std::string next;
        size_t from = 0;
        for (size_t at = out.find('`'); at != std::string::npos; at = out.find('`', at + 1)) {
            size_t end = at + 1;
            while (end < out.size() && (std::isalnum(static_cast<unsigned char>(out[end])) || out[end] == '_')) ++end;
            const auto d = defines.find(std::string_view(out).substr(at + 1, end - at - 1));
            if (d == defines.end()) continue;
            next.append(out, from, at - from);
            next += d->second;
            from = end;
        }
        if (!from || next.size() > text.size() * 4 + 4096) break;
        out = next + out.substr(from);
    }
    return out;
}

RtlFile rtl_read_verilog(std::string_view text) {
    RtlFile f;
    f.list_all = "always @*";
    f.clocked = "block";
    f.expr = verilog_expr;
    const std::vector<Tok> t = verilog_tokens(text);
    const Names none;
    const Reader r{t, none, t.size()};
    for (size_t i = 0; i + 1 < t.size(); ++i) {
        if (t[i].text != "typedef" || r.is(i + 1, "class")) continue;
        size_t k = i + 1;
        RtlWidth w = type_at(r, &k);
        if (k >= t.size() || !t[k].ident) continue;
        for (size_t q = k + 1; r.is(q, "["); q = r.past(q)) w.array.push_back(range_text(r, q));
        f.types.try_emplace(t[k].text, std::move(w));
    }
    for (size_t i = 0; i + 1 < t.size(); ++i) {
        if (t[i].text != "module" && t[i].text != "macromodule") continue;
        size_t name = i + 1;
        if (t[name].text == "automatic" || t[name].text == "static") ++name;
        if (name >= t.size() || !t[name].ident) continue;
        size_t stop = name + 1;
        while (stop < t.size() && t[stop].text != "endmodule") ++stop;
        f.modules.push_back(module_at(t, name, stop));
        i = stop;
    }
    for (size_t i = 0; i + 1 < t.size(); ++i) {  // (the packages', and those outside any module)
        if (t[i].text == "module" || t[i].text == "macromodule" || t[i].text == "interface" || t[i].text == "class" || t[i].text == "program") {
            const std::string end = "end" + (t[i].text == "macromodule" ? "module" : t[i].text);
            size_t k = i + 1;
            while (k < t.size() && t[k].text != end) ++k;
            if (k < t.size()) i = k;
            continue;
        }
        if (const size_t past = past_block(t, i, t.size()); past != i) {
            if (t[i].text == "function") function_at(r, i, past, &f.functions);
            i = past - 1;
            continue;
        }
        if (t[i].text == "enum" && i > 0 && t[i - 1].text == "typedef") {  // (its names: each its value, or one more than the last's)
            size_t open = i + 1;
            while (open < t.size() && !r.is(open, "{") && !r.is(open, ";")) open = r.past(open);
            const size_t close = r.is(open, "{") ? hdl_skip_group(t, open) : t.size();
            if (close + 1 >= t.size() || !t[close + 1].ident) continue;
            std::string value;
            u64 after = 0;
            for (size_t k = open + 1; k < close; ++k) {
                const size_t name = k;
                while (k < close && !r.is(k, ",") && !r.is(k, "=")) k = r.past(k);
                if (r.is(k, "=")) {
                    const size_t from = k + 1;
                    while (k < close && !r.is(k, ",")) k = r.past(k);
                    if (k > from) value = hdl_text_of(text, t, from, k - 1), after = 0;
                }
                if (r.is(name + 1, "[")) break;  // (A[3]: three of them, which nobody writes)
                f.constants.try_emplace(t[name].text, RtlConst{{t[close + 1].text, {}, {}, {}}, value.empty() ? std::to_string(after) : after ? "(" + value + ") + " + std::to_string(after) : value});
                ++after;
            }
            i = close;
            continue;
        }
        if (t[i].text != "parameter" && t[i].text != "localparam") continue;
        constants_at(r, i, [&](size_t n, const RtlWidth& own, size_t from, size_t to) {
            if (from < to) f.constants.try_emplace(t[n].text, RtlConst{own, hdl_text_of(text, t, from, to - 1)});
        });
    }
    return f;
}

}  // namespace blit

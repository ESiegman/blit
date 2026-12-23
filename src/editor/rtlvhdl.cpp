// VHDL read into rtlmodel.hpp's processes and assignments: an
// architecture's processes and concurrent assignments, those in its blocks
// and generates too. The names it uses are its entity's and its own, from
// the index (hdlindex.hpp). Subprograms are passed over.
#include <algorithm>
#include <cctype>

#include "hdlindex.hpp"
#include "hdltokens.hpp"
#include "rtlmodel.hpp"

namespace blit {

namespace {

using Tok = HdlTok;
using Op = RtlExpr::Op;

struct Names {
    std::map<std::string, u32> dims;  // a signal's ranges: 0 a bit, 1 a vector (or any type of more than a bit)
    std::set<std::string> consts;     // generics, constants, enumerations' values
    std::set<std::string> own;        // the process's variables and loops' parameters, which hide a signal of the name
};

struct Reader {
    const std::vector<Tok>& t;
    Names names;
    size_t stop;

    bool is(size_t i, std::string_view w) const { return i < stop && t[i].low == w; }
    size_t past(size_t i) const { return is(i, "(") ? std::min(hdl_skip_group(t, i), stop - 1) + 1 : i + 1; }
    size_t semi(size_t i) const { return vhdl_to_semi(t, i, stop); }
    // The first of these words from i, outside parentheses, before `end` (else `end`).
    size_t find(size_t i, size_t end, std::initializer_list<std::string_view> words) const {
        for (; i < end; i = past(i))
            for (std::string_view w : words)
                if (is(i, w)) return i;
        return end;
    }

    // ------------------------------------------------------ expressions

    // A value as an assignment writes it: a when c else b.
    RtlExpr value(size_t i, size_t end) const {
        end = std::min(end, stop);
        size_t k = i;
        RtlExpr a = expr(k, end);
        if (k >= end || !is(k, "when")) return rest(std::move(a), k, end);
        ++k;
        RtlExpr c = expr(k, end);
        RtlExpr b;
        if (is(k, "else")) b = value(k + 1, end);
        std::vector<RtlExpr> kids;
        kids.push_back(std::move(c)), kids.push_back(std::move(a)), kids.push_back(std::move(b));
        return rtl_make(Op::kChoose, std::move(kids));
    }

    // One expression, all of [i, end).
    RtlExpr whole(size_t i, size_t end) const {
        end = std::min(end, stop);
        size_t k = i;
        RtlExpr a = expr(k, end);
        return rest(std::move(a), k, end);
    }

    // (What is left after an expression, not understood: read, and no more known.)
    RtlExpr rest(RtlExpr a, size_t k, size_t end) const {
        if (k >= end) return a;
        std::vector<RtlExpr> kids;
        kids.push_back(std::move(a));
        while (k < end) {
            const size_t was = k;
            kids.push_back(expr(k, end));
            if (k == was) ++k;
        }
        return rtl_make(Op::kUnknown, std::move(kids));
    }

    int operator_at(size_t k) const {
        const std::string& w = t[k].low;
        if (w == "and" || w == "or" || w == "nand" || w == "nor" || w == "xor" || w == "xnor") return 1;
        if (w == "=" || w == "/=" || w == "<" || w == ">" || w == "<=" || w == ">=" || w == "?=") return 2;
        if (w == "sll" || w == "srl" || w == "sla" || w == "sra" || w == "rol" || w == "ror") return 3;
        if (w == "+" || w == "-" || w == "&") return 4;
        if (w == "*" || w == "/" || w == "mod" || w == "rem") return 5;
        return w == "**" ? 6 : 0;
    }

    // An operator as rtlmodel.hpp marks it.
    static std::string mark_of(std::string_view op) {
        static constexpr std::pair<std::string_view, std::string_view> kMarks[] = {{"and", "&"}, {"nand", "&"}, {"or", "|"}, {"nor", "|"}, {"xor", "^"}, {"xnor", "~^"}, {"sll", "<<"}, {"srl", ">>"}, {"mod", "%"}, {"rem", "%"}};
        for (const auto& [word, mark] : kMarks)
            if (op == word) return std::string(mark);
        return std::string(op);
    }

    RtlExpr expr(size_t& k, size_t end, int least = 0) const {
        RtlExpr a = unary(k, end);
        while (k < end) {
            const int p = operator_at(k);
            if (!p || p <= least) break;
            const std::string op = t[k].low;
            ++k;
            RtlExpr b = expr(k, end, p);
            if (op == "=" || op == "/=") {
                a = rtl_equal(std::move(a), std::move(b), op == "=");
                continue;
            }
            // clk'event and clk = '1': an edge, and which.
            if (op == "and" && (a.op == Op::kEdge || b.op == Op::kEdge)) {
                RtlExpr& edge = a.op == Op::kEdge ? a : b;
                const RtlExpr& level = a.op == Op::kEdge ? b : a;
                const RtlExpr& bit = level.op == Op::kNot ? level.kids[0] : level;
                if (bit.op == Op::kSignal && bit.path == edge.kids[0].path && bit.part == edge.kids[0].part) {
                    edge.rising = level.op != Op::kNot;
                    a = RtlExpr(edge);
                    continue;
                }
            }
            const Op what = op == "and" || op == "nand" ? Op::kAnd : op == "or" || op == "nor" ? Op::kOr : op == "&" ? Op::kJoin : Op::kOther;
            std::vector<RtlExpr> kids;
            kids.push_back(std::move(a)), kids.push_back(std::move(b));
            a = rtl_make(what, std::move(kids));
            if (what != Op::kJoin) a.mark = mark_of(op);
            if (op == "nand" || op == "nor") {
                std::vector<RtlExpr> one;
                one.push_back(std::move(a));
                a = rtl_make(Op::kNot, std::move(one));
                a.mark = "~";
            }
        }
        return a;
    }

    RtlExpr unary(size_t& k, size_t end) const {
        if (k >= end) return {};
        const std::string& w = t[k].low;
        if (w == "not") {
            ++k;
            std::vector<RtlExpr> kids;
            kids.push_back(unary(k, end));
            RtlExpr e = rtl_make(Op::kNot, std::move(kids));
            e.mark = "~";
            return e;
        }
        if (w == "+" || w == "-" || w == "abs" || operator_at(k) == 1) {  // (and v: a vector's bits, all of them)
            const std::string mark = "1" + (w == "nand" ? "~&" : w == "nor" ? "~|" : mark_of(w));
            ++k;
            std::vector<RtlExpr> kids;
            kids.push_back(unary(k, end));
            RtlExpr e = rtl_make(Op::kOther, std::move(kids));
            e.mark = mark;
            return e;
        }
        if (w == "??") return unary(++k, end);
        return primary(k, end);
    }

    // A list's items in ( ), each without the name it is given to (valid => v).
    // `names`: those names.
    std::vector<RtlExpr> items(size_t open, size_t end, std::vector<std::string>* names_given = nullptr) const {
        std::vector<RtlExpr> out;
        const size_t close = std::min(hdl_skip_group(t, open), end);
        size_t from = open + 1;
        for (size_t k = open + 1; k <= close; k = k == close ? k + 1 : past(k)) {
            if (k != close && !is(k, ",")) continue;
            const size_t arrow = find(from, k, {"=>"});
            const size_t first = arrow < k ? arrow + 1 : from;
            if (first < k) out.push_back(value(first, k));
            if (first < k && names_given) names_given->push_back(first > from ? text(from, arrow) : std::string());
            from = k + 1;
        }
        return out;
    }

    RtlExpr primary(size_t& k, size_t end) const {
        RtlExpr e;
        if (k >= end) return e;
        const Tok& a = t[k];
        e.line = a.line, e.col = a.col, e.shown = a.text;
        const char c = a.text[0];
        if (c == '\'' || c == '"' || std::isdigit(static_cast<unsigned char>(c)) || (a.text.back() == '"' && a.text.size() > 1) || a.low == "true" || a.low == "false") {
            ++k;
            e.op = Op::kConst;
            e.one = a.text == "'1'" || a.low == "true" || a.text == "'H'";
            e.bit = e.one || a.text == "'0'" || a.low == "false" || a.text == "'L'";
            if (k < end && t[k].ident && std::isdigit(static_cast<unsigned char>(c)) && !operator_at(k) && !vhdl_reserved(t[k].low)) ++k;  // (10 ns)
            return e;
        }
        if (is(k, "(")) {
            std::vector<RtlExpr> in = items(k, end, &e.names);
            const bool aggregate = in.size() != 1 || find(k + 1, std::min(hdl_skip_group(t, k), end), {"=>"}) < std::min(hdl_skip_group(t, k), end);
            k = past(k);
            if (!aggregate) return RtlExpr(in[0]);
            e.kids = std::move(in), e.mark = "each";
            return e;
        }
        if (!a.ident || vhdl_reserved(a.low)) return e;
        const std::string root = a.low;
        std::string path = root, shown = a.text, part;
        ++k;
        const auto d = names.dims.find(root);
        const bool signal = d != names.dims.end() && !names.own.contains(root);
        bool field = false;
        u32 used = 0;
        while (k < end) {
            if (is(k, ".") && k + 1 < end && t[k + 1].ident) {
                path += "." + t[k + 1].low, shown += "." + t[k + 1].text, field = true;
                k += 2;
            } else if (is(k, "(")) {
                const size_t close = std::min(hdl_skip_group(t, k), end - 1);
                const bool range = find(k + 1, close, {"downto", "to", "range"}) < close;
                for (size_t q = k; q <= close; ++q) part += t[q].low, shown += t[q].text;
                if (range) {
                    const size_t cut = find(k + 1, close, {"downto", "to"});
                    RtlExpr at = whole(k + 1, cut);
                    e.moving |= rtl_reads_signal(at);
                    e.kids.push_back(std::move(at));
                    if (cut < close) e.kids.push_back(whole(cut + 1, close));
                    if (!field) e.wide = true;
                } else {
                    for (RtlExpr& x : items(k, end)) e.moving |= rtl_reads_signal(x), e.kids.push_back(std::move(x));
                }
                ++used;
                k = close + 1;
            } else if (is(k, "'") && k + 1 < end) {
                if (is(k + 1, "(")) {  // (a qualified expression)
                    const size_t close = std::min(hdl_skip_group(t, k + 1), end);
                    e.kids = items(k + 1, end, &e.names);
                    const bool each = e.kids.size() != 1 || find(k + 2, close, {"=>"}) < close;
                    e.path = path, e.mark = each ? "each" : "cast";
                    k = past(k + 1);
                    return e;
                }
                const std::string what = t[k + 1].low;
                k += 2;
                if (what == "event" && signal) {
                    e.op = Op::kSignal, e.path = path, e.part = part, e.shown = shown;
                    RtlExpr edge;
                    edge.op = Op::kEdge, edge.rising = true, edge.line = a.line, edge.col = a.col;
                    edge.kids.push_back(std::move(e));
                    return edge;
                }
                // ('length, 'range, 'high: a type's, never read; the rest unknown)
                RtlExpr attribute;
                attribute.line = a.line, attribute.col = a.col, attribute.path = path + "'" + what;
                if (is(k, "(")) k = past(k);
                attribute.op = what == "length" || what == "range" || what == "high" || what == "low" || what == "left" || what == "right" ? Op::kConst : Op::kUnknown;
                return attribute;
            } else {
                break;
            }
        }
        if (k < end && t[k].ident && is(k - 1, ".")) ++k;
        e.shown = shown;
        if ((root == "rising_edge" || root == "falling_edge") && e.kids.size() == 1 && e.kids[0].op == Op::kSignal) {
            e.op = Op::kEdge, e.rising = root == "rising_edge";
            return e;
        }
        e.path = std::move(path), e.part = std::move(part);
        if (names.consts.contains(root) && !names.own.contains(root)) {
            e.op = Op::kConst;
            return e;
        }
        if (!signal) {  // (a call, a variable: what it is given is read)
            if (used && !names.own.contains(root)) e.mark = "call";
            return e;
        }
        e.op = Op::kSignal;
        e.wide = !field && (e.wide || used < d->second);
        return e;
    }

    // ------------------------------------------------------- statements

    std::string text(size_t from, size_t to) const {
        std::string out;
        for (size_t k = from; k < std::min(to, stop); ++k) out += is(k, "downto") || is(k, "to") ? " " + t[k].low + " " : (k > from && t[k].ident && t[k - 1].ident ? " " : "") + t[k].low;
        return out;
    }

    // target <= value; or target := value; from k to its ;.
    bool assignment(size_t k, size_t end, RtlStmt* s, bool* timed) {
        const size_t op = find(k, end, {"<=", ":="});
        if (op >= end) return false;
        s->at_once = is(op, ":=");
        if (is(k, "(")) {
            s->targets = items(k, op);
        } else {
            size_t q = k;
            s->targets.push_back(primary(q, op));
        }
        size_t from = op + 1;
        if (is(from, "transport") || is(from, "inertial") || is(from, "guarded") || is(from, "force")) ++from;
        size_t to = end;
        if (const size_t after = find(from, end, {"after"}); after < end) to = after, *timed = true;
        s->reads.push_back(value(from, to));
        return true;
    }

    // with x select target <= a when "00", b when others;
    bool selected(size_t k, size_t end, RtlStmt* s) const {
        const size_t select = find(k, end, {"select"});
        if (select >= end) return false;
        size_t from = select + 1;
        if (is(from, "?")) ++from;
        const size_t op = find(from, end, {"<=", ":="});
        if (op >= end) return false;
        s->at_once = is(op, ":=");
        size_t q = from;
        s->targets.push_back(primary(q, op));
        std::vector<RtlExpr> kids;
        std::vector<std::string> what{""};
        kids.push_back(whole(k + 1, select));
        for (size_t a = op + 1; a < end;) {
            const size_t comma = find(a, end, {","}), when = find(a, comma, {"when"});
            kids.push_back(whole(a, when)), what.emplace_back();
            for (size_t c = when + 1; c < comma;) {
                const size_t bar = find(c, comma, {"|"});
                kids.push_back(whole(c, bar)), what.emplace_back(is(c, "others") ? "others" : "when");
                c = bar + 1;
            }
            a = comma + 1;
        }
        RtlExpr all = rtl_make(Op::kOther, std::move(kids));
        all.mark = "select", all.names = std::move(what);
        s->reads.push_back(std::move(all));
        return true;
    }

    // Statements from k to the end, elsif, else or when that closes them.
    size_t stmts(size_t k, std::vector<RtlStmt>* out, bool* timed) {
        while (k < stop && !is(k, "end") && !is(k, "elsif") && !is(k, "else") && !is(k, "when")) {
            if (t[k].ident && !vhdl_reserved(t[k].low) && is(k + 1, ":")) k += 2;  // (a label)
            const size_t was = k;
            k = stmt(k, out, timed);
            if (k == was) ++k;
        }
        return k;
    }

    size_t stmt(size_t k, std::vector<RtlStmt>* out, bool* timed) {
        if (k >= stop) return stop;
        RtlStmt s;
        s.line = t[k].line, s.col = t[k].col;
        if (is(k, "if")) {
            s.kind = RtlStmt::Kind::kIf;
            while (is(k, "if") || is(k, "elsif")) {
                RtlArm arm;
                const size_t then = find(k + 1, stop, {"then"});
                arm.when.push_back(whole(k + 1, then));
                k = stmts(then + 1, &arm.body, timed);
                s.arms.push_back(std::move(arm));
            }
            if (is(k, "else")) {
                RtlArm last;
                k = stmts(k + 1, &last.body, timed);
                s.arms.push_back(std::move(last));
            }
            out->push_back(std::move(s));
            return semi(k) + 1;
        }
        if (is(k, "case")) {
            s.kind = RtlStmt::Kind::kCase, s.full = true;  // (a case covers every value, or it is no VHDL)
            const size_t from = is(k + 1, "?") ? k + 2 : k + 1;
            const size_t in = find(from, stop, {"is"});
            s.reads.push_back(whole(from, is(in - 1, "?") ? in - 1 : in));
            k = in + 1;
            while (is(k, "when")) {
                RtlArm arm;
                const size_t arrow = find(k + 1, stop, {"=>"});
                for (size_t a = k + 1; a < arrow;) {
                    const size_t bar = find(a, arrow, {"|"});
                    arm.when.push_back(whole(a, bar));
                    a = bar + 1;
                }
                k = stmts(arrow + 1, &arm.body, timed);
                s.arms.push_back(std::move(arm));
            }
            out->push_back(std::move(s));
            return semi(k) + 1;
        }
        if (is(k, "for") || is(k, "while") || is(k, "loop")) {
            s.kind = RtlStmt::Kind::kLoop;
            const size_t loop = find(k, stop, {"loop"});
            std::string index;
            if (is(k, "for") && k + 1 < stop) index = t[k + 1].low, s.over.name = index, s.over.range = text(k + 3, loop);
            if (is(k, "while")) s.reads.push_back(whole(k + 1, loop));
            const bool added = !index.empty() && names.own.insert(index).second;
            RtlArm arm;
            k = stmts(loop + 1, &arm.body, timed);
            if (added) names.own.erase(index);
            s.arms.push_back(std::move(arm));
            out->push_back(std::move(s));
            return semi(k) + 1;
        }
        const size_t end = semi(k);
        if (is(k, "wait")) {
            *timed = true;
        } else if (is(k, "return") && k + 1 < end) {
            s.kind = RtlStmt::Kind::kReturn;
            s.reads.push_back(whole(k + 1, end));
            out->push_back(std::move(s));
        } else if (is(k, "with")) {
            if (selected(k, end, &s)) out->push_back(std::move(s));
        } else if (is(k, "(") || (t[k].ident && !vhdl_reserved(t[k].low))) {
            if (!assignment(k, end, &s, timed)) {
                s.kind = RtlStmt::Kind::kCall;
                s.reads.push_back(whole(k, end));
            }
            out->push_back(std::move(s));
        }
        return end + 1;  // (null, report, assert, next, exit: nothing for the checks)
    }

    // A process from its word at k; past its end process;.
    size_t process(size_t k, RtlProcess* p) {
        p->line = t[k].line, p->col = t[k].col;
        ++k;
        if (is(k, "(")) {
            if (is(k + 1, "all")) {
                p->list = RtlProcess::List::kAll;
            } else {
                p->list = RtlProcess::List::kGiven;
                for (RtlExpr& e : items(k, stop)) p->events.push_back({std::move(e), RtlEvent::Edge::kNone});
            }
            k = past(k);
        }
        if (is(k, "is")) ++k;
        const std::set<std::string> outer = names.own;
        while (k < stop && !is(k, "begin")) {
            if (is(k, "function") || is(k, "procedure") || is(k, "pure") || is(k, "impure")) {
                k = vhdl_skip_subprogram(t, k, stop) + 1;
                continue;
            }
            const size_t end = declaration_end(k);
            if (is(k, "variable") || is(k, "constant") || is(k, "alias") || is(k, "file") || is(k, "shared"))
                for (size_t q = k + 1; q < end && !is(q, ":") && !is(q, "is"); ++q)
                    if (t[q].ident) names.own.insert(t[q].low);
            k = end + 1;
        }
        // (wait until rising_edge(clk); first: a clocked process of another writing)
        size_t first = k + 1;
        if (is(first, "wait") && is(first + 1, "until")) {
            const size_t end = semi(first);
            RtlExpr c = whole(first + 2, end);
            RtlStmt s;
            s.kind = RtlStmt::Kind::kIf, s.line = t[first].line, s.col = t[first].col;
            RtlArm arm;
            arm.when.push_back(std::move(c));
            k = stmts(end + 1, &arm.body, &p->timed);
            s.arms.push_back(std::move(arm));
            p->body.push_back(std::move(s));
        } else {
            k = stmts(first, &p->body, &p->timed);
        }
        names.own = outer;
        return semi(k) + 1;
    }

    // The function whose word (or `pure`) is at k, to its last ; at `end`.
    void function(size_t k, size_t end, std::map<std::string, RtlFunction>* to) const;

    // A declaration's last ; (a record's and a component's after its end).
    size_t declaration_end(size_t k) const {
        if (is(k, "component")) {
            while (k + 1 < stop && !(is(k, "end") && is(k + 1, "component"))) ++k;
        } else if (is(k, "type")) {
            const size_t what = k + 3;
            if (is(what, "record") || is(what, "protected")) {
                const std::string w = t[what].low;
                while (k + 1 < stop && !(is(k, "end") && is(k + 1, w))) ++k;
            }
        }
        return semi(k);
    }

    // An architecture's statements from k; past its end;.
    size_t concurrent(size_t k, RtlModule* m) {
        static const std::set<std::string_view> kDecl = {"signal", "constant", "variable", "shared", "type", "subtype", "component", "attribute", "alias", "file", "use", "disconnect"};
        int depth = 0;
        while (k < stop) {
            if (t[k].ident && !vhdl_reserved(t[k].low) && is(k + 1, ":")) {
                k += 2;
                continue;
            }
            const std::string& w = t[k].low;
            if (w == "end") {
                const bool block = is(k + 1, "generate") || is(k + 1, "block");
                k = semi(k) + 1;
                if (block) --depth;
                else if (depth == 0) return k;
            } else if (w == "begin") {
                ++k;
            } else if (w == "function" || w == "procedure" || w == "pure" || w == "impure") {
                const size_t end = vhdl_skip_subprogram(t, k, stop);
                function(k, end, &m->functions);
                k = end + 1;
            } else if (kDecl.contains(w)) {
                k = declaration_end(k) + 1;
            } else if (w == "postponed") {
                ++k;
            } else if (w == "process") {
                RtlProcess p;
                k = process(k, &p);
                rtl_join_ifs(&p.body);
                m->processes.push_back(std::move(p));
            } else if (w == "block") {
                ++depth, ++k;
                if (is(k, "(")) k = past(k);
                if (is(k, "is")) ++k;
            } else if (w == "for" || w == "if" || w == "case") {  // (a generate)
                ++depth;
                if (w == "for" && k + 1 < stop) names.consts.insert(t[k + 1].low);
                k = find(k, stop, {"generate"}) + 1;
            } else if (w == "elsif" || w == "else") {
                k = find(k, stop, {"generate"}) + 1;
            } else if (w == "when") {
                k = find(k, stop, {"=>"}) + 1;
            } else {
                const size_t end = semi(k);
                RtlStmt s;
                bool timed = false;
                const bool got = w == "with" ? selected(k, end, &s) : (is(k, "(") || (t[k].ident && !vhdl_reserved(w))) && assignment(k, end, &s, &timed);
                if (got && !timed && s.targets.size() == 1) m->assigns.push_back({std::move(s.targets[0]), std::move(s.reads[0])});
                k = end + 1;
            }
        }
        return k;
    }
};

Names names_of(const HdlModule& m, const HdlIndex& ix, RtlModule* out) {
    Names n;
    for (const HdlParam& p : m.params) n.consts.insert(p.name);
    for (const auto& [v, type] : m.values) n.consts.insert(v);
    for (const auto& [type, values] : ix.enums)
        for (const auto& [number, name] : values) {
            std::string low = name;
            for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (!m.signals.contains(low)) n.consts.insert(std::move(low));
        }
    for (const auto& [s, at] : m.signals) {
        if (n.consts.contains(s)) continue;
        const auto type = m.signal_types.find(s);
        const std::string ty = type == m.signal_types.end() ? std::string() : type->second;
        const bool bit = ty == "std_logic" || ty == "std_ulogic" || ty == "bit" || ty == "boolean" || ty == "ieee";
        n.dims.emplace(s, bit ? 0 : 1);
        out->signals.emplace(s, !bit);
    }
    for (const HdlPort& p : m.ports)
        if (p.dir == "input") out->inputs.insert(p.name);
    return n;
}

// A range or an index's, as written: (W - 1 downto 0), from its bracket.
std::string range_text(const std::vector<Tok>& t, size_t open) {
    std::string out;
    const size_t close = hdl_skip_group(t, open);
    for (size_t q = open + 1; q < close; ++q) out += t[q].low == "downto" || t[q].low == "to" ? " " + t[q].low + " " : t[q].low;
    return out;
}

// A type as it is used, from t[k]: unsigned(7 downto 0). *k: past it.
RtlWidth type_at(const std::vector<Tok>& t, size_t* at) {
    size_t k = *at;
    RtlWidth w;
    if (k >= t.size() || !t[k].ident) return w;
    w.type = t[k].low;
    while (k + 2 < t.size() && t[k + 1].low == ".") k += 2, w.type = t[k].low;  // (ieee.std_logic_1164.std_logic)
    ++k;
    if (k < t.size() && t[k].low == "(") w.packed.push_back(range_text(t, k)), k = hdl_skip_group(t, k) + 1;
    *at = k;
    return w;
}

// The types a source declares: arrays, records, subtypes (an enumeration's
// bits are the synthesizer's to choose).
void types_of(const std::vector<Tok>& t, std::map<std::string, RtlWidth>* out) {
    for (size_t i = 0; i + 4 < t.size(); ++i) {
        const bool sub = t[i].low == "subtype";
        if ((!sub && t[i].low != "type") || !t[i + 1].ident || t[i + 2].low != "is") continue;
        size_t k = i + 3;
        RtlWidth w;
        if (sub) {
            w = type_at(t, &k);
        } else if (t[k].low == "array" && t[k + 1].low == "(") {
            const std::string range = range_text(t, k + 1);
            k = hdl_skip_group(t, k + 1) + 2;  // (past `of`)
            w = type_at(t, &k);
            w.array.insert(w.array.begin(), range);
        } else if (t[k].low == "record") {
            for (++k; k < t.size() && t[k].low != "end"; k = vhdl_to_semi(t, k, t.size()) + 1) {
                std::vector<std::string> names;
                size_t q = k;
                for (; q < t.size() && t[q].low != ":" && t[q].low != ";"; ++q)
                    if (t[q].ident) names.push_back(t[q].low);
                ++q;
                RtlWidth f = type_at(t, &q);
                for (std::string& n : names) f.name = std::move(n), w.fields.push_back(f);
            }
        } else {
            continue;
        }
        out->try_emplace(t[i + 1].low, std::move(w));
    }
}

// How wide each signal declared in this source is: its type and range, after
// the : that follows its name (`signal a, b : unsigned(W - 1 downto 0);`).
void widths_of(const HdlModule& m, const std::vector<Tok>& t, RtlModule* out) {
    std::map<std::pair<u32, u32>, size_t> at;
    for (size_t i = 0; i < t.size(); ++i) at.emplace(std::pair{t[i].line, t[i].col}, i);
    for (const auto& [name, place] : m.signals) {
        const auto it = at.find({place.line, place.col});
        if (it == at.end() || t[it->second].low != name || !out->signals.contains(name)) continue;
        size_t k = it->second + 1;
        while (k + 1 < t.size() && t[k].low == "," && t[k + 1].ident) k += 2;
        if (k >= t.size() || t[k].low != ":") continue;
        ++k;
        while (k < t.size() && (t[k].low == "in" || t[k].low == "out" || t[k].low == "inout" || t[k].low == "buffer")) ++k;
        if (k < t.size() && t[k].ident) out->widths.emplace(name, type_at(t, &k));
    }
}

// The constants and variables declared in [k, end): `constant a, b : T := v;`.
template <class F>
void constants_in(std::string_view src, const std::vector<Tok>& t, size_t k, size_t end, F each) {
    for (; k + 3 < end; ++k) {
        if ((t[k].low != "constant" && t[k].low != "variable") || !t[k + 1].ident) continue;
        std::vector<size_t> names;
        for (++k; k < end && t[k].low != ":" && t[k].low != ";"; ++k)
            if (t[k].ident) names.push_back(k);
        if (k >= end || t[k].low != ":") continue;
        ++k;
        while (k < end && (t[k].low == "in" || t[k].low == "out" || t[k].low == "inout")) ++k;
        const RtlWidth w = type_at(t, &k);
        std::string value;
        if (k + 1 < end && t[k].low == ":=") {
            const size_t semi = vhdl_to_semi(t, k, end);
            if (semi > k + 1 && semi < end) value = hdl_text_of(src, t, k + 1, semi - 1);
        }
        for (const size_t n : names) each(t[n].low, w, value);
    }
}

void Reader::function(size_t k, size_t end, std::map<std::string, RtlFunction>* to) const {
    if (is(k, "pure") || is(k, "impure")) ++k;
    if (!is(k, "function") || k + 1 >= end || !t[k + 1].ident) return;
    const std::string name = t[k + 1].low;
    RtlFunction f;
    k += 2;
    if (is(k, "(")) {
        const size_t close = hdl_skip_group(t, k);
        for (size_t q = k + 1; q < close;) {
            const size_t semi = std::min(vhdl_to_semi(t, q, close), close), colon = find(q, semi, {":"});
            size_t type = colon + 1;
            if (is(type, "in")) ++type;
            const RtlWidth w = type < semi ? type_at(t, &type) : RtlWidth{};
            for (; q < colon; ++q)
                if (t[q].ident && !vhdl_reserved(t[q].low)) f.takes.emplace_back(t[q].low, w);
            q = semi + 1;
        }
        k = close + 1;
    }
    if (!is(k, "return")) return;
    f.gives = type_at(t, &(++k));
    if (!is(k, "is")) return;  // (its declaration alone)
    Reader r{t, names, end};
    for (const auto& [arg, w] : f.takes) r.names.own.insert(arg);
    std::vector<RtlStmt> first;
    for (++k; k < end && !is(k, "begin"); k = declaration_end(k) + 1) {
        if (!is(k, "variable") && !is(k, "constant")) continue;
        const size_t semi = declaration_end(k), colon = find(k, semi, {":"}), value = find(k, semi, {":="});
        size_t type = colon + 1;
        const RtlWidth w = type < semi ? type_at(t, &type) : RtlWidth{};
        for (size_t q = k + 1; q < colon; ++q) {
            if (!t[q].ident) continue;
            r.names.own.insert(t[q].low), f.locals[t[q].low] = w;
            if (value >= semi) continue;
            RtlStmt s;
            s.at_once = true, s.line = t[q].line, s.col = t[q].col;
            size_t at = q;
            s.targets.push_back(r.primary(at, q + 1)), s.reads.push_back(r.value(value + 1, semi));
            f.body.push_back(std::move(s));
        }
    }
    bool timed = false;
    r.stmts(k + 1, &f.body, &timed);
    rtl_join_ifs(&f.body);
    if (!timed) to->try_emplace(name, std::move(f));
}

RtlExpr vhdl_expr(const RtlModule& m, std::string_view text) {
    const std::vector<Tok> t = vhdl_tokens(text);
    Names names;
    for (const auto& [n, wide] : m.signals) names.dims.emplace(n, wide ? 1 : 0);
    return Reader{t, std::move(names), t.size()}.whole(0, t.size());
}

}  // namespace

RtlFile rtl_read_vhdl(std::string_view text, const HdlIndex* ix) {
    RtlFile f;
    f.list_all = "process (all)";
    f.clocked = "process";
    f.expr = vhdl_expr;
    HdlIndex own;
    if (!ix) {
        std::set<std::string> used;
        vhdl_index_into("", text, &own, &used);
        ix = &own;
    }
    const std::vector<Tok> t = vhdl_tokens(text);
    types_of(t, &f.types);
    for (size_t i = 0; i + 2 < t.size(); ++i) {
        if (t[i].low != "package" || t[i + 1].low == "body" || !t[i + 1].ident || t[i + 2].low != "is" || (i > 0 && t[i - 1].low == "end")) continue;
        size_t stop = i + 3;
        while (stop < t.size() && !(t[stop].low == "end" && (t[stop + 1 < t.size() ? stop + 1 : stop].low == "package" || t[stop + 1 < t.size() ? stop + 1 : stop].low == t[i + 1].low || t[stop + 1 < t.size() ? stop + 1 : stop].low == ";"))) ++stop;
        constants_in(text, t, i + 3, stop, [&](const std::string& name, const RtlWidth& w, const std::string& value) {
            if (!value.empty()) f.constants.try_emplace(name, RtlConst{w, value});
        });
        i = stop;
    }
    for (size_t i = 0; i + 3 < t.size(); ++i) {  // (its package bodies' functions)
        if (t[i].low != "package" || t[i + 1].low != "body") continue;
        const Reader r{t, {}, t.size()};
        for (size_t k = i + 4; k < t.size() && t[k].low != "end";) {
            const bool sub = t[k].low == "function" || t[k].low == "procedure" || t[k].low == "pure" || t[k].low == "impure";
            const size_t end = sub ? vhdl_skip_subprogram(t, k, t.size()) : r.declaration_end(k);
            if (sub) r.function(k, end, &f.functions);
            i = end, k = end + 1;
        }
    }
    for (size_t i = 0; i + 4 < t.size(); ++i) {
        if (t[i].low != "architecture" || !t[i + 1].ident || t[i + 2].low != "of" || t[i + 4].low != "is") continue;
        const auto entity = ix->modules.find(t[i + 3].low);
        if (entity == ix->modules.end()) continue;
        RtlModule m;
        m.name = t[i + 3].low;
        Reader r{t, names_of(entity->second, *ix, &m), t.size()};
        widths_of(entity->second, t, &m);
        const size_t from = i;
        i = r.concurrent(i + 5, &m) - 1;
        // (Its signals' first values.)
        for (size_t k = from; k + 3 < std::min(i + 1, t.size()); ++k) {
            if (t[k].low != "signal") continue;
            const size_t semi = vhdl_to_semi(t, k, t.size()), value = r.find(k, semi, {":="});
            if (value < semi)
                for (size_t q = k + 1; q < semi && t[q].low != ":"; ++q)
                    if (t[q].ident) m.starts.try_emplace(t[q].low, r.whole(value + 1, semi));
            k = semi;
        }
        constants_in(text, t, from, std::min(i + 1, t.size()), [&](const std::string& name, const RtlWidth& w, const std::string& value) {
            if (!value.empty()) m.values.try_emplace(name, value);
            const auto [it, fresh] = m.locals.try_emplace(name, w);
            if (!fresh && (it->second.type != w.type || it->second.packed != w.packed)) it->second = {"?", {}, {}, {}};
        });
        f.modules.push_back(std::move(m));
    }
    return f;
}

}  // namespace blit

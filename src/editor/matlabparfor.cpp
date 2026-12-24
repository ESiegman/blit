// parfor loops that MATLAB will not run in parallel (matlabcheck.hpp): its
// rules for what may be in one, and for its variables, each of which must
// be plainly one of
//   - temporary: set whole by a round before it is read there;
//   - sliced: indexed the same way everywhere, by the loop's variable;
//   - a reduction: x = x + v and the like, and read nowhere else;
//   - only read.
// (MathWorks: "Troubleshoot Variables in parfor-Loops".)
#include <algorithm>
#include <map>
#include <set>
#include <span>

#include "matlabcheck.hpp"

namespace blit {

namespace {

using Names = std::set<std::string, std::less<>>;

// One use of a variable in a loop's body, in the order they are made.
struct Use {
    const MatExpr* at = nullptr;     // its name, or the index or the field right after it
    const MatStmt* stmt = nullptr;
    bool set = false;                // set (at's kind: all of it, or a part)
};

bool number(const MatExpr& e) { return e.kind == MatExpr::kNumber; }

// The operator x = x + v gathers x by ("" if it is nothing of the kind).
std::string gathers(const MatStmt& s, const std::string& x) {
    if (s.kind != MatStmt::kAssign || s.to.size() != 1 || s.to[0].kind != MatExpr::kName) return {};
    const MatExpr& v = s.value;
    if (!s.op.empty()) return mat_mentions(v, x) ? std::string() : s.op == "-" ? "+" : s.op;
    const auto is_x = [&](const MatExpr& e) { return e.is(MatExpr::kName, x); };
    if (v.kind == MatExpr::kBinary && v.kids.size() == 2) {
        const bool sum = v.text == "+" || v.text == "-";
        static constexpr std::string_view kOps[] = {"+", "-", "*", ".*", "&", "|", "&&", "||"};
        if (std::ranges::find(kOps, v.text) == std::end(kOps)) return {};
        const std::string op = sum ? "+" : v.text;
        if (v.text != "-" && is_x(v.kids[1]) && !mat_mentions(v.kids[0], x)) return op;
        const MatExpr* a = &v;  // (x + a - b: x first)
        while (a->kind == MatExpr::kBinary && a->kids.size() == 2 && (sum ? a->text == "+" || a->text == "-" : a->text == v.text)) {
            if (mat_mentions(a->kids[1], x)) return {};
            a = &a->kids[0];
        }
        return is_x(*a) ? op : std::string();
    }
    if (v.kind == MatExpr::kMatrix) {  // ([x, v], [x; v], [v, x])
        std::vector<const MatExpr*> parts;
        for (const MatExpr& r : v.kids)
            for (const MatExpr& k : r.kids) parts.push_back(&k);
        const auto n = std::ranges::count_if(parts, [&](const MatExpr* k) { return mat_mentions(*k, x); });
        return n == 1 && (is_x(*parts.front()) || is_x(*parts.back())) ? v.kids.size() > 1 ? "[;]" : "[,]" : std::string();
    }
    if (v.kind == MatExpr::kCall && !v.callee().empty() && v.args() >= 2) {  // (x = max(x, v), or a function of one's own)
        size_t whole = 0, in = 0;
        for (size_t k = 1; k < v.kids.size(); ++k) whole += is_x(v.kids[k]), in += mat_mentions(v.kids[k], x);
        return whole == 1 && in == 1 ? std::string(v.callee()) : std::string();
    }
    return {};
}

class Parfor {
public:
    Parfor(std::string_view text, const MatFunction& fn, std::vector<MatlabCheck>& to) : text_(text), fn_(fn), to_(to) {}

    void run() {
        for (const std::string& p : fn_.in) variables_.insert(p);
        mat_targets(fn_.body, [&](const MatExpr& e, const MatStmt&) { variables_.insert(mat_base(e)); });
        find(fn_.body, nullptr);
    }

private:
    // What follows a block in the function, its own block's rest first.
    struct After {
        std::span<const MatStmt> rest;
        const After* then;
    };

    void find(std::span<const MatStmt> body, const After* after) {
        for (size_t k = 0; k < body.size(); ++k) {
            const MatStmt& s = body[k];
            const After next{body.subspan(k + 1), after};
            if (s.kind == MatStmt::kFor && s.parallel) check(s, next);
            else
                for (const MatBlock& b : s.blocks) find(b.body, &next);
        }
    }

    void say(u32 line, u32 col, std::string message) { to_.push_back({line, col, "parfor", std::move(message)}); }
    std::string source(const MatExpr& e) const { return e.to > e.at && e.to <= text_.size() && e.to - e.at < 60 ? std::string(text_.substr(e.at, e.to - e.at)) : mat_base(e) + "(\xE2\x80\xA6)"; }

    void check(const MatStmt& loop, const After& after) {
        if (loop.to.empty() || loop.to[0].kind != MatExpr::kName) return;
        var_ = loop.to[0].text;
        range(loop.value);
        const std::vector<MatStmt>& body = loop.blocks[0].body;
        statements(body, false);
        uses_.clear(), set_.clear(), inner_.clear();
        mat_targets(body, [&](const MatExpr& e, const MatStmt& s) {
            set_.insert(mat_base(e));
            if (s.kind == MatStmt::kFor) inner_.insert(mat_base(e));
        });
        collect(body);
        std::vector<std::string> order;
        std::map<std::string, std::vector<Use>> by;
        for (const Use& u : uses_) {
            const std::string name = mat_base(*u.at);
            std::vector<Use>& v = by[name];
            if (v.empty()) order.push_back(name);
            v.push_back(u);
        }
        for (const std::string& name : order)
            if (set_.contains(name)) variable(name, by[name], after);
    }

    void range(const MatExpr& r) {
        if (r.kind != MatExpr::kRange) return;
        const MatExpr* by = r.kids.size() == 3 ? &r.kids[1] : nullptr;
        const bool down = by && by->is(MatExpr::kUnary, "-");
        const MatExpr* step = down ? &by->kids[0] : by;
        if (step && number(*step) && step->text != "1")
            return say(r.line, r.col, "parfor counts whole numbers one after another, and this goes by " + source(*by) + ": count the rounds (1:n), and work the value out inside");
        if (down && number(*step)) return say(r.line, r.col, "parfor counts down only from R2026a on: count up, and take n + 1 - " + var_ + " inside");
        if (number(r.kids[0]) && r.kids[0].text.find('.') != std::string::npos)
            say(r.line, r.col, "parfor counts whole numbers one after another, and this starts at " + r.kids[0].text + ": count the rounds (1:n), and work the value out inside");
    }

    // ---- what may not be in one

    void word(const MatStmt& s, std::string_view f, std::string_view words, bool alone) {
        static constexpr struct { std::string_view name, why; bool alone; } kNo[] = {
            {"eval", "may set any variable", false}, {"evalc", "may set any variable", false}, {"evalin", "reads another workspace", false}, {"assignin", "sets another workspace's variables", false},
            {"load", "sets variables that are not named here (s = load(\xE2\x80\xA6) may be used)", true}, {"save", "reads the workspace by its variables' names (call a function that saves what it is passed)", false},
            {"clear", "takes variables from the workspace", false}, {"clearvars", "takes variables from the workspace", false}, {"who", "reads the workspace", false}, {"whos", "reads the workspace", false},
            {"input", "has no one to ask on a worker", false}, {"keyboard", "has no one to ask on a worker", false},
        };
        if (variables_.contains(f) || words.find("-fromstruct") != std::string_view::npos) return;
        for (const auto& no : kNo)
            if (f == no.name && (alone || !no.alone)) say(s.line, s.col, std::string(f) + " cannot be used in a parfor loop: it " + std::string(no.why));
    }
    void calls(const MatStmt& s, const MatExpr& e, bool alone) {
        if (e.kind == MatExpr::kAnon) return;
        if (e.kind == MatExpr::kCall && !e.callee().empty()) word(s, e.callee(), source_all(e), alone);
        else if (e.kind == MatExpr::kName && alone) word(s, e.text, {}, true);
        for (const MatExpr& k : e.kids) calls(s, k, false);
    }
    std::string_view source_all(const MatExpr& e) const { return e.to > e.at && e.to <= text_.size() ? text_.substr(e.at, e.to - e.at) : std::string_view(); }

    void statements(std::span<const MatStmt> body, bool in_loop) {
        for (const MatStmt& s : body) {
            switch (s.kind) {
                case MatStmt::kBreak:
                    if (!in_loop) say(s.line, s.col, "break cannot end a parfor loop: its rounds run at the same time, in no order. Use a for loop, or parfeval, whose futures can be cancelled");
                    break;
                case MatStmt::kReturn: say(s.line, s.col, "return cannot be used in a parfor loop: its rounds run at the same time, in no order"); break;
                case MatStmt::kGlobal:
                case MatStmt::kPersistent:
                    say(s.line, s.col, std::string(s.kind == MatStmt::kGlobal ? "global" : "persistent") + " variables cannot be declared in a parfor loop: each worker has a memory of its own. Pass the value in, or declare them in a function it calls");
                    break;
                case MatStmt::kSpmd: say(s.line, s.col, "spmd cannot be used in a parfor loop"); break;
                case MatStmt::kFor:
                    if (s.parallel) {
                        say(s.line, s.col, "A parfor loop cannot be inside another: make the inner one a for loop, or take both as one loop over their pairs");
                        continue;
                    }
                    break;
                case MatStmt::kCommand: word(s, s.op, s.words, true); break;
                default: break;
            }
            calls(s, s.value, s.kind == MatStmt::kExpr);
            const bool loop = s.kind == MatStmt::kFor || s.kind == MatStmt::kWhile;
            for (const MatBlock& b : s.blocks) calls(s, b.when, false), statements(b.body, in_loop || loop);
        }
    }

    // ---- its variables

    void read(const MatStmt& s, const MatExpr& e) {
        if (e.kind == MatExpr::kName) {
            if (variables_.contains(e.text)) uses_.push_back({&e, &s, false});
            return;
        }
        if (e.kind == MatExpr::kAnon) {
            std::vector<const MatExpr*> names;
            mat_names(e, names);
            for (const MatExpr* n : names) read(s, *n);
            return;
        }
        const bool part = e.kind == MatExpr::kCall || e.kind == MatExpr::kCell || e.kind == MatExpr::kField;
        const bool first = part && !e.kids.empty() && e.kids[0].kind == MatExpr::kName;
        for (size_t k = first ? 1 : 0; k < e.kids.size(); ++k) read(s, e.kids[k]);
        if (first && variables_.contains(e.kids[0].text)) uses_.push_back({&e, &s, false});
    }
    void write(const MatStmt& s, const MatExpr& e) {
        const MatExpr* a = &e;
        while (a->kind != MatExpr::kName && !a->kids.empty()) {
            for (size_t k = 1; k < a->kids.size(); ++k) read(s, a->kids[k]);
            if (a->kids[0].kind == MatExpr::kName) break;
            a = &a->kids[0];
        }
        if (!mat_base(*a).empty()) uses_.push_back({a, &s, true});
    }
    void collect(std::span<const MatStmt> body) {
        for (const MatStmt& s : body) {
            read(s, s.value);
            if (!s.op.empty() && s.kind == MatStmt::kAssign)
                for (const MatExpr& e : s.to) read(s, e);
            for (const MatExpr& e : s.to) write(s, e);
            for (const MatBlock& b : s.blocks) read(s, b.when), collect(b.body);
        }
    }

    // Whether a sliced variable's index is one: i, i + k or k - i once, and
    // the rest the same for every round or a for loop's own.
    bool sliced(const MatExpr& e) const {
        const auto fixed = [&](const MatExpr& x) { return number(x) || (x.kind == MatExpr::kName && !set_.contains(x.text) && x.text != var_); };
        size_t by = 0;
        for (size_t k = 1; k < e.kids.size(); ++k) {
            const MatExpr& x = e.kids[k];
            if (mat_mentions(x, var_)) {
                const bool plain = x.kind == MatExpr::kName;
                const bool moved = x.kind == MatExpr::kBinary && x.kids.size() == 2 && (x.text == "+" || x.text == "-") &&
                                   ((x.kids[0].kind == MatExpr::kName && x.kids[0].text == var_ && fixed(x.kids[1])) || (x.kids[1].kind == MatExpr::kName && x.kids[1].text == var_ && fixed(x.kids[0])));
                if (!plain && !moved) return false;
                ++by;
            } else if (x.kind == MatExpr::kRange) {
                if (!std::ranges::all_of(x.kids, [&](const MatExpr& r) { return fixed(r) || r.kind == MatExpr::kEnd; })) return false;
            } else if (!fixed(x) && x.kind != MatExpr::kColon && x.kind != MatExpr::kEnd && x.kind != MatExpr::kText && !(x.kind == MatExpr::kName && inner_.contains(x.text))) return false;
        }
        return by == 1;
    }
    std::string subs(const MatExpr& e) const {  // its index as written, blanks left out
        std::string s(source_all(e));
        std::erase_if(s, [](char c) { return c == ' ' || c == '\t'; });
        return s;
    }

    void variable(const std::string& x, const std::vector<Use>& uses, const After& after) {
        const auto say_at = [&](const Use& u, std::string message) { say(u.at->line, u.at->col, std::move(message)); };
        if (x == var_) {
            const auto u = std::ranges::find_if(uses, &Use::set);
            return say_at(*u, x + " is the parfor loop's own variable, and cannot be set inside it");
        }
        const auto whole = [](const Use& u) { return u.at->kind == MatExpr::kName; };
        const Use& first = uses.front();
        // Set whole before anything reads it: temporary.
        if (first.set && whole(first)) return lost(x, first, after);
        const auto part = std::ranges::find_if(uses, [&](const Use& u) { return u.set && !whole(u); });
        if (part == uses.end()) {
            // Set whole, but read first: a reduction, or a value handed from round to round.
            std::string op;
            for (const Use& u : uses) {
                if (!u.set) continue;
                const std::string by = gathers(*u.stmt, x);
                if (by.empty())
                    return say_at(first, x + " is read before this round of the loop sets it, so each round needs the one before it, and parfor runs them in no order: gather it in one step (" + x + " = " + x + " + v, " + x + " = max(" + x +
                                             ", v)), or use a for loop");
                if (!op.empty() && by != op) return say_at(u, x + " is gathered by " + op + " in one place and by " + by + " in another: a parfor loop's result must not depend on the order of its rounds");
                op = by;
            }
            for (const Use& u : uses)
                if (!u.set && gathers(*u.stmt, x).empty()) return say_at(u, x + " is gathered over the loop's rounds, and what it is part of the way through is not known in a parfor loop: read it after the loop");
            return;
        }
        // Set by its elements: sliced, by the same index everywhere.
        for (const Use& u : uses) {
            if (!u.set) continue;
            if (u.at->kind == MatExpr::kField)
                return say_at(u, "parfor cannot share out a struct's fields (" + source(*u.at) + ") among its rounds: set a variable of its own, " + x + "(" + var_ + ") or a plain array, and put it in the struct after the loop");
            if (whole(u)) return say_at(*part, source(*part->at) + " is one element of " + x + ", and the same round sets all of " + x + " too: set all of it first");
            if (!sliced(*u.at))
                return say_at(u, source(*u.at) + " is set by an index parfor cannot tell apart from other rounds': one index must be " + var_ + ", " + var_ + " + k or k - " + var_ + ", and the rest the same in every round, a : or an inner for loop's variable");
        }
        const std::string mine = subs(*part->at);
        for (const Use& u : uses) {
            if (!whole(u) && subs(*u.at) == mine) continue;
            const std::string other = source(*u.at);
            if (!u.set && !whole(u) && u.at->kind != MatExpr::kField && mat_mentions(*u.at, var_))
                return say_at(u, other + " is another round's " + x + ", which parfor may not have run yet: it runs its rounds in no order. Use a for loop, or work each round out on its own");
            return say_at(u, (whole(u) ? "All of " + x : other) + " is used in the same parfor loop that sets " + source(*part->at) + ": " + x + " must be indexed the same way everywhere in it");
        }
    }

    // A temporary's value stays on its worker: read after the loop, it is not there.
    void lost(const std::string& x, const Use& first, const After& after) {
        if (fn_.shares) return;
        for (const After* a = &after; a; a = a->then) {
            for (const MatStmt& s : a->rest) {
                const int what = next_use(s, x);
                if (what == 2) return;
                if (what == 1)
                    return say(first.at->line, first.at->col, x + " is set in the parfor loop and read after it (line " + std::to_string(s.line) + "), but its value stays on the worker: keep one for each round, " + x + "(" + var_ + "), or gather it (" + x + " = max(" +
                                                                  x + ", v))");
            }
        }
        if (std::ranges::find(fn_.out, x) != fn_.out.end())
            say(first.at->line, first.at->col, x + " is set in the parfor loop and is what " + fn_.name + " returns, but its value stays on the worker: keep one for each round, " + x + "(" + var_ + "), or gather it (" + x + " = max(" + x + ", v))");
    }
    // Which comes first in a statement: 1 the name read, 2 set whole (or perhaps), 0 neither.
    static int next_use(const MatStmt& s, const std::string& x) {
        if (mat_mentions(s.value, x)) return 1;
        if (s.kind == MatStmt::kCommand && s.words.find(x) != std::string::npos) return 2;
        for (const MatExpr& e : s.to) {
            if (e.is(MatExpr::kName, x)) return 2;
            if (mat_mentions(e, x)) return mat_base(e) == x ? 2 : 1;
        }
        for (const MatBlock& b : s.blocks) {
            if (mat_mentions(b.when, x)) return 1;
            for (const MatStmt& in : b.body)
                if (const int what = next_use(in, x)) return what;
        }
        return 0;
    }

    std::string_view text_;
    const MatFunction& fn_;
    std::vector<MatlabCheck>& to_;
    Names variables_, set_, inner_;
    std::string var_;
    std::vector<Use> uses_;
};

}  // namespace

void matlab_parfor_checks(std::string_view text, const MatFunction& fn, std::vector<MatlabCheck>& to) { Parfor(text, fn, to).run(); }

}  // namespace blit

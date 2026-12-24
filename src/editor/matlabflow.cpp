// A MATLAB function walked statement by statement, its variables' sizes
// kept (matlabshape.hpp), for the checks that need them (matlabcheck.hpp):
// arrays that grow in a loop, copies made without need, sizes that expand
// by accident, GPU arrays taken an element at a time.
//
// A loop's body is walked until its variables' sizes no longer change (a
// size that differs from one round to the next is not known), then once
// more to say what is wrong.
#include <algorithm>
#include <set>
#include <span>
#include <utility>

#include "matlabcheck.hpp"
#include "matlabshape.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

using Names = std::set<std::string, std::less<>>;

constexpr size_t kMostSteps = 40000;  // (statements walked, loops' again and again: past it, sizes are let go)
constexpr long kFewRounds = 10;        // a loop of fewer rounds than this is no cost

bool logical(const MatExpr& e) {  // (surely a condition's true and false, not numbers)
    static constexpr std::string_view kOps[] = {"==", "~=", "<", "<=", ">", ">=", "&", "|"};
    if (e.kind == MatExpr::kBinary) return std::ranges::find(kOps, e.text) != std::end(kOps);
    return e.is(MatExpr::kUnary, "~") || (e.callee().size() > 2 && e.callee().starts_with("is")) || e.callee() == "logical";
}

// x + 1, 1 + x, x - 2, or x itself.
bool near(const MatExpr& e, std::string_view name) {
    if (e.is(MatExpr::kName, name)) return true;
    if (e.kind != MatExpr::kBinary || (e.text != "+" && e.text != "-") || e.kids.size() != 2) return false;
    const MatExpr &a = e.kids[0], &b = e.kids[1];
    return (a.is(MatExpr::kName, name) && b.kind == MatExpr::kNumber) || (e.text == "+" && b.is(MatExpr::kName, name) && a.kind == MatExpr::kNumber);
}

bool past_end(const MatExpr& e) {  // end + 1
    return e.is(MatExpr::kBinary, "+") && e.kids.size() == 2 && (e.kids[0].kind == MatExpr::kEnd || e.kids[1].kind == MatExpr::kEnd);
}

bool leaves(const std::vector<MatStmt>& body, bool loop) {  // it ends by leaving the function (loop: or the loop)
    if (body.empty()) return false;
    const MatStmt& s = body.back();
    if (s.kind == MatStmt::kReturn || (loop && s.kind == MatStmt::kBreak)) return true;
    return s.kind == MatStmt::kExpr && (s.value.callee() == "error" || s.value.callee() == "rethrow");
}

class Flow : public MatShapes {
public:
    Flow(std::string_view text, const MatSource& file, const MatFunction& fn, std::vector<MatlabCheck>& to) : text_(text), file_(file), fn_(fn), to_(to) {}

    void run() {
        for (const std::string& p : fn_.in) vars[p] = MatShape();
        for (const MatFunction::Size& z : fn_.sizes) {
            const auto dim = [&](const std::string& t) -> MatDim {
                if (t == "1") return {MatDim::kOne, {}};
                return {MatDim::kMany, t == ":" ? "numel(" + z.name + "#0)" : t};
            };
            vars[z.name] = MatShape::of(dim(z.rows), dim(z.cols));
        }
        walk(fn_.body, true);
        copies();
    }

private:
    struct Loop {
        const MatStmt* stmt;
        MatVars before;        // the variables as it was first come to
        Names set, changed, counters, cut;  // set in it; an element of theirs; k = k + 1; made shorter
        std::string var;       // a for's, when it goes up
        size_t blocks;         // how many blocks were open around it
        bool few = false;
    };
    struct Block {
        const std::vector<MatStmt>* body;
        Names fresh;  // what is set whole in it, so far
    };

    std::string source(const MatExpr& e) const { return e.to > e.at && e.to <= text_.size() ? std::string(text_.substr(e.at, e.to - e.at)) : std::string(); }
    std::string shown(const MatExpr& e) const {
        std::string s = source(e);
        if (const size_t nl = s.find('\n'); nl != std::string::npos) s = s.substr(0, nl) + "\xE2\x80\xA6";
        if (s.size() > 40) {
            size_t n = 38;
            while (n && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
            s = s.substr(0, n) + "\xE2\x80\xA6";
        }
        return s;
    }
    void say(const MatExpr& at, std::string_view id, std::string message) {
        if (say_) to_.push_back({at.line, at.col, std::string(id), std::move(message)});
    }

    // ---- the walk

    void walk(const std::vector<MatStmt>& body, bool sure) {
        blocks_.push_back({&body, {}});
        for (const MatStmt& s : body) {
            if (++steps_ > kMostSteps) {
                vars.clear(), wild_ = true;
                break;
            }
            step(s);
        }
        const Names fresh = std::move(blocks_.back().fresh);
        blocks_.pop_back();
        if (sure && !blocks_.empty()) blocks_.back().fresh.insert(fresh.begin(), fresh.end());
    }

    void let_go() {  // (anything may have been set: by eval, load, a script)
        for (auto& [name, shape] : vars) shape = MatShape();
        wild_ = true;
    }

    void step(const MatStmt& s) {
        switch (s.kind) {
            case MatStmt::kExpr: {
                static constexpr std::string_view kHarmless[] = {"tic", "toc", "clc", "figure", "hold", "grid", "drawnow", "close", "beep", "pause", "colorbar", "legend", "axis", "ans"};
                of(s.value);
                if (s.value.kind == MatExpr::kName && !vars.contains(s.value.text) && std::ranges::find(kHarmless, s.value.text) == std::end(kHarmless)) let_go();
                const std::string_view f = s.value.callee();
                if (f == "load" || f == "run" || f == "eval" || f == "evalin" || f == "assignin") let_go();
                break;
            }
            case MatStmt::kCommand:
                if (s.op == "clear" || s.op == "clearvars") {
                    bool all = true;
                    for (const std::string_view w : str_split(s.words, ' ')) {
                        if (w.empty() || w.starts_with("-")) continue;
                        if (w == "all") break;
                        all = false;
                        if (const auto it = vars.find(w); it != vars.end()) vars.erase(it);
                    }
                    if (all && s.op == "clear") vars.clear();
                    else if (all) let_go();
                } else if (s.op == "load" || s.op == "run") let_go();
                break;
            case MatStmt::kGlobal:
            case MatStmt::kPersistent:
                for (const MatExpr& e : s.to) set(e.text, {});
                break;
            case MatStmt::kAssign: assign(s); break;
            case MatStmt::kFor:
            case MatStmt::kWhile: loop(s); break;
            case MatStmt::kIf:
            case MatStmt::kSwitch: {
                if (s.kind == MatStmt::kSwitch) of(s.value);
                MatVars out;
                bool any = false, rest = false;
                const MatVars before = vars;
                for (const MatBlock& b : s.blocks) {
                    vars = before;
                    if (b.when.kind == MatExpr::kUnknown) rest = true;
                    else of(b.when);
                    walk(b.body, false);
                    if (leaves(b.body, false)) continue;
                    if (any) mat_join(out, vars);
                    else out = std::move(vars);
                    any = true;
                }
                if (!any) vars = before;
                else {
                    vars = std::move(out);
                    if (!rest) mat_join(vars, before);
                }
                break;
            }
            case MatStmt::kTry: {
                const MatVars before = vars;
                walk(s.blocks[0].body, false);
                MatVars after = vars;
                mat_join(vars, before);
                for (const MatExpr& e : s.to) set(e.text, {});
                walk(s.blocks[1].body, false);
                if (leaves(s.blocks[1].body, false)) vars = std::move(after);
                else mat_join(vars, after);
                break;
            }
            case MatStmt::kSpmd:
                for (const MatBlock& b : s.blocks) walk(b.body, true);
                break;
            default: break;
        }
    }

    void loop(const MatStmt& s) {
        Loop l{.stmt = &s, .before = vars, .set = {}, .changed = {}, .counters = {}, .cut = {}, .var = {}, .blocks = blocks_.size()};
        MatShape each;
        if (s.kind == MatStmt::kFor) {
            const MatShape over = of(s.value);
            if (over.is_row() || over.is_scalar()) each = MatShape::scalar();
            else if (over.is_column()) each = over, each.here = false;
            const MatExpr& r = s.value;
            const bool down = r.kids.size() == 3 && r.kids[1].is(MatExpr::kUnary, "-");
            if (r.kind == MatExpr::kRange && !down) l.var = s.to[0].text;
            const std::string& n = over.cols.count;
            l.few = over.kind == MatShape::kEmpty || over.is_scalar() || (over.is_row() && !n.empty() && n.size() < 4 && n.find_first_not_of("0123456789") == std::string::npos && std::stol(n) < kFewRounds);
        }
        const std::vector<MatStmt>& body = s.blocks[0].body;
        if (s.kind == MatStmt::kFor) l.set.insert(mat_base(s.to[0]));
        mat_targets(body, [&](const MatExpr& e, const MatStmt& at) {
            const std::string name = mat_base(e);
            if (name.empty()) return;
            l.set.insert(name);
            if (e.kind != MatExpr::kName) l.changed.insert(name);
            if (at.kind != MatStmt::kAssign || at.to.size() != 1) return;
            const MatExpr& v = at.value;
            if (e.kind == MatExpr::kName && ((at.op == "+" && v.kind == MatExpr::kNumber) || (at.op.empty() && v.is(MatExpr::kBinary, "+") && near(v, name)))) l.counters.insert(name);
            // x(1) = [], x = x(2:end): it does not only grow.
            if ((e.kind == MatExpr::kCall && v.kind == MatExpr::kMatrix && v.kids.empty()) || (e.kind == MatExpr::kName && v.callee() == name)) l.cut.insert(mat_base(e));
        });

        const bool say = std::exchange(say_, false), first = std::exchange(first_, false);
        const bool wild = wild_;
        MatVars in = vars;
        loops_.push_back(std::move(l));
        const auto round = [&] {
            vars = in;
            if (s.kind == MatStmt::kFor && s.to[0].kind == MatExpr::kName) set(s.to[0].text, each);
            else of(s.value);
            walk(body, true);
        };
        bool settled = false;
        for (int k = 0; k < 4 && !settled; ++k) {
            first_ = k == 0 && (say || first);  // (the sizes it starts with are what its first round has)
            round();
            first_ = false;
            MatVars next = in;
            mat_join(next, vars);
            settled = next == in;
            in = std::move(next);
        }
        if (!settled)
            for (const std::string& name : loops_.back().set) in[name] = MatShape();
        if (say) {
            say_ = true, wild_ = wild;
            round();
            mat_join(vars, in);
        } else vars = std::move(in);
        say_ = say, first_ = first;
        loops_.pop_back();
    }

    void set(const std::string& name, MatShape s) {
        if (name.empty()) return;
        s.turned |= s.here, s.here = false;
        s.version = ++versions_;
        // (How many it has, by its own name, for another made as long.)
        const std::string own = "numel(" + name + "#" + std::to_string(s.version) + ")";
        if (s.is_row() && s.cols.count.empty()) s.cols.count = own;
        if (s.is_column() && s.rows.count.empty()) s.rows.count = own;
        vars[name] = std::move(s);
    }

    void assign(const MatStmt& s) {
        MatShape v = of(s.value);
        if (s.to.size() == 1 && !s.op.empty()) {
            const std::string op = s.op == "*" || s.op == "/" ? "*" : s.op;
            const MatShape was = of(s.to[0]);
            if (op == "*") v = v.is_scalar() ? was : MatShape();
            else v = together(was, v, &s.to[0], op, &s.to[0], &s.value);
        }
        if (s.to.size() == 1) grows(s);
        const std::string_view f = s.value.callee();
        for (size_t k = 0; k < s.to.size(); ++k) {
            const MatExpr& e = s.to[k];
            if (e.kind == MatExpr::kName) {
                MatShape x = k == 0 ? v : MatShape();
                if (s.to.size() > 1 && f == "size") x = MatShape::scalar();
                set(e.text, std::move(x));
                if (!(s.to.size() == 1 && mat_mentions(s.value, e.text)) && s.op.empty()) blocks_.back().fresh.insert(e.text);
            } else change(e, s);
        }
    }

    // x(i) = v: x after it.
    void change(const MatExpr& e, const MatStmt& s) {
        std::vector<MatShape> subs;
        if (e.kind == MatExpr::kCall || e.kind == MatExpr::kCell)
            for (size_t k = 1; k < e.kids.size(); ++k) subs.push_back(of(e.kids[k]));
        const MatExpr* in = &e;  // (what is in front of an index further in: s(k).x(i))
        while (!in->kids.empty() && in->kids[0].kind != MatExpr::kName) {
            in = &in->kids[0];
            if (in->kind == MatExpr::kCall)
                for (size_t k = 1; k < in->kids.size(); ++k) of(in->kids[k]);
        }
        const std::string name = mat_base(e);
        if (name.empty()) return;
        const auto it = vars.find(name);
        const bool direct = (e.kind == MatExpr::kCall || e.kind == MatExpr::kCell) && e.kids[0].kind == MatExpr::kName;
        if (it == vars.end()) {
            MatShape x;
            if (direct && !wild_ && !fn_.shares) x = first(e, subs);
            return set(name, x);
        }
        MatShape x = it->second;
        if (!direct) return set(name, x.kind == MatShape::kSize ? x : MatShape());
        if (x.gpu && e.kind == MatExpr::kCall) one_at_a_time(e, subs, true);
        by_find(e);
        const bool gone = s.value.kind == MatExpr::kMatrix && s.value.kids.empty();
        if (x.kind == MatShape::kEmpty) x = first(e, subs);
        else if (x.is_scalar()) {
            if (!(subs.size() == 1 && e.kids[1].is(MatExpr::kNumber, "1"))) x = MatShape();
        } else if (gone || std::any_of(e.kids.begin() + 1, e.kids.end(), past_end)) x.rows.count.clear(), x.cols.count.clear();
        set(name, x);
    }
    // An array made by its first element set: x(k) a row, x(k, 1) a column.
    MatShape first(const MatExpr& e, const std::vector<MatShape>& subs) const {
        if (!std::ranges::all_of(subs, [](const MatShape& x) { return x.is_scalar(); })) return {};
        const auto one = [&](size_t k) { return e.kids[k].is(MatExpr::kNumber, "1"); };
        if (subs.size() == 1) return one(1) ? MatShape::scalar() : MatShape::row();
        if (subs.size() != 2) return {};
        return one(1) && one(2) ? MatShape::scalar() : one(1) ? MatShape::row() : one(2) ? MatShape::column() : MatShape();
    }

    // ---- arrays that grow

    bool parallel_inside(size_t loop) const {
        for (size_t k = loop; k < loops_.size(); ++k)
            if (loops_[k].stmt->parallel) return true;
        return false;
    }
    bool reset_in(const Loop& l, const std::string& name) const {
        for (size_t k = l.blocks; k < blocks_.size(); ++k)
            if (blocks_[k].fresh.contains(name)) return true;
        return false;
    }
    // The same array each round of the loop: nothing its place is said by is set in it.
    bool same_place(const MatExpr& e, const Loop& l) const {
        const std::string base = mat_base(e);
        std::vector<const MatExpr*> names;
        mat_names(e, names);
        return std::ranges::none_of(names, [&](const MatExpr* n) { return n->text != base && l.set.contains(n->text); });
    }

    void grows(const MatStmt& s) {
        if (loops_.empty() || !say_) return;
        const MatExpr& e = s.to[0];
        const Loop& in = loops_.back();
        const std::string base = mat_base(e);
        if (base.empty() || leaves(*blocks_.back().body, true) || in.few) return;
        const bool gone = s.value.kind == MatExpr::kMatrix && s.value.kids.empty();
        // x(end + 1) = v, s(k).list{end + 1} = v
        for (const MatExpr* a = &e; !a->kids.empty() && !gone; a = &a->kids[0]) {
            if ((a->kind != MatExpr::kCall && a->kind != MatExpr::kCell) || std::none_of(a->kids.begin() + 1, a->kids.end(), past_end)) continue;
            if (!in.cut.contains(base) && !reset_in(in, base) && !in.stmt->parallel && same_place(a->kids[0], in)) grown(e, a->kids[0], sized(*a, e), in);
            return;
        }
        // x = [x, v], x = cat(1, x, v)
        const std::string mine = source(e);
        const MatExpr& v = s.value;
        const auto is_it = [&](const MatExpr& x) { return x.kind == e.kind && source(x) == mine; };
        const std::string_view f = v.callee();
        bool joined = false;
        if (v.kind == MatExpr::kMatrix || v.kind == MatExpr::kCellArray) {
            size_t n = 0;
            for (const MatExpr& r : v.kids) n += r.kids.size(), joined |= v.kind == MatExpr::kMatrix && std::ranges::any_of(r.kids, is_it);
            joined &= n > 1;
        } else if ((f == "horzcat" || f == "vertcat" || f == "cat" || f == "strcat") && v.args() > 1)
            joined = std::any_of(v.kids.begin() + 1, v.kids.end(), is_it);
        if (joined && s.op.empty()) {
            if (!in.cut.contains(base) && !reset_in(in, base) && !in.stmt->parallel && same_place(e, in)) grown(e, e, words(v) ? "" : f == "vertcat" || (f.empty() && v.kids.size() > 1) ? "zeros(#, 1)" : "zeros(1, #)", in);
            return;
        }
        // x(i) = v, x with no size before the loop i goes up in
        const MatExpr* a = &e;
        while (!a->kids.empty() && a->kids[0].kind != MatExpr::kName) a = &a->kids[0];
        if ((a->kind != MatExpr::kCall && a->kind != MatExpr::kCell) || gone || fn_.shares || wild_) return;
        for (size_t k = 0; k < loops_.size(); ++k) {
            const Loop& l = loops_[k];
            const bool up = std::any_of(a->kids.begin() + 1, a->kids.end(), [&](const MatExpr& x) {
                return (!l.var.empty() && near(x, l.var)) || std::ranges::any_of(l.counters, [&](const std::string& c) { return near(x, c); });
            });
            if (!up || l.few || l.cut.contains(base) || reset_in(l, base) || parallel_inside(k)) continue;
            const auto was = l.before.find(base);
            if (was != l.before.end() && was->second.kind != MatShape::kEmpty && !was->second.is_scalar()) continue;
            return grown(e, a->kids[0], sized(*a, e), l);
        }
    }

    // What makes an array of the full size (#: how many), the one that `a` is an index of; `e`: the whole target.
    static std::string sized(const MatExpr& a, const MatExpr& e) {
        const std::string make = a.kind == MatExpr::kCell ? "cell(" : "zeros(";
        if (e.kind == MatExpr::kField && a.kind == MatExpr::kCall) return "repmat(struct(\xE2\x80\xA6), 1, #)";
        if (a.args() != 2) return make + "1, #)";
        if (past_end(a.kids[2]) || a.kids[1].kind == MatExpr::kColon) return make + (a.kids[1].is(MatExpr::kNumber, "1") ? "1" : "\xE2\x80\xA6") + ", #)";
        return make + "#, " + (a.kids[2].is(MatExpr::kNumber, "1") ? "1)" : "\xE2\x80\xA6)");
    }
    // Text put together: [s 'abc'], [s sprintf(...)].
    static bool words(const MatExpr& v) {
        static constexpr std::string_view kText[] = {"sprintf", "num2str", "char", "int2str", "mat2str", "strcat"};
        if (v.kind == MatExpr::kText || std::ranges::find(kText, v.callee()) != std::end(kText)) return true;
        return (v.kind == MatExpr::kMatrix || v.kind == MatExpr::kRow) && std::ranges::any_of(v.kids, words);
    }

    void grown(const MatExpr& at, const MatExpr& what, std::string make, const Loop& l) {
        std::string n = "n";
        const MatExpr& r = l.stmt->value;
        if (l.stmt->kind == MatStmt::kFor && r.kind == MatExpr::kRange && r.kids.size() == 2 && r.kids[0].is(MatExpr::kNumber, "1")) n = shown(r.kids[1]);
        std::string how = "collect the pieces in a cell array, and join them once after the loop";
        if (const size_t k = make.find('#'); k != std::string::npos)
            how = "give it its full size before the loop, such as " + make.replace(k, 1, n) + (l.stmt->kind == MatStmt::kWhile ? ", and cut it down after" : "");
        say(at, "AGROW", shown(what) + " grows each time round the loop, and MATLAB may copy all of it to make room: " + how);
    }

    // ---- copies

    // x(find(c)): the condition itself picks the same.
    void by_find(const MatExpr& e) {
        for (size_t k = 1; k < e.kids.size(); ++k) {
            const MatExpr& x = e.kids[k];
            if (x.callee() == "find" && !vars.contains("find") && x.args() == 1 && logical(x.kids[1]))
                say(x, "FNDSB", "find makes a list of positions here only to index with it: index with the condition itself, " + shown(e.kids[0]) + "(" + shown(x.kids[1]) + ")");
        }
    }

    // Whether what is being read is read every round of the innermost loop, and is the same in each.
    const Loop* same_each_round(const MatExpr& e) const {
        if (loops_.empty() || !say_ || fn_.shares || wild_) return nullptr;
        const Loop& l = loops_.back();
        if (l.few || blocks_.size() != l.blocks + 1) return nullptr;
        std::vector<const MatExpr*> names;
        mat_names(e, names);
        static constexpr std::string_view kPure[] = {"end", "numel", "size", "length", "gpuArray", "gather", "oclArray", "ocl_to_octave"};
        for (const MatExpr* n : names)
            if (l.set.contains(n->text) || (!vars.contains(n->text) && std::ranges::find(kPure, n->text) == std::end(kPure))) return nullptr;
        return &l;
    }

    void on_index(const MatExpr& e, const MatShape& base, const std::vector<MatShape>& subs) override {
        if (e.kind != MatExpr::kCall) return;
        if (e.kids[0].kind == MatExpr::kName) by_find(e);
        if (base.gpu) one_at_a_time(e, subs, false);
        // The same slice taken again.
        if (subs.size() < 2 || e.kids[0].kind != MatExpr::kName) return;
        const auto kind = [&](MatExpr::Kind k) { return std::count_if(e.kids.begin() + 1, e.kids.end(), [&](const MatExpr& x) { return x.kind == k; }); };
        const auto whole = static_cast<size_t>(kind(MatExpr::kColon));
        if ((!whole && !kind(MatExpr::kRange)) || whole == subs.size()) return;
        const Loop* l = same_each_round(e);
        if (!l) return;
        // (A fresh copy each round, to be changed: meant.)
        const std::string mine = source(e);
        bool work = false;
        mat_targets(l->stmt->blocks[0].body, [&](const MatExpr& t, const MatStmt& s) {
            work |= t.kind == MatExpr::kName && s.kind == MatStmt::kAssign && s.value.kind == MatExpr::kCall && s.value.at == e.at && l->changed.contains(t.text);
        });
        if (!work) say(e, "copy", shown(e) + " is copied out of " + e.kids[0].text + " again each time round the loop, and nothing in it changes: take it once, before the loop");
    }

    // ---- the GPU

    void one_at_a_time(const MatExpr& e, const std::vector<MatShape>& subs, bool written) {
        if (loops_.empty() || !say_ || subs.empty() || !std::ranges::all_of(subs, [](const MatShape& x) { return x.is_scalar(); })) return;
        const Loop& l = loops_.back();
        if (l.few || std::none_of(e.kids.begin() + 1, e.kids.end(), [&](const MatExpr& x) {
                std::vector<const MatExpr*> names;
                mat_names(x, names);
                return std::ranges::any_of(names, [&](const MatExpr* n) { return l.set.contains(n->text); });
            }))
            return;
        const std::string name = shown(e.kids[0]);
        if (!told_.insert(name + "@" + std::to_string(l.stmt->line) + ":" + std::to_string(l.stmt->col)).second) return;
        say(e, "gpu", name + " is on the GPU, and this loop " + (written ? "sets" : "reads") + " it an element at a time, each a call of its own with nothing run in parallel: work on the whole array at once, or gather it before the loop");
    }

    void on_call(const MatExpr& e, std::string_view f, const std::vector<MatShape>& args) override {
        const MatGpu *to = mat_gpu_to(f), *from = mat_gpu_from(f);
        if ((to || from) && args.size() == 1 && e.kids[1].kind != MatExpr::kNumber && same_each_round(e) && !args[0].is_scalar())
            say(e, "gpu", shown(e) + (to ? " sends the same data to the GPU" : " brings the same data back from the GPU") + " each time round the loop: do it once, before the loop");
        if (f != "arrayfun" || args.size() < 2) return;
        if (std::none_of(args.begin() + 1, args.end(), [](const MatShape& s) { return s.gpu && s.gpu->elementwise; })) return;
        const MatExpr& what = e.kids[1];
        const std::string where = "arrayfun runs this function on the GPU (line " + std::to_string(e.line) + "), an element at a time in parallel, and there it cannot ";
        if (what.kind == MatExpr::kAnon) return on_gpu(what.kids[0], where);
        for (const MatFunction& fn : file_.functions)
            if ((what.kind == MatExpr::kHandle || what.kind == MatExpr::kText) && fn.name == what.text) on_gpu(fn.body, where);
    }

    // What a function run on the GPU for each element may not do.
    void on_gpu(const MatExpr& e, const std::string& where) {
        size_t n = 0;
        for (const MatExpr& r : e.kids) n += e.kind == MatExpr::kMatrix ? r.kids.size() : 0;
        if ((e.kind == MatExpr::kMatrix && n != 1) || e.kind == MatExpr::kCellArray) return say(e, "gpu", where + "make an array: work on single values");
        static constexpr std::string_view kArrays[] = {"cat", "horzcat", "vertcat", "reshape", "repmat", "linspace"};
        static constexpr std::string_view kOut[] = {"fprintf", "disp", "gather", "eval", "feval", "arrayfun", "cellfun"};
        const std::string_view f = e.callee();
        if (std::ranges::find(kArrays, f) != std::end(kArrays) || ((f == "zeros" || f == "ones") && e.args() && e.kids[1].kind != MatExpr::kText))
            return say(e, "gpu", where + "make an array (" + std::string(f) + "): work on single values");
        if (std::ranges::find(kOut, f) != std::end(kOut)) return say(e, "gpu", where + "call " + std::string(f));
        for (const MatExpr& k : e.kids) on_gpu(k, where);
    }
    void on_gpu(const std::vector<MatStmt>& body, const std::string& where) {
        for (const MatStmt& s : body) {
            MatExpr at;
            at.line = s.line, at.col = s.col;
            if (s.kind == MatStmt::kTry) say(at, "gpu", where + "use try");
            if (s.kind == MatStmt::kGlobal || s.kind == MatStmt::kPersistent) say(at, "gpu", where + "use global or persistent variables");
            if (s.kind == MatStmt::kSpmd || (s.kind == MatStmt::kFor && s.parallel)) say(at, "gpu", where + "use parfor or spmd");
            for (const MatExpr& e : s.to)
                if (e.kind == MatExpr::kCall) say(e, "gpu", where + "set an element of an array (" + shown(e) + "): work on single values");
            on_gpu(s.value, where);
            for (const MatBlock& b : s.blocks) on_gpu(b.when, where), on_gpu(b.body, where);
        }
    }

    // ---- a row and a column

    static std::string many(const std::string& count, const char* unknown) {
        // (Its own name's count, numel(x), says nothing.)
        return count.empty() || count.starts_with("numel(") || count.starts_with("size(") ? unknown : mat_count_shown(count);
    }
    void on_expand(const MatExpr& at, std::string_view op, const MatExpr& left, const MatShape& a, const MatExpr& right, const MatShape& b) override {
        if (!say_ && !first_) return;
        const MatExpr &r = a.is_row() ? left : right, &c = a.is_row() ? right : left;
        const std::string &across = a.is_row() ? a.cols.count : b.cols.count, &down = a.is_row() ? b.rows.count : a.rows.count;
        const bool equal = !across.empty() && across == down;
        const std::string n = many(across, "N"), m = many(down, equal ? "N" : "M");
        to_.push_back({at.line, at.col, "expand", shown(r) + " is a row (1\xC3\x97" + n + ") and " + shown(c) + " a column (" + m + "\xC3\x97" "1), so " + std::string(op) + " takes every pair of them, " + m + "\xC3\x97" + n +
                              ": turn one with .' to take them element by element"});
    }

    // ---- y = x, y changed, x not read again

    void copies() {
        if (fn_.name.empty() || fn_.shares || wild_) return;
        Names shared;
        mat_targets(fn_.body, [&](const MatExpr& e, const MatStmt& s) {
            if (s.kind == MatStmt::kGlobal || s.kind == MatStmt::kPersistent) shared.insert(e.text);
        });
        for (size_t k = 0; k < fn_.body.size(); ++k) {  // (outside loops and branches: what comes after is what is written after)
            const MatStmt& s = fn_.body[k];
            if (s.kind != MatStmt::kAssign || !s.op.empty() || s.to.size() != 1 || s.to[0].kind != MatExpr::kName || s.value.kind != MatExpr::kName) continue;
            const std::string &x = s.value.text, &y = s.to[0].text;
            if (x == y || shared.contains(x) || !vars.contains(x) || vars.find(x)->second.is_scalar()) continue;
            const std::span<const MatStmt> rest = std::span(fn_.body).subspan(k + 1);
            bool changed = false;
            mat_targets(rest, [&](const MatExpr& e, const MatStmt&) { changed |= e.kind == MatExpr::kCall && mat_base(e) == y; });
            if (!changed || used(rest, x) || std::ranges::find(fn_.out, x) != fn_.out.end()) continue;
            const auto in = std::ranges::find(fn_.in, x);
            if (in == fn_.in.end()) {
                say(s.value, "copy", "All of " + x + " is copied when " + y + " is changed, though " + x + " is not read again: change " + x + " itself");
                continue;
            }
            const u32 line = in_place(static_cast<size_t>(in - fn_.in.begin()), y);
            if (line) say(s.value, "copy", "All of " + x + " is copied when " + y + " is changed, though line " + std::to_string(line) + " puts the result back in what it passes: give the parameter and the output one name, and MATLAB changes it in place");
        }
    }
    static bool used(std::span<const MatStmt> body, const std::string& name) {
        return std::ranges::any_of(body, [&](const MatStmt& s) {
            return mat_mentions(s.value, name) || std::ranges::any_of(s.to, [&](const MatExpr& e) { return mat_mentions(e, name); }) ||
                   (s.kind == MatStmt::kCommand && s.words.find(name) != std::string::npos) ||
                   std::ranges::any_of(s.blocks, [&](const MatBlock& b) { return mat_mentions(b.when, name) || used(b.body, name); });
        });
    }
    // The line of a call a = f(.., a, ..) in one of the file's functions (0: none), a the parameter and `out` the output.
    u32 in_place(size_t param, const std::string& out) const {
        const auto o = std::ranges::find(fn_.out, out);
        if (o == fn_.out.end()) return 0;
        const auto k = static_cast<size_t>(o - fn_.out.begin());
        u32 line = 0;
        for (const MatFunction& f : file_.functions) {
            if (f.name.empty()) continue;
            mat_targets(f.body, [&](const MatExpr& e, const MatStmt& s) {
                if (line || s.kind != MatStmt::kAssign || s.value.callee() != fn_.name || s.value.args() <= param || s.to.size() <= k || &s.to[k] != &e) return;
                if (e.kind == MatExpr::kName && s.value.kids[param + 1].is(MatExpr::kName, e.text)) line = s.line;
            });
        }
        return line;
    }

    std::string_view text_;
    const MatSource& file_;
    const MatFunction& fn_;
    std::vector<MatlabCheck>& to_;
    std::vector<Loop> loops_;
    std::vector<Block> blocks_;
    Names told_;
    size_t steps_ = 0;
    u32 versions_ = 0;
    bool say_ = true, wild_ = false;
    bool first_ = false;  // (a loop's first round, for sizes alone)
};

}  // namespace

void matlab_flow_checks(std::string_view text, const MatSource& file, const MatFunction& fn, std::vector<MatlabCheck>& to) { Flow(text, file, fn, to).run(); }

}  // namespace blit

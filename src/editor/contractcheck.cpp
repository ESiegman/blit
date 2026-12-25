// The files of a project put together (contracts.hpp): each function's rules,
// from its declaration, its definition and what is said beside both; then
// every function's body walked, statement by statement, with the locks held
// on the way, and each call looked at against what it calls asks for.
#include <algorithm>
#include <optional>
#include <set>
#include <tuple>
#include <unordered_map>
#include <utility>

#include "contractexpr.hpp"
#include "contractparts.hpp"
#include "strutil.hpp"
#include "threadcalls.hpp"

namespace blit {

namespace {

using Rule = ContractRule;
using Strings = std::vector<std::string>;
using Variable = ContractFile::Variable;
constexpr int kNoFunction = -1;

bool has(const Strings& all, std::string_view w) { return std::ranges::find(all, w) != all.end(); }
std::string shown(const std::string& lock) { return lock.starts_with("*.") ? lock.substr(2) : lock; }
std::string root_of(std::string_view place) { return std::string(place.substr(0, place.find_first_of(".["))); }

// A rule, and the names its parameters have where it is written.
struct FunctionRule {
    Rule rule;
    Strings params;
};
struct Function {
    ContractFunction is;
    struct Part {
        size_t file, sig;
    };
    std::vector<Part> parts;  // its declarations and definition
    size_t defined = kNoWord;  // which of the parts has the body
    std::vector<FunctionRule> rules;
    Strings takes, lets_go;   // what its body does to locks, where no rule says it
    bool own = false;         // its file's own
    bool made = false;        // a constructor or a destructor
    bool unchecked = false;
    bool any(Rule::What w) const {
        return std::ranges::any_of(rules, [&](const FunctionRule& r) { return r.rule.what == w; });
    }
};

struct Hold {
    bool shared = false, sure = true;
};
struct State {
    std::map<std::string, Hold> locks;
    bool dead = false;     // nothing gets here
    bool unknown = false;  // a lock may be held that isn't seen
};
State joined(const State& a, const State& b) {
    if (a.dead) return b;
    if (b.dead) return a;
    State s = a;
    s.unknown = a.unknown || b.unknown;
    for (auto& [l, h] : s.locks) {
        const auto o = b.locks.find(l);
        if (o == b.locks.end()) h.sure = false;
        else h = {h.shared || o->second.shared, h.sure && o->second.sure};
    }
    for (const auto& [l, h] : b.locks)
        if (!s.locks.contains(l)) s.locks[l] = {h.shared, false};
    return s;
}
enum class Held : u8 { kYes, kReading, kMaybe, kOther, kNo };  // (kOther: one of the same name, of something else)
Held held(const State& s, const std::string& lock, std::string* other = nullptr) {
    if (lock.empty()) {
        for (const auto& [l, h] : s.locks)
            if (h.sure) return Held::kYes;
        return s.unknown || !s.locks.empty() ? Held::kMaybe : Held::kNo;
    }
    auto it = s.locks.find(lock);
    // (Queue::mu: whichever queue's.)
    if (it == s.locks.end())
        it = std::ranges::find_if(s.locks, [&](const auto& l) { return (lock.starts_with("*.") || l.first.starts_with("*.")) && last_part(l.first) == last_part(lock); });
    if (it != s.locks.end()) return !it->second.sure ? Held::kMaybe : it->second.shared ? Held::kReading : Held::kYes;
    if (s.unknown) return Held::kMaybe;
    for (const auto& [l, h] : s.locks)
        if (l != kIrqLock && last_part(l) == last_part(lock)) {
            if (other) *other = l;
            return Held::kOther;
        }
    return Held::kNo;
}

// A call as it was met.
struct Site {
    std::vector<int> to;
    size_t file = 0;
    u32 line = 0, col = 0;
    std::string object;  // what it is a method of ("": the caller's own object, or none)
    bool placed = true;  // (false: what it is a method of can't be named)
    Strings args;        // each argument's place ("" where it is none)
    State state;
    bool follows = true;  // the calls in it run where the caller does (not in a function handed on)
};
// What runs as one: a function's body, or a thread's written in place.
struct Unit {
    int function = kNoFunction;
    size_t file = 0;
    std::string label;
    std::vector<Site> sites;
};
struct Start {  // a thread, or an interrupt's handler
    size_t unit = kNoWord;
    std::vector<int> functions;
    bool interrupt = false;
    std::string why;
};
// A lock that isn't held in a function: broken only if its callers don't hold it either.
struct Pending {
    size_t unit = 0;
    std::string lock;
    ContractBreach breach;
};

class Project {
public:
    explicit Project(const std::vector<std::shared_ptr<const ContractFile>>& files) : files_(files) {}

    ContractReport run() {
        for (const auto& f : files_) r_.paths.push_back(f->path);
        variables();
        functions();
        rules();
        bodies();
        callers();
        threads();
        finish();
        return std::move(r_);
    }

private:
    friend class Walker;

    // ------------------------------------------------------------ what there is

    struct VarRef {
        size_t file, at;
    };
    const Variable& var(const VarRef& v) const { return files_[v.file]->variables[v.at]; }

    // Whether a variable and a rule for one of its name are of one class: two
    // files can each have a class of that name.
    bool rule_for(const Variable& v, const ContractData& d, size_t file) const {
        const auto& all = variables_.at(v.cls).at(v.name);
        if (v.cls.empty() || all.size() < 2) return true;
        const auto here = std::ranges::find_if(all, [&](const VarRef& r) { return r.file == file; });
        return here != all.end() && here->file == d.file;
    }
    // A class's variable, or its bases'; "" the project's own outside classes. Null: none, or more than one.
    const Variable* variable(const std::string& cls, std::string_view name, size_t file, int deep = 0) const {
        const auto c = variables_.find(cls);
        if (c != variables_.end())
            if (const auto v = c->second.find(name); v != c->second.end()) {
                const Variable* one = nullptr;
                for (const VarRef& r : v->second) {
                    if (r.file == file) return &var(r);
                    if (one && one->types != var(r).types) return nullptr;
                    if (!one || one->lock.empty()) one = &var(r);
                }
                return one;
            }
        if (cls.empty() || deep > 6) return nullptr;
        if (const auto b = bases_.find(cls); b != bases_.end())
            for (const std::string& base : b->second)
                if (const Variable* v = variable(base, name, file, deep + 1)) return v;
        return nullptr;
    }
    bool is_class(const std::string& name) const { return classes_.contains(name); }
    // The class a value of these types is: itself, or (`inside`) what it points to or holds.
    std::string class_of(const Strings& types, bool inside) const {
        if (types.empty()) return {};
        if (is_class(types[0])) return types[0];
        if (const auto a = aliases_.find(types[0]); a != aliases_.end() && is_class(a->second)) return a->second;
        if (inside)
            for (size_t i = 1; i < types.size(); ++i)
                if (is_class(types[i])) return types[i];
        return {};
    }
    bool lock_types(const Strings& types) const { return std::ranges::any_of(types, [](const std::string& t) { return lock_type(t); }) || (!types.empty() && locks_.contains(types[0])); }

    void variables() {
        std::map<std::string, std::set<std::string>> alias;
        for (size_t f = 0; f < files_.size(); ++f) {
            const ContractFile& file = *files_[f];
            for (size_t v = 0; v < file.variables.size(); ++v) variables_[file.variables[v].cls][file.variables[v].name].push_back({f, v});
            for (const auto& [c, b] : file.bases) bases_[c].insert(bases_[c].end(), b.begin(), b.end());
            guards_.insert(file.guards.begin(), file.guards.end());
            for (const SigScope& s : file.sigs.scopes)
                if (s.is_class) {
                    const std::string last = s.name.substr(s.name.rfind(':') + 1);
                    if (!last.empty()) classes_.insert(last.substr(0, last.find('<')));
                }
            for (const Variable& v : file.variables)
                if (!v.cls.empty()) classes_.insert(v.cls);
            for (const auto& [n, to] : file.sigs.aliases) {
                std::string last;
                for (size_t i = 0; i < to.to.size() && to.to[i] != "<"; ++i)
                    if (std::isalpha(static_cast<unsigned char>(to.to[i][0])) || to.to[i][0] == '_') last = to.to[i];
                alias[n].insert(last.substr(last.rfind(':') + 1));
            }
            for (const auto& [n, value] : file.constants) {
                const auto [it, fresh] = constants_.emplace(n, value);
                if (!fresh && it->second != value) it->second.clear();  // (two of the name)
            }
        }
        for (const auto& [n, to] : alias)
            if (to.size() == 1) aliases_[n] = *to.begin();
    }

    void functions() {
        std::map<std::string, int> known;
        std::map<std::string, std::vector<int>> alike;
        for (size_t f = 0; f < files_.size(); ++f) {
            const SigFile& sigs = files_[f]->sigs;
            for (size_t n = 0; n < sigs.sigs.size(); ++n) {
                const Signature& s = sigs.sigs[n];
                std::string key = (s.own ? files_[f]->path : std::string()) + "|" + s.scope + "|" + s.name;
                const std::string by_name = key + "/" + std::to_string(s.params.size());
                for (const SigParam& p : s.params) {
                    key += "|";
                    for (const std::string& w : p.type) key += w + " ";
                }
                key += s.quals_text;
                const auto [it, fresh] = known.emplace(key, static_cast<int>(functions_.size()));
                if (fresh) {
                    Function fn;
                    fn.is.cls = files_[f]->cls_of(s), fn.is.name = s.name.substr(0, s.name.find('<')), fn.is.scope = s.scope;
                    if (s.name.starts_with("operator")) fn.is.name = s.name;
                    fn.own = s.own;
                    functions_.push_back(std::move(fn));
                    alike[by_name].push_back(it->second);
                }
                Function& fn = functions_[static_cast<size_t>(it->second)];
                if (s.defined && s.brace && fn.defined == kNoWord) fn.defined = fn.parts.size();
                fn.parts.push_back({f, n});
            }
        }
        // (A declaration and a definition that write a type two ways are one, where there is only one of each.)
        for (const auto& [name, all] : alike) {
            if (all.size() != 2) continue;
            Function &a = functions_[static_cast<size_t>(all[0])], &b = functions_[static_cast<size_t>(all[1])];
            if ((a.defined == kNoWord) == (b.defined == kNoWord)) continue;
            Function &to = a.defined != kNoWord ? a : b, &from = a.defined != kNoWord ? b : a;
            to.parts.insert(to.parts.end(), from.parts.begin(), from.parts.end());
            if (to.is.cls.empty()) to.is.cls = from.is.cls;
            from.parts.clear();
        }
        for (size_t i = 0; i < functions_.size(); ++i) {
            Function& fn = functions_[i];
            if (fn.parts.empty()) continue;
            const Function::Part& at = fn.parts[fn.defined == kNoWord ? 0 : fn.defined];
            const Signature& s = files_[at.file]->sigs.sigs[at.sig];
            fn.is.file = at.file;
            fn.is.line = files_[at.file]->line_at(s.named.a);
            for (const Function::Part& p : fn.parts) {
                const Signature& o = files_[p.file]->sigs.sigs[p.sig];
                if (fn.is.cls.empty()) fn.is.cls = files_[p.file]->cls_of(o);
                fn.is.nothrow = fn.is.nothrow || o.noexcept_words == SigWords{"noexcept"};
                size_t least = o.params.size();
                while (least > 0 && !o.params[least - 1].value.empty()) --least;
                fn.is.least = &p == &fn.parts[0] ? least : std::min(fn.is.least, least);
                const std::string_view in = std::string_view(files_[p.file]->text).substr(o.inside.a, o.inside.b - o.inside.a);
                fn.is.variadic = fn.is.variadic || str_trim(in).ends_with("...") || !o.plain;
            }
            for (const SigParam& p : s.params) fn.is.params.push_back(p.called);
            const bool ends = fn.is.name.starts_with('~');
            fn.made = !fn.is.cls.empty() && (fn.is.name == fn.is.cls || ends);
            if (ends && s.noexcept_words.empty()) fn.is.nothrow = std::string_view(files_[at.file]->text).substr(s.noexcept_at.a, s.noexcept_at.b - s.noexcept_at.a).find("false") == std::string_view::npos;
            by_name_[fn.is.name].push_back(static_cast<int>(i));
        }
    }

    // Each function's rules, once each: the code's words before a comment's.
    void rules() {
        for (Function& fn : functions_) {
            for (const Function::Part& p : fn.parts) {
                const ContractFile& file = *files_[p.file];
                const Signature& s = file.sigs.sigs[p.sig];
                Strings params;
                for (const SigParam& q : s.params) params.push_back(q.called);
                CommentNames names;
                names.param = [&](std::string_view n) { return !n.empty() && has(params, n); };
                names.constant = [&](std::string_view n) { return constants_.contains(std::string(n)); };
                names.lock = [&](std::string_view place) { return is_lock(place, fn.is.cls, p.file, s); };
                std::vector<Rule> all = file.said[p.sig].rules;
                for (Rule& r : comment_rules(file.said[p.sig].comment, names)) all.push_back(std::move(r));
                for (Rule& r : all) {
                    r.file = p.file;
                    if (r.what == Rule::kUnchecked) {
                        fn.unchecked = true;
                        continue;
                    }
                    const auto same = [&](const FunctionRule& o) {
                        if (o.rule.column != r.column || o.rule.what != r.what) return false;
                        if (r.what == Rule::kSaid || r.what == Rule::kThrows) return o.rule.text == r.text;
                        return o.rule.args.size() == r.args.size() && std::ranges::equal(o.rule.args, r.args, [](const std::string& a, const std::string& b) { return bare(a) == bare(b); });
                    };
                    if (std::ranges::none_of(fn.rules, same)) fn.rules.push_back({std::move(r), params});
                }
            }
            std::ranges::stable_sort(fn.rules, {}, [](const FunctionRule& r) { return std::pair(r.rule.column, r.rule.from); });
        }
        // What locks guard: said on the data, or on the lock.
        for (const auto& [cls, all] : variables_)
            for (const auto& [name, refs] : all)
                for (const VarRef& at : refs) {
                    const Variable& v = var(at);
                    const auto lock = [&](std::string_view place) {
                        const Variable* const l = variable(cls, root_of(place), at.file);
                        return (l && lock_types(l->types)) || (lock_name(place) && variable("", root_of(place), at.file));
                    };
                    std::string by = v.lock;
                    if (by.empty() && !v.comment.empty()) by = comment_guard(v.comment, lock);
                    if (!by.empty() && by != name) guard(cls, name, std::move(by), v.pointee, v.lock.empty() ? Rule::kComment : Rule::kAnnotation, at.file, v.line);
                    if (lock_types(v.types))
                        for (const std::string& of : comment_guards(v.comment)) {
                            const Variable* const d = variable(cls, of, at.file);
                            if (!d || d == &v || d->cls != cls || (cls.empty() && std::ranges::none_of(all.at(of), [&](const VarRef& o) { return o.file == at.file; }))) break;
                            guard(cls, of, name, false, Rule::kComment, at.file, d->line);
                        }
                    for (const std::string& b : v.before) order_.insert({name, std::string(last_part(b))});
                    for (const std::string& a : v.after) order_.insert({std::string(last_part(a)), name});
                }
    }
    static std::string bare(const std::string& s) {
        std::string out = s;
        std::erase(out, ' ');
        if (const size_t at = out.find("NULL"); at != std::string::npos) out.replace(at, 4, "nullptr");
        return out;
    }
    void guard(const std::string& cls, const std::string& name, std::string lock, bool pointee, Rule::From from, size_t file, u32 line) {
        ContractData d;
        d.cls = cls, d.name = name, d.lock = std::move(lock), d.pointee = pointee, d.from = from, d.file = file, d.line = line;
        if (guarded_.emplace(std::pair(cls, name), d).second) r_.data.push_back(std::move(d));
    }
    const ContractData* guarded(const std::string& cls, const std::string& name) const {
        const auto it = guarded_.find({cls, name});
        return it == guarded_.end() ? nullptr : &it->second;
    }
    bool is_lock(std::string_view place, const std::string& cls, size_t file, const Signature& s) const {
        const std::string root = root_of(place);
        for (const SigParam& p : s.params)
            if (p.called == root) return lock_name(place) || std::ranges::any_of(p.type, [](const std::string& t) { return lock_type(t.substr(t.rfind(':') + 1)); });
        if (const Variable* v = variable(cls, root, file); v && (lock_types(v->types) || (root != place && lock_name(place)))) return true;
        const Variable* const g = variable("", root, file);
        return g && (lock_types(g->types) || (root != place && lock_name(place)));
    }

    // ------------------------------------------------------------ calls

    // q.mu(): q.mu_, where that is all it returns.
    std::string accessed(std::string p) const {
        for (size_t at = p.find("()"); at != std::string::npos; at = p.find("()", at + 1)) {
            const size_t dot = p.rfind('.', at), from = dot == std::string::npos ? 0 : dot + 1;
            const auto it = accessors_.find(p.substr(from, at - from));
            if (it == accessors_.end() || it->second.empty()) continue;
            p.replace(from, at + 2 - from, it->second);
            at = from;
        }
        return p;
    }

    // A place in a called function's terms (a lock's), in its caller's: a
    // parameter is what was given, a member is the object's. Nothing: it can't be said.
    std::optional<std::string> theirs(const std::string& place, const Function& fn, const Strings& params, const Site& at) const {
        std::optional<std::string> l = given(place, fn, params, at);
        if (l) *l = accessed(std::move(*l));
        return l;
    }
    std::optional<std::string> given(const std::string& place, const Function& fn, const Strings& params, const Site& at) const {
        // (A lock's own method that needs "the lock": itself.)
        if (place.empty() && lock_types({fn.is.cls})) return at.placed && !at.object.empty() ? std::optional(at.object) : std::nullopt;
        if (place.empty() || place == kIrqLock || place.starts_with("*.")) return place;
        const std::string root = root_of(place), rest = place.substr(root.size());
        if (const auto p = std::ranges::find(params, root); p != params.end() && !root.empty()) {
            const size_t n = static_cast<size_t>(p - params.begin());
            if (n >= at.args.size() || at.args[n].empty()) return std::nullopt;
            return at.args[n] + rest;
        }
        if (fn.is.cls.empty()) return place;
        if (root == "this") {
            if (!at.placed || at.object.empty()) return std::nullopt;
            return at.object + rest;
        }
        if (!variable(fn.is.cls, root, fn.is.file) && variable("", root, fn.is.file)) return place;
        if (!at.placed) return std::nullopt;
        return at.object.empty() ? place : at.object + "." + place;
    }
    // The same rule in the words of the function's definition, for its own body.
    std::string its_own(const std::string& place, const Function& fn, const Strings& params) const {
        const std::string root = root_of(place);
        if (const auto p = std::ranges::find(params, root); p != params.end() && !root.empty()) {
            const size_t n = static_cast<size_t>(p - params.begin());
            if (n < fn.is.params.size() && !fn.is.params[n].empty()) return fn.is.params[n] + place.substr(root.size());
        }
        return place;
    }

    bool waived(size_t file, u32 line) const { return files_[file]->waived.contains(line); }
    void found(ContractBreach b) {
        if (!waived(b.file, b.line)) r_.breaches.push_back(std::move(b));
    }

    void bodies();

    // Whether everyone seen to call a function has a lock when they do.
    bool callers_hold(int fn, const std::string& lock, std::set<int>* been, int deep) const {
        if (fn == kNoFunction || deep > 5) return false;
        if (!been->insert(fn).second) return true;  // (itself: the others decide)
        const Function& f = functions_[static_cast<size_t>(fn)];
        const auto to = called_.find(fn);
        if (to == called_.end() || started_.contains(fn)) return false;
        for (const auto& [u, s] : to->second) {
            const Site& at = units_[u].sites[s];
            const std::optional<std::string> l = theirs(lock, f, f.is.params, at);
            if (!l) continue;
            switch (held(at.state, *l)) {
                case Held::kNo:
                    if (!callers_hold(units_[u].function, *l, been, deep + 1)) return false;
                    break;
                case Held::kOther: return false;
                default: break;
            }
        }
        return true;
    }
    void callers() {
        for (size_t u = 0; u < units_.size(); ++u)
            for (size_t s = 0; s < units_[u].sites.size(); ++s)
                for (const int to : units_[u].sites[s].to) called_[to].emplace_back(u, s);
        for (const Start& s : starts_) started_.insert(s.functions.begin(), s.functions.end());
        // Functions given on by their names (a table of them, a callback): not all who call them are seen.
        std::map<std::string, bool, std::less<>> given;
        for (const Pending& p : pending_)
            if (const int fn = units_[p.unit].function; fn != kNoFunction) given[functions_[static_cast<size_t>(fn)].is.name] = false;
        if (!given.empty())
            for (const auto& f : files_) {
                const std::string_view t = f->text;
                for (size_t i = 0; i < t.size();) {
                    if (!std::isalpha(static_cast<unsigned char>(t[i])) && t[i] != '_') {
                        ++i;
                        continue;
                    }
                    size_t e = i;
                    while (e < t.size() && (std::isalnum(static_cast<unsigned char>(t[e])) || t[e] == '_')) ++e;
                    const auto g = given.find(t.substr(i, e - i));
                    if (g != given.end() && !g->second && e < t.size()) {
                        const size_t b = i ? t.find_last_not_of(" \n\t", i - 1) : std::string_view::npos;
                        g->second = (t[e] == ',' || t[e] == ')' || t[e] == '}' || t[e] == ';') && b != std::string_view::npos && (t[b] == ',' || t[b] == '(' || t[b] == '{' || t[b] == '=' || t[b] == '&' || t[b] == ':');
                    }
                    i = e;
                }
            }
        for (Pending& p : pending_) {
            std::set<int> been;
            const int fn = units_[p.unit].function;
            if (callers_hold(fn, p.lock, &been, 0)) continue;
            p.breach.unsure = p.breach.unsure || (fn != kNoFunction && !started_.contains(fn) && given[functions_[static_cast<size_t>(fn)].is.name]);
            found(std::move(p.breach));
        }
        pending_.clear();
    }

    // ------------------------------------------------------------ threads

    // What is reached from a thread's start, an interrupt's handler, main or
    // a function that says which thread it is on, and calls what is not for there.
    void threads() {
        struct From {
            size_t unit;
            Strings on;    // "main", "interrupt", "" a thread with no name known
            std::string why;
            bool main = false;
        };
        std::vector<From> all;
        for (const Start& s : starts_) {
            std::vector<size_t> units;
            if (s.unit != kNoWord) units.push_back(s.unit);
            if (s.functions.size() == 1)
                if (const auto u = unit_of_.find(s.functions[0]); u != unit_of_.end()) units.push_back(u->second);
            for (const size_t u : units) all.push_back({u, {s.interrupt ? "interrupt" : ""}, s.why});
        }
        for (const auto& [fn, u] : unit_of_) {
            const Function& f = functions_[static_cast<size_t>(fn)];
            const std::string name = f.is.label();
            for (const FunctionRule& r : f.rules)
                if (r.rule.what == Rule::kOnThread) all.push_back({u, r.rule.args, name + " is for the " + words(r.rule.args) + " thread"});
            if (f.is.cls.empty() && (name == "main" || name == "app_main" || name == "setup" || name == "loop")) all.push_back({u, {"main"}, "from " + name, true});
            else if (f.is.cls.empty() && interrupt_name(name)) all.push_back({u, {"interrupt"}, "by its name an interrupt's handler"});
        }
        std::set<std::tuple<size_t, size_t, int>> said;
        for (const From& from : all) {
            std::set<size_t> been{from.unit};
            std::vector<std::pair<size_t, std::string>> todo{{from.unit, units_[from.unit].label}};
            for (size_t n = 0; n < todo.size() && n < 5000; ++n) {
                const auto [u, way] = todo[n];
                const Unit& unit = units_[u];
                for (size_t s = 0; s < unit.sites.size(); ++s) {
                    const Site& at = unit.sites[s];
                    if (!at.follows || at.to.empty()) continue;
                    const Function& f = functions_[static_cast<size_t>(at.to[0])];
                    // (One of several of a name: only where all say the same.)
                    const FunctionRule* broken = nullptr;
                    size_t against = 0;
                    bool ruled = false;
                    for (const int to : at.to) {
                        const FunctionRule* one = nullptr;
                        for (const FunctionRule& r : functions_[static_cast<size_t>(to)].rules) {
                            ruled = ruled || r.rule.what == Rule::kOnThread;
                            if (!one && breaks(r.rule, from.on, from.main)) one = &r;
                        }
                        if (one) ++against, broken = one;
                    }
                    if (broken && against == at.to.size()) {
                        if (!said.insert({u, s, static_cast<int>(broken->rule.what)}).second) continue;
                        ContractBreach b;
                        b.kind = ContractBreach::kThread;
                        b.file = at.file, b.line = at.line, b.col = at.col;
                        const bool interrupt = from.on == Strings{"interrupt"};
                        const std::string not_for = broken->rule.what == Rule::kNoInterrupt ? " must not be called from an interrupt" : broken->rule.what == Rule::kNotOnThread ? " must not be called on the " + words(broken->rule.args) + " thread" : " is only for the " + words(broken->rule.args) + " thread";
                        b.what = f.is.label() + "()" + not_for + ", and this runs " + (interrupt ? "in an interrupt" : from.on == Strings{""} ? "on another thread" : "on the " + words(from.on) + " thread") + " (" + from.why + (todo[n].second.find(" > ") != std::string::npos ? "; " + way : std::string()) + ")";
                        said_by(*broken, &b);
                        found(std::move(b));
                        continue;
                    }
                    if (ruled || at.to.size() != 1) continue;
                    if (const auto next = unit_of_.find(at.to[0]); next != unit_of_.end() && been.insert(next->second).second) todo.emplace_back(next->second, way + " > " + units_[next->second].label);
                }
            }
        }
    }
    static bool breaks(const Rule& r, const Strings& on, bool main) {
        const bool interrupt = has(on, "interrupt");
        if (r.what == Rule::kNoInterrupt) return interrupt;
        const bool shared = std::ranges::any_of(r.args, [&](const std::string& a) { return has(on, a); });
        if (r.what == Rule::kNotOnThread) return shared;
        if (r.what != Rule::kOnThread || shared) return false;
        if (interrupt) return true;
        if (main) return r.args == Strings{"interrupt"};              // (what runs main may be the thread it names)
        return on != Strings{""} || r.args == Strings{"main"};        // (a thread with no name may be the one it is for)
    }
    static std::string words(const Strings& all) {
        std::string out;
        for (size_t i = 0; i < all.size(); ++i) out += (i == 0 ? "" : i + 1 == all.size() ? " or " : ", ") + all[i];
        return out;
    }
    static void said_by(const FunctionRule& r, ContractBreach* b) { b->rule = r.rule.text, b->rule_file = r.rule.file, b->rule_line = r.rule.line; }

    void finish() {
        for (Function& fn : functions_) {
            if (fn.rules.empty() || fn.parts.empty()) continue;
            for (FunctionRule& r : fn.rules) fn.is.rules.push_back(std::move(r.rule));
            r_.functions.push_back(std::move(fn.is));
        }
        const auto place = [](const auto& a) { return std::tuple(a.file, a.line); };
        std::ranges::stable_sort(r_.functions, {}, place);
        std::ranges::stable_sort(r_.data, {}, place);
        std::ranges::stable_sort(r_.breaches, {}, [](const ContractBreach& b) { return std::tuple(b.file, b.line, b.col); });
        const auto twice = std::ranges::unique(r_.breaches, [](const ContractBreach& a, const ContractBreach& b) { return a.file == b.file && a.line == b.line && a.what == b.what; });
        r_.breaches.erase(twice.begin(), twice.end());
    }

    const std::vector<std::shared_ptr<const ContractFile>>& files_;
    ContractReport r_;
    std::map<std::string, std::map<std::string, std::vector<VarRef>, std::less<>>> variables_;
    std::map<std::string, Strings> bases_;
    std::map<std::string, std::string> aliases_, constants_, accessors_;  // (accessors_: a method's name, what it returns)
    std::set<std::string> classes_, guards_, locks_;  // (locks_: classes that are locks)
    std::map<std::pair<std::string, std::string>, ContractData> guarded_;
    std::set<std::pair<std::string, std::string>> order_;  // (a lock taken before another)
    std::vector<Function> functions_;
    std::unordered_map<std::string, std::vector<int>> by_name_;
    std::vector<Unit> units_;
    std::map<int, size_t> unit_of_;
    std::vector<Start> starts_;
    std::vector<Pending> pending_;
    std::map<int, std::vector<std::pair<size_t, size_t>>> called_;
    std::set<int> started_;
};

// ---------------------------------------------------------------- a body

class Walker {
public:
    // `trying`: only for what the body does to locks (Function::takes), nothing is said.
    Walker(Project& p, int function, bool trying) : p_(p), fn_(p.functions_[static_cast<size_t>(function)]), number_(function), at_(fn_.parts[fn_.defined]), file_(*p.files_[at_.file]), sig_(file_.sigs.sigs[at_.sig]),
                                                    c_(file_.text, {sig_.body.a, sig_.body.b}), trying_(trying) {}

    void run() {
        Unit u;
        u.function = number_, u.file = at_.file, u.label = fn_.is.label();
        unit_ = add(std::move(u));
        if (!trying_) p_.unit_of_[number_] = unit_;
        for (const SigParam& q : sig_.params) {
            const CodeWords d(file_.text, q.decl);
            Local l;
            bool refers = false;
            if (d.declared(0, d.size(), &l.types, &refers) == kNoWord) l.types.clear();
            l.given = true;
            if (!q.called.empty()) locals_[q.called] = std::move(l);
        }
        State s;
        for (const auto& [name, l] : locals_)  // (given a scoped lock: something is held)
            if (!l.types.empty() && (scoped(l.types[0]) || l.types[0].ends_with("Locker"))) s.unknown = true;
        for (const FunctionRule& r : fn_.rules)
            if (r.rule.what == Rule::kHolds || r.rule.what == Rule::kHoldsShared || r.rule.what == Rule::kLetsGo)
                for (const std::string& a : r.rule.args) {
                    if (a.empty()) s.unknown = true;
                    else s.locks[p_.its_own(a, fn_, r.params)] = {r.rule.what == Rule::kHoldsShared, true};
                }
        const State start = s;
        // (By its name its callers hold something: push_locked(), PopLocked().)
        const std::string low = str_lower(fn_.is.name);
        if ((low.ends_with("_locked") || low.ends_with("locked_") || fn_.is.name.ends_with("Locked") || low.ends_with("_nolock") || low.ends_with("_unlocked")) && s.locks.empty()) s.unknown = true;
        size_t i = 0;
        if (c_.w(0) == "try") ++i;
        while (i < c_.size() && c_.k[i].a < sig_.brace) {  // (a constructor's initializers)
            const size_t to = c_.closed(i, c_.size());
            if (c_.w(i) == "(" || c_.w(i) == "{") expr(i + 1, to - 1, s), i = to;
            else ++i;
        }
        statement(i, c_.size(), s);
        exit(s);
        if (trying_ && exit_) {
            for (const auto& [l, h] : exit_->locks)
                if (h.sure && !start.locks.contains(l) && outlives(l)) fn_.takes.push_back(l);
            for (const std::string& l : freed_)
                if (!exit_->locks.contains(l) && outlives(l)) fn_.lets_go.push_back(l);
        }
    }

private:
    struct Local {
        Strings types;
        std::string is;     // the place it stands for (a reference, a pointer to it)
        bool given = false; // a parameter
        bool made = false;  // an object of this function's own
        Strings guards;     // a scoped lock's locks
        bool guard = false;
        bool cast = false;  // made of something else by a cast
    };

    size_t add(Unit u) {
        if (trying_) return 0;
        p_.units_.push_back(std::move(u));
        return p_.units_.size() - 1;
    }
    bool outlives(const std::string& place) const {
        const auto l = locals_.find(root_of(place));
        return place == kIrqLock || l == locals_.end() || l->second.given;
    }
    void exit(const State& s) {
        if (s.dead || lambda_) return;
        exit_ = exit_ ? joined(*exit_, s) : s;
    }

    // ------------------------------------------------------------ statements

    size_t block(size_t i, size_t end, State& s) {  // at "{"
        const size_t shut = c_.closed(i, end);
        const std::map<std::string, Local, std::less<>> before = locals_;
        std::vector<std::string> outer = std::exchange(scope_, {});
        for (size_t j = i + 1; j + 1 < shut;) {
            const size_t next = statement(j, shut - 1, s);
            j = std::max(next, j + 1);
        }
        for (const std::string& g : scope_)
            if (const auto l = locals_.find(g); l != locals_.end())
                for (const std::string& lock : l->second.guards) s.locks.erase(lock);
        scope_ = std::move(outer);
        // (A name for a place outside keeps what became of it; one of the block's own is gone.)
        locals_ = before;
        return shut;
    }

    // What an if, a loop or a switch has in its brackets at i; past them.
    size_t head(size_t i, size_t end, State& s) {
        if (c_.w(i) != "(") return i;
        const size_t shut = c_.closed(i, end);
        size_t from = i + 1;
        for (size_t j = from; j < shut; ++j) {
            const std::string_view x = c_.w(j);
            if (x == ";" || j + 1 == shut) {
                piece(from, j, s);
                from = j + 1;
            } else if (x == "(" || x == "[" || x == "{") {
                j = c_.closed(j, shut) - 1;
            }
        }
        return shut;
    }

    size_t statement(size_t i, size_t end, State& s) {
        if (i >= end) return end;
        if (++deep_ > 300) return --deep_, end;
        const size_t to = one(i, end, s);
        --deep_;
        return to;
    }
    size_t one(size_t i, size_t end, State& s) {
        const std::string_view x = c_.w(i);
        if (x == "{") return block(i, end, s);
        if (x == ";" || x == "else" || x == "}") return i + 1;
        if (x == "[" && c_.w(i + 1) == "[") return statement(c_.closed(i, end), end, s);
        if (x == "if") {
            const auto kept = locals_;
            size_t j = i + 1;
            if (c_.w(j) == "constexpr" || c_.w(j) == "consteval" || c_.w(j) == "!") ++j;
            j = head(j, end, s);
            State yes = s, no = s;
            j = statement(j, end, yes);
            if (j < end && c_.w(j) == "else") j = statement(j + 1, end, no);
            s = joined(yes, no);
            locals_ = kept;
            return j;
        }
        if (x == "for" || x == "while") {
            const auto kept = locals_;
            const size_t j = head(i + 1, end, s);
            State in = s;
            const size_t e = statement(j, end, in);
            s = joined(s, in);
            locals_ = kept;
            return e;
        }
        if (x == "do") {
            State in = s;
            size_t j = statement(i + 1, end, in);
            if (!in.dead) s = in;
            if (c_.w(j) == "while") j = head(j + 1, end, s);
            return j < end && c_.w(j) == ";" ? j + 1 : j;
        }
        if (x == "switch") {
            const size_t j = head(i + 1, end, s);
            const State kept = std::exchange(chosen_, s);
            State in = s;
            in.dead = true;
            const size_t e = statement(j, end, in);
            s = joined(s, in);
            chosen_ = kept;
            return e;
        }
        if (x == "case" || (x == "default" && c_.w(i + 1) == ":")) {
            size_t j = i + 1;
            while (j < end && c_.w(j) != ":" && c_.w(j) != ";") ++j;
            s = joined(s, chosen_);
            return j + 1;
        }
        if (x == "try") {
            const State before = s;
            ++tries_;
            size_t j = statement(i + 1, end, s);
            --tries_;
            State thrown = joined(before, s);
            thrown.dead = false;
            while (j < end && c_.w(j) == "catch") {
                State in = thrown;
                size_t k = j + 1;
                if (c_.w(k) == "(") k = c_.closed(k, end);
                j = statement(k, end, in);
                s = joined(s, in);
            }
            return j;
        }
        if (x == "return" || x == "co_return" || x == "throw") {
            const size_t e = ends(i + 1, end);
            expr(i + 1, e, s);
            if (x != "throw") exit(s);
            s.dead = true;
            return e + 1;
        }
        if (x == "break" || x == "continue") {
            s.dead = true;
            return i + 2;
        }
        if (x == "goto") {
            const std::string label(c_.w(i + 1));
            const auto it = labels_.find(label);
            if (it == labels_.end()) labels_[label] = s;
            else it->second = joined(it->second, s);
            s.dead = true;
            return i + 3;
        }
        if (c_.name(i) && c_.w(i + 1) == ":" && c_.w(i + 2) != ":") {
            if (const auto it = labels_.find(c_.w(i)); it != labels_.end()) s = joined(s, it->second);
            else s.dead = false;
            return i + 2;
        }
        if (x == "using" || x == "typedef" || x == "static_assert" || x == "_Static_assert") return ends(i, end) + 1;
        if (x == "struct" || x == "class" || x == "union" || x == "enum")  // (a type of its own: no code of this function)
            for (size_t j = i + 1; j < end && c_.w(j) != ";" && c_.w(j) != "=" && c_.w(j) != "("; ++j)
                if (c_.w(j) == "{") return ends(c_.closed(j, end), end) + 1;
        if (x == "guard" && c_.w(i + 1) == "(") {  // (Linux's guard(mutex)(&lock))
            const size_t open = c_.closed(i + 1, end);
            if (c_.w(open) == "(") {
                Local l;
                l.guard = true;
                const size_t shut = c_.closed(open, end);
                const std::string lock = place(open + 1, shut - 1);
                if (!lock.empty()) take(lock, false, true, s, i), l.guards = {lock};
                const std::string name = "guard#" + std::to_string(i);
                locals_[name] = std::move(l);
                scope_.push_back(name);
                return shut + 1;
            }
        }
        // A plain statement; a macro with a block after it is a loop of some kind.
        const size_t e = ends(i, end);
        piece(i, e, s, true);
        if (c_.w(e) != "{") return e + 1;
        State in = s;
        const size_t j = statement(e, end, in);
        s = joined(s, in);
        return j;
    }

    // Where a statement ends: its ";", or the "{" of a block after a macro's brackets.
    size_t ends(size_t i, size_t end) const {
        while (i < end) {
            const std::string_view x = c_.w(i);
            if (x == ";") return i;
            if (x == "[") {
                const size_t in = lambda_body(i, end);
                i = in != kNoWord ? c_.closed(in, end) : c_.closed(i, end);
            } else if (x == "{" && i > 0 && c_.w(i - 1) == ")") {
                return i;
            } else if (x == "(" || x == "{") {
                i = c_.closed(i, end);
            } else {
                ++i;
            }
        }
        return end;
    }

    // The "{" of a function written in place whose "[" is at i; kNoWord: it is none.
    size_t lambda_body(size_t i, size_t end) const {
        if (i > 0) {
            const std::string_view b = c_.w(i - 1);
            const bool value = (c_.name(i - 1) && b != "return" && b != "co_return" && b != "case" && b != "co_await" && b != "co_yield") || b == ")" || b == "]" || c_.k[i - 1].kind == SigToken::kString;
            if (value) return kNoWord;
        }
        size_t j = c_.closed(i, end);
        if (c_.w(j) == "<") j = std::max(c_.angles(j, end), j + 1);
        if (c_.w(j) == "(") j = c_.closed(j, end);
        for (; j < end; ++j) {
            const std::string_view x = c_.w(j);
            if (x == "{") return j;
            if (x == "(" || x == "[") j = c_.closed(j, end) - 1;
            else if (!c_.name(j) && x != "->" && x != "::" && x != "<" && x != ">" && x != "*" && x != "&" && x != ",") return kNoWord;
        }
        return kNoWord;
    }

    // A declaration or an expression.
    void piece(size_t i, size_t e, State& s, bool whole = false) {
        if (i >= e || s.dead) return;
        if (c_.w(i) == "auto" || c_.w(i) == "const") {  // auto& [a, b] = ...
            size_t j = i;
            while (c_.name(j) || c_.w(j) == "&" || c_.w(j) == "&&") ++j;
            if (c_.w(j) == "[" && j < e) {
                const size_t shut = c_.closed(j, e);
                for (++j; j < shut; ++j)
                    if (c_.name(j)) locals_[std::string(c_.w(j))] = {};
                return expr(shut, e, s);
            }
        }
        Local l;
        bool refers = false;
        size_t at = c_.declared(i, e, &l.types, &refers);
        if (at == kNoWord) {
            if (whole) whole_ = {i, e};
            expr(i, e, s);
            whole_ = {kNoWord, kNoWord};
            // A name given to something else.
            if (const auto it = locals_.find(c_.w(i)); it != locals_.end() && c_.w(i + 1) == "=" && !it->second.is.empty()) it->second.is = place(i + 2, e);
            return;
        }
        const std::string name(c_.w(at));
        const std::string_view after = c_.w(at + 1);
        const size_t open = at + 1;
        size_t from = open;
        const bool still = c_.w(i) == "static" || c_.w(i) == "extern" || c_.w(i) == "thread_local";
        // A lock held for as long as it lives; `auto lock = std::unique_lock(mu_)` too.
        std::string type = l.types.empty() ? std::string() : l.types[0];
        size_t args = after == "(" || after == "{" ? open : kNoWord;
        if (after == "=" && open + 1 < e) {
            size_t j = open + 1;
            while (c_.w(j + 1) == "::") j += 2;
            size_t k = j + 1;
            if (c_.w(k) == "<") k = c_.angles(k, e);
            if (c_.name(j) && (c_.w(k) == "(" || c_.w(k) == "{") && scoped(std::string(c_.w(j)))) type = c_.w(j), args = k;
        }
        if (scoped(type)) {
            const LockGuardType* const known = lock_guard_type(type);
            l.guard = true;
            bool later = false, tries = false, had = false;
            if (args != kNoWord)
                for (const auto& [a, b] : c_.parts(args, e)) {
                    const std::string_view last = c_.w(b - 1);
                    if (last == "defer_lock") later = true;
                    else if (last == "try_to_lock") tries = true;
                    else if (last == "adopt_lock") had = true;
                    else if (std::string lock = place(a, b); !lock.empty()) l.guards.push_back(std::move(lock));
                    else if (c_.name(a) || c_.w(a) == "*" || c_.w(a) == "&") s.unknown = true;  // (one that can't be named)
                }
            if (!later && !had)
                for (const std::string& lock : l.guards) take(lock, known && known->shared, !tries, s, at);
            if (had)
                for (const std::string& lock : l.guards) s.locks.try_emplace(lock);
            locals_[name] = std::move(l);
            scope_.push_back(name);
            return;
        }
        if (const ThreadStart* const t = thread_start(type); t && t->declares && args != kNoWord) {
            locals_[name] = std::move(l);
            return started(*t, args, e, s, at);
        }
        if (after == ":" && l.types.empty()) l.types = held_in(types_at(open + 1, e));  // for (auto& shard : shards_)
        else if (after == "=") {
            const std::string of = place(open + 1, e);
            if (l.types.empty()) l.types = made_of(open + 1, e, &l.made);
            l.cast = c_.w(open + 1).ends_with("_cast") || (c_.w(open + 1) == "(" && c_.name(open + 2) && c_.closed(open + 1, e) < e);
            // (A reference or a pointer is what it was set to; a copy is not.)
            if ((refers || c_.w(open + 1) == "&") && !of.empty()) l.is = of;
        }
        l.made = l.made || (!refers && !still && !l.types.empty() && p_.is_class(l.types[0]));
        if (args != kNoWord && after != "=" && p_.is_class(type)) {
            for (const auto& [a, b] : c_.parts(args, e)) expr(a, b, s);
            Site site = site_at(at, args, e, s);
            const auto ctor = p_.by_name_.find(type);
            if (ctor != p_.by_name_.end()) {
                site.object = name;
                site.to = fitting(ctor->second, [&](const Function& f) { return f.is.cls == type; }, site.args.size());
                called(std::move(site), args, e, s, false);
            }
            from = c_.closed(args, e);
        }
        locals_[name] = std::move(l);
        expr(from, e, s);
    }
    bool scoped(const std::string& type) const { return !type.empty() && (lock_guard_type(type) || p_.guards_.contains(type)); }

    // ------------------------------------------------------------ expressions

    // A place as this function names it, what stands for another looked through.
    std::string place(size_t from, size_t to) const {
        while (to > from && c_.w(to - 1) == ")" && c_.w(from) == "(" && c_.closed(from, to) == to) ++from, --to;
        return meant(code_place(c_, from, to));
    }
    std::string meant(std::string p) const {
        for (int n = 0; n < 6; ++n) {
            const std::string root = root_of(p);
            const auto l = locals_.find(root);
            if (l == locals_.end() || l->second.is.empty() || root_of(l->second.is) == root) break;
            p = l->second.is + p.substr(root.size());
        }
        return p_.accessed(std::move(p));
    }

    // The types of what a chain of names (a.b[i]->c) is, up to `to`.
    Strings types_at(size_t from, size_t to) const {
        while (from < to && (c_.w(from) == "&" || c_.w(from) == "*")) ++from;
        if (c_.w(from) == "this" && from + 2 < to) return names_types(from + 2, to, fn_.is.cls, true);
        return c_.name(from) ? names_types(from, to, fn_.is.cls, false) : Strings();
    }
    Strings names_types(size_t i, size_t to, std::string cls, bool member) const {
        Strings types;
        for (bool first = !member; i < to; first = false) {
            if (!c_.name(i)) return {};
            types = first ? root_types(std::string(c_.w(i))) : member_types(cls, c_.w(i));
            ++i;
            bool inside = false;
            while (c_.w(i) == "[" && i < to) i = c_.closed(i, to), inside = true;
            if (c_.w(i) == "(" && i < to) return {};
            if (i >= to) return inside ? held_in(types) : types;
            if (c_.w(i) != "." && c_.w(i) != "->") return {};
            cls = p_.class_of(types, inside || c_.w(i) == "->");
            if (cls.empty()) return {};
            ++i;
        }
        return types;
    }
    Strings member_types(const std::string& cls, std::string_view name) const {
        const Variable* const v = cls.empty() ? nullptr : p_.variable(cls, name, at_.file);
        return v ? v->types : Strings();
    }
    Strings root_types(const std::string& name) const {
        if (const auto l = locals_.find(name); l != locals_.end()) return l->second.types;
        if (const Variable* v = fn_.is.cls.empty() ? nullptr : p_.variable(fn_.is.cls, name, at_.file)) return v->types;
        const Variable* const g = p_.variable("", name, at_.file);
        return g ? g->types : Strings();
    }
    // A container's elements' types, a pointer's own.
    Strings held_in(Strings types) const {
        if (types.size() > 1 && !p_.is_class(types[0])) types.erase(types.begin());
        return types;
    }
    // What `auto x = ...` is.
    Strings made_of(size_t i, size_t e, bool* made) const {
        if (c_.w(i) == "new") {
            Strings t;
            for (size_t j = i + 1; j < e && (c_.name(j) || c_.w(j) == "::"); ++j)
                if (c_.name(j) && c_.w(j + 1) != "::") t.emplace_back(c_.w(j));
            *made = true;
            return t;
        }
        size_t j = i;
        while (c_.w(j + 1) == "::") j += 2;
        const std::string_view f = c_.w(j);
        if ((f == "make_unique" || f == "make_shared" || f == "static_cast" || f == "dynamic_cast" || f == "reinterpret_cast") && c_.w(j + 1) == "<") {
            Strings t;
            const size_t shut = c_.angles(j + 1, e);
            for (size_t k = j + 2; k < shut; ++k)
                if (c_.name(k) && c_.w(k + 1) != "::" && c_.w(k) != "const") t.emplace_back(c_.w(k));
            if (f.starts_with("make_")) {
                *made = true;
                t.insert(t.begin(), f == "make_unique" ? "unique_ptr" : "shared_ptr");
            }
            return t;
        }
        if (c_.name(j) && (c_.w(j + 1) == "(" || c_.w(j + 1) == "{") && p_.is_class(std::string(f))) return {std::string(f)};
        return types_at(i, e);
    }

    void expr(size_t i, size_t e, State& s) {
        size_t chain_from = 0, chained = kNoWord;  // the last chain of names: from, and past it
        for (; i < e; ++i) {
            const std::string_view x = c_.w(i);
            if (x == "[") {
                const size_t in = lambda_body(i, e);
                if (in != kNoWord) i = lambda(i, in, e, s) - 1;
                continue;
            }
            if (!c_.name(i)) continue;
            if ((x == "sizeof" || x == "decltype" || x == "alignof" || x == "typeid" || x == "offsetof" || x == "noexcept" || x == "data_race" || x.ends_with("TS_UNCHECKED_READ") || x.ends_with("ts_unchecked_read")) && c_.w(i + 1) == "(") {
                i = c_.closed(i + 1, e) - 1;
                continue;
            }
            if (i > 0 && (c_.w(i - 1) == "." || c_.w(i - 1) == "->")) {  // (of what a call gives, or a bracket: not seen)
                if (c_.w(i + 1) != "(") continue;
                // (mu()->lock())
                const LockCall* const l = i - 1 == chained ? lock_method(c_.w(i)) : nullptr;
                if (!l || !lock_by(*l, chain_from, i, place(chain_from, i - 1), s)) unseen(c_.w(i));
                continue;
            }
            chain_from = i, chained = chain(i, e, s);
            i = chained - 1;
        }
    }

    // A name and what follows it, at i; past it.
    size_t chain(size_t i, size_t e, State& s) {
        const size_t begin = i;
        std::string cls;       // the class the next name is a member of ("": the first name)
        bool known = true;     // (it is)
        bool own = false;      // this->
        if (c_.w(i) == "this") {
            if (c_.w(i + 1) != "->") return i + 1;
            own = true, i += 2;
        }
        // Type::name, space::name(
        std::string scope;
        while (c_.name(i) && c_.w(i + 1) == "::") scope = c_.w(i), i += 2;
        for (bool first = true; i < e && c_.name(i); first = false) {
            const std::string name(c_.w(i));
            size_t after = i + 1;
            if (c_.w(after) == "<") {
                const size_t a = c_.angles(after, e);
                if (a > after && (c_.w(a) == "(" || c_.w(a) == "{")) after = a;
            }
            if (c_.w(after) == "(") return call(begin, i, after, e, first, own, scope, first ? std::string() : cls, known, s);
            // A variable.
            Strings types;
            const Local* local = nullptr;
            std::string of;  // the class it is a member of
            if (first && !own && scope.empty()) {
                if (const auto l = locals_.find(name); l != locals_.end()) local = &l->second, types = l->second.types;
                else of = fn_.is.cls, types = root_types(name);
            } else {
                of = first ? (own ? fn_.is.cls : scope) : cls;
                types = known ? member_types(of, name) : Strings();
            }
            if (!local && (known || first)) used(of, name, first && !own && scope.empty(), begin, i, e, s);
            bool inside = false;
            size_t j = i + 1;
            while (c_.w(j) == "[" && j < e) {
                const size_t shut = c_.closed(j, e);
                expr(j + 1, shut - 1, s);
                j = shut, inside = true;
            }
            if (j >= e || (c_.w(j) != "." && c_.w(j) != "->") || !c_.name(j + 1)) return j;
            const bool guard = local && local->guard;
            cls = guard ? std::string() : p_.class_of(types, inside || c_.w(j) == "->");
            known = !cls.empty();
            i = j + 1;
        }
        return std::max(i, begin + 1);
    }

    // A use of a variable: one a lock guards?
    void used(const std::string& cls, const std::string& name, bool plain, size_t begin, size_t i, size_t e, const State& s) {
        if (trying_ || fn_.unchecked) return;
        const Variable* const v = p_.variable(cls, name, at_.file);
        const Variable* const g = v || !plain ? v : p_.variable("", name, at_.file);
        if (!g) return;
        const ContractData* const d = p_.guarded(g->cls, name);
        if (!d || !p_.rule_for(*g, *d, at_.file)) return;
        const std::string whole = place(begin, i + 1);
        if (whole.empty()) return;
        size_t j = i + 1;
        while (c_.w(j) == "[" && j < e) j = c_.closed(j, e);
        // (Its address: whoever is given it uses it, or not.)
        if (begin > 0 && c_.w(begin - 1) == "&" && c_.w(j) != "." && c_.w(j) != "->" && (begin < 2 || !(c_.name(begin - 2) || c_.w(begin - 2) == ")" || c_.w(begin - 2) == "]") || c_.w(begin - 2) == "return")) return;
        if (d->pointee && c_.w(j) != "->" && j == i + 1 && !(begin > 0 && c_.w(begin - 1) == "*")) return;
        // The lock beside it: q->count's is q->mu.
        std::string lock = p_.accessed(d->lock);
        const std::string before = whole.size() > name.size() ? whole.substr(0, whole.size() - name.size()) : std::string();
        const bool beside = !d->cls.empty() && (p_.variable(d->cls, root_of(lock), d->file) || !p_.variable("", root_of(lock), d->file));
        if (beside && !lock.starts_with("*.")) lock = before + lock;
        if (fn_.made && (before.empty() ? cls == fn_.is.cls : own(root_of(whole)))) return;  // (no other thread has the object yet, or still)
        if (const auto l = locals_.find(root_of(whole)); l != locals_.end() && l->second.made) return;
        const bool write = (c_.op(j, "=") && !c_.op(j, "==")) || c_.op(j, "++") || c_.op(j, "--") || (begin > 1 && (c_.op(begin - 2, "++") || c_.op(begin - 2, "--"))) ||
                           (j + 1 < e && c_.w(j + 1) == "=" && c_.k[j].b == c_.k[j + 1].a && c_.w(j).size() == 1 && std::string_view("+-*/%&|^").find(c_.w(j)[0]) != std::string_view::npos);
        std::string other;
        const Held h = held(s, lock, &other);
        if (h == Held::kYes || h == Held::kMaybe || (h == Held::kReading && !write) || (h == Held::kOther && !compares(lock, other))) return;
        // (Guarded by something that is no lock, a queue that runs one thing at a time: whether that is so here isn't seen.)
        if (const Variable* const l = p_.variable(beside ? d->cls : std::string(), root_of(d->lock), d->file); l && root_of(d->lock) == d->lock && !l->types.empty() && !p_.lock_types(l->types) && !lock_name(d->lock)) return;
        if (!data_said_.insert(whole).second) return;
        ContractBreach b = breach(ContractBreach::kLock, i);
        b.what = whole + (d->pointee ? "'s target is guarded by " : " is guarded by ") + shown(lock) + (h == Held::kReading ? ", which is held here only to read" : h == Held::kOther ? "; " + shown(other) + " is held here, not that" : ", which isn't held here");
        b.unsure = h == Held::kOther || from_cast(whole);
        b.rule = "guarded by " + d->lock, b.rule_file = d->file, b.rule_line = d->line;
        if (h == Held::kNo) wait(std::move(lock), std::move(b));
        else p_.found(std::move(b));
    }
    // A member of the object this function is of.
    bool own(const std::string& name) const { return !fn_.is.cls.empty() && !locals_.contains(name) && p_.variable(fn_.is.cls, name, at_.file); }
    // A pointer made of a parameter by a cast: what its caller holds for it isn't seen.
    bool from_cast(const std::string& place) const {
        const auto l = locals_.find(root_of(place));
        return l != locals_.end() && l->second.cast;
    }
    // Whether a lock of the same name that is held says anything: of a.mu and
    // b.mu, not of places further off, which may be the same one.
    static bool compares(const std::string& a, const std::string& b) {
        const auto near = [](const std::string& s) { return std::ranges::count(s, '.') < 2 && s.find('(') == std::string::npos; };
        return near(a) && near(b);
    }
    ContractBreach breach(ContractBreach::Kind kind, size_t i) const {
        ContractBreach b;
        b.kind = kind, b.file = at_.file;
        b.line = file_.line_at(c_.k[i].a), b.col = file_.col_at(c_.k[i].a);
        return b;
    }
    void wait(std::string lock, ContractBreach b) {
        if (lambda_) {
            p_.found(std::move(b));
            return;
        }
        // (Its callers can only hold what they can name.)
        if (!lock.empty() && !outlives(lock)) p_.found(std::move(b));
        else p_.pending_.push_back({unit_, std::move(lock), std::move(b)});
    }

    // ------------------------------------------------------------ functions written in place

    size_t lambda(size_t i, size_t in, size_t e, State& s) {
        const size_t shut = c_.closed(in, e);
        // When it runs isn't told: what is held here may be held then, or not.
        State then;
        then.locks = s.locks, then.unknown = s.locks.empty() || s.unknown;
        for (auto& [l, h] : then.locks) h.sure = false;
        inside(i, in, shut, then, true);
        return shut;
    }
    void inside(size_t i, size_t in, size_t shut, State& then, bool plain) {
        const auto locals = locals_;
        const auto scope = std::exchange(scope_, {});
        const auto labels = std::exchange(labels_, {});
        const auto whole = std::exchange(whole_, {kNoWord, kNoWord});
        const int tries = std::exchange(tries_, 0);
        const State chosen = chosen_;
        size_t p = c_.closed(i, in);
        if (c_.w(p) == "<") p = c_.angles(p, in);
        if (c_.w(p) == "(")
            for (const auto& [a, b] : c_.parts(p, in)) {
                Local l;
                const size_t at = c_.declared(a, b, &l.types);
                l.given = true;
                if (at != kNoWord) locals_[std::string(c_.w(at))] = std::move(l);
            }
        lambda_ += 1, plain_ += plain;
        block(in, shut, then);
        lambda_ -= 1, plain_ -= plain;
        locals_ = locals, scope_ = scope, labels_ = labels, whole_ = whole, tries_ = tries, chosen_ = chosen;
    }

    // A thread started, its arguments' bracket at `open`.
    void started(const ThreadStart& t, size_t open, size_t e, State& s, size_t at) {
        const auto parts = c_.parts(open, e);
        Start start;
        start.interrupt = t.kind == ThreadStart::kInterrupt;
        start.why = std::string(start.interrupt ? "set as a handler at " : "started at ") + file_.path + ":" + std::to_string(file_.line_at(c_.k[at].a));
        bool found = false;
        size_t runs = t.argument;
        if (t.name == "async" && !parts.empty() && c_.text(parts[0].first, parts[0].second).find("launch") != std::string::npos) runs = 1;
        for (size_t n = 0; n < parts.size(); ++n) {
            const auto [a, b] = parts[n];
            const size_t in = c_.w(a) == "[" ? lambda_body(a, b) : kNoWord;
            if (in != kNoWord) {
                Unit u;
                u.file = at_.file, u.label = fn_.is.label() + "'s thread";
                const size_t mine = unit_;
                unit_ = add(std::move(u));
                start.unit = unit_;
                State fresh;
                inside(a, in, c_.closed(in, b), fresh, false);
                unit_ = mine;
                found = true;
            } else if (n == runs && !found) {
                for (size_t j = a; j < b; ++j) {
                    if (!c_.name(j) || c_.w(j + 1) == "::" || c_.w(j + 1) == "(") continue;
                    const std::string scope = j > a + 1 && c_.w(j - 1) == "::" ? std::string(c_.w(j - 2)) : std::string();
                    if (const auto f = p_.by_name_.find(std::string(c_.w(j))); f != p_.by_name_.end())
                        start.functions = fitting(f->second, [&](const Function& g) { return scope.empty() ? g.is.cls.empty() || g.is.cls == fn_.is.cls : g.is.cls == scope || g.is.scope.ends_with(scope); }, kNoWord);
                    break;
                }
            } else {
                expr(a, b, s);
            }
        }
        if (!trying_ && (start.unit != kNoWord || !start.functions.empty())) p_.starts_.push_back(std::move(start));
    }

    // ------------------------------------------------------------ calls

    template <typename F>
    std::vector<int> fitting(const std::vector<int>& all, const F& is, size_t args) const {
        std::vector<int> out;
        for (const int n : all) {
            const Function& f = p_.functions_[static_cast<size_t>(n)];
            if (f.own && f.is.file != at_.file && std::ranges::none_of(f.parts, [&](const Function::Part& p) { return p.file == at_.file; })) continue;
            if (!is(f) || (args != kNoWord && (args < f.is.least || (args > f.is.params.size() && !f.is.variadic)))) continue;
            out.push_back(n);
        }
        return out;
    }
    std::vector<int> methods(const std::string& cls, const std::string& name, size_t args, int deep = 0) const {
        const auto all = p_.by_name_.find(name);
        if (all == p_.by_name_.end() || cls.empty() || deep > 6) return {};
        std::vector<int> out = fitting(all->second, [&](const Function& f) { return f.is.cls == cls; }, args);
        if (!out.empty() || std::ranges::any_of(all->second, [&](int n) { return p_.functions_[static_cast<size_t>(n)].is.cls == cls; })) return out;
        if (const auto b = p_.bases_.find(cls); b != p_.bases_.end())
            for (const std::string& base : b->second)
                if (out = methods(base, name, args, deep + 1); !out.empty()) return out;
        return {};
    }
    Site site_at(size_t i, size_t open, size_t e, const State& s) const {
        Site at;
        at.file = at_.file;
        at.line = file_.line_at(c_.k[i].a), at.col = file_.col_at(c_.k[i].a);
        for (const auto& [a, b] : c_.parts(open, e)) at.args.push_back(place(a, b));
        at.state = s;
        at.follows = plain_ == 0;
        return at;
    }
    void unseen(std::string_view name) {
        if (trying_) return;
        const auto f = p_.by_name_.find(std::string(name));
        if (f != p_.by_name_.end() && std::ranges::any_of(f->second, [&](int n) { return !p_.functions_[static_cast<size_t>(n)].rules.empty(); })) ++p_.r_.unseen;
    }

    // name(...) at i, its bracket at `open`; `cls`: the class it is a method of, when it is one of something.
    size_t call(size_t begin, size_t i, size_t open, size_t e, bool first, bool own, const std::string& scope, const std::string& cls, bool known, State& s) {
        const std::string name(c_.w(i));
        const size_t shut = c_.closed(open, e);
        const bool plain = first && !own;
        if (plain && (name == "if" || name == "while" || name == "for" || name == "switch" || name == "return" || name == "catch")) return open;
        if (plain)
            if (const ThreadStart* const t = thread_start(name)) return started(*t, open, e, s, i), shut;
        // (A list of threads given one more: workers_.emplace_back([this] { ... });)
        const std::string object = begin < i ? place(begin, i - 1) : std::string();
        if (!first && (name == "emplace_back" || name == "push_back")) {
            const Strings of = types_at(begin, i - 1);
            for (size_t n = 1; n < of.size(); ++n)
                if (const ThreadStart* const t = thread_start(of[n]); t && t->declares && name == "emplace_back") return started(*t, open, e, s, i), shut;
        }
        for (const auto& [a, b] : c_.parts(open, e)) expr(a, b, s);
        // Locks taken and let go of.
        if (plain)
            if (const LockCall* const l = lock_call(name)) return locks(*l, open, e, s, i), shut;
        if (!first && !own)
            if (const LockCall* const l = lock_method(name))
                if (lock_by(*l, begin, i, object, s)) return shut;
        // What it calls.
        std::vector<int> to;
        const size_t args = c_.parts(open, e).size();
        if (!first) {
            if (!known || cls.empty()) {
                unseen(name);
                return shut;
            }
            to = methods(cls, name, args);
        } else if (own) {
            to = methods(fn_.is.cls, name, args);
        } else if (!scope.empty()) {
            to = methods(scope, name, args);
            if (const auto all = p_.by_name_.find(name); to.empty() && all != p_.by_name_.end())
                to = fitting(all->second, [&](const Function& f) { return f.is.cls.empty() && (f.is.scope == scope || f.is.scope.ends_with("::" + scope)); }, args);
        } else {
            if (locals_.contains(name)) return shut;  // (a function it was given)
            to = methods(fn_.is.cls, name, args);
            if (const auto all = p_.by_name_.find(name); to.empty() && all != p_.by_name_.end()) {
                to = fitting(all->second, [&](const Function& f) { return f.is.cls.empty() && (f.is.scope.empty() || fn_.is.scope == f.is.scope || fn_.is.scope.starts_with(f.is.scope + "::") || std::ranges::any_of(file_.sigs.used_spaces, [&](const std::string& u) { return f.is.scope == u || f.is.scope.ends_with("::" + u); })); }, args);
                if (to.empty() && p_.is_class(name)) to = fitting(all->second, [&](const Function& f) { return f.is.cls == name; }, args);  // (Widget(0))
            }
        }
        if (to.empty()) return shut;
        Site at = site_at(i, open, e, s);
        at.to = std::move(to);
        at.object = object;
        at.placed = first || !object.empty();
        const bool dropped = whole_.first == begin && whole_.second == shut;
        called(std::move(at), open, e, s, dropped);
        return shut;
    }

    void take(const std::string& lock, bool shared, bool sure, State& s, size_t i) {
        if (!trying_ && !fn_.unchecked)
            for (const auto& [l, h] : s.locks)
                if (h.sure && l != lock && p_.order_.contains({std::string(last_part(lock)), std::string(last_part(l))}) && !p_.order_.contains({std::string(last_part(l)), std::string(last_part(lock))})) {
                    ContractBreach b = breach(ContractBreach::kLock, i);
                    b.what = lock + " must be taken before " + l + ", which is already held here";
                    p_.found(std::move(b));
                }
        const auto [it, fresh] = s.locks.try_emplace(lock, Hold{shared, sure});
        if (!fresh && sure) it->second = {shared && it->second.shared, true};
    }
    void drop(const std::string& lock, State& s) {
        s.locks.erase(lock);
        freed_.insert(lock);
    }
    void locks(const LockCall& l, size_t open, size_t e, State& s, size_t i) {
        std::string lock;
        if (l.kind == LockCall::kIrqOff || l.kind == LockCall::kIrqOn) lock = kIrqLock;
        else if (l.argument < 0) lock = std::string(l.name) == "xTaskResumeAll" ? "vTaskSuspendAll()" : std::string(l.name) + "()";
        else if (const auto parts = c_.parts(open, e); static_cast<size_t>(l.argument) < parts.size()) lock = place(parts[static_cast<size_t>(l.argument)].first, parts[static_cast<size_t>(l.argument)].second);
        apply(l.kind, lock, s, i);
        // (spin_lock_irqsave: both.)
        if (l.name.find("_irq") != std::string_view::npos && l.kind != LockCall::kIrqOff && l.kind != LockCall::kIrqOn) apply(l.kind == LockCall::kRelease ? LockCall::kIrqOn : LockCall::kIrqOff, std::string(kIrqLock), s, i);
    }
    void apply(LockCall::Kind kind, const std::string& lock, State& s, size_t i) {
        const bool frees = kind == LockCall::kRelease || kind == LockCall::kIrqOn;
        if (lock.empty()) {  // (one that can't be named)
            if (!frees) s.unknown = true;
            else
                for (auto& [l, h] : s.locks) h.sure = false;
            return;
        }
        if (frees) drop(lock, s);
        else take(lock, kind == LockCall::kTakeShared, kind != LockCall::kTry, s, i);
    }
    // object.lock(): a lock's own, or a scoped lock's.
    bool lock_by(const LockCall& l, size_t begin, size_t i, const std::string& object, State& s) {
        if (i == begin + 2) {
            const auto local = locals_.find(c_.w(begin));
            if (local != locals_.end() && local->second.guard) {
                for (const std::string& lock : local->second.guards) apply(l.kind, lock, s, i);
                return true;
            }
        }
        const Strings types = types_at(begin, i - 1);
        const bool lockable = !types.empty() ? p_.lock_types(types) : lock_name(object.ends_with("()") ? std::string_view(object).substr(0, object.size() - 2) : std::string_view(object));
        if (!lockable) return false;
        apply(l.kind, object, s, i);
        return true;
    }

    // Every rule of what is called, against the call.
    void called(Site at, size_t open, size_t e, State& s, bool dropped) {
        if (at.to.empty()) return;
        std::vector<const Function*> all;
        for (const int n : at.to) all.push_back(&p_.functions_[static_cast<size_t>(n)]);
        const Function& f = *all[0];
        if (!trying_) {
            if (std::ranges::any_of(all, [](const Function* x) { return !x->rules.empty(); })) ++p_.r_.checked;
            // Broken only where each of the functions it could be is.
            for (const FunctionRule& r : f.rules) {
                std::optional<Found> first = check(f, r, at, open, e, s, dropped);
                for (size_t n = 1; first && n < all.size(); ++n)
                    if (std::ranges::none_of(all[n]->rules, [&](const FunctionRule& o) { return o.rule.what == r.rule.what && check(*all[n], o, at, open, e, s, dropped); })) first.reset();
                if (!first) continue;
                Project::said_by(r, &first->breach);
                if (first->lock) wait(std::move(*first->lock), std::move(first->breach));
                else p_.found(std::move(first->breach));
            }
        }
        // What it does to the locks.
        const bool sure = all.size() == 1;
        bool said = false;
        for (const FunctionRule& r : f.rules) {
            const Rule::What w = r.rule.what;
            if (w != Rule::kTakes && w != Rule::kTakesShared && w != Rule::kLetsGo && w != Rule::kMayTake) continue;
            said = true;
            for (const std::string& a : r.rule.args) {
                const std::optional<std::string> l = p_.theirs(a, f, r.params, at);
                if (!l || l->empty()) s.unknown = s.unknown || w != Rule::kLetsGo;
                else if (w == Rule::kLetsGo) drop(*l, s);
                else take(*l, w == Rule::kTakesShared, sure && w != Rule::kMayTake, s, open);
            }
        }
        if (!said) {
            for (const std::string& a : f.takes)
                if (const auto l = p_.theirs(a, f, f.is.params, at)) take(*l, false, sure, s, open);
                else s.unknown = true;
            for (const std::string& a : f.lets_go)
                if (const auto l = p_.theirs(a, f, f.is.params, at)) drop(*l, s);
        }
        if (!trying_) p_.units_[unit_].sites.push_back(std::move(at));
    }
    struct Found {
        ContractBreach breach;
        std::optional<std::string> lock;  // (it may be the callers' to hold)
    };
    std::optional<Found> check(const Function& f, const FunctionRule& r, const Site& at, size_t open, size_t e, const State& s, bool dropped) const {
        ContractBreach b;
        b.file = at.file, b.line = at.line, b.col = at.col;
        const std::string name = f.is.label() + "()";
        switch (r.rule.what) {
            case Rule::kCondition: {
                b.kind = ContractBreach::kCondition;
                const auto parts = c_.parts(open, e);
                std::string given;
                const ContractNames names = [&](std::string_view n) -> std::optional<std::string> {
                    const auto p = std::ranges::find(r.params, n);
                    if (p == r.params.end()) return std::nullopt;
                    const size_t k = static_cast<size_t>(p - r.params.begin());
                    if (k >= parts.size()) return std::string();
                    std::string text = c_.text(parts[k].first, parts[k].second);
                    if (text.starts_with('-') && whole_number(f, k)) return std::string();  // (a large number then)
                    const std::string is = std::string(n) + " is " + text;
                    if (given.find(is) == std::string::npos) given += (given.empty() ? "" : ", ") + is;
                    return text;
                };
                const ContractNames constants = [&](std::string_view n) -> std::optional<std::string> {
                    if (locals_.contains(n)) return std::nullopt;
                    const auto c = p_.constants_.find(std::string(n.substr(n.rfind(':') + 1)));
                    return c == p_.constants_.end() || c->second.empty() ? std::nullopt : std::optional(c->second);
                };
                if (r.rule.args.empty() || contract_holds(r.rule.args[0], names, constants).value_or(true) || given.empty()) return std::nullopt;
                b.what = name + " asks for " + r.rule.args[0] + ", and " + given + " here";
                return Found{std::move(b), std::nullopt};
            }
            case Rule::kHolds:
            case Rule::kHoldsShared:
            case Rule::kLetsGo: {
                if (fn_.unchecked) return std::nullopt;
                b.kind = ContractBreach::kLock;
                for (const std::string& a : r.rule.args) {
                    const std::optional<std::string> l = p_.theirs(a, f, r.params, at);
                    if (!l) continue;
                    if (fn_.made && (at.object.empty() ? !f.is.cls.empty() && *l == a && !p_.variable("", root_of(a), at_.file) : own(root_of(at.object)))) continue;
                    if (fn_.made && f.is.cls.empty() && *l != a && own(root_of(*l))) continue;  // (a member of its own handed on)  // (its own object, being made)
                    if (const auto o = locals_.find(root_of(at.object)); !at.object.empty() && o != locals_.end() && o->second.made) continue;
                    if (*l == kIrqLock && interrupt_name(fn_.is.name)) continue;
                    std::string other;
                    const Held h = held(s, *l, &other);
                    if (h == Held::kYes || h == Held::kMaybe || (h == Held::kReading && r.rule.what != Rule::kHolds) || (h == Held::kOther && !compares(*l, other))) continue;
                    const std::string needs = l->empty() ? "a lock" : *l == kIrqLock ? std::string("interrupts") : shown(*l);
                    b.what = name + " needs " + needs + (*l == kIrqLock ? " off, and they are on here" : h == Held::kReading ? " held to write, and it is held here only to read" : h == Held::kOther ? " held; " + shown(other) + " is held here, not that" : std::string(" held, and it isn't here"));
                    b.unsure = h == Held::kOther || l->empty() || from_cast(*l);
                    return Found{std::move(b), h == Held::kNo ? l : std::nullopt};
                }
                return std::nullopt;
            }
            case Rule::kNotHolding:
                if (fn_.unchecked) return std::nullopt;
                b.kind = ContractBreach::kLock;
                for (const std::string& a : r.rule.args) {
                    const std::optional<std::string> l = p_.theirs(a, f, r.params, at);
                    if (!l || l->empty()) continue;
                    const Held h = held(s, *l);
                    if (h != Held::kYes && h != Held::kReading) continue;
                    b.what = name + " must not be called with " + shown(*l) + " held, and it is held here";
                    return Found{std::move(b), std::nullopt};
                }
                return std::nullopt;
            case Rule::kMustUse:
                if (!dropped) return std::nullopt;
                b.kind = ContractBreach::kError;
                b.what = name + "'s result must be used, and it is dropped here";
                return Found{std::move(b), std::nullopt};
            case Rule::kThrows:
                if (!fn_.is.nothrow || tries_ > 0 || lambda_ > 0) return std::nullopt;
                b.kind = ContractBreach::kError;
                b.what = name + " can throw, and " + fn_.is.label() + "() is noexcept: that would end the program";
                return Found{std::move(b), std::nullopt};
            default: return std::nullopt;
        }
    }
    // Whether a parameter is a number with no sign.
    bool whole_number(const Function& f, size_t n) const {
        const Signature& s = p_.files_[f.parts[0].file]->sigs.sigs[f.parts[0].sig];
        if (n >= s.params.size()) return true;
        for (const std::string& w : s.params[n].type) {
            const std::string t = w.substr(w.rfind(':') + 1);
            if (t == "unsigned" || t == "size_t" || (t.starts_with('u') && t.size() < 5 && t.size() > 1 && std::isdigit(static_cast<unsigned char>(t[1]))) || t.starts_with("uint") || t == "uptr" || t == "uintptr_t") return true;
        }
        return false;
    }

    Project& p_;
    Function& fn_;
    int number_;
    Function::Part at_;
    const ContractFile& file_;
    const Signature& sig_;
    CodeWords c_;
    bool trying_;
    size_t unit_ = 0;
    std::map<std::string, Local, std::less<>> locals_;
    std::vector<std::string> scope_;  // the open block's scoped locks
    std::map<std::string, State, std::less<>> labels_;
    State chosen_;  // the state a switch chose from
    std::optional<State> exit_;
    std::set<std::string> freed_, data_said_;
    std::pair<size_t, size_t> whole_{kNoWord, kNoWord};  // the statement, where it is an expression
    int deep_ = 0, tries_ = 0, lambda_ = 0, plain_ = 0;
};

void Project::bodies() {
    // Functions that only return a place of their own.
    for (const Function& f : functions_) {
        if (f.parts.empty() || f.defined == kNoWord || !f.is.params.empty() || f.is.cls.empty()) continue;
        const Function::Part& p = f.parts[f.defined];
        const Signature& s = files_[p.file]->sigs.sigs[p.sig];
        std::string gives;
        if (s.body.b - s.brace < 120) {
            const CodeWords c(files_[p.file]->text, {s.brace, s.body.b});
            if (c.w(1) == "return" && c.size() > 4 && c.w(c.size() - 2) == ";") gives = code_place(c, 2, c.size() - 2);
        }
        if (gives.starts_with("*.") || gives.find('(') != std::string::npos || gives.find('[') != std::string::npos) gives.clear();
        const auto [it, fresh] = accessors_.emplace(f.is.name, gives);
        if (!fresh && it->second != gives) it->second.clear();
    }
    // A class whose own methods are said to take it is a lock.
    for (const auto& f : files_)
        for (const Variable& v : f->variables)
            if (!v.types.empty() && lock_type(v.types[0])) locks_.insert(v.types[0]);
    for (const Function& f : functions_)
        for (const FunctionRule& r : f.rules)
            if ((r.rule.what == Rule::kTakes || r.rule.what == Rule::kTakesShared) && has(r.rule.args, "this")) locks_.insert(f.is.cls);
    // First what bodies that call a lock's functions leave held: whoever calls them has it after.
    for (size_t i = 0; i < functions_.size(); ++i) {
        const Function& f = functions_[i];
        if (f.parts.empty() || f.defined == kNoWord) continue;
        const Function::Part& p = f.parts[f.defined];
        const Signature& s = files_[p.file]->sigs.sigs[p.sig];
        const std::string_view body = std::string_view(files_[p.file]->text).substr(s.body.a, s.body.b - s.body.a);
        if (body.find("lock") == std::string_view::npos && body.find("Lock") == std::string_view::npos && body.find("LOCK") == std::string_view::npos && body.find("Semaphore") == std::string_view::npos && body.find("mutex") == std::string_view::npos &&
            body.find("CRITICAL") == std::string_view::npos && body.find("irq") == std::string_view::npos && body.find("nterrupts") == std::string_view::npos)
            continue;
        Walker(*this, static_cast<int>(i), true).run();
    }
    for (size_t i = 0; i < functions_.size(); ++i) {
        if (functions_[i].parts.empty() || functions_[i].defined == kNoWord) continue;
        Walker(*this, static_cast<int>(i), false).run();
        ++r_.read;
    }
}

}  // namespace

ContractReport contracts_read(const std::vector<std::shared_ptr<const ContractFile>>& files) { return Project(files).run(); }

}  // namespace blit

// Which declaration goes with which definition, what of the two no longer
// matches, and the edits that carry one side to the other or write the one
// that is missing (signatures.hpp; the reading is signatures.cpp's).
#include <algorithm>
#include <functional>
#include <iterator>
#include <optional>
#include <utility>

#include "signatures.hpp"

namespace blit {

namespace {

using Names = std::map<std::string, std::string, std::less<>>;

std::string_view of(std::string_view text, SigRange r) { return r.empty() ? std::string_view() : text.substr(r.a, r.b - r.a); }

std::vector<std::string> split_scope(const std::string& s) {
    std::vector<std::string> out;
    int depth = 0;
    size_t from = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '<') ++depth;
        else if (s[i] == '>') --depth;
        else if (depth == 0 && s.compare(i, 2, "::") == 0) {
            out.push_back(s.substr(from, i - from));
            from = ++i + 1;
        }
    }
    if (from < s.size()) out.push_back(s.substr(from));
    return out;
}
std::string join(const std::vector<std::string>& parts, size_t from = 0) {
    std::string out;
    for (size_t i = from; i < parts.size(); ++i) out += (out.empty() ? "" : "::") + parts[i];
    return out;
}
bool starts(const std::vector<std::string>& a, const std::vector<std::string>& with) { return with.size() <= a.size() && std::equal(with.begin(), with.end(), a.begin()); }

bool word_same(const std::string& a, const std::string& b) {
    if (a == b) return true;
    const std::string &l = a.size() > b.size() ? a : b, &s = a.size() > b.size() ? b : a;
    return !s.empty() && l.size() > s.size() + 2 && l.ends_with(s) && l.compare(l.size() - s.size() - 2, 2, "::") == 0 && s[0] != ':';
}
bool words_equal(const SigWords& a, const SigWords& b) { return std::ranges::equal(a, b, word_same); }

SigWords expand(SigWords w, const std::vector<const SigFile*>& files) {
    for (int round = 0; round < 8; ++round) {
        SigWords out;
        bool any = false;
        for (std::string& x : w) {
            const std::string last = x.substr(x.rfind(':') == std::string::npos ? 0 : x.rfind(':') + 1);
            const SigWords* to = nullptr;
            for (const SigFile* f : files)
                for (auto [it, end] = f->aliases.equal_range(last); it != end && !to; ++it)
                    if (word_same(it->second.whole, x)) to = &it->second.to;
            if (!to) {
                out.push_back(std::move(x));
                continue;
            }
            any = true;
            out.insert(out.end(), to->begin(), to->end());
        }
        w = std::move(out);
        if (!any || w.size() > 200) break;
    }
    return w;
}

using Files = std::vector<const SigFile*>;

bool params_same(const std::vector<SigParam>& a, const std::vector<SigParam>& b, const Files& files) {
    return a.size() == b.size() && std::ranges::equal(a, b, [&](const SigParam& x, const SigParam& y) { return sig_words_same(x.type, y.type, files); });
}

bool templates_same(const Signature& a, const Signature& b, const Files& files) {
    return a.templated == b.templated && (!a.templated || params_same(a.own_template.params, b.own_template.params, files));
}

SigWords raised(const Signature& s) { return s.name.starts_with("~") && s.noexcept_words == SigWords{"noexcept"} ? SigWords{} : s.noexcept_words; }

// What of the two does not match (SigDiff).
u32 differs(const Signature& decl, const Signature& def, const Files& files) {
    u32 d = 0;
    if (!params_same(decl.params, def.params, files)) d |= kSigParams;
    if (!sig_words_same(decl.returns_words, def.returns_words, files)) d |= kSigReturn;
    auto sorted = [](const std::string& q) {
        return std::pair{std::pair{q.contains("const"), q.contains("volatile")}, std::ranges::count(q, '&')};
    };
    if (sorted(decl.quals_text) != sorted(def.quals_text)) d |= kSigQuals;
    if (!sig_words_same(raised(decl), raised(def), files)) d |= kSigNoexcept;
    if (!templates_same(decl, def, files)) d |= kSigTemplate;
    if (!sig_words_same(decl.needs_words, def.needs_words, files) || !sig_words_same(decl.own_template.needs_words, def.own_template.needs_words, files)) d |= kSigRequires;
    if (decl.constant != def.constant) d |= kSigConstexpr;
    auto given = [](const std::vector<SigParam>& ps) { return std::ranges::any_of(ps, [](const SigParam& p) { return !p.value.empty(); }); };
    if (given(def.params) || given(def.own_template.params)) d |= kSigDefault;
    return d;
}

bool names_differ(const Signature& a, const Signature& b) {
    for (size_t i = 0; i < a.params.size() && i < b.params.size(); ++i)
        if (!a.params[i].called.empty() && !b.params[i].called.empty() && a.params[i].called != b.params[i].called) return true;
    return false;
}

// How like each other two signatures of one name are: the parameters that agree.
int likeness(const Signature& a, const Signature& b, const Files& files) {
    int n = a.params.size() == b.params.size() ? 1 : 0;
    for (const SigParam& p : a.params)
        for (const SigParam& q : b.params) {
            if (sig_words_same(p.type, q.type, files)) n += 2;
            if (!p.called.empty() && p.called == q.called) n += 2;
        }
    return n;
}

u64 hash_of(std::string_view s) {
    u64 h = 1469598103934665603ull;
    for (const char c : s) h = (h ^ static_cast<unsigned char>(c)) * 1099511628211ull;
    return h;
}

}  // namespace

bool sig_words_same(const SigWords& a, const SigWords& b, const Files& files) {
    return words_equal(a, b) || words_equal(expand(a, files), expand(b, files));
}

std::string sig_diff_words(u32 diff, const Signature& sig) {
    std::vector<std::string> w;
    if (diff & kSigTemplate) w.emplace_back("template parameters");
    if (diff & kSigParams) w.emplace_back("parameters");
    if (diff & kSigReturn) w.emplace_back("return type");
    if (diff & kSigQuals) w.emplace_back(sig.quals_text.contains('&') ? "const or &" : "const");
    if (diff & kSigNoexcept) w.emplace_back("noexcept");
    if (diff & kSigRequires) w.emplace_back("requires");
    if (diff & kSigConstexpr) w.emplace_back("constexpr");
    if (diff & kSigDefault) w.emplace_back("default argument");
    std::string out;
    for (size_t i = 0; i < w.size(); ++i) out += (i == 0 ? "" : i + 1 == w.size() ? " and " : ", ") + w[i];
    return out;
}

std::vector<u64> sig_names(const SigFile& f, bool defined) {
    std::vector<u64> out;
    for (const Signature& s : f.sigs)
        if (s.defined == defined && !s.own && !s.no_other) out.push_back(hash_of(s.scope.substr(s.scope.rfind(':') == std::string::npos ? 0 : s.scope.rfind(':') + 1) + "::" + s.name));
    std::ranges::sort(out);
    out.erase(std::ranges::unique(out).begin(), out.end());
    return out;
}

std::vector<SigPair> sig_pairs(const std::vector<SigSource>& files) {
    Files all;
    std::set<std::string> classes;
    for (const SigSource& f : files) {
        all.push_back(&f.file);
        for (const SigScope& s : f.file.scopes)
            if (s.is_class) classes.insert(s.name);
    }
    auto at = [&](SigRef r) -> const Signature& { return files[r.file].file.sigs[r.sig]; };
    // (`using namespace ns;` and then Widget::draw: ns::Widget's.)
    auto scope_of = [&](SigRef r) {
        const Signature& s = at(r);
        if (s.scope.empty() || s.scope == s.around || classes.contains(s.scope)) return s.scope;
        for (const std::string& space : files[r.file].file.used_spaces)
            if (classes.contains(space + "::" + s.scope)) return space + "::" + s.scope;
        return s.scope;
    };
    std::map<std::string, std::pair<std::vector<SigRef>, std::vector<SigRef>>> groups;  // (each name's declarations and definitions)
    for (size_t f = 0; f < files.size(); ++f)
        for (size_t i = 0; i < files[f].file.sigs.size(); ++i) {
            const SigRef r{f, i};
            if (at(r).no_other) continue;
            auto& [decls, defs] = groups[scope_of(r) + "::" + at(r).name];
            (at(r).defined ? defs : decls).push_back(r);
        }
    std::vector<SigPair> out;
    auto pair = [&](SigRef decl, SigRef def) {
        SigPair p{decl, def, 0, false};
        const Signature &a = at(decl), &b = at(def);
        if (a.plain && b.plain) p.diff = differs(a, b, all), p.names = names_differ(a, b);
        out.push_back(p);
    };
    for (auto& [_, group] : groups) {
        const auto& [decls, defs] = group;
        if (decls.empty() || defs.empty()) continue;
        auto fits = [&](SigRef d, SigRef f, bool exact) {
            const Signature &a = at(d), &b = at(f);
            if (!params_same(a.params, b.params, all) || !templates_same(a, b, all)) return false;
            return !exact || !(differs(a, b, all) & (kSigQuals | kSigRequires));
        };
        std::set<SigRef> exact_somewhere;
        for (const SigRef d : decls)
            for (const SigRef f : defs)
                if (fits(d, f, true)) exact_somewhere.insert(d);
        // Each file's definitions by themselves: another file may define the
        // same for another platform.
        for (size_t file = 0; file < files.size(); ++file) {
            std::vector<SigRef> f_left, d_left;
            for (const SigRef f : defs)
                if (f.file == file) f_left.push_back(f);
            if (f_left.empty()) continue;
            for (const SigRef d : decls)
                if (d.file == file || !at(d).own) d_left.push_back(d);
            // (In one file, one defined elsewhere as it is declared, or a function and a template of its name: overloads.)
            auto overloads = [&](SigRef d, SigRef f) { return d.file == f.file && (exact_somewhere.contains(d) || (at(d).templated != at(f).templated && at(d).scope == at(f).around)); };
            for (const bool exact : {true, false}) {
                std::vector<SigRef> f_next;
                std::set<SigRef> taken;
                for (const SigRef f : f_left) {
                    bool any = false;
                    for (const SigRef d : d_left)
                        if (!taken.contains(d) && !(at(f).own && d.file != file) && fits(d, f, exact)) pair(d, f), taken.insert(d), any = true;
                    if (!any) f_next.push_back(f);
                }
                std::erase_if(d_left, [&](SigRef d) { return taken.contains(d); });
                f_left = std::move(f_next);
            }
            // What is left: changed on one side. Those of one overload
            // declared more than once are one.
            auto settle = [&](std::vector<SigRef> ds) {
                std::vector<std::vector<SigRef>> same;
                for (const SigRef d : ds) {
                    auto it = std::ranges::find_if(same, [&](const std::vector<SigRef>& g) { return params_same(at(g[0]).params, at(d).params, all) && at(g[0]).quals_text == at(d).quals_text; });
                    if (it == same.end()) same.push_back({d});
                    else it->push_back(d);
                }
                std::vector<SigRef> fs = f_left;
                std::erase_if(fs, [&](SigRef f) { return at(f).own && std::ranges::none_of(ds, [&](SigRef d) { return d.file == f.file; }); });
                std::erase_if(fs, [&](SigRef f) { return std::ranges::all_of(ds, [&](SigRef d) { return overloads(d, f); }); });
                while (!same.empty() && !fs.empty()) {
                    size_t bd = 0, bf = 0;
                    if (same.size() > 1 || fs.size() > 1) {  // (the two most like each other, when nothing is as like either)
                        int best = 0;
                        bool tie = true;
                        for (size_t i = 0; i < same.size(); ++i)
                            for (size_t j = 0; j < fs.size(); ++j)
                                if (const int n = likeness(at(same[i][0]), at(fs[j]), all); n > best) best = n, bd = i, bf = j, tie = false;
                                else if (n == best && (i == bd || j == bf)) tie = true;
                        if (tie) return false;
                    }
                    for (const SigRef d : same[bd])
                        if (!(at(fs[bf]).own && d.file != fs[bf].file)) pair(d, fs[bf]);
                    std::erase(f_left, fs[bf]);
                    fs.erase(fs.begin() + static_cast<std::ptrdiff_t>(bf));
                    same.erase(same.begin() + static_cast<std::ptrdiff_t>(bd));
                }
                return true;
            };
            if (!settle(d_left)) {
                // (Several could be meant: not those that another file defines as they are.)
                for (const SigPair& p : out) std::erase(d_left, p.decl);
                std::erase_if(d_left, [&](SigRef d) { return exact_somewhere.contains(d); });
                settle(d_left);
            }
        }
    }
    std::ranges::sort(out, {}, [](const SigPair& p) { return std::pair{p.decl, p.def}; });
    return out;
}

namespace {

constexpr std::string_view kStd[] = {"any", "array", "atomic", "bitset", "byte", "deque", "expected", "filesystem", "forward_list", "function", "initializer_list", "istream", "list", "map", "monostate", "move_only_function", "multimap", "multiset", "mutex", "nullopt_t", "optional", "ostream", "pair", "queue", "set", "shared_ptr", "size_t", "span", "stack", "stop_token", "string", "string_view", "stringstream", "thread", "tuple", "unique_ptr", "unordered_map", "unordered_set", "variant", "vector", "weak_ptr"};

// Where a name written on one side is found, for it to be written on the
// other: the scopes the files know, and those the file's own `using` opens.
struct Place {
    const SigSource* file = nullptr;
    std::vector<std::string> sees;   // the scope a name is looked for in, from its innermost out
    std::string written;             // how its own class is written there ("Widget<T>": what qualifies the definition's name), if it has to be
    std::vector<std::string> owner;  // that class, whole
    bool of_template = false;
};

class Carrier {
public:
    Carrier(const std::vector<SigSource>& files, SigEdits& out) : files_(files), out_(out) {}

    void edit(size_t file, u64 a, u64 b, std::string text) {
        if (a == b && text.empty()) return;
        if (of(files_[file].text, {a, b}) == text) return;
        out_.files[file].push_back({a, b, std::move(text), 0});
    }
    void note(std::string n) {
        if (std::ranges::find(out_.notes, n) == out_.notes.end()) out_.notes.push_back(std::move(n));
    }
    // The edits in order, those at one place as they came.
    void finish() {
        for (auto& [_, edits] : out_.files) {
            std::ranges::stable_sort(edits, {}, &PlanEdit::start);
            for (size_t i = 0; i < edits.size(); ++i) edits[i].from = i;
        }
        for (auto& [file, edits] : out_.files) std::erase_if(edits, [&](const PlanEdit& e) { return of(files_[file].text, {e.start, e.end}) == e.text; });
        std::erase_if(out_.files, [](const auto& f) { return f.second.empty(); });
    }

    // Where in the scopes around `sees` a type of this name was declared
    // (nothing: not known).
    std::optional<std::vector<std::string>> found(const std::string& name, const Place& from) const {
        for (size_t n = from.sees.size() + 1; n-- > 0;) {
            const std::vector<std::string> at(from.sees.begin(), from.sees.begin() + static_cast<std::ptrdiff_t>(n));
            const std::string whole = at.empty() ? name : join(at) + "::" + name;
            for (const SigSource& f : files_)
                if (f.file.types.contains(whole)) return at;
        }
        if (const auto it = from.file->file.used_names.find(name); it != from.file->file.used_names.end()) return split_scope(it->second);
        for (const std::string& space : from.file->file.used_spaces) {
            if (space == "std" && std::ranges::find(kStd, name) != std::end(kStd)) return std::vector<std::string>{"std"};
            for (const SigSource& f : files_)
                if (f.file.types.contains(space + "::" + name)) return split_scope(space);
        }
        return std::nullopt;
    }

    // Text of one side as it is to be written on the other: the templates'
    // parameters by the other's names, a type qualified where it could not
    // be found there, and by no more than it needs (`strip`: what a
    // definition's return type had to say, a declaration need not).
    std::string carried(const SigSource& f, SigRange r, const Names& names, const Place& from, const Place& to, bool strip) const {
        if (r.empty()) return {};
        const std::vector<SigToken> toks = sig_tokens(f.text, r);
        auto w = [&](size_t i) { return i < toks.size() ? of(f.text, {toks[i].a, toks[i].b}) : std::string_view(); };
        std::string out;
        u64 last = r.a;
        for (size_t i = 0; i < toks.size(); ++i) {
            if (toks[i].kind != SigToken::kName) continue;
            const std::string_view prev = i ? w(i - 1) : std::string_view();
            if (prev == "::" || prev == "." || prev == "->") continue;
            const std::string name(w(i));
            if (const auto it = names.find(name); it != names.end()) {
                out += std::string_view(f.text).substr(last, toks[i].a - last);
                out += it->second;
                last = toks[i].b;
                continue;
            }
            if (strip) {
                // (typename Widget<T>::Iter, where Widget is around it already: Iter.)
                size_t j = i, cut = i;
                const size_t n0 = name == "typename" ? i + 1 : i;
                j = n0;
                while (j < toks.size() && toks[j].kind == SigToken::kName && std::ranges::find(to.sees, std::string(w(j))) != to.sees.end()) {
                    size_t k = j + 1;
                    if (w(k) == "<") {
                        int depth = 0;
                        for (; k < toks.size(); ++k) {
                            depth += w(k) == "<" ? 1 : w(k) == ">" ? -1 : 0;
                            if (depth == 0) break;
                        }
                        ++k;
                    }
                    if (w(k) != "::" || k + 1 >= toks.size()) break;
                    j = cut = k + 1;
                }
                if (cut > n0) {
                    out += std::string_view(f.text).substr(last, toks[i].a - last);
                    last = toks[cut].a;
                    i = cut;
                    continue;
                }
                if (n0 != i) continue;
            }
            const auto at = found(name, from);
            if (!at || at->empty() || starts(to.sees, *at)) continue;
            const std::string whole = join(*at);
            if (std::ranges::find(to.file->file.used_spaces, whole) != to.file->file.used_spaces.end()) continue;
            if (const auto it = to.file->file.used_names.find(name); it != to.file->file.used_names.end() && it->second == whole) continue;
            out += std::string_view(f.text).substr(last, toks[i].a - last);
            if (!to.written.empty() && *at == to.owner) {
                out += (to.of_template && prev != "typename" ? "typename " : "") + to.written + "::";
            } else {
                size_t shared = 0;
                while (shared < at->size() && shared < to.sees.size() && (*at)[shared] == to.sees[shared]) ++shared;
                if (shared == at->size()) --shared;
                out += join(*at, shared) + "::";
            }
            last = toks[i].a;
        }
        out += std::string_view(f.text).substr(last, r.b - last);
        return out;
    }

    const std::vector<SigSource>& files_;
    SigEdits& out_;
};

// Where the names of a signature are looked for: past its own name (its
// parameters, what follows them) in what it is a member of; before it (what
// it returns) only in the scope it is written in.
Place inside_of(const SigSource& f, const Signature& s) { return {&f, split_scope(s.scope), {}, {}, false}; }
Place before_of(const SigSource& f, const Signature& s) {
    Place p{&f, split_scope(s.around), {}, {}, false};
    if (s.scope != s.around) {
        const std::string_view named = of(f.text, s.named);
        const u64 cut = s.last_name.a - s.named.a;
        p.written = std::string(named.substr(0, cut >= 2 ? cut - 2 : 0));
        if (const size_t op = p.written.rfind("::"); s.name.starts_with("operator") && named.contains("operator")) {
            (void)op;
            p.written = std::string(named.substr(0, named.find("::operator")));
        }
        p.owner = split_scope(s.scope);
        p.of_template = !s.outer.empty();
    }
    return p;
}

constexpr size_t kNew = ~size_t{0};

// Which of the other side's parameters each of these was: by its name, else
// the one of its type between those that are settled, else by its place.
std::vector<size_t> aligned(const std::vector<SigParam>& from, const std::vector<SigParam>& to, const Files& files) {
    std::vector<size_t> out(from.size(), kNew);
    std::vector<bool> used(to.size(), false);
    if (params_same(from, to, files)) {
        // (Two of one type may have changed places: their names say so, if it is the same names.)
        std::multiset<std::string> a, b;
        for (const SigParam& p : from) a.insert(p.called);
        for (const SigParam& p : to) b.insert(p.called);
        if (a != b || a.contains(""))
            for (size_t i = 0; i < out.size(); ++i) out[i] = i;
        if (a != b || a.contains("")) return out;
    }
    for (size_t i = 0; i < from.size(); ++i)
        for (size_t j = 0; j < to.size(); ++j)
            if (!used[j] && !from[i].called.empty() && from[i].called == to[j].called) {
                out[i] = j;
                used[j] = true;
                break;
            }
    // (As many as there were: one of the same type in the same place.)
    for (size_t i = 0; from.size() == to.size() && i < from.size(); ++i)
        if (out[i] == kNew && !used[i] && sig_words_same(from[i].type, to[i].type, files)) out[i] = i, used[i] = true;
    // Each gap between those: its ends' places, when they are in order.
    size_t i = 0;
    while (i < from.size()) {
        if (out[i] != kNew) {
            ++i;
            continue;
        }
        size_t e = i;
        while (e < from.size() && out[e] == kNew) ++e;
        const size_t lo = i ? out[i - 1] + 1 : 0, hi = e < from.size() ? out[e] : to.size();
        std::vector<size_t> free;
        for (size_t j = lo; j < hi && j < to.size(); ++j)
            if (!used[j]) free.push_back(j);
        // (The longest run of one type, in order: from both ends, then the rest.)
        std::vector<std::vector<int>> best(e - i + 1, std::vector<int>(free.size() + 1, 0));
        auto same = [&](size_t a, size_t b) {
            const SigParam &p = from[i + a], &q = to[free[b]];
            return sig_words_same(p.type, q.type, files) && (p.called.empty() || q.called.empty() || from.size() == to.size());
        };
        for (size_t a = e - i; a-- > 0;)
            for (size_t b = free.size(); b-- > 0;) best[a][b] = std::max({best[a + 1][b], best[a][b + 1], same(a, b) ? best[a + 1][b + 1] + 1 : 0});
        for (size_t a = 0, b = 0; a < e - i && b < free.size();) {
            if (same(a, b) && best[a][b] == best[a + 1][b + 1] + 1) out[i + a] = free[b], used[free[b]] = true, ++a, ++b;
            else if (best[a + 1][b] >= best[a][b + 1]) ++a;
            else ++b;
        }
        i = e;
    }
    // What is still new and what is still not named, in one gap: changed.
    for (i = 0; i < from.size(); ++i) {
        if (out[i] != kNew) continue;
        size_t lo = 0, hi = to.size();
        for (size_t p = i; p-- > 0;)
            if (out[p] != kNew) {
                lo = out[p] + 1;
                break;
            }
        for (size_t p = i + 1; p < from.size(); ++p)
            if (out[p] != kNew) {
                hi = out[p];
                break;
            }
        size_t news = 0, gone = 0;
        for (size_t p = i; p < from.size() && out[p] == kNew; ++p) ++news;
        for (size_t p = i; p-- > 0 && out[p] == kNew;) ++news;
        for (size_t j = lo; j < hi && j < to.size(); ++j) gone += !used[j];
        // (As many on both sides: each was changed. Otherwise some were
        // added or taken away, and which cannot be told: written anew.)
        if (gone == 0 || (gone != news && from.size() != to.size())) continue;
        for (size_t j = lo; j < hi && j < to.size(); ++j)
            if (!used[j]) {
                out[i] = j;
                used[j] = true;
                break;
            }
    }
    return out;
}

struct Side {
    size_t file;
    const SigSource& src;
    const Signature& sig;
};

// A parameter of one side as the other writes it: its name, or without one.
std::string param_text(const Carrier& c, const Side& from, const SigParam& p, Names names, const Place& a, const Place& b, const std::string& called) {
    std::string out;
    if (p.name.empty()) {
        out = c.carried(from.src, p.decl, names, a, b, false);
        const bool simple = !of(from.src.text, p.decl).contains('(') && !of(from.src.text, p.decl).contains('[') && out != "...";
        if (!called.empty() && simple) out += (out.ends_with('*') || out.ends_with('&') ? "" : " ") + called;
        return out;
    }
    std::string head = c.carried(from.src, {p.decl.a, p.name.a}, names, a, b, false);
    std::string tail = p.name.b < p.decl.b ? c.carried(from.src, {p.name.b, p.decl.b}, names, a, b, false) : std::string();
    if (called.empty())
        while (!head.empty() && (head.back() == ' ' || head.back() == '\t')) head.pop_back();
    return head + called + tail;
}

// A list of parameters (a function's, a template's) made to say what the
// other side's says.
struct ListCarry {
    const std::vector<SigParam>& from;
    const std::vector<SigParam>& to;
    SigRange inside;               // the other's, between its brackets
    Names names;                   // templates' parameters by the other side's names
    const Place &a, &b;
    bool keep_names = false;       // (a template's: the other side's names stay)
    std::map<std::string, std::string> renamed;  // (out: a definition's parameters called otherwise now)
    std::vector<std::string> called;             // (what each is called there after)
};

void carry_list(Carrier& c, const Side& from, const Side& to, const Files& files, ListCarry& l) {
    const std::string_view there = to.src.text;
    const bool to_decl = !to.sig.defined;
    const std::vector<size_t> was = aligned(l.from, l.to, files);
    auto value_of = [&](size_t i) {  // (what goes after its " = ", "" for nothing)
        const SigParam& p = l.from[i];
        if (!to_decl) return std::string();
        if (!p.value.empty()) return c.carried(from.src, p.value, l.names, l.a, l.b, false);
        return was[i] == kNew ? std::string() : std::string(of(there, l.to[was[i]].value));
    };
    std::vector<std::string> texts;  // (each whole, as it is to be)
    for (size_t i = 0; i < l.from.size(); ++i) {
        const SigParam& p = l.from[i];
        std::string text, name = p.called;
        if (was[i] != kNew) {
            const SigParam& q = l.to[was[i]];
            if (l.keep_names ? !q.called.empty() : p.called.empty()) name = q.called;
            else if (q.called.empty() && !l.keep_names) name.clear();
            else if (!l.keep_names && !to_decl && q.called != p.called) l.renamed[q.called] = p.called;
            if (sig_words_same(p.type, q.type, files)) {
                text = of(there, q.decl);
                if (!q.name.empty()) text.replace(q.name.a - q.decl.a, q.name.b - q.name.a, name);
            }
        }
        if (text.empty()) text = param_text(c, from, p, l.names, l.a, l.b, name);
        if (const std::string v = value_of(i); !v.empty()) text += " = " + v;
        l.called.push_back(name);
        texts.push_back(std::move(text));
    }
    // (A default there with the spaces it had: not an edit.)
    for (size_t i = 0; i < l.from.size(); ++i)
        if (was[i] != kNew) {
            const SigParam& q = l.to[was[i]];
            if (!to_decl || q.value.empty()) continue;
            const std::string v = value_of(i);
            if (v != of(there, q.value)) continue;
            std::string& t = texts[i];
            t = t.substr(0, t.size() - v.size() - 3) + std::string(there.substr(q.decl.b, q.all.b - q.decl.b));
        }
    bool ordered = true;
    size_t last = kNew;
    for (const size_t w : was)
        if (w != kNew) ordered = ordered && (last == kNew || w > last), last = w;
    // One to a line there, or one after another.
    std::string between = ", ";
    bool lines = false;
    for (size_t j = 0; j + 1 < l.to.size() && !lines; ++j) {
        const std::string_view gap = there.substr(l.to[j].all.b, l.to[j + 1].all.a - l.to[j].all.b);
        if (const size_t nl = gap.rfind('\n'); nl != std::string_view::npos && (j == 0 || l.to.size() == 2)) {
            between = ",\n" + std::string(gap.substr(nl + 1));
            lines = true;
        }
    }
    if (l.from.empty()) return c.edit(to.file, l.inside.a, l.inside.b, "");
    const bool any_kept = last != kNew;
    if (l.to.empty() || !ordered || !any_kept) {
        std::string all;
        for (const std::string& t : texts) all += (all.empty() ? "" : between) + t;
        if (l.to.empty()) return c.edit(to.file, l.inside.a, l.inside.b, all);
        return c.edit(to.file, l.to.front().all.a, l.to.back().all.b, all);
    }
    std::vector<bool> kept(l.to.size(), false);
    size_t before = kNew;
    std::string first;  // (new ones before the first that was there)
    for (size_t i = 0; i < l.from.size(); ++i) {
        if (was[i] != kNew) {
            const SigParam& q = l.to[was[i]];
            if (!first.empty()) c.edit(to.file, q.all.a, q.all.a, std::exchange(first, {}));
            kept[was[i]] = true;
            c.edit(to.file, q.all.a, q.all.b, texts[i]);
            before = was[i];
        } else if (before == kNew) {
            first += texts[i] + between;
        } else {
            c.edit(to.file, l.to[before].all.b, l.to[before].all.b, between + texts[i]);
        }
    }
    for (size_t j = 0; j < l.to.size();) {
        if (kept[j]) {
            ++j;
            continue;
        }
        size_t e = j;
        while (e < l.to.size() && !kept[e]) ++e;
        if (e < l.to.size()) c.edit(to.file, l.to[j].all.a, l.to[e].all.a, "");
        else c.edit(to.file, l.to[j - 1].all.b, l.to[e - 1].all.b, "");
        j = e;
    }
}

// A definition's parameter called otherwise in its body as well: not after
// a "." or "->", nor a member set before the body.
void rename_in(Carrier& c, const Side& to, const std::map<std::string, std::string>& renamed) {
    if (renamed.empty()) return;
    const std::string_view text = to.src.text;
    // (What follows the parameters too: a noexcept, a trailing return type.)
    const std::vector<SigToken> toks = sig_tokens(text, {to.sig.inside.b + 1, to.sig.all.b});
    auto w = [&](size_t i) { return i < toks.size() ? of(text, {toks[i].a, toks[i].b}) : std::string_view(); };
    auto free = [&](size_t i) {  // (a name by itself)
        if (toks[i].kind != SigToken::kName) return false;
        const std::string_view prev = i ? w(i - 1) : std::string_view();
        if (prev == "." || prev == "->" || prev == "::") return false;
        return true;
    };
    std::set<size_t> members;  // (`: name(name)`: the first is the class's)
    int depth = 0;
    for (size_t i = 0; i < toks.size() && toks[i].a < to.sig.brace; ++i) {
        const std::string_view x = w(i);
        if (x == "(" || x == "{") ++depth;
        else if (x == ")" || x == "}") --depth;
        else if (depth == 0 && toks[i].a >= to.sig.body.a && (w(i + 1) == "(" || w(i + 1) == "{")) members.insert(i);
    }
    // (New names that are used in it already would be taken for these; those that only change places are not.)
    for (const auto& [was, now] : renamed) {
        bool clash = false;
        if (!renamed.contains(now))
            for (size_t i = 0; i < toks.size(); ++i) clash = clash || (free(i) && !members.contains(i) && w(i) == now);
        if (clash) c.note("the body uses " + now + " already: " + was + " keeps its name in it");
        else
            for (size_t i = 0; i < toks.size(); ++i)
                if (free(i) && !members.contains(i) && w(i) == was) c.edit(to.file, toks[i].a, toks[i].b, now);
    }
}

// A word or clause after the parameters (const, noexcept, requires): put
// where it goes, changed, or taken away with the space before it.
void carry_clause(Carrier& c, const Side& to, SigRange there, u64 where, const std::string& text) {
    const std::string_view t = to.src.text;
    if (!there.empty()) {
        u64 a = there.a;
        if (text.empty())
            while (a > 0 && (t[a - 1] == ' ' || t[a - 1] == '\t' || t[a - 1] == '\n' || t[a - 1] == '\r')) --a;
        return c.edit(to.file, a, there.b, text);
    }
    if (!text.empty()) c.edit(to.file, where, where, " " + text);
}

std::string line_indent(std::string_view text, u64 at) {
    const size_t nl = at ? text.rfind('\n', at - 1) : std::string_view::npos;
    const size_t from = nl == std::string_view::npos ? 0 : nl + 1;
    size_t to = from;
    while (to < text.size() && (text[to] == ' ' || text[to] == '\t')) ++to;
    return std::string(text.substr(from, to - from));
}
u64 line_from(std::string_view text, u64 at) {
    const size_t nl = at ? text.rfind('\n', at - 1) : std::string_view::npos;
    return nl == std::string_view::npos ? 0 : nl + 1;
}

// The templates' parameters of one side, by the other's names.
Names template_names(const Signature& from, const Signature& to, const Files& files) {
    Names out;
    auto add = [&](const std::string& a, const std::string& b) {
        if (!a.empty() && !b.empty() && a != b) out[a] = b;
    };
    for (size_t i = 0; i < from.outer_names.size() && i < to.outer_names.size(); ++i) add(from.outer_names[i], to.outer_names[i]);
    const std::vector<SigParam>&a = from.own_template.params, &b = to.own_template.params;
    const std::vector<size_t> was = aligned(a, b, files);
    for (size_t i = 0; i < a.size(); ++i)
        if (was[i] != kNew) add(a[i].called, b[was[i]].called);
    return out;
}

}  // namespace

SigEdits sig_carry(const std::vector<SigSource>& files, SigRef from_at, SigRef to_at) {
    SigEdits out;
    Carrier c(files, out);
    Files all;
    for (const SigSource& f : files) all.push_back(&f.file);
    const Side from{from_at.file, files[from_at.file], files[from_at.file].file.sigs[from_at.sig]};
    const Side to{to_at.file, files[to_at.file], files[to_at.file].file.sigs[to_at.sig]};
    const Signature &a = from.sig, &b = to.sig;
    if (!a.plain || !b.plain) {
        out.notes.emplace_back("a parameter is written with a macro: change it by hand");
        return out;
    }
    const Place a_in = inside_of(from.src, a), b_in = inside_of(to.src, b), a_before = before_of(from.src, a), b_before = before_of(to.src, b);
    const Names names = template_names(a, b, all);

    // The template's own header.
    if (a.templated && !b.templated) {
        std::string head = "template <";
        for (size_t i = 0; i < a.own_template.params.size(); ++i) {
            const SigParam& p = a.own_template.params[i];
            head += (i ? ", " : "") + c.carried(from.src, b.defined ? p.decl : p.all, names, a_before, b_before, false);
        }
        head += ">";
        if (!a.own_template.needs.empty()) head += " " + c.carried(from.src, a.own_template.needs, names, a_before, b_before, false);
        c.edit(to.file, b.decl_at, b.decl_at, head + "\n" + line_indent(to.src.text, b.decl_at));
    } else if (!a.templated && b.templated) {
        c.edit(to.file, b.own_template.all.a, b.decl_at, "");
    } else if (a.templated) {
        ListCarry l{a.own_template.params, b.own_template.params, b.own_template.inside, names, a_before, b_before, true, {}, {}};
        carry_list(c, from, to, all, l);
        if (!sig_words_same(a.own_template.needs_words, b.own_template.needs_words, all))
            carry_clause(c, to, b.own_template.needs, b.own_template.inside.b + 1, c.carried(from.src, a.own_template.needs, names, a_before, b_before, false));
    }

    // constexpr, and what it returns.
    if (a.constant != b.constant) {
        const std::string word = a.constant == Signature::kConstexpr ? "constexpr" : a.constant == Signature::kConsteval ? "consteval" : "";
        if (b.constexpr_at.empty()) {
            c.edit(to.file, b.decl_at, b.decl_at, word + " ");
        } else {
            u64 end = b.constexpr_at.b;
            while (word.empty() && end < to.src.text.size() && to.src.text[end] == ' ') ++end;
            c.edit(to.file, b.constexpr_at.a, end, word);
        }
    }

    ListCarry l{a.params, b.params, b.inside, names, a_in, b_in, false, {}, {}};
    carry_list(c, from, to, all, l);
    if (b.defined) {
        // (A new name that the body has for something else: the old one stays.)
        rename_in(c, to, l.renamed);
        for (const std::string& n : out.notes)
            for (const auto& [was, now] : l.renamed)
                if (n.starts_with("the body uses " + now + " "))
                    for (const SigParam& q : b.params)
                        if (q.called == was)
                            for (PlanEdit& e : out.files[to.file])
                                if (e.start <= q.name.a && e.end >= q.name.b)
                                    if (const size_t at = e.text.rfind(now); at != std::string::npos) e.text.replace(at, now.size(), was);
    }

    // What follows the parameters names them as the other side does.
    Names after = names;
    for (size_t i = 0; i < a.params.size() && i < l.called.size(); ++i)
        if (!a.params[i].called.empty() && !l.called[i].empty() && a.params[i].called != l.called[i]) after[a.params[i].called] = l.called[i];

    if (!sig_words_same(a.returns_words, b.returns_words, all) && !(a.returns.empty() && a.trailing.empty())) {
        const bool a_after = !a.trailing.empty(), b_after = !b.trailing.empty();
        const Place &pa = a_after ? a_in : a_before, &pb = b_after ? b_in : b_before;
        const std::string text = c.carried(from.src, a_after ? a.trailing : a.returns, a_after ? after : names, pa, pb, !a_after && !b.defined);
        const bool needs_params = a_after && !b_after && text.contains("decltype(");
        if (needs_params) {
            c.edit(to.file, b.returns.a, b.returns.b, "auto");
            const u64 at = std::max({b.inside.b + 1, b.quals.b, b.noexcept_at.b});
            c.edit(to.file, at, at, " -> " + c.carried(from.src, a.trailing, after, a_in, b_in, false));
        } else if (b_after) {
            c.edit(to.file, b.trailing.a, b.trailing.b, text);
        } else if (!b.returns.empty()) {
            c.edit(to.file, b.returns.a, b.returns.b, text);
        }
    }

    const u64 close = b.inside.b + 1;
    const u32 diff = a.defined ? differs(b, a, all) : differs(a, b, all);
    if (diff & kSigQuals) carry_clause(c, to, b.quals, close, a.quals_text);
    if (diff & kSigNoexcept) {
        const std::string text = raised(a).empty() ? std::string() : c.carried(from.src, a.noexcept_at, after, a_in, b_in, false);
        carry_clause(c, to, b.noexcept_at, std::max(close, b.quals.b), text);
    }
    if (!sig_words_same(a.needs_words, b.needs_words, all)) carry_clause(c, to, b.needs, b.tail, c.carried(from.src, a.needs, after, a_in, b_in, false));

    // A default written on the definition is the declaration's from now on.
    const Side& def = a.defined ? from : to;
    if (a.defined)
        for (const std::vector<SigParam>* ps : {&def.sig.own_template.params, &def.sig.params})
            for (const SigParam& p : *ps)
                if (!p.value.empty()) c.edit(def.file, p.decl.b, p.all.b, "");
    // (One with a default, and then one that has none.)
    if (!b.defined) {
        bool given = false;
        const std::vector<size_t> was = aligned(a.params, b.params, all);
        for (size_t i = 0; i < a.params.size(); ++i) {
            const bool has = !a.params[i].value.empty() || (was[i] != kNew && !b.params[was[i]].value.empty());
            if (given && !has && !of(from.src.text, a.params[i].decl).contains("...")) {
                c.note((a.params[i].called.empty() ? "parameter " + std::to_string(i + 1) : a.params[i].called) + " needs a default: one before it has one");
                break;
            }
            given = given || has;
        }
    }
    c.finish();
    return out;
}

bool sig_stays_in_header(const Signature& s) { return s.templated || !s.outer_names.empty() || s.constant != Signature::kConstexprNone; }

namespace {

// The first line of the comment right above a line (the line itself: none).
u64 with_comment(std::string_view text, u64 line) {
    bool block = false;
    while (line > 0) {
        const u64 up = line_from(text, line - 1);
        std::string_view l = text.substr(up, line - 1 - up);
        while (!l.empty() && std::string_view(" \t\r").contains(l.back())) l.remove_suffix(1);
        while (!l.empty() && std::string_view(" \t").contains(l.front())) l.remove_prefix(1);
        if (block) {
            if (l.starts_with("/*")) block = false;
        } else if (l.ends_with("*/")) {
            block = !l.starts_with("/*");
            if (!block && l.find("*/") + 2 != l.size()) break;
        } else if (!l.starts_with("//")) {
            break;
        }
        line = up;
    }
    return line;
}

// Past the line a place is on.
u64 next_line(std::string_view text, u64 at) {
    const size_t nl = text.find('\n', at);
    return nl == std::string_view::npos ? text.size() : nl + 1;
}

std::string shifted(const std::string& text, const std::string& indent) {
    std::string out;
    for (size_t i = 0; i < text.size();) {
        const size_t nl = std::min(text.find('\n', i), text.size() - 1) + 1;
        if (text[i] != '\n') out += indent;
        out += text.substr(i, nl - i);
        i = nl;
    }
    return out;
}

// Code put on lines of its own at the start of a line: a blank line before
// it and after it, where there is code there.
std::string set_apart(std::string_view text, u64 at, const std::string& code) {
    std::string out;
    const std::string_view before = text.substr(0, at), after = text.substr(at);
    if (!before.empty() && !before.ends_with('\n')) out += '\n';
    if (!before.empty() && !before.ends_with("\n\n")) {
        const size_t e = before.find_last_not_of(" \t\r\n");
        if (e != std::string_view::npos) out += '\n';
    }
    out += code;
    if (!after.empty() && !after.starts_with('\n')) out += '\n';
    return out;
}

}  // namespace

SigEdits sig_create(const std::vector<SigSource>& files, const std::vector<SigPair>& pairs, SigRef from_at, size_t into, std::string* why) {
    SigEdits out;
    Carrier c(files, out);
    const Side from{from_at.file, files[from_at.file], files[from_at.file].file.sigs[from_at.sig]};
    const Signature& s = from.sig;
    const SigSource& to = files[into];
    const std::string_view text = to.text;
    const bool define = !s.defined;
    if (!s.plain) return *why = "a parameter is written with a macro: write it by hand", out;
    // Its neighbours on its own side, each with where its other side is in `into`.
    std::vector<size_t> near;
    size_t mine = 0;
    for (size_t i = 0; i < from.src.file.sigs.size(); ++i) {
        const Signature& n = from.src.file.sigs[i];
        if (n.scope != s.scope || n.defined != s.defined) continue;
        if (i == from_at.sig) mine = near.size();
        near.push_back(i);
    }
    auto other = [&](size_t n) -> const Signature* {
        for (const SigPair& p : pairs) {
            const SigRef &here = define ? p.decl : p.def, &there = define ? p.def : p.decl;
            if (here == SigRef{from_at.file, near[n]} && there.file == into && !files[into].file.sigs[there.sig].in_class == define) return &files[into].file.sigs[there.sig];
        }
        return nullptr;
    };
    const Signature *above = nullptr, *below = nullptr;
    for (size_t n = mine; n-- > 0 && !above;) above = other(n);
    for (size_t n = mine + 1; n < near.size() && !below; ++n) below = other(n);
    const Signature* beside = above ? above : below;

    // Where it is written, by what is open there: its neighbour's scope, else
    // the namespace or class it belongs in, else the file's end.
    const std::vector<std::string> scope = split_scope(s.scope);
    const bool member = std::ranges::any_of(files, [&](const SigSource& f) { return std::ranges::any_of(f.file.scopes, [&](const SigScope& x) { return x.is_class && x.name == s.scope; }); });
    if (!define && !member && s.scope != s.around && std::ranges::none_of(files, [&](const SigSource& f) { return std::ranges::any_of(f.file.scopes, [&](const SigScope& x) { return x.name == s.scope; }); }))
        return *why = s.scope + " is not declared in the files it includes", out;
    std::vector<std::string> space = scope;
    while (!space.empty() && std::ranges::any_of(files, [&](const SigSource& f) { return std::ranges::any_of(f.file.scopes, [&](const SigScope& x) { return x.is_class && x.name == join(space); }); })) space.pop_back();
    const SigScope* open = nullptr;
    if (!define && member) {
        for (const SigScope& x : to.file.scopes)
            if (x.is_class && x.name == s.scope) open = &x;
        if (!open) return *why = "no class " + s.scope + " there", out;
    } else if (!beside) {
        for (const SigScope& x : to.file.scopes)
            if (!x.is_class && !x.nameless && starts(space, split_scope(x.name)) && !x.name.empty() && (!open || x.name.size() >= open->name.size())) open = &x;
    }
    Place b;
    b.file = &to;
    b.sees = split_scope(beside ? beside->around : open ? open->name : std::string());
    // (Its namespace is not open there: opened for a free function, or where the file has none open at all.)
    std::vector<std::string> opened;
    const bool used = std::ranges::find(to.file.used_spaces, join(space)) != to.file.used_spaces.end();
    if (!beside && !(open && open->is_class) && b.sees.size() < space.size() && !(used && member)) {
        opened.assign(space.begin() + static_cast<std::ptrdiff_t>(b.sees.size()), space.end());
        b.sees = space;
    }

    // The text.
    std::string qualifier;
    Names names;
    std::string heads;
    if (define) {
        const Signature* like = beside && beside->scope == s.scope && beside->scope != beside->around ? beside : nullptr;
        const std::vector<std::string> base = used && member && !beside && opened.empty() ? space : b.sees;
        qualifier = join(scope, base.size() <= scope.size() ? base.size() : 0);
        if (!s.outer_names.empty()) {  // (a class template's: its header again, and Widget<T>)
            const SigScope* x = nullptr;
            for (const SigScope& y : from.src.file.scopes)
                if (y.is_class && y.name == s.scope) x = &y;
            if (like && !like->outer.empty()) {
                for (const SigTemplate& t : like->outer) heads += std::string(of(text, t.all)) + "\n";
                qualifier = before_of(to, *like).written;
                for (size_t i = 0; i < s.outer_names.size() && i < like->outer_names.size(); ++i)
                    if (s.outer_names[i] != like->outer_names[i]) names[s.outer_names[i]] = like->outer_names[i];
            } else if (x) {
                // (The header as the class has it: right before the class, without its defaults.)
                const u64 brace = x->inside.a;
                std::string params, args;
                const std::vector<SigToken> toks = sig_tokens(from.src.text, {0, brace});
                auto w = [&](size_t i) { return i < toks.size() ? of(from.src.text, {toks[i].a, toks[i].b}) : std::string_view(); };
                size_t t = toks.size();
                while (t-- > 0)
                    if (w(t) == "template" && w(t + 1) == "<") break;
                if (t == ~size_t{0} || std::ranges::count(scope, std::string()) > 0) return *why = "its class's template could not be read", out;
                int depth = 0;
                u64 keep = 0;
                bool value = false;
                for (size_t i = t + 1; i < toks.size(); ++i) {
                    const std::string_view m = w(i);
                    if (m == "<" || m == "(") ++depth;
                    if (m == ">" || m == ")") --depth;
                    if ((depth == 1 && (m == "," || m == "=")) || depth == 0) {
                        if (!value) params += from.src.text.substr(keep, toks[i].a - keep);
                        while (params.ends_with(' ')) params.pop_back();
                        value = m == "=";
                        if (m == ",") params += ", ";
                        keep = i + 1 < toks.size() ? toks[i + 1].a : toks[i].b;
                        if (depth == 0) break;
                    } else if (i == t + 1) {
                        keep = i + 1 < toks.size() ? toks[i + 1].a : toks[i].b;
                    }
                }
                for (const std::string& n : s.outer_names) args += (args.empty() ? "" : ", ") + n;
                heads = "template <" + params + ">\n";
                qualifier += "<" + args + ">";
            }
        }
    }
    Place before = b, after = b;
    after.sees = scope;
    if (define && member) before.written = qualifier, before.owner = scope, before.of_template = !s.outer_names.empty();
    if (used && define && !beside && opened.empty()) before.sees = space;
    const Place a_in = inside_of(from.src, s), a_before = before_of(from.src, s);
    if (!define && member) before.sees = scope;
    std::string code = heads;
    if (s.templated) {
        code += "template <";
        for (size_t i = 0; i < s.own_template.params.size(); ++i) {
            const SigParam& p = s.own_template.params[i];
            code += (i ? ", " : "") + c.carried(from.src, define ? p.decl : p.all, names, a_before, before, false);
        }
        code += ">";
        if (!s.own_template.needs.empty()) code += " " + c.carried(from.src, s.own_template.needs, names, a_before, before, false);
        code += "\n";
    }
    if (s.constant != Signature::kConstexprNone) code += s.constant == Signature::kConstexpr ? "constexpr " : "consteval ";
    if (!s.returns.empty()) {
        code += c.carried(from.src, s.returns, names, a_before, before, !define);
        if (!code.ends_with('*') && !code.ends_with('&')) code += ' ';
        else if (const u64 gap = s.named.a - s.returns.b; gap > 0) code += ' ';
    }
    std::string called(of(from.src.text, {s.named.a, s.named.b}));
    if (s.defined && s.scope != s.around) called = called.substr(before_of(from.src, s).written.size() + 2);
    code += (qualifier.empty() ? "" : qualifier + "::") + called + "(";
    for (size_t i = 0; i < s.params.size(); ++i) {
        const SigParam& p = s.params[i];
        code += (i ? ", " : "") + c.carried(from.src, define ? p.decl : p.all, names, a_in, after, false);
    }
    if (s.params.empty() && !of(from.src.text, s.inside).empty()) code += of(from.src.text, s.inside);  // (void)
    code += ")";
    if (!s.quals_text.empty()) code += " " + s.quals_text;
    if (!s.noexcept_at.empty()) code += " " + c.carried(from.src, s.noexcept_at, names, a_in, after, false);
    if (!s.trailing.empty()) code += " -> " + c.carried(from.src, s.trailing, names, a_in, after, false);
    if (!s.needs.empty()) code += " " + c.carried(from.src, s.needs, names, a_in, after, false);
    if (define) {
        // (The brace where the file puts them.)
        const Signature* styled = beside && beside->brace ? beside : nullptr;
        for (const SigFile* f : {&to.file, &from.src.file})
            for (const Signature& x : f->sigs)
                if (!styled && x.brace && f == &to.file) styled = &x;
        const bool own_line = styled && text.substr(styled->tail, styled->brace - styled->tail).contains('\n');
        code += own_line ? "\n{\n}\n" : " {\n}\n";
    } else {
        code += ";\n";
    }

    // Its place.
    u64 at = 0;
    std::string indent;
    bool apart = define;
    if (beside) {
        const u64 first = line_from(text, beside->all.a);
        indent = line_indent(text, beside->all.a);
        at = above ? next_line(text, above->all.b) : with_comment(text, first);
    } else if (open) {
        at = line_from(text, open->inside.b);
        if (at <= open->inside.a) {  // (its braces on one line)
            at = open->inside.b;
            code = "\n" + code;
        }
        if (open->is_class) {
            indent = "    ";
            for (const Signature& x : to.file.sigs)
                if (x.in_class && x.scope == open->name) indent = line_indent(text, x.all.a);
        }
        // (The last line before the "}" that is not blank.)
        while (at > open->inside.a && at >= 2 && text[at - 1] == '\n' && text[at - 2] == '\n') --at;
    } else {
        at = to.file.end;
        if (at < text.size()) at = line_from(text, at);
        while (at > 1 && at < text.size() && text[at - 1] == '\n' && text[at - 2] == '\n') --at;
    }
    if (!opened.empty()) {
        code = "namespace " + join(opened) + " {\n\n" + code + "\n}  // namespace " + join(opened) + "\n";
        apart = true;
    }
    code = shifted(code, indent);
    if (apart) code = set_apart(text, at, code);
    else if (at > 0 && text[at - 1] != '\n' && !code.starts_with('\n')) code = "\n" + code;
    c.edit(into, at, at, code);
    if (!define)
        for (const std::vector<SigParam>* ps : {&s.own_template.params, &s.params})
            for (const SigParam& p : *ps)
                if (!p.value.empty()) c.edit(from.file, p.decl.b, p.all.b, "");
    c.finish();
    return out;
}

}  // namespace blit

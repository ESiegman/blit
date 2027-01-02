#include "archrules.hpp"

#include <algorithm>
#include <map>
#include <tuple>
#include <unordered_map>

#include "finder.hpp"
#include "strutil.hpp"
#include "tomllines.hpp"

namespace blit {

namespace {

std::string quoted(const std::string& s) {
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    return out + "\"";
}

std::string listed(const std::vector<std::string>& v, const char* between = ", ") {
    std::string out;
    for (const std::string& s : v) out += (out.empty() ? "" : between) + s;
    return out;
}

bool any_glob(const std::vector<std::string>& globs, const std::string& path) {
    return std::ranges::any_of(globs, [&](const std::string& g) { return Finder::glob(g, path); });
}

std::string leaf(const std::string& path) { return std::string(path_base(path)); }

}  // namespace

bool ArchRules::excluded(const std::string& path) const {
    return std::ranges::any_of(exclude, [&](const std::string& g) { return Finder::glob(g, path) || (g.ends_with("**") && Finder::glob(g, path + "/")); });
}

bool arch_rules_read(std::string_view text, ArchRules* out, std::vector<ArchMistake>* wrong) {
    *out = {};
    TomlValue t;
    std::string why;
    u32 line = 0;
    const bool whole = toml_read(text, &t, &why, &line);
    const TomlValue *layers = t.find("layer"), *forbid = t.find("forbid");
    if (!layers && !forbid && whole) return false;
    auto say = [&](u32 at, std::string what) { wrong->push_back({at, std::move(what)}); };
    if (!whole) say(line, why);
    auto list = [&](const TomlValue& v, const char* key) {
        std::vector<std::string> s = v.strings();
        if (s.size() != (v.kind == TomlValue::kArray ? v.items.size() : 1)) say(v.line, std::string(key) + " is a list of strings");
        return s;
    };
    auto tables = [&](const TomlValue* v, const char* name, const auto& each) {
        if (!v) return;
        if (v->kind == TomlValue::kTable) return say(v->line, "[" + std::string(name) + "] is written [[" + name + "]], one for each");
        if (v->kind != TomlValue::kArray) return say(v->line, "[[" + std::string(name) + "]] is a table");
        for (const TomlValue& one : v->items)
            if (one.kind == TomlValue::kTable) each(one);
    };
    for (size_t i = 0; i < t.keys.size(); ++i) {
        const TomlValue& v = t.items[i];
        const std::string& k = t.keys[i];
        if (k == "layer" || k == "forbid" || k == "allow") continue;
        if (k == "exclude") out->exclude = list(v, "exclude");
        else if (k == "severity") {
            if (v.text != "error" && v.text != "warning") say(v.line, "severity is \"error\" or \"warning\"");
            out->severity = v.text == "warning" ? 2 : 1;
        } else if (k == "no_cycles") {
            for (const std::string& s : list(v, "no_cycles")) {
                if (s == "layers") out->layer_cycles = true;
                else if (s == "files") out->file_cycles = true;
                else say(v.line, "no_cycles is \"layers\", \"files\" or both");
            }
        } else say(v.line, "No such setting: " + k + " (exclude, severity, no_cycles, [[layer]], [[forbid]], [[allow]])");
    }
    tables(layers, "layer", [&](const TomlValue& one) {
        ArchLayer l;
        l.line = one.line;
        for (size_t i = 0; i < one.keys.size(); ++i) {
            const TomlValue& v = one.items[i];
            const std::string& k = one.keys[i];
            if (k == "name") {
                l.name = v.kind == TomlValue::kString ? v.text : "";
            } else if (k == "files") l.files = list(v, "files");
            else if (k == "uses") l.uses = list(v, "uses"), l.uses_said = true;
            else if (k == "public") l.shows = list(v, "public");
            else say(v.line, "No such key of a layer: " + k + " (name, files, uses, public)");
        }
        if (l.name.empty()) return say(one.line, "A layer needs a name");
        if (l.files.empty()) say(one.line, l.name + " has no files (files = [\"src/" + l.name + "/**\"])");
        if (std::ranges::any_of(out->layers, [&](const ArchLayer& o) { return o.name == l.name; })) return say(one.line, "There is a layer " + l.name + " already");
        out->layers.push_back(std::move(l));
    });
    auto known = [&](const std::string& name) { return std::ranges::any_of(out->layers, [&](const ArchLayer& o) { return o.name == name; }); };
    tables(layers, "layer", [&](const TomlValue& one) {
        if (const TomlValue* uses = one.find("uses"))
            for (const std::string& u : uses->strings())
                if (u != "*" && !known(u)) say(uses->line, "uses names no layer: " + u);
    });
    auto pairs = [&](const char* name, std::vector<ArchExcept>* to) {
        tables(t.find(name), name, [&](const TomlValue& one) {
            ArchExcept p;
            p.line = one.line;
            for (size_t i = 0; i < one.keys.size(); ++i) {
                const TomlValue& v = one.items[i];
                const std::string& k = one.keys[i];
                if (k == "from") p.from = list(v, "from");
                else if (k == "to") p.to = list(v, "to");
                else if (k == "except") p.except = list(v, "except");
                else if (k == "why") p.why = v.text;
                else say(v.line, "No such key of " + std::string(name) + ": " + k + " (from, to, except, why)");
            }
            if (p.from.empty() || p.to.empty()) return say(one.line, "[[" + std::string(name) + "]] needs a from and a to");
            for (const std::vector<std::string>* side : {&p.from, &p.to, &p.except})
                for (const std::string& s : *side)
                    if (s.find_first_of("*?/.") == std::string::npos && !known(s)) say(one.line, "No layer is named " + s + " (a file is written with its folder or ending)");
            to->push_back(std::move(p));
        });
    };
    pairs("forbid", &out->forbid);
    pairs("allow", &out->allow);
    std::ranges::stable_sort(*wrong, {}, &ArchMistake::line);
    return true;
}

const ArchLayer* arch_layer_of(const ArchRules& r, const std::string& path) {
    for (const ArchLayer& l : r.layers)
        if (any_glob(l.files, path)) return &l;
    return nullptr;
}

size_t ArchVerdict::fresh() const {
    return static_cast<size_t>(std::ranges::count_if(breaks, [](const ArchBreak& b) { return !b.known; }));
}

namespace {

u32 cut_cost(const ArchCut& c, const std::set<std::pair<std::string, std::string>>& broken) {
    u32 cost = 0;
    for (const ArchDep& d : c.deps) cost += broken.contains({d.from, d.to}) ? 1 : 3;
    return cost;
}

std::set<std::pair<std::string, std::string>> broken_of(const ArchVerdict* v) {
    std::set<std::pair<std::string, std::string>> out;
    if (v)
        for (const ArchBreak& b : v->breaks)
            if (b.kind <= ArchBreak::kForbidden) out.insert({b.dep.from, b.dep.to});
    return out;
}

}  // namespace

std::vector<ArchCycle> arch_layer_cycles(const ArchVerdict& v) {
    return arch_cycles(v.edges, [broken = broken_of(&v)](const ArchCut& c) { return cut_cost(c, broken); });
}

std::vector<ArchCycle> arch_file_cycles(const std::vector<ArchDep>& deps, const ArchVerdict* v) {
    ArchEdges edges;
    for (const ArchDep& d : deps) edges[{d.from, d.to}].push_back(d);
    return arch_cycles(edges, [broken = broken_of(v)](const ArchCut& c) { return cut_cost(c, broken); });
}

std::string ArchModules::of(const std::string& path) const {
    if (!layers()) return arch_module(path, depth);
    const ArchLayer* l = arch_layer_of(rules, path);
    return l ? l->name : std::string();
}

int ArchModules::cycle_of(const std::string& module) const {
    for (size_t k = 0; k < cycles.size(); ++k)
        if (std::ranges::binary_search(cycles[k].members, module)) return static_cast<int>(k);
    return -1;
}

ArchModules arch_modules(const ArchRules& rules, const std::vector<std::string>& files, const std::vector<ArchDep>& deps, const std::set<std::string>& baseline) {
    ArchModules m;
    m.rules = rules, m.depth = arch_depth(files);
    for (const ArchDep& d : deps)
        if (!rules.excluded(d.from) && !rules.excluded(d.to)) m.deps.push_back(d);
    m.verdict = arch_check(rules, files, m.deps, baseline);
    std::set<std::tuple<std::string, std::string, u32>> let;
    for (const ArchDep& d : m.verdict.excepted) let.insert({d.from, d.to, d.line});
    for (const ArchDep& d : m.deps)
        if (!let.contains({d.from, d.to, d.line})) m.held.push_back(d);
    if (!m.layers())
        for (const ArchDep& d : m.held)
            if (const std::string a = m.of(d.from), b = m.of(d.to); a != b) m.verdict.edges[{a, b}].push_back(d);
    m.cycles = arch_layer_cycles(m.verdict);
    return m;
}

ArchDsm arch_dsm(const ArchModules& from) {
    ArchDsm m;
    std::map<std::string, std::string> in;
    auto of = [&](const std::string& path) -> const std::string& {
        const auto it = in.find(path);
        return it != in.end() ? it->second : in.emplace(path, from.of(path)).first->second;
    };
    std::set<std::string> names;
    ArchEdges by;
    for (const ArchDep& d : from.deps) {
        const std::string &a = of(d.from), &b = of(d.to);
        if (a.empty() || b.empty()) continue;  // (in no layer)
        names.insert(a), names.insert(b);
        if (a != b) by[{a, b}].push_back(d);
    }
    const std::vector<std::string> all(names.begin(), names.end());
    const size_t n = all.size();
    std::map<std::string, size_t> ix;
    for (size_t i = 0; i < n; ++i) ix[all[i]] = i;
    std::vector<std::vector<size_t>> out(n);
    for (const auto& [ab, ds] : from.verdict.edges) out[ix.at(ab.first)].push_back(ix.at(ab.second));
    const std::vector<int> comp = arch_components(out, nullptr);
    // (A component is numbered after those it depends on, so a cell above the diagonal is a cycle's, or one an [[allow]] lets be.)
    std::vector<size_t> order(n), pos(n);
    for (size_t i = 0; i < n; ++i) order[i] = i;
    std::ranges::stable_sort(order, [&](size_t a, size_t b) { return comp[a] != comp[b] ? comp[a] < comp[b] : all[a] < all[b]; });
    for (size_t k = 0; k < n; ++k) pos[order[k]] = k, m.names.push_back(all[order[k]]), m.cycle.push_back(from.cycle_of(all[order[k]]));
    m.cells.assign(n, std::vector<u32>(n, 0)), m.why.resize(n * n), m.excepted.assign(n * n, false);
    for (const auto& [ab, ds] : by) {
        const size_t r = pos[ix[ab.first]], c = pos[ix[ab.second]];
        m.cells[r][c] = static_cast<u32>(ds.size());
        m.why[r * n + c] = ds;
        m.excepted[r * n + c] = !from.verdict.edges.contains(ab);
    }
    return m;
}

ArchSketch arch_rules_sketch(const ArchRules& r) {
    ArchSketch s;
    for (size_t i = 0; i < r.layers.size(); ++i) {
        const ArchLayer& l = r.layers[i];
        s.boxes.push_back(l.name);
        s.ids[l.name] = "layer" + std::to_string(i + 1);
        const bool any = std::ranges::find(l.uses, std::string("*")) != l.uses.end();
        if (any || !l.uses_said) s.loose.insert(l.name);
        for (size_t j = 0; j < r.layers.size(); ++j) {
            const std::string& to = r.layers[j].name;
            if (j != i && (any || (l.uses_said ? std::ranges::find(l.uses, to) != l.uses.end() : j > i))) s.edges.insert({l.name, to});
        }
    }
    return s;
}

ArchReflexion arch_rules_reflexion(const ArchModules& m, const ArchSketch& s) {
    ArchReflexion r;
    for (const ArchBreak& b : m.verdict.breaks)
        if (b.kind <= ArchBreak::kForbidden && !b.from.empty() && !b.to.empty() && b.from != b.to) r.divergent[{b.from, b.to}].push_back(b.dep);
    for (const auto& [e, ds] : m.verdict.edges) {
        const auto red = r.divergent.find(e);
        if (s.edges.contains(e) && (red == r.divergent.end() || red->second.size() < ds.size())) r.convergent.insert(e);
    }
    for (const ArchDep& d : m.verdict.excepted)
        if (const std::string a = m.of(d.from), b = m.of(d.to); !a.empty() && !b.empty() && a != b) r.excepted[{a, b}].push_back(d);
    for (const auto& e : s.edges)
        if (!s.loose.contains(e.first) && !m.verdict.edges.contains(e) && !r.excepted.contains(e)) r.absent.insert(e);
    r.unmapped = m.verdict.unlisted;
    return r;
}

ArchVerdict arch_check(const ArchRules& r, const std::vector<std::string>& files, const std::vector<ArchDep>& deps, const std::set<std::string>& baseline) {
    ArchVerdict v;
    std::map<std::string, const ArchLayer*, std::less<>> in;
    auto layer = [&](const std::string& path) {
        const auto it = in.find(path);
        return it != in.end() ? it->second : in.emplace(path, arch_layer_of(r, path)).first->second;
    };
    for (const std::string& f : files)
        if (!r.excluded(f) && !layer(f)) v.unlisted.push_back(f);
    // Each side of a [[forbid]] or an [[allow]] matched against each file once.
    std::unordered_map<std::string, u32> number;
    std::map<const std::vector<std::string>*, std::vector<signed char>> sides;
    auto side = [&](const std::vector<std::string>& what, const std::string& path) {
        if (what.empty()) return false;
        const u32 n = number.try_emplace(path, static_cast<u32>(number.size())).first->second;
        std::vector<signed char>& known = sides[&what];
        if (known.size() <= n) known.resize(n + 256, -1);
        if (known[n] < 0) {
            const ArchLayer* l = layer(path);
            known[n] = std::ranges::any_of(what, [&](const std::string& w) { return (l && l->name == w) || Finder::glob(w, path); });
        }
        return known[n] == 1;
    };
    auto matches = [&](const ArchExcept& p, const ArchDep& d) { return side(p.from, d.from) && side(p.to, d.to) && !side(p.except, d.from); };
    std::set<const ArchExcept*> needed;
    std::vector<ArchDep> own;  // (those the files' cycles are of)
    std::map<std::pair<const ArchLayer*, const ArchLayer*>, bool> may;
    for (const ArchDep& d : deps) {
        if (r.excluded(d.from) || r.excluded(d.to)) continue;
        const ArchLayer *a = layer(d.from), *b = layer(d.to);
        bool allowed = false;  // (a break that is meant closes no cycle either)
        std::vector<const ArchExcept*> by;
        for (const ArchExcept& p : r.allow)
            if (matches(p, d)) allowed = true, by.push_back(&p);
        if (allowed) {
            v.excepted.push_back(d);
        } else {
            if (a && b && a != b) v.edges[{a->name, b->name}].push_back(d);
            if (r.file_cycles) own.push_back(d);
        }
        ArchBreak k;
        k.dep = d, k.from = a ? a->name : "", k.to = b ? b->name : "";
        const char* kind = nullptr;
        for (const ArchExcept& f : r.forbid)
            if (matches(f, d)) {
                kind = "forbidden", k.kind = ArchBreak::kForbidden, k.rule = f.line;
                k.message = listed(f.from) + " may not use " + listed(f.to) + (f.why.empty() ? "" : ": " + f.why);
                break;
            }
        if (!kind && a && b && a != b) {
            const auto [it, first] = may.try_emplace({a, b}, false);
            if (first) it->second = a->uses_said ? std::ranges::any_of(a->uses, [&](const std::string& u) { return u == "*" || u == b->name; }) : a < b;  // (in the order of the file)
            if (!it->second) {
                kind = "layer", k.kind = ArchBreak::kLayer, k.rule = a->line;
                k.message = a->name + " may not use " + b->name + (!a->uses_said ? ", which is above it" : a->uses.empty() ? ": it uses no other layer" : ": it uses only " + listed(a->uses));
            } else if (!b->shows.empty() && !any_glob(b->shows, d.to)) {
                kind = "private", k.kind = ArchBreak::kPrivate, k.rule = b->line;
                k.message = leaf(d.to) + " is " + b->name + "'s own: the others may use only " + listed(b->shows);
            }
        }
        if (kind || r.layer_cycles || r.file_cycles) needed.insert(by.begin(), by.end());
        if (!kind || allowed) continue;
        k.key = std::string(kind) + " " + d.from + " -> " + d.to;
        k.known = baseline.contains(k.key);
        v.breaks.push_back(std::move(k));
    }
    for (const ArchExcept& p : r.allow)
        if (!needed.contains(&p)) v.idle.push_back(p.line);
    // The cycles: known if the baseline has one with all its members.
    std::set<std::string> now;
    std::set<std::pair<std::string, u32>> said;  // (the lines a rule is broken on already)
    for (const ArchBreak& b : v.breaks) {
        said.insert({b.dep.from, b.dep.line});
        if (b.known) now.insert(b.key);
    }
    auto cycles = [&](const std::vector<ArchCycle>& cs, ArchBreak::Kind kind, const std::string& word) {
        std::vector<std::pair<std::string, std::set<std::string>>> had;
        for (const std::string& l : baseline)
            if (l.starts_with(word)) {
                std::set<std::string> m;
                for (size_t at = word.size(); at <= l.size();) {
                    const size_t e = std::min(l.find(" | ", at), l.size());
                    m.insert(l.substr(at, e - at));
                    at = e + 3;
                }
                had.push_back({l, std::move(m)});
            }
        for (const ArchCycle& c : cs) {
            const auto old = std::ranges::find_if(had, [&](const auto& m) { return std::ranges::all_of(c.members, [&](const std::string& x) { return m.second.contains(x); }); });
            if (old != had.end()) now.insert(old->first);
            for (const ArchCut& cut : c.cuts)
                for (const ArchDep& d : cut.deps) {
                    if (!said.insert({d.from, d.line}).second) continue;
                    ArchBreak k;
                    k.kind = kind, k.dep = d, k.known = old != had.end();
                    const ArchLayer *a = layer(d.from), *b = layer(d.to);
                    k.from = a ? a->name : "", k.to = b ? b->name : "";
                    k.message = c.members.size() <= 4 && &cut == &c.cuts.front() ? "Closes a cycle, " + arch_ring_text(c) + ": this is what to cut"
                                                                               : "Closes a cycle of " + std::to_string(c.members.size()) + (kind == ArchBreak::kFileCycle ? " files" : " layers") + ": this is what to cut";
                    k.key = word + listed(c.members, " | ");
                    v.breaks.push_back(std::move(k));
                }
        }
    };
    if (r.layer_cycles) cycles(arch_layer_cycles(v), ArchBreak::kLayerCycle, "cycle of layers: ");
    if (r.file_cycles) cycles(arch_file_cycles(own, &v), ArchBreak::kFileCycle, "cycle of files: ");
    std::ranges::stable_sort(v.breaks, [](const ArchBreak& a, const ArchBreak& b) { return std::tie(a.dep.from, a.dep.line) < std::tie(b.dep.from, b.dep.line); });
    for (const std::string& l : baseline)
        if (!now.contains(l)) v.mended.push_back(l);
    return v;
}

std::string arch_baseline_text(const ArchVerdict& v) {
    std::set<std::string> keys;
    for (const ArchBreak& b : v.breaks) keys.insert(b.key);
    std::string out = "# What broke the rules of layers.toml when this was saved (blit's \"Save the architecture's\n"
                      "# baseline\"). Only what is not here is said. A line that is mended can be taken out.\n";
    for (const std::string& k : keys) out += k + "\n";
    return out;
}

std::set<std::string> arch_baseline(std::string_view text) {
    std::set<std::string> out;
    for (size_t at = 0; at < text.size();) {
        const size_t e = std::min(text.find('\n', at), text.size());
        const std::string l(str_trim(text.substr(at, e - at), kIsSpace));
        if (!l.empty() && l[0] != '#') out.insert(l);
        at = e + 1;
    }
    return out;
}

int arch_depth(const std::vector<std::string>& files) {
    int depth = 1;
    for (; depth < 4; ++depth) {
        std::set<std::string> mods;
        for (const std::string& f : files) mods.insert(arch_module(f, depth));
        if (mods.size() >= 3) break;
    }
    return depth;
}

std::string arch_rules_start(const std::vector<std::string>& files, const std::vector<ArchDep>& deps) {
    const int depth = arch_depth(files);
    ArchEdges edges;
    std::set<std::string> mods;
    for (const std::string& f : files) mods.insert(arch_module(f, depth));
    for (const ArchDep& d : deps) edges[{arch_module(d.from, depth), arch_module(d.to, depth)}].push_back(d);
    std::set<std::pair<std::string, std::string>> cut;
    for (const ArchCycle& c : arch_cycles(edges))
        for (const ArchCut& x : c.cuts) cut.insert({x.from, x.to});
    // (highest first: each after those that use it)
    std::map<std::string, size_t> users;
    for (const std::string& m : mods) users[m] = 0;
    for (const auto& [e, ds] : edges)
        if (e.first != e.second && !cut.contains(e)) ++users[e.second];
    std::vector<std::string> order;
    while (!users.empty()) {
        auto it = std::ranges::find_if(users, [](const auto& u) { return u.second == 0; });
        if (it == users.end()) it = users.begin();
        const std::string m = it->first;
        users.erase(it);
        order.push_back(m);
        for (const auto& [e, ds] : edges)
            if (e.first == m && e.second != m && !cut.contains(e) && users.contains(e.second)) --users[e.second];
    }
    // (a folder's files at a depth that has folders of its own are those right in it)
    auto globs = [&](const std::string& m) -> std::string {
        if (m == ".") return "[\"*\"]";
        const bool deeper = std::ranges::any_of(mods, [&](const std::string& o) { return o.starts_with(m + "/"); });
        return "[" + quoted(m + (deeper ? "/*" : "/**")) + "]";
    };
    std::string out = "# The project's layers, highest first, checked as you type. A layer may use only\n"
                      "# those its `uses` names (with no `uses`: every layer after it). Its files are\n"
                      "# globs: ** is any folders, * any name; the first layer that matches a file has it.\n"
                      "no_cycles = \"layers\"\n";
    for (const std::string& m : order) {
        std::string uses;
        for (const std::string& o : order)
            if (o != m && edges.contains({m, o}) && !cut.contains({m, o})) uses += (uses.empty() ? "" : ", ") + quoted(o);
        out += "\n[[layer]]\nname = " + quoted(m == "." ? "top" : m) + "\nfiles = " + globs(m) + "\nuses = [" + uses + "]\n";
    }
    std::string::size_type at = 0;
    while ((at = out.find("\".\"", at)) != std::string::npos) out.replace(at, 3, "\"top\"");
    out += "\n# Also:\n"
           "#   public = [\"src/hal/hal.h\"]   in a layer: the only files of it the others may use\n"
           "#   exclude = [\"third_party/**\"] at the top: files not looked at\n"
           "#   severity = \"warning\"         at the top: \"error\" if not said\n"
           "#   [[forbid]]                   from, to (layers or globs), except, why\n"
           "#   [[allow]]                    from, to, why: a break that is meant\n";
    return out;
}

}  // namespace blit

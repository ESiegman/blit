// Alloy 6 (spec.hpp): its commands, run by its own command line, and their
// instances, read from the XML it writes them in: atoms in signatures,
// related by fields, state by state where something in the model varies.
#include <algorithm>
#include <cctype>
#include <memory>
#include <set>

#include "shell.hpp"
#include "spec.hpp"
#include "specrun.hpp"
#include "strutil.hpp"
#include "xmltree.hpp"

namespace blit {

namespace {

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '\'' || c == '"'; }

std::string look(const SpecAsk& ask) { return spec_script(ask, spec_part("said", ask.read + " commands " + sh_word(ask.file) + " 2>&1")); }

std::string check(const SpecAsk& ask) {
    return spec_script(ask, spec_part("said", ask.run + " exec -f -t xml -o \"$d\"/out " + sh_word(ask.file) + " 2>&1") + "for f in \"$d\"/out/*.xml; do [ -f \"$f\" ] || continue\n" +
                                spec_part("instance", "cat \"$f\"", "\"${f##*/}\"") + "done\n");
}

u32 number_at(std::string_view s, std::string_view what) {
    const size_t at = s.find(what);
    if (at == std::string_view::npos) return 0;
    u32 n = 0;
    for (size_t i = at + what.size(); i < s.size() && std::isdigit(static_cast<unsigned char>(s[i])); ++i) n = n * 10 + static_cast<u32>(s[i] - '0');
    return n;
}

// "Syntax error in /p/f.als at line 19 column 10:" and what it says after;
// "  0. line 20, column 18 (20,18), filename=/p/f.als & is irrelevant ...".
std::vector<BuildProblem> faults(const SpecAsk& ask, std::string_view out) {
    std::vector<BuildProblem> found;
    const std::vector<std::string_view> lines = str_split(out, '\n');
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string_view l = lines[i];
        BuildProblem p;
        const size_t error = l.find(" error in "), line = l.rfind(" at line "), named = l.find("filename=");
        if (error != std::string_view::npos && line != std::string_view::npos && line > error) {
            p.path = l.substr(error + 10, line - error - 10);
            p.line = number_at(l.substr(line), "at line "), p.col = number_at(l.substr(line), " column ");
            for (size_t k = i + 1; k < lines.size() && !lines[k].starts_with("\tat ") && lines[k].find(" error in ") == std::string_view::npos; ++k)
                if (const std::string_view t = str_trim(lines[k]); !t.empty()) p.message += (p.message.empty() ? "" : " ") + std::string(t);
        } else if (named != std::string_view::npos && str_trim(l).find(". line ") < 4) {
            // (What it is about comes right after the file's name: "f.als & is irrelevant".)
            const size_t e = l.find(".als ", named);
            if (e == std::string_view::npos) continue;
            p.severity = 2, p.path = l.substr(named + 9, e + 4 - named - 9);
            p.line = number_at(l, ". line "), p.col = number_at(l, "column "), p.message = str_trim(l.substr(e + 5));
            for (size_t k = i + 1; k < lines.size() && !str_trim(lines[k]).empty() && lines[k].find("filename=") == std::string_view::npos && !std::isspace(static_cast<unsigned char>(lines[k][0])); ++k)
                p.message += " " + std::string(str_trim(lines[k]));
        }
        if (p.path.empty() || !p.line) continue;
        if (!p.path.starts_with('/')) p.path = std::string(path_dir(ask.file)) + "/" + p.path;
        if (std::ranges::none_of(found, [&](const BuildProblem& f) { return f.line == p.line && f.col == p.col && f.message == p.message && f.path == p.path; })) found.push_back(std::move(p));
    }
    return found;
}

// ---- its instances

std::string attribute(const XmlNode& n, std::string_view name) { return n.attr(name); }

// The names of a model's own things: without the module they are of. One
// of a module it uses ("ordering/Ord") is not shown.
bool own_name(std::string* n) {
    if (n->starts_with("this/")) n->erase(0, 5);
    return n->find('/') == std::string::npos;
}

struct Instance {
    std::map<std::string, std::string> sig_of;  // an atom's signature, by its label
    std::map<std::string, size_t> atoms_of;     // how many a signature has, in any state
    std::set<std::string> values;               // the atoms of an enum: values, not things
    // "Clerk$1" is Clerk1, and Look where it is the only one there is.
    std::string shown(const std::string& atom) const {
        const size_t d = atom.rfind('$');
        if (d == std::string::npos) return atom;
        std::string base = atom.substr(0, d);
        own_name(&base);
        const auto n = atoms_of.find(atom.substr(0, d));
        return n != atoms_of.end() && n->second == 1 ? base : base + atom.substr(d + 1);
    }
};

std::vector<std::string> atoms(const XmlNode& in) {
    std::vector<std::string> out;
    for (const auto& k : in.kids)
        if (k->name == "atom") out.push_back(attribute(*k, "label"));
    return out;
}

bool trace_read(std::string_view xml, SpecTrace* out) {
    const std::unique_ptr<XmlNode> root = xml_parse(xml);
    if (!root) return false;
    const XmlNode* top = root.get();
    if (top->name != "alloy")
        for (const auto& k : root->kids)
            if (k->name == "alloy") top = k.get();
    std::vector<const XmlNode*> states;
    for (const auto& k : top->kids)
        if (k->name == "instance") states.push_back(k.get());
    if (states.empty()) return false;

    // Its atoms first, over every state: how each is called goes by them.
    Instance in;
    std::set<std::string> seen, enums;
    for (const XmlNode* s : states)
        for (const auto& k : s->kids)
            if (k->name == "sig" && attribute(*k, "enum") == "yes") enums.insert(attribute(*k, "ID"));
    for (const XmlNode* s : states)
        for (const auto& k : s->kids) {
            if (k->name != "sig" || attribute(*k, "builtin") == "yes") continue;
            const bool subset = k->attr("parentID").empty();
            for (const std::string& a : atoms(*k)) {
                if (enums.contains(attribute(*k, "parentID"))) in.values.insert(a);
                if (!subset) in.sig_of[a] = attribute(*k, "label");
                if (seen.insert(a).second) ++in.atoms_of[a.substr(0, a.rfind('$'))];
            }
        }

    // A field whose every atom has one value in every state is a value; any
    // other is a set.
    std::map<std::string, bool> single;
    const auto tuples = [](const XmlNode& f) {
        std::vector<std::vector<std::string>> t;
        for (const auto& k : f.kids)
            if (k->name == "tuple") t.push_back(atoms(*k));
        return t;
    };
    const auto members = [&](const XmlNode& s, const std::string& id) {
        std::vector<std::string> m;
        for (const auto& k : s.kids)
            if (k->name == "sig" && (attribute(*k, "ID") == id || attribute(*k, "parentID") == id))
                for (std::string& a : atoms(*k)) m.push_back(std::move(a));
        return m;
    };
    for (const XmlNode* s : states)
        for (const auto& k : s->kids) {
            if (k->name != "field") continue;
            std::map<std::string, size_t> n;
            for (const std::string& a : members(*s, attribute(*k, "parentID"))) n[a];
            for (const std::vector<std::string>& t : tuples(*k))
                if (!t.empty()) ++n[t[0]];
            bool& one = single.try_emplace(attribute(*k, "ID"), true).first->second;
            for (const auto& [a, c] : n) one = one && c == 1;
        }

    // (An enum's order is kept in fields of a signature of its library's.)
    std::set<std::string> hidden;
    bool varies = false;
    for (const XmlNode* s : states)
        for (const auto& k : s->kids) {
            varies = varies || attribute(*k, "var") == "yes";
            if (std::string n = attribute(*k, "label"); k->name == "sig" && !own_name(&n) && attribute(*k, "builtin") != "yes") hidden.insert(attribute(*k, "ID"));
        }

    *out = {};
    for (const XmlNode* s : states) {
        SpecState st;
        std::map<std::string, std::vector<std::string>> about, also;
        size_t variables = 0;  // (a check's own, which come first)
        for (const auto& k : s->kids) {
            std::string name = attribute(*k, "label");
            if (attribute(*k, "builtin") == "yes" || !own_name(&name) || (k->name == "field" && hidden.contains(attribute(*k, "parentID")))) continue;
            if (k->name == "sig") {
                const bool subset = k->attr("parentID").empty();
                const std::vector<std::string> has = atoms(*k);
                for (const std::string& a : has) {
                    if (subset) also[a].push_back(name);
                    else if (!in.values.contains(a)) st.atoms.push_back({a, {}, {}});
                }
                // (Which atoms there are is a part of the state where that varies, or
                // where it is all there is to say of them.)
                if (attribute(*k, "var") == "yes" || subset) {
                    SpecValue v{SpecValue::kSet, {}, {}};
                    for (const std::string& a : has) v.parts.push_back({"", {SpecValue::kPlain, in.shown(a), {}}});
                    st.vars.push_back({name, std::move(v)});
                }
            } else if (k->name == "skolem") {
                // What makes a check fail: "$TakenOnce_a" is its variable a.
                const size_t us = name.find('_');
                const std::string var = us == std::string::npos ? name.substr(name.find('$') + 1) : name.substr(us + 1);
                SpecValue v{SpecValue::kSet, {}, {}};
                for (const std::vector<std::string>& t : tuples(*k)) {
                    std::string row;
                    for (const std::string& a : t) row += (row.empty() ? "" : " \xE2\x86\x92 ") + in.shown(a);
                    v.parts.push_back({"", {SpecValue::kPlain, row, {}}});
                    if (t.size() == 1) also[t[0]].push_back(var);
                }
                st.vars.insert(st.vars.begin() + static_cast<std::ptrdiff_t>(variables++), {var, v.parts.size() == 1 ? v.parts[0].value : v});
            } else if (k->name == "field") {
                const bool one = single[attribute(*k, "ID")];
                SpecValue v{SpecValue::kMap, {}, {}};
                for (const std::string& a : members(*s, attribute(*k, "parentID")))
                    if (std::ranges::find(v.parts, in.shown(a), &SpecPart::name) == v.parts.end()) v.parts.push_back({in.shown(a), {SpecValue::kSet, {}, {}}});
                for (const std::vector<std::string>& t : tuples(*k)) {
                    if (t.empty()) continue;
                    std::string row, by;
                    for (size_t i = 1; i < t.size(); ++i) {
                        row += (row.empty() ? "" : " \xE2\x86\x92 ") + in.shown(t[i]);
                        if (i + 1 < t.size()) by += (by.empty() ? "" : ", ") + in.shown(t[i]);
                    }
                    auto owner = std::ranges::find(v.parts, in.shown(t[0]), &SpecPart::name);
                    if (owner == v.parts.end()) owner = v.parts.insert(v.parts.end(), {in.shown(t[0]), {SpecValue::kSet, {}, {}}});
                    owner->value.parts.push_back({"", {SpecValue::kPlain, row, {}}});
                    if (t.size() < 2) continue;
                    const std::string label = by.empty() ? name : name + "[" + by + "]";
                    if (in.values.contains(t.back()) || !in.sig_of.contains(t.back())) about[t[0]].push_back(label + " = " + in.shown(t.back()));
                    else st.links.push_back({in.shown(t[0]), in.shown(t.back()), label});
                }
                if (one)
                    for (SpecPart& p : v.parts) p.value = SpecValue(p.value.parts[0].value);
                st.vars.push_back({name, std::move(v)});
            }
        }
        // (An atom is listed by the signature it is of, and by those that one extends.)
        std::set<std::string> had;
        std::erase_if(st.atoms, [&](const SpecState::Atom& a) { return !had.insert(a.name).second; });
        for (SpecState::Atom& a : st.atoms) {
            for (const std::string& w : about[a.name]) a.about += (a.about.empty() ? "" : "\n") + w;
            for (const std::string& w : also[a.name]) a.also += (a.also.empty() ? "" : ", ") + w;
            a.name = in.shown(a.name);
        }
        out->states.push_back(std::move(st));
    }
    // A run of a model that varies goes on for ever: its last `looplength`
    // states again and again. (One that does not vary has one state.)
    const std::string loop = attribute(*states[0], "looplength");
    if (varies && !loop.empty()) {
        const int n = static_cast<int>(states.size()), len = std::clamp(std::atoi(loop.c_str()), 1, n);
        if (len == 1) out->stays = true;
        else out->back = n - len;
    }
    return true;
}

// ---- what the commands came to

struct Command {
    std::string text;
    u32 line = 0;
    bool check = false;
};
std::vector<Command> commands(std::string_view text) {
    std::vector<Command> out;
    u32 no = 0;
    bool comment = false;
    for (std::string_view line : str_split(text, '\n')) {
        ++no;
        if (comment) {
            const size_t e = line.find("*/");
            if (e == std::string_view::npos) continue;
            line = line.substr(e + 2), comment = false;
        }
        for (const std::string_view c : {"//", "--"}) line = line.substr(0, line.find(c));
        if (const size_t s = line.find("/*"); s != std::string_view::npos && line.find("*/", s) == std::string_view::npos) line = line.substr(0, s), comment = true;
        // A command starts its line ("name: check ..." too), or follows another thing's end on it.
        for (size_t i = 0; i < line.size();) {
            if (!word_char(line[i])) {
                ++i;
                continue;
            }
            size_t e = i;
            while (e < line.size() && word_char(line[e])) ++e;
            const std::string_view w = line.substr(i, e - i);
            if (w == "run" || w == "check") out.push_back({std::string(str_trim(line)), no, w == "check"});
            i = e;
        }
    }
    return out;
}

bool report(const SpecAsk& ask, std::string_view out, SpecReport* r, std::string* why) {
    const std::map<std::string, std::string> parts = spec_parts(out);
    const auto s = parts.find("said");
    const std::string said = s == parts.end() ? std::string() : spec_plain(s->second);
    r->output = said, r->checker = kSpecAlloy.name;
    const std::vector<Command> asked = commands(ask.text);
    // "01. run   run$2                    0    1/1     SAT expects=0"
    std::map<std::string, size_t> last;  // (two commands of one name write one file: the last one's)
    for (const std::string_view line : str_split(said, '\n')) {
        std::vector<std::string_view> w;
        for (const std::string_view x : str_split(line, ' '))
            if (!x.empty()) w.push_back(x);
        if (w.size() < 4 || w[0].size() < 2 || w[0].back() != '.' || !std::isdigit(static_cast<unsigned char>(w[0][0])) || (w[1] != "run" && w[1] != "check")) continue;
        const auto says = [&](std::string_view v) { return std::ranges::find(w, v) != w.end(); };
        const bool sat = says("SAT"), against = w[1] == "check";
        if (!sat && !says("UNSAT")) continue;
        SpecProperty p;
        const size_t k = std::strtoul(std::string(w[0]).c_str(), nullptr, 10);
        p.name = w[2], p.kind = against ? SpecProperty::kAssertion : SpecProperty::kExample;
        if (k < asked.size()) p.at.line = asked[k].line;
        if (p.name.find('$') != std::string::npos && k < asked.size()) p.name = asked[k].text;  // (a command with no name: what it asks)
        const bool unlike = line.find("expects=") != std::string_view::npos;
        if (against) p.verdict = sat ? SpecProperty::kBroken : SpecProperty::kHolds, p.said = sat ? "" : "within the sizes it was checked for";
        else p.verdict = sat ? SpecProperty::kShown : SpecProperty::kNone, p.wanted = !unlike;
        if (unlike) p.said = sat ? "the command expects none" : "the command expects one";
        else if (!against && !sat) p.said = "the facts rule it out, or it needs larger sizes";
        last[std::string(w[2])] = r->properties.size();
        r->properties.push_back(std::move(p));
    }
    for (const auto& [name, at] : last)
        if (const auto f = parts.find("instance " + name + "-solution-0.xml"); f != parts.end())
            if (SpecTrace t; trace_read(f->second, &t)) {
                r->properties[at].trace = static_cast<int>(r->traces.size());
                r->traces.push_back(std::move(t));
            }
    const std::vector<BuildProblem> wrong = faults(ask, said);
    if (!r->properties.empty()) {
        r->faults = wrong;  // (its warnings, which do not keep it from running)
        return true;
    }
    r->faults = wrong;
    if (std::ranges::none_of(wrong, [](const BuildProblem& p) { return p.severity == 1; }))
        *why = asked.empty() ? "it has no commands: a `check` or a `run` is one" : said.empty() ? "it said nothing" : std::string(str_trim(said).substr(0, 300));
    return false;
}

std::string doing(std::string_view line) {
    return line.size() > 4 && std::isdigit(static_cast<unsigned char>(line[0])) && line.substr(2, 2) == ". " ? "command " + std::string(str_trim(line.substr(4, line.find("  ", 10) == std::string_view::npos ? line.size() : line.find("  ", 10) - 4))) : std::string();
}

// ---- a recorded run held against it (specrun.hpp)

// The model with one more command at its end, which asks for a run that takes
// the recorded steps one after the other. What is done in each state is a
// value of a field of its own.
constexpr std::string_view kCopy = "blit_run.als";

// The sizes of a command, with as many steps as are wanted: "3 but exactly 2
// Clerk, 5 steps" is "3 but exactly 2 Clerk, 12 steps".
std::string scope_with(std::string_view scope, size_t steps) {
    if (const size_t e = scope.find(" expect "); e != std::string_view::npos) scope = scope.substr(0, e);
    scope = str_trim(scope);
    std::string all;
    if (const size_t b = scope.find(" but "); b != std::string_view::npos) all = str_trim(scope.substr(0, b)), scope = scope.substr(b + 5);
    else if (!scope.empty() && std::ranges::all_of(scope, [](unsigned char c) { return std::isdigit(c) != 0; })) all = scope, scope = {};
    std::string out;
    for (const std::string_view one : str_split(scope, ','))
        if (const std::string_view o = str_trim(one); !o.empty() && !o.ends_with(" steps")) out += std::string(o) + ", ";
    return (all.empty() ? "" : all + " but ") + out + std::to_string(steps) + " steps";
}

SpecQuestion path_ask(const SpecAsk& ask, const SpecPath& path, size_t parts) {
    const SpecPathCut cut = spec_path_cut(path, parts);
    const size_t n = cut.steps.size();
    SpecCode c;
    c.put(ask.text);
    const u32 own = static_cast<u32>(c.part_of.size());
    // Its values: blit_1 the first step ..., blit_h1 a hidden one, blit_end where the run ends.
    std::string values = "blit_end", rest;
    for (size_t k = 1; k <= n; ++k) values += ", blit_" + std::to_string(k);
    for (size_t h = 1; h <= path.hidden.size(); ++h) {
        const std::string v = "blit_h" + std::to_string(h);
        values += ", " + v, rest += (h > 1 ? " or " : "") + ("(blit_Run.blit_did = " + v) + " and (" + path.hidden[h - 1].text + "\n))";
    }
    c.put("enum blit_Did { " + values + " }\none sig blit_Run { var blit_did: lone blit_Did }\nrun blitgo {");
    if (!path.init.empty()) c.put("(" + path.init + "\n)");
    std::map<std::string, std::string> of;  // a signature's variables
    for (const auto& [name, a] : path.atoms) of[a.first] += (of[a.first].empty() ? "" : ", ") + name;
    for (const auto& [sig, names] : of) c.put("some disj " + names + ": " + sig + " |");
    const auto held = [&](const std::vector<int>& what) {
        for (const int i : what) c.put("(", i), c.put(path.parts[static_cast<size_t>(i)].code, i), c.put(") and", i);
    };
    for (size_t k = 0; k <= n; ++k) {
        c.put("(");
        held(cut.after[k]);
        if (!rest.empty()) c.put("((" + rest + ") until (");
        held(cut.seen[k]);
        c.put("blit_Run.blit_did = " + (k == n ? std::string("blit_end") : "blit_" + std::to_string(k + 1)));
        if (k == n) break;
        const int part = cut.steps[k];
        c.put("and (", part), c.put(path.parts[static_cast<size_t>(part)].code, part), c.put(")", part);
        c.put("and after");
    }
    std::string close;
    for (size_t k = 0; k <= n; ++k) close += rest.empty() ? ")" : ")))";
    std::string scope = path.scope;
    for (const Command& k : commands(ask.text))
        if (const size_t f = k.text.rfind(" for "); scope.empty() && f != std::string::npos) scope = k.text.substr(f + 5);
    c.put(close + "\n} for " + scope_with(scope, n + 3 + (rest.empty() ? 0 : static_cast<size_t>(kSpecHiddenMost))));
    SpecQuestion q;
    q.own = own;
    q.input = std::move(c.text), q.part_of = std::move(c.part_of);
    // What it opens is beside it, or beside one of the folders its name says it is in ("module chapter6/ring").
    size_t deep = 0;
    for (const std::string_view line : str_split(ask.text, '\n'))
        if (const std::string_view l = str_trim(line); l.starts_with("module ")) {
            deep = std::min<size_t>(8, static_cast<size_t>(std::ranges::count(l.substr(0, l.find_first_of("[ ", 7)), '/')));
            break;
        }
    std::string at = "\"$d\"", links;
    for (size_t i = 0; i <= deep; ++i) {
        if (i) at += "/blit_d", links += "mkdir " + at + "\n";
        links += "ln -s \"$PWD\"";
        for (size_t up = i; up < deep; ++up) links += "/..";
        links += "/* " + at + "/ 2>/dev/null\n";
    }
    q.script = spec_script(ask, links + "cat > " + at + "/" + std::string(kCopy) + "\n" + spec_part("said", ask.run + " exec -c blitgo -f -t xml -o \"$d\"/blit_out " + at + "/" + std::string(kCopy) + " 2>&1") +
                                    "for f in \"$d\"/blit_out/*.xml; do [ -f \"$f\" ] || continue\n" + spec_part("trace", "cat \"$f\"") + "break\ndone\n");
    return q;
}

SpecAnswer path_read(const SpecAsk& ask, const SpecPath& path, size_t parts, const SpecQuestion& q, std::string_view out) {
    SpecAnswer a;
    std::map<std::string, std::string> said = spec_parts(out);
    a.output = spec_plain(said["said"]);
    for (const std::string_view line : str_split(a.output, '\n')) {
        if (!line.contains("blitgo")) continue;
        if (line.contains(" UNSAT")) a.ran = true;
        else if (line.contains(" SAT")) a.ran = a.reached = true;
    }
    if (a.ran && !a.reached) return a;
    if (a.reached) {
        // What a state's field says is done from it: the next one is what came of that.
        const SpecPathCut cut = spec_path_cut(path, parts);
        if (!trace_read(said["trace"], &a.trace)) a.trace = {};
        int came = -1;
        for (size_t i = 0; i < a.trace.states.size(); ++i) {
            SpecState& s = a.trace.states[i];
            std::string did;
            for (const SpecPart& v : s.vars)
                for (const SpecValue* x = v.name == "blit_did" ? &v.value : nullptr; x; x = x->parts.empty() ? nullptr : &x->parts[0].value) did = x->text;
            std::erase_if(s.vars, [](const SpecPart& v) { return v.name.starts_with("blit_"); });
            std::erase_if(s.atoms, [](const SpecState::Atom& x) { return x.name.starts_with("blit_"); });
            std::erase_if(s.links, [](const auto& l) { return l.from.starts_with("blit_"); });
            s.part = came;
            if (did == "blit_end") {
                a.trace.states.resize(i + 1);
                break;
            }
            const bool hid = did.starts_with("blit_h");
            const size_t k = did.size() > 5 ? std::strtoul(did.c_str() + (hid ? 6 : 5), nullptr, 10) : 0;
            came = hid ? -1 - static_cast<int>(k) : k >= 1 && k <= cut.steps.size() ? cut.steps[k - 1] : -1;
        }
        a.trace.stays = false, a.trace.back = -1;
        return a;
    }
    a.faults = faults(ask, a.output);
    spec_path_faults(&a.faults, kCopy, ask.file, q);
    if (std::ranges::none_of(a.faults, [](const BuildProblem& p) { return p.severity == 1; })) a.why = str_trim(a.output).empty() ? "it said nothing" : std::string(str_trim(a.output).substr(0, 300));
    return a;
}

}  // namespace

const SpecPathWay kSpecPathAlloy = {.most = 40, .searched = "every run of its sizes", .doubt = "With larger sizes than its first command's (`scope` in the steps file) there may be a run that goes further", .before = {"pred", "fun"}, .ask = path_ask, .read = path_read};

const SpecChecker kSpecAlloy = {
    .id = "alloy",
    .name = "Alloy",
    .language = "alloy",
    .home = "https://alloytools.org (6.1 or later), run by Java",
    .commands = {"alloy", "alloy6"},
    .readers = {},
    .jar = "*alloy*dist*.jar",
    .jar_run = "-jar JAR",
    .jar_read = "-jar JAR",
    .ways = {{"check", "every command", "each `check` and `run` of the file"}},
    .look = look,
    .check = check,
    .faults = faults,
    .report = report,
    .doing = doing,
    .path = &kSpecPathAlloy,
};

}  // namespace blit

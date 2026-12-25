// Quint (spec.hpp): its simulator, its tests and Apalache through it. Each
// writes its runs in the Informal Trace Format; what held is in what it
// prints.
#include <algorithm>
#include <cctype>
#include <utility>

#include "shell.hpp"
#include "spec.hpp"
#include "specrun.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// A line's words, a comment on it left out.
std::vector<std::string_view> words(std::string_view line) {
    std::vector<std::string_view> out;
    for (size_t i = 0; i < line.size();) {
        if (line.substr(i).starts_with("//")) break;
        if (!word_char(line[i])) {
            out.push_back(line.substr(i++, 1));
            if (out.back() == " " || out.back() == "\t" || out.back() == "\r") out.pop_back();
            continue;
        }
        size_t e = i;
        while (e < line.size() && word_char(line[e])) ++e;
        out.push_back(line.substr(i, e - i));
        i = e;
    }
    return out;
}

// The module that is run: the one named as the file, which Quint takes by
// itself (""), else the file's last.
std::string main_module(const SpecAsk& ask) {
    std::string_view stem = path_base(ask.file);
    stem = stem.substr(0, stem.find('.'));
    std::string last;
    for (const std::string_view line : str_split(ask.text, '\n'))
        if (const std::vector<std::string_view> w = words(line); w.size() > 1 && w[0] == "module") {
            if (w[1] == stem) return {};
            last = w[1];
        }
    return last;
}

std::string look(const SpecAsk& ask) { return spec_script(ask, spec_part("said", ask.read + " typecheck " + sh_word(ask.file) + " 2>&1")); }

std::string check(const SpecAsk& ask) {
    const bool test = ask.way == "test", verify = ask.way == "verify";
    std::string cmd = ask.run + (test ? " test " : verify ? " verify " : " run ") + sh_word(ask.file);
    if (const std::string m = main_module(ask); !m.empty()) cmd += " --main=" + sh_word(m);
    cmd += " --out-itf=\"$d\"/" + std::string(test ? "{test}_{seq}.itf.json" : "run.itf.json");
    if (ask.way == "run") cmd += " --mbt";
    if (!test && !ask.names.empty()) cmd += " --invariants " + sh_join(ask.names);
    // (In a folder of the check's own: Apalache leaves files where it runs.)
    std::string body = "cd \"$d\" || exit 1\n" + spec_part("said", cmd + " 2>&1; code=$?") + spec_part("code", "echo $code");
    if (test) body += "for f in \"$d\"/*.itf.json; do [ -f \"$f\" ] || continue\n" + spec_part("trace", "cat \"$f\"", "\"${f##*/}\"") + "done\n";
    else body += "[ -f \"$d\"/run.itf.json ] && {\n" + spec_part("trace", "cat \"$d\"/run.itf.json") + "}\n";
    return spec_script(ask, body);
}

// " Error [QNT404]: Name 'x' not found", then "  at /path/f.qnt:19:25".
std::vector<BuildProblem> faults(const SpecAsk&, std::string_view out) {
    std::vector<BuildProblem> found;
    BuildProblem p;
    for (std::string_view line : str_split(out, '\n')) {
        line = str_trim(line);
        const bool error = line.starts_with("Error ["), warning = line.starts_with("Warning [");
        if (error || warning) {
            const size_t end = line.find(']');
            if (end == std::string_view::npos) continue;
            p = {};
            const size_t open = line.find('[') + 1;
            p.severity = error ? 1 : 2, p.code = line.substr(open, end - open);
            p.message = str_trim(line.substr(end + 1), ": ");
        } else if (line.starts_with("at ") && !p.message.empty()) {
            const std::string_view place = line.substr(3);
            const size_t c = place.rfind(':'), l = c == std::string_view::npos ? c : place.rfind(':', c - 1);
            if (l == std::string_view::npos || l == 0) continue;
            p.path = place.substr(0, l);
            p.line = static_cast<u32>(std::strtoul(std::string(place.substr(l + 1, c - l - 1)).c_str(), nullptr, 10));
            p.col = static_cast<u32>(std::strtoul(std::string(place.substr(c + 1)).c_str(), nullptr, 10));
            found.push_back(p);
            p.message.clear();
        } else if (!p.message.empty() && !line.empty()) {
            p.message += " " + std::string(line);
        }
    }
    return found;
}

// Where a run's action is written, and a property.
SpecPlace place_of(std::string_view text, std::string_view name, const std::vector<std::string_view>& before) { return {{}, spec_defined_at(text, before, name.substr(0, name.find('('))), 0}; }

void placed(SpecTrace* t, std::string_view text) {
    for (SpecState& s : t->states)
        if (!s.action.empty()) s.at = place_of(text, s.action, {"pure", "action"});
}

bool report(const SpecAsk& ask, std::string_view out, SpecReport* r, std::string* why) {
    std::map<std::string, std::string> parts = spec_parts(out);
    const std::string said = spec_plain(parts["said"]);
    const bool failed = str_trim(parts["code"]) != "0";
    r->output = said;
    r->checker = kSpecQuint.name;
    // The tests: "ok nameTest passed 10000 test(s)", "1) nameTest failed after 1 test(s)".
    if (ask.way == "test") {
        const std::vector<BuildProblem> at = faults(ask, said);
        for (const std::string_view line : str_split(said, '\n')) {
            const std::vector<std::string_view> w = words(line);
            const bool ok = w.size() > 2 && w[0] == "ok" && w[2] == "passed", bad = w.size() > 3 && w[1] == ")" && w[3] == "failed";
            if (!ok && !bad) continue;
            SpecProperty p;
            p.name = w[ok ? 1 : 2], p.kind = SpecProperty::kTest, p.verdict = ok ? SpecProperty::kHolds : SpecProperty::kBroken;
            p.at = place_of(ask.text, p.name, {"run"});
            if (bad)
                for (const BuildProblem& b : at)
                    if (b.line == p.at.line) p.said = b.message;
            for (auto t = parts.lower_bound("trace " + p.name + "_"); bad && t != parts.end() && t->first.starts_with("trace " + p.name + "_"); ++t)
                if (SpecTrace trace; spec_itf(str_trim(t->second), &trace)) {
                    p.trace = static_cast<int>(r->traces.size());
                    r->traces.push_back(std::move(trace));
                    break;
                }
            r->properties.push_back(std::move(p));
        }
        if (!r->properties.empty()) return true;
        r->faults = at;
        if (at.empty()) *why = failed ? spec_plain(str_trim(said)) : "it has no tests: a `run` whose name ends in Test is one";
        return false;
    }
    const bool broken = said.find("[violation]") != std::string::npos, held = said.find("[ok]") != std::string::npos;
    if (!broken && !held) {
        r->faults = faults(ask, said);
        // (Its own last word: "error: ...".)
        for (const std::string_view line : str_split(said, '\n'))
            if (r->faults.empty() && line.starts_with("error: ") && why->empty()) *why = line.substr(7);
        if (r->faults.empty() && why->empty()) *why = said.empty() ? "it said nothing" : std::string(str_trim(said).substr(0, 300));
        return false;
    }
    std::vector<std::string> names = ask.names;
    if (names.empty())
        for (const SpecDefined& d : quint_defined(ask.text))
            if (d.sure && d.kind == SpecProperty::kInvariant) names.push_back(d.name);
    SpecTrace trace;
    const bool traced = broken && spec_itf(str_trim(parts["trace"]), &trace);
    if (traced) placed(&trace, ask.text), r->traces.push_back(std::move(trace));
    bool named = false;
    for (const std::string& n : names) {
        SpecProperty p;
        p.name = n, p.at = place_of(ask.text, n, {"pure", "val", "def", "invariant"});
        // "  \u274C name": which of them it was.
        for (const std::string_view line : str_split(said, '\n'))
            if (const std::string_view l = str_trim(line); broken && l.starts_with("\xE2\x9D\x8C") && str_trim(l.substr(3)) == n) p.verdict = SpecProperty::kBroken, named = true;
        r->properties.push_back(std::move(p));
    }
    if (broken && !named) {  // (an older one's, which does not say)
        if (r->properties.size() != 1) r->properties.insert(r->properties.begin(), {.name = names.empty() ? "the invariant" : "one of the invariants", .said = {}, .at = {}});
        r->properties[0].verdict = SpecProperty::kBroken;
    }
    const std::string far = ask.way == "verify" ? "in every run of up to 10 steps" : "in all the random runs tried: that is no proof";
    for (SpecProperty& p : r->properties) {
        if (p.verdict == SpecProperty::kBroken) p.trace = traced ? 0 : -1;
        else if (held) p.verdict = SpecProperty::kHolds, p.said = far;
    }
    if (names.empty() && held) *why = "it ran, but there was nothing to check: define an `invariant`";
    return !r->properties.empty();
}

std::string doing(std::string_view) { return {}; }

// ---- a recorded run held against it (specrun.hpp)

// The specification's text with the run at the end of the module that is
// run, so that all that has a name there has it here; what it imports by a
// path from its folder, by the whole path (from the root: Quint takes no
// other than one from the file's folder, and nothing is above the root).
constexpr std::string_view kCopy = "blit_run.qnt";

std::string imports_moved(std::string_view text, const std::string& file) {
    std::string root = "/", out;
    for (int i = 0; i < 40; ++i) root.insert(0, "/..");
    root.erase(0, 1);
    for (size_t i = 0; i < text.size();) {
        const std::string_view rest = text.substr(i);
        if (rest.starts_with("from") && (!i || !word_char(text[i - 1]))) {
            size_t q = 4;
            while (q < rest.size() && (rest[q] == ' ' || rest[q] == '\t')) ++q;
            if (rest.substr(q).starts_with("\".")) {
                out.append(rest.substr(0, q + 1)).append(root).append(path_dir(file).substr(path_dir(file).starts_with('/'))).append("/");
                i += q + 1;
                continue;
            }
        }
        out += text[i++];
    }
    return out;
}

// Where the module ends: at its closing brace (npos: it has none).
size_t module_end(std::string_view text, std::string_view name) {
    int depth = -1;
    std::string_view last, before;
    for (size_t i = 0; i < text.size();) {
        const std::string_view rest = text.substr(i);
        if (rest.starts_with("//")) i = std::min(text.size(), text.find('\n', i));
        else if (rest.starts_with("/*")) i = text.find("*/", i) == std::string_view::npos ? text.size() : text.find("*/", i) + 2;
        else if (rest[0] == '"') i = text.find('"', i + 1) == std::string_view::npos ? text.size() : text.find('"', i + 1) + 1;
        else if (word_char(rest[0])) {
            size_t e = 0;
            while (e < rest.size() && word_char(rest[e])) ++e;
            before = std::exchange(last, rest.substr(0, e)), i += e;
        } else {
            if (rest[0] == '{' && (depth >= 0 || (last == name && before == "module"))) depth = std::max(depth, 0) + 1;
            if (rest[0] == '}' && depth > 0 && !--depth) return i;
            ++i;
        }
    }
    return std::string_view::npos;
}

SpecQuestion path_ask(const SpecAsk& ask, const SpecPath& path, size_t parts) {
    const SpecPathCut cut = spec_path_cut(path, parts);
    const size_t n = cut.steps.size();
    const bool hidden = !path.hidden.empty();
    const std::string text = imports_moved(ask.text, ask.file);
    std::string main = main_module(ask);
    if (main.empty()) main = path_base(ask.file).substr(0, path_base(ask.file).find('.'));
    const size_t end = std::min(text.size(), module_end(text, main));
    SpecCode c;
    c.put(std::string_view(text).substr(0, end));
    const u32 own = static_cast<u32>(c.part_of.size());
    // What is to hold after k steps: all of it, a name each.
    const auto held = [&](const std::vector<int>& of, const std::string& name) -> std::string {
        if (of.empty()) return "true";
        c.put("  val " + name + " = and {");
        for (const int i : of) c.put(path.parts[static_cast<size_t>(i)].code, i, "    "), c.put("    ,", i);
        c.put("  }");
        return name;
    };
    const std::string init = path.init.empty() ? "init" : path.init, rest = hidden ? ", blit_rest' = 0" : "";
    c.put("  var blit_at: int\n  var blit_did: int");
    if (hidden) c.put("  var blit_rest: int");
    c.put("  action blit_init = all { " + init + ", blit_at' = 0, blit_did' = 0" + rest + " }");
    std::vector<std::string> after, steps;
    std::string seen;
    for (size_t k = 0; k <= n; ++k) {
        const std::string no = std::to_string(k);
        after.push_back(held(cut.after[k], "blit_after_" + no));
        seen = held(cut.seen[k], "blit_seen_" + no);
        if (k == n) break;
        const int part = cut.steps[k];
        steps.push_back("blit_step_" + std::to_string(k + 1));
        c.put("  action " + steps.back() + " = all {\n    blit_did > 0 or " + after.back() + ",\n    " + seen + ",");
        c.put(path.parts[static_cast<size_t>(part)].code, part, "    ");
        c.put("    ,\n    blit_at' = " + std::to_string(k + 1) + ", blit_did' = 0" + rest + "\n  }");
    }
    c.put("  val blit_goal = not(and { blit_at == " + std::to_string(n) + ", blit_did > 0 or " + after.back() + ", " + seen + " })");
    // (At the end no step is left; Quint wants one that would say what every variable is.)
    c.put("  action blit_last = all { false, blit_init }");
    steps.push_back("blit_last");
    std::string next = spec_path_choice(&c, std::move(steps), {"  action ", " = ", "if (", ") ", " else "}, "next");
    if (hidden) {
        const std::string holds = spec_path_choice(&c, std::move(after), {"  val ", " = ", "if (", ") ", " else "}, "holds");
        c.put("  action blit_hidden = all {\n    blit_rest < " + std::to_string(kSpecHiddenMost) + ",\n    blit_did > 0 or " + holds + ",\n    any {");
        for (size_t h = 0; h < path.hidden.size(); ++h) c.put("      all { " + path.hidden[h].text + "\n        , blit_did' = " + std::to_string(h + 1) + " },");
        c.put("    },\n    blit_at' = blit_at, blit_rest' = blit_rest + 1\n  }");
        c.put("  action blit_any = any { " + next + ", blit_hidden }");
        next = "blit_any";
    }
    SpecQuestion q;
    q.own = own;
    q.input = std::move(c.text), q.part_of = std::move(c.part_of);
    q.input += end < text.size() ? text.substr(end) : "}\n";
    const size_t most = std::max<size_t>(1, hidden ? n * 3 + kSpecHiddenMost : n);
    const std::string tries = std::to_string(std::clamp<size_t>(100'000 / most, 50, hidden ? 10'000 : 2'000));
    std::string cmd = ask.run + " run \"$d\"/" + std::string(kCopy) + " --main=" + sh_word(main) + " --init=blit_init --step=" + next + " --invariant=blit_goal --max-steps=" + std::to_string(most) +
                      " --max-samples=" + tries + " --out-itf=\"$d\"/run.itf.json --verbosity=1";
    q.script = spec_script(ask, "cat > \"$d\"/" + std::string(kCopy) + "\ncd \"$d\" || exit 1\n" + spec_part("said", cmd + " 2>&1") + "[ -f run.itf.json ] && {\n" + spec_part("trace", "cat run.itf.json") + "}\n");
    return q;
}

SpecAnswer path_read(const SpecAsk& ask, const SpecPath& path, size_t parts, const SpecQuestion& q, std::string_view out) {
    SpecAnswer a;
    std::map<std::string, std::string> said = spec_parts(out);
    a.output = spec_plain(said["said"]);
    a.reached = a.output.contains("[violation]");
    const bool ended = a.output.contains("[ok]");
    const SpecPathCut cut = spec_path_cut(path, parts);
    if (spec_itf(str_trim(said["trace"]), &a.trace)) spec_path_states(cut, &a.trace);
    else a.trace = {};
    if (a.reached || ended) {
        a.ran = true;
        // The longest of the runs tried: one gets to its last step, none to the next.
        if (!a.reached && !a.trace.states.empty()) {
            int last = -1;
            for (const SpecState& s : a.trace.states) last = std::max(last, s.part);
            a.at_least = last + 1;
            const auto next = std::ranges::find_if(cut.steps, [&](int s) { return s > last; });
            if (next != cut.steps.end()) a.none = *next + 1;
        }
        return a;
    }
    a.trace = {};
    a.faults = faults(ask, a.output);
    spec_path_faults(&a.faults, kCopy, ask.file, q);
    for (const std::string_view line : str_split(a.output, '\n'))
        if (a.why.empty() && line.starts_with("error: ")) a.why = line.substr(7);
    // An error as it ran ("[QNT507] Called 'get' with a non-existing key"): the run gets no further than that.
    if (const bool ran = std::ranges::any_of(a.faults, [](const BuildProblem& p) { return p.code.starts_with("QNT5"); }) || a.why.contains("untime"); ran) {
        a.ran = true;
        if (!a.faults.empty()) a.why = a.faults[0].message;
        a.faults.clear();
    } else if (a.faults.empty() && a.why.empty()) {
        a.why = str_trim(a.output).empty() ? "it said nothing" : std::string(str_trim(a.output).substr(0, 300));
    }
    return a;
}

}  // namespace

const SpecPathWay kSpecPathQuint = {.most = 1'000, .searched = "random runs", .doubt = "Quint tries runs by chance: where the specification has choices of its own, one it did not try may go further", .before = {"pure", "action", "val", "def"}, .ask = path_ask, .read = path_read};

std::vector<SpecDefined> quint_defined(std::string_view text) {
    std::vector<SpecDefined> sure, maybe, tests;
    u32 no = 0;
    int depth = 0;
    bool comment = false;
    for (std::string_view line : str_split(text, '\n')) {
        ++no;
        if (comment) {
            const size_t e = line.find("*/");
            if (e == std::string_view::npos) continue;
            line = line.substr(e + 2), comment = false;
        }
        if (const size_t s = line.find("/*"); s != std::string_view::npos && line.find("*/", s) == std::string_view::npos) line = line.substr(0, s), comment = true;
        const std::vector<std::string_view> w = words(line);
        // (A module's own, not one inside another definition's braces; without parameters.)
        if (depth <= 1 && w.size() > 2 && (w[2] == "=" || w[2] == ":")) {
            if (w[0] == "invariant") sure.push_back({std::string(w[1]), SpecProperty::kInvariant, no, true});
            else if (w[0] == "val") maybe.push_back({std::string(w[1]), SpecProperty::kInvariant, no, false});
            else if (w[0] == "run") tests.push_back({std::string(w[1]), SpecProperty::kTest, no, w[1].ends_with("Test")});
        }
        for (const std::string_view x : w) depth += x == "{" ? 1 : x == "}" ? -1 : 0;
    }
    std::vector<SpecDefined>& out = sure.empty() ? maybe : sure;
    out.insert(out.end(), tests.begin(), tests.end());
    return out;
}

const SpecChecker kSpecQuint = {
    .id = "quint",
    .name = "Quint",
    .language = "quint",
    .home = "https://quint-lang.org",
    .commands = {"quint"},
    .readers = {},
    .jar = "",
    .jar_run = "",
    .jar_read = "",
    .ways = {{"run", "random runs", "thousands of runs in seconds; finds bugs, proves nothing"},
             {"verify", "every run of up to 10 steps", "Apalache, through Quint; needs Java"},
             {"test", "its tests", "each `run` whose name ends in Test"}},
    .look = look,
    .check = check,
    .faults = faults,
    .report = report,
    .doing = doing,
    .path = &kSpecPathQuint,
};

}  // namespace blit

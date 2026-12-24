// Quint (spec.hpp): its simulator, its tests and Apalache through it. Each
// writes its runs in the Informal Trace Format; what held is in what it
// prints.
#include <algorithm>
#include <cctype>

#include "shell.hpp"
#include "spec.hpp"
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

}  // namespace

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
};

}  // namespace blit

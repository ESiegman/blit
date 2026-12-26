#include "littests.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <utility>

#include "escapes.hpp"
#include "json.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// blit_lit: the build's own lit (LLVM's bin/llvm-lit, or the one a build
// outside LLVM's tree was configured with), else one on the PATH, else a
// distribution's (its folder last on the PATH: FileCheck and the other tools
// are there). blit_configs: the folders with a suite's configuration, in a
// build (lit.site.cfg.py) or, with none, in the sources (lit.cfg.py);
// blit_top: those not inside another, which are given to lit.
constexpr const char* kPrelude = R"sh(lit=
[ -x ./bin/llvm-lit ] && lit=./bin/llvm-lit
[ -z "$lit" ] && [ -f CMakeCache.txt ] && { lit=$(sed -n 's/^LLVM_EXTERNAL_LIT:[A-Z]*=//p' CMakeCache.txt | head -1); [ -x "$lit" ] || lit=; }
[ -z "$lit" ] && for c in lit llvm-lit; do command -v $c >/dev/null 2>&1 && { lit=$c; break; }; done
[ -z "$lit" ] && for c in /usr/lib/llvm-*/bin/lit; do [ -x "$c" ] && { lit=$c; PATH=$PATH:${c%/*}; export PATH; }; done
[ -z "$lit" ] && { echo blit-no-lit; exit 1; }
blit_find() { find . -maxdepth "$1" \( -name CMakeFiles -o -name Output -o -name node_modules -o -name '.?*' \) -prune -o -type f \( -name "$2.py" -o -name "$2" \) -print 2>/dev/null; }
blit_configs() { { f=$(blit_find 8 lit.site.cfg); [ -n "$f" ] || f=$(blit_find 5 lit.cfg); printf '%s\n' "$f"; } | sed -n 's#/[^/]*$##p' | while IFS= read -r d; do (cd "$d" && pwd -P); done | LC_ALL=C sort -u; }
blit_top() { blit_configs | awk '{ for (d in seen) if (index($0, d "/") == 1) next; seen[$0] = 1; print }'; }
IFS='
'
)sh";

constexpr const char* kFind = R"sh(n=
for b in "$@"; do
f=$(find "$b" -maxdepth 8 \( -name CMakeFiles -o -name Output -o -name node_modules -o -name '.git' \) -prune -o -type f \( -name lit.site.cfg.py -o -name lit.site.cfg \) -print 2>/dev/null | head -1)
[ -n "$f" ] && { n=1; printf '%s\t%s\n' "$b" "${b##*/}"; }
done
[ -n "$n" ] || { f=$(find . -maxdepth 5 \( -name CMakeFiles -o -name node_modules -o -name '.?*' \) -prune -o -type f \( -name lit.cfg.py -o -name lit.cfg \) -print 2>/dev/null | head -1); [ -n "$f" ] && pwd -P; }
true)sh";

std::string trimmed(std::string_view s) { return std::string(str_trim(s)); }

std::string folder(std::string_view path) { return std::string(path_dir(path)); }

std::vector<TestCase> lit_list(std::string_view printed) {
    struct Suite {
        std::string name, source, exec;
    };
    std::vector<Suite> suites;
    std::vector<std::string> configs;
    std::vector<TestCase> out;
    std::vector<std::string> bases;  // (each suite's folder as lit is given it, worked out once)
    bool listing = false;
    std::string last;
    for (std::string_view l : str_split(printed, '\n')) {
        if (l.ends_with('\r')) l.remove_suffix(1);
        if (l.starts_with("blit-config ")) {
            configs.emplace_back(l.substr(12));
            continue;
        }
        if (l == "-- Test Suites --") {
            listing = false;
            continue;
        }
        if (l == "-- Available Tests --") {
            listing = true;
            continue;
        }
        if (!listing) {
            if (l.starts_with("    Source Root: ") && !suites.empty()) suites.back().source = trimmed(l.substr(17));
            else if (l.starts_with("    Exec Root  : ") && !suites.empty()) suites.back().exec = trimmed(l.substr(17));
            else if (l.starts_with("  ") && !l.starts_with("   ") && l.ends_with(" tests") && l.rfind(" - ") != std::string_view::npos) suites.push_back({std::string(l.substr(2, l.rfind(" - ") - 2)), {}, {}});
            continue;
        }
        const size_t sep = l.find(" :: ");
        if (!l.starts_with("  ") || sep == std::string_view::npos) continue;
        const std::string_view suite = l.substr(2, sep - 2), path = l.substr(sep + 4);
        const auto s = std::ranges::find(suites, suite, &Suite::name);
        if (s == suites.end() || path.empty() || l == last) continue;
        last = l;
        bases.resize(suites.size());
        std::string& base = bases[static_cast<size_t>(s - suites.begin())];
        if (base.empty()) {
            // (A build's: where it runs is where its configuration is; a
            // suite with none but its sources': there.)
            const bool there = std::ranges::find(configs, s->exec) != configs.end(), here = std::ranges::find(configs, s->source) != configs.end();
            base = there ? s->exec : here ? s->source : configs.size() == 1 ? configs[0] : s->exec;
        }
        TestCase t;
        t.id = std::string(l.substr(2));
        t.name = std::string(path_base(path));
        const std::string dir = folder(path);
        t.group = std::string(suite) + (dir.empty() ? "" : " :: " + dir);
        t.source = s->source + "/" + std::string(path);
        t.target = base + "/" + std::string(path);
        out.push_back(std::move(t));
    }
    return out;
}

std::string lit_run(const std::vector<const TestCase*>& tests, bool every, const std::string& report) {
    const std::string r = sh_word(report);
    const std::string head = std::string(kPrelude) + "\"$lit\" -v -o " + r + " ";
    if (every) return head + "$(blit_top)";
    size_t size = 0;
    for (const TestCase* t : tests) size += t->target.size() + 3;
    if (size < 16'000) {
        std::string cmd = head;
        for (const TestCase* t : tests) cmd += " " + sh_word(t->target);
        return cmd;
    }
    // (More than a command line can be sure to hold: in a file, a test a line.)
    std::string list;
    for (const TestCase* t : tests) list += t->target + "\n";
    return "cat > " + r + ".list <<'BLIT-TESTS'\n" + list + "BLIT-TESTS\n" + head + "@" + r + ".list; s=$?; rm -f " + r + ".list; exit $s";
}

std::vector<TestOutcome> lit_report(std::string_view text) {
    std::vector<TestOutcome> out;
    json::Doc doc;
    if (!doc.parse(std::string(text))) return out;
    for (const json::Value t : doc.root()["tests"]) {
        TestOutcome o;
        o.classname = std::string(t["name"].str());
        o.name = std::string(path_base(o.classname.substr(o.classname.find(" :: ") == std::string::npos ? 0 : o.classname.find(" :: ") + 4)));
        const std::string_view code = t["code"].str();
        o.result = code == "PASS" || code == "FLAKYPASS" || code == "XFAIL" ? TestCase::kPassed : code == "UNSUPPORTED" || code == "SKIPPED" || code == "EXCLUDED" ? TestCase::kSkipped : TestCase::kFailed;
        o.seconds = t["elapsed"].number();
        if (o.result == TestCase::kFailed) {
            o.failure_output = without_escapes(t["output"].str()).substr(0, 1u << 20);
            if (code == "XPASS") o.message = "it passed, and is marked XFAIL";
            else if (code == "TIMEOUT") o.message = "it ran out of time";
            else if (const std::vector<CheckFailure> c = lit_checks(o.failure_output, {}, {}); !c.empty()) o.message = check_line(c[0]) + (c.size() > 1 ? " (+" + std::to_string(c.size() - 1) + " more)" : "");
        }
        out.push_back(std::move(o));
    }
    return out;
}

int lit_program(const TestCase& t, std::string_view named) { return t.id == named ? 2 : 0; }

std::string no_build(const TestCase&) { return {}; }
std::string no_built(const TestCase&, std::string_view, std::vector<std::string>*) { return {}; }

bool lit_unlisted(const std::vector<TestCase>&, const std::string&, TestCase*) { return false; }

// (One place in a file: how it is run.)
i64 lit_mark(std::string_view source) {
    const size_t at = source.find("RUN:");
    return at == std::string_view::npos ? -1 : std::ranges::count(source.substr(0, at), '\n');
}
std::vector<std::pair<u32, std::string>> lit_defs(std::string_view text) { return {{static_cast<u32>(std::max<i64>(0, lit_mark(text))), std::string()}}; }
bool lit_defined(const TestCase& t, const std::string& path, std::string_view) { return t.source == path; }

std::vector<CheckFailure> of_test(const TestCase& t, std::string_view source) { return lit_checks(t.failure_output, t.source, source); }

std::string lit_again(const TestCase& t, const CheckFailure& c) {
    if (!c.partial) return {};
    return std::string(kPrelude) + "FILECHECK_OPTS=\"$FILECHECK_OPTS --dump-input=fail --dump-input-filter=all\"; export FILECHECK_OPTS; \"$lit\" -v " + sh_word(t.target) + " 2>&1; true";
}

void lit_fill(const TestCase& t, std::string_view printed, CheckFailure* c) {
    for (CheckFailure& f : lit_checks(printed, t.source, {}))
        if (f.line == c->line && f.path == c->path && !f.output.empty()) {
            c->output = std::move(f.output);
            c->actual = f.actual ? f.actual : c->actual;
            c->partial = f.partial;
            return;
        }
}

// "PATH:LINE:COLUMN: KIND: MESSAGE" (kind "error" or "note").
bool said_at(std::string_view l, std::string_view kind, std::string_view* path, u32* line, std::string_view* message) {
    const std::string mark = ": " + std::string(kind) + ": ";
    const size_t k = l.find(mark);
    if (k == std::string_view::npos) return false;
    const std::string_view place = l.substr(0, k);
    const size_t c = place.rfind(':');
    if (c == std::string_view::npos || c == 0) return false;
    const size_t n = place.rfind(':', c - 1);
    if (n == std::string_view::npos || n == 0) return false;
    const std::string_view num = place.substr(n + 1, c - n - 1);
    if (num.empty() || !std::ranges::all_of(num, [](char x) { return x >= '0' && x <= '9'; })) return false;
    *path = place.substr(0, n);
    *line = static_cast<u32>(std::strtoul(std::string(num).c_str(), nullptr, 10));
    *message = l.substr(k + mark.size());
    return true;
}

// What FileCheck says of a check that failed.
bool filecheck_says(std::string_view m) {
    for (const std::string_view s : {"string not found in input", "string found in input", "is not on the line after", "is not on the same line", "is on the same line", "not on the line", "found '", "without previous"})
        if (m.find(s) != std::string_view::npos) return true;
    return false;
}

// A check's own text: what is after its directive in its line.
std::string after_directive(std::string_view line, std::string_view directive) {
    size_t at = line.find(std::string(directive) + ":");
    size_t len = directive.size() + 1;
    if (at == std::string_view::npos) {  // (CHECK-COUNT-3, CHECK{LITERAL})
        at = line.find(directive);
        if (at == std::string_view::npos) return trimmed(line);
        const size_t colon = line.find(':', at);
        if (colon == std::string_view::npos) return trimmed(line);
        len = colon - at + 1;
    }
    return trimmed(line.substr(at + len));
}

// "File PATH Line N: MESSAGE" (clang's -verify).
bool verify_line(std::string_view l, std::string* path, u32* line, std::string* message) {
    l = str_trim(l);
    if (!l.starts_with("File ")) return false;
    const size_t at = l.find(" Line ");
    if (at == std::string_view::npos) return false;
    *path = std::string(l.substr(5, at - 5));
    *line = static_cast<u32>(std::strtoul(std::string(l.substr(at + 6, 10)).c_str(), nullptr, 10));
    const size_t colon = l.find(": ", at);
    *message = colon == std::string_view::npos ? std::string() : std::string(l.substr(colon + 2));
    return *line > 0;
}

}  // namespace

const char* lit_test_list() {
    static const std::string s = std::string(kPrelude) + "top=$(blit_top)\nblit_configs | sed 's/^/blit-config /'\n"
                                                         "out=$(\"$lit\" --show-suites --show-tests $top 2>&1) && printf '%s\\n' \"$out\" || {\n"
                                                         // (One that cannot be read (its tools not built yet) keeps none of the others from being listed.)
                                                         "printf '%s\\n' \"$out\" | grep -E '(fatal|error): ' | head -3\nfor d in $top; do \"$lit\" --show-suites --show-tests \"$d\" 2>/dev/null; done; }";
    return s.c_str();
}

const TestAdapter& lit_adapter() {
    static const SuiteKind suite = {kFind, of_test, lit_again, lit_fill, lit_mark, lit_unlisted};
    static const TestAdapter a = {"", {}, lit_list, lit_run, lit_report, lit_program, no_build, no_built, lit_defs, lit_defined, &suite};
    return a;
}

std::vector<CheckFailure> lit_checks(std::string_view printed, const std::string& path, std::string_view source) {
    // (lit's own shell puts "# | " before what a command printed, and "# " before what lit says of it.)
    std::vector<std::string_view> lines;
    for (std::string_view l : str_split(printed, '\n')) {
        if (l.ends_with('\r')) l.remove_suffix(1);
        if (l.starts_with("# | ")) l.remove_prefix(4);
        else if (l == "# |") l = {};
        lines.push_back(l);
    }
    const std::vector<std::string_view> src = str_split(source, '\n');
    auto its = [&](std::string_view p) { return !path.empty() && (p == path || path_base(p) == path_base(path)); };
    std::vector<CheckFailure> out;
    std::vector<CheckLine> input;
    size_t of_run = 0;  // (the first of `out` that this FileCheck gave)
    u32 run_line = 0;
    std::string run_text;
    size_t run_from = 0;  // (where what the last command printed begins)
    std::string_view p, m;
    u32 n = 0;
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string_view l = lines[i];
        if (const size_t at = l.find("RUN: at line "); at != std::string_view::npos) {
            run_line = static_cast<u32>(std::strtoul(std::string(l.substr(at + 13, 10)).c_str(), nullptr, 10));
            run_text = l.starts_with("# RUN:") ? (i + 1 < lines.size() ? trimmed(lines[i + 1]) : std::string()) : trimmed(l.substr(0, l.find(" # RUN:")));
            run_from = i + (l.starts_with("# RUN:") ? 2 : 1);
            continue;
        }
        if (said_at(l, "error", &p, &n, &m)) {
            const size_t colon = m.find(": ");
            const std::string_view directive = m.substr(0, colon);
            if (colon != std::string_view::npos && directive.find(' ') == std::string_view::npos && filecheck_says(m.substr(colon))) {
                CheckFailure c;
                c.path = its(p) ? path : std::string(p);
                c.line = n;
                c.check = std::string(directive);
                c.why = trimmed(m.substr(colon + 2));
                c.unwanted = c.why.find("excluded string found") != std::string::npos;
                const std::string_view shown = i + 1 < lines.size() ? lines[i + 1] : std::string_view();
                c.expected = after_directive(its(p) && n && n <= src.size() && !source.empty() ? src[n - 1] : shown, directive);
                // What it says next of its input: the line that comes instead first.
                int best = -1;
                for (size_t k = i + 1; k < lines.size(); ++k) {
                    std::string_view np, nm, ep;
                    u32 nn = 0, en = 0;
                    std::string_view em;
                    if (lines[k].starts_with("Input file:") || said_at(lines[k], "error", &ep, &en, &em)) break;
                    if (!said_at(lines[k], "note", &np, &nn, &nm)) continue;
                    if (nm.starts_with("with \"") || nm.starts_with("uses ")) {
                        c.notes.push_back(trimmed(nm));
                        continue;
                    }
                    const int rank = nm.find("possible intended match") != std::string_view::npos    ? 5
                                     : nm.find("non-matching line") != std::string_view::npos       ? 4
                                     : nm.find("found here") != std::string_view::npos              ? 3
                                     : nm.find("match was here") != std::string_view::npos          ? 2
                                     : nm.find("scanning from here") != std::string_view::npos      ? 1
                                                                                                    : 0;
                    if (rank <= best) continue;
                    best = rank;
                    c.actual = nn;
                    // (Where it began to look is not what is there instead.)
                    if (rank == 1) c.actual = 0;
                    if (k + 1 < lines.size()) c.output.assign(1, {nn, std::string(lines[k + 1])});
                }
                c.partial = true;
                c.output_name = "FileCheck's input";
                out.push_back(std::move(c));
                continue;
            }
            // (MLIR's -verify-diagnostics.)
            const bool missing = m.starts_with("expected ") && m.ends_with(" was not produced");
            if (missing || m.starts_with("unexpected ")) {
                CheckFailure c;
                c.path = its(p) ? path : std::string(p);
                c.line = n;
                const size_t q = m.find('"'), e = m.rfind('"');
                c.check = missing ? "expected-" + std::string(m.substr(9, m.find(' ', 9) - 9)) : std::string(m.substr(0, m.find(": ")));
                (missing ? c.expected : c.why) = missing ? (q != std::string_view::npos && e > q ? std::string(m.substr(q + 1, e - q - 1)) : std::string(m)) : trimmed(m);
                if (missing) c.why = "it was not produced";
                out.push_back(std::move(c));
                continue;
            }
        }
        // (clang's -verify.)
        if (l.find("diagnostics expected but not seen") != std::string_view::npos || l.find("diagnostics seen but not expected") != std::string_view::npos) {
            const bool missing = l.find("expected but not seen") != std::string_view::npos;
            const size_t a = l.find('\''), b = a == std::string_view::npos ? a : l.find('\'', a + 1);
            const std::string kind = b == std::string_view::npos ? std::string("expected") : std::string(l.substr(a + 1, b - a - 1));
            std::string vp, vm;
            for (u32 vl = 0; i + 1 < lines.size() && verify_line(lines[i + 1], &vp, &vl, &vm); ++i) {
                CheckFailure c;
                c.path = its(vp) ? path : vp;
                c.line = vl;
                c.check = kind;
                c.why = missing ? "expected but not seen" : "seen but not expected";
                if (missing) c.expected = vm;
                else c.output = {{vl, vm}}, c.output_name = "What the compiler said, by its line", c.actual = vl;
                out.push_back(std::move(c));
            }
            continue;
        }
        if (l == "<<<<<<") {
            bool partial = false;
            input.clear();
            for (++i; i < lines.size() && lines[i] != ">>>>>>"; ++i) {
                const std::string_view d = str_trim_left(lines[i], " ");
                size_t e = 0;
                while (e < d.size() && d[e] >= '0' && d[e] <= '9') ++e;
                if (e == 0 || e >= d.size() || d[e] != ':') {
                    partial = partial || d.starts_with('.');  // (lines left out: a column of dots)
                    continue;
                }
                std::string_view text = d.substr(e + 1);
                if (text.starts_with(' ')) text.remove_prefix(1);
                if (text.ends_with(' ')) text.remove_suffix(1);
                input.push_back({static_cast<u32>(std::strtoul(std::string(d.substr(0, e)).c_str(), nullptr, 10)), std::string(text)});
            }
            if (!input.empty() && input.front().number > 1) partial = true;
            if (!input.empty())
                for (size_t k = of_run; k < out.size(); ++k) {
                    CheckFailure& c = out[k];
                    const std::vector<CheckLine> quoted = std::exchange(c.output, input);
                    c.partial = partial;
                    // (The line it quoted, where the lines it shows leave that one out.)
                    const auto at = std::ranges::lower_bound(c.output, c.actual, {}, &CheckLine::number);
                    if (c.actual && !quoted.empty() && quoted[0].number == c.actual && (at == c.output.end() || at->number != c.actual)) c.output.insert(at, quoted[0]);
                }
            of_run = out.size();
            continue;
        }
        if (l.starts_with("Input file: "))
            for (size_t k = of_run; k < out.size(); ++k)
                if (const std::string f = trimmed(l.substr(12)); f != "<stdin>" && f != "-") out[k].output_name = std::string(path_base(f));
    }
    if (!out.empty()) return out;
    // None of a check's: the command that failed, and what it printed.
    CheckFailure c;
    c.path = path;
    c.line = run_line;
    c.check = "RUN";
    c.expected = "it succeeds", c.in_words = true;
    if (!run_text.empty()) c.notes.push_back("RUN: " + run_text);
    c.output_name = "What it printed";
    u32 k = 0;
    for (size_t i = run_from; i < lines.size(); ++i) {
        const std::string_view l = lines[i];
        if (l.starts_with("+ ") || l.starts_with("# executed command") || l.starts_with("# .---") || l.starts_with("# `---")) continue;
        if (l.starts_with("# error: command failed")) {
            c.why = trimmed(l.substr(9));
            continue;
        }
        if (l == "--" || l.starts_with("****")) break;
        c.output.push_back({++k, std::string(l)});
        if (!c.actual && (l.find("error:") != std::string_view::npos || l.find("Assertion") != std::string_view::npos || l.find("ERROR") != std::string_view::npos)) c.actual = k;
    }
    while (!c.output.empty() && c.output.back().text.empty()) c.output.pop_back();
    if (!c.actual)
        for (const CheckLine& l : c.output)
            if (!l.text.empty()) {
                c.actual = l.number;
                break;
            }
    if (c.why.empty()) c.why = "the command failed" + (c.actual ? ": " + c.output[c.actual - 1].text : std::string());
    if (!run_line && c.output.empty()) return {};
    return {std::move(c)};
}

}  // namespace blit

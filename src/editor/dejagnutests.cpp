#include "dejagnutests.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>
#include <set>
#include <utility>

#include "escapes.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// A build's folders whose Makefile makes a site.exp: each a test suite's.
constexpr const char* kFind = R"sh(for b in "$@"; do
find "$b" -maxdepth 5 \( -name CMakeFiles -o -name node_modules -o -name '.git' -o -name '*.dSYM' \) -prune -o -type f -name Makefile -exec grep -l '^site\.exp:' {} + 2>/dev/null | LC_ALL=C sort | while IFS= read -r m; do printf '%s\t%s\n' "${m%/*}" "${b##*/}"; done
done
true)sh";

// "blit-root" the sources' testsuite folder; for each tool, "blit-suite" its
// name and what makes it run; "blit-exp" each script, "blit-run" one that
// runs every source file beside it, "blit-ref" one that runs those of
// another folder; then the files that have directives. (The Makefile is
// asked for what it runs: GCC's lang_checks, Automake's DEJATOOL.)
// (A Mac's sh, bash 3.2, reads a case inside $( ) only with its patterns' both brackets.)
constexpr const char* kList = R"sh(command -v runtest >/dev/null 2>&1 || { echo blit-no-runtest; exit 1; }
out=$(make -s site.exp 2>&1); [ -f site.exp ] || { printf '%s\n' "$out" "error: make site.exp made none"; exit 1; }
src=$(awk '$1 == "set" && $2 == "srcdir" { v = $0; sub(/^set[ \t]+srcdir[ \t]+/, "", v); gsub(/"/, "", v); if (match(v, /\$\{?srcdir\}?/)) v = substr(v, 1, RSTART - 1) s substr(v, RSTART + RLENGTH); s = v } END { print s }' site.exp)
src=$(cd "${src:-.}" 2>/dev/null && pwd) || { echo "error: site.exp names no srcdir"; exit 1; }
[ -d "$src/testsuite" ] && src=$src/testsuite
echo "blit-root $src"
said=$(printf 'include Makefile\nblit-print:\n\t@echo "L $(lang_checks)"\n\t@echo "D $(DEJATOOL)"\n' | make -s -f - blit-print 2>/dev/null)
tools=$(printf '%s\n' "$said" | sed -n 's/^L //p' | tr ' ' '\n' | sed -n 's/^check-\(.*\)$/\1 check-\1/p')
if [ -z "$tools" ]; then
t=check; grep -q '^check-DEJAGNU' Makefile && t=check-DEJAGNU
tools=$(printf '%s\n' "$said" | sed -n 's/^D //p' | tr ' ' '\n' | sed -n "s/^\(..*\)\$/\1 $t/p")
[ -n "$tools" ] || tools=$(cd "$src" && for e in */*.exp; do [ -f "$e" ] && printf '%s\n' "$e"; done | sed 's/[./].*//' | grep -vx -e lib -e config | LC_ALL=C sort -u | sed "s/\$/ $t/")
fi
cd "$src" || exit 1
blit_files() { find "$@" -type f ! -name '*.exp' -exec grep -lE '[{][[:space:]]*dg-[a-z]' {} + 2>/dev/null; }
printf '%s\n' "$tools" | while read -r tool target; do
set --; for d in "$tool"*; do [ -d "$d" ] && set -- "$@" "$d"; done
[ $# -gt 0 ] || continue
echo "blit-suite $tool $target"
find "$@" -type f -name '*.exp' | sed 's/^/blit-exp /'
find "$@" -type f -name '*.exp' -exec grep -lE '(runtest|torture)' {} + | sed 's/^/blit-run /'
for d in "$@"; do find "$d" -type f; done | grep -v '\.exp$' | sed 's/^/blit-any /'
refs=$(find "$@" -type f -name '*.exp' -exec grep -oE '[$][{]?srcdir[}]?/[A-Za-z0-9_+.-]+(/[A-Za-z0-9_+.-]+)*' /dev/null {} + | sed 's/:[$][{]*srcdir[}]*\// /' | LC_ALL=C sort -u | while read -r e d; do
[ -d "$d" ] || d=${d%/*}
case "$d" in ("$tool"*|lib|lib/*|config|..*|*/..*) continue ;; esac
[ -d "$d" ] && printf '%s %s\n' "$e" "$d"; done)
[ -n "$refs" ] && printf '%s\n' "$refs" | sed 's/^/blit-ref /'
own=$(blit_files "$@")
if [ -z "$own" ]; then set -- .; blit_files "$@" | sed 's/^\.\///'; else printf '%s\n' "$own"; fi
for d in $(printf '%s\n' "$refs" | sed -n 's/^.* //p' | LC_ALL=C sort -u); do blit_files "$d"; done
done)sh";

// The log made shorter: a file's lines whole where one of its results is a
// failure, else its results alone (a full run's log is hundreds of MB).
constexpr const char* kShorter = R"awk(
function flush() { if (bad) printf "%s", buf; else printf "%s", short; buf = short = ""; bad = 0 }
/^\t\t=== .* tests ===/ || /^Running .*\.exp \.\.\./ { buf = buf tail; flush(); cur = tail = pend = ""; past = 0; print; next }
/^\t\t=== .* Summary/ { buf = buf tail; flush(); cur = tail = pend = ""; past = 0; over = 1; next }
over { next }
/^(PASS|FAIL|XPASS|XFAIL|KPASS|KFAIL|UNRESOLVED|UNSUPPORTED|UNTESTED): / {
if ($2 != cur) { buf = buf tail; flush(); cur = $2; buf = pend } else buf = buf tail pend
buf = buf $0 "\n"; short = short $0 "\n"; tail = pend = ""; past = 0
if ($1 ~ /^(FAIL|XPASS|KPASS|UNRESOLVED):/) bad = 1
next }
{ if (!past && /^(Executing on |testcase |Setting |spawn )/) past = 1
if (past) { if (length(pend) < 200000) pend = pend $0 "\n" } else if (length(tail) < 200000) tail = tail $0 "\n" }
END { buf = buf tail; flush() })awk";

// The source files a compiler's tests are written in.
bool source_file(std::string_view path) {
    const std::string_view leaf = path_base(path);
    const size_t dot = leaf.rfind('.');
    if (dot == std::string_view::npos || dot == 0) return false;
    static const std::set<std::string_view> kSources = {"c",   "C",   "cc",  "cpp", "cxx", "s",   "S",   "sx", "i", "ii", "f",   "F",   "f90", "F90", "f95", "F95", "f03", "F03",
                                                        "f08", "F08", "f18", "F18", "for", "FOR", "fpp", "m",  "M", "mm", "mod", "go",  "d",   "rs",  "adb", "ads", "a68", "cob", "cbl"};
    return kSources.contains(leaf.substr(dot + 1));
}

// "gcc.dg/../c-c++-common/x.c": c-c++-common/x.c.
std::string tidy(std::string_view path) {
    std::vector<std::string_view> parts;
    for (const std::string_view p : str_split(path, '/')) {
        if (p == ".." && !parts.empty() && parts.back() != "..") parts.pop_back();
        else if (p != "." && !(p.empty() && !parts.empty())) parts.push_back(p);
    }
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) out += (i ? "/" : "") + std::string(parts[i]);
    return out;
}

struct Target {
    std::string tool, make;
    std::vector<std::string> exps;  // (the scripts that run it, by their names)
};
Target target_of(const TestCase& t) {
    const std::vector<std::string_view> p = str_split(t.target, '\n');
    Target out;
    if (p.size() < 3) return out;
    out.tool = std::string(p[0]), out.make = std::string(p[1]);
    for (size_t i = 2; i < p.size(); ++i) out.exps.emplace_back(p[i]);
    return out;
}

std::vector<TestCase> dejagnu_list(std::string_view printed) {
    std::vector<TestCase> out;
    std::string root;
    struct Suite {
        std::string tool, make;
        std::vector<std::string> exps, whole, any;
        std::vector<std::pair<std::string, std::string>> refs;  // (script, folder)
        std::set<std::string> files;
    };
    std::vector<Suite> suites;
    for (std::string_view l : str_split(printed, '\n')) {
        if (l.ends_with('\r')) l.remove_suffix(1);
        if (l.starts_with("blit-root ")) root = std::string(l.substr(10));
        else if (l.starts_with("blit-suite ")) {
            const std::string_view r = l.substr(11);
            const size_t sp = r.find(' ');
            if (sp == std::string_view::npos) continue;
            suites.push_back({std::string(r.substr(0, sp)), std::string(r.substr(sp + 1)), {}, {}, {}, {}, {}});
        } else if (suites.empty() || l.empty()) {
            continue;
        } else if (l.starts_with("blit-exp ")) {
            suites.back().exps.emplace_back(l.substr(9));
        } else if (l.starts_with("blit-run ")) {
            suites.back().whole.emplace_back(l.substr(9));
        } else if (l.starts_with("blit-any ")) {
            suites.back().any.emplace_back(l.substr(9));
        } else if (l.starts_with("blit-ref ")) {
            const std::string_view r = l.substr(9);
            if (const size_t sp = r.find(' '); sp != std::string_view::npos) suites.back().refs.emplace_back(r.substr(0, sp), r.substr(sp + 1));
        } else if (source_file(l)) {
            suites.back().files.emplace(l);
        }
    }
    for (Suite& s : suites) {
        const std::ptrdiff_t from = static_cast<std::ptrdiff_t>(out.size());
        // Each folder's scripts: its own, and those that run another folder's files.
        std::map<std::string, std::vector<std::string>> by_dir;
        for (const std::string& e : s.exps) by_dir[std::string(path_dir(e))].push_back(e);
        for (const auto& [e, d] : s.refs)
            if (std::vector<std::string>& of = by_dir[d]; std::ranges::find(of, e) == of.end()) of.push_back(e);
        std::set<std::string> dirs;
        for (const std::string& e : s.whole) dirs.emplace(path_dir(e));
        for (const std::string& f : s.any)
            if (dirs.contains(std::string(path_dir(f))) && source_file(f)) s.files.insert(f);
        std::set<std::string> used;
        for (const std::string& f : s.files) {
            // (The nearest folder's, up from the file's; with none, every script of the tool's: libstdc++'s.)
            const std::vector<std::string>* by = nullptr;
            for (std::string d(path_dir(f)); !by && !d.empty(); d = std::string(path_dir(d)))
                if (const auto at = by_dir.find(d); at != by_dir.end()) by = &at->second;
            if (!by) by = &s.exps;
            if (by->empty()) continue;
            TestCase t;
            t.id = s.tool + " " + f;
            t.name = std::string(path_base(f));
            t.group = std::string(path_dir(f)) + (f.starts_with(s.tool) ? std::string() : " (" + s.tool + ")");
            t.source = root + "/" + f;
            t.target = s.tool + "\n" + s.make;
            for (const std::string& e : *by) {
                used.insert(e);
                t.target += "\n" + std::string(path_base(e));
            }
            out.push_back(std::move(t));
        }
        // (A script that no listed file is run by has its tests in itself.)
        for (const std::string& e : s.exps) {
            if (used.contains(e)) continue;
            TestCase t;
            t.id = s.tool + " " + e;
            t.name = std::string(path_base(e));
            t.group = std::string(path_dir(e));
            t.source = root + "/" + e;
            t.target = s.tool + "\n" + s.make + "\n" + t.name;
            out.push_back(std::move(t));
        }
        std::ranges::stable_sort(out.begin() + from, out.end(), {}, [](const TestCase& t) { return std::pair(std::string_view(t.group), std::string_view(t.name)); });
    }
    return out;
}

std::string dejagnu_run(const std::vector<const TestCase*>& tests, bool every, const std::string& report) {
    const std::string r = sh_word(report);
    // After each: the tool's log, wherever its Makefile has it written.
    auto log_of = [&](const std::string& tool) {
        return "; f=$(find . -name " + sh_word(tool + ".log") + " -newer " + r + ".from -exec ls -t {} + 2>/dev/null | head -1); [ -n \"$f\" ] && LC_ALL=C awk \"$shorter\" \"$f\" >> " + r;
    };
    std::string cmd = "shorter=" + sh_quote(kShorter) + "; : > " + r + "; : > " + r + ".from; sleep 0.1";
    struct Part {
        std::string tool, make;
        std::vector<std::pair<std::string, std::vector<std::string>>> by;  // (each script, and the files of its to run; none: all)
    };
    std::vector<Part> parts;
    for (const TestCase* t : tests) {
        const Target g = target_of(*t);
        auto at = std::ranges::find_if(parts, [&](const Part& p) { return p.tool == g.tool && p.make == g.make; });
        if (at == parts.end()) at = parts.insert(parts.end(), {g.tool, g.make, {}});
        if (every) continue;
        const std::string file = t->id.substr(std::min(t->id.size(), g.tool.size() + 1));
        for (const std::string& e : g.exps) {
            auto of = std::ranges::find(at->by, e, &std::pair<std::string, std::vector<std::string>>::first);
            if (of == at->by.end()) of = at->by.insert(at->by.end(), {e, {}});
            if (!file.ends_with(".exp")) of->second.push_back(file);
        }
    }
    for (const Part& p : parts) {
        if (every) {
            cmd += "; make -k -j\"$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 1)\" " + sh_word(p.make) + log_of(p.tool);
            continue;
        }
        // (As many files at once as a command's one argument can hold.)
        std::vector<std::string> flags(1);
        for (const auto& [e, files] : p.by) {
            for (size_t i = 0; i < std::max<size_t>(files.size(), 1);) {
                std::string of;
                for (; i < files.size() && of.size() < 50'000; ++i) of += (of.empty() ? "" : " ") + files[i];
                if (files.empty()) ++i;
                if (flags.back().size() + of.size() > 60'000) flags.emplace_back();
                flags.back() += (flags.back().empty() ? "" : " ") + e + (of.empty() ? std::string() : "='" + of + "'");
            }
        }
        for (std::string f : flags) {
            for (size_t at = 0; (at = f.find('$', at)) != std::string::npos; at += 2) f.insert(at, 1, '$');  // (make's)
            cmd += "; make " + sh_word(p.make) + " " + sh_word("RUNTESTFLAGS=" + f) + log_of(p.tool) + "; : > " + r + ".from; sleep 0.1";
        }
    }
    // (make says all went well whatever the tests did.)
    return cmd + "; rm -f " + r + ".from; [ -s " + r + " ] && ! grep -qE '^(FAIL|XPASS|KPASS|UNRESOLVED): ' " + r;
}

// "FAIL: gcc.dg/x.c  -O2  (test for excess errors)".
struct Result {
    std::string_view state, name, rest;
};
bool result_line(std::string_view l, Result* r) {
    const size_t colon = l.find(": ");
    if (colon == std::string_view::npos || colon > 11) return false;
    const std::string_view s = l.substr(0, colon);
    for (const std::string_view k : {"PASS", "FAIL", "XPASS", "XFAIL", "KPASS", "KFAIL", "UNRESOLVED", "UNSUPPORTED", "UNTESTED"}) {
        if (s != k) continue;
        r->state = s;
        const std::string_view after = str_trim_left(l.substr(colon + 2), " ");
        const size_t sp = after.find_first_of(" \t");
        r->name = after.substr(0, sp);
        r->rest = sp == std::string_view::npos ? std::string_view() : after.substr(sp);
        return true;
    }
    return false;
}
bool bad_state(std::string_view s) { return s == "FAIL" || s == "XPASS" || s == "KPASS" || s == "UNRESOLVED"; }

std::vector<TestOutcome> dejagnu_report(std::string_view text) {
    struct Of {
        std::string key;
        u32 passed = 0, failed = 0, skipped = 0;
        std::string log;
    };
    std::vector<Of> all;
    std::map<std::string, size_t, std::less<>> at;
    std::string tool, script;
    // What came since the last result: what that one says under it, and,
    // from the next command run on, what is the next one's.
    std::string under, next;
    bool past = false;
    size_t now = SIZE_MAX;
    auto ended = [&] {
        if (now != SIZE_MAX) all[now].log += under;
        under.clear(), next.clear();
        past = false;
    };
    for (size_t b = 0; b < text.size();) {
        const size_t nl = std::min(text.find('\n', b), text.size());
        std::string_view l = text.substr(b, nl - b);
        b = nl + 1;
        if (l.ends_with('\r')) l.remove_suffix(1);
        if (l.starts_with("\t\t=== ") && l.ends_with(" tests ===")) {
            ended();
            tool = std::string(l.substr(6, l.size() - 6 - 10));
            now = SIZE_MAX;
            continue;
        }
        if (l.starts_with("Running ") && l.ends_with(".exp ...")) {
            ended();
            script = std::string(l.substr(8, l.size() - 12));
            now = SIZE_MAX;
            continue;
        }
        Result r;
        if (!result_line(l, &r)) {
            past = past || l.starts_with("Executing on ") || l.starts_with("Setting ") || l.starts_with("spawn ");
            (past ? next : under) += std::string(l) + "\n";
            continue;
        }
        const std::string name = tidy(r.name);
        const std::string key = tool + " " + (source_file(name) ? name : script);
        auto f = at.find(key);
        if (f == at.end()) {
            f = at.emplace(key, all.size()).first;
            all.push_back({key, 0, 0, 0, {}});
        }
        const std::string of = std::exchange(next, {});
        ended();
        now = f->second;
        Of& o = all[now];
        o.log += of;
        o.log += std::string(l) + "\n";
        if (bad_state(r.state)) ++o.failed;
        else if (r.state == "UNSUPPORTED" || r.state == "UNTESTED") ++o.skipped;
        else ++o.passed;
    }
    ended();
    std::vector<TestOutcome> out;
    for (Of& o : all) {
        TestOutcome t;
        t.classname = o.key;
        t.name = std::string(path_base(o.key));
        t.result = o.failed ? TestCase::kFailed : o.passed ? TestCase::kPassed : TestCase::kSkipped;
        if (o.failed) {
            o.log = without_escapes(o.log);
            const std::vector<CheckFailure> c = dejagnu_checks(o.log, {}, {});
            if (!c.empty()) t.message = check_line(c[0]) + (c.size() > 1 ? " (+" + std::to_string(c.size() - 1) + " more)" : "");
            t.failure_output = std::move(o.log);
        }
        out.push_back(std::move(t));
    }
    return out;
}

// (A script's own tests are said by its whole path.)
int dejagnu_program(const TestCase& t, std::string_view named) {
    if (t.id == named) return 2;
    if (!named.ends_with(".exp") || !t.id.ends_with(".exp")) return 0;
    const size_t a = t.id.find(' '), b = named.find(' ');
    return a == b && a != std::string::npos && t.id.compare(0, a, named.substr(0, b)) == 0 && named.ends_with("/" + t.id.substr(a + 1)) ? 2 : 0;
}

std::string no_build(const TestCase&) { return {}; }
std::string no_built(const TestCase&, std::string_view, std::vector<std::string>*) { return {}; }

// A script that failed as a whole (a Tcl error in it), while its files are
// what is listed: it is one of the tests from then on.
bool dejagnu_unlisted(const std::vector<TestCase>& listed, const std::string& named, TestCase* add) {
    const size_t sp = named.find(' ');
    if (sp == std::string::npos || !named.ends_with(".exp")) return false;
    const std::string tool = named.substr(0, sp), path = named.substr(sp + 1), script(path_base(path));
    for (const TestCase& t : listed) {
        const Target g = target_of(t);
        const std::string rel = t.id.substr(std::min(t.id.size(), sp + 1));
        if (g.tool != tool || std::ranges::find(g.exps, script) == g.exps.end() || !t.source.ends_with(rel)) continue;
        const std::string root = t.source.substr(0, t.source.size() - rel.size());
        *add = t;
        add->source = path;
        add->id = tool + " " + (path.starts_with(root) ? path.substr(root.size()) : path);
        add->name = script;
        add->group = std::string(path_dir(add->id.substr(sp + 1)));
        add->target = g.tool + "\n" + g.make + "\n" + script;
        return true;
    }
    return false;
}

i64 dejagnu_mark(std::string_view source) {
    size_t at = source.find("dg-do");
    if (at == std::string_view::npos) at = source.find("{ dg-");
    return at == std::string_view::npos ? -1 : std::ranges::count(source.substr(0, at), '\n');
}
std::vector<std::pair<u32, std::string>> dejagnu_defs(std::string_view text) { return {{static_cast<u32>(std::max<i64>(0, dejagnu_mark(text))), std::string()}}; }
bool dejagnu_defined(const TestCase& t, const std::string& path, std::string_view) { return t.source == path; }

// ---------------------------------------------------------------- directives

// A word of Tcl's: its value, as Tcl would have it.
struct Word {
    std::string value;
    bool braced = false;
};
std::vector<Word> tcl_words(std::string_view s) {
    std::vector<Word> out;
    for (size_t i = 0; i < s.size();) {
        if (s[i] == ' ' || s[i] == '\t') {
            ++i;
            continue;
        }
        Word w;
        if (s[i] == '{') {
            int depth = 0;
            size_t e = i;
            for (; e < s.size(); ++e) {
                if (s[e] == '\\') ++e;
                else if (s[e] == '{') ++depth;
                else if (s[e] == '}' && --depth == 0) break;
            }
            w.value = std::string(s.substr(i + 1, std::min(e, s.size()) - i - 1));
            w.braced = true;
            i = e + 1;
        } else {
            const bool quoted = s[i] == '"';
            for (i += quoted; i < s.size(); ++i) {
                if (quoted ? s[i] == '"' : s[i] == ' ' || s[i] == '\t') break;
                if (s[i] != '\\' || i + 1 >= s.size()) {
                    w.value += s[i];
                    continue;
                }
                const char c = s[++i];
                w.value += c == 't' ? '\t' : c == 'n' ? '\n' : c == 'r' ? '\r' : c == 'v' ? '\v' : c == 'f' ? '\f' : c;
            }
            i += quoted;
        }
        out.push_back(std::move(w));
    }
    return out;
}

// A pattern as GCC's scripts print it in a result's name (make_pattern_printable).
std::string printable(std::string_view p) {
    std::string out;
    for (const char c : p) out += c == '\t' ? "\\t" : c == '\n' ? "\\n" : c == '\r' ? "\\r" : c == '\\' ? "\\\\" : std::string(1, c);
    return out;
}

// A directive of a test file: "{ dg-NAME words... }", and in a dg-final the
// command it runs ("scan-assembler" ...).
struct Directive {
    u32 line = 0;  // (from 1)
    std::string name;
    std::vector<Word> words;
    u32 about = 0;  // (dg-error's kind: the line it is about)
};
std::vector<Directive> directives(std::string_view source) {
    std::vector<Directive> out;
    std::map<std::string, u32> named;  // ({ dg-line NAME })
    u32 line = 0;
    for (std::string_view l : str_split(source, '\n')) {
        ++line;
        for (size_t at = 0; (at = l.find("dg-", at)) != std::string_view::npos; at += 3) {
            const size_t open = l.find_last_not_of(" \t", at ? at - 1 : 0);
            if (!at || open == std::string_view::npos || l[open] != '{') continue;
            std::vector<Word> outer = tcl_words(l.substr(open));
            if (outer.empty()) continue;
            Directive d;
            d.line = line;
            d.words = tcl_words(outer[0].value);
            if (d.words.empty()) continue;
            d.name = d.words[0].value;
            d.words.erase(d.words.begin());
            if (d.name == "dg-line" && !d.words.empty()) named[d.words[0].value] = line;
            if (d.name == "dg-final" && !d.words.empty()) {
                d.words = tcl_words(d.words[0].value);
                if (d.words.empty()) continue;
                d.name = d.words[0].value;
                d.words.erase(d.words.begin());
            }
            out.push_back(std::move(d));
        }
    }
    for (Directive& d : out) {
        d.about = d.line;
        if (d.words.size() < 4) continue;
        const std::string& where = d.words[3].value;
        if (where.starts_with('.')) d.about = static_cast<u32>(std::max(0L, static_cast<long>(d.line) + std::strtol(where.c_str() + 1, nullptr, 10)));
        else if (const auto n = named.find(where); n != named.end()) d.about = n->second;
        else if (!where.empty() && std::isdigit(static_cast<unsigned char>(where[0]))) d.about = static_cast<u32>(std::strtoul(where.c_str(), nullptr, 10));
    }
    return out;
}

// Whether a scan's command is of a compiler's dump, and which kind's letter
// its files' names have ("x.c.273t.optimized": t).
char dump_letter(std::string_view scan) {
    if (scan.starts_with("scan-tree-dump") || scan.starts_with("scan-ltrans-tree-dump")) return 't';
    if (scan.starts_with("scan-rtl-dump") || scan.starts_with("scan-ltrans-rtl-dump")) return 'r';
    if (scan.starts_with("scan-ipa-dump") || scan.starts_with("scan-ltrans-ipa-dump") || scan.starts_with("scan-wpa-ipa-dump")) return 'i';
    if (scan.starts_with("scan-lang-dump")) return 'l';
    return 0;
}

// "PATH:LINE[:COL]: MESSAGE": the message's line, where it is of that file.
bool message_at(std::string_view l, std::string_view leaf, u32* line, std::string_view* message) {
    const size_t at = l.find(std::string(leaf) + ":");
    if (at == std::string_view::npos || (at && l[at - 1] != '/') || leaf.empty()) return false;
    size_t i = at + leaf.size() + 1;
    const size_t from = i;
    while (i < l.size() && std::isdigit(static_cast<unsigned char>(l[i]))) ++i;
    if (i == from) return false;
    *line = static_cast<u32>(std::strtoul(std::string(l.substr(from, i - from)).c_str(), nullptr, 10));
    const size_t text = l.find(": ", i);
    *message = text == std::string_view::npos ? std::string_view() : l.substr(text + 2);
    return true;
}

// The number in "(test for errors, line 12)", " at line 13".
u32 number_after(std::string_view s, std::string_view word) {
    const size_t at = s.find(word);
    return at == std::string_view::npos ? 0 : static_cast<u32>(std::strtoul(std::string(s.substr(at + word.size(), 10)).c_str(), nullptr, 10));
}

std::vector<CheckLine> numbered(const std::vector<std::string_view>& lines) {
    std::vector<CheckLine> out;
    for (const std::string_view l : lines) out.push_back({static_cast<u32>(out.size() + 1), std::string(l)});
    while (!out.empty() && out.back().text.empty()) out.pop_back();
    return out;
}

// The body check-function-bodies wants of a function: the comment's lines
// from its label on, their prefix taken off; *line: the label's (from 1).
std::string body_wanted(std::string_view source, std::string_view function, u32* line) {
    const std::vector<std::string_view> lines = str_split(source, '\n');
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string_view t = str_trim(lines[i]);
        const size_t sp = t.find_first_of(" \t");
        if (sp == std::string_view::npos || str_trim(t.substr(sp)) != std::string(function) + ":") continue;
        const std::string prefix(t.substr(0, sp));
        *line = static_cast<u32>(i + 1);
        std::string out;
        for (size_t k = i + 1; k < lines.size(); ++k) {
            const std::string_view l = str_trim_left(lines[k], " \t");
            if (!l.starts_with(prefix) || l.starts_with("*/")) break;
            out += (out.empty() ? "" : "\n") + std::string(str_trim_right(l.substr(prefix.size())));
        }
        return out;
    }
    return {};
}

// The first line of a function's code that is not what its body wants.
u32 body_differs(const std::vector<CheckLine>& output, std::string_view function, std::string_view wanted) {
    size_t at = 0;
    for (size_t i = 0; i < output.size(); ++i)
        if (output[i].text == std::string(function) + ":") {
            at = i + 1;
            break;
        }
    const std::vector<std::string_view> want = str_split(wanted, '\n');
    size_t w = 0;
    for (size_t i = at; i < output.size(); ++i) {
        const std::string_view l = str_trim(output[i].text);
        while (w < want.size() && str_trim(want[w]).empty()) ++w;
        // (The assembler's own directives and local labels are not the body's, but where it has them.)
        if (l.empty() || (l.starts_with('.') && !(w < want.size() && str_trim(want[w]).starts_with('.')))) continue;
        if (w == want.size()) return output[i].number;
        const std::string_view p = str_trim(want[w]);
        if (p == "...") return output[i].number;
        std::string both(l), pat(p);
        for (std::string* s : {&both, &pat}) std::ranges::replace(*s, '\t', ' ');
        if (pattern_in("^" + pat + "$", both) != 1) return output[i].number;
        ++w;
    }
    return output.empty() ? 0 : output.back().number;
}

// Where a scan's pattern is in what it scanned, or the line nearest to it.
u32 scan_line(const CheckFailure& c, std::string_view pattern) {
    for (const CheckLine& l : c.output)
        if (pattern_in(pattern, l.text) == 1) return l.number;
    const int i = nearest_line(c.output, pattern);
    return i < 0 ? 0 : c.output[static_cast<size_t>(i)].number;
}

std::vector<CheckFailure> of_test(const TestCase& t, std::string_view source) { return dejagnu_checks(t.failure_output, t.source, source); }

// (The files scanned are gone once a test ends: made again, by the command
// the log has, in a folder of its own.)
std::string dejagnu_again(const TestCase&, const CheckFailure& c) {
    if (c.command.empty() || c.output_name.empty()) return {};
    return "d=$(mktemp -d) && cd \"$d\" && { " + c.command + "\n} >blit-said 2>&1; for f in " + c.output_name + " *.s blit-said; do [ -f \"$f\" ] && { echo \"blit-file $f\"; cat \"$f\"; break; }; done; cd / && rm -rf \"$d\"";
}

void dejagnu_fill(const TestCase&, std::string_view printed, CheckFailure* c) {
    if (!printed.starts_with("blit-file ")) return;
    const size_t nl = printed.find('\n');
    const std::string_view name = str_trim(printed.substr(10, nl == std::string_view::npos ? nl : nl - 10));
    const std::string_view text = nl == std::string_view::npos ? std::string_view() : printed.substr(nl + 1);
    c->partial = false;
    if (name == "blit-said") {
        c->output_name = "What the compiler said";
        c->output = numbered(str_split(text, '\n'));
        c->actual = 0;
        return;
    }
    c->output_name = std::string(name);
    c->output = numbered(str_split(text, '\n'));
    if (c->check.starts_with("check-function-bodies ")) c->actual = body_differs(c->output, std::string_view(c->check).substr(22), c->expected);
    else c->actual = scan_line(*c, c->expected);
}

}  // namespace

const char* dejagnu_test_list() { return kList; }

const TestAdapter& dejagnu_adapter() {
    static const SuiteKind suite = {kFind, of_test, dejagnu_again, dejagnu_fill, dejagnu_mark, dejagnu_unlisted};
    static const TestAdapter a = {"", {}, dejagnu_list, dejagnu_run, dejagnu_report, dejagnu_program, no_build, no_built, dejagnu_defs, dejagnu_defined, &suite};
    return a;
}

std::vector<CheckFailure> dejagnu_checks(std::string_view log, const std::string& path, std::string_view source) {
    std::vector<CheckFailure> out;
    std::vector<std::pair<std::string, size_t>> seen;  // (a failure's key: its directive and what it said)
    const std::vector<std::string_view> lines = str_split(log, '\n');
    const std::vector<Directive> all = directives(source);
    const u32 how = source.empty() ? 0 : static_cast<u32>(std::max<i64>(0, dejagnu_mark(source))) + 1;
    std::string command, found;
    std::vector<std::string_view> said, printed;  // (what the compiler said, and what came since the last result)
    bool compiling = false;
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string_view l = lines[i];
        Result r;
        if (!result_line(l, &r)) {
            if (l.starts_with("Executing on ")) {
                std::string_view cmd = l.substr(std::min(l.find(": ") + 2, l.size()));
                if (const size_t t = cmd.rfind("(timeout = "); t != std::string_view::npos) cmd = cmd.substr(0, t);
                // (Another program compiled by the way, to know what the compiler can do, is not the test's.)
                const std::string_view leaf = path_base(path);
                compiling = leaf.empty() || cmd.find("/" + std::string(leaf)) != std::string_view::npos;
                if (compiling) command = std::string(str_trim(cmd)), said.clear();
                printed.clear();
            } else if (!l.starts_with("spawn ") && !l.starts_with("Setting ") && !l.starts_with("Execution timeout is")) {
                if (l.find(" found ") != std::string_view::npos && l.ends_with(" times")) found = std::string(l.substr(l.rfind(" found ") + 1));
                printed.push_back(l);
                if (compiling && !l.starts_with("compiler exited with status")) said.push_back(l);
            }
            continue;
        }
        const std::vector<std::string_view> before = std::exchange(printed, {});
        const std::string times = std::exchange(found, {});
        compiling = false;
        if (!bad_state(r.state)) continue;
        CheckFailure c;
        c.path = path;
        const std::string rest(str_trim(r.rest));
        // The run's options are what is before what was tested.
        size_t what = rest.size();
        static constexpr std::string_view kWhat[] = {"(test for ", "(internal compiler error", "execution test", "output pattern test", "check-function-bodies", "scan-", "object-size", "compilation", "(prune", "at line "};
        for (const std::string_view k : kWhat) what = std::min(what, rest.starts_with(k) ? 0 : std::min(rest.find(" " + std::string(k)), rest.size()));
        std::string runs = std::string(str_trim(std::string_view(rest).substr(0, what)));
        const std::string test = std::string(str_trim(std::string_view(rest).substr(what)));
        c.check = test.empty() ? std::string(r.state) : test;
        c.line = how;
        const Directive* d = nullptr;
        const std::string leaf(path_base(r.name));
        if (const u32 about = number_after(test, ", line "); about && test.find("(test for ") != std::string::npos) {
            // { dg-error }, { dg-warning } and the like: nothing said at the line, or what must not be.
            const u32 at = number_after(test, "at line ");
            const bool bogus = test.find("bogus") != std::string::npos, error = test.find("for errors") != std::string::npos;
            for (const Directive& x : all) {
                const bool kind = bogus ? x.name == "dg-bogus" : error ? x.name == "dg-error" || x.name == "dg-message" : x.name == "dg-warning" || x.name == "dg-message" || x.name == "dg-note";
                if (!kind || x.about != about || (at && x.line != at)) continue;
                const std::string comment = x.words.size() > 1 ? x.words[1].value : std::string();
                if (!d || (!comment.empty() && runs.ends_with(comment))) d = &x;
            }
            c.check = d ? d->name : bogus ? "dg-bogus" : error ? "dg-error" : "dg-warning";
            c.line = d ? d->line : about;
            c.unwanted = bogus;
            if (d && !d->words.empty()) {
                c.expected = d->words[0].value;
                if (const std::string& comment = d->words.size() > 1 ? d->words[1].value : std::string(); !comment.empty() && runs.ends_with(comment)) runs = std::string(str_trim(std::string_view(runs).substr(0, runs.size() - comment.size())));
            }
            c.output_name = "What the compiler said";
            c.output = numbered(said);
            for (const CheckLine& x : c.output) {
                u32 n = 0;
                std::string_view m;
                if (message_at(x.text, leaf, &n, &m) && n == about && (!c.actual || (m.starts_with("error") || m.starts_with("warning")))) {
                    c.actual = x.number;
                    if (m.starts_with("error") || m.starts_with("warning")) break;
                }
            }
            c.why = bogus ? "it said this of line " + std::to_string(about) : c.actual ? "it said something else of line " + std::to_string(about) : "it said nothing of line " + std::to_string(about);
        } else if (test.starts_with("(test for excess errors)") || test.starts_with("(internal compiler error")) {
            c.check = test.starts_with("(i") ? "internal compiler error" : "excess errors";
            c.why = test.starts_with("(i") ? "the compiler crashed" : "it said what the test does not ask for";
            c.expected = test.starts_with("(i") ? "no crash" : "no such message", c.in_words = true;
            c.output_name = "What the compiler said";
            c.output = numbered(said);
            // (The first is on the lines after the result.)
            std::string first;
            for (size_t k = i + 1; k < lines.size() && first.empty(); ++k) {
                if (lines[k] == "Excess errors:") continue;
                Result x;
                if (k > i + 2 || result_line(lines[k], &x)) break;
                first = std::string(lines[k]);
            }
            for (const CheckLine& x : c.output)
                if (!first.empty() && x.text == first && !c.actual) c.actual = x.number;
            if (!c.actual)
                for (const CheckLine& x : c.output)
                    if (x.text.find("error") != std::string::npos && !c.actual) c.actual = x.number;
            u32 n = 0;
            std::string_view m;
            if (message_at(first.empty() && c.actual ? std::string_view(c.output[c.actual - 1].text) : std::string_view(first), leaf, &n, &m)) c.line = n;
        } else if (test.starts_with("output pattern test")) {
            for (const Directive& x : all)
                if (x.name == "dg-output" && !x.words.empty()) {
                    if (!d) d = &x;
                    c.expected += x.words[0].value;
                }
            c.check = "dg-output";
            c.why = "the program printed something else";
            if (d) c.line = d->line;
            c.output_name = "What the program printed";
            std::vector<std::string_view> got;
            std::string should;
            // ("Output was:" and "Should match:" on lines after it, or all in the result's line, as DejaGnu before 1.6 has it.)
            if (const size_t is = test.find(", is "), match = test.find(", should match "); is != std::string::npos && match != std::string::npos && match > is) {
                got = str_split(std::string_view(test).substr(is + 5, match - is - 5), '\n');
                should = test.substr(match + 15);
                c.output = numbered(got);
            } else {
                size_t k = i + 1;
                if (k < lines.size() && lines[k].starts_with("Output was:")) {
                    for (++k; k < lines.size() && !lines[k].starts_with("Should match:"); ++k) got.push_back(lines[k]);
                    Result x;
                    for (++k; k < lines.size() && !lines[k].empty() && !result_line(lines[k], &x) && !lines[k].starts_with("Executing on "); ++k) should += (should.empty() ? "" : "\n") + std::string(lines[k]);
                }
                c.output = numbered(got);
            }
            if (c.expected.empty()) c.expected = should;
            // (The first line that is not as asked.)
            const std::vector<std::string_view> want = str_split(c.expected, '\n');
            for (size_t k = 0; k < c.output.size() && !c.actual; ++k)
                if (k >= want.size() || pattern_in(want[k], c.output[k].text) != 1) c.actual = c.output[k].number;
            if (!c.actual && !c.output.empty()) c.actual = c.output.back().number;
        } else if (test.starts_with("execution test")) {
            c.check = "execution test";
            c.expected = "exit status 0", c.in_words = true;
            c.why = "the program failed";
            c.output_name = "What the program printed";
            c.output = numbered(before);
            if (!c.output.empty()) c.actual = c.output.back().number;
        } else if (test.starts_with("check-function-bodies ")) {
            const std::string function = test.substr(22);
            u32 at = 0;
            c.expected = body_wanted(source, function, &at);
            if (at) c.line = at;
            c.why = "the function's code is not that";
            c.command = command;
            c.partial = true;
            std::vector<std::string_view> got;
            bool in = false;
            std::string should;
            for (const std::string_view x : before) {
                if (x.starts_with("compared against output")) in = true;
                else if (in) got.push_back(x);
                else if (x.starts_with("\\t") || x.starts_with("\t")) should += (should.empty() ? "" : "\n") + std::string(x.starts_with("\\t") ? "\t" + std::string(x.substr(2)) : std::string(x));
            }
            if (c.expected.empty()) c.expected = should;
            c.output = numbered(got);
            c.actual = body_differs(c.output, function, c.expected);
        } else if (test.starts_with("scan-")) {
            const std::string scan = test.substr(0, test.find(' '));
            for (const Directive& x : all) {
                if (x.name != scan || x.words.empty()) continue;
                const std::string shown = printable(x.words[0].value);
                bool same = test.find(shown) != std::string::npos;
                for (size_t w = 1; w < x.words.size() && same; ++w)  // (the dump, how many times)
                    if (!x.words[w].braced && !x.words[w].value.empty()) same = test.find(" " + x.words[w].value) != std::string::npos;
                if (same && (!d || shown.size() > printable(d->words[0].value).size())) d = &x;
            }
            c.check = scan;
            c.unwanted = scan.ends_with("-not");
            std::string_view args = std::string_view(test).substr(std::min(scan.size() + 1, test.size()));
            const char letter = dump_letter(scan);
            std::string dump;
            if (letter) {
                dump = std::string(args.substr(0, args.find(' ')));
                args = args.substr(std::min(dump.size() + 1, args.size()));
                c.check += " " + dump;
            }
            std::string count;
            if (d) {
                c.line = d->line;
                c.expected = d->words[0].value;
                if (scan.ends_with("-times") && d->words.size() > 1) count = d->words[1].value;
            } else {
                if (scan.ends_with("-times")) count = std::string(args.substr(args.rfind(' ') + 1)), args = args.substr(0, std::min(args.rfind(' '), args.size()));
                c.expected = std::string(str_trim(args, "\""));
            }
            c.why = r.state == "UNRESOLVED"  ? "there was nothing to scan"
                    : r.state == "XPASS"     ? "it is there, and is marked xfail"
                    : c.unwanted             ? "it is there, and must not be"
                    : scan.ends_with("-times") ? (times.empty() ? "it is not there " + count + " times" : times + ", " + count + " wanted")
                                             : "it is not there";
            c.command = command;
            c.partial = true;
            // (The file it scans, among those the command makes.)
            if (letter) {
                c.output_name = "*.[0-9][0-9][0-9]" + std::string(1, letter) + "." + dump;
            } else {
                const size_t o = command.rfind(" -o ");
                const std::string made = o == std::string::npos ? std::string() : command.substr(o + 4, command.find(' ', o + 4) - o - 4);
                c.output_name = made.ends_with(".s") ? made : "*.s";
            }
        } else {
            if (test.empty()) c.check = std::string(str_trim(r.state)) + " " + std::string(r.name), c.expected = {}, runs.clear();
            if (test.empty() && !rest.empty()) c.check = rest;
            c.why = r.state == "UNRESOLVED" ? "it could not be decided" : r.state == "FAIL" ? "it failed" : "it passed, and is marked as one that fails";
            const bool compiled = test.starts_with("compilation failed");
            if (compiled) c.expected = "a program", c.in_words = true, c.why = "it could not be compiled";
            c.output_name = compiled ? "What the compiler said" : "The log";
            c.output = numbered(compiled ? said : before);
            for (const CheckLine& x : c.output)
                if (compiled && !c.actual && x.text.find("error") != std::string::npos) c.actual = x.number;
        }
        if (c.check.starts_with("check-function-bodies") && c.output_name.empty()) {
            const size_t o = command.rfind(" -o ");
            c.output_name = o == std::string::npos ? "*.s" : command.substr(o + 4, command.find(' ', o + 4) - o - 4);
        }
        // The same directive's in another run: that run named beside the first.
        const std::string key = std::to_string(c.line) + "\n" + c.check + "\n" + c.expected;
        const auto was = std::ranges::find(seen, key, &std::pair<std::string, size_t>::first);
        if (was != seen.end()) {
            std::string& of = out[was->second].runs;
            if (!runs.empty() && (", " + of + ",").find(", " + runs + ",") == std::string::npos) of += (of.empty() ? "" : ", ") + runs;
            continue;
        }
        c.runs = runs;
        seen.emplace_back(key, out.size());
        out.push_back(std::move(c));
    }
    return out;
}

}  // namespace blit

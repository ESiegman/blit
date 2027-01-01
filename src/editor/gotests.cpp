#include "gotests.hpp"

#include <algorithm>
#include <cctype>

#include "buildscan.hpp"
#include "fnv.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// (Every package of the module; of each module of a workspace, whose own
// folder may be no module: `./...` there is none of theirs. A folder's
// name may have spaces, and a * or a [.)
#define BLIT_GO_PACKAGES "IFS='\n'; set -f; if [ -f go.work ]; then set -- $(go list -m -f '{{.Dir}}/...'); else set -- ./...; fi; "

// The names Go takes for tests: "Test", "Example" or "Fuzz", then nothing or a letter that is not small.
bool test_name(std::string_view s) {
    for (const std::string_view w : {"Test", "Example", "Fuzz"}) {
        if (!s.starts_with(w)) continue;
        const std::string_view rest = s.substr(w.size());
        return (rest.empty() || !std::islower(static_cast<unsigned char>(rest[0]))) &&
               std::ranges::all_of(rest, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || (c & 0x80); });
    }
    return false;
}

std::vector<TestCase> go_list(std::string_view printed) {
    std::vector<TestCase> out;
    std::vector<std::pair<std::string_view, std::string_view>> packages;  // (its path, its folder)
    std::vector<std::string_view> names;                                  // (they come before the line of the package they are in)
    for (std::string_view l : str_split(printed, '\n')) {
        if (l.ends_with('\r')) l.remove_suffix(1);
        std::string_view package;
        bool failed = false;
        if (l.starts_with("blit-package ")) {
            l.remove_prefix(13);
            if (const size_t sp = l.find(' '); sp != std::string_view::npos) packages.emplace_back(l.substr(0, sp), l.substr(sp + 1));
        } else if (test_name(l)) {
            names.push_back(l);
        } else if (go_package_ended(l, &package, &failed)) {
            for (const std::string_view name : names) {
                TestCase t;
                t.runner = TestCase::kHdl;
                t.name = std::string(name);
                t.group = t.target = std::string(package);
                t.id = t.group + "." + t.name;
                const auto p = std::ranges::find(packages, package, [](const auto& x) { return x.first; });
                if (p != packages.end()) t.home = std::string(p->second);
                // (The arguments its program, once built, runs it alone by.)
                t.command = {t.home + "/" + std::string(package.substr(package.rfind('/') + 1)) + ".test", "-test.run=^" + t.name + "$", "-test.v"};
                out.push_back(std::move(t));
            }
            names.clear();
        }
    }
    return out;
}

std::string go_run(const std::vector<const TestCase*>& tests, bool every, const std::string& report) {
    std::vector<std::string> parts;
    // (Run now, not said again from the last time: -count=1.)
    if (every) {
        parts.push_back("( " BLIT_GO_PACKAGES "go test -v -count=1 \"$@\" )");
    } else {
        std::vector<std::string_view> seen;
        for (const TestCase* t : tests) {
            if (std::ranges::find(seen, t->target) != seen.end()) continue;
            seen.push_back(t->target);
            std::string names;
            for (const TestCase* o : tests)
                if (o->target == t->target) names += (names.empty() ? "" : "|") + o->name;
            parts.push_back("go test -v -count=1 -run " + sh_quote("^(" + names + ")$") + " " + sh_word(t->target));
        }
    }
    // (To the terminal and to the report both, and how it ended kept past the pipe.)
    std::string cmd = "rc=" + sh_quote(report + ".rc") + "; { r=0; ";
    for (const std::string& p : parts) cmd += p + " || r=$?; ";
    return cmd + "echo $r > \"$rc\"; } 2>&1 | tee " + sh_quote(report) + "; r=$(cat \"$rc\"); rm -f \"$rc\"; exit \"${r:-1}\"";
}

int go_program(const TestCase& t, std::string_view named) { return t.target == named ? 2 : 0; }

// Its package's test program, with nothing optimised away, in the folder of
// Go's own build cache: the same one each time, so that it is written anew
// only when it changed.
std::string go_build(const TestCase& t) {
    const std::string name = t.command.empty() ? std::string("go.test") : t.command[0].substr(t.command[0].rfind('/') + 1);
    return "d=\"$(go env GOCACHE)/blit-tests/" + std::to_string(fnv1a(t.home + "\n" + t.target)) + "\" && mkdir -p \"$d\" && go test -c -gcflags='all=-N -l' -o \"$d\"/" + sh_word(name) + " " + sh_word(t.target) +
           " && echo \"blit-program $d\"/" + sh_word(name);
}

std::string go_built(const TestCase&, std::string_view printed, std::vector<std::string>*) {
    for (const std::string_view l : str_split(printed, '\n'))
        if (l.starts_with("blit-program ")) return std::string(l.substr(13));
    return {};
}

bool go_defined(const TestCase& t, const std::string& path, std::string_view def) {
    const size_t slash = path.rfind('/');
    return !t.home.empty() && t.name == def && slash != std::string::npos && std::string_view(path).substr(0, slash) == t.home;
}

}  // namespace

std::vector<std::pair<u32, std::string>> find_go_tests(std::string_view text) {
    std::vector<std::pair<u32, std::string>> out;
    u32 line = 0;
    bool comment = false, raw = false;  // (in a /* */, in a `string`: gofmt leaves what is in them at the line's start)
    for (const std::string_view l : str_split(text, '\n')) {
        if (!comment && !raw && l.starts_with("func ")) {
            const std::string_view rest = str_trim_left(l.substr(5));
            const std::string_view name = rest.substr(0, rest.find_first_of("( \t"));
            // (TestMain runs the others.)
            const std::string_view after = str_trim_left(rest.substr(name.size()));
            const bool takes = name.starts_with("Example") ? after.starts_with("()") : after.starts_with('(') && after.find(name.starts_with("Fuzz") ? "testing.F" : "testing.T") != std::string_view::npos;
            if (test_name(name) && takes) out.emplace_back(line, std::string(name));
        }
        for (size_t i = 0; i < l.size(); ++i) {
            if (comment) {
                if (l[i] == '*' && i + 1 < l.size() && l[i + 1] == '/') comment = false, ++i;
            } else if (raw) {
                raw = l[i] != '`';
            } else if (l[i] == '"' || l[i] == '\'') {
                const char q = l[i];
                for (++i; i < l.size() && l[i] != q; ++i)
                    if (l[i] == '\\') ++i;
            } else if (l[i] == '`') {
                raw = true;
            } else if (l[i] == '/' && i + 1 < l.size()) {
                if (l[i + 1] == '/') break;
                if (l[i + 1] == '*') comment = true, ++i;
            }
        }
        ++line;
    }
    return out;
}

TestClass go_class_around(std::string_view text, u32 line) {
    TestClass out;
    const std::vector<std::string_view> lines = str_split(text, '\n');
    const auto word = [](std::string_view s) {
        size_t n = 0;
        while (n < s.size() && (std::isalnum(static_cast<unsigned char>(s[n])) || s[n] == '_' || (s[n] & 0x80))) ++n;
        return s.substr(0, n);
    };
    std::string_view type;
    for (size_t i = 0; i < lines.size() && i <= line; ++i) {
        const std::string_view l = lines[i];
        if (l.starts_with("type ")) {
            type = word(str_trim_left(l.substr(5)));
        } else if (l.starts_with("func ")) {  // ("func (s *CartSuite) TestAdds() {")
            const std::string_view rest = str_trim_left(l.substr(5));
            std::string_view its = rest.starts_with('(') ? rest.substr(1, rest.find(')') - 1) : std::string_view{};
            if (const size_t sp = its.find_last_of(" *"); sp != std::string_view::npos) its.remove_prefix(sp + 1);
            type = word(its);
        }
    }
    if (type.empty()) return out;
    const std::vector<std::pair<u32, std::string>> defs = find_go_tests(text);
    for (size_t i = 0; i < lines.size(); ++i) {
        const size_t run = lines[i].find("suite.Run(");
        if (run == std::string_view::npos || lines[i].substr(0, run).find("//") != std::string_view::npos) continue;
        const std::string_view given = lines[i].substr(run);
        bool is = false;  // (new(CartSuite), &CartSuite{})
        for (size_t at = 0; !is && (at = given.find(type, at)) != std::string_view::npos; at += type.size()) is = word(given.substr(at)) == type && (given[at - 1] == '(' || given[at - 1] == '&');
        if (!is) continue;
        const auto after = std::ranges::find_if(defs, [&](const auto& d) { return d.first > i; });
        if (after != defs.begin()) out.lines.push_back(std::prev(after)->first);
    }
    if (!out.lines.empty()) out.name = std::string(type);
    return out;
}

std::vector<TestOutcome> parse_go_test_output(std::string_view text) {
    // The same reading as the output's as it comes, then what each printed:
    // the lines from its "=== RUN" to another's, its subtests' too.
    BuildScan scan("/");
    scan.feed(text);
    scan.finish();
    std::vector<TestOutcome> out;
    std::unordered_map<std::string, size_t> at;
    for (const BuildScan::TestResult& r : scan.test_results()) {
        if (r.framework != "Go") continue;
        TestOutcome o;
        o.name = r.name, o.classname = r.program;
        o.result = static_cast<TestCase::Result>(r.result);
        o.message = r.message;
        o.seconds = r.seconds;
        at[r.program + "\n" + r.name] = out.size();
        out.push_back(std::move(o));
    }
    std::unordered_map<std::string, std::string> said;  // (of the package being read)
    std::string* now = nullptr;
    const std::string plain = without_escapes(text, true);
    for (const std::string_view l : str_split(plain, '\n')) {
        std::string_view name;
        u8 result = 0;
        double seconds = 0;
        bool failed = false;
        if (go_package_ended(l, &name, &failed)) {
            for (auto& [test, its] : said)
                if (const auto o = at.find(std::string(name) + "\n" + test); o != at.end()) {
                    while (its.ends_with('\n')) its.pop_back();
                    out[o->second].failure_text = out[o->second].failure_output = std::move(its);
                }
            said.clear();
            now = nullptr;
            continue;
        }
        if (l.starts_with("=== ")) {
            const size_t sp = l.find(' ', 4);
            name = sp == std::string_view::npos ? std::string_view{} : str_trim(l.substr(sp), " ");
            if (test_name(name.substr(0, name.find('/')))) now = &said[std::string(name.substr(0, name.find('/')))];
            continue;
        }
        if (go_test_ended(l, &name, &result, &seconds)) {
            now = &said[std::string(name.substr(0, name.find('/')))];
            if (name.find('/') == std::string_view::npos) continue;  // (its own is the outcome; a subtest's is said)
        }
        if (l == "PASS" || l == "FAIL") now = nullptr;
        if (now && now->size() < (64u << 10)) *now += std::string(l) + "\n";
    }
    for (TestOutcome& o : out)
        if (o.result != TestCase::kFailed) o.failure_text.clear(), o.failure_output.clear();
    return out;
}

const char* go_test_list() {
    return BLIT_GO_PACKAGES "go list -f 'blit-package {{.ImportPath}} {{.Dir}}' \"$@\"; go test -vet=off -list '^(Test|Example|Fuzz)' \"$@\"";
}

const TestAdapter& go_test_adapter() {
    // (Go stops its goroutines with a signal, SIGURG, which lldb stops at each time: not in the debugger.)
    static const TestAdapter a = {.extension = "_test.go",
                                  .programs = {"go"},
                                  .list = go_list,
                                  .run = go_run,
                                  .report = parse_go_test_output,
                                  .program = go_program,
                                  .build = go_build,
                                  .built = go_built,
                                  .defs = find_go_tests,
                                  .defined = go_defined,
                                  .debug_env = {"GODEBUG=asyncpreemptoff=1"},
                                  .apart_unless = "go.work",
                                  .around = go_class_around};
    return a;
}

}  // namespace blit

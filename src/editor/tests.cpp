#include "tests.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <set>

#include "bazeltests.hpp"
#include "cargotests.hpp"
#include "cpptests.hpp"
#include "entities.hpp"
#include "escapes.hpp"
#include "gotests.hpp"
#include "strutil.hpp"
#include "dejagnutests.hpp"
#include "littests.hpp"
#include "shell.hpp"
#include "json.hpp"
#include "linediff.hpp"

namespace blit {

namespace {

std::string last_part(std::string_view id, std::string_view sep) {
    const size_t at = id.rfind(sep);
    return std::string(at == std::string_view::npos ? id : id.substr(at + sep.size()));
}

// An attribute of an element whose text is `tag` (from its "<" to its ">").
std::string attribute(std::string_view tag, std::string_view name) {
    for (size_t at = 0; (at = tag.find(name, at)) != std::string_view::npos; at += name.size()) {
        if (at == 0 || !std::isspace(static_cast<unsigned char>(tag[at - 1]))) continue;
        size_t i = at + name.size();
        while (i < tag.size() && std::isspace(static_cast<unsigned char>(tag[i]))) ++i;
        if (i >= tag.size() || tag[i] != '=') continue;
        ++i;
        while (i < tag.size() && std::isspace(static_cast<unsigned char>(tag[i]))) ++i;
        if (i >= tag.size() || (tag[i] != '"' && tag[i] != '\'')) continue;
        const char q = tag[i];
        const size_t end = tag.find(q, i + 1);
        if (end == std::string_view::npos) return {};
        return entities_read(tag.substr(i + 1, end - i - 1));
    }
    return {};
}

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

}  // namespace

std::vector<TestCase> parse_ctest_json(std::string_view text, const std::string& dir) {
    static constexpr std::string_view kJudged[] = {"FAIL_REGULAR_EXPRESSION", "PASS_REGULAR_EXPRESSION", "REQUIRED_FILES", "SKIP_REGULAR_EXPRESSION", "SKIP_RETURN_CODE",
                                                   "TIMEOUT", "TIMEOUT_SIGNAL_GRACE_PERIOD", "TIMEOUT_SIGNAL_NAME", "WILL_FAIL"};
    static constexpr std::string_view kShared[] = {"FIXTURES_CLEANUP", "FIXTURES_REQUIRED", "FIXTURES_SETUP", "RESOURCE_LOCK", "RUN_SERIAL"};
    std::vector<TestCase> out;
    json::Doc doc;
    if (!doc.parse(std::string(text))) return out;
    for (const json::Value t : doc.root()["tests"]) {
        TestCase c;
        c.runner = TestCase::kCTest;
        c.id = std::string(t["name"].str());
        if (c.id.empty()) continue;
        c.name = c.id;
        c.dir = dir;
        c.group = last_part(dir, "/");
        for (const json::Value w : t["command"]) c.command.emplace_back(w.str());
        for (const json::Value p : t["properties"]) {
            const std::string_view prop = p["name"].str();
            if (prop == "WORKING_DIRECTORY") c.cwd = std::string(p["value"].str());
            else if (prop == "ENVIRONMENT" || prop == "ENVIRONMENT_MODIFICATION") {
                std::vector<std::string>& to = prop == "ENVIRONMENT" ? c.env : c.env_changes;
                if (p["value"].is_array())
                    for (const json::Value e : p["value"]) to.emplace_back(e.str());
                else if (p["value"].is_string())
                    to.emplace_back(p["value"].str());
                std::erase_if(to, [](const std::string& e) { return e.find('=') == std::string::npos || e.front() == '='; });
            } else if (const bool judged = std::ranges::find(kJudged, prop) != std::end(kJudged); judged || std::ranges::find(kShared, prop) != std::end(kShared)) {
                std::vector<std::string> values;
                const json::Value v = p["value"];
                if (v.is_array())
                    for (const json::Value e : v) values.emplace_back(e.str());
                else if (v.is_string()) values.emplace_back(v.str());
                else if (v.is_number()) {
                    char b[32];
                    std::snprintf(b, sizeof b, "%g", v.number());
                    values.emplace_back(b);
                } else {
                    values.emplace_back(v.boolean() ? "TRUE" : "FALSE");
                }
                (judged ? c.ctest_judged : c.ctest_shared).emplace_back(prop, std::move(values));
            }
        }
        out.push_back(std::move(c));
    }
    return out;
}

namespace {

// An ENVIRONMENT_MODIFICATION's change to a value that was `had`.
std::string env_changed(std::string_view op, const std::string& value, const std::string& had, bool* unset) {
    *unset = false;
    if (op == "reset") return had;  // (as before the changes: `had` is that)
    if (op == "set") return value;
    if (op == "unset") return *unset = true, std::string();
    if (op == "string_append") return had + value;
    if (op == "string_prepend") return value + had;
    if (op == "path_list_append") return had.empty() ? value : had + ":" + value;
    if (op == "path_list_prepend") return had.empty() ? value : value + ":" + had;
    if (op == "cmake_list_append") return had.empty() ? value : had + ";" + value;
    if (op == "cmake_list_prepend") return had.empty() ? value : value + ";" + had;
    return had;
}

}  // namespace

std::vector<std::string> ctest_env(const TestCase& t, const std::function<std::string(const std::string&)>& now) {
    std::vector<std::string> out = t.env;
    auto value_of = [&](const std::string& name) {
        for (size_t i = out.size(); i-- > 0;)
            if (out[i].starts_with(name + "=")) return out[i].substr(name.size() + 1);
        return now(name);
    };
    auto before = [&](const std::string& name) {  // (as before the changes: ENVIRONMENT's, else the machine's)
        for (const std::string& x : t.env)
            if (x.starts_with(name + "=")) return x.substr(name.size() + 1);
        return now(name);
    };
    for (const std::string& e : t.env_changes) {
        const size_t eq = e.find('='), colon = e.find(':', eq);
        if (eq == std::string::npos || colon == std::string::npos) continue;
        const std::string name = e.substr(0, eq);
        bool unset = false;
        const std::string v = env_changed(std::string_view(e).substr(eq + 1, colon - eq - 1), e.substr(colon + 1), e.compare(eq + 1, 6, "reset:") == 0 ? before(name) : value_of(name), &unset);
        std::erase_if(out, [&](const std::string& o) { return o.starts_with(name + "="); });
        out.push_back(name + "=" + (unset ? std::string() : v));
    }
    return out;
}

namespace {

// A variable's value for a command in a shell, as the changes to it are
// made: text alone, or what it has there (`there`: "$NAME") with text put
// before and after it, a separator between only where it is not empty.
struct ShellValue {
    bool there = true;
    std::string left, before, after, right;

    bool nothing() const { return left.empty() && right.empty(); }  // (empty, but for what it has there)
    void change(std::string_view op, const std::string& v) {
        if (!there || op == "set" || op == "unset") {
            bool unset = false;
            const std::string now = env_changed(op, v, left, &unset);
            *this = {};
            there = false, left = now;
            return;
        }
        const std::string sep = op.starts_with("path_list_") ? ":" : op.starts_with("cmake_list_") ? ";" : "";
        if (op.ends_with("_prepend")) {
            if (nothing()) before = sep + before, left = v;
            else left = v + sep + left;
        } else if (op.ends_with("_append")) {
            if (nothing()) after += sep, right = v;
            else right += sep + v;
        }
    }
    std::string words(const std::string& name) const {
        if (!there) return sh_quote(left);
        const std::string own = before.empty() && after.empty() ? "\"$" + name + "\"" : "\"${" + name + ":+" + before + "$" + name + after + "}\"";
        return (left.empty() ? std::string() : sh_quote(left)) + own + (right.empty() ? std::string() : sh_quote(right));
    }
};

}  // namespace

std::string ctest_env_words(const TestCase& t, const std::vector<std::string>& given) {
    // (One value for each name: after `env` the words are all expanded before
    // any is set, so a second change could not see the first.)
    std::vector<std::pair<std::string, ShellValue>> all;
    auto start = [&](const std::string& name) {
        ShellValue v;
        for (const std::vector<std::string>* from : {&given, &t.env})
            for (const std::string& e : *from)
                if (e.starts_with(name + "=")) v.there = false, v.left = e.substr(name.size() + 1);
        return v;
    };
    auto value = [&](const std::string& name) -> ShellValue& {
        for (auto& [n, v] : all)
            if (n == name) return v;
        return all.emplace_back(name, start(name)).second;
    };
    for (const std::string& e : t.env)
        if (const size_t eq = e.find('='); eq != std::string::npos) value(e.substr(0, eq));
    for (const std::string& e : t.env_changes) {
        const size_t eq = e.find('='), colon = e.find(':', eq);
        if (eq == std::string::npos || colon == std::string::npos) continue;
        const std::string name = e.substr(0, eq), op = e.substr(eq + 1, colon - eq - 1);
        ShellValue& v = value(name);
        if (op == "reset") v = start(name);  // (as before the changes: ENVIRONMENT's, the run's, or the machine's)
        else v.change(op, e.substr(colon + 1));
    }
    std::string out;
    for (const auto& [name, v] : all) out += name + "=" + v.words(name) + " ";
    return out;
}

size_t ctest_launcher(const std::vector<std::string>& command, std::vector<std::string>* env, std::string* emulator) {
    // The launchers there are, with their options that take the next word as
    // their value ("-n 10"; "--signal KILL"), and how many words come after
    // the options, before the program.
    static constexpr struct {
        std::string_view name;
        std::initializer_list<std::string_view> valued;
        size_t words;
    } kLaunchers[] = {
        {"valgrind", {}, 0},
        {"catchsegv", {}, 0},
        {"nice", {"-n", "--adjustment"}, 0},
        {"setarch", {}, 0},
        {"taskset", {}, 1},  // (its CPU mask)
        {"stdbuf", {"-i", "-o", "-e", "--input", "--output", "--error"}, 0},
        {"timeout", {"-s", "-k", "--signal", "--kill-after"}, 1},  // (its duration)
        {"env", {"-u", "-C", "--unset", "--chdir"}, 0},
        {"rr", {"-o", "--output-trace-dir"}, 0},
    };
    size_t at = 0;
    while (at + 1 < command.size()) {
        const std::string& w = command[at];
        const std::string base = w.substr(w.rfind('/') + 1);
        if (base.starts_with("qemu-") && !base.starts_with("qemu-system-")) {
            *emulator = base;
            return at;
        }
        const auto* const l = std::ranges::find(kLaunchers, std::string_view(base), [](const auto& x) { return x.name; });
        if (l == std::end(kLaunchers) || (base == "rr" && (at + 2 >= command.size() || command[at + 1] != "record"))) break;
        at += base == "rr" ? 2 : 1;
        if (base == "setarch" && at + 1 < command.size() && !command[at].starts_with('-')) ++at;  // (the machine, before its options)
        const bool sets = base == "env";
        for (; at + 1 < command.size() && (command[at].starts_with('-') || (sets && command[at].find('=') != std::string::npos)); ++at) {
            if (!command[at].starts_with('-')) env->push_back(command[at]);
            else if (std::ranges::find(l->valued, command[at]) != l->valued.end() && at + 2 < command.size()) ++at;
        }
        for (size_t n = 0; n < l->words && at + 1 < command.size(); ++n) ++at;
    }
    return at;
}

std::vector<TestCase> parse_pytest_collect(std::string_view text) {
    std::vector<TestCase> out;
    for (size_t at = 0; at < text.size();) {
        size_t end = text.find('\n', at);
        if (end == std::string_view::npos) end = text.size();
        std::string_view line = text.substr(at, end - at);
        at = end + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.remove_suffix(1);
        const size_t sep = line.find("::");
        if (sep == std::string_view::npos || line.substr(0, sep).find(' ') != std::string_view::npos) continue;  // (the summary, a warning; a test's parameters may have spaces)
        TestCase c;
        c.runner = TestCase::kPytest;
        c.id = std::string(line);
        const std::string_view plain = line.substr(0, line.find('[', sep));  // (and may have "::")
        c.name = last_part(plain, "::") + std::string(line.substr(plain.size()));
        c.group = std::string(line.substr(0, sep));
        out.push_back(std::move(c));
    }
    return out;
}

const std::vector<TestRunner>& builtin_test_runners() {
    static const std::vector<TestRunner> runners = {
        {"VUnit", {"run.py"}, "vunit", "{python} run.py --list", "{python} run.py --xunit-xml {junit}", "{python} run.py --xunit-xml {junit} {tests}", "", ""},
        // (SVUnit's tests: each *_unit_test.sv's `SVTEST(name)s, under its
        // module's name less _unit_test, with _ut, as its report names them.)
        {"SVUnit",
         {"*_unit_test.sv"},
         "",
         "for f in *_unit_test.sv; do m=$(sed -n 's/^[[:space:]]*module[[:space:]]*\\([A-Za-z0-9_]*\\)_unit_test.*/\\1/p' \"$f\" | head -1); "
         "sed -n 's/.*`SVTEST(\\([A-Za-z0-9_]*\\)).*/\\1/p' \"$f\" | sed \"s/^/${m}_ut./\"; done",
         "runSVUnit",
         "runSVUnit --filter {tests::}",
         "tests.xml",
         ""},
        // (cocotb's: a Makefile that includes cocotb's makefiles, its test
        // modules (COCOTB_TEST_MODULES, or MODULE before cocotb 2.0) each
        // a Python file beside it, each @cocotb.test function a test,
        // "module.name" as cocotb's results.xml names them (classname the
        // module); run by make with waves on (WAVES=1: Icarus, Verilator,
        // Questa, Riviera), those chosen each by a run of its own with
        // COCOTB_TEST_FILTER (cocotb's makefiles put it in a shell command
        // unquoted: one name, no alternatives), their reports one after
        // the other; or all at once by TESTCASE before 2.0.)
        {"cocotb",
         {"Makefile"},
         "cocotb",
         R"(for m in $(sed -nE 's/^[[:space:]]*(export[[:space:]]+)?(COCOTB_TEST_MODULES|MODULE)[[:space:]]*[?:+]?=[[:space:]]*//p' Makefile | sed 's/#.*//' | head -1 | tr ',' ' '); do f=$(echo "$m" | tr . /).py; [ -f "$f" ] || continue; awk -v m="$m" '
/^[ 	]*@cocotb\.test/ { t = 1; next }
t && /^[ 	]*(async[ 	]+)?def[ 	]/ { s = $0; sub(/^[ 	]*(async[ 	]+)?def[ 	]+/, "", s); sub(/[^A-Za-z0-9_].*$/, "", s); print m "." s; t = 0 }
' "$f"; done)",
         "make WAVES=1 COCOTB_RESULTS_FILE={junit}",
         R"c(case "$(cocotb-config --version 2>/dev/null)" in 1.*) make WAVES=1 COCOTB_RESULTS_FILE={junit} TESTCASE="$(printf %s {tests:,} | sed -E 's/[^,]*\.//g')" ;; *) r={junit}; rm -f "$r"; n=0; f=; for t in {tests}; do n=$((n+1)); make WAVES=1 COCOTB_RESULTS_FILE="$r.$n" COCOTB_TEST_FILTER="^$t\$" || f=1; cat "$r.$n" >> "$r" 2>/dev/null; rm -f "$r.$n"; done; [ -z "$f" ] ;; esac)c",
         "",
         ""},
        // (MATLAB's: runtests' test files (test*.m, *Test.m, *_test.m), a
        // script's sections (or the script, with none), named by their titles
        // as MATLAB makes names of them, a function-based file's test
        // functions and a test class's Test methods each one, "file.test" as
        // its JUnit report names them (and with a test's parameters after it); run by matlab -batch with the folder above on the path
        // (tests/ beside the code), none run said as a failure.)
        {"MATLAB",
         {"test*.m", "*Test.m", "*_test.m"},
         "",
         R"(for f in *.m; do case "$f" in test*.m|*Test.m|*_test.m) [ -f "$f" ] ;; *) false ;; esac || continue; n=${f%.m}; LC_ALL=C awk -v n="$n" '
function nm(l) { sub(/^[ 	]*function[ 	]+/, "", l); if (index(l, "=")) l = substr(l, index(l, "=") + 1); sub(/^[ 	]+/, "", l); sub(/[ 	(;%].*$/, "", l); return l }
function title(t,    r, i, c, up) {
  sub(/^[ 	]*%%[ 	]*/, "", t); sub(/[ 	\r]+$/, "", t); gsub(/[\200-\277]/, "", t)
  for (i = 1; i <= length(t); ++i) { c = substr(t, i, 1); if (c == " " || c == "\t") { up = 1; continue } r = r (up ? toupper(c) : c); up = 0 }
  gsub(/[^A-Za-z0-9_]/, "_", r)
  if (r ~ /^(break|case|catch|classdef|continue|else|elseif|end|for|function|global|if|otherwise|parfor|persistent|return|spmd|switch|try|while)$/) return "test" toupper(substr(r, 1, 1)) substr(r, 2)
  return r == "" || r ~ /^[A-Za-z]/ ? r : "test" r
}
function own(t,    k) { if (t in used) { for (k = 1; (t "_" k) in used; ++k) {} t = t "_" k } used[t] = 1; return t }
/^[ 	]*%[{][ 	\r]*$/ { ++block }
/^[ 	]*%[}][ 	\r]*$/ && block { --block; next }
block { next }
/^[ 	]*%%([ 	\r]|$)/ && !inside && !past { sect[++count] = title($0) }
/^[ 	\r]*(%.*)?$/ { next }
kind == "" { kind = $1 == "classdef" ? "c" : $1 == "function" ? "f" : "s" }
kind == "c" && $1 ~ /^methods/ { t = $0 ~ /[(,][ 	]*Test[ 	]*(=[ 	]*true[ 	]*)?[,)]/; next }
kind == "c" && t && $1 == "function" { print n "." nm($0) }
kind == "f" && $1 == "function" { g = nm($0); if (g != n && tolower(g) ~ /^test|test$/) print n "." g }
kind == "s" && $1 == "function" { past = 1 }
kind == "s" && !past {
  code = $0; sub(/%.*$/, "", code); last = "[ \t,;]end[ \t\r,;]*$"
  if ($0 ~ /^[ 	]*(if|for|parfor|while|switch|try|spmd)([^A-Za-z0-9_]|$)/) { if ($0 !~ last && code !~ last) ++inside }
  else if (inside && $0 ~ /^[ 	]*end([^A-Za-z0-9_]|$)/) --inside
}
END {
  if (kind == "c" || kind == "f") exit
  if (!count) print n
  for (k = 1; k <= count; ++k) if (sect[k] != "") sect[k] = own(sect[k])
  for (k = 1; k <= count; ++k) print n "." (sect[k] != "" ? sect[k] : own("test"))
}
' "$f"; done)",
         R"m(matlab -batch "addpath(fileparts(pwd)); s = testsuite(pwd); r = matlab.unittest.TestRunner.withTextOutput; r.addPlugin(matlab.unittest.plugins.XMLPlugin.producingJUnitFormat({junit})); {coverage}res = r.run(s); if isempty(res), disp('No tests ran'), end, exit(isempty(res) || any([res.Failed]))")m",
         R"m(matlab -batch "addpath(fileparts(pwd)); s = testsuite(pwd); n = strrep(regexprep({s.Name}, '\(.*', ''), '/', '.'); t = strsplit({tests:,}, ','); s = s(ismember(n, t) | ismember(regexprep(n, '\..*', ''), t)); r = matlab.unittest.TestRunner.withTextOutput; r.addPlugin(matlab.unittest.plugins.XMLPlugin.producingJUnitFormat({junit})); {coverage}res = r.run(s); exit(isempty(res) || any([res.Failed]))")m",
         "",
         // (With coverage: matlab.unittest's coverage of the code's folder,
         // the one above a tests/ folder, as Cobertura's XML.)
         "c = pwd; [p, f] = fileparts(c); if any(strcmpi(f, {'tests', 'test'})), c = p; end, "
         "r.addPlugin(matlab.unittest.plugins.CodeCoveragePlugin.forFolder(c, 'IncludingSubfolders', true, 'Producing', matlab.unittest.plugins.codecoverage.CoberturaFormat({cobertura}))); "},
        // (Rust's: cargo test's, or cargo-nextest's where the project has
        // its settings; every program built, then asked for its tests.)
        {"Cargo", {"Cargo.toml"}, "", cargo_test_list(), "", "", "", "", ".config/nextest.toml", &cargo_test_adapter()},
        {"nextest", {".config/nextest.toml"}, "", nextest_test_list(), "", "", "", "", "", &nextest_adapter()},
        // (Go's: every package's, built and asked.)
        {"Go", {"go.mod", "go.work"}, "", go_test_list(), "", "", "", "", "", &go_test_adapter()},
        // (Bazel's: each test target a test, of any language its rules have.)
        {"Bazel", {"MODULE.bazel", "WORKSPACE.bazel", "WORKSPACE"}, "", bazel_test_list(), "", "", "", "", "", &bazel_test_adapter()},
        // (Compilers' test suites, found by the project's builds.)
        {"lit", {}, "", lit_test_list(), "", "", "", "", "", &lit_adapter()},
        {"DejaGnu", {}, "", dejagnu_test_list(), "", "", "", "", "", &dejagnu_adapter()},
    };
    return runners;
}


const TestAdapter* test_adapter_for(std::string_view path) {
    const std::string whole = "/" + std::string(path);
    for (const TestRunner& r : builtin_test_runners())
        if (r.adapter && !r.adapter->suite)
            for (const std::string_view e : str_split(r.adapter->extension, '|'))
                if (whole.ends_with(e)) return r.adapter;
    return nullptr;
}

int adapter_test(const std::vector<TestCase>& tests, const std::vector<size_t>& among, std::string_view name, std::string_view program, const std::vector<std::string>& asked) {
    int best = -1, score = 0;
    for (const size_t i : among) {
        const TestCase& t = tests[i];
        if (!t.adapter || t.name != name) continue;
        int s = 2 * t.adapter->program(t, program);
        if (s == 2 && std::ranges::find(asked, t.id) != asked.end()) s = 3;
        if (s > score) best = static_cast<int>(i), score = s;
    }
    return best;
}

std::vector<std::string> parse_test_list(std::string_view text) {
    std::vector<std::string> out;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.remove_suffix(1);
        while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.remove_prefix(1);
        if (line.empty() || line.find_first_of(" \t") != std::string_view::npos) continue;
        if (std::ranges::find(out, line) == out.end()) out.emplace_back(line);
    }
    return out;
}


std::string test_runner_command(const TestRunner& r, const std::vector<std::string>& ids, const std::string& junit, const std::string& python, const std::string& cobertura) {
    std::string cmd = ids.empty() || r.some.empty() ? r.run : r.some;
    std::string out;
    for (size_t at = 0; at < cmd.size();) {
        const size_t open = cmd.find('{', at);
        if (open == std::string::npos) {
            out += cmd.substr(at);
            break;
        }
        out += cmd.substr(at, open - at);
        const size_t close = cmd.find('}', open + 1);
        if (close == std::string::npos) {
            out += cmd.substr(open);
            break;
        }
        const std::string what = cmd.substr(open + 1, close - open - 1);
        if (what == "junit") out += sh_quote(junit);
        else if (what == "coverage") {  // (its coverage's part, with coverage: {cobertura} in it the report's path)
            if (!cobertura.empty())
                for (std::string c = r.cover; !c.empty();) {
                    const size_t k = c.find("{cobertura}");
                    out += c.substr(0, k);
                    if (k == std::string::npos) break;
                    out += sh_quote(cobertura);
                    c.erase(0, k + 11);
                }
        }
        else if (what == "python") out += python.empty() ? std::string("python3") : python;
        else if (what == "tests") {
            for (size_t i = 0; i < ids.size(); ++i) out += (i ? " " : "") + sh_quote(ids[i]);
        } else if (what.starts_with("tests:")) {
            std::string joined;
            for (size_t i = 0; i < ids.size(); ++i) joined += (i ? what.substr(6) : "") + ids[i];
            out += sh_quote(joined);
        } else {
            out += cmd.substr(open, close - open + 1);  // (not one of these: as it is, a shell's ${...} say)
        }
        at = close + 1;
    }
    // (Run with none chosen and no `some`: the ids after it, as most runners take them.)
    if (!ids.empty() && r.some.empty() && cmd.find("{tests") == std::string::npos)
        for (const std::string& id : ids) out += " " + sh_quote(id);
    return out;
}

// Every runner writes an ESC its own way, as XML may not hold one.
std::string report_plain(std::string_view xml) {
    static constexpr std::string_view kEsc[] = {"#x1B", "&#x1b;", "&#x1B;", "&#27;", "[NON-XML-CHAR-0x1B]", "\x1b"};  // (pytest's, others', CTest's)
    static constexpr std::string_view kBel[] = {"#x07", "&#x7;", "&#x07;", "&#7;", "[NON-XML-CHAR-0x7]", "\x07"};
    const auto spelt = [&](size_t at, const auto& ways) {
        for (const std::string_view w : ways)
            if (xml.substr(at).starts_with(w)) return w.size();
        return size_t{0};
    };
    std::string out;
    size_t kept = 0;  // (what is before this is in `out`)
    for (size_t at = 0; (at = xml.find_first_of("#&[\x1b", at)) != std::string_view::npos;) {
        const size_t esc = spelt(at, kEsc);
        if (!esc || at + esc >= xml.size() || std::string_view("[]()").find(xml[at + esc]) == std::string_view::npos) {
            ++at;
            continue;
        }
        // (A sequence whole on its line, in one element's text: else it is left as it reads.)
        EscapeScan scan;
        scan.take('\x1b');
        size_t to = at + esc;
        while (scan.inside() && to < xml.size() && xml[to] != '\n' && xml[to] != '<') {
            const size_t e = spelt(to, kEsc), b = e ? 0 : spelt(to, kBel);
            scan.take(e ? '\x1b' : b ? '\x07' : xml[to]);
            to += e ? e : b ? b : 1;
        }
        if (scan.inside()) {
            at += esc;
            continue;
        }
        out += xml.substr(kept, at - kept);
        kept = at = to;
    }
    return out += xml.substr(kept);
}

std::vector<TestOutcome> parse_junit(std::string_view written) {
    const std::string plain = report_plain(written);
    const std::string_view xml = plain;
    std::vector<TestOutcome> out;
    for (size_t at = 0; (at = xml.find("<testcase", at)) != std::string_view::npos;) {
        const size_t close = xml.find('>', at);
        if (close == std::string_view::npos) break;
        const std::string_view tag = xml.substr(at, close - at);
        TestOutcome o;
        o.name = attribute(tag, "name");
        o.classname = attribute(tag, "classname");
        o.seconds = std::strtod(attribute(tag, "time").c_str(), nullptr);
        const bool alone = close > at && xml[close - 1] == '/';
        size_t end = close + 1;
        if (!alone) {
            const size_t done = xml.find("</testcase>", close);
            end = done == std::string_view::npos ? xml.size() : done + 11;
            const std::string_view body = xml.substr(close + 1, end - close - 1);
            if (size_t f = body.find("<failure"); f != std::string_view::npos || (f = body.find("<error")) != std::string_view::npos) {
                o.result = TestCase::kFailed;
                const size_t fc = body.find('>', f);
                // (Its whole text: the failure element's, then what the test printed.)
                if (fc != std::string_view::npos && body[fc - 1] != '/') {
                    const std::string_view tagname = body.substr(f + 1, body.find_first_of(" >", f) - f - 1);
                    const size_t fe = body.find("</" + std::string(tagname), fc);
                    o.failure_output = entities_read(body.substr(fc + 1, fe == std::string_view::npos ? std::string_view::npos : fe - fc - 1));
                }
                for (const char* stream : {"system-out", "system-err"})
                    if (const size_t so = body.find("<" + std::string(stream) + ">"); so != std::string_view::npos && o.failure_output.size() < 65536) {
                        std::string_view text = body.substr(so + std::strlen(stream) + 2);
                        text = text.substr(0, std::min(text.find("</" + std::string(stream)), text.size()));
                        o.failure_output += (o.failure_output.empty() ? "" : "\n") + entities_read(text.substr(0, 65536 - o.failure_output.size()));
                    }
                o.message = attribute(body.substr(f, fc == std::string_view::npos ? std::string_view::npos : fc - f), "message");
                if (fc != std::string_view::npos && body[fc - 1] != '/') {  // (its text: what matlab.unittest's diagnostics say, whole)
                    const std::string_view rest = body.substr(fc + 1);
                    o.failure_text = entities_read(rest.substr(0, std::min(rest.find("</"), rest.size())));
                }
                // (pytest's for a module it could not collect says only that:
                // why is the last of the "E   " lines its text ends with.)
                if (o.message == "collection failure")
                    for (size_t l = 0; l < body.size();) {
                        size_t nl = body.find('\n', l);
                        if (nl == std::string_view::npos) nl = body.size();
                        std::string_view line = body.substr(l, nl - l);
                        if (const size_t lt = line.find('<'); lt != std::string_view::npos) line = line.substr(0, lt);  // ("...</error>")
                        if (line.starts_with("E ") && line.find_first_not_of(' ', 1) != std::string_view::npos)
                            o.message = entities_read(line.substr(line.find_first_not_of(' ', 1)));
                        l = nl + 1;
                    }
                // (CTest's says only "Failed": what the test said is in its
                // output. Its line that says a failure, else its last.)
                if (o.message.empty() || o.message == "Failed")
                    if (const size_t so = body.find("<system-out>"); so != std::string_view::npos) {
                        std::string_view text = body.substr(so + 12);
                        text = text.substr(0, std::min(text.find("</system-out>"), text.size()));
                        std::string_view said, last;
                        for (size_t l = 0; l < text.size();) {
                            size_t nl = text.find('\n', l);
                            if (nl == std::string_view::npos) nl = text.size();
                            std::string_view line = text.substr(l, nl - l);
                            l = nl + 1;
                            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.remove_suffix(1);
                            while (!line.empty() && line.front() == ' ') line.remove_prefix(1);
                            if (line.empty()) continue;
                            last = line;
                            if (said.empty() && (line.find("FAIL") != std::string_view::npos || line.find("fail") != std::string_view::npos || line.find("rror") != std::string_view::npos ||
                                                 line.find("ssert") != std::string_view::npos || line.find("xpected") != std::string_view::npos))
                                said = line;
                        }
                        if (said.empty()) said = last;
                        if (!said.empty()) o.message = entities_read(said.substr(0, 300));
                    }
            } else if (body.find("<skipped") != std::string_view::npos) {
                o.result = TestCase::kSkipped;
            }
        }
        if (attribute(tag, "status") == "notrun") o.result = TestCase::kSkipped;
        out.push_back(std::move(o));
        at = end;
    }
    return out;
}

TestRunEnd test_run_end(int code, bool report_asked, const std::vector<TestOutcome>* outcomes) {
    if (!report_asked) return code == 0 ? TestRunEnd::kPassed : code == 126 || code == 127 ? TestRunEnd::kBroken : TestRunEnd::kFailed;  // (sh's: not one to run, not there)
    if (!outcomes) return TestRunEnd::kBroken;
    const auto had = [&](TestCase::Result r) { return std::ranges::any_of(*outcomes, [r](const TestOutcome& o) { return o.result == r; }); };
    if (had(TestCase::kFailed)) return TestRunEnd::kFailed;
    // (None failed, and yet it says that something did: one that could not be started, a crash after the last.)
    if (code != 0) return TestRunEnd::kBroken;
    return had(TestCase::kPassed) ? TestRunEnd::kPassed : TestRunEnd::kNone;
}

namespace {

std::string_view trim_view(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\r' || s.back() == '\t')) s.remove_suffix(1);
    return s;
}

// Where `op` splits an expression at its top level (outside brackets and
// quotes), else npos.
size_t top_level(std::string_view s, std::string_view op) {
    int depth = 0;
    char quote = 0;
    for (size_t i = 0; i + op.size() <= s.size(); ++i) {
        const char c = s[i];
        if (quote) {
            if (c == '\\') ++i;
            else if (c == quote) quote = 0;
            continue;
        }
        if (c == '\'' || c == '"') quote = c;
        else if (c == '(' || c == '[' || c == '{') ++depth;
        else if (c == ')' || c == ']' || c == '}') --depth;
        else if (depth == 0 && s.substr(i, op.size()) == op) return i;
    }
    return std::string_view::npos;
}

}  // namespace

bool failure_values(std::string_view text, FailureValues* out) {
    const std::vector<std::string_view> lines = str_split(text, '\n');
    auto value_after = [&](size_t i, std::string_view label) { return std::string(trim_view(trim_view(lines[i]).substr(label.size()))); };
    for (size_t i = 0; i < lines.size(); ++i) {
        std::string_view l = trim_view(lines[i]);
        // pytest: "E       assert [1, 2, 3] == [1, 2, 4]" (or the message's own "assert ...").
        std::string_view p = l;
        if (p.starts_with("E ")) p = trim_view(p.substr(1));
        if (p.starts_with("AssertionError: ")) p = trim_view(p.substr(16));
        if (p.starts_with("assert ")) {
            p = p.substr(7);
            if (const size_t eq = top_level(p, " == "); eq != std::string_view::npos) {
                *out = {std::string(trim_view(p.substr(0, eq))), std::string(trim_view(p.substr(eq + 4))), "left", "right"};
                return true;
            }
        }
        // GoogleTest: "Expected equality of these values:", then each
        // expression and, where it is not a literal, "Which is: value".
        if (l == "Expected equality of these values:" && i + 2 < lines.size()) {
            FailureValues v;
            size_t k = i + 1;
            auto one = [&](std::string* name, std::string* value) {
                if (k >= lines.size()) return;
                *name = std::string(trim_view(lines[k++]));
                *value = *name;
                if (k < lines.size() && trim_view(lines[k]).starts_with("Which is:")) *value = value_after(k++, "Which is:");
            };
            one(&v.left_name, &v.left);
            one(&v.right_name, &v.right);
            if (!v.left_name.empty() && !v.right_name.empty()) return *out = std::move(v), true;
        }
        // GoogleTest's older: "Value of: x", "  Actual: 1", "Expected: 2".
        if (l.starts_with("Actual: ") && i + 1 < lines.size() && trim_view(lines[i + 1]).starts_with("Expected: ")) {
            *out = {value_after(i, "Actual:"), value_after(i + 1, "Expected:"), "actual", "expected"};
            return true;
        }
        // Jest: "Expected: 4", "Received: 3".
        if (l.starts_with("Expected: ") && i + 1 < lines.size() && trim_view(lines[i + 1]).starts_with("Received: ")) {
            *out = {value_after(i, "Expected:"), value_after(i + 1, "Received:"), "expected", "received"};
            return true;
        }
        // Vitest: "AssertionError: expected 3 to be 4 // Object.is equality".
        if (const size_t at = l.find(": expected "); at != std::string_view::npos && l.substr(0, at).ends_with("Error")) {
            std::string_view said = l.substr(at + 11);
            if (const size_t why = said.rfind(" // "); why != std::string_view::npos) said = said.substr(0, why);
            for (const std::string_view verb : {" to be ", " to deeply equal ", " to strictly equal ", " to equal "})
                if (const size_t v = top_level(said, verb); v != std::string_view::npos) {
                    *out = {std::string(trim_view(said.substr(v + verb.size()))), std::string(trim_view(said.substr(0, v))), "expected", "received"};
                    return true;
                }
        }
        // Catch2: "with expansion:", then "  1 == 2".
        if (l == "with expansion:" && i + 1 < lines.size()) {
            const std::string_view e = trim_view(lines[i + 1]);
            if (const size_t eq = top_level(e, " == "); eq != std::string_view::npos) {
                *out = {std::string(trim_view(e.substr(0, eq))), std::string(trim_view(e.substr(eq + 4))), "left", "right"};
                return true;
            }
        }
        // numpy.testing: " x: array([1, 2, 3])", " y: array([1, 2, 4])".
        if (l.starts_with("x: ") && i + 1 < lines.size() && trim_view(lines[i + 1]).starts_with("y: ")) {
            *out = {value_after(i, "x:"), value_after(i + 1, "y:"), "x", "y"};
            return true;
        }
        // Rust's assert_eq!: "  left: 3", " right: 4" (before Rust 1.73, each in backquotes).
        if (l.starts_with("left: ") && i + 1 < lines.size() && trim_view(lines[i + 1]).starts_with("right: ")) {
            *out = {value_after(i, "left:"), value_after(i + 1, "right:"), "left", "right"};
            for (std::string* v : {&out->left, &out->right}) {
                if (v->ends_with(',')) v->pop_back();
                if (v->size() > 1 && v->front() == '`' && v->back() == '`') *v = v->substr(1, v->size() - 2);
            }
            return true;
        }
        // pandas: "[left]:  [1, 2, 3]", "[right]: [1, 2, 4]".
        if (l.starts_with("[left]:") && i + 1 < lines.size() && trim_view(lines[i + 1]).starts_with("[right]:")) {
            *out = {value_after(i, "[left]:"), value_after(i + 1, "[right]:"), "left", "right"};
            return true;
        }
    }
    // unittest: "AssertionError: X != Y" (assertEqual's first and second).
    for (std::string_view l : lines) {
        l = trim_view(l);
        if (!l.starts_with("AssertionError: ")) continue;
        l = l.substr(16);
        if (const size_t ne = top_level(l, " != "); ne != std::string_view::npos) {
            std::string_view second = l.substr(ne + 4);
            if (const size_t colon = top_level(second, " : "); colon != std::string_view::npos) second = second.substr(0, colon);  // (its msg after)
            *out = {std::string(trim_view(l.substr(0, ne))), std::string(trim_view(second)), "first", "second"};
            return true;
        }
    }
    return false;
}

std::string runner_said_line(std::string_view printed) {
    std::string last;
    for (std::string_view l : str_split(printed, '\n')) {
        l = trim_view(l);
        if (l.starts_with("error")) return std::string(l);
        if (!l.empty()) last = std::string(l);
    }
    return last;
}

std::vector<std::string> value_lines(std::string_view v) {
    std::vector<std::string> out;
    if (v.find('\n') != std::string_view::npos) {
        for (std::string_view l : str_split(v, '\n')) out.emplace_back(l);
        return out;
    }
    const bool container = v.size() > 40 && (v.front() == '[' || v.front() == '{' || v.front() == '(');
    if (!container) return {std::string(v)};
    // (Broken after each comma at the first level inside it.)
    int depth = 0;
    char quote = 0;
    size_t from = 0;
    for (size_t i = 0; i < v.size(); ++i) {
        const char c = v[i];
        if (quote) {
            if (c == '\\') ++i;
            else if (c == quote) quote = 0;
            continue;
        }
        if (c == '\'' || c == '"') quote = c;
        else if (c == '(' || c == '[' || c == '{') ++depth;
        else if (c == ')' || c == ']' || c == '}') --depth;
        else if (c == ',' && depth == 1) {
            out.emplace_back(trim_view(v.substr(from, i + 1 - from)));
            from = i + 1;
        }
    }
    out.emplace_back(trim_view(v.substr(from)));
    return out;
}

std::vector<std::pair<char, std::string>> line_diff(const std::vector<std::string>& a, const std::vector<std::string>& b) {
    const auto hashes = [](const std::vector<std::string>& lines) {
        std::vector<u64> out;
        for (const std::string& l : lines) out.push_back(std::hash<std::string>{}(l));
        return out;
    };
    std::vector<std::pair<char, std::string>> out;
    for (const LineMark& m : diff_marks(hashes(a), hashes(b))) out.emplace_back(m.mark, m.mark == '-' ? a[m.base] : b[m.now]);
    return out;
}

bool outcome_is(const TestOutcome& o, const TestCase& t) { return outcome_fit(o, t) > 0; }

size_t outcome_fit(const TestOutcome& o, const TestCase& t) {
    if (t.runner == TestCase::kCTest) return o.name == t.id;
    // (VUnit's "lib.tb.test" is classname "lib.tb", name "test"; SVUnit's "counter_ut.test" the same.)
    // (And matlab.unittest's of a test with parameters: "area(side=1)", each of its values one.)
    if (t.runner == TestCase::kHdl) {
        if (o.name == t.id) return 1;
        return !o.classname.empty() && (o.classname + "." + o.name == t.id || o.classname + "." + o.name.substr(0, o.name.find('(')) == t.id);
    }
    if (t.runner == TestCase::kFormal || t.runner == TestCase::kSuite) return false;  // (kSuite's report is read apart: jstests.hpp)
    // A program's own: by its suite and name, or by its name (a section's
    // after it: Catch2's "name/section").
    if (t.runner == TestCase::kFramework) {
        if (const CppTests* f = cpp_tests(t.framework); f && f->suites) return o.classname + "." + o.name == t.id;
        return o.name == t.id || (o.name.starts_with(t.id) && o.name.size() > t.id.size() && o.name[t.id.size()] == '/');
    }
    // pytest: "tests/test_a.py::TestK::test_y" is classname "tests.test_a.TestK", name "test_y".
    const size_t sep = t.id.find("::");
    if (sep == std::string::npos || o.name != t.name) return false;
    std::string module = t.id.substr(0, sep);
    if (module.ends_with(".py")) module.resize(module.size() - 3);
    for (char& c : module)
        if (c == '/' || c == '\\') c = '.';
    std::string mid = t.id.substr(sep + 2);
    mid.resize(mid.size() - std::min(mid.size(), t.name.size()));
    for (size_t at = 0; (at = mid.find("::", at)) != std::string::npos;) mid.replace(at, 2, ".");
    std::string cls = module + (mid.empty() ? "" : "." + mid);
    while (!cls.empty() && cls.back() == '.') cls.pop_back();
    // (Exactly; else as run from another folder, one the other's end: the more of it the same, the better.)
    if (o.classname == cls) return std::string::npos;
    return o.classname.ends_with("." + cls) || cls.ends_with("." + o.classname) ? std::min(cls.size(), o.classname.size()) : 0;
}

namespace {

std::string whole(const std::string& path, const std::string& dir) {
    if (path.empty()) return path;
    return std::filesystem::path(path[0] == '/' ? path : dir + "/" + path).lexically_normal().string();  // (as a document's path is: no ".." in it)
}

void finish(FileCoverage& c) {
    std::ranges::sort(c.hit);
    std::ranges::sort(c.missed);
    const size_t all = c.hit.size() + c.missed.size();
    c.percent = all ? 100.0 * static_cast<double>(c.hit.size()) / static_cast<double>(all) : 0;
}

}  // namespace

void merge_coverage(FileCoverage* into, FileCoverage&& more) {
    if (into->hit.empty() && into->missed.empty()) return *into = std::move(more), void();
    std::set<u32> hit(into->hit.begin(), into->hit.end()), missed(into->missed.begin(), into->missed.end());
    hit.insert(more.hit.begin(), more.hit.end());
    for (const u32 n : more.missed) missed.insert(n);
    std::erase_if(missed, [&](u32 n) { return hit.contains(n); });
    into->hit.assign(hit.begin(), hit.end());
    into->missed.assign(missed.begin(), missed.end());
    finish(*into);
}

std::vector<std::pair<std::string, FileCoverage>> parse_gcov_json(std::string_view text, const std::string& dir) {
    std::vector<std::pair<std::string, FileCoverage>> out;
    auto file_of = [&](const std::string& path) -> FileCoverage& {
        for (auto& [p, c] : out)
            if (p == path) return c;
        out.emplace_back(path, FileCoverage{});
        return out.back().second;
    };
    for (size_t at = 0; at < text.size();) {
        size_t end = text.find('\n', at);
        if (end == std::string_view::npos) end = text.size();
        const std::string_view line = text.substr(at, end - at);
        at = end + 1;
        if (line.find('{') == std::string_view::npos) continue;
        json::Doc doc;
        if (!doc.parse(std::string(line))) continue;
        const std::string cwd(doc.root()["current_working_directory"].str());
        for (const json::Value f : doc.root()["files"]) {
            const std::string path = whole(std::string(f["file"].str()), cwd.empty() ? dir : cwd);
            if (path.empty() || path.starts_with("/usr/") || path.find("/include/c++/") != std::string::npos) continue;  // (the system's headers)
            FileCoverage& c = file_of(path);
            for (const json::Value l : f["lines"]) {
                const u32 n = static_cast<u32>(l["line_number"].number());
                if (!n) continue;
                // (A line in several functions, an inline one's say: run if any ran it.)
                const bool ran = l["count"].number() > 0;
                std::erase(c.missed, n);
                if (ran) {
                    if (std::ranges::find(c.hit, n) == c.hit.end()) c.hit.push_back(n);
                } else if (std::ranges::find(c.hit, n) == c.hit.end()) {
                    c.missed.push_back(n);
                }
            }
        }
    }
    for (auto& [p, c] : out) finish(c);
    return out;
}

std::vector<std::pair<std::string, FileCoverage>> parse_coverage_py(std::string_view text, const std::string& dir) {
    std::vector<std::pair<std::string, FileCoverage>> out;
    json::Doc doc;
    if (!doc.parse(std::string(text))) return out;
    for (const json::Value f : doc.root()["files"]) {
        FileCoverage c;
        for (const json::Value n : f["executed_lines"]) c.hit.push_back(static_cast<u32>(n.number()));
        for (const json::Value n : f["missing_lines"]) c.missed.push_back(static_cast<u32>(n.number()));
        finish(c);
        out.emplace_back(whole(std::string(f.key()), dir), std::move(c));
    }
    return out;
}

std::vector<std::pair<std::string, FileCoverage>> parse_lcov(std::string_view text, const std::string& dir) {
    std::vector<std::pair<std::string, FileCoverage>> out;
    std::string file;
    std::map<u32, u64> lines;  // (a line twice, as from two runs merged: its counts added)
    auto done = [&] {
        if (file.empty()) return;
        FileCoverage c;
        for (const auto& [n, count] : lines) (count ? c.hit : c.missed).push_back(n);
        finish(c);
        out.emplace_back(whole(file, dir), std::move(c));
        file.clear(), lines.clear();
    };
    for (size_t at = 0; at < text.size();) {
        size_t end = text.find('\n', at);
        if (end == std::string_view::npos) end = text.size();
        std::string_view l = text.substr(at, end - at);
        at = end + 1;
        if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
        if (l.starts_with("SF:")) {
            done();
            file = std::string(l.substr(3));
        } else if (l.starts_with("DA:") && !file.empty()) {  // DA:line,count[,checksum]
            u32 n = 0;
            u64 count = 0;
            const auto [p, ec] = std::from_chars(l.data() + 3, l.data() + l.size(), n);
            if (ec != std::errc() || p == l.data() + l.size() || *p != ',' || !n) continue;
            std::from_chars(p + 1, l.data() + l.size(), count);
            lines[n] += count;
        } else if (l == "end_of_record") {
            done();
        }
    }
    done();
    return out;
}

std::vector<std::pair<std::string, FileCoverage>> parse_cobertura(std::string_view text, const std::string& dir) {
    // (Its files are from its first <source>, else `dir`; a file's lines
    // are under its <class>, its <methods>' lines again: a line is run if
    // any says so.)
    std::string base = dir;
    if (const size_t s = text.find("<source>"); s != std::string_view::npos)
        if (const size_t e = text.find("</source>", s); e != std::string_view::npos) {
            std::string src = entities_read(text.substr(s + 8, e - s - 8));
            while (!src.empty() && (src.back() == ' ' || src.back() == '\n' || src.back() == '\r')) src.pop_back();
            while (!src.empty() && (src.front() == ' ' || src.front() == '\n')) src.erase(0, 1);
            while (src.size() > 1 && src.back() == '/') src.pop_back();  // (MATLAB's ends with one)
            if (!src.empty() && src != ".") base = whole(src, dir);
        }
    std::vector<std::string> order;
    std::map<std::string, std::map<u32, u64>> files;
    for (size_t at = 0; (at = text.find("<class ", at)) != std::string_view::npos;) {
        const size_t close = text.find('>', at);
        if (close == std::string_view::npos) break;
        const std::string name = attribute(text.substr(at, close - at), "filename");
        size_t end = text.find("</class>", close);
        if (end == std::string_view::npos) end = text.size();
        at = close + 1;
        if (name.empty() || text[close - 1] == '/') continue;
        if (!files.contains(name)) order.push_back(name);
        std::map<u32, u64>& lines = files[name];
        for (size_t l = close; (l = text.find("<line ", l)) != std::string_view::npos && l < end;) {
            const size_t lc = text.find('>', l);
            if (lc == std::string_view::npos) break;
            const std::string_view tag = text.substr(l, lc - l);
            l = lc;
            const u32 n = static_cast<u32>(std::strtoul(attribute(tag, "number").c_str(), nullptr, 10));
            if (!n) continue;
            const u64 hits = std::strtoull(attribute(tag, "hits").c_str(), nullptr, 10);
            lines[n] = std::max(lines[n], hits);
        }
        at = end;
    }
    std::vector<std::pair<std::string, FileCoverage>> out;
    for (const std::string& name : order) {
        FileCoverage c;
        for (const auto& [n, count] : files[name]) (count ? c.hit : c.missed).push_back(n);
        finish(c);
        out.emplace_back(whole(name, base), std::move(c));
    }
    return out;
}

std::vector<std::pair<std::string, FileCoverage>> parse_gcov_text(std::string_view text, const std::string& dir) {
    std::vector<std::pair<std::string, FileCoverage>> out;
    FileCoverage* c = nullptr;
    std::string cwd = dir;
    for (size_t at = 0; at < text.size();) {
        size_t end = text.find('\n', at);
        if (end == std::string_view::npos) end = text.size();
        std::string_view l = text.substr(at, end - at);
        at = end + 1;
        // "    count:  line:source", the count "-" (no code), "#####" (none ran it), "=====" (only by an exception's path).
        const size_t c1 = l.find(':');
        if (c1 == std::string_view::npos) continue;
        const size_t c2 = l.find(':', c1 + 1);
        if (c2 == std::string_view::npos) continue;
        std::string_view count = l.substr(0, c1), num = l.substr(c1 + 1, c2 - c1 - 1);
        while (!count.empty() && count.front() == ' ') count.remove_prefix(1);
        while (!num.empty() && num.front() == ' ') num.remove_prefix(1);
        u32 n = 0;
        std::from_chars(num.data(), num.data() + num.size(), n);
        if (n == 0) {  // a heading: the file's name, where it ran
            const std::string_view rest = l.substr(c2 + 1);
            if (rest.starts_with("Source:")) {
                const std::string path = whole(std::string(rest.substr(7)), cwd);
                c = nullptr;
                if (path.empty() || path.starts_with("/usr/") || path.find("/include/c++/") != std::string::npos) continue;  // (the system's headers)
                for (auto& [p, f] : out)
                    if (p == path) c = &f;
                if (!c) c = &out.emplace_back(path, FileCoverage{}).second;
            }
            continue;
        }
        if (!c || count == "-") continue;
        const bool ran = count != "#####" && count != "=====" && !count.starts_with('0');
        // (A file's lines given again, by another object or a header's other users: run if any ran it.)
        if (ran) {
            std::erase(c->missed, n);
            if (std::ranges::find(c->hit, n) == c->hit.end()) c->hit.push_back(n);
        } else if (std::ranges::find(c->hit, n) == c->hit.end() && std::ranges::find(c->missed, n) == c->missed.end()) {
            c->missed.push_back(n);
        }
    }
    for (auto& [p, f] : out) finish(f);
    return out;
}

CoverageKind coverage_kind(std::string_view text) {
    const auto has = [](std::string_view in, std::string_view what) { return in.find(what) != std::string_view::npos; };
    const size_t first = text.find_first_not_of(" \t\r\n");
    const std::string_view t = first == std::string_view::npos ? std::string_view() : text.substr(first);
    if (t.starts_with('{')) {
        if (has(t, "\"gcc_version\"") || has(t, "\"format_version\"")) return CoverageKind::kGcovJson;
        return has(t, "\"executed_lines\"") ? CoverageKind::kCoveragePy : CoverageKind::kNone;
    }
    if (t.starts_with('<')) return has(t, "<coverage") && has(t, "<class ") ? CoverageKind::kCobertura : CoverageKind::kNone;
    if (has(t, ":    0:Source:") || has(t, ":0:Source:")) return CoverageKind::kGcovText;
    return t.starts_with("TN:") || t.starts_with("SF:") || has(t, "\nSF:") ? CoverageKind::kLcov : CoverageKind::kNone;
}

std::vector<std::pair<std::string, FileCoverage>> parse_coverage(CoverageKind kind, std::string_view text, const std::string& dir) {
    switch (kind) {
        case CoverageKind::kLcov: return parse_lcov(text, dir);
        case CoverageKind::kGcovJson: return parse_gcov_json(text, dir);
        case CoverageKind::kGcovText: return parse_gcov_text(text, dir);
        case CoverageKind::kCoveragePy: return parse_coverage_py(text, dir);
        case CoverageKind::kCobertura: return parse_cobertura(text, dir);
        case CoverageKind::kNone: break;
    }
    return {};
}

std::vector<std::pair<std::string, FileCoverage>> parse_coverage_file(std::string_view text, const std::string& dir, std::string* kind) {
    constexpr const char* kNames[] = {"", "lcov", "gcov's JSON", "gcov's text", "coverage.py's JSON", "Cobertura"};  // (as CoverageKind has them)
    const CoverageKind k = coverage_kind(text);
    *kind = kNames[static_cast<size_t>(k)];
    return parse_coverage(k, text, dir);
}

std::vector<TestCase> parse_framework_list(std::string_view framework, std::string_view text, const std::string& group, const std::string& dir, const std::string& program,
                                           const std::string& cwd) {
    std::vector<TestCase> out;
    const CppTests* f = cpp_tests(framework);
    if (!f) return out;
    auto add = [&](std::string id, std::string name, std::string in) {
        if (id.empty()) return;
        for (const TestCase& t : out)
            if (t.id == id) return;
        TestCase c;
        c.runner = TestCase::kFramework;
        c.framework = std::string(framework);
        c.id = std::move(id);
        c.name = std::move(name);
        c.group = std::move(in);
        c.dir = dir;
        c.cwd = cwd;
        c.command = {program};
        for (std::string& a : framework_args(framework, {c.id}, {})) c.command.push_back(std::move(a));
        out.push_back(std::move(c));
    };
    auto lines = [&](auto each) {
        for (size_t at = 0; at < text.size();) {
            size_t end = text.find('\n', at);
            if (end == std::string_view::npos) end = text.size();
            std::string_view l = text.substr(at, end - at);
            at = end + 1;
            if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
            each(l);
        }
    };
    if (f->listing == CppTests::kSuites) {
        std::string suite;
        lines([&](std::string_view l) {
            const size_t hash = l.find("  #");  // ("  # GetParam() = 1", "  # TypeParam = int")
            if (hash != std::string_view::npos) l = l.substr(0, hash);
            while (!l.empty() && l.back() == ' ') l.remove_suffix(1);
            if (l.empty()) return;
            if (l[0] != ' ') {
                suite = std::string(l.ends_with('.') ? l.substr(0, l.size() - 1) : l);
                return;
            }
            const size_t a = l.find_first_not_of(' ');
            if (suite.empty() || a == std::string_view::npos) return;
            const std::string name(l.substr(a));
            add(suite + "." + name, name, group + ": " + suite);
        });
        return out;
    }
    if (f->listing == CppTests::kJsonOrNames) {
        // (Catch2's last line: "3 test cases", "1 matching test case".)
        const auto counts_cases = [](std::string_view l) {
            const size_t n = l.find_first_not_of("0123456789");
            return n != 0 && n != std::string_view::npos && (l.substr(n) == " test case" || l.substr(n) == " test cases" || l.substr(n) == " matching test case" || l.substr(n) == " matching test cases");
        };
        const size_t first = text.find_first_not_of(" \t\r\n");
        if (first != std::string_view::npos && text[first] == '{') {
            json::Doc doc;
            if (doc.parse(std::string(text.substr(first))))
                for (const json::Value t : doc.root()["listings"]["tests"]) add(std::string(t["name"].str()), std::string(t["name"].str()), group);
            return out;
        }
        lines([&](std::string_view l) {
            while (!l.empty() && l.back() == ' ') l.remove_suffix(1);
            // (--verbosity quiet: the names alone. Otherwise its headings and tags, which are not names.)
            if (l.empty() || l.starts_with("All available") || l.starts_with("Matching test") || counts_cases(l) ||
                l.starts_with("      [") || (l.starts_with("  ") && l.find('[') == 2))
                return;
            const std::string name(l.substr(l.find_first_not_of(' ')));
            add(name, name, group);
        });
        return out;
    }
    if (f->listing == CppTests::kBetweenRules) {
        int state = 0;  // (1: its heading "listing all test case names" seen; 2: past the rule under it, the names; 3: past the next)
        lines([&](std::string_view l) {
            if (l.starts_with("=====")) {
                if (state == 1 || state == 2) ++state;
                return;
            }
            if (l.find("listing all test case names") != std::string_view::npos) state = 1;
            if (state != 2 || l.empty() || l.starts_with("[doctest]")) return;
            add(std::string(l), std::string(l), group);
        });
    }
    return out;
}

std::vector<std::string> framework_args(std::string_view framework, const std::vector<std::string>& ids, const std::string& report) {
    std::vector<std::string> out;
    const CppTests* f = cpp_tests(framework);
    if (!f) return out;
    if (!ids.empty()) {
        std::string all(f->filter);
        for (size_t i = 0; i < ids.size(); ++i) {
            if (i) all += f->between;
            for (const char c : ids[i]) {
                if (f->escaped.find(c) != std::string_view::npos) all += '\\';
                all += c;
            }
        }
        out.push_back(std::move(all));
    }
    if (report.empty()) return out;
    for (const std::string_view a : f->report)
        if (!a.empty()) out.emplace_back(a);
    out.back() += report;
    return out;
}

namespace {

// The macros that define a test, and how each says its name: `suite`, two
// words, (Suite, Name); else the text at argument `at`.
struct TestMacro {
    std::string_view name;
    bool suite = false;
    u8 at = 0;
    CppTestDef::Kind kind = CppTestDef::kName;
    std::string_view lead = {};  // (what the library puts before the name)
};
constexpr TestMacro kTestMacros[] = {
    {"TEST", true}, {"TEST_F", true}, {"TEST_P", true}, {"TYPED_TEST", true}, {"TYPED_TEST_P", true}, {"GTEST_TEST", true},
    {"TEST_CASE"}, {"TEST_CASE_METHOD", false, 1}, {"TEST_CASE_FIXTURE", false, 1}, {"TEST_CASE_PERSISTENT_FIXTURE", false, 1}, {"METHOD_AS_TEST_CASE", false, 1},
    {"SCENARIO", false, 0, CppTestDef::kName, "Scenario: "}, {"SCENARIO_METHOD", false, 1, CppTestDef::kName, "Scenario: "},
    {"TEMPLATE_TEST_CASE", false, 0, CppTestDef::kTemplate}, {"TEMPLATE_TEST_CASE_SIG", false, 0, CppTestDef::kTemplate}, {"TEMPLATE_LIST_TEST_CASE", false, 0, CppTestDef::kTemplate},
    {"TEMPLATE_PRODUCT_TEST_CASE", false, 0, CppTestDef::kTemplate}, {"TEMPLATE_PRODUCT_TEST_CASE_SIG", false, 0, CppTestDef::kTemplate},
    {"TEMPLATE_TEST_CASE_METHOD", false, 1, CppTestDef::kTemplate}, {"TEMPLATE_TEST_CASE_METHOD_SIG", false, 1, CppTestDef::kTemplate}, {"TEMPLATE_LIST_TEST_CASE_METHOD", false, 1, CppTestDef::kTemplate},
    {"TEMPLATE_PRODUCT_TEST_CASE_METHOD", false, 1, CppTestDef::kTemplate}, {"TEMPLATE_PRODUCT_TEST_CASE_METHOD_SIG", false, 1, CppTestDef::kTemplate},
    {"TEST_CASE_TEMPLATE", false, 0, CppTestDef::kTemplate}, {"TEST_CASE_TEMPLATE_DEFINE", false, 0, CppTestDef::kTemplate},
};

// A C++ text's place moved past white space and comments.
size_t past_blank(std::string_view t, size_t i) {
    for (; i < t.size(); ++i) {
        if (t.substr(i, 2) == "//") {
            i = std::min(t.find('\n', i), t.size());
        } else if (t.substr(i, 2) == "/*") {
            const size_t end = t.find("*/", i + 2);
            i = end == std::string_view::npos ? t.size() : end + 1;
        } else if (t[i] != ' ' && t[i] != '\t' && t[i] != '\r' && t[i] != '\n' && t[i] != '\\') {
            break;
        }
    }
    return std::min(i, t.size());
}

// Past the literal at i (a string, a raw one from its R, a character);
// *said: what a string says.
size_t past_literal(std::string_view t, size_t i, std::string* said) {
    if (t[i] == 'R') {
        const size_t open = t.find('(', i);
        if (open == std::string_view::npos) return t.size();
        const std::string end = ")" + std::string(t.substr(i + 2, open - i - 2)) + "\"";
        const size_t at = t.find(end, open);
        if (said) *said += t.substr(open + 1, at == std::string_view::npos ? at : at - open - 1);
        return at == std::string_view::npos ? t.size() : at + end.size();
    }
    const char q = t[i];
    for (++i; i < t.size() && t[i] != q && t[i] != '\n'; ++i) {
        if (t[i] == '\\' && i + 1 < t.size()) {
            ++i;
            if (said) *said += t[i] == 'n' ? '\n' : t[i] == 't' ? '\t' : t[i];
        } else if (said) {
            *said += t[i];
        }
    }
    return i < t.size() && t[i] == q ? i + 1 : i;  // (never closed: to the line's end, as 1'000's)
}
bool literal_at(std::string_view t, size_t i) { return t[i] == '"' || t[i] == '\'' || t.substr(i, 2) == "R\""; }

// Whether `suite`.`name` is what a GoogleTest test's name is made of: its
// instantiation, its type and its parameter's apart ("Inst/Suite/0.Name/3",
// CMake's "Suite.Name<int>").
bool suite_test_is(std::string_view id, std::string_view suite, std::string_view name) {
    for (size_t at = 0; (at = id.find(suite, at)) != std::string_view::npos; ++at) {
        if (at && id[at - 1] != '/' && id[at - 1] != '.' && id[at - 1] != ':' && id[at - 1] != ' ') continue;
        size_t p = at + suite.size();
        if (p < id.size() && id[p] == '/') p = id.find('.', p);
        if (p >= id.size() || id[p] != '.' || id.substr(p + 1, name.size()) != name) continue;
        p += 1 + name.size();
        if (p == id.size() || id[p] == '/' || id[p] == '<') return true;
    }
    return false;
}

// The start of an argument that names the tests to run ("--gtest_filter=",
// "-tc="), and what goes between two names; "" when it does not start so.
std::string_view filter_of(std::string_view argument, char* between = nullptr) {
    for (const CppTests& f : kCppTests)
        for (const std::string_view lead : {f.filter, f.short_filter})
            if (!lead.empty() && argument.starts_with(lead)) {
                if (between) *between = f.between;
                return lead;
            }
    return {};
}

// What a test is called by its own library: a program's own test's name;
// for one CTest has, the name CTest gives its program to run it alone.
std::string library_name(const TestCase& t) {
    if (t.runner == TestCase::kFramework) return t.id;
    if (t.command.size() < 2) return {};
    std::string_view a = t.command[1];
    a.remove_prefix(filter_of(a).size());
    if (a.starts_with('-')) return {};
    std::string out;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i] == '\\' && i + 1 < a.size()) ++i;
        out += a[i];
    }
    return out;
}

}  // namespace

std::vector<CppTestDef> find_cpp_tests(std::string_view text) {
    std::vector<CppTestDef> out;
    u32 line = 0;
    size_t counted = 0;
    bool fresh = true;  // (nothing but white space before it on its line)
    for (size_t i = 0; i < text.size();) {
        if (const size_t p = past_blank(text, i); p != i) {
            fresh = fresh || text.substr(i, p - i).find('\n') != std::string_view::npos;
            i = p;
            continue;
        }
        if (literal_at(text, i)) {
            i = past_literal(text, i, nullptr);
            fresh = false;
            continue;
        }
        if (!word_char(text[i])) {
            fresh = text[i] == '}' || text[i] == '{' || text[i] == ';';  // (one after another on a line)
            ++i;
            continue;
        }
        const size_t from = i;
        while (i < text.size() && word_char(text[i])) ++i;
        if (!std::exchange(fresh, false)) continue;
        std::string_view word = text.substr(from, i - from);
        if (word.starts_with("CATCH_") || word.starts_with("DOCTEST_")) word.remove_prefix(word.find('_') + 1);  // (their macros with a prefix)
        const auto m = std::ranges::find(kTestMacros, word, &TestMacro::name);
        if (m == std::end(kTestMacros)) continue;
        size_t p = past_blank(text, i);
        if (p >= text.size() || text[p] != '(') continue;
        auto ident = [&] {
            p = past_blank(text, p);
            const size_t b = p;
            while (p < text.size() && word_char(text[p])) ++p;
            return text.substr(b, p - b);
        };
        ++p;
        CppTestDef d;
        d.kind = m->suite ? CppTestDef::kSuite : m->kind;
        const size_t first = p;
        if (m->suite) {
            const std::string_view suite = ident();
            p = past_blank(text, p);
            if (suite.empty() || p >= text.size() || text[p] != ',') continue;
            ++p;
            const std::string_view name = ident();
            if (name.empty()) continue;
            d.name = std::string(suite) + "." + std::string(name);
            d.in = std::string(suite);
        } else {
            // (Past the arguments before it, their own commas in brackets.)
            int deep = 0;
            u8 at = 0;
            for (; p < text.size() && at < m->at; p = past_blank(text, p)) {
                if (literal_at(text, p)) {
                    p = past_literal(text, p, nullptr);
                    continue;
                }
                const char c = text[p];
                if (c == '(' || c == '{' || c == '[' || c == '<') ++deep;
                else if (c == ')' || c == '}' || c == ']' || c == '>') --deep;
                else if (c == ',' && deep == 0) ++at;
                if (deep < 0) break;
                ++p;
            }
            for (p = past_blank(text, p); p < text.size() && literal_at(text, p) && text[p] != '\''; p = past_blank(text, p)) p = past_literal(text, p, &d.name);  // ("two" "pieces")
            if (d.name.empty()) continue;
            d.name.insert(0, m->lead);
            if (m->at) {  // (its fixture, before the name; METHOD_AS_TEST_CASE has "Class::method" there)
                const size_t b = past_blank(text, first);
                size_t e = b;
                while (e < text.size() && (word_char(text[e]) || text[e] == ':')) ++e;
                d.in = std::string(text.substr(b, e - b));
                if (m->name == "METHOD_AS_TEST_CASE") d.in.resize(std::min(d.in.size(), d.in.rfind("::")));
            }
        }
        line += static_cast<u32>(std::count(text.begin() + static_cast<std::ptrdiff_t>(counted), text.begin() + static_cast<std::ptrdiff_t>(from), '\n'));
        counted = from;
        d.line = line;
        out.push_back(std::move(d));
        i = p;
    }
    return out;
}

TestClass cpp_class_around(std::string_view text, u32 line) {
    const std::vector<CppTestDef> defs = find_cpp_tests(text);
    TestClass out;
    u32 from = 0;  // (the test at or above the line: a class written after it is the next ones')
    for (const CppTestDef& d : defs)
        if (d.line <= line) out.name = d.in, from = d.line + 1;
    u32 at = 0;
    for (const std::string_view l : str_split(text, '\n')) {
        if (at > line) break;
        if (at++ < from) continue;
        std::string_view s = str_trim(l, " \t\r");
        if (!s.starts_with("class ") && !s.starts_with("struct ")) continue;
        s = str_trim(s.substr(s.find(' ')), " \t");
        size_t n = 0;
        while (n < s.size() && word_char(s[n])) ++n;
        if (n && std::ranges::find(defs, s.substr(0, n), &CppTestDef::in) != defs.end()) out.name = std::string(s.substr(0, n));
    }
    if (out.name.empty()) return out;
    for (const CppTestDef& d : defs)
        if (d.in == out.name) out.lines.push_back(d.line);
    return out;
}

bool cpp_test_is(const CppTestDef& d, const TestCase& t) {
    if (t.runner != TestCase::kCTest && t.runner != TestCase::kFramework && t.runner != TestCase::kOutput) return false;
    const std::string own = library_name(t);
    for (const std::string_view id : {std::string_view(own), std::string_view(t.id)}) {
        if (id.empty()) continue;
        if (d.kind == CppTestDef::kSuite) {
            const size_t dot = d.name.find('.');
            if (suite_test_is(id, std::string_view(d.name).substr(0, dot), std::string_view(d.name).substr(dot + 1))) return true;
        } else if (d.kind == CppTestDef::kTemplate) {
            // ("name - int", Catch2's; "name<int>", doctest's)
            if (id.starts_with(d.name) && (id.substr(d.name.size()).starts_with(" - ") || id.substr(d.name.size()).starts_with("<"))) return true;
        } else if (id == d.name || id.ends_with("." + d.name) || id.ends_with("/" + d.name)) {
            return true;
        }
    }
    return false;
}

std::vector<std::string> cases_command(const std::vector<const TestCase*>& cases) {
    if (cases.empty() || cases[0]->command.size() < 2) return {};
    std::vector<std::string> out = cases[0]->command;
    char between = ',';
    const std::string_view lead = filter_of(out[1], &between);
    if (lead.empty() && out[1].starts_with('-')) return {};
    for (size_t i = 1; i < cases.size(); ++i) {
        const std::vector<std::string>& c = cases[i]->command;
        if (c.size() != out.size() || c[0] != out[0] || !c[1].starts_with(lead) || (lead.empty() && c[1].starts_with('-'))) return {};
        out[1] += between + c[1].substr(lead.size());
    }
    return out;
}

std::string_view cpp_test_library(std::string_view text) {
    for (size_t at = 0; (at = text.find("#include", at)) != std::string_view::npos; ++at) {
        const std::string_view l = text.substr(at, text.find('\n', at) - at);
        for (const CppTests& f : kCppTests)
            for (const std::string_view word : f.includes)
                if (!word.empty() && l.find(word) != std::string_view::npos) return f.name;
    }
    return {};
}

namespace {

using PythonClasses = std::vector<std::pair<size_t, std::string>>;  // (how far in each is, its name)

std::string python_word(std::string_view from, size_t at) {
    while (at < from.size() && from[at] == ' ') ++at;
    size_t end = at;
    while (end < from.size() && word_char(from[end])) ++end;
    return std::string(from.substr(at, end - at));
}

// Each line of a Python file, from its first word on, with the classes it is
// in, from the outside in (a class's own line in it too). Lines in a string
// over several are passed over: how far in they are says nothing.
template <class Fn>
void each_python_line(std::string_view text, Fn fn) {
    PythonClasses classes;
    std::string_view open;  // (the quotes of the string a line begins in)
    u32 line = 0;
    for (size_t at = 0; at < text.size(); ++line) {
        size_t end = text.find('\n', at);
        if (end == std::string_view::npos) end = text.size();
        const std::string_view l = text.substr(at, end - at);
        at = end + 1;
        const bool inside = !open.empty();
        for (size_t i = 0; i < l.size();) {
            if (!open.empty()) {
                if (l[i] == '\\') i += 2;
                else if (l.substr(i).starts_with(open)) i += open.size(), open = {};
                else ++i;
                continue;
            }
            if (l[i] == '#') break;
            if (l[i] != '"' && l[i] != '\'') {
                ++i;
                continue;
            }
            const std::string_view three = l[i] == '"' ? "\"\"\"" : "\'\'\'";
            open = l.substr(i).starts_with(three) ? three : three.substr(0, 1);
            i += open.size();
        }
        if (open.size() == 1) open = {};  // (one that ends with its line)
        if (inside) {
            fn(line, std::string_view{}, classes);
            continue;
        }
        size_t i = 0;
        while (i < l.size() && (l[i] == ' ' || l[i] == '\t')) ++i;
        const std::string_view s = l.substr(i);
        if (!s.empty() && s != "\r" && !s.starts_with('#') && !s.starts_with(')'))  // (a ")": the end of a class's bases over several lines)
            while (!classes.empty() && i <= classes.back().first) classes.pop_back();
        if (s.starts_with("class ")) classes.emplace_back(i, python_word(s, 6));
        fn(line, s, classes);
    }
}

}  // namespace

std::vector<std::pair<u32, std::string>> find_test_defs(std::string_view text, bool python) {
    std::vector<std::pair<u32, std::string>> out;
    if (!python) {
        for (CppTestDef& d : find_cpp_tests(text)) out.emplace_back(d.line, std::move(d.name));
        return out;
    }
    // (Python: the classes the lines are in, from the outside in, as pytest
    // names their tests. Which of them it collects is its to say: Test*, and
    // unittest's of any name, whose TestCase may be a base's in another file.)
    each_python_line(text, [&](u32 line, std::string_view d, const PythonClasses& classes) {
        if (d.starts_with("async ")) d.remove_prefix(6);
        if (!d.starts_with("def ")) return;
        const std::string name = python_word(d, 4);
        if (!name.starts_with("test")) return;
        std::string id;
        for (const auto& [in, cls] : classes) id += cls + "::";
        out.emplace_back(line, id + name);
    });
    return out;
}

std::string python_class_around(std::string_view text, u32 line) {
    std::string out;
    each_python_line(text, [&](u32 at, std::string_view, const PythonClasses& classes) {
        if (at > line) return;
        out.clear();
        for (const auto& [in, cls] : classes) out += (out.empty() ? "" : "::") + cls;
    });
    return out;
}

std::vector<Suspect> ochiai(const std::vector<SpectrumRun>& runs) {
    u32 all_failed = 0;
    for (const SpectrumRun& r : runs) all_failed += r.failed;
    std::map<std::pair<std::string, u32>, std::pair<u32, u32>> count;  // (file, line): (failing, passing) runs that ran it
    for (const SpectrumRun& r : runs)
        for (const auto& [path, c] : r.cov)
            for (const u32 l : c.hit) {
                auto& [f, p] = count[{path, l}];
                (r.failed ? f : p) += 1;
            }
    std::vector<Suspect> out;
    if (!all_failed) return out;
    for (const auto& [at, n] : count) {
        if (!n.first) continue;  // (no failing run ran it: 0)
        out.push_back({at.first, at.second, static_cast<double>(n.first) / std::sqrt(static_cast<double>(all_failed) * static_cast<double>(n.first + n.second)), n.first, n.second});
    }
    std::ranges::stable_sort(out, [](const Suspect& a, const Suspect& b) {
        if (a.score != b.score) return a.score > b.score;
        return a.passed < b.passed;
    });
    return out;
}

std::vector<std::pair<std::string, std::vector<u32>>> lines_only_in(const SpectrumRun& one, const std::vector<const SpectrumRun*>& others) {
    std::vector<std::pair<std::string, std::vector<u32>>> out;
    for (const auto& [path, c] : one.cov) {
        std::set<u32> ran;
        for (const SpectrumRun* o : others)
            if (const auto it = o->cov.find(path); it != o->cov.end()) ran.insert(it->second.hit.begin(), it->second.hit.end());
        std::vector<u32> only;
        for (const u32 l : c.hit)
            if (!ran.contains(l)) only.push_back(l);
        if (!only.empty()) out.emplace_back(path, std::move(only));
    }
    std::ranges::sort(out);
    return out;
}

std::vector<HypoStats> parse_hypothesis_observed(std::string_view jsonl, double since) {
    std::vector<HypoStats> out;
    std::map<std::string, size_t> at;
    std::map<std::string, std::set<std::string>> seen;
    std::map<std::string, std::map<std::string, u32>> events, phases;
    std::map<std::string, std::map<std::string, size_t>> preds;
    std::map<std::string, std::map<std::string, double>> targets;
    for (size_t pos = 0; pos < jsonl.size();) {
        size_t end = jsonl.find('\n', pos);
        if (end == std::string_view::npos) end = jsonl.size();
        const std::string_view line = jsonl.substr(pos, end - pos);
        pos = end + 1;
        if (line.find("\"test_case\"") == std::string_view::npos) continue;
        json::Doc doc;
        if (!doc.parse(std::string(line))) continue;
        const json::Value o = doc.root();
        if (o["type"].str() != "test_case" || o["run_start"].number() + 1e-6 < since) continue;
        const std::string prop(o["property"].str());
        if (prop.empty()) continue;
        auto [it, fresh] = at.try_emplace(prop, out.size());
        if (fresh) out.push_back({}), out.back().property = prop;
        HypoStats& h = out[it->second];
        ++h.cases;
        const std::string_view status = o["status"].str();
        if (status == "passed") ++h.passed;
        else if (status == "failed") ++h.failed;
        else ++h.gave_up;
        if (seen[prop].insert(std::string(o["representation"].str())).second) ++h.unique;
        for (const json::Value f : o["features"]) {
            const std::string key(f.key());
            if (key.starts_with("target:")) {
                const double v = f.number();
                auto& best = targets[prop];
                const std::string label = key.substr(7);
                if (const auto b = best.find(label); b == best.end() || v > b->second) best[label] = v;
            } else {
                // (an event with a payload: "event: payload")
                const std::string v(f.str());
                events[prop][v.empty() ? key : key + ": " + v] += 1;
            }
        }
        for (const json::Value t : o["timing"])
            if (t.key().starts_with("execute:")) h.seconds += t.number();
        std::string how(o["how_generated"].str());
        if (how.starts_with("during ")) how = how.substr(7);
        if (how.ends_with(" phase")) how.resize(how.size() - 6);
        if (!how.empty()) phases[prop][how] += 1;
        for (const json::Value p : o["metadata"]["predicates"]) {
            const std::string key(p.key());
            auto& idx = preds[prop];
            auto [pi, pf] = idx.try_emplace(key, h.predicates.size());
            if (pf) h.predicates.push_back({key, 0, 0});
            h.predicates[pi->second].satisfied += static_cast<u32>(p["satisfied"].number());
            h.predicates[pi->second].unsatisfied += static_cast<u32>(p["unsatisfied"].number());
        }
    }
    for (HypoStats& h : out) {
        for (const auto& [k, n] : events[h.property]) h.events.emplace_back(k, n);
        std::ranges::stable_sort(h.events, [](const auto& a, const auto& b) { return a.second > b.second; });
        for (const auto& [k, v] : targets[h.property]) h.targets.emplace_back(k, v);
        for (const auto& [k, n] : phases[h.property]) h.phases.emplace_back(k, n);
    }
    return out;
}

std::string hypo_summary(const HypoStats& h) {
    std::string s = std::to_string(h.cases) + (h.cases == 1 ? " case" : " cases");
    if (h.unique != h.cases) s += ", " + std::to_string(h.unique) + " unique";
    if (h.gave_up) s += ", " + std::to_string(h.gave_up) + " gave up";
    if (h.failed) s += ", " + std::to_string(h.failed) + " failed";
    return s;
}

}  // namespace blit

// JavaScript and TypeScript projects as blit reads them (jstests.hpp,
// jsproject.hpp, langdebug.hpp): a package.json, which runner a folder uses,
// what the two runners list, the tests in a file's text, the names given to
// -t, and both reports, each as Vitest 5 and Jest 30 wrote them.
#include <cstdio>
#include <regex>
#include <string>

#include "buildscan.hpp"
#include "jsproject.hpp"
#include "jstests.hpp"
#include "langdebug.hpp"
#include "tests.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string defs(std::string_view text) {
    std::string out;
    for (const JsTestDef& d : find_js_tests(text)) out += (out.empty() ? "" : " | ") + std::to_string(d.line + 1) + (d.suite ? " suite " : " ") + js_shown(d.names);
    return out;
}

static std::string matches(std::string_view text) {
    std::string out;
    for (const JsTestDef& d : find_js_tests(text)) out += (out.empty() ? "" : " | ") + js_shown(d.match);
    return out;
}

static std::string words(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& s : v) out += (out.empty() ? "" : " ") + s;
    return out;
}

static std::string outcomes(std::string_view report) {
    std::vector<JsOutcome> v;
    if (!parse_js_report(report, &v)) return "no report";
    std::string out;
    for (const JsOutcome& o : v) {
        out += (out.empty() ? "" : " | ") + o.file + " " + js_shown(o.names) + (o.result == TestCase::kPassed ? " passed" : o.result == TestCase::kFailed ? " failed" : " skipped");
        if (o.result == TestCase::kFailed) out += " " + o.fail_path + ":" + std::to_string(o.fail_line) + ":" + std::to_string(o.fail_col) + " (" + o.message + ")";
    }
    return out;
}

static std::string describe_around(u32 line) {
    const TestClass c = js_class_around("describe('cart', () => {\n  it('adds', () => {\n  })\n  describe('tax', () => {\n    it('rounds', () => {})\n  })\n  it('empties', () => {\n  })\n})\ntest('alone', () => {\n})\n", line);
    std::string out = c.name + ":";
    for (const u32 l : c.lines) out += " " + std::to_string(l);
    return out;
}

int main() {
    check("the describe around a line", describe_around(0) + ", " + describe_around(2) + ", " + describe_around(4) + ", " + describe_around(7) + ", " + describe_around(10), "cart: 0, cart: 0, cart > tax: 3, cart: 0, :");
    // ---- a package.json, and which runner it means
    PackageJson p;
    parse_package_json(R"({"name":"app","workspaces":["packages/*"],"dependencies":{"left":"1"},"devDependencies":{"vitest":"^5"}})", &p);
    check("a package's name, packages and workspaces", p.name + " " + words(p.packages) + " " + words(p.workspaces), "app left vitest packages/*");
    parse_package_json(R"({"workspaces":{"packages":["a","b"]}})", &p);
    check("Yarn's form of workspaces", words(p.workspaces), "a b");
    check("not JSON", parse_package_json("{", &p) ? "read" : "refused", "refused");
    auto used = [](std::string_view text, const std::vector<std::string>& files) {
        std::string out;
        for (const JsRunner& r : js_runners())
            if (js_runner_used(r, text, files)) out += std::string(out.empty() ? "" : " ") + r.name;
        return out;
    };
    check("Vitest among its packages", used(R"({"devDependencies":{"vitest":"1"}})", {}), "Vitest");
    check("Jest's settings in package.json", used(R"({"jest":{"testEnvironment":"node"}})", {}), "Jest");
    check("a configuration file and no package.json", used("", {"vitest.config.ts"}), "Vitest");
    check("both", used(R"({"devDependencies":{"vitest":"1","jest":"1"}})", {}), "Vitest Jest");
    check("neither", used(R"({"devDependencies":{"mocha":"1"}})", {"webpack.config.js"}), "");

    // ---- the lists
    std::vector<std::string> files;
    check("Vitest's list", parse_js_list("[\n  {\n    \"file\": \"/p/a.test.ts\"\n  },\n  {\"file\": \"/p/b.test.ts\"}\n]\n", &files) ? words(files) : "none", "/p/a.test.ts /p/b.test.ts");
    check("Jest's, a notice before it", parse_js_list("jest-haste-map: [warn] twice\n[\"/p/a.test.js\"]\n", &files) ? words(files) : "none", "/p/a.test.js");
    check("an empty one", parse_js_list("[]\n", &files) ? "read " + words(files) : "none", "read ");
    check("no list", parse_js_list("Error: no config\n", &files) ? "read" : "none", "none");
    std::string named;
    for (const char* f : {"/p/a.test.ts", "/p/a.spec.jsx", "/p/__tests__/a.js", "/p/a.ts", "/p/a.test.md", "/p/a.test.d.ts"}) named += js_test_file(f) ? "1" : "0";
    check("test files by their names", named, "111000");

    // ---- the tests in a file
    check("suites and tests, nested", defs("import { it } from 'vitest'\ndescribe('math', () => {\n  it('adds', () => {})\n  describe(\"deep\", () => {\n    test(`x`, () => {})\n  })\n  it('subs', () => {})\n})\ntest('alone', () => {})\n"),
          "2 suite math | 3 math > adds | 4 suite math > deep | 5 math > deep > x | 7 math > subs | 9 alone");
    check("modifiers", defs("describe.skip('a', () => {\n  it.only('b', () => {})\n  test.concurrent.skip('c', async () => {})\n  it.todo('d')\n  it.skipIf(process.env.CI)('e', () => {})\n  xit('f', () => {})\n})\n"),
          "1 suite a | 2 a > b | 3 a > c | 4 a > d | 5 a > e | 6 a > f");
    check("tables of cases", matches("it.each([[1, 2], ['(', ')']])('adds %i and %s: 100%%', (a, b) => {})\ntest.each`\n a | b\n ${1} | ${2}\n`('$a.x is $b!', () => {})\nit.each<Row>([{ n: 1 }])('n $n', () => {})\n"),
          "adds \xE2\x80\xA6 and \xE2\x80\xA6: 100% | \xE2\x80\xA6 is \xE2\x80\xA6! | n \xE2\x80\xA6");
    check("a template's value, and a name known only as it runs", matches("for (const k of ks) test(`does ${k + `}`} well`, () => {})\ndescribe(Counter, () => { it('x', () => {}) })\n"),
          "does \xE2\x80\xA6 well | \xE2\x80\xA6 | \xE2\x80\xA6 > x");
    check("not tests", defs("// it('no', () => {})\n/* test('no') */\nconst s = \"it('no')\"; const r = /it('no')/g;\nsubmit('no'); page.test('no'); it.extend({}); const test = 3; const x = a / b; it('yes', () => {})\ntest.beforeEach(() => {})\nafter(test)\n"),
          "4 yes");
    check("an apostrophe in JSX's text", defs("it('a', () => { render(<p>Don't</p>) })\nit('b', () => {})\n"), "1 a | 2 b");
    check("a quote in a name", defs("it('doesn\\'t', () => {})\n"), "1 doesn't");
    check("cut off", defs("describe('a', () => { it('b"), "1 suite a");

    // ---- the names given to -t
    const std::string one = js_names_pattern({{"add (small)", "adds 1.5"}});
    check("one test's names", one, "^(add \\(small\\)( >)? adds 1\\.5)$");
    const std::regex re(one, std::regex::ECMAScript);
    check("as both runners join them", std::string(std::regex_search("add (small) > adds 1.5", re) ? "1" : "0") + (std::regex_search("add (small) adds 1.5", re) ? "1" : "0") + (std::regex_search("add (small) adds 1.5 more", re) ? "1" : "0"), "110");
    check("two, one of a table", js_names_pattern({{"a"}, {std::string("n ") + kJsAny}}), "^(a|n .*)$");
    check("a table's case fits its test", std::string(js_names_fit({"s", std::string("each ") + kJsAny + " and " + kJsAny}, {"s", "each 1 and 2"}) ? "1" : "0") + (js_names_fit({"s", "each"}, {"s", "each 1"}) ? "1" : "0"), "10");

    // ---- the commands
    std::string runs;
    for (const JsRunner& r : js_runners()) runs += std::string(r.package) + " " + words(r.run({"a.test.ts"}, "^(x)$", "/t/r.json", "/t/cov")) + "\n" + words(r.debug("a.test.ts", "^(x)$")) + "\n";
    check("each runner's words", runs,
          "vitest run a.test.ts -t ^(x)$ --reporter=default --reporter=json --outputFile.json=/t/r.json --coverage.enabled --coverage.reporter=lcov --coverage.reportOnFailure --coverage.reportsDirectory=/t/cov\n"
          "run a.test.ts -t ^(x)$ --testTimeout=0 --hookTimeout=0 --no-file-parallelism\n"
          "jest --json --outputFile=/t/r.json --testLocationInResults -t ^(x)$ --coverage --coverageReporters=lcov --coverageDirectory=/t/cov --runTestsByPath a.test.ts\n"
          "--runInBand --testTimeout=100000000 -t ^(x)$ --runTestsByPath a.test.ts\n");

    // ---- the reports
    check("Vitest's report", outcomes(R"({"testResults":[{"assertionResults":[
{"ancestorTitles":["add"],"fullName":"add adds two","status":"passed","title":"adds two","duration":1.5,"failureMessages":[]},
{"ancestorTitles":["add"],"fullName":"add is wrong","status":"failed","title":"is wrong","duration":3,"failureMessages":["AssertionError: expected 3 to be 4 // Object.is equality\n    at /p/src/math.test.ts:8:23\n    at file:///p/node_modules/@vitest/runner/dist/index.js:146:14"]},
{"ancestorTitles":["add"],"fullName":"add later","status":"pending","title":"later","failureMessages":[]}],"status":"failed","message":"","name":"/p/src/math.test.ts"}]})"),
          "/p/src/math.test.ts add > adds two passed | /p/src/math.test.ts add > is wrong failed /p/src/math.test.ts:8:23 (AssertionError: expected 3 to be 4) | /p/src/math.test.ts add > later skipped");
    const std::string jest = R"J({"testResults":[{"assertionResults":[{"ancestorTitles":[],"fullName":"is wrong","status":"failed","title":"is wrong","duration":2,"location":{"column":1,"line":3},
"failureMessages":["Error: \u001b[2mexpect(\u001b[22m\u001b[31mreceived\u001b[39m\u001b[2m).\u001b[22mtoBe\u001b[2m(\u001b[22m\u001b[32mexpected\u001b[39m\u001b[2m)\u001b[22m\n\nExpected: \u001b[32m4\u001b[39m\nReceived: \u001b[31m3\u001b[39m\n    at helper (/p/lib/h.js:2:9)\n    at Object.<anonymous> (/p/a.test.js:4:21)\n    at new Promise (<anonymous>)"]}],"status":"failed","message":"","name":"/p/a.test.js"}]})J";
    check("Jest's report: its colours left out, the place in the test's own file", outcomes(jest), "/p/a.test.js is wrong failed /p/a.test.js:4:21 (Error: expect(received).toBe(expected))");
    check("a file that does not load", outcomes(R"({"testResults":[{"assertionResults":[],"status":"failed","message":"Cannot find module './nope'","name":"/p/a.test.ts"}]})"),
          "/p/a.test.ts  failed /p/a.test.ts:1:0 (Cannot find module './nope')");
    check("under Jest's heading", outcomes(R"({"testResults":[{"assertionResults":[],"status":"failed","message":"  ● Test suite failed to run\n\n    Jest encountered an unexpected token\n\n    More","name":"/p/a.test.ts"}]})"),
          "/p/a.test.ts  failed /p/a.test.ts:1:0 (Jest encountered an unexpected token)");
    check("not a report", outcomes("oops"), "no report");
    check("an ES module's place, a file's address: its %20 read",
          outcomes(R"({"testResults":[{"assertionResults":[{"ancestorTitles":[],"fullName":"t","status":"failed","title":"t","failureMessages":["Error: no\n    at file:///p/my%20app/a.test.mjs:5:7"]}],"status":"failed","message":"","name":"/p/my app/a.test.mjs"}]})"),
          "/p/my app/a.test.mjs t failed /p/my app/a.test.mjs:5:7 (Error: no)");

    // ---- the values compared
    std::vector<JsOutcome> v;
    parse_js_report(jest, &v);
    FailureValues fv;
    check("Jest's values", failure_values(v[0].text, &fv) ? fv.left_name + " " + fv.left + ", " + fv.right_name + " " + fv.right : "none", "expected 4, received 3");
    check("Vitest's values", failure_values("AssertionError: expected { a: 1 } to deeply equal { a: 2 }", &fv) ? fv.left_name + " " + fv.left + ", " + fv.right_name + " " + fv.right : "none",
          "expected { a: 2 }, received { a: 1 }");

    // ---- TypeScript's compiler, its errors read from a build's output (buildscan.hpp)
    const auto scanned = [](std::string_view output) {
        BuildScan scan("/p");
        scan.feed(output);
        scan.finish();
        std::string out;
        for (const BuildProblem& b : scan.found()) {
            out += (out.empty() ? "" : " | ") + b.path + ":" + std::to_string(b.line) + ":" + std::to_string(b.col) + " " + (b.severity == 1 ? "E " : "W ") + b.code + " " + b.message;
            for (const BuildNote& n : b.notes) out += " [" + n.path + ":" + std::to_string(n.line) + " " + n.message + "]";
        }
        return out;
    };
    check("tsc's errors, one with more lines", scanned("src/a.ts(2,14): error TS2322: Type 'string' is not assignable to type 'number'.\n"
                                                      "src/a.ts(6,3): error TS2345: Argument of type 'A' is not assignable to parameter of type 'B'.\n"
                                                      "  The types of 'b.c' are incompatible between these types.\n    Type 'string' is not assignable to type 'number'.\n"),
          "/p/src/a.ts:2:14 E TS2322 Type 'string' is not assignable to type 'number'. | /p/src/a.ts:6:3 E TS2345 Argument of type 'A' is not assignable to parameter of type 'B'. "
          "The types of 'b.c' are incompatible between these types. Type 'string' is not assignable to type 'number'.");
    check("on a terminal, in colours, with the source line under it",
          scanned("\033[96msrc/a.ts\033[0m:\033[93m2\033[0m:\033[93m14\033[0m - \033[91merror\033[0m\033[90m TS2322: \033[0mType 'string' is not assignable to type 'number'.\r\n\r\n"
                  "\033[7m2\033[0m export const wrong: number = \"one\";\r\n\033[7m \033[0m \033[91m             ~~~~~\033[0m\r\n\r\n"
                  "  \033[96msrc/a.ts\033[0m:\033[93m1\033[0m:\033[93m31\033[0m - The expected type comes from property 'z'\r\n    \033[7m1\033[0m interface P {}\r\n    \033[7m \033[0m \033[96m ~\033[0m\r\n\r\n\r\nFound 1 error in src/a.ts\033[90m:2\033[0m\r\n"),
          "/p/src/a.ts:2:14 E TS2322 Type 'string' is not assignable to type 'number'. [/p/src/a.ts:1 The expected type comes from property 'z']");
    check("Microsoft's compiler's, the same form", scanned("a.cpp(3): error C2065: 'x': undeclared identifier\na.cpp(9,5): warning C4100: 'y': unreferenced parameter\n"),
          "/p/a.cpp:3:0 E C2065 'x': undeclared identifier | /p/a.cpp:9:5 W C4100 'y': unreferenced parameter");

    // ---- the debugger
    const ScriptDebugger* d = script_debugger_for("/p/a.ts");
    check("a TypeScript file's debugger", d ? d->name : "none", "js-debug");
    check("a declaration file, a Python file: none", std::string(script_debugger_for("/p/a.d.ts") ? "1" : "0") + (script_debugger_for("/p/a.py") ? "1" : "0"), "00");
    check("by name", script_debugger_named("js-debug") == d ? "1" : "0", "1");
    if (d) {
        check("hit counts: a number is from that hit on", d->hits("3") + ", " + d->hits("% 2"), ">= 3, % 2");
        check("a launch", d->launch({"/p/a.ts", "/p", "[\"x\"]", false, "/p/node_modules/.bin/tsx"}),
              R"({"type":"pwa-node","request":"launch","name":"a.ts","program":"/p/a.ts","args":["x"],"cwd":"/p","console":"internalConsole","outputCapture":"std","skipFiles":["<node_internals>/**"],"__workspaceFolder":"/p","runtimeExecutable":"/p/node_modules/.bin/tsx"})");
    }

    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("jstests: all passed\n");
    return 0;
}

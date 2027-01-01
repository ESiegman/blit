#include "jstests.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>

#include "escapes.hpp"
#include "json.hpp"
#include "jsproject.hpp"
#include "uri.hpp"

namespace blit {

namespace {

std::vector<std::string> vitest_run(const std::vector<std::string>& files, const std::string& names, const std::string& report, const std::string& coverage) {
    std::vector<std::string> a = {"run"};
    a.insert(a.end(), files.begin(), files.end());
    if (!names.empty()) a.insert(a.end(), {"-t", names});
    a.insert(a.end(), {"--reporter=default", "--reporter=json", "--outputFile.json=" + report});
    if (!coverage.empty()) a.insert(a.end(), {"--coverage.enabled", "--coverage.reporter=lcov", "--coverage.reportOnFailure", "--coverage.reportsDirectory=" + coverage});
    return a;
}

std::vector<std::string> vitest_debug(const std::string& file, const std::string& names) {
    return {"run", file, "-t", names, "--testTimeout=0", "--hookTimeout=0", "--no-file-parallelism"};
}

std::vector<std::string> jest_run(const std::vector<std::string>& files, const std::string& names, const std::string& report, const std::string& coverage) {
    std::vector<std::string> a = {"--json", "--outputFile=" + report, "--testLocationInResults"};
    if (!names.empty()) a.insert(a.end(), {"-t", names});
    if (!coverage.empty()) a.insert(a.end(), {"--coverage", "--coverageReporters=lcov", "--coverageDirectory=" + coverage});
    if (!files.empty()) {  // (last: it takes every word after it)
        a.push_back("--runTestsByPath");
        a.insert(a.end(), files.begin(), files.end());
    }
    return a;
}

std::vector<std::string> jest_debug(const std::string& file, const std::string& names) {
    return {"--runInBand", "--testTimeout=100000000", "-t", names, "--runTestsByPath", file};
}

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$'; }

// A walk over a script's text that steps over what is no code: comments,
// strings, template literals and regular expressions.
class Script {
public:
    explicit Script(std::string_view s) : s_(s) {}

    size_t at = 0;

    bool done() const { return at >= s_.size(); }
    char here() const { return done() ? '\0' : s_[at]; }

    // Past spaces and comments.
    void space() {
        while (!done()) {
            if (std::isspace(static_cast<unsigned char>(s_[at]))) ++at;
            else if (s_.substr(at, 2) == "//") at = std::min(s_.find('\n', at), s_.size());
            else if (s_.substr(at, 2) == "/*") at = end_of("*/", at + 2);
            else return;
        }
    }

    // A string or template literal at `at`: past it; its text, with kJsAny
    // for each ${...} in *match. False (and one character on): not a whole one.
    bool literal(std::string* text, std::string* match) {
        const char q = s_[at];
        std::string t, m;
        size_t i = at + 1;
        for (; i < s_.size() && s_[i] != q; ++i) {
            if (s_[i] == '\n' && q != '`') break;  // (an apostrophe in JSX's text, not a string)
            if (s_[i] == '\\' && i + 1 < s_.size()) {
                const char e = s_[++i];
                if (e == '\n') continue;
                const char c = e == 'n' ? '\n' : e == 't' ? '\t' : e;
                t += c, m += c;
            } else if (q == '`' && s_.substr(i, 2) == "${") {
                const size_t from = i;
                Script in(s_);
                in.at = i + 1;
                in.balanced();
                i = in.at - 1;
                t += s_.substr(from, in.at - from);
                m += kJsAny;
            } else {
                t += s_[i], m += s_[i];
            }
        }
        if (i >= s_.size() || s_[i] != q) {
            ++at;
            return false;
        }
        at = i + 1;
        if (text) *text = std::move(t);
        if (match) *match = std::move(m);
        return true;
    }

    // Past one thing: a literal, a comment, a regular expression, else a character.
    void step() {
        const char c = here();
        if (c == '"' || c == '\'' || c == '`') {
            literal(nullptr, nullptr);
            last_ = '"';
        } else if (c == '/' && (s_.substr(at, 2) == "//" || s_.substr(at, 2) == "/*")) {
            space();
        } else if (c == '/' && regex_here()) {
            bool set = false;
            size_t i = at + 1;
            for (; i < s_.size() && s_[i] != '\n' && (s_[i] != '/' || set); ++i) {
                if (s_[i] == '\\') ++i;
                else if (s_[i] == '[') set = true;
                else if (s_[i] == ']') set = false;
            }
            at = i < s_.size() && s_[i] == '/' ? i + 1 : at + 1;
            last_ = '"';
        } else {
            if (!std::isspace(static_cast<unsigned char>(c))) last_ = c;
            ++at;
        }
    }

    // An opening bracket at `at`: past the one that closes it.
    void balanced() {
        int depth = 0;
        do {
            const char c = here();
            if (c == '(' || c == '[' || c == '{') ++depth;
            else if (c == ')' || c == ']' || c == '}') --depth;
            step();
        } while (depth > 0 && !done());
    }

    std::string_view word() {
        const size_t from = at;
        while (!done() && word_char(s_[at])) ++at;
        last_ = 'a';
        word_ = s_.substr(from, at - from);
        return word_;
    }

    char last() const { return last_; }  // the last character that was code

private:
    size_t end_of(std::string_view what, size_t from) const {
        const size_t e = s_.find(what, from);
        return e == std::string_view::npos ? s_.size() : e + what.size();
    }
    // Whether a slash starts a regular expression here: not after a value, which it divides.
    bool regex_here() const {
        if (last_ == 'a') return word_ == "return" || word_ == "typeof" || word_ == "case" || word_ == "in" || word_ == "of";
        return last_ != ')' && last_ != ']' && last_ != '}' && last_ != '"' && last_ != '<';
    }

    std::string_view s_, word_;
    char last_ = '\0';
};

// A name from a table of cases (test.each): `%i`, `$x` and `$a.b` stand for
// what each case has there.
std::string each_match(std::string_view m) {
    std::string out;
    for (size_t i = 0; i < m.size(); ++i) {
        if (m[i] == '%' && i + 1 < m.size()) {
            const char c = m[i + 1];
            if (c == '%') {
                out += '%', ++i;
                continue;
            }
            if (std::string_view("sdifjopcO#$").find(c) != std::string_view::npos) {
                out += kJsAny, ++i;
                continue;
            }
        }
        if (m[i] == '$' && i + 1 < m.size() && (word_char(m[i + 1]) || m[i + 1] == '#')) {
            ++i;
            while (i + 1 < m.size() && (word_char(m[i + 1]) || (m[i + 1] == '.' && i + 2 < m.size() && word_char(m[i + 2])))) ++i;
            out += kJsAny;
            continue;
        }
        out += m[i];
    }
    return out;
}

bool fits(std::string_view pattern, std::string_view s) {
    size_t p = 0, i = 0, star = std::string_view::npos, from = 0;
    while (i < s.size()) {
        if (p < pattern.size() && pattern[p] == kJsAny) star = p++, from = i;
        else if (p < pattern.size() && pattern[p] == s[i]) ++p, ++i;
        else if (star != std::string_view::npos) p = star + 1, i = ++from;
        else return false;
    }
    while (p < pattern.size() && pattern[p] == kJsAny) ++p;
    return p == pattern.size();
}

// A stack's line: "    at fn (/a/b.ts:3:5)", "    at file:///a/b.ts:3:5".
bool frame_of(std::string_view line, std::string* path, u32* row, u32* col) {
    const size_t s = line.find_first_not_of(" \t");
    if (s == std::string_view::npos || !line.substr(s).starts_with("at ")) return false;
    std::string_view at = line.substr(s + 3);
    if (at.ends_with(')')) {
        const size_t open = at.rfind(" (");
        if (open == std::string_view::npos) return false;
        at = at.substr(open + 2, at.size() - open - 3);
    }
    if (at.starts_with("async ")) at.remove_prefix(6);
    const bool uri = at.starts_with("file://");  // (an ES module's)
    if (uri) at.remove_prefix(7);
    const size_t c2 = at.rfind(':');
    if (c2 == std::string_view::npos || c2 == 0) return false;
    const size_t c1 = at.rfind(':', c2 - 1);
    if (c1 == std::string_view::npos || !at.starts_with('/')) return false;
    *path = uri ? percent_decoded(at.substr(0, c1)) : std::string(at.substr(0, c1));
    *row = static_cast<u32>(std::atoi(std::string(at.substr(c1 + 1, c2 - c1 - 1)).c_str()));
    *col = static_cast<u32>(std::atoi(std::string(at.substr(c2 + 1)).c_str()));
    return *row > 0;
}

// A failure's text as the report has it: its message, and where it was.
void read_failure(std::string text, JsOutcome* o) {
    text = without_escapes(text);
    std::string path, message;
    u32 row = 0, col = 0;
    bool own = false;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::string_view line = std::string_view(text).substr(at, nl - at);
        at = nl + 1;
        if (const size_t at_word = line.find_first_not_of(" \t\r"); message.empty() && at_word != std::string_view::npos && !std::string_view(line).substr(at_word).starts_with("\xE2\x97\x8F"))
            message = line.substr(at_word);  // (not Jest's heading, "● Test suite failed to run")
        if (!frame_of(line, &path, &row, &col)) continue;
        const bool mine = path == o->file;
        if (o->fail_path.empty() || (mine && !own)) o->fail_path = path, o->fail_line = row, o->fail_col = col;
        own = own || mine;
    }
    // ("AssertionError: expected 3 to be 4 // Object.is equality": what it says of itself left out)
    if (const size_t eq = message.find(" // "); eq != std::string::npos) message.resize(eq);
    o->message = std::move(message);
    o->text = std::move(text);
}

}  // namespace

const std::vector<JsRunner>& js_runners() {
    static const std::vector<JsRunner> list = {
        {"Vitest", "vitest", "vitest.mjs", "vitest.config.", "vitest", "vitest list --filesOnly --json", vitest_run, vitest_debug, "the package @vitest/coverage-v8"},
        {"Jest", "jest", "bin/jest.js", "jest.config.", "@jest/globals", "jest --listTests --json", jest_run, jest_debug, "nothing more: its output says what went wrong"},
    };
    return list;
}

const JsRunner* js_runner(std::string_view name) {
    for (const JsRunner& r : js_runners())
        if (name == r.name) return &r;
    return nullptr;
}

bool js_runner_used(const JsRunner& r, std::string_view package_json, const std::vector<std::string>& files) {
    if (std::ranges::any_of(files, [&](const std::string& f) { return f.starts_with(r.config); })) return true;
    PackageJson p;
    if (!parse_package_json(package_json, &p)) return false;
    return p.has(r.package) || std::ranges::find(p.keys, std::string_view(r.package)) != p.keys.end();
}

bool parse_js_list(std::string_view text, std::vector<std::string>* files) {
    files->clear();
    // (Notices may come first; the list starts a line, "[]" where there are none.)
    for (size_t at = 0; at < text.size();) {
        if (text[at] == '[') {
            json::Doc d;
            const size_t end = text.rfind(']');
            if (end != std::string_view::npos && end > at && d.parse(std::string(text.substr(at, end + 1 - at))) && d.root().is_array()) {
                for (const json::Value v : d.root()) files->emplace_back(v.is_object() ? v["file"].str() : v.str());
                return true;
            }
        }
        const size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) break;
        at = nl + 1;
    }
    return false;
}

bool js_test_file(std::string_view path) {
    if (!js_file(path)) return false;
    const size_t slash = path.rfind('/');
    const std::string_view name = slash == std::string_view::npos ? path : path.substr(slash + 1);
    return name.find(".test.") != std::string_view::npos || name.find(".spec.") != std::string_view::npos || path.find("/__tests__/") != std::string_view::npos;
}

std::vector<JsTestDef> find_js_tests(std::string_view text) {
    std::vector<JsTestDef> out;
    Script s(text);
    struct Suite {
        size_t depth;
        std::string name, match;
    };
    std::vector<Suite> in;
    size_t depth = 0, counted = 0;
    u32 line = 0;
    auto line_at = [&](size_t at) {
        for (; counted < at; ++counted) line += text[counted] == '\n';
        return line;
    };
    auto type_arguments = [&] {  // (TypeScript's: test.each<Row>([...]), it<{ a: Map<K, V> }>)
        int open = 0;
        do {
            if (s.here() == '<') ++open;
            else if (s.here() == '>') --open;
            s.step();
        } while (open > 0 && !s.done());
    };
    while (!s.done()) {
        const char c = s.here();
        if (!word_char(c) || std::isdigit(static_cast<unsigned char>(c))) {
            if (c == '(' || c == '[' || c == '{') ++depth;
            else if ((c == ')' || c == ']' || c == '}') && depth > 0) {
                --depth;
                while (!in.empty() && in.back().depth > depth) in.pop_back();
            }
            if (word_char(c)) s.word();
            else s.step();
            continue;
        }
        const size_t start = s.at;
        const bool member = s.last() == '.';
        const std::string_view w = s.word();
        const bool suite = w == "describe" || w == "suite" || w == "fdescribe" || w == "xdescribe";
        if (member || (!suite && w != "it" && w != "test" && w != "fit" && w != "xit" && w != "xtest")) continue;
        // Its modifiers: .only, .concurrent.skip, .skipIf(x), .each(table) or .each`table`.
        const size_t after = s.at;
        bool each = false, call = true;
        for (;;) {
            s.space();
            if (s.here() == '.') {
                ++s.at;
                s.space();
                const std::string_view m = s.word();
                if (m == "each" || m == "for") each = true;
                else if (m != "only" && m != "skip" && m != "todo" && m != "concurrent" && m != "sequential" && m != "failing" && m != "fails" && m != "shuffle" && m != "skipIf" && m != "runIf") {
                    call = false;  // (test.beforeEach, it.extend ...)
                    break;
                }
                if (m == "each" || m == "for" || m == "skipIf" || m == "runIf") {
                    s.space();
                    if (s.here() == '<') type_arguments();
                    s.space();
                    if (s.here() == '(') s.balanced();
                    else if (s.here() == '`') s.literal(nullptr, nullptr);
                }
                continue;
            }
            if (s.here() == '<') {
                type_arguments();
                continue;
            }
            break;
        }
        if (!call || s.here() != '(') {
            s.at = std::max(after, std::min(s.at, text.size()));
            continue;
        }
        ++s.at, ++depth;
        s.space();
        std::string name, match;
        const char q = s.here();
        if (q == '"' || q == '\'' || q == '`') {
            if (!s.literal(&name, &match)) continue;
        } else if (word_char(q) && !std::isdigit(static_cast<unsigned char>(q))) {  // (describe(Counter, ...): the class's name; any other value, known as it runs)
            name = s.word();
            s.space();
            if (name == "function" || name == "async" || s.here() != ',') continue;
            match = std::string(1, kJsAny);
        } else {
            continue;
        }
        if (each) match = each_match(match);
        JsTestDef d;
        d.line = line_at(start);
        d.suite = suite;
        for (const Suite& x : in) d.names.push_back(x.name), d.match.push_back(x.match);
        d.names.push_back(name);
        d.match.push_back(match);
        out.push_back(std::move(d));
        if (suite) in.push_back({depth, std::move(name), std::move(match)});
    }
    return out;
}

TestClass js_class_around(std::string_view text, u32 line) {
    const std::vector<JsTestDef> defs = find_js_tests(text);
    const JsTestDef* at = nullptr;
    for (const JsTestDef& d : defs)
        if (d.line <= line) at = &d;
    if (at && !at->suite) {  // (a test: the describe it is in, the last of those names above it)
        const std::vector<std::string> in(at->names.begin(), at->names.empty() ? at->names.end() : at->names.end() - 1);
        const JsTestDef* suite = nullptr;
        for (const JsTestDef& d : defs)
            if (d.suite && d.line <= at->line && d.names == in) suite = &d;
        at = suite;
    }
    return at ? TestClass{js_shown(at->names), {at->line}} : TestClass{};
}

std::string js_shown(const std::vector<std::string>& names) {
    std::string out;
    for (const std::string& n : names) {
        out += out.empty() ? "" : " > ";
        for (const char c : n) {
            if (c == kJsAny) out += "\xE2\x80\xA6";
            else out += c == '\n' ? ' ' : c;
        }
    }
    return out;
}

bool js_names_fit(const std::vector<std::string>& match, const std::vector<std::string>& names) {
    if (match.size() != names.size()) return false;
    for (size_t i = 0; i < names.size(); ++i)
        if (!fits(match[i], names[i])) return false;
    return true;
}

std::string js_names_pattern(const std::vector<std::vector<std::string>>& tests) {
    std::string out;
    for (const std::vector<std::string>& names : tests) {
        out += out.empty() ? "" : "|";
        for (size_t i = 0; i < names.size(); ++i) {
            if (i) out += "( >)? ";
            for (const char c : names[i]) {
                if (c == kJsAny) {
                    out += ".*";
                    continue;
                }
                if (std::string_view(".[]()*+?^$\\|{}").find(c) != std::string_view::npos) out += '\\';
                out += c;
            }
        }
    }
    return tests.empty() ? std::string() : "^(" + out + ")$";
}

bool parse_js_report(std::string_view text, std::vector<JsOutcome>* out) {
    out->clear();
    json::Doc doc;
    if (!doc.parse(std::string(text)) || !doc.root()["testResults"].is_array()) return false;
    for (const json::Value f : doc.root()["testResults"]) {
        const std::string file(f["name"].str());
        size_t tests = 0;
        for (const json::Value a : f["assertionResults"]) {
            ++tests;
            JsOutcome o;
            o.file = file;
            for (const json::Value n : a["ancestorTitles"])
                if (!n.str().empty()) o.names.emplace_back(n.str());  // (Vitest 0's: an empty one first, the file's)
            o.names.emplace_back(a["title"].str());
            const std::string_view s = a["status"].str();
            o.result = s == "passed" ? TestCase::kPassed : s == "failed" ? TestCase::kFailed : TestCase::kSkipped;
            o.seconds = a["duration"].number() / 1000;
            if (o.result == TestCase::kFailed) {
                std::string all;
                for (const json::Value m : a["failureMessages"]) all += (all.empty() ? "" : "\n\n") + std::string(m.str());
                read_failure(std::move(all), &o);
                if (const u32 l = static_cast<u32>(a["location"]["line"].number()); o.fail_path.empty() && l > 0) o.fail_path = file, o.fail_line = l;
            }
            out->push_back(std::move(o));
        }
        // A file that failed with no test of its own to say it.
        if (tests == 0 && f["status"].str() == "failed") {
            JsOutcome o;
            o.file = file;
            o.result = TestCase::kFailed;
            read_failure(std::string(f["message"].str()), &o);
            if (o.fail_path.empty()) o.fail_path = file, o.fail_line = 1;
            out->push_back(std::move(o));
        }
    }
    return true;
}

std::string js_path_sh() {
    return "d=$PWD; p=; while [ -n \"$d\" ]; do [ -d \"$d/node_modules/.bin\" ] && p=\"$p$d/node_modules/.bin:\"; [ -e \"$d/.git\" ] && break; d=${d%/*}; done; PATH=\"$p$PATH\"; export PATH; ";
}

}  // namespace blit

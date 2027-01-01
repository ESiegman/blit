#include "cargotests.hpp"

#include <algorithm>
#include <cctype>
#include <optional>

#include "buildscan.hpp"
#include "escapes.hpp"
#include "json.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

template <class Fn>
void each_line(std::string_view text, Fn fn) {
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        fn(text.substr(0, nl));
        if (nl == std::string_view::npos) break;
        text.remove_prefix(nl + 1);
    }
}

std::string leaf(std::string_view path) { return std::string(path_base(path)); }

// A test program: what Cargo says of it as it builds it.
struct Program {
    std::string package, kind, name, source, exe, dir;  // kind: "lib", "bin", "test", "example", "bench", "doc"
    // As nextest names one ("app", "app::it", "app::bin/tool").
    std::string id() const {
        if (kind == "lib") return package;
        if (kind == "test") return package + "::" + name;
        return kind == "doc" ? package + "::doc" : package + "::" + kind + "/" + name;
    }
};

// "path+file:///p/app#0.1.0", "path+file:///p/app#name@0.1.0", and before
// Cargo 1.77 "app 0.1.0 (path+file:///p/app)".
std::string package_name(std::string_view id) {
    const size_t hash = id.rfind('#');
    if (hash == std::string_view::npos) return std::string(id.substr(0, id.find(' ')));
    const std::string_view after = id.substr(hash + 1);
    if (const size_t at = after.find('@'); at != std::string_view::npos) return std::string(after.substr(0, at));
    return leaf(id.substr(0, hash));
}

std::string kind_of(std::string_view kind) {
    for (const std::string_view k : {"bin", "test", "example", "bench"})
        if (kind == k) return std::string(k);
    return "lib";  // (rlib, cdylib, proc-macro and the rest of a library's)
}

// The test programs in Cargo's messages (--message-format=json).
std::vector<Program> programs_of(std::string_view printed) {
    std::vector<Program> out;
    each_line(printed, [&](std::string_view l) {
        if (!l.starts_with("{\"reason\":\"compiler-artifact\"")) return;
        json::Doc doc;
        if (!doc.parse(std::string(l))) return;
        const json::Value m = doc.root(), target = m["target"];
        if (!m["profile"]["test"].boolean() || m["executable"].str().empty()) return;
        Program p;
        p.package = package_name(m["package_id"].str());
        for (const json::Value k : target["kind"]) {
            p.kind = kind_of(k.str());
            break;
        }
        p.name = std::string(target["name"].str());
        p.source = std::string(target["src_path"].str());
        p.exe = std::string(m["executable"].str());
        const std::string manifest(m["manifest_path"].str());
        p.dir = manifest.substr(0, manifest.rfind('/'));
        out.push_back(std::move(p));
    });
    return out;
}

// The arguments the test harness runs one test alone by, its output shown
// as it comes (a debugger's to read), whether or not it is an ignored one.
TestCase test_of(const Program& p, std::string_view name) {
    TestCase t;
    t.runner = TestCase::kHdl;
    t.id = p.id() + "." + std::string(name);
    t.name = std::string(name);
    // (The program, by what it is made from: "app (lib)", "app (tests/it.rs)".)
    const std::string rel = !p.dir.empty() && p.source.starts_with(p.dir + "/") ? p.source.substr(p.dir.size() + 1) : p.source;
    t.group = p.package + (p.kind == "lib" ? " (lib)" : p.kind == "doc" ? " (documentation)" : " (" + (rel.empty() ? p.name : rel) + ")");
    if (!p.exe.empty()) t.command = {p.exe, "--exact", std::string(name), "--include-ignored", "--nocapture", "--test-threads=1"};
    t.home = p.dir;
    t.source = p.source;
    // (Its package, its kind and its target, for the command that runs it.)
    t.target = p.package + "\n" + p.kind + "\n" + p.name;
    return t;
}

struct Target {
    std::string package, kind, name;
};
Target target_of(const TestCase& t) {
    const size_t a = t.target.find('\n'), b = a == std::string::npos ? a : t.target.find('\n', a + 1);
    if (b == std::string::npos) return {};
    return {t.target.substr(0, a), t.target.substr(a + 1, b - a - 1), t.target.substr(b + 1)};
}

// "-p app --lib", "-p app --test it".
std::string target_words(const Target& t) {
    std::string out = "-p " + sh_word(t.package);
    if (t.kind == "lib" || t.kind == "doc") return out + " --" + t.kind;
    return out + " --" + t.kind + " " + sh_word(t.name);
}

// (A workspace with a package of its own at its top runs that one's alone unless told.)
constexpr std::string_view kWorkspace = " $(grep -q '^\\[workspace' Cargo.toml && echo --workspace)";

// ---------------------------------------------------------------- cargo test

std::vector<TestCase> cargo_list(std::string_view printed) {
    std::vector<TestCase> out;
    const std::vector<Program> programs = programs_of(printed);
    Program now;
    each_line(printed, [&](std::string_view l) {
        if (l.starts_with('{')) return;
        while (!l.empty() && l.back() == '\r') l.remove_suffix(1);
        const std::string_view t = trim(l);
        if (l.starts_with(' ') && t.starts_with("Running ") && t.ends_with(')')) {
            const std::string exe = leaf(t.substr(t.rfind('(') + 1, t.size() - t.rfind('(') - 2));
            now = {};
            for (const Program& p : programs)
                if (leaf(p.exe) == exe) now = p;
            return;
        }
        if (l.starts_with(' ') && t.starts_with("Doc-tests ")) {
            // (By its crate, whose name has _ where the package's may have -.)
            const std::string crate(trim(t.substr(10)));
            now = {};
            for (const Program& p : programs) {
                std::string name = p.name;
                std::ranges::replace(name, '-', '_');
                if (p.kind == "lib" && name == crate) now = p;
            }
            if (now.package.empty()) now.package = crate;
            now.kind = "doc", now.name = crate, now.exe.clear();
            return;
        }
        if (now.package.empty() || !t.ends_with(": test") || l.starts_with(' ')) return;
        out.push_back(test_of(now, t.substr(0, t.size() - 6)));
    });
    return out;
}

// rustdoc splits its filters at spaces, so a documentation test is asked
// for by its item's name (else its file's): "src/lib.rs - geo::add (line 4)".
std::string doc_filter(std::string_view name) {
    const size_t dash = name.find(" - "), paren = name.rfind(" (line ");
    if (dash == std::string_view::npos) return std::string(name.substr(0, name.find(' ')));
    const std::string_view item = paren == std::string_view::npos || paren <= dash + 3 ? std::string_view{} : name.substr(dash + 3, paren - dash - 3);
    return std::string(item.empty() || item.find(' ') != std::string_view::npos ? name.substr(0, dash) : item);
}

std::string cargo_run(const std::vector<const TestCase*>& tests, bool every, const std::string& report) {
    std::vector<std::string> parts;
    if (every) {
        parts.push_back("cargo test --no-fail-fast" + std::string(kWorkspace));
    } else {
        // Each program's in one command; an ignored one chosen by itself runs.
        std::vector<std::string> seen;
        for (const TestCase* t : tests) {
            if (std::ranges::find(seen, t->target) != seen.end()) continue;
            seen.push_back(t->target);
            const Target target = target_of(*t);
            const bool doc = target.kind == "doc";
            std::string names;
            bool ignored = true;
            for (const TestCase* o : tests)
                if (o->target == t->target) names += " " + sh_word(doc ? doc_filter(o->name) : o->name), ignored = ignored && o->result == TestCase::kSkipped;
            parts.push_back("cargo test --no-fail-fast " + target_words(target) + " --" + (doc ? "" : " --exact") + (ignored ? " --include-ignored" : "") + names);
        }
    }
    // (To the terminal and to the report both, in colour, and how it ended
    // kept past the pipe.)
    std::string cmd = "export CARGO_TERM_COLOR=\"${CARGO_TERM_COLOR:-always}\"; rc=" + sh_quote(report + ".rc") + "; { r=0; ";
    for (const std::string& p : parts) cmd += p + " || r=$?; ";
    return cmd + "echo $r > \"$rc\"; } 2>&1 | tee " + sh_quote(report) + "; r=$(cat \"$rc\"); rm -f \"$rc\"; exit \"${r:-1}\"";
}

// "tests/it.rs it-0f3c", as cargo test names a program (the hash at its
// end changes with how it was built: built another way since it was
// listed, its source and the name before the hash say it may be the same);
// "doc:app"; or nextest's id, "app::it".
int cargo_program(const TestCase& t, std::string_view named) {
    const Target target = target_of(t);
    if (named.starts_with("doc:")) return target.kind == "doc" && target.name == named.substr(4) ? 2 : 0;
    const size_t sp = named.rfind(' ');
    if (sp == std::string_view::npos) return t.id.size() == named.size() + 1 + t.name.size() && t.id.starts_with(named) ? 2 : 0;
    if (t.command.empty()) return 0;
    const std::string exe = leaf(t.command[0]);
    const std::string_view source = named.substr(0, sp), other = named.substr(sp + 1);
    if (exe == other) return 2;
    if (exe.substr(0, exe.rfind('-')) != other.substr(0, other.rfind('-'))) return 0;
    return t.source.empty() || source.empty() || t.source.ends_with("/" + std::string(source)) ? 1 : 0;
}

std::string cargo_build(const TestCase& t) {
    const Target target = target_of(t);
    if (t.command.empty() || target.kind == "doc") return {};
    return "cargo test --no-run --message-format=json-render-diagnostics " + target_words(target) + " && echo \"sysroot $(rustc --print sysroot)\"";
}

std::string cargo_built(const TestCase& t, std::string_view printed, std::vector<std::string>* env) {
    const Target target = target_of(t);
    std::string exe;
    for (const Program& p : programs_of(printed))
        if (p.package == target.package && p.kind == target.kind && p.name == target.name) exe = p.exe;
    if (exe.empty()) return exe;
    env->push_back("CARGO_MANIFEST_DIR=" + t.home);
    // (A procedural macro's tests load the compiler's own libraries.)
    each_line(printed, [&](std::string_view l) {
        if (!l.starts_with("sysroot ")) return;
        for (const char* v : {"LD_LIBRARY_PATH=", "DYLD_FALLBACK_LIBRARY_PATH="}) env->push_back(v + exe.substr(0, exe.rfind('/')) + ":" + std::string(trim(l.substr(8))) + "/lib");
    });
    return exe;
}

// ---------------------------------------------------------------- nextest

std::vector<TestCase> nextest_list(std::string_view printed) {
    std::vector<TestCase> out;
    const size_t at = printed.starts_with("{\"") ? 0 : printed.find("\n{\"");  // (after what Cargo said as it built)
    if (at == std::string_view::npos) return out;
    std::string_view text = printed.substr(at ? at + 1 : 0);
    text = text.substr(0, text.find('\n'));
    json::Doc doc;
    if (!doc.parse(std::string(text))) return out;
    for (const json::Value s : doc.root()["rust-suites"]) {
        Program p;
        p.package = std::string(s["package-name"].str());
        p.kind = kind_of(s["kind"].str());
        p.name = std::string(s["binary-name"].str());
        p.exe = std::string(s["binary-path"].str());
        p.dir = std::string(s["cwd"].str());
        for (const json::Value c : s["testcases"]) {
            TestCase t = test_of(p, c.key());
            t.id = std::string(s["binary-id"].str()) + "." + t.name;
            out.push_back(std::move(t));
        }
    }
    return out;
}

std::string nextest_run(const std::vector<const TestCase*>& tests, bool every, const std::string& report) {
    std::string filter;
    bool ignored = !every;
    if (!every)
        for (const TestCase* t : tests) {
            const std::string program = t->id.substr(0, t->id.size() - std::min(t->id.size(), t->name.size() + 1));
            filter += (filter.empty() ? "" : " | ") + std::string("(binary_id(=") + program + ") & test(=" + t->name + "))";
            ignored = ignored && t->result == TestCase::kSkipped;
        }
    // (Its report's place is a setting: given as a tool's, under the project's own.)
    const std::string config = sh_quote(report + ".toml");
    return "printf '[profile.default.junit]\\npath = \"%s\"\\n' " + sh_quote(report) + " > " + config + "; cargo nextest run --no-fail-fast --tool-config-file blit:" + config +
           (every ? std::string(kWorkspace) : (ignored ? " --run-ignored all -E " : " -E ") + sh_word(filter)) + "; r=$?; rm -f " + config + "; exit $r";
}

// ---------------------------------------------------------------- where they are written

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// The modules a file of a package's is, from its path under src/
// ("src/geo/shape.rs", "src/geo/shape/mod.rs": "geo::shape::"; the root's: "").
std::string modules_of(std::string_view rel) {
    std::string out;
    if (rel.ends_with(".rs")) rel.remove_suffix(3);
    for (size_t at = 0; at < rel.size();) {
        const size_t slash = std::min(rel.find('/', at), rel.size());
        const std::string_view part = rel.substr(at, slash - at);
        at = slash + 1;
        if (at >= rel.size() && (part == "mod" || part == "lib" || part == "main")) break;
        out += std::string(part) + "::";
    }
    return out;
}

bool rust_defined(const TestCase& t, const std::string& path, std::string_view def) {
    if (t.command.empty() || t.home.empty() || !path.starts_with(t.home + "/")) return false;
    const std::string_view rel = std::string_view(path).substr(t.home.size() + 1), name = t.name;
    const std::string kind = target_of(t).kind;
    auto is = [&](std::string_view whole) { return name == whole || (name.starts_with(whole) && name.substr(whole.size()).starts_with("::")); };  // (rstest's cases: "adds::case_1")
    if (!t.source.empty() && t.source == path) return is(def);
    if (rel.starts_with("src/") && !rel.starts_with("src/bin/")) {
        if (kind != "lib" && kind != "bin") return false;
        // (Another program's own first file: src/main.rs's tests are not the library's of the same name.)
        if (rel == "src/lib.rs" ? kind != "lib" || !t.source.empty() : rel == "src/main.rs" ? kind != "bin" || !t.source.empty() : false) return false;
        return is(modules_of(rel.substr(4)) + std::string(def));
    }
    if (t.source.empty()) {  // (nextest's list does not say the source: a program of tests/ is its file)
        const std::string at = kind == "test" ? "tests/" : kind == "example" ? "examples/" : kind == "bench" ? "benches/" : "src/bin/";
        const std::string own = target_of(t).name;
        if (rel == at + own + ".rs" || rel == at + own + "/main.rs") return is(def);
        return false;
    }
    // (A module of a test program's: tests/common/mod.rs, "common::...".)
    const std::string dir = t.source.substr(0, t.source.rfind('/') + 1);
    return path.starts_with(dir) && is(modules_of(std::string_view(path).substr(dir.size())) + std::string(def));
}

// Where a file's tests are; *module: those around a line, each with its "::"
// (the most it is in: the line a module begins or ends on is its own).
std::vector<std::pair<u32, std::string>> rust_tests(std::string_view text, u32 around, std::string* module) {
    std::vector<std::pair<u32, std::string>> out;
    struct Module {
        std::string name;
        int depth;  // the braces open where it began
    };
    std::vector<Module> in;
    int depth = 0, comment = 0;
    bool attribute = false;  // (a #[test] seen: the next function's)
    std::string opens;       // (`mod name` seen, its { to come)
    u32 line = 0;
    std::optional<size_t> seen;  // (how many modules *module has)
    const auto see = [&] {
        if (!module || (seen && (line > around || in.size() <= *seen))) return;
        seen = in.size();
        module->clear();
        for (const Module& m : in) *module += m.name + "::";
    };
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (line >= around) see();
        if (c == '\n') {
            ++line;
            continue;
        }
        if (comment) {
            if (text.substr(i, 2) == "/*") ++comment, ++i;
            else if (text.substr(i, 2) == "*/") --comment, ++i;
            continue;
        }
        if (text.substr(i, 2) == "//") {
            i = std::min(text.find('\n', i), text.size()) - 1;
            continue;
        }
        if (text.substr(i, 2) == "/*") {
            ++comment, ++i;
            continue;
        }
        // Strings and characters, passed over: r#"..."#, "...", '{'.
        if (c == '"' || (c == 'r' && (i == 0 || !word_char(text[i - 1]) || text[i - 1] == 'b') && text.find_first_not_of('#', i + 1) != std::string_view::npos && text[text.find_first_not_of('#', i + 1)] == '"')) {
            size_t end;
            if (c == '"') {
                for (end = i + 1; end < text.size() && text[end] != '"'; ++end)
                    if (text[end] == '\\') ++end;
            } else {
                const size_t quote = text.find_first_not_of('#', i + 1);
                const std::string close = "\"" + std::string(quote - i - 1, '#');
                end = text.find(close, quote + 1);
                end = end == std::string_view::npos ? text.size() : end + close.size() - 1;
            }
            end = std::min(end, text.size());
            line += static_cast<u32>(std::ranges::count(text.substr(i, end - i), '\n'));
            i = end;
            continue;
        }
        if (c == '\'') {  // (a character, not a lifetime)
            if (i + 2 < text.size() && text[i + 1] == '\\') i = std::min(text.find('\'', i + 3), text.size());
            else if (i + 2 < text.size() && text[i + 2] == '\'') i += 2;
            continue;
        }
        if (c == '#' && i + 1 < text.size() && text[i + 1] == '[') {
            size_t end = i + 2;
            for (int open = 1; end < text.size() && open; ++end) open += text[end] == '[' ? 1 : text[end] == ']' ? -1 : 0;
            const std::string_view a = trim(text.substr(i + 2, end - i - 3));
            const std::string_view name = trim(a.substr(0, a.find('(')));
            if (name == "test" || name.ends_with("::test") || name == "rstest" || name == "test_case" || name == "test_log::test") attribute = true;
            line += static_cast<u32>(std::ranges::count(text.substr(i, end - i), '\n'));
            i = end - 1;
            continue;
        }
        if (c == '{') {
            if (!opens.empty()) in.push_back({std::exchange(opens, {}), depth});
            ++depth;
            continue;
        }
        if (c == '}') {
            --depth;
            while (!in.empty() && in.back().depth >= depth) in.pop_back();
            continue;
        }
        if (c == ';') {
            opens.clear();
            continue;
        }
        if (!word_char(c)) continue;
        size_t end = i;
        while (end < text.size() && word_char(text[end])) ++end;
        const std::string_view word = text.substr(i, end - i);
        if (word == "mod" || word == "fn") {
            const size_t b = text.find_first_not_of(" \t\n", end);
            size_t e = b;
            while (e < text.size() && word_char(text[e])) ++e;
            if (b != std::string_view::npos && e > b) {
                if (word == "mod") {
                    opens = std::string(text.substr(b, e - b));
                } else if (std::exchange(attribute, false)) {
                    std::string name;
                    for (const Module& m : in) name += m.name + "::";
                    out.emplace_back(line, name + std::string(text.substr(b, e - b)));
                }
            }
        }
        i = end - 1;
    }
    see();
    return out;
}

}  // namespace

std::vector<std::pair<u32, std::string>> find_rust_tests(std::string_view text) { return rust_tests(text, 0, nullptr); }

TestClass rust_class_around(std::string_view text, u32 line) {
    TestClass out;
    std::string in;
    const std::vector<std::pair<u32, std::string>> defs = rust_tests(text, line, &in);
    while (!in.empty()) {
        for (const auto& [at, name] : defs)
            if (name.starts_with(in)) out.lines.push_back(at);
        in.resize(in.size() - 2);
        if (!out.lines.empty()) {
            out.name = in;
            break;
        }
        in.resize(in.rfind("::") == std::string::npos ? 0 : in.rfind("::") + 2);
    }
    return out;
}

std::vector<TestOutcome> parse_cargo_test_output(std::string_view text) {
    // The same reading as the output's as it comes, then what each failed
    // test printed: the lines under "---- NAME stdout ----".
    BuildScan scan("/");
    scan.feed(text);
    scan.finish();
    std::vector<TestOutcome> out;
    for (const BuildScan::TestResult& r : scan.test_results()) {
        if (r.framework != "Rust") continue;
        auto o = std::ranges::find_if(out, [&](const TestOutcome& x) { return x.name == r.name && x.classname == r.program; });
        if (o == out.end()) {
            o = out.insert(out.end(), TestOutcome{});
            o->name = r.name, o->classname = r.program;
        }
        o->result = static_cast<TestCase::Result>(r.result);
        if (!r.message.empty()) o->message = r.message;
        o->seconds = r.seconds;
    }
    std::string program;
    TestOutcome* at = nullptr;
    each_line(without_escapes(text, true), [&](std::string_view l) {
        const std::string_view t = trim(l);
        if (l.starts_with(' ') && t.starts_with("Running ") && t.ends_with(')')) program = cargo_program_name(t), at = nullptr;
        else if (l.starts_with(' ') && t.starts_with("Doc-tests ")) program = "doc:" + std::string(t.substr(10)), at = nullptr;
        else if (l == "failures:" || l.starts_with("test result: ")) at = nullptr;
        else if (l.starts_with("---- ") && l.ends_with(" stdout ----") && l.size() > 17) {
            at = nullptr;
            for (TestOutcome& o : out)
                if (o.name == l.substr(5, l.size() - 17) && o.classname == program) at = &o;
        } else if (at && at->failure_text.size() < (64u << 10)) {
            at->failure_text += std::string(l) + "\n";
        }
    });
    for (TestOutcome& o : out) {
        while (o.failure_text.ends_with('\n')) o.failure_text.pop_back();
        o.failure_text.erase(0, std::min(o.failure_text.find_first_not_of('\n'), o.failure_text.size()));
        o.failure_output = o.failure_text;
    }
    return out;
}

// (Both: what a workspace has, where the folder is one's; the tests as
// they are named, not run.)
const char* cargo_test_list() {
    return "export CARGO_TERM_COLOR=never; ws=$(grep -q '^\\[workspace' Cargo.toml && echo --workspace); "
           "cargo test $ws --no-run --message-format=json-render-diagnostics && cargo test $ws --no-fail-fast -- --list --format terse";
}

namespace {
TestAdapter with_modules(TestAdapter a) {
    a.around = rust_class_around;
    return a;
}
}  // namespace

const TestAdapter& cargo_test_adapter() {
    static const TestAdapter a = with_modules({".rs", {"cargo"}, cargo_list, cargo_run, parse_cargo_test_output, cargo_program, cargo_build, cargo_built, find_rust_tests, rust_defined});
    return a;
}

const char* nextest_test_list() { return "export CARGO_TERM_COLOR=never; cargo nextest list --message-format json $(grep -q '^\\[workspace' Cargo.toml && echo --workspace)"; }

const TestAdapter& nextest_adapter() {
    // (Its tests are debugged as cargo test's: the program is the same.)
    static const TestAdapter a = with_modules({".rs", {"cargo", "cargo-nextest"}, nextest_list, nextest_run, parse_junit, cargo_program, cargo_build, cargo_built, find_rust_tests, rust_defined});
    return a;
}

}  // namespace blit

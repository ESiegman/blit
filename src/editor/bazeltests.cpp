#include "bazeltests.hpp"

#include <algorithm>
#include <map>

#include "bazel.hpp"
#include "entities.hpp"
#include "escapes.hpp"
#include "json.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kMostText = 64u << 10;

template <class Fn>
void each_line(std::string_view text, Fn fn) {
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        fn(text.substr(0, nl));
        if (nl == std::string_view::npos) break;
        text.remove_prefix(nl + 1);
    }
}

// An attribute of an XML element written on one line.
std::string attribute(std::string_view l, std::string_view name) {
    const std::string open = " " + std::string(name) + "=\"";
    const size_t at = l.find(open);
    if (at == std::string_view::npos) return {};
    const size_t from = at + open.size();
    return entities_read(l.substr(from, l.find('"', from) - from));
}

// "//tests:sums_test": its package's folder and its name.
std::pair<std::string_view, std::string_view> parts(std::string_view label) {
    if (!label.starts_with("//")) return {};
    const size_t colon = label.find(':');
    if (colon == std::string_view::npos) return {label.substr(2), path_base(label)};
    return {label.substr(2, colon - 2), label.substr(colon + 1)};
}

// (A target of a test's: its rule's kind, then each source file, whole.)
std::string_view kind_of(const TestCase& t) { return std::string_view(t.target).substr(0, t.target.find('\n')); }

// Its queries' words: one element a line, its lists' values a line each.
std::vector<TestCase> bazel_list(std::string_view printed) {
    std::vector<TestCase> out;
    std::string root, real, list;
    TestCase t;
    bool in = false;
    each_line(printed, [&](std::string_view l) {
        l = str_trim(l);
        if (l.starts_with("blit-root ")) return void(root = l.substr(10));
        if (l.starts_with("blit-real ")) return void(real = l.substr(10));
        if (l.starts_with("<rule ")) {
            t = {};
            t.runner = TestCase::kHdl;
            t.id = bazel_label_of(attribute(l, "name"));
            const auto [package, name] = parts(t.id);
            in = !name.empty();
            t.name = name;
            t.group = "//" + std::string(package);
            t.home = root;
            t.target = attribute(l, "class");
            t.command = {t.id};
            // ("/w/tests/BUILD.bazel:10:8", the workspace as the system resolves it.)
            std::string at = attribute(l, "location");
            for (int i = 0; i < 2; ++i)
                if (const size_t colon = at.rfind(':'); colon != std::string::npos) at.resize(colon);
            if (!real.empty() && at.starts_with(real + "/")) at = root + at.substr(real.size());
            t.source = std::move(at);
            return;
        }
        if (!in) return;
        if (l.starts_with("</rule>")) {
            in = false;
            out.push_back(std::move(t));
            t = {};
        } else if (l.starts_with("<list ")) {
            list = l.ends_with("/>") ? std::string() : attribute(l, "name");
        } else if (l.starts_with("</list>")) {
            list.clear();
        } else if (list == "srcs" && l.starts_with("<label ")) {
            const std::string source = bazel_label_of(attribute(l, "value"));
            if (const auto [package, name] = parts(source); !name.empty()) t.target += "\n" + root + "/" + std::string(package) + (package.empty() ? "" : "/") + std::string(name);
        } else if (list == "args" && l.starts_with("<string ")) {
            t.command.push_back(attribute(l, "value"));
        }
    });
    return out;
}

std::string bazel_run(const std::vector<const TestCase*>& tests, bool every, const std::string& report) {
    const std::string file = sh_quote(report);
    std::string cmd = "rm -f " + file + "; bazel test --keep_going --test_output=errors --build_event_json_file=" + file;
    // (All of them: as `bazel test //...` has it, without those tagged manual.)
    if (every) return cmd + " --build_tests_only //...";
    for (const TestCase* t : tests) cmd += " " + sh_word(t->id);
    return cmd;
}

int bazel_program(const TestCase& t, std::string_view named) { return t.id == named ? 2 : 0; }

// (One whose program is a file of machine code; a script's is run by Bazel alone.)
bool native_test(std::string_view kind) {
    return std::ranges::any_of(std::initializer_list<std::string_view>{"cc_test", "rust_test", "swift_test", "d_test"}, [&](std::string_view k) { return kind == k || (kind.ends_with(k) && kind[kind.size() - k.size() - 1] == '_'); });
}

std::string bazel_build(const TestCase& t) {
    if (!native_test(kind_of(t))) return {};
    return "bazel build -c dbg " + sh_word(t.id) + " && echo \"blit-bin $(bazel info -c dbg bazel-bin 2>/dev/null)\"";
}

std::string bazel_built(const TestCase& t, std::string_view printed, std::vector<std::string>* env) {
    std::string bin;
    each_line(printed, [&](std::string_view l) {
        if (l.starts_with("blit-bin /")) bin = str_trim(l.substr(9));
    });
    if (bin.empty()) return {};
    const auto [package, name] = parts(t.id);
    const std::string program = bin + "/" + std::string(package) + (package.empty() ? "" : "/") + std::string(name);
    // (What a test finds its data by, as `bazel test` would set it.)
    for (const char* v : {"TEST_SRCDIR=", "RUNFILES_DIR="}) env->push_back(v + program + ".runfiles");
    env->push_back("TEST_WORKSPACE=_main");
    env->push_back("TEST_TARGET=" + t.id);
    env->push_back("BUILD_WORKSPACE_DIRECTORY=" + t.home);
    return program;
}

std::vector<std::pair<u32, std::string>> bazel_defs(std::string_view text) {
    std::vector<std::pair<u32, std::string>> out;
    for (BazelTarget& t : bazel_targets(text))
        if (t.kind.ends_with("_test")) out.emplace_back(t.line, std::move(t.name));
    return out;
}

bool bazel_defined(const TestCase& t, const std::string& path, std::string_view def) { return t.source == path && t.name == def; }

bool bazel_made_from(const TestCase& t, const std::string& path) {
    for (size_t at = t.target.find("\n" + path); at != std::string::npos; at = t.target.find("\n" + path, at + 1))
        if (const size_t end = at + 1 + path.size(); end == t.target.size() || t.target[end] == '\n') return true;
    return false;
}

// The line a failure is known by: the first that names a place in a file, else the last.
std::string failure_line(std::string_view text) {
    std::string last, place;
    each_line(text, [&](std::string_view l) {
        l = str_trim(l);
        if (l.empty()) return;
        last = l;
        const size_t colon = l.find(':');
        if (place.empty() && colon != std::string_view::npos && colon > 0 && l.substr(0, colon).find(' ') == std::string_view::npos && colon + 1 < l.size() && l[colon + 1] >= '0' && l[colon + 1] <= '9') place = l;
    });
    return place.empty() ? last : place;
}

}  // namespace

std::vector<TestOutcome> parse_bazel_events(std::string_view text) {
    std::vector<TestOutcome> out;
    std::map<std::string, std::string> printed;  // (each target's test's output, by label)
    std::string errors;                          // (what the build said)
    struct Unbuilt {
        std::string label, why;
    };
    std::vector<Unbuilt> unbuilt;
    std::map<std::string, std::string> bad;  // (not analysed: by label, why)
    each_line(text, [&](std::string_view l) {
        // (The events that matter by their first words: a large build has a hundred thousand others.)
        if (l.find("\"testSummary\"") == std::string_view::npos && l.find("\"targetCompleted\"") == std::string_view::npos && l.find("\"progress\"") == std::string_view::npos && l.find("\"aborted\"") == std::string_view::npos) return;
        json::Doc doc;
        if (!doc.parse(std::string(l))) return;
        const json::Value e = doc.root(), id = e["id"];
        if (const json::Value p = e["progress"]; p.exists()) {
            errors += p["stderr"].str();
            std::string* into = nullptr;
            each_line(p["stdout"].str(), [&](std::string_view s) {
                constexpr std::string_view kOpens = "==================== Test output for ";
                if (s.starts_with(kOpens)) {
                    s.remove_prefix(kOpens.size());
                    // ("//a:b:", or "//a:b (shard 1 of 2):")
                    s = s.substr(0, s.find(" ("));
                    if (s.ends_with(':')) s.remove_suffix(1);
                    into = &printed[bazel_label_of(s)];
                } else if (s.size() > 60 && s.find_first_not_of('=') == std::string_view::npos) {
                    into = nullptr;
                } else if (into && into->size() < kMostText) {
                    into->append(s).push_back('\n');
                }
            });
            return;
        }
        if (const json::Value a = e["aborted"]; a.exists()) {
            for (const char* k : {"targetCompleted", "configuredLabel", "unconfiguredLabel"})
                if (const std::string_view label = id[k]["label"].str(); !label.empty() && !a["description"].str().empty()) bad.emplace(bazel_label_of(label), std::string(a["description"].str()));
            return;
        }
        if (id["targetCompleted"].exists()) {
            const json::Value c = e["completed"];
            if (c.exists() && !c["success"].boolean()) unbuilt.push_back({bazel_label_of(id["targetCompleted"]["label"].str()), std::string(c["failureDetail"]["message"].str())});
            return;
        }
        const json::Value s = e["testSummary"];
        if (!s.exists()) return;
        TestOutcome o;
        o.classname = bazel_label_of(id["testSummary"]["label"].str());
        o.name = parts(o.classname).second;
        const std::string_view status = s["overallStatus"].str();
        const std::string_view ms = s["totalRunDurationMillis"].str();
        o.seconds = static_cast<double>(ms.empty() ? s["totalRunDurationMillis"].integer() : std::strtoll(std::string(ms).c_str(), nullptr, 10)) / 1000.0;
        o.result = status == "PASSED" || status == "FLAKY" ? TestCase::kPassed : status == "NO_STATUS" || status == "INCOMPLETE" ? TestCase::kNotRun : TestCase::kFailed;
        if (status == "FLAKY") o.message = "passed only when it was run again";
        if (status == "TIMEOUT") o.message = "timed out";
        if (status == "REMOTE_FAILURE") o.message = "its remote machine failed";
        if (status == "FAILED_TO_BUILD") return;  // (said below)
        out.push_back(std::move(o));
    });
    for (TestOutcome& o : out) {
        const auto it = printed.find(o.classname);
        if (o.result != TestCase::kFailed || it == printed.end()) continue;
        o.failure_text = without_escapes(it->second);
        if (o.message.empty()) o.message = failure_line(o.failure_text);
    }
    for (const auto& [label, why] : bad) unbuilt.push_back({label, why});
    for (const Unbuilt& u : unbuilt) {
        if (std::ranges::any_of(out, [&](const TestOutcome& o) { return o.classname == u.label && o.result != TestCase::kNotRun; })) continue;
        std::erase_if(out, [&](const TestOutcome& o) { return o.classname == u.label; });
        TestOutcome o;
        o.classname = u.label;
        o.name = parts(u.label).second;
        if (o.name.empty()) continue;
        o.result = TestCase::kFailed;
        // (The command that failed says which target it was for, a library the
        // test needs as often as the test: the compiler's words are after the
        // error of that one.)
        std::string from = "(from target " + u.label + ")";
        if (const size_t a = u.why.find("(from target "); a != std::string::npos) from = u.why.substr(a, u.why.find(')', a) + 1 - a);
        bool in = false;
        each_line(errors, [&](std::string_view l) {
            if (l.starts_with("ERROR: ")) in = l.find(from) != std::string_view::npos;
            else if (l.starts_with("INFO: ") || l.starts_with("WARNING: ") || l.starts_with("[")) in = false;
            else if (in && !l.empty() && !l.starts_with("Use --sandbox_debug") && o.failure_text.size() < kMostText) o.failure_text.append(l).push_back('\n');
        });
        std::string first;
        each_line(o.failure_text, [&](std::string_view l) {
            if (first.empty() && (l.find(" error: ") != std::string_view::npos || l.starts_with("error"))) first = l;
        });
        if (o.failure_text.empty()) o.failure_text = u.why;
        o.message = "does not build: " + (first.empty() ? u.why.substr(0, u.why.find('\n')) : first);
        out.push_back(std::move(o));
    }
    return out;
}

const char* bazel_test_list() {
    return "echo \"blit-root $(pwd)\"; echo \"blit-real $(pwd -P)\"; bazel query 'tests(//...)' --output=xml --keep_going --noshow_progress";
}

const TestAdapter& bazel_test_adapter() {
    static const TestAdapter a{"/BUILD.bazel|/BUILD", {"bazel"}, bazel_list, bazel_run, parse_bazel_events, bazel_program, bazel_build, bazel_built, bazel_defs, bazel_defined, nullptr, bazel_made_from, true};
    return a;
}

}  // namespace blit

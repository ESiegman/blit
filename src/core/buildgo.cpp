// Part of the build's output read for problems (buildscan.hpp): What `go test` prints: each test's outcome, what it said, where it failed; and the Go compiler's errors.
//
// With -v, "=== RUN   TestAdds" as each begins, what it logs under it
// ("    geo_test.go:12: got 2, want 3", more lines of one further in), then
// "--- FAIL: TestAdds (0.00s)", its subtests' the same, further in
// ("    --- FAIL: TestAdds/one_two (0.00s)"). Without -v only the failed ones
// are there, and what each logged comes after its own line. An example's
// "got:" and "want:" and a panic's trace come after the line too. The
// package they are all of is said last ("FAIL	example.com/geo	0.005s"),
// and a file is named without its folder: so all is kept until then.
#include <algorithm>
#include <cstdlib>

#include "buildscan.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kLogs = 10, kText = 600;  // (of one test: the last ones; and how much of each is kept)

bool digit(char c) { return c >= '0' && c <= '9'; }

size_t indent_of(std::string_view s) { return std::min(s.find_first_not_of(' '), s.size()); }

bool test_name(std::string_view s) {
    return s.find(' ') == std::string_view::npos && (s.starts_with("Test") || s.starts_with("Example") || s.starts_with("Fuzz"));
}

// "geo_test.go:12: got 2" ("/src/geo.go:12 +0x2" in a trace): the file, the
// line, and what is after them.
bool go_place(std::string_view s, std::string_view* file, u32* line, std::string_view* rest) {
    const size_t at = s.find(".go:");
    if (at == std::string_view::npos || at == 0 || at + 4 >= s.size() || !digit(s[at + 4])) return false;
    *file = s.substr(0, at + 3);
    u64 n = 0;
    size_t e = at + 4;
    for (; e < s.size() && digit(s[e]); ++e) n = std::min<u64>(n * 10 + static_cast<u64>(s[e] - '0'), 0xFFFFFFFFu);
    *line = static_cast<u32>(n);
    *rest = s.substr(e);
    return n > 0;
}

void more(std::string* to, std::string_view between, std::string_view text) {
    if (to->size() >= kText || text.empty()) return;
    if (!to->empty()) *to += between;
    *to += text.substr(0, kText - to->size());
}

}  // namespace

bool go_test_ended(std::string_view text, std::string_view* name, u8* result, double* seconds) {
    // (After what the test printed last, where that had no end of line.)
    const size_t at = text.rfind("--- ");
    if (at == std::string_view::npos || !text.ends_with("s)")) return false;
    const std::string_view t = text.substr(at + 4);
    const u8 how = t.starts_with("PASS: ") ? 1 : t.starts_with("FAIL: ") ? 2 : t.starts_with("SKIP: ") ? 3 : 0;
    const size_t open = t.rfind(" (");
    if (!how || open == std::string_view::npos || open <= 6 || !digit(t[open + 2]) || !test_name(t.substr(6, open - 6))) return false;
    *name = t.substr(6, open - 6);
    *result = how;
    *seconds = std::strtod(std::string(t.substr(open + 2)).c_str(), nullptr);
    return true;
}

bool go_package_ended(std::string_view text, std::string_view* package, bool* failed) {
    // (A tab is a space in a line the scan has read.)
    const auto tab = [](char c) { return c == '\t' || c == ' '; };
    *failed = text.starts_with("FAIL");
    if (text.size() < 6 || (!*failed && !text.starts_with("ok  ") && !text.starts_with("?   ")) || !tab(text[4])) return false;
    std::string_view rest = text.substr(5);
    const size_t end = rest.find_first_of("\t ");
    if (end == 0 || end == std::string_view::npos || end + 1 >= rest.size()) return false;
    *package = rest.substr(0, end);
    rest.remove_prefix(end + 1);  // ("0.002s", "(cached)", "[build failed]")
    return rest[0] == '[' || rest[0] == '(' || (digit(rest[0]) && rest.substr(0, rest.find_first_of("\t ")).ends_with('s'));
}

BuildScan::GoTest& BuildScan::go_test(std::string_view name) {
    const auto [it, fresh] = go_index_.try_emplace(std::string(name), go_tests_.size());
    if (fresh) go_tests_.emplace_back().name = std::string(name);
    go_at_ = static_cast<int>(it->second);
    go_log_ = std::string::npos;
    go_example_ = 0;
    return go_tests_[it->second];
}

bool BuildScan::go_line(std::string_view text) {
    if (text.starts_with("=== ")) {
        for (const std::string_view w : {"=== RUN ", "=== CONT ", "=== NAME ", "=== PAUSE "}) {
            if (!text.starts_with(w)) continue;
            const std::string_view name = str_trim(text.substr(w.size()), " \t");
            if (!test_name(name) || go_tests_.size() >= 20000) return false;
            go_test(name);
            go_trace_ = false;
            return true;
        }
        return false;
    }
    std::string_view name;
    u8 result = 0;
    double seconds = 0;
    bool failed = false;
    if (go_test_ended(text, &name, &result, &seconds) && go_tests_.size() < 20000) {
        GoTest& t = go_test(name);
        t.result = result, t.seconds = seconds;
        go_trace_ = false;
        return true;
    }
    if (go_package_ended(text, &name, &failed)) {
        go_end(name, failed);
        return true;
    }
    // The compiler's own, and go vet's: "geo/geo.go:3:28: undefined: x"
    // (from the folder go was run in: there, or its ./...).
    if (std::string_view said = text.starts_with("vet: ") ? text.substr(5) : text, file, rest; !go_trace_ && !said.empty() && said[0] != ' ') {
        u32 line = 0;
        if (go_place(said, &file, &line, &rest) && file.find(' ') == std::string_view::npos && rest.size() > 3 && rest[0] == ':' && digit(rest[1])) {
            u32 col = 0;
            size_t e = 1;
            for (; e < rest.size() && e < 8 && digit(rest[e]); ++e) col = col * 10 + static_cast<u32>(rest[e] - '0');
            if (rest.substr(e).starts_with(": ")) {
                add(file, line, col, 1, rest.substr(e + 2));
                return true;
            }
        }
    }
    if (go_at_ < 0) return false;
    GoTest* t = &go_tests_[static_cast<size_t>(go_at_)];
    if (text.starts_with("panic: ") || text.starts_with("fatal error: ")) {
        std::string_view said = text;
        if (const size_t again = said.find(" [recovered"); again != std::string_view::npos) said = said.substr(0, again);
        t->result = 2;
        go_trace_ = true;
        go_log_ = std::string::npos;
        t->logs.push_back({{}, 0, std::string(said.substr(0, kText)), lines_});
        return true;
    }
    if (go_trace_) {
        // (A test that ran out of time is named under it: "\t\tTestSlow (1s)".)
        if (const size_t open = text.find(" ("); text.starts_with("  ") && open != std::string_view::npos && open > 2 && test_name(text.substr(2, open - 2))) {
            GoLog log = std::move(t->logs.back());
            t->logs.pop_back();
            t->result = 0;
            GoTest& slow = go_test(text.substr(2, open - 2));
            slow.result = 2;
            slow.logs.push_back(std::move(log));
            return true;
        }
        // Its place: the first of the calls that is in the project, else
        // the first that is not the test runner's or the runtime's own.
        std::string_view file, rest;
        u32 line = 0;
        if (!t->logs.empty() && text.starts_with(' ') && go_place(text.substr(1), &file, &line, &rest)) {
            GoLog& log = t->logs.back();
            const bool ours = file.starts_with(base_ + "/"), had = log.file.starts_with(base_ + "/");
            if (!had && (ours || (log.file.empty() && !file.contains("/src/runtime/") && !file.contains("/src/testing/")))) log.file = std::string(file), log.line = line;
        }
        return true;
    }
    if (text == "PASS" || text == "FAIL" || text.starts_with("exit status ")) return true;
    const size_t in = indent_of(text);
    if (go_log_ != std::string::npos && in >= go_log_ + 4 && !t->logs.empty()) {
        more(&t->logs.back().text, " ", text.substr(in));
        return true;
    }
    go_log_ = std::string::npos;
    std::string_view file, rest;
    u32 line = 0;
    // (A Go whose own library has no debug information, as some gccgo's, does not know where: "    ???:1: got 2".)
    constexpr std::string_view kNowhere = "???:1: ";
    if (in >= 4 && text.substr(in).starts_with(kNowhere)) {
        if (t->logs.size() >= kLogs) t->logs.erase(t->logs.begin());
        t->logs.push_back({{}, 0, std::string(text.substr(in + kNowhere.size(), kText)), lines_});
        go_log_ = in;
        return true;
    }
    if (in >= 4 && go_place(text.substr(in), &file, &line, &rest) && rest.starts_with(": ") && file.find_first_of(" \t") == std::string_view::npos) {
        if (t->logs.size() >= kLogs) t->logs.erase(t->logs.begin());
        t->logs.push_back({std::string(file), line, std::string(rest.substr(2, kText)), lines_});
        go_log_ = in;
        return true;
    }
    if (t->result == 2 && t->name.starts_with("Example")) {
        if (text == "got:" || text == "want:") {
            if (text == "got:") t->logs.push_back({{}, 0, {}, lines_});
            go_example_ = text == "got:" ? 1 : 2;
            if (!t->logs.empty()) more(&t->logs.back().text, ", ", go_example_ == 1 ? "got" : "want");
            return true;
        }
        if (go_example_ && !t->logs.empty()) {
            more(&t->logs.back().text, " ", text);
            return true;
        }
    }
    return false;
}

// Where a file named without its folder is: in the package's, whose path
// ends as its folder does ("example.com/shapes/geo": geo/), else as any other name.
std::string BuildScan::go_file(std::string_view package, const std::string& file) {
    if (file.starts_with('/') || !exists_) return file;
    for (std::string_view in = package; !in.empty();) {
        const std::string there = std::string(in) + "/" + file;
        if (exists_(prefix_ + tidy_path(base_ + "/" + there))) return there;
        const size_t slash = in.find('/');
        in = slash == std::string_view::npos ? std::string_view{} : in.substr(slash + 1);
    }
    return file;
}

// A package's tests are all said: each a result (what its subtests said is
// its own), each line a failed one logged a problem.
void BuildScan::go_end(std::string_view package, bool failed) {
    u32 count[4] = {};  // (by result)
    std::unordered_map<std::string_view, size_t> tops;
    std::vector<TestResult> out;
    // (A test begun and not ended: the program ended in it.)
    for (GoTest& t : go_tests_)
        if (!t.result && failed) t.result = 2;
    for (const GoTest& t : go_tests_) {
        const std::string_view top = std::string_view(t.name).substr(0, t.name.find('/'));
        const auto [it, fresh] = tops.try_emplace(top, out.size());
        if (fresh) {
            TestResult r;
            r.name = std::string(top);
            r.framework = "Go";
            r.program = std::string(package);
            out.push_back(std::move(r));
        }
        TestResult& r = out[it->second];
        const bool own = top.size() == t.name.size();
        if (t.result == 2 || (own && r.result != 2)) r.result = t.result;  // (one that failed in it fails it)
        if (own) r.seconds = t.seconds;
        if (t.result == 3 && own && !t.logs.empty()) r.message = t.logs.back().text;
        if (t.result != 2) continue;
        for (const GoLog& log : t.logs) {
            more(&r.message, "; ", (own ? std::string() : t.name.substr(top.size() + 1) + ": ") + log.text);
            if (log.file.empty()) continue;
            const std::string path = go_file(package, log.file);
            r.path = resolve(path), r.line = log.line;
            if (BuildProblem* p = add(path, log.line, 0, 1, test_problem(log.text, t.name))) p->out_line = log.out_line;
        }
    }
    for (TestResult& r : out) {
        if (!r.result) continue;
        if (r.result == 2 && r.message.empty()) r.message = "failed, and did not say why";
        ++count[r.result];
        if (results_.size() < 10000) results_.push_back(std::move(r));
    }
    if (count[1] + count[2] + count[3]) tests_counted(count[1], count[2], count[3]);
    go_tests_.clear(), go_index_.clear();
    go_at_ = -1;
    go_log_ = std::string::npos;
    go_trace_ = false, go_example_ = 0;
}

}  // namespace blit

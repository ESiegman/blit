// Part of the build's output read for problems (buildscan.hpp): What Rust's test programs print, as cargo test and cargo-nextest run them, and a panic's place. (rustc's own errors are buildtools.cpp's.)
//
// Cargo names each program before it runs it ("     Running unittests
// src/lib.rs (target/debug/deps/app-0f3c)", "   Doc-tests app"); the test
// harness gives a line a test ("test tests::adds ... ok", "... FAILED",
// "... ignored, why"), then what the failed ones printed, each under
// "---- tests::fails stdout ----", and its count ("test result: FAILED. 2
// passed; 1 failed; ..."). nextest: "FAIL [   0.014s] (1/2) app
// tests::fails" (the program by its own id), and what it printed under it,
// further in. A panic: "thread 'tests::fails' (41) panicked at
// src/lib.rs:16:9:" and its message on the lines under it (before Rust
// 1.73, "panicked at 'message', src/lib.rs:16:9").
#include <algorithm>
#include <cstdlib>

#include "buildscan.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, " \t"); }

bool digit(char c) { return c >= '0' && c <= '9'; }

u32 number(std::string_view s) {
    u64 n = 0;
    for (size_t i = 0; i < s.size() && digit(s[i]); ++i) n = std::min<u64>(n * 10 + static_cast<u64>(s[i] - '0'), 0xFFFFFFFFu);
    return static_cast<u32>(n);
}

// The number before a word in a count: "2 passed; 1 failed; 0 ignored".
u32 count_of(std::string_view s, std::string_view word) {
    const size_t at = s.find(" " + std::string(word));
    if (at == std::string_view::npos) return 0;
    size_t b = at;
    while (b > 0 && digit(s[b - 1])) --b;
    return number(s.substr(b, at - b));
}

// "src/lib.rs:16:9" (with a ":" after it or not).
bool place(std::string_view s, std::string_view* path, u32* line, u32* col) {
    if (s.ends_with(':')) s.remove_suffix(1);
    const size_t c = s.rfind(':');
    const size_t l = c == std::string_view::npos || c == 0 ? std::string_view::npos : s.rfind(':', c - 1);
    if (l == std::string_view::npos || l == 0 || l + 1 >= c || c + 1 >= s.size() || !digit(s[l + 1]) || !digit(s[c + 1])) return false;
    *path = s.substr(0, l);
    *line = number(s.substr(l + 1));
    *col = number(s.substr(c + 1));
    return *line > 0;
}

}  // namespace

std::string cargo_program_name(std::string_view running) {
    std::string_view t = trim(running);
    const size_t open = t.rfind('(');
    if (!t.starts_with("Running ") || !t.ends_with(')') || open == std::string_view::npos || open < 8) return {};
    const std::string_view exe = t.substr(open + 1, t.size() - open - 2);
    std::string_view source = trim(t.substr(8, open - 8));
    if (source.starts_with("unittests")) source = trim(source.substr(9));
    return std::string(source) + " " + std::string(exe.substr(exe.rfind('/') + 1));
}

void BuildScan::rust_result(std::string_view name, u8 result, std::string_view message, std::string_view path, u32 line, double seconds) {
    if (name.empty() || results_.size() >= 10000) return;
    TestResult r;
    r.name = std::string(name);
    r.framework = "Rust";
    r.program = rust_program_;
    r.result = result;
    r.message = std::string(message.substr(0, 600));
    r.path = path.empty() ? std::string() : resolve(path);
    r.line = line;
    r.seconds = seconds;
    results_.push_back(std::move(r));
}

// A panic whose message has been read: a problem at its place, and where
// the test whose output it is in failed.
void BuildScan::rust_panic_end() {
    if (!rust_panic_) return;
    rust_panic_ = false;
    std::string_view path = rust_path_;
    u32 line = rust_line_, col = rust_col_;
    // (A documentation test is a program made of its lines: where it is in
    // the source is in its name, "src/lib.rs - add (line 4)".)
    if (const size_t dash = rust_test_.find(" - "), at = rust_test_.rfind("(line "); rust_program_.starts_with("doc:") && dash != std::string::npos && at != std::string::npos) {
        path = std::string_view(rust_test_).substr(0, dash);
        line = number(std::string_view(rust_test_).substr(at + 6));
        col = 0;
    }
    const std::string message = rust_message_.empty() ? std::string("panicked") : rust_message_;
    add(path, line, col, 1, (rust_test_.empty() ? std::string() : rust_test_ + ": ") + message);
    if (!rust_test_.empty()) rust_result(rust_test_, 2, message, path, line, 0);
}

bool BuildScan::rust_line(std::string_view text) {
    const std::string_view t = trim(text);
    if (rust_panic_) {
        // (Its message: to a blank line, a backtrace, or the harness's next word.)
        const bool over = t.empty() || t.starts_with("note: ") || t.starts_with("stack backtrace:") || t.starts_with("---- ") || t.starts_with("thread '") || text.starts_with("test ") || ++rust_lines_ > 40;
        if (!over) {
            if (rust_message_.size() < 600) {
                const bool colon = rust_message_.ends_with(':');
                rust_message_ += (rust_message_.empty() ? "" : colon ? " " : "; ") + std::string(t.substr(0, 600 - rust_message_.size()));
            }
            return true;
        }
        rust_panic_end();
        if (t.empty()) return true;
    }
    if (t.empty()) return false;
    switch (t[0]) {
        case 'R':  // "     Running unittests src/lib.rs (target/debug/deps/app-0f3c)" (and `target/debug/app`, a program run)
            if (text[0] == ' ' && t.starts_with("Running ") && t.ends_with(')')) {
                rust_program_ = cargo_program_name(t);
                if (rust_program_.empty()) return false;
                rust_test_.clear();
                return true;
            }
            return false;
        case 'D':
            if (text[0] == ' ' && t.starts_with("Doc-tests ")) {
                rust_program_ = "doc:" + std::string(trim(t.substr(10)));
                rust_test_.clear();
                return true;
            }
            return false;
        case '-':  // "---- tests::fails stdout ----"
            if (t.starts_with("---- ") && t.ends_with(" stdout ----") && t.size() > 17) {
                rust_test_ = std::string(t.substr(5, t.size() - 17));
                return true;
            }
            return false;
        case 't':
            if (t.starts_with("thread '")) {
                const size_t at = t.find("' ", 8), said = t.find("panicked at ");
                if (at == std::string_view::npos || said == std::string_view::npos || said < at) return false;
                std::string_view where = t.substr(said + 12), path;
                std::string_view message;
                if (where.starts_with('\''))
                    if (const size_t end = where.rfind("', "); end != std::string_view::npos && end > 0) message = where.substr(1, end - 1), where = where.substr(end + 3);
                u32 line = 0, col = 0;
                if (!place(where, &path, &line, &col)) return false;
                rust_path_ = std::string(path);
                rust_line_ = line;
                rust_col_ = col;
                rust_message_ = std::string(message.substr(0, 600));
                rust_panic_ = true;
                rust_lines_ = 0;
                if (!message.empty()) rust_panic_end();
                return true;
            }
            if (text.starts_with("test result: ") && text.find(" passed; ") != std::string_view::npos) {
                rust_test_.clear();
                tests_counted(count_of(text, "passed"), count_of(text, "failed"), count_of(text, "ignored"));
                return true;
            }
            if (text.starts_with("test ")) {
                const size_t dots = text.rfind(" ... ");
                if (dots == std::string_view::npos || dots <= 5) return false;
                std::string_view name = text.substr(5, dots - 5);
                const std::string_view how = text.substr(dots + 5);
                const u8 result = how == "ok" || how.starts_with("ok <") || how.starts_with("bench:") ? 1 : how.starts_with("FAILED") ? 2 : how.starts_with("ignored") ? 3 : 0;
                if (!result) return false;
                for (const std::string_view more : {" - should panic", " - compile fail", " - compile"})
                    if (name.ends_with(more)) name.remove_suffix(more.size());
                rust_test_.clear();
                rust_result(name, result, how.starts_with("ignored, ") ? how.substr(9) : std::string_view{});
                return true;
            }
            return false;
        default: break;
    }
    // nextest's: how it ended, "[   0.014s]", which of how many, the
    // program's id and the test's name.
    if (const size_t open = t.find(" ["), close = t.find("s] "); text[0] == ' ' && open != std::string_view::npos && close != std::string_view::npos && open < close) {
        std::string_view how = t.substr(0, open), rest = trim(t.substr(close + 3));
        const std::string seconds(trim(t.substr(open + 2, close - open - 2)));
        if (seconds.empty() || !(digit(seconds.back()))) return false;
        if (how == "Summary") {  // "Summary [   0.020s] 2 tests run: 1 passed (1 slow), 1 failed, 3 skipped"
            if (rest.find(" run: ") == std::string_view::npos) return false;
            rust_test_.clear();
            const u32 failed = count_of(rest, "failed") + count_of(rest, "timed out") + count_of(rest, "exec failed");
            tests_counted(count_of(rest, "passed"), failed, count_of(rest, "skipped"));
            return true;
        }
        if (how.starts_with("TRY ")) {  // ("TRY 2 PASS": a retry's)
            const size_t sp = how.find(' ', 4);
            how = sp == std::string_view::npos ? how : how.substr(sp + 1);
        }
        const u8 result = how == "PASS" || how == "FLAKY" || how == "LEAK" ? 1 : how == "FAIL" || how == "TIMEOUT" || how == "TMT" || how == "ABORT" || how == "XFAIL" || how.starts_with("SIG") ? 2 : 0;
        if (!result) return false;  // (SLOW: it goes on)
        if (rest.starts_with('('))
            if (const size_t end = rest.find(") "); end != std::string_view::npos) rest = trim(rest.substr(end + 2));
        const size_t sp = rest.find(' ');
        if (sp == std::string_view::npos) return false;
        rust_program_ = std::string(rest.substr(0, sp));
        const std::string name(trim(rest.substr(sp + 1)));
        rust_result(name, result, how == "FAIL" || result == 1 ? std::string_view{} : how, {}, 0, std::strtod(seconds.c_str(), nullptr));
        rust_test_ = result == 2 ? name : std::string();
        return true;
    }
    return false;
}

}  // namespace blit

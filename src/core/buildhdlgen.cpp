// Part of the build's output read for problems (buildscan.hpp): what the
// tools of languages that write Verilog print. Veryl's errors and failed
// tests, and SpinalHDL's, through sbt or mill or the JVM alone. (Amaranth's
// are Python's tracebacks.)
//
// Veryl draws its errors as miette, a Rust library, does: the error's name
// and a page about it, what is wrong after a cross or a warning sign, a
// diagram whose first line has the place and whose labels point into it,
// and a "help:". Several labels are notes, each at its line:
//
//     Error: multiple_assignment (https://doc.veryl-lang.org/...)
//
//       × "a" is assigned in multiple procedural blocks
//         ╭─[/work/src/c.veryl:10:13]
//      10 │             a = 0;
//         ·             ┬
//         ·             ╰── Assigned
//         ╰────
//       help: ...
//
// SpinalHDL says what is wrong with a design as it is elaborated in a line,
// then the stack of the code that made it, its own library's frames first:
//
//     NO DRIVER ON (toplevel/io_r : out Bool) (...), defined at
//         at bad.Bad$$anon$1.<init>(Bad.scala:9)
//
// sbt and mill put "[error] " before a compiler's lines and "[info] " or
// "[error] " before a program's.
#include <algorithm>
#include <utility>

#include "buildscan.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, " \t"); }

bool digit(char c) { return c >= '0' && c <= '9'; }

u32 number(std::string_view s, size_t* at) {
    u64 n = 0;
    for (; *at < s.size() && digit(s[*at]); ++*at) n = std::min<u64>(n * 10 + static_cast<u64>(s[*at] - '0'), 0xFFFFFFFFu);
    return static_cast<u32>(n);
}

// "path:16:13" (or "path:16"), and what follows it.
bool place(std::string_view s, std::string_view* path, u32* line, u32* col, std::string_view* rest) {
    size_t c = s.find(':');
    while (c != std::string_view::npos && !(c + 1 < s.size() && digit(s[c + 1]))) c = s.find(':', c + 1);
    if (c == std::string_view::npos || c == 0) return false;
    *path = s.substr(0, c);
    size_t i = c + 1;
    *line = number(s, &i), *col = 0;
    if (i + 1 < s.size() && s[i] == ':' && digit(s[i + 1])) ++i, *col = number(s, &i);
    *rest = s.substr(i);
    return *line > 0;
}

bool scala(std::string_view path) { return path.ends_with(".scala") || path.ends_with(".sc") || path.ends_with(".sbt") || path.ends_with(".mill"); }

constexpr size_t kMost = 600;

}  // namespace

// A held error added, once its diagram and its help have been read.
void BuildScan::hdlgen_flush() {
    if (gen_ == kGenDiagram && !gen_problem_.path.empty())
        if (BuildProblem* p = add(gen_problem_.path, gen_problem_.line, gen_problem_.col, gen_problem_.severity, gen_problem_.message)) {
            p->code = gen_problem_.code;
            for (BuildNote& n : gen_problem_.notes) {
                if (!n.path.empty()) n.path = resolve(n.path);
                p->notes.push_back(std::move(n));
            }
        }
    gen_ = kGenNone;
    gen_problem_ = {};
}

void BuildScan::hdlgen_end() {
    hdlgen_flush();
    gen_code_.clear(), gen_said_.clear();
}

bool BuildScan::hdlgen_line(std::string_view text) {
    const std::string_view t = trim(text);
    if (gen_ == kGenDiagram) {
        BuildProblem& p = gen_problem_;
        const bool placed = !p.path.empty();
        if (t.empty()) return true;
        if (const size_t open = t.find("\xE2\x94\x80["); open != std::string_view::npos && t.ends_with(']') && (t.starts_with("\xE2\x95\xAD") || t.starts_with(","))) {  // ╭─[path:line:col]
            std::string_view path, rest;
            u32 line = 0, col = 0;
            if (!placed && place(t.substr(open + 4, t.size() - open - 5), &path, &line, &col, &rest)) p.path = std::string(path), p.line = line, p.col = col;
            return true;
        }
        if (!placed) {
            if (t.starts_with("\xE2\x94\x82")) {  // │: its message goes on
                if (p.message.size() < kMost) p.message += " " + std::string(trim(t.substr(3)).substr(0, kMost - p.message.size()));
                return true;
            }
            hdlgen_flush();  // (no place: a summary of errors said already, or another tool's)
        } else {
            if (digit(t[0]) && t.find("\xE2\x94\x82") != std::string_view::npos) {  // "10 │ source"
                size_t i = 0;
                gen_line_ = number(t, &i);
                return true;
            }
            if (t.starts_with("\xC2\xB7")) {  // ·  the marks under it, and "╰── Assigned"
                static constexpr std::string_view kLabel = "\xE2\x95\xB0\xE2\x94\x80\xE2\x94\x80 ";
                if (const size_t l = t.find(kLabel); l != std::string_view::npos) {
                    const std::string_view said = trim(t.substr(l + kLabel.size()));
                    if (said != "Error location" && gen_line_ != p.line && p.notes.size() < kMaxNotes) p.notes.push_back({p.path, gen_line_, 0, std::string(said)});
                }
                return true;
            }
            if (t.starts_with("\xE2\x95\xB0")) return true;  // ╰────
            if (t.starts_with("help:")) {
                if (const std::string_view h = trim(t.substr(5)); !h.empty()) p.notes.push_back({{}, 0, 0, "help: " + std::string(h.substr(0, kMost))});
                return true;
            }
            if (text.starts_with("        ") && !p.notes.empty() && p.notes.back().path.empty()) {  // (the help goes on)
                p.notes.back().message += " " + std::string(t.substr(0, kMost));
                return true;
            }
            hdlgen_flush();
        }
    }
    // The error's name, for the one drawn under it.
    for (const std::string_view head : {"Error: ", "Warning: "})
        if (text.starts_with(head)) {
            const std::string_view name = trim(text.substr(head.size()));
            const size_t end = std::min(name.find(" ("), name.size());
            if (end > 0 && name.find(' ') >= end && (end == name.size() ? name.find("::") != std::string_view::npos : name.substr(end).starts_with(" (http"))) {
                gen_code_ = std::string(name.substr(0, end)), gen_code_at_ = lines_;
                return true;
            }
        }
    if (const bool error = t.starts_with("\xC3\x97 "); (error || t.starts_with("\xE2\x9A\xA0 ")) && (text.starts_with("  ") || text.starts_with("Error:"))) {  // × and ⚠
        gen_ = kGenDiagram, gen_line_ = 0;
        gen_problem_ = {};
        gen_problem_.severity = error ? 1 : 2;
        gen_problem_.message = std::string(trim(t.substr(error ? 3 : 4)).substr(0, kMost));
        if (lines_ - gen_code_at_ <= 3) gen_problem_.code = gen_code_;
        gen_code_.clear();
        return true;
    }
    // Veryl's own tests: "[ERROR]       Failed test (test_native): led is wrong".
    if (text.starts_with("[ERROR]")) {
        const std::string_view said = trim(text.substr(7));
        if (said.starts_with("Failed test (")) {
            const size_t close = said.find(')');
            if (close == std::string_view::npos) return false;
            const std::string test(said.substr(13, close - 13));
            const std::string message(trim(said.substr(std::min(close + 1, said.size())).starts_with(":") ? said.substr(close + 2) : std::string_view()));
            if (results_.size() < 10000) {
                TestResult r;
                r.name = test, r.framework = "Veryl", r.result = 2, r.message = message.substr(0, kMost);
                results_.push_back(std::move(r));
            }
            if (BuildProblem* p = add("veryl", 1, 0, 1, test + ": " + (message.empty() ? "failed" : message))) p->code = "test";
            return true;
        }
    }
    if (text.starts_with("[INFO ]") || text.starts_with("[ERROR]"))
        if (const size_t at = text.find("Completed tests : "); at != std::string_view::npos) {
            size_t i = at + 18;
            const u32 passed = number(text, &i);
            const size_t comma = text.find(", ", i);
            i = comma == std::string_view::npos ? text.size() : comma + 2;
            tests_counted(passed, number(text, &i), 0);
            return true;
        }
    // sbt's and mill's: what kind of line, then the line.
    std::string_view body = text;
    u8 severity = 0;
    if (text.starts_with("[error] ")) body = text.substr(8), severity = 1;
    else if (text.starts_with("[warn] ")) body = text.substr(7), severity = 2;
    else if (text.starts_with("[info] ")) body = text.substr(7), severity = 3;
    else if (text == "[error]" || text == "[warn]" || text == "[info]") body = {};  // (a blank line of the program's)
    if (severity == 1 || severity == 2) {  // "/work/hw/Counter.scala:27:13: not found: value totl"
        std::string_view path, rest;
        u32 line = 0, col = 0;
        const std::string_view b = trim(body);
        if (gen_place_.line && gen_place_at_ + 1 == lines_ && !b.empty()) {  // (mill's place, a line before what it is of)
            const BuildNote p = std::exchange(gen_place_, BuildNote());
            if (!b.starts_with("at ")) return add(p.path, p.line, p.col, gen_place_severity_, b), true;
        }
        if (b.find(' ') > b.find(":") && place(b, &path, &line, &col, &rest) && scala(path) && path.find(' ') == std::string_view::npos) {
            if (rest.starts_with(':')) rest.remove_prefix(1);
            rest = trim(rest);
            for (const std::string_view word : {"error: ", "warning: "})
                if (rest.starts_with(word)) rest.remove_prefix(word.size());
            if (rest.empty()) gen_place_.path = std::string(path), gen_place_.line = line, gen_place_.col = col, gen_place_severity_ = severity, gen_place_at_ = lines_;
            else add(path, line, col, severity, rest);
            return true;
        }
    }
    // A stack's frames: "    at bad.Bad.<init>(Bad.scala:11)".
    const std::string_view b = trim(body);
    const bool frame = b.starts_with("at ") && b.ends_with(')') && b.find('(') != std::string_view::npos;
    if (!frame) {
        if (!b.empty()) gen_said_ = std::string(b.substr(0, kMost)), gen_framed_ = false;
        return false;
    }
    if (gen_said_.empty() || gen_framed_ || gen_said_.starts_with("SpinalHDL compiler exit stack")) return !gen_said_.empty();
    const std::string_view where = b.substr(3, b.find('(') - 3);
    if (where.starts_with("spinal.") || where.starts_with("scala.") || where.starts_with("java.") || where.starts_with("jdk.") || where.starts_with("sun.")) return true;
    std::string_view path, rest;
    u32 line = 0, col = 0;
    std::string_view in = b.substr(b.find('(') + 1);
    in.remove_suffix(1);
    if (!place(in, &path, &line, &col, &rest) || !scala(path)) return false;
    gen_framed_ = true;  // (the first of the design's own: those under it are what called it)
    std::string_view said = gen_said_;
    static constexpr std::string_view kThrown = "Exception in thread \"main\" ";
    if (said.starts_with(kThrown)) said.remove_prefix(kThrown.size());
    for (const std::string_view tail : {", defined at", " at"})
        if (said.ends_with(tail)) said.remove_suffix(tail.size());
    add(path, line, 0, said.starts_with("[Warning]") ? 2 : 1, trim(said));
    return true;
}

}  // namespace blit

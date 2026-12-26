#include "buildscan.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>

#include "strutil.hpp"
#include "windowshost.hpp"
#include "cxxtext.hpp"
#include "fsio.hpp"
#include "hops.hpp"

namespace blit {

namespace {

constexpr size_t kMaxMessage = 600;  // bytes of a problem's message kept

bool digit(char c) { return c >= '0' && c <= '9'; }
bool ident(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || digit(c) || c == '_' || c == '.'; }

std::string_view trim_left(std::string_view s) { return str_trim_left(s, " \t"); }

std::string_view trim(std::string_view s) { return str_trim(s, " \t"); }

u32 number(std::string_view s) {
    u64 n = 0;
    for (const char c : s) n = std::min<u64>(n * 10 + static_cast<u64>(c - '0'), 0xFFFFFFFFu);
    return static_cast<u32>(n);
}

// "path:line" or "path:line:col" at the end of s: the path, and the numbers.
bool split_location(std::string_view s, std::string_view* path, u32* line, u32* col) {
    size_t e = s.size(), d = e;
    while (d > 0 && digit(s[d - 1])) --d;
    if (d == e || d == 0 || s[d - 1] != ':') return false;
    u32 last = number(s.substr(d, e - d));
    size_t at = d - 1;  // the ':' before the last number
    size_t d0 = at;
    while (d0 > 0 && digit(s[d0 - 1])) --d0;
    if (d0 < at && d0 > 0 && s[d0 - 1] == ':') {  // two numbers: the line and the column
        *line = number(s.substr(d0, at - d0));
        *col = last;
        at = d0 - 1;
    } else {
        *line = last;
        *col = 0;
    }
    *path = trim_left(s.substr(0, at));
    return !path->empty();
}

// A Python name that ends one of its exceptions or warnings ("ValueError",
// "json.decoder.JSONDecodeError", "DeprecationWarning"), at the start of s,
// followed by nothing or ':'. 0: not one; 1 an error; 2 a warning.
u8 python_name(std::string_view s, bool any) {
    size_t n = 0;
    while (n < s.size() && ident(s[n])) ++n;
    if (n == 0 || digit(s[0]) || s[0] == '.' || (n < s.size() && s[n] != ':')) return 0;
    const std::string_view name = s.substr(0, n);
    if (name.ends_with("Warning")) return 2;
    if (any || name.ends_with("Error") || name.ends_with("Exception")) return 1;
    return 0;
}

}  // namespace

std::string tidy_path(std::string_view path) {
    const bool rooted = !path.empty() && path[0] == '/';
    std::vector<std::string_view> parts;
    while (!path.empty()) {
        const size_t slash = path.find('/');
        const std::string_view part = path.substr(0, slash);
        path = slash == std::string_view::npos ? std::string_view{} : path.substr(slash + 1);
        if (part.empty() || part == ".") continue;
        if (part == ".." && !parts.empty() && parts.back() != "..") parts.pop_back();
        else if (part != ".." || !rooted) parts.push_back(part);
    }
    std::string out = rooted ? "/" : "";
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i) out += '/';
        out += parts[i];
    }
    return out.empty() ? "." : out;
}

BuildScan::BuildScan(std::string dir, std::function<bool(const std::string&)> exists, std::function<std::string(const std::string&)> by_name)
    : exists_(std::move(exists)), by_name_(std::move(by_name)) {
    made_ = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();  // (as buildprogress.cpp's now_s)
    if (dir.starts_with("ssh://") || hop_scheme(dir)) {
        const size_t slash = dir.find('/', dir.find("://") + 3);
        prefix_ = dir.substr(0, slash);
        dir = slash == std::string::npos ? "/" : dir.substr(slash);
    }
    base_ = tidy_path(dir);
    windows_ = windows_folder(base_);
}

// ---------------------------------------------------------------- the bytes

void BuildScan::feed(std::string_view bytes) {
    const char* p = bytes.data();
    const char* const e = p + bytes.size();
    while (p < e) {
        if (!esc_.inside()) {
            // A run of plain text (UTF-8 included) goes on the line at once.
            const char* q = p;
            while (q < e && static_cast<u8>(*q) >= 0x20 && *q != 0x7F) ++q;
            if (q > p) {
                if (cr_) cr_redraw();
                if (line_.size() < kMaxLine) line_.append(p, std::min<size_t>(static_cast<size_t>(q - p), kMaxLine - line_.size()));
                line_new_ = true;
                p = q;
                continue;
            }
        }
        const char c = *p++;
        const EscapeScan::Got got = esc_.take(c);
        if (got == EscapeScan::kOsc) osc(esc_.osc());
        if (got != EscapeScan::kText) continue;
        if (c == '\n') {
            cr_ = false;
            line_new_ = false;
            line(line_);
            line_.clear();
        } else if (c == '\r') {
            cr_ = true;
        } else if (c == '\t') {
            if (cr_) cr_redraw();
            if (line_.size() < kMaxLine) line_ += ' ';
            line_new_ = true;
        } else if (c == '\b') {
            if (!line_.empty()) line_.pop_back();
            line_new_ = true;
        }  // (the other controls are nothing on the line)
    }
    // The line still being written (a bar redrawn with \r and no newline):
    // read for an engine's progress as it is now.
    if (line_new_ && !line_.empty()) {
        line_new_ = false;
        if (!wants_screen()) progress_line(line_, true);  // (one drawn in place: its rows, screen)
    }
}

// blit's pytest plugin's word of a test as it ends (apptest.cpp), in an OSC
// sequence the terminal passes over: "1337;blit-test;" then its outcome,
// node id, the file and line it failed at, its seconds and its message,
// tab separated. A failure is a problem at its line too.
void BuildScan::osc(std::string_view text) {
    constexpr std::string_view kMine = "1337;blit-test;", kStress = "1337;blit-stress;";
    if (text.starts_with(kStress)) {
        TestResult r;
        r.framework = kStressResult;
        r.name = std::string(text.substr(kStress.size(), 200));
        results_.push_back(std::move(r));
        return;
    }
    if (!text.starts_with(kMine)) return;
    text.remove_prefix(kMine.size());
    std::string_view part[6];
    for (int i = 0; i < 6; ++i) {
        const size_t tab = i < 5 ? text.find('\t') : std::string_view::npos;
        part[i] = text.substr(0, tab);
        text = tab == std::string_view::npos ? std::string_view() : text.substr(tab + 1);
    }
    TestResult r;
    r.framework = "pytest";
    r.result = part[0] == "passed" ? 1 : part[0] == "failed" ? 2 : part[0] == "skipped" ? 3 : 0;
    if (!r.result || part[1].empty()) return;
    r.name = std::string(part[1]);
    r.line = static_cast<u32>(std::strtoul(std::string(part[3]).c_str(), nullptr, 10));
    r.seconds = std::strtod(std::string(part[4]).c_str(), nullptr);
    r.message = std::string(part[5].substr(0, kMaxMessage));
    if (!part[2].empty()) r.path = resolve(part[2]);
    if (r.result == 2 && !part[2].empty() && r.line) {
        const std::string_view name = part[1].substr(part[1].rfind("::") == std::string_view::npos ? 0 : part[1].rfind("::") + 2);
        telling_ = true;
        add(part[2], r.line, 0, 1, std::string(name) + " failed" + (r.message.empty() ? "" : ": " + r.message));
        telling_ = false;
        tested_.insert(r.path + ":" + std::to_string(r.line));
    }
    results_.push_back(std::move(r));
}

// A carriage return, and text after it: the line is written over. What it
// was is read for an engine's progress first (a bar redrawn in place).
void BuildScan::cr_redraw() {
    if (line_new_ && !line_.empty()) progress_line(line_, true);
    line_new_ = false;
    line_.clear();
    cr_ = false;
}

void BuildScan::finish(bool ended) {
    if (!line_.empty()) line(line_);
    line_.clear();
    line_new_ = false;
    cr_ = false;
    esc_ = EscapeScan(8192);
    wrapped_end();
    chain_.clear();
    sanitizer_end();
    san_ = false;
    cmake_end();
    gpu_end();
    gpu_on_ = false;
    validation_end();
    matcher_end();
    tool_end();
    rust_panic_end();
    go_end({}, false);
    hdlgen_end();
    test_end(ended);
    tested_.clear();
    progress_end();
    matlab_end();
    octave_end();
    mat_warned_ = false;
    py_ = false;
}

// ---------------------------------------------------------------- the lines

void BuildScan::line(std::string_view text) {
    ++lines_;
    while (!text.empty() && (text.back() == ' ' || text.back() == '\r')) text.remove_suffix(1);
    std::string there;  // (a Windows machine's: its paths as blit has them)
    if (windows_ && text.find(':') != std::string_view::npos) text = there = windows_line(text);
    if (wrap_) {
        // Clang's wrapped message goes on six spaces in (its source line,
        // "    3 | x", and carets, "      |   ^", are not part of it). With
        // no line numbers (Clang before 17, or told not to) the source line
        // is as it is, and one six spaces in looks the same: so the last
        // such line is held until the next shows it was not the source
        // line above the carets.
        const bool carets = text.starts_with("      |") || (text.find_first_not_of(" ^~") == std::string_view::npos && text.find_first_of("^~") != std::string_view::npos);
        if (!carets && text.size() > 6 && text.starts_with("      ") && text[6] != ' ' && text[6] != '|' && text[6] != '^' && text[6] != '~') {
            wrapped_join();
            wrap_held_ = true;
            wrap_line_.assign(text.substr(6, kMaxMessage));
            return;
        }
        if (carets) wrap_held_ = false;
        wrapped_stop();
    }
    if (gpu_line(text) || validation_line(text) || matcher_line(text)) return;
    if (report_line(text)) return;
    if (cmake_ && cmake_line(text)) return;
    if (sanitizer_line(text)) return;
    if (python_line(text)) return;
    if (matlab_line(text)) return;
    if (text.starts_with("CMake ")) {
        // "CMake Error at CMakeLists.txt:3 (add_executable):", "CMake Warning
        // (dev) in CMakeLists.txt:", "CMake Deprecation Warning at x.cmake:9 (cmake_minimum_required):"
        size_t at = text.find(" at ");
        const size_t in = text.find(" in ");
        if (at == std::string_view::npos || (in != std::string_view::npos && in < at)) at = in;
        if (at != std::string_view::npos && text.ends_with(':') && at > 6) {
            const std::string_view kind = text.substr(6, at - 6);
            std::string_view where = text.substr(at + 4, text.size() - at - 5);
            if (where.ends_with(')'))
                if (const size_t paren = where.rfind(" ("); paren != std::string_view::npos) where = where.substr(0, paren);
            std::string_view path = where;
            u32 line = 1, col = 0;
            if (!split_location(where, &path, &line, &col)) path = trim(where), line = 1;
            if (!path.empty() && (kind.find("Error") != std::string_view::npos || kind.find("Warning") != std::string_view::npos)) {
                cmake_ = true;
                cmake_problem_.path = std::string(path);
                cmake_problem_.line = std::max(line, 1u);
                cmake_problem_.severity = kind.find("Error") != std::string_view::npos ? 1 : 2;
                cmake_problem_.message.clear();
                cmake_outside_ = path.starts_with('/') && !path.starts_with(base_ + "/");
                cmake_held_ = cmake_stack_ = cmake_value_ = false;
                return;
            }
        }
    }
    if (text.starts_with("make") || text.starts_with("gmake") || text.starts_with("ninja: ")) {
        if (text.find(": Entering directory ") != std::string_view::npos || text.find(": Leaving directory ") != std::string_view::npos) {
            entered(text);
            return;
        }
    }
    // "make -C sub" as make echoes it: a folder relative paths may be from
    // (macOS's make says nothing when it goes into one).
    if (const size_t c = text.find(" -C "); c != std::string_view::npos && text.substr(0, c).find("make") != std::string_view::npos) {
        std::string_view dir = trim_left(text.substr(c + 4));
        dir = dir.substr(0, dir.find(' '));
        // (From the folder it is in now, or the build's own: whichever has the file.)
        for (const std::string* from : {dirs_.empty() ? &base_ : &dirs_.back(), &base_}) {
            std::string full = dir.starts_with('/') ? tidy_path(dir) : tidy_path(*from + "/" + std::string(dir));
            if (!dir.empty() && hints_.size() < 64 && std::ranges::find(hints_, full) == hints_.end()) {
                hints_.push_back(std::move(full));
                resolved_.clear();
            }
        }
    }
    if (progress_line(text, false)) return;          // (before the tools': esptool's "ERROR: A fatal error occurred: ...")
    if (hdlgen_line(text) || rust_line(text) || go_line(text) || suite_line(text) || test_line(text) || tool_line(text)) return;  // (the tests' first: timing's "ERROR: Max frequency ..." is theirs, a warning)
    if (tex_line(text)) return;
    compiler_line(text);
}

// LaTeX with -file-line-error: "./main.tex:12: Undefined control
// sequence." (a .tex, .sty, .cls, .ltx, .dtx or .bib file). Typst's:
// "error: unknown variable: x" (or "warning: ..."), its place on a line a
// little under it, "   ┌─ main.typ:3:5".
bool BuildScan::tex_line(std::string_view text) {
    if (text.starts_with("error: ") || text.starts_with("warning: ")) {
        typst_sev_ = text[0] == 'e' ? 1 : 2;
        typst_message_.assign(trim(text.substr(text.find(':') + 1)).substr(0, kMaxMessage));
        typst_line_ = lines_;
        return false;  // (read as itself too: "error: ..." of any other tool)
    }
    if (typst_sev_ && lines_ <= typst_line_ + 3) {
        if (const size_t at = text.find("\xE2\x94\x8C\xE2\x94\x80 "); at != std::string_view::npos) {  // "┌─ "
            std::string_view path;
            u32 line = 0, col = 0;
            if (split_location(trim(text.substr(at + 7)), &path, &line, &col) && path.ends_with(".typ")) {
                add(path, std::max(line, 1u), col, typst_sev_, typst_message_);
                typst_sev_ = 0;
                return true;
            }
        }
    } else {
        typst_sev_ = 0;
    }
    const size_t p = text.find(": ");
    if (p == std::string_view::npos || p == 0) return false;
    std::string_view path;
    u32 line = 0, col = 0;
    if (!split_location(text.substr(0, p), &path, &line, &col) || col != 0 || line == 0) return false;
    static constexpr std::string_view kExts[] = {".tex", ".sty", ".cls", ".ltx", ".dtx", ".bib"};
    if (std::ranges::none_of(kExts, [&](std::string_view e) { return path.ends_with(e); })) return false;
    if (path.starts_with("./")) path.remove_prefix(2);
    add(path, line, 0, 1, trim(text.substr(p + 2)));
    return true;
}

// The lines under CMake's: the message is the first paragraph of them.
// One placed outside the project (in a module of CMake's own) waits for
// the call stack under it, and is placed at its first frame in the project
// (relative, or under the build's folder), saying where it was. False: the
// line is not one of them (it is read as itself).
bool BuildScan::cmake_line(std::string_view text) {
    BuildProblem& p = cmake_problem_;
    const std::string_view t = trim(text);
    if (cmake_stack_) {
        if (t.empty() || text[0] != ' ') return cmake_end(), t.empty();
        std::string_view where = t, path;
        if (const size_t paren = where.rfind(" ("); paren != std::string_view::npos && where.ends_with(')')) where = where.substr(0, paren);
        u32 line = 0, col = 0;
        if (cmake_outside_ && split_location(where, &path, &line, &col) && (!path.starts_with('/') || path.starts_with(base_ + "/"))) {
            if (p.message.empty()) p.message = p.severity == 1 ? "CMake Error" : "CMake Warning";
            p.message += " (from " + p.path + ":" + std::to_string(p.line) + ")";
            p.path = std::string(path);
            p.line = std::max(line, 1u);
            cmake_outside_ = false;
        }
        return true;
    }
    if (cmake_outside_ && t == "Call Stack (most recent call first):") {
        cmake_stack_ = true;
        return true;
    }
    if (cmake_held_) {  // (its first paragraph read: what is under it is read as itself, until the call stack)
        if (t.empty() || text[0] == ' ') return false;
        return cmake_end(), false;
    }
    if (t.empty() || text[0] == ' ') {
        // (The blank line before it, or before what it says it is about, or
        // after that (a value set apart: "The CMAKE_C_COMPILER:", its name,
        // then "is not a full path and was not found in the PATH.").)
        if (t.empty() && (p.message.empty() || p.message.ends_with(':') || cmake_value_)) return true;
        if (!t.empty()) {
            cmake_value_ = text.starts_with("    ") && p.message.ends_with(':');
            if (p.message.size() < kMaxMessage) {
                if (!p.message.empty()) p.message += ' ';
                p.message.append(t.substr(0, kMaxMessage - std::min(kMaxMessage, p.message.size())));
            }
            return true;
        }
        if (cmake_outside_) {
            cmake_held_ = true;
            return true;
        }
    }
    cmake_end();
    return t.empty();
}

void BuildScan::cmake_end() {
    if (!cmake_) return;
    cmake_ = cmake_held_ = cmake_stack_ = false;
    BuildProblem& p = cmake_problem_;
    if (p.message.empty()) p.message = p.severity == 1 ? "CMake Error" : "CMake Warning";
    add(p.path, p.line, 0, p.severity, p.message);
}

namespace {

// Whether a Python file is one of an installed library's: Python's own
// ("/usr/lib/python3.12/json/decoder.py", a zip of it), or a package's.
bool python_library(std::string_view path) {
    if (path.find("site-packages/") != std::string_view::npos || path.find("dist-packages/") != std::string_view::npos) return true;
    for (const std::string_view lead : {"lib/python", "lib64/python", "lib/pypy"})
        for (size_t at = 0; (at = path.find(lead, at)) != std::string_view::npos; ++at)
            if (const size_t end = at + lead.size(); (at == 0 || path[at - 1] == '/') && end < path.size() && digit(path[end])) return true;
    return false;
}

}  // namespace

// Python's tracebacks: each frame ("  File "path", line 3, in f"), the
// source and carets under it, and the exception last, unindented. False:
// the line is not part of one.
bool BuildScan::python_line(std::string_view text) {
    const std::string_view t = trim_left(text);
    if (t.starts_with("File \"")) {
        const size_t q = t.find('"', 6);
        if (q == std::string_view::npos || !t.substr(q + 1).starts_with(", line ")) return false;
        std::string_view n = t.substr(q + 8);
        size_t d = 0;
        while (d < n.size() && digit(n[d])) ++d;
        if (!d) return false;
        py_ = true;
        const std::string_view path = t.substr(6, q - 6);
        // (Not "<frozen runpy>", "<string>": the innermost of the program's own
        // files; one of a library's only where there is none.)
        if (const bool library = python_library(path_inside(path, base_)); !path.starts_with('<') && (!library || py_library_ || py_path_.empty())) {
            py_library_ = library;
            py_path_ = std::string(path);
            py_line_ = std::max(number(n.substr(0, d)), 1u);
        }
        return true;
    }
    if (text.starts_with("Traceback (most recent call last):")) {
        py_ = true;
        py_path_.clear();
        return true;
    }
    if (!py_) return false;
    if (text.empty() || text[0] == ' ' || text[0] == '\t') return true;  // the source, the carets
    py_ = false;
    if (!python_name(text, true)) return false;
    if (!py_path_.empty()) add(py_path_, py_line_, 0, 1, text);
    py_path_.clear();
    return true;
}

// A sanitizer's report: "==4242==ERROR: AddressSanitizer: heap-buffer-
// overflow on address ...", "WARNING: ThreadSanitizer: data race (pid=7)",
// then what was read or written ("READ of size 4 at ..."), a stack ("#0
// 0x1234 in main /src/a.c:6:13" from ASan, "#0 worker /src/t.c:8 (t+0x12)"
// from TSan), more stacks, and "SUMMARY: ...". The first frame of a stack
// in a file of the program's own (not the system's) is where the problem
// is; a leak report has a stack for each leak, each a problem. Every frame
// is a note of the problem, and so is the line over each stack ("READ of
// size 4 thread T0", "allocated by thread T0 here", ThreadSanitizer's
// "Previous write of size 4 by thread T1": a race's two accesses, one
// problem).
bool BuildScan::sanitizer_line(std::string_view text) {
    const std::string_view t = trim_left(text);
    for (const std::string_view kind : {"HWAddressSanitizer: ", "AddressSanitizer: ", "LeakSanitizer: ", "ThreadSanitizer: ", "MemorySanitizer: "}) {
        const size_t at = t.find(kind);
        if (at == std::string_view::npos || t.starts_with("SUMMARY:") || !(t.find("ERROR: ") < at || t.find("WARNING: ") < at)) continue;
        std::string_view what = t.substr(at);
        for (const std::string_view cut : {" on address", " on unknown address", " on amdgpu device", " (pid="})
            if (const size_t c = what.find(cut); c != std::string_view::npos) what = what.substr(0, c);
        sanitizer_end();
        san_ = true;
        san_kind_ = std::string(trim(what));
        san_what_.clear();
        return true;
    }
    if (!san_) return false;
    if (t.starts_with("SUMMARY: ")) {
        sanitizer_end();
        san_ = false;
        return true;
    }
    // A stack's heading: its address left out ("Write of size 4 at 0x7b04 by thread T1:").
    auto heading = [&](std::string_view h) {
        if (h.ends_with(':')) h.remove_suffix(1);
        std::string out(h);
        if (const size_t a = out.find(" at 0x"); a != std::string::npos) {
            size_t e = a + 6;
            while (e < out.size() && (digit(out[e]) || (out[e] >= 'a' && out[e] <= 'f') || (out[e] >= 'A' && out[e] <= 'F'))) ++e;
            out.erase(a, e - a);
        }
        if (san_problem_.notes.size() < kMaxNotes) san_problem_.notes.push_back({{}, 0, 0, std::move(out)});
    };
    // What was read or written (the first such line), or a leak (each with a stack of its own).
    for (const std::string_view head : {"READ of size", "WRITE of size", "Read of size", "Write of size", "Atomic read of size", "Atomic write of size"})
        if (t.starts_with(head) && san_what_.empty()) {
            std::string_view w = t;
            for (const std::string_view cut : {" at 0x", " in workgroup id "})  // (a GPU's: which work-group is a note's)
                if (const size_t c = w.find(cut); c != std::string_view::npos) w = w.substr(0, c);
            san_what_ = std::string(w);
            heading(t);
            return true;
        }
    if (t.starts_with("Direct leak") || t.starts_with("Indirect leak")) {
        sanitizer_end();
        std::string_view w = t;
        if (w.ends_with(" allocated from:")) w.remove_suffix(16);
        san_what_ = std::string(w);
        return true;
    }
    if (!t.starts_with("#") || t.size() < 2 || !digit(t[1])) {
        // (Of the report's other lines, the heading over a stack after the
        // first: "allocated by thread T0 here:", "Previous write of size 4 at
        // 0x7b04 by thread T1:", "Thread T1 (tid=7, running) created by main thread at:".)
        if (t.ends_with(':') && !san_problem_.notes.empty()) heading(t);
        return true;
    }
    // The frame's place: its last word that is a path with a line ("(module+0x12)" is not).
    std::string_view path, place;
    u32 line = 0, col = 0;
    size_t end = t.size();
    while (end > 0) {
        size_t begin = t.rfind(' ', end - 1);
        begin = begin == std::string_view::npos ? 0 : begin + 1;
        const std::string_view word = t.substr(begin, end - begin);
        if (!word.starts_with('(') && split_location(word, &path, &line, &col) && line > 0) {
            place = word;
            break;
        }
        path = {};
        if (begin == 0) break;
        end = begin - 1;
    }
    // The note: the frame's number and function ("#1 main"), its address
    // and module left out where it has a place, kept where it has none.
    std::string_view number = t.substr(0, std::min(t.find(' '), t.size())), rest = trim_left(t.substr(number.size()));
    if (rest.starts_with("0x")) {
        const size_t in = rest.find(" in ");
        rest = in == std::string_view::npos ? trim_left(rest.substr(std::min(rest.find(' '), rest.size()))) : rest.substr(in + 4);  // ("#2 0x7f5f  (/usr/lib/libc.so.6+0x27780)": no name)
    }
    if (const size_t id = rest.find(" (BuildId: "); id != std::string_view::npos) rest = rest.substr(0, id);  // (Linux's)
    if (!place.empty() && !rest.empty() && place.data() >= rest.data()) {
        const size_t p = static_cast<size_t>(place.data() - rest.data());
        rest = trim(rest.substr(0, p));
        if (rest.ends_with(" at")) rest = trim(rest.substr(0, rest.size() - 3));  // (a GPU's, symbolised by comgr: "f(int*) at k.hip:9:14")
    }
    if (san_problem_.notes.size() < kMaxNotes)
        san_problem_.notes.push_back({path.empty() ? std::string() : resolve(path), path.empty() ? 0 : line, col, std::string(number) + (rest.empty() ? "" : " ") + std::string(rest)});
    if (!san_taken_ && !path.empty()) {
        static constexpr std::string_view kSystem[] = {"/usr/", "/lib", "/System/", "/Library/", "/opt/", "/Applications/", "<"};
        const bool own = path_inside(path, base_).size() < path.size();  // (a project may be in one: /usr/src/app in a container)
        if (own || std::ranges::none_of(kSystem, [&](std::string_view s) { return path.starts_with(s); })) {
            san_problem_.path = std::string(path);
            san_problem_.line = line;
            san_problem_.col = col;
            san_taken_ = true;
        }
    }
    return true;
}

// The end of a sanitizer's problem (its report's, or a leak's): added, if a
// frame of the program's own was found to put it at.
void BuildScan::sanitizer_end() {
    if (san_taken_)
        if (BuildProblem* p = add(san_problem_.path, san_problem_.line, san_problem_.col, 1, san_kind_ + (san_what_.empty() ? std::string() : ": " + san_what_)))
            p->notes = std::move(san_problem_.notes);
    san_taken_ = false;
    san_problem_.notes.clear();
}

// "path:line:col: error: message" and the like.
bool BuildScan::compiler_line(std::string_view text) {
    size_t from = 0;
    for (;;) {
        const size_t p = text.find(": ", from);
        if (p == std::string_view::npos) return false;
        from = p + 1;
        const std::string_view after = text.substr(p + 2);
        u8 sev = 0;
        size_t skip = 0;
        bool python = false;
        if (after.starts_with("error:")) sev = 1, skip = 6;
        else if (after.starts_with("warning:")) sev = 2, skip = 8;
        else if (after.starts_with("fatal error:")) sev = 1, skip = 12;
        else if (after.starts_with("*** ")) sev = 1, skip = 4;  // make's own
        else if (after.starts_with("runtime error:")) sev = 1, skip = 0;  // UndefinedBehaviorSanitizer's
        else if ((sev = python_name(after, false))) python = true;  // Python's warnings, pytest's failures: "x.py:3: DeprecationWarning: ..."
        else continue;
        std::string_view path;
        u32 line = 0, col = 0;
        if (!split_location(text.substr(0, p), &path, &line, &col)) {
            if (python) continue;
            return false;  // ("g++: error: ...", "ld: error: ...": nowhere to go)
        }
        if (python && !path.ends_with(".py")) continue;
        std::string_view message = python ? after : trim(after.substr(skip));
        if (skip == 4 && message.ends_with("Stop.")) message = trim(message.substr(0, message.size() - 5));
        if (python) {
            add(path, std::max(line, 1u), col, sev, message);
            return true;
        }
        wrapped_end();  // (one held: added before this one)
        held_ = wrap_ = true;  // (added once the lines after it are not more of its message, nor its notes)
        wrap_held_ = wrap_note_ = false;
        wrap_problem_.path = std::string(path);
        wrap_problem_.line = std::max(line, 1u);
        wrap_problem_.col = col;
        wrap_problem_.severity = sev;
        wrap_problem_.message = std::string(message.substr(0, kMaxMessage));
        wrap_problem_.notes.clear();
        wrap_problem_.fixes.clear();
        wrap_problem_.out_line = lines_;
        if (chain_at_ + 1 == lines_) wrap_problem_.notes = std::move(chain_);  // (an include chain just before it, its instantiation)
        chain_.clear();
        return true;
    }
}

// The lines around a compiler's problem that are not problems themselves:
// before it, the include chain ("In file included from c.h:2," and "
// from b.cpp:1:" from GCC, a line of "In file included from" each from
// Clang) and GCC's context ("b.cpp: In instantiation of 'void h(T)
// [with T = int]':", "b.cpp:6:6:   required from here"; "b.cpp: In
// function 'int main()':" says nothing more); after it, its notes
// ("b.cpp:2:6: note: declared here"); and under each, the source line and
// carets. What comes before a note (an include chain) goes with it. A
// line that is none of these ends the problem held (false: it is read as
// itself).
bool BuildScan::report_line(std::string_view text) {
    // A fix the compiler wrote out for the problem held, or for one of its
    // notes (-fdiagnostics-parseable-fixits): the problem's to make.
    if (text.starts_with("fix-it:\"")) {
        BuildFix f;
        if (!parse_fixit(text, &f)) return true;
        f.path = resolve(f.path);
        if (held_) {
            if (wrap_problem_.fixes.size() < kMaxNotes) wrap_problem_.fixes.push_back(std::move(f));
        } else if (!found_.empty() && found_.back().fixes.size() < kMaxNotes) {
            found_.back().fixes.push_back(std::move(f));
        }
        return true;
    }
    const bool live = chain_at_ && chain_at_ + 1 == lines_;  // (the line before was some of what comes before a problem)
    auto before = [&](std::string_view path, u32 line, u32 col, std::string_view message) {
        if (chain_.size() < kMaxNotes) chain_.push_back({path.empty() ? std::string() : resolve(path), line, col, std::string(trim(message).substr(0, kMaxMessage))});
        chain_at_ = lines_;
        return true;
    };
    std::string_view from;
    if (text.starts_with("In file included from ")) from = text.substr(22);
    else if (live && text.starts_with("                 from ")) from = text.substr(22);
    if (!from.empty()) {
        if (from.back() == ',' || from.back() == ':') from.remove_suffix(1);
        std::string_view path;
        u32 line = 0, col = 0;
        if (split_location(from, &path, &line, &col)) return before(path, line, col, "included here");
        chain_at_ = lines_;
        return true;
    }
    if (text.ends_with(':')) {
        const size_t c = text.find(": ");
        if (c != std::string_view::npos && c > 0 && (text.substr(c + 2).starts_with("In ") || text.substr(c + 2).starts_with("At "))) {
            const std::string_view what = text.substr(c + 2, text.size() - c - 3);
            if (what.starts_with("In instantiation of ") || what.starts_with("In substitution of ")) return before({}, 0, 0, what);
            chain_at_ = lines_;
            return true;
        }
    }
    if (!held_ && !live) return false;
    if (held_ && !text.empty() && text[0] == ' ') {
        // GCC 16's nested notes: "  • candidate 1: 'void f(int)'", its place
        // on a line of its own under it ("      o.cpp:2:6:"), what is
        // nested under it bulleted further in.
        const std::string_view in = trim(text);
        std::vector<BuildNote>& notes = wrap_problem_.notes;
        if (in.starts_with("\xE2\x80\xA2 ")) {
            if (notes.size() < kMaxNotes) notes.push_back({{}, 0, 0, short_type_names(trim(in.substr(4)).substr(0, kMaxMessage))});
            return true;
        }
        std::string_view path;
        u32 line = 0, col = 0;
        if (in.size() > 1 && in.back() == ':' && in.find(' ') == std::string_view::npos && split_location(in.substr(0, in.size() - 1), &path, &line, &col)) {
            if (!notes.empty() && notes.back().line == 0) notes.back().path = resolve(path), notes.back().line = line, notes.back().col = col;
            return true;
        }
    }
    if (!text.empty() && text[0] == ' ') {  // a source line, carets, a fix's line
        if (live) chain_at_ = lines_;
        return true;
    }
    std::string_view path;
    u32 line = 0, col = 0;
    if (const size_t r = text.find(":   "); r != std::string_view::npos && split_location(text.substr(0, r), &path, &line, &col))
        return before(path, line, col, text.substr(r + 4));  // ("required from here", "recursively required from ...")
    if (held_)
        if (const size_t n = text.find(": note: "); n != std::string_view::npos && split_location(text.substr(0, n), &path, &line, &col)) {
            std::vector<BuildNote>& notes = wrap_problem_.notes;
            if (live)
                for (BuildNote& b : chain_)
                    if (notes.size() < kMaxNotes) notes.push_back(std::move(b));
            chain_.clear();
            if (notes.size() < kMaxNotes) {
                notes.push_back({resolve(path), line, col, short_type_names(trim(text.substr(n + 8)).substr(0, kMaxMessage))});
                wrap_ = wrap_note_ = true;  // (Clang wraps a note's message as it does a problem's)
                wrap_held_ = false;
            }
            return true;
        }
    wrapped_end();
    return false;
}

// The line held under a compiler's problem or note: more of its message.
void BuildScan::wrapped_join() {
    if (!wrap_held_) return;
    wrap_held_ = false;
    std::string& m = wrap_note_ && !wrap_problem_.notes.empty() ? wrap_problem_.notes.back().message : wrap_problem_.message;
    if (m.size() < kMaxMessage) m += (m.empty() ? "" : " ") + wrap_line_.substr(0, kMaxMessage - m.size());
}

// No more of the message (the line was not more of it).
void BuildScan::wrapped_stop() {
    wrapped_join();
    wrap_ = false;
}

// The compiler's problem held: added, with its notes.
void BuildScan::wrapped_end() {
    wrapped_stop();
    if (!held_) return;
    held_ = false;
    if (BuildProblem* p = add(wrap_problem_.path, wrap_problem_.line, wrap_problem_.col, wrap_problem_.severity, wrap_problem_.message)) {
        p->notes = std::move(wrap_problem_.notes);
        p->fixes = std::move(wrap_problem_.fixes);
        p->out_line = wrap_problem_.out_line;
    }
    wrap_problem_.notes.clear();
    wrap_problem_.fixes.clear();
}

// make's and Ninja's "Entering directory 'x'" (and make's "Leaving").
void BuildScan::entered(std::string_view text) {
    size_t at = text.find(": Entering directory ");
    const bool enter = at != std::string_view::npos;
    if (!enter) at = text.find(": Leaving directory ");
    std::string_view dir = text.substr(at + (enter ? 21 : 20));
    if (!dir.empty() && (dir.front() == '\'' || dir.front() == '`' || dir.front() == '"')) dir.remove_prefix(1);
    if (!dir.empty() && (dir.back() == '\'' || dir.back() == '"')) dir.remove_suffix(1);
    resolved_.clear();
    ++dirs_gen_;
    if (!enter) {
        if (!dirs_.empty()) dirs_.pop_back();
        return;
    }
    std::string full = dir.starts_with('/') ? tidy_path(dir) : tidy_path((dirs_.empty() ? base_ : dirs_.back()) + "/" + std::string(dir));
    dirs_.push_back(full);
    full = prefix_ + full;
    std::erase(seen_, full);
    seen_.push_back(std::move(full));
}

std::string BuildScan::resolve(std::string_view path) {
    if (path.starts_with('/')) return prefix_ + tidy_path(path);
    std::string key(path);
    if (windows_) std::ranges::replace(key, '\\', '/');
    if (const auto it = resolved_.find(key); it != resolved_.end()) return it->second;
    std::string pick;
    if (exists_) {  // (the folders entered, the latest first, then the build's own, then those make was told to go into)
        for (size_t i = dirs_.size() + 1; i-- > 0 && pick.empty();) {
            std::string full = tidy_path((i ? dirs_[i - 1] : base_) + "/" + key);
            if (exists_(prefix_ + full)) pick = std::move(full);
        }
        for (size_t i = hints_.size(); i-- > 0 && pick.empty();) {
            std::string full = tidy_path(hints_[i] + "/" + key);
            if (exists_(prefix_ + full)) pick = std::move(full);
        }
        // (A package built from its own folder in a workspace: rustc's paths
        // are from the workspace's, a folder or more above.)
        std::string_view above = base_;
        for (int up = 0; up < 4 && pick.empty() && key.find('/') != std::string::npos; ++up) {
            const size_t slash = above.rfind('/');
            if (slash == std::string_view::npos || slash == 0) break;
            above = above.substr(0, slash);
            std::string full = tidy_path(std::string(above) + "/" + key);
            if (exists_(prefix_ + full)) pick = std::move(full);
        }
    }
    if (pick.empty() && by_name_ && key.find('/') == std::string::npos)  // (a bare name: the project's one file of that name)
        if (std::string named = by_name_(key); !named.empty()) pick = tidy_path(named);
    if (pick.empty()) pick = tidy_path((dirs_.empty() ? base_ : dirs_.back()) + "/" + key);
    pick = prefix_ + pick;
    if (resolved_.size() < 4096) resolved_.emplace(key, pick);
    return pick;
}

BuildProblem* BuildScan::add(std::string_view path, u32 line, u32 col, u8 severity, std::string_view message) {
    if (count_ >= kMaxProblems) return nullptr;
    BuildProblem p;
    p.path = resolve(path);
    if (!telling_ && severity == 1 && !tested_.empty() && tested_.contains(p.path + ":" + std::to_string(line))) return nullptr;  // (a test's failure, said already)
    p.line = line;
    p.col = col;
    p.severity = severity;
    p.message = short_type_names(message.substr(0, kMaxMessage));  // (std::string for std::__cxx11::basic_string<char, ...>)
    p.out_line = lines_;
    std::string key = p.path;
    key += '\0';
    key += std::to_string(line) + ":" + std::to_string(col) + ":" + static_cast<char>('0' + severity);
    key += p.message;
    if (!seen_problems_.insert(std::move(key)).second) return nullptr;
    ++count_;
    found_.push_back(std::move(p));
    return &found_.back();
}

// ---------------------------------------------------------------- a place in a line

namespace {

// The units a time is printed in, as powers of ten of a second.
constexpr std::pair<std::string_view, i32> kTimeUnits[] = {{"fs", -15}, {"ps", -12}, {"ns", -9}, {"us", -6}, {"ms", -3}, {"s", 0}};

bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

// Whether a full stop at s[i] ends a sentence: nothing of a word or a number after it.
bool full_stop(std::string_view s, size_t i) { return i < s.size() && s[i] == '.' && (i + 1 == s.size() || !ident(s[i + 1])); }

// A unit of time at s[i]: its power of ten and its length. Not one that
// runs on into a word ("seconds") or is a rate's ("4.2 ms/s").
bool time_unit(std::string_view s, size_t i, i32* exp, size_t* len) {
    for (const auto& [name, e] : kTimeUnits) {
        if (!s.substr(i).starts_with(name)) continue;
        const size_t j = i + name.size();
        if (j < s.size() && ((ident(s[j]) && !full_stop(s, j)) || s[j] == '/')) continue;
        *exp = e, *len = name.size();
        return true;
    }
    return false;
}

// A time as simulators print one, around byte `at` (TextPlace says the shapes).
bool time_in_text(std::string_view text, size_t at, TextPlace* out) {
    auto blank = [](char c) { return c == ' ' || c == '\t'; };
    for (size_t b = 0; b < text.size();) {
        if (!digit(text[b]) || (b > 0 && ident(text[b - 1]))) {
            ++b;
            continue;
        }
        // The number: digits, and maybe a point and more.
        size_t n = b;
        while (n < text.size() && digit(text[n])) ++n;
        const size_t point = n;
        if (n + 1 < text.size() && text[n] == '.' && digit(text[n + 1]))
            for (++n; n < text.size() && digit(text[n]);) ++n;
        const size_t from = b;
        b = n;
        if (n - from > 20) continue;
        TextPlace t;
        t.time = true;
        t.begin = from;
        t.frac = point < n ? static_cast<u32>(n - point - 1) : 0;
        if (point - from + t.frac > 19) continue;
        for (size_t i = from; i < n; ++i)
            if (digit(text[i])) t.digits = t.digits * 10 + static_cast<u64>(text[i] - '0');
        // "93.00 ns", "0.124us": its unit after it (a space between, or none).
        size_t u = n < text.size() && blank(text[n]) ? n + 1 : n;
        size_t len = 0;
        if (u < text.size() && time_unit(text, u, &t.exp, &len)) {
            t.unit = true;
            t.end = u + len;
        } else if (u < text.size() && text[u] == '(') {
            // Icarus's "131500 (1ps)": the unit, 1, 10 or 100 of it, in brackets.
            size_t m = u + 1;
            while (m < text.size() && digit(text[m])) ++m;
            const std::string_view many = text.substr(u + 1, m - u - 1);
            if ((many != "1" && many != "10" && many != "100") || !time_unit(text, m, &t.exp, &len) || m + len >= text.size() || text[m + len] != ')') continue;
            t.unit = true;
            t.mult = many == "1" ? 1 : many == "10" ? 10 : 100;
            t.end = m + len + 1;
        } else {
            // Bare: in the dump's unit, where the line says it is a time.
            if (n < text.size() && ((ident(text[n]) && !full_stop(text, n)) || text[n] == '/')) continue;
            t.end = n;
            size_t p = from;
            while (p > 0 && blank(text[p - 1])) --p;
            const auto time_word = [&] {  // "Time:", "time =" before it
                if (p == 0 || (text[p - 1] != ':' && text[p - 1] != '=')) return false;
                size_t q = p - 1;
                while (q > 0 && blank(text[q - 1])) --q;
                if (q < 4 || (q > 4 && letter(text[q - 5]))) return false;
                std::string word(text.substr(q - 4, 4));
                for (char& c : word) c = static_cast<char>(c | 0x20);
                return word == "time";
            };
            // "@ 50000", "[62500]", "Time: 128500", or first on its line.
            if (p > 0 && text[p - 1] == '@') t.begin = p - 1;
            else if (from > 0 && text[from - 1] == '[' && n < text.size() && text[n] == ']') t.begin = from - 1, t.end = n + 1;
            else if (!time_word() && p != 0) continue;
        }
        if (at < t.begin || at >= t.end) continue;
        *out = std::move(t);
        return true;
    }
    return false;
}

// What a word of a line ends at: spaces, quotes and brackets.
bool apart(char c) {
    return c == ' ' || c == '\t' || c == '"' || c == '\'' || c == '`' || c == '(' || c == ')' || c == '[' || c == ']' || c == '{' || c == '}' || c == '<' ||
           c == '>' || c == ',' || c == ';' || c == '|';
}

// A path and a line in a line of text (place_in_text's first shapes).
bool place_in_line(std::string_view text, size_t at, TextPlace* out) {
    // Python's: File "path", line N
    for (size_t f = text.find("File \""); f != std::string_view::npos; f = text.find("File \"", f + 1)) {
        const size_t q = text.find('"', f + 6);
        if (q == std::string_view::npos || !text.substr(q + 1).starts_with(", line ")) continue;
        size_t d = q + 8;
        while (d < text.size() && digit(text[d])) ++d;
        if (d == q + 8 || at < f || at >= d) continue;
        out->path = std::string(text.substr(f + 6, q - f - 6));
        out->line = number(text.substr(q + 8, d - q - 8));
        out->col = 0;
        out->begin = f, out->end = d;
        return !out->path.empty();
    }
    // A word of the line, up to spaces, quotes and brackets: "path:line[:col]" in it.
    if (at >= text.size() || apart(text[at])) return false;
    size_t b = at, e = at;
    while (b > 0 && !apart(text[b - 1])) --b;
    while (e < text.size() && !apart(text[e])) ++e;
    std::string_view word = text.substr(b, e - b);
    // (What ends it that is not part of it: "x.cpp:3:5:", "Makefile:5.")
    while (!word.empty() && (word.back() == ':' || word.back() == '.')) word.remove_suffix(1);
    std::string_view path;
    u32 line = 0, col = 0;
    if (!split_location(word, &path, &line, &col)) return false;
    if (path.find("://") != std::string_view::npos) return false;  // (a URL's port)
    out->path = std::string(path);
    out->line = std::max(line, 1u);
    out->col = col;
    out->begin = b, out->end = b + word.size();
    return true;
}

}  // namespace

std::vector<TextPlace> places_with_spaces(std::string_view text, size_t at) {
    constexpr size_t kMostWords = 8;
    std::vector<TextPlace> out;
    if (at >= text.size() || (apart(text[at]) && text[at] != ' ')) return out;
    // Each word from the one at `at` on, while only spaces are between them.
    for (size_t b = at, words = 0; b < text.size() && words <= kMostWords; ++words) {
        while (b < text.size() && text[b] == ' ') ++b;
        if (b >= text.size() || apart(text[b])) break;
        TextPlace p;
        if (place_in_line(text, b, &p) && p.begin <= b) {
            // (Back a word at a time, to where a path cannot go on.)
            for (size_t n = 0; n < kMostWords; ++n) {
                size_t from = p.begin;
                while (from > 0 && text[from - 1] == ' ') --from;
                if (from == p.begin || from == 0 || apart(text[from - 1])) break;
                while (from > 0 && !apart(text[from - 1])) --from;
                p.path.insert(0, text.substr(from, p.begin - from));
                p.begin = from;
                if (at >= p.begin && at < p.end) out.push_back(p);
            }
            break;
        }
        while (b < text.size() && !apart(text[b])) ++b;
    }
    return out;
}

bool output_names_file(std::string_view output, std::string_view name) {
    if (name.empty()) return false;
    const auto of_name = [](char c) { return letter(c) || digit(c) || c == '_' || c == '-' || c == '+' || static_cast<unsigned char>(c) >= 0x80; };
    for (size_t at = 0; (at = output.find(name, at)) != std::string_view::npos; ++at) {
        const size_t end = at + name.size();
        if (at > 0 && (of_name(output[at - 1]) || output[at - 1] == '.')) continue;
        if (end < output.size() && of_name(output[end])) continue;
        return true;
    }
    return false;
}

bool place_in_text(std::string_view text, size_t at, TextPlace* out, bool times) {
    *out = TextPlace{};
    if (place_in_line(text, at, out)) return true;
    *out = TextPlace{};
    return times && time_in_text(text, at, out);
}

}  // namespace blit

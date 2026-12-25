// Part of the build's output read for problems (buildscan.hpp): MATLAB's,
// as `matlab -batch` prints an error that ends the run and the warnings
// before it.
//
//   Error using solve (line 4)        (or "Error using horzcat": no line, a function of MATLAB's)
//   Dimensions of arrays being concatenated are not consistent.
//
//   Error in main (line 7)            (the stack, the innermost first: the first frame
//   x = solve(a, b);                   in a file of the project's own is the place)
//
//   Unrecognized function or variable 'q'.     (no "Error using": the message is the line
//                                                 before the stack)
//   Error in main (line 2)
//
//   Error: File: /work/bad.m Line: 3 Column: 9   (a file MATLAB could not read)
//   Invalid expression. ...
//
//   Warning: Integer operands are required ...   (a warning, placed by its stack:
//   > In solve (line 9)                           "> In" its innermost frame, "In" the rest)
//   In main (line 7)
//
// Octave's, in MATLAB's place (matlab.hpp's matlab_runner), are read too:
//
//   error: 'contains' undefined near line 2, column 5     (the message; one of more lines
//   error: called from                                     has them before "called from")
//       lack at line 2 column 5                           (the stack, the innermost first)
//       main at line 1 column 1
//   error: syntax error near line 5, column 0 in file /work/bad.m
//   warning: Slow.                                        (a warning, and its stack)
//   warning: called from
//       solve at line 2 column 3
//
// A frame names a function, not a file ("solve", "solve>helper",
// "pkg.solve", "Shape.area"): its file is looked for in the folders the
// run has (matlab.hpp's matlab_name_files), then as the project's one file
// of that name. An error none of whose frames is the project's is put at
// "matlab", listed with nowhere to go. Links MATLAB writes in a desktop
// (<a href="matlab:...">name</a>) are read as their text.
#include "buildscan.hpp"

#include "matlab.hpp"

namespace blit {

namespace {

constexpr size_t kMaxJoined = 600;  // bytes of a message put together from lines

bool digit(char c) { return c >= '0' && c <= '9'; }

// The text with MATLAB's links read as their text, and the backspaces it
// colours a warning with ("[\bWarning: ...]\b") left out.
std::string plain(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text.substr(i).starts_with("<a href=")) {
            const size_t gt = text.find('>', i);
            if (gt != std::string_view::npos) {
                i = gt;
                continue;
            }
        }
        if (text.substr(i).starts_with("</a>")) {
            i += 3;
            continue;
        }
        if (text[i] == '\b') {
            if (!out.empty() && (out.back() == '[' || out.back() == ']')) out.pop_back();
            continue;
        }
        out += text[i];
    }
    if (text.find('\b') != std::string_view::npos && out.ends_with(']')) out.pop_back();
    return out;
}

// "NAME (line N)": the name and the line; false if it is not that.
bool frame(std::string_view s, std::string_view* name, u32* line) {
    const size_t n = matlab_name_length(s);
    if (!n || !s.substr(n).starts_with(" (line ")) return false;
    std::string_view rest = s.substr(n + 7);
    u32 v = 0;
    size_t d = 0;
    while (d < rest.size() && digit(rest[d]) && d < 9) v = v * 10 + static_cast<u32>(rest[d++] - '0');
    if (!d || d >= rest.size() || rest[d] != ')') return false;
    *name = s.substr(0, n);
    *line = std::max(v, 1u);
    return true;
}

}  // namespace

void BuildScan::look_with(std::function<bool(const std::string&)> there) { look_ = std::move(there); }

std::string BuildScan::matlab_place(std::string_view name) {
    auto there = [&](const std::string& path) {
        if (exists_) return exists_(path);
        if (!look_) return false;
        if (const auto it = looked_.find(path); it != looked_.end()) return it->second;
        return looked_.size() < kMaxProblems && looked_.emplace(path, look_(path)).first->second;
    };
    for (const std::string& rel : matlab_name_files(name)) {
        for (size_t i = dirs_.size() + 1; i-- > 0;) {
            const std::string full = (i ? dirs_[i - 1] : base_) + "/" + rel;
            if (there(prefix_ + full)) return full;
        }
    }
    if (by_name_)
        for (const std::string& rel : matlab_name_files(name)) {
            const size_t slash = rel.rfind('/');
            if (std::string named = by_name_(slash == std::string::npos ? rel : rel.substr(slash + 1)); !named.empty()) return named;
        }
    return {};
}

// Octave's lines; true for those that are only of its report.
bool BuildScan::octave_line(std::string_view t) {
    // "    NAME at line N column C"
    auto stack = [&](std::string_view* name, u32* line, u32* col) {
        if (!t.starts_with("    ")) return false;
        const std::string_view s = t.substr(4);
        const size_t n = matlab_name_length(s);
        u32 v[2] = {};
        if (!n || !s.substr(n).starts_with(" at line ")) return false;
        std::string_view rest = s.substr(n + 9);
        size_t d = 0;
        for (; d < rest.size() && digit(rest[d]) && d < 9; ++d) v[0] = v[0] * 10 + static_cast<u32>(rest[d] - '0');
        if (!d) return false;
        rest.remove_prefix(d);
        if (rest.starts_with(" column "))
            for (d = 8; d < rest.size() && digit(rest[d]) && d < 17; ++d) v[1] = v[1] * 10 + static_cast<u32>(rest[d] - '0');
        *name = s.substr(0, n), *line = std::max(v[0], 1u), *col = v[1];
        return true;
    };
    if (oct_ == 2) {  // (in a stack: its first frame in a file of the project's is the place)
        std::string_view name;
        u32 line = 0, col = 0;
        if (stack(&name, &line, &col)) {
            if (!oct_message_.empty())
                if (const std::string p = matlab_place(name); !p.empty()) {
                    add(p, line, col, oct_level_, oct_message_);
                    oct_message_.clear();
                }
            return true;
        }
        octave_end();
    }
    const bool error = t.starts_with("error: "), warning = t.starts_with("warning: ");
    if (!error && !warning) {
        if (oct_ == 1 && ++oct_lines_ > 12) octave_end();  // (its message may be of more lines, and what a function is said after it)
        return false;
    }
    const std::string_view said = t.substr(error ? 7 : 9);
    if (said == "called from") {
        if (oct_ != 1) return false;
        oct_ = 2;
        return true;
    }
    octave_end();
    // (A file it could not read names itself.)
    if (const size_t near = said.find("error near line "), in = std::min(said.find(" in file "), said.find(" of file ")); near != std::string_view::npos && in != std::string_view::npos && in > near) {
        u32 v[2] = {};
        size_t at = near + 16;
        for (int k = 0; k < 2; ++k) {
            while (at < in && !digit(said[at])) ++at;
            for (int n = 0; at < in && digit(said[at]) && n < 9; ++at, ++n) v[k] = v[k] * 10 + static_cast<u32>(said[at] - '0');
        }
        add(said.substr(in + 9), std::max(v[0], 1u), v[1], 1, "syntax error");
        return true;
    }
    // (Only Octave's where a stack follows: "error: ..." is many a tool's own.)
    oct_ = 1;
    oct_lines_ = 0;
    oct_level_ = error ? 1 : 2;
    oct_message_.assign(said.substr(0, kMaxJoined));
    return false;
}

void BuildScan::octave_end() {
    // (A stack with no file of the project's: Octave's to say, nowhere.)
    if (oct_ == 2 && !oct_message_.empty() && oct_level_ == 1) add("octave", 1, 0, 1, oct_message_);
    oct_ = 0;
    oct_message_.clear();
}

bool BuildScan::matlab_line(std::string_view raw) {
    std::string text;
    std::string_view t = raw;
    if (octave_line(t)) return true;
    if (raw.find("<a href=") != std::string_view::npos || raw.find('\b') != std::string_view::npos) t = text = plain(raw);
    std::string_view name;
    u32 at = 0;

    // A warning's stack: "> In" its innermost frame, "In" those it was called from.
    if (mat_warned_) {
        const bool first = t.starts_with("> In ");
        if ((first || t.starts_with("In ")) && frame(t.substr(first ? 5 : 3), &name, &at)) {
            if (!mat_warning_.empty())
                if (const std::string p = matlab_place(name); !p.empty()) {
                    add(p, at, 0, 2, mat_warning_);
                    mat_warning_.clear();
                }
            return true;
        }
        mat_warned_ = false;
        mat_warning_.clear();
    }
    if (t.starts_with("Warning: ") && mat_ == 0) {
        mat_warning_.assign(t.substr(9, kMaxJoined));
        mat_warned_ = true;  // (its stack, if one comes next; the line is left for the other kinds)
        return false;
    }

    if (t.starts_with("Error using ")) {
        matlab_end();
        mat_ = 1;
        mat_using_.clear();
        mat_using_line_ = 0;
        const std::string_view rest = t.substr(12);
        if (frame(rest, &name, &at)) mat_using_ = std::string(name), mat_using_line_ = at;
        else if (const size_t n = matlab_name_length(rest); n == rest.size()) mat_using_ = std::string(rest);
        return true;
    }
    if (t == "Error: File:" || t.starts_with("Error: File: ")) {
        // "Error: File: PATH Line: N Column: C", the message on the lines
        // after; MATLAB wraps a long one ("Error: File:", the path, then
        // "Line: N Column: C", each on a line of its own).
        matlab_end();
        mat_ = 4;
        mat_message_.assign(t.substr(12));
        if (matlab_file()) mat_ = 3;
        return true;
    }
    if (mat_ == 4) {  // the rest of a wrapped "Error: File:"
        if (t.empty() || mat_message_.size() > kMaxJoined) {
            mat_ = 0;
            mat_message_.clear();
            return true;
        }
        mat_message_ += " " + std::string(t);
        if (matlab_file()) mat_ = 3;
        return true;
    }
    if (t.starts_with("Error in ") && frame(t.substr(9), &name, &at)) {
        if (mat_ != 1 && mat_ != 2) {  // (no "Error using": the line before the stack says what)
            matlab_end();
            mat_message_ = mat_prev_;
        }
        if (mat_ == 1) matlab_using();
        mat_ = 2;
        mat_source_ = true;  // (the line after a frame is its code)
        if (!mat_placed_)
            if (const std::string p = matlab_place(name); !p.empty()) {
                add(p, at, 0, 1, mat_message_.empty() ? std::string_view("error") : std::string_view(mat_message_));
                mat_placed_ = true;
            }
        return true;
    }

    if (mat_ == 1) {  // the message, up to the stack (a blank line or more before it)
        if (!t.empty() && mat_message_.size() < kMaxJoined) mat_message_ += (mat_message_.empty() ? "" : " ") + std::string(t);
        if (t.empty() && !mat_message_.empty()) {
            mat_ = 2, mat_source_ = false;
            matlab_using();
        }
        return true;
    }
    if (mat_ == 3) {  // a file's error: its message, the first line of it
        if (t.empty()) return true;
        add(mat_file_.path, mat_file_.line, mat_file_.col, 1, t);
        mat_ = 0;
        return true;
    }
    if (mat_ == 2) {  // the stack: each frame's code under it, blank lines between
        if (mat_source_ && !t.empty()) {
            mat_source_ = false;
            return true;
        }
        if (t.empty() || t.find_first_not_of(" ^~") == std::string_view::npos) return true;
        matlab_end();  // (something else: the stack is over)
    }
    if (!t.empty()) mat_prev_.assign(t.substr(0, kMaxJoined));
    return false;
}

// " PATH Line: N Column: C", gathered after "Error: File:": the place,
// into mat_file_, once its line is there.
bool BuildScan::matlab_file() {
    const std::string_view all = mat_message_;
    const size_t l = all.find(" Line: ");
    if (l == std::string_view::npos) return false;
    std::string_view path = all.substr(0, l);
    while (!path.empty() && path.front() == ' ') path.remove_prefix(1);
    mat_file_.path = std::string(path);
    const std::string_view rest = all.substr(l + 7);
    u32 v = 0;
    for (size_t d = 0; d < rest.size() && digit(rest[d]) && d < 9; ++d) v = v * 10 + static_cast<u32>(rest[d] - '0');
    mat_file_.line = std::max(v, 1u);
    mat_file_.col = 0;
    if (const size_t c = rest.find(" Column: "); c != std::string_view::npos) {
        v = 0;
        for (size_t k = c + 9; k < rest.size() && digit(rest[k]) && k < c + 18; ++k) v = v * 10 + static_cast<u32>(rest[k] - '0');
        mat_file_.col = v;
    }
    mat_message_.clear();
    return true;
}

// "Error using solve (line 4)": the innermost place, when solve is the project's.
void BuildScan::matlab_using() {
    if (mat_placed_ || !mat_using_line_) return;
    if (const std::string p = matlab_place(mat_using_); !p.empty()) {
        add(p, mat_using_line_, 0, 1, mat_message_.empty() ? std::string_view("error") : std::string_view(mat_message_));
        mat_placed_ = true;
    }
}

void BuildScan::matlab_end() {
    if ((mat_ == 1 || mat_ == 2) && !mat_placed_) {
        // No frame of the project's: "Error using solve (line 4)" places it
        // if solve is the project's, else it is MATLAB's to say, nowhere.
        std::string p = mat_using_.empty() ? std::string() : matlab_place(mat_using_);
        const std::string_view message = mat_message_.empty() ? std::string_view("error") : std::string_view(mat_message_);
        if (!p.empty()) add(p, std::max(mat_using_line_, 1u), 0, 1, message);
        else if (!mat_message_.empty()) add("matlab", 1, 0, 1, message);
    }
    mat_ = 0;
    mat_placed_ = mat_source_ = false;
    mat_message_.clear();
    mat_using_.clear();
    mat_using_line_ = 0;
}

}  // namespace blit

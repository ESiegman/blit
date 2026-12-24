// How far a build has got, read from its output (ninjaprogress.hpp).
//
// Ninja (src/status_printer.cc, v1.12) prints its status as NINJA_STATUS
// says, "[%f/%t] " unless it is set: the finished edges and the total, at
// the start of each line it prints (on a terminal, "\r" then the line then
// "\x1b[K", one line redrawn). CMake's Makefiles generator prints "[ 42%]"
// (its cmake_echo_color --progress-num lines), Bazel "[1,204 / 5,310] " (its
// UiStateTracker: actions done and known so far, thousands apart). Anything else in brackets
// at a line's start ("[INFO]", "[3/x]") is not progress.
#include "ninjaprogress.hpp"

namespace blit {

namespace {

// The escape sequences at a line's start (CSI ones: "\x1b[K", colours),
// skipped.
std::string_view skip_escapes(std::string_view s) {
    while (s.size() >= 2 && s[0] == '\x1b' && s[1] == '[') {
        size_t i = 2;
        while (i < s.size() && static_cast<unsigned char>(s[i]) >= 0x20 && static_cast<unsigned char>(s[i]) <= 0x3F) ++i;
        if (i >= s.size()) return {};  // (cut off: nothing to read yet)
        s.remove_prefix(i + 1);
    }
    return s;
}

// Digits at `i` (at most 9 of them, a comma between thousands passed over),
// as a number; false for none.
bool number(std::string_view s, size_t& i, u32* out) {
    const auto digit = [&](size_t k) { return k < s.size() && s[k] >= '0' && s[k] <= '9'; };
    size_t digits = 0;
    u64 n = 0;
    while (digits < 9 && (digit(i) || (digits && s.substr(i).starts_with(',') && digit(i + 1) && digit(i + 2) && digit(i + 3) && !digit(i + 4)))) {
        if (s[i] == ',') ++i;
        n = n * 10 + static_cast<u64>(s[i++] - '0'), ++digits;
    }
    if (!digits || digit(i)) return false;
    *out = static_cast<u32>(n);
    return true;
}

}  // namespace

bool build_steps_line(std::string_view line, BuildSteps* out) {
    line = skip_escapes(line);
    if (line.size() < 4 || line[0] != '[') return false;
    size_t i = 1;
    while (i < line.size() && line[i] == ' ') ++i;  // (CMake right-aligns its percent: "[  5%]")
    u32 a = 0;
    if (!number(line, i, &a) || i >= line.size()) return false;
    const bool apart = line.substr(i).starts_with(" / ");  // (Bazel's)
    if (line[i] == '/' || apart) {  // Ninja's [done/total]
        i += apart ? 3 : 1;
        u32 b = 0;
        if (!number(line, i, &b) || i >= line.size() || line[i] != ']' || b == 0 || a > b) return false;
        *out = BuildSteps{a, b, -1};
        return true;
    }
    if (line[i] == '%' && i + 1 < line.size() && line[i + 1] == ']' && a <= 100) {  // CMake's [ 42%]
        *out = BuildSteps{0, 0, static_cast<i32>(a)};
        return true;
    }
    return false;
}

bool build_steps_scan(std::string_view text, BuildSteps* out) {
    bool found = false;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find_first_of("\r\n", start);
        const std::string_view line = text.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
        if (BuildSteps s; build_steps_line(line, &s)) *out = s, found = true;
        if (end == std::string_view::npos) break;
        start = end + 1;
    }
    return found;
}

std::string_view build_steps_tail(std::string_view text) {
    const size_t nl = text.find_last_of("\r\n");
    std::string_view tail = nl == std::string_view::npos ? text : text.substr(nl + 1);
    if (tail.size() > 128) tail = {};  // (a long line's "[" is long past: nothing in it is a line's start)
    return tail;
}

std::string build_steps_words(const BuildSteps& s) {
    if (s.total > 0) return std::to_string(s.done) + "/" + std::to_string(s.total);
    if (s.percent >= 0) return std::to_string(s.percent) + "%";
    return {};
}

}  // namespace blit

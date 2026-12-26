// A file's lines, one at a time (linepace.hpp).
#include "linepace.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

#include "escapes.hpp"

namespace blit {

namespace {

constexpr size_t kTail = 4096;  // (a prompt with its colours, and more)

std::string_view no_spaces_after(std::string_view s) {
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) s.remove_suffix(1);
    return s;
}

// The prompt is what has come ends with, or a whole line of it (a machine's
// "ok", more after it). Spaces and line ends after it are not looked at,
// unless it ends with some itself. The echo of a line that has it in its
// middle is not it.
bool shows(std::string_view text, std::string_view prompt) {
    if (text.ends_with(prompt)) return true;
    if (no_spaces_after(prompt) != prompt) return false;
    if (no_spaces_after(text).ends_with(prompt)) return true;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) return false;
        if (no_spaces_after(text.substr(at, nl - at)) == prompt) return true;
        at = nl + 1;
    }
    return false;
}

}  // namespace

bool line_wait_parse(std::string_view typed, LineWait* out) {
    while (!typed.empty() && typed.front() == ' ') typed.remove_prefix(1);
    typed = no_spaces_after(typed);
    if (typed.empty()) return false;
    if (typed.size() > 2 && typed.front() == '"' && typed.back() == '"') return *out = {0, std::string(typed.substr(1, typed.size() - 2))}, true;
    const std::string s(typed);
    char* end = nullptr;
    const double n = s[0] >= '0' && s[0] <= '9' ? std::strtod(s.c_str(), &end) : 0;
    if (end && end != s.c_str()) {
        std::string_view unit(end);
        while (!unit.empty() && unit.front() == ' ') unit.remove_prefix(1);
        if (unit.empty() || unit == "ms" || unit == "s") {
            const double ms = unit == "s" ? n * 1000 : n;
            if (!(ms <= 60'000)) return false;
            return *out = {static_cast<int>(std::lround(ms)), {}}, true;
        }
    }
    return *out = {0, s}, true;
}

LinePace::LinePace(std::string text, std::string ret, LineWait wait, u32 baud, u32 bits)
    : text_(std::move(text)), ret_(std::move(ret)), wait_(std::move(wait)), byte_ns_(baud ? 1'000'000'000ull * bits / baud : 0) {}

std::string LinePace::next(u64 now_ns) {
    if (going_) return {};
    if (waiting_) {
        if (wait_.prompt.empty() ? now_ns < due_ : !shown_) return {};
        waiting_ = false;
    }
    if (at_ >= text_.size()) return {};
    const size_t end = std::min(text_.find_first_of("\r\n", at_), text_.size());
    std::string line = text_.substr(at_, end - at_) + ret_;
    at_ = std::min(end + (text_.compare(end, 2, "\r\n") == 0 ? 2 : 1), text_.size());
    going_ = true, shown_ = false;
    tail_.clear();
    sent_ = line.size();
    ++lines_;
    return line;
}

void LinePace::gone(u64 now_ns) {
    if (!going_) return;
    going_ = false;
    if (at_ >= text_.size()) return;  // (the last: nothing is waited for)
    waiting_ = true;
    due_ = now_ns + sent_ * byte_ns_ + static_cast<u64>(wait_.prompt.empty() ? wait_.ms : kPromptMs) * 1'000'000ull;
}

void LinePace::heard(std::string_view bytes) {
    if (wait_.prompt.empty() || !(going_ || waiting_) || shown_) return;
    tail_ += bytes;
    if (tail_.size() > kTail) tail_.erase(0, tail_.size() - kTail);
    shown_ = shows(without_escapes(tail_), wait_.prompt);
}

int LinePace::wait_ms(u64 now_ns) const {
    if (over()) return 0;
    if (!waiting_) return -1;
    if (shown_ || now_ns >= due_) return 0;
    return static_cast<int>((due_ - now_ns + 999'999) / 1'000'000ull);
}

}  // namespace blit

#pragma once
// A pattern Vim looks for (/, ?, *, :s, and Find with Vim's patterns):
// Vim::Pattern. Apart from vim.hpp so that app.hpp, which keeps one for a
// Replace in files, need not include that.
#include <memory>
#include <string>

namespace blit {

class VimRegex;  // (the compiled pattern: regex.hpp)

struct VimPattern {
    std::string text;  // what to look for, literally; with `re`, the pattern as typed
    bool ignore_case = false, word = false;
    std::shared_ptr<const VimRegex> re;
    std::string error;  // it is no pattern: Vim's message saying why
    bool keep_case = false;  // (replacing: what replaces a match takes its case, see match_case)
    bool empty() const { return text.empty() && !re; }
    bool bad() const { return !error.empty(); }
};

}  // namespace blit

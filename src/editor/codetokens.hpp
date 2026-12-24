#pragma once
// The words of a stretch of C or C++ code to walk through, with no compiler:
// where a bracket closes, a template's arguments, whether a declaration
// starts at a word and what it declares. What reads code for a question of
// its own (which threads use which fields: cacheshare.cpp; which loops go
// through a struct's arrays: layoutread.cpp) is made from it.
#include <algorithm>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "signatures.hpp"

namespace blit {

template <size_t N>
bool one_of(std::string_view w, const std::string_view (&list)[N]) {
    return std::ranges::find(list, w) != std::end(list);
}

bool code_name(std::string_view w);      // a name, not a number or a mark
bool plain_word(std::string_view w);     // of a type, and says nothing of which one it is: const, std, struct
bool not_type_word(std::string_view w);  // starts a statement that declares nothing: return, if

// The last word of a type's or a function's name: "Ring" of "net::Ring<int>".
std::string_view code_last_word(std::string_view name);

class CodeTokens {
public:
    static constexpr size_t kNone = ~size_t{0};

    explicit CodeTokens(std::string_view text) : t_(text) {}
    CodeTokens(std::string_view text, std::vector<SigToken> tokens) : t_(text), k_(std::move(tokens)) {}

    std::string_view w(size_t i) const { return i < k_.size() ? t_.substr(k_[i].a, k_[i].b - k_[i].a) : std::string_view(); }
    bool name(size_t i) const { return i < k_.size() && k_[i].kind == SigToken::kName; }
    bool steps(size_t i) const;                         // "++", "--", "+=" or "-=" is at i
    size_t closed(size_t i, size_t end) const;          // past the bracket that closes the one at i; at most `end`
    size_t opened(size_t i, size_t begin) const;        // the bracket that the one at i closes
    size_t angles(size_t i, size_t end) const;          // past a template's arguments that open at i (i itself: it opens none)
    // A declaration that starts at i: the name declared, and its type's
    // words; kNone where it is something else.
    size_t declared(size_t i, size_t end, std::vector<std::string>* types) const;

protected:
    std::string_view t_;
    std::vector<SigToken> k_;
};

}  // namespace blit

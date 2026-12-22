#pragma once
// Changes to a text as plain data: what an edit worked out by a pure
// function (tableedit.hpp, numbercol.hpp ...) asks for, in the order of the
// text and never overlapping. BufferAccess::front_changes makes them to the
// file in front as one undo step; apply_changes to a string.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct TextChange {
    u64 at = 0, to = 0;  // the bytes replaced, [at, to), in the text before any of the changes
    std::string with;
    bool operator==(const TextChange&) const = default;
};

inline std::string apply_changes(std::string_view text, const std::vector<TextChange>& changes) {
    std::string out;
    size_t from = 0;
    for (const TextChange& c : changes) {
        out += text.substr(from, static_cast<size_t>(c.at) - from);
        out += c.with;
        from = static_cast<size_t>(c.to);
    }
    return out += text.substr(from);
}

}  // namespace blit

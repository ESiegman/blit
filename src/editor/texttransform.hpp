#pragma once
// Text made into other text: a name written in snake, camel, Pascal, kebab
// or upper case, and what "Transform the text…" lists (lines sorted, their
// duplicates dropped, turned round and trimmed; text escaped, encoded and
// decoded). Pure: text in, text out (apptransform.cpp says which text).
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// ---- names

enum class NameCase : u8 { kSnake, kCamel, kPascal, kKebab, kUpper };

// The words of a name, in small letters: "HTTPServer2_ok" is http, server2, ok.
std::vector<std::string> name_words(std::string_view name);
// The case a name is in. One word alone is snake ("count"), Pascal ("Count") or upper ("COUNT").
NameCase name_case_of(std::string_view name);
// The name in that case; what is at its ends and no part of a word (the _ of
// "_count", "count_") stays. A word that starts with a digit keeps a _
// before it in camel and Pascal case, so that "vec_3" can come back.
std::string name_in_case(std::string_view name, NameCase to);
// The names in a text, as (from, to) bytes: the whole of it if it is one name
// (kebab case too), else each run of letters, digits and _ that does not
// start with a digit.
std::vector<std::pair<size_t, size_t>> names_in(std::string_view text);
// The name at a place in a line, or ending there (false: none). hyphens: a -
// between letters is part of a name (CSS's, not C's).
bool name_at(std::string_view line, size_t at, bool hyphens, size_t* from, size_t* to);
// The case several names cycled together are in: the first's that has more
// words than one, else the first's.
NameCase names_case_of(const std::vector<std::string>& names);
// Several names taken on to the next case, all to the same, a case that
// changes none of them passed over. `first`: the names as they were before
// the cycle began, which is what they are when it comes round to the case
// they were in; `began`: that case; *at: the case they are in now.
std::vector<std::string> names_next(const std::vector<std::string>& first, NameCase began, NameCase* at);

// ---- transforms

// What a transform is of: each name, each letter of a word, a text as it
// stands, or whole lines.
enum class TransformOn : u8 { kNames, kWord, kText, kLines };
struct TextTransform {
    std::string_view name;  // as the list has it
    TransformOn on;
};
std::span<const TextTransform> text_transforms();

// A text transformed (one on lines: the lines in it, the line break its first
// one has kept). False, with why, where it cannot be: what is to be decoded
// is not in that encoding, or is not text once it is.
bool transform_text(size_t which, std::string_view in, std::string* out, std::string* why);
// A transform on lines, of lines that are not beside each other (each
// caret's): what each place has after it, and whether it is still there.
struct TransformItems {
    std::vector<std::string> text;
    std::vector<bool> kept;
};
TransformItems transform_items(size_t which, const std::vector<std::string>& items);

// What a transform makes of a text, in a few words, for its row in the list:
// the start of what it is then, how many lines are left, "no change", or why
// it cannot be.
std::string transform_note(size_t which, std::string_view in);

}  // namespace blit

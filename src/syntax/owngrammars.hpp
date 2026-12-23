#pragma once
// The grammars blit has in it: of languages with no grammar of their own to
// fetch (or none that suits: SQL's), written for blit (src/syntax/NAME: grammar.js, and the parser made
// from it), with their queries. Always there; one of the same name put in
// the grammars' folder takes its place.
#include <string_view>

struct TSLanguage;

namespace blit {

struct OwnGrammar {
    std::string_view name;
    const TSLanguage* (*language)();
    std::string_view highlights, injections;  // the queries' text
};

// The one of that name (null: none).
const OwnGrammar* own_grammar(std::string_view name);

}  // namespace blit

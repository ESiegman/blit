#pragma once
// A condition of a function's contract, worked out for the constants a call
// gives it: `n > 0 && p != nullptr` for f(0, q) is false whatever q is. What
// can't be told (a variable, a call, a member) is unknown, and what is said
// of an unknown is unknown too, but where the rest settles it. C and C++'s
// operators on numbers, characters, booleans, null and string literals.
#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

// What a name stands for: the text given for it ("" or none: unknown).
using ContractNames = std::function<std::optional<std::string>(std::string_view)>;

// Whether the condition holds; nothing where it can't be told. `names`: the
// parameters, as what the call gives them; `constants`: names with a value
// wherever they are written, in those too.
std::optional<bool> contract_holds(std::string_view condition, const ContractNames& names, const ContractNames& constants = {});

// Whether a text is a condition: an expression to its end, with a comparison
// or a logical operator in it, and no name but those `known` has.
bool contract_condition(std::string_view text, const std::function<bool(std::string_view)>& known);

}  // namespace blit

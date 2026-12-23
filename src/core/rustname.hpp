#pragma once
// Rust's names in object files (the "v0" scheme, _R...), as its source
// writes them.
#include <string>
#include <string_view>

namespace blit {

// "_RNvCs1234_7mycrate3foo" as "mycrate::foo"; empty: it is not one, or not one whole.
std::string rust_demangled(std::string_view name);

}  // namespace blit

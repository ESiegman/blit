#pragma once
// A key of a document's front matter (--- to --- at its top) written: put
// there, changed or taken out, with every other line of it left as it is.
// Pure: text in, text out.
#include <string>
#include <string_view>

namespace blit {

// `lines`: the key with its value as YAML has it ("runbook: Deploy.md\n",
// or several lines, those under the key indented); "" takes it out. A front
// matter is made where there is none, and goes with the last key in it.
std::string front_put(std::string_view text, std::string_view key, std::string_view lines);

// A value that says itself in YAML whatever is in it: as it is, or in quotes.
std::string front_value(std::string_view value);

// The front matter's own lines (without its ---s); *body: where the text
// after it starts (0: there is none).
std::string_view front_lines(std::string_view text, size_t* body);

}  // namespace blit

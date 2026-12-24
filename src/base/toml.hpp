#pragma once
// TOML read (pixi.toml, a pyproject.toml's tables), given back as JSON, to
// be picked apart as json.hpp does: a table is an object, its keys in the
// order they are written, an array of tables an array. A date, a time, a
// number JSON cannot write (0xff, inf) come as strings, as they are written.
#include <string>
#include <string_view>

namespace blit {

// False: it is not TOML, and where (*line, from 1).
bool toml_to_json(std::string_view text, std::string* json, size_t* line = nullptr);

}  // namespace blit

#pragma once
// The plain part of YAML, as files that people write by hand use it (a
// regression's list, a FuseSoC core, a Kaitai Struct description), made
// JSON text for json.hpp to read: maps and lists by indentation or in
// brackets (over several lines too), scalars plain or quoted, and blocks of
// text (`|` and `>`). Not its anchors, tags, or several documents in a file.
#include <string>
#include <string_view>

namespace blit {

// False, and why ("line 3: ..."), where it is not that. A number written in
// hex, octal or with underscores stays a string, as written.
bool yaml_json(std::string_view yaml, std::string* json, std::string* why);

}  // namespace blit

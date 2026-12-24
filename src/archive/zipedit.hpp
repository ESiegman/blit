#pragma once
// Files inside a zip replaced, and all else in it kept byte for byte: the
// other files as they were packed, their order, times and attributes, and
// the zip's comment. For documents that are zips of parts (an App Designer
// app), where only what was changed is to change. Nothing here knows about
// windows: a zip is its bytes.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace blit {

// `files`: each one's path in the zip, and its new bytes. False, and why
// (and *out left empty): a path the zip does not have or has twice, a zip of
// a kind not written here (zip64, encrypted, in several volumes), damage.
bool zip_put(std::string_view zip, const std::vector<std::pair<std::string, std::string>>& files, std::string* out, std::string* why);

}  // namespace blit

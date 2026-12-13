#pragma once
// Small string and path helpers that many files need alike: trimming (with
// the characters to trim said, so that a CRLF file's \r is one choice made
// at the call, not a difference between copies), splitting, lower case, a
// path's last part and its folder, hex. (CSV: csv.hpp.)
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// What trims by default: spaces, tabs, and the ends of lines (\r of a CRLF file too).
inline constexpr std::string_view kSpace = " \t\r\n";
// What std::isspace takes for space (in the C locale): kSpace, and \v and \f.
inline constexpr std::string_view kIsSpace = " \t\n\v\f\r";

// s without the characters of `set` at its start and end.
std::string_view str_trim(std::string_view s, std::string_view set = kSpace);
std::string_view str_trim_left(std::string_view s, std::string_view set = kSpace);
std::string_view str_trim_right(std::string_view s, std::string_view set = kSpace);
// The parts of s between each sep (an empty one between two seps in a row,
// and one at either end when s starts or ends with sep; "" gives one empty part).
std::vector<std::string_view> str_split(std::string_view s, char sep);
// s with A-Z made a-z (ASCII only: other bytes are left as they are).
std::string str_lower(std::string_view s);
// A path's last part ("c" of "a/b/c"; all of it with no slash in it).
std::string_view path_base(std::string_view path);
// Its folder ("a/b" of "a/b/c"; "" with no slash in it, "/" for "/c").
std::string_view path_dir(std::string_view path);
// v as 0x and lower-case hex digits, at least `digits` of them.
std::string hex_u64(u64 v, int digits = 1);

}  // namespace blit

#pragma once
// Small string and path helpers that many files need alike: trimming (with
// the characters to trim said, so that a CRLF file's \r is one choice made
// at the call, not a difference between copies), splitting, lines, words,
// lower and upper case, a path's last part and its folder, hex. (CSV:
// csv.hpp; sizes and times in words: amount.hpp; UTF-8: utf8.hpp.)
#include <functional>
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
// Its lines, without their ends (\n or \r\n). What ends with a line's end has
// no empty line after it, and "" has no lines. (keep_cr: a \r stays on its
// line, for text whose lines are written back.)
std::vector<std::string_view> str_lines(std::string_view s, bool keep_cr = false);
// Its lines, each whole: with its end as it is, so that they make s again.
std::vector<std::string_view> str_whole_lines(std::string_view s);
// Whole lines cut out of what comes in pieces of any size (a pipe's).
class LineCut {
public:
    // `line` is given each line that has ended by now, without its end (\n or \r\n).
    template <class F>
    void feed(std::string_view bytes, F line) {
        size_t from = held_.size();  // (what was held has no \n)
        held_.append(bytes);
        size_t at = 0;
        for (size_t nl; (nl = held_.find('\n', from)) != std::string::npos; at = from = nl + 1) {
            std::string_view l = std::string_view(held_).substr(at, nl - at);
            if (l.ends_with('\r')) l.remove_suffix(1);
            line(l);
        }
        held_.erase(0, at);
    }
    // What has come since the last line's end.
    const std::string& rest() const { return held_; }

private:
    std::string held_;
};
// Its words: the parts between runs of the characters of `set` (none empty).
std::vector<std::string_view> str_words(std::string_view s, std::string_view set = kSpace);
// Whether the ' at `at` is a digit separator (1'000, 0xff'ff), not the start
// of a character: it is inside a number of C++'s, C23's or Rust's.
bool digit_separator(std::string_view s, size_t at);
// Any of the above as strings of their own, for what outlives s.
std::vector<std::string> str_owned(const std::vector<std::string_view>& parts);
// s with A-Z made a-z (ASCII only: other bytes are left as they are).
std::string str_lower(std::string_view s);
std::string str_upper(std::string_view s);
// A name's words as a sentence begins: "HOST_TO_DEVICE" and "Host-to-Device"
// are "Host to device".
std::string str_sentence(std::string_view name);
// Whether the whole of s is what `pattern` says, * for any characters and ?
// for one (any_case: a letter is the same in either case). For names; a
// path's patterns, where a * stops at a slash: Finder::glob.
bool wild_match(std::string_view pattern, std::string_view s, bool any_case = false);
// A path's last part ("c" of "a/b/c"; all of it with no slash in it).
std::string_view path_base(std::string_view path);
// Its folder ("a/b" of "a/b/c"; "" with no slash in it, "/" for "/c").
std::string_view path_dir(std::string_view path);
// A name in a folder: "a/b" and "c" are "a/b/c", "/" and "c" are "/c".
std::string path_join(std::string_view dir, std::string_view name);
// Whether a path is in a folder, however far down (the folder itself is
// not): /a/b is in /a and in /, not in /a/ba. A folder "" holds nothing.
bool path_within(std::string_view path, std::string_view dir);
// Its path from that folder: "b/c" for /a/b/c in /a. Empty: not in it.
std::string_view path_below(std::string_view path, std::string_view dir);
// One line of text broken into lines `fits` says yes to, put after what is
// in `out`: after a space; in a word too wide for a line of its own (a path,
// Japanese) after a slash, else between two characters. False when `out`
// would have come to more than `most` lines: it stops there.
bool str_wrap(std::string_view line, size_t most, const std::function<bool(std::string_view)>& fits, std::vector<std::string>* out);
// v as 0x and lower-case hex digits, at least `digits` of them.
std::string hex_u64(u64 v, int digits = 1);

}  // namespace blit

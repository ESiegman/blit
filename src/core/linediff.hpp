#pragma once
// Two texts compared by their lines (Myers' algorithm): the one diff of
// blit's own, for git's gutter, a failed test's values, the syntax diff, a
// file reread. Lines are compared by a number each (line_hashes, or a
// caller's own: of a line with its spaces squeezed, say).
#include <span>
#include <string_view>
#include <vector>

#include "buffer.hpp"
#include "common.hpp"
#include "githunk.hpp"

namespace blit {

// A number per line of a text, equal for equal lines. A last line without a
// newline counts; the nothing after a final newline does not.
std::vector<u64> line_hashes(std::string_view text);
std::vector<u64> line_hashes(std::span<const Piece> pieces);
// The runs of lines in `now` that differ from `base` (Myers' algorithm).
// Texts too far apart to be worth comparing come back as one modified run.
std::vector<GitHunk> diff_lines(std::span<const u64> base, std::span<const u64> now);
// Where a line of `base` is in `now` (`changes`: diff_lines' of the two; both
// from 0): -1 if it is not there as it was.
i64 line_now(std::span<const GitHunk> changes, u64 line);
// The same as a list of lines, in order: '=' one in both, '-' one of `base`
// alone, '+' one of `now` alone (a run's '-' before its '+').
struct LineMark {
    char mark = '=';
    size_t base = 0, now = 0;  // its place in each (for '-' only base, for '+' only now)
};
std::vector<LineMark> diff_marks(std::span<const u64> base, std::span<const u64> now);

}  // namespace blit

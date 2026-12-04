// HIPIFY's statistics: what `hipify-clang --print-stats` prints after it
// ports CUDA to HIP ("[HIPIFY] info: file 'x.cu' statistics:", its counts,
// then its references by type, by API and by name, converted and not), read
// for a tab of converted against unconverted references. (Its warnings for
// what it could not convert are clang's "file:line:col: warning:" lines,
// which the build's own patterns make problems of.)
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct HipifyStats {
    struct File {
        std::string name;  // ("" for HIPIFY's total of them all)
        u64 converted = 0, unconverted = 0, lines_changed = 0, lines_total = 0;
    };
    std::vector<File> files;
    // Each "refs by" section's rows, in the order first printed: by "type",
    // "API" or "names", a name and its counts converted and not.
    struct Row {
        std::string by, name;
        u64 converted = 0, unconverted = 0;
    };
    std::vector<Row> rows;
};

// What hipify-clang printed (other lines left alone); no files when none
// of it is HIPIFY's statistics. Several files' sections are added up (or a
// total's, where it prints one, taken alone).
HipifyStats read_hipify_stats(std::string_view text);

// The tab's text: a line for each file, then the references by API, by
// type and by name, converted and not, those not converted first.
std::string hipify_stats_text(const HipifyStats& s);

}  // namespace blit

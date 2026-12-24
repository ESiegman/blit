#pragma once
// How what a note's cell gave says so in the note's text, for what reads and
// draws it (markdown.hpp, docpdf.hpp, notelive.hpp; noteoutput.hpp writes
// it): the words after ```output, and a picture's text.
#include <string>
#include <string_view>

#include "common.hpp"
#include "strutil.hpp"

namespace blit {

// "output", then "error" (an error's text) or "md" (Markdown: a table, a
// formula); "run:9f3a01c2", the code it is of; "stale", only in a text to be
// drawn, never in a file: its code is another now.
struct CellOutput {
    bool error = false, markdown = false, stale = false;
    std::string run;
};
inline bool cell_output(std::string_view info, CellOutput* out) {  // false: not such a block
    *out = {};
    bool first = true;
    for (const std::string_view w : str_split(info, ' ')) {
        if (w.empty()) continue;
        if (first) {
            if (str_lower(w) != "output") return false;
            first = false;
        } else if (w == "error") {
            out->error = true;
        } else if (w == "md") {
            out->markdown = true;
        } else if (w == "stale") {
            out->stale = true;
        } else if (w.starts_with("run:")) {
            out->run = w.substr(4);
        }
    }
    return !first;
}

// The text a picture out of date is given, to be drawn.
inline constexpr std::string_view kStalePicture = "out of date";

}  // namespace blit

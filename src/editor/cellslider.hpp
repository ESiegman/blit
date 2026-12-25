#pragma once
// A number in a cell's code that a slider sets: a line that gives a name a
// number, and says in a comment which values it may have:
//
//     n = 5       # @slider 0..10
//     gain = 0.5  # @slider 0..1 step 0.05
//     k = 3;      % @slider 1..9
//     m = 20      # @param {type:"slider", min:0, max:100, step:5}
//
// (the last as Google Colab writes one). The number is the slider's place:
// moving it writes another there. Pure; appcellslider.hpp draws it and runs
// the cell again.
#include <optional>
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

struct CellSlider {
    std::string name;        // what is before the number ("n ="), which tells one from another
    size_t at = 0, end = 0;  // the number in the line, [at, end)
    size_t comment = 0;      // where the comment that has its range starts
    double value = 0, low = 0, high = 1, step = 1;
    int decimals = 0;        // how many it is written with
};
// The slider a line has (nothing: none).
std::optional<CellSlider> cell_slider(std::string_view line);

// A value on it: kept in its range, on a step from its start, as it is
// written in the code.
std::string slider_text(const CellSlider& s, double value);
// How far along its range its value is, 0 to 1; and the value there.
double slider_part(const CellSlider& s);
double slider_value(const CellSlider& s, double part);

// The comment that makes the number a line gives a name a slider, to go at
// the line's end ("  # @slider 0..10"), its range about the number:
// `comment` starts one in its language. "": the line gives no number, or
// has a comment already.
std::string slider_comment(std::string_view line, std::string_view comment);

}  // namespace blit

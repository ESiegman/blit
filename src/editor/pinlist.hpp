#pragma once
// The pins of a project as one list (pinuse.hpp), as a tab's text: a line a
// pin, by port, with the project's name for it, its signal, the mode and
// level it is in where a stopped board was read, and the line that sets
// it; a pin in another mode than the one it is set to is marked, with what
// it is set to be. Knows no window: data in, text out.
#include <string>
#include <vector>

#include "chipviews.hpp"
#include "pinuse.hpp"

namespace blit {

struct PinListHead {
    std::vector<std::string> from;   // what the names are of: "blinky.ioc"
    std::vector<std::string> notes;  // what is to be said under the heading
    bool live = false;               // the registers were read
    bool reading = false;            // the project is being read still
};
// What a line of the text is of ("" none).
struct PinListRow {
    std::string pin;
    bool fpga = false;
};
// A list as it is to be shown: sorted.
void pin_list_text(ChipText* out, std::vector<PinListRow>* rows, const PinList& pins, const PinListHead& head);

}  // namespace blit

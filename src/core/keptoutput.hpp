#pragma once
// What a kept terminal's program wrote (termkeep.hpp), as its keeper holds
// it for the blit that comes back: the latest of it as it came, with the
// terminal's size as it changed, and when; and of what came before that, no
// more than the screen it left, written again as the bytes that draw it. So
// that, fed to a new terminal, all of it gives the screen, the history and
// the modes the program's own terminal had. No process and no socket here.
#include <deque>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "term.hpp"

namespace blit {

// A piece of it: bytes, or (cols set) the terminal's new size.
struct KeptPiece {
    u64 at_ns = 0;  // when it came (now_ns()'s time)
    u32 cols = 0, rows = 0;
    std::string bytes;
};

class KeptOutput {
public:
    explicit KeptOutput(u32 cols, u32 rows, size_t most = 4u << 20);
    void wrote(std::string_view bytes, u64 at_ns);
    void resized(u32 cols, u32 rows, u64 at_ns);

    // All there is, to be fed to a new terminal in this order; the first is
    // a size.
    std::vector<KeptPiece> all() const;
    size_t bytes() const { return bytes_; }

private:
    void trim();
    Term before_;  // (the terminal as it was where pieces_ starts, with no history)
    bool any_before_ = false;
    std::deque<KeptPiece> pieces_;
    size_t bytes_ = 0, most_;
};

// The bytes that make a new terminal of the same size show this one's
// screen: its text and colours, the cursor, the pen, the title, the folder
// and the modes the program set (not the history, the pictures, nor, while
// a full-screen program is in front, the screen under it).
std::string term_screen_bytes(const Term& t);

}  // namespace blit

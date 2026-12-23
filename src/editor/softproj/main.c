// Yours: blit wrote this once, and does not write it again. board.h has what
// the board can do, and platform.h every address of the design.
#include "board.h"

int main(void) {
    print("${NAME}: %s at %u MHz\n", CPU_NAME, (unsigned)(CPU_HZ / 1000000u));
    for (uint32_t n = 0;; ++n) {
        outputs(n);
        if (n < 3) print("tick %u, inputs 0x%x\n", (unsigned)n, (unsigned)inputs());
        delay_ms(250);
    }
}

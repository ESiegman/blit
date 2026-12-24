/* The board's program: its usual start, then blit's calls served. */
#include "board.h"
#include "blit_board.h"

int main(void) {
    board_start();
    blit_board_serial(uart_get, uart_put);
    for (;;) blit_board_serve();
}

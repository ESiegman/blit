// Receives the sensor board's serial line: 8 data bits, no parity.
module uart_rx #(
    parameter int CLOCKS_PER_BIT = 868  // 100 MHz / 115200
) (
    input  logic       clk,
    input  logic       rst,
    input  logic       rx,
    output logic [7:0] data,
    output logic       valid
);
    typedef enum logic [1:0] {IDLE, START, BITS, STOP} state_t;

    state_t      state;
    logic [15:0] ticks;
    logic [2:0]  index;

    wire bit_done = ticks == CLOCKS_PER_BIT - 1;

    always_ff @(posedge clk) begin
        valid <= 1'b0;
        if (rst) begin
            state <= IDLE;
            ticks <= '0;
        end else begin
            ticks <= bit_done ? '0 : ticks + 1'b1;
            case (state)
                IDLE:
                    if (!rx) begin
                        state <= START;
                        ticks <= '0;
                    end
                START:
                    if (ticks == CLOCKS_PER_BIT / 2) begin
                        if (rx) state <= IDLE;  // a glitch, not a start bit
                        else state <= BITS;
                        ticks <= '0;
                        index <= '0;
                    end
                BITS:
                    if (bit_done) begin
                        data <= {rx, data[7:1]};
                        index <= index + 1'b1;
                        if (index == 3'd7) state <= STOP;
                    end
                STOP:
                    if (bit_done) begin
                        valid <= rx;
                        state <= IDLE;
                    end
            endcase
        end
    end
endmodule

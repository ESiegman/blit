`timescale 1ns/1ps
`define NEXT(x, by=1) ((x) + by)
module counter #(parameter int W = 8) (
    input  logic clk, rst_n, en,
    output logic [W-1:0] q,
    output logic odd
);
    typedef enum logic [1:0] {IDLE, RUN, LAST} state_t;
    state_t state;
    logic [W-1:0] r;
    logic [7:0] mem [0:3];

    function automatic logic [W-1:0] next(input logic [W-1:0] a);
        logic [W-1:0] t;
        t = `NEXT(a);
        return t;
    endfunction

    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            r <= '0;
            state <= IDLE;
        end else if (en) begin
            r <= next(r);
            case (state)
                IDLE: state <= RUN;
                RUN: if (r == 8'd2) state <= LAST;
                default: state <= IDLE;
            endcase
            mem[r[1:0]] <= r;
        end
    end

    always_comb begin
        odd = 1'b0;
        for (int i = 0; i < W; i++)
            if (i == 0) odd = r[i];
    end
    assign q = r;
endmodule

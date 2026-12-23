// The simulation whose dump is replayed: the FIFO inside another module,
// given its width by it, its inputs changed at the clock's edge
// (nonblocking), a reset in the middle, and with +early the same set just before the edge, at its time.
`timescale 1ns / 1ps
module fifo_use;
    import ops_pkg::*;
    localparam int WIDE = 8 * 2;
    logic clk = 0, rst_n = 0, push = 0, pop = 0;
    op_t op = PASS;
    meta_t meta = '0;
    logic [WIDE-1:0] din = '0, dout;
    meta_t meta_out;
    logic full, empty;
    logic [3:0] count;
    bit early = 0;
    int seed = 7;

    wrap #(.W(WIDE)) u_wrap (.*);

    function int roll(input int below);
        seed = (seed * 1103515245 + 12345) & 32'h7fffffff;
        return (seed >> 8) % below;
    endfunction

    op_t o;
    meta_t m;
    logic [WIDE-1:0] d;
    logic a, b;
    task next(input int i);
        o = op_t'(roll(3));
        m = meta_t'(roll(16));
        d = WIDE'(roll(65536));
        a = roll(3) != 0;
        b = roll(2) != 0;
        if (early) begin
            op = o; meta = m; din = d; push = a; pop = b;
        end else begin
            op <= o; meta <= m; din <= d; push <= a; pop <= b;
            rst_n <= i < 3 || (i > 90 && i < 94) ? 1'b0 : 1'b1;
        end
    endtask

    initial begin
        if ($test$plusargs("early")) early = 1;
        $dumpfile("fifo.vcd");
        $dumpvars(0, fifo_use);
        for (int i = 0; i < 200; i++) begin
            if (early) begin
                #5;
                next(i);
                rst_n = i >= 3;
                clk <= 1;
            end else begin
                #5 clk = 1;
                next(i);
            end
            #5 clk = 0;
        end
        $finish;
    end
endmodule

module wrap
    import ops_pkg::*;
#(
    parameter int W = 8
) (
    input logic clk, rst_n, push, pop,
    input op_t op,
    input meta_t meta,
    input logic [W-1:0] din,
    output logic [W-1:0] dout,
    output meta_t meta_out,
    output logic full, empty,
    output logic [3:0] count
);
    localparam int DEEP = W / 2;
    fifo #(.W(W), .D(DEEP)) u_fifo (.*);
endmodule

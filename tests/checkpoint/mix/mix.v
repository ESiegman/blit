// Verilog of many ways of writing: an old port list, macros that declare
// registers, memories with their ranges either way, two clocks, a register
// that is never reset, two of a module in a wrapper with a delay in it.
`include "mix_defs.vh"
module mix (clk, clk2, rst_n, go, addr, wdata, rdata, wide, neg);
    parameter AW = 3;
    parameter [7:0] SEED = 8'hc3;
    input clk, clk2, rst_n, go;
    input [AW-1:0] addr;
    input [2*AW+1:0] wdata;
    output [2*AW+1:0] rdata;
    output [99:0] wide;
    output signed [4:0] neg;
    reg [2*AW+1:0] rdata;
    reg [99:0] wide;
    reg signed [4:0] neg;

    reg [2*AW+1:0] up [0:(1<<AW)-1];
    reg [2*AW+1:0] down [(1<<AW)-1:0];
    reg [2*AW+1:0] part [2:5];
    reg [2:0] never;
    `DECLARE_COUNT(go)
    `FLOP(go_count, go_count + {6'd0, go}, 7'd9)

    integer i;
    initial begin
        for (i = 0; i < 8; i = i + 1) begin
            up[i] = i * 3;
            down[i] = i * 5;
        end
        part[2] = 1; part[3] = 2; part[4] = 3; part[5] = 4;
        never = 3'd1;
    end
    always @(posedge clk) begin
        if (go) up[addr] <= wdata;
        down[addr] <= up[~addr] + 1;
        part[2 + addr[1:0]] <= part[5 - addr[1:0]] ^ wdata;
        never <= {never[1:0], ^never};
    end
    always @(posedge clk or negedge rst_n)
        if (!rst_n) begin
            wide <= {12'habc, 80'd0, SEED};
            neg <= -5'sd3;
        end else begin
            wide <= {wide[98:0], wide[99] ^ wide[36] ^ go};
            neg <= neg + (go ? 5'sd1 : -5'sd1);
        end
    // (the other clock's)
    reg [3:0] across;
    always @(posedge clk2 or negedge rst_n)
        if (!rst_n) across <= 0;
        else across <= across + go_count[1:0];
    always @* rdata = up[addr] ^ down[addr] ^ part[2 + addr[1:0]] ^ {across, never};
    // CHANGE
endmodule

// A multiply and accumulate step, and a clear.
module mac #(
    parameter W = 8
) (
    input  wire             clk,
    input  wire             rst,
    input  wire             clear,
    input  wire [W-1:0]     a,
    input  wire [W-1:0]     b,
    output reg  [2*W+3:0]   acc
);
    reg [W-1:0] a_q, b_q;
    reg [2*W-1:0] product;

    always @(posedge clk) begin
        if (rst) begin
            a_q <= 0;
            b_q <= 0;
            product <= 0;
            acc <= 0;
        end else begin
            a_q <= a;
            b_q <= b;
            product <= a_q * b_q;
            acc <= clear ? 0 : acc + product;
        end
    end
endmodule

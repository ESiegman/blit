// No clock, Verilog-2001: names a testbench must be careful with.
`timescale 1ns / 1ns
module mixer #(parameter N = 4) (in, value, steps, out, any);
    input  [N-1:0] in;
    input  signed [N-1:0] value;
    input  steps;
    output [N:0] out;
    output any;
    assign #1 out = steps ? in + value : in - value;
    assign any = |in;
endmodule

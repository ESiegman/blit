module mac #(parameter W=8)(input clk, input [W-1:0] a, b, output reg [2*W-1:0] acc);
  always @(posedge clk) acc <= acc + a * b;
endmodule
module fir(input clk, input [7:0] x, output [15:0] y);
  wire [15:0] p, q;
  mac u_mac0(.clk(clk), .a(x), .b(8'd57), .acc(p));
  mac u_mac1(.clk(clk), .a(x), .b(x), .acc(q));
  assign y = p ^ q;
endmodule
module buffer(input clk, input we, input [8:0] wa, ra, input [7:0] d, output reg [7:0] q);
  reg [7:0] mem [0:511];
  always @(posedge clk) begin if (we) mem[wa] <= d; q <= mem[ra]; end
endmodule
module top(input clk, input we, input [7:0] x, output [7:0] led);
  reg [8:0] n = 0;
  wire [15:0] y;
  always @(posedge clk) n <= n + 1;
  fir u_fir(.clk(clk), .x(x), .y(y));
  buffer u_buf(.clk(clk), .we(we), .wa(n), .ra(y[8:0]), .d(x), .q(led));
endmodule

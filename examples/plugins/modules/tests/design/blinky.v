/* The ports as Verilog-1995 has them:
   names here, what each is in the body. */
module blinky(clk, led);
  input clk;
  output [3:0] led;
  reg [25:0] n;
  assign led = n[25:22];
  always @(posedge clk) n <= n + 1;
endmodule

module top (input clk, output [3:0] led);
  blinky b0 (.clk(clk), .led(led));
endmodule

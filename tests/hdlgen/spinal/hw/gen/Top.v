// Generator : SpinalHDL v1.15.1    git head : 29acb00d94a438b959655fc7db981ac734c2d27c
// Component : Top

`timescale 1ns/1ps

module Top (
  output wire [3:0]    io_led,
  input  wire          clk,
  input  wire          reset
);

  wire       [3:0]    uCounter_io_count;
  wire       [3:0]    total;

  Counter uCounter (
    .io_en    (1'b1                  ), //i
    .io_count (uCounter_io_count[3:0]), //o
    .clk      (clk                   ), //i
    .reset    (reset                 )  //i
  );
  assign total = uCounter_io_count; // @ Misc.scala l572
  assign io_led = total; // @ Counter.scala l27

endmodule

module Counter (
  input  wire          io_en,
  output wire [3:0]    io_count,
  input  wire          clk,
  input  wire          reset
);

  reg        [3:0]    value;

  assign io_count = value; // @ Counter.scala l16
  always @(posedge clk or posedge reset) begin
    if(reset) begin
      value <= 4'b0000; // @ Data.scala l435
    end else begin
      if(io_en) begin
        value <= (value + 4'b0001); // @ Counter.scala l14
      end
    end
  end


endmodule

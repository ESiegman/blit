// A FIFO. (module nothing (input a); in a comment is no module.)
module fifo #(
    parameter int unsigned WIDTH = 8,
    parameter DEPTH = 16,
    localparam AW = $clog2(DEPTH)
) (
    input  logic             clk,
    input  logic             rst_n,
    input  logic [WIDTH-1:0] din,
    input  logic             push, pop,
    output logic [WIDTH-1:0] dout,
    output logic             full,
    output logic             empty
);
  logic [WIDTH-1:0] mem [DEPTH];
  logic [AW:0] rd, wr;
  assign full  = wr - rd == DEPTH[AW:0];
  assign empty = wr == rd;
  assign dout  = mem[rd[AW-1:0]];
  always_ff @(posedge clk or negedge rst_n)
    if (!rst_n) begin
      rd <= '0;
      wr <= '0;
    end else begin
      if (push && !full) begin
        mem[wr[AW-1:0]] <= din;
        wr <= wr + 1'b1;
      end
      if (pop && !empty) rd <= rd + 1'b1;
    end
endmodule

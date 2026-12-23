// A FIFO that does something to each word on its way in, with an
// asynchronous reset, a memory no reset clears, and ports of a package's
// types (tests/tb_runs.py).
module fifo
    import ops_pkg::*;
#(
    parameter  int W  = 8,
    parameter  int D  = 4,
    localparam int AW = $clog2(D)
) (
    input  wire          clk,
    input  wire          rst_n,
    input  op_t          op,
    input  meta_t        meta,
    input  logic [W-1:0] din,
    input  logic         push,
    input  logic         pop,
    output logic [W-1:0] dout,
    output meta_t        meta_out,
    output logic         full,
    output logic         empty,
    output logic [AW:0]  count
);
    logic [W-1:0] mem [D];
    meta_t        tags [D];
    logic [AW-1:0] head, tail;
    logic [W-1:0]  word;

    always_comb
        case (op)
            INVERT:  word = ~din;
            SWAP:    word = {din[W/2-1:0], din[W-1:W/2]};
            default: word = din;
        endcase

    assign full     = count == (AW + 1)'(D);
    assign empty    = count == 0;
    assign dout     = mem[tail];
    assign meta_out = tags[tail];

    always_ff @(posedge clk)
        if (push && !full) begin
            mem[head]  <= word;
            tags[head] <= meta;
        end

    always_ff @(posedge clk or negedge rst_n)
        if (!rst_n) begin
            head  <= '0;
            tail  <= '0;
            count <= '0;
        end else begin
            if (push && !full) head <= head + 1'b1;
            if (pop && !empty) tail <= tail + 1'b1;
            count <= count + (AW + 1)'(push && !full) - (AW + 1)'(pop && !empty);
        end
endmodule

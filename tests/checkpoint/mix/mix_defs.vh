`define FLOP(q, d, r) \
    always @(posedge clk or negedge rst_n) \
        if (!rst_n) q <= r; \
        else q <= d;
`define DECLARE_COUNT(n) reg [6:0] n``_count;

// Two modules, for a small placed design.
module blinky (
    input wire clk,
    output wire led,
    output wire tick
);
    wire [11:0] n;
    counter u_count (.clk(clk), .n(n));
    edges u_edge (.clk(clk), .level(n[11]), .rose(tick));
    assign led = n[11];
endmodule

module counter (
    input wire clk,
    output reg [11:0] n
);
    initial n = 0;
    always @(posedge clk) n <= n + 12'd3;
endmodule

module edges (
    input wire clk,
    input wire level,
    output reg rose
);
    reg last;
    always @(posedge clk) begin
        last <= level;
        rose <= level && !last;
    end
endmodule

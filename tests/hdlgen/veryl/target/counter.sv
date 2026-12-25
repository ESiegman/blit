/// Counts up while enabled.
module counter_Counter #(
    parameter int unsigned WIDTH = 8
) (
    input  var logic             clk  ,
    input  var logic             rst  ,
    input  var logic             en   ,
    output var logic [WIDTH-1:0] count
);
    logic [WIDTH-1:0] value;

    always_ff @ (posedge clk, negedge rst) begin
        if (!rst) begin
            value <= 0;
        end else if (en) begin
            value <= value + (1);
        end
    end

    always_comb count = value;
endmodule
//# sourceMappingURL=counter.sv.map

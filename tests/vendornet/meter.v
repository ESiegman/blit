// Sums samples, and says when the sum is past a limit: a small design whose
// longest path goes through two modules.
module meter (
    input wire clk,
    input wire rst,
    input wire [7:0] sample,
    output wire over,
    output wire [7:0] shown
);
    wire [11:0] total;
    accum u_acc (.clk(clk), .rst(rst), .add(sample), .total(total));
    limit u_limit (.clk(clk), .value(total), .over(over));
    assign shown = total[11:4];
endmodule

module accum (
    input wire clk,
    input wire rst,
    input wire [7:0] add,
    output reg [11:0] total
);
    always @(posedge clk)
        if (rst) total <= 12'd0;
        else total <= total + {4'd0, add};
endmodule

module limit (
    input wire clk,
    input wire [11:0] value,
    output reg over
);
    always @(posedge clk) over <= value[11:8] > 4'd9 && value[7:0] != 8'd0;
endmodule

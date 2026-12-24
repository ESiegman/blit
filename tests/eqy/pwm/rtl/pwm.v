module pwm (
    input wire clk,
    input wire rst,
    input wire [3:0] duty,
    output reg out
);
    reg [3:0] count;
    wire [3:0] next = rst ? 4'd0 : count + 4'd1;
    wire on = count <= duty;
    always @(posedge clk) begin
        count <= next;
        out <= on & ~rst;
    end
endmodule

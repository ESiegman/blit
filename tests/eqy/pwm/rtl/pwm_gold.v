module pwm (
    input wire clk,
    input wire rst,
    input wire [3:0] duty,
    output reg out
);
    reg [3:0] count;
    always @(posedge clk) begin
        if (rst) count <= 0;
        else count <= count + 1;
    end
    always @(posedge clk) begin
        if (rst) out <= 0;
        else out <= count < duty;
    end
endmodule

`timescale 1ns / 1ps
module tb_uart_rx;
    localparam int CPB = 8;
    logic clk = 0, rst = 1, rx = 1;
    logic [7:0] data;
    logic valid;

    uart_rx #(.CLOCKS_PER_BIT(CPB)) dut (.clk, .rst, .rx, .data, .valid);

    always #5 clk = ~clk;

    task send(input logic [7:0] b);
        rx = 0;
        repeat (CPB) @(posedge clk);
        for (int i = 0; i < 8; i++) begin
            rx = b[i];
            repeat (CPB) @(posedge clk);
        end
        rx = 1;
        repeat (CPB * 2) @(posedge clk);
    endtask

    initial begin
        $dumpfile("uart.vcd");
        $dumpvars(0, tb_uart_rx);
        repeat (4) @(posedge clk);
        rst = 0;
        repeat (4) @(posedge clk);
        send("t");
        send("e");
        send("m");
        send("p");
        $finish;
    end
endmodule

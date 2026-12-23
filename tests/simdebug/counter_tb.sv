`timescale 1ns/1ps
module counter_tb;
    logic clk = 0, rst_n = 0, en = 0;
    wire [7:0] q;
    wire odd;
    counter #(.W(8)) dut (.clk(clk), .rst_n(rst_n), .en(en), .q(q), .odd(odd));

    genvar g;
    generate
        for (g = 0; g < 2; g++) begin : lane
            logic [7:0] lq;
            logic lodd;
            counter #(.W(8)) u (.clk, .rst_n, .en, .q(lq), .odd(lodd));
        end
    endgenerate

    always #5 clk = ~clk;

    task pulse(input int n);
        repeat (n) @(posedge clk);
        en <= 1;
    endtask

    initial begin
        #12 rst_n = 1;
        pulse(2);
        repeat (6) begin
            @(negedge clk);
            $display("%0t q=%0d", $time, q);
        end
        $finish;
    end
endmodule

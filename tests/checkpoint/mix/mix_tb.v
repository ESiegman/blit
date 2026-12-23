`timescale 1ns/100ps
module pair (input wire clk, clk2, rst_n, go, input wire [2:0] addr, input wire [7:0] wdata, output wire [7:0] a, output wire [7:0] b, output wire signed [7:0] neg);
    wire [99:0] wide;
    wire late;
    assign #1 late = go;
    mix first (clk, clk2, rst_n, go, addr, wdata, a, wide, neg);
    generate
        if (1) mix #(.AW(3), .SEED(8'h11)) second (.clk(clk), .clk2(clk2), .rst_n(rst_n), .go(late),
            .addr(addr ^ 3'd5), .wdata(wdata), .rdata(b), .wide(), .neg());
    endgenerate
endmodule

module mix_tb;
    reg clk, clk2, rst_n, go;
    reg [2:0] addr;
    reg [7:0] wdata;
    wire [7:0] a, b;
    wire signed [7:0] neg;
    integer n, seed, sum;
    pair both (clk, clk2, rst_n, go, addr, wdata, a, b, neg);

    initial begin clk = 0; forever #5 clk = ~clk; end
    initial begin clk2 = 1; #2 forever #7 clk2 = ~clk2; end
    initial begin
        $dumpvars(0, mix_tb);
        seed = 5;
        sum = 0;
        {rst_n, go, addr, wdata} = 0;
        #23 rst_n = 1;
        for (n = 0; n < 400; n = n + 1) begin
            @(negedge clk);
            sum = sum * 3 + a + b + neg;
            go = $random(seed);
            addr = $random(seed);
            wdata = a ^ $random(seed);
            if (n % 50 == 0) $display("%0t %h %h %0d %h", $time, a, b, neg, sum);
        end
        $display("sum %h", sum);
        $finish;
    end
endmodule

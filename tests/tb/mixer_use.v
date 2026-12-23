`timescale 1ns / 1ns
module mixer_use;
    reg [3:0] a = 0, b = 0;
    reg s = 0;
    wire [4:0] out;
    wire any;
    integer i;
    mixer u_mixer (.in(a), .value(b), .steps(s), .out(out), .any(any));
    initial begin
        $dumpfile("mixer.vcd");
        $dumpvars(0, mixer_use);
        for (i = 0; i < 60; i = i + 1) begin
            #7 a = i * 5;
            b = i * 3;
            s = i[2];
        end
        #7 $finish;
    end
endmodule

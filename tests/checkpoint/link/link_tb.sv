`timescale 1ns/1ps
// Packets of random lengths, a scoreboard, and a watch on the time: state of
// the testbench's own that no simulator could be asked to put back.
module link_tb;
    import link_pkg::*;
    logic clk = 0, rst_n = 0, valid = 0;
    beat_t beat;
    logic signed [3:0] bias = -2;
    wire ready, packet;
    wire [15:0] total;
    wire signed [11:0] level;
    state_t state;
    int sent = 0, packets = 0, left;
    logic [7:0] all [$];

    always #5 clk = ~clk;

    link u_link (.*, .beat(beat),
                 .level(level));

    task automatic send(input logic last);
        beat <= {last, 8'($urandom)};
        valid <= 1;
        do @(posedge clk); while (!ready);
        valid <= 0;
        all.push_back(beat.data);
        sent++;
        if ($urandom_range(3) == 0) repeat ($urandom_range(5)) @(posedge clk);
    endtask

    always @(posedge clk) if (packet) begin
        packets <= packets + 1;
        if (packets % 8 == 0) $display("%0t: packet %0d, total %h, level %0d", $time, packets, total, level);
    end

    initial begin
        $dumpfile("link.vcd");
        $dumpvars(0, link_tb);
        beat = 0;
        repeat (3) @(posedge clk);
        #1 rst_n = 1;
        repeat (60) begin
            left = $urandom_range(9);
            while (left-- > 0) send(0);
            send(1);
            if (packets == 30) bias <= 3;
        end
        wait (packets == 60);
        #100 $display("done at %0t: %0d beats, total %h, level %0d, %0d kept", $time, sent, total, level, all.size());
        $finish;
    end
    initial begin
        #200000 $display("too long");
        $finish;
    end
endmodule

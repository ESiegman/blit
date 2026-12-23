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
    int unsigned dice = 32'h2545f491;

    always #5 clk = ~clk;

    link u_link (.*, .beat(beat),
                 .level(level));

    // (Not $urandom, whose numbers are not the same in every simulator.)
    function automatic int unsigned random();
        dice ^= dice << 13;
        dice ^= dice >> 17;
        dice ^= dice << 5;
        return dice >> 8;
    endfunction

    task automatic send(input logic last);
        beat <= {last, 8'(random())};
        valid <= 1;
        do @(posedge clk); while (!ready);
        all.push_back(beat.data);
        sent++;
        if (random() % 4 == 0) begin
            valid <= 0;
            repeat (1 + random() % 5) @(posedge clk);
        end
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
            left = random() % 10;
            while (left-- > 0) send(0);
            send(1);
            if (packets == 30) bias <= 3;
        end
        valid <= 0;
        wait (packets == 60);
        #100 $display("done at %0t: %0d beats, total %h, level %0d, %0d kept", $time, sent, total, level, all.size());
        $finish;
    end
    initial begin
        #200000 $display("too long");
        $finish;
    end
endmodule

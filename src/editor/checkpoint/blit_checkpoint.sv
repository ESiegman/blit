// Where the testbench meets the design, in a run with checkpoints (blit
// writes this file: it is made again at each run). Each instance of the
// design has one of these beside it, between its ports and what they are
// connected to.
//
// In a run that is recorded, what the design gives the testbench is written
// down as it changes. In one restarted from a checkpoint the design sleeps
// until then: its inputs are held as they are at the checkpoint, and the
// testbench, which runs from the start as it always does, is given what was
// written down. So the testbench is at the checkpoint where it was, with
// everything it counts, waits for and has open. blit_checkpoint.h then puts
// the design's saved state back and wakes it.
//
// What the design gives is written with the place it came at: how many
// steps of time have changed its inputs, and which change in that step it
// was. It is given back by a non-blocking assignment after the same change,
// so that a testbench that reads it at the clock's edge reads what it read
// before.
/* verilator lint_off INITIALDLY */
/* verilator lint_off BLKSEQ */
/* verilator lint_off WIDTH */
module blit_checkpoint_cut #(parameter NI = 1, NO = 1) (
    input wire [NI-1:0] ins, input wire [NO-1:0] outs,
    output wire sleeps, output wire [NI-1:0] holds, output wire [NO-1:0] plays);

    // What this run is: set before its first moment.
    reg asleep = $test$plusargs("blit_asleep");
    reg records = $test$plusargs("blit_records");
    // (blit_checkpoint.h's: put as the run starts, and read at a checkpoint)
    reg [NI-1:0] held;
    reg [NI-1:0] now;     // the inputs, as last seen
    reg [63:0] sum;       // of the time and the inputs of every step before the last
    reg loose;            // an output changed with no input that did: it cannot be given back
    reg late;             // something was to be given in a step this run did not have
    reg flush;            // (turned over at a checkpoint: what is written so far is to be in its file)

    reg [NO-1:0] played;
    assign sleeps = asleep;
    assign holds = held;
    assign plays = played;

    string folder, path;
    integer file, got, i;
    reg [31:0] step, change, next_step, next_change;
    reg [NO-1:0] next;
    reg more, started;
    real at;
    localparam NW = (NI + 31) / 32;
    wire [32*NW-1:0] words = now;
    reg [31:0] word;

    // The inputs have changed: counted, once for each change, by whichever
    // block sees it first. (Not at time 0, where they get their first values
    // in no order that is the same twice.)
    task seen;
        if ($realtime > 0) begin
            if (!started || $realtime != at) begin
                if (started) begin
                    for (i = 0; i < NW; i = i + 1) begin
                        word = words[32*i +: 32];
                        if (^word === 1'bx) word = unknown(word);
                        sum = {sum[58:0], sum[63:59]} ^ {32'd0, word};
                    end
                    sum = ({sum[42:0], sum[63:43]} ^ $realtobits(at)) + 64'h9e3779b97f4a7c15;
                end
                at = $realtime;
                step = step + 1;
                change = 0;
                started = 1;
            end
            change = change + 1;
            now = ins;
        end else now = ins;
    endtask

    // (A word with bits not known, as one that says which.)
    function [31:0] unknown(input [31:0] w);
        integer k;
        for (k = 0; k < 32; k = k + 1) unknown[k] = w[k] === 1'b1 || (w[k] === 1'bx && k % 2 == 1) || (w[k] === 1'bz && k % 3 == 1);
    endfunction

    task read;
        begin
            got = $fscanf(file, "%d %d %b\n", next_step, next_change, next);
            more = got == 3;
        end
    endtask

    task give;
        while (more && (next_step < step || (next_step == step && next_change <= change))) begin
            if (next_step < step) late = 1;
            played <= next;
            read;
        end
    endtask

    initial begin
        step = 0;
        change = 0;
        sum = 0;
        started = 0;
        loose = 0;
        late = 0;
        more = 0;
        file = 0;
        if ($value$plusargs("blit_checkpoints=%s", folder)) begin
            path = $sformatf("%s/%m.txt", folder);
            if (records) file = $fopen(path, "w");
            else if (asleep) file = $fopen(path, "r");
            if (file == 0) $display("checkpoint: %s cannot be opened", path);
            else if (asleep) begin
                read;
                give;
            end
        end
    end

    always @(ins) if (ins !== now) begin
        seen;
        if (asleep) give;
    end

    always @(outs) if (records && file != 0) begin
        if (ins !== now) seen;
        if (started && $realtime != at) loose = 1;
        $fwrite(file, "%0d %0d %b\n", step, change, outs);
    end

    always @(flush) if (file != 0) $fflush(file);

`ifndef VERILATOR
    // (No waves of the design asleep; blit_checkpoint_main.cpp has Verilator's.)
    initial if (asleep) $dumpoff;
    always @(negedge asleep) $dumpon;
`endif
endmodule

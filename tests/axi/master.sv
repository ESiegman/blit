`timescale 1ns / 1ps
// A master for the testbenches: bursts at random, what it wrote read back,
// and a fault where there should be one. It keeps to words of its own
// (every fourth, from ID), so that masters at the same slave do not meet.
// What it drives changes a moment after the clock's edge, as a register's would.
module master #(parameter ID = 0, parameter IDW = 4, parameter FULL = 1) (
    input  logic           clk,
    output logic [IDW-1:0] awid, output logic [31:0] awaddr, output logic [7:0] awlen, output logic [2:0] awsize, output logic [1:0] awburst, output logic awvalid, input logic awready,
    output logic [31:0]    wdata, output logic [3:0] wstrb, output logic wlast, output logic wvalid, input logic wready,
    input  logic [IDW-1:0] bid, input logic [1:0] bresp, input logic bvalid, output logic bready,
    output logic [IDW-1:0] arid, output logic [31:0] araddr, output logic [7:0] arlen, output logic [2:0] arsize, output logic [1:0] arburst, output logic arvalid, input logic arready,
    input  logic [IDW-1:0] rid, input logic [31:0] rdata, input logic [1:0] rresp, input logic rlast, input logic rvalid, output logic rready
);
    int          errors = 0, transfers = 0;
    logic [31:0] data[256], got[256];
    logic [3:0]  strb[256];
    logic [1:0]  resp;

    initial begin
        awvalid = 0; wvalid = 0; bready = 0; arvalid = 0; rready = 0; wlast = 0;
        awid = 0; awaddr = 0; awlen = 0; awsize = 2; awburst = 1; wdata = 0; wstrb = 0;
        arid = 0; araddr = 0; arlen = 0; arsize = 2; arburst = 1;
    end

    task automatic wrong(input string what, input logic [31:0] a, input logic [31:0] is, input logic [31:0] want);
        errors++;
        $display("FAIL master %0d: %s at %h: %h, not %h (%0t)", ID, what, a, is, want, $time);
    endtask

    // How long a channel waits before its next beat: mostly not at all.
    function automatic int pause(); return $urandom_range(3) == 0 ? 2 : 0; endfunction

    // (All of the channels in each cycle, with no fork of them: a fork in a
    // task crashes in what Verilator 5.032 makes of it.)
    task automatic write(input logic [31:0] a, input int len, input int size, input logic [1:0] burst);
        logic [IDW-1:0] id;
        int   ask, next, take, k;
        logic asked, sent, answered;
        id = IDW'($random);
        ask = $urandom_range(2); next = pause(); take = $urandom_range(4); k = 0;
        answered = 0;
        while (ask >= 0 || awvalid || k <= len || !answered) begin
            if (ask == 0) begin
                awid = id; awaddr = a; awlen = 8'(len); awsize = 3'(size); awburst = burst; awvalid = 1;
            end
            if (!wvalid && k <= len && next == 0) begin
                wdata = data[k]; wstrb = strb[k]; wlast = k == len; wvalid = 1;
            end
            if (take == 0) bready = 1;
            ask--; next--; take--;
            @(posedge clk);
            asked = awvalid && awready; sent = wvalid && wready;
            if (bready && bvalid) begin
                answered = 1;
                resp = bresp;
                if (FULL != 0 && bid !== id) wrong("a write's ID", a, 32'(bid), 32'(id));
            end
            #1;
            if (asked) awvalid = 0;
            if (sent) begin
                wvalid = 0;
                k++;
                next = pause();
            end
            if (answered) bready = 0;
        end
        transfers++;
    endtask

    task automatic read(input logic [31:0] a, input int len, input int size, input logic [1:0] burst);
        logic [IDW-1:0] id;
        int   next, k;
        logic asked, came;
        id = IDW'($random);
        resp = 0;
        next = pause(); k = 0;
        arid = id; araddr = a; arlen = 8'(len); arsize = 3'(size); arburst = burst; arvalid = 1;
        while (arvalid || k <= len) begin
            if (k <= len && next == 0) rready = 1;
            next--;
            @(posedge clk);
            asked = arvalid && arready; came = rready && rvalid;
            if (came) begin
                got[k] = rdata;
                resp |= rresp;
                if (FULL != 0 && rid !== id) wrong("a read's ID", a, 32'(rid), 32'(id));
                if (FULL != 0 && rlast !== (k == len)) wrong("a read's last", a, k, len);
            end
            #1;
            if (asked) arvalid = 0;
            if (came) begin
                rready = 0;
                k++;
                next = pause();
            end
        end
        transfers++;
    endtask

    // Where a burst's beat is, from what the standard says of each kind.
    function automatic logic [31:0] beat_at(input logic [31:0] a, input int len, input int size, input logic [1:0] burst, input int k);
        int bytes, total;
        logic [31:0] aligned, low;
        bytes = 1 << size;
        total = bytes * (len + 1);
        aligned = a / bytes * bytes;
        if (burst == 0 || k == 0) return a;
        if (burst == 1) return aligned + k * bytes;
        low = a / total * total;
        return low + (aligned - low + k * bytes) % total;
    endfunction

    // `n` words of its own at a slave written and read back, with a model of them beside.
    logic [31:0] model[1024];
    task automatic words(input logic [31:0] base, input int n, input int rounds);
        int w;
        for (int k = 0; k < n; k++) begin
            data[0] = $urandom; strb[0] = 4'hf;
            write(base + 16 * k + 4 * ID, 0, 2, 1);
            if (resp !== 0) wrong("a write's answer", base + 16 * k + 4 * ID, 32'(resp), 0);
            model[k] = data[0];
        end
        repeat (rounds) begin
            w = $urandom_range(n - 1);
            if ($urandom_range(1) == 0) begin
                data[0] = $urandom; strb[0] = 4'($urandom);
                write(base + 16 * w + 4 * ID, 0, 2, 1);
                for (int b = 0; b < 4; b++) if (strb[0][b]) model[w][b*8 +: 8] = data[0][b*8 +: 8];
            end else begin
                read(base + 16 * w + 4 * ID, 0, 2, 1);
                if (got[0] !== model[w] || resp !== 0) wrong("a word", base + 16 * w + 4 * ID, got[0], model[w]);
            end
        end
    endtask

    // Bursts in `bytes` of a slave that no other master writes, a byte of a model each.
    logic [7:0] bytes_of[4096];
    task automatic bursts(input logic [31:0] base, input int bytes, input int rounds, input bit fixed);
        int len, size, room;
        logic [1:0] burst;
        logic [31:0] a, at;
        for (int k = 0; k < bytes / 4; k += 64) begin
            for (int i = 0; i < 64; i++) begin
                data[i] = $urandom; strb[i] = 4'hf;
                for (int b = 0; b < 4; b++) if (4 * (k + i) + b < bytes) bytes_of[4 * (k + i) + b] = data[i][b*8 +: 8];
            end
            write(base + 4 * k, (bytes / 4 - k < 64 ? bytes / 4 - k : 64) - 1, 2, 1);
            if (resp !== 0) wrong("a burst's answer", base + 4 * k, 32'(resp), 0);
        end
        repeat (rounds) begin
            burst = 2'($urandom_range(fixed ? 0 : 1, 2));
            size = $urandom_range(2);
            len = burst == 2 ? (2 << $urandom_range(3)) - 1 : $urandom_range(burst == 0 ? 3 : 15);
            a = $urandom_range(bytes - 1);
            if (burst == 2) a = a >> size << size;
            room = bytes - (a >> size << size);
            if (burst == 1 && (len + 1) << size > room) len = (room >> size) - 1;
            if (burst == 2 && (a / ((len + 1) << size) + 1) * ((len + 1) << size) > bytes) len = 1;
            if ($urandom_range(1) == 0) begin
                for (int k = 0; k <= len; k++) begin
                    at = beat_at(a, len, size, burst, k);
                    data[k] = $urandom;
                    strb[k] = 0;
                    for (int b = 0; b < 4; b++)
                        if (b >= at % 4 && b < (at >> size << size) % 4 + (1 << size)) begin
                            strb[k][b] = 1;
                            bytes_of[at / 4 * 4 + b] = data[k][b*8 +: 8];
                        end
                end
                write(base + a, len, size, burst);
                if (resp !== 0) wrong("a burst's answer", base + a, 32'(resp), 0);
            end else begin
                read(base + a, len, size, burst);
                if (resp !== 0) wrong("a burst's answer", base + a, 32'(resp), 0);
                for (int k = 0; k <= len; k++) begin
                    at = beat_at(a, len, size, burst, k);
                    for (int b = 0; b < 4; b++)
                        if (b >= at % 4 && b < (at >> size << size) % 4 + (1 << size) && got[k][b*8 +: 8] !== bytes_of[at / 4 * 4 + b])
                            wrong("a burst's byte", base + at + b, 32'(got[k][b*8 +: 8]), 32'(bytes_of[at / 4 * 4 + b]));
                end
            end
        end
    endtask

    // An address with no slave for this master: DECERR, and it goes on.
    task automatic nowhere(input logic [31:0] a, input int len, input bit writes, input bit reads);
        for (int k = 0; k <= len; k++) data[k] = 0;
        for (int k = 0; k <= len; k++) strb[k] = 4'hf;
        if (writes) begin
            write(a, len, 2, 1);
            if (resp !== 3) wrong("a write to nowhere", a, 32'(resp), 3);
        end
        if (reads) begin
            read(a, len, 2, 1);
            if (resp !== 3) wrong("a read from nowhere", a, 32'(resp), 3);
        end
    endtask
endmodule

// What AXI says of every channel: valid stays, and what goes with it, until it is taken.
module steady #(parameter W = 1, parameter NAME = "") (input logic clk, input logic rst_n, input logic valid, input logic ready, input logic [W-1:0] with_it);
    int errors = 0;
    logic waited = 0;
    logic [W-1:0] was;
    always @(posedge clk) begin
        if (rst_n && waited && (valid !== 1 || with_it !== was)) begin
            errors++;
            $display("FAIL %s: a request changed before it was taken (%0t)", NAME, $time);
        end
        waited <= rst_n && valid === 1 && ready !== 1;
        was <= with_it;
    end
endmodule

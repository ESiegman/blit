// The design's side of a co-simulation (blit writes this file: it is made
// again at each run). A bus master whose transfers are the firmware's
// register reads and writes: the firmware, built for this machine, runs as
// a program of its own and asks for them (blit_cosim.c); the simulator is
// given what it asks through DPI, or through VPI where BLIT_COSIM_VPI is
// defined (blit_cosim_sim.c). The design's clock runs only for what the
// firmware does, so the two are always at the same moment.
//
//   blit_cosim        asks the firmware, and does each transfer as a plain
//                     request: `req` held until `ack`
//   blit_cosim_axi    that as an AXI4 or AXI4-Lite master
//   blit_cosim_wb     that as a Wishbone master (classic, or pipelined)
//   blit_cosim_apb    that as an APB master
//
// Another bus is another module like these three around blit_cosim.
`timescale 1ps / 1ps
`default_nettype none
/* verilator tracing_off */

module blit_cosim #(
    parameter integer DATA = 32,      // the bus's data, in bits: 8, 16, 32 or 64
    parameter integer HANG = 100000   // clocks after which a transfer with no answer is given up
) (
    input  wire              clk,
    input  wire              rst,     // (high: nothing is asked for)
    input  wire [31:0]       irq,     // the interrupt lines, high while asked for
    input  wire              stop,    // going high stops the firmware in its debugger
    output reg               req,
    output reg               we,
    output reg  [63:0]       addr,    // the byte address of the first byte asked for
    output reg  [2:0]        size,    // how many bytes, as a power of two
    output reg  [DATA/8-1:0] strb,    // which bytes of the bus's word they are
    output reg  [DATA-1:0]   wdata,
    input  wire              ack,
    input  wire              err,     // (with ack)
    input  wire [DATA-1:0]   rdata
);
    // What the firmware asks for (the same numbers in blit_cosim.c).
    localparam integer QUIT = 0, READ = 1, WRITE = 2, RUN = 3, SYNC = 4;
    // What it is told of how that went, bits of `status`.
    localparam integer ERROR = 1, HUNG = 2, STOPPED = 4, UNKNOWN = 8;

`ifndef BLIT_COSIM_VPI
    import "DPI-C" context function int blit_cosim_next(input int width, input int lines, input int rose, input int status, input longint now,
                                                        input longint got, output int bytes, output int clocks, output int strobes, output longint at, output longint value);
`endif

    integer    op, bytes, clocks, strobes, i;
    reg [63:0] at, value, got, now, given;
    reg [31:0] high, was, rose, held;
    reg        stop_was, asked;
    integer    status, left, waited;

    initial begin
        req = 0; we = 0; addr = 0; size = 0; strb = 0; wdata = 0;
        op = SYNC; status = 0; left = 0; waited = 0; got = 0;
        was = 0; rose = 0; held = 0; stop_was = 0; asked = 0;
    end

    // The transfer asked for put on the bus.
    task start;
        begin
            req <= 1;
            we <= op == WRITE;
            addr <= at;
            size <= bytes == 8 ? 3 : bytes == 4 ? 2 : bytes == 2 ? 1 : 0;
            strb <= strobes[DATA/8-1:0];
            wdata <= value[DATA-1:0];
            waited = 0;
        end
    endtask

    always @(posedge clk) begin
        // (an x on an interrupt line or in what was read is a 0 to the firmware, and said)
        for (i = 0; i < 32; i = i + 1) high[i] = irq[i] === 1'b1;
        rose = rose | (high & ~was);
        was = high;
        if (stop === 1'b1 && !stop_was) status = status | STOPPED;
        stop_was = stop === 1'b1;
        if (rst !== 1'b0) begin
            req <= 0;
        end else if (req) begin
            waited = waited + 1;
            if (ack === 1'b1 || waited > HANG) begin
                req <= 0;
                asked = 0;
                given = 0;
                given[DATA-1:0] = rdata;
                if (ack !== 1'b1) status = status | HUNG;
                else if (err === 1'b1) status = status | ERROR;
                else if (!we)
                    for (i = 0; i < DATA; i = i + 1)
                        if (strb[i/8]) begin
                            got[i] = given[i] === 1'b1;
`ifndef VERILATOR  // (it has no x)
                            if (given[i] === 1'bx || given[i] === 1'bz) status = status | UNKNOWN;
`endif
                        end
            end
        end else begin
            if (left > 0) left = left - 1;
            // (clocks alone end sooner where an interrupt comes, or the design says stop)
            if (op == RUN && ((high & ~held) != 0 || (status & STOPPED) != 0)) left = 0;
            if (left == 0 && asked) start;
            else if (left == 0) begin
                op = SYNC;
                while (op == SYNC) begin
                    now = $time;
`ifdef BLIT_COSIM_VPI
                    $blit_cosim_next(op, bytes, clocks, strobes, at, value, DATA, high, rose, status, now, got);
`else
                    op = blit_cosim_next(DATA, high, rose, status, now, got, bytes, clocks, strobes, at, value);
`endif
                    status = 0; rose = 0; got = 0;
                    if (op == SYNC) $dumpflush;
                end
                held = high;
                left = clocks;
                asked = op == READ || op == WRITE;
                if (op == QUIT) $finish(0);
                else if (asked && left == 0) start;
            end
        end
    end
endmodule

// AXI4 and AXI4-Lite: one beat a transfer. (AXI4-Lite has none of the
// signals from awid on: they are left unconnected.)
module blit_cosim_axi #(
    parameter integer DATA = 32,
    parameter integer ADDR = 32,
    parameter integer ID = 1,
    parameter integer HANG = 100000
) (
    input  wire              clk,
    input  wire              rst,
    input  wire [31:0]       irq,
    input  wire              stop,
    output wire [ADDR-1:0]   awaddr,
    output wire [2:0]        awprot,
    output wire              awvalid,
    input  wire              awready,
    output wire [DATA-1:0]   wdata,
    output wire [DATA/8-1:0] wstrb,
    output wire              wvalid,
    input  wire              wready,
    input  wire [1:0]        bresp,
    input  wire              bvalid,
    output wire              bready,
    output wire [ADDR-1:0]   araddr,
    output wire [2:0]        arprot,
    output wire              arvalid,
    input  wire              arready,
    input  wire [DATA-1:0]   rdata,
    input  wire [1:0]        rresp,
    input  wire              rvalid,
    output wire              rready,
    output wire [ID-1:0]     awid, arid,
    output wire [7:0]        awlen, arlen,
    output wire [2:0]        awsize, arsize,
    output wire [1:0]        awburst, arburst,
    output wire              awlock, arlock,
    output wire [3:0]        awcache, arcache,
    output wire [3:0]        awqos, arqos,
    output wire              wlast
);
    wire        req, we;
    wire [63:0] addr;
    wire [2:0]  size;
    reg         aw_done, w_done, ar_done;  // (each channel's own handshake, made before the answer)
    wire        ack = we ? bvalid && bready : rvalid && rready;

    assign awaddr = addr[ADDR-1:0], araddr = addr[ADDR-1:0];
    assign awprot = 3'b000, arprot = 3'b000;
    assign awvalid = req && we && !aw_done, wvalid = req && we && !w_done, bready = req && we;
    assign arvalid = req && !we && !ar_done, rready = req && !we;
    assign awid = 0, arid = 0, awlen = 0, arlen = 0, awsize = size, arsize = size, awburst = 2'b01, arburst = 2'b01;
    assign awlock = 0, arlock = 0, awcache = 0, arcache = 0, awqos = 0, arqos = 0, wlast = 1;

    initial begin aw_done = 0; w_done = 0; ar_done = 0; end
    always @(posedge clk)
        if (rst !== 1'b0 || !req || ack) begin
            aw_done <= 0; w_done <= 0; ar_done <= 0;
        end else begin
            if (awvalid && awready) aw_done <= 1;
            if (wvalid && wready) w_done <= 1;
            if (arvalid && arready) ar_done <= 1;
        end

    blit_cosim #(.DATA(DATA), .HANG(HANG)) asks (
        .clk(clk), .rst(rst), .irq(irq), .stop(stop), .req(req), .we(we), .addr(addr), .size(size), .strb(wstrb), .wdata(wdata),
        .ack(ack), .err(we ? bresp[1] : rresp[1]), .rdata(rdata));
endmodule

// Wishbone: classic cycles, or pipelined ones (PIPELINED, for a bus with a
// `stall`). WORDS: its address counts words of the bus, not bytes.
module blit_cosim_wb #(
    parameter integer DATA = 32,
    parameter integer ADDR = 32,
    parameter integer WORDS = 0,
    parameter integer PIPELINED = 0,
    parameter integer HANG = 100000
) (
    input  wire              clk,
    input  wire              rst,
    input  wire [31:0]       irq,
    input  wire              stop,
    output wire              cyc,
    output wire              stb,
    output wire              we,
    output wire [ADDR-1:0]   adr,
    output wire [DATA/8-1:0] sel,
    output wire [DATA-1:0]   dat_w,
    input  wire [DATA-1:0]   dat_r,
    input  wire              ack,
    input  wire              err,
    input  wire              stall
);
    localparam integer LOW = DATA == 64 ? 3 : DATA == 32 ? 2 : DATA == 16 ? 1 : 0;
    wire        req;
    wire [63:0] addr;
    wire [63:0] word = addr >> LOW;
    wire [63:0] aligned = word << LOW;
    wire [63:0] put = WORDS != 0 ? word : aligned;
    reg         taken;

    assign cyc = req, stb = req && !taken, adr = put[ADDR-1:0];
    initial taken = 0;
    always @(posedge clk) taken <= rst === 1'b0 && PIPELINED != 0 && req && !(ack || err) && (taken || stall !== 1'b1);

    blit_cosim #(.DATA(DATA), .HANG(HANG)) asks (
        .clk(clk), .rst(rst), .irq(irq), .stop(stop), .req(req), .we(we), .addr(addr), .size(), .strb(sel), .wdata(dat_w),
        .ack(ack === 1'b1 || err === 1'b1), .err(err), .rdata(dat_r));
endmodule

// APB: a setup clock, then the access until pready.
module blit_cosim_apb #(
    parameter integer DATA = 32,
    parameter integer ADDR = 32,
    parameter integer HANG = 100000
) (
    input  wire              clk,
    input  wire              rst,
    input  wire [31:0]       irq,
    input  wire              stop,
    output wire              psel,
    output reg               penable,
    output wire              pwrite,
    output wire [ADDR-1:0]   paddr,
    output wire [2:0]        pprot,
    output wire [DATA/8-1:0] pstrb,
    output wire [DATA-1:0]   pwdata,
    input  wire [DATA-1:0]   prdata,
    input  wire              pready,
    input  wire              pslverr
);
    wire              req, we;
    wire [63:0]       addr;
    wire [DATA/8-1:0] strb;
    wire              ack = penable && pready === 1'b1;

    assign psel = req, pwrite = we, paddr = addr[ADDR-1:0], pprot = 3'b000, pstrb = we ? strb : 0;
    initial penable = 0;
    always @(posedge clk) penable <= rst === 1'b0 && req && !ack;

    blit_cosim #(.DATA(DATA), .HANG(HANG)) asks (
        .clk(clk), .rst(rst), .irq(irq), .stop(stop), .req(req), .we(we), .addr(addr), .size(), .strb(strb), .wdata(pwdata),
        .ack(ack), .err(pslverr), .rdata(prdata));
endmodule
`default_nettype wire
/* verilator tracing_on */

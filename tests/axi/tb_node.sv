`timescale 1ns / 1ps
// tests/axi/node.blocks, as blit made it: two masters at once at two slaves and a ROM.
module tb_node;
    logic clk = 0, rst_n = 0;
    always #5 clk = ~clk;
`define LITE(N) \
    logic [31:0] N``_awaddr, N``_wdata, N``_araddr; wire [31:0] N``_rdata; logic [3:0] N``_wstrb; wire [1:0] N``_bresp, N``_rresp; \
    logic N``_awvalid, N``_wvalid, N``_bready, N``_arvalid, N``_rready; wire N``_awready, N``_wready, N``_bvalid, N``_arready, N``_rvalid;
`define MASTER(N) (.clk(clk), .awid(), .awaddr(N``_awaddr), .awlen(), .awsize(), .awburst(), .awvalid(N``_awvalid), .awready(N``_awready), \
    .wdata(N``_wdata), .wstrb(N``_wstrb), .wlast(), .wvalid(N``_wvalid), .wready(N``_wready), .bid(4'd0), .bresp(N``_bresp), .bvalid(N``_bvalid), .bready(N``_bready), \
    .arid(), .araddr(N``_araddr), .arlen(), .arsize(), .arburst(), .arvalid(N``_arvalid), .arready(N``_arready), \
    .rid(4'd0), .rdata(N``_rdata), .rresp(N``_rresp), .rlast(1'b1), .rvalid(N``_rvalid), .rready(N``_rready))
`define BUS(N) .N``_awvalid(N``_awvalid), .N``_awready(N``_awready), .N``_awaddr(N``_awaddr), .N``_awprot(3'd0), .N``_wvalid(N``_wvalid), .N``_wready(N``_wready), .N``_wdata(N``_wdata), .N``_wstrb(N``_wstrb), \
    .N``_bvalid(N``_bvalid), .N``_bready(N``_bready), .N``_bresp(N``_bresp), .N``_arvalid(N``_arvalid), .N``_arready(N``_arready), .N``_araddr(N``_araddr), .N``_arprot(3'd0), \
    .N``_rvalid(N``_rvalid), .N``_rready(N``_rready), .N``_rdata(N``_rdata), .N``_rresp(N``_rresp)
    `LITE(cpu_m)
    `LITE(debug_m)
    wire irq;
    master #(.ID(0), .FULL(0)) cpu `MASTER(cpu_m);
    master #(.ID(1), .FULL(0)) dbg `MASTER(debug_m);
    node dut (.aclk(clk), .aresetn(rst_n), `BUS(cpu_m), `BUS(debug_m), .cpu_irq(irq), .timer_level(8'h11), .leds_level(8'ha5));
    steady #(.W(32), .NAME("timer aw")) s1 (.clk(clk), .rst_n(rst_n), .valid(dut.timer_s_axi_awvalid), .ready(dut.timer_s_axi_awready), .with_it(dut.timer_s_axi_awaddr));
    steady #(.W(36), .NAME("timer w")) s2 (.clk(clk), .rst_n(rst_n), .valid(dut.timer_s_axi_wvalid), .ready(dut.timer_s_axi_wready), .with_it({dut.timer_s_axi_wstrb, dut.timer_s_axi_wdata}));
    steady #(.W(32), .NAME("leds ar")) s3 (.clk(clk), .rst_n(rst_n), .valid(dut.leds_s_axi_arvalid), .ready(dut.leds_s_axi_arready), .with_it(dut.leds_s_axi_araddr));
    steady #(.W(34), .NAME("cpu r")) s4 (.clk(clk), .rst_n(rst_n), .valid(cpu_m_rvalid), .ready(cpu_m_rready), .with_it({cpu_m_rresp, cpu_m_rdata}));

    int bad = 0;
    // (An initial block for each master: a fork of both is too much for some of Verilator's versions.)
    logic cpu_done = 0, dbg_done = 0;
    initial begin
        repeat (5) @(posedge clk);
        #1 rst_n = 1;
    end
    initial begin
        repeat (7) @(posedge clk);
        #1;
        cpu.words(32'h4000_1000, 1, 100);
        cpu.words(32'h4000_1010, 1, 100);
        cpu.read(32'h0000_1234, 0, 2, 1);
        if (cpu.got[0] !== ~32'h0000_1234) cpu.wrong("the ROM", 32'h1234, cpu.got[0], ~32'h1234);
        cpu.nowhere(32'h0000_1234, 0, 1, 0);  // (the ROM has no writes)
        cpu.nowhere(32'h4000_2000, 0, 1, 1);
        cpu.words(32'h4000_0000, 1, 100);
        cpu_done = 1;
    end
    initial begin
        repeat (7) @(posedge clk);
        #1;
        dbg.words(32'h4000_1000, 1, 100);
        dbg.words(32'h4000_0000, 1, 100);
        dbg.nowhere(32'h0000_0000, 0, 1, 1);  // (which only the processor reaches)
        dbg.words(32'h4000_1010, 1, 100);
        dbg_done = 1;
    end
    initial begin
        while (!cpu_done || !dbg_done) @(posedge clk);
        #1;
        dbg.read(32'h4000_101c, 0, 2, 1);
        if (dbg.got[0] !== 32'ha5) dbg.wrong("the LEDs' level", 32'h4000_101c, dbg.got[0], 32'ha5);
        for (int k = 0; k < 2; k++) begin
            cpu.data[0] = k; cpu.strb[0] = 4'hf;
            cpu.write(32'h4000_0000, 0, 2, 1);
            if (irq !== k[0]) cpu.wrong("the timer's interrupt", 0, 32'(irq), k);
        end
        bad = cpu.errors + dbg.errors + s1.errors + s2.errors + s3.errors + s4.errors;
        if (bad != 0) $fatal(1, "%0d wrong", bad);
        $display("PASS node: %0d transfers in %0d cycles", cpu.transfers + dbg.transfers, $time / 10);
        $finish;
    end
    initial #2000000 $fatal(1, "FAIL node: it stands still");
endmodule

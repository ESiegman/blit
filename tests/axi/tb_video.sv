`timescale 1ns / 1ps
// tests/axi/video.blocks, as blit made it: AXI4 and AXI4-Lite masters and slaves together, and a stream written to memory.
module tb_video;
    logic clk = 0, rst_n = 0, go = 0;
    always #5 clk = ~clk;
    logic [3:0] awid, arid; wire [3:0] bid, rid;
    logic [31:0] awaddr, wdata, araddr; wire [31:0] rdata;
    logic [7:0] awlen, arlen; logic [2:0] awsize, arsize; logic [1:0] awburst, arburst; logic [3:0] wstrb; wire [1:0] bresp, rresp;
    logic awvalid, wvalid, wlast, bready, arvalid, rready; wire awready, wready, bvalid, arready, rvalid, rlast;
    logic [31:0] h_awaddr, h_wdata, h_araddr; wire [31:0] h_rdata; logic [3:0] h_wstrb; wire [1:0] h_bresp, h_rresp;
    logic h_awvalid, h_wvalid, h_bready, h_arvalid, h_rready; wire h_awready, h_wready, h_bvalid, h_arready, h_rvalid;
    wire busy;
    master #(.ID(0)) cpu (.*);
    master #(.ID(1), .FULL(0)) host (.clk(clk), .awid(), .awaddr(h_awaddr), .awlen(), .awsize(), .awburst(), .awvalid(h_awvalid), .awready(h_awready), .wdata(h_wdata), .wstrb(h_wstrb), .wlast(), .wvalid(h_wvalid), .wready(h_wready),
        .bid(4'd0), .bresp(h_bresp), .bvalid(h_bvalid), .bready(h_bready), .arid(), .araddr(h_araddr), .arlen(), .arsize(), .arburst(), .arvalid(h_arvalid), .arready(h_arready),
        .rid(4'd0), .rdata(h_rdata), .rresp(h_rresp), .rlast(1'b1), .rvalid(h_rvalid), .rready(h_rready));
    video dut (.aclk(clk), .aresetn(rst_n), .source_go(go), .writer_busy(busy), .control_level(8'h3c),
        .cpu_m_awvalid(awvalid), .cpu_m_awready(awready), .cpu_m_awid(awid), .cpu_m_awaddr(awaddr), .cpu_m_awlen(awlen), .cpu_m_awsize(awsize), .cpu_m_awburst(awburst), .cpu_m_awcache(4'd3), .cpu_m_awprot(3'd0), .cpu_m_awqos(4'd0),
        .cpu_m_wvalid(wvalid), .cpu_m_wready(wready), .cpu_m_wdata(wdata), .cpu_m_wstrb(wstrb), .cpu_m_wlast(wlast), .cpu_m_bvalid(bvalid), .cpu_m_bready(bready), .cpu_m_bid(bid), .cpu_m_bresp(bresp),
        .cpu_m_arvalid(arvalid), .cpu_m_arready(arready), .cpu_m_arid(arid), .cpu_m_araddr(araddr), .cpu_m_arlen(arlen), .cpu_m_arsize(arsize), .cpu_m_arburst(arburst), .cpu_m_arcache(4'd3), .cpu_m_arprot(3'd0), .cpu_m_arqos(4'd0),
        .cpu_m_rvalid(rvalid), .cpu_m_rready(rready), .cpu_m_rid(rid), .cpu_m_rdata(rdata), .cpu_m_rresp(rresp), .cpu_m_rlast(rlast),
        .host_m_awvalid(h_awvalid), .host_m_awready(h_awready), .host_m_awaddr(h_awaddr), .host_m_awprot(3'd0), .host_m_wvalid(h_wvalid), .host_m_wready(h_wready), .host_m_wdata(h_wdata), .host_m_wstrb(h_wstrb),
        .host_m_bvalid(h_bvalid), .host_m_bready(h_bready), .host_m_bresp(h_bresp), .host_m_arvalid(h_arvalid), .host_m_arready(h_arready), .host_m_araddr(h_araddr), .host_m_arprot(3'd0),
        .host_m_rvalid(h_rvalid), .host_m_rready(h_rready), .host_m_rdata(h_rdata), .host_m_rresp(h_rresp));
    steady #(.W(45), .NAME("ram aw")) s1 (.clk(clk), .rst_n(rst_n), .valid(dut.ram_s_axi_awvalid), .ready(dut.ram_s_axi_awready), .with_it({dut.ram_s_axi_awburst, dut.ram_s_axi_awsize, dut.ram_s_axi_awlen, dut.ram_s_axi_awaddr}));
    steady #(.W(37), .NAME("ram w")) s2 (.clk(clk), .rst_n(rst_n), .valid(dut.ram_s_axi_wvalid), .ready(dut.ram_s_axi_wready), .with_it({dut.ram_s_axi_wlast, dut.ram_s_axi_wstrb, dut.ram_s_axi_wdata}));
    steady #(.W(32), .NAME("control aw")) s3 (.clk(clk), .rst_n(rst_n), .valid(dut.control_s_axi_awvalid), .ready(dut.control_s_axi_awready), .with_it(dut.control_s_axi_awaddr));
    steady #(.W(36), .NAME("control w")) s4 (.clk(clk), .rst_n(rst_n), .valid(dut.control_s_axi_wvalid), .ready(dut.control_s_axi_wready), .with_it({dut.control_s_axi_wstrb, dut.control_s_axi_wdata}));
    steady #(.W(35), .NAME("cpu r")) s5 (.clk(clk), .rst_n(rst_n), .valid(rvalid), .ready(rready), .with_it({rlast, rresp, rdata}));

    initial begin
        repeat (200) @(posedge clk);
        #1 go = 1;
    end
    int bad = 0;
    // (An initial block for each master: a fork of both is too much for some of Verilator's versions.)
    logic cpu_done = 0, host_done = 0;
    initial begin
        repeat (5) @(posedge clk);
        #1 rst_n = 1;
    end
    initial begin
        repeat (8) @(posedge clk);
        #1;
        cpu.bursts(32'h8000_0000, 4096, 300, 1);
        cpu.nowhere(32'h9000_0000, 7, 1, 1);
        cpu.bursts(32'h4000_0000, 16, 200, 1);  // (bursts to a slave that has none)
        cpu.nowhere(32'h4000_1000, 0, 1, 1);
        cpu_done = 1;
    end
    initial begin
        repeat (8) @(posedge clk);
        #1;
        host.words(32'h8000_2000, 32, 300);
        host.words(32'h4000_0010, 1, 200);
        host.nowhere(32'h0000_0000, 0, 1, 1);
        host_done = 1;
    end
    initial begin
        while (!cpu_done || !host_done) @(posedge clk);
        while (busy) @(posedge clk);
        #1;
        cpu.read(32'h8000_f000, 63, 2, 1);
        for (int k = 0; k < 64; k++) if (cpu.got[k] !== 32'h5a00_0000 + k) cpu.wrong("the picture", 32'h8000_f000 + 4 * k, cpu.got[k], 32'h5a00_0000 + k);
        host.read(32'h4000_001c, 0, 2, 1);
        if (host.got[0] !== 32'h3c) host.wrong("the level", 32'h4000_001c, host.got[0], 32'h3c);
        bad = cpu.errors + host.errors + s1.errors + s2.errors + s3.errors + s4.errors + s5.errors;
        if (bad != 0) $fatal(1, "%0d wrong", bad);
        $display("PASS video: %0d transfers in %0d cycles", cpu.transfers + host.transfers, $time / 10);
        $finish;
    end
    initial #5000000 $fatal(1, "FAIL video: it stands still");
endmodule

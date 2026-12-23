// Writes and reads both timers over AXI4-Lite: waves/axil.vcd.
`timescale 1ns / 1ps
module tb_axil;
    logic clk = 0, rst_n = 0;
    logic awvalid = 0, wvalid = 0, bready = 1, arvalid = 0, rready = 1;
    logic awready, wready, bvalid, arready, rvalid;
    logic [31:0] awaddr = 0, wdata = 0, araddr = 0, rdata;
    logic [3:0] wstrb = 0;
    logic [1:0] bresp, rresp, irq;
    always #5 clk = ~clk;

    timer_axil dut (
        .clk, .rst_n,
        .s_axi_awvalid(awvalid), .s_axi_awready(awready), .s_axi_awaddr(awaddr),
        .s_axi_wvalid(wvalid), .s_axi_wready(wready), .s_axi_wdata(wdata), .s_axi_wstrb(wstrb),
        .s_axi_bvalid(bvalid), .s_axi_bready(bready), .s_axi_bresp(bresp),
        .s_axi_arvalid(arvalid), .s_axi_arready(arready), .s_axi_araddr(araddr),
        .s_axi_rvalid(rvalid), .s_axi_rready(rready), .s_axi_rdata(rdata), .s_axi_rresp(rresp),
        .irq
    );

    task write(input [31:0] a, input [31:0] d, input [3:0] s);
        @(negedge clk);
        awvalid = 1; wvalid = 1; awaddr = a; wdata = d; wstrb = s;
        do @(posedge clk); while (!awready);
        @(negedge clk);
        awvalid = 0; wvalid = 0;
        @(negedge clk);
    endtask
    task read(input [31:0] a);
        @(negedge clk);
        arvalid = 1; araddr = a;
        do @(posedge clk); while (!arready);
        @(negedge clk);
        arvalid = 0;
        @(negedge clk);
    endtask

    initial begin
        $dumpfile("waves/axil.vcd");
        $dumpvars(0, tb_axil);
        repeat (2) @(negedge clk);
        rst_n = 1;
        write(32'h4000_0004, 32'd6, 4'hf);
        write(32'h4000_0000, 32'h13, 4'hf);
        read(32'h4000_0008);
        write(32'h4000_1000, 32'h2, 4'h1);
        read(32'h4000_000c);
        write(32'h4000_000c, 32'h1, 4'hf);
        read(32'h4000_2000);
        repeat (2) @(negedge clk);
        $finish;
    end
endmodule

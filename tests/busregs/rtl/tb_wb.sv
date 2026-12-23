// Writes and reads one timer over Wishbone: waves/wb.vcd.
`timescale 1ns / 1ps
module tb_wb;
    logic clk = 0, rst = 1;
    logic cyc = 0, stb = 0, we = 0, ack, irq;
    logic [3:0] sel = 0;
    logic [1:0] adr = 0;
    logic [31:0] dat_w = 0, dat_r;
    always #5 clk = ~clk;

    timer_wb dut (
        .clk_i(clk), .rst_i(rst),
        .wb_cyc_i(cyc), .wb_stb_i(stb), .wb_we_i(we), .wb_sel_i(sel), .wb_adr_i(adr),
        .wb_dat_i(dat_w), .wb_dat_o(dat_r), .wb_ack_o(ack), .irq_o(irq)
    );

    task cycle(input w, input [1:0] a, input [31:0] d);
        @(negedge clk);
        cyc = 1; stb = 1; we = w; sel = 4'hf; adr = a; dat_w = d;
        do @(posedge clk); while (!ack);
        @(negedge clk);
        cyc = 0; stb = 0; we = 0;
    endtask

    initial begin
        $dumpfile("waves/wb.vcd");
        $dumpvars(0, tb_wb);
        repeat (2) @(negedge clk);
        rst = 0;
        cycle(1, 2'd1, 32'd4);
        cycle(1, 2'd0, 32'h3);
        repeat (4) @(negedge clk);
        cycle(0, 2'd3, 0);
        cycle(1, 2'd3, 32'h1);
        cycle(0, 2'd0, 0);
        repeat (2) @(negedge clk);
        $finish;
    end
endmodule

// PicoRV32 (YosysHQ/picorv32, given to make.sh) with a filter unit beside
// it that runs fir.step, a timer that interrupts it at times the seed
// says, and a memory that it shares with a DMA engine.
`timescale 1ns/1ps
module fir(input clk, input resetn, input pcpi_valid, input [31:0] pcpi_insn, input [31:0] pcpi_rs1, input [31:0] pcpi_rs2,
           output reg pcpi_wr, output reg [31:0] pcpi_rd, output pcpi_wait, output reg pcpi_ready);
    wire mine = pcpi_valid && pcpi_insn[6:0] == 7'b0101011 && pcpi_insn[14:12] == 0 && pcpi_insn[31:25] == 1;
    reg [3:0] left;
    reg busy;
    assign pcpi_wait = mine;
    always @(posedge clk) begin
        pcpi_ready <= 0;
        pcpi_wr <= 0;
        if (!resetn) busy <= 0;
        else if (!busy && mine && !pcpi_ready) begin
            busy <= 1;
            left <= pcpi_rs2[3:0];  // (a cycle more for each of the sample's units)
        end else if (busy) begin
            left <= left - 1;
            if (left == 0) begin
                busy <= 0;
                pcpi_ready <= 1;
                pcpi_wr <= 1;
                pcpi_rd <= (pcpi_rs1 >> 1) + pcpi_rs2;
            end
        end
    end
endmodule

module tb;
    reg clk = 0, resetn = 0;
    always #5 clk = !clk;

    wire mem_valid, mem_instr;
    reg mem_ready = 0;
    wire [31:0] mem_addr, mem_wdata;
    wire [3:0] mem_wstrb;
    reg [31:0] mem_rdata;
    wire pcpi_valid, pcpi_wr, pcpi_wait, pcpi_ready;
    wire [31:0] pcpi_insn, pcpi_rs1, pcpi_rs2, pcpi_rd;
    reg irq_timer = 0;
    wire [31:0] eoi;
    wire rvfi_valid, rvfi_intr;
    wire [31:0] rvfi_insn, rvfi_pc_rdata;

    picorv32 #(.ENABLE_PCPI(1), .ENABLE_IRQ(1), .ENABLE_IRQ_TIMER(0), .BARREL_SHIFTER(1), .REGS_INIT_ZERO(1)) cpu(
        .clk(clk), .resetn(resetn), .mem_valid(mem_valid), .mem_instr(mem_instr), .mem_ready(mem_ready), .mem_addr(mem_addr), .mem_wdata(mem_wdata),
        .mem_wstrb(mem_wstrb), .mem_rdata(mem_rdata), .pcpi_valid(pcpi_valid), .pcpi_insn(pcpi_insn), .pcpi_rs1(pcpi_rs1), .pcpi_rs2(pcpi_rs2),
        .pcpi_wr(pcpi_wr), .pcpi_rd(pcpi_rd), .pcpi_wait(pcpi_wait), .pcpi_ready(pcpi_ready), .irq({27'b0, irq_timer, 4'b0}), .eoi(eoi),
        .rvfi_valid(rvfi_valid), .rvfi_insn(rvfi_insn), .rvfi_pc_rdata(rvfi_pc_rdata), .rvfi_intr(rvfi_intr));
    fir fir(clk, resetn, pcpi_valid, pcpi_insn, pcpi_rs1, pcpi_rs2, pcpi_wr, pcpi_rd, pcpi_wait, pcpi_ready);

    // The memory, one access at a time: the DMA engine's first.
    reg dma_valid = 0, dma_ready = 0;
    reg [3:0] burst = 0;
    reg [31:0] memory[0:2047];
    always @(posedge clk) begin
        mem_ready <= 0;
        dma_ready <= 0;
        if (dma_valid && !dma_ready) dma_ready <= 1;
        else if (!dma_valid && mem_valid && !mem_ready) begin
            mem_ready <= 1;
            mem_rdata <= memory[mem_addr[12:2]];
            if (mem_wstrb[0]) memory[mem_addr[12:2]][7:0] <= mem_wdata[7:0];
            if (mem_wstrb[1]) memory[mem_addr[12:2]][15:8] <= mem_wdata[15:8];
            if (mem_wstrb[2]) memory[mem_addr[12:2]][23:16] <= mem_wdata[23:16];
            if (mem_wstrb[3]) memory[mem_addr[12:2]][31:24] <= mem_wdata[31:24];
        end
    end

    integer seed, cycles, next_irq, next_dma;
    reg [1023:0] name;
    always @(posedge clk) if (resetn) begin
        next_dma = next_dma - 1;
        if (next_dma <= 0) begin
            burst <= $random(seed);
            dma_valid <= 1;
            next_dma = 60 + ($random(seed) & 127);
        end else if (dma_ready) begin
            burst <= burst - 1;
            if (burst == 0) dma_valid <= 0;
        end
        next_irq = next_irq - 1;
        if (next_irq <= 0) begin
            irq_timer <= 1;
            next_irq = 500 + ($random(seed) & 255);
        end else if (eoi[4]) irq_timer <= 0;
    end

    initial begin
        if (!$value$plusargs("seed=%d", seed)) seed = 1;
        if (!$value$plusargs("cycles=%d", cycles)) cycles = 3000;
        if (!$value$plusargs("dump=%s", name)) name = "run.vcd";
        next_irq = 600 + ($random(seed) & 255);
        next_dma = 100;
        $readmemh("fw.hex", memory);
        $dumpfile(name);
        $dumpvars(1, tb.clk, tb.resetn, tb.irq_timer, tb.mem_valid, tb.mem_ready, tb.dma_valid, tb.dma_ready, tb.pcpi_valid, tb.pcpi_ready, tb.pcpi_insn, tb.rvfi_valid, tb.rvfi_intr, tb.rvfi_insn, tb.rvfi_pc_rdata);
        repeat (10) @(posedge clk);
        resetn <= 1;
        repeat (cycles) @(posedge clk);
        $finish;
    end
endmodule

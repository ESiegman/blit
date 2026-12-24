// Registers on AXI4-Lite, slow by turns. It takes an address only with its
// data, as many slaves do. Register 0's bit 0 is `irq`; the last one reads `level`.
module regs_lite #(
    parameter WORDS = 8,
    parameter W = $clog2(WORDS)
) (
    input  wire           clk,
    input  wire           rst_n,
    input  wire [W+1:0]   s_axi_awaddr,
    input  wire [2:0]     s_axi_awprot,
    input  wire           s_axi_awvalid,
    output wire           s_axi_awready,
    input  wire [31:0]    s_axi_wdata,
    input  wire [3:0]     s_axi_wstrb,
    input  wire           s_axi_wvalid,
    output wire           s_axi_wready,
    output wire [1:0]     s_axi_bresp,
    output reg            s_axi_bvalid,
    input  wire           s_axi_bready,
    input  wire [W+1:0]   s_axi_araddr,
    input  wire           s_axi_arvalid,
    output wire           s_axi_arready,
    output reg  [31:0]    s_axi_rdata,
    output reg            s_axi_rvalid,
    input  wire           s_axi_rready,
    output wire           irq,
    input  wire [7:0]     level
);
    reg [31:0] r [0:WORDS-1];
    reg [2:0]  slow;
    integer    k;
    assign s_axi_awready = s_axi_awvalid & s_axi_wvalid & ~s_axi_bvalid & slow[0];
    assign s_axi_wready  = s_axi_awready;
    assign s_axi_arready = s_axi_arvalid & ~s_axi_rvalid & slow[1];
    assign s_axi_bresp   = 2'b00;
    assign irq           = r[0][0];
    always @(posedge clk or negedge rst_n)
        if (!rst_n) begin
            slow <= 3'b101;
            s_axi_bvalid <= 1'b0;
            s_axi_rvalid <= 1'b0;
            for (k = 0; k < WORDS; k = k + 1) r[k] <= 32'd0;
        end else begin
            slow <= {slow[1:0], slow[2] ^ slow[1]};
            if (s_axi_bready) s_axi_bvalid <= 1'b0;
            if (s_axi_rready) s_axi_rvalid <= 1'b0;
            if (s_axi_awready) begin
                s_axi_bvalid <= 1'b1;
                for (k = 0; k < 4; k = k + 1)
                    if (s_axi_wstrb[k]) r[s_axi_awaddr[W+1:2]][k*8 +: 8] <= s_axi_wdata[k*8 +: 8];
            end
            if (s_axi_arready) begin
                s_axi_rvalid <= 1'b1;
                s_axi_rdata <= &s_axi_araddr[W+1:2] ? {24'd0, level} : r[s_axi_araddr[W+1:2]];
            end
        end
endmodule

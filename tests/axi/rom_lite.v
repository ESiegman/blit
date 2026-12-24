// A memory that is only read: no write channels at all. A word is its own address, inverted.
module rom_lite (
    input  wire        ACLK,
    input  wire        ARESETn,
    input  wire [31:0] S_AXI_ARADDR,
    input  wire        S_AXI_ARVALID,
    output wire        S_AXI_ARREADY,
    output reg  [31:0] S_AXI_RDATA,
    output wire [1:0]  S_AXI_RRESP,
    output reg         S_AXI_RVALID,
    input  wire        S_AXI_RREADY
);
    assign S_AXI_RRESP   = 2'b00;
    assign S_AXI_ARREADY = ~S_AXI_RVALID;
    always @(posedge ACLK)
        if (!ARESETn) S_AXI_RVALID <= 1'b0;
        else if (S_AXI_ARVALID & S_AXI_ARREADY) begin
            S_AXI_RVALID <= 1'b1;
            S_AXI_RDATA <= ~S_AXI_ARADDR;
        end else if (S_AXI_RREADY) S_AXI_RVALID <= 1'b0;
endmodule

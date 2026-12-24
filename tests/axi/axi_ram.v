// A memory on AXI4: bursts of every kind, IDs given back, reset while high.
module axi_ram #(
    parameter C_S_AXI_ID_WIDTH   = 2,
    parameter C_S_AXI_ADDR_WIDTH = 12
) (
    input  wire                          S_AXI_ACLK,
    input  wire                          ARESET,
    input  wire [C_S_AXI_ID_WIDTH-1:0]   S_AXI_AWID,
    input  wire [C_S_AXI_ADDR_WIDTH-1:0] S_AXI_AWADDR,
    input  wire [7:0]                    S_AXI_AWLEN,
    input  wire [2:0]                    S_AXI_AWSIZE,
    input  wire [1:0]                    S_AXI_AWBURST,
    input  wire                          S_AXI_AWLOCK,
    input  wire                          S_AXI_AWVALID,
    output wire                          S_AXI_AWREADY,
    input  wire [31:0]                   S_AXI_WDATA,
    input  wire [3:0]                    S_AXI_WSTRB,
    input  wire                          S_AXI_WLAST,
    input  wire                          S_AXI_WVALID,
    output wire                          S_AXI_WREADY,
    output wire [C_S_AXI_ID_WIDTH-1:0]   S_AXI_BID,
    output wire [1:0]                    S_AXI_BRESP,
    output reg                           S_AXI_BVALID,
    input  wire                          S_AXI_BREADY,
    input  wire [C_S_AXI_ID_WIDTH-1:0]   S_AXI_ARID,
    input  wire [C_S_AXI_ADDR_WIDTH-1:0] S_AXI_ARADDR,
    input  wire [7:0]                    S_AXI_ARLEN,
    input  wire [2:0]                    S_AXI_ARSIZE,
    input  wire [1:0]                    S_AXI_ARBURST,
    input  wire                          S_AXI_ARVALID,
    output wire                          S_AXI_ARREADY,
    output wire [C_S_AXI_ID_WIDTH-1:0]   S_AXI_RID,
    output wire [31:0]                   S_AXI_RDATA,
    output wire [1:0]                    S_AXI_RRESP,
    output wire                          S_AXI_RLAST,
    output wire                          S_AXI_RVALID,
    input  wire                          S_AXI_RREADY
);
    localparam A = C_S_AXI_ADDR_WIDTH;
    reg [31:0] mem [0:(1<<(A-2))-1];
    reg [C_S_AXI_ID_WIDTH-1:0] wid, rid;
    reg [A-1:0] wa, ra;
    reg [7:0]   wl, rl, rn;
    reg [2:0]   wz, rz;
    reg [1:0]   wb, rb;
    reg         w_on, r_on;
    reg [3:0]   slow;
    integer     k;
    function [A-1:0] step(input [A-1:0] a, input [7:0] len, input [2:0] size, input [1:0] burst);
        reg [A-1:0] low, up;
        begin
            up  = ((a >> size) + 1'b1) << size;
            low = (({{A-8{1'b0}}, len} + 1'b1) << size) - 1'b1;
            step = burst == 2'd0 ? a : burst == 2'd2 ? ((a & ~low) | (up & low)) : up;
        end
    endfunction
    assign S_AXI_AWREADY = ~w_on & ~S_AXI_BVALID;
    assign S_AXI_WREADY  = w_on & slow[0];
    assign S_AXI_BID     = wid;
    assign S_AXI_BRESP   = 2'b00;
    assign S_AXI_ARREADY = ~r_on;
    assign S_AXI_RID     = rid;
    assign S_AXI_RVALID  = r_on;
    assign S_AXI_RLAST   = rn == 8'd0;
    assign S_AXI_RRESP   = 2'b00;
    assign S_AXI_RDATA   = mem[ra[A-1:2]];
    always @(posedge S_AXI_ACLK) begin
        slow <= ARESET ? 4'b1001 : {slow[2:0], slow[3] ^ slow[2]};
        if (S_AXI_AWVALID & S_AXI_AWREADY) begin
            wid <= S_AXI_AWID; wa <= S_AXI_AWADDR; wl <= S_AXI_AWLEN; wz <= S_AXI_AWSIZE; wb <= S_AXI_AWBURST;
        end
        if (S_AXI_WVALID & S_AXI_WREADY) begin
            for (k = 0; k < 4; k = k + 1)
                if (S_AXI_WSTRB[k]) mem[wa[A-1:2]][k*8 +: 8] <= S_AXI_WDATA[k*8 +: 8];
            wa <= step(wa, wl, wz, wb);
        end
        if (S_AXI_ARVALID & S_AXI_ARREADY) begin
            rid <= S_AXI_ARID; ra <= S_AXI_ARADDR; rl <= S_AXI_ARLEN; rn <= S_AXI_ARLEN; rz <= S_AXI_ARSIZE; rb <= S_AXI_ARBURST;
        end else if (S_AXI_RVALID & S_AXI_RREADY) begin
            ra <= step(ra, rl, rz, rb);
            rn <= rn - 8'd1;
        end
        if (ARESET) begin
            w_on <= 1'b0; r_on <= 1'b0; S_AXI_BVALID <= 1'b0;
        end else begin
            if (S_AXI_AWVALID & S_AXI_AWREADY) w_on <= 1'b1;
            else if (S_AXI_WVALID & S_AXI_WREADY & S_AXI_WLAST) begin
                w_on <= 1'b0; S_AXI_BVALID <= 1'b1;
            end
            if (S_AXI_BVALID & S_AXI_BREADY) S_AXI_BVALID <= 1'b0;
            if (S_AXI_ARVALID & S_AXI_ARREADY) r_on <= 1'b1;
            else if (S_AXI_RVALID & S_AXI_RREADY & S_AXI_RLAST) r_on <= 1'b0;
        end
    end
endmodule


// A slave with no bursts behind the crossbar: a burst done a beat at a time,
// its answers' worst given for a write's.
module SYS_axi_lite_slave #(
    parameter AW = 32,
    parameter DW = 32
) (
    input  wire            aclk,
    input  wire            aresetn,

    input  wire            s_awvalid,
    output wire            s_awready,
    input  wire [AW-1:0]   s_awaddr,
    input  wire [7:0]      s_awlen,
    input  wire [2:0]      s_awsize,
    input  wire [1:0]      s_awburst,
    input  wire [2:0]      s_awprot,
    input  wire            s_wvalid,
    output wire            s_wready,
    input  wire [DW-1:0]   s_wdata,
    input  wire [DW/8-1:0] s_wstrb,
    input  wire            s_wlast,
    output wire            s_bvalid,
    input  wire            s_bready,
    output wire [1:0]      s_bresp,
    input  wire            s_arvalid,
    output wire            s_arready,
    input  wire [AW-1:0]   s_araddr,
    input  wire [7:0]      s_arlen,
    input  wire [2:0]      s_arsize,
    input  wire [1:0]      s_arburst,
    input  wire [2:0]      s_arprot,
    output wire            s_rvalid,
    input  wire            s_rready,
    output wire [DW-1:0]   s_rdata,
    output wire [1:0]      s_rresp,
    output wire            s_rlast,

    output wire            m_awvalid,
    input  wire            m_awready,
    output wire [AW-1:0]   m_awaddr,
    output wire [2:0]      m_awprot,
    output wire            m_wvalid,
    input  wire            m_wready,
    output wire [DW-1:0]   m_wdata,
    output wire [DW/8-1:0] m_wstrb,
    input  wire            m_bvalid,
    output wire            m_bready,
    input  wire [1:0]      m_bresp,
    output wire            m_arvalid,
    input  wire            m_arready,
    output wire [AW-1:0]   m_araddr,
    output wire [2:0]      m_arprot,
    input  wire            m_rvalid,
    output wire            m_rready,
    input  wire [DW-1:0]   m_rdata,
    input  wire [1:0]      m_rresp
);
    // The address of the beat after one: the same (FIXED), or the next whole
    // one (INCR), come round at the burst's end (WRAP).
    function [AW-1:0] round;  // (the bits of an address in what a wrapping burst goes round)
        input [7:0] len;
        input [2:0] size;
        round = (({{AW-8{1'b0}}, len} + {{AW-1{1'b0}}, 1'b1}) << size) - {{AW-1{1'b0}}, 1'b1};
    endfunction
    function [AW-1:0] next;
        input [AW-1:0] addr;
        input [2:0]    size;
        next = ((addr >> size) + {{AW-1{1'b0}}, 1'b1}) << size;
    endfunction
    function [AW-1:0] after;
        input [AW-1:0] addr;
        input [7:0]    len;
        input [2:0]    size;
        input [1:0]    burst;
        case (burst)
            2'b00:   after = addr;
            2'b10:   after = (addr & ~round(len, size)) | (next(addr, size) & round(len, size));
            default: after = next(addr, size);
        endcase
    endfunction

    // Writes.
    reg          w_busy, w_aw, w_w, w_end, w_b;  // a burst; its beat's address and data given; it the last; the answer
    reg [AW-1:0] w_addr;
    reg [7:0]    w_len;
    reg [2:0]    w_size, w_prot;
    reg [1:0]    w_burst, w_resp;
    assign s_awready = ~w_busy & ~w_b;
    assign m_awvalid = w_busy & ~w_aw;
    assign m_awaddr  = w_addr;
    assign m_awprot  = w_prot;
    assign m_wvalid  = w_busy & ~w_w & s_wvalid;
    assign m_wdata   = s_wdata;
    assign m_wstrb   = s_wstrb;
    assign s_wready  = w_busy & ~w_w & m_wready;
    assign m_bready  = w_aw & w_w;
    assign s_bvalid  = w_b;
    assign s_bresp   = w_resp;
    always @(posedge aclk) begin
        if (s_awvalid & s_awready) begin
            w_addr  <= s_awaddr;
            w_len   <= s_awlen;
            w_size  <= s_awsize;
            w_burst <= s_awburst;
            w_prot  <= s_awprot;
            w_resp  <= 2'b00;
        end else if (m_bvalid & m_bready) begin
            w_addr <= after(w_addr, w_len, w_size, w_burst);
            if (m_bresp > w_resp) w_resp <= m_bresp;
        end
        if (s_wvalid & s_wready) w_end <= s_wlast;
        if (!aresetn) begin
            w_busy <= 1'b0;
            w_aw   <= 1'b0;
            w_w    <= 1'b0;
            w_b    <= 1'b0;
        end else if (s_awvalid & s_awready) begin
            w_busy <= 1'b1;
        end else if (m_bvalid & m_bready) begin
            w_aw <= 1'b0;
            w_w  <= 1'b0;
            if (w_end) begin
                w_busy <= 1'b0;
                w_b    <= 1'b1;
            end
        end else begin
            if (m_awvalid & m_awready) w_aw <= 1'b1;
            if (m_wvalid & m_wready) w_w <= 1'b1;
            if (s_bvalid & s_bready) w_b <= 1'b0;
        end
    end

    // Reads.
    reg          r_busy, r_ar;
    reg [AW-1:0] r_addr;
    reg [7:0]    r_len, r_left;
    reg [2:0]    r_size, r_prot;
    reg [1:0]    r_burst;
    assign s_arready = ~r_busy;
    assign m_arvalid = r_busy & ~r_ar;
    assign m_araddr  = r_addr;
    assign m_arprot  = r_prot;
    assign m_rready  = r_ar & s_rready;
    assign s_rvalid  = r_ar & m_rvalid;
    assign s_rdata   = m_rdata;
    assign s_rresp   = m_rresp;
    assign s_rlast   = r_left == 8'd0;
    always @(posedge aclk) begin
        if (s_arvalid & s_arready) begin
            r_addr  <= s_araddr;
            r_len   <= s_arlen;
            r_left  <= s_arlen;
            r_size  <= s_arsize;
            r_burst <= s_arburst;
            r_prot  <= s_arprot;
        end else if (s_rvalid & s_rready) begin
            r_addr <= after(r_addr, r_len, r_size, r_burst);
            r_left <= r_left - 8'd1;
        end
        if (!aresetn) begin
            r_busy <= 1'b0;
            r_ar   <= 1'b0;
        end else if (s_arvalid & s_arready) begin
            r_busy <= 1'b1;
        end else if (s_rvalid & s_rready) begin
            r_ar <= 1'b0;
            if (s_rlast) r_busy <= 1'b0;
        end else if (m_arvalid & m_arready) begin
            r_ar <= 1'b1;
        end
    end
endmodule

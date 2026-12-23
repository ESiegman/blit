// Two timers on an AXI4-Lite bus, timer0 at 0x4000_0000 and timer1 at 0x4000_1000.
module timer_axil (
    input  logic        clk,
    input  logic        rst_n,
    input  logic        s_axi_awvalid,
    output logic        s_axi_awready,
    input  logic [31:0] s_axi_awaddr,
    input  logic        s_axi_wvalid,
    output logic        s_axi_wready,
    input  logic [31:0] s_axi_wdata,
    input  logic [3:0]  s_axi_wstrb,
    output logic        s_axi_bvalid,
    input  logic        s_axi_bready,
    output logic [1:0]  s_axi_bresp,
    input  logic        s_axi_arvalid,
    output logic        s_axi_arready,
    input  logic [31:0] s_axi_araddr,
    output logic        s_axi_rvalid,
    input  logic        s_axi_rready,
    output logic [31:0] s_axi_rdata,
    output logic [1:0]  s_axi_rresp,
    output logic [1:0]  irq
);
    wire write = s_axi_awvalid && s_axi_wvalid && !s_axi_bvalid;
    wire read = s_axi_arvalid && !s_axi_rvalid && !write;
    wire [31:0] addr = write ? s_axi_awaddr : s_axi_araddr;
    wire here = addr[31:13] == 19'(32'h4000_0000 >> 13);
    wire [31:0] rdata0, rdata1;

    assign s_axi_awready = write;
    assign s_axi_wready = write;
    assign s_axi_arready = read;

    timer u_timer0 (
        .clk(clk), .rst_n(rst_n), .we(write && here && !addr[12]), .be(s_axi_wstrb), .addr(addr[3:0]),
        .wdata(s_axi_wdata), .rdata(rdata0), .irq(irq[0])
    );
    timer u_timer1 (
        .clk(clk), .rst_n(rst_n), .we(write && here && addr[12]), .be(s_axi_wstrb), .addr(addr[3:0]),
        .wdata(s_axi_wdata), .rdata(rdata1), .irq(irq[1])
    );

    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            s_axi_bvalid <= 1'b0;
            s_axi_rvalid <= 1'b0;
            s_axi_bresp <= 2'b00;
            s_axi_rresp <= 2'b00;
            s_axi_rdata <= '0;
        end else begin
            if (s_axi_bready) s_axi_bvalid <= 1'b0;
            if (s_axi_rready) s_axi_rvalid <= 1'b0;
            if (write) begin
                s_axi_bvalid <= 1'b1;
                s_axi_bresp <= here ? 2'b00 : 2'b11;
            end
            if (read) begin
                s_axi_rvalid <= 1'b1;
                s_axi_rdata <= here ? (addr[12] ? rdata1 : rdata0) : '0;
                s_axi_rresp <= here ? 2'b00 : 2'b11;
            end
        end
    end
endmodule

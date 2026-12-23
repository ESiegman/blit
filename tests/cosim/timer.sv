// A timer behind three buses, for the co-simulation's tests: ctrl (0x0:
// en, irq_en), load (0x4), value (0x8, read only), status (0xc: done, write
// 1 to clear), scratch (0x10, a byte at a time). It counts down from load
// and interrupts at 0.
`timescale 1ns / 1ps
module timer_core (
    input  logic        clk, rst_n,
    input  logic        wr,
    input  logic [4:0]  waddr,
    input  logic [31:0] wdata,
    input  logic [3:0]  wstrb,
    input  logic [4:0]  raddr,
    output logic [31:0] rdata,
    output logic        irq
);
    logic        en, irq_en, done;
    logic [31:0] load, value, scratch;
    assign irq = done && irq_en;
    wire [2:0]   word = raddr[4:2];
    always_comb
        case (word)
            0: rdata = {30'b0, irq_en, en};
            1: rdata = load;
            2: rdata = value;
            3: rdata = {31'b0, done};
            4: rdata = scratch;
            default: rdata = 32'hdeadbeef;
        endcase
    always_ff @(posedge clk or negedge rst_n)
        if (!rst_n) begin
            {en, irq_en, done, load, value, scratch} <= '0;
        end else begin
            if (en) begin
                if (value == 0) begin
                    done <= 1;
                    en <= 0;
                end else value <= value - 1;
            end
            if (wr)
                case (waddr[4:2])
                    0: {irq_en, en} <= wdata[1:0];
                    1: begin load <= wdata; value <= wdata; end
                    3: if (wdata[0]) done <= 0;
                    4: for (int i = 0; i < 4; i++) if (wstrb[i]) scratch[8*i +: 8] <= wdata[8*i +: 8];
                    default: ;
                endcase
        end
endmodule

module timer_axi (
    input  logic        aclk, aresetn,
    input  logic [11:0] s_axi_awaddr,
    input  logic        s_axi_awvalid,
    output logic        s_axi_awready,
    input  logic [31:0] s_axi_wdata,
    input  logic [3:0]  s_axi_wstrb,
    input  logic        s_axi_wvalid,
    output logic        s_axi_wready,
    output logic [1:0]  s_axi_bresp,
    output logic        s_axi_bvalid,
    input  logic        s_axi_bready,
    input  logic [11:0] s_axi_araddr,
    input  logic        s_axi_arvalid,
    output logic        s_axi_arready,
    output logic [31:0] s_axi_rdata,
    output logic [1:0]  s_axi_rresp,
    output logic        s_axi_rvalid,
    input  logic        s_axi_rready,
    output logic        irq
);
    wire        wr = s_axi_awvalid && s_axi_wvalid && !s_axi_bvalid;
    wire        rd = s_axi_arvalid && !s_axi_rvalid;
    logic [31:0] rdata;
    assign s_axi_awready = wr, s_axi_wready = wr, s_axi_arready = rd;
    always_ff @(posedge aclk or negedge aresetn)
        if (!aresetn) begin
            {s_axi_bvalid, s_axi_rvalid, s_axi_bresp, s_axi_rresp, s_axi_rdata} <= '0;
        end else begin
            if (wr) begin s_axi_bvalid <= 1; s_axi_bresp <= s_axi_awaddr >= 12'h20 ? 2'b10 : 2'b00; end
            else if (s_axi_bready) s_axi_bvalid <= 0;
            if (rd) begin s_axi_rvalid <= 1; s_axi_rdata <= rdata; s_axi_rresp <= s_axi_araddr >= 12'h20 ? 2'b10 : 2'b00; end
            else if (s_axi_rready) s_axi_rvalid <= 0;
        end
    timer_core core (.clk(aclk), .rst_n(aresetn), .wr(wr && s_axi_awaddr < 12'h20), .waddr(s_axi_awaddr[4:0]), .wdata(s_axi_wdata), .wstrb(s_axi_wstrb),
                     .raddr(s_axi_araddr[4:0]), .rdata, .irq);
endmodule

module timer_wb (
    input  logic        clk_i, rst_i,
    input  logic        wb_cyc_i, wb_stb_i, wb_we_i,
    input  logic [11:0] wb_adr_i,
    input  logic [3:0]  wb_sel_i,
    input  logic [31:0] wb_dat_i,
    output logic [31:0] wb_dat_o,
    output logic        wb_ack_o, wb_err_o,
    output logic        irq_o
);
    wire         go = wb_cyc_i && wb_stb_i && !wb_ack_o && !wb_err_o;
    wire         mine = wb_adr_i < 12'h20;
    logic [31:0] rdata;
    always_ff @(posedge clk_i) begin
        wb_ack_o <= !rst_i && go && mine;
        wb_err_o <= !rst_i && go && !mine;
        if (go) wb_dat_o <= rdata;
    end
    timer_core core (.clk(clk_i), .rst_n(!rst_i), .wr(go && wb_we_i && mine), .waddr(wb_adr_i[4:0]), .wdata(wb_dat_i), .wstrb(wb_sel_i),
                     .raddr(wb_adr_i[4:0]), .rdata, .irq(irq_o));
endmodule

module timer_apb (
    input  logic        pclk, presetn,
    input  logic        psel, penable, pwrite,
    input  logic [11:0] paddr,
    input  logic [3:0]  pstrb,
    input  logic [31:0] pwdata,
    output logic [31:0] prdata,
    output logic        pready, pslverr,
    output logic        irq
);
    wire mine = paddr < 12'h20;
    assign pready = 1, pslverr = psel && penable && !mine;
    timer_core core (.clk(pclk), .rst_n(presetn), .wr(psel && penable && pwrite && mine), .waddr(paddr[4:0]), .wdata(pwdata), .wstrb(pstrb),
                     .raddr(paddr[4:0]), .rdata(prdata), .irq);
endmodule

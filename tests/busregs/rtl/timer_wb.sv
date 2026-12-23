// The timer on a Wishbone bus (B4, classic cycles), addressed by word.
module timer_wb (
    input  logic        clk_i,
    input  logic        rst_i,
    input  logic        wb_cyc_i,
    input  logic        wb_stb_i,
    input  logic        wb_we_i,
    input  logic [3:0]  wb_sel_i,
    input  logic [1:0]  wb_adr_i,
    input  logic [31:0] wb_dat_i,
    output logic [31:0] wb_dat_o,
    output logic        wb_ack_o,
    output logic        irq_o
);
    logic [31:0] rdata;
    wire request = wb_cyc_i && wb_stb_i && !wb_ack_o;

    timer u_timer (
        .clk(clk_i), .rst_n(!rst_i),
        .we(request && wb_we_i),
        .be(wb_sel_i),
        .addr({wb_adr_i, 2'b00}),
        .wdata(wb_dat_i),
        .rdata(rdata),
        .irq(irq_o)
    );

    always_ff @(posedge clk_i) begin
        wb_ack_o <= request && !rst_i;
        wb_dat_o <= rdata;
    end
endmodule

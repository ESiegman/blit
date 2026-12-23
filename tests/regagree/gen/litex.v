// Two banks of the registers LiteX makes for a SoC (its CSR bus in front of
// them), as its Verilog has them, the rest of the SoC left out.
module litex_soc(
    input  wire        sys_clk,
    input  wire        sys_rst,
    input  wire [13:0] interface1_adr,
    input  wire        interface1_re,
    input  wire        interface1_we,
    input  wire [31:0] interface1_dat_w,
    output wire [31:0] interface1_dat_r,
    input  wire        bus_error,
    output wire  [7:0] user_led
);

reg    [31:0] bus_errors = 32'd0;
wire   [31:0] bus_errors_status;
reg     [7:0] leds_storage = 8'd0;
reg           leds_wr_stb = 1'd0;
reg    [31:0] scratch_storage = 32'd305419896;
reg           scratch_wr_stb = 1'd0;
wire   [13:0] csr_interconnect_adr;
wire   [31:0] csr_interconnect_dat_r;
wire   [31:0] csr_interconnect_dat_w;
wire          csr_interconnect_re;
wire          csr_interconnect_we;
wire   [31:0] csr_bankarray_csrbank0_bus_errors_r;
reg           csr_bankarray_csrbank0_bus_errors_re = 1'd0;
wire   [31:0] csr_bankarray_csrbank0_bus_errors_w;
reg           csr_bankarray_csrbank0_bus_errors_we = 1'd0;
wire   [31:0] csr_bankarray_csrbank0_scratch_r;
reg           csr_bankarray_csrbank0_scratch_re = 1'd0;
wire   [31:0] csr_bankarray_csrbank0_scratch_w;
reg           csr_bankarray_csrbank0_scratch_we = 1'd0;
wire          csr_bankarray_csrbank0_sel;
wire    [7:0] csr_bankarray_csrbank1_out_r;
reg           csr_bankarray_csrbank1_out_re = 1'd0;
wire    [7:0] csr_bankarray_csrbank1_out_w;
reg           csr_bankarray_csrbank1_out_we = 1'd0;
wire          csr_bankarray_csrbank1_sel;
wire   [13:0] csr_bankarray_interface0_bank_bus_adr;
reg    [31:0] csr_bankarray_interface0_bank_bus_dat_r = 32'd0;
wire   [31:0] csr_bankarray_interface0_bank_bus_dat_w;
wire          csr_bankarray_interface0_bank_bus_re;
wire          csr_bankarray_interface0_bank_bus_we;
wire   [13:0] csr_bankarray_interface1_bank_bus_adr;
reg    [31:0] csr_bankarray_interface1_bank_bus_dat_r = 32'd0;
wire   [31:0] csr_bankarray_interface1_bank_bus_dat_w;
wire          csr_bankarray_interface1_bank_bus_re;
wire          csr_bankarray_interface1_bank_bus_we;

assign user_led = leds_storage;
assign bus_errors_status = bus_errors;
assign csr_interconnect_adr = interface1_adr;
assign csr_interconnect_re = interface1_re;
assign csr_interconnect_we = interface1_we;
assign csr_interconnect_dat_w = interface1_dat_w;
assign interface1_dat_r = csr_interconnect_dat_r;
assign csr_bankarray_csrbank0_sel = (csr_bankarray_interface0_bank_bus_adr[13:9] == 1'd0);
assign csr_bankarray_csrbank0_scratch_r = csr_bankarray_interface0_bank_bus_dat_w;
always @(*) begin
    csr_bankarray_csrbank0_scratch_re = 1'd0;
    csr_bankarray_csrbank0_scratch_we = 1'd0;
    if ((csr_bankarray_csrbank0_sel & (csr_bankarray_interface0_bank_bus_adr[8:0] == 1'd1))) begin
        csr_bankarray_csrbank0_scratch_re = csr_bankarray_interface0_bank_bus_we;
        csr_bankarray_csrbank0_scratch_we = csr_bankarray_interface0_bank_bus_re;
    end
end
assign csr_bankarray_csrbank0_bus_errors_r = csr_bankarray_interface0_bank_bus_dat_w;
always @(*) begin
    csr_bankarray_csrbank0_bus_errors_re = 1'd0;
    csr_bankarray_csrbank0_bus_errors_we = 1'd0;
    if ((csr_bankarray_csrbank0_sel & (csr_bankarray_interface0_bank_bus_adr[8:0] == 2'd2))) begin
        csr_bankarray_csrbank0_bus_errors_re = csr_bankarray_interface0_bank_bus_we;
        csr_bankarray_csrbank0_bus_errors_we = csr_bankarray_interface0_bank_bus_re;
    end
end
assign csr_bankarray_csrbank0_scratch_w = scratch_storage;
assign csr_bankarray_csrbank0_bus_errors_w = bus_errors_status;
assign csr_bankarray_csrbank1_sel = (csr_bankarray_interface1_bank_bus_adr[13:9] == 2'd2);
assign csr_bankarray_csrbank1_out_r = csr_bankarray_interface1_bank_bus_dat_w[7:0];
always @(*) begin
    csr_bankarray_csrbank1_out_re = 1'd0;
    csr_bankarray_csrbank1_out_we = 1'd0;
    if ((csr_bankarray_csrbank1_sel & (csr_bankarray_interface1_bank_bus_adr[8:0] == 1'd0))) begin
        csr_bankarray_csrbank1_out_re = csr_bankarray_interface1_bank_bus_we;
        csr_bankarray_csrbank1_out_we = csr_bankarray_interface1_bank_bus_re;
    end
end
assign csr_bankarray_csrbank1_out_w = leds_storage;
assign csr_bankarray_interface0_bank_bus_adr = csr_interconnect_adr;
assign csr_bankarray_interface1_bank_bus_adr = csr_interconnect_adr;
assign csr_bankarray_interface0_bank_bus_re = csr_interconnect_re;
assign csr_bankarray_interface1_bank_bus_re = csr_interconnect_re;
assign csr_bankarray_interface0_bank_bus_we = csr_interconnect_we;
assign csr_bankarray_interface1_bank_bus_we = csr_interconnect_we;
assign csr_bankarray_interface0_bank_bus_dat_w = csr_interconnect_dat_w;
assign csr_bankarray_interface1_bank_bus_dat_w = csr_interconnect_dat_w;
assign csr_interconnect_dat_r = (csr_bankarray_interface0_bank_bus_dat_r | csr_bankarray_interface1_bank_bus_dat_r);

always @(posedge sys_clk) begin
    if ((bus_errors != 32'd4294967295)) begin
        if (bus_error) begin
            bus_errors <= (bus_errors + 1'd1);
        end
    end
    csr_bankarray_interface0_bank_bus_dat_r <= 1'd0;
    if (csr_bankarray_csrbank0_sel) begin
        case (csr_bankarray_interface0_bank_bus_adr[8:0])
            1'd1: begin
                csr_bankarray_interface0_bank_bus_dat_r <= csr_bankarray_csrbank0_scratch_w;
            end
            2'd2: begin
                csr_bankarray_interface0_bank_bus_dat_r <= csr_bankarray_csrbank0_bus_errors_w;
            end
        endcase
    end
    if (csr_bankarray_csrbank0_scratch_re) begin
        scratch_storage <= csr_bankarray_csrbank0_scratch_r;
    end
    scratch_wr_stb <= csr_bankarray_csrbank0_scratch_re;
    csr_bankarray_interface1_bank_bus_dat_r <= 1'd0;
    if (csr_bankarray_csrbank1_sel) begin
        case (csr_bankarray_interface1_bank_bus_adr[8:0])
            1'd0: begin
                csr_bankarray_interface1_bank_bus_dat_r <= csr_bankarray_csrbank1_out_w;
            end
        endcase
    end
    if (csr_bankarray_csrbank1_out_re) begin
        leds_storage <= csr_bankarray_csrbank1_out_r;
    end
    leds_wr_stb <= csr_bankarray_csrbank1_out_re;
    if (sys_rst) begin
        scratch_storage <= 32'd305419896;
        scratch_wr_stb <= 1'd0;
        bus_errors <= 32'd0;
        leds_storage <= 8'd0;
        leds_wr_stb <= 1'd0;
        csr_bankarray_interface0_bank_bus_dat_r <= 32'd0;
        csr_bankarray_interface1_bank_bus_dat_r <= 32'd0;
    end
end

endmodule

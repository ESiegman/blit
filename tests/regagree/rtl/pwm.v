// The PWM channel of pwm.rdl behind AXI4-Lite, in Verilog, the way a
// vendor's template has it: a word's number decoded, byte strobes in a loop.
module pwm #(
    parameter integer C_S_AXI_DATA_WIDTH = 32,
    parameter integer C_S_AXI_ADDR_WIDTH = 6
) (
    input  wire                              S_AXI_ACLK,
    input  wire                              S_AXI_ARESETN,
    input  wire [C_S_AXI_ADDR_WIDTH-1:0]     S_AXI_AWADDR,
    input  wire                              S_AXI_AWVALID,
    output wire                              S_AXI_AWREADY,
    input  wire [C_S_AXI_DATA_WIDTH-1:0]     S_AXI_WDATA,
    input  wire [(C_S_AXI_DATA_WIDTH/8)-1:0] S_AXI_WSTRB,
    input  wire                              S_AXI_WVALID,
    output wire                              S_AXI_WREADY,
    output wire [1:0]                        S_AXI_BRESP,
    output wire                              S_AXI_BVALID,
    input  wire                              S_AXI_BREADY,
    input  wire [C_S_AXI_ADDR_WIDTH-1:0]     S_AXI_ARADDR,
    input  wire                              S_AXI_ARVALID,
    output wire                              S_AXI_ARREADY,
    output wire [C_S_AXI_DATA_WIDTH-1:0]     S_AXI_RDATA,
    output wire [1:0]                        S_AXI_RRESP,
    output wire                              S_AXI_RVALID,
    input  wire                              S_AXI_RREADY,
    output wire                              pwm_o,
    output wire                              irq_o
);
    localparam integer ADDR_LSB = (C_S_AXI_DATA_WIDTH/32) + 1;
    localparam integer OPT_MEM_ADDR_BITS = 3;
    localparam [31:0] ID = 32'h50574d31;

    reg [C_S_AXI_ADDR_WIDTH-1:0] axi_awaddr;
    reg                          axi_awready;
    reg                          axi_wready;
    reg                          axi_bvalid;
    reg [C_S_AXI_ADDR_WIDTH-1:0] axi_araddr;
    reg                          axi_arready;
    reg [C_S_AXI_DATA_WIDTH-1:0] axi_rdata;
    reg                          axi_rvalid;
    reg                          aw_en;

    reg        ctrl_en, ctrl_invert;
    reg [7:0]  ctrl_div;
    reg [15:0] period_reg;
    reg [15:0] duty_reg;
    reg [15:0] count_reg;
    reg [1:0]  status_reg;
    reg [1:0]  irq_set_reg;
    reg [7:0]  trigger_reg;
    reg [7:0]  periods_reg;
    reg [7:0]  prescale;
    integer    byte_index;

    assign S_AXI_AWREADY = axi_awready;
    assign S_AXI_WREADY  = axi_wready;
    assign S_AXI_BRESP   = 2'b00;
    assign S_AXI_BVALID  = axi_bvalid;
    assign S_AXI_ARREADY = axi_arready;
    assign S_AXI_RDATA   = axi_rdata;
    assign S_AXI_RRESP   = 2'b00;
    assign S_AXI_RVALID  = axi_rvalid;

    always @(posedge S_AXI_ACLK) begin
        if (S_AXI_ARESETN == 1'b0) begin
            axi_awready <= 1'b0;
            axi_awaddr  <= 0;
            aw_en       <= 1'b1;
            axi_wready  <= 1'b0;
            axi_bvalid  <= 1'b0;
        end else begin
            if (~axi_awready && S_AXI_AWVALID && S_AXI_WVALID && aw_en) begin
                axi_awready <= 1'b1;
                axi_awaddr  <= S_AXI_AWADDR;
                aw_en       <= 1'b0;
            end else begin
                axi_awready <= 1'b0;
                if (S_AXI_BREADY && axi_bvalid) aw_en <= 1'b1;
            end
            axi_wready <= ~axi_wready && S_AXI_WVALID && S_AXI_AWVALID && aw_en;
            if (axi_awready && S_AXI_AWVALID && ~axi_bvalid && axi_wready && S_AXI_WVALID) axi_bvalid <= 1'b1;
            else if (S_AXI_BREADY && axi_bvalid) axi_bvalid <= 1'b0;
        end
    end

    wire slv_reg_wren = axi_wready && S_AXI_WVALID && axi_awready && S_AXI_AWVALID;
    wire slv_reg_rden = axi_arready & S_AXI_ARVALID & ~axi_rvalid;
    wire tick         = ctrl_en && prescale == ctrl_div;
    wire wrap         = tick && count_reg >= period_reg - 1;

    always @(posedge S_AXI_ACLK) begin
        if (S_AXI_ARESETN == 1'b0) begin
            ctrl_en     <= 1'b0;
            ctrl_invert <= 1'b0;
            ctrl_div    <= 8'h10;
            period_reg  <= 16'd1000;
            duty_reg    <= 16'd500;
            count_reg   <= 16'd0;
            status_reg  <= 2'b00;
            irq_set_reg <= 2'b00;
            trigger_reg <= 8'd0;
            periods_reg <= 8'd0;
            prescale    <= 8'd0;
        end else begin
            prescale <= !ctrl_en || tick ? 8'd0 : prescale + 8'd1;
            if (tick) count_reg <= wrap ? 16'd0 : count_reg + 16'd1;
            if (slv_reg_wren) begin
                case (axi_awaddr[ADDR_LSB+OPT_MEM_ADDR_BITS:ADDR_LSB])
                    4'h0: begin
                        if (S_AXI_WSTRB[0]) {ctrl_invert, ctrl_en} <= S_AXI_WDATA[1:0];
                        if (S_AXI_WSTRB[1]) ctrl_div <= S_AXI_WDATA[15:8];
                    end
                    4'h1:
                        for (byte_index = 0; byte_index <= 1; byte_index = byte_index+1)
                            if (S_AXI_WSTRB[byte_index] == 1) period_reg[(byte_index*8) +: 8] <= S_AXI_WDATA[(byte_index*8) +: 8];
                    4'h2:
                        for (byte_index = 0; byte_index <= 1; byte_index = byte_index+1)
                            if (S_AXI_WSTRB[byte_index] == 1) duty_reg[(byte_index*8) +: 8] <= S_AXI_WDATA[(byte_index*8) +: 8];
                    4'h4: if (S_AXI_WSTRB[0]) status_reg <= status_reg & ~S_AXI_WDATA[1:0];
                    4'h5: if (S_AXI_WSTRB[0]) irq_set_reg <= irq_set_reg | S_AXI_WDATA[1:0];
                    4'h6: if (S_AXI_WSTRB[0]) begin
                        trigger_reg <= S_AXI_WDATA[7:0];
                        count_reg   <= 16'd0;
                    end
                    default: ;
                endcase
            end
            if (wrap) status_reg[0] <= 1'b1;
            if (tick && duty_reg > period_reg) status_reg[1] <= 1'b1;
            if (slv_reg_rden && axi_araddr[ADDR_LSB+OPT_MEM_ADDR_BITS:ADDR_LSB] == 4'h7) periods_reg <= {7'd0, wrap};
            else if (wrap && periods_reg != 8'hff) periods_reg <= periods_reg + 8'd1;
        end
    end

    always @(posedge S_AXI_ACLK) begin
        if (S_AXI_ARESETN == 1'b0) begin
            axi_arready <= 1'b0;
            axi_araddr  <= 0;
            axi_rvalid  <= 1'b0;
            axi_rdata   <= 0;
        end else begin
            if (~axi_arready && S_AXI_ARVALID) begin
                axi_arready <= 1'b1;
                axi_araddr  <= S_AXI_ARADDR;
            end else axi_arready <= 1'b0;
            if (axi_arready && S_AXI_ARVALID && ~axi_rvalid) axi_rvalid <= 1'b1;
            else if (axi_rvalid && S_AXI_RREADY) axi_rvalid <= 1'b0;
            if (slv_reg_rden) axi_rdata <= reg_data_out;
        end
    end

    reg [C_S_AXI_DATA_WIDTH-1:0] reg_data_out;
    always @(*) begin
        case (axi_araddr[ADDR_LSB+OPT_MEM_ADDR_BITS:ADDR_LSB])
            4'h0: reg_data_out = {16'd0, ctrl_div, 6'd0, ctrl_invert, ctrl_en};
            4'h1: reg_data_out = {16'd0, period_reg};
            4'h2: reg_data_out = {16'd0, duty_reg};
            4'h3: reg_data_out = {16'd0, count_reg};
            4'h4: reg_data_out = {30'd0, status_reg};
            4'h5: reg_data_out = {30'd0, irq_set_reg};
            4'h7: reg_data_out = {24'd0, periods_reg};
            4'h8: reg_data_out = ID;
            default: reg_data_out = 0;
        endcase
    end

    assign pwm_o = (count_reg < duty_reg && ctrl_en) ^ ctrl_invert;
    assign irq_o = |(status_reg & irq_set_reg);
endmodule

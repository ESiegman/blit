// A test picture as a stream: 64 words, 0x5a000000 and up, once `go` is up.
module pattern (
    input  wire        clk,
    input  wire        rst,
    input  wire        go,
    output wire        pixels_tvalid,
    input  wire        pixels_tready,
    output wire [31:0] pixels_tdata,
    output wire        pixels_tlast
);
    reg [6:0] n;
    assign pixels_tvalid = go & ~n[6];
    assign pixels_tdata  = {8'h5a, 17'd0, n};
    assign pixels_tlast  = n == 7'd63;
    always @(posedge clk)
        if (rst) n <= 7'd0;
        else if (pixels_tvalid & pixels_tready) n <= n + 7'd1;
endmodule

// The stream written to 0x8000f000 on, sixteen words a burst. A master that
// only writes, and says no more of AXI4 than it must.
module stream_writer (
    input  wire        aclk,
    input  wire        aresetn,
    input  wire [31:0] s_axis_tdata,
    input  wire        s_axis_tvalid,
    input  wire        s_axis_tlast,
    output wire        s_axis_tready,
    output wire [31:0] m_axi_awaddr,
    output wire [7:0]  m_axi_awlen,
    output wire        m_axi_awvalid,
    input  wire        m_axi_awready,
    output wire [31:0] m_axi_wdata,
    output wire        m_axi_wvalid,
    output wire        m_axi_wlast,
    input  wire        m_axi_wready,
    input  wire        m_axi_bvalid,
    output wire        m_axi_bready,
    output wire        busy
);
    reg       asked, sent, done;
    reg [3:0] beat;
    reg [7:0] burst;
    assign m_axi_awaddr  = 32'h8000_f000 + {18'd0, burst, 6'd0};
    assign m_axi_awlen   = 8'd15;
    assign m_axi_awvalid = s_axis_tvalid & ~asked & ~done;
    assign m_axi_wdata   = s_axis_tdata;
    assign m_axi_wvalid  = s_axis_tvalid & asked & ~sent;
    assign m_axi_wlast   = &beat;
    assign s_axis_tready = m_axi_wready & asked & ~sent;
    assign m_axi_bready  = sent;
    assign busy          = ~done;
    always @(posedge aclk)
        if (!aresetn) begin
            asked <= 1'b0; sent <= 1'b0; done <= 1'b0; beat <= 4'd0; burst <= 8'd0;
        end else begin
            if (m_axi_awvalid & m_axi_awready) asked <= 1'b1;
            if (m_axi_wvalid & m_axi_wready) begin
                beat <= beat + 4'd1;
                if (m_axi_wlast) sent <= 1'b1;
                if (s_axis_tlast) done <= 1'b1;
            end
            if (m_axi_bvalid & m_axi_bready) begin
                asked <= 1'b0; sent <= 1'b0; burst <= burst + 8'd1;
            end
        end
endmodule

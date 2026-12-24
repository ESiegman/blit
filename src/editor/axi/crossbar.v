
// The crossbar: each master's writes and reads to the slave that has their
// address. A master has one write and one read under way at a time; masters
// at different slaves do not wait for each other, and at the same slave they
// take turns. An address no slave has (or one this master is not wired to)
// is answered DECERR here. Bursts pass whole; IDs stay on the masters' side.
module SYS_axi_crossbar #(
    parameter M  = 1,                       // masters
    parameter S  = 1,                       // slaves
    parameter AW = 32,                      // an address's bits
    parameter DW = 32,                      // the data's
    parameter IW = 3,                       // what else goes with an address (prot, size...)
    parameter [S*AW-1:0] BASE = {S*AW{1'b0}},  // each slave's address,
    parameter [S*AW-1:0] MASK = {S*AW{1'b0}},  // and the address bits that choose it
    parameter [M*S-1:0]  WRITES = {M*S{1'b1}},  // which slaves each master writes,
    parameter [M*S-1:0]  READS  = {M*S{1'b1}}   // and reads
) (
    input  wire              aclk,
    input  wire              aresetn,

    input  wire [M-1:0]      m_awvalid,
    output wire [M-1:0]      m_awready,
    input  wire [M*AW-1:0]   m_awaddr,
    input  wire [M*8-1:0]    m_awlen,
    input  wire [M*IW-1:0]   m_awinfo,
    input  wire [M-1:0]      m_wvalid,
    output wire [M-1:0]      m_wready,
    input  wire [M*DW-1:0]   m_wdata,
    input  wire [M*DW/8-1:0] m_wstrb,
    input  wire [M-1:0]      m_wlast,
    output wire [M-1:0]      m_bvalid,
    input  wire [M-1:0]      m_bready,
    output wire [M*2-1:0]    m_bresp,
    input  wire [M-1:0]      m_arvalid,
    output wire [M-1:0]      m_arready,
    input  wire [M*AW-1:0]   m_araddr,
    input  wire [M*8-1:0]    m_arlen,
    input  wire [M*IW-1:0]   m_arinfo,
    output wire [M-1:0]      m_rvalid,
    input  wire [M-1:0]      m_rready,
    output wire [M*DW-1:0]   m_rdata,
    output wire [M*2-1:0]    m_rresp,
    output wire [M-1:0]      m_rlast,

    output wire [S-1:0]      s_awvalid,
    input  wire [S-1:0]      s_awready,
    output wire [S*AW-1:0]   s_awaddr,
    output wire [S*8-1:0]    s_awlen,
    output wire [S*IW-1:0]   s_awinfo,
    output wire [S-1:0]      s_wvalid,
    input  wire [S-1:0]      s_wready,
    output wire [S*DW-1:0]   s_wdata,
    output wire [S*DW/8-1:0] s_wstrb,
    output wire [S-1:0]      s_wlast,
    input  wire [S-1:0]      s_bvalid,
    output wire [S-1:0]      s_bready,
    input  wire [S*2-1:0]    s_bresp,
    output wire [S-1:0]      s_arvalid,
    input  wire [S-1:0]      s_arready,
    output wire [S*AW-1:0]   s_araddr,
    output wire [S*8-1:0]    s_arlen,
    output wire [S*IW-1:0]   s_arinfo,
    input  wire [S-1:0]      s_rvalid,
    output wire [S-1:0]      s_rready,
    input  wire [S*DW-1:0]   s_rdata,
    input  wire [S*2-1:0]    s_rresp,
    input  wire [S-1:0]      s_rlast
);
    localparam [M-1:0] LAST = {M{1'b1}} ^ ({M{1'b1}} >> 1);  // the last master's bit

    // The slave an address is of, a bit each (none: no slave's).
    function [S-1:0] slave_of;
        input [AW-1:0] addr;
        integer k;
        for (k = 0; k < S; k = k + 1) slave_of[k] = (addr & MASK[k*AW +: AW]) == BASE[k*AW +: AW];
    endfunction

    // The next of those asking after the one that had its turn last: of
    // both halves of `ask` twice over, the first from there on. (With no
    // variables of its own: Verilator 5.032 warns of those in a clocked block.)
    function [2*M-1:0] first_of;
        input [2*M-1:0] twice;
        input [M-1:0]   from;
        first_of = twice & ~(twice - {{M{1'b0}}, from});
    endfunction
    function [M-1:0] either_half;
        input [2*M-1:0] twice;
        either_half = twice[M-1:0] | twice[2*M-1:M];
    endfunction
    function [M-1:0] turn;
        input [M-1:0] ask;
        input [M-1:0] last;
        turn = either_half(first_of({ask, ask}, (last << 1) | (last >> (M - 1))));
    endfunction

    // A request held for each master, and the slave it is to.
    reg  [M*AW-1:0] aw_addr, ar_addr;
    reg  [M*8-1:0]  aw_len, ar_len;
    reg  [M*IW-1:0] aw_info, ar_info;
    reg  [M*S-1:0]  aw_to, ar_to;
    // What each slave answers each master with ([slave][master]).
    wire [S*M-1:0]  w_taken, b_there, r_there;
    wire [S*M-1:0]  aw_ask, ar_ask, w_own, r_own;

    genvar m, s;
    generate
        for (m = 0; m < M; m = m + 1) begin : g_master
            reg        aw_held, ar_held;  // a request, not yet answered
            reg        w_lost, b_lost;    // one to no slave: its data taken in, then its answer
            reg        r_lost;
            reg  [7:0] r_left;
            wire [S-1:0] aw_slave = slave_of(m_awaddr[m*AW +: AW]) & WRITES[m*S +: S];
            wire [S-1:0] ar_slave = slave_of(m_araddr[m*AW +: AW]) & READS[m*S +: S];
            wire [S-1:0] w_yes, b_yes, r_yes;
            for (s = 0; s < S; s = s + 1) begin : g_from
                assign w_yes[s] = w_taken[s*M + m];
                assign b_yes[s] = b_there[s*M + m];
                assign r_yes[s] = r_there[s*M + m];
                assign aw_ask[s*M + m] = aw_held & aw_to[m*S + s];
                assign ar_ask[s*M + m] = ar_held & ar_to[m*S + s];
            end

            reg [1:0]    bresp, rresp;
            reg [DW-1:0] rdata;
            reg          rlast;
            integer k;
            always @* begin
                bresp = {2{b_lost}};
                rresp = {2{r_lost}};
                rdata = {DW{1'b0}};
                rlast = r_lost & (r_left == 8'd0);
                for (k = 0; k < S; k = k + 1) begin
                    if (w_own[k*M + m]) bresp = bresp | s_bresp[k*2 +: 2];
                    if (r_own[k*M + m]) begin
                        rresp = rresp | s_rresp[k*2 +: 2];
                        rdata = rdata | s_rdata[k*DW +: DW];
                        rlast = rlast | s_rlast[k];
                    end
                end
            end
            assign m_awready[m]        = ~aw_held & ~w_lost & ~b_lost;
            assign m_wready[m]         = w_lost | (|w_yes);
            assign m_bvalid[m]         = b_lost | (|b_yes);
            assign m_bresp[m*2 +: 2]   = bresp;
            assign m_arready[m]        = ~ar_held & ~r_lost;
            assign m_rvalid[m]         = r_lost | (|r_yes);
            assign m_rdata[m*DW +: DW] = rdata;
            assign m_rresp[m*2 +: 2]   = rresp;
            assign m_rlast[m]          = rlast;

            always @(posedge aclk) begin
                if (m_awvalid[m] & m_awready[m]) begin
                    aw_addr[m*AW +: AW] <= m_awaddr[m*AW +: AW];
                    aw_len[m*8 +: 8]    <= m_awlen[m*8 +: 8];
                    aw_info[m*IW +: IW] <= m_awinfo[m*IW +: IW];
                    aw_to[m*S +: S]     <= aw_slave;
                end
                if (m_arvalid[m] & m_arready[m]) begin
                    ar_addr[m*AW +: AW] <= m_araddr[m*AW +: AW];
                    ar_len[m*8 +: 8]    <= m_arlen[m*8 +: 8];
                    ar_info[m*IW +: IW] <= m_arinfo[m*IW +: IW];
                    ar_to[m*S +: S]     <= ar_slave;
                    r_left              <= m_arlen[m*8 +: 8];
                end else if (r_lost & m_rready[m]) begin
                    r_left <= r_left - 8'd1;
                end
                if (!aresetn) begin
                    aw_held <= 1'b0;
                    w_lost  <= 1'b0;
                    b_lost  <= 1'b0;
                    ar_held <= 1'b0;
                    r_lost  <= 1'b0;
                end else begin
                    if (m_awvalid[m] & m_awready[m]) begin
                        aw_held <= |aw_slave;
                        w_lost  <= ~|aw_slave;
                    end else if (m_bvalid[m] & m_bready[m]) begin
                        aw_held <= 1'b0;
                        b_lost  <= 1'b0;
                    end else if (w_lost & m_wvalid[m] & m_wlast[m]) begin
                        w_lost <= 1'b0;
                        b_lost <= 1'b1;
                    end
                    if (m_arvalid[m] & m_arready[m]) begin
                        ar_held <= |ar_slave;
                        r_lost  <= ~|ar_slave;
                    end else if (m_rvalid[m] & m_rready[m] & m_rlast[m]) begin
                        ar_held <= 1'b0;
                        r_lost  <= 1'b0;
                    end
                end
            end
        end

        for (s = 0; s < S; s = s + 1) begin : g_slave
            // The master each way is with (none: free), and who was last.
            reg [M-1:0] w_of, w_last, r_of, r_last;
            reg         aw_done, w_done, ar_done;
            reg [AW-1:0]   awaddr, araddr;
            reg [7:0]      awlen, arlen;
            reg [IW-1:0]   awinfo, arinfo;
            reg [DW-1:0]   wdata;
            reg [DW/8-1:0] wstrb;
            reg            wlast;
            integer k;
            always @* begin
                awaddr = {AW{1'b0}};
                awlen  = 8'd0;
                awinfo = {IW{1'b0}};
                wdata  = {DW{1'b0}};
                wstrb  = {DW/8{1'b0}};
                wlast  = 1'b0;
                araddr = {AW{1'b0}};
                arlen  = 8'd0;
                arinfo = {IW{1'b0}};
                for (k = 0; k < M; k = k + 1) begin
                    if (w_of[k]) begin
                        awaddr = awaddr | aw_addr[k*AW +: AW];
                        awlen  = awlen  | aw_len[k*8 +: 8];
                        awinfo = awinfo | aw_info[k*IW +: IW];
                        wdata  = wdata  | m_wdata[k*DW +: DW];
                        wstrb  = wstrb  | m_wstrb[k*DW/8 +: DW/8];
                        wlast  = wlast  | m_wlast[k];
                    end
                    if (r_of[k]) begin
                        araddr = araddr | ar_addr[k*AW +: AW];
                        arlen  = arlen  | ar_len[k*8 +: 8];
                        arinfo = arinfo | ar_info[k*IW +: IW];
                    end
                end
            end
            assign s_awvalid[s]            = (|w_of) & ~aw_done;
            assign s_awaddr[s*AW +: AW]    = awaddr;
            assign s_awlen[s*8 +: 8]       = awlen;
            assign s_awinfo[s*IW +: IW]    = awinfo;
            assign s_wvalid[s]             = (|(w_of & m_wvalid)) & ~w_done;
            assign s_wdata[s*DW +: DW]     = wdata;
            assign s_wstrb[s*DW/8 +: DW/8] = wstrb;
            assign s_wlast[s]              = wlast;
            assign s_bready[s]             = (|(w_of & m_bready)) & aw_done & w_done;
            assign s_arvalid[s]            = (|r_of) & ~ar_done;
            assign s_araddr[s*AW +: AW]    = araddr;
            assign s_arlen[s*8 +: 8]       = arlen;
            assign s_arinfo[s*IW +: IW]    = arinfo;
            assign s_rready[s]             = (|(r_of & m_rready)) & ar_done;
            assign w_taken[s*M +: M] = w_of & {M{s_wready[s] & ~w_done}};
            assign b_there[s*M +: M] = w_of & {M{s_bvalid[s] & aw_done & w_done}};
            assign r_there[s*M +: M] = r_of & {M{s_rvalid[s] & ar_done}};
            assign w_own[s*M +: M]   = w_of;
            assign r_own[s*M +: M]   = r_of;

            always @(posedge aclk) begin
                if (!aresetn) begin
                    w_of    <= {M{1'b0}};
                    w_last  <= LAST;
                    r_of    <= {M{1'b0}};
                    r_last  <= LAST;
                    aw_done <= 1'b0;
                    w_done  <= 1'b0;
                    ar_done <= 1'b0;
                end else begin
                    if (~|w_of) begin
                        w_of <= turn(aw_ask[s*M +: M], w_last);
                    end else if (s_bvalid[s] & s_bready[s]) begin
                        w_of    <= {M{1'b0}};
                        w_last  <= w_of;
                        aw_done <= 1'b0;
                        w_done  <= 1'b0;
                    end else begin
                        if (s_awready[s]) aw_done <= 1'b1;
                        if (s_wvalid[s] & s_wready[s] & s_wlast[s]) w_done <= 1'b1;
                    end
                    if (~|r_of) begin
                        r_of <= turn(ar_ask[s*M +: M], r_last);
                    end else if (s_rvalid[s] & s_rready[s] & s_rlast[s]) begin
                        r_of    <= {M{1'b0}};
                        r_last  <= r_of;
                        ar_done <= 1'b0;
                    end else if (s_arready[s]) begin
                        ar_done <= 1'b1;
                    end
                end
            end
        end
    endgenerate
endmodule

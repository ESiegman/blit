// The timer's registers and its counter (timer.rdl), behind a plain port.
module timer (
    input  logic        clk,
    input  logic        rst_n,
    input  logic        we,
    input  logic [3:0]  be,
    input  logic [3:0]  addr,
    input  logic [31:0] wdata,
    output logic [31:0] rdata,
    output logic        irq
);
    logic [31:0] ctrl_q;
    logic [31:0] load_q;
    logic [31:0] value_q;
    logic        status_expired_q;

    wire en = ctrl_q[0];
    wire [31:0] mask = {{8{be[3]}}, {8{be[2]}}, {8{be[1]}}, {8{be[0]}}};
    assign irq = ctrl_q[1] & status_expired_q;

    always_ff @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            ctrl_q <= '0;
            load_q <= '0;
            value_q <= '0;
            status_expired_q <= 1'b0;
        end else begin
            if (en && value_q != 0) value_q <= value_q - 1;
            if (en && value_q == 1) begin
                status_expired_q <= 1'b1;
                if (ctrl_q[4]) value_q <= load_q;
            end
            if (we) begin
                case (addr[3:2])
                    2'd0: ctrl_q <= ((ctrl_q & ~mask) | (wdata & mask)) & 32'h33;
                    2'd1: begin
                        load_q <= (load_q & ~mask) | (wdata & mask);
                        value_q <= (load_q & ~mask) | (wdata & mask);
                    end
                    2'd3: if (be[0] && wdata[0]) status_expired_q <= 1'b0;
                    default: ;
                endcase
            end
        end
    end

    always_comb begin
        case (addr[3:2])
            2'd0: rdata = ctrl_q;
            2'd1: rdata = load_q;
            2'd2: rdata = value_q;
            default: rdata = {31'd0, status_expired_q};
        endcase
    end
endmodule

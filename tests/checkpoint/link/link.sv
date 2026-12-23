// A packet receiver: a queue, a state machine, a sum over each packet, a
// table of the last sums, a clock of its own at half speed.
module queue #(parameter int W = 8, parameter int D = 4) (
    input wire clk, input wire rst_n,
    input wire push, input wire [W-1:0] din, input wire pop,
    output wire [W-1:0] dout, output wire empty, output wire full);
    reg [W-1:0] mem [0:D-1];
    reg [$clog2(D):0] wp, rp;
    assign empty = wp == rp;
    wire [$clog2(D):0] used = wp - rp;
    assign full = used == D;
    assign dout = mem[rp[$clog2(D)-1:0]];
    always @(posedge clk or negedge rst_n)
        if (!rst_n) begin
            wp <= 0;
            rp <= 0;
        end else begin
            if (push && !full) begin
                mem[wp[$clog2(D)-1:0]] <= din;
                wp <= wp + 1;
            end
            if (pop && !empty) rp <= rp + 1;
        end
endmodule

module link import link_pkg::*; (
    input  logic clk, rst_n,
    input  logic valid,
    input  beat_t beat,
    input  logic signed [3:0] bias,
    output logic ready,
    output state_t state,
    output logic [15:0] total,
    output logic signed [11:0] level,
    output logic packet);

    wire empty, full;
    beat_t head;
    logic pop, slow;
    logic [7:0] sums [0:7];
    logic [2:0] at;
    logic [7:0] sum;
    logic [69:0] history;
    logic [7:0] beats = 8'd3;
    initial for (int i = 0; i < 8; ++i) sums[i] = 8'h00;

    queue #(.W($bits(beat_t)), .D(DEPTH)) u_queue (.clk, .rst_n, .push(valid), .din(beat), .pop, .dout(head), .empty, .full);
    assign ready = !full;
    assign pop = !empty && (state == HEAD || state == BODY);

    // CHANGE

    always_ff @(posedge clk or negedge rst_n)
        if (!rst_n) begin
            state <= IDLE;
            total <= '0;
            sum <= 8'h5a;
            packet <= 1'b0;
            at <= '0;
            history <= '0;
            level <= -12'sd7;
        end else begin
            packet <= 1'b0;
            case (state)
                IDLE: if (!empty) state <= HEAD;
                HEAD: if (!empty && head.last) state <= SUM;
                    else if (!empty) state <= BODY;
                BODY: if (!empty && head.last) state <= SUM;
                SUM: begin
                    state <= IDLE;
                    packet <= 1'b1;
                    sums[at] <= sum;
                    at <= at + 1'b1;
                    sum <= 8'h5a;
                    total <= total + {8'd0, sum ^ sums[at - 3'd1]};
                end
            endcase
            if (pop) begin
                sum <= sum + head.data;
                history <= {history[61:0], head.data};
                level <= level + 12'(bias);
            end
        end
    always_ff @(posedge clk) if (pop) beats <= beats + 1'b1;

    // A clock at half speed, one that is gated, and what they clock.
    always_ff @(posedge clk or negedge rst_n)
        if (!rst_n) slow <= 1'b0;
        else slow <= ~slow;
    for (genvar g = 0; g < 2; ++g) begin : lane
        logic [5:0] ticks;
        logic open;
        wire gated = slow & open;
        always_latch if (!slow) open = at >> g;
        always_ff @(posedge gated or negedge rst_n)
            if (!rst_n) ticks <= 6'(g);
            else ticks <= ticks + 1'b1;
    end
endmodule

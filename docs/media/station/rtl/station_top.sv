// The Basys 3: a light for each byte received, one while it is freezing.
module station_top (
    input  logic clk,
    input  logic btnC,
    input  logic RsRx,
    output logic alive,
    output logic frost
);
    logic [7:0] data;
    logic       valid;

    uart_rx rx (.clk, .rst(btnC), .rx(RsRx), .data, .valid);

    always_ff @(posedge clk)
        if (btnC) begin
            alive <= 0;
            frost <= 0;
        end else if (valid) begin
            alive <= ~alive;
            if (data == "-") frost <= 1;
            else if (data == "+") frost <= 0;
        end
endmodule

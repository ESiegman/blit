// The FPGA of the led board (tests/kicad/make/led.py): an LED, a serial
// line out to the connector, and an interrupt to the microcontroller.
module blinky (
    input  wire clk,
    output wire led,
    output wire uart_tx,
    output wire irq
);
    reg [23:0] count;
    always @(posedge clk) count <= count + 1'b1;
    assign led     = count[23];
    assign uart_tx = 1'b1;
    blink_irq u_irq (.clk(clk), .tick(count[12]), .out(irq));
endmodule

module blink_irq (
    input  wire clk,
    input  wire tick,
    output reg  out
);
    always @(posedge clk) out <= tick;
endmodule

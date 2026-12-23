// Verilog netlist produced by program LSE :  version Diamond (64-bit) 3.13.0.56.2
// Netlist written on Wed Dec 23 06:00:00 2026
//
//
// Verilog Description of module accum
//

module accum (clk, rst, add, total);   // c:/work/meter/rtl/meter.v(16[8:13])
    input clk;
    input rst;
    input [7:0]add;
    output [11:0]total;
    wire \total_reg[0]_i_1_n_0 ;
    wire \total_reg[0]_i_1_n_1 ;
    wire \total_reg[0]_i_1_n_2 ;
    wire \total_reg[3]_i_1_n_0 ;
    wire \total_reg[3]_i_1_n_1 ;
    wire \total_reg[3]_i_1_n_2 ;
    wire \total_reg[5]_i_1_n_0 ;
    wire \total_reg[5]_i_1_n_1 ;
    wire \total_reg[5]_i_1_n_2 ;
    wire \total_reg[6]_i_1_n_0 ;
    wire \total_reg[6]_i_1_n_1 ;
    wire \total_reg[6]_i_1_n_2 ;
    wire \total_reg[8]_i_1_n_0 ;
    wire \total_reg[10]_i_1_n_0 ;
    wire \total_reg[10]_i_1_n_1 ;
    wire \total_reg[10]_i_1_n_2 ;
    wire \total_reg[8]_i_1_n_1 ;
    wire \total_reg[8]_i_1_n_2 ;
    wire GND_net, VCC_net;
    CCU2D total_reg__i0_i_1 (.A0(add[0]), .A1(add[1]), .B0(total[0]), .B1(total[1]), .C0(GND_net), .C1(GND_net), .CIN(GND_net), .COUT(\total_reg[0]_i_1_n_0 ), .D0(GND_net), .D1(GND_net), .S0(\total_reg[0]_i_1_n_1 ), .S1(\total_reg[0]_i_1_n_2 )) /* synthesis LSE_LINE_FILE_ID=5, LSE_LCOL=5, LSE_RCOL=12, LSE_LLINE=24 */ ;   // c:/work/meter/rtl/meter.v(24[5] 24[12])
    CCU2D total_reg__i3_i_1 (.A0(add[2]), .A1(add[3]), .B0(total[2]), .B1(total[3]), .C0(GND_net), .C1(GND_net), .CIN(\total_reg[0]_i_1_n_0 ), .COUT(\total_reg[3]_i_1_n_0 ), .D0(GND_net), .D1(GND_net), .S0(\total_reg[3]_i_1_n_1 ), .S1(\total_reg[3]_i_1_n_2 )) /* synthesis LSE_LINE_FILE_ID=5, LSE_LCOL=5, LSE_RCOL=12, LSE_LLINE=24 */ ;   // c:/work/meter/rtl/meter.v(24[5] 24[12])
    CCU2D total_reg__i5_i_1 (.A0(add[4]), .A1(add[5]), .B0(total[4]), .B1(total[5]), .C0(GND_net), .C1(GND_net), .CIN(\total_reg[3]_i_1_n_0 ), .COUT(\total_reg[5]_i_1_n_0 ), .D0(GND_net), .D1(GND_net), .S0(\total_reg[5]_i_1_n_1 ), .S1(\total_reg[5]_i_1_n_2 )) /* synthesis LSE_LINE_FILE_ID=5, LSE_LCOL=5, LSE_RCOL=12, LSE_LLINE=24 */ ;   // c:/work/meter/rtl/meter.v(24[5] 24[12])
    CCU2D total_reg__i6_i_1 (.A0(add[6]), .A1(add[7]), .B0(total[6]), .B1(total[7]), .C0(GND_net), .C1(GND_net), .CIN(\total_reg[5]_i_1_n_0 ), .COUT(\total_reg[6]_i_1_n_0 ), .D0(GND_net), .D1(GND_net), .S0(\total_reg[6]_i_1_n_1 ), .S1(\total_reg[6]_i_1_n_2 )) /* synthesis LSE_LINE_FILE_ID=5, LSE_LCOL=5, LSE_RCOL=12, LSE_LLINE=24 */ ;   // c:/work/meter/rtl/meter.v(24[5] 24[12])
    CCU2D total_reg__i10_i_1 (.A0(GND_net), .A1(GND_net), .B0(total[10]), .B1(total[11]), .C0(GND_net), .C1(GND_net), .CIN(\total_reg[8]_i_1_n_0 ), .COUT(\total_reg[10]_i_1_n_0 ), .D0(GND_net), .D1(GND_net), .S0(\total_reg[10]_i_1_n_1 ), .S1(\total_reg[10]_i_1_n_2 )) /* synthesis LSE_LINE_FILE_ID=5, LSE_LCOL=5, LSE_RCOL=12, LSE_LLINE=24 */ ;   // c:/work/meter/rtl/meter.v(24[5] 24[12])
    CCU2D total_reg__i8_i_1 (.A0(GND_net), .A1(GND_net), .B0(total[8]), .B1(total[9]), .C0(GND_net), .C1(GND_net), .CIN(\total_reg[6]_i_1_n_0 ), .COUT(\total_reg[8]_i_1_n_0 ), .D0(GND_net), .D1(GND_net), .S0(\total_reg[8]_i_1_n_1 ), .S1(\total_reg[8]_i_1_n_2 )) /* synthesis LSE_LINE_FILE_ID=5, LSE_LCOL=5, LSE_RCOL=12, LSE_LLINE=24 */ ;   // c:/work/meter/rtl/meter.v(24[5] 24[12])
    FD1S3IX total_reg__i3 (.D(\total_reg[3]_i_1_n_2 ), .CK(clk), .CD(rst), .Q(total[3])) /* synthesis LSE_LINE_FILE_ID=5, LSE_LCOL=5, LSE_RCOL=12, LSE_LLINE=24 */ ;   // c:/work/meter/rtl/meter.v(24[5] 24[12])
    FD1S3IX total_reg__i6 (.D(\total_reg[6]_i_1_n_1 ), .CK(clk), .CD(rst), .Q(total[6])) /* synthesis LSE_LINE_FILE_ID=5, LSE_LCOL=5, LSE_RCOL=12, LSE_LLINE=24 */ ;   // c:/work/meter/rtl/meter.v(24[5] 24[12])
    FD1S3IX total_reg__i2 (.D(\total_reg[3]_i_1_n_1 ), .CK(clk), .CD(rst), .Q(total[2])) /* synthesis LSE_LINE_FILE_ID=5, LSE_LCOL=5, LSE_RCOL=12, LSE_LLINE=24 */ ;   // c:/work/meter/rtl/meter.v(24[5] 24[12])
    FD1S3IX total_reg__i0 (.D(\total_reg[0]_i_1_n_1 ), .CK(clk), .CD(rst), .Q(total[0])) /* synthesis LSE_LINE_FILE_ID=5, LSE_LCOL=5, LSE_RCOL=12, LSE_LLINE=24 */ ;   // c:/work/meter/rtl/meter.v(24[5] 24[12])
    FD1S3IX total_reg__i8 (.D(\total_reg[8]_i_1_n_1 ), .CK(clk), .CD(rst), .Q(total[8])) /* synthesis LSE_LINE_FILE_ID=5, LSE_LCOL=5, LSE_RCOL=12, LSE_LLINE=24 */ ;   // c:/work/meter/rtl/meter.v(24[5] 24[12])
    FD1S3IX total_reg__i9 (.D(\total_reg[8]_i_1_n_2 ), .CK(clk), .CD(rst), .Q(total[9])) /* synthesis LSE_LINE_FILE_ID=5, LSE_LCOL=5, LSE_RCOL=12, LSE_LLINE=24 */ ;   // c:/work/meter/rtl/meter.v(24[5] 24[12])
    FD1S3IX total_reg__i10 (.D(\total_reg[10]_i_1_n_1 ), .CK(clk), .CD(rst), .Q(total[10])) /* synthesis LSE_LINE_FILE_ID=5, LSE_LCOL=5, LSE_RCOL=12, LSE_LLINE=24 */ ;   // c:/work/meter/rtl/meter.v(24[5] 24[12])
    FD1S3IX total_reg__i5 (.D(\total_reg[5]_i_1_n_2 ), .CK(clk), .CD(rst), .Q(total[5])) /* synthesis LSE_LINE_FILE_ID=5, LSE_LCOL=5, LSE_RCOL=12, LSE_LLINE=24 */ ;   // c:/work/meter/rtl/meter.v(24[5] 24[12])
    FD1S3IX total_reg__i4 (.D(\total_reg[5]_i_1_n_1 ), .CK(clk), .CD(rst), .Q(total[4])) /* synthesis LSE_LINE_FILE_ID=5, LSE_LCOL=5, LSE_RCOL=12, LSE_LLINE=24 */ ;   // c:/work/meter/rtl/meter.v(24[5] 24[12])
    FD1S3IX total_reg__i1 (.D(\total_reg[0]_i_1_n_2 ), .CK(clk), .CD(rst), .Q(total[1])) /* synthesis LSE_LINE_FILE_ID=5, LSE_LCOL=5, LSE_RCOL=12, LSE_LLINE=24 */ ;   // c:/work/meter/rtl/meter.v(24[5] 24[12])
    FD1S3IX total_reg__i7 (.D(\total_reg[6]_i_1_n_2 ), .CK(clk), .CD(rst), .Q(total[7])) /* synthesis LSE_LINE_FILE_ID=5, LSE_LCOL=5, LSE_RCOL=12, LSE_LLINE=24 */ ;   // c:/work/meter/rtl/meter.v(24[5] 24[12])
    FD1S3IX total_reg__i11 (.D(\total_reg[10]_i_1_n_2 ), .CK(clk), .CD(rst), .Q(total[11])) /* synthesis LSE_LINE_FILE_ID=5, LSE_LCOL=5, LSE_RCOL=12, LSE_LLINE=24 */ ;   // c:/work/meter/rtl/meter.v(24[5] 24[12])
    VHI i1 (.Z(VCC_net));
    VLO i2 (.Z(GND_net));
endmodule
//
// Verilog Description of module limit
//

module limit (clk, value, over);   // c:/work/meter/rtl/meter.v(27[8:13])
    input clk;
    input [11:0]value;
    output over;
    wire over_i_1_n_0;
    wire over_i_2_n_0;
    wire over_i_3_n_0;
    wire over_i_4_n_0;
    wire GND_net, VCC_net;
    FD1S3AX over_reg (.D(over_i_1_n_0), .CK(clk), .Q(over)) /* synthesis LSE_LINE_FILE_ID=5, LSE_LCOL=5, LSE_RCOL=12, LSE_LLINE=32 */ ;   // c:/work/meter/rtl/meter.v(32[5] 32[12])
    LUT4 over_i_1 (.A(GND_net), .B(over_i_2_n_0), .C(over_i_3_n_0), .D(over_i_4_n_0), .Z(over_i_1_n_0)) /* synthesis LSE_LINE_FILE_ID=5, LSE_LCOL=5, LSE_RCOL=12, LSE_LLINE=32 */ ;   // c:/work/meter/rtl/meter.v(32[5] 32[12])
    defparam over_i_1.init = 16'h3f00;
    LUT4 over_i_2 (.A(value[4]), .B(value[5]), .C(value[2]), .D(value[3]), .Z(over_i_2_n_0)) /* synthesis LSE_LINE_FILE_ID=5, LSE_LCOL=5, LSE_RCOL=12, LSE_LLINE=32 */ ;   // c:/work/meter/rtl/meter.v(32[5] 32[12])
    defparam over_i_2.init = 16'h0001;
    LUT4 over_i_3 (.A(value[0]), .B(value[1]), .C(value[6]), .D(value[7]), .Z(over_i_3_n_0)) /* synthesis LSE_LINE_FILE_ID=5, LSE_LCOL=5, LSE_RCOL=12, LSE_LLINE=32 */ ;   // c:/work/meter/rtl/meter.v(32[5] 32[12])
    defparam over_i_3.init = 16'h0001;
    LUT4 over_i_4 (.A(GND_net), .B(value[10]), .C(value[9]), .D(value[11]), .Z(over_i_4_n_0)) /* synthesis LSE_LINE_FILE_ID=5, LSE_LCOL=5, LSE_RCOL=12, LSE_LLINE=32 */ ;   // c:/work/meter/rtl/meter.v(32[5] 32[12])
    defparam over_i_4.init = 16'hfc00;
    VHI i1 (.Z(VCC_net));
    VLO i2 (.Z(GND_net));
endmodule
//
// Verilog Description of module meter
//

module meter (clk, rst, sample, over, shown);   // c:/work/meter/rtl/meter.v(3[8:13])
    input clk;
    input rst;
    input [7:0]sample;
    output over;
    output [7:0]shown;
    wire [11:0]total;
    wire GND_net, VCC_net;
    assign shown[0] = total[4];
    assign shown[1] = total[5];
    assign shown[2] = total[6];
    assign shown[3] = total[7];
    assign shown[4] = total[8];
    assign shown[5] = total[9];
    assign shown[6] = total[10];
    assign shown[7] = total[11];
    accum u_acc (.add({sample[7], sample[6], sample[5], sample[4], sample[3], sample[2], sample[1], sample[0]}), .clk(clk), .rst(rst), .total({total[11], total[10], total[9], total[8], total[7], total[6], total[5], total[4], total[3], total[2], total[1], total[0]})) ;
    limit u_limit (.clk(clk), .over(over), .value({total[11], total[10], total[9], total[8], total[7], total[6], total[5], total[4], total[3], total[2], total[1], total[0]})) ;
    VHI i1 (.Z(VCC_net));
    VLO i2 (.Z(GND_net));
endmodule

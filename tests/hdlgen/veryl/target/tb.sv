`ifdef __veryl_test_counter_test_counter__
    `ifdef __veryl_wavedump_counter_test_counter__
        module __veryl_wavedump;
            initial begin
                $dumpfile("test_counter.vcd");
                $dumpvars();
            end
        endmodule
    `endif
`ifndef SYNTHESIS
module test_counter;
    logic clk = 0, rst = 0;
    logic [3:0] led;
    counter_Top top (.clk, .rst, .led);
    always #5 clk = ~clk;
    initial begin
        $dumpfile("counter.vcd"); $dumpvars(0, test_counter);
        #12 rst = 1; #200 $finish;
    end
endmodule
`endif
`endif
//# sourceMappingURL=tb.sv.map

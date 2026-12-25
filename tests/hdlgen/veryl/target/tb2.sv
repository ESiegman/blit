`ifdef __veryl_test_counter_test_native__
    `ifdef __veryl_wavedump_counter_test_native__
        module __veryl_wavedump;
            initial begin
                $dumpfile("test_native.vcd");
                $dumpvars();
            end
        endmodule
    `endif

`endif
//# sourceMappingURL=tb2.sv.map

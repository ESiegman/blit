module counter_Top (
    input  var logic         clk,
    input  var logic         rst,
    output var logic [4-1:0] led
);
    logic [4-1:0] total;

    counter_Counter #(
        .WIDTH (4)
    ) u_counter (
        .clk   (clk  ),
        .rst   (rst  ),
        .en    (1    ),
        .count (total)
    );

    always_comb led = total;
endmodule
//# sourceMappingURL=top.sv.map

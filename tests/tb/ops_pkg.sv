package ops_pkg;
    typedef enum logic [1:0] {PASS = 2'd0, INVERT = 2'd1, SWAP = 2'd2} op_t;
    typedef struct packed {
        logic       last;
        logic [2:0] tag;
    } meta_t;
endpackage

package link_pkg;
    typedef enum logic [1:0] {IDLE, HEAD, BODY, SUM} state_t;
    typedef struct packed {
        logic last;
        logic [7:0] data;
    } beat_t;
    localparam int DEPTH = 4;
endpackage

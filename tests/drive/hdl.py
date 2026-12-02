"""Verilog and SystemVerilog projects (filelist.cpp, apphdl.cpp): a file
list's own problems under its name in the Problems tab, as it is opened and
saved; `gf` on a word in a list opens what it names.
"""

import re

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"

LIST = "rtl/a.sv\n+incdir+rtl/inc\n-F sub/sub.f\nrtl/gone.sv\n+incdir+rtl/nope\n"


def project(t):
    t.write("p/rtl/a.sv", "module a; endmodule\n")
    t.write("p/rtl/inc/defs.svh", "`define W 8\n")
    t.write("p/sub/sub.f", "c.sv\n-F sub.f\n")
    t.write("p/sub/c.sv", "module c; endmodule\n")
    t.write("p/files.f", LIST)
    t.init(INIT)
    return t.path("p")


def run(t, script, *files, **kw):
    return " ;; ".join(l.replace(t.dir, "@") for l in t.once(script, *files, size="1400x900", **kw) if not l.startswith("["))


def test_list_problems(t):
    p = project(t)
    got = run(t, "workdir:%s;problemswait:no such file;problemsdump" % p, p + "/files.f", cwd=p)
    for what in ("File list files.f", "no such file: @/p/rtl/gone.sv", "no such folder: @/p/rtl/nope", "includes itself: @/p/sub/sub.f"):
        t.check("a list's problem: " + what, what in got, True)
    t.write("p/files.f", "rtl/a.sv\n")
    got = run(t, "workdir:%s;problemswait:no such file;vim:ggdGirtl/a.sv<Esc>;frame;vim::w<CR>;frame;problemsdump" % p, p + "/files.f", cwd=p)
    t.check("saved without them: its problems gone", "no such file" in got.split(" ;; ")[-1], False)


def test_gf_in_a_list(t):
    p = project(t)
    got = run(t, "workdir:%s;frame;vim:gf;frame;tabsdump" % p, p + "/files.f", cwd=p)
    t.check("gf on a source in a list opens it, from the list's folder", "a.sv" in got.split(" ;; ")[-1], True)
    got = run(t, "workdir:%s;frame;vim:jj;frame;vim:W;frame;vim:gf;frame;tabsdump" % p, p + "/files.f", cwd=p)
    t.check("gf on -F's list opens that list", "sub.f" in got.split(" ;; ")[-1], True)


TOP = """module counter #(parameter W = 4) (input logic clk, input logic rst, input logic en, output logic [W-1:0] q);
    always_ff @(posedge clk) if (rst) q <= '0; else if (en) q <= q + 1'b1;
endmodule

module top (input logic clk, input logic rst, input logic go, output logic [3:0] n, output logic odd);
    counter #(.W(4)) u_cnt (.clk(clk), .rst(rst), .en(go), .q(n));
    assign odd = n[0];
endmodule
"""


def test_schematic(t):
    import shutil
    if not shutil.which("yosys"):
        t.skip("yosys is not installed here")
    t.write("s/top.sv", TOP)
    t.init(INIT)
    p = t.path("s")
    got = run(t, "workdir:%s;command:Show the schematic;schematicwait;frame;schematicwait;schematicdump;tabsdump" % p, p + "/top.sv", cwd=p)
    t.check("the file's module, its ports, the submodule as a box with its pins, a part of a bus leaving it at a ripper", all(w in got for w in (
        "schematic top:", "in go go", "out odd odd", "u_cnt (clk en rst -> q:4)", "wire u_cnt.q -> odd.odd n [0] ripper", "Schematic: top")) and re.search(r"sub counter( #\(W=4\))? u_cnt", got) is not None, True)
    got = run(t, "workdir:%s;command:Show the schematic;schematicwait;frame;schematicwait;key:l;schematicwait;key:l;schematicwait;key:Return;schematicwait;frame;schematicdump;key:BackSpace;schematicwait;schematicdump" % p,
              p + "/top.sv", cwd=p)
    t.check("into the submodule with Enter, and back out with Backspace", (re.search(r"schematic counter( #\(W=4\))?:", got) is not None) and got.rstrip().endswith("| stack 1"), True)


UART = """module uart_rx (input logic clk, input logic rst, input logic rx, output logic [7:0] data, output logic valid);
    typedef enum logic [1:0] {IDLE, START, BITS, STOP} state_t;
    state_t state, next;
    logic [2:0] n;
    logic [7:0] shift;
    always_ff @(posedge clk) begin
        if (rst) state <= IDLE;
        else state <= next;
    end
    always_comb begin
        next = state;
        case (state)
            IDLE:  if (!rx) next = START;
            START: next = BITS;
            BITS:  if (n == 3'd7) next = STOP;
            STOP:  next = IDLE;
        endcase
    end
    always_ff @(posedge clk) begin
        if (state == BITS) begin
            shift <= {rx, shift[7:1]};
            n <= n + 1'b1;
        end else n <= '0;
    end
    assign data = shift;
    assign valid = state == STOP;
endmodule
"""


def test_state_machine(t):
    import shutil
    if not shutil.which("yosys"):
        t.skip("yosys is not installed here")
    t.write("u/uart_rx.sv", UART)
    t.init(INIT)
    p = t.path("u")
    got = run(t, "workdir:%s;command:Show the state machines;schematicwait;frame;schematicwait;schematicdump;tabsdump" % p, p + "/uart_rx.sv", cwd=p)
    for what in ("fsm state of 1 | state IDLE", "[*] --> IDLE : rst", "IDLE --> START : !rx", "START --> BITS", "BITS --> STOP : n == 3'd7", "STOP --> IDLE", "FSM: uart_rx.state"):
        t.check("the state machine: " + what, what in got, True)
    got = run(t, "workdir:%s;command:Show the state machines;schematicwait;frame;schematicwait;key:j;key:j;schematicwait;key:Return;frame;statusdump" % p, p + "/uart_rx.sv", cwd=p)
    t.check("j j from IDLE is START (yosys's order: IDLE BITS START STOP); Enter: its case item", "Ln 14, Col 13" in got.split(" ;; ")[-1], True)



def test_gate_cone(t):
    import shutil
    if not shutil.which("yosys"):
        t.skip("yosys is not installed here")
    t.write("u/uart_rx.sv", UART)
    t.init(INIT)
    p = t.path("u")
    start = "workdir:%s;command:Show the schematic;schematicwait;frame;schematicwait;key:v;schematicwait;frame;schematicwait;schematicdump" % p
    got = run(t, start + ";key:shift+=;schematicwait;frame;schematicdump;key:v;schematicwait;frame;schematicdump;tabsdump", p + "/uart_rx.sv", cwd=p)
    cones = [(int(a), int(b)) for a, b in re.findall(r"Gates: (\d+) of (\d+) cells, back from its outputs", got)]
    t.check("v: the gate view, a cone of its cells back from the outputs", len(cones) >= 2 and 0 < cones[0][0] < cones[0][1] and "| gates" in got, True)
    t.check("+: a level deeper, more of its cells", len(cones) >= 2 and cones[1][0] > cones[0][0], True)
    t.check("a pin fed from a cell out of the cone: a stub with an ellipsis", "\u2026" in got, True)
    t.check("v again: back to the RTL view", got.split(" ;; ")[-2].count("| gates") == 0 and "Schematic: uart_rx" in got.split(" ;; ")[-1], True)


def test_structure(t):
    t.write("u/uart_rx.sv", UART)
    t.init(INIT + "blit.opt.editor.modal = true\n")
    p = t.path("u") + "/uart_rx.sv"
    got = run(t, "settle;vim:13G;vim:w;frame;crumbsdump", p)
    t.check("breadcrumbs inside a case of always_comb: the module, the always block", ("uart_rx" in got) and ("always_comb" in got), True)
    got = run(t, "settle;vim:6G;frame;vim:30|;frame;vim:%;frame;statusdump", p)
    t.check("% on begin goes to its end", "Ln 9, Col 5" in got.split(" ;; ")[-1], True)
    got = run(t, "settle;vim:1G;frame;vim:%;frame;statusdump", p)
    t.check("% on module goes to endmodule", "Ln 27, Col 1" in got.split(" ;; ")[-1], True)


def test_hierarchy_and_paths(t):
    t.write("h/top.sv", TOP)
    t.write("h/uart_rx.sv", UART)
    t.write("h/files.f", "top.sv\nuart_rx.sv\n")
    t.init(INIT)
    p = t.path("h")
    got = run(t, "workdir:%s;command:Show the design hierarchy;frame;finddump" % p, p + "/top.sv", cwd=p)
    last = got.split(" ;; ")[-1]
    t.check("the hierarchy from each top: top, its counter instance; uart_rx no one instantiates", ("pick [] 3" in last) and ("u_cnt : counter" in last) and ("uart_rx" in last), True)
    got = run(t, "workdir:%s;hdlpath:TOP.top.u_cnt.q;frame;tabsdump;statusdump" % p, p + "/uart_rx.sv", cwd=p)
    t.check("a dump's path (Verilator's TOP first) to the declaration: q in counter", "Ln 1, Col" in got.split(" ;; ")[-1] and "top.sv" in got, True)
    got = run(t, "workdir:%s;hdlpath:uart_rx/state_reg[1];frame;statusdump" % p, p + "/top.sv", cwd=p)
    t.check("Vivado's name for a register (state_reg[1]): the enum-typed state", "Ln 3, Col 13" in got.split(" ;; ")[-1], True)

"""Verilog and SystemVerilog projects (filelist.cpp, apphdl.cpp): a file
list's own problems under its name in the Problems tab, as it is opened and
saved; `gf` on a word in a list opens what it names. The schematic, the
state machines, the hierarchy, and the path map between the sources and a
wave tab: a dump's names to declarations, a signal added from the source or
a schematic's `g w`, drivers and loads (`gD`), the values at the wave
cursor after the source's lines.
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
    got = run(t, "settle;vim:6G;frame;vim:30|;frame;shapedump;vim:9G;frame;shapedump;vim:1G0;frame;shapedump", p)
    marks = [l.split(" | match ")[-1] for l in got.split(" ;; ") if " | match " in l]
    t.check("the match mark on paired words: begin and its end, from either; module and endmodule, each whole", marks, ["6:30-34 9:5-7", "6:30-34 9:5-7", "1:1-6 27:1-9"])
    got = sel(t, "settle;vim:7G;frame;vim:viB;frame;seldump", p)
    t.check("viB in a begin's block: its lines inside", got, "        if (rst) state <= IDLE; /         else state <= next; / ")
    got = sel(t, "settle;vim:21G;frame;vim:0f{l;frame;vim:vaB;frame;seldump", p)
    t.check("vaB inside braces within a begin's block: the braces, which are nearer in", got, "{rx, shift[7:1]}")
    got = sel(t, "settle;vim:13G;frame;vim:vaB;frame;seldump", p)
    t.check("vaB in a case: case to endcase", got.startswith("case (state) / ") and got.endswith("        endcase"), True)
    got = sel(t, "settle;vim:13G;frame;vim:v2aB;frame;seldump", p)
    t.check("v2aB: the block around that, always_comb's begin", got.startswith("begin / ") and got.endswith("    end"), True)


def sel(t, script, *files):
    """What seldump says (its brackets off) at the end of the script."""
    out = [l for l in t.once(script, *files, size="1400x900") if l.startswith("[") and l.endswith("]")]
    return out[-1][1:-1] if out else ""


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


# A dump of TOP's design as a simulator writes it: u_cnt's ports the same
# variables as top's (aliases, so not among the rows a dump starts with).
VCD = """$timescale 1ns $end
$scope module top $end
$var wire 1 ! clk $end
$var wire 1 " rst $end
$var wire 1 # go $end
$var wire 4 $ n [3:0] $end
$var wire 1 % odd $end
$scope module u_cnt $end
$var wire 1 ! clk $end
$var wire 1 " rst $end
$var wire 1 # en $end
$var wire 4 $ q [3:0] $end
$upscope $end
$upscope $end
$enddefinitions $end
#0
0!
1"
0#
b0 $
0%
#5
1!
#10
0!
0"
1#
#15
1!
b1 $
1%
#20
0!
#25
1!
b10 $
0%
#30
0!
"""


def waves(t):
    t.write("w/top.sv", TOP)
    t.write("w/files.f", "top.sv\n")
    t.write("w/sim.vcd", VCD)
    t.init(INIT)
    return t.path("w")


def wrun(t, p, script, **kw):
    """A run on the design of waves() with no view of its dump kept, the dump
    open in a split on the right, top.sv on the left."""
    import shutil
    shutil.rmtree(p + "/.blit", ignore_errors=True)
    return run(t, "workdir:%s;key:cmd+\\;open:%s/sim.vcd;frame;wavewait;%s" % (p, p, script), p + "/top.sv", cwd=p, **kw)


def test_values_at_the_wave_cursor(t):
    p = waves(t)
    # (rst chosen, n to its change at 10 ns; then clk chosen, n to 15 ns)
    got = wrun(t, p, "key:j;key:n;wavedump;key:cmd+alt+Left;frame;frame;hdlvalues;key:cmd+alt+Right;key:k;key:n;wavedump;key:cmd+alt+Left;frame;frame;hdlvalues")
    parts = got.split(" ;; ")
    at10 = [l for l in parts if l.startswith("1: ")][0]
    t.check("at 10 ns: the values after each line that names them, the port list's too", at10,
            "1: clk = 0, rst = 0, en = 1, q = 0 | 2: clk = 0, rst = 0, q = 0, en = 1 | 5: clk = 0, rst = 0, go = 1, n = 0, odd = 0 | 6: clk = 0, rst = 0, go = 1, n = 0 | 7: odd = 0, n = 0")
    at15 = [l for l in parts if l.startswith("1: ")][1]
    t.check("the wave cursor moved to 15 ns: the values there", "7: odd = 1, n = 1" in at15 and "2: clk = 1, rst = 0, q = 1, en = 1" in at15, True)
    t.init(INIT + "blit.opt.wave.source_values = false\n")
    got = wrun(t, p, "key:cmd+alt+Left;frame;frame;hdlvalues")
    t.check("wave.source_values off: none", got.split(" ;; ")[-1], "none")


def test_add_from_the_source(t):
    p = waves(t)
    got = wrun(t, p, "key:cmd+alt+Left;vim:2Gfq;command:Add the signal at the cursor to the waves;frame;wavedump;statusdump")
    t.check("q of counter (an alias of top.n, not among the rows): added after the row chosen, and chosen", " top.clk = 0 ;; >top.u_cnt.q[3:0] = 0 hex ;;  top.rst" in got, True)
    t.check("the keys left in the source", got.split(" ;; ")[-1].startswith("NORMAL top.sv"), True)


def test_drivers_and_loads(t):
    p = waves(t)
    got = wrun(t, p, "key:cmd+alt+Left;vim:7G0f[h;command:Show the drivers and loads of the signal at the cursor;frame;finddump;key:Return;frame;statusdump")
    t.check("n in top: driven by the counter's output q, read by the assign", "pick [] 2 : >drives  6: counter #(.W(4)) u_cnt (.clk(clk), .rst(rst), .en(go), .q(n)); reads   7: assign odd = n[0];" in got, True)
    t.check("Enter: to the driver, n in .q(n)", "Ln 6, Col 63" in got.split(" ;; ")[-1], True)
    got = wrun(t, p, "key:j;key:j;key:j;key:g;key:shift+D;frame;finddump")
    t.check("gD on top.n in the waves: the same", got.endswith("pick [] 2 : >drives  6: counter #(.W(4)) u_cnt (.clk(clk), .rst(rst), .en(go), .q(n)); reads   7: assign odd = n[0];"), True)


def test_schematic_to_the_waves(t):
    import shutil
    if not shutil.which("yosys"):
        t.skip("yosys is not installed here")
    p = waves(t)
    sch = "key:cmd+alt+Left;command:Show the schematic;schematicwait;frame;schematicwait;"
    got = wrun(t, p, sch + "key:l;key:l;key:l;schematicwait;key:g;key:w;frame;wavedump")
    t.check("g w on the port odd: top.odd chosen in the waves", ">top.odd = 0" in got.split(" ;; sim.vcd")[-1], True)
    got = wrun(t, p, sch + "key:l;key:l;schematicwait;key:g;key:w;frame;wavedump")
    t.check("g w on the instance u_cnt: its output's net, n", ">top.n[3:0] = 0 hex" in got.split(" ;; sim.vcd")[-1], True)


TWO = """module counter (input logic clk, input logic rst, input logic en, output logic [3:0] q);
    always_ff @(posedge clk) if (rst) q <= '0; else if (en) q <= q + 1'b1;
endmodule

module top (input logic clk, input logic rst, input logic go, output logic [3:0] a, output logic [3:0] b);
    counter u_a (.clk(clk), .rst(rst), .en(go), .q(a));
    counter u_b (.clk(clk), .rst(rst), .en(1'b1), .q(b));
endmodule
"""

VCD_TWO = """$timescale 1ns $end
$scope module top $end
$var wire 1 ! clk $end
$var wire 1 " rst $end
$var wire 1 # go $end
$var wire 4 $ a [3:0] $end
$var wire 4 % b [3:0] $end
$scope module u_a $end
$var wire 1 ! clk $end
$var wire 1 " rst $end
$var wire 1 # en $end
$var wire 4 $ q [3:0] $end
$upscope $end
$scope module u_b $end
$var wire 1 ! clk $end
$var wire 1 " rst $end
$var wire 1 & en $end
$var wire 4 % q [3:0] $end
$upscope $end
$upscope $end
$enddefinitions $end
#0
0!
1"
0#
b0 $
b0 %
1&
#5
1!
#10
0!
0"
#15
1!
b1 $
b101 %
#20
0!
"""


def test_two_instances(t):
    t.write("w/top.sv", TWO)
    t.write("w/files.f", "top.sv\n")
    t.write("w/sim.vcd", VCD_TWO)
    t.init(INIT)
    p = t.path("w")
    # (clk chosen, the cursor to 15 ns; then u_b's own en chosen)
    to15 = "key:j;key:n;key:n;key:n;"
    got = wrun(t, p, to15 + "key:cmd+alt+Left;frame;frame;hdlvalues;key:cmd+alt+Right;key:j;key:j;key:j;key:j;key:j;key:j;wavedump;key:cmd+alt+Left;frame;frame;hdlvalues")
    vals = [l for l in got.split(" ;; ") if l.startswith("1: ")]
    t.check("counter's lines: the first instance's values (u_a's q is 1)", len(vals) == 2 and "2: clk = 1, rst = 0, q = 1, en = 0" in vals[0], True)
    t.check("a row of u_b's chosen in the waves: u_b's (q is 5, en tied high)", len(vals) == 2 and "2: clk = 1, rst = 0, q = 5, en = 1" in vals[1], True)
    t.check("top's lines: top's own", len(vals) == 2 and "6: clk = 1, rst = 0, go = 0, a = 1" in vals[1], True)
    got = wrun(t, p, "key:cmd+alt+Left;vim:2Gfq;command:Add the signal at the cursor to the waves;frame;finddump;key:Down;key:Return;frame;wavedump")
    t.check("q of counter, which has two instances: a list asks which", "pick [] 2 : >top.u_a.q top.u_b.q" in got, True)
    t.check("the second chosen: top.u_b.q added", ">  top.u_b.q[3:0] = 0 hex" in got.split(" ;; sim.vcd")[-1], True)


def test_drivers_in_a_state_machine(t):
    t.write("u/uart_rx.sv", UART)
    t.write("u/files.f", "uart_rx.sv\n")
    t.init(INIT)
    p = t.path("u")
    got = run(t, "workdir:%s;vim:3G0f,b;command:Show the drivers and loads of the signal at the cursor;frame;finddump;key:Escape;vim:3G$b;command:Show the drivers and loads of the signal at the cursor;frame;finddump" % p, p + "/uart_rx.sv", cwd=p)
    picks = [l for l in got.split(" ;; ") if l.startswith("pick")]
    t.check("state: driven where it is assigned with <= at a statement's start, read in a case, an if, an assign (== and a right-hand side)", picks[0],
            "pick [] 6 : >drives  7: if (rst) state <= IDLE; drives  8: else state <= next; reads   11: next = state; reads   12: case (state) reads   20: if (state == BITS) begin reads   26: assign valid = state == STOP;")
    t.check("next: driven by = in the case items (not by n == 3'd7), read once", picks[1],
            "pick [] 6 : >drives  11: next = state; drives  13: IDLE:  if (!rx) next = START; drives  14: START: next = BITS; drives  15: BITS:  if (n == 3'd7) next = STOP; drives  16: STOP:  next = IDLE; reads   8: else state <= next;")
    said = run(t, "workdir:%s;vim:2G$b;command:Show the drivers and loads of the signal at the cursor;frame;vim:13G0w;command:Show the drivers and loads of the signal at the cursor;frame" % p, p + "/uart_rx.sv", cwd=p)
    said = [l for l in said.split(" ;; ") if l.startswith("blit: ")]
    t.check("a type's name (state_t): said to be a type, not listed as a signal", said[0] if said else "", "blit: state_t is a type in uart_rx, not a signal")
    t.check("an enum's value (IDLE): said to be its type's", said[1] if len(said) > 1 else "", "blit: IDLE is a value of state_t, not a signal")

"""Verilog and SystemVerilog projects (filelist.cpp, apphdl.cpp): a file
list's own problems under its name in the Problems tab, as it is opened and
saved; `gf` on a word in a list opens what it names. The schematic, the
state machines, the hierarchy, and the path map between the sources and a
wave tab: a dump's names to declarations, a signal added from the source or
a schematic's `g w`, drivers and loads (`gD`), the values at the wave
cursor after the source's lines.
"""

import glob
import os
import re
import shutil
import struct
import subprocess
import sys
import time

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


DEFS_TOP = '`include "defs.svh"\n' + """module counter (input logic clk, input logic rst, input logic en, output logic [`WIDTH-1:0] q);
    always_ff @(posedge clk) if (rst) q <= '0; else if (en) q <= q + 1'b1;
endmodule

module top (input logic clk, input logic rst, input logic go, output logic [`WIDTH-1:0] n, output logic [`WIDTH-1:0] m);
`ifdef WITH_SPARE
    counter u_spare (.clk(clk), .rst(rst), .en(1'b1), .q(m));
`else
    assign m = '0;
`endif
    counter u_cnt (.clk(clk), .rst(rst), .en(go), .q(n));
endmodule
"""


def test_list_for_the_tools(t):
    # The list's include folders and defines reach yosys: the schematic of a
    # design that needs both (`WIDTH from an included file, an instance
    # under an `ifdef the list defines).
    import shutil
    if not shutil.which("yosys"):
        t.skip("yosys is not installed here")
    t.write("d/rtl/top.sv", DEFS_TOP)
    t.write("d/rtl/inc/defs.svh", "`define WIDTH 6\n")
    t.write("d/files.f", "+incdir+rtl/inc\n+define+WITH_SPARE\nrtl/top.sv\n")
    t.init(INIT)
    p = t.path("d")
    got = run(t, "workdir:%s;command:Show the schematic;schematicwait;frame;schematicwait;schematicdump" % p, p + "/rtl/top.sv", cwd=p)
    t.check("the included file's width (6) and the defined instance (u_spare)", "out n n (n:6" in got and "sub counter u_spare" in got, True)


def test_list_named_in_init(t):
    # blit.opt.hdl.filelist names the list (here one in a folder of its own),
    # in place of the files.f the folder has.
    t.write("n/a.sv", "module a; b u_b(); endmodule\nmodule b; endmodule\n")
    t.write("n/other.sv", "module other; endmodule\n")
    t.write("n/files.f", "other.sv\n")
    t.write("n/lists/design.f", "-F ../files_a.f\n")
    t.write("n/files_a.f", "a.sv\n")
    p = t.path("n")
    t.init(INIT)
    got = run(t, "workdir:%s;command:Show the design hierarchy;frame;finddump" % p, p + "/a.sv", cwd=p)
    t.check("without the setting: files.f", got.split(" ;; ")[-1], "pick [] 1 : >  other")
    t.init(INIT + 'blit.opt.hdl.filelist = "lists/design.f"\n')
    got = run(t, "workdir:%s;command:Show the design hierarchy;frame;finddump" % p, p + "/a.sv", cwd=p)
    t.check("with it: the list it names, and the lists that one includes", got.split(" ;; ")[-1], "pick [] 2 : >\u25be a     u_b : b")
    t.init(INIT + 'blit.opt.hdl.filelist = "nope.f"\n')
    got = run(t, "workdir:%s;command:Show the design hierarchy;frame;messagewait:nope.f" % p, p + "/a.sv", cwd=p)
    t.check("a list that is not there: said", "messagewait:" not in got, True)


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
    # A click on a node chooses it, as h j k l do.
    got = run(t, "workdir:%s;command:Show the schematic;schematicwait;frame;schematicwait;frame;schematicclick:u_cnt;schematicwait;frame;schematicdump" % p, p + "/top.sv", cwd=p)
    t.check("a click on the submodule's box chooses it", "lit u_cnt | stack" in got, True)
    # Saved as a picture, from its own command and from the diagrams'.
    save = "command:%s\u2026;key:ctrl+U;text:%s;key:Return;settle;frame;toastdump"
    got = run(t, "workdir:%s;command:Show the schematic;schematicwait;frame;schematicwait;%s;%s" % (p, save % ("Save the schematic as a picture", p + "/top.svg"), save % ("Save the diagram as a picture or text", p + "/top.png")), p + "/top.sv", cwd=p)
    with open(p + "/top.svg") as f, open(p + "/top.png", "rb") as g:
        t.check("saved as an SVG and a PNG", (f.read(4), g.read(8), "Saved top.svg" in got and "Saved top.png" in got), ("<svg", b"\x89PNG\r\n\x1a\n", True))


def test_the_schematic_of_a_file_by_itself(t):
    # A folder whose file is no top's: the module it declares, not a word of its comment.
    import shutil
    if not shutil.which("yosys"):
        t.skip("yosys is not installed here")
    t.write("s/top.sv", TOP.split("module top")[1].join(["module top", ""]))
    t.write("s/count.sv", "// The module old_counter was here: this module replaces it.\n" + TOP.split("module top")[0])
    t.init(INIT)
    p = t.path("s")
    got = run(t, "workdir:%s;command:Show the schematic;schematicwait;frame;schematicwait;schematicdump" % p, p + "/count.sv", cwd=p)
    t.check("its module's", "schematic counter" in got, True)


def test_the_schematic_painted_again_and_again(t):
    # Many moves at once: the last one's picture, each before it let go; into a
    # module and moved in before it is laid out, that module's nodes.
    import shutil
    if not shutil.which("yosys"):
        t.skip("yosys is not installed here")
    t.write("s/top.sv", TOP)
    t.init(INIT)
    p = t.path("s")
    got = run(t, "workdir:%s;command:Show the schematic;schematicwait;frame;schematicwait;%sframe;schematicwait;schematicdump" % (p, "key:l;key:h;" * 40 + "key:l;"), p + "/top.sv", cwd=p)
    t.check("the last move's node", "lit u_cnt | stack" in got, True)
    got = run(t, "workdir:%s;command:Show the schematic;schematicwait;frame;schematicwait;key:l;key:l;key:Return;key:l;key:h;schematicwait;frame;schematicwait;schematicdump" % p, p + "/top.sv", cwd=p)
    t.check("inside: its own nodes", (re.search(r"schematic counter( #\(W=4\))?:", got) is not None, "sub counter" in got.split("schematic counter")[-1]), (True, False))


def test_source_to_schematic(t):
    # "Show the name at the cursor in the schematic": the module the cursor
    # is in (gone into from the top), its signal's or instance's node chosen.
    import shutil
    if not shutil.which("yosys"):
        t.skip("yosys is not installed here")
    t.write("s/top.sv", TOP)
    t.init(INIT + "blit.opt.editor.modal = true\n")
    p = t.path("s")

    def at(line, col):
        got = run(t, "workdir:%s;vim:%dG;vim:%d|;command:Show the name at the cursor in the schematic;schematicwait;frame;schematicwait;frame;schematicwait;schematicdump" % (p, line, col), p + "/top.sv", cwd=p)
        return got.split(" ;; ")[-1].split("\n")[-1]

    t.check("a port of the top: chosen", at(7, 12), "lit odd | stack 1")
    t.check("an instance: its box chosen", at(6, 22), "lit u_cnt | stack 1")
    t.check("a submodule's signal: into it, its port chosen", at(2, 39), "lit q | stack 2")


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
    # Run: stepped in a diagram tab, its conditions the steps' names.
    got = run(t, "workdir:%s;command:Show the state machines;schematicwait;frame;schematicwait;command:Run the state machine;frame;key:1;key:1;frame;diagramwait;diagramtab" % p, p + "/uart_rx.sv", cwd=p)
    for what in ("tab Run: uart_rx.state", "said At BITS", "key 1 [n == 3'd7] \u2192 STOP"):
        t.check("the state machine run: " + what, what in got, True)
    # The same machine in plain Verilog, its states localparams: named from
    # the case on state, as the design's index has them.
    t.write("v/uart_rx.sv", UART.replace("    typedef enum logic [1:0] {IDLE, START, BITS, STOP} state_t;\n    state_t state, next;\n",
                                         "    localparam IDLE = 2'd0, START = 2'd1, BITS = 2'd2, STOP = 2'd3;\n    logic [1:0] state, next;\n"))
    t.write("v/files.f", "uart_rx.sv\n")
    q = t.path("v")
    got = run(t, "workdir:%s;command:Show the state machines;schematicwait;frame;schematicwait;schematicdump" % q, q + "/uart_rx.sv", cwd=q)
    for what in ("[*] --> IDLE : rst", "IDLE --> START : !rx", "BITS --> STOP : n == 3'd7"):
        t.check("localparam states named: " + what, what in got, True)



# A dump of UART's state machine: IDLE, then START at 10 ns, BITS at 20 ns.
VCD_UART = """$timescale 1ns $end
$scope module uart_rx $end
$var wire 1 ! clk $end
$var wire 1 " rst $end
$var wire 1 # rx $end
$var wire 2 $ state [1:0] $end
$upscope $end
$enddefinitions $end
#0
0!
1"
1#
b0 $
#5
1!
0"
0#
#10
0!
b1 $
#15
1!
#20
0!
b10 $
#25
1!
"""


def test_state_machine_and_the_waves(t):
    import shutil
    if not shutil.which("yosys"):
        t.skip("yosys is not installed here")
    t.write("u/uart_rx.sv", UART)
    t.write("u/files.f", "uart_rx.sv\n")
    t.write("u/sim.vcd", VCD_UART)
    t.init(INIT)
    p = t.path("u")
    fsm = "workdir:%s;key:cmd+\\;open:%s/sim.vcd;frame;wavewait;key:cmd+alt+Left;command:Show the state machines;schematicwait;frame;schematicwait;" % (p, p)
    got = run(t, fsm + "frame;schematicdump;key:cmd+alt+Right;key:j;key:j;key:j;key:n;frame;key:cmd+alt+Left;frame;schematicwait;schematicdump;key:cmd+alt+Right;key:n;frame;key:cmd+alt+Left;frame;schematicwait;schematicdump", p + "/uart_rx.sv", cwd=p)
    states = re.findall(r"\| state (\w+)", got)
    t.check("the state lit follows the wave cursor: IDLE at 0, START at 10 ns, BITS at 20 ns", states, ["IDLE", "START", "BITS"])
    got = run(t, fsm + "key:g;key:w;frame;wavedump", p + "/uart_rx.sv", cwd=p)
    t.check("g w: the state signal chosen in the waves", ">uart_rx.state[1:0]" in got.split(" ;; sim.vcd")[-1], True)

def test_a_memory_file_from_the_projects_folder(t):
    """No file list: yosys runs in the project's folder, where a source's $readmemh looks, and beside the source too."""
    import shutil
    if not shutil.which("yosys"):
        t.skip("yosys is not installed here")
    t.write("m/fw/boot.hex", "00 01 02 03\n")
    t.write("m/rtl/beside.hex", "00 01 02 03\n")
    for name, file in (("boot", "fw/boot.hex"), ("near", "beside.hex")):
        t.write("m/rtl/%s.v" % name, 'module %s(input clk, input [1:0] a, output reg [7:0] q);\n  reg [7:0] r[0:3];\n  initial $readmemh("%s", r);\n  always @(posedge clk) q <= r[a];\nendmodule\n' % (name, file))
    t.init(INIT)
    p = t.path("m")
    for name in ("boot", "near"):
        got = run(t, "workdir:%s;command:Show the schematic;schematicwait;frame;schematicwait;tabsdump;toastdump" % p, p + "/rtl/%s.v" % name, cwd=p)
        t.check(name + ": its schematic", ("Schematic: " + name in got, "could not make" in got), (True, False))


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
    t.grammar("systemverilog")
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


def test_hierarchy_level_by_level(t):
    t.write("h/top.sv", "module leaf; endmodule\nmodule mid; leaf u_a(); leaf u_b(); endmodule\nmodule top; mid u_mid(); endmodule\n")
    t.write("h/files.f", "top.sv\n")
    t.init(INIT)
    p = t.path("h")
    got = run(t, "workdir:%s;command:Show the design hierarchy;frame;finddump;key:Down;key:Right;frame;finddump;key:Left;frame;finddump;key:Right;key:Down;key:Left;frame;finddump" % p, p + "/top.sv", cwd=p)
    picks = [l for l in got.split(" ;; ") if l.startswith("pick")]
    t.check("a top's first level shown, an instance with more under it marked", picks[0] if picks else "", "pick [] 2 : >\u25be top   \u25b8 u_mid : mid")
    t.check("Right: its level made", picks[1] if len(picks) > 1 else "", "pick [] 4 : \u25be top >  \u25be u_mid : mid       u_a : leaf       u_b : leaf")
    t.check("Left: closed again", picks[2] if len(picks) > 2 else "", "pick [] 2 : \u25be top >  \u25b8 u_mid : mid")
    t.check("Left on a row under another: to that one", picks[3] if len(picks) > 3 else "", "pick [] 4 : \u25be top >  \u25be u_mid : mid       u_a : leaf       u_b : leaf")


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
    shutil.rmtree(t.state(p, "waves"), ignore_errors=True)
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
    # Through the design (hdl.drivers = "design", yosys elaborating it): the
    # signal's own module's lines, and from the rest of the design what drives
    # it (the counter's flip-flops, through its port q), the names its bits
    # have elsewhere, and the design's ports that read it.
    p = waves(t)
    got = wrun(t, p, "key:cmd+alt+Left;vim:7G0f[h;command:Show the drivers and loads of the signal at the cursor;settle;frame;finddump;key:Return;frame;statusdump")
    pick = [l for l in got.split(" ;; ") if l.startswith("pick")]
    pick = pick[0] if pick else got
    t.check("n in top: its own lines first, the driver of .q(n) and the assign that reads it", pick.startswith("pick [] 9 : >drives  6: counter #(.W(4)) u_cnt (.clk(clk), .rst(rst), .en(go), .q(n)); drives  top.u_cnt  top.sv:2: always_ff @(posedge clk)"), True)
    t.check("(through the design: wired to the counter's q and to odd's bit, read by the assign and the design's output)",
            ["wired   top.odd n[0]  top.sv:5:" in pick, "wired   top.u_cnt.q  top.sv:1:" in pick, "reads   7: assign odd = n[0];" in pick, "reads   top (output n of the design)  top.sv:5:" in pick], [True] * 4)
    t.check("Enter: to the driver, n in .q(n)", "Ln 6, Col 63" in got.split(" ;; ")[-1], True)
    got = wrun(t, p, "key:j;key:j;key:j;key:g;key:shift+D;settle;frame;finddump")
    t.check("gD on top.n in the waves: the same", got.split(" ;; ")[-1] == pick, True)
    # From inside the counter: q is n in top, and odd's bit.
    got = wrun(t, p, "key:cmd+alt+Left;vim:2G0fqfq;command:Show the drivers and loads of the signal at the cursor;settle;frame;finddump")
    pick = [l for l in got.split(" ;; ") if l.startswith("pick")]
    pick = pick[0] if pick else got
    t.check("q in the counter: its always_ff, and the names its bits have in top", (pick.startswith("pick ") and "drives  2: always_ff" in pick, "wired   top.n  top.sv:5:" in pick, "wired   top.odd q[0]  top.sv:5:" in pick), (True, True, True))
    # hdl.drivers = "text": the lines of its own module alone, at once.
    t.init(INIT + 'blit.opt.hdl.drivers = "text"\n')
    got = wrun(t, p, "key:cmd+alt+Left;vim:7G0f[h;command:Show the drivers and loads of the signal at the cursor;frame;finddump")
    t.check("hdl.drivers = \"text\": driven by the counter's output q, read by the assign", "pick [] 2 : >drives  6: counter #(.W(4)) u_cnt (.clk(clk), .rst(rst), .en(go), .q(n)); reads   7: assign odd = n[0];" in got, True)


def test_a_signal_a_tool_named(t):
    # A dump of what a tool made of the design: its n_q_0 is the source's n,
    # for gD, for the values at the wave cursor and for adding it. Of two
    # made from one, neither is it.
    p = waves(t)
    t.init(INIT + 'blit.opt.hdl.drivers = "text"\n')
    t.write("w/sim.vcd", VCD.replace(" n [3:0]", " n_q_0 [3:0]"))
    got = wrun(t, p, "key:j;key:j;key:j;key:g;key:shift+D;frame;finddump")
    t.check("gD on top.n_q_0: n's drivers and loads", "pick [] 2 : >drives  6: counter" in got, True)
    got = wrun(t, p, "key:j;key:n;key:cmd+alt+Left;frame;frame;hdlvalues")
    t.check("n's value in the source", "6: clk = 0, rst = 0, go = 1, n = 0" in got, True)
    t.write("w/sim.vcd", VCD.replace(" n [3:0]", " n_0 [3:0]").replace("$var wire 4 $ n_0 [3:0] $end", "$var wire 4 $ n_0 [3:0] $end\n$var wire 4 $ n_1 [3:0] $end"))
    got = wrun(t, p, "key:j;key:n;key:cmd+alt+Left;frame;frame;hdlvalues")
    t.check("of n_0 and n_1, neither is n", ("6: clk = 0, rst = 0, go = 1" in got, "n = 0" in got), (True, False))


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


def test_another_machines_design(t):
    # A design on another machine (tests/fake-ssh.sh: "box" is here, its
    # paths ssh://box/...): its list and sources read there, the hierarchy,
    # the path map from its waves, drivers and loads, the values at the wave
    # cursor, and its schematic made by the yosys there.
    import os
    import shutil
    t.write("far/top.sv", TOP)
    t.write("far/files.f", "top.sv\n")
    t.write("far/sim.vcd", VCD)
    t.write("home/.keep", "")
    t.init(INIT)
    env = {"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("home")}
    p = "ssh://box" + t.path("far")
    def far(script, **kw):
        return run(t, "workdir:%s;remotewait;frame;%s" % (p, script), p + "/top.sv", env=env, **kw)
    got = far("command:Show the design hierarchy;settle;frame;finddump")
    t.check("the hierarchy, from the list there", got.split(" ;; ")[-1], "pick [] 2 : >\u25be top     u_cnt : counter #(.W(4))")
    t.check("said while it is read", "blit: Reading the design on box\u2026" in got, True)
    got = far("vim:7G0f[h;command:Show the drivers and loads of the signal at the cursor;settle;frame;finddump;key:Return;frame;statusdump")
    t.check("drivers and loads of n there, through the design as yosys there elaborates it", ("pick [] 9 : >drives  6: counter #(.W(4)) u_cnt (.clk(clk), .rst(rst), .en(go), .q(n)); drives  top.u_cnt  top.sv:2: always_ff" in got, "wired   top.u_cnt.q  top.sv:1:" in got), (True, True))
    t.check("Enter: there, at the driver", "box top.sv" in got.split(" ;; ")[-1] and "Ln 6, Col 63" in got.split(" ;; ")[-1], True)
    got = far("key:cmd+\\;open:%s/sim.vcd;frame;wavewait;remotewait;wavewait;key:j;key:n;key:cmd+alt+Left;settle;frame;frame;hdlvalues" % p)
    t.check("its dump's values after its lines", got.split(" ;; ")[-1].endswith("7: odd = 0, n = 0"), True)
    if shutil.which("yosys"):
        got = far("command:Show the schematic;settle;schematicwait;frame;schematicwait;schematicdump;key:l;key:l;schematicwait;key:g;key:d;settle;frame;statusdump")
        t.check("its schematic, made by the yosys there", "sub counter" in got and "u_cnt (clk en rst -> q:4)" in got, True)
        t.check("gd from it: the source there", "box top.sv" in got.split(" ;; ")[-1], True)
    # A list that names the home folder of that machine, as a shell there would.
    t.write("home/lib/far_leaf.sv", "module far_leaf; endmodule\n")
    t.write("far/files.f", "top.sv\n~/lib/far_leaf.sv\n$HOME/lib/gone.sv\n")
    got = run(t, "workdir:%s;remotewait;frame;problemswait:no such file;problemsdump" % p, p + "/files.f", env=env)
    t.check("~ and $HOME in its list: the home there", (got.count("no such file"), "@/home/lib/gone.sv" in got), (1, True))
    t.write("far/files.f", "top.sv\ngone.sv\n")
    got = run(t, "workdir:%s;remotewait;frame;problemswait:no such file;problemsdump" % p, p + "/files.f", env=env)
    t.check("its list's problems, read there", "no such file: ssh://box@/far/gone.sv" in got, True)


VHDL_LS_SAYS = """#!%s
# What vhdl_ls 0.88 says of a folder with no vhdl_ls.toml, once it is up.
import json, os, sys, tomllib

def send(m):
    d = json.dumps({"jsonrpc": "2.0", **m}).encode()
    sys.stdout.buffer.write(b"Content-Length: %%d\\r\\n\\r\\n" %% len(d) + d)
    sys.stdout.buffer.flush()

while True:
    n = 0
    while (line := sys.stdin.buffer.readline()).strip():
        if line.lower().startswith(b"content-length"):
            n = int(line.split(b":")[1])
    if not n:
        break
    m = json.loads(sys.stdin.buffer.read(n))
    if m.get("method") == "initialize":
        send({"id": m["id"], "result": {"capabilities": {}}})
    elif m.get("method") == "initialized":
        with open(os.environ["VHDL_LS_CONFIG"], "rb") as f:
            files = tomllib.load(f)["libraries"]["defaultlib"]["files"]
        for kind, text in ((1, "Library mapping is unknown due to missing vhdl_ls.toml config file in the workspace root path: No such file or directory (os error 2)"),
                           (2, "Without library mapping semantic analysis might be incorrect"), (2, "Pattern '%%s' did not match any file" %% files[1]), (1, "something else")):
            send({"method": "window/showMessage", "params": {"type": kind, "message": text}})
    elif "id" in m and "method" in m:
        send({"id": m["id"], "result": None})
"""


def test_the_vhdl_servers_list(t):
    # vhdl_ls's list, written for a folder with no vhdl_ls.toml, whatever the folder's name has in it.
    import tomllib

    t.write("bin/vhdl_ls", '#!/bin/sh\ncp "$VHDL_LS_CONFIG" "%s"\nexec cat >/dev/null\n' % t.path("list.toml"), 0o755)
    t.write("Bob's \"fpga\"/count.vhd", "entity count is end;\n")
    t.init("blit.opt.git.enabled = false\nblit.opt.lsp.enabled = true\n")
    p = t.path("Bob's \"fpga\"")
    # (The file opened after its folder: a server started for it alone gets no list.)
    run(t, "workdir:%s;open:%s/count.vhd;lspsettle;lspdump" % (p, p), cwd=p, env={"PATH": t.path("bin") + ":" + os.environ["PATH"]})
    with open(t.path("list.toml"), "rb") as f:
        libraries = tomllib.load(f)["libraries"]
    t.check("its library's files", libraries, {"defaultlib": {"files": [p + "/**/*.vhd", p + "/**/*.vhdl"]}})  # (a recent vhdl_ls refuses one named work)
    # What it says of the project's own file, not there, and of a pattern no file has is only logged; the rest is shown.
    t.write("bin/vhdl_ls", VHDL_LS_SAYS % sys.executable, 0o755)
    got = run(t, "workdir:%s;open:%s/count.vhd;messagewait:something else;frame;toastdump" % (p, p), cwd=p, env={"PATH": t.path("bin") + ":" + os.environ["PATH"]})
    t.check("what it says that blit gave it another way", [w in got for w in ("something else", "Library mapping", "semantic analysis", "did not match")], [True, False, False, False])


def test_a_large_designs_first_index(t):
    # Two hundred sources and more are read off the main loop: what needs them
    # is said to wait, and comes once they have been.
    t.write("big/files.f", "".join("rtl/m%d.sv\n" % i for i in range(220)) + "top.sv\n")
    for i in range(220):
        t.write("big/rtl/m%d.sv" % i, "module m%d(input logic a, output logic y);\n    assign y = !a;\nendmodule\n" % i)
    t.write("big/top.sv", "module top(input logic a, output logic y);\n    logic n;\n    m7 u_7(.a(a), .y(n));\n    m9 u_9(.a(n), .y(y));\nendmodule\n")
    t.init(INIT + "blit.opt.editor.modal = true\nblit.opt.hdl.drivers = \"text\"\n")
    p = t.path("big")
    got = run(t, "workdir:%s;vim:3Gfn;command:Mark the signal for debug;toastdump;settle;frame;vim::w<CR>;frame;vim:3G$Fn;command:Show the drivers and loads of the signal at the cursor;settle;frame;finddump" % p, p + "/top.sv", cwd=p)
    t.check("said while it is read", "Reading the design" in got.split(" ;; ")[0], True)
    t.check("then done", '    (* mark_debug = "true" *) logic n;\n' in open(p + "/top.sv").read(), True)
    t.check("and what comes after it", ">drives  3: m7 u_7" in got, True)
    got = run(t, "workdir:%s;command:Show the schematic;settle;schematicwait;frame;schematicwait;schematicdump" % p, p + "/top.sv", cwd=p)
    t.check("its schematic too", "u_9 (a -> y)" in got or not shutil.which("yosys"), True)
    # The checks of the file opened come once it has been read.
    t.write("big/top.sv", "module top(input logic a, output logic y);\n    logic c;\n    always_comb c <= a;\n    m7 u_7(.a(c), .y(y));\nendmodule\n")
    got = run(t, "workdir:%s;problemswait:Non-blocking;problemsdump" % p, p + "/top.sv", cwd=p)
    t.check("the checks of the file opened", "Non-blocking assignment (<=) to c" in got, True)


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


def test_drivers_after_a_comment_that_is_none(t):
    # A /* after // or in a string starts no comment: the lines after it are read.
    t.init(INIT + 'blit.opt.hdl.drivers = "text"\n')
    t.write("c/m.sv", 'module m(input logic a, output logic q);\n  logic n; // from src/*.sv\n  assign n = a;\n  initial $display("/*");\n  assign q = n; /* n\n  n */ \nendmodule\n')
    t.write("c/files.f", "m.sv\n")
    p = t.path("c")
    got = run(t, "workdir:%s;vim:2Gfn;command:Show the drivers and loads of the signal at the cursor;settle;frame;finddump" % p, p + "/m.sv", cwd=p)
    t.check("driven and read after them, and not in a comment", got.split(" ;; ")[-1].rstrip(), "pick [] 2 : >drives  3: assign n = a; reads   5: assign q = n;")


def test_drivers_over_several_lines(t):
    # A port whose direction is on the line before it; a comparison that
    # starts a line inside an expression, which drives nothing.
    t.init(INIT + 'blit.opt.hdl.drivers = "text"\n')
    t.write("s/m.sv", "module sub(input logic a, output logic\n  q);\n  assign q = a;\nendmodule\n"
                      "module m(input logic a, output logic y);\n  logic n;\n  sub u(.a(a), .q(n));\n"
                      "  always_comb\n    if (a &&\n        n <= 1)\n      y = 1;\n    else\n      y = 0;\nendmodule\n")
    t.write("s/files.f", "m.sv\n")
    p = t.path("s")
    got = run(t, "workdir:%s;vim:6Gfn;command:Show the drivers and loads of the signal at the cursor;settle;frame;finddump" % p, p + "/m.sv", cwd=p)
    t.check("driven by the instance's output, read by the comparison", got.split(" ;; ")[-1].rstrip(), "pick [] 2 : >drives  7: sub u(.a(a), .q(n)); reads   10: n <= 1)")


def test_no_values_in_comments(t):
    # The values at the wave cursor: after the signals a line names, not
    # those a comment does, of any of the languages' kinds.
    waves(t)
    t.write("w/top.sv", TOP.replace("endmodule", "/* clk and\n   rst */\n// clk\nendmodule", 1))
    p = t.path("w")
    got = wrun(t, p, "key:cmd+alt+Left;frame;frame;hdlvalues").split(" ;; ")[-1]
    lines = [l.split(":")[0] for l in got.split(" | ")]
    t.check("Verilog's: only the lines of code", lines, ["1", "2", "8", "9", "10"])


def test_drivers_in_a_state_machine(t):
    t.write("u/uart_rx.sv", UART)
    t.write("u/files.f", "uart_rx.sv\n")
    t.init(INIT)
    p = t.path("u")
    got = run(t, "workdir:%s;vim:3G0f,b;command:Show the drivers and loads of the signal at the cursor;settle;frame;finddump;key:Escape;vim:3G$b;command:Show the drivers and loads of the signal at the cursor;settle;frame;finddump" % p, p + "/uart_rx.sv", cwd=p)
    picks = [l for l in got.split(" ;; ") if l.startswith("pick")]
    t.check("state: driven where it is assigned with <= at a statement's start, read in a case, an if, an assign (== and a right-hand side)", picks[0],
            "pick [] 6 : >drives  7: if (rst) state <= IDLE; drives  8: else state <= next; reads   11: next = state; reads   12: case (state) reads   20: if (state == BITS) begin reads   26: assign valid = state == STOP;")
    t.check("next: driven by = in the case items (not by n == 3'd7), read once", picks[1],
            "pick [] 6 : >drives  11: next = state; drives  13: IDLE:  if (!rx) next = START; drives  14: START: next = BITS; drives  15: BITS:  if (n == 3'd7) next = STOP; drives  16: STOP:  next = IDLE; reads   8: else state <= next;")
    said = run(t, "workdir:%s;vim:2G$b;command:Show the drivers and loads of the signal at the cursor;frame;vim:13G0w;command:Show the drivers and loads of the signal at the cursor;frame" % p, p + "/uart_rx.sv", cwd=p)
    said = [l for l in said.split(" ;; ") if l.startswith("blit: ")]
    t.check("a type's name (state_t): said to be a type, not listed as a signal", said[0] if said else "", "blit: state_t is a type in uart_rx, not a signal")
    t.check("an enum's value (IDLE): said to be its type's", said[1] if len(said) > 1 else "", "blit: IDLE is a value of state_t, not a signal")


def cached_tables(t):
    """What blit wrote of tables in its cache, anywhere under the test's folder."""
    import os

    return [f for d, _, names in os.walk(t.path(".")) for f in names if os.path.basename(d) == "reports" and f.startswith("table-")]


def test_reports(t):
    # The Report view (tests/reports: Vivado 2026.2's utilization and timing
    # summary of the Basys 3 blink, a Radiant .mrp, nextpnr's utilisation,
    # yosys's stat): its tables listed (and Cmd+Shift+V), gO its sections,
    # Enter on a table's line that table in the table view.
    import os
    import shutil
    t.init(INIT + "blit.opt.editor.modal = true\n")
    for f in ("util.rpt", "timing.rpt", "blink.mrp", "nextpnr.summary", "yosys.rpt"):
        shutil.copy(os.path.join(t.here, "reports", f), t.path(f))

    def tables(f):
        return run(t, "frame;command:Show the report's tables;frame;finddump", t.path(f)).split(" ;; ")[-1]

    t.check("Vivado's utilization: its heading block, each numbered section's tables", tables("util.rpt").startswith(
        "pick [] 12 : >Summary  \u00b7 8 rows, line 3 1. Slice Logic  \u00b7 9 rows, line 32 1.1 Summary of Registers by Type  \u00b7 10 rows, line 52"), True)
    t.check("its timing summary: boxed headings, columns under dashes", "Design Timing Summary  \u00b7 1 row" in tables("timing.rpt") and "Clock Summary  \u00b7 1 row" in tables("timing.rpt"), True)
    t.check("a .mrp: its Design Summary, used out of available", tables("blink.mrp"), "pick [] 2 : >Summary  \u00b7 5 rows, line 3 Design Summary  \u00b7 5 rows, line 12")
    t.check("nextpnr's utilisation", tables("nextpnr.summary"), "pick [] 1 : >Device utilisation  \u00b7 4 rows, line 2")
    t.check("yosys's stat: its counts and its cells", tables("yosys.rpt"), "pick [] 2 : >blink  \u00b7 3 rows, line 3 blink: cells  \u00b7 3 rows, line 6")
    got = run(t, "frame;vim:gO;frame;finddump", t.path("util.rpt")).split(" ;; ")[-1]
    t.check("gO: its sections", got.startswith("pick [] 12 : >Table of Contents 1. Slice Logic   1.1 Summary of Registers by Type 2. Slice Logic Distribution"), True)
    got = run(t, "frame;vim:/Slice LUTs;key:Return;key:Return;tablewait;frame;tabledump;tabsdump;frame;statusdump", t.path("util.rpt"))
    t.check("the status bar: named as its tab is", got.split(" ;; ")[-1].split(" |")[0], "Report: util.rpt \u00b7 1. Slice Logic")
    got = " ;; ".join(got.split(" ;; ")[:-1])
    t.check("Enter on a table's line: that table, to sort and filter", got.split(" ;; ")[-2], "Report: util.rpt \u00b7 1. Slice Logic 9 rows 6 cols | cursor 1,1 | sorted Util% down | cols Site TypeT Used# Fixed# Prohibited# Available# Util%. | rows 4:Slice Registers,28,0,0,41600,0.07 5:Register as Flip Flop,28,0,0,41600,0.07 1:Slice LUTs,7,0,0,20800,0.03 2:LUT as Logic,7,0,0,20800,0.03 9:Unique Control Sets,1,,0,8150,0.01")
    t.check("named by the report and its section", got.split(" ;; ")[-1], "util.rpt | Report: util.rpt \u00b7 1. Slice Logic")
    got = run(t, "frame;vim:/Slice LUTs;key:Return;key:Return;tablewait;frame;key:j;key:j;key:Return;frame;tabledump:opened;statusdump", t.path("util.rpt")).split(" ;; ")
    t.check("Enter on a row that names nothing in a design: its line in the report", got[-1].split(" Spaces")[0], "NORMAL util.rpt | Ln 35, Col 1")
    t.check("nothing of them written to blit's cache", cached_tables(t), [])
    got = run(t, "frame;vim:3G;key:Return;tablewait;frame;tabledump", t.path("nextpnr.summary")).split(" ;; ")[-1]
    t.check("nextpnr's, used of available", got.split(" | rows ")[-1], "4:SB_GB,1,8,12 1:ICESTORM_LC,35,7680,0 2:ICESTORM_RAM,0,32,0 3:SB_IO,2,256,0")


def test_rows_added(t):
    # Rows handed to a table tab as a feature hands them (rowtable.hpp),
    # sorted by value, each with an ID (from 100, in the order given): more
    # come while it is open. The cursor stays on its row, and Enter gives the
    # row's ID whatever its place.
    t.init(INIT)
    f = t.write("a.txt", "a\n")

    def rows(script):
        return run(t, "tablerows:a 5,b 9,c 1;tablewait;frame;" + script, f).split(" ;; ")

    got = rows("tabledump;key:j;tablerows:+d 7,e 20;tablewait;frame;tabledump;key:Return")
    t.check("sorted as it opens", got[0], "Rows 3 rows 2 cols | cursor 1,1 | sorted value down | cols nameT value# | rows 2:b,9 1:a,5 3:c,1")
    t.check("rows added take their places, the cursor on the row it was on", got[2], "Rows 5 rows 2 cols | cursor 4,1 | sorted value down | cols nameT value# | rows 5:e,20 2:b,9 4:d,7 1:a,5 3:c,1")
    t.check("Enter there: that row's ID", got[3], "entered: 100 a")
    got = rows("tablerows:+d 7,e 20;tablewait;frame;key:g;key:g;key:Return;key:s;tablewait;key:g;key:g;key:Return")
    t.check("Enter on an added row, and after another sort", got[1:], ["entered: 104 e", "entered: 100 a"])
    got = rows("key:f;frame;text:a;key:Return;tablewait;frame;tablerows:+a 2,z 3;tablewait;frame;tabledump;key:j;key:Return")
    t.check("added under a filter: those that pass", got[-2].split(" | ")[0] + " | " + got[-2].split(" | rows ")[-1], "Rows 5 rows 2 cols (2 shown) | 1:a,5 4:a,2")
    t.check("Enter on one of them", got[-1], "entered: 103 a")
    got = rows("key:ctrl+v;key:j;tablerows:+e 20;tablewait;frame;tabledump;key:Escape;frame;tablewait;frame;tabledump")
    t.check("while a block is chosen: after it", [g.split(" | rows ")[-1] for g in got[1:]], ["2:b,9 1:a,5 3:c,1", "4:e,20 2:b,9 1:a,5 3:c,1"])


def test_results(t):
    # What an FPGA build came to, read as its task's run ends: on its row,
    # set against the task's run before (kept in blit's cache, so the first
    # run after a start has one), and "Show the run's results" in the Docs
    # tab. Vivado 2026.2's reports of the Basys 3 blink (tests/reports), then
    # a second run's with two more LUTs and less slack; nextpnr's --report
    # JSON (in the shape common/kernel/report.cc writes it; its figures not
    # the log's, so that which was read shows) beside its log; Radiant's
    # .mrp; yosys's stat in a run's output.
    import os
    import shutil

    t.init(INIT)
    rep = os.path.join(t.here, "reports")
    P = t.path("fpga")
    os.makedirs(P + "/runs/impl_1")
    t.write("second/util.rpt", open(os.path.join(rep, "util.rpt")).read().replace("| Slice LUTs              |    7 |", "| Slice LUTs              |    9 |"))
    t.write("second/timing.rpt", open(os.path.join(rep, "timing.rpt")).read().replace("7.416", "6.900"))
    svg = os.path.join(t.here, "images", "shapes.svg")
    t.write("fpga/nextpnr-ice40", '#!/bin/sh\ncat "%s/output/nextpnr-pass.txt"\ncp "%s/nextpnr-report.json" report.json\ncp "%s" placed.svg\ncp "%s" routed.svg\n' % (t.here, rep, svg, svg), 0o755)
    first = 'cp "%s/util.rpt" "%s/timing.rpt" runs/impl_1/' % (rep, rep)
    tasks = [
        {"label": "Implement", "command": "if [ -e .ran ]; then cp \"%s\"/*.rpt runs/impl_1/; else %s; touch .ran; fi" % (t.path("second"), first), "kind": "synthesis"},
        {"label": "Place", "command": "./nextpnr-ice40 --hx1k --package tq144 --json blink.json --pcf blink.pcf --report report.json"},
        {"label": "Map", "command": 'cp "%s/blink.mrp" .' % rep, "kind": "synthesis"},
        {"label": "Synth", "command": 'cat "%s/yosys.rpt"' % rep, "kind": "synthesis"},
        {"label": "Checks", "command": 'cp "%s/power.rpt" "%s/methodology.rpt" "%s/cdc.rpt" runs/impl_1/' % (rep, rep, rep), "kind": "synthesis"},
        {"label": "Crossing", "command": 'sed "s/^CDC-3  Info    /CDC-1  Critical/" "%s/cdc.rpt" >runs/impl_1/cdc.rpt' % rep, "kind": "synthesis"},
    ]
    import json

    t.write("fpga/.blit/tasks.json", json.dumps({"tasks": tasks}))

    def aged():
        # (what the runs before wrote made a minute old, as a real build's
        # would be: a run's reports are those written since a moment before
        # it started, and these runs come a second apart)
        import time

        for d, _, names in os.walk(P):
            for n in names:
                os.utime(os.path.join(d, n), (time.time() - 60, time.time() - 60))

    def row(task, more=""):
        aged()
        got = run(t, "workdir:%s;buildsettle;buildrun:%s;buildwait;resultswait;builddump%s" % (P, task, more), cwd=P)
        return re.sub(r"^.*(\(last: )", r"\1", got.split(" ;; ")[-1])

    t.check("Vivado's reports: the design's slacks, its LUTs' and registers' use", row("Implement"), "(last: 0) (WNS +7.416 ns, TNS +0.000 ns, WHS +0.280 ns · LUT 0.03%, FF 0.07%)")
    t.check("the next run (blit started again): set against that one", row("Implement"), "(last: 0) (WNS +6.900 ns (-0.516), TNS +0.000 ns, WHS +0.280 ns · LUT 0.04% (+2), FF 0.07%)")
    got = run(t, "workdir:%s;buildsettle;buildrun:Implement;buildwait;resultswait;command:Show the run's results;frame;vim:gg;frame;docdump:80" % P, cwd=P)
    page = re.sub(r" +", " ", got[got.find("Docs: Results"):]).split(" ;; ")
    t.check("the Results page: its tab", page[0], "Docs: Results: Implement")
    page = "\n".join(page)
    for what, line in (
        ("the tool, the part and the stage", "Vivado · xc7a35tcpg236-1 · Routed"),
        ("the design's slacks", "| Design | [+6.900](fpga:setup) | +0.000 | [+0.280](fpga:hold) | +0.000 | 0 |"),
        ("each clock's, and the frequency asked for", "| sys_clk | [+6.900](fpga:setup:1) | +0.000 | [+0.280](fpga:hold:1) | 100.000 | |"),
        ("each resource: used, available, %, the run before's, the change", "| Slice LUTs | 9 | 20800 | 0.04% | 9 | |"),
        ("a main kind none of which is used, still listed", "| Block RAM Tile | 0 | 50 | 0% | 0 | |"),
        ("where it was read from", "- runs/impl_1/timing.rpt"),
    ):
        t.check("the Results page: " + what, line in page, True)

    def table(task, at, more):
        aged()
        return run(t, "workdir:%s;buildsettle;buildrun:%s;buildwait;resultswait;command:Show the run's results;frame;vim:/%s;key:Return;key:Return;tablewait;frame;tabledump%s" % (P, task, at, more), cwd=P).split(" ;; ")

    got = table("Implement", "Slice LUTs", ";key:j;key:Return;frame;statusdump")
    t.check("Enter on its resources: a table, the most used first", (got[-2].split(" 7 rows")[0], got[-2].split(" | ")[2], got[-2].split(" | rows ")[1].split(" 2:")[0]),
            ("Results: Implement \u00b7 Resources", "sorted % down", "7:BUFGCTRL,1,32,3.1 6:Bonded IOB,2,106,1.9"))
    t.check("Enter on a row of it: the report's line that says it", re.search(r"\w+\.rpt \| Ln \d+", got[-1]) is not None, True)
    got = table("Implement", "sys_clk", ";key:Return;frame;statusdump")
    t.check("a clock no source declares: its line in the timing report", (got[-2].split(" 1 rows")[0], "timing.rpt | Ln 154," in got[-1]), ("Results: Implement \u00b7 Clocks", True))
    got = table("Place", "ICESTORM_LC", ";key:Return;frame;statusdump")
    t.check("nextpnr's: the resources, the most used first", got[-2].split(" | rows ")[-1].split(" ")[0].split(",")[0], "3:SB_GB")
    t.check("and their place in its --report", "report.json | Ln 15," in got[-1], True)
    t.write("fpga/top.sv", "module top(input logic clk);\nendmodule\n")
    t.write("fpga/files.f", "top.sv\n")
    got = table("Place", "clk", ";key:Return;frame;statusdump")
    t.check("nextpnr's clock: declared in the design's source", (got[-2].split(" 1 rows")[0], "top.sv | Ln 1, Col 24" in got[-1]), ("Results: Place \u00b7 Clocks", True))
    os.remove(P + "/top.sv"), os.remove(P + "/files.f")
    t.check("nothing of those tables written to blit's cache", cached_tables(t), [])
    t.check("nextpnr's --report JSON over its log", row("Place"), "(last: 0) (clk 130.5 MHz, slack +75.67 ns · LUT 8.6%)")
    aged()
    got = run(t, "workdir:%s;buildsettle;buildrun:Place;buildwait;resultswait;command:Show the routed design;frame;imagewait;frame;imagedump;tabsdump" % P, cwd=P).split(" ;; ")
    t.check("nextpnr's --routed-svg: shown as a picture, in a tab of its own", "ready SVG 40x30" in got[-2] and "Routed: Place" in got[-1], True)
    t.check("a Lattice map report", row("Map"), "(last: 0) (LUT 0.13%, FF 0.09%)")
    t.check("yosys's stat in the run's output: its cells, counted", row("Synth"), "(last: 0) (LUT 2, FF 28)")
    # Vivado 2026.2's report_power, report_methodology and report_cdc
    # (tests/reports/README.md): the power, and the rules each check found
    # broken, on the row and the page.
    t.check("power, crossings and methodology on the row", row("Checks"), "(last: 0) (0.098 W · CDC clean, methodology 38 warnings)")
    got = run(t, "workdir:%s;buildsettle;buildrun:Checks;buildwait;resultswait;command:Show the run's results;frame;vim:gg;frame;docdump:80" % P, cwd=P)
    page = "\n".join(re.sub(r" +", " ", got[got.find("Docs: Results"):]).split(" ;; "))
    for what, line in (
        ("the power", "| Now | 0.098 | 0.026 | 0.072 | 25.5 |"),
        ("how far to trust it", "Vivado's confidence in it: Low"),
        ("a crossing's rule", "| [CDC-3](fpga:rule:CDC-3) | Info | 1-bit synchronized with ASYNC_REG property | 9 | |"),
        ("a methodology rule", "| [TIMING-18](fpga:rule:TIMING-18) | Warning | Missing input or output delay | 32 | |"),
    ):
        t.check("the Results page: " + what, line in page, True)
    t.check("a crossing that is not safe: on the row", "(CDC 9 critical" in row("Crossing"), True)
    got = run(t, "workdir:%s;buildsettle;command:Show the run's results;frame;toastdump;tabsdump" % P, cwd=P)
    t.check("none run in this session: the reports the builds left in the project", ("No FPGA build's results yet" in got, "Docs: Results: fpga" in got), (False, True))
    # A run that writes a timing report alone, its paths and no summary of it.
    import json as js

    text = open(os.path.join(rep, "timing.rpt")).read()
    at = text.index("Slack (")
    t.write("alone/paths.rpt", "| Tool Version : Vivado v.2026.2\n| Command      : report_timing -max_paths 2\n\nTiming Report\n\n" + text[at:].split("\nMin Delay Paths")[0])
    t.write("alone/.blit/tasks.json", js.dumps({"tasks": [{"label": "Paths", "command": "mkdir -p out; cp paths.rpt out/", "kind": "synthesis"}]}))
    A = t.path("alone")
    os.utime(A + "/paths.rpt", (1e9, 1e9))
    got = run(t, "workdir:%s;buildsettle;buildrun:Paths;buildwait;resultswait;command:Show the timing paths;frame;timingdump" % A, cwd=A)
    t.check("a run that writes timing paths alone: they are kept", "Paths" in got.split(" ;; ")[-1] and "no paths" not in got.split(" ;; ")[-1], True)


BLINK = """module blink (input wire clk, output wire led);
    reg [25:0] n = 0;
    always @(posedge clk) n <= n + 26'd1;
    assign led = n[25];
endmodule
"""

VCD_BLINK = """$timescale 1ns $end
$scope module blink $end
$var wire 1 ! clk $end
$var wire 26 " n [25:0] $end
$var wire 1 # led $end
$upscope $end
$enddefinitions $end
#0
0!
b0 "
0#
#5
1!
b1 "
"""


def test_results_entries(t):
    # Enter on an entry of the results page: a slack's path in the Timing
    # tab, a resource's use by module, an instance's module in the sources,
    # a rule's first message in its report, the run's errors in Problems.
    import json
    import os
    import shutil

    t.init(INIT)
    rep = os.path.join(t.here, "reports")
    P = t.path("cause")
    t.write("cause/files.f", "top.v\n")
    t.write("cause/top.v", "module mul (input clk, output reg p);\n  always @(posedge clk) p <= ~p;\nendmodule\nmodule top (input clk, output q);\n  mul u_mul (.clk(clk), .p(q));\nendmodule\n")
    t.write("made/power.rpt", open(os.path.join(t.here, "power", "vivado.rpt")).read().replace("| blink |", "| top   |").replace("|   u0  |", "| u_mul |"))
    t.write("made/hierarchy.rpt", "| Tool Version : Vivado v.2026.2\n| Command      : report_utilization -hierarchical\n| Design       : top\n| Design State : Routed\n\n1. Utilization by Hierarchy\n\n"
            "+----------+--------+------------+------------+---------+------+-----+--------+--------+------------+\n"
            "| Instance | Module | Total LUTs | Logic LUTs | LUTRAMs | SRLs | FFs | RAMB36 | RAMB18 | DSP Blocks |\n"
            "+----------+--------+------------+------------+---------+------+-----+--------+--------+------------+\n"
            "| top      | (top)  |          7 |          7 |       0 |    0 |  28 |      0 |      0 |          0 |\n"
            "|   u_mul  | mul    |          5 |          5 |       0 |    0 |  20 |      0 |      0 |          0 |\n"
            "+----------+--------+------------+------------+---------+------+-----+--------+--------+------------+\n")
    tasks = [
        {"label": "Vivado", "command": 'cp "%s/util.rpt" "%s/timing.rpt" "%s/methodology.rpt" "%s/cdc.rpt" "%s"/*.rpt .; echo "ERROR: [DRC UCIO-1] Unconstrained Logical Port"; echo "WARNING: [Synth 8-7080] Parallel synthesis criteria is not met"' % (rep, rep, rep, rep, t.path("made")), "kind": "synthesis"},
        {"label": "Nextpnr", "command": 'cp "%s/nextpnr-report.json" report.json' % rep, "kind": "synthesis"},
    ]
    t.write("cause/.blit/tasks.json", json.dumps({"tasks": tasks}))
    page = "workdir:%s;buildsettle;buildrun:%s;buildwait;resultswait;command:Show the run's results;frame;vim:gg;frame;"

    def entry(task, at, dump):
        for n in os.listdir(P):
            if n.endswith((".rpt", ".json")):
                os.remove(os.path.join(P, n))
        return run(t, (page % (P, task)) + "vim:/fpga:%s;key:Return;key:Return;frame;usewait;frame;%s" % (at, dump), cwd=P).split(" ;; ")[-1]

    timing = entry("Vivado", "setup:1", "timingdump")
    t.check("a clock's slack: its worst path, opened", ("Timing: the last run of Vivado | " in timing, "| \u25be   +7.416 ns" in timing, "| \u25b8   +0.280 ns" in timing), (True, True, True))
    timing = entry("Vivado", "hold)", "timingdump")
    t.check("the hold slack: hold's", ("| \u25b8   +7.416 ns" in timing, "| \u25be   +0.280 ns" in timing), (True, True))
    timing = entry("Nextpnr", "setup", "timingdump")
    t.check("nextpnr's clock: its path", ("Timing: the last run of Nextpnr | " in timing, "| \u25be  +75.670 ns" in timing), (True, True))
    t.check("a rule: its first message, past the summary", "Ln 65," in entry("Vivado", "rule:TIMING-18", "statusdump"), True)
    t.check("a crossing's", "Ln 27," in entry("Vivado", "rule:CDC-3", "statusdump"), True)
    used = entry("Vivado", "use:FF", "usedump")
    t.check("the registers used: each module's, the registers first", (re.search(r"\|module +LUT +FF +BRAM", used) is not None, re.search(r"u_mul +mul +5 +20 +71\.4%", used) is not None), (True, True))
    there = entry("Vivado", "module:1", "statusdump")
    t.check("an instance's power: the instance in the sources", ("top.v" in there, re.search(r"Ln 5,", there) is not None), (True, True))
    there = entry("Vivado", "module:2", "statusdump")
    t.check("one the sources do not have: its row of the report", ("power.rpt" in there, "Ln 74," in there), (True, True))
    shown = entry("Vivado", "errors", "problemsdump")
    t.check("the run's errors: the first picked in Problems", re.search(r">E [^|]*Unconstrained Logical Port", shown) is not None, True)
    for n in os.listdir(P):
        if n.endswith((".rpt", ".json")):
            os.remove(os.path.join(P, n))
    # The reports a build left, with no run of blit's.
    shutil.copy(os.path.join(rep, "timing.rpt"), P + "/timing.rpt")
    got = run(t, "workdir:%s;buildsettle;command:Show the run's results;frame;vim:/fpga:hold:;key:Return;key:Return;frame;timingdump" % P, cwd=P).split(" ;; ")[-1]
    t.check("the reports in the project: their path", ("Timing: timing.rpt | " in got, "| \u25be   +0.280 ns" in got), (True, True))


def test_timing(t):
    # The Timing tab: the worst paths of the report in front (Vivado 2026.2's
    # timing summary of the Basys 3 blink; nextpnr's --report JSON, its
    # critical path in the shape common/kernel/report.cc writes), else of
    # the last FPGA build. Enter opens a path's hops and goes to a hop's
    # place in the sources; gd, g w (its registers to the waves); Right and
    # Left, F8.
    import os
    import shutil

    t.init(INIT + "blit.opt.editor.modal = true\n")
    t.write("b/blink.v", BLINK)
    t.write("b/files.f", "blink.v\n")
    t.write("b/sim.vcd", VCD_BLINK)
    p = t.path("b")
    rep = os.path.join(t.here, "reports")
    shutil.copy(os.path.join(rep, "timing.rpt"), p + "/timing.rpt")
    shutil.copy(os.path.join(rep, "nextpnr-report.json"), p + "/report.json")
    show = "workdir:%s;frame;command:Show the timing paths;frame;" % p
    got = run(t, show + "timingdump", p + "/timing.rpt", cwd=p).split(" ;; ")[-1]
    for what, part in (
        ("its tab, named by the report", "Timing: timing.rpt | "),
        ("a heading over the columns, the bar's legend", "|   Slack        Logic/Route  Logic  Route  Delay  Needs  Levels     From          To           Clock    (\u2588 logic \u2591 routing, in ns) | "),
        ("setup's paths, then hold's", "| Setup \u00b7 1 path | "),
        ("a path: its slack, logic against routing, levels, start and end, clock",
         "\u25b8   +7.416 ns  \u2588\u2588\u2588\u2588\u2588\u2588\u2588\u2588\u2591\u2591   2.034  0.550  2.584 10.000   7 levels  n_reg[1]/C  \u2192 n_reg[25]/D  sys_clk"),
        ("hold's, its requirement 0", "| Hold \u00b7 1 path | \u25b8   +0.280 ns  \u2588\u2588\u2588\u2588\u2588\u2588\u2588\u2591\u2591\u2591   0.252  0.133  0.385  0.000  "),
    ):
        t.check("the Timing tab: " + what, part in got, True)
    got = run(t, show + "vim:3G;key:Return;frame;timingdump", p + "/timing.rpt", cwd=p).split(" ;; ")[-1]
    t.check("Enter on a path: its hops, each its delay, the time after it, the pin and the cell's type", "| \u25be   +7.416 ns" in got and "|       +0.456  5.616  n_reg[1]/Q  FDRE (Prop_fdre_C_Q) | " in got and "|       +0.550  6.166  n_reg[1]  net (fo=2, routed) | " in got, True)
    got = run(t, show + "vim:3G;key:Return;frame;vim:4G;key:Return;frame;statusdump", p + "/timing.rpt", cwd=p).split(" ;; ")[-1]
    t.check("Enter on a hop: the register's declaration in the sources", "blink.v | Ln 2," in got, True)
    # A board's design: most of its ports have no timing constraint, and
    # Vivado's report ends with those paths, "Slack: inf", in sections whose
    # headings read as a path's fields.
    shutil.copy(os.path.join(rep, "timing-unconstrained.rpt"), p + "/board.rpt")
    got = run(t, show + "timingdump;vim:9G;key:Return;frame;timingdump", p + "/board.rpt", cwd=p).split(" ;; ")
    for what, part in (
        ("each section's clock its own", "| Setup \u00b7 1 path | \u25b8   +5.483 ns  \u2588\u2588\u2591\u2591\u2591\u2591\u2591\u2591\u2591\u2591   0.828  3.191  4.019 10.000   3 levels  count_reg[31]/C \u2192 count_reg[1]/R  sys_clk_pin |  | Hold \u00b7 1 path | "),
        ("the last before the unconstrained ones too", "scan_reg[11]/C  \u2192 scan_reg[11]/D  sys_clk_pin |  | "),
        ("those no constraint times, apart: no slack, their delay", "| Not constrained \u00b7 5 paths, with a delay but none to keep to | \u25b8        - ns  \u2588\u2588\u2588\u2588\u2588\u2591\u2591\u2591\u2591\u2591   4.959  4.306  9.265      -  "),
        ("the longest first, then the shortest delays", "led[8]          at most 9.265 ns | "),
        ("(a min delay's)", "an[1]           at least 1.931 ns | "),
    ):
        t.check("a board's report: " + what, part in got[-2], True)
    t.check("a board's report: the hops of a path that starts at a pin, at no clock",
            "| \u25be        - ns" in got[-1] and "|       +0.000  0.000  sw[8] (IN) | " in got[-1] and "|       +4.306  5.761  led_OBUF[8]  net (fo=1, routed) | " in got[-1], True)
    got = run(t, show + "timingdump;vim:3G;key:g;key:d;frame;statusdump", p + "/report.json", cwd=p).split(" ;; ")
    t.check("nextpnr's: the slack from the clock's constraint", "| Setup \u00b7 1 path | \u25b8  +75.670 ns  \u2588\u2588\u2588\u2588\u2591\u2591\u2591\u2591\u2591\u2591   2.983  4.680  7.663 83.333   1 level   n_SB_DFFE_Q_7_DFFLC/O \u2192 n_SB_DFFE_Q_DFFLC/I0" in got[-2], True)
    t.check("gd on its path: where the net into its end is made (yosys's src)", "blink.v | Ln 3, Col 32" in got[-1], True)
    got = run(t, "key:cmd+\\;open:%s/sim.vcd;frame;wavewait;key:cmd+alt+Left;%svim:3G;key:g;key:w;frame;wavedump" % (p, show), p + "/timing.rpt", cwd=p)
    t.check("g w on a path: its registers in the waves", ">blink.n[25:0]" in got.split(" ;; sim.vcd")[-1], True)
    got = run(t, "workdir:%s;frame;command:Show the timing paths;frame;toastdump" % p, p + "/blink.v", cwd=p)
    t.check("none in front and no build yet: said", "No timing paths" in got, True)
    # Right opens a path's hops and Left closes them; F8 goes to the next path that fails (hold's, here made to).
    got = run(t, show + "vim:3G;key:Right;frame;timingdump;key:Left;frame;timingdump", p + "/timing.rpt", cwd=p).split(" ;; ")
    t.check("Right on a path: its hops", "| \u25be   +7.416 ns" in got[-2] and "n_reg[1]/Q  FDRE" in got[-2], True)
    t.check("Left: closed again", "| \u25b8   +7.416 ns" in got[-1] and "n_reg[1]/Q  FDRE" not in got[-1], True)
    t.write("b/failing.rpt", open(p + "/timing.rpt").read().replace("Slack (MET) :             0.280ns", "Slack (VIOLATED) :        -0.280ns"))
    got = run(t, "workdir:%s;frame;command:Show the timing paths;frame;key:F8;frame;timingdump;vimdump" % p, p + "/failing.rpt", cwd=p).split(" ;; ")
    # (The cursor's place by Vim's: the Timing tab, a view, has none in the status bar.)
    t.check("F8: the path that fails, opened, the cursor on it", "| Hold \u00b7 1 path, 1 failing | \u25be   -0.280 ns" in got[-2] and re.search(r"\| 6:\d+ \|", got[-1]) is not None, True)
    got = run(t, show + "key:F8;frame;toastdump", p + "/timing.rpt", cwd=p)
    t.check("F8 with none failing: said", "No path fails timing" in got, True)
    # A build of make's in build/ after a Vivado project's: the newer report, though the older is the summary.
    os.makedirs(p + "/build")
    os.makedirs(p + "/v.runs/impl_1")
    shutil.copy(p + "/timing.rpt", p + "/v.runs/impl_1/top_timing_summary_routed.rpt")
    shutil.copy(p + "/failing.rpt", p + "/build/timing.rpt")
    newest = "workdir:%s;frame;command:Show the timing paths;frame;timingdump" % p
    os.utime(p + "/v.runs/impl_1/top_timing_summary_routed.rpt", (1.7e9, 1.7e9))
    t.check("the last build's report, not an older summary", "Timing: timing.rpt | " in run(t, newest, p + "/blink.v", cwd=p), True)
    os.utime(p + "/v.runs/impl_1/top_timing_summary_routed.rpt", (1.9e9, 1.9e9))
    t.check("the summary where it is the newer", "Timing: top_timing_summary_routed.rpt | " in run(t, newest, p + "/blink.v", cwd=p), True)
    os.utime(p + "/build/timing.rpt", (1.9e9 + 20, 1.9e9 + 20))
    t.check("the summary of two written by one build", "Timing: top_timing_summary_routed.rpt | " in run(t, newest, p + "/blink.v", cwd=p), True)
    if shutil.which("yosys"):
        got = run(t, show + "vim:3G;key:g;key:s;schematicwait;frame;schematicwait;frame;schematicwait;schematicdump", p + "/timing.rpt", cwd=p)
        t.check("g s on a path: the gate view, a cone back from the register it ends at", re.search(r"Gates: \d+ of \d+ cells, back from n\b", got) is not None, True)


PINS_TOP = """module top (input wire clk, input wire btn, input wire [1:0] sw, output wire [3:0] led);
    assign led = {sw, btn, clk};
endmodule
"""

PINS_XDC = """## Basys 3
set_property PACKAGE_PIN W5 [get_ports clk]
set_property IOSTANDARD LVCMOS33 [get_ports clk]
set_property -dict { PACKAGE_PIN U16   IOSTANDARD LVCMOS33 } [get_ports {led[0]}]
set_property -dict { PACKAGE_PIN E19   IOSTANDARD LVCMOS18 } [get_ports {led[1]}]
set_property PACKAGE_PIN U16 [get_ports {led[2]}]
set_property IOSTANDARD LVCMOS33 [get_ports {sw[*]}]
set_property PACKAGE_PIN V17 [get_ports {nothere}]
set_property PACKAGE_PIN W4 \\
    [get_ports btn]
create_clock -period 10.000 [get_ports clk]
"""

PINS_CSV = "pin,bank,site,tile,pin_function\nA1,,,,GND\nA2,15,IOB_X0Y1,LIOB33_X0Y1,IO_L1P_T0_15\nE19,14,,,IO_L3N_T0_DQS_EMCCLK_14\nU16,14,,,IO_L23N_T3_A02_D18_14\nV17,14,,,IO_L19N_T3_A09_D25_VREF_14\nW4,34,,,VCCO_34\nW5,34,,,IO_L12P_T1_MRCC_34\n"


def test_pins(t):
    # The Pins tab: the top's ports a row a bit, what the constraint files
    # set (the dictionary form, a pattern, a line continued), the checks
    # (in the Problems tab too), the package's balls (its package_pins.csv
    # in blit's cache, prjxray-db's form); Enter to the line that set a
    # pin; a on a port, then Enter on a ball, puts it there.
    t.init(INIT + "blit.opt.editor.modal = true\n")
    t.write("pins/top.sv", PINS_TOP)
    t.write("pins/files.f", "top.sv\n")
    t.write("pins/top.xdc", PINS_XDC)
    t.write("pins/build.tcl", "read_xdc top.xdc\nsynth_design -top top -part xc7a35tcpg236-1\n")
    t.write("cache/parts/xc7a35tcpg236-1.csv", PINS_CSV)
    p = t.path("pins")
    show = "workdir:%s;frame;command:Show the pins;frame;" % p
    got = run(t, show + "pintabdump", p + "/top.sv", cwd=p).split(" ;; ")[-1]
    t.check("its tab: the top and the part", got.startswith("Pins: top · xc7a35tcpg236-1 | "), True)
    for what, pat in (
        ("a port: its pin, I/O standard, bank and line", r"\| clk +in +W5 +LVCMOS33 +34 +top\.xdc:2 \|"),
        ("the dictionary form", r"\| led\[0\] +out +U16 +LVCMOS33 +14 +top\.xdc:4 \|"),
        ("a pattern's I/O standard, and no pin", r"\| sw\[1\] +in +- +LVCMOS33 "),
        ("a line continued", r"\| btn +in +W4 .*top\.xdc:9 \|"),
    ):
        t.check("Pins: " + what, re.search(pat, got) is not None, True)
    # (Its text can be read: each bank in a colour the theme has, with no file on show that uses the syntax's. An ink never set is black.)
    run(t, show + "frame;settle;frame;shotnow:%s" % t.path("pins.bmp"), cwd=p)
    with open(t.path("pins.bmp"), "rb") as f:
        shot = f.read()
    px = shot[struct.unpack_from("<I", shot, 10)[0]:]
    t.check("no black text", sum(max(c) < 10 for c in zip(px[0::4], px[1::4], px[2::4])), 0)
    # (The simulation's list, its testbench the top.)
    t.write("pins/top_tb.sv", "module top_tb;\n    logic clk = 0;\n    top dut (.clk(clk), .btn(1'b0), .sw(2'b0), .led());\nendmodule\n")
    t.write("pins/files.f", "--top top_tb\ntop.sv\ntop_tb.sv\n")
    t.check("its top, of a simulation's list: the design, not the testbench", run(t, show + "pintabdump", p + "/top.sv", cwd=p).split(" ;; ")[-1].startswith("Pins: top \u00b7 xc7a35tcpg236-1 | "), True)
    t.write("pins/files.f", "top.sv\n")
    os.remove(p + "/top_tb.sv")
    for what in (
        "nothere is not a port of top  top.xdc:8",
        "W4 is VCCO_34, not a user I/O  top.xdc:9",
        "led[3] has no pin",
        "led[2] and led[0] are both on U16  top.xdc:4",
        "Bank 14 has LVCMOS18 (led[1]) and LVCMOS33 (led[0]): two voltages  top.xdc:4",
    ):
        t.check("Pins: the check " + what, "| " + what in got, True)
    t.check("Pins: the package's grid, a port's initial on its ball", "|   W        b c" in got, True)
    got = run(t, show + "vim:2G;key:Return;frame;statusdump", p + "/top.sv", cwd=p).split(" ;; ")[-1]
    t.check("Enter on a port: the line that set its pin", re.search(r"top\.xdc \|.* Ln 2,", got) is not None, True)
    got = run(t, show + "vim:6G;key:a;frame;key:l;frame;key:Return;frame;pintabdump;toastdump", p + "/top.sv", cwd=p).split(" ;; ")
    dump = next((l for l in got if l.startswith("Pins: ")), "")
    t.check("a, then Enter on a ball: the port put there", re.search(r"\| led\[3\] +out +A2 +15 +top\.xdc:12 \|", dump) is not None and "led[3] has no pin" not in dump, True)
    t.check("a, then Enter on a ball: said", any("led[3] on A2 in top.xdc" in l for l in got), True)
    got = run(t, show + "vim:6G;key:a;frame;key:Escape;frame;key:l;frame;key:a;frame;finddump;text:led[3];key:Return;frame;pintabdump", p + "/top.sv", cwd=p).split(" ;; ")
    t.check("a on a ball, no port chosen: a list of the ports", any(l.startswith("pick [] ") and "led[3]  (no pin yet)" in l for l in got), True)
    t.check("the one taken put there", re.search(r"\| led\[3\] +out +A2 ", got[-1]) is not None, True)
    t.check("the grid's legend", "\u00b7 free I/O (by bank)" in dump, True)
    # A ball another port is on: asked first, to swap them or put it there anyway (a package with A3 beside A2).
    t.write("cache/parts/xc7a35tcpg236-1.csv", PINS_CSV.replace("E19,", "A3,15,,,IO_L1N_T0_15\nE19,"))
    clash = show + "vim:6G;key:a;frame;key:l;frame;key:Return;frame;vim:4G;key:a;frame;key:l;frame;key:l;frame;key:Return;frame;vim:4G;key:a;frame;key:h;frame;key:Return;frame;"
    got = run(t, clash + "finddump", p + "/top.sv", cwd=p)
    t.check("a ball another port is on: asked", "Swap them: led[3] to A3 Put sw[1] on A2 anyway (both on it) Leave it" in got, True)
    got = run(t, clash + "key:Return;frame;pintabdump", p + "/top.sv", cwd=p).split(" ;; ")
    dump = next((l for l in got if l.startswith("Pins: ")), "")
    t.check("a ball another port is on: swapped", re.search(r"\| sw\[1\] +in +A2 .*\| led\[3\] +out +A3 ", dump) is not None, True)
    # A ball after free ones in its row, each a dot of two bytes: the cursor put on its mark (as a click puts it) is on that ball.
    t.write("cache/parts/xc7a35tcpg236-1.csv", PINS_CSV.replace("E19,", "A3,15,,,IO_L1N_T0_15\nA4,15,,,IO_L2P_T0_15\nA5,15,,,IO_L2N_T0_15\nE19,"))
    t.write("pins/top.xdc", PINS_XDC + "set_property PACKAGE_PIN A5 [get_ports {sw[1]}]\n")
    got = run(t, show + "vim:/ A  ;key:Return;vim:fs;frame;key:Return;frame;statusdump;pintabdump", p + "/top.sv", cwd=p)
    t.check("the cursor on a mark after free balls: that ball said, and Enter to its line", ("| A5 \u00b7 IO_L2N_T0_15 \u00b7 bank 15 \u00b7 sw[1]" in got, re.search(r"top\.xdc \|.* Ln 12,", got) is not None), (True, True))
    got = run(t, show + "vim:4G;key:a;frame;vimdump", p + "/top.sv", cwd=p)
    t.check("a, on a port whose ball is after free ones: the cursor on its mark", re.search(r"\| \d+:17 \|   A  - \u00b7 \u00b7 \u00b7 s", got) is not None, True)



def test_pins_of_a_bus_as_wide_as_a_parameter(t):
    # A bus of a parameter's width is its bits, as the constraints name them; one of a package's constant has those they name.
    t.write("cache/parts/xc7a35tcpg236-1.csv", PINS_CSV)
    t.write("wide/build.tcl", "set part xc7a35tcpg236-1\n")
    t.write("wide/top.sv", "module top #(parameter int N = 2)(input logic [pkg::K-1:0] sw, output logic [N-1:0] led);\nendmodule\n")
    t.write("wide/top.xdc", "set_property PACKAGE_PIN E19 [get_ports {led[1]}]\nset_property PACKAGE_PIN V17 [get_ports {sw[0]}]\n")
    t.init(INIT)
    p = t.path("wide")
    got = run(t, "workdir:%s;frame;command:Show the pins;frame;pinswait;frame;pintabdump" % p, p + "/top.sv", cwd=p)
    t.check("a row a bit", re.findall(r"\| (\w+\[\d\]) +(?:in|out) +(\S+) ", got), [("sw[0]", "V17"), ("led[1]", "E19"), ("led[0]", "-")])
    t.check("none said not to be a port; the one with no pin said", ("is not a port" in got, "led[0] has no pin" in got), (False, True))


def test_pins_of_a_vhdl_top(t):
    # VHDL's names are the same in any case: the ports as the entity writes them, and as the constraints do.
    t.write("cache/parts/xc7a35tcpg236-1.csv", PINS_CSV)
    t.write("vpins/build.tcl", "set part xc7a35tcpg236-1\n")
    t.write("vpins/echo.vhd", "entity echo is port (Clk, RsRx : in bit; LED : out bit_vector(1 downto 0)); end entity;\narchitecture r of echo is begin LED(0) <= RsRx; end;\n")
    t.write("vpins/echo.xdc", "set_property PACKAGE_PIN W5 [get_ports Clk]\nset_property PACKAGE_PIN E19 [get_ports {LED[1]}]\nset_property PACKAGE_PIN U16 [get_ports {LED[0]}]\nset_property IOSTANDARD LVCMOS33 [get_ports LED]\n")
    t.init(INIT)
    p = t.path("vpins")
    got = run(t, "workdir:%s;frame;command:Show the pins;frame;pinswait;frame;pintabdump" % p, p + "/echo.vhd", cwd=p)
    t.check("each port on its pin", re.findall(r"\| (clk|led\[\d\]) +(?:in|out) +(\w+) ", got), [("clk", "W5"), ("led[1]", "E19"), ("led[0]", "U16")])
    t.check("none said not to be a port; the one with no pin said", ("is not a port" in got, "rsrx has no pin" in got), (False, True))
    got = run(t, "workdir:%s;frame;click:@1,42;frame;command:Go to the port's declaration in the RTL;settle;frame;statusdump" % p, p + "/echo.xdc", cwd=p)
    t.check("from its name as the entity writes it to its declaration", "echo.vhd" in got.split(" ;; ")[-1], True)


def test_lint_of_vhdl_that_needs_other_files(t):
    # GHDL given what the file needs, in order, from anywhere in the design, and not the testbench that needs it (which it could not read first).
    t.write("v/src/top.vhd", "use work.types.all;\nentity top is end;\narchitecture r of top is begin end;\n")
    t.write("v/src/zz_types.vhd", "package types is end;\n")
    t.write("v/src/a_tb.vhd", "entity a_tb is end;\narchitecture s of a_tb is begin u : entity work.top; end;\n")
    t.write("v/tb/top_tb.vhd", "entity top_tb is end;\narchitecture s of top_tb is begin u : entity work.top; end;\n")
    t.write("bin/ghdl", "#!/bin/sh\nfor f; do :; done\nshift 3\necho \"$f:1:1:warning: read: $(for g; do printf '%s ' \"${g##*/}\"; done)\" >&2\n", 0o755)
    t.init(INIT)
    p = t.path("v")
    env = {"PATH": t.path("bin") + ":" + os.environ.get("PATH", "")}
    for file, want in (("src/top.vhd", "zz_types.vhd top.vhd"), ("tb/top_tb.vhd", "zz_types.vhd top.vhd top_tb.vhd")):
        got = run(t, "workdir:%s;open:%s/%s;problemswait:Lint (ghdl);scandump" % (p, p, file), cwd=p, env=env)
        t.check(file, re.findall(r"read: ([^|;]*vhd)", got)[-1:], [want])


def test_pins_from_prjxray(t):
    # A 7-series part with no pins in blit's cache: its package_pins.csv
    # fetched from prjxray-db the first time it is shown (here a file://
    # one, BLIT_PRJXRAY_URL), another speed grade's where the part's own is
    # not there, and kept in the cache; a part prjxray-db has not got, said.
    t.init(INIT + "blit.opt.editor.modal = true\n")
    t.write("pins/top.sv", PINS_TOP)
    t.write("pins/files.f", "top.sv\n")
    t.write("pins/top.xdc", PINS_XDC)
    t.write("pins/build.tcl", "synth_design -top top -part xc7a35tcpg236-2\n")
    t.write("prjxray/artix7/xc7a35tcpg236-1/package_pins.csv", PINS_CSV)
    p = t.path("pins")
    got = run(t, "workdir:%s;frame;command:Show the pins;frame;pinswait;frame;pintabdump;toastdump" % p, p + "/top.sv", cwd=p)
    dump = next((l for l in got.split(" ;; ") if l.startswith("Pins: ")), "")
    t.check("fetched: the package's grid", "|   W        b c" in dump, True)
    t.check("fetched: said", "xc7a35tcpg236-2: %d pins, from prjxray-db" % (len(PINS_CSV.strip().splitlines()) - 1) in got, True)
    t.check("kept in the cache", os.path.exists(t.path("cache/parts/xc7a35tcpg236-2.csv")), True)
    t.write("pins/build.tcl", "synth_design -top top -part xc7s25csga324-1\n")
    got = run(t, "workdir:%s;frame;command:Show the pins;frame;pinswait;frame;pintabdump;toastdump" % p, p + "/top.sv", cwd=p)
    t.check("one prjxray-db has not got: said", "Could not fetch xc7s25csga324-1's pins from prjxray-db" in got, True)
    t.check("one prjxray-db has not got: no package", "No package for xc7s25csga324-1" in got, True)


def test_pins_from_vivado(t):
    # "Read the part's pins from Vivado": the package's pins asked of
    # Vivado's Tcl session (get_package_pins of the part), kept in blit's
    # cache. Only where Vivado is installed.
    import glob
    import shutil

    if not shutil.which("vivado") and not glob.glob("/tools/Xilinx/*/Vivado/bin/vivado") and not glob.glob("/opt/Xilinx/*/Vivado/bin/vivado"):
        t.skip("Vivado is not installed here")
    # (Its license is in its owner's home: another account's Vivado stops at once.)
    vivado = shutil.which("vivado") or sorted(glob.glob("/tools/Xilinx/*/Vivado/bin/vivado") + glob.glob("/opt/Xilinx/*/Vivado/bin/vivado"))[-1]
    t.write("license.tcl", "exit\n")
    said = subprocess.run([vivado, "-mode", "batch", "-nojournal", "-nolog", "-source", t.path("license.tcl")], cwd=t.dir, env=dict(os.environ, **t.env), stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True).stdout
    if "valid license was not found" in said:
        t.skip("Vivado has no license here")
    t.env.pop("BLIT_VIVADO_HOMES")
    t.init(INIT + "blit.opt.editor.modal = true\n")
    t.write("pins/top.sv", PINS_TOP)
    t.write("pins/files.f", "top.sv\n")
    # (on the real part W4 is a user I/O, IO_L12N_T1_MRCC_34: btn on V6, one of bank 34's VCCO pins)
    t.write("pins/top.xdc", PINS_XDC.replace("PACKAGE_PIN W4", "PACKAGE_PIN V6"))
    t.write("pins/build.tcl", "synth_design -top top -part xc7a35tcpg236-1\n")
    p = t.path("pins")
    got = run(t, "workdir:%s;frame;command:Show the pins;frame;command:Read the part's pins from Vivado;pinswait;frame;pintabdump;command:End the Tcl session;frame" % p, p + "/top.sv", cwd=p)
    dump = next((l for l in got.split(" ;; ") if l.startswith("Pins: ")), "")
    t.check("the part's pins from Vivado: the banks of the pins set", re.search(r"\| clk +in +W5 +LVCMOS33 +34 ", dump) is not None, True)
    t.check("the part's pins from Vivado: V6 is power, not a user I/O", "V6 is VCCO_34, not a user I/O" in dump, True)


PINS_VIVADO = r"""#!/usr/bin/env tclsh
# A stand-in for the few of Vivado's commands that say a part's pins.
proc say {what} { set f [open $::env(LOG) a]; puts $f $what; close $f }
proc get_parts {args} { return [lindex $args end] }
proc current_design {} { if {![info exists ::design]} { error "No open design" }; return $::design }
proc link_design {args} { set ::design netlist_EMPTY; say opened }
proc close_design {} { unset ::design; say closed }
proc get_package_pins {} { return {W5 V6} }
proc get_property {what of} { return [dict get {NAME,W5 W5 BANK,W5 34 PIN_FUNC,W5 IO_L12P_T1_MRCC_34 NAME,V6 V6 BANK,V6 34 PIN_FUNC,V6 VCCO_34} $what,$of] }
fconfigure stdout -buffering line
set buf ""
while {[gets stdin line] >= 0} {
    append buf $line "\n"
    if {[info complete $buf]} { set cmd $buf; set buf ""; uplevel #0 $cmd }
}
"""


def test_pins_from_a_stand_in(t):
    # The same of a stand-in, on any machine: the design of the part alone
    # that it makes to ask is closed again (else the floorplan and the
    # schematic would be read from that, not from the routed checkpoint).
    if not shutil.which("tclsh"):
        return t.skip("tclsh is not installed here")
    t.init(INIT + "blit.opt.editor.modal = true\n")
    t.write("bin/vivado", PINS_VIVADO, 0o755)
    t.write("pins/top.sv", PINS_TOP)
    t.write("pins/files.f", "top.sv\n")
    t.write("pins/top.xdc", PINS_XDC.replace("PACKAGE_PIN W4", "PACKAGE_PIN V6"))
    t.write("pins/build.tcl", "synth_design -top top -part xc7a35tcpg236-1\n")
    # (A core of Vivado's catalog has constraints of its own, for its ports.)
    t.write("pins/ip/ila_0/ila_0.xci", "{}")
    t.write("pins/ip/ila_0/ila_0_ooc.xdc", "create_clock -period 10 [get_ports aclk]\nset_property PACKAGE_PIN A1 [get_ports aclk]\n")
    p = t.path("pins")
    env = {"PATH": t.path("bin") + os.pathsep + t.env["PATH"], "LOG": t.path("log")}
    dump = t.once("workdir:%s;frame;command:Show the pins;frame;command:Read the part's pins from Vivado;pinswait;frame;pintabdump" % p, p + "/top.sv", cwd=p, env=env)[-1]
    t.check("the part's pins from it", re.search(r"\| clk +in +W5 +LVCMOS33 +34 ", dump) is not None and "V6 is VCCO_34, not a user I/O" in dump, True)
    t.check("the design it made to ask closed again", open(t.path("log")).read(), "opened\nclosed\n")
    t.check("an IP's own constraints are not the project's", "aclk" in dump, False)


TCL_HELPERS = r"""proc twice {n} {
    return [expr {2 * $n}]
}
proc get_cells {args} { return [list u_cnt/q_reg {u_cnt/odd name}] }
proc report_util {} { puts "+------+------+\n| Site | Used |\n+------+------+\n| LUT  | 7    |\n+------+------+" }
"""


def test_tcl_console(t):
    # The Tcl console, with tclsh as the tool (Vivado's and yosys's shells
    # are Tcl's too): lines of a .tcl file sent with no session yet start
    # one, then go; what is typed is sent with Enter, its result under it,
    # an error in the error ink; a get_ command's list of objects a line
    # each; a report_ command's tables opened in the Report view; Tab
    # completes a command's name from the session's own; a tool that is
    # not installed is said to be not, and where.
    import shutil

    if not shutil.which("tclsh"):
        t.skip("tclsh is not installed here")
    t.init(INIT + "blit.opt.editor.modal = true\n")
    P = t.path("tcl")
    t.write("tcl/helpers.tcl", TCL_HELPERS)
    got = run(
        t,
        "workdir:%s;vim:ggVG;command:Send the lines to the Tcl console;frame;text:tclsh;key:Return;frame;tclwait;"
        "text:twice 21;key:Return;tclwait;text:get_cells;key:Return;tclwait;text:report_util;key:Return;tclwait;text:error {it broke};key:Return;tclwait;"
        "text:twi;key:Tab;tclwait;frame;tcldump" % P,
        P + "/helpers.tcl",
        cwd=P,
    )
    dump = got.split(" ;; ")[-1]
    t.check("its tool, running", dump.startswith("tclsh running | tclsh on "), True)
    parts = dump.split(" | ")
    for what, line in (
        ("the file's lines sent as one command (its first line, and an ellipsis)", "% proc twice {n} { …"),
        ("a command typed, and its result", "% twice 21 | 42"),
        ("a get_ command's objects, a line each, and how many", "@u_cnt/q_reg | @u_cnt/odd name | 2 cells"),
        ("a report: printed, and opened in the Report view", "| LUT  | 7    | | +------+------+ | (opened as a report)"),
        ("an error", "% error {it broke} | !it broke"),
    ):
        t.check("the Tcl console: " + what, line in dump, True)
    t.check("Tab: the command's name completed", parts[-1], "> twice ")
    # A command that takes a while: its lines as they come, the time it has
    # run in the prompt's place, each line once when it ends.
    got = run(t, "workdir:%s;command:Open the Tcl console…;text:tclsh;key:Return;frame;tclwait;text:foreach x {first wait second} {if {$x eq \"wait\"} {if {[flush stdout] eq \"\"} {after 2500}} else {puts $x}};key:Return;"
                 "tclsays:| first |;frame;tcldump;tclwait;frame;tcldump" % P, cwd=P)
    during, after = got.split(" ;; ")[-2], got.split(" ;; ")[-1]
    t.check("while it runs: its first line, and for how long", (" | first | " in during, during.split(" | ")[-1].startswith("running 0:0")), (True, True))
    t.check("as it ends: each line once, the prompt back", (after.count(" | first | "), " | second | " in after, after.split(" | ")[-1]), (1, True, "> "))
    # Ctrl+C: tclsh would end at an interrupt, so none is sent: whether to end
    # the session is asked, and Return is not a yes.
    got = run(t, "workdir:%s;command:Open the Tcl console…;text:tclsh;key:Return;frame;tclwait;text:if {\"[puts going][flush stdout]\" eq \"\"} {after 15000};key:Return;"
                 "tclsays:| going |;key:ctrl+c;tclsays:| Ended;frame;asked;askeddefault;tcldump" % P, cwd=P).split(" ;; ")
    t.check("a tool that takes no interrupt: asked", got[-3:-1], ["tclsh cannot stop a command and go on: end its session? What it has open (a design, a checkpoint) is lost.", "Cancel"])
    t.check("and ended by a yes", got[-1].startswith("tclsh ended") and got[-1].split(" | ")[-2:] == ["Ended", "> "], True)
    # A command that writes a timing report (a build script's report_timing_summary -file): named, Enter opens it, its paths in the Timing tab.
    with open(os.path.join(t.here, "reports", "timing.rpt")) as f:
        t.write("tcl/timing_src.txt", f.read())
    t.write("tcl/rep.tcl", "file mkdir build\nfile copy -force timing_src.txt build/post_route_timing.rpt\n")
    got = run(t, "workdir:%s;command:Open the Tcl console…;text:tclsh;key:Return;frame;tclwait;text:source rep.tcl;key:Return;tclwait;frame;tcldump;timingdump" % P, cwd=P)
    t.check("a report a command wrote: named", "@wrote build/post_route_timing.rpt (its paths in the Timing tab)" in got, True)
    t.check("and its paths in the Timing tab", "Timing" in got.split(" ;; ")[-1] and "no paths" not in got.split(" ;; ")[-1], True)
    # Another command typed before the one that writes it has ended: named all the same.
    os.remove(P + "/build/post_route_timing.rpt")
    t.write("tcl/slow.tcl", "source rep.tcl\nafter 1000\n")
    got = run(t, "workdir:%s;command:Open the Tcl console…;text:tclsh;key:Return;frame;tclwait;text:source slow.tcl;key:Return;wait:400;text:puts next;key:Return;tclwait;frame;tcldump" % P, cwd=P)
    t.check("a report written while another command waits: named, once", got.split(" ;; ")[-1].count("@wrote build/post_route_timing.rpt"), 1)
    # Lines sent with no session, then no tool chosen: they are not run by the one started later.
    t.write("tcl/late.tcl", "puts {should not run}\n")
    got = run(t, "workdir:%s;command:Send the lines to the Tcl console;frame;key:Escape;frame;command:Open the Tcl console…;text:tclsh;key:Return;frame;tclwait;"
                 "text:puts later;key:Return;tclwait;frame;tcldump" % P, P + "/late.tcl", cwd=P)
    t.check("lines called off at the chooser are not run later", ("should not run" in got.split(" ;; ")[-1], "later" in got.split(" ;; ")[-1]), (False, True))
    # A Vivado session with something open is ended by yes alone, not by Return; the routed checkpoint is found on another machine too.
    t.write("bin/vivado", "#!/bin/sh\nexec tclsh \"$@\"\n", 0o755)
    t.write("tcl/build/post_route.dcp", "")
    env = {"PATH": t.path("bin") + ":" + os.environ["PATH"]}
    got = run(t, "workdir:%s;command:Open the Tcl console…;text:Vivado;key:Return;frame;tclwait;command:Open the Tcl console…;text:tclsh;key:Return;frame;tclwait;askeddefault" % P, cwd=P, env=env)
    t.check("End it: Return is Cancel's", got.split(" ;; ")[-1], "Cancel")
    far = "ssh://box" + P
    got = run(t, "workdir:%s;remotewait;frame;command:Open the routed checkpoint in the Tcl console;settle;frame;tclwait;frame;tcldump;toastdump" % far, cwd=P,
              env=dict(env, BLIT_SSH=os.path.join(t.here, "fake-ssh.sh"), BLIT_FAKE_HOME=t.path("home")))
    t.check("another machine's routed checkpoint", '% open_checkpoint "build/post_route.dcp"' in got, True)
    got = run(t, "workdir:%s;command:Open the Tcl console…;text:Radiant;key:Return;frame;tclwait:has ended;frame;tcldump" % P, cwd=P)
    t.check("a tool not installed: said, and where", "!The session has ended: radiantc is not installed on " in got, True)
    # (Its first line: the folder in the home folder as "~", as it is shown elsewhere.)
    got = run(t, "workdir:%s;command:Open the Tcl console…;text:tclsh;key:Return;frame;tclwait;frame;tcldump" % P, cwd=P, env={"HOME": t.dir})
    t.check("the folder it runs in: ~ for the home folder", "tclsh on %s, in ~/tcl" % t.machine in got, True)


# Vivado's Tcl shell as the ILA tab talks to it, with a Basys 3 on its
# cable (an ILA of five probes): a tclsh that reads commands as Vivado's
# shell does, its hw_ commands answering from a table of properties, each
# set_property written to $ILA_LOG, a capture copying $ILA_CSV.
FAKE_VIVADO = r"""#!/usr/bin/env tclsh
array set ::prop {
    PART,xc7a35t_0 xc7a35t
    PROBES.FILE,xc7a35t_0 {}
    CONTROL.DATA_DEPTH,hw_ila_1 1024
    CONTROL.WINDOW_COUNT,hw_ila_1 1
    CONTROL.TRIGGER_POSITION,hw_ila_1 0
    STATUS.CORE_STATUS,hw_ila_1 IDLE
}
foreach {name width} {count 8 wrap 1 phase 2 sum 12 sw_q 4} {
    set ::prop(NAME,$name) $name
    set ::prop(WIDTH,$name) $width
    set ::prop(DISPLAY_RADIX,$name) HEX
    set ::prop(COMPARATOR_COUNT,$name) 1
    set ::prop(TRIGGER_COMPARE_VALUE,$name) [expr {$width % 4 == 0 ? "eq$width'h[string repeat X [expr {$width / 4}]]" : "eq$width'b[string repeat X $width]"}]
}
unset ::prop(TRIGGER_COMPARE_VALUE,sum)
proc note {s} { set f [open $::env(ILA_LOG) a]; puts $f $s; close $f }
proc open_hw_manager {} {}
proc current_hw_server {} { if {![info exists ::server]} { return "" }; return localhost:3121 }
proc connect_hw_server {args} { set ::server 1 }
proc current_hw_target {} { if {![info exists ::target]} { return "" }; return $::target }
proc get_hw_targets {args} { return localhost:3121/xilinx_tcf/Digilent/210183A8F2C1A }
proc open_hw_target {t} { set ::target $t }
proc get_hw_devices {args} { return xc7a35t_0 }
proc current_hw_device {args} { return xc7a35t_0 }
proc refresh_hw_device {args} {}
proc program_hw_devices {d} { if {[info exists ::env(ILA_NO_PROGRAM)]} { error "the bitstream is for another part" }; note "program $::prop(PROGRAM.FILE,$d)" }
proc get_hw_ilas {args} { return hw_ila_1 }
proc get_hw_probes {args} { if {![string match -* [lindex $args 0]]} { return [lindex $args 0] }; if {[lindex $args end] eq "hw_vio_1"} { return {sw led_on duty} }; return {count phase sum sw_q wrap} }
proc get_hw_vios {args} { return hw_vio_1 }
proc refresh_hw_vio {args} { note "refresh_hw_vio $args" }
proc commit_hw_vio {args} { note "commit_hw_vio $args" }
foreach {name kind width radix value} {sw INPUT 4 HEX A led_on OUTPUT 1 BINARY 0 duty OUTPUT 8 UNSIGNED 12} {
    set ::prop(NAME,$name) $name
    set ::prop(WIDTH,$name) $width
    set ::prop(${kind}_VALUE,$name) $value
    set ::prop(${kind}_VALUE_RADIX,$name) $radix
}
proc get_property {name obj} { if {![info exists ::prop($name,$obj)]} { error "no property $name on $obj" }; return $::prop($name,$obj) }
proc set_property {name value obj} { if {$name eq "CONTROL.DATA_DEPTH" && $value == 3} { error "3 is not a depth it has" }; set ::prop($name,$obj) $value; note "set_property $name $value $obj" }
proc run_hw_ila {args} { if {[info exists ::env(ILA_DIES)]} { exit 1 }; note "run_hw_ila $args" }
proc wait_on_hw_ila {args} {}
proc upload_hw_ila_data {ila} { return hw_ila_data_1 }
proc write_hw_ila_data {args} { file copy -force $::env(ILA_CSV) [lindex $args end-1] }
fconfigure stdout -buffering line
set buf ""
while {[gets stdin line] >= 0} {
    append buf $line "\n"
    if {[info complete $buf]} { set cmd $buf; set buf ""; uplevel #0 $cmd }
}
"""


def test_ila(t):
    # The ILA tab, with Vivado's Tcl session (a stand-in: no board here):
    # the probes file the project has, each probe's trigger, the settings;
    # Right steps the operator, Enter types a value or a setting, each sent
    # as set_property; r arms and waits, the capture written in the ila/
    # blit keeps for the project (its state folder) and opened in a wave tab at its trigger; p
    # programs with the .bit beside the probes file.
    import os
    import shutil

    if not shutil.which("tclsh"):
        return t.skip("tclsh is not installed here")
    t.init(INIT)
    P = t.path("ila")
    t.write("ila/build/ila_top.ltx", "{}\n")
    t.write("ila/build/ila_top.bit", "bits\n")
    t.write("ila/rtl/ila_top.v", "module ila_top; endmodule\n")
    t.write("bin/vivado", FAKE_VIVADO, 0o755)
    log = t.path("ila.log")
    env = {"PATH": t.path("bin") + ":" + os.environ["PATH"], "ILA_LOG": log, "ILA_CSV": os.path.join(t.here, "wave", "ila_one.csv")}
    show = "workdir:%s;frame;command:Show the ILA;frame;ilawait;frame;" % P
    got = run(t, show + "iladump", P + "/rtl/ila_top.v", env=env).split(" ;; ")[-1]
    t.check("its tab: the ILA, the FPGA and the part", got.startswith("ILA: hw_ila_1 | hw_ila_1 · xc7a35t_0 (xc7a35t) · IDLE | Probes ila_top.ltx · bitstream ila_top.bit | "), True)
    for what, pat in (
        ("a probe: its bits and any", r"\| count +8 +any \|"),
        ("one bit", r"\| wrap +1 +any \|"),
        ("a probe for data only", r"\| sum +12 +data \|"),
        ("the samples", r"\| Samples +1024 \|"),
        ("the trigger position", r"\| Trigger at +0 \|"),
    ):
        t.check("ILA: " + what, re.search(pat, got) is not None, True)
    t.check("ILA: the probes file given to Vivado", "set_property PROBES.FILE %s/build/ila_top.ltx xc7a35t_0" % P in open(log).read(), True)
    # Right on count (the cursor starts on the first probe): == 0, then Enter, 0x40.
    open(log, "w").close()
    got = run(t, show + "key:Right;ilawait;frame;key:Return;frame;text:0x40;key:Return;frame;ilawait;frame;iladump", P + "/rtl/ila_top.v", env=env).split(" ;; ")[-1]
    t.check("Right, then Enter and a value: the trigger", re.search(r"\| count +8 +== 0x40 \|", got) is not None, True)
    t.check("each sent as set_property", "".join(l for l in open(log) if l.startswith("set_property")), "set_property PROBES.FILE {0}/build/ila_top.ltx xc7a35t_0\nset_property FULL_PROBES.FILE {0}/build/ila_top.ltx xc7a35t_0\nset_property TRIGGER_COMPARE_VALUE eq8'h00 count\nset_property TRIGGER_COMPARE_VALUE eq8'h40 count\n".format(P))
    # A setting: the trigger position.
    open(log, "w").close()
    got = run(t, show + "key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Down;key:Return;frame;text:100;key:Return;frame;ilawait;frame;iladump", P + "/rtl/ila_top.v", env=env).split(" ;; ")[-1]
    t.check("Enter on a setting: typed, sent", "set_property CONTROL.TRIGGER_POSITION 100 hw_ila_1" in open(log).read() and re.search(r"\| Trigger at +100 \|", got) is not None, True)
    # r: armed, captured, opened at its trigger; listed.
    open(log, "w").close()
    lines = [l for l in t.once(show + "key:r;ilawait;frame;iladump;frame;wavewait;wavedump", P + "/rtl/ila_top.v", size="1400x900", env=env) if not l.startswith("[")]
    dump = next((l for l in lines if l.startswith("ILA: ")), "")
    t.check("r: armed and waited for", "run_hw_ila hw_ila_1" in open(log).read().split("\n"), True)  # (after the probes file each new session sets)
    t.check("the capture kept for the project", os.path.exists(t.state(P, "ila", "capture-001.csv")), True)
    t.check("said, and listed", "| Captured: capture-001.csv |" in dump and re.search(r"\| Captures \| capture-001\.csv +\d\d:\d\d:\d\d", dump) is not None, True)
    # In a later session, one kept from before: when it was made.
    made = time.mktime((2026, 1, 2, 3, 4, 5, 0, 0, -1))
    os.utime(t.state(P, "ila", "capture-001.csv"), (made, made))
    got = run(t, show + "iladump", P + "/rtl/ila_top.v", env=env).split(" ;; ")[-1]
    t.check("one of an earlier day: its date and time", re.findall(r"capture-001\.csv.*", got), ["capture-001.csv     2026-01-02 03:04:05"])
    wave = next((l for l in lines if l.startswith("capture-001.csv: ")), "")
    t.check("opened in a wave tab, the cursor at the trigger", wave.startswith("capture-001.csv: read, cursor 100"), True)
    # t: at once; the next number. p: programmed with the .bit.
    open(log, "w").close()
    run(t, show + "key:t;ilawait;frame;command:Show the ILA;frame;ilawait;frame;key:p;ilawait;frame;iladump", P + "/rtl/ila_top.v", env=env)  # (the capture opens its waves in front: the ILA tab again for p)
    said = open(log).read()
    t.check("t: captured at once", "run_hw_ila -trigger_now hw_ila_1" in said and os.path.exists(t.state(P, "ila", "capture-002.csv")), True)
    t.check("p: programmed with the .bit beside the probes file", "program %s/build/ila_top.bit" % P in said, True)
    # What Vivado refuses stays said after the state is read again, till
    # something works.
    depth = show + "key:Down;" * 6 + "key:Return;frame;text:3;key:Return;frame;ilawait;frame;iladump"
    refused = "| Vivado: 3 is not a depth it has |"
    got = run(t, depth + ";key:Return;frame;text:2048;key:Return;frame;ilawait;frame;iladump", P + "/rtl/ila_top.v", env=env).split(" ;; ")
    t.check("a setting refused: said, until one is taken", (refused in got[-2], refused in got[-1], re.search(r"\| Samples +2048 \|", got[-1]) is not None), (True, False, True))
    got = run(t, show + "key:p;ilawait;frame;iladump", P + "/rtl/ila_top.v", env=dict(env, ILA_NO_PROGRAM="1")).split(" ;; ")[-1]
    t.check("programming that failed: said", "| Vivado: the bitstream is for another part |" in got, True)
    # Vivado gone while it waits for the trigger: the wait is over, and
    # what is asked next is answered too.
    got = run(t, show + "key:r;ilawait;frame;iladump;key:t;ilawait;frame;iladump", P + "/rtl/ila_top.v", env=dict(env, ILA_DIES="1")).split(" ;; ")
    ended = "| Vivado: the session has ended |"
    t.check("Vivado gone during a capture: said, and no longer waiting", (ended in got[-2], ended in got[-1]), (True, True))
    # Another tool's session, running a command: asked before it is ended.
    busy = "workdir:%s;command:Open the Tcl console…;text:tclsh;key:Return;frame;tclwait;%sframe;command:Show the ILA;frame;ilawait;frame;asked;iladump"
    got = run(t, busy % (P, "text:after 20000;key:Return;"), P + "/rtl/ila_top.v", env=env)
    t.check("a busy session: asked first", "End the tclsh session, which is running a command, to start Vivado's?" in got, True)
    got = run(t, busy % (P, ""), P + "/rtl/ila_top.v", env=env)
    t.check("one with nothing under way: not", ("End the tclsh" in got, "ILA: hw_ila_1 |" in got), (False, True))
    # The VIO's probes, in the same tab: an input read from the FPGA, the
    # outputs as set; Enter on a one-bit output flips it, on a wider one
    # types its value; each set and committed.
    open(log, "w").close()
    vio = "workdir:%s;frame;command:Show the VIO probes;frame;ilawait;frame;" % P
    got = run(t, vio + "iladump", P + "/rtl/ila_top.v", env=env).split(" ;; ")[-1]
    for what, pat in (
        ("its heading", r"\| VIO hw_vio_1 \|"),
        ("an input, read", r"\| sw +4 +in +0xA \|"),
        ("a one-bit output", r"\| led_on +1 +out +0b0 \|"),
        ("a wider output", r"\| duty +8 +out +12 \|"),
    ):
        t.check("VIO: " + what, re.search(pat, got) is not None, True)
    t.check("VIO: its inputs read from the FPGA", "refresh_hw_vio hw_vio_1" in open(log).read(), True)
    open(log, "w").close()
    got = run(t, vio + "key:Down;key:Return;frame;ilawait;frame;key:Down;key:Return;frame;text:0x40;key:Return;frame;ilawait;frame;iladump", P + "/rtl/ila_top.v", env=env).split(" ;; ")[-1]
    said = open(log).read()
    t.check("VIO: Enter on a one-bit output flips it, committed", "set_property OUTPUT_VALUE 1 led_on" in said and "commit_hw_vio led_on" in said and re.search(r"\| led_on +1 +out +0b1 \|", got) is not None, True)
    t.check("VIO: a value typed for a wider one, in its radix", "set_property OUTPUT_VALUE_RADIX HEX duty" in said and "set_property OUTPUT_VALUE 40 duty" in said and re.search(r"\| duty +8 +out +0x40 \|", got) is not None, True)


HIER = """Copyright 1986-2026 Xilinx, Inc. All Rights Reserved.
---------------------------------------------------------------------------------------------------------
| Tool Version : Vivado v.2026.2 (lin64)
| Design       : top
| Command      : report_utilization -hierarchical -file top_utilization_hierarchical_placed.rpt
---------------------------------------------------------------------------------------------------------

Utilization Design Information

Table of Contents
-----------------
1. Utilization by Hierarchy

1. Utilization by Hierarchy
---------------------------

+------------+---------+------------+------------+---------+------+-----+
|  Instance  |  Module | Total LUTs | Logic LUTs | LUTRAMs | SRLs | FFs |
+------------+---------+------------+------------+---------+------+-----+
| top        |   (top) |          5 |          5 |       0 |    0 |   4 |
|   u_cnt    | counter |          4 |          4 |       0 |    0 |   4 |
+------------+---------+------------+------------+---------+------+-----+

+------------------+---------------+--------+
|     Net Name     |  Driver Type  | Fanout |
+------------------+---------------+--------+
| u_cnt/q_reg[2]/Q | FDRE          |      3 |
+------------------+---------------+--------+
"""


def test_report_cell_to_the_design(t):
    # gd on a cell of a report's table: what it names in the design's
    # sources (the HDL path map, as Enter on a word in the report).
    t.write("r/top.sv", TOP)
    t.write("r/files.f", "top.sv\n")
    t.write("r/hier.rpt", HIER)
    t.init(INIT + "blit.opt.editor.modal = true\n")
    p = t.path("r")
    got = run(t, "workdir:%s;frame;vim:/u_cnt;key:Return;key:Return;tablewait;frame;tabledump;key:j;key:g;key:d;frame;tabsdump;statusdump" % p, p + "/hier.rpt", cwd=p)
    t.check("the hierarchy's table opened", got.split(" ;; ")[-3].split(" | ")[3], "cols InstanceT ModuleT Total LUTs# Logic LUTs# LUTRAMs# SRLs# FFs#")
    t.check("gd on u_cnt: its instance in top", got.split(" ;; ")[-1].split(" Spaces")[0], "NORMAL top.sv | Ln 6, Col 22")
    got = run(t, "workdir:%s;frame;vim:/Net Name;key:Return;key:Return;tablewait;frame;key:g;key:d;frame;statusdump" % p, p + "/hier.rpt", cwd=p)
    t.check("gd on a register's pin (u_cnt/q_reg[2]/Q): q in counter", got.split(" ;; ")[-1].split(" Spaces")[0], "NORMAL top.sv | Ln 1, Col 107")
    got = run(t, "workdir:%s;frame;vim:/Net Name;key:Return;key:Return;tablewait;frame;key:l;key:g;key:d;frame;tabledump:opened" % p, p + "/hier.rpt", cwd=p)
    t.check("gd on a name no source declares: said, the table kept", got.split(" ;; ")[-2:], ["blit: No source declares FDRE", "opened: source of FDRE"])
    t.write("r/names.csv", "instance\nu_cnt\n")
    got = run(t, "workdir:%s;tablewait;frame;key:g;key:d;frame;tabledump" % p, p + "/names.csv", cwd=p)
    t.check("gd in a table not a report's: nothing to go to", "Nothing to go to from this cell" in got, True)


# A state machine of localparams, not an enum: its states named by the
# localparams its case is written with, next_state's too (state <= next_state).
LP_FSM = """module blink (input wire clk, input wire rst, output reg led);
    localparam S_OFF = 2'd0, S_ON = 2'd1;
    localparam S_WAIT = 2'd3;
    reg [1:0] state, next_state;
    always @(posedge clk) state <= next_state;
    always @* begin
        next_state = state;
        case (state)
            S_OFF: next_state = S_ON;
            S_ON: next_state = S_WAIT;
            S_WAIT, 2'd2: next_state = S_OFF;
        endcase
    end
endmodule
"""

VCD_LP = """$timescale 1ns $end
$scope module blink $end
$var wire 1 ! clk $end
$var wire 2 $ state [1:0] $end
$var wire 2 % next_state [1:0] $end
$upscope $end
$enddefinitions $end
#0
0!
b0 $
b1 %
#10
b1 $
b11 %
#20
b11 $
b0 %
#30
b0 $
b1 %
#40
b1 $
b11 %
"""


def test_wave_names_from_the_source_and_search(t):
    # A dump's signal of an enum type has its values named by the enum,
    # with no names given by hand (a localparam state machine's by its
    # case's localparams); f looks for the next time an expression becomes
    # true (F the one before), ; and , again, the names usable in it.
    t.write("u/uart_rx.sv", UART)
    t.write("u/files.f", "uart_rx.sv\n")
    t.write("u/sim.vcd", VCD_UART)
    t.write("l/blink.v", LP_FSM)
    t.write("l/sim.vcd", VCD_LP)
    t.init(INIT)
    p = t.path("u")
    got = run(t, "workdir:%s;open:%s/sim.vcd;frame;wavewait;wavedump" % (p, p), p + "/uart_rx.sv", cwd=p)
    t.check("the enum's names: state at 0 is IDLE", "uart_rx.state[1:0] = IDLE" in got, True)
    got = run(t, "workdir:%s;open:%s/sim.vcd;frame;wavewait;key:f;frame;text:state == BITS;key:Return;frame;wavedump;key:shift+F;frame;text:state == START && !rx;key:Return;frame;wavedump;key:semicolon;frame;wavedump;key:f;frame;text:state > 3;key:Return;frame;finddump;key:cmd+a;text:nope == 1;key:Return;frame;finddump" % (p, p), p + "/uart_rx.sv", cwd=p)
    cursors = re.findall(r"sim\.vcd: read, cursor ([^,]+)", got)
    t.check("f state == BITS: 20 ns; F state == START && !rx: 10 ns; ; again: 20 ns past it, none", cursors, ["20 ns", "10 ns", "10 ns"])
    t.check("none later: said", "blit: No later time where state == START && !rx" in got, True)
    t.check("never true: said", "(No later time where state > 3)" in got, True)
    t.check("a name the dump has not got: said", "(No signal or name of a value nope in the dump)" in got, True)
    q = t.path("l")
    got = run(t, "workdir:%s;open:%s/sim.vcd;frame;wavewait;key:j;key:j;key:n;key:n;wavedump;key:f;frame;text:state == S_ON;key:Return;frame;wavedump" % (q, q), q + "/blink.v", cwd=q)
    t.check("localparams: state and next_state named", "blink.state[1:0] = S_WAIT" in got and "blink.next_state[1:0] = S_OFF" in got, True)
    t.check("f with a localparam's name: the next time", re.findall(r"sim\.vcd: read, cursor ([^,]+)", got)[-1], "40 ns")


def test_wave_names_once_the_design_comes(t):
    # The design's names asked again once its index comes after the dump
    # (another machine's, read on a worker): not lost while the dump's load
    # has the dump locked, but given at the next frame that finds it free.
    t.write("n/sim.vcd", VCD_LP)
    t.write("n/blink.txt", LP_FSM)
    t.init(INIT)
    q = t.path("n")
    got = run(t, "workdir:%s;frame;wavewait;wavedump;lua:os.execute('cp %s/blink.txt %s/blink.v');wavenamesagain:held;frame;wavedump" % (q, q, q), q + "/sim.vcd", cwd=q)
    dumps = got.split("sim.vcd: read")[1:]
    t.check("no source yet: not named; asked while the dump is locked, then a frame: named", ["blink.state[1:0] = S_OFF" in d for d in dumps], [False, True])
    # Rows of a kept view: the radix chosen by hand stays, as it does with the design there from the start.
    t.keep_views()
    os.remove(q + "/blink.v")
    open_it = "workdir:%s;frame;wavewait;" % q
    run(t, open_it + "key:j;key:r;frame;wavedump", q + "/sim.vcd", cwd=q)
    got = run(t, open_it + "wavedump;lua:os.execute('cp %s/blink.txt %s/blink.v');wavenamesagain;frame;wavedump" % (q, q), q + "/sim.vcd", cwd=q)
    t.check("a kept view's radix, the names coming after", ["blink.state[1:0] = 0 unsigned" in d for d in got.split("sim.vcd: read")[1:]], [True, True])


CHECKS = """module chk (input logic clk, input logic a, input logic b, output logic y, output logic z, output logic w);
    logic q, r;
    always @(posedge clk) begin
        q = a;
        r <= b;
    end
    always_comb begin
        if (a) y = b;
    end
    always @* begin
        z = 0;
        case (a)
            1'b1: z = b;
        endcase
        w <= a;
    end
endmodule

module top (input logic clk, input logic a);
    logic b, y, z, w;
    chk u_chk (
        .clk(clk),
        .a(a),
        .foo(b)
    );

endmodule
"""

FULL = """typedef enum logic [1:0] {IDLE, RUN, STOP, DONE} st_t;
module full (input logic [1:0] sel, input st_t st, output logic m, output logic e, output logic u, output logic p);
    always @* begin
        case (sel)
            2'b00: m = 1'b0;
            2'b01: m = 1'b1;
            2'b10: m = 1'b0;
            2'b11: m = 1'b1;
        endcase
    end
    always_comb begin
        case (st)
            IDLE: e = 1'b0;
            RUN, STOP: e = 1'b1;
            DONE: e = 1'b0;
        endcase
    end
    always_comb begin
        unique case (sel)
            2'b00: u = 1'b1;
            2'b01: u = 1'b0;
        endcase
    end
    always_comb begin
        case (sel)
            2'b00: p = 1'b1;
            2'b01: p = 1'b0;
        endcase
    end
endmodule
"""


def test_checks_and_instances(t):
    # A source's own checks as it is opened (a latch from an if with no
    # else in always_comb, = in a clocked block, <= in a combinational
    # one), and its instances against their modules' ports (one left out,
    # one the module has not got); the instance's ports connected to the
    # signals of their names, and an instance of a module written at the
    # cursor from the design's modules. With a stand-in verilator on the
    # PATH, its lint's lines in the Problems tab too.
    t.write("c/chk.sv", CHECKS)
    t.write("c/files.f", "chk.sv\n")
    t.write("bin/verilator", "#!/bin/sh\necho '%Warning-UNUSEDSIGNAL: chk.sv:2:15: Signal is not used: '\"'\"'r'\"'\"''\necho '%Error: Exiting due to 1 warning(s)'\nexit 1\n", 0o755)
    t.init(INIT + "blit.opt.editor.modal = true\n")
    p = t.path("c")
    env = {"PATH": t.path("bin") + ":" + os.environ.get("PATH", "")}
    got = run(t, "workdir:%s;problemswait:Lint (verilator);scandump" % p, p + "/chk.sv", cwd=p, env=env)
    for what in ("W chk.sv:4:9 [blit] Blocking assignment (=) to q in a clocked block: <= is meant there",
                 "W chk.sv:8:9 [blit] Latch: y keeps its value where this if has no else (always_comb): give it a value first, or an else",
                 "W chk.sv:15:9 [blit] Non-blocking assignment (<=) to w in a combinational block: = is meant there",
                 "W chk.sv:21:9 u_chk leaves out chk's ports b, y, z, w (\"Add the instance's missing ports\")",
                 "E chk.sv:24:9 chk has no port foo",
                 "W chk.sv:2:15 [UNUSEDSIGNAL] Signal is not used: 'r'"):
        t.check("a problem: " + what, what in got, True)
    t.check("no latch for z (given a value first) or w", "to z" in got or "Latch: z" in got or "Latch: w" in got, False)
    # Full cases: no latch (every value of a 2-bit select, every name of an
    # enum, a unique case); one that leaves values out, a latch.
    t.write("c/full.sv", FULL)
    got = run(t, "workdir:%s;problemswait:Checks full.sv;scandump" % p, p + "/full.sv", cwd=p, env=env)
    t.check("no latch for a full case: every value of a 2-bit select, every name of an enum, unique", ("Latch: m" in got, "Latch: e" in got, "Latch: u" in got), (False, False, False))
    t.check("a latch for a case that leaves values out", "Latch: p keeps its value where this case has no default" in got, True)
    got = run(t, "workdir:%s;vim:23G;command:Connect the instance's ports to same-named signals;frame;vim:Gk;command:Insert an instance of a module…;frame;text:chk;key:Return;frame;vim::w<CR>;frame" % p, p + "/chk.sv", cwd=p, env=env)
    text = open(p + "/chk.sv").read()
    t.check("connected: each left-out port by its signal, after the last", "        .foo(b),\n        .b(b),\n        .y(y),\n        .z(z),\n        .w(w)\n    );" in text, True)
    t.check("an instance written on the blank line (its indent the line above's), its ports by name, lined up", "\n    );\n    chk u_chk_2 (\n        .clk(clk),\n        .a  (a),\n        .b  (b),\n        .y  (y),\n        .z  (z),\n        .w  (w)\n    );\nendmodule" in text, True)


# Verilator 5.054's words for a design with a core of Vivado's catalog, one of
# AMD's primitives and a module that is nowhere; it stops at those. With where
# the first two are (-v), it goes on to the design's own warnings, and Vivado's.
LINT_AMD = r"""#!/bin/sh
case "$*" in *--version*) echo "Verilator 5.054 2026-11-01 rev v5.054"; exit 0;; esac
printf '%s\n' "$*" >>"$LOG"
missing() { echo "%Error-MODMISSING: src/top.sv:$1:5: Cannot find file containing module: '$2'"; }
case "$*" in *ila_0_stub.v*) echo "%Warning-UNUSEDSIGNAL: $STUB:3:15: Signal is not used: 'clk'";; *) missing 4 ila_0;; esac
case "$*" in *unisim_comp.v*) echo "%Warning-UNDRIVEN: $UNISIM:2308:11: Signal is not driven: 'O'"; echo "%Warning-UNUSEDSIGNAL: src/top.sv:2:11: Signal is not used: 'spare'";; *) missing 3 BUFG;; esac
missing 5 nowhere
echo "%Error: Exiting due to 1 error(s)"
exit 1
"""


def test_lint_with_vivados_blocks(t):
    # An FPGA's design has blocks that are no source of its own: Vivado's
    # cores and AMD's primitives are read from Vivado's files, and where
    # Vivado is not installed they are not said to be missing.
    t.write("c/src/top.sv", "module top(input logic clk);\n    logic spare;\n    BUFG u_b(.I(clk), .O());\n    ila_0 u_ila(.clk(clk));\n    nowhere u_n(.clk(clk));\nendmodule\n")
    t.write("c/files.f", "src/top.sv\n")
    t.write("c/ip/ila_0/ila_0.xci", "{}")
    t.write("c/ip/ila_0/ila_0_stub.v", "module ila_0(clk);\ninput clk;\nendmodule\n")
    t.write("c/hand_stub.v", "module hand;\nendmodule\n")  # (the project's own, by such a name)
    t.write("bin/verilator", LINT_AMD, 0o755)
    t.write("log", "")
    unisim = t.path("amd/2026.2/Vivado/data/verilog/src/unisim_comp.v")
    t.write("amd/2026.2/Vivado/bin/vivado", "#!/bin/sh\n", 0o755)
    t.write("amd/2026.2/Vivado/data/verilog/src/unisim_comp.v", "module BUFG(output O, input I);\nendmodule\n")
    t.init(INIT)
    p = t.path("c")
    env = {"PATH": t.path("bin") + ":" + os.environ.get("PATH", ""), "LOG": t.path("log"), "UNISIM": unisim, "STUB": t.path("c/ip/ila_0/ila_0_stub.v")}
    lint = "workdir:%s;frame;open:%s/src/top.sv;problemswait:Lint (verilator);scandump" % (p, p)
    got = run(t, lint, cwd=p, env=env)
    t.check("no Vivado here: only what is nowhere is missing", re.findall(r"Cannot find file containing module: '(\w+)'", got), ["nowhere"])
    got = run(t, lint, cwd=p, env=dict(env, BLIT_VIVADO_HOMES=t.path("amd")))
    t.check("with Vivado: the same", re.findall(r"Cannot find file containing module: '(\w+)'", got), ["nowhere"])
    t.check("and the design's own warnings, not Vivado's files'", ("not used: 'spare'" in got, "'O'" in got, "'clk'" in got), (True, False, False))
    t.check("where Verilator was told to look", open(t.path("log")).read().replace(t.dir, "@").split("\n")[-2].split("MULTITOP ")[1].split(" -f ")[0].split(" @/c/src")[0],
            "--bbox-unsup --timing -v @/c/ip/ila_0/ila_0_stub.v -v @/amd/2026.2/Vivado/data/verilog/src/unisim_comp.v")
    # No file list: a testbench's design looked for where its run looks too.
    t.write("log", "")
    for f, text in (("tb/tb.sv", "module tb;\n    leaf u();\nendmodule\n"), ("rtl/leaf.sv", "module leaf;\nendmodule\n"), ("hdl/other.sv", "module other;\nendmodule\n")):
        t.write("n/" + f, text)
    n = t.path("n")
    run(t, "workdir:%s;frame;open:%s/tb/tb.sv;problemswait:Lint (verilator)" % (n, n), cwd=n, env=env)
    t.check("no list: with rtl, src and hdl near it, those there are", re.findall(r" -y (\S+)", open(t.path("log")).read().split("\n")[0].replace(t.dir, "@")), ["@/n/tb", "@/n/rtl", "@/n/hdl"])


LEAF_SV = """module leaf(input logic c, r_n, d, output logic q);
    always_ff @(posedge c or negedge r_n)
        if (!r_n) q <= 1'b0;
        else q <= d;
endmodule
"""

LOGIC_SV = """module top(input logic clk, rst_n, en, a, b, output logic x, y, z);
    logic gated;
    logic [3:0] n;
    assign gated = clk & en;
    always @(a) x = a & b;
    always_ff @(posedge clk or negedge rst_n)
        if (!rst_n) n <= '0;
        else begin n <= n + 1; y <= b; end
    leaf u_leaf(.c(gated), .r_n(n != 4'd9), .d(a), .q(z));
endmodule
"""

LOGIC_VHDL = """library ieee;
use ieee.std_logic_1164.all;
entity vtop is
    port (clk, rst, en, a, b : in std_logic; x, y : out std_logic);
end entity;
architecture rtl of vtop is
    signal gated : std_logic;
begin
    gated <= clk and en;
    process (a) begin x <= a and b; end process;
    process (gated, rst) begin
        if rst = '1' then y <= a;
        elsif rising_edge(gated) then y <= b; end if;
    end process;
end architecture;
"""


def test_saved_while_a_lint_runs(t):
    # Three VHDL files saved one after another, the lint of the first still
    # running: each is linted (GHDL's is of one file at a time).
    t.write("bin/ghdl", "#!/bin/sh\nfor f; do :; done\ngrep -q changed \"$f\" || exit 0\nsleep 0.5\necho \"$f:1:1:warning: linted as changed\" >&2\n", 0o755)
    for name in "abc":
        t.write("s/%s.vhd" % name, "entity %s is\nend entity;\n" % name)
    t.write("s/files.f", "a.vhd\nb.vhd\nc.vhd\n")
    t.init(INIT + "blit.opt.editor.modal = false\n")
    p = t.path("s")
    save = "".join("open:%s/%s.vhd;frame;text:-- changed ;save;" % (p, name) for name in "abc")
    got = run(t, "workdir:%s;frame;%sproblemswait:Lint (ghdl) c.vhd;problemswait:Lint (ghdl) b.vhd;scandump" % (p, save), cwd=p, env={"PATH": t.path("bin") + ":" + os.environ.get("PATH", "")})
    t.check("each linted", sorted(set(re.findall(r"W (\w\.vhd):1:1 linted as changed", got))), ["a.vhd", "b.vhd", "c.vhd"])


def test_logic_checks(t):
    # A design's logic checked as its source is opened, in both languages
    # (rtlcheck_test.cpp has every check, good and bad): a list that leaves
    # a signal out, a register its reset leaves out, a clock and a reset
    # made by logic that only another file's module uses as such; corrected
    # and saved, the problem gone; off with the setting. A VHDL file's lint
    # (a stand-in ghdl) too.
    t.write("l/leaf.sv", LEAF_SV)
    t.write("l/top.sv", LOGIC_SV)
    t.write("l/vtop.vhd", LOGIC_VHDL)
    t.write("l/files.f", "leaf.sv\ntop.sv\nvtop.vhd\n")
    t.write("bin/ghdl", "#!/bin/sh\necho 'vtop.vhd:7:12:warning: a stand-in' >&2\n", 0o755)
    t.write("bin/verilator", "#!/bin/sh\necho '%Warning-UNUSEDSIGNAL: top.sv:1:1: a stand-in'\n", 0o755)
    t.init(INIT + "blit.opt.editor.modal = true\n")
    p = t.path("l")
    env = {"PATH": t.path("bin") + ":" + os.environ.get("PATH", "")}
    got = run(t, "workdir:%s;problemswait:Lint (verilator);scandump" % p, p + "/top.sv", cwd=p, env=env)
    for what in ("W top.sv:4:12 [blit] Clock gated comes from logic of clk and en",
                 "W top.sv:5:5 [blit] Sensitivity list leaves out b",
                 "W top.sv:7:9 [blit] Asynchronous reset rst_n leaves out y",
                 "W top.sv:9:28 [blit] Asynchronous reset u_leaf.r_n is decoded from n"):
        t.check("Verilog: " + what, what in got, True)
    got = run(t, "workdir:%s;problemswait:Lint (ghdl);scandump" % p, p + "/vtop.vhd", cwd=p, env=env)
    for what in ("W vtop.vhd:9:5 [blit] Clock gated comes from logic of clk and en",
                 "W vtop.vhd:10:5 [blit] Sensitivity list leaves out b",
                 "W vtop.vhd:12:27 [blit] Asynchronous reset rst loads y from a",
                 "W vtop.vhd:7:12 a stand-in"):
        t.check("VHDL: " + what, what in got, True)
    got = run(t, "workdir:%s;problemswait:Lint (verilator);vim:5G;vim::s/@(a)/@*/<CR>;vim::w<CR>;frame;scandump" % p, p + "/top.sv", cwd=p, env=env)
    t.check("the list corrected and saved: no longer said, the others still", ("Sensitivity list" in got, "Clock gated" in got), (False, True))
    t.init(INIT + "blit.opt.hdl.checks = false\n")
    got = run(t, "workdir:%s;problemswait:Lint (ghdl);scandump" % p, p + "/vtop.vhd", cwd=p, env=env)
    t.check("turned off", ("[blit]" in got, "a stand-in" in got), (False, True))


def test_hierarchy_parameters(t):
    # Each row of the hierarchy has its instance's parameters: those the
    # instance sets as it writes them (.N(5), by name or by position), the
    # others its module's defaults (W=8), each worked out from the values
    # above it where it can be (.W(N) with N 5; D = W * 2).
    t.write("h/top.sv", "module leaf #(parameter W = 8, parameter D = W * 2) (); endmodule\n"
            "module mid #(parameter N = 3) (); leaf #(.W(N)) u_a(); leaf u_b(); endmodule\n"
            "module top; mid #(5) u_mid(); endmodule\n")
    t.write("h/files.f", "top.sv\n")
    t.init(INIT)
    p = t.path("h")
    got = run(t, "workdir:%s;command:Show the design hierarchy;frame;key:Down;key:Right;frame;finddump" % p, p + "/top.sv", cwd=p)
    picks = [l for l in got.split(" ;; ") if l.startswith("pick")]
    t.check("parameters given and defaults, worked out", picks[-1] if picks else "",
            "pick [] 4 : ▾ top >  ▾ u_mid : mid #(.N(5))       u_a : leaf #(.W(5), D=10)       u_b : leaf #(W=8, D=16)")


def test_vivado_messages(t):
    # Vivado's messages: those the project's .blit/messages.txt hides taken
    # out of the run's problems and counted on its heading (an ID alone, or
    # an ID and words its message has); the picked one explained in a tab;
    # "Hide the picked..." adding its ID to the rules; the rules written for
    # Vivado as set_msg_config.
    import json

    out = ("WARNING: [Synth 8-327] inferring latch for variable 'q_reg' [@/top.v:12]\n"
           "WARNING: [Synth 8-7080] Parallel synthesis criteria is not met\n"
           "WARNING: [Synth 8-3331] design top has unconnected port u_debug_x [@/top.v:3]\n"
           "WARNING: [Synth 8-3331] design top has unconnected port sw[3] [@/top.v:2]\n")
    p = t.path("v")
    t.write("v/top.v", "module top; endmodule\n")
    t.write("v/out.txt", out.replace("@", p))
    t.write("v/.blit/tasks.json", json.dumps({"tasks": [{"label": "Synth", "command": "cat out.txt", "kind": "synthesis"}]}))
    t.write("v/.blit/messages.txt", "# hidden\nSynth 8-7080\n[Synth 8-3331] u_debug\n")
    t.init(INIT)
    got = run(t, "workdir:%s;buildsettle;buildrun:Synth;buildwait;problemsdump" % p, cwd=p)
    t.check("two hidden, counted on the run's heading", "Synth (2 hidden)" in got, True)
    t.check("the others still there", "inferring latch" in got and "sw[3]" in got, True)
    t.check("the hidden ones not", "Parallel" in got or "u_debug_x" in got, False)
    got = run(t, "workdir:%s;buildsettle;buildrun:Synth;buildwait;command:Explain the Vivado message;frame;docdump:3" % p, cwd=p)
    t.check("the first problem explained in a tab: its ID, and what it means", "[Synth 8-327] inferring latch" in got and "always_comb) does not assign the" in got, True)
    # What Vivado 2026.2 says where the licence (its free one, BASIC) does not go as far.
    for id, words, why in (
        ("Common 17-3956", "Your current license is BASIC. This license doesn't cover the create_debug_core you selected. See the Vivado Licensing page.", "IP catalog"),
        ("Common 17-3969", "Vivado Design Suite cannot be launched because a valid license was not found.", ".Xilinx"),
        ("Simtcl 6-50", "Simulation engine failed to start: The Simulation shut down unexpectedly during initialization.", "License_Tier:BASIC to the top"),
        ("Labtools 27-3241", "Unable to fit compare values for hw_ila 'hw_ila_1'.", "comparators"),
    ):
        t.write("v/lic.txt", "ERROR: [%s] %s\n" % (id, words))
        t.write("v/.blit/tasks.json", json.dumps({"tasks": [{"label": "Lic", "command": "cat lic.txt; exit 1", "kind": "synthesis"}]}))
        got = run(t, "workdir:%s;buildsettle;buildrun:Lic;buildwait;command:Explain the Vivado message;frame;docdump:12" % p, cwd=p)
        t.check("explained: " + id, "[%s] %s" % (id, words[:20]) in got and why in got, True)
    t.write("v/.blit/tasks.json", json.dumps({"tasks": [{"label": "Synth", "command": "cat out.txt", "kind": "synthesis"}]}))
    run(t, "workdir:%s;buildsettle;buildrun:Synth;buildwait;command:Hide the picked Vivado message in the project;frame;text:held on purpose;key:Return;frame;key:Return;settle;frame" % p, cwd=p)
    t.check("its ID added to the accepted findings, with why", open(p + "/.blit/accepted.txt").read().split("\n")[-2], "message Synth 8-327: held on purpose")
    t.check("the older file as it was", open(p + "/.blit/messages.txt").read(), "# hidden\nSynth 8-7080\n[Synth 8-3331] u_debug\n")
    run(t, "workdir:%s;command:Write the hidden messages for Vivado (set_msg_config);frame" % p, cwd=p)
    t.check("the rules as Vivado's", open(p + "/.blit/msg_config.tcl").read().split("\n")[1:],
            ["set_msg_config -id {Synth 8-327} -suppress", "set_msg_config -id {Synth 8-7080} -suppress", "set_msg_config -id {Synth 8-3331} -string {u_debug} -suppress", ""])
    # init.lua's own: blit.vivado.explain, in the list with the rest.
    t.init(INIT + 'blit.vivado.explain("Synth 8-9999", "a message of ours", "What our own words say.")\n')
    got = run(t, "workdir:%s;command:Show Vivado's messages explained;frame;vim:G;frame;docdump:2" % p, cwd=p)
    t.check("init.lua's explanation listed", "[Synth 8-9999] a message of ours" in got and "What our own words say." in got, True)


def test_another_tools_problem(t):
    # Verilator's warning, with a code of its own, is no message of Vivado's:
    # not explained as one, nor hidden by a rule for it.
    import json

    p = t.path("v")
    t.write("v/top.v", "module top(input a); endmodule\n")
    t.write("v/out.txt", "%%Warning-UNUSEDSIGNAL: %s/top.v:1:18: Signal is not used: 'a'\n" % p)
    t.write("v/.blit/tasks.json", json.dumps({"tasks": [{"label": "Build", "command": "cat out.txt"}]}))
    t.init(INIT)
    got = run(t, "workdir:%s;buildsettle;buildrun:Build;buildwait;command:Hide the picked Vivado message in the project;frame;toastdump;command:Explain the Vivado message;frame;tabsdump" % p, p + "/top.v", cwd=p)
    t.check("nothing to hide", ("No Vivado message picked" in got, os.path.exists(p + "/.blit/accepted.txt")), (True, False))
    t.check("nor to explain: no tab opened for it", got.split(" ;; ")[-1], "top.v")
    got = run(t, "workdir:%s;buildsettle;buildrun:Build;buildwait;command:Waive the Verilator warning…;frame;finddump" % p, p + "/top.v", cwd=p)
    t.check("it is still Verilator's to waive", "In the source: lint_off and lint_on around the line" in got, True)


DEBUG_TOP = """module top (
    input  wire       clk,
    input  wire [3:0] sw,
    output reg  [3:0] led
);
    reg [7:0] count = 0;
    always @(posedge clk) count <= count + 1;
    always @(posedge clk) led <= sw ^ count[3:0];
endmodule
"""


def test_mark_debug_and_the_ila(t):
    # "Mark the signal for debug" on a use of count: its declaration given
    # (* mark_debug = "true" *); again, taken off; on a port in the header,
    # before its direction. "Set up an ILA…": ila.tcl (an ILA of the marked
    # nets on the clock asked for, clk the top's), and build.tcl sourcing it
    # after synth_design and writing the probes file after the bitstream.
    t.write("d/top.v", DEBUG_TOP)
    t.write("d/files.f", "top.v\n")
    t.write("d/build.tcl", "read_verilog top.v\nsynth_design -top top -part xc7a35tcpg236-1\nplace_design\nroute_design\nwrite_bitstream -force build/top.bit\n")
    t.init(INIT + "blit.opt.editor.modal = true\n")
    p = t.path("d")
    run(t, "workdir:%s;vim:7G$Fc;command:Mark the signal for debug;frame;vim:4Gfl;command:Mark the signal for debug;frame;vim::w<CR>;frame" % p, p + "/top.v", cwd=p)
    text = open(p + "/top.v").read()
    t.check("count's declaration marked", '    (* mark_debug = "true" *) reg [7:0] count = 0;\n' in text, True)
    t.check("a port in the header marked", '    (* mark_debug = "true" *) output reg  [3:0] led\n' in text, True)
    run(t, "workdir:%s;vim:7G$Fc;command:Mark the signal for debug;frame;vim::w<CR>;frame" % p, p + "/top.v", cwd=p)
    t.check("again: taken off", "    reg [7:0] count = 0;\n" in open(p + "/top.v").read(), True)
    # Declared over lines, with another: before the declaration, both said to be marked.
    t.write("d/more.v", "module more (input wire clk, output reg q);\n    reg [7:0]\n        lo,\n        hi;\n    always @(posedge clk) hi <= lo;\n    always @(posedge clk) q <= hi[0];\nendmodule\n")
    t.write("d/files.f", "top.v\nmore.v\n")
    got = run(t, "workdir:%s;vim:5Gfh;command:Mark the signal for debug;frame;toastdump;vim:6Gfq;command:Mark the signal for debug;frame;vim::w<CR>;frame" % p, p + "/more.v", cwd=p)
    t.check("over lines, and a header on one", open(p + "/more.v").read().split("    always")[0],
            'module more (input wire clk, (* mark_debug = "true" *) output reg q);\n    (* mark_debug = "true" *) reg [7:0]\n        lo,\n        hi;\n')
    t.check("those declared with it said", "declared with it" in got, True)
    t.write("d/files.f", "top.v\n")
    got = run(t, "workdir:%s;command:Set up an ILA for the signals marked for debug…;frame;key:Return;frame;vim::w<CR>;frame;toastdump" % p, p + "/top.v", cwd=p)
    ila = open(p + "/ila.tcl").read()
    t.check("ila.tcl: the marked nets, the clock asked for", "get_nets -hierarchical" in ila.replace("-quiet ", "") and "set clk [get_nets -quiet clk_IBUF_BUFG]" in ila, True)
    t.check("build.tcl: it sourced after synthesis, the probes written beside the bitstream", open(p + "/build.tcl").read(),
            "read_verilog top.v\nsynth_design -top top -part xc7a35tcpg236-1\nsource ila.tcl\nplace_design\nroute_design\nwrite_bitstream -force build/top.bit\nwrite_debug_probes -force build/top.ltx\n")
    # Commands over several lines: the new lines after the whole of each.
    script = "read_verilog top.v\nsynth_design \\\n    -top top \\\n    -part xc7a35tcpg236-1\nplace_design\nwrite_bitstream \\\n    -force \\\n    build/top.bit\n"
    t.write("d/build.tcl", script)
    os.remove(p + "/ila.tcl")
    run(t, "workdir:%s;command:Set up an ILA for the signals marked for debug…;frame;key:Return;frame;vim::w<CR>;frame" % p, p + "/top.v", cwd=p)
    t.check("commands over lines: after the last of each", open(p + "/build.tcl").read(),
            script.replace("cpg236-1\n", "cpg236-1\nsource ila.tcl\n") + "write_debug_probes -force build/top.ltx\n")


def test_testbench_written(t):
    # "Write a testbench for a module…": the module chosen gets MODULE_tb in
    # tb/ (the project has one), its parameters as localparams and given to
    # the instance, its ports as signals of their ranges, its clock toggled,
    # its reset (active low here) let go after two edges, its waves written;
    # added to the file list.
    t.write("w/rtl/fifo.sv", "module fifo #(parameter int W = 8, parameter int D = 4) (\n    input logic clk,\n    input logic rst_n,\n"
            "    input logic [W-1:0] din,\n    input logic push,\n    output logic [W-1:0] dout,\n    output logic full\n);\nendmodule\n")
    t.write("w/files.f", "rtl/fifo.sv\n")
    os.makedirs(t.path("w/tb"))
    t.init(INIT)
    p = t.path("w")
    run(t, "workdir:%s;command:Write a testbench for a module…;frame;text:fifo;key:Return;frame;tabsdump" % p, p + "/rtl/fifo.sv", cwd=p)
    tb = open(p + "/tb/fifo_tb.sv").read()
    for what, part in (
        ("its parameters", "    localparam W = 8;\n    localparam D = 4;\n"),
        ("its ports as signals, inputs given values", "    logic         clk = 1'b0;\n    logic         rst_n = 1'b0;\n    logic [W-1:0] din = '0;\n    logic         push = '0;\n    logic [W-1:0] dout;\n    logic         full;\n"),
        ("the instance, the parameters given", "    fifo #(\n        .W(W),\n        .D(D)\n    ) dut (\n        .clk  (clk),\n"),
        ("the clock", "    always #5 clk = ~clk;"),
        ("the waves and the reset", '        $dumpfile("build/fifo_tb.vcd");\n        $dumpvars(0, fifo_tb);\n        repeat (2) @(posedge clk);\n        rst_n <= 1\'b1;\n'),
    ):
        t.check("the testbench: " + what, part in tb, True)
    t.check("added to the file list", open(p + "/files.f").read(), "rtl/fifo.sv\ntb/fifo_tb.sv\n")
    # A list longer than 1 MiB: all of it kept.
    os.remove(p + "/tb/fifo_tb.sv")
    long = "// %s\n" % ("x" * 98) * 11_000 + "rtl/fifo.sv\n"
    t.write("w/files.f", long)
    run(t, "workdir:%s;command:Write a testbench for a module…;frame;text:fifo;key:Return;frame;tabsdump" % p, p + "/rtl/fifo.sv", cwd=p)
    t.check("a long list: added at its end, the rest as it was", open(p + "/files.f").read() == long + "tb/fifo_tb.sv\n", True)


def test_xdc_and_the_rtl(t):
    # An XDC file against the top: its checks as it is saved (a name no
    # port has, a port with a pin but no IOSTANDARD, one with no pin); the
    # hover on a port's name its declaration; gd to it in the RTL; the
    # top's ports, then XDC's commands, completed.
    t.init(INIT + "blit.opt.editor.modal = true\n")
    t.write("x/top.sv", PINS_TOP)
    t.write("x/files.f", "top.sv\n")
    t.write("x/top.xdc", "set_property -dict { PACKAGE_PIN W5 IOSTANDARD LVCMOS33 } [get_ports clk]\nset_property PACKAGE_PIN U16 [get_ports {led[0]}]\n"
            "set_property PACKAGE_PIN V17 [get_ports {sws[0]}]\n")
    p = t.path("x")
    got = run(t, "workdir:%s;frame;vim::w<CR>;frame;problemsdump" % p, p + "/top.xdc", cwd=p)
    for what in ("W 2 led[0] has no I/O standard (IOSTANDARD): write_bitstream stops", "E 3 sws[0] is not a port of top", "W 1:40 btn has no pin"):
        t.check("XDC: the check " + what, what in got, True)
    t.check("XDC: clk, a clock's input, has no create_clock", "clk looks like a clock but has no create_clock: Vivado checks no timing on it (Timing 38-313)" in got, True)
    t.write("x/clocks.xdc", "create_clock -period 10.000 -name sys_clk [get_ports clk]\n")
    got = run(t, "workdir:%s;frame;vim::w<CR>;frame;problemsdump" % p, p + "/top.xdc", cwd=p)
    t.check("XDC: with one in another XDC, not said", "has no create_clock" in got, False)
    os.remove(p + "/clocks.xdc")
    got = run(t, "workdir:%s;frame;vim:2G$F{l;vim:K;frame;hoverdump:text" % p, p + "/top.xdc", cwd=p)
    t.check("XDC: the hover on a port: its declaration", got.split(" ;; ")[-1], "output [3:0] led  (a port of top) / module top (input wire clk, input wire btn, input wire [1:0] sw, output wire [3:0] led); / top.sv:1")
    got = run(t, "workdir:%s;frame;vim:1G$Fc;vim:gd;frame;statusdump" % p, p + "/top.xdc", cwd=p)
    t.check("XDC: gd on a port: its declaration in the RTL", re.search(r"top\.sv \|.* Ln 1, Col 24", got.split(" ;; ")[-1]) is not None, True)
    got = run(t, "workdir:%s;frame;vim:Go;text:set_property PACKAGE_PIN W4 [get_ports bt;key:ctrl+space;frame;compdump" % p, p + "/top.xdc", cwd=p)
    t.check("XDC: the top's ports completed", got.split(" ;; ")[-1].startswith("btn"), True)


def test_clock_and_ip(t):
    # "Make a clock (PLL or MMCM)…", the first of the PLLs: 100 MHz in, 25 and 148.5 out: the MMCM's
    # settings within the -1 grade's limits, as a module of its own (added
    # to the file list) and its instance at the cursor. "Regenerate the
    # IP": the .xci's part read, Vivado run in batch on .blit/ip.tcl.
    import json

    t.write("k/top.v", "module top (input wire clk, output wire led);\n\n    assign led = 1'b0;\nendmodule\n")
    t.write("k/files.f", "top.v\n")
    t.write("k/ip/fifo/fifo.xci", json.dumps({"schema": "xilinx.com:schema:json_instance:1.0", "ip_inst": {"xci_name": "fifo", "parameters": {"project_parameters": {"PART": [{"value": "xc7a35tcpg236-1"}]}}}}))
    t.write("bin/vivado", "#!/bin/sh\necho \"vivado $*\"\ncat .blit/ip.tcl\n", 0o755)
    t.init(INIT + "blit.opt.editor.modal = true\n")
    p = t.path("k")
    run(t, "workdir:%s;vim:2G;command:Make a clock (PLL or MMCM)…;frame;key:Return;frame;key:ctrl+u;text:100 -> 25, 148.5;key:Return;frame;vim::w<CR>;frame" % p, p + "/top.v", cwd=p)
    mod = open(p + "/clk_mmcm.v").read()
    t.check("the MMCM: the nearest it can (M in eighths, the VCO at 1187.5 of 1200)", [l.strip() for l in mod.splitlines() if re.search(r"DIVCLK|MULT_F|CLKOUT[01]_DIVIDE", l)],
            [".DIVCLK_DIVIDE(1),", ".CLKFBOUT_MULT_F(11.875),", ".CLKOUT0_DIVIDE_F(47.500),", ".CLKOUT1_DIVIDE(8),"])
    t.check("what it gives, said first", mod.splitlines()[0], "// clk_mmcm: 100 MHz in; out 25 MHz, 148.4375 MHz (148.5 asked).")
    t.check("in the file list", open(p + "/files.f").read(), "top.v\nclk_mmcm.v\n")
    top = open(p + "/top.v").read()
    t.check("its instance at the cursor, on the top's clock", "    wire clk_25mhz;\n    wire clk_148_4375mhz;\n    wire clk_mmcm_locked;\n    clk_mmcm u_clk_mmcm (\n        .clk_in (clk),\n" in top, True)
    env = {"PATH": t.path("bin") + ":" + os.environ.get("PATH", "")}
    got = run(t, "workdir:%s;buildsettle;command:Regenerate the IP (.xci);buildwait;builddump:text" % p, p + "/top.v", cwd=p, env=env)
    for line in ("vivado -mode batch -nojournal -nolog -source .blit/ip.tcl", "create_project -in_memory -part xc7a35tcpg236-1", "read_ip {ip/fifo/fifo.xci}", "foreach ip $ips { synth_ip $ip }"):
        t.check("Regenerate the IP: " + line, line in got, True)


XPR = """<?xml version="1.0" encoding="UTF-8"?>
<!-- Product Version: Vivado v2024.2 (64-bit)              -->
<Project Product="Vivado" Version="7" Minor="67" Path="/home/someone/blinky/blinky.xpr">
  <DefaultLaunch Dir="$PRUNDIR"/>
  <Configuration>
    <Option Name="Id" Val="6c1a"/>
    <Option Name="Part" Val="xc7a35tcpg236-1"/>
    <Option Name="BoardPart" Val="digilentinc.com:basys3:part0:1.2"/>
  </Configuration>
  <FileSets Version="1" Minor="32">
    <FileSet Name="sources_1" Type="DesignSrcs" RelSrcDir="$PSRCDIR/sources_1" RelGenDir="$PGENDIR/sources_1">
      <Filter Type="Srcs"/>
      <File Path="$PPRDIR/../rtl/blink.sv">
        <FileInfo>
          <Attr Name="UsedIn" Val="synthesis"/>
        </FileInfo>
      </File>
      <File Path="$PSRCDIR/sources_1/new/top.v">
        <FileInfo>
          <Attr Name="UsedIn" Val="synthesis"/>
        </FileInfo>
      </File>
      <File Path="$PSRCDIR/sources_1/ip/clk_wiz_0/clk_wiz_0.xci">
        <FileInfo>
          <Attr Name="UsedIn" Val="synthesis"/>
        </FileInfo>
      </File>
      <File Path="$PSRCDIR/sources_1/bd/design_1/design_1.bd"/>
      <Config>
        <Option Name="DesignMode" Val="RTL"/>
        <Option Name="TopModule" Val="top"/>
        <Option Name="VerilogDir" Val="[file normalize &quot;$PPRDIR/../inc&quot;]"/>
        <Option Name="VerilogDefine" Val="SYNTH=1 FAST"/>
      </Config>
    </FileSet>
    <FileSet Name="constrs_1" Type="Constrs" RelSrcDir="$PSRCDIR/constrs_1">
      <Filter Type="Constrs"/>
      <File Path="$PSRCDIR/constrs_1/new/basys3.xdc">
        <FileInfo>
          <Attr Name="UsedIn" Val="synthesis"/>
        </FileInfo>
      </File>
      <Config>
        <Option Name="ConstrsType" Val="XDC"/>
      </Config>
    </FileSet>
    <FileSet Name="sim_1" Type="SimulationSrcs" RelSrcDir="$PSRCDIR/sim_1">
      <Filter Type="Srcs"/>
      <File Path="$PSRCDIR/sim_1/new/top_tb.sv"/>
      <Config>
        <Option Name="DesignMode" Val="RTL"/>
        <Option Name="TopModule" Val="top_tb"/>
      </Config>
    </FileSet>
  </FileSets>
</Project>
"""


def test_import_xpr(t):
    # "Import a Vivado project (.xpr)…": its sources (one outside its
    # folder, $PPRDIR/..), IP, constraints, part and tops read; a file list,
    # a non-project build.tcl, the Build tab's tasks (that build, the
    # project's own runs, the testbench in xsim) written beside it.
    t.write("v/proj/blinky.xpr", XPR)
    t.init(INIT)
    p = t.path("v/proj")
    got = run(t, "workdir:%s;command:Import a Vivado project (.xpr)…;frame;toastdump" % p, cwd=p)
    t.check("said", "Imported blinky.xpr (2 sources, 1 constraint files, 1 IP, 1 block design; part xc7a35tcpg236-1, top top)" in got, True)
    t.check("the file list: its include folders and defines first", open(p + "/files.f").read().splitlines()[1:],
            ["+incdir+../inc", "+define+SYNTH=1", "+define+FAST", "../rtl/blink.sv", "blinky.srcs/sources_1/new/top.v", "blinky.srcs/sim_1/new/top_tb.sv", "--top top"])
    bd = "blinky.srcs/sources_1/bd/design_1/design_1.bd"
    t.check("build.tcl: the block design built and wrapped, the include folders and defines given, the checkpoints kept",
            [l for l in open(p + "/build.tcl").read().splitlines() if not l.startswith(("#", "file", "report", "opt", "place", "route"))],
            ["set part xc7a35tcpg236-1", "set_part $part", "read_verilog -sv ../rtl/blink.sv", "read_verilog blinky.srcs/sources_1/new/top.v", "read_ip blinky.srcs/sources_1/ip/clk_wiz_0/clk_wiz_0.xci",
             "read_bd " + bd, "set_property synth_checkpoint_mode None [get_files " + bd + "]", "generate_target all [get_files " + bd + "]",
             "make_wrapper -top -files [get_files " + bd + "]", "read_verilog blinky.srcs/sources_1/bd/design_1/hdl/design_1_wrapper.v",
             "read_xdc blinky.srcs/constrs_1/new/basys3.xdc", "synth_design -top top -part $part -include_dirs {../inc} -verilog_define {SYNTH=1 FAST}",
             "write_checkpoint -force build/post_synth.dcp", "write_checkpoint -force build/post_route.dcp", "write_bitstream -force build/top.bit"])
    t.check("the timing report: twenty paths a group, unconstrained ones too", "report_timing_summary -max_paths 20 -report_unconstrained -file build/timing.rpt" in open(p + "/build.tcl").read(), True)
    got = run(t, "workdir:%s;buildsettle;builddump" % p, cwd=p)
    t.check("the Build tab's tasks", "Tasks: >Vivado build Vivado project's runs Simulate top_tb" in got, True)
    t.check("the project's own runs", "open_project {blinky.xpr}" in open(p + "/.blit/xpr_runs.tcl").read(), True)
    # The project further down than the working folder: its tasks added to the
    # working folder's own, run in the project's; imported again, kept.
    import json

    t.write("w/hw/proj/blinky.xpr", XPR)
    t.write("w/.blit/tasks.json", '{ "tasks": [\n  { "label": "mine", "command":   "true" }\n] }\n')
    w = t.path("w")
    got = run(t, "workdir:%s;command:Import a Vivado project (.xpr)…;frame;toastdump;buildsettle;builddump" % w, cwd=w)
    t.check("a project further down: its tasks in the Build tab beside those there", "mine Vivado build (hw/proj) Vivado project's runs (hw/proj) Simulate top_tb (hw/proj)" in got, True)
    text = open(w + "/.blit/tasks.json").read()
    t.check("they run in its folder; what was there stays", ('"command":   "true"' in text, [x.get("cwd") for x in json.loads(text)["tasks"]]), (True, [None] + ["hw/proj"] * 3))
    t.check("the script of its runs beside it", os.path.exists(w + "/hw/proj/.blit/xpr_runs.tcl"), True)
    got = run(t, "workdir:%s;command:Import a Vivado project (.xpr)…;frame;toastdump" % w, cwd=w)
    t.check("again: nothing twice", (open(w + "/.blit/tasks.json").read() == text, ".blit/tasks.json" in got.split("kept as they were:")[-1]), (True, True))


def test_board_view(t):
    # The Pins tab of a project for a known board (its run configuration's
    # openFPGALoader name): the board's elements a group a line, a port's
    # initial on the one its pin is (led[0] on LD0, the rightmost LED); the
    # line under it says what the element at the cursor is. A port's row
    # dragged onto an element puts the port on its pin (the XDC changed).
    t.init(INIT + "blit.opt.editor.modal = true\n")
    t.write("bv/top.sv", PINS_TOP)
    t.write("bv/files.f", "top.sv\n")
    t.write("bv/top.xdc", PINS_XDC)
    t.write("bv/build.tcl", "read_xdc top.xdc\nsynth_design -top top -part xc7a35tcpg236-1\n")
    t.write("bv/.blit/run.json", '{ "configurations": [ { "name": "b", "board": { "chip": "xc7a35tcpg236-1", "flash": { "tool": "openfpgaloader", "board": "basys3" } } } ] }\n')
    t.write("cache/parts/xc7a35tcpg236-1.csv", PINS_CSV)
    p = t.path("bv")
    show = "workdir:%s;frame;command:Show the pins;frame;" % p
    dump = run(t, show + "pintabdump", p + "/top.sv", cwd=p).split(" ;; ")[-1].split(" | ")
    t.check("the board, named", "Basys 3" in dump, True)
    leds = next((i for i, l in enumerate(dump) if l.startswith("  LEDs")), -1)
    t.check("its LEDs, LD15 first: led[1] on LD1, led[0] on LD0", dump[leds].rstrip().endswith("\u00b7 l l") if leds >= 0 else "", True)
    t.check("its switches, buttons, display, UART, VGA, Pmod", [l.split()[0] for l in dump[leds:leds + 8]],
            ["LEDs", "Switches", "Buttons", "7-segment", "Digits", "UART", "VGA", "Pmod"])
    # (rows on the screen: the heading 0, then clk, btn, sw[1], sw[0], led[3])
    got = run(t, show + "click:@5,1;drag:@%d,37;release;frame;pintabdump;toastdump" % (leds - 1), p + "/top.sv", cwd=p)
    t.check("led[3] dragged onto LD3: on its pin, V19", "led[3] on V19 in top.xdc" in got, True)


BLOCKS = """module src(input logic clk, input logic rst_n,
           output logic [7:0] m_axis_tdata, output logic m_axis_tvalid, input logic m_axis_tready);
endmodule

module fifo(input logic clk, input logic rst_n,
            input logic [7:0] s_axis_tdata, input logic s_axis_tvalid, output logic s_axis_tready,
            output logic [7:0] m_axis_tdata, output logic m_axis_tvalid, input logic m_axis_tready);
endmodule

module sink(input logic aclk, input logic [7:0] s_axis_tdata, input logic s_axis_tvalid, output logic s_axis_tready,
            output logic led);
endmodule

module top(input logic clk, input logic clk2, input logic rst_n, output logic led);
  logic [7:0] a_data, b_data;
  logic a_valid, a_ready, b_valid, b_ready;
  src u_src(.clk(clk), .rst_n(rst_n), .m_axis_tdata(a_data), .m_axis_tvalid(a_valid), .m_axis_tready(a_ready));
  fifo u_fifo(.clk(clk), .rst_n(rst_n),
              .s_axis_tdata(a_data), .s_axis_tvalid(a_valid), .s_axis_tready(a_ready),
              .m_axis_tdata(b_data), .m_axis_tvalid(b_valid), .m_axis_tready(b_ready));
  sink u_sink(.aclk(clk2), .s_axis_tdata(b_data), .s_axis_tvalid(b_valid), .s_axis_tready(b_ready), .led(led));
endmodule
"""


def test_block_diagram(t):
    # The block diagram: top's instances, AXI-Stream bundles between them
    # (three ports each, 10 bits, drawn thick from the side whose data goes
    # out), led to top's own ports, each box bordered by its clock.
    t.init(INIT)
    t.write("b/top.sv", BLOCKS)
    t.write("b/files.f", "top.sv\n")
    p = t.path("b")
    out = [l for l in t.once("workdir:%s;command:Show the block diagram (instances and the bundles between them);frame;diagramwait;diagramtab;key:t;settle;frame;docdump:60" % p, p + "/top.sv",
                             size="1400x900", cwd=p) if not l.startswith("[")]
    md = "\n".join(out)
    mermaid = [l[2:] for l in out if l.startswith("| ")]
    t.check(
        "the boxes, the bundles thick with protocol and width, led to top's ports, the borders by clock",
        mermaid,
        [
            "flowchart LR",
            '    P[["top (its ports)"]]',
            '    B1["u_src<br/>src"]',
            '    B2["u_fifo<br/>fifo"]',
            '    B3["u_sink<br/>sink"]',
            '    B1 ==>|"m_axis \u00b7 AXI-Stream \u00b7 10 bits"| B2',
            '    B2 ==>|"m_axis \u00b7 AXI-Stream \u00b7 10 bits"| B3',
            '    B3 -->|"led"| P',
            "    style P stroke:#e5484d,stroke-width:3px",
            "    style B1 stroke:#e5484d,stroke-width:3px",
            "    style B2 stroke:#e5484d,stroke-width:3px",
            "    style B3 stroke:#3e63dd,stroke-width:3px",
        ],
    )
    t.check("the clocks named", "about Clocks: clk (red), clk2 (blue)." in md, True)
    t.check("in a diagram tab, its instances' places Enter goes to", "  B1: u_src: src, clock clk, reset rst_n (top.sv:17)" in md and "diagram painted" in md, True)
    t.check(
        "the connections in its tables (t), a tab beside it, each at its place",
        [c for c in [
            "Block diagram: top: tables",
            "- u_src \u2192 u_fifo: m_axis (AXI-Stream), 10 bits on a_data, a_ready, a_valid. top.sv:17",
            "- u_fifo \u2192 u_sink: m_axis (AXI-Stream), 10 bits on b_data, b_ready, b_valid. top.sv:20",
            "- u_sink \u2192 top's ports: led, 1 bit on led. top.sv:21",
        ] if c not in md],
        [],
    )
    # Enter on a line of its tables: the place it names (u_fifo's, line 18).
    went = [l for l in t.once("workdir:%s;command:Show the block diagram (instances and the bundles between them);frame;diagramwait;key:t;settle;frame;key:Down;key:Down;key:Down;key:Down;key:Down;key:Return;settle;frame;docdump:0" % p, p + "/top.sv",
                              size="1400x900", cwd=p) if not l.startswith("[")]
    t.check("Enter on a table's line: its place", went[-1], "> |  fifo u_fifo(.clk(clk), .rst_n(rst_n),")


CDC = """module sync2(input logic clk, input logic d, output logic q);
  logic meta;
  always_ff @(posedge clk) begin
    meta <= d;
    q <= meta;
  end
endmodule

module top(input logic clk_a, input logic clk_b, input logic rst_n, input logic [7:0] din,
           output logic [7:0] dout, output logic flag_b, output logic [3:0] cnt_b);
  logic flag_a, req_a;
  logic [7:0] data_a;
  logic [3:0] cnt_gray_a, cnt_raw_a;
  always_ff @(posedge clk_a or negedge rst_n)
    if (!rst_n) begin
      flag_a <= 0; data_a <= 0; req_a <= 0; cnt_gray_a <= 0; cnt_raw_a <= 0;
    end else begin
      flag_a <= din[0]; data_a <= din; req_a <= ~req_a; cnt_gray_a <= cnt_gray_a + 1; cnt_raw_a <= cnt_raw_a + din[3:0];
    end
  sync2 u_flag(.clk(clk_b), .d(flag_a), .q(flag_b));
  logic req_s1, req_s2, req_s3;
  always_ff @(posedge clk_b) begin
    req_s1 <= req_a;
    req_s2 <= req_s1;
    req_s3 <= req_s2;
  end
  always_ff @(posedge clk_b)
    if (req_s2 ^ req_s3) dout <= data_a;
  logic [3:0] g1, g2;
  always_ff @(posedge clk_b) begin
    g1 <= cnt_gray_a;
    g2 <= g1;
  end
  always_ff @(posedge clk_b) cnt_b <= cnt_raw_a ^ g2;
endmodule
"""


def test_clock_domain_crossings(t):
    # Clock domains from yosys's flattened design: clk_a's registers and
    # clk_b's; a bit through a two-flop synchronizer (in an instance), req
    # through one, the data taken in under its synchronized toggle (an
    # enable), a Gray-coded count through two flops a bit, and a raw count
    # XORed straight into clk_b: flagged. rst_n resets clk_a's flip-flops
    # with no reset synchronizer: flagged.
    if not shutil.which("yosys"):
        t.skip("no yosys")
    t.init(INIT)
    t.write("c/top.sv", CDC)
    t.write("c/files.f", "top.sv\n")
    p = t.path("c")
    got = run(t, "workdir:%s;command:Show the clock domains and their crossings;messagewait:crossing;frame;mdwait" % p, p + "/top.sv", cwd=p)
    found = glob.glob(t.dir + "/**/clock-domains.md", recursive=True)
    md = open(found[0]).read() if found else ""
    t.check("the domains, by clock", [re.sub(r" \| [^|]*\|$", "", l) for l in md.split("## Domains")[-1].split("## Crossings")[0].strip().split("\n")[2:]],
            ["| clk\\_a | 18", "| clk\\_b | 25"])
    cross = [re.sub(r" \[[^]]*\]\([^)]*\)", "", l) for l in md.split("## Crossings")[-1].split("## Resets")[0].strip().split("\n")]
    t.check(
        "the crossings: the raw count flagged first; the synchronizers recognized",
        cross,
        [
            "- \u2717 cnt\\_raw\\_a (clk\\_a) \u2192 cnt\\_b (clk\\_b), 4 bits: no synchronizer recognized, and logic between the domains.",
            "- \u2713 data\\_a (clk\\_a) \u2192 dout (clk\\_b), 8 bits: taken in under an enable synchronized into this domain (req\\_s2): a handshake, or a mux that holds it.",
            "- \u2713 cnt\\_gray\\_a (clk\\_a) \u2192 g1 (clk\\_b), 4 bits: Gray-coded (by its name), through 2-flop synchronizers.",
            "- \u2713 req\\_a (clk\\_a) \u2192 req\\_s1 (clk\\_b), 1 bit: 2-flop synchronizer.",
            "- \u2713 flag\\_a (clk\\_a) \u2192 u\\_flag.meta (clk\\_b), 1 bit: 2-flop synchronizer.",
        ],
    )
    t.check("the crossing's place: the receiving register's", "[top.sv:34](" in md, True)
    t.check("the reset: released asynchronously", md.split("## Resets")[-1].strip(),
            "- \u2717 **rst\\_n**, used asynchronously in clk\\_a: an input of the design; released asynchronously in clk\\_a (no reset synchronizer there): flip-flops can leave reset on different cycles.")
    t.check("said", [l for l in got.split(" ;; ") if "crossing" in l], ["blit: 2 clock domains, 5 crossings, 1 with no synchronizer recognized"])


CDC_SAME = """module count(input logic clk, input logic rst_n, output logic [3:0] code);
  logic [3:0] n;
  always_ff @(posedge clk or negedge rst_n)
    if (!rst_n) begin n <= 0; code <= 0; end
    else begin n <= n + 1; code <= n ^ (n >> 1); end
endmodule

module top(input logic clk_a, input logic clk_b, input logic rst_n, input logic [3:0] din,
           output logic [3:0] grey_b, output logic [3:0] code_b, output logic [3:0] mode_b, output logic [3:0] raw_b);
  logic [3:0] ptr_grey, code_a, mode_a, raw_a;
  count u_count(.clk(clk_a), .rst_n(rst_n), .code(code_a));
  always_ff @(posedge clk_a or negedge rst_n)
    if (!rst_n) begin ptr_grey <= 0; mode_a <= 0; raw_a <= 0; end
    else begin ptr_grey <= din; mode_a <= din; raw_a <= din; end
  logic [3:0] g1, c1;
  always_ff @(posedge clk_b or negedge rst_n)
    if (!rst_n) begin g1 <= 0; grey_b <= 0; c1 <= 0; code_b <= 0; end
    else begin g1 <= ptr_grey; grey_b <= g1; c1 <= code_a; code_b <= c1; end
  always_ff @(posedge clk_b) mode_b <= mode_a;
  always_ff @(posedge clk_b) raw_b <= raw_a;
endmodule
"""


def test_clock_domains_one_verdict(t):
    # A Gray bus by name (grey), one made by hand in a module of its own, two
    # buses as they are and one reset let go into both clocks: what Problems
    # has is what the report flags, from the sources alone and from yosys's
    # netlist, before and after a crossing and a reset are accepted.
    t.init(INIT + 'blit.opt.hdl.lint = "none"\n')
    t.write("c/top.sv", CDC_SAME)
    t.write("c/files.f", "top.sv\n")
    p = t.path("c")
    have = shutil.which("yosys")
    t.write("bin/yosys", "#!/bin/sh\nexit 127\n", 0o755)
    none = {"PATH": t.path("bin") + ":/usr/bin:/bin"}

    def lists(env):
        got = run(t, "workdir:%s;problemswait:Clock domains;problemsdump;command:Show the clock domains and their crossings;messagewait:clock domains,;frame;mdwait" % p, p + "/top.sv", cwd=p, env=env)
        problems = {(a, b) for a, b in re.findall(r"W \d+:\d+ (?:Bus )?top\.(\w+) \(clk_a\) (?:is read by|crosses to) top\.(\w+) \(clk_b\)", got)}
        problems |= set(re.findall(r"Asynchronous reset top\.(\w+) goes to registers on (\w+) and", got))
        found = glob.glob(t.dir + "/**/clock-domains.md", recursive=True)
        md = open(found[0]).read().replace("\\_", "_").split("\n## Waived")[0] if found else ""
        rows = [l for l in md.split("\n") if l.startswith("- \u2717")]
        report = {(a, b) for l in rows for a, b in re.findall(r"- \u2717 (?:top\.)?(\w+) \(clk_a\) \u2192 (?:top\.)?(\w+) \(clk_b\)", l)}
        for l in rows:
            if "**" in l:
                name = re.search(r"\*\*(?:top\.)?(\w+)\*\*", l)[1]
                clocks = re.search(r"released asynchronously in ([^(]*) \(", l)
                clocks = clocks[1].split(", ") if clocks else [re.search(r"\*\* in (\w+):", l)[1]]
                report |= {(name, c) for c in clocks if "Waived in %s:" % c not in l}
        return sorted(problems), sorted(report), md

    every = [("mode_a", "mode_b"), ("raw_a", "raw_b"), ("rst_n", "clk_a"), ("rst_n", "clk_b")]
    left = [("raw_a", "raw_b"), ("rst_n", "clk_b")]
    accepted = "crossing top.mode_a -> top.mode_b: set once, before clk_b runs\nreset top.rst_n in clk_a: clk_a is stopped while it is held\n"
    for how, env in (("the sources alone", none), ("yosys", None)):
        if how == "yosys" and not have:
            t.skip("no yosys")
        if os.path.exists(p + "/.blit/accepted.txt"):
            os.remove(p + "/.blit/accepted.txt")
        problems, report, md = lists(env)
        t.check(how + ": the report is made so", "yosys elaborates and flattens it" in md, how == "yosys")
        t.check(how + ": nothing accepted: Problems, the report", (problems, report), (every, every))
        t.write("c/.blit/accepted.txt", accepted)
        problems, report, md = lists(env)
        t.check(how + ": a crossing and a reset accepted: Problems, the report", (problems, report), (left, left))
        t.check(how + ": their reasons in the report", ("Waived: set once, before clk_b runs." in md, "clk_a is stopped while it is held." in md), (True, True))
        t.check(how + ": both Gray-coded buses taken as safe", [bool(re.search(r"- \u2713 \S*%s \(clk_a\).*Gray-coded" % n, md)) for n in ("ptr_grey", "code(?:_a)?")], [True, True])


def test_clock_domains_from_the_sources(t):
    # The same design with no yosys: its problems as it is opened (the raw
    # count alone), each signal's width and domain after its declaration,
    # the problem waived with a reason and gone, the waiver's own problems,
    # and the report from the sources alone.
    t.init(INIT + 'blit.opt.hdl.lint = "none"\nblit.opt.editor.modal = true\n')
    t.write("c/top.sv", CDC)
    t.write("c/files.f", "top.sv\n")
    p = t.path("c")
    env = {"PATH": "/usr/bin:/bin"}
    if shutil.which("yosys", path=env["PATH"]):
        t.write("bin/yosys", "#!/bin/sh\nexit 127\n", 0o755)
        env["PATH"] = t.path("bin") + ":" + env["PATH"]
    got = run(t, "workdir:%s;problemswait:Clock domains;problemsdump;signalnotes" % p, p + "/top.sv", cwd=p, env=env)
    t.check("one problem: the raw count, where clk_b's register reads it", re.findall(r"file top\.sv \| >?W (\d+:\d+) (.*?) with no", got), [("34:30", "top.cnt_raw_a (clk_a) is read by top.cnt_b (clk_b)")])
    notes = got.split(" ;; ")[-1].split(" | ")
    for what in ("1: clk: 1 bit, clock clk_b; d: 1 bit, clk_a; q: 1 bit, clk_b", "2: 1 bit, clk_b", "11: 1 bit, clk_a", "12: 8 bits, clk_a", "21: 1 bit, clk_b"):
        t.check("a signal's width and domain, line " + what, what in notes, True)

    waive = "workdir:%s;problemswait:Clock domains;vim:34G;command:Waive the clock-domain problem\u2026;frame;text:%s;key:Return;frame;key:Return;messagewait:aived;settle;frame;problemsdump"
    got = run(t, (waive % (p, " ")).replace("key:Return;frame;key:Return;messagewait:aived;", "key:Return;frame;") + ";finddump", p + "/top.sv", cwd=p, env=env)
    t.check("no reason, no waiver, and the line still open", ("cnt_raw_a" in got and "(Not waived: " in got, os.path.exists(p + "/.blit/accepted.txt")), (True, False))
    got = run(t, waive % (p, "read once it has stopped"), p + "/top.sv", cwd=p, env=env)
    kept = open(p + "/.blit/accepted.txt").read().split("\n")
    t.check("the waiver, with its reason", kept[-2], "crossing top.cnt_raw_a -> top.cnt_b: read once it has stopped")
    t.check("its problem gone", ("cnt_raw_a" in got.split("button: ")[-1], "Clock domains" in got), (False, False))

    got = run(t, "workdir:%s;settle;frame;command:Show the clock domains and their crossings;messagewait:crossing;frame;mdwait" % p, p + "/top.sv", cwd=p, env=env)
    found = glob.glob(t.dir + "/**/clock-domains.md", recursive=True)
    md = re.sub(r" \[[^]]*\]\([^)]*\)", "", open(found[0]).read()) if found else ""
    t.check("the report, with no yosys: the sources' own", "From the design's sources alone" in md, True)
    t.check("its crossings, the waived one's reason", md.split("## Crossings")[-1].split("## Resets")[0].strip().split("\n"), [
        "- \u2713 top.cnt\\_raw\\_a (clk\\_a) \u2192 top.cnt\\_b (clk\\_b): no synchronizer. Waived: read once it has stopped.",
        "- \u2713 top.flag\\_a (clk\\_a) \u2192 sync2.meta (clk\\_b): 2 flip-flops in a row.",
        "- \u2713 top.req\\_a (clk\\_a) \u2192 top.req\\_s1 (clk\\_b): 2 flip-flops in a row.",
        "- \u2713 top.data\\_a (clk\\_a) \u2192 top.dout (clk\\_b): taken in under an enable synchronized from clk\\_a.",
        "- \u2713 top.cnt\\_gray\\_a (clk\\_a) \u2192 top.g1 (clk\\_b): 2 flip-flops in a row, Gray-coded."])
    t.check("what is waived, listed", "## Waived" in md and "Waived: read once it has stopped." in md.split("## Waived")[-1], True)

    # The waivers' own problems, in an older blit's file: one with no reason, one that waives nothing.
    os.remove(p + "/.blit/accepted.txt")
    t.write("c/.blit/cdc-waivers.txt", "crossing top.cnt_raw_a -> top.cnt_b\ncrossing top.flag_a -> top.*: gone\ncrossing other.a -> other.b: another design's\n")
    got = run(t, "workdir:%s;problemswait:Accepted findings;problemsdump" % p, p + "/top.sv", cwd=p, env=env)
    t.check("no reason: said, and nothing waived", (".blit/cdc-waivers.txt | W 1:1 This waiver has no reason" in got, "W 34:30 top.cnt_raw_a" in got), (True, True))
    t.check("one that waives nothing: said; another design's: not", ("W 2:1 This waives nothing" in got, "W 3:1" in got), (True, False))

    # Typed in: what the lines say follows, unsaved. Off: nothing.
    got = run(t, "workdir:%s;problemswait:Clock domains;vim:12Gf7r3;signalnotes" % p, p + "/top.sv", cwd=p, env=env)
    t.check("a width typed: said anew", "12: 4 bits, clk_a" in got, True)
    t.init(INIT + 'blit.opt.hdl.lint = "none"\nblit.opt.hdl.signal_notes = false\nblit.opt.hdl.checks = false\n')
    got = run(t, "workdir:%s;settle;frame;problemsdump;signalnotes" % p, p + "/top.sv", cwd=p, env=env)
    t.check("both off: neither", ("top.cnt_raw_a" in got, got.split(" ;; ")[-1].strip()), (False, "none"))


CDC_VHDL = """library ieee;
use ieee.std_logic_1164.all;

entity top is
  generic (W : integer := 8);
  port (clk_a, clk_b, rst_n : in std_logic;
        din  : in std_logic_vector(W - 1 downto 0);
        dout : out std_logic_vector(W - 1 downto 0));
end entity;

architecture rtl of top is
  signal data : std_logic_vector(W - 1 downto 0);
  signal go   : std_logic;
begin
  process (clk_a, rst_n) begin
    if rst_n = '0' then
      go <= '0';
    elsif rising_edge(clk_a) then
      go <= not go;
    end if;
  end process;
  process (clk_a) begin
    if rising_edge(clk_a) then data <= din; end if;
  end process;
  process (clk_b, rst_n) begin
    if rst_n = '0' then
      dout <= (others => '0');
    elsif rising_edge(clk_b) then
      if go = '1' then dout <= data; end if;
    end if;
  end process;
end architecture;
"""


def test_clock_domains_vhdl(t):
    # VHDL's the same: a bare enable and the bus under it, one reset let go
    # into two clocks (waived in one of them), widths from a generic.
    t.init(INIT + 'blit.opt.hdl.lint = "none"\n')
    t.write("v/top.vhd", CDC_VHDL)
    t.write("v/.blit/cdc-waivers.txt", "reset top.rst_n in clk_a: clk_a is stopped while it is held\n")
    p = t.path("v")
    got = run(t, "workdir:%s;problemswait:Clock domains;problemsdump;signalnotes" % p, p + "/top.vhd", cwd=p)
    for what in ("W 29:24 top.data (clk_a) is read by top.dout (clk_b) with no synchronizer", "top.go (clk_a) is read by top.dout (clk_b) with no synchronizer",
                 "Asynchronous reset top.rst_n goes to registers on clk_b and on clk_a as it is"):
        t.check("a problem: " + what, what in got, True)
    t.check("the reset waived in clk_a", "goes to registers on clk_a and" in got, False)
    notes = got.split(" ;; ")[-1].split(" | ")
    for what in ("8: 8 bits, clk_b", "12: 8 bits, clk_a", "13: 1 bit, clk_a"):
        t.check("a signal's width and domain, line " + what, what in notes, True)

    # Several problems: the cursor's line's is the one waived, not the first in
    # the list; with the list's own keys, the one picked there.
    t.write("w/top.vhd", CDC_VHDL)
    p = t.path("w")
    waive = "workdir:%s;problemswait:Clock domains;frame;%s;frame;command:Waive the clock-domain problem\u2026;frame;text:known;key:Return;frame;key:Return;messagewait:aived"
    t.init(INIT + 'blit.opt.hdl.lint = "none"\nblit.opt.editor.modal = true\n')
    run(t, waive % (p, "vim:29G"), p + "/top.vhd", cwd=p)
    t.check("the cursor's line's problem waived", open(p + "/.blit/accepted.txt").read().split("\n")[-2], "crossing top.data -> top.dout: known")
    run(t, waive % (p, "vim:29G;command:Show Problems"), p + "/top.vhd", cwd=p)
    t.check("the one picked in Problems waived", open(p + "/.blit/accepted.txt").read().split("\n")[-2][:6], "reset ")


BITS = """typedef struct packed {
  logic       valid;
  logic [1:0] op;
  logic [7:0] len;
} req_t;

module top #(parameter W = 32) (
  input  logic [W-1:0] data,
  input  logic         on,
  output req_t         req
);
  localparam READ = 2'b10;
  logic [31:0] ctrl_q;
  logic [3:0]  a, b;
  assign req = {on, READ, data[W-1 -: 8]};
  assign a = ctrl_q[7:4];
  assign b = data[K+3:K];
endmodule
"""

BITS_RDL = """addrmap uart {
  reg { field { sw=rw; } en[0:0] = 1'b0; field { sw=rw; } mode[5:3] = 3'b0; } ctrl @0x0;
};
"""

BITS_VHDL = """library ieee;
use ieee.std_logic_1164.all;
entity v is
  generic (W : integer := 16);
  port (d : in std_logic_vector(W - 1 downto 0); q : out std_logic_vector(7 downto 0));
end entity;
architecture rtl of v is
begin
  q <= d(W - 1 downto W - 4) & "1010";
end architecture;
"""


def test_bits_of_a_slice(t):
    # The hover on a slice, a concatenation, a register's part, with no
    # server: its width, place and fields; what is not known said; typed in,
    # said anew; the mouse's too; VHDL's.
    t.init(INIT + 'blit.opt.hdl.lint = "none"\nblit.opt.editor.modal = true\n')
    t.write("b/top.sv", BITS)
    t.write("b/regs/uart.rdl", BITS_RDL)
    t.write("b/v.vhd", BITS_VHDL)
    p = t.path("b")

    def hover(keys, name="top.sv"):
        got = run(t, "workdir:%s;frame;vim:%s;vim:K;hoverwait;frame;hoverdump:text" % (p, keys), p + "/" + name, cwd=p)
        return got.split(" ;; ")[-1]

    got = hover("15Gf-")
    t.check("a part-select: its width and place", got.split(" / ")[:2], ["data[W-1 -: 8] \u00b7 8 bits", "Bits 31:24 of data, which has 32 (31:0)."])
    got = hover("15Gf{")
    t.check("a concatenation: its width, the fields it is given to", got.split(" / ")[:2],
            ["{on, READ, data[W-1 -: 8]} \u00b7 11 bits", "Given to req's valid (its one bit), op (all 2 bits), len (all 8 bits)."])
    t.check("its constant's bits, under their field", ("\u2192 op" in got, "\u250210  " in got), (True, True))
    got = hover("16Gf7")
    t.check("a register's fields, from the project's map", got.split(" / ")[1:4],
            ["Bits 7:4 of ctrl_q, which has 32 (31:0).", "Register ctrl in uart.rdl.", "Its fields: mode (bits 2:1 of its 3)."])
    got = hover("17GfK")
    t.check("one that can't be worked out says so", got, "data[K+3:K] \u00b7 width not known / Because the value of K isn't known here.")
    got = hover("16Gf7r5")
    t.check("typed in: as it is now", got.split(" / ")[0], "ctrl_q[5:4] \u00b7 2 bits")
    # The mouse resting there, with no server: the same.
    got = run(t, "workdir:%s;frame;mouse:@15,20;wait:900;hoverwait;frame;hoverdump:text" % p, p + "/top.sv", cwd=p)
    t.check("the mouse's", got.split(" ;; ")[-1].split(" / ")[0], "ctrl_q[7:4] \u00b7 4 bits")
    got = hover("9Gfd", "v.vhd")
    t.check("VHDL's downto, a generic", got.split(" / ")[:2], ["d(W - 1 downto W - 4) \u00b7 4 bits", "Bits 15 downto 12 of d, which has 16 (15 downto 0)."])
    got = hover("9Gf&", "v.vhd")
    t.check("VHDL's concatenation", got.split(" / ")[0], 'd(W - 1 downto W - 4) & "1010" \u00b7 8 bits')


FAKE_VPP = r"""#!/bin/sh
# v++ -c --mode hls and vitis-run --mode hls, as a stand-in: what it was
# given said, and the reports (tests/hls's) written where Vitis HLS writes
# them under --work_dir.
echo "$(basename "$0") $*" >> "$HLS_LOG"
case " $* " in
  *" --csim "*) echo "INFO: [SIM 1] CSim done with 0 errors." ;;
  *" --cosim "*) mkdir -p hls/sim/report && cp "$HLS_FIXTURES/fir_cosim.rpt" hls/sim/report/ && echo "INFO: [COSIM 212-1000] *** C/RTL co-simulation finished: PASS ***" ;;
  *) mkdir -p hls/syn/report && cp "$HLS_FIXTURES/csynth.rpt" hls/syn/report/ && echo "INFO: [HLS 200-111] Finished Command csynth_design" ;;
esac
"""


def test_hls(t):
    # Vitis HLS's unified flow (an hls_config.cfg): each step run with v++
    # or vitis-run in the config's folder; synthesis and co-simulation then
    # show what they reported, each loop's latency and II and what needs
    # looking at. (A stand-in for the tools: tests/hls's reports are written
    # by hand in Vitis HLS's layout.)
    import os

    t.init(INIT)
    P = t.path("hlsp")
    t.write("hlsp/fir/hls_config.cfg", "part=xczu7ev-ffvc1156-2-e\n\n[hls]\nflow_target=vivado\nsyn.file=fir.cpp\nsyn.top=fir\ntb.file=fir_test.cpp\nclock=300MHz\n")
    t.write("hlsp/fir/fir.cpp", "void fir(int *y, int x) { *y = x; }\n")
    for tool in ("v++", "vitis-run"):
        t.write("bin/" + tool, FAKE_VPP, 0o755)
    log = t.path("hls.log")
    env = {"PATH": t.path("bin") + ":" + os.environ["PATH"], "HLS_LOG": log, "HLS_FIXTURES": os.path.join(t.here, "hls")}
    got = run(t, "workdir:%s;frame;command:Run HLS synthesis;diagramwait;buildwait;diagramwait;frame;docdump:60" % P, P + "/fir/fir.cpp", env=env)
    t.check("synthesis: v++ in the config's folder", open(log).read(), "v++ -c --mode hls --config hls_config.cfg --work_dir hls\n")
    for what, want in (
        ("its page", "HLS: fir"),
        ("a loop whose II was not met", "Loop `MAC_LOOP`: the initiation interval asked for was not met (31 achieved)"),
        ("a loop's row", "loop MAC_LOOP | 3979 | 13.130 | 9 | 31 | 128 | yes | II"),
    ):
        t.check("HLS: " + what, want in got, True)
    t.write("hlsp/fir/fir.cpp", "void fir(int *y, int x) {\n  SHIFT_LOOP: for (;;) {}\n  MAC_LOOP:\n    for (;;) {}\n}\n")
    got = run(t, "workdir:%s;frame;command:Show the HLS report;diagramwait;frame;vim:/loop MAC_LOOP;key:Return;key:Return;tablewait;frame;tabledump;key:shift+g;key:Return;diagramwait;frame;statusdump" % P, P + "/hls.txt", env=env).split(" ;; ")
    table = next((g for g in got if " 6 rows " in g), "none | none | none")
    t.check("Enter on its loops: a table, the longest first", (table.split(" 6 rows")[0], table.split(" | ")[2], re.findall(r"\d:(\w+),(\w+),(\w*),(\d+)", table)),
            ("HLS: fir \u00b7 Modules and loops", "sorted Latency (cycles) down",
             [("fir", "module", "", "4115"), ("fir_Pipeline_MAC_LOOP", "module", "fir", "3981"), ("MAC_LOOP", "loop", "fir_Pipeline_MAC_LOOP", "3979"), ("fir_Pipeline_SHIFT_LOOP", "module", "fir", "130"), ("SHIFT_LOOP", "loop", "fir_Pipeline_SHIFT_LOOP", "128")]))
    t.check("Enter on a loop no source has: said", "No source here has STORE_LOOP" in " ".join(got), True)
    got = run(t, "workdir:%s;frame;command:Show the HLS report;diagramwait;frame;vim:/loop MAC_LOOP;key:Return;key:Return;tablewait;frame;key:j;key:j;key:Return;diagramwait;frame;statusdump" % P, P + "/hls.txt", env=env).split(" ;; ")
    t.check("Enter on a loop: its label in the source", "fir.cpp | Ln 3," in got[-1], True)
    t.check("nothing of it written to blit's cache", cached_tables(t), [])
    open(log, "w").close()
    got = run(t, "workdir:%s;frame;command:Run the HLS C/RTL co-simulation;diagramwait;buildwait;diagramwait;frame;docdump:80" % P, P + "/fir/fir.cpp", env=env)
    t.check("co-simulation: vitis-run --cosim", open(log).read(), "vitis-run --mode hls --cosim --config hls_config.cfg --work_dir hls\n")
    t.check("co-simulation: its latency with the synthesis's", "| Verilog | Pass | 4115 | 4115 | 4115 | 4116 | 4116 | 4116 | 16463 |" in got, True)
    # On another machine: the project and its newest report looked for there.
    far = "ssh://box" + P
    got = run(t, "workdir:%s;remotewait;frame;command:Show the HLS report;diagramwait;remotewait;frame;docdump:80" % far, far + "/fir/fir.cpp",
              env=dict(env, BLIT_SSH=os.path.join(t.here, "fake-ssh.sh"), BLIT_FAKE_HOME=t.path("home")))
    t.check("another machine's report, both runs in it", ("HLS: fir" in got, "| Verilog | Pass | 4115 |" in got), (True, True))
    open(log, "w").close()
    # (Asked for while the report is still being read: done after it, not dropped.)
    run(t, "workdir:%s;frame;command:Show the HLS report;command:Run the HLS C simulation;diagramwait;diagramwait;buildwait;frame" % P, P + "/fir/fir.cpp", env=env)
    t.check("C simulation: vitis-run --csim", open(log).read(), "vitis-run --mode hls --csim --config hls_config.cfg --work_dir hls\n")
    # The classic flow's project itself opened: run from the folder it is in.
    t.write("classic/fir_prj/hls.app", "<project/>\n")
    t.write("classic/fir_prj/sol1/sol1.aps", "<solution/>\n")
    t.write("classic/fir_prj/fir.cpp", "void fir(int *y, int x) { *y = x; }\n")
    t.write("bin/vitis_hls", "#!/bin/sh\n{ pwd; echo \"$*\"; cat \"$2\"; } > \"$HLS_LOG\"\n", 0o755)
    C = t.path("classic/fir_prj")
    run(t, "workdir:%s;frame;command:Run the HLS C simulation;diagramwait;buildwait;frame" % C, C + "/fir.cpp", env=env)
    t.check("the project's own folder open: run from the one it is in", open(log).read().splitlines(),
            [os.path.realpath(t.path("classic")), "-f fir_prj/.blit-hls.tcl", "open_project fir_prj", "open_solution sol1", "csim_design", "exit"])



def test_waive_a_verilator_warning(t):
    # "Waive the Verilator warning…": a lint task's warning (Verilator's own)
    # waived in the source (lint_off and lint_on around its line), and in a
    # waiver file, each with the reason asked for, and neither without one; linted again with it, the warning is gone.
    vl = t.tool("verilator")
    t.init("blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n")
    t.write("w/top.sv", "module top(input logic [3:0] a, output logic [7:0] y);\n  assign y = a;\nendmodule\n")
    t.write("w/.blit/tasks.json", '{ "tasks": [ { "label": "Lint", "command": "%s --lint-only -Wall top.sv $(ls *.vlt 2>/dev/null)" } ] }\n' % vl)
    P = t.path("w")
    got = run(t, "workdir:%s;buildrun:Lint;buildwait;settle;problemsdump;vim:2G;command:Waive the Verilator warning…;frame;finddump;key:Down;key:Return;frame;text: ;key:Return;frame;finddump" % P, P + "/top.sv")
    t.check("no reason: nothing is written, and it says so", ("Not waived: a waiver needs its reason" in got, os.path.exists(t.path("w/verilator_waivers.vlt"))), (True, False))
    got = run(t, "workdir:%s;buildrun:Lint;buildwait;settle;problemsdump;vim:2G;command:Waive the Verilator warning…;frame;finddump;key:Down;key:Return;frame;text:a is small;key:Return;frame;statusdump" % P, P + "/top.sv")
    t.check("the warning, in Problems", "Operator ASSIGNW" in got, True)
    t.check("the choices", "In the source: lint_off and lint_on around the line" in got and "In the waiver file (.vlt)" in got, True)
    vlt = open(t.path("w/verilator_waivers.vlt")).read() if os.path.exists(t.path("w/verilator_waivers.vlt")) else ""
    t.check("the waiver file", vlt, '`verilator_config\n// Waived: a is small\nlint_off -rule WIDTHEXPAND -file "*top.sv" -lines 2\n')
    got = run(t, "workdir:%s;buildrun:Lint;buildwait;settle;problemsdump" % P, P + "/top.sv")
    t.check("linted with it: gone", "Operator ASSIGNW" in got, False)
    os.remove(t.path("w/verilator_waivers.vlt"))
    got = run(t, "workdir:%s;buildrun:Lint;buildwait;settle;vim:2G;command:Waive the Verilator warning…;frame;key:Return;frame;text:a is small;key:Return;frame;key:cmd+S;frame;lua:print(table.concat(blit.lines(0, 1, 6), ' / '))" % P, P + "/top.sv")
    t.check("in the source", got.split(" ;; ")[-1], "blit: module top(input logic [3:0] a, output logic [7:0] y); /   // Waived: a is small /   // verilator lint_off WIDTHEXPAND /   assign y = a; /   // verilator lint_on WIDTHEXPAND / endmodule")


PROFILED = """module alu(input logic clk, input logic [31:0] a, b, output logic [31:0] y);
  always_ff @(posedge clk) y <= a * b + (a ^ b);
endmodule
module fir(input logic clk, input logic [15:0] x, output logic [31:0] y);
  logic [15:0] t [0:31];
  always_ff @(posedge clk) begin
    t[0] <= x;
    for (int i = 1; i < 32; i++) t[i] <= t[i-1];
  end
  always_comb begin
    y = 0;
    for (int i = 0; i < 32; i++) y += t[i] * (i + 1);
  end
endmodule
module top;
  logic clk = 0;
  logic [31:0] a = 1, b = 3, y1, y2;
  alu u_alu(.clk, .a, .b, .y(y1));
  fir u_fir(.clk, .x(a[15:0]), .y(y2));
  initial begin
    repeat (300000) begin #1 clk = ~clk; a = a * 1103515245 + 12345; end
    $display("done %0d %0d", y1, y2);
    $finish;
  end
endmodule
"""


def test_profile_a_verilator_simulation(t):
    # "Profile the simulation (Verilator)": the configuration built again
    # with --prof-cfuncs and --prof-exec (two threads, so that there is a
    # schedule to report), run, and gprof's samples put to the modules and
    # to the Verilog blocks, and verilator_gantt's threads and sections, on
    # a page. Real Verilator, gprof, verilator_profcfunc and verilator_gantt.
    t.tool("verilator")
    t.tool("gprof")
    t.tool("verilator_profcfunc")
    t.tool("verilator_gantt")
    t.init(INIT)
    t.write("pr/top.sv", PROFILED)
    t.write("pr/top.f", "top.sv\n")
    t.write("pr/.blit/sim.json", '{ "configs": [ { "name": "fast", "simulator": "verilator", "filelists": ["top.f"], "top": "top", "options": ["--threads", "2", "-j", "0"] } ] }\n')
    P = t.path("pr")
    got = run(t, "workdir:%s;frame;command:Profile the simulation (Verilator);buildwait;settle;docdump:200" % P, P + "/top.sv")
    t.check("the page", "# Where fast's time goes" in got, True)
    for part in ("## By module", "| top |", "## The functions that took the most", "## Threads", "Thread utilization", "## The evaluation loop's sections (thread 0)", "eval"):
        t.check("it has " + part, part in got, True)
    t.check("the run's folder of its own", os.path.exists(t.path("pr/.blit/sim/fast-profile/profcfunc.txt")) and os.path.exists(t.path("pr/.blit/sim/fast-profile/gantt.txt")), True)


def test_a_simulation_from_a_fusesoc_core(t):
    # "Make a simulation configuration from a core…": the core's target
    # chosen, its files (its dependency's, found in the project, first;
    # the testbench's fileset taken as the target's tool is Verilator) as a
    # -f list, and a configuration that runs it, which real Verilator then
    # builds and runs. The page lists the cores.
    t.tool("verilator")
    t.init(INIT)
    here = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "hdlpkg")
    for src, dst in (("uart.core", "fs/uart.core"), ("utils.core", "fs/lib/utils/utils.core")):
        with open(os.path.join(here, src)) as f:
            t.write(dst, f.read())
    t.write("fs/rtl/uart_pkg.sv", "package uart_pkg; endpackage\n")
    t.write("fs/rtl/defs.svh", "`define GREETING \"from the core\"\n")
    t.write("fs/rtl/uart.sv", '`include "defs.svh"\nmodule uart(input logic clk); sync u(.clk); initial $display("uart %s", `GREETING); endmodule\n')
    t.write("fs/lib/utils/sync.sv", "module sync(input logic clk); endmodule\n")
    t.write("fs/tb/tb.sv", "module tb; logic clk = 0; uart u(.clk); initial begin #1 $finish; end endmodule\n")
    P = t.path("fs")
    got = run(t, "workdir:%s;frame;command:Show the HDL cores (FuseSoC, Bender);settle;docdump:60" % P, P + "/uart.core")
    t.check("the page", "## ::uart:0.1 (FuseSoC)" in got and "| sim | tb | verilator | rtl, tool_verilator ? (tb) |" in got and "## ::utils:1.0 (FuseSoC)" in got, True)
    got = run(t, "workdir:%s;frame;command:Make a simulation configuration from a core…;finddump;text:uart sim;key:Return;settle" % P, P + "/uart.core")
    t.check("made", got.split(" ;; ")[-1], 'blit: Simulation configuration uart_0.1-sim: 4 files from 2 cores ("Run the simulation…" runs it)')
    t.check("the list", open(t.path("fs/.blit/cores/uart_0.1-sim.f")).read(),
            "+incdir+%s/rtl\n%s/lib/utils/sync.sv\n%s/rtl/uart_pkg.sv\n%s/rtl/uart.sv\n%s/tb/tb.sv\n" % (P, P, P, P, P))
    run(t, "workdir:%s;frame;command:Run the simulation…;frame;key:Return;buildwait;settle" % P, P + "/uart.core")
    log = t.path("fs/.blit/sim/uart_0.1-sim/last.log")
    said = open(log).read() if os.path.exists(log) else "no log"
    t.check("Verilator ran it", "uart from the core" in said or said, True)


def test_a_spice_netlist_run(t):
    # "Run the SPICE netlist (ngspice)": real ngspice in batch on an RC
    # low-pass; the transient's voltages and current in the wave tab, as
    # reals, over the 20 us it ran; then an AC sweep and operating point,
    # their page: the -3 dB point of 1 kOhm and 1 nF (159 kHz).
    t.tool("ngspice")
    t.init(INIT)
    here = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "spice")
    for name in ("rc.cir", "ac.cir"):
        with open(os.path.join(here, name)) as f:
            t.write("sp/" + name, f.read())
    P = t.path("sp")
    got = run(t, "workdir:%s;frame;command:Run the SPICE netlist (ngspice);buildwait;settle;frame;wavewait;wavedump" % P, P + "/rc.cir")
    t.check("the transient in the wave tab", "rc.vcd: read" in got and "view 0 fs to 20 us" in got, True)
    for part in ("voltages.v(in)", "voltages.v(out)", "currents.i(v1)"):
        t.check("it has " + part, part in got, True)
    got = run(t, "workdir:%s;frame;command:Run the SPICE netlist (ngspice);buildwait;settle;frame;docdump:40" % P, P + "/ac.cir")
    t.check("the page", "# SPICE: ac.cir" in got, True)
    t.check("the -3 dB point", re.search(r"\| v\(out\) \| 0\.00 dB \| 1(59|60)(\.\d+)? kHz \|", got) is not None, True)
    t.check("the operating point", "| v(out) | 1 V |" in got, True)


VHDL_RX = """library ieee;
use ieee.std_logic_1164.all;

entity Uart_Rx is
    generic (W : integer := 8);
    port (
        clk : in std_logic;
        rst : in std_logic;
        d   : in std_logic_vector(W-1 downto 0);
        q   : out std_logic_vector(W-1 downto 0)
    );
end entity;

architecture rtl of uart_rx is
    type state_t is (IDLE, RUN);
    signal state : state_t;
begin
    process(clk)
    begin
        if rising_edge(clk) then
            if rst = '1' then state <= IDLE; else state <= RUN; end if;
            q <= d;
        end if;
    end process;
end architecture;
"""

VHDL_TOP = """library ieee;
use ieee.std_logic_1164.all;

entity top is
    port (clk : in std_logic; o : out std_logic_vector(7 downto 0));
end entity;

architecture rtl of top is
    signal r : std_logic;
    signal x : std_logic_vector(7 downto 0);
begin

    u_rx : entity work.uart_rx
        generic map (W => 8)
        port map (clk => clk, rst => r, d => x, q => o);
end architecture;
"""


def test_vhdl(t):
    # A VHDL design gets what a Verilog one does: its hierarchy (entities
    # and their instances), the path map (a dump's top.u_rx.state to its
    # declaration), an instance of an entity written at the cursor as VHDL,
    # its missing ports connected (`clk => clk`), a testbench written in
    # VHDL, the drivers of a signal from its lines; and the schematic says
    # plainly that yosys needs GHDL's plugin where it has none (a stand-in
    # yosys without it here).
    t.write("v/rtl/uart_rx.vhd", VHDL_RX)
    t.write("v/rtl/top.vhd", VHDL_TOP)
    t.write("v/files.f", "rtl/uart_rx.vhd\nrtl/top.vhd\n")
    t.write("bin/yosys", "#!/bin/sh\ncase \"$*\" in\n*'-m ghdl'*) echo \"ERROR: Can't load module './ghdl'\"; exit 1;;\n*'help ghdl'*) echo 'No such command or cell type: ghdl'; exit 0;;\nesac\nexit 0\n", 0o755)
    t.init(INIT + "blit.opt.editor.modal = true\nblit.opt.hdl.drivers = \"text\"\n")
    p = t.path("v")
    env = {"PATH": t.path("bin") + ":" + os.environ.get("PATH", "")}
    got = run(t, "workdir:%s;command:Show the design hierarchy;frame;finddump" % p, p + "/rtl/top.vhd", cwd=p)
    last = got.split(" ;; ")[-1]
    t.check("the hierarchy: top, and its uart_rx instance", "u_rx : uart_rx" in last and "top" in last, True)
    got = run(t, "workdir:%s;hdlpath:top.u_rx.state;frame;statusdump" % p, p + "/rtl/top.vhd", cwd=p)
    t.check("a dump's path to the VHDL declaration: state in uart_rx", "Ln 16, Col 12" in got.split(" ;; ")[-1] and "uart_rx.vhd" in got, True)
    got = run(t, "workdir:%s;vim:12G;command:Insert an instance of a module…;frame;text:uart_rx;key:Return;frame;vim::w<CR>;frame" % p, p + "/rtl/top.vhd", cwd=p)
    text = open(p + "/rtl/top.vhd").read()
    t.check("an instance of the entity, written as VHDL on the blank line",
            "    u_uart_rx : entity work.uart_rx\n        generic map (\n            w => 8\n        )\n        port map (\n            clk => clk,\n" in text, True)
    t.write("v/rtl/top.vhd", VHDL_TOP.replace("port map (clk => clk, rst => r, d => x, q => o)", "port map (rst => r, d => x)"))
    run(t, "workdir:%s;vim:13G;command:Add the instance's missing ports;frame;vim::w<CR>;frame" % p, p + "/rtl/top.vhd", cwd=p)
    text = open(p + "/rtl/top.vhd").read()
    t.check("its ports connected, VHDL's way", "port map (rst => r, d => x, clk => clk, q => open)" in text, True)
    run(t, "workdir:%s;command:Write a testbench for a module…;frame;text:uart_rx;key:Return;frame" % p, p + "/rtl/uart_rx.vhd", cwd=p)
    tb = open(p + "/rtl/uart_rx_tb.vhd").read()
    for what, part in (("the entity", "entity uart_rx_tb is\nend entity uart_rx_tb;"), ("its signals", "    signal d    : std_logic_vector(W-1 downto 0) := (others => '0');"),
                       ("the clock", "    clk <= not clk after CLK_PERIOD / 2 when not done else '0';"), ("the instance", "    dut : entity work.uart_rx\n")):
        t.check("a VHDL testbench: " + what, part in tb, True)
    got = run(t, "workdir:%s;vim:21G;vim:31|;command:Show the drivers and loads of the signal at the cursor;frame;finddump" % p, p + "/rtl/uart_rx.vhd", cwd=p)
    t.check("the drivers of state, from its lines", "drives  21: if rst = '1' then state <= IDLE" in got and "q <= d" not in got, True)
    got = run(t, "workdir:%s;command:Show the schematic;schematicwait;frame;schematicwait;schematicdump" % p, p + "/rtl/top.vhd", cwd=p, env=env)
    t.check("no GHDL plugin: said so", "GHDL's yosys plugin" in got, True)
    # The clock domains through yosys: the same is said there; and with the
    # plugin it is loaded, and the top named as GHDL names it.
    show = "workdir:%s;command:Show the clock domains and their crossings;messagewait:crossing;frame;mdwait"
    run(t, show % p, p + "/rtl/top.vhd", cwd=p, env=env)
    page = glob.glob(t.dir + "/**/clock-domains.md", recursive=True)
    t.check("the clock domains, no GHDL plugin: from the sources alone, and why", "GHDL's yosys plugin" in open(page[0]).read() if page else page, True)
    t.write("v/rtl/top.vhd", VHDL_TOP.replace("entity top is", "entity Top is").replace("of top is", "of Top is"))
    said = t.path("yosys.log")
    t.write("bin/yosys", "#!/bin/sh\necho \"$*\" >> '%s'\ncase \"$*\" in\n*'help ghdl'*) echo 'ghdl [options] unit'; exit 0;;\n*help*) echo 'No such command'; exit 0;;\nesac\n"
            "echo '{ \"modules\": { \"top\": { \"attributes\": { \"top\": 1 }, \"ports\": {}, \"cells\": {}, \"netnames\": {} } } }'\n" % said, 0o755)
    run(t, show % p, p + "/rtl/top.vhd", cwd=p, env=env)
    last = open(said).read().splitlines()[-1]
    t.check("the clock domains of a VHDL design: GHDL's plugin loaded, its top in lower case", ("-m ghdl" in last, "-e top" in last), (True, True))

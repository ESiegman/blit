# Verilog, SystemVerilog and VHDL

Verilog, SystemVerilog and VHDL: checks as you type, testbenches, simulations, formal runs, schematics drawn by yosys, waves that answer questions, and verification with UVM, regressions and coverage. FPGA builds have a page of their own.

**Out of the box**, with Icarus Verilog or Verilator installed: a
testbench runs from its gutter mark and its waves open in a tab. A
language server (slang-server or verible; vhdl_ls for VHDL) checks the
sources as you type, and yosys draws schematics. A missing tool is named,
with an Install button.

On this page:

- [Sources: structure, checks, instances and testbenches](#sources-structure-checks-instances-and-testbenches): [SystemVerilog's structure](#systemverilogs-structure) · [Verilog file lists](#verilog-file-lists) · [What the build reads](#what-the-build-reads) · [Checks of HDL sources](#checks-of-hdl-sources) · [Sensitivity lists, resets and clocks](#sensitivity-lists-resets-and-clocks) · [Clock domains](#clock-domains) · [The bits of a slice](#the-bits-of-a-slice) · [Instances](#instances) · [VHDL](#vhdl) · [Veryl, Amaranth and SpinalHDL](#veryl-amaranth-and-spinalhdl) · [Testbenches and rerun on save](#testbenches-and-rerun-on-save) · [Simulations with checkpoints](#simulations-with-checkpoints) · [Fuzzing a design (Verilator)](#fuzzing-a-design-verilator) · [Generated testbenches, clocks and IP](#generated-testbenches-clocks-and-ip)
- [HDL tests and formal runs](#hdl-tests-and-formal-runs): [Formal runs](#formal-runs) · [Test runners](#test-runners) · [cocotb](#cocotb)
- [Schematics and state machines](#schematics-and-state-machines)
- [Waves](#waves): [Values](#values) · [Plots](#plots) · [Two runs compared](#two-runs-compared) · [A value again](#a-value-again) · [Looking for a value](#looking-for-a-value) · [Names from the design](#names-from-the-design) · [Colours](#colours) · [The waves](#the-waves) · [Captures, protocol decoders and spectrum](#captures-protocol-decoders-and-spectrum) · [Scripts, models and timing violations](#scripts-models-and-timing-violations) · [Waves from simulation runs](#waves-from-simulation-runs) · [Limits of the wave reader](#limits-of-the-wave-reader)
- [SystemVerilog verification](#systemverilog-verification): [Simulation configurations](#simulation-configurations) ([firmware built first](#firmware-built-before-a-run)) · [FuseSoC, Bender and SPICE](#fusesoc-bender-and-spice) · [Regressions, logs, coverage and UVM](#regressions-logs-coverage-and-uvm) · [Firmware against the simulated design](#firmware-against-the-simulated-design) · [Custom instructions](#custom-instructions) · [A small processor, step by step](#a-small-processor-step-by-step) · [Interrupt latency](#interrupt-latency) · [Questions the waves answer: X sources, why this value, virtual signals, pipelines](#questions-the-waves-answer-x-sources-why-this-value-virtual-signals-pipelines)

## Sources: structure, checks, instances and testbenches

### SystemVerilog's structure

In SystemVerilog and Verilog, the
outline, breadcrumbs and sticky lines know modules, interfaces, programs,
packages, classes, functions, tasks, `always`, `initial` and named
`begin : label` blocks, generate blocks and instances (by their instance
names). Blocks of words fold as braces do: `module`…`endmodule`,
`begin`…`end`, `case`…`endcase`, `fork`…`join`, `function`…`endfunction`
and the like. `%` on either word goes to the other, and with the cursor
in one, both words are marked as a bracket and its pair are. In Vim,
`aB` and `iB` take the block of such words around the cursor (`case`
to `endcase`, `begin` to `end`) where it is nearer in than the braces
around it: `iB` takes the lines inside whole when the words are on lines
of their own (a `begin : label`'s label stays with it), and a count the
block around that.

### Verilog file lists

A project's file list (the one
`blit.opt.hdl.filelist` names, a path or a name in the working folder such
as `"lists/sim.f"`; else `files.f`, `rtl.f`, `sources.f`, `filelist.f`, or
any other `.f` in the working folder) is read
as simulators read one: sources, `+incdir+`, `-I`, `+define+`, `-D`, `-y`,
`-v`, `+libext+`, `--top`, nested `-f` (paths from the first list's
folder) and `-F` (from its own), `$VAR` and comments. verible is handed
what it says (a flat copy in blit's cache, as `--file_list_path`, since
verible's own lists have no `-f`), unless the list is `verible.filelist`,
which it reads itself. slang-server is given a flat copy too, a `.f` it
reads, with its `slang.setBuildFile` command once it is up (and again
when the list changes), so its macros, include folders and files are the
list's. In a list, `gf` on a word opens what it names
(`+incdir+rtl/inc` names its folder, `-F sub.f` the list). A file or
folder a list names that isn't there, a list that includes itself, and a
switch without its value are problems, under "File list" and the list's
name, found as the list is opened and each time it is saved. Another
machine's list (a working folder there, `ssh://host/...`) is read there,
with its design's sources, so that the hierarchy, the path map and the
schematic work on its design as they do here; its servers there are not
handed it (slang-server and verible find a list there themselves).
A project with simulation configurations (`.blit/sim.json`) has the
active configuration's lists as its file list instead (see
[SystemVerilog verification](#systemverilog-verification)).

### What the build reads

**Show what the build reads** (`\ h v <`) draws the design's sources in a
diagram tab: the file list or build script, each source with its number in
the order read, and the files they include, folder by folder where there
are many. Arrows go from a list to what it reads, from a source to what it
includes, and, dotted, from a file to one that uses its macros or
packages. Enter on a file opens it, `t` opens the tables beside the
diagram: every file with where it is read, what it includes and what it
declares; every macro with each place that defines it, its value there and
the files that use it; the include folders.

What it is read from is the file list or script in front; else the
project's file list; else the first build script under the working folder
that reads sources; else the sources blit finds. Lists are read as
[above](#verilog-file-lists). Scripts are Vivado's Tcl (`read_verilog`,
`add_files`, `synth_design`'s options), Quartus's `.qsf`, Radiant's and
Diamond's Tcl, yosys's `.ys` and Design Compiler's `analyze`: nothing is
run, blit works out their variables, `foreach`, `glob`, `file join` and
`source` itself. A line it can't work out is listed as such, and a file
in an `if` it can't decide is marked "perhaps".

The files are read as one compilation, macros carried from each source to
the next. In red in the diagram, and in the Problems tab:

- a file, or an included file, that is not there
- a macro nothing defines, or one used before the file that defines it
- a file read twice, and a header with no `` `ifndef `` around it that
  declares a module or package twice
- a macro whose value a later file changes
- a package or an entity used before the file that declares it (Vivado
  orders those itself), and a module declared in two files

Where nothing says the order, none is shown and none is checked.

It is drawn again as one of the files is saved, while its tab is open.

### Checks of HDL sources

A `.sv`, `.v`, `.vhd` or `.vhdl` file is checked as it is
opened and each time it is saved, its problems in the Problems tab (and
at their lines) under three headings:

- **Checks** and the file's name: blit's own, of its `always` blocks. A
  combinational block (`always @*`, `always @(*)`, `always @(a or b)`,
  `always_comb`) that leaves a variable unassigned on some path keeps its
  value there, a latch: said at the `if` with no `else` or the `case` with
  no `default` that lets it through, unless the variable was given a value
  before them. A blocking assignment (`=`) in a clocked block
  (`always_ff`, `always @(posedge clk)`) and a non-blocking one (`<=`) in a
  combinational block are said too; a variable the block declares itself
  is left alone. The checks of [the design's
  logic](#sensitivity-lists-resets-and-clocks), for Verilog and VHDL, are
  under this heading too. `blit.opt.hdl.checks = false` turns them all off.
- **Instances' ports** (Verilog): each instance of a module the design has, against
  that module's ports as they are now: a port the instance leaves out
  (one added to the module since, say), and one it connects that the
  module has not got. An instance connected by position is only checked
  for its count; one with `.*` for the ports it names. They are the
  whole design's, looked at again whenever one of its sources is saved.
- **Lint**: Verilator's `--lint-only -Wall` on the project's file list
  (`-f`, in the list's folder), else on the file, with the modules beside
  it, and in `rtl/`, `src/` and `hdl/` beside that and in the project's
  folder, found by `-y`; where Verilator is not installed, verible's
  `verible-verilog-lint` on the file. A VHDL file's is GHDL's syntax check
  (`ghdl -s`), else nvc's analysis (`nvc -a`), after the design's other VHDL
  files that it needs (the packages and entities it names), in their order.
  It runs on a worker; a file saved
  while it runs is linted once it ends. AMD's primitives (`BUFG`,
  `MMCME2_BASE`) and the IP cores in the project (their `.xci`, or the
  stubs Vivado wrote) are known to Verilator and slang, so a design that
  uses them is not said to have modules missing. Each line is a problem with
  Verilator's code (`UNUSEDSIGNAL`) or verible's rule. The project's
  waiver files (`.vlt`, Verilator's configuration, in its folder or one
  below) are given to Verilator with the sources.
  **Waive the Verilator warning…** (`\ h u W`), on a warning picked in
  Problems or on its line, asks why it is accepted (without a reason
  nothing is written) and writes the waiver, the reason in a comment
  (`// Waived: ...`) before it, either in the source,
  `// verilator lint_off CODE` before the line and `lint_on` after it,
  indented as it is, or in the project's waiver file (a `.vlt` it has, else
  a new `verilator_waivers.vlt` at its root): `lint_off -rule CODE -file
  "*PATH" -lines N`. A build of your own takes that file when it is given
  to Verilator with the sources. As such an entry goes by its line's
  number, blit lints a second time without the `.vlt` files where they have
  entries, and one that waives nothing now is said in Problems, with the
  lines its warning is at (see [Accepted
  findings](c-cpp.md#accepted-findings)).
  `blit.opt.hdl.lint` is `"auto"` (the default: Verilator, else verible,
  else none, quietly), `"verilator"` or `"verible"` (said when it is not
  installed) or `"none"`.

### Sensitivity lists, resets and clocks

These checks read a design's processes and assignments the same way in
Verilog and in VHDL, with no tool to install:

- **A sensitivity list that leaves out a signal** the block reads
  (`always @(a) q = a & b;`, `process (a)`): a simulation does not see it
  change, and the hardware does. For a clocked VHDL process, that is its
  clock and its asynchronous reset. In Verilog, a signal with no
  `posedge` or `negedge` in a list that has some is said too.
- **An asynchronous reset that is decoded** by logic that can glitch, such
  as a counter's comparison or a mask. Several resets put together so that
  any of them resets (`rst | ~rst_n`) are fine, and so is one that comes
  straight from a register.
- **An asynchronous reset taken both ways**: when high in one block and when
  low in another, or tested for the level its edge does not start it at.
- **An asynchronous reset that loads a signal** rather than a constant.
- **An asynchronous reset that leaves out a register** which the same block
  sets: the register keeps its value while the reset is held, so the reset
  becomes its clock enable. A block of its own, with no reset, is fine.
- **A clock that comes from logic** which can glitch: `clk & en`, a choice
  between two clocks, a counter decoded. A gate that holds its enable while
  the clock is active is fine (the enable from a latch open in the other
  half of the clock, or from a register on its other edge), and so are an
  inverted clock and one bit of a counter.

A clock or a reset is followed through names, and into the instances it is
given to, so a gated clock is found where only another file's module uses
it. blit says nothing where it cannot see what drives a signal, such as a
clock gate cell the design's sources do not have.

### Clock domains

Each time a Verilog, SystemVerilog or VHDL source is opened or saved, blit
reads the whole design's sources (the file list's, else those beside the
file and in the folder's `src/`, `rtl/` and `hdl/`) and works out which
clock each register runs on, through the instances and in either language.
It needs no other tool. What it finds unsafe is in the Problems tab under
**Clock domains**:

- **A crossing with no synchronizer**: a register fed, straight or through
  logic, from one on another clock.
- **A synchronizer that isn't one**: logic before its first flip-flop, its
  first flip-flop read by something besides the second, or a bus taken
  through it a bit at a time.
- **A memory of two clocks** read where nothing is synchronized to say what
  has been written.
- **An asynchronous reset** let go on another clock than its registers', or
  an input of the design let go as it is into clocks that have nothing to
  do with each other.
- **A reset crossing**: a register fed from one on the same clock that an
  asynchronous reset of its own can change between clock edges. A register
  with no asynchronous reset at all isn't reported.

These are taken as safe: one bit through two or more flip-flops in a row
(two registers, or one shifted), a bus that way if it is Gray-coded (by a
name with `gray`, `grey` or `gry` in it, or made as `b ^ (b >> 1)`), a
value taken in under an enable that came through such flip-flops from the
same clock, a FIFO's memory whose pointers did, and a reset let go through
flip-flops of the clock that uses it. The shapes are recognized, not proved.

Clocks made from one clock (divided, gated, inverted), or by one instance
of a module the design has no source of (a PLL), count as one: a timing
tool checks what goes between them. What goes into or comes out of such a
module, and what an input of the design runs on, isn't known, and nothing
is said of it.

**Waive the clock-domain problem…** (`\ h v U`), on one picked in Problems
or on its line, asks why it is safe and writes that to the project's
[accepted findings](c-cpp.md#accepted-findings), `.blit/accepted.txt`, to be
committed with the sources (or to your own, for you alone):

```
crossing cfg.mode_a -> filter.mode_b: written once, before clk_b runs
crossing status.* -> leds.*: a person looks at them
reset top.rst_n in clk_b: the board's supervisor lets it go in step
```

Names are `MODULE.SIGNAL`, as the problem says them, so a waiver holds
while the lines around it change, and `*` stands for any run of characters.
A waived problem is gone from Problems, and stays in the report below with
its reason. A line with no reason waives nothing, and says so in Problems,
as does one whose problem the design no longer has. The
`.blit/cdc-waivers.txt` of an earlier blit is still read.

Each signal's width and clock are shown, muted, after the line that
declares it, and follow what you type: `8 bits, clk_a`, `1 bit, clock`,
`1 bit, async reset`, `4 × 8 bits, clk_a` for an array, `clk_a + clk_b`
for logic of two clocks. Widths written with parameters are worked out;
where a module's instances differ, each is shown (`8 bits or 16 bits`). A
clock goes by its name at the top of the design. A line that already has
something after it (a problem, the values at the waves' cursor) keeps that
instead. `blit.opt.hdl.signal_notes = false` turns them off, and
`blit.opt.hdl.checks = false` the problems.

**Show the clock domains and their crossings** (`\ h v K`) opens a report
of all of them, the safe ones too
([more](#schematics-and-state-machines)).

### The bits of a slice

The hover (Vim's `K`, Cmd+I, or the mouse resting) on a slice, a
part-select or a concatenation says which bits it stands for, in Verilog,
SystemVerilog and VHDL, with no language server or other tool:

- **Its width, and its place in the whole signal**: `data[W-1 -: 8]` is 8
  bits, bits 31:24 of `data`, which has 32. Parameters, generics and
  packages' constants are worked out. Where the module's instances give a
  parameter different values, each is said. A range that goes up
  (`[0:7]`, `0 to 7`) or doesn't end at 0 is also counted from its lowest
  bit.
- **The fields it covers**: a packed struct's, or one element of several
  packed ranges, whole or in part ("len (bits 3:0 of its 8)"). A signal
  named for a register in one of the project's
  [register maps](#register-maps) (`ctrl`, `ctrl_q`, `r_ctrl` for CTRL) and
  as wide as it has that register's fields.
- **The same bits in a row**, with their numbers and names, and a line
  under those the slice takes. A constant in a concatenation, one the slice
  is compared with or given, or the value of a `localparam` is shown bit by
  bit under the fields it falls in.

In a concatenation, the cursor on one of its items marks that item's bits.
One that is all of what a signal is given (`req = {on, READ, len};`) shows
which of the signal's fields each item lands in, and says when the widths
differ.

What can't be worked out is said to be so, with the reason: an index that
a signal chooses has a width but no known place, and a range with a
parameter whose value isn't known has neither. A slice outside its signal,
or written the other way round, is said too.

### Instances

**Insert an instance of a module…** (`\ h v I`) lists the
design's modules (the index the hierarchy is read from, with their ports)
and writes the one chosen at the cursor's line (on it, when it is blank,
indented as the line above; else after it): its parameters with their
defaults by name (`.W(4)`), its name `u_MODULE` (with a number where the
file has one already), and its ports by name, each connected to a signal
of its own name, lined up. **Connect the instance's ports to same-named
signals** (`\ h v C`), with the cursor in an instance, adds each port it
leaves out that the module around it has a signal of the same name for
(`.irq(irq)`), after its last connection, as that one is written (a line
each, or on its line). **Add the instance's missing ports** (`\ h v M`)
adds the others too, left open (`.irq()`): the fix for an Instances' ports
problem.

### VHDL

![a VHDL UART transmitter, and its outline from vhdl_ls](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/vhdl.png)

`.vhd`, `.vhdl` and `.vho` files are VHDL: coloured by the
tree-sitter grammar (`blit --install-grammar vhdl`), `--` the comment for
`gc`, and given to `vhdl_ls` (rust_hdl) where it is installed. blit
writes `vhdl_ls` a configuration of its own (in its cache, as
`VHDL_LS_CONFIG`) unless the project has a `vhdl_ls.toml`: the
project's VHDL files as one library, `defaultlib` (`work` in each of
them, as VHDL has it), and, where Vivado is installed, its `unisim` library as a third party's, so `BUFG` and
`MMCME2_ADV` are found. A VHDL design is simulated through a simulation
configuration whose simulator is `ghdl` or `nvc` (see [SystemVerilog
verification](#systemverilog-verification)).

The design tools read VHDL as they read Verilog. An entity is a module
there: its generics are its parameters, and its architectures' signals,
constants, enumeration types, generate and block labels and instances
(`u : entity work.e port map (...)`, or a component's) are its own. So
the design hierarchy, the HDL path map (a dump's `top.u_rx.state`),
"Insert an instance of a module…" (written as `u : entity work.e
generic map (...) port map (...);` in a VHDL file), "Add the instance's
missing ports" (`clk => clk`, the rest `=> open`), "Write a testbench
for a module…" (a VHDL testbench, `E_tb.vhd`, for an entity) and the
drivers and loads (`gD`) all work on VHDL and on designs that mix the two.
VHDL is not case sensitive, and GHDL and nvc name everything in lower
case, so blit does too. "Run this testbench" on a VHDL testbench (an
entity with no ports) analyses the design's VHDL files as VHDL-2008 and
runs it with GHDL, else nvc, else Vivado's xsim (or the one
`blit.opt.hdl.simulator` names: `"ghdl"` or `"nvc"`), its waves in
`build/TB.vcd`. The schematic, the state machines and the drivers and
loads through the design need yosys to read VHDL, which takes GHDL's
yosys plugin (ghdl-yosys-plugin, part of the OSS CAD Suite): blit loads
it with `yosys -m ghdl` where it is there, and says so where it is not. An
error in the VHDL is said with its file and line, and a crash of the plugin
is said to be one.
Formatting a VHDL file uses VSG (`vsg --fix`) where it is installed and
`format.programs.vhdl` is not set.

### Veryl, Amaranth and SpinalHDL

A design in Veryl (`.veryl`), Amaranth (Python) or SpinalHDL (Scala) is
worked on in its own source. Its compiler writes Verilog, which
simulators and yosys read; blit reads there where each part came from,
and shows and opens the original line instead. Nothing needs setting up:
a folder is such a project by its `Veryl.toml`, by a `build.sbt`,
`build.mill` or `build.sc` with SpinalHDL among its libraries, or by
Python that imports `amaranth`.

**Editing.** Veryl and Scala have grammars (`blit --install-grammar
veryl`, `scala`) and language servers (`veryl-ls`; `metals` for Scala),
used where they are installed; Amaranth has Python's.

**Building.** The Build tab lists each project's tasks:

| | Tasks |
|---|---|
| Veryl | Build, Check, Test, Format, Documentation, Clean, and each of its tests with waves (`veryl test --wave --test NAME`) |
| SpinalHDL | each program (an object that `extends App`, or has a `main`) that writes Verilog or VHDL, or simulates; Compile, Test and Clean. Through sbt, or mill where the project is mill's; a `./sbt` or `./mill` in the folder first |
| Amaranth | each script that writes Verilog or simulates, and **Write NAME as Verilog** for each top component that needs no arguments (into `build/NAME.v`). With uv, the project's `.venv` or `venv`, else `python3` |

An error is a problem at the line it is about: Veryl's own errors and
warnings, with their other places as notes; Scala's; SpinalHDL's checks
of the design (`NO DRIVER ON`, `LATCH DETECTED`, `WIDTH MISMATCH`) at the
first line of your code in their stack; a Python traceback's the same
way, not in Amaranth's own files. A test of Veryl's that fails is in the Tests tab,
and a problem at the `$assert` that said so. What Verilator, yosys or
another tool finds in the generated Verilog is moved to the original
line too, the Verilog's own line a note under it.

**Waves.** A run that simulates opens its waves ([Simulation
runs](#simulation-runs)). From there everything goes to the original:
`g d` on a signal to its declaration, `g D` to what drives and reads it,
and beside the source's lines are their values at the wave cursor. From
the source, **Add the signal at the cursor to the waves** (`\ h v a`)
knows `io.count` as `io_count`, and a class used with several parameters
as each module made from it. [Rerun on save](#rerun-on-save) runs again
for these sources as for Verilog.

The design hierarchy, the block diagram, the schematic and the state
machines go to the original as well. Before the first build the
hierarchy shows what the sources declare.

**Show the Verilog made from this line, or its source** (`\ h v =`)
goes from a line to the generated Verilog and back. A line that made
several places lists them.

How exact a jump is depends on what the compiler wrote:

- Veryl writes a source map beside each file (`target/top.sv.map`): exact
  to the name. Without the maps nothing is known, so keep
  `sourcemap_target` as it is.
- Amaranth writes `src` attributes, which yosys keeps too. With
  `strip_internal_attrs=True` they are gone.
- SpinalHDL writes lines only with
  `SpinalConfig(genLineComments = true)`; without it blit finds each
  module and signal by its name in the Scala sources.

In a source edited since the last build, a signal is found by its name
where the line the Verilog says no longer has it.

### Testbenches and rerun on save

#### Testbenches

A module written with no ports (`module counter_tb;`,
parameters allowed) in a file that has an `initial` block is a
testbench: an open triangle in the gutter beside its `module` line runs
it when clicked, as **Run this testbench** (`\ h v b`) does for the one
the cursor is in. It is simulated in the Build tab's output terminal, in
the working folder, with the design's sources: the file list's (and its
include folders and macros) where there is one, else the Verilog sources beside it
and in the project's `rtl/`, `src/` and `hdl/`. `blit.opt.hdl.simulator`
says by what: `"auto"` (the default: the project's own simulator, the one
its `.blit/sim.json` configuration or its Makefile names, else Icarus
Verilog where it is installed, else Verilator, else Vivado's xsim; on
another machine, the first of those installed there), `"icarus"` (`iverilog
-g2012 -s TB`, then `vvp`), `"verilator"` (`--binary --trace`, with the configuration's options, its program run)
or `"xsim"` (`xvlog`, `xelab -debug typical`, then `xsim -tclbatch` with
a script of blit's that logs every signal into `build/TB.vcd`, runs it to
the end and quits). The run is a
simulation: what it says is read for problems, and the dump it writes
(`$dumpfile`, or xsim's VCD) opens in a wave tab as it ends (see [Waves](#waves)).
A testbench that writes no dump of its own gets one, `build/TB.vcd` of the
whole design, by a small module of blit's compiled beside it. A UVM
testbench the chosen [configuration](#simulation-configurations) is of
runs as that configuration says.

#### Rerun on save

**Rerun the simulation on each save** (`\ h u s`, again
to turn it off) does the last simulation run again (a testbench's, a
configuration's with its test and seed, or a task's that simulates) whenever
a Verilog or VHDL source (or one that Verilog is made from) is saved, but for
one of another project, once its folder is opened. Just before,
the run on show in its wave tab is kept to compare with (as **Waves:
keep this run to compare** keeps it), so as the new dump is read in the
same tab, with its view, cursor and markers, each signal that changed is
marked `differs`, its old value beside the new one at the cursor, and
`]c` and `[c` go to the differences. Each run is a whole run from the
start, unless the last one was run [with checkpoints](#simulations-with-checkpoints):
then the design goes on from the last checkpoint before the waves' cursor.

### Simulations with checkpoints

A long simulation can be run again from the middle after a change to the
design. **Run the simulation with checkpoints…** (`\ h u K r`) asks when to
save them (`every 10us`, or at times: `1us 2.5us`; a number alone is in ns)
and runs the active [simulation configuration](#simulation-configurations),
or with none the testbench in front, from the start. Change the RTL, put
the waves' cursor where the trouble is, and **Restart the simulation from
the checkpoint before the cursor** (`\ h u K b`) builds the design as it is
now and starts it from the last checkpoint before that time.

| Command | Keys | What it does |
|---|---|---|
| Run the simulation with checkpoints… | `\ h u K r` | runs from the start and saves the design's registers and memories at the times asked for |
| Restart the simulation from the checkpoint before the cursor | `\ h u K b` | runs the changed design from there; with no cursor in its waves, asks from which |
| Restart the simulation from a checkpoint… | `\ h u K p` | the same from one you pick |
| Check the restarted simulation against a full run | `\ h u K f` | runs the same sources from the start, and says whether the waves are the same from the checkpoint on, or where they first differ |
| Show the simulation's checkpoints | `\ h u K s` | a page: what changed, which registers are new and what each goes on from, which are gone, and the checkpoints |

The waves shown are the kept run's up to the checkpoint and the new run's
after it, in the same tab, compared with those shown before: what the change
changed is marked `differs`, and `]c` goes to the first difference. A
register the checkpoint knows nothing of starts with what its reset or its
declaration gives it, and is named. With **Rerun the simulation on each
save** on, each save restarts the simulation this way.

**Verilator and Icarus Verilog** can do it, each with a part of blit's
built in: a main program for Verilator, a VPI module for Icarus (it needs a
C compiler). Other simulators are told so, and VHDL is not read for this.
The project has to be on this machine.

**Only the design is restarted.** The testbench runs from the start each
time, as its place in its code cannot be saved; until the checkpoint the
design sleeps, and the testbench is given what the design gave it in the
kept run. So a restart saves the time the design's logic takes, not the
testbench's. The design is what the testbench makes instances of, as long
as it is worked out from its inputs and its registers alone. A module with a
delay, a wait, a random number, a file it reads, a call of C, an `inout` or an
interface port runs with the testbench, and the page says why.

**A full run instead**, with the reason said, when the change leaves the
saved state no good:

- the testbench changed, or a package, macro or included file it uses, the
  configuration, or the design's ports;
- a register has another width, reset value or initial value, or a state's
  name another number;
- the logic of a latch changed, an `initial` block of the design, or a file
  `$readmemh` reads;
- or, found as it runs, the testbench did something else before the
  checkpoint than it did in the kept run, or changed the design from outside.

A change whose effect shows before the checkpoint is not one blit can see
without a full run: the check above finds it, and an earlier checkpoint is
the answer. An assertion on earlier cycles (`$past`, `|=>`) sees none from before
the checkpoint; the page names it. At most 100 checkpoints are kept: with
`every`, a longer run saves them half as often from there on. All of it is in
`.blit/checkpoints/NAME`, which git ignores.

### Fuzzing a design (Verilator)

**Fuzz the design with coverage (Verilator)…**
(`\ h u z`) asks for a module with inputs (the one the cursor is in
first) and how long (seconds, or with a unit: `10 min`), then writes a harness for it in the
project's state folder (`hdl/fuzz-MODULE`), builds it with Verilator
(`--coverage-line --assert --trace`) and runs it as a simulation task,
as RFUZZ fuzzes RTL. Each input is 32 clock cycles of bytes driving the
module's inputs (clocks, known by their names, toggled: `clk`, `clk0`,
`sys_clk`, but not `clk_en` or `clk_sel`, which are inputs like the rest;
a reset held for two cycles then let go,
as a written testbench does); an input that reaches a branch no other
did (an `if`'s, a `case` item's) is kept and mutated in turn: bits
flipped, bytes changed, and the design's own constants (`8'h42`, `255`)
put into an input at a cycle, which is how it gets past comparisons with
them. The Build tab says how far it has got each second. As it ends, the
coverage over time opens as a table plotted, the coverage of the inputs
kept shows in the sources' gutters, and when an assertion failed (or
`$error`, `$stop`), the inputs that failed it are kept (`crash-N.bin`)
and the shortest is run again: its message is said with its place, and
its waves open. An input as wide as a parameter says (`[W-1:0]`) is driven
with the parameter's default, which is what the build has; inputs it cannot
size (a struct, an array) are left 0. The build has the
[file list](#verilog-file-lists)'s defines and include folders. A module with
nothing to drive (a clock and a reset alone) is not run, and blit says so.

### Generated testbenches, clocks and IP

**Write a testbench for a module…** (`\ h v B`) lists the design's
modules that have ports and writes `MODULE_tb` for the one chosen, in the
project's `tb/` where it has one, else beside the module: its parameters
as localparams (given to the instance), its ports as signals with their
ranges as written, the instance by name, a clock input (`clk`, `clock`,
`*_clk`) toggled every 5 ns, a reset (`rst*`, `reset*`; low when its name
ends in `_n`) held for two clock edges then let go, its other inputs 0,
its waves to `build/MODULE_tb.vcd`, and a place for its checks before
`$finish`. It is added to the file list where there is one, and opened.

#### cocotb testbenches

**Write a cocotb testbench for a module…** (`\ h u B`) does it in Python,
for a Verilog module or a VHDL entity, the one the cursor is in offered
first. It writes a folder `cocotb_MODULE` in the project with two files:
a `Makefile` naming the module's sources (those of the file list it needs,
with the list's include folders and macros; else those beside it and in
`rtl/`, `src/` and `hdl/`), and `test_MODULE.py`, for cocotb 2. Its clocks
run, its reset is held for four cycles (a reset is told from its processes,
else by its name), and two tests follow: one that says which outputs are
still unknown after the reset, and one that gives every input random
values for 200 cycles, an enumeration's only values it has. What the
outputs should be is yours to write where it says so. The [Tests
tab](#cocotb) lists and runs them, and `make` there does too. The simulator
is the one `blit.opt.hdl.simulator` or the project's configuration names,
else the first installed that cocotb drives (Icarus, Verilator, Questa,
Xcelium, VCS; for VHDL GHDL, nvc, Questa); `make SIM=…` takes another.

#### UVM testbenches

**Write a UVM testbench for a module…** (`\ h u U`)
writes `tb/MODULE_uvm/` for a Verilog module: the interface with its ports
(`MODULE_if.sv`), a package with the item, a random sequence, the driver,
monitor, scoreboard, agent, environment and `MODULE_test`
(`MODULE_uvm_pkg.sv`), and the module that drives the clock and reset and
starts the test (`MODULE_uvm_tb.sv`). It runs as written: 200 random
items, each cycle seen by the scoreboard, whose checks go in its `write`.
`MODULE_uvm.f` is its file list, and a [simulation
configuration](#simulation-configurations) of that name is added and
chosen, so that **Run the simulation…** (`\ h u r`) runs it; the file list
the project had is kept as the configuration `design`, to go back to with
**Choose the simulation configuration…** (`\ h u c`). The simulator is the
chosen configuration's, else the first installed of Questa, Xcelium, VCS,
xsim and Verilator, with the options each needs for UVM. Verilator comes
without the library: `UVM_HOME` must name the folder of a UVM it can
compile (`src/uvm_pkg.sv` in it). Icarus runs no UVM.

Neither is written over: where a module's is there already, it is opened.
A module with a SystemVerilog interface for a port is refused, as its
bits cannot be driven from outside.

#### Waves replayed as a testbench

**Write a testbench that replays the waves…** (`\ h u Y`) turns the dump in
the wave tab into a test of one module. It asks which instance (that of
the row chosen is first, of those whose module is in the design and whose
inputs are in the dump) and writes `MODULE_replay_tb` in SystemVerilog, or
in VHDL for an entity: the module with the parameters that instance had,
given the inputs the dump has at the times it has them, its outputs
compared with the dump's. With a stretch chosen (`v` in the wave tab) the
outputs are compared only there. The inputs are still given from the
dump's start, since what the design holds by then comes from them; past
two million steps, from the last reset before the stretch.

**Run this testbench** runs it, in Icarus, Verilator, xsim, GHDL or nvc.
It ends with `PASS`, or with each mismatch at its time in the dump (`at
1250000 ps: count is 7, and was 8`; the first 20 of them) and a failure.
The steps are read from a file beside it, `MODULE_replay_tb.sv.vec`
(`+vectors=PATH`, or the generic `VECTORS` in VHDL, for one elsewhere).
Bits the dump has as X or Z are not compared. An X from the design counts
once the bit has been known, and an output that never was known fails. Two
testbenches can change an input at a clock's edge, one just before it and
one just after, and leave the same dump; so the design is run both ways
side by side, and the way that first differs from the dump is dropped.

It is refused, and why is said, where the dump cannot tell what went in:
an input that is not in it, an `inout`, a stretch after a `$dumpoff`, an
ILA's capture. A second replay of a module takes the next name
(`MODULE_replay2_tb`), and each is added to the file list where there is
one.

#### Clocks and IP

**Make a clock (PLL or MMCM)…** (`\ h v k`) asks for the FPGA's PLL, those
of the project's part first, then for the clock in and those wanted out, in
MHz (`100 -> 25, 40`), and works out its settings within the limits of the
part's speed grade: those whose outputs come nearest, then with the fastest
VCO (the least jitter; the slowest or a middle one where the maker asks for
that). It writes them as a module of their own beside the file in front
(`clk_mmcm.v` or `clk_pll.v`), its first line saying what each output gives
(and what was asked where that differs), adds it to the file list, and puts
an instance of it at the cursor, its clock in the module's clock input and a
wire for each output named by its frequency (`clk_25mhz`). The PLLs are the
7 series', UltraScale's and UltraScale+'s MMCM and PLL, Lattice's iCE40,
ECP5, MachXO2 and MachXO3, Gowin's, Intel's Cyclone IV, Cyclone 10 LP and
MAX 10, and [any described in the project](embedded.md#clocks); there the
other settings that come near can be compared too, and settings checked.

An FPGA project's
`build.tcl` reads IP made in Vivado's catalog and kept as sources
(`ip/NAME/NAME.xci`) with `read_ip`; **Regenerate the IP (.xci)** (`\ h v
G`) makes the IP's output products again: the `.xci` in front, else every
one under the working folder, read into an in-memory project for the part
it names (else `build.tcl`'s), upgraded where it is an older Vivado's,
generated and synthesized out of context, by `vivado -mode batch` in the
output terminal (`.blit/ip.tcl`, the script, is left for a look).

## HDL tests and formal runs

### Formal runs

Each SymbiYosys file (`*.sby`) in the project's folder,
or a folder in it, is listed under its name with a row for each of its
`[tasks]` (`bmc`, `prove`, `cover`; a file without tasks is one row).
Running them runs `sby -f FILE TASK…` in the file's folder (one sby for
each file's tasks chosen), in the output terminal. How each went is
read from the task's own folder sby writes beside the file
(`counter_bmc/status`, and its `logfile.txt`): PASS a tick; FAIL, ERROR,
TIMEOUT and UNKNOWN a cross, with the property that failed and its step
("Assertion failed at counter.sv:9 in step 3"), or sby's error. A failed
assertion is a problem in the [Problems tab](code.md#side-panel) at its line, in
the file as `[files]` names it ("Assertion failed: counter.no_wrap in
step 3"; a failure in an induction step is not one, as it is not the
design's). **w** on a task's row, or "Show the test's waves" (the Tests
tab's test chosen, else the first that failed), opens its counterexample
(`engine_0/trace.vcd`) in a [wave tab](#waves), the cursor at its end,
the step that failed.

![a SymbiYosys run in the Tests tab: an assertion failed under its line, and its counterexample in the waves](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/formal.png)

### Equivalence checks

An [EQY](https://github.com/YosysHQ/eqy) file (`*.eqy`) proves that two
versions of a design do the same: its `[gold]` part reads the one known
to be good, its `[gate]` part the changed one (or the netlist made from
it), and its `[strategy]` parts say how each pair of outputs and registers
is proved:

```
[gold]
read_verilog rtl/pwm_gold.v
prep -top pwm

[gate]
read_verilog rtl/pwm.v
prep -top pwm

[strategy sby]
use sby
depth 5
engine smtbmc z3
```

It is a row in the Tests tab as a formal run is, found in the same
folders, and running it runs `eqy -f FILE` in the file's folder. A tick
says that every partition (an output, or a register the two have in
common) was proved equal. A cross says which differ ("Not equal:
pwm.out"), which could be neither proved nor disproved, or eqy's error.
Each that differs is a problem in the Problems tab where the changed
design declares it, with where the good one does.

**w** on the row, or "Show the test's waves", opens the difference: the
signals that differ, the good design's beside the changed one's
(`gold.out`, `gate.out`: the partition's outputs, then the signals inside
it), then its inputs, with the cursor at the first time the outputs
differ. Where several partitions differ, blit asks which.

A proof by eqy's own `sat` strategy is not believed where it proves
nothing: yosys before 0.72 finds any two designs equal with it where a
register of the good one has no initial value. blit shows such a run as
not proved and says why; the `sby` strategy proves them with any yosys.

### Test runners

VUnit's tests (a `run.py` with `vunit` in it, listed
with `run.py --list`, run with `--xunit-xml`, by the [project's
Python](python.md#the-projects-python)) and SVUnit's (the `` `SVTEST``s of each
`*_unit_test.sv`, named `module_ut.test` as its report names them, run
with `runSVUnit`, `--filter` for those chosen, its `tests.xml` read) are
listed under the runner's name and its folder (the project's, or one in
it), and run in that folder, each runner's in one command. **w** on one
of their rows opens the dump (`.vcd`, `.fst`) its last run wrote under
that folder, one whose path names the test first (VUnit's folder for
each test under `vunit_out/test_output`), else the newest; one that
wrote none says so. Dumps are written as the testbench or the simulator
is told to (VUnit with GHDL's `--wave` in `ghdl.sim_flags`, say).

### cocotb

A folder whose `Makefile` includes cocotb's makefiles
(`include $(shell cocotb-config --makefiles)/Makefile.sim`) has its
test modules' tests listed under "cocotb": the modules its
`COCOTB_TEST_MODULES` names (`MODULE` before cocotb 2.0), each a Python
file beside it, each `@cocotb.test()` function in them a test, named
`module.test` as cocotb's `results.xml` names it. All of them run with
`make WAVES=1` (so Icarus, Verilator, Questa and Riviera write waves;
**w** opens the newest dump the run wrote, `sim_build/counter.fst`), and
each is marked as `results.xml` says, a failure with its assertion's
message and traceback (**v**). Those chosen run one at a time, each by a
make run of its own with `COCOTB_TEST_FILTER` (cocotb's makefiles put it
in a shell command unquoted, so it can hold one name and no
alternatives); before cocotb 2.0, all at once with `TESTCASE`. **d**
debugs one: blit runs it as Enter does, its simulator's Python given a
`sitecustomize.py` of blit's (on `PYTHONPATH`) that has debugpy listen
on a port of its own and wait, in the simulator only (not in the
`cocotb-config` runs make starts), and the debugger attaches as soon as
it listens (waiting up to two minutes for the design to be built and
the simulation to start). Breakpoints in the testbench then stop it, its
coroutine's frames and variables (`dut`, the values read from it) in the
Debug tab. debugpy must be installed in the Python cocotb uses (`pip
install debugpy`); without it the terminal says so. A cocotb test run
through pytest (cocotb's Python runner, `cocotb_tools.runner`) is a
pytest test, listed and debugged as pytest's are.

Other runners are added in init.lua, as shell commands blit runs:

```lua
blit.tests.add("Mine", {
    detect = "tests.cfg",            -- a file's name or a glob, or a list of them: in the folder or a folder in it
    contains = nil,                  -- text that file has in it, if it must
    list = "cat tests.cfg",          -- prints the tests, a name a line (a line with a space is not one)
    run = "./go.sh {junit}",         -- runs them all, writing a JUnit report to {junit}
    some = "./go.sh {junit} {tests}",-- runs those chosen (without it: run, with their names after)
    junit = nil,                     -- or the report run writes itself, in that folder
})
blit.tests.remove("SVUnit")          -- a built-in runner (or one of init.lua's) no longer looked for
blit.tests.runners()                 -- the runners looked for
```

In the commands `{tests}` is the tests chosen, each a word, `{tests:SEP}`
the same joined by SEP into one word (SVUnit's `--filter {tests::}`),
`{junit}` the report's path and `{python}` the project's Python. A
runner's tests are matched to the report's by name, or by its
`classname.name`. Where a runner is found and lists none, the tab says
what its list said last.

## Schematics and state machines

**Show the schematic** draws a Verilog or SystemVerilog design as yosys
reads it. Its sources are the project's file list (see Verilog file
lists, under Language servers), with its include folders, defines and
`--top`, or else the `.sv` and `.v` files beside the file in front. The
top is the list's, else the module of the file in front, else the one
yosys finds. yosys runs with `read_slang` where it has that front end,
keeping each module as its own (`--keep-hierarchy`), and otherwise with
its own `read_verilog -sv`, which reads less of SystemVerilog (blit says
so once). So it does where `read_slang` crashes on the design, as yosys
0.71's does on the Verilog Amaranth writes. yosys-slang keeps no names for an enum's values; a state
machine's states are then named from the source's `typedef enum` that
the state signal is declared with. Then it runs `hierarchy`, `proc` and
`opt`, and blit reads the netlist. It runs in the list's folder, or with no
list in the working folder, which is where a `$readmemh("fw/rom.hex")` looks
first, as in the project's own build. Where yosys isn't installed, blit says
so, with Install where it can install it. Another machine's design
(the working folder or the file in front there) is read there first,
which blit says, and yosys runs there, on that machine's paths; `gd`
goes to its sources there.

![a UART receiver's schematic made by yosys, one register chosen](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/schematic.png)

The tab shows one module, left to right:
- its inputs at the left edge and its outputs at the right;
- each cell as its symbol: gates, a multiplexer with its inputs' select
  values, a flip-flop with its pins and a clock wedge, operators (+, ==,
  <<), and a submodule as a box with its module, parameters, instance and
  pins;
- wires from the pin that drives a net to each pin it drives, a bus
  thicker with its width, and a part of one with its bits (`[7:4]`),
  leaving the bus at a ripper: the corner where it turns off the bus cut
  at 45 degrees, the bus's width before it and the part's after (where
  the part runs on straight to its pin, it narrows where it parts from
  the bus);
- a constant as its value at the pin it drives (`8'h55`);
- clocks, resets and nets that drive more than 16 pins as a stub with the
  net's name at each pin, not wired.

Wires run across and down, each finding its way around the boxes and the
words beside them: none crosses a box or a word, and two nets cross but
never run along each other. A net's wires share a trunk, with a dot where
three or more ways meet; one that goes back to the left (a register's
output feeding what feeds it) finds its way around too. A pin fed from
several places (parts of a bus from different drivers, constants between
them) has a row for each, the most significant at the top. A module's
inputs are a column at the left and its outputs one at the right, each
level with what it is wired to where there is room. (In a very large
module, the wires past what the search has time for are drawn across and
down without it.) The picture moves and zooms as a picture's tab does.

| | |
|---|---|
| `h` `j` `k` `l` | choose the cell or port that way |
| Enter | on a submodule: its own schematic; Backspace comes back out |
| `gd` | the chosen one's place in the source |
| `g w` | the chosen port's net, or a cell's output net, in the waves (see the path map below) |
| `v` | the gate view, or back to the RTL view |
| `+` | (gate view) the cone one level deeper |
| `>` | (gate view) what drives the chosen cell, added to the cone |

**Show the name at the cursor in the schematic**, from a source, shows the
schematic of the module the cursor is in (gone into from the top) with
the signal or instance at the cursor chosen: a port, an instance's box,
or else the cell that drives the signal's net. A signal yosys optimised
away is said to be.

The **gate view** (`v`) is the same module after yosys's `synth`, made
the first time it is asked for (the hierarchy kept, so Enter and
Backspace work as before): its gates (AND, NAND, OR, XOR, NOT,
multiplexers) and flip-flops. A module synthesised is too large to read
whole, so it opens as a cone: the cells within two levels of what drives
the chosen port or cell's nets (with nothing chosen, the module's
outputs). A pin fed from a cell outside the cone shows a stub with the
net's name and an ellipsis. `+` takes the cone a level deeper, and `>`
adds what drives the chosen cell; the cone is laid out again each time.
The bottom line says how many of the module's cells it shows, and what
it is drawn back from. Going into a submodule opens a cone of its own,
back from its outputs.

**Show the design hierarchy** lists the design from each top (a module
no other instantiates) down through its instances, `instance : module`,
read from the sources' text (the file list's, else the files beside the
one in front, open tabs as they are), as a tree in the find box: each
top's first level open (the first reading of a design of 200 files or more
goes on in the background, and what needs it comes when it is done), **Right** on an instance making its level (▸ not
made yet, ▾ open), **Left** closing an open one or going to the row it
is under. Where slang-server runs for the file in front, the levels are
its elaborated ones (`slang.getScope`): a generate loop's blocks each a
row (`g[0]`, `g[1]`, ...), as the text alone cannot give them. Enter goes
to the instance. Each row has its instance's parameters after its module:
those the instance sets, as it sets them (`.W(16)`, by name or by
position), and the others' defaults (`N=4`), each worked out where it can
be from the values above it (`.W(N)` with the outer N 5 is `.W(5)`, a
default `D = W * 2` then `D=10`; `$clog2` too); a value that is not a
number is shown as written. The same
index is the **path map**: in a wave tab, `gd` on a signal goes to where
the sources declare it, whatever wrote the dump (`top.u_rx.state`,
Verilator's `TOP.top…`, Vivado's `top/u_rx/state_reg[1]`, Quartus's
`top|u_rx`, generate blocks' `gen[3]`), or to its module when no
declaration of it is found.

The path map works the other way too, with a wave tab open (the first one
on show, else the first open):
- **Add the signal at the cursor to the waves** (in a Verilog source)
  adds the signal under the cursor to the wave tab, after its row chosen,
  and chooses it; a signal already there is chosen. Where the design has
  several instances of the module, a list asks which. A schematic's `g w`
  does the same for its chosen port's net, or a cell's output net.
- **Show the drivers and loads of the signal at the cursor**, and `gD` on
  a signal in a wave tab, follow the signal through the elaborated
  design. yosys reads the design's sources (through slang, where the
  yosys there has `read_slang`; else its own reader), elaborates and
  flattens it, and the list has, for each instance of the signal's
  module:
  - its own module's lines that drive it (`q <=`, `q =`, `assign q`, a
    part of it, an instance's output wired to it);
  - what drives it from elsewhere in the design, through ports however
    deep (`drives  top.u_cnt  counter.sv:2: always_ff …`);
  - the names its bits have in other instances (`wired   top.u_cnt.q`,
    `wired   top.odd n[0]` for a part of it);
  - its module's lines that read it, then what reads it elsewhere, the
    design's own outputs among them.

  It comes in a moment, once yosys has run (on the design's machine, for
  another machine's). Enter goes to the line. Where yosys is not
  installed, cannot read the design, or the signal is not in what it
  made (an instance never made, optimised away), the list has the
  module's own lines, and says why. `blit.opt.hdl.drivers = "text"` asks
  for the module's own lines alone, at once. A type's name (`state_t`)
  or an enum's value (`IDLE`) is said to be one, not taken for a signal.
- After each line on show of a module's source, the values at the wave
  cursor of the signals the line names, muted (`odd = 1, n = 1`), for
  the instance the row chosen in the waves is of (else the module's first
  in the dump). They follow the cursor. `blit.opt.wave.source_values =
  false` leaves them out.

**Show the block diagram** (`\hvf`) draws the module the cursor is in
(else the design's top) one level deep: a box per instance, and the
module's own ports as one box. Ports that share a prefix (`s_axis_*`,
`m_axi_*`, `rx_*`) are a bundle, and so is an interface's port. A bundle
between two instances is one thick edge, labelled with its protocol
(AXI-Stream, AXI, AXI-Lite, APB, Wishbone, valid/ready, req/ack, or the
interface's name, from the ports' last words) and its width, pointing
the way most of its bits go. Each box's border is its clock's colour,
named above the diagram. Clocks and resets (`clk`, `aclk`, `*_clk`,
`rst_n`, `aresetn`, ...) aren't drawn as edges. It opens in a [diagram
tab](files.md#diagram-tabs): an instance chosen says its module, clock
and reset, `Enter` on one whose module has instances of its own goes a
level down (`Backspace` back up), else to its place in the source (`s`
always does), and its tables (`t`) list each instance and each
connection with a link to its place. It is read from the sources, not elaborated, so a width
written with a parameter (`[W-1:0]`) counts as `?`.

**Show the clock domains and their crossings** (`\hvK`) has yosys
elaborate and flatten the design (as for the drivers and loads above),
then sorts every flip-flop by its clock. A flip-flop fed, through logic,
from one on another clock is a crossing, and each crossing is listed
with the synchronizer recognized there:

- flip-flops in a row in the receiving domain, the first fed straight
  from the other domain and feeding only the next (one bit);
- the same for a bus that is Gray-coded, by the rule Problems has for it
  ([Clock domains](#clock-domains));
- a bus taken in under an enable that comes through such a synchronizer
  (a handshake, or a mux that holds the data).

Anything else is flagged with a ✗: no synchronizer, logic between the
domains before the first flip-flop (it can catch a glitch), or a bus
through two-flop synchronizers that isn't Gray-coded. Each crossing
links to the receiving register's place. The asynchronous resets follow:
the domains each one resets, and whether its release goes through a
reset synchronizer there (flip-flops it resets that are fed a constant,
whose output resets the rest). The shapes are recognized, not proved,
and run from source before synthesis, so Vivado's `report_cdc` (see
*Vivado's reports*) is still the word after it. A crossing or a reset the
project waives (see [Clock domains](#clock-domains)) is ticked, with its
reason (a reset once it is waived in each clock it is flagged in), and the
report ends with everything waived. Where yosys isn't installed,
or can't read the design, the report is made from the sources alone, and
says so.

**Show the state machines** runs yosys's `fsm_detect` and `fsm_extract`
on the same sources and draws each state machine it finds as a state
diagram (a list to choose from when there are several). States are
named by the enum the state signal is. The input that sends every state
to the reset state is drawn as where it starts. Each transition is
labelled with its condition on the inputs, a comparison yosys made shown
as written in the source (`n == 3'd7`), and a state staying where it is
isn't drawn. `j` and `k` choose a state, and Enter or `gd` goes to its
`case` item in the source. With a wave tab open whose dump has the state
signal, the state the machine is in at the wave cursor is the one lit,
following the cursor (for the instance the row chosen there is of, else
the first). `g w` adds the state signal to the waves and chooses it.
**Run the state machine** steps the one on show, a condition at a time, and
marks states nothing reaches
([Running a state machine](files.md#running-a-state-machine)).

## Waves

A simulation's dump (`.vcd`) opens in a tab of its own, as its waves, not
its text: from Go to file, the file tree, a link or the command line. Its
signals are listed down the left with their values at the cursor beside
them; their waves run to the right under a ruler of times. The row at the
bottom says the file, the stretch of time it covers, how many signals it
has and how large it is, how much of it is read while it is being read,
and how much time the view spans.

![waves: a counter's bus opened into its bits, two markers and the time from each to the cursor](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/waves.png)

The dump is read on a thread of its own (as fast as the disk gives it), and what has arrived shows while the rest comes.
A VCD of 1 GB or more on this machine is read in parts at once: once its
signals are read, the rest is cut at lines that start a time (`#`), every
64 MB or so, the parts read on as many threads as there are cores (less
one), and each put in place after the one before it, so the waves still
grow from the start of the run as it reads (the bottom row says
"Reading 40%, in 18 parts"). It is the same dump as read in one: values
either side of a cut, `$dumpoff` stretches across one, and notes on the
lines they were on. It takes more memory while it reads (about a part a
thread more).

Questa's `.wlf` opens too, made a VCD first by Questa's own `wlf2vcd`
where the file is (on this machine, or on the machine it is on, through
the agent): Questa must be on the `PATH` there, and the bottom row says
so if it is not. Vivado's `.wdb` is a format nothing outside Vivado
reads; opened, its tab says so and what to do instead (have xsim write a
VCD: `open_vcd waves.vcd; log_vcd /TOP/*`, as blit's own xsim runs do).
Opened for the first time, the list is each scope's signals (up to 64)
under the scope's name, a signal seen under another name (an alias, as
`tb.clk` and `tb.u_cnt.clk`) once; a dump of one scope has no headings.

| | |
|---|---|
| Pan a tenth / a screen | `h` `l` (or Left / Right) / `H` `L` (or Shift+Left / Shift+Right); the wheel sideways, or Shift+wheel |
| Zoom in / out about the cursor | `=` (or `+`) / `-`; Cmd+wheel and a pinch about the mouse |
| The whole run | `0` |
| The next / previous row | `j` `k` (or Down / Up); the wheel scrolls the rows |
| Move the row down / up | `J` / `K` |
| The next / previous change of the row | `n` / `N` (a bus's next value; a bit of one opened, where that bit changes) |
| The next / previous time the row has the value at the cursor | `*` / `#` (Shift+8 and Shift+3 too) |
| The next / previous time where an expression becomes true | `f` / `F`, then the expression; `;` / `,` look for it again |
| Add a signal | `/`: every signal of the dump by its path, found as Go to file finds; Enter adds it after the row chosen (one listed already is chosen) |
| A marker at the cursor / the cursor to a marker | `m` and a letter / `'` and the letter |
| Choose a stretch of time | `v` from the cursor, then move it (`n`, `N`, `'`, a click); Esc lets go |
| Zoom to it | `z` (with no stretch chosen: from the cursor to the last marker set) |
| The row's next radix | `r` |
| The row as a plot, or as its values | `a` (a real or a bus) |
| The next / previous setup or hold violation | `]` `v` / `[` `v` ([a timing simulation's](#timing-violations)) |
| Colour the row (or the rows chosen) | `c`, then the colour |
| Open a bus into its bits, shut it; shut or open a group | Enter |
| Choose rows / group them | `V`, then `j` `k`; `g` `G` makes a group of their signals (or of the row) |
| Remove the row / undo a change to the rows | `d` `d` / `u` |
| Copy the signal's path / its value at the cursor | `y` `y` / `y` `v` |
| The signal's declaration / its drivers and loads through the design | `g` `d` / `g` `D` (the path map, under Schematics) |
| The cursor | a click on the waves (which chooses its row too); drag to move it |
| Zoom to a stretch | drag along the ruler |

Each of these is a command whose name begins "Waves:", so Command search
(Cmd+Shift+P) finds them, with their keys; three are commands only:
**Waves: name the row's values…** (`IDLE START DATA STOP` from 0 on, or
`0=IDLE 4=DATA`, values in decimal, `0x` hex or `0b` binary), **Waves: the
row in fixed point…** (`Q8.8` signed, `UQ4.12` unsigned, the two numbers
adding up to the signal's width, at most 255 bits after the point) and **Waves: rename the group…**.

### Values

One bit is `0`, `1`, `x` or `z`. A bus starts in hex (an
integer signed, one bit binary), and `r` goes round hex, unsigned, signed,
binary, octal, ASCII, the names given to its values, fixed point (once its
Qm.n is given) and IEEE float (for 16, 32 and 64 bits), leaving out those
it has not got. A digit wholly x or z is `x` or `z`, one partly so `X` or
`Z`; in a radix with no digits of its own, a value with any x is `x`
(all z: `z`). A value with no name given is written in hex. Reals and
strings are written as the dump has them. "Show the floating-point value here
bit by bit" (`\c%`) opens [a tab on the row's value](files.md#values-decoded) at
the cursor: its parts, a NaN's payload, the numbers next to it and its rounding.

### Plots

`a` draws a real or a bus as a plot
four rows tall instead of its values: each change a step, and where a
pixel holds many changes, a band from the lowest of them to the highest
(found in a pyramid of blocks of 16 changes, 16 of those and so on,
built once for the signal and carried on as a followed dump grows, so
a column over millions of changes still shows how far they went).
Its scale is the lowest and highest value the dump has so far (a dump
still being written widens it as more comes), written under its name
(`↑ 3.3`, `↓ 0.11`), with a faint line at 0 where 0 is in it. A bus is
read as its radix reads it (signed, fixed point, a float; unsigned for
the others; one wider than 53 bits to the nearest double), and a value
with x or z in it is a gap. `j` and `k` step
over the plot's rows; `a` again shows its values. The view keeps it.

### Two runs compared

"Waves: keep this run to compare" keeps the run
on show; once the dump is read again (the design run again), each row
whose signal differs anywhere from the kept run's is marked `≠` before
its name, in warning ink. `]c` moves the cursor to where the next
stretch of difference starts, on any row on the list (the nearest of
them), and chooses that row; `[c` to where the last one before the
cursor starts. "Waves: compare with another wave tab…" compares the
run on show with another tab's instead (a run of another design, or one
read on another machine). Signals are matched by their paths; a row
whose signal the kept run has not got is not marked. Values are compared
as the row writes them, so a row in hex differs where its hex digits do,
x and z included. Where both runs have marker `a`, the kept run is
lined up with this one at it (two traces that start at different times,
lined up at the same event). "Waves: stop comparing" lets the kept run go.

That comparison is exact. For a delay and a tolerance, choose the
signal's row, then **Waves: compare with a model…** (`\ WM`) and **The
run kept**, first on its list. It is lined up with this run as
[a model](#a-model-beside-the-design) is with a design: the kept run is
drawn behind the signal's own plot, with its row (`compared.y_kept`) and
a plot of the error between the two (`compared.y_error`) under it.
blit offers a line to change:

```
run kept out=tb.y clk=tb.clk format=Q1.15 tol=1
```

`out=`, `clk=`, `out_valid=`, `format=`, `delay=` and `tol=` are a
model's. Each run is sampled at its own clock, so a run with more cycles
of reset, another clock period or another unit of time lines up all the
same; marker `a` is not used.

- **Delay**: the one that fits best, up to 4096 samples either way. A
  `delay=` below 0 says that this run is ahead of the kept one.
- **What is said**: `tb.y against the run kept: 95 samples, 5 samples
  behind it, no difference`, or the largest error and when, its rms, and
  how many samples are beyond `tol=`. Where the kept run ends sooner, it
  says up to when the two were compared.
- **x and z** are not numbers: the error has a gap there, and samples
  known in only one of the runs are counted.
- **Widths** may differ, and one may be a real: the numbers are compared.
  A bus of more than 53 bits is read to the nearest double, which is said.
- The signal has to be in both runs, and be a bus or a real. One bit has
  no numbers: `≠` and `]c` are for those.

The rows are worked out again when the dump is, and with each run you
keep. The line is kept with the view but the other run is not: opened
again, the rows wait until a run is kept. `≠`, `]c` and `[c` stay exact.

### A value again

`*` moves the cursor to the next time the row has
the value it has at the cursor, as Vim's `*` finds the word under the
cursor: to the start of the next run of it, after the run the cursor is
in, never a step inside one; `#` to the start of the last run of it
before the one the cursor is in. The view moves to keep the cursor in
sight, and pressed again each goes on to the next. Values are their bits,
whatever the radix shows: x matches x alone and z z alone, and a value
partly x (`1x0z`) only the same bits x; a bit of a bus opened is that bit
alone; a real is its 64 bits (a NaN matches the same NaN), a string its
text. With none, the cursor stays and blit says so ("No later time with
3f", the value as the row shows it). A group's heading and an event have
no value to look for; nor has a row before its first change. They look
through the row's changes from the cursor: two million in about a
millisecond.

### Looking for a value

`f` asks for an expression of the dump's
signals and moves the cursor to the next time it becomes true (from
false), `F` to the last time before the cursor that it did; `;` and `,`
look for the same again, later and earlier. It is written as Verilog
writes one: `state == BITS`, `data > 'h10 && valid`, `count[3:0] != 0`,
`(a | b) & !rst`, with numbers in decimal, `'h1f`, `8'b1010_0101` or
`0x1f`, and `== != < <= > >= && || ! & | ^ ~ + - * / % << >>`, `?:` and
bit selects. A name is a signal's path in the dump (`tb.u_rx.state`), or
its path from the scope of the row chosen (or a scope around that), or
else the end of a signal's path (`state`; one on the rows first). A name
that is no signal is one of the names given to a signal's values (`BITS`,
`S_IDLE`). Values are unsigned and of any width, each as wide as Verilog
makes it, so `~rst_n` of a one-bit `rst_n` is one bit; a select counts the
bits as the signal is declared (`addr[2]` of `[9:2]` is its lowest), and one
that is not there is an error. A value with x or
z in it makes what uses it unknown, which is not true (`a || 1`
is true all the same). Not found, the cursor stays and blit says so; it
looks through four million changes at most.

### Names from the design

Where the design's sources are known (the
project's file list, else the files beside the file in front, as for the
path map under Schematics), a signal of an enum type (`state_t state;`, a
package's `pkg::state_t` too) has its values written as the enum's names
from the start, its row in that radix: `IDLE`, `START`, with the values
SystemVerilog gives them (`RUN = 2'd2` and those after it). A state
machine written with localparams in place of an enum has its state signal
(a `case (state)` whose items are localparams) named by them, and a signal
given its value whole (`state <= next_state;`) too. Names given by hand
(below) win over these, and these are not kept with the view: they come
from the source each time the dump is opened.

### Colours

`c` gives the row (or the rows chosen with `V`) a colour,
picked from a list of the theme's own by their names there, each with a
swatch of it before its name: `error`, `warning`, `hint`, `accent` and
`keyword` (the colour of keywords in code), or `none`, which takes it
away. Its name and its waves are drawn
in it (x and z keep theirs), in the theme of the moment, light or dark.
A group's heading gives the group the colour, and its signals with none
of their own are drawn in it; a bit of a bus opened gives the bus its
colour. `u` undoes it, as other changes to the rows.

### The waves

A bit is a line high or low; z a dashed line through the
middle (in the theme's information colour); x a band filled in the
warning colour. A bus is a run of hexagons, each value written once in
its own, in the middle, when it has room; one wider than 512 points has
it again every 512 points from its start, where it stays as the view
pans. An event is a tick. Where two or more changes fall in
one pixel, the row is a hatched band across its height (a fast clock seen
from far off): the view is asked about once per pixel column, so drawing
costs the same however many changes are under it. The **cursor** is a line
in the accent colour, with its time at the top left; **markers** are
lines in the hints' colour, named on the ruler's second row with how far
each is from the cursor; a stretch being chosen is washed in the
selection colour, and its length shown under the cursor's time.

The waves are drawn in tiles of 1024 pixels across and 16 rows down, on
two to four threads of their own: a tile drawn at another zoom stands in,
stretched, until its sharp one comes, and panning moves tiles (the ones
either side are drawn ahead). Tiles not drawn lately are let go past 128
MB. The cursor and markers are drawn as lines over the tiles, so moving
them draws no tile again. Nothing is drawn while nothing changes.

**The view is kept** in `waves/` of [the folder blit keeps for the project](install.md#where-blit-keeps-things)
worked in (or, for a dump outside it, of the dump's own folder), as
`DUMP-HASH.json` (data, not Lua; the hash is of the dump's path, so that
two dumps of one name in two folders each have their own): the rows by their paths, groups, radixes,
fixed points, colours, the names given to values, markers, the cursor
and the stretch on show. It is written once the view has been changed by hand,
and it comes back when the dump is opened again; a row whose signal the
dump no longer has is left out, and the bottom row says how many were.

### Captures, protocol decoders and spectrum

#### ILA captures

A capture from Vivado's hardware manager, written by
`write_hw_ila_data` as VCD (`-vcd_file`) or as CSV (`-csv_file`), opens
here too: a `.csv` whose first line is the ILA's (`Sample in
Buffer,...`) is a capture, here or on another machine, and any other
opens as text. Its times are the
numbers of its samples in the ILA's buffer, from 0, written with no unit
on the ruler, at the cursor and on the bottom row. The cursor starts at
the trigger. Each trigger is a line in the errors' colour, named `T` on
the ruler's second row with how far it is from the cursor; in a capture
of several windows each window after the first starts at a dim line
(`w2`, `w3`, where there is room for the name), and the bottom row says
how many windows there are. The VCD form's own `_TRIGGER`, `_WINDOW` and
`_GAP` are not listed (`/` adds them). The CSV form's probes start in the
radix its second line gives each (the probe's `DISPLAY_RADIX` in
Vivado: hex, binary, octal, unsigned, signed or ASCII). The CSV written
with `-legacy_csv_file` has no such line, and its values cannot be read
for sure without it: it is not shown, and the tab says so. A line of a
CSV that is wrong stops the reading there, keeping the samples before
it, and the tab says which line and why. Two of Vivado's ways of
writing a probe keep only part of it, and the CSV is read for what they
keep (the VCD form has every value, and no radixes or names). **ASCII**
writes the probe's lowest byte as a character, and nothing for one
that is not printable: the probe is read as that byte (one wider as its
lowest eight bits, `pair[7:0]`), starts in ASCII, and where its byte
was not printable it is `x`. A probe given **names for its values**
(`add_hw_probe_enum`, shown while its `DISPLAY_AS_ENUM` is on) has
those values written as their names and the others in its radix, and
the file does not say which value a name stands for: its row shows
them as written (`IDLE`, `SHIFT`, `7`), as a string's are, with no
other radix (they are not names given to values, which go with a
value). A CSV capture shows once it is read to its end, as a probe is
known to have names only once one comes. Lattice Reveal's captures are VCD and
open as any VCD does (not checked with one: their times are in the unit
their VCD gives).

![a UART line decoded under its signal: each byte in hex with its character](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/decoder.png)

#### Protocol decoders

"Waves: decode a protocol…" reads signals as the
transactions they carry and adds a row of them at the end of the list,
in a scope `decoded` (`decoded.uart:tx`): a box for each byte, beat or
transfer, labelled, and a line along the middle while the bus is idle.
It asks which protocol (UART, SPI, I2C, AXI4-Stream, AXI4 or
AXI4-Lite, Wishbone), then offers a line to change, its signals guessed from the
dump's names (the row chosen's scope first; the row chosen itself for
UART's line, if it is one bit). The line is the protocol, then
`key=value` words, a signal by its path in the dump or by the end of
one, if only one signal's path ends so (`tb.bus[3]` is one bit of a
bus):

| Protocol | The line, and what each row shows |
|---|---|
| UART | `uart rx=tb.tx baud=115200` (and `bits=8 parity=none\|even\|odd stop=1 invert=1`; a capture that counts samples needs `rate=`, samples a second): each byte in hex, its character if printable, `parity!` and `frame!` where they are wrong |
| SPI | `spi sclk=tb.sck mosi=tb.mosi miso=tb.miso cs=tb.cs_n mode=0` (`bits=8 order=msb\|lsb cs_active=0`; `cs` may be left out): a row for MOSI and one for MISO, each word in hex, a word cut short by the chip select let go dropped |
| I2C | `i2c scl=tb.scl sda=tb.sda`: `S` and `Sr` (a repeated start), the address with `R` or `W`, each data byte, `ACK` or `NACK`, `P` |
| AXI4-Stream | `axis prefix=tb.dut.m_axis_` (its `tvalid`, `tready`, `tdata`, `tlast`; or each given, `clk=`, `tvalid=`, ...): each beat's data, `last` on the last |
| AXI4, AXI4-Lite | `axi prefix=tb.dut.s_axi_` (`awaddr` to `rresp`, each found by the prefix or given): a write row (`W 0x010 0xdeadbeef`, a burst's later beats `..`, a response other than OKAY) and a read row (`R 0x020 0x12345678`, with `SLVERR` or `DECERR`), each address paired with its data in order; read data by its ID where the bus has one |
| Wishbone | `wb prefix=tb.dut.wb_` (`adr`, `stb`, `cyc`, `we`, `sel`, `dat_w` and `dat_r`, `ack`, `err`, `rty`, `stall`, as OpenCores, LiteX and SpinalHDL name them, or each given): a write and a read row as AXI's, `ERR` and `RTY` said; classic cycles, registered feedback, and pipelined ones where the bus has a `stall`. `addr=word` or `addr=byte` says what its address counts, where neither its width nor its transfers do |

An AXI or Wishbone bus is said by its registers with `regs=` ([Registers
on the bus](#registers-on-the-bus)).

Signals are sampled as a flop clocked at the edge sees them (their
values just before it), so data changed at the same time as the clock
is read as it was. A decoder whose line cannot be read, or names a
signal the dump has not got, says why and adds no row. Two transactions
the same, one after the other, are two boxes, and one too narrow for
all it says has its first words ("W timer0.ctrl…"). The decoders are kept
with the view (their lines, in its `decoders`), and decode again when
the dump is opened again, read again (a rerun), or grows as it is
followed; `d` `d` on a decoder's row removes it, and the decoder with
its last row. They work on any dump: a simulation's, an ILA capture's,
and a logic analyser's (below).

#### Spectrum

"Waves: spectrum of the row" takes the FFT of the row
chosen (a real, or a bus read as its radix reads it) over the stretch chosen with `v`, else the stretch on show: sampled
evenly at a power of two of points (up to 65,536, as many as twice its
changes), less its mean, under a Hann window. It opens in a table tab of
its own, frequency (Hz; for a capture that counts samples, cycles a
sample) against level in dB, with a plot of the two drawn under it, and
blit says the peak ("Spectrum of tb.adc: peak 2500 Hz at -0.1 dB").
A sine of amplitude 1 is 0 dB. A board's numbers plotted from a serial
port or RTT ("Plots of its numbers" under [The serial
monitor](embedded.md#the-serial-monitor)), and the live watch plotted as a scope,
are dumps in a wave tab too, so their spectrum is taken the same way.

Where the row's changes are samples, evenly spaced (an ADC's readings
logged by a test bench, a DSP core's output, a capture from the board
over RTT with its own timestamps), blit also gives the figures an ADC is
tested by (IEEE 1241): SNR, THD, SINAD, SFDR and ENOB, said after the
peak ("SNR 74.0 dB, THD -91.2 dB, SINAD 73.9 dB, SFDR 97.1 dB, ENOB
12.00 bits (a tone of 997 Hz, 8192 samples at 48000 Hz)"). These come
from the samples themselves, not from the evenly sampled copy the plot
is drawn from: the last power of two of them (up to 65,536), less their
mean, under a 7-term Blackman-Harris window, so a tone that isn't a
whole number of cycles doesn't leak into the noise. The strongest bin
and 8 bins each side are the tone, the 2nd to 6th harmonics (folded
about half the sample rate) are the distortion, and the rest, but for
the bins next to 0, is noise. A dump has no change where a value came
again, so a gap that is a whole number of the shortest gap holds the
value that many samples. Where the gaps aren't (a serial plot's, timed
by the host as each line came), blit leaves the figures out, since
jitter in the times would read as noise.

#### Logic analysers' captures

sigrok's session files (`.sr`, as
PulseView and `sigrok-cli -o` save them) and Saleae Logic's CSV exports
(Logic 2's `Time [s],Channel 0,...` and Logic 1's `Time[s], Channel 0`)
open as waves, here or on another machine: each channel a row under
`capture`, times from the first sample in picoseconds (a sigrok
capture's sample at its samplerate, rounded to the picosecond; a Saleae
export's times in seconds), an analog channel (sigrok's, or a Saleae
column with values other than 0 and 1) a real, which `a` draws as a
plot. The decoders above read them as they read a simulation's.

### Scripts, models and timing violations

Three kinds of rows are made from a file of yours: what a script says of
a signal's values, a golden model's output against the design's, and the
violations a timing simulation's log lists. Each is a line of text kept
with the view, as a protocol decoder's is. Each is made again when the
dump is opened or read again, and when its file changes. Picking the
same one a second time, or **Waves: run the tab's scripts and models
again** (`\ W!`), asks it again. `d` `d` on its row removes it. While a
script runs, the bottom row says so; if it fails, its row says why.

#### Translators in Python and Lua

**Waves: translate with a script…** (`\ WI`) adds a row under the signal
with each of its values as a script says it: an instruction's name, a
packet's fields, a state. In Python it is a file with one function:

```python
# .blit/translators/packet.py
KINDS = {0: "idle", 1: "read", 2: "write"}

def translate(value, signal):
    kind = value >> (signal.width - 2)
    return "%s %d" % (KINDS.get(kind, "?"), value & 0xFF)
```

The list has the files of the project's `.blit/translators` and of
`translators` beside your init.lua, the translators of your Lua scripts,
**A new translator in Python…**, which writes a file to start from, and
**Another script…** for a file anywhere. The line can be changed before
it runs: `translate packet sig=tb.dut.hdr`, or
`translate tools/packets.py:header sig=tb.valid,tb.data`, where a
function is named after the `:` and is given a list of two values.

- `value` is an int, a float for a real, or a str for a string. `signal`
  has a `name` and a `width`; leave the parameter out if you don't need
  it.
- What it returns is shown: text, an enum's name, or `None` for nothing.
  If every value is a number, the row can be a plot (`a`).
- It is called once for each different value, not once for each change,
  in one run of the [project's Python](python.md).
- A value with an x or a z in it shows `x`. With `takes_x = True` in the
  file, the function is given those too, as text (`"10xz"`).
- An exception shows in that value's place (`!KeyError`), and the first
  one is said with its line.
- `print` goes nowhere, so it breaks nothing.

In Lua, a translator is a function given a name. It runs a few
milliseconds at a time, so a slow one holds nothing up:

```lua
blit.waves.translator("packet", function(value, signal)
  return ({ [0] = "idle", "read", "write" })[value >> (signal.width - 2)]
end)
```

[More on it](plugins.md#a-wave-tabs-translators).

#### A model beside the design

**Waves: compare with a model…** (`\ WM`) runs a golden model on the
inputs the design had, and draws what it gives behind the design's own
plot, as a broad band the signal should stay on. Under it are the
model's row and a plot of the error between the two. Put the cursor's
row on the output first; blit guesses the inputs, the clock and a valid
signal from the names, and offers a line to change:

```
model models/fir.py in=tb.x out=tb.y clk=tb.clk format=Q1.15
```

| | |
|---|---|
| `in=` | the model's inputs, one argument each (`tb.i,tb.q`); leave it out for a function of nothing |
| `out=` | the signal it is compared with |
| `clk=` | the clock: signals are sampled just before each rising edge, as a register takes them |
| `in_valid=`, `out_valid=` | samples count only where this is 1 |
| `format=` | how the bits are read: `Q1.15`, `UQ0.8`, `signed`, `unsigned`, `float`; `in_format=` where the inputs' differs |
| `delay=` | how many samples the design is behind the model; left out, the delay that fits best |
| `tol=` | how large an error may be, in units of the last bit; the first one beyond it is said |

The model is one of these, or [the run kept](#two-runs-compared):

- **Python**: a function `model` (or one named as the file is, or
  `FILE.py:function`). It is given a numpy array for each input, or a
  list where numpy is not installed, and returns as many samples as it
  likes.
- **MATLAB**: a `.m` file that is a function of column vectors. It runs in
  the MATLAB installed, or in Octave if there is none.
- **A file of numbers** (`.txt`, `.csv`, `.dat`) written by any other
  tool, or bits in hex (`.hex`, `.mem`).

What comes of it is said in one line: `tb.y against fir.py: 63 samples, 2
samples behind it; largest error 2.67e-05 (0.875 LSB) at 86 ns, rms
1.731e-05, signal to error 82.8 dB`.

#### Timing violations

A gate-level simulation with an SDF file reports each setup or hold
violation as a line of its log. When a run blit started ends, those lines
are read and marked on the dump it wrote. For a log from elsewhere, use
**Waves: mark timing violations from a log…** (`\ WX`).

Each violation is a red band over the data signal's row, from the one
edge to the other, and a word on a row of its own at the top. `]` `v` and
`[` `v` go from one to the next, choose the signal's row and say it:
`setup tb.dut.q_reg0.D: 3 ns before CK, needs 5 ns`. Where the dump has
the register but not the cell's pins, the band is on the register's bit
(`q_reg[3]` on bit 3 of `q`).

The logs read are those of Questa and ModelSim, VCS, Xcelium, Vivado's
simulator and CVC, and VITAL's reports from any VHDL simulator. Besides
setup and hold, recovery, removal, width, period, skew and no-change
checks are read.

#### What they need

- A project that is not [trusted](plugins.md#trusting-a-folder) runs none
  of its scripts as a dump opens: the row says so. Ask for one by hand
  and blit asks about the folder first. Logs and files of numbers are
  read all the same.
- On another machine the scripts and models run there, with its Python
  and MATLAB. A file that changes there is not noticed: ask for the rows
  again. The lists offer no files there: type the path.
- A script or a model may take ten minutes. A translator may be asked
  about a million different values.
- The reader is tested on CVC's own log and on messages people published
  from VCS, Questa and ModelSim. Xcelium's and Vivado's formats have not
  been checked against a real log.

### Waves from simulation runs

![a SystemVerilog design and its test bench simulated with Icarus Verilog from the Build tab, its dump opening as waves](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/hdlsim.webp)

#### Times in a terminal

While a wave tab is open, **Cmd+click** on a
time in a terminal tab (a simulation's output, say) sets that tab's
cursor there, and brings the tab to the front of its split if it is
behind another. A time is one as testbenches and simulators print it: a
number with its unit (`93.00 ns`, `0.124us`, `$finish at 132ns`), with
its unit in brackets as Icarus's `$finish` has it (`131500 (1ps)`), or a
bare number after an `@` (`@ 50000`, `$display("@ %0t", $time)`), in
brackets (`[62500]`), after `Time:` or `time=`, or first on its line
(`%t` padded); a bare number is in the dump's own unit (as `%t` prints
it, in the simulation's precision), one with a unit is converted. An ILA
capture counts samples, so there a bare number is a sample and a time
with a unit is not a target. A time outside the dump is said, and the
cursor stays. A `path:line` is a path first, and with no wave tab open
a time is not a target.

A dump on **another machine** is read there, by blit's agent, as blit
reads one here (a large VCD in parts at once, an FST with libfst, under
`blit.opt.timeline.max_mb`), and kept open there while its tab is open.
Its scopes and signals come first, and the tab opens with them; then only
the signals' changes cross, a third to a fifth of a VCD's size, and the
rows on show first: as you scroll, the rows that come on show are
fetched next (a row not here yet says `…` for its value, and its trace is
drawn once it comes). Once it is read there, the rest of its rows are
fetched in order, up to `blit.opt.wave.remote_fetch_mb` (512 MB) in all;
past that a row's changes cross only once it is on show, so a dump of
gigabytes opens in about the time its definitions take to read. One still
being written there is followed as it grows, as one here is: its rows
here are brought up to how far it is written, the rows on show first.
(From an agent before blit's level 12 the dump's lanes are fetched whole
with their progress on the bottom row, where a click stops it, up to
`blit.opt.wave.remote_fetch_mb`, and larger ones are not shown; from one
too old to read dumps, the dump itself is fetched, under the same limit.) A `.csv` there is asked for its first bytes alone
as its tab opens: an ILA capture's then opens as its waves, fetched as
any dump there is, and any other as text.

#### One cursor with other tabs

A wave tab's cursor is shared with the other tabs that show time (other
dumps, traces, the serial and RTT monitors): see [One time cursor across
tabs](embedded.md#one-time-cursor-across-tabs). A simulation's dump keeps
its own time until it is aligned or linked: **Align this tab's time with
the shared cursor** lines it up with another tab's moment (twice, and its
drift is fitted too), and **Link this tab's time cursor (on or off)** on
two simulations' dumps moves their cursors together, time for time.

#### Run again

A dump written again while its tab is open (the
simulation run again) is read again, and the view stays as it was: the
rows, groups, radixes and colours, the names given to values, the
markers, the cursor, and the stretch on show (or the whole run, if that was on show,
to the new run's end). The run on show stays until the new one's
signals are known; a row whose signal the new run has not got is left
out, and the bottom row says how many were. blit hears of it as it
hears of any file changed in the folder worked in (one on another
machine once a task or a debug session there ends, or blit comes back to
the front, its time stamp asked there).

#### A simulation still writing its dump

A VCD is shown as far as it has
been written, and what is added to it is read as it comes (the bottom
row says "Following it as it grows"); with the whole run on show, the
view follows its end. It is read only while its tab is on show and the
window is not hidden or covered, and only when the file has changed
(about three times a second at most, as the folder's changes are
gathered): behind another tab, it is read once it is in front again;
when nothing is written, nothing is read and nothing drawn. An FST
cannot be read until its writer has closed it (libfst finds it only
then): the tab says it is still being written, and shows it once it is
closed; a run of it again leaves the last run on show until then.

#### Simulation runs

As a task's run of Verilator, Icarus, SymbiYosys, xsim, Questa, VCS,
Xcelium, GHDL or nvc ends (or one of kind `simulation`, see [The folder's own
tasks](build-and-test.md#the-folders-own-tasks)), the dump it wrote opens in a wave tab
beside the run's terminal, the keyboard staying where it was, or, open
already, is read again. Which dump, best first: the one its output names
(Icarus's `VCD info: dumpfile X opened for output.`, SymbiYosys's
`counterexample trace: X` for a failed assertion, before its `cover
trace: X`); one its command names (a word ending `.vcd` or `.fst`, as
`+dumpfile=x.vcd` or `'-DDUMP="x.vcd"'`, or `$dumpfile("x.vcd")` in a
Verilog or SystemVerilog source it names); else the newest `.vcd` or
`.fst` under the folder it ran in (six folders deep, not hidden ones).
A name may be a path out of that folder (`../waves/tb.vcd`).
Each only if it was written during the run: a run that wrote none opens
nothing. On another machine the folder is looked through there.

#### Coverage of a simulation run

A run that wrote line coverage (a file
under its folder with "cov" in its name: Verilator's `coverage.dat`, read
through `verilator_coverage --write-info`, or an lcov `.info` made from
one) has it shown in the sources' gutters, as a test run's with coverage
is (see the Tests tab), and says how many files it covers and where it
was read from.

**Copy as WaveDrom** (Command search, in a wave tab) copies the rows on
show as WaveDrom's WaveJSON, over the view (or the stretch chosen with
`v`): a cell is a period of the first clock among them (from its first
two rises; with none, the view in 32 cells), and each value is as it is
in the middle of its cell. One-bit signals are their levels; a bus's
values are boxes with their text as the row shows it; x and z are said
as such; a value held is a dot.

**Copy the waves as a table** (command menu `W` `B`) copies the rows on
show, over the view or the stretch chosen with `v`, with tabs between the
values, ready to paste into a spreadsheet or a bug report. The first line
names the rows and how each is written, as in the CSV below. With a clock
among the rows (the first one-bit signal that rises twice), there is a line
for each of its rises: the time of the rise, and each other row's value
halfway to the next rise (an event is `1` if it came before that rise). The
clock itself has no column; blit names it as it says what it copied. With
no clock, there is a line for each change. More than 100,000 lines are
refused.

**Save the waves as CSV or a picture…** (command menu `W` `W`) writes the
rows on show, over the view or the stretch chosen with `v`, by the name you
give it:

- `.csv`: a column for each row, by its whole path and how it is written
  (`tb.count[7:0] (hex)`), and a line for the start and for each time one of
  them changes, with every value at that time as the tab writes it. The times
  are whole numbers in the unit the first column names (`time (ps)`; an ILA
  capture's are its samples); a value before the first is `x`, and an event
  is `1` at its times. More than two million lines are refused: choose a
  shorter stretch.
- `.svg` or `.png`: the names, a ruler, the traces with their values, plots
  and colours, the cursor and the markers, in the theme's colours.

**Open the last run's waves** (`gW` in Normal mode, and in a wave tab;
Command search) opens the dump the last simulation run wrote again, or,
with no run yet, the newest dump in the project; with none, it says so.

### Limits of the wave reader

- A VCD dump is read whole, in one pass; one of 1 GB or more is read in
  parts at once. A `#` line inside a `$comment` can be taken for a cut,
  and a time that goes back at a cut is taken as it is.
- An FST file is read whole through libfst. It can be read only once its
  simulation has closed it (until then it has no list of its signals).
  One cut short says so; one damaged says so and keeps what libfst could
  read.
- Every variable's changes are kept in memory: one or two bytes a change
  of a one-bit signal, five or six of a 32-bit bus. Past
  `blit.opt.timeline.max_mb` (2048 MB) reading stops, keeps what it read,
  and says how far into the run it got.
- An ILA capture's CSV keeps no radix: a probe in ASCII shows its lowest
  byte (`x` where Vivado wrote no character), and one with names for its
  values shows them as written.
- A dump written again is read again, and one still being written is
  followed, only while it is in the project folder, on a Mac, or when a
  task's run ends.
- A dump on another machine is read there. Its rows are fetched as they
  come on show, and the rest in order up to `blit.opt.wave.remote_fetch_mb`
  (512 MB). Finding a value with `*` and `#`, comparing runs and copying
  values see only the rows that have come.
- A bus wider than 64 bits has no float or names of values: it shows in
  hex. `*` and `#` take no count.

## SystemVerilog verification

The commands for verifying a design with a simulator are under `\hu` in
the command menu (simulation / uvm) and in the command search; the
run, the regression and the log are in the Hardware menu too. What they
show is a tab of text of its own, read-only and coloured, its keys said
on its second line; Enter on a line that names a place in the sources
opens it.

### Simulation configurations

A project says how it is simulated in
`.blit/sim.json`: one or more named configurations, each for a
simulator (`verilator`, `icarus`, `questa`, `xcelium`, `vcs`, `xsim`,
or for VHDL `ghdl` or `nvc`;
`modelsim`, `vsim`, `xrun` and `iverilog` are taken for theirs), and
which of them is used unless you choose another (`active`, else the
first). A name may hold no `/` (it names the folder its
build goes in). In a folder you have not [trusted](plugins.md#trusting-a-folder),
blit shows what a configuration runs and asks first. They run on this machine: in a project on another machine
the commands here say so. "Edit the simulation configurations" (`\huC`)
opens it, made first with one to fill in from the project's file list;
"New simulation configuration…" (`\huN`) asks for the simulator, a name
and the top module and adds one;
"Choose the simulation configuration…" (`\huc`) picks the one in use.

```json
{ "active": "questa",
  "submit": "bsub -I -q normal {cmd}",
  "configs": [
    { "name": "questa", "simulator": "questa", "filelists": ["rtl.f", "tb/tb.f"],
      "top": "tb_top", "defines": ["SIM"], "incdirs": ["tb/inc"],
      "plusargs": ["+UVM_VERBOSITY=UVM_LOW"], "options": ["-timescale=1ns/1ps"],
      "run_options": ["-voptargs=+acc"], "bin": "/opt/questa/bin", "waves": true },
    { "name": "lint", "simulator": "verilator", "filelists": ["rtl.f"], "top": "dut" } ] }
```

A configuration's `filelists` are read as simulators read them (see
[Verilog file lists](#sources-structure-checks-instances-and-testbenches): nested `-f` and `-F`,
`+incdir+`, `+define+`, `-y`, `-v`, `$VAR`), from the project's folder,
and put together with its own `files`, `defines` and `incdirs` after
theirs. While the project has a `.blit/sim.json`, the active
configuration's lists so put together are the project's file list: what
the language servers are given, and what the hierarchy, the schematic and
the path map read. Choosing another restarts the servers with its list.
`options` go to the compiler, `run_options` and `plusargs` to every run,
and `bin` is put ahead of the `PATH` (another install of the same
simulator). A configuration with a `command` of its own (`make sim
TEST={test} SEED={seed}`) runs that instead, with `{test}`, `{seed}`,
`{plusargs}`, `{top}`, `{dir}` and `{filelist}` put in. In `plusargs` and
`run_options`, `{test}`, `{seed}` and `{job}` (the folder a regression's
job may leave its reports in) are the run's: a VHDL testbench is given its
seed as a generic with `-gSEED={seed}`.

"Run the simulation…" (`\hur`) asks for a test and a seed (both may be
left out) and compiles and runs the active configuration in the output
terminal: its list is written flat to `.blit/sim/NAME/files.f` and given
to the simulator as its `-f`, the build goes in that folder, the test is
`+UVM_TESTNAME=` and the seed is said as that simulator takes it
(`+verilator+seed+`, `-sv_seed`, `-svseed`, `+ntb_random_seed=`). Its
output is kept as the run's log (`last.log` there): as it ends, its
failed assertions are read from it, and what failed is said. While a
regression runs with the same configuration, whose build its jobs run
from, it is refused.

"Profile the simulation (Verilator)" (`\hu o`) builds the active Verilator
configuration again in a folder of its own (`.blit/sim/NAME-profile`) with
`--prof-cfuncs` and `--prof-exec`, runs it, and shows where its time went
on a page: gprof's samples put by `verilator_profcfunc` to the design's
modules and to the Verilog blocks they came from (each block's line a
link into its file), the functions that took the most, and, from
`verilator_gantt`, how well the threads were used and the time in each
section of the evaluation loop (the first thousand evaluations, so that
the records cost little). It needs gprof and Verilator's own
`verilator_profcfunc` and `verilator_gantt`. A configuration with a
command of its own is not profiled. (Tested with Verilator 5.032.)

#### Firmware built before a run

For a processor in the design, a configuration builds its firmware and
makes the file that the design's `$readmemh` reads:

```json
{ "name": "soc", "simulator": "verilator", "filelists": ["rtl.f"], "top": "soc_tb",
  "prepare": "make -C fw",
  "images": [ { "elf": "fw/build/fw.elf", "to": "sim/fw.hex", "width": 32, "base": "0x80000000", "words": 16384 } ] }
```

- `prepare`: a shell command, run in the project's folder.
- `images`: the programs then made into memory files, a word a line. `elf`
  is the program and `to` the file to write, both from the project's folder.
  `width` is the bits of a word (32 if left out; whole bytes), in the
  program's own byte order. `base` is the address that the memory's first
  word has. `words` is how many words the memory has, and the rest of them
  are 0. Without `base` and `words`, the file starts where a memory that
  holds the program would, and is as long as the program needs. A program
  that does not fit is refused, with its addresses.

Both come before the design is compiled, for "Run the simulation…", a job
run again, a profile, a run with checkpoints and the debugger. A regression
runs them once for each configuration, one after another, before its jobs;
two configurations with the same ones share them. If either fails, nothing
is compiled or run, and its output says why. A file that comes out the same
is not written again. `$readmemh` looks from the project's folder, except
in Vivado's xsim, which runs in `.blit/sim/NAME`: give it a whole path.

`blit --memory-image fw/build/fw.elf sim/fw.hex --width 32 --base 0x80000000 --words 16384`
does the same in a terminal or a Makefile.

#### Which configuration is used

What you choose is kept in blit's own state for
the project, and the file stays as it is, byte for byte: `active` is the
default for everyone who has chosen nothing. "Use the file's default" in
the chooser goes back to it. A configuration you chose that is no longer in
the file gives way to the default, and is in use again once it is back.
When blit adds or changes a configuration, it writes that one alone: your
comments (`//` and `/* */`), a last comma, the order and keys blit does not
know stay. A file with a mistake in it is never written over. All of this
holds for `.blit/cosim.json` and `.blit/hostlogic.json` too.

### Debug RTL line by line

F5 in a Verilog, SystemVerilog or VHDL file, with nothing chosen to
debug in the Debug tab, debugs the active simulation configuration. "Debug
the simulation line by line…" (`\huL`) does it from any file, and asks
for a test and a seed first. The project has to be on this machine.

The debugger is the one for [programs](debug-and-profile.md), with the
same keys:

- **Breakpoints** go on lines of the RTL or the testbench. A condition is
  an expression of the design's own names (`r == 3 && en`, or `r = 3` in
  VHDL), and a log message can name them (`r is {r}`). A line where
  nothing is done gets no breakpoint, and the Debug tab says why.
- **Step over** goes to the process's next statement, or, once it has
  none left, to the next one the simulator runs. **Step into** goes into a
  function or a task, or to whatever statement comes next in any
  process. **Step out** goes to the caller.
- **"Step to the next clock edge"** (`\d>`, "Step a clock" in the Debug
  tab) runs to the same process's next clock edge, in the same instance.
  From a testbench it is the next edge of any clocked process under it.
- The **call stack** is the process or the function, then the instances
  around it. Each frame has its ports, signals, parameters, variables and
  instances under Variables. An instance opens to show its own. **Threads**
  are the design's processes.

The waves open beside the source at the first stop, and their cursor
goes to the time of each stop. A simulator writes a time's changes once
all of it is over, so the waves show the values just before the stop: at
a clock's edge, those that the flip-flops take in. Variables shows them
as they are now. A testbench with a `$dumpfile` of its own is left to
write that one, and blit follows it.

| Simulator | How it is stopped | Tried with |
| --- | --- | --- |
| Icarus Verilog | blit's calls, through VPI | Icarus 13.0 |
| Verilator (5 or newer) | blit's calls, through DPI | Verilator 5.048 |
| Questa, Xcelium, VCS | blit's calls, through DPI | not tried: blit's developers have none of them |
| GHDL | GHDL's own debugger (`--interp`, in its mcode and LLVM JIT builds) | GHDL 6.0.0 |
| Vivado's simulator | its Tcl console; Verilog and SystemVerilog only. It cannot stop inside a function, and blit says so | 2026.2 |
| NVC | it cannot stop at a line, and blit says so | |

blit's calls are put in copies of the sources, in
`.blit/sim/NAME/debug`; your files are not changed. A source that its
simulator will not compile with them is used as it is, and blit says that
there are no stops in it. A configuration with a `command` of its own
cannot be debugged this way. GHDL's debugger writes no waves that can be
read meanwhile, so blit runs the simulation a second time beside it, up to
each stop, for them.

### FuseSoC, Bender and SPICE

#### FuseSoC cores and Bender packages

"Show the HDL cores (FuseSoC,
Bender)" (`\hu F`) lists the project's CAPI2 `.core` files and
`Bender.yml` packages (with those Bender checked out in
`.bender/git/checkouts`): each one's dependencies, whether they are in
the project, its targets with their top levels and tools, and its
filesets. "Make a simulation configuration from a core…" (`\hu j`) takes
a core's target (a Bender package's target, or none): its files, its
dependencies' first (FuseSoC's by VLNV, the version left out; a
dependency's own files are its `default` target's), with FuseSoC's
`tool_verilator ? (tb)` filesets taken as the target's tool says, and
Bender's `target: any(simulation, test)` groups as the target chosen
says. They are written as a `-f` list (`.blit/cores/NAME.f`, include
folders and defines first), and a configuration of `.blit/sim.json` that
runs it with the target's tool (Verilator where it names none) is added
and made the active one. A dependency not in the project is left out and
named; "Fetch the HDL dependencies (bender, fusesoc)" runs `bender update
&& bender checkout`, or `fusesoc library update`. (The file lists match
what FuseSoC 2.4 sets up for the same core; Bender itself was not run.)

#### SPICE netlists

"Run the SPICE netlist (ngspice)" (`\hu g`) runs
the netlist in front (`.cir`, `.sp`, `.spice`, `.net`, `.ckt`) with
`ngspice -b`, its terminal showing ngspice's own output, and its results
written as a text raw file (`SPICE_ASCIIRAWFILE=1`). A transient analysis
opens in a wave tab: its voltages and currents as real signals (shown as
plots), in scopes named `voltages` and `currents`. A page lists each
analysis: the operating point's node voltages and branch currents, an AC
sweep's gain at its first frequency, each voltage's peak and where it is
3 dB below that (on both sides, for a band-pass), and its phase at the
end, and a transient or DC sweep's least,
greatest and last value of each signal. Of a run that was stopped, the
points it had written are shown, and the page says how many of how many;
of a raw file over 256 MB, those in its first 256 MB. Analyses inside a `.control`
block are not written to the raw file in batch mode: put them on dot
lines (`.tran`, `.ac`, `.dc`, `.op`). (Tested with ngspice 45.2.)

Questa and xsim write no waves unless told, so blit's run line tells
them: Questa's runs `vcd file .blit/sim/NAME/waves.vcd; vcd add -r /*`
before `run -all` (with `-voptargs=+acc`, so the optimizer keeps the
signals, unless `run_options` say a `+acc` or `-voptargs` of their own),
and xsim's is elaborated with `-debug typical` (unless `options` say a
`-debug`) and run with a Tcl script of blit's that does `open_vcd
waves.vcd; log_vcd /TOP/*`: all that is under the testbench, and not the
packages beside it, as UVM's hundreds of variables. (xsim writes one VCD
at a time: a testbench's own `$dumpfile` says it could not be opened, which
is no failure of the run.) The VCD opens in a wave tab as the run ends, as
a Verilator or Icarus task's does. A large design's every signal makes a
large VCD: `"waves": false` in the configuration leaves them out (and its
own `$dumpvars` are still found). Verilator, Icarus, Xcelium and VCS dump
what the testbench's `$dumpfile` and `$dumpvars` say. A regression's jobs
write none (they run at once in the configuration's one folder); a job
run again by itself from the regression's tab does.

GHDL and nvc are given the list's VHDL files (`.vhd`, `.vhdl`) in VHDL-2008:
GHDL imports them (`ghdl -i --std=08`) and makes the top (`ghdl -m`), then
runs it with `--fst=waves.fst`; nvc analyses and elaborates them
(`nvc --std=2008 -a ... -e TOP`) and runs it with `--format=fst --wave`.
Their FST opens in a wave tab as the run ends. GHDL's run is given the `-P`, `-f...` and `--ieee` options of the
compile again, as it elaborates the design itself. (GHDL's run is tested with
GHDL 5 and 6; nvc's command line is written from its manual and has not been
run.)

### Regressions, logs, coverage and UVM

#### Regressions

A regression file, JSON or YAML (the plain part of YAML:
maps and lists, by indentation or in brackets, `#` comments), says which
tests run with which seeds in which configurations:

```yaml
name: nightly
workers: 4
configs: [questa, vcs]        # none: the active configuration
seeds: [1, 2]                 # or "count: 5": that many seeds made up
timeout: 600                  # seconds a job may take
submit: "bsub -I -q normal {cmd}"
tests:
  - uart_smoke
  - name: uart_stress
    seeds: [7, 11, 13]
    plusargs: [+BURST=16]
```

"Run a regression…" (`\huR`) runs the file in front, or one picked from
the project's (a `.yaml`, `.yml` or `.json` with "regress", "nightly" or
"tests" in its name). Each test × seed × configuration is a job; each
configuration is compiled once first, then the jobs run on that many
workers at once (without `workers`, half the cores, at most 8). With `submit`
(the file's, else `.blit/sim.json`'s) each job's command is handed to
the farm: `{cmd}` the job's command, `{name}` its name, `{log}` its log;
without `{cmd}` the command goes after it. The submit command must wait
for its job (`bsub -I`, `srun`, `qsub -sync y`), since the job's log is
read as it returns. "Stop the regression" (`\huS`, or `s` in its tab)
stops what runs and leaves the rest.

The regression's tab is its dashboard: how many passed, failed and are
left, each job's state, time and first error as it ends, and the failures
grouped by cause, the largest group first. A job failed if its status was
not 0, UVM reported errors or fatals (its summary's counts, else the
lines), or a simulator's error line, `$fatal`, "TEST FAILED" or
"Assertion failed" is in its log (one that the line itself calls a warning,
as `$warning` prints it, is none), or, for a VHDL testbench, GHDL's
`(assertion error)` or an alert of OSVVM's or UVVM's of the severity error
or worse (unless the library's report at the end says that the test
passed: alerts it expected). The log's tab shows the same lines as errors.
Its cause is that first error with
UVM's place, time and component left off and hex, numbers, paths and
times masked, so the same failure in many seeds is one group. Enter on a
job opens its log at its first error; `r` runs that job again exactly
(its test, seed, plusargs and configuration) in the output terminal; `R`
runs every failed job again as a regression of its own; `f` shows the
failures only; `a` shows its [assertions across seeds](#assertions-across-seeds);
`c` compares the run with a kept one.

Each run is kept in the project's `.blit/regress/`, its jobs' logs in a
folder named for when it started and what came of it in a `.json` beside
it. Each job also has a folder of its own beside its log, for the reports
it writes. "Show a kept regression run…" (`\huk`) opens one again, in a tab
beside the one of the regression going on or run last; compared
(`c`), two runs are matched job by job: what broke, what was fixed, what
fails in both, and the jobs only one of them has. In init.lua a
regression's end is the `User` event `RegressionDone`, with `name`,
`file` (the kept run), `passed`, `failed`, `stopped` and `seconds`:

```lua
blit.on("User", { pattern = "RegressionDone" }, function(e)
  if e.data.failed > 0 then blit.notify(e.data.name .. ": " .. e.data.failed .. " failed") end
end)
```

#### Logs

"Open a simulation log…" (`\hul`) shows a log (the file in
front, or one picked) with each line's severity in its colour: UVM's
`UVM_INFO`, `UVM_WARNING`, `UVM_ERROR` and `UVM_FATAL`, and the
simulators' own errors and warnings, UVM's id in the accent. `v` steps
through what is shown (all lines; UVM's reports and worse; warnings and
worse; errors), `c` shows one UVM component's lines, `i` one id's, `F`
all again. Enter opens the place a line names (UVM's `file(line)`,
Questa's `tb.sv(12)`, Verilator's `tb.sv:12`, Xcelium's `(./tb.sv,12)`,
VCS's `"tb.sv", 12`), found beside the log, in the project, or by name
in its file list; `t` moves the wave tab's cursor to the line's time. Of
a log of over a million lines, or 256 MiB, the start is read, which the
tab says at its top.
`d` compares the log with another (see [Comparing files](files.md#comparing-files)) with
their times, seeds, dates and run times masked, so that only what the
runs did differently is left.

#### Assertions

"Show the assertions" (`\hua`, or `a` in a log) lists the
assertions the last run's output (or the log or terminal in front) says
failed or passed: each with how many times it failed and passed, when it
first failed, and its place. Enter opens its source, `t` puts the waves'
cursor at its first failure. Each failure is also drawn over the wave
tabs open, a line in the errors' colour at its time named `!name` on
the ruler's second row. Under the ruler they get a row of their own,
**Assertions (N failed)**, which stays in place as the signals scroll:
a mark at each failure with its name where there is room, and in the
values column the last one to fail at or before the cursor. A click on
the row moves the cursor to the failure nearest the click and says its
name and time; `]a` and `[a` (or "Waves: next failed assertion" and
"Waves: previous failed assertion") go to the next and the previous.

#### Assertions across seeds

"Show the assertions across seeds" (`\huG`, or `a` in a regression's tab)
puts a regression's assertions against its jobs in one grid: a line for
each assertion, a column for each job, by test and then by seed. A cell
says what became of the assertion in that run:

| Cell | Meaning |
| --- | --- |
| `✗3` | failed, and how often |
| `✓120` | held, and how often it was triggered |
| `○` | never triggered: it passed because nothing it checks for happened |
| `!2` | failed with the severity of a warning, and how often |
| `·` | did not fail, and how often it was triggered is not said |

Those that failed in some run come first, then those **never triggered in
any run**, which no seed has tested yet, then those that only warned, then
the rest. A cover property is in the grid too: held is hit, never
triggered is never hit. The grid fills in while the regression runs.

What the cell at the cursor is stands over the grid: the assertion, the
test, the seed, how often it failed, when it first did and with what
message. Enter opens the run's log at that failure; on an assertion's name it goes to its
source. `r` runs the cell's test again with its seed, in the
configuration it ran in, in the output terminal, and its column is then
what came of that. `t` puts the waves' cursor at the failure. `f` shows
only the assertions that failed or were never triggered; `c` switches
between the counts and the marks alone (which is how a grid too wide for
its counts starts, the seeds then written downwards).

How often an assertion was triggered is asked of the simulator, in a
regression's jobs and in a run again from the grid:

| Simulator | How |
| --- | --- |
| Verilator | says only which assertions failed, so blit gives it the design with a cover beside each assertion that is hit when the assertion has something to check (the left side of its `\|->` or `\|=>`; without one, each clock out of reset; for an immediate assertion, the statement reached). It is built with `--coverage-user` from `counted.sv` in the build folder, which is what `verilator -E` wrote with the covers put in; no line moves, and your sources are not touched. If that does not compile, the design is built as it is, without the counts. A run goes on after a failure, for 1,000 of them (`+verilator+error+limit+1000`), unless the configuration sets its own limit |
| Questa | `-assertcover`, and `coverage report -assert -directive -details` as the run ends |
| VCS | compiled with `-assert enable_diag`, run with `-assert summary+filter` |
| Xcelium | `assertion -summary` as the run ends |
| GHDL | `--psl-report`, which counts the cycles an assertion was looked at, not those that triggered it: its assertions are `·`, or `○` when never looked at; its covers are counted |
| Icarus, nvc, xsim | only the failures their logs name |

`"triggers": false` in a configuration leaves all of that out. A
configuration with a command of its own is run as it is; what it writes
into the folder given as `{job}` (in the command, the plusargs or
`run_options`) is read beside its log.

**OSVVM** and **UVVM** are in the same grid. OSVVM's alert log IDs are its
lines (`TB.Rx`), with the affirmations that passed as the count: from the
report the test prints at its end, or from the YAML of `WriteAlertYaml`
if it is in the job's folder. UVVM's lines are its checks, by scope and
message; those that held are known only if its log shows `ID_POS_ACK`. For
example, a testbench with the generics `SEED` and `OUT_DIR`:

```json
{ "name": "osvvm", "simulator": "ghdl", "files": ["tb/tb_uart.vhd"], "top": "tb_uart",
  "options": ["-frelaxed", "-P/opt/osvvm/lib"],
  "run_options": ["-gSEED={seed}", "-gOUT_DIR={job}/"] }
```

"Open a folder of assertion results…" (`\huO`) shows the same grid for
runs that blit did not start: a CI job's artifacts, a colleague's
regression. Each run is a folder of its own (`uart/seed_7/run.log` with its
reports beside it) or a log of its own (`uart_7.log`). The test and the
seed are read from the names and from what the log says it was given
(`+UVM_TESTNAME`, `-sv_seed`, `-svseed`, `+ntb_random_seed`,
`+verilator+seed+`); `r` on a cell runs them in the active configuration.
It reads Verilator's `coverage.dat`, Questa's text reports, the summaries
VCS and Xcelium print in their logs, GHDL's PSL report, OSVVM's log and
YAML, and UVVM's log, whichever are there.

(Tested with Verilator 5.048, GHDL 6.0, OSVVM 2026.01 and UVVM 2026.12.17. What
Questa, VCS and Xcelium write is read from logs and reports others have
published, a five-seed Xcelium regression among them; the options blit
adds to their command lines are from their documentation and have not
been run.)

#### Functional coverage

"Load functional coverage…" (`\huv`) lists the coverage in the project:
simulators' databases, and reports (a file with "cov" in its name). A
folder that holds several of a kind comes first, to be merged. A
database is read by its own tool, which blit runs; where the tool is not
installed, the tab says which one it takes and shows the rest:

| Database | Read by | Bins | Lines | Who reached a bin |
|---|---|---|---|---|
| Questa's `.ucdb` | `vcover` | yes | yes | in a merge made with `vcover merge -testassociated` |
| VCS's `.vdb` folder | `urg` | yes | yes | in a merge |
| Xcelium's run folder (its `.ucd`) | `imc` | yes | yes | load the runs instead of their merge |
| nvc's `.ncdb` | `nvc` | cover directives | yes | load the runs instead of their merge |
| Verilator's `coverage.dat` | blit | yes, and cover properties | yes | load the runs instead of their merge |
| UCIS XML (the standard's interchange format) | blit | yes | yes | where the file says |

The tool is taken from the active configuration's `bin`, then the `PATH`,
then the vendor's own variable (`QUESTA_HOME`, `VCS_HOME`, ...). The
text reports of the same tools are read without them: `vcover report
-details`, `urg`'s `grpinfo.txt` and IMC's `report -detail`, as are other
XML reports with covergroup, coverpoint, cross and bin elements. The
Verilator and nvc readers are tested on what the tools wrote; the others
on the layout of published reports, without the tools themselves.

The tab lists each covergroup's coverpoints and crosses with their share
of bins hit and their bins; ignored and illegal bins are not counted. In
the sources, each coverpoint and cross has its coverage after its line
("50% 1/2 · sub 0", the bins never hit after the dot). `x` on a cross
shows it as a matrix, each cell its hits coloured by how often it was
hit (0 in the errors' colour, a dot for a bin that is not there). The
lines that ran and did not are marked in the gutter, as the
tests' [coverage](build-and-test.md#coverage) is.

With several runs, the hits are added up and each bin says which runs
reached it, those that hit it most first. The runs are listed at the top
with the bins each reached and those it alone did. `t` on a bin lists
all the runs that reached it; choosing one there (or Enter on a run's
line) shows that run alone, and `t` or Enter again all of them. A
database whose name has "merge" in it is left out of a folder's merge:
its runs would count twice.

`v` in a [regression](#regressions)'s tab merges the coverage its jobs
saved in their folders, named by test and seed. Verilator's jobs save
theirs when the configuration counts triggers or has a `--coverage` in its
`options` (a `+verilator+coverage+file+` in `run_options` says another
place). For the others, compile
with coverage in `options` and put this in `run_options`, where `{job}`
is the job's folder:

| Simulator | `run_options` |
|---|---|
| Questa | `"-coverage"` (blit then saves each job's `cov.ucdb`) |
| VCS | `"-cm", "line+group", "-cm_dir", "{job}/cov.vdb"` |
| Xcelium | `"-covworkdir", "{job}/cov"` |

#### UVM

Read from the sources' text (the file list's), with no
elaboration: "Show the UVM class hierarchy" (`\huh`) shows the classes
under what they extend, UVM's own at the left, dimmed; "Show the UVM
factory overrides" (`\huf`) the `set_type_override`s and
`set_inst_override`s in the order the sources make them, then what is
made through the factory (`type_id::create`), with what it is made as
once overridden; "Trace uvm_config_db's sets and gets" (`\hud`) each
`get` with the `set`s of its field whose path could reach it (the set's
path a glob against where the getter is made); "Show the UVM TLM
connections" (`\hut`) each `connect()` of a `connect_phase` as a diagram
in a [diagram tab](files.md#diagram-tabs) (a component chosen: `Enter`
goes to where it is first connected) and as its table (`t`).

#### Constraints

"Show the constraints of the class at the cursor"
(`\hun`) lists its `rand` and `randc` variables and its constraint
blocks, each with the variables it bounds, and simple bounds that
cannot all hold ("addr: c_lo says <= 15, c_hi says >= 32"). `p` asks
the simulator for samples: a small test that randomizes the class 20
times is built and run with the active configuration (Verilator where it
is Icarus, which has no solver), and the values it printed are shown, a
row each, with how many `randomize()` calls failed. `x` in a log says
why a `randomize()` failed, from the constraints the simulator names as
conflicting.

#### Register maps

"Open a register map…" (`\hum`) reads a SystemRDL
file (`addrmap`, `regfile`, `reg` and `field`, defined or anonymous,
`@` offsets, `+=` strides, arrays, `[msb:lsb]` or `[width]`, resets,
`sw`/`hw` access, `onwrite` and `onread`, `regwidth`, `name` and `desc`)
or an IP-XACT component (1685-2009's `spirit:` and 2014/2022's
`ipxact:`: memory maps, address blocks, register files, registers and
fields) into a table: each register's address, name, access and reset,
its fields under it. Enter opens its place in the file, `s` writes a SV
package of UVM register classes (`NAME_ral_pkg.sv`, a `uvm_reg` for
each register and a `uvm_reg_block` for the map) and `h` a C header of
offsets, shifts, masks and resets (`NAME_regs.h`), beside the map
(`NAME` the map's, whatever no file's name should have in it a `_`).
Written again, either follows the map; one you have edited is asked about
first, and comes back with one **Undo the last change to files**
([a name that is taken](editing.md#a-name-that-is-taken)).

#### Registers on the bus

blit puts the project's register maps into one address space, whatever
wrote them: SystemRDL (`.rdl`), IP-XACT (`.xml`, `.ipxact`), CMSIS-SVD
(`.svd`) and LiteX's `csr.json` and `csr.csv`. Each is where its own
addresses say, one SoC described by two files taken from the one that
says more. Where that is not so (a block's map starts at 0, or is used
twice), "Edit the register maps and the bus bridge" (`\huM`) opens
`.blit/registers.json`, made with the maps blit found:

```json
{
  "maps": [
    { "file": "timer.rdl", "name": "timer0", "base": "0x40000000" },
    { "file": "timer.rdl", "name": "timer1", "base": "0x40001000" }
  ],
  "bridge": { "kind": "litex", "server": "litex_server --jtag" }
}
```

`base` is added to the map's own addresses, `name` is what its registers
go by. With no `maps`, all of them are used.

**In the waves**, `regs=all` in an AXI or Wishbone decoder's line
([above](#protocol-decoders); offered where the project has maps) says
each transfer by the register and the fields it touches:
`W timer0.ctrl = 0x00000013  mode=1  irq_en=1  en=1`. A write names the
fields it changed since the bus last carried that register (all that are
not 0 the first time), a read those that are not 0; a byte its strobes
left alone is `--`; an address no register has is said as before.
`regs=timer0` is for a bus that is that peripheral's own port, whose
addresses are only offsets; `regs=0x40000000` for one whose address 0 is
there in the system's. `g` `d` on a transfer goes to its register
in the hardware, `g` `D` to the firmware that uses it.

**From the firmware to the hardware**, "Go to the hardware register"
(`\huH`) with the cursor on a register in C, C++ or Rust goes to the
signal of the design that holds it. It reads a register as
[registers in the source](embedded.md#registers-in-the-source) does, and also a macro for its
address or its offset, one of a field (`TIMER_CTRL_EN`), its `#define`
itself, and an address given to an accessor (`Xil_Out32`, `writel`,
`csr_write_simple`). The signal is found by its name: `ctrl_q`,
`status_expired_q` (a field's own flip-flop), `timer0_ctrl` or LiteX's
`main_timer0_en_storage`, in a module or an instance named for the
peripheral before any other. Where several fit, they are listed with the
line in the register map; where none does, it is that line.

**And back**, "Go to the firmware that uses the register" (`\huu`), from
a signal in the RTL or the waves, a register in its map, a transfer or a
register anywhere above: the firmware's one line that uses it, or all of
them in the quickfix list, the `#define`s last.

**Whether they still agree**: a register's address, reset value, width and
access are written down three times, in the map, in the RTL and in the
firmware. blit holds the RTL and the firmware against the map, and lists
what differs in Problems under "Registers", with a note at the map's line:

- *The RTL*, Verilog, SystemVerilog or VHDL, by its logic and not by its
  text: which address a write must have to change the register, which bits
  of it, and how (written over, cleared by a 1, set by a 1); what a read
  there gives, and whether it changes it; what a reset leaves, or the value
  it is declared with where nothing resets it. The register is the signal
  named for it, as for "Go to the hardware register", or else what a read
  or a write of its address reaches. The sources are those of the project's
  [file list](#verilog-file-lists), or every one in the project.
- *The firmware*, C, C++ or Rust: constants (`#define`, `enum`, `const`) of
  a base, an address, an offset, a mask, a shift, a width or a reset value;
  structs laid over the registers, member by member, `const volatile` and
  Rust's `RO` and `WO` included; and what the code does: a write to a
  register that is read-only, a read of one that is write-only, `|=` on one
  whose bits a 1 clears, an access of another width.

"Check the registers against the RTL and the firmware" (`\huA`) also writes
a report: what differs, what agrees and where each side has it, and what
was not checked and why. A register is not checked when nothing is named
for it, or when its logic cannot be followed: it is in a module whose source
is not there, or behind a FIFO or a memory. blit then claims nothing about
it. Generated files (PeakRDL's, LiteX's, blit's own C header) are read like
any others.

The check runs by itself when an HDL source or a map is opened, and again as
one of those or a C or Rust file is saved. A chip vendor's SVD does not
start it, unless `.blit/registers.json` names it, and neither does a project
on another machine, until the command has been used. `blit.opt.hdl.checks =
false` turns the automatic check off.

**Read and written with no CPU running**, "Read and write registers over
the bus" (`\hub`) lists the registers in a tab, over a bridge from JTAG
to the design's bus:

| Bridge | What it needs |
|---|---|
| `vivado` | Xilinx's JTAG to AXI Master in the design, through Vivado's session, which it shares with [the ILA tab](fpga.md#the-ila-tab) (`core`: its name, where there are several) |
| `litex` | a LiteX SoC with a bridge (`JTAGbone`, UART, PCIe, Ethernet), through `litex_server`: `server` is the command `s` starts it with, `host` and `port` where it listens (localhost, 1234) |
| `command` | any other: `read` and `write`, commands with `{addr}` and `{value}` in them; the last number `read` prints is the value |

| Key | What it does |
|---|---|
| Enter | opens or closes a peripheral; reads a register; on a field, asks for a value and writes it |
| `w` | asks for a value (`0x13`, `0b1`, `19`, or one of a field's names) and writes the register or the field |
| `r`, `R` | reads the peripheral's registers; reads those of every peripheral open |
| `b`, `s` | chooses the bridge (kept in `.blit/registers.json`); starts its server |
| `o`, `u` | goes to the register in the hardware; to the firmware that uses it |

A field is written by reading its register, changing it alone and
writing it back, with the bits a write would clear left as they are; the
register is read again after. A value that changed since it was last read
is in the accent colour. Registers that a read changes are left out of
`r` and `R`, and Enter asks before it reads one. The bus is asked 32 bits
at a time: a register of 64 is two words, the low one first, and one
that shares its word is written with the others as they are, or refused
if that would change them. The address a bus refuses says what it
answered (`DECERR`). A script needs hardware armed to write.

A project on another machine has its commands run there, and Vivado; a
server's `host` is as this machine sees it (`localhost` with its port
[forwarded](remote.md#ports-on-that-machine)).

### Firmware against the simulated design

Firmware can drive a module before there is a bitstream: it is built for
this machine, unchanged, and each volatile read and write at one of the
design's registers is a transfer on the module's bus in a simulator. The
design's interrupts call the firmware's handlers.

"Set up a co-simulation for a module…" (`\h&n`) takes a Verilog or
SystemVerilog module with an AXI (AXI4 or AXI4-Lite), Wishbone (classic
or pipelined) or APB slave port, found by its ports' names, and a C or
C++ source with a `main`. It writes two files, both yours to change:

- `cosim/MODULE_cosim.sv`, a bench: the clock, the reset, the module,
  and blit's bus master in the firmware's place. Inputs it knows nothing
  of are held at 0. Other modules can go beside yours there.
- an entry in `.blit/cosim.json`:

```json
{
  "active": "timer",
  "configs": [
    { "name": "timer",
      "design": { "simulator": "verilator", "top": "timer_cosim",
                  "files": ["rtl/timer.sv", "cosim/timer_cosim.sv"], "stop": "dut.count == 3" },
      "firmware": { "sources": ["fw/main.c", "fw/timer.c"], "incdirs": ["fw"], "defines": ["__WFI=cosim_wait"] },
      "registers": [{ "base": "0x40000000", "size": "0x1000" }],
      "interrupts": [{ "line": 0, "handler": "timer_isr" }] }
  ]
}
```

| Command | Keys | What it does |
|---|---|---|
| Co-simulate the firmware and the design | `\h&r` | builds both sides, runs them, and opens the waves |
| Debug the firmware against the simulated design | `\h&d` | the same with the firmware in the debugger |
| Set up a co-simulation for a module… | `\h&n` | above |
| Choose the co-simulation… | `\h&c` | which one the others mean, where there are several ([your choice](#which-configuration-is-used), the file left as it is) |
| Edit the co-simulations | `\h&e` | opens `.blit/cosim.json` |
| Stop the firmware when the design does… | `\h&s` | a condition on the design's signals, in SystemVerilog, that stops the firmware in its debugger |

**Both stopped at the same moment.** The design's clock runs only for
what the firmware does: one clock a volatile access and one a branch of
its code, and as many as a transfer takes. So where the debugger stops the firmware (a
breakpoint, a step, a handler's first line), the design is stopped too.
The waves open beside the source, read up to there, with their cursor
at that time, and the bus said by its registers where the project has a
[register map](#registers-on-the-bus) (AXI and Wishbone). A write stepped
over is in the waves already. With a stop condition
(`dut.count == 3`, names as the bench sees them), the firmware stops at
the first access after the design met it, and says when that was.

**The simulator** is Verilator (through DPI) or Icarus (through VPI);
Questa, Xcelium, VCS and xsim are run as their manuals say, but have not
been tried. It is `blit.opt.hdl.simulator`'s, or the first installed,
and `"simulator"` changes it. `"design"` also takes a
[simulation configuration's](#simulation-configurations) `filelists`,
`defines`, `incdirs`, `options`, `plusargs` and `bin`. GHDL and nvc read
VHDL alone, and the bench is SystemVerilog.

**The firmware** is built by `compiler` (`cc`; `cxx` for C++), GCC or
Clang, with `cflags`, `defines`, `incdirs` and `ldflags`. For a project
with a build of its own, `"build"` is its command, with `{cflags}` and
`{libs}` where the compile and the link are to have what blit adds, and
`"program"` is what it makes:

```json
"firmware": { "build": "make sim CFLAGS_EXTRA=\"{cflags}\" LIBS_EXTRA=\"{libs}\"", "program": "out/fw_sim" }
```

With no `"registers"`, they are where the project's register maps say.
An interrupt's `line` is its place in the bench's `irq`; its handler is
called between two accesses for as long as the line is high, or once each
time it rises with `"edge": true`. Handlers do not interrupt each other.

What the firmware asks a processor for, and this machine has not, is
given by functions of `blit_cosim.h`, which is beside the run's files:
`cosim_wait()` runs the design until an interrupt (`__WFI=cosim_wait`
above), `cosim_run(n)` runs it n clocks, `cosim_irq_enable(0)` holds
interrupts back and returns what it was, `cosim_time()` is the design's
time in picoseconds, and `cosim_read32(address)`, `cosim_write32(address,
value)` and the others of 8, 16 and 64 bits make a transfer by hand.

A bus error, a read with unknown bits, a bus that never answers (100,000
clocks) and an interrupt no handler clears are each said in the
terminal, with the address and the time.

What it cannot do:

- A design that reads or writes the firmware's memory (DMA) finds
  nothing there: the bench has only the slave port. A pointer given to a
  register is this machine's, cut to the register's width.
- Accesses that are not volatile may be made in another order than on the
  chip, or not at all, as the compiler likes. `memcpy` to registers is
  carried out with Clang; GCC calls the C library's, which blit does not
  see: use `cosim_write32`, or a loop.
- Registers are used by one thread, the one that starts `main`.
- Time is counted by the firmware's branches, not its instructions: how
  long the design waits between two accesses is not how long it will on
  the chip.
- The project is on this machine, in a folder whose path has no space.

What blit makes for a run is in `.blit/cosim/NAME`, which git is told to
leave out: `build.sh` and `run.sh` there build and run it with no blit
(a CI job's).

### Custom instructions

A processor in a design may have instructions of its own. "Show the
custom instructions" (`\huI`) reads one description of them,
`.blit/instructions.json`, and from it come their names in every
disassembly blit shows, a header that lets C and assembly use them, where
the built program has them, and how many cycles each took in a
simulation. The first time, a file with one is written, for the
processor of the program the folder builds, and opened to edit.

```json
{ "header": "fw/custom_insn.h",
  "instructions": [
    { "set": "riscv", "syntax": "fir.step {rd}, {rs1}, {rs2}",
      "encoding": "0000001 rs2 rs1 000 rd 0001011",
      "says": "a sample into the filter, its output back" },
    { "set": "riscv", "syntax": "fir.gain {rd}, {rs1}, {gain}, {mode}",
      "encoding": "gain:6 mode:1 00000 rs1 001 rd 0001011",
      "operands": { "gain": "unsigned*4", "mode": ["wrap", "clip"] } },
    { "set": "thumb", "syntax": "fir.step {rd}, {rn}, {rm}",
      "encoding": "11101110 0100 rn rd 0000 0000 rm" } ] }
```

- **`encoding`** is the instruction's bits from the highest to the
  lowest, as a manual draws them: `0`, `1`, `-` for a bit that does not
  matter, and operands. An operand that is no register says its width,
  `imm:12`, or which of its bits these are, `imm[11:5]` (its lowest may be
  left out, as a branch's are: they are 0).
- **`syntax`** is how it is written, its operands in braces.
- **`operands`** says what one is where its name does not: a register
  file (`x`, `f out`, `x inout`), `unsigned`, `signed`, `pc` (from the
  instruction's address), each with `*4` or `+1` after it if its value is
  so much more than its bits, or a list of names by value. The usual names
  of the set's manual are known: `rd` is written, `rs1` and `rs2` are read.
- **`model`** says what it does, for [blit's model
  core](#a-small-processor-step-by-step) to run it.

The sets known are RISC-V (`riscv`), Arm Thumb (`thumb`), OpenRISC
(`openrisc`), MIPS (`mips`) and Nios II (`nios2`). Another is described in
the same file, under `"sets"`, as blit describes those
([custominsnsets.cpp](../src/editor/custominsnsets.cpp) has them, and what
each key means):

```json
"sets": [ { "id": "toy", "title": "Toy", "machine": 4242,
  "unit": 8, "first": "high", "lengths": [["1-------", 24], ["--------", 8]],
  "registers": { "r": { "names": "a0 a1 a2 a3 b0 b1 b2 b3" } },
  "fields": { "d": "r out", "s": "r" },
  "directives": { "24": ".byte3 {value}" }, "defined": "__toy__" } ]
```

As the file is saved, what is wrong with it is in the Problems list at its
line: bits that are missing or there twice, a length the set has none of,
two instructions that one word may be, and, as a warning, bits outside
those the set leaves for custom instructions.

**The header** (`"header"`; `w` writes it, and saving the description
writes it again) has an assembler macro for each instruction, and a C
function, or a macro where an operand is a constant. No compiler or
assembler has to know the instruction: it is given its bits, by the
directive the set has for that (`.insn`, `.inst.w`, `.long`). A constant
outside its range is an error as it is assembled. A file of that name that
is not as blit wrote it is asked about by `w` first, and left alone (and said)
when the description is saved ([a name that is
taken](editing.md#a-name-that-is-taken)). In assembly, operands in brackets
are written with commas too: `lx.w a0, 4, a1` for `lx.w {rd}, {imm}({rs1})`.

**In disassemblies** the instructions have their names, coloured: the
[Instructions tab](binaries.md#instructions) of the binary inspector, the
debugger's disassembly, and the rows of a memory file.

**The tab** lists each instruction with:

- its uses in the program: address, function, source line, operands. The
  program is the run configuration's, else the one the folder built; `p`
  chooses another. A line the assembler gave no place (LLVM's gives none
  to `.insn`) has that of the instruction before;
- the cycles it took in a simulation, how often each number, and when the
  longest one began. The waves are those in a tab in front, else the
  newest dump of the project; `t` chooses others. Where the core's trace
  says the address, each use has its own cycles too.

Enter goes to what a line names: the source line, the moment in the waves,
the description. `r` reads the program and the waves again.

These interfaces are known by their signals' names, anywhere in the dump:

| Signals | What they are | The cycles counted |
|---|---|---|
| `pcpi_valid`, `pcpi_insn`, `pcpi_ready` | PicoRV32's co-processor interface | from the request until it is done |
| `issue_valid`, `issue_req.instr`, `result_valid`, `result.id`… | CV-X-IF, OpenHW's extension interface, by its IDs | from issue to result |
| `rvfi_valid`, `rvfi_insn`, `rvfi_pc_rdata` | RVFI, the trace most open RISC-V cores have | from the end of the instruction before |
| `lastStageIsFiring`, `lastStageInstruction`, `lastStagePc` | VexRiscv | from the end of the instruction before |
| `traceport_exec_valid_o`, `…_insn_o`, `…_pc_o` | mor1kx (OpenRISC) | from the end of the instruction before |

A pipeline named in `.blit/pipeline.txt` ([a pipeline
diagram](#a-pipeline-diagram)) counts too, from an instruction's first
stage to its last. For any other core or unit, `"watch"` names the signals,
as expressions like those of [virtual signals](#virtual-signals), read just
before each clock edge:

```json
"watch": [ { "name": "FIR unit", "clock": "tb.clk", "insn": "fir_op",
             "start": "fir_go && fir_ready", "done": "fir_done" },
           { "name": "core", "retired": "wb_valid && !stall", "pc": "wb_pc" } ]
```

`start_id` and `done_id` tell apart instructions that are in the unit at
once, `unless` is a reset, and without `insn` the program's bytes at `pc`
say which instruction it is.

### A small processor, step by step

**Step through RISC-V assembly on a model core** (`\huE`) runs the
assembly in front on a small processor that blit simulates itself, an
instruction at a time. It shows how code becomes work in a processor: what
each instruction reads and writes, which stage of the pipeline it is in at
each cycle, and why some of them wait. No compiler, assembler or board is
needed, and none is used. With no assembly in front, an example opens.

The tab has these panes, side by side where there is room:

- **Instructions**: the program about the next instruction, as it is in
  memory: address, word, assembly.
- **Registers**: all 32. A dot marks those the last step read, a colour
  the one it wrote.
- **Steps**: the last steps, each with the cycles it spent in fetch (`F`),
  decode (`D`), execute (`E`), memory (`M`) and write back (`W`). A lower
  case letter is a cycle it waited there, and `×` a fetch thrown away.
- **Stack** from `sp` up, and **Memory**, which goes where the program
  loads and stores.
- **The last step**: what it changed, which earlier step each of its
  registers comes from and how the value reached it, what it waited for, how
  its branch was guessed, and the fields of its word.

| Key | What it does |
|---|---|
| `s`, `b` | takes a step, takes one back |
| `c`, `t` | runs on until it stops, or to the instruction the cursor is on |
| Enter | goes to an instruction's line in the program, or back (or on) to a step; on a value, sets it |
| `e` | sets a register, a word of memory or `pc`: `a0 = 5`, `0x4000 = 7`, `pc = main` |
| `m` | shows the memory at an address or a label |
| `p` | chooses how branches are guessed |
| `r` | starts again, with the program's text as it is now |

A value set by hand is a step too: `b` takes it back. Gone back over some
steps, `s` takes the same ones again, and a value set there gives up those
that came after. Up to 100,000 steps are kept.

**What is simulated.** The registers and memory are RV32I's, the base
integer instructions, as the RISC-V manual says them, in 64 KB of memory:
the instructions from `0x1000`, the data from `0x4000`, the stack down from
`0x10000`. An instruction of an extension (`mul`, a control register's, a
16-bit one), an address outside the memory or not aligned, and a store over
the program halt it, in red, with the reason. It also ends where the program
returns, calls `ecall` or `ebreak`, or jumps to itself.

The cycles are those of a model with five stages that takes instructions in
order. Results are forwarded, so only an instruction that needs the load
just before it waits. Memory takes one cycle. A taken branch that was
guessed right costs one fetch, a wrong guess two. **These cycles are not
any chip's**: for a real core, [read its waves](#a-pipeline-diagram). The
tab names the model it runs ("model 1"): a later blit that counts
differently says another number.

Branches can be waited for, guessed always not taken, always taken, or
taken if they go back, or guessed as they went the last time, or by a 2-bit
counter for each. The choice changes the cycles alone, never what the
program does, and it is applied to the steps already taken: try each of them
on the same run.

**The program** is written as for GNU's assembler: RV32I's instructions,
the usual short forms (`li`, `la`, `mv`, `call`, `ret`, `beqz`…), labels,
`.data`, `.word`, `.asciz`, `.space`, `.equ` and the like. There are no
macros. It starts at `_start`, else `main`, else its first instruction. What
it cannot assemble is listed by line.

**Instructions of your own** run if `.blit/instructions.json` ([custom
instructions](#custom-instructions)) says what they do:

```json
{ "set": "riscv", "syntax": "fir.step {rd}, {rs1}, {rs2}",
  "encoding": "0000001 rs2 rs1 000 rd 0001011",
  "model": { "gives": "(rs1 * rs2) >> 8", "cycles": 3 } }
```

`gives` is the value of the register it writes. It is worked out from the
operands by their names, in 64 bits, and its low 32 bits are kept. A
register is signed, and with `_u` after its name unsigned (`rs1_u`); `pc` is
the instruction's address. There are C's operators, and functions such as
`min`, `max`, `abs` and `popcount`. `cycles` is how long it executes (1).
With nothing to say but the value, `"model": "rs1 * rs2"` does. An
instruction that has no model halts the core.

### Interrupt latency

"Show the interrupt latency" (`\huq`) counts the clock's cycles from the
moment an interrupt is asked for until the first instruction of its
handler has ended, in one simulation or in many. `.blit/interrupts.json`
says which signal asks and which function handles it; the first time, one
is made from the waves in front (signals named `irq`, `*_irq` and the
like, the buses found) and the program's functions, and opened to edit.

```json
{ "interrupts": [ { "name": "timer", "request": "tb.irq_timer",
                    "handler": "timer_isr", "most": 80 } ],
  "buses": [ { "name": "memory", "request": "tb.mem_valid", "done": "tb.mem_ready" },
             { "name": "DMA", "request": "tb.dma_valid", "done": "tb.dma_ready", "other": true } ],
  "runs": "build/runs" }
```

- **The runs** are the dumps `"runs"` names (a folder, with all under it,
  or a file), else those the last [regression](#regressions) left, else
  the waves in a tab. `f` chooses others. They are measured a few at a
  time, the numbers on show as they come.
- **The handler** is a function of the program or an address. Without one,
  it is the first instruction of whatever handler the core says it entered
  (RVFI's `rvfi_intr`).
- **The core** is found as for custom instructions, by RVFI, VexRiscv's or
  mor1kx's signals; `"core": { "retired": "wb_valid", "pc": "wb_pc" }`
  names another's.
- **The buses** are found by their handshakes where none are named:
  Wishbone, AHB, APB, Avalon, `req`/`gnt` and any `valid`/`ready`. One that
  is `"other"` is not the core's: a DMA engine's, say, that only asks
  beside it.

For each interrupt the tab shows the least, the median, the 99th
percentile and the most, and how they are spread; the same for those that
waited for no bus, for one, and while another asked too; how many cycles
went into waiting for each bus, and beside whom; and the longest, each
with its run, the function it interrupted, and what it waited for. Enter
on one opens that run's waves where it was asked for. More cycles than
`"most"`, and a run that ended before the handler began, are in the
Problems list too.

A request that rises again while the last still waits is served with it,
and counted once. What the numbers say is the simulation's: a memory model
faster than the board's gives shorter ones.

### Questions the waves answer: X sources, why this value, virtual signals, pipelines

#### Where an X comes from

With the signal that is X chosen in a wave
tab, "Trace the X at the waves' cursor back" (`\hux`) follows it back
through the sources: the lines that assign it, an instance's output
wired to it, an input port's connection in the instance above, each
step the signal its driver reads that is X or Z at the cursor too, until
one whose driver reads none, where the X starts (a register never reset,
a signal nothing assigns, an input given X from above). Each step has
its value and its line; Enter opens it.

#### Why a signal has its value

"Why does the signal have this value at
the waves' cursor?" (`\huw`, or `w` in a wave tab) reads the sources for
the assignment that gave the chosen signal the value it has: the line,
each `if`, `else` and `case` item on the way to it with whether it held,
its right side worked out, and the values it read. A register's inputs
are read as they were just before the clock edge that set it (an
asynchronous reset's at its own edge); a combinational signal's as they
are at the cursor. Conditions are worked out with the dump's values,
the module's parameters and its enums' names. A register that kept its
value since says what its clock's last edge did ("no assignment's
conditions held (if (en) did not hold)"). Enter on a value it read asks
the same of that signal at that time, and `b` goes back. An input asks
of the signal the instance above connects to it.

#### Virtual signals

"Waves: add a signal from an expression…" (`e` in
a wave tab) adds a row made from an expression over the dump's signals,
in a scope named `virtual`: `fwd = ex_rd == id_rs1 && ex_we && ex_rd != 0`
is evaluated wherever what it reads changes; `rose = a && !prev(a) @
posedge clk` is sampled at the clock's edges as a register would, with
`prev(x)` the sample before. An X in what it reads makes it X. It is as
wide as Verilog makes its expression, of any width: a comparison one bit,
`a + b` as wide as the wider of them, `data[95:64]` 32. It is kept with the view (its names written whole) and made again
when the dump is opened again; `dd` on its row removes it. A path no
Verilog name can be (`tb.g[0].q`, in a generate block) is written escaped,
as Verilog has it: a `\` before it and a space after. This lets a
fix be tried against the waves without simulating again.

#### Valid/ready throughput

"Show the valid/ready throughput of the
handshakes in the waves" (`\huy`) finds each `*valid` with a `*ready`
beside it (`tvalid`/`tready`, `in_valid`/`in_ready`) and counts, at
each edge of the nearest clock over the stretch chosen with `v` (else
the whole run), the cycles it transferred, stalled (valid without
ready), starved (ready without valid) and idled, with its longest stall
(Enter goes there). A scope with one handshake held back while another
starves is named as the one that limits the flow. A [model of the
queues](files.md#queues-throughput-and-latency) can be set beside the same waves.

#### A pipeline diagram

"Show the pipeline diagram from the waves"
(`\hui`) draws an instruction a row and a cycle a column, each cell the
stage it was in: a capital where it entered the stage, lower case where
it stayed (a stall), "flushed" if it left from any stage but the last.
`.blit/pipeline.txt` (beside the dump, else in the project) names the
stages in order, `stage NAME VALID ID` a line (ID the PC or tag the
stage holds) and `clock PATH`; the first time, one guessed from the dump
is written and opened to edit. Enter moves the wave cursor to the cycle
under it, and `k` writes the run as Kanata's log (`NAME.kanata.log`
beside the dump) for Konata.

#### Why an assertion failed

"Explain the failed assertion in the waves"
(`\hue`) finds the last attempt of the assertion that failed at or
before the wave cursor and marks each value whose flip alone would make
it pass (as IBM's RuleBase did): "req was 1 at cycle 1, ack was 0 at
cycle 3". The marks are drawn on the wave tab's ruler; Enter moves the
cursor to one and `w` asks why that signal had that value. For a
formal run's counterexample it explains the property the run says
failed; otherwise it asks for one, as `file:line` or written out. It
reads `assert property (@(posedge clk) disable iff (rst) a |-> ##N b)`,
`|=>`, a plain boolean, and an immediate `if (c) assert (x)` in an
`always @(posedge clk)` (its clock the block's) or an `always @*`, with
`$past`, `$rose`, `$fell`, `$stable` and `$changed`. Sequences beyond a
single `##N` delay are not explained yet.

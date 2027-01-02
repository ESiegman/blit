# FPGAs

FPGA builds (Vivado, yosys and nextpnr) read into timing and resource use, by module and by commit, high-level synthesis, Vivado's Tcl console, a new program put in a finished bitstream, memory files as rows, the Timing, Pins and ILA tabs, the vendor's own schematic, block designs, an AXI system made from its blocks, and software for a processor in the design from its hardware handoff.

**Out of the box**, with Vivado (or yosys and nextpnr) installed: an FPGA
project's build is a Build tab task, its timing and resource use are read
into tabs, and openFPGALoader or Vivado programs the board. A placed
design is drawn on its chip, with its routing congestion
([the floorplan](#the-floorplan)), and as the cells the vendor's tool made
of it ([its schematic](#the-vendors-schematic)).

## FPGA reports

A tool's report (`.rpt`, `.twr`, `.mrp`, `.summary`, `.utilization`,
`.par`, `.tws`) opens as text, and blit reads it as its sections and
tables: Vivado's and Radiant's boxed tables (`+---+` and `|`) and the
`| Key : Value` block at their top, Quartus's tables (`;`), columns set out
under a row of dashes (Vivado's timing summary), blocks of `Key : Value`
lines (Vivado's settings; Diamond's and Radiant's `.mrp`, "Number of ...: N
out of M (P%)" as used, available and percent), nextpnr's "Device
utilisation" (used of total) and yosys's stat (each module's counts and
its cells). Its sections are the numbered headings ("1. Slice Logic",
"1.1 ..."), an underlined line ("Design Summary"), a heading in a box of
dashes ("| Timer Settings") and yosys's `=== name ===`.

![Vivado's utilization report read into sections, one table opened below it and sorted by Util%](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/fpgareport.png)

- `gO` lists the sections; one chosen is gone to.
- **Enter** on a table's line opens that table in the table tab, to sort,
  filter, group and plot, named by the report and its section. It opens
  with what to look at first on top: the least slack, else the highest
  percent, latency or count, whichever the table has a column of; `s` puts
  the report's order back. A cell that is no number in a column of numbers
  (`-`, `<0.01`) is shown as written and sorted last. **Enter** on a row
  there goes to what the cell under the cursor names in the design's
  sources, else to the row's line in the report. Enter on another line
  goes to what the word under the cursor names in the design's sources (a
  cell, a net, a register; a pin's `/C` left off), as the path map finds
  it (see Waves).
- **`gd`** on a cell of such a table goes to what the cell names in the
  design's sources, as Enter on that word in the report does: an
  instance in a utilization's hierarchy (`u_cnt`), a register or a net
  (`u_cnt/q_reg[2]/Q`). A cell of words names nothing and is said so.
- **Show the report's tables** (and Cmd+Shift+V in a report) lists every
  table, its section, rows and line; one chosen opens.

## FPGA build results

When an FPGA build ends (a task of kind `synthesis` in `.blit/tasks.json`,
or one whose command runs `vivado`, `yosys`, `nextpnr-*`, `radiantc`,
`diamondc`, `pnmainc` or `sta`, or whose output gave nextpnr's or Vivado's
timing), blit reads what it came to from its output and the reports it
wrote during the run (under the folder it ran in, six folders deep:
`.rpt`, `.twr`, `.mrp`, `.json`, `.txt`, `.summary`, `.log`, `.stat`,
`.utilization`; on another machine through its `find`):

| Tool | Timing | Resources |
|---|---|---|
| Vivado | `report_timing_summary`: the design's WNS, TNS, WHS and THS and failing endpoints, each clock's (the Intra Clock Table) and its frequency (the Clock Summary) | `report_utilization`: each table's top rows (Slice or CLB LUTs and Registers, Block RAM Tile, URAM, DSPs, Bonded IOB, BUFGCTRL), used of available |
| nextpnr | `--report` JSON's `fmax` (achieved and asked for, by clock), else its log's "Max frequency for clock" | its `utilization` (used and available by bel type), else its log's "Device utilisation" |
| yosys | | `stat` (text or `-json`): the cells by type, counted |
| Radiant, Diamond | Diamond's `.twr`: each `FREQUENCY` preference's maximum, its timing errors | the `.mrp`'s "Number of ...: N out of M" |

Of reports from several stages of one run (Vivado's after synthesis,
placing and routing), the latest stage's is taken, by its Design State.

Vivado's checks are read too, where the run wrote them: `report_power`
(the total on-chip power, its dynamic and the device's static part, the
junction temperature and how confident Vivado is in the figure, what
each kind of component and each instance takes, and the simulation's
activity it was worked out with),
`report_methodology` and `report_drc` (each rule's ID, severity, what it
checks and how many times it was broken) and `report_cdc` (the clock
domain crossings found, by ID and severity). The project template and
the generated `build.tcl` write all three to `build/`. (Checked against
Vivado 2026.2's own reports of designs built for a Basys 3.)

The task's row (and the Run button, where it has room) then reads, for
example, `WNS +6.900 ns (-0.516), TNS +0.000 ns, WHS +0.280 ns · LUT 0.04%
(+2), FF 0.07%`: the design's slacks (nextpnr's: each clock's fastest and
its slack, or `200.0 asked, slack unknown` where its worst path is between
opposite edges), then the use of LUTs, registers, block RAM, URAM and DSPs
(those with none used left out), each with its change since the task's
run before, then the power (`0.072 W`, `0.735 mW`) and how many critical and other
CDC and methodology findings there were. What each task's last run came to is kept in blit's cache, so
the first run after blit starts is set against the last one before.

**Show the run's results** opens them whole in the Docs tab (the Run
button's task's, else the last FPGA build's): the tool, part and stage;
timing for the design and per clock; every resource used, with what is
available, its percent, the run before's figure and the change; the power
(now, and its change); the clock domain crossings, methodology and DRC
findings, each rule with its count and change; the run's
errors and warnings; and the files read. `gO` lists its headings.
**Enter** on an entry that is a link (or a click on it in the rendered
page) opens what it names: a slack, or a clock's fastest, its worst path
in [the Timing tab](#the-timing-tab); a resource used, each module's use
of it; an instance's power, its module in the sources; a rule, its first
message in the report; the run's errors or warnings, the first of them in
Problems. What the run wrote nothing more of is no link.
**Enter** on one of its tables opens that table in the table tab, sorted as
a report's is. Enter on a row there goes to where the design declares the
clock or the instance, else to the line of the report that says it. (Of a
row read from the run's output alone, there is no such line, and that is
said.)

**Show the placed design** and **Show the routed design** show nextpnr's
pictures of the device (what `--placed-svg FILE` and `--routed-svg FILE`
wrote during the run; a name with "rout" in it is the routed one) in a
tab of their own, as pictures that zoom and move as an image's do. blit
keeps a copy of each in its cache, so another machine's are shown too,
and an open tab is drawn again when the next run writes them. For one
that can be asked what is where, see [the floorplan](#the-floorplan).

### Power from a simulation's activity

What a design takes depends on how often its nets change, which a power
report guesses unless it is told. **Estimate power from activity**
(`\h%p`) tells it, from a simulation:

- The waves in front, in the stretch chosen with **v** if there is one;
  else those of an open wave tab, else the `.vcd` or `.fst` the project's
  simulations wrote last. blit writes them as SAIF: how long each net was
  0, 1, x and z, and how often it changed. A `.saif` file a simulator
  wrote itself (in front, or the newest) is used as it is.
- The design as built, for the tool that reads it, asked which where
  there are several:

| Tool | Reads the design from |
|---|---|
| Vivado | a design checkpoint (`.dcp`): of a folder's, the furthest on (routed, else placed, else synthesised) |
| OpenSTA (`sta`) | a Tcl script in the project with `read_liberty` and `link_design`: the cells' libraries, the netlist, its constraints and parasitics. It is run in its own folder, or the project's if the files it names are there |

The tool runs in the output terminal and finds the design in the
simulation by itself: the instance whose signals have the design's
ports' names, below the testbench. The results page opens as it ends: whose
activity it is and how many of the design's nets (OpenSTA: pins) had
one, the total, the dynamic and the static power, and what each part and
the instances that take the most have of it, each set against the run
before. Nets the simulation has no activity for are worked out by the
tool from those that have: a simulation of the netlist after synthesis
or routing has them all, one of the sources only those whose names are
kept.

OpenSTA needs to be new enough to have `read_saif` (2024 or later); an
older one is said to be too old. It cannot read names with characters
such as `/` in them, so those nets are left out, and blit says how many.

### Vivado's messages

**Explain the Vivado message** (`\hve`) opens the
problem picked in the Problems tab (or the build's at the cursor's line)
in a tab of its own: its ID and words, what it means in plain words and
what to do about it, then the 45 or so common messages blit explains
(latches, unconnected ports, multi-driven nets, unplaced or
unstandardised ports, a clock on a pin that is not clock-capable, failed
timing, `get_ports` that matched nothing...). **Show Vivado's messages
explained** opens that list alone. A message blit does not know is said
to be not, with its ID to look up. Another tool's problem (GCC's,
Verilator's) is not taken for one of Vivado's. init.lua adds its own, or says one of
blit's its own way: `blit.vivado.explain("Synth 8-7137", "register has
both set and reset", "Our flops have one or the other: ...")`.

A project hides the messages it does not want to see with an entry of its
[accepted findings](c-cpp.md#accepted-findings), `.blit/accepted.txt`: an ID
(`message Synth 8-7080: a small design`), or an ID and words its message
must have (`message Synth 8-3331 "u_debug": left open on purpose`). The
`.blit/messages.txt` of an earlier blit, an ID a line or an ID and words
(`Synth 8-3331: u_debug`), is still read. A build's
problems are read through them: those hidden are left out, and the run's
heading in the Problems tab says how many (`Synth (2 hidden)`). **Hide
the picked Vivado message in the project** (`\hvH`) asks why and adds the
picked problem's ID. An entry for a message the last run of Vivado no
longer wrote is said in Problems. **Write the hidden messages for Vivado (set_msg_config)**
writes the project's as Vivado's own (`set_msg_config -id {Synth 8-3331}
-string {u_debug} -suppress`) to `.blit/msg_config.tcl`, for the build's
script to `source` first, and sends them to the Tcl console's Vivado
where one runs, so Vivado's own log and reports leave them out too.

### Importing a Vivado project

**Import a Vivado project (.xpr)…**
(`\ h v X`) reads the `.xpr` in front, else the one under the working
folder (asked which where there are several): its part, its design's
and simulation's tops, and its files by their file sets (`$PPRDIR` and
`$PSRCDIR` as Vivado has them, a file outside the project's folder
too). Beside it, it writes `files.f` (the Verilog sources, then the
simulation's, and `--top`), so the hierarchy, the checks and the
testbenches find the design; `build.tcl`, the project in non-project mode
(its part, set for its IP and block designs too, `read_verilog`, `read_vhdl`, `read_ip` for its IP, `read_xdc`,
to `build/TOP.bit` with the reports the Build tab reads; block designs
and other files it names but cannot read that way are listed in it as
comments). To the working folder's `.blit/tasks.json`, which the Build tab
reads, it adds **Vivado build** (that script),
**Vivado project's runs** (`open_project`, then `launch_runs impl_1
-to_step write_bitstream`, the `.xpr` kept as it is and still Vivado's
to open) and **Simulate TB** (`.blit/xpr_sim.sh`: its simulation's top in
xsim, VHDL and Verilog, with AMD's primitives, its waves opened as it
ends); those of a
project in a folder further down run there and are named with it
(**Vivado build (hw/proj)**). A file or a task that is there already is
kept, and said.

## Utilization by module

**Show utilization by module** (`\h%m`) shows what each module of the
design uses, LUTs, registers, block RAM, URAM and DSPs, as a tree in the
Utilization tab and as a treemap in a tab behind it. It reads, in this order:

- the report or netlist in front;
- a file a build wrote in the project since the last build kept (by `make`
  in a terminal, or at the Tcl console), or, with none kept, the newest;
- the last build blit kept (the Run button's task's first).

| Tool | What it reads |
|---|---|
| yosys | A netlist, `write_json FILE` or `synth_* -json FILE`: each instance's cells, also in a flattened design. Or `stat`, its text or `-json`: counted by module, so a module held twice is one row, `×2` |
| Vivado | `report_utilization -hierarchical -file FILE`, after synthesis, placing or routing. The project template and the generated `build.tcl` write it to `build/hierarchy.rpt` |

Where a run wrote several, a netlist is taken before `stat`, and a later
Vivado stage before an earlier one. A netlist's cells are known by their
types' names: iCE40's, ECP5's, Xilinx's, Gowin's and Intel's.

In the Utilization tab:

- **Enter** opens or shuts a module, and the treemap shows what is in it.
  On a module with none in it, it goes to its source.
- **o** goes to any module's source: where yosys says it is, else where the
  project's HDL sources declare it.
- **Backspace** shows the module above in the treemap.
- **r** counts and sorts by the next kind of resource (**R** the one before).
- **/** filters by instance or module name.
- **c**, or **Compare utilization by module with…** (`\h%=`), sets it against
  an earlier build or another report. Each number then has its change, a
  line names the modules that grew most, and the treemap is red where a
  module grew and green where it shrank.
- **t** shows the trend, below.

`(itself)` is what a module uses beside the modules in it.

## Utilization and timing by commit

Each FPGA build that a task of the Build tab runs is kept with its numbers
(LUTs, registers, block RAM, URAM, DSPs, worst setup and hold slack, each
clock's frequency, power) and its modules. **Show utilization and timing by
commit** (`\h%c`) follows them over the project's git history: the numbers in
the Trend tab, a graph of each in a tab behind it.

**What made it worse** comes first. For each number it names the worst step
that no later build has undone, the commit that made it, and the modules
that grew in it:

```
What made it worse
  LUT  228 → 348  +120 (+52.6%)  by 3f1c2a90 Widen the MAC  Ada, 2026-12-18
      grew: u_fir/u_mac0 (mac) +60, u_fir/u_mac1 (mac) +60
  WNS  +6.720 ns → +5.520 ns  −1.200  by 3f1c2a90 Widen the MAC  Ada, 2026-12-18
```

- A build is put at the commit whose sources it read. Most builds run before
  their change is committed: blit notes the changed files as the build
  begins, and the build moves to the first later commit that holds just
  those contents. Documents and pictures don't count as sources.
- Where commits between two builds were not built, any of them may be the
  one. Those that changed no design file (HDL, constraints, memory
  contents, build scripts) are ruled out. If one is left, it is named; if
  several are, they are listed, and a build of one between narrows it.
- A change counts as worse from 2% (and at least one) of a resource, 2% of a
  clock or the power, or 0.05 ns of slack, and always when timing was met
  and no longer is: [the rule](build-and-test.md#when-a-number-has-changed)
  "What changed since the last commit" has too.
- Builds of commits on other branches are left out, and so are builds of
  changes that were never committed as they were. The tab says how many.

In the Trend tab, **Enter** on a commit shows its modules set against those
before it, **o** shows the commit itself, and **t** changes to the next
task's builds.

The last 1,000 builds of a project are kept, on this machine, beside its
other state. A project on another machine has no trend; its modules are
shown from the files in it. (Tried on Vivado 2026.2's own report; the one
the tests read is written by hand in its layout.)

## High-level synthesis (Vitis HLS)

A project with Vitis HLS's `hls_config.cfg` (or another `.cfg` with a
`[hls]` section; the shallowest one), or a classic Vitis HLS or Vivado
HLS project (its `hls.app` and a solution folder beside it; the folder
opened may be the project's own), runs its
steps in the output terminal:

| Command | Unified flow (2024.1 on) | Classic project |
|---|---|---|
| **Run the HLS C simulation** (`\hvj`) | `vitis-run --mode hls --csim --config hls_config.cfg --work_dir hls` | `csim_design` |
| **Run HLS synthesis** (`\hvy`) | `v++ -c --mode hls --config hls_config.cfg --work_dir hls` | `csynth_design` |
| **Run the HLS C/RTL co-simulation** (`\hvz`) | `vitis-run --mode hls --cosim --config hls_config.cfg --work_dir hls` | `cosim_design` |

The unified flow's steps run in the config's folder; a classic project's
opens the project and its solution in a script given to `vitis_hls -f`
(`vivado_hls` for a `vivado_hls.app`). The C simulation says whether it
passed. Synthesis and co-simulation open what they reported in the Docs
tab, as **Show the HLS report** (`\hvx`) does for the last run:

- the top function, the tool's version, the part and the solution;
- **To look at**: each loop or module whose initiation interval (II)
  asked for was not met, or whose timing was not, and each loop that is
  not pipelined, with how many iterations it runs one after another;
- **Modules and loops**: each module and its loops, nested, with their
  latency in cycles and ns, iteration latency, II, trip count, whether
  pipelined, the tool's issue and slack, and BRAM, DSP, FF, LUT and URAM;
- **C/RTL co-simulation**: each RTL simulated, passed or failed, its
  latency and interval (min, average and max) and total cycles.

**Enter** on either table opens it in the table tab, the loops sorted by
their latency, the longest first, each with the module it is in. Enter on a
row there goes to the loop or the module in the C++: the line the run's
schedule gives it, else its label or its function's definition in the
project's sources.

Bambu writes no such report. Where a folder has a run of it and none of
Vitis HLS's, **Show the HLS report** shows the loops of its schedule (below)
as a page, whose table opens the same way.

The reports of the versions before 2026 and of 2026.2, laid out anew, are
both read. A step asked for while a report is still being read runs after it.

(The C simulation, the synthesis, the schedule and the co-simulation were
tried with Vitis HLS 2026.2 itself. The co-simulation runs in Vivado's
simulator, which the free Basic licence includes. If it says "License
checkout failure", see [its message explained](#vivados-messages).)

### The HLS schedule

**Show the HLS schedule** (`\hvJ`) draws why a loop takes the cycles it
does, from what the project's newest run left, Vitis HLS's or Bambu's. The
clock cycles go across. Each operation is a row: its name, its C++ line, a
bar over the cycles it takes (from where in its first cycle it starts to
where in its last it ends), and why it starts no sooner:

- it waits for another operation's result, ready so far into the cycle;
- that result came too late in its cycle for this one to fit before the
  clock's edge, with the times;
- its memory's ports are taken, or the unit it runs on, and by what;
- it comes after a loop or a call;
- nothing in the report holds it there.

A loop is a box round its rows, with its interval (II), the one wanted, the
cycles of a pass and how many passes, and a dashed line where each next
pass starts. Under its name is what keeps the passes apart: what the tool
said, a value one pass needs from the one before, or a memory used more
often in a pass than it has ports. A loop that missed its interval is red.
Operations that take no time (an address, a widened number) are left out
and counted at the top.

Asked for from a C or C++ file, it opens on the cursor's line, that line's
first operation chosen. The command is offered in a Vitis HLS or FPGA
project, and in any folder with a run in it; after a first run of Bambu,
**Look for targets again** finds it. `j` and `k` choose another: lines go to it from what
it needs, dashed from what it needs of the pass before. Enter goes to
its C++ line, or into the function a call runs (Backspace goes back up). A
long function's loops are diagrams of their own, gone into the same way.
`t` opens it all as tables.

- **Vitis HLS**: any synthesis leaves the schedule
  (`.autopilot/db/NAME.verbose.sched.rpt` in the solution). Its log adds
  what it said of each loop that missed its interval; without the log, that
  is said and the reasons are the schedule's own.
- **Bambu** (the open HLS tool of PandA): run it with its graphs and its
  output kept, `bambu --print-dot -v4 ... 2> bambu.log`, for the
  `HLS_output/dot` folder. Those graphs name no C++ line, so blit works the
  lines out from the source and marks them `~`; they may be a line beside
  the right one. A debug build of Bambu also writes `.raw` dumps with the
  exact lines, and where one matches the schedule its lines are used.

(Tested with Vitis HLS 2026.2's own schedules, and for Bambu with reports
written by hand in its layout: Bambu itself has not been run.)

## The Tcl console

**Open the Tcl console…** starts an FPGA tool's Tcl shell in the project's
folder (on the project's machine, if it is on another) and keeps it
running, so that what it has open (a checkpoint, a design) stays open
between commands: Vivado (`vivado -mode tcl`, from the PATH or else the
newest in `/tools/Xilinx`, `/opt/Xilinx` or `~/Xilinx`), yosys (`yosys -C`), Radiant
(`radiantc`) or `tclsh`. The list marks the tool whose session is
running and the tools that are not installed; choosing another tool while
Vivado's session runs (or any session is busy) asks first, since ending it
loses what it has open. A tool that is not installed is said to be not,
and on which machine. **Open the routed checkpoint in the Tcl console**
opens `build/post_route.dcp` (which blit's `build.tcl` writes, with
`build/post_synth.dcp`), or a project run's `*_routed.dcp`, in Vivado's
session, for timing closure at the console. Its tab is in the terminals' split:

![Vivado's Tcl console: commands and their results, a report opened above it](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/tcl.png)

- The bottom line is typed on; **Enter** sends it, **Up** and **Down** go
  through what was typed before, **Tab** completes a command's name from
  the session's own (`info commands`, asked once). With Vim's keys, Esc
  leaves the line and `i` or `a` comes back to it.
- What a command prints comes under it as it prints it, then what it came
  to; an error in the error colour. While it runs, the prompt says for how
  long (`running 0:35`). What the tool says between commands is quieter.
- **Ctrl+C** (or **Interrupt the Tcl command**) stops the running command
  and keeps the session, so a long route can be given up without losing the
  open design: the tool gets the signal Ctrl+C sends in a terminal, on its
  own machine if it runs on another. With text selected, Ctrl+C copies it.
  The prompt says `stopping` until the tool has stopped, which can take it a
  while; a build a task runs in the session is stopped the same way, and its
  task fails. blit looks first at whether the tool catches the signal: one
  that doesn't, as plain `tclsh`, would end with it, so blit asks before it
  ends the session.
- What `get_cells`, `get_nets`, `get_ports`, `get_pins` or `get_clocks`
  gives is a list of objects, one a line, and how many. **Enter** on one
  goes to its place in the sources: a Vivado cell's `FILE_NAME` and
  `LINE_NUMBER`, asked of the session; else where the HDL path map finds
  its name.
- What a `report_` command prints, with tables in it, opens in the Report
  view too (see FPGA reports).

**Send the lines to the Tcl console** sends a file's selected lines (or the
cursor's line, the cursor then going to the next) as one command; with no
session yet, it asks which tool, starts it, and sends them. **End the Tcl
session** ends it (its input closed, then ended if it lingers).

While Vivado's session runs, a task's Vivado build is run in it rather than
in a fresh Vivado (see [Building](build-and-test.md#building): builds in the Tcl console's
Vivado).

## The Timing tab

**Show the timing paths** lists a design's worst paths in the Timing tab:
those of the timing report in front (Vivado's `report_timing` or
`report_timing_summary`, nextpnr's `--report` JSON, or OpenSTA's
`report_checks`, from [a chip's flow](asic.md)), else those the
last FPGA build wrote (the Run button's task's, else the last one's). A
tab that shows a build's paths shows the next build's when it ends.

Setup's paths come first, then hold's, the worst first. Each line is a
path: its slack (in the error colour when it fails), a bar of ten cells for how its delay is split (logic
solid, routing light), the same in ns (the logic's, the routing's and the
whole delay) and the time the path may take (`Needs`: the requirement;
`-` where it is not known), its logic levels, where it starts and where it
ends, and its clock.

nextpnr's reports give no slack, so blit works it out where the report
says enough: for a path between two rising (or two falling) edges of one
constrained clock, it is the clock's period (5 ns at 200 MHz) less the
path's delay. A path between opposite edges, from one clock to another, or
from or to no clock (`<async>`) has a slack of `?`, after those that are
known: its delay is shown, and how long it may take is not known.

Paths no constraint covers (`report_timing_summary -report_unconstrained`:
their slack is `inf`) come last, under **Not constrained**, the longest
first, and are not counted as setup's or hold's.

- **Enter** on a path opens its hops under it, and closes them: each its
  delay, the path's time after it, the cell's pin or the net, and what
  the tool calls it (nextpnr's also where in the sources it was made).
  **Right** (`l`) opens them too, and **Left** (`h`) closes them, on the
  path or on one of its hops.
- **F8** goes to the next path that fails (Shift+F8 the one before), and
  opens it; with none failing it says so.
- **Enter** on a hop, or `gd` on any line, goes to its place in the
  sources: where nextpnr says (yosys's source places), else where the HDL
  path map finds the cell or net (`n_reg[1]/Q` is the register `n`). A
  path's is where it ends.
- `g w` adds the path's registers (or the hop's) to the wave tab, as the
  schematic's `g w` does.
- `g s` opens the schematic's gate view as a cone back from where the path
  ends (or from the hop), in the instance its name is in.
- `g f` draws the path (or the hop's) on [the floorplan](#the-floorplan).
- `g v` draws the path (or the hop's) as cells, from
  [the vendor's netlist](#the-vendors-schematic).

## The floorplan

**Show the floorplan** (`\hvF`) draws the chip with the design's cells
where they were placed, coloured by module, and **Show the routing
congestion** (`\hvZ`) the same chip by how full its routing is. The
design is:

- the one in front, else the one the last FPGA build wrote, else the
  newest in the project's folder or its `build` folder: what nextpnr
  writes with **`--write FILE.json`** (add it to the
  task's command; not yosys's netlist, which has no places in it), for the
  iCE40, the ECP5 and any other family it places, AMD's 7 series by
  openXC7's nextpnr-xilinx among them (its file does not name the chip, so
  blit says `nextpnr` and the size of its grid);
- else Vivado's. **Read the floorplan from Vivado** (`\hvY`) asks the
  [Tcl console](#the-tcl-console)'s Vivado (started if it isn't running)
  for the design open in it, else for the build's routed checkpoint
  (`build/post_route.dcp`, or the newest `*_routed.dcp` of a project's
  runs), which it opens and closes again.

A chip's layout, the DEF file of an [ASIC flow](asic.md#layout-congestion-and-timing), is drawn in the
same way.

A build that writes the design again draws an open floorplan again.

The six modules with the most cells have a colour each, and the rest are
grey; the list beside the chip names them, with their cells. Logic, block
RAM, DSP and I/O tiles are told apart by their outlines. The bottom row
says what is chosen: a cell's name, module, source line, type and place.

| Key | |
|---|---|
| `h` `j` `k` `l`, arrows, a click | choose a tile and its first cell (the next one with cells, that way); a click, the cell under it |
| Tab, Shift+Tab | the tile's next cell, the one before |
| Enter, `gd` | the cell's line in the sources |
| `c`, Shift+C | the next view: modules, congestion, routing across, routing up and down |
| `[` `]` | modules less deep, or deeper (`u_cpu`, or `u_cpu.u_alu`) |
| `m` | only the chosen cell's module (with those in it) in colour; again: all |
| `n`, Shift+N | the build's next [timing path](#the-timing-tab), or the one before, drawn from cell to cell |
| `b` | the fullest tiles, one after another (the twenty fullest) |
| `/` | find a cell by its name or its module's; again with the same words: the next |
| `r` | read the design again |
| `+` `-` `0` | zoom, as in a picture |
| Esc | let go of the path, then the lit module, then what is chosen |

Where nextpnr's design does not say what line a cell was made from (most
LUTs: yosys gives them its own library's), the line is that of the signal
the cell's name starts with, and the bottom row says so, or, for a LUT
whose name says nothing, that of the register or cell it feeds, which also
gives it its module; a memory's block RAM goes to the memory's
declaration.

A tile's congestion is how many of the wires that leave it for other
tiles are taken, of those it has: across and up and down apart, and the
fuller of the two in the **congestion** view. Red is 90% and more. Where
blit does not know how many a tile has, the fullest tile is taken for all
of them, and the picture says so.

A script build can write the file itself, with no session: **Read the
floorplan from Vivado** leaves its Tcl in
`.blit/floorplan/blit_floorplan.tcl`; copy that into the project and add,
after `route_design`:

```tcl
source blit_floorplan.tcl
blit_floorplan build/top.floorplan
```

A `.floorplan` is text, a tile, cell or module a line, so another tool's
script can write one too: the format is at the top of
`src/editor/floorplan.hpp`.

## The vendor's schematic

**Show the vendor's schematic** (`\h$s`) draws the design as the vendor's
tool made it, after synthesis or after routing: its LUTs, registers,
carries and block RAMs, and the wires between them, a module at a time.
(The schematic of the source, by yosys, is
[another](hdl.md#schematics-and-state-machines).) The netlist is:

- the one in front, else the newest in the project's folder, of the kinds
  below;
- else that of the design open in Vivado's [Tcl console](#the-tcl-console).

| File | From |
|---|---|
| `.dcp` | a Vivado checkpoint. One that Vivado has encrypted is opened by the Tcl console's Vivado, which writes the netlist out and closes it again |
| `.edf` `.edn` `.edi` `.edif` | EDIF: Vivado's `write_edif`, Synplify's for Diamond, Radiant and others, yosys's `write_edif` |
| `_prim.v` `.vm` `.vg` `.vo` `.vqm` `.v` | structural Verilog: Lattice LSE's (Radiant, Diamond), Synplify's, Vivado's `write_verilog`, Quartus's, Gowin's, yosys's |
| `.json` | yosys's `write_json` |

**Read the schematic from Vivado** (`\h$v`) asks the console's Vivado for
the design open in it, else for the project's newest checkpoint, also where
a file could be read: what Vivado writes says which line of the sources
each cell is from. (A checkpoint read without Vivado, and plain EDIF, have
no lines: there `gd` goes to the declaration of the signal a register is
named after.) A build that writes its netlist again draws an open schematic
again.

Only what is shown is laid out, so a large design opens as fast as a small
one once its file is read. A module of more than 200 cells shows the 40 that
make its outputs, to go on from with `<`, `a` and `/`. Registers are drawn
as registers, and a net with nothing on show at its other end as a named
stub.

**A timing path**: `n` draws the build's worst [timing path](#the-timing-tab)
as its cells alone, through whatever modules they are in, its wires lit;
`gv` in the Timing tab, or `\h$t`, does so from there. `t` on a cell draws
the worst path that goes through it.

| Key | |
|---|---|
| `h` `j` `k` `l`, arrows, a click | choose a cell: the next that way, or the one under the click. The bottom row names it, with its type, its LUT table and, on a path, when the signal leaves it |
| Enter | into a module; a primitive's line in the sources |
| `gd` | the source line of either |
| Backspace | what was shown before, or out of the module |
| `a` | the chosen cell with what drives it and what it drives, in any module |
| `<` `>` | what drives the chosen cell drawn too, or what it drives |
| `t` | the worst timing path the cell is on |
| `n`, Shift+N | the next timing path, or the one before |
| `m` | the module the cell is in |
| `/` | find a cell by a part of its name; again: the next |
| `r` | read the netlist again |
| `+` `-` `0` | zoom, as in a picture |
| Esc | let go of what is chosen |

Timing paths are those of Vivado's reports and nextpnr's; Lattice's own
timing reports are not read as paths. Cells of a path that the netlist does
not have (another build's) are counted in the bottom row.

A build script can write Vivado's netlist and the lines itself: **Read the
schematic from Vivado** leaves its Tcl in
`.blit/netlist/blit_netlist.tcl`; copy that into the project and add, after
`synth_design` or `route_design`:

```tcl
source blit_netlist.tcl
blit_netlist build/top.edf
```

## The Pins tab

![the Timing tab, and beside it the Pins tab: each port's pin, standard and bank, what is wrong with them, and the board's parts](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/fpga.png)

**Show the pins** lists the top module's ports in the Pins tab (the
design's top, where a simulation's testbench is what runs), a row for
each bit (`led[3]`), with what the project's constraint files set for it:
its pin, I/O standard, bank, drive and slew, and the line that set its pin.
The files are every `.xdc`, `.sdc`, `.pcf`, `.lpf`, `.pdc`, `.fdc`,
`.ldc`, `.cst` and `.qsf` under the working folder, read as their tabs have them when they
are open (but an IP core's own, beside its `.xci`, which name the core's
ports, not the design's): XDC and SDC as Tcl (`set_property PACKAGE_PIN`, `-dict`, a
pattern such as `{sw[*]}`, lines continued with `\`), nextpnr's `set_io`,
Lattice's `LOCATE COMP` and `IOBUF PORT`, Radiant's `ldc_set_location`
and `ldc_set_port`, Gowin's `IO_LOC` and `IO_PORT`, Quartus's
`set_location_assignment` and `IO_STANDARD`. A VHDL top's ports are the
same in any case, as its names are: `[get_ports RsRx]` is `rsrx`.

![the Inspector beside an FPGA design's top: its ports and the Basys 3 pins they are on](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/inspector.png)

Under the ports come the checks, which are in the Problems tab too: a name
the constraints use that no port of the top has, a port with no pin, a
port an XDC file gives a pin but no I/O standard (`write_bitstream` stops
at that, as `NSTD-1`), two ports on one pin, a pin the package does not
have or that is not a user I/O, and two I/O standards in one bank that
need different voltages. They are made again each time a constraint file
in the working folder is saved, whether the Pins tab is open or not.

### What the constraints cover

**Show what the constraints cover** (`\ h v >`) links each constraint to
the clocks and ports it names, in a diagram tab with two diagrams (`]`
goes to the other):

- **Clocks**: every clock the design's registers run on, found in the
  sources, and the constraint that says its speed. One that nothing
  constrains is red: a clock input with none, a clock divided by a
  register (it needs its own `create_generated_clock`), one made from an
  input with none. A clock from a PLL, a buffer or a gate follows the one
  it is made from. Dotted arrows are the constraints that say something
  else of a clock (`set_clock_groups`, `set_false_path`...).
- **Ports**: every port of the top, its pin, and the delays and
  exceptions on it. One with no pin is red, one with no timing amber.

`t` opens the tables beside it, "Not covered" first, each row's place a
link. Clocks with no constraint, and constraints that name a port or a
clock the design has not got, are in the Problems tab too. The constraint
the cursor is on, or the port or clock at the cursor in a source, is
chosen as it opens.

**Constrain a clock…** (`\ h v +`) gives one of those clocks its speed:
the one picked in Problems, chosen in the diagram or at the cursor, else
the only one, else one of a list. The line goes at the end of the file
that sets its pin (else the one that has the other clocks, else an
`.sdc`), as that kind of file has it: `create_clock` in an XDC or an SDC,
`FREQUENCY` in an LPF, `set_frequency` in a PCF. Its period is that of the
board's clock where the project says which board it is for and the clock is
on that pin; otherwise blit asks for it, in ns or as a frequency
(`48 MHz`). The file is left unsaved, to look at.
A clock a register divides wants a `create_generated_clock` in an XDC or
an SDC, and blit says so and writes nothing.

The formats are SDC, XDC, Lattice's LPF (`FREQUENCY`, `PERIOD`,
`INPUT_SETUP`, `CLOCK_TO_OUT`, `MAXDELAY`, `MULTICYCLE`, `BLOCK`) and PDC
(also `.fdc` and `.ldc`), nextpnr's `.pcf` (`set_frequency`), and pins
alone from `.cst` and `.qsf`. The files are those the project's build
script reads, else every one under the working folder. Tcl variables,
loops and `expr` are worked out; a constraint blit can't follow is marked
so. It is drawn again as a constraint file or a source is saved.

### Constraint files and the RTL

In a constraint file, the top's ports
complete first (with their direction and range), then, in an `.xdc` or
`.sdc` file, XDC's commands
(`set_property`, `create_clock`, `get_ports`...), properties
(`PACKAGE_PIN`, `IOSTANDARD`, `SLEW`...) and values (`LVCMOS33`...). The
hover (`K`, Cmd+I) on a port's name says its declaration as the source
writes it and where; `gd`, or **Go to the port's declaration in the RTL**
(`\ h v g`), goes there.

The part is the one the project names (in a Vivado project, a Tcl script,
a Makefile or a task). Its package is drawn under the checks: a BGA's
balls in their rows (A to Y, then AA, without I, O, Q, S, X and Z) and
columns, each a cell coloured by its bank: a port's initial where one is
assigned, a dot where a user I/O is free, `+` and `-` for power and
ground. A 7-series part's pins (Artix-7, Kintex-7, Zynq-7000,
Spartan-7) are fetched from prjxray-db (f4pga's, on GitHub) the first
time the part is shown, its own speed grade's or, where prjxray-db has
not got that one, another grade's of the same package (the pins are the
same), and kept in blit's cache (`parts/` in it): blit asks for nothing
after that. **Read the part's pins from Vivado** asks Vivado's Tcl
session (started if it is not running) for the package's pins and keeps
them in blit's cache, for any part.

| | |
|---|---|
| Enter | on a port: the line that set its pin; on a ball: the line that put a port there |
| `a` | on a port: choose it, and go to its ball (or the first); on a ball or a board's element: put a port there, the one chosen or one from a list |
| Enter | on a ball, with a port chosen: put the port there |
| `h` `j` `k` `l`, arrows | over the balls |
| a port's row dragged onto a ball or a board's element | put the port there |

### The board

Where the project is for [a board blit knows](#the-boards-blit-knows) (its
run configuration's openFPGALoader board, `basys3`, `icebreaker`,
`tangnano9k`...; else a constraint file named for one or with its name in
the comments at its top, or the first of those boards with its part),
the board is drawn above the package: a line for each group of its
elements (the LEDs and switches the leftmost first, as they sit on it;
the buttons; the 7-segment display's segments and digits; the USB-UART;
VGA; a Pmod port's pins), each a cell with a port's initial where one is
on its pin. The line under it says what the element at the cursor is
(`LD3 · V19 · led[3]`); Enter on one with a port chosen (`a`) puts the
port there, and Enter on one without goes to the line that put a port on
it. A port's row dragged with the mouse onto an element, or onto a ball
of the package, puts it there too.

Putting a port on a ball changes the line that set its pin (or adds one
at the end of the constraint file it is set in, else the first one) in
that file's tab, unsaved: one undo, and in the diff. The line under the
package says what the ball at the cursor is: its name, function, bank and
port.

## The boards blit knows

A new project's Board, the Pins tab's board, the Inspector and the pinout
cards, the Boards view and the loaders all read one table of boards:

| FPGAs | Boards |
|---|---|
| AMD Artix-7 | Basys 3, Nexys A7-100T, Nexys A7-50T, Nexys Video, Arty A7-35T, Arty A7-100T, Cmod A7-35T, Cmod A7-15T, Alchitry Au, Alchitry Au+, Mimas A7 |
| AMD Spartan-7 | Arty S7-50, Arty S7-25, Cmod S7 |
| AMD Zynq-7000 | Arty Z7-20, Arty Z7-10, Cora Z7-10, Cora Z7-07S, Zybo Z7-20, Zybo Z7-10, ZedBoard, PYNQ-Z2, PYNQ-Z1 |
| Lattice iCE40 | iCEBreaker, iCEBreaker Bitsy, iCEstick, iCE40-HX8K Breakout, iCE40 UltraPlus Breakout, TinyFPGA BX, Alhambra II, Go Board, Fomu, iCESugar, UPduino 3, pico-ice, Alchitry Cu |
| Lattice ECP5 | ULX3S-85F, ULX3S-45F, ULX3S-25F, ULX3S-12F, OrangeCrab r0.2 25F, OrangeCrab r0.2 85F, ECP5 Evaluation Board, ECPIX-5 85F, ECPIX-5 45F, Colorlight i5, iCESugar-pro, Icepi Zero |
| Gowin | Tang Nano 9K, Tang Nano 20K, Tang Nano 4K, Tang Nano 1K, Tang Nano, Tang Primer 20K |
| Intel | DE10-Lite, DE10-Nano, DE0-Nano, DE0-CV, DE1-SoC, DE2-115, Cyclone V GX Starter Kit, CYC1000, MAX1000 |

A Tang Primer 25K is recognised on its cable, with no project of its own. The
pins, clocks and parts are from the makers' own constraint files and from
[litex-boards](https://github.com/litex-hub/litex-boards) and
[amaranth-boards](https://github.com/amaranth-lang/amaranth-boards); the
names of the FPGAs on their cables and the loaders' from
[openFPGALoader](https://github.com/trabucayre/openFPGALoader). ([Which of
them were tried on the board itself](status.md).)

### A board of your own

`fpga-boards.txt`, beside `init.lua` in the settings folder
(`~/.config/blit`), adds boards to the table, in the same words. One of a
name that is there already takes its place. blit reads it as it starts, and
says which line it cannot read:

```
board My board
family ice40
part iCE40UP5K-SG48
file my_board
match myboard
pnr --up5k --package sg48
load {"tool": "openfpgaloader", "board": "ice40_generic", "sram": false}
usb 0403:6014 My board
clock 12 35
led ~ 39 40 41
btn ~ 10
uart 6 9
```

| Line | What it says |
|---|---|
| `board` | its name; a line `like NAME` after it starts from another board's lines |
| `family`, `part` | `xilinx7`, `ice40`, `ecp5`, `gowin` or `intel`; the part as its maker writes it |
| `file`, `match` | its constraint file's name; what other files and comments call it, in lower case, letters and digits alone |
| `pnr`, `pack` | nextpnr's options for the part, and the packer's |
| `load` | the run configuration's `flash` object ([Flashing the board](embedded.md#flashing-the-board)) |
| `note` | what to know before loading it, for the project's README |
| `clock` | its MHz and its pin (`hfosc`: an iCE40 UltraPlus's own oscillator) |
| `sw`, `led`, `btn`, `cross` | the switches, LEDs and buttons, bit 0 first (`cross`: centre, up, left, right, down) |
| `seg`, `dp`, `an` | a display whose digits share their segments: CA to CG, the point, each digit's, the right one first |
| `hex` | a digit with segments of its own, a line each, the right one first |
| `uart` | into the FPGA, then out of it |
| `vga_r`, `vga_g`, `vga_b`, `vga_sync` | bit 0 first; horizontal, then vertical |
| `pmod` | a Pmod port's name, and its pins 1 to 4 and 7 to 10 |
| `io` | the voltage of the lines after it (`18`, `25`, `33`) |
| `usb` | its USB ids, and words of its product string |
| `jtag` | the ids of a cable that other boards have too, and openFPGALoader's name for the FPGA on it |

A `~` before the pins says they are on, or pressed, at 0; `T8:18` is a pin at 1.8 V.

## Bitstream and firmware in one flash

When the FPGA's flash holds a bitstream with firmware behind it, **Show the
flash layout** (`\h=f`) draws both, and says when the bitstream has grown
over the firmware. It reads the offsets in a Makefile, a script, Vivado's
`write_cfgmem` or `run.json`: see [What the flash will
hold](embedded.md#what-the-flash-will-hold).

## A new program without place and route

A soft processor's program lives in the FPGA's block RAM, whose contents
are part of the bitstream. The vendor tools can change them there, in
seconds, with no synthesis, place or route. **Put the program in the
bitstream's block RAM and load it** (`\h#l`) builds the program, has the
tool that knows the design make a copy of the finished bitstream with the
program in it, and loads that as [Program the FPGA
(SRAM)](embedded.md#programming-an-fpga) does. `\h#f` writes the FPGA's
flash with it (asked first), and `\h#b` only makes the file. The copies
are in `.blit/bram/`; the build's own files are never changed.

| Tool | For | Takes | Makes |
|---|---|---|---|
| `icebram`, `icepack` | Lattice iCE40 (Project IceStorm) | nextpnr's `.asc` | `.bin` |
| `ecpbram`, `ecppack` | Lattice ECP5 (Project Trellis) | nextpnr's `.config` | `.bit` |
| `updatemem` | AMD 7 series and later (with Vivado, found beside it when it is not on the PATH) | the `.mmi` and the bitstream | `.bit` |

Everything comes from the run configuration's board. With one design and
one memory, its `elf` and flash tool are enough:

```json
"board": {
  "elf": "fw/build/fw.elf",
  "flash": "iceprog",
  "memory": { "build": "Firmware", "design": "build/top.asc", "placed": "rtl/seed.hex" }
}
```

```json
"board": {
  "elf": "fw/build/fw.elf",
  "flash": { "tool": "openfpgaloader", "board": "basys3" },
  "bitstream": "impl/top.bit",
  "memory": { "design": "impl/top.mmi", "instance": "soc/cpu" }
}
```

The `memory` object's members, each with what is taken without it:

- `program`: an ELF, or a memory file (`.mem`, `.hex`, `.coe`); else the
  board's `elf`. An ELF's bytes go where it loads them, in its own byte
  order; one that does not fit, or loads something elsewhere, is refused
  with the addresses.
- `build`: the task that builds the program alone; else what the
  configuration builds.
- `design`: what the tool takes (the table's third column); else the one
  named as the board's `bitstream`, else the newest.
- `placed`: the file the design was placed with; else the one file the
  sources' `$readmemh` reads. For `icebram` and `ecpbram`.
- `instance`: which memory of an `.mmi`; else its only one, or one chosen
  from a list.
- `base`: the address the memory's first word has for the program
  (`"0x80000000"`); else the one the `.mmi` says, else the program's.
- `width`: a word's bits; else the memory's own.
- `pack`: more options for the packer (`["--compress"]`).
- `tool`: `icebram`, `ecpbram` or `updatemem`; else the one the design's
  name says.

**For Lattice**, the tools find the memory by its contents, so the design
is placed once with random words, and that file is left as it is from
then on: **Write a memory file to place a design with…** (`\h#n`) writes
one (`bram.mem 32 2048`: its name, a word's bits, how many words). The
program goes in a file of its own. When the design no longer holds those
words, or parts of them are alike, blit says so and loads nothing.

**For Vivado**, the implementation writes the `.mmi` with
`write_mem_info -force impl/top.mmi`. It describes a memory made with an
XPM or a processor's (MicroBlaze). A processor's gets the ELF as it is,
another its words.

A folder on another machine uses that machine's files and tools.
(Tried with the real `icebram` and `ecpbram`: the bitstream is byte for
byte the one that placing with the program from the start gives. And with
Vivado 2026.2's `updatemem`: a MicroBlaze V's program, put in and loaded
into a Basys 3, ran. The Lattice ones were not tried on a board.)

## Memory files as rows

**Show the memory file as rows** (`\h#r`) shows a memory's text file (one
`$readmemh` or `$readmemb` reads, or a `.coe`) in a tab: each word with
its number, its address, its value, its bytes as text, and its
instruction. Gaps an `@` leaves are said, and so are `x` and `z` digits.
To make one (a sine, a test pattern, random words), see
[Generated tables and test data](code.md#generated-tables-and-test-data).

| Key | |
|---|---|
| `Enter` | change the word: digits of the file's own radix, or `0x…`; several words change those after it too, and those past the end are added |
| `u` | undo |
| `s` | save the file |
| `b` | the first word's address |
| `a` | the processor whose instructions to show |
| `f` | read the file as hex or as binary (blit goes by the digits) |

A change is made in the file's own text: its comments, addresses, layout
and letter case stay, and the file's tab shows it at once. The processor
and the first address are those of the board's program; with none, `a` and
`b` say them. The instructions come from the toolchain's own `objdump`
(else `llvm-objdump`), so every processor that has one works; with none
installed the tab says which it looked for and shows the words alone.

## The ILA tab

![the ILA tab: probes and triggers sent to Vivado, a capture taken and opened at its trigger](https://raw.githubusercontent.com/ESiegman/blit/gh-pages/shots/ila.png)

### Marking signals

**Mark the signal for debug** (`\ h v D`), with the
cursor on a signal's name, puts `(* mark_debug = "true" *)` before the
statement that declares it in the module around it (a port in the
module's header too); on one marked, it takes it off. The other names
that statement declares are marked with it, as Verilog has it, which is
said. **Set up an
ILA for the signals marked for debug…** (`\ h v L`) asks which clock the
ILA samples on (the top's clock input to begin with) and writes `ila.tcl`
in the working folder: after `synth_design` it makes an ILA (1024
samples deep, `u_ila_0`) of every net Vivado has marked, each signal a
probe with its bits in order, on that clock's net (`clk_IBUF_BUFG`, else
the first global buffer's). Where `build.tcl` has a `synth_design`, it
is made to `source ila.tcl` after it, and to `write_debug_probes` the
probes file beside the bitstream (`build/top.ltx`), in its tab, unsaved,
so the ILA tab finds both after the next build.

**Show the ILA** opens the ILA tab: an ILA (Vivado's Integrated Logic
Analyzer) in the FPGA on the board, through Vivado's
[Tcl session](#the-tcl-console) (started if none is running). It
connects to the hw_server (started by Vivado if none is running), opens
the first hardware target and its first FPGA, and gives it the project's
newest probes file (`.ltx`). The first line names the ILA, the FPGA, its
part and the ILA's status; the second the probes file and the bitstream
beside it (the `.bit` of the same name, else the newest).

Each probe is a row: its name, its bits, and its trigger condition as
the ILA has it: `any`, `== 0x40`, `!= 0b1x0x`, `< 12`, and for a one-bit
probe `rising`, `falling` or `either edge`; a probe for data only says
`data`. Left and Right (h and l) step the operator; Enter types the
value: `0x40`, `0b1x0x` (an x is any), `8'h4x`, or decimal digits. Under
the probes, Samples (the data depth), Windows, Trigger at (the trigger's
place in a window) and Wait (how many minutes to wait for the trigger),
Enter typing each. Each change is sent to Vivado as it is made
(`set_property TRIGGER_COMPARE_VALUE eq8'h40` on the probe, and the
ILA's `CONTROL.` properties), then read back: what the tab shows is what
the ILA has.

Vivado's hardware session has the cable to itself. Programming the FPGA
with another tool while the tab is open closes the session's target (and
the hw_server blit's session started), and connects again once the tool is
done. (While it waits for a trigger, Vivado lets go once the trigger has
come, or the wait's time is up.) A cable something else of blit's has
is said, and **R** connects once it is free
([Devices](embedded.md#one-owner-at-a-time)).

**r** arms the ILA and waits for the trigger (`run_hw_ila`, then
`wait_on_hw_ila`; the seconds waited are shown), **t** captures at once
(`-trigger_now`). The capture is written in Vivado's CSV form in the
`ila` folder of [the folder blit keeps for the project](install.md#where-blit-keeps-things) (`capture-001.csv`, the next number each
time) and opened in a [wave tab](hdl.md#waves), the cursor at the trigger; the
captures are listed under the form, newest first, each with when it was
made, Enter opening one.
**p** programs the FPGA with the bitstream (its configuration memory: a
power cycle brings back what the board's flash has), and **R** connects
and reads it all again. Vivado's errors are said on the line above the
captures. Whether an ILA can be built depends on your Vivado licence: with
a Basic licence, Vivado 2026.2 refuses
`create_debug_core` ("This license doesn't cover the create_debug_core"),
so the ILA that **Set up an ILA for the signals marked for debug…**'s
`ila.tcl` makes after synthesis fails at implementation. Check yours with
Vivado's licence manager before relying on it.

### One event after another

Some bugs need a story, not a condition: the third wrap, and then a write
to one address. **Trigger on one event after another…** (`\ h v S`)
keeps such triggers as sequences of states, each a text file in the
project's `.blit/triggers` (`wraps.trig`), tried on a capture or a
simulation before anything goes to the board. It lists the project's
sequences, and makes a new one.

The tab shows a sequence as rows: in a state, when something holds, what
is done and where it goes. The first row that holds is taken, once a
sample; where none does, it stays.

| Key | What it does |
|---|---|
| Enter | edits the row, as the file has it; on "otherwise", adds a row there |
| Left, Right (h, l) | steps where the row goes: stay, each state, trigger |
| `o`, `d` | adds a row under this one; deletes the row, or a state that has none |
| `J`, `K` | moves the row down or up |
| `n`, `e` | adds a state; renames this one, in the rows that go to it too |
| `u`, `U` | undoes; does it again |
| `t`, `c` | chooses what to try it on; the clock whose rising edges are its samples |
| `w`, `r` | writes it out for an analyser; arms one |

Each change is written to the file, which can be edited by hand as well
(the tab reads it again when it is opened, and never writes over a change
it has not read). Comments stay:

```
# The third wrap, and the count at 0x40 after it
state wraps
  if wrap rising && $n == 2 then goto after
  if wrap rising then count $n
state after
  if count == 0x40 then trigger
```

A condition compares signals (`==`, `!=`, `<`, `<=`, `>`, `>=`, with
values as the ILA tab takes them: `0x4x`, `0b1x0x`, decimal), asks for an
edge (`rising`, `falling`, `changes`), and compares counters (`$n`),
joined by `&&`, `||` and brackets. What is done, after `then`: `count $n`,
`reset $n`, and one of `goto STATE` (made if it is not there), `trigger`
and `stay`. The last row of a state may be `else` with no condition. A
state nothing leads to, or a sequence that never triggers, is said under
the rows.

**Tried on** is a capture of the ILA or of LiteScope, any wave tab, a
dump in the project, or another file (VCD, FST, or Vivado's CSV; the last
capture to begin with). The samples are the capture's own, or in a
simulation's dump the rising edges of the clock (the dump's one clock, or
the one `c` names), with the values just before each edge. The tab says
at which sample the sequence fires, how often it would again, what its
counters are, and when it came to each state; Enter on one of these goes
there in the waves.

Under that is each analyser, with what of it the sequence uses, or why it
cannot take it. What is written for it is run on the same samples too: if
that fires anywhere else, the line says where.

- **Vivado's ILA** gets a trigger state machine (`.tsm`: 16 states, 4
  counters of 16 bits). The ILA needs one: the IP's Advanced Trigger, or
  `set_property C_ADV_TRIGGER true [get_debug_cores u_ila_0]` in
  `ila.tcl`. `r` gives it to the ILA and captures as
  [the ILA tab](#the-ila-tab) does; that tab's own `r` goes back to the
  triggers on its probes. A probe can be compared in as many ways as it has
  comparators (the IP's Number of Comparators, 1 unless set): `== 3` in one
  state and `rising` in another are two. A sequence with more than the ILA
  has is not armed, and the tab says which signal.
- **LiteScope** (LiteX's open analyser) waits for up to 16 matches, one
  after another, with no counters and no way back, so blit writes each
  count as a match of its own. Some sequences do not fit, and the tab says
  why. `w` writes a Python script for litescope's driver, and `r` runs it:
  it needs `python3` with litex and litescope, the build's `analyzer.csv`
  and `csr.csv`, and a `litex_server` that has the board (at
  `localhost:1234`, or the
  [bus bridge](hdl.md#registers-on-the-bus)'s address). Its captures are
  kept in the `litescope` folder beside the ILA's.

`w` writes the file beside the sequence (`wraps.tsm`,
`wraps_litescope.py`) and opens it, to use with either tool by hand.
**Wait** is how many minutes an armed analyser waits.

### VIO

A design with a VIO (Virtual Input/Output) has its probes under
the ILA's settings in the same tab, a heading for each VIO: each probe's
name, bits, `in` or `out`, and its value in the probe's radix (`0xA`,
`0b1`, `12`). An input's value is read from the FPGA (`refresh_hw_vio`)
each time the tab reads the board; Enter on one reads them again. Enter
on a one-bit output flips it; on a wider one it asks for the value
(`0x40`, `0b0110`, `8'h40` or decimal), which is set in that radix
(`OUTPUT_VALUE_RADIX`, `OUTPUT_VALUE`) and committed (`commit_hw_vio`).
**Show the VIO probes** (`\hvv`) opens the tab with the cursor on them.
(Tried on a Basys 3 with Vivado 2026.2.)

### Block designs

A Vivado block design (`.bd`, the JSON Vivado has written since 2017)
previews in a [diagram tab](files.md#diagram-tabs) beside it, drawn by
blit and painted again as it is edited. **Show the block design…**
(`\hvu`) opens the one in front, else the project's (a list to choose
from when there are several). The diagram is a flowchart: each block
with its IP (`axi_gpio_0 · axi_gpio`; a hierarchy said so), the design's
own ports in round boxes, its interface connections (AXI, GPIO, DDR) as
thick arrows and its single nets to three pins or fewer as thin ones,
labelled with the pin; a block chosen says its IP and version. Its
tables (`t`): the blocks with their IP and version, the address map (each master's address space, what is in it,
its offset and range, by offset) and the nets to more pins (clocks and
resets), each with its driver and where it goes. An XML block design
(Vivado before 2017) is said to be one, to open in Vivado and save again.
(Tried on a design Vivado 2026.2 saved; the tests' own is written by hand in
its layout.)

## A system made from its blocks

Masters, slaves and their addresses in a text file, and from it the AXI
interconnect, a wrapper for each module, the module that holds them all and
a C header. The file is a [system of
blocks](files.md#a-canvas-for-systems-of-blocks) (`.blocks`), so it is drawn
and edited on the canvas too:

```blocks
system "Sensor node"
type bus = axil[32]

block cpu "Processor"
  external
  out m      bus

block timer "Timer"
  module timer_axil
  param  WIDTH 16
  regs   "timer.rdl"
  in  s_axi  bus at 0x4000_0000 4K
  out irq    bits

block ram "Memory"
  module axi_ram
  in  s_axi  axi4[32] at 0x8000_0000 64K

wire cpu.m -> timer.s_axi
wire cpu.m -> ram.s_axi
```

- `module NAME`: the block's module, any of the project's in Verilog,
  SystemVerilog or VHDL. With none said, it is the one named as the block is.
- `param NAME VALUE`: a parameter of it.
- `regs "FILE"`: its [register map](hdl.md#register-maps), for the header.
- `external`: the block is not in the system (a processor, a bridge to a
  host, a testbench): its ports are the system's own. Its bus's ID and
  address widths are `param ID_WIDTH 4` and `param ADDR_WIDTH 32`.
- Types: `axi4[32]` (or `axi`) is AXI4 with its bursts, `axil[32]` (or
  `axi4lite`, `axilite`) AXI4-Lite, `axis[32]` an AXI4-Stream, each with its
  data's bits; `clock` and `reset` are the system's `aclk` and `aresetn`, as
  are pins with the usual names (`clk`, `s_axi_aclk`, `rst_n`, `rst`); `bits`
  and `bits[8]` are plain signals. A bus's port is named by what its signals
  begin with: `s_axi` for `s_axi_awaddr`.
- A plain input or output that is wired to nothing is a port of the system.

**Generate the system's HDL from its blocks** (`\h@g`, or `G` on the canvas)
writes a folder beside the file, `node_hdl/` for `node.blocks`:

| | |
|---|---|
| `node.v` | The system, `node`, and a wrapper for each block's module: every one has the bus by the same names, with what it leaves out given and its reset the right way up |
| `node_axi.v` | The interconnect: a crossbar for each group of masters and slaves wired together, and AXI4 bursts made into single transfers for an AXI4-Lite slave |
| `node.h` | Each slave's address and size, and its registers' offsets, resets and fields |
| `node.f` | The file list: the project's sources the system needs, and these |

They are plain Verilog, with no vendor's parts in them. `verilator -F
node_hdl/node.f` simulates them (`iverilog -f node.f` from in the folder),
and Vivado, Yosys or any other synthesis tool builds them from the same
files. The `.blocks` file is the one to change: generating again writes only
the files that differ, "Undo the last change to files" takes it back, and a
file there that is not as blit wrote it is asked about first
([a name that is taken](editing.md#a-name-that-is-taken)).

**Nothing is written of a system that is wrong.** Each mistake is in the
Problems tab at its line: two slaves with the same addresses, a module that
is not in the project, a bus signal the module lacks, two data widths on one
interconnect, a slave its master's address bits do not reach, an input
nothing drives.

What the interconnect does:

- A master has one write and one read under way at a time. Masters at
  different slaves do not wait for each other; at the same slave they take
  turns.
- A master reaches the slaves it is wired to. Any other address is answered
  `DECERR`, and so the bus never hangs on it.
- Every bus of the system has the one clock, and the masters and slaves of
  one interconnect have the same data width.
- Beside an AXI4 master or slave, a slave has at least 4K, since a burst may
  not cross a multiple of that.
- An AXI4 slave needs bursts of 256 (`awlen` of 8 bits): AXI3's ports, of 16,
  are refused. IDs stay on the master's side, and a slave sees 0.

(Tested by simulating two systems in Icarus Verilog and Verilator, with
random traffic, and by synthesizing them with Yosys for AMD and Lattice
parts. Not tried in a real Vivado; the files also pass slang's strict check of
Verilog-2005.)

## Software from a hardware handoff

An FPGA design with a processor in it (a Zynq's Arm cores, a MicroBlaze, a
RISC-V core of LiteX's) needs a program, and the program needs to know the
hardware: which memories there are, where each peripheral's registers sit,
which interrupt is whose. The FPGA tools write all that in one file, the
hardware handoff, and blit makes a bare-metal project from it: a program
that builds, says hello on the design's own serial port and can be debugged
on the board.

| Handoff | Who writes it | What blit reads in it |
|---|---|---|
| `.xsa` (and Vivado's older `.hdf`) | Vivado, **File > Export > Export Hardware**, with the bitstream included | The design's `.hwh`: Zynq-7000 (Cortex-A9), Zynq UltraScale+ (Cortex-A53), MicroBlaze and MicroBlaze V; the bitstream; a Zynq's own setup |
| `csr.json` | LiteX, `--csr-json csr.json` | The SoC's memories, registers and interrupts, for VexRiscv, VexiiRiscv, NaxRiscv, PicoRV32, Ibex and its other RISC-V cores; the bitstream beside it, in `gateware/` |

**Show the hardware handoff** (`\h@s`) opens it as a page: each processor
with its clock, its memories, and its peripherals with their addresses,
interrupts and the driver blit has for each.

**Make software for a hardware handoff…** (`\h@n`) asks which handoff
(those under the open folder are listed), which processor when there are
several, and the folder to make (`software`). It writes:

- `src/main.c`, yours: it prints a line, blinks the LEDs and counts.
- `Makefile`, yours: `make` builds with the GCC for the processor
  (`arm-none-eabi-gcc`, `riscv64-unknown-elf-gcc`, `mb-gcc`, ... the first
  that is installed), `make COMPILER=clang` with clang and lld (which have no
  MicroBlaze).
- `memory.memmap`, yours: which section goes in which memory, the stack's
  and the heap's sizes, as a [memory map](embedded.md#a-memory-map-drawn) to
  draw and change. The linker script, `hw/soc.ld`, is written from it.
- `cable.cfg`, yours, where OpenOCD can reach the board: its JTAG cable.
- `hw/`, blit's: `platform.h` (every address, interrupt, clock and register
  field, by the design's own names), the startup code, the drivers for the
  peripherals the design has, `board.h` (what the board can do whatever is in
  it: `print`, `delay_ms`, `outputs`, `inputs`, `irq_on`), `wiring.h` (which
  peripheral each of those uses), `soc.svd` (the registers, for the debugger's
  Registers view) and the bitstream.

There are drivers for AXI UART Lite, AXI UART 16550, AXI GPIO, AXI Timer
and AXI interrupt controllers, a Zynq's UARTs, timers and interrupt
controller, and LiteX's UART, timer and interrupts. Any other peripheral has
its addresses and registers in `platform.h`, to use with `REG32(...)`.

The folder also gets a build task, and a run configuration for each way to
the board, in `.blit/tasks.json` and `.blit/run.json`:

| Run configuration | Programs the FPGA with | Debugs through |
|---|---|---|
| `software (hw_server)` | AMD's `xsdb`, which also sets a Zynq up | AMD's `hw_server` |
| `software (OpenOCD)` | openFPGALoader | OpenOCD; a Zynq is set up by gdb from Vivado's `ps7_init.tcl` |
| `software (QEMU)` | nothing: there is no board | QEMU, where it has the processor's board and the program uses nothing in the logic |

A LiteX SoC has the OpenOCD one, which needs a core built with a debug
module behind the FPGA's own JTAG (`--with-jtag-instruction` for VexiiRiscv
and NaxRiscv). For a core without one, `make load PORT=/dev/ttyUSB1` in the
folder sends the program over the serial port with `litex_term`.

**Program the FPGA, load the program and debug it** (`\h@d`) does it all:
the handoff read again if the design was built again, the program built, the
FPGA programmed, the processor set up, the program loaded and run to `main`.
It uses the run configuration chosen, or else the first whose tools are
installed; when none are, it names the one that is missing. F5 does the same
from the program's own files.

### When the hardware changes

**Update the software from its hardware handoff** (`\h@u`) reads the handoff
again. `hw/` is written anew, and your own files are left alone:

- In `memory.memmap` only what the hardware changed is changed: a device
  that moved, a memory that grew, a new one. The sizes and sections you set
  stay.
- A file of `hw/` that you changed is kept, and the new one is put beside it
  as `wiring.h.new`.
- Where your code still names something the hardware no longer has
  (`AXI_GPIO_BUTTONS_BASE`), that line is in the Problems tab.

What moved, came or went is said, with **Show** for the whole list, and
**Undo the last change to files** takes it all back but the bitstream.

A MicroBlaze V in a Basys 3 was tried for real, with the `.xsa` Vivado 2026.2
wrote and its `xsdb` and `hw_server`: the program built with AMD's
compiler, loaded and debugged. The rest was tried in QEMU and with stand-ins
for the programming tools: the Zynq and LiteX handoffs of the tests are
written by hand in the layout Vivado and LiteX write.

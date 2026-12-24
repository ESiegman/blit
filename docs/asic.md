# Chips (ASIC flows)

A design taken to a chip's layout by LibreLane (OpenLane 2's successor) or OpenROAD-flow-scripts: the flow run as a task, each stage's result in one tab, a failed stage opened at its cause, and the layout, its congestion and its timing paths in the views FPGA designs have.

**Out of the box**, with either program installed and an open process kit
(sky130, gf180, ihp-sg13g2, nangate45, asap7): a design's settings
file makes the flow a Build tab task, and its run is read as it goes. The
runs either program has already left in the project are read too, with
neither installed.

## Running a flow

A folder with one of these has the flow's tasks in the Build tab:

| Flow | Settings | What is run |
|---|---|---|
| LibreLane, OpenLane 2 | `config.json`, `config.yaml` or `config.tcl` with a `DESIGN_NAME` and `VERILOG_FILES` | `librelane config.yaml` (`openlane` where only that is installed) |
| OpenROAD-flow-scripts | `config.mk` with a `DESIGN_NAME` and a `PLATFORM` | `make --file=FLOW/Makefile DESIGN_CONFIG=./config.mk`, FLOW from `$FLOW_HOME`, else `~/OpenROAD-flow-scripts/flow`, with the tools built there (its `env.sh`) |

**ASIC flow** runs all of it, and is the Run button's; **ASIC flow, to
floorplan**, **to placement** and so on stop after that stage. A task of
your own that runs either program is read in the same way, such as one that
runs it in a container: what counts is that `librelane`, `openlane`, or
`make` with a `DESIGN_CONFIG=` is in its command. Where the program is
missing, the task says so, and names it.

On another machine (`ssh://`, a container), the flow runs there and its
files are read from there.

## The ASIC flow tab

**Show the ASIC flow** (`\hv.`) shows the newest run in the project: a line
for each stage, with its number, its tool, its time and what it measured
(cells, how full the chip is, slack, power, wire, violations). Only what a
stage changed is on its line. What is wrong is in the error colour. While
the flow runs, the tab follows it.

When a run fails while you are in its output or in the tab, the tab opens on
the stage that failed. Otherwise a notification says what failed, and its
**Show why** button goes to the cause.

| Key | |
|---|---|
| Enter, on the failed stage | go to the cause (below) |
| Enter, on another | open it: its log, layout, reports and every number it measured; Enter on a file opens the file |
| `f` | the stage's layout on [the floorplan](fpga.md#the-floorplan), else the last one before it |
| `c` | the same as routing congestion |
| `t` | the stage's timing paths in [the Timing tab](fpga.md#the-timing-tab), else those of the last stage timed before it |
| `o` | the stage's log |
| F8, Shift+F8 | the next stage with something wrong, the one before |
| `[` `]` | the run before this one, the one after |
| `gd` | the cause, from any line |
| `r` | read the run again |

## Why a stage failed

**Go to why the ASIC flow failed** (`\hv,`), or Enter on the failed stage,
opens the place to mend, which is often not in the stage that failed:

| What failed | What opens |
|---|---|
| Verilog (Verilator, yosys and slang say where) | the source, at the line and column |
| a module that isn't there | the line that uses it |
| a check that counts setup or hold violations | the paths that fail, worst first, from the stage that measured them |
| a design that does not fit (too dense, too narrow for its power grid) | the setting for it in the design's settings file |
| routing with no room left | the congestion, on the layout of that stage |
| another check (design rules, layout against schematic, slew, antennas) | the report with the violations |
| anything else | the stage's log, at the error's line |

## Layout, congestion and timing

The layout is the DEF file a stage writes, drawn as an FPGA's floorplan is,
with the same keys. Its cells are coloured by module. A flow that flattens
the design leaves no modules in the layout: there the module is that of the
register a cell feeds, by its name, and where the names say nothing the
cells are all the top's. Macros are drawn at their size.

Congestion is counted from the wires once they are drawn, and before that
from the global router's plan (its `.guide` file); the bottom row says
which it is. A stage of OpenROAD-flow-scripts often leaves only OpenROAD's
own database (`.odb`). blit asks OpenROAD for the layout in it (`openroad`
on the PATH, `$OPENROAD_EXE`, or the one built with the flow), and names
OpenROAD where it is missing. **Show the floorplan** (`\hvF`) shows the
last build's or run's own layout, a DEF file if there is one.

The Timing tab reads OpenSTA's `report_checks` as it reads Vivado's: from
the flow's runs, and from a report of your own in front. Of a flow with
several corners, setup's paths are the worst corner's, and hold's the worst
corner's for hold. `g f` draws a path on the layout of its own run, the last
one by the stage that was timed. A path's end is shown by the signal in the
sources that its register holds, with the cell's name after it.

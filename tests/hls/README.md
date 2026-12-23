`csynth.rpt` and `fir_cosim.rpt` are written by hand in the layout Vitis
HLS's synthesis and co-simulation reports have had since 2022 (the
"Performance & Resource Estimates" table, the co-simulation's latency and
interval table). They are not files saved by Vitis HLS; check the reader
against real ones when they are at hand.

`schedule/` has a run of each tool **Show the HLS schedule** reads, each
with the C or C++ it is of. Neither was made by its tool:

- `vitis/`: the unified flow's folders. The `.verbose.sched.rpt` files and
  `hls.log` are written by hand in the layout Vitis HLS's have.
- `bambu/`: the two graphs `bambu --print-dot` writes and the lines `-v4`
  prints, written by hand after the code that writes them in Bambu 2026.11
  (`Schedule::writeDot`, `OpVertexWriter`, `OpEdgeWriter`,
  `FSMInfo::writeDot`, `parametric_list_based::Exec`). The state machine's
  file is known by its first line, not its name.

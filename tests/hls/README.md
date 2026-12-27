`csynth.rpt` and `fir_cosim.rpt` are written by hand in the layout Vitis
HLS's synthesis and co-simulation reports have had since 2022 (the
"Performance & Resource Estimates" table, the co-simulation's latency and
interval table). A real synthesis report is in `schedule/vitis2026`.

`fir_cosim_2026.rpt` is what Vitis HLS 2026.2 itself wrote, its RTL run in
Vivado's simulator: no heading, and no interval of a function called once.

`schedule/` has a run of each tool **Show the HLS schedule** reads, each
with the C or C++ it is of. Only the last was made by its tool:

- `vitis/`: the unified flow's folders. The `.verbose.sched.rpt` files and
  `hls.log` are written by hand in the layout Vitis HLS's have.
- `bambu/`: the two graphs `bambu --print-dot` writes and the lines `-v4`
  prints, written by hand after the code that writes them in Bambu 2026.11
  (`Schedule::writeDot`, `OpVertexWriter`, `OpEdgeWriter`,
  `FSMInfo::writeDot`, `parametric_list_based::Exec`). The state machine's
  file is known by its first line, not its name.
- `vitis2026/`: what Vitis HLS 2026.2 itself wrote for `fir.cpp`, whose last
  loop asks its memory for more than its two ports can give. The log is its
  part on synthesis, the folder's path changed, and the schedules stop
  before their part on binding.

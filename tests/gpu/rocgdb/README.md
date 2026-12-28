rocgdb 10.1 (ROCm 10.1.0) on an RX 7900 XT (gfx1100, wave32), stopped in a
HIP kernel `vadd` launched as 4 blocks of 64 threads on n=200: its `info
threads` (7 of the 8 waves stopped there; the last never gets there), `info
dispatches`, `info agents`, `info queues`, as it printed them. info-lanes-partial.txt
is `info lanes` of the partial wave (3,0,0)/0 (lanes 8..31 inactive),
written out from its first and last lines; info-registers-vector.txt has
v0..v2 as printed and two made-up rows (v3, v4) in the same notation, for
`<repeats N times>` after other values. debug-agent-dump.txt is
rocr-debug-agent 2.2's --output of a kernel writing through a null pointer
(the first wave's block whole, the second's cut short).
debug-agent-running.txt is its answer to SIGQUIT while tests/gpu/real's
`hold` ran on the same card (its first line is about the processor's own
graphics; the second wave's block cut short).

hiperr.txt is the same rocgdb at `catch hiperr`, in tests/gpu/real's full.hip,
whose hipMalloc has failed for want of memory: a session for gdbsession.py.

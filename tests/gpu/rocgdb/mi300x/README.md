rocgdb 16.3 (ROCm 7.14's, beside ROCm 10.1's runtime) on an MI300X VF
(gfx942, wave64), on a DigitalOcean droplet on 2026-12-04: `k.hip`'s
`vadd` launched as 4096 blocks of 256 threads, stopped at k.hip:11.

- info-threads.txt: `info threads`, cut down from 9,727 waves to the
  program's threads, the first eight waves and the last sixteen.
- info-lanes.txt: `info lanes` after `lane 5`, all 64 active.
- info-registers-vector.txt: v0..v7 as printed (each a 64-lane array;
  `<repeats 64 times>` for one value in all).
- info-dispatches.txt, info-agents.txt, info-queues.txt: as printed.
- core-session.txt: rocgdb on a core file that its `gcore` saved of
  `fault.hip` (a kernel writing through 0x1000): its two waves stopped
  by SIGSEGV, `bt`, `info dispatches`.
- debug-agent-dump.txt: rocr-debug-agent's dump of the same fault
  (`HSA_TOOLS_LIB=/opt/rocm/core-7.14/lib/librocm-debug-agent.so.2`):
  each wave twice, with AGPRs and `exec` on the line after `pc`.

`p/x $exec` printed 0xffffffffffffffff and `p $exec` 18446744073709551615:
every lane on is all 64 bits.

session.txt puts these answers together for tests/gdbsession.py to play back
as a rocgdb: the lists are the files here; the thread list's few names, the
frame and the lane's number, which DAP asks for, are written out from them.

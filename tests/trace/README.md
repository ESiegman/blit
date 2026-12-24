Traces for the Trace tab's readers (src/editor/tracereaders.hpp):

- clang-time-trace.json: clang's -ftime-trace of a small file (Chrome
  trace JSON: X spans, M names).
- mi300x-rocprofv3.db.gz, mi300x-rocprofv3.pftrace: rocprofv3 1.4.1's
  `--hip-trace --kernel-trace --memory-copy-trace --marker-trace
  --output-format rocpd pftrace` of one run of a HIP program on an MI300X
  VF (gfx942), 2026-12-04: hipMalloc, two copies in (a ROCTx range "copy
  in"), 20 × vadd and scale (a range "compute"), a copy out. The database
  vacuumed and gzipped; the Perfetto trace as written (Perfetto v44). In
  the database a call and the dispatch or copy it made share stack_id,
  not corr_id; in the Perfetto trace, a flow id.
- strace-sh-ls-python.txt: strace 7.3's `-f -ttt -T -yy -s 64 -o` of
  `sh -c "ls /nonexist; python3 -c ...; sleep 0.1"` on Arch Linux,
  2026-12-21 (the home folder renamed): sh forks ls, which fails, then
  python3, which starts a thread (clone3 with CLONE_THREAD), then sleep;
  calls cut by another thread's and resumed, SIGCHLD, exits.
- uftrace/: uftrace 0.19's `record -a --srcline` of shop.c (beside it;
  `gcc -O0 -g -pg -pthread`) on Ubuntu 26.10, x86-64, 2026-12-24: two
  threads, arguments and return values, a wait (perf-cpu*.dat). The
  libraries' symbols, the machine's name and the argument rules of
  functions shop.c doesn't call are taken out; `uftrace replay -d` still
  reads it.

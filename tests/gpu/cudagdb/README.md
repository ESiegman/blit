What cuda-gdb 13.5 (CUDA 13.5, gdb 16.3) says, recorded on a machine with no
NVIDIA GPU: vadd.cubin is vadd.cu compiled by nvcc (`-g -G`, for an A100,
sm_80); mkcore.py writes a core dump of its kernel in CUDA's format
(cudacoredump.h), as if 3 blocks of 64 threads had stopped in it, lane 5 of
the first warp at a bad access; and record.py asks the real cuda-gdb about
that core what blit asks, through the Debug Adapter Protocol, and writes the
answers to session.txt (`info registers general`'s cut to the general
registers R0 on). So the words are cuda-gdb's own, and the numbers are the
ones mkcore.py put there: R3 is `i`, R6 is `s`.

    build-debug/blit_gpudebug_test --script > script.sh
    ./mkcore.py vadd.cubin vadd.core fault
    ./record.py script.sh PROGRAM vadd.core > session.txt

(PROGRAM: vadd.cu built whole, or any program with ".nvFatBinSegment" in it.)
tests/gdbsession.py plays it back as a cuda-gdb; where a real one is
installed, tests/drive/gpudap.py has blit read the core dump with it too.

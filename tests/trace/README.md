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

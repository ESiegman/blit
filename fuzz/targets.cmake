# The fuzz targets, for fuzz/CMakeLists.txt (the libFuzzer build) and for
# fuzz/replay.cmake (the main build's replay of the inputs that crashed one
# once): each includes this, builds blit_fuzz_common, and calls
# blit_fuzz_targets() with a blit_fuzzer() of its own.
#
# What more than one reader needs (from the top of the tree; with libfst and zlib).
set(blit_fuzz_common src/core/timeline.cpp src/core/wave.cpp src/core/waveila.cpp src/core/waveanalog.cpp src/core/wavewire.cpp src/core/wavefst.cpp
    src/core/missing.cpp)
# Each is fuzz/NAME.cpp with the sources its reader needs more than those,
# and OPENEXR for those that read through OpenEXRCore and zstd.
macro(blit_fuzz_targets)
  blit_fuzzer(vcd)
  blit_fuzzer(wavewire)
  blit_fuzzer(mat src/editor/matfile.cpp)
  blit_fuzzer(elf src/core/elf.cpp)
  blit_fuzzer(exr src/editor/texdata.cpp OPENEXR)
  blit_fuzzer(json src/base/json.cpp)
  blit_fuzzer(archive src/archive/archive.cpp OPENEXR)
  blit_fuzzer(markdown src/editor/markdown.cpp src/base/strutil.cpp)
  blit_fuzzer(xml src/editor/xmltree.cpp)
  blit_fuzzer(wire src/core/sample.cpp)
  blit_fuzzer(term src/core/term.cpp)
endmacro()

# The fuzz targets, for fuzz/CMakeLists.txt (the libFuzzer build) and for
# fuzz/replay.cmake (the main build's replay of the inputs that crashed one
# once): each includes this, builds blit_fuzz_common, and calls
# blit_fuzz_targets() with a blit_fuzzer() of its own.
#
# What more than one reader needs (from the top of the tree; with libfst and zlib).
set(blit_fuzz_common src/core/timeline.cpp src/core/wave.cpp src/core/waveila.cpp src/core/waveanalog.cpp src/core/wavewire.cpp src/core/wavefst.cpp
    src/core/missing.cpp)
# Each is fuzz/NAME.cpp with the sources its reader needs more than those,
# OPENEXR for those that read through OpenEXRCore and zstd, and PICTURES for
# those that read through picture.h (ImageIO, CoreGraphics and PDFKit on a
# Mac; libpng, libjpeg-turbo, giflib, libwebp and poppler's programs
# elsewhere), and AGENT for blit-agent's (src/agent: compiled as the agent
# is, BLIT_AGENT, with its fuzzer's entry, BLIT_AGENT_FUZZ, and SQLite).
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
  # (the firmware side's)
  blit_fuzzer(fwimage src/core/fwimage.cpp src/core/elf.cpp)
  blit_fuzzer(mcuboot src/editor/mcuboot.cpp src/sign/sign.cpp third_party/monocypher/monocypher.c third_party/slh-dsa/slh-dsa.c)
  blit_fuzzer(fsimage src/editor/fsimage.cpp src/base/shell.cpp)
  blit_fuzzer(kicad src/editor/kicad.cpp src/core/ioc.cpp)
  blit_fuzzer(ioc src/core/ioc.cpp)
  blit_fuzzer(can src/editor/can.cpp src/base/strutil.cpp)
  blit_fuzzer(ble src/editor/ble.cpp src/base/json.cpp)
  # (pictures, documents, dumps and what other programs send)
  blit_fuzzer(texture src/editor/texdata.cpp OPENEXR)
  blit_fuzzer(picture PICTURES)
  blit_fuzzer(pdf PICTURES)
  blit_fuzzer(fst)
  blit_fuzzer(agent AGENT src/agent/blit-agent.cpp src/core/buffer.cpp src/core/finder.cpp src/core/fuzzy.cpp src/core/jobqueue.cpp src/core/pty.cpp src/core/regex.cpp
    src/core/safewrite.cpp src/core/sample.cpp src/core/usb.cpp src/editor/pump.cpp src/editor/serial.cpp src/editor/table.cpp)
  blit_fuzzer(lsp src/lsp/lsp.cpp src/lsp/cxxmodules.cpp src/base/json.cpp src/base/process.cpp src/base/shell.cpp src/core/buffer.cpp src/core/editor.cpp src/core/finder.cpp src/core/remote.cpp src/core/matlab.cpp
    src/base/strutil.cpp src/core/safewrite.cpp src/core/vim.cpp src/core/regex.cpp src/core/fuzzy.cpp src/core/jobqueue.cpp src/core/netlog.cpp src/core/sample.cpp src/core/undo.cpp src/core/calc.cpp src/core/paste.cpp src/core/threads.cpp)
endmacro()

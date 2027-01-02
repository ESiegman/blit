# The fuzz targets, for fuzz/CMakeLists.txt (the libFuzzer build) and for
# fuzz/replay.cmake (the main build's replay of the inputs that crashed one
# once): each includes this, builds blit_fuzz_common, and calls
# blit_fuzz_targets() with a blit_fuzzer() of its own.
#
# blit-agent's fuzzer's sources beside its own: blit_agentcore's
# (src/agentcore/sources.txt), but for what blit_fuzz_common has; whole paths.
include(${CMAKE_CURRENT_LIST_DIR}/../src/agentcore/sources.cmake)
blit_agentcore_sources(blit_fuzz_agentcore)
list(FILTER blit_fuzz_agentcore EXCLUDE REGEX "/(timeline|wave|waveila|wavewire|wavefst)\\.cpp$")
# What more than one reader needs (from the top of the tree; with libfst and zlib).
set(blit_fuzz_common src/agentcore/timeline.cpp src/agentcore/wave.cpp src/agentcore/waveila.cpp src/core/waveanalog.cpp src/agentcore/wavewire.cpp src/agentcore/wavefst.cpp
    src/core/inflate.cpp src/core/missing.cpp src/core/npy.cpp src/base/amount.cpp src/base/entities.cpp src/base/escapes.cpp src/base/mdtext.cpp src/base/paths.cpp src/base/shell.cpp src/base/strutil.cpp src/base/uri.cpp)
# Each is fuzz/NAME.cpp with the sources its reader needs more than those,
# OPENEXR for those that read through OpenEXRCore and zstd, BCDEC for BC1 to BC7, MATH for those
# that read through MicroTeX, LEXBOR for those that read through lexbor, and PICTURES for
# those that read through picture.h (ImageIO, CoreGraphics and PDFKit on a
# Mac; libpng, libjpeg-turbo, giflib, libwebp and poppler's programs
# elsewhere), and AGENT for blit-agent's (src/agent, with its fuzzer's
# entry, BLIT_AGENT_FUZZ, SQLite and blit_fuzz_agentcore below).
macro(blit_fuzz_targets)
  blit_fuzzer(vcd)
  blit_fuzzer(wavewire)
  blit_fuzzer(mat src/editor/matfile.cpp)
  blit_fuzzer(arrow src/editor/arrowtable.cpp src/editor/arrayvalue.cpp src/agentcore/mapguard.cpp)
  blit_fuzzer(elf src/core/elf.cpp)
  blit_fuzzer(exr src/editor/texdata.cpp OPENEXR)
  blit_fuzzer(json src/base/json.cpp)
  blit_fuzzer(archive src/archive/archive.cpp OPENEXR)
  blit_fuzzer(nest src/archive/archive.cpp src/archive/nest.cpp src/archive/nestarchives.cpp src/archive/nestboot.cpp src/archive/nestext.cpp src/archive/nestfat.cpp src/archive/nestfdt.cpp src/archive/nestlittlefs.cpp src/archive/nestspiffs.cpp src/archive/nestsquashfs.cpp
    src/archive/nesttables.cpp src/archive/unpack.cpp src/archive/unpacklzma.cpp src/editor/checksum.cpp src/editor/storedcheck.cpp src/sign/sign.cpp third_party/monocypher/monocypher.c third_party/slh-dsa/slh-dsa.c OPENEXR)
  blit_fuzzer(markdown src/editor/markdown.cpp fuzz/nodiagram.cpp)
  blit_fuzzer(math src/editor/mathdraw.cpp src/editor/raster.cpp MATH)
  blit_fuzzer(notemd src/editor/notemd.cpp src/editor/notefolders.cpp src/editor/notecards.cpp src/editor/cardschedule.cpp src/editor/notetasks.cpp src/editor/noterepeat.cpp src/editor/notetemplate.cpp)
  blit_fuzzer(notequery src/editor/notequery.cpp src/editor/noteoutline.cpp src/editor/noteview.cpp src/editor/noteplan.cpp src/editor/noteprops.cpp src/editor/notetemplate.cpp src/editor/notefolders.cpp src/editor/notelinks.cpp src/editor/notefiles.cpp src/editor/notetasks.cpp src/editor/noterepeat.cpp src/editor/notemd.cpp
    src/editor/markdown.cpp src/editor/mdtable.cpp src/editor/aligntext.cpp src/editor/noteembed.cpp src/editor/noteoutput.cpp src/editor/noteblocks.cpp src/editor/sqltext.cpp fuzz/nodiagram.cpp)
  blit_fuzzer(notelive src/editor/notelive.cpp src/editor/noteoutput.cpp src/editor/noteblocks.cpp src/editor/sqltext.cpp src/editor/notetemplate.cpp src/editor/noteprops.cpp src/editor/notelists.cpp src/editor/notemd.cpp src/editor/markdown.cpp src/editor/mdtable.cpp src/editor/aligntext.cpp fuzz/nodiagram.cpp)
  blit_fuzzer(matlab src/editor/matlabcheck.cpp src/editor/matlabcode.cpp src/editor/matlabflow.cpp src/editor/matlabparfor.cpp src/editor/matlabshape.cpp)
  blit_fuzzer(xml src/editor/xmltree.cpp)
  blit_fuzzer(htmldoc src/editor/htmldoc.cpp LEXBOR)
  blit_fuzzer(sphinxinv src/editor/sphinxinv.cpp)
  blit_fuzzer(wire src/agentcore/sample.cpp)
  blit_fuzzer(term src/core/term.cpp)
  # (the firmware side's)
  blit_fuzzer(fwimage src/core/fwimage.cpp src/core/elf.cpp)
  blit_fuzzer(binfile src/editor/bindiff.cpp src/editor/binmoved.cpp src/editor/objcode.cpp src/editor/binfile.cpp src/editor/binelf.cpp src/editor/binmacho.cpp src/editor/binarchive.cpp src/editor/binimage.cpp src/editor/binnested.cpp src/editor/rawdisasm.cpp
    src/core/fwimage.cpp src/core/sizemap.cpp src/core/addrsrc.cpp src/core/dwarf.cpp src/core/rustname.cpp src/core/elf.cpp src/base/squarify.cpp
    src/archive/archive.cpp src/archive/nest.cpp src/archive/nestarchives.cpp src/archive/nestboot.cpp src/archive/nestext.cpp src/archive/nestfat.cpp src/archive/nestfdt.cpp src/archive/nestlittlefs.cpp src/archive/nestspiffs.cpp src/archive/nestsquashfs.cpp
    src/archive/nesttables.cpp src/archive/unpack.cpp src/archive/unpacklzma.cpp src/editor/checksum.cpp src/editor/storedcheck.cpp src/sign/sign.cpp third_party/monocypher/monocypher.c third_party/slh-dsa/slh-dsa.c OPENEXR)
  blit_fuzzer(mcuboot src/editor/mcuboot.cpp src/sign/sign.cpp third_party/monocypher/monocypher.c third_party/slh-dsa/slh-dsa.c)
  blit_fuzzer(fsimage src/editor/fsimage.cpp src/editor/espparts.cpp src/editor/esptools.cpp)
  blit_fuzzer(smp src/editor/smp.cpp src/editor/cbor.cpp src/editor/embcheck.cpp src/base/json.cpp)
  blit_fuzzer(flashwear src/editor/flashwear.cpp src/editor/flashwearlfs.cpp src/editor/flashwearesp.cpp src/editor/fsimage.cpp src/editor/espparts.cpp src/editor/esptools.cpp)
  blit_fuzzer(kicad src/editor/kicad.cpp src/editor/boardshapes.cpp src/core/ioc.cpp)
  blit_fuzzer(ioc src/core/ioc.cpp)
  blit_fuzzer(can src/editor/can.cpp src/editor/cankcd.cpp src/editor/j1939.cpp src/editor/xmltree.cpp)
  blit_fuzzer(packet src/editor/packet.cpp src/editor/packetrun.cpp src/editor/embcheck.cpp src/core/calc.cpp src/base/json.cpp)
  blit_fuzzer(messages src/editor/msgtree.cpp src/editor/msgcbor.cpp src/editor/msgpack.cpp src/editor/msgproto.cpp src/editor/protofile.cpp src/editor/ksyexpr.cpp src/editor/ksyfile.cpp src/editor/ksyread.cpp src/agentcore/encoding.cpp
    src/base/yaml.cpp src/base/json.cpp)
  blit_fuzzer(tfevents src/editor/tfevents.cpp src/base/csv.cpp)
  blit_fuzzer(ble src/editor/ble.cpp src/base/json.cpp)
  # (pictures, documents, dumps and what other programs send)
  blit_fuzzer(texture src/editor/texdata.cpp OPENEXR)
  blit_fuzzer(audio src/editor/audiofile.cpp)
  blit_fuzzer(graphics src/editor/gfxcapture.cpp src/editor/gfxframe.cpp src/editor/gfxpage.cpp src/editor/gfxpicture.cpp src/editor/gfxxml.cpp src/editor/texdata.cpp src/editor/xmltree.cpp src/archive/archive.cpp src/archive/unpack.cpp
    src/archive/unpacklzma.cpp src/core/sizemap.cpp src/core/addrsrc.cpp src/core/dwarf.cpp src/core/rustname.cpp src/core/elf.cpp src/base/squarify.cpp OPENEXR BCDEC)
  blit_fuzzer(rgp src/editor/rgpfile.cpp src/editor/sqtt.cpp src/editor/traceindex.cpp src/core/elf.cpp)
  blit_fuzzer(picture PICTURES)
  blit_fuzzer(pdf PICTURES)
  blit_fuzzer(fst)
  blit_fuzzer(agent AGENT src/agent/blit-agent.cpp)
  blit_fuzzer(lsp src/lsp/lsp.cpp src/lsp/cxxmodules.cpp src/core/snippet.cpp src/core/threadstart.cpp src/base/json.cpp src/base/process.cpp src/base/rpc.cpp src/agentcore/buffer.cpp src/core/editor.cpp src/agentcore/finder.cpp src/core/remote.cpp src/core/matlab.cpp
    src/agentcore/safewrite.cpp src/core/vim.cpp src/core/digraphs.cpp src/agentcore/regex.cpp src/agentcore/fuzzy.cpp src/agentcore/jobqueue.cpp src/agentcore/mapguard.cpp src/core/netlog.cpp src/agentcore/sample.cpp src/core/undo.cpp src/core/calc.cpp src/core/paste.cpp src/core/threads.cpp
    src/lsp/lspcells.cpp src/core/structedit.cpp src/core/codetext.cpp src/core/keymap.cpp src/core/hops.cpp src/core/treehost.cpp src/core/windowshost.cpp src/core/fsio.cpp src/agentcore/vfs.cpp src/base/sha256.cpp)
endmacro()

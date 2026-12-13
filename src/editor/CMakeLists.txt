# The editor's (blit's) files that are not App's: the engines, models and
# views its features (src/app) use, and the window's own (the renderer, its
# painters, the tabs' views): compiled into the editor (and a few, serial.*,
# pump.*, table.*, into the agent too: src/agent). Added to the target
# src/app makes; both folders are its include directories.
target_sources(blit PRIVATE
  archmodel.cpp
  arraycmp.cpp
  asm.cpp
  atspi.cpp
  benchres.cpp
  bitfields.cpp
  blockdesign.cpp
  boarddebug.cpp
  boards.cpp
  build.cpp
  builds.cpp
  buildsdk.cpp
  callorder.cpp
  can.cpp
  cdc.cpp
  chart.cpp
  classdiagram.cpp
  cmakeproj.cpp
  compute.cpp
  corereg.cpp
  coz.cpp
  crash.cpp
  cython.cpp
  dap.cpp
  datafile.cpp
  debugger.cpp
  diagram.cpp
  dired.cpp
  doclib.cpp
  docstub.cpp
  editorconfig.cpp
  embcheck.cpp
  energy.cpp
  engine.cpp
  espparts.cpp
  filelist.cpp
  flash.cpp
  flowchart.cpp
  folds.cpp
  formal.cpp
  forward.cpp
  fpgapareto.cpp
  fpgaresults.cpp
  fsimage.cpp
  fsm.cpp
  fwlibs.cpp
  gantt.cpp
  ghactions.cpp
  git.cpp
  gitpanel.cpp
  gpukit.cpp
  gpusample.cpp
  gpuwaves.cpp
  hdlblocks.cpp
  hdlexpr.cpp
  hdlindex.cpp
  hdlnet.cpp
  hdlpkg.cpp
  hdlyosys.cpp
  heaptrace.cpp
  hexdiff.cpp
  hipify.cpp
  hls.cpp
  htmldoc.cpp
  hungstacks.cpp
  ideserver.cpp
  ila.cpp
  imagetabs.cpp
  inspect.cpp
  install.cpp
  instance.cpp
  irqshare.cpp
  isa.cpp
  kernel.cpp
  kerneltable.cpp
  kicad.cpp
  lfs.cpp
  libfuzz.cpp
  libraries.cpp
  linktab.cpp
  lintwaive.cpp
  livewatch.cpp
  loginpath.cpp
  look.cpp
  loopback.cpp
  luaapi.cpp
  markdown.cpp
  matfile.cpp
  matlabdap.cpp
  matlabsession.cpp
  mcpstdio.cpp
  mcuboot.cpp
  memchart.cpp
  mindmap.cpp
  misra.cpp
  mltbx.cpp
  mlx.cpp
  mutation.cpp
  nbview.cpp
  netlist.cpp
  notebook.cpp
  notify.cpp
  omniprobe.cpp
  packs.cpp
  pathmap.cpp
  pdftabs.cpp
  pgo.cpp
  picturestore.cpp
  pie.cpp
  pins.cpp
  probes.cpp
  profread.cpp
  project.cpp
  projenv.cpp
  pump.cpp
  pyasync.cpp
  pyimportgraph.cpp
  pyimports.cpp
  rapl.cpp
  raster.cpp
  regextest.cpp
  remotefiles.cpp
  remotetable.cpp
  render.cpp
  report.cpp
  rtlfuzz.cpp
  rtt.cpp
  schematic.cpp
  scpi.cpp
  secboot.cpp
  secret.cpp
  secretscan.cpp
  sequence.cpp
  serial.cpp
  serialtab.cpp
  share.cpp
  shellint.cpp
  simprof.cpp
  simrun.cpp
  slurm.cpp
  slx.cpp
  snippet.cpp
  spell.cpp
  spice.cpp
  sql.cpp
  streamtab.cpp
  svconfig.cpp
  svcov.cpp
  svd.cpp
  svlog.cpp
  svreg.cpp
  svregress.cpp
  svuvm.cpp
  svxtrace.cpp
  syntaxdiff.cpp
  sysview.cpp
  table.cpp
  tabletabs.cpp
  tclsession.cpp
  termtabs.cpp
  testpick.cpp
  tests.cpp
  tex.cpp
  texdata.cpp
  tfevents.cpp
  timingpaths.cpp
  todos.cpp
  topdown.cpp
  tracecsv.cpp
  traceindex.cpp
  traceperfetto.cpp
  tracereaders.cpp
  tracerocpd.cpp
  traceview.cpp
  tree.cpp
  triton.cpp
  trust.cpp
  trustzone.cpp
  uipaint.cpp
  ulp.cpp
  usbdesc.cpp
  variants.cpp
  vhdlindex.cpp
  vivadomsgs.cpp
  vscode.cpp
  vulnscan.cpp
  wake.cpp
  watch.cpp
  wavecapture.cpp
  wavecompare.cpp
  wavedecode.cpp
  wavedrom.cpp
  waveflow.cpp
  wavetabs.cpp
  wavetile.cpp
  waveview.cpp
  wavevirtual.cpp
  websocket.cpp
  wokwi.cpp
  workset.cpp
  wrap.cpp
  xmltree.cpp
)
# (A serial port's speed when termios has no name for it, on Linux.)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  target_sources(blit PRIVATE serial_linux.cpp)
endif()
# (The properties below are the editor target's (TARGET_DIRECTORY), and
# the top folder's too, where blit_shared and the tests compile some of
# these files again.)
set_source_files_properties(wavetile.cpp DIRECTORY ${CMAKE_SOURCE_DIR} TARGET_DIRECTORY blit PROPERTIES COMPILE_OPTIONS "-ffp-contract=off;-fno-lto")
# The diagrams' pictures (raster.cpp, diagram.cpp and the kinds' files) are the
# same pixels on every system: no multiply and add fused into one, which
# rounds once where two steps round twice, and which one processor does
# where another does not. And kept out of link-time optimization, which on
# x86 (GCC 16) fuses them again across the files (Nov 2026: half the
# diagrams' pixels differed from a Mac's with BLIT_LTO on, none with it
# off). They are drawn on the preview's thread, never on a frame's path.
set_source_files_properties(raster.cpp diagram.cpp chart.cpp memchart.cpp flowchart.cpp classdiagram.cpp sequence.cpp pie.cpp gantt.cpp mindmap.cpp wavedrom.cpp
  DIRECTORY ${CMAKE_SOURCE_DIR} TARGET_DIRECTORY blit PROPERTIES COMPILE_OPTIONS "-ffp-contract=off;-fno-lto")

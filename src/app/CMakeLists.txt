# The editor (blit): App and its features. This folder has App itself
# (app.*), its features (app*.cpp: one file per feature, many of them
# classes of their own that reach the rest of blit through AppCore,
# appcore.hpp) and main.cpp; the editor's other files, the engines, models
# and views those features use, are in src/editor, which adds them to this
# target. Shaders are compiled offline by shaders/build.sh and the results
# are checked in under shaders/gen, so this needs no shader tools.
add_executable(blit
  app.cpp
  appactions.cpp
  appaccepted.cpp
  apparch.cpp
  apparchrules.cpp
  apparchive.cpp
  apparraycmp.cpp
  appartifacts.cpp
  appasm.cpp
  appaudio.cpp
  appautosave.cpp
  appbenchres.cpp
  appgraphics.cpp
  appbinary.cpp
  appbinearlier.cpp
  appbinabi.cpp
  appbinsize.cpp
  appbitfields.cpp
  appble.cpp
  appblitcrash.cpp
  appbigfile.cpp
  appblocks.cpp
  appbuild.cpp
  appbusregs.cpp
  appcheckpoint.cpp
  configpick.cpp
  appconcept.cpp
  appcosim.cpp
  appcallorder.cpp
  appcan.cpp
  appcanreplay.cpp
  appcapture.cpp
  appbram.cpp
  appexpand.cpp
  appflashlayout.cpp
  appchip.cpp
  appci.cpp
  appcite.cpp
  appclang.cpp
  appclip.cpp
  appbazel.cpp
  appcmake.cpp
  appactionrank.cpp
  appcmduse.cpp
  appcolumns.cpp
  appdatagen.cpp
  appfilter.cpp
  appcommands.cpp
  appcommands_code.cpp
  appcommands_debug.cpp
  appcommands_docs.cpp
  appcommands_edit.cpp
  appcommands_embedded.cpp
  appcommands_git.cpp
  appcommands_gpu.cpp
  appcommands_hdl.cpp
  appcommands_matlab.cpp
  appcommands_python.cpp
  appcommands_remote.cpp
  appcommands_tests.cpp
  appcompare.cpp
  appconfigsync.cpp
  appcontainer.cpp
  appcontainers.cpp
  appthrowaway.cpp
  appcore.cpp
  appcmdbench.cpp
  appcounters.cpp
  appcoz.cpp
  appcpp.cpp
  appcrash.cpp
  appcompdefs.cpp
  appcxxmodules.cpp
  appcxxlayout.cpp
  appcxxtools.cpp
  appcython.cpp
  appdebug.cpp
  appbundle.cpp
  appdebugdata.cpp
  appfarm.cpp
  appdebugview.cpp
  appdesktop.cpp
  appdesktopfeature.cpp
  appdevdocs.cpp
  appdiag.cpp
  appdoctor.cpp
  appdired.cpp
  appdevices.cpp
  appdeviceupdate.cpp
  appflashdump.cpp
  appflashwear.cpp
  appdiagramrun.cpp
  appdiagramview.cpp
  appsyscanvas.cpp
  appqueues.cpp
  appdiskuse.cpp
  appdoccomment.cpp
  appexits.cpp
  appexport.cpp
  appnotenotebook.cpp
  apppicturelink.cpp
  appsigsync.cpp
  appspeed.cpp
  appfilecompile.cpp
  appdatalayout.cpp
  appdocs.cpp
  appdocsearch.cpp
  appdocsets.cpp
  appedit.cpp
  appeditorconfig.cpp
  appemb.cpp
  appencoding.cpp
  appesp.cpp
  appfiletx.cpp
  appfind.cpp
  appfirmware.cpp
  appflash.cpp
  appfocus.cpp
  appforward.cpp
  appkept.cpp
  appkeptkernels.cpp
  appfloorplan.cpp
  appasicflow.cpp
  appnetlist.cpp
  appnetpad.cpp
  appfpgagen.cpp
  appfpgamsg.cpp
  appfpgakeep.cpp
  appfpgaresults.cpp
  appfpgause.cpp
  apppoweract.cpp
  appfsimage.cpp
  appfuzz.cpp
  apptestbench.cpp
  appfwimage.cpp
  appfwlibs.cpp
  appfx.cpp
  appghactions.cpp
  appgit.cpp
  appgitea.cpp
  forgeserver.cpp
  forgetab.cpp
  appgithub.cpp
  appgithunk.cpp
  appgitlab.cpp
  appgitabsorb.cpp
  appgitclone.cpp
  appgitremotes.cpp
  appgitmail.cpp
  appgitmore.cpp
  apprangediff.cpp
  appcomparerun.cpp
  appgpu.cpp
  appgpukit.cpp
  apphdl.cpp
  apphdlgen.cpp
  apphdlbits.cpp
  apphdlcdc.cpp
  apphdlcheck.cpp
  apphdlnet.cpp
  apphdlpkg.cpp
  apphdlvhdl.cpp
  apphdlwave.cpp
  appheapkept.cpp
  appheapmap.cpp
  appheaptrace.cpp
  apphex.cpp
  apphexdiff.cpp
  apphighlight.cpp
  apphistory.cpp
  apphls.cpp
  apphwscripts.cpp
  appila.cpp
  appimage.cpp
  appincludecost.cpp
  appinstall.cpp
  appinstance.cpp
  appioc.cpp
  appitrace.cpp
  appirqshare.cpp
  appir.cpp
  appirgraph.cpp
  appisa.cpp
  appkernelcheck.cpp
  apptriton.cpp
  appissues.cpp
  appjson.cpp
  appkconfig.cpp
  appkicad.cpp
  appkicadprobe.cpp
  appboardsim.cpp
  appdevicetree.cpp
  apphostlogic.cpp
  appsimcompare.cpp
  appleader.cpp
  applfs.cpp
  applibfuzz.cpp
  applibrary.cpp
  applintwaive.cpp
  applog.cpp
  applsp.cpp
  apprefactor.cpp
  apprefactorsteps.cpp
  appreference.cpp
  appsource.cpp
  applua.cpp
  appluaask.cpp
  appheadless.cpp
  appmachine.cpp
  appmarkdown.cpp
  appmessages.cpp
  appmatlab.cpp
  appmatlabcheck.cpp
  appmatlabcheckup.cpp
  appmatlabcode.cpp
  appmatlabjobs.cpp
  appmatlabui.cpp
  appmca.cpp
  appmcuboot.cpp
  appmex.cpp
  appminimap.cpp
  apphandoff.cpp
  appmemmap.cpp
  appmisra.cpp
  apprulecheck.cpp
  appcontracts.cpp
  appmlapp.cpp
  appmltbx.cpp
  appmutation.cpp
  appnav.cpp
  appnotebook.cpp
  appcodenotes.cpp
  appliterate.cpp
  appnotecards.cpp
  appnotehealth.cpp
  appnotefolders.cpp
  appnotelinks.cpp
  appnotelive.cpp
  appnotemove.cpp
  appnoteplan.cpp
  appnoteprops.cpp
  appnotequeries.cpp
  appnoteresults.cpp
  appnoterun.cpp
  appcellpins.cpp
  appcellinput.cpp
  appcellslider.cpp
  apprunbook.cpp
  appnoteshere.cpp
  appreqtrace.cpp
  appnotes.cpp
  appnotetable.cpp
  appnotetableview.cpp
  appnotetasks.cpp
  appkanban.cpp
  appnumber.cpp
  appfloats.cpp
  apptransform.cpp
  appcolour.cpp
  appsymbols.cpp
  appgpucheck.cpp
  appgpurace.cpp
  appomniprobe.cpp
  apppacks.cpp
  apppanel.cpp
  apppasses.cpp
  apppdf.cpp
  apppeek.cpp appdrawer.cpp apppreview.cpp
  appperfhud.cpp
  apppipe.cpp
  apppipeline.cpp
  apppgo.cpp
  apppinlist.cpp
  apppins.cpp
  apppio.cpp
  appaxicompose.cpp
  appregagree.cpp
  appregs.cpp
  appplots.cpp
  appplugin.cpp
  appsetups.cpp
  apppower.cpp
  appscriptdocs.cpp
  appscriptmarks.cpp
  appppk2.cpp
  apppr.cpp
  appmpi.cpp
  appmpimap.cpp
  appmpivalues.cpp
  appprecision.cpp
  appstepcheck.cpp
  appprobe.cpp
  appprofile.cpp
  appprofiles.cpp
  appproj.cpp
  appprojfiles.cpp
  appprojmatlab.cpp
  appprojects.cpp
  appprov.cpp
  appruns.cpp
  apppyasync.cpp
  apppyconsole.cpp
  apppyenv.cpp
  apppyimports.cpp
  appregexengines.cpp
  apppython.cpp
  apppytools.cpp
  appqemu.cpp
  appremote.cpp
  appremotemore.cpp
  appreport.cpp
  appresults.cpp
  apprevision.cpp
  appright.cpp
  apprtos.cpp
  appstreamhealth.cpp
  apprtt.cpp
  appschematic.cpp
  appscpi.cpp
  apposcilloscope.cpp
  apprails.cpp
  apprecovery.cpp
  appscratch.cpp
  appbookmarks.cpp
  appmacros.cpp
  appscratchpad.cpp
  appscriptdebug.cpp
  appcelldebug.cpp
  appsecboot.cpp
  appsecrets.cpp
  secretlook.cpp
  toolreport.cpp
  appserial.cpp
  plotcsv.cpp
  consoletab.cpp
  appsession.cpp
  appsettings.cpp
  appshader.cpp
  appshape.cpp
  appshare.cpp
  appsim.cpp
  appsimdebug.cpp
  appslurm.cpp
  appslx.cpp
  appsnippet.cpp
  appslowbuild.cpp
  appspack.cpp
  appspec.cpp
  appspecrun.cpp
  appspell.cpp
  appspice.cpp
  appsplit.cpp
  applayout.cpp
  appsql.cpp
  appstack.cpp
  appstart.cpp
  appstatus.cpp
  appstudio.cpp
  appchrome.cpp
  appsv.cpp
  appsvcov.cpp
  appsvmatrix.cpp
  appsyntaxdiff.cpp
  appsysview.cpp
  apppcap.cpp
  apptable.cpp
  apptabs.cpp
  apptargets.cpp
  apptcl.cpp
  appterm.cpp
  apptimebus.cpp
  appterms.cpp
  appfindfile.cpp
  appvimfeature.cpp
  apptest.cpp
  apptestchecks.cpp
  apptestgolden.cpp
  apptesthw.cpp
  apptestprops.cpp
  appteststress.cpp
  apptex.cpp
  apptiming.cpp
  apptodos.cpp
  apptrace.cpp
  appsystrace.cpp
  apptrig.cpp
  appcustominsn.cpp
  apprvplay.cpp
  appirqlatency.cpp
  appdesigngraph.cpp
  apppackets.cpp appbustiming.cpp appclocks.cpp apppinouts.cpp
  apptrustzone.cpp
  appulp.cpp
  appundo.cpp
  appupdate.cpp
  appusbdesc.cpp
  appvalidusage.cpp
  appvariant.cpp
  appvim.cpp
  appvulns.cpp
  appwave.cpp
  appwavesave.cpp
  appwavescript.cpp
  appwindows.cpp
  appwokwi.cpp
  appworkbench.cpp
  appworkset.cpp
  appworkspaces.cpp
  appwrap.cpp
  wavefollow.cpp
  windowmake.cpp
  appzoom.cpp
  main.cpp
)
# The editor's benchmark and screenshot modes.
# and compared (appbenchres.cpp), what a soak test measures (appsoak.cpp).
if(BLIT_DEV)
  target_sources(blit PRIVATE
    appbench.cpp
    appdrive.cpp
    appmanual.cpp
    appsoak.cpp
    appuiinspect.cpp
  )
endif()
target_include_directories(blit PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src/editor)
# (Screen readers: AT-SPI on Linux, src/editor/atspi.cpp, opens libdbus as
# blit starts, not linked.)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  target_link_libraries(blit PRIVATE ${CMAKE_DL_LIBS})
endif()
# Each file blit embeds (#embed) also as a list of bytes in the build's
# embed/ folder, for a compiler without #embed (src/core/compat.hpp): clang
# before 19, as clangd and clang-tidy on an older system are.
set(BLIT_EMBEDDED src/app/hipstub/hip/hip_runtime.h src/editor/shell/zshenv.zsh src/editor/shell/bash.bash src/editor/shell/blit.fish
    src/editor/softproj/Makefile src/editor/softproj/board.c src/editor/softproj/board.h src/editor/softproj/cable.cfg src/editor/softproj/compiler.c
    src/editor/softproj/drivers/arm_gic.h src/editor/softproj/drivers/arm_global_timer.h src/editor/softproj/drivers/arm_system_counter.h
    src/editor/softproj/drivers/axi_gpio.h src/editor/softproj/drivers/axi_intc.h src/editor/softproj/drivers/axi_timer.h
    src/editor/softproj/drivers/axi_uart16550.h src/editor/softproj/drivers/axi_uartlite.h src/editor/softproj/drivers/cadence_uart.h
    src/editor/softproj/drivers/litex_timer.h src/editor/softproj/drivers/litex_uart.h src/editor/softproj/drivers/litex_vexriscv_irq.h
    src/editor/softproj/drivers/riscv_cycles.h src/editor/softproj/main.c src/editor/softproj/openocd.cfg src/editor/softproj/program.tcl
    src/editor/softproj/start/armv7a.S src/editor/softproj/start/armv8a.S src/editor/softproj/start/microblaze.S src/editor/softproj/start/riscv.S
    src/editor/axi/crossbar.v src/editor/axi/lite.v
    src/editor/boardsim/blit_board.cs
    src/editor/cells/blit_cellhost.c src/editor/cells/blit_cellshow.h src/editor/cells/blit_cellshow.hpp src/editor/cells/blit_lua_cells.lua
    src/editor/checkpoint/blit_checkpoint.sv src/editor/checkpoint/blit_checkpoint.h src/editor/checkpoint/blit_checkpoint_vpi.c src/editor/checkpoint/blit_checkpoint_main.cpp src/editor/stepcheck/blit_steps.c
    src/editor/clocks/xilinx.json src/editor/clocks/lattice.json src/editor/clocks/stm32.json src/editor/clocks/others.json
    src/editor/cosim/blit_cosim.h src/editor/cosim/blit_cosim.c src/editor/cosim/blit_cosim_arm64.h src/editor/cosim/blit_cosim_sim.c src/editor/cosim/blit_cosim.sv src/editor/simdbg/blit_simdbg.c src/editor/mpirun/blit_mpiwait.c
    src/editor/cosim/blit_cosim.h src/editor/cosim/blit_cosim.c src/editor/cosim/blit_cosim_arm64.h src/editor/cosim/blit_cosim_sim.c src/editor/cosim/blit_cosim.sv src/editor/simdbg/blit_simdbg.c src/editor/pyrun/blit_pyrun.py
    src/editor/gpurace/blit_gpurace.cpp src/editor/gpurace/blit_gpurace_calls.inc src/editor/gpurace/blit_gpurace_code.hpp src/editor/gpurace/blit_gpurace_cc.sh src/editor/gpurace/blit_gpurace_run.sh
    src/editor/hostlogic/blit_wire.h src/editor/hostlogic/blit_host.h src/editor/hostlogic/blit_host.c src/editor/hostlogic/blit_board.h src/editor/hostlogic/blit_board.c
    src/editor/pinouts/connectors.json src/editor/pinouts/boards.json
    shaders/gen/grid.vert.spv shaders/gen/grid.frag.spv shaders/gen/grid_fx.frag.spv shaders/gen/grid_dim.frag.spv
    shaders/gen/popup.frag.spv shaders/gen/popup_fx.frag.spv shaders/gen/image.frag.spv)
set(BLIT_EMBED_LISTS)
foreach(f ${BLIT_EMBEDDED})
  get_filename_component(n ${f} NAME)
  # (Text, for an array of char, but for the shaders.)
  set(chars 1)
  if(f MATCHES "[.]spv$")
    set(chars 0)
  endif()
  add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/embed/${n}.inc
    COMMAND ${CMAKE_COMMAND} -DIN=${CMAKE_SOURCE_DIR}/${f} -DOUT=${CMAKE_BINARY_DIR}/embed/${n}.inc -DCHARS=${chars} -P ${CMAKE_SOURCE_DIR}/cmake/embed.cmake
    DEPENDS ${CMAKE_SOURCE_DIR}/${f} ${CMAKE_SOURCE_DIR}/cmake/embed.cmake VERBATIM)
  list(APPEND BLIT_EMBED_LISTS ${CMAKE_BINARY_DIR}/embed/${n}.inc)
endforeach()
add_custom_target(blit_embed_lists DEPENDS ${BLIT_EMBED_LISTS})
add_dependencies(blit blit_embed_lists)
target_include_directories(blit PRIVATE ${CMAKE_BINARY_DIR})
target_include_directories(blit SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/third_party/openexr/external/zstd/lib)  # (chunkcodec.cpp: the zstd blit_openexr carries)
target_link_libraries(blit PRIVATE blit_view blit_syntax blit_lsp blit_gpu blit_sign blit_sqlite blit_lexbor blit_microtex blit_openexr blit_archive blit_bcdec blit_lua SDL3::SDL3)
# Spelling on Linux: Hunspell (blit_hunspell) and its en_US dictionary.
if(NOT APPLE)
  target_link_libraries(blit PRIVATE blit_hunspell)
endif()

blit_static_runtime(blit)

target_compile_definitions(blit PRIVATE BLIT_DEV=$<BOOL:${BLIT_DEV}>)
# The version blit says it is, which updates compare with the latest
# release's (the release builds pass the tag's: -DBLIT_VERSION=1.2.3).
if(NOT BLIT_VERSION)
  set(BLIT_VERSION "${PROJECT_VERSION}")
endif()
set_source_files_properties(appupdate.cpp PROPERTIES COMPILE_DEFINITIONS "BLIT_VERSION=\"${BLIT_VERSION}\"")
# blit's manual (docs/*.md), which Open the manual, Show the keys and :help
# open: put beside the program (share/blit/manual; blit.app's
# Resources/manual); a Debug build reads the sources' own.
if(BLIT_DEV)
  set_source_files_properties(appuiinspect.cpp PROPERTIES COMPILE_DEFINITIONS "BLIT_SOURCE_ROOT=\"${CMAKE_SOURCE_DIR}\"")  # (whose lines it opens)
  set_property(SOURCE appupdate.cpp APPEND PROPERTY COMPILE_DEFINITIONS "BLIT_SOURCE_DOCS=\"${CMAKE_SOURCE_DIR}/docs\"")
endif()
include(${CMAKE_SOURCE_DIR}/cmake/packaging.cmake)

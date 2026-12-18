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
  apparch.cpp
  apparchive.cpp
  apparraycmp.cpp
  appasm.cpp
  appbenchres.cpp
  appbitfields.cpp
  appble.cpp
  appblitcrash.cpp
  appblocks.cpp
  appbuild.cpp
  appcallorder.cpp
  appcan.cpp
  appcapture.cpp
  appci.cpp
  appclang.cpp
  appclip.cpp
  appcmake.cpp
  appcommands.cpp
  appcompare.cpp
  appcontainer.cpp
  appcontainers.cpp
  appcore.cpp
  appcoz.cpp
  appcpp.cpp
  appcrash.cpp
  appcxxmodules.cpp
  appcxxtools.cpp
  appcython.cpp
  appdebug.cpp
  appdebugview.cpp
  appdesktop.cpp
  appdesktopfeature.cpp
  appdevdocs.cpp
  appdiag.cpp
  appdired.cpp
  appdoccomment.cpp
  appdocs.cpp
  appdocsets.cpp
  appedit.cpp
  appeditorconfig.cpp
  appemb.cpp
  appencoding.cpp
  appesp.cpp
  appfind.cpp
  appfirmware.cpp
  appflash.cpp
  appfocus.cpp
  appforward.cpp
  appfpgagen.cpp
  appfpgamsg.cpp
  appfpgaresults.cpp
  appfsimage.cpp
  appfuzz.cpp
  appfwimage.cpp
  appfwlibs.cpp
  appfx.cpp
  appghactions.cpp
  appgit.cpp
  appgitlab.cpp
  appgitmore.cpp
  appgpu.cpp
  appgpukit.cpp
  apphdl.cpp
  apphdlcheck.cpp
  apphdlnet.cpp
  apphdlpkg.cpp
  apphdlvhdl.cpp
  apphdlwave.cpp
  appheaptrace.cpp
  apphex.cpp
  apphexdiff.cpp
  apphistory.cpp
  apphls.cpp
  appide.cpp
  appila.cpp
  appimage.cpp
  appinstall.cpp
  appinstance.cpp
  appioc.cpp
  appirqshare.cpp
  appisa.cpp
  appissues.cpp
  appjson.cpp
  appkconfig.cpp
  appkicad.cpp
  appleader.cpp
  applfs.cpp
  applibfuzz.cpp
  applibrary.cpp
  applintwaive.cpp
  applog.cpp
  applsp.cpp
  appsource.cpp
  applua.cpp
  appmachine.cpp
  appmarkdown.cpp
  appmatlab.cpp
  appmatlabui.cpp
  appmca.cpp
  appmcuboot.cpp
  appmex.cpp
  appminimap.cpp
  appmisra.cpp
  appmltbx.cpp
  appmutation.cpp
  appnav.cpp
  appnotebook.cpp
  appnumber.cpp
  appomniprobe.cpp
  apppacks.cpp
  apppanel.cpp
  apppdf.cpp
  apppeek.cpp
  apppgo.cpp
  apppins.cpp
  apppio.cpp
  appplots.cpp
  appplugin.cpp
  appppk2.cpp
  apppr.cpp
  appprobe.cpp
  appprofile.cpp
  appproj.cpp
  appprojects.cpp
  appprov.cpp
  apppyasync.cpp
  apppyconsole.cpp
  apppyimports.cpp
  apppython.cpp
  apppytools.cpp
  appqemu.cpp
  appremote.cpp
  appremotemore.cpp
  appreport.cpp
  appresults.cpp
  appright.cpp
  apprtos.cpp
  apprtt.cpp
  appschematic.cpp
  appscpi.cpp
  appscratch.cpp
  appsecboot.cpp
  appsecrets.cpp
  appserial.cpp
  appsession.cpp
  appsettings.cpp
  appshape.cpp
  appshare.cpp
  appsim.cpp
  appsize.cpp
  appslurm.cpp
  appslx.cpp
  appsnippet.cpp
  appspell.cpp
  appspice.cpp
  appsplit.cpp
  appsql.cpp
  appstack.cpp
  appstart.cpp
  appstatus.cpp
  appstudio.cpp
  appchrome.cpp
  appsv.cpp
  appsyntaxdiff.cpp
  appsysview.cpp
  apptable.cpp
  apptabs.cpp
  apptargets.cpp
  apptcl.cpp
  appterm.cpp
  appterms.cpp
  appfindfile.cpp
  appvimfeature.cpp
  apptest.cpp
  apptex.cpp
  apptiming.cpp
  apptodos.cpp
  apptrace.cpp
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
  appwindows.cpp
  appwokwi.cpp
  appworkbench.cpp
  appworkset.cpp
  appwrap.cpp
  appzoom.cpp
  main.cpp
)
# The editor's benchmark and screenshot modes.
if(BLIT_DEV)
  target_sources(blit PRIVATE
    appbench.cpp
    appdrive.cpp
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
set(BLIT_EMBEDDED init.example.lua src/app/hipstub/hip/hip_runtime.h src/editor/shell/zshenv.zsh src/editor/shell/bash.bash src/editor/shell/blit.fish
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
target_link_libraries(blit PRIVATE blit_view blit_syntax blit_lsp blit_gpu blit_sign blit_sqlite blit_lexbor blit_openexr blit_archive blit_lua SDL3::SDL3)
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
  set_property(SOURCE appupdate.cpp APPEND PROPERTY COMPILE_DEFINITIONS "BLIT_SOURCE_DOCS=\"${CMAKE_SOURCE_DIR}/docs\"")
endif()
# blit.app, beside the program, in a Release build: the Dock, Spotlight,
# "Open With" for text, pictures, PDFs and folders (res/Info.plist.in), the
# icon (res/icon.py), the license with the libraries' notices, and the
# installer (Resources/install.sh, which `blit --uninstall` runs). Signed for this machine only (ad hoc). Put it in
# Applications with `cmake --install build --prefix /Applications`, or drag
# it there.
if(APPLE AND NOT BLIT_DEV)
  set(BLIT_APP ${CMAKE_BINARY_DIR}/blit.app)
  configure_file(${CMAKE_SOURCE_DIR}/res/Info.plist.in ${CMAKE_BINARY_DIR}/Info.plist @ONLY)
  add_custom_command(TARGET blit POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory ${BLIT_APP}/Contents/MacOS ${BLIT_APP}/Contents/Resources
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_BINARY_DIR}/Info.plist ${BLIT_APP}/Contents/Info.plist
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_SOURCE_DIR}/res/blit.icns ${BLIT_APP}/Contents/Resources/blit.icns
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_SOURCE_DIR}/LICENSE ${CMAKE_SOURCE_DIR}/NOTICE ${CMAKE_SOURCE_DIR}/THIRD_PARTY_NOTICES.md ${BLIT_APP}/Contents/Resources
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_SOURCE_DIR}/packaging/install.sh ${BLIT_APP}/Contents/Resources/install.sh
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/docs ${BLIT_APP}/Contents/Resources/manual
    COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:blit> ${BLIT_APP}/Contents/MacOS/blit
    COMMAND codesign --force --sign - ${BLIT_APP}
    COMMENT "blit.app"
    VERBATIM)
  install(DIRECTORY ${BLIT_APP} DESTINATION . USE_SOURCE_PERMISSIONS)
endif()
# Elsewhere, what a package puts in place: the program, its entry in the
# desktop's list of applications (res/blit.desktop), its icon, the
# license with the libraries' notices (share/doc/blit), and the installer
# (share/blit/install.sh), which is what `blit --uninstall` runs.
if(NOT APPLE AND NOT BLIT_DEV)
  include(GNUInstallDirs)
  install(TARGETS blit RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  install(FILES ${CMAKE_SOURCE_DIR}/res/blit.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
  foreach(size 256 512)
    install(FILES ${CMAKE_SOURCE_DIR}/res/blit-${size}.png DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/${size}x${size}/apps RENAME blit.png)
  endforeach()
  install(FILES ${CMAKE_SOURCE_DIR}/LICENSE ${CMAKE_SOURCE_DIR}/NOTICE ${CMAKE_SOURCE_DIR}/THIRD_PARTY_NOTICES.md DESTINATION ${CMAKE_INSTALL_DOCDIR})
  install(FILES ${CMAKE_SOURCE_DIR}/third_party/hunspell/dictionaries/en_US.aff ${CMAKE_SOURCE_DIR}/third_party/hunspell/dictionaries/en_US.dic
          DESTINATION ${CMAKE_INSTALL_DATADIR}/blit/hunspell)
  install(PROGRAMS ${CMAKE_SOURCE_DIR}/packaging/install.sh DESTINATION ${CMAKE_INSTALL_DATADIR}/blit)
  install(DIRECTORY ${CMAKE_SOURCE_DIR}/docs/ DESTINATION ${CMAKE_INSTALL_DATADIR}/blit/manual)
endif()

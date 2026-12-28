# Packaging: blit.app on a Mac, what `cmake --install` puts in place
# elsewhere (included by src/app/CMakeLists.txt after the blit target is
# made, since a POST_BUILD step must be added in the target's own folder).
# blit.app, in a Release build: the Dock, Spotlight, "Open With" for text,
# pictures, PDFs and folders (res/Info.plist.in), the icon (res/icon.py), the
# license with the libraries' notices, and the installer (Resources/install.sh,
# which `blit --uninstall` runs). Signed for this machine only (ad hoc). Put it
# in Applications with `cmake --install build --prefix /Applications`, or drag
# it there.
#
# It is made in build/app.noindex, a folder Spotlight does not look in, so that
# a build tree's blit.app is not offered in Spotlight beside the one in
# Applications (the installer's, of the same name and bundle identifier). One
# that an earlier build made at build/blit.app is taken away, and Launch
# Services told to forget it.
if(APPLE AND NOT BLIT_DEV)
  set(BLIT_APP ${CMAKE_BINARY_DIR}/app.noindex/blit.app)
  if(IS_DIRECTORY ${CMAKE_BINARY_DIR}/blit.app)
    execute_process(COMMAND /System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister
                            -u ${CMAKE_BINARY_DIR}/blit.app
                    OUTPUT_QUIET ERROR_QUIET)
    file(REMOVE_RECURSE ${CMAKE_BINARY_DIR}/blit.app)
  endif()
  # (The build's version is numbers alone, as macOS wants it: 1.2.0-rc.1's is 1.2.0.)
  string(REGEX MATCH "^[0-9.]*[0-9]" BLIT_VERSION_NUMBERS "${BLIT_VERSION}")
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
# desktop's list of applications (res/blit.desktop) and what software
# centres show (res/blit.metainfo.xml.in), its icon, the
# license with the libraries' notices (share/doc/blit), and the installer
# (share/blit/install.sh), which is what `blit --uninstall` runs.
if(NOT APPLE AND NOT BLIT_DEV)
  include(GNUInstallDirs)
  install(TARGETS blit RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  install(FILES ${CMAKE_SOURCE_DIR}/res/blit.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
  # (What software centres show: res/blit.metainfo.xml.in, dated the day it is configured, or SOURCE_DATE_EPOCH's.)
  string(TIMESTAMP BLIT_RELEASE_DATE "%Y-%m-%d" UTC)
  configure_file(${CMAKE_SOURCE_DIR}/res/blit.metainfo.xml.in ${CMAKE_BINARY_DIR}/io.github.esiegman.blit.metainfo.xml @ONLY)
  install(FILES ${CMAKE_BINARY_DIR}/io.github.esiegman.blit.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
  foreach(size 256 512)
    install(FILES ${CMAKE_SOURCE_DIR}/res/blit-${size}.png DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/${size}x${size}/apps RENAME blit.png)
  endforeach()
  install(FILES ${CMAKE_SOURCE_DIR}/LICENSE ${CMAKE_SOURCE_DIR}/NOTICE ${CMAKE_SOURCE_DIR}/THIRD_PARTY_NOTICES.md DESTINATION ${CMAKE_INSTALL_DOCDIR})
  install(FILES ${CMAKE_SOURCE_DIR}/third_party/hunspell/dictionaries/en_US.aff ${CMAKE_SOURCE_DIR}/third_party/hunspell/dictionaries/en_US.dic
          DESTINATION ${CMAKE_INSTALL_DATADIR}/blit/hunspell)
  install(PROGRAMS ${CMAKE_SOURCE_DIR}/packaging/install.sh DESTINATION ${CMAKE_INSTALL_DATADIR}/blit)
  install(DIRECTORY ${CMAKE_SOURCE_DIR}/docs/ DESTINATION ${CMAKE_INSTALL_DATADIR}/blit/manual)
endif()

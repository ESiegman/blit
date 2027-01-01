# blit_view: what is drawn, without a window: the glyph atlas, shaping and
# text -> cell grid. CPU only.
add_library(blit_view STATIC
  font.cpp
  grid.cpp
  gridshown.cpp
  paintindex.cpp
  shape.cpp
)
target_include_directories(blit_view PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(blit_view PUBLIC blit_core Freetype::Freetype ${CMAKE_DL_LIBS})
if(APPLE)
  # Colour emoji through CoreText (emoji_mac.m), whose headers only Clang
  # reads: a library of its own, without link-time optimization, as blit_gpu.
  # (Objective-C whatever C's compiler is, as blit_gpu's files.)
  set_source_files_properties(emoji_mac.m PROPERTIES LANGUAGE OBJC)
  add_library(blit_emoji STATIC
    emoji_mac.m
  )
  set_target_properties(blit_emoji PROPERTIES INTERPROCEDURAL_OPTIMIZATION OFF INTERPROCEDURAL_OPTIMIZATION_DEBUG OFF INTERPROCEDURAL_OPTIMIZATION_RELEASE OFF)
  target_link_libraries(blit_emoji PUBLIC "-framework CoreText" "-framework CoreGraphics" "-framework CoreFoundation")
  target_link_libraries(blit_view PUBLIC blit_emoji)
endif()
# Away from Apple's systems fontconfig says which font is the system's
# monospace one, where a family is, and which fonts have a character the
# others lack. (Public: font.hpp has what it needs only where it is used.)
if(NOT APPLE)
  find_package(Fontconfig)
  if(Fontconfig_FOUND)
    target_link_libraries(blit_view PUBLIC Fontconfig::Fontconfig)
    target_compile_definitions(blit_view PUBLIC BLIT_FONTCONFIG=1)
  else()
    message(STATUS "fontconfig not found: fonts are looked for in the usual folders")
  endif()
endif()
target_link_libraries(blit_view PRIVATE blit_harfbuzz)

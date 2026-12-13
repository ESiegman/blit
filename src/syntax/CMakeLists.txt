# blit_syntax: syntax highlighting, through tree-sitter (blit_treesitter).
# Grammars are shared libraries loaded at run time; blit fetches and builds
# them itself (grammars.cpp).
add_library(blit_syntax STATIC
  grammars.cpp
  syntax.cpp
)
target_include_directories(blit_syntax PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(blit_syntax PUBLIC blit_core blit_treesitter ${CMAKE_DL_LIBS})

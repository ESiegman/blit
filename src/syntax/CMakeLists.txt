# blit_syntax: syntax highlighting, through tree-sitter (blit_treesitter).
# Grammars are shared libraries loaded at run time; blit fetches and builds
# them itself (grammars.cpp).
add_library(blit_syntax STATIC
  grammars.cpp
  owngrammars.cpp
  syntax.cpp
)
target_include_directories(blit_syntax PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(blit_syntax PUBLIC blit_core blit_treesitter ${CMAKE_DL_LIBS} PRIVATE blit_owngrammars)

# The grammars blit has in it (owngrammars.hpp): parsers tree-sitter made.
add_library(blit_owngrammars STATIC gccmd/parser.c http/parser.c sql/parser.c quint/parser.c tlaplus/parser.c alloy/parser.c)
target_include_directories(blit_owngrammars PRIVATE gccmd)
target_compile_options(blit_owngrammars PRIVATE -O2 -w)
set_target_properties(blit_owngrammars PROPERTIES C_STANDARD 11 INTERPROCEDURAL_OPTIMIZATION OFF INTERPROCEDURAL_OPTIMIZATION_DEBUG OFF INTERPROCEDURAL_OPTIMIZATION_RELEASE OFF)

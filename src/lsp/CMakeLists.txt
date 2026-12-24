# blit_lsp: the language server client: JSON and the protocol. No SDL, no GPU.
add_library(blit_lsp STATIC
  cxxmodules.cpp
  kconfig.cpp
  lsp.cpp
  lspcells.cpp
)
target_include_directories(blit_lsp PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(blit_lsp PUBLIC blit_core)

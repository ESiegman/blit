# blit_base: what every other library may use, and which uses none of them:
# JSON, TOML, the patterns of tree-sitter's predicates, shell words, string,
# path and CSV helpers, the home folder and PATH, addresses, amounts in words,
# starting programs, the main thread's queue, the list of what runs. The libraries above it form
# layers, each using only those below it (their links; each library's folder
# is an include directory of it and of those above it, so a header of a
# library above cannot be included at all, and .github/ci/layers.py checks the
# includes against the links).
add_library(blit_base STATIC
  amount.cpp
  confine.cpp
  csv.cpp
  entities.cpp
  escapes.cpp
  json.cpp
  jsonedit.cpp
  mainqueue.cpp
  match.cpp
  mdtext.cpp
  paths.cpp
  process.cpp
  rpc.cpp
  runningjobs.cpp
  sha256.cpp
  shell.cpp
  sockets.cpp
  squarify.cpp
  strutil.cpp
  toml.cpp
  tomllines.cpp
  uri.cpp
  yaml.cpp
)
target_include_directories(blit_base PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(blit_base PUBLIC Threads::Threads)

# The inputs that crashed a fuzz target once (fuzz/corpus/NAME/crash-*,
# kept when the bug was fixed), replayed by ctest in the main build: for
# each target that has any, blit_fuzzreplay_NAME_test, its fuzz/NAME.cpp
# with tests/fuzz_replay.cpp for a main() in place of libFuzzer's, run on
# fuzz/corpus/NAME (ctest -R fuzzreplay). Included by the root
# CMakeLists.txt, in BLIT_DEV builds. (The nightly's fuzz/run.sh tries the
# same inputs first, with the sanitizers the fuzzers are built with; a
# BLIT_SANITIZE build checks them so here too.)
include(${CMAKE_SOURCE_DIR}/fuzz/targets.cmake)
# (CONFIGURE_DEPENDS: a crash-* put in a folder that had none adds its test at the next build.)
file(GLOB blit_fuzz_crashes CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/fuzz/corpus/*/crash-*)

set(blit_fuzz_replay_common ${blit_fuzz_common})
list(TRANSFORM blit_fuzz_replay_common PREPEND ${CMAKE_SOURCE_DIR}/)
add_library(blit_fuzzreplay_common STATIC ${blit_fuzz_replay_common})
foreach(d base core view syntax lsp archive sign gpu editor app agent)
  target_include_directories(blit_fuzzreplay_common PUBLIC ${CMAKE_SOURCE_DIR}/src/${d})
endforeach()
# (Monocypher's and slh-dsa's after the compiler's own: their VERSION is not <version> on a Mac)
foreach(d monocypher slh-dsa)
  target_compile_options(blit_fuzzreplay_common PUBLIC "SHELL:-idirafter ${CMAKE_SOURCE_DIR}/third_party/${d}")
endforeach()
target_link_libraries(blit_fuzzreplay_common PUBLIC blit_fst Threads::Threads ZLIB::ZLIB)

function(blit_fuzzer name)
  set(crashes ${blit_fuzz_crashes})
  list(FILTER crashes INCLUDE REGEX "/fuzz/corpus/${name}/crash-[^/]*$")
  if(NOT crashes)
    return()
  endif()
  cmake_parse_arguments(PARSE_ARGV 1 arg "OPENEXR" "" "")
  list(TRANSFORM arg_UNPARSED_ARGUMENTS PREPEND ${CMAKE_SOURCE_DIR}/)
  add_executable(blit_fuzzreplay_${name}_test tests/fuzz_replay.cpp fuzz/${name}.cpp ${arg_UNPARSED_ARGUMENTS})
  target_link_libraries(blit_fuzzreplay_${name}_test PRIVATE blit_fuzzreplay_common)
  if(arg_OPENEXR)
    target_link_libraries(blit_fuzzreplay_${name}_test PRIVATE blit_openexr)
  endif()
  add_test(NAME fuzzreplay-${name} COMMAND blit_fuzzreplay_${name}_test ${CMAKE_SOURCE_DIR}/fuzz/corpus/${name})
endfunction()
blit_fuzz_targets()

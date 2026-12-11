# Coverage-guided fuzzing of the readers that take files from anywhere
# (libFuzzer, so clang; with AddressSanitizer and UndefinedBehaviorSanitizer):
#
#   cmake -S fuzz -B build-fuzz -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_C_COMPILER=clang
#   cmake --build build-fuzz
#   build-fuzz/fuzz_vcd -max_total_time=300 fuzz/corpus/vcd
#
# Each fuzz_NAME is fuzz/NAME.cpp with only the sources its reader needs
# (blit's own build is GCC's; these few compile with clang against the
# same libstdc++). The nightly workflow (.github/workflows/nightly.yml)
# runs each for a few minutes from its corpus (fuzz/corpus/NAME, seeded
# from the tests' files) and keeps what crashes.
cmake_minimum_required(VERSION 3.28)
project(blit_fuzz LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS ON)
set(top ${CMAKE_CURRENT_SOURCE_DIR}/..)

if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  message(FATAL_ERROR "the fuzzers are libFuzzer's: configure with clang++ (-DCMAKE_CXX_COMPILER=clang++)")
endif()

set(san -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer -g -O1)
add_compile_options(${san} -fno-exceptions -fno-rtti -w)
add_link_options(-fsanitize=fuzzer,address,undefined)
add_compile_definitions(BLIT_DEV=1)

find_package(ZLIB REQUIRED)
find_package(Threads REQUIRED)

# What more than one reader needs.
file(GLOB fst_sources ${top}/third_party/libfst/*.c)
add_library(fuzz_fst STATIC ${fst_sources})
target_compile_definitions(fuzz_fst PRIVATE FST_INCLUDE_CONFIG)
target_include_directories(fuzz_fst PUBLIC ${top}/third_party/libfst)
add_library(fuzz_common STATIC ${top}/src/timeline.cpp ${top}/src/wave.cpp ${top}/src/waveila.cpp ${top}/src/waveanalog.cpp ${top}/src/wavewire.cpp ${top}/src/wavefst.cpp ${top}/src/missing.cpp)
target_include_directories(fuzz_common PUBLIC ${top}/src ${top}/third_party/libfst)
target_link_libraries(fuzz_common PUBLIC fuzz_fst Threads::Threads ZLIB::ZLIB)

function(blit_fuzzer name)
  add_executable(fuzz_${name} ${CMAKE_CURRENT_SOURCE_DIR}/${name}.cpp ${ARGN})
  target_link_libraries(fuzz_${name} PRIVATE fuzz_common ZLIB::ZLIB)
endfunction()

blit_fuzzer(vcd)
blit_fuzzer(wavewire)
blit_fuzzer(mat ${top}/src/matfile.cpp)
blit_fuzzer(elf ${top}/src/elf.cpp)
blit_fuzzer(term ${top}/src/term.cpp)

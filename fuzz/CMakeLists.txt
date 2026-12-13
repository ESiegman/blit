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
# runs each for a few minutes (fuzz/run.sh: every fuzz_* built here) from
# the corpus the nights before grew, seeded from the tests' files and from
# fuzz/corpus/NAME (inputs that crashed one once, kept as regression
# seeds), and keeps what crashes.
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
add_library(fuzz_common STATIC ${top}/src/core/timeline.cpp ${top}/src/core/wave.cpp ${top}/src/core/waveila.cpp ${top}/src/core/waveanalog.cpp ${top}/src/core/wavewire.cpp ${top}/src/core/wavefst.cpp ${top}/src/core/missing.cpp)
# (Every folder of src/ an include directory, as each is blit's: the readers'
# headers are in several.)
foreach(d base core view syntax lsp archive sign gpu editor app agent)
  target_include_directories(fuzz_common PUBLIC ${top}/src/${d})
endforeach()
target_include_directories(fuzz_common PUBLIC ${top}/third_party/libfst)
target_link_libraries(fuzz_common PUBLIC fuzz_fst Threads::Threads ZLIB::ZLIB)

function(blit_fuzzer name)
  add_executable(fuzz_${name} ${CMAKE_CURRENT_SOURCE_DIR}/${name}.cpp ${ARGN})
  target_link_libraries(fuzz_${name} PRIVATE fuzz_common ZLIB::ZLIB)
endfunction()

# OpenEXRCore with the zstd and OpenJPH it reads with (as CMakeLists.txt's
# blit_openexr, OpenJPH's SIMD files each with its own flags), for exr and
# for archive's .tar.zst.
file(GLOB openexr_sources ${top}/third_party/openexr/src/lib/OpenEXRCore/*.c ${top}/third_party/openexr/src/lib/OpenEXRCore/*.cpp)
file(GLOB_RECURSE zstd_sources ${top}/third_party/openexr/external/zstd/lib/common/*.c ${top}/third_party/openexr/external/zstd/lib/compress/*.c
     ${top}/third_party/openexr/external/zstd/lib/decompress/*.c)
file(GLOB_RECURSE openjph_sources ${top}/third_party/openexr/external/OpenJPH/src/core/*.cpp ${top}/third_party/openexr/external/OpenJPH/src/core/*.c)
set(ojph ${top}/third_party/openexr/external/OpenJPH/src/core)
foreach(pair codestream/ojph_codestream_sse.cpp:-msse codestream/ojph_codestream_sse2.cpp:-msse2 codestream/ojph_codestream_avx.cpp:-mavx
        codestream/ojph_codestream_avx2.cpp:-mavx2 coding/ojph_block_decoder_ssse3.cpp:-mssse3 coding/ojph_block_decoder_avx2.cpp:-mavx2
        coding/ojph_block_encoder_avx2.cpp:-mavx2 transform/ojph_colour_sse.cpp:-msse transform/ojph_colour_sse2.cpp:-msse2 transform/ojph_colour_avx.cpp:-mavx
        transform/ojph_colour_avx2.cpp:-mavx2 transform/ojph_transform_sse.cpp:-msse transform/ojph_transform_sse2.cpp:-msse2
        transform/ojph_transform_avx.cpp:-mavx transform/ojph_transform_avx2.cpp:-mavx2
        coding/ojph_block_encoder_avx512.cpp:-mavx512f,-mavx512cd transform/ojph_transform_avx512.cpp:-mavx512f,-mavx512cd)
  string(REPLACE ":" ";" pair "${pair}")
  list(GET pair 0 f)
  list(GET pair 1 flag)
  if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
    string(REPLACE "," ";" flag "${flag}")
    set_source_files_properties(${ojph}/${f} PROPERTIES COMPILE_OPTIONS "${flag}")
  else()
    list(REMOVE_ITEM openjph_sources ${ojph}/${f})
  endif()
endforeach()
add_library(fuzz_openexr STATIC ${openexr_sources} ${zstd_sources} ${openjph_sources} ${top}/third_party/imath/src/Imath/half.cpp)
target_compile_definitions(fuzz_openexr PRIVATE _FILE_OFFSET_BITS=64 ZSTD_DISABLE_ASM ZSTDLIB_VISIBILITY= ZSTDERRORLIB_VISIBILITY= OJPH_POSIX_MEMALIGN_EXISTS)
target_include_directories(fuzz_openexr SYSTEM PUBLIC ${top}/third_party/openexr/src/lib/OpenEXRCore ${top}/third_party/openexr/config ${top}/third_party/imath/config
                           ${top}/third_party/openexr/external/zstd/lib)
target_include_directories(fuzz_openexr SYSTEM PRIVATE ${ojph} ${ojph}/openjph ${top}/third_party/imath/src ${top}/third_party/imath/src/Imath
                           ${top}/third_party/imath/config/Imath)
target_compile_options(fuzz_openexr PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fexceptions -frtti>)
target_link_libraries(fuzz_openexr PRIVATE Threads::Threads)

blit_fuzzer(vcd)
blit_fuzzer(wavewire)
blit_fuzzer(mat ${top}/src/editor/matfile.cpp)
blit_fuzzer(elf ${top}/src/core/elf.cpp)
blit_fuzzer(exr ${top}/src/editor/texdata.cpp)
target_link_libraries(fuzz_exr PRIVATE fuzz_openexr)
blit_fuzzer(json ${top}/src/base/json.cpp)
blit_fuzzer(archive ${top}/src/archive/archive.cpp)
target_link_libraries(fuzz_archive PRIVATE fuzz_openexr)
blit_fuzzer(markdown ${top}/src/editor/markdown.cpp ${top}/src/base/strutil.cpp)
blit_fuzzer(xml ${top}/src/editor/xmltree.cpp)
blit_fuzzer(wire ${top}/src/core/sample.cpp)
blit_fuzzer(term ${top}/src/core/term.cpp)

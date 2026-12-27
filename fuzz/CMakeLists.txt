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
# the corpus the nights before grew, seeded from the tests' files, from
# fuzz/seeds/NAME (inputs made for one) and from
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
add_library(fuzz_libfst STATIC ${fst_sources})
target_compile_definitions(fuzz_libfst PRIVATE FST_INCLUDE_CONFIG)
target_include_directories(fuzz_libfst PRIVATE ${top}/third_party/libfst)
include(${CMAKE_CURRENT_SOURCE_DIR}/targets.cmake)
list(TRANSFORM blit_fuzz_common PREPEND ${top}/)
add_library(fuzz_common STATIC ${blit_fuzz_common})
# (Every folder of src/ an include directory, as each is blit's: the readers'
# headers are in several.)
foreach(d base agentcore core view syntax lsp archive sign gpu editor app agent)
  target_include_directories(fuzz_common PUBLIC ${top}/src/${d})
endforeach()
# (libfst's, Monocypher's and slh-dsa's after the compiler's own: their
# files "version" and "VERSION" are not <version> where file names are not
# told apart by case, as on a Mac)
foreach(d libfst monocypher slh-dsa)
  target_compile_options(fuzz_common PUBLIC "SHELL:-idirafter ${top}/third_party/${d}")
endforeach()
target_link_libraries(fuzz_common PUBLIC fuzz_libfst Threads::Threads ZLIB::ZLIB)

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

# MicroTeX, for MATH (as cmake/deps.cmake builds it), and the one file that
# uses it with the exceptions it reports mistakes with.
file(GLOB_RECURSE microtex_sources ${top}/third_party/microtex/lib/*.cpp)
add_library(fuzz_microtex STATIC ${microtex_sources})
target_compile_definitions(fuzz_microtex PUBLIC GLYPH_RENDER_TYPE=1 PRIVATE _GLIBCXX_ASSERTIONS)
target_include_directories(fuzz_microtex SYSTEM PUBLIC ${top}/third_party/microtex/lib)
target_compile_options(fuzz_microtex PRIVATE -fexceptions -frtti -ffp-contract=off)
set_source_files_properties(${top}/src/editor/mathdraw.cpp PROPERTIES COMPILE_OPTIONS "-fexceptions;-frtti")

# lexbor, for LEXBOR (as cmake/deps.cmake builds it).
file(GLOB_RECURSE lexbor_sources ${top}/third_party/lexbor/source/lexbor/*.c)
add_library(fuzz_lexbor STATIC ${lexbor_sources})
target_compile_definitions(fuzz_lexbor PUBLIC LEXBOR_STATIC PRIVATE $<$<PLATFORM_ID:Linux>:_POSIX_C_SOURCE=199309L>)
target_include_directories(fuzz_lexbor SYSTEM PUBLIC ${top}/third_party/lexbor/source)

# picture.h's readers (for PICTURES): on a Mac, ImageIO's, CoreGraphics' and
# PDFKit's (picture_mac.m, Objective-C); elsewhere libpng's, libjpeg-turbo's,
# giflib's and libwebp's, linked in, and poppler's programs for PDFs, as
# src/gpu/CMakeLists.txt has them (SVG by librsvg only where its headers are).
if(APPLE)
  enable_language(OBJC)
  set_source_files_properties(${top}/src/gpu/picture_mac.m PROPERTIES LANGUAGE OBJC COMPILE_OPTIONS "-fobjc-arc")
  add_library(fuzz_pictures STATIC ${top}/src/gpu/picture_mac.m)
  target_link_libraries(fuzz_pictures PUBLIC "-framework Foundation" "-framework CoreGraphics" "-framework ImageIO" "-framework AppKit" "-framework PDFKit"
                        "-framework CoreServices")
else()
  find_package(PNG REQUIRED)
  find_package(GIF REQUIRED)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(FUZZ_PICTURES REQUIRED IMPORTED_TARGET libturbojpeg libwebp libwebpdemux)
  add_library(fuzz_pictures STATIC ${top}/src/gpu/picture_linux.cpp ${top}/src/base/process.cpp)
  target_link_libraries(fuzz_pictures PUBLIC fuzz_common PNG::PNG GIF::GIF PkgConfig::FUZZ_PICTURES ${CMAKE_DL_LIBS})
  target_compile_definitions(fuzz_pictures PRIVATE FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION=1)  # (libFuzzer's name for it: lower limits, as the largest picture takes 20 s here)
  pkg_check_modules(FUZZ_RSVG librsvg-2.0 cairo)
  if(FUZZ_RSVG_FOUND)
    target_include_directories(fuzz_pictures SYSTEM PRIVATE ${FUZZ_RSVG_INCLUDE_DIRS})
    target_compile_definitions(fuzz_pictures PRIVATE BLIT_HAVE_RSVG=1)
  endif()
endif()
target_include_directories(fuzz_pictures PUBLIC ${top}/src/gpu)

# SQLite, for AGENT (as cmake/deps.cmake builds it for blit-agent).
add_library(fuzz_sqlite STATIC ${top}/third_party/sqlite/sqlite3.c)
target_compile_definitions(fuzz_sqlite PRIVATE SQLITE_OMIT_LOAD_EXTENSION SQLITE_DEFAULT_MEMSTATUS=0 SQLITE_THREADSAFE=2 SQLITE_OMIT_DEPRECATED
                           SQLITE_OMIT_SHARED_CACHE SQLITE_LIKE_DOESNT_MATCH_BLOBS)
# (after the compiler's own, as libfst's: its file "version" is not <version> on a Mac)
target_compile_options(fuzz_sqlite INTERFACE "SHELL:-idirafter ${top}/third_party/sqlite")

# (remote.cpp, for lsp's: no agent of this machine's built here to carry)
set_source_files_properties(${top}/src/core/remote.cpp PROPERTIES COMPILE_DEFINITIONS BLIT_AGENT_HERE="/nonexistent")

# Each reader's fuzzer (fuzz/targets.cmake).
function(blit_fuzzer name)
  cmake_parse_arguments(PARSE_ARGV 1 arg "OPENEXR;BCDEC;MATH;LEXBOR;PICTURES;AGENT" "" "")
  list(TRANSFORM arg_UNPARSED_ARGUMENTS PREPEND ${top}/)
  add_executable(fuzz_${name} ${CMAKE_CURRENT_SOURCE_DIR}/${name}.cpp ${arg_UNPARSED_ARGUMENTS})
  target_link_libraries(fuzz_${name} PRIVATE fuzz_common ZLIB::ZLIB)
  if(arg_OPENEXR)
    target_link_libraries(fuzz_${name} PRIVATE fuzz_openexr)
  endif()
  if(arg_BCDEC)
    target_sources(fuzz_${name} PRIVATE ${top}/third_party/bcdec/bcdec.c)
    # (after the compiler's own, as libfst's: its file "version" is not <version> on a Mac)
    target_compile_options(fuzz_${name} PRIVATE "SHELL:-idirafter ${top}/third_party/bcdec")
    target_compile_definitions(fuzz_${name} PRIVATE BCDEC_BC4BC5_PRECISE)
  endif()
  if(arg_MATH)
    target_link_libraries(fuzz_${name} PRIVATE fuzz_microtex)
  endif()
  if(arg_LEXBOR)
    target_link_libraries(fuzz_${name} PRIVATE fuzz_lexbor)
  endif()
  if(arg_PICTURES)
    target_link_libraries(fuzz_${name} PRIVATE fuzz_pictures)
  endif()
  if(arg_AGENT)
    # (the agent's code, with blit_agentcore's, keeps C++'s exceptions: finder.cpp's)
    target_sources(fuzz_${name} PRIVATE ${blit_fuzz_agentcore})
    target_compile_definitions(fuzz_${name} PRIVATE BLIT_AGENT_FUZZ=1)
    target_compile_options(fuzz_${name} PRIVATE -fexceptions)
    target_link_libraries(fuzz_${name} PRIVATE fuzz_sqlite)
    if(APPLE)
      target_link_libraries(fuzz_${name} PRIVATE "-framework IOKit" "-framework CoreFoundation")
    endif()
  endif()
endfunction()
blit_fuzz_targets()

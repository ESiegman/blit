# What blit is built with: the system's libraries (find_package) and the
# ones carried in third_party/, each a static library of its own (included
# by the root CMakeLists.txt, before blit's own libraries; its paths are
# the root's).
# SDL has the window, the keyboard, the mouse and input methods. The GPU
# is blit_gpu's (src/gpu): Metal on Apple's systems, whose side is
# Objective-C, built by Apple's compiler (as blit_emoji, src/view);
# Vulkan elsewhere.
find_package(SDL3 REQUIRED CONFIG)
if(APPLE)
  if(NOT CMAKE_OBJC_COMPILER)
    set(CMAKE_OBJC_COMPILER /usr/bin/clang)
  endif()
  enable_language(OBJC)
  if(BLIT_DEV AND BLIT_OPTIMIZE_DEBUG)
    set(CMAKE_OBJC_FLAGS_DEBUG "${CMAKE_OBJC_FLAGS_RELEASE}")
  endif()
endif()

find_package(Freetype REQUIRED)
find_package(Threads REQUIRED)


# HarfBuzz shapes ligatures (third_party/harfbuzz: 15.2.0, Old MIT; the
# files its one-file build, harfbuzz.cc, uses, as the release has them),
# linked in: no FreeType, GLib, ICU or CoreText, which shaping does not
# need. A font is read when it is first shaped.
add_library(blit_harfbuzz STATIC third_party/harfbuzz/src/harfbuzz.cc)
target_include_directories(blit_harfbuzz SYSTEM PUBLIC third_party/harfbuzz/src)
target_compile_definitions(blit_harfbuzz PRIVATE HAVE_PTHREAD=1 HAVE_MMAP=1 HAVE_SYS_MMAN_H=1 HAVE_UNISTD_H=1)
target_compile_options(blit_harfbuzz PRIVATE -O2 -w)
target_link_libraries(blit_harfbuzz PRIVATE Threads::Threads)
set_target_properties(blit_harfbuzz PROPERTIES INTERPROCEDURAL_OPTIMIZATION OFF INTERPROCEDURAL_OPTIMIZATION_DEBUG OFF INTERPROCEDURAL_OPTIMIZATION_RELEASE OFF)

# FST dumps are read through libfst (third_party/libfst, at the commit its
# config.h names), compiled as C, as src/agent/build.sh compiles it for the
# Linux agents, with zlib. Optimized in every build, and kept out of
# link-time optimization (another compiler's objects on a Mac).
enable_language(C)
if(BLIT_DEV AND BLIT_OPTIMIZE_DEBUG)
  set(CMAKE_C_FLAGS_DEBUG "${CMAKE_C_FLAGS_RELEASE}")
endif()
find_package(ZLIB REQUIRED)
add_library(blit_fst STATIC third_party/libfst/fstapi.c third_party/libfst/lz4.c third_party/libfst/fastlz.c)
target_compile_definitions(blit_fst PRIVATE FST_INCLUDE_CONFIG)
target_include_directories(blit_fst PRIVATE third_party/libfst)
target_include_directories(blit_fst SYSTEM INTERFACE third_party/libfst)
# (Clang says of its fixed-size arrays sized by a const int that they are
# an extension of GCC's; they are, and fine.)
target_compile_options(blit_fst PRIVATE -O2 $<$<C_COMPILER_ID:AppleClang,Clang>:-Wno-gnu-folding-constant>)
set_target_properties(blit_fst PROPERTIES INTERPROCEDURAL_OPTIMIZATION OFF INTERPROCEDURAL_OPTIMIZATION_DEBUG OFF INTERPROCEDURAL_OPTIMIZATION_RELEASE OFF)
target_link_libraries(blit_fst PUBLIC ZLIB::ZLIB)

# SQLite (third_party/sqlite: the 3.54.1 amalgamation, as sqlite.org gives
# it), compiled as C, optimized in every build and out of link-time
# optimization as libfst is. Read only and from worker threads: no loadable
# extensions, no memory counting, a connection one thread's at a time;
# FTS5 for the document library's full-text index (doclib.cpp).
# Monocypher (third_party/monocypher: 4.0.3, BSD 2-Clause or CC0): the
# Ed25519 arithmetic and BLAKE2b that check a release's signature
# (src/sign/sign.cpp), compiled in.
add_library(blit_monocypher STATIC third_party/monocypher/monocypher.c)
target_include_directories(blit_monocypher SYSTEM PUBLIC third_party/monocypher)
target_compile_options(blit_monocypher PRIVATE -O2 -w)
# slh-dsa.h (third_party/slh-dsa: Frank Denis's, ISC, as minisign 2.0 has
# it): SLH-DSA-SHA2-128s (FIPS 205), the post-quantum signatures minisign
# 2.0 makes by default, which the release key's are (src/sign/sign.cpp).
add_library(blit_slhdsa STATIC third_party/slh-dsa/slh-dsa.c)
target_include_directories(blit_slhdsa SYSTEM PUBLIC third_party/slh-dsa)
target_compile_options(blit_slhdsa PRIVATE -O2 -w)

# bcdec (third_party/bcdec: 0.985, MIT or the Unlicense): the pixels of
# block-compressed textures (src/editor/gfxpicture.cpp).
add_library(blit_bcdec STATIC third_party/bcdec/bcdec.c)
target_include_directories(blit_bcdec SYSTEM PUBLIC third_party/bcdec)
target_compile_definitions(blit_bcdec PUBLIC BCDEC_BC4BC5_PRECISE)
target_compile_options(blit_bcdec PRIVATE -O2 -w)

add_library(blit_sqlite STATIC third_party/sqlite/sqlite3.c)
target_compile_definitions(blit_sqlite PRIVATE SQLITE_ENABLE_FTS5 SQLITE_OMIT_LOAD_EXTENSION SQLITE_DEFAULT_MEMSTATUS=0 SQLITE_THREADSAFE=2 SQLITE_OMIT_DEPRECATED SQLITE_OMIT_SHARED_CACHE SQLITE_LIKE_DOESNT_MATCH_BLOBS)
target_include_directories(blit_sqlite SYSTEM INTERFACE third_party/sqlite)
target_compile_options(blit_sqlite PRIVATE -O2 -w)
set_target_properties(blit_sqlite PROPERTIES INTERPROCEDURAL_OPTIMIZATION OFF INTERPROCEDURAL_OPTIMIZATION_DEBUG OFF INTERPROCEDURAL_OPTIMIZATION_RELEASE OFF)

# lexbor (third_party/lexbor: 3.0.0, Apache-2.0; its core, dom, html, ns and
# tag modules and the POSIX port, as the release has them; VERSION says
# where from and its checksum): HTML parsed into a tree for the Docs tab's
# reader (htmldoc.cpp).
file(GLOB_RECURSE BLIT_LEXBOR_SOURCES CONFIGURE_DEPENDS third_party/lexbor/source/lexbor/*.c)
add_library(blit_lexbor STATIC ${BLIT_LEXBOR_SOURCES})
target_compile_definitions(blit_lexbor PUBLIC LEXBOR_STATIC PRIVATE $<$<PLATFORM_ID:Linux>:_POSIX_C_SOURCE=199309L>)
target_include_directories(blit_lexbor SYSTEM PUBLIC third_party/lexbor/source)
target_compile_options(blit_lexbor PRIVATE -O2 -w)
set_target_properties(blit_lexbor PROPERTIES INTERPROCEDURAL_OPTIMIZATION OFF INTERPROCEDURAL_OPTIMIZATION_DEBUG OFF INTERPROCEDURAL_OPTIMIZATION_RELEASE OFF)

# MicroTeX (third_party/microtex: its openmath branch, MIT, with blit's
# changes; VERSION says which and where from; its font, XITS Math, OFL):
# TeX's math laid out, for the Markdown preview (src/editor/mathdraw.cpp,
# the one file that uses it). C++ with exceptions and RTTI; its glyphs are
# paths, so that it needs no font library; no multiply and add fused into
# one, so that a formula is the same pixels on every system.
file(GLOB_RECURSE BLIT_MICROTEX_SOURCES CONFIGURE_DEPENDS third_party/microtex/lib/*.cpp)
add_library(blit_microtex STATIC ${BLIT_MICROTEX_SOURCES})
target_compile_definitions(blit_microtex PUBLIC GLYPH_RENDER_TYPE=1)
target_include_directories(blit_microtex SYSTEM PUBLIC third_party/microtex/lib)
target_compile_options(blit_microtex PRIVATE -O2 -w -fexceptions -frtti -ffp-contract=off)
set_target_properties(blit_microtex PROPERTIES INTERPROCEDURAL_OPTIMIZATION OFF INTERPROCEDURAL_OPTIMIZATION_DEBUG OFF INTERPROCEDURAL_OPTIMIZATION_RELEASE OFF)

# OpenEXR (third_party/openexr: 3.5.5, BSD-3-Clause; OpenEXRCore, its C
# library, alone, with the libdeflate, zstd and OpenJPH it carries, and
# third_party/imath: 3.2.3, BSD-3-Clause, for its half; config headers
# written by hand; VERSION says where from and the checksums): .exr files read
# as data for milestone 9's inspector (texdata.cpp). libdeflate is #included
# by compression.c, so it is not compiled on its own. OpenJPH's SIMD files
# (x86_64 only: it has none for ARM) each with its own flags, as its CMake
# has them, the CPU's chosen at run time (archlinux's Zen 5: AVX-512).
file(GLOB BLIT_OPENEXR_SOURCES CONFIGURE_DEPENDS third_party/openexr/src/lib/OpenEXRCore/*.c third_party/openexr/src/lib/OpenEXRCore/*.cpp)
file(GLOB_RECURSE BLIT_ZSTD_SOURCES CONFIGURE_DEPENDS third_party/openexr/external/zstd/lib/common/*.c third_party/openexr/external/zstd/lib/compress/*.c
     third_party/openexr/external/zstd/lib/decompress/*.c)
file(GLOB_RECURSE BLIT_OPENJPH_SOURCES CONFIGURE_DEPENDS third_party/openexr/external/OpenJPH/src/core/*.cpp third_party/openexr/external/OpenJPH/src/core/*.c)
set(BLIT_OPENJPH_SIMD_FLAGS codestream/ojph_codestream_sse.cpp -msse codestream/ojph_codestream_sse2.cpp -msse2 codestream/ojph_codestream_avx.cpp -mavx
    codestream/ojph_codestream_avx2.cpp -mavx2 coding/ojph_block_decoder_ssse3.cpp -mssse3 coding/ojph_block_decoder_avx2.cpp -mavx2
    coding/ojph_block_encoder_avx2.cpp -mavx2 transform/ojph_colour_sse.cpp -msse transform/ojph_colour_sse2.cpp -msse2 transform/ojph_colour_avx.cpp -mavx
    transform/ojph_colour_avx2.cpp -mavx2 transform/ojph_transform_sse.cpp -msse transform/ojph_transform_sse2.cpp -msse2
    transform/ojph_transform_avx.cpp -mavx transform/ojph_transform_avx2.cpp -mavx2
    coding/ojph_block_encoder_avx512.cpp -mavx512f,-mavx512cd transform/ojph_transform_avx512.cpp -mavx512f,-mavx512cd)
set(BLIT_X86_64 OFF)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
  set(BLIT_X86_64 ON)
endif()
while(BLIT_OPENJPH_SIMD_FLAGS)
  list(POP_FRONT BLIT_OPENJPH_SIMD_FLAGS blit_file blit_flag)
  set(blit_file ${CMAKE_CURRENT_SOURCE_DIR}/third_party/openexr/external/OpenJPH/src/core/${blit_file})
  if(BLIT_X86_64)
    string(REPLACE "," ";" blit_flag "${blit_flag}")  # (more than one: "-mavx512f,-mavx512cd")
    set_source_files_properties(${blit_file} PROPERTIES COMPILE_OPTIONS "${blit_flag}")
  else()
    list(REMOVE_ITEM BLIT_OPENJPH_SOURCES ${blit_file})
  endif()
endwhile()
add_library(blit_openexr STATIC ${BLIT_OPENEXR_SOURCES} ${BLIT_ZSTD_SOURCES} ${BLIT_OPENJPH_SOURCES} third_party/imath/src/Imath/half.cpp)
target_compile_definitions(blit_openexr PRIVATE _FILE_OFFSET_BITS=64 ZSTD_DISABLE_ASM ZSTDLIB_VISIBILITY= ZSTDERRORLIB_VISIBILITY=
                           OJPH_POSIX_MEMALIGN_EXISTS)
# (openexr.h itself has <Imath/ImathConfig.h>: that folder public too)
target_include_directories(blit_openexr SYSTEM PUBLIC third_party/openexr/src/lib/OpenEXRCore third_party/openexr/config third_party/imath/config)
target_include_directories(blit_openexr SYSTEM PRIVATE third_party/openexr/external/zstd/lib third_party/openexr/external/OpenJPH/src/core
                           third_party/openexr/external/OpenJPH/src/core/openjph third_party/imath/src third_party/imath/src/Imath
                           third_party/imath/config/Imath)
# (C++ there, OpenEXRCore's HTJ2K and OpenJPH, throws and catches: the
# exceptions OpenJPH raises are caught in internal_ht.cpp and become error
# codes, so none reaches blit, which is built without them.)
target_compile_options(blit_openexr PRIVATE -O2 -w $<$<COMPILE_LANGUAGE:CXX>:-fexceptions -frtti>)
target_link_libraries(blit_openexr PRIVATE Threads::Threads)  # (OpenJPH's std::call_once)
set_target_properties(blit_openexr PROPERTIES INTERPROCEDURAL_OPTIMIZATION OFF INTERPROCEDURAL_OPTIMIZATION_DEBUG OFF INTERPROCEDURAL_OPTIMIZATION_RELEASE OFF)

# Syntax highlighting. tree-sitter itself is linked in (third_party/tree-sitter:
# 0.26.9, MIT; its library, built from its lib.c as its Makefile does).
# Grammars are shared libraries loaded at run time; blit fetches and builds
# them itself (src/syntax/grammars.cpp).
add_library(blit_treesitter STATIC third_party/tree-sitter/lib/src/lib.c)
target_include_directories(blit_treesitter SYSTEM PUBLIC third_party/tree-sitter/lib/include PRIVATE third_party/tree-sitter/lib/src)
target_compile_definitions(blit_treesitter PRIVATE _POSIX_C_SOURCE=200112L _DEFAULT_SOURCE _BSD_SOURCE _DARWIN_C_SOURCE)
target_compile_options(blit_treesitter PRIVATE -O2 -w -fvisibility=hidden)
set_target_properties(blit_treesitter PROPERTIES C_STANDARD 11 INTERPROCEDURAL_OPTIMIZATION OFF INTERPROCEDURAL_OPTIMIZATION_DEBUG OFF INTERPROCEDURAL_OPTIMIZATION_RELEASE OFF)

# Scripts: init.lua and plugins run in Lua 5.5, linked in (third_party/lua:
# 5.5.1, MIT; its library, without the lua and luac programs). 5.5 and no
# other: the API differs from one version to the next.
file(GLOB BLIT_LUA_SOURCES CONFIGURE_DEPENDS third_party/lua/src/*.c)
add_library(blit_lua STATIC ${BLIT_LUA_SOURCES})
target_compile_definitions(blit_lua PRIVATE $<IF:$<PLATFORM_ID:Darwin>,LUA_USE_MACOSX,LUA_USE_LINUX>)
target_include_directories(blit_lua SYSTEM PUBLIC third_party/lua/src)
target_compile_options(blit_lua PRIVATE -O2 -w)
target_link_libraries(blit_lua PRIVATE ${CMAKE_DL_LIBS} $<$<NOT:$<PLATFORM_ID:Darwin>>:m>)
set_target_properties(blit_lua PROPERTIES INTERPROCEDURAL_OPTIMIZATION OFF INTERPROCEDURAL_OPTIMIZATION_DEBUG OFF INTERPROCEDURAL_OPTIMIZATION_RELEASE OFF)

# Spelling on Linux: Hunspell, linked in (third_party/hunspell: 1.7.6,
# MPL 1.1 / GPL 2 or later / LGPL 2.1 or later, used under the GPL), and
# SCOWL's en_US dictionary (2026.02.25), installed beside the program and
# copied into the build folder (hunspell/), for a system without an English
# one. A Mac's spelling is the system's (src/gpu/spell_mac.m).
if(NOT APPLE)
  file(GLOB BLIT_HUNSPELL_SOURCES CONFIGURE_DEPENDS third_party/hunspell/src/hunspell/*.cxx)
  add_library(blit_hunspell STATIC ${BLIT_HUNSPELL_SOURCES})
  target_compile_definitions(blit_hunspell PUBLIC HUNSPELL_STATIC)
  target_include_directories(blit_hunspell SYSTEM PUBLIC third_party/hunspell/src)
  target_compile_options(blit_hunspell PRIVATE -O2 -w)
  set_target_properties(blit_hunspell PROPERTIES INTERPROCEDURAL_OPTIMIZATION OFF INTERPROCEDURAL_OPTIMIZATION_DEBUG OFF INTERPROCEDURAL_OPTIMIZATION_RELEASE OFF)
  foreach(f en_US.aff en_US.dic)
    configure_file(third_party/hunspell/dictionaries/${f} ${CMAKE_BINARY_DIR}/hunspell/${f} COPYONLY)
  endforeach()
endif()

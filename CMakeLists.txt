cmake_minimum_required(VERSION 3.28)
# The macOS the build is for: the one it is built on, unless said otherwise,
# which is also what Homebrew's libraries are built for. Left alone, GCC aims
# at the major version it was itself built on (27.0) and Apple's clang at the
# running one (27.2), and the link warned of every object and library the
# other had made. (Set before project(): it is read as the languages start.)
if(CMAKE_HOST_APPLE AND NOT CMAKE_OSX_DEPLOYMENT_TARGET AND NOT DEFINED ENV{MACOSX_DEPLOYMENT_TARGET})
  execute_process(COMMAND sw_vers -productVersion OUTPUT_VARIABLE BLIT_MACOS OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  if(BLIT_MACOS MATCHES "^([0-9]+\\.[0-9]+)")
    # (FORCE: a build folder made before this has the entry, empty, and a
    # cache entry is otherwise never set over. Only an empty one gets here.)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "${CMAKE_MATCH_1}" CACHE STRING "The macOS version the build is for" FORCE)
  endif()
endif()
project(blit VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# Every program and shared library the build makes is put in the build folder
# itself (build-debug/blit, build-debug/blit-agent...), whichever folder's
# CMakeLists.txt makes it.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(BLIT_NATIVE "Tune for the build machine's CPU" ON)
option(BLIT_LTO "Link-time optimization" ON)
option(BLIT_STATIC_RUNTIME "Link libstdc++ and libgcc statically (faster process start)" ON)
option(BLIT_OPTIMIZE_DEBUG "Compile a Debug build with Release's optimization, for benchmarking" OFF)
option(BLIT_SANITIZE "Compile a Debug build with AddressSanitizer, UndefinedBehaviorSanitizer and libstdc++'s checks, for the tests" OFF)
option(BLIT_TSAN "Compile a Debug build with ThreadSanitizer, for the tests (not with BLIT_SANITIZE)" OFF)
option(BLIT_COVERAGE "Compile a Debug build that counts the lines it runs (gcov), for a coverage report" OFF)
option(BLIT_PCH "Precompile src/app/app.hpp for the editor's App files (a faster full build)" OFF)
option(BLIT_WERROR "Make the compiler's warnings errors in blit's own sources (CI)" OFF)
option(BLIT_CCACHE "Compile through ccache where it is installed (a file compiled before is taken from its cache)" ON)

# ccache, where it is installed (brew install ccache; pacman -S ccache;
# -DBLIT_CCACHE_PROGRAM=path for one off the PATH): the C, C++ and
# Objective-C compiles go through it. Switching branches and back, a build
# folder cleaned or made again, take what was compiled before from its
# cache (`ccache -s` says how much). Its
# settings are its own (~/.config/ccache/ccache.conf, CCACHE_* variables),
# but for the ones the build needs: base_dir, so that the paths in a
# compile's command are the checkout's own and not this folder's, and with
# BLIT_PCH the sloppiness a precompiled header needs to be cached.
# -DBLIT_CCACHE=OFF compiles without it; a CMAKE_CXX_COMPILER_LAUNCHER
# given on the command line (CI's) is used as it is.
if(BLIT_CCACHE AND NOT CMAKE_CXX_COMPILER_LAUNCHER)
  find_program(BLIT_CCACHE_PROGRAM ccache HINTS $ENV{HOME}/.local/bin)
  if(BLIT_CCACHE_PROGRAM)
    # (settings on its command line, KEY=VALUE before the compiler: ccache 4.8 and later)
    execute_process(COMMAND ${BLIT_CCACHE_PROGRAM} --version OUTPUT_VARIABLE blit_ccache_version ERROR_QUIET)
    string(REGEX MATCH "version ([0-9]+\\.[0-9]+)" blit_ccache_version "${blit_ccache_version}")
    set(blit_ccache ${BLIT_CCACHE_PROGRAM})
    if(CMAKE_MATCH_1 VERSION_GREATER_EQUAL 4.8)
      list(APPEND blit_ccache base_dir=${CMAKE_SOURCE_DIR})
    endif()
    if(BLIT_PCH AND CMAKE_MATCH_1 VERSION_GREATER_EQUAL 4.8)
      list(APPEND blit_ccache sloppiness=pch_defines,time_macros,include_file_mtime,include_file_ctime)
    endif()
    foreach(lang C CXX OBJC OBJCXX)
      set(CMAKE_${lang}_COMPILER_LAUNCHER ${blit_ccache})
    endforeach()
    message(STATUS "Compiling through ccache: ${BLIT_CCACHE_PROGRAM}")
  endif()
endif()

# Tests and benchmarks are development tools, and only a Debug build has
# them: the test program, the benchmark tools, and the editor's own benchmark
# and screenshot modes (--bench, --shot, --script). A Release build is the
# editor and nothing else.
#
# A plain Debug build is unoptimized, which is right for a debugger and for
# the tests but makes benchmark numbers meaningless. For benchmarking,
# configure the Debug build with -DBLIT_OPTIMIZE_DEBUG=ON: same code
# generation as Release, with the development tools. bench/run.sh expects
# that build in build-bench/.
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
  set(BLIT_DEV ON)
else()
  set(BLIT_DEV OFF)
endif()

# (GCC's flags are for the C++: the Metal side is Objective-C, built by
# Apple's compiler, below.)
add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:-Wall;-Wextra;-Wshadow;-fno-exceptions;-fno-rtti>")
# (CI's builds fail on a warning in blit's own code, -DBLIT_WERROR=ON:
# third_party's libraries are compiled with -w, so never fail for theirs.)
if(BLIT_WERROR)
  add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:-Werror>")
endif()
# A Debug build warns of more that is likely a mistake: an else-if whose
# condition is one already tested, an if (or a ?:) whose two branches are
# the same, && and || that cannot be what was meant, a format that is not
# a literal, a virtual function overridden without `override`, const cast
# away, an array sized at run time. The code has none of them; this keeps
# it so. (GCC's names for them.)
if(BLIT_DEV AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:-Wduplicated-cond;-Wduplicated-branches;-Wlogical-op;-Wformat=2;-Wsuggest-override;-Wcast-qual;-Wvla>")
endif()
# A Debug build that checks itself as it runs (-DBLIT_SANITIZE=ON):
# memory read or written out of bounds or after it was freed, overflows
# and other undefined behaviour (each stops the program), an index past a
# vector's end. Slower, with larger stack frames: for the tests, not the
# benchmarks. The C++ only: the Objective-C side and the allocation
# sampler (a library of its own, put into other programs) are as they are.
if(BLIT_DEV AND BLIT_SANITIZE)
  set(blit_sanitize -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer -D_GLIBCXX_ASSERTIONS -D_GLIBCXX_SANITIZE_VECTOR)
  if(NOT BLIT_OPTIMIZE_DEBUG)
    # (-O1, as the sanitizers' makers advise: unoptimized, the checked
    # program is slow enough that the tests that go by time fail.)
    list(APPEND blit_sanitize -O1)
  endif()
  add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:${blit_sanitize}>")
  add_link_options("$<$<LINK_LANGUAGE:CXX>:-fsanitize=address,undefined>")
endif()
# Races between threads (-DBLIT_TSAN=ON): a read and a write of the same
# memory on two threads with nothing ordering them, a lock taken in two
# orders. The nightly workflow runs the tests that are programs of their own
# (not the driven suites, which a TSan build is too slow for) with it.
if(BLIT_DEV AND BLIT_TSAN)
  if(BLIT_SANITIZE)
    message(FATAL_ERROR "BLIT_TSAN and BLIT_SANITIZE cannot be on together (ThreadSanitizer and AddressSanitizer)")
  endif()
  add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:-fsanitize=thread;-fno-omit-frame-pointer;-O1>")
  add_link_options("$<$<LINK_LANGUAGE:CXX>:-fsanitize=thread>")
endif()
# The lines the tests run (-DBLIT_COVERAGE=ON): gcov's counts, which
# gcovr makes a report of (the nightly workflow's coverage job, weekly).
if(BLIT_DEV AND BLIT_COVERAGE)
  add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:--coverage;-fprofile-update=atomic>")
  add_link_options("$<$<LINK_LANGUAGE:CXX>:--coverage>")
endif()
if(BLIT_NATIVE)
  if(CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64")
    # On macOS GCC cannot tell which Apple chip it is on, and -mcpu=native
    # gives the first one (apple-m1). The chip's name says which.
    set(BLIT_CPU native)
    if(APPLE)
      execute_process(COMMAND sysctl -n machdep.cpu.brand_string OUTPUT_VARIABLE BLIT_CHIP OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
      if(BLIT_CHIP MATCHES "Apple (M[0-9]+)")
        string(TOLOWER "apple-${CMAKE_MATCH_1}" BLIT_CHIP_CPU)
        include(CheckCXXCompilerFlag)
        check_cxx_compiler_flag("-mcpu=${BLIT_CHIP_CPU}" BLIT_HAS_CHIP_CPU)
        if(BLIT_HAS_CHIP_CPU)
          set(BLIT_CPU ${BLIT_CHIP_CPU})
        endif()
      endif()
    endif()
    message(STATUS "blit: -mcpu=${BLIT_CPU}")
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:-mcpu=${BLIT_CPU}>")
  else()
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:-march=native>")
  endif()
endif()
if(BLIT_LTO)
  set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
endif()
if(BLIT_DEV AND BLIT_OPTIMIZE_DEBUG)
  # Exactly Release's flags, and so no -g. Do not combine -g with LTO: on
  # macOS GCC runs dsymutil after linking a -g build, and on these
  # link-time-optimized programs dsymutil (GCC 16.2, Xcode's dsymutil, Nov
  # 2026) never finished and took all the memory the machine had, hundreds
  # of GB, before it was killed. A plain Debug build is -g without LTO,
  # which is fine.
  set(CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_RELEASE}")
  if(BLIT_LTO)
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_DEBUG ON)
  endif()
endif()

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

function(blit_static_runtime target)
  if(BLIT_STATIC_RUNTIME AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_link_options(${target} PRIVATE -static-libstdc++ -static-libgcc)
  endif()
  if(APPLE)
    # Drops unused code, and the LTO bytecode GCC leaves in the output there.
    target_link_options(${target} PRIVATE -Wl,-dead_strip)
  endif()
endfunction()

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

# blit's own libraries, each in its folder under src/ with its
# CMakeLists.txt, from the bottom up: each uses only those below it
# (docs/development.md, Layout), and its folder is an include directory
# of it and of those above it, never of those below. Then the editor:
# App and its features (src/app), and its other files (src/editor). The
# agent (src/agent) is a program of its own, which blit carries.
add_subdirectory(src/base)
add_subdirectory(src/core)
add_subdirectory(src/view)
add_subdirectory(src/syntax)
add_subdirectory(src/lsp)
add_subdirectory(src/archive)
add_subdirectory(src/sign)
add_subdirectory(src/gpu)
add_subdirectory(src/alloc)
add_subdirectory(src/agent)
add_subdirectory(src/app)
add_subdirectory(src/editor)

if(BLIT_DEV)
  # Random edits checked against a plain std::string model, and unit tests.
  add_executable(blit_fuzz tests/fuzz_buffer.cpp src/editor/tree.cpp src/editor/git.cpp src/editor/instance.cpp src/editor/folds.cpp src/editor/tests.cpp src/editor/snippet.cpp src/editor/asm.cpp src/editor/notebook.cpp src/editor/nbview.cpp src/editor/markdown.cpp src/editor/wrap.cpp src/editor/dap.cpp src/editor/look.cpp src/editor/raster.cpp src/editor/diagram.cpp src/editor/flowchart.cpp src/editor/classdiagram.cpp src/editor/sequence.cpp src/editor/pie.cpp src/editor/gantt.cpp src/editor/mindmap.cpp src/editor/wavedrom.cpp)
  target_link_libraries(blit_fuzz PRIVATE blit_core blit_view blit_syntax blit_lsp blit_archive SDL3::SDL3 ZLIB::ZLIB)
  if(NOT WIN32)
    target_compile_definitions(blit_fuzz PRIVATE BLIT_FAKE_SSH="${CMAKE_SOURCE_DIR}/tests/fake-ssh.sh" BLIT_PROFILE_DATA="${CMAKE_SOURCE_DIR}/tests/profile")
  endif()

  # A language server that answers predictably, for the tests and benchmarks
  # (POSIX only, like the client).
  if(NOT WIN32)
    add_executable(blit_fakelsp tests/fake_lsp.cpp)
    target_link_libraries(blit_fakelsp PRIVATE blit_lsp)
    add_dependencies(blit_fuzz blit_fakelsp)
    target_compile_definitions(blit_fuzz PRIVATE BLIT_FAKE_LSP="$<TARGET_FILE:blit_fakelsp>")
    # And a debug adapter (tests/drive/debug.py).
    add_executable(blit_fakedap tests/fake_dap.cpp)
    target_link_libraries(blit_fakedap PRIVATE blit_lsp)
  endif()
  # The timeline model and the VCD reader, against real dumps (tests/drive/wave.py).
  add_executable(blit_timeline_test tests/timeline_test.cpp)
  target_link_libraries(blit_timeline_test PRIVATE blit_core)
  # The ELF reader and address to source, against addr2line (tests/drive/elf.py).
  add_executable(blit_elf_test tests/elf_test.cpp)
  target_link_libraries(blit_elf_test PRIVATE blit_core)
  # OpenEXR files for the reader's tests, written by the vendored OpenEXRCore
  # (tests/drive/images.py), and which SIMD OpenJPH chose here.
  add_executable(blit_exr_fixture tests/exr_fixture.cpp)
  target_link_libraries(blit_exr_fixture PRIVATE blit_openexr)
  target_include_directories(blit_exr_fixture SYSTEM PRIVATE third_party/openexr/external/OpenJPH/src/core/openjph)
  add_dependencies(blit blit_exr_fixture)
  # The ISA tab's readers (src/editor/isa.hpp), against llvm-objdump's, clang's and rocprofv3's outputs (tests/drive/isa.py).
  add_executable(blit_isa_test tests/isa_test.cpp src/editor/isa.cpp src/editor/asm.cpp src/editor/gpuwaves.cpp src/editor/gpusample.cpp src/editor/gpukit.cpp)
  target_link_libraries(blit_isa_test PRIVATE blit_syntax blit_lsp)
  add_executable(blit_trace_test tests/trace_test.cpp src/editor/traceindex.cpp src/editor/tracereaders.cpp src/editor/traceperfetto.cpp src/editor/traceview.cpp src/editor/sysview.cpp)
  target_link_libraries(blit_trace_test PRIVATE blit_lsp blit_core)
  # The fault report's tables, for what QEMU cannot make (tests/drive/faults.py).
  add_executable(blit_fault_test tests/fault_test.cpp)
  target_link_libraries(blit_fault_test PRIVATE blit_core)
  # The size view's map reader and treemap (tests/drive/sizes.py).
  add_executable(blit_sizemap_test tests/sizemap_test.cpp)
  target_link_libraries(blit_sizemap_test PRIVATE blit_core)
  add_executable(blit_livewatch_test tests/livewatch_test.cpp src/editor/livewatch.cpp src/editor/loopback.cpp)
  target_link_libraries(blit_livewatch_test PRIVATE blit_core blit_lsp)
  add_test(NAME livewatch COMMAND blit_livewatch_test)
  # Screen readers: the AT-SPI bridge against a D-Bus server of the test's own (tests/a11y_test.cpp).
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
      pkg_check_modules(BLIT_DBUS_TEST QUIET IMPORTED_TARGET dbus-1)
    endif()
    if(BLIT_DBUS_TEST_FOUND)
      add_executable(blit_a11y_test tests/a11y_test.cpp src/editor/atspi.cpp)
      target_include_directories(blit_a11y_test PRIVATE src/editor src/base)
      target_link_libraries(blit_a11y_test PRIVATE PkgConfig::BLIT_DBUS_TEST ${CMAKE_DL_LIBS} Threads::Threads)
      add_test(NAME a11y COMMAND blit_a11y_test)
    endif()
  endif()
  # Live sharing's transforms, join strings, tokens and listener (tests/drive/share.py drives two blits).
  add_executable(blit_share_test tests/share_test.cpp src/editor/share.cpp src/editor/loopback.cpp)
  target_link_libraries(blit_share_test PRIVATE blit_core blit_lsp blit_monocypher)
  add_test(NAME share_ot COMMAND blit_share_test)
  # Release signatures: SHA-512, SHA-256, Ed25519, SLH-DSA, minisign's files, against signatures Python and OpenSSL made (tests/sign_test.cpp).
  add_executable(blit_sign_test tests/sign_test.cpp)
  target_link_libraries(blit_sign_test PRIVATE blit_sign)
  add_test(NAME sign COMMAND blit_sign_test)
  # The wave tab's protocol decoders, spectrum and logic analysers' captures (tests/wavedecode_test.cpp).
  add_executable(blit_wavedecode_test tests/wavedecode_test.cpp src/editor/wavedecode.cpp src/editor/wavecapture.cpp)
  target_link_libraries(blit_wavedecode_test PRIVATE blit_archive blit_lsp blit_core)
  add_test(NAME wavedecode COMMAND blit_wavedecode_test)
  add_executable(blit_streamplot_test tests/streamplot_test.cpp)
  target_link_libraries(blit_streamplot_test PRIVATE blit_core)
  add_test(NAME streamplot COMMAND blit_streamplot_test)
  add_executable(blit_itm_test tests/itm_test.cpp)
  target_link_libraries(blit_itm_test PRIVATE blit_core)
  add_test(NAME itm COMMAND blit_itm_test)
  add_executable(blit_kconfig_test tests/kconfig_test.cpp)
  target_link_libraries(blit_kconfig_test PRIVATE blit_lsp)
  add_test(NAME kconfig COMMAND blit_kconfig_test)
  add_executable(blit_ioc_test tests/ioc_test.cpp)
  target_link_libraries(blit_ioc_test PRIVATE blit_core)
  add_executable(blit_stackdepth_test tests/stackdepth_test.cpp)
  target_link_libraries(blit_stackdepth_test PRIVATE blit_core)
  add_test(NAME stackdepth COMMAND blit_stackdepth_test)
  add_executable(blit_boardactions_test tests/boardactions_test.cpp)
  target_link_libraries(blit_boardactions_test PRIVATE blit_core)
  add_test(NAME boardactions COMMAND blit_boardactions_test ${CMAKE_SOURCE_DIR}/tests/boardactions)
  add_executable(blit_rtos_test tests/rtos_test.cpp)
  target_link_libraries(blit_rtos_test PRIVATE blit_core)
  add_test(NAME rtos COMMAND blit_rtos_test)
  # The RP2040's and RP2350's PIO: instructions disassembled, state machines read, programs found (tests/pio_test.cpp).
  add_executable(blit_pio_test tests/pio_test.cpp)
  target_link_libraries(blit_pio_test PRIVATE blit_core)
  add_test(NAME pio COMMAND blit_pio_test)
  # llvm-mca's input, options and report (tests/mca_test.cpp).
  add_executable(blit_mca_test tests/mca_test.cpp src/editor/topdown.cpp)
  target_link_libraries(blit_mca_test PRIVATE blit_core blit_lsp)
  add_test(NAME mca COMMAND blit_mca_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/cputune)
  # OpenMP's regions, threads' work and waiting in a profile (tests/openmp_test.cpp).
  add_executable(blit_openmp_test tests/openmp_test.cpp)
  target_link_libraries(blit_openmp_test PRIVATE blit_core blit_lsp SDL3::SDL3)
  add_test(NAME openmp COMMAND blit_openmp_test)
  # A Vivado block design as Markdown and a Mermaid chart (tests/blockdesign_test.cpp).
  add_executable(blit_blockdesign_test tests/blockdesign_test.cpp src/editor/blockdesign.cpp)
  target_link_libraries(blit_blockdesign_test PRIVATE blit_core blit_lsp)
  add_test(NAME blockdesign COMMAND blit_blockdesign_test ${CMAKE_SOURCE_DIR}/tests/blockdesign)
  # blit_base alone: words for sh, trimming, splitting and paths, CSV
  # records, JSON strings (tests/base_test.cpp).
  add_executable(blit_base_test tests/base_test.cpp)
  target_link_libraries(blit_base_test PRIVATE blit_base)
  add_test(NAME base COMMAND blit_base_test)

  # The shell integration's files, built in as src/editor/shell/ has them and
  # written so by a terminal's command (tests/shellint_test.cpp).
  add_executable(blit_shellint_test tests/shellint_test.cpp src/editor/shellint.cpp)
  add_dependencies(blit_shellint_test blit_embed_lists)
  target_include_directories(blit_shellint_test PRIVATE ${CMAKE_BINARY_DIR})
  target_compile_definitions(blit_shellint_test PRIVATE BLIT_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  target_link_libraries(blit_shellint_test PRIVATE blit_base)
  add_test(NAME shellint COMMAND blit_shellint_test)

  # The syntax-aware diff's tokens (tests/syntaxdiff_test.cpp).
  add_executable(blit_syntaxdiff_test tests/syntaxdiff_test.cpp src/editor/syntaxdiff.cpp)
  add_test(NAME syntaxdiff COMMAND blit_syntaxdiff_test)
  # A file written safely: beside itself then in its place, links, read-only
  # files, hard links, a FIFO (tests/safewrite_test.cpp).
  if(NOT WIN32)
    add_executable(blit_safewrite_test tests/safewrite_test.cpp)
    target_link_libraries(blit_safewrite_test PRIVATE blit_core)
    add_test(NAME safewrite COMMAND blit_safewrite_test)
  endif()
  # Firmware libraries: the registries' searches read, the commands that add one (tests/fwlibs_test.cpp).
  add_executable(blit_fwlibs_test tests/fwlibs_test.cpp src/editor/fwlibs.cpp)
  target_link_libraries(blit_fwlibs_test PRIVATE blit_core blit_lsp)
  add_test(NAME fwlibs COMMAND blit_fwlibs_test)
  # An ESP32's partition table and NVS (tests/espparts_test.cpp).
  add_executable(blit_espparts_test tests/espparts_test.cpp src/editor/espparts.cpp)
  target_link_libraries(blit_espparts_test PRIVATE blit_core)
  add_test(NAME espparts COMMAND blit_espparts_test)
  # CAN frames and DBC files (tests/can_test.cpp).
  add_executable(blit_can_test tests/can_test.cpp src/editor/can.cpp)
  target_link_libraries(blit_can_test PRIVATE blit_core)
  add_test(NAME can COMMAND blit_can_test)
  # A chip's SVD: registers whose read changes them, sizes too large to be real, derivedFrom chains (tests/svd_test.cpp).
  add_executable(blit_svd_test tests/svd_test.cpp src/editor/svd.cpp src/editor/xmltree.cpp)
  target_link_libraries(blit_svd_test PRIVATE blit_core)
  add_test(NAME svd COMMAND blit_svd_test)
  # MCUboot's images and slots (tests/mcuboot_test.cpp).
  add_executable(blit_mcuboot_test tests/mcuboot_test.cpp src/editor/mcuboot.cpp)
  target_link_libraries(blit_mcuboot_test PRIVATE blit_core blit_sign)
  add_test(NAME mcuboot COMMAND blit_mcuboot_test)
  # Bench instruments over SCPI (tests/scpi_test.cpp).
  add_executable(blit_scpi_test tests/scpi_test.cpp src/editor/scpi.cpp src/editor/serial.cpp $<$<PLATFORM_ID:Linux>:src/editor/serial_linux.cpp>)
  target_link_libraries(blit_scpi_test PRIVATE blit_core)
  add_test(NAME scpi COMMAND blit_scpi_test)
  # A USB device's descriptors (tests/usbdesc_test.cpp).
  add_executable(blit_usbdesc_test tests/usbdesc_test.cpp src/editor/usbdesc.cpp)
  target_link_libraries(blit_usbdesc_test PRIVATE blit_core)
  add_test(NAME usbdesc COMMAND blit_usbdesc_test)
  # Filesystem images (tests/fsimage_test.cpp).
  add_executable(blit_fsimage_test tests/fsimage_test.cpp src/editor/fsimage.cpp)
  target_link_libraries(blit_fsimage_test PRIVATE blit_core)
  add_test(NAME fsimage COMMAND blit_fsimage_test)
  # ESP-IDF's heap tracing (tests/heaptrace_test.cpp).
  add_executable(blit_heaptrace_test tests/heaptrace_test.cpp src/editor/heaptrace.cpp)
  target_link_libraries(blit_heaptrace_test PRIVATE blit_core)
  add_test(NAME heaptrace COMMAND blit_heaptrace_test)
  # MISRA C through cppcheck: the command and its findings by rule (tests/misra_test.cpp).
  add_executable(blit_misra_test tests/misra_test.cpp src/editor/misra.cpp)
  target_link_libraries(blit_misra_test PRIVATE blit_core)
  add_test(NAME misra COMMAND blit_misra_test)
  # TrustZone's images: the SAU from a CMSIS partition header, the page (tests/trustzone_test.cpp).
  add_executable(blit_trustzone_test tests/trustzone_test.cpp src/editor/trustzone.cpp)
  target_link_libraries(blit_trustzone_test PRIVATE blit_core)
  add_test(NAME trustzone COMMAND blit_trustzone_test)
  # ESP-IDF's ULP programs (tests/ulp_test.cpp).
  add_executable(blit_ulp_test tests/ulp_test.cpp src/editor/ulp.cpp)
  target_link_libraries(blit_ulp_test PRIVATE blit_core)
  add_test(NAME ulp COMMAND blit_ulp_test)
  # Wokwi through wokwi-cli (tests/wokwi_test.cpp).
  add_executable(blit_wokwi_test tests/wokwi_test.cpp src/editor/wokwi.cpp)
  target_link_libraries(blit_wokwi_test PRIVATE blit_core)
  add_test(NAME wokwi COMMAND blit_wokwi_test)
  # Cython's annotation (tests/cython_test.cpp).
  add_executable(blit_cython_test tests/cython_test.cpp src/editor/cython.cpp)
  target_link_libraries(blit_cython_test PRIVATE blit_core)
  add_test(NAME cython COMMAND blit_cython_test)
  # A Python program's asyncio tasks (tests/pyasync_test.cpp).
  add_executable(blit_pyasync_test tests/pyasync_test.cpp src/editor/pyasync.cpp)
  target_link_libraries(blit_pyasync_test PRIVATE blit_core)
  add_test(NAME pyasync COMMAND blit_pyasync_test)
  # A Python project's import graph and import-linter contracts (tests/pyimportgraph_test.cpp).
  add_executable(blit_pyimportgraph_test tests/pyimportgraph_test.cpp src/editor/pyimportgraph.cpp)
  target_link_libraries(blit_pyimportgraph_test PRIVATE blit_core)
  add_test(NAME pyimportgraph COMMAND blit_pyimportgraph_test)
  # A regular expression tried with Python's re (tests/regextest_test.cpp).
  add_executable(blit_regextest_test tests/regextest_test.cpp src/editor/regextest.cpp)
  target_link_libraries(blit_regextest_test PRIVATE blit_core)
  add_test(NAME regextest COMMAND blit_regextest_test)
  # A MATLAB toolbox's identifier, version and pages (tests/mltbx_test.cpp).
  add_executable(blit_mltbx_test tests/mltbx_test.cpp src/editor/mltbx.cpp)
  target_link_libraries(blit_mltbx_test PRIVATE blit_core)
  add_test(NAME mltbx COMMAND blit_mltbx_test)
  # A Simulink model read without Simulink (tests/slx_test.cpp).
  add_executable(blit_slx_test tests/slx_test.cpp src/editor/slx.cpp src/editor/xmltree.cpp)
  target_link_libraries(blit_slx_test PRIVATE blit_archive blit_lsp blit_core)
  add_test(NAME slx COMMAND blit_slx_test)
  # Readers of files from anywhere given files made to hurt them: HTML, XML and SVD nested or sized past reason (tests/untrusted_test.cpp).
  add_executable(blit_untrusted_test tests/untrusted_test.cpp src/editor/htmldoc.cpp src/editor/xmltree.cpp src/editor/svd.cpp)
  target_link_libraries(blit_untrusted_test PRIVATE blit_lexbor blit_core)
  add_test(NAME untrusted COMMAND blit_untrusted_test)
  # A project's fuzz targets: their kind, command, progress and crashes (tests/libfuzz_test.cpp).
  add_executable(blit_libfuzz_test tests/libfuzz_test.cpp src/editor/libfuzz.cpp)
  target_link_libraries(blit_libfuzz_test PRIVATE blit_core)
  add_test(NAME libfuzz COMMAND blit_libfuzz_test)
  # A paused program's threads grouped by stack, its locks and their holders (tests/hungstacks_test.cpp).
  add_executable(blit_hungstacks_test tests/hungstacks_test.cpp src/editor/hungstacks.cpp)
  target_link_libraries(blit_hungstacks_test PRIVATE blit_core)
  add_test(NAME hungstacks COMMAND blit_hungstacks_test)
  # A Verilator warning waived in the source or a .vlt (tests/lintwaive_test.cpp).
  add_executable(blit_lintwaive_test tests/lintwaive_test.cpp src/editor/lintwaive.cpp)
  target_link_libraries(blit_lintwaive_test PRIVATE blit_core)
  add_test(NAME lintwaive COMMAND blit_lintwaive_test)
  # Keys and tokens in a diff, and gitleaks' report (tests/secretscan_test.cpp).
  add_executable(blit_secretscan_test tests/secretscan_test.cpp src/editor/secretscan.cpp)
  target_link_libraries(blit_secretscan_test PRIVATE blit_lsp blit_core)
  add_test(NAME secretscan COMMAND blit_secretscan_test)
  # GitHub Actions workflows' jobs, actionlint's and act's commands (tests/ghactions_test.cpp).
  add_executable(blit_ghactions_test tests/ghactions_test.cpp src/editor/ghactions.cpp)
  target_link_libraries(blit_ghactions_test PRIVATE blit_core)
  add_test(NAME ghactions COMMAND blit_ghactions_test)
  # osv-scanner's and pip-audit's reports, a package's line (tests/vulnscan_test.cpp).
  add_executable(blit_vulnscan_test tests/vulnscan_test.cpp src/editor/vulnscan.cpp)
  target_link_libraries(blit_vulnscan_test PRIVATE blit_lsp blit_core)
  add_test(NAME vulnscan COMMAND blit_vulnscan_test ${CMAKE_SOURCE_DIR}/tests/vulnscan)
  # The files a change reaches, for the tests it touches (tests/testpick_test.cpp).
  add_executable(blit_testpick_test tests/testpick_test.cpp src/editor/testpick.cpp)
  target_link_libraries(blit_testpick_test PRIVATE blit_core)
  add_test(NAME testpick COMMAND blit_testpick_test)
  # Verilator's profiles read: verilator_profcfunc's and verilator_gantt's (tests/simprof_test.cpp).
  add_executable(blit_simprof_test tests/simprof_test.cpp src/editor/simprof.cpp)
  target_link_libraries(blit_simprof_test PRIVATE blit_core)
  add_test(NAME simprof COMMAND blit_simprof_test ${CMAKE_SOURCE_DIR}/tests/simprof)
  # FuseSoC's cores and Bender's packages read, a target's files (tests/hdlpkg_test.cpp).
  # Documentation comments from signatures (tests/docstub_test.cpp).
  add_executable(blit_docstub_test tests/docstub_test.cpp src/editor/docstub.cpp)
  add_test(NAME docstub COMMAND blit_docstub_test)
  add_executable(blit_hdlpkg_test tests/hdlpkg_test.cpp src/editor/hdlpkg.cpp src/editor/svregress.cpp)
  target_link_libraries(blit_hdlpkg_test PRIVATE blit_lsp blit_core)
  add_test(NAME hdlpkg COMMAND blit_hdlpkg_test ${CMAKE_SOURCE_DIR}/tests/hdlpkg)
  # C++20 module units read, the module graph (tests/cxxmodules_test.cpp).
  add_executable(blit_cxxmodules_test tests/cxxmodules_test.cpp)
  target_link_libraries(blit_cxxmodules_test PRIVATE blit_lsp blit_core)
  add_test(NAME cxxmodules COMMAND blit_cxxmodules_test ${CMAKE_SOURCE_DIR}/tests/cxxmodules)
  # PGO and BOLT: CMake's cache, the script, the times (tests/pgo_test.cpp).
  add_executable(blit_pgo_test tests/pgo_test.cpp src/editor/pgo.cpp)
  target_link_libraries(blit_pgo_test PRIVATE blit_core)
  add_test(NAME pgo COMMAND blit_pgo_test)
  # SPICE: ngspice's raw files, the VCD, the page (tests/spice_test.cpp).
  add_executable(blit_spice_test tests/spice_test.cpp src/editor/spice.cpp)
  target_link_libraries(blit_spice_test PRIVATE blit_core)
  add_test(NAME spice COMMAND blit_spice_test ${CMAKE_SOURCE_DIR}/tests/spice)
  # KiCad: the schematic's nets as kicad-cli's, the pins against an .ioc (tests/kicad_test.cpp).
  add_executable(blit_kicad_test tests/kicad_test.cpp src/editor/kicad.cpp)
  target_link_libraries(blit_kicad_test PRIVATE blit_core)
  add_test(NAME kicad COMMAND blit_kicad_test ${CMAKE_SOURCE_DIR}/tests/kicad)
  # CPU energy (RAPL): perf stat's lines, the page (tests/rapl_test.cpp).
  add_executable(blit_rapl_test tests/rapl_test.cpp src/editor/rapl.cpp)
  target_link_libraries(blit_rapl_test PRIVATE blit_core)
  add_test(NAME rapl COMMAND blit_rapl_test)
  # Mutation testing: mutmut's results, mutation-testing-elements reports (tests/mutation_test.cpp).
  add_executable(blit_mutation_test tests/mutation_test.cpp src/editor/mutation.cpp)
  target_link_libraries(blit_mutation_test PRIVATE blit_core blit_lsp)
  add_test(NAME mutation COMMAND blit_mutation_test ${CMAKE_SOURCE_DIR}/tests/mutation)
  # ESP32 secure boot and flash encryption (tests/secboot_test.cpp).
  add_executable(blit_secboot_test tests/secboot_test.cpp src/editor/secboot.cpp)
  target_link_libraries(blit_secboot_test PRIVATE blit_core)
  add_test(NAME secboot COMMAND blit_secboot_test)
  # LaTeX and Typst: roots, builds, SyncTeX read, their problems (tests/tex_test.cpp).
  add_executable(blit_tex_test tests/tex_test.cpp src/editor/tex.cpp)
  target_link_libraries(blit_tex_test PRIVATE blit_syntax blit_core)
  add_test(NAME tex COMMAND blit_tex_test)
  # Vitis HLS's reports, projects and steps (tests/hls_test.cpp).
  add_executable(blit_hls_test tests/hls_test.cpp src/editor/hls.cpp)
  target_link_libraries(blit_hls_test PRIVATE blit_core)
  add_test(NAME hls COMMAND blit_hls_test ${CMAKE_SOURCE_DIR}/tests/hls)
  # Arrays compared, Triton's kernels, kernel tuning sweeps, rocprofv3's CSV across ranks (tests/gpumore_test.cpp).
  add_executable(blit_gpumore_test tests/gpumore_test.cpp src/editor/arraycmp.cpp src/editor/triton.cpp src/editor/gpukit.cpp src/editor/isa.cpp src/editor/asm.cpp src/editor/tracecsv.cpp src/editor/traceindex.cpp)
  target_link_libraries(blit_gpumore_test PRIVATE blit_syntax blit_core blit_lsp SDL3::SDL3)
  add_test(NAME gpumore COMMAND blit_gpumore_test)
  # A machine's CPUs, caches and NUMA nodes, and where a profile's threads ran (tests/topology_test.cpp).
  add_executable(blit_topology_test tests/topology_test.cpp)
  target_link_libraries(blit_topology_test PRIVATE blit_core blit_lsp SDL3::SDL3)
  add_test(NAME topology COMMAND blit_topology_test)
  add_executable(blit_emb_test tests/emb_test.cpp src/editor/embcheck.cpp)
  target_link_libraries(blit_emb_test PRIVATE blit_core blit_lsp)
  add_test(NAME emb COMMAND blit_emb_test)
  add_test(NAME ioc COMMAND blit_ioc_test ${CMAKE_SOURCE_DIR}/tests/stm32)
  # C and C++ text: types shortened, candidates, fix-its, layouts, macros, CMake's cache and genexes (src/core/cxxtext.hpp).
  add_executable(blit_cxxtext_test tests/cxxtext_test.cpp)
  target_link_libraries(blit_cxxtext_test PRIVATE blit_core)
  add_test(NAME cxxtext COMMAND blit_cxxtext_test)
  add_executable(blit_sv_test tests/sv_test.cpp src/editor/svconfig.cpp src/editor/svregress.cpp src/editor/svlog.cpp src/editor/svcov.cpp src/editor/svuvm.cpp src/editor/svreg.cpp src/editor/svxtrace.cpp src/editor/filelist.cpp src/editor/hdlindex.cpp src/editor/vhdlindex.cpp src/editor/hdlexpr.cpp src/editor/xmltree.cpp)
  target_link_libraries(blit_sv_test PRIVATE blit_lsp)
  add_test(NAME svparse COMMAND blit_sv_test)

  enable_testing()
  add_test(NAME fuzz COMMAND blit_fuzz 100 600)
  # A suite of tests/drive/ (Python, driving blit --drive), labelled
  # "drive" (ctest -LE drive: the tests that are programs of their own): run by
  # tests/drive/run.py, 77 when it could not run here. With PARTS N, a long
  # suite is N tests, SUITE:1/N to SUITE:N/N, that run at once and together
  # are the whole suite (run.py --part): ctest -R SUITE still runs it all.
  find_program(BLIT_PYTHON NAMES python3 REQUIRED)
  # The manual against the source: links, the command menu's keys, settings,
  # command-line options and pictures (tests/docs_check.py; nothing is run).
  add_test(NAME docs COMMAND ${BLIT_PYTHON} ${CMAKE_SOURCE_DIR}/tests/docs_check.py)
  function(blit_drive_test name)
    cmake_parse_arguments(arg "" "PARTS" "" ${ARGN})
    if(arg_PARTS)
      foreach(k RANGE 1 ${arg_PARTS})
        add_test(NAME ${name}:${k}/${arg_PARTS} COMMAND ${BLIT_PYTHON} ${CMAKE_SOURCE_DIR}/tests/drive/run.py ${name} $<TARGET_FILE:blit> --part ${k}/${arg_PARTS})
        set_tests_properties(${name}:${k}/${arg_PARTS} PROPERTIES SKIP_RETURN_CODE 77 LABELS drive)
      endforeach()
    else()
      add_test(NAME ${name} COMMAND ${BLIT_PYTHON} ${CMAKE_SOURCE_DIR}/tests/drive/run.py ${name} $<TARGET_FILE:blit>)
      set_tests_properties(${name} PROPERTIES SKIP_RETURN_CODE 77 LABELS drive)
    endif()
  endfunction()
  if(NOT WIN32)
    # Tabs and splits through scripted mouse and key events (skipped where
    # the default font's cell size is not the one its positions assume).
    blit_drive_test(splits)
    blit_drive_test(windows)
    # More windows as real windows of an X server (Xvfb), not --offscreen:
    # closing one destroys it (tests/xwindows.py; skipped with no Xvfb).
    add_test(NAME xwindows COMMAND ${BLIT_PYTHON} ${CMAKE_SOURCE_DIR}/tests/xwindows.py $<TARGET_FILE:blit>)
    set_tests_properties(xwindows PROPERTIES SKIP_RETURN_CODE 77 LABELS drive)
    blit_drive_test(zoom)
    # Git, end to end, in scratch repositories with a server that is a
    # folder beside them (skipped where there is no git).
    blit_drive_test(git)
    # Modal editing through the real event handlers.
    blit_drive_test(modal)
    # Language servers through the editor, against the test server beside it.
    # (The longest suites, about 5 minutes each on GitHub's machines, in two
    # parts that run at once: lsp, remote, keys, debug.)
    blit_drive_test(lsp PARTS 2)
    # C and C++ around the build: one file compiled, the compiler's output read closely, macros, layouts, includes, CMake, Conan and vcpkg, ELF files.
    blit_drive_test(cxx)
    blit_drive_test(look)
    blit_drive_test(desktop)
    # The file tree and the disk: watched, rows chosen, trashed, dragged into folders.
    blit_drive_test(tree)
    # A folder as text: edited, and saving it does what the edit asks (here and through an agent).
    blit_drive_test(dired)
    # The settings screen, written into init.lua.
    blit_drive_test(settings)
    # Updates, against a release made in a scratch folder (file:// URLs).
    blit_drive_test(update)
    # Dev containers, with a stand-in for docker.
    blit_drive_test(container)
    # The status bar's parts and clicks, a language with no colours, the window's title.
    blit_drive_test(status)
    # Which language a file is, what init.lua says of languages, and the ones built in.
    blit_drive_test(langs)
    blit_drive_test(find)
    # Go to file's preview and ranking, pinned files, the tree's marks, reveal and type-ahead.
    blit_drive_test(finding)
    # Search in files' toggles and scopes, vendored code, the quickfix list, pickaxe, ast-grep, test and binding files.
    blit_drive_test(search)
    blit_drive_test(shape)
    blit_drive_test(edit)
    blit_drive_test(testing)
    blit_drive_test(lua)
    blit_drive_test(start)
    blit_drive_test(targets)
    blit_drive_test(toolwindows)
    blit_drive_test(session)
    blit_drive_test(build)
    # A folder's own tasks (.blit/tasks.json): variables, long tasks, Stop, the Lua events, notifications.
    blit_drive_test(tasks)
    # blit asked from outside (--remote-*, `blit -`), cloned folders held back until trusted, messages muted, blit's own state.
    blit_drive_test(control)
    # Vulkan's and Metal's validation messages as problems, and the spec's statements of VUIDs.
    blit_drive_test(validation)
    blit_drive_test(buildtools)
    # How far a flash or an FPGA's load has got, from the engines' output replayed (tests/replay.sh).
    blit_drive_test(progress)
    # Engines run with no terminal tab, here and there (tests/fake-ssh.sh): lines, JSON lines, a time limit, a cancel, which.
    blit_drive_test(engine)
    blit_drive_test(problems)
    blit_drive_test(markdown)
    # A notebook's view beside its script (skipped with no python3 to write the notebooks).
    blit_drive_test(notebook)
    blit_drive_test(images)
    blit_drive_test(remote PARTS 2)
    blit_drive_test(agent)
    blit_drive_test(profile)
    blit_drive_test(profviews)
    blit_drive_test(term)
    # (Recording a profile, watching programs in a terminal and taking in a
    # notebook's 20 MB of output go by time: run alone, they are not slowed
    # by another suite on a busy machine.)
    set_tests_properties(profile term notebook PROPERTIES RUN_SERIAL TRUE)
    blit_drive_test(keys PARTS 2)
    blit_drive_test(table)
    blit_drive_test(data)
    blit_drive_test(workbench)
    blit_drive_test(compute)
  blit_drive_test(gpurecord)
  blit_drive_test(isa)
  blit_drive_test(gpu)
  blit_drive_test(trace)
  blit_drive_test(install)
  blit_drive_test(toasts)
  blit_drive_test(surface)
  blit_drive_test(hdl)
    blit_drive_test(debug PARTS 2)
    # Questions asked of a recording (gdb's record, rr's replay): where a value came from, a logpoint over the whole run; rr's chaos mode until a run fails; the first NaN stopped at.
    blit_drive_test(recording)
    # The project's shape: what changes together, the dependency matrix, the architecture against its sketch, hotspots, docs that stay true.
    blit_drive_test(arch)
    blit_drive_test(locate)
    blit_drive_test(runs)
    # The probe and port picker: USB devices named, the board object written, here and on another machine.
    blit_drive_test(probes)
    # Flashing: each tool's command line, its progress, only if changed, the chord, the Boards view, here and on another machine.
    blit_drive_test(flash)
    # Boards on the debug door: each preset, F5 flashing first and running to main, attaching; against QEMU's Cortex-M3.
    blit_drive_test(boards)
    # Serial monitor tabs, on a pseudo-terminal standing in for a board: what comes and goes, times, hex, a reset's gap, flashing, the picker.
    blit_drive_test(serial)
    # A board's RTT channels, semihosting and defmt as tabs, through stand-ins for OpenOCD, pyOCD, J-Link and probe-rs; on QEMU's Cortex-M3 where it is here.
    blit_drive_test(rtt)
    # ESP-IDF's and PlatformIO's projects: found, their SDK found without its export script, what is missing said, Flash and Monitor through blit's own.
    blit_drive_test(firmware)
    # Board and bench tools beside the firmware: an ESP32's partition table and NVS, through stand-ins.
    blit_drive_test(bench)
    # The project's Python: found for each project and subproject, and what takes it.
    blit_drive_test(python)
    # MATLAB: .m told from Objective-C's, its server told the MATLAB found, its tasks, a run's problems and figures, MAT-files as tables, live scripts (a stand-in for matlab, tests/fake-matlab.sh).
    blit_drive_test(matlab)
    # Characters of more than one code point (marks, emoji sequences, flags) and of other widths.
    blit_drive_test(unicode)
    # Waveforms: the timeline model and the VCD reader, on dumps from Icarus, Verilator, Yosys and pyvcd.
    blit_drive_test(wave)
    # The wave tab: a dump's waves, its keys, radixes, markers, groups, the view kept, its tiles' pixels.
    blit_drive_test(wavetab)
    # Simulation runs: Verilator, Icarus and SymbiYosys tasks opening the dump they wrote; the last run's waves on gW.
    blit_drive_test(simrun)
    # SystemVerilog verification: simulation configurations, regressions, logs, assertions, coverage, UVM, constraints, register maps, X traced back (stand-in simulators).
    blit_drive_test(sv)
    # The ELF reader and address to source against addr2line (tests/drive/elf.py),
    # and crash dumps in a run's output decoded in place (tests/drive/crash.py).
    blit_drive_test(elf)
    blit_drive_test(crash)
    # The fault report: Cortex-M and RISC-V faults on QEMU, and the tables for what it cannot make.
    blit_drive_test(faults)
    blit_drive_test(sizes)
    blit_drive_test(fwimages)
    blit_drive_test(power)
    # STM32CubeMX projects: a .ioc's pins in their package's places, its clocks, a pin assigned and labelled, CubeMX's code generator.
    blit_drive_test(cubemx)
    # Device actions without a session: erase, reset, option bytes and eFuses, what cannot be undone refused.
    blit_drive_test(actions)
    blit_drive_test(share)
    # Batch jobs on Slurm: sbatch, squeue and scontrol stand-ins, the Build tab's Jobs, an array's tasks folded, what Slurm prints parsed.
    blit_drive_test(slurm)
    # The document library: PDFs indexed and searched, K on a register's name opening its page, DOCID#page=N links (skipped with no PDF text reader).
    blit_drive_test(library)
    # blit's own crashes (crash.reports): written down, offered at the next start, opened with their frames named; off, nothing.
    blit_drive_test(owncrash)
    # Every suite sees the dark appearance, whatever the machine is set to
    # (GitHub's machines are light), and the cell macOS's own font has at
    # 13 pt (16 x 31 pixels at twice the density), whatever fonts the
    # machine has: the cases' mouse positions, rows and corners are for it.
    # And Python, which runs the driven suites, leaves a C locale as it is:
    # otherwise it makes it C.UTF-8 for every program the suite starts (PEP
    # 538), and a compiler run from a case writes curly quotes where the
    # machine's own locale has straight ones.
    get_property(blit_tests DIRECTORY PROPERTY TESTS)
    set(blit_test_env BLIT_APPEARANCE=dark PYTHONCOERCECLOCALE=0 BLIT_NO_OPEN=1 BLIT_SUDO=/usr/bin/false)
    if(NOT APPLE)
      list(APPEND blit_test_env BLIT_CELL=16x31)
    endif()
    set_tests_properties(${blit_tests} PROPERTIES ENVIRONMENT "${blit_test_env}")
    # How long a test may run before ctest stops it and fails it, so that a
    # test that hangs fails and the run goes on: a program, BLIT_TEST_TIMEOUT
    # seconds; a driven suite, four times that (and each of its tests has a
    # limit of its own, tests/drive/drive.py's TEST_TIMEOUT). Three times as
    # long in a sanitizer's or coverage's build. (Many times what any takes
    # on GitHub's machines: .github/ci/test-seconds-*.txt. ctest --timeout
    # does not change a test's TIMEOUT: set BLIT_TEST_TIMEOUT.)
    set(BLIT_TEST_TIMEOUT 300 CACHE STRING "Seconds a test program may run before ctest fails it (a driven suite: four times as long)")
    set(blit_timeout ${BLIT_TEST_TIMEOUT})
    if(BLIT_SANITIZE OR BLIT_TSAN OR BLIT_COVERAGE)
      math(EXPR blit_timeout "${blit_timeout} * 3")
    endif()
    math(EXPR blit_drive_timeout "${blit_timeout} * 4")
    foreach(t ${blit_tests})
      get_test_property(${t} LABELS labels)
      if("drive" IN_LIST labels)
        set_tests_properties(${t} PROPERTIES TIMEOUT ${blit_drive_timeout})
      else()
        set_tests_properties(${t} PROPERTIES TIMEOUT ${blit_timeout})
      endif()
    endforeach()
  endif()

  # Benchmark tools (POSIX only). See bench/run.sh.
  if(NOT WIN32)
    add_executable(blit_bench bench/bench.cpp src/editor/git.cpp)
    target_link_libraries(blit_bench PRIVATE blit_view blit_syntax blit_lsp)
    add_dependencies(blit_bench blit_fakelsp)
    target_compile_definitions(blit_bench PRIVATE BLIT_FAKE_LSP="$<TARGET_FILE:blit_fakelsp>")

    # Reference point for startup time: an SDL_GPU program that draws nothing.
    add_executable(blit_null bench/null_app.cpp)
    target_link_libraries(blit_null PRIVATE SDL3::SDL3)
    blit_static_runtime(blit_null)
  endif()
endif()

# src/app/app.hpp, which about 185 of the editor's files include (each App
# feature's), parsed once rather than in each (-DBLIT_PCH=ON): its own
# files, app*.cpp and main.cpp, get it precompiled; the others, which do not
# all include it, compile as before. (ccache is told the sloppiness it
# needs to cache them, above.)
if(BLIT_PCH)
  get_target_property(blit_sources blit SOURCES)
  foreach(f ${blit_sources})
    get_filename_component(n ${f} NAME)
    if(NOT n MATCHES "^(app[a-z0-9_]*|main)\\.cpp$")
      set_source_files_properties(${f} TARGET_DIRECTORY blit PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
    endif()
  endforeach()
  target_precompile_headers(blit PRIVATE src/app/app.hpp)
endif()

# Every program a test that is not driven runs (ctest -LE drive: the unit
# tests and blit_fuzz, with the fake servers they start), built by
# `cmake --build BUILD --target blit_unit_tests` without the editor (the
# nightly's ThreadSanitizer job).
if(BLIT_DEV)
  get_property(blit_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
  list(FILTER blit_targets INCLUDE REGEX "^blit_(.*_test|fuzz|fake.*|exr_fixture)$")
  add_custom_target(blit_unit_tests)
  add_dependencies(blit_unit_tests ${blit_targets})
endif()

# The editor's files that a test program, blit_fuzz or blit_bench also
# lists, compiled once, as the editor's (its definitions, include folders
# and options), into blit_shared: the editor takes every object, as if it
# listed them, and the others link blit_shared_lib, which gives each only
# the objects it uses. The agent's are not among them: they are compiled
# with BLIT_AGENT.
if(BLIT_DEV)
  # (Each compared by its full path: the editor's are named from src/app
  # and src/editor, the others' from here.)
  get_target_property(blit_sources blit SOURCES)
  get_target_property(blit_dir blit SOURCE_DIR)
  set(blit_full)
  foreach(f ${blit_sources})
    cmake_path(ABSOLUTE_PATH f BASE_DIRECTORY ${blit_dir} NORMALIZE OUTPUT_VARIABLE full)
    list(APPEND blit_full ${full})
  endforeach()
  get_property(blit_users DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
  list(FILTER blit_users INCLUDE REGEX "^blit_(.*_test|fuzz|bench)$")
  set(blit_shared_sources)
  foreach(t ${blit_users})
    get_target_property(ts ${t} SOURCES)
    set(mine)
    foreach(f ${ts})
      cmake_path(ABSOLUTE_PATH f BASE_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} NORMALIZE OUTPUT_VARIABLE full)
      if(full IN_LIST blit_full)
        list(APPEND mine ${f})
        list(APPEND blit_shared_sources ${full})
      endif()
    endforeach()
    if(mine)
      list(REMOVE_ITEM ts ${mine})
      set_property(TARGET ${t} PROPERTY SOURCES ${ts})
      target_link_libraries(${t} PRIVATE blit_shared_lib)
    endif()
  endforeach()
  list(REMOVE_DUPLICATES blit_shared_sources)
  if(blit_shared_sources)
    get_target_property(blit_libs blit LINK_LIBRARIES)
    add_library(blit_shared OBJECT ${blit_shared_sources})
    target_compile_definitions(blit_shared PRIVATE $<TARGET_PROPERTY:blit,COMPILE_DEFINITIONS>)
    target_include_directories(blit_shared PRIVATE $<TARGET_PROPERTY:blit,INCLUDE_DIRECTORIES>)
    target_compile_options(blit_shared PRIVATE $<TARGET_PROPERTY:blit,COMPILE_OPTIONS>)
    target_link_libraries(blit_shared PRIVATE ${blit_libs})
    list(REMOVE_ITEM blit_full ${blit_shared_sources})
    set_property(TARGET blit PROPERTY SOURCES ${blit_full} $<TARGET_OBJECTS:blit_shared>)
    add_library(blit_shared_lib STATIC $<TARGET_OBJECTS:blit_shared>)
    target_link_libraries(blit_shared_lib INTERFACE ${blit_libs})
    # (And the editor's folders, for the headers of the files it has.)
    target_include_directories(blit_shared_lib INTERFACE ${CMAKE_SOURCE_DIR}/src/app ${CMAKE_SOURCE_DIR}/src/editor)
  endif()
endif()

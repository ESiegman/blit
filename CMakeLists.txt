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
option(BLIT_PCH "Precompile src/app.hpp for the editor's App files (a faster full build)" OFF)
option(BLIT_WERROR "Make the compiler's warnings errors in blit's own sources (CI)" OFF)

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

# The GPU: Metal on Apple's systems, Vulkan elsewhere (src/gpu.h). The
# Metal side is Objective-C, which needs Apple's compiler (GCC cannot read
# Apple's framework headers); it talks to the rest through a C interface,
# so the two compilers' C++ libraries never meet. It is left out of
# link-time optimization: the two compilers' LTO objects do not mix.
# Image files are read there too, by the system's ImageIO (src/picture.h),
# SVG by AppKit, PDFs' text, links and outline by PDFKit. Elsewhere the
# Vulkan side is C++ like the rest, makes the window's surface through SDL,
# and links the Vulkan loader.
find_package(SDL3 REQUIRED CONFIG)
if(APPLE)
  if(NOT CMAKE_OBJC_COMPILER)
    set(CMAKE_OBJC_COMPILER /usr/bin/clang)
  endif()
  enable_language(OBJC)
  if(BLIT_DEV AND BLIT_OPTIMIZE_DEBUG)
    set(CMAKE_OBJC_FLAGS_DEBUG "${CMAKE_OBJC_FLAGS_RELEASE}")
  endif()
  # (Objective-C whatever C's compiler is: once C is on too, CMake would
  # give the .m files to it, and GCC, which a Homebrew build sets, cannot
  # read the SDK's headers.)
  set_source_files_properties(src/gpu_metal.m src/picture_mac.m src/macapp.m src/emoji_mac.m src/spell_mac.m src/watch_mac.m PROPERTIES LANGUAGE OBJC)
  add_library(blit_gpu STATIC src/gpu_metal.m src/picture_mac.m src/macapp.m src/spell_mac.m src/watch_mac.m)
  target_compile_options(blit_gpu PRIVATE -fobjc-arc -Wall -Wextra)
  target_link_libraries(blit_gpu PUBLIC "-framework Metal" "-framework QuartzCore" "-framework Foundation" "-framework CoreGraphics" "-framework ImageIO" "-framework AppKit" "-framework PDFKit" "-framework CoreServices")
  # (blit.app's notifications, src/macapp.m: a task that ended behind another window.)
  target_link_libraries(blit_gpu PUBLIC "-framework UserNotifications")
  set_target_properties(blit_gpu PROPERTIES INTERPROCEDURAL_OPTIMIZATION OFF)
else()
  # Vulkan's C headers are vendored (third_party/vulkan-headers: 1.4.363,
  # Apache-2.0 or MIT), as new as the backend asks for whatever the system
  # has; the loader is the system's.
  find_library(BLIT_VULKAN_LOADER NAMES vulkan libvulkan.so.1 REQUIRED)
  add_library(blit_gpu STATIC src/gpu_vulkan.cpp src/picture_linux.cpp)
  target_include_directories(blit_gpu SYSTEM PUBLIC third_party/vulkan-headers/include)
  target_link_libraries(blit_gpu PUBLIC ${BLIT_VULKAN_LOADER} SDL3::SDL3 blit_base)
  # Without link-time optimization here too, as on a Mac: GCC 16.2's got a
  # test in picture_linux.cpp wrong (Nov 2026: `w <= 0` with w = 240 came out
  # true, and an SVG asked for at 240 x 180 was drawn 1 x 1), and nothing in
  # these two files gains from it. (The build type's own setting, which a
  # Debug build compiled like a release has on, wins over the plain one.)
  set_target_properties(blit_gpu PROPERTIES INTERPROCEDURAL_OPTIMIZATION OFF INTERPROCEDURAL_OPTIMIZATION_DEBUG OFF INTERPROCEDURAL_OPTIMIZATION_RELEASE OFF)
  # Pictures (src/picture_linux.cpp): PNG, JPEG, GIF and WebP by their own
  # libraries, linked in (small, and nothing at startup); SVG by librsvg,
  # drawing through cairo, loaded when first wanted (they bring GLib and
  # much more): only its headers are needed to build, and without them
  # blit builds without SVG. PDFs are read by poppler's programs (pdfinfo,
  # pdftoppm, pdftotext, pdftohtml), run apart: poppler is GPL, and is not
  # loaded into blit (the owner's answer 40).
  find_package(PNG REQUIRED)
  find_package(GIF REQUIRED)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(BLIT_PICTURES REQUIRED IMPORTED_TARGET libturbojpeg libwebp libwebpdemux)
  target_link_libraries(blit_gpu PUBLIC PNG::PNG GIF::GIF PkgConfig::BLIT_PICTURES ${CMAKE_DL_LIBS})
  pkg_check_modules(BLIT_RSVG librsvg-2.0 cairo)
  if(BLIT_RSVG_FOUND)
    target_include_directories(blit_gpu SYSTEM PRIVATE ${BLIT_RSVG_INCLUDE_DIRS})
    target_compile_definitions(blit_gpu PRIVATE BLIT_HAVE_RSVG=1)
  else()
    message(STATUS "librsvg's headers not found: building without SVG")
  endif()
endif()
target_include_directories(blit_gpu PUBLIC src)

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

# What every other library may use, and which uses none of them: JSON, the
# patterns of tree-sitter's predicates, shell quoting, string, path and CSV
# helpers, starting programs. The libraries above it form layers, each using
# only those below it (CMakeLists.txt's links; .github/ci/layers.py checks
# the includes of each library's sources against them).
add_library(blit_base STATIC src/json.cpp src/match.cpp src/shell.cpp src/strutil.cpp src/csv.cpp src/process.cpp src/mainqueue.cpp)
target_include_directories(blit_base PUBLIC src)
target_link_libraries(blit_base PUBLIC Threads::Threads)

# Text storage, editing and settings: no SDL, no GPU.
add_library(blit_core STATIC src/cxxtext.cpp src/buffer.cpp src/safewrite.cpp src/missing.cpp src/editor.cpp src/undo.cpp src/paste.cpp src/calc.cpp src/encoding.cpp src/hexrows.cpp src/config.cpp src/vim.cpp src/regex.cpp src/fuzzy.cpp src/finder.cpp src/filewatch.cpp src/keymap.cpp src/job.cpp src/threads.cpp src/buildscan.cpp src/buildvalidation.cpp src/buildmatch.cpp src/buildtools.cpp src/buildtests.cpp src/buildprogress.cpp src/buildread.cpp src/remarks.cpp src/memview.cpp src/dot.cpp src/vcpkgstate.cpp)
# MATLAB (milestone 25): its .m files, the MATLAB here, its errors in a run's output.
target_sources(blit_core PRIVATE src/matlab.cpp src/buildmatlab.cpp)
target_include_directories(blit_core PUBLIC src)
target_link_libraries(blit_core PUBLIC blit_base Threads::Threads)
# Timelines and waveforms: lanes of changes, and dumps read into them
# (knowing no window, so that the agent can carry them later).
target_sources(blit_core PRIVATE src/timeline.cpp src/wave.cpp src/waveila.cpp src/waveanalog.cpp src/wavewire.cpp)
# ELF files and address to source from their DWARF, and the fault report's
# tables (also knowing no window).
target_sources(blit_core PRIVATE src/elf.cpp src/addrsrc.cpp src/crashscan.cpp src/fault.cpp src/sizemap.cpp src/fwimage.cpp src/streamplot.cpp src/itm.cpp src/ioc.cpp src/stackdepth.cpp src/boardactions.cpp src/rtos.cpp src/pio.cpp src/mca.cpp)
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
target_link_libraries(blit_core PUBLIC blit_fst)
target_sources(blit_core PRIVATE src/wavefst.cpp)
# SQLite (third_party/sqlite: the 3.54.1 amalgamation, as sqlite.org gives
# it), compiled as C, optimized in every build and out of link-time
# optimization as libfst is. Read only and from worker threads: no loadable
# extensions, no memory counting, a connection one thread's at a time;
# FTS5 for the document library's full-text index (doclib.cpp).
# Monocypher (third_party/monocypher: 4.0.3, BSD 2-Clause or CC0): the
# Ed25519 arithmetic and BLAKE2b that check a release's signature
# (src/sign.cpp), compiled in.
add_library(blit_monocypher STATIC third_party/monocypher/monocypher.c)
target_include_directories(blit_monocypher SYSTEM PUBLIC third_party/monocypher)
target_compile_options(blit_monocypher PRIVATE -O2 -w)
# slh-dsa.h (third_party/slh-dsa: Frank Denis's, ISC, as minisign 2.0 has
# it): SLH-DSA-SHA2-128s (FIPS 205), the post-quantum signatures minisign
# 2.0 makes by default, which the release key's are (src/sign.cpp).
add_library(blit_slhdsa STATIC third_party/slh-dsa/slh-dsa.c)
target_include_directories(blit_slhdsa SYSTEM PUBLIC third_party/slh-dsa)
target_compile_options(blit_slhdsa PRIVATE -O2 -w)

# Release signatures (src/sign.hpp): packaging/release-key.pub, the
# release key's public half, built in when it is there, with any backup
# keys after it in the same file (each its comment line and its base64
# line: a release signed by any is taken). A build without it checks
# updates by their SHA-256 alone, as before there were signatures.
add_library(blit_sign STATIC src/sign.cpp)
target_link_libraries(blit_sign PUBLIC blit_monocypher blit_slhdsa)
target_include_directories(blit_sign PUBLIC src)
target_compile_definitions(blit_sign PRIVATE BLIT_DEV=$<BOOL:${BLIT_DEV}>)
set(BLIT_RELEASE_KEY_FILE ${CMAKE_SOURCE_DIR}/packaging/release-key.pub)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${BLIT_RELEASE_KEY_FILE})
if(EXISTS ${BLIT_RELEASE_KEY_FILE})
  file(STRINGS ${BLIT_RELEASE_KEY_FILE} blit_key_lines REGEX "^[A-Za-z0-9+/=]+$")
  list(JOIN blit_key_lines "," blit_key)
  target_compile_definitions(blit_sign PRIVATE BLIT_RELEASE_KEY="${blit_key}")
endif()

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
# Archives read as folders (src/archive.cpp): zip's deflate through zlib,
# a .tar.zst through the zstd blit_openexr already carries.
find_package(ZLIB REQUIRED)
add_library(blit_archive STATIC src/archive.cpp)
target_include_directories(blit_archive PUBLIC src)
target_include_directories(blit_archive SYSTEM PRIVATE third_party/openexr/external/zstd/lib)
target_link_libraries(blit_archive PUBLIC blit_core blit_openexr ZLIB::ZLIB)

# Working on another machine's files (src/remote.*): blit's agent runs there.
# This machine's kind of agent is built here (for any Mac of its kind, not
# just this one's processor) and carried inside blit, as are Linux's, which
# src/agent/build.sh builds (GCC 16 in a container) and which are kept with
# the sources.
if(NOT WIN32)
  add_executable(blit-agent src/agent/blit-agent.cpp src/finder.cpp src/fuzzy.cpp src/pty.cpp src/usb.cpp src/serial.cpp src/pump.cpp src/sample.cpp src/table.cpp src/regex.cpp src/buffer.cpp src/safewrite.cpp)
  target_include_directories(blit-agent PRIVATE src)
  target_link_libraries(blit-agent PRIVATE Threads::Threads blit_sqlite)  # (kQuery: another machine's databases asked there)
  # (kWave: another machine's dumps read there, as blit reads them, and only their lanes sent.)
  target_sources(blit-agent PRIVATE src/timeline.cpp src/wave.cpp src/waveila.cpp src/wavefst.cpp src/wavewire.cpp)
  target_link_libraries(blit-agent PRIVATE blit_fst ZLIB::ZLIB)
  # (USB devices, for the probe picker: src/usb.cpp reads them through IOKit.)
  target_sources(blit_core PRIVATE src/usb.cpp)
  if(APPLE)
    target_link_libraries(blit-agent PRIVATE "-framework IOKit" "-framework CoreFoundation")
    target_link_libraries(blit_core PUBLIC "-framework IOKit" "-framework CoreFoundation")
  endif()
  target_compile_definitions(blit-agent PRIVATE BLIT_AGENT=1)
  if(APPLE AND CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64")
    target_compile_options(blit-agent PRIVATE -mcpu=apple-m1)
  endif()
  blit_static_runtime(blit-agent)
  target_sources(blit_core PRIVATE src/remote.cpp src/remotewatch.cpp src/sample.cpp src/profile.cpp src/openmp.cpp src/topology.cpp)
  target_sources(blit_core PRIVATE src/term.cpp src/pty.cpp src/history.cpp)
  # (Files here or on another machine, alike: fs_read, fs_write, fs_run.)
  target_sources(blit_core PRIVATE src/fsio.cpp)
  # (A terminal's pictures may come zlib compressed: kitty's graphics protocol.)
  find_package(ZLIB REQUIRED)
  target_link_libraries(blit_core PUBLIC ZLIB::ZLIB)
  add_dependencies(blit_core blit-agent)
  set_property(SOURCE src/remote.cpp APPEND PROPERTY COMPILE_DEFINITIONS BLIT_AGENT_HERE="${CMAKE_BINARY_DIR}/blit-agent")
  if(BLIT_DEV AND NOT APPLE)
    # (The tests' builds use the Linux agent built here, from these sources,
    # rather than the one kept in src/agent/bin: src/remote.cpp.)
    set_property(SOURCE src/remote.cpp APPEND PROPERTY COMPILE_DEFINITIONS BLIT_AGENT_PREFER_HERE=1)
  endif()
  set(blit_agent_files "${CMAKE_BINARY_DIR}/blit-agent;${CMAKE_SOURCE_DIR}/src/agent/bin/blit-agent-linux-x86_64;${CMAKE_SOURCE_DIR}/src/agent/bin/blit-agent-linux-aarch64;${CMAKE_SOURCE_DIR}/src/agent/bin/blit-agent-linux-armv7;${CMAKE_SOURCE_DIR}/src/agent/bin/blit-agent-linux-riscv64")
  # (The agents' sums, in a header remote.cpp includes: ccache does not
  # know of the files #embed reads, and would give back a remote.cpp
  # carrying the agents as they were. src/agent/sums.cmake.)
  set(blit_agent_sums "${CMAKE_BINARY_DIR}/agent_sums/agent_sums.h")
  add_custom_command(OUTPUT "${blit_agent_sums}"
    COMMAND ${CMAKE_COMMAND} "-DOUT=${blit_agent_sums}" "-DFILES=${blit_agent_files}" -P "${CMAKE_SOURCE_DIR}/src/agent/sums.cmake"
    DEPENDS blit-agent ${blit_agent_files} "${CMAKE_SOURCE_DIR}/src/agent/sums.cmake"
    VERBATIM)
  target_sources(blit_core PRIVATE "${blit_agent_sums}")
  set_property(SOURCE src/remote.cpp APPEND PROPERTY INCLUDE_DIRECTORIES "${CMAKE_BINARY_DIR}/agent_sums")
  set_source_files_properties(src/remote.cpp PROPERTIES OBJECT_DEPENDS "${blit_agent_files};${blit_agent_sums}")
  # The allocation sampler a profile of allocations puts into the program
  # (src/alloc): a shared library built here, which blit carries
  # (profile.cpp embeds it, and writes it out when it is wanted).
  enable_language(C)
  add_library(blit_alloc SHARED src/alloc/blit_alloc.c)
  set_target_properties(blit_alloc PROPERTIES INTERPROCEDURAL_OPTIMIZATION OFF INTERPROCEDURAL_OPTIMIZATION_DEBUG OFF INTERPROCEDURAL_OPTIMIZATION_RELEASE OFF)
  target_compile_options(blit_alloc PRIVATE -O2 -fno-omit-frame-pointer)
  target_link_libraries(blit_alloc PRIVATE ${CMAKE_DL_LIBS} Threads::Threads)
  add_dependencies(blit_core blit_alloc)
  set(blit_alloc_file "${CMAKE_BINARY_DIR}/${CMAKE_SHARED_LIBRARY_PREFIX}blit_alloc${CMAKE_SHARED_LIBRARY_SUFFIX}")
  set_property(SOURCE src/profile.cpp APPEND PROPERTY COMPILE_DEFINITIONS BLIT_ALLOC_HERE="${blit_alloc_file}")
  set_source_files_properties(src/profile.cpp PROPERTIES OBJECT_DEPENDS "${blit_alloc_file}")
endif()

# Glyph atlas, shaping and text -> cell grid: CPU only.
add_library(blit_view STATIC src/font.cpp src/shape.cpp src/grid.cpp)
target_link_libraries(blit_view PUBLIC blit_core Freetype::Freetype ${CMAKE_DL_LIBS})
if(APPLE)
  # Colour emoji through CoreText (emoji_mac.m), whose headers only Clang
  # reads: a library of its own, without link-time optimization, as blit_gpu.
  add_library(blit_emoji STATIC src/emoji_mac.m)
  set_target_properties(blit_emoji PROPERTIES INTERPROCEDURAL_OPTIMIZATION OFF INTERPROCEDURAL_OPTIMIZATION_DEBUG OFF INTERPROCEDURAL_OPTIMIZATION_RELEASE OFF)
  target_link_libraries(blit_emoji PUBLIC "-framework CoreText" "-framework CoreGraphics" "-framework CoreFoundation")
  target_link_libraries(blit_view PUBLIC blit_emoji)
endif()
# Away from Apple's systems fontconfig says which font is the system's
# monospace one, where a family is, and which fonts have a character the
# others lack. (Public: font.hpp has what it needs only where it is used.)
if(NOT APPLE)
  find_package(Fontconfig)
  if(Fontconfig_FOUND)
    target_link_libraries(blit_view PUBLIC Fontconfig::Fontconfig)
    target_compile_definitions(blit_view PUBLIC BLIT_FONTCONFIG=1)
  else()
    message(STATUS "fontconfig not found: fonts are looked for in the usual folders")
  endif()
endif()
target_link_libraries(blit_view PRIVATE blit_harfbuzz)

# Syntax highlighting. tree-sitter itself is linked in (third_party/tree-sitter:
# 0.26.9, MIT; its library, built from its lib.c as its Makefile does).
# Grammars are shared libraries loaded at run time; blit fetches and builds
# them itself (src/grammars.cpp).
add_library(blit_treesitter STATIC third_party/tree-sitter/lib/src/lib.c)
target_include_directories(blit_treesitter SYSTEM PUBLIC third_party/tree-sitter/lib/include PRIVATE third_party/tree-sitter/lib/src)
target_compile_definitions(blit_treesitter PRIVATE _POSIX_C_SOURCE=200112L _DEFAULT_SOURCE _BSD_SOURCE _DARWIN_C_SOURCE)
target_compile_options(blit_treesitter PRIVATE -O2 -w -fvisibility=hidden)
set_target_properties(blit_treesitter PROPERTIES C_STANDARD 11 INTERPROCEDURAL_OPTIMIZATION OFF INTERPROCEDURAL_OPTIMIZATION_DEBUG OFF INTERPROCEDURAL_OPTIMIZATION_RELEASE OFF)
add_library(blit_syntax STATIC src/syntax.cpp src/grammars.cpp)
target_link_libraries(blit_syntax PUBLIC blit_core blit_treesitter ${CMAKE_DL_LIBS})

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

# Language server client: JSON and the protocol. No SDL, no GPU.
add_library(blit_lsp STATIC src/lsp.cpp src/kconfig.cpp src/cxxmodules.cpp)
target_link_libraries(blit_lsp PUBLIC blit_core)

# The editor. Shaders are compiled offline by shaders/build.sh and the results
# are checked in under shaders/gen, so this needs no shader tools.
add_executable(blit src/main.cpp src/app.cpp src/appstudio.cpp src/apptargets.cpp src/appleader.cpp
    src/appright.cpp src/wake.cpp src/appplugin.cpp src/uipaint.cpp src/applsp.cpp src/apppanel.cpp src/apptabs.cpp src/appsplit.cpp src/appwindows.cpp src/appgit.cpp src/appgitmore.cpp src/apparchive.cpp src/gitpanel.cpp src/appvim.cpp src/appshape.cpp src/appedit.cpp src/apptest.cpp src/folds.cpp src/snippet.cpp src/appsnippet.cpp src/appfx.cpp src/appfind.cpp src/appstatus.cpp src/appstart.cpp src/appsession.cpp src/appremote.cpp src/appremotemore.cpp src/secret.cpp src/remotefiles.cpp src/appprofile.cpp src/appterm.cpp src/termtabs.cpp src/shellint.cpp src/apppython.cpp src/appcommands.cpp src/appdebug.cpp src/debugger.cpp src/svd.cpp src/corereg.cpp src/xmltree.cpp src/appbuild.cpp src/builds.cpp src/appmarkdown.cpp src/appdocs.cpp src/applibrary.cpp src/apppacks.cpp src/packs.cpp src/appplots.cpp src/projenv.cpp src/pathmap.cpp src/appcmake.cpp src/cmakeproj.cpp src/editorconfig.cpp src/appeditorconfig.cpp src/vscode.cpp src/trust.cpp src/htmldoc.cpp src/appdevdocs.cpp src/appasm.cpp src/appclang.cpp src/appcxxtools.cpp src/asm.cpp src/appcpp.cpp src/appnotebook.cpp src/notebook.cpp src/nbview.cpp src/kernel.cpp src/texdata.cpp src/inspect.cpp src/doclib.cpp src/apppeek.cpp src/apphistory.cpp src/wrap.cpp src/appwrap.cpp src/apppr.cpp src/appissues.cpp src/appci.cpp src/appresults.cpp src/appfocus.cpp src/appsettings.cpp src/appupdate.cpp src/crash.cpp src/appblitcrash.cpp src/appcontainer.cpp src/watch.cpp src/appminimap.cpp src/appspell.cpp src/spell.cpp src/appimage.cpp src/imagetabs.cpp src/picturestore.cpp src/apppdf.cpp src/pdftabs.cpp src/apptable.cpp src/appbenchres.cpp src/benchres.cpp src/appreport.cpp src/report.cpp src/tabletabs.cpp src/table.cpp src/remotetable.cpp src/kerneltable.cpp src/pyimports.cpp src/tfevents.cpp src/slurm.cpp src/appslurm.cpp src/dired.cpp src/appdired.cpp src/sql.cpp src/compute.cpp src/memchart.cpp src/profread.cpp src/appinstance.cpp src/instance.cpp src/loginpath.cpp src/look.cpp src/build.cpp src/engine.cpp src/filelist.cpp src/apphdl.cpp src/apphdlwave.cpp src/apphdlnet.cpp src/appschematic.cpp src/appsize.cpp src/appfwimage.cpp src/appppk2.cpp src/appkconfig.cpp src/appioc.cpp src/appstack.cpp src/appactions.cpp src/apprtos.cpp src/hdlindex.cpp src/vhdlindex.cpp src/hdlyosys.cpp src/apphdlvhdl.cpp src/docstub.cpp src/appdoccomment.cpp src/netlist.cpp src/hdlnet.cpp src/schematic.cpp src/fsm.cpp src/install.cpp src/appinstall.cpp src/tests.cpp src/project.cpp src/libraries.cpp src/markdown.cpp src/dap.cpp src/applua.cpp src/luaapi.cpp src/git.cpp src/tree.cpp src/render.cpp src/raster.cpp src/diagram.cpp src/chart.cpp src/flowchart.cpp src/classdiagram.cpp src/sequence.cpp src/pie.cpp src/gantt.cpp src/mindmap.cpp src/isa.cpp src/gpuwaves.cpp src/gpusample.cpp src/hipify.cpp src/appgpu.cpp src/apptrace.cpp src/traceview.cpp src/traceindex.cpp src/tracereaders.cpp src/tracerocpd.cpp src/traceperfetto.cpp src/appisa.cpp src/gpukit.cpp src/appgpukit.cpp src/wavedrom.cpp src/appundo.cpp src/appclip.cpp src/appnumber.cpp src/appencoding.cpp src/apphex.cpp src/appscratch.cpp src/apppytools.cpp src/appzoom.cpp src/apparch.cpp src/archmodel.cpp src/appproj.cpp src/appvariant.cpp src/variants.cpp src/appprov.cpp src/appqemu.cpp src/tracecsv.cpp src/energy.cpp src/irqshare.cpp src/appirqshare.cpp src/hdlblocks.cpp src/appblocks.cpp src/cdc.cpp src/fpgapareto.cpp src/workset.cpp src/appworkset.cpp src/bitfields.cpp src/appbitfields.cpp src/syntaxdiff.cpp src/appsyntaxdiff.cpp src/appdebugview.cpp src/callorder.cpp src/appcallorder.cpp src/rtlfuzz.cpp src/appfuzz.cpp src/coz.cpp src/appcoz.cpp src/omniprobe.cpp src/appomniprobe.cpp)
# The Vulkan spec's statements of the validation layers' VUIDs.
# MATLAB's files (milestone 25): live scripts as their script, .mat files as tables.
target_sources(blit PRIVATE src/appmatlab.cpp src/appmatlabui.cpp src/matlabdap.cpp src/matlabsession.cpp src/mlx.cpp src/matfile.cpp)
target_sources(blit PRIVATE src/appvalidusage.cpp)
# Living on a desktop: saving as root, the environment report, the system's settings.
target_sources(blit PRIVATE src/appdesktop.cpp)
# Screen readers: AT-SPI on Linux (libdbus opened as blit starts, not linked).
target_sources(blit PRIVATE src/atspi.cpp)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  target_link_libraries(blit PRIVATE ${CMAKE_DL_LIBS})
endif()
# The system's notifications (a task that ended behind another window).
target_sources(blit PRIVATE src/notify.cpp)
# What blit says about itself: the keys' conflicts, its own state, what it
# asked of the network; layouts by name; trusting a cloned folder.
target_sources(blit PRIVATE src/appdiag.cpp)
target_sources(blit_core PRIVATE src/netlog.cpp)
# The probe and port picker, and the board object on a run configuration.
target_sources(blit PRIVATE src/probes.cpp src/appprobe.cpp)
# The quickfix list, history search, structural search, and the test and binding files of a file.
target_sources(blit PRIVATE src/appnav.cpp)
# Serial monitors: a terminal tab whose program is the device on a port,
# through termios (serial.cpp: plain POSIX, for the agent too).
# A port on another machine is opened there by blit's agent, run as a pump
# (src/pump.cpp: built into both).
target_sources(blit PRIVATE src/serial.cpp src/streamtab.cpp src/serialtab.cpp src/appserial.cpp src/pump.cpp)
# Embedded checks and decoders: serial frames, an STM32H7's DMA buffers, udev
# rules, clock trees, GPIO pins (embcheck.cpp), and their commands (appemb.cpp).
target_sources(blit PRIVATE src/appemb.cpp src/embcheck.cpp src/apppio.cpp src/appmca.cpp src/appmex.cpp src/apppyconsole.cpp src/topdown.cpp src/appprojects.cpp src/sysview.cpp src/appsysview.cpp src/blockdesign.cpp src/hls.cpp src/apphls.cpp src/triton.cpp src/arraycmp.cpp src/apparraycmp.cpp src/lfs.cpp src/applfs.cpp src/todos.cpp src/apptodos.cpp src/appcompare.cpp src/tex.cpp src/apptex.cpp src/appgitlab.cpp src/espparts.cpp src/appesp.cpp src/can.cpp src/appcan.cpp src/mcuboot.cpp src/appmcuboot.cpp src/scpi.cpp src/appscpi.cpp src/usbdesc.cpp src/appusbdesc.cpp src/appble.cpp src/fsimage.cpp src/appfsimage.cpp src/heaptrace.cpp src/appheaptrace.cpp src/secboot.cpp src/appsecboot.cpp src/misra.cpp src/appmisra.cpp src/trustzone.cpp src/apptrustzone.cpp src/ulp.cpp src/appulp.cpp src/appcore.cpp src/wokwi.cpp src/appwokwi.cpp src/cython.cpp src/appcython.cpp src/pyasync.cpp src/apppyasync.cpp src/pyimportgraph.cpp src/regextest.cpp src/apppyimports.cpp src/mltbx.cpp src/appmltbx.cpp src/slx.cpp src/appslx.cpp src/libfuzz.cpp src/applibfuzz.cpp src/hungstacks.cpp src/lintwaive.cpp src/applintwaive.cpp src/secretscan.cpp src/appsecrets.cpp src/ghactions.cpp src/appghactions.cpp src/vulnscan.cpp src/appvulns.cpp src/testpick.cpp src/simprof.cpp src/hdlpkg.cpp src/apphdlpkg.cpp src/appcxxmodules.cpp src/pgo.cpp src/apppgo.cpp src/spice.cpp src/appspice.cpp src/kicad.cpp src/appkicad.cpp src/rapl.cpp src/mutation.cpp src/appmutation.cpp src/fwlibs.cpp src/appfwlibs.cpp)
# FPGA work: expressions over a design's names (a wave search, parameters' values).
target_sources(blit PRIVATE src/hdlexpr.cpp src/apphdlcheck.cpp src/vivadomsgs.cpp src/appfpgamsg.cpp src/appfpgagen.cpp)
# The loopback socket module (a tool's TCP port here, connected to again as
# it comes and goes, or listened on), and a board's RTT channels,
# semihosting output and defmt logs as tabs of the serial tab's kind.
target_sources(blit PRIVATE src/loopback.cpp src/linktab.cpp src/rtt.cpp src/apprtt.cpp src/livewatch.cpp)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  target_sources(blit PRIVATE src/serial_linux.cpp)
  if(TARGET blit-agent)
    target_sources(blit-agent PRIVATE src/serial_linux.cpp)
  endif()
endif()
# A TCP port on another machine reached as one here, through the agent run
# as a pump there (src/forward.cpp, appforward.cpp).
target_sources(blit PRIVATE src/forward.cpp src/appforward.cpp)
# Claude Code's IDE integration: a WebSocket MCP server on 127.0.0.1 and
# its lock file (src/ideserver.cpp, src/websocket.cpp, appide.cpp).
target_sources(blit PRIVATE src/websocket.cpp src/ideserver.cpp src/appide.cpp src/mcpstdio.cpp)
# Two blits editing the same files: the listener, the links and the
# transforms of concurrent edits (src/share.cpp), and the app's side
# (appshare.cpp).
target_sources(blit PRIVATE src/share.cpp src/appshare.cpp)
# Flashing the board and programming an FPGA, and the Boards view.
target_sources(blit PRIVATE src/flash.cpp src/appflash.cpp src/boards.cpp src/boarddebug.cpp src/appcapture.cpp src/buildsdk.cpp src/appfirmware.cpp)
# Crash dumps in a run's output, decoded against its ELF.
target_sources(blit PRIVATE src/appcrash.cpp)
# The wave tab: its views (wavetabs.cpp; in the app, appwave.cpp), a dump's
# rows and their values (waveview.cpp), and its lanes in tiles and the
# workers that paint them (wavetile.cpp: the same pixels on every system, as
# the diagrams' below).
target_sources(blit PRIVATE src/appwave.cpp src/wavetabs.cpp src/waveview.cpp src/wavecompare.cpp src/wavetile.cpp src/wavedecode.cpp src/wavecapture.cpp src/wavevirtual.cpp src/waveflow.cpp)
# Simulation runs: which simulator a task runs, and the dump a run wrote,
# opened in the wave tab as it ends.
target_sources(blit PRIVATE src/simrun.cpp src/appsim.cpp)
# What an FPGA build came to: its reports' timing and use, on its task's row
# and as a Results page, set against the run before.
target_sources(blit PRIVATE src/fpgaresults.cpp src/appfpgaresults.cpp)
# A tool's Tcl shell kept running, and its console.
target_sources(blit PRIVATE src/tclsession.cpp src/apptcl.cpp src/timingpaths.cpp src/apptiming.cpp src/pins.cpp src/apppins.cpp src/formal.cpp src/ila.cpp src/appila.cpp)
# The workbench (milestone 24): data files read natively or through engines
# (NumPy, Parquet, spreadsheets, HDF5) into the table view.
# SystemVerilog verification (appsv.cpp): simulation configurations,
# regressions, logs and assertions, functional coverage, UVM's structure,
# constraints, register maps, X traced back through the drivers.
target_sources(blit PRIVATE src/appsv.cpp src/svconfig.cpp src/svregress.cpp src/svlog.cpp src/svcov.cpp src/svuvm.cpp src/svreg.cpp src/svxtrace.cpp)
target_sources(blit PRIVATE src/datafile.cpp src/appsql.cpp src/appjson.cpp src/applog.cpp src/appcontainers.cpp src/appworkbench.cpp src/appmachine.cpp src/apphexdiff.cpp src/hexdiff.cpp src/appdocsets.cpp)
set_source_files_properties(src/wavetile.cpp PROPERTIES COMPILE_OPTIONS "-ffp-contract=off;-fno-lto")
# The diagrams' pictures (raster.cpp, diagram.cpp and the kinds' files) are the
# same pixels on every system: no multiply and add fused into one, which
# rounds once where two steps round twice, and which one processor does
# where another does not. And kept out of link-time optimization, which on
# x86 (GCC 16) fuses them again across the files (Nov 2026: half the
# diagrams' pixels differed from a Mac's with BLIT_LTO on, none with it
# off). They are drawn on the preview's thread, never on a frame's path.
set_source_files_properties(src/raster.cpp src/diagram.cpp src/chart.cpp src/memchart.cpp src/flowchart.cpp src/classdiagram.cpp src/sequence.cpp src/pie.cpp src/gantt.cpp src/mindmap.cpp src/wavedrom.cpp PROPERTIES COMPILE_OPTIONS "-ffp-contract=off;-fno-lto")
# Each file blit embeds (#embed) also as a list of bytes in the build's
# embed/ folder, for a compiler without #embed (src/compat.hpp): clang
# before 19, as clangd and clang-tidy on an older system are.
set(BLIT_EMBEDDED init.example.lua src/hipstub/hip/hip_runtime.h src/shell/zshenv.zsh src/shell/bash.bash src/shell/blit.fish
    shaders/gen/grid.vert.spv shaders/gen/grid.frag.spv shaders/gen/grid_fx.frag.spv shaders/gen/grid_dim.frag.spv
    shaders/gen/popup.frag.spv shaders/gen/popup_fx.frag.spv shaders/gen/image.frag.spv)
set(BLIT_EMBED_LISTS)
foreach(f ${BLIT_EMBEDDED})
  get_filename_component(n ${f} NAME)
  # (Text, for an array of char, but for the shaders.)
  set(chars 1)
  if(f MATCHES "[.]spv$")
    set(chars 0)
  endif()
  add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/embed/${n}.inc
    COMMAND ${CMAKE_COMMAND} -DIN=${CMAKE_SOURCE_DIR}/${f} -DOUT=${CMAKE_BINARY_DIR}/embed/${n}.inc -DCHARS=${chars} -P ${CMAKE_SOURCE_DIR}/cmake/embed.cmake
    DEPENDS ${CMAKE_SOURCE_DIR}/${f} ${CMAKE_SOURCE_DIR}/cmake/embed.cmake VERBATIM)
  list(APPEND BLIT_EMBED_LISTS ${CMAKE_BINARY_DIR}/embed/${n}.inc)
endforeach()
add_custom_target(blit_embed_lists DEPENDS ${BLIT_EMBED_LISTS})
add_dependencies(blit blit_embed_lists)
target_include_directories(blit PRIVATE ${CMAKE_BINARY_DIR})
target_link_libraries(blit PRIVATE blit_view blit_syntax blit_lsp blit_gpu blit_sign blit_sqlite blit_lexbor blit_openexr blit_archive blit_lua SDL3::SDL3)
# Spelling on Linux: Hunspell, linked in (third_party/hunspell: 1.7.6,
# MPL 1.1 / GPL 2 or later / LGPL 2.1 or later, used under the GPL), and
# SCOWL's en_US dictionary (2026.02.25), installed beside the program and
# copied into the build folder (hunspell/), for a system without an English
# one. A Mac's spelling is the system's (src/spell_mac.m).
if(NOT APPLE)
  file(GLOB BLIT_HUNSPELL_SOURCES CONFIGURE_DEPENDS third_party/hunspell/src/hunspell/*.cxx)
  add_library(blit_hunspell STATIC ${BLIT_HUNSPELL_SOURCES})
  target_compile_definitions(blit_hunspell PUBLIC HUNSPELL_STATIC)
  target_include_directories(blit_hunspell SYSTEM PUBLIC third_party/hunspell/src)
  target_compile_options(blit_hunspell PRIVATE -O2 -w)
  set_target_properties(blit_hunspell PROPERTIES INTERPROCEDURAL_OPTIMIZATION OFF INTERPROCEDURAL_OPTIMIZATION_DEBUG OFF INTERPROCEDURAL_OPTIMIZATION_RELEASE OFF)
  target_link_libraries(blit PRIVATE blit_hunspell)
  foreach(f en_US.aff en_US.dic)
    configure_file(third_party/hunspell/dictionaries/${f} ${CMAKE_BINARY_DIR}/hunspell/${f} COPYONLY)
  endforeach()
endif()

blit_static_runtime(blit)

target_compile_definitions(blit PRIVATE BLIT_DEV=$<BOOL:${BLIT_DEV}>)
# The version blit says it is, which updates compare with the latest
# release's (the release builds pass the tag's: -DBLIT_VERSION=1.2.3).
if(NOT BLIT_VERSION)
  set(BLIT_VERSION "${PROJECT_VERSION}")
endif()
set_source_files_properties(src/appupdate.cpp PROPERTIES COMPILE_DEFINITIONS "BLIT_VERSION=\"${BLIT_VERSION}\"")
# blit's manual (docs/*.md), which Open the manual, Show the keys and :help
# open: put beside the program (share/blit/manual; blit.app's
# Resources/manual); a Debug build reads the sources' own.
if(BLIT_DEV)
  set_property(SOURCE src/appupdate.cpp APPEND PROPERTY COMPILE_DEFINITIONS "BLIT_SOURCE_DOCS=\"${CMAKE_SOURCE_DIR}/docs\"")
endif()
# blit.app, beside the program, in a Release build: the Dock, Spotlight,
# "Open With" for text, pictures, PDFs and folders (res/Info.plist.in), the
# icon (res/icon.py), the license with the libraries' notices, and the
# installer (Resources/install.sh, which `blit --uninstall` runs). Signed for this machine only (ad hoc). Put it in
# Applications with `cmake --install build --prefix /Applications`, or drag
# it there.
if(APPLE AND NOT BLIT_DEV)
  set(BLIT_APP ${CMAKE_BINARY_DIR}/blit.app)
  configure_file(${CMAKE_SOURCE_DIR}/res/Info.plist.in ${CMAKE_BINARY_DIR}/Info.plist @ONLY)
  add_custom_command(TARGET blit POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory ${BLIT_APP}/Contents/MacOS ${BLIT_APP}/Contents/Resources
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_BINARY_DIR}/Info.plist ${BLIT_APP}/Contents/Info.plist
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_SOURCE_DIR}/res/blit.icns ${BLIT_APP}/Contents/Resources/blit.icns
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_SOURCE_DIR}/LICENSE ${CMAKE_SOURCE_DIR}/NOTICE ${CMAKE_SOURCE_DIR}/THIRD_PARTY_NOTICES.md ${BLIT_APP}/Contents/Resources
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_SOURCE_DIR}/packaging/install.sh ${BLIT_APP}/Contents/Resources/install.sh
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/docs ${BLIT_APP}/Contents/Resources/manual
    COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:blit> ${BLIT_APP}/Contents/MacOS/blit
    COMMAND codesign --force --sign - ${BLIT_APP}
    COMMENT "blit.app"
    VERBATIM)
  install(DIRECTORY ${BLIT_APP} DESTINATION . USE_SOURCE_PERMISSIONS)
endif()
# Elsewhere, what a package puts in place: the program, its entry in the
# desktop's list of applications (res/blit.desktop), its icon, the
# license with the libraries' notices (share/doc/blit), and the installer
# (share/blit/install.sh), which is what `blit --uninstall` runs.
if(NOT APPLE AND NOT BLIT_DEV)
  include(GNUInstallDirs)
  install(TARGETS blit RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  install(FILES ${CMAKE_SOURCE_DIR}/res/blit.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
  foreach(size 256 512)
    install(FILES ${CMAKE_SOURCE_DIR}/res/blit-${size}.png DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/${size}x${size}/apps RENAME blit.png)
  endforeach()
  install(FILES ${CMAKE_SOURCE_DIR}/LICENSE ${CMAKE_SOURCE_DIR}/NOTICE ${CMAKE_SOURCE_DIR}/THIRD_PARTY_NOTICES.md DESTINATION ${CMAKE_INSTALL_DOCDIR})
  install(FILES ${CMAKE_SOURCE_DIR}/third_party/hunspell/dictionaries/en_US.aff ${CMAKE_SOURCE_DIR}/third_party/hunspell/dictionaries/en_US.dic
          DESTINATION ${CMAKE_INSTALL_DATADIR}/blit/hunspell)
  install(PROGRAMS ${CMAKE_SOURCE_DIR}/packaging/install.sh DESTINATION ${CMAKE_INSTALL_DATADIR}/blit)
  install(DIRECTORY ${CMAKE_SOURCE_DIR}/docs/ DESTINATION ${CMAKE_INSTALL_DATADIR}/blit/manual)
endif()

if(BLIT_DEV)
  # The editor's benchmark and screenshot modes.
  target_sources(blit PRIVATE src/appbench.cpp src/appdrive.cpp)

  # Random edits checked against a plain std::string model, and unit tests.
  add_executable(blit_fuzz tests/fuzz_buffer.cpp src/tree.cpp src/git.cpp src/instance.cpp src/folds.cpp src/tests.cpp src/snippet.cpp src/asm.cpp src/notebook.cpp src/nbview.cpp src/markdown.cpp src/wrap.cpp src/dap.cpp src/look.cpp src/raster.cpp src/diagram.cpp src/flowchart.cpp src/classdiagram.cpp src/sequence.cpp src/pie.cpp src/gantt.cpp src/mindmap.cpp src/wavedrom.cpp)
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
  # The ISA tab's readers (src/isa.hpp), against llvm-objdump's, clang's and rocprofv3's outputs (tests/drive/isa.py).
  add_executable(blit_isa_test tests/isa_test.cpp src/isa.cpp src/asm.cpp src/gpuwaves.cpp src/gpusample.cpp src/gpukit.cpp)
  target_link_libraries(blit_isa_test PRIVATE blit_syntax blit_lsp)
  add_executable(blit_trace_test tests/trace_test.cpp src/traceindex.cpp src/tracereaders.cpp src/traceperfetto.cpp src/traceview.cpp src/sysview.cpp)
  target_link_libraries(blit_trace_test PRIVATE blit_lsp blit_core)
  # The fault report's tables, for what QEMU cannot make (tests/drive/faults.py).
  add_executable(blit_fault_test tests/fault_test.cpp)
  target_link_libraries(blit_fault_test PRIVATE blit_core)
  # The size view's map reader and treemap (tests/drive/sizes.py).
  add_executable(blit_sizemap_test tests/sizemap_test.cpp)
  target_link_libraries(blit_sizemap_test PRIVATE blit_core)
  add_executable(blit_livewatch_test tests/livewatch_test.cpp src/livewatch.cpp src/loopback.cpp)
  target_link_libraries(blit_livewatch_test PRIVATE blit_core blit_lsp)
  add_test(NAME livewatch COMMAND blit_livewatch_test)
  # Screen readers: the AT-SPI bridge against a D-Bus server of the test's own (tests/a11y_test.cpp).
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
      pkg_check_modules(BLIT_DBUS_TEST QUIET IMPORTED_TARGET dbus-1)
    endif()
    if(BLIT_DBUS_TEST_FOUND)
      add_executable(blit_a11y_test tests/a11y_test.cpp src/atspi.cpp)
      target_include_directories(blit_a11y_test PRIVATE src)
      target_link_libraries(blit_a11y_test PRIVATE PkgConfig::BLIT_DBUS_TEST ${CMAKE_DL_LIBS} Threads::Threads)
      add_test(NAME a11y COMMAND blit_a11y_test)
    endif()
  endif()
  # Live sharing's transforms, join strings, tokens and listener (tests/drive/share.py drives two blits).
  add_executable(blit_share_test tests/share_test.cpp src/share.cpp src/loopback.cpp)
  target_link_libraries(blit_share_test PRIVATE blit_core blit_lsp blit_monocypher)
  add_test(NAME share_ot COMMAND blit_share_test)
  # The WebSocket framing and handshake, and the IDE server's token check, over a real socket (tests/drive/ide.py drives Claude Code's side).
  add_executable(blit_websocket_test tests/websocket_test.cpp src/websocket.cpp src/ideserver.cpp src/loopback.cpp)
  target_link_libraries(blit_websocket_test PRIVATE blit_core blit_lsp)
  add_test(NAME websocket COMMAND blit_websocket_test)
  # Release signatures: SHA-512, SHA-256, Ed25519, SLH-DSA, minisign's files, against signatures Python and OpenSSL made (tests/sign_test.cpp).
  add_executable(blit_sign_test tests/sign_test.cpp)
  target_link_libraries(blit_sign_test PRIVATE blit_sign)
  add_test(NAME sign COMMAND blit_sign_test)
  # The wave tab's protocol decoders, spectrum and logic analysers' captures (tests/wavedecode_test.cpp).
  add_executable(blit_wavedecode_test tests/wavedecode_test.cpp src/wavedecode.cpp src/wavecapture.cpp)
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
  add_executable(blit_mca_test tests/mca_test.cpp src/topdown.cpp)
  target_link_libraries(blit_mca_test PRIVATE blit_core blit_lsp)
  add_test(NAME mca COMMAND blit_mca_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/cputune)
  # OpenMP's regions, threads' work and waiting in a profile (tests/openmp_test.cpp).
  add_executable(blit_openmp_test tests/openmp_test.cpp)
  target_link_libraries(blit_openmp_test PRIVATE blit_core blit_lsp SDL3::SDL3)
  add_test(NAME openmp COMMAND blit_openmp_test)
  # A Vivado block design as Markdown and a Mermaid chart (tests/blockdesign_test.cpp).
  add_executable(blit_blockdesign_test tests/blockdesign_test.cpp src/blockdesign.cpp)
  target_link_libraries(blit_blockdesign_test PRIVATE blit_core blit_lsp)
  add_test(NAME blockdesign COMMAND blit_blockdesign_test ${CMAKE_SOURCE_DIR}/tests/blockdesign)
  # blit_base alone: words for sh, trimming, splitting and paths, CSV
  # records, JSON strings (tests/base_test.cpp).
  add_executable(blit_base_test tests/base_test.cpp)
  target_link_libraries(blit_base_test PRIVATE blit_base)
  add_test(NAME base COMMAND blit_base_test)

  # The shell integration's files, built in as src/shell/ has them and
  # written so by a terminal's command (tests/shellint_test.cpp).
  add_executable(blit_shellint_test tests/shellint_test.cpp src/shellint.cpp)
  add_dependencies(blit_shellint_test blit_embed_lists)
  target_include_directories(blit_shellint_test PRIVATE ${CMAKE_BINARY_DIR})
  target_compile_definitions(blit_shellint_test PRIVATE BLIT_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  target_link_libraries(blit_shellint_test PRIVATE blit_base)
  add_test(NAME shellint COMMAND blit_shellint_test)

  # The syntax-aware diff's tokens (tests/syntaxdiff_test.cpp).
  add_executable(blit_syntaxdiff_test tests/syntaxdiff_test.cpp src/syntaxdiff.cpp)
  add_test(NAME syntaxdiff COMMAND blit_syntaxdiff_test)
  # A file written safely: beside itself then in its place, links, read-only
  # files, hard links, a FIFO (tests/safewrite_test.cpp).
  if(NOT WIN32)
    add_executable(blit_safewrite_test tests/safewrite_test.cpp)
    target_link_libraries(blit_safewrite_test PRIVATE blit_core)
    add_test(NAME safewrite COMMAND blit_safewrite_test)
  endif()
  # Firmware libraries: the registries' searches read, the commands that add one (tests/fwlibs_test.cpp).
  add_executable(blit_fwlibs_test tests/fwlibs_test.cpp src/fwlibs.cpp)
  target_link_libraries(blit_fwlibs_test PRIVATE blit_core blit_lsp)
  add_test(NAME fwlibs COMMAND blit_fwlibs_test)
  # An ESP32's partition table and NVS (tests/espparts_test.cpp).
  add_executable(blit_espparts_test tests/espparts_test.cpp src/espparts.cpp)
  target_link_libraries(blit_espparts_test PRIVATE blit_core)
  add_test(NAME espparts COMMAND blit_espparts_test)
  # CAN frames and DBC files (tests/can_test.cpp).
  add_executable(blit_can_test tests/can_test.cpp src/can.cpp)
  target_link_libraries(blit_can_test PRIVATE blit_core)
  add_test(NAME can COMMAND blit_can_test)
  # A chip's SVD: registers whose read changes them, sizes too large to be real, derivedFrom chains (tests/svd_test.cpp).
  add_executable(blit_svd_test tests/svd_test.cpp src/svd.cpp src/xmltree.cpp)
  target_link_libraries(blit_svd_test PRIVATE blit_core)
  add_test(NAME svd COMMAND blit_svd_test)
  # MCUboot's images and slots (tests/mcuboot_test.cpp).
  add_executable(blit_mcuboot_test tests/mcuboot_test.cpp src/mcuboot.cpp)
  target_link_libraries(blit_mcuboot_test PRIVATE blit_core blit_sign)
  add_test(NAME mcuboot COMMAND blit_mcuboot_test)
  # Bench instruments over SCPI (tests/scpi_test.cpp).
  add_executable(blit_scpi_test tests/scpi_test.cpp src/scpi.cpp src/serial.cpp $<$<PLATFORM_ID:Linux>:src/serial_linux.cpp>)
  target_link_libraries(blit_scpi_test PRIVATE blit_core)
  add_test(NAME scpi COMMAND blit_scpi_test)
  # A USB device's descriptors (tests/usbdesc_test.cpp).
  add_executable(blit_usbdesc_test tests/usbdesc_test.cpp src/usbdesc.cpp)
  target_link_libraries(blit_usbdesc_test PRIVATE blit_core)
  add_test(NAME usbdesc COMMAND blit_usbdesc_test)
  # Filesystem images (tests/fsimage_test.cpp).
  add_executable(blit_fsimage_test tests/fsimage_test.cpp src/fsimage.cpp)
  target_link_libraries(blit_fsimage_test PRIVATE blit_core)
  add_test(NAME fsimage COMMAND blit_fsimage_test)
  # ESP-IDF's heap tracing (tests/heaptrace_test.cpp).
  add_executable(blit_heaptrace_test tests/heaptrace_test.cpp src/heaptrace.cpp)
  target_link_libraries(blit_heaptrace_test PRIVATE blit_core)
  add_test(NAME heaptrace COMMAND blit_heaptrace_test)
  # MISRA C through cppcheck: the command and its findings by rule (tests/misra_test.cpp).
  add_executable(blit_misra_test tests/misra_test.cpp src/misra.cpp)
  target_link_libraries(blit_misra_test PRIVATE blit_core)
  add_test(NAME misra COMMAND blit_misra_test)
  # TrustZone's images: the SAU from a CMSIS partition header, the page (tests/trustzone_test.cpp).
  add_executable(blit_trustzone_test tests/trustzone_test.cpp src/trustzone.cpp)
  target_link_libraries(blit_trustzone_test PRIVATE blit_core)
  add_test(NAME trustzone COMMAND blit_trustzone_test)
  # ESP-IDF's ULP programs (tests/ulp_test.cpp).
  add_executable(blit_ulp_test tests/ulp_test.cpp src/ulp.cpp)
  target_link_libraries(blit_ulp_test PRIVATE blit_core)
  add_test(NAME ulp COMMAND blit_ulp_test)
  # Wokwi through wokwi-cli (tests/wokwi_test.cpp).
  add_executable(blit_wokwi_test tests/wokwi_test.cpp src/wokwi.cpp)
  target_link_libraries(blit_wokwi_test PRIVATE blit_core)
  add_test(NAME wokwi COMMAND blit_wokwi_test)
  # Cython's annotation (tests/cython_test.cpp).
  add_executable(blit_cython_test tests/cython_test.cpp src/cython.cpp)
  target_link_libraries(blit_cython_test PRIVATE blit_core)
  add_test(NAME cython COMMAND blit_cython_test)
  # A Python program's asyncio tasks (tests/pyasync_test.cpp).
  add_executable(blit_pyasync_test tests/pyasync_test.cpp src/pyasync.cpp)
  target_link_libraries(blit_pyasync_test PRIVATE blit_core)
  add_test(NAME pyasync COMMAND blit_pyasync_test)
  # A Python project's import graph and import-linter contracts (tests/pyimportgraph_test.cpp).
  add_executable(blit_pyimportgraph_test tests/pyimportgraph_test.cpp src/pyimportgraph.cpp)
  target_link_libraries(blit_pyimportgraph_test PRIVATE blit_core)
  add_test(NAME pyimportgraph COMMAND blit_pyimportgraph_test)
  # A regular expression tried with Python's re (tests/regextest_test.cpp).
  add_executable(blit_regextest_test tests/regextest_test.cpp src/regextest.cpp)
  target_link_libraries(blit_regextest_test PRIVATE blit_core)
  add_test(NAME regextest COMMAND blit_regextest_test)
  # A MATLAB toolbox's identifier, version and pages (tests/mltbx_test.cpp).
  add_executable(blit_mltbx_test tests/mltbx_test.cpp src/mltbx.cpp)
  target_link_libraries(blit_mltbx_test PRIVATE blit_core)
  add_test(NAME mltbx COMMAND blit_mltbx_test)
  # A Simulink model read without Simulink (tests/slx_test.cpp).
  add_executable(blit_slx_test tests/slx_test.cpp src/slx.cpp src/xmltree.cpp)
  target_link_libraries(blit_slx_test PRIVATE blit_archive blit_lsp blit_core)
  add_test(NAME slx COMMAND blit_slx_test)
  # Readers of files from anywhere given files made to hurt them: HTML, XML and SVD nested or sized past reason (tests/untrusted_test.cpp).
  add_executable(blit_untrusted_test tests/untrusted_test.cpp src/htmldoc.cpp src/xmltree.cpp src/svd.cpp)
  target_link_libraries(blit_untrusted_test PRIVATE blit_lexbor blit_core)
  add_test(NAME untrusted COMMAND blit_untrusted_test)
  # A project's fuzz targets: their kind, command, progress and crashes (tests/libfuzz_test.cpp).
  add_executable(blit_libfuzz_test tests/libfuzz_test.cpp src/libfuzz.cpp)
  target_link_libraries(blit_libfuzz_test PRIVATE blit_core)
  add_test(NAME libfuzz COMMAND blit_libfuzz_test)
  # A paused program's threads grouped by stack, its locks and their holders (tests/hungstacks_test.cpp).
  add_executable(blit_hungstacks_test tests/hungstacks_test.cpp src/hungstacks.cpp)
  target_link_libraries(blit_hungstacks_test PRIVATE blit_core)
  add_test(NAME hungstacks COMMAND blit_hungstacks_test)
  # A Verilator warning waived in the source or a .vlt (tests/lintwaive_test.cpp).
  add_executable(blit_lintwaive_test tests/lintwaive_test.cpp src/lintwaive.cpp)
  target_link_libraries(blit_lintwaive_test PRIVATE blit_core)
  add_test(NAME lintwaive COMMAND blit_lintwaive_test)
  # Keys and tokens in a diff, and gitleaks' report (tests/secretscan_test.cpp).
  add_executable(blit_secretscan_test tests/secretscan_test.cpp src/secretscan.cpp)
  target_link_libraries(blit_secretscan_test PRIVATE blit_lsp blit_core)
  add_test(NAME secretscan COMMAND blit_secretscan_test)
  # GitHub Actions workflows' jobs, actionlint's and act's commands (tests/ghactions_test.cpp).
  add_executable(blit_ghactions_test tests/ghactions_test.cpp src/ghactions.cpp)
  target_link_libraries(blit_ghactions_test PRIVATE blit_core)
  add_test(NAME ghactions COMMAND blit_ghactions_test)
  # osv-scanner's and pip-audit's reports, a package's line (tests/vulnscan_test.cpp).
  add_executable(blit_vulnscan_test tests/vulnscan_test.cpp src/vulnscan.cpp)
  target_link_libraries(blit_vulnscan_test PRIVATE blit_lsp blit_core)
  add_test(NAME vulnscan COMMAND blit_vulnscan_test ${CMAKE_SOURCE_DIR}/tests/vulnscan)
  # The files a change reaches, for the tests it touches (tests/testpick_test.cpp).
  add_executable(blit_testpick_test tests/testpick_test.cpp src/testpick.cpp)
  target_link_libraries(blit_testpick_test PRIVATE blit_core)
  add_test(NAME testpick COMMAND blit_testpick_test)
  # Verilator's profiles read: verilator_profcfunc's and verilator_gantt's (tests/simprof_test.cpp).
  add_executable(blit_simprof_test tests/simprof_test.cpp src/simprof.cpp)
  target_link_libraries(blit_simprof_test PRIVATE blit_core)
  add_test(NAME simprof COMMAND blit_simprof_test ${CMAKE_SOURCE_DIR}/tests/simprof)
  # FuseSoC's cores and Bender's packages read, a target's files (tests/hdlpkg_test.cpp).
  # Documentation comments from signatures (tests/docstub_test.cpp).
  add_executable(blit_docstub_test tests/docstub_test.cpp src/docstub.cpp)
  add_test(NAME docstub COMMAND blit_docstub_test)
  add_executable(blit_hdlpkg_test tests/hdlpkg_test.cpp src/hdlpkg.cpp src/svregress.cpp)
  target_link_libraries(blit_hdlpkg_test PRIVATE blit_lsp blit_core)
  add_test(NAME hdlpkg COMMAND blit_hdlpkg_test ${CMAKE_SOURCE_DIR}/tests/hdlpkg)
  # C++20 module units read, the module graph (tests/cxxmodules_test.cpp).
  add_executable(blit_cxxmodules_test tests/cxxmodules_test.cpp)
  target_link_libraries(blit_cxxmodules_test PRIVATE blit_lsp blit_core)
  add_test(NAME cxxmodules COMMAND blit_cxxmodules_test ${CMAKE_SOURCE_DIR}/tests/cxxmodules)
  # PGO and BOLT: CMake's cache, the script, the times (tests/pgo_test.cpp).
  add_executable(blit_pgo_test tests/pgo_test.cpp src/pgo.cpp)
  target_link_libraries(blit_pgo_test PRIVATE blit_core)
  add_test(NAME pgo COMMAND blit_pgo_test)
  # SPICE: ngspice's raw files, the VCD, the page (tests/spice_test.cpp).
  add_executable(blit_spice_test tests/spice_test.cpp src/spice.cpp)
  target_link_libraries(blit_spice_test PRIVATE blit_core)
  add_test(NAME spice COMMAND blit_spice_test ${CMAKE_SOURCE_DIR}/tests/spice)
  # KiCad: the schematic's nets as kicad-cli's, the pins against an .ioc (tests/kicad_test.cpp).
  add_executable(blit_kicad_test tests/kicad_test.cpp src/kicad.cpp)
  target_link_libraries(blit_kicad_test PRIVATE blit_core)
  add_test(NAME kicad COMMAND blit_kicad_test ${CMAKE_SOURCE_DIR}/tests/kicad)
  # CPU energy (RAPL): perf stat's lines, the page (tests/rapl_test.cpp).
  add_executable(blit_rapl_test tests/rapl_test.cpp src/rapl.cpp)
  target_link_libraries(blit_rapl_test PRIVATE blit_core)
  add_test(NAME rapl COMMAND blit_rapl_test)
  # Mutation testing: mutmut's results, mutation-testing-elements reports (tests/mutation_test.cpp).
  add_executable(blit_mutation_test tests/mutation_test.cpp src/mutation.cpp)
  target_link_libraries(blit_mutation_test PRIVATE blit_core blit_lsp)
  add_test(NAME mutation COMMAND blit_mutation_test ${CMAKE_SOURCE_DIR}/tests/mutation)
  # ESP32 secure boot and flash encryption (tests/secboot_test.cpp).
  add_executable(blit_secboot_test tests/secboot_test.cpp src/secboot.cpp)
  target_link_libraries(blit_secboot_test PRIVATE blit_core)
  add_test(NAME secboot COMMAND blit_secboot_test)
  # LaTeX and Typst: roots, builds, SyncTeX read, their problems (tests/tex_test.cpp).
  add_executable(blit_tex_test tests/tex_test.cpp src/tex.cpp)
  target_link_libraries(blit_tex_test PRIVATE blit_syntax blit_core)
  add_test(NAME tex COMMAND blit_tex_test)
  # Vitis HLS's reports, projects and steps (tests/hls_test.cpp).
  add_executable(blit_hls_test tests/hls_test.cpp src/hls.cpp)
  target_link_libraries(blit_hls_test PRIVATE blit_core)
  add_test(NAME hls COMMAND blit_hls_test ${CMAKE_SOURCE_DIR}/tests/hls)
  # Arrays compared, Triton's kernels, kernel tuning sweeps, rocprofv3's CSV across ranks (tests/gpumore_test.cpp).
  add_executable(blit_gpumore_test tests/gpumore_test.cpp src/arraycmp.cpp src/triton.cpp src/gpukit.cpp src/isa.cpp src/asm.cpp src/tracecsv.cpp src/traceindex.cpp)
  target_link_libraries(blit_gpumore_test PRIVATE blit_syntax blit_core blit_lsp SDL3::SDL3)
  add_test(NAME gpumore COMMAND blit_gpumore_test)
  # A machine's CPUs, caches and NUMA nodes, and where a profile's threads ran (tests/topology_test.cpp).
  add_executable(blit_topology_test tests/topology_test.cpp)
  target_link_libraries(blit_topology_test PRIVATE blit_core blit_lsp SDL3::SDL3)
  add_test(NAME topology COMMAND blit_topology_test)
  add_executable(blit_emb_test tests/emb_test.cpp src/embcheck.cpp)
  target_link_libraries(blit_emb_test PRIVATE blit_core blit_lsp)
  add_test(NAME emb COMMAND blit_emb_test)
  add_test(NAME ioc COMMAND blit_ioc_test ${CMAKE_SOURCE_DIR}/tests/stm32)
  # C and C++ text: types shortened, candidates, fix-its, layouts, macros, CMake's cache and genexes (src/cxxtext.hpp).
  add_executable(blit_cxxtext_test tests/cxxtext_test.cpp)
  target_link_libraries(blit_cxxtext_test PRIVATE blit_core)
  add_test(NAME cxxtext COMMAND blit_cxxtext_test)
  add_executable(blit_sv_test tests/sv_test.cpp src/svconfig.cpp src/svregress.cpp src/svlog.cpp src/svcov.cpp src/svuvm.cpp src/svreg.cpp src/svxtrace.cpp src/filelist.cpp src/hdlindex.cpp src/vhdlindex.cpp src/hdlexpr.cpp src/xmltree.cpp)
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
    blit_drive_test(ide)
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
    set(blit_test_env BLIT_APPEARANCE=dark PYTHONCOERCECLOCALE=0)
    if(NOT APPLE)
      list(APPEND blit_test_env BLIT_CELL=16x31)
    endif()
    set_tests_properties(${blit_tests} PROPERTIES ENVIRONMENT "${blit_test_env}")
  endif()

  # Benchmark tools (POSIX only). See bench/run.sh.
  if(NOT WIN32)
    add_executable(blit_bench bench/bench.cpp src/git.cpp)
    target_link_libraries(blit_bench PRIVATE blit_view blit_syntax blit_lsp)
    add_dependencies(blit_bench blit_fakelsp)
    target_compile_definitions(blit_bench PRIVATE BLIT_FAKE_LSP="$<TARGET_FILE:blit_fakelsp>")

    # Reference point for startup time: an SDL_GPU program that draws nothing.
    add_executable(blit_null bench/null_app.cpp)
    target_link_libraries(blit_null PRIVATE SDL3::SDL3)
    blit_static_runtime(blit_null)
  endif()
endif()

# src/app.hpp, which about 185 of the editor's files include (each App
# feature's), parsed once rather than in each (-DBLIT_PCH=ON): its own
# files, app*.cpp and main.cpp, get it precompiled; the others, which do not
# all include it, compile as before. With ccache, set
# CCACHE_SLOPPINESS=pch_defines,time_macros so that it caches them.
if(BLIT_PCH)
  get_target_property(blit_sources blit SOURCES)
  foreach(f ${blit_sources})
    get_filename_component(n ${f} NAME)
    if(NOT n MATCHES "^(app[a-z0-9_]*|main)\\.cpp$")
      set_source_files_properties(${f} TARGET_DIRECTORY blit PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
    endif()
  endforeach()
  target_precompile_headers(blit PRIVATE src/app.hpp)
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
  get_target_property(blit_sources blit SOURCES)
  get_property(blit_users DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
  list(FILTER blit_users INCLUDE REGEX "^blit_(.*_test|fuzz|bench)$")
  set(blit_shared_sources)
  foreach(t ${blit_users})
    get_target_property(ts ${t} SOURCES)
    set(mine)
    foreach(f ${ts})
      if(f IN_LIST blit_sources)
        list(APPEND mine ${f})
      endif()
    endforeach()
    if(mine)
      list(REMOVE_ITEM ts ${mine})
      set_property(TARGET ${t} PROPERTY SOURCES ${ts})
      target_link_libraries(${t} PRIVATE blit_shared_lib)
      list(APPEND blit_shared_sources ${mine})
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
    list(REMOVE_ITEM blit_sources ${blit_shared_sources})
    set_property(TARGET blit PROPERTY SOURCES ${blit_sources} $<TARGET_OBJECTS:blit_shared>)
    add_library(blit_shared_lib STATIC $<TARGET_OBJECTS:blit_shared>)
    target_link_libraries(blit_shared_lib INTERFACE ${blit_libs})
  endif()
endif()

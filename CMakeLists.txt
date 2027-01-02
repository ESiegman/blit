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
project(blit VERSION 1.0.1 LANGUAGES CXX)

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

# char is signed on x86 and on Apple's ARM, where blit is tested, and not on
# ARM Linux, where a byte compared with -1 or 0 would come out otherwise.
if(NOT APPLE AND CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64")
  add_compile_options(-fsigned-char)
endif()

# The compiler's warnings (cmake/warnings.cmake) and the self-checking
# builds: ASan/UBSan, TSan, coverage (cmake/sanitizers.cmake).
include(cmake/warnings.cmake)
include(cmake/sanitizers.cmake)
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

include(cmake/deps.cmake)

function(blit_static_runtime target)
  if(BLIT_STATIC_RUNTIME AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_link_options(${target} PRIVATE -static-libstdc++ -static-libgcc)
  endif()
  if(APPLE)
    # Drops unused code, and the LTO bytecode GCC leaves in the output there.
    target_link_options(${target} PRIVATE -Wl,-dead_strip)
  endif()
endfunction()

# blit's own libraries, each in its folder under src/ with its
# CMakeLists.txt, from the bottom up: each uses only those below it
# (docs/development.md, Layout), and its folder is an include directory
# of it and of those above it, never of those below. Then the editor:
# App and its features (src/app), and its other files (src/editor). The
# agent (src/agent) is a program of its own, which blit carries.
add_subdirectory(src/base)
add_subdirectory(src/agentcore)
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
  # Every test runs through tests/testhome.py: a home and a temporary folder
  # of its own, failed if it wrote outside them, and refused in a person's
  # own account (tests/isolated.py runs them as the runner's account). The test
  # programs by CMake's launcher (before 3.29, what runs a cross-compiled
  # one), the Python ones by their commands below.
  find_program(BLIT_PYTHON NAMES python3 REQUIRED)
  if(NOT WIN32)
    set(blit_test_home ${BLIT_PYTHON} ${CMAKE_SOURCE_DIR}/tests/testhome.py)
    set(CMAKE_TEST_LAUNCHER ${blit_test_home})
    if(CMAKE_VERSION VERSION_LESS 3.29)
      set(CMAKE_CROSSCOMPILING_EMULATOR ${blit_test_home})
    endif()
  endif()

  # The diagram languages the preview reads (src/editor/diagramlang.hpp).
  set(BLIT_DIAGRAM_LANGUAGES src/editor/colourvalue.cpp src/editor/memmap.cpp src/editor/memmapdraw.cpp src/editor/memmapld.cpp src/editor/diagramlang.cpp src/editor/c4.cpp src/editor/plantuml.cpp src/editor/plantumlsequence.cpp src/editor/plantumlgraph.cpp src/editor/plantumlactivity.cpp src/editor/plantumlplan.cpp src/editor/d2.cpp src/editor/d2parse.cpp src/editor/sysblocks.cpp src/editor/sysblocksdraw.cpp src/editor/hlsscheddraw.cpp src/editor/noteresultdraw.cpp src/editor/chart.cpp src/editor/numbuf.cpp src/editor/queuemodel.cpp src/editor/queuesim.cpp src/editor/queuepage.cpp)
  # Random edits checked against a plain std::string model, and unit tests.
  add_executable(blit_fuzz tests/fuzz_buffer.cpp src/editor/tree.cpp src/editor/git.cpp src/editor/conflictread.cpp src/editor/jj.cpp src/editor/instance.cpp src/editor/folds.cpp src/editor/tests.cpp src/editor/cargotests.cpp src/editor/gotests.cpp src/editor/bazeltests.cpp src/editor/bazel.cpp src/editor/checkfail.cpp src/editor/dejagnutests.cpp src/editor/littests.cpp src/editor/asm.cpp src/editor/notebook.cpp src/editor/htmldoc.cpp src/editor/nbview.cpp src/editor/markdown.cpp src/editor/wrap.cpp src/editor/dap.cpp src/editor/childlink.cpp src/editor/look.cpp src/editor/raster.cpp src/editor/diagram.cpp src/editor/flowchart.cpp src/editor/classdiagram.cpp src/editor/sequence.cpp src/editor/pie.cpp src/editor/gantt.cpp src/editor/mindmap.cpp src/editor/wavedrom.cpp src/editor/timingcheck.cpp ${BLIT_DIAGRAM_LANGUAGES})
  target_include_directories(blit_fuzz SYSTEM PRIVATE third_party/openexr/external/zstd/lib)
  target_link_libraries(blit_fuzz PRIVATE blit_lexbor blit_core blit_view blit_syntax blit_lsp blit_archive SDL3::SDL3 ZLIB::ZLIB)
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
  add_executable(blit_isa_test tests/isa_test.cpp src/editor/isa.cpp src/editor/asm.cpp src/editor/gpuwaves.cpp src/editor/gpusample.cpp src/editor/gpukit.cpp src/editor/gpucode.cpp src/editor/gpuamd.cpp src/editor/gpuamdflow.cpp src/editor/gpuflow.cpp)
  target_link_libraries(blit_isa_test PRIVATE blit_syntax blit_lsp)
  # GPU code from every vendor (src/editor/gpucode.hpp): its commands made, its compilers' and disassemblers' text read (tests/gpucode_test.cpp).
  add_executable(blit_gpucode_test tests/gpucode_test.cpp src/editor/gpucode.cpp src/editor/gpuamd.cpp src/editor/gpuamdflow.cpp src/editor/gpuflow.cpp src/editor/gpumetal.cpp src/editor/gpunvidia.cpp src/editor/gpunvidiaflow.cpp src/editor/gpuspirv.cpp src/editor/gpukit.cpp src/editor/isa.cpp src/editor/asm.cpp src/editor/ir.cpp src/editor/ircompilers.cpp src/editor/irllvm.cpp)
  target_link_libraries(blit_gpucode_test PRIVATE blit_syntax blit_lsp)
  add_test(NAME gpucode COMMAND blit_gpucode_test ${CMAKE_SOURCE_DIR}/tests/gpu/code)
  # Threads that part, barriers some never reach and spills, found in that code (src/editor/gpuflow.hpp, tests/gpuflow_test.cpp).
  add_executable(blit_gpuflow_test tests/gpuflow_test.cpp src/editor/gpucode.cpp src/editor/gpuamd.cpp src/editor/gpuamdflow.cpp src/editor/gpuflow.cpp src/editor/gpunvidia.cpp src/editor/gpunvidiaflow.cpp src/editor/gpukit.cpp src/editor/isa.cpp src/editor/asm.cpp)
  target_link_libraries(blit_gpuflow_test PRIVATE blit_syntax blit_lsp)
  add_test(NAME gpuflow COMMAND blit_gpuflow_test ${CMAKE_SOURCE_DIR}/tests/gpu/flow)
  add_executable(blit_trace_test tests/trace_test.cpp src/editor/traceindex.cpp src/editor/tracereaders.cpp src/editor/traceperfetto.cpp src/editor/traceview.cpp src/editor/sysview.cpp)
  target_link_libraries(blit_trace_test PRIVATE blit_lsp blit_core)
  # A CPU's function traces, uftrace's and magic-trace's (tests/tracecpu_test.cpp), for tests/drive/tracecpu.py.
  add_executable(blit_tracecpu_test tests/tracecpu_test.cpp src/editor/traceuftrace.cpp src/editor/tracefxt.cpp src/editor/tracecpufiles.cpp src/editor/traceprofile.cpp src/editor/traceindex.cpp src/editor/traceview.cpp)
  target_link_libraries(blit_tracecpu_test PRIVATE blit_archive blit_core)
  # A cluster's ranks on one clock: OTF2 archives and Nsight Systems' exports (tests/ranktrace_test.cpp).
  add_executable(blit_ranktrace_test tests/ranktrace_test.cpp src/editor/gpulinks.cpp src/editor/graphfold.cpp src/editor/traceview.cpp src/editor/traceindex.cpp src/editor/tracereaders.cpp src/editor/traceperfetto.cpp src/editor/tracecsv.cpp src/editor/tracerocpd.cpp src/editor/tracensys.cpp src/editor/nsysexport.cpp src/editor/traceotf2.cpp src/editor/sysview.cpp src/editor/systrace.cpp src/editor/datafile.cpp src/editor/matfile.cpp src/editor/xmltree.cpp src/editor/hdfstore.cpp src/editor/engine.cpp)
  target_link_libraries(blit_ranktrace_test PRIVATE blit_archive blit_lsp blit_core blit_sqlite)
  add_test(NAME ranktrace_readers COMMAND blit_ranktrace_test)
  add_dependencies(blit blit_ranktrace_test)
  # What the trace readers make of cut, odd and unfinished traces, and how the Trace tab draws them (tests/tracereaders_test.cpp).
  add_executable(blit_tracereaders_test tests/tracereaders_test.cpp src/editor/gpulinks.cpp src/editor/graphfold.cpp src/editor/traceview.cpp src/editor/traceindex.cpp src/editor/tracereaders.cpp src/editor/traceperfetto.cpp src/editor/tracecsv.cpp src/editor/tracerocpd.cpp src/editor/tracensys.cpp src/editor/nsysexport.cpp src/editor/traceotf2.cpp src/editor/sysview.cpp src/editor/systrace.cpp src/editor/datafile.cpp src/editor/matfile.cpp src/editor/hdfstore.cpp src/editor/engine.cpp)
  target_link_libraries(blit_tracereaders_test PRIVATE blit_archive blit_lsp blit_core blit_sqlite)
  add_test(NAME tracereaders COMMAND blit_tracereaders_test)
  # A GPU's memory and copies over one program's trace by each vendor's tools (tests/gpumemory_test.cpp).
  add_executable(blit_gpumemory_test tests/gpumemory_test.cpp src/editor/gpumemory.cpp src/editor/gpucopies.cpp src/editor/gpuplace.cpp src/editor/heapmap.cpp src/editor/gpulinks.cpp src/editor/graphfold.cpp src/editor/traceview.cpp src/editor/traceindex.cpp src/editor/tracereaders.cpp src/editor/traceperfetto.cpp src/editor/tracecsv.cpp src/editor/tracerocpd.cpp src/editor/tracensys.cpp src/editor/nsysexport.cpp src/editor/traceotf2.cpp src/editor/sysview.cpp src/editor/systrace.cpp src/editor/datafile.cpp src/editor/matfile.cpp src/editor/xmltree.cpp src/editor/hdfstore.cpp src/editor/engine.cpp)
  target_link_libraries(blit_gpumemory_test PRIVATE blit_archive blit_lsp blit_core blit_sqlite)
  add_test(NAME gpumemory COMMAND blit_gpumemory_test)
  # GPU memory accesses worked out from their index, against counts taken on real GPUs (tests/bankpattern_test.cpp).
  add_executable(blit_bankpattern_test tests/bankpattern_test.cpp src/editor/bankpattern.cpp)
  target_link_libraries(blit_bankpattern_test PRIVATE blit_core)
  add_test(NAME bankpattern COMMAND blit_bankpattern_test)
  # What GPUs sent each other, and over which link: Nsight Systems', rocpd's and rocprofv3's traces, nvidia-smi's and amd-smi's links (tests/gpulinks_test.cpp).
  add_executable(blit_gpulinks_test tests/gpulinks_test.cpp src/editor/gpulinks.cpp src/editor/graphfold.cpp src/editor/traceview.cpp src/editor/traceindex.cpp src/editor/tracereaders.cpp src/editor/traceperfetto.cpp src/editor/tracecsv.cpp src/editor/tracerocpd.cpp src/editor/tracensys.cpp src/editor/nsysexport.cpp src/editor/traceotf2.cpp src/editor/sysview.cpp src/editor/systrace.cpp src/editor/datafile.cpp src/editor/matfile.cpp src/editor/xmltree.cpp src/editor/hdfstore.cpp src/editor/engine.cpp)
  target_link_libraries(blit_gpulinks_test PRIVATE blit_archive blit_lsp blit_core blit_sqlite)
  add_test(NAME gpulinks_readers COMMAND blit_gpulinks_test)
  add_dependencies(blit blit_gpulinks_test)
  # A board's core dump read and served to gdb (tests/dump_test.cpp).
  add_executable(blit_dump_test tests/dump_test.cpp)
  target_link_libraries(blit_dump_test PRIVATE blit_core)
  add_test(NAME dump COMMAND blit_dump_test ${CMAKE_SOURCE_DIR}/tests/zephyr)

  # The crash dump a board keeps in its flash (tests/flashdump_test.cpp).
  add_executable(blit_flashdump_test tests/flashdump_test.cpp src/editor/dumpplace.cpp)
  target_link_libraries(blit_flashdump_test PRIVATE blit_core)
  add_test(NAME flashdumpread COMMAND blit_flashdump_test ${CMAKE_SOURCE_DIR}/tests/flashdump ${CMAKE_SOURCE_DIR}/tests/zephyr)
  # The fault report's tables, for what QEMU cannot make (tests/drive/faults.py).
  add_executable(blit_fault_test tests/fault_test.cpp)
  target_link_libraries(blit_fault_test PRIVATE blit_core)
  # The size view's map reader and treemap (tests/sizemap_test.cpp).
  add_executable(blit_sizemap_test tests/sizemap_test.cpp)
  target_link_libraries(blit_sizemap_test PRIVATE blit_core)
  add_test(NAME sizemap COMMAND blit_sizemap_test ${CMAKE_SOURCE_DIR}/tests/sizemap)
  add_executable(blit_livewatch_test tests/livewatch_test.cpp src/editor/livewatch.cpp src/editor/loopback.cpp)
  target_link_libraries(blit_livewatch_test PRIVATE blit_core blit_lsp)
  add_test(NAME livewatch COMMAND blit_livewatch_test)
  # The link to a tool's port: tried again, stopped, and a port listened on for "localhost" (tests/loopback_test.cpp).
  add_executable(blit_loopback_test tests/loopback_test.cpp src/editor/loopback.cpp)
  target_link_libraries(blit_loopback_test PRIVATE blit_core)
  add_test(NAME loopback COMMAND blit_loopback_test)
  # What a board's stream lost: RTT rings watched over simulated time (tests/streamloss_test.cpp).
  add_executable(blit_streamloss_test tests/streamloss_test.cpp src/editor/streamloss.cpp)
  target_link_libraries(blit_streamloss_test PRIVATE blit_core)
  add_test(NAME streamloss COMMAND blit_streamloss_test)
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
  add_executable(blit_wavedecode_test tests/wavedecode_test.cpp src/editor/wavedecode.cpp src/editor/wavevirtual.cpp src/editor/hdlexpr.cpp src/editor/fft.cpp src/editor/regspace.cpp src/editor/svd.cpp src/editor/svreg.cpp src/editor/xmltree.cpp src/editor/wavecapture.cpp)
  target_link_libraries(blit_wavedecode_test PRIVATE blit_archive blit_lsp blit_core)
  add_test(NAME wavedecode COMMAND blit_wavedecode_test ${CMAKE_SOURCE_DIR}/tests/busregs)
  # Files of arrays (netCDF, Zarr): their readers, what chunks are packed with, the advice, the tree and the table (tests/arraystore_test.cpp).
  add_executable(blit_arraystore_test tests/arraystore_test.cpp src/editor/arraystore.cpp src/editor/arrayvalue.cpp src/editor/arraytable.cpp src/editor/chunkadvice.cpp src/editor/chunkcodec.cpp src/editor/netcdf.cpp src/editor/zarrstore.cpp)
  target_include_directories(blit_arraystore_test SYSTEM PRIVATE third_party/openexr/external/zstd/lib)
  target_link_libraries(blit_arraystore_test PRIVATE blit_archive blit_lsp blit_core)
  add_test(NAME arraystore COMMAND blit_arraystore_test ${CMAKE_SOURCE_DIR}/tests/arrays)
  # Nsight Compute's reports read into the Compute tab, and one compared with another (tests/ncureport_test.cpp).
  add_executable(blit_ncureport_test tests/ncureport_test.cpp src/editor/ncureport.cpp src/editor/ncusource.cpp src/editor/compute.cpp src/editor/chunkcodec.cpp src/editor/chart.cpp src/editor/memchart.cpp src/editor/look.cpp src/editor/sql.cpp src/editor/sqldb.cpp src/editor/sqldb_sqlite.cpp src/editor/sqldb_postgres.cpp src/editor/sqltext.cpp)
  target_include_directories(blit_ncureport_test SYSTEM PRIVATE third_party/openexr/external/zstd/lib)
  target_link_libraries(blit_ncureport_test PRIVATE blit_archive blit_lsp blit_core blit_sqlite)
  add_test(NAME ncureport COMMAND blit_ncureport_test)
  add_dependencies(blit blit_ncureport_test)
  # Sound files of every kind of sample, and their waveform, spectrogram and tones (tests/audio_test.cpp).
  add_executable(blit_audio_test tests/audio_test.cpp src/editor/audiofile.cpp src/editor/audioview.cpp src/editor/fft.cpp)
  target_link_libraries(blit_audio_test PRIVATE blit_core)
  add_test(NAME audiofile COMMAND blit_audio_test)
  # A shader run live: what its SPIR-V wants, its language and compilers, its inputs (tests/spirvread_test.cpp, shaderlang_test.cpp, shaderinputs_test.cpp).
  add_executable(blit_spirvread_test tests/spirvread_test.cpp src/gpu/spirvread.cpp)
  target_include_directories(blit_spirvread_test PRIVATE src/gpu)
  target_link_libraries(blit_spirvread_test PRIVATE blit_core)
  add_test(NAME spirvread COMMAND blit_spirvread_test ${CMAKE_SOURCE_DIR}/tests/shaders)
  add_executable(blit_shaderlang_test tests/shaderlang_test.cpp src/editor/shaderlang.cpp)
  target_link_libraries(blit_shaderlang_test PRIVATE blit_core)
  add_test(NAME shaderlang COMMAND blit_shaderlang_test)
  add_executable(blit_shaderinputs_test tests/shaderinputs_test.cpp src/editor/shaderinputs.cpp src/editor/shaderlang.cpp)
  target_link_libraries(blit_shaderinputs_test PRIVATE blit_core)
  add_test(NAME shaderinputs COMMAND blit_shaderinputs_test)
  # Graphics captures: RenderDoc's files against its own XML of them (tests/gfxcapture_test.cpp).
  add_executable(blit_gfxcapture_test tests/gfxcapture_test.cpp src/editor/gfxcapture.cpp src/editor/gfxxml.cpp src/editor/xmltree.cpp)
  target_link_libraries(blit_gfxcapture_test PRIVATE blit_archive blit_lsp blit_core ZLIB::ZLIB)
  add_test(NAME gfxcapture COMMAND blit_gfxcapture_test ${CMAKE_SOURCE_DIR}/tests/graphics)
  # What a captured frame did, its state, its pictures and its page (tests/gfxframe_test.cpp).
  add_executable(blit_gfxframe_test tests/gfxframe_test.cpp src/editor/gfxcapture.cpp src/editor/gfxframe.cpp src/editor/gfxpage.cpp src/editor/gfxpicture.cpp src/editor/gfxxml.cpp src/editor/texdata.cpp src/editor/xmltree.cpp)
  target_link_libraries(blit_gfxframe_test PRIVATE blit_archive blit_bcdec blit_lsp blit_core blit_openexr ZLIB::ZLIB)
  add_test(NAME gfxframe COMMAND blit_gfxframe_test ${CMAKE_SOURCE_DIR}/tests/graphics)
  # A picture's own pixels, for the one under the mouse (tests/picturepixels_test.cpp).
  add_executable(blit_picturepixels_test tests/picturepixels_test.cpp src/editor/picturepixels.cpp src/editor/texdata.cpp)
  target_link_libraries(blit_picturepixels_test PRIVATE blit_gpu blit_archive blit_lsp blit_core blit_openexr ZLIB::ZLIB)
  add_test(NAME picturepixels COMMAND blit_picturepixels_test)
  # GPU graphs as CUDA, HIP and SYCL print them, and a frame's command buffers, drawn through one format (tests/gpugraph_test.cpp).
  add_executable(blit_gpugraph_test tests/gpugraph_test.cpp src/editor/gpugraph.cpp src/editor/gpugraphdot.cpp src/editor/graphfold.cpp src/editor/gfxcommands.cpp src/editor/gfxcapture.cpp src/editor/gfxframe.cpp src/editor/gfxxml.cpp src/editor/texdata.cpp src/editor/xmltree.cpp)
  target_link_libraries(blit_gpugraph_test PRIVATE blit_archive blit_bcdec blit_lsp blit_core blit_openexr ZLIB::ZLIB)
  add_test(NAME gpugraph COMMAND blit_gpugraph_test ${CMAKE_SOURCE_DIR}/tests/gpugraphs ${CMAKE_SOURCE_DIR}/tests/graphics)
  # AMD's RGP profiles as traces, real ones of three generations among them (tests/rgpfile_test.cpp).
  add_executable(blit_rgpfile_test tests/rgpfile_test.cpp src/editor/rgpfile.cpp src/editor/sqtt.cpp src/editor/traceindex.cpp)
  target_link_libraries(blit_rgpfile_test PRIVATE blit_core)
  add_test(NAME rgpfile COMMAND blit_rgpfile_test ${CMAKE_SOURCE_DIR}/tests/graphics)
  # The wave tab's rows made by scripts and models, and timing violations out of simulators' logs.
  add_executable(blit_timinglog_test tests/timinglog_test.cpp src/editor/timinglog.cpp)
  target_link_libraries(blit_timinglog_test PRIVATE blit_archive blit_lsp blit_core)
  add_test(NAME timinglog COMMAND blit_timinglog_test ${CMAKE_SOURCE_DIR}/tests/timinglog)
  add_executable(blit_wavescript_test tests/wavescript_test.cpp src/editor/wavecompare.cpp src/editor/wavescript.cpp src/editor/wavemodel.cpp src/editor/waveview.cpp src/editor/wavevirtual.cpp src/editor/hdlexpr.cpp)
  target_link_libraries(blit_wavescript_test PRIVATE blit_archive blit_lsp blit_core)
  add_test(NAME wavescript COMMAND blit_wavescript_test)
  add_executable(blit_matlive_test tests/matlive_test.cpp src/editor/matlive.cpp src/editor/matlivehelper.cpp src/editor/matliverun.cpp src/editor/matlabsession.cpp)
  target_link_libraries(blit_matlive_test PRIVATE blit_archive blit_lsp blit_core)
  add_test(NAME matlive COMMAND blit_matlive_test)
  add_executable(blit_streamplot_test tests/streamplot_test.cpp)
  target_link_libraries(blit_streamplot_test PRIVATE blit_core)
  add_test(NAME streamplot COMMAND blit_streamplot_test)
  # A device's tab asked for its plot while its recogniser is busy (tests/streamtab_test.cpp).
  add_executable(blit_streamtab_test tests/streamtab_test.cpp src/editor/streamtab.cpp)
  target_link_libraries(blit_streamtab_test PRIVATE blit_core blit_view)
  target_include_directories(blit_streamtab_test PRIVATE src/editor)
  add_test(NAME streamtab COMMAND blit_streamtab_test)
  add_executable(blit_jobqueue_test tests/jobqueue_test.cpp)
  target_link_libraries(blit_jobqueue_test PRIVATE blit_core)
  add_test(NAME jobqueue COMMAND blit_jobqueue_test)
  # What is typed in a list, read: words, "ext:cpp", "!word" (fuzzy.cpp).
  add_executable(blit_pickfilter_test tests/pickfilter_test.cpp)
  target_link_libraries(blit_pickfilter_test PRIVATE blit_agentcore)
  add_test(NAME pickfilter COMMAND blit_pickfilter_test)
  # What a search takes for a match (tests/findmatch_test.cpp): whole words, letters' other cases, a search typed on, one
  # another machine makes, the folders of a scope.
  add_executable(blit_findmatch_test tests/findmatch_test.cpp)
  target_link_libraries(blit_findmatch_test PRIVATE blit_core)
  add_test(NAME findmatch COMMAND ${blit_test_home} $<TARGET_FILE:blit_findmatch_test>)
  # A change in call order: git's lines read, callers told from declarations (tests/callorder_test.cpp).
  add_executable(blit_callorder_test tests/callorder_test.cpp src/editor/callorder.cpp)
  target_link_libraries(blit_callorder_test PRIVATE blit_core)
  add_test(NAME callorder COMMAND blit_callorder_test)
  # HDL names looked up in the sources' index (tests/hdlnames_test.cpp).
  add_executable(blit_hdlnames_test tests/hdlnames_test.cpp src/editor/hdlblocks.cpp src/editor/hdlindex.cpp src/editor/vhdlindex.cpp src/editor/hdlexpr.cpp src/editor/hdltokens.cpp src/editor/rtlmodel.cpp src/editor/rtlverilog.cpp src/editor/rtlvhdl.cpp src/editor/rtlcheck.cpp)
  target_link_libraries(blit_hdlnames_test PRIVATE blit_core)
  add_test(NAME hdlnames COMMAND blit_hdlnames_test)
  add_executable(blit_itm_test tests/itm_test.cpp)
  target_link_libraries(blit_itm_test PRIVATE blit_core)
  add_test(NAME itm COMMAND blit_itm_test)
  add_executable(blit_kconfig_test tests/kconfig_test.cpp)
  target_link_libraries(blit_kconfig_test PRIVATE blit_lsp)
  add_test(NAME kconfig COMMAND blit_kconfig_test)
  add_executable(blit_folderopts_test tests/folderopts_test.cpp src/editor/folderopts.cpp)
  target_link_libraries(blit_folderopts_test PRIVATE blit_core)
  add_test(NAME folderopts COMMAND blit_folderopts_test)
  add_executable(blit_overrides_test tests/overrides_test.cpp)
  target_link_libraries(blit_overrides_test PRIVATE blit_core)
  add_test(NAME overrides COMMAND blit_overrides_test)
  add_executable(blit_profilematch_test tests/profilematch_test.cpp)
  target_link_libraries(blit_profilematch_test PRIVATE blit_core)
  add_test(NAME profilematch COMMAND blit_profilematch_test)
  # Who covers whom among what scripts register, and what is there again after (src/editor/scriptsetup.hpp, src/core/keymap.hpp).
  add_executable(blit_setuprules_test tests/setuprules_test.cpp)
  target_include_directories(blit_setuprules_test PRIVATE src/editor)
  target_link_libraries(blit_setuprules_test PRIVATE blit_core)
  add_test(NAME setuprules COMMAND blit_setuprules_test)
  add_executable(blit_workspacefile_test tests/workspacefile_test.cpp)
  target_link_libraries(blit_workspacefile_test PRIVATE blit_core)
  add_test(NAME workspacefile COMMAND blit_workspacefile_test)
  add_executable(blit_ioc_test tests/ioc_test.cpp)
  target_link_libraries(blit_ioc_test PRIVATE blit_core)
  add_executable(blit_stackdepth_test tests/stackdepth_test.cpp)
  target_link_libraries(blit_stackdepth_test PRIVATE blit_core)
  add_test(NAME stackdepth COMMAND blit_stackdepth_test)
  # Variants of a script's lines: wrapped, switched, back as they were.
  add_executable(blit_variants_test tests/variants_test.cpp src/editor/variants.cpp)
  target_link_libraries(blit_variants_test PRIVATE blit_core)
  add_test(NAME variants COMMAND blit_variants_test)
  # Which commands and paths write to hardware (scripts need it armed).
  add_executable(blit_hwtools_test tests/hwtools_test.cpp)
  target_link_libraries(blit_hwtools_test PRIVATE blit_core)
  add_test(NAME hwtools COMMAND blit_hwtools_test)
  add_executable(blit_boardactions_test tests/boardactions_test.cpp)
  target_link_libraries(blit_boardactions_test PRIVATE blit_core)
  add_test(NAME boardactions COMMAND blit_boardactions_test ${CMAKE_SOURCE_DIR}/tests/boardactions)
  add_executable(blit_rtos_test tests/rtos_test.cpp)
  target_link_libraries(blit_rtos_test PRIVATE blit_core)
  add_test(NAME rtos COMMAND blit_rtos_test)
  # The live heap map: its model, the file blit's allocator writes, the heaps of a board's allocators, the map drawn (tests/heapmap_test.cpp).
  add_executable(blit_heapmap_test tests/heapmap_test.cpp src/editor/heapmap.cpp src/editor/heapfile.cpp src/editor/heaptarget.cpp src/editor/heapdraw.cpp)
  target_link_libraries(blit_heapmap_test PRIVATE blit_core)
  add_test(NAME heapmaps COMMAND blit_heapmap_test)
  # Its maps kept as files, and two compared by holder (tests/heapkept_test.cpp).
  add_executable(blit_heapkept_test tests/heapkept_test.cpp src/editor/heapkept.cpp src/editor/heapmap.cpp)
  target_link_libraries(blit_heapkept_test PRIVATE blit_core)
  add_test(NAME heapkept COMMAND blit_heapkept_test)
  # The RP2040's and RP2350's PIO: instructions disassembled, state machines read, programs found (tests/pio_test.cpp).
  add_executable(blit_pio_test tests/pio_test.cpp)
  target_link_libraries(blit_pio_test PRIVATE blit_core)
  add_test(NAME pio COMMAND blit_pio_test)
  # llvm-mca's input, options and report (tests/mca_test.cpp).
  add_executable(blit_mca_test tests/mca_test.cpp src/editor/topdown.cpp src/editor/energy.cpp src/editor/omniprobe.cpp)
  target_link_libraries(blit_mca_test PRIVATE blit_core blit_lsp)
  add_test(NAME mca COMMAND blit_mca_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/cputune)
  # A test's RUN lines read for the tools they run (tests/runlines_test.cpp).
  add_executable(blit_runlines_test tests/runlines_test.cpp)
  target_link_libraries(blit_runlines_test PRIVATE blit_core)
  add_test(NAME runlines COMMAND blit_runlines_test)
  # An assembly file read for llvm-mca, and what it is given for one (tests/asmsource_test.cpp).
  add_executable(blit_asmsource_test tests/asmsource_test.cpp)
  target_link_libraries(blit_asmsource_test PRIVATE blit_core)
  add_test(NAME asmsource COMMAND blit_asmsource_test)
  # Recordings read and programs recorded, perf a stand-in (tests/recording_test.cpp).
  add_executable(blit_recording_test tests/recording_test.cpp)
  target_link_libraries(blit_recording_test PRIVATE blit_core)
  add_test(NAME recordings COMMAND blit_recording_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/profile)
  # Compilers' IRs read, shown beside their source and made (tests/ir_test.cpp).
  add_executable(blit_ir_test tests/ir_test.cpp src/editor/ir.cpp src/editor/ircompilers.cpp src/editor/irgimple.cpp src/editor/irllvm.cpp src/editor/irmlir.cpp src/editor/irrtl.cpp)
  target_link_libraries(blit_ir_test PRIVATE blit_syntax)
  add_test(NAME irread COMMAND blit_ir_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/ir)
  # Builds of LLVM and GCC of one's own, and the compiler a file is given from them (tests/ircompilers_test.cpp).
  add_executable(blit_ircompilers_test tests/ircompilers_test.cpp src/editor/ir.cpp src/editor/ircompilers.cpp)
  target_link_libraries(blit_ircompilers_test PRIVATE blit_syntax)
  add_test(NAME ircompilers COMMAND blit_ircompilers_test)
  # Functions' blocks, dominators and calls out of each IR, and their graphs, laid out (tests/irgraph_test.cpp).
  add_executable(blit_irgraph_test tests/irgraph_test.cpp src/editor/ir.cpp src/editor/ircompilers.cpp src/editor/irgimple.cpp src/editor/irgraph.cpp src/editor/graphfold.cpp src/editor/irllvm.cpp src/editor/irmlir.cpp src/editor/irrtl.cpp src/editor/diagramtab.cpp src/editor/chart.cpp src/editor/numbuf.cpp src/editor/raster.cpp src/editor/diagram.cpp src/editor/flowchart.cpp src/editor/classdiagram.cpp src/editor/sequence.cpp src/editor/pie.cpp src/editor/gantt.cpp src/editor/mindmap.cpp src/editor/wavedrom.cpp src/editor/timingcheck.cpp ${BLIT_DIAGRAM_LANGUAGES} src/editor/markdown.cpp src/editor/look.cpp)
  target_link_libraries(blit_irgraph_test PRIVATE blit_core blit_view blit_syntax)
  add_test(NAME irgraph COMMAND blit_irgraph_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/ir)
  # A chip's memory map: laid out, its linker script and header written, scripts read back in (tests/memmap_test.cpp).
  add_executable(blit_memmap_test tests/memmap_test.cpp src/editor/diagramtab.cpp src/editor/chart.cpp src/editor/numbuf.cpp src/editor/raster.cpp src/editor/diagram.cpp src/editor/flowchart.cpp src/editor/classdiagram.cpp src/editor/sequence.cpp src/editor/pie.cpp src/editor/gantt.cpp src/editor/mindmap.cpp src/editor/wavedrom.cpp src/editor/timingcheck.cpp ${BLIT_DIAGRAM_LANGUAGES} src/editor/markdown.cpp src/editor/look.cpp)
  target_link_libraries(blit_memmap_test PRIVATE blit_core blit_view blit_syntax)
  add_test(NAME memmapread COMMAND blit_memmap_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/memmap)
  # What a build on another machine sends back: the rules, the lines for sh, what is copied (tests/artifactsync_test.cpp).
  add_executable(blit_artifactsync_test tests/artifactsync_test.cpp src/editor/artifactsync.cpp)
  target_link_libraries(blit_artifactsync_test PRIVATE blit_core blit_sign)
  add_test(NAME artifactsync COMMAND blit_artifactsync_test)
  # What a flash will hold: checked, drawn, found in a project's files; how full the linker's regions are (tests/flashlayout_test.cpp).
  add_executable(blit_flashlayout_test tests/flashlayout_test.cpp src/editor/flashlayout.cpp src/editor/flashparts.cpp src/editor/devicetree.cpp src/editor/flashfind.cpp src/editor/regionuse.cpp src/editor/tclread.cpp src/editor/espparts.cpp src/editor/embcheck.cpp src/editor/flash.cpp src/editor/probes.cpp src/editor/fpgaboards.cpp src/editor/fpgaboarddata.cpp src/editor/mcuboards.cpp src/editor/mcuboarddata.cpp src/editor/zephyrproj.cpp src/editor/engine.cpp src/editor/diagramtab.cpp src/editor/chart.cpp src/editor/numbuf.cpp src/editor/raster.cpp src/editor/diagram.cpp src/editor/flowchart.cpp src/editor/classdiagram.cpp src/editor/sequence.cpp src/editor/pie.cpp src/editor/gantt.cpp src/editor/mindmap.cpp src/editor/wavedrom.cpp src/editor/timingcheck.cpp ${BLIT_DIAGRAM_LANGUAGES} src/editor/markdown.cpp src/editor/look.cpp)
  target_link_libraries(blit_flashlayout_test PRIVATE blit_core blit_view blit_syntax)
  add_test(NAME flashlayoutread COMMAND blit_flashlayout_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/flashlayout)
  # Packed streams unpacked, and the filesystems, archives and images inside other files found and opened, made by the tools that make them (tests/nest_test.cpp).
  add_executable(blit_nest_test tests/nest_test.cpp)
  target_link_libraries(blit_nest_test PRIVATE blit_archive blit_sign blit_core)
  add_test(NAME nest COMMAND blit_nest_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/nest)
  # Programs, libraries, object files, archives, images and maps read into one model (tests/binfile_test.cpp), and the inspector's tabs over them (tests/bininspect_test.cpp).
  set(BLIT_BINARY_SOURCES src/editor/bytevalues.cpp src/editor/valuedecode.cpp src/editor/numformat.cpp src/editor/numbercol.cpp src/editor/binabi.cpp src/editor/binabicc.cpp src/editor/binabicommit.cpp src/editor/binabigail.cpp src/editor/binabitab.cpp src/editor/binarchive.cpp src/editor/binbreak.cpp src/editor/binchecks.cpp src/editor/bincode.cpp src/editor/bincompare.cpp src/editor/bincontents.cpp src/editor/bindebug.cpp src/editor/bindiff.cpp src/editor/binelf.cpp src/editor/binfile.cpp src/editor/binhex.cpp src/editor/binimage.cpp src/editor/bininspect.cpp src/editor/binmacho.cpp src/editor/binmoved.cpp src/editor/binnested.cpp src/editor/binparts.cpp src/editor/binsizes.cpp src/editor/binsymbols.cpp src/editor/bintabs.cpp src/editor/checksum.cpp src/editor/custominsn.cpp src/editor/custominsnsets.cpp src/editor/debuginfo.cpp src/editor/debugshare.cpp src/editor/debugsplit.cpp src/editor/dwarfwords.cpp src/editor/fwtree.cpp src/editor/objcode.cpp src/editor/partsexport.cpp src/editor/partslist.cpp src/editor/partspackages.cpp src/editor/rawdisasm.cpp src/editor/storedcheck.cpp src/editor/xmltree.cpp)
  add_executable(blit_binfile_test tests/binfile_test.cpp ${BLIT_BINARY_SOURCES})
  target_link_libraries(blit_binfile_test PRIVATE blit_core blit_view blit_archive blit_sign)
  add_test(NAME binfile COMMAND blit_binfile_test ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  add_executable(blit_bininspect_test tests/bininspect_test.cpp ${BLIT_BINARY_SOURCES})
  target_link_libraries(blit_bininspect_test PRIVATE blit_core blit_view blit_archive blit_sign)
  add_test(NAME bininspect COMMAND blit_bininspect_test ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  # A program's debug information read, and its bytes added up by section, source, symbol and template (tests/debuginfo_test.cpp).
  add_executable(blit_debuginfo_test tests/debuginfo_test.cpp ${BLIT_BINARY_SOURCES})
  target_link_libraries(blit_debuginfo_test PRIVATE blit_core blit_view blit_archive blit_sign)
  add_test(NAME debuginfo COMMAND blit_debuginfo_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/debuginfo)
  # What GCC and Clang make of each loop, from their reports (tests/loopreport_test.cpp).
  add_executable(blit_loopreport_test tests/loopreport_test.cpp src/editor/loopreport.cpp src/editor/ir.cpp src/editor/ircompilers.cpp src/editor/irgimple.cpp src/editor/irgraph.cpp src/editor/graphfold.cpp src/editor/irllvm.cpp src/editor/irmlir.cpp src/editor/irrtl.cpp)
  target_link_libraries(blit_loopreport_test PRIVATE blit_core blit_view blit_syntax)
  add_test(NAME loopreport COMMAND blit_loopreport_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/speed)
  # Optimisation remarks by how hot a profile has their lines (tests/remarkheat_test.cpp).
  add_executable(blit_remarkheat_test tests/remarkheat_test.cpp src/editor/remarkheat.cpp src/editor/loopreport.cpp src/editor/ir.cpp src/editor/ircompilers.cpp src/editor/irgimple.cpp src/editor/irgraph.cpp src/editor/graphfold.cpp src/editor/irllvm.cpp src/editor/irmlir.cpp src/editor/irrtl.cpp)
  target_link_libraries(blit_remarkheat_test PRIVATE blit_core blit_view blit_syntax)
  add_test(NAME remarkheat COMMAND blit_remarkheat_test)
  # Fields that threads share a cache line on, from debug information and the code (tests/cacheshare_test.cpp).
  add_executable(blit_cacheshare_test tests/cacheshare_test.cpp src/editor/cacheshare.cpp src/editor/codetokens.cpp src/editor/threadcalls.cpp src/editor/signatures.cpp src/editor/signatureedit.cpp src/editor/refactorplan.cpp ${BLIT_BINARY_SOURCES})
  target_link_libraries(blit_cacheshare_test PRIVATE blit_core blit_view blit_lsp)
  add_test(NAME cacheshare COMMAND blit_cacheshare_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/speed)
  # Contended cache lines on the fields of structs, from perf c2c's report for two processors (tests/linecontend_test.cpp).
  add_executable(blit_linecontend_test tests/linecontend_test.cpp src/editor/linecontend.cpp src/editor/markdown.cpp ${BLIT_BINARY_SOURCES})
  target_link_libraries(blit_linecontend_test PRIVATE blit_core blit_view blit_archive blit_sign)
  add_test(NAME linecontend COMMAND blit_linecontend_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/c2c)
  # A struct laid out in other ways: the lines its loops bring in, and the code changed to fit (tests/datalayout_test.cpp).
  add_executable(blit_datalayout_test tests/datalayout_test.cpp src/editor/layoutplan.cpp src/editor/layoutread.cpp src/editor/layoutedit.cpp src/editor/codetokens.cpp src/editor/signatures.cpp src/editor/signatureedit.cpp src/editor/refactorplan.cpp ${BLIT_BINARY_SOURCES})
  target_link_libraries(blit_datalayout_test PRIVATE blit_core blit_view blit_lsp)
  add_test(NAME datalayout_parse COMMAND blit_datalayout_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/datalayout)
  # Coroutines' frames, virtual tables and what exceptions add, read from the objects of two compilers for four processors (tests/cxxlayout_test.cpp).
  add_executable(blit_cxxlayout_test tests/cxxlayout_test.cpp src/editor/coroframe.cpp src/editor/cxxobject.cpp src/editor/excost.cpp src/editor/ir.cpp src/editor/irclangast.cpp src/editor/ircompilers.cpp src/editor/irgcctree.cpp src/editor/syntaxtree.cpp src/editor/vtables.cpp ${BLIT_BINARY_SOURCES})
  target_link_libraries(blit_cxxlayout_test PRIVATE blit_core blit_view blit_archive blit_sign)
  add_test(NAME cxxlayout_parse COMMAND blit_cxxlayout_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/cxxlayout)
  # Two builds' ABI compared: two checkers' reports and dumps read (tests/binabi_test.cpp).
  add_executable(blit_binabi_test tests/binabi_test.cpp ${BLIT_BINARY_SOURCES})
  target_link_libraries(blit_binabi_test PRIVATE blit_core blit_view blit_archive blit_sign)
  add_test(NAME binabi COMMAND blit_binabi_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/abi)
  # Checksums, CRCs and hashes against their published values, and those stored in files (tests/checksum_test.cpp).
  add_executable(blit_checksum_test tests/checksum_test.cpp src/editor/checksum.cpp src/editor/storedcheck.cpp)
  target_link_libraries(blit_checksum_test PRIVATE blit_core blit_archive blit_sign)
  add_test(NAME checksum COMMAND blit_checksum_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/nest)
  # What a build is made of, down to a nested image's packages, and its SPDX and CycloneDX (tests/partslist_test.cpp).
  add_executable(blit_partslist_test tests/partslist_test.cpp ${BLIT_BINARY_SOURCES})
  target_link_libraries(blit_partslist_test PRIVATE blit_core blit_view blit_archive blit_sign)
  add_test(NAME partslist COMMAND blit_partslist_test ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  # JSON somebody wrote, changed in one place with the rest left as it was (tests/jsonedit_test.cpp).
  add_executable(blit_jsonedit_test tests/jsonedit_test.cpp)
  target_link_libraries(blit_jsonedit_test PRIVATE blit_base)
  add_test(NAME jsonedit COMMAND blit_jsonedit_test)

  # A hardware handoff read, the bare-metal project made from it, and a newer one laid over it (tests/handoff_test.cpp).
  add_executable(blit_handoff_test tests/handoff_test.cpp src/editor/handoff.cpp src/editor/handoffxsa.cpp src/editor/handofflitex.cpp src/editor/softcore.cpp src/editor/softproj.cpp src/editor/psinit.cpp src/editor/regspace.cpp src/editor/svd.cpp src/editor/svreg.cpp src/editor/xmltree.cpp src/editor/memmap.cpp src/editor/buildlist.cpp)
  target_include_directories(blit_handoff_test PRIVATE ${CMAKE_BINARY_DIR})  # (embed/)
  add_dependencies(blit_handoff_test blit_embed_lists)
  target_link_libraries(blit_handoff_test PRIVATE blit_archive blit_lsp blit_core)
  add_test(NAME handoffread COMMAND blit_handoff_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/handoff)
  # The IR after each of a compiler's passes: recordings of three compilers read, compared and searched (tests/irpasses_test.cpp).
  add_executable(blit_irpasses_test tests/irpasses_test.cpp src/editor/git.cpp src/editor/conflictread.cpp src/editor/jj.cpp src/editor/ir.cpp src/editor/ircompilers.cpp src/editor/irgimple.cpp src/editor/irllvm.cpp src/editor/irmlir.cpp src/editor/irpasses.cpp src/editor/irpassesgcc.cpp src/editor/irpassesllvm.cpp src/editor/irpassesmlir.cpp src/editor/irrtl.cpp)
  target_link_libraries(blit_irpasses_test PRIVATE blit_core blit_syntax)
  add_test(NAME irpassesread COMMAND blit_irpasses_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/ir/passes)
  # The source's places in compilers' assembly and IR, for two compilers and three targets (tests/lineplaces_test.cpp).
  add_executable(blit_lineplaces_test tests/lineplaces_test.cpp src/editor/asm.cpp src/editor/ir.cpp src/editor/ircompilers.cpp src/editor/irgimple.cpp src/editor/irllvm.cpp src/editor/irmlir.cpp src/editor/irrtl.cpp)
  target_link_libraries(blit_lineplaces_test PRIVATE blit_syntax)
  add_test(NAME lineplaces COMMAND blit_lineplaces_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/ir/link)
  # Compilers' syntax trees read and linked to their source (tests/syntaxtree_test.cpp).
  add_executable(blit_syntaxtree_test tests/syntaxtree_test.cpp src/editor/ir.cpp src/editor/irclangast.cpp src/editor/ircompilers.cpp src/editor/irgcctree.cpp src/editor/syntaxtree.cpp)
  target_link_libraries(blit_syntaxtree_test PRIVATE blit_syntax)
  add_test(NAME syntaxtree COMMAND blit_syntaxtree_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/ir)
  # C++ written out plainly from two compilers' trees, and taken back where it does not compile (tests/cxxexpand_test.cpp).
  add_executable(blit_cxxexpand_test tests/cxxexpand_test.cpp src/editor/cxxexpand.cpp src/editor/cxxexpandclang.cpp src/editor/cxxexpandgcc.cpp src/editor/cxxshape.cpp src/editor/ir.cpp src/editor/irclangast.cpp src/editor/ircompilers.cpp src/editor/irgcctree.cpp src/editor/syntaxtree.cpp)
  target_link_libraries(blit_cxxexpand_test PRIVATE blit_core blit_syntax)
  add_test(NAME cxxexpandread COMMAND blit_cxxexpand_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/ir/expand)
  # Why a constraint failed, from the errors of Clang and two GCCs (tests/conceptfail_test.cpp).
  add_executable(blit_conceptfail_test tests/conceptfail_test.cpp src/editor/conceptfail.cpp src/editor/cxxshape.cpp src/editor/ir.cpp src/editor/syntaxtree.cpp)
  target_link_libraries(blit_conceptfail_test PRIVATE blit_syntax)
  add_test(NAME conceptfail COMMAND blit_conceptfail_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/concepts)
  # OpenMP's regions, threads' work and waiting in a profile (tests/openmp_test.cpp).
  add_executable(blit_openmp_test tests/openmp_test.cpp)
  target_link_libraries(blit_openmp_test PRIVATE blit_core blit_lsp SDL3::SDL3)
  add_test(NAME openmp COMMAND blit_openmp_test)
  # The time-axis bus: clocks fitted, counters unwrapped, the shared cursor (tests/timebus_test.cpp).
  add_executable(blit_timebus_test tests/timebus_test.cpp src/editor/timebus.cpp)
  target_link_libraries(blit_timebus_test PRIVATE blit_core)
  add_test(NAME timebus COMMAND blit_timebus_test)
  # System calls on a timeline: strace's and fs_usage's output as traces, bpftrace's JSON as numbers (tests/systrace_test.cpp).
  add_executable(blit_systrace_test tests/systrace_test.cpp src/editor/systrace.cpp src/editor/traceindex.cpp)
  target_link_libraries(blit_systrace_test PRIVATE blit_core)
  add_test(NAME systrace COMMAND blit_systrace_test)
  # A note's cells as the files their language servers see, and those servers' places and edits in the note (tests/lspcells_test.cpp).
  add_executable(blit_lspcells_test tests/lspcells_test.cpp)
  target_link_libraries(blit_lspcells_test PRIVATE blit_lsp)
  add_test(NAME lspcells COMMAND blit_lspcells_test)
  # The language server client against servers that are this program itself (tests/lspclient_test.cpp).
  add_executable(blit_lspclient_test tests/lspclient_test.cpp)
  target_link_libraries(blit_lspclient_test PRIVATE blit_lsp)
  add_test(NAME lspclient COMMAND blit_lspclient_test)
  # A language's comment, its grammar and its highlights, as the settings and the queries have them (tests/syntax_test.cpp).
  add_executable(blit_syntax_test tests/syntax_test.cpp)
  target_link_libraries(blit_syntax_test PRIVATE blit_syntax)
  add_test(NAME syntaxengine COMMAND blit_syntax_test)
  # A FPGA tool's report read as its tables (tests/report_test.cpp).
  add_executable(blit_report_test tests/report_test.cpp src/editor/report.cpp)
  target_link_libraries(blit_report_test PRIVATE blit_core)
  add_test(NAME report COMMAND blit_report_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/reports)
  # Rows handed to the table tab: a report's typed, sorted, added to (tests/rowtable_test.cpp).
  add_executable(blit_rowtable_test tests/rowtable_test.cpp src/editor/reportrows.cpp src/editor/rowtable.cpp src/editor/fpgaresults.cpp)
  target_link_libraries(blit_rowtable_test PRIVATE blit_core)
  add_test(NAME rowtable COMMAND blit_rowtable_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/reports)
  # A note's code blocks written out to source files, what was edited there brought back, and where in one a line of the other is (tests/literate_test.cpp).
  add_executable(blit_literate_test tests/literate_test.cpp src/editor/literate.cpp src/editor/noteblocks.cpp src/editor/notemd.cpp src/editor/git.cpp src/editor/conflictread.cpp src/editor/jj.cpp)
  target_link_libraries(blit_literate_test PRIVATE blit_core blit_lsp)
  add_test(NAME literatecode COMMAND blit_literate_test)
  # The code in a note's cells: whose language each is, its lines without what is in front of them (tests/notecells_test.cpp).
  add_executable(blit_notecells_test tests/notecells_test.cpp src/editor/notecells.cpp src/editor/noteblocks.cpp src/editor/notemd.cpp)
  target_link_libraries(blit_notecells_test PRIVATE blit_core blit_lsp)
  add_test(NAME notecells COMMAND blit_notecells_test)
  # A notebook's cells to the Debug tab and to their kernel: breakpoints and places of the document and of the cells' files (tests/celldebug_test.cpp).
  add_executable(blit_celldebug_test tests/celldebug_test.cpp src/editor/celldebug.cpp)
  target_link_libraries(blit_celldebug_test PRIVATE blit_core)
  add_test(NAME celldebug COMMAND blit_celldebug_test)
  # Arrays of a running Python: the hover's rows and a comparison's page of its answers, and the code that gives them (tests/pyarrays_test.cpp).
  add_executable(blit_pyarrays_test tests/pyarrays_test.cpp src/editor/pyarrays.cpp src/editor/arraycmp.cpp)
  target_link_libraries(blit_pyarrays_test PRIVATE blit_core)
  add_test(NAME pyarrays COMMAND blit_pyarrays_test)
  # Values written as tables and variables listed by the machine's Python (tests/pyvalue_test.cpp).
  add_executable(blit_pyvalue_test tests/pyvalue_test.cpp)
  target_include_directories(blit_pyvalue_test PRIVATE src/editor)
  target_link_libraries(blit_pyvalue_test PRIVATE blit_core)
  add_test(NAME pyvalue COMMAND blit_pyvalue_test)
  # What a note's cells said, saved in the note: which run and in what, what is out of date, new outputs put in place (tests/noteoutput_test.cpp).
  add_executable(blit_noteoutput_test tests/noteoutput_test.cpp src/editor/noteoutput.cpp src/editor/noteblocks.cpp src/editor/sqltext.cpp src/editor/notesaid.cpp src/editor/notemd.cpp src/editor/htmldoc.cpp src/editor/nbview.cpp src/editor/notebook.cpp src/editor/look.cpp src/editor/markdown.cpp src/editor/mathdraw.cpp src/editor/raster.cpp ${BLIT_DIAGRAM_LANGUAGES})
  target_link_libraries(blit_noteoutput_test PRIVATE blit_lexbor blit_core blit_microtex)
  add_test(NAME noteoutput COMMAND blit_noteoutput_test)
  # A notebook's outputs read and drawn: a terminal's colours, HTML tables, an output or a widget in a line, a running cell's (tests/nboutput_test.cpp).
  add_executable(blit_nboutput_test tests/nboutput_test.cpp src/editor/htmldoc.cpp src/editor/nbview.cpp src/editor/notebook.cpp src/editor/look.cpp src/editor/markdown.cpp src/editor/mathdraw.cpp src/editor/raster.cpp ${BLIT_DIAGRAM_LANGUAGES})
  target_link_libraries(blit_nboutput_test PRIVATE blit_lexbor blit_core blit_microtex)
  add_test(NAME nboutput COMMAND blit_nboutput_test)
  # A Jupyter notebook as a note and back, every cell, output and their order kept (tests/notebooknote_test.cpp).
  add_executable(blit_notebooknote_test tests/notebooknote_test.cpp src/editor/notebooknote.cpp src/editor/noteoutput.cpp src/editor/noteblocks.cpp src/editor/sqltext.cpp src/editor/notesaid.cpp src/editor/notemd.cpp src/editor/htmldoc.cpp src/editor/nbview.cpp src/editor/notebook.cpp src/editor/look.cpp src/editor/markdown.cpp src/editor/mathdraw.cpp src/editor/raster.cpp ${BLIT_DIAGRAM_LANGUAGES})
  target_link_libraries(blit_notebooknote_test PRIVATE blit_lexbor blit_core blit_microtex)
  add_test(NAME notebooknote COMMAND blit_notebooknote_test)
  # C, C++ and Lua cells: a cell's code taken apart, what each compiler and Lua there is here makes of cells one after another (tests/cellkernels_test.cpp).
  add_executable(blit_cellkernels_test tests/cellkernels_test.cpp src/editor/cellsplit.cpp src/editor/celltalk.cpp src/editor/nativekernel.cpp src/editor/luakernel.cpp)
  target_link_libraries(blit_cellkernels_test PRIVATE blit_core)
  add_dependencies(blit_cellkernels_test blit_embed_lists)
  add_test(NAME cellkernels COMMAND blit_cellkernels_test)
  # A number in a line of code as a slider: which lines are one, its value at a place, the number written back (tests/cellslider_test.cpp).
  add_executable(blit_cellslider_test tests/cellslider_test.cpp src/editor/cellslider.cpp)
  target_link_libraries(blit_cellslider_test PRIVATE blit_core)
  add_test(NAME cellslider COMMAND blit_cellslider_test)
  # What a cell gave, pinned: the file pins are kept in, which cell each is of after changes, the page that holds one against the cell now (tests/cellpins_test.cpp).
  add_executable(blit_cellpins_test tests/cellpins_test.cpp src/editor/cellpins.cpp src/editor/git.cpp src/editor/conflictread.cpp src/editor/jj.cpp src/editor/notesaid.cpp src/editor/notemd.cpp src/editor/htmldoc.cpp src/editor/nbview.cpp src/editor/notebook.cpp src/editor/look.cpp src/editor/markdown.cpp src/editor/mathdraw.cpp src/editor/raster.cpp ${BLIT_DIAGRAM_LANGUAGES})
  target_link_libraries(blit_cellpins_test PRIVATE blit_lexbor blit_core blit_microtex)
  add_test(NAME cellpins COMMAND blit_cellpins_test)
  # A kernel that ends by itself: said before it is seen to have ended (tests/kernelend_test.cpp).
  add_executable(blit_kernelend_test tests/kernelend_test.cpp src/editor/kernel.cpp src/editor/kerneldatapy.cpp src/editor/kerneldatar.cpp src/editor/kernelsql.cpp src/editor/sqltext.cpp src/editor/celltalk.cpp src/editor/childlink.cpp)
  target_link_libraries(blit_kernelend_test PRIVATE blit_core)
  add_test(NAME kernelend COMMAND blit_kernelend_test)
  # A shell that runs a note's cells: what is written to it and read back, with each shell there is here (tests/shellkernel_test.cpp).
  add_executable(blit_shellkernel_test tests/shellkernel_test.cpp src/editor/shellkernel.cpp src/editor/celltalk.cpp)
  target_link_libraries(blit_shellkernel_test PRIVATE blit_core)
  add_test(NAME shellkernel COMMAND blit_shellkernel_test)
  # What a cell took, said beside it and in a table (tests/cellcost_test.cpp).
  add_executable(blit_cellcost_test tests/cellcost_test.cpp src/editor/cellcost.cpp)
  target_link_libraries(blit_cellcost_test PRIVATE blit_core)
  add_test(NAME cellcost COMMAND blit_cellcost_test)
  # The Jupyter kernels there are, and which runs a note's language (tests/jupyterspecs_test.cpp).
  add_executable(blit_jupyterspecs_test tests/jupyterspecs_test.cpp src/editor/jupyterspecs.cpp src/editor/noteoutput.cpp src/editor/noteblocks.cpp src/editor/sqltext.cpp src/editor/notemd.cpp ${BLIT_DIAGRAM_LANGUAGES})
  target_link_libraries(blit_jupyterspecs_test PRIVATE blit_core)
  add_test(NAME jupyterspecs COMMAND blit_jupyterspecs_test)
  # A note's Markdown: links, tags, front matter, tasks, math, callouts, cells (tests/notemd_test.cpp).
  add_executable(blit_notemd_test tests/notemd_test.cpp src/editor/notemd.cpp)
  target_link_libraries(blit_notemd_test PRIVATE blit_core)
  add_test(NAME notemd COMMAND blit_notemd_test)
  # TeX's math drawn: laid out by MicroTeX, painted, its place in the preview's rows (tests/mathdraw_test.cpp).
  add_executable(blit_mathdraw_test tests/mathdraw_test.cpp src/editor/mathdraw.cpp src/editor/raster.cpp src/editor/markdown.cpp ${BLIT_DIAGRAM_LANGUAGES})
  target_link_libraries(blit_mathdraw_test PRIVATE blit_core blit_microtex)
  add_test(NAME mathdraw COMMAND blit_mathdraw_test)
  # BibTeX read, citations written in two styles with their references, pictures put into a document (tests/citations_test.cpp).
  add_executable(blit_citations_test tests/citations_test.cpp src/editor/bibtex.cpp src/editor/citations.cpp src/editor/picturelink.cpp src/editor/notemd.cpp src/editor/markdown.cpp src/editor/mathdraw.cpp src/editor/raster.cpp ${BLIT_DIAGRAM_LANGUAGES})
  target_link_libraries(blit_citations_test PRIVATE blit_core blit_microtex)
  add_test(NAME citations COMMAND blit_citations_test)
  # Markdown set on pages as a PDF: its text, links, outline, diagrams, formulas and pictures (tests/docpdf_test.cpp).
  add_executable(blit_docpdf_test tests/docpdf_test.cpp src/editor/docpdf.cpp src/editor/pdfwrite.cpp src/editor/pngwrite.cpp src/editor/bibtex.cpp src/editor/citations.cpp src/editor/notemd.cpp src/editor/markdown.cpp src/editor/mathdraw.cpp src/editor/raster.cpp src/editor/diagram.cpp src/editor/flowchart.cpp src/editor/classdiagram.cpp src/editor/sequence.cpp src/editor/pie.cpp src/editor/gantt.cpp src/editor/mindmap.cpp src/editor/wavedrom.cpp src/editor/timingcheck.cpp src/editor/look.cpp ${BLIT_DIAGRAM_LANGUAGES})
  target_link_libraries(blit_docpdf_test PRIVATE blit_view blit_microtex)
  add_test(NAME docpdf COMMAND blit_docpdf_test)
  # Markdown as one file of HTML: its elements closed, its text escaped, nothing in it that runs or is fetched (tests/dochtml_test.cpp).
  add_executable(blit_dochtml_test tests/dochtml_test.cpp src/editor/dochtml.cpp src/editor/diagramsave.cpp src/editor/exportprofile.cpp src/editor/mdcontents.cpp src/editor/frontput.cpp src/editor/noteoutput.cpp src/editor/noteblocks.cpp src/editor/docpdf.cpp src/editor/pdfwrite.cpp src/editor/pngwrite.cpp src/editor/bibtex.cpp src/editor/citations.cpp src/editor/notemd.cpp src/editor/markdown.cpp src/editor/mathdraw.cpp src/editor/raster.cpp src/editor/diagram.cpp src/editor/flowchart.cpp src/editor/classdiagram.cpp src/editor/sequence.cpp src/editor/pie.cpp src/editor/gantt.cpp src/editor/mindmap.cpp src/editor/wavedrom.cpp src/editor/timingcheck.cpp src/editor/look.cpp ${BLIT_DIAGRAM_LANGUAGES})
  target_link_libraries(blit_dochtml_test PRIVATE blit_view blit_microtex)
  add_test(NAME dochtml COMMAND blit_dochtml_test)
  # A whole notebook as one HTML page (tests/notebookhtml_test.cpp).
  add_executable(blit_notebookhtml_test tests/notebookhtml_test.cpp src/editor/notebookhtml.cpp src/editor/nbview.cpp src/editor/notebook.cpp src/editor/htmldoc.cpp src/editor/dochtml.cpp src/editor/diagramsave.cpp src/editor/exportprofile.cpp src/editor/frontput.cpp src/editor/noteoutput.cpp src/editor/noteblocks.cpp src/editor/docpdf.cpp src/editor/pdfwrite.cpp src/editor/pngwrite.cpp src/editor/bibtex.cpp src/editor/citations.cpp src/editor/notemd.cpp src/editor/markdown.cpp src/editor/mathdraw.cpp src/editor/raster.cpp src/editor/diagram.cpp src/editor/flowchart.cpp src/editor/classdiagram.cpp src/editor/sequence.cpp src/editor/pie.cpp src/editor/gantt.cpp src/editor/mindmap.cpp src/editor/wavedrom.cpp src/editor/timingcheck.cpp src/editor/look.cpp ${BLIT_DIAGRAM_LANGUAGES})
  target_link_libraries(blit_notebookhtml_test PRIVATE blit_lexbor blit_view blit_microtex)
  add_test(NAME notebookhtml COMMAND blit_notebookhtml_test)
  # A document's export profiles in its front matter, the parts they leave out, templates filled in (tests/exportprofile_test.cpp).
  add_executable(blit_exportprofile_test tests/exportprofile_test.cpp src/editor/exportprofile.cpp src/editor/mdcontents.cpp src/editor/frontput.cpp src/editor/noteoutput.cpp src/editor/noteblocks.cpp src/editor/notemd.cpp src/editor/markdown.cpp src/editor/mathdraw.cpp src/editor/raster.cpp ${BLIT_DIAGRAM_LANGUAGES})
  target_link_libraries(blit_exportprofile_test PRIVATE blit_core blit_microtex)
  add_test(NAME exportprofile COMMAND blit_exportprofile_test)
  # A runbook's steps and what became of each, a run of it begun and written (tests/runbook_test.cpp).
  add_executable(blit_runbook_test tests/runbook_test.cpp src/editor/runbook.cpp src/editor/frontput.cpp src/editor/noteoutput.cpp src/editor/noteblocks.cpp src/editor/notemd.cpp ${BLIT_DIAGRAM_LANGUAGES})
  target_link_libraries(blit_runbook_test PRIVATE blit_core)
  add_test(NAME runbook COMMAND blit_runbook_test)
  # "Search the documentation": names and passages scored, documents read into sections, the sources' answers made one list, quickly (tests/docsearch_test.cpp).
  add_executable(blit_docsearch_test tests/docsearch_test.cpp src/editor/docsearch.cpp)
  target_link_libraries(blit_docsearch_test PRIVATE blit_core)
  add_test(NAME docsearch COMMAND blit_docsearch_test)
  # The notes blit makes and writes in, and the rows its pickers show of them (tests/notefiles_test.cpp).
  add_executable(blit_notefiles_test tests/notefiles_test.cpp src/editor/notefiles.cpp src/editor/notefolders.cpp src/editor/notelinks.cpp src/editor/notemd.cpp)
  target_link_libraries(blit_notefiles_test PRIVATE blit_core)
  add_test(NAME notefiles COMMAND blit_notefiles_test)
  # A PDF's passage as a link names it: written, read back, found again, quoted in a note (tests/pdfpassage_test.cpp).
  add_executable(blit_pdfpassage_test tests/pdfpassage_test.cpp src/editor/pdfpassage.cpp src/editor/notefiles.cpp src/editor/notelinks.cpp src/editor/notefolders.cpp src/editor/notemd.cpp)
  target_link_libraries(blit_pdfpassage_test PRIVATE blit_core)
  add_test(NAME pdfpassage COMMAND blit_pdfpassage_test)
  # A comment in code put into a note, and found again from it (tests/codenotes_test.cpp).
  add_executable(blit_codenotes_test tests/codenotes_test.cpp src/editor/codenotes.cpp src/editor/notemd.cpp)
  target_link_libraries(blit_codenotes_test PRIVATE blit_core)
  add_test(NAME codenotes COMMAND blit_codenotes_test)
  # A note's properties read, their types, values typed and written back (tests/noteprops_test.cpp).
  add_executable(blit_noteprops_test tests/noteprops_test.cpp src/editor/noteprops.cpp src/editor/notetemplate.cpp src/editor/notemd.cpp)
  target_link_libraries(blit_noteprops_test PRIVATE blit_core)
  add_test(NAME noteprops COMMAND blit_noteprops_test)
  # Several folders of notes: a note's place, what a link names, which may see which, the list kept (tests/notefolders_test.cpp).
  add_executable(blit_notefolders_test tests/notefolders_test.cpp src/editor/notefolders.cpp src/editor/notefiles.cpp src/editor/notelinks.cpp src/editor/notemd.cpp)
  target_link_libraries(blit_notefolders_test PRIVATE blit_core)
  add_test(NAME notefolders COMMAND blit_notefolders_test)
  # New notes from templates, the daily notes' days, the Tasks tab's rows, a task ticked in its note, the days one repeats on, what waits for what (tests/notetasks_test.cpp).
  add_executable(blit_notetasks_test tests/notetasks_test.cpp src/editor/notetasks.cpp src/editor/notefolders.cpp src/editor/noterepeat.cpp src/editor/notetemplate.cpp src/editor/notemd.cpp)
  target_link_libraries(blit_notetasks_test PRIVATE blit_core)
  add_test(NAME notetasks COMMAND blit_notetasks_test)
  # The project board's cards, columns and moves, the TODO comments and the decision records they are made of (tests/kanban_test.cpp).
  add_executable(blit_kanban_test tests/kanban_test.cpp src/editor/kanban.cpp src/editor/todos.cpp src/editor/decisions.cpp src/editor/notetasks.cpp src/editor/noterepeat.cpp src/editor/notetemplate.cpp src/editor/notemd.cpp)
  target_link_libraries(blit_kanban_test PRIVATE blit_core)
  add_test(NAME kanbancards COMMAND blit_kanban_test)
  # When a card is asked again: the published scheduler's own examples (tests/cardschedule_test.cpp).
  add_executable(blit_cardschedule_test tests/cardschedule_test.cpp src/editor/cardschedule.cpp)
  target_link_libraries(blit_cardschedule_test PRIVATE blit_core)
  add_test(NAME cardschedule COMMAND blit_cardschedule_test)
  # Cards read from notes, their ids, their history and which comes next (tests/notecards_test.cpp).
  add_executable(blit_notecards_test tests/notecards_test.cpp src/editor/notecards.cpp src/editor/cardschedule.cpp src/editor/notetasks.cpp src/editor/notefolders.cpp src/editor/noterepeat.cpp src/editor/notetemplate.cpp src/editor/notemd.cpp)
  target_link_libraries(blit_notecards_test PRIVATE blit_core)
  add_test(NAME notecards COMMAND blit_notecards_test)
  # Requirements in notes, the code and tests that cite them, the report (tests/reqtrace_test.cpp).
  add_executable(blit_reqtrace_test tests/reqtrace_test.cpp src/editor/reqtrace.cpp src/editor/notemd.cpp src/editor/callorder.cpp)
  target_link_libraries(blit_reqtrace_test PRIVATE blit_core)
  add_test(NAME reqtrace COMMAND blit_reqtrace_test)
  # Tasks on a grid of days and hours, and one given another time or length where it is written (tests/noteplan_test.cpp).
  add_executable(blit_noteplan_test tests/noteplan_test.cpp src/editor/noteplan.cpp src/editor/notetasks.cpp src/editor/notefolders.cpp src/editor/noterepeat.cpp src/editor/notetemplate.cpp src/editor/notemd.cpp)
  target_link_libraries(blit_noteplan_test PRIVATE blit_core)
  add_test(NAME noteplan COMMAND blit_noteplan_test)
  # A task or a section moved to another note, with every link to it and in it (tests/noterefile_test.cpp).
  add_executable(blit_noterefile_test tests/noterefile_test.cpp src/editor/noterefile.cpp src/editor/notelinks.cpp src/editor/notefolders.cpp src/editor/notemd.cpp)
  target_link_libraries(blit_noterefile_test PRIVATE blit_core)
  add_test(NAME noterefile COMMAND blit_noterefile_test)
  # Links between notes: which one a link names, names completed, mentions, a move's edits, the tabs' rows (tests/notelinks_test.cpp).
  add_executable(blit_notelinks_test tests/notelinks_test.cpp src/editor/notelinks.cpp src/editor/notefolders.cpp src/editor/notemd.cpp)
  target_link_libraries(blit_notelinks_test PRIVATE blit_core)
  add_test(NAME notelinks COMMAND blit_notelinks_test)
  # A note as it is shown: notes and sections embedded in it, pictures on lines of their own, none that embeds itself without end (tests/noteembed_test.cpp).
  add_executable(blit_noteembed_test tests/noteembed_test.cpp src/editor/noteembed.cpp src/editor/noteresult.cpp src/editor/notelinks.cpp src/editor/notefolders.cpp src/editor/noteoutput.cpp src/editor/noteblocks.cpp src/editor/sqltext.cpp src/editor/notemd.cpp src/editor/markdown.cpp src/editor/mathdraw.cpp src/editor/raster.cpp ${BLIT_DIAGRAM_LANGUAGES})
  target_link_libraries(blit_noteembed_test PRIVATE blit_core blit_microtex)
  add_test(NAME noteembed COMMAND blit_noteembed_test)
  # A test run's numbers read from what CTest, pytest, cargo and other runners print (tests/testtally_test.cpp).
  add_executable(blit_testtally_test tests/testtally_test.cpp src/editor/testtally.cpp)
  target_link_libraries(blit_testtally_test PRIVATE blit_core)
  add_test(NAME testtally COMMAND blit_testtally_test)
  # A note's lines drawn as they mean, each character with its place (tests/notelive_test.cpp), and its lists by the keys (tests/notelists_test.cpp).
  add_executable(blit_notelive_test tests/notelive_test.cpp src/editor/notelive.cpp src/editor/noteoutput.cpp src/editor/noteblocks.cpp src/editor/sqltext.cpp src/editor/noteprops.cpp src/editor/notetemplate.cpp src/editor/notemd.cpp src/editor/markdown.cpp src/editor/mathdraw.cpp src/editor/raster.cpp ${BLIT_DIAGRAM_LANGUAGES})
  target_link_libraries(blit_notelive_test PRIVATE blit_core blit_microtex)
  add_test(NAME notelive COMMAND blit_notelive_test)
  add_executable(blit_notelists_test tests/notelists_test.cpp src/editor/notelists.cpp src/editor/notemd.cpp src/editor/mdtable.cpp src/editor/aligntext.cpp)
  target_link_libraries(blit_notelists_test PRIVATE blit_core)
  add_test(NAME notelists COMMAND blit_notelists_test)
  # A Vivado block design as a diagram tab's page: a Mermaid chart and its tables (tests/blockdesign_test.cpp).
  add_executable(blit_blockdesign_test tests/blockdesign_test.cpp src/editor/blockdesign.cpp)
  target_link_libraries(blit_blockdesign_test PRIVATE blit_core blit_lsp)
  add_test(NAME blockdesign COMMAND blit_blockdesign_test ${CMAKE_SOURCE_DIR}/tests/blockdesign)
  # blit_base alone: words for sh, trimming, splitting and paths, CSV
  # records, JSON strings (tests/base_test.cpp).
  add_executable(blit_base_test tests/base_test.cpp)
  target_link_libraries(blit_base_test PRIVATE blit_base)
  add_test(NAME base COMMAND blit_base_test)
  # The glyph atlas lets go of its least recently used rows when it fills
  # (tests/font_test.cpp).
  add_executable(blit_font_test tests/font_test.cpp)
  target_link_libraries(blit_font_test PRIVATE blit_view)
  add_test(NAME font COMMAND blit_font_test)
  # Masks and the marks for white space are on the cells the fill made (tests/grid_test.cpp).
  add_executable(blit_grid_test tests/grid_test.cpp)
  target_link_libraries(blit_grid_test PRIVATE blit_view)
  add_test(NAME grid COMMAND blit_grid_test)
  # The squarified treemap the size view and the disk use draw (tests/squarify_test.cpp).
  add_executable(blit_squarify_test tests/squarify_test.cpp)
  target_link_libraries(blit_squarify_test PRIVATE blit_base)
  add_test(NAME squarify COMMAND blit_squarify_test)
  # A folder as text: what its edits ask of the folder (tests/dired_test.cpp).
  add_executable(blit_dired_test tests/dired_test.cpp src/editor/dired.cpp)
  target_link_libraries(blit_dired_test PRIVATE blit_core SDL3::SDL3)
  add_test(NAME diredplan COMMAND blit_dired_test)
  # A branch's working set as two blits on one repository write it (tests/workset_test.cpp).
  add_executable(blit_workset_test tests/workset_test.cpp src/editor/workset.cpp)
  target_link_libraries(blit_workset_test PRIVATE blit_core)
  add_test(NAME workset COMMAND blit_workset_test)
  # The disk use: a tree of paths summed, its treemap, a folder walked (tests/diskuse_test.cpp).
  add_executable(blit_diskuse_test tests/diskuse_test.cpp src/editor/diskuse.cpp)
  target_link_libraries(blit_diskuse_test PRIVATE blit_core)
  add_test(NAME diskuse COMMAND blit_diskuse_test)
  # Which GPU draws on a machine with two: BLIT_GPU_PREFER over window.gpu
  # over the automatic choice (tests/gpu_pick_test.cpp).
  add_executable(blit_gpu_pick_test tests/gpu_pick_test.cpp)
  target_include_directories(blit_gpu_pick_test PRIVATE src/gpu)
  add_test(NAME gpu_pick COMMAND blit_gpu_pick_test)

  # The shell integration's files, built in as src/editor/shell/ has them and
  # written so by a terminal's command (tests/shellint_test.cpp).
  add_executable(blit_shellint_test tests/shellint_test.cpp src/editor/shellint.cpp)
  add_dependencies(blit_shellint_test blit_embed_lists)
  target_include_directories(blit_shellint_test PRIVATE ${CMAKE_BINARY_DIR})
  target_compile_definitions(blit_shellint_test PRIVATE BLIT_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  target_link_libraries(blit_shellint_test PRIVATE blit_base)
  add_test(NAME shellint COMMAND blit_shellint_test)

  # A terminal's commands as blocks: outputs folded and filtered, their text, how long each took (tests/termblocks_test.cpp).
  add_executable(blit_termblocks_test tests/termblocks_test.cpp src/editor/termblocks.cpp)
  target_link_libraries(blit_termblocks_test PRIVATE blit_core)
  add_test(NAME termblocks COMMAND blit_termblocks_test)

  # A terminal's screen, fed what programs write (tests/term_test.cpp).
  add_executable(blit_term_test tests/term_test.cpp)
  target_link_libraries(blit_term_test PRIVATE blit_core)
  add_test(NAME termscreen COMMAND blit_term_test)

  # Bytes passed between two ends, and what wakes a thread that waits (tests/pump_test.cpp).
  add_executable(blit_pump_test tests/pump_test.cpp)
  target_link_libraries(blit_pump_test PRIVATE blit_agentcore)
  add_test(NAME pump COMMAND blit_pump_test)
  # Files mapped by several threads at once, past their ends (tests/mapguard_test.cpp).
  if(NOT WIN32)
    add_executable(blit_mapguard_test tests/mapguard_test.cpp)
    target_link_libraries(blit_mapguard_test PRIVATE blit_agentcore)
    add_test(NAME mapguard COMMAND blit_mapguard_test)
  endif()
  # A serial port whose new speed is refused keeps the one it had (tests/serialspeed_test.cpp).
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(blit_serialspeed_test tests/serialspeed_test.cpp)
    target_link_libraries(blit_serialspeed_test PRIVATE blit_agentcore)
    add_test(NAME serialspeed COMMAND blit_serialspeed_test)
  endif()

  # Where a repository is cloned from and to, from what was typed (tests/gitclone_test.cpp).
  add_executable(blit_gitclone_test tests/gitclone_test.cpp src/editor/gitclone.cpp)
  target_link_libraries(blit_gitclone_test PRIVATE blit_core)
  add_test(NAME gitclone COMMAND blit_gitclone_test)

  # A repository's remotes as git and jj list them, and what git send-email
  # says of the mails it sends (tests/gitremotes_test.cpp, tests/gitmail_test.cpp).
  add_executable(blit_gitremotes_test tests/gitremotes_test.cpp src/editor/gitremotes.cpp)
  target_link_libraries(blit_gitremotes_test PRIVATE blit_core)
  add_test(NAME gitremotes COMMAND blit_gitremotes_test)
  add_executable(blit_gitmail_test tests/gitmail_test.cpp src/editor/gitmail.cpp)
  target_link_libraries(blit_gitmail_test PRIVATE blit_core)
  add_test(NAME gitmail COMMAND blit_gitmail_test)

  # Staged changes put into the commits they belong to, and two versions of a
  # branch compared (tests/gitabsorb_test.cpp, tests/rangediff_test.cpp).
  add_executable(blit_gitabsorb_test tests/gitabsorb_test.cpp src/editor/gitabsorb.cpp src/editor/git.cpp src/editor/conflictread.cpp src/editor/jj.cpp)
  target_link_libraries(blit_gitabsorb_test PRIVATE blit_core)
  add_test(NAME gitabsorb COMMAND blit_gitabsorb_test)
  add_executable(blit_rangediff_test tests/rangediff_test.cpp src/editor/rangediff.cpp src/editor/gitabsorb.cpp src/editor/git.cpp src/editor/conflictread.cpp src/editor/jj.cpp)
  target_link_libraries(blit_rangediff_test PRIVATE blit_core)
  add_test(NAME rangediff COMMAND blit_rangediff_test)

  # Trees to throw away, and two versions built and tested in them (tests/disposable_test.cpp, tests/comparerun_test.cpp).
  add_executable(blit_disposable_test tests/disposable_test.cpp src/editor/disposable.cpp src/editor/sourcestate.cpp src/editor/git.cpp src/editor/conflictread.cpp src/editor/jj.cpp src/editor/trust.cpp src/editor/engine.cpp)
  target_link_libraries(blit_disposable_test PRIVATE blit_core)
  add_test(NAME disposable COMMAND blit_disposable_test)
  # The builds kept of a program by commit, and the maps kept before them (tests/keptbuilds_test.cpp).
  add_executable(blit_keptbuilds_test tests/keptbuilds_test.cpp src/editor/keptbuilds.cpp src/editor/sourcegit.cpp src/editor/sourcestate.cpp src/editor/git.cpp src/editor/conflictread.cpp src/editor/jj.cpp src/editor/trust.cpp)
  target_link_libraries(blit_keptbuilds_test PRIVATE blit_core)
  add_test(NAME keptbuilds COMMAND blit_keptbuilds_test)
  add_executable(blit_comparerun_test tests/comparerun_test.cpp src/editor/comparerun.cpp src/editor/disposable.cpp src/editor/sourcestate.cpp src/editor/git.cpp src/editor/conflictread.cpp src/editor/jj.cpp src/editor/engine.cpp
    src/editor/tests.cpp src/editor/cargotests.cpp src/editor/gotests.cpp src/editor/bazeltests.cpp src/editor/bazel.cpp src/editor/checkfail.cpp src/editor/dejagnutests.cpp src/editor/littests.cpp src/editor/trust.cpp)
  target_link_libraries(blit_comparerun_test PRIVATE blit_core)
  add_test(NAME comparesides COMMAND blit_comparerun_test)

  # Terminals that outlive blit: what one wrote, kept, and its keeper (tests/termkeep_test.cpp).
  add_executable(blit_termkeep_test tests/termkeep_test.cpp)
  target_link_libraries(blit_termkeep_test PRIVATE blit_core)
  add_test(NAME termkeep COMMAND blit_termkeep_test)
  # Kernels that outlive blit: the keeper, its memory measured, the agent's pump (tests/kernelkeep_test.cpp).
  add_executable(blit_kernelkeep_test tests/kernelkeep_test.cpp)
  target_link_libraries(blit_kernelkeep_test PRIVATE blit_agentcore Threads::Threads)
  add_test(NAME kernelkeep COMMAND blit_kernelkeep_test)

  # The rule for a number that changed, and what every comparison by commit says (tests/numberchange_test.cpp).
  add_executable(blit_numberchange_test tests/numberchange_test.cpp src/editor/benchres.cpp src/editor/cmdbench.cpp src/editor/fpgahistory.cpp
                 src/editor/sourcestate.cpp src/editor/moduleuse.cpp src/editor/moduleuseyosys.cpp src/editor/fpgaresults.cpp)
  target_link_libraries(blit_numberchange_test PRIVATE blit_core)
  add_test(NAME numberchange COMMAND blit_numberchange_test)

  # The files a patch changes (tests/patchfiles_test.cpp).
  add_executable(blit_patchfiles_test tests/patchfiles_test.cpp src/editor/patchfiles.cpp)
  add_test(NAME patchfiles COMMAND blit_patchfiles_test)
  # A patch's headings counted again, a hunk edited that still applies (tests/patchedit_test.cpp).
  add_executable(blit_patchedit_test tests/patchedit_test.cpp src/editor/patchedit.cpp src/editor/git.cpp src/editor/jj.cpp src/editor/conflictread.cpp)
  target_link_libraries(blit_patchedit_test PRIVATE blit_core)
  add_test(NAME patchedit COMMAND blit_patchedit_test)
  # A diff's colours, and a stat line's file (tests/gitdiff_test.cpp).
  add_executable(blit_gitdiff_test tests/gitdiff_test.cpp src/editor/git.cpp src/editor/jj.cpp src/editor/conflictread.cpp)
  target_link_libraries(blit_gitdiff_test PRIVATE blit_core)
  add_test(NAME gitdiff COMMAND blit_gitdiff_test)
  # What git lfs is asked and answers (tests/lfs_test.cpp).
  add_executable(blit_lfs_test tests/lfs_test.cpp src/editor/lfs.cpp)
  target_link_libraries(blit_lfs_test PRIVATE blit_core)
  add_test(NAME lfs COMMAND blit_lfs_test)
  # Conflicts read from a file's markers, with the common ancestor's or without (tests/conflictread_test.cpp).
  add_executable(blit_conflictread_test tests/conflictread_test.cpp src/editor/conflictread.cpp src/editor/git.cpp src/editor/jj.cpp)
  target_link_libraries(blit_conflictread_test PRIVATE blit_core)
  add_test(NAME conflictread COMMAND blit_conflictread_test)
  # Compiler definition files: TableGen's and GCC's, the code generated from them (tests/compdefs_test.cpp).
  add_executable(blit_compdefs_test tests/compdefs_test.cpp src/editor/compdefs.cpp src/editor/compdefs_gccmd.cpp src/editor/compdefs_tablegen.cpp src/editor/compdefsask.cpp)
  target_link_libraries(blit_compdefs_test PRIVATE blit_core)
  add_test(NAME compdefs_read COMMAND blit_compdefs_test ${CMAKE_SOURCE_DIR}/tests/compdefs)
  # The syntax-aware diff's tokens (tests/syntaxdiff_test.cpp).
  add_executable(blit_syntaxdiff_test tests/syntaxdiff_test.cpp src/editor/syntaxdiff.cpp)
  target_link_libraries(blit_syntaxdiff_test PRIVATE blit_core)
  add_test(NAME syntaxdiff COMMAND blit_syntaxdiff_test)
  # Edits by structure (swap, split or join, blocks, f-strings) and the folds
  # by kind, over text (tests/structedit_test.cpp).
  add_executable(blit_structedit_test tests/structedit_test.cpp)
  target_link_libraries(blit_structedit_test PRIVATE blit_core)
  add_test(NAME structedit COMMAND blit_structedit_test)
  # Names that are no command, chords that never come, one given twice, and
  # a command list's own faults (tests/commandcheck_test.cpp); what opened a
  # panel or a tab, in words (tests/openwhy_test.cpp).
  add_executable(blit_commandcheck_test tests/commandcheck_test.cpp)
  target_link_libraries(blit_commandcheck_test PRIVATE blit_core)
  add_test(NAME commandcheck COMMAND blit_commandcheck_test)
  add_executable(blit_openwhy_test tests/openwhy_test.cpp)
  target_link_libraries(blit_openwhy_test PRIVATE blit_core)
  add_test(NAME openwhy COMMAND blit_openwhy_test)
  # A file written safely: beside itself then in its place, links, read-only
  # files, hard links, a FIFO (tests/safewrite_test.cpp).
  if(NOT WIN32)
    add_executable(blit_safewrite_test tests/safewrite_test.cpp)
    target_link_libraries(blit_safewrite_test PRIVATE blit_core)
    add_test(NAME safewrite COMMAND blit_safewrite_test)
    # Files carried between machines, reads that fail partway, one name for a
    # file, and what is not taken for gone (tests/carry_test.cpp); what must
    # not wait for ever (tests/stall_test.cpp).
    add_executable(blit_carry_test tests/carry_test.cpp)
    target_link_libraries(blit_carry_test PRIVATE blit_core ${CMAKE_DL_LIBS})
    add_test(NAME carry COMMAND blit_carry_test)
    add_executable(blit_stall_test tests/stall_test.cpp)
    target_link_libraries(blit_stall_test PRIVATE blit_core)
    add_test(NAME stall COMMAND blit_stall_test)
    # Unsaved text kept for a crash: two runs in one folder, one that ended
    # (tests/unsaved_test.cpp); which folders and scripts are trusted
    # (tests/trust_test.cpp).
    add_executable(blit_unsaved_test tests/unsaved_test.cpp)
    target_link_libraries(blit_unsaved_test PRIVATE blit_core)
    add_test(NAME unsaved COMMAND blit_unsaved_test)
    # Changes looked over one by one (changepick.hpp), and the recovered text
    # that was discarded, kept for a while (discarded.hpp).
    add_executable(blit_recovered_test tests/recovered_test.cpp src/editor/changepick.cpp src/editor/git.cpp src/editor/conflictread.cpp src/editor/jj.cpp src/editor/trust.cpp)
    target_link_libraries(blit_recovered_test PRIVATE blit_core)
    add_test(NAME recovered COMMAND blit_recovered_test)
    # A file's undo states, saved versions and discarded text as one list by
    # time, and every undo state's text read without going to it.
    add_executable(blit_filepast_test tests/filepast_test.cpp)
    target_link_libraries(blit_filepast_test PRIVATE blit_core)
    add_test(NAME filepast COMMAND blit_filepast_test)
    add_executable(blit_trust_test tests/trust_test.cpp src/editor/trust.cpp)
    target_include_directories(blit_trust_test PRIVATE src/editor)
    target_link_libraries(blit_trust_test PRIVATE blit_core blit_monocypher)
    add_test(NAME trust COMMAND blit_trust_test)
    # What threads nobody waits for use, once the globals are destroyed as the
    # program ends (tests/exitglobals_test.cpp).
    add_executable(blit_exitglobals_test tests/exitglobals_test.cpp src/editor/projenv.cpp src/editor/trust.cpp src/editor/notify.cpp src/editor/git.cpp src/editor/conflictread.cpp src/editor/jj.cpp)
    target_link_libraries(blit_exitglobals_test PRIVATE blit_core)
    add_test(NAME exitglobals COMMAND blit_exitglobals_test)
    # blit's state in SQLite: WAL, migrations, caps, a damaged file moved
    # aside (tests/statedb_test.cpp); changes to many files as one
    # transaction, undone and redone (tests/filetx_test.cpp).
    add_executable(blit_statedb_test tests/statedb_test.cpp)
    target_link_libraries(blit_statedb_test PRIVATE blit_core)
    add_test(NAME statedb COMMAND blit_statedb_test)
    # Tabs as they were left: the store of their views, a table's and a
    # trace's view written and read again for a changed file (tests/keptviews_test.cpp).
    add_executable(blit_keptviews_test tests/keptviews_test.cpp src/editor/tablekept.cpp src/editor/tracekept.cpp src/editor/traceview.cpp src/editor/traceindex.cpp)
    target_link_libraries(blit_keptviews_test PRIVATE blit_core)
    add_test(NAME keptviews COMMAND blit_keptviews_test)
    # The notes' index: read, kept as the files change, searched by words,
    # tag: and path:, made again when lost (tests/notesdb_test.cpp).
    add_executable(blit_notesdb_test tests/notesdb_test.cpp src/editor/notesindex.cpp src/editor/notesall.cpp src/editor/notesdb.cpp src/editor/noteshere.cpp src/editor/codenotes.cpp src/editor/notecards.cpp src/editor/cardschedule.cpp src/editor/notetasks.cpp src/editor/noterepeat.cpp src/editor/notetemplate.cpp src/editor/notelinks.cpp src/editor/notefolders.cpp src/editor/notemd.cpp src/editor/watch.cpp)
    target_link_libraries(blit_notesdb_test PRIVATE blit_core)
    add_test(NAME notesdb COMMAND blit_notesdb_test)
    # The queries in notes: read, their mistakes said, answered from an index, shown (tests/notequery_test.cpp).
    add_executable(blit_notequery_test tests/notequery_test.cpp src/editor/notequery.cpp src/editor/noteoutline.cpp src/editor/notequeryrun.cpp src/editor/noteprops.cpp src/editor/noteembed.cpp src/editor/noteoutput.cpp src/editor/noteblocks.cpp src/editor/notefiles.cpp src/editor/notesall.cpp src/editor/notesdb.cpp src/editor/noteshere.cpp src/editor/codenotes.cpp src/editor/notecards.cpp src/editor/cardschedule.cpp src/editor/notetasks.cpp src/editor/noterepeat.cpp src/editor/notetemplate.cpp src/editor/notelinks.cpp src/editor/notefolders.cpp src/editor/notemd.cpp src/editor/markdown.cpp src/editor/mathdraw.cpp src/editor/raster.cpp ${BLIT_DIAGRAM_LANGUAGES})
    target_link_libraries(blit_notequery_test PRIVATE blit_core blit_microtex)
    add_test(NAME notequery COMMAND blit_notequery_test)
    # A query as a table: its lines changed, the views kept, headings with properties, a cell changed in its note's text (tests/noteview_test.cpp).
    add_executable(blit_noteview_test tests/noteview_test.cpp src/editor/notequery.cpp src/editor/noteoutline.cpp src/editor/notequeryrun.cpp src/editor/noteview.cpp src/editor/noteplan.cpp src/editor/noteprops.cpp src/editor/noteembed.cpp src/editor/noteoutput.cpp src/editor/noteblocks.cpp src/editor/notefiles.cpp src/editor/notesall.cpp src/editor/notesdb.cpp src/editor/noteshere.cpp src/editor/codenotes.cpp src/editor/notecards.cpp src/editor/cardschedule.cpp src/editor/notetasks.cpp src/editor/noterepeat.cpp src/editor/notetemplate.cpp src/editor/notelinks.cpp src/editor/notefolders.cpp src/editor/notemd.cpp src/editor/markdown.cpp src/editor/mathdraw.cpp src/editor/raster.cpp ${BLIT_DIAGRAM_LANGUAGES})
    target_link_libraries(blit_noteview_test PRIVATE blit_core blit_microtex)
    add_test(NAME noteview COMMAND blit_noteview_test)
    # The notes about a place: the names at a cursor, which links go there, what names it, the list's rows, the notes hidden (tests/noteshere_test.cpp).
    add_executable(blit_noteshere_test tests/noteshere_test.cpp src/editor/notesdb.cpp src/editor/noteshere.cpp src/editor/notelinks.cpp src/editor/notefolders.cpp src/editor/notemd.cpp)
    target_link_libraries(blit_noteshere_test PRIVATE blit_core)
    add_test(NAME noteshere COMMAND blit_noteshere_test)
    # What is wrong in a folder of notes and how it is put right: links, orphans, pictures, tags, empty notes; 10,000 notes in time (tests/notehealth_test.cpp).
    add_executable(blit_notehealth_test tests/notehealth_test.cpp src/editor/notehealth.cpp src/editor/notefiles.cpp src/editor/notetasks.cpp src/editor/noterepeat.cpp src/editor/notetemplate.cpp src/editor/notesall.cpp src/editor/noteshere.cpp src/editor/notesdb.cpp src/editor/notelinks.cpp src/editor/notefolders.cpp src/editor/notemd.cpp)
    target_link_libraries(blit_notehealth_test PRIVATE blit_core)
    add_test(NAME notehealth COMMAND blit_notehealth_test)
    add_executable(blit_filetx_test tests/filetx_test.cpp)
    target_link_libraries(blit_filetx_test PRIVATE blit_core)
    add_test(NAME filetx COMMAND blit_filetx_test)
    # One file written for the user: looked at, written over as it was found,
    # kept to be undone, and blit's sum in its own (tests/filewrite_test.cpp).
    add_executable(blit_filewrite_test tests/filewrite_test.cpp)
    target_link_libraries(blit_filewrite_test PRIVATE blit_core)
    add_test(NAME filewrite COMMAND blit_filewrite_test)
    # A change to many files looked over before it is made: its edits by
    # line, what is ticked as an edit, and the diff with its checkboxes.
    add_executable(blit_refactorplan_test tests/refactorplan_test.cpp src/editor/refactorplan.cpp)
    target_link_libraries(blit_refactorplan_test PRIVATE blit_lsp)
    add_test(NAME refactorplan COMMAND blit_refactorplan_test)
    # The #includes (C and C++, Verilog, assembly) that name a file moved.
    add_executable(blit_headermove_test tests/headermove_test.cpp src/editor/headermove.cpp)
    target_link_libraries(blit_headermove_test PRIVATE blit_agentcore blit_core)
    add_test(NAME headermove COMMAND blit_headermove_test)
    # And the links in Markdown and HTML that do.
    add_executable(blit_doclinks_test tests/doclinks_test.cpp src/editor/doclinks.cpp src/editor/headermove.cpp src/editor/notelinks.cpp src/editor/notefolders.cpp src/editor/notemd.cpp)
    target_link_libraries(blit_doclinks_test PRIVATE blit_agentcore blit_core)
    add_test(NAME doclinks COMMAND blit_doclinks_test)
    # C and C++ signatures: read, a declaration paired with its definition,
    # what differs carried from one to the other, the missing one written.
    add_executable(blit_signatures_test tests/signatures_test.cpp src/editor/signatures.cpp src/editor/signatureedit.cpp src/editor/refactorplan.cpp)
    target_link_libraries(blit_signatures_test PRIVATE blit_lsp)
    add_test(NAME signatures COMMAND blit_signatures_test)
    # Getters and setters for a class's fields: what each is called and takes, where they go.
    add_executable(blit_accessors_test tests/accessors_test.cpp src/editor/accessors.cpp src/editor/signatures.cpp)
    target_link_libraries(blit_accessors_test PRIVATE blit_lsp)
    add_test(NAME accessors COMMAND blit_accessors_test)
    # The Recent Runs feed: its tables in a project's state.db, the commit
    # read from git's files, the "what changed" digest, an FPGA build's
    # numbers (tests/runfeed_test.cpp).
    add_executable(blit_runfeed_test tests/runfeed_test.cpp src/editor/fpgaresults.cpp)
    target_link_libraries(blit_runfeed_test PRIVATE blit_core)
    add_test(NAME runfeed COMMAND blit_runfeed_test)
    # The files finished runs made, under a limit, and the filter of the runs (tests/runresults_test.cpp).
    add_executable(blit_runresults_test tests/runresults_test.cpp)
    target_link_libraries(blit_runresults_test PRIVATE blit_core)
    add_test(NAME runresults COMMAND blit_runresults_test)
    # What each module of an FPGA design uses, read from yosys and Vivado
    # (tests/moduleuse_test.cpp); its builds by commit, a planted regression
    # found in a git repository made there (tests/fpgahistory_test.cpp).
    add_executable(blit_moduleuse_test tests/moduleuse_test.cpp src/editor/moduleuse.cpp src/editor/moduleusetext.cpp src/editor/moduleuseyosys.cpp src/editor/fpgaresults.cpp)
    target_link_libraries(blit_moduleuse_test PRIVATE blit_core)
    add_test(NAME moduleuse COMMAND blit_moduleuse_test ${CMAKE_SOURCE_DIR}/tests/moduleuse)
    add_executable(blit_fpgahistory_test tests/fpgahistory_test.cpp src/editor/fpgahistory.cpp src/editor/sourcestate.cpp src/editor/moduleuse.cpp src/editor/moduleuseyosys.cpp src/editor/fpgaresults.cpp)
    target_link_libraries(blit_fpgahistory_test PRIVATE blit_core)
    add_test(NAME fpgahistory COMMAND blit_fpgahistory_test)
    # A note's live results: builds, tests, FPGA timing, plots and waveforms read, kept beside the notes and shown from there where the project is not (tests/noteresult_test.cpp).
    add_executable(blit_noteresult_test tests/noteresult_test.cpp src/editor/noteresult.cpp src/editor/noteresultread.cpp src/editor/noteembed.cpp src/editor/notelinks.cpp src/editor/notefolders.cpp src/editor/noteoutput.cpp src/editor/noteblocks.cpp src/editor/sqltext.cpp src/editor/notemd.cpp src/editor/testtally.cpp src/editor/provlog.cpp src/editor/markdown.cpp src/editor/mathdraw.cpp src/editor/raster.cpp
      src/editor/fpgahistory.cpp src/editor/sourcestate.cpp src/editor/moduleuse.cpp src/editor/moduleuseyosys.cpp src/editor/fpgaresults.cpp src/editor/waveview.cpp src/editor/wavemodel.cpp src/editor/wavescript.cpp src/editor/wavedump.cpp ${BLIT_DIAGRAM_LANGUAGES})
    target_link_libraries(blit_noteresult_test PRIVATE blit_core blit_microtex)
    add_test(NAME noteresult COMMAND blit_noteresult_test ${CMAKE_SOURCE_DIR}/tests/wave)
    # Each file's compile time at each commit, and what has grown (tests/compiletimes_test.cpp).
    add_executable(blit_compiletimes_test tests/compiletimes_test.cpp)
    target_link_libraries(blit_compiletimes_test PRIVATE blit_core)
    add_test(NAME compiletimes COMMAND blit_compiletimes_test)
    # Why a build is slow: Ninja's log and graph, Clang's traces, headers
    # timed, precompiled headers and unity builds weighed (tests/slowbuild_test.cpp).
    add_executable(blit_slowbuild_test tests/slowbuild_test.cpp src/editor/slowbuild.cpp src/editor/ninjalog.cpp src/editor/asm.cpp)
    target_link_libraries(blit_slowbuild_test PRIVATE blit_core)
    add_test(NAME slowbuild_parse COMMAND blit_slowbuild_test)
    # What added #include lines cost before they are saved: who reads more for them, and how long that took (tests/includecost_test.cpp).
    add_executable(blit_includecost_test tests/includecost_test.cpp src/editor/includecost.cpp src/editor/slowbuild.cpp src/editor/ninjalog.cpp src/editor/asm.cpp)
    target_link_libraries(blit_includecost_test PRIVATE blit_core)
    add_test(NAME includecost_parse COMMAND blit_includecost_test)
    # A source file of no project built and run alone (tests/loosefile_test.cpp);
    # how tests went, kept between runs (tests/testresults_test.cpp);
    # just's recipes and pixi's tasks, and TOML (tests/taskfiles_test.cpp); what
    # a task needs in order, watched files, clean runs (tests/projecttasks_test.cpp).
    add_executable(blit_loosefile_test tests/loosefile_test.cpp src/editor/loosefile.cpp)
    target_link_libraries(blit_loosefile_test PRIVATE blit_core)
    add_test(NAME loosefile COMMAND blit_loosefile_test)
    add_executable(blit_testresults_test tests/testresults_test.cpp src/editor/testresults.cpp)
    target_link_libraries(blit_testresults_test PRIVATE blit_core)
    add_test(NAME testresults COMMAND blit_testresults_test)
    add_executable(blit_taskfiles_test tests/taskfiles_test.cpp src/editor/taskfiles.cpp)
    target_link_libraries(blit_taskfiles_test PRIVATE blit_core)
    add_test(NAME taskfiles COMMAND blit_taskfiles_test)
    add_executable(blit_projecttasks_test tests/projecttasks_test.cpp src/editor/taskplan.cpp src/editor/taskwatch.cpp src/editor/pathwatch.cpp src/editor/watch.cpp src/editor/cleanenv.cpp src/editor/servicewait.cpp src/editor/engine.cpp)
    target_link_libraries(blit_projecttasks_test PRIVATE blit_core blit_lsp)
    add_test(NAME projecttasks_parse COMMAND blit_projecttasks_test)
    # The likeliest action first: what is open and what was picked, summed, and
    # a fix's title without its names (tests/actionrank_test.cpp).
    add_executable(blit_actionrank_test tests/actionrank_test.cpp)
    target_link_libraries(blit_actionrank_test PRIVATE blit_core)
    add_test(NAME actionrank COMMAND blit_actionrank_test)
    # Commands: how often each is run, the old
    # recent-commands file moved in (tests/commandcounts_test.cpp); the answers
    # kept for questions, and those that never are (tests/askhistory_test.cpp).
    add_executable(blit_commandcounts_test tests/commandcounts_test.cpp)
    target_link_libraries(blit_commandcounts_test PRIVATE blit_core)
    add_test(NAME commandcounts COMMAND blit_commandcounts_test)
    add_executable(blit_askhistory_test tests/askhistory_test.cpp)
    target_link_libraries(blit_askhistory_test PRIVATE blit_core)
    add_test(NAME askhistory COMMAND blit_askhistory_test)
    # A prose file's words, and Vim's digraphs (tests/wordcount_test.cpp).
    add_executable(blit_wordcount_test tests/wordcount_test.cpp)
    target_link_libraries(blit_wordcount_test PRIVATE blit_core)
    add_test(NAME wordcount COMMAND blit_wordcount_test)
  endif()
  # The performance HUD's figures and the ring of the last commands, and a
  # crash report carrying them (tests/perfhud_test.cpp).
  if(NOT WIN32)
    add_executable(blit_perfhud_test tests/perfhud_test.cpp src/editor/perfhud.cpp src/editor/crash.cpp)
    target_link_libraries(blit_perfhud_test PRIVATE blit_core)
    add_test(NAME perfstats COMMAND blit_perfhud_test)
  endif()
  # When frames begin, and how far what moves goes in each, on displays played
  # at 60, 120 and a varying rate (tests/framepace_test.cpp).
  add_executable(blit_framepace_test tests/framepace_test.cpp src/editor/framepace.cpp)
  target_link_libraries(blit_framepace_test PRIVATE blit_core)
  add_test(NAME framepace COMMAND blit_framepace_test)
  # What a frame drew and where its clicks go, asked by pixel (tests/paintindex_test.cpp).
  add_executable(blit_paintindex_test tests/paintindex_test.cpp)
  target_link_libraries(blit_paintindex_test PRIVATE blit_core blit_view)
  add_test(NAME paintindex COMMAND blit_paintindex_test)
  # And none of it in a Release build: what the painters tell it is nothing there (tests/paintrelease_test.cpp, built as one).
  add_executable(blit_paintrelease_test tests/paintrelease_test.cpp)
  target_include_directories(blit_paintrelease_test PRIVATE ${CMAKE_SOURCE_DIR}/src/editor)
  target_link_libraries(blit_paintrelease_test PRIVATE blit_core blit_view blit_gpu SDL3::SDL3)
  add_test(NAME paintrelease COMMAND blit_paintrelease_test)
  # Libraries added to a project: the registries' searches read, the commands that add one, vcpkg.json changed (tests/fwlibs_test.cpp).
  add_executable(blit_fwlibs_test tests/fwlibs_test.cpp src/editor/fwlibs.cpp)
  target_link_libraries(blit_fwlibs_test PRIVATE blit_core blit_lsp)
  add_test(NAME fwlibs COMMAND blit_fwlibs_test)
  # Installing ESP-IDF (tests/espidf_test.cpp).
  add_executable(blit_espidf_test tests/espidf_test.cpp src/editor/espidf.cpp)
  target_link_libraries(blit_espidf_test PRIVATE blit_core)
  add_test(NAME espidf COMMAND blit_espidf_test)
  # An ESP32's partition table and NVS (tests/espparts_test.cpp).
  add_executable(blit_espparts_test tests/espparts_test.cpp src/editor/espparts.cpp)
  target_link_libraries(blit_espparts_test PRIVATE blit_core)
  add_test(NAME espparts COMMAND blit_espparts_test)
  # CAN frames, DBC and KCD files, J1939, the bits that change (tests/can_test.cpp).
  add_executable(blit_can_test tests/can_test.cpp src/editor/can.cpp src/editor/cankcd.cpp src/editor/j1939.cpp src/editor/xmltree.cpp src/editor/canbits.cpp)
  target_link_libraries(blit_can_test PRIVATE blit_core)
  add_test(NAME can COMMAND blit_can_test)
  # A CAN log sent again, each frame at its time (tests/canreplay_test.cpp).
  add_executable(blit_canreplay_test tests/canreplay_test.cpp src/editor/canreplay.cpp src/editor/can.cpp src/editor/cankcd.cpp src/editor/j1939.cpp src/editor/xmltree.cpp)
  target_link_libraries(blit_canreplay_test PRIVATE blit_core)
  add_test(NAME canreplay COMMAND blit_canreplay_test ${CMAKE_SOURCE_DIR}/tests)
  # A state diagram run and checked: steps, regions, unreachable states, missing transitions (tests/statemachine_test.cpp).
  add_executable(blit_statemachine_test tests/statemachine_test.cpp src/editor/statemachine.cpp src/editor/diagramtab.cpp src/editor/chart.cpp src/editor/numbuf.cpp src/editor/raster.cpp src/editor/diagram.cpp src/editor/flowchart.cpp src/editor/classdiagram.cpp src/editor/sequence.cpp src/editor/pie.cpp src/editor/gantt.cpp src/editor/mindmap.cpp src/editor/wavedrom.cpp src/editor/timingcheck.cpp ${BLIT_DIAGRAM_LANGUAGES} src/editor/markdown.cpp src/editor/look.cpp)
  target_link_libraries(blit_statemachine_test PRIVATE blit_core blit_view blit_syntax)
  add_test(NAME statemachine COMMAND blit_statemachine_test)

  # MATLAB's functions read by their arguments blocks, a call's names and values (tests/mlargs_test.cpp);
  # what its checker prints, and its fixes (tests/mlcheck_test.cpp).
  add_executable(blit_mlargs_test tests/mlargs_test.cpp src/editor/mlargs.cpp)
  target_link_libraries(blit_mlargs_test PRIVATE blit_base)
  add_test(NAME mlargs COMMAND blit_mlargs_test)
  add_executable(blit_mlcheck_test tests/mlcheck_test.cpp src/editor/mlcheck.cpp src/editor/mlargs.cpp)
  target_link_libraries(blit_mlcheck_test PRIVATE blit_core)
  add_test(NAME mlcheck COMMAND blit_mlcheck_test WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

  # SQL read: its statements, what writes, what may be typed next, an error's place (tests/sqltext_test.cpp).
  add_executable(blit_sqltext_test tests/sqltext_test.cpp src/editor/sqltext.cpp)
  target_link_libraries(blit_sqltext_test PRIVATE blit_base)
  add_test(NAME sqltext COMMAND blit_sqltext_test)
  # Where a SQL cell runs and what is shared with it first (tests/kernelsql_test.cpp).
  add_executable(blit_kernelsql_test tests/kernelsql_test.cpp src/editor/kernelsql.cpp src/editor/sqltext.cpp)
  target_link_libraries(blit_kernelsql_test PRIVATE blit_base)
  add_test(NAME kernelsql COMMAND blit_kernelsql_test)
  # Arrow files read in place: every type of column, dictionaries in pieces, files cut short (tests/arrowtable_test.cpp).
  add_executable(blit_arrowtable_test tests/arrowtable_test.cpp src/editor/arrowtable.cpp src/editor/arrayvalue.cpp)
  target_link_libraries(blit_arrowtable_test PRIVATE blit_core)
  add_test(NAME arrowtable COMMAND blit_arrowtable_test ${CMAKE_SOURCE_DIR}/tests/arrow)

  # The databases it is run on: a SQLite file checked and run on, psql's answers and errors read (tests/sqldb_test.cpp).
  add_executable(blit_sqldb_test tests/sqldb_test.cpp src/editor/sqldb.cpp src/editor/sqldb_postgres.cpp src/editor/sqldb_sqlite.cpp src/editor/sqltext.cpp src/editor/sql.cpp)
  target_link_libraries(blit_sqldb_test PRIVATE blit_lsp blit_core blit_sqlite)
  add_test(NAME sqldb COMMAND blit_sqldb_test)

  # A timing diagram's constraints read and checked, and drawn (tests/timingcheck_test.cpp).
  add_executable(blit_timingcheck_test tests/timingcheck_test.cpp src/editor/diagramtab.cpp src/editor/chart.cpp src/editor/numbuf.cpp src/editor/raster.cpp src/editor/diagram.cpp src/editor/flowchart.cpp src/editor/classdiagram.cpp src/editor/sequence.cpp src/editor/pie.cpp src/editor/gantt.cpp src/editor/mindmap.cpp src/editor/wavedrom.cpp src/editor/timingcheck.cpp ${BLIT_DIAGRAM_LANGUAGES} src/editor/markdown.cpp src/editor/look.cpp)
  target_link_libraries(blit_timingcheck_test PRIVATE blit_core blit_view blit_syntax)
  add_test(NAME timingcheck COMMAND blit_timingcheck_test)

  # A kernel's table while the kernel is busy: nothing drawn or let go of waits for it (tests/kerneltable_test.cpp).
  add_executable(blit_kerneltable_test tests/kerneltable_test.cpp src/editor/kerneltable.cpp src/editor/kerneldatapy.cpp src/editor/blocktable.cpp)
  target_link_libraries(blit_kerneltable_test PRIVATE blit_core)
  add_test(NAME kerneltable COMMAND blit_kerneltable_test)
  # What a table whose rows come a block at a time keeps, asks for and drops (tests/blocktable_test.cpp).
  add_executable(blit_blocktable_test tests/blocktable_test.cpp src/editor/blocktable.cpp)
  target_link_libraries(blit_blocktable_test PRIVATE blit_core)
  add_test(NAME blocktable COMMAND blit_blocktable_test)

  # A diagram tab's picture: a page's diagram with its words, its nodes placed and lit (tests/diagramtab_test.cpp).
  add_executable(blit_diagramtab_test tests/diagramtab_test.cpp src/editor/diagramtab.cpp src/editor/chart.cpp src/editor/numbuf.cpp src/editor/raster.cpp src/editor/diagram.cpp src/editor/flowchart.cpp src/editor/classdiagram.cpp src/editor/sequence.cpp src/editor/pie.cpp src/editor/gantt.cpp src/editor/mindmap.cpp src/editor/wavedrom.cpp src/editor/timingcheck.cpp ${BLIT_DIAGRAM_LANGUAGES} src/editor/markdown.cpp src/editor/look.cpp)
  target_link_libraries(blit_diagramtab_test PRIVATE blit_core blit_view blit_syntax)
  add_test(NAME diagramtab COMMAND blit_diagramtab_test)

  # The calls between a trace's modules as a sequence diagram (tests/tracecalls_test.cpp).
  add_executable(blit_tracecalls_test tests/tracecalls_test.cpp src/editor/tracecalls.cpp src/editor/seqtrace.cpp src/editor/traceindex.cpp src/editor/tracereaders.cpp src/editor/traceperfetto.cpp src/editor/traceview.cpp src/editor/diagramtab.cpp src/editor/raster.cpp src/editor/diagram.cpp src/editor/flowchart.cpp src/editor/classdiagram.cpp src/editor/sequence.cpp src/editor/pie.cpp src/editor/gantt.cpp src/editor/mindmap.cpp src/editor/wavedrom.cpp src/editor/timingcheck.cpp ${BLIT_DIAGRAM_LANGUAGES} src/editor/markdown.cpp src/editor/look.cpp)
  target_link_libraries(blit_tracecalls_test PRIVATE blit_core blit_view blit_syntax)
  add_test(NAME tracecalls COMMAND blit_tracecalls_test)
  # PlantUML, D2 and C4 read into blit's own diagrams: every kind drawn, what isn't named at its line (tests/diagramlang_test.cpp).
  add_executable(blit_diagramlang_test tests/diagramlang_test.cpp src/editor/raster.cpp src/editor/diagram.cpp src/editor/flowchart.cpp src/editor/classdiagram.cpp src/editor/sequence.cpp src/editor/pie.cpp src/editor/gantt.cpp src/editor/mindmap.cpp src/editor/wavedrom.cpp src/editor/timingcheck.cpp ${BLIT_DIAGRAM_LANGUAGES})
  target_link_libraries(blit_diagramlang_test PRIVATE blit_core blit_view blit_syntax)
  target_compile_definitions(blit_diagramlang_test PRIVATE BLIT_DIAGRAMS="${CMAKE_SOURCE_DIR}/tests/diagrams")
  add_test(NAME diagramlang COMMAND blit_diagramlang_test)

  # Systems of queues: their text, textbook queues' known answers by formula and by simulation, runs read beside them (tests/queuemodel_test.cpp).
  add_executable(blit_queuemodel_test tests/queuemodel_test.cpp src/editor/diagramtab.cpp src/editor/raster.cpp src/editor/diagram.cpp src/editor/flowchart.cpp src/editor/classdiagram.cpp src/editor/sequence.cpp src/editor/pie.cpp src/editor/gantt.cpp src/editor/mindmap.cpp src/editor/wavedrom.cpp src/editor/timingcheck.cpp ${BLIT_DIAGRAM_LANGUAGES} src/editor/markdown.cpp src/editor/look.cpp src/editor/queuemeasure.cpp src/editor/queuetrace.cpp src/editor/queuewaves.cpp src/editor/traceindex.cpp src/editor/waveflow.cpp src/editor/hdlexpr.cpp src/editor/wavevirtual.cpp src/editor/wavedump.cpp)
  target_link_libraries(blit_queuemodel_test PRIVATE blit_core blit_view blit_syntax)
  add_test(NAME queuemodel COMMAND blit_queuemodel_test)
  # Systems of blocks: their text, checks, edits, layout, wires and drawing (tests/sysblocks_test.cpp).
  add_executable(blit_sysblocks_test tests/sysblocks_test.cpp src/editor/diagramtab.cpp src/editor/chart.cpp src/editor/numbuf.cpp src/editor/raster.cpp src/editor/diagram.cpp src/editor/flowchart.cpp src/editor/classdiagram.cpp src/editor/sequence.cpp src/editor/pie.cpp src/editor/gantt.cpp src/editor/mindmap.cpp src/editor/wavedrom.cpp src/editor/timingcheck.cpp ${BLIT_DIAGRAM_LANGUAGES} src/editor/markdown.cpp src/editor/look.cpp)
  target_link_libraries(blit_sysblocks_test PRIVATE blit_core blit_view blit_syntax)
  target_compile_definitions(blit_sysblocks_test PRIVATE BLIT_SYSTEMS="${CMAKE_SOURCE_DIR}/tests/systems")
  add_test(NAME sysblocks COMMAND blit_sysblocks_test)
  # The waves on show saved as CSV and as a drawing (tests/waveexport_test.cpp).
  add_executable(blit_waveexport_test tests/waveexport_test.cpp src/editor/waveexport.cpp src/editor/waveview.cpp src/editor/wavevirtual.cpp src/editor/hdlexpr.cpp src/editor/diagramsave.cpp src/editor/raster.cpp src/editor/diagram.cpp src/editor/flowchart.cpp src/editor/classdiagram.cpp src/editor/sequence.cpp src/editor/pie.cpp src/editor/gantt.cpp src/editor/mindmap.cpp src/editor/wavedrom.cpp src/editor/timingcheck.cpp ${BLIT_DIAGRAM_LANGUAGES})
  target_link_libraries(blit_waveexport_test PRIVATE blit_archive blit_lsp blit_core blit_view blit_syntax ZLIB::ZLIB)
  add_test(NAME waveexport COMMAND blit_waveexport_test)
  # "Find bytes" in a hex view: what is typed, and where it is; the byte each row starts at as rows are edited; a struct's values (tests/hexfind_test.cpp).
  add_executable(blit_hexfind_test tests/hexfind_test.cpp)
  target_link_libraries(blit_hexfind_test PRIVATE blit_core)
  add_test(NAME hexfind COMMAND blit_hexfind_test)
  # A diagram saved as a PNG or an SVG (tests/diagramsave_test.cpp).
  add_executable(blit_diagramsave_test tests/diagramsave_test.cpp src/editor/diagramsave.cpp src/editor/raster.cpp src/editor/diagram.cpp src/editor/flowchart.cpp src/editor/classdiagram.cpp src/editor/sequence.cpp src/editor/pie.cpp src/editor/gantt.cpp src/editor/mindmap.cpp src/editor/wavedrom.cpp src/editor/timingcheck.cpp ${BLIT_DIAGRAM_LANGUAGES})
  target_link_libraries(blit_diagramsave_test PRIVATE blit_core blit_view blit_syntax ZLIB::ZLIB)
  add_test(NAME diagramsave COMMAND blit_diagramsave_test)

  # Traces as sequence diagrams: CAN, BLE, a serial port, the agent's messages (tests/seqtrace_test.cpp).
  add_executable(blit_seqtrace_test tests/seqtrace_test.cpp src/editor/seqtrace.cpp src/editor/can.cpp src/editor/cankcd.cpp src/editor/j1939.cpp src/editor/xmltree.cpp src/editor/ble.cpp)
  target_link_libraries(blit_seqtrace_test PRIVATE blit_core)
  add_test(NAME seqtrace COMMAND blit_seqtrace_test)
  # A chip's SVD: registers whose read changes them, sizes too large to be real, derivedFrom chains (tests/svd_test.cpp).
  add_executable(blit_svd_test tests/svd_test.cpp src/editor/svd.cpp src/editor/xmltree.cpp)
  target_link_libraries(blit_svd_test PRIVATE blit_core)
  add_test(NAME svd COMMAND blit_svd_test)
  # The registers a line of source names, each vendor's way (tests/regsource_test.cpp); why a chip
  # last reset, by rules that are data (tests/resetcause_test.cpp); memory snapshots (tests/memsnap_test.cpp).
  add_executable(blit_regsource_test tests/regsource_test.cpp src/editor/regsource.cpp src/editor/svd.cpp src/editor/xmltree.cpp)
  target_link_libraries(blit_regsource_test PRIVATE blit_core)
  add_test(NAME regsource COMMAND blit_regsource_test)
  # Register maps in one address space and a bus's transfers in words (tests/regspace_test.cpp); a
  # register's signals in the RTL (tests/regrtl_test.cpp); the bridges to a bus (tests/busbridge_test.cpp).
  add_executable(blit_regspace_test tests/regspace_test.cpp src/editor/regspace.cpp src/editor/svd.cpp src/editor/svreg.cpp src/editor/xmltree.cpp)
  target_link_libraries(blit_regspace_test PRIVATE blit_core)
  add_test(NAME regspace COMMAND blit_regspace_test ${CMAKE_SOURCE_DIR}/tests/busregs)
  add_executable(blit_regrtl_test tests/regrtl_test.cpp src/editor/regrtl.cpp src/editor/regspace.cpp src/editor/svd.cpp src/editor/svreg.cpp src/editor/xmltree.cpp src/editor/hdlindex.cpp src/editor/vhdlindex.cpp src/editor/hdlexpr.cpp src/editor/hdltokens.cpp src/editor/rtlmodel.cpp src/editor/rtlverilog.cpp src/editor/rtlvhdl.cpp src/editor/rtlcheck.cpp)
  target_link_libraries(blit_regrtl_test PRIVATE blit_core)
  add_test(NAME regrtl COMMAND blit_regrtl_test ${CMAKE_SOURCE_DIR}/tests/busregs)
  # A system of blocks made into an interconnect, wrappers and a header (tests/axicompose_test.cpp), and what is
  # made simulated and built by the tools there are (tests/axi_runs.py).
  add_executable(blit_axicompose_test tests/axicompose_test.cpp src/editor/axicompose.cpp src/editor/tbgen.cpp src/editor/rtlwidth.cpp src/editor/regspace.cpp src/editor/svd.cpp src/editor/svreg.cpp src/editor/xmltree.cpp src/editor/hdlindex.cpp src/editor/vhdlindex.cpp src/editor/hdlexpr.cpp src/editor/hdltokens.cpp src/editor/rtlmodel.cpp src/editor/rtlverilog.cpp src/editor/rtlvhdl.cpp src/editor/rtlcheck.cpp src/editor/raster.cpp src/editor/diagram.cpp src/editor/flowchart.cpp src/editor/classdiagram.cpp src/editor/sequence.cpp src/editor/pie.cpp src/editor/gantt.cpp src/editor/mindmap.cpp src/editor/wavedrom.cpp src/editor/timingcheck.cpp ${BLIT_DIAGRAM_LANGUAGES})
  target_link_libraries(blit_axicompose_test PRIVATE blit_core blit_view blit_syntax)
  target_include_directories(blit_axicompose_test PRIVATE ${CMAKE_BINARY_DIR})  # (embed/)
  add_dependencies(blit_axicompose_test blit_embed_lists)
  target_compile_definitions(blit_axicompose_test PRIVATE BLIT_AXI="${CMAKE_SOURCE_DIR}/tests/axi")
  add_test(NAME axicompose COMMAND blit_axicompose_test)
  add_test(NAME axiruns COMMAND ${blit_test_home} ${BLIT_PYTHON} ${CMAKE_SOURCE_DIR}/tests/axi_runs.py $<TARGET_FILE:blit_axicompose_test>)
  # Whether the register maps, the RTL and the firmware agree: an error planted in each at a time (tests/regagree_test.cpp).
  add_executable(blit_regagree_test tests/regagree_test.cpp src/editor/regagree.cpp src/editor/regagreertl.cpp src/editor/regagreefw.cpp src/editor/rtleval.cpp src/editor/bitlogic.cpp src/editor/regrtl.cpp src/editor/regspace.cpp src/editor/regsource.cpp src/editor/svd.cpp src/editor/svreg.cpp src/editor/xmltree.cpp src/editor/rtlwidth.cpp src/editor/cdcsource.cpp src/editor/hdlindex.cpp src/editor/vhdlindex.cpp src/editor/hdlexpr.cpp src/editor/hdltokens.cpp src/editor/rtlmodel.cpp src/editor/rtlverilog.cpp src/editor/rtlvhdl.cpp src/editor/rtlcheck.cpp)
  target_link_libraries(blit_regagree_test PRIVATE blit_core)
  add_test(NAME regagree COMMAND blit_regagree_test ${CMAKE_SOURCE_DIR}/tests/regagree)
  add_executable(blit_busbridge_test tests/busbridge_test.cpp src/editor/busbridge.cpp src/editor/regspace.cpp src/editor/svd.cpp src/editor/svreg.cpp src/editor/xmltree.cpp)
  target_link_libraries(blit_busbridge_test PRIVATE blit_core)
  add_test(NAME busbridge COMMAND blit_busbridge_test)
  # What an HDL build reads: lists, scripts, includes, macros (tests/srcgraph_test.cpp).
  add_executable(blit_srcgraph_test tests/srcgraph_test.cpp src/editor/srcgraph.cpp src/editor/srcplan.cpp src/editor/tclread.cpp src/editor/flowpage.cpp src/editor/filelist.cpp src/editor/hdlindex.cpp src/editor/vhdlindex.cpp src/editor/hdlexpr.cpp src/editor/hdltokens.cpp src/editor/rtlmodel.cpp src/editor/rtlverilog.cpp src/editor/rtlvhdl.cpp src/editor/rtlcheck.cpp)
  target_link_libraries(blit_srcgraph_test PRIVATE blit_core)
  add_test(NAME srcgraph COMMAND blit_srcgraph_test)
  # Constraints linked to the clocks and ports they name (tests/constraints_test.cpp).
  add_executable(blit_constraints_test tests/constraints_test.cpp src/editor/constraints.cpp src/editor/conread.cpp src/editor/pins.cpp src/editor/tclread.cpp src/editor/flowpage.cpp src/editor/cdcsource.cpp src/editor/rtlwidth.cpp src/editor/hdlindex.cpp src/editor/vhdlindex.cpp src/editor/hdlexpr.cpp src/editor/hdltokens.cpp src/editor/rtlmodel.cpp src/editor/rtlverilog.cpp src/editor/rtlvhdl.cpp src/editor/rtlcheck.cpp)
  target_link_libraries(blit_constraints_test PRIVATE blit_core)
  add_test(NAME constraints COMMAND blit_constraints_test)
  # Trigger sequences, run on captures and written out for analysers (tests/trigseq_test.cpp).
  add_executable(blit_trigseq_test tests/trigseq_test.cpp src/editor/trigseq.cpp src/editor/trigsamples.cpp src/editor/trigwrite.cpp src/editor/ila.cpp)
  target_link_libraries(blit_trigseq_test PRIVATE blit_core)
  add_test(NAME trigseq COMMAND blit_trigseq_test ${CMAKE_SOURCE_DIR}/tests)
  # Custom instructions: described, named in disassemblies, their header, their uses in programs (tests/custominsn_test.cpp).
  add_executable(blit_custominsn_test tests/custominsn_test.cpp src/editor/custominsn.cpp src/editor/custominsnsets.cpp src/editor/insnheader.cpp src/editor/insnuse.cpp)
  target_link_libraries(blit_custominsn_test PRIVATE blit_core)
  add_test(NAME custominsn COMMAND blit_custominsn_test ${CMAKE_SOURCE_DIR}/tests/custominsn)
  # The teaching core: its assembler, its steps, its pipeline, its page (tests/rvcore_test.cpp).
  add_executable(blit_rvcore_test tests/rvcore_test.cpp src/editor/rvinsn.cpp src/editor/rvasm.cpp src/editor/rvcore.cpp src/editor/rvtiming.cpp src/editor/rvpage.cpp src/editor/custominsn.cpp src/editor/custominsnsets.cpp src/editor/bitfields.cpp src/editor/svd.cpp src/editor/xmltree.cpp)
  target_link_libraries(blit_rvcore_test PRIVATE blit_core)
  add_test(NAME rvcore COMMAND blit_rvcore_test ${CMAKE_SOURCE_DIR}/tests/rvcore)
  # A core's instructions and its interrupts' latency in a simulation's dump (tests/coretrace_test.cpp).
  add_executable(blit_coretrace_test tests/coretrace_test.cpp src/editor/coretrace.cpp src/editor/irqlatency.cpp src/editor/custominsn.cpp src/editor/custominsnsets.cpp src/editor/insnuse.cpp src/editor/wavedump.cpp src/editor/waveflow.cpp src/editor/hdlexpr.cpp src/editor/wavevirtual.cpp)
  target_link_libraries(blit_coretrace_test PRIVATE blit_core)
  add_test(NAME coretrace COMMAND blit_coretrace_test ${CMAKE_SOURCE_DIR}/tests/custominsn)
  add_executable(blit_resetcause_test tests/resetcause_test.cpp src/editor/resetcause.cpp src/editor/regsource.cpp src/editor/svd.cpp src/editor/xmltree.cpp)
  target_link_libraries(blit_resetcause_test PRIVATE blit_core)
  add_test(NAME resetcause COMMAND blit_resetcause_test)
  add_executable(blit_memsnap_test tests/memsnap_test.cpp src/editor/memsnap.cpp)
  target_link_libraries(blit_memsnap_test PRIVATE blit_core)
  add_test(NAME memsnap COMMAND blit_memsnap_test)
  # A chip's interrupts, memory protection and DMA rings by descriptions that are data, on memory
  # recorded from an Arm and a RISC-V chip (tests/chip_test.cpp, tests/chip/).
  add_executable(blit_chip_test tests/chip_test.cpp src/editor/chipexpr.cpp src/editor/chipdesc.cpp src/editor/chiprules.cpp src/editor/chipviews.cpp src/editor/corereg.cpp src/editor/regsource.cpp src/editor/svd.cpp src/editor/xmltree.cpp)
  target_link_libraries(blit_chip_test PRIVATE blit_core)
  add_test(NAME chip COMMAND blit_chip_test WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # MCUboot's images and slots (tests/mcuboot_test.cpp).
  add_executable(blit_mcuboot_test tests/mcuboot_test.cpp src/editor/mcuboot.cpp)
  target_link_libraries(blit_mcuboot_test PRIVATE blit_core blit_sign)
  add_test(NAME mcuboot COMMAND blit_mcuboot_test)
  # Bench instruments over SCPI (tests/scpi_test.cpp).
  add_executable(blit_scpi_test tests/scpi_test.cpp src/editor/scpi.cpp)
  target_link_libraries(blit_scpi_test PRIVATE blit_core)
  add_test(NAME scpi COMMAND blit_scpi_test)

  # Bench instruments by their descriptions, a scope's traces, the supply rails (tests/instrument_test.cpp).
  add_executable(blit_instrument_test tests/instrument_test.cpp src/editor/instrument.cpp src/editor/scopetrace.cpp src/editor/supplyrails.cpp src/editor/scpi.cpp src/editor/timebus.cpp)
  target_link_libraries(blit_instrument_test PRIVATE blit_core)
  add_test(NAME instrument COMMAND blit_instrument_test)
  # A board's current from any meter, its sleeps and wakes, a battery's life (tests/powerlife_test.cpp).
  add_executable(blit_powerlife_test tests/powerlife_test.cpp src/editor/powerlife.cpp src/editor/powertrace.cpp src/editor/timebus.cpp)
  target_link_libraries(blit_powerlife_test PRIVATE blit_core)
  add_test(NAME powerlife COMMAND blit_powerlife_test)
  # The updater's versions, channels, skipped versions, and the blit kept from before (tests/updatekeep_test.cpp).
  add_executable(blit_updatekeep_test tests/updatekeep_test.cpp src/editor/updatekeep.cpp)
  target_link_libraries(blit_updatekeep_test PRIVATE blit_core)
  add_test(NAME updatekeep COMMAND blit_updatekeep_test)
  # What blit.async's tasks wait for (tests/httpask_test.cpp, tcpclient_test.cpp,
  # pathwatch_test.cpp): HTTP by curl, a TCP connection, a file or a folder.
  add_executable(blit_httpask_test tests/httpask_test.cpp src/editor/httpask.cpp)
  target_link_libraries(blit_httpask_test PRIVATE blit_core)
  add_test(NAME httpask COMMAND blit_httpask_test)
  add_executable(blit_tcpclient_test tests/tcpclient_test.cpp src/editor/tcpclient.cpp src/editor/tlsline.cpp)
  target_link_libraries(blit_tcpclient_test PRIVATE blit_core ${CMAKE_DL_LIBS})
  add_test(NAME tcpclient COMMAND blit_tcpclient_test)
  # Network requests written as text, and their conversations and answers as text (tests/nettext_test.cpp, nettalk_test.cpp).
  add_executable(blit_nettext_test tests/nettext_test.cpp src/editor/nettext.cpp src/editor/httpask.cpp)
  target_link_libraries(blit_nettext_test PRIVATE blit_core)
  add_test(NAME nettext COMMAND blit_nettext_test)
  add_executable(blit_nettalk_test tests/nettalk_test.cpp src/editor/nettalk.cpp src/editor/nettext.cpp src/editor/wsframe.cpp src/editor/httpask.cpp src/editor/checksum.cpp)
  target_link_libraries(blit_nettalk_test PRIVATE blit_core blit_sign)
  add_test(NAME nettalk COMMAND blit_nettalk_test)
  add_executable(blit_pathwatch_test tests/pathwatch_test.cpp src/editor/pathwatch.cpp src/editor/watch.cpp)
  target_link_libraries(blit_pathwatch_test PRIVATE blit_core)
  add_test(NAME pathwatch COMMAND blit_pathwatch_test)
  # A working tree's git folders, a command's output apart from its login
  # shell's, files no longer watched (tests/folders_test.cpp).
  add_executable(blit_folders_test tests/folders_test.cpp src/editor/watch.cpp)
  target_link_libraries(blit_folders_test PRIVATE blit_core)
  add_test(NAME folders COMMAND blit_folders_test)
  # Names fit for code and PyPI packages as typed on the New project tab (tests/project_test.cpp).
  add_executable(blit_project_test tests/project_test.cpp src/editor/project.cpp src/editor/fpgaboards.cpp src/editor/fpgaboarddata.cpp src/editor/mcuboards.cpp src/editor/mcuboarddata.cpp)
  target_link_libraries(blit_project_test PRIVATE blit_core)
  add_test(NAME project COMMAND blit_project_test)
  # A USB device's descriptors (tests/usbdesc_test.cpp).
  add_executable(blit_usbdesc_test tests/usbdesc_test.cpp src/editor/usbdesc.cpp)
  target_link_libraries(blit_usbdesc_test PRIVATE blit_core)
  add_test(NAME usbdesc COMMAND blit_usbdesc_test)
  # Whose the Ctrl+Alt chords are in a terminal (tests/termkeys_test.cpp).
  add_executable(blit_termkeys_test tests/termkeys_test.cpp)
  target_link_libraries(blit_termkeys_test PRIVATE SDL3::SDL3)
  target_include_directories(blit_termkeys_test PRIVATE src/editor)
  add_test(NAME termkeys COMMAND blit_termkeys_test)
  # Keys as a terminal's program is told of them (tests/keyreport_test.cpp).
  add_executable(blit_keyreport_test tests/keyreport_test.cpp src/editor/termkey.cpp)
  target_link_libraries(blit_keyreport_test PRIVATE blit_core SDL3::SDL3)
  target_include_directories(blit_keyreport_test PRIVATE src/editor)
  add_test(NAME keyreport COMMAND blit_keyreport_test)
  # Device updates over SMP, against a simulated device (tests/smp_test.cpp).
  add_executable(blit_smp_test tests/smp_test.cpp src/editor/smp.cpp src/editor/smpsession.cpp src/editor/cbor.cpp src/editor/mcuboot.cpp src/editor/embcheck.cpp)
  target_link_libraries(blit_smp_test PRIVATE blit_core blit_sign)
  add_test(NAME smp COMMAND blit_smp_test)
  # PLL settings against the makers' own examples (tests/clockcalc_test.cpp).
  add_executable(blit_clockcalc_test tests/clockcalc_test.cpp src/editor/clockcalc.cpp src/editor/bustiming.cpp)
  target_link_libraries(blit_clockcalc_test PRIVATE blit_core)
  add_test(NAME clockcalc COMMAND blit_clockcalc_test)
  # The FPGA boards' table (tests/fpgaboards_test.cpp), and a project for each simulated, linted and built by the
  # tools there are (tests/fpgaboards_runs.py).
  add_executable(blit_fpgaboards_test tests/fpgaboards_test.cpp src/editor/fpgaboards.cpp src/editor/fpgaboarddata.cpp src/editor/mcuboards.cpp src/editor/mcuboarddata.cpp src/editor/project.cpp src/editor/probes.cpp src/editor/flash.cpp src/editor/zephyrproj.cpp src/editor/build.cpp src/editor/buildsdk.cpp src/editor/buildzephyr.cpp src/editor/pins.cpp src/editor/tclread.cpp)
  target_link_libraries(blit_fpgaboards_test PRIVATE blit_core)
  target_compile_definitions(blit_fpgaboards_test PRIVATE BLIT_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  add_test(NAME fpgaboards COMMAND blit_fpgaboards_test)
  add_test(NAME fpgaboardsruns COMMAND ${blit_test_home} ${BLIT_PYTHON} ${CMAKE_SOURCE_DIR}/tests/fpgaboards_runs.py $<TARGET_FILE:blit_fpgaboards_test>)
  # The microcontroller boards' table (tests/mcuboards_test.cpp).
  add_executable(blit_mcuboards_test tests/mcuboards_test.cpp src/editor/fpgaboards.cpp src/editor/fpgaboarddata.cpp src/editor/mcuboards.cpp src/editor/mcuboarddata.cpp src/editor/project.cpp src/editor/probes.cpp src/editor/flash.cpp src/editor/zephyrproj.cpp src/editor/build.cpp src/editor/buildsdk.cpp src/editor/buildzephyr.cpp src/editor/pins.cpp src/editor/tclread.cpp src/editor/boarddebug.cpp)
  target_link_libraries(blit_mcuboards_test PRIVATE blit_core)
  add_test(NAME mcuboards COMMAND blit_mcuboards_test)
  # Pinout cards read, searched and drawn (tests/pinouts_test.cpp).
  add_executable(blit_pinouts_test tests/pinouts_test.cpp src/editor/pinouts.cpp src/editor/boardpinouts.cpp src/editor/project.cpp src/editor/fpgaboards.cpp src/editor/fpgaboarddata.cpp src/editor/mcuboards.cpp src/editor/mcuboarddata.cpp)
  target_link_libraries(blit_pinouts_test PRIVATE blit_core)
  add_test(NAME pinouts COMMAND blit_pinouts_test)
  # Bus timing against data sheets' tables (tests/bustiming_test.cpp).
  add_executable(blit_bustiming_test tests/bustiming_test.cpp src/editor/bustiming.cpp)
  target_link_libraries(blit_bustiming_test PRIVATE blit_core)
  add_test(NAME bustiming COMMAND blit_bustiming_test)
  # A flash's wear, from images LittleFS and ESP-IDF wrote (tests/flashwear_test.cpp).
  add_executable(blit_flashwear_test tests/flashwear_test.cpp src/editor/flashwear.cpp src/editor/flashwearlfs.cpp src/editor/flashwearesp.cpp src/editor/fsimage.cpp src/editor/esptools.cpp src/editor/espparts.cpp)
  target_link_libraries(blit_flashwear_test PRIVATE blit_core)
  add_test(NAME flashwear COMMAND blit_flashwear_test ${CMAKE_SOURCE_DIR}/tests/flashwear)
  # Filesystem images (tests/fsimage_test.cpp).
  add_executable(blit_fsimage_test tests/fsimage_test.cpp src/editor/fsimage.cpp src/editor/esptools.cpp src/editor/espparts.cpp)
  target_link_libraries(blit_fsimage_test PRIVATE blit_core)
  add_test(NAME fsimage COMMAND blit_fsimage_test)
  # The files in them, from images the filesystems' own tools and a board wrote (tests/fsfiles_test.cpp).
  add_executable(blit_fsfiles_test tests/fsfiles_test.cpp src/editor/fsfiles.cpp src/editor/fsimage.cpp src/editor/flashwear.cpp src/editor/flashwearlfs.cpp src/editor/flashwearesp.cpp src/editor/esptools.cpp src/editor/espparts.cpp)
  target_link_libraries(blit_fsfiles_test PRIVATE blit_archive blit_sign blit_core)
  add_test(NAME fsfiles COMMAND blit_fsfiles_test ${CMAKE_SOURCE_DIR}/tests)
  # Espressif's tools found where Arduino, PlatformIO and ESP-IDF install them (tests/esptools_test.cpp).
  add_executable(blit_esptools_test tests/esptools_test.cpp src/editor/espsvd.cpp src/editor/esptools.cpp)
  target_link_libraries(blit_esptools_test PRIVATE blit_core)
  add_test(NAME esptools COMMAND blit_esptools_test)
  # ESP-IDF's heap tracing (tests/heaptrace_test.cpp).
  add_executable(blit_heaptrace_test tests/heaptrace_test.cpp src/editor/heaptrace.cpp)
  target_link_libraries(blit_heaptrace_test PRIVATE blit_core)
  add_test(NAME heaptrace COMMAND blit_heaptrace_test)
  # MISRA C through cppcheck: the command and its findings by rule (tests/misra_test.cpp).
  add_executable(blit_misra_test tests/misra_test.cpp src/editor/misra.cpp)
  target_link_libraries(blit_misra_test PRIVATE blit_core)
  add_test(NAME misra COMMAND blit_misra_test)
  # The findings a project accepts: every file they are in read, what matches, what moves (tests/accepted_test.cpp).
  add_executable(blit_accepted_test tests/accepted_test.cpp src/editor/accepted.cpp src/editor/acceptedmarks.cpp src/editor/misra.cpp)
  target_link_libraries(blit_accepted_test PRIVATE blit_core)
  add_test(NAME accepted COMMAND blit_accepted_test)
  # Rule checks: semgrep's, ast-grep's, clang-tidy's and cppcheck's own reports read, CERT's rules, waivers (tests/rulecheck_test.cpp).
  add_executable(blit_rulecheck_test tests/rulecheck_test.cpp src/editor/rulecheck.cpp src/editor/rulewaive.cpp src/editor/certrules.cpp src/editor/accepted.cpp src/editor/acceptedmarks.cpp src/editor/misra.cpp)
  target_link_libraries(blit_rulecheck_test PRIVATE blit_core)
  add_test(NAME rulecheck_read COMMAND blit_rulecheck_test ${CMAKE_SOURCE_DIR}/tests/rulecheck)
  # What functions ask of their callers, and the calls that break it, planted ones and others (tests/contracts_test.cpp).
  add_executable(blit_contracts_test tests/contracts_test.cpp src/editor/contracts.cpp src/editor/contractread.cpp src/editor/contractcheck.cpp src/editor/contractexpr.cpp src/editor/threadcalls.cpp src/editor/signatures.cpp src/editor/signatureedit.cpp src/editor/refactorplan.cpp)
  target_link_libraries(blit_contracts_test PRIVATE blit_core blit_view blit_lsp)
  add_test(NAME contracts_read COMMAND blit_contracts_test ${CMAKE_SOURCE_DIR}/tests/contracts)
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
  # vcpkg's triplet for a CMake toolchain file (tests/vcpkgstate_test.cpp).
  add_executable(blit_vcpkgstate_test tests/vcpkgstate_test.cpp)
  target_link_libraries(blit_vcpkgstate_test PRIVATE blit_core)
  add_test(NAME vcpkgstate COMMAND blit_vcpkgstate_test)
  # The rules about characters that are code, against Unicode's tables (tests/unicodetables_test.cpp).
  add_executable(blit_unicodetables_test tests/unicodetables_test.cpp)
  target_link_libraries(blit_unicodetables_test PRIVATE blit_base)
  add_test(NAME unicodetables COMMAND blit_unicodetables_test)
  # Cython's annotation (tests/cython_test.cpp).
  add_executable(blit_cython_test tests/cython_test.cpp src/editor/cython.cpp)
  target_link_libraries(blit_cython_test PRIVATE blit_core)
  add_test(NAME cython COMMAND blit_cython_test)
  # A Python program's asyncio tasks (tests/pyasync_test.cpp).
  add_executable(blit_pyasync_test tests/pyasync_test.cpp src/editor/pyasync.cpp)
  target_link_libraries(blit_pyasync_test PRIVATE blit_core)
  add_test(NAME pyasync COMMAND blit_pyasync_test)
  # The architecture's rules (layers.toml): read, checked, a baseline, cycles to cut, what modules show; blit's own hold (tests/archrules_test.cpp).
  add_executable(blit_archrules_test tests/archrules_test.cpp src/editor/archrules.cpp src/editor/archmodel.cpp src/editor/archcycles.cpp src/editor/archnames.cpp src/editor/archlive.cpp src/editor/archpages.cpp)
  target_link_libraries(blit_archrules_test PRIVATE blit_lsp blit_core)
  add_test(NAME archrules COMMAND blit_archrules_test ${CMAKE_SOURCE_DIR})
  # What a Python program's threads waited for and what it kept: blit's runner's JSON read, the reports (tests/pyrun_test.cpp).
  add_executable(blit_pyrun_test tests/pyrun_test.cpp src/editor/pyrun.cpp)
  target_link_libraries(blit_pyrun_test PRIVATE blit_core)
  add_test(NAME pyrun COMMAND blit_pyrun_test)
  # A Python environment's faults judged from what blit's script says of it (tests/pyenvcheck_test.cpp), -X importtime read
  # into a profile (tests/importtime_test.cpp), and the type checkers' commands and lines (tests/typecheck_test.cpp).
  add_executable(blit_pyenvcheck_test tests/pyenvcheck_test.cpp src/editor/pyenvcheck.cpp src/editor/pydeps.cpp)
  target_link_libraries(blit_pyenvcheck_test PRIVATE blit_core)
  add_test(NAME pyenvcheck COMMAND blit_pyenvcheck_test)
  add_executable(blit_importtime_test tests/importtime_test.cpp src/editor/importtime.cpp)
  target_link_libraries(blit_importtime_test PRIVATE blit_core)
  add_test(NAME importtime COMMAND blit_importtime_test)
  add_executable(blit_typecheck_test tests/typecheck_test.cpp src/editor/typecheck.cpp)
  target_link_libraries(blit_typecheck_test PRIVATE blit_core)
  add_test(NAME typecheck COMMAND blit_typecheck_test)
  # A long refactor's plan read, changed and shown, what is left of its steps counted as files change (tests/refactorsteps_test.cpp).
  add_executable(blit_refactorsteps_test tests/refactorsteps_test.cpp src/editor/refactorsteps.cpp src/editor/refactorcount.cpp src/editor/archrules.cpp src/editor/archmodel.cpp src/editor/archcycles.cpp)
  target_link_libraries(blit_refactorsteps_test PRIVATE blit_lsp blit_core)
  add_test(NAME refactorsteps COMMAND blit_refactorsteps_test)
  # A Python project's import graph and import-linter contracts (tests/pyimportgraph_test.cpp).
  add_executable(blit_pyimportgraph_test tests/pyimportgraph_test.cpp src/editor/pyimportgraph.cpp src/editor/archcycles.cpp)
  target_link_libraries(blit_pyimportgraph_test PRIVATE blit_lsp blit_core)
  add_test(NAME pyimportgraph COMMAND blit_pyimportgraph_test)
  # A Python module renamed: the imports and uses of it elsewhere (tests/pyimports_test.cpp).
  add_executable(blit_pyimports_test tests/pyimports_test.cpp src/editor/pyimports.cpp)
  target_link_libraries(blit_pyimports_test PRIVATE blit_core)
  add_test(NAME pyimports COMMAND blit_pyimports_test)
  # A regular expression tried with Python's re (tests/regextest_test.cpp).
  add_executable(blit_regextest_test tests/regextest_test.cpp src/editor/regextest.cpp)
  target_link_libraries(blit_regextest_test PRIVATE blit_core)
  add_test(NAME regextest COMMAND blit_regextest_test)
  # Bookmarks: a line found again in a text changed since, a place followed
  # through edits, their table in state.db (tests/bookmarks_test.cpp).
  add_executable(blit_bookmarks_test tests/bookmarks_test.cpp src/editor/bookmarks.cpp)
  target_link_libraries(blit_bookmarks_test PRIVATE blit_core)
  add_test(NAME bookmarkplaces COMMAND blit_bookmarks_test)
  # What packaging/linux wrote of the package a blit came in, read (tests/package_test.cpp).
  add_executable(blit_package_test tests/package_test.cpp)
  target_link_libraries(blit_package_test PRIVATE blit_core)
  add_test(NAME package COMMAND blit_package_test)
  # What "Pipe the selection to…" reads from a selection (tests/selpipe_test.cpp).
  add_executable(blit_selpipe_test tests/selpipe_test.cpp src/editor/selpipe.cpp src/editor/bytevalues.cpp src/editor/valuedecode.cpp src/editor/numformat.cpp src/editor/numbercol.cpp)
  target_link_libraries(blit_selpipe_test PRIVATE blit_core)
  add_test(NAME selpipe COMMAND blit_selpipe_test)
  # A shell pipeline read, what only reads, and its steps run (tests/pipechain_test.cpp).
  add_executable(blit_pipechain_test tests/pipechain_test.cpp src/editor/pipechain.cpp src/editor/pipepage.cpp src/editor/pipereads.cpp)
  target_link_libraries(blit_pipechain_test PRIVATE blit_core)
  add_test(NAME pipechain COMMAND blit_pipechain_test)
  # Postfix completion: the expression before the dot, what each template
  # makes of it (tests/postfix_test.cpp).
  add_executable(blit_postfix_test tests/postfix_test.cpp src/editor/postfix.cpp)
  target_link_libraries(blit_postfix_test PRIVATE blit_core)
  add_test(NAME postfix COMMAND blit_postfix_test)
  # The scratchpad: units, and lines worked out (tests/calcpage_test.cpp).
  add_executable(blit_calcpage_test tests/calcpage_test.cpp src/editor/calcpage.cpp src/editor/calcparts.cpp src/editor/units.cpp)
  target_link_libraries(blit_calcpage_test PRIVATE blit_core)
  add_test(NAME calcpage COMMAND blit_calcpage_test)
  # Colours in code, and characters by name (tests/colourvalue_test.cpp, tests/symbolnames_test.cpp).
  add_executable(blit_colourvalue_test tests/colourvalue_test.cpp src/editor/colourvalue.cpp)
  target_link_libraries(blit_colourvalue_test PRIVATE blit_core)
  add_test(NAME colourvalue COMMAND blit_colourvalue_test)
  add_executable(blit_symbolnames_test tests/symbolnames_test.cpp src/editor/symbolnames.cpp)
  target_link_libraries(blit_symbolnames_test PRIVATE blit_core ZLIB::ZLIB)
  add_test(NAME symbolnames COMMAND blit_symbolnames_test)
  # Names' cases and the text transforms (tests/texttransform_test.cpp).
  add_executable(blit_texttransform_test tests/texttransform_test.cpp src/editor/texttransform.cpp)
  target_link_libraries(blit_texttransform_test PRIVATE blit_core)
  add_test(NAME texttransform COMMAND blit_texttransform_test)
  # A MAT-file's datetimes in their time zones (tests/matfile_test.cpp).
  add_executable(blit_matfile_test tests/matfile_test.cpp src/editor/matfile.cpp)
  target_link_libraries(blit_matfile_test PRIVATE blit_core ZLIB::ZLIB)
  add_test(NAME matfile COMMAND blit_matfile_test)
  # A live script edited as text and written back (tests/mlxedit_test.cpp).
  add_executable(blit_mlxedit_test tests/mlxedit_test.cpp src/editor/mlx.cpp src/editor/mlxedit.cpp)
  target_link_libraries(blit_mlxedit_test PRIVATE blit_archive blit_core)
  add_test(NAME mlxedit COMMAND blit_mlxedit_test ${CMAKE_SOURCE_DIR}/tests/matlab)
  # What a MATLAB program needs, and lacks in Octave (tests/matlabneeds_test.cpp).
  add_executable(blit_matlabneeds_test tests/matlabneeds_test.cpp src/editor/matlabneeds.cpp)
  target_link_libraries(blit_matlabneeds_test PRIVATE blit_core)
  add_test(NAME matlabneeds COMMAND blit_matlabneeds_test)
  # The pages on it, and on a start's time (tests/matlabreport_test.cpp).
  add_executable(blit_matlabreport_test tests/matlabreport_test.cpp src/editor/matlabreport.cpp src/editor/matlabneeds.cpp)
  target_link_libraries(blit_matlabreport_test PRIVATE blit_core)
  add_test(NAME matlabreport COMMAND blit_matlabreport_test)
  # Octave in MATLAB's place: its commands, its session, its problems (tests/matlaboctave_test.cpp).
  add_executable(blit_matlaboctave_test tests/matlaboctave_test.cpp src/editor/octavesession.cpp src/editor/matlabsession.cpp)
  target_link_libraries(blit_matlaboctave_test PRIVATE blit_core)
  add_test(NAME matlaboctave COMMAND blit_matlaboctave_test)
  # What the real MATLAB wrote at its prompt, read (tests/matlabsession_test.cpp).
  add_executable(blit_matlabsession_test tests/matlabsession_test.cpp src/editor/matlabsession.cpp src/editor/matlivehelper.cpp)
  target_link_libraries(blit_matlabsession_test PRIVATE blit_core)
  add_test(NAME matlabsession COMMAND blit_matlabsession_test WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # A MATLAB toolbox's identifier, version and pages (tests/mltbx_test.cpp).
  add_executable(blit_mltbx_test tests/mltbx_test.cpp src/editor/mltbx.cpp)
  target_link_libraries(blit_mltbx_test PRIVATE blit_core)
  add_test(NAME mltbx COMMAND blit_mltbx_test)
  # MATLAB's parallel pool and batch jobs, from its answers (tests/matlabparallel_test.cpp).
  add_executable(blit_matlabparallel_test tests/matlabparallel_test.cpp src/editor/matlabparallel.cpp)
  target_link_libraries(blit_matlabparallel_test PRIVATE blit_core)
  add_test(NAME matlabparallel COMMAND blit_matlabparallel_test ${CMAKE_SOURCE_DIR}/tests/matlab/parallel)
  # An App Designer app's code changed and written back (tests/mlapp_test.cpp).
  add_executable(blit_mlapp_test tests/mlapp_test.cpp src/editor/mlapp.cpp src/editor/matedit.cpp)
  target_link_libraries(blit_mlapp_test PRIVATE blit_archive blit_core ZLIB::ZLIB)
  add_test(NAME mlapp COMMAND blit_mlapp_test)
  # A Simulink model read without Simulink (tests/slx_test.cpp).
  add_executable(blit_slx_test tests/slx_test.cpp src/editor/slx.cpp src/editor/slxflow.cpp src/editor/slxpage.cpp src/editor/gencode.cpp src/editor/fixcompare.cpp src/editor/xmltree.cpp)
  target_link_libraries(blit_slx_test PRIVATE blit_archive blit_lsp blit_core)
  add_test(NAME slx COMMAND blit_slx_test)
  # How a Simulink model's values flow: its algebraic loops and sample times (tests/slxflow_test.cpp).
  add_executable(blit_slxflow_test tests/slxflow_test.cpp src/editor/slx.cpp src/editor/slxflow.cpp src/editor/xmltree.cpp)
  target_link_libraries(blit_slxflow_test PRIVATE blit_archive blit_lsp blit_core)
  add_test(NAME slxflow COMMAND blit_slxflow_test)
  # Generated C and HDL linked to the block or line it is from (tests/gencode_test.cpp).
  add_executable(blit_gencode_test tests/gencode_test.cpp src/editor/slx.cpp src/editor/slxflow.cpp src/editor/gencode.cpp src/editor/xmltree.cpp)
  target_link_libraries(blit_gencode_test PRIVATE blit_archive blit_lsp blit_core)
  add_test(NAME gencode COMMAND blit_gencode_test)
  # A fixed-point run compared with a floating-point one (tests/fixcompare_test.cpp).
  add_executable(blit_fixcompare_test tests/fixcompare_test.cpp src/editor/fixcompare.cpp)
  target_link_libraries(blit_fixcompare_test PRIVATE blit_core)
  add_test(NAME fixcompare COMMAND blit_fixcompare_test)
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
  # The CPU's vector registers as lanes, from gdb's and lldb's words recorded on four architectures
  # (tests/vecregs_test.cpp, tests/vecregs/).
  add_executable(blit_vecregs_test tests/vecregs_test.cpp src/editor/vecregs.cpp)
  target_link_libraries(blit_vecregs_test PRIVATE blit_core)
  add_test(NAME vecregs COMMAND blit_vecregs_test WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # What log points say, as rows and as numbers to plot (tests/logpoints_test.cpp).
  add_executable(blit_logpoints_test tests/logpoints_test.cpp src/editor/logpoints.cpp)
  target_link_libraries(blit_logpoints_test PRIVATE blit_core)
  add_test(NAME logpoints COMMAND blit_logpoints_test)
  # The order threads take locks in, and the deadlocks it allows, from gdb's and lldb's words
  # recorded (tests/lockorder_test.cpp, tests/lockorder/).
  add_executable(blit_lockorder_test tests/lockorder_test.cpp src/editor/lockorder.cpp)
  target_link_libraries(blit_lockorder_test PRIVATE blit_core)
  add_test(NAME lockorder COMMAND blit_lockorder_test WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # What is folded in a text, and the rows and lines that leaves (tests/folds_test.cpp).
  add_executable(blit_folds_test tests/folds_test.cpp src/editor/folds.cpp)
  target_link_libraries(blit_folds_test PRIVATE blit_core)
  add_test(NAME folds COMMAND blit_folds_test)
  # What the Problems tab leaves out, and a problem as it is copied (tests/problemfilter_test.cpp).
  add_executable(blit_problemfilter_test tests/problemfilter_test.cpp)
  target_link_libraries(blit_problemfilter_test PRIVATE blit_core)
  add_test(NAME problemfilter COMMAND blit_problemfilter_test)
  # A Verilator warning waived in the source or a .vlt (tests/lintwaive_test.cpp).
  add_executable(blit_lintwaive_test tests/lintwaive_test.cpp src/editor/lintwaive.cpp src/editor/accepted.cpp)
  target_link_libraries(blit_lintwaive_test PRIVATE blit_core)
  add_test(NAME lintwaive COMMAND blit_lintwaive_test)
  # An HDL's lint read: slang's, GHDL's, svlint's, Verilator's, verible's lines (tests/hdllint_test.cpp).
  add_executable(blit_hdllint_test tests/hdllint_test.cpp src/editor/hdllint.cpp)
  target_link_libraries(blit_hdllint_test PRIVATE blit_core)
  add_test(NAME hdllint COMMAND blit_hdllint_test)
  # blit's own checks of MATLAB code, each with a good and a bad example, and its reader (tests/matlabcheck_test.cpp, tests/matlab/checks/).
  add_executable(blit_matlabcheck_test tests/matlabcheck_test.cpp src/editor/matlabcheck.cpp src/editor/matlabcode.cpp src/editor/matlabflow.cpp src/editor/matlabparfor.cpp src/editor/matlabshape.cpp)
  target_link_libraries(blit_matlabcheck_test PRIVATE blit_core)
  add_test(NAME matlabcheck COMMAND blit_matlabcheck_test ${CMAKE_SOURCE_DIR}/tests/matlab/checks)
  # Veryl's, Amaranth's and SpinalHDL's Verilog traced back to their sources, and the sources read (tests/hdlgen_test.cpp).
  add_executable(blit_hdlgen_test tests/hdlgen_test.cpp src/editor/hdlbuild.cpp src/editor/hdlgen.cpp src/editor/hdlgenveryl.cpp src/editor/hdlgenamaranth.cpp src/editor/hdlgenspinal.cpp src/editor/hdlindex.cpp src/editor/vhdlindex.cpp src/editor/hdlexpr.cpp src/editor/hdltokens.cpp src/editor/rtlmodel.cpp src/editor/rtlverilog.cpp src/editor/rtlvhdl.cpp src/editor/rtlcheck.cpp)
  target_link_libraries(blit_hdlgen_test PRIVATE blit_core)
  add_test(NAME hdlgen COMMAND blit_hdlgen_test ${CMAKE_SOURCE_DIR}/tests/hdlgen)
  # Their projects' tasks, and what their tools print read for problems (tests/hdlbuild_test.cpp).
  add_executable(blit_hdlbuild_test tests/hdlbuild_test.cpp src/editor/hdlbuild.cpp)
  target_link_libraries(blit_hdlbuild_test PRIVATE blit_core)
  add_test(NAME hdlbuild COMMAND blit_hdlbuild_test ${CMAKE_SOURCE_DIR}/tests/hdlgen)
  # blit's own checks of a design's logic, each with a good and a bad example in SystemVerilog and VHDL (tests/rtlcheck_test.cpp).
  add_executable(blit_rtlcheck_test tests/rtlcheck_test.cpp src/editor/hdlindex.cpp src/editor/vhdlindex.cpp src/editor/hdlexpr.cpp src/editor/hdltokens.cpp src/editor/rtlmodel.cpp src/editor/rtlverilog.cpp src/editor/rtlvhdl.cpp src/editor/rtlcheck.cpp)
  target_link_libraries(blit_rtlcheck_test PRIVATE blit_core)
  add_test(NAME rtlcheck COMMAND blit_rtlcheck_test)
  # Clock and reset crossings from the sources, their waivers, each signal's width and domain (tests/cdcsource_test.cpp).
  add_executable(blit_cdcsource_test tests/cdcsource_test.cpp src/editor/cdcsource.cpp src/editor/rtlwidth.cpp src/editor/hdlindex.cpp src/editor/vhdlindex.cpp src/editor/hdlexpr.cpp src/editor/hdltokens.cpp src/editor/rtlmodel.cpp src/editor/rtlverilog.cpp src/editor/rtlvhdl.cpp src/editor/rtlcheck.cpp)
  target_link_libraries(blit_cdcsource_test PRIVATE blit_core)
  add_test(NAME cdcsource COMMAND blit_cdcsource_test)
  # What a slice or a concatenation in an HDL source stands for: its bits, fields and constants (tests/bitslice_test.cpp).
  add_executable(blit_bitslice_test tests/bitslice_test.cpp src/editor/bitslice.cpp src/editor/bitsliceverilog.cpp src/editor/bitslicevhdl.cpp src/editor/svreg.cpp src/editor/xmltree.cpp src/editor/cdcsource.cpp src/editor/rtlwidth.cpp src/editor/hdlindex.cpp src/editor/vhdlindex.cpp src/editor/hdlexpr.cpp src/editor/hdltokens.cpp src/editor/rtlmodel.cpp src/editor/rtlverilog.cpp src/editor/rtlvhdl.cpp src/editor/rtlcheck.cpp)
  target_link_libraries(blit_bitslice_test PRIVATE blit_core)
  add_test(NAME bitslice COMMAND blit_bitslice_test)
  # Instruction traces: each format's decoder, and what is shown of them (tests/itrace_test.cpp).
  add_executable(blit_itrace_test tests/itrace_test.cpp src/editor/itrace.cpp src/editor/itraceetm.cpp src/editor/itraceinsn.cpp src/editor/itracelist.cpp src/editor/itracemtb.cpp src/editor/itraceriscv.cpp src/editor/itraceunit.cpp src/editor/traceindex.cpp)
  target_link_libraries(blit_itrace_test PRIVATE blit_core)
  add_test(NAME itracedecode COMMAND blit_itrace_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/itrace/recorded.txt)
  # The cores systemd keeps, from coredumpctl's JSON (tests/coredumps_test.cpp).
  add_executable(blit_coredumps_test tests/coredumps_test.cpp src/editor/coredumps.cpp)
  target_link_libraries(blit_coredumps_test PRIVATE blit_core)
  add_test(NAME coredumps COMMAND blit_coredumps_test)
  # The Profile tab's lanes and rows (tests/proflanes_test.cpp).
  add_executable(blit_proflanes_test tests/proflanes_test.cpp src/editor/proflanes.cpp)
  target_link_libraries(blit_proflanes_test PRIVATE blit_core)
  add_test(NAME proflanes COMMAND blit_proflanes_test)
  # A profile written as speedscope's JSON and as collapsed stacks (tests/profwrite_test.cpp).
  add_executable(blit_profwrite_test tests/profwrite_test.cpp src/editor/profwrite.cpp)
  target_link_libraries(blit_profwrite_test PRIVATE blit_core)
  add_test(NAME profwrite COMMAND blit_profwrite_test)
  # What keeps a live tab up to date (tests/livelook_test.cpp).
  add_executable(blit_livelook_test tests/livelook_test.cpp src/editor/livelook.cpp)
  target_link_libraries(blit_livelook_test PRIVATE blit_base)
  add_test(NAME livelook COMMAND blit_livelook_test)
  # A debugger's bytes as typed values (tests/memview_test.cpp).
  add_executable(blit_memview_test tests/memview_test.cpp)
  target_link_libraries(blit_memview_test PRIVATE blit_core)
  add_test(NAME memview COMMAND blit_memview_test)
  # A profile's function names, short, tidied and bare (tests/profnames_test.cpp).
  add_executable(blit_profnames_test tests/profnames_test.cpp src/editor/profnames.cpp)
  target_link_libraries(blit_profnames_test PRIVATE blit_core)
  add_test(NAME profnames COMMAND blit_profnames_test)
  # A live figure's axes and series files read (tests/plotfiles_test.cpp).
  add_executable(blit_plotfiles_test tests/plotfiles_test.cpp src/editor/plotfiles.cpp)
  target_link_libraries(blit_plotfiles_test PRIVATE blit_core)
  add_test(NAME plotfiles COMMAND blit_plotfiles_test)
  # The pages of Plotly's, Bokeh's and Altair's plots read, and the module that makes them (tests/webplots_test.cpp).
  add_executable(blit_webplots_test tests/webplots_test.cpp src/editor/webplots.cpp)
  target_link_libraries(blit_webplots_test PRIVATE blit_core)
  add_test(NAME webplots COMMAND blit_webplots_test)
  # A build folder's targets, from make's and Ninja's help (tests/cmaketargets_test.cpp).
  add_executable(blit_cmaketargets_test tests/cmaketargets_test.cpp src/editor/cmakeproj.cpp)
  target_link_libraries(blit_cmaketargets_test PRIVATE blit_core)
  add_test(NAME cmaketargets COMMAND blit_cmaketargets_test)
  # Commands timed against each other: outliers, noise, the order, earlier commits (tests/cmdbench_test.cpp).
  add_executable(blit_cmdbench_test tests/cmdbench_test.cpp src/editor/cmdbench.cpp src/editor/cmdbenchrun.cpp src/editor/benchres.cpp)
  target_link_libraries(blit_cmdbench_test PRIVATE blit_core)
  add_test(NAME cmdbench COMMAND blit_cmdbench_test)
  # Benchmark tools' files: those that failed, blit's own suite's lines (tests/benchres_test.cpp).
  add_executable(blit_benchres_test tests/benchres_test.cpp src/editor/benchres.cpp)
  target_link_libraries(blit_benchres_test PRIVATE blit_core)
  add_test(NAME benchres COMMAND blit_benchres_test)
  # Where a MATLAB error is: only in a file that is there (tests/matlabscan_test.cpp).
  add_executable(blit_matlabscan_test tests/matlabscan_test.cpp)
  target_link_libraries(blit_matlabscan_test PRIVATE blit_core)
  add_test(NAME matlabscan COMMAND blit_matlabscan_test)
  # Where a Python traceback and a sanitizer's report are put (tests/buildscan_test.cpp).
  add_executable(blit_buildscan_test tests/buildscan_test.cpp)
  target_link_libraries(blit_buildscan_test PRIVATE blit_core)
  add_test(NAME buildscan COMMAND blit_buildscan_test)
  # Which of a module's inputs the RTL fuzzer takes for clocks and a reset (tests/rtlfuzz_test.cpp).
  add_executable(blit_rtlfuzz_test tests/rtlfuzz_test.cpp src/editor/rtlfuzz.cpp)
  target_link_libraries(blit_rtlfuzz_test PRIVATE blit_core)
  add_test(NAME rtlfuzz COMMAND blit_rtlfuzz_test)
  # How far a build has got, from Ninja's [n/m] and CMake's [ 42%] (tests/ninjaprogress_test.cpp).
  add_executable(blit_ninjaprogress_test tests/ninjaprogress_test.cpp src/editor/ninjaprogress.cpp)
  target_link_libraries(blit_ninjaprogress_test PRIVATE blit_core)
  add_test(NAME ninjaprogress COMMAND blit_ninjaprogress_test)
  # A script's numbers (tests/numbuf_test.cpp): every type, plots that read
  # them where they are, and the copy made when they are written meanwhile.
  add_executable(blit_numbuf_test tests/numbuf_test.cpp src/editor/numbuf.cpp)
  target_link_libraries(blit_numbuf_test PRIVATE blit_core)
  target_include_directories(blit_numbuf_test PRIVATE src/editor)
  add_test(NAME numbuf COMMAND blit_numbuf_test)
  # The one filter language, the same filters over the same rows in every view that has it (tests/fieldfilter_test.cpp).
  add_executable(blit_fieldfilter_test tests/fieldfilter_test.cpp src/editor/rowtable.cpp src/editor/logtable.cpp src/editor/logread.cpp src/editor/mpioutput.cpp
    src/editor/pcapfile.cpp src/editor/pcapfields.cpp src/editor/pcapfilter.cpp src/editor/pcapstream.cpp src/editor/termblocks.cpp
    src/editor/specrun.cpp src/editor/spec.cpp src/editor/specalloy.cpp src/editor/specquint.cpp src/editor/spectla.cpp src/editor/specview.cpp src/editor/specpath.cpp
    src/editor/xmltree.cpp src/editor/raster.cpp src/editor/markdown.cpp
    src/editor/timebus.cpp src/editor/traceindex.cpp src/editor/tracereaders.cpp src/editor/traceperfetto.cpp src/editor/sysview.cpp ${BLIT_DIAGRAM_LANGUAGES})
  target_link_libraries(blit_fieldfilter_test PRIVATE blit_core)
  add_test(NAME fieldfilter COMMAND blit_fieldfilter_test)
  # A table's filters, order and figures (tests/table_test.cpp), and a chart's ticks (tests/chart_test.cpp).
  add_executable(blit_table_test tests/table_test.cpp)
  target_link_libraries(blit_table_test PRIVATE blit_core)
  add_test(NAME tablerows COMMAND blit_table_test)
  add_executable(blit_chart_test tests/chart_test.cpp src/editor/chart.cpp)
  target_link_libraries(blit_chart_test PRIVATE blit_core blit_view)
  target_include_directories(blit_chart_test PRIVATE src/editor)
  add_test(NAME chartticks COMMAND blit_chart_test)
  # Those numbers as a chart, a tab's or a panel's (tests/numplot_test.cpp).
  add_executable(blit_numplot_test tests/numplot_test.cpp src/editor/numplot.cpp src/editor/numbuf.cpp)
  target_link_libraries(blit_numplot_test PRIVATE blit_core blit_view)
  target_include_directories(blit_numplot_test PRIVATE src/editor)
  add_test(NAME numplot COMMAND blit_numplot_test)
  # What a script keeps (tests/scriptstore_test.cpp), and Lua values as bytes (tests/luapack_test.cpp).
  add_executable(blit_scriptstore_test tests/scriptstore_test.cpp src/editor/scriptstore.cpp)
  target_link_libraries(blit_scriptstore_test PRIVATE blit_core)
  target_include_directories(blit_scriptstore_test PRIVATE src/editor)
  add_test(NAME scriptstore COMMAND blit_scriptstore_test)
  add_executable(blit_luapack_test tests/luapack_test.cpp src/editor/luapack.cpp src/editor/numbuf.cpp)
  target_link_libraries(blit_luapack_test PRIVATE blit_view blit_lsp blit_lua SDL3::SDL3)
  target_include_directories(blit_luapack_test PRIVATE src/editor src/app)
  add_test(NAME luapack COMMAND blit_luapack_test)
  # blit's own scripts debugged, by the requests the Debug tab makes (tests/luadebug_test.cpp),
  # and the events they are told of, listed (tests/scripttrace_test.cpp).
  add_executable(blit_luadebug_test tests/luadebug_test.cpp src/editor/luadebug.cpp src/editor/logpoints.cpp)
  target_link_libraries(blit_luadebug_test PRIVATE blit_core blit_lua)
  target_include_directories(blit_luadebug_test PRIVATE src/editor)
  add_test(NAME luadebugger COMMAND blit_luadebug_test)
  add_executable(blit_scripttrace_test tests/scripttrace_test.cpp src/editor/scripttrace.cpp)
  target_link_libraries(blit_scripttrace_test PRIVATE blit_core)
  target_include_directories(blit_scripttrace_test PRIVATE src/editor)
  add_test(NAME scripttrace COMMAND blit_scripttrace_test)
  # What a script says of the lines on screen, kept by line (tests/linecache_test.cpp),
  # and the addresses of the documents scripts provide (tests/scriptdoc_test.cpp).
  add_executable(blit_linecache_test tests/linecache_test.cpp)
  target_link_libraries(blit_linecache_test PRIVATE blit_core)
  target_include_directories(blit_linecache_test PRIVATE src/editor)
  add_test(NAME linecache COMMAND blit_linecache_test)
  add_executable(blit_scriptdoc_test tests/scriptdoc_test.cpp src/editor/scriptdoc.cpp)
  target_link_libraries(blit_scriptdoc_test PRIVATE blit_core)
  target_include_directories(blit_scriptdoc_test PRIVATE src/editor)
  add_test(NAME scriptdoc COMMAND blit_scriptdoc_test)
  # Lines aligned, number sequences and columns, tables and matrices edited (tests/columns_test.cpp).
  add_executable(blit_columns_test tests/columns_test.cpp src/editor/aligntext.cpp src/editor/matrixedit.cpp src/editor/mdtable.cpp src/editor/numbercol.cpp)
  target_link_libraries(blit_columns_test PRIVATE blit_core)
  add_test(NAME columns COMMAND blit_columns_test)
  # Test data and lookup tables from a recipe, and the number formats (tests/datagen_test.cpp).
  add_executable(blit_datagen_test tests/datagen_test.cpp src/editor/datagen.cpp src/editor/numformat.cpp src/editor/memtext.cpp)
  target_link_libraries(blit_datagen_test PRIVATE blit_core)
  add_test(NAME datagen COMMAND blit_datagen_test)

  # Filters rounded to a number format, read from MATLAB and SciPy, and written as source (tests/filterquant_test.cpp).
  add_executable(blit_filterquant_test tests/filterquant_test.cpp src/editor/filterquant.cpp src/editor/filterread.cpp src/editor/filterwrite.cpp src/editor/numformat.cpp)
  target_link_libraries(blit_filterquant_test PRIVATE blit_core)
  add_test(NAME filterquant COMMAND blit_filterquant_test)
  # A number, a Base64 text or a JWT decoded, and changed in any form (tests/valuedecode_test.cpp).
  add_executable(blit_valuedecode_test tests/valuedecode_test.cpp src/editor/valuedecode.cpp src/editor/numformat.cpp src/editor/numbercol.cpp)
  target_link_libraries(blit_valuedecode_test PRIVATE blit_core)
  add_test(NAME valuedecode COMMAND blit_valuedecode_test)
  # A floating-point value looked at closely (tests/floatscope_test.cpp).
  add_executable(blit_floatscope_test tests/floatscope_test.cpp src/editor/floatscope.cpp src/editor/valuedecode.cpp src/editor/numformat.cpp src/editor/numbercol.cpp)
  target_link_libraries(blit_floatscope_test PRIVATE blit_core)
  add_test(NAME floatscope COMMAND blit_floatscope_test)
  # Bytes as numbers and times, and a C struct's fields over them (tests/bytevalues_test.cpp).
  add_executable(blit_bytevalues_test tests/bytevalues_test.cpp src/editor/bytevalues.cpp src/editor/valuedecode.cpp src/editor/numformat.cpp src/editor/numbercol.cpp)
  target_link_libraries(blit_bytevalues_test PRIVATE blit_core)
  add_test(NAME bytevalues COMMAND blit_bytevalues_test)
  # The keys shown while presenting (tests/keyshow_test.cpp).
  add_executable(blit_keyshow_test tests/keyshow_test.cpp src/editor/keyshow.cpp)
  target_link_libraries(blit_keyshow_test PRIVATE blit_core)
  add_test(NAME keyshow COMMAND blit_keyshow_test)
  # blit's configuration in a git repository, in words (tests/configsync_test.cpp).
  add_executable(blit_configsync_test tests/configsync_test.cpp src/editor/configsync.cpp)
  target_link_libraries(blit_configsync_test PRIVATE blit_core)
  add_test(NAME configsync COMMAND blit_configsync_test)
  # A compile database made as clangd takes it (tests/compiledb_test.cpp).
  add_executable(blit_compiledb_test tests/compiledb_test.cpp src/editor/compiledb.cpp)
  target_link_libraries(blit_compiledb_test PRIVATE blit_core)
  add_test(NAME compiledb COMMAND blit_compiledb_test)
  # A Sphinx inventory read (tests/sphinxinv_test.cpp).
  add_executable(blit_sphinxinv_test tests/sphinxinv_test.cpp src/editor/sphinxinv.cpp)
  target_link_libraries(blit_sphinxinv_test PRIVATE blit_core)
  add_test(NAME sphinxinv COMMAND blit_sphinxinv_test)
  # Trees that are no folder on a disk, and their addresses (tests/treehost_test.cpp).
  add_executable(blit_treehost_test tests/treehost_test.cpp)
  target_link_libraries(blit_treehost_test PRIVATE blit_core)
  add_test(NAME treehost COMMAND blit_treehost_test)
  # A commit's files browsed, from a repository made in the test (tests/gittree_test.cpp).
  add_executable(blit_gittree_test tests/gittree_test.cpp src/editor/gittree.cpp src/editor/git.cpp src/editor/conflictread.cpp src/editor/jj.cpp)
  target_link_libraries(blit_gittree_test PRIVATE blit_core)
  add_test(NAME gittree COMMAND blit_gittree_test)
  # What is inside firmware images, as a tree (tests/fwtree_test.cpp).
  add_executable(blit_fwtree_test tests/fwtree_test.cpp ${BLIT_BINARY_SOURCES})
  target_link_libraries(blit_fwtree_test PRIVATE blit_core blit_view blit_archive blit_sign)
  add_test(NAME fwtree COMMAND blit_fwtree_test ${CMAKE_CURRENT_SOURCE_DIR}/tests/nest)
  # A board's stream as a tab: a file followed as it is replaced, SystemView's packets (tests/linktab_test.cpp).
  add_executable(blit_linktab_test tests/linktab_test.cpp src/editor/linktab.cpp src/editor/loopback.cpp src/editor/streamtab.cpp src/editor/streamloss.cpp src/editor/sysview.cpp src/editor/timebus.cpp src/editor/rtt.cpp)
  target_link_libraries(blit_linktab_test PRIVATE blit_core blit_view)
  target_include_directories(blit_linktab_test PRIVATE src/editor)
  add_test(NAME linktab COMMAND blit_linktab_test)
  # Two folders compared: diff -rq read, and trees held against folders (tests/foldercmp_test.cpp).
  add_executable(blit_foldercmp_test tests/foldercmp_test.cpp src/editor/foldercmp.cpp)
  target_link_libraries(blit_foldercmp_test PRIVATE blit_core)
  add_test(NAME foldercmp COMMAND blit_foldercmp_test)
  # One name for one file, however it is typed (tests/fsio_test.cpp).
  add_executable(blit_fsio_test tests/fsio_test.cpp)
  target_link_libraries(blit_fsio_test PRIVATE blit_core)
  add_test(NAME fsio COMMAND blit_fsio_test)
  # Two ELF files compared (blit --diff a.elf b.elf): small ELFs made in the
  # test (tests/elfdiff_test.cpp).
  add_executable(blit_elfdiff_test tests/elfdiff_test.cpp src/editor/elfdiff.cpp src/editor/hexdiff.cpp ${BLIT_BINARY_SOURCES})
  target_link_libraries(blit_elfdiff_test PRIVATE blit_core blit_view blit_archive blit_sign)
  add_test(NAME elfdiff COMMAND blit_elfdiff_test)
  # The symbols that changed between two builds and those that only moved,
  # in real programs for seven processors (tests/bindiff_test.cpp).
  add_executable(blit_bindiff_test tests/bindiff_test.cpp src/editor/elfdiff.cpp src/editor/hexdiff.cpp ${BLIT_BINARY_SOURCES})
  target_link_libraries(blit_bindiff_test PRIVATE blit_core blit_view blit_archive blit_sign)
  add_test(NAME bindiff COMMAND blit_bindiff_test ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  # What docker and podman say of their containers, read (tests/containers_test.cpp).
  add_executable(blit_containers_test tests/containers_test.cpp src/editor/containers.cpp)
  target_link_libraries(blit_containers_test PRIVATE blit_core)
  add_test(NAME containers COMMAND blit_containers_test)
  # Distrobox's, Lima's and OrbStack's lists and a folder's Nix shells, read; and what a throwaway container is made with (tests/localenvs_test.cpp).
  add_executable(blit_localenvs_test tests/localenvs_test.cpp src/editor/localenvs.cpp src/editor/throwaway.cpp)
  target_link_libraries(blit_localenvs_test PRIVATE blit_core)
  add_test(NAME localenvs COMMAND blit_localenvs_test)
  # The machines reached through a program (docker exec, srun): their hosts, their commands, and the nodes of running jobs (tests/hops_test.cpp).
  add_executable(blit_hops_test tests/hops_test.cpp src/editor/jobnodes.cpp)
  target_link_libraries(blit_hops_test PRIVATE blit_core)
  add_test(NAME hops COMMAND blit_hops_test)
  # What Slurm's and HTCondor's programs print, read (tests/batchjobs_test.cpp).
  add_executable(blit_batchjobs_test tests/batchjobs_test.cpp src/editor/slurm.cpp src/editor/condor.cpp)
  target_link_libraries(blit_batchjobs_test PRIVATE blit_core)
  add_test(NAME batchparse COMMAND blit_batchjobs_test)
  # The one list of machines: what each kind's own program lists, read, and the words where there are none (tests/machines_test.cpp).
  add_executable(blit_machines_test tests/machines_test.cpp src/editor/machines.cpp src/editor/containers.cpp src/editor/jobnodes.cpp src/editor/localenvs.cpp)
  target_link_libraries(blit_machines_test PRIVATE blit_core)
  add_test(NAME machines COMMAND blit_machines_test)
  # A Windows machine worked on from here: its paths, its compiler's errors, wsl.exe's list, the agent's start (tests/windowshost_test.cpp).
  add_executable(blit_windowshost_test tests/windowshost_test.cpp)
  target_link_libraries(blit_windowshost_test PRIVATE blit_core)
  add_test(NAME windowshost COMMAND blit_windowshost_test)
  # A pattern tried in several engines: their programs' output, run where the engine is here, and the page (tests/regexengines_test.cpp).
  add_executable(blit_regexengines_test tests/regexengines_test.cpp src/editor/regexengines.cpp src/editor/regexpcre2.cpp src/editor/regextest.cpp)
  target_link_libraries(blit_regexengines_test PRIVATE blit_core)
  add_test(NAME regexengines COMMAND blit_regexengines_test)
  # A log read: a line's level and time, log stream's and journalctl's JSON (tests/logread_test.cpp).
  add_executable(blit_logread_test tests/logread_test.cpp src/editor/logread.cpp)
  target_link_libraries(blit_logread_test PRIVATE blit_core)
  add_test(NAME logread COMMAND blit_logread_test)
  # JSON lines as a table: loggers' fields, the filter, the time between rows, rows that go on coming (tests/logtable_test.cpp).
  add_executable(blit_logtable_test tests/logtable_test.cpp src/editor/logtable.cpp src/editor/logrows.cpp src/editor/logread.cpp)
  target_link_libraries(blit_logtable_test PRIVATE blit_core)
  add_test(NAME logtable COMMAND blit_logtable_test)
  # The toolchains on PATH, the versions that disagree, what PATH's and the library paths' folders hide (tests/toolchains_test.cpp).
  add_executable(blit_toolchains_test tests/toolchains_test.cpp src/editor/toolchains.cpp)
  target_link_libraries(blit_toolchains_test PRIVATE blit_core)
  add_test(NAME toolchains COMMAND blit_toolchains_test)
  # The install recipes: one row a program, the ways of each (tests/install_test.cpp).
  add_executable(blit_install_test tests/install_test.cpp src/editor/install.cpp src/editor/toolchains.cpp src/editor/espidf.cpp src/editor/mltbx.cpp)
  target_link_libraries(blit_install_test PRIVATE blit_core)
  add_test(NAME installrecipes COMMAND blit_install_test)
  # What the forges answer, read: gh's and glab's JSON, runners' paths, a job's log (tests/forgeread_test.cpp).
  add_executable(blit_forgeread_test tests/forgeread_test.cpp src/editor/forgeread.cpp src/editor/logtable.cpp src/editor/logread.cpp)
  target_link_libraries(blit_forgeread_test PRIVATE blit_core)
  add_test(NAME forgeread COMMAND blit_forgeread_test)
  # Which files a run's command says it writes, and which it read (tests/provlog_test.cpp).
  add_executable(blit_provlog_test tests/provlog_test.cpp src/editor/provlog.cpp)
  target_link_libraries(blit_provlog_test PRIVATE blit_core)
  add_test(NAME provlog COMMAND blit_provlog_test)
  # Gitea's and Forgejo's API: requests, answers, addresses, runners' paths (tests/giteaapi_test.cpp).
  add_executable(blit_giteaapi_test tests/giteaapi_test.cpp src/editor/giteaapi.cpp src/editor/forgeread.cpp src/editor/httpask.cpp src/editor/logtable.cpp src/editor/logread.cpp)
  target_link_libraries(blit_giteaapi_test PRIVATE blit_core)
  add_test(NAME giteaapi COMMAND blit_giteaapi_test)
  # The list of what blit runs in the background: its rows, their stops, the notes said of them (tests/runningjobs_test.cpp).
  add_executable(blit_runningjobs_test tests/runningjobs_test.cpp)
  target_link_libraries(blit_runningjobs_test PRIVATE blit_base)
  add_test(NAME runningjobs COMMAND blit_runningjobs_test)
  # A forward's ports read: ss's and lsof's, a terminal's, -L and -R as typed (tests/forwardspec_test.cpp).
  add_executable(blit_forwardspec_test tests/forwardspec_test.cpp src/editor/forwardspec.cpp)
  target_link_libraries(blit_forwardspec_test PRIVATE blit_core)
  add_test(NAME forwardspec COMMAND blit_forwardspec_test)
  # Who holds a device or a port: lsof's fields, Linux's /proc files and ps, what a process was started as (tests/holders_test.cpp).
  add_executable(blit_holders_test tests/holders_test.cpp src/editor/holders.cpp)
  target_link_libraries(blit_holders_test PRIVATE blit_core)
  add_test(NAME holders COMMAND blit_holders_test)
  # Who has each device, one owner at a time (tests/devicedesk_test.cpp), and
  # the Devices tab's rows and text (tests/devicelist_test.cpp).
  set(DEVICE_SOURCES src/editor/devicedesk.cpp src/editor/flash.cpp src/editor/zephyrproj.cpp src/editor/probes.cpp src/editor/fpgaboards.cpp src/editor/fpgaboarddata.cpp src/editor/mcuboards.cpp src/editor/mcuboarddata.cpp)
  add_executable(blit_devicedesk_test tests/devicedesk_test.cpp ${DEVICE_SOURCES})
  target_link_libraries(blit_devicedesk_test PRIVATE blit_core)
  add_test(NAME devicedesk COMMAND blit_devicedesk_test)
  add_executable(blit_devicelist_test tests/devicelist_test.cpp src/editor/devicelist.cpp src/editor/holders.cpp src/editor/scpi.cpp src/editor/ila.cpp ${DEVICE_SOURCES})
  target_link_libraries(blit_devicelist_test PRIVATE blit_core)
  add_test(NAME devicelist COMMAND blit_devicelist_test)
  # A board farm's boards and commands, Labgrid's and Jumpstarter's (tests/farm_test.cpp).
  add_executable(blit_farm_test tests/farm_test.cpp src/editor/farm.cpp src/editor/farmlabgrid.cpp src/editor/farmjumpstarter.cpp)
  target_link_libraries(blit_farm_test PRIVATE blit_core)
  add_test(NAME farm COMMAND blit_farm_test)
  # Debug bundles: secrets left out, one made and read again, its stop answered for (tests/bundle_test.cpp).
  add_executable(blit_bundle_test tests/bundle_test.cpp src/editor/bundle.cpp src/editor/bundleclean.cpp src/editor/bundledap.cpp src/editor/bundlemake.cpp src/editor/stopjson.cpp src/editor/redact.cpp src/editor/secretscan.cpp src/editor/patchfiles.cpp src/editor/vscode.cpp src/editor/projenv.cpp)
  target_link_libraries(blit_bundle_test PRIVATE blit_archive blit_core)
  add_test(NAME bundle COMMAND blit_bundle_test)
  # Packets built, and sequences of them against simulated devices (tests/packet_test.cpp).
  add_executable(blit_packet_test tests/packet_test.cpp src/editor/packet.cpp src/editor/packetrun.cpp src/editor/packetlink.cpp src/editor/embcheck.cpp src/editor/can.cpp src/editor/cankcd.cpp src/editor/j1939.cpp src/editor/xmltree.cpp src/editor/devicelist.cpp src/editor/holders.cpp src/editor/scpi.cpp src/editor/ila.cpp ${DEVICE_SOURCES})
  target_link_libraries(blit_packet_test PRIVATE blit_core)
  add_test(NAME packet COMMAND blit_packet_test)

  # Packet captures read, decoded, filtered and followed (tests/pcap_test.cpp),
  # beside what tshark read in the samples (tests/captures/make.py).
  add_executable(blit_pcap_test tests/pcap_test.cpp src/editor/pcapfile.cpp src/editor/pcapfields.cpp src/editor/pcapfilter.cpp src/editor/pcapstream.cpp)
  target_link_libraries(blit_pcap_test PRIVATE blit_core)
  add_test(NAME pcap COMMAND blit_pcap_test ${CMAKE_SOURCE_DIR}/tests/captures)
  # Memory files as words, a program's ELF as words, and the ELF they are
  # disassembled from (tests/memtext_test.cpp).
  add_executable(blit_memtext_test tests/memtext_test.cpp src/editor/memimage.cpp src/editor/memtext.cpp src/editor/rawdisasm.cpp)
  target_link_libraries(blit_memtext_test PRIVATE blit_core)
  add_test(NAME memtext COMMAND blit_memtext_test)
  # The tools that put a program in a bitstream's block RAM (tests/bram_test.cpp).
  add_executable(blit_bram_test tests/bram_test.cpp src/editor/bram.cpp src/editor/engine.cpp src/editor/memtext.cpp src/editor/flash.cpp src/editor/probes.cpp src/editor/fpgaboards.cpp src/editor/fpgaboarddata.cpp src/editor/mcuboards.cpp src/editor/mcuboarddata.cpp src/editor/zephyrproj.cpp src/editor/xmltree.cpp)
  target_link_libraries(blit_bram_test PRIVATE blit_core)
  add_test(NAME bram COMMAND blit_bram_test)
  # Which timing paths have a slack, and what a build's results say of it where it is not known (tests/timingpaths_test.cpp).
  add_executable(blit_timingpaths_test tests/timingpaths_test.cpp src/editor/timingpaths.cpp src/editor/fpgaresults.cpp src/editor/fpgapareto.cpp)
  target_link_libraries(blit_timingpaths_test PRIVATE blit_core)
  add_test(NAME timingpaths COMMAND blit_timingpaths_test)
  # A placed design read from nextpnr's JSON and from what Vivado is asked to write, and drawn (tests/floorplans_test.cpp).
  add_executable(blit_floorplans_test tests/floorplans_test.cpp src/editor/floorplan.cpp src/editor/fpgaresults.cpp src/editor/floorplannextpnr.cpp src/editor/floorplandef.cpp src/editor/floorplandraw.cpp src/editor/timingpaths.cpp src/editor/raster.cpp src/editor/diagram.cpp src/editor/flowchart.cpp src/editor/classdiagram.cpp src/editor/sequence.cpp src/editor/pie.cpp src/editor/gantt.cpp src/editor/mindmap.cpp src/editor/wavedrom.cpp src/editor/timingcheck.cpp ${BLIT_DIAGRAM_LANGUAGES} src/editor/markdown.cpp src/editor/look.cpp)
  target_link_libraries(blit_floorplans_test PRIVATE blit_core blit_view blit_syntax)
  add_test(NAME floorplans COMMAND blit_floorplans_test ${CMAKE_SOURCE_DIR}/tests/floorplan)
  # EQY's equivalence checks read, and what a trace of one shows first (tests/eqycheck_test.cpp).
  add_executable(blit_eqycheck_test tests/eqycheck_test.cpp src/editor/eqycheck.cpp src/editor/formal.cpp src/editor/wavedump.cpp)
  target_link_libraries(blit_eqycheck_test PRIVATE blit_core)
  add_test(NAME eqycheck COMMAND blit_eqycheck_test ${CMAKE_SOURCE_DIR}/tests)
  # Power from a simulation's activity: SAIF written, the tools' scripts, their reports read (tests/poweractivity_test.cpp).
  add_executable(blit_poweractivity_test tests/poweractivity_test.cpp src/editor/poweractivity.cpp src/editor/saif.cpp src/editor/fpgaresults.cpp src/editor/tclread.cpp src/editor/tclsession.cpp src/editor/childlink.cpp)
  target_link_libraries(blit_poweractivity_test PRIVATE blit_core)
  add_test(NAME poweractivity COMMAND blit_poweractivity_test ${CMAKE_SOURCE_DIR}/tests/power)
  # Chip flows' runs, LibreLane's, OpenROAD-flow-scripts' and SiliconCompiler's, read: their stages, a failure's cause, their paths and layouts (tests/asicflows_test.cpp).
  add_executable(blit_asicflows_test tests/asicflows_test.cpp src/editor/asicflow.cpp src/editor/asiclibrelane.cpp src/editor/asicorfs.cpp src/editor/asicsiliconcompiler.cpp src/editor/floorplan.cpp src/editor/floorplannextpnr.cpp src/editor/floorplandef.cpp src/editor/timingpaths.cpp src/editor/fpgaresults.cpp src/editor/simrun.cpp src/editor/engine.cpp)
  target_link_libraries(blit_asicflows_test PRIVATE blit_core)
  add_test(NAME asicflows COMMAND blit_asicflows_test ${CMAKE_SOURCE_DIR}/tests/asicflow)
  # A vendor's netlist read into one form: EDIF, a checkpoint, structural Verilog (tests/vendornet_test.cpp).
  add_executable(blit_vendornet_test tests/vendornet_test.cpp src/editor/vendornet.cpp src/editor/vendornetedif.cpp src/editor/vendornetverilog.cpp src/editor/netlist.cpp)
  target_link_libraries(blit_vendornet_test PRIVATE blit_core blit_archive)
  add_test(NAME vendornet COMMAND blit_vendornet_test ${CMAKE_SOURCE_DIR}/tests/vendornet)
  # A module, a timing path or a cell's surroundings taken out of a netlist, and of a large one (tests/netview_test.cpp).
  add_executable(blit_netview_test tests/netview_test.cpp src/editor/netview.cpp src/editor/timingpaths.cpp src/editor/vendornet.cpp src/editor/vendornetedif.cpp src/editor/vendornetverilog.cpp src/editor/netlist.cpp)
  target_link_libraries(blit_netview_test PRIVATE blit_core blit_archive)
  add_test(NAME netview COMMAND blit_netview_test ${CMAKE_SOURCE_DIR}/tests/vendornet)
  # Hardware for scripts: a board's memory and a USB port's power by each tool (tests/boardcmd_test.cpp),
  # hardware tests listed and heard (tests/hwtests_test.cpp), devices held open only while armed (tests/hwlink_test.cpp).
  add_executable(blit_boardcmd_test tests/boardcmd_test.cpp src/editor/boardcmd.cpp src/editor/esptools.cpp src/editor/usbpower.cpp src/editor/flash.cpp src/editor/zephyrproj.cpp src/editor/probes.cpp src/editor/fpgaboards.cpp src/editor/fpgaboarddata.cpp src/editor/mcuboards.cpp src/editor/mcuboarddata.cpp)
  target_link_libraries(blit_boardcmd_test PRIVATE blit_core)
  add_test(NAME boardcmd COMMAND blit_boardcmd_test)
  # A Zephyr project as its files say it, its runner and probe, west's flash
  # (tests/zephyrproj_test.cpp), the boards other tools' projects name and
  # the probe that goes with one (tests/boardfind_test.cpp).
  add_executable(blit_zephyrproj_test tests/zephyrproj_test.cpp src/editor/zephyrproj.cpp src/editor/flash.cpp src/editor/probes.cpp src/editor/fpgaboards.cpp src/editor/fpgaboarddata.cpp src/editor/mcuboards.cpp src/editor/mcuboarddata.cpp)
  target_link_libraries(blit_zephyrproj_test PRIVATE blit_core)
  add_test(NAME zephyrproj COMMAND blit_zephyrproj_test)
  add_executable(blit_boardfind_test tests/boardfind_test.cpp src/editor/boardfind.cpp src/editor/boarddebug.cpp src/editor/zephyrproj.cpp src/editor/flash.cpp src/editor/probes.cpp src/editor/fpgaboards.cpp src/editor/fpgaboarddata.cpp src/editor/mcuboards.cpp src/editor/mcuboarddata.cpp)
  target_link_libraries(blit_boardfind_test PRIVATE blit_core)
  add_test(NAME boardfind COMMAND blit_boardfind_test)
  # A board's firmware, its probe and its debug tool's words, found in one place each (tests/boardtools_test.cpp).
  add_executable(blit_boardtools_test tests/boardtools_test.cpp src/editor/boarddebug.cpp src/editor/zephyrproj.cpp src/editor/flash.cpp src/editor/probes.cpp src/editor/fpgaboards.cpp src/editor/fpgaboarddata.cpp src/editor/mcuboards.cpp src/editor/mcuboarddata.cpp)
  target_link_libraries(blit_boardtools_test PRIVATE blit_core)
  add_test(NAME boardtools COMMAND blit_boardtools_test)
  # Which of a board's RTT channels carry defmt (tests/rttplan_test.cpp).
  add_executable(blit_rttplan_test tests/rttplan_test.cpp src/editor/rtt.cpp src/editor/boarddebug.cpp src/editor/zephyrproj.cpp src/editor/flash.cpp src/editor/probes.cpp src/editor/fpgaboards.cpp src/editor/fpgaboarddata.cpp src/editor/mcuboards.cpp src/editor/mcuboarddata.cpp)
  target_link_libraries(blit_rttplan_test PRIVATE blit_core)
  add_test(NAME rttplan COMMAND blit_rttplan_test)
  add_executable(blit_hwtests_test tests/hwtests_test.cpp src/editor/hwtests.cpp)
  target_link_libraries(blit_hwtests_test PRIVATE blit_lsp blit_core)
  add_test(NAME hwtestfiles COMMAND blit_hwtests_test)

  # A test run many times at once: what is asked, the scripts (run), the failures read, the page (tests/stressrun_test.cpp).
  add_executable(blit_stressrun_test tests/stressrun_test.cpp src/editor/stressrun.cpp)
  target_link_libraries(blit_stressrun_test PRIVATE blit_core)
  add_test(NAME stressrun COMMAND blit_stressrun_test)
  # A property-based test's failing case read, replayed and written as an example (tests/propcase_test.cpp).
  add_executable(blit_propcase_test tests/propcase_test.cpp src/editor/propcase.cpp)
  target_link_libraries(blit_propcase_test PRIVATE blit_core)
  add_test(NAME propcase COMMAND blit_propcase_test)
  # Tests' fixtures as a graph with their costs (tests/fixturegraph_test.cpp).
  add_executable(blit_fixturegraph_test tests/fixturegraph_test.cpp src/editor/fixturegraph.cpp)
  target_link_libraries(blit_fixturegraph_test PRIVATE blit_core)
  add_test(NAME fixturegraph COMMAND blit_fixturegraph_test)
  add_executable(blit_hwlink_test tests/hwlink_test.cpp src/editor/hwlink.cpp src/editor/ppk2.cpp src/editor/scpi.cpp)
  target_link_libraries(blit_hwlink_test PRIVATE blit_core)
  add_test(NAME hwlink COMMAND blit_hwlink_test)
  # A Vivado project's .xpr read (tests/vivadoproj_test.cpp).
  add_executable(blit_vivadoproj_test tests/vivadoproj_test.cpp src/editor/vivadoproj.cpp src/editor/tclsession.cpp src/editor/childlink.cpp src/editor/xmltree.cpp)
  target_link_libraries(blit_vivadoproj_test PRIVATE blit_core)
  add_test(NAME vivadoproj COMMAND blit_vivadoproj_test)
  # Programs run, ended and talked with the one way; escape sequences left out; language servers' and debuggers' messages.
  add_executable(blit_programs_test tests/programs_test.cpp src/editor/childlink.cpp src/editor/engine.cpp)
  target_link_libraries(blit_programs_test PRIVATE blit_lsp blit_core)
  add_test(NAME programs COMMAND blit_programs_test)
  add_executable(blit_escapes_test tests/escapes_test.cpp)
  target_link_libraries(blit_escapes_test PRIVATE blit_core)
  add_test(NAME escapes COMMAND blit_escapes_test)
  add_executable(blit_rpc_test tests/rpc_test.cpp)
  target_link_libraries(blit_rpc_test PRIVATE blit_core)
  add_test(NAME rpc COMMAND blit_rpc_test)
  # A Tcl session's framing, and a running command interrupted (tests/tclsession_test.cpp).
  add_executable(blit_tclsession_test tests/tclsession_test.cpp src/editor/tclsession.cpp src/editor/childlink.cpp)
  target_link_libraries(blit_tclsession_test PRIVATE blit_core)
  add_test(NAME tclsession COMMAND blit_tclsession_test)
  # Clock domain crossings in yosys's netlist, and names in yosys's scripts (tests/cdc_test.cpp).
  add_executable(blit_cdc_test tests/cdc_test.cpp src/editor/cdc.cpp src/editor/cdcsource.cpp src/editor/rtlwidth.cpp src/editor/accepted.cpp src/editor/acceptedmarks.cpp src/editor/misra.cpp src/editor/netlist.cpp src/editor/hdlyosys.cpp src/editor/engine.cpp src/editor/hdlindex.cpp src/editor/vhdlindex.cpp src/editor/hdlexpr.cpp src/editor/hdltokens.cpp src/editor/rtlmodel.cpp src/editor/rtlverilog.cpp src/editor/rtlvhdl.cpp src/editor/rtlcheck.cpp)
  target_link_libraries(blit_cdc_test PRIVATE blit_lsp blit_core)
  add_test(NAME cdc COMMAND blit_cdc_test)
  # A module as a schematic: which nets are stubs and by what name, a tri-state bus's drivers; a state machine's names (tests/schematic_test.cpp).
  add_executable(blit_schematic_test tests/schematic_test.cpp src/editor/schematic.cpp src/editor/netlist.cpp src/editor/fsm.cpp src/editor/hdlexpr.cpp src/editor/hdlblocks.cpp src/editor/raster.cpp src/editor/diagram.cpp src/editor/flowchart.cpp src/editor/classdiagram.cpp src/editor/sequence.cpp src/editor/pie.cpp src/editor/gantt.cpp src/editor/mindmap.cpp src/editor/wavedrom.cpp src/editor/timingcheck.cpp ${BLIT_DIAGRAM_LANGUAGES} src/editor/markdown.cpp src/editor/look.cpp)
  target_link_libraries(blit_schematic_test PRIVATE blit_core blit_view blit_syntax)
  add_test(NAME schematicread COMMAND blit_schematic_test)
  # yosys asked by the design's views: what it can read asked once a machine, VHDL, what fails (tests/hdlyosys_test.cpp).
  add_executable(blit_hdlyosys_test tests/hdlyosys_test.cpp src/editor/netlist.cpp src/editor/hdlyosys.cpp src/editor/engine.cpp src/editor/hdlindex.cpp src/editor/vhdlindex.cpp src/editor/hdlexpr.cpp src/editor/hdltokens.cpp)
  target_link_libraries(blit_hdlyosys_test PRIVATE blit_lsp blit_core)
  add_test(NAME hdlyosys COMMAND blit_hdlyosys_test)
  # A MAT-file's objects that refer to each other (tests/matobjects_test.cpp).
  add_executable(blit_matobjects_test tests/matobjects_test.cpp src/editor/matfile.cpp)
  target_link_libraries(blit_matobjects_test PRIVATE blit_core ZLIB::ZLIB)
  add_test(NAME matobjects COMMAND blit_matobjects_test)
  # A tab named and completed on Vim's command line (tests/tabnames_test.cpp).
  add_executable(blit_tabnames_test tests/tabnames_test.cpp)
  target_link_libraries(blit_tabnames_test PRIVATE blit_core)
  add_test(NAME tabnames COMMAND blit_tabnames_test)
  # Spelling's languages and Hunspell's dictionaries (tests/spell_test.cpp); on a Mac the system checks.
  if(NOT APPLE)
    add_executable(blit_spell_test tests/spell_test.cpp src/editor/spell.cpp)
    target_link_libraries(blit_spell_test PRIVATE blit_core blit_hunspell)
    add_test(NAME spell COMMAND blit_spell_test)
  endif()
  # An animated PNG's frames put together (tests/apng_test.cpp); on a Mac the system does that.
  if(NOT APPLE)
    add_executable(blit_apng_test tests/apng_test.cpp)
    target_link_libraries(blit_apng_test PRIVATE blit_gpu ZLIB::ZLIB)
    add_test(NAME apng COMMAND blit_apng_test)
    # A GPU that stops answering, a window's images that cannot be made (tests/gpufail_test.cpp: Vulkan's functions stood in for).
    add_executable(blit_gpufail_test tests/gpufail_test.cpp)
    target_link_libraries(blit_gpufail_test PRIVATE blit_gpu ${CMAKE_DL_LIBS})
    add_test(NAME gpufail COMMAND blit_gpufail_test ${CMAKE_SOURCE_DIR}/shaders/gen)
  endif()
  # What a debugger says, read: values, names, signals, threads, DAP's answers (tests/debugtext_test.cpp).
  add_executable(blit_debugtext_test tests/debugtext_test.cpp src/editor/debugtext.cpp src/editor/custominsn.cpp src/editor/custominsnsets.cpp)
  target_link_libraries(blit_debugtext_test PRIVATE blit_core)
  add_test(NAME debugtext COMMAND blit_debugtext_test)
  # What is looked at before a debugger starts: a program's and a core's own words, whole or made up, and a folder's sources (tests/programlook_test.cpp).
  add_executable(blit_programlook_test tests/programlook_test.cpp src/editor/programlook.cpp)
  target_link_libraries(blit_programlook_test PRIVATE blit_core)
  add_test(NAME programlook COMMAND blit_programlook_test)
  # JavaScript and TypeScript projects: Vitest's and Jest's tests and reports, their packages, Node's debugger (tests/jstests_test.cpp).
  add_executable(blit_jstests_test tests/jstests_test.cpp src/editor/jstests.cpp src/editor/jsproject.cpp src/editor/langdebug.cpp src/editor/tests.cpp src/editor/trust.cpp)
  target_link_libraries(blit_jstests_test PRIVATE blit_core)
  add_test(NAME jstests COMMAND blit_jstests_test)
  # Programs' precision checked: Herbgrind's report read, Verrou driven run by
  # run, and what is said of a line (tests/precision_test.cpp, tests/precision/).
  add_executable(blit_precision_test tests/precision_test.cpp src/editor/precision.cpp src/editor/precisionherbgrind.cpp
    src/editor/precisionverrou.cpp src/editor/precisionview.cpp)
  target_link_libraries(blit_precision_test PRIVATE blit_core)
  add_test(NAME precision COMMAND blit_precision_test WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # Races between the CPU and the GPU: what kernels do read from their code, the
  # recorder's report and Scabbard's, the wait each pair is missing, a run's files.
  add_executable(blit_gpurace_test tests/gpurace_test.cpp src/editor/gpurace.cpp src/editor/gpuracerun.cpp src/editor/gpuracescab.cpp src/editor/pgo.cpp)
  target_link_libraries(blit_gpurace_test PRIVATE blit_core)
  target_include_directories(blit_gpurace_test PRIVATE ${CMAKE_BINARY_DIR})
  add_dependencies(blit_gpurace_test blit_embed_lists)
  add_test(NAME gpuraceparse COMMAND blit_gpurace_test WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # Results in lower precisions: each format's rounding against NumPy's and ml_dtypes' (tests/arrayformats_test.cpp, tests/numformats/).
  add_executable(blit_arrayformats_test tests/arrayformats_test.cpp src/editor/arrayformats.cpp src/editor/arraycmp.cpp src/editor/numformat.cpp)
  target_link_libraries(blit_arrayformats_test PRIVATE blit_core)
  add_test(NAME arrayformats COMMAND blit_arrayformats_test WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # The first step whose result changes between runs, read from its script's output (tests/stepcheck_test.cpp, tests/steps/).
  add_executable(blit_stepcheck_test tests/stepcheck_test.cpp src/editor/stepcheck.cpp src/editor/numformat.cpp)
  target_link_libraries(blit_stepcheck_test PRIVATE blit_core)
  target_include_directories(blit_stepcheck_test PRIVATE ${CMAKE_BINARY_DIR})
  add_dependencies(blit_stepcheck_test blit_embed_lists)
  add_test(NAME stepchecktext COMMAND blit_stepcheck_test WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # MPI programs by rank: launchers, their labelled output, where the ranks wait and who for, a value across them (tests/mpiranks_test.cpp).
  add_executable(blit_mpiranks_test tests/mpiranks_test.cpp src/editor/mpilaunch.cpp src/editor/mpioutput.cpp src/editor/mpiwait.cpp src/editor/mpivalues.cpp)
  target_link_libraries(blit_mpiranks_test PRIVATE blit_core)
  add_test(NAME mpiranks COMMAND blit_mpiranks_test)
  # Specifications' checkers read: Quint, TLC, Apalache and Alloy played back,
  # the report's tab and its diagram (tests/spec_test.cpp, tests/specs/).
  add_executable(blit_spec_test tests/spec_test.cpp src/editor/spec.cpp src/editor/specalloy.cpp src/editor/specquint.cpp src/editor/spectla.cpp
    src/editor/specpath.cpp src/editor/specview.cpp src/editor/xmltree.cpp src/editor/raster.cpp src/editor/markdown.cpp ${BLIT_DIAGRAM_LANGUAGES})
  target_link_libraries(blit_spec_test PRIVATE blit_core)
  add_test(NAME spec COMMAND blit_spec_test WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # A recorded run read as a specification's steps, from a log, a trace and a
  # wave, and held against it, the checkers played back (tests/specrun_test.cpp).
  add_executable(blit_specrun_test tests/specrun_test.cpp src/editor/specrun.cpp src/editor/specpath.cpp src/editor/spec.cpp src/editor/specalloy.cpp src/editor/specquint.cpp
    src/editor/spectla.cpp src/editor/specview.cpp src/editor/xmltree.cpp src/editor/raster.cpp src/editor/markdown.cpp src/editor/logtable.cpp src/editor/logread.cpp
    src/editor/timebus.cpp src/editor/traceindex.cpp src/editor/tracereaders.cpp src/editor/traceperfetto.cpp src/editor/sysview.cpp ${BLIT_DIAGRAM_LANGUAGES})
  target_link_libraries(blit_specrun_test PRIVATE blit_core)
  add_test(NAME specrun COMMAND blit_specrun_test WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # Valgrind's XML read as problems (tests/valgrind_test.cpp).
  add_executable(blit_valgrind_test tests/valgrind_test.cpp src/editor/valgrind.cpp src/editor/xmltree.cpp)
  target_link_libraries(blit_valgrind_test PRIVATE blit_core)
  add_test(NAME valgrind COMMAND blit_valgrind_test)
  # A Python project's lock files' pins, its distributions' names (tests/pydeps_test.cpp).
  add_executable(blit_pydeps_test tests/pydeps_test.cpp src/editor/pydeps.cpp)
  target_link_libraries(blit_pydeps_test PRIVATE blit_core)
  add_test(NAME pydeps COMMAND blit_pydeps_test)
  # Keys and tokens in a diff, and gitleaks' report (tests/secretscan_test.cpp).
  add_executable(blit_secretscan_test tests/secretscan_test.cpp src/editor/secretscan.cpp src/editor/patchfiles.cpp)
  target_link_libraries(blit_secretscan_test PRIVATE blit_lsp blit_core)
  add_test(NAME secretscan COMMAND blit_secretscan_test)
  # Secrets drawn masked: what of a line to hide (tests/redact_test.cpp).
  add_executable(blit_redact_test tests/redact_test.cpp src/editor/redact.cpp src/editor/secretscan.cpp src/editor/patchfiles.cpp)
  target_link_libraries(blit_redact_test PRIVATE blit_lsp blit_core)
  add_test(NAME redact COMMAND blit_redact_test)
  # A file's text as it opens: long lines, mixed line ends, invisible characters (tests/textscan_test.cpp).
  add_executable(blit_textscan_test tests/textscan_test.cpp src/editor/textscan.cpp)
  target_link_libraries(blit_textscan_test PRIVATE blit_base)
  add_test(NAME textscan COMMAND blit_textscan_test)
  # The reference slot's list: pinned, cycled, unpinned, kept as a session's lines (tests/refslot_test.cpp).
  add_executable(blit_refslot_test tests/refslot_test.cpp src/editor/refslot.cpp)
  target_link_libraries(blit_refslot_test PRIVATE blit_base)
  add_test(NAME refslot COMMAND blit_refslot_test)
  # The splits' sizes, those locked too (tests/splittree_test.cpp), and layout undo's steps and plans (tests/layouthistory_test.cpp).
  add_executable(blit_splittree_test tests/splittree_test.cpp src/editor/splittree.cpp)
  target_link_libraries(blit_splittree_test PRIVATE blit_core)
  add_test(NAME splittree COMMAND blit_splittree_test)
  add_executable(blit_layouthistory_test tests/layouthistory_test.cpp src/editor/layouthistory.cpp src/editor/splittree.cpp)
  target_link_libraries(blit_layouthistory_test PRIVATE blit_core)
  add_test(NAME layouthistory COMMAND blit_layouthistory_test)
  # What a use of a name does with it, and the next of a kind (tests/usekind_test.cpp).
  add_executable(blit_usekind_test tests/usekind_test.cpp src/editor/usekind.cpp)
  target_link_libraries(blit_usekind_test PRIVATE blit_base)
  add_test(NAME usekind COMMAND blit_usekind_test)
  # The outline's filter: visibility by language, what is kept, its lines (tests/symbolfilter_test.cpp).
  add_executable(blit_symbolfilter_test tests/symbolfilter_test.cpp src/editor/symbolfilter.cpp)
  target_include_directories(blit_symbolfilter_test PRIVATE src/editor)
  target_link_libraries(blit_symbolfilter_test PRIVATE blit_lsp)
  add_test(NAME symbolfilter COMMAND blit_symbolfilter_test)
  # Tokens kept in the keychain (through tests/fake-secret-tool.sh) and
  # handed to a program in its environment, not its arguments (tests/tokens_test.cpp).
  add_executable(blit_tokens_test tests/tokens_test.cpp src/editor/tokens.cpp src/editor/secret.cpp)
  target_link_libraries(blit_tokens_test PRIVATE blit_core)
  target_compile_definitions(blit_tokens_test PRIVATE BLIT_FAKE_SECRET_TOOL="${CMAKE_SOURCE_DIR}/tests/fake-secret-tool.sh")
  add_test(NAME tokens COMMAND blit_tokens_test)
  # GitHub Actions workflows' jobs, actionlint's and act's commands (tests/ghactions_test.cpp).
  add_executable(blit_ghactions_test tests/ghactions_test.cpp src/editor/ghactions.cpp)
  target_link_libraries(blit_ghactions_test PRIVATE blit_core)
  add_test(NAME ghactions COMMAND blit_ghactions_test)
  # osv-scanner's and pip-audit's reports, a package's line (tests/vulnscan_test.cpp).
  add_executable(blit_vulnscan_test tests/vulnscan_test.cpp src/editor/vulnscan.cpp)
  target_link_libraries(blit_vulnscan_test PRIVATE blit_lsp blit_core)
  add_test(NAME vulnscan COMMAND blit_vulnscan_test ${CMAKE_SOURCE_DIR}/tests/vulnscan)
  # Tests' expected files that changed, and C++ tests where they are defined (tests/goldenfiles_test.cpp).
  add_executable(blit_goldenfiles_test tests/goldenfiles_test.cpp src/editor/goldenfiles.cpp src/editor/changepick.cpp src/editor/git.cpp src/editor/conflictread.cpp src/editor/jj.cpp src/editor/tests.cpp src/editor/cargotests.cpp src/editor/gotests.cpp src/editor/bazeltests.cpp src/editor/bazel.cpp src/editor/checkfail.cpp src/editor/dejagnutests.cpp src/editor/littests.cpp src/editor/trust.cpp)
  target_link_libraries(blit_goldenfiles_test PRIVATE blit_core)
  add_test(NAME goldenfiles COMMAND blit_goldenfiles_test)
  # A Jujutsu repository read from what jj prints, and Git's and Jujutsu's actions side by side (tests/jjread_test.cpp).
  add_executable(blit_jjread_test tests/jjread_test.cpp src/editor/jj.cpp src/editor/vcs.cpp src/editor/git.cpp src/editor/conflictread.cpp)
  target_link_libraries(blit_jjread_test PRIVATE blit_core)
  add_test(NAME jjread COMMAND blit_jjread_test)
  # The list every Git question for a commit, a branch or a tag asks with (tests/revisions_test.cpp).
  add_executable(blit_revisions_test tests/revisions_test.cpp src/editor/revisions.cpp src/editor/vcs.cpp src/editor/jj.cpp src/editor/git.cpp src/editor/conflictread.cpp)
  target_link_libraries(blit_revisions_test PRIVATE blit_core)
  add_test(NAME revisions COMMAND blit_revisions_test)
  # Binary messages as trees: CBOR, MessagePack, Protocol Buffers, Kaitai's descriptions (tests/msgtree_test.cpp), YAML (tests/yaml_test.cpp).
  add_executable(blit_msgtree_test tests/msgtree_test.cpp src/editor/msgtree.cpp src/editor/msgcbor.cpp src/editor/msgpack.cpp src/editor/msgproto.cpp src/editor/protofile.cpp
    src/editor/ksyexpr.cpp src/editor/ksyfile.cpp src/editor/ksyread.cpp)
  target_link_libraries(blit_msgtree_test PRIVATE blit_core ZLIB::ZLIB)
  add_test(NAME msgtree COMMAND blit_msgtree_test ${CMAKE_SOURCE_DIR}/tests/messages)
  add_executable(blit_yaml_test tests/yaml_test.cpp)
  target_link_libraries(blit_yaml_test PRIVATE blit_base)
  add_test(NAME yaml COMMAND blit_yaml_test)
  # Which test a report's outcome, a command's output or a definition is; one file's coverage from two reports (tests/testmatch_test.cpp).
  add_executable(blit_testmatch_test tests/testmatch_test.cpp src/editor/testmatch.cpp src/editor/tests.cpp src/editor/cargotests.cpp src/editor/gotests.cpp src/editor/bazeltests.cpp src/editor/bazel.cpp src/editor/checkfail.cpp src/editor/dejagnutests.cpp src/editor/littests.cpp src/editor/trust.cpp)
  target_link_libraries(blit_testmatch_test PRIVATE blit_core)
  add_test(NAME testmatch COMMAND blit_testmatch_test)
  # What the Tests tab lists, in what order, and what of a row fits (tests/testrows_test.cpp).
  add_executable(blit_testrows_test tests/testrows_test.cpp)
  target_link_libraries(blit_testrows_test PRIVATE blit_core)
  target_include_directories(blit_testrows_test PRIVATE src/editor)
  add_test(NAME testrows COMMAND blit_testrows_test)
  # unittest's tests listed where pytest is not installed (tests/unittests_test.cpp).
  add_executable(blit_unittests_test tests/unittests_test.cpp src/editor/unittests.cpp src/editor/tests.cpp src/editor/cargotests.cpp src/editor/gotests.cpp src/editor/bazeltests.cpp src/editor/bazel.cpp src/editor/checkfail.cpp src/editor/dejagnutests.cpp src/editor/littests.cpp src/editor/trust.cpp)
  target_link_libraries(blit_unittests_test PRIVATE blit_core)
  add_test(NAME unittests COMMAND blit_unittests_test)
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
  add_executable(blit_hdlpkg_test tests/hdlpkg_test.cpp src/editor/hdlpkg.cpp)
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
  # The one reader and writer each of zlib's streams, entities, commented JSON and .npy (tests/formats_test.cpp).
  add_executable(blit_formats_test tests/formats_test.cpp)
  target_link_libraries(blit_formats_test PRIVATE blit_core ZLIB::ZLIB)
  add_test(NAME formats COMMAND blit_formats_test)
  # CMSIS-Pack: the index, a description, what is taken out of a pack (tests/packs_test.cpp).
  add_executable(blit_packs_test tests/packs_test.cpp src/editor/packs.cpp src/editor/xmltree.cpp)
  target_link_libraries(blit_packs_test PRIVATE blit_archive blit_core)
  add_test(NAME packs COMMAND blit_packs_test)
  # blit's own folder for temporary files (tests/privatetmp_test.cpp).
  add_executable(blit_privatetmp_test tests/privatetmp_test.cpp)
  target_link_libraries(blit_privatetmp_test PRIVATE blit_core)
  add_test(NAME privatetmp COMMAND blit_privatetmp_test)
  # SPICE: ngspice's raw files, the VCD, the page (tests/spice_test.cpp).
  add_executable(blit_spice_test tests/spice_test.cpp src/editor/spice.cpp)
  target_link_libraries(blit_spice_test PRIVATE blit_core)
  add_test(NAME spice COMMAND blit_spice_test ${CMAKE_SOURCE_DIR}/tests/spice)
  # KiCad: the schematic's nets as kicad-cli's, the pins against an .ioc (tests/kicad_test.cpp).
  add_executable(blit_kicad_test tests/kicad_test.cpp src/editor/kicad.cpp src/editor/boardsketch.cpp src/editor/boardshapes.cpp src/editor/raster.cpp src/editor/diagram.cpp src/editor/flowchart.cpp src/editor/classdiagram.cpp src/editor/sequence.cpp src/editor/pie.cpp src/editor/gantt.cpp src/editor/mindmap.cpp src/editor/wavedrom.cpp src/editor/timingcheck.cpp ${BLIT_DIAGRAM_LANGUAGES} src/editor/markdown.cpp src/editor/look.cpp)
  target_link_libraries(blit_kicad_test PRIVATE blit_core blit_view blit_syntax)
  add_test(NAME kicad COMMAND blit_kicad_test ${CMAKE_SOURCE_DIR}/tests/kicad)
  # KiCad's layout and sheets drawn, a signal's way over them, firmware pins, the link with a running KiCad (tests/kicadprobe_test.cpp).
  add_executable(blit_kicadprobe_test tests/kicadprobe_test.cpp src/editor/kicad.cpp src/editor/kicadpcb.cpp src/editor/boardsketch.cpp src/editor/boardshapes.cpp src/editor/signalchain.cpp src/editor/fwpins.cpp src/editor/kicadlink.cpp src/editor/loopback.cpp src/editor/flowpage.cpp src/editor/raster.cpp src/editor/diagram.cpp src/editor/flowchart.cpp src/editor/classdiagram.cpp src/editor/sequence.cpp src/editor/pie.cpp src/editor/gantt.cpp src/editor/mindmap.cpp src/editor/wavedrom.cpp src/editor/timingcheck.cpp ${BLIT_DIAGRAM_LANGUAGES} src/editor/markdown.cpp src/editor/look.cpp)
  target_link_libraries(blit_kicadprobe_test PRIVATE blit_core blit_view blit_syntax)
  add_test(NAME kicadprobe COMMAND blit_kicadprobe_test ${CMAKE_SOURCE_DIR}/tests/kicad/led)
  # Devicetrees read, their pins and the clashes of an overlay, the trees of a folder, the pins against a schematic (tests/dtread_test.cpp).
  add_executable(blit_dtread_test tests/dtread_test.cpp src/editor/devicetree.cpp src/editor/dtpins.cpp src/editor/dtpinrules.cpp src/editor/dtfind.cpp src/editor/dtassign.cpp src/editor/dtpinload.cpp src/editor/dtschematic.cpp src/editor/dtview.cpp src/editor/chipexpr.cpp src/editor/chipviews.cpp src/editor/zephyrproj.cpp src/editor/kicad.cpp src/editor/boardsketch.cpp src/editor/boardshapes.cpp src/editor/signalchain.cpp src/editor/flowpage.cpp src/editor/raster.cpp src/editor/diagram.cpp src/editor/flowchart.cpp src/editor/classdiagram.cpp src/editor/sequence.cpp src/editor/pie.cpp src/editor/gantt.cpp src/editor/mindmap.cpp src/editor/wavedrom.cpp src/editor/timingcheck.cpp ${BLIT_DIAGRAM_LANGUAGES} src/editor/markdown.cpp src/editor/look.cpp)
  target_link_libraries(blit_dtread_test PRIVATE blit_core blit_view blit_syntax)
  add_test(NAME dtread COMMAND blit_dtread_test ${CMAKE_SOURCE_DIR}/tests/devicetree)
  # What each pin is for: a CubeMX project's, a Zephyr build's, the sources' names and the constraints in one list, against the GPIO registers (tests/pinuse_test.cpp)
  add_executable(blit_pinuse_test tests/pinuse_test.cpp src/editor/devicetree.cpp src/editor/dtpins.cpp src/editor/dtpinrules.cpp src/editor/dtfind.cpp src/editor/dtpinload.cpp src/editor/pinuse.cpp src/editor/pinproject.cpp src/editor/pinlist.cpp src/editor/embcheck.cpp src/editor/fwpins.cpp src/editor/pins.cpp src/editor/simrun.cpp src/editor/dtschematic.cpp src/editor/dtview.cpp src/editor/chipexpr.cpp src/editor/chipviews.cpp src/editor/zephyrproj.cpp src/editor/kicad.cpp src/editor/boardsketch.cpp src/editor/boardshapes.cpp src/editor/signalchain.cpp src/editor/flowpage.cpp src/editor/raster.cpp src/editor/diagram.cpp src/editor/flowchart.cpp src/editor/classdiagram.cpp src/editor/sequence.cpp src/editor/pie.cpp src/editor/gantt.cpp src/editor/mindmap.cpp src/editor/wavedrom.cpp src/editor/timingcheck.cpp ${BLIT_DIAGRAM_LANGUAGES} src/editor/markdown.cpp src/editor/look.cpp)
  target_link_libraries(blit_pinuse_test PRIVATE blit_core blit_view blit_syntax)
  add_test(NAME pinuse COMMAND blit_pinuse_test)
  # Simulated boards: a board's Renode platform made from its devicetree (tests/simboard_test.cpp), board scripts read
  # (tests/simscript_test.cpp), planned and run with no simulator (tests/boardrun_test.cpp).
  add_executable(blit_simboard_test tests/simboard_test.cpp src/editor/simboard.cpp src/editor/simmodels.cpp src/editor/devicetree.cpp src/editor/dtfind.cpp src/editor/zephyrproj.cpp)
  target_link_libraries(blit_simboard_test PRIVATE blit_core)
  add_test(NAME simboard COMMAND blit_simboard_test ${CMAKE_SOURCE_DIR}/tests/boardsim)
  add_executable(blit_simscript_test tests/simscript_test.cpp src/editor/simscript.cpp)
  target_link_libraries(blit_simscript_test PRIVATE blit_core)
  add_test(NAME simscript COMMAND blit_simscript_test)
  add_executable(blit_boardrun_test tests/boardrun_test.cpp src/editor/boardrun.cpp src/editor/boardsim.cpp src/editor/simscript.cpp src/editor/simlink.cpp src/editor/simrenode.cpp src/editor/simqemu.cpp src/editor/gdbpacket.cpp src/editor/boarddebug.cpp src/editor/loopback.cpp src/editor/toolchains.cpp src/editor/simboard.cpp src/editor/simmodels.cpp src/editor/devicetree.cpp src/editor/dtfind.cpp src/editor/zephyrproj.cpp)
  target_link_libraries(blit_boardrun_test PRIVATE blit_core)
  target_include_directories(blit_boardrun_test PRIVATE ${CMAKE_BINARY_DIR})
  add_dependencies(blit_boardrun_test blit_embed_lists)
  add_test(NAME boardrun COMMAND blit_boardrun_test ${CMAKE_SOURCE_DIR}/tests/boardsim)
  # CPU energy (RAPL): perf stat's lines, the page (tests/rapl_test.cpp).
  add_executable(blit_rapl_test tests/rapl_test.cpp src/editor/rapl.cpp)
  target_link_libraries(blit_rapl_test PRIVATE blit_core)
  add_test(NAME rapl COMMAND blit_rapl_test)
  # Counter groups: LIKWID's and perf's lists and readings, the page (tests/countergroups_test.cpp).
  add_executable(blit_countergroups_test tests/countergroups_test.cpp src/editor/countergroups.cpp)
  target_link_libraries(blit_countergroups_test PRIVATE blit_core)
  add_test(NAME countergroups COMMAND blit_countergroups_test)
  # The CPU's roofline: what is counted on five makes of CPU, the ceilings, the chart (tests/cpuroof_test.cpp).
  add_executable(blit_cpuroof_test tests/cpuroof_test.cpp src/editor/cpuroof.cpp src/editor/cpuroofbench.cpp src/editor/countergroups.cpp src/editor/chart.cpp)
  target_link_libraries(blit_cpuroof_test PRIVATE blit_core blit_view)
  add_test(NAME cpuroof COMMAND blit_cpuroof_test)
  # Which memory node allocations land on: the sampler's log, the page (tests/memplace_test.cpp).
  add_executable(blit_memplace_test tests/memplace_test.cpp src/editor/memplace.cpp src/editor/markdown.cpp)
  target_link_libraries(blit_memplace_test PRIVATE blit_core blit_view blit_syntax)
  add_test(NAME memplace COMMAND blit_memplace_test)
  # Rust: Cargo.toml, cargo test's and cargo-nextest's lists, runs and reports, rustc's errors, the debuggers' scripts for its types (tests/cargo_test.cpp).
  add_executable(blit_cargo_test tests/cargo_test.cpp src/editor/cargo.cpp src/editor/cargotests.cpp src/editor/gotests.cpp src/editor/checkfail.cpp src/editor/dejagnutests.cpp src/editor/littests.cpp src/editor/tests.cpp src/editor/debugformat.cpp)
  target_link_libraries(blit_cargo_test PRIVATE blit_core)
  add_test(NAME cargo COMMAND blit_cargo_test)
  # Go: go test's lists, runs and output, the tests in a file (tests/gotests_test.cpp).
  add_executable(blit_gotests_test tests/gotests_test.cpp src/editor/cargotests.cpp src/editor/gotests.cpp src/editor/checkfail.cpp src/editor/dejagnutests.cpp src/editor/littests.cpp src/editor/tests.cpp)
  target_link_libraries(blit_gotests_test PRIVATE blit_core)
  add_test(NAME gotests COMMAND blit_gotests_test)
  # What Run does and where, in words, and the task a target's switch takes (tests/destination_test.cpp).
  add_executable(blit_destination_test tests/destination_test.cpp src/editor/destination.cpp src/editor/fpgaresults.cpp src/editor/flash.cpp src/editor/probes.cpp src/editor/fpgaboards.cpp src/editor/fpgaboarddata.cpp src/editor/mcuboards.cpp src/editor/mcuboarddata.cpp src/editor/zephyrproj.cpp)
  target_link_libraries(blit_destination_test PRIVATE blit_core)
  add_test(NAME destinationwords COMMAND blit_destination_test)
  # CMake's and Meson's targets, those a file is built into, Meson's choices in its commands (tests/buildtargets_test.cpp).
  add_executable(blit_buildtargets_test tests/buildtargets_test.cpp src/editor/buildtargets.cpp)
  target_link_libraries(blit_buildtargets_test PRIVATE blit_core)
  add_test(NAME buildtargets COMMAND blit_buildtargets_test)
  # Bazel: BUILD files, aquery as a compile database, its tests listed, run and read; Spack's environments (tests/bazel_test.cpp, tests/bazel).
  add_executable(blit_bazel_test tests/bazel_test.cpp src/editor/bazel.cpp src/editor/bazeltests.cpp src/editor/spack.cpp src/editor/tests.cpp)
  target_link_libraries(blit_bazel_test PRIVATE blit_core)
  add_test(NAME bazel COMMAND blit_bazel_test ${CMAKE_SOURCE_DIR}/tests/bazel)
  # Compilers' test suites: lit with FileCheck, DejaGnu with GCC's directives, as the real tools printed them (tests/suites_test.cpp, tests/suites).
  add_executable(blit_suites_test tests/suites_test.cpp src/editor/checkfail.cpp src/editor/dejagnutests.cpp src/editor/littests.cpp)
  target_link_libraries(blit_suites_test PRIVATE blit_core)
  add_test(NAME suites COMMAND blit_suites_test ${CMAKE_SOURCE_DIR}/tests/suites)
  # GPU debuggers and checkers: sessions recorded with rocgdb and cuda-gdb, compute-sanitizer's reports (tests/gpudebug_test.cpp, tests/gpu).
  add_executable(blit_gpudebug_test tests/gpudebug_test.cpp src/editor/gpucheck.cpp src/editor/gpudebug.cpp src/editor/gpuwaves.cpp)
  target_link_libraries(blit_gpudebug_test PRIVATE blit_core)
  add_test(NAME gpudebug COMMAND blit_gpudebug_test ${CMAKE_SOURCE_DIR}/tests/gpu)
  # Mutation testing: mutmut's results, mutation-testing-elements reports (tests/mutation_test.cpp).
  add_executable(blit_mutation_test tests/mutation_test.cpp src/editor/mutation.cpp)
  target_link_libraries(blit_mutation_test PRIVATE blit_core blit_lsp)
  add_test(NAME mutation COMMAND blit_mutation_test ${CMAKE_SOURCE_DIR}/tests/mutation)
  # ESP32 secure boot and flash encryption (tests/secboot_test.cpp).
  add_executable(blit_secboot_test tests/secboot_test.cpp src/editor/secboot.cpp)
  target_link_libraries(blit_secboot_test PRIVATE blit_core)
  add_test(NAME secboot COMMAND blit_secboot_test)
  # Which interrupts and tasks share which globals (tests/irqshare_test.cpp).
  add_executable(blit_irqshare_test tests/irqshare_test.cpp src/editor/irqshare.cpp src/editor/threadcalls.cpp)
  target_link_libraries(blit_irqshare_test PRIVATE blit_core)
  add_test(NAME irqshare COMMAND blit_irqshare_test)
  # LaTeX and Typst: roots, builds, SyncTeX read, their problems (tests/tex_test.cpp).
  add_executable(blit_tex_test tests/tex_test.cpp src/editor/tex.cpp)
  target_link_libraries(blit_tex_test PRIVATE blit_syntax blit_core)
  add_test(NAME tex COMMAND blit_tex_test)
  # A file's lines sent to a serial port one at a time (tests/linepace_test.cpp).
  add_executable(blit_linepace_test tests/linepace_test.cpp src/editor/linepace.cpp)
  target_link_libraries(blit_linepace_test PRIVATE blit_core)
  target_include_directories(blit_linepace_test PRIVATE src/editor)
  add_test(NAME linepace COMMAND blit_linepace_test)
  # A PPK2 recording's energy, read in pieces (tests/energy_test.cpp).
  add_executable(blit_energy_test tests/energy_test.cpp src/editor/energy.cpp)
  target_link_libraries(blit_energy_test PRIVATE blit_core)
  add_test(NAME energy COMMAND blit_energy_test)
  # Text and links put into Markdown, read back by blit's own reader (tests/mdtext_test.cpp).
  add_executable(blit_mdtext_test tests/mdtext_test.cpp src/editor/markdown.cpp src/editor/look.cpp fuzz/nodiagram.cpp)
  target_link_libraries(blit_mdtext_test PRIVATE blit_core)
  add_test(NAME mdtext COMMAND blit_mdtext_test)
  # Tables of contents and links to headings in Markdown (tests/mdcontents_test.cpp).
  add_executable(blit_mdcontents_test tests/mdcontents_test.cpp src/editor/mdcontents.cpp src/editor/markdown.cpp src/editor/look.cpp fuzz/nodiagram.cpp)
  target_link_libraries(blit_mdcontents_test PRIVATE blit_core)
  add_test(NAME mdcontents COMMAND blit_mdcontents_test)
  # A "# %%" script's cells as an outline (tests/celloutline_test.cpp).
  add_executable(blit_celloutline_test tests/celloutline_test.cpp src/editor/celloutline.cpp src/editor/mdcontents.cpp src/editor/notebook.cpp src/editor/markdown.cpp src/editor/look.cpp fuzz/nodiagram.cpp)
  target_link_libraries(blit_celloutline_test PRIVATE blit_core)
  add_test(NAME celloutline COMMAND blit_celloutline_test)
  # Files fetched for blit itself, kept whole or not at all (tests/webget_test.cpp).
  add_executable(blit_webget_test tests/webget_test.cpp)
  target_link_libraries(blit_webget_test PRIVATE blit_core)
  add_test(NAME webget COMMAND blit_webget_test)
  # SystemVerilog's packed structs, and the numbers their fields are shown for (tests/bitfields_test.cpp).
  add_executable(blit_bitfields_test tests/bitfields_test.cpp src/editor/bitfields.cpp src/editor/svd.cpp src/editor/xmltree.cpp)
  target_link_libraries(blit_bitfields_test PRIVATE blit_core)
  add_test(NAME bitfields COMMAND blit_bitfields_test)
  # Vitis HLS's reports, projects and steps (tests/hls_test.cpp).
  add_executable(blit_hls_test tests/hls_test.cpp src/editor/hls.cpp src/editor/tclsession.cpp src/editor/childlink.cpp)
  target_link_libraries(blit_hls_test PRIVATE blit_core)
  add_test(NAME hls COMMAND blit_hls_test ${CMAKE_SOURCE_DIR}/tests/hls)
  # HLS schedules, Vitis HLS's and Bambu's: read, their loops, what holds each operation, drawn (tests/hlsschedule_test.cpp).
  add_executable(blit_hlsschedule_test tests/hlsschedule_test.cpp src/editor/hlsschedule.cpp src/editor/hlsschedvitis.cpp src/editor/hlsschedbambu.cpp src/editor/hlsschedguess.cpp src/editor/diagramtab.cpp src/editor/chart.cpp src/editor/numbuf.cpp src/editor/raster.cpp src/editor/diagram.cpp src/editor/flowchart.cpp src/editor/classdiagram.cpp src/editor/sequence.cpp src/editor/pie.cpp src/editor/gantt.cpp src/editor/mindmap.cpp src/editor/wavedrom.cpp src/editor/timingcheck.cpp ${BLIT_DIAGRAM_LANGUAGES} src/editor/markdown.cpp src/editor/look.cpp)
  target_link_libraries(blit_hlsschedule_test PRIVATE blit_core blit_view blit_syntax)
  add_test(NAME hlsscheduleread COMMAND blit_hlsschedule_test ${CMAKE_SOURCE_DIR}/tests/hls/schedule)
  # Triton's cache, and its kernels' stages for AMD's and NVIDIA's GPUs from a Python line to its instructions (tests/triton_test.cpp).
  add_executable(blit_triton_test tests/triton_test.cpp src/editor/triton.cpp src/editor/gpucode.cpp src/editor/gpuamd.cpp src/editor/gpuamdflow.cpp src/editor/gpuflow.cpp src/editor/gpunvidia.cpp src/editor/gpunvidiaflow.cpp src/editor/gpukit.cpp src/editor/isa.cpp src/editor/asm.cpp src/editor/ir.cpp src/editor/ircompilers.cpp src/editor/irllvm.cpp src/editor/irmlir.cpp)
  target_link_libraries(blit_triton_test PRIVATE blit_syntax blit_lsp)
  add_test(NAME triton COMMAND blit_triton_test ${CMAKE_SOURCE_DIR}/tests/gpu/triton)
  # Proton's profiles, in each form it writes them (tests/proton_test.cpp).
  add_executable(blit_proton_test tests/proton_test.cpp src/editor/proton.cpp)
  target_link_libraries(blit_proton_test PRIVATE blit_core)
  add_test(NAME proton COMMAND blit_proton_test)
  # Arrays compared, kernel tuning sweeps, rocprofv3's CSV across ranks (tests/gpumore_test.cpp).
  add_executable(blit_gpumore_test tests/gpumore_test.cpp src/editor/arraycmp.cpp src/editor/numformat.cpp src/editor/gpukit.cpp src/editor/gpucode.cpp src/editor/gpuamd.cpp src/editor/gpuamdflow.cpp src/editor/gpuflow.cpp src/editor/isa.cpp src/editor/asm.cpp src/editor/tracecsv.cpp src/editor/gpulinks.cpp src/editor/graphfold.cpp src/editor/traceview.cpp src/editor/traceindex.cpp src/editor/gpuplace.cpp)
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
  add_executable(blit_sv_test tests/sv_test.cpp src/editor/svconfig.cpp src/editor/svregress.cpp src/editor/svlog.cpp src/editor/svcov.cpp src/editor/svcovreport.cpp src/editor/svuvm.cpp src/editor/svreg.cpp src/editor/svxtrace.cpp src/editor/filelist.cpp src/editor/hdlindex.cpp src/editor/vhdlindex.cpp src/editor/hdlexpr.cpp src/editor/hdltokens.cpp src/editor/rtlmodel.cpp src/editor/rtlverilog.cpp src/editor/rtlvhdl.cpp src/editor/rtlcheck.cpp src/editor/xmltree.cpp)
  target_link_libraries(blit_sv_test PRIVATE blit_lsp)
  add_test(NAME svparse COMMAND blit_sv_test)
  # Testbenches written from a module's ports and from a dump (tests/tb_test.cpp), and run with the
  # simulators there are (tests/tb_runs.py).
  add_executable(blit_tb_test tests/tb_test.cpp src/editor/tbgen.cpp src/editor/tbreplay.cpp src/editor/hdlindex.cpp src/editor/vhdlindex.cpp src/editor/hdlexpr.cpp src/editor/hdltokens.cpp src/editor/rtlmodel.cpp src/editor/rtlverilog.cpp src/editor/rtlvhdl.cpp src/editor/rtlcheck.cpp)
  target_link_libraries(blit_tb_test PRIVATE blit_core)
  add_test(NAME tbwrite COMMAND blit_tb_test)
  add_test(NAME tbruns COMMAND ${blit_test_home} ${BLIT_PYTHON} ${CMAKE_SOURCE_DIR}/tests/tb_runs.py $<TARGET_FILE:blit_tb_test>)
  # RTL debugged line by line: a source as its compiler sees it (tests/svpre_test.cpp), where it can be
  # stopped (tests/simprobe_test.cpp), what each simulator is built with and answers (tests/simstop_test.cpp),
  # and tests/simdebug's design debugged through blit --sim-dap in each there is (tests/simdebug_runs.py).
  add_executable(blit_svpre_test tests/svpre_test.cpp src/editor/svpre.cpp)
  target_link_libraries(blit_svpre_test PRIVATE blit_lsp blit_core)
  add_test(NAME svpre COMMAND blit_svpre_test)
  add_executable(blit_simprobe_test tests/simprobe_test.cpp src/editor/simprobe.cpp src/editor/simprobevhdl.cpp src/editor/svpre.cpp src/editor/hdltokens.cpp src/editor/hdlexpr.cpp)
  target_link_libraries(blit_simprobe_test PRIVATE blit_lsp blit_core)
  add_test(NAME simprobe COMMAND blit_simprobe_test)
  add_executable(blit_simstop_test tests/simstop_test.cpp src/editor/simstop.cpp src/editor/simbuild.cpp src/editor/simprobe.cpp src/editor/simprobevhdl.cpp src/editor/svpre.cpp src/editor/svconfig.cpp src/editor/filelist.cpp src/editor/hdltokens.cpp src/editor/hdlexpr.cpp)
  target_link_libraries(blit_simstop_test PRIVATE blit_lsp blit_core)
  target_include_directories(blit_simstop_test PRIVATE ${CMAKE_BINARY_DIR})
  add_dependencies(blit_simstop_test blit_embed_lists)
  add_test(NAME simstop COMMAND blit_simstop_test)
  add_test(NAME simdebugruns COMMAND ${blit_test_home} ${BLIT_PYTHON} ${CMAKE_SOURCE_DIR}/tests/simdebug_runs.py $<TARGET_FILE:blit>)
  # Assertions across seeds: each tool's results, the covers that count triggers, the grid.
  add_executable(blit_svchecks_test tests/svchecks_test.cpp src/editor/svchecks.cpp src/editor/svmatrix.cpp src/editor/svtrigger.cpp src/editor/svlog.cpp src/editor/svregress.cpp src/editor/hdltokens.cpp)
  target_link_libraries(blit_svchecks_test PRIVATE blit_lsp)
  add_test(NAME svchecks COMMAND blit_svchecks_test)
  # Coverage: simulators' reports read, runs merged with who reached each bin, databases' tools.
  add_executable(blit_svcov_test tests/svcov_test.cpp src/editor/svcov.cpp src/editor/svcovreport.cpp src/editor/covlines.cpp src/editor/covdb.cpp src/editor/xmltree.cpp src/editor/svmatrix.cpp src/editor/svchecks.cpp src/editor/svtrigger.cpp src/editor/svlog.cpp src/editor/svregress.cpp src/editor/hdltokens.cpp)
  target_link_libraries(blit_svcov_test PRIVATE blit_lsp)
  add_test(NAME svcov COMMAND blit_svcov_test)
  # A project's named configurations: one in use, chosen without a change to the file (tests/namedconfigs_test.cpp).
  add_executable(blit_namedconfigs_test tests/namedconfigs_test.cpp src/editor/svconfig.cpp src/editor/filelist.cpp)
  target_link_libraries(blit_namedconfigs_test PRIVATE blit_lsp blit_core)
  add_test(NAME namedconfigs COMMAND ${blit_test_home} $<TARGET_FILE:blit_namedconfigs_test>)
  # Every file blit reads from .blit, listed and begun from its template (tests/projectfiles_test.cpp; the
  # files' own readers come with blit_shared_lib, below).
  add_executable(blit_projectfiles_test tests/projectfiles_test.cpp src/editor/projectfiles.cpp)
  target_link_libraries(blit_projectfiles_test PRIVATE blit_lsp blit_core blit_lua)
  add_test(NAME projectfileslist COMMAND ${blit_test_home} $<TARGET_FILE:blit_projectfiles_test>)
  # Firmware against the simulated RTL: what blit writes for a run (tests/cosim_test.cpp), and the runs
  # themselves with the simulators and compilers there are (tests/cosim_runs.py).
  add_executable(blit_cosim_test tests/cosim_test.cpp src/editor/cosim.cpp src/editor/svconfig.cpp src/editor/filelist.cpp src/editor/regspace.cpp src/editor/svd.cpp src/editor/svreg.cpp src/editor/xmltree.cpp src/editor/rtlwidth.cpp src/editor/hdlindex.cpp src/editor/vhdlindex.cpp src/editor/hdlexpr.cpp src/editor/hdltokens.cpp src/editor/rtlmodel.cpp src/editor/rtlverilog.cpp src/editor/rtlvhdl.cpp src/editor/rtlcheck.cpp)
  target_link_libraries(blit_cosim_test PRIVATE blit_lsp blit_core)
  target_include_directories(blit_cosim_test PRIVATE ${CMAKE_BINARY_DIR})
  add_dependencies(blit_cosim_test blit_embed_lists)
  add_test(NAME cosimparse COMMAND blit_cosim_test ${CMAKE_SOURCE_DIR}/tests/cosim)
  add_test(NAME cosimruns COMMAND ${blit_test_home} ${BLIT_PYTHON} ${CMAKE_SOURCE_DIR}/tests/cosim_runs.py $<TARGET_FILE:blit_cosim_test>)
  # Board scripts run (blit --board-sim): one fault script for an Arm and a RISC-V board, on a stand-in for Renode
  # and on the simulators there are, with the cross compilers there are (tests/boardsim_runs.py).
  add_test(NAME boardsimruns COMMAND ${blit_test_home} ${BLIT_PYTHON} ${CMAKE_SOURCE_DIR}/tests/boardsim_runs.py $<TARGET_FILE:blit>)
  # A simulator and a board compared: the records, what is left out, the text (tests/simcompare_test.cpp); and
  # `blit --board-compare` on QEMU, with a register planted that differs (tests/simcompare_runs.py).
  add_executable(blit_simcompare_test tests/simcompare_test.cpp src/editor/simcompare.cpp src/editor/gdbtarget.cpp src/editor/gdblink.cpp src/editor/gdbpacket.cpp src/editor/loopback.cpp
      src/editor/chipviews.cpp src/editor/chipdesc.cpp src/editor/chipexpr.cpp src/editor/chiprules.cpp src/editor/corereg.cpp src/editor/regsource.cpp src/editor/svd.cpp src/editor/xmltree.cpp)
  target_link_libraries(blit_simcompare_test PRIVATE blit_core)
  target_include_directories(blit_simcompare_test PRIVATE ${CMAKE_BINARY_DIR})
  add_dependencies(blit_simcompare_test blit_embed_lists)
  add_test(NAME simcompare COMMAND blit_simcompare_test)
  add_test(NAME simcompareruns COMMAND ${blit_test_home} ${BLIT_PYTHON} ${CMAKE_SOURCE_DIR}/tests/simcompare_runs.py $<TARGET_FILE:blit>)
  # The logic run here with its hardware calls on a board: a header's calls and their C (tests/hwlayer_test.cpp),
  # the links' frames and packets (tests/calllink_test.cpp), the build, the calls and their recordings (tests/hostlogic_test.cpp).
  set(BLIT_HOSTLOGIC src/editor/hostlogic.cpp src/editor/hwlayer.cpp src/editor/boardcalls.cpp src/editor/calllink.cpp src/editor/gdblink.cpp src/editor/gdbpacket.cpp src/editor/probemem.cpp src/editor/livewatch.cpp src/editor/loopback.cpp
      src/editor/hwlink.cpp src/editor/ppk2.cpp src/editor/scpi.cpp src/editor/embcheck.cpp src/editor/simrun.cpp src/editor/chipviews.cpp src/editor/chipdesc.cpp src/editor/chipexpr.cpp
      src/editor/chiprules.cpp src/editor/corereg.cpp src/editor/regsource.cpp src/editor/svd.cpp src/editor/xmltree.cpp)
  foreach(name hwlayer calllink hostlogic)
    add_executable(blit_${name}_test tests/${name}_test.cpp ${BLIT_HOSTLOGIC})
    target_link_libraries(blit_${name}_test PRIVATE blit_lsp blit_core)
    target_include_directories(blit_${name}_test PRIVATE ${CMAKE_BINARY_DIR})
    add_dependencies(blit_${name}_test blit_embed_lists)
    add_test(NAME ${name} COMMAND ${blit_test_home} $<TARGET_FILE:blit_${name}_test> ${CMAKE_SOURCE_DIR}/tests/hostlogic)
  endforeach()
  target_sources(blit_calllink_test PRIVATE src/editor/hostlogic/blit_board.c)  # (the board's side itself, played here)
  # A simulation's checkpoints: a design told from its testbench and what has changed in it (tests/checkpoint_test.cpp),
  # and runs saved and restarted with the simulators there are (tests/checkpoint_runs.py).
  add_executable(blit_checkpoint_test tests/checkpoint_test.cpp src/editor/checkpointdesign.cpp src/editor/simcheckpoint.cpp src/editor/vcdsplice.cpp src/editor/svconfig.cpp src/editor/filelist.cpp src/editor/rtlwidth.cpp src/editor/hdlindex.cpp src/editor/vhdlindex.cpp src/editor/hdlexpr.cpp src/editor/hdltokens.cpp src/editor/rtlmodel.cpp src/editor/rtlverilog.cpp src/editor/rtlvhdl.cpp src/editor/rtlcheck.cpp)
  target_link_libraries(blit_checkpoint_test PRIVATE blit_lsp blit_core)
  target_include_directories(blit_checkpoint_test PRIVATE ${CMAKE_BINARY_DIR})
  add_dependencies(blit_checkpoint_test blit_embed_lists)
  add_test(NAME checkpointparse COMMAND blit_checkpoint_test ${CMAKE_SOURCE_DIR}/tests/checkpoint)
  add_test(NAME checkpointruns COMMAND ${blit_test_home} ${BLIT_PYTHON} ${CMAKE_SOURCE_DIR}/tests/checkpoint_runs.py $<TARGET_FILE:blit_checkpoint_test>)

  enable_testing()
  add_test(NAME fuzz COMMAND blit_fuzz 100 600)
  # The inputs that crashed a fuzz target once, each replayed (fuzz/replay.cmake).
  include(fuzz/replay.cmake)
  # The allocation sampler under load, built in (tests/alloc_stress.c): in a
  # sanitizer's build checked by it as it runs, as the rest are.
  if(NOT WIN32)
    add_executable(blit_alloc_stress_test tests/alloc_stress.c src/alloc/blit_alloc.c src/alloc/blit_heapmap.c)
    target_compile_definitions(blit_alloc_stress_test PRIVATE BLIT_ALLOC_NO_INTERPOSE)
    # And the memory nodes of its blocks' pages, by answers made up (tests/alloc_places.c).
    add_executable(blit_alloc_places_test tests/alloc_places.c src/alloc/blit_alloc.c src/alloc/blit_heapmap.c)
    target_compile_definitions(blit_alloc_places_test PRIVATE BLIT_ALLOC_NO_INTERPOSE BLIT_ALLOC_PLACES_TEST)
    # And a signal, a fork or a long name at any moment (tests/alloc_signals.c).
    add_executable(blit_alloc_signals_test tests/alloc_signals.c src/alloc/blit_alloc.c src/alloc/blit_heapmap.c)
    target_compile_definitions(blit_alloc_signals_test PRIVATE BLIT_ALLOC_NO_INTERPOSE)
    set_target_properties(blit_alloc_signals_test PROPERTIES ENABLE_EXPORTS ON)  # (its own functions by name, as dladdr finds them)
    # And the heap map's regions as the heap grows (tests/alloc_regions.c).
    add_executable(blit_alloc_regions_test tests/alloc_regions.c src/alloc/blit_heapmap.c)
    target_compile_definitions(blit_alloc_regions_test PRIVATE BLIT_ALLOC_NO_INTERPOSE BLIT_HEAPMAP_WAIT=60000)
    foreach(alloc_test blit_alloc_stress_test blit_alloc_places_test blit_alloc_signals_test blit_alloc_regions_test)
      target_include_directories(${alloc_test} PRIVATE src/base)
      target_compile_options(${alloc_test} PRIVATE -fno-omit-frame-pointer)
      target_link_libraries(${alloc_test} PRIVATE ${CMAKE_DL_LIBS} Threads::Threads)
      if(BLIT_SANITIZE)
        target_compile_options(${alloc_test} PRIVATE -fsanitize=address,undefined -fno-sanitize-recover=undefined)
        target_link_options(${alloc_test} PRIVATE -fsanitize=address,undefined)
      elseif(BLIT_TSAN)
        target_compile_options(${alloc_test} PRIVATE -fsanitize=thread -O1)
        target_link_options(${alloc_test} PRIVATE -fsanitize=thread)
      endif()
    endforeach()
    add_test(NAME allocstress COMMAND blit_alloc_stress_test)
    add_test(NAME allocstressplaces COMMAND ${blit_test_home} ${CMAKE_COMMAND} -E env BLIT_ALLOC_PLACE_MS=1 $<TARGET_FILE:blit_alloc_stress_test> 4 50000)
    add_test(NAME allocplaces COMMAND blit_alloc_places_test)
    add_test(NAME allocsignals COMMAND blit_alloc_signals_test)
    add_test(NAME allocregions COMMAND blit_alloc_regions_test)
  endif()
  # A suite of tests/drive/ (Python, driving blit --drive), labelled
  # "drive" (ctest -LE drive: the tests that are programs of their own): run by
  # tests/drive/run.py, 77 when it could not run here. With PARTS N, a long
  # suite is N tests, SUITE:1/N to SUITE:N/N, that run at once and together
  # are the whole suite (run.py --part): ctest -R SUITE still runs it all.
  # The manual against the source: links, the command menu's keys, settings,
  # command-line options and pictures (tests/docs_check.py; nothing is run).
  add_test(NAME docs COMMAND ${BLIT_PYTHON} ${CMAKE_SOURCE_DIR}/tests/docs_check.py)
  # The pass rates workflow's issues (.github/ci/passrate.py), gh stood in for (tests/passrate_test.py).
  add_test(NAME passrate COMMAND ${blit_test_home} ${BLIT_PYTHON} ${CMAKE_SOURCE_DIR}/tests/passrate_test.py)
  # The script that writes the manual's reference pages, on a made-up blit.
  add_test(NAME generate COMMAND ${blit_test_home} ${BLIT_PYTHON} ${CMAKE_SOURCE_DIR}/tests/generate_test.py)
  if(NOT WIN32)
    # The reference pages (docs/commands.md's list, docs/lua.md and
    # init.example.lua) are what this blit has, and every command, setting
    # and Lua function has a description (docs/generate.py).
    add_test(NAME manualpages COMMAND ${blit_test_home} ${BLIT_PYTHON} ${CMAKE_SOURCE_DIR}/docs/generate.py $<TARGET_FILE:blit> --check)
    # The agent asked over its own input and output, and its sources' hash (tests/agent_test.py).
    add_test(NAME agentdirect COMMAND ${blit_test_home} ${BLIT_PYTHON} ${CMAKE_SOURCE_DIR}/tests/agent_test.py $<TARGET_FILE:blit-agent>)
    # blit with no window, from the command line: --lua, --headless,
    # --lua-test and --diff of two ELFs (tests/headless_test.py).
    add_test(NAME headless COMMAND ${blit_test_home} ${BLIT_PYTHON} ${CMAKE_SOURCE_DIR}/tests/headless_test.py $<TARGET_FILE:blit>)
    # The Lua tests, tests/lua/*_test.lua, run by blit --lua-test.
    add_test(NAME luatest COMMAND ${blit_test_home} $<TARGET_FILE:blit> --clean --lua-test ${CMAKE_SOURCE_DIR}/tests/lua)
    # The sample plugins' own tests, run as the manual says to run a plugin's.
    add_test(NAME luaplugins COMMAND ${blit_test_home} $<TARGET_FILE:blit> --clean --lua-test ${CMAKE_SOURCE_DIR}/examples/plugins)
  endif()
  function(blit_drive_test name)
    cmake_parse_arguments(arg "" "PARTS" "" ${ARGN})
    if(arg_PARTS)
      foreach(k RANGE 1 ${arg_PARTS})
        add_test(NAME ${name}:${k}/${arg_PARTS} COMMAND ${blit_test_home} ${BLIT_PYTHON} ${CMAKE_SOURCE_DIR}/tests/drive/run.py ${name} $<TARGET_FILE:blit> --part ${k}/${arg_PARTS})
        set_tests_properties(${name}:${k}/${arg_PARTS} PROPERTIES SKIP_RETURN_CODE 77 LABELS drive)
      endforeach()
    else()
      add_test(NAME ${name} COMMAND ${blit_test_home} ${BLIT_PYTHON} ${CMAKE_SOURCE_DIR}/tests/drive/run.py ${name} $<TARGET_FILE:blit>)
      set_tests_properties(${name} PROPERTIES SKIP_RETURN_CODE 77 LABELS drive)
    endif()
  endfunction()
  if(NOT WIN32)
    # Tabs and splits through scripted mouse and key events (skipped where
    # the default font's cell size is not the one its positions assume).
    blit_drive_test(splits)
    # Layout undo, a split maximized, sizes locked, the pulse where a jump lands (applayout.cpp, appfx.cpp).
    blit_drive_test(arrange)
    blit_drive_test(windows)
    # Side panel tabs as tabs, torn off and docked; the reference slot (appreference.cpp).
    blit_drive_test(reference)
    blit_drive_test(drawer)
    blit_drive_test(preview)
    blit_drive_test(canvas)
    # Its addresses, and the HDL written from it (appaxicompose.cpp).
    blit_drive_test(axisystem)
    # The one check before blit writes a file over another, and its undo (writeaccess.hpp).
    blit_drive_test(writecheck)
    blit_drive_test(queues)
    blit_drive_test(picking)
    blit_drive_test(colours)
    blit_drive_test(scratchpad)
    blit_drive_test(pipeline)
    # More windows as real windows of an X server (Xvfb), not --offscreen:
    # closing one destroys it (tests/xwindows.py; skipped with no Xvfb).
    add_test(NAME xwindows COMMAND ${blit_test_home} ${BLIT_PYTHON} ${CMAKE_SOURCE_DIR}/tests/xwindows.py $<TARGET_FILE:blit>)
    set_tests_properties(xwindows PROPERTIES SKIP_RETURN_CODE 77 LABELS drive)
    # Frames at the rate of displays of 60 and 120 Hz, none when idle
    # (tests/framerate.py: the same servers).
    add_test(NAME framerate COMMAND ${blit_test_home} ${BLIT_PYTHON} ${CMAKE_SOURCE_DIR}/tests/framerate.py $<TARGET_FILE:blit>)
    # Alone, as beside others a machine that draws with its CPU is late for the refreshes.
    set_tests_properties(framerate PROPERTIES SKIP_RETURN_CODE 77 LABELS drive RUN_SERIAL TRUE)
    blit_drive_test(zoom)
    # Git, end to end, in scratch repositories with a server that is a
    # folder beside them (skipped where there is no git).
    blit_drive_test(git)
    # Two versions built and tested in copies (appcomparerun.cpp).
    blit_drive_test(comparerun)
    # Jujutsu repositories in the same tab, with a stand-in jj (tests/fake-jj.py).
    blit_drive_test(jj PARTS 2)
    # Pull requests and Actions runs of a Gitea and of a Forgejo, their API's
    # recorded answers given by a server on this machine (tests/drive/fakegitea.py).
    blit_drive_test(gitea)
    # Modal editing through the real event handlers.
    blit_drive_test(modal)
    # Bookmarks kept and followed, a paste changed for an earlier copy, macros as text (appbookmarks.cpp, appclip.cpp, appmacros.cpp).
    blit_drive_test(bookmarks)
    # Language servers through the editor, against the test server beside it.
    # (The longest suites, about 5 minutes each on GitHub's machines, in two
    # parts that run at once: lsp, remote, keys, debug.)
    blit_drive_test(lsp PARTS 2)
    # C and C++ around the build: one file compiled, the compiler's output read closely, macros, layouts, includes, CMake, Conan and vcpkg, ELF files.
    blit_drive_test(cxx)
    # A compiler's IR or syntax tree beside its source: LLVM IR, MLIR, GIMPLE, GCC's RTL, Clang's tree and GCC's through one tab (appasm.cpp, appir.cpp).
    blit_drive_test(ir)
    # C++ written out plainly beside its file, and why a constraint failed: Clang and GCC (appexpand.cpp, appconcept.cpp).
    blit_drive_test(cxxexpand)
    # The IR after each of a compiler's passes: LLVM's with a plugin's, GCC's and mlir-opt's (apppasses.cpp).
    blit_drive_test(irpasses)
    # The source, its IR and its assembly side by side, every copy of a line lit: Clang and GCC, two targets each (appasm.cpp).
    blit_drive_test(irlink)
    # One compiler and one set of options for every view that compiles a file, builds of LLVM and GCC of one's own first (appfilecompile.cpp).
    blit_drive_test(ownbuilds)
    # LLVM IR files through llc as their RUN lines have it, assembly files straight to llvm-mca (appasm.cpp, appmca.cpp).
    blit_drive_test(llvmfiles)
    # A Triton kernel through its compile, an AMD and an NVIDIA GPU's: a Python line in every stage (apptriton.cpp).
    blit_drive_test(tritonstages)
    # The IR drawn: control flow, dominators and calls, a chosen block's lines, a function of 500 blocks in groups (appirgraph.cpp).
    blit_drive_test(irgraph_view)
    # An HLS schedule drawn, Vitis HLS's and Bambu's: a line's operation, its loop, what holds each back (apphls.cpp).
    blit_drive_test(hlsschedule)
    # Lines that lose precision: Herbgrind's report and Verrou's runs by a stand-in Valgrind, a bad result followed back, a machine with neither (appprecision.cpp).
    blit_drive_test(precisionlines)
    # Races between the CPU and the GPU, found in HIP and CUDA programs built by stand-in compilers over the machine's own, and Scabbard's report (appgpurace.cpp).
    blit_drive_test(gpurace)
    # Results in lower precisions, and the first step that changes from run to run: planted races over a stand-in for HIP and for CUDA (appstepcheck.cpp, apparraycmp.cpp).
    blit_drive_test(stepcheck)
    # MPI programs by rank: output split and filtered, a slow rank of eight named by the map of their waiting, a variable compared, by stand-ins for two MPIs and by the real ones where they are (appmpi.cpp).
    blit_drive_test(mpiprograms)
    # Specifications in Quint, TLA+ and Alloy: the bug of tests/specs found in each by a stand-in checker, its steps and diagram, a text's errors (appspec.cpp).
    blit_drive_test(specs)
    # A log, a trace and a waveform dump held against those: a good one and an altered one, from a step to where it was recorded, the steps file (appspecrun.cpp).
    blit_drive_test(recordedruns)
    # A memory map made, drawn, changed from its picture, written and linked for Arm and RISC-V; linker scripts read back in and linked the same (appmemmap.cpp).
    blit_drive_test(memmap)
    # JavaScript and TypeScript: a sample project's type error, failing test and breakpoint, by stand-ins and by the real tools.
    blit_drive_test(js)
    # Compilers' test suites in the Tests tab: lit's and DejaGnu's, listed, run, and each failed check shown at its line, by stand-ins that say what the real ones said.
    blit_drive_test(compsuites)
    blit_drive_test(look)
    blit_drive_test(desktop)
    # The file tree and the disk: watched, rows chosen, trashed, dragged into folders.
    # Rust: Cargo, its tests, rust-analyzer and the debugger, with a stand-in for cargo and with the real one.
    blit_drive_test(rust)
    # Go's tests: listed, run, a panic at its line, with a stand-in for go and with the real one.
    blit_drive_test(golang)
    # Bazel workspaces and Spack environments with nothing set up, by stand-ins for both.
    blit_drive_test(spackbazel)
    blit_drive_test(tree)
    # Files saved by themselves (editor.autosave).
    blit_drive_test(autosave)
    # A folder as text: edited, and saving it does what the edit asks (here and through an agent).
    blit_drive_test(dired)
    # A change to many files looked over before it is made, and the #includes that follow a file moved.
    blit_drive_test(refactor)
    blit_drive_test(sigsync)
    # Loops not vectorized whole and fields that threads share a cache line on, marked, by stand-ins for GCC and Clang.
    blit_drive_test(speed)
    # A struct's layouts compared by the cache lines its loops bring in, and the code converted to one, by stand-ins for GCC and Clang.
    blit_drive_test(datalayout)
    # SQL files: the same join on SQLite, through a stand-in for psql and on a real PostgreSQL, a wrong column marked before it runs, writes asked about, completion.
    blit_drive_test(sql)
    # Requests in a .http file sent to servers of the test's own: HTTP, a WebSocket (over TLS too), TCP, UDP; secrets from a stand-in keychain.
    blit_drive_test(netrequests)
    # The settings screen, written into init.lua.
    blit_drive_test(settings)
    blit_drive_test(profiles)
    blit_drive_test(workspaces)
    # What a project's files, a machine's and a temporary session set up, taken out whole when they are left (the other machine is tests/fake-ssh.sh).
    blit_drive_test(setups)
    # Updates, against a release made in a scratch folder (file:// URLs).
    blit_drive_test(update)
    # Dev containers, with a stand-in for docker.
    blit_drive_test(container)
    # Distrobox, Lima, OrbStack and Nix shells listed and opened, and a throwaway container, with stand-ins for each.
    blit_drive_test(localenv)
    # Two hops away: a container and a batch job's node reached through an ssh machine, their terminals, language server and debugger, the middle machine lost and back.
    blit_drive_test(chained)
    # The one list of machines: hosts, containers, pods, jobs' nodes and WSL by their stand-ins, and the machine of a tab on each.
    blit_drive_test(machinelist)
    # A Windows machine over ssh, a stand-in for one: its files, PowerShell, a build's errors, and a distribution in its WSL.
    blit_drive_test(windowsmachine)
    # The status bar's parts and clicks, a language with no colours, the window's title.
    blit_drive_test(status)
    # Which language a file is, what init.lua says of languages, and the ones built in.
    blit_drive_test(langs)
    # LLVM's TableGen files and GCC's machine descriptions: their colours, definitions, generated code and what they expand to, with a stand-in for llvm-tblgen and with the real one.
    blit_drive_test(compdefs)
    blit_drive_test(find)
    # Go to file's preview and ranking, pinned files, the tree's marks, reveal and type-ahead.
    blit_drive_test(finding)
    # Search in files' toggles and scopes, vendored code, the quickfix list, pickaxe, ast-grep, test and binding files.
    blit_drive_test(search)
    blit_drive_test(shape)
    # Swap, split, surround and fold by kind, in C++, Python, SystemVerilog and MATLAB.
    blit_drive_test(structure)
    # Reading and navigation aids: a type both ways, the next read or write, a function's exits, the outline filtered.
    blit_drive_test(reading)
    blit_drive_test(edit)
    blit_drive_test(columnedit)
    # Filters from MATLAB and SciPy rounded to a number format, and written as source.
    blit_drive_test(filters)
    blit_drive_test(testing)
    # Text brought back after a crash, looked over against the disk (apprecovery.cpp).
    blit_drive_test(recovery)
    # Tests' expected files that changed, looked over in a tab and accepted or not (apptestgolden.cpp).
    blit_drive_test(golden)
    # A property-based test's failing case replayed and kept as an example; the tests' fixtures drawn with their costs.
    blit_drive_test(props)
    # The run and debug buttons beside GoogleTest's and Catch2's tests, by stand-ins for both and for the debugger.
    blit_drive_test(testbuttons)
    # One test run many times at once: seeds, folders of their own, stopping, one seed run again and debugged.
    blit_drive_test(stress)
    blit_drive_test(lua)
    # Lua that waits (blit.async, blit.http, blit.tcp, blit.fs.watch), and what a plugin's end calls off.
    blit_drive_test(luaasync)
    # What scripts keep, their numbers and plots, and pipes.
    blit_drive_test(luadata)
    # init.lua and the plugins stopped and stepped in the running window, and their events listed.
    blit_drive_test(luadebug)
    # Documents scripts provide (lua://NAME/...), and marks worked out for the lines on screen.
    blit_drive_test(luadocs)
    # A script's picker with a preview, plots in its panel, snippets its functions fill in, and the sample plugin with all three.
    blit_drive_test(luaviews)
    blit_drive_test(start)
    blit_drive_test(targets)
    # Where what Run runs takes place: the toolbar, a file from elsewhere, a machine out of reach (tests/drive/destination.py).
    blit_drive_test(destination)
    blit_drive_test(toolwindows)
    blit_drive_test(session)
    # Terminals that outlive blit: through a quit, a crash and an update, and the list of them.
    blit_drive_test(kept)
    # Kernels that outlive blit: a notebook, a script and a note joined to theirs again, here and over ssh, the list of them, and each cell's time and memory.
    blit_drive_test(keptkernels)
    blit_drive_test(build)
    # A folder's own tasks (.blit/tasks.json): variables, long tasks, Stop, the Lua events, notifications.
    blit_drive_test(tasks)
    # just and pixi's tasks, services others wait for, tasks run again as files change, clean environments.
    blit_drive_test(projecttasks)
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
    # A save there, its file changed, deleted or made read-only meanwhile, or the connection gone.
    blit_drive_test(remotesaves)
    blit_drive_test(agent)
    blit_drive_test(profile)
    blit_drive_test(profviews)
    blit_drive_test(pyprof)
    # The CPU's counters by the group, its roofline, contended cache lines and memory nodes (tests/drive/cpucounters.py).
    blit_drive_test(cpucounters)
    blit_drive_test(term)
    # (Recording a profile, watching programs in a terminal and taking in a
    # notebook's 20 MB of output go by time: run alone, they are not slowed
    # by another suite on a busy machine.)
    set_tests_properties(profile term notebook PROPERTIES RUN_SERIAL TRUE)
    blit_drive_test(keys PARTS 4)
    # Commands looked back on: counted, repeated, their answers kept, what
    # opened what, and init.lua's wrong names and keys.
    blit_drive_test(commanduse)
    blit_drive_test(table)
    blit_drive_test(data)
    # Binary messages as a tree beside their bytes, each lighting the other (appmessages.cpp).
    blit_drive_test(messages)
    blit_drive_test(workbench)
    blit_drive_test(compute)
  blit_drive_test(gpurecord)
  blit_drive_test(isa)
  # The same tab with NVIDIA's, SPIR-V's and Metal's code (gpunvidia.cpp, gpuspirv.cpp, gpumetal.cpp).
  blit_drive_test(gpucode_tab)
  # What their kernels' code says of barriers, spills and threads that part (gpuflow.hpp).
  blit_drive_test(kernelcheck)
  blit_drive_test(gpu)
  blit_drive_test(gpudap)
  # The same on a real AMD GPU, skipped unless REAL_ARCH names one.
  blit_drive_test(realgpu)
  blit_drive_test(trace)
  # Every call a program made on the CPU: uftrace's recordings, magic-trace's (tracecpu.hpp).
  blit_drive_test(tracecpu)
  # Traces of many ranks and of NVIDIA GPUs: OTF2, Nsight Systems (a stand-in for nsys).
  blit_drive_test(ranktrace)
  # GPU graphs, a frame's command buffers and the traffic between GPUs as diagrams (stand-ins for nvidia-smi and amd-smi).
  blit_drive_test(gpugraphs)
  blit_drive_test(install)
  blit_drive_test(toasts)
  blit_drive_test(surface)
  blit_drive_test(hdl)
  blit_drive_test(testbench)
  blit_drive_test(busregs)
  blit_drive_test(agree)
  blit_drive_test(triggers)
  blit_drive_test(custominsns)
  blit_drive_test(rvplay)
  blit_drive_test(designgraph)
  # RTL debugged line by line in blit: the Debug tab, the steps, the waves' cursor.
  blit_drive_test(simdebug)
  # The logic run here with its hardware calls on a board, played by tests/fake-callboard.py from recorded sessions.
  blit_drive_test(hostlogicrun)
  # Firmware against the simulated design, set up and run in blit (the debugger's part is cosimdebug, below).
  blit_drive_test(cosim)
  blit_drive_test(projectfiles)
  # A simulation with checkpoints and its restarts, with a stand-in for the simulator.
  blit_drive_test(checkpoint)
    blit_drive_test(debug PARTS 2)
    blit_drive_test(cosimdebug)
    # Questions asked of a recording (gdb's record, rr's replay): where a value came from, a logpoint over the whole run; rr's chaos mode until a run fails; the first NaN stopped at.
    blit_drive_test(recording)
    # The project's shape: what changes together, the dependency matrix, the architecture against its sketch, hotspots, docs that stay true.
    blit_drive_test(arch)
    # Long refactors followed: a step finished, one that comes back.
    blit_drive_test(longrefactor)
    blit_drive_test(locate)
    blit_drive_test(runs)
    # Find what makes the build slow: a slow header named, by GCC's timings and Clang's.
    blit_drive_test(slowbuild)
    blit_drive_test(includecost)
    # The probe and port picker: USB devices named, the board object written, here and on another machine.
    blit_drive_test(probes)
    # Zephyr: west's builds for boards of two architectures and native_sim, flashed and debugged through a stand-in west; real core dumps opened at their fault; the board other tools' projects name.
    blit_drive_test(zephyr)
    # The devicetree: a Zephyr build's and a Linux board's, an overlay that moves a UART onto pins in use, the problem at its line, and the pins against a KiCad schematic.
    blit_drive_test(devicetree)
    # Simulated boards: a script chosen and run on a stand-in Renode, a step that failed at its line, a script read as it is saved, a devicetree's platform written.
    blit_drive_test(boardsim)
    # A simulator and a board compared: what differs in its tab, left out and put back, through the board's probe too.
    blit_drive_test(simcompareview)
    # The device manager: an Arm probe and an FPGA cable flashed during a debug (or hardware) session with a serial monitor open, neither closed by hand; the Devices tab.
    blit_drive_test(devices)
    # A board farm's boards reserved, their power and their consoles, through stand-ins for Labgrid's client and Jumpstarter's.
    blit_drive_test(boardfarm)
    # A debug bundle saved on one machine and opened on another: a stand-in debugger's stop, made-up secrets in everything.
    blit_drive_test(debugbundle)
    # Hardware from Lua and hardware tests: one script on two boards of different makers, nothing written while hardware is not armed.
    blit_drive_test(hwtests)
    # Device updates over SMP: a simulated MCUboot device on a serial port and over Bluetooth, an image rolled back when not confirmed; flash wear from a board and an image.
    blit_drive_test(deviceupdate)
    blit_drive_test(packets)
    blit_drive_test(captures)
    # A clock worked out for an STM32, an Artix-7 and an iCE40, its code written where it goes; pinout cards searched by a pin and a signal.
    blit_drive_test(clocks)
    # Flashing: each tool's command line, its progress, only if changed, the chord, the Boards view, here and on another machine.
    blit_drive_test(flash)
    # Boards on the debug door: each preset, F5 flashing first and running to main, attaching; against QEMU's Cortex-M3.
    blit_drive_test(boards)
    # Software for the processor in an FPGA design, made from its hardware handoff, built, updated, and debugged in QEMU and through stand-ins for xsdb, hw_server and OpenOCD.
    blit_drive_test(handoff)
    # Serial monitor tabs, on a pseudo-terminal standing in for a board: what comes and goes, times, hex, a reset's gap, flashing, the picker.
    blit_drive_test(serial)
    # A board's RTT channels, semihosting and defmt as tabs, through stand-ins for OpenOCD, pyOCD, J-Link and probe-rs; on QEMU's Cortex-M3 where it is here.
    blit_drive_test(rtt)
    # ESP-IDF's and PlatformIO's projects: found, their SDK found without its export script, what is missing said, Flash and Monitor through blit's own.
    blit_drive_test(firmware)
    # Board and bench tools beside the firmware: an ESP32's partition table and NVS, through stand-ins.
    blit_drive_test(bench)
    # Code checked against the project's own rules and CERT's, through stand-ins for semgrep, ast-grep, clang-tidy and cppcheck; findings waived.
    blit_drive_test(rulecheck)
    # Every checker's accepted findings on one page with their reasons, those that match nothing told, through stand-ins for Verilator, cppcheck, clang-tidy and semgrep.
    blit_drive_test(acceptedpage)
    blit_drive_test(contracts)
    # Oscilloscopes' traces as waves, and supply rails set, run and logged, on simulated instruments.
    blit_drive_test(instruments)
    # The project's Python: found for each project and subproject, and what takes it.
    blit_drive_test(python)
    # Plotly's, Bokeh's and Altair's plots in the Plots tab, notebooks and the browser, by stand-ins (tests/webplots).
    blit_drive_test(pyplots)
    # A Python environment's faults planted in real ones (venv's and uv's) and named, an import timed, types checked by ty and mypy (stand-ins).
    blit_drive_test(pyenv)
    # MATLAB: .m told from Objective-C's, its server told the MATLAB found, its tasks, a run's problems and figures, MAT-files as tables, live scripts (a stand-in for matlab, tests/fake-matlab.sh).
    blit_drive_test(matlab)
    # MATLAB files as they are written: its checker's messages and fixes (tests/fake-mlint.py), calls hinted and completed from arguments blocks.
    blit_drive_test(matlabcode)
    # Live values beside MATLAB code, run on a copy that cannot change a file or the workspace, stopped when slow (a stand-in for MATLAB, tests/fake-matlab-live.py, and Octave where it is here).
    blit_drive_test(matlablive)
    # App Designer apps: their code edited and saved, what App Designer writes kept (apps made by the suite).
    blit_drive_test(appdesigner)
    # Octave in MATLAB's place, what a project needs, a start timed, live scripts written back (stand-ins, tests/fake-octave.py; a real Octave where there is one).
    blit_drive_test(octave)
    # Characters of more than one code point (marks, emoji sequences, flags) and of other widths.
    blit_drive_test(unicode)
    # Waveforms: the timeline model and the VCD reader, on dumps from Icarus, Verilator, Yosys and pyvcd.
    blit_drive_test(wave)
    # The wave tab: a dump's waves, its keys, radixes, markers, groups, the view kept, its tiles' pixels.
    blit_drive_test(wavetab)
    # The wave tab's scripted and compared rows: translators in Python and Lua, models in Python, MATLAB and numbers, timing violations from simulators' logs.
    blit_drive_test(wavelines)
    # Simulation runs: Verilator, Icarus and SymbiYosys tasks opening the dump they wrote; the last run's waves on gW.
    blit_drive_test(simrun)
    # Equivalence checks in the Tests tab: a planted difference found and opened as waves (a stand-in eqy, a real one's files in tests/eqy).
    blit_drive_test(equivalence)
    # Veryl, SpinalHDL and Amaranth: a counter in each from an edit to its waves and back (stand-in tools, tests/fake-hdlgen.py).
    blit_drive_test(hdllangs)
    # SystemVerilog verification: simulation configurations, regressions, logs, assertions, coverage, UVM, constraints, register maps, X traced back (stand-in simulators).
    blit_drive_test(sv)
    # The ELF reader and address to source against addr2line (tests/drive/elf.py),
    # and crash dumps in a run's output decoded in place (tests/drive/crash.py).
    blit_drive_test(elf)
    blit_drive_test(crash)
    # The fault report: Cortex-M and RISC-V faults on QEMU, and the tables for what it cannot make.
    blit_drive_test(faults)
    # Registers in the source, the reset cause and memory snapshots, on an Arm and a RISC-V chip on QEMU.
    blit_drive_test(registers)
    # Instruction traces: an Arm and a RISC-V board on QEMU with a stand-in trace unit, recorded, shown, broken.
    blit_drive_test(itrace)
    # The Kernel tab read while the board runs: FreeRTOS on an Arm and Zephyr on a RISC-V chip on QEMU.
    blit_drive_test(rtoslive)
    # A heap as a live map (appheapmap.cpp): a program run with blit's allocator, and boards' under QEMU.
    blit_drive_test(heapmap)
    # Its interrupts, memory protection and DMA rings, on the same two.
    blit_drive_test(chip_units)
    # A program put in a bitstream's block RAM, and a memory's text file as rows.
    blit_drive_test(blockram)
    # What a build on another machine sends back, and a board here flashed with it (stand-ins for ssh, docker and the flash tools).
    blit_drive_test(sync)
    # What the flash will hold: a bitstream over the firmware, partitions over each other, memory regions full after a build.
    blit_drive_test(flashlayout)
    # The crash dump a board keeps in its flash: read by (a stand-in) probe-rs, OpenOCD and esptool, opened, refused, said.
    blit_drive_test(flashdump)
    # A placed design as a floorplan: its modules, congestion and timing paths, from nextpnr and (a stand-in) Vivado.
    blit_drive_test(floorplan)
    # A chip flow run as a task, its stages, a failed one's cause, layout and paths (stand-ins for LibreLane, OpenROAD-flow-scripts and OpenROAD).
    blit_drive_test(asicflow)
    # A KiCad board beside its sources: a signal followed to its connector, nets and parts lit, linked with a (stand-in) KiCad.
    blit_drive_test(kicadboard)
    # The vendor's schematic: a checkpoint's and Lattice's netlists by module, path and cell, and (a stand-in) Vivado asked for one.
    blit_drive_test(netlist)
    blit_drive_test(sizes)
    # What each module of an FPGA design uses, and the commit that made it more (stand-ins for yosys and Vivado).
    blit_drive_test(utilization)
    # A design's power with a simulation's activity: SAIF, Vivado and OpenSTA (stand-in tools, their reports in tests/power).
    blit_drive_test(activitypower)
    blit_drive_test(fwimages)
    # What a C++ compiler lays out (appcxxlayout.cpp): frames, virtual tables, what exceptions add; by stand-ins, and by the compilers there are.
    blit_drive_test(cxxlayout)
    # The binary inspector (appbinary.cpp): its tabs, and the commands that lead to them.
    blit_drive_test(binaries)
    # The project board (appkanban.cpp): TODO comments and notes' tasks as cards, moved by keys in the text they came from, merged by git.
    blit_drive_test(kanban)
    # Sound files as signals (appaudio.cpp): WAVs and raw samples, zoomed, a tone at its frequency.
    blit_drive_test(audio)
    # A shader run live (appshader.cpp): saved, broken, hung, its inputs changed, through stand-ins for the compilers and the ones there are.
    blit_drive_test(shader)
    # Graphics captures and AMD GPU profiles (appgraphics.cpp, rgpfile.cpp): draws, state, pictures and shaders, waves on a timeline.
    blit_drive_test(graphics)
    # A library against an older build of it, by stand-ins for two ABI checkers (appbinabi.cpp).
    blit_drive_test(abi)
    # An earlier build for Size, Compare and ABI, chosen in one way, and the builds kept for it (appbinearlier.cpp).
    blit_drive_test(earlierbuilds)
    # What is inside a firmware image down to its files, taken out; checksums; the parts list exported (appbinary.cpp).
    blit_drive_test(unpacking)
    # Commits and firmware images browsed as folders (git://, fw://): in the file tree, Go to file, Search in files and compared.
    blit_drive_test(addresses)
    blit_drive_test(power)
    # STM32CubeMX projects: a .ioc's pins in their package's places, its clocks, a pin assigned and labelled, CubeMX's code generator.
    blit_drive_test(cubemx)
    # Device actions without a session: erase, reset, option bytes and eFuses, what cannot be undone refused.
    blit_drive_test(actions)
    blit_drive_test(share)
    # Batch jobs on Slurm: sbatch, squeue and scontrol stand-ins, the Build tab's Jobs, an array's tasks folded, what Slurm prints parsed.
    blit_drive_test(slurm)
    # Every batch job of the user's, the same on stand-ins for Slurm's programs and HTCondor's: submitted, listed, its log, its node, cancelled.
    blit_drive_test(batchjobs)
    # The document library: PDFs indexed and searched, K on a register's name opening its page, DOCID#page=N links (skipped with no PDF text reader).
    blit_drive_test(library)
    # "Search the documentation…": docsets, man pages, PDFs, the project's documents and the notes in one list, here and on another machine.
    blit_drive_test(alldocs)
    # Notes: "Find in notes…" over the notes folder's index, as it is typed and as notes change.
    blit_drive_test(notes)
    # Several folders of notes: one added, what it may not see or run until it is let, all found together, a note moved between them.
    blit_drive_test(manynotes)
    # Live results in notes: a build, tests, a plot and waves shown and followed, frozen, and shown from the saved copy elsewhere.
    blit_drive_test(noteresults)
    # Queries in notes, answered again as notes change, a task ticked in one, a mistake shown at its place; a note's properties as fields.
    blit_drive_test(notequeries)
    # Notes as a table: sorted, filtered, grouped, a cell changed in its note alone, kept under a name and opened as it was; a note's outline and tasks in one.
    blit_drive_test(notetable)
    blit_drive_test(requirements)
    # Runbooks: a checklist's steps run one at a time, stopped and gone on with; a document exported as its own profiles say.
    blit_drive_test(runbooks)
    # Code tools in a note's cells: two languages' servers, each with its cells as one file, and snippets, text objects and formatting.
    blit_drive_test(celltools)
    # A note's cells run: a kernel for each language, their state side by side, outputs saved in the note and out of date, errors, interrupts, pictures; nothing on opening.
    blit_drive_test(noterun)
    # SQL cells: a query over the frames of a note's kernels, run where they are, its rows by a name in each of them and all of them in a table; a notebook's %%sql.
    blit_drive_test(sqlcells)
    # Literate code: a note's blocks written to the files they name and edits brought back, files edited by hand asked about, a build's errors led to the note.
    blit_drive_test(literate)
    # Jupyter notebooks imported as notes and exported again with nothing lost; a note given out as one; one there already asked about.
    blit_drive_test(jupyternotes)
    # What a cell gave pinned and held against later runs, sliders that run their cell again, LaTeX as math: in a notebook, a # %% file and a note alike.
    blit_drive_test(cellruns)
    # A cell under the debugger in its kernel (a notebook's, a note's, a script's), and arrays shown on hover and compared, NumPy's and a GPU library's.
    blit_drive_test(cellstops)
    # Documents: citations drawn, completed and gone to, pictures pasted and dropped, "Export to PDF".
    blit_drive_test(documents)
    # blit's own crashes (crash.reports): written down, offered at the next start, opened with their frames named; off, nothing.
    blit_drive_test(owncrash)
    # The performance HUD: its command, option and leader key, its figures and box; the last commands in a crash report.
    blit_drive_test(perfhud)
    # The inspector of blit's own interface: overlapping controls in an offscreen frame, what is seen at a pixel and what a click there is for, each with its source line and bounds; its overlays and keys.
    blit_drive_test(paintinspect)
    # A soak test, its short run: round after round of a day's work, and nothing it uses grows; a leak planted is found (soaking.py; the nightly has the long run).
    blit_drive_test(soak)
    # Every suite sees the dark appearance, whatever the machine is set to
    # (GitHub's machines are light), and the cell macOS's own font has at
    # 13 pt (16 x 31 pixels at twice the density), whatever fonts the
    # machine has: the cases' mouse positions, rows and corners are for it.
    # And Python, which runs the driven suites, leaves a C locale as it is:
    # otherwise it makes it C.UTF-8 for every program the suite starts (PEP
    # 538), and a compiler run from a case writes curly quotes where the
    # machine's own locale has straight ones. The keychain is a stand-in's
    # (its secrets files in the test's own folder, tests/testhome.py): no test reads or writes the
    # machine's own, nor has the system ask whether it may.
    get_property(blit_tests DIRECTORY PROPERTY TESTS)
    set(blit_test_env BLIT_APPEARANCE=dark PYTHONCOERCECLOCALE=0 BLIT_NO_OPEN=1 BLIT_SUDO=/usr/bin/false
        BLIT_SECRET_TOOL=${CMAKE_SOURCE_DIR}/tests/fake-secret-tool.sh)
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

  # A test program started by hand, not through tests/testhome.py, stops (tests/guard.c).
  if(NOT WIN32)
    get_property(blit_programs DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    list(FILTER blit_programs INCLUDE REGEX "^blit_(.*_test|fuzz)$")
    foreach(t ${blit_programs})
      target_sources(${t} PRIVATE tests/guard.c)
    endforeach()
  endif()

  # Benchmark tools (POSIX only). See bench/run.sh.
  if(NOT WIN32)
    add_executable(blit_bench bench/bench.cpp src/editor/git.cpp src/editor/conflictread.cpp src/editor/jj.cpp src/editor/notesindex.cpp src/editor/notesall.cpp src/editor/notesdb.cpp src/editor/noteshere.cpp src/editor/codenotes.cpp src/editor/notecards.cpp src/editor/cardschedule.cpp src/editor/notetasks.cpp src/editor/noterepeat.cpp src/editor/notetemplate.cpp src/editor/notelinks.cpp src/editor/notefolders.cpp src/editor/notemd.cpp src/editor/watch.cpp
      src/editor/noteprops.cpp src/editor/notequery.cpp src/editor/noteoutline.cpp src/editor/notequeryrun.cpp src/editor/noteembed.cpp src/editor/noteoutput.cpp src/editor/noteblocks.cpp src/editor/notefiles.cpp src/editor/markdown.cpp src/editor/mathdraw.cpp src/editor/raster.cpp ${BLIT_DIAGRAM_LANGUAGES})
    target_link_libraries(blit_bench PRIVATE blit_view blit_syntax blit_lsp blit_microtex)
    add_dependencies(blit_bench blit_fakelsp)
    target_compile_definitions(blit_bench PRIVATE BLIT_FAKE_LSP="$<TARGET_FILE:blit_fakelsp>")

    # Reference point for startup time: an SDL_GPU program that draws nothing.
    add_executable(blit_null bench/null_app.cpp)
    target_link_libraries(blit_null PRIVATE SDL3::SDL3)
    blit_static_runtime(blit_null)
  endif()
endif()

# src/app/app.hpp, parsed once rather than in each file that includes it
# (-DBLIT_PCH=ON): those that do, themselves or through a header beside
# them, get it precompiled; the others compile as before, so that a change
# to app.hpp does not build them again. (ccache is told the sloppiness it
# needs to cache them, above.)
if(BLIT_PCH)
  # The headers of src/app that reach app.hpp: those that include it, then
  # those that include one of these, until there are no more.
  file(GLOB blit_headers ${CMAKE_CURRENT_SOURCE_DIR}/src/app/*.hpp)
  set(blit_reach app.hpp)
  set(blit_before 0)
  list(LENGTH blit_reach blit_now)
  while(blit_now GREATER blit_before)
    set(blit_before ${blit_now})
    string(REPLACE "." "\\." blit_any "${blit_reach}")
    string(REPLACE ";" "|" blit_any "${blit_any}")
    foreach(h ${blit_headers})
      get_filename_component(n ${h} NAME)
      if(NOT n IN_LIST blit_reach)
        file(STRINGS ${h} hit LIMIT_COUNT 1 REGEX "^#include \"(${blit_any})\"")
        if(hit)
          list(APPEND blit_reach ${n})
        endif()
      endif()
    endforeach()
    list(LENGTH blit_reach blit_now)
  endwhile()
  get_target_property(blit_sources blit SOURCES)
  foreach(f ${blit_sources})
    get_filename_component(f ${f} ABSOLUTE BASE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/src/app)
    set(hit)
    if(f MATCHES "/src/app/[^/]*\\.cpp$" AND EXISTS ${f})
      file(STRINGS ${f} hit LIMIT_COUNT 1 REGEX "^#include \"(${blit_any})\"")
    endif()
    if(NOT hit)
      set_source_files_properties(${f} TARGET_DIRECTORY blit PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
    endif()
  endforeach()
  target_precompile_headers(blit PRIVATE src/app/app.hpp)
endif()

# Every program a test that is not driven runs (ctest -LE drive: the unit
# tests and blit_fuzz, with the fake servers they start, and the editor,
# which a few run from the command line), built by
# `cmake --build BUILD --target blit_unit_tests` (the nightly's
# ThreadSanitizer job).
if(BLIT_DEV)
  get_property(blit_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
  list(FILTER blit_targets INCLUDE REGEX "^blit_(.*_test|fuzz|fake.*|exr_fixture)$")
  add_custom_target(blit_unit_tests)
  add_dependencies(blit_unit_tests ${blit_targets} blit)
endif()

# The editor's files that a test program, blit_fuzz or blit_bench also
# lists, compiled once, as the editor's (its definitions, include folders
# and options), into blit_shared: the editor takes every object, as if it
# listed them, and the others link blit_shared_lib, which gives each only
# the objects it uses. (What blit and its agent are both built with is
# blit_agentcore, a library of its own.)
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
    add_dependencies(blit_shared blit_embed_lists)  # (some of them embed files)
    list(REMOVE_ITEM blit_full ${blit_shared_sources})
    set_property(TARGET blit PROPERTY SOURCES ${blit_full} $<TARGET_OBJECTS:blit_shared>)
    add_library(blit_shared_lib STATIC $<TARGET_OBJECTS:blit_shared>)
    # (Its headers' types have more in them in a Debug build, paintsite.hpp: a test that uses them sees the same ones.)
    target_compile_definitions(blit_shared_lib INTERFACE BLIT_DEV=1)
    target_link_libraries(blit_shared_lib INTERFACE ${blit_libs})
    # (And the editor's folders, for the headers of the files it has.)
    target_include_directories(blit_shared_lib INTERFACE ${CMAKE_SOURCE_DIR}/src/app ${CMAKE_SOURCE_DIR}/src/editor)
  endif()
endif()

# What each source embeds, told to the compiler cache.
include(cmake/embedsums.cmake)

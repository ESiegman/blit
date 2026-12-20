# blit_agentcore: what blit and its agent (src/agent) are both built with,
# the same objects for both, which know nothing of the editor or of the
# machine blit runs on: the text buffer and its regular expressions, the
# finder's walks and searches and the job queue they run on (jobqueue.*), files read and trashed and folders polled
# (vfs.*), programs under a pseudo-terminal, serial ports and their pumps,
# a look at the machine (kSample), CSVs and SQLite read as tables, and the
# timeline and waveform readers (VCD, FST, an ILA's CSV) with their wire
# form. It uses only blit_base (and libfst, SQLite, zlib); blit_core links
# it, and so every library above. Its sources: sources.txt, which the
# agent's Linux build (src/agent/build.sh) and its hash (check.sh) read too.
include(${CMAKE_CURRENT_SOURCE_DIR}/sources.cmake)
blit_agentcore_sources(blit_agentcore_files)
add_library(blit_agentcore STATIC ${blit_agentcore_files})
target_include_directories(blit_agentcore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# (What the agent says to blit, protocol.hpp, kSample's and kTable's answers.)
target_include_directories(blit_agentcore PRIVATE ${CMAKE_SOURCE_DIR}/src/agent)
target_link_libraries(blit_agentcore PUBLIC blit_base Threads::Threads blit_fst blit_sqlite ZLIB::ZLIB)
# (USB devices, for the probe picker: usb.cpp reads them through IOKit.)
if(APPLE)
  target_link_libraries(blit_agentcore PUBLIC "-framework IOKit" "-framework CoreFoundation")
endif()
# The agent this Mac's blit carries runs on any Mac of its kind, not only
# one with this one's processor: its code, and so this, for the first
# (BLIT_NATIVE tunes the rest of blit for this one).
if(APPLE AND CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64")
  target_compile_options(blit_agentcore PRIVATE -mcpu=apple-m1)
endif()

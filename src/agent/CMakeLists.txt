# blit-agent: blit's agent, which runs on another machine whose files blit
# works on (blit_core's remote.*). This machine's kind of agent is built here
# (for any Mac of its kind, not just this one's processor) and carried
# inside blit, as are Linux's, which build.sh here builds (GCC 16 in a
# container) and which are published as a release's assets and fetched at
# configure time (src/agent/agents.cmake, cmake/agents.cmake). Its own
# source is here; the rest are the libraries' (and the editor's), compiled
# again with BLIT_AGENT: the finder, its pumps, kTable's and kQuery's
# readers (SQLite: another machine's databases asked there), kSample, and
# kWave's dumps read there, as blit reads them, and only their lanes sent.
if(NOT WIN32)
  add_executable(blit-agent
    blit-agent.cpp
    ../core/buffer.cpp
    ../core/finder.cpp
    ../core/fuzzy.cpp
    ../core/jobqueue.cpp
    ../core/pty.cpp
    ../core/regex.cpp
    ../core/safewrite.cpp
    ../core/sample.cpp
    ../core/timeline.cpp
    ../core/usb.cpp
    ../core/wave.cpp
    ../core/wavefst.cpp
    ../core/waveila.cpp
    ../core/wavewire.cpp
    ../editor/pump.cpp
    ../editor/serial.cpp
    ../editor/table.cpp
  )
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_sources(blit-agent PRIVATE ../editor/serial_linux.cpp)
  endif()
  target_include_directories(blit-agent PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src/base ${CMAKE_SOURCE_DIR}/src/core ${CMAKE_SOURCE_DIR}/src/editor)
  target_link_libraries(blit-agent PRIVATE Threads::Threads blit_sqlite)
  target_link_libraries(blit-agent PRIVATE blit_fst ZLIB::ZLIB)
  # (USB devices, for the probe picker: usb.cpp reads them through IOKit.)
  if(APPLE)
    target_link_libraries(blit-agent PRIVATE "-framework IOKit" "-framework CoreFoundation")
  endif()
  target_compile_definitions(blit-agent PRIVATE BLIT_AGENT=1)
  if(APPLE AND CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64")
    target_compile_options(blit-agent PRIVATE -mcpu=apple-m1)
  endif()
  blit_static_runtime(blit-agent)
endif()

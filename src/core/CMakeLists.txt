# blit_core: text storage, editing, settings, files here and on other
# machines, and the engines that know no window (timelines and waveforms,
# ELF files and address to source, the fault report's tables, builds'
# output read): no SDL, no GPU.
add_library(blit_core STATIC
  addrsrc.cpp
  boardactions.cpp
  buffer.cpp
  buildmatch.cpp
  buildmatlab.cpp
  buildprogress.cpp
  buildread.cpp
  buildscan.cpp
  buildtests.cpp
  buildtools.cpp
  buildvalidation.cpp
  calc.cpp
  config.cpp
  crashscan.cpp
  cxxtext.cpp
  dot.cpp
  editor.cpp
  elf.cpp
  encoding.cpp
  fault.cpp
  filewatch.cpp
  finder.cpp
  fuzzy.cpp
  fwimage.cpp
  hexrows.cpp
  ioc.cpp
  itm.cpp
  job.cpp
  jobqueue.cpp
  keymap.cpp
  matlab.cpp
  mca.cpp
  memview.cpp
  missing.cpp
  netlog.cpp
  paste.cpp
  pio.cpp
  regex.cpp
  remarks.cpp
  rtos.cpp
  safewrite.cpp
  sizemap.cpp
  stackdepth.cpp
  streamplot.cpp
  threads.cpp
  timeline.cpp
  undo.cpp
  vcpkgstate.cpp
  vim.cpp
  wave.cpp
  waveanalog.cpp
  wavefst.cpp
  waveila.cpp
  wavewire.cpp
)
target_include_directories(blit_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(blit_core PUBLIC blit_base Threads::Threads)
# (FST dumps are read through libfst, blit_fst.)
target_link_libraries(blit_core PUBLIC blit_fst)
# Another machine's files, terminals and profiles: blit's agent runs there
# (src/agent), and what blit and it say to one another (protocol.hpp) is
# the agent's, in its folder.
if(NOT WIN32)
  target_sources(blit_core PRIVATE
    fsio.cpp
    history.cpp
    openmp.cpp
    profile.cpp
    pty.cpp
    remote.cpp
    remotewatch.cpp
    sample.cpp
    term.cpp
    topology.cpp
    usb.cpp
  )
  target_include_directories(blit_core PUBLIC ${CMAKE_SOURCE_DIR}/src/agent)
  # (USB devices, for the probe picker: usb.cpp reads them through IOKit.)
  if(APPLE)
    target_link_libraries(blit_core PUBLIC "-framework IOKit" "-framework CoreFoundation")
  endif()
  # (A terminal's pictures may come zlib compressed: kitty's graphics protocol.)
  target_link_libraries(blit_core PUBLIC ZLIB::ZLIB)
  add_dependencies(blit_core blit-agent)
  set_property(SOURCE remote.cpp APPEND PROPERTY COMPILE_DEFINITIONS BLIT_AGENT_HERE="${CMAKE_BINARY_DIR}/blit-agent")
  if(BLIT_DEV AND NOT APPLE)
    # (The tests' builds use the Linux agent built here, from these sources,
    # rather than the fetched one: remote.cpp.)
    set_property(SOURCE remote.cpp APPEND PROPERTY COMPILE_DEFINITIONS BLIT_AGENT_PREFER_HERE=1)
  endif()
  # The Linux agents: fetched, or built here (cmake/agents.cmake), each
  # passed to remote.cpp as the file it embeds.
  include(${CMAKE_SOURCE_DIR}/cmake/agents.cmake)
  set(blit_agent_files "${CMAKE_BINARY_DIR}/blit-agent")
  foreach(pair x86_64:X64 aarch64:ARM64 armv7:ARMV7 riscv64:RISCV64)
    string(REPLACE ":" ";" pair "${pair}")
    list(GET pair 0 arch)
    list(GET pair 1 macro)
    if(BLIT_AGENT_FILE_${arch})
      set_property(SOURCE remote.cpp APPEND PROPERTY COMPILE_DEFINITIONS BLIT_AGENT_LINUX_${macro}="${BLIT_AGENT_FILE_${arch}}")
      list(APPEND blit_agent_files "${BLIT_AGENT_FILE_${arch}}")
      set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${BLIT_AGENT_FILE_${arch}}")
    endif()
  endforeach()
  # (The agents' sums, in a header remote.cpp includes: ccache does not
  # know of the files #embed reads, and would give back a remote.cpp
  # carrying the agents as they were. src/agent/sums.cmake.)
  set(blit_agent_sums "${CMAKE_BINARY_DIR}/agent_sums/agent_sums.h")
  add_custom_command(OUTPUT "${blit_agent_sums}"
    COMMAND ${CMAKE_COMMAND} "-DOUT=${blit_agent_sums}" "-DFILES=${blit_agent_files}" -P "${CMAKE_SOURCE_DIR}/src/agent/sums.cmake"
    DEPENDS blit-agent ${blit_agent_files} "${CMAKE_SOURCE_DIR}/src/agent/sums.cmake"
    VERBATIM)
  target_sources(blit_core PRIVATE "${blit_agent_sums}")
  set_property(SOURCE remote.cpp APPEND PROPERTY INCLUDE_DIRECTORIES "${CMAKE_BINARY_DIR}/agent_sums")
  set_source_files_properties(remote.cpp PROPERTIES OBJECT_DEPENDS "${blit_agent_files};${blit_agent_sums}")
  # The allocation sampler (src/alloc), which profile.cpp embeds.
  add_dependencies(blit_core blit_alloc)
  set(blit_alloc_file "${CMAKE_BINARY_DIR}/${CMAKE_SHARED_LIBRARY_PREFIX}blit_alloc${CMAKE_SHARED_LIBRARY_SUFFIX}")
  set_property(SOURCE profile.cpp APPEND PROPERTY COMPILE_DEFINITIONS BLIT_ALLOC_HERE="${blit_alloc_file}")
  set_source_files_properties(profile.cpp PROPERTIES OBJECT_DEPENDS "${blit_alloc_file}")
endif()

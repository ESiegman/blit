# blit_core: editing, settings, files here and on other
# machines, and the engines that know no window (timelines and waveforms,
# ELF files and address to source, the fault report's tables, builds'
# output read): no SDL, no GPU.
add_library(blit_core STATIC
  actionrank.cpp
  addrsrc.cpp
  amdgpus.cpp
  amdtools.cpp
  armtools.cpp
  asmsource.cpp
  askhistory.cpp
  boardactions.cpp
  buildgo.cpp
  buildgpu.cpp
  buildhdlgen.cpp
  buildmatch.cpp
  buildmatlab.cpp
  buildprogress.cpp
  buildread.cpp
  buildscan.cpp
  buildrust.cpp
  buildsuites.cpp
  buildtests.cpp
  buildtools.cpp
  buildvalidation.cpp
  calc.cpp
  carry.cpp
  codetext.cpp
  commandcheck.cpp
  commanduse.cpp
  compiletimes.cpp
  numberchange.cpp
  config.cpp
  settingdocs.cpp
  crashscan.cpp
  cxxtext.cpp
  digraphs.cpp
  dot.cpp
  dwarf.cpp
  editor.cpp
  dumpesp.cpp
  dumpflash.cpp
  dumpimage.cpp
  dumpserver.cpp
  elf.cpp
  failurecause.cpp
  fault.cpp
  filewatch.cpp
  findmore.cpp
  fwimage.cpp
  hexfind.cpp
  hexindex.cpp
  hexrows.cpp
  hops.cpp
  windowshost.cpp
  webget.cpp
  hwtools.cpp
  inflate.cpp
  ioc.cpp
  itm.cpp
  job.cpp
  keymap.cpp
  keyreport.cpp
  linediff.cpp
  matlab.cpp
  mca.cpp
  memview.cpp
  missing.cpp
  netlog.cpp
  npy.cpp
  openwhy.cpp
  overrides.cpp
  paste.cpp
  pio.cpp
  problemfilter.cpp
  profilematch.cpp
  remarks.cpp
  rtos.cpp
  runlines.cpp
  rustname.cpp
  sizemap.cpp
  snippet.cpp
  stackdepth.cpp
  streamplot.cpp
  structedit.cpp
  tabnames.cpp
  threads.cpp
  threadstart.cpp
  treehost.cpp
  undo.cpp
  vcpkgstate.cpp
  vim.cpp
  waveanalog.cpp
  wordcount.cpp
  workspacefile.cpp
)
target_include_directories(blit_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# (What blit and its agent are both built with: src/agentcore, the buffer,
# the finder, the wave readers... over blit_base.)
target_link_libraries(blit_core PUBLIC blit_agentcore blit_base Threads::Threads)
# Another machine's files, terminals and profiles: blit's agent runs there
# (src/agent), and what blit and it say to one another (protocol.hpp) is
# the agent's, in its folder.
if(NOT WIN32)
  target_sources(blit_core PRIVATE
    discarded.cpp
    filepast.cpp
    filetx.cpp
    filewrite.cpp
    fsio.cpp
    package.cpp
    pyhelper.cpp
    history.cpp
    namedconfigs.cpp
    keptviews.cpp
    openmp.cpp
    profile.cpp
    remote.cpp
    remotewatch.cpp
    blitstate.cpp
    finishedruns.cpp
    runfeed.cpp
    runfilter.cpp
    runresults.cpp
    statedb.cpp
    keptoutput.cpp
    term.cpp
    termkeep.cpp
    topology.cpp
    unsaved.cpp
  )
  target_include_directories(blit_core PUBLIC ${CMAKE_SOURCE_DIR}/src/agent)
  # (A terminal's pictures may come zlib compressed: kitty's graphics protocol.)
  target_link_libraries(blit_core PUBLIC ZLIB::ZLIB)
  add_dependencies(blit_core blit-agent)
  set_property(SOURCE remote.cpp APPEND PROPERTY COMPILE_DEFINITIONS BLIT_AGENT_HERE="${CMAKE_BINARY_DIR}/blit-agent")
  if(BLIT_DEV)
    # (What the tests' stand-in for a Windows machine is given: tests/fake-windows.py;
    # and their limit on a table fetched whole: Remote::table_fetch_most.)
    set_property(SOURCE remote.cpp APPEND PROPERTY COMPILE_DEFINITIONS BLIT_AGENT_STANDIN=1 BLIT_DEV=1)
    # (And a folder that is as if on another disk: carry.cpp's rename_here.)
    set_property(SOURCE carry.cpp APPEND PROPERTY COMPILE_DEFINITIONS BLIT_DEV=1)
  endif()
  if(BLIT_DEV AND NOT APPLE)
    # (The tests' builds use the Linux agent built here, from these sources,
    # rather than the fetched one: remote.cpp.)
    set_property(SOURCE remote.cpp APPEND PROPERTY COMPILE_DEFINITIONS BLIT_AGENT_PREFER_HERE=1)
  endif()
  # Linux's agents, Windows's and other Macs': fetched, or built here (cmake/agents.cmake), each
  # passed to remote.cpp as the file it embeds.
  include(${CMAKE_SOURCE_DIR}/cmake/agents.cmake)
  set(blit_agent_files "${CMAKE_BINARY_DIR}/blit-agent")
  foreach(pair x86_64:LINUX_X64 aarch64:LINUX_ARM64 armv7:LINUX_ARMV7 riscv64:LINUX_RISCV64 windows:WINDOWS
               darwin_arm64:DARWIN_ARM64 darwin_x86_64:DARWIN_X64)
    string(REPLACE ":" ";" pair "${pair}")
    list(GET pair 0 arch)
    list(GET pair 1 macro)
    if(BLIT_AGENT_FILE_${arch})
      set_property(SOURCE remote.cpp APPEND PROPERTY COMPILE_DEFINITIONS BLIT_AGENT_${macro}="${BLIT_AGENT_FILE_${arch}}")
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
  # (Its sum too, for ccache, as the agents' above.)
  set(blit_alloc_sum "${CMAKE_BINARY_DIR}/alloc_sums/alloc_sums.h")
  add_custom_command(OUTPUT "${blit_alloc_sum}"
    COMMAND ${CMAKE_COMMAND} "-DOUT=${blit_alloc_sum}" "-DFILES=${blit_alloc_file}" -P "${CMAKE_SOURCE_DIR}/src/agent/sums.cmake"
    DEPENDS blit_alloc "${CMAKE_SOURCE_DIR}/src/agent/sums.cmake"
    VERBATIM)
  target_sources(blit_core PRIVATE "${blit_alloc_sum}")
  set_property(SOURCE profile.cpp APPEND PROPERTY INCLUDE_DIRECTORIES "${CMAKE_BINARY_DIR}/alloc_sums")
  set_source_files_properties(profile.cpp PROPERTIES OBJECT_DEPENDS "${blit_alloc_file};${blit_alloc_sum}")
endif()

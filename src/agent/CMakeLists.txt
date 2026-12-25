# blit-agent: blit's agent, which runs on another machine whose files blit
# works on (blit_core's remote.*). This machine's kind of agent is built here
# (for any Mac of its kind, not just this one's processor) and carried
# inside blit, as are Linux's, Windows's (its own part: windows/) and the other
# kind of Mac's, which build.sh here builds (GCC 16 in a
# container; on a Mac for a Mac's) and which are published as a release's assets and fetched at
# configure time (src/agent/agents.cmake, cmake/agents.cmake). Its own
# source is here; the rest is blit_agentcore (src/agentcore), the same
# objects blit is built with: the finder, its pumps, kTable's and kQuery's
# readers (SQLite: another machine's databases asked there), kSample, and
# kWave's dumps read there, as blit reads them, and only their lanes sent.
if(NOT WIN32)
  add_executable(blit-agent blit-agent.cpp)
  target_include_directories(blit-agent PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(blit-agent PRIVATE blit_agentcore Threads::Threads blit_sqlite)
  if(APPLE AND CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64")
    target_compile_options(blit-agent PRIVATE -mcpu=apple-m1)
  endif()
  blit_static_runtime(blit-agent)
endif()

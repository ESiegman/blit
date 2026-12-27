# The agents blit embeds (src/core/remote.cpp): Linux's, one per processor,
# Windows's ("windows" below) and the Macs' ("darwin_ARCH"; not the kind
# this Mac is, whose agent is built with blit). Each comes from, in this order:
#   1. agents/bin/blit-agent-linux-ARCH (blit-agent-windows-x86_64.exe, blit-agent-darwin-ARCH) at the top of the sources, when
#      there is one: built here by src/agent/build.sh (not kept in git);
#   2. the build folder's agents/, fetched before and still matching
#      src/agent/agents.cmake's SHA-256;
#   3. the release src/agent/agents.cmake names, downloaded now
#      (BLIT_FETCH_AGENTS) and checked against that SHA-256.
# A download that fails leaves blit without that agent (a warning: blit
# then says it has no agent for such a machine), unless
# BLIT_REQUIRE_AGENTS, as releases build. A download whose sum is not the
# manifest's always stops the configure. (A release made before there was
# an agent for Windows, or for Macs, names none: blit then says it has none.)
# Sets BLIT_AGENT_FILE_<arch> to the file, or to nothing.
include_guard(GLOBAL)
include("${CMAKE_SOURCE_DIR}/src/agent/agents.cmake")

option(BLIT_FETCH_AGENTS "Download the agents blit embeds from the release src/agent/agents.cmake names" ON)
option(BLIT_REQUIRE_AGENTS "Fail the configure when an agent cannot be had (releases)" OFF)
set(BLIT_AGENTS_URL "" CACHE STRING "Where the agents are downloaded from instead of their release (a URL base; file:// works)")
# (Empty unless it is given, not the release's address: a build folder keeps
# what the cache has, and asked the old release for the new agents after
# agents.cmake named another. One that has such an address still lets it go.)
set(blit_agents_releases "https://github.com/ESiegman/blit/releases/download")
if(BLIT_AGENTS_URL MATCHES "^${blit_agents_releases}/agents-[0-9a-f]+$")
  set_property(CACHE BLIT_AGENTS_URL PROPERTY VALUE "")
endif()
set(blit_agents_url "${BLIT_AGENTS_URL}")
if(blit_agents_url STREQUAL "")
  set(blit_agents_url "${blit_agents_releases}/${BLIT_AGENTS_TAG}")
endif()

set(blit_agent_arches x86_64 aarch64 armv7 riscv64 windows darwin_arm64 darwin_x86_64)
if(APPLE)
  list(REMOVE_ITEM blit_agent_arches "darwin_${CMAKE_SYSTEM_PROCESSOR}")
endif()
set(blit_agents_dir "${CMAKE_BINARY_DIR}/agents")

# The file's name, and what is worked on with it.
function(blit_agent_name arch name_out machines_out)
  if(arch STREQUAL "windows")
    set(${name_out} "blit-agent-windows-x86_64.exe" PARENT_SCOPE)
    set(${machines_out} "Windows" PARENT_SCOPE)
  elseif(arch MATCHES "^darwin_(.*)$")
    set(${name_out} "blit-agent-darwin-${CMAKE_MATCH_1}" PARENT_SCOPE)
    set(${machines_out} "macOS ${CMAKE_MATCH_1}" PARENT_SCOPE)
  else()
    set(${name_out} "blit-agent-linux-${arch}" PARENT_SCOPE)
    set(${machines_out} "Linux ${arch}" PARENT_SCOPE)
  endif()
endfunction()

function(blit_agent_missing arch why)
  blit_agent_name(${arch} name machines)
  string(REGEX REPLACE "^darwin_" "darwin-" build "${arch}")
  if(BLIT_REQUIRE_AGENTS)
    message(FATAL_ERROR "${name}: ${why} (BLIT_REQUIRE_AGENTS)")
  endif()
  message(WARNING "${name}: ${why}; blit is built without it, and cannot work on ${machines} machines. "
                  "Build it with src/agent/build.sh ${build}, or set BLIT_AGENTS_URL.")
endfunction()

foreach(arch IN LISTS blit_agent_arches)
  blit_agent_name(${arch} name machines)
  set(local "${CMAKE_SOURCE_DIR}/agents/bin/${name}")
  set(fetched "${blit_agents_dir}/${name}")
  set(want "${BLIT_AGENT_SHA256_${arch}}")
  set(BLIT_AGENT_FILE_${arch} "")
  if(EXISTS "${local}")
    message(STATUS "${name}: the one built here (agents/bin)")
    set(BLIT_AGENT_FILE_${arch} "${local}")
  elseif(want STREQUAL "")
    message(STATUS "${name}: the release src/agent/agents.cmake names has none")
  else()
    set(have "")
    if(EXISTS "${fetched}")
      file(SHA256 "${fetched}" have)
    endif()
    if(have STREQUAL want)
      set(BLIT_AGENT_FILE_${arch} "${fetched}")
    elseif(NOT BLIT_FETCH_AGENTS)
      blit_agent_missing(${arch} "not in agents/bin, and BLIT_FETCH_AGENTS is off")
    else()
      set(url "${blit_agents_url}/${name}")
      message(STATUS "${name}: downloading ${url}")
      file(MAKE_DIRECTORY "${blit_agents_dir}")
      set(part "${fetched}.part")
      file(DOWNLOAD "${url}" "${part}" STATUS st INACTIVITY_TIMEOUT 30 TIMEOUT 300 TLS_VERIFY ON)
      list(GET st 0 code)
      if(NOT code EQUAL 0)
        list(GET st 1 msg)
        file(REMOVE "${part}")
        blit_agent_missing(${arch} "cannot be downloaded from ${url}: ${msg}")
      else()
        file(SHA256 "${part}" got)
        if(NOT got STREQUAL want)
          file(REMOVE "${part}")
          message(FATAL_ERROR "${name} from ${url} has SHA-256 ${got}, not ${want} (src/agent/agents.cmake): not used")
        endif()
        file(RENAME "${part}" "${fetched}")
        file(CHMOD "${fetched}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
        set(BLIT_AGENT_FILE_${arch} "${fetched}")
      endif()
    endif()
  endif()
endforeach()

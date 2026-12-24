# Writes OUT, a header a source includes (remote.cpp, profile.cpp): the
# SHA-256 of each file made by the build that it embeds (FILES: the agents,
# the allocation sampler), as text the compiler sees. A compiler cache (ccache) does
# not know of the files #embed reads, so without it an agent built again
# would leave blit carrying the old one, from the cache. Written only when
# a sum changed, so that the source is not compiled again for nothing.
#   cmake -DOUT=agent_sums.h -DFILES="a;b" -P sums.cmake
set(text "// Written by src/agent/sums.cmake: files the build made and embeds, by their contents.\n")
string(APPEND text "[[maybe_unused]] static constexpr const char* kEmbeddedSums[] = {\n")
foreach(f IN LISTS FILES)
  set(sum "none")
  if(EXISTS "${f}")
    file(SHA256 "${f}" sum)
  endif()
  get_filename_component(name "${f}" NAME)
  string(APPEND text "    \"${name} ${sum}\",\n")
endforeach()
string(APPEND text "};\n")
set(old "")
if(EXISTS "${OUT}")
  file(READ "${OUT}" old)
endif()
if(NOT old STREQUAL text)
  file(WRITE "${OUT}" "${text}")
endif()

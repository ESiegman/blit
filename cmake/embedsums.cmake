# Each source that embeds a file by its name (#embed "FILE") compiled with
# the sum of what it embeds, as BLIT_EMBED_SUM, which nothing reads: a
# compiler cache (ccache) does not know of the files #embed reads, and would
# give back the program with a file as it was (a shell's integration, the
# example config). Changing one of them configures again. (The files a build
# makes, embedded by a macro, have their sums in a header instead:
# src/agent/sums.cmake.) Included last, by CMakeLists.txt: it adds to
# properties that the files before it set.
file(GLOB_RECURSE blit_embedders ${CMAKE_SOURCE_DIR}/src/*.cpp ${CMAKE_SOURCE_DIR}/tests/*.cpp)
foreach(source IN LISTS blit_embedders)
  file(STRINGS "${source}" lines REGEX "^#embed \"")
  if(NOT lines)
    continue()
  endif()
  get_filename_component(folder "${source}" DIRECTORY)
  set(sums "")
  foreach(line IN LISTS lines)
    string(REGEX REPLACE "^#embed \"([^\"]+)\".*" "\\1" name "${line}")
    get_filename_component(embedded "${folder}/${name}" ABSOLUTE)
    if(EXISTS "${embedded}")
      file(SHA256 "${embedded}" sum)
      string(APPEND sums "${sum}")
      set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${embedded}")
    endif()
  endforeach()
  string(SHA256 sum "${sums}")
  # (For the tests' programs, made in the top folder, and for blit.)
  set_property(SOURCE "${source}" DIRECTORY ${CMAKE_SOURCE_DIR} TARGET_DIRECTORY blit APPEND PROPERTY COMPILE_DEFINITIONS BLIT_EMBED_SUM=_${sum})
endforeach()

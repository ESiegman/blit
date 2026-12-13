# blit_alloc: the allocation sampler a profile of allocations puts into the
# program: a shared library built here, which blit carries (blit_core's
# profile.cpp embeds it, and writes it out when it is wanted).
if(NOT WIN32)
  add_library(blit_alloc SHARED
    blit_alloc.c
  )
  set_target_properties(blit_alloc PROPERTIES INTERPROCEDURAL_OPTIMIZATION OFF INTERPROCEDURAL_OPTIMIZATION_DEBUG OFF INTERPROCEDURAL_OPTIMIZATION_RELEASE OFF)
  target_compile_options(blit_alloc PRIVATE -O2 -fno-omit-frame-pointer)
  target_link_libraries(blit_alloc PRIVATE ${CMAKE_DL_LIBS} Threads::Threads)
endif()

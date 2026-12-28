# The Debug builds that check themselves as they run, and the one that
# counts the lines it runs (included by the root CMakeLists.txt, after
# BLIT_DEV is set; BLIT_SANITIZE, BLIT_TSAN and BLIT_COVERAGE are its options).
# A Debug build that checks itself as it runs (-DBLIT_SANITIZE=ON):
# memory read or written out of bounds or after it was freed, overflows
# and other undefined behaviour (each stops the program), an index past a
# vector's end. Slower, with larger stack frames: for the tests, not the
# benchmarks. The C++ only: the Objective-C side and the allocation
# sampler (a library of its own, put into other programs) are as they are,
# but for the sampler's stress test, which is built with it (CMakeLists.txt).
# (Both with -g1: a report's stack has its functions and lines all the same,
# and the build is half as large. With all of it, the tests' programs no
# longer fit on the disk of the machine the nightly builds them on.)
if(BLIT_DEV AND BLIT_SANITIZE)
  # (RTTI in every file, not only in those that use MicroTeX: the check of an
  # object's kind reads it from the vtable, and the linker keeps one file's
  # copy of std::shared_ptr's for all of them.)
  set(blit_sanitize -fsanitize=address,undefined -fno-sanitize-recover=undefined -frtti -fno-omit-frame-pointer -g1 -D_GLIBCXX_ASSERTIONS -D_GLIBCXX_SANITIZE_VECTOR)
  if(NOT BLIT_OPTIMIZE_DEBUG)
    # (-O1, as the sanitizers' makers advise: unoptimized, the checked
    # program is slow enough that the tests that go by time fail.)
    list(APPEND blit_sanitize -O1)
  endif()
  add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:${blit_sanitize}>")
  add_link_options("$<$<LINK_LANGUAGE:CXX>:-fsanitize=address,undefined>")
endif()
# Races between threads (-DBLIT_TSAN=ON): a read and a write of the same
# memory on two threads with nothing ordering them, a lock taken in two
# orders. The nightly workflow runs the tests that are programs of their own
# (not the driven suites, which a TSan build is too slow for) with it.
if(BLIT_DEV AND BLIT_TSAN)
  if(BLIT_SANITIZE)
    message(FATAL_ERROR "BLIT_TSAN and BLIT_SANITIZE cannot be on together (ThreadSanitizer and AddressSanitizer)")
  endif()
  add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:-fsanitize=thread;-fno-omit-frame-pointer;-g1;-O1>")
  add_link_options("$<$<LINK_LANGUAGE:CXX>:-fsanitize=thread>")
endif()
# The lines the tests run (-DBLIT_COVERAGE=ON): gcov's counts, which
# gcovr makes a report of (the nightly workflow's coverage job, weekly).
if(BLIT_DEV AND BLIT_COVERAGE)
  add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:--coverage;-fprofile-update=atomic>")
  if(NOT BLIT_OPTIMIZE_DEBUG)
    # (-O1, whose lines are still those of the source: unoptimized, all the
    # tests take longer than GitHub lets a job run. The libraries in C,
    # which are not counted, as in a release.)
    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:-O1;-g1>" "$<$<COMPILE_LANGUAGE:C>:-O2;-g0>")
  endif()
  add_compile_definitions(BLIT_COVERAGE)  # (its limits on time: tests/slowdown.hpp)
  add_link_options("$<$<LINK_LANGUAGE:CXX>:--coverage>")
endif()

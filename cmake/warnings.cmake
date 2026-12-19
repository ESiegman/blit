# The compiler's warnings for blit's own C++ (included by the root
# CMakeLists.txt, after BLIT_DEV is set).
# (GCC's flags are for the C++: the Metal side is Objective-C, built by
# Apple's compiler, below.)
add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:-Wall;-Wextra;-Wshadow;-fno-exceptions;-fno-rtti>")
# (CI's builds fail on a warning in blit's own code, -DBLIT_WERROR=ON:
# third_party's libraries are compiled with -w, so never fail for theirs.)
if(BLIT_WERROR)
  add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:-Werror>")
endif()
# A Debug build warns of more that is likely a mistake: an else-if whose
# condition is one already tested, an if (or a ?:) whose two branches are
# the same, && and || that cannot be what was meant, a format that is not
# a literal, a virtual function overridden without `override`, const cast
# away, an array sized at run time. The code has none of them; this keeps
# it so. (GCC's names for them.)
if(BLIT_DEV AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:-Wduplicated-cond;-Wduplicated-branches;-Wlogical-op;-Wformat=2;-Wsuggest-override;-Wcast-qual;-Wvla>")
endif()

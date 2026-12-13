# cmake -DIN=FILE -DOUT=FILE.inc [-DCHARS=1] -P cmake/embed.cmake
# FILE's bytes as a C list, each followed by a comma: what `#embed FILE
# suffix(, )` gives, for a compiler without #embed (src/core/compat.hpp). With
# CHARS, as character literals ('\x2f',...) for an array of char, where a
# byte over 0x7f written as a number would be a narrowing; else as numbers
# (0x2f,...) for an array of unsigned char.
file(READ "${IN}" hex HEX)
if(CHARS)
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "'\\\\x\\1'," bytes "${hex}")
else()
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
endif()
file(WRITE "${OUT}.new" "${bytes}\n")
file(COPY_FILE "${OUT}.new" "${OUT}" ONLY_IF_DIFFERENT)
file(REMOVE "${OUT}.new")

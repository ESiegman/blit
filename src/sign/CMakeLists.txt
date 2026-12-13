# blit_sign: release signatures (sign.hpp): packaging/release-key.pub, the
# release key's public half, built in when it is there, with any backup
# keys after it in the same file (each its comment line and its base64
# line: a release signed by any is taken). A build without it checks
# updates by their SHA-256 alone, as before there were signatures.
add_library(blit_sign STATIC
  sign.cpp
)
target_link_libraries(blit_sign PUBLIC blit_monocypher blit_slhdsa)
target_include_directories(blit_sign PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(blit_sign PRIVATE BLIT_DEV=$<BOOL:${BLIT_DEV}>)
set(BLIT_RELEASE_KEY_FILE ${CMAKE_SOURCE_DIR}/packaging/release-key.pub)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${BLIT_RELEASE_KEY_FILE})
if(EXISTS ${BLIT_RELEASE_KEY_FILE})
  file(STRINGS ${BLIT_RELEASE_KEY_FILE} blit_key_lines REGEX "^[A-Za-z0-9+/=]+$")
  list(JOIN blit_key_lines "," blit_key)
  target_compile_definitions(blit_sign PRIVATE BLIT_RELEASE_KEY="${blit_key}")
endif()

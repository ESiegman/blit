# blit_archive: archives read as folders (archive.cpp): zip's deflate
# through zlib, a .tar.zst through the zstd blit_openexr already carries.
add_library(blit_archive STATIC
  archive.cpp
  elfunpack.cpp
)
target_include_directories(blit_archive PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(blit_archive SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/third_party/openexr/external/zstd/lib)
target_link_libraries(blit_archive PUBLIC blit_core blit_openexr ZLIB::ZLIB)

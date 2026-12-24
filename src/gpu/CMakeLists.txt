# blit_gpu: the GPU interface (gpu.h) and pictures read into pixels
# (picture.h): Metal on Apple's systems, Vulkan elsewhere. The Metal side is
# Objective-C, which needs Apple's compiler (GCC cannot read Apple's
# framework headers); it talks to the rest through a C interface, so the two
# compilers' C++ libraries never meet, and is left out of link-time
# optimization: the two compilers' LTO objects do not mix. Image files are
# read there by the system's ImageIO, SVG by AppKit, PDFs' text, links and
# outline by PDFKit; the editor's other Objective-C (macapp.m, spell_mac.m,
# watch_mac.m) is compiled here with it. Elsewhere the Vulkan side is C++
# like the rest, makes the window's surface through SDL, and links the
# Vulkan loader.
if(APPLE)
  # (Objective-C whatever C's compiler is: once C is on too, CMake would
  # give the .m files to it, and GCC, where CC names it, cannot read
  # the SDK's headers.)
  set_source_files_properties(gpu_metal.m macapp.m picture_mac.m shader_metal.m spell_mac.m watch_mac.m PROPERTIES LANGUAGE OBJC)
  add_library(blit_gpu STATIC
    gpu_metal.m
    macapp.m
    picture_mac.m
    shader_metal.m
    spell_mac.m
    watch_mac.m
  )
  target_compile_options(blit_gpu PRIVATE -fobjc-arc -Wall -Wextra)
  target_link_libraries(blit_gpu PUBLIC "-framework Metal" "-framework QuartzCore" "-framework Foundation" "-framework CoreGraphics" "-framework ImageIO" "-framework AppKit" "-framework PDFKit" "-framework CoreServices")
  # (blit.app's notifications, macapp.m: a task that ended behind another window.)
  target_link_libraries(blit_gpu PUBLIC "-framework UserNotifications")
  set_target_properties(blit_gpu PROPERTIES INTERPROCEDURAL_OPTIMIZATION OFF)
else()
  # Vulkan's C headers are vendored (third_party/vulkan-headers: 1.4.363,
  # Apache-2.0 or MIT), as new as the backend asks for whatever the system
  # has; the loader is the system's.
  find_library(BLIT_VULKAN_LOADER NAMES vulkan libvulkan.so.1 REQUIRED)
  add_library(blit_gpu STATIC
    gpu_vulkan.cpp
    picture_linux.cpp
    shader_vulkan.cpp
    spirvread.cpp
    vulkan_pick.cpp
  )
  target_include_directories(blit_gpu SYSTEM PUBLIC ${CMAKE_SOURCE_DIR}/third_party/vulkan-headers/include)
  target_link_libraries(blit_gpu PUBLIC ${BLIT_VULKAN_LOADER} SDL3::SDL3 blit_base)
  # Without link-time optimization here too, as on a Mac: GCC 16.2's got a
  # test in picture_linux.cpp wrong (Nov 2026: `w <= 0` with w = 240 came out
  # true, and an SVG asked for at 240 x 180 was drawn 1 x 1), and nothing in
  # these two files gains from it. (The build type's own setting, which a
  # Debug build compiled like a release has on, wins over the plain one.)
  set_target_properties(blit_gpu PROPERTIES INTERPROCEDURAL_OPTIMIZATION OFF INTERPROCEDURAL_OPTIMIZATION_DEBUG OFF INTERPROCEDURAL_OPTIMIZATION_RELEASE OFF)
  # Pictures (picture_linux.cpp): PNG, JPEG, GIF and WebP by their own
  # libraries, linked in (small, and nothing at startup); SVG by librsvg,
  # drawing through cairo, loaded when first wanted (they bring GLib and
  # much more): only its headers are needed to build, and without them
  # blit builds without SVG. PDFs are read by poppler's programs (pdfinfo,
  # pdftoppm, pdftotext, pdftohtml), run apart: poppler is GPL, and is not
  # loaded into blit (the owner's answer 40).
  find_package(PNG REQUIRED)
  find_package(GIF REQUIRED)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(BLIT_PICTURES REQUIRED IMPORTED_TARGET libturbojpeg libwebp libwebpdemux)
  target_link_libraries(blit_gpu PUBLIC PNG::PNG GIF::GIF PkgConfig::BLIT_PICTURES ${CMAKE_DL_LIBS})
  pkg_check_modules(BLIT_RSVG librsvg-2.0 cairo)
  if(BLIT_RSVG_FOUND)
    target_include_directories(blit_gpu SYSTEM PRIVATE ${BLIT_RSVG_INCLUDE_DIRS})
    target_compile_definitions(blit_gpu PRIVATE BLIT_HAVE_RSVG=1)
  else()
    message(STATUS "librsvg's headers not found: building without SVG")
  endif()
endif()
target_include_directories(blit_gpu PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

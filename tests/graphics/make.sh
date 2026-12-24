#!/bin/sh
# Makes frame.* and glframe.* again: both programs built, run under Xvfb on
# Mesa's software drivers (llvmpipe, lavapipe) with RenderDoc's library in
# them, then each capture written out as XML too by RenderDoc itself.
#   make.sh RENDERDOC_PREFIX INCLUDE OUT
# (RENDERDOC_PREFIX/lib/librenderdoc.so and .../bin/renderdoccmd: 1.47; INCLUDE has renderdoc_app.h)
# Needs a C compiler, glslangValidator, xvfb-run, and Vulkan's, OpenGL's and X11's headers.
set -eu
rdc=$1 app=$2 out=$(cd "$3" && pwd) here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cp "$here"/*.c "$here"/scene.* "$here"/shade.comp "$work"
cd "$work"
for s in scene.vert scene.frag shade.comp; do
    glslangValidator -V --vn "$(echo $s | tr . _)" -o $s.h $s
done
cc -std=c2x -g -O1 -I"$app" -o frame frame.c -lvulkan -lX11 -ldl
cc -std=c2x -O1 -I"$app" -o glframe glframe.c -lGL -lX11 -ldl
export HOME="$work" LIBGL_ALWAYS_SOFTWARE=1 ENABLE_VULKAN_RENDERDOC_CAPTURE=1
VK_ICD_FILENAMES=$(ls /usr/share/vulkan/icd.d/lvp*.json)
export VK_ICD_FILENAMES
"$rdc/bin/renderdoccmd" vulkanlayer --register --user || true
for p in frame glframe; do
    xvfb-run -a -s "-screen 0 400x300x24" env LD_PRELOAD="$rdc/lib/librenderdoc.so" ./$p $p
    mv "$(ls $p*.rdc)" "$out/$p.rdc"
    "$rdc/bin/renderdoccmd" convert -f "$out/$p.rdc" -o "$out/$p.zip.xml" -c zip.xml
done

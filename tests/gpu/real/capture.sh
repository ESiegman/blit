#!/bin/sh
# tests/graphics/frame.c drawn by the real GPU and captured by RenderDoc:
# capture.sh SOURCES OUT, DEVICE=1002:744c PCI=pci-0000_03_00_0 the GPU. Its
# window is on a Weston of its own with no screen, whose Xwayland gives the
# DRI3 a real driver presents with (Xvfb has none). Mesa's own profiler
# (MESA_VK_TRACE=rgp) is left out: it hung an RX 7900 XT.
set -eu
here=$(cd "$1/graphics" && pwd)
mkdir -p "$2"; out=$(cd "$2" && pwd); cd "$out"
cp "$here"/frame.c "$here"/*.h "$here"/scene.* "$here"/shade.comp . 2>/dev/null || true
for s in scene.vert scene.frag shade.comp; do glslangValidator -V --vn "$(echo $s | tr . _)" -o $s.h $s >/dev/null; done
cc -std=c2x -g -O1 -o frame frame.c -lvulkan -lX11 -ldl
export DRI_PRIME="${PCI:-pci-0000_03_00_0}" MESA_VK_DEVICE_SELECT="${DEVICE:-1002:744c}!"
XDG_RUNTIME_DIR=$(mktemp -d "$out/run.XXXX"); export XDG_RUNTIME_DIR; chmod 700 "$XDG_RUNTIME_DIR"
cat > inside.sh <<'IN'
#!/bin/sh
export VK_DRIVER_FILES=/usr/share/vulkan/icd.d/radeon_icd.json
echo "display $DISPLAY"
timeout 20 ./frame; echo "plain: exit $?"
ENABLE_VULKAN_RENDERDOC_CAPTURE=1 LD_PRELOAD=/usr/lib/librenderdoc.so timeout 30 ./frame frame; echo "captured: exit $?"
IN
chmod +x inside.sh
renderdoccmd vulkanlayer --register --user >/dev/null 2>&1 || true
[ -d /tmp/.X11-unix ] || mkdir -m 1777 /tmp/.X11-unix  # (the test account's own /tmp has none)
timeout 70 weston --backend=headless --renderer=gl --xwayland --socket=blit-capture --width=640 --height=480 --idle-time=0 --log=weston.log -- ./inside.sh || echo "weston: exit $?"
rm -rf "$XDG_RUNTIME_DIR"
ls -la "$out"

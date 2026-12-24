cd /tmp/gfx; for s in scene.vert scene.frag shade.comp; do glslangValidator -V --vn ${s/./_} -o $s.h $s >/dev/null; done
gcc-16 -g -O1 -o frame frame.c -lvulkan -lX11 -ldl && gcc-16 -O1 -o glframe glframe.c -lGL -lX11 -ldl || exit 1
export RDC=/nix/store/g240zn488c98jx7nbm1yl3flhvbgcqwx-renderdoc-1.47 HOME=/root/h VK_ICD_FILENAMES=$(ls /usr/share/vulkan/icd.d/lvp*.json) LIBGL_ALWAYS_SOFTWARE=1
rm -f *.rdc; for p in frame glframe; do ENABLE_VULKAN_RENDERDOC_CAPTURE=1 xvfb-run -a -s "-screen 0 400x300x24" env LD_PRELOAD=$RDC/lib/librenderdoc.so ./$p $p; done
ls -la *.rdc
for f in *.rdc; do $RDC/bin/renderdoccmd convert -f $f -o ${f%.rdc}.zip.xml -c zip.xml; done; ls -la *.xml *.zip; 

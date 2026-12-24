#!/bin/sh
# The compiled shaders here, written again from their sources (tests/drive/shader.py's
# compilers give them back): needs glslangValidator, spirv-cross and slangc.
set -e
cd "$(dirname "$0")"
for s in tint green moving endless; do
    glslangValidator -V -R --aml --amb -S frag -o $s.spv $s.frag
    spirv-cross --msl --msl-version 20300 --output $s.metal $s.spv
done
for e in "shown fragment" "ramp compute"; do
    set -- $e
    slangc picture.slang -target spirv -entry $1 -stage $2 -o picture-$1.spv
    slangc picture.slang -target metal -entry $1 -stage $2 -o picture-$1.metal
done

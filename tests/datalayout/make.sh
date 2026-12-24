#!/bin/sh
# Makes the objects tests/datalayout has: the debug information of sim.cpp
# and sensor.c, by GCC (x86-64) and by clang (AArch64). They are kept in the
# repository, so that the tests need no compiler.
#   sh tests/datalayout/make.sh
set -e
cd "$(dirname "$0")"
f="-g -O0 -ffreestanding -ffile-prefix-map=$PWD=. -fno-eliminate-unused-debug-types"
x="-std=c++20 -fno-exceptions -fno-rtti -nostdinc++ -isystem stub"
g++-16 $f $x -c sim.cpp -o sim-gcc.o
clang++ $f -fstandalone-debug --target=aarch64-linux-gnu $x -c sim.cpp -o sim-clang.o
gcc-16 $f -c sensor.c -o sensor-gcc.o
clang $f -fstandalone-debug --target=aarch64-linux-gnu -c sensor.c -o sensor-clang.o

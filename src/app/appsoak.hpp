#pragma once
// What a soak test measures of a running blit, and the slow leaks it plants
// to see that it finds one (Debug builds only: the script verbs `usage`,
// `cputime` and `plant`, tests/drive/soaking.py).
#include <functional>
#include <string>

#include "common.hpp"

namespace blit {

// The CPU time the calling thread has used, in microseconds: what a piece of
// work costs, with neither its waits nor a busy machine in it.
double thread_cpu_us();

// This process now, on one line: "usage heap BYTES own BYTES resident BYTES
// files N threads N frame US". heap is what the program has allocated and
// not freed (0: not known here); files the descriptors open; frame the CPU
// time of the main thread to draw one, the median of `frames` calls of draw,
// so that neither the display nor a busy machine is in it.
std::string soak_usage(const std::function<void()>& draw, int frames);

// A leak of WHAT, N more each time it is asked: "heap N" bytes never freed,
// "files N" descriptors never closed, "threads N" that never end, "frames N"
// microseconds more for each frame soak_usage draws. False if it is none of them.
bool soak_plant(const std::string& what);

}  // namespace blit

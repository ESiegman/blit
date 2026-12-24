#pragma once
// Proton's profiles (Triton's own profiler: `proton.start("run")`, or
// `proton script.py`), read into blit's: the call tree it kept (Hatchet's
// form, as JSON or as MessagePack), or each launch of a kernel in time (its
// Chrome trace). A frame it knows the place of is named "FILE:LINE@FUNCTION":
// the Python that launched a kernel, where it was asked for the Python stack
// (context="python"), and with PC sampling the kernel's own lines.
//
// What a profile weighs is the finest thing that was measured: PC samples,
// else cycles (its instrumentation's), else the time on the GPU, else the
// time on the CPU.
#include <map>
#include <string>
#include <string_view>
#include <utility>

#include "common.hpp"

namespace blit {

struct Profile;

// Whether a file's bytes look like one of Proton's.
bool proton_profile(std::string_view bytes);
// It read. `kernels`: where each kernel is defined, by its name (as Triton's
// cache says: triton_places), for Proton names a kernel and not its place.
bool parse_proton(std::string bytes, const std::map<std::string, std::pair<std::string, u32>>& kernels, Profile* out, std::string* why);
// MessagePack as JSON ("" where it is not).
std::string msgpack_json(std::string_view bytes);

}  // namespace blit

// Which GPU draws, on a machine with more than one (gpu_vulkan.cpp's
// pick_device): kept apart from Vulkan so that tests/gpu_pick_test.cpp can
// check it on any machine.
//
// What was asked comes first: BLIT_GPU_PREFER in the environment (one run's),
// then window.gpu in init.lua. Neither ("auto", the default): a GPU chosen
// outside blit (DRI_PRIME, Mesa's device-select layer: MESA_VK_DEVICE_SELECT)
// keeps the loader's order; otherwise a GPU of its own first, which draws
// faster and is usually the one the monitors are plugged into (a desktop's
// built-in GPU, as a Ryzen's, copies every frame across to it), except on a
// machine with a battery, where the GPU built in is left to draw and the
// other to sleep, which saves watts.
#pragma once

#include <cstring>

namespace blit::gpupick {

enum class Kind { cpu, discrete, integrated, other };
enum class Prefer { automatic, integrated, discrete };

// "integrated" or "discrete"; anything else (null, "", "auto"): automatic.
inline Prefer parse(const char* s) {
    if (s && std::strcmp(s, "discrete") == 0) return Prefer::discrete;
    if (s && std::strcmp(s, "integrated") == 0) return Prefer::integrated;
    return Prefer::automatic;
}

// BLIT_GPU_PREFER's (env) over window.gpu's (config).
inline Prefer resolve(const char* config, const char* env) {
    const Prefer e = parse(env);
    return e != Prefer::automatic ? e : parse(config);
}

struct Situation {
    bool outside = false;    // DRI_PRIME or MESA_VK_DEVICE_SELECT set
    bool battery = false;    // the machine has a battery (a laptop)
    bool cpu_first = false;  // BLIT_SOFTWARE: drawing with the CPU asked for
};

// Higher first; equal ranks keep the loader's order (the first wins).
inline int rank(Kind k, Prefer p, const Situation& s) {
    if (k == Kind::cpu) return s.cpu_first ? 4 : 0;
    if (k == Kind::other) return p == Prefer::automatic && s.outside ? 3 : 1;
    if (p == Prefer::automatic) {
        if (s.outside) return 3;
        p = s.battery ? Prefer::integrated : Prefer::discrete;
    }
    const bool wanted = (k == Kind::discrete) == (p == Prefer::discrete);
    return wanted ? 3 : 2;
}

}  // namespace blit::gpupick

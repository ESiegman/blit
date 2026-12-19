// Which GPU draws on a machine with two (src/gpu/gpu_pick.hpp): what was
// asked (BLIT_GPU_PREFER, then window.gpu) over the automatic choice, which
// is a GPU of its own unless the machine has a battery or the GPU was chosen
// outside blit (DRI_PRIME, MESA_VK_DEVICE_SELECT).
#include <cstdio>
#include <initializer_list>

#include "gpu_pick.hpp"

using namespace blit::gpupick;

static int failed = 0;

static void check(const char* what, bool ok) {
    if (ok) return;
    std::printf("FAIL: %s\n", what);
    ++failed;
}

// The device pick_device would take from these, in the loader's order (the
// first of the highest rank).
static Kind pick(std::initializer_list<Kind> devices, Prefer p, Situation s) {
    Kind best = Kind::cpu;
    int best_rank = -1;
    for (Kind k : devices) {
        const int r = rank(k, p, s);
        if (r > best_rank) best_rank = r, best = k;
    }
    return best;
}

int main() {
    // Parsing and precedence: the environment's over init.lua's.
    check("parse discrete", parse("discrete") == Prefer::discrete);
    check("parse integrated", parse("integrated") == Prefer::integrated);
    check("parse auto", parse("auto") == Prefer::automatic);
    check("parse empty", parse("") == Prefer::automatic && parse(nullptr) == Prefer::automatic);
    check("the env var wins over window.gpu", resolve("integrated", "discrete") == Prefer::discrete);
    check("the env var wins over window.gpu (other way)", resolve("discrete", "integrated") == Prefer::integrated);
    check("window.gpu when the env var is unset", resolve("discrete", nullptr) == Prefer::discrete);
    check("window.gpu when the env var is empty", resolve("integrated", "") == Prefer::integrated);
    check("the env var over the default", resolve("auto", "discrete") == Prefer::discrete);
    check("neither: auto", resolve("auto", nullptr) == Prefer::automatic);

    // The machine the bug was found on: an integrated GPU listed first (a
    // Ryzen's Radeon 610M), a discrete one after it (an RX 7900 XT).
    const auto igpu_first = {Kind::integrated, Kind::discrete, Kind::cpu};
    const Situation desktop{};
    Situation laptop;
    laptop.battery = true;
    Situation outside;
    outside.outside = true;

    check("BLIT_GPU_PREFER=discrete with the default window.gpu: discrete",
          pick(igpu_first, resolve("auto", "discrete"), desktop) == Kind::discrete);
    check("BLIT_GPU_PREFER=discrete on a laptop: discrete", pick(igpu_first, resolve("auto", "discrete"), laptop) == Kind::discrete);
    check("BLIT_GPU_PREFER=discrete over DRI_PRIME", pick(igpu_first, resolve("auto", "discrete"), outside) == Kind::discrete);
    check("auto on a desktop: discrete", pick(igpu_first, Prefer::automatic, desktop) == Kind::discrete);
    check("auto on a laptop: integrated", pick({Kind::discrete, Kind::integrated}, Prefer::automatic, laptop) == Kind::integrated);
    check("auto with DRI_PRIME: the loader's order", pick(igpu_first, Prefer::automatic, outside) == Kind::integrated);
    check("auto with DRI_PRIME: the loader's order (other way)", pick({Kind::discrete, Kind::integrated}, Prefer::automatic, outside) == Kind::discrete);
    check("window.gpu integrated on a desktop", pick({Kind::discrete, Kind::integrated}, resolve("integrated", nullptr), desktop) == Kind::integrated);
    check("window.gpu discrete on a laptop", pick(igpu_first, resolve("discrete", nullptr), laptop) == Kind::discrete);
    check("BLIT_GPU_PREFER=integrated over window.gpu discrete",
          pick({Kind::discrete, Kind::integrated}, resolve("discrete", "integrated"), desktop) == Kind::integrated);

    // One GPU: that one, whatever was asked; a CPU's last unless asked for.
    check("only an integrated GPU, discrete asked", pick({Kind::cpu, Kind::integrated}, Prefer::discrete, desktop) == Kind::integrated);
    check("only a discrete GPU, integrated asked", pick({Kind::cpu, Kind::discrete}, Prefer::integrated, desktop) == Kind::discrete);
    check("a virtual GPU over the CPU", pick({Kind::cpu, Kind::other}, Prefer::automatic, desktop) == Kind::other);
    Situation soft;
    soft.cpu_first = true;
    check("BLIT_SOFTWARE: the CPU first", pick(igpu_first, Prefer::discrete, soft) == Kind::cpu);

    if (failed) {
        std::printf("%d failed\n", failed);
        return 1;
    }
    std::printf("gpu_pick: all passed\n");
    return 0;
}

// Runs sim.cpp's loops: `main N ROUNDS LOOP`, LOOP one of them (step, total,
// picked, highest, or all). Prints what they work out, which is the same
// whatever the layout; and with TIMED set, how long an element took.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "particle.hpp"

void step(World& w);
double picked(const World& w);
float highest(const World& w);
double total(const decltype(World::particles)& ps);

int main(int argc, char** argv) {
    const int n = argc > 1 ? std::atoi(argv[1]) : 1000, rounds = argc > 2 ? std::atoi(argv[2]) : 3;
    const std::string loop = argc > 3 ? argv[3] : "all";
    World w;
    w.particles.reserve(n);
    for (int i = 0; i < n; ++i) {
        Particle p;
        p.alive = i % 3 != 0, p.id = i, p.mass = 1 + i % 7;
        p.x = static_cast<float>(i % 11), p.y = static_cast<float>(i % 13), p.vx = 1, p.vy = static_cast<float>(i % 5), p.vz = 2;
        w.particles.push_back(p);
    }
    // Every element once, in no order.
    unsigned long long at = 1;
    for (int i = 0; i < n; ++i) w.order.push_back(i);
    for (int i = n - 1; i > 0; --i) {
        at = at * 6364136223846793005ull + 1442695040888963407ull;
        const int j = static_cast<int>((at >> 33) % static_cast<unsigned long long>(i + 1)), was = w.order[i];
        w.order[i] = w.order[j], w.order[j] = was;
    }
    const auto from = std::chrono::steady_clock::now();
    double out = 0;
    for (int r = 0; r < rounds; ++r) {
        if (loop == "all" || loop == "step") step(w);
        if (loop == "all" || loop == "total") out += total(w.particles);
        if (loop == "all" || loop == "picked") out += picked(w);
        if (loop == "all" || loop == "highest") out += highest(w);
    }
    const std::chrono::duration<double, std::nano> took = std::chrono::steady_clock::now() - from;
    if (std::getenv("TIMED")) std::printf("%.3f\n", took.count() / rounds / n);
    else std::printf("%.6f\n", out + highest(w));
}

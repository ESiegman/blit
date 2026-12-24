#include "particle.hpp"

#include <cstddef>

void move(Particle& p, float dt) {
    p.x += p.vx * dt;
    p.y += p.vy * dt;
    p.z += p.vz * dt;
}

void step(World& w) {
    for (std::size_t i = 0; i < w.particles.size(); ++i) {
        w.particles[i].x += w.particles[i].vx * w.dt;
        w.particles[i].y += w.particles[i].vy * w.dt;
        w.particles[i].z += w.particles[i].vz * w.dt;
    }
}

double total(const std::vector<Particle>& ps) {
    double sum = 0;
    for (const Particle& p : ps)
        if (p.alive) sum += p.mass;
    return sum;
}

double picked(const World& w) {
    double sum = 0;
    for (int i : w.order) sum += w.particles[i].mass;
    return sum;
}

float highest(const World& w) {
    float most = 0;
    for (std::size_t i = 0; i < w.particles.size(); i += 2) {
        const auto& p = w.particles[i];
        if (p.y > most) most = p.y;
    }
    return most;
}

void fill(World& w, int n) {
    w.particles.reserve(n);
    for (int i = 0; i < n; ++i) {
        Particle p;
        p.id = i;
        w.particles.push_back(p);
        w.particles.back().x = static_cast<float>(i);
    }
    w.particles[0] = w.particles[1];
    const Particle first = w.particles[0];
    w.particles[2] = first;
}

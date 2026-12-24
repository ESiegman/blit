#pragma once
#include <vector>

// One particle of the simulation.
struct Particle {
    bool alive = true;
    double mass = 1;          // in kilograms
    float x = 0, y = 0, z = 0;
    char name[20] = {};
    // How fast it goes.
    float vx = 0, vy = 0, vz = 0;
    int id = 0;

    float speed() const { return vx * vx + vy * vy + vz * vz; }
};

struct World {
    std::vector<Particle> particles;
    std::vector<int> order;
    float dt = 0.01f;
};

void move(Particle& p, float dt);

"""Orbits: the sun, the earth and the moon, stepped in time."""

import math
import sys
from dataclasses import dataclass


@dataclass
class Body:
    name: str
    x: float
    y: float
    vx: float
    vy: float
    mass: float

    def __repr__(self):
        return self.name


def distance(a, b):
    return max(math.hypot(b.x - a.x, b.y - a.y), 1e-3)


def pull_on(i, bodies, gravity):
    a = bodies[i]
    ax = ay = 0.0
    for j, b in enumerate(bodies):
        if i == j:
            continue
        r = distance(a, b)
        k = gravity * b.mass / r**3
        ax += (b.x - a.x) * k
        ay += (b.y - a.y) * k
    return ax, ay


def step(bodies, dt, gravity=1.0):
    pull = [pull_on(i, bodies, gravity) for i in range(len(bodies))]
    for (ax, ay), a in zip(pull, bodies):
        a.vx += ax * dt
        a.vy += ay * dt
        a.x += a.vx * dt
        a.y += a.vy * dt


def energy(bodies, gravity=1.0):
    kinetic = sum(0.5 * b.mass * (b.vx**2 + b.vy**2) for b in bodies)
    potential = 0.0
    for i, a in enumerate(bodies):
        for b in bodies[i + 1 :]:
            potential -= gravity * a.mass * b.mass / distance(a, b)
    return kinetic + potential


def system():
    return [
        Body("sun", 0, 0, 0, 0, 1000),
        Body("earth", 1, 0, 0, 31.6, 1),
        Body("moon", 1.05, 0, 0, 36.1, 0.01),
    ]


def main(steps):
    bodies = system()
    before = energy(bodies)
    for _ in range(steps):
        step(bodies, 0.001)
    after = energy(bodies)
    for b in bodies:
        print(f"{b.name:6} {b.x:8.3f} {b.y:8.3f}")
    print(f"energy drift: {(after - before) / before:.2e}")


if __name__ == "__main__":
    main(int(sys.argv[1]) if len(sys.argv) > 1 else 1000)

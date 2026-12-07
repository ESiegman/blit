import math

from orbits import energy, step, system


def run(steps, dt=0.001):
    bodies = system()
    for _ in range(steps):
        step(bodies, dt)
    return bodies


def test_the_sun_barely_moves():
    sun = run(100)[0]
    assert math.hypot(sun.x, sun.y) < 0.01


def test_energy_is_kept():
    bodies = system()
    before = energy(bodies)
    for _ in range(1000):
        step(bodies, 0.001)
    assert abs((energy(bodies) - before) / before) < 1e-3


def test_the_moon_stays_with_the_earth():
    _, earth, moon = run(1000)
    assert math.hypot(moon.x - earth.x, moon.y - earth.y) < 0.1

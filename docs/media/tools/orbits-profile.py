"""orbits-profile.py FILE HOME WHEN BODIES ALLOC: a profile of the demo's
program (~/orbits/build/orbits) as blit keeps one (.blitprofile, as
Profile::to_json writes it), for the comparison's picture without a
recording: its time in step() grows with the pairs of BODIES, and its time
allocating with ALLOC (1: the pull's vector made each step, as the demo
does). A sample a millisecond, the same each time it is made.
"""

import json
import random
import sys

out, home, when, bodies, alloc = sys.argv[1], sys.argv[2], sys.argv[3], int(sys.argv[4]), float(sys.argv[5])
exe, src = home + "/orbits/build/orbits", home + "/orbits/src/"
# Each function: its name, its module, its file and first line.
F = {
    "start": ("start", "/usr/lib/dyld", "", 0),
    "dyld": ("dyld4::prepare(dyld4::APIs&, mach_o::Header const*)", "/usr/lib/dyld", "", 0),
    "main": ("main", exe, src + "main.cpp", 7),
    "step": ("step(std::vector<Body>&, double, double)", exe, src + "body.cpp", 7),
    "len": ("Vec2::length() const", exe, src + "body.cpp", 5),
    "sqrt": ("sqrt", "/usr/lib/system/libsystem_m.dylib", "", 0),
    "sub": ("Vec2::operator-(Vec2) const", exe, src + "body.hpp", 9),
    "mul": ("Vec2::operator*(double) const", exe, src + "body.hpp", 10),
    "add": ("Vec2::operator+(Vec2) const", exe, src + "body.hpp", 8),
    "vec": ("std::vector<Vec2>::vector(unsigned long)", exe, src + "body.cpp", 8),
    "new": ("operator new(unsigned long)", "/usr/lib/libc++abi.dylib", "", 0),
    "malloc": ("malloc", "/usr/lib/system/libsystem_malloc.dylib", "", 0),
    "dtor": ("std::vector<Vec2>::~vector()", exe, src + "body.cpp", 20),
    "free": ("free", "/usr/lib/system/libsystem_malloc.dylib", "", 0),
    "energy": ("energy(std::vector<Body> const&, double)", exe, src + "body.cpp", 22),
    "printf": ("printf", "/usr/lib/system/libsystem_c.dylib", "", 0),
}
LINE = {"step": 14, "len": 5, "sub": 9, "mul": 10, "add": 8, "vec": 8, "dtor": 20, "energy": 28}  # (the line a function's own time is on)
pairs = bodies * (bodies - 1)
STACKS = [
    (("start", "main", "step"), 0.9 * pairs),
    (("start", "main", "step", "len", "sqrt"), 0.8 * pairs),
    (("start", "main", "step", "len"), 0.3 * pairs),
    (("start", "main", "step", "sub"), 0.35 * pairs),
    (("start", "main", "step", "mul"), 0.3 * pairs),
    (("start", "main", "step", "add"), 0.2 * pairs + 0.2 * bodies),
    (("start", "main", "step", "vec", "new", "malloc"), 9.0 * alloc),
    (("start", "main", "step", "vec"), 2.0 * alloc),
    (("start", "main", "step", "dtor", "free"), 6.0 * alloc),
]
random.seed(bodies * 10 + int(alloc * 10))
seq = [("start", "dyld")] * 12 + [("start", "main", "energy")] * 6
seq += random.choices([s for s, _ in STACKS], [w for _, w in STACKS], k=int(28 * sum(w for _, w in STACKS)))
seq += [("start", "main", "energy")] * 6 + [("start", "main", "printf")] * 3
W = 1000000  # (a sample's weight: a millisecond, in ns)

# The call tree as Profile::add makes it: node 0 the whole program's, node 1 its thread's.
funcs = [["orbits", exe, "", 0, 0, 0, 1]]
nodes = [[0, -1, 0, 0], [0, -1, 0, 0]]
fid, nid, lines, timeline = {}, {}, {}, []


def add(root, stack, counts):
    node = root
    for k in stack:
        name, module, file, line = F[k]
        if k not in fid:
            fid[k] = len(funcs)
            funcs.append([name, module, file, line, 0, 0, 0])
        f = fid[k]
        if counts:
            funcs[f][5] += W
            if file:
                lines.setdefault(file, {}).setdefault(LINE.get(k, line) if k == stack[-1] else line, [0, 0])[1] += W
        if (node, f) not in nid:
            nid[(node, f)] = len(nodes)
            nodes.append([f, node, 0, 0])
        node = nid[(node, f)]
        nodes[node][2] += W
    nodes[node][3] += W
    if counts:
        k = stack[-1]
        funcs[fid[k]][4] += W
        if F[k][2]:
            lines[F[k][2]][LINE.get(k, F[k][3])][0] += W
    return node


for i, s in enumerate(seq):
    nodes[0][2] += W
    funcs[0][5] += W
    nodes[1][2] += W
    timeline.append([round(i * 0.001, 6), add(0, s, True), add(1, s, False), 1, W])
n = len(seq)
profile = {
    "blit_profile": 1, "program": exe, "args": "40000000", "backend": "xctrace", "host": "", "when": when, "unit": "ns", "output": "", "note": "", "kind": "time",
    "weight": n * W, "samples": n, "seconds": n * 0.001, "threads": 1, "funcs": funcs, "nodes": nodes, "by_thread": [["Main Thread", 1, n * W, n, 1]],
    "timeline": timeline, "heap": [], "heap_unit": "", "insn_base": "", "insns": {},
    "lines": {f: [[l, s, t] for l, (s, t) in sorted(by.items())] for f, by in lines.items()},
}
with open(out, "w") as f:
    json.dump(profile, f, separators=(",", ":"))

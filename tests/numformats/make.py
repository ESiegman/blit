#!/usr/bin/env python3
"""Writes rounding.txt, the reference tests/arrayformats_test.cpp checks blit's
number formats against: what NumPy (f16) and ml_dtypes (bf16 and the 8-bit
floats, as JAX and TensorFlow round them) make of a value, and what each code
of theirs stands for. pip install numpy ml_dtypes; python3 make.py >rounding.txt

    r FORMAT VALUE CODE   VALUE (an f32, exactly) rounded; "over": beyond the format
    v FORMAT CODE VALUE   what a code stands for: "nan", "inf", "-inf" or a number
"""
import random

import ml_dtypes as m
import numpy as np

FORMATS = {"f16": np.float16, "bf16": m.bfloat16, "e4m3": m.float8_e4m3fn, "e5m2": m.float8_e5m2, "e4m3fnuz": m.float8_e4m3fnuz, "e5m2fnuz": m.float8_e5m2fnuz}
random.seed(1)
np.seterr(all="ignore")
print("# numpy %s, ml_dtypes %s (make.py)" % (np.__version__, m.__version__))


def text(v):
    v = float(v)
    return "nan" if v != v else "inf" if v == float("inf") else "-inf" if v == -float("inf") else float.hex(v)


for name, t in FORMATS.items():
    unsigned = np.uint16 if np.dtype(t).itemsize == 2 else np.uint8
    top = np.iinfo(unsigned).max + 1
    codes = range(top) if top == 256 else sorted({0, 1, 2, top // 2 - 1, top // 2, top // 2 + 1, top - 1} | {random.randrange(top) for _ in range(150)} | {np.array([x], t).view(unsigned)[0].item() for x in (float("inf"), float("-inf"), 1, -2, 65504)})
    values = np.arange(top).astype(unsigned).view(t).astype(np.float64)
    for c in codes:
        print("v %s %x %s" % (name, c, text(values[c])))
    finite = np.unique(values[np.isfinite(values)])
    last, least = finite[-1], finite[finite > 0][0]
    asked = {0.0, last, least, least / 2, least / 4, least * 1.5, last * 2, 1e30}
    pairs = list(zip(finite[:-1], finite[1:]))
    # Halfway between two numbers, and just to each side of it: near the ends, and anywhere.
    for a, b in pairs[-6:] + random.sample(pairs, 60) + [p for p in pairs if 0 <= p[0]][:8] + [(last, last + (last - finite[-2]))]:
        half = np.float32((a + b) / 2)
        asked |= {float(half), float(np.nextafter(half, np.float32(1e38))), float(np.nextafter(half, np.float32(-1e38)))}
    for v in sorted(v for v in asked if np.isfinite(np.float32(v))):
        x = np.array([v], np.float32)
        got = x.astype(t)
        code = "over" if not np.isfinite(got.astype(np.float64)[0]) else "%x" % got.view(unsigned)[0]
        print("r %s %s %s" % (name, float.hex(float(x[0])), code))

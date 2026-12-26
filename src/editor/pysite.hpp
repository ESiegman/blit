#pragma once
// The end of each sitecustomize.py blit writes and puts first on a Python's
// path (its plots' hooks, "Stop at the first NaN"): Python runs only the
// first it finds, so each of blit's runs the one it stands in front of,
// another of blit's or the person's own.

namespace blit {

constexpr const char* kPyNextSite = R"PY(
# (the next sitecustomize on the path, as Python would have run it: after
# this one, never one before it, which has run)
import importlib.util
import os
import sys

_here = os.path.dirname(os.path.abspath(__file__))
_dirs = [os.path.abspath(_d or ".") for _d in sys.path]
for _d in _dirs[_dirs.index(_here) + 1 if _here in _dirs else 0:]:
    if _d == _here:
        continue
    _f = os.path.join(_d, "sitecustomize.py")
    if os.path.isfile(_f):
        _spec = importlib.util.spec_from_file_location("_blit_next_sitecustomize", _f)
        _spec.loader.exec_module(importlib.util.module_from_spec(_spec))
        break
)PY";

}  // namespace blit

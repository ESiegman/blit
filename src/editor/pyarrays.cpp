// Arrays looked at in the Python they are in (pyarrays.hpp): the code that
// runs there, and what it says as the hover's rows and a comparison's page.
#include "pyarrays.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

#include "json.hpp"
#include "sizemap.hpp"

namespace blit {

namespace {

// clang-format off
const char kSource[] = R"PY(import itertools, json, math, sys, time

# Each library's own way of a piece of an array into this machine's memory,
# by the module its type is from: what is not here comes by __array__ or
# DLPack, which any array may have.
def torch_piece(x):
    x = x.detach()
    if x.is_quantized:
        x = x.dequantize()
    if x.is_floating_point() and str(x.dtype) not in ("torch.float16", "torch.float32", "torch.float64"):
        x = x.float()
    return x.cpu().resolve_conj().resolve_neg().numpy()

def mlx_piece(x):
    import mlx.core
    return numpy.array(x.astype(mlx.core.float32) if x.dtype == mlx.core.bfloat16 else x)

def other_piece(x):
    if hasattr(x, "__array__"):
        return numpy.asarray(x)
    return numpy.from_dlpack(x)

HOSTS = {
    "cupy": lambda x: x.get(),
    "torch": torch_piece,
    "tensorflow": lambda x: x.numpy(),
    "mlx": mlx_piece,
}
MOST = 1 << 20  # (values in a piece)
LINE, WIDE, HIGH, LOW = 96, 48, 12, 9  # (points of a line's plot; a map's cells, on a page and in the hover)

try:
    import numpy
except ImportError:
    numpy = None

def module(x):
    return (type(x).__module__ or "").split(".")[0]

def is_array(x):
    if isinstance(x, type) or not hasattr(x, "dtype") or isinstance(x, (numpy.generic if numpy else ())):
        return False
    shape = getattr(x, "shape", None)
    try:
        return shape is not None and hasattr(x, "__getitem__") and all(isinstance(int(n), int) for n in shape)
    except Exception:
        return False

def about(x):
    kind = type(x)
    out = {"type": (module(x) + "." if module(x) not in ("", "builtins", "__main__") else "") + kind.__name__, "dtype": str(x.dtype).replace("torch.", "").replace("mlx.core.", "")[:60], "shape": [int(n) for n in x.shape]}
    if out["dtype"].startswith("<dtype: "):  # (TensorFlow's)
        out["dtype"] = out["dtype"].split("'")[1]
    where = getattr(x, "device", None)
    try:
        where = where() if callable(where) else where
    except Exception:
        where = None
    if where is not None and module(x) != "numpy":
        out["device"] = str(where).strip("<>")[:60]
    out["n"] = math.prod(out["shape"])
    for name in ("nbytes", "itemsize"):
        try:
            size = getattr(x, name, None)
            size = size() if callable(size) else size
            size = getattr(x.dtype, "itemsize", None) if size is None and name == "itemsize" else size
            if size is not None:
                out["bytes"] = int(size) * (1 if name == "nbytes" else out["n"])
                break
        except Exception:
            pass
    return out

def why_not(x):  # (its values cannot be had a piece at a time)
    if numpy is None:
        return "this Python has no NumPy, which its values are looked at with"
    if hasattr(x, "dask") or (module(x) == "xarray" and getattr(x, "chunks", None)):
        return "not worked out yet (Dask): its values are not asked for"
    layout = str(getattr(x, "layout", "torch.strided"))
    if getattr(x, "is_sparse", False) or not layout.endswith("strided") or type(x).__module__.startswith("scipy.sparse"):
        return "sparse: its values are not looked at"
    if getattr(x, "is_meta", False):
        return "on no device: it has no values"
    return ""

def piece(x, at):  # (x[at], as NumPy's, in numbers NumPy can count with)
    got = x[at] if at else x
    h = numpy.asarray(HOSTS.get(module(x), other_piece)(got))
    if isinstance(h, numpy.ma.MaskedArray):
        h = h.filled(numpy.nan) if h.dtype.kind == "f" else h.data
    if h.dtype.kind == "V" or (h.dtype.kind == "f" and h.dtype.type.__module__ != "numpy"):  # (bfloat16 and the 8-bit floats, from ml_dtypes)
        h = h.astype(numpy.float32)
    return h

def pieces(shape):
    """Slices that make up the whole, none of more than MOST values, in an
    order that goes over all of it early: what is not reached in time is
    missing evenly."""
    if not shape:
        return [()]
    k = 0
    while k + 1 < len(shape) and math.prod(shape[k + 1:]) > MOST:
        k += 1
    step = max(1, MOST // max(1, math.prod(shape[k + 1:])))
    lead = [range(n) for n in shape[:k]]
    count = math.prod(shape[:k]) * ((shape[k] + step - 1) // step)
    per = (shape[k] + step - 1) // step
    def nth(i):
        i, cut = divmod(i, per)
        at = []
        for n in reversed(shape[:k]):
            i, r = divmod(i, n)
            at.append(r)
        return tuple(reversed(at)) + (slice(cut * step, min((cut + 1) * step, shape[k])),)
    if not count or not math.prod(shape):
        return []
    # (Every stride'th, then those after them: a stride with no factor of the count's.)
    stride = max(1, int(count * 0.618))
    while math.gcd(stride, count) != 1:
        stride += 1
    return (nth(i * stride % count) for i in range(count))

def place(at, shape_there, flat):  # (an index in a piece, in the whole)
    inside = numpy.unravel_index(int(flat), shape_there) if shape_there else ()
    lead = [s for s in at if not isinstance(s, slice)]
    out = list(lead)
    for i, v in enumerate(inside):
        out.append(int(v) + (at[len(lead)].start if i == 0 and at else 0))
    return out

def text(v):
    return "" if v is None else str(v)

def line_plot(get, n, until, flags):
    """The least and the greatest of each of the plot's columns, and where a NaN is."""
    w = min(LINE, n)
    lo, hi, nan = [None] * w, [None] * w, [0] * w
    for (at,) in pieces([n]):
        h = numpy.asarray(get(at))
        cols = (numpy.arange(at.start, at.stop, dtype=numpy.int64) * w) // n
        edges = numpy.flatnonzero(numpy.diff(cols, prepend=-1))
        ok = numpy.isfinite(h)
        a = numpy.minimum.reduceat(numpy.where(ok, h, numpy.inf), edges)
        b = numpy.maximum.reduceat(numpy.where(ok, h, -numpy.inf), edges)
        bad = numpy.logical_or.reduceat(numpy.isnan(h), edges)
        for i, c in enumerate(cols[edges].tolist()):
            if math.isfinite(a[i]):
                lo[c] = float(a[i]) if lo[c] is None else min(lo[c], float(a[i]))
                hi[c] = float(b[i]) if hi[c] is None else max(hi[c], float(b[i]))
            nan[c] |= int(bad[i])
        if time.monotonic() > until:
            flags["cut"] = True
            break
    return {"kind": "line", "n": n, "lo": lo, "hi": hi, "nan": nan}

def map_plot(get, rows, cols, until, flags):
    """The mean of each of the plot's cells, and where a NaN is."""
    w, h = min(WIDE, cols), min(LOW, rows)
    if cols > w and rows > h:  # (its shape kept: a character is about twice as high as wide)
        scale = max(cols / WIDE, rows / (2 * LOW))
        w, h = max(1, min(w, round(cols / scale))), max(1, min(h, round(rows / scale / 2)))
    total, count, nan = numpy.zeros((h, w)), numpy.zeros((h, w)), numpy.zeros((h, w), dtype=bool)
    for at in pieces([rows, cols]):
        v = numpy.asarray(get(at))
        first, second = (slice(at[0], at[0] + 1), at[1]) if len(at) == 2 else (at[0], slice(0, cols))
        v = v.reshape(first.stop - first.start, second.stop - second.start)
        r = (numpy.arange(first.start, first.stop, dtype=numpy.int64) * h) // rows
        c = (numpy.arange(second.start, second.stop, dtype=numpy.int64) * w) // cols
        re, ce = numpy.flatnonzero(numpy.diff(r, prepend=-1)), numpy.flatnonzero(numpy.diff(c, prepend=-1))
        ok = numpy.isfinite(v)
        where = numpy.ix_(r[re], c[ce])
        def summed(m):
            return numpy.add.reduceat(numpy.add.reduceat(m, re, axis=0, dtype=numpy.float64), ce, axis=1)
        total[where] += summed(numpy.where(ok, v, 0))
        count[where] += summed(ok)
        nan[where] |= summed(numpy.isnan(v)) > 0
        if time.monotonic() > until:
            flags["cut"] = True
            break
    mean = [[float(t / n) if n else None for t, n in zip(*rows_)] for rows_ in zip(total, count)]
    return {"kind": "map", "rows": rows, "cols": cols, "w": w, "h": h, "mean": mean, "nan": nan.astype(int).tolist()}

def real(h):  # (what is measured and drawn of it: a complex number's size)
    if h.dtype.kind == "c":
        return numpy.abs(h)
    return h.astype(numpy.uint8) if h.dtype.kind == "b" else h

def look(x, ask):
    out = about(x)
    out["ok"] = True
    out["why"] = why_not(x)
    shape = out["shape"]
    if out["why"] or not out["n"]:
        return out
    until = time.monotonic() + ask.get("seconds", 0.7)
    seen = nans = infs = trues = 0
    lo = hi = first = None
    total, counted, kind = 0.0, 0, ""
    for at in pieces(shape):
        h = piece(x, at)
        kind = h.dtype.kind
        if kind not in "biufc":
            out["why"] = "" if kind in "mM" else "its values are not numbers"
            if kind in "mM" and not numpy.isnat(h).all():
                lo = min(v for v in (lo, numpy.nanmin(h)) if v is not None)
                hi = max(v for v in (hi, numpy.nanmax(h)) if v is not None)
                seen += h.size
            if kind not in "mM":
                break
        else:
            h = real(h)
            v = h.ravel()
            if h.dtype.kind == "f":
                bad = numpy.isnan(v)
                k = int(numpy.count_nonzero(bad))
                if k:
                    nans += k
                    here = place(at, h.shape, numpy.argmax(bad))
                    first = here if first is None else min(first, here)
                fine = numpy.isfinite(v)
                f = int(numpy.count_nonzero(fine))
                infs += v.size - f - k
                if f != v.size:
                    v = v[fine]
            if v.size:
                a, b = v.min(), v.max()
                lo, hi = a if lo is None or a < lo else lo, b if hi is None or b > hi else hi
                total += float(v.sum(dtype=numpy.float64))
                counted += v.size
            seen += h.size
        if time.monotonic() > until:
            break
    out.update(seen=seen, nans=nans, infs=infs, nan_at=first or [], lo=text(lo), hi=text(hi), size=kind == "c", bool=kind == "b")
    if counted and math.isfinite(total / counted):
        out["mean"] = "%.6g" % (total / counted)
    if kind not in "biufc" or not seen or (lo == hi and not nans and not infs):  # (all one number: nothing to draw)
        return out
    # A line of an array of one axis; else a map of two of its axes, with
    # the first NaN's place in the others, or their first.
    flags = {}
    until = time.monotonic() + ask.get("seconds", 0.7) / 2
    axes = [k for k in range(len(shape)) if shape[k] > 1]
    if len(axes) > 2 and axes[-1] == len(shape) - 1 and shape[-1] <= 4 and min(shape[k] for k in axes[-3:-1]) > 8:  # (a picture's channels come last)
        axes.pop()
    axes = axes[-2:]
    fixed = [0 if not first else first[k] for k in range(len(shape))]
    def get(*cut):
        cut = dict(zip(axes, cut))
        return real(piece(x, tuple(cut.get(k, fixed[k]) for k in range(len(shape)))))
    if len(axes) == 1:
        out["plot"] = line_plot(get, shape[axes[0]], until, flags)
    else:
        whole = slice(None)
        out["plot"] = map_plot(lambda at: get(*(at if len(at) == 2 else (at[0], whole))), shape[axes[0]], shape[axes[1]], until, flags)
    out["plot"]["cut"] = flags.get("cut", False)
    if len(axes) < sum(1 for n in shape if n > 1):
        out["plot"]["plane"] = [":" if k in axes else str(fixed[k]) for k in range(len(shape))]
    return out

def ordered(h):  # (a float's bits as integers in the floats' order)
    size = h.dtype.itemsize
    i = h.view("i%d" % size).astype(numpy.int64)
    low = numpy.int64(1 << (size * 8 - 1)) if size < 8 else None
    return numpy.where(i < 0, (-(i + low) if low is not None else numpy.int64(-(2 ** 63 - 1)) - i - 1), i)

def compare(x, y, ask):
    a, b = about(x), about(y)
    out = {"ok": True, "a": a, "b": b, "why": why_not(x) or why_not(y)}
    if not out["why"] and a["shape"] != b["shape"]:
        out["why"] = "their shapes differ"
    if out["why"]:
        return out
    rtol, atol, ulp, same_nan = ask.get("rtol", 1e-5), ask.get("atol", 1e-8), ask.get("ulp", -1), ask.get("nan_equal", True)
    shape = a["shape"]
    until = time.monotonic() + ask.get("seconds", 20)
    rows, cols = (shape[-2] if len(shape) > 1 else 1), (shape[-1] if shape else 1)
    w, h = min(WIDE, cols), min(HIGH, rows)
    wrong, looked = numpy.zeros((h, w)), numpy.zeros((h, w))
    n = differ = one = tops = 0
    total = 0.0
    most_abs, most_rel, worst, lows, highs, ulps = (0.0, None), (0.0, None), [], None, None, False
    def cells(at, values):  # (added up over the last two axes, whatever the others)
        base = [0] * max(0, 2 - len(shape)) + [s.start if isinstance(s, slice) else s for s in at] + [0] * (len(shape) - len(at))
        full = values.reshape((-1,) + ((1,) * (2 - values.ndim) + values.shape)[-2:])
        rr = ((numpy.arange(full.shape[1], dtype=numpy.int64) + base[-2]) * h) // rows
        cc = ((numpy.arange(full.shape[2], dtype=numpy.int64) + base[-1]) * w) // cols
        re, ce = numpy.flatnonzero(numpy.diff(rr, prepend=-1)), numpy.flatnonzero(numpy.diff(cc, prepend=-1))
        ends = [numpy.diff(numpy.append(e, len(c))) for e, c in ((re, rr), (ce, cc))]
        where = numpy.ix_(rr[re], cc[ce])
        looked[where] += full.shape[0] * numpy.outer(*ends)
        if values.any():
            wrong[where] += numpy.add.reduceat(numpy.add.reduceat(full.sum(axis=0, dtype=numpy.float64), re, axis=0), ce, axis=1)
    for at in pieces(shape):
        if time.monotonic() > until:
            break
        p, q = piece(x, at), piece(y, at)
        for h_ in (p, q):
            if h_.dtype.kind not in "biufc":
                out["why"] = "their values are not numbers"
                return out
        ulps = p.dtype.kind == "f" and a["dtype"] == b["dtype"] == p.dtype.name and p.dtype.itemsize in (2, 4, 8)
        if ulp >= 0 and not ulps:
            out["why"] = "ULPs need both to be floats of one size (float16, float32 or float64)"
            return out
        if (p == q).all():
            n += p.size
            cells(at, numpy.zeros(p.shape, dtype=bool))
            continue
        kinds = p.dtype.kind + q.dtype.kind
        with numpy.errstate(all="ignore"):
            if all(k in "bi" or (k == "u" and h_.dtype.itemsize < 8) for k, h_ in zip(kinds, (p, q))):
                l, r = p.astype(numpy.int64), q.astype(numpy.int64)
                diff = (numpy.maximum(l, r) - numpy.minimum(l, r)).view(numpy.uint64).astype(numpy.float64)
                size = numpy.abs(r.astype(numpy.float64))
            else:
                wide = numpy.complex128 if "c" in kinds else numpy.float64
                l, r = p.astype(wide), q.astype(wide)
                diff = numpy.where(l == r, 0.0, numpy.abs(l - r))
                size = numpy.abs(r)
            nl, nr = numpy.isnan(l), numpy.isnan(r)
            no = nl | nr
            rel = numpy.where(diff == 0, 0.0, numpy.where(numpy.isinf(diff), numpy.inf, diff / numpy.maximum(size, sys.float_info.min)))
            near = (diff == 0) | (numpy.isfinite(size) & (diff <= atol + rtol * size))
            apart = None
            if ulps:
                i, j = ordered(p), ordered(q)
                apart = (numpy.maximum(i, j) - numpy.minimum(i, j)).view(numpy.uint64)
                close = apart <= numpy.uint64(max(ulp, 0)) if ulp >= 0 else near
            else:
                close = near
            bad = numpy.where(no, ~(nl & nr) if same_nan else True, ~close)
        n += p.size
        shown = numpy.where(no, 0.0, diff).ravel()
        total += float(shown[numpy.isfinite(shown)].sum())
        one += int(numpy.count_nonzero(nl != nr))
        if p.size:
            for best, values in ((0, shown), (1, numpy.where(no, 0.0, rel).ravel())):
                k = int(numpy.argmax(values))
                if values[k] > (most_abs, most_rel)[best][0]:
                    got = (float(values[k]), place(at, p.shape, k), text(p.ravel()[k]), text(q.ravel()[k]))
                    if best == 0:
                        most_abs = got
                    else:
                        most_rel = got
        if apart is not None and p.size:
            tops = max(tops, int(numpy.where(no, 0, apart).max()))
        m = int(numpy.count_nonzero(bad))
        differ += m
        cells(at, bad)
        first = [s.start if isinstance(s, slice) else s for s in at]
        lead = len([s for s in at if not isinstance(s, slice)])
        if m:
            idx = numpy.nonzero(bad)
            low = first[:lead] + [int(i.min()) for i in idx]
            top = first[:lead] + [int(i.max()) for i in idx]
            if at and bad.ndim:
                low[lead] += first[lead]
                top[lead] += first[lead]
            lows = low if lows is None else [min(i, j) for i, j in zip(lows, low)]
            highs = top if highs is None else [max(i, j) for i, j in zip(highs, top)]
            flat_bad = numpy.flatnonzero(bad.ravel())
            size_of = numpy.where(no.ravel()[flat_bad], numpy.inf, diff.ravel()[flat_bad])
            if flat_bad.size > 20:
                keep = numpy.argpartition(-size_of, 19)[:20]
                flat_bad, size_of = flat_bad[keep], size_of[keep]
            for k, d in zip(flat_bad.tolist(), size_of.tolist()):
                nan = bool(no.ravel()[k])
                worst.append((-d, place(at, p.shape, k), text(p.ravel()[k]), text(q.ravel()[k]), None if nan else d, "-" if nan or apart is None else str(int(apart.ravel()[k]))))
            worst = sorted(worst, key=lambda e: e[:2])[:20]
    out.update(n=a["n"], seen=n, differ=differ, nan_only_one=one, ulps=ulps, max_ulp=str(tops), mean_abs=total / n if n else 0.0,
               max_abs=most_abs[0], max_rel=most_rel[0], at_abs=most_abs[1:], at_rel=most_rel[1:], worst=[list(e[1:]) for e in worst], lows=lows or [], highs=highs or [],
               where={"rows": rows, "cols": cols, "w": w, "h": h, "share": [[float(p / q) if q else None for p, q in zip(*r)] for r in zip(wrong, looked)]})
    return out

def plain(v):  # (JSON has no word for a NaN or an infinity)
    if isinstance(v, float) and not math.isfinite(v):
        return str(v)
    if isinstance(v, dict):
        return {k: plain(e) for k, e in v.items()}
    return [plain(e) for e in v] if isinstance(v, (list, tuple)) else v

def answer(names, ask):
    do = ask["do"]
    if do == "list":
        found = []
        for name in sorted(k for k in names if isinstance(k, str) and not k.startswith("_")):
            try:
                if is_array(names[name]):
                    found.append(dict(about(names[name]), name=name))
            except Exception:
                pass
        return json.dumps({"ok": True, "arrays": found[:500]})
    try:
        if do == "compare":
            pair = []
            for which in ("a", "b"):
                pair.append(eval(ask[which], dict(names)))
                if not is_array(pair[-1]):
                    return json.dumps({"ok": False, "why": "%s is no array: %s" % (ask[which], type(pair[-1]).__name__)})
            return json.dumps(plain(compare(pair[0], pair[1], ask)), allow_nan=False)
        x = eval(ask["expr"], dict(names))
        if not is_array(x):
            return json.dumps({"ok": False, "why": ""})
        try:
            return json.dumps(plain(look(x, ask)), allow_nan=False)
        except Exception as e:  # (its shape at least)
            return json.dumps(dict(about(x), ok=True, why="%s: %s" % (type(e).__name__, str(e).split("\n")[0][:200])))
    except Exception as e:
        return json.dumps({"ok": False, "why": "%s: %s" % (type(e).__name__, str(e).split("\n")[0][:300]), "failed": do == "compare"})
)PY";
// clang-format on

// ---------------------------------------------------------------- what is asked

// "float32 (10, 100)"
std::string words_of(const json::Value& a) {
    std::string out = std::string(a["dtype"].str()) + " (";
    size_t k = 0;
    for (const json::Value n : a["shape"]) out += (k++ ? ", " : "") + std::to_string(n.integer());
    return out + (k == 1 ? ",)" : ")");
}

std::string index_of(const json::Value& at) {
    std::string out = "[";
    for (const json::Value n : at) out += (out.size() > 1 ? ", " : "") + (n.is_string() ? std::string(n.str()) : std::to_string(n.integer()));
    return out + "]";
}

void put(ArrayRow* row, std::string_view text, ArrayRow::Kind kind) {
    row->text += text;
    const u32 end = static_cast<u32>(row->text.size());
    if (!row->runs.empty() && row->runs.back().kind == kind) row->runs.back().end = end;
    else row->runs.push_back({end, kind});
}

ArrayRow row_of(std::string_view text, ArrayRow::Kind kind) {
    ArrayRow r;
    put(&r, text, kind);
    return r;
}

// A line's plot: each column of dots from the least to the greatest there,
// joined to the one before it; under it, where its NaNs are.
void line_rows(const json::Value& p, std::vector<ArrayRow>* out) {
    constexpr int kRows = 4, kDots = kRows * 4, kColumns = 96;
    const json::Value lo = p["lo"], hi = p["hi"], nan = p["nan"];
    const int n = static_cast<int>(std::min<size_t>(lo.size(), kColumns));
    if (!n) return;
    const int each = std::max(1, kColumns / 2 / n);  // (a few values: each some dots wide)
    double least = INFINITY, most = -INFINITY;
    for (int k = 0; k < n; ++k)
        if (lo.at(static_cast<size_t>(k)).is_number()) least = std::min(least, lo.at(static_cast<size_t>(k)).number()), most = std::max(most, hi.at(static_cast<size_t>(k)).number());
    const int cells = (n * each + 1) / 2;
    std::vector<u8> dots(static_cast<size_t>(cells * kRows));
    std::vector<bool> bad(static_cast<size_t>(cells));
    auto level = [&](double v) { return most > least ? static_cast<int>(std::lround((v - least) / (most - least) * (kDots - 1))) : kDots / 2; };
    int was = -1;
    for (int k = 0; k < n; ++k) {
        const size_t at = static_cast<size_t>(k);
        const bool there = lo.at(at).is_number();
        int from = there ? level(lo.at(at).number()) : 0, to = there ? level(hi.at(at).number()) : -1;
        const int next = there ? (from + to) / 2 : -1;
        if (there && was >= 0) from = std::min(from, was), to = std::max(to, was);
        was = next;
        for (int x = k * each; x < (k + 1) * each; ++x) {
            if (nan.at(at).integer()) bad[static_cast<size_t>(x / 2)] = true;
            // (Joined at its first column only: a few values are steps.)
            const int f = x == k * each || !there ? from : level(lo.at(at).number()), t = x == k * each || !there ? to : level(hi.at(at).number());
            for (int y = f; y <= t; ++y) {
                static constexpr u8 kBit[4][2] = {{0x01, 0x08}, {0x02, 0x10}, {0x04, 0x20}, {0x40, 0x80}};
                const int down = kDots - 1 - y;
                dots[static_cast<size_t>(down / 4 * cells + x / 2)] |= kBit[down % 4][x % 2];
            }
        }
    }
    if (most >= least)
        for (int r = 0; r < kRows; ++r) {
            std::string text;
            for (int c = 0; c < cells; ++c) {
                const u8 d = dots[static_cast<size_t>(r * cells + c)];  // (U+2800 and its dots, as UTF-8)
                text += {'\xE2', static_cast<char>(0xA0 | (d >> 6)), static_cast<char>(0x80 | (d & 63))};
            }
            out->push_back(row_of(text, ArrayRow::kPlot));
        }
    if (std::ranges::find(bad, true) == bad.end()) return;
    ArrayRow under;
    for (const bool b : bad) put(&under, b ? "\xC3\x97" : "\xC2\xA0", b ? ArrayRow::kNan : ArrayRow::kPlot);
    out->push_back(std::move(under));
}

constexpr const char* kShades[] = {"\xC2\xA0", "\xE2\x96\x91", "\xE2\x96\x92", "\xE2\x96\x93", "\xE2\x96\x88"};

// A fraction as it is to be read at a glance: seven figures of it. (An integer or a date stays whole.)
std::string short_number(std::string_view text) {
    if (text.size() <= 10 || text.find_first_of(".e") == std::string_view::npos || text.find_first_not_of("0123456789+-.e") != std::string_view::npos) return std::string(text);
    char out[32];
    std::snprintf(out, sizeof out, "%.7g", std::strtod(std::string(text).c_str(), nullptr));
    return out;
}

// A map's cells, the brighter the greater; a NaN's crossed.
void map_rows(const json::Value& p, std::vector<ArrayRow>* out) {
    double least = INFINITY, most = -INFINITY;
    for (const json::Value r : p["mean"])
        for (const json::Value v : r)
            if (v.is_number()) least = std::min(least, v.number()), most = std::max(most, v.number());
    const int wide = p["w"].integer() <= 24 && p["w"].integer() == p["cols"].integer() ? 2 : 1;  // (a small one's cells about square)
    size_t y = 0;
    for (const json::Value r : p["mean"]) {
        ArrayRow row;
        size_t x = 0;
        for (const json::Value v : r) {
            const bool nan = p["nan"].at(y).at(x++).integer() != 0;
            const char* shade = !v.is_number() ? kShades[0] : most > least ? kShades[std::min(4, static_cast<int>((v.number() - least) / (most - least) * 5))] : kShades[2];
            for (int k = 0; k < wide; ++k) put(&row, nan ? "\xC3\x97" : shade, nan ? ArrayRow::kNan : ArrayRow::kPlot);
        }
        out->push_back(std::move(row));
        ++y;
    }
}

}  // namespace

std::string_view py_arrays_source() { return {kSource, sizeof kSource - 1}; }

std::string py_array_ask_look(std::string_view expr) { return "{\"do\":\"look\",\"expr\":" + json::quoted(expr) + "}"; }
std::string py_array_ask_list() { return "{\"do\":\"list\"}"; }
std::string py_array_ask_compare(std::string_view a, std::string_view b, const ArrayTolerance& tol) {
    char t[160];
    std::snprintf(t, sizeof t, "\"rtol\":%.17g,\"atol\":%.17g,\"ulp\":%lld,\"nan_equal\":%s}", tol.rtol, tol.atol, static_cast<long long>(tol.ulp), tol.nan_equal ? "true" : "false");
    return "{\"do\":\"compare\",\"a\":" + json::quoted(a) + ",\"b\":" + json::quoted(b) + "," + t;
}

std::vector<ArrayRow> py_array_rows(std::string_view expr, std::string_view answer) {
    std::vector<ArrayRow> out;
    json::Doc doc;
    if (!doc.parse(std::string(answer)) || !doc.root()["ok"].boolean()) return out;
    const json::Value a = doc.root();
    out.push_back(row_of(std::string(expr) + ": " + words_of(a), ArrayRow::kHeading));
    const i64 n = a["n"].integer();
    std::string of(a["type"].str());
    if (a["bytes"].is_number()) of += ", " + size_words(static_cast<u64>(a["bytes"].integer()));
    if (!a["device"].str().empty()) of += ", on " + std::string(a["device"].str());
    out.push_back(row_of(of, ArrayRow::kMuted));
    if (!a["why"].str().empty()) out.push_back(row_of(a["why"].str(), ArrayRow::kMuted));
    if (!n) out.push_back(row_of("no values", ArrayRow::kMuted));
    if (!a["lo"].str().empty()) {
        std::string range = a["size"].boolean() ? "sizes from " : "";
        range += short_number(a["lo"].str()) + (a["lo"].str() == a["hi"].str() ? std::string(n > 1 ? " everywhere" : "") : " to " + short_number(a["hi"].str()));
        if (!a["mean"].str().empty() && a["lo"].str() != a["hi"].str()) range += a["bool"].boolean() ? ", " + std::string(a["mean"].str()) + " of them true" : ", mean " + std::string(a["mean"].str());
        out.push_back(row_of(range, ArrayRow::kText));
    }
    const i64 nans = a["nans"].integer(), infs = a["infs"].integer(), seen = a["seen"].integer();
    if (nans || infs) {
        ArrayRow r;
        if (nans) put(&r, std::to_string(nans) + (nans == 1 ? " NaN, at " : " NaNs, the first at ") + index_of(a["nan_at"]), ArrayRow::kNan);
        if (infs) put(&r, (nans ? "; " : "") + std::to_string(infs) + " infinite", ArrayRow::kNan);
        out.push_back(std::move(r));
    }
    if (seen && seen < n) out.push_back(row_of("in the " + std::to_string(seen) + " values looked at, spread over its " + std::to_string(n), ArrayRow::kMuted));
    const json::Value p = a["plot"];
    if (p["plane"].size()) out.push_back(row_of("drawn: " + index_of(p["plane"]), ArrayRow::kMuted));
    if (p["kind"].str() == "line") line_rows(p, &out);
    if (p["kind"].str() == "map") map_rows(p, &out);
    return out;
}

std::vector<PyArray> py_array_list(std::string_view answer) {
    std::vector<PyArray> out;
    json::Doc doc;
    if (!doc.parse(std::string(answer))) return out;
    for (const json::Value a : doc.root()["arrays"]) out.push_back({std::string(a["name"].str()), words_of(a) + (a["device"].str().empty() ? "" : " on " + std::string(a["device"].str()))});
    return out;
}

std::string py_array_compare_markdown(const std::string& a, const std::string& b, const ArrayTolerance& tol, std::string_view answer, std::string* why) {
    json::Doc doc;
    if (!doc.parse(std::string(answer))) return *why = "Python gave no answer", "";
    const json::Value r = doc.root();
    if (!r["ok"].boolean()) return *why = std::string(r["why"].str()), "";
    auto what = [](const json::Value& v) { return words_of(v) + ", " + std::string(v["type"].str()) + (v["device"].str().empty() ? "" : " on " + std::string(v["device"].str())); };
    if (!r["why"].str().empty()) return *why = std::string(r["why"].str()) + ": " + a + " is " + what(r["a"]) + ", " + b + " is " + what(r["b"]), "";
    auto number = [](const json::Value& v) { return v.is_string() ? std::strtod(std::string(v.str()).c_str(), nullptr) : v.number(); };
    ArrayReport o;
    o.a_name = "`" + a + "`", o.b_name = "`" + b + "`", o.a_what = what(r["a"]), o.b_what = what(r["b"]);
    o.n = static_cast<u64>(r["n"].integer()), o.seen = static_cast<u64>(r["seen"].integer());
    o.differ = static_cast<u64>(r["differ"].integer()), o.nan_only_one = static_cast<u64>(r["nan_only_one"].integer());
    auto most = [&](const char* value, const char* at) {
        ArrayReport::Most m;
        m.value = number(r[value]);
        if (r[at].at(0).is_array()) m.at = index_of(r[at].at(0)), m.a = r[at].at(1).str(), m.b = r[at].at(2).str();
        return m;
    };
    o.abs = most("max_abs", "at_abs"), o.rel = most("max_rel", "at_rel");
    o.mean_abs = number(r["mean_abs"]);
    if (r["ulps"].boolean()) o.max_ulp = r["max_ulp"].str();
    for (const json::Value w : r["worst"])
        o.worst.push_back({index_of(w.at(0)), std::string(w.at(1).str()), std::string(w.at(2).str()), w.at(3).is_number() || w.at(3).is_string() ? number(w.at(3)) : NAN, std::string(w.at(4).str())});
    std::string md = array_report_markdown(o, tol);
    if (!o.differ) return md;
    // Where: the least and greatest index on each axis, and a map of the last two.
    md += "## Where\n\nEvery difference is between " + index_of(r["lows"]) + " and " + index_of(r["highs"]) + ".";
    const json::Value m = r["where"];
    const size_t axes = r["a"]["shape"].size();
    if (m["rows"].integer() * m["cols"].integer() > 1) {
        md += axes > 2 ? " The last two axes, whatever the others:" : axes == 2 ? " Rows down, columns across:" : " From its start to its end:";
        md += "\n\n```text\n";
        for (const json::Value row : m["share"]) {
            for (const json::Value v : row) md += !v.is_number() ? "?" : v.number() <= 0 ? "\xC2\xB7" : kShades[std::clamp(static_cast<int>(std::ceil(v.number() * 4)), 1, 4)];
            md += "\n";
        }
        md += "```\n\n`\xC2\xB7` none there differs, `\xE2\x96\x91` up to a quarter, `\xE2\x96\x92` a half, `\xE2\x96\x93` three quarters, `\xE2\x96\x88` more";
        md += o.seen < o.n ? ", `?` not reached.\n" : ".\n";
    } else {
        md += "\n";
    }
    return md;
}

}  // namespace blit

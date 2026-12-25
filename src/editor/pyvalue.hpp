#pragma once
// Python that writes a value as a table's CSV, for blit's own questions of
// a Python that is not its notebook kernel: a program paused under
// debugpy (debugger.cpp) and the Python console (apppyconsole.cpp). Each
// defines a function; who runs it calls it after.

namespace blit {

// What the paused program runs to write a value as CSV at `path` (`x` the
// value): a pandas or polars DataFrame or Series as itself (its first
// million rows), an array (numpy's, a tensor's) of one or two dimensions a
// column each, a structured array's fields; a dict of columns or a list of
// records (dicts), of rows (lists), or of values. Anything else: a
// TypeError, which says what it is.
inline constexpr const char* kPyTableWriter = R"PY(import csv, itertools, os
def _blit_table(x, path):
    os.close(os.open(path, os.O_CREAT | os.O_WRONLY, 0o600))
    t = type(x)
    mod = t.__module__.split('.')[0]
    if mod in ('pandas', 'polars', 'modin'):
        if not hasattr(x, 'columns') and hasattr(x, 'to_frame'):
            x = x.to_frame()
        x = x.head(1000000)
        if mod == 'polars':
            x.write_csv(path)
        else:
            x.to_csv(path)
        return
    if hasattr(x, 'detach') and hasattr(x, 'cpu'):
        x = x.detach().cpu().numpy()
    if hasattr(x, '__array__') and not isinstance(x, (list, tuple, dict, str)):
        import numpy as np
        a = np.asarray(x)
        if a.ndim > 2:
            raise TypeError('an array of %d dimensions %r: a table takes one or two' % (a.ndim, a.shape))
        with open(path, 'w', newline='') as f:
            w = csv.writer(f)
            if a.dtype.names:
                w.writerow([''] + list(a.dtype.names))
                for i, r in enumerate(a.reshape(-1)[:1000000]):
                    w.writerow([i] + [r[n] for n in a.dtype.names])
                return
            a = a.reshape(-1, 1) if a.ndim < 2 else a
            w.writerow([''] + [str(j) for j in range(a.shape[1])])
            for i, r in enumerate(a[:1000000]):
                w.writerow([i] + r.tolist())
        return
    with open(path, 'w', newline='') as f:
        w = csv.writer(f)
        if isinstance(x, dict):
            cols = list(x)
            vals = [v if isinstance(v, (list, tuple)) or hasattr(v, '__len__') and not isinstance(v, (str, bytes, dict)) else [v] for v in x.values()]
            if cols and all(isinstance(v, (list, tuple)) or hasattr(v, '__len__') and not isinstance(v, (str, bytes, dict)) for v in x.values()):
                w.writerow([''] + [str(c) for c in cols])
                vals = [list(itertools.islice(v, 1000000)) for v in vals]
                for i, r in enumerate(itertools.zip_longest(*vals, fillvalue='')):
                    w.writerow((i,) + r)
            else:
                w.writerow(['key', 'value'])
                for k, v in list(x.items())[:1000000]:
                    w.writerow([k, v])
            return
        if isinstance(x, (list, tuple, set, frozenset)):
            x = list(x)[:1000000]
            if x and all(isinstance(r, dict) for r in x):
                cols = []
                for r in x:
                    cols += [k for k in r if k not in cols]
                w.writerow([''] + [str(c) for c in cols])
                for i, r in enumerate(x):
                    w.writerow([i] + [r.get(c, '') for c in cols])
            elif x and all(isinstance(r, (list, tuple)) for r in x):
                n = max(len(r) for r in x)
                w.writerow([''] + [str(j) for j in range(n)])
                for i, r in enumerate(x):
                    w.writerow([i] + list(r) + [''] * (n - len(r)))
            else:
                w.writerow(['', 'value'])
                for i, v in enumerate(x):
                    w.writerow([i, v])
            return
    raise TypeError('a %s.%s is not a table (a DataFrame, a Series, an array, a dict of columns, a list)' % (t.__module__, t.__name__))
)PY";

// What runs in the Python console to list its variables, as the notebook's
// Variables table has them: _blit_vars(ns, path) writes name, type, shape
// and the start of the value of each name in `ns` (not a module, a
// function, a class, nor one starting with _) as CSV, to path + ".part"
// first and then renamed, so that a reader waiting for it sees it whole.
// (What one of them raises when it is looked at is that one's: the others
// are listed all the same.)
inline constexpr const char* kPyVarsWriter = R"PY(import csv, os, types
def _blit_shape(v):
    try:
        shape = getattr(v, 'shape', None)
        if shape is not None and not isinstance(shape, (str, bytes)):
            return 'x'.join(str(d) for d in tuple(shape))
    except Exception:
        pass
    try:
        return str(len(v)) if hasattr(v, '__len__') and not isinstance(v, (str, bytes)) else ''
    except Exception:
        return ''
def _blit_vars(ns, path):
    rows = []
    for k, v in list(ns.items()):
        if k.startswith('_') or k in ('In', 'Out', 'exit', 'quit', 'get_ipython') or isinstance(v, (types.ModuleType, types.FunctionType, types.BuiltinFunctionType, type)):
            continue
        t = type(v)
        kind = t.__name__ if t.__module__ == 'builtins' else t.__module__.split('.')[0] + '.' + t.__name__
        try:
            text = repr(v).replace('\n', ' ')
        except Exception as e:
            text = '<%s>' % type(e).__name__
        rows.append([k, kind, _blit_shape(v), text[:200]])
    os.close(os.open(path + '.part', os.O_CREAT | os.O_WRONLY, 0o600))
    with open(path + '.part', 'w', newline='') as f:
        w = csv.writer(f)
        w.writerow(['name', 'type', 'shape', 'value'])
        w.writerows(sorted(rows, key=lambda r: r[0].lower()))
    os.replace(path + '.part', path)
)PY";

}  // namespace blit

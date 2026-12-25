#pragma once
// Python that writes a value as a table and a program's names as a list,
// each as CSV: the one source of them for every Python that blit asks. The
// notebook's kernel has it in its helper, which also gives it to a Jupyter
// kernel (kernel.cpp); a program paused under debugpy runs it
// (debugger.cpp), and so does the Python console (apppyconsole.cpp).

namespace blit {

// What it defines (it runs on any Python 3, imports inside its functions,
// and has no ''' in it: the helper keeps it as a string):
//
// _blit_table(x, f, most) writes the value x to the file f, `most` rows at
// most, and gives (rows, columns, whether there were more). A frame (pandas',
// polars', pyarrow's, or what has pandas' to_csv) has its columns, after its
// index where that is not only 0, 1, 2; an array (numpy's, a tensor's) of
// one dimension an index and a value, of two an index and a column each, of
// records their fields; a dict of columns those, the shorter ones ending in
// empty cells, and any other a key and a value; a list of dicts a column
// each key, of lists a column each place, of values an index and a value.
// Anything else: a TypeError, "not a table: " and what it is.
//
// _blit_value(expr, ns, f, most): the same of an expression in ns, and what
// blit is told of it: ok, rows, cols, cut; or error.
//
// _blit_vars(ns, f): each name in ns (not a module, a function or a class,
// nor one starting with _, nor IPython's own), its type, its shape or
// length, and the start of its value; gives how many. What one of them
// raises when it is looked at is that one's: the others are listed.
//
// _blit_file(path, write, ...): what write(..., f) writes put at path, whole
// from the moment it is there and only this user's to read; gives what
// write gave.
inline constexpr const char* kPyValues = R"PY(
def _blit_table(x, f, most=1000000):
    import csv, itertools
    t = type(x)
    mod = t.__module__.split('.')[0]
    has = lambda *names: all(hasattr(t, n) for n in names)
    if has('to_csv', 'head'):
        if not has('columns'):
            x = x.to_frame()
        x = x.head(most + 1)
        cut = len(x) > most
        x = x.head(most)
        if getattr(x.columns, 'nlevels', 1) > 1:
            x = x.set_axis([str(c) for c in x.columns], axis=1)
        at, names = x.index, []
        if not (type(at).__name__ == 'RangeIndex' and at.start == 0 and at.step == 1):
            names = [str(n) if n is not None else 'index' if len(at.names) == 1 else 'level_%d' % i for i, n in enumerate(at.names)]
        x.to_csv(f, index=bool(names), index_label=names or None)
        return len(x), len(names) + len(x.columns), cut
    if has('detach', 'cpu', 'numpy'):
        x = x.detach().cpu().numpy()
    a = None
    if mod != 'polars' and not has('schema', 'slice') and hasattr(type(x), '__array__') and not isinstance(x, (list, tuple, dict, str)):
        import numpy
        a = numpy.asarray(x)
        if a.dtype.kind == 'M':  # (numpy's times to the nanosecond are plain numbers to Python)
            a = a.astype(str)
    column = lambda v: isinstance(v, (list, tuple)) or hasattr(v, '__len__') and hasattr(v, '__iter__') and not isinstance(v, (str, bytes, dict)) and getattr(v, 'shape', None) != ()
    if mod == 'polars' and has('head'):
        x = x.head(most + 1)
        x = x.collect() if has('collect') else x if has('columns') else x.to_frame()
        header, rows = x.columns, x.iter_rows()
    elif mod == 'pyarrow' and has('schema', 'slice', 'columns'):
        x = x.slice(0, most + 1)
        header, rows = x.schema.names, zip(*[c.to_pylist() for c in x.columns])
    elif a is not None and a.ndim:
        if a.ndim > 2:
            raise TypeError('not a table: an array of %d dimensions %r, and a table takes one or two' % (a.ndim, a.shape))
        if a.dtype.names:
            header, rows = ['index'] + list(a.dtype.names), ((i,) + r.tolist() for i, r in enumerate(a.reshape(-1)))
        elif a.ndim == 1:
            header, rows = ['index', 'value'], enumerate(a[:most + 1].tolist())
        else:
            header, rows = ['index'] + list(range(a.shape[1])), ([i] + r.tolist() for i, r in enumerate(a))
    elif isinstance(x, dict) and x and all(column(v) for v in x.values()):
        header, rows = list(x), itertools.zip_longest(*x.values(), fillvalue='')
    elif isinstance(x, dict):
        header, rows = ['key', 'value'], x.items()
    elif isinstance(x, (list, tuple, set, frozenset)):
        x = list(itertools.islice(x, most + 1))
        if x and all(isinstance(r, dict) for r in x):
            header = {}
            for r in x:
                header.update(dict.fromkeys(r))
            rows = ([r.get(c, '') for c in header] for r in x)
        elif x and all(isinstance(r, (list, tuple)) for r in x):
            header = range(max(len(r) for r in x))
            rows = (list(r) + [''] * (len(header) - len(r)) for r in x)
        else:
            header, rows = ['index', 'value'], enumerate(x)
    else:
        raise TypeError('not a table: %s.%s (a DataFrame, an array, a dict or a list is)' % (mod, t.__name__))
    w = csv.writer(f, lineterminator='\n')
    w.writerow([str(c) for c in header])
    rows, n = iter(rows), 0
    for r in itertools.islice(rows, most):
        w.writerow(r)
        n += 1
    return n, len(header), next(rows, None) is not None


def _blit_value(expr, ns, f, most=1000000):
    try:
        rows, cols, cut = _blit_table(eval(compile(expr, '<value>', 'eval'), ns), f, most)
    except BaseException as e:
        said = str(e)
        return {'ok': False, 'error': said if said.startswith('not a table: ') else '%s: %s' % (type(e).__name__, said)}
    return {'ok': True, 'rows': rows, 'cols': cols, 'cut': cut}


def _blit_vars(ns, f):
    import csv, itertools, reprlib, sys, types
    short = reprlib.Repr()
    short.maxstring, short.maxother, short.maxlist, short.maxdict, short.maxtuple, short.maxset = 80, 80, 5, 4, 5, 5

    def tried(look, v, other):
        try:
            return look(v)
        except KeyboardInterrupt:
            raise
        except BaseException as e:
            return other(v, e)

    def sides(v):
        s = getattr(v, 'shape', None)
        if s is None or isinstance(s, (str, bytes)):
            return length(v)
        return ' x '.join(str(n) for n in tuple(s))

    def length(v, e=None):
        return tried(lambda v: str(len(v)) if hasattr(v, '__len__') and not isinstance(v, (str, bytes)) else '', v, lambda v, e: '')

    def start(v):
        t = type(v)
        if hasattr(t, 'columns') and hasattr(t, 'shape'):  # (a frame: its columns)
            cols = getattr(v, 'column_names', None) or v.columns
            return ', '.join(str(c) for c in itertools.islice(cols, 8)) + (', ...' if len(cols) > 8 else '')
        if hasattr(t, 'dtype') and hasattr(t, 'shape'):  # (an array: what its numbers are, and those of one that is surely here)
            if t.__module__.split('.')[0] != 'numpy' or v.dtype.kind == 'O' or hasattr(t, 'mask'):
                return str(v.dtype)
            return str(v.dtype) + ' ' + sys.modules['numpy'].array2string(v, threshold=60) if hasattr(t, '__setitem__') else str(v)
        return short.repr(v)

    try:
        hidden = set(ns['get_ipython']().user_ns_hidden)
    except Exception:
        hidden = set()
    hidden.update(('In', 'Out', 'exit', 'quit', 'get_ipython'))
    rows = []
    for k, v in list(ns.items()):
        if k.startswith('_') or k in hidden or issubclass(type(v), (types.ModuleType, types.FunctionType, types.BuiltinFunctionType, type)):
            continue
        rows.append([k, type(v).__name__, tried(sides, v, length), ' '.join(tried(start, v, lambda v, e: '(%s)' % type(e).__name__).split())[:120]])
    w = csv.writer(f, lineterminator='\n')
    w.writerow(['name', 'type', 'shape', 'value'])
    w.writerows(sorted(rows, key=lambda r: r[0].lower()))
    return len(rows)


def _blit_file(path, write, *args):
    import os
    part = path + '.part'
    try:
        with os.fdopen(os.open(part, os.O_CREAT | os.O_WRONLY | os.O_TRUNC, 0o600), 'w', newline='', encoding='utf-8', errors='backslashreplace') as f:
            said = write(*args, f)
        os.replace(part, path)
        return said
    except BaseException:
        if os.path.exists(part):
            os.remove(part)
        raise
)PY";

}  // namespace blit

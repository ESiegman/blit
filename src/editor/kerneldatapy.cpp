// Python's side of the data kernels and blit share (kerneldata.hpp): run by
// blit's own kernel, and given to a Jupyter kernel of Python's.
#include "kerneldata.hpp"

namespace blit {

namespace {
// clang-format off
const char kPython[] = R"PY(
"""blit's: a kernel's data frames listed, shown, queried and shared (kerneldata.hpp)."""
import json, math, os, re, sys, tempfile

grids = {}   # frames shown in blit's table view, by their ids
bound = {}   # names given a buffer's rows: (the value, what it was then, the buffer)
written = {} # frames written to a buffer: (the frame, how many cells had run, the buffer)
ran = 0      # cells run so far: one may have changed a frame in place
engine = None  # DuckDB's connection: its own tables last as long as the kernel


def names():  # (the cells' names: blit's own kernel puts its own in place of this)
    from IPython import get_ipython
    return get_ipython().user_ns


def cells_run():
    if ran:
        return ran
    try:
        from IPython import get_ipython
        return get_ipython().execution_count
    except Exception:
        return 0


def library(value):  # ("pandas", "polars", "arrow": the one a frame is of; "": it is none)
    pandas, polars, arrow = (sys.modules.get(m) for m in ("pandas", "polars", "pyarrow"))
    if pandas and isinstance(value, (getattr(pandas, "DataFrame", ()), getattr(pandas, "Series", ()))):
        return "pandas"
    if polars and isinstance(value, (getattr(polars, "DataFrame", ()), getattr(polars, "LazyFrame", ()))):
        return "polars"
    if arrow and isinstance(value, (getattr(arrow, "Table", ()), getattr(arrow, "RecordBatch", ()))):
        return "arrow"
    return ""


def arrow_of(value, oldest=False):
    """A frame as an Arrow table, over the memory it is in: polars' text as
    views, as it keeps it (`oldest`: as every reader of Arrow has it)."""
    import pyarrow
    kind = library(value)
    if kind == "pandas":
        return pyarrow.Table.from_pandas(value.to_frame() if hasattr(value, "to_frame") else value, preserve_index=False)
    if kind == "polars":
        if hasattr(value, "collect"):
            value = value.collect()
        try:
            import polars
            level = polars.CompatLevel
            return value.to_arrow(compat_level=level.oldest() if oldest else level.newest())
        except (AttributeError, TypeError):
            return value.to_arrow()
    return pyarrow.Table.from_batches([value]) if isinstance(value, pyarrow.RecordBatch) else value


def mapped(path):
    import pyarrow
    return pyarrow.ipc.open_file(pyarrow.memory_map(path, "r")).read_all()


def state(value):  # (what a frame made of a buffer was: it is another once a column's memory is)
    if library(value) != "pandas":
        return None
    try:
        columns = [value.iloc[:, i].values for i in range(value.shape[1])]
        return [str(c) for c in value.columns], [v.__array_interface__["data"][0] if hasattr(v, "__array_interface__") else id(v._pa_array) for v in columns], len(value)
    except Exception:
        return object()


def buffer_of(name, value):  # (the buffer whose rows a name still has, or "")
    if name in bound:
        was, then, path = bound[name]
        if was is value and then == state(value):
            return path
    return ""


# ------------------------------------------------------------ buffers

def put(name, into, write):
    """A buffer written whole, then put in place of the one of its name (who
    has that mapped keeps it). In the next folder where the first is full."""
    import errno
    name = "".join(c if c.isalnum() or c in "_-" else "_" for c in name)
    into = into or [own_folder()]
    for k, folder in enumerate(into):
        part = os.path.join(folder, ".%s.%d" % (name, os.getpid()))
        try:
            write(part)
            path = os.path.join(folder, name + ".arrow")
            os.replace(part, path)
            for other in into[:k] + into[k + 1:]:  # (an older one that fitted there)
                if os.path.exists(os.path.join(other, name + ".arrow")):
                    os.unlink(os.path.join(other, name + ".arrow"))
            return path
        except BaseException as e:
            try:
                os.unlink(part)
            except OSError:
                pass
            full = isinstance(e, OSError) and (e.errno == errno.ENOSPC or "No space left" in str(e))
            if not full or k + 1 == len(into):
                raise


_own = []


def own_folder():  # (where blit gave none: a kernel on a Jupyter server)
    if not _own:
        import atexit, shutil
        _own.append(tempfile.mkdtemp(prefix="blit-data-"))
        atexit.register(shutil.rmtree, _own[0], ignore_errors=True)
    return _own[0]


def write_table(table, path):  # (one batch, where text's offsets allow it: a column is then one piece of memory to whoever maps it)
    import pyarrow
    table = table.combine_chunks()
    with pyarrow.OSFile(path, "wb") as f, pyarrow.ipc.new_file(f, table.schema) as w:
        w.write_table(table)


def share(msg):
    name = msg["name"]
    value = names().get(name)
    if not library(value):
        raise NameError("%s is no data frame" % name)
    path = buffer_of(name, value)
    if not path:
        was = written.get(name)
        if was and was[0] is value and (was[1] == cells_run() or library(value) != "pandas") and os.path.exists(was[2]):
            path = was[2]
    if not path:
        missing = lacks(["pyarrow"])
        if missing:
            raise ImportError("sharing %s needs %s" % (name, " and ".join(missing)))
        path = put(name, msg.get("into"), lambda p: write_table(arrow_of(value, True), p))
        written[name] = (value, cells_run(), path)
    return {"path": path}


def numbered(table, floats):
    """A table whose decimals of no digits after the point (DuckDB's sum of
    whole numbers) are whole numbers, where they fit; and the others numbers
    too (floats), as DuckDB gives them to pandas."""
    import pyarrow
    for i, t in enumerate(table.schema.types):
        if not pyarrow.types.is_decimal(t):
            continue
        for to in ([pyarrow.int64()] if t.scale == 0 else []) + ([pyarrow.float64()] if floats else []):
            try:
                table = table.set_column(i, table.schema.names[i], table.column(i).cast(to))
                break
            except pyarrow.ArrowInvalid:
                pass
    return table


def bind(msg):
    """A name given a buffer's rows, as the library the cells use has them:
    pandas' numbers, and all of polars' and pyarrow's, are the buffer's own
    memory."""
    missing = lacks(["pyarrow"])
    if missing:
        raise ImportError("%s is not here: that needs %s" % (msg["name"], " and ".join(missing)))
    table, path = mapped(msg["path"]), msg["path"]
    if "pandas" in sys.modules:
        value = numbered(table, True).to_pandas(split_blocks=True)
    elif "polars" in sys.modules:
        value = sys.modules["polars"].from_arrow(numbered(table, False), rechunk=False)
    else:
        value = table
    names()[msg["name"]] = value
    bound[msg["name"]] = (value, state(value), path)
    return {}


# ------------------------------------------------------------ SQL

def lacks(modules):
    from importlib.util import find_spec
    out = []
    for m in modules:
        try:
            if m not in sys.modules and find_spec(m) is None:
                out.append(m)
        except (ImportError, ValueError):
            out.append(m)
    return out


def magic_there():  # (%%sql is an extension's of the notebook's own: ipython-sql, JupySQL)
    try:
        from IPython import get_ipython
        return get_ipython().find_cell_magic("sql") is not None
    except Exception:
        return False


def tables():  # (DuckDB's own: made by CREATE TABLE in an earlier cell)
    if engine is None:
        return set()
    return {r[0] for r in engine.execute("SELECT table_name FROM duckdb_tables() UNION ALL SELECT view_name FROM duckdb_views() WHERE NOT internal").fetchall()}


def frames(msg):
    ns, out = names(), {}
    for name in msg.get("names", []):
        value = ns.get(name)
        kind = library(value)
        if not kind:
            continue
        try:
            size = int(value.memory_usage(index=False).sum() if hasattr(value, "columns") else value.memory_usage(index=False)) if kind == "pandas" else \
                int(value.nbytes) if kind == "arrow" else int(value.estimated_size()) if hasattr(value, "estimated_size") else 0
        except Exception:
            size = 0
        out[name] = {"bytes": size, "bound": bool(buffer_of(name, value))}
    own = tables()
    return {"frames": out, "tables": [n for n in msg.get("names", []) if n in own], "missing": lacks(["duckdb", "pyarrow"])}


def text(v):  # (a value as a cell's output shows it)
    if v is None:
        return "NULL"
    if isinstance(v, bool):
        return "true" if v else "false"
    if type(v).__name__ == "MonthDayNano":  # (an interval)
        return " ".join("%g %s" % p for p in ((v.months, "months"), (v.days, "days"), (v.nanoseconds / 1e9, "s")) if p[0]) or "0 s"
    if isinstance(v, float):
        if v != v or abs(v) == float("inf") or (v and not 1e-4 <= abs(v) < 1e15):
            return "%g" % v
        return ("%.4f" % v if len(repr(v)) > 6 else repr(v)).rstrip("0").rstrip(".")
    return str(v)


def sql(msg):
    """The statements run in turn; the last one's rows, if it gives any, in a
    buffer: all of them for a result with a name, `most` at most for one
    without. What of them is shown under the cell: the first `show`."""
    global engine
    if msg.get("code", "").startswith("%%sql") and magic_there():
        return {"own": True}
    missing = lacks(["duckdb", "pyarrow"])
    if missing:
        raise ImportError("SQL cells are run by DuckDB, in Python. Missing: %s. To install it: %s -m pip install %s" % (" and ".join(missing), sys.executable or "python3", " ".join(missing)))
    import duckdb, pyarrow
    if engine is None:
        engine = duckdb.connect()
    ns = names()
    return stoppable(engine, lambda: run_over(engine, ns, msg))


def stoppable(con, work):
    """What work() gives, done on a thread of its own: in the main one, where
    Python looks for signals, DuckDB at times waits for good, or crashes,
    after a Ctrl+C. Here that only asks DuckDB to stop, until it has."""
    import threading
    out, stopped = {}, None

    def run():
        try:
            out["value"] = work()
        except BaseException as e:
            out["error"] = e

    t = threading.Thread(target=run, daemon=True)
    t.start()
    while t.is_alive():
        try:
            if stopped is not None:
                con.interrupt()
            t.join(None if stopped is None else 0.05)
        except KeyboardInterrupt as e:
            stopped = e
    if "error" in out:
        raise stopped or out["error"]
    return out["value"]


def run_over(con, ns, msg):
    known, given = tables(), []
    buffers = msg.get("shared", {})
    try:
        for name in msg.get("names", []):
            if name in known:
                continue
            if name in buffers:
                value = mapped(buffers[name])
            else:
                value = ns.get(name)
                kind = library(value)
                if not kind:
                    continue
                value = arrow_of(value) if kind != "pandas" else value.to_frame() if hasattr(value, "to_frame") else value
            con.register(name, value)
            given.append(name)
            del value
        for statement in msg["statements"][:-1]:
            con.execute(statement)
        return answer(con, msg)
    finally:
        for name in given:
            try:
                con.unregister(name)
            except Exception:
                pass


def answer(con, msg):  # (the last statement's)
    import pyarrow
    last = msg["statements"][-1]
    if msg.get("changes"):
        row = con.execute(last).fetchone()
        return {"changed": int(row[0])} if row and msg.get("counts") else {}
    rows_of = con.sql(last)  # (read as they are worked out, not all of them first)
    if rows_of is None or list(rows_of.columns) == ["Success"]:
        return {}
    if list(rows_of.columns) == ["explain_key", "explain_value"]:
        return {"text": "\n".join(str(r[1]) for r in rows_of.fetchall())}
    name, most, said = msg.get("as", ""), int(msg.get("most", 1000000)), {}

    def write(path):
        nonlocal rows_of
        if rows_of is None:  # (again: the first folder had no room for them)
            rows_of = con.sql(last)
        read = getattr(rows_of, "to_arrow_reader", None) or getattr(rows_of, "fetch_arrow_reader", None) or rows_of.fetch_record_batch
        reader, rows_of, said["cut"] = read(1000000), None, False
        if name:
            table = reader.read_all()
            said.update(rows=table.num_rows, head=table.slice(0, msg.get("show", 20)))
            write_table(table, path)
            return
        rows, head = 0, None
        with pyarrow.OSFile(path, "wb") as f, pyarrow.ipc.new_file(f, reader.schema) as w:
            for batch in reader:
                if rows + batch.num_rows > most:
                    batch, said["cut"] = batch.slice(0, most - rows), True
                if head is None or head.num_rows < msg.get("show", 20):
                    head = pyarrow.Table.from_batches(([] if head is None else head.to_batches()) + [batch]).slice(0, msg.get("show", 20))
                if batch.num_rows:
                    w.write_batch(batch)
                rows += batch.num_rows
                if said["cut"]:
                    break
        said.update(rows=rows, head=head if head is not None else reader.schema.empty_table())

    path = put(name or "cell-%d" % msg.get("id", 0), msg.get("into"), write)
    if name:
        bind({"name": name, "path": path})
    head = said["head"]
    kinds = ["number" if pyarrow.types.is_integer(t) or pyarrow.types.is_floating(t) or pyarrow.types.is_decimal(t) else "text" for t in head.schema.types]
    return {"path": path, "rows": said["rows"], "cut": said["cut"], "columns": [[c, k] for c, k in zip(head.schema.names, kinds)],
            "head": [[text(v) for v in r] for r in zip(*[plain(c) for c in head.columns])]}


# ------------------------------------------------------------ the table view

NULLS = ["", "NULL", "null", "NaN", "nan"]
LEVEL_MORE = r"^([^+-]+)[+-].*$"  # (slog's "INFO+2")


def plain(column):  # (a column's values as Python's: a time finer than Python's as text)
    import pyarrow
    try:
        return column.to_pylist()
    except (ValueError, ImportError):
        return column.cast(pyarrow.string()).to_pylist()


class Grid:
    """A pandas DataFrame as blit's table view asks of it: its rows a block
    at a time, filtered and sorted here, found in and counted here; only what
    is drawn crosses. `view` is the rows shown, as positions in the frame, in
    their order (None: all of them, in its own). Nothing copies more of the
    frame than a column, and showing rows only those rows."""

    def __init__(self, df):
        import numpy, pandas
        self.np, self.pd = numpy, pandas
        self.df = df
        idx = df.index
        self.with_index = not (isinstance(idx, pandas.RangeIndex) and idx.start == 0 and idx.step == 1)
        self.names = (["index" if idx.name is None else str(idx.name)] if self.with_index else []) + [str(c) for c in df.columns]
        self.view = None

    def __len__(self):
        return len(self.df)

    def shown(self):
        return len(self.df) if self.view is None else len(self.view)

    def column(self, c):
        if self.with_index:
            if c == 0:
                return self.pd.Series(self.df.index, copy=False)
            c -= 1
        return self.pd.Series(self.df.iloc[:, c].array, copy=False)

    def viewed(self, c):
        s = self.column(c)
        return s if self.view is None else s.iloc[self.view]

    def kind(self, c):
        t = self.df.index.dtype if self.with_index and c == 0 else self.df.dtypes.iloc[c - self.with_index]
        return "int" if t.kind in "iu" else "float" if t.kind == "f" else "text"

    def text(self, v):
        try:
            if self.pd.api.types.is_scalar(v) and self.pd.isna(v):
                return ""
        except (TypeError, ValueError):
            pass
        return str(v)

    def texts(self, s):  # (a column as text, nulls empty)
        return s.map(self.text) if s.dtype.kind == "O" else s.astype(str).where(~s.isna(), "")

    def rows(self, start, count):
        if self.view is None:
            pos = range(start, max(start, min(start + count, len(self.df))))
            part = self.df.iloc[start:start + count]
        else:
            pos = self.view[start:start + count]
            part = self.df.iloc[pos]
        cols = ([part.index.tolist()] if self.with_index else []) + [part.iloc[:, c].tolist() for c in range(part.shape[1])]
        cells = [[self.text(v) for v in col] for col in cols]
        return [list(r) for r in zip(*cells)] if cells else [[] for _ in pos], [int(p) for p in pos]

    def passes(self, f):  # (a filter's tree, kerneltable.cpp's: the rows it takes)
        np, pd = self.np, self.pd
        if "of" in f:
            m = [self.passes(x) for x in f["of"]]
            return ~m[0] if f["op"] == "not" else m[0] & m[1] if f["op"] == "and" else m[0] | m[1]
        if f["op"] == "text":
            m = np.zeros(len(self.df), dtype=bool)
            for c in range(len(self.names)):
                m |= self.texts(self.column(c)).str.lower().str.contains(f["value"].lower(), regex=False, na=False).to_numpy()
            return m
        s = self.column(f["col"])
        op, null, plain = f["op"], s.isna().to_numpy(), self.kind(f["col"]) != "text"
        if not plain:
            null = null | self.texts(s).str.strip().isin(NULLS).to_numpy()
        if op == "null":
            m = null
        elif op == "notnull":
            m = ~null
        elif op == "has":
            m = self.texts(s).str.lower().str.contains(f["value"].lower(), regex=False, na=False).to_numpy() & ~null
        elif op == "in":
            m = self.texts(s).str.strip().str.lower().str.replace(LEVEL_MORE, r"\1", regex=True).isin(f["values"]).to_numpy()
        elif op == "match":
            m = self.texts(s).str.contains(f["value"], regex=True, na=False).to_numpy() & ~null
        else:
            v = f["value"].strip().lower()
            if f["numeric"]:
                x = pd.to_numeric(s, errors="coerce").to_numpy(dtype=float)
                num = ~np.isnan(x)
                y = np.where(num, x, 0.0)
                cmp = np.sign(y - f["num"])
                if s.dtype.kind in "iu" and re.fullmatch(r"[+-]?\d+", f["value"]):  # (to the last digit: as floats, 64-bit IDs one apart are equal)
                    whole, n = s.fillna(0).to_numpy(dtype=np.uint64 if s.dtype.kind == "u" else np.int64), int(f["value"])
                    if np.iinfo(whole.dtype).min <= n <= np.iinfo(whole.dtype).max:
                        cmp = (whole > n).astype(float) - (whole < n)
                valid = num
                if op in ("eq", "ne") and not plain:
                    t = self.texts(s).str.strip().str.lower().to_numpy(dtype=object)
                    cmp = np.where(num, cmp, np.array([(a > v) - (a < v) for a in t], dtype=float))
                    valid = np.ones(len(t), dtype=bool)
            else:
                t = self.texts(s).str.strip().str.lower().to_numpy(dtype=object)
                cmp = np.array([(a > v) - (a < v) for a in t], dtype=float)
                valid = np.ones(len(t), dtype=bool)
            m = valid & {"gt": cmp > 0, "ge": cmp >= 0, "lt": cmp < 0, "le": cmp <= 0, "eq": cmp == 0, "ne": cmp != 0}[op]
            if not f.get("literal"):
                m = np.where(null, op == "ne", m)
        return np.asarray(m, dtype=bool)

    def order(self, filters, sort, keep):
        np = self.np
        mask = None
        for f in filters:
            m = self.passes(f)
            mask = m if mask is None else mask & m
        pos = None if mask is None else np.flatnonzero(mask)
        for col, asc in reversed(sort):  # (each stable: the first one last)
            s = self.column(col)
            if pos is not None:
                s = s.iloc[pos].reset_index(drop=True)
            try:
                by = s.sort_values(kind="stable", ascending=asc, na_position="last").index.to_numpy()
            except TypeError:
                by = self.texts(s).sort_values(kind="stable", ascending=asc).index.to_numpy()
            pos = by if pos is None else pos[by]
        self.view = pos
        if pos is None:
            return keep if keep < len(self.df) else -1
        at = np.flatnonzero(pos == keep) if keep >= 0 else []
        return int(at[0]) if len(at) else -1

    def find(self, start, needle, col, forward):
        np = self.np
        case = needle != needle.lower()
        hit = np.zeros(self.shown(), dtype=bool)
        for c in ([col] if col >= 0 else range(len(self.names))):
            hit |= self.texts(self.viewed(c)).str.contains(needle, regex=False, case=case, na=False).to_numpy()
        at = np.flatnonzero(hit)
        if not len(at):
            return -1
        if forward:
            after = at[at > start]
            return int(after[0] if len(after) else at[0])
        before = at[at < start]
        return int(before[-1] if len(before) else at[-1])

    def groups(self, by, sum, most):
        """The rows shown grouped by the columns `by`: [their values, how many
        rows, the sums of the columns `sum`] each; None: more than `most`."""
        np, pd = self.np, self.pd
        frame = pd.DataFrame({"b%d" % i: self.texts(self.viewed(c)).str.strip().to_numpy(dtype=object) for i, c in enumerate(by)})
        at = frame.groupby(list(frame.columns), sort=False, dropna=False).ngroup().to_numpy()
        n = int(at.max()) + 1 if len(at) else 0
        if n > most:
            return None
        first = np.zeros(n, dtype=np.int64)
        first[at[::-1]] = np.arange(len(at))[::-1]
        values = frame.iloc[first].to_numpy(dtype=object).tolist()
        sums = []
        for c in sum:
            s = self.viewed(c)
            null = s.isna().to_numpy()
            x = s.to_numpy(dtype=float, na_value=np.nan)
            about = np.bincount(at[~null], weights=x[~null], minlength=n)
            some = np.bincount(at[~null], minlength=n) > 0
            if self.kind(c) == "int" and (np.abs(about) < 2.0 ** 62).all():  # (to the last digit, where no sum is past 64 bits)
                whole = np.zeros(n, dtype=np.int64)
                np.add.at(whole, at[~null], s[~null].to_numpy().astype(np.int64))
                sums.append([str(v) if k else "" for v, k in zip(whole.tolist(), some.tolist())])
            else:
                sums.append(["%.15g" % v if k else "" for v, k in zip(about.tolist(), some.tolist())])
        return [[v, k, [s[i] for s in sums]] for i, (v, k) in enumerate(zip(values, np.bincount(at, minlength=n).tolist()))]

    def stats(self, col):
        np, pd = self.np, self.pd
        s, numeric = self.viewed(col), self.kind(col) != "text"
        sums, seen = Tally(col, int(len(s)), numeric), set()

        def parts():
            for i in range(0, len(s), sums.PART):
                yield s.iloc[i:i + sums.PART]

        def numbers(part):  # (what can be drawn: not nulls, not infinity)
            x = part.dropna().to_numpy(dtype=float)
            return x[np.isfinite(x)]

        for part in parts():
            if numeric:
                kept = part.dropna()
                x = numbers(part)
                if len(x):
                    mean = float(x.mean())
                    sums.numbers(len(x), float(x.min()), float(x.max()), mean, float(((x - mean) ** 2).sum()))
            else:
                t = self.texts(part).str.strip()
                kept = t[~(part.isna() | t.isin(NULLS))]
                if len(kept):
                    lens = kept.str.len().to_numpy()
                    sums.lengths(str(kept.iloc[int(lens.argmin())]), str(kept.iloc[int(lens.argmax())]))
            sums.out["nulls"] += int(len(part) - len(kept))
            if len(seen) <= 100000:
                seen.update(kept.unique().tolist())

        def bins(lo, hi):
            total = np.zeros(16, dtype=np.int64)
            for part in parts():
                total += np.bincount(np.minimum(15, ((numbers(part) - lo) / (hi - lo) * 16).astype(int)), minlength=16)
            return total.tolist()

        return sums.done(len(seen), bins)


class Tally:
    """A column's statistics, a part of it at a time, so that a column of a
    gigabyte is not written out once more to be counted."""
    PART = 1 << 20

    def __init__(self, col, rows, numeric):
        self.out = {"col": col, "count": rows, "nulls": 0, "numeric": numeric}
        self.n, self.lo, self.hi, self.mean, self.apart = 0, math.inf, -math.inf, 0.0, 0.0
        self.short = self.long = None

    def numbers(self, n, lo, hi, mean, apart):  # (apart: the squares of what they are from their mean, added up)
        if not n:
            return
        d, both = mean - self.mean, self.n + n
        self.apart += apart + d * d * self.n * n / both
        self.mean += d * n / both
        self.n, self.lo, self.hi = both, min(self.lo, lo), max(self.hi, hi)

    def lengths(self, short, long):
        if self.short is None or len(short) < len(self.short):
            self.short = short
        if self.long is None or len(long) > len(self.long):
            self.long = long

    def done(self, distinct, bins):
        out = self.out
        out["distinct"], out["distinct_more"] = min(distinct, 100000), distinct > 100000
        if self.n:
            out.update(min=self.lo, max=self.hi, mean=self.mean, sd=math.sqrt(self.apart / (self.n - 1)) if self.n > 1 else 0.0)
            out["bins"] = bins(self.lo, self.hi) if self.hi > self.lo else [self.n] + [0] * 15
        elif self.short is not None:
            out.update(shortest=self.short, longest=self.long)
        return out


class ArrowGrid:
    """The same of an Arrow table: a pyarrow one, a polars frame over its own
    memory, a buffer mapped."""

    def __init__(self, table):
        import pyarrow, pyarrow.compute
        self.pa, self.pc = pyarrow, pyarrow.compute
        self.table, self.view = table, None
        self.names = [str(n) for n in table.schema.names]

    def __len__(self):
        return self.table.num_rows

    def shown(self):
        return len(self) if self.view is None else len(self.view)

    def kind(self, c):
        t = self.table.schema.types[c]
        return "int" if self.pa.types.is_integer(t) else "float" if self.pa.types.is_floating(t) or self.pa.types.is_decimal(t) else "text"

    def take(self, column, pos):  # (text kept as views, polars' way, is not taken from as it is)
        try:
            return column.take(pos)
        except self.pa.ArrowNotImplementedError:
            return column.cast(self.pa.large_string()).take(pos)

    def viewed(self, c):
        column = self.table.column(c)
        return column if self.view is None else self.take(column, self.view)

    @staticmethod
    def text(v):
        return "" if v is None or v != v else str(v)

    def texts(self, column):  # (nulls empty)
        pa = self.pa
        if pa.types.is_dictionary(column.type):
            column = column.cast(column.type.value_type)
        try:
            column = column.cast(pa.large_string())
        except (pa.ArrowInvalid, pa.ArrowNotImplementedError):
            column = pa.chunked_array([pa.array([self.text(v) for v in plain(column)], pa.large_string())])
        return self.pc.fill_null(column, "")

    def nulls(self, column, trimmed):
        return self.pc.or_(self.pc.is_null(column, nan_is_null=True), self.pc.is_in(trimmed, value_set=self.pa.array(NULLS, self.pa.large_string())))

    def numbers(self, column, trimmed):  # (null: no number)
        pa, pc = self.pa, self.pc
        if pa.types.is_integer(column.type) or pa.types.is_floating(column.type) or pa.types.is_decimal(column.type):
            x = column.cast(pa.float64(), safe=False)
        else:
            number = pc.match_substring_regex(trimmed, r"^[-+]?([0-9]+[.]?[0-9]*|[.][0-9]+)([eE][-+]?[0-9]+)?$")
            x = pc.if_else(number, trimmed, pa.scalar(None, pa.large_string())).cast(pa.float64())
        return pc.if_else(pc.is_nan(x), pa.scalar(None, pa.float64()), x)

    def rows(self, start, count):
        if self.view is None:
            pos = range(start, max(start, min(start + count, len(self))))
            columns = [plain(c) for c in self.table.slice(start, count).columns]
        else:
            at = self.view.slice(start, count)
            pos, columns = at.to_pylist(), []
            for c in self.table.columns:
                try:
                    columns.append(plain(c.take(at)))
                except self.pa.ArrowNotImplementedError:
                    columns.append([c[i].as_py() for i in pos])
        cells = [[self.text(v) for v in c] for c in columns]
        return [list(r) for r in zip(*cells)] if cells else [[] for _ in pos], list(pos)

    def passes(self, f):  # (as Grid's)
        pa, pc = self.pa, self.pc
        if "of" in f:
            m = [self.passes(x) for x in f["of"]]
            return pc.invert(m[0]) if f["op"] == "not" else (pc.and_ if f["op"] == "and" else pc.or_)(*m)
        if f["op"] == "text":
            m = None
            for c in self.table.columns:
                has = pc.match_substring(self.texts(c), f["value"], ignore_case=True)
                m = has if m is None else pc.or_(m, has)
            return m
        column, op, plain = self.table.column(f["col"]), f["op"], self.kind(f["col"]) != "text"
        t = None if plain else pc.utf8_trim_whitespace(self.texts(column))
        null = pc.is_null(column, nan_is_null=True) if plain else self.nulls(column, t)
        if op == "null":
            m = null
        elif op == "notnull":
            m = pc.invert(null)
        elif op == "has":
            m = pc.and_(pc.match_substring(self.texts(column), f["value"], ignore_case=True), pc.invert(null))
        elif op == "in":
            level = pc.replace_substring_regex(pc.utf8_lower(pc.utf8_trim_whitespace(self.texts(column))), LEVEL_MORE, r"\1")
            m = pc.is_in(level, value_set=pa.array(f["values"], pa.large_string()))
        elif op == "match":
            m = pc.and_(pc.match_substring_regex(self.texts(column), f["value"]), pc.invert(null))
        else:
            how = {"gt": pc.greater, "ge": pc.greater_equal, "lt": pc.less, "le": pc.less_equal, "eq": pc.equal, "ne": pc.not_equal}[op]
            if plain and f["numeric"]:
                m = pc.fill_null(how(self.numbers(column, t), pa.scalar(float(f["num"]), pa.float64())), False)
            else:
                m = how(pc.utf8_lower(pc.utf8_trim_whitespace(self.texts(column)) if plain else t), pa.scalar(f["value"].strip().lower(), pa.large_string()))
            if f["numeric"] and not plain:
                of_number = how(self.numbers(column, t), pa.scalar(float(f["num"]), pa.float64()))
                m = pc.coalesce(of_number, m if op in ("eq", "ne") else pa.scalar(False))
            if not f.get("literal"):
                m = pc.if_else(null, pa.scalar(op == "ne"), m)
        return m

    def order(self, filters, sort, keep):
        pa, pc, mask = self.pa, self.pc, None
        for f in filters:
            m = self.passes(f)
            mask = m if mask is None else pc.and_(mask, m)
        pos = None if mask is None else pc.indices_nonzero(mask).cast(pa.int64())
        for col, asc in reversed(sort):  # (each stable: the first one last)
            column = self.table.column(col) if pos is None else self.take(self.table.column(col), pos)
            how = {"sort_keys": [("", "ascending" if asc else "descending")], "null_placement": "at_end"}
            try:
                by = pc.sort_indices(column, **how)
            except (pa.ArrowNotImplementedError, pa.ArrowTypeError, pa.ArrowInvalid):
                by = pc.sort_indices(self.texts(column), **how)
            pos = by.cast(pa.int64()) if pos is None else pos.take(by)
        self.view = pos
        if pos is None:
            return keep if keep < len(self) else -1
        return pc.index(pos, keep).as_py() if keep >= 0 else -1

    def find(self, start, needle, col, forward):
        pc, hit = self.pc, None
        for c in ([col] if col >= 0 else range(len(self.names))):
            m = pc.match_substring(self.texts(self.viewed(c)), needle, ignore_case=needle == needle.lower())
            hit = m if hit is None else pc.or_(hit, m)
        at = pc.indices_nonzero(hit) if hit is not None else []
        if not len(at):
            return -1
        near = at.filter(pc.greater(at, start) if forward else pc.less(at, start))
        near = near if len(near) else at
        return near[0 if forward else len(near) - 1].as_py()

    def groups(self, by, sum, most):
        pa, pc = self.pa, self.pc
        names = ["b%d" % i for i in range(len(by))]
        columns = [pc.utf8_trim_whitespace(self.texts(self.viewed(c))) for c in by]
        for i, c in enumerate(sum):
            x = self.viewed(c)
            real = x.cast(pa.float64(), safe=False)
            columns.append(pc.if_else(pc.is_nan(real), pa.scalar(None, pa.float64()), real))
            columns.append(x if self.kind(c) == "int" else real)
            names += ["f%d" % i, "x%d" % i]
        found = pa.table(columns, names=names).group_by(names[:len(by)]).aggregate([(n, "sum") for n in names[len(by):]] + [([], "count_all")])
        if found.num_rows > most:
            return None
        sums = []
        for i, c in enumerate(sum):
            about, whole = found.column("f%d_sum" % i).to_pylist(), found.column("x%d_sum" % i).to_pylist()
            exact = self.kind(c) == "int" and all(v is None or abs(v) < 2.0 ** 62 for v in about)
            sums.append(["" if v is None else str(w) if exact else "%.15g" % v for v, w in zip(about, whole)])
        values = [found.column(n).to_pylist() for n in names[:len(by)]]
        return [[[v[i] for v in values], k, [s[i] for s in sums]] for i, k in enumerate(found.column("count_all").to_pylist())]

    def stats(self, col):
        pa, pc = self.pa, self.pc
        column, numeric = self.viewed(col), self.kind(col) != "text"
        sums, seen = Tally(col, len(column), numeric), None

        def parts():
            for i in range(0, len(column), sums.PART):
                yield column.slice(i, sums.PART)

        def numbers(part):  # (what can be drawn: not nulls, not infinity)
            x = part.cast(pa.float64(), safe=False)
            return x.filter(pc.is_finite(x)).drop_null()

        for part in parts():
            if numeric:
                kept = part.filter(pc.invert(pc.is_null(part, nan_is_null=True)))
                x = numbers(part)
                if len(x):
                    ends, mean = pc.min_max(x).as_py(), pc.mean(x).as_py()
                    sums.numbers(len(x), ends["min"], ends["max"], mean, pc.variance(x).as_py() * len(x))
            else:
                t = pc.utf8_trim_whitespace(self.texts(part))
                kept = t.filter(pc.invert(self.nulls(part, t)))
                if len(kept):
                    lens = pc.utf8_length(kept)
                    ends = pc.min_max(lens).as_py()
                    sums.lengths(*(kept[pc.index(lens, ends[k]).as_py()].as_py() for k in ("min", "max")))
            sums.out["nulls"] += len(part) - len(kept)
            if seen is None or len(seen) <= 100000:
                new = pc.unique(kept)
                seen = new if seen is None else pc.unique(pa.concat_arrays([seen, new]))

        def bins(lo, hi):
            total = [0] * 16
            for part in parts():
                at = pc.min_element_wise(pc.floor(pc.multiply(pc.divide(pc.subtract(numbers(part), lo), hi - lo), 16.0)), 15.0)
                for v in pc.value_counts(at).to_pylist():
                    total[int(v["values"])] += v["counts"]
            return total

        return sums.done(0 if seen is None else len(seen), bins)


def grid_of(value):
    """A value as the table view's, if it is a frame or can be made one with
    no copy; else None."""
    kind = library(value)
    try:
        if kind in ("polars", "arrow") and not lacks(["pyarrow"]):
            return ArrowGrid(arrow_of(value))
        if kind == "polars":
            return Grid((value.collect() if hasattr(value, "collect") else value).to_pandas())
        if kind == "pandas":
            return Grid(value.to_frame() if hasattr(value, "to_frame") else value)
        if type(value).__module__.split(".")[0] == "numpy" and type(value).__name__ == "ndarray" and value.ndim in (1, 2):
            import pandas
            return Grid(pandas.DataFrame(value, copy=False))
    except Exception:
        pass
    return None


def value(msg):
    """A frame by its expression, or a buffer by its path, kept for the table
    view. No "grid" in the answer: it is something else."""
    if msg.get("path"):
        grid = ArrowGrid(mapped(msg["path"]))
    else:
        grid = grid_of(eval(compile(msg["expr"], "<value>", "eval"), names()))
        if grid is None:
            return {}
    gid = msg.get("id", 0)
    grids[gid] = grid
    while len(grids) > 8:
        del grids[next(iter(grids))]
    return {"grid": gid, "rows": len(grid), "columns": [[n, grid.kind(c)] for c, n in enumerate(grid.names)]}


def table(msg):
    op, of = msg["op"], msg.get("of", 0)
    if op == "table_close":
        grids.pop(of, None)
        return {}
    g = grids.get(of)
    if g is None:
        raise LookupError("the frame is no longer kept (the kernel restarted?)")
    # (Each order asked for has a number. One made after blit gave up waiting
    # for it is not the one it shows: what it asks is of the order it names,
    # so that one and the last it knew of are both kept.)
    views = vars(g).setdefault("views", {0: None})
    if op != "table_order" and msg.get("order") in views:
        g.view = views[msg["order"]]
    if op == "table_rows":
        rows, numbers = g.rows(int(msg.get("start", 0)), int(msg.get("count", 256)))
        return {"rows": rows, "numbers": numbers}
    if op == "table_order":
        kept = g.order(msg.get("filters", []), msg.get("sort", []), int(msg.get("keep", -1)))
        was = msg.get("was", 0)
        g.views = {was: views.get(was), msg.get("order", 0): g.view}
        return {"kept": kept, "rows": g.shown()}
    if op == "table_find":
        return {"found": g.find(int(msg.get("from", 0)), msg.get("needle", ""), int(msg.get("col", -1)), bool(msg.get("forward", True)))}
    if op == "table_group":
        found = g.groups(msg["by"], msg["sum"], int(msg["most"]))
        return {"many": True} if found is None else {"groups": found}
    return {"stats": g.stats(int(msg.get("col", 0)))}


def call(op, msg):
    try:
        out = (table if op.startswith("table_") else {"frames": frames, "share": share, "bind": bind, "sql": sql, "value": value}[op])(msg)
        return dict(out, ok=True)
    except BaseException as e:
        said = str(e) or type(e).__name__
        return {"ok": False, "kind": type(e).__name__, "error": said if isinstance(e, (LookupError, ImportError, NameError)) or op == "sql" else "%s: %s" % (type(e).__name__, said)}


def reply(op, line):  # (a Jupyter kernel's: the answer printed, for the bridge)
    sys.stdout.write(json.dumps(call(op, json.loads(line)), default=str))
    sys.stdout.flush()
)PY";
// clang-format on
}  // namespace

std::string_view kernel_data_python() { return std::string_view(kPython).substr(1); }

}  // namespace blit

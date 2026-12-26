"""A stand-in for MATLAB kept at its prompt (tests/fake-matlab.sh runs it for
`matlab -nodesktop -nosplash -r "blit_session('start', 'FOLDER', OWNER)"`, as blit's
session and its debug adapter start MATLAB): no MATLAB runs. It writes
FOLDER/ready (its pid) once FAKE_MATLAB_HOLD's file is there and after
FAKE_MATLAB_START seconds, then reads lines at
its prompt (">> ", "K>> " when stopped in its debugger) as MATLAB would:

- a run of `matlab -batch` (blit_session('run', JOB) ...): the statement
  run by fake-matlab.sh -batch in the job's folder, its output to JOB.out,
  how it ended to JOB.done (blit_session('interrupted') after a Ctrl+C);
- blit's requests, framed by blit_session's marks: 'eval' (FOLDER/ID.m's
  code) and 'ask' (vars, complete, filters, copy, value, children, stack, path, breaks,
  shadows, figures, export, publish, fixfloat), answered from its own small
  workspace (fixfloat: from MODEL.fixfloat.json, the signals of its two
  runs), and the parallel pool's and batch jobs' (tests/matlab/parallel);
- dbstop/dbclear lines (a condition's blit_session('hit', ...) and
  blit_session('log', ...) as blit_session.m has them), and at K>> dbstep,
  dbcont, dbquit, dbup, dbdown.

The code it runs is a small part of MATLAB's: numbers, row and column
vectors and matrices ([1 2; 3 4], 1:5, zeros(2,3,4)), strings, structs
(s.a = 1), cells, + - * / ^ and comparisons, if/for/while, functions and
scripts in .m files of its folder (its stack for the debugger), disp,
fprintf, error, warning, pause (Ctrl+C stops it), and figures: plot,
figure, title, step, bode, pzmap, freqz, pspectrum each draw on one, which
blit_session exports as a PNG of the Plots tab's size, with its axes
(NAME.axes) so that blit can pan and zoom it. Every line it reads is
written down in $FAKE_MATLAB_LINES, if set, after "line "; a pause begun, as "pausing".
"""

import importlib.util
import json
import math
import os
import re
import signal
import struct
import subprocess
import sys
import time
import zlib

LOG = os.environ.get("FAKE_MATLAB_LINES")


def log(text):
    if LOG:
        with open(LOG, "a") as f:
            f.write(text + "\n")


def out(text):
    if os.environ.get("FAKE_MATLAB_SAID"):
        log("said " + repr(text))
    sys.stdout.write(text)
    sys.stdout.flush()


class MatlabError(Exception):
    def __init__(self, message, where=None):
        Exception.__init__(self, message)
        self.message = message
        self.where = where  # (frame name, line) it was raised at
        self.stack = []  # (name, line, file, code): the functions it came through, the innermost first
        self.through = []  # (their frames)


class Quit(Exception):
    """dbquit: back to >>."""


# ---------------------------------------------------------------- values

class Mat:
    """A numeric (or logical) array: its dims, its elements column by column."""

    def __init__(self, dims, data, cls="double"):
        self.dims = list(dims)
        self.data = list(data)
        self.cls = cls

    @staticmethod
    def scalar(v, cls="double"):
        return Mat([1, 1], [v], cls)

    def numel(self):
        n = 1
        for d in self.dims:
            n *= d
        return n

    def is_scalar(self):
        return self.numel() == 1

    def value(self):
        return self.data[0]

    def __call__(self, *idx):
        return index(self, list(idx))


class Struct(dict):
    pass


class Cell:
    def __init__(self, dims, data):
        self.dims = list(dims)
        self.data = list(data)


class Obj:
    """An object of a class of MATLAB's (an LTI system: tf)."""

    def __init__(self, cls, fields):
        self.cls = cls
        self.fields = fields


def as_mat(v):
    if isinstance(v, Mat):
        return v
    if isinstance(v, bool):
        return Mat.scalar(1.0 if v else 0.0, "logical")
    if isinstance(v, (int, float)):
        return Mat.scalar(float(v))
    if isinstance(v, str):
        return Mat([1, len(v)], [float(ord(c)) for c in v], "char")
    raise MatlabError("Operands must be numeric")


def class_of(v):
    if isinstance(v, Mat):
        return v.cls
    if isinstance(v, str):
        return "char"
    if isinstance(v, Struct):
        return "struct"
    if isinstance(v, Cell):
        return "cell"
    if isinstance(v, Obj):
        return v.cls
    return "double"


def dims_of(v):
    if isinstance(v, Mat):
        return v.dims
    if isinstance(v, str):
        return [1, len(v)]
    if isinstance(v, Cell):
        return v.dims
    return [1, 1]


def size_text(v):
    return "x".join(str(d) for d in dims_of(v))


def fmt_num(x):
    if isinstance(x, float) and (math.isnan(x)):
        return "NaN"
    if isinstance(x, float) and math.isinf(x):
        return "Inf" if x > 0 else "-Inf"
    if float(x).is_integer() and abs(x) < 1e15:
        return str(int(x))
    return "%.4f" % x


def glance(v):
    if isinstance(v, str):
        return "'%s'" % v if len(v) <= 80 else ""
    if isinstance(v, Mat):
        if v.is_scalar():
            return fmt_num(v.value()) if v.cls != "logical" else ("1" if v.value() else "0")
        if len(v.dims) == 2 and min(v.dims) == 1 and v.numel() <= 10:
            return "[" + " ".join(fmt_num(x) for x in v.data) + "]"
        return ""
    if isinstance(v, Struct):
        return ", ".join(v.keys())
    return ""


def display(name, v):
    """What MATLAB prints for `name = value` without a semicolon."""
    if isinstance(v, str):
        return "%s =\n\n    '%s'\n\n" % (name, v)
    if isinstance(v, Struct):
        lines = "".join("    %s: %s\n" % (k, glance(x) or "[%s %s]" % (size_text(x), class_of(x))) for k, x in v.items())
        return "%s = \n\n  struct with fields:\n\n%s\n" % (name, lines)
    if isinstance(v, Cell):
        return "%s =\n\n  %s cell array\n\n" % (name, size_text(v))
    if isinstance(v, Obj):
        return "%s =\n\n  %s\n\n" % (name, v.cls)
    m = as_mat(v)
    if m.numel() == 0:
        return "%s =\n\n     []\n\n" % name
    if len(m.dims) > 2:
        return "%s =\n\n  %s array\n\n" % (name, size_text(m))
    rows, cols = m.dims
    text = ""
    for r in range(rows):
        text += "".join("%6s" % fmt_num(m.data[c * rows + r]) for c in range(cols)) + "\n"
    return "%s =\n\n%s\n" % (name, text)


def to_str(v):
    if isinstance(v, str):
        return v
    m = as_mat(v)
    if m.cls == "char":
        return "".join(chr(int(x)) for x in m.data)
    return " ".join(fmt_num(x) for x in m.data)


# ---------------------------------------------------------------- arithmetic

def broadcast(a, b, f, cls=None):
    a, b = as_mat(a), as_mat(b)
    if a.is_scalar():
        return Mat(b.dims, [f(a.value(), y) for y in b.data], cls or "double")
    if b.is_scalar():
        return Mat(a.dims, [f(x, b.value()) for x in a.data], cls or "double")
    if a.dims != b.dims:
        raise MatlabError("Arrays have incompatible sizes for this operation.")
    return Mat(a.dims, [f(x, y) for x, y in zip(a.data, b.data)], cls or "double")


def div(x, y):
    if y == 0:
        return math.nan if x == 0 else math.copysign(math.inf, x)
    return x / y


def mtimes(a, b):
    a, b = as_mat(a), as_mat(b)
    if a.is_scalar() or b.is_scalar():
        return broadcast(a, b, lambda x, y: x * y)
    if a.dims[1] != b.dims[0]:
        raise MatlabError("Incorrect dimensions for matrix multiplication.")
    n, k, m = a.dims[0], a.dims[1], b.dims[1]
    data = []
    for c in range(m):
        for r in range(n):
            data.append(sum(a.data[j * n + r] * b.data[c * k + j] for j in range(k)))
    return Mat([n, m], data)


def truth(v):
    m = as_mat(v)
    return m.numel() > 0 and all(x != 0 for x in m.data)


def index(v, idx):
    """v(idx...): 1-based, ':' whole."""
    dims = dims_of(v)
    data = v.data if isinstance(v, (Mat, Cell)) else as_mat(v).data
    if len(idx) == 1:
        i = idx[0]
        sel = list(range(len(data))) if i == ":" else [int(x) - 1 for x in as_mat(i).data]
        for s in sel:
            if s < 0 or s >= len(data):
                raise MatlabError("Index exceeds the number of array elements. Index must not exceed %d." % len(data))
        vals = [data[s] for s in sel]
        if isinstance(v, Cell):
            return Cell([1, len(vals)], vals)
        shape = [1, len(vals)] if dims[0] == 1 or i == ":" and False else ([len(vals), 1] if dims[1] == 1 else [1, len(vals)])
        return Mat(shape, vals, v.cls if isinstance(v, Mat) else "double")
    dims = list(dims) + [1] * (len(idx) - len(dims))
    picks = []
    for k, i in enumerate(idx):
        picks.append(list(range(dims[k])) if i == ":" else [int(x) - 1 for x in as_mat(i).data])
    out_dims = [len(p) for p in picks]
    vals = []

    def walk(k, offset, stride):
        if k == len(picks):
            vals.append(data[offset])
            return
        for p in picks[k]:
            if p >= dims[k]:
                raise MatlabError("Index in position %d exceeds array bounds (must not exceed %d)." % (k + 1, dims[k]))
            walk(k + 1, offset + p * stride, stride * dims[k])

    # (column-major: the first index varies fastest)
    def gen():
        import itertools
        for combo in itertools.product(*reversed(picks)):
            combo = list(reversed(combo))
            off, stride = 0, 1
            for k, p in enumerate(combo):
                off += p * stride
                stride *= dims[k]
            vals.append(data[off])
    gen()
    while len(out_dims) > 2 and out_dims[-1] == 1:
        out_dims.pop()
    return Mat(out_dims, vals, v.cls if isinstance(v, Mat) else "double")


# ---------------------------------------------------------------- the parser

TOKEN = re.compile(r"\s*(?:(?P<num>\d+\.?\d*(?:[eE][+-]?\d+)?|\.\d+(?:[eE][+-]?\d+)?)|(?P<str>\"[^\"]*\")|(?P<id>[A-Za-z_]\w*)|(?P<op>\.\*|\./|\.\^|==|~=|<=|>=|&&|\|\||[-+*/^<>&|~:()\[\]{},;=.']))")


def tokens(text):
    out = []
    i = 0
    prev = None
    while i < len(text):
        if text[i] in " \t":
            i += 1
            continue
        space = i > 0 and text[i - 1] in " \t"
        # (' starts a string unless it follows a value: a transpose)
        if text[i] == "'" and not (prev and (prev[0] in ("num", "id", "str") or prev[1] in (")", "]", "}", "'")) and not space):
            j = i + 1
            s = ""
            while j < len(text):
                if text[j] == "'" and j + 1 < len(text) and text[j + 1] == "'":
                    s += "'"
                    j += 2
                    continue
                if text[j] == "'":
                    break
                s += text[j]
                j += 1
            prev = ("chr", s, space)
            out.append(prev)
            i = j + 1
            continue
        m = TOKEN.match(text, i)
        if not m or m.end() == i:
            raise MatlabError("Invalid text: %s" % text[i:])
        kind = m.lastgroup
        val = m.group(kind)
        prev = (kind, val, space)
        out.append(prev)
        i = m.end()
    return out


class Parser:
    def __init__(self, toks, interp):
        self.t = toks
        self.i = 0
        self.m = interp
        self.matrix = 0

    def peek(self, k=0):
        return self.t[self.i + k] if self.i + k < len(self.t) else (None, None, False)

    def take(self, val=None):
        tok = self.peek()
        if val is not None and tok[1] != val:
            raise MatlabError("Invalid expression: expected '%s'" % val)
        self.i += 1
        return tok

    def done(self):
        return self.i >= len(self.t)

    def expr(self):
        return self.oror()

    def binary(self, nxt, ops, f):
        a = nxt()
        while True:
            tok = self.peek()
            if tok[0] != "op" or tok[1] not in ops:
                return a
            if self.matrix and tok[2] and tok[1] in "+-" and not self.peek(1)[2]:
                return a  # ([1 -2]: a new element)
            self.take()
            a = f(tok[1], a, nxt())

    def oror(self):
        return self.binary(self.andand, ("||",), lambda o, a, b: Mat.scalar(1.0 if truth(a) or truth(b) else 0.0, "logical"))

    def andand(self):
        return self.binary(self.orr, ("&&",), lambda o, a, b: Mat.scalar(1.0 if truth(a) and truth(b) else 0.0, "logical"))

    def orr(self):
        return self.binary(self.andd, ("|",), lambda o, a, b: broadcast(a, b, lambda x, y: float(bool(x) or bool(y)), "logical"))

    def andd(self):
        return self.binary(self.comp, ("&",), lambda o, a, b: broadcast(a, b, lambda x, y: float(bool(x) and bool(y)), "logical"))

    def comp(self):
        ops = {"==": lambda x, y: x == y, "~=": lambda x, y: x != y, "<": lambda x, y: x < y, ">": lambda x, y: x > y, "<=": lambda x, y: x <= y, ">=": lambda x, y: x >= y}
        return self.binary(self.rng, tuple(ops), lambda o, a, b: broadcast(a, b, lambda x, y: float(ops[o](x, y)), "logical"))

    def rng(self):
        a = self.add()
        if self.peek()[1] == ":" and not self.matrix_colon():
            self.take()
            b = self.add()
            step = 1.0
            if self.peek()[1] == ":":
                self.take()
                step, b = as_mat(b).value(), self.add()
            lo, hi = as_mat(a).value(), as_mat(b).value()
            vals = []
            x = lo
            while (step > 0 and x <= hi + 1e-12) or (step < 0 and x >= hi - 1e-12):
                vals.append(x)
                x = lo + step * len(vals)
            return Mat([1, len(vals)], vals)
        return a

    def matrix_colon(self):
        return False

    def add(self):
        return self.binary(self.mul, ("+", "-"), lambda o, a, b: broadcast(a, b, (lambda x, y: x + y) if o == "+" else (lambda x, y: x - y)))

    def mul(self):
        def f(o, a, b):
            if o == "*":
                return mtimes(a, b)
            if o == ".*":
                return broadcast(a, b, lambda x, y: x * y)
            return broadcast(a, b, div)
        return self.binary(self.unary, ("*", "/", ".*", "./"), f)

    def unary(self):
        tok = self.peek()
        if tok[1] == "-":
            self.take()
            return broadcast(Mat.scalar(0.0), self.unary(), lambda x, y: x - y)
        if tok[1] == "+":
            self.take()
            return self.unary()
        if tok[1] == "~":
            self.take()
            return broadcast(self.unary(), Mat.scalar(0.0), lambda x, y: float(not x), "logical")
        return self.power()

    def power(self):
        a = self.postfix()
        while self.peek()[1] in ("^", ".^"):
            self.take()
            b = self.unary()
            a = broadcast(a, b, lambda x, y: math.pow(x, y) if not (x < 0 and not float(y).is_integer()) else math.nan)
        return a

    def args(self, close):
        out = []
        saved = self.matrix
        self.matrix = 0
        if self.peek()[1] == close:
            self.take()
            self.matrix = saved
            return out
        while True:
            if self.peek()[1] == ":" and self.peek(1)[1] in (",", close):
                self.take()
                out.append(":")
            else:
                out.append(self.expr())
            tok = self.take()
            if tok[1] == close:
                break
            if tok[1] != ",":
                raise MatlabError("Invalid expression: expected ',' or '%s'" % close)
        self.matrix = saved
        return out

    def postfix(self):
        tok = self.peek()
        if tok[0] == "id" and not (self.matrix and False):
            self.take()
            name = tok[1]
            if self.peek()[1] == "(" and not (self.matrix and self.peek()[2]):
                self.take()
                a = self.args(")")
                v = self.m.call_or_index(name, a)
            elif self.peek()[1] == "{" and not (self.matrix and self.peek()[2]):
                self.take()
                a = self.args("}")
                c = self.m.lookup(name)
                v = c.data[int(as_mat(a[0]).value()) - 1] if isinstance(c, Cell) else None
            else:
                v = self.m.call_or_index(name, None)
            while self.peek()[1] == "." and self.peek(1)[0] == "id" and not self.peek()[2]:
                self.take()
                f = self.take()[1]
                if isinstance(v, Struct) and f in v:
                    v = v[f]
                elif isinstance(v, Obj) and f in v.fields:
                    v = v.fields[f]
                else:
                    raise MatlabError("Unrecognized field name \"%s\"." % f)
            while self.peek()[1] == "'" and not self.peek()[2]:
                self.take()
                v = transpose(v)
            return v
        v = self.primary()
        while self.peek()[1] == "'" and not self.peek()[2]:
            self.take()
            v = transpose(v)
        return v

    def primary(self):
        tok = self.take()
        if tok[0] == "num":
            return Mat.scalar(float(tok[1]))
        if tok[0] == "chr":
            return tok[1]
        if tok[0] == "str":
            return tok[1][1:-1]
        if tok[1] == "(":
            saved = self.matrix
            self.matrix = 0
            v = self.expr()
            self.matrix = saved
            self.take(")")
            return v
        if tok[1] == "[":
            return self.bracket("]")
        if tok[1] == "{":
            rows = self.rows("}")
            vals = [x for r in rows for x in r]
            return Cell([len(rows) if rows else 0, len(rows[0]) if rows else 0], vals)
        raise MatlabError("Invalid expression.")

    def rows(self, close):
        rows = [[]]
        self.matrix += 1
        while True:
            tok = self.peek()
            if tok[1] is None:
                raise MatlabError("Invalid expression: no '%s'" % close)
            if tok[1] == close:
                self.take()
                break
            if tok[1] == ";":
                self.take()
                rows.append([])
                continue
            if tok[1] == ",":
                self.take()
                continue
            rows[-1].append(self.expr())
        self.matrix -= 1
        return [r for r in rows if r] if any(rows) else []

    def bracket(self, close):
        rows = self.rows(close)
        if not rows:
            return Mat([0, 0], [])
        if all(isinstance(x, str) for r in rows for x in r) and len(rows) == 1:
            return "".join(rows[0])
        mats = [[as_mat(x) for x in r] for r in rows]
        # (each row: its parts side by side; then the rows one on another)
        row_mats = []
        for r in mats:
            h = r[0].dims[0]
            cols = []
            for m in r:
                if m.dims[0] != h and m.numel() > 0:
                    raise MatlabError("Dimensions of arrays being concatenated are not consistent.")
                for c in range(m.dims[1] if len(m.dims) > 1 else 1):
                    cols.append(m.data[c * m.dims[0]:(c + 1) * m.dims[0]])
            row_mats.append((h, cols))
        width = len(row_mats[0][1])
        if any(len(c) != width for _, c in row_mats):
            raise MatlabError("Dimensions of arrays being concatenated are not consistent.")
        height = sum(h for h, _ in row_mats)
        data = []
        for c in range(width):
            for h, cols in row_mats:
                data += cols[c]
        cls = "logical" if all(m.cls == "logical" for r in mats for m in r) else "double"
        return Mat([height, width], data, cls)


def transpose(v):
    m = as_mat(v)
    if len(m.dims) != 2:
        raise MatlabError("Transpose on ND array is not defined.")
    r, c = m.dims
    return Mat([c, r], [m.data[i * r + j] for j in range(r) for i in range(c)], m.cls)


# ---------------------------------------------------------------- figures

def png(w, h, rgb=(40, 90, 200)):
    raw = b"".join(b"\0" + bytes(rgb) * w for _ in range(h))
    def chunk(t, d):
        c = struct.pack(">I", len(d)) + t + d
        return c + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw, 1)) + chunk(b"IEND", b"")


class Figure:
    def __init__(self, number):
        self.number = number
        self.name = ""
        self.title = ""
        self.version = 0
        self.lim = [0.0, 1.0, -1.0, 1.0]
        self.home = None
        self.blit = None  # (its picture's name, once exported)
        self.folder = None
        self.read_in = 0
        self.series = []  # (what plot drew: each line's name, x and y)


# ---------------------------------------------------------------- MAT-files (what 'value' writes)

def mat_element(kind, data):
    pad = (8 - len(data) % 8) % 8
    return struct.pack("<II", kind, len(data)) + data + b"\0" * pad


def mat_matrix(name, v):
    if isinstance(v, Struct):
        fields = list(v.keys())
        body = mat_element(6, struct.pack("<II", 2, 0)) + mat_element(5, struct.pack("<ii", 1, 1)) + mat_element(1, name.encode())
        body += mat_element(5, struct.pack("<i", 32)) + mat_element(1, b"".join(f.encode().ljust(32, b"\0") for f in fields))
        for f in fields:
            body += mat_matrix("", v[f])
        return mat_element(14, body)
    if isinstance(v, str):
        body = mat_element(6, struct.pack("<II", 4, 0)) + mat_element(5, struct.pack("<ii", 1, len(v))) + mat_element(1, name.encode())
        return mat_element(14, body + mat_element(4, b"".join(struct.pack("<H", ord(c)) for c in v)))
    m = as_mat(v)
    dims = b"".join(struct.pack("<i", d) for d in m.dims)
    body = mat_element(6, struct.pack("<II", 6, 0)) + mat_element(5, dims) + mat_element(1, name.encode())
    return mat_element(14, body + mat_element(9, b"".join(struct.pack("<d", x) for x in m.data)))


def write_mat(path, name, v):
    head = b"MATLAB 5.0 MAT-file, written by blit's stand-in".ljust(116) + b"\0" * 8 + struct.pack("<H", 0x0100) + b"IM"
    with open(path, "wb") as f:
        f.write(head + mat_matrix(name, v))


# ---------------------------------------------------------------- the interpreter

class Frame:
    def __init__(self, name, file, ws=None):
        self.name = name
        self.file = file
        self.line = 0
        self.ws = ws if ws is not None else {}


PLOTS = ("plot", "step", "bode", "pzmap", "freqz", "pspectrum", "bar", "scatter", "surf", "imagesc", "histogram", "semilogy", "loglog")


class Matlab:
    def __init__(self, folder):
        self.clusters, self.pool, self.ended = {}, [], {}  # (parallel's)
        self.folder = folder
        self.base = Frame("base", "")
        self.stack = [self.base]  # (the innermost last)
        self.cur = 0  # (dbup/dbdown: which frame, counted from the innermost)
        self.breaks = {}  # (file, line) -> condition
        self.hits = {}  # blit_session('hit', KEY, N)'s counts, by KEY
        self.stop = set()  # "error", "warning", "naninf"
        self.step = None  # (mode, depth) after dbstep
        self.figs = []
        self.current = None
        self.start_path = ["/MATLAB/toolbox/matlab/general", "/MATLAB/toolbox/matlab/graphics"]
        self.path = list(self.start_path)
        self.rand = 12345
        self.run = None  # (a run's job, while it runs)
        self.printed = ""
        self.mexes = {}  # (the MEX files loaded: path -> the library)

    # -- the frame commands run in
    def frame(self):
        return self.stack[len(self.stack) - 1 - self.cur]

    def lookup(self, name):
        f = self.frame()
        if name in f.ws:
            return f.ws[name]
        raise MatlabError("Unrecognized function or variable '%s'." % name)

    def find_file(self, name):
        for d in [os.path.join(self.folder, "cell"), os.getcwd()] + [p for p in self.path if os.path.isdir(p)]:
            p = os.path.join(d, name + ".m")
            if os.path.isfile(p):
                return os.path.realpath(p)
        return None

    # -- figures
    def fig(self, create=True):
        if self.current is None or self.current not in self.figs:
            if not create:
                return None
            self.current = Figure(max([f.number for f in self.figs] + [0]) + 1)
            self.figs.append(self.current)
        return self.current

    def drawn(self, title=None):
        f = self.fig()
        f.version += 1
        if title is not None:
            f.title = title

    def sigs(self):
        return {id(f): (f.version, tuple(f.lim)) for f in self.figs}

    def draw_live(self):
        """What blit's timer shows of the figures a program is drawing."""
        if not getattr(self, "drawing", None):
            return
        ask, seen = self.drawing
        for f in list(self.figs):
            if seen.get(id(f)) != self.sigs()[id(f)]:
                out("\x01L%s %s\n" % (ask, self.export(f)))
        self.drawing[1] = self.sigs()

    def export(self, f):
        folder = os.environ.get("BLIT_PLOTS", "")
        if not folder or not os.path.isdir(folder):
            folder = os.path.join(self.folder, "figures")
            os.makedirs(folder, exist_ok=True)
        w, h = 800, 600
        try:
            said = open(os.path.join(folder, "size")).read().split()
            w, h = int(float(said[0])), int(float(said[1]))
        except (OSError, IndexError, ValueError):
            pass
        if f.blit is None or f.folder != folder:
            f.blit = "%d-%d-%d" % (int(time.time() * 1000), os.getpid(), f.number)
            f.folder = folder
            f.read_in = 0
        if f.home is None:
            f.home = list(f.lim)
        with open(os.path.join(folder, f.blit + ".axes"), "w") as o:
            o.write("0 %g %g %g %g %.17g %.17g %.17g %.17g linear linear\n" % (w * 0.13, h * 0.11, w * 0.9, h * 0.89, f.lim[0], f.lim[1], f.lim[2], f.lim[3]))
        # (what each axes draws, as blit_session.m writes it: NAME.data)
        with open(os.path.join(folder, f.blit + ".data"), "w") as o:
            for label, xs, ys in f.series:
                o.write("0\t%s\t%s\t%s\n" % (label, ",".join("%.17g" % v for v in xs), ",".join("%.17g" % v for v in ys)))
        with open(os.path.join(folder, f.blit + ".title"), "w") as o:
            o.write(f.name or f.title or "Figure %d" % f.number)
        part = os.path.join(folder, "matlab-part")
        os.makedirs(part, exist_ok=True)
        tmp = os.path.join(part, f.blit + ".png")
        with open(tmp, "wb") as o:
            o.write(png(max(1, w), max(1, h), (40 + 10 * f.version % 200, 90, 200)))
        final = os.path.join(folder, f.blit + ".png")
        os.replace(tmp, final)
        return final

    # -- calls
    def call_or_index(self, name, args):
        f = self.frame()
        if name in f.ws:
            v = f.ws[name]
            if args is None:
                return v
            if isinstance(v, Struct) and len(args) == 1:
                return v
            return index(v, args)
        return self.call(name, args or [])

    def call(self, name, a, nargout=1):
        n = lambda k: as_mat(a[k]).value()
        if name in ("pi",):
            return Mat.scalar(math.pi)
        if name in ("NaN", "nan"):
            return Mat.scalar(math.nan)
        if name in ("Inf", "inf"):
            return Mat.scalar(math.inf)
        if name == "true":
            return Mat.scalar(1.0, "logical")
        if name == "false":
            return Mat.scalar(0.0, "logical")
        if name in ("zeros", "ones", "rand"):
            dims = [int(n(k)) for k in range(len(a))] or [1]
            if len(dims) == 1:
                dims = [dims[0], dims[0]]
            count = 1
            for d in dims:
                count *= d
            if name == "rand":
                vals = []
                for _ in range(count):
                    self.rand = (self.rand * 1103515245 + 12345) % 2147483648
                    vals.append(round(self.rand / 2147483648.0, 4))
                return Mat(dims, vals)
            return Mat(dims, [0.0 if name == "zeros" else 1.0] * count)
        if name == "linspace":
            lo, hi, k = n(0), n(1), int(n(2)) if len(a) > 2 else 100
            return Mat([1, k], [lo + (hi - lo) * i / (k - 1) for i in range(k)])
        if name in ("sin", "cos", "sqrt", "abs", "exp", "log", "round", "floor"):
            fn = {"sin": math.sin, "cos": math.cos, "sqrt": lambda x: math.sqrt(x) if x >= 0 else math.nan, "abs": abs, "exp": math.exp,
                  "log": lambda x: math.log(x) if x > 0 else (-math.inf if x == 0 else math.nan), "round": round, "floor": math.floor}[name]
            m = as_mat(a[0])
            return Mat(m.dims, [float(fn(x)) for x in m.data])
        if name in ("sum", "max", "min", "mean", "numel", "length", "prod"):
            m = as_mat(a[0])
            d = m.data
            if name == "numel":
                return Mat.scalar(float(m.numel()))
            if name == "length":
                return Mat.scalar(float(max(m.dims) if m.numel() else 0))
            if name == "sum":
                return Mat.scalar(float(sum(d)))
            if name == "prod":
                p = 1.0
                for x in d:
                    p *= x
                return Mat.scalar(p)
            if name == "mean":
                return Mat.scalar(sum(d) / len(d) if d else math.nan)
            return Mat.scalar(max(d) if name == "max" else min(d))
        if name == "size":
            return Mat([1, len(dims_of(a[0]))], [float(x) for x in dims_of(a[0])])
        if name in ("int32", "int16", "uint8", "single", "double", "logical"):
            m = as_mat(a[0])
            return Mat(m.dims, [float(int(x)) if name.startswith(("int", "uint")) else x for x in m.data], name)
        if name in ("num2str", "string", "char"):
            return to_str(a[0])
        if name == "sprintf":
            return self.format(a)
        if name == "struct":
            s = Struct()
            for k in range(0, len(a) - 1, 2):
                s[to_str(a[k])] = a[k + 1]
            return s
        if name == "cell":
            dims = [int(n(k)) for k in range(len(a))]
            if len(dims) == 1:
                dims = [dims[0], dims[0]]
            return Cell(dims, [Mat([0, 0], [])] * (dims[0] * dims[1]))
        if name == "isfield":
            return Mat.scalar(1.0 if isinstance(a[0], Struct) and to_str(a[1]) in a[0] else 0.0, "logical")
        if name == "tf":
            return Obj("tf", {"Numerator": a[0], "Denominator": a[1] if len(a) > 1 else Mat.scalar(1.0)})
        if name == "disp":
            v = a[0]
            out(to_str(v) + "\n" if isinstance(v, str) or as_mat(v).is_scalar() else display("x", v).split("\n\n", 1)[1])
            return None
        if name == "fprintf":
            out(self.format(a))
            return None
        if name == "error":
            raise MatlabError(self.format(a) if len(a) > 1 else to_str(a[0]))
        if name == "warning":
            if a and to_str(a[0]) in ("off", "on"):
                return None
            msg = self.format(a[1:]) if len(a) > 1 and re.match(r"^\w+:\w+", to_str(a[0])) else self.format(a)
            out("[\bWarning: %s]\b \n" % msg)  # (as the real one marks what it colours)
            if "warning" in self.stop:
                out("> In %s (line %d)\n" % (self.frame().name, self.frame().line))
                self.stopped()
            return None
        if name == "pause":
            log("pausing")
            end = time.time() + (n(0) if a else 0)
            self.draw_live()
            while time.time() < end:
                time.sleep(0.02)
            return None
        if name == "figure":
            f = Figure(max([x.number for x in self.figs] + [0]) + 1)
            self.figs.append(f)
            self.current = f
            for k in range(0, len(a) - 1, 2):
                if to_str(a[k]) == "Name":
                    f.name = to_str(a[k + 1])
            return None
        if name in PLOTS:
            self.drawn()
            if name == "plot" and len(a) >= 2:
                x, y = as_mat(a[0]).data, as_mat(a[1]).data
                if x and y:
                    self.fig().lim = [min(x), max(x), min(y), max(y)] if min(x) < max(x) and min(y) < max(y) else self.fig().lim
                    self.fig().series.append(("Line %d" % (len(self.fig().series) + 1), list(x), list(y)))
            return None
        if name == "title":
            self.drawn(to_str(a[0]))
            return None
        if name == "drawnow":
            self.draw_live()
            return None
        if name in ("xlabel", "ylabel", "hold", "grid", "legend", "axis", "format", "clc", "rng"):
            if name == "axis" and a and isinstance(a[0], Mat) and a[0].numel() == 4:
                self.fig().lim = list(a[0].data)
                self.drawn()
            return None
        if name == "close":
            if a and to_str(a[0]) == "all":
                self.figs = []
            elif self.current in self.figs:
                self.figs.remove(self.current)
            self.current = self.figs[-1] if self.figs else None
            return None
        if name == "clear":
            ws = self.frame().ws
            for k in [to_str(x) for x in a] or list(ws):
                ws.pop(k, None)
            return None
        if name == "addpath":
            for p in a:
                p = to_str(p)
                if p in self.path:
                    self.path.remove(p)
                self.path.insert(0, p)
            return None
        if name == "rmpath":
            p = to_str(a[0])
            if p not in self.path:
                out("Warning: \"%s\" not found in path.\n" % p)
            else:
                self.path.remove(p)
            return None
        if name == "path":
            return ":".join(self.path)
        if name == "cd":
            if a:
                os.chdir(to_str(a[0]))
            return os.getcwd() if not a else None
        if name == "pwd":
            return os.getcwd()
        if name == "isfile":
            return Mat.scalar(1.0 if os.path.isfile(to_str(a[0])) else 0.0, "logical")
        if name == "exist":
            return Mat.scalar(1.0 if to_str(a[0]) in self.frame().ws else 0.0)
        if name == "run":
            p = to_str(a[0])
            self.run_file(p if os.path.isabs(p) else os.path.join(os.getcwd(), p), [], script=True)
            return None
        if name == "who":
            return Cell([len(self.frame().ws), 1], list(self.frame().ws))
        if name == "whos":
            for k, v in self.frame().ws.items():
                out("  %-10s %-10s %s\n" % (k, size_text(v), class_of(v)))
            return None
        if name in ("dbstop", "dbclear"):
            self.db(name, [to_str(x) for x in a])
            return None
        if name == "blit_session" and a and to_str(a[0]) == "hit":  # (a breakpoint's hit count: true from the Nth time on)
            key = to_str(a[1])
            self.hits[key] = self.hits.get(key, 0) + 1
            return Mat.scalar(1.0 if self.hits[key] >= as_mat(a[2]).value() else 0.0, "logical")
        if name == "blit_session" and a and to_str(a[0]) == "log":  # (a logpoint: its message, each {expression}'s value, and no stop)
            out(re.sub(r"\{([^{}]*)\}", lambda m: glance(self.eval_expr(m.group(1))), to_str(a[1])) + "\n")
            return Mat.scalar(0.0, "logical")
        f = self.find_file(name)
        if f:
            return self.run_file(f, a)
        for d in [os.getcwd()] + [p for p in self.path if os.path.isdir(p)]:
            mexf = os.path.join(d, name + ".mexa64")
            if os.path.isfile(mexf):
                # (a MEX file: loaded into this process, as MATLAB does, its mexFunction called with no arguments)
                import ctypes
                lib = self.mexes.get(mexf) or ctypes.CDLL(mexf)
                self.mexes[mexf] = lib
                lib.mexFunction(0, None, 0, None)
                return None
        raise MatlabError("Unrecognized function or variable '%s'." % name)

    def mex(self, args):
        """mex [-g] [-outdir DIR] FILE: built by cc, against tests/matlab/mex's
        mex.h, as NAME.mexa64 (MATLAB's own is cached in this process until
        `clear mex`)."""
        words = re.findall(r"'((?:[^']|'')*)'|(\S+)", args)
        words = [q.replace("''", "'") if q else w for q, w in words]
        outdir, files, debug = os.getcwd(), [], False
        k = 0
        while k < len(words):
            if words[k] == "-outdir":
                outdir = words[k + 1]
                k += 2
                continue
            if words[k] == "-g":
                debug = True
            elif not words[k].startswith("-"):
                files.append(words[k])
            k += 1
        log("mex %s%s -> %s" % ("-g " if debug else "", " ".join(files), outdir))
        inc = os.path.join(os.path.dirname(os.path.abspath(__file__)), "matlab", "mex")
        for f in files:
            name = os.path.splitext(os.path.basename(f))[0]
            target = os.path.join(outdir, name + ".mexa64")
            r = subprocess.run(["cc", "-shared", "-fPIC", "-O0"] + (["-g"] if debug else []) + ["-I", inc, f, "-o", target], capture_output=True, text=True)
            if r.returncode != 0:
                out(r.stderr)
                raise MatlabError("Error using mex\n%s" % r.stderr.strip())
            out("Building with 'gcc'.\nMEX completed successfully.\n")

    def format(self, a):
        fmt = to_str(a[0]).replace("\\n", "\n").replace("\\t", "\t")
        vals = []
        for v in a[1:]:
            vals += [v] if isinstance(v, str) else as_mat(v).data
        out_s, k = "", 0
        i = 0
        while i < len(fmt):
            if fmt[i] == "%" and i + 1 < len(fmt):
                m = re.match(r"%[-+ 0#]*\d*(?:\.\d+)?([dfgsieu])", fmt[i:])
                if m:
                    v = vals[k] if k < len(vals) else ""
                    k += 1
                    spec = m.group(0)
                    if m.group(1) in "diu":
                        spec = spec[:-1] + "d"
                        v = int(v) if not isinstance(v, str) else v
                    out_s += spec % v if not isinstance(v, str) or spec.endswith("s") else v
                    i += len(m.group(0))
                    continue
            out_s += fmt[i]
            i += 1
        return out_s

    def db(self, name, words):
        if words and words[0] == "if":
            (self.stop.add if name == "dbstop" else self.stop.discard)(words[1])
            return
        if name == "dbclear" and (not words or words[0] == "all"):
            self.breaks.clear()
            return
        # dbstop in FILE at N [if COND]; dbclear in FILE
        args = dict(zip(words[::2], words[1::2]))
        f = args.get("in", "")
        p = f if os.path.isabs(f) else self.find_file(os.path.splitext(f)[0]) or f
        p = os.path.realpath(p) if os.path.exists(p) else p
        if name == "dbclear":
            for k in [k for k in self.breaks if k[0] == p]:
                del self.breaks[k]
            return
        self.breaks[(p, int(args.get("at", "1")))] = args.get("if", "")

    # -- running code
    def run_file(self, path, args, script=None):
        text = open(path).read()
        lines = text.split("\n")
        name = os.path.splitext(os.path.basename(path))[0]
        first = next((l for l in lines if l.strip() and not l.strip().startswith("%")), "")
        if first.startswith("function") and not script:
            m = re.match(r"function\s+(?:(?:\[([^\]]*)\]|(\w+))\s*=\s*)?(\w+)\s*(?:\(([^)]*)\))?", first.strip())
            outs = [o.strip() for o in (m.group(1) or m.group(2) or "").replace(",", " ").split()]
            params = [p.strip() for p in (m.group(4) or "").split(",") if p.strip()]
            frame = Frame(name, path)
            for p, v in zip(params, args):
                frame.ws[p] = v
            start = lines.index(next(l for l in lines if l.strip().startswith("function"))) + 1
            body = list(enumerate(lines))[start:]
            # (to its end: the last "end" at the left edge)
            stop = len(lines)
            for i in range(len(lines) - 1, start - 1, -1):
                if lines[i].strip() == "end":
                    stop = i
                    break
            self.stack.append(frame)
            try:
                self.block([(i + 1, l) for i, l in body if i < stop], frame)
            finally:
                self.stack.pop()
                self.cur = 0
            if outs:
                if outs[0] not in frame.ws:
                    raise MatlabError("Output argument \"%s\" (and possibly others) not assigned a value in the execution with \"%s\" function." % (outs[0], name))
                return frame.ws[outs[0]]
            return None
        # (a script: in the caller's workspace, its lines its own frame's for the debugger)
        frame = Frame(name, path, self.frame().ws)
        self.stack.append(frame)
        try:
            self.block([(i + 1, l) for i, l in enumerate(lines)], frame)
        finally:
            self.stack.pop()
            self.cur = 0
        return None

    def block(self, numbered, frame):
        """Statements of (line, text), if/for/while blocks among them."""
        # (if c, x, end on one line: its parts one after another, as lines)
        spread = []
        for ln, text in numbered:
            parts = split_statements(strip_comment(text))
            if len(parts) > 1 and any(p[0].split()[0] in ("if", "for", "while", "else", "elseif", "end") for p in parts):
                spread += [(ln, p + (";" if quiet else "")) for p, quiet in parts]
            else:
                spread.append((ln, text))
        numbered = spread
        i = 0
        while i < len(numbered):
            ln, text = numbered[i]
            s = strip_comment(text).strip()
            if not s:
                i += 1
                continue
            word = s.split()[0].rstrip(";,")
            if word in ("if", "for", "while"):
                depth, j = 0, i
                parts = []  # (kind, cond, lines)
                cur = [(word, s[len(word):].strip(), [])]
                j = i + 1
                while j < len(numbered):
                    t = strip_comment(numbered[j][1]).strip()
                    w = t.split()[0].rstrip(";,") if t else ""
                    if w in ("if", "for", "while", "switch", "try"):
                        depth += 1
                    if w == "end" and depth == 0:
                        break
                    if w == "end":
                        depth -= 1
                    if depth == 0 and word == "if" and w in ("elseif", "else"):
                        cur.append((w, t[len(w):].strip(), []))
                    else:
                        cur[-1][2].append(numbered[j])
                    j += 1
                self.at(frame, ln)
                if word == "if":
                    for kind, cond, body in cur:
                        if kind == "else" or truth(self.eval_expr(cond.rstrip(",;"))):
                            self.block(body, frame)
                            break
                elif word == "for":
                    m = re.match(r"(\w+)\s*=\s*(.*)", cur[0][1].rstrip(",;"))
                    vals = as_mat(self.eval_expr(m.group(2)))
                    for x in vals.data:
                        frame.ws[m.group(1)] = Mat.scalar(x)
                        self.block(cur[0][2], frame)
                else:
                    while truth(self.eval_expr(cur[0][1].rstrip(",;"))):
                        self.block(cur[0][2], frame)
                        self.at(frame, ln)
                i = j + 1
                continue
            self.at(frame, ln)
            try:
                self.statement(s, frame)
            except MatlabError as e:
                if e.where is None:
                    e.where = (frame.name, ln)
                if frame.file and not any(f is frame for f in e.through):
                    e.through.append(frame)
                    e.stack.append((frame.name, ln, frame.file, text.strip()))
                if "error" in self.stop and frame.file and not getattr(e, "stopped", False):
                    e.stopped = True
                    out("Error using %s (line %d)\n%s\n\n" % (frame.name, ln, e.message))
                    self.stopped()
                raise
            i += 1

    def at(self, frame, ln):
        """Line ln of frame's file is next: the debugger stops here if it is to."""
        frame.line = ln
        if not frame.file:
            return
        depth = len(self.stack)
        bp = self.breaks.get((frame.file, ln))
        stop = bp is not None and (bp == "" or truth(self.eval_expr(bp)))
        if self.step:
            mode, at_depth = self.step
            stop = stop or mode == "in" or (mode == "over" and depth <= at_depth) or (mode == "out" and depth < at_depth)
        if stop:
            self.step = None
            code = open(frame.file).read().split("\n")[ln - 1].strip()
            out("stopped in %s at line %d [%s]\n%d: %s\n" % (frame.name, ln, frame.file, ln, code) if OCTAVE else "%d   %s\n" % (ln, code))
            self.stopped()

    def stopped(self):
        """K>>: lines read until one goes on (dbstep, dbcont) or quits."""
        self.cur = 0
        while True:
            out("debug> " if OCTAVE else "K>> ")
            line = sys.stdin.readline()
            if not line:
                sys.exit(0)
            log("line " + line.rstrip("\n"))
            s = line.strip().rstrip(";")
            if s.startswith("dbstep"):
                w = s.split()
                mode = w[1] if len(w) > 1 else "over"
                self.step = (mode, len(self.stack))
                self.cur = 0
                return
            if s == "dbcont":
                self.cur = 0
                return
            if s in ("dbquit", "dbquit all"):
                self.cur = 0
                raise Quit()
            if s in ("dbup", "dbdown"):
                if s == "dbup" and self.cur + 1 < len(self.stack):
                    self.cur += 1
                    out("In workspace belonging to %s.\n" % self.frame().name)
                elif s == "dbdown" and self.cur > 0:
                    self.cur -= 1
                    out("In workspace belonging to %s.\n" % self.frame().name)
                else:
                    out("Already in the %s workspace.\n" % ("base" if s == "dbup" else "deepest"))
                continue
            self.line(line)

    def eval_expr(self, text):
        p = Parser(tokens(text), self)
        v = p.expr()
        if not p.done():
            raise MatlabError("Invalid expression. Check for missing or extra characters.")
        return v

    def statement(self, s, frame):
        for part in split_statements(s):
            text, quiet = part
            self.one(text, quiet, frame)

    def one(self, text, quiet, frame):
        ws = self.frame().ws
        m = re.match(r"^([A-Za-z_]\w*)((?:\.[A-Za-z_]\w*)*)\s*=(?!=)\s*(.*)$", text)
        if m:
            v = self.eval_expr(m.group(3))
            if v is None:
                raise MatlabError("Too many output arguments.")
            name, fields = m.group(1), [f for f in m.group(2).split(".") if f]
            if fields:
                s = ws.get(name)
                if not isinstance(s, Struct):
                    s = Struct()
                ws[name] = s
                for f in fields[:-1]:
                    s = s.setdefault(f, Struct())
                s[fields[-1]] = v
            else:
                ws[name] = v
            if "naninf" in self.stop and isinstance(v, Mat) and any(math.isnan(x) or math.isinf(x) for x in v.data):
                out("NaN/Inf breakpoint hit for %s on line %d.\n" % (self.frame().name, self.frame().line))
                self.stopped()
            if not quiet:
                out(display(name if not fields else name, ws[name]))
            return
        mx = re.match(r"^mex\s+(.*)$", text)
        if mx:
            return self.mex(mx.group(1))
        if text in ("clear mex", "clear functions", "clear all"):
            self.mexes = {}
            return
        # (command syntax: hold on, close all, format long)
        cm = re.match(r"^([A-Za-z_]\w*)\s+([A-Za-z_][\w.-]*(?:\s+[\w.-]+)*)$", text)
        if cm and cm.group(1) not in ws and cm.group(1) not in ("dbstop", "dbclear"):
            self.call(cm.group(1), cm.group(2).split())
            return
        if cm and cm.group(1) in ("dbstop", "dbclear"):
            self.db(cm.group(1), cm.group(2).split())
            return
        v = self.eval_expr(text)
        if v is not None:
            ws["ans"] = v
            if not quiet:
                out(display("ans", v))

    def run_code(self, code):
        """Code run where the prompt is (at K>>: in the frame chosen)."""
        lines = code.split("\n")
        frame = self.frame()
        for i, l in enumerate(lines):
            pass
        # (its lines: a block, without a file, so that the debugger stops in it nowhere)
        anon = Frame(frame.name, "", frame.ws)
        self.block_anon([(i + 1, l) for i, l in enumerate(lines)], anon)

    def block_anon(self, numbered, frame):
        # (statements run in the frame chosen, its line where it was)
        self.block(numbered, frame)

    def line(self, line):
        """A line read at the prompt."""
        s = line.strip()
        m = re.match(r"^blit_run_ = blit_session\('run', '((?:[^']|'')*)'\);", s)
        if m:
            return self.do_run(m.group(1).replace("''", "'"))
        if s.startswith("blit_session('interrupted')"):
            return self.ran(130)
        m = re.match(r"^(try, )?eval\(blit_session\('eval', '([^']*)'\)\);", s)
        if m:
            return self.do_eval(m.group(2), bool(m.group(1)))
        m = re.match(r"^blit_session\('ask', (.*)\);?$", s)
        if m:
            return self.do_ask(quoted_args(m.group(1)))
        m = re.match(r"^blit_session\('(dbstop|dbclear)', (.*)\);?$", s)
        if m:  # (Octave's: a file is named by its function)
            a = quoted_args(m.group(2))
            f = os.path.realpath(a[0])
            if m.group(1) == "dbclear":
                self.breaks = {k: v for k, v in self.breaks.items() if k[0] != f}
            else:
                self.breaks[(f, int(a[1]))] = a[2] if len(a) > 2 else ""
            return
        if s in ("exit", "quit"):
            sys.exit(0)
        try:
            self.run_code(s)
        except MatlabError as e:
            out("%s\n" % e.message)

    # -- runs of matlab -batch
    def do_run(self, job):
        lines = open(job).read().split("\n")
        os.remove(job)
        folder, plots, statement = lines[0], lines[1], "\n".join(lines[2:]).strip("\n")
        self.run = job[:-4]
        env = dict(os.environ, BLIT_PLOTS=plots, FAKE_MATLAB_KEPT="1")
        with open(self.run + ".out", "ab") as o:
            p = subprocess.Popen(["sh", SH, "-batch", statement], cwd=folder, env=env, stdout=o, stderr=subprocess.STDOUT)
            try:
                status = p.wait()
            except KeyboardInterrupt:
                p.kill()
                p.wait()
                raise
        self.ran(status)

    def ran(self, status):
        if not self.run:
            return
        run, self.run = self.run, None
        with open(run + ".part", "w") as o:
            o.write("%d\n" % status)
        os.replace(run + ".part", run + ".done")

    # -- blit's requests
    @staticmethod
    def checkcode(text):
        spec = importlib.util.spec_from_file_location("fake_mlint", os.path.join(os.path.dirname(os.path.abspath(__file__)), "fake-mlint.py"))
        sys.dont_write_bytecode = True
        mlint = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mlint)
        return mlint.check(text)

    def do_eval(self, ask, caught):
        file = os.path.join(self.folder, ask + ".m")
        before = self.sigs()
        out("\x01B%s\n" % ask)
        status = 0
        self.drawing = [ask, dict(before)]
        try:
            try:
                code = open(file).read()
            except OSError:
                raise MatlabError("Error using fileread\nCould not open file %s." % file)
            os.remove(file)
            if code.startswith("disp(checkcode('-text', ["):  # (blit's: a text's lines written out, its messages as fake-mlint.py says them)
                text = "".join(l[1:-8].replace("''", "'") + "\n" for l in code.split("\n")[1:-1])
                out(self.checkcode(text))
            else:
                self.cell_functions(code)
                self.run_code(code)
        except MatlabError as e:
            if not caught:
                where = "Error using %s (line %d)\n" % e.where if e.where and e.where[0] != "base" else ""
                out("%s%s\n" % (where, e.message))
                raise Quit()  # (stopped at it and quit, or not: MATLAB is back at >> either way)
            status = 1
            where = "Error using %s (line %d)\n" % e.where if e.where and e.where[0] != "base" else ""
            for name, line, file, _ in e.stack:
                out("\x01P%s %d %s|%s\n" % (ask, line, name, file))
            callers = "".join("\nError in %s (line %d)\n    %s\n" % (name, line, code) for name, line, _, code in e.stack[1:])
            out("\x01X%s\n%s%s\n%s" % (ask, where, e.message, callers))
        self.drawing = None
        now = self.sigs()
        for f in list(self.figs):
            if before.get(id(f)) != now.get(id(f)):
                out("\x01F%s %s\n" % (ask, self.export(f)))
        out("\x01E%s %d\n" % (ask, status))

    def cell_functions(self, code):
        """A note's cells' functions, each a file of the folder's until the next code."""
        folder = os.path.join(self.folder, "cell")
        for f in os.listdir(folder) if os.path.isdir(folder) else []:
            os.remove(os.path.join(folder, f))
        said = "".join(l[len("%blit-function "):] + "\n" for l in code.split("\n") if l.startswith("%blit-function "))
        for part in re.split(r"^%% ", said, flags=re.M)[1:]:
            os.makedirs(folder, exist_ok=True)
            name, text = part.split("\n", 1)
            with open(os.path.join(folder, name + ".m"), "w") as f:
                f.write(text)

    def do_ask(self, a):
        id, what, args = a[0], a[1], a[2:]
        out("\x01B%s\n" % id)
        answer = os.path.join(self.folder, id + ".json")
        status = 0
        try:
            result = self.ask(id, what, args)
            if result is not None:
                with open(answer, "w") as o:
                    json.dump(result, o)
        except MatlabError as e:
            status = 1
            out("\x01X%s\n%s\n" % (id, e.message))
        out("\x01E%s %d\n" % (id, status))

    def ask(self, id, what, args):
        ws = self.frame().ws
        if what == "vars":
            rows = []
            for k, v in ws.items():
                r = {"name": k, "size": size_text(v), "class": class_of(v), "min": "", "max": "", "mean": "", "value": glance(v)}
                if isinstance(v, Mat) and v.numel():
                    d = v.data
                    r.update({"min": "%g" % min(d), "max": "%g" % max(d), "mean": "%g" % (sum(d) / len(d))})
                rows.append(r)
            return rows
        if what == "complete":  # (a field's of a struct, else the workspace's names and the functions on the path)
            word = args[0].split(".")
            if len(word) > 1:
                v = ws.get(word[0])
                for k in word[1:-1]:
                    v = v[k]
                names = list(v) if isinstance(v, Struct) else []
            else:
                names = list(ws) + ["plot", "plotmatrix", "plotyy"]
                for d in [os.getcwd()] + self.path:
                    names += [f[:-2] for f in (os.listdir(d) if os.path.isdir(d) else []) if f.endswith(".m")]
            return sorted({n for n in names if n.startswith(word[-1])})
        if what == "copy":
            # (FILE, PATHS, NAMES: those of them there are; as JSON, for fake-matlab-live.py)
            have = {k: as_mat(ws[k]) for k in args[2:] if k in ws and isinstance(ws[k], (Mat, float, int))}
            with open(args[0], "w") as f:
                json.dump({k: {"dims": m.dims, "data": m.data, "cls": m.cls} for k, m in have.items()}, f)
            with open(args[1], "w") as f:
                f.write(":".join(self.path))
            return sorted(have)
        if what == "filters":  # (as blit_session.m's filter_of has them: matrices of sections, vectors, structs)
            say = lambda v: " ".join("%.17g" % x for x in v)
            rows = []
            for k, v in ws.items():
                r = None
                if isinstance(v, Struct) and "b" in v and "a" in v:
                    r = {"kind": "tf", "b": say(as_mat(v["b"]).data), "a": say(as_mat(v["a"]).data)}
                elif isinstance(v, Mat) and len(v.dims) == 2 and v.numel():
                    n, m = v.dims
                    if m == 6 and all(x == 1 for x in v.data[3 * n:4 * n]):
                        r = {"kind": "sos", "sos": say(v.data[c * n + i] for i in range(n) for c in range(6))}
                    elif 1 in v.dims:
                        r = {"kind": "row", "row": say(v.data)}
                if r:
                    rows.append(dict(r, name=k))
            return rows
        if what == "value":
            v = self.eval_expr(args[0])
            if len(args) > 1 and args[1]:
                v = index(v, [":" if p.strip() == ":" else self.eval_expr(p) for p in args[1].split(",")])
            folder = os.path.join(self.folder, "values", id)
            os.makedirs(folder, exist_ok=True)
            name = re.sub(r"\W", "_", args[0])
            path = os.path.join(folder, name + ".mat")
            write_mat(path, name, v)
            return {"path": path, "size": size_text(v), "class": class_of(v)}
        if what == "children":
            v = self.eval_expr(args[0])
            if isinstance(v, Struct):
                return [{"name": k, "expr": args[0] + "." + k, "class": class_of(x), "size": size_text(x), "value": glance(x), "kids": isinstance(x, (Struct, Cell))} for k, x in v.items()]
            if isinstance(v, Cell):
                return [{"name": "{%d}" % (k + 1), "expr": "%s{%d}" % (args[0], k + 1), "class": class_of(x), "size": size_text(x), "value": glance(x), "kids": False} for k, x in enumerate(v.data)]
            return []
        if what == "stack":
            frames = [{"name": f.name, "file": f.file, "line": f.line} for f in reversed(self.stack) if f.file]
            return {"frames": frames, "current": self.cur + 1}
        if what == "fixfloat":  # (each signal's times and values, fixed then floating, one double after another in FILE)
            try:
                with open(os.path.splitext(args[0])[0] + ".fixfloat.json") as f:
                    signals = json.load(f)
            except OSError:
                raise MatlabError("Unable to load block diagram '%s'" % os.path.splitext(os.path.basename(args[0]))[0])
            rows, numbers = [], []
            for s in signals:
                runs = [s.pop(k) for k in ("t", "fixed", "ft", "float")]
                rows.append(dict(s, at=len(numbers), n=len(runs[0]), fn=len(runs[2])))
                numbers += [x for r in runs for x in r]
            with open(args[1], "wb") as f:
                f.write(struct.pack("=%dd" % len(numbers), *numbers))
            return {"signals": rows}
        if what == "path":
            return {"path": self.path, "initial": self.start_path, "pwd": os.getcwd()}
        if what == "breaks":  # (the lines with a breakpoint in a file, as dbstatus has them)
            f = os.path.realpath(args[0]) if os.path.exists(args[0]) else args[0]
            return {"lines": sorted(l for (p, l) in self.breaks if p == f)}
        if what == "shadows":
            rows = []
            for d, _, files in os.walk(args[0]):
                for fn in sorted(files):
                    n = fn[:-2]
                    if fn.endswith(".m") and n in ("plot", "sum", "mean", "max", "min", "disp", "step", "table", "filter"):
                        rows.append({"name": n, "file": os.path.join(d, fn), "shadows": ["/MATLAB/toolbox/matlab/%s.m" % n]})
            return rows
        if what == "figures":
            for f in list(self.figs):
                if not f.blit:
                    continue
                path = os.path.join(f.folder, f.blit + ".in")
                if not os.path.isfile(path):
                    continue
                said = open(path).read().split("\n")
                gone = False
                for l in said[f.read_in:]:
                    w = l.split()
                    if w and w[0] == "lim" and len(w) == 6:
                        f.lim = [float(x) for x in w[2:]]
                    elif w and w[0] == "home" and f.home:
                        f.lim = list(f.home)
                    elif w and w[0] == "close":
                        self.figs.remove(f)
                        gone = True
                        break
                f.read_in = len(said) - 1 if said and said[-1] == "" else len(said)
                if not gone:
                    f.version += 1
                    self.export(f)
            return []
        if what == "export":
            f = next((x for x in self.figs if x.blit == args[0]), None) or (self.current if args[0] == "gcf" else None)
            if not f:
                raise MatlabError("That figure is not open in this MATLAB any more")
            w, h, dpi = int(args[3]), int(args[4]), int(args[5])
            with open(args[1], "wb") as o:
                if args[2] == "png":
                    o.write(png(w, h))
                elif args[2] == "svg":
                    o.write(('<svg xmlns="http://www.w3.org/2000/svg" width="%d" height="%d"/>\n' % (w, h)).encode())
                else:
                    o.write(("%%PDF-1.4\n%% %s %dx%d at %d dpi\n" % (f.name or f.title, w, h, dpi)).encode())
            return {"path": args[1]}
        if what == "publish":
            src, fmt, outdir = args
            os.makedirs(outdir, exist_ok=True)
            name = os.path.splitext(os.path.basename(src))[0]
            path = os.path.join(outdir, name + "." + fmt)
            html = "<html><body>" + "".join("<h2>%s</h2>" % l[3:].strip() for l in open(src).read().split("\n") if l.startswith("%% ")) + "</body></html>\n"
            with open(path, "w") as o:
                o.write(html if fmt == "html" else "%PDF-1.4\n" + html)
            return {"path": path}
        if what == "depends":
            # (the .m files of its folder whose names it mentions, and theirs; a toolbox for "fir1")
            src = args[0]
            seen, todo, prods = [src], [src], [{"name": "MATLAB", "version": "26.2", "certain": True}]
            while todo:
                f = todo.pop()
                text = open(f).read()
                if "fir1(" in text and len(prods) == 1:
                    prods.append({"name": "Signal Processing Toolbox", "version": "26.2", "certain": True})
                for fn in sorted(os.listdir(os.path.dirname(f))):
                    g = os.path.join(os.path.dirname(f), fn)
                    if fn.endswith(".m") and g not in seen and re.search(r"\b%s\s*\(" % re.escape(fn[:-2]), text):
                        seen.append(g)
                        todo.append(g)
            return {"files": seen, "products": prods}
        if what == "needs":
            # (each toolbox of $FAKE_MATLAB_HAS installed, "!" after one without a licence)
            has = [h for h in os.environ.get("FAKE_MATLAB_HAS", "").split(",") if h]
            pairs = dict(p.split("=") for p in args[1].split("|"))
            text = "".join(open(os.path.join(d, f)).read() for d, _, fs in os.walk(args[0]) for f in fs if f.endswith(".m"))
            prods = [{"name": "MATLAB", "version": "26.2", "certain": True}] + ([{"name": "Signal Processing Toolbox", "version": "", "certain": True}] if "butter(" in text else [])
            return {"products": prods, "installed": [{"name": "MATLAB", "version": "26.2"}] + [{"name": h.strip("!"), "version": "26.2"} for h in has],
                    "licensed": [{"name": n, "there": int(n == "MATLAB" or n in has)} for n in pairs], "inuse": ["matlab"], "error": ""}
        if what == "codegen":  # (its C as MATLAB Coder lays it out: the function's, and an example's)
            src, _, kind, out = args
            fn = os.path.basename(src)[:-2]
            os.makedirs(os.path.join(out, "examples"), exist_ok=True)
            for name, text in (("%s.c" % fn, "double %s(double x) { return x; }\n" % fn), ("%s.h" % fn, "double %s(double x);\n" % fn), ("%s_mex.c" % fn, ""), ("examples/main.c", "int main(void) { return 0; }\n")):
                with open(os.path.join(out, name), "w") as f:
                    f.write(text)
            return {"error": "", "messages": [], "files": ["%s.c" % fn, "%s.h" % fn], "report": ""}
        if what == "package":
            folder, name, version, ident, out, prj = args
            files = []
            for d, dirs, fs in os.walk(folder):
                dirs[:] = sorted(x for x in dirs if not x.startswith(".") and not (d == folder and x in ("release", "build")))
                files += [os.path.join(d, f) for f in sorted(fs) if not f.startswith(".")]
            os.makedirs(os.path.dirname(out), exist_ok=True)
            import zipfile
            with zipfile.ZipFile(out, "w") as z:
                z.writestr("metadata/identifier", ident)
                for f in files:
                    z.write(f, "fsroot/" + os.path.relpath(f, folder))
            return {"path": out, "name": name, "version": version, "files": files, "products": [{"name": "MATLAB", "version": "26.2", "certain": True}]}
        if what in ("parallel", "pool_start", "pool_stop", "batch", "job"):
            return self.parallel(id, what, args)
        raise MatlabError("blit_session: no such question: %s" % what)

    # Parallel Computing Toolbox, from the answers in $FAKE_MATLAB_PARALLEL
    # (tests/matlab/parallel; not set: a MATLAB without the toolbox). What
    # was asked of it since (a pool, jobs sent, cancelled, deleted) is kept
    # beside them, and the jobs running are over once $FAKE_MATLAB_JOBS_END
    # is there.

    def parallel(self, id, what, args):
        folder = os.environ.get("FAKE_MATLAB_PARALLEL")
        if not folder:
            if what != "parallel":
                raise MatlabError("'parpool' requires Parallel Computing Toolbox.")
            return {"missing": "Parallel Computing Toolbox", "unlicensed": False, "jobs": []}
        if not self.clusters:
            def answer(name):
                with open(os.path.join(folder, name)) as f:
                    return json.loads(f.read().replace("@P@", os.getcwd()))
            self.clusters = {"Processes": answer("local.json"), "Lab cluster": answer("cluster.json")}
            self.clusters["Lab cluster"]["pool"] = []
            self.ended = answer("local-ended.json")
        if what == "pool_start":
            if self.pool:
                raise MatlabError("Found an interactive session.\nYou cannot have multiple interactive sessions open simultaneously.")
            self.pool = dict(self.ended["pool"], profile=args[0], busy=False, waiting=0, calls=[], workers=int(args[1] or 2),
                             list=[{"host": "bench", "pid": os.getpid()} for _ in range(int(args[1] or 2))])
            return {}
        if what == "pool_stop":
            self.pool = []
            return {}
        cluster = self.clusters[{"parallel": args[0] or "Processes", "batch": args[2] if what == "batch" else "", "job": args[0]}[what]]
        jobs = cluster["jobs"]
        end = os.environ.get("FAKE_MATLAB_JOBS_END")
        if end and os.path.exists(end) and cluster["profile"] == "Processes":
            jobs[:] = [dict(self.ended["jobs"][2], id=j["id"], name=j["name"]) if j["state"] == "running" else j for j in jobs]
        if what == "parallel":
            known = [int(k) for k in args[1].split(",") if k]
            return dict(cluster, pool=self.pool, jobs=[{"id": j["id"], "known": True} if j["id"] in known else j for j in jobs])
        if what == "batch":
            log("batch %s" % " | ".join(args[1:]))
            now = int(time.time())
            jobs.append({"id": max(j["id"] for j in jobs) + 1, "name": args[1], "type": "independent", "state": "running", "user": "lab", "submitted": now, "started": now,
                         "finished": 0, "tasks": 1, "done": 0, "running": 1, "failed": 0, "failures": []})
            return {"id": jobs[-1]["id"]}
        job = next((j for j in jobs if j["id"] == int(args[1])), None)
        if not job:
            raise MatlabError("Batch job %s is not there any more" % args[1])
        log("job %s %s" % (args[1], args[2]))
        if args[2] == "log":
            return {"text": "Solving\n" + "".join("\nError using %s (line %d)\n%s\n" % (t["stack"][0]["name"], t["stack"][0]["line"], t["error"]) for t in job["failures"])}
        if args[2] == "results":
            values = os.path.join(self.folder, "values", id)
            os.makedirs(values, exist_ok=True)
            path = os.path.join(values, "job%s.mat" % args[1])
            write_mat(path, "out1", Mat([2, 2], [1.0, 3.0, 2.0, 4.0]))
            return {"path": path}
        if args[2] == "cancel":
            job.update(state="finished", finished=job["started"] + 5, done=1, running=0, failed=1,
                       failures=[{"id": 1, "error": "The job was cancelled by user \"lab\".", "host": "", "stack": []}])
        elif args[2] == "delete":
            jobs.remove(job)
        elif args[2] == "again":
            jobs.append(dict(job, id=max(j["id"] for j in jobs) + 1, state="running", finished=0, done=0, running=1, failed=0, failures=[]))
            return {"id": jobs[-1]["id"]}
        return {}


def strip_comment(text):
    out_s, q = "", None
    prev = ""
    for i, c in enumerate(text):
        if q:
            out_s += c
            if c == q:
                q = None
            continue
        if c == '"' or (c == "'" and not (prev and (prev.isalnum() or prev in ")]}_'."))):
            q = c
        elif c == "%":
            break
        out_s += c
        if c not in " \t":
            prev = c
    return out_s


def split_statements(s):
    """Its statements: ; ends one quietly, , one shown (not inside brackets or strings)."""
    parts, cur, depth, q, prev = [], "", 0, None, ""
    for c in s:
        if q:
            cur += c
            if c == q:
                q = None
            continue
        if c == '"' or (c == "'" and not (prev and (prev.isalnum() or prev in ")]}_'."))):
            q = c
        elif c in "([{":
            depth += 1
        elif c in ")]}":
            depth -= 1
        elif c in ";," and depth == 0:
            if cur.strip():
                parts.append((cur.strip(), c == ";"))
            cur = ""
            prev = ""
            continue
        cur += c
        if c not in " \t":
            prev = c
    if cur.strip():
        parts.append((cur.strip(), False))
    return parts


def quoted_args(text):
    return [a.replace("''", "'") for a in re.findall(r"'((?:[^']|'')*)'", text)]


SH = None
OCTAVE = bool(os.environ.get("FAKE_OCTAVE"))  # (tests/fake-octave.py)


def main():
    global SH
    # (FAKE_MATLAB_INT=ends: a Ctrl+C ends it, as one that crashes over it)
    signal.signal(signal.SIGINT, signal.SIG_DFL if os.environ.get("FAKE_MATLAB_INT") == "ends" else signal.default_int_handler)
    statement = sys.argv[1]
    SH = sys.argv[2]
    m = re.search(r"(?:^|; )blit_session\('start', '(.*)', *(\d+)\)", statement)  # (as MATLAB's blit_session.m reads it: a verb's ('done', 0) is not a start)
    folder = m.group(1).replace("''", "'")
    # (A start that takes a while, as a real MATLAB's does: FAKE_MATLAB_HOLD
    # names a file the test makes once it has seen blit say "starting", so
    # that a loaded machine's slow blit does not find it ready already;
    # FAKE_MATLAB_START, seconds, where no test looks at the start itself.)
    hold = os.environ.get("FAKE_MATLAB_HOLD")
    if hold:
        end = time.time() + 120
        while not os.path.exists(hold) and time.time() < end:
            time.sleep(0.02)
    time.sleep(float(os.environ.get("FAKE_MATLAB_START", "0") or 0))
    with open(os.path.join(folder, "ready.part"), "w") as f:
        f.write("%d\n" % os.getpid())
    os.replace(os.path.join(folder, "ready.part"), os.path.join(folder, "ready"))
    matlab = Matlab(folder)
    while True:
        out(">> ")
        try:
            line = sys.stdin.readline()
        except KeyboardInterrupt:
            continue
        if not line:
            return
        log("line " + line.rstrip("\n"))
        try:
            matlab.line(line)
        except Quit:
            pass
        except KeyboardInterrupt:
            out("Operation terminated by user during %s\n\n" % matlab.frame().name)
        except MatlabError as e:
            out("%s\n" % e.message)
        matlab.stack = [matlab.base]
        matlab.cur = 0
        matlab.step = None


if __name__ == "__main__":
    main()

"""A stand-in for the MATLAB that blit's live values run in
(tests/fake-matlab.sh runs it for `matlab ... -r "addpath('FOLDER');
blit_live('start', 'FOLDER');"`, src/editor/matliverun.cpp): no MATLAB
runs. The small part of MATLAB's language that fake-matlab-session.py knows,
with the calls that blit puts into a copy of a file (matlive.cpp) answered as
blit_live.m (matlivehelper.cpp) answers them. The copy of the workspace is
the JSON that fake-matlab-session.py's 'copy' writes. `save NAME` writes a
file NAME, which the system is to refuse. $FAKE_MATLAB_LIVE_IGNORE: a
Ctrl+C is not heeded (as in a long call of a library's)."""

import importlib.util
import json
import os
import re
import signal
import sys
import time

spec = importlib.util.spec_from_file_location("session", os.path.join(os.path.dirname(os.path.abspath(__file__)), "fake-matlab-session.py"))
S = importlib.util.module_from_spec(spec)
sys.dont_write_bytecode = True
spec.loader.exec_module(S)
S.LOG = None  # (its log is a file: no such thing is written here)

LIMIT = 0.8


class Slow(S.MatlabError):
    pass


def said(v):
    """As blit_live.m says a value: short ones whole, else size, class and range."""
    if isinstance(v, str):
        return "'%s'" % v
    if isinstance(v, S.Struct):
        return "struct " + ", ".join(v)
    if isinstance(v, S.Cell):
        return S.size_text(v) + " cell"
    m = S.as_mat(v)
    num = lambda x: ("true" if x else "false") if m.cls == "logical" else "%.5g" % x
    if m.numel() == 0:
        return "[]"
    if m.numel() <= 8 and len(m.dims) == 2:
        rows = m.dims[0]
        t = "; ".join(" ".join(num(x) for x in m.data[r::rows]) for r in range(rows))
        return "[%s]" % t if m.numel() > 1 else t
    return "%s %s %s..%s" % (S.size_text(m), m.cls, num(min(m.data)), num(max(m.data)))


def blocks(line):
    """How many more blocks a line opens than it ends."""
    line = re.sub(r"'[^']*'", "", line)
    while re.search(r"\([^()]*\)", line):
        line = re.sub(r"\([^()]*\)", "", line)
    return len(re.findall(r"\b(?:for|while|if|switch|try)\b", line)) - len(re.findall(r"\bend\b", line))


class Live(S.Matlab):
    def __init__(self, folder):
        S.Matlab.__init__(self, folder)
        self.record, self.t0, self.count, self.total, self.local = None, None, {}, {}, {}

    def note(self, text):
        with open(self.record, "a", encoding="utf-8") as f:
            f.write(text + "\n")

    def call(self, name, a, nargout=1):
        if name == "blit_live":
            return self.live(a)
        if name == "exist":
            return S.Mat.scalar(1.0 if a[0] in self.frame().ws else 0.0)
        if name == "mod":
            return S.Mat.scalar(S.as_mat(a[0]).value() % S.as_mat(a[1]).value())
        if name == "save":
            try:
                open(a[0], "w").close()
            except OSError:
                raise S.MatlabError("Unable to write file %s: permission denied." % a[0])
            return None
        if name == "exit":
            sys.exit(0)
        if name in self.local:
            outs, params, body = self.local[name]
            frame = S.Frame(name, "")
            frame.ws.update(zip(params, a))
            self.stack.append(frame)
            try:
                self.block(body, frame)
            finally:
                self.stack.pop()
            return [frame.ws.get(o) for o in outs] if nargout < 0 else frame.ws.get(outs[0]) if outs else None
        return S.Matlab.call(self, name, a, nargout)

    def one(self, text, quiet, frame):
        ws = self.frame().ws
        m = re.match(r"^\[([\w,]+)\]=(\w+)\((.*)\)$", text)
        if m:
            args = [self.eval_expr(x) for x, _ in S.split_statements(m.group(3))]
            ws.update(zip(m.group(1).split(","), self.call(m.group(2), args, -1)))
            return
        if text.startswith("clear "):
            for n in [text[6:]] if text != "clear all" else list(ws):
                ws.pop(n, None)
            return
        S.Matlab.one(self, text, quiet, frame)

    def live(self, a):
        if isinstance(a[0], str):
            if a[0] == "more":
                for i in range(1, len(a) - 1, 2):
                    n = int(S.as_mat(a[i]).value())
                    self.total[n] = self.total.get(n, 0) + int(S.as_mat(a[i + 1]).value())
            return None
        n = int(S.as_mat(a[0]).value())
        if n < 0:
            self.note("a %d" % -n)
        else:
            self.count[n] = self.count.get(n, 0) + 1
            if self.count[n] <= 8:
                self.note("v %d %s" % (n, "\t".join("%s=%s" % (a[i], said(a[i + 1])) for i in range(1, len(a) - 1, 2))))
        if time.monotonic() - self.t0 > LIMIT:
            raise Slow("too slow")
        return None

    def run_copy(self, name, folder, record, cwd, above, variables, paths):
        self.record, self.count, self.total, self.local = record, {}, {}, {}
        os.chdir(cwd)
        frame = S.Frame(name, "")
        if variables and os.path.exists(variables):
            with open(variables) as f:
                for k, v in json.load(f).items():
                    frame.ws[k] = S.Mat(v["dims"], v["data"], v["cls"])
        with open(os.path.join(folder, name + ".m"), encoding="utf-8") as f:
            lines = f.read().split("\n")
        # (Its functions, each to the next or the "end" at the left edge.)
        body, into, depth = [], None, 0
        for i, l in enumerate(lines):
            m = re.match(r"^(?:blit_live\(-\d+\);)?function\s+(?:(?:\[([^\]]*)\]|(\w+))\s*=\s*)?(\w+)\s*(?:\(([^)]*)\))?;?(.*)$", l)
            if m:
                into, depth = [(i + 1, m.group(5))], 0
                self.local[m.group(3)] = ([o.strip() for o in (m.group(1) or m.group(2) or "").split(",") if o.strip()], [p.strip() for p in (m.group(4) or "").split(",") if p.strip()], into)
            elif into is not None and depth + blocks(l) < 0:
                into = None
            else:
                (body if into is None else into).append((i + 1, l))
                depth += blocks(l)
        S.out("\n\x01B %s\n" % name)
        self.t0 = time.monotonic()
        self.stack = [self.base, frame]
        try:
            if name in self.local:
                self.call(name, [])
            else:
                self.block(body, frame)
        except Slow as e:
            self.note("s %d" % (e.where or ("", 0))[1])
        except S.MatlabError as e:
            self.note("e %d %s" % ((e.where or ("", 0))[1], e.message))
        for n, k in self.total.items():
            if k > 8:
                self.note("m %d %d" % (n, k))
        self.note("d")
        S.out("\n\x01E %s\n" % name)


def main():
    signal.signal(signal.SIGINT, signal.SIG_IGN if os.environ.get("FAKE_MATLAB_LIVE_IGNORE") else signal.default_int_handler)
    folder = S.quoted_args(sys.argv[1])[0]
    if not os.path.isfile(os.path.join(folder, "blit_live.m")):
        sys.exit("no blit_live.m")
    with open(os.path.join(folder, "pid"), "w") as f:
        f.write("%d\n" % os.getpid())
    time.sleep(float(os.environ.get("FAKE_MATLAB_START", "0") or 0))
    S.out("\n\x01R \n")
    live = Live(folder)
    while True:
        try:
            line = sys.stdin.readline()
            if not line:
                return
            args = S.quoted_args(line)
            if args[0] == "run":
                live.run_copy(*args[1:])
            else:  # (stopped)
                S.out("\n\x01E %s\n" % args[1])
        except KeyboardInterrupt:
            S.out("Operation terminated by user\n")


if __name__ == "__main__":
    main()

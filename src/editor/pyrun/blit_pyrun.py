# blit's runner of a Python program (pyrun.hpp), started by the project's
# Python in place of the program: it runs the program as `python` would
# (a script, or -m MODULE), watches it, and when it ends (or is
# interrupted) writes what it saw as JSON for blit:
#
#   blit_pyrun.py lines|waits|objects OUT PROGRAM|-m MODULE [ARGS...]
#
# lines:   each line's time, by line_profiler, in the project's own files.
# waits:   what each thread waited for: the interpreter lock, another lock,
#          a core, a call; and which extension modules need that lock.
# objects: reference cycles the collector found, and what is still held
#          at the end, by what holds it.
#
# Python 3.8 and later, with the interpreter lock or built without it.
import builtins
import collections
import gc
import json
import os
import sys
import threading
import time
import types

MODE, OUT = sys.argv[1], sys.argv[2]
ROOT = os.path.realpath(os.environ.pop("BLIT_PYRUN_ROOT", "") or os.getcwd())
HERE = __file__


def mine(path):  # (a file of the project's: under its folder or the program's, not installed there)
    path = os.path.realpath(path)
    if not any(path.startswith(r.rstrip(os.sep) + os.sep) for r in (ROOT, PROGRAM_DIR)):
        return False
    return not any(part in path for part in (os.sep + "site-packages" + os.sep, os.sep + "dist-packages" + os.sep, os.sep + "lib" + os.sep + "python"))


# ---------------------------------------------------------------- the program

PROGRAM_DIR = ROOT


def load(to_code):
    """The program's __main__ module and its code, made by to_code(source, path)."""
    global PROGRAM_DIR
    args = sys.argv[3:]
    main = types.ModuleType("__main__")
    main.__dict__["__builtins__"] = builtins
    safe = getattr(sys.flags, "safe_path", False)
    if args and args[0] == "-m":
        import runpy

        if not safe:
            sys.path[0] = os.getcwd()
        sys.argv[:] = args[1:]
        try:
            _, spec, code = runpy._get_module_details(args[1])
        except ImportError as e:  # (runpy's own error is one)
            sys.exit("%s: %s" % (sys.executable, e))
        path = spec.origin
        if path and os.path.exists(path) and path.endswith(".py"):
            with open(path, "rb") as f:
                code = to_code(f.read(), path)
        sys.argv[0] = path
        main.__spec__, main.__package__, main.__loader__ = spec, spec.parent, spec.loader
    else:
        path = args[0]
        sys.argv[:] = args
        if not safe:
            sys.path[0] = os.path.dirname(os.path.realpath(path))
        try:
            with open(path, "rb") as f:
                source = f.read()
        except OSError as e:
            sys.exit("%s: can't open file %r: %s" % (sys.executable, path, e.strerror))
        PROGRAM_DIR = os.path.dirname(os.path.realpath(path))
        path = os.path.abspath(path)
        try:
            code = to_code(source, path)
        except SyntaxError:
            kind, e, _ = sys.exc_info()
            sys.excepthook(kind, e.with_traceback(None), None)
            sys.exit(1)
        import importlib.machinery

        main.__spec__, main.__package__ = None, None
        main.__loader__ = importlib.machinery.SourceFileLoader("__main__", path)
    main.__file__ = path
    if path:
        PROGRAM_DIR = os.path.dirname(os.path.realpath(path))
    return main, code


def run(main, code):
    """Runs it to its end, its threads' too; its exit status."""
    sys.modules["__main__"] = main
    status = 0
    try:
        exec(code, main.__dict__)
    except SystemExit as e:
        if e.code is None or isinstance(e.code, int):
            status = e.code or 0
        else:
            print(e.code, file=sys.stderr)
            status = 1
    except BaseException:
        kind, e, tb = sys.exc_info()
        tb = tb and tb.tb_next  # (without this runner's own frame)
        sys.excepthook(kind, e.with_traceback(tb), tb)
        status = 130 if kind is KeyboardInterrupt else 1
        del e, tb
    end = time.monotonic() + 2 if status == 130 else None  # (interrupted: its threads may never end)
    try:  # (what Python itself waits for before it ends)
        for t in waited_for():
            t.join(max(0, end - time.monotonic()) if end else None)
    except KeyboardInterrupt:
        status = status or 130
    return status


def waited_for():
    return [t for t in threading.enumerate() if t is not threading.current_thread() and not t.daemon]


def quiet():  # (Stop pressed again while it is written: let it finish)
    import signal

    try:
        signal.signal(signal.SIGINT, signal.SIG_IGN)
    except (ValueError, OSError):
        pass


def write(out):
    out["python"] = "%d.%d.%d" % sys.version_info[:3]
    tmp = OUT + ".part"
    with open(tmp, "w", encoding="utf-8", errors="replace") as f:
        json.dump(out, f, separators=(",", ":"))
    os.replace(tmp, OUT)


class Frames:
    """Places in the code, each written once: [name, file, line]."""

    def __init__(self):
        self.ids, self.list = {}, []

    def id(self, name, file, line):
        key = (name, file, line)
        i = self.ids.get(key)
        if i is None:
            i = self.ids[key] = len(self.list)
            self.list.append([name, "" if file.startswith("<") else os.path.abspath(file), line])
        return i


def code_name(code):
    return getattr(code, "co_qualname", code.co_name)


def plain(source, path):
    return compile(source, path, "exec", dont_inherit=True)


def gil_on():
    ask = getattr(sys, "_is_gil_enabled", None)
    return True if ask is None else ask()


def free_threaded():
    import sysconfig

    return bool(sysconfig.get_config_var("Py_GIL_DISABLED"))


# ---------------------------------------------------------------- each line's time


def lines():
    # (Its older way of tracing, which has each thread its own: through
    # sys.monitoring, the main thread's lines are lost once two threads that
    # overlapped have ended, as each puts back the callbacks it found.)
    chosen = "LINE_PROFILER_CORE" in os.environ
    os.environ.setdefault("LINE_PROFILER_CORE", "legacy")
    try:
        import line_profiler
    except ImportError:
        sys.stderr.write("blit: line_profiler is not installed in %s\n" % sys.executable)
        sys.exit(127)
    if not chosen:
        del os.environ["LINE_PROFILER_CORE"]  # (not the program's)
    import ast
    import importlib.machinery

    was_on = gil_on()
    prof = line_profiler.LineProfiler()
    builtins.__blit_lines__ = prof

    class Marked(ast.NodeTransformer):  # (every function as if @profile were its innermost decorator)
        def visit_FunctionDef(self, node):
            self.generic_visit(node)
            node.decorator_list.append(ast.copy_location(ast.Name("__blit_lines__", ast.Load()), node))
            return node

        visit_AsyncFunctionDef = visit_FunctionDef

    def marked(source, path):
        tree = Marked().visit(compile(source, path, "exec", ast.PyCF_ONLY_AST, dont_inherit=True))
        return compile(tree, path, "exec", dont_inherit=True)

    loader = importlib.machinery.SourceFileLoader
    as_ever = loader.get_code

    def get_code(self, fullname):  # (a module of the project's: compiled so, not taken from its __pycache__)
        path = self.get_filename(fullname)
        return marked(self.get_data(path), path) if mine(path) else as_ever(self, fullname)

    loader.get_code = get_code
    main, code = load(marked)
    # (The program's own top level too: a function of its code, never called,
    # that line_profiler takes and exec runs.)
    top = types.FunctionType(code, main.__dict__, "<module>")
    prof.add_function(top)
    prof.enable_by_count()
    try:
        status = run(main, top.__code__)
    finally:
        quiet()
        prof.disable_by_count()
    stats = prof.get_stats()
    out = {"blit_pyprof": 1, "tool": "line_profiler", "frames": [], "stacks": [], "note": "", "seconds": 0}
    frames = Frames()
    longest = 0
    for (file, _, name), timed in sorted(stats.timings.items()):
        whole = sum(t for _, _, t in timed) * stats.unit
        longest = max(longest, whole)
        for line, hits, t in timed:
            out["stacks"].append([[frames.id(name, file, line)], int(round(t * stats.unit * 1e9)), hits])
    out["frames"], out["seconds"] = frames.list, longest
    if gil_on() and not was_on:
        out["note"] = "line_profiler turned the interpreter lock on for this run, so its threads took turns"
    write(out)
    return status


# ---------------------------------------------------------------- what threads wait for


class Host:
    """What the system says of a thread of this process: the CPU time it has
    had, how long it stood in line for a core, and what it is blocked in.
    Read without letting go of the interpreter lock (ctypes.PyDLL), so that
    what is read is how things were while the sampler held it."""

    FUTEX = {"x86_64": 202, "i686": 240, "armv7l": 240, "ppc64le": 221, "s390x": 238}  # (98 elsewhere: Linux's common table)

    def __init__(self):
        self.exact = self.clock = False
        self.fds, self.gil = {}, None
        self.futex = None
        try:
            import ctypes

            self.c = ctypes
            self.lib = ctypes.PyDLL(None)
            self.buf = ctypes.create_string_buffer(256)
        except Exception:  # (a Python without ctypes)
            self.c = None
        if sys.platform.startswith("linux"):
            self.clock = True
            if self.c and not os.environ.get("BLIT_PYRUN_PLAIN"):
                import platform

                self.futex = self.FUTEX.get(platform.machine(), 98)
                self.lib.pread.argtypes = [self.c.c_int, self.c.c_void_p, self.c.c_size_t, self.c.c_int64]
                self.lib.pread.restype = self.c.c_ssize_t
                me = threading.get_native_id()
                self.exact = self.read(me, "syscall") is not None
                self.sched = self.read(me, "schedstat") is not None
        elif sys.platform == "darwin" and self.c:
            try:
                self.lib.pthread_mach_thread_np.argtypes = [self.c.c_void_p]
                self.lib.pthread_mach_thread_np.restype = self.c.c_uint32
                self.lib.thread_info.argtypes = [self.c.c_uint32, self.c.c_int, self.c.c_void_p, self.c.POINTER(self.c.c_uint32)]
                self.info = (self.c.c_int32 * 10)()
                self.clock = self.cpu(threading.get_ident(), threading.get_native_id()) is not None
            except AttributeError:
                self.clock = False

    def read(self, tid, name):
        fd = self.fds.get((tid, name))
        if fd is None:
            try:
                fd = os.open("/proc/self/task/%d/%s" % (tid, name), os.O_RDONLY | getattr(os, "O_CLOEXEC", 0))
            except OSError:
                fd = -1
            self.fds[(tid, name)] = fd
        if fd < 0:
            return None
        n = self.lib.pread(fd, self.buf, 255, 0)
        return self.buf.raw[:n].decode("ascii", "replace").split() if n > 0 else None

    def gone(self, tid):
        for key in [k for k in self.fds if k[0] == tid]:
            fd = self.fds.pop(key)
            if fd >= 0:
                os.close(fd)

    def cpu(self, ident, tid):
        """(ns on a core, ns in line for one), or None: the thread is gone."""
        if sys.platform == "darwin":
            count = self.c.c_uint32(10)
            port = self.lib.pthread_mach_thread_np(ident)
            if not port or self.lib.thread_info(port, 3, self.info, self.c.byref(count)):  # (THREAD_BASIC_INFO)
                return None
            i = self.info
            return ((i[0] + i[2]) * 1000000000 + (i[1] + i[3]) * 1000, 0)
        if self.exact and self.sched:
            said = self.read(tid, "schedstat")
            return (int(said[0]), int(said[1])) if said and len(said) > 1 else None
        try:
            return (time.clock_gettime_ns((~tid << 3) | 6), 0)  # (a thread's CPU clock, by its number)
        except OSError:
            return None

    def learn(self):
        """Where a thread waits when it waits for the interpreter lock: one
        that only wants it, looked at while this one keeps it."""
        self.gil = None
        if not self.exact or not gil_on():
            return
        import _thread

        tids, over = [], []

        def want():
            tids.append(threading.get_native_id())
            while not over:
                pass

        _thread.start_new_thread(want, ())
        while not tids:
            time.sleep(0.0005)
        seen = {}
        self.read(tids[0], "syscall")  # (its file opened, which lets go of the lock)
        for _ in range(20):
            time.sleep(0)
            self.lib.usleep(1000)  # (the lock kept: PyDLL)
            said = self.read(tids[0], "syscall")
            if said and len(said) > 1 and said[0].isdigit():
                at = (int(said[0]), int(said[1], 16))
                seen[at] = seen.get(at, 0) + 1
                if seen[at] >= 3:
                    self.gil = at
                    break
        over.append(1)
        self.gone(tids[0])

    def blocked(self, tid):
        """"gil", "lock", "call", or "" (running, or not known)."""
        said = self.read(tid, "syscall")
        if not said or not said[0].lstrip("-").isdigit():
            return ""
        nr = int(said[0])
        at = int(said[1], 16) if len(said) > 1 else 0
        if self.gil and nr == self.gil[0] and abs(at - self.gil[1]) < 256:  # (the lock's two conditions are side by side)
            return "gil"
        return "lock" if nr == self.futex else "call"


class Guess:
    """What a thread is blocked in by its code alone, where the system does
    not say (macOS): at a call, and with no CPU time to speak of, in it."""

    LOCKS = ("threading.py", "queue.py", "_base.py")

    def __init__(self):
        import dis
        import linecache

        self.names, self.line, self.codes = dis.opname, linecache.getline, {}

    def __call__(self, frame, busy):
        code = frame.f_code
        ops = self.codes.get(code)
        if ops is None:
            ops = self.codes[code] = code.co_code
        at = frame.f_lasti
        op = self.names[ops[at]] if 0 <= at < len(ops) else ""
        entering = op in ("BEFORE_WITH", "SETUP_WITH", "LOAD_SPECIAL")
        if not (entering or op.startswith("CALL") or op in ("PRECALL", "FOR_ITER", "SEND")) or busy:
            return "gil" if gil_on() else "core"
        if os.path.basename(code.co_filename) in self.LOCKS:
            return "lock"
        text = self.line(code.co_filename, frame.f_lineno)
        return "lock" if ".acquire(" in text or text.lstrip().startswith(("with ", "async with ")) or ".join(" in text else "call"


class Watch:
    """The sampler: a thread of its own that looks at the others. The
    interpreter lock can keep it from looking for longer than a thread runs,
    so each thread says itself when it begins and ends, and what it ran."""

    EVERY = 0.01

    def __init__(self):
        self.host, self.guess, self.frames = Host(), Guess(), Frames()
        # (Threads by their ident and their number together: an ident is
        # given to another thread once its own has ended.)
        self.last, self.threads, self.stacks, self.samples = {}, {}, {}, []
        self.here, self.news = {}, collections.deque()
        self.holders, self.over, self.done = {}, False, threading.Lock()
        self.known = gil_on()
        self.missed = 0
        self.done.acquire()

    def start(self):
        import _thread

        self.host.learn()
        self.t0 = time.monotonic_ns()
        me = threading.current_thread()
        cpu = self.host.cpu(me.ident, me.native_id) if self.host.clock else (0, 0)
        if cpu:
            self.last[(me.ident, me.native_id)] = (self.t0, cpu[0], cpu[1])
            self.thread((me.ident, me.native_id), me.name)
        self.say_ends()
        _thread.start_new_thread(self.loop, ())

    def say_ends(self):
        """Each thread that `threading` starts from now on said as it begins
        and as it ends, by itself."""
        inner, here = threading.Thread._bootstrap_inner, os.getpid()
        ran = time.thread_time_ns if self.host.clock else lambda: 0

        def said(thread):
            if self.over or os.getpid() != here:  # (nobody hears it: a forked copy has no sampler)
                return inner(thread)
            ident, tid = threading.get_ident(), threading.get_native_id()
            self.here[ident] = (thread, tid)
            self.news.append((True, (ident, tid), thread.name, time.monotonic_ns(), ran()))
            try:
                inner(thread)
            finally:
                self.news.append((False, (ident, tid), thread.name, time.monotonic_ns(), ran()))
                self.here.pop(ident, None)

        threading.Thread._bootstrap_inner = said

    def hear(self):
        """What the threads have said since the last look."""
        while self.news:
            begins, key, name, now, ran = self.news.popleft()
            if begins:
                self.last[key] = (now, ran, 0)
                self.thread(key, name)
                continue
            was = self.last.pop(key, None)
            if was:  # (since it was last looked at: what it waited for in that time, nobody saw)
                self.thread(key, name)["run"] += max(0, min(now - was[0], ran - was[1]))
            self.host.gone(key[1])

    def known_start(self, stack):
        """Whether `threading` started the thread of this stack, or this
        runner did (Host.learn's, as it ends)."""
        code = stack[-1][0]
        return code is threading.Thread._bootstrap.__code__ or code.co_filename == HERE

    @staticmethod
    def stack(frame):
        """Where a thread is, innermost first: each frame's code and line."""
        out = []
        while frame is not None:
            out.append((frame.f_code, frame.f_lineno or frame.f_code.co_firstlineno))
            frame = frame.f_back
        return out

    def thread(self, key, name):
        th = self.threads.setdefault(key, {"name": name, "run": 0, "core": 0, "gil": 0, "lock": 0, "call": 0})
        th["name"] = name
        return th

    def stop(self):
        self.over = True
        self.done.acquire()
        self.hear()
        self.seconds = (time.monotonic_ns() - self.t0) * 1e-9

    def loop(self):
        me, wait = threading.get_ident(), self.EVERY
        try:
            while not self.over:
                time.sleep(wait)
                if gil_on() != self.known:  # (an extension module turned it on)
                    self.known = gil_on()
                    self.host.learn()
                a = time.thread_time_ns()
                self.look(me, time.monotonic_ns())
                wait = max(self.EVERY, (time.thread_time_ns() - a) * 2e-8)  # (a twentieth of a core at most)
        finally:
            self.done.release()

    def look(self, me, now):
        host = self.host
        self.hear()
        named = {t.ident: (t, getattr(t, "native_id", None)) for t in list(threading._active.values())}
        named.update(self.here.copy())
        # First what each is blocked in, and its CPU time, all at one moment.
        # (Its stack before anything is read of the system, which lets the
        # interpreter lock go: the threads then run on, and a frame of theirs
        # that has returned says its last line and no caller.)
        seen, ran = [], (0, None)
        stacks, alive = [(ident, frame, self.stack(frame)) for ident, frame in sys._current_frames().items() if ident != me], set()
        for ident, frame, stack in stacks:
            t, tid = named.get(ident, (None, None))
            if tid is None:  # (one threading did not start: nothing to ask the system about; or one of its on the way in or out)
                self.missed += not self.known_start(stack)
                continue
            key = (ident, tid)
            alive.add(key)
            cpu = host.cpu(ident, tid) if host.clock else (0, 0)
            if cpu is None:
                continue
            was = self.last.get(key)
            self.last[key] = (now, cpu[0], cpu[1])
            if was is None:
                continue
            dt = now - was[0]
            ran_ns = max(0, min(dt, cpu[0] - was[1]))
            line = max(0, min(dt - ran_ns, cpu[1] - was[2]))
            rest = dt - ran_ns - line
            if rest < dt // 50:
                kind = ""
            elif host.exact:
                kind = host.blocked(tid) or ("gil" if self.known else "core")
            else:
                kind = self.guess(frame, ran_ns * 20 > dt)
            seen.append((key, t.name, stack, ran_ns, line, rest, kind))
            if ran_ns > ran[0]:
                ran = (ran_ns, stack)
        ending = {n[1] for n in self.news.copy()}
        for key in [k for k in self.last if k not in alive and k not in ending]:
            host.gone(key[1])
            del self.last[key]
        # Then where each was.
        waited = 0
        for thread, name, stack, ran_ns, line, rest, kind in seen:
            th = self.thread(thread, name)
            th["run"] += ran_ns
            th["core"] += line
            if not kind:
                continue
            th[kind] += rest
            if kind == "gil":
                waited += rest
            if kind not in ("gil", "lock"):
                continue
            ids = []
            for code, at in stack:
                if code.co_filename == HERE:
                    break
                if not code.co_filename.startswith("<frozen importlib"):  # (the import statement above says it)
                    ids.append(self.frames.id(code_name(code), code.co_filename, at))
            if not ids:
                continue
            ids.reverse()
            key = (thread, kind, tuple(ids))
            i = self.stacks.get(key)
            if i is None:
                i = self.stacks[key] = len(self.stacks)
            if len(self.samples) < 200000:
                self.samples.append((i, (now - self.t0) // 1000, rest))
        if waited and ran[1] is not None:
            code, at = next(((c, n) for c, n in ran[1] if c.co_filename != HERE and not c.co_filename.startswith("<frozen importlib")), (None, 0))
            if code is not None:
                k = self.frames.id(code_name(code), code.co_filename, at)
                self.holders[k] = self.holders.get(k, 0) + waited


class Extensions:
    """The extension modules loaded: which turned the interpreter lock on
    (a Python built without it does so for one that does not say it can do
    without), and what each says of itself."""

    def __init__(self):
        import _imp

        self.turned = {}
        for how in ("create_dynamic", "exec_dynamic"):
            setattr(_imp, how, self.watched(getattr(_imp, how)))

    def watched(self, real):
        def load(what, *rest):
            on = gil_on()
            made = real(what, *rest)
            if not on and gil_on():
                name = getattr(what, "name", None) or getattr(what, "__name__", "?")
                # (Where the project imports it, or else whoever does.)
                f, at = sys._getframe(1), None
                while f is not None and f.f_code.co_filename != HERE:
                    file = f.f_code.co_filename
                    if mine(file):
                        at = [os.path.abspath(file), f.f_lineno]
                        break
                    if at is None and "importlib" not in file:
                        at = [file, f.f_lineno]
                    f = f.f_back
                self.turned[name] = at or ["", 0]
            return made

        return load

    @staticmethod
    def says(module):
        """Whether it declares that it runs without the lock (its Py_mod_gil
        slot): None where it does not say in a way that can be read."""
        if sys.implementation.name != "cpython" or not (3, 13) <= sys.version_info < (3, 16):
            return None
        try:
            import ctypes

            get = ctypes.pythonapi.PyModule_GetDef
            get.argtypes, get.restype = [ctypes.py_object], ctypes.c_void_p
            made = get(module)
            if not made:
                return None
            word = ctypes.sizeof(ctypes.c_void_p)
            # (PyModuleDef: an object's head, 3 words of its base, then name, doc, size, methods, slots.)
            slots = ctypes.c_void_p.from_address(made + object.__basicsize__ + 7 * word).value
            for i in range(64 if slots else 0):
                slot = ctypes.c_int.from_address(slots + 2 * word * i).value
                if slot == 0:
                    break
                if slot == 4:  # (Py_mod_gil; 1: Py_MOD_GIL_NOT_USED)
                    return ctypes.c_void_p.from_address(slots + 2 * word * i + word).value == 1
        except Exception:
            pass
        return None

    def report(self):
        import importlib.machinery
        import sysconfig

        ends = tuple(importlib.machinery.EXTENSION_SUFFIXES)
        std = [os.path.realpath(p) + os.sep for p in {sysconfig.get_path("stdlib"), sysconfig.get_path("platstdlib")} if p]
        try:
            from importlib import metadata

            whose = metadata.packages_distributions()
        except Exception:  # (before Python 3.10)
            metadata, whose = None, {}
        out, versions = [], {}
        for name, m in sorted(sys.modules.items(), key=lambda k: str(k[0])):
            file = getattr(m, "__file__", None)
            if not isinstance(file, str) or not file.endswith(ends):
                continue
            real = os.path.realpath(file)
            if any(real.startswith(s) for s in std) and "-packages" + os.sep not in real:
                continue
            if name.startswith(("line_profiler",)) and MODE == "lines":
                continue
            package = (whose.get(name.split(".")[0]) or [name.split(".")[0]])[0]
            if package not in versions:
                try:
                    versions[package] = metadata.version(package)
                except Exception:
                    versions[package] = ""
            out.append({"name": name, "file": file, "package": package, "version": versions[package], "says": self.says(m), "abi3": ".abi3." in os.path.basename(file), "turned": self.turned.get(name)})
        return out


def waits():
    extensions, watch = Extensions(), Watch()
    main, code = load(plain)
    started = gil_on()
    watch.start()
    try:
        status = run(main, code)
    finally:
        quiet()
        watch.stop()
    order = {thread: i for i, thread in enumerate(watch.threads)}
    write({
        "blit_pyrun": "waits",
        "free": free_threaded(), "gil_start": started, "gil_end": gil_on(),
        "seconds": watch.seconds, "exact": bool(watch.host.exact and (watch.host.gil or not gil_on())), "clock": watch.host.clock,
        "switch_ms": sys.getswitchinterval() * 1000,
        "threads": [{k: v for k, v in t.items()} for t in watch.threads.values()],
        "frames": watch.frames.list,
        "stacks": [[order[thread], kind, list(stack)] for thread, kind, stack in watch.stacks],
        "samples": watch.samples,
        "holders": sorted(watch.holders.items(), key=lambda h: -h[1])[:40],
        "modules": extensions.report(),
        "missed": watch.missed > 0,
    })
    return status


# ---------------------------------------------------------------- cycles, and what is kept


def type_name(o):
    t = type(o)
    module = getattr(t, "__module__", "")
    return t.__qualname__ if module in ("builtins", "__main__") or not isinstance(module, str) else module + "." + t.__qualname__


def own_dict(o):
    """An object's own __dict__, where it has one made (never its class's word for one)."""
    try:
        d = object.__getattribute__(o, "__dict__")
    except Exception:
        return None
    return d if type(d) is dict else None


def size(o):
    try:
        return sys.getsizeof(o)
    except Exception:
        return 0


def key_text(k, of):
    if isinstance(k, (str, int, float, bool, bytes, type(None))) and of <= 32:
        r = repr(k)
        return "[%s]" % (r if len(r) <= 40 else r[:39] + "\u2026")
    return "[\u2026]"


def edge(o, kid, named=False):
    """How o holds kid, as Python would write it after o's name (named: o is
    a module's or an object's dict, however large)."""
    t = type(o)
    if t is dict:
        for k, v in o.items():
            if v is kid:
                return key_text(k, 0 if named else len(o))
        return " key"
    if t in (list, tuple) or t.__name__ == "deque":
        return "[\u2026]"
    if t in (set, frozenset):
        return " item"
    if t is types.CellType:
        return ""
    if t is types.FunctionType:
        if o.__closure__ is kid:
            return " closure"
        for name in ("__defaults__", "__kwdefaults__", "__dict__", "__globals__"):
            if getattr(o, name) is kid:
                return "." + name
        return "()"
    if t.__name__ == "_lru_cache_wrapper" and type(kid) is dict and own_dict(o) is not kid:
        return ".cache"
    if t is types.MethodType:
        return ".__self__" if o.__self__ is kid else ".__func__"
    if t is types.FrameType:
        for k, v in o.f_locals.items():
            if v is kid:
                return " local " + k
        return ".f_back" if o.f_back is kid else ""
    if t in (types.GeneratorType, types.CoroutineType, types.AsyncGeneratorType):
        return " frame"
    if isinstance(o, type):
        for k, v in list(vars(o).items()):
            if v is kid:
                return "." + k
        return ".__dict__" if type(kid) is dict else ""
    d = own_dict(o)
    if d is kid:
        return ".__dict__"
    for k, v in (d or {}).items():
        if v is kid:
            return ".%s" % (k,)
    for c in type(o).__mro__:
        for k, v in list(vars(c).items()):
            if type(v) is types.MemberDescriptorType:
                try:
                    if v.__get__(o) is kid:
                        return "." + k
                except Exception:
                    pass
    return " \u2192 "


def joined(steps):
    """Steps put after one another, an object's __dict__ left out of them."""
    out = []
    for s in steps:
        if out and out[-1] == ".__dict__" and s.startswith("['") and s.endswith("']"):
            out[-1] = "." + s[2:-2]
        else:
            out.append(s)
    return "".join(out)


class Places:
    """Where an object was made: the innermost of its lines in the project."""

    def __init__(self):
        import tracemalloc

        self.trace, self.known = tracemalloc.get_object_traceback, {}

    def mine(self, at):
        ok = self.known.get(at[0])
        return ok == 1 if ok is not None else mine(at[0])

    def __call__(self, o):
        try:
            tb = self.trace(o)
        except Exception:
            return None
        if not tb:
            return None
        at = None
        for f in reversed(tb):
            ok = self.known.get(f.filename)
            if ok is None:
                ok = self.known[f.filename] = 2 if f.filename == HERE else 0 if f.filename.startswith("<") else int(mine(f.filename))
            if ok == 2:
                return None
            if ok == 1:
                return (os.path.abspath(f.filename), f.lineno)
            if at is None and not f.filename.startswith("<"):
                at = (f.filename, f.lineno)
        return at


class Cycles:
    """What the collector finds unreachable: objects in reference cycles.
    One collection in some is made to hand over what it found
    (DEBUG_SAVEALL) for a look; the next lets it go."""

    MOST = 50000

    def __init__(self, place):
        self.place, self.kinds = place, {}
        self.runs = self.freed = self.looked = 0
        self.skip, self.had, self.looking = 0, 0, False

    def __call__(self, phase, info):
        if phase == "start":
            self.looking = self.skip <= 0
            self.had = len(gc.garbage)
            if self.looking:
                gc.set_debug(gc.get_debug() | gc.DEBUG_SAVEALL)
            return
        self.runs += 1
        self.freed += info.get("collected", 0)
        if not self.looking:
            self.skip = 0 if info.get("generation", 2) >= self.want else self.skip - 1
            return
        gc.set_debug(gc.get_debug() & ~gc.DEBUG_SAVEALL)
        self.looking = False
        found = gc.garbage[self.had :]
        if found:
            # (Now one generation older: let go of by a collection of that.)
            self.want = min(2, info.get("generation", 2) + 1)
            self.skip = 20
            del gc.garbage[self.had :]
            self.freed -= len(found)  # (counted when they go)
            self.look(found)

    want = 2

    def look(self, found):
        self.looked += len(found)
        found = found[: self.MOST]
        at = {id(o): i for i, o in enumerate(found)}
        kids = [[at[id(r)] for r in gc.get_referents(o) if id(r) in at] for o in found]
        for ring in rings(kids):
            self.ring(found, kids, ring)

    def ring(self, found, kids, ring):
        inside = set(ring)
        dicts = {id(own_dict(found[i])) for i in ring}
        real = [i for i in ring if id(found[i]) not in dicts]
        # It is shown from an object of the program's own class, if one is in it.
        best = min(real or ring, key=lambda i: (type(found[i]).__module__ in ("builtins", "types"), type(found[i]).__name__))
        came, todo = {best: None}, [best]  # (the shortest way round, back to it)
        last = None
        for i in todo:
            for k in kids[i]:
                if k == best:
                    last = i
                    break
                if k in inside and k not in came:
                    came[k] = i
                    todo.append(k)
            if last is not None:
                break
        path = [best]
        while last is not None and last != best:
            path.insert(1, last)
            last = came[last]
        steps = [edge(found[a], found[b]) for a, b in zip(path, path[1:] + path[:1])]
        text, run = type_name(found[best]), []
        for i, step in enumerate(steps):
            to = path[i + 1] if i + 1 < len(path) else best
            run.append(step)
            if to == best or type(found[to]).__module__ not in ("builtins", "types") or type(found[to]) is types.FunctionType:
                o = found[to]
                name = "function " + o.__qualname__ if type(o) is types.FunctionType else type_name(o)
                text += joined(run) + " \u2192 " + name
                run = []
        place = self.place(found[best])
        k = self.kinds.setdefault((text, place), [0, 0, 0])
        k[0] += 1
        k[1] += len(real)
        k[2] += sum(size(found[i]) for i in ring)


def rings(kids):
    """The strongly connected parts of a graph that are cycles (Tarjan, without recursion)."""
    index, low, on, stack, out, n = {}, {}, set(), [], [], 0
    for root in range(len(kids)):
        if root in index:
            continue
        work = [(root, iter(kids[root]))]
        index[root] = low[root] = n
        n += 1
        stack.append(root)
        on.add(root)
        while work:
            v, rest = work[-1]
            for w in rest:
                if w not in index:
                    index[w] = low[w] = n
                    n += 1
                    stack.append(w)
                    on.add(w)
                    work.append((w, iter(kids[w])))
                    break
                if w in on:
                    low[v] = min(low[v], index[w])
            else:
                work.pop()
                if work:
                    low[work[-1][0]] = min(low[work[-1][0]], low[v])
                if low[v] == index[v]:
                    part = []
                    while True:
                        w = stack.pop()
                        on.discard(w)
                        part.append(w)
                        if w == v:
                            break
                    if len(part) > 1 or v in kids[v]:
                        out.append(part)
    return out


class Growth:
    """How many objects of each type there were, as the program ran."""

    def __init__(self):
        self.taken, self.every, self.over, self.done = [], 0.05, False, threading.Lock()
        self.done.acquire()

    def start(self):
        import _thread

        self.taken.append(self.count())
        self.t0 = time.monotonic()
        _thread.start_new_thread(self.loop, ())

    def stop(self):
        self.over = True
        self.done.acquire()
        self.seconds = time.monotonic() - self.t0

    def loop(self):
        try:
            nap = self.every
            while not self.over:
                end = time.monotonic() + nap
                while not self.over and time.monotonic() < end:
                    time.sleep(0.02)
                if self.over:
                    break
                a = time.thread_time()
                self.taken.append(self.count())
                if len(self.taken) >= 64:  # (half of them, twice as far apart)
                    del self.taken[1::2]
                    self.every *= 2
                nap = max(self.every, (time.thread_time() - a) * 20)
        finally:
            self.done.release()

    @staticmethod
    def count():
        n = {}
        for o in gc.get_objects():
            t = type(o)
            n[t] = n.get(t, 0) + 1
        return n

    def of(self, t, now):
        """Eight counts of a type over the run, the last what is there now."""
        if len(self.taken) < 2:
            return []
        at = [n.get(t, 0) for n in self.taken]
        at.append(max(at[-1], now))
        return [at[(len(at) - 1) * i // 7] for i in range(8)]


class Kept:
    """What is still held at the end, by what holds it: everything that can
    be reached from the modules and the threads, breadth first, so that each
    object is known by the shortest way to it."""

    MOST, SECONDS = 4000000, 30

    def __init__(self, place, main):
        self.place, self.cut = place, False
        roots = []
        helper = globals()
        modules = [(n, m) for n, m in list(sys.modules.items()) if isinstance(m, types.ModuleType) and vars(m) is not helper]

        def ours(m):
            file = getattr(m, "__file__", None)
            return m is main or bool(isinstance(file, str) and mine(file))

        modules.sort(key=lambda m: not ours(m[1]))
        self.names, self.theirs = {}, set()
        for name, m in modules:
            if id(vars(m)) not in self.names:
                if not ours(m):
                    self.theirs.add(id(vars(m)))
                self.names[id(vars(m))] = name
                roots.append(vars(m))
        for ident, frame in sys._current_frames().items():
            thread = next((t.name for t in threading.enumerate() if t.ident == ident), "a thread")
            while frame is not None:
                if frame.f_code.co_filename != HERE and id(frame) not in self.names:
                    self.names[id(frame)] = "%s() in %s" % (frame.f_code.co_name, thread)
                    roots.append(frame)
                frame = frame.f_back
        self.roots = roots

    def walk(self):
        """order: what was reached; up[i]: the one that holds it."""
        skip = {id(globals()), id(self), id(self.roots), id(self.names), id(self.theirs), id(gc.garbage)}
        order, up = list(self.roots), [-1] * len(self.roots)
        seen = {id(o) for o in order} | skip
        end = time.monotonic() + self.SECONDS
        i = 0
        while i < len(order):
            o = order[i]
            if i & 4095 == 0 and (time.monotonic() > end or len(order) > self.MOST):
                self.cut = True
                break
            if not (i >= len(self.roots) and type(o) is types.ModuleType):
                for r in gc.get_referents(o):
                    if id(r) not in seen:
                        seen.add(id(r))
                        order.append(r)
                        up.append(i)
            i += 1
        return order, up

    def way(self, order, up, i):
        """("app.CACHE", "[...].owner"): the variable that holds it, and how."""
        chain = [i]
        while up[chain[-1]] >= 0:
            chain.append(up[chain[-1]])
        chain.reverse()
        steps = []
        for a, b in zip(chain, chain[1:]):
            if steps and steps[-1] == " closure" and up[a] >= 0:  # (a function's own variables: by their names)
                names = order[up[a]].__code__.co_freevars
                steps[-1] = "'s " + next((n for n, cell in zip(names, order[a]) if cell is order[b]), "closure")
                continue
            steps.append(edge(order[a], order[b], a < len(self.roots) or bool(steps) and steps[-1] == ".__dict__"))
        name = self.names.get(id(order[chain[0]]), "?")
        if steps and steps[0].startswith("['") and steps[0].endswith("']"):  # (a module's: its name)
            name = ("" if name == "__main__" else name + ".") + steps[0][2:-2]
            steps = steps[1:]
        elif steps:
            name += steps[0].replace(" local ", ": ")
            steps = steps[1:]
        return name, joined(steps)

    def report(self, growth):
        order, up = self.walk()
        first = [0] * len(order)  # (which step from a root each is under: the variable)
        nroots, theirs, mine_at = len(self.roots), {}, self.place.mine
        group, held, total = {}, {}, [0, 0]
        quiet_types = (type, types.CodeType, types.FunctionType, types.BuiltinFunctionType, types.ModuleType, types.GetSetDescriptorType, types.MemberDescriptorType, types.WrapperDescriptorType, types.MethodDescriptorType)
        inside = {}  # (an instance's own dict: counted as part of it)
        for i in range(nroots, len(order)):
            o, u = order[i], up[i]
            first[i] = i if u < nroots else first[u]
            if first[i] == i:
                theirs[i] = id(order[u]) in self.theirs
            t = type(o)
            if t is dict and u >= nroots and type(order[u]) is not dict and own_dict(order[u]) is o:
                inside[i] = u
            if isinstance(o, quiet_types):
                continue
            place = self.place(o)
            if place is None:
                continue
            if isinstance(order[u], type) and edge(order[u], o) in ("", ".__dict__"):  # (what a class is made of: its dict, its bases)
                continue
            if theirs[first[i]] and not mine_at(place):  # (a library's own: its tables, its enums)
                continue
            b = size(o)
            total[0] += 1
            total[1] += b
            h = held.setdefault(first[i], [0, 0])
            h[0] += 1
            h[1] += b
            if i in inside:
                g = group.get((type(order[u]), self.place(order[u])))
                if g:
                    g[1] += b
                    continue
            g = group.setdefault((t, place), [0, 0, []])
            g[0] += 1
            g[1] += b
            if len(g[2]) < 200:
                g[2].append(i)
        types_now = {}
        for (t, _), g in group.items():
            types_now[t] = types_now.get(t, 0) + g[0]

        def own(t):
            m = sys.modules.get(getattr(t, "__module__", None))
            return getattr(t, "__module__", None) == "__main__" or bool(m and isinstance(getattr(m, "__file__", None), str) and mine(m.__file__))

        shown = [g for g in sorted(group.items(), key=lambda g: -g[1][1])[:40] if g[1][1] * 1000 >= total[1] or own(g[0][0])]
        shown += [g for g in sorted(group.items(), key=lambda g: -g[1][0]) if own(g[0][0]) and g not in shown][:40]
        out = []
        for (t, place), (n, b, some) in shown:
            ways = {}
            for i in some:
                w = self.way(order, up, i)
                ways[w] = ways.get(w, 0) + 1
            best = sorted(ways.items(), key=lambda w: -w[1])
            out.append({
                "type": type_name(order[some[0]]), "own": own(t), "count": n, "bytes": b, "at": place,
                "ways": [[name, how, round(k * n / len(some))] for (name, how), k in best[:3]], "more_ways": max(0, len(best) - 3),
                "growth": growth.of(t, types_now[t]) if t.__module__ not in ("builtins", "types") and gc.is_tracked(order[some[0]]) else [],
            })
        holders = []
        for i, (n, b) in sorted(held.items(), key=lambda h: -h[1][1])[:20]:
            if b * 200 < total[1]:
                continue
            name, how = self.way(order, up, i)
            holders.append([name + how, type_name(order[i]), n, b])
        return {"kept": out, "holders": holders, "objects": total[0], "bytes": total[1], "cut": self.cut}


def objects():
    import tracemalloc

    main, code = load(plain)
    place = Places()
    cycles, growth = Cycles(place), Growth()
    gc.collect()
    tracemalloc.start(3)
    gc.callbacks.append(cycles)
    growth.start()
    try:
        status = run(main, code)
    finally:
        quiet()
        growth.stop()
        for f in (sys.stdout, sys.stderr):  # (what is still to be written is no leak)
            try:
                f.flush()
            except Exception:
                pass
    peak = tracemalloc.get_traced_memory()[1]
    cycles.skip = 0
    before = cycles.looked
    gc.collect()  # (what no collection had come to yet)
    left = cycles.looked - before
    cycles.skip = 1
    gc.collect()
    if cycles in gc.callbacks:
        gc.callbacks.remove(cycles)
    out = Kept(place, main).report(growth)
    few = 10  # (a library's own handful, made as it is imported, is left out)
    kinds = [k for k in cycles.kinds.items() if k[1][0] >= few or k[0][1] and place.mine(k[0][1])]
    out.update({
        "blit_pyrun": "objects", "seconds": growth.seconds, "peak": peak, "free": free_threaded(),
        "collections": cycles.runs, "freed": cycles.freed, "looked": cycles.looked, "left": left,
        "cycles": [[text, list(at) if at else None, n, objs, b] for (text, at), (n, objs, b) in sorted(kinds, key=lambda k: -k[1][1])[:40]],
        "uncollectable": len(gc.garbage),
    })
    write(out)
    return status


ended = {"lines": lines, "waits": waits, "objects": objects}[MODE]()
if ended == 130 and waited_for():  # (Python would wait for them for ever)
    sys.stdout.flush()
    sys.stderr.flush()
    os._exit(ended)
sys.exit(ended)

"""A stand-in for an MPI's launcher, for tests/drive/mpiprograms.py: mpirun.py
openmpi|mpich ARGS. Each takes only its own MPI's options, as that MPI does,
labels its ranks' lines as it does, and does with a signal what it does."""

import os
import signal
import subprocess
import sys
import tempfile
import threading

VERSION = {"openmpi": "mpirun (Open MPI) 5.0.10\n\nReport bugs to https://www.open-mpi.org/community/help/",
           "mpich": "HYDRA build details:\n    Version:                                 5.0.1\n    Release Date:                            Fri Jun 27 13:43:47 CDT 2025"}


def main(kind, a):
    if a[:1] == ["--version"]:
        return print(VERSION[kind])
    np, env, label = 1, dict(os.environ), None
    while a and a[0].startswith("-"):
        o = a.pop(0)
        if o in ("-np", "-n"):
            np = int(a.pop(0))
        elif kind == "openmpi" and o == "--tag-output":
            label = lambda r, out: "[1,%d]<%s>: " % (r, out)
        elif kind == "openmpi" and o == "-x":
            name, value = a.pop(0).split("=", 1)
            env[name] = value
        elif kind == "mpich" and o == "-prepend-pattern":
            label = (lambda p: lambda r, out: p.replace("%r", str(r)))(a.pop(0))
        elif kind == "mpich" and o == "-genv":
            name = a.pop(0)
            env[name] = a.pop(0)
        else:
            sys.exit("%s: unrecognized argument %s" % (kind, o))
    shared = tempfile.NamedTemporaryFile()
    shared.write(b"\0" * 4096)
    shared.flush()
    lock, readers, ranks = threading.Lock(), [], []

    def read(r, pipe, to, name):
        # (A piece as it comes: a line may be in several, another rank's between them.)
        while piece := os.read(pipe.fileno(), 65536):
            with lock:
                for line in piece.decode().splitlines(True):
                    to.write((label(r, name) if label else "") + line)
                to.flush()

    for r in range(np):
        p = subprocess.Popen(a, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                             env=dict(env, STANDIN_RANK=str(r), STANDIN_SIZE=str(np), STANDIN_SHARED=shared.name))
        ranks.append(p)
        for pipe, to, name in ((p.stdout, sys.stdout, "stdout"), (p.stderr, sys.stderr, "stderr")):
            readers.append(threading.Thread(target=read, args=(r, pipe, to, name)))
            readers[-1].start()

    def each(sig):
        for p in ranks:
            if p.poll() is None:
                p.send_signal(sig)

    # (Open MPI hands SIGUSR1 on, and ends its ranks at once when it is ended;
    # MPICH hands SIGTERM on, and SIGUSR1 ends it.)
    if kind == "openmpi":
        signal.signal(signal.SIGUSR1, lambda *_: each(signal.SIGUSR1))
        signal.signal(signal.SIGTERM, lambda *_: each(signal.SIGKILL))
    else:
        signal.signal(signal.SIGTERM, lambda *_: each(signal.SIGTERM))
    for t in readers:
        while t.is_alive():
            t.join(0.05)  # (a signal is handled between two)
    sys.exit(max(abs(p.wait()) for p in ranks))


main(sys.argv[1], sys.argv[2:])

"""What bench/compare and bench/nightly share: revisions exported and built
outside the repository, the machine's power and load, and the statistics.

Standard library only, and Python 3.9 (macOS's /usr/bin/python3)."""
import hashlib
import itertools
import math
import os
import platform
import shutil
import subprocess
import sys

BENCH = os.path.dirname(os.path.abspath(__file__))

# Debug, for the benchmarks, compiled exactly like a release. Never -g with
# link-time optimization (see CMakeLists.txt).
FLAGS = ["-G", "Ninja", "-DCMAKE_BUILD_TYPE=Debug", "-DBLIT_OPTIMIZE_DEBUG=ON", "-DBLIT_NATIVE=ON",
         "-DBLIT_STATIC_RUNTIME=ON"]
TARGETS = ["blit", "blit_bench", "blit_null", "blit_fakelsp"]


def say(*a):
    sys.stderr.write(" ".join(str(x) for x in a) + "\n")
    sys.stderr.flush()


def git(repo, *args, text=True):
    p = subprocess.run(["git", "-C", repo] + list(args), stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if p.returncode != 0:
        raise SystemExit("git %s: %s" % (" ".join(args), p.stderr.decode().strip()))
    return p.stdout.decode().strip() if text else p.stdout


def repo_root(start=None):
    return git(start or BENCH, "rev-parse", "--show-toplevel")


def main_checkout(repo):
    """The main checkout of a repository whose worktree this may be."""
    common = git(repo, "rev-parse", "--path-format=absolute", "--git-common-dir")
    return os.path.dirname(common) if os.path.basename(common) == ".git" else repo


def cache_dir():
    d = os.environ.get("BLIT_BENCH_CACHE") or os.path.join(
        os.environ.get("XDG_CACHE_HOME") or os.path.expanduser("~/.cache"), "blit-bench")
    os.makedirs(d, exist_ok=True)
    return d


def data_dir(repo):
    """The test files: the main checkout's bench/data, shared with bench/run.sh."""
    return os.environ.get("BLIT_BENCH_DATA") or os.path.join(main_checkout(repo), "bench", "data")


def default_cxx():
    if os.environ.get("CXX"):
        return os.environ["CXX"]
    if sys.platform == "darwin" and os.path.exists("/opt/homebrew/bin/g++-16"):
        return "/opt/homebrew/bin/g++-16"
    return shutil.which("g++-16") or "g++"


class Rev:
    """A revision to measure: a commit, or "work" (the working tree as it is)."""

    def __init__(self, repo, spec):
        self.spec = spec
        if spec == "work":
            self.sha = None
            self.short = "work"
            self.subject = "the working tree"
            key = hashlib.sha1(repo.encode()).hexdigest()[:8]
            self.key = "work-" + key
        else:
            p = subprocess.run(["git", "-C", repo, "rev-parse", "--verify", "--quiet", spec + "^{commit}"],
                               stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
            if p.returncode != 0:
                raise SystemExit("no revision %r in %s" % (spec, repo))
            self.sha = p.stdout.decode().strip()
            self.short = self.sha[:10]
            self.subject = git(repo, "log", "-1", "--format=%s", self.sha)
            self.key = self.sha[:12]
        self.repo = repo
        self.src = os.path.join(cache_dir(), "src-" + self.key)
        self.build = os.path.join(cache_dir(), "build-" + self.key)

    def label(self):
        """As BENCH.md names it: the short hash, or the working tree."""
        return self.short[:7] if self.sha else "the working tree"

    def name(self):
        return self.spec if self.spec == "work" or self.spec.startswith(self.short[:7]) else "%s (%s)" % (self.spec, self.short[:7])


def export(rev):
    """The revision's files in a folder outside the repository."""
    if rev.sha:
        if os.path.exists(os.path.join(rev.src, ".exported")):
            return
        say("exporting %s into %s" % (rev.short, rev.src))
        tmp = rev.src + ".tmp"
        shutil.rmtree(tmp, ignore_errors=True)
        os.makedirs(tmp)
        archive = subprocess.Popen(["git", "-C", rev.repo, "archive", "--format=tar", rev.sha], stdout=subprocess.PIPE)
        untar = subprocess.run(["tar", "-x", "-f", "-", "-C", tmp], stdin=archive.stdout)
        archive.stdout.close()
        if archive.wait() != 0 or untar.returncode != 0:
            raise SystemExit("could not export %s" % rev.spec)
        open(os.path.join(tmp, ".exported"), "w").write(rev.sha + "\n")
        shutil.rmtree(rev.src, ignore_errors=True)
        os.rename(tmp, rev.src)
        return
    # The working tree: its tracked and new files (not the ignored ones),
    # copied over what was copied last time where they differ, so that the
    # build after it compiles only what changed.
    say("copying the working tree into %s" % rev.src)
    listed = git(rev.repo, "ls-files", "-z", "--cached", "--others", "--exclude-standard", text=False)
    files = set(f.decode() for f in listed.split(b"\0") if f)
    os.makedirs(rev.src, exist_ok=True)
    for f in files:
        a, b = os.path.join(rev.repo, f), os.path.join(rev.src, f)
        if not os.path.isfile(a) or os.path.islink(a):
            continue
        if os.path.exists(b) and os.path.getsize(a) == os.path.getsize(b) and open(a, "rb").read() == open(b, "rb").read():
            continue
        os.makedirs(os.path.dirname(b), exist_ok=True)
        shutil.copy2(a, b)
    for d, _, names in os.walk(rev.src):
        for n in names:
            rel = os.path.relpath(os.path.join(d, n), rev.src)
            if rel not in files:
                os.remove(os.path.join(d, n))


def build(rev, cxx=None, quiet=False):
    """Configures (once) and builds the revision; the build is kept and reused."""
    export(rev)
    log = rev.build + ".log"
    os.makedirs(rev.build, exist_ok=True)
    steps = []
    if not os.path.exists(os.path.join(rev.build, "CMakeCache.txt")):
        steps.append(["cmake", "-S", rev.src, "-B", rev.build] + FLAGS + ["-DCMAKE_CXX_COMPILER=" + (cxx or default_cxx())])
    steps.append(["cmake", "--build", rev.build, "--target"] + TARGETS)
    done = bool(os.path.exists(os.path.join(rev.build, ".built")) and rev.sha)
    if not done:
        say("building %s in %s (log: %s)" % (rev.name(), rev.build, log))
    else:
        say("%s: built before, in %s" % (rev.name(), rev.build))
    with open(log, "a") as out:
        for cmd in steps:
            out.write("$ " + " ".join(cmd) + "\n")
            out.flush()
            if subprocess.run(cmd, stdout=out, stderr=subprocess.STDOUT).returncode != 0:
                tail = open(log, errors="replace").read().splitlines()[-25:]
                raise SystemExit("building %s failed; the end of %s:\n%s" % (rev.name(), log, "\n".join(tail)))
    cache = open(os.path.join(rev.build, "CMakeCache.txt")).read()
    if "BLIT_OPTIMIZE_DEBUG:BOOL=ON" not in cache:
        raise SystemExit("%s is not optimized (BLIT_OPTIMIZE_DEBUG is off): its numbers would mean nothing" % rev.build)
    open(os.path.join(rev.build, ".built"), "w").write((rev.sha or "work") + "\n")
    return not done


def settle(before, most=90):
    """After a build: wait (90 s at most) for the load it left to fade, so
    that it neither slows the first runs nor reads as the sitting's load."""
    import time
    say("letting the build's load settle (load average %.1f, %.1f before building)" % (load(), before))
    end = time.time() + most
    while time.time() < end and load() > before + 2:
        time.sleep(5)


# ---------------------------------------------------------------- the machine

def power():
    """(fit to measure, a note for the round). On macOS: AC, and not Low Power Mode."""
    if sys.platform == "darwin":
        g = subprocess.run(["pmset", "-g"], stdout=subprocess.PIPE).stdout.decode()
        batt = subprocess.run(["pmset", "-g", "batt"], stdout=subprocess.PIPE).stdout.decode()
        vals = {}
        for line in g.splitlines():
            parts = line.split()
            if len(parts) >= 2 and parts[0] in ("powermode", "lowpowermode"):
                vals[parts[0]] = parts[1]
        ac = "AC Power" in batt
        low = vals.get("lowpowermode") == "1" or vals.get("powermode") == "1"
        mode = vals.get("powermode", vals.get("lowpowermode", "?"))
        key = "powermode" if "powermode" in vals else "lowpowermode"
        if not ac:
            return False, "on battery: plug the Mac in (on battery it is held back, and the numbers mean nothing)"
        if low:
            return False, ("Low Power Mode is on (`pmset`: %s %s), which makes blit some 45%% slower: "
                           "turn it off in System Settings, Battery" % (key, mode))
        return True, "On AC power (`pmset`: %s %s)" % (key, mode)
    note = "Power not checked (Linux)"
    try:
        prof = open("/sys/firmware/acpi/platform_profile").read().strip()
        note = "Power not checked (Linux; platform profile %s)" % prof
    except OSError:
        pass
    return True, note


def load():
    try:
        return os.getloadavg()[0]
    except OSError:
        return float("nan")


def machine():
    if sys.platform == "darwin":
        chip = subprocess.run(["sysctl", "-n", "machdep.cpu.brand_string"], stdout=subprocess.PIPE).stdout.decode().strip()
        ver = subprocess.run(["sw_vers", "-productVersion"], stdout=subprocess.PIPE).stdout.decode().strip()
        return {"where": "the Mac", "cpu": chip, "os": "macOS " + ver}
    cpu, osname = platform.machine(), "Linux"
    try:
        for line in open("/proc/cpuinfo"):
            if line.startswith("model name"):
                cpu = line.split(":", 1)[1].strip()
                break
        for line in open("/etc/os-release"):
            if line.startswith("PRETTY_NAME="):
                osname = line.split("=", 1)[1].strip().strip('"')
    except OSError:
        pass
    return {"where": "the box" if "arch" in osname.lower() else "this machine", "cpu": cpu, "os": osname}


def linux_env():
    """What blit's runs need on Linux: fixed cells and appearance."""
    if sys.platform.startswith("linux"):
        os.environ.setdefault("BLIT_CELL", "16x31")
        os.environ.setdefault("BLIT_APPEARANCE", "dark")


# ---------------------------------------------------------------- statistics

def median(v):
    v = sorted(v)
    n = len(v)
    if n == 0:
        return float("nan")
    return v[n // 2] if n % 2 else (v[n // 2 - 1] + v[n // 2]) / 2


def u_stat(a, b):
    """Mann–Whitney U of a against b (ties count a half)."""
    u = 0.0
    for x in a:
        for y in b:
            u += 1.0 if x > y else 0.5 if x == y else 0.0
    return u


def mann_whitney(a, b):
    """Two-sided p of a Mann–Whitney U test: exact (every way of splitting the
    pooled numbers into two groups of these sizes, ties and all) when there are
    at most 200,000 ways, else the normal approximation with the tie correction."""
    n, m = len(a), len(b)
    if n == 0 or m == 0:
        return float("nan"), 1.0
    u = u_stat(a, b)
    mean = n * m / 2.0
    pooled = list(a) + list(b)
    if math.comb(n + m, n) <= 200_000:
        dev = abs(u - mean)
        hits = total = 0
        for idx in itertools.combinations(range(n + m), n):
            chosen = set(idx)
            ua = u_stat([pooled[i] for i in idx], [pooled[i] for i in range(n + m) if i not in chosen])
            total += 1
            if abs(ua - mean) >= dev - 1e-9:
                hits += 1
        return u, hits / total
    counts = {}
    for x in pooled:
        counts[x] = counts.get(x, 0) + 1
    N = n + m
    ties = sum(t ** 3 - t for t in counts.values())
    var = n * m / 12.0 * ((N + 1) - ties / (N * (N - 1)))
    if var <= 0:
        return u, 1.0
    z = (abs(u - mean) - 0.5) / math.sqrt(var)
    return u, max(0.0, min(1.0, math.erfc(max(z, 0) / math.sqrt(2))))


def smallest_p(n, m):
    """The smallest two-sided p the exact test can give with these sizes."""
    return 2.0 / math.comb(n + m, n)


def verdict(before, after, higher, alpha):
    """("better" | "worse" | "same", p, change in percent)."""
    mb, ma = median(before), median(after)
    change = (ma - mb) / mb * 100 if mb else (0.0 if ma == mb else float("inf"))
    _, p = mann_whitney(before, after)
    if p < alpha and ma != mb:
        return ("better" if (ma > mb) == higher else "worse"), p, change
    return "same", p, change


def fmt(v):
    if v != v:
        return ""
    if v == 0:
        return "0"
    if abs(v) >= 1000:
        return "{:,.0f}".format(v)
    if abs(v) >= 100:
        return "%.1f" % v
    if abs(v) >= 1:
        return "%.2f" % v
    return "%.3f" % v


WORDS = ["no", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten"]


def words(n):
    return WORDS[n] if 0 <= n < len(WORDS) else str(n)

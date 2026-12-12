// The project's Python: one interpreter for each project folder, and for
// each subproject in it (a folder under it with a pyproject.toml, a .venv,
// a venv or a uv.lock of its own: a file takes the nearest at or above its
// folder). It is found on a worker by a small shell script run in the
// folder (for one on another machine, run there through blit's agent): the
// one chosen for the project (from the status bar, kept in its session),
// else blit.opt.python.interpreter, else its .venv's or venv's, pixi's
// default environment for a pixi project (.pixi/envs/default), Poetry's for a
// Poetry project (`poetry env info -p`: its venv wherever Poetry keeps it,
// outside the project too), Hatch's (`hatch env find`), uv's for a
// uv project (a uv.lock, or uv named in pyproject.toml), an active conda
// environment's, else python3 on the PATH; and that Python is asked its
// version, its own path and whether it has debugpy. What was found is kept,
// by folder, and looked at again when something changes on disk in the
// folder (a venv made or taken away), when blit comes to the front, and
// when asked ("Find the project's Python again"). The Python console, the
// debugger's debugpy, a notebook's kernel, pytest and the language servers
// (python.pythonPath, pylsp's jedi environment) all take it, and the status
// bar names it for a Python file ("Python 3.12 (.venv)"; a click chooses
// another). Nothing on the main thread waits for it: what needs it before
// it is known starts once it comes.
//
// debugpy: where the project's Python has none of its own, blit fetches its
// own copy the first time it is wanted (the pure-Python part of debugpy's
// wheel from PyPI, at a pinned version, checked against its SHA-256;
// $BLIT_DEBUGPY_URL names another wheel, for the tests) into blit's data
// folder (~/.local/share/blit/debugpy/VERSION); for a folder on another
// machine, the wheel is copied there through the agent and unpacked in
// blit's cache there (~/.cache/blit/debugpy/VERSION). debugpy's adapter is
// then run with the project's Python and PYTHONPATH naming the copy.
#include <SDL3/SDL.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <random>
#include <set>

#include "app.hpp"
#include "grammars.hpp"
#include "lsp.hpp"
#include "netlog.hpp"
#include "fsio.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "spawn.hpp"
#include "trust.hpp"
#include "wake.hpp"

extern char** environ;

namespace blit {

namespace {

// debugpy's pure-Python wheel, as PyPI has it.
constexpr const char* kDebugpyVersion = "1.8.22";
constexpr const char* kDebugpyUrl =
    "https://files.pythonhosted.org/packages/56/3d/c7dc9f35bc9e22cdb53679f844bee40fd5cff871862f60595869a433400d/debugpy-1.8.22-py2.py3-none-any.whl";
constexpr const char* kDebugpySha256 = "a9e9d3550e15ca479c59333e90845029190531f0cacfedab3b815a57bd913947";

void wake() {
    post_wake(Wake::kPython);
}

// What a Python is asked (python -c this): its version, its own path, and
// whether it has debugpy, a line each.
constexpr const char* kProbe = R"py(import sys
try:
    import importlib.util as u
    d = u.find_spec("debugpy") is not None
except Exception:
    d = False
print(sys.version.split()[0])
print(sys.executable)
print(int(d)))py";

// A folder's Python found: run in any folder, with the folder, the
// project's (where the walk up for the nearest subproject stops), the
// interpreter the settings pin ("" none), what is known of the machine's
// roots already ("root|from|python", a line each: a root found again as it
// was is only said to be "same", and its interpreter is not asked again),
// kProbe, then the folders an interpreter was chosen for, each with it.
// Says root=, from=, python=, console=, sig=, then the interpreter's
// version=, exe= and debugpy=, and missing=: the program that would run it
// where it is not on the PATH (python3; uv, for a uv project). `own` 0: the
// folder is not trusted (trust.hpp), so none of its own is run, not its
// .venv's, venv's or pixi's Python, nor uv, Poetry or Hatch there (which
// build the project, or take plugins its pyproject.toml names): PATH's.
constexpr const char* kFind = R"sh(d=$1 top=$2 pin=$3 known=$4 probe=$5 own=$6
shift 6
case $d/ in "$top"/*) ;; *) top=$d ;; esac
while [ "$d" != "$top" ] && [ ! -e "$d/pyproject.toml" ] && [ ! -e "$d/pixi.toml" ] && [ ! -e "$d/.venv" ] && [ ! -e "$d/venv" ] && [ ! -e "$d/uv.lock" ]; do d=${d%/*}; done
cd "$d" 2>/dev/null || exit 0
chosen=
while [ $# -ge 2 ]; do [ "$1" = "$d" ] && chosen=$2; shift 2; done
con=
if [ -n "$chosen" ]; then py=$chosen from=chosen
elif [ -n "$pin" ]; then py=$pin from=pinned
elif [ "$own" != 1 ]; then py=python3 from=PATH
elif [ -x .venv/bin/python ]; then py=$d/.venv/bin/python from=.venv
elif [ -x venv/bin/python ]; then py=$d/venv/bin/python from=venv
elif { [ -e pixi.toml ] || grep -q '\[tool\.pixi' pyproject.toml 2>/dev/null; } && [ -x .pixi/envs/default/bin/python ]; then py=$d/.pixi/envs/default/bin/python from=pixi
elif { [ -e poetry.lock ] || grep -q '\[tool\.poetry' pyproject.toml 2>/dev/null; } && e=$(poetry env info -p 2>/dev/null </dev/null) && [ -x "$e/bin/python" ]; then py=$e/bin/python from=poetry
elif { [ -e hatch.toml ] || grep -q '\[tool\.hatch\.envs' pyproject.toml 2>/dev/null; } && e=$(hatch env find 2>/dev/null </dev/null | sed -n 1p) && [ -x "$e/bin/python" ]; then py=$e/bin/python from=hatch
elif [ -e uv.lock ] || grep -q -e uv_build -e '\[tool\.uv' pyproject.toml 2>/dev/null; then py='uv run python' from=uv
elif [ -n "${CONDA_PREFIX:-}" ] && [ -x "$CONDA_PREFIX/bin/python" ]; then py=$CONDA_PREFIX/bin/python from="conda ${CONDA_DEFAULT_ENV:-${CONDA_PREFIX##*/}}"
else py=python3 from=PATH; fi
case $py in "~/"*) py=$HOME/${py#??} ;; /*) ;; */*) [ -x "$d/$py" ] && py=$d/$py ;; esac
case $py in /*/bin/*) e=${py%/bin/*}; { [ "$from" = .venv ] || [ "$from" = venv ] || [ "$from" = poetry ] || [ "$from" = hatch ] || [ -e "$e/pyvenv.cfg" ] || [ -d "$e/conda-meta" ]; } && [ -x "$e/bin/ipython" ] && con=$e/bin/ipython ;; esac
if [ "$from" = PATH ] && [ "$own" = 1 ]; then for e in .venv venv; do [ -x "$e/bin/ipython" ] && { con=$d/$e/bin/ipython; break; }; done; fi
sig="$d|$from|$py"
case "
$known" in *"
$sig
"*) printf 'same\nroot=%s\n' "$d"; exit 0 ;; esac
if [ -x "$py" ]; then set -- "$py"
elif [ "$from" = uv ]; then set -- "$(uv python find 2>/dev/null)"; [ -n "$1" ] || set -- python3
else set -- $py; fi
[ "$own" = 1 ] || set -- "$@" -I  # (isolated: nothing of the folder's imported in place of Python's own)
info=$("$@" -c "$probe" 2>/dev/null </dev/null)
miss=
if [ "$from" = uv ]; then command -v uv >/dev/null 2>&1 || miss=uv
elif [ -z "$info" ]; then case $1 in */*) ;; *) command -v "$1" >/dev/null 2>&1 || miss=$1 ;; esac; fi
printf 'root=%s\nfrom=%s\npython=%s\nconsole=%s\nsig=%s\nmissing=%s\n' "$d" "$from" "$py" "$con" "$sig" "$miss"
printf '%s\n' "$info" | sed -n -e '1s/^/version=/p' -e '2s/^/exe=/p' -e '3s/^/debugpy=/p'
)sh";

// The Pythons to choose from for a folder: its venvs (any folder in it with
// a pyvenv.cfg), uv's for a uv project, conda's (the active one's base and
// its envs), pyenv's, those on the PATH and those uv has installed. A line
// each: kind, name, path, version, and the file it is in the end (two that
// are one file are listed once; a venv is its own). Run with the folder and
// kProbe.
constexpr const char* kList = R"sh(d=$1 probe=$2 own=$3
cd "$d" 2>/dev/null || exit 0
say() {
    [ -x "$3" ] || return 0
    v=$("$3" -c "$probe" 2>/dev/null </dev/null | sed -n 1p)
    [ -n "$v" ] || return 0
    printf '%s\t%s\t%s\t%s\t%s\n' "$1" "$2" "$3" "$v" "$(realpath "$3" 2>/dev/null || echo "$3")"
}
# (The folder's own, once it is trusted: trust.hpp.)
if [ "$own" = 1 ]; then
for e in */ .*/; do
    e=${e%/}
    case $e in .|..|'*'|'.*') continue ;; esac
    [ -f "$e/pyvenv.cfg" ] && say venv "$e" "$d/$e/bin/python"
done
if [ -e uv.lock ] || grep -q -e uv_build -e '\[tool\.uv' pyproject.toml 2>/dev/null; then
    p=$(uv python find 2>/dev/null) && [ -n "$p" ] && v=$("$p" -c "$probe" 2>/dev/null </dev/null | sed -n 1p) && [ -n "$v" ] && printf 'uv\tuv\tuv run python\t%s\t-\n' "$v"
fi
# (pixi's environments in the project, Poetry's and Hatch's wherever they keep them.)
for e in .pixi/envs/*/bin/python; do n=${e%/bin/python}; say pixi "pixi ${n##*/}" "$d/$e"; done
if [ -e poetry.lock ] || grep -q '\[tool\.poetry' pyproject.toml 2>/dev/null; then
    e=$(poetry env info -p 2>/dev/null </dev/null) && [ -n "$e" ] && say poetry poetry "$e/bin/python"
fi
if [ -e hatch.toml ] || grep -q '\[tool\.hatch' pyproject.toml 2>/dev/null; then
    e=$(hatch env find 2>/dev/null </dev/null | sed -n 1p) && [ -n "$e" ] && say hatch hatch "$e/bin/python"
fi
fi
if [ -n "${CONDA_PREFIX:-}" ]; then
    base=${CONDA_PREFIX%/envs/*}
    say conda "conda base" "$base/bin/python"
    for e in "$base"/envs/*/bin/python; do n=${e%/bin/python}; say conda "conda ${n##*/}" "$e"; done
fi
for e in "${PYENV_ROOT:-$HOME/.pyenv}"/versions/*/bin/python; do n=${e%/bin/python}; say pyenv "pyenv ${n##*/}" "$e"; done
IFS=:
for p in $PATH; do
    unset IFS
    for f in "$p"/python3 "$p"/python3.[0-9] "$p"/python3.[0-9][0-9]; do say PATH PATH "$f"; done
done
unset IFS
if command -v uv >/dev/null 2>&1; then
    uv python list --only-installed 2>/dev/null | while read -r name p rest; do say uv uv "$p"; done
fi
)sh";

// debugpy's wheel unpacked (python -I -c this WHEEL FOLDER SHA256): its
// Python files, not the programs and libraries for attaching to a process
// on each system; checked first against its SHA-256, where one is given.
constexpr const char* kUnpack = R"py(import hashlib, sys, zipfile
w, d, h = sys.argv[1:4]
if h and hashlib.sha256(open(w, "rb").read()).hexdigest() != h:
    sys.exit("the wheel fetched is not the one expected (its SHA-256 differs)")
z = zipfile.ZipFile(w)
for m in z.namelist():
    if not m.endswith((".dll", ".exe", ".so", ".dylib", ".pdb")):
        z.extract(m, d)
)py";

// A program run here in `dir` (found on the PATH), what it printed
// collected (its errors too, with `errors`: one not on the PATH, that it is
// not installed); its exit status, or -1 if it could not be run or took
// longer than `ms`.
int run_here(const std::vector<std::string>& argv, const std::string& dir, std::string* out, int ms, bool errors = false) {
    out->clear();
    int pipe_out[2];
    if (::pipe(pipe_out) != 0) return -1;
    ::fcntl(pipe_out[0], F_SETFD, FD_CLOEXEC);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&fa, pipe_out[1], 1);
    if (errors) posix_spawn_file_actions_adddup2(&fa, pipe_out[1], 2);
    else posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addclose(&fa, pipe_out[1]);
    if (!dir.empty()) {
#if defined(__APPLE__) && defined(__MAC_26_0) && __MAC_OS_X_VERSION_MIN_REQUIRED >= __MAC_26_0
        posix_spawn_file_actions_addchdir(&fa, dir.c_str());
#else
        posix_spawn_file_actions_addchdir_np(&fa, dir.c_str());
#endif
    }
    posix_spawnattr_t attr;
    spawn_attr_init(&attr);
#if defined(POSIX_SPAWN_CLOEXEC_DEFAULT)
    spawn_attr_flags(&attr, POSIX_SPAWN_CLOEXEC_DEFAULT);
#elif defined(__GLIBC__)
    posix_spawn_file_actions_addclosefrom_np(&fa, 3);
#endif
    std::vector<std::string> words = argv;
    std::vector<char*> args;
    for (std::string& w : words) args.push_back(w.data());
    args.push_back(nullptr);
    pid_t pid = -1;
    const int rc = ::posix_spawnp(&pid, args[0], &fa, &attr, args.data(), environ);
    posix_spawnattr_destroy(&attr);
    posix_spawn_file_actions_destroy(&fa);
    ::close(pipe_out[1]);
    if (rc != 0) {
        ::close(pipe_out[0]);
        if (errors && rc == ENOENT && argv[0].find('/') == std::string::npos) *out = not_installed(argv[0], {});  // (why, said as its errors would be)
        return -1;
    }
    const u64 until = now_ns() + static_cast<u64>(ms) * 1'000'000;
    char buf[16384];
    for (bool late = false; !late;) {
        const u64 now = now_ns();
        if (now >= until) break;
        pollfd p{pipe_out[0], POLLIN, 0};
        const int r = ::poll(&p, 1, static_cast<int>(std::min<u64>((until - now) / 1'000'000 + 1, 1000)));
        if (r < 0 && errno != EINTR) break;
        if (r <= 0) continue;
        const ssize_t k = ::read(pipe_out[0], buf, sizeof buf);
        if (k == 0 || (k < 0 && errno != EINTR && errno != EAGAIN)) break;
        if (k > 0) out->append(buf, static_cast<size_t>(k));
        late = out->size() > (16u << 20);
    }
    ::close(pipe_out[0]);
    int st = 0;
    while (::waitpid(pid, &st, WNOHANG) == 0) {
        if (now_ns() >= until) {
            ::kill(pid, SIGKILL);
            ::waitpid(pid, &st, 0);
            return -1;
        }
        ::usleep(2000);
    }
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

// A script run by sh in a folder (one on another machine, there), with
// these as its $1, $2...; what it printed.
bool run_in(const std::string& dir, const char* script, const std::vector<std::string>& args, std::string* out, int ms) {
    if (is_remote(dir)) {  // (by sh there, not the login shell that runs it, which may be zsh: its own words and globs)
        std::string command = "exec /bin/sh -c " + sh_word(std::string(script)) + " sh";
        for (const std::string& a : args) command += a.empty() ? std::string(" ''") : " " + sh_word(a);
        return fs_run(dir, command, out, ms);
    }
    std::vector<std::string> argv = {"/bin/sh", "-c", script, "sh"};
    argv.insert(argv.end(), args.begin(), args.end());
    return run_here(argv, {}, out, ms) == 0;
}

// The value of a "name=value" line of what a script said ("" if none).
std::string said(std::string_view out, std::string_view name) {
    for (size_t at = 0; at < out.size();) {
        const size_t nl = std::min(out.find('\n', at), out.size());
        const std::string_view line = out.substr(at, nl - at);
        if (line.size() > name.size() && line.starts_with(name) && line[name.size()] == '=') return std::string(line.substr(name.size() + 1));
        at = nl + 1;
    }
    return {};
}

// The last line of what a tool said, for a message.
std::string last_line(std::string text) {
    while (!text.empty() && (text.back() == '\n' || text.back() == ' ' || text.back() == '\r')) text.pop_back();
    return text.substr(text.find_last_of('\n') + 1);  // (npos + 1: all of it)
}

// A path as a folder there names it (one here, as it is); and the machine's prefix ("" here).
std::string there_of(const std::string& path) {
    std::string host, there;
    return split_remote(path, &host, &there) ? there : path;
}
std::string prefix_of(const std::string& path) {
    std::string host, there;
    return split_remote(path, &host, &there) ? remote_prefix(host) : std::string();
}
std::string host_of(const std::string& path) {
    std::string host, there;
    return split_remote(path, &host, &there) ? host : std::string();
}

bool under(const std::string& path, const std::string& folder) { return path == folder || (path.size() > folder.size() && path.starts_with(folder) && path[folder.size()] == '/'); }

// One of the Pythons to choose from.
struct Candidate {
    std::string kind, name, path, version;
};

}  // namespace

struct App::PyUi {
    std::mutex mu;
    std::condition_variable_any cv;  // (work for the workers; and a Python found, for threads waiting for one)
    struct Job {
        enum Kind : u8 { kFind, kList, kFetch } kind = kFind;
        std::string dir, top;  // the folder, and the project's (kFetch: the Python here or there to unpack the wheel with)
        bool full = true;      // (kFind: the interpreter asked again even if it is the one it was)
    };
    std::deque<Job> local, others;  // (the worker for this machine's folders, and the one for the others')
    std::string pin;              // blit.opt.python.interpreter
    std::map<std::string, std::string> chosen;  // the Python chosen for a root, by it
    std::unordered_map<std::string, std::string> roots;  // the root a folder asked about takes
    std::unordered_map<std::string, std::string> tops;   // and the folder it was looked for up to (py_top, then): another now, it is looked for again
    std::unordered_map<std::string, PyFound> found;      // each root's Python
    std::unordered_map<std::string, std::string> sigs;   // and what the script said of it (kFind's sig)
    std::set<std::string> asked;   // folders being looked at
    std::set<std::string> failed;  // folders that could not be (another machine not reached): python3 for now
    std::vector<std::string> news;  // folders looked at since the main thread last took them
    // The Pythons to choose from, once found: for which root.
    bool listing = false;
    std::optional<std::pair<std::string, std::vector<Candidate>>> listed;
    // blit's copies of debugpy, by machine ("" this one): the folder each is
    // in (as that machine names it), or why it could not be had (and when).
    std::map<std::string, std::string> debugpy_at, debugpy_why;
    std::map<std::string, u64> debugpy_why_ns;
    std::set<std::string> fetching;
    std::vector<std::string> fetched;  // (machines whose copy has come, or failed to, since the main thread last looked)
    std::vector<std::string> messages; // (what the workers would have said, for the main thread to say)
    // The main thread's: what waits for a folder's Python, or a machine's debugpy.
    std::vector<std::pair<std::string, std::function<void()>>> waiting, debug_waiting;
    std::jthread here_worker, there_worker;  // (last: joined first)

    void queue(Job j) {  // (mu held)
        (is_remote(j.dir) ? others : local).push_back(std::move(j));
        cv.notify_all();
    }
    bool busy() {  // (mu held)
        return !asked.empty() || listing || !fetching.empty() || !news.empty() || !fetched.empty() || !messages.empty() || listed.has_value();
    }
    void work(std::deque<Job>& q, std::stop_token stop);
    void find(const Job& j);
    void list(const Job& j);
    void fetch(const Job& j);
};

void App::PyUi::work(std::deque<Job>& q, std::stop_token stop) {
    for (;;) {
        Job j;
        {
            std::unique_lock lock(mu);
            if (!cv.wait(lock, stop, [&] { return !q.empty(); })) return;
            j = std::move(q.front());
            q.pop_front();
        }
        if (j.kind == Job::kFind) find(j);
        else if (j.kind == Job::kList) list(j);
        else fetch(j);
        cv.notify_all();
        wake();
    }
}

void App::PyUi::find(const Job& j) {
    std::vector<std::string> args = {there_of(j.dir), there_of(j.top), {}, {}, kProbe, folder_held_back(j.dir) ? "0" : "1"};
    {
        std::lock_guard lock(mu);
        args[2] = pin;
        if (!j.full)  // (what is known of that machine's roots: one of them found again is not asked again)
            for (const auto& [root, sig] : sigs)
                if (prefix_of(root) == prefix_of(j.dir)) args[3] += sig + "\n";
        for (const auto& [root, command] : chosen)
            if (under(root, j.top) && prefix_of(root) == prefix_of(j.dir)) args.push_back(there_of(root)), args.push_back(command);
    }
    std::string out;
    const bool ran = run_in(j.dir, kFind, args, &out, 30000);
    const std::string root = said(out, "root");
    std::lock_guard lock(mu);
    asked.erase(j.dir);
    tops[j.dir] = j.top;
    if (!ran || root.empty()) {
        failed.insert(j.dir);
        news.push_back(j.dir);
        return;
    }
    const std::string prefix = prefix_of(j.dir);
    failed.erase(j.dir);
    if (out.starts_with("same\n")) {  // (a root known already: the folder takes it)
        std::string& r = roots[j.dir];
        if (r != prefix + root && found.contains(prefix + root)) r = prefix + root, news.push_back(j.dir);
        if (r.empty()) roots.erase(j.dir), failed.insert(j.dir), news.push_back(j.dir);  // (not found after all: the script and what is kept disagree)
        return;
    }
    PyFound f;
    f.root = prefix + root;
    f.from = said(out, "from");
    const std::string py = said(out, "python"), console = said(out, "console");
    f.command = py.starts_with('/') ? sh_word(py) : py;
    f.console = console.empty() ? f.command : sh_word(console);
    f.exe = said(out, "exe");
    f.version = said(out, "version");
    if (f.version.empty() || f.version.find_first_not_of("0123456789.+abrc") != std::string::npos) f.version.clear(), f.exe.clear();
    f.debugpy = said(out, "debugpy") == "1";
    if (const std::string miss = said(out, "missing"); !miss.empty()) f.missing = not_installed(miss, host_of(j.dir));
    sigs[f.root] = said(out, "sig");
    const auto was = roots.find(j.dir);
    if (was != roots.end() && was->second == f.root && found.contains(f.root) && found[f.root] == f) return;  // (as it was)
    roots[j.dir] = f.root;
    found[f.root] = std::move(f);
    news.push_back(j.dir);
}

void App::PyUi::list(const Job& j) {
    std::string out;
    run_in(j.dir, kList, {there_of(j.dir), kProbe, folder_held_back(j.dir) ? "0" : "1"}, &out, 60000);
    std::vector<Candidate> all;
    std::set<std::string> paths, files;  // (each once; two that are one file, once, but each venv is its own)
    for (size_t at = 0; at < out.size();) {
        const size_t nl = std::min(out.find('\n', at), out.size());
        const std::string line = out.substr(at, nl - at);
        at = nl + 1;
        std::vector<std::string> f;
        for (size_t a = 0; a <= line.size();) {
            const size_t tab = std::min(line.find('\t', a), line.size());
            f.push_back(line.substr(a, tab - a));
            a = tab + 1;
        }
        if (f.size() != 5 || f[2].empty() || !paths.insert(f[2]).second) continue;
        if (f[0] != "venv" && f[4] != "-" && !files.insert(f[4]).second) continue;
        all.push_back({f[0], f[1], f[2], f[3]});
    }
    std::lock_guard lock(mu);
    listing = false;
    listed.emplace(j.dir, std::move(all));
}

// blit's copy of debugpy for the folder's machine: here, fetched (once) and
// unpacked in blit's data folder; there, that wheel copied there and
// unpacked in blit's cache there.
void App::PyUi::fetch(const Job& j) {
    std::string host, there;
    const bool remote = split_remote(j.dir, &host, &there);
    const std::string python = j.top.empty() ? std::string("python3") : j.top;
    const char* own = std::getenv("BLIT_DEBUGPY_URL");
    std::string url = own && *own ? own : kDebugpyUrl;
    if (url.starts_with('/')) url = "file://" + url;
    const std::string hash = own && *own ? std::string() : kDebugpySha256;  // (a wheel of one's own: the tests')
    const std::string base = grammar_dir() + "/debugpy", wheel = base + "/debugpy-" + kDebugpyVersion + "-py2.py3-none-any.whl";
    char tag[40];
    std::snprintf(tag, sizeof tag, ".part%d-%08x", static_cast<int>(::getpid()), static_cast<unsigned>(std::random_device{}()));
    std::string at, why, out;
    bool told = false;
    auto tell = [&] {  // (that it is being had: it may take a while)
        if (std::exchange(told, true)) return;
        {
            std::lock_guard lock(mu);
            messages.push_back("Getting debugpy\xE2\x80\xA6");
        }
        wake();
    };
    // The wheel here: fetched, if it has not been.
    auto have_wheel = [&] {
        if (fs_kind(wheel) == 1) return true;
        tell();
        if (!fs_mkdirs(base, &why)) return why = "cannot make " + base + ": " + why, false;
        const std::string part = wheel + tag;
        net_log("debugpy", url);
        if (run_here({"curl", "-fsSL", "--retry", "2", "--connect-timeout", "20", "--max-time", "300", "-o", part, url}, {}, &out, 330000, true) != 0) {
            ::unlink(part.c_str());
            return why = "could not fetch " + url + (out.empty() ? std::string() : ": " + last_line(out)), false;
        }
        if (std::rename(part.c_str(), wheel.c_str()) != 0) return why = "cannot write " + wheel, ::unlink(part.c_str()), false;
        return true;
    };
    if (!remote) {
        at = base + "/" + kDebugpyVersion;
        if (fs_kind(at + "/debugpy/__init__.py") != 1 && have_wheel()) {
            const std::string part = at + tag;
            if (run_here({python, "-I", "-c", kUnpack, wheel, part, hash}, {}, &out, 120000, true) != 0) {
                why = "could not unpack it: " + last_line(out);
                ::unlink(wheel.c_str());  // (fetched again next time)
            } else if (std::rename(part.c_str(), at.c_str()) != 0 && fs_kind(at + "/debugpy/__init__.py") != 1) {
                why = "cannot write " + at;
            }
            run_here({"rm", "-rf", part}, {}, &out, 30000);
        }
    } else if (const std::shared_ptr<Remote> r = remote_for(j.dir, &there, kRemoteWaitMs); !r || r->home().empty()) {
        why = remote_error(j.dir);
    } else {
        const std::string cache = r->cache() + "/debugpy";
        at = cache + "/" + kDebugpyVersion;
        RemoteStat st;
        std::string bytes;
        if ((r->stat(at + "/debugpy/__init__.py", &st) && st.kind == 1) || (tell(), !have_wheel())) {
        } else if (!fs_read(wheel, &bytes, 64u << 20)) {
            why = "cannot read " + wheel;
        } else if (const std::string sent = at + ".whl" + tag; !r->make_dir(cache, true, &why) || !r->write(sent, std::move(bytes), &why)) {
            why = "cannot copy it there: " + why;
        } else {
            const std::string part = at + tag;
            const std::string command = sh_word(python) + " -I -c " + sh_word(kUnpack) + " " + sh_word(sent) + " " + sh_word(part) + " " + (hash.empty() ? std::string("''") : hash) +
                                        " 2>&1 && { [ -e " + sh_word(at) + " ] || mv " + sh_word(part) + " " + sh_word(at) + "; }; s=$?; rm -rf " + sh_word(sent) + " " +
                                        sh_word(part) + "; exit $s";
            if (!fs_run(j.dir, command, &out, 120000)) why = "could not unpack it there" + (out.empty() ? std::string() : ": " + last_line(out));
        }
    }
    std::lock_guard lock(mu);
    fetching.erase(host);
    fetched.push_back(host);
    if (why.empty()) {
        debugpy_at[host] = at;
        debugpy_why.erase(host);
    } else {
        debugpy_why[host] = why;
        debugpy_why_ns[host] = now_ns();
    }
}

std::shared_ptr<App::PyUi>& App::py_ui() {
    if (!pyui_) {
        pyui_ = std::make_shared<PyUi>();
        PyUi* u = pyui_.get();  // (alive until its workers have been joined)
        u->pin = cfg_.python_interpreter;
        u->here_worker = std::jthread([u](std::stop_token stop) { u->work(u->local, stop); });
        u->there_worker = std::jthread([u](std::stop_token stop) { u->work(u->others, stop); });
    }
    return pyui_;
}

// The folder a subproject is looked for up to: the project's, for a folder
// in it; else the folder itself.
std::string App::py_top(const std::string& dir) const {
    const std::string root = build_root();
    return !root.empty() && under(dir, root) ? root : dir;
}

std::optional<PyFound> App::py_known(const std::string& dir) {
    PyUi& u = *py_ui();
    std::lock_guard lock(u.mu);
    // (Looked for up to another folder than the project's now, as before the
    // project's folder was chosen: looked for again.)
    const std::string top = py_top(dir);
    if (const auto t = u.tops.find(dir); t != u.tops.end() && t->second != top) {
        if (u.asked.insert(dir).second) u.queue({PyUi::Job::kFind, dir, top, false});
        return std::nullopt;
    }
    if (const auto r = u.roots.find(dir); r != u.roots.end())
        if (const auto f = u.found.find(r->second); f != u.found.end()) return f->second;
    if (u.failed.contains(dir)) {  // (another machine not reached: what would be run there, were it)
        PyFound f;
        f.root = dir;
        f.from.clear();  // (nothing chose it: the status bar names none)
        f.command = f.console = "python3";
        return f;
    }
    if (u.asked.insert(dir).second) u.queue({PyUi::Job::kFind, dir, top, false});
    return std::nullopt;
}

void App::py_when(const std::string& dir, std::function<void()> then) {
    if (py_known(dir)) return then();
    pyui_->waiting.emplace_back(dir, std::move(then));
}

std::string App::py_wait(const std::shared_ptr<PyUi>& py, const std::string& dir, const std::string& top, PyFound* found) {
    PyUi& u = *py;
    std::unique_lock lock(u.mu);
    auto known = [&]() -> const PyFound* {
        if (const auto t = u.tops.find(dir); t != u.tops.end() && t->second != top) return nullptr;  // (up to another folder: looked for again)
        const auto r = u.roots.find(dir);
        const auto f = r == u.roots.end() ? u.found.end() : u.found.find(r->second);
        return f == u.found.end() ? nullptr : &f->second;
    };
    auto failed = [&] { return u.failed.contains(dir) && u.tops.contains(dir) && u.tops[dir] == top; };
    // (Until this top's answer: a look for the folder under way already for
    // another top (the main thread's, the project's folder chosen since, or
    // not yet) ends without one for this top, which is then asked for; and
    // again if another such look took the folder's place meanwhile. Never
    // the PATH's python3 only because another top's look ended first.)
    const bool trace = std::getenv("BLIT_TRACE_TESTS") != nullptr;
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(90);
    for (int round = 0; !known() && !failed() && std::chrono::steady_clock::now() < until; ++round) {
        if (u.asked.insert(dir).second) u.queue({PyUi::Job::kFind, dir, top, false});
        else if (trace) std::fprintf(stderr, "trace: python for %s (top %s) asked already, round %d\n", dir.c_str(), top.c_str(), round);
        u.cv.wait_until(lock, until, [&] { return known() || failed() || !u.asked.contains(dir); });
        if (const auto t = u.tops.find(dir); trace && !known() && !failed() && t != u.tops.end())
            std::fprintf(stderr, "trace: python for %s (top %s): a look for top %s ended, round %d\n", dir.c_str(), top.c_str(), t->second.c_str(), round);
    }
    if (trace) std::fprintf(stderr, "trace: python for %s (top %s): %s%s\n", dir.c_str(), top.c_str(), known() ? known()->command.c_str() : "none", failed() ? " (failed)" : "");
    const PyFound* f = known();
    if (found && f) *found = *f;
    return f ? f->command : "python3";
}

// What the workers have found: the status bar shows it, the language
// servers are told it, and what waited for it goes on.
void App::py_sync() {
    if (!pyui_) return;
    PyUi& u = *pyui_;
    std::vector<std::string> news, fetched, said;
    std::optional<std::pair<std::string, std::vector<Candidate>>> listed;
    {
        std::lock_guard lock(u.mu);
        news.swap(u.news);
        fetched.swap(u.fetched);
        said.swap(u.messages);
        listed.swap(u.listed);
    }
    if (!news.empty()) {
        ++py_gen_;
        dirty_ = true;
    }
    for (const std::string& s : said) notify(s);
    for (const std::string& dir : news)
        if (const std::optional<PyFound> f = py_known(dir); f && !f->exe.empty()) lsp_->set_python(dir, f->exe);
    std::vector<std::function<void()>> go;
    for (size_t i = 0; i < u.waiting.size();) {
        if (py_known(u.waiting[i].first)) {
            go.push_back(std::move(u.waiting[i].second));
            u.waiting.erase(u.waiting.begin() + static_cast<std::ptrdiff_t>(i));
        } else {
            ++i;
        }
    }
    for (const std::string& host : fetched)
        for (size_t i = 0; i < u.debug_waiting.size();) {
            if (u.debug_waiting[i].first == host) {
                go.push_back(std::move(u.debug_waiting[i].second));
                u.debug_waiting.erase(u.debug_waiting.begin() + static_cast<std::ptrdiff_t>(i));
            } else {
                ++i;
            }
        }
    for (std::function<void()>& then : go) then();
    if (!listed) return;
    // The list to choose from: as it is now first, then each one found.
    const std::string root = listed->first;
    std::vector<Candidate> all = std::move(listed->second);
    std::string now;
    // (Automatic: what it comes to now, where that is known; the one in use marked.)
    std::string automatic = "Automatic";
    {
        std::lock_guard lock(u.mu);
        if (const auto c = u.chosen.find(root); c != u.chosen.end()) now = c->second;
        if (const auto f = u.found.find(root); now.empty() && f != u.found.end() && !f->second.from.empty())
            automatic += ": " + f->second.from + (f->second.version.empty() ? std::string() : " " + f->second.version);
    }
    const char* home = SDL_getenv("HOME");
    std::vector<std::string> items{(now.empty() ? "\xE2\x9C\x93 " : "") + automatic};
    size_t at = 0;
    for (const Candidate& c : all) {
        std::string path = c.path;
        if (home && *home && !is_remote(root) && path.starts_with(std::string(home) + "/")) path = "~" + path.substr(std::strlen(home));
        if (c.path == now) at = items.size();
        const std::string mark = c.path == now ? "\xE2\x9C\x93 " : "";
        items.push_back(mark + "Python " + c.version + " \xC2\xB7 " + (c.path == "uv run python" ? std::string("uv run python") : c.name + (c.path == c.name ? std::string() : " \xC2\xB7 " + path)));
    }
    find_preview_item("Python for " + root.substr(root.find_last_of('/') + 1), std::move(items), at, nullptr, [this, root, all](int i) {
        if (i < 0) return;
        PyUi& v = *pyui_;
        {
            std::lock_guard lock(v.mu);
            if (i == 0) v.chosen.erase(root);
            else v.chosen[root] = all[static_cast<size_t>(i - 1)].path;
            // (Every folder that takes it looked at again.)
            for (const auto& [dir, r] : v.roots)
                if (r == root && v.asked.insert(dir).second) v.queue({PyUi::Job::kFind, dir, py_top(dir), true});
        }
        dirty_ = true;
    }, nullptr);
}

// Something changed on disk in a folder: the folders whose Python it may
// change are looked at again (a venv made or taken away, a subproject
// made); what is in a venv, with its interpreter asked again.
void App::py_heard(const std::string& dir) {
    if (!pyui_) return;
    PyUi& u = *pyui_;
    std::lock_guard lock(u.mu);
    for (const auto& [k, root] : u.roots) {
        const bool venv = under(dir, root + "/.venv") || under(dir, root + "/venv");
        if (!venv && dir != root && !(under(k, dir) && under(dir, root))) continue;
        if (u.asked.insert(k).second) u.queue({PyUi::Job::kFind, k, py_top(k), venv});
    }
}

void App::py_again(bool full) {
    if (!pyui_) return;
    PyUi& u = *pyui_;
    std::lock_guard lock(u.mu);
    std::set<std::string> dirs(u.failed.begin(), u.failed.end());
    for (const auto& [k, root] : u.roots) dirs.insert(k);
    u.failed.clear();
    if (full) u.debugpy_why.clear();
    for (const std::string& k : dirs)
        if (u.asked.insert(k).second) u.queue({PyUi::Job::kFind, k, py_top(k), full});
}

void App::py_pin() {
    if (!pyui_) return;
    {
        std::lock_guard lock(pyui_->mu);
        pyui_->pin = cfg_.python_interpreter;
    }
    py_again(true);
}

// The folder whose Python the status bar names: the Python file's in front's.
static std::string python_file_dir(const Doc& d, bool py) {
    const std::string& p = d.ed.path;
    if (!py || p.empty() || d.term) return {};  // (a notebook's: none, its callers say)
    return parent_of(is_remote(p) ? p : full_path(p));
}

std::string App::py_status(const Doc& d, bool* missing) {
    const std::string dir = python_file_dir(d, (!d.nb || nb_script(d)) && (d.lang == "python" || (d.lang.empty() && (d.ed.path.ends_with(".py") || d.ed.path.ends_with(".pyi")))));
    if (dir.empty()) return {};
    const std::optional<PyFound> f = py_known(dir);
    if (f && !f->missing.empty()) {  // (what would run it is not installed: said, in its place)
        if (missing) *missing = true;
        return f->missing;
    }
    if (!f || f->from.empty() || (f->from == "PATH" && f->version.empty())) return {};  // (not known, or nothing to say of it)
    std::string v = f->version;
    if (const size_t dot = v.find('.'); dot != std::string::npos) v = v.substr(0, v.find('.', dot + 1));  // (3.12, of 3.12.4)
    return "Python" + (v.empty() ? std::string() : " " + v) + (f->from == "PATH" ? std::string() : " (" + f->from + ")");
}

// The status bar's list (and the command's): the Pythons there are for the
// project of the file in front, to choose from; the one chosen is kept for
// it (in its session).
void App::py_choose() {
    const Doc& d = *pane_->doc;
    std::string dir = python_file_dir(d, (!d.nb || nb_script(d)) && (d.ed.path.ends_with(".py") || d.ed.path.ends_with(".pyi") || d.lang == "python"));
    if (dir.empty()) dir = build_root();
    if (dir.empty()) return;
    py_when(dir, [this, dir] {
        const std::optional<PyFound> f = py_known(dir);
        PyUi& u = *pyui_;
        std::lock_guard lock(u.mu);
        if (u.listing) return;
        u.listing = true;
        u.queue({PyUi::Job::kList, f ? f->root : dir, {}, true});
    });
    notify("Looking for Pythons\xE2\x80\xA6");
}

// The Pythons chosen for the folder's projects, in its session.
std::string App::py_session_text(const std::string& folder) {
    if (!pyui_) return {};
    std::lock_guard lock(pyui_->mu);
    std::string out;
    for (const auto& [root, command] : pyui_->chosen)
        if (under(root, folder) && (root + command).find_first_of("\t\n") == std::string::npos) out += "python\t" + root + "\t" + command + "\n";
    return out;
}

void App::py_session_take(const std::vector<std::pair<std::string, std::string>>& chosen) {
    if (chosen.empty()) return;
    PyUi& u = *py_ui();
    {
        std::lock_guard lock(u.mu);
        for (const auto& [root, command] : chosen) u.chosen[root] = command;
    }
    py_again(true);
}

// ---------------------------------------------------------------- debugpy

bool App::py_debug_ready(const std::string& dir, std::function<void()> then) {
    const std::optional<PyFound> f = py_known(dir);
    if (!f) {
        py_when(dir, std::move(then));
        return false;
    }
    if (f->debugpy) return true;
    PyUi& u = *pyui_;
    const std::string host = host_of(dir);
    // (Here, a copy fetched before is looked for at once: a file's stat.)
    const std::string copy = grammar_dir() + "/debugpy/" + kDebugpyVersion;
    const bool have = host.empty() && fs_kind(copy + "/debugpy/__init__.py") == 1;
    {
        std::lock_guard lock(u.mu);
        if (have) u.debugpy_at[host] = copy;
        if (u.debugpy_at.contains(host)) return true;
        // (One that could not be had is tried again, after a while: the network may be back.)
        if (u.debugpy_why.contains(host) && now_ns() - u.debugpy_why_ns[host] < 10'000'000'000ull) return true;
        if (u.fetching.insert(host).second) u.queue({PyUi::Job::kFetch, dir, f->exe.empty() ? std::string("python3") : f->exe, true});
    }
    u.debug_waiting.emplace_back(host, std::move(then));
    return false;
}

std::string App::py_adapter(const std::string& dir, std::string* python) {
    const std::optional<PyFound> f = py_known(dir);
    if (!f) {
        // (Not known yet: chosen by the shell, in the folder, as it would be.)
        *python = "py=$(cd " + sh_word(there_of(dir)) +
                  " 2>/dev/null && if [ -x .venv/bin/python ]; then echo \"$PWD/.venv/bin/python\"; "
                  "elif [ -x venv/bin/python ]; then echo \"$PWD/venv/bin/python\"; "
                  "elif [ -e uv.lock ] || grep -q -e uv_build -e '\\[tool\\.uv' pyproject.toml 2>/dev/null; then echo uv; fi); "
                  "if [ \"$py\" = uv ]; then exec uv run python -m debugpy.adapter; fi; "
                  "exec \"${py:-python3}\" -m debugpy.adapter";
        return *python;
    }
    *python = f->command;
    std::string copy;
    if (!f->debugpy) {
        std::lock_guard lock(pyui_->mu);
        if (const auto at = pyui_->debugpy_at.find(host_of(dir)); at != pyui_->debugpy_at.end()) copy = at->second;
    }
    return (copy.empty() ? std::string() : "PYTHONPATH=" + sh_word(copy) + "${PYTHONPATH:+:$PYTHONPATH}; export PYTHONPATH; ") + "exec " + f->command + " -m debugpy.adapter";
}

// Why blit's copy of debugpy could not be had for a machine ("ssh://host";
// "" here), as the end of a message ("" if it was had, or not wanted).
std::string App::py_debugpy_why(const std::string& remote) {
    if (!pyui_) return {};
    std::lock_guard lock(pyui_->mu);
    const auto why = pyui_->debugpy_why.find(remote.empty() ? std::string() : host_of(remote + "/"));
    return why == pyui_->debugpy_why.end() ? std::string() : ", and blit's copy could not be had: " + why->second;
}

// ---------------------------------------------------------------- for the tests

// Each folder asked about: the root it takes and its Python (from, the
// words that run it, the console's where they differ, its version, and
// "debugpy" where it has its own); then blit's copies of debugpy.
std::string App::py_dump() {
    if (!pyui_) return "none";
    PyUi& u = *pyui_;
    std::lock_guard lock(u.mu);
    std::vector<std::string> lines;
    for (const auto& [dir, root] : u.roots) {
        const auto f = u.found.find(root);
        if (f == u.found.end()) continue;
        const PyFound& p = f->second;
        lines.push_back(dir + " = " + root + " (" + p.from + ") " + p.command + (p.console != p.command ? " console " + p.console : "") + " " +
                        (p.version.empty() ? "?" : p.version) + (p.debugpy ? " debugpy" : ""));
    }
    for (const std::string& dir : u.failed) lines.push_back(dir + " = not reached");
    std::ranges::sort(lines);
    for (const auto& [host, at] : u.debugpy_at) lines.push_back("debugpy" + (host.empty() ? std::string() : "@" + host) + " " + at);
    for (const auto& [host, why] : u.debugpy_why) lines.push_back("debugpy" + (host.empty() ? std::string() : "@" + host) + ": " + why);
    std::string out;
    for (const std::string& l : lines) out += (out.empty() ? "" : " | ") + l;
    return out.empty() ? "none" : out;
}

// Until the workers have nothing left to do, and what they found is taken in (a minute at most).
void App::py_settle() {
    settle_until([&] { return !py_busy(); }, 60'000);
}

bool App::py_busy() const {
    if (!pyui_) return false;
    std::lock_guard lock(pyui_->mu);
    return pyui_->busy();
}

}  // namespace blit

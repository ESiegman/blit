#!/usr/bin/env python3
"""What a change may not do unsaid: .github/ci/change.py [BASE] [--event FILE] (or --test: itself)

Compares the files as they are, committed or not, with BASE (by default the
commit where this branch left origin/main), and fails for:

  - a name people use that is gone or means something else: a command, its
    keys, a setting or its default, a Lua function (one more argument that
    may be left out is no change), an option of the command line, a C
    function of the headers blit gives a project;
  - a test that is gone: one ctest ran, a case of a driven suite, a file of
    Lua tests, an input that crashed a fuzz target once;
  - what must never be public, in a line added, in any commit of the branch
    or its message, and in the pull request's own text (--event: GitHub's
    event file): a link to a chat session, a credential, your home folder or
    anybody's (/home/me, and the other made-up names of MADE_UP_HOMES, are
    nobody's), a word of your own list, and in the demos (docs/media) a link
    out of them;
  - a picture or another binary file (a recording, a capture) new or
    changed, until a commit says that somebody looked at it: no script can
    tell what is to be seen in one;
  - space at the end of a line, or before a tab.

Your own list is .git/info/private-words of your clone, a word a line (hosts,
people, projects; # before a remark): git never commits that file, and this
script says only which line of it was found.

All but a credential, a link to a session, your home folder and your words can
be meant. Then a commit of the branch says so, a line each,
the name as this script prints it (* stands for anything):

    On-purpose: command Show the old thing: Show the new thing does it all
    On-purpose: test find:*: the suite is now two, findfile and findtext
    On-purpose: picture docs/media/a.png: looked at, the demo project only
    On-purpose: home folder in tests/a_test.cpp: made up

Exit 0 when nothing is wrong, 1 when something is, 2 when it could not look
(no such BASE: a clone without its history). It cannot tell whether what is
left tests the change well, or whether the change is right.
"""

import fnmatch
import json
import os
import re
import subprocess
import sys
import tempfile

TOP = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


class CannotLook(Exception):
    pass


def git(*args, top=None):
    p = subprocess.run(["git", "-c", "core.quotepath=off", *args], cwd=top or TOP, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if p.returncode and not ("--check" in args and p.returncode == 2):  # (2: diff --check found some)
        raise CannotLook("git %s: %s" % (" ".join(args[:4]), p.stderr.decode("utf-8", "replace").strip()))
    return p.stdout.decode("utf-8", "replace")


class Tree:
    """The files of a commit, or (rev None) the folder's as they are."""

    def __init__(self, top, rev):
        self.top, self.rev = top, rev
        listed = git("ls-tree", "-r", "--name-only", rev, top=top) if rev else git("ls-files", "--cached", "--others", "--exclude-standard", top=top)
        self.files = [f for f in listed.splitlines() if rev or os.path.exists(os.path.join(top, f))]
        self.known = set(self.files)

    def read(self, path):
        if path not in self.known:
            return ""
        if self.rev:
            return git("show", "%s:%s" % (self.rev, path), top=self.top)
        with open(os.path.join(self.top, path), encoding="utf-8", errors="replace") as f:
            return f.read()

    def named(self, pattern):
        return [f for f in self.files if re.fullmatch(pattern, f)]


# ---- names people use


def split_args(text):
    """"a: string, t: table<string, string>" as its two arguments."""
    out, depth, at = [], 0, 0
    for i, c in enumerate(text):
        if c in "([{<":
            depth += 1
        elif c in ")]}" or (c == ">" and text[i - 1] != "-"):
            depth -= 1
        elif c == "," and depth == 0:
            out.append(text[at:i].strip())
            at = i + 1
    return [a for a in out + [text[at:].strip()] if a]


def lua_parts(sig):
    """A signature's arguments and what comes after them; None for a value's type."""
    if not sig.startswith("("):
        return None, sig
    depth = 0
    for i, c in enumerate(sig):
        depth += (c == "(") - (c == ")")
        if depth == 0:
            return split_args(sig[1:i]), sig[i + 1:]
    return None, sig


def same_lua(old, new):
    """Whether what called the old signature may call the new one."""
    (a, r), (b, s) = lua_parts(old), lua_parts(new)
    if a is None or b is None:
        return old == new
    return r == s and b[: len(a)] == a and all(re.match(r"\w+\?:|\.\.\.", x) for x in b[len(a):])


def same_keys(old, new):
    """Whether every key a command had still runs it, in each of the columns (menu, macOS, Linux)."""
    return all(set(re.findall(r"`+[^`]+`+", a)) <= set(re.findall(r"`+[^`]+`+", b)) for a, b in zip(old, new))


def equal(old, new):
    return old == new


def public(tree):
    """{name: (what it is now, how two of them compare, how to say it)}"""
    out = {}
    for m in re.finditer(r"^- `(blit[\w.:]*)(.*?)`(?: \(may be left out\))?: ", tree.read("docs/lua.md"), re.M):
        out["Lua " + m[1].rstrip(":")] = (m[2] if m[2] else m[1], same_lua, str)
    for row in re.findall(r"^\| (?!Command \|)(.*) \|$", tree.read("docs/commands.md").partition("Written by docs/generate.py")[2], re.M):
        cells = [c.strip() for c in re.split(r"(?<!\\)\|", row)]
        if len(cells) == 5:
            out["command " + cells[0]] = (tuple(cells[1:4]), same_keys, lambda c: " / ".join(x or "none" for x in c))
    for m in re.finditer(r"^-- blit\.opt\.([\w.]+) = (.*?)(?:\s+-- .*)?$", tree.read("init.example.lua"), re.M):
        out.setdefault("setting " + m[1], (m[2], equal, str))
    for f in re.findall(r'"(--[a-z][a-z0-9-]*)', tree.read("src/app/main.cpp")):
        out["option " + f] = ("", equal, str)
    for h in tree.named(r"src/editor/.*/blit_\w+\.h"):
        text = re.sub(r"/\*.*?\*/|//[^\n]*|^\s*#[^\n]*", " ", tree.read(h), flags=re.S | re.M)
        for m in re.finditer(r"(?:^|[;{}])\s*((?:[\w*]+\s+)*[\w*]*?\b(\w+)\s*\([^;{}]*\))\s*(?=;)", text):
            out["C " + m[2]] = (" ".join(m[1].split()), equal, str)
    return out


# ---- tests


def tests(tree):
    """What is tested, by name."""
    out = set()
    for f in tree.named(r"(.*/)?CMakeLists\.txt|fuzz/.*\.cmake"):
        for m in re.finditer(r"^\s*(?:add_test\(\s*NAME\s+([\w.-]+)[\s)]|blit_drive_test\((\w+))", tree.read(f), re.M):
            out.add("test " + (m[1] or m[2]))
    for f in tree.named(r"tests/drive/\w+\.py"):
        for n in re.findall(r"^def test_(\w+)", tree.read(f), re.M):
            out.add("test %s:%s" % (os.path.basename(f)[:-3], n))
    for f in tree.named(r"tests/lua/.*_test\.lua|fuzz/corpus/.+"):
        out.add("test " + f)
    return out


def gone_tests(old, new):
    """The tests that are nowhere now. (A case moved to another suite is still there.)"""
    cases = {n.partition(":")[2] for n in new if ":" in n}
    return sorted(n for n in old - new if n.partition(":")[2] not in cases or ":" not in n)


# ---- what must not be public

LEAKS = [
    ("a link to a chat session", re.compile(r"claude\.ai/(?:code|chat|share|project)/(?:[\w.-]+/)*[\w?=&-]{8,}", re.I)),
    ("a chat session's id", re.compile(r"^\s*(?:Claude-Session|Session-Id|Thread-Id)\s*:\s*\S{8,}|\b(?:cmsg|chan|session|sesn)_01[A-Za-z0-9]{16,}", re.I)),
    ("a credential", re.compile(r"\b(?:gh[pousr]_[A-Za-z0-9]{36,}|github_pat_\w{40,}|sk-ant-[\w-]{30,}|AKIA[0-9A-Z]{16}|xox[abpr]-[\w-]{20,})\b")),
]
HOME, OUT = "somebody's home folder", "a link out of a demo"
MEANT = {HOME: "home folder in ", OUT: "link in "}  # (what a commit calls those that may be meant)
MADE_UP = re.compile(r"EXAMPLE|0123456789|abcdefgh|(.)\1{7}|test", re.I)  # (a credential of a test's own)
KEY = re.compile(r"-----BEGIN (?:[A-Z]+ )?PRIVATE KEY-----")


# A home folder by its shape, and the names in the repository's tests and pages that are nobody's.
HOMES = re.compile(r"(?<![\w.~$)}\]-])(?:/(?:Users|home)/|[A-Za-z]:[\\/]{1,2}Users[\\/]{1,2})(\w[\w.-]*)")
MADE_UP_HOMES = set("a act ada alice ann ann2 bill bo bob build casey demo dev esp example fred jane kim lab me my name robin runner someone "
                    "u user user1 username x you _blitci _gitrunner node pi root ubuntu vscode linuxbrew public shared default "
                    "bin lib include documents downloads desktop library matlab".split())
LINK = re.compile(r"https?://([^/\s\"'<>)\]]+)", re.I)
NO_HOST = re.compile(r"(?:^|[.@])(?:localhost|example(?:\.(?:com|org|net))?|test|invalid)(?::\d+)?$|^127\.|^\[::1\]|^www\.w3\.org$", re.I)
DEMOS = "docs/media/"


def own_words(top):
    """(line, rule) of each word in the clone's own list (shared by its worktrees, never committed)."""
    at = os.path.join(top, git("rev-parse", "--git-path", "info/private-words", top=top).strip())
    if not os.path.exists(at):
        return []
    with open(at, encoding="utf-8", errors="replace") as f:
        words = [(n, l.strip()) for n, l in enumerate(f, 1)]
    return [(n, re.compile(r"(?<![A-Za-z0-9])%s(?![A-Za-z0-9])" % re.escape(w), re.I)) for n, w in words if w and not w.startswith("#")]


def shown(path, words=()):
    """A file's name as it may be printed: what it has that must not be public left out of it."""
    for rule in [r for _, r in LEAKS] + [r for _, r in words]:
        path = rule.sub("[left out]", path)
    return path


def leaks(line, path="", words=()):
    """What a line has that must not be public (never the thing itself: this goes into CI's log)."""
    out = ["a word of your list (.git/info/private-words, line %d)" % n for n, rule in words if rule.search(line)]
    for what, rule in LEAKS:
        for m in rule.finditer(line):
            if what != "a credential" or not MADE_UP.search(m[0]):
                out.append(what)
    if KEY.search(line) and not path.startswith("tests/"):
        out.append("a private key")
    home = os.path.expanduser("~")
    if home.count("/") >= 2 and not os.environ.get("CI") and re.search(re.escape(home) + r"(?![\w.-])", line):
        out.append("your home folder's path")
    elif any(m[1].rstrip(".-").lower() not in MADE_UP_HOMES for m in HOMES.finditer(line)):
        out.append(HOME)
    if path.startswith(DEMOS) and not path.endswith(".sh") and any(not NO_HOST.search(m[1]) for m in LINK.finditer(line)):
        out.append(OUT)
    return sorted(set(out))


def added(diff):
    """(file, line number, text) of each line a diff adds; a new file's name too, at line 0."""
    path, n = "", 0
    for l in diff.splitlines():
        if l.startswith("+++ "):
            path = l[6:].rstrip("\t") if l.startswith("+++ b/") else ""
            if path:
                yield path, 0, path
        elif l.startswith("@@"):
            n = int(re.search(r"\+(\d+)", l)[1])
        elif l.startswith("+"):
            yield path, n, l[1:]
            n += 1


PICTURE = re.compile(r"\.(?:png|jpe?g|gif|webp|bmp|tiff?|ico|icns|heic|svg)$", re.I)
GENERATED = "shaders/gen/"  # (shaders/build.sh --check holds them to their sources)


def to_look_at(top, base, new):
    """The pictures and other binary files that are new or changed since base, by the name a commit gives them."""
    out = set()
    kept = git("diff", "--numstat", "-z", "--no-renames", "--diff-filter=AMT", "--no-ext-diff", base, "--", top=top)
    for row in kept.split("\0"):
        if row.count("\t") >= 2:
            plus, _, path = row.split("\t", 2)
            out.add((path, plus == "-"))
    for path in git("ls-files", "-z", "--others", "--exclude-standard", top=top).split("\0"):
        if path in new.known and os.path.isfile(os.path.join(top, path)):
            with open(os.path.join(top, path), "rb") as f:
                out.add((path, b"\0" in f.read(8000)))
    return [("picture " if PICTURE.search(p) else "binary file ") + p for p, binary in sorted(out) if (binary or PICTURE.search(p)) and not p.startswith(GENERATED)]


# ---- all of it

SPACE = ["src", "shaders", "bench", "cmake", "packaging", ".github", "docs/*.md", "tests/*.py", "CMakeLists.txt", "*.md", ":!docs/research"]


def look(top, base, event=None):
    """What is wrong, a line each."""
    base = git("rev-parse", "--verify", base + "^{commit}", top=top).strip()
    log = git("log", "--format=%h%x00%B%x01", base + "..HEAD", top=top)
    commits = [c.strip().split("\0", 1) for c in log.split("\x01") if c.strip()]
    meant = [m for _, b in commits for m in re.findall(r"^On-purpose:\s*(.+?)\s*$", b, re.M)]

    def said(name):
        """Whether a commit says NAME: WHY (a name may have ": " in it)."""
        return any(why.strip() and fnmatch.fnmatchcase(name, pattern.replace("[", "[[]"))
                   for m in meant for i in [x.start() for x in re.finditer(": ", m)] for pattern, why in [(m[:i], m[i + 2:])])

    old, new = Tree(top, base), Tree(top, None)
    unsaid, bad = [], []
    a, b = public(old), public(new)
    for name in sorted(a):
        was, same, say = a[name]
        if name not in b:
            unsaid.append((name, "gone"))
        elif not same(was, b[name][0]):
            unsaid.append((name, "was %s, is %s" % (say(was), say(b[name][0]))))
    unsaid += [(n, "gone") for n in gone_tests(tests(old), tests(new))]
    words = own_words(top)
    unsaid += [(n, "new or changed: look at it for names, hosts, paths and keys") for n in to_look_at(top, base, new)]
    bad += ["%s: %s" % (shown(n, words), why) for n, why in unsaid if not said(n)]
    if bad:
        bad.append("(meant? A commit of this branch says so: \"On-purpose: NAME: WHY\", .github/ci/change.py)")

    def found(line, path):
        return [what for what in leaks(line, path, words) if what not in MEANT or not said(MEANT[what] + path)]

    seen = set()
    here = git("diff", "-U0", "--no-color", "--no-ext-diff", base, "--", top=top)
    for diff, when in ((here, ""), (git("log", "-p", "-U0", "--no-color", "--no-ext-diff", "--format=", base + "..HEAD", top=top), " (in a commit of this branch, which a pull request keeps)")):
        for path, n, line in added(diff):
            for what in found(line, path):
                if (path, what, line) not in seen:
                    seen.add((path, what, line))
                    bad.append("%s:%d: %s%s" % (shown(path, words), n, what, when))
    listed = git("ls-files", "--others", "--exclude-standard", top=top).splitlines()
    for path in listed:  # (new, and not added yet)
        for n, line in enumerate([path] + new.read(path).splitlines()):
            bad += ["%s:%d: %s" % (shown(path, words), n, what) for what in found(line, path)]
    for h, body in commits:
        bad += ["commit %s: %s" % (h, what) for l in body.splitlines() for what in leaks(l, words=words)]
    if event:
        with open(event, encoding="utf-8") as f:
            pr = json.load(f).get("pull_request") or {}
        text = "%s\n%s" % (pr.get("title") or "", pr.get("body") or "")
        bad += ["the pull request's text: " + what for l in text.splitlines() for what in leaks(l, words=words)]

    space = git("-c", "core.whitespace=blank-at-eol,space-before-tab", "diff", "--check", "--no-color", base, "--", *SPACE, top=top)
    bad += [l for l in space.splitlines() if re.match(r"[^+\s].*:\d+: ", l)]
    return bad


def main(argv):
    args = argv[1:]
    if args == ["--test"]:
        return test()
    event = None
    if "--event" in args:
        i = args.index("--event")
        event = args[i + 1]
        del args[i : i + 2]
    if len(args) > 1 or any(a.startswith("-") for a in args):
        print(__doc__.strip(), file=sys.stderr)
        return 2
    try:
        base = args[0] if args else git("merge-base", "HEAD", "origin/main").strip()
        bad = look(TOP, base, event)
    except (CannotLook, OSError, ValueError) as e:
        print("change.py could not look, so nothing is checked: %s" % e)
        return 2
    print("\n".join(bad) if bad else "nothing unsaid since %s" % base[:12])
    return 1 if bad else 0


def test():
    """Each rule on a repository made for it: what it must find, and what it must leave alone."""
    lua = "# Lua\n\n- `blit.run(name: string): boolean`: Runs.\n- `blit.opt: blit.opt`: Settings.\n"
    commands = "<!-- Written by docs/generate.py: x -->\n| Command | Menu | macOS | Linux | What it does |\n|---|---|---|---|---|\n| Go: a | `\\\\|` | `Cmd+P` | `Ctrl+P` | Goes. |\n| Stay | `\\s` | | | Stays. |\n"
    first = {
        "docs/lua.md": lua, "docs/commands.md": commands, "init.example.lua": "-- blit.opt.font.size = 13  -- its size\n",
        "src/app/main.cpp": 'if (a == "--clean") x();\n', "src/editor/cosim/blit_x.h": "/* f(); */\n#define A(x) x\nvoid cosim_wait(void);\nint cosim_n(int a,\n            int b);\n",
        "CMakeLists.txt": "  add_test(NAME find COMMAND a)\n  blit_drive_test(term PARTS 2)\n  # add_test(NAME never COMMAND a)\n",
        "tests/drive/term.py": "def test_one(t):\n    pass\n\n\ndef test_two(t):\n    pass\n", "tests/drive/other.py": "def test_three(t):\n    pass\n",
        "tests/lua/a_test.lua": "x\n", "fuzz/corpus/n/crash-1": "x\n", "src/a.cpp": "int a;\n",
    }
    token = "ghp_" + "Zq7Rk2Wm9Xc4Vb6Nj3Lp8Td5Hs1Fg0YuAeKo"
    link = "https://claude.ai/" + "code/session" + "_01AbCdEfGhIjKlMnOpQrStUv"
    folder, host = "/home/" + "jdoe7", "falcon-" + "lab3"
    secret = [token, folder, "jdoe7", host, host.upper()]
    words = "# hosts\n\n%s\n" % host
    failed = []

    def case(what, files, want, message="Work", event=None, commit=True, then=None, base="first", words=None):
        with tempfile.TemporaryDirectory(prefix="change-test-") as top:
            env = {"GIT_CONFIG_GLOBAL": "/dev/null", "GIT_CONFIG_NOSYSTEM": "1", "GIT_AUTHOR_NAME": "a", "GIT_AUTHOR_EMAIL": "a@example.com", "GIT_COMMITTER_NAME": "a", "GIT_COMMITTER_EMAIL": "a@example.com"}
            os.environ.update(env)

            def put(fs):
                for f, text in fs.items():
                    p = os.path.join(top, f)
                    if text is None:
                        os.remove(p)
                        continue
                    os.makedirs(os.path.dirname(p), exist_ok=True)
                    with open(p, "w") as o:
                        o.write(text)

            git("init", "-q", "-b", "main", top=top)
            put(first)
            git("add", "-A", top=top)
            git("commit", "-q", "-m", "first", top=top)
            git("tag", "first", top=top)
            if words is not None:
                with open(os.path.join(top, ".git", "info", "private-words"), "w") as o:
                    o.write(words)
            put(files)
            if commit:
                git("add", "-A", top=top)
                git("commit", "-q", "--allow-empty", "-m", message, top=top)
            if then:
                put(then)
                git("add", "-A", top=top)
                git("commit", "-q", "-m", "then", top=top)
            at = None
            if event is not None:
                at = os.path.join(top, ".git", "event.json")
                with open(at, "w") as o:
                    json.dump({"pull_request": {"title": "T", "body": event}}, o)
            try:
                got = look(top, base, at)
            except CannotLook:
                got = ["could not look"]
        got = [g for g in got if not g.startswith("(meant?")]
        if len(got) != len(want) or any(w not in g for w, g in zip(want, got)):
            failed.append("%s: expected %r, got %r" % (what, want, got))
        if any(w in g for g in got for w in secret):
            failed.append("%s: what was found is in what is said" % what)

    def lines(f, old, new):
        return {f: first[f].replace(old, new)}

    case("nothing", {"src/a.cpp": "int b;\n"}, [])
    case("a Lua function gone", lines("docs/lua.md", "- `blit.run(name: string): boolean`: Runs.\n", ""), ["Lua blit.run: gone"])
    case("one argument more, that may be left out", lines("docs/lua.md", "name: string", "name: string, o?: { a: string, b: string }"), [])
    case("one argument more", lines("docs/lua.md", "name: string", "name: string, n: integer"), ["Lua blit.run: was"])
    case("another result", lines("docs/lua.md", "): boolean", "): string"), ["Lua blit.run: was"])
    case("a command renamed", lines("docs/commands.md", "| Stay |", "| Wait |"), ["command Stay: gone"])
    case("a key lost", lines("docs/commands.md", "`Cmd+P`", "`Cmd+R`"), ["command Go: a: was"])
    case("a key more", lines("docs/commands.md", "`Cmd+P`", "`Cmd+R` or `Cmd+P`"), [])
    case("said, a name with a colon in it", lines("docs/commands.md", "`Cmd+P`", "`Cmd+R`"), [], "Work\n\nOn-purpose: command Go: a: the system has Cmd+P")
    case("said without why", lines("docs/commands.md", "`Cmd+P`", "`Cmd+R`"), ["command Go: a: was"], "Work\n\nOn-purpose: command Go: a: ")
    case("another one said", lines("docs/commands.md", "`Cmd+P`", "`Cmd+R`"), ["command Go: a: was"], "Work\n\nOn-purpose: command Stay: why")
    case("a default", lines("init.example.lua", "= 13", "= 14"), ["setting font.size: was 13, is 14"])
    case("a setting's words", lines("init.example.lua", "its size", "the size"), [])
    case("an option", {"src/app/main.cpp": "\n"}, ["option --clean: gone"])
    case("a C function", lines("src/editor/cosim/blit_x.h", "int b", "long b"), ["C cosim_n: was int cosim_n(int a, int b), is"])
    case("a test commented out", lines("CMakeLists.txt", "  add_test(NAME find", "  # add_test(NAME find"), ["test find: gone"])
    case("a suite and its cases", {"CMakeLists.txt": first["CMakeLists.txt"].replace("  blit_drive_test(term PARTS 2)\n", ""), "tests/drive/term.py": None}, ["test term: gone", "test term:one: gone", "test term:two: gone"])
    case("the same, said", {"CMakeLists.txt": first["CMakeLists.txt"].replace("  blit_drive_test(term PARTS 2)\n", ""), "tests/drive/term.py": None}, [], "W\n\nOn-purpose: test term*: no terminal")
    case("a case moved to another suite", {"tests/drive/term.py": "def test_one(t):\n    pass\n", "tests/drive/other.py": first["tests/drive/other.py"] + "\n\ndef test_two(t):\n    pass\n"}, [])
    case("a Lua test, a crash's input", {"tests/lua/a_test.lua": None, "fuzz/corpus/n/crash-1": None}, ["test fuzz/corpus/n/crash-1: gone", "test tests/lua/a_test.lua: gone"])
    case("a credential", {"src/a.cpp": 'auto t = "%s";\n' % token}, ["src/a.cpp:1: a credential"])
    case("a credential not committed", {"src/a.cpp": 'auto t = "%s";\n' % token}, ["src/a.cpp:1: a credential"], commit=False)
    case("a credential in a new file, not added", {"src/n.cpp": '\nauto t = "%s";\n' % token}, ["src/n.cpp:2: a credential"], commit=False)
    case("a credential taken out again", {"src/a.cpp": 'auto t = "%s";\n' % token}, ["src/a.cpp:1: a credential (in a commit"], then={"src/a.cpp": "int a;\n"})
    case("a made-up one", {"tests/a_test.cpp": '"ghp_0123456789abcdefghijABCDEFGHIJ012345", "AKIAIOSFODNN7EXAMPLE", "-----BEGIN ' + 'EC PRIVATE KEY-----"\n'}, [])
    case("a private key", {"src/k.pem": "-----BEGIN " + "PRIVATE KEY-----\n"}, ["src/k.pem:1: a private key"])
    case("a session's link in a message", {}, ["a link to a chat session"], "Work\n\nSee " + link.replace("session" + "_01AbCdEfGhIjKlMnOpQrStUv", "abcdefgh-1234"))
    case("a session's trailer", {}, ["a chat session's id"], "Work\n\nClaude-Session" + ": abcdefgh-1234")
    case("a session's link in the pull request", {}, ["the pull request's text: a chat session's id", "the pull request's text: a link to"], event="Body\n" + link)
    case("a clean pull request", {}, [], event="See docs, and never a claude.ai/code/... link")
    case("space at a line's end", {"src/a.cpp": "int a; \n"}, ["src/a.cpp:1: trailing whitespace"])
    case("space in a test's data", {"tests/data/a.txt": "a \n"}, [])
    case("no such base", {}, ["could not look"], base="0123456789012345678901234567890123456789")

    case("somebody's home folder", {"src/a.cpp": '"%s/x"\n' % folder}, ["src/a.cpp:1: somebody's home folder"])
    case("one of Windows", {"docs/a.md": "C:" + "\\Users\\" + "jdoe7\\x\n"}, ["docs/a.md:1: somebody's home folder"])
    case("made-up homes, and what is none", {"src/a.cpp": '"/home/me/x /Users/ann/y C:\\Users\\kim" + "/home/bin" + dir + x/home/zed\n'}, [])
    case("one that is meant", {"tests/a.cpp": folder + "\n"}, [], "W\n\nOn-purpose: home folder in tests/a.cpp: made up")
    case("one in a message", {}, ["commit ", ], "Work\n\nSee " + folder)
    case("one in the pull request", {}, ["the pull request's text: somebody's home folder"], event="Body " + folder)
    case("a host of the clone's own list", {"src/a.cpp": "x\nssh %s\n" % host.upper()}, ["src/a.cpp:2: a word of your list (.git/info/private-words, line 3)"], words=words)
    case("it in a file's name and in a longer word", {"src/%s.txt" % host: "my%s0\n" % host}, ["src/[left out].txt:0: a word of your list"], words=words)
    case("the same, not added yet", {"src/%s.txt" % host: "x\n"}, ["src/[left out].txt:0: a word of your list"], commit=False, words=words)
    case("it in a message and the pull request", {}, ["a word of your list", "the pull request's text: a word of your list"], "On " + host, event=host, words=words)
    case("it said to be meant: never", {"src/a.cpp": host + "\n"}, ["src/a.cpp:1: a word", "a word"], "W\n\nOn-purpose: word in src/a.cpp: " + host, words=words)
    case("no list", {"src/a.cpp": host + "\n"}, [])
    picture = {"docs/a.png": "\x89PNG\0\0", "tests/b.trace": "a\0b"}
    case("a picture and a recording", picture, ["picture docs/a.png: new or changed", "binary file tests/b.trace: new or changed"])
    case("the same, not added yet", picture, ["picture docs/a.png: new", "binary file tests/b.trace: new"], commit=False)
    case("both looked at", picture, [], "W\n\nOn-purpose: picture docs/*.png: looked at, the demo\nOn-purpose: binary file tests/b.trace: made by hand")
    case("one put in and taken out again", {"docs/a.png": "\0"}, [], then={"docs/a.png": None})
    case("what the shaders' build writes", {"shaders/gen/a.spv": "\0"}, [])
    case("a link out of a demo", {"docs/media/demo/a.md": "https://example.com/x http://localhost:80/ https://blit." + "dev/x\n"}, ["docs/media/demo/a.md:1: a link out of a demo"])
    case("links that go nowhere, or are no demo's", {"docs/media/demo/a.md": "https://example.com/x http://localhost:80/\n", "docs/b.md": "https://blit." + "dev\n"}, [])

    ci = os.environ.pop("CI", None)
    home = os.path.expanduser("~")
    if home.count("/") >= 2:
        case("one's home folder", {"src/a.cpp": '"%s/x"\n' % home}, ["src/a.cpp:1: your home folder's path"])
    if ci is not None:
        os.environ["CI"] = ci
    for f in failed:
        print("change.py: " + f, file=sys.stderr)
    if not failed:
        print("change.py: as it should")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))

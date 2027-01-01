#!/usr/bin/env python3
"""A stand-in for Jujutsu (jj), for tests/drive/jj.py: a small repository
that really is one. Its changes, bookmarks and operations are kept in
.jj/repo/fake.json, the files are taken into the change at every command, and
the commands blit runs do to them what jj 0.48 does and print what it prints.
What prints with a template is told apart by a word of the template
(src/editor/jj.cpp has them); of revsets it knows those blit makes.

(It is started eight times for each look blit takes: what only some commands
need is imported by them.)

A server is a folder: its bookmarks and changes in fake.json there.
FAKE_JJ_VERSION is the version it says it is. BLIT_TEST_JJ=/path/to/jj runs
the same tests with a real one instead.
"""

import hashlib
import json
import os
import re
import sys
import time

ROOT_ID = "0" * 40
SEP, REC, END = "\x1f", "\x1e", "\x1d"


class Stop(Exception):
    pass


def fail(text):
    raise Stop("Error: " + text + "\n")


def load(path):
    with open(path) as f:
        return json.load(f)


def save(path, what):
    tmp = "%s.%d" % (path, os.getpid())
    with open(tmp, "w") as f:
        json.dump(what, f)
    os.replace(tmp, path)


def letters(seed):
    """A change's id: 32 letters from k to z."""
    return "".join("zyxwvutsrqponmlk"[int(c, 16)] for c in hashlib.sha256(seed.encode()).hexdigest()[:32])


# ---------------------------------------------------------------- the repository

# A view is what an operation leaves: commits (id: change, parents, desc,
# files, time, author, seq), heads, wc, bookmarks, remotes (server: {bookmark:
# id}), tags, tracked ("name@server").


class Repo:
    def __init__(self, root):
        self.root = root
        self.file = os.path.join(root, ".jj", "repo", "fake.json")
        self.all = load(self.file)
        self.v = json.loads(json.dumps(self.all["views"][self.all["ops"][-1]["id"]]))

    def commit_id(self, c):
        return hashlib.sha1(json.dumps([c["change"], c["parents"], c["desc"], c["files"], c["seq"]], sort_keys=True).encode()).hexdigest()

    def put(self, change, parents, desc, files, seq=None):
        self.v["seq"] += 1
        c = {"change": change, "parents": parents, "desc": desc, "files": files, "time": int(time.time()), "author": "Ada", "seq": seq or self.v["seq"]}
        i = self.commit_id(c)
        self.v["commits"][i] = c
        return i

    def op(self, what, snapshot=False, attrs=""):
        """What was done, with the view as it is now after it."""
        self.tidy()
        parent = self.all["ops"][-1]["id"] if self.all["ops"] else ""
        if parent and self.v == self.all["views"][parent]:
            return
        i = hashlib.sha512((parent + what + str(len(self.all["ops"]))).encode()).hexdigest()
        self.all["ops"].append({"id": i, "parent": parent, "what": what, "snapshot": snapshot, "time": int(time.time()), "attrs": attrs})
        self.all["views"][i] = json.loads(json.dumps(self.v))
        save(self.file, self.all)
        heads = os.path.join(self.root, ".jj", "repo", "op_heads", "heads")
        os.makedirs(heads, exist_ok=True)
        for old in os.listdir(heads):
            os.remove(os.path.join(heads, old))
        open(os.path.join(heads, i), "w").close()

    def ancestors(self, of):
        seen, todo = set(), [i for i in of if i != ROOT_ID]
        while todo:
            i = todo.pop()
            if i in seen or i == ROOT_ID:
                continue
            seen.add(i)
            todo += self.v["commits"][i]["parents"]
        return seen

    def visible(self):
        """(A server's version of a change made again here is not.)"""
        v = self.v
        servers = [i for s, r in v["remotes"].items() for n, i in r.items() if n + "@" + s not in v["tracked"]]
        return self.ancestors(v["heads"] + [v["wc"]] + list(v["bookmarks"].values()) + servers + list(v["tags"].values()))

    def tidy(self):
        seen = self.visible()
        keep = seen | self.ancestors([i for r in self.v["remotes"].values() for i in r.values()])
        self.v["commits"] = {i: c for i, c in self.v["commits"].items() if i in keep}
        parents = {p for i in seen for p in self.v["commits"][i]["parents"]}
        self.v["heads"] = sorted(i for i in seen if i not in parents)

    def immutable(self):
        v = self.v
        tops = list(v["tags"].values())
        for r, marks in v["remotes"].items():
            tops += [i for n, i in marks.items() if n in ("main", "master") or n + "@" + r not in v["tracked"]]
        return self.ancestors(tops)

    def tree(self, i):
        return {} if i == ROOT_ID else self.v["commits"][i]["files"]

    def merged(self, ids):
        """The files of several commits together."""
        out = self.tree(ids[0])
        for other in ids[1:]:
            common = self.ancestors([ids[0]]) & self.ancestors([other])
            base = max(common, key=lambda i: self.v["commits"][i]["seq"]) if common else ROOT_ID
            out = merge(self.tree(base), out, self.tree(other))
        return out

    def parent_tree(self, i):
        return self.merged(self.v["commits"][i]["parents"])

    def replace(self, moved, dropped=()):
        """Commits made again as others (old: new): what is on them follows,
        and so do bookmarks and the working copy. One dropped has its
        parents in its place."""
        v = self.v
        moved = dict(moved)
        to = lambda i: moved.get(i, i)
        for i in sorted(v["commits"], key=lambda i: v["commits"][i]["seq"]):
            c = v["commits"][i]
            if i in moved or i in moved.values():
                continue
            parents = []
            for p in c["parents"]:
                for q in dropped_parents(v, p, dropped):
                    if to(q) not in parents:
                        parents.append(to(q))
            if parents == c["parents"] or i in dropped:
                continue
            files = merge(self.parent_tree(i), self.merged(parents), c["files"])
            moved[i] = self.put(c["change"], parents, c["desc"], files)
        go = lambda i: to(dropped_parents(v, i, dropped)[0])
        v["bookmarks"] = {n: go(i) for n, i in v["bookmarks"].items()}
        v["heads"] = [go(i) for i in v["heads"]]
        if v["wc"] in dropped:
            v["wc"] = self.put(letters("new" + str(v["seq"])), [go(v["wc"])], "", dict(self.tree(go(v["wc"]))))
        else:
            v["wc"] = to(v["wc"])

    def rewrite(self, i, **what):
        c = self.v["commits"][i]
        new = self.put(c["change"], what.get("parents", c["parents"]), what.get("desc", c["desc"]), what.get("files", c["files"]))
        self.replace({i: new})
        return new

    # The folder.

    def on_disk(self):
        out = {}
        ignored = []
        try:
            with open(os.path.join(self.root, ".gitignore")) as f:
                ignored = [l.strip().strip("/") for l in f if l.strip()]
        except OSError:
            pass
        for d, dirs, files in os.walk(self.root):
            dirs[:] = [x for x in dirs if x not in (".jj", ".git")]
            for n in files:
                p = os.path.relpath(os.path.join(d, n), self.root)
                if (n in ignored or p in ignored) and p not in self.tree(self.v["wc"]):
                    continue
                with open(os.path.join(d, n), encoding="utf-8", errors="surrogateescape", newline="") as f:
                    out[p] = f.read()
        return out

    def snapshot(self):
        files = self.on_disk()
        out = set(self.v.get("untracked", []))
        self.v["untracked"] = sorted(p for p in out if p in files)
        files = {p: t for p, t in files.items() if p not in out}
        if files != self.tree(self.v["wc"]):
            self.rewrite(self.v["wc"], files=files)
            self.op("snapshot working copy", True)

    def check_out(self, was):
        now = self.tree(self.v["wc"])
        for p in was:
            if p not in now and os.path.exists(os.path.join(self.root, p)):
                os.remove(os.path.join(self.root, p))
        for p, text in now.items():
            if was.get(p) != text:
                full = os.path.join(self.root, p)
                os.makedirs(os.path.dirname(full), exist_ok=True)
                with open(full, "w", encoding="utf-8", errors="surrogateescape", newline="") as f:
                    f.write(text)

    def leave(self, i):
        """The working copy moved off a change: gone with it, if nothing is in it."""
        v = self.v
        if i in v["commits"] and i != v["wc"] and self.empty(i) and not v["commits"][i]["desc"] and len(v["commits"][i]["parents"]) == 1:
            if not any(i in c["parents"] for c in v["commits"].values()) and i not in v["bookmarks"].values():
                parents = v["commits"].pop(i)["parents"]
                v["heads"] = [h for h in v["heads"] if h != i] + parents

    def empty(self, i):
        return self.tree(i) == self.parent_tree(i)

    # Revisions.

    def one(self, rev):
        v = self.v
        rev = rev.strip()
        if m := re.fullmatch(r"(?:latest|exactly)\((.*), 1\)", rev):
            return self.one(m[1])
        if rev.endswith("-") and rev[:-1] == "@":
            p = v["commits"][v["wc"]]["parents"]
            if len(p) != 1:
                fail("Revset `%s` resolved to more than one revision" % rev)
            return p[0]
        if rev == "@":
            return v["wc"]
        name = re.sub(r'"((?:[^"\\]|\\.)*)"', lambda m: re.sub(r"\\(.)", r"\1", m[1]), rev)
        if name in v["bookmarks"]:
            return v["bookmarks"][name]
        if name in v["tags"]:
            return v["tags"][name]
        n, at, r = name.rpartition("@")
        if at and n in v["remotes"].get(r, {}):
            return v["remotes"][r][n]
        if m := re.fullmatch(r'description\(substring:"?(.*?)"?\)', rev):
            found = [i for i in self.visible() if m[1] in v["commits"][i]["desc"]]
            if len(found) != 1:
                fail("Revset `%s` resolved to %s" % (rev, "more than one revision" if found else "no revisions"))
            return found[0]
        found = [i for i in self.visible() if i.startswith(name) or v["commits"][i]["change"].startswith(name)] if name else []
        if len(found) != 1:
            fail("Revision `%s` doesn't exist" % rev)
        return found[0]

    def several(self, revset):
        v = self.v
        revset = revset.removesuffix(" ~ root()")
        revset = revset[1:-1] if revset.startswith("(") else revset
        find = None
        if m := re.fullmatch(r"\((.*)\) & \(description\(substring-i:(\"(?:[^\"\\]|\\.)*\")\).*\)", revset):
            revset, find = m[1], json.loads(m[2])
        if revset == "all()":
            out = self.visible()
        elif revset == "::(mutable() | @)":
            out = self.ancestors((self.visible() - self.immutable()) | {v["wc"]})
        elif revset.startswith("::("):
            out = self.ancestors([self.one(revset[3:-1])])
        elif revset == "::@":
            out = self.ancestors([v["wc"]])
        else:
            out = {self.one(revset)}
        if find is not None:
            has = lambda i: find.lower() in v["commits"][i]["desc"].lower() or find.lower() in v["commits"][i]["author"].lower()
            touched = lambda i: self.tree(i).get(find) != self.parent_tree(i).get(find)
            out = {i for i in out if has(i) or touched(i)}
        return sorted(out, key=lambda i: -v["commits"][i]["seq"])

    def short(self, i):
        return self.v["commits"][i]["change"][:8]

    def marks(self, i):
        c = self.v["commits"][i]
        return ("w" if i == self.v["wc"] else "") + ("i" if i in self.immutable() else "") + ("e" if self.empty(i) else "") + ("c" if any(conflicted(t) for t in c["files"].values()) else "")

    def said(self, i):
        """A commit as jj names one: its change, its commit, its first line."""
        c = self.v["commits"][i]
        return "%s %s %s" % (self.short(i), i[:8], c["desc"].split("\n")[0] or "(no description set)")


def dropped_parents(v, i, dropped):
    if i not in dropped:
        return [i]
    out = []
    for p in v["commits"][i]["parents"]:
        out += dropped_parents(v, p, dropped)
    return out


def conflicted(text):
    return any(l.startswith("<<<<<<< ") for l in text.split("\n"))


def merge(base, ours, theirs):
    """Three trees into one, a file changed on both sides with git's own merge."""
    out = {}
    for p in sorted(set(ours) | set(theirs)):
        b, o, t = base.get(p), ours.get(p), theirs.get(p)
        got = o if t == b or o == t else t if o == b else both(b or "", o or "", t or "")
        if got is not None:
            out[p] = got
    return out


def both(base, ours, theirs):
    import subprocess
    import tempfile

    with tempfile.TemporaryDirectory() as d:
        names = []
        for n, text in (("ours", ours), ("base", base), ("theirs", theirs)):
            names.append(os.path.join(d, n))
            with open(names[-1], "w", encoding="utf-8", errors="surrogateescape", newline="") as f:
                f.write(text)
        r = subprocess.run(["git", "merge-file", "-p", "--diff3", "-L", "the side it is on", "-L", "before", "-L", "its own"] + names, stdout=subprocess.PIPE, cwd=d)
        return r.stdout.decode("utf-8", "surrogateescape")


# ---------------------------------------------------------------- printing


def changed(was, now):
    """The files that differ, each with jj's letter; one moved whole is one."""
    gone = [p for p in was if p not in now]
    out = []
    for p in sorted(now):
        if p in was:
            if was[p] != now[p]:
                out.append(("M", p, p))
        else:
            old = next((g for g in gone if was[g] == now[p] and now[p]), None)
            if old:
                gone.remove(old)
            out.append(("R", old, p) if old else ("A", p, p))
    return sorted(out + [("D", p, p) for p in gone], key=lambda x: x[2])


def git_diff(was, now, only=None, context=3):
    import difflib

    out = ""
    for letter, a, b in changed(was, now):
        if only and a not in only and b not in only:
            continue
        old, new = was.get(a, ""), now.get(b, "")
        out += "diff --git a/%s b/%s\n" % (a, b)
        if letter == "A":
            out += "new file mode 100644\n"
        if letter == "D":
            out += "deleted file mode 100644\n"
        if letter == "R":
            out += "rename from %s\nrename to %s\n" % (a, b)
            continue
        ids = [hashlib.sha1(x.encode("utf-8", "surrogateescape")).hexdigest()[:10] for x in (old, new)]
        out += "index %s..%s%s\n" % (ids[0] if letter != "A" else "0" * 10, ids[1] if letter != "D" else "0" * 10, " 100644" if letter == "M" else "")
        if "\0" in old + new:
            out += "Binary files %s and %s differ\n" % ("a/" + a if letter != "A" else "/dev/null", "b/" + b if letter != "D" else "/dev/null")
            continue
        split = lambda s: re.findall(r"[^\n]*\n|[^\n]+$", s)
        names = ("a/" + a if letter != "A" else "/dev/null", "b/" + b if letter != "D" else "/dev/null")
        for l in difflib.unified_diff(split(old), split(new), *names, n=context):
            l = l.replace("\t\n", "\n") if l.startswith(("---", "+++")) else l
            out += l if l.endswith("\n") else l + "\n\\ No newline at end of file\n"
    return out


def stat(was, now):
    out, plus, minus, files = "", 0, 0, 0
    for _, a, b in changed(was, now):
        d = [l for l in git_diff({a: was[a]} if a in was else {}, {b: now[b]} if b in now else {}).split("\n") if not l.startswith(("+++", "---"))]
        p, m = sum(l.startswith("+") for l in d), sum(l.startswith("-") for l in d)
        out += "%s | %d %s\n" % (b, p + m, "+" * p + "-" * m)
        plus, minus, files = plus + p, minus + m, files + 1
    return out + "%d file%s changed, %d insertion%s(+), %d deletion%s(-)\n" % (files, "s"[files == 1 :], plus, "s"[plus == 1 :], minus, "s"[minus == 1 :])


def heading(r, i):
    c = r.v["commits"][i]
    date = time.strftime("%a %b %d %H:%M:%S %Y %z", time.localtime(c["time"]))
    text = "".join("    " + l + "\n" for l in (c["desc"] or "(no description set)").rstrip("\n").split("\n"))
    return "commit %s\nChange: %s\n%sAuthor: %s <ada@example.invalid>\nDate:   %s\n\n%s\n" % (i, c["change"], "Conflict: yes\n" if "c" in r.marks(i) else "", c["author"], date, text)


def paths_of(args):
    return [json.loads(a[len("root-file:") :]) for a in args if a.startswith("root-file:")]


def option(args, *names, many=False):
    """An option's value, taken out of the arguments."""
    got = []
    k = 0
    while k < len(args):
        a = args[k]
        n, eq, val = a.partition("=")
        if a in names and not a.startswith("--") or a in names and not eq:
            got.append(args[k + 1])
            del args[k : k + 2]
        elif eq and n in names:
            got.append(val)
            del args[k]
        else:
            k += 1
    return got if many else got[-1] if got else None


def flag(args, name):
    if name in args:
        args.remove(name)
        return True
    return False


# ---------------------------------------------------------------- the commands


def start(args):
    flag(args, "--colocate")
    root = os.path.abspath(args[0] if args else ".")
    os.makedirs(os.path.join(root, ".jj", "repo"), exist_ok=True)
    with open(os.path.join(root, ".jj", ".gitignore"), "w") as f:
        f.write("/*\n")
    if not os.path.isdir(os.path.join(root, ".git")):
        os.system("git init -q '%s'" % root)
    v = {"commits": {}, "heads": [], "wc": ROOT_ID, "bookmarks": {}, "remotes": {}, "tags": {}, "tracked": [], "servers": {}, "seq": 0, "untracked": []}
    save(os.path.join(root, ".jj", "repo", "fake.json"), {"ops": [{"id": "0" * 128, "parent": "", "what": "", "snapshot": False, "time": 0, "attrs": ""}], "views": {"0" * 128: v}})
    r = Repo(root)
    r.v["wc"] = r.put(letters(root), [ROOT_ID], "", {})
    r.op("add workspace 'default'")
    return ""


def log(r, args):
    template = option(args, "-T") or ""
    most = int(option(args, "-n") or 0)
    revset = option(args, "-r") or "::(mutable() | @)"
    v = r.v
    if "status_char" in template:
        i = v["wc"]
        c = v["commits"][i]
        files = REC.join(SEP.join(x) for x in changed(r.parent_tree(i), c["files"]))
        conflicts = REC.join(p for p, t in sorted(c["files"].items()) if conflicted(t))
        return SEP.join([r.short(i), i, " ".join(c["parents"]), r.marks(i), c["desc"]]) + REC + files + END + conflicts
    if template == "commit_id":
        return r.one(revset)
    if "heads(" in revset:
        near = {i for i in r.ancestors([v["wc"]]) if i in v["bookmarks"].values()}
        tops = [i for i in near if not any(i != j and i in r.ancestors([j]) for j in near)]
        return "".join(n + "\n" for i in sorted(tops, key=lambda i: -v["commits"][i]["seq"]) for n in sorted(v["bookmarks"]) if v["bookmarks"][n] == i)
    if "--git" in args:  # a file's history
        paths, out = paths_of(args), ""
        for i in r.several("::@"):
            if d := git_diff(r.parent_tree(i), r.tree(i), paths):
                out += "\n" + heading(r, i) + d
        return out
    out = ""
    for i in r.several(revset)[: most or None]:
        c = v["commits"][i]
        refs = ["HEAD -> @"] if i == v["wc"] else []
        refs += ["bookmark: " + n for n in sorted(v["bookmarks"]) if v["bookmarks"][n] == i]
        refs += ["remote: %s@%s" % (n, s) for s in sorted(v["remotes"]) for n, j in sorted(v["remotes"][s].items()) if j == i and not (v["bookmarks"].get(n) == i and n + "@" + s in v["tracked"])]
        refs += ["tag: " + n for n in sorted(v["tags"]) if v["tags"][n] == i]
        out += SEP.join([r.short(i), c["author"], str(c["time"]), c["desc"].split("\n")[0], i, " ".join(c["parents"]), ", ".join(refs), r.marks(i)]) + REC
    return out


def bookmarks(r):
    v, out = r.v, ""
    names = sorted(set(v["bookmarks"]) | {n for m in v["remotes"].values() for n in m})
    for n in names:
        here = v["bookmarks"].get(n)
        if here:
            out += SEP.join([n, "", "p", "", here]) + "\n" + SEP.join([n, "git", "pt", "0 0", here]) + "\n"
        for s, marks in sorted(v["remotes"].items()):
            if n in marks:
                tracked = n + "@" + s in v["tracked"]
                a, b = r.ancestors([marks[n]]), r.ancestors([here] if here else [])
                out += SEP.join([n, s, "pt" if tracked else "p", "%d %d" % (len(a - b), len(b - a)) if tracked else "", marks[n]]) + "\n"
    return out


def annotate(r, args):
    import difflib

    path = os.path.normpath(args[-1])
    i = r.one(option(args, "-r") or "@")
    if path not in r.tree(i):
        fail("No such path: " + path)
    split = lambda s: re.findall(r"[^\n]*\n|[^\n]+$", s)
    lines = [[None, n, l] for n, l in enumerate(split(r.tree(i)[path]))]
    at = {k: k for k in range(len(lines))}  # (line in this commit's version: which of the lines)
    while True:
        parents = r.v["commits"][i]["parents"]
        up = parents[0]
        now, was = split(r.tree(i)[path]), split(r.tree(up).get(path, ""))
        same = {b + k: a + k for a, b, n in difflib.SequenceMatcher(None, was, now, False).get_matching_blocks() for k in range(n)}
        for k, which in at.items():
            if k not in same:
                lines[which][:2] = [i, k]
        at = {same[k]: which for k, which in at.items() if k in same}
        if not at:
            break
        i = up
    out = ""
    for j, n, text in lines:
        c = r.v["commits"][j]
        out += SEP.join([j, c["author"], str(c["time"]), c["desc"].split("\n")[0], " ".join(c["parents"]), str(n + 1), text])
    return out


def diff(r, args):
    template = option(args, "-T")
    a, b = option(args, "--from"), option(args, "--to")
    context = int(option(args, "--context") or 3)
    rev = option(args, "-r")
    if a:
        if m := re.fullmatch(r"fork_point\(\((.*)\) \| @\)", a):
            common = r.ancestors([r.one(m[1])]) & r.ancestors([r.v["wc"]])
            a = max(common, key=lambda i: r.v["commits"][i]["seq"])
        was, now = r.tree(find(r, a)), r.tree(find(r, b or "@"))
    else:
        i = r.one(rev or "@")
        was, now = r.parent_tree(i), r.tree(i)
    if template:
        return "".join(x[1] + SEP + x[2] + SEP for x in changed(was, now))
    return (stat(was, now) if "--stat" in args else "") + git_diff(was, now, paths_of(args), context)


def find(r, rev):
    """A revision, one no longer in sight too, by its commit's whole id."""
    if len(rev) == 40:
        for view in r.all["views"].values():
            if rev in view["commits"]:
                r.v["commits"].setdefault(rev, view["commits"][rev])
                return rev
    return r.one(rev)


def write(r, name, args, line):
    """The commands that change the repository: what to call it in the log."""
    v, wc = r.v, r.v["wc"]
    c = v["commits"][wc]
    immutable = r.immutable()

    def mine(i):
        if i in immutable or i == ROOT_ID:
            fail("Commit %s is immutable\nHint: Could not modify commit: %s" % (i[:12], r.said(i) if i != ROOT_ID else "root()"))
        return i

    if name in ("describe", "commit"):
        text = option(args, "--message", "-m")
        text = text + "\n" if text else ""
        i = r.rewrite(mine(wc), desc=text)
        if name == "commit":
            v["wc"] = r.put(letters("new" + str(v["seq"])), [i], "", dict(r.tree(i)))
        return ("commit " if name == "commit" else "describe commit ") + wc
    if name == "new":
        text = option(args, "--message", "-m")
        parents = [r.one(a) for a in args] or [wc]
        v["wc"] = r.put(letters("new" + str(v["seq"])), parents, text + "\n" if text else "", dict(r.merged(parents)))
        v["heads"].append(wc)
        r.leave(wc)
        return "new empty commit"
    if name == "edit":
        i = mine(r.one(args[0]))
        v["wc"] = i
        v["heads"].append(wc)
        r.leave(wc)
        return "edit commit " + i
    if name == "squash":
        paths = paths_of(args)
        i = mine(r.one(option(args, "-r") or "@"))
        s = v["commits"][i]
        up = mine(s["parents"][0])
        was, now = r.tree(up), r.tree(i)
        files = {p: t for p, t in was.items() if (paths and p not in paths) or p in now}
        files.update({p: t for p, t in now.items() if not paths or p in paths})
        desc = v["commits"][up]["desc"]
        whole = files == now
        if whole and s["desc"]:
            desc = desc + ("\n" if desc else "") + s["desc"]
        new = r.put(v["commits"][up]["change"], v["commits"][up]["parents"], desc, files)
        if whole and i == wc:
            r.replace({up: new}, [i])
        elif whole:
            r.replace({up: new}, [i])
        else:
            rest = r.put(s["change"], [new], s["desc"], now)
            r.replace({up: new, i: rest})
        return "squash commits into " + up
    if name == "abandon":
        i = mine(r.one(args[0]))
        r.replace({}, [i])
        return "abandon commit " + i
    if name == "rebase":
        onto = r.one(option(args, "--onto", "-d", "-o"))
        own = r.ancestors([r.one(option(args, "-b"))]) - r.ancestors([onto])
        tops = [i for i in own if not set(v["commits"][i]["parents"]) & own]
        moved = {}
        for i in tops:
            mine(i)
            if v["commits"][i]["parents"] != [onto]:
                files = merge(r.parent_tree(i), r.tree(onto), r.tree(i))
                moved[i] = r.put(v["commits"][i]["change"], [onto], v["commits"][i]["desc"], files)
        r.replace(moved)
        if any(conflicted(t) for t in r.tree(v["wc"]).values()):
            sys.stderr.write("New conflicts appeared in 1 commits:\n  " + r.said(v["wc"]) + "\n")
        return "rebase commit %s and descendants" % (tops[0] if tops else wc)
    if name == "duplicate":
        i = r.one(args[0])
        files = merge(r.parent_tree(i), r.parent_tree(wc), r.tree(i))
        copy = r.put(letters("copy" + str(v["seq"])), c["parents"], v["commits"][i]["desc"], files)
        r.rewrite(wc, parents=[copy], files=merge(r.parent_tree(wc), files, c["files"]))
        return "duplicate 1 commit(s)"
    if name == "revert":
        i = r.one(option(args, "-r"))
        files = merge(r.tree(i), r.parent_tree(wc), r.parent_tree(i))
        back = r.put(letters("back" + str(v["seq"])), c["parents"], 'Revert "%s"' % v["commits"][i]["desc"].split("\n")[0], files)
        r.rewrite(wc, parents=[back], files=merge(r.parent_tree(wc), files, c["files"]))
        return "revert 1 commit(s)"
    if name == "restore":
        paths = paths_of(args)
        source = option(args, "--from")
        was = r.tree(find(r, source)) if source else r.parent_tree(wc)
        files = {p: t for p, t in c["files"].items() if paths and p not in paths}
        files.update({p: t for p, t in was.items() if not paths or p in paths})
        r.rewrite(mine(wc), files=files)
        return "restore into commit " + wc
    if name == "file":
        path = paths_of(args)[0]
        if args[0] == "track":
            v["untracked"] = [p for p in v["untracked"] if p != path]
            r.rewrite(wc, files={**c["files"], path: r.on_disk()[path]})
            return "track paths"
        r.rewrite(wc, files={p: t for p, t in c["files"].items() if p != path})
        return "untrack paths"
    if name in ("bookmark", "tag"):
        kind = {"bookmark": "bookmarks", "tag": "tags"}[name]
        what = args.pop(0)
        flag(args, "--allow-backwards")
        at = option(args, "-r")
        given = args[-1]
        if given.startswith("exact:"):
            given = json.loads(given[6:])
        if what == "delete":
            if given not in v[kind]:
                fail("No such %s: %s" % (name, given))
            v["heads"].append(v[kind].pop(given))
            return "delete %s %s" % (name, given)
        if what == "create" and given in v[kind]:
            fail("Bookmark already exists: %s\nHint: Use `jj bookmark set` to update it." % given)
        if given in v[kind]:
            v["heads"].append(v[kind][given])
        if what == "create":
            i = r.one(at or "@")
            sys.stderr.write("Created 1 bookmarks pointing to %s %s %s | %s\n" % (r.short(i), i[:8], given, v["commits"][i]["desc"].split("\n")[0] or "(no description set)"))
        v[kind][given] = i = r.one(at or "@")
        if name == "tag" and i == wc:  # (what is tagged may not be rewritten: a new change is on it)
            v["wc"] = r.put(letters("new" + str(v["seq"])), [i], "", dict(r.tree(i)))
        return "set tag %s to commit %s" % (given, i) if name == "tag" else "%s bookmark %s %s commit %s" % ("create" if what == "create" else "point", given, "pointing to" if what == "create" else "to", i)
    if name == "git":
        what = args.pop(0)
        if what == "remote":
            v["servers"][args[1]] = args[2]
            return "add git remote " + args[1]
        if what == "fetch":
            for s, folder in v["servers"].items():
                try:
                    there = load(os.path.join(folder, "fake.json"))
                except OSError:
                    continue
                v["commits"].update({i: c for i, c in there["commits"].items() if i not in v["commits"]})
                v["seq"] = max([v["seq"]] + [c["seq"] for c in there["commits"].values()])
                before = v["remotes"].get(s, {})
                v["remotes"][s] = there["bookmarks"]
                for n, i in there["bookmarks"].items():
                    if n not in v["bookmarks"] and n not in before and n == "main":
                        v["tracked"].append(n + "@" + s)
                    if n + "@" + s in v["tracked"] and v["bookmarks"].get(n) == before.get(n):
                        v["bookmarks"][n] = i
            return "fetch from git remote(s) " + ", ".join(v["servers"])
        if what == "push":
            s = option(args, "--remote") or "origin"
            folder = v["servers"].get(s) or fail("No git remote named '%s'" % s)
            there = {"commits": {}, "bookmarks": {}}
            if os.path.exists(os.path.join(folder, "fake.json")):
                there = load(os.path.join(folder, "fake.json"))
            known = v["remotes"].setdefault(s, {})
            if flag(args, "--deleted"):
                gone = [n for n in known if n not in v["bookmarks"]]
                for n in gone:
                    v["heads"].append(known.pop(n))
                    there["bookmarks"].pop(n, None)
                said = "delete bookmark " + ", ".join(gone)
            else:
                if change := option(args, "--change"):
                    i = r.one(change)
                    n = "push-" + v["commits"][i]["change"][:12]
                    v["bookmarks"][n] = i
                else:
                    n = json.loads(option(args, "--bookmark")[6:])
                    if n not in v["bookmarks"]:
                        fail("No such bookmark: " + n)
                    if n + "@" + s not in v["tracked"] and 'auto-track-bookmarks="*"' not in line:
                        fail("Refusing to create new remote bookmark %s@%s\nHint: Run `jj bookmark track %s --remote=%s` and try again." % (n, s, n, s))
                i = v["bookmarks"][n]
                for j in r.ancestors([i]) - set(there["commits"]):
                    if not v["commits"][j]["desc"]:
                        fail("Won't push commit %s since it has no description" % j[:12])
                if there["bookmarks"].get(n) != known.get(n):
                    fail("Failed to push some bookmarks\nHint: Try fetching from the remote, then make the bookmark point to where you want it to be, and push again.")
                there["commits"].update({j: v["commits"][j] for j in r.ancestors([i])})
                there["bookmarks"][n] = known[n] = i
                if n + "@" + s not in v["tracked"]:
                    v["tracked"].append(n + "@" + s)
                said = "bookmark " + n
            save(os.path.join(folder, "fake.json"), there)
            return "push %s to git remote %s" % (said, s)
    if name == "op":
        i = args[-1]
        if i not in r.all["views"]:
            fail('No operation ID matching "%s"' % i)
        for k in list(v):
            v[k] = json.loads(json.dumps(r.all["views"][i][k]))
        return "restore to operation " + i
    fail("unrecognized subcommand '%s'" % name)


def main(args):
    line = "args: jj " + " ".join(args)
    if "--version" in args:
        return "jj %s\n" % os.environ.get("FAKE_JJ_VERSION", "0.48.0")
    for f in ("--no-pager", "--no-graph"):
        flag(args, f)
    option(args, "--color")
    option(args, "--config", many=True)
    unseen = flag(args, "--ignore-working-copy")
    at_op = option(args, "--at-op")
    where = option(args, "-R")
    name = args.pop(0)
    if name == "config":
        return {"snapshot.auto-track": "all()\n", "working-copy.eol-conversion": "none\n"}.get(args[-1], "")
    if name == "git" and args[0] == "init":
        return start(args[1:])
    root = os.path.abspath(where or ".")
    while not os.path.isdir(os.path.join(root, ".jj")):
        if root == "/":
            fail('There is no jj repo in "."')
        root = os.path.dirname(root)
    r = Repo(root)
    if at_op:
        r.v = r.all["views"][at_op]
    elif not unseen:
        r.snapshot()
    if name == "log":
        return log(r, args)
    if name == "status":
        return "".join("Untracked paths:\n"[: 17 * (k == 0)] + "? " + p + "\n" for k, p in enumerate(r.v["untracked"]))
    if name == "diff":
        return diff(r, args)
    if name == "show":
        i = r.one([a for k, a in enumerate(args) if not a.startswith("-") and args[k - 1] != "-T"][-1])
        if flag(args, "--summary"):  # (revision_preview's)
            c = r.v["commits"][i]
            refs = [n for n in sorted(r.v["bookmarks"]) if r.v["bookmarks"][n] == i] + ["tag: " + n for n in sorted(r.v["tags"]) if r.v["tags"][n] == i]
            files = "".join("%s %s\n" % (k, p if was == p else "{%s => %s}" % (was, p)) for k, was, p in changed(r.parent_tree(i), r.tree(i)))
            return SEP.join([r.short(i) + " " + i[:8], c["author"], "a moment ago", ", ".join(refs), c["desc"]]) + REC + files
        return heading(r, i) + stat(r.parent_tree(i), r.tree(i)) + git_diff(r.parent_tree(i), r.tree(i))
    if name == "file" and args[0] == "show":
        i, path = r.one(option(args, "-r") or "@"), paths_of(args)[0]
        return r.tree(i)[path] if path in r.tree(i) else fail("No such path: " + path)
    if name == "file" and args[0] == "annotate":
        return annotate(r, args)
    if name in ("bookmark", "tag") and args[0] == "list":
        return bookmarks(r) if name == "bookmark" else "".join(n + "\n" for n in sorted(r.v["tags"]))
    if name == "git" and args[:2] == ["remote", "list"]:
        return "".join("%s %s\n" % x for x in sorted(r.v["servers"].items()))
    if name == "op" and args[0] == "log":
        most = int(option(args, "-n", "--limit") or 0)
        ops = list(reversed(r.all["ops"]))[: most or None]
        if "-T" not in args:
            return "".join("%s ada@example.invalid %s\n%s\n%s\n" % (o["id"][:12], "now", o["what"], o["attrs"]) for o in ops)
        return "".join(SEP.join([o["id"], o["parent"], "s" if o["snapshot"] else "", str(o["time"]), o["what"], o["attrs"]]) + REC for o in ops)
    was = r.tree(r.v["wc"])
    was = dict(was)
    said = write(r, name, args, line)
    r.op(said, attrs=line)
    r.check_out(was)
    return ""


if __name__ == "__main__":
    try:
        sys.stdout.reconfigure(encoding="utf-8", errors="surrogateescape", newline="")
        sys.stdout.write(main(sys.argv[1:]))
    except Stop as e:
        sys.stderr.write(str(e))
        sys.exit(1)

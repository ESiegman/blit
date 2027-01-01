"""A Gitea and a Forgejo on this machine, for gitea.py: a web
server that gives recorded answers of their API (their shapes as Gitea
1.26's and Forgejo 17's API descriptions give them, a made-up repository's)
and keeps what it was asked: each request's method, path, token and body.
What the one and the other say alike is in SAME, what is their own in OWN.
Given a bare repository, it takes a new pull request of a branch that is
there (#13), lists it, and merges it.
"""

import http.server
import io
import json
import subprocess
import threading
import zipfile

USER = {"ada": {"id": 1, "login": "ada"}, "bo": {"id": 2, "login": "bo"}, "cy": {"id": 3, "login": "cy"}}
TOKEN = "s3cr3tOfAda"
SHA = "0123456789abcdef0123456789abcdef01234567"

LOUD = {"id": 41, "number": 12, "title": "Louder poem", "body": "Makes the **second** line\nlouder.", "state": "open", "draft": False, "merged": False, "mergeable": True,
        "additions": 1, "deletions": 1, "changed_files": 1, "comments": 1, "review_comments": 3, "user": USER["bo"], "html_url": "http://HOST/ada/poem/pulls/12",
        "head": {"label": "loud", "ref": "loud", "sha": SHA}, "base": {"label": "main", "ref": "main", "sha": "f" * 40}, "requested_reviewers": [USER["ada"]], "requested_reviewers_teams": None}
IDEA = dict(LOUD, id=40, number=9, title="WIP: Draft idea", draft=True, user=USER["cy"], head={"label": "idea", "ref": "idea", "sha": "a" * 40}, requested_reviewers=None)

SOFT = dict(LOUD, id=39, number=8, title="Softer poem", state="closed", merged=True, user=USER["ada"], head={"label": "softer", "ref": "softer", "sha": "b" * 40})
PROSE = dict(LOUD, id=38, number=6, title="In prose", state="closed", user=USER["cy"], head={"label": "prose", "ref": "prose", "sha": "c" * 40})


def said(n, who, body, new, old, path="poem.txt"):
    return {"id": n, "body": body, "user": USER[who], "resolver": None, "path": path, "position": new, "original_position": old, "commit_id": SHA, "original_commit_id": "", "diff_hunk": "@@ -1,3 +1,3 @@"}


def review(n, who, state, body="", comments=0):
    return {"id": n, "user": USER[who], "state": state, "body": body, "comments_count": comments, "dismissed": False, "stale": False, "official": True, "submitted_at": "2026-11-30T1%d:00:00Z" % (n % 10)}


SAME = {
    "": {"id": 5, "name": "poem", "full_name": "ada/poem", "default_branch": "main"},
    "/pulls?state=open&limit=50": [LOUD, IDEA],
    "/pulls?state=closed&sort=recentupdate&limit=50": [SOFT, PROSE],
    "/pulls/12": LOUD,
    "/pulls/12.diff": "diff --git a/poem.txt b/poem.txt\nindex 1111111..2222222 100644\n--- a/poem.txt\n+++ b/poem.txt\n@@ -1,3 +1,3 @@\n one\n-two\n+TWO\n three\n",
    "/pulls/12/reviews": [review(31, "ada", "REQUEST_CHANGES", "Quieter, please.", 2), review(32, "bo", "COMMENT", "", 1), review(33, "cy", "COMMENT", "", 1)],
    "/pulls/12/reviews/31/comments": [said(101, "ada", "Why shout?\nIt is loud.", 2, 0), said(103, "ada", "Nice.", 4, 0)],
    "/pulls/12/reviews/32/comments": [said(102, "bo", "For effect.", 2, 0)],
    "/pulls/12/reviews/33/comments": [said(104, "cy", "Keep it.", 0, 3)],
    "/pulls/12/files": [{"filename": "poem.txt", "status": "changed", "additions": 1, "deletions": 1, "changes": 2}],
    "/issues/12/comments": [{"id": 90, "user": USER["cy"], "body": "Looks good to me.", "created_at": "2026-11-30T09:00:00Z"}],
    "POST /issues/12/comments": {"id": 91},
    "POST /pulls/12/reviews": {"id": 34, "state": "APPROVED"},
    "POST /pulls/12/merge": "",
    "POST /pulls": {"id": 42, "number": 12},
}

LOG = ("2026-11-30T10:00:01.0000000Z act_runner(version:v0.2.13) received task\n"
       "2026-11-30T10:00:02.0000000Z [1/2] Building CXX object poem.o\n"
       "2026-11-30T10:00:03.0000000Z \x1b[31m/workspace/ada/poem/poem.txt:2:1: error: the poem is too loud\x1b[0m\n"
       "2026-11-30T10:00:04.0000000Z ninja: build stopped: subcommand failed.\n")


def artefact():
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("lcov.info", "TN:\nSF:/workspace/ada/poem/poem.txt\nDA:1,1\nDA:2,0\nDA:3,4\nend_of_record\n")
        z.writestr("sub/junit.xml", '<testsuites><testsuite name="t" tests="2"><testcase classname="poem" name="loud"><failure message="too loud"/></testcase><testcase classname="poem" name="soft"/></testsuite></testsuites>')
    return out.getvalue()


ARTS = [{"id": 9001, "name": "reports", "size_in_bytes": 2048, "expired": False}, {"id": 9000, "name": "old-logs", "size_in_bytes": 5000000, "expired": True}]


def status(run):
    return {"state": "failure", "sha": SHA, "total_count": 2, "statuses": [
        {"id": 1, "context": "tests.yml / build (push)", "status": "failure", "target_url": "/ada/poem/actions/runs/%d/jobs/0" % run},
        {"id": 2, "context": "lint", "status": "success", "target_url": "https://lint.example/7"}]}


def gitea_run(n, number, conclusion, title):
    return {"id": n, "run_number": number, "status": "completed", "conclusion": conclusion, "path": "tests.yml@refs/heads/main", "display_title": title, "head_branch": "main", "head_sha": SHA,
            "event": "push", "html_url": "http://HOST/ada/poem/actions/runs/%d" % n, "started_at": "2026-11-30T1%d:00:00Z" % (number % 10)}


def forgejo_run(n, number, state, title):
    return {"id": n, "index_in_repo": number, "status": state, "workflow_id": "tests.yml", "title": title, "prettyref": "main", "commit_sha": SHA, "event": "push",
            "html_url": "http://HOST/ada/poem/actions/runs/%d" % number, "created": "2026-11-30T1%d:00:00Z" % (number % 10)}


GITEA_LOUD = dict(gitea_run(7002, 13, "failure", "Loudest poem"), path="tests.yml@refs/heads/loud", head_branch="loud")
FORGEJO_LOUD = dict(forgejo_run(902, 13, "failure", "Loudest poem"), prettyref="loud")
GITEA_RUNS = [gitea_run(7001, 12, "failure", "Louder poem"), gitea_run(7000, 11, "success", "Quieter poem")]
FORGEJO_RUNS = [forgejo_run(901, 12, "failure", "Louder poem"), forgejo_run(900, 11, "success", "Quieter poem")]

OWN = {
    "gitea": {
        "/actions/runs": {"total_count": 3, "workflow_runs": [GITEA_LOUD] + GITEA_RUNS},
        "/actions/runs/7001": GITEA_RUNS[0],
        "/actions/runs/7001/jobs": {"total_count": 2, "jobs": [
            {"id": 8001, "run_id": 7001, "name": "build", "status": "completed", "conclusion": "failure", "started_at": "2026-11-30T11:00:00+01:00", "completed_at": "2026-11-30T11:01:12+01:00", "steps": [
                {"name": "Set up job", "number": 0, "status": "completed", "conclusion": "success", "started_at": "2026-11-30T11:00:00+01:00", "completed_at": "2026-11-30T11:00:02+01:00"},
                {"name": "Build", "number": 1, "status": "completed", "conclusion": "failure", "started_at": "2026-11-30T11:00:02+01:00", "completed_at": "2026-11-30T11:01:12+01:00"}]},
            {"id": 8002, "run_id": 7001, "name": "lint", "status": "completed", "conclusion": "success", "steps": None}]},
        "/actions/runs/7001/artifacts": {"total_count": 2, "artifacts": ARTS},
        "/actions/jobs/8001/logs": LOG,
        "POST /actions/runs/7001/rerun-failed-jobs": "",
        # (cancel: 1.26 has none)
        "/commits/%s/status" % SHA: status(7001),
    },
    "forgejo": {
        "/actions/runs": {"total_count": 3, "workflow_runs": [FORGEJO_LOUD] + FORGEJO_RUNS},
        "/actions/runs/901": FORGEJO_RUNS[0],
        "/actions/runs/901/jobs": [{"id": 8001, "run_id": 901, "task_id": 71, "attempt": 1, "name": "build", "status": "failure", "needs": None, "runs_on": ["docker"]},
                                   {"id": 8002, "run_id": 901, "task_id": 72, "attempt": 1, "name": "lint", "status": "success", "needs": None, "runs_on": ["docker"]}],
        "/actions/runs/901/artifacts": ARTS,
        "/actions/jobs/8001/logs": LOG,
        "POST /actions/jobs/8001/rerun": "",
        "POST /actions/runs/901/cancel": "",
        "/commits/%s/status" % SHA: status(12),  # (its pages go by the run's number, not its id)
    },
}


class Forge:
    """kind: "gitea" or "forgejo"; private: nothing without the token; repo: the bare repository it has."""

    def __init__(self, kind, private=True, repo=None):
        forge = self
        self.asked = []  # "GET /pulls/12", "POST /pulls/12/reviews {...}"
        self.signed = set()
        self.stored = []  # what its storage was asked for, and the token sent there
        self.repo = repo
        self.made = None  # the pull request made there, #13
        answers = dict(SAME, **OWN[kind])

        class Handler(http.server.BaseHTTPRequestHandler):
            def log_message(self, *a):
                pass

            def give(self, code, body, kind="application/json"):
                self.send_response(code)
                self.send_header("Content-Type", kind)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def answer(self, method):
                body = self.rfile.read(int(self.headers.get("Content-Length") or 0)).decode()
                head = "/api/v1/repos/ada/poem"
                what = self.path[len(head):] if self.path.startswith(head) else "elsewhere:" + self.path
                forge.asked.append(method + " " + what + (" " + body if body and body != "{}" else ""))
                forge.signed.add(self.headers.get("Authorization"))
                if private and self.headers.get("Authorization") != "token " + TOKEN:
                    return self.give(401 if self.headers.get("Authorization") else 404, b'{"message":"not for you"}')
                if method == "GET" and what == "/actions/artifacts/9001/zip":
                    # (as a server that keeps such files in a storage of its own does)
                    self.send_response(302)
                    self.send_header("Location", "http://127.0.0.1:%d/reports.zip?signed=1" % forge.store.server_address[1])
                    self.send_header("Content-Length", "0")
                    return self.end_headers()
                key = what if method == "GET" else method + " " + what
                found = forge.kept(key, body)
                if found is None and not (forge.repo and key == "POST /pulls"):
                    found = answers.get(key, answers.get(key.split("?")[0]))
                if found is None:
                    return self.give(404, b"404 page not found\n", "text/plain")
                text = found if isinstance(found, str) else json.dumps(found)
                self.give(200, text.replace("HOST", self.headers["Host"]).encode())

            def do_GET(self):
                self.answer("GET")

            def do_POST(self):
                self.answer("POST")

        class Store(Handler):
            def do_GET(self):
                forge.stored.append((self.path, self.headers.get("Authorization")))
                self.give(200, artefact(), "application/zip")

        self.store = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Store)
        self.server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.host = "127.0.0.1:%d" % self.server.server_address[1]
        for s in (self.server, self.store):
            threading.Thread(target=s.serve_forever, daemon=True).start()

    def __enter__(self):
        return self

    def __exit__(self, *a):
        for s in (self.server, self.store):
            s.shutdown()
            s.server_close()

    def git(self, *args):
        r = subprocess.run(["git", "--git-dir", self.repo] + list(args), stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
        return r.stdout.strip() if r.returncode == 0 else ""

    def kept(self, key, body):
        """The answer about the pull request made there (None: it is not about one)."""
        if not self.repo:
            return None
        pr = self.made
        if key == "POST /pulls":
            new = json.loads(body)
            sha = self.git("rev-parse", "--verify", "refs/heads/" + new["head"])
            if sha:
                self.git("update-ref", "refs/pull/13/head", sha)
                self.made = dict(LOUD, id=43, number=13, title=new["title"], body=new["body"], user=USER["ada"], comments=0, review_comments=0, requested_reviewers=None, html_url="http://HOST/ada/poem/pulls/13",
                                 head={"label": new["head"], "ref": new["head"], "sha": sha}, base={"label": new["base"], "ref": new["base"], "sha": "f" * 40})
            return self.made  # (none: not found, as it says of a branch it does not have)
        if not pr:
            return None
        if key == "POST /pulls/13/merge":
            self.git("update-ref", "refs/heads/" + pr["base"]["ref"], pr["head"]["sha"])
            self.made = dict(pr, state="closed", merged=True)
            return ""
        if key.startswith("/pulls?state="):
            return ([pr] if "state=" + pr["state"] in key else []) + SAME[key]
        return {"/pulls/13": pr, "/pulls/13/reviews": [], "/pulls/13/files": SAME["/pulls/12/files"], "/issues/13/comments": []}.get(key.split("?")[0])

    def posts(self):
        return [a for a in self.asked if a.startswith("POST")]

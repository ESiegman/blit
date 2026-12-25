"""Dev containers, with tests/fake-docker.sh standing in for docker: the
container made from devcontainer.json (its image, or its Dockerfile
built), started again when it is there, postCreateCommand run once, and
its workspace opened through docker exec, blit's agent copied in as over
ssh. No real docker is ever asked anything.
"""

import os
import re
import shutil

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"

JSON = """// comments and trailing commas (a comment after one too), as devcontainer.json may have
{
  "image": "ubuntu:24.04", /* the image */
  "workspaceFolder": "%s",
  "containerEnv": { "FOO": "bar" },
  "runArgs": [
    "--cap-add=SYS_PTRACE", // to debug
  ],
  "postCreateCommand": "echo made >> made.txt",
}"""


def setup(t):
    t.init(INIT)
    t.env.update(
        {
            "BLIT_DOCKER": os.path.join(t.here, "fake-docker.sh"),
            "BLIT_PODMAN": t.path("no", "podman"),  # (never this machine's own)
            "BLIT_FAKE_DOCKER_STATE": t.path("state"),
            "BLIT_FAKE_DOCKER_LOG": t.path("log"),
            "BLIT_FAKE_HOME": t.path("home"),
            "XDG_DATA_HOME": t.path("data"),
        }
    )
    return t.path("work")


def fresh(t, w, json):
    """The folder, with this devcontainer.json; no containers."""
    for p in (w, t.path("state"), t.path("log"), t.path("home")):
        if os.path.isdir(p):
            shutil.rmtree(p)
        elif os.path.exists(p):
            os.remove(p)
    os.makedirs(os.path.join(w, ".devcontainer"))
    os.makedirs(t.path("home"))
    t.write(os.path.join(w, "notes.txt"), "hi\n")
    t.write(os.path.join(w, ".devcontainer", "devcontainer.json"), json + "\n")
    t.write("log", "")


def named(t, s):
    s = re.sub(r"blit-work-[0-9a-f]*", "NAME", s)
    return s.replace(t.dir, "@")


def run(t, w, command, env=None):
    """The command, then what was shown, a line each; the container's name as NAME."""
    out = t.once("command:%s;luawait;remotewait;treewait;frame;statusdump;treedump" % command, w, size="1200x700", env=env)
    return [re.sub(r"@[0-9]+", "", named(t, l)) for l in out]


def log(t):
    """What docker was asked, the first two words of each, joined by |."""
    with open(t.path("log")) as f:
        return "".join(" ".join(named(t, l.rstrip("\n")).split(" ")[:2]) + "|" for l in f)


def read(path):
    try:
        with open(path) as f:
            return f.read()
    except OSError:
        return ""


def has(t, what, lines, pattern):
    """A check that some line has this (a regular expression), as grep -q."""
    want = "a line with /%s/" % pattern
    found = [l for l in lines if re.search(pattern, l.replace("⇄ ", ""))]  # (the machine's icon, where the font has it)
    t.check(what, (found[0] if t.printing else want) if found else " ;; ".join(lines), want)


def hasnt(t, what, lines, pattern):
    """And that none has it."""
    want = "no line with /%s/" % pattern
    t.check(what, " ;; ".join(lines) if any(re.search(pattern, l) for l in lines) else want, want)


def test_made_started_and_opened(t):
    w = setup(t)
    fresh(t, w, JSON % w)
    got = run(t, w, "Open in the dev container")
    has(t, "made, started and opened: its workspace through docker exec", got, r"^docker:NAME ")
    has(t, "the container's files in the tree", got, r"^tree: \.devcontainer/ made\.txt notes\.txt$")
    t.check("asked of docker: is it there, make it, postCreateCommand, the agent", log(t), "inspect -f|run -d|exec -w|exec -i|")
    want = "--mount type=bind,source=%s,target=%s -w %s -e FOO=bar --cap-add=SYS_PTRACE ubuntu:24.04 " % (w, w, w)
    t.check("docker run: the mount, the folder, the variables, runArgs, the image", want if want in read(t.path("log")) else read(t.path("log")), want)
    t.check("postCreateCommand: run in the workspace", read(os.path.join(w, "made.txt")), "made\n")
    # Again: there and running, opened as it is.
    t.write("log", "")
    run(t, w, "Open in the dev container")
    t.check("running already: opened, nothing made", log(t), "inspect -f|exec -i|")
    t.check("postCreateCommand: once", read(os.path.join(w, "made.txt")), "made\n")
    # Stopped: started.
    for f in os.listdir(t.path("state")):
        t.write(os.path.join("state", f), "false\n")
    t.write("log", "")
    run(t, w, "Open in the dev container")
    t.check("stopped: started again", log(t), "inspect -f|start NAME|exec -i|")
    # Rebuilt: the one there goes, a new one is made.
    t.write("log", "")
    got = run(t, w, "Rebuild the dev container")
    t.check("rebuilt: removed and made anew", log(t), "rm -f|run -d|exec -w|exec -i|")
    has(t, "rebuilt: opened", got, r"^docker:NAME ")


def test_a_trailing_comma(t):
    # A trailing comma with what is commented out after it (as the templates
    # leave it): still JSON.
    w = setup(t)
    fresh(t, w, '{\n  "image": "ubuntu:24.04",\n  "workspaceFolder": "%s",\n  // "features": {},\n  /* "forwardPorts": [] */\n}' % w)
    got = run(t, w, "Open in the dev container")
    has(t, "a trailing comma before comments: opened", got, r"^docker:NAME ")


def test_a_dockerfile(t):
    # A Dockerfile: built first, its context beside it unless given.
    w = setup(t)
    fresh(t, w, '{ "build": { "dockerfile": "Dockerfile" }, "workspaceFolder": "%s" }' % w)
    got = run(t, w, "Open in the dev container")
    asked = [named(t, l) for l in read(t.path("log")).splitlines()]
    built = "build -t NAME-image -f @/work/.devcontainer/Dockerfile @/work/.devcontainer"
    has(t, "a Dockerfile: built", asked, "^" + re.escape(built) + "$")
    has(t, "a Dockerfile: its image run", asked, re.escape(" NAME-image /bin/sh"))
    has(t, "a Dockerfile: opened", got, r"^docker:NAME ")
    shutil.rmtree(t.path("state"))
    got = run(t, w, "Open in the dev container", env={"BLIT_FAKE_DOCKER_FAIL": "no such base image"})
    has(t, "a build that fails: said", got, re.escape("blit: The dev container's image did not build: build failed: no such base image"))
    # docker's daemon not running: said so, not that the image did not build,
    # both opening and rebuilding.
    for what in ("Open in the dev container", "Rebuild the dev container"):
        got = run(t, w, what, env={"BLIT_FAKE_DOCKER_DOWN": "1"})
        has(t, "docker not running (%s): said" % what, got, r"^blit: docker is not running: Cannot connect to the Docker daemon")
        hasnt(t, "docker not running (%s): nothing else said" % what, got, r"did not build|did not start")
    # No docker on this machine at all: said so, both opening and rebuilding
    # (and not that the image did not build).
    without = t.path("without-docker")
    os.system('. "%s/without.sh" && without "%s" docker' % (t.here, without))
    for what in ("Open in the dev container", "Rebuild the dev container"):
        got = run(t, w, what, env={"BLIT_DOCKER": "", "PATH": without})
        has(t, "docker not installed (%s): said" % what, got, re.escape("blit: docker is not installed on %s" % t.machine))
        hasnt(t, "docker not installed (%s): nothing else said" % what, got, r"did not build|did not start|cannot run")


def test_by_podman(t):
    # No docker, but podman: it makes the container, and the folder is
    # opened as one of its own; the same one again the next time.
    w = setup(t)
    t.env.update({"BLIT_PODMAN": t.env["BLIT_DOCKER"], "BLIT_DOCKER": t.path("no", "docker")})
    fresh(t, w, JSON % w)
    got = run(t, w, "Open in the dev container")
    has(t, "by podman: opened", got, r"^podman:NAME ")
    has(t, "said", got, r"^blit: In the dev container NAME")
    has(t, "the folder there to be read, where SELinux is on", read(t.path("log")).splitlines(), "^run .* --security-opt label=disable --cap-add=SYS_PTRACE ubuntu:24.04 ")
    t.write("log", "")
    got = run(t, w, "Open in the dev container")
    has(t, "by podman: opened again", got, r"^podman:NAME ")
    hasnt(t, "and not made again", read(t.path("log")).splitlines(), "^run ")
    t.write("log", "")
    got = run(t, w, "Rebuild the dev container")
    has(t, "by podman: made anew", read(t.path("log")).splitlines(), "^run ")
    has(t, "and opened", got, r"^podman:NAME ")


def test_a_comma_in_the_path(t):
    # A folder with a comma (and a quote) in its path: mounted as docker reads
    # --mount (CSV), the fields with them in quotes; and the same for a
    # workspaceMount that names the folder.
    setup(t)
    w = t.path('one, two "three"')
    wj = w.replace('"', '\\"')
    t.env["BLIT_FAKE_DOCKER_MOUNT"] = t.path("mount")
    for mount in ("", '"workspaceMount": "source=${localWorkspaceFolder},target=${containerWorkspaceFolder},type=bind",'):
        fresh(t, w, '{ "image": "ubuntu:24.04", %s "workspaceFolder": "%s" }' % (mount, wj))
        if os.path.exists(t.path("mount")):
            os.remove(t.path("mount"))
        got = run(t, w, "Open in the dev container")
        also = " (workspaceMount)" if mount else ""
        has(t, "a comma in the path%s: opened" % also, got, r"^docker:blit-one--two--three-")
        fields = read(t.path("mount")).splitlines()
        whole = "source=%s" % w in fields and "target=%s" % w in fields and "type=bind" in fields
        t.check("a comma in the path%s: mounted whole" % also, "mounted whole" if whole else read(t.path("mount")) + read(t.path("log")), "mounted whole")


def test_not_there_or_of_no_use(t):
    w = setup(t)
    fresh(t, w, JSON % w)
    shutil.rmtree(os.path.join(w, ".devcontainer"))
    got = run(t, w, "Open in the dev container")
    has(t, "no devcontainer.json: said", got, re.escape("blit: No devcontainer.json in @/work"))
    fresh(t, w, '{ "name": "nothing" }')
    got = run(t, w, "Open in the dev container")
    has(t, "no image: said", got, "names no image and no Dockerfile")


def test_a_file_in_a_running_container(t):
    # A file in a running container, by its path.
    w = setup(t)
    fresh(t, w, JSON % w)
    t.write("state/box", "true\n")
    got = [l.replace(t.dir, "@") for l in t.once("remotewait;frame;statusdump;docdump:0", "docker://box%s/notes.txt" % w, size="1200x700")]
    has(t, "docker://box/path: opened there", got, r"^docker:box .*/work/notes\.txt ")
    has(t, "docker://box/path: its text", got, r"^> \|hi$")


def test_no_server_in_it(t):
    # No server for the language in it (three are named): said once, not once for each.
    w = setup(t)
    fresh(t, w, JSON % w)
    t.write("state/box", "true\n")
    none = "blit.opt.lsp.servers.clangd = { enabled = false }"
    for n in (1, 2, 3):
        none += '\nblit.opt.lsp.servers.none%d = { command = { "blit-no-such-server-%d" }, languages = { "cpp" } }' % (n, n)
    lua = t.write("none.lua", "blit.opt.git.enabled = false\nblit.opt.editor.modal = false\n%s\n" % none)
    t.write(os.path.join(w, "a.cpp"), "int a;\n")
    got = t.once("remotewait;frame;lspsettle;settle;frame;lspsettle;settle;frame;lspsettle", "docker://box%s/a.cpp" % w, size="1200x700", env={"BLIT_INIT": lua})
    t.check(
        "no server in it: said once (and which, in a toast)",
        "\n".join(got),
        "blit: language server: no language server for this file is installed on docker:box\n"
        "blit: No language server for C++: none of blit-no-such-server-1, blit-no-such-server-2 or blit-no-such-server-3 is installed on docker:box (lsp.servers in Settings)",
    )


REST = """{
  "image": "ubuntu:24.04",
  "workspaceFolder": "%s",
  "mounts": ["source=%s,target=/cache,type=bind", { "source": "vol", "target": "/vol", "type": "volume" }],
  "containerUser": "root",
  "remoteUser": "me",
  "remoteEnv": { "BAR": "baz" },
  "privileged": true,
  "capAdd": ["SYS_ADMIN"],
  "forwardPorts": [%s],
  "initializeCommand": "echo init >> init.txt",
  "onCreateCommand": "echo oncreate >> steps.txt",
  "updateContentCommand": ["sh", "-c", "echo update >> steps.txt"],
  "postCreateCommand": { "one": "echo postcreate >> steps.txt" },
  "postStartCommand": "echo start >> steps.txt",
  "postAttachCommand": "echo attach >> steps.txt",
  "features": { "ghcr.io/devcontainers/features/node:1": {} },
  "customizations": { "vscode": { "extensions": [] } }
}"""


def free_port():
    import socket
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


def test_the_rest_of_devcontainer_json(t):
    # mounts, containerUser, remoteUser, remoteEnv, privileged, capAdd,
    # forwardPorts, and the commands in their order: initializeCommand here,
    # onCreate, updateContent and postCreate once, postStart when started,
    # postAttach each time it is opened; the keys blit takes no notice of named.
    w = setup(t)
    port = free_port()
    fresh(t, w, REST % (w, t.path("cache"), port))
    look = "lua:local h = blit.workdir():match('^docker://([^/]+)') print(blit.system({'sh', '-c', 'echo bar=$BAR'}, {host = 'docker:' .. h}).stdout)"
    out = t.once("command:Open in the dev container;luawait;remotewait;forwardwait;%s;forwarddump" % look, w, size="1200x700")
    got = [re.sub(r"@[0-9]+", "", named(t, l)) for l in out]
    has(t, "the keys it takes no notice of: named", got, re.escape("blit: devcontainer.json: blit takes no notice of features and customizations"))
    t.check("the commands, in their order, in the workspace", read(os.path.join(w, "steps.txt")), "oncreate\nupdate\npostcreate\nstart\nattach\n")
    t.check("initializeCommand: in the folder here", read(os.path.join(w, "init.txt")), "init\n")
    asked = read(t.path("log"))
    want = "--mount source=@/cache,target=/cache,type=bind --mount source=vol,target=/vol,type=volume -u root --privileged --cap-add=SYS_ADMIN ubuntu:24.04 "
    t.check("docker run: the mounts, containerUser, privileged and capAdd", want if want in named(t, asked) else named(t, asked), want)
    t.check("blit's agent and the commands: as remoteUser", [l.split(" NAME")[0] for l in named(t, asked).splitlines() if l.startswith("exec")],
            ["exec -w %s -u me" % w.replace(t.dir, "@")] * 5 + ["exec -i -u me"])
    has(t, "remoteEnv: in what blit runs there", got, "^blit: bar=baz$")
    has(t, "forwardPorts: reached", got, "^localhost:%d localhost:%d on docker:NAME " % (port, port))
    # Opened again, running: postAttachCommand alone.
    t.once("command:Open in the dev container;luawait;remotewait", w, size="1200x700")
    t.check("opened again: postAttachCommand alone", read(os.path.join(w, "steps.txt")), "oncreate\nupdate\npostcreate\nstart\nattach\nattach\n")


def test_a_folder_on_another_machine(t):
    # A folder on another machine (tests/fake-ssh.sh): docker there, run by
    # blit's agent there, the container's workspace docker://NAME@box/...
    w = setup(t)
    there = t.path("there")
    w = os.path.join(there, "work")
    t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": there})
    os.makedirs(os.path.join(w, ".devcontainer"))
    t.write(os.path.join(w, "notes.txt"), "hi\n")
    t.write(os.path.join(w, ".devcontainer", "devcontainer.json"), '{ "image": "ubuntu:24.04", "workspaceFolder": "%s", "postCreateCommand": "echo made >> made.txt" }\n' % w)
    t.write("log", "")
    try:
        out = t.once("remotewait;command:Open in the dev container;luawait;remotewait;treewait;frame;statusdump;treedump;remotelog", "ssh://box" + w, size="1200x700")
        got = [re.sub(r"@[0-9]+", "", named(t, l)) for l in out]
        has(t, "made there and opened through box's agent", got, r"^docker:NAME@box ")
        has(t, "its files in the tree", got, r"^tree: \.devcontainer/ made\.txt notes\.txt$")
        has(t, "the log: docker exec on box, by its agent", got, r"docker exec on box, by its agent")
        t.check("asked of docker there: is it there, make it, postCreateCommand, the agent", log(t), "inspect -f|run -d|exec -w|exec -i|")
        want = "--mount type=bind,source=%s,target=%s" % (w, w)
        t.check("docker run there: the folder there mounted", want if want in read(t.path("log")) else read(t.path("log")), want)
    finally:
        import signal
        import subprocess
        for p in subprocess.run(["pgrep", "-f", os.path.join(there, ".cache")], stdout=subprocess.PIPE, text=True).stdout.split():
            try:
                os.kill(int(p), signal.SIGKILL)
            except ProcessLookupError:
                pass


def test_a_file_in_a_podman_container_and_a_pod(t):
    # podman://NAME/path, through podman exec (Podman's CLI is docker's: the
    # same stand-in), and k8s://NAMESPACE+POD+CONTAINER/path, through kubectl
    # exec -i -n NAMESPACE POD -c CONTAINER: blit's agent copied in and run
    # in each, as through docker exec.
    w = setup(t)
    fresh(t, w, JSON % w)
    t.env["BLIT_PODMAN"] = t.env.pop("BLIT_DOCKER")
    t.env["BLIT_KUBECTL"] = os.path.join(t.here, "fake-kubectl.sh")
    t.write("state/box", "true\n")
    got = [l.replace(t.dir, "@") for l in t.once("remotewait;frame;statusdump;docdump:0", "podman://box%s/notes.txt" % w, size="1200x700")]
    has(t, "podman://box/path: opened there", got, r"^podman:box .*/work/notes\.txt ")
    has(t, "its text", got, r"^> \|hi$")
    with open(t.path("log")) as f:
        has(t, "through podman exec", f.read().splitlines(), r"^exec -i box /bin/sh -c ")
    t.write("state/dev.api-7d9f", "true\n")
    got = [l.replace(t.dir, "@") for l in t.once("remotewait;frame;statusdump;docdump:0", "k8s://dev+api-7d9f+app%s/notes.txt" % w, size="1200x700")]
    has(t, "k8s://ns+pod+container/path: opened there", got, r"^k8s:dev\+api-7d9f\+app .*/work/notes\.txt ")
    has(t, "its text, from the pod", got, r"^> \|hi$")
    with open(t.path("log")) as f:
        has(t, "through kubectl exec, its namespace and container", f.read().splitlines(), r"^kubectl exec -i -n dev api-7d9f -c app -- /bin/sh -c ")

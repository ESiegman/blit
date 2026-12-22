#!/bin/sh
# This machine as a runner of GitHub Actions jobs, for any repository of its
# owner's, and of the tests an agent or a person starts by hand: both as one
# account made for it, gitrunner (macOS: _gitrunner), which has no rights
# over anyone else's files. Nothing here is blit's but the examples. It is
# a background account: no password, no login shell, not on the login
# screen; no one else's account, groups or login is touched.
#
#   sudo .github/ci/runner.sh add OWNER/REPO [--public]
#                                         register the machine for a repository, and start
#                                         (the first time: make the account too)
#   sudo .github/ci/runner.sh remove OWNER/REPO
#   sudo .github/ci/runner.sh setup       only the account and its service for tests; again: bring them up to date
#   sudo .github/ci/runner.sh pause       stop taking jobs, every repository's (a job it is running fails)
#   sudo .github/ci/runner.sh resume
#   sudo .github/ci/runner.sh uninstall   all of it: every registration, the account, its files
#   .github/ci/runner.sh status           what runs here
#
# GitHub shares a runner between repositories only within an organization,
# so on a personal account each repository has a registration, a folder and
# a service of its own here: ~gitrunner/repos/OWNER-REPO, with home/, which
# is its jobs' HOME, and runner/, GitHub's program. Its labels are
# self-hosted and "mac" or "arch" (runs-on: [self-hosted, mac]). add asks
# GitHub for the registration token with gh, as the user who ran sudo
# (signed in as the repository's owner), or takes one in RUNNER_TOKEN.
#
# Strangers' code. Anyone can send a public repository a pull request, whose
# workflow can ask for this machine by its labels. So add refuses a public
# repository without --public, and each job is looked at here before it
# starts (runner/job-started.sh, root's, which a job cannot change): only
# the repository's own pushes, runs by hand, schedules and pull requests
# from its own branches run. The repositories added share the account, so
# a job of one could read another's checkout: add only those you trust alike.
#
# Tests started by hand (tests/isolated.py): launchd or systemd listens on a
# socket that only the user who ran sudo can open, and runs what is asked
# there as the account (runner/serve.py). There is no sudo rule. Their HOME
# is ~gitrunner/hand, apart from the jobs', so the two can run at once; they
# run at a lower priority. On Linux they also see no /home, /root, /mnt or
# /media, nor the jobs' folders, have a /tmp of their own, and can write
# only in that home.
#
# macOS: launchd daemons, with no window server, clipboard or keychain of
# anyone's; the tools are Homebrew's, installed by hand. Linux: systemd
# services that cannot see /home; jobs run containers with rootless Podman
# (their `docker` is Podman with --userns=keep-id, so that
# `-u "$(id -u):$(id -g)"` is the account in the container, as on GitHub's
# machines).
set -eu
PATH=$PATH:/opt/homebrew/bin:/usr/local/bin
here=$(cd "$(dirname "$0")" && pwd)
os=$(uname -s)
case "$os" in
Darwin) user=_gitrunner home=/Users/_gitrunner label=mac plat=osx-arm64
        # (No space in it: GitHub's runner runs the hook's path unquoted.)
        lib=/Library/gitrunner sock=/var/run/gitrunner.sock
        units=/Library/LaunchDaemons
        path=/opt/homebrew/bin:/opt/homebrew/sbin:/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin ;;
Linux)  user=gitrunner home=/var/lib/gitrunner label=arch plat=linux-x64
        lib=/usr/local/lib/gitrunner sock=/run/gitrunner.sock
        units=/etc/systemd/system
        path=/usr/local/bin:/usr/bin:/bin ;;
*) echo "runner.sh: macOS or Linux only" >&2; exit 2 ;;
esac
if command -v sha256sum >/dev/null; then sha=sha256sum; else sha="shasum -a 256"; fi

need_root() {
    [ "$(id -u)" = 0 ] || { echo "runner.sh: run $1 with sudo" >&2; exit 1; }
    if [ -z "${SUDO_USER:-}" ] || [ "${SUDO_UID:-0}" = 0 ]; then
        echo "runner.sh: run $1 with sudo from your own account" >&2
        exit 1
    fi
    cd /    # (the account cannot see the folder sudo was run from)
}

# A command as the account, HOME a folder of its own (by default its home).
as_user() { sudo -u "$user" -H env HOME="${2:-$home}" sh -c "$1"; }
owner_gh() {
    gh=$(command -v gh) || { echo "runner.sh: no gh" >&2; return 1; }
    # (Its token may be in the desktop's keyring, asked over the session's bus.)
    if [ -S "/run/user/$SUDO_UID/bus" ]; then
        sudo -u "$SUDO_USER" -H env XDG_RUNTIME_DIR="/run/user/$SUDO_UID" DBUS_SESSION_BUS_ADDRESS="unix:path=/run/user/$SUDO_UID/bus" "$gh" "$@"
    else
        sudo -u "$SUDO_USER" -H "$gh" "$@"
    fi
}

# OWNER/REPO as the folder's and the service's name (no / in it, so it is
# never a path to anywhere else).
name_of() {
    case "$1" in
    */*/*|/*|*/|*[!A-Za-z0-9._/-]*) echo "runner.sh: not OWNER/REPO: $1" >&2; exit 2 ;;
    */*) printf '%s' "$1" | tr / - ;;
    *) echo "runner.sh: not OWNER/REPO: $1" >&2; exit 2 ;;
    esac
}
repos() { if [ -d "$lib/repos" ]; then ls "$lib/repos"; fi; }

# ---- services: a repository's by its name, or "hand" for the tests' socket

service() {
    if [ "$os" = Darwin ]; then printf 'gitrunner.%s' "$1"
    elif [ "$1" = hand ]; then printf 'gitrunner-hand.socket'
    else printf 'gitrunner-%s.service' "$1"; fi
}
stop() {
    s=$(service "$1")
    if [ "$os" = Darwin ]; then
        launchctl bootout "system/$s" 2>/dev/null || true
        # (bootout returns before the job has gone)
        i=0
        while launchctl print "system/$s" >/dev/null 2>&1 && [ "$i" -lt 100 ]; do sleep 0.2; i=$((i + 1)); done
    else
        systemctl disable --now "$s" 2>/dev/null || true
        [ "$1" != hand ] || systemctl stop 'gitrunner-hand@*.service' 2>/dev/null || true
    fi
}
start() {
    s=$(service "$1")
    if [ "$os" = Darwin ]; then
        launchctl bootstrap system "$units/$s.plist"
    else
        systemctl daemon-reload
        systemctl enable --now "$s"
    fi
}

plist_head() {
    cat <<END
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>Label</key><string>$1</string>
  <key>UserName</key><string>$user</string>
  <key>GroupName</key><string>$user</string>
END
}

# ---- the account, and the tests' socket

make_user() {
    if [ "$os" = Darwin ]; then
        if ! dscl . -read "/Users/$user" >/dev/null 2>&1; then
            # (A free id under 500: a hidden service account, as macOS's own.)
            id=400
            while dscl . -list /Users UniqueID | awk '{print $2}' | grep -qx "$id" \
                || dscl . -list /Groups PrimaryGroupID | awk '{print $2}' | grep -qx "$id"; do id=$((id + 1)); done
            dscl . -create "/Groups/$user"
            dscl . -create "/Groups/$user" PrimaryGroupID "$id"
            dscl . -create "/Groups/$user" RealName "Git runner"
            dscl . -create "/Groups/$user" Password '*'
            dscl . -create "/Users/$user"
            dscl . -create "/Users/$user" UniqueID "$id"
            dscl . -create "/Users/$user" PrimaryGroupID "$id"
            dscl . -create "/Users/$user" RealName "Git runner"
            dscl . -create "/Users/$user" UserShell /usr/bin/false
            dscl . -create "/Users/$user" NFSHomeDirectory "$home"
            dscl . -create "/Users/$user" Password '*'
            dscl . -create "/Users/$user" IsHidden 1
        fi
        # (Not for a debugger's tests: macOS lets a program debug another
        # only with a password or a user at the screen, and a daemon has
        # neither, so those stay on GitHub's Macs.)
    else
        # (Not pacman -Sy here: a refreshed database with the rest left as
        # it is, a partial upgrade, is what Arch says never to do.)
        command -v podman >/dev/null || pacman -S --needed --noconfirm podman || {
            echo "runner.sh: pacman could not install podman. If its mirrors said 404, the package list is older than theirs: run sudo pacman -Syu, then this again." >&2
            exit 1
        }
        # (A system account: an id under 1000, which login screens do not
        # list.)
        id "$user" >/dev/null 2>&1 || useradd --system -U -M -d "$home" -s /usr/bin/nologin -c "Git runner" "$user"
        # (useradd gives those no subordinate ids, which rootless Podman
        # needs: the ones after the last anyone has.)
        for f in uid gid; do
            grep -q "^$user:" "/etc/sub$f" 2>/dev/null && continue
            touch "/etc/sub$f"
            first=$(awk -F: 'BEGIN { m = 100000 } $2 + $3 > m { m = $2 + $3 } END { printf "%d", m }' "/etc/sub$f")
            usermod "--add-sub${f}s" "$first-$((first + 65535))" "$user"
        done
    fi
    for g in $(id -Gn "$user"); do
        case "$g" in admin|wheel|sudo|staff|docker|root)
            echo "runner.sh: $user is in the group $g, which it must not be: stopping" >&2; exit 1 ;;
        esac
    done
    mkdir -p "$home"
    chown "$user:$user" "$home"
    chmod 700 "$home"
    as_user "mkdir -p '$home/repos' '$home/hand/tmp'"
}

setup() {
    make_user
    mkdir -p "$lib/repos"
    cp "$here/runner/serve.py" "$here/runner/job-started.sh" "$lib/"
    chown -R 0:0 "$lib"
    chmod 755 "$lib" "$lib/repos" "$lib/serve.py" "$lib/job-started.sh"
    stop hand
    if [ "$os" = Darwin ]; then
        plist=$units/$(service hand).plist
        { plist_head "$(service hand)"; cat <<END
  <key>ProgramArguments</key><array><string>/usr/bin/python3</string><string>-I</string><string>$lib/serve.py</string></array>
  <key>WorkingDirectory</key><string>$home/hand</string>
  <key>EnvironmentVariables</key><dict>
    <key>HOME</key><string>$home/hand</string>
    <key>TMPDIR</key><string>$home/hand/tmp</string>
    <key>USER</key><string>$user</string>
    <key>LOGNAME</key><string>$user</string>
    <key>SHELL</key><string>/bin/sh</string>
    <key>LANG</key><string>en_US.UTF-8</string>
    <key>PATH</key><string>$home/hand/.local/bin:$path</string>
  </dict>
  <key>inetdCompatibility</key><dict><key>Wait</key><false/></dict>
  <key>Sockets</key><dict><key>Listeners</key><dict>
    <key>SockPathName</key><string>$sock</string>
    <key>SockPathOwner</key><integer>$SUDO_UID</integer>
    <key>SockPathMode</key><integer>384</integer>
  </dict></dict>
  <key>ProcessType</key><string>Interactive</string>
  <key>Nice</key><integer>10</integer>
</dict>
</plist>
END
        } > "$plist"
        chmod 644 "$plist"
    else
        cat > "$units/gitrunner-hand.socket" <<END
[Unit]
Description=Runs programs as $user for $SUDO_USER (runner.sh)

[Socket]
ListenStream=$sock
SocketUser=$SUDO_USER
SocketMode=0600
Accept=yes

[Install]
WantedBy=sockets.target
END
        cat > "$units/gitrunner-hand@.service" <<END
[Unit]
Description=A program run as $user (runner.sh)
CollectMode=inactive-or-failed

[Service]
User=$user
Group=$user
WorkingDirectory=$home/hand
ExecStart=/usr/bin/python3 -I $lib/serve.py
StandardInput=socket
StandardOutput=journal
StandardError=journal
Environment=HOME=$home/hand SHELL=/bin/sh LANG=C.UTF-8 PATH=$home/hand/.local/bin:$path
Nice=10
TasksMax=infinity
NoNewPrivileges=yes
PrivateTmp=yes
ProtectHome=yes
ProtectSystem=strict
ReadWritePaths=$home/hand
InaccessiblePaths=-$home/repos -/mnt -/media -/run/media
END
    fi
    start hand
}

# ---- a repository

# GitHub's runner, its latest release, checked against the sum GitHub gives
# for it, in the repository's folder $1.
fetch_runner() {
    url='' sum=''
    eval "$(curl -fsSL https://api.github.com/repos/actions/runner/releases/latest | python3 -c '
import json, re, sys
r = json.load(sys.stdin)
v = r["tag_name"].lstrip("v")
a = next(a for a in r["assets"] if a["name"] == "actions-runner-'"$plat"'-%s.tar.gz" % v)
u, s = a["browser_download_url"], a["digest"].split(":", 1)[1]
assert re.fullmatch(r"https://github\.com/actions/runner/[A-Za-z0-9._/-]+", u) and re.fullmatch(r"[0-9a-f]{64}", s)
print("url=%s sum=%s" % (u, s))')"
    [ -n "$url" ] || { echo "runner.sh: GitHub did not say where its runner is" >&2; exit 1; }
    as_user "mkdir -p '$1/runner' && cd '$1/runner' && curl -fsSL -o ../runner.tar.gz '$url' \
        && echo '$sum  ../runner.tar.gz' | $sha -c - >/dev/null && tar -xzf ../runner.tar.gz && : > ../runner.tar.gz"
}

add() {
    repo=$1 public=${2:-}
    name=$(name_of "$repo")
    if [ "$public" != --public ]; then
        seen=$(owner_gh api "repos/$repo" --jq .visibility) || { echo "runner.sh: cannot see $repo with gh" >&2; exit 1; }
        if [ "$seen" = public ]; then
            echo "runner.sh: $repo is public: anyone can send it a pull request that asks for this machine. Only its own branches' jobs would run (see the top of this file). To add it all the same: runner.sh add $repo --public" >&2
            exit 1
        fi
    fi
    if [ -n "${RUNNER_TOKEN:-}" ]; then tok=$RUNNER_TOKEN
    else tok=$(owner_gh api -X POST "repos/$repo/actions/runners/registration-token" --jq .token); fi
    [ -n "$tok" ] || { echo "runner.sh: no registration token for $repo" >&2; exit 1; }
    setup
    top=$home/repos/$name
    stop "$name"
    as_user "mkdir -p '$top/home' '$top/tmp'"
    jobs_path=$path
    if [ "$os" = Linux ]; then
        jobs_path=$top/home/bin:$path
        # (cgroupfs and a file for events: the service has no user session
        # for systemd's.)
        as_user "mkdir -p '$top/home/bin' '$top/home/.config/containers' && cat > '$top/home/.config/containers/containers.conf'" <<END
[engine]
cgroup_manager = "cgroupfs"
events_logger = "file"
END
        as_user "cat > '$top/home/bin/docker' && chmod 755 '$top/home/bin/docker'" <<'END'
#!/bin/sh
# docker for jobs written for GitHub's machines (.github/ci/runner.sh):
# rootless Podman, the account's own user in the container as it is there.
if [ "${1:-}" = run ]; then shift; exec podman run --userns=keep-id "$@"; fi
exec podman "$@"
END
    fi
    as_user "[ -f '$top/runner/.runner' ]" || fetch_runner "$top"
    # The service registers the runner itself, the first time it starts (in
    # its own context, not sudo's: config.sh run through sudo -u on the Mac
    # waited forever), with the registration token left for it here (good
    # for an hour, and emptied once used).
    printf '%s\n' "$tok" | as_user "umask 077 && cat > '$top/registration'"
    as_user "cat > '$top/start.sh' && chmod 755 '$top/start.sh'" <<END
#!/bin/sh
# The runner of $repo's jobs, started by its service (.github/ci/runner.sh).
cd '$top/runner' || exit 1
if [ ! -f .runner ]; then
    [ -s ../registration ] || { echo "no registration token: run runner.sh add $repo again"; sleep 600; exit 1; }
    ./config.sh --unattended --replace --url 'https://github.com/$repo' --token "\$(cat ../registration)" \\
        --name '$label' --labels '$label' --work _work </dev/null || { sleep 60; exit 1; }
fi
: > ../registration
# (The jobs' PATH is .path's, which config.sh writes from its own.)
printf '%s\n' "\$PATH" > .path
exec ./run.sh
END
    if [ "$os" = Darwin ]; then
        log=/Library/Logs/$(service "$name").log
        touch "$log" && chown "$user:$user" "$log" && chmod 644 "$log"
        plist=$units/$(service "$name").plist
        { plist_head "$(service "$name")"; cat <<END
  <key>ProgramArguments</key><array><string>/bin/sh</string><string>$top/start.sh</string></array>
  <key>WorkingDirectory</key><string>$top</string>
  <key>EnvironmentVariables</key><dict>
    <key>HOME</key><string>$top/home</string>
    <key>TMPDIR</key><string>$top/tmp</string>
    <key>USER</key><string>$user</string>
    <key>LANG</key><string>en_US.UTF-8</string>
    <key>PATH</key><string>$jobs_path</string>
    <key>ACTIONS_RUNNER_HOOK_JOB_STARTED</key><string>$lib/job-started.sh</string>
  </dict>
  <key>RunAtLoad</key><true/>
  <key>KeepAlive</key><true/>
  <key>Nice</key><integer>5</integer>
  <key>StandardOutPath</key><string>$log</string>
  <key>StandardErrorPath</key><string>$log</string>
</dict>
</plist>
END
        } > "$plist"
        chmod 644 "$plist"
    else
        log="journalctl -u $(service "$name")"
        cat > "$units/$(service "$name")" <<END
[Unit]
Description=GitHub Actions runner for $repo (runner.sh)
After=network-online.target
Wants=network-online.target

[Service]
User=$user
Group=$user
WorkingDirectory=$top
ExecStart=$top/start.sh
Environment=HOME=$top/home XDG_RUNTIME_DIR=/run/gitrunner-$name LANG=en_US.UTF-8 PATH=$jobs_path
Environment=ACTIONS_RUNNER_HOOK_JOB_STARTED=$lib/job-started.sh
RuntimeDirectory=gitrunner-$name
RuntimeDirectoryMode=0700
ProtectHome=yes
InaccessiblePaths=-/mnt -/media -/run/media
Nice=5
Restart=always
RestartSec=10
KillSignal=SIGTERM
TimeoutStopSec=5min

[Install]
WantedBy=multi-user.target
END
    fi
    printf '%s\n' "$repo" > "$lib/repos/$name"
    start "$name"
    # (Registered within a minute; its log says why not.)
    i=0
    while ! as_user "[ -f '$top/runner/.runner' ]" && [ "$i" -lt 60 ]; do sleep 2; i=$((i + 1)); done
    if as_user "[ -f '$top/runner/.runner' ]"; then
        echo "runner.sh: $(uname -n) runs $repo's jobs, runs-on: [self-hosted, $label], as $user"
    else
        echo "runner.sh: not registered yet; see $log" >&2
        exit 1
    fi
}

# (What is removed is named whole here, each path written out, not made of
# variables that could be empty: this runs as root.)
remove() {
    name=$(name_of "$1")
    stop "$name"
    # (Taken off GitHub's list by the id it was given.)
    id=$(as_user "cat '$home/repos/$name/runner/.runner'" 2>/dev/null | python3 -c 'import json, sys
print(json.loads(sys.stdin.buffer.read().decode("utf-8-sig"))["agentId"])' 2>/dev/null || true)
    if [ -n "$id" ] && owner_gh api -X DELETE "repos/$1/actions/runners/$id"; then echo "runner.sh: taken off $1's list"
    else echo "runner.sh: not taken off $1's list: do it in its Settings, Actions, Runners" >&2; fi
    if [ "$os" = Darwin ]; then
        rm -f "/Library/LaunchDaemons/gitrunner.$name.plist" "/Library/Logs/gitrunner.$name.log" "/Library/gitrunner/repos/$name"
        rm -rf "/Users/_gitrunner/repos/$name"
    else
        rm -f "/etc/systemd/system/gitrunner-$name.service" "/usr/local/lib/gitrunner/repos/$name"
        rm -rf "/var/lib/gitrunner/repos/$name"
        systemctl daemon-reload
    fi
    echo "runner.sh: $(uname -n) no longer runs $1's jobs"
}

uninstall() {
    for n in $(repos); do remove "$(cat "$lib/repos/$n")"; done
    stop hand
    pkill -9 -u "$user" 2>/dev/null || true
    if [ "$os" = Darwin ]; then
        rm -f /Library/LaunchDaemons/gitrunner.hand.plist /var/run/gitrunner.sock
        rm -rf /Library/gitrunner /Users/_gitrunner
        dscl . -delete /Users/_gitrunner 2>/dev/null || true
        dscl . -delete /Groups/_gitrunner 2>/dev/null || true
    else
        rm -f /etc/systemd/system/gitrunner-hand.socket /etc/systemd/system/gitrunner-hand@.service
        rm -rf /usr/local/lib/gitrunner /var/lib/gitrunner
        systemctl daemon-reload
        userdel gitrunner 2>/dev/null || true
    fi
    echo "runner.sh: $user removed from $(uname -n)"
}

status() {
    if id "$user" >/dev/null 2>&1; then id "$user"; else echo "no account $user"; return; fi
    if [ -S "$sock" ]; then echo "tests by hand: $sock"; else echo "tests by hand: no $sock"; fi
    for n in $(repos); do
        r=$(cat "$lib/repos/$n")
        if [ "$os" = Darwin ]; then on=$(launchctl print "system/$(service "$n")" 2>/dev/null | awk '$1 == "state" { print $3; exit }')
        else on=$(systemctl is-active "$(service "$n")" || true); fi
        echo "$r: ${on:-stopped}"
        gh api "repos/$r/actions/runners" --jq '.runners[] | "  \(.name)  \(.status)  busy=\(.busy)  \([.labels[].name] | join(","))"' 2>/dev/null || true
    done
}

case "${1:-}" in
add|remove) [ -n "${2:-}" ] || { echo "runner.sh: which repository? $1 OWNER/REPO" >&2; exit 2; }
    need_root "$1"; "$1" "$2" "${3:-}" ;;
setup) need_root setup; setup; echo "runner.sh: $SUDO_USER can run programs as $user on $(uname -n)" ;;
uninstall) need_root uninstall; uninstall ;;
pause) need_root pause; for n in $(repos); do stop "$n"; done; echo "runner.sh: paused, until: sudo runner.sh resume" ;;
resume) need_root resume; for n in $(repos); do start "$n"; done; echo "runner.sh: resumed" ;;
status) status ;;
*) echo "usage: sudo .github/ci/runner.sh add OWNER/REPO [--public] | remove OWNER/REPO | setup | pause | resume | uninstall; .github/ci/runner.sh status" >&2; exit 2 ;;
esac

#!/bin/sh
# This machine as a runner of tests.yml's jobs, used when it is free: the
# Mac's runs the macOS jobs (label blit-mac), the Arch box's the Linux ones
# (blit-arch). tests.yml's first job asks GitHub which runners are online
# and idle (the secret RUNNERS_TOKEN: a fine-grained token that can read the
# repository's administration, nothing else) and sends the jobs here only
# then, and only for a push to main, a run by hand, or a pull request from
# this repository's own branches, never a fork's. Otherwise GitHub's own
# machines run them, as before.
#
#   sudo .github/ci/runner.sh install     make the user, register the runner and start it
#   sudo .github/ci/runner.sh uninstall   stop it, unregister it, remove the user and its home
#   sudo .github/ci/runner.sh pause       stop it (a job it is running fails), still registered
#   sudo .github/ci/runner.sh resume      start it again
#   .github/ci/runner.sh status           is it running, and what GitHub sees
#
# (To turn one off from anywhere, without sudo or the machine: the
# repository variable BLIT_RUNNERS_OFF, "mac", "arch" or "all", which
# tests.yml's first job reads: gh variable set BLIT_RUNNERS_OFF -b all
# -R ESiegman/blit, and gh variable delete BLIT_RUNNERS_OFF -R
# ESiegman/blit to turn them on again.)
#
# install and uninstall ask GitHub for a registration (or removal) token
# with gh, as the user who ran sudo (signed in as the repository's owner),
# or take one in RUNNER_TOKEN.
#
# The runner is its own user, with its own home and no rights over anyone
# else's files: on macOS _blitci, a launchd daemon (no window server: the
# suites draw offscreen), its tools Homebrew's, installed by hand (the
# workflow installs nothing there: see the Libraries step); on Arch blitci,
# a systemd service that cannot see /home, running the Linux jobs' container
# with rootless Podman (its `docker` is Podman with --userns=keep-id, so that
# `-u "$(id -u):$(id -g)"` is the runner's own user in the container, as on
# GitHub's machines). It runs at nice 5, behind whatever else the machine
# is doing.
set -eu
PATH=$PATH:/opt/homebrew/bin:/usr/local/bin
repo=ESiegman/blit
os=$(uname -s)
case "$os" in
Darwin) user=_blitci home=/Users/_blitci label=blit-mac plat=osx-arm64
        plist=/Library/LaunchDaemons/com.github.esiegman.blit-runner.plist ;;
Linux)  user=blitci home=/var/lib/blitci label=blit-arch plat=linux-x64
        unit=/etc/systemd/system/blit-runner.service ;;
*) echo "runner.sh: macOS or Linux only" >&2; exit 2 ;;
esac
runner=$home/actions-runner
if command -v sha256sum >/dev/null; then sha=sha256sum; else sha="shasum -a 256"; fi

as_user() { sudo -u "$user" -H env HOME="$home" sh -c "$1"; }

# A registration or removal token, from gh as the user who ran sudo.
token() {
    if [ -n "${RUNNER_TOKEN:-}" ]; then printf '%s' "$RUNNER_TOKEN"; return; fi
    gh=$(command -v gh) || { echo "runner.sh: no gh; pass RUNNER_TOKEN" >&2; exit 1; }
    sudo -u "${SUDO_USER:?run with sudo}" "$gh" api -X POST "repos/$repo/actions/runners/$1-token" --jq .token
}

make_user() {
    if [ "$os" = Darwin ]; then
        if ! dscl . -read "/Users/$user" >/dev/null 2>&1; then
            # (A free id under 500: a hidden service account, as macOS's own.)
            id=400
            while dscl . -list /Users UniqueID | awk '{print $2}' | grep -qx "$id" \
                || dscl . -list /Groups PrimaryGroupID | awk '{print $2}' | grep -qx "$id"; do id=$((id + 1)); done
            dscl . -create "/Groups/$user"
            dscl . -create "/Groups/$user" PrimaryGroupID "$id"
            dscl . -create "/Groups/$user" RealName "blit CI"
            dscl . -create "/Groups/$user" Password '*'
            dscl . -create "/Users/$user"
            dscl . -create "/Users/$user" UniqueID "$id"
            dscl . -create "/Users/$user" PrimaryGroupID "$id"
            dscl . -create "/Users/$user" RealName "blit CI"
            dscl . -create "/Users/$user" UserShell /usr/bin/false
            dscl . -create "/Users/$user" NFSHomeDirectory "$home"
            dscl . -create "/Users/$user" Password '*'
            dscl . -create "/Users/$user" IsHidden 1
        fi
        mkdir -p "$home"
        chown "$user:$user" "$home"
        # (The debugger suites: debugserver needs task_for_pid, and macOS
        # asks for a password before granting it, which a daemon with no
        # screen cannot give: each suite failed with "a non-interactive
        # debug session". DevToolsSecurity alone is not enough, since
        # system.privilege.taskport still asks members of _developer to
        # authenticate. The is-developer rule grants it to them without
        # asking: the runner and the Mac's admins, each still only for its
        # own processes.)
        dseditgroup -o edit -a "$user" -t user _developer
        DevToolsSecurity -enable >/dev/null
        security authorizationdb write system.privilege.taskport is-developer >/dev/null 2>&1
    else
        # (Not pacman -Sy here: a refreshed database with the rest left as
        # it is, a partial upgrade, is what Arch says never to do.)
        pacman -S --needed --noconfirm podman || {
            echo "runner.sh: pacman could not install podman. If its mirrors said 404, the package list is older than theirs: run sudo pacman -Syu, then this again." >&2
            exit 1
        }
        # (A user, not a system one: those get no subordinate ids, which
        # rootless Podman needs.)
        id "$user" >/dev/null 2>&1 || useradd -m -d "$home" -s /usr/bin/nologin -c "blit CI" "$user"
        grep -q "^$user:" /etc/subuid || usermod --add-subuids 300000000-300065535 "$user"
        grep -q "^$user:" /etc/subgid || usermod --add-subgids 300000000-300065535 "$user"
        as_user 'mkdir -p "$HOME/bin" "$HOME/.config/containers"'
        # (cgroupfs and a file for events: the service has no user session
        # for systemd's.)
        as_user 'printf "[engine]\ncgroup_manager = \"cgroupfs\"\nevents_logger = \"file\"\n" > "$HOME/.config/containers/containers.conf"'
        as_user 'cat > "$HOME/bin/docker"' <<'EOF'
#!/bin/sh
# docker for tests.yml's Linux jobs (.github/ci/runner.sh): rootless Podman,
# the runner's own user in the container as on GitHub's machines.
if [ "${1:-}" = run ]; then shift; exec podman run --userns=keep-id "$@"; fi
exec podman "$@"
EOF
        chmod 755 "$home/bin/docker"
    fi
    chmod 700 "$home"
}

fetch_runner() {
    # The latest release of GitHub's runner, checked against the sum GitHub
    # gives for it.
    url='' sum=''
    eval "$(curl -fsSL https://api.github.com/repos/actions/runner/releases/latest | python3 -c '
import json, sys
r = json.load(sys.stdin)
v = r["tag_name"].lstrip("v")
a = next(a for a in r["assets"] if a["name"] == "actions-runner-'"$plat"'-%s.tar.gz" % v)
print("url=%s sum=%s" % (a["browser_download_url"], a["digest"].split(":", 1)[1]))')"
    as_user "rm -rf '$runner' && mkdir -p '$runner' && cd '$runner' && curl -fsSL -o runner.tar.gz '$url' \
        && echo '$sum  runner.tar.gz' | $sha -c - >/dev/null && tar -xzf runner.tar.gz && rm runner.tar.gz"
}

install() {
    [ "$(id -u)" = 0 ] || { echo "runner.sh: run install with sudo" >&2; exit 1; }
    cd /    # (the runner's user cannot see the folder sudo was run from)
    tok=$(token registration)
    make_user
    # (A runner not registered yet, or left half done, starts again from a
    # fresh copy.)
    [ -f "$runner/.runner" ] || fetch_runner
    if [ "$os" = Darwin ]; then
        path=/opt/homebrew/bin:/opt/homebrew/sbin:/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin
        log=/Library/Logs/blit-runner.log
    else
        path=$home/bin:/usr/local/bin:/usr/bin:/bin
    fi
    # The service registers the runner itself, the first time it starts (in
    # its own context, not sudo's: config.sh run through sudo -u on the Mac
    # waited forever), with the registration token left for it here, then
    # runs it.
    as_user "cd '$runner' && printf '%s\n' '$path' > .path && printf 'LANG=en_US.UTF-8\n' > .env \
        && umask 077 && printf '%s\n' '$tok' > '$home/.registration'"
    as_user "cat > '$home/start.sh' && chmod 755 '$home/start.sh'" <<EOF
#!/bin/sh
# The runner of $repo's $label jobs, started by its service (.github/ci/runner.sh).
cd '$runner' || exit 1
# (The jobs' PATH is .path's, which config.sh writes from its own: so set
# first, and written again after.)
PATH='$path'
export PATH
if [ ! -f .runner ]; then
    [ -s '$home/.registration' ] || { echo "no registration token: run sudo .github/ci/runner.sh install again"; sleep 600; exit 1; }
    ./config.sh --unattended --replace --url 'https://github.com/$repo' --token "\$(cat '$home/.registration')" \\
        --name "\$(uname -n)" --labels '$label' --work _work </dev/null || { sleep 60; exit 1; }
fi
rm -f '$home/.registration'
printf '%s\n' "\$PATH" > .path
exec ./run.sh
EOF
    if [ "$os" = Darwin ]; then
        touch "$log" && chown "$user:$user" "$log" && chmod 644 "$log"
        cat > "$plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>Label</key><string>com.github.esiegman.blit-runner</string>
  <key>UserName</key><string>$user</string>
  <key>GroupName</key><string>$user</string>
  <key>ProgramArguments</key><array><string>$home/start.sh</string></array>
  <key>WorkingDirectory</key><string>$runner</string>
  <key>EnvironmentVariables</key><dict>
    <key>HOME</key><string>$home</string>
    <key>USER</key><string>$user</string>
    <key>PATH</key><string>$path</string>
  </dict>
  <key>RunAtLoad</key><true/>
  <key>KeepAlive</key><true/>
  <key>Nice</key><integer>5</integer>
  <key>StandardOutPath</key><string>$log</string>
  <key>StandardErrorPath</key><string>$log</string>
</dict>
</plist>
EOF
        launchctl bootout system "$plist" 2>/dev/null || true
        pkill -u "$user" 2>/dev/null || true
        launchctl bootstrap system "$plist"
    else
        cat > "$unit" <<EOF
[Unit]
Description=GitHub Actions runner for $repo's tests (.github/ci/runner.sh)
After=network-online.target
Wants=network-online.target

[Service]
User=$user
Group=$user
WorkingDirectory=$runner
ExecStart=$home/start.sh
Environment=HOME=$home XDG_RUNTIME_DIR=/run/$user
RuntimeDirectory=$user
RuntimeDirectoryMode=0700
ProtectHome=yes
Nice=5
Restart=always
RestartSec=10
KillSignal=SIGTERM
TimeoutStopSec=5min

[Install]
WantedBy=multi-user.target
EOF
        # (The whole runner stopped, its listener too: one left from before
        # holds GitHub's session, with the PATH it started with.)
        systemctl stop blit-runner.service 2>/dev/null || true
        pkill -u "$user" 2>/dev/null || true
        systemctl daemon-reload
        systemctl enable blit-runner.service
        systemctl start blit-runner.service
    fi
    # (Registered within a minute; its log says why not.)
    i=0
    while [ ! -f "$runner/.runner" ] && [ "$i" -lt 60 ]; do sleep 2; i=$((i + 1)); done
    if [ -f "$runner/.runner" ]; then
        echo "runner.sh: $(uname -n) runs $repo's $label jobs as $user"
    else
        echo "runner.sh: not registered yet; see ${log:-journalctl -u blit-runner}" >&2
        exit 1
    fi
}

uninstall() {
    [ "$(id -u)" = 0 ] || { echo "runner.sh: run uninstall with sudo" >&2; exit 1; }
    cd /
    if [ "$os" = Darwin ]; then
        launchctl bootout system "$plist" 2>/dev/null || true
        rm -f "$plist" /Library/Logs/blit-runner.log
    else
        systemctl disable --now blit-runner.service 2>/dev/null || true
        rm -f "$unit"
        systemctl daemon-reload
    fi
    # (Taken off GitHub's list by name, with gh as the user who ran sudo.)
    if gh=$(command -v gh) && [ -n "${SUDO_USER:-}" ]; then
        name=$(uname -n)
        for id in $(sudo -u "$SUDO_USER" "$gh" api "repos/$repo/actions/runners" --jq ".runners[] | select(.name == \"$name\") | .id"); do
            sudo -u "$SUDO_USER" "$gh" api -X DELETE "repos/$repo/actions/runners/$id" && echo "runner.sh: $name taken off GitHub"
        done
    fi
    if [ "$os" = Darwin ]; then
        pkill -u "$user" 2>/dev/null || true
        dscl . -delete "/Users/$user" 2>/dev/null || true
        dscl . -delete "/Groups/$user" 2>/dev/null || true
        rm -rf "$home"
    else
        pkill -u "$user" 2>/dev/null || true
        userdel -r "$user" 2>/dev/null || true
    fi
    echo "runner.sh: $(uname -n) no longer runs $repo's jobs"
}

pause() {
    [ "$(id -u)" = 0 ] || { echo "runner.sh: run pause with sudo" >&2; exit 1; }
    if [ "$os" = Darwin ]; then
        launchctl bootout system "$plist" 2>/dev/null || true
    else
        systemctl stop blit-runner.service
    fi
    pkill -u "$user" 2>/dev/null || true
    echo "runner.sh: paused; GitHub's machines run the $label jobs until: sudo .github/ci/runner.sh resume"
}

resume() {
    [ "$(id -u)" = 0 ] || { echo "runner.sh: run resume with sudo" >&2; exit 1; }
    if [ "$os" = Darwin ]; then
        launchctl bootstrap system "$plist"
    else
        systemctl start blit-runner.service
    fi
    echo "runner.sh: resumed"
}

status() {
    if [ "$os" = Darwin ]; then
        launchctl print system/com.github.esiegman.blit-runner 2>/dev/null | grep -E '^\s*(state|pid|last exit code) =' || echo "not loaded"
        tail -5 /Library/Logs/blit-runner.log 2>/dev/null || true
    else
        systemctl is-active blit-runner.service || true
    fi
    gh api "repos/$repo/actions/runners" --jq '.runners[] | "\(.name)  \(.status)  busy=\(.busy)  \([.labels[].name] | join(","))"' 2>/dev/null || true
}

case "${1:-}" in
install) install ;;
uninstall) uninstall ;;
pause) pause ;;
resume) resume ;;
status) status ;;
*) echo "usage: sudo .github/ci/runner.sh install | uninstall | pause | resume; .github/ci/runner.sh status" >&2; exit 2 ;;
esac

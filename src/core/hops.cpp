#include "hops.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <format>

#include "common.hpp"
#include "fnv.hpp"
#include "paths.hpp"
#include "shell.hpp"
#include "uri.hpp"

namespace blit {

namespace {

using Words = std::vector<std::string>;

Words with(Words words, const Words& command) {
    words.insert(words.end(), command.begin(), command.end());
    return words;
}

Words container_args(const Words& parts, const std::string& user, const Words& command) {
    Words w = {"exec", "-i"};
    if (!user.empty()) w.insert(w.end(), {"-u", user});
    // (A name has no +, but it is docker's to say so.)
    std::string name = parts[0];
    for (size_t i = 1; i < parts.size(); ++i) name += "+" + parts[i];
    w.push_back(name);
    return with(std::move(w), command);
}

// NAMESPACE+POD+CONTAINER, NAMESPACE+POD, or POD. (kubectl exec has no user: the container's own.)
Words pod_args(const Words& parts, const std::string&, const Words& command) {
    Words w = {"exec", "-i"};
    if (parts.size() >= 2) w.insert(w.end(), {"-n", parts[0]});
    w.push_back(parts.size() >= 2 ? parts[1] : parts[0]);
    if (parts.size() >= 3) w.insert(w.end(), {"-c", parts[2]});
    w.push_back("--");
    return with(std::move(w), command);
}

// JOB, or JOB+NODE for one that has several: a step of the job's beside what
// it runs (--overlap), on all of the node that is the job's (not bound to
// the one CPU of its one task), and what is written passed on as it comes
// (--unbuffered: srun otherwise holds a line until it ends, and the agent's
// answers are not lines).
Words srun_args(const Words& parts, const std::string&, const Words& command) {
    Words w = {"--jobid=" + parts[0], "--overlap", "--unbuffered", "--nodes=1", "--ntasks=1", "--cpu-bind=none"};
    if (parts.size() >= 2) w.push_back("--nodelist=" + parts[1]);
    return with(std::move(w), command);
}

// (The command as one word: condor_ssh_to_job hands it to a shell there, as ssh does.)
Words condor_args(const Words& parts, const std::string&, const Words& command) { return {parts[0], sh_join(command)}; }

// (--no-tty: a terminal of its own would echo, and change, what the agent says.)
Words distrobox_args(const Words& parts, const std::string&, const Words& command) { return with({"enter", "--no-tty", "--name", parts[0], "--"}, command); }

// (--workdir: else the folder blit runs in, which may not be there. The arguments are quoted by limactl.)
Words lima_args(const Words& parts, const std::string&, const Words& command) { return with({"shell", "--workdir", "/", parts[0]}, command); }

Words orbstack_args(const Words& parts, const std::string& user, const Words& command) {
    Words w = {"run", "-m", parts[0], "-w", "/"};
    if (!user.empty()) w.insert(w.end(), {"-u", user});
    w.push_back("--");
    return with(std::move(w), command);
}

// NAME: a flake's folder, with #SHELL for one but its default, or a file
// (shell.nix, default.nix) a shell is made from.
Words nix_args(const Words& parts, const std::string&, const Words& command) {
    const std::string at = percent_decoded(parts[0]);
    Words w = {"develop", "--extra-experimental-features", "nix-command flakes"};
    if (at.ends_with(".nix")) w.push_back("--file");
    w.insert(w.end(), {at, "--command"});
    return with(std::move(w), command);
}

// (--exec: the command as it is, with no shell of the distribution's.)
Words wsl_args(const Words& parts, const std::string& user, const Words& command) {
    std::string name = parts[0];
    for (size_t i = 1; i < parts.size(); ++i) name += "+" + parts[i];
    Words w = {"-d", name};
    if (!user.empty()) w.insert(w.end(), {"-u", user});
    w.push_back("--exec");
    return with(std::move(w), command);
}

// Kubernetes's pods that run, in every namespace; or, where that may not be
// asked, in the one kubectl is in: a line each, its columns apart.
constexpr const char* kPodList =
    "g() { \"$p\" get pods \"$@\" --field-selector=status.phase=Running --request-timeout=10s --no-headers "
    "-o 'custom-columns=NS:.metadata.namespace,POD:.metadata.name,NODE:.spec.nodeName,IN:.spec.containers[*].name'; }; "
    "g --all-namespaces 2>/dev/null || g";

// A batch system's jobs of the user's that run, a line each: its number,
// nodes, time and queue between bars, and its name last, which may hold one.
constexpr const char* kSlurmList = "exec \"$p\" --me --noheader --states=RUNNING --format=\"%i|%N|%M|%P|%j\"";
constexpr const char* kCondorList =
    "exec \"$p\" -constraint \"JobStatus == 2\" -format \"%d.\" ClusterId -format \"%d|\" ProcId -format \"%s|||\" RemoteHost "
    "-format \"%s\\n\" \"ifThenElse(JobBatchName is undefined, Cmd, JobBatchName)\"";

// The folder's flake.nix, and its shell.nix (or default.nix), or the nearest
// folder's above it that has one; and the shells the flake has for this
// system (nothing built, nothing written; not asked for where it is to be quick,
// as the flake is then read by Nix).
constexpr const char* kNixList =
    "d=$1; [ -n \"$d\" ] || exit 0; "
    "while :; do found=; [ -f \"$d/flake.nix\" ] && found=1; for f in shell.nix default.nix; do [ -f \"$d/$f\" ] && { found=1; echo \"file $d/$f\"; break; }; done; "
    "[ -n \"$found\" ] && break; case \"$d\" in /|.|\"\") exit 0;; esac; d=$(dirname \"$d\"); done; "
    "[ -f \"$d/flake.nix\" ] || exit 0; echo \"flake $d\"; [ -z \"${2:-}\" ] || exit 0; "
    "e=$(mktemp) || exit 0; "
    "if s=$(\"$p\" eval --extra-experimental-features 'nix-command flakes' --no-write-lock-file --impure --json \"$d#devShells\" "
    "--apply 's: builtins.attrNames (s.${builtins.currentSystem} or {})' 2>\"$e\"); then echo \"shells $s\"; "
    "else w=$(grep 'error:' \"$e\" | tail -n 1); case \"$w\" in *'does not provide attribute'*) ;; *) echo \"why $w\";; esac; fi; rm -f \"$e\"";

constexpr HopKind kKinds[] = {
    {.scheme = "docker", .program = "docker", .own = "BLIT_DOCKER", .called = "docker exec",
     .what = "Docker container", .group = MachineGroup::kContainers, .list = "exec \"$p\" ps --no-trunc --format '{{json .}}'",
     .over = {}, .here = true, .args = container_args},
    {.scheme = "podman", .program = "podman", .own = "BLIT_PODMAN", .called = "podman exec",
     .what = "Podman container", .group = MachineGroup::kContainers, .list = "exec \"$p\" ps --format json",
     .over = {}, .here = true, .args = container_args},
    {.scheme = "k8s", .program = "kubectl", .own = "BLIT_KUBECTL", .called = "kubectl exec",
     .what = "Kubernetes pod", .group = MachineGroup::kPods, .list = kPodList,
     .over = {}, .args = pod_args},
    {.scheme = "slurm", .program = "srun", .own = "BLIT_SRUN", .called = "srun",
     .what = "Slurm job's node", .group = MachineGroup::kJobs, .list = kSlurmList, .lister = "squeue",
     .job = true, .holds = true, .over = "xpired or invalid job", .args = srun_args},
    {.scheme = "condor", .program = "condor_ssh_to_job", .own = "BLIT_CONDOR_SSH", .called = "condor_ssh_to_job",
     .what = "HTCondor job's node", .group = MachineGroup::kJobs, .list = kCondorList, .lister = "condor_q",
     .job = true, .over = "is it still in the queue", .args = condor_args},
    {.scheme = "distrobox", .program = "distrobox", .own = "BLIT_DISTROBOX", .called = "distrobox enter",
     .what = "Distrobox", .group = MachineGroup::kEnvs, .list = "exec \"$p\" list --no-color",
     .slow = true, .here = true, .same_home = true, .args = distrobox_args},
    {.scheme = "lima", .program = "limactl", .own = "BLIT_LIMACTL", .called = "limactl shell",
     .what = "Lima virtual machine", .group = MachineGroup::kEnvs, .list = "exec \"$p\" list --json",
     .here = true, .args = lima_args},
    {.scheme = "orbstack", .program = "orbctl", .own = "BLIT_ORBCTL", .called = "orbctl run",
     .what = "OrbStack machine", .group = MachineGroup::kEnvs, .list = "exec \"$p\" list --format json",
     .here = true, .args = orbstack_args},
    {.scheme = "nix", .program = "nix", .own = "BLIT_NIX", .called = "nix develop",
     .what = "Nix shell", .group = MachineGroup::kEnvs, .list = kNixList,
     .slow = true, .here = true, .same_home = true, .path = true, .keeps_env = true, .args = nix_args},
    {.scheme = "wsl", .program = "wsl.exe", .own = "BLIT_WSL", .called = "wsl.exe",
     .what = "WSL distribution", .group = MachineGroup::kWsl, .list = "--list --verbose",
     .idles = true, .windows = true, .over = {}, .args = wsl_args},
};

// NAME of "SCHEME:NAME@MACHINE", at its +.
Words name_parts(std::string_view host) {
    host.remove_prefix(host.find(':') + 1);
    host = host.substr(0, host.find('@'));
    Words parts;
    for (;;) {
        const size_t plus = host.find('+');
        parts.emplace_back(host.substr(0, plus));
        if (plus == std::string_view::npos) return parts;
        host.remove_prefix(plus + 1);
    }
}

bool holds_word(std::string_view text, std::string_view word) {  // (whatever its case)
    return !std::ranges::search(text, word, [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == b; }).empty();
}

}  // namespace

std::span<const HopKind> hop_kinds() { return kKinds; }

const HopKind* hop_kind(std::string_view host) {
    for (const HopKind& k : kKinds)
        if (host.size() > k.scheme.size() && host[k.scheme.size()] == ':' && host.starts_with(k.scheme)) return &k;
    return nullptr;
}

const HopKind* hop_scheme(std::string_view path) {
    const HopKind* k = hop_kind(path);
    return k && path.substr(k->scheme.size()).starts_with("://") ? k : nullptr;
}

bool throwaway_path(std::string_view path) { return hop_scheme(path) && path.substr(path.find("://") + 3).starts_with(kThrowawayName); }

std::string hop_name(std::string_view path) { return percent_encoded(path, "-._"); }

std::string hop_label(std::string_view host) {
    const HopKind* k = hop_kind(host);
    if (!k || !k->path) return std::string(host);
    const size_t on = host.find('@');
    std::string at = percent_decoded(host.substr(k->scheme.size() + 1, on == std::string_view::npos ? on : on - k->scheme.size() - 1)), which;
    if (const size_t hash = at.rfind('#'); hash != std::string::npos) which = at.substr(hash), at.resize(hash);
    else if (at.ends_with(".nix")) at.resize(at.rfind('/') == std::string::npos ? 0 : at.rfind('/'));  // (a shell.nix: its folder)
    while (at.size() > 1 && at.back() == '/') at.pop_back();
    return std::string(k->scheme) + ":" + (at.size() > 1 ? at.substr(at.rfind('/') + 1) : "/") + which + (on == std::string_view::npos ? std::string() : std::string(host.substr(on)));
}

std::string_view hop_what(std::string_view host) {
    const HopKind* k = hop_kind(host);
    return k ? std::string_view(k->what) : std::string_view("ssh");
}

std::vector<std::string> hop_list(const HopKind& k, const std::string& folder, bool quick) {
    if (k.windows) {  // (Windows's own: there may be no sh)
        Words w = {k.program};
        for (std::string_view rest = k.list; !rest.empty();) {
            const size_t space = rest.find(' ');
            w.emplace_back(rest.substr(0, space));
            rest.remove_prefix(space == std::string_view::npos ? rest.size() : space + 1);
        }
        return w;
    }
    const std::string program = k.lister ? sh_word(k.lister) : hop_program(k);
    Words w = {"/bin/sh", "-c", sh_path_with_installs() + "p=" + program + "; command -v \"$p\" >/dev/null 2>&1 || { echo " + std::string(kHopNone) + "; exit 0; }; " + k.list, "sh", folder};
    if (quick) w.emplace_back("quick");
    return w;
}

std::string hop_program(const HopKind& k) { return std::string("\"${") + k.own + ":-" + k.program + "}\""; }

std::string hop_agent_folder(std::string_view host) {
    const HopKind* k = hop_kind(host);
    if (!k || !k->same_home) return {};
    // (Its name to be read, and a hash of all of it, which tells two of one name apart.)
    const std::string_view whole = host.substr(0, host.find('@'));
    const u64 h = fnv1a(whole, kFnvShortStart);
    std::string name = hop_label(whole).substr(0, 60);
    for (char& c : name)
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '.' && c != '-' && c != '_') c = '-';
    return std::format("~/.cache/blit/{}-{:08x}", name, static_cast<u32>(h ^ (h >> 32)));
}

// (The account's shell is asked of the machine, as `nix develop` puts its
// own bash in $SHELL. nix's TMPDIR goes when the connection does, and what
// was started here may not. The bash integration's BLIT_SHELL_LOGIN reads
// /etc/profile: shell/bash.bash.)
const std::string_view kHopShell =
    "case \"${TMPDIR:-}\" in */nix-shell*) unset TMPDIR TMP TEMP TEMPDIR;; esac; "
    "s=$( { getent passwd \"$(id -un)\" || grep \"^$(id -un):\" /etc/passwd; } 2>/dev/null | head -n 1 | cut -d: -f7); "
    "[ -x /usr/bin/dscl ] && s=$(/usr/bin/dscl . -read \"/Users/$(id -un)\" UserShell 2>/dev/null | sed \"s/^UserShell: //\"); "
    "case \"${s##*/}\" in \"\"|false|nologin) s=${SHELL:-/bin/sh};; esac; [ -x \"$s\" ] || s=${SHELL:-/bin/sh}; "
    "if mkdir -p \"$d/shell\" 2>/dev/null; then w=\"$d/shell/${s##*/}\"; "
    "printf \"%s\\n\" \"#!/bin/sh\" \"# (made by blit: the shell in a Nix shell, never a login shell, which would set its PATH anew)\" "
    "\"unset BLIT_SHELL_LOGIN\" \"case \\\"\\${1:-}\\\" in -l) shift;; -lc) shift; set -- -c \\\"\\$@\\\";; esac\" \"exec \\\"$s\\\" \\\"\\$@\\\"\" >\"$w.$$\" "
    "&& chmod +x \"$w.$$\" && mv -f \"$w.$$\" \"$w\" && SHELL=$w && export SHELL; fi; ";

std::string hop_machine(std::string_view host) {
    const size_t on = host.find('@');
    return hop_host(host) && on != std::string_view::npos ? std::string(host.substr(on + 1)) : std::string();
}

std::vector<std::string> hop_exec(std::string_view host, const std::string& user, const std::vector<std::string>& command, bool there, const std::vector<std::string>& hold) {
    const HopKind* k = hop_kind(host);
    if (!k) return {};
    const Words parts = name_parts(host);
    const Words args = k->args(parts, user, command);
    if (!there && hold.empty()) {
        const char* own = std::getenv(k->own);
        std::string program = own && *own ? own : k->program;
        // (One hop_list finds off the PATH, as a blit started from the Dock has it: by its full path.)
        if (program == k->program && program_on_path(program).empty())
            if (std::string at = program_on_path(program, path_with_installs()); !at.empty()) program = std::move(at);
        return with({std::move(program)}, args);
    }
    std::string text = "exec " + hop_program(*k) + " \"$@\"";
    // (Apart: in a session of its own where there is a setsid, and nobody's
    // child, so that what ends the connection's program does not end it.)
    if (!hold.empty()) text = "( $(command -v setsid) " + hop_program(*k) + " " + sh_join(k->args(parts, user, hold)) + " </dev/null >/dev/null 2>&1 & ); " + text;
    return with({"/bin/sh", "-c", text, "sh"}, args);
}

std::vector<std::string> hop_exec_windows(std::string_view host, const std::string& user, const std::vector<std::string>& command) {
    const HopKind* k = hop_kind(host);
    return k ? with({k->program}, k->args(name_parts(host), user, command)) : Words();
}

std::string hop_job_folder(std::string_view host) {
    std::string id(host.substr(0, host.find_first_of("+@")));
    for (char& c : id)
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '.' && c != '-' && c != '_') c = '-';
    return "r=\"${BLIT_AGENT_RUN:-/tmp/blit-$(id -u)}-" + id + "\"; export BLIT_AGENT_RUN=\"$r\"; ";
}

std::string hop_hold(std::string_view host, const std::string& folder, const std::vector<std::string>& names) {
    std::string all;
    for (const std::string& n : names) all += (all.empty() ? "" : " ") + sh_word(n);
    // on: whether this job's agent runs, by its command line (/proc).
    return hop_job_folder(host) + "d=\"" + folder + "\"; s=$(uname -s)-$(uname -m); f=; for n in " + all +
           "; do case \"$n\" in blit-agent-\"$s\"-*) f=\"$d/$n\";; esac; done; [ -n \"$f\" ] || exit 1; "
           "on() { case \"$(cat /proc/[0-9]*/cmdline 2>/dev/null | tr \"\\0\" \" \")\" in *\"$f --serve $r/\"*) return 0;; esac; return 1; }; "
           "on && exit 0; i=0; while [ ! -x \"$f\" ]; do i=$((i+1)); [ $i -gt 120 ] && exit 1; sleep 1; done; "
           "\"$f\" --attach </dev/null >/dev/null 2>&1; while on; do sleep 10; done";
}

const std::string_view kHopHeld = "i=0; while [ $i -lt 25 ]; do for s in \"$BLIT_AGENT_RUN\"/*; do [ -S \"$s\" ] && break 2; done; i=$((i+1)); sleep 0.2; done; ";

// (Its $0 is blit-hop-stay: by that another knows that one runs. A minute
// after the last agent has ended, so does it.)
const std::string_view kHopStay =
    "d=/tmp/blit-hop-stay-$(id -u); for f in $d.*; do if grep -qs blit-hop-stay \"/proc/${f##*.}/cmdline\"; then exit 0; fi; rm -f \"$f\"; done; (set -C; : >$d.$$); "
    "n=0; while [ $n -lt 12 ]; do n=$((n+1)); ls -l /proc/[0-9]*/exe 2>/dev/null | grep -q /blit-agent- && n=0; sleep 5; done; rm -f $d.$$";

std::string hop_why(const HopKind&, std::string_view said) {
    std::string_view last, wrong;
    while (!said.empty()) {
        const size_t nl = said.find('\n');
        std::string_view l = said.substr(0, nl);
        said.remove_prefix(nl == std::string_view::npos ? said.size() : nl + 1);
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.remove_suffix(1);
        if (l.empty() || l.front() == '(' || l.starts_with("Error code:")) continue;  // (an aside: "(Use -auto-retry to keep trying periodically.)"; wsl.exe's own number)
        if (wrong.empty() && holds_word(l, "error:")) wrong = l;
        last = l;
    }
    return std::string(wrong.empty() ? last : wrong);
}

bool hop_missing(const HopKind& kind, std::string_view said) {
    while (!said.empty()) {
        const size_t nl = said.find('\n');
        const std::string_view l = said.substr(0, nl);
        said.remove_prefix(nl == std::string_view::npos ? said.size() : nl + 1);
        // (sh's own words: "sh: 1: exec: srun: not found", "sh: srun: No such file or directory")
        if (!l.starts_with("sh:") && !l.starts_with("/bin/sh:")) continue;
        if (l.find(std::string(kind.program) + ": ") != std::string_view::npos && (holds_word(l, "not found") || holds_word(l, "no such file"))) return true;
    }
    return false;
}

}  // namespace blit

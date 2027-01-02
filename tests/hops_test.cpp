// The machines reached through a program (hops.hpp): each kind's host, its
// path, the command that reaches it, here and from another machine, the
// machine on the way, and what its program says when it fails. And the
// nodes of running jobs, as Slurm and HTCondor list them (jobnodes.hpp).
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>
#include <vector>

#include "hops.hpp"
#include "jobnodes.hpp"
#include "remote.hpp"
#include "uri.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string words(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& w : v) out += (out.empty() ? "" : "|") + w;
    return out;
}

static std::string split(const std::string& path) {
    std::string host, there;
    if (!split_remote(path, &host, &there)) return "not remote";
    std::string ssh, port;
    host_port(host, &ssh, &port);
    return host + " " + there + (hop_host(host) ? " on [" + hop_machine(host) + "]" : " ssh " + ssh + " " + port) + (remote_path(host, there) == path ? "" : " = " + remote_path(host, there));
}

static std::string nodes(const JobNodes& j) {
    std::string out;
    for (const JobNode& n : j.nodes) out += n.id + "/" + n.name + "/" + n.node + "/" + n.note + "/" + n.at + " ";
    return out + (j.missing ? "missing" : "") + (j.why.empty() ? "" : "why " + j.why);
}

int main() {
    ::setenv("BLIT_PROGRAM_DIRS", "", 1);  // (no program of this machine's found off its PATH)
    check("a container", split("docker://dev/work"), "docker:dev /work on []");
    check("one on another machine", split("podman://dev@me@box:2222/work"), "podman:dev@me@box:2222 /work on [me@box:2222]");
    check("a job's node", split("slurm://48211_3+n2@login/home/me"), "slurm:48211_3+n2@login /home/me on [login]");
    check("a container on it", split("docker://dev@slurm:48211@login/w"), "docker:dev@slurm:48211@login /w on [slurm:48211@login]");
    check("and the machine on the way to that", hop_machine(hop_machine("docker:dev@slurm:48211@login")), "login");
    check("ssh's user is not a hop's name", split("ssh://me@box/x"), "me@box /x ssh me@box ");
    check("an ssh host named as a kind is, with a port", split("ssh://slurm:2222/x"), "[slurm]:2222 /x ssh slurm 2222 = ssh://[slurm]:2222/x");
    check("written so already", split("ssh://[slurm]:2222/x"), "[slurm]:2222 /x ssh slurm 2222");
    check("and without one", split("ssh://slurm/x"), "slurm /x ssh slurm ");
    check("no option for a name", split("slurm://-w/x"), "not remote");
    check("a path here", split("/slurm://x"), "not remote");

    const std::vector<std::string> cmd = {"sh", "-c", "a b"};
    check("docker exec, as a user", words(hop_exec("docker:dev", "me", cmd, false)), "docker|exec|-i|-u|me|dev|sh|-c|a b");
    check("run by the machine it is on", words(hop_exec("docker:dev@box", "", cmd, true)), "/bin/sh|-c|exec \"${BLIT_DOCKER:-docker}\" \"$@\"|sh|exec|-i|dev|sh|-c|a b");
    check("podman exec", words(hop_exec("podman:dev", "", cmd, false)), "podman|exec|-i|dev|sh|-c|a b");
    check("kubectl exec", words(hop_exec("k8s:ns+pod+app", "me", cmd, false)), "kubectl|exec|-i|-n|ns|pod|-c|app|--|sh|-c|a b");
    check("a pod alone", words(hop_exec("k8s:pod", "", cmd, false)), "kubectl|exec|-i|pod|--|sh|-c|a b");
    check("srun, on one of the job's nodes", words(hop_exec("slurm:48211+n2", "", cmd, false)),
          "srun|--jobid=48211|--overlap|--unbuffered|--nodes=1|--ntasks=1|--cpu-bind=none|--nodelist=n2|sh|-c|a b");
    check("a WSL distribution", split("wsl://Ubuntu-24.04@box/home/me"), "wsl:Ubuntu-24.04@box /home/me on [box]");
    check("wsl.exe, run by Windows itself", words(hop_exec_windows("wsl:Ubuntu-24.04@box", "me", cmd)), "wsl.exe|-d|Ubuntu-24.04|-u|me|--exec|sh|-c|a b");
    check("a distribution with a + in its name", words(hop_exec_windows("wsl:a+b@box", "", cmd)), "wsl.exe|-d|a+b|--exec|sh|-c|a b");
    check("wsl.exe's words when it fails, not its number", hop_why(*hop_kind("wsl:x@box"), "There is no distribution with the supplied name.\r\nError code: Wsl/Service/WSL_E_DISTRO_NOT_FOUND\r\n"),
          "There is no distribution with the supplied name.");
    check("condor_ssh_to_job: the command one word, for a shell there", words(hop_exec("condor:12.0@submit", "", cmd, true)),
          "/bin/sh|-c|exec \"${BLIT_CONDOR_SSH:-condor_ssh_to_job}\" \"$@\"|sh|12.0|sh -c 'a b'");
    check("an agent held apart from the connection", words(hop_exec("slurm:7@login", "", {"x"}, true, {"hold", "it's"})),
          "/bin/sh|-c|( $(command -v setsid) \"${BLIT_SRUN:-srun}\" '--jobid=7' --overlap --unbuffered '--nodes=1' '--ntasks=1' '--cpu-bind=none' hold 'it'\\''s' </dev/null >/dev/null 2>&1 & ); "
          "exec \"${BLIT_SRUN:-srun}\" \"$@\"|sh|--jobid=7|--overlap|--unbuffered|--nodes=1|--ntasks=1|--cpu-bind=none|x");
    check("distrobox enter", words(hop_exec("distrobox:dev", "", cmd, false)), "distrobox|enter|--no-tty|--name|dev|--|sh|-c|a b");
    check("limactl shell, from its root", words(hop_exec("lima:default", "", cmd, false)), "limactl|shell|--workdir|/|default|sh|-c|a b");
    check("orbctl run, as a user", words(hop_exec("orbstack:ubuntu", "me", cmd, false)), "orbctl|run|-m|ubuntu|-w|/|-u|me|--|sh|-c|a b");
    check("nix develop: one of a flake's shells", words(hop_exec("nix:%2Fw%2Fa%20b%23ci", "", cmd, false)),
          "nix|develop|--extra-experimental-features|nix-command flakes|/w/a b#ci|--command|sh|-c|a b");
    check("a shell.nix, on another machine", words(hop_exec("nix:%2Fw%2Fshell.nix@box", "", {"x"}, true)),
          "/bin/sh|-c|exec \"${BLIT_NIX:-nix}\" \"$@\"|sh|develop|--extra-experimental-features|nix-command flakes|--file|/w/shell.nix|--command|x");
    check("a path as a name", hop_name("/w/a b@c#d%") + " " + percent_decoded(hop_name("/w/a b@c#d%")), "%2Fw%2Fa%20b%40c%23d%25 /w/a b@c#d%");
    check("a file in a Nix shell", split("nix://%2Fw%2Fa%20b%23ci/w/x.c"), "nix:%2Fw%2Fa%20b%23ci /w/x.c on []");
    check("as it is read", hop_label("nix:%2Fw%2Fa%20b%23ci") + " " + hop_label("nix:%2Fw%2Fapp%2Fshell.nix@box") + " " + hop_label("nix:%2F") + " " + hop_label("docker:dev@box") + " " + hop_label("box"),
          "nix:a b#ci nix:app@box nix:/ docker:dev@box box");
    const std::string one = hop_agent_folder("nix:%2Fa%2Fapp"), two = hop_agent_folder("nix:%2Fb%2Fapp");
    check("an agent's folder where the home is the machine's", one.substr(0, one.rfind('-')) + (one == two ? " the same" : " another for another"), "~/.cache/blit/nix-app another for another");
    check("the same one whatever machine reaches it", hop_agent_folder("distrobox:dev@box"), hop_agent_folder("distrobox:dev"));
    check("and none for one with a home of its own", hop_agent_folder("lima:default") + hop_agent_folder("docker:dev"), "");
    check("no single quote in what goes there (the shell)", std::string(kHopShell).find('\'') == std::string::npos ? "none" : "one", "none");
    check("a job's own folder for its agent, the same on each of its nodes", hop_job_folder("slurm:48211_3+n2@login"),
          "r=\"${BLIT_AGENT_RUN:-/tmp/blit-$(id -u)}-slurm-48211_3\"; export BLIT_AGENT_RUN=\"$r\"; ");
    check("with nothing of sh's in it", hop_job_folder("slurm:$(x)'\"@login").substr(0, 60), "r=\"${BLIT_AGENT_RUN:-/tmp/blit-$(id -u)}-slurm---x---\"; expo");
    // (The bootstrap is put in single quotes where ssh is on the way.)
    check("no single quote in what goes there", std::string(kHopHeld).find('\'') == std::string::npos ? "none" : "one", "none");

    const HopKind& slurm = *hop_kind("slurm:1");
    const std::string gone = "srun: error: Unable to confirm allocation for job 9: Invalid job id specified\nsrun: Check SLURM_JOB_ID environment variable. Expired or invalid job 9\n";
    check("why: the line that says error", hop_why(slurm, gone), "srun: error: Unable to confirm allocation for job 9: Invalid job id specified");
    check("a job that is over", gone.find(slurm.over) != std::string::npos ? "over" : "not", "over");
    check("why: the last line, but for an aside", hop_why(*hop_kind("condor:1.0"), "The job is on hold\n(Use -auto-retry to keep trying periodically.)\n"), "The job is on hold");
    check("the program not there (dash)", hop_missing(slurm, "sh: 1: exec: srun: not found\n") ? "missing" : "there", "missing");
    check("(bash)", hop_missing(slurm, "sh: line 1: exec: srun: not found") ? "missing" : "there", "missing");
    check("another that is not", hop_missing(slurm, "sh: 1: foo: not found\nslurmstepd: error: execve(): srun: No such file") ? "missing" : "there", "there");

    check("a node list", words(node_names("n[01-03,7],gpu1,r[1-2]n[1-2]x")), "n01|n02|n03|n7|gpu1|r1n1x|r1n2x|r2n1x|r2n2x");
    check("across a width", words(node_names("n[9-11]")), "n9|n10|n11");
    check("one that is none", words(node_names("n[a-b],,[")), "na-b|[");
    check("no more than asked for", std::to_string(node_names("n[1-999999999]", 10).size()), "10");
    check("Slurm's jobs", nodes(job_nodes_read("slurm", 0, "48211|n1|1:04|main|train\n48212_3|gpu[1-2]|2-01:00:00|gpu|a|b\n", "")),
          "48211/train/n1/main 1:04/slurm://48211 48212_3/a|b/gpu1/gpu 2-01:00:00/slurm://48212_3+gpu1 48212_3/a|b/gpu2/gpu 2-01:00:00/slurm://48212_3+gpu2 ");
    check("HTCondor's", nodes(job_nodes_read("condor", 0, "12.0|slot1_1@node7|||train it\n", "")), "12.0/train it/node7//condor://12.0 ");
    check("none running", nodes(job_nodes_read("slurm", 0, "", "")), "");
    check("one that failed", nodes(job_nodes_read("slurm", 1, "", "slurm_load_jobs error: Unable to contact slurm controller\n")), "why slurm_load_jobs error: Unable to contact slurm controller");
    check("one not there", nodes(job_nodes_read("slurm", 0, "BLIT-MISSING\n", "")), "missing");
    // A tool off the PATH, where package managers put programs: run by its full path.
    const std::string dir = (std::filesystem::temp_directory_path() / std::format("blit-hops-{}", ::getpid())).string();
    std::filesystem::create_directories(dir);
    std::ofstream(dir + "/limactl") << "#!/bin/sh\n";
    std::filesystem::permissions(dir + "/limactl", std::filesystem::perms::owner_all);
    ::setenv("PATH", "/usr/bin:/bin", 1);
    ::setenv("BLIT_PROGRAM_DIRS", dir.c_str(), 1);
    check("a tool off the PATH", hop_exec("lima:default", "", cmd, false).front(), dir + "/limactl");
    std::filesystem::remove_all(dir);
    if (!failed) std::printf("hops: ok\n");
    return failed != 0;
}

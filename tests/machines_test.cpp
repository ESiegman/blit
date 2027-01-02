// The one list of machines (machines.hpp): what docker, podman, kubectl,
// squeue, condor_q, distrobox, limactl, orbctl, nix and wsl.exe list, read
// into rows, each with the host blit reaches it by; the servers known; an
// address as typed; and what is said where there are none.
#include <cstdio>
#include <string>
#include <vector>

#include "hops.hpp"
#include "machines.hpp"
#include "paths.hpp"
#include "remote.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string rows(const std::vector<KnownMachine>& v) {
    std::string out;
    for (const KnownMachine& m : v) out += "[" + m.name + "|" + m.note + "|" + m.host + "|" + m.folder + "]";
    return out;
}

static const HopKind& kind(const std::string& scheme) { return *hop_kind(scheme + ":x"); }

static std::string read(const std::string& scheme, const std::string& on, const std::string& there, const std::string& out, int code = 0, const std::string& err = {}) {
    const MachinesFound f = machines_read(kind(scheme), on, there, code, out, err);
    return rows(f.machines) + (f.missing ? "missing" : "") + (f.why.empty() ? "" : "why " + f.why);
}

static std::string words(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& w : v) out += (out.empty() ? "" : "|") + w;
    return out;
}

int main() {
    for (const HopKind& k : hop_kinds()) {
        const std::string name(k.scheme);
        check((name + ": its list is read").c_str(), machines_read(k, "", "", 0, "", "").why, "");
        check((name + ": it has words, and a way to be listed").c_str(), k.what && *k.what && k.list && *k.list ? "yes" : "no", "yes");
        if (!k.windows) check((name + ": not there").c_str(), read(name, "", "", "BLIT-MISSING\n"), "missing");
    }
    check("how docker's are listed", words(hop_list(kind("docker"), "/w")),
          "/bin/sh|-c|" + sh_path_with_installs() + "p=\"${BLIT_DOCKER:-docker}\"; command -v \"$p\" >/dev/null 2>&1 || { echo BLIT-MISSING; exit 0; }; exec \"$p\" ps --no-trunc --format '{{json .}}'|sh|/w");
    check("a batch system's, by another program than reaches them", words(hop_list(kind("slurm"), "")).substr(11 + sh_path_with_installs().size(), 13), "p=squeue; com");
    check("WSL's, by Windows itself", words(hop_list(kind("wsl"), "")), "wsl.exe|--list|--verbose");

    check("docker's that run", read("docker", "box", "/w", "{\"ID\":\"ab\",\"Names\":\"dev\",\"Image\":\"ubuntu:24.04\",\"State\":\"running\",\"Status\":\"Up 2 hours\"}\n{\"ID\":\"cd\",\"Names\":\"old\",\"Image\":\"x\",\"State\":\"exited\"}\n"),
          "[dev|Docker, ubuntu:24.04, Up 2 hours|docker:dev@box|]");
    check("podman's", read("podman", "", "", "[{\"Id\":\"ab\",\"Names\":[\"db\"],\"Image\":\"postgres\",\"State\":\"running\",\"Status\":\"Up\"}]"), "[db|Podman, postgres, Up|podman:db|]");
    check("its daemon not running", read("docker", "", "", "", 1, "\nCannot connect to the Docker daemon\nmore\n"), "why Cannot connect to the Docker daemon");
    check("one that fails and says nothing", read("docker", "", "", "", 7), "why it ended with 7");
    check("pods", read("k8s", "", "", "dev    api-7d9f   n3       app,proxy\nprod   web        <none>   web\n"),
          "[dev/api-7d9f|Kubernetes pod, n3, app,proxy|k8s:dev+api-7d9f|][prod/web|Kubernetes pod|k8s:prod+web|]");
    check("no pods", read("k8s", "", "", "", 0, "No resources found\n"), "");
    check("a cluster that does not answer: kubectl's own words, after its log's", read("k8s", "", "", "", 1, "E0101 18:07:59.669563    3462 memcache.go:265] \"Unhandled Error\"\nUnable to connect to the server: net/http: TLS handshake timeout\n"),
          "why Unable to connect to the server: net/http: TLS handshake timeout");
    check("no cluster set up", read("k8s", "", "", "", 1, "The connection to the server localhost:8080 was refused - did you specify the right host or port?\n"), "missing");
    check("jobs' nodes, at the folder in front", read("slurm", "login", "/w", "48211|n4|1:04|main|train net\n9|n[1-2]|2:10|gpu|a\n"),
          "[48211  train net  n4|Slurm job's node, main 1:04|slurm:48211@login|/w][9      a          n1|Slurm job's node, gpu 2:10|slurm:9+n1@login|/w]"
          "[9      a          n2|Slurm job's node, gpu 2:10|slurm:9+n2@login|/w]");
    check("HTCondor's", read("condor", "", "", "7.0|slot1@far|||fit\n"), "[7.0  fit  far|HTCondor job's node|condor:7.0|]");
    check("squeue's words as it fails", read("slurm", "", "", "", 1, "slurm_load_jobs error: no controller\n"), "why slurm_load_jobs error: no controller");
    check("Distrobox's, which starts one that is stopped, at the folder in front", read("distrobox", "", "/home/me/p", "ID | NAME | STATUS | IMAGE\n0123ab | dev | Exited (0) | fedora:41\n"),
          "[dev|Distrobox, fedora:41, Exited (0)|distrobox:dev|/home/me/p]");
    check("Lima's that run", read("lima", "", "/p", "{\"name\":\"vm\",\"status\":\"Running\",\"vmType\":\"vz\"}\n{\"name\":\"off\",\"status\":\"Stopped\"}\n"), "[vm|Lima virtual machine, vz, Running|lima:vm|]");
    check("OrbStack's", read("orbstack", "", "", "[{\"name\":\"ubuntu\",\"state\":\"running\",\"image\":{\"distro\":\"ubuntu\"}}]"), "[ubuntu|OrbStack machine, ubuntu, running|orbstack:ubuntu|]");
    check("a folder's Nix shell", read("nix", "", "/src/app", "flake /src/app\n"), "[app|Nix shell, flake.nix|nix:%2Fsrc%2Fapp|/src/app]");
    const std::string wsl = "  NAME      STATE    VERSION\r\n* Ubuntu    Running  2\r\n";
    check("WSL's, and the folder in front", read("wsl", "box", "/C:/src/app", wsl), "[Ubuntu|WSL distribution, Running, WSL 2, the default|wsl:Ubuntu@box|][Ubuntu  /mnt/c/src/app|WSL distribution, the folder in front|wsl:Ubuntu@box|/mnt/c/src/app]");
    check("WSL's, from a home", read("wsl", "box", "/~", wsl), "[Ubuntu|WSL distribution, Running, WSL 2, the default|wsl:Ubuntu@box|]");
    check("no WSL there", read("wsl", "box", "", "", 1, "cannot find the file wsl.exe"), "missing");

    check("servers: gone to lately first, with their folders; then those named, once", rows(server_machines({"ssh://lab/w/a", "docker://dev/x", "ssh://lab/w/b", "ssh://me@box/"}, {"zoo", "lab", "Arch", "docker:dev", "zoo"})),
          "[lab|ssh|lab|][lab/w/a|ssh, a folder opened lately|lab|/w/a][lab/w/b|ssh, a folder opened lately|lab|/w/b][me@box|ssh|me@box|][Arch|ssh|Arch|][zoo|ssh|zoo|]");

    check("a host typed", machine_address(" me@box "), "ssh://me@box/~/");
    check("with a port and a folder", machine_address("box:2222/work"), "ssh://box:2222/work");
    check("a pod's address", machine_address("k8s://dev+api"), "k8s://dev+api/~/");
    check("one with a path", machine_address("docker://dev/work"), "docker://dev/work");
    check("its root", machine_address("ssh://box/"), "ssh://box/");
    check("words", machine_address("two words"), "");
    check("an option", machine_address("-oProxyCommand=x") + machine_address("ssh://-oProxyCommand=x"), "");
    check("a path here, a commit's files", machine_address("/w") + machine_address("git://x@HEAD/"), "");

    check("a heading", machine_heading(MachineGroup::kJobs, "box"), "Jobs' nodes on box");
    const HopKind *slurm = &kind("slurm"), *condor = &kind("condor"), *docker = &kind("docker"), *podman = &kind("podman");
    check("no batch system", machines_none(MachineGroup::kJobs, {{slurm, "box", true, 0, ""}, {condor, "box", true, 0, ""}, {docker, "box", false, 0, ""}}), "No batch system (Slurm, HTCondor) is on box");
    check("no job", machines_none(MachineGroup::kJobs, {{slurm, "box", false, 0, ""}, {condor, "box", true, 0, ""}, {slurm, "this Mac", true, 0, ""}}), "No job of yours is running on box");
    check("jobs not listed", machines_none(MachineGroup::kJobs, {{slurm, "box", false, 0, "no controller"}}), "The jobs on box could not be listed: no controller");
    check("neither engine", machines_none(MachineGroup::kContainers, {{docker, "a", true, 0, ""}, {podman, "a", true, 0, ""}, {docker, "b", true, 0, ""}}), "Neither Docker nor Podman is installed on a and b");
    check("some", machines_none(MachineGroup::kContainers, {{docker, "a", false, 0, "down"}, {podman, "a", false, 2, ""}}), "");
    check("one that could not list its own", machines_unlisted({docker, "a", false, 0, "down"}), "docker could not list them: down");
    check("a batch system's, by its lister", machines_unlisted({slurm, "b", false, 0, "gone"}), "squeue could not list them: gone");
    check("one not there", machines_unlisted({podman, "a", true, 0, ""}), "");
    if (!failed) std::printf("machines: ok\n");
    return failed != 0;
}

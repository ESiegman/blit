#pragma once
// A machine reached through a program rather than by ssh: a container
// (docker exec, podman exec), a Kubernetes pod (kubectl exec), a batch job's
// compute node (Slurm's srun, HTCondor's condor_ssh_to_job), a Linux
// environment on this machine (Distrobox, Lima, OrbStack), a Nix shell
// (the machine itself, with the tools the shell brings) or a distribution
// in a Windows machine's WSL (wsl.exe). Each kind is a
// row of a table (hops.cpp), so another is one more row. Its host is
// "SCHEME:NAME" ("docker:dev", "slurm:48211"), and "SCHEME:NAME@MACHINE" runs
// that program on another machine, itself any host blit reaches: an ssh one
// ("slurm:48211@login"), or another of these ("docker:dev@slurm:48211@login").
// remote.cpp makes the connections.
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// The machines there are, as the one list of them has them (machines.hpp),
// each under its heading: ssh's hosts, and the kinds below.
enum class MachineGroup : u8 { kServers, kContainers, kPods, kJobs, kEnvs, kWsl };

struct HopKind {
    std::string_view scheme;  // "docker": docker://NAME/path
    const char* program;      // what reaches it
    const char* own;          // the variable that names another in its place (the tests' stand-ins)
    const char* called;       // as the remote log says it: "docker exec"
    const char* what;         // what one is, to a person: "Docker container"
    MachineGroup group;       // where it is in the list of machines
    // How the ones there are on a machine are listed: sh, with "$p" the
    // program and $1 the folder open there ("": none; $2 "quick": nothing
    // that takes long), or Windows's own program's words. `lister`: the
    // program that lists them, where it is not the one that reaches them.
    // (hop_list runs it; machines.hpp and localenvs.hpp read what it says.)
    const char* list;
    const char* lister = nullptr;
    // NAME is a batch job's. Its agent is the job's own (two jobs on one
    // node share neither an agent nor the resources its programs run in),
    // and it takes the settings of the machine it was reached from.
    bool job = false;
    // What the program started there ends with it, whatever session it is
    // in (srun's step): blit's agent is then started by one of its own, apart
    // from the connection, so that it outlives it as it does elsewhere.
    bool holds = false;
    // One that is stopped once nothing started from outside it runs in it
    // (WSL's distributions, their own programs or not): something is, apart
    // from the connection, while blit's agent runs (hop_stay).
    bool idles = false;
    // Its program is Windows's, and is there only.
    bool windows = false;
    // What it says once NAME is no more: not tried again by itself.
    std::string_view over = {};
    // Being let into it may take minutes the first time (Distrobox installs
    // what it needs, Nix fetches or builds): its first line is waited for.
    bool slow = false;
    // It is on the machine its program runs on: reaching it asks nothing of the network.
    bool here = false;
    // It has the home folder of the machine it is on: its agent is kept in a
    // folder of its own, or a blit on that machine (or in another of these)
    // would be given this one's agent.
    bool same_home = false;
    // NAME is a file's or a folder's path, as hop_name writes one.
    bool path = false;
    // Its variables are what it is (a Nix shell's PATH): the shells started
    // in it are not login shells, whose files would set them anew.
    bool keeps_env = false;
    // The program's arguments that run `command` there, as `user` where it
    // can be said ("" for its own). parts: NAME's, which + separates.
    std::vector<std::string> (*args)(const std::vector<std::string>& parts, const std::string& user, const std::vector<std::string>& command) = nullptr;
};

std::span<const HopKind> hop_kinds();
const HopKind* hop_kind(std::string_view host);  // null: ssh's
inline bool hop_host(std::string_view host) { return hop_kind(host) != nullptr; }
// The kind whose paths these are ("docker://..."); null: not such a one's.
const HopKind* hop_scheme(std::string_view path);

// A throwaway container's name (throwaway.hpp): this and a few letters; and
// whether a path is in one ("docker://blit-throwaway-3f2a/work/a.c"), of
// which blit keeps nothing.
inline constexpr std::string_view kThrowawayName = "blit-throwaway-";
bool throwaway_path(std::string_view path);
// A path as a NAME ("/home/me/a b" is "%2Fhome%2Fme%2Fa%20b"); back:
// percent_decoded (uri.hpp).
std::string hop_name(std::string_view path);
// A host as a person reads it: itself, but for a Nix shell's, by its folder
// ("nix:blit", "nix:blit#ci").
std::string hop_label(std::string_view host);
// Its program as a word of sh's, or what $OWN names: "${BLIT_DOCKER:-docker}".
std::string hop_program(const HopKind& kind);
// The machine its program runs on ("login" of "slurm:48211@login"); "" this one, or an ssh host's.
std::string hop_machine(std::string_view host);

// What a machine is, to a person: "Slurm job's node"; an ssh host's: "ssh".
std::string_view hop_what(std::string_view host);
// The command that lists a kind's machines, for the machine they are asked
// of. Where its program is not there, it prints kHopNone and no more.
std::vector<std::string> hop_list(const HopKind& kind, const std::string& folder, bool quick = false);
inline constexpr std::string_view kHopNone = "BLIT-MISSING";

// The command that runs `command` in it, for this machine (its program first,
// or what $OWN names) or, `there`, for the one it is reached from (through
// sh, which finds the program there). hold: a command run in it as well,
// apart, that is not to end with this one (HopKind::holds).
std::vector<std::string> hop_exec(std::string_view host, const std::string& user, const std::vector<std::string>& command, bool there, const std::vector<std::string>& hold = {});
// The same for a Windows machine, whose agent finds the program itself (there may be no sh).
std::vector<std::string> hop_exec_windows(std::string_view host, const std::string& user, const std::vector<std::string>& command);

// For one with its machine's home (HopKind::same_home), the folder its agent
// is kept in there; and, for one that keeps_env, sh to be run there first:
// it makes in that folder ($d) the shell its programs are given, the
// account's own but never a login shell.
std::string hop_agent_folder(std::string_view host);
extern const std::string_view kHopShell;

// For a job's agent, sh to be run there first: the folder of its socket, the
// job's own ($r, and in the environment, where the agent looks).
std::string hop_job_folder(std::string_view host);
// The script of HopKind::holds: it starts the agent (one of `names` in
// `folder`, a word of sh's, the one for that machine, once it is there) and
// stays while it runs. And what the connection does meanwhile: waits a few
// seconds for that agent, else starts its own.
std::string hop_hold(std::string_view host, const std::string& folder, const std::vector<std::string>& names);
extern const std::string_view kHopHeld;
// The script of HopKind::idles: it stays while an agent of blit's runs there
// (and ends at once where another such is).
extern const std::string_view kHopStay;

// Why its program failed, from what it wrote as errors: the line that says so.
std::string hop_why(const HopKind& kind, std::string_view said);
// Whether it says the program itself is not there.
bool hop_missing(const HopKind& kind, std::string_view said);

}  // namespace blit

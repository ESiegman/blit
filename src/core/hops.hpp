#pragma once
// A machine reached through a program rather than by ssh: a container
// (docker exec, podman exec), a Kubernetes pod (kubectl exec), a batch job's
// compute node (Slurm's srun, HTCondor's condor_ssh_to_job). Each kind is a
// row of a table (hops.cpp), so another is one more row. Its host is
// "SCHEME:NAME" ("docker:dev", "slurm:48211"), and "SCHEME:NAME@MACHINE" runs
// that program on another machine, itself any host blit reaches: an ssh one
// ("slurm:48211@login"), or another of these ("docker:dev@slurm:48211@login").
// remote.cpp makes the connections.
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace blit {

struct HopKind {
    std::string_view scheme;  // "docker": docker://NAME/path
    const char* program;      // what reaches it
    const char* own;          // the variable that names another in its place (the tests' stand-ins)
    const char* called;       // as the remote log says it: "docker exec"
    // NAME is a batch job's. Its agent is the job's own (two jobs on one
    // node share neither an agent nor the resources its programs run in),
    // and it takes the settings of the machine it was reached from.
    bool job = false;
    // What the program started there ends with it, whatever session it is
    // in (srun's step): blit's agent is then started by one of its own, apart
    // from the connection, so that it outlives it as it does elsewhere.
    bool holds = false;
    // What it says once NAME is no more: not tried again by itself.
    std::string_view over;
    // The program's arguments that run `command` there, as `user` where it
    // can be said ("" for its own). parts: NAME's, which + separates.
    std::vector<std::string> (*args)(const std::vector<std::string>& parts, const std::string& user, const std::vector<std::string>& command) = nullptr;
};

std::span<const HopKind> hop_kinds();
const HopKind* hop_kind(std::string_view host);  // null: ssh's
inline bool hop_host(std::string_view host) { return hop_kind(host) != nullptr; }
// The kind whose paths these are ("docker://..."); null: not such a one's.
const HopKind* hop_scheme(std::string_view path);
// The machine its program runs on ("login" of "slurm:48211@login"); "" this one, or an ssh host's.
std::string hop_machine(std::string_view host);

// The command that runs `command` in it, for this machine (its program first,
// or what $OWN names) or, `there`, for the one it is reached from (through
// sh, which finds the program there). hold: a command run in it as well,
// apart, that is not to end with this one (HopKind::holds).
std::vector<std::string> hop_exec(std::string_view host, const std::string& user, const std::vector<std::string>& command, bool there, const std::vector<std::string>& hold = {});

// For a job's agent, sh to be run there first: the folder of its socket, the
// job's own ($r, and in the environment, where the agent looks).
std::string hop_job_folder(std::string_view host);
// The script of HopKind::holds: it starts the agent (one of `names` in
// `folder`, a word of sh's, the one for that machine, once it is there) and
// stays while it runs. And what the connection does meanwhile: waits a few
// seconds for that agent, else starts its own.
std::string hop_hold(std::string_view host, const std::string& folder, const std::vector<std::string>& names);
extern const std::string_view kHopHeld;

// Why its program failed, from what it wrote as errors: the line that says so.
std::string hop_why(const HopKind& kind, std::string_view said);
// Whether it says the program itself is not there.
bool hop_missing(const HopKind& kind, std::string_view said);

}  // namespace blit

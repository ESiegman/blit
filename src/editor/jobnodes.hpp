#pragma once
// The compute nodes of the user's running batch jobs, for the list of
// machines (machines.hpp): what each batch system's own program lists, read
// into one form, and how each node is written as a path (hops.hpp's kinds
// that are jobs', whose rows have how they are listed). Another batch system
// is one more row there, and of kQueues.
#include <string>
#include <string_view>
#include <vector>

namespace blit {

struct JobNode {
    std::string id;    // the job's ("48211", an array's task "48211_3")
    std::string name;  // what the user called it
    std::string node;  // one of the nodes it runs on
    std::string note;  // its queue, and how long it has run, where they are said
    std::string at;    // its path's start, before @MACHINE: "slurm://48211", "slurm://48211+n2"
};

struct JobNodes {
    std::vector<JobNode> nodes;  // a job's together, as listed
    bool missing = false;        // the batch system is not on the machine
    std::string why;             // why they could not be listed
};

// What hop_list's command said for a batch system ("slurm"), read.
JobNodes job_nodes_read(std::string_view scheme, int code, std::string_view out, std::string_view err);
// The same for one job whose nodes are known, as its scheduler writes them
// ("n[1-2]", "slot1@far"): each, and the path's start that is on it.
std::vector<JobNode> job_nodes_of(std::string_view scheme, const std::string& id, const std::string& name, const std::string& nodes, const std::string& note = {});
// The batch systems known, for words: "Slurm, HTCondor".
std::string job_systems();

// The names a node list stands for: "n[01-03,7],gpu1" is n01, n02, n03, n7
// and gpu1 (at most `most`: a list that is not one could stand for any number).
std::vector<std::string> node_names(std::string_view list, size_t most = 4096);

}  // namespace blit

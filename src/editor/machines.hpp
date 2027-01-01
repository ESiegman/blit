#pragma once
// Every machine blit can open, for its one list of them ("Open a machine…",
// appremotemore.cpp): ssh's hosts, and each kind of hops.hpp's asked of the
// machines it may be on (hop_list) and read here into one form: the host
// remote.hpp knows it by, the folder it opens at, and its row's words.
// Another kind is a row in hops.cpp, and how its list is read, here.
#include <string>
#include <string_view>
#include <vector>

#include "hops.hpp"

namespace blit {

struct KnownMachine {
    std::string host;    // as remote.hpp has it: "box", "docker:dev@box"
    std::string folder;  // the folder on it to open; "": one is chosen there, from its home on
    std::string name;    // its row: what tells it from the others
    std::string note;    // what it is, and how it does: "Docker container, ubuntu:24.04, Up 2 hours"
};

// What a kind's list said (hop_list), asked of the machine `on` ("" this
// one): the machines there are to go to, those that are stopped left out.
// there: the folder in front on that machine ("": none), which a machine
// that shares its files opens at.
struct MachinesFound {
    std::vector<KnownMachine> machines;
    bool missing = false;  // what lists them is not on that machine
    std::string why;       // why they could not be listed
};
MachinesFound machines_read(const HopKind& kind, const std::string& on, const std::string& there, int code, std::string_view out, std::string_view err);

// ssh's hosts, each once: those gone to lately first, each with the folders
// of `recent` ("ssh://box/work", the latest first) on it, three at most;
// then the other names there are for one (the settings', ~/.ssh/config's), by name.
std::vector<KnownMachine> server_machines(const std::vector<std::string>& recent, const std::vector<std::string>& named);
// The hosts ~/.ssh/config names, and those of the files it includes.
std::vector<std::string> ssh_hosts();

// What was typed in the list, as an address for the box that opens folders:
// "me@box" is "ssh://me@box/~/", "docker://dev" is "docker://dev/~/", and
// "box/work" is "ssh://box/work". "": it is none.
std::string machine_address(std::string_view typed);

// A heading of the list: "Containers on box" (on: as machine_name says it; "": not said).
std::string machine_heading(MachineGroup group, const std::string& on);
// Why none of a group is in the list, from what each kind asked said: what
// failed, else that none runs, else that the program is not there. ("": some are.)
struct MachinesAsked {
    const HopKind* kind = nullptr;
    std::string on;  // (as machine_name says it)
    bool missing = false;
    size_t count = 0;
    std::string why;
};
std::string machines_none(MachineGroup group, const std::vector<MachinesAsked>& asked);
// The row under a group's for a program that is there and could not list its
// own: "docker could not list them: WHY" ("": it could, or is not there).
std::string machines_unlisted(const MachinesAsked& asked);

}  // namespace blit

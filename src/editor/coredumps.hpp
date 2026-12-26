#pragma once
// The cores systemd keeps, as coredumpctl lists them (appcpp.cpp offers to
// debug one), and those blit has it write out for a debugger to read.
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// A crash whose core is kept: its process, its program, when (in
// microseconds since 1970, as coredumpctl says it).
struct CoreDump {
    i64 pid = 0;
    std::string exe;
    u64 time = 0;
    i64 sig = 0;  // the signal it died of (0: not said)
};

// `coredumpctl list --no-pager --json=short`: the crashes whose cores are
// still there (corefile "present") and whose program is named, the newest
// first. False where the answer is not a JSON array.
bool coredumps_read(std::string_view json, std::vector<CoreDump>* out);

// Those of `dir`'s machine, here or another, asked of its coredumpctl (up to
// 10 s: on a worker), written since `since` (seconds since 1970; 0: all).
enum class CoresKept : u8 {
    kRead,
    kNone,    // (no coredumpctl there, or it has none)
    kUnread,  // (what it said is not its JSON)
};
CoresKept cores_kept(const std::string& dir, i64 since, std::vector<CoreDump>* out);

// Whether a file of a run's folder is a core the system wrote, by its name
// and its first bytes: "core" and "core.4312" by the name alone; under a
// longer one (core_pattern's "core.%e.%p": core.inventory.4312, where a
// core.cpp may be too), only what starts as a core does (ELF's or Mach-O's).
bool core_file(std::string_view name, std::string_view head);

// The cores the system left in a folder here (the Mac's /cores: core.PID),
// the newest first, `most` of them at most.
struct CoreFile {
    std::string path;
    i64 time = 0;  // (when it was written, in seconds since 1970)
};
std::vector<CoreFile> cores_in(const std::string& folder, size_t most);

// The command (sh) that has coredumpctl write a process's core out into
// `folder` ("": blit's cache folder on the machine it is run on), which
// only the user can read, as the core: it holds the program's memory. What
// was left there days ago (blit ended before it could remove it) goes. It
// prints where the core is; core_written reads that ("": it was not).
std::string core_write_command(i64 pid, const std::string& folder);
std::string core_written(std::string_view said);

// A core written out that way, here or on another machine
// (ssh://host/path): removed once nothing holds it.
struct WrittenFile {
    std::string path;
    explicit WrittenFile(std::string p) : path(std::move(p)) {}
    ~WrittenFile();
    WrittenFile(const WrittenFile&) = delete;
    WrittenFile& operator=(const WrittenFile&) = delete;
};

}  // namespace blit

#pragma once
// The cores systemd keeps, as coredumpctl lists them (appcpp.cpp offers to
// debug one).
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
};

// `coredumpctl list --no-pager --json=short`: the crashes whose cores are
// still there (corefile "present"), in its order. False where the answer
// is not a JSON array.
bool coredumps_read(std::string_view json, std::vector<CoreDump>* out);

}  // namespace blit

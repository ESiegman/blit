#pragma once
// A simulation's dump read whole, on a worker: a VCD, an FST or an ILA's
// capture, here or on another machine (brought over first, into blit's
// folder for the project's). For what asks of a dump that no tab has open.
#include <memory>
#include <stop_token>
#include <string>

#include "common.hpp"

namespace blit {

struct Wave;

// Null, and why.
std::shared_ptr<const Wave> wave_dump_read(const std::string& path, std::stop_token stop, std::string* why);

}  // namespace blit

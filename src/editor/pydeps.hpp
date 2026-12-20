#pragma once
// What a Python project depends on, read from its files (apppytools.cpp
// shows it): the versions its lock files pin, a distribution's name as
// pip compares it, the distribution a module is installed as.
#include <map>
#include <string>
#include <string_view>

namespace blit {

// A distribution's name as the lock files and pip compare them (PEP 503).
std::string normal_name(std::string s);

// The versions a lock file pins, by name: uv.lock's and poetry.lock's
// [[package]] tables (name = "x", version = "1.2"), a requirements file's
// `name==1.2` lines.
std::map<std::string, std::string> lock_pins(std::string_view text, bool toml);

// What a module is installed as, where its name is not its distribution's.
std::string distribution_of(std::string module);

}  // namespace blit

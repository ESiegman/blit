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

// What a module (dotted, or a name in one) is installed as, where its name
// is not its distribution's. "": several distributions share its namespace
// (google), and which one has it is not known.
std::string distribution_of(std::string module);

// The lock files a project may have, in the order the first of them counts.
inline constexpr const char* kPyLocks[] = {"uv.lock", "poetry.lock", "pylock.toml", "requirements.lock", "requirements.txt", "requirements-dev.txt"};

// The sh line that takes a package out of the project a shell is in, the
// project's way (`uv remove`, `poetry remove`, `pixi remove`: from its
// dependencies and its environment), else out of its Python alone (pip, or
// uv's for a venv without it): what the lock file does not have, or where no
// tool keeps one. `python`: the words that run it; `exe`: its interpreter.
enum class PyPackageOf : unsigned char { kLocked, kExtra, kNoLock };
std::string py_remove_sh(const std::string& name, PyPackageOf of, const std::string& python, const std::string& exe);

// The sh line that installs what the project's lock file has, in the
// versions it says, and leaves what else is there. It ends with kPyNoLock
// where there is none.
inline constexpr int kPyNoLock = 66;
std::string py_locked_sh(const std::string& python, const std::string& exe);

}  // namespace blit

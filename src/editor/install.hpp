#pragma once
// Installing what a feature needs, on the machine it runs on. A program
// found missing (missing.hpp) is offered here when blit knows a way to
// install it there: the machine's own package manager (pacman, apt, dnf,
// Homebrew), uv's tools for Python's, and for a program whose Python
// packages are not there (rocprof-compute's analyze), a venv of blit's
// with its requirements, which blit then runs it with. A Python package a
// project's own Python needs (python_need: cocotb, mutmut) goes into that
// one's environment, by its pip or uv. The machine is
// asked what it has once (install_probe), then the package lists whether
// the package is there, how big and from where (install_plan), so the
// offer can say so before anything is fetched. Each step runs through
// Engine (engine.hpp), here or through the agent; one that needs root runs
// as it is where blit is root, with sudo where sudo asks nothing, and else
// with sudo given the password typed into blit.
#include <functional>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "missing.hpp"

namespace blit {

// What a machine installs with.
struct InstallHost {
    std::string os;           // uname -s: "Linux", "Darwin"
    std::string id, like;     // /etc/os-release's ID and ID_LIKE ("ubuntu", "debian")
    std::string name;         // its PRETTY_NAME ("Ubuntu 24.04.3 LTS"), "macOS 27.2"
    bool root = false;        // blit runs there as root
    bool sudo = false;        // sudo is there
    bool sudo_free = false;   // and asks no password
    bool doas = false;        // doas is there (Alpine's), and asks no password (doas_free)
    bool doas_free = false;
    std::string kernel;       // uname -r (Ubuntu's perf is the kernel's own package)
    std::vector<std::string> managers;  // of brew, port, pacman, apt, dnf, yum, zypper, apk, uv: those it has
    bool pyvenv = false;      // python3 there makes venvs (Debian's needs python3-venv for it)
    std::string rocm;         // ROCm's version there ("10.1.0"), else ""
    std::string home;         // $HOME there
    bool has(std::string_view manager) const;
};

// Asks a machine ("" this one) what it has (it blocks: never on the main
// thread). False with *why when it could not be asked.
bool install_probe(const std::string& host, InstallHost* out, std::string* why);
// (tests: what the probe's script printed, read as it would be)
InstallHost install_probe_read(std::string_view said);

// Whether blit knows any way to install a program or need ("rocprof-compute",
// "rocprof-compute:python"), wherever it is.
bool install_known(std::string_view key);
// Every name the table has a way for, in its order (the tests: none twice).
std::vector<std::string> install_names();
// Whether one of its ways is this machine's (its package managers, as
// probed or install_managers_here): its lists may still not have it.
bool install_ways(std::string_view key, const InstallHost& h);
// The package managers on this machine, looked for without running any.
std::vector<std::string> install_managers_here();
// The name an offer gives it: "rocprof-compute", "rocprof-compute's Python packages".
std::string install_title(std::string_view key);

struct InstallStep {
    std::string what;    // as the offer says it: "apt-get install amdrocm-profiler10.1"
    std::string script;  // run there by /bin/sh -c
    bool root = false;   // needs root
};

struct InstallPlan {
    std::string key, host;
    std::string title;               // install_title(key)
    std::vector<std::string> froms;  // where each part comes from: "amdrocm-profiler10.1 from stable.repo.amd.com (24.6 MB)"
    std::string total;               // how much it all fetches, where that is much and in several parts: "about 611 MB"
    std::vector<InstallStep> steps;
    std::vector<std::string> programs;  // what is there once it has run (asked for again then)
    std::string why;                    // (no steps: why there is no way there)
    bool ok() const { return !steps.empty(); }
    bool root() const;                  // a step needs root
};

// The way to install it on that machine, its package asked about there
// (it blocks). With no way: why, in plan.why.
InstallPlan install_plan(const std::string& host, const InstallHost& h, const std::string& key);

// The plan's steps, one after another. Each line they print goes to
// on_line; the password sudo needs (none where blit is root or sudo asks
// nothing) comes from ask, called once (nullopt: called off). "" when every
// step worked, else why not.
std::string install_run(const InstallPlan& p, const InstallHost& h, const std::function<void(std::string_view)>& on_line,
                        const std::function<std::optional<std::string>()>& ask, std::stop_token stop);

// (install_venv, rocm_tool_shell and rocprof-compute's missing packages:
// missing.hpp, which the profiler, below this file's library, uses too.)

}  // namespace blit

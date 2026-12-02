#pragma once
// Installing what a feature needs, on the machine it runs on. A program
// found missing (missing.hpp) is offered here when blit knows a way to
// install it there: the machine's own package manager (pacman, apt, dnf,
// Homebrew), uv's tools for Python's, and for a program whose Python
// packages are not there (rocprof-compute's analyze), a venv of blit's
// with its requirements, which blit then runs it with. The machine is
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

// The folder of blit's own venv for a program there ("$HOME/.local/share/blit/venvs/NAME"),
// as a shell word that expands there.
inline std::string install_venv(std::string_view program) { return "\"$HOME/.local/share/blit/venvs/" + std::string(program) + "\""; }

// What runs a ROCm tool there (sh -c this, "sh", then its words): ROCm's
// own folder after the PATH, and for rocprof-compute blit's venv of its
// packages first, where blit made one, and ROCm's version where ROCm 10's
// layout keeps it (core-N.M/.info, not /opt/rocm/.info, which rocprof-compute
// reads; else ROCM_VER says it).
inline std::string rocm_tool_shell(bool compute) {
    std::string s = "PATH=\"${PATH:-/usr/bin:/bin}:/opt/rocm/bin\"; ";
    if (compute) {
        s += "v=" + install_venv("rocprof-compute") + "/bin; [ -x \"$v/python3\" ] && PATH=\"$v:$PATH\"; ";
        s += "[ -d /opt/rocm/.info ] || [ -n \"$ROCM_VER\" ] || for f in /opt/rocm/core*/.info/version; do [ -r \"$f\" ] && { ROCM_VER=$(head -n1 \"$f\"); export ROCM_VER; break; }; done; ";
    }
    return s + "export PATH; exec \"$@\"";
}

// rocprof-compute's check of its Python packages, failed: "The 'X==1.2'
// package was not found in the current execution environment", "the
// 'X==1.2' distribution does not meet version requirements".
inline bool rocprof_compute_python_missing(std::string_view text) {
    return text.find("package was not found in the current execution environment") != std::string_view::npos ||
           text.find("does not meet version requirements to use rocprofiler-compute") != std::string_view::npos;
}
// Said so ("rocprof-compute's Python packages are not installed on lab
// (plotext, plotille)"), and noted to be offered (missing.hpp).
inline std::string rocprof_compute_python_text(std::string_view text, const std::string& host) {
    missing_note("rocprof-compute:python", host);
    std::vector<std::string> names;
    for (size_t at = text.find('\''); at != std::string_view::npos; at = text.find('\'', at)) {
        const size_t end = text.find('\'', at + 1);
        if (end == std::string_view::npos) break;
        std::string pin(text.substr(at + 1, end - at - 1));
        at = end + 1;
        const size_t eq = pin.find("==");
        if (eq == std::string::npos || pin.find(' ') != std::string::npos) continue;
        pin.resize(eq);
        bool have = false;
        for (const std::string& n : names) have = have || n == pin;
        if (!have) names.push_back(pin);
    }
    std::string list;
    for (const std::string& n : names) list += (list.empty() ? "" : ", ") + n;
    return "rocprof-compute's Python packages are not installed on " + machine_name(host) + (list.empty() ? "" : " (" + list + ")");
}

}  // namespace blit

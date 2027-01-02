#pragma once
// A program a feature runs that is not on the machine it runs on, said the
// same way wherever that feature shows what went wrong: "cmake is not
// installed on this Mac", "gdb is not installed on lab". Where blit asks
// first, it asks Engine::which (engine.hpp), here or through the agent;
// where it finds out by running the program, the spawn's error or what the
// shell said in its place is read here.
#include <algorithm>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "hops.hpp"

namespace blit {

// What was found missing, and where, as a feature needed it (any thread):
// one the owner used, one that checks what he opened (a language server's
// errors, spelling, git's marks), or anything whose result he sees (the
// start screen's facts). The app offers to install each one it knows a way
// to install (install.hpp) on that machine, again each time it is needed.
// not_installed_quiet is for a check whose result nobody sees.
struct MissingSeen {
    std::string key;   // the program ("cmake"), or what it needs ("rocprof-compute:python")
    std::string host;  // "" this machine
    u64 times = 0;     // how often it has been needed
};
void missing_note(std::string_view key, std::string_view host);
u64 missing_generation();               // (changes as one is noted)
std::vector<MissingSeen> missing_seen();  // every one noted, in order
// Something was installed (install.cpp): what was not found is looked for again.
void installed_note();
u64 installed_generation();

// The machine as the warnings name it: this one, or a host by its name.
inline std::string machine_name(std::string_view host) {
#if defined(__APPLE__)
    if (host.empty()) return "this Mac";
#else
    if (host.empty()) return "this machine";
#endif
    return hop_label(host);
}

inline std::string not_installed_quiet(std::string_view program, std::string_view host) {
    return std::string(program) + " is not installed on " + machine_name(host);
}

// Words that say that program is not installed on that machine ("...
// none of neocmakelsp or cmake-language-server is installed on this Mac"):
// the program by its whole name. (One toast for one missing program: the
// offer to install it is the button of the toast that said so.)
bool toast_says_missing(std::string_view text, std::string_view program, std::string_view host);

// (A feature the owner used needed it: offered.)
inline std::string not_installed(std::string_view program, std::string_view host) {
    missing_note(program, host);
    return not_installed_quiet(program, host);
}

// A Python package a feature needs in the Python it runs ("cython in
// /p/.venv/bin/python"): installed into that one's environment (install.hpp).
// `python` is the interpreter, or its name on PATH; "" where it is not known.
inline constexpr std::string_view kPythonNeedIn = " in ";
inline std::string python_need(std::string_view package, std::string_view python) {
    std::string key(package);
    if (!python.empty()) key.append(kPythonNeedIn).append(python);
    return key;
}
// (Not there: offered, as not_installed offers a program.)
inline std::string python_not_installed(std::string_view package, std::string_view python, std::string_view host) {
    missing_note(python_need(package, python), host);
    return not_installed_quiet(package, host);
}
// The same for the machine a path is on ("ssh://lab/p": lab).
std::string not_installed_for(std::string_view program, const std::string& path);
// What a program of blit's said last is not there ("yosys is not installed",
// "mutmut is not installed in /p/.venv/bin/python": its key, for
// missing_note), "" where it said no such thing.
std::string said_not_installed(std::string_view text);
// Whether what Python printed says that it has no such module.
inline bool python_lacks(std::string_view said, std::string_view module) {
    const size_t at = said.rfind("No module named ");
    if (at == std::string_view::npos) return false;
    std::string_view name = said.substr(at + 16);
    if (!name.empty() && name.front() == '\'') name.remove_prefix(1);
    return name.starts_with(module) && (name.size() == module.size() || std::string_view("'\n\r.;)").find(name[module.size()]) != std::string_view::npos);
}

// What runs `argv` (python3 and what it is given), a program of blit's that
// needs `module`, with `python`, the project's own, where that one has the
// module; else with the PATH's python3, which may have it.
std::vector<std::string> python_argv(std::vector<std::string> argv, const std::string& python, std::string_view module);

// The program a shell (or env, or uv run) said it could not find, in what
// it printed: zsh's "zsh:1: command not found: cmake", bash's "bash: line
// 1: cmake: command not found", sh's "sh: 1: exec: cmake: not found",
// fish's "fish: Unknown command: cmake", "env: cmake: No such file or
// directory" (with " (os error 2)" after it from uutils'), uv's "Failed to
// spawn: `cmake`". "" if it said none of those.
// (Only a line that begins with the shell's own name counts: a tool's "not
// found" is about something else.)
inline std::string shell_not_found(std::string_view text) {
    std::string found;
    auto clean = [](std::string_view w) {
        while (!w.empty() && (w.front() == ' ' || w.front() == '`' || w.front() == '\'' || w.front() == '"')) w.remove_prefix(1);
        while (!w.empty() && (w.back() == ' ' || w.back() == '`' || w.back() == '\'' || w.back() == '"' || w.back() == '\r')) w.remove_suffix(1);
        if (w.starts_with("\xE2\x80\x98") && w.ends_with("\xE2\x80\x99") && w.size() >= 6) w = w.substr(3, w.size() - 6);  // (GNU's quotes)
        return w.find_first_of(" \t") == std::string_view::npos ? std::string(w) : std::string();
    };
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string_view::npos) end = text.size();
        std::string_view line = text.substr(at, end - at);
        at = end + 1;
        if (const size_t u = line.find("Failed to spawn: `"); u != std::string_view::npos) {
            const std::string_view rest = line.substr(u + 18);
            if (const size_t q = rest.find('`'); q != std::string_view::npos && q > 0) found = clean(rest.substr(0, q));
            continue;
        }
        const size_t colon = line.find(':');
        if (colon == std::string_view::npos) continue;
        std::string_view who = line.substr(0, colon);
        if (const size_t slash = who.rfind('/'); slash != std::string_view::npos) who = who.substr(slash + 1);
        // (The programs that run another, which say so in their own name:
        // "nice: 'vivado': No such file or directory", "taskset: failed to
        // execute vivado: ...", GNU time's "cannot run vivado: ...".)
        static constexpr std::string_view kWrappers[] = {"env", "nice", "nohup", "timeout", "stdbuf", "taskset", "chrt", "ionice", "time", "xargs", "caffeinate", "arch", "sudo", "doas"};
        const bool wrapper = std::find(std::begin(kWrappers), std::end(kWrappers), who) != std::end(kWrappers);
        if (!(wrapper || (who.size() >= 2 && who.ends_with("sh") && who.find(' ') == std::string_view::npos))) continue;
        std::string_view rest = line.substr(colon + 1);
        while (!rest.empty() && rest.back() == '\r') rest.remove_suffix(1);
        if (const size_t os = rest.rfind(" (os error "); os != std::string_view::npos && rest.ends_with(")"))
            rest = rest.substr(0, os);  // (uutils' coreutils, as Ubuntu's: "nice: vivado: No such file or directory (os error 2)")
        for (const std::string_view say : {" failed to execute ", " cannot run ", " failed to run command "})  // (and what follows is the program)
            if (rest.starts_with(say)) rest = rest.substr(say.size() - 1);
        std::string name;
        if (const size_t c = rest.find("command not found: "); c != std::string_view::npos) {
            name = clean(rest.substr(c + 19));
        } else if (const size_t f = rest.find("Unknown command: "); f != std::string_view::npos) {
            name = clean(rest.substr(f + 17));
        } else if (const size_t z = rest.find("no such file or directory: "); z != std::string_view::npos) {  // (zsh's, for a path: "zsh:1: no such file or directory: ./build/app")
            name = clean(rest.substr(z + 27));
        } else {
            for (const std::string_view tail : {": command not found", ": not found", ": No such file or directory"}) {
                if (!rest.ends_with(tail) && !(rest.ends_with("\r") && rest.substr(0, rest.size() - 1).ends_with(tail))) continue;
                std::string_view before = rest.substr(0, rest.rfind(tail)), verb;
                if (const size_t cut = before.rfind(": "); cut != std::string_view::npos) {
                    verb = before.substr(0, cut);
                    before = before.substr(cut + 2);
                    if (const size_t v = verb.rfind(": "); v != std::string_view::npos) verb = verb.substr(v + 2);
                }
                if (verb == "cd" || verb == "source" || verb == ".") break;  // (a folder or a file, not a program)
                name = clean(before);
                break;
            }
        }
        if (!name.empty()) found = std::move(name);
    }
    return found;
}

// A program the shell found but could not run (126), as it said: zsh's
// "zsh:1: permission denied: ./run.py", bash's "bash: line 1: ./run.py:
// Permission denied", sh's "sh: 1: ./run.py: Permission denied". "" if
// none of those.
inline std::string shell_not_runnable(std::string_view text) {
    std::string found;
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string_view::npos) end = text.size();
        std::string_view line = text.substr(at, end - at);
        at = end + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.remove_suffix(1);
        const size_t colon = line.find(':');
        if (colon == std::string_view::npos) continue;
        std::string_view who = line.substr(0, colon);
        if (const size_t slash = who.rfind('/'); slash != std::string_view::npos) who = who.substr(slash + 1);
        if (!(who.size() >= 2 && who.ends_with("sh") && who.find(' ') == std::string_view::npos)) continue;
        if (const size_t z = line.find("permission denied: "); z != std::string_view::npos) {
            found = std::string(line.substr(z + 19));
        } else if (line.ends_with(": Permission denied")) {
            std::string_view before = line.substr(0, line.size() - 19);
            if (const size_t cut = before.rfind(": "); cut != std::string_view::npos) found = std::string(before.substr(cut + 2));
        }
    }
    return found;
}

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

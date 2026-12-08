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

// The machine as the warnings name it: this one, or a host by its name.
inline std::string machine_name(std::string_view host) {
#if defined(__APPLE__)
    if (host.empty()) return "this Mac";
#else
    if (host.empty()) return "this machine";
#endif
    return std::string(host);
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

}  // namespace blit

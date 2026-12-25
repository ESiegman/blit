#pragma once
// Programs run under a pseudo-terminal: what a terminal tab runs (a shell),
// here or, through blit's agent, on another machine; and what starting and
// ending programs takes that the agent's do too. blit_agentcore's, which
// the agent is built with, so it stays plain POSIX (on Windows,
// src/agent/windows/programs.cpp has these functions instead).
#include <sys/types.h>

#include <span>
#include <string>
#include <vector>

namespace blit {

struct Pty {
    pid_t pid = -1;
    int fd = -1;  // the terminal's side: what the program writes is read here, and what is written here it reads
};

// Starts argv[0] (looked for on PATH) in `cwd` (none: this one), with
// `env` ("NAME=value") added to this process's environment, on a new
// pseudo-terminal of rows by cols that is its controlling terminal. The
// descriptor is non-blocking and closed on exec. (base: the environment to
// add to, and whose PATH is searched, in place of this process's.)
bool pty_spawn(const std::vector<std::string>& argv, const std::string& cwd, const std::vector<std::string>& env, unsigned rows, unsigned cols, Pty* out,
               std::string* err, const std::vector<std::string>* base = nullptr);

// Starts argv[0] on three pipes (quiet: what it writes as errors goes
// nowhere, and `err` is -1), in a process group of its own (`session`: a
// session of its own, with no terminal), with every signal as it is by default. The folder, the environment and `base` as
// pty_spawn's; the descriptors are non-blocking and closed on exec.
struct Piped {
    pid_t pid = -1;
    int in = -1, out = -1, err = -1;
};
bool pipe_spawn(const std::vector<std::string>& argv, const std::string& cwd, const std::vector<std::string>& env, bool quiet, Piped* out, std::string* err,
                const std::vector<std::string>* base = nullptr, bool session = false);

// A program's full path: `name` looked for in the folders of `path` (a
// PATH's; none or empty: /usr/bin:/bin), a regular file that can be run;
// empty if none is. A name with a '/' in it is taken as it is.
std::string find_program(const std::string& name, const char* path);

// The environment a program is started with: `base` ("NAME=value"; null:
// this process's), less what `env` gives, and then `env`.
std::vector<std::string> merged_env(const std::vector<std::string>* base, std::span<const std::string> env);

// A program's process group sent `sig` (its own: a pseudo-terminal's
// program leads a session, and a program spawned with a group of its own
// leads that), once, and the program by itself where it leads no group (yet)
// and has not exited (`exited`); with `tty`, its terminal's side, the job in front of it as well, which a
// shell with job control puts in a group of its own. (The group even when
// the program has exited: what it started may still be running.)
void signal_group(pid_t pid, int sig, bool exited = false, int tty = -1);

// The terminal's new size (the program is told with SIGWINCH), and in
// pixels (what a program that draws pictures sizes them by; 0: not known).
void pty_resize(int fd, unsigned rows, unsigned cols, unsigned width_px = 0, unsigned height_px = 0);

}  // namespace blit

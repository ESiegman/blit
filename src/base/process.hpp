#pragma once
// The one way blit starts a program (POSIX): argv, environment, folder,
// what its stdin, stdout and stderr are, a process group or a session of
// its own. Whatever starts here gets what every start needs, so that no
// caller can forget it:
//   - pipes made close-on-exec from the start (pipe2), so that a program
//     another thread starts meanwhile does not hold this one's open (its
//     reader would never see the end);
//   - nothing else blit has open handed to it (CLOEXEC_DEFAULT, or glibc's
//     closefrom);
//   - its signals as a shell would give them (spawn.hpp's spawn_attr_init:
//     SIGPIPE not ignored, none blocked);
//   - waiting that sees EINTR, a time limit, a stop_token, and a kill that
//     reaches the whole group when it has one.
// Raw fork, popen and posix_spawn are for this file alone
// (.github/ci/greps.py says so in CI).
#include <sys/types.h>

#include <functional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// What one of a program's stdin, stdout, stderr is.
enum class Stdio : u8 {
    kNull,     // /dev/null
    kPipe,     // a pipe, its other end Process::in, out or err
    kInherit,  // blit's own
    kFile,     // (stdin only) the file ProcessSpec::in_file
    kOut,      // (stderr only) where stdout goes
    kAppend,   // (stderr only) appended to ProcessSpec::log, made if it is not there
};

struct ProcessSpec {
    std::vector<std::string> argv;  // argv[0]: a path, or (no '/') a name looked for on PATH (env's, where env has one)
    std::string cwd;                // "": blit's
    const std::vector<std::string>* env = nullptr;  // the whole environment, NAME=value each; null: blit's own
    Stdio in = Stdio::kNull, out = Stdio::kPipe, err = Stdio::kNull;
    std::string log;        // for err == kAppend
    std::string in_file;    // for in == kFile: a full path
    bool group = false;     // a process group of its own, killed whole (and not ended by what ends blit's)
    bool session = false;   // a session of its own (setsid): no terminal; a group of its own too
};

// A program started: the ends of the pipes asked for (-1 for the others),
// close-on-exec, the caller's to close.
struct Process {
    pid_t pid = -1;
    int in = -1, out = -1, err = -1;
    bool group = false;  // pid is its group's too
};

// What process_wait and process_run give besides an exit status (0..255, or
// 128 + the signal that ended it).
inline constexpr int kProcessFailed = -1;   // could not be started (errno says why), or waited for
inline constexpr int kProcessRunning = -2;  // still running when the time was up
inline constexpr int kProcessKilled = -3;   // killed: its time was up, or it was stopped

// Started, or false with *why (errno's text; errno is left as it was).
bool process_start(const ProcessSpec& spec, Process* p, std::string* why = nullptr);

// Its exit status once it ends: ms < 0 waits as long as it takes, 0 not at
// all; kProcessRunning if it had not ended by then.
int process_wait(pid_t pid, int ms = -1);

// The signal sent to it, or to its whole group if it has one of its own.
void process_kill(const Process& p, int sig);

// It ended, whatever it takes: `alone_ms` for it to end by itself (its
// input closed, or told to quit in words of its own), then SIGTERM and
// `asked_ms` more (0: it is not asked), then SIGKILL; and waited for, so
// that it is nobody's zombie. Its exit status, as process_wait gives it.
int process_end(const Process& p, int asked_ms, int alone_ms = 0);
// The same of a program held otherwise (one the agent runs on another
// machine): `wait` as process_wait, `kill` as process_kill.
int process_end_by(const std::function<int(int ms)>& wait, const std::function<void(int sig)>& kill, int asked_ms, int alone_ms);

// All of `bytes` written to `fd`, one that blocks; false if its reader has
// gone (or the disk is full: errno says).
bool write_whole(int fd, std::string_view bytes);

// What `fd` gives until it closes, at most `most` bytes, or until `until`
// (steady_ms's clock) or a stop.
void process_read_all(int fd, std::string* out, i64 until_ms, std::stop_token stop = {}, size_t most = 64u << 20);

// A pipe both of whose ends are close-on-exec from the start (pipe2), so
// that no program started meanwhile, on any thread, holds it open; false
// with errno if not.
bool pipe_cloexec(int fds[2]);

// The time process_read_all's `until` counts in (ms, a steady clock).
i64 process_now_ms();

// Run to its end: `input` written to its stdin (spec.in kPipe; kNull if it
// is empty), its stdout (and its stderr if spec.err is kOut) into *out, its
// stderr into *err if spec.err is kPipe. Its exit status, kProcessFailed,
// or kProcessKilled if it was still running after `ms` (0: no limit), or
// was stopped: what it started is then ended with it. A program it leaves
// running as it ends is left so, and not waited for.
int process_run(ProcessSpec spec, std::string* out, int ms = 10000, std::stop_token stop = {}, std::string_view input = {}, std::string* err = nullptr);

// A program started apart: a session of its own, stdin, stdout and stderr
// /dev/null, and not blit's child once started (it goes on after blit and
// is nobody's zombie). False if it could not be started.
bool process_start_apart(const std::vector<std::string>& argv, const std::string& cwd = {});

// The arguments a running program was started with, each as it was given
// (none: it is gone, or not ours to see).
std::vector<std::string> process_args(pid_t pid);

}  // namespace blit

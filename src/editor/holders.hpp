#pragma once
// Who holds a device or a port (the Machine tab's "who holds it"): a serial
// port's device (/dev/ttyACM0, /dev/cu.usbmodem*) or a TCP or UDP port
// (:3333, a probe's gdb server), and the processes that have it open. Read
// from `lsof -F` where the machine has lsof, else from Linux's own files
// (/proc/net/tcp and udp, each process's /proc/PID/fd, and ps), all asked
// with one sh script and read here, as pure functions. Then what a process
// was started as (its command line and folder), to start it again.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// What is asked about: a port (":3333", "3333", "tcp:3333", "udp:5353") or
// a device's path ("/dev/ttyACM0", a pattern with * in it).
struct HoldQuery {
    bool port = false;
    std::string proto;  // a port's: "tcp", "udp", "" either
    u32 number = 0;
    std::string path;   // a device's
    std::string said() const;  // as shown: ":3333", "udp:5353", "/dev/ttyACM0"
};
bool hold_query(std::string_view typed, HoldQuery* q, std::string* why);

// One process holding it, once for each way it does.
struct Holder {
    i32 pid = 0;
    std::string command, user;
    std::string fd;    // "3u", "cwd" (lsof's), "7" (Linux's own)
    std::string what;  // "/dev/ttyACM0", "TCP 127.0.0.1:3333 (LISTEN)", "UDP *:5353"
};

// The script that asks (sh), and what it printed read: `from` says which
// way ("lsof", "/proc").
std::string holders_script(const HoldQuery& q);
std::vector<Holder> holders_read(std::string_view out, const HoldQuery& q, std::string* from);

// `lsof -F pcLftPnT`'s fields read: a process's (p, c, L), then each of its
// files' (f, t, P, n, T: TST=LISTEN).
std::vector<Holder> holders_from_lsof(std::string_view text);

// A socket of /proc/net/tcp, tcp6, udp or udp6.
struct NetSocket {
    std::string proto;  // "TCP", "UDP"
    std::string local, remote;  // "127.0.0.1:3333", "[::1]:3333"
    u32 local_port = 0, remote_port = 0;
    std::string state;  // "LISTEN", "ESTABLISHED"; a UDP's: "" (or "ESTABLISHED", connected)
    u64 inode = 0;
};
std::vector<NetSocket> proc_net_read(std::string_view text, std::string_view proto);

// The fallback's output read: the sockets (after "blit-tcp" and
// "blit-udp"), each process's open files ("blit-fd": `/proc/PID/fd/N
// TARGET` a line, a socket's target "socket:[INODE]"), and ps's
// (`pid user args` a line, after "blit-ps").
std::vector<Holder> holders_from_proc(std::string_view text, const HoldQuery& q);

// What a process was started as, to start it again: its command line,
// quoted for sh, and its folder (Linux's /proc/PID/cwd, else lsof's).
// `argv` holds its arguments as they were given (Linux's
// /proc/PID/cmdline); without them the command line is ps's, which joins
// the arguments with spaces: `ps` is what it printed, and each of its
// words is quoted as one argument.
struct Relaunch {
    std::string args, cwd;
    std::vector<std::string> argv;
    std::string ps;
};
std::string relaunch_script(i32 pid);
bool relaunch_read(std::string_view out, Relaunch* r);
// Arguments read another way (process_args), taken if they are what ps printed.
void relaunch_exact(std::vector<std::string> argv, Relaunch* r);

}  // namespace blit

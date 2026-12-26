#pragma once
// Sockets as every one of blit's is made: closed for the programs it starts,
// no SIGPIPE, never waiting by itself. A connection to a host within a time,
// and a port listened on. (Not the agent's, which is built apart from this.)
#include <sys/socket.h>

#include <functional>
#include <string>

#include "common.hpp"

namespace blit {

// What every send() is given, so that an end that has gone is an error and
// not a signal (macOS has it on the socket: socket_own).
#ifdef MSG_NOSIGNAL
inline constexpr int kSendFlags = MSG_NOSIGNAL;
#else
inline constexpr int kSendFlags = 0;
#endif

void fd_nonblocking(int fd);
// Closed on exec (macOS has no SOCK_CLOEXEC), and no SIGPIPE.
void socket_own(int fd);

// Waits for `events` on fd, `ms` at most: what came goes to `got` (0:
// nothing yet, it is asked again). False: it is not wanted any more.
using NetWait = std::function<bool(int fd, short events, int ms, short* got)>;
// The plain one: asks `stopped` ten times a second.
NetWait net_wait(std::function<bool()> stopped);

struct NetFail {
    std::string lookup;       // why the name has no address ("" when it has)
    int err = 0;              // errno of the last address tried (ETIMEDOUT: no answer in time)
    bool called_off = false;  // `wait` said so
};

// A socket connected to host:port, own, nonblocking and (TCP) with no delay;
// or -1. In `ms` at most, the name's lookup aside: each address of the name
// has its share of what is left, so that one that never answers leaves time
// for the next.
int net_connect(const std::string& host, int port, int ms, const NetWait& wait, NetFail* fail, bool datagrams = false);

// Listens on a port of this machine (0: any that is free, in `bound`), for
// this machine alone or, with `lan`, for the network. Own and nonblocking;
// -1 and why.
int net_listen(u16 port, bool lan, u16* bound, std::string* why);

// Who has connected, own, nonblocking and (TCP) with no delay; -1: nobody.
int net_accept(int listener);

}  // namespace blit

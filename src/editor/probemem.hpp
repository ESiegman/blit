#pragma once
// A running board's memory read and written through its debug probe, over a
// connection that stays open: many small accesses a second, where a flash
// tool's command (boardcmd.hpp) takes a tenth of one each. The way there is
// a server the probe's tool has, and there are two kinds of them:
//
//   - OpenOCD's Tcl port ("openocd"): read_memory and write_memory while the
//     processor runs.
//   - a gdb server ("gdb"): probe-rs's, pyOCD's, J-Link's, OpenOCD's own,
//     QEMU's, Renode's. The protocol has no access to a processor that
//     runs, so it is stopped for each and let run again at once.
//
// Which tool serves a board, and how it is started without resetting what
// runs, is a row of probe_server's table. One thread's: nothing here is
// locked, and each access waits for its answer.
#include <memory>
#include <string>
#include <string_view>

#include "common.hpp"
#include "loopback.hpp"

namespace blit {

struct Board;

class ProbeMemory {
public:
    virtual ~ProbeMemory() = default;
    // Bytes as they are in the memory (`at` and their number: in fours); false, and why.
    virtual bool read(u64 at, u32 n, std::string* out, std::string* why) = 0;
    virtual bool write(u64 at, std::string_view bytes, std::string* why) = 0;
    // Several accesses that go together (a processor that has to stop for
    // them stops once), from hold() to go().
    virtual bool hold(std::string* why) = 0;
    virtual void go() = 0;
};
// `kind`: "openocd" or "gdb"; `big`: the board's words have their high byte
// first. Connected at its first access, and again after one that failed.
std::unique_ptr<ProbeMemory> probe_memory(std::string_view kind, LoopbackEnd end, bool big, LoopbackDial dial = {});

// The server for a board's probe, by its debug preset (boarddebug.hpp).
struct ProbeServer {
    std::string kind;     // ProbeMemory's
    std::string command;  // for sh ("": it runs already, at `port`)
    std::string tool;     // the program it needs
    u16 port = 0;
    std::string why;      // it cannot be reached so
};
ProbeServer probe_server(const Board& b, const std::string& preset, u16 free_port);
// "gdb:127.0.0.1:3333", "openocd:6666": a server the user started (false: it is none).
bool probe_server_named(std::string_view text, std::string* kind, LoopbackEnd* end);

// The packets of gdb's remote protocol: "$m20000000,4#9d".
std::string gdb_packet(std::string_view body);
// The next whole packet's body in what came, taken out of it (acknowledgements and noise passed over).
bool gdb_packet_next(std::string* came, std::string* body);

}  // namespace blit

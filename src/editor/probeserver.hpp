#pragma once
// The server through which a board's debug probe gives its memory
// (probemem.hpp), by the board's debug preset: a row for each tool, with
// how it is started without resetting what runs.
#include <string>

#include "common.hpp"

namespace blit {

struct Board;

// The server for a board's probe, by its debug preset (boarddebug.hpp).
struct ProbeServer {
    std::string kind;     // ProbeMemory's
    std::string command;  // for sh ("": it runs already, at `port`)
    std::string tool;     // the program it needs
    u16 port = 0;
    std::string why;      // it cannot be reached so
};
ProbeServer probe_server(const Board& b, const std::string& preset, u16 free_port);

}  // namespace blit

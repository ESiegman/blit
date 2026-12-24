#pragma once
// The packets of gdb's remote protocol, written and read: what a probe's
// server (probemem.cpp) and a simulator's (simqemu.cpp) are asked in.
#include <string>
#include <string_view>

namespace blit {

// "$m20000000,4#4f".
std::string gdb_packet(std::string_view body);
// The next whole packet's body in what came, taken out of it (acknowledgements and noise passed over).
bool gdb_packet_next(std::string* came, std::string* body);

}  // namespace blit

// libFuzzer: what blit sends its agent on another machine (protocol.hpp):
// frames, split by their lengths as the agent's main loop splits them, each
// read as its request is. Only the requests that name no file and start no
// program or thread are carried out (hello, a connection's environment, the
// ping, a program's input, size, flow and signal, the programs kept running
// asked for again, askpass answers): the rest would do what they ask, on
// the machine the fuzzer runs on. Replies go to /dev/null.
#include <cstdint>
#include <string_view>

#include "split.hpp"

void blit_agent_fuzz(std::string_view bytes);

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    blit_agent_fuzz(fuzz::bytes(data, size));
    return 0;
}

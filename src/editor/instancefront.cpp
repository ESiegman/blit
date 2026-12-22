// The window of the blit that took what this one handed over, brought to the
// front (instance.hpp). Apart from instance.cpp, which is also linked into
// programs without the Mac application's code (tests/fuzz_buffer.cpp).
#include "instance.hpp"
#include "remote.hpp"

#if defined(__APPLE__)
#include "macapp.h"
#endif

namespace blit {

void instance_front(int pid) {
#if defined(__APPLE__)
    if (!blit_mac_front_process(pid)) blit_mac_front_bundle(program_path().c_str());
#else
    (void)pid;
#endif
}

}  // namespace blit

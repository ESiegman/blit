// libFuzzer: MATLAB code read into its tree (matlabcode.hpp), and blit's
// own checks of it (matlabcheck.hpp).
#include <cstddef>
#include <cstdint>

#include "matlabcheck.hpp"
#include "split.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    (void)blit::matlab_checks(fuzz::bytes(data, size));
    return 0;
}

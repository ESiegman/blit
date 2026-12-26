#pragma once
// Where Arm's GCC for a microcontroller (arm-none-eabi-gcc) is when the PATH
// has not got it: under $ARM_TOOLCHAIN, or where Arm's installers put it.
// One list, for the CMake files blit writes, the Targets tab and the start
// screen's look at a machine.
#include <span>
#include <string>
#include <string_view>

namespace blit {

// Its programs' folders, "~" the home folder and "*" any name's end:
// "$ARM_TOOLCHAIN/bin" first.
std::span<const std::string_view> arm_gcc_folders();

// The program in each, as patterns for sh (no ' in them: they can go in
// sh -c '...').
std::string arm_gcc_patterns();

// The folders after $ARM_TOOLCHAIN's, as patterns for CMake's file(GLOB).
std::string arm_gcc_cmake();

}  // namespace blit

#pragma once
// SHA-256 (FIPS 180-4) of bytes in memory, for checksums other programs
// write (an ESP32's crash dump, the ELF it names): nothing secret, and no
// signature, is checked with it (src/sign has its own).
#include <array>
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

std::array<u8, 32> sha256(std::string_view bytes);
std::string sha256_hex(std::string_view bytes);  // (64 digits, in lower case)

}  // namespace blit

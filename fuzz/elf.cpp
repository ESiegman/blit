// libFuzzer: the ELF reader (elf.hpp): headers, sections, symbols, and an
// address asked of what it read.
#include <cstdint>
#include <string>

#include "elf.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    std::string why;
    const auto e = blit::Elf::read(std::string(reinterpret_cast<const char*>(data), size), &why);
    if (!e) return 0;
    blit::u64 off = 0;
    for (blit::u64 a : {0ull, 0x8000000ull, 0x400000ull, 0x20000000ull}) (void)e->function_at(a, &off);
    return 0;
}

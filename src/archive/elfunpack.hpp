#pragma once
// An ELF's packed debug sections unpacked in place (elfunpack.cpp).
#include <string>

namespace blit {

// An ELF whose debug sections are packed (SHF_COMPRESSED, zlib's or zstd's)
// with them unpacked, so that what they say can be looked through. True
// where there was nothing to do too; false: one could not be, and what is
// in it is not known.
bool elf_unpack_debug(std::string* elf);

}  // namespace blit

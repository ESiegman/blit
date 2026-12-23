#pragma once
// DWARF's numbers in words: an expression that says where a variable is
// ("rdi", "[rsp + 16]", "0x20000010"), a language, a processor's
// registers. Pure. The registers of a processor are rows of a table by its
// ELF number (dwarfwords.cpp): another processor is more rows, and one with
// none has its registers by number.
#include <functional>
#include <string>
#include <string_view>

#include "common.hpp"
#include "dwarf.hpp"

namespace blit {

// "C++", "Rust"; "language 0x1234" for one not known, "" for 0.
std::string dwarf_language(u64 code);
// A register by the number the processor's ABI gives it for DWARF.
std::string dwarf_register(u16 machine, u64 number);
// Where an expression says something is, or what it says its value is. One
// that is not made out so: its operations by their names. `address`: how
// one is written (null: a number).
std::string dwarf_where(const dwarf::Reader& r, const dwarf::Head& u, std::string_view expr, u16 machine, const std::function<std::string(u64)>& address = {});
// The address an expression is, when it is that alone: a variable that has a
// place of its own in memory. (`thread`: a place in each thread's storage.)
bool dwarf_address(const dwarf::Reader& r, const dwarf::Head& u, std::string_view expr, u64* addr, bool* thread);

}  // namespace blit

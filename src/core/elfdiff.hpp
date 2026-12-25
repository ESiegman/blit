#pragma once
// Two ELF files compared as a linker's output is (blit --diff a.elf b.elf):
// the header (machine, type, entry), the sections added, removed and
// changed in size or in bytes, the symbols (.symtab, else .dynsym; those
// elf.hpp keeps: functions, objects and labels defined in a section)
// added, removed and changed in size, and the totals. Text for a terminal,
// as diff's is: nothing is written for what is the same.
//
// The standard library and elf.hpp only: no window, so that a script or
// CI can run it (blit_core).
#include <map>
#include <string>
#include <string_view>

#include "elf.hpp"

namespace blit {

// `a` against `b`, named as given; the report in *out. 0 when they are
// the same file (byte for byte), 1 when they differ (as diff's exit code).
int elf_diff(const Elf& a, const Elf& b, const std::string& name_a, const std::string& name_b, std::string* out);

// Two files here compared; *out the report, or why they could not be read
// (then 2, as diff's trouble is).
int elf_diff_files(const std::string& a, const std::string& b, std::string* out);

// What a symbol is matched by from one build to another: its name, and a
// local one's file too, "helper (uart.c)": two files' static helpers of one
// name are two symbols.
std::string symbol_key(std::string_view name, std::string_view local_file);
// A file's symbols by that, those of one key taken together.
struct ElfSymbolSize {
    u32 count = 0;
    u64 size = 0;
    u8 type = 0;  // (the first one's: ElfSymbol::type)
};
std::map<std::string, ElfSymbolSize> elf_symbol_sizes(const Elf& e);

// Whether a file here starts as an ELF does.
bool file_is_elf(const std::string& path);

}  // namespace blit

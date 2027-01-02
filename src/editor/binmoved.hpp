#pragma once
// Whether a symbol is the same in two builds of a program (binfile.hpp's
// model, any format): its bytes, but for the addresses in them that differ
// only because other code or data moved. An address is the same when what is
// there is: the same symbol as far in, the same import, or, where no symbol
// is, the same text or number.
//
// In an object file the references say where the addresses are. In a linked
// program an instruction's are found by its processor, a row of a table in
// binmoved.cpp (x86, x86-64, Arm, AArch64, RISC-V, Xtensa, AVR); of another
// processor only whole addresses in data are known, so its moved functions
// count as changed. Nothing here knows of windows or of the disk.
#include <memory>
#include <string_view>

#include "binfile.hpp"
#include "common.hpp"

namespace blit {

class BinSame {
public:
    // (Both kept by the caller for as long as this is.)
    BinSame(const BinFile& was, const BinFile& now);
    ~BinSame();
    BinSame(const BinSame&) = delete;
    BinSame& operator=(const BinSame&) = delete;

    // Symbol number `a` of the first and `b` of the second, of one size:
    // whether they are the same. True also where that cannot be told: one
    // with no bytes in the file, an object's against a linked program's.
    bool symbol(u32 a, u32 b) const;

private:
    struct Work;
    std::unique_ptr<Work> work_;
};

// Whether a symbol's name is the assembler's own ("ltmp1", "l_.str.3" in a
// Mach-O object), numbered afresh in every build.
bool bin_made_up(const BinFile& f, std::string_view name);

}  // namespace blit

#pragma once
// An object file's code as instructions that can be followed: what an
// objdump (binutils' or LLVM's) prints of it, with where each instruction
// goes, whether the next is reached from it, and which function it calls,
// as the object's own references say (BinFile::refs). What an instruction
// does is known by its name only, a row of a table for each processor, so
// another processor is another row.
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "binfile.hpp"
#include "common.hpp"

namespace blit {

struct CodeInsn {
    static constexpr u64 kNowhere = ~0ull;
    u32 section = 0;
    u32 size = 0;
    u64 at = 0;                // (as BinSymbol::addr)
    std::string_view text;     // "mov    $0x90,%edi"
    std::string_view callee;   // the function it calls or leaves for, by its symbol ("" not one)
    u32 to_section = ~0u;
    u64 to = kNowhere;         // where a jump in this file goes
    bool ends = false;         // the one after it is not reached from it
    bool call = false;
    bool indirect = false;     // it goes where a register or a table says
};

class ObjectCode {
public:
    // `listing`: "objdump -d --no-show-raw-insn" of the file.
    static ObjectCode read(const BinFile& f, std::string listing);

    bool known() const { return known_; }  // its processor's jumps are (a row of the table)
    const std::vector<CodeInsn>& insns() const { return insns_; }  // by section, then address
    const std::vector<BinRef>& refs() const { return refs_; }      // the same way
    std::span<const CodeInsn> code(u32 section, u64 from, u64 to) const;
    std::span<const BinRef> refs(u32 section, u64 from, u64 to) const;
    // The numbers written in an instruction ("$0x90", "#144", "a0,144").
    static std::vector<u64> numbers(std::string_view text);

private:
    std::shared_ptr<const std::string> listing_;
    std::vector<CodeInsn> insns_;
    std::vector<BinRef> refs_;
    bool known_ = false;
};

// The references of an object by section and address (none: it says none).
std::vector<BinRef> object_refs(const BinFile& f);
// Those in one stretch, of a list so ordered.
std::span<const BinRef> refs_between(const std::vector<BinRef>& refs, u32 section, u64 from, u64 to);
// A section's bytes with what the linker would write of distances in this
// file written in (a RISC-V's tables are none without).
std::string refs_written(const BinFile& f, const std::vector<BinRef>& refs, u32 section);
// The name of what one refers to: its own, else that of the symbol there ("": none).
std::string_view ref_name(const BinFile& f, const BinRef& r);

}  // namespace blit

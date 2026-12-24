#pragma once
// A crash dump (dumpimage.hpp) served to gdb as a board stopped where the
// dump was made: the remote protocol's questions answered from the dump,
// and, for what it did not save, from the program's ELF (its code and
// constants alone: what the program could write is said not to be there,
// never what it held when it was built). gdb starts it itself, as
// `target remote | blit --dump-server DUMP ELF`, and asks on its stdin.
#include <memory>
#include <string>
#include <string_view>

#include "dumpimage.hpp"

namespace blit {

class DumpServer {
public:
    DumpServer(std::shared_ptr<const DumpImage> dump, std::shared_ptr<const Elf> elf);
    // The answer to a packet, both without their "$", "#" and checksum; ""
    // is the protocol's own word for a question not taken. `done`: it was
    // the last (gdb went).
    std::string answer(std::string_view packet, bool* done);

private:
    const DumpThread& chosen() const;
    std::string reg(const DumpThread& t, u32 number) const;
    std::string memory(u64 addr, u64 n) const;
    u64 thread_number(size_t i) const { return i + 1; }

    std::shared_ptr<const DumpImage> d_;
    std::shared_ptr<const Elf> elf_;
    size_t thread_ = 0;  // (the one registers are asked of)
};

// The protocol on two file descriptors until the other end goes: 0.
int dump_serve(DumpServer& s, int in, int out);
// blit's own `--dump-server DUMP [ELF]`.
int dump_server_main(const std::string& dump, const std::string& elf);

}  // namespace blit

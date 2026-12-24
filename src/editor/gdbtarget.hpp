#pragma once
// A program stopped, run and looked at through a gdb server, with no gdb:
// what a debug probe's tool, QEMU and Renode all serve. Breakpoints, a step,
// the processor's registers by the names the server's description gives them
// (qXfer's target.xml), memory in accesses of the size asked for, and the
// server's own commands ("reset halt"). One thread's: each question waits
// for its answer.
#include <atomic>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "gdblink.hpp"

namespace blit {

struct GdbReg {
    std::string name;  // one name for a register, whatever the server calls it: "r13" is "sp", RISC-V's "x10" "a0"; lower-case
    u32 number = 0, bits = 32;
    bool system = false;  // one of the many a RISC-V core's description has beside those a program works with (its CSRs)
};
// The registers a server's description lists: `file` gives a file of it by
// name, "target.xml" first, then those that one includes. None: it has none.
std::vector<GdbReg> gdb_registers(const std::function<bool(const std::string& name, std::string* text)>& file);
// Those of an ELF's processor where the server describes none (Arm's M
// profile, RISC-V), as gdb itself then takes them to be.
std::vector<GdbReg> gdb_registers_known(int elf_machine, bool wide);

class GdbTarget {
public:
    // `code`: how long an instruction a breakpoint is put in place of is
    // (2 of Thumb and compressed RISC-V, else 4). Nothing is waited for once
    // `stop` says so.
    GdbTarget(LoopbackEnd end, int elf_machine, bool wide, bool big, int code, const std::atomic<bool>* stop = nullptr, LoopbackDial dial = {})
        : link_(std::move(end), std::move(dial)), stop_(stop), machine_(elf_machine), wide_(wide), big_(big), code_(code) {}
    ~GdbTarget() { let_go(); }

    // Connected, which stops the program: tried until `go_on` says no (asked
    // now and then with nothing in between), as a server takes a while to start.
    bool connect(const std::function<bool()>& go_on, std::string* why);
    // Every breakpoint taken away, and the program left to run on without this.
    void let_go();

    const std::vector<GdbReg>& registers() const { return registers_; }
    const GdbReg* named(std::string_view name) const;
    // False: the connection is gone (why). A register or memory that cannot
    // be read is nothing.
    bool reg(const GdbReg& r, std::optional<u64>* value, std::string* why);
    bool read(u64 at, u32 n, std::optional<std::string>* bytes, std::string* why);
    // One of the server's own commands, and what it said.
    bool monitor(const std::string& command, std::string* said, std::string* why);

    // A breakpoint of the processor's own where it has room for one, else
    // one in the code. `set`: whether there is one now.
    bool breakpoint(u64 at, bool on, bool* set, std::string* why);
    enum Ran : u8 { kStopped, kRunning, kEnded, kLost };
    // Run for `ms` at the most; kRunning: it runs still.
    Ran run(int ms, std::string* why);
    // Stopped where it is; and one instruction carried out.
    Ran interrupt(std::string* why);
    Ran step(std::string* why);
    // The number of the signal the program last stopped by (5: a breakpoint).
    int signal() const { return signal_; }

private:
    bool ask(std::string_view body, std::string* answer, std::string* why, int ms = GdbLink::kAnswerMs);
    bool describe(std::string* why);
    Ran stopped(int ms, std::string* why);
    bool packet(std::string* body, std::string* why, int ms);
    GdbLink link_;
    const std::atomic<bool>* stop_ = nullptr;
    int machine_ = 0;
    bool wide_ = false, big_ = false;
    int code_ = 4;
    bool runs_ = false, whole_ = false;  // (whole_: registers only all at once, "g")
    std::vector<GdbReg> registers_;
    std::vector<std::pair<u64, char>> breaks_;  // where, and of which kind ('1' the processor's own)
    int signal_ = 0;
};

}  // namespace blit

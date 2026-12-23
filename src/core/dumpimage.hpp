#pragma once
// A crash dump a board's firmware made of itself, read into one form that
// knows no kernel and no chip: the memory it saved, its threads and their
// registers (by gdb's own numbers), why it stopped, and what the log said
// beside it. dumpserver.hpp serves one to gdb as a board that has stopped
// there, so that everything a session on a board shows (the stack, the
// variables, memory, the threads) is shown of the dump.
//
// A kind of dump is a row of dump_formats(): Zephyr's (subsys/debug/
// coredump), as text in a log ("#CD:5a45..."), as the bytes themselves and
// as its flash backend saves them; ESP-IDF's (dumpesp.hpp), as its flash
// partition and a log have it.
// What a processor's registers are numbered is a row of dump_machines().
//
// Everything in a dump is a board's word, often cut short by the crash it
// tells of: each size is checked against the bytes there are, and what was
// read before the end is kept, `cut` saying that there was more.
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "elf.hpp"
#include "fault.hpp"

namespace blit {

// How gdb numbers a processor's registers, for the packets it asks with.
struct DumpMachine {
    std::string_view name;  // "Cortex-M", "RISC-V"
    u16 elf = 0;            // the ELF's e_machine
    u8 word = 4;            // a register's bytes (but for `narrow`'s)
    u32 count = 0;          // the registers of the g packet
    u32 pc = 0, sp = 0;     // their numbers
    u32 narrow = ~0u;       // from this one on, registers of four bytes (x86-64's eflags and segments, arm64's cpsr)
};
const std::vector<DumpMachine>& dump_machines();

// gdb's numbers for the registers of an Xtensa core, which differ by the
// chip and the toolchain that made its gdb (Zephyr's scripts/coredump/
// gdbstubs/arch/xtensa.py): the first of a0 to a15, the first of LBEG, LEND
// and LCOUNT; -1 for one the core has not.
struct XtensaRegs {
    u8 soc, toolchain;  // (Zephyr's numbers for them; toolchain 0: any)
    u32 g;              // the g packet's registers
    int pc, exccause, excvaddr, sar, ps, scompare1, a0, lbeg, windowbase, windowstart;
};
const XtensaRegs* xtensa_regs(u8 soc, u8 toolchain);  // (null: not known)

struct DumpThread {
    u64 id = 0;         // its thread object's address (0: not known)
    std::string name;   // "main" ("" not known)
    std::string state;  // "running", "pending", "suspended" ("" not known)
    static constexpr int kNoPriority = 1 << 30;
    int priority = 0;   // (kNoPriority: not known)
    bool current = false;     // the one that was running
    std::map<u32, u64> regs;  // by gdb's numbers; one not here is not known
};

struct DumpImage {
    std::string format;  // the row's name
    DumpMachine machine;
    int signal = 7;      // what gdb is told it stopped with
    std::string reason;  // "CPU exception", "stack overflow found", in words
    std::string detail;  // what the processor says of it, where the dump or the log does: "Load access fault"
    std::vector<std::string> log;  // the lines of the log that told of the crash, without their times
    bool cut = false;    // it ends before its end
    u64 fault = 0;       // where it went wrong, where that is not the PC it stopped at (0: it is): abort()'s caller
    std::string chip;        // the chip it says it is of, as its maker's tools name it: "esp32s3" ("" it says none)
    std::string elf_sha256;  // the start of its program's ELF's SHA-256, in hex, as much as it keeps ("" it says none)
    struct Block {
        u64 addr = 0;
        std::string bytes;
    };
    std::vector<Block> memory;        // by address
    std::vector<DumpThread> threads;  // at least one; the current one first

    // Bytes at addr: how many there are from it on, at most n (0: not in the dump).
    std::string read(u64 addr, size_t n) const;
    bool word(u64 addr, u32 bytes, u64* v) const;
    u64 pc() const;
};

struct DumpFormat {
    std::string_view name;
    // Whether a file's bytes hold one (its start, or a log's text whole).
    bool (*is)(std::string_view bytes);
    // The last whole one there (else the last); null, and why. The ELF, which may be null, is
    // where its kernel's threads are found from.
    std::shared_ptr<DumpImage> (*read)(std::string_view bytes, const Elf* elf, std::string* why);
    // In a log: what the lines it begins and ends with hold (crashscan.hpp
    // keeps what is between them); "" for one that is never in a log.
    std::string_view begins, ends;
};
const std::vector<DumpFormat>& dump_formats();
// The format a file's bytes are of; null for none.
const DumpFormat* dump_format_of(std::string_view bytes);
std::shared_ptr<DumpImage> dump_read(std::string_view bytes, const Elf* elf, std::string* why);

// A log line without what the logger puts before its text (its time,
// level and module): "[00:00:00.120,000] <err> os: ***** MPU FAULT *****".
std::string_view dump_log_text(std::string_view line);

// What Zephyr's flash backend writes before a dump: where the dump is after
// it, its bytes, and what is wrong with it ("" nothing).
struct ZephyrFlashHeader {
    u32 at = 0;
    u64 size = 0;
    u16 sum = 0;  // (its bytes added up)
    std::string why;
};
bool zephyr_flash_header(std::string_view bytes, ZephyrFlashHeader* h);

// How a thread is said beside its name: "pending, priority 5" ("" nothing is known).
std::string dump_thread_words(const DumpThread& t);

// Whether the dump was made by this ELF's program, as far as can be told:
// "" when it may be, else why not.
std::string dump_mismatch(const DumpImage& d, const Elf& elf);

// The fault report (fault.hpp) of a dump: `where` names the addresses.
std::vector<u64> dump_addresses(const DumpImage& d);
FaultReport dump_report(const DumpImage& d, const std::map<u64, SourceFrame>& where);

}  // namespace blit

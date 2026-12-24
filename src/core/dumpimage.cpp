#include "dumpimage.hpp"

#include <algorithm>
#include <utility>

#include "dumpesp.hpp"
#include "sha256.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u64 kNone = ~0ull;

enum MachineRow : u8 { kCortexM, kRiscV32, kRiscV64, kArm64, kX86, kX86_64, kXtensa };

std::string_view trimmed(std::string_view s) { return str_trim(s, " \t\r"); }

// A line without its colours (Zephyr's log has them on a serial port).
std::string strip_ansi(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\x1b' && i + 1 < s.size() && s[i + 1] == '[') {
            for (i += 2; i < s.size() && !(s[i] >= '@' && s[i] <= '~');) ++i;
        } else if (s[i] != '\r') {
            out += s[i];
        }
    }
    return out;
}

// Little-endian numbers taken from bytes in turn; past the end, `ok` is false.
struct Reader {
    std::string_view s;
    bool ok = true;
    u64 get(u32 n) {
        if (s.size() < n) {
            ok = false;
            s = {};
            return 0;
        }
        u64 v = 0;
        for (u32 i = n; i-- > 0;) v = v << 8 | static_cast<unsigned char>(s[i]);
        s.remove_prefix(n);
        return v;
    }
    // Up to n bytes: fewer (and !ok) at the end.
    std::string_view take(u64 n) {
        if (s.size() < n) ok = false;
        const std::string_view r = s.substr(0, static_cast<size_t>(std::min<u64>(n, s.size())));
        s.remove_prefix(r.size());
        return r;
    }
};

// ---------------------------------------------------------------- Zephyr

// What a processor's exception was, by its number (x86's vectors): its name
// and the signal gdb's own stub gives it (gdb/stubs/i386-stub.c).
struct Vector {
    u32 number;
    int signal;
    std::string_view name;
};
constexpr Vector kX86Vectors[] = {
    {0, 8, "Divide error"},
    {1, 5, "Debug exception"},
    {3, 5, "Breakpoint"},
    {4, 16, "Overflow"},
    {5, 16, "Bound range exceeded"},
    {6, 4, "Invalid opcode"},
    {7, 8, "Floating point unit not available"},
    {8, 7, "Double fault"},
    {9, 11, "Coprocessor segment overrun"},
    {10, 11, "Invalid TSS"},
    {11, 11, "Segment not present"},
    {12, 11, "Stack segment fault"},
    {13, 11, "General protection fault"},
    {14, 11, "Page fault"},
    {16, 7, "x87 floating point error"},
    {17, 7, "Alignment check"},
};

// A core's gdb numbers for the registers of Zephyr's Xtensa block (v4.4,
// arch/xtensa/core/coredump.c), which differ by the chip and the toolchain
// that made its gdb (scripts/coredump/gdbstubs/arch/xtensa.py): PC,
// EXCCAUSE, EXCVADDR, SAR, PS, SCOMPARE1, A0 (to A15 after it), LBEG (LEND
// and LCOUNT after it), WINDOWBASE and WINDOWSTART; -1 not dumped.
constexpr XtensaRegs kXtensas[] = {
    {1, 0, 111, 0, 77, 83, 33, 38, 39, 89, -1, 34, 35},             // sample_controller
    {2, 0, 105, 0, 143, 149, 68, 73, 76, 157, 65, 69, 70},          // ESP32
    {4, 0, 105, 0, 99, 115, 65, 70, -1, 155, -1, 66, 67},           // ESP32-S2
    {5, 0, 105, 0, 166, 172, 68, 73, 76, 212, 65, 69, 70},          // ESP32-S3
    {3, 1, 160, 0, 148, 154, 68, 74, 77, 158, 65, 70, 71},          // Intel ADSP, Zephyr's SDK
    {3, 2, 0, 32, 744, 750, 515, 742, 524, 256, 512, 584, 585},     // Intel ADSP, Cadence's xt-gdb
    {6, 0, 142, 0, 93, 99, 36, 42, 44, 105, 33, 38, 39},            // dc233c (QEMU's)
};

int xtensa_signal(u32 cause) {
    if (cause == 0) return 4;
    if (cause == 6 || (cause >= 32 && cause <= 39)) return 8;
    if (cause == 63) return 6;
    if (cause == 2 || cause == 5 || cause == 9 || cause == 12 || cause == 13) return 7;
    return 11;
}

bool xtensa_block(std::string_view data, DumpImage& d, DumpThread& t, std::string* why) {
    Reader r{data};
    const u8 soc = static_cast<u8>(r.get(1));
    const u32 version = static_cast<u32>(r.get(2));
    const u8 toolchain = version >= 2 ? static_cast<u8>(r.get(1)) : 1;
    const XtensaRegs* row = xtensa_regs(soc, toolchain);
    if (!row) {
        *why = "its Xtensa core (number " + std::to_string(soc) + ") is not one blit knows the registers of";
        return false;
    }
    d.machine.count = row->g;
    d.machine.pc = static_cast<u32>(row->pc);
    d.machine.sp = static_cast<u32>(row->a0 + 1);
    auto put = [&](int number) {
        if (number < 0) return;
        const u64 v = r.get(4);
        if (r.ok) t.regs[static_cast<u32>(number)] = v;
    };
    for (const int n : {row->pc, row->exccause, row->excvaddr, row->sar, row->ps, row->scompare1}) put(n);
    for (int i = 0; i < 16; ++i) put(row->a0 + i);
    for (int i = 0; i < 3; ++i) put(row->lbeg < 0 ? -1 : row->lbeg + i);
    // Its registers were spilled for the dump: one window, at the start.
    t.regs[static_cast<u32>(row->windowbase)] = 0;
    t.regs[static_cast<u32>(row->windowstart)] = 1;
    if (const auto c = t.regs.find(static_cast<u32>(row->exccause)); c != t.regs.end()) d.signal = xtensa_signal(static_cast<u32>(c->second));
    return true;
}

// The registers of the block 'A', by gdb's numbers in the block's order (~0u: skipped).
constexpr u32 kSkip = ~0u;
constexpr u32 kCmBlock[] = {0, 1, 2, 3, 12, 14, 15, 16, 13, 4, 5, 6, 7, 8, 9, 10, 11};
constexpr u32 kRvShortBlock[] = {1, 4, 5, 6, 7, 10, 11, 12, 13, 14, 15, 16, 17, 28, 29, 30, 31, 32};
constexpr u32 kArm64Block[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 30, 31, 32};
constexpr u32 kX86Block[] = {kSkip, kSkip, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
constexpr u32 kX86_64Block[] = {kSkip, kSkip, 0, 2, 3, 4, 5, 7, 8, 9, 10, 11, 16, 17, 18, 19, 6, 1, 12, 13, 14, 15};

// What of the block the thread reader needs later.
struct ZephyrArch {
    u8 target = 0;
    u64 callee_offset = kNone;  // k_thread's callee_saved, where the block says it (Cortex-M's v3)
};

template <size_t N>
void block_regs(Reader& r, const u32 (&order)[N], u32 word, DumpThread& t) {
    for (const u32 n : order) {
        const u64 v = r.get(word);
        if (!r.ok) return;
        if (n != kSkip) t.regs[n] = v;
    }
}

// The word RISC-V's block of v3 and v4 is made of: x0 to x31 and pc.
void riscv_block(Reader& r, u32 version, u32 word, DumpThread& t) {
    if (version <= 2) return block_regs(r, kRvShortBlock, word, t);
    // (RV32E has x0 to x15 alone.)
    const u32 n = r.s.size() < 33ull * word ? 16 : 32;
    for (u32 i = 0; i < n; ++i) {
        const u64 v = r.get(word);
        if (r.ok) t.regs[i] = v;
    }
    const u64 pc = r.get(word);
    if (r.ok) t.regs[32] = pc;
}

bool arch_block(u8 target, u32 version, u32 word, std::string_view data, DumpImage& d, DumpThread& t, ZephyrArch& a, std::string* why) {
    Reader r{data};
    switch (target) {
        case 1:
        case 2: {
            if (data.size() < 2ull * word) break;
            Reader v{data};
            const u32 number = static_cast<u32>(v.get(word));
            for (const Vector& x : kX86Vectors)
                if (x.number == number) d.signal = x.signal, d.detail = std::string(x.name);
            if (target == 1) block_regs(r, kX86Block, 4, t);
            else block_regs(r, kX86_64Block, 8, t);
            break;
        }
        case 3: {
            block_regs(r, kCmBlock, 4, t);
            if (version >= 3 && r.ok) {
                const bool valid = (r.get(4) & 0xff) != 0;
                const u64 at = r.get(4);
                if (r.ok) a.callee_offset = at;
                if (!valid)
                    for (u32 i = 4; i <= 11; ++i) t.regs.erase(i);
            }
            break;
        }
        case 4: riscv_block(r, version, word, t); break;
        case 5: return xtensa_block(data, d, t, why);
        case 6: block_regs(r, kArm64Block, 8, t); break;
        default: break;
    }
    return true;
}

// The kernel's threads, from the offsets the ELF keeps for debuggers
// (subsys/debug/thread_info.c, CONFIG_DEBUG_THREAD_INFO), and each one's
// registers as the switch away from it left them.
struct ThreadOffsets {
    std::vector<u64> at;
    u64 operator[](size_t i) const { return i < at.size() && at[i] != 0xffffffffull ? at[i] : kNone; }
};

const ElfSymbol* symbol(const Elf& elf, std::string_view name) {
    for (const ElfSymbol& s : elf.symbols())
        if (s.name == name) return &s;
    return nullptr;
}

ThreadOffsets thread_offsets(const Elf& elf) {
    ThreadOffsets o;
    const ElfSymbol* s = symbol(elf, "_kernel_thread_info_offsets");
    if (!s || s->shndx >= elf.sections().size()) return o;
    const ElfSection& sec = elf.sections()[s->shndx];
    const std::string_view data = elf.data(sec);
    if (s->value < sec.addr || s->value - sec.addr >= data.size()) return o;
    const u32 word = elf.address_size();
    const u64 n = std::min<u64>(s->size / word, 64);
    Reader r{data.substr(static_cast<size_t>(s->value - sec.addr))};
    for (u64 i = 0; i < n; ++i) {
        u64 v = r.get(word);
        if (!r.ok) break;
        if (word == 8 && v == ~0ull) v = 0xffffffffull;
        o.at.push_back(v);
    }
    return o;
}

std::string thread_state(u32 bits, bool current) {
    if (current) return "running";
    constexpr std::pair<u32, std::string_view> kBits[] = {{0x08, "dead"}, {0x20, "aborting"}, {0x10, "suspended"}, {0x02, "pending"}, {0x04, "sleeping"}, {0x80, "ready"}};
    for (const auto& [bit, name] : kBits)
        if (bits & bit) return std::string(name);
    return "ready";
}

// The registers a thread not running has, `sp_at` the address of what the
// kernel keeps its stack pointer in.
void switched_regs(const DumpImage& d, const Elf& elf, const ZephyrArch& a, const ThreadOffsets& o, u64 thread, u64 sp_at, DumpThread& t) {
    const u32 w = d.machine.word;
    u64 sp = 0;
    auto reg = [&](u32 number, u64 addr) {
        if (u64 v = 0; d.word(addr, w, &v)) t.regs[number] = v;
    };
    if (a.target == 3) {  // the frame the core stacked, r4 to r11 in the thread
        if (!d.word(sp_at, 4, &sp)) return;
        constexpr u32 kFrame[] = {0, 1, 2, 3, 12, 14, 15, 16};
        for (u32 i = 0; i < 8; ++i) reg(kFrame[i], sp + 4ull * i);
        u64 exc = 0xff, after = 32;
        // (EXC_RETURN's bit 4 clear: the FPU's S0 to S15 and FPSCR are there too.)
        if (o[13] != kNone && d.word(thread + o[13], 1, &exc) && !(exc & 0x10)) after += 72;
        // (xPSR's bit 9: a word was left out to align the stack.)
        if (const auto x = t.regs.find(16); x != t.regs.end() && (x->second & 0x200)) after += 4;
        t.regs[13] = sp + after;
        // callee_saved: v1 to v8 and psp, whose own offset the ELF gives.
        const u64 callee = a.callee_offset != kNone ? thread + a.callee_offset : sp_at - 32;
        for (u32 i = 0; i < 8; ++i) reg(4 + i, callee + 4ull * i);
    } else if (a.target == 4) {  // sp, ra, s0 to s11
        if (!d.word(sp_at, w, &sp)) return;
        t.regs[2] = sp;
        reg(1, sp_at + w);
        reg(8, sp_at + 2ull * w);
        reg(9, sp_at + 3ull * w);
        // (RV32E, by the ELF's flags: s0 and s1 alone.)
        const std::string_view b = elf.bytes();
        const size_t flags = elf.wide() ? 48 : 36;
        const bool rve = b.size() > flags && (static_cast<unsigned char>(b[flags]) & 0x8);
        for (u32 i = 0; !rve && i < 10; ++i) reg(18 + i, sp_at + static_cast<u64>(4 + i) * w);
        if (const auto ra = t.regs.find(1); ra != t.regs.end()) t.regs[32] = ra->second;
    } else if (a.target == 6) {  // x19 to x29, sp_el0, sp_elx (what sp_at is), lr
        if (!d.word(sp_at, 8, &sp)) return;
        for (u32 i = 0; i < 11; ++i) reg(19 + i, sp_at - 96 + 8ull * i);
        reg(30, sp_at + 8);
        t.regs[31] = sp;
        if (const auto lr = t.regs.find(30); lr != t.regs.end()) t.regs[32] = lr->second;
    } else if (a.target == 2) {  // rsp, rbx, rbp, r12 to r15, rip, rflags
        constexpr u32 kSaved[] = {7, 1, 6, 12, 13, 14, 15, 16, 17};
        for (u32 i = 0; i < 9; ++i) reg(kSaved[i], sp_at + 8ull * i);
    } else if (a.target == 1) {  // on its stack: the return value, ebp, ebx, esi, edi, eip
        if (!d.word(sp_at, 4, &sp)) return;
        constexpr u32 kPushed[] = {5, 3, 6, 7, 8};
        for (u32 i = 0; i < 5; ++i) reg(kPushed[i], sp + 4ull * (i + 1));
        t.regs[4] = sp + 24;
    }
}

void zephyr_threads(DumpImage& d, const Elf& elf, const ZephyrArch& a) {
    const ThreadOffsets o = thread_offsets(elf);
    const ElfSymbol* kernel = symbol(elf, "_kernel");
    if (!kernel || o.at.size() < 9 || o[1] == kNone || o[2] == kNone || o[4] == kNone) return;
    const u32 w = elf.address_size();
    u64 current = 0, at = 0;
    if (!d.word(kernel->value + o[1], w, &current)) return;
    d.word(kernel->value + o[2], w, &at);
    auto fill = [&](DumpThread& t) {
        const u64 k = t.id;
        u64 v = 0;
        if (o[9] != kNone) {
            std::string name = d.read(k + o[9], 32);
            name.resize(std::min(name.size(), name.find('\0')));
            if (std::ranges::all_of(name, [](char c) { return static_cast<unsigned char>(c) >= 32; })) t.name = std::move(name);
        }
        if (o[5] != kNone && d.word(k + o[5], 1, &v)) t.state = thread_state(static_cast<u32>(v), t.current);
        if (o[7] != kNone && d.word(k + o[7], 1, &v)) t.priority = static_cast<signed char>(v);
    };
    d.threads.front().id = current;
    if (current) fill(d.threads.front());
    constexpr size_t kMost = 1024;
    std::vector<u64> seen;
    while (at && seen.size() < kMost && std::ranges::find(seen, at) == seen.end()) {
        seen.push_back(at);
        if (at != current) {
            DumpThread t;
            t.id = at;
            fill(t);
            if (o[8] != kNone) switched_regs(d, elf, a, o, at, at + o[8], t);
            d.threads.push_back(std::move(t));
        }
        if (!d.word(at + o[4], w, &at)) {
            d.cut = true;
            break;
        }
    }
}

// The reason in a dump's header: the kernel's own (include/zephyr/fatal_types.h),
// and from 16 on the processor's (Arm's: include/zephyr/arch/arm/arch.h).
std::string_view zephyr_reason(u32 r, u32 target) {
    constexpr std::string_view kReasons[] = {"CPU exception", "Interrupt nobody handles", "Stack overflow", "Kernel oops", "Kernel panic"};
    constexpr std::string_view kArm[] = {
        "Memory access not allowed", "Memory fault as an exception was entered", "Memory fault as an exception returned", "Data access not allowed", "Instruction access not allowed", "Memory fault as the FPU's state was saved",
        "Bus fault", "Bus fault as an exception was entered", "Bus fault as an exception returned", "Precise data bus fault", "Imprecise data bus fault", "Instruction bus fault", "Bus fault as the FPU's state was saved",
        "Usage fault", "Division by zero", "Unaligned access", "Stack overflow", "No coprocessor", "Illegal exception return", "Illegal use of the EPSR", "Undefined instruction",
        "Secure fault", "Invalid secure entry point", "Invalid integrity signature", "Invalid secure exception return", "Secure attribution violation", "Invalid secure transition", "Secure fault as the FPU's state was saved", "Secure fault in the FPU's saved state",
    };
    if (r < std::size(kReasons)) return kReasons[r];
    constexpr u32 kCpu = 16;
    if (target == 3 && r >= kCpu && r - kCpu < std::size(kArm)) return kArm[r - kCpu];
    return "Fatal error";
}

std::shared_ptr<DumpImage> zephyr_binary(std::string_view bytes, const Elf* elf, std::string* why) {
    Reader r{bytes};
    r.take(2);  // "ZE"
    const u32 version = static_cast<u32>(r.get(2)), target = static_cast<u32>(r.get(2)), bits = static_cast<u32>(r.get(1));
    r.get(1);  // flags: an error while it was written, said by the log too
    const u32 reason = static_cast<u32>(r.get(4));
    if (!r.ok) {
        *why = "it ends in its header";
        return nullptr;
    }
    if (version == 0 || version > 2) {
        *why = "it is version " + std::to_string(version) + " of Zephyr's format, and blit reads 1 and 2";
        return nullptr;
    }
    if (bits != 5 && bits != 6) {
        *why = "its header says no size of a pointer blit knows";
        return nullptr;
    }
    const u32 word = 1u << (bits - 3);
    auto d = std::make_shared<DumpImage>();
    d->format = "Zephyr";
    d->reason = std::string(zephyr_reason(reason, target));
    constexpr u8 kRows[] = {kX86, kX86_64, kCortexM, kRiscV32, kXtensa, kArm64};
    if (target == 0 || target > std::size(kRows)) {
        *why = "its processor (number " + std::to_string(target) + " of Zephyr's) is not one blit reads the dumps of";
        return nullptr;
    }
    u8 row = kRows[target - 1];
    if (row == kRiscV32 && word == 8) row = kRiscV64;
    d->machine = dump_machines()[row];
    DumpThread t;
    t.current = true;
    t.state = "running";
    ZephyrArch a;
    a.target = static_cast<u8>(target);
    std::string kernel;  // ('T': _kernel's bytes, put where the ELF says it is)
    bool regs = false;
    while (r.ok && !r.s.empty()) {
        const char id = r.s.front();
        r.take(1);
        const u32 v = static_cast<u32>(r.get(2));
        if (id == 'A' || id == 'T') {
            const u64 n = r.get(2);
            const std::string_view data = r.take(n);
            if (id == 'T') kernel = std::string(data);
            else if (!arch_block(a.target, v, word, data, *d, t, a, why)) return nullptr;
            else regs = true;
        } else if (id == 'M') {
            const u64 start = r.get(word), end = r.get(word);
            if (!r.ok) break;
            if (end < start) {
                d->cut = true;
                break;
            }
            d->memory.push_back({start, std::string(r.take(end - start))});
        } else {
            // (An erased flash's bytes, or zeros, follow a dump read raw;
            // anything else is a dump whose log lost a line.)
            if (id != '\xff' && id != '\0') d->cut = true;
            break;
        }
    }
    if (!r.ok) d->cut = true;
    if (!regs || !t.regs.contains(d->machine.pc)) {
        *why = "it ends before the processor's registers";
        return nullptr;
    }
    if (elf && !kernel.empty())
        if (const ElfSymbol* k = symbol(*elf, "_kernel")) d->memory.push_back({k->value, std::move(kernel)});
    std::ranges::stable_sort(d->memory, {}, &DumpImage::Block::addr);
    d->threads.push_back(std::move(t));
    if (elf) zephyr_threads(*d, *elf, a);
    return d;
}

bool is_zephyr_binary(std::string_view b) { return b.size() >= 12 && b.starts_with("ZE") && b[3] == 0 && b[2] >= 1 && b[2] <= 8 && b[5] == 0; }

// As the flash backend saves it: its header ('C', 'D', version, size,
// flags, checksum, error; packed), as many bytes on as the flash is written
// at a time, then the dump.
bool is_zephyr_flash(std::string_view b) {
    ZephyrFlashHeader h;
    return zephyr_flash_header(b, &h);
}
std::shared_ptr<DumpImage> zephyr_flash(std::string_view bytes, const Elf* elf, std::string* why) {
    ZephyrFlashHeader h;
    if (!zephyr_flash_header(bytes, &h)) return *why = "it is not what Zephyr's flash backend writes", nullptr;
    if (!h.why.empty()) return *why = h.why, nullptr;
    bytes.remove_prefix(h.at);
    const bool whole = bytes.size() >= h.size;
    if (whole) {
        bytes = bytes.substr(0, static_cast<size_t>(h.size));
        u16 sum = 0;
        for (const char c : bytes) sum = static_cast<u16>(sum + static_cast<unsigned char>(c));
        if (sum != h.sum) return *why = "its checksum is not its bytes': the flash was written over, or the dump was not written whole", nullptr;
    }
    const std::shared_ptr<DumpImage> d = zephyr_binary(bytes, elf, why);
    if (d && !whole) d->cut = true;
    return d;
}

constexpr std::string_view kPrefix = "#CD:";
bool is_zephyr_log(std::string_view b) { return b.find("#CD:BEGIN#") != std::string_view::npos; }

// A line of the log that tells of a crash: an error's, or an assertion's.
bool tells(std::string_view line) {
    return line.find("<err>") != std::string_view::npos || line.starts_with("E: ") || line.starts_with("ASSERTION FAIL") || line.starts_with("***") || line.starts_with(">>>") || line.starts_with("\t");
}

// What the processor said, of the fault handler's own lines.
void log_detail(DumpImage& d) {
    std::string what;
    for (size_t i = 0; i < d.log.size(); ++i) {
        const std::string_view l = trimmed(d.log[i]);
        if (l.starts_with("mcause:")) {  // RISC-V: "mcause: 5, Load access fault"
            if (const size_t c = l.find(", "); c != std::string_view::npos) what = std::string(l.substr(c + 2));
        } else if (l.starts_with("***** ")) {  // Arm: "***** MPU FAULT *****", then "Data Access Violation"
            what = std::string(str_trim(l, "* "));
            if (i + 1 < d.log.size() && d.log[i + 1].starts_with("  ") && !trimmed(d.log[i + 1]).starts_with("r0")) what += ": " + std::string(trimmed(d.log[i + 1]));
        } else if (const size_t x = l.find("EXCCAUSE "); x != std::string_view::npos) {  // Xtensa: "** CPU 0 EXCCAUSE 28 (load prohibited)"
            const size_t o = l.find('(', x), e = l.find(')', x);
            if (o != std::string_view::npos && e != std::string_view::npos && o < e) what = std::string(l.substr(o + 1, e - o - 1));
        } else if (l.starts_with("ASSERTION FAIL")) {
            what = "Assertion failed" + std::string(l.substr(14));
        }
    }
    if (!what.empty()) d.detail = what;
}

std::shared_ptr<DumpImage> zephyr_log(std::string_view text, const Elf* elf, std::string* why) {
    std::string bytes, whole;            // the one being read; the last whole one
    std::vector<std::string> told, log;  // the lines before it; the one kept's
    bool open = false, any_whole = false, failed = false;
    std::string last;
    std::vector<std::string> last_log;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        std::string_view line = text.substr(0, nl);
        text.remove_prefix(nl == std::string_view::npos ? text.size() : nl + 1);
        const size_t at = line.find(kPrefix);
        if (at == std::string_view::npos) {
            if (open) continue;  // (another thread's line in the middle of it)
            const std::string clean = strip_ansi(line);
            const std::string_view l = trimmed(clean).empty() ? std::string_view{} : std::string_view(clean);
            if (tells(l)) {
                if (told.size() < 64) told.emplace_back(dump_log_text(l));
            } else if (!l.empty() && l.find(" messages dropped ---") == std::string_view::npos) {
                told.clear();
            }
            continue;
        }
        line.remove_prefix(at + kPrefix.size());
        if (line.starts_with("BEGIN#")) {
            open = true;
            bytes.clear();
            log = std::exchange(told, {});
        } else if (line.starts_with("END#")) {
            if (!open) continue;
            open = false;
            whole = bytes;
            any_whole = true;
            last = bytes, last_log = log;
        } else if (line.starts_with("ERROR")) {
            failed = true;
        } else if (open) {
            auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
            for (size_t i = 0; i + 1 < line.size(); i += 2) {
                const int h = digit(line[i]), l = digit(line[i + 1]);
                if (h < 0 || l < 0) break;
                bytes += static_cast<char>(h << 4 | l);
            }
        }
    }
    const bool cut = !any_whole;
    if (cut) last = bytes, last_log = log;
    if (last.empty()) {
        *why = failed ? "the board said it could not make the dump (#CD:ERROR CANNOT DUMP#)" : "there is nothing in it after #CD:BEGIN#";
        return nullptr;
    }
    if (!is_zephyr_binary(last)) {
        *why = "what follows #CD:BEGIN# is not a dump of Zephyr's";
        return nullptr;
    }
    const std::shared_ptr<DumpImage> d = zephyr_binary(last, elf, why);
    if (!d) return nullptr;
    d->cut = d->cut || cut;
    d->log = std::move(last_log);
    log_detail(*d);
    // "Current thread: 0x20000120 (main)": its name, where the ELF gives none.
    for (const std::string& l : d->log)
        if (l.starts_with("Current thread: ") && d->threads.front().name.empty()) {
            const size_t o = l.find('('), e = l.rfind(')');
            if (o != std::string::npos && e != std::string::npos && o < e && l.substr(o + 1, e - o - 1) != "unknown") d->threads.front().name = l.substr(o + 1, e - o - 1);
        }
    return d;
}

}  // namespace

bool zephyr_flash_header(std::string_view b, ZephyrFlashHeader* h) {
    if (b.size() < 32 || !b.starts_with(std::string_view("CD\x01\0", 4))) return false;
    // (Its size is a size_t: what follows it says whether the chip is one of 64 bits.)
    for (const u32 word : {4u, 8u}) {
        Reader r{b.substr(4)};
        const u64 size = r.get(word);
        r.get(2);  // flags: none yet
        const u16 sum = static_cast<u16>(r.get(2));
        const i64 error = static_cast<i32>(static_cast<u32>(r.get(4)));
        const u32 packed = 12 + word;
        u32 at = 0;
        for (u32 write = 1; write <= 512 && !at; write *= 2)
            if (const u32 a = (packed + write - 1) / write * write; a < b.size() && is_zephyr_binary(b.substr(a))) at = a;
        if (!at || (word == 4 && at >= 20 && at < 32 && size == 0)) continue;
        if (word == 8 && size > 1ull << 32) continue;
        h->at = at, h->size = size, h->sum = sum;
        if (error) h->why = "the board met an error as it wrote it (" + std::to_string(error) + "), and it is not whole";
        else if (size < 12) h->why = "its header says it is empty";
        return true;
    }
    h->why = "its header is not followed by a dump of Zephyr's";
    return true;
}

const XtensaRegs* xtensa_regs(u8 soc, u8 toolchain) {
    const XtensaRegs* row = nullptr;
    for (const XtensaRegs& x : kXtensas)
        if (x.soc == soc && (x.toolchain == 0 || toolchain == 0 || x.toolchain == toolchain)) row = &x;
    return row;
}

const std::vector<DumpMachine>& dump_machines() {
    // (gdb's numbers: arm-m-profile's r0 to r15 and xPSR, riscv's x0 to x31
    // and pc, aarch64's x0 to x30, sp, pc and cpsr, i386's and amd64's own
    // order; Xtensa's are its core's, kXtensas.)
    static const std::vector<DumpMachine> k = {
        {"Cortex-M", 40, 4, 17, 15, 13, ~0u},  {"RISC-V", 243, 4, 33, 32, 2, ~0u}, {"RISC-V 64", 243, 8, 33, 32, 2, ~0u}, {"Arm 64", 183, 8, 34, 32, 31, 33},
        {"x86", 3, 4, 16, 8, 4, ~0u},          {"x86-64", 62, 8, 24, 16, 7, 17},   {"Xtensa", 94, 4, 0, 0, 0, ~0u},
    };
    return k;
}

const std::vector<DumpFormat>& dump_formats() {
    static const std::vector<DumpFormat> k = {
        {"Zephyr", is_zephyr_binary, zephyr_binary, {}, {}},
        {"Zephyr's flash", is_zephyr_flash, zephyr_flash, {}, {}},
        {"ESP-IDF", is_esp_dump, esp_dump_read, {}, {}},
        {"Zephyr's log", is_zephyr_log, zephyr_log, "#CD:BEGIN#", "#CD:END#"},
        {"ESP-IDF's log", is_esp_dump_log, esp_dump_read_log, "= CORE DUMP START =", "= CORE DUMP END ="},
    };
    return k;
}

const DumpFormat* dump_format_of(std::string_view bytes) {
    for (const DumpFormat& f : dump_formats())
        if (f.is(bytes)) return &f;
    return nullptr;
}

std::shared_ptr<DumpImage> dump_read(std::string_view bytes, const Elf* elf, std::string* why) {
    const DumpFormat* f = dump_format_of(bytes);
    if (!f) {
        *why = "it is not a dump blit knows";
        return nullptr;
    }
    return f->read(bytes, elf, why);
}

std::string DumpImage::read(u64 addr, size_t n) const {
    std::string out;
    while (out.size() < n) {
        const u64 at = addr + out.size();
        // (Blocks may lie over one another: the first with the byte.)
        const Block* b = nullptr;
        for (const Block& x : memory) {
            if (x.addr > at) break;
            if (at - x.addr < x.bytes.size()) {
                b = &x;
                break;
            }
        }
        if (!b) break;
        out += b->bytes.substr(static_cast<size_t>(at - b->addr), n - out.size());
    }
    return out;
}

bool DumpImage::word(u64 addr, u32 bytes, u64* v) const {
    const std::string s = read(addr, bytes);
    if (s.size() < bytes) return false;
    Reader r{s};
    *v = r.get(bytes);
    return true;
}

u64 DumpImage::pc() const {
    if (threads.empty()) return 0;
    const auto it = threads.front().regs.find(machine.pc);
    return it == threads.front().regs.end() ? 0 : it->second;
}

std::string_view dump_log_text(std::string_view line) {
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    if (line.starts_with("E: ")) return line.substr(3);
    const size_t at = line.find("<err> ");
    if (at == std::string_view::npos) return line;
    line.remove_prefix(at + 6);
    const size_t colon = line.find(": ");
    return colon == std::string_view::npos ? line : line.substr(colon + 2);
}

std::string dump_mismatch(const DumpImage& d, const Elf& elf) {
    if (elf.machine() != d.machine.elf || (d.machine.elf != 94 && elf.address_size() != d.machine.word))
        return "the dump is of a program for " + std::string(d.machine.name) + ", and the ELF is one for " + elf.machine_name() + (elf.wide() ? " (64-bit)" : "");
    if (!d.elf_sha256.empty()) {
        const std::string own = sha256_hex(elf.bytes()).substr(0, d.elf_sha256.size());
        return own == d.elf_sha256 ? std::string() : "it was made by another build: its ELF's SHA-256 begins " + d.elf_sha256.substr(0, 16) + ", and this one's " + own.substr(0, 16);
    }
    // Where it stopped is code of the program's, unless it jumped out of it:
    // then its caller is. Neither: another build's.
    auto code = [&](u64 a) { return a && elf.function_at(d.machine.elf == 40 ? a & ~1ull : a) != nullptr; };
    if (code(d.pc())) return {};
    const u32 lr = d.machine.elf == 40 ? 14 : d.machine.elf == 243 ? 1 : d.machine.elf == 183 ? 30 : ~0u;
    if (lr == ~0u) return {};
    const auto it = d.threads.front().regs.find(lr);
    if (it != d.threads.front().regs.end() && code(it->second)) return {};
    return "the dump stopped at " + hex_u64(d.pc()) + ", which is no code of this ELF: it is another build's";
}

std::string dump_thread_words(const DumpThread& t) {
    std::string s = t.state;
    if (t.id && t.priority != DumpThread::kNoPriority) s += (s.empty() ? "" : ", ") + ("priority " + std::to_string(t.priority));
    return s;
}

std::vector<u64> dump_addresses(const DumpImage& d) {
    std::vector<u64> out;
    if (d.fault) out.push_back(d.fault);
    for (const DumpThread& t : d.threads)
        if (const auto it = t.regs.find(d.machine.pc); it != t.regs.end()) out.push_back(it->second);
    return out;
}

FaultReport dump_report(const DumpImage& d, const std::map<u64, SourceFrame>& where) {
    FaultReport r;
    r.fault = true;
    r.pc = d.fault ? d.fault : d.pc();
    auto place = [&](u64 a) {
        const auto it = where.find(a);
        if (it == where.end() || it->second.function.empty()) return hex_u64(a);
        std::string s = it->second.function;
        if (!it->second.path.empty()) s += " (" + std::string(path_base(it->second.path)) + (it->second.line ? ":" + std::to_string(it->second.line) : std::string()) + ")";
        return s;
    };
    const std::string what = d.detail.empty() ? d.reason : d.detail;
    const DumpThread& now = d.threads.front();
    r.title = "Crash dump: " + what;
    r.line = what + " in " + place(r.pc);
    // (The processor's own words say more than the kernel's for the same: "CPU exception".)
    r.cause = what + " in " + place(r.pc) + (now.name.empty() ? std::string() : ", in the thread " + now.name) + ".";
    auto line = [&](std::string text, u8 style = 0, u64 addr = 0) { r.lines.push_back({std::move(text), style, addr}); };
    line(r.cause, 2, r.pc);
    if (d.cut) line("The dump ends before its end: what it does not hold is shown as unavailable.", 4);
    line("");
    line(d.format + "'s dump of a program for " + std::string(d.machine.name) + (d.chip.empty() ? std::string() : " (" + d.chip + ")"), 4);
    line("PC  " + hex_u64(d.pc()) + "  " + place(d.pc()), 0, d.pc());
    if (!d.log.empty()) {
        line("");
        line("What the log said", 3);
        for (const std::string& l : d.log) line(l);
    }
    if (d.threads.size() > 1) {
        line("");
        line("Threads", 3);
        for (const DumpThread& t : d.threads) {
            const auto it = t.regs.find(d.machine.pc);
            const u64 pc = it == t.regs.end() ? 0 : it->second;
            const std::string words = dump_thread_words(t);
            line((t.name.empty() ? hex_u64(t.id) : t.name) + (words.empty() ? "" : "  " + words) + (pc ? "  " + place(pc) : std::string()), 0, pc);
        }
    }
    return r;
}

}  // namespace blit

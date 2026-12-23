#include "dumpesp.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <utility>

#include "dumpimage.hpp"
#include "sha256.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u32 kCrc = 4, kSha = 32;

// The header's versions (src/core_dump_types.h's COREDUMP_VERSION_*, and
// what esp-coredump reads): its bytes, and the checksum after the dump.
struct Version {
    u16 number;
    u8 header, check;
    bool elf;
};
constexpr Version kVersions[] = {
    {0x0001, 16, kCrc, false}, {0x0002, 20, kCrc, false}, {0x0003, 24, kCrc, false},                            // (tasks, their TCBs and stacks)
    {0x0100, 20, kCrc, true},  {0x0101, 20, kSha, true},  {0x0102, 24, kCrc, true}, {0x0103, 24, kSha, true},  // v4.1 to v5
    {0x0104, 12, kSha, true},                                                                                  // v6
};

u32 u32_at(std::string_view b, size_t at) {
    if (at + 4 > b.size()) return 0;
    u32 v = 0;
    for (size_t i = 4; i-- > 0;) v = v << 8 | static_cast<unsigned char>(b[at + i]);
    return v;
}

u32 crc32(std::string_view b) {
    u32 c = ~0u;
    for (const char x : b) {
        c ^= static_cast<unsigned char>(x);
        for (int i = 0; i < 8; ++i) c = c >> 1 ^ (c & 1 ? 0xEDB88320u : 0u);
    }
    return ~c;
}

// What the panic handler's causes are, in words: Xtensa's (its ISA's table of
// exception causes) and, from 64 on, ESP-IDF's own (panic_arch.c's
// pseudo_reason); RISC-V's mcause.
struct Cause {
    u32 number;
    int signal;
    std::string_view words;
};
constexpr Cause kXtensaCauses[] = {
    {0, 4, "Illegal instruction"},
    {1, 5, "System call"},
    {2, 7, "Instruction fetch error"},
    {3, 7, "Load or store error"},
    {4, 5, "Level-1 interrupt"},
    {5, 7, "MOVSP with a caller's registers not in the register file"},
    {6, 8, "Integer divided by zero"},
    {8, 4, "Privileged instruction"},
    {9, 7, "Load or store of an unaligned address"},
    {12, 7, "Data error on an instruction fetch"},
    {13, 7, "Data error on a load or a store"},
    {14, 7, "Address error on an instruction fetch"},
    {15, 7, "Address error on a load or a store"},
    {16, 11, "Instruction TLB miss"},
    {17, 11, "Instruction TLB multiple hit"},
    {18, 11, "Instruction fetch not allowed at this privilege"},
    {20, 11, "Instruction fetch prohibited"},
    {24, 11, "Load or store TLB miss"},
    {25, 11, "Load or store TLB multiple hit"},
    {26, 11, "Load or store not allowed at this privilege"},
    {28, 11, "Load prohibited"},
    {29, 11, "Store prohibited"},
    {32, 8, "Coprocessor 0 used while it is off"},
    {64, 6, "Unknown exception"},
    {65, 5, "Unhandled debug exception"},
    {66, 7, "Double exception"},
    {67, 6, "Unhandled kernel exception"},
    {68, 8, "Coprocessor exception"},
    {69, 6, "Interrupt watchdog timeout on CPU 0"},
    {70, 6, "Interrupt watchdog timeout on CPU 1"},
    {71, 7, "Cached memory used while the cache was off"},
};
constexpr Cause kRiscvCauses[] = {
    {0, 7, "Instruction address misaligned"}, {1, 11, "Instruction access fault"}, {2, 4, "Illegal instruction"},   {3, 5, "Breakpoint"},          {4, 7, "Load address misaligned"},
    {5, 11, "Load access fault"},             {6, 7, "Store address misaligned"},  {7, 11, "Store access fault"},   {8, 5, "Call from user mode"}, {9, 5, "Call from supervisor mode"},
    {11, 5, "Call from machine mode"},        {12, 11, "Instruction page fault"},  {13, 11, "Load page fault"},     {15, 11, "Store page fault"},
};
template <size_t N>
const Cause* cause_of(const Cause (&table)[N], u32 number) {
    const auto it = std::ranges::find(table, number, &Cause::number);
    return it == std::end(table) ? nullptr : it;
}

constexpr u32 kNoCause = 0xFFFF;                // (a task that crashed no exception: abort's)
constexpr u32 kBadStack = 0x20000000, kBadStackEnd = 0x30000000, kBadPc = 0x70000000;  // what a task whose own stack is broken is given: a stack here (Xtensa), this PC (RISC-V)

struct Maker {
    DumpImage& d;
    const EspDumpChip& chip;
    const XtensaRegs* x = nullptr;

    // Xtensa's registers put by gdb's numbers: the window at the start.
    void xtensa(DumpThread& t, u32 pc, u32 ps, u32 lbeg, u32 lend, u32 lcount, u32 sar, const std::array<u32, 64>& ar, size_t known) const {
        auto put = [&](int number, u32 v) {
            if (number >= 0) t.regs[static_cast<u32>(number)] = v;
        };
        put(x->pc, pc), put(x->ps, ps), put(x->sar, sar);
        if (x->lbeg >= 0) put(x->lbeg, lbeg), put(x->lbeg + 1, lend), put(x->lbeg + 2, lcount);
        for (size_t i = 0; i < known; ++i) t.regs[1 + static_cast<u32>(i)] = ar[i];  // (ar0 is gdb's 1 on each of Espressif's)
        for (size_t i = 0; i < std::min<size_t>(known, 16); ++i) put(x->a0 + static_cast<int>(i), ar[i]);
        put(x->windowbase, 0), put(x->windowstart, 1);
    }
    // RISC-V's, as the exception frame and the core's note have them: pc, then x1 to x31.
    static void riscv(DumpThread& t, std::string_view regs) {
        t.regs[32] = u32_at(regs, 0);
        t.regs[0] = 0;
        for (u32 i = 1; i < 32; ++i) t.regs[i] = u32_at(regs, 4ull * i);
    }
    bool broken(const DumpThread& t) const {
        const auto sp = t.regs.find(d.machine.sp), pc = t.regs.find(d.machine.pc);
        if (!x) return pc != t.regs.end() && pc->second == kBadPc;
        return sp != t.regs.end() && sp->second >= kBadStack && sp->second < kBadStackEnd;
    }
    void add(DumpThread t) const {
        t.priority = DumpThread::kNoPriority;
        t.current = d.threads.empty();
        t.state = broken(t) ? "its stack is broken" : t.current ? "running" : "";
        d.threads.push_back(std::move(t));
    }
    // Why it stopped, as the exception's registers say it.
    void xtensa_cause(u32 cause, u32 address) const {
        DumpThread& t = d.threads.front();
        t.regs[static_cast<u32>(x->exccause)] = cause, t.regs[static_cast<u32>(x->excvaddr)] = address;
        if (cause == kNoCause) return;
        const Cause* c = cause_of(kXtensaCauses, cause);
        d.signal = c ? c->signal : 11;
        d.detail = c ? std::string(c->words) : "Exception " + std::to_string(cause);
        if (cause == 3 || cause == 9 || (cause >= 12 && cause <= 29)) d.detail += " (address " + hex_u64(address) + ")";
    }
    // RISC-V's core says only the general registers: the others follow the
    // same ones in the exception's frame, which its stack holds.
    void riscv_cause(std::string_view regs) const {
        const std::string_view head = regs.substr(0, 128);
        if (head.size() < 128) return;
        std::string_view found;
        for (const DumpImage::Block& b : d.memory)
            for (size_t at = b.bytes.find(head); at != std::string::npos; at = b.bytes.find(head, at + 4)) {
                const std::string_view csrs = std::string_view(b.bytes).substr(at + 128, 20);
                if (csrs.size() < 20) continue;
                if (!found.empty() && found != csrs) return;  // (two, of which neither can be told to be it)
                found = csrs;
            }
        if (found.empty()) return;
        const u32 cause = u32_at(found, 8), value = u32_at(found, 12);  // (mstatus, mtvec, mcause, mtval, mhartid)
        if (cause & 0x80000000u) {
            d.detail = "In interrupt " + std::to_string(cause & 0x7FFFFFFFu);
            return;
        }
        const Cause* c = cause_of(kRiscvCauses, cause);
        // (ESP-IDF's own from 24 on: a cache error, a watchdog: panic details say it.)
        if (!c) return;
        d.signal = c->signal;
        d.detail = std::string(c->words);
        if (cause != 2 && cause != 3 && cause != 11) d.detail += " (address " + hex_u64(value) + ")";
    }
};

// The tasks' names: where one is in a TCB, FreeRTOS_openocd_params says
// (esp_additions/freertos_tasks_c_additions.h: a table of bytes, or of words
// before v5, the name's offset the eighth).
void task_names(DumpImage& d, const Elf& elf) {
    const auto s = std::ranges::find(elf.symbols(), std::string_view("FreeRTOS_openocd_params"), &ElfSymbol::name);
    if (s == elf.symbols().end() || s->shndx >= elf.sections().size()) return;
    const ElfSection& sec = elf.sections()[s->shndx];
    const std::string_view data = elf.data(sec);
    if (s->value < sec.addr || s->value - sec.addr >= data.size()) return;
    const std::string_view table = data.substr(static_cast<size_t>(s->value - sec.addr), static_cast<size_t>(std::min<u64>(s->size, 256)));
    if (table.size() < 8) return;
    // (Its first is its size: in entries where they are bytes, in bytes where they are words.)
    const bool words = table.size() >= 32 && u32_at(table, 0) == table.size();
    const u32 at = words ? u32_at(table, 28) : static_cast<unsigned char>(table[7]);
    if (at < 8 || at > 1024) return;
    for (DumpThread& t : d.threads) {
        std::string name = d.read(t.id + at, 16);
        name.resize(std::min(name.size(), name.find('\0')));
        if (std::ranges::all_of(name, [](char c) { return static_cast<unsigned char>(c) >= 32; })) t.name = std::move(name);
    }
}

// The ELF core.
bool read_core(const Maker& m, std::string_view bytes, std::string* why) {
    const std::shared_ptr<const Elf> core = Elf::read(std::string(bytes), why);
    if (!core) return *why = "its ELF core is " + *why, false;
    DumpImage& d = m.d;
    if (core->machine() != d.machine.elf) return *why = "its core is one for " + core->machine_name() + ", which its chip, the " + std::string(m.chip.name) + ", is not", false;
    std::string panic;
    std::string_view extra, first;
    for (const ElfSegment& s : core->segments()) {
        constexpr u32 kLoad = 1, kNote = 4;
        if (s.type != kLoad && s.type != kNote) continue;
        if (s.offset > bytes.size() || s.filesz > bytes.size() - s.offset) d.cut = true;
        if (s.offset >= bytes.size()) continue;
        std::string_view data = bytes.substr(static_cast<size_t>(s.offset), static_cast<size_t>(s.filesz));
        if (s.type == kLoad) {
            if (!data.empty()) d.memory.push_back({s.vaddr, std::string(data)});
            continue;
        }
        while (data.size() >= 12) {
            const u64 namesz = u32_at(data, 0), descsz = u32_at(data, 4);
            const u32 type = u32_at(data, 8);
            const u64 at = 12 + ((namesz + 3) & ~u64{3}), end = at + ((descsz + 3) & ~u64{3});
            if (at + descsz > data.size()) {
                d.cut = true;
                break;
            }
            std::string_view name = data.substr(12, static_cast<size_t>(namesz));
            name = name.substr(0, std::min(name.size(), name.find('\0')));
            const std::string_view desc = data.substr(static_cast<size_t>(at), static_cast<size_t>(descsz));
            data.remove_prefix(static_cast<size_t>(std::min<u64>(end, data.size())));
            constexpr size_t kPid = 24, kRegs = 72;  // (elf_prstatus, of 32 bits)
            if (name == "CORE" && type == 1 && desc.size() >= kRegs + 128) {
                DumpThread t;
                t.id = u32_at(desc, kPid);
                const std::string_view regs = desc.substr(kRegs);
                if (m.x) {  // pc, ps, lbeg, lend, lcount, sar, windowstart, windowbase, 56 not used, ar0 to ar63
                    std::array<u32, 64> ar{};
                    const size_t have = regs.size() < 256 ? 0 : std::min<size_t>((regs.size() - 256) / 4, 64);
                    for (size_t i = 0; i < have; ++i) ar[i] = u32_at(regs, 256 + 4 * i);
                    m.xtensa(t, u32_at(regs, 0), u32_at(regs, 4), u32_at(regs, 8), u32_at(regs, 12), u32_at(regs, 16), u32_at(regs, 20), ar, have);
                } else {
                    Maker::riscv(t, regs);
                    if (d.threads.empty()) first = regs;
                }
                m.add(std::move(t));
            } else if (name == "ESP_CORE_DUMP_INFO" && desc.size() > 4) {  // the header's version, the app's ELF's SHA-256 in hex, as much as it keeps
                const std::string_view sha = desc.substr(4);
                for (const char c : sha) {
                    const bool digit = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
                    if (!digit) break;
                    d.elf_sha256 += static_cast<char>(c >= 'A' && c <= 'F' ? c + 32 : c);
                }
            } else if (name == "ESP_EXTRA_INFO" || name == "EXTRA_INFO") {
                extra = desc;
            } else if (name == "ESP_PANIC_DETAILS") {
                panic = std::string(desc.substr(0, std::min(desc.size(), desc.find('\0'))));
            }
        }
    }
    if (d.threads.empty()) return *why = "it holds no task's registers", false;
    std::ranges::stable_sort(d.memory, {}, &DumpImage::Block::addr);
    // The extra note: the task that crashed; on Xtensa then pairs of a
    // register's number and value, EXCCAUSE and EXCVADDR first; whether it was in an interrupt.
    if (m.x && extra.size() >= 20) m.xtensa_cause(u32_at(extra, 8), u32_at(extra, 16));
    if (!m.x) m.riscv_cause(first);
    if (extra.size() >= 8 && u32_at(extra, extra.size() - 4) == 1) d.reason += " in an interrupt";
    while (!panic.empty() && (panic.back() == '\n' || panic.back() == '\r' || panic.back() == ' ')) panic.pop_back();
    if (!panic.empty()) {
        // (Its first line is what happened: an assertion, abort()'s words, the watchdog's; all of it is shown.)
        const size_t nl = panic.find_first_of("\r\n");
        d.detail = panic.substr(0, nl);
        for (size_t p = 0; nl != std::string::npos && p < panic.size();) {
            const size_t e = std::min(panic.find('\n', p), panic.size());
            const std::string_view l = str_trim(std::string_view(panic).substr(p, e - p), " \t\r");
            if (!l.empty()) d.log.emplace_back(l);
            p = e + 1;
        }
        d.signal = 6;
        // ("abort() was called at PC 0x42009351 on core 0": that is where, and not the panic handler it ended in.)
        constexpr std::string_view kAt = "called at PC 0x";
        if (const size_t p = d.detail.find(kAt); p != std::string::npos)
            for (size_t k = p + kAt.size(); k < d.detail.size() && std::isxdigit(static_cast<unsigned char>(d.detail[k])); ++k) d.fault = d.fault << 4 | static_cast<u64>(d.detail[k] <= '9' ? d.detail[k] - '0' : (d.detail[k] | 32) - 'a' + 10);
    }
    return true;
}

// The older form: each task's TCB and stack, its registers at the stack's
// start as the switch away from it, or the exception, left them.
bool read_tasks(const Maker& m, const EspDumpHeader& h, std::string_view bytes, std::string* why) {
    DumpImage& d = m.d;
    auto take = [&](u64 n) {
        const std::string_view r = bytes.substr(0, static_cast<size_t>(std::min<u64>(n, bytes.size())));
        if (r.size() < n) d.cut = true;
        bytes.remove_prefix(r.size());
        return r;
    };
    std::string_view first;
    for (u32 i = 0; i < h.tasks && !bytes.empty(); ++i) {
        const std::string_view head = take(12);
        if (head.size() < 12) break;
        const u32 tcb = u32_at(head, 0), top = u32_at(head, 4), end = u32_at(head, 8);
        const std::string_view control = take((h.tcb + 3ull) & ~u64{3});
        const std::string_view stack = take((static_cast<u64>(end > top ? end - top : top - end) + 3) & ~u64{3});
        if (!control.empty()) d.memory.push_back({tcb, std::string(control)});
        if (!stack.empty()) d.memory.push_back({std::min(top, end), std::string(stack)});
        DumpThread t;
        t.id = tcb;
        u32 cause = kNoCause, address = 0;
        if (m.x) {
            if (stack.size() < 32) break;
            std::array<u32, 64> ar{};
            const bool whole = u32_at(stack, 0) != 0;  // (an interrupt's or exception's frame; else one the task itself left, of a0 to a3)
            if (whole && stack.size() < 100) break;
            const size_t n = whole ? 16 : 4;
            for (size_t k = 0; k < n; ++k) ar[k] = u32_at(stack, (whole ? 12 : 16) + 4 * k);
            u32 ps = u32_at(stack, 8);
            if (ps & 1u << 5) ps &= ~(1u << 4);  // (EXCM, which has gdb take the frame for one with no window)
            const bool loops = whole && m.chip.loops;
            m.xtensa(t, u32_at(stack, 4), ps, loops ? u32_at(stack, 88) : 0, loops ? u32_at(stack, 92) : 0, loops ? u32_at(stack, 96) : 0, whole ? u32_at(stack, 76) : 0, ar, n);
            if (whole) cause = u32_at(stack, 80), address = u32_at(stack, 84);
        } else {
            if (stack.size() < 128) break;
            Maker::riscv(t, stack);
            if (d.threads.empty()) first = stack;
        }
        const bool crashed = d.threads.empty();
        m.add(std::move(t));
        if (crashed && m.x) m.xtensa_cause(cause, address);
    }
    if (d.threads.empty()) return *why = "it ends before a task's registers", false;
    for (u32 i = 0; i < h.segments && !bytes.empty(); ++i) {
        const std::string_view head = take(8);
        if (head.size() < 8) break;
        if (const std::string_view data = take(u32_at(head, 4)); !data.empty()) d.memory.push_back({u32_at(head, 0), std::string(data)});
    }
    std::ranges::stable_sort(d.memory, {}, &DumpImage::Block::addr);
    if (!m.x) m.riscv_cause(first);
    return true;
}

constexpr std::string_view kLogBegins = "= CORE DUMP START =", kLogEnds = "= CORE DUMP END =";

}  // namespace

const std::vector<EspDumpChip>& esp_dump_chips() {
    // (esp_chip_id_t: components/bootloader_support/include/esp_app_format.h)
    static const std::vector<EspDumpChip> k = {
        {0, "esp32", 2, true}, {2, "esp32s2", 4, false}, {9, "esp32s3", 5, true}, {5, "esp32c3"},   {12, "esp32c2"},  {13, "esp32c6"},  {16, "esp32h2"},
        {18, "esp32p4"},       {20, "esp32c61"},         {23, "esp32c5"},         {25, "esp32h21"}, {28, "esp32h4"}, {32, "esp32s31"},
    };
    return k;
}

bool esp_dump_header(std::string_view b, EspDumpHeader* h) {
    if (b.size() < 16) return false;
    const u32 size = u32_at(b, 0), version = u32_at(b, 4);
    const auto v = std::ranges::find(kVersions, static_cast<u16>(version & 0xFFFF), &Version::number);
    // (Its size is a whole number of the words it is written in, and not a flash's.)
    if (size < 16 || size > 64u << 20) return false;
    if (v == std::end(kVersions)) {
        // One newer than these: known by the ELF not far into it.
        const size_t elf = b.substr(0, 64).find("\x7f" "ELF");
        if (elf == std::string_view::npos || elf < 8 || elf % 4 || (version >> 8 & 0xFF) > 8) return false;
        h->size = size;
        h->why = "its header is version " + std::to_string(version >> 8 & 0xFF) + "." + std::to_string(version & 0xFF) + " of ESP-IDF's, which blit does not read";
        return true;
    }
    if (size <= static_cast<u32>(v->header) + v->check) return false;
    if (v->elf && b.size() >= v->header + 4u && u32_at(b, v->header) != 0x464C457F) return false;
    h->size = size, h->header = v->header, h->check = v->check, h->elf = v->elf;
    if (!v->elf) {
        h->tasks = u32_at(b, 8), h->tcb = u32_at(b, 12), h->segments = v->header >= 20 ? u32_at(b, 16) : 0;
        if (h->tasks == 0 || h->tasks > 1024 || h->tcb < 64 || h->tcb > 4096 || h->segments > 1024) return false;
    }
    const auto c = std::ranges::find(esp_dump_chips(), static_cast<u16>(version >> 16), &EspDumpChip::id);
    if (c == esp_dump_chips().end()) h->why = "its chip (number " + std::to_string(version >> 16) + " of Espressif's) is not one blit reads the dumps of";
    else h->chip = &*c;
    return true;
}

bool is_esp_dump(std::string_view bytes) {
    EspDumpHeader h;
    return esp_dump_header(bytes, &h);
}

std::shared_ptr<DumpImage> esp_dump_read(std::string_view bytes, const Elf* elf, std::string* why) {
    EspDumpHeader h;
    if (!esp_dump_header(bytes, &h)) return *why = "it is not a core dump of ESP-IDF's", nullptr;
    if (!h.why.empty()) return *why = h.why, nullptr;
    auto d = std::make_shared<DumpImage>();
    d->format = "ESP-IDF";
    d->reason = "Crash";
    d->signal = 7;
    d->chip = std::string(h.chip->name);
    d->cut = bytes.size() < h.size;
    if (!d->cut) {
        const std::string_view all = bytes.substr(0, h.size - h.check), sum = bytes.substr(h.size - h.check, h.check);
        bool same = false;
        if (h.check == kCrc) same = u32_at(sum, 0) == crc32(all);
        else {
            const std::array<u8, 32> want = sha256(all);
            same = std::ranges::equal(want, sum, {}, {}, [](char c) { return static_cast<u8>(c); });
        }
        if (!same) return *why = "its checksum is not its bytes': the flash was written over, or the dump was not written whole", nullptr;
        bytes = all;
    }
    Maker m{*d, *h.chip};
    const bool xtensa = h.chip->xtensa != 0;
    for (const DumpMachine& x : dump_machines())
        if (x.elf == (xtensa ? 94 : 243) && x.word == 4) d->machine = x;
    if (xtensa) {
        m.x = xtensa_regs(h.chip->xtensa, 0);
        if (!m.x) return *why = "its core's registers are not known", nullptr;
        d->machine.count = m.x->g, d->machine.pc = static_cast<u32>(m.x->pc), d->machine.sp = 2;  // (ar1, the window being at the start)
    }
    bytes.remove_prefix(std::min<size_t>(h.header, bytes.size()));
    if (h.elf ? !read_core(m, bytes, why) : !read_tasks(m, h, bytes, why)) return nullptr;
    if (d->reason == "Crash" && !d->detail.empty()) d->reason = d->detail;
    if (elf) task_names(*d, *elf);
    return d;
}

bool is_esp_dump_log(std::string_view text) { return text.find(kLogBegins) != std::string_view::npos; }

std::shared_ptr<DumpImage> esp_dump_read_log(std::string_view text, const Elf* elf, std::string* why) {
    // The last whole one, else the last: its lines each base64 of their own.
    std::string bytes, last;
    bool open = false, whole = false;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        const std::string_view line = str_trim(text.substr(0, nl), " \t\r");
        text.remove_prefix(nl == std::string_view::npos ? text.size() : nl + 1);
        if (line.find(kLogBegins) != std::string_view::npos) {
            open = true, bytes.clear();
        } else if (line.find(kLogEnds) != std::string_view::npos) {
            if (std::exchange(open, false)) last = bytes, whole = true;
        } else if (open) {
            std::string part;
            u32 v = 0;
            int bits = 0;
            bool ok = !line.empty() && line.size() % 4 == 0;
            for (const char c : line) {
                if (c == '=') break;
                const int n = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
                if (n < 0) ok = false;
                if (!ok) break;
                v = v << 6 | static_cast<u32>(n), bits += 6;
                if (bits >= 8) bits -= 8, part += static_cast<char>(v >> bits);
            }
            if (ok) bytes += part;  // (else another task's line in the middle of it)
        }
    }
    if (!whole) last = bytes;
    if (last.empty()) return *why = "there is nothing in it after CORE DUMP START", nullptr;
    const std::shared_ptr<DumpImage> d = esp_dump_read(last, elf, why);
    if (d && !whole) d->cut = true;
    return d;
}

}  // namespace blit

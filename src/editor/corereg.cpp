#include "corereg.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>

#include "svd.hpp"

namespace blit {

namespace {

std::string lower(std::string_view s) {
    std::string o(s);
    for (char& c : o) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return o;
}

std::string hexs(u64 v) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%llx", static_cast<unsigned long long>(v));
    return b;
}

// The Cortex-M exception numbers' names (IPSR, ICSR's VECTACTIVE).
std::string cm_exception(u32 n) {
    switch (n) {
        case 0: return "Thread mode";
        case 1: return "Reset";
        case 2: return "NMI";
        case 3: return "HardFault";
        case 4: return "MemManage";
        case 5: return "BusFault";
        case 6: return "UsageFault";
        case 7: return "SecureFault";
        case 11: return "SVCall";
        case 12: return "DebugMonitor";
        case 14: return "PendSV";
        case 15: return "SysTick";
        default: return n >= 16 ? "IRQ " + std::to_string(n - 16) : "exception " + std::to_string(n);
    }
}

// Flags as letters: upper case where set, lower where clear ("nZCvq").
std::string flags(u64 v, std::initializer_list<std::pair<u32, char>> bits) {
    std::string o;
    for (const auto& [bit, c] : bits) o += (v >> bit) & 1 ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return o;
}

std::string riscv_cause(u64 v) {
    const bool irq = v >> 63 ? true : (v >> 31 & 1) && v <= 0xFFFFFFFFu;
    const u64 code = v & (v <= 0xFFFFFFFFu ? 0x7FFFFFFFu : 0x7FFFFFFFFFFFFFFFull);
    if (irq) {
        switch (code) {
            case 1: return "interrupt: supervisor software";
            case 3: return "interrupt: machine software";
            case 5: return "interrupt: supervisor timer";
            case 7: return "interrupt: machine timer";
            case 9: return "interrupt: supervisor external";
            case 11: return "interrupt: machine external";
            default: return "interrupt " + std::to_string(code);
        }
    }
    switch (code) {
        case 0: return "instruction address misaligned";
        case 1: return "instruction access fault";
        case 2: return "illegal instruction";
        case 3: return "breakpoint";
        case 4: return "load address misaligned";
        case 5: return "load access fault";
        case 6: return "store address misaligned";
        case 7: return "store access fault";
        case 8: return "ecall from U-mode";
        case 9: return "ecall from S-mode";
        case 11: return "ecall from M-mode";
        case 12: return "instruction page fault";
        case 13: return "load page fault";
        case 15: return "store page fault";
        default: return "exception " + std::to_string(code);
    }
}

const char* kPrivilege[] = {"U", "S", "H", "M"};

}  // namespace

std::string core_reg_words(std::string_view name, u64 v) {
    const std::string n = lower(name);
    if (n == "xpsr" || n == "psr") {
        std::string o = flags(v, {{31, 'n'}, {30, 'z'}, {29, 'c'}, {28, 'v'}, {27, 'q'}});
        if (const u64 ge = (v >> 16) & 0xF) o += " GE=" + std::to_string(ge >> 3 & 1) + std::to_string(ge >> 2 & 1) + std::to_string(ge >> 1 & 1) + std::to_string(ge & 1);
        o += v >> 24 & 1 ? " T" : " (T clear: a fault on the next instruction)";
        const u32 exc = static_cast<u32>(v & 0x1FF);
        o += " \xC2\xB7 " + cm_exception(exc) + (exc ? " (" + std::to_string(exc) + ")" : "");
        return o;
    }
    if (n == "apsr") return flags(v, {{31, 'n'}, {30, 'z'}, {29, 'c'}, {28, 'v'}, {27, 'q'}});
    if (n == "ipsr") return cm_exception(static_cast<u32>(v & 0x1FF));
    if (n == "control" || n == "control_s" || n == "control_ns") {
        std::string o = v & 1 ? "unprivileged" : "privileged";
        o += v & 2 ? ", PSP" : ", MSP";
        if (v & 4) o += ", FP context";
        if (v & 8) o += ", secure FP";
        return o;
    }
    if (n == "primask" || n == "primask_s" || n == "primask_ns") return v & 1 ? "interrupts masked" : "interrupts on";
    if (n == "faultmask" || n == "faultmask_s" || n == "faultmask_ns") return v & 1 ? "all but NMI masked" : "off";
    if (n == "basepri" || n == "basepri_s" || n == "basepri_ns") return (v & 0xFF) ? "masks priority " + hexs(v & 0xFF) + " and lower (higher numbers)" : "off";
    if (n == "mstatus") {
        std::string o = flags(v, {{3, 'M'}, {1, 'S'}}) == "MS" ? "MIE SIE" : std::string(v & 8 ? "MIE" : "mie") + (v & 2 ? " SIE" : " sie");
        o += std::string(v & 0x80 ? " MPIE" : " mpie") + " MPP=" + kPrivilege[(v >> 11) & 3];
        if ((v >> 13) & 3) o += std::string(" FS=") + (((v >> 13) & 3) == 1 ? "initial" : ((v >> 13) & 3) == 2 ? "clean" : "dirty");
        if (v & (1u << 17)) o += " MPRV";
        return o;
    }
    if (n == "mcause" || n == "scause") return riscv_cause(v);
    return {};
}

int core_cm_arch(std::string_view cpu) {
    const std::string c = lower(cpu);
    if (c == "cm0" || c == "cm0plus" || c == "cm0+" || c == "cm1" || c == "sc000") return 6;
    if (c == "cm23" || c == "cm33" || c == "cm35p" || c == "cm52" || c == "cm55" || c == "cm85" || c == "armv8mbl" || c == "armv8mml" || c == "armv81mml") return 8;
    return 7;
}

namespace {

SvdField fld(const char* name, u32 msb, u32 lsb, const char* description, const char* access = "", const char* modified = "") {
    SvdField f;
    f.name = name, f.description = description, f.lsb = lsb, f.width = msb - lsb + 1, f.access = access, f.modified = modified;
    return f;
}

SvdRegister reg(const char* name, u64 address, const char* description, std::vector<SvdField> fields, const char* access = "read-write") {
    SvdRegister r;
    r.name = name, r.address = address, r.description = description, r.access = access, r.fields = std::move(fields);
    return r;
}

SvdPeripheral scb(int arch) {
    SvdPeripheral p;
    p.name = "SCB", p.group = "Core", p.base = 0xE000ED00, p.description = "System Control Block (the core's)";
    auto& r = p.registers;
    r.push_back(reg("CPUID", 0xE000ED00, "CPUID Base Register", {fld("IMPLEMENTER", 31, 24, "0x41: Arm"), fld("VARIANT", 23, 20, "the r of rNpM"), fld("ARCHITECTURE", 19, 16, "0xC: v6-M, 0xF: v7-M or v8-M"), fld("PARTNO", 15, 4, "0xC20 M0, 0xC60 M0+, 0xC23 M3, 0xC24 M4, 0xC27 M7, 0xD20 M23, 0xD21 M33"), fld("REVISION", 3, 0, "the p of rNpM")}, "read-only"));
    r.push_back(reg("ICSR", 0xE000ED04, "Interrupt Control and State Register",
                    {fld("NMIPENDSET", 31, 31, "NMI pending"), fld("PENDSVSET", 28, 28, "PendSV pending"), fld("PENDSVCLR", 27, 27, "", "write-only"), fld("PENDSTSET", 26, 26, "SysTick pending"), fld("PENDSTCLR", 25, 25, "", "write-only"),
                     fld("ISRPREEMPT", 23, 23, "", "read-only"), fld("ISRPENDING", 22, 22, "an interrupt is pending", "read-only"), fld("VECTPENDING", 20, 12, "the highest pending exception", "read-only"),
                     fld("RETTOBASE", 11, 11, "", "read-only"), fld("VECTACTIVE", 8, 0, "the active exception (IPSR)", "read-only")}));
    r.push_back(reg("VTOR", 0xE000ED08, "Vector Table Offset Register", {fld("TBLOFF", 31, 7, "the vector table's address, bits 31 to 7")}));
    SvdRegister aircr = reg("AIRCR", 0xE000ED0C, "Application Interrupt and Reset Control Register (written with its key, 0x05FA)",
                            {fld("VECTKEY", 31, 16, "reads 0xFA05; written 0x05FA", "read-only"), fld("ENDIANNESS", 15, 15, "1: big-endian", "read-only"), fld("PRIGROUP", 10, 8, "the priority grouping: the split of priority into group and subpriority"),
                             fld("SYSRESETREQ", 2, 2, "1: the chip reset"), fld("VECTCLRACTIVE", 1, 1, "", "write-only")});
    aircr.key = u64{0x05FA} << 16, aircr.key_mask = u64{0xFFFF} << 16;
    r.push_back(std::move(aircr));
    r.push_back(reg("SCR", 0xE000ED10, "System Control Register", {fld("SEVONPEND", 4, 4, "a pending interrupt wakes WFE"), fld("SLEEPDEEP", 2, 2, "deep sleep"), fld("SLEEPONEXIT", 1, 1, "sleep on return to Thread mode")}));
    if (arch == 6) {
        r.push_back(reg("CCR", 0xE000ED14, "Configuration and Control Register", {fld("STKALIGN", 9, 9, "8-byte stack alignment on exception entry"), fld("UNALIGN_TRP", 3, 3, "unaligned accesses trap")}, "read-only"));
    } else {
        r.push_back(reg("CCR", 0xE000ED14, "Configuration and Control Register",
                        {fld("BP", 18, 18, "branch prediction (M7)"), fld("IC", 17, 17, "instruction cache (M7)"), fld("DC", 16, 16, "data cache (M7)"), fld("STKALIGN", 9, 9, "8-byte stack alignment on exception entry"),
                         fld("BFHFNMIGN", 8, 8, "bus faults ignored at priority -1 and -2"), fld("DIV_0_TRP", 4, 4, "a division by 0 traps"), fld("UNALIGN_TRP", 3, 3, "unaligned accesses trap"),
                         fld("USERSETMPEND", 1, 1, "unprivileged code may write STIR"), fld("NONBASETHRDENA", 0, 0, "")}));
        r.push_back(reg("SHPR1", 0xE000ED18, "System Handler Priority Register 1", {fld("PRI_6", 23, 16, "UsageFault's priority"), fld("PRI_5", 15, 8, "BusFault's priority"), fld("PRI_4", 7, 0, "MemManage's priority")}));
    }
    r.push_back(reg("SHPR2", 0xE000ED1C, "System Handler Priority Register 2", {fld("PRI_11", 31, 24, "SVCall's priority")}));
    r.push_back(reg("SHPR3", 0xE000ED20, "System Handler Priority Register 3", {fld("PRI_15", 31, 24, "SysTick's priority"), fld("PRI_14", 23, 16, "PendSV's priority")}));
    if (arch == 6) {
        r.push_back(reg("SHCSR", 0xE000ED24, "System Handler Control and State Register", {fld("SVCALLPENDED", 15, 15, "SVCall pending")}));
    } else {
        r.push_back(reg("SHCSR", 0xE000ED24, "System Handler Control and State Register",
                        {fld("USGFAULTENA", 18, 18, "UsageFault on (else HardFault)"), fld("BUSFAULTENA", 17, 17, "BusFault on (else HardFault)"), fld("MEMFAULTENA", 16, 16, "MemManage on (else HardFault)"),
                         fld("SVCALLPENDED", 15, 15, ""), fld("BUSFAULTPENDED", 14, 14, ""), fld("MEMFAULTPENDED", 13, 13, ""), fld("USGFAULTPENDED", 12, 12, ""), fld("SYSTICKACT", 11, 11, ""),
                         fld("PENDSVACT", 10, 10, ""), fld("MONITORACT", 8, 8, ""), fld("SVCALLACT", 7, 7, ""), fld("USGFAULTACT", 3, 3, ""), fld("BUSFAULTACT", 1, 1, ""), fld("MEMFAULTACT", 0, 0, "")}));
        r.push_back(reg("CFSR", 0xE000ED28, "Configurable Fault Status Register (a 1 written clears a bit)",
                        {fld("DIVBYZERO", 25, 25, "a division by zero", "", "oneToClear"), fld("UNALIGNED", 24, 24, "an unaligned access", "", "oneToClear"), fld("NOCP", 19, 19, "no coprocessor (the FPU off?)", "", "oneToClear"),
                         fld("INVPC", 18, 18, "a bad EXC_RETURN", "", "oneToClear"), fld("INVSTATE", 17, 17, "T clear (a branch to an even address?)", "", "oneToClear"), fld("UNDEFINSTR", 16, 16, "an undefined instruction", "", "oneToClear"),
                         fld("BFARVALID", 15, 15, "BFAR holds the address", "", "oneToClear"), fld("LSPERR", 13, 13, "", "", "oneToClear"), fld("STKERR", 12, 12, "stacking for an exception", "", "oneToClear"),
                         fld("UNSTKERR", 11, 11, "unstacking from an exception", "", "oneToClear"), fld("IMPRECISERR", 10, 10, "imprecise data bus error", "", "oneToClear"), fld("PRECISERR", 9, 9, "precise data bus error", "", "oneToClear"),
                         fld("IBUSERR", 8, 8, "instruction bus error", "", "oneToClear"), fld("MMARVALID", 7, 7, "MMFAR holds the address", "", "oneToClear"), fld("MLSPERR", 5, 5, "", "", "oneToClear"),
                         fld("MSTKERR", 4, 4, "", "", "oneToClear"), fld("MUNSTKERR", 3, 3, "", "", "oneToClear"), fld("DACCVIOL", 1, 1, "data access violation", "", "oneToClear"), fld("IACCVIOL", 0, 0, "instruction access violation", "", "oneToClear")}));
        r.push_back(reg("HFSR", 0xE000ED2C, "HardFault Status Register (a 1 written clears a bit)",
                        {fld("DEBUGEVT", 31, 31, "", "", "oneToClear"), fld("FORCED", 30, 30, "a configurable fault escalated", "", "oneToClear"), fld("VECTTBL", 1, 1, "a vector table read failed", "", "oneToClear")}));
    }
    r.push_back(reg("DFSR", 0xE000ED30, "Debug Fault Status Register (a 1 written clears a bit)",
                    {fld("EXTERNAL", 4, 4, "", "", "oneToClear"), fld("VCATCH", 3, 3, "vector catch", "", "oneToClear"), fld("DWTTRAP", 2, 2, "a watchpoint", "", "oneToClear"), fld("BKPT", 1, 1, "a breakpoint", "", "oneToClear"), fld("HALTED", 0, 0, "", "", "oneToClear")}));
    if (arch != 6) {
        r.push_back(reg("MMFAR", 0xE000ED34, "MemManage Fault Address Register (if MMARVALID)", {}));
        r.push_back(reg("BFAR", 0xE000ED38, "BusFault Address Register (if BFARVALID)", {}));
        r.push_back(reg("CPACR", 0xE000ED88, "Coprocessor Access Control Register", {fld("CP11", 23, 22, "the FPU, with CP10: 0 none, 1 privileged, 3 all"), fld("CP10", 21, 20, "the FPU: 0 none, 1 privileged, 3 all")}));
    }
    for (SvdRegister& x : r)
        if (x.name == "CPACR")
            for (SvdField& f : x.fields) f.values = {{"none", "access denied", 0}, {"privileged", "privileged access only", 1}, {"full", "full access", 3}};
    return p;
}

SvdPeripheral systick() {
    SvdPeripheral p;
    p.name = "SysTick", p.group = "Core", p.base = 0xE000E010, p.description = "System Timer (the core's)";
    SvdRegister ctrl = reg("CTRL", 0xE000E010, "SysTick Control and Status Register (reading clears COUNTFLAG)",
                           {fld("COUNTFLAG", 16, 16, "it counted to 0 since last read", "read-only"), fld("CLKSOURCE", 2, 2, "1: the core's clock"), fld("TICKINT", 1, 1, "counting to 0 raises SysTick"), fld("ENABLE", 0, 0, "the counter on")});
    ctrl.read_clears = true;
    p.registers.push_back(std::move(ctrl));
    p.registers.push_back(reg("LOAD", 0xE000E014, "SysTick Reload Value Register", {fld("RELOAD", 23, 0, "")}));
    p.registers.push_back(reg("VAL", 0xE000E018, "SysTick Current Value Register (any write clears it)", {fld("CURRENT", 23, 0, "")}));
    p.registers.push_back(reg("CALIB", 0xE000E01C, "SysTick Calibration Value Register", {fld("NOREF", 31, 31, ""), fld("SKEW", 30, 30, ""), fld("TENMS", 23, 0, "the reload for 10 ms")}, "read-only"));
    return p;
}

SvdPeripheral nvic(const Svd& svd) {
    SvdPeripheral p;
    p.name = "NVIC", p.group = "Core", p.base = 0xE000E100, p.description = "Nested Vectored Interrupt Controller: each line's enable, pending, active and priority";
    u32 lines = 32;
    if (!svd.interrupts.empty()) lines = std::max<u32>(svd.interrupts.back().value + 1, 1);
    const u32 words = (lines + 31) / 32;
    auto name_of = [&](u32 n) {
        const SvdInterrupt* i = svd.interrupt(n);
        return i ? i->name : "IRQ" + std::to_string(n);
    };
    auto desc_of = [&](u32 n) {
        const SvdInterrupt* i = svd.interrupt(n);
        return "IRQ " + std::to_string(n) + (i && !i->description.empty() ? ": " + i->description : "");
    };
    struct Bank {
        const char* name;
        u64 at;
        const char* description;
        const char* access;
        const char* modified;
    };
    static constexpr Bank kBanks[] = {
        {"ISER", 0xE000E100, "Interrupt Set-Enable Register: 1 enabled (a 1 written enables; ICER disables)", "read-write", "oneToSet"},
        {"ISPR", 0xE000E200, "Interrupt Set-Pending Register: 1 pending (a 1 written makes it so)", "read-write", "oneToSet"},
        {"IABR", 0xE000E300, "Interrupt Active Bit Register: 1 active", "read-only", ""},
    };
    for (const Bank& b : kBanks)
        for (u32 w = 0; w < words; ++w) {
            SvdRegister r = reg("", b.at + 4 * w, b.description, {}, b.access);
            r.name = std::string(b.name) + std::to_string(w);
            r.modified = b.modified;
            for (u32 bit = 0; bit < 32 && w * 32 + bit < lines; ++bit) {
                const u32 n = w * 32 + bit;
                if (!svd.interrupts.empty() && !svd.interrupt(n)) continue;  // (lines the chip has none on)
                SvdField f;
                f.name = name_of(n), f.description = desc_of(n), f.lsb = bit, f.width = 1;
                r.fields.push_back(std::move(f));
            }
            std::ranges::reverse(r.fields);
            p.registers.push_back(std::move(r));
        }
    // (Priorities: a byte each, of which the chip has the top nvicPrioBits; a word holds four.)
    const u32 bits = svd.nvic_bits && svd.nvic_bits <= 8 ? svd.nvic_bits : 8;
    for (u32 w = 0; w < (lines + 3) / 4; ++w) {
        SvdRegister r = reg("", 0xE000E400 + 4 * w, "Interrupt Priority Register: each line's priority (0 the most urgent)", {});
        r.name = "IPR" + std::to_string(w);
        for (u32 k = 0; k < 4 && w * 4 + k < lines; ++k) {
            const u32 n = w * 4 + k;
            if (!svd.interrupts.empty() && !svd.interrupt(n)) continue;
            SvdField f;
            f.name = name_of(n), f.description = desc_of(n) + (bits < 8 ? " (" + std::to_string(bits) + " bits)" : "");
            f.lsb = 8 * k + 8 - bits, f.width = bits;
            r.fields.push_back(std::move(f));
        }
        std::ranges::reverse(r.fields);
        if (!r.fields.empty()) p.registers.push_back(std::move(r));
    }
    return p;
}

SvdPeripheral mpu(int arch) {
    SvdPeripheral p;
    p.name = "MPU", p.group = "Core", p.base = 0xE000ED90, p.description = "Memory Protection Unit (the core's; RNR chooses the region RBAR and the rest show)";
    auto& r = p.registers;
    r.push_back(reg("TYPE", 0xE000ED90, "MPU Type Register", {fld("IREGION", 23, 16, ""), fld("DREGION", 15, 8, "how many regions: 0 no MPU"), fld("SEPARATE", 0, 0, "")}, "read-only"));
    r.push_back(reg("CTRL", 0xE000ED94, "MPU Control Register", {fld("PRIVDEFENA", 2, 2, "the default map for privileged code"), fld("HFNMIENA", 1, 1, "on in HardFault and NMI"), fld("ENABLE", 0, 0, "the MPU on")}));
    r.push_back(reg("RNR", 0xE000ED98, "MPU Region Number Register", {fld("REGION", 7, 0, "the region RBAR and the rest show")}));
    if (arch == 8) {
        r.push_back(reg("RBAR", 0xE000ED9C, "MPU Region Base Address Register", {fld("BASE", 31, 5, "bits 31 to 5 of its first address"), fld("SH", 4, 3, "shareability"), fld("AP", 2, 1, "access: 0 privileged RW, 1 RW, 2 privileged RO, 3 RO"), fld("XN", 0, 0, "never executed")}));
        r.push_back(reg("RLAR", 0xE000EDA0, "MPU Region Limit Address Register", {fld("LIMIT", 31, 5, "bits 31 to 5 of its last address"), fld("PXN", 4, 4, "never executed privileged (v8.1-M)"), fld("ATTRINDX", 3, 1, "MAIR's attributes"), fld("EN", 0, 0, "the region on")}));
        r.push_back(reg("MAIR0", 0xE000EDC0, "MPU Memory Attribute Indirection Register 0", {fld("ATTR3", 31, 24, ""), fld("ATTR2", 23, 16, ""), fld("ATTR1", 15, 8, ""), fld("ATTR0", 7, 0, "")}));
        r.push_back(reg("MAIR1", 0xE000EDC4, "MPU Memory Attribute Indirection Register 1", {fld("ATTR7", 31, 24, ""), fld("ATTR6", 23, 16, ""), fld("ATTR5", 15, 8, ""), fld("ATTR4", 7, 0, "")}));
    } else {
        r.push_back(reg("RBAR", 0xE000ED9C, "MPU Region Base Address Register", {fld("ADDR", 31, 5, "bits 31 to 5 of its address"), fld("VALID", 4, 4, "REGION written to RNR too"), fld("REGION", 3, 0, "")}));
        r.push_back(reg("RASR", 0xE000EDA0, "MPU Region Attribute and Size Register",
                        {fld("XN", 28, 28, "never executed"), fld("AP", 26, 24, "access: 0 none, 1 privileged RW, 3 RW, 5 privileged RO, 6 RO"), fld("TEX", 21, 19, ""), fld("S", 18, 18, "shareable"), fld("C", 17, 17, "cacheable"),
                         fld("B", 16, 16, "bufferable"), fld("SRD", 15, 8, "subregions off"), fld("SIZE", 5, 1, "2^(SIZE+1) bytes"), fld("ENABLE", 0, 0, "the region on")}));
    }
    return p;
}

}  // namespace

void core_peripherals(Svd* svd) {
    const int arch = core_cm_arch(svd->cpu);
    std::vector<SvdPeripheral> core;
    core.push_back(nvic(*svd));
    core.push_back(scb(arch));
    core.push_back(systick());
    core.push_back(mpu(arch));
    std::erase_if(svd->peripherals, [](const SvdPeripheral& p) { return p.name == "NVIC"; });
    for (SvdPeripheral& c : core) {
        // (A chip's own of the name stays; then ours is left out, but NVIC.)
        const bool theirs = std::ranges::any_of(svd->peripherals, [&](const SvdPeripheral& p) { return p.name == c.name; });
        if (!theirs) svd->peripherals.push_back(std::move(c));
    }
}

}  // namespace blit

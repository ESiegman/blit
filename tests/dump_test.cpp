// A board's core dump read (dumpimage.hpp) and served to a debugger
// (dumpserver.hpp), the dump kept out of a log and Zephyr's fatal error
// decoded (crashscan.hpp): two real dumps of tests/zephyr/main.c, from
// Zephyr v4.4 on QEMU's Cortex-M3 and its RISC-V, with the ELFs that made
// them; and dumps cut short or of another program.
#include <cctype>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "addrsrc.hpp"
#include "crashscan.hpp"
#include "dumpimage.hpp"
#include "dumpserver.hpp"
#include "elf.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void holds(const std::string& what, const std::string& got, const std::string& part) {
    if (got.find(part) != std::string::npos) return;
    std::printf("FAIL: %s\n    expected in it: %s\n    got: %s\n", what.c_str(), part.c_str(), got.c_str());
    ++failed;
}
static std::string slurp(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
static std::string base(const std::string& p) { return p.substr(p.find_last_of('/') + 1); }

// The dump's bytes, of its log's hexadecimal digits.
static std::string binary_of(const std::string& log) {
    std::string out;
    for (size_t at = log.find("#CD:BEGIN#"); (at = log.find("#CD:", at + 1)) != std::string::npos;) {
        if (log.compare(at, 8, "#CD:END#") == 0) break;
        const std::string hex = log.substr(at + 4, log.find_first_of("\r\n", at) - at - 4);
        for (size_t i = 0; i + 1 < hex.size() && std::isxdigit(static_cast<unsigned char>(hex[i])); i += 2) out += static_cast<char>(std::stoi(hex.substr(i, 2), nullptr, 16));
    }
    return out;
}

struct Want {
    std::string name, machine, detail, pc_function, g_start;
};

static void one(const std::string& dir, const Want& w, const std::string& other) {
    std::string why;
    const std::string log = slurp(dir + "/" + w.name + ".log");
    const std::shared_ptr<const Elf> elf = Elf::read_file(dir + "/" + w.name + ".elf", &why), wrong = Elf::read_file(dir + "/" + other + ".elf", &why);
    if (!elf || !wrong) return check(w.name + ": its ELF", why, "");
    const std::shared_ptr<const DumpImage> d = dump_read(log, elf.get(), &why);
    if (!d) return check(w.name + ": read", why, "");
    check(w.name + ": format", d->format, "Zephyr");
    check(w.name + ": machine", std::string(d->machine.name), w.machine);
    check(w.name + ": detail", d->detail, w.detail);
    check(w.name + ": whole", d->cut ? "cut" : "whole", "whole");
    check(w.name + ": its own ELF", dump_mismatch(*d, *elf), "");
    holds(w.name + ": another's ELF", dump_mismatch(*d, *wrong), "the dump is of a program for " + w.machine);
    const ElfSymbol* f = elf->function_at(w.machine == "Cortex-M" ? d->pc() & ~1ull : d->pc());
    check(w.name + ": stopped in", f ? std::string(f->name.substr(0, f->name.find('.'))) : "?", w.pc_function);
    std::string names;
    for (const DumpThread& t : d->threads) names += (names.empty() ? "" : " ") + t.name + (t.current ? "*" : "");
    holds(w.name + ": the thread that crashed", names, "control_id*");
    for (const char* n : {"idle", "telemetry_id"}) holds(w.name + ": the others", names, n);

    // The same from its bytes alone, as a file of them holds it.
    const std::string bytes = binary_of(log);
    const std::shared_ptr<const DumpImage> b = dump_read(bytes, elf.get(), &why);
    check(w.name + ": bytes", b ? b->format + " " + std::to_string(b->threads.size()) : why, "Zephyr " + std::to_string(d->threads.size()));

    // Cut short anywhere: read as far as it goes, or a reason; never a crash.
    size_t kept = 0, whole = 0;
    for (size_t n = 0; n < bytes.size(); n += n < 400 ? 1 : 97) {
        std::string no;
        const std::shared_ptr<const DumpImage> c = dump_read(std::string_view(bytes).substr(0, n), elf.get(), &no);
        if (!c && no.empty()) check(w.name + ": cut at " + std::to_string(n), "no reason", "a reason");
        whole += c && !c->cut;  // (cut right after a block, nothing tells it from a whole one)
        kept += c != nullptr;
    }
    check(w.name + ": cut ones said whole", whole <= d->memory.size() ? "few" : std::to_string(whole), "few");
    check(w.name + ": cut ones read", kept > 10 ? "yes" : "no", "yes");

    // Served.
    DumpServer s(d, elf);
    bool done = false;
    holds(w.name + ": qSupported", s.answer("qSupported:multiprocess+", &done), "PacketSize=");
    check(w.name + ": ?", s.answer("?", &done).substr(0, 1), "T");
    holds(w.name + ": g", s.answer("g", &done), w.g_start);
    holds(w.name + ": threads", s.answer("qfThreadInfo", &done), "m1,2");
    check(w.name + ": the end of them", s.answer("qsThreadInfo", &done), "l");
    char at[32];
    std::snprintf(at, sizeof at, "m%llx,4", static_cast<unsigned long long>(f ? f->value & ~1ull : 0));
    check(w.name + ": code, from the ELF", s.answer(at, &done).size() == 8 ? "4 bytes" : "none", "4 bytes");
    check(w.name + ": memory it does not hold", s.answer("mfffffff0,4", &done).substr(0, 1), "E");
    check(w.name + ": nothing is written", s.answer("M20000000,1:00", &done).substr(0, 1), "E");
    check(w.name + ": it goes nowhere", done ? "done" : "on", "on");
    (void)s.answer("D", &done);
    check(w.name + ": let go", done ? "done" : "on", "done");

    // Its report: at the fault, in words.
    std::map<u64, SourceFrame> where;
    const std::shared_ptr<const AddrSource> src = std::make_shared<AddrSource>(elf);
    for (const u64 a : dump_addresses(*d))
        if (std::vector<SourceFrame> fr = src->lookup(a); !fr.empty()) where[a] = fr.front();
    const FaultReport r = dump_report(*d, where);
    holds(w.name + ": report", r.cause, w.pc_function);
    holds(w.name + ": report's place", r.cause, "main.c:16");
    holds(w.name + ": report's thread", r.cause, "control");

    // In a terminal: the dump kept for the debugger, the fault's addresses
    // decoded under their lines, one problem at the line that crashed.
    CrashOptions o;
    o.root = "/";
    o.elf = [src](std::string*) { return src; };
    CrashScan scan(o);
    std::vector<std::string> added;
    std::string told;
    for (size_t p = 0; p < log.size();) {
        const size_t nl = std::min(log.find('\n', p), log.size());
        scan.take_line(std::string_view(log).substr(p, nl - p), &added);
        p = nl + 1;
    }
    for (const std::string& a : added) told += a + "\n";
    holds(w.name + ": decoded", told, w.pc_function);
    check(w.name + ": problems", std::to_string(scan.found().size()), "1");
    if (!scan.found().empty()) {
        const BuildProblem& p = scan.found().front();
        check(w.name + ": problem", base(p.path) + ":" + std::to_string(p.line), "main.c:16");
        holds(w.name + ": problem's caller", p.notes.size() > 1 ? p.notes[1].message : "", "motor_run");
    }
    check(w.name + ": dumps kept", std::to_string(scan.cores().size()), "1");
    if (!scan.cores().empty()) {
        const std::shared_ptr<const DumpImage> k = dump_read(scan.cores().front(), elf.get(), &why);
        check(w.name + ": the one kept", k ? k->detail + " " + std::to_string(k->memory.size()) : why, w.detail + " " + std::to_string(d->memory.size()));
    }
}

int main(int, char** argv) {
    const std::string dir = argv[1];
    one(dir, {"cortexm", "Cortex-M", "BUS FAULT: Precise data bus error", "motor_step", "1e000000"}, "riscv");
    one(dir, {"riscv", "RISC-V", "Store/AMO access fault", "motor_step", ""}, "cortexm");
    std::string why;
    check("not a dump", dump_format_of("hello") ? "yes" : "no", "no");
    check("one that could not be made", dump_read("#CD:BEGIN#\n#CD:ERROR CANNOT DUMP#\n#CD:END#\n", nullptr, &why) ? "read" : why, "the board said it could not make the dump (#CD:ERROR CANNOT DUMP#)");
    // The log's buffer too small for the crash: its first line lost, the rest still told.
    {
        CrashOptions o;
        const std::shared_ptr<const AddrSource> src = std::make_shared<AddrSource>(Elf::read_file(dir + "/riscv.elf", &why));
        o.elf = [src](std::string*) { return src; };
        CrashScan lost(o);
        std::vector<std::string> told;
        for (const char* l : {"<err> os:   mtval: fffffff1", "--- 2 messages dropped ---", "<err> os:    mepc: 80000a92", "<err> os: >>> ZEPHYR FATAL ERROR 0: CPU exception on CPU 0", "<err> os: Halting system"})
            lost.take_line(l, &told);
        check("its first line lost", lost.found().size() == 1 ? base(lost.found()[0].path) + ":" + std::to_string(lost.found()[0].line) + " " + lost.found()[0].code : "none", "main.c:16 CPU exception");
    }
    // One that begins again (the board started over): the last whole one.
    CrashScan scan({});
    std::vector<std::string> added;
    for (const char* l : {"#CD:BEGIN#", "#CD:aa", "#CD:BEGIN#", "#CD:bb", "#CD:END#", "after"}) scan.take_line(l, &added);
    check("begun again", scan.cores().size() == 1 ? scan.cores().front() : "none", "#CD:BEGIN#\n#CD:bb\n#CD:END#\n");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("dump: all passed\n");
    return failed ? 1 : 0;
}

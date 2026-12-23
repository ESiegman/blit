// The crash dump a board keeps in its flash: ESP-IDF's, of an Xtensa and a
// RISC-V chip (tests/flashdump: recorded on real ones), and Zephyr's (what
// its flash backend writes, made of tests/zephyr's dumps). Is there one,
// from a flash's first bytes (dumpflash.hpp); read, with every task's stack
// (dumpesp.hpp, dumpimage.hpp); refused for another program's ELF, cut
// short or damaged; what a board says of one in its log; and where in its
// flash a project keeps it (dumpplace.hpp).
#include <algorithm>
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
#include "dumpesp.hpp"
#include "dumpflash.hpp"
#include "dumpimage.hpp"
#include "dumpplace.hpp"
#include "dumpserver.hpp"
#include "elf.hpp"
#include "sha256.hpp"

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

// A dump in its partition of 64 KB, the rest of it erased.
static std::string flash_of(const std::string& dump) { return dump + std::string(0x10000 - dump.size(), '\xff'); }

static std::string looked(std::string_view head, u64 room = 0x10000) {
    const FlashDumpHead h = flash_dump_look(head.substr(0, kFlashDumpHead), room);
    if (h.there) return std::string(h.kind) + " " + std::to_string(h.size);
    return h.why.empty() ? "empty" : h.why;
}
static std::string id_of(const std::string& flash) {
    const FlashDumpHead h = flash_dump_look(std::string_view(flash).substr(0, kFlashDumpHead), flash.size());
    return flash_dump_id(h, std::string_view(flash).substr(h.mark_at, h.mark_size));
}

static std::string names(const DumpImage& d) {
    std::string s;
    for (const DumpThread& t : d.threads) s += (s.empty() ? "" : " ") + t.name + (t.current ? "*" : "");
    return s;
}

static std::string cause(const std::shared_ptr<const DumpImage>& d, const std::shared_ptr<const Elf>& elf, std::string* all = nullptr) {
    std::map<u64, SourceFrame> where;
    AddrSource src(elf);
    for (const u64 a : dump_addresses(*d))
        if (std::vector<SourceFrame> fr = src.lookup(a); !fr.empty()) where[a] = fr.front();
    const FaultReport r = dump_report(*d, where);
    if (all)
        for (const auto& l : r.lines) *all += l.text + "\n";
    return r.cause;
}

// Cut short anywhere: a reason, or as much as there is; never a crash.
static void cut_short(const std::string& name, const std::string& dump, const Elf* elf) {
    for (size_t n = 0; n < dump.size(); n += n < 600 ? 1 : 211) {
        std::string why;
        const std::shared_ptr<const DumpImage> c = dump_read(std::string_view(dump).substr(0, n), elf, &why);
        if (c ? !c->cut : why.empty()) return check(name + ": cut at " + std::to_string(n), c ? "whole" : "no reason", "cut, or a reason");
    }
}

struct Want {
    std::string name, other, machine, threads, regs;
};

static void esp(const std::string& dir, const Want& w) {
    std::string why;
    const std::string dump = slurp(dir + "/" + w.name + ".dump"), flash = flash_of(dump);
    const std::shared_ptr<const Elf> elf = Elf::read_file(dir + "/" + w.name + ".elf", &why), other = Elf::read_file(dir + "/" + w.other + ".elf", &why);
    if (!elf || !other) return check(w.name + ": its ELF", why, "");
    check(w.name + ": in the flash", looked(flash), "ESP-IDF " + std::to_string(dump.size()));
    holds(w.name + ": too large for its place", looked(flash, 2048), "more than the 2048 there are for it");

    // The whole partition reads as the dump alone does.
    const std::shared_ptr<const DumpImage> d = dump_read(flash, elf.get(), &why);
    if (!d) return check(w.name + ": read", why, "");
    check(w.name + ": the dump alone", dump_read(dump, elf.get(), &why) ? "read" : why, "read");
    check(w.name + ": format", d->format, "ESP-IDF");
    check(w.name + ": machine", std::string(d->machine.name) + " " + d->chip, w.machine + " " + w.name);
    check(w.name + ": tasks", names(*d), w.threads);
    check(w.name + ": its own ELF", dump_mismatch(*d, *elf), "");
    std::string report;
    const std::string said = cause(d, elf, &report);
    holds(w.name + ": why", said, "abort() was called at PC 0x");
    holds(w.name + ": where", said, "fail_once (test_core_dump.c:14)");
    holds(w.name + ": the task", said, "main");
    holds(w.name + ": the others", report, "IDLE");

    // Served to gdb, each task with registers of its own.
    DumpServer s(d, elf);
    bool done = false;
    check(w.name + ": ?", s.answer("?", &done).substr(0, 1), "T");
    std::vector<std::string> regs;
    for (size_t i = 0; i < d->threads.size(); ++i) {
        char h[16];
        std::snprintf(h, sizeof h, "Hg%zx", i + 1);
        check(w.name + ": " + h, s.answer(h, &done), "OK");
        regs.push_back(s.answer("g", &done));
    }
    for (size_t i = 1; i < regs.size(); ++i)
        if (regs[i].empty() || regs[i] == regs[0]) check(w.name + ": registers of task " + std::to_string(i + 1), "the first's", "its own");
    check(w.name + ": registers", std::to_string(regs[0].size() / 8), w.regs);

    // Another program's: of another architecture, and of this one but another build.
    holds(w.name + ": another chip's ELF", dump_mismatch(*d, *other), "the dump is of a program for " + w.machine);
    std::string bytes = slurp(dir + "/" + w.name + ".elf");
    bytes += '\0';  // (as good as built again: its SHA-256 is another)
    std::ofstream(w.name + "-again.elf", std::ios::binary) << bytes;
    const std::shared_ptr<const Elf> again = Elf::read_file(w.name + "-again.elf", &why);
    holds(w.name + ": another build's ELF", again ? dump_mismatch(*d, *again) : why, "it was made by another build");

    // Damaged: refused, with the reason.
    std::string bad = flash;
    bad[dump.size() / 2] = static_cast<char>(bad[dump.size() / 2] ^ 0x40);
    check(w.name + ": damaged", dump_read(bad, elf.get(), &why) ? "read" : "refused", "refused");
    holds(w.name + ": damaged, why", why, "checksum");
    cut_short(w.name, dump, elf.get());

    // From a log, in base64.
    std::string log = "I (330) boot: hello\n================= CORE DUMP START =================\n";
    static constexpr char k64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (size_t i = 0; i < dump.size(); i += 48) {
        const std::string row = dump.substr(i, 48);
        for (size_t j = 0; j < row.size(); j += 3) {
            u32 v = 0;
            for (size_t b = 0; b < 3; ++b) v = v << 8 | (j + b < row.size() ? static_cast<unsigned char>(row[j + b]) : 0u);
            for (size_t c = 0; c < 4; ++c) log += j + c > row.size() ? '=' : k64[v >> (18 - 6 * c) & 63];
        }
        log += '\n';
    }
    log += "================= CORE DUMP END =================\n";
    const std::shared_ptr<const DumpImage> l = dump_read(log, elf.get(), &why);
    check(w.name + ": from a log", l ? names(*l) : why, w.threads);
}

// Zephyr's dump of a log, as its flash backend writes it.
static std::string zephyr_flash(const std::string& log, bool wide) {
    std::string d;
    for (size_t at = log.find("#CD:BEGIN#"); (at = log.find("#CD:", at + 1)) != std::string::npos;) {
        if (log.compare(at, 8, "#CD:END#") == 0) break;
        const std::string hex = log.substr(at + 4, log.find_first_of("\r\n", at) - at - 4);
        for (size_t i = 0; i + 1 < hex.size() && std::isxdigit(static_cast<unsigned char>(hex[i])); i += 2) d += static_cast<char>(std::stoi(hex.substr(i, 2), nullptr, 16));
    }
    u16 sum = 0;
    for (const char c : d) sum = static_cast<u16>(sum + static_cast<unsigned char>(c));
    std::string h = "CD";
    const auto put = [&](u64 v, int n) {
        for (int i = 0; i < n; ++i) h += static_cast<char>(v >> (8 * i));
    };
    put(1, 2), put(d.size(), wide ? 8 : 4), put(0, 2), put(sum, 2), put(0, 4);
    while (h.size() % 8) h += '\xff';  // (to what one write takes)
    return h + d;
}

static void zephyr(const std::string& dir, const std::string& name, const std::string& other, const std::string& machine) {
    std::string why;
    const std::string dump = zephyr_flash(slurp(dir + "/" + name + ".log"), false), flash = flash_of(dump);
    const std::shared_ptr<const Elf> elf = Elf::read_file(dir + "/" + name + ".elf", &why), wrong = Elf::read_file(dir + "/" + other + ".elf", &why);
    if (!elf || !wrong) return check(name + ": its ELF", why, "");
    check(name + ": in the flash", looked(flash), "Zephyr " + std::to_string(dump.size()));
    const std::shared_ptr<const DumpImage> d = dump_read(flash, elf.get(), &why);
    if (!d) return check(name + ": read", why, "");
    holds(name + ": format", d->format, "Zephyr");
    check(name + ": machine", std::string(d->machine.name), machine);
    holds(name + ": threads", names(*d), "control_id*");
    holds(name + ": where", cause(d, elf), "main.c:16");
    holds(name + ": another's ELF", dump_mismatch(*d, *wrong), "the dump is of a program for " + machine);
    std::string bad = flash;
    bad[200] = static_cast<char>(bad[200] + 1);
    check(name + ": damaged", dump_read(bad, elf.get(), &why) ? "read" : "refused", "refused");
    holds(name + ": damaged, why", why, "checksum");
    cut_short(name, dump, elf.get());
    check(name + ": the same each time", id_of(flash) == id_of(flash_of(dump)) ? "same" : "another", "same");
    check(name + ": another crash", id_of(flash) == id_of(bad) ? "same" : "another", "another");
}

int main(int, char** argv) {
    const std::string dir = argv[1], z = argv[2];
    check("SHA-256", sha256_hex("abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    check("SHA-256 of nothing", sha256_hex(""), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    esp(dir, {"esp32", "esp32c3", "Xtensa", "main* IDLE0 IDLE1 ipc0 esp_timer ipc1", "105"});
    esp(dir, {"esp32c3", "esp32", "RISC-V", "main* IDLE esp_timer", "33"});
    zephyr(z, "cortexm", "riscv", "Cortex-M");
    zephyr(z, "riscv", "cortexm", "RISC-V");

    // The older form, each task's TCB and stack: with no ELF, too.
    std::string why;
    const std::string tasks = slurp(dir + "/esp32-tasks.dump");
    check("tasks: in the flash", looked(flash_of(tasks)), "ESP-IDF " + std::to_string(tasks.size()));
    const std::shared_ptr<const DumpImage> t = dump_read(flash_of(tasks), nullptr, &why);
    check("tasks: read", t ? std::to_string(t->threads.size()) + " " + t->chip : why, "5 esp32");

    // What is no dump.
    check("erased", looked(std::string(1024, '\xff')), "empty");
    check("wiped", looked(std::string(1024, '\0')), "empty");
    holds("something else", looked("PK\x03\x04 a file of another kind, of some length"), "no crash dump blit knows");
    check("nothing read", looked(""), "nothing of it was read");
    std::string header = slurp(dir + "/esp32.dump").substr(0, 1024);
    header[4] = '\x77';  // (its version)
    holds("a version of tomorrow", looked(header), "version");

    // What a board says.
    const auto said = [](const char* l) {
        const FlashDumpSaid s = flash_dump_said(l);
        return std::to_string(s.what) + " " + std::to_string(s.size);
    };
    check("found", said("I (412) esp_core_dump_flash: Found core dump 9396 bytes in flash @ 0x110000"), "2 9396");
    check("saved", said("I (921) esp_core_dump_flash: Core dump has been saved to flash."), "1 0");
    check("neither", said("I (412) app: Found 3 sensors"), "0 0");
    CrashScan scan({});
    std::vector<std::string> added;
    for (const char* l : {"boot", "\x1b[0;32mI (412) esp_core_dump_flash: Found core dump 9396 bytes in flash @ 0x110000\x1b[0m", "on"}) scan.take_line(l, &added);
    check("in a monitor", scan.flash_dumps().size() == 1 ? std::to_string(scan.flash_dumps()[0].size) : "none", "9396");

    // Where a project keeps it.
    const auto places = [](const std::vector<FlashLayout>& all, bool in_flash) {
        std::string s;
        for (const DumpPlace& p : dump_places(all, in_flash)) {
            char b[80];
            std::snprintf(b, sizeof b, " 0x%llx+0x%llx", static_cast<unsigned long long>(p.at), static_cast<unsigned long long>(p.size));
            s += (s.empty() ? "" : "; ") + p.name + b + (p.why.empty() ? "" : " no: " + p.why);
        }
        return s;
    };
    FlashLayout e;
    e.name = "flash", e.source = "ESP-IDF's build";
    e.slots = {{"nvs", 0x9000, 0x6000, "data, nvs"}, {"factory", 0x10000, 0x100000, "app, factory", true}, {"crash", 0x110000, 0x10000, "data, coredump"}};
    check("an ESP32's", places({e}, true), "crash 0x110000+0x10000");
    FlashLayout f;
    f.name = "flash0", f.source = "Zephyr's build", f.mapped = true, f.base = 0x08000000;
    f.slots = {{"image-0", 0x20000, 0x60000}, {"coredump-partition", 0xe0000, 0x4000}};
    check("Zephyr's, where the processor sees it", places({f}, false), "coredump-partition 0x80e0000+0x4000");
    FlashLayout x = f;
    x.name = "mx25r64", x.mapped = false;
    holds("one beside the chip", places({x}, false), "no: it is in mx25r64");
    check("none", places({FlashLayout{}}, false), "");

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("flashdump: all passed\n");
    return failed ? 1 : 0;
}

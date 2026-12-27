// What a flash will hold (src/editor/flashlayout.hpp): overlaps, room and
// erase sectors checked, and drawn; what bitstreams, partitions and
// programming commands say of it (flashparts.hpp); a project's found in its
// files (flashfind.hpp); and how full the linker's regions are
// (regionuse.hpp: tests/flashlayout has a small Arm program's maps, by GNU
// ld 2.47 and LLD 22, and what both said of one too big is below).
#include <unistd.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "elf.hpp"
#include "flash.hpp"
#include "flashfind.hpp"
#include "flashlayout.hpp"
#include "flashparts.hpp"
#include "memmap.hpp"
#include "regionuse.hpp"
#include "sizemap.hpp"

using namespace blit;

namespace {

int failed = 0;
void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failed;
    std::fprintf(stderr, "FAIL %s\n  got  %s\n  want %s\n", what.c_str(), got.c_str(), want.c_str());
}
std::string file(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    if (!f) check("reading " + path, "no", "yes");
    return s.str();
}
std::string said(const std::vector<FlashIssue>& issues) {
    std::string out;
    for (const FlashIssue& i : issues) out += (out.empty() ? "" : " | ") + std::to_string(i.severity) + " " + i.text;
    return out;
}
std::string said(const std::vector<FlashWrite>& writes) {
    std::string out;
    for (const FlashWrite& w : writes)
        out += (out.empty() ? "" : " | ") + std::to_string(w.line) + " " + w.tool + " " + w.file + "@" + (w.follows ? "next" : w.known ? mem_hex(w.offset) : "?") + (w.down ? " down" : "") + (w.erase ? " " + mem_size(w.erase) : "");
    return out;
}
std::string said(const FlashLayout& l) {
    std::string out = l.name + " " + mem_size(l.size) + (l.mapped ? " at " + mem_hex(l.base) : "") + (l.erase.empty() ? "" : " by " + mem_size(l.erase[0].size));
    for (const FlashSlot& s : l.slots) out += " | " + s.name + (s.program ? "* " : " ") + mem_hex(s.at) + "+" + mem_size(s.size) + (s.what.empty() ? "" : " \"" + s.what + "\"") + ":" + std::to_string(s.line);
    return out;
}
std::string pieces(const FlashLayout& l) {
    std::string out;
    for (const FlashPiece& p : l.pieces) out += (out.empty() ? "" : " | ") + p.name + " " + mem_hex(p.at) + "+" + mem_size(p.size) + (p.what.empty() ? "" : " " + p.what);
    return out;
}
std::string said(const std::vector<RegionUse>& regions) {
    std::string out;
    for (const RegionUse& r : regions) out += (out.empty() ? "" : " | ") + r.name + " " + std::to_string(r.used) + "/" + std::to_string(r.length) + (r.room ? " room " + std::to_string(r.room) : "") + (r.over ? " over " + std::to_string(r.over) : "");
    return out;
}
std::string said(const std::vector<RegionWarning>& warnings) {
    std::string out;
    for (const RegionWarning& w : warnings) out += (out.empty() ? "" : " | ") + std::to_string(w.severity) + " " + w.text;
    return out;
}

FlashLayout flash(u64 size, u64 sector = 0) {
    FlashLayout l;
    l.name = "flash", l.source = "a test", l.size = size;
    if (sector) l.erase = {{0, sector, size / sector}};
    return l;
}
FlashPiece piece(const std::string& name, u64 at, u64 size, bool program = false) {
    FlashPiece p;
    p.name = name, p.path = "/p/" + name, p.at = at, p.size = size, p.program = program;
    return p;
}
FlashSlot slot(const std::string& name, u64 at, u64 size, bool program = false) {
    FlashSlot s;
    s.name = name, s.at = at, s.size = size, s.program = program;
    return s;
}

void checks() {
    FlashLayout l = flash(16 << 20, 64 << 10);
    l.pieces = {piece("top.bin", 0, 0x20fd0), piece("fw.bin", 0x20000, 0x8000)};
    check("a bitstream over the firmware", said(flash_check(l, 90)), "1 top.bin and fw.bin overlap: 4K from 0x00020000. top.bin ends at 0x00020FCF, and fw.bin starts at 0x00020000: the first free place after it is 0x00030000");
    l.pieces[1].at = 0x21000;
    check("in one sector", said(flash_check(l, 90)), "2 top.bin and fw.bin share an erase sector (64K at 0x00020000): writing one erases a part of the other. 0x00030000 is the next sector");
    l.together = true;
    check("written as one", said(flash_check(l, 90)), "");
    l.together = false, l.pieces[1].at = 0x30000;
    check("in the next sector", said(flash_check(l, 90)), "");
    l.pieces[1].at = 0xffc000;
    check("past the end", said(flash_check(l, 90)), "1 fw.bin ends at 0x01003FFF, past the end of the flash (16M): 16K too much");
    // (Three: the first over both.)
    l.pieces = {piece("a", 0, 0x300), piece("b", 0x100, 0x100), piece("c", 0x200, 0x100)};
    l.erase.clear();
    check("one over two", std::to_string(flash_check(l, 90).size()), "2");
    l.pieces = {piece("a", 0, 0x100), piece("b", 0x100, 0)};
    check("nothing in one", said(flash_check(l, 90)), "");

    l = flash(4 << 20, 4096);
    l.slots = {slot("nvs", 0x9000, 0x6000), slot("factory", 0x10000, 0x100000, true), slot("storage", 0x100000, 0x10000)};
    l.pieces = {piece("app.bin", 0x10000, 0x80000, true)};
    check("partitions over each other", said(flash_check(l, 90)), "1 The partitions factory and storage overlap: 64K from 0x00100000");
    l.slots[2].at = 0x3f8000;
    check("a partition past the end", said(flash_check(l, 90)), "1 The partition storage ends at 0x00407FFF, past the end of the flash (4M)");
    l.slots[2] = slot("ota_1", 0x110000, 0x40000, true);
    l.update = 0x80000, l.update_name = "app.bin";
    check("an update that does not fit", said(flash_check(l, 90)), "2 app.bin (512K) does not fit ota_1 (256K): an update cannot be written there");
    l.update = 0, l.pieces[0].size = 0xf0000;
    check("nearly full", said(flash_check(l, 90)), "2 app.bin fills 93% of factory: 64K left of 1M");
    check("no limit", said(flash_check(l, 0)), "");
    l.pieces[0].size = 0x100010;
    check("too big for its partition", said(flash_check(l, 90)), "1 app.bin does not fit factory: 1M in 1M, 16 bytes too much");
    l.pieces[0].size = 0x1000, l.pieces[0].at = 0x11000;
    check("not where its partition starts", said(flash_check(l, 90)), "1 app.bin is written at 0x00011000, inside factory and not at its start (0x00010000): it is not looked for there");
    l.pieces[0].at = 0x8000, l.pieces[0].size = 0x1800;
    check("into the next partition", said(flash_check(l, 90)), "1 app.bin runs into nvs: it ends at 0x000097FF, and nvs starts at 0x00009000");
    l.pieces[0] = piece("app.bin", 0x10000, 0x100000 - 16, true), l.slots[1].tail = 48;
    check("over a trailer", said(flash_check(l, 0)), "1 app.bin runs into the last 48 bytes of factory, which are the bootloader's own");

    l = flash(1 << 20);
    l.mapped = true, l.base = 0x08000000;
    l.slots = {slot("boot", 0, 0x8000), slot("app", 0x8000, 0x40000, true)};
    l.pieces = {piece("fw.elf", 0x8000, 0x1000, true)};
    l.regions = {{"FLASH", 0x08008000, 0x40000, 0x1000, "/p/fw.ld", 3}, {"RAM", 0x20000000, 0x10000, 0, "", 0}};
    check("a script that says the same", said(flash_check(l, 90)), "");
    l.regions[0].length = 0xf8000;
    check("a script that says more", said(flash_check(l, 90)), "2 The linker script gives FLASH 992K from 0x08008000, past the end of app (0x08048000): a program that grows too big is linked all the same");
    l.pieces[0].linked_known = true, l.pieces[0].linked = 0x08000000, l.regions.clear();
    check("linked for elsewhere", said(flash_check(l, 90)), "1 fw.elf is linked to run from 0x08000000, and is written where the processor reads 0x08008000");
}

void drawn() {
    FlashLayout l = flash(1 << 20, 64 << 10);
    l.pieces = {piece("top.bin", 0, 0x20fd0), piece("my fw.bin", 0x20000, 0x8000)};
    l.pieces[0].what = "bitstream, Lattice \"iCE40\"", l.pieces[1].file = "/p/Makefile", l.pieces[1].line = 7;
    const std::vector<FlashIssue> issues = flash_check(l, 90);
    const std::string text = flash_memmap(l, issues);
    const MemMap m = memmap_parse(text);
    check("the map's text is read", m.problems.empty() ? "" : m.problems[0].text, "");
    const MemPlan plan = memmap_plan(m);
    check("says what the flash's checks say", std::to_string(plan.problems.size()) + " " + (plan.problems.empty() ? "" : plan.problems[0].text), "1 " + issues[0].text);
    check("and is the same written again", said(FlashLayout{}) + memmap_text(memmap_parse(memmap_text(m))), said(FlashLayout{}) + memmap_text(m));
    size_t over = 0;
    for (const MemSpan& s : plan.regions[0].spans) over += s.kind == MemSpan::kOverlap;
    check("the overlap drawn", std::to_string(over), "1");
    const DiagramPage page = flash_page({l}, 90, "/p");
    std::string of;
    for (const DiagramNode& n : page.nodes)
        if (n.file == "/p/Makefile") of += n.id + ":" + std::to_string(n.line) + " ";
    check("a box goes to who says it", of, "s:my_fw.bin:7 ");
    check("the heading", page.heading, "Flash layout: 1 thing that cannot work");
    // Partitions: a region each, and what is in none in one of its own.
    l.slots = {slot("a b", 0x40000, 0x10000)};
    check("in no partition", std::to_string(memmap_plan(memmap_parse(flash_memmap(l, {}))).regions.size()), "3");
}

void parts() {
    auto number = [](const char* s) {
        u64 v = 0;
        return flash_number(s, &v) ? std::to_string(v) : std::string("no");
    };
    check("numbers", number("0x100000") + " " + number("1M") + " " + number("64k") + " " + number("4MB") + " " + number("12") + " " + number("0x") + " " + number("fw") + " " + number("99999999999999999999") + " " + number("99999999999999M"),
          "1048576 1048576 65536 4194304 12 no no no no");

    auto bits = [](const std::string& b) {
        const Bitstream x = bitstream_of(b);
        return std::string(x.family) + " " + x.part + " " + std::to_string(x.header);
    };
    using namespace std::string_literals;
    const std::string bit = "\0\x09\x0f\xf0\x0f\xf0\x0f\xf0\x0f\xf0\0\0\x01"s + "a\0\x05top;\0"s + "b\0\x0c""7a35tcpg236\0"s + "c\0\x0b""2026/12/23\0"s + "d\0\x09""12:00:00\0"s + "e\0\0\0\x08"s;
    check("AMD's .bit", bits(bit + "\xFF\xFF\xFF\xFF\xAA\x99\x55\x66"), "AMD (Xilinx) 7a35tcpg236 " + std::to_string(bit.size()));
    check("its .bin", bits(std::string(32, '\xFF') + "\xAA\x99\x55\x66"), "AMD (Xilinx)  0");
    check("a .bit cut short", bits(bit.substr(0, 20) + "\xAA\x99\x55\x66"), "AMD (Xilinx)  0");
    check("iCE40", bits("\xFF\0\0\xFF\x7E\xAA\x99\x7E\x51\0"s), "Lattice iCE40  0");
    check("ECP5", bits("\xFF\0Part: LFE5U-25F-6CABGA381\0\xFF\xFF\xBD\xB3"s), "Lattice LFE5U-25F-6CABGA381 0");
    check("a program", bits("\x13\x05\xa0\0"s), "  0");

    // Zephyr's, as its build writes it, before 4.4 and after.
    const std::string before = R"(/dts-v1/;
/ {
	soc {
		flash0: flash@0 { /* in zephyr/dts/arm/nordic/nrf52840.dtsi:448 */
			compatible = "soc-nv-flash";
			erase-block-size = < 0x1000 >;
			reg = < 0x0 0x100000 >; /* in "a.dts;1" */
			partitions {
				compatible = "fixed-partitions";
				#address-cells = < 0x1 >;
				boot_partition: partition@0 {
					label = "mcuboot";
					reg = < 0x0 0xc000 >;
				};
				slot0_partition: partition@c000 {
					label = "image-0";
					reg = < 0xc000 0x76000 >;
				};
				gone: partition@82000 { reg = < 0x82000 0x1000 >; status = "disabled"; };
			};
		};
		spi { mx25r64: mx25r6435f@0 { reg = < 0x0 >; size = < 0x4000000 >;
			partitions { compatible = "fixed-partitions"; slot1_partition: partition@0 { reg = < 0x0 0x76000 >; }; }; }; };
	};
};
)";
    std::string all;
    for (const FlashLayout& l : flash_from_devicetree(before, "/b/zephyr.dts")) all += said(l) + "\n";
    check("a devicetree", all, "flash0 1M at 0x00000000 by 4K | boot_partition 0x00000000+48K \"mcuboot\":11 | slot0_partition* 0x0000C000+472K \"image-0\":15\nmx25r64 8M | slot1_partition* 0x00000000+472K:23\n");
    const std::string after = R"(/ { flash1: flash@10000000 { reg = <0x10000000 0x40000>;
 storage_partition: partition@3e000 { compatible = "zephyr,mapped-partition"; reg = <0x3e000 0x2000>; };
 slot0_partition: partition@0 { compatible = "zephyr,mapped-partition"; reg = <0x0 0x10000>; }; }; };)";
    all.clear();
    for (const FlashLayout& l : flash_from_devicetree(after, "z.dts")) all += said(l) + "\n";
    check("mapped partitions with no group", all, "flash1 256K at 0x10000000 | storage_partition 0x0003E000+8K:2 | slot0_partition* 0x00000000+64K:3\n");
    check("one cut short", std::to_string(flash_from_devicetree(before.substr(0, 420), "z").size()), "1");

    const std::string yml = R"(app:
  address: 0xc200
  end_address: 0x80000
  region: flash_primary
  size: 0x73e00
external_flash:
  address: 0x76000
  region: external_flash
  size: 0x78a000
mcuboot:
  address: 0x0
  region: flash_primary
  size: 0xc000
mcuboot_pad:
  address: 0xc000
  region: flash_primary
  size: 0x200
mcuboot_primary:
  address: 0xc000
  orig_span: &id001
  - mcuboot_pad
  - app
  region: flash_primary
  size: 0x74000
  span: *id001
sram_primary:
  address: 0x20000000
  region: sram_primary
  size: 0x40000
)";
    all.clear();
    for (const FlashLayout& l : flash_from_partitions_yml(yml, "partitions.yml")) all += said(l) + "\n";
    check("the partition manager's", all, "external_flash 0 | external_flash 0x00076000+7720K:6\nflash_primary 0 | mcuboot 0x00000000+48K:10 | mcuboot_primary* 0x0000C000+464K \"mcuboot_pad, app\":18\n");
}

void commands() {
    const std::string make = R"(PROJ = blinky
FW_AT ?= 1M   # after the bitstream
FW_AT = 0x20000
ICEPROG := /opt/oss/bin/iceprog

%.bin: %.asc
	icepack $< $@
prog: build/$(PROJ).bin
	$(ICEPROG) $<
prog_fw: fw.bin top.bin
	@$(ICEPROG) -i 4 \
	    -o $(FW_AT) $<
both: ; iceprog -o1M a.bin && iceprog -S b.bin; iceprog -r back.bin
odd:
	iceprog -o $(shell cat at) c.bin
# iceprog no.bin
)";
    check("a Makefile's", said(flash_writes(make, true)), "9 iceprog build/blinky.bin@0x00000000 64K | 11 iceprog fw.bin@0x00020000 4K | 13 iceprog a.bin@0x00100000 64K | 15 iceprog c.bin@? 64K");
    const std::string sh = R"(#!/bin/sh
OUT=build AT=0x10000
OUT="build dir"
AT=${1:-0x300000}
python -m esptool --chip esp32s3 -p /dev/ttyACM0 write_flash --flash_mode dio 0x0 "$OUT/bootloader.bin" 0x10000 "${OUT}/app.bin"
openFPGALoader -b arty top.bit
openFPGALoader -b arty -f top.bit
openFPGALoader -b arty -f -o 0x400000 fw.bin
st-flash --reset write fw.bin 0x08008000
dfu-util -a 0 -s 0x08004000:leave -D fw.bin
ecpprog -o 2M fw.bin
)";
    check("a script's", said(flash_writes(sh, false)),
          "5 esptool build dir/bootloader.bin@0x00000000 4K | 5 esptool build dir/app.bin@0x00010000 4K | 7 openFPGALoader top.bit@0x00000000 64K | 8 openFPGALoader fw.bin@0x00400000 64K | 9 st-flash fw.bin@0x08008000 | 10 dfu-util fw.bin@0x08004000 | 11 ecpprog fw.bin@0x00200000 64K");
    const std::string tcl = R"(set fw_at 0x00200000
write_cfgmem -force -format mcs -size 16 -interface SPIx4 \
    -loadbit "up 0x0 impl/top.bit up 800000 golden.bit" -loaddata "up $fw_at fw/fw.bin more.bin" impl/top.mcs
write_cfgmem -format bin -size 4 -loaddata {down 0x3fffff table.bin} t.bin
)";
    const std::vector<FlashWrite> w = flash_writes_tcl(tcl);
    check("Vivado's", said(w), "2 write_cfgmem impl/top.bit@0x00000000 | 2 write_cfgmem golden.bit@0x00800000 | 2 write_cfgmem fw/fw.bin@0x00200000 | 2 write_cfgmem more.bin@next | 4 write_cfgmem table.bin@0x003FFFFF down");
    check("its size", w.empty() ? "" : mem_words(w[0].flash_size), "16M");
}

void regions(const std::string& dir) {
    std::string why;
    const auto elf = Elf::read(file(dir + "/program.elf"), &why);
    check("the program is read", why, "");
    SizeTree gnu, lld;
    check("GNU ld's map", size_from_map(file(dir + "/gnu.map"), elf.get(), &gnu, &why) ? "" : why, "");
    check("LLD's map", size_from_map(file(dir + "/lld.map"), elf.get(), &lld, &why) ? "" : why, "");
    // (.heap takes all that is left of RAM: 844 bytes that nothing fills.)
    const std::string want = "FLASH 3936/4096 | RAM 2048/2048 room 844";
    const std::vector<RegionUse> of = regions_of_map(gnu);
    check("its regions", said(of), want);
    check("LLD's lists none", said(regions_of_map(lld)), "");
    check("so the script's", said(regions_of_script(lld, file(dir + "/board.ld"))), want);
    check("another script", said(regions_of_script(lld, "MEMORY { ROM (rx) : ORIGIN = 0, LENGTH = 64K }")), "");
    check("nearly full", said(region_warnings(of, 90)), "2 FLASH is 96% full: 160 bytes left of 4K");
    check("a lower limit", said(region_warnings(of, 50)), "2 FLASH is 96% full: 160 bytes left of 4K | 2 RAM is 58% full: 844 bytes left of 2K with the heap and the stack");
    check("none", said(region_warnings(of, 0)), "");

    // Room kept, in a region of just its size (an ESP32-S3's, as ESP-IDF 6.1
    // links it): full, and no fault of the program's.
    SizeTree kept;
    SizeNode section;
    section.name = ".rtc_reserved", section.size = 24, section.addr = 0x600fffe8, section.kind = SizeNode::kSection;
    kept.nodes = {SizeNode{}, section};
    const std::vector<RegionUse> rtc = regions_of_script(kept, "MEMORY { rtc_reserved_seg(RW) : ORIGIN = 0x600fffe8, LENGTH = 24 }");
    check("room kept", said(rtc), "rtc_reserved_seg 24/24 room 24");
    check("not said to be full", said(region_warnings(rtc, 90)), "");

    const std::string table = "Memory region         Used Size  Region Size  %age Used\n           FLASH:        5036 B         4 KB    122.95%\n             RAM:          2 KB         2 KB    100.00%\n";
    const std::string gnu_said = "ld: g5000.elf section `.text' will not fit in region `FLASH'\nld: region `FLASH' overflowed by 940 bytes\n";
    const std::string lld_said = "ld.lld: error: section '.text' will not fit in region 'FLASH': overflowed by 936 bytes\nld.lld: error: section '.data' will not fit in region 'FLASH': overflowed by 940 bytes\n";
    RegionUse flash_region;
    flash_region.name = "FLASH", flash_region.length = 4096;
    for (const std::string& log : {gnu_said, lld_said}) {
        check("an overflow", said(regions_of_output(log)), "FLASH 0/0 over 940");
        check("with the table", said(regions_of_output(log + table)), "FLASH 5036/4096 over 940 | RAM 2048/2048 room 2048");
        check("with the map", said(region_warnings(regions_joined({flash_region}, regions_of_output(log)), 90)), "1 FLASH is too small by 940 bytes: the program needs 4.9K, and it has 4K");
    }
    check("no region said", said(regions_of_output("overflowed by 3 bytes\nregion overflowed by 2\nregion ` overflowed by ")), "");
}

// A project's files, written into a folder of its own.
struct Project {
    std::filesystem::path root = std::filesystem::temp_directory_path() / ("blit-flash-" + std::to_string(::getpid()));
    Project() { std::filesystem::remove_all(root), std::filesystem::create_directories(root); }
    ~Project() { std::filesystem::remove_all(root); }
    Project(const Project&) = delete;
    Project& operator=(const Project&) = delete;
    void write(const std::string& name, const std::string& text) const {
        std::filesystem::create_directories((root / name).parent_path());
        std::ofstream(root / name, std::ios::binary) << text;
    }
    FlashLayout read(FlashAsk a) const {
        a.root = root.string();
        const std::vector<FlashLayout> all = flash_layouts(a, {});
        return all.empty() ? FlashLayout{} : all[0];
    }
};

std::string iced(size_t n) { return "\xFF\x7E\xAA\x99\x7E" + std::string(n - 5, 'x'); }
std::string amd(size_t n) { return std::string(4, '\xFF') + "\xAA\x99\x55\x66" + std::string(n - 8, 'x'); }

void found() {
    {
        const Project p;
        p.write("Makefile", "prog: top.bin\n\ticeprog $<\nfw: soft/fw.bin\n\ticeprog -o 0x20000 $<\nold:\n\ticeprog debug.bin\n");
        p.write("top.bin", iced(135100)), p.write("soft/fw.bin", std::string(9000, 'f'));
        const FlashLayout l = p.read({});
        check("a Lattice image", pieces(l), "top.bin 0x00000000+0x20FBC bitstream, Lattice iCE40 | fw.bin 0x00020000+0x2328");
        check("its overlap", said(flash_check(l, 90)), "1 top.bin and fw.bin overlap: 3.9K from 0x00020000. top.bin ends at 0x00020FBB, and fw.bin starts at 0x00020000: the first free place after it is 0x00030000");
        check("refused", flash_refused({l}).substr(0, 26), "top.bin and fw.bin overlap");
        check("what is not made", l.notes.empty() ? "" : l.notes[0].substr(l.notes[0].rfind('/')), "/debug.bin is not made yet");
    }
    {
        const Project p;
        p.write("flash.tcl", "write_cfgmem -format mcs -size 16 -loadbit {up 0x0 impl/top.bit} -loaddata {up 0x200000 fw.bin} top.mcs\n");
        p.write("impl/top.bit", amd(2192012)), p.write("fw.bin", std::string(4096, 'f'));
        check("a Xilinx image", said(flash_check(p.read({}), 90)), "1 top.bit and fw.bin overlap: 4K from 0x00200000. top.bit ends at 0x0021728B, and fw.bin starts at 0x00200000: the first free place after it is 0x0021728C");
    }
    {   // run.json's own, with room kept, and the board's bitstream beside it.
        const Project p;
        p.write("top.bit", amd(0x30000)), p.write("fw.bin", std::string(0x9000, 'f'));
        FlashAsk a;
        a.board.set = true, a.board.flash = "openfpgaloader", a.board.bitstream = "top.bit", a.board.flash_size = "4M", a.board.flash_mapped = "0x20000000";
        a.board.flash_parts = {{"firmware", "fw.bin", "0x20040000", "32K"}, {"settings", "", "0x3f0000", "64K"}};
        const FlashLayout l = p.read(a);
        check("run.json's", said(l) + " " + pieces(l), "flash 4M at 0x20000000 by 64K | firmware* 0x00040000+32K:0 | settings 0x003F0000+64K:0 firmware 0x00040000+36K | bitstream 0x00000000+192K bitstream, AMD (Xilinx)");
        check("too big for its room", said(flash_check(l, 90)), "1 firmware (fw.bin) does not fit firmware: 36K in 32K, 4K too much");
    }
    {   // ESP-IDF's, from its table as built (its rows: name, type, subtype, offset, size).
        const Project p;
        auto row = [](int type, int sub, u32 at, u32 size, std::string name) {
            std::string r = "\xAA\x50";
            r += static_cast<char>(type), r += static_cast<char>(sub);
            for (const u32 v : {at, size})
                for (int k = 0; k < 4; ++k) r += static_cast<char>(v >> (8 * k));
            name.resize(16);
            return r + name + std::string(4, '\0');
        };
        p.write("build/partition_table/partition-table.bin", row(1, 2, 0x9000, 0x6000, "nvs") + row(0, 0, 0x10000, 0x100000, "factory") + row(1, 0x82, 0x100000, 0x80000, "storage") + std::string(0x100, '\xFF'));
        p.write("build/bootloader/bootloader.bin", "\xE9" + std::string(0x5000, 'b')), p.write("build/app.bin", "\xE9" + std::string(0x40000, 'a'));
        p.write("build/flasher_args.json", R"({"write_flash_args": ["--flash_mode", "dio", "--flash_size", "4MB"], "flash_files": {"0x1000": "bootloader/bootloader.bin", "0x8000": "partition_table/partition-table.bin", "0x10000": "app.bin"}})");
        p.write("sdkconfig", "CONFIG_PARTITION_TABLE_CUSTOM=y\nCONFIG_PARTITION_TABLE_CUSTOM_FILENAME=\"partitions.csv\"\n");
        p.write("partitions.csv", "# Name, Type, SubType, Offset, Size\nnvs, data, nvs, 0x9000, 0x6000\nfactory, app, factory, 0x10000, 1M\nstorage, data, spiffs, 0x100000, 512K\n");
        FlashAsk a;
        a.elf = "build/app.elf";
        FlashLayout l = p.read(a);
        check("ESP-IDF's", said(l), "flash 4M by 4K | bootloader 0x00001000+28K \"up to the partition table\":0 | partition_table 0x00008000+4K \"the table itself\":0 | nvs 0x00009000+24K \"data, nvs\":2 | factory* 0x00010000+1M \"app, factory\":3 | storage 0x00100000+512K \"data, spiffs\":4");
        check("its partitions overlap", said(flash_check(l, 90)), "1 The partitions factory and storage overlap: 64K from 0x00100000");
        auto window = [](const char* name, u64 origin, u64 length) {
            RegionUse r;
            r.name = name, r.origin = origin, r.length = length;
            return r;
        };
        a.regions = {window("irom0_0_seg", 0x400D0020, 0x80000), window("drom0_0_seg", 0x3F400020, 0x40000), window("dram0_0_seg", 0x3FFB0000, 0x2C200)};
        l = p.read(a);
        check("more than the script allows", said(l.found), "2 factory has 1M, and the linker script lets a program fill 768K of it at most");
        p.write("build/bootloader/bootloader.bin", std::string(0x8000, 'b'));
        check("a bootloader over the table", said(flash_check(p.read(a), 0)).substr(0, 60), "1 bootloader (bootloader.bin) and table (partition-table.bin");
    }
    {   // Arduino's for an ESP32-S3: flash_args, and the table its core chose, beside the images (its core 3.3's files).
        const Project p;
        p.write("build/flash_args", "--flash-mode dio --flash-freq 80m --flash-size 16MB\n0x0 blinky.ino.bootloader.bin\n0x8000 blinky.ino.partitions.bin\n0xe000 boot_app0.bin\n0x10000 blinky.ino.bin\n");
        p.write("build/partitions.csv", "# Name,   Type, SubType, Offset,  Size, Flags\nnvs,      data, nvs,     0x9000,  0x5000,\notadata,  data, ota,     0xe000,  0x2000,\napp0,     app,  ota_0,   0x10000, 0x640000,\n"
                                        "app1,     app,  ota_1,   0x650000,0x640000,\nspiffs,   data, spiffs,  0xc90000,0x360000,\ncoredump, data, coredump,0xFF0000,0x10000,\n");
        p.write("build/blinky.ino.bootloader.bin", "\xE9" + std::string(0x4f00, 'b')), p.write("build/blinky.ino.partitions.bin", std::string(0xc00, 'p'));
        p.write("build/boot_app0.bin", std::string(0x2000, '0')), p.write("build/blinky.ino.bin", "\xE9" + std::string(0x50000, 'a'));
        FlashAsk a;
        a.elf = "build/blinky.ino.elf";
        const FlashLayout l = p.read(a);
        check("Arduino's: whose it is", l.source, "Arduino's build");
        check("Arduino's slots", said(l).substr(0, said(l).find(" 0x")), "flash 16M by 4K | bootloader");
        check("each of its own", said(l).find("app1") != std::string::npos && said(l).find("spiffs") != std::string::npos && said(l).find("coredump") != std::string::npos ? "yes" : said(l), "yes");
        check("nothing wrong with it", said(flash_check(l, 90)), "");
        FlashImage img;
        std::string name, why;
        check("its files, for esptool", esp_build_image((p.root / "build").string(), "build", &img, &name, &why) ? name + " " + img.parts[0].address + " " + img.parts[0].path + " " + img.parts.back().address + " " + img.parts.back().path : why,
              "flash_args 0x0 build/blinky.ino.bootloader.bin 0x10000 build/blinky.ino.bin");
        std::string options;
        for (const std::string& o : img.options) options += o + " ";
        check("and its options", options, "--flash-mode dio --flash-freq 80m --flash-size 16MB ");
        check("nothing in it", esp_flash_args("--flash-mode dio\n", "build", &img, &why) ? "read" : why, "flash_args names no files");
    }
    {   // Zephyr's with MCUboot: Intel HEX, addressed as the processor sees it.
        const Project p;
        p.write("build/app/zephyr/zephyr.dts", "/ { flash0: flash@8000000 { reg = <0x8000000 0x20000>; erase-block-size = <0x800>; partitions { compatible = \"fixed-partitions\"; boot_partition: partition@0 { reg = <0 0x4000>; }; "
                                               "slot0_partition: partition@4000 { reg = <0x4000 0x100>; }; slot1_partition: partition@4100 { reg = <0x4100 0x20>; }; }; }; };");
        p.write("build/app/zephyr/zephyr.signed.bin", std::string(0xe0, 's'));
        p.write("build/mcuboot/zephyr/zephyr.hex", ":020000040800F2\n:0400000001020304F2\n:00000001FF\n");
        const FlashLayout l = p.read({});
        check("Zephyr's", pieces(l), "bootloader 0x00000000+4 | program 0x00004000+224");
        check("checked", said(flash_check(l, 0)), "1 program (zephyr.signed.bin) runs into the last 48 bytes of slot0_partition, which are the bootloader's own | 2 zephyr.signed.bin (224 bytes) does not fit slot1_partition (32 bytes): an update cannot be written there");
    }
}

}  // namespace

int main(int argc, char** argv) {
    checks();
    drawn();
    parts();
    commands();
    if (argc > 1) {
        regions(argv[1]);
        // The first bytes of ones Project IceStorm and Project Trellis made.
        check("icepack's", std::string(bitstream_of(file(std::string(argv[1]) + "/ice40.head")).family), "Lattice iCE40");
        const Bitstream e = bitstream_of(file(std::string(argv[1]) + "/ecp5.head"));
        check("ecppack's", std::string(e.family) + " " + e.part, "Lattice LFE5U-25F-6CABGA381");
    }
    found();
    std::fprintf(stderr, failed ? "%d failed\n" : "ok\n", failed);
    return failed ? 1 : 0;
}

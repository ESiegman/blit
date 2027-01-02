// "Flash the board": the board of the run configuration the Run button
// runs (else the first that has one) flashed with its tool (flash.hpp's
// table), its build run first, the image found and hashed on a worker
// (here or on the project's machine: files read there), then the tool run
// as a task of kind "flash" (or "program", an FPGA) in the build's output
// terminal, so that its progress and what it came to show on the Run
// button and the configuration's row. A flash of an image (with the same
// tool, probe and target) that went well last time is not run again unless
// asked ("Flash anyway"), for as long as blit runs; a failed or stopped one
// is never remembered as done. What was flashed is remembered by the probe
// (the chip), whichever configuration flashed it: another configuration's
// flash through it replaces it, and anything else that writes the chip
// (Board actions' erase, a debugger's load, another flash task) forgets it.
// Before a flash is skipped, or only its changed sectors written, the chip
// is read back where the tool can (its first 16 bytes): one that does not
// hold what blit flashed last (erased, or flashed from elsewhere) is
// flashed whole. An FPGA's SRAM load is always run (it is gone with the
// board's power, which blit does not see).
//
// A project on another machine whose boards are plugged into this one
// (flash = "here" in its .blit/sync.toml, artifactsync.hpp): its image is
// chosen there, where the build is, then it and the files the rules name
// are brought up to date in the folder here, and the tool is run here, in
// that folder. One that could not be fetched as it is there now is not
// flashed, so what the folder had of an earlier build never is.
#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <unordered_map>
#include <unordered_set>

#include "appflash.hpp"
#include "artifactsync.hpp"
#include "boardactions.hpp"
#include "build.hpp"
#include "engine.hpp"
#include "espparts.hpp"
#include "boardcmd.hpp"
#include "esptools.hpp"
#include "flash.hpp"
#include "flashfind.hpp"
#include "fpgaboards.hpp"
#include "fsio.hpp"
#include "missing.hpp"
#include "probes.hpp"
#include "remote.hpp"
#include "secboot.hpp"
#include "strutil.hpp"
#include "trust.hpp"
#include "usb.hpp"
#include "zephyrproj.hpp"

namespace blit {

namespace {

// What a chip was last flashed with, well, by blit: the flash's key (the
// image's hash and plan.same), its target (plan.target: the same tool,
// probe, target and mode), and what that put into its flash, for the next
// flash to write only the sectors that changed.
struct FlashRecord {
    std::string key, target;
    std::shared_ptr<const FlashContents> contents;
};
using FlashRecords = std::unordered_map<std::string, FlashRecord>;  // by chip: the machine and plan.device

}  // namespace

// What the worker found: the task to run, or why there is none.
struct FlashPrepared {
    std::string root, at_root;  // the project's folder, and the one its tool runs in (prepare's)
    std::string device, row, key, target, why;  // (device: the machine and the probe, what the flash is remembered by; row: the configuration's task_key)
    bool stale = false;                // the chip, read back, no longer held what blit flashed last: forgotten, flashed whole
    // (An ESP-IDF build whose first boot burns eFuses: what, asked first;
    // for good, refused unless the board allows it. burns_key: the chip and
    // what its sdkconfig asks, asked once a run.)
    std::string burns, burns_key, who;
    bool burns_for_good = false;
    bool keep = false, force = false;  // a write that stays (not an SRAM load); run whatever was last flashed
    bool into_flash = false;           // an FPGA's configuration flash written ("Program the FPGA's flash": asked first)
    std::string wrong;                 // what cannot work about what the flash will hold (flashlayout.hpp): asked first
    std::string shown;                 // (its command, as the question shows it)
    BuildTask task;
    // What the image puts into the flash (an ELF's loads, a .bin at its
    // address), kept once it has been flashed well, for the next flash to
    // write only the sectors that changed; and what this one writes, said
    // after its summary ("2 of 16 sectors written, 14 unchanged").
    std::shared_ptr<const FlashContents> contents;
    std::string note;
    std::string elf;      // the ELF whose program it flashes ("" none: an FPGA's bitstream)
    std::string fetched;  // what was fetched for it, in words ("": nothing)
    bool wants = false;   // the chip is to be read first, and the device was not borrowed: prepared again once it is
};

namespace {

constexpr const char* kLeft = "Not flashed: another folder was opened meanwhile";

// The folder of the configuration's ELF (else "build"), where ESP-IDF's
// build writes flasher_args.json beside it.
std::string elf_of(const std::string& root, const BuildTask& c) {
    const Board& b = c.board;
    if (!b.elf.empty()) return b.elf;
    if (c.program.starts_with(root + "/")) return c.program.substr(root.size() + 1);
    return c.program;
}
std::string esp_args_dir(const std::string& elf) {
    const size_t slash = elf.rfind('/');
    return slash != std::string::npos ? elf.substr(0, slash) : "build";
}

// An FPGA's programmer (openFPGALoader, Vivado): a bitstream, into SRAM unless its flash is asked for.
bool fpga_tool(const std::string& tool) {
    const FlashTool* t = flash_tool(tool);
    return t && t->kind == "program";
}

// A path without its image's extension ("build/blinky.elf": "build/blinky").
std::string stem_of(const std::string& path) {
    const size_t slash = path.rfind('/'), dot = path.rfind('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return path;
    const std::string_view ext = std::string_view(path).substr(dot);
    return ext == ".elf" || ext == ".bin" || ext == ".uf2" || ext == ".hex" || ext == ".dfu" ? path.substr(0, dot) : path;
}

// The folder of the configuration's ELF, and those above it in the
// project, for a Pico SDK build's CMakeCache.txt (its platform; "" none).
std::string pico_build(const std::string& root, const std::string& elf) {
    std::string dir = esp_args_dir(elf);
    for (int up = 0; up < 4 && !dir.empty(); ++up) {
        std::string text;
        if (fs_read(root + "/" + dir + "/CMakeCache.txt", &text, 1u << 20)) return pico_platform(text);
        const size_t slash = dir.rfind('/');
        dir = slash == std::string::npos ? std::string() : dir.substr(0, slash);
    }
    return {};
}

// What a board flashes (a worker's call: files read, here or there).
bool find_image(const std::string& root, const BuildTask& c, const std::string& tool, FlashImage* img, std::string* why) {
    const Board& b = c.board;
    if (tool == "pgrcmd") {  // (its chain file names the bitstream)
        const std::string xcf = !b.flash_xcf.empty() ? b.flash_xcf : newest_made(root, {".xcf"});
        if (xcf.empty()) return *why = "No chain file for pgrcmd: the board's flash.xcf, or an .xcf under the folder", false;
        img->parts.push_back({{}, xcf});
        return true;
    }
    if (tool == "xsdb") {  // (its script does)
        if (b.flash_script.empty()) return *why = "No script for xsdb: the board's flash.script, a .tcl that programs the FPGA", false;
        img->parts.push_back({{}, b.flash_script});
        return true;
    }
    if (fpga_tool(tool)) {
        const std::string bit = !b.bitstream.empty() ? b.bitstream : newest_made(root, std::vector<std::string>(kFpgaBitstreams.begin(), kFpgaBitstreams.end()));
        if (bit.empty()) return *why = "No bitstream to load: the board's bitstream, or one the build made (.bit, .bin, .fs, .sof)", false;
        img->parts.push_back({{}, bit});
        return true;
    }
    std::string elf = elf_of(root, c);
    // ESP-IDF's and Arduino's: the files and addresses the build wrote beside the ELF.
    const bool esp = tool == "esptool" || (tool == "openocd" && (b.probe_kind.starts_with("esp-") || b.chip.starts_with("esp") || b.chip.starts_with("ESP")));
    if (esp) {
        const std::string dir = esp_args_dir(elf);
        std::string name;
        if (esp_build_image(root + "/" + dir, dir, img, &name, why)) return true;
        if (!why->empty()) return false;
    }
    if (elf.empty()) return *why = (c.firmware.empty() ? c.name : c.firmware) + "'s board has no image to flash (its elf)", false;
    // The file the tool writes, of its kind, beside the ELF the build made
    // (the Pico SDK writes NAME.uf2, NAME.bin and NAME.hex beside NAME.elf:
    // pico-sdk 2.3.1 src/cmake/on_device.cmake, pico_add_extra_outputs, line
    // 73); and a configuration's program named without its .elf (as one
    // made for a folder is: "build/blinky"), the .elf beside it.
    auto there = [&](const std::string& path) { return fs_kind(root + "/" + path) == 1; };
    if (stem_of(elf) == elf && !there(elf)) {
        if (there(elf + ".elf")) elf += ".elf";
        else if (there(elf + ".uf2")) elf += ".uf2";
    }
    if (tool == "uf2" && !elf.ends_with(".uf2")) {
        const std::string uf2 = stem_of(elf) + ".uf2";
        if (!there(uf2)) return *why = "No " + uf2 + " to copy to the board", false;
        elf = uf2;
    }
    // ST's DFU boot ROM is DfuSe, which writes a .bin at an address: with
    // none said, where the ELF beside it loads first, as objcopy -O binary
    // starts the .bin there (an STM32's flash, 0x08000000 on most).
    const bool st_rom = tool == "dfu-util" && board_dfuse(board_by_dfu(b));
    std::string address = b.flash_address;
    if (tool == "teensy_loader_cli" && !elf.ends_with(".hex")) {
        const std::string hex = stem_of(elf) + ".hex";
        if (!there(hex)) return *why = "teensy_loader_cli writes a .hex: no " + hex + " beside " + elf + " (the build's objcopy -O ihex makes it)", false;
        elf = hex;
    }
    // (bossac writes a .bin too, at its place in the flash.)
    if ((tool == "dfu-util" && !elf.ends_with(".bin") && !elf.ends_with(".dfu")) || (tool == "bossac" && !elf.ends_with(".bin"))) {
        const std::string takes = tool == "bossac" ? "bossac writes a .bin" : "dfu-util writes a .bin";
        const std::string bin = stem_of(elf) + ".bin";
        std::string bytes;
        std::vector<std::pair<u64, std::string_view>> loads;
        const bool loaded = fs_read(root + "/" + elf, &bytes, 64u << 20) && elf_loads(bytes, &loads) && !loads.empty();
        u64 lowest = ~0ull, highest = 0;
        for (const auto& [at, data] : loads) lowest = std::min(lowest, at), highest = std::max(highest, at + data.size());
        // (No .bin beside it, or one older than it (not the build's: made
        // from an ELF before this one): made here from the ELF's loads, as
        // objcopy -O binary makes it, its gaps 0xff, erased flash's.)
        std::error_code ec;
        const bool local = !is_remote(root);
        const bool stale = local && there(bin) && there(elf) && file_stamp(root + "/" + bin) < file_stamp(root + "/" + elf);
        if (!there(bin) || stale) {
            if (!local || !loaded) return *why = takes + (tool == "bossac" ? "" : " or a .dfu") + ": no " + bin + " beside " + elf, false;
            if (highest - lowest > (16u << 20)) {
                char span[64];
                std::snprintf(span, sizeof span, "0x%08llx to 0x%08llx", static_cast<unsigned long long>(lowest), static_cast<unsigned long long>(highest));
                return *why = takes + ", and " + elf + "'s loads are too far apart for one (" + span + "): the build's objcopy -O binary makes " + bin, false;
            }
            std::string image(highest - lowest, '\xff');
            for (const auto& [at, data] : loads) image.replace(at - lowest, data.size(), data);
            std::string err;
            if (!fs_write(root + "/" + bin, image, &err)) return *why = "Cannot write " + bin + " from " + elf + ": " + err, false;
        }
        if ((st_rom || tool == "bossac") && address.empty() && loaded) {
            char a[24];
            std::snprintf(a, sizeof a, "0x%08llx", static_cast<unsigned long long>(lowest));
            address = a;
        }
        elf = bin;
    }
    // (A .bin's address: esptool's are flasher_args.json's; picotool's is
    // the start of flash unless said; dfu-util's a DfuSe device's alone.)
    const bool bin = elf.ends_with(".bin");
    if (bin && address.empty() && ((tool != "esptool" && tool != "picotool" && tool != "dfu-util" && tool != "wchisp" && tool != "avrdude") || st_rom))
        return *why = elf + " is a .bin: the board's flash.address says where it goes", false;
    img->parts.push_back({bin ? address : std::string(), elf});
    if (tool == "west" && !b.west.build.empty()) {  // (sysbuild's other images, flashed with it: MCUboot)
        std::string text, host, base;
        if (!split_remote(root, &host, &base)) base = root;
        if (fs_read(root + "/" + b.west.build + "/domains.yaml", &text, 1u << 20))
            for (const auto& [name, dir] : zephyr_domains(text).images)
                if (dir.starts_with(base + "/"))
                    if (const std::string other = dir.substr(base.size() + 1) + "/zephyr/zephyr.elf"; other != elf && there(other)) img->parts.push_back({{}, other});
    }
    return true;
}

std::string hex(u64 v) {
    char b[24];
    std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(v));
    return b;
}

// The sectors that changed since the last flash of the board (`was`, with
// `was_key`: the same tool, probe and target), written as .bin files in the
// project's .blit/flash/ (where the tool runs), and the plan that writes
// only those; false (and the whole image flashed) when it cannot be done.
bool sector_plan(const std::string& root, const BuildTask& c, const std::string& tool, const std::string& program, const FlashContents& now, const FlashContents& was,
                 FlashPlan* plan, std::string* note) {
    const std::vector<FlashSpan> layout = flash_sectors(c.board);
    if (layout.empty()) return false;
    const SectorDiff d = flash_sector_diff(was, now, layout);
    if (!d.why.empty() || !d.changed || !d.same) return false;  // (none changed is the unchanged image's; all changed, a whole flash)
    std::string why;
    if (!fs_mkdirs(root + "/.blit/flash", &why)) return false;
    (void)fs_write(root + "/.blit/flash/.gitignore", "*\n", &why);  // (what is written for a flash is no part of the project)
    FlashImage img;
    img.sectors = true;
    for (const auto& [addr, bytes] : d.runs) {
        char name[48], at[24];
        std::snprintf(name, sizeof name, ".blit/flash/sectors-%08llx.bin", static_cast<unsigned long long>(addr));
        std::snprintf(at, sizeof at, "0x%08llx", static_cast<unsigned long long>(addr));
        if (!fs_write(root + "/" + name, bytes, &why)) return false;
        img.parts.push_back({at, name});
    }
    FlashPlan p = flash_plan(c.board, tool, program, img, FlashMode::kFlash);
    if (!p.why.empty()) return false;
    *plan = std::move(p);
    const u32 all = d.changed + d.same;
    *note = std::to_string(d.changed) + " of " + std::to_string(all) + (all == 1 ? " sector" : " sectors") + " written, " + std::to_string(d.same) + " unchanged";
    return true;
}

// What the first boot of an ESP-IDF build flashed burns into the chip's
// eFuses, as its sdkconfig asks (secure boot, flash encryption): in words,
// "" none (or the chip's eFuses, read with espefuse, have it already); key:
// the chip and what the sdkconfig asks, which `asked` holds once it has
// been asked and answered this run. (A worker's call.)
void esp_burns(const std::string& root, const std::string& at_root, const BuildTask& c, const std::string& device, const std::unordered_set<std::string>& asked, bool lent, FlashPrepared* p) {
    std::string sdk;
    const std::string dir = esp_args_dir(elf_of(root, c));
    const size_t up = dir.rfind('/');
    if (!(up != std::string::npos && fs_read(root + "/" + dir.substr(0, up) + "/sdkconfig", &sdk, 1u << 20)) && !fs_read(root + "/sdkconfig", &sdk, 1u << 20)) return;
    SecInputs in;
    in.sdkconfig = sdk;
    in.chip = sdkconfig_value(sdk, "CONFIG_IDF_TARGET");
    in.key_path = sdkconfig_value(sdk, "CONFIG_SECURE_BOOT_SIGNING_KEY");
    bool for_good = false;
    const std::string asks = secboot_flash_effect(secboot_check(in), in, &for_good);
    if (asks.empty()) return;
    p->burns_key = device + "\n" + asks;
    if (asked.contains(p->burns_key)) return;
    // (The eFuses as they are: a chip with them burnt already is flashed as
    // any other. Only on the board's own port: espefuse looking through
    // every port for one would reset whatever else is plugged in.)
    if (!c.board.port.empty()) {
        if (!lent) return void(p->wants = true);
        Board b = c.board;
        if (!in.chip.empty()) b.chip = in.chip;
        if (b.chip.empty()) b.chip = "esp32";
        const std::string cmd = board_prelude(b) + esp_efuse_command(b, "summary");
        std::string out;
        if (fs_run(at_root, cmd, &out, 30'000)) {
            in.efuses = parse_efuses(out);
            in.efuses_read = !in.efuses.empty();
        }
    }
    p->burns = in.efuses_read ? secboot_flash_effect(secboot_check(in), in, &for_good) : asks;
    p->burns_for_good = !p->burns.empty() && for_good;
}

// The port of a finder's board that says none, where its tool needs one.
void port_found(BuildTask* c, std::string_view tool) {
    if (!c->action.empty() && (tool == "esptool" || (tool == "picotool" && c->board.touch) || tool == "avrdude" || tool == "bossac")) c->board.port = board_port_here(c->board);
}

// (root: the project's folder, where the build and its files are; at_root:
// the folder the tool runs in, on the machine the board is plugged into: the
// same, or the one here that `sync` fetches them into.)
FlashPrepared prepare(const std::string& root, const std::string& at_root, const SyncRules& sync, BuildTask c, std::string tool, bool guessed, FlashMode mode, bool force, std::stop_token stop, const FlashRecords& records,
                 const std::unordered_set<std::string>& asked, bool lent, const std::vector<std::string>& commands) {
    FlashPrepared p;
    const std::string who = c.firmware.empty() ? c.name : c.firmware;  // (a finder's Flash task: its firmware's name)
    // A board with no probe and no flash tool (a USB serial bridge, or no
    // device at all): the tool of the build beside its ELF, esptool for an
    // ESP-IDF build (which has said what it writes), picotool for a Pico
    // SDK one.
    if (guessed) {
        FlashImage image;
        std::string name, why;
        const std::string dir = esp_args_dir(elf_of(root, c));
        if (esp_build_image(root + "/" + dir, dir, &image, &name, &why) || !why.empty()) {
            tool = "esptool";
        } else if (!pico_build(root, elf_of(root, c)).empty()) {
            tool = "picotool";
        } else {
            p.why = c.board.port.empty() ? who + "'s board has no flash tool, and its probe says none"
                                         : who + "'s board is a serial port with no flash tool or chip, and no ESP32 build says one (board.flash, or board.chip)";
            return p;
        }
    }
    p.row = c.system + "\t" + c.name;
    p.who = who;
    p.force = force;
    p.into_flash = fpga_tool(tool) && mode == FlashMode::kFpgaFlash && !c.board.flash_only;  // (else it is how the board is loaded each time)
    p.keep = !(fpga_tool(tool) && mode != FlashMode::kFpgaFlash) && tool != "pgrcmd" && tool != "xsdb";  // (these do what their script says: run every time)
    std::string host, there;
    split_remote(at_root, &host, &there);
    const std::string at = host.empty() ? std::string() : at_root.substr(0, at_root.size() - there.size());  // ("ssh://host", the machine's paths' start)
    // The tool's program, by its path on the machine it runs on: the
    // project SDK's own first (ESP-IDF's esptool, in its Python
    // environment, the version its build wrote flasher_args.json for, as
    // idf.py flash takes it), then the PATH's.
    std::string program;
    const std::vector<std::string> programs = flash_programs(c.board, tool);
    for (const std::string& dir : c.board.tool_dirs)
        for (const std::string& name : programs)
            if (program.empty() && fs_kind(at + dir + "/" + name) == 1) program = dir + "/" + name;
    // (Espressif's OpenOCD, which knows its chips' flash, wherever it is, before another on the PATH.)
    const bool esp = tool == "esptool" || (tool == "openocd" && (esp_chip(c.board.chip) || c.board.probe_kind.starts_with("esp-")));
    auto esp_installed = [&] {
        for (const std::string& name : programs)
            if (std::string out; program.empty() && fs_run(at_root, esp_tools_sh() + "command -v " + sh_word(name), &out, 10'000)) program = std::string(str_trim(out));
    };
    if (esp && tool == "openocd") esp_installed();
    for (const std::string& name : programs)
        if (program.empty()) program = Engine::which(host, name);
    if (esp) esp_installed();
    // (Vivado and xsdb, seldom on the PATH unless their settings64.sh was sourced: where AMD installs them.)
    if (program.empty() && (tool == "vivado" || tool == "xsdb")) program = amd_installed(at, tool);
    // A finder's board with no port (an ESP-IDF or PlatformIO project
    // without a run configuration's board): the one port here that a board
    // of its chip could be on, if there is one; with none or several,
    // esptool looks for itself, and picotool is not reset by a touch.
    if (host.empty()) port_found(&c, tool);
    // (With its port not there avrdude 8 does not stop for a Mega's boot
    // loader: it says so again and again until it is stopped.)
    if (tool == "avrdude" && c.board.port.starts_with("/dev/") && fs_kind(at + c.board.port) == 0) {
        p.why = "No " + c.board.port + (host.empty() ? "" : " on " + host) + ": the board is not plugged in there (\"Choose the probe\xE2\x80\xA6\" lists what is)";
        return p;
    }
    // An RP2040 or RP2350: with no picotool, the .uf2 copied to its boot
    // ROM's volume, when it is in BOOTSEL; the board's "flash": "uf2", so
    // always, and so any board's whose UF2 bootloader shows a volume. Its
    // volume as its chip calls it, where its ids say.
    Uf2Volume volume;
    const ProbeKind* const on = probe_kind(c.board);
    const std::string chip = str_lower(c.board.chip);
    if (tool == "uf2" || (tool == "picotool" && program.empty())) {
        // (An RP2040's or RP2350's image goes to a Raspberry Pi boot ROM alone,
        // another chip's to no such one; with no chip said, to whichever is there.)
        const bool rp2 = tool == "picotool" || (on && *on->volume) || chip.starts_with("rp2");
        std::string closed;
        std::vector<Uf2Volume> found = uf2_volumes(at, &closed);
        if (rp2 || !chip.empty()) std::erase_if(found, [&](const Uf2Volume& v) { return v.rp2 != rp2; });
        const std::string missing = tool == "uf2" ? std::string() : not_installed("picotool", host) + ", and ";
        const std::string named = !rp2 ? "UF2 bootloader" : on && *on->volume ? on->volume : chip.starts_with("rp2350") ? "RP2350" : chip.starts_with("rp2040") ? "RPI-RP2" : "RPI-RP2 or RP2350";
        if (found.empty() && rp2 && !closed.empty()) {
            p.why = missing + closed;
            return p;
        }
        if (found.empty()) {
            p.why = (missing.empty() ? "No " + named + " volume is mounted on " + machine_name(host) : missing + "no " + named + " volume is mounted") +
                    (rp2 ? ": hold BOOTSEL while plugging the board in" : ": start the board in its bootloader (on most, two quick presses of its reset button)");
            return p;
        }
        if (found.size() > 1) {
            std::string list;
            for (const Uf2Volume& v : found) list += (list.empty() ? "" : ", ") + v.path;
            p.why = missing + std::to_string(found.size()) + (rp2 ? " RP2 boot ROM" : " UF2 bootloader") + " volumes are mounted on " + machine_name(host) + " (" + list + "): which is the board's is not known";
            return p;
        }
        volume = found.front();
        tool = "uf2";
    } else if (program.empty()) {
        p.why = not_installed(programs.empty() ? tool : programs.back(), host) + (tool == "vivado" ? " (nor in /tools/Xilinx or /opt/Xilinx)" : "");
        return p;
    }
    FlashImage img;
    if (!find_image(root, c, tool, &img, &p.why)) return p;
    img.volume = volume.path;
    if (at_root != root) {  // (fetched as it is there now, or not flashed)
        std::vector<std::string> files;
        for (FlashImage::Part& part : img.parts) {
            if (std::string plain = sync_path(part.path); !plain.empty()) part.path = std::move(plain);
            files.push_back(part.path);
        }
        const SyncDone d = sync_fetch(root, sync, files, stop);
        if (!d.why.empty()) {
            p.why = "Not flashed: " + d.why;
            return p;
        }
        std::string from, path;
        split_remote(root, &from, &path);
        if (!d.copied.empty()) p.fetched = sync_said(d, from);
    }
    // What it loads, hashed: with the tool, the probe and the target, what a
    // flash is the same flash with. (Read before the tool runs, so that a
    // file that is not there is said before picotool -f has rebooted the
    // board into BOOTSEL to find it missing.)
    u64 h = 0;
    std::shared_ptr<FlashContents> contents;
    for (const FlashImage::Part& part : img.parts) {
        std::string bytes, why;
        if (!fs_read_whole(at_root + "/" + part.path, &bytes, &why, 1ull << 30, stop)) {
            p.why = "Cannot read " + part.path + (why.empty() ? std::string() : ": " + why);
            return p;
        }
        if (tool == "uf2")
            if (const std::string no = uf2_refused(bytes, volume.board, &img.flash_bytes); !no.empty()) {
                p.why = part.path + " is " + no;
                return p;
            }
        h = h * 31 + flash_hash(bytes);
        if (fpga_tool(tool)) img.spi_width = bitstream_spi_width(bytes);  // (Vivado's write_cfgmem takes no other)
        // (What it puts into the flash, for a flash of the sectors that change: one ELF, or one .bin at its address.)
        if (img.parts.size() == 1 && mode == FlashMode::kFlash && flash_sector_tool(tool)) {
            contents = std::make_shared<FlashContents>();
            std::vector<std::pair<u64, std::string_view>> loads;
            if (elf_loads(bytes, &loads)) {
                for (const auto& [a, d] : loads) contents->emplace_back(a, std::string(d));
            } else if (!part.address.empty()) {
                contents->emplace_back(std::strtoull(part.address.c_str(), nullptr, 0), std::move(bytes));
            } else {
                contents.reset();
            }
        }
    }
    probe_locate(&c.board, at_root);  // (an ST-LINK V2, ST's DFU boot ROM: where it is, and its serial number now)
    const FlashPlan plan = flash_plan(c.board, tool, program, img, mode);
    if (!plan.why.empty()) {
        p.why = plan.why;
        return p;
    }
    if (!fpga_tool(tool))
        if (const std::string elf = elf_of(root, c); !elf.empty()) p.elf = path_in(root, elf);
    p.key = hex(h) + "|" + plan.same;
    p.target = plan.target;
    p.device = host + "\n" + plan.device;
    p.contents = contents;
    // What blit last flashed into this chip (through this probe, from any
    // configuration), and whether the chip still holds it: read back where
    // the tool can, before the flash is skipped as unchanged or only its
    // changed sectors are written. (Erased by Board actions, flashed by
    // another tool or from a terminal, since: flashed whole.)
    const auto had = records.find(p.device);
    const FlashRecord* was = had == records.end() ? nullptr : &had->second;
    const bool esp_openocd = tool == "openocd" && (esp_chip(c.board.chip) || c.board.probe_kind.starts_with("esp-"));
    const bool sectors_wanted = was && contents && was->contents && !esp_openocd && was->key != p.key && was->target == plan.target;
    if (!force && p.keep && was && was->contents && (was->key == p.key || sectors_wanted)) {
        if (const FlashCheck check = flash_check(c.board, tool, program, *was->contents); !check.command.empty()) {
            if (!lent) {
                p.wants = true;
                return p;
            }
            std::string out;
            fs_run(at_root, check.command, &out, 20'000);
            if (!flash_read_words(out).starts_with(check.expect)) p.stale = true, was = nullptr;
        }
    }
    // An ESP-IDF build whose sdkconfig turns on secure boot or flash
    // encryption: what its first boot burns, asked about first (flash_sync).
    if (mode == FlashMode::kFlash && (tool == "esptool" || esp_openocd)) esp_burns(root, at_root, c, p.device, asked, lent, &p);
    if (p.wants) return p;
    // Flashed before with the same tool, probe and target, and changed
    // since: only the sectors that changed, where the tool can be told so.
    FlashPlan sectors;
    if (!force && was && sectors_wanted && !sector_plan(at_root, c, tool, program, *contents, *was->contents, &sectors, &p.note)) p.note.clear();  // (the whole image, then)
    p.task = c;
    p.task.config = false;
    p.task.action.clear();  // (what runs is the tool: its command)
    p.task.choices.clear();
    p.task.name = std::string(plan.kind == "program" ? "Program " : "Flash ") + who;
    p.task.kind = plan.kind;
    p.task.cmd = p.note.empty() ? plan.command : sectors.command;
    p.shown = p.task.shown = p.note.empty() ? plan.shown : sectors.shown;
    p.task.cwd.clear();
    p.task.lasting = false;
    // What the flash will hold, with all that goes into it: what cannot work asked about first (sync).
    if (mode != FlashMode::kSram) p.wrong = flash_refused(flash_layouts({root, c.board, elf_of(root, c), commands, {}}, stop));
    if (p.stale) p.note = "all of it written: the chip no longer held what blit flashed last";
    return p;
}

}  // namespace

namespace {
// What a tool that failed said of it: the first line with "error" in it, else its last.
std::string tool_said(std::string_view out) {
    std::string last;
    for (size_t at = 0; at < out.size();) {
        const size_t nl = std::min(out.find('\n', at), out.size());
        std::string_view l = out.substr(at, nl - at);
        at = nl + 1;
        if (l.starts_with('|')) l.remove_prefix(1);
        while (!l.empty() && (l.front() == ' ' || l.front() == '\t')) l.remove_prefix(1);
        while (!l.empty() && (l.back() == ' ' || l.back() == '\r')) l.remove_suffix(1);
        if (l.empty()) continue;
        last = l;
        if (l.find("rror") != std::string_view::npos) break;
    }
    return last.empty() ? "the flash tool failed" : last;
}
}  // namespace

struct FlashFeature::FlashUi {
    bool busy = false;    // an image being found
    bool builds = false;  // one waits for its build
    // The flash running: its terminal, its board, and what it is remembered
    // as once it has gone well (keep: a write that stays).
    struct Running {
        u64 doc = 0;
        std::string device, key, target;
        bool keep = false;
        std::shared_ptr<const FlashContents> contents;
        std::string elf;
        std::string note;  // what of the image it writes, said once it has
    } run;
    // The device borrowed for it (devicedesk.hpp), from the first look at
    // the chip to the tool's end; and what is said of it when it is given
    // back.
    u64 loan = 0;
    DeviceLeft left;
    bool asking = false;  // (those who have it are letting go of it)
    bool telling = false; // (it is given back, and what waited for the flash is not told yet)
    BuildTask looked_for;               // the board whose image is being found
    std::function<void()> look_again;   // (once the device is borrowed)
    FlashRecords flashed;  // by chip (the machine and the probe): what it was last flashed with, well
    std::unordered_set<std::string> asked;  // (what an ESP-IDF build's first boot burns: asked, and flashed, this run; FlashPrepared's burns_key)
    // What waits for the flash (F5's debugging, appdebug.cpp): told once it
    // has gone well or was not needed (unchanged), or that it failed.
    std::function<void(bool)> then;
    std::function<bool()> may;  // (a script's flash: whether hardware is still armed for it)
    std::string why;            // (why the last one did not go well, where it is known)
    // What the flash made ready is of, taken as it was asked for: with more
    // folders than one open, the one in front may change while it is built.
    std::string at_root;                // the folder its tool runs in
    SyncRules sync;
    std::vector<std::string> commands;  // the folder's other build commands
    u64 turn = 0;               // (counts the flashes made ready: a build's failure is told to the one that waits for it)
};

// Where the project's boards are plugged in, for a flash; false, and why
// not: rules that cannot be read, or a project not trusted yet, whose tool
// (and the scripts its board object names) would run on this machine.
bool FlashFeature::place(std::string* at, std::string* why) const {
    const std::string root = workspace_.build_root();
    *at = build_.boards_root();
    if (const SyncRules& r = build_.sync_rules(); !r.problem.empty()) return *why = r.problem, false;
    if (*at == root) return true;
    if (at->empty()) return *why = "there is no home folder to fetch the files into", false;
    if (folder_held_back(root)) return *why = std::string(kSyncRules) + " flashes with this machine's tools, which waits until the folder is trusted (\"Trust this folder\")", false;
    return true;
}

void FlashFeature::synthesis_over(const std::string& name, bool well) { synthesis_failed_ = well ? std::string() : workspace_.build_root() + "\n" + name; }

void FlashFeature::board(FlashMode mode, bool force, std::function<void(bool)> then, const BuildTask* config, bool under_reset) {
    if (!status_.hardware_armed(mode == FlashMode::kSram ? "load the board's RAM" : mode == FlashMode::kFpgaFlash ? "write the FPGA's flash" : "flash the board")) {
        if (then) then(false);
        return;
    }
    const std::string root = workspace_.build_root();
    if (root.empty()) {
        status_.notify("Open a folder first");
        if (then) then(false);
        return;
    }
    // (Its machine out of reach, or another chosen: nothing is flashed from here in its place.)
    if (const std::string why = build_.run_held({}, RunWait::kWaits); !why.empty()) {
        status_.notify("Not flashed: " + why, 1);
        if (then) then(false);
        return;
    }
    if (!flashui_) flashui_ = std::make_shared<FlashUi>();
    if (running()) {  // (another would take its terminal, and end the tool in the middle of a write)
        status_.notify("A flash is under way");
        if (then) then(false);
        return;
    }
    // (F5's session, or a script, waits for a flash whose build or probe
    // comes first: that one goes on, and tells it. One that waits for
    // nothing any more, its question put aside, is told that it is over.)
    if (promised()) {
        status_.notify("The board is about to be flashed already: what waits for that goes on");
        if (then) then(false);
        return;
    }
    if (flashui_->builds && build_.build_first_busy()) {  // (its go-ahead is another's: F5's session comes after that flash)
        status_.notify("A flash waits for its build already");
        if (then) then(false);
        return;
    }
    if (flashui_->then) over(false, "another flash was asked for");
    // (What is put off below: only if its folder is still the one open.)
    const auto later = [this, root, mode, force, then, under_reset](const BuildTask* c) {
        if (workspace_.build_root() == root) return board(mode, force, then, c, under_reset);
        status_.notify(kLeft, 1);
        if (then) then(false);
    };
    // (A folder whose run configurations are still being read, on another
    // machine: the board is looked for once they have been.)
    if (!build_.built_for(root)) {
        std::optional<BuildTask> given;
        if (config) given = *config;
        return build_.when_built([later, given] { later(given ? &*given : nullptr); });
    }
    // (A task of the Build tab's own, a finder's Flash: its firmware, on
    // the run configuration's board if one has one: FirmwareFeature::board. None
    // has one: the probe chosen first, and written into the run
    // configurations, then flashed.)
    const BuildTask* found = config ? config : build_.board_config();
    if (!found && (mode == FlashMode::kSram || mode == FlashMode::kFpgaFlash)) {  // (an FPGA's: its cable chosen here, the board then written)
        status_.notify("No run configuration has a board: choose its cable, then program it again");
        return board_.probe_choose({});
    }
    if (!found) {
        status_.notify("No run configuration has a board: choose its probe, then it is flashed");
        return board_.probe_choose([later] { later(nullptr); });
    }
    flashui_->then = std::move(then);
    // (A run configuration given is taken as it is, its image made already:
    // a bitstream whose block RAM was written again, appbram.cpp.)
    const bool made = config && config->config;
    BuildTask c = made ? *config : board_.firmware_board(*found);
    if (under_reset) c.board.under_reset = true;
    board_.probe_match(c.board, [this, root, c, mode, force, made](const Board* b) mutable {
        if (left(root)) return;
        if (!b) return over(false, "no probe chosen");
        c.board = *b;
        prepare_for(std::move(c), mode, force, made);
    });
}

void FlashFeature::script(const BuildTask& config, bool force, std::function<bool()> may, std::function<void(std::string)> done) {
    if (!flashui_) flashui_ = std::make_shared<FlashUi>();
    if (busy() || promised()) return done("a flash is under way");
    if (flashui_->then) over(false, "another flash was asked for");
    flashui_->may = std::move(may);
    flashui_->then = [this, done = std::move(done)](bool well) { done(well ? std::string() : flashui_->why.empty() ? "it was not flashed" : flashui_->why); };
    prepare_for(config, FlashMode::kFlash, force);
}

void FlashFeature::prepare_for(BuildTask c, FlashMode mode, bool force, bool made) {
    const std::string root = workspace_.build_root();
    const std::string who = c.firmware.empty() ? c.name : c.firmware;
    std::string tool = flash_tool_for(c.board);
    const Board& b = c.board;
    const bool guessed = tool.empty() && b.probe.empty() && b.probe_kind.empty();  // (prepare looks for ESP-IDF's build, or the Pico SDK's)
    auto no = [&](const std::string& why) {
        status_.notify(why, 1);
        over(false, why);
    };
    if (const std::string why = build_.run_held({}, RunWait::kNone); !why.empty()) return no("Not flashed: " + why);  // (a script's; or the machine lost since)
    if (tool.empty() && !guessed) return no(who + "'s board has no flash tool, and its probe says none");
    if (!guessed && !flash_tool(tool)) return no("No flash tool called " + tool);
    const bool fpga = !guessed && fpga_tool(tool);
    if (mode != FlashMode::kFlash && !fpga) return no(who + "'s board is not an FPGA's" + (tool.empty() ? std::string() : " (it is flashed with " + tool + ")"));
    std::string at_root, bad;
    if (!place(&at_root, &bad)) return no("Not flashed: " + bad);
    if (at_root != root && tool == "west") return no("Not flashed: west flashes from its build folder, on the project's machine: give " + who + "'s board another flash tool to flash it from here");
    // (A bitstream still there after its synthesis failed is an earlier design's.)
    if (at_root != root && fpga && !force && !made && synthesis_failed_.starts_with(root + "\n"))
        return no("Not programmed: " + synthesis_failed_.substr(root.size() + 1) + " failed, so the bitstream there is from before it (\"Flash anyway\" loads it)");
    flashui_->at_root = at_root;
    flashui_->sync = build_.sync_rules();
    flashui_->commands.clear();
    for (const BuildTask& t : build_.build_tasks())
        if (!t.config && !t.cmd.empty()) flashui_->commands.push_back(t.cmd);
    const u64 turn = ++flashui_->turn;
    auto go = [this, root, c, tool, guessed, mode, force]() mutable {
        flashui_->builds = false;
        if (running()) {  // (one begun while this was being built)
            if (flashui_->may) over(false, "another flash is under way");
            return;
        }
        if (left(root)) return;
        // (Its port known before the device is borrowed: a serial tab on it lets go of it.)
        if (!is_remote(flashui_->at_root)) port_found(&c, tool);
        if (!flashui_->loan && devices_.devices().in_the_way(claim(c)).empty()) borrow(c, [](const std::string&) {});  // (at once: nobody has it)
        look(root, c, tool, guessed, mode, force);
    };
    if (made) return go();
    flashui_->builds = true;
    build_.build_first(std::string(fpga ? "programming " : "flashing ") + who, go, &c, [this, turn](const std::string& why) {
        flashui_->builds = false;
        if (flashui_->turn == turn) over(false, why);
    });
}

// Its device, all of it: the tool may take the probe or its port, and
// resets the board under both.
DeviceClaim FlashFeature::claim(const BuildTask& c) const {
    DeviceClaim want = board_claim(c.board, flashui_->at_root, "flashing " + (c.firmware.empty() ? c.name : c.firmware));  // (where its tool runs)
    want.holder = "flash";
    return want;
}

// The device borrowed for the flash: a debug session ended, a serial
// monitor's port let go of, an FPGA's hardware session closed, each to be
// given it back. `go` told why it cannot be ("" it is).
void FlashFeature::borrow(const BuildTask& c, std::function<void(const std::string& why)> go) {
    if (flashui_->loan) return go({});
    flashui_->asking = true;
    devices_.devices().borrow(claim(c), [this, go = std::move(go)](u64 loan, const std::string& why) {
        flashui_->asking = false;
        flashui_->loan = loan;
        flashui_->left = {};
        go(why);
    });
}

// The flash over, or not to be: the device given back, then what waited
// for it told.
void FlashFeature::over(bool well, const std::string& why) {
    FlashUi& u = *flashui_;
    u.why = why;
    u.may = nullptr;
    u.telling = true;  // (what waited for the flash comes before those it is given back to: F5's session, over an RTT server)
    if (u.loan && !u.run.doc) devices_.devices().give_back(std::exchange(u.loan, 0), u.left);
    u.telling = false;
    if (std::function<void(bool)> then = std::exchange(u.then, nullptr)) then(well);
}

bool FlashFeature::left(const std::string& root) {
    // (Open still, but with a file of another open folder in front: it goes on.)
    if (workspace_.build_root() == root || std::ranges::contains(workspace_.extra_folders(), root)) return false;
    if (const std::string* open = workspace_.open_folder(); open && *open == root) return false;
    status_.notify(kLeft, 1);
    over(false, "another folder was opened");
    return true;
}

bool FlashFeature::promised() const { return flashui_ && flashui_->then && !running() && (build_.build_first_busy() || board_.probe_busy()); }

// Its image found and hashed, and the chip read where that is needed, on
// the worker. (What each chip was last flashed with, well: which one this
// is, the worker knows once it has the probe. The sectors that changed
// since are written.)
void FlashFeature::look(const std::string& root, const BuildTask& c, const std::string& tool, bool guessed, FlashMode mode, bool force) {
    if (left(root)) return;
    FlashUi& u = *flashui_;
    u.busy = true;
    u.look_again = [this, root, c, tool, guessed, mode, force] { look(root, c, tool, guessed, mode, force); };
    u.looked_for = c;
    tasks_.job([this, root, at_root = u.at_root, sync = u.sync, c, tool, guessed, mode, force, records = u.flashed, asked = u.asked, lent = u.loan != 0, commands = u.commands](std::stop_token stop) -> std::function<void()> {
        auto p = std::make_shared<FlashPrepared>(prepare(root, at_root, sync, c, tool, guessed, mode, force, stop, records, asked, lent, commands));
        p->root = root, p->at_root = at_root;
        return [this, p] { ready(p); };
    });
}

// It is known how the board is flashed, or why it cannot be: done, what is to be asked first asked.
void FlashFeature::ready(const std::shared_ptr<FlashPrepared>& p) {
    FlashUi& u = *flashui_;
    u.busy = false;
    if (left(p->root)) return;  // (its paths and its run configuration are that folder's)
    if (!p->why.empty()) {
        over(false, p->why);
        return status_.notify(p->why, 1);
    }
    if (p->wants)  // (the chip is to be read first: whoever has the probe lets go of it)
        return borrow(u.looked_for, [this](const std::string& why) {
            if (why.empty()) {
                const auto again = flashui_->look_again;  // (kept: look() puts another in its place while this one runs)
                return again();
            }
            over(false, why);
            status_.notify("Not flashed: " + why, 1);
        });
    if (!p->fetched.empty()) status_.notify(p->fetched);
    if (p->stale) u.flashed.erase(p->device);  // (erased, or written by something else, since)
    if (p->keep && !p->force) {
        const auto it = u.flashed.find(p->device);
        if (it != u.flashed.end() && it->second.key == p->key) {
            build_.build_note(p->row, p->task.kind == "program" ? "Not programmed: unchanged since the last flash" : "Not flashed: unchanged since the last flash");
            return over(true);
        }
    }
    // (The device borrowed, if it is not yet. The board flashed is the one
    // prepared, which the Run button may no longer name.)
    auto go = [this](const FlashPrepared& q) {
        if (flashui_->run.doc) return status_.notify("A flash is under way");  // (begun while this one's question was open)
        if (left(q.root)) return;
        borrow(q.task, [this, q](const std::string& why) {
            FlashUi& fu = *flashui_;
            if (!why.empty()) {
                over(false, why);
                return status_.notify("Not flashed: " + why, 1);
            }
            if (left(q.root)) return;
            if (fu.may && !fu.may()) {
                over(false, "hardware is not armed for scripts");
                return status_.notify("Not flashed: hardware is not armed for scripts any more", 1);
            }
            const u64 doc = build_.build_run_on(q.row, q.at_root, q.task);
            if (!doc) {
                over(false, "cannot run " + q.task.name);
                return status_.notify("Cannot run " + q.task.name, 1);
            }
            fu.run = {doc, q.device, q.key, q.target, q.keep, q.contents, q.elf, q.note};
        });
    };
    // A layout that cannot work (flashlayout.hpp): asked first, the safe answer first.
    if (!p->wrong.empty()) {
        if (u.may) {
            over(false, "its flash layout cannot work: " + p->wrong);
            return status_.notify("Not flashed: " + p->wrong, 1);
        }
        status_.choose("What the flash would hold cannot work", {"Don't flash it (Show the flash layout draws it)", "Flash it all the same"}, [this, p](int i) {
            if (i != 1) return over(false, "not flashed: its flash layout cannot work");
            p->wrong.clear();
            ready(p);
        });
        status_.find_ask_footer(p->wrong, true);
        return;
    }
    // An ESP-IDF build whose first boot burns eFuses (secure boot, flash
    // encryption, as its sdkconfig asks, and the chip has not yet): what
    // cannot be undone refused unless the board allows it, as Board actions
    // refuse an eFuse burnt; then asked, once a run, the safe answer first.
    if (!p->burns_key.empty() && p->burns.empty()) u.asked.insert(p->burns_key);  // (the chip has them already)
    if (!p->burns.empty()) {
        if (p->burns_for_good && !p->task.board.irreversible) {
            over(false, p->burns + ", which its board does not allow");
            return status_.notify("Not flashed: " + p->burns + ". To flash it, add \"actions\": {\"irreversible\": true} to " + p->who + "'s board in .blit/run.json", 1);
        }
        status_.choose(p->task.name + ": its first boot burns eFuses", {"Don't", p->burns + ". Flash it."}, [this, p, go](int i) {
            if (i == 1) {
                flashui_->asked.insert(p->burns_key);
                return go(*p);
            }
            over(false, "not flashed: its eFuses would be burnt");
        });
        if (!p->shown.empty()) status_.find_ask_footer("Runs: " + p->shown, true);
        return;
    }
    // An FPGA's configuration flash written stays, and the board boots
    // from it in place of what is there: asked first (the safe answer
    // first), the command it runs under the question.
    if (p->into_flash) {
        status_.choose("Program the FPGA's flash (" + p->task.name + ")", {"Don't", "Write it: the board starts from it from now on, in place of what its flash holds"},
                         [this, p, go](int i) {
                             if (i == 1) return go(*p);
                             over(false);
                         });
        if (!p->shown.empty()) status_.find_ask_footer("Runs: " + p->shown, true);
        return;
    }
    go(*p);
}

void FlashFeature::ended(u64 doc, bool well, const std::string& kind) {
    // (Another task that flashes (an ESP-IDF or PlatformIO project's own
    // Flash, a task of the project's): what blit flashed is not known to
    // be there any more.)
    if (flashui_ && doc && flashui_->run.doc != doc && (kind == "flash" || kind == "program")) return forget();
    if (!flashui_ || flashui_->run.doc != doc || !doc) return;
    FlashUi& u = *flashui_;
    if (well) build_.build_results(doc, u.run.note);
    if (u.run.keep) {
        if (well) u.flashed[u.run.device] = {u.run.key, u.run.target, u.run.contents};
        else u.flashed.erase(u.run.device);  // (half written, or not at all: what is on it is not known)
    }
    // (What is on the chip now, for those who are given it back: a debug
    // session begins again with the new program, and not on one half
    // written. A probe that never reached the chip has written nothing.)
    const std::string out = well ? std::string() : build_.build_last_output();
    u.left = well ? DeviceLeft(DeviceAfter::kNewProgram, u.run.elf) : flash_connect_failed(out) ? DeviceLeft() : DeviceLeft(DeviceAfter::kUnknown);
    u.run = {};
    // (The probe could not reach the core, in the tool's words: connecting
    // under reset is offered, which gets past firmware that sleeps, turns
    // its debug pins to GPIO, or faults at once.)
    if (!well) {
        const std::string_view said = flash_fault_words(flash_fault(out));
        if (!said.empty()) status_.notify(std::string(said), 1);
#ifdef __linux__
        // (The probe's device not this user's to open: udev's rules, or a group.)
        else if (out.find("LIBUSB_ERROR_ACCESS") != std::string::npos || out.find("insufficient permissions") != std::string::npos ||
                 (out.find("Permission denied") != std::string::npos && (out.find("/dev/") != std::string::npos || out.find("usb") != std::string::npos)))
            status_.notify("The probe is not yours to open: \"Check the probe and serial port permissions\" (\\hn) says which udev rules and groups are missing", 1);
#endif
    }
    if (u.busy || u.asking) return;  // (the next one has the device already)
    over(well, well ? std::string() : tool_said(out));
}

// "Flash the board, connecting under reset": the next flash's board held in
// reset as the probe connects (its tool's word for it), the whole image.
void FlashFeature::under_reset() {
    if (!status_.hardware_armed("flash the board, connecting under reset")) return;
    if (!flashui_) flashui_ = std::make_shared<FlashUi>();
    if (busy()) return status_.notify("A flash is under way");
    board(FlashMode::kFlash, true, {}, nullptr, true);
}

void FlashFeature::forget() {
    if (flashui_) flashui_->flashed.clear();
}

void FlashFeature::debug_under_reset() {
    if (!status_.hardware_armed("debug the board, connecting under reset")) return;
    if (busy()) return status_.notify("A flash is under way");
    debug_.debug_under_reset();  // (its flash first, if F5 flashes it, so too)
}

bool FlashFeature::running() const { return flashui_ && (flashui_->busy || flashui_->asking || flashui_->run.doc); }

bool FlashFeature::busy() const { return running() || (flashui_ && flashui_->telling); }

bool FlashFeature::settle() {
    // (Its image found, and the build before it, if any, done and taken.)
    return tasks_.settle_until(
        [&] {
            build_.build_settle_waiting();  // (a flash waiting for the folder's run configurations: read now)
            return (!flashui_ || (!flashui_->busy && !flashui_->asking)) && !board_.probe_busy() && !build_.build_first_busy();
        },
        60'000);
}

std::string FlashFeature::dump() {
    const BuildTask* c = build_.board_config();
    if (!c) return "no board";
    const Board& b = c->board;
    return c->name + ": tool " + flash_tool_for(b) + " | board " + b.flash_board + " | cable " + b.flash_cable + " | interface " + b.flash_interface + " | target " +
           b.flash_target + " | device " + b.flash_device + " | address " + b.flash_address + " | bitstream " + b.bitstream;
}


}  // namespace blit

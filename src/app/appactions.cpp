// "Board actions…" (milestone 18): what the board can have done to it
// without a debug session, with the tool its configuration flashes with
// (boardactions.hpp): erase, recover a locked chip, reset, halt, resume;
// an STM32's option bytes as a table (STM32CubeProgrammer's CLI), each
// written with Enter; an ESP32's eFuses as a table (espefuse), read only
// unless the board opts in to what cannot be undone. Read-out protection
// level 2 and eFuse burns are refused unless the board's configuration
// says "actions": {"irreversible": true}, and then asked once, their
// effect in words.
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <thread>

#include "appactions.hpp"
#include "boardactions.hpp"
#include "boardcmd.hpp"
#include "build.hpp"
#include "flash.hpp"
#include "fsio.hpp"
#include "probes.hpp"
#include "remote.hpp"
#include "vim.hpp"
#include "wake.hpp"

namespace blit {

struct BoardActionsFeature::ActionUi {
    // The table on show: its board, what reads it, its rows.
    BuildTask config;
    std::string kind;  // "option-bytes" or "efuses"
    std::string read_cmd;
    std::vector<BoardValue> rows;
    std::vector<int> lines;  // (each line's row; -1 none)
    std::string why;         // (the last read's failure)
    u64 doc = 0;
    // A read or a write on a worker.
    std::mutex mu;
    bool done = false, busy = false;
    std::string out;
    bool ok = false;
    u64 loan = 0;       // the board, borrowed for it (devicedesk.hpp)
    std::string after;  // (a write's: what it was, said once it is read again)
    std::jthread th;
    ~ActionUi() {  // (its own thread may hold it last, for a moment: then it is let go)
        if (th.joinable() && th.get_id() == std::this_thread::get_id()) th.detach();
    }
};

namespace {

std::string chip_lower(const std::string& chip) {
    std::string out;
    for (const char c : chip)
        if (c != '-' && c != '_' && c != ' ') out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// An STM32's OpenOCD, whatever the board is flashed with: its probe's
// interface (an ST-Link's when none is said), its target, up to -c init.
// What reads and writes the option bytes and takes a chip out of read-out
// protection when STM32CubeProgrammer is not there: probe-rs erases, but
// cannot take an STM32 back from level 1.
std::string stm32_openocd(const Board& b) {
    std::string iface = openocd_interface(b);
    if (iface.empty()) iface = "interface/stlink.cfg";
    const std::string target = openocd_target(b);
    if (target.empty()) return {};
    return "openocd -f " + sh_word(iface) + (b.probe.empty() && b.probe_location.empty() ? std::string() : " -c " + sh_word(openocd_adapter(b))) + " -f " + sh_word(target) + " -c init";
}

// The option bytes' read: STM32CubeProgrammer's -ob displ where it is
// installed, else the flash interface's registers through probe-rs or
// OpenOCD (boardactions.hpp), so that a board flashed with probe-rs reads
// them with nothing more installed.
std::string stm32_option_read(const Board& b) {
    const std::string cli = "STM32_Programmer_CLI" + cubeprog_connect(b) + " -ob displ";
    const std::string regs = option_registers_read(stm32_options(b.chip), probe_rs_options(b), stm32_openocd(b));
    if (regs.empty()) return board_run_of("STM32_Programmer_CLI", "STM32_Programmer_CLI (STM32CubeProgrammer's)") + cubeprog_connect(b) + " -ob displ";
    return "if command -v STM32_Programmer_CLI >/dev/null 2>&1; then " + cli + "; else " + regs + "; fi";
}

// After a change of read-out protection: the level read back, and the run
// failed if it is not the one wanted. (probe-rs's erase --allow-erase-all
// exited 0 on an H743 at level 1 and left it locked: nothing said so.)
std::string stm32_rdp_check(const Board& b, int want) {
    const Stm32Options o = stm32_options(b.chip);
    if (o.regs.empty()) return {};
    const std::string read = option_registers_read(o, probe_rs_options(b), stm32_openocd(b));
    const std::string reg = o.regs[o.rdp_reg].name;
    // (RDPRT: 0 level 0, 1 level 1, 3 (on an F0 or F3) level 2.)
    std::string level = o.rdp_bits ? "x=$(( (0x$v >> " + std::to_string(o.rdp_shift) + ") & " + std::to_string(o.rdp_mask) + " )); if [ $x -ge 2 ]; then l=2; else l=$x; fi"
                                   : "r=$(( (0x$v >> " + std::to_string(o.rdp_shift) + ") & 255 )); if [ $r -eq 170 ]; then l=0; elif [ $r -eq 204 ]; then l=2; else l=1; fi";
    return "; out=$( { " + read + "; } 2>&1 ); v=$(printf '%s\n' \"$out\" | sed -n 's/^BLIT-OPT " + reg + " //p' | head -n 1); "
           "if [ -z \"$v\" ]; then echo \"blit: could not read the option bytes back to check the protection: $out\" >&2; exit 1; fi; " + level + "; "
           "if [ $l -ne " + std::to_string(want) + " ]; then echo \"blit: read-out protection is at level $l, not " + std::to_string(want) +
           ": the chip did not change. Power the board off and on, then try again\" >&2; exit 1; fi; echo \"blit: read-out protection is at level " + std::to_string(want) +
           (want == 0 ? ": the flash was erased, so flash the firmware again" : ": going back to level 0 erases the flash") + "\"";
}

// Read-out protection to level 0 or 1: STM32CubeProgrammer where it is
// installed, else OpenOCD's flash driver (unlock, lock); then checked.
std::string stm32_rdp_set(const Board& b, int level) {
    const std::string cli = "STM32_Programmer_CLI" + cubeprog_connect(b) + " -ob RDP=" + (level == 0 ? "0xAA" : "0xBB");
    const Stm32Options o = stm32_options(b.chip);
    const std::string ocd = stm32_openocd(b);
    std::string cmd = "if command -v STM32_Programmer_CLI >/dev/null 2>&1; then " + cli + "; ";
    if (!o.family.empty() && !ocd.empty())
        cmd += "elif command -v openocd >/dev/null 2>&1; then " + ocd + " -c 'reset halt' -c '" + o.family + (level == 0 ? " unlock 0" : " lock 0") + "' -c 'reset halt' -c exit; ";
    cmd += "else echo 'Changing read-out protection needs STM32CubeProgrammer or OpenOCD (File > Install a missing program\xE2\x80\xA6 installs OpenOCD)' >&2; exit 127; fi";
    return "{ " + cmd + "; } || exit $?" + stm32_rdp_check(b, level);
}

std::vector<BoardAction> actions_for(const Board& b) {
    std::vector<BoardAction> out;
    const std::string chip = chip_lower(b.chip);
    const std::string tool = flash_tool_for(b);
    const std::string pre = board_prelude(b);
    auto add = [&](std::string id, std::string title, std::string tool_name, std::string cmd) {
        BoardAction a;
        a.id = std::move(id), a.title = std::move(title), a.tool = std::move(tool_name);
        a.command = cmd.empty() ? std::string() : pre + cmd;
        a.shown = board_shown(cmd);
        a.erases = a.id == "erase" || a.id == "recover" || a.id == "mass-erase";
        if (a.id == "rdp1") a.effect = "The debugger can no longer read the flash, and going back to level 0 erases all of it";
        out.push_back(std::move(a));
    };
    if (tool == "esptool" || chip.starts_with("esp32")) {
        const std::string c = " --chip " + sh_word(chip.empty() ? std::string("auto") : chip) + (b.port.empty() ? std::string() : " -p " + sh_word(b.port));
        add("erase", "Erase the flash (esptool erase-flash)", "esptool", board_run_of("esptool esptool.py", "esptool") + c + " erase-flash");
        add("reset", "Reset the board (esptool, hard reset)", "esptool", board_run_of("esptool esptool.py", "esptool") + c + " --after hard-reset chip-id");
        add("efuses", "Show the eFuses (espefuse summary)", "espefuse", board_run_of("espefuse espefuse.py", "espefuse") + c + " summary");
        BoardAction burn;
        burn.id = "burn-efuse", burn.title = "Burn an eFuse\xE2\x80\xA6 (cannot be undone)", burn.tool = "espefuse", burn.irreversible = true;
        burn.effect = "An eFuse burnt stays burnt: its bits can be set, never cleared, for the life of the chip";
        out.push_back(std::move(burn));
    }
    if (chip.starts_with("stm32")) {
        const std::string c = cubeprog_connect(b);
        const std::string cli = board_run_of("STM32_Programmer_CLI", "STM32_Programmer_CLI (STM32CubeProgrammer's)");
        add("option-bytes", "Show the option bytes", "STM32_Programmer_CLI", stm32_option_read(b));
        if (tool == "stm32cubeprogrammer") {
            add("erase", "Erase the chip (STM32CubeProgrammer -e all)", "STM32_Programmer_CLI", cli + c + " -e all");
            add("reset", "Reset the board (STM32CubeProgrammer -rst)", "STM32_Programmer_CLI", cli + c + " -rst");
        }
        add("recover", "Remove read-out protection, level 1 to 0 (the flash is erased)", "STM32_Programmer_CLI", stm32_rdp_set(b, 0));
        add("rdp1", "Set read-out protection to level 1 (going back to level 0 erases the flash)", "STM32_Programmer_CLI", stm32_rdp_set(b, 1));
        // (Connecting under reset: a chip whose firmware takes the debug
        // pins, sleeps or faults at once is reached before it runs.)
        if (tool == "stm32cubeprogrammer") {
            add("mass-erase", "Mass-erase a chip that will not connect, connecting under reset (STM32CubeProgrammer mode=UR -e all: everything in its flash goes)", "STM32_Programmer_CLI",
                cli + c + " mode=UR -e all");
            add("reset-ur", "Reset the board, connecting under reset (STM32CubeProgrammer mode=UR -rst)", "STM32_Programmer_CLI", cli + c + " mode=UR -rst");
        }
        BoardAction rdp2;
        rdp2.id = "rdp2", rdp2.title = "Set read-out protection to level 2 (cannot be undone)", rdp2.tool = "STM32_Programmer_CLI", rdp2.irreversible = true;
        rdp2.effect = option_byte_effect(b.chip, "RDP", "0xCC");
        rdp2.command = pre + cli + c + " -ob RDP=0xCC";
        rdp2.shown = board_shown(cli + c + " -ob RDP=0xCC");
        out.push_back(std::move(rdp2));
    }
    if (tool == "probe-rs") {
        const std::string p = probe_rs_options(b);
        add("erase", "Erase the chip (probe-rs erase)", "probe-rs", board_run_of("probe-rs", "probe-rs") + " erase" + p);
        // (Not an STM32's: probe-rs erases one at read-out protection level 1
        // and exits 0, and the chip stays locked. Its "Remove read-out
        // protection" above takes it back, through OpenOCD.)
        if (!chip.starts_with("stm32")) add("recover", "Recover a locked chip (probe-rs erase --allow-erase-all)", "probe-rs", board_run_of("probe-rs", "probe-rs") + " erase" + p + " --allow-erase-all");
        add("reset", "Reset the board (probe-rs reset)", "probe-rs", board_run_of("probe-rs", "probe-rs") + " reset" + p);
        add("mass-erase", "Mass-erase a chip that will not connect, connecting under reset (probe-rs erase --allow-erase-all --connect-under-reset: everything in its flash goes)",
            "probe-rs", board_run_of("probe-rs", "probe-rs") + " erase" + p + " --allow-erase-all --connect-under-reset");
    } else if (tool == "openocd") {
        const std::string iface = openocd_interface(b), target = openocd_target(b);
        if (!iface.empty() && !target.empty()) {
            const std::string base = board_run_of("openocd", "openocd") + openocd_start(b);
            // (Every bank the target declares: an STM32H7 with two has its
            // second at 0x08100000, which erasing bank 0 alone leaves.)
            const std::string erase = target.ends_with("_dual_bank.cfg") ? " -c 'flash erase_sector 0 0 last' -c 'flash erase_sector 1 0 last'" : " -c 'flash erase_sector 0 0 last'";
            add("erase", "Erase the chip (OpenOCD, flash erase_sector)", "openocd", base + " -c 'reset halt'" + erase + " -c exit");
            add("reset", "Reset the board (OpenOCD)", "openocd", base + " -c 'reset run' -c exit");
            add("halt", "Halt the core (OpenOCD)", "openocd", base + " -c halt -c exit");
            add("resume", "Resume the core (OpenOCD)", "openocd", base + " -c resume -c exit");
            const std::string ur = board_run_of("openocd", "openocd") + " -f " + sh_word(iface) + (b.probe.empty() && b.probe_location.empty() ? std::string() : " -c " + sh_word(openocd_adapter(b))) + " -f " +
                                   sh_word(target) + " -c 'reset_config srst_only srst_nogate connect_assert_srst' -c init";
            add("mass-erase", "Mass-erase a chip that will not connect, connecting under reset (OpenOCD connect_assert_srst: everything in its flash goes)", "openocd",
                ur + " -c 'reset halt'" + erase + " -c exit");
        }
    } else if (tool == "pyocd") {
        const std::string p = " -W -t " + sh_word(b.flash_device.empty() ? chip : b.flash_device) + (b.probe.empty() ? std::string() : " -u " + sh_word(probe_serial_bytes(b)));
        add("erase", "Erase the chip (pyOCD)", "pyocd", board_run_of("pyocd", "pyocd") + " erase --chip" + p);
        add("reset", "Reset the board (pyOCD)", "pyocd", board_run_of("pyocd", "pyocd") + " reset" + p);
        add("mass-erase", "Mass-erase a chip that will not connect, connecting under reset (pyOCD erase --chip --connect under-reset: everything in its flash goes)", "pyocd",
            board_run_of("pyocd", "pyocd") + " erase --chip --connect under-reset" + p);
    } else if (tool == "jlink") {
        // (Shown without the command file's own steps.)
        const auto jlink = [&](const char* id, const char* title, const std::string& lines) {
            const std::string c = jlink_run(b, lines), shown = board_shown(c);
            add(id, title, "JLinkExe", c);
            const size_t from = shown.find("JLinkExe "), to = shown.find(" -CommandFile ");
            out.back().shown = "printf '" + lines + "exit\\n' >FILE && " + shown.substr(from, to - from) + " -CommandFile FILE";
        };
        jlink("erase", "Erase the chip (J-Link erase)", "erase\\n");
        jlink("reset", "Reset the board (J-Link)", "r\\ng\\n");
        jlink("halt", "Halt the core (J-Link)", "h\\n");
        jlink("resume", "Resume the core (J-Link)", "g\\n");
    } else if (tool == "picotool") {
        // picotool 2.3.1 (`picotool help erase`, `help reboot`): -a all of the
        // flash, -u into BOOTSEL; --ser and -f as its flash has them (a board
        // running its program is taken into BOOTSEL first; an RP2040's boot
        // ROM's serial number is no board's own: flash.cpp).
        const std::string pick = board_run_of("picotool", "picotool"), run = pick.substr(0, pick.size() - 4) + bootsel_touch(b, "\"$S\"") + "\"$S\"";
        const std::string which = (b.probe.empty() || b.probe_usb == "2e8a:0003" ? std::string() : " --ser " + sh_word(b.probe)) + " -f";
        const auto pico = [&](const char* id, const char* title, const std::string& words) {
            add(id, title, "picotool", run + words + which);
            out.back().shown = "picotool" + words + which;
        };
        pico("erase", "Erase the flash (picotool erase -a)", " erase -a");
        pico("reset", "Reset the board (picotool reboot)", " reboot");
        pico("bootsel", "Reset the board into BOOTSEL (picotool reboot -u)", " reboot -u");
    } else if (tool == "dfu-util") {
        // dfu-util 0.11 (src/main.c lines 169-201, src/dfuse.c lines 60-135):
        // a DfuSe boot ROM (ST's, and those like it, whose flash is written at
        // an address) erases itself and starts its program by a command of
        // its own; plain DFU has neither, only the way into its boot loader
        // and a USB reset out of it.
        const std::string base = board_run_of("dfu-util", "dfu-util") + dfu_util_device(b);
        if (b.probe_usb == "0483:df11" || !b.flash_address.empty() || chip.starts_with("stm32")) {
            add("erase", "Erase the chip (dfu-util, DfuSe mass-erase)", "dfu-util", base + " -s :mass-erase:force");
            add("reset", "Leave the boot ROM and run its program (dfu-util, DfuSe leave)", "dfu-util", base + " -s " + sh_word((b.flash_address.empty() ? std::string("0x08000000") : b.flash_address) + ":leave"));
        } else {
            add("reset", "Reset the board out of its DFU boot loader (dfu-util -e -R)", "dfu-util", base + " -e -R");
            add("bootloader", "Take the running program into its DFU boot loader (dfu-util -e)", "dfu-util", base + " -e");
        }
    }
    if (chip.starts_with("nrf")) {
        const std::string s = b.probe.empty() ? std::string() : " --serial-number " + sh_word(b.probe);
        add("recover", "Recover a locked chip (nrfutil device recover)", "nrfutil", board_run_of("nrfutil", "nrfutil") + " device recover" + s);
    }
    return out;
}

}  // namespace

BoardAction BoardActionsFeature::named(const Board& b, std::string_view id) {
    for (BoardAction& a : actions_for(b))
        if (a.id == id) return std::move(a);
    return {};
}

void BoardActionsFeature::actions() {
    const BuildTask* c = build_.debug_board_config();
    if (!c) c = build_.board_config();
    if (!c) return status_.notify("No run configuration has a board (.blit/run.json's \"board\")", 1);
    const std::string root = workspace_.build_root();
    if (root.empty() || is_remote(root)) return status_.notify("Board actions run where the board is plugged in: on this machine, for now", 1);
    // (An ESP32's board with no port: the one port here it could be on.)
    BuildTask config = *c;
    if (flash_tool_for(config.board) == "esptool" || esp_chip(config.board.chip)) config.board.port = esp_port_here(chip_lower(config.board.chip), config.board.port);
    // (A DFU boot ROM by where it is plugged in, as its flash takes it.)
    if (flash_tool_for(config.board) == "dfu-util") probe_locate(&config.board, root);
    const std::vector<BoardAction> acts = actions_for(config.board);
    if (acts.empty()) return status_.notify(c->name + "'s board has no actions blit knows for its flash tool (" + (flash_tool_for(c->board).empty() ? std::string("none") : flash_tool_for(c->board)) + ")", 1);
    // What cannot be undone is not listed until the board's configuration
    // allows it; what erases the flash says so and is asked about first.
    std::vector<BoardAction> listed;
    std::vector<std::string> titles, held;
    for (const BoardAction& a : acts) {
        if (a.irreversible && !c->board.irreversible) {
            held.push_back(a.title.substr(0, a.title.find(" (cannot")));
            continue;
        }
        listed.push_back(a);
        titles.push_back(a.title);
    }
    status_.choose("Board actions (" + c->name + ")", titles, [this, listed, config](int i) {
        if (i < 0 || static_cast<size_t>(i) >= listed.size()) return;
        action(config, listed[static_cast<size_t>(i)]);
    });
    if (!held.empty()) {
        std::string list;
        for (size_t i = 0; i < held.size(); ++i) list += (i == 0 ? "" : i + 1 == held.size() ? " and " : ", ") + held[i];
        status_.find_ask_footer("Not listed, as it cannot be undone: " + list + " (\"actions\": {\"irreversible\": true} on " + c->name + "'s board in .blit/run.json lists it)");
    }
}

namespace {
std::string lower_first(std::string s) {
    if (!s.empty()) s[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(s[0])));
    return s;
}
}  // namespace

void BoardActionsFeature::action(const BuildTask& config, const BoardAction& a) {
    if (!status_.hardware_armed(a.title.empty() ? std::string("run a board action") : "run the board action \"" + a.title + "\"")) return;
    const std::string root = workspace_.build_root();
    // (What writes the chip, an erase, read-out protection: what blit
    // flashed last is no longer known to be there, and the next flash
    // writes the whole image. Asked first, and forgotten once it runs.)
    const bool writes = a.id != "reset" && a.id != "reset-ur" && a.id != "halt" && a.id != "resume" && a.id != "bootsel" && a.id != "bootloader" && a.id != "option-bytes" && a.id != "efuses";
    // (Whoever has the probe or the port lets go of it meanwhile, a debug
    // session, a serial monitor, and has it back: the session not after
    // what wrote the chip.)
    const DeviceClaim want = board_claim(config.board, root, lower_first(a.title));
    auto run = [this, root, writes, want](const BoardAction& act) {
        if (writes) board_.flash_forget();
        device_run(devices_, tasks_, status_, want, root, act.command, act.title, writes ? DeviceAfter::kUnknown : DeviceAfter::kAsWas);
    };
    if (a.irreversible) {
        if (!config.board.irreversible)
            return status_.notify(a.title + " is refused: " + a.effect + ". To allow it, add \"actions\": {\"irreversible\": true} to " + config.name + "'s board in .blit/run.json", 1);
        if (a.id == "burn-efuse") return table(config, "efuses");
        // (Asked once, the effect in words; the safe answer first, the command under.)
        status_.choose(a.title, {"Don't", a.effect + ". Do it."}, [a, run](int i) {
            if (i == 1) run(a);
        });
        if (!a.shown.empty()) status_.find_ask_footer("Runs: " + a.shown, true);
        return;
    }
    if (!a.effect.empty()) {  // (undone only by erasing the flash: asked, its effect in words)
        status_.choose(a.title, {"Don't", a.effect + ". Do it."}, [a, run](int i) {
            if (i == 1) run(a);
        });
        if (!a.shown.empty()) status_.find_ask_footer("Runs: " + a.shown, true);
        return;
    }
    if (a.erases) {  // (the flash's program and data go: asked, the safe answer first, the command under)
        const bool mass = a.id == "mass-erase";
        status_.choose(mass ? "Mass erase: the whole flash goes, the program and any data or keys kept in it, and cannot be had back" : a.title,
                         {"Don't", mass ? "Erase all of it" : "Erase it"}, [a, run](int i) {
            if (i == 1) run(a);
        });
        status_.find_ask_footer("Runs: " + a.shown, true);
        return;
    }
    if (a.id == "option-bytes" || a.id == "efuses") return table(config, a.id);
    run(a);
}

// The option bytes or eFuses read on a worker into a tab.
void BoardActionsFeature::table(const BuildTask& config, const std::string& kind) {
    if (ui_ && ui_->busy) return status_.notify("The board is being read already");
    auto ui = std::make_shared<ActionUi>();
    if (ui_) ui->doc = ui_->doc;
    ui_ = ui;
    ui->config = config;
    ui->kind = kind;
    for (const BoardAction& a : actions_for(config.board))
        if (a.id == kind) ui->read_cmd = a.command;
    panels_.view_open(&ui->doc, kind == "efuses" ? "eFuses" : "Option bytes");
    table_read({});
}

void BoardActionsFeature::table_read(const std::string& write) {
    if (!write.empty() && !status_.hardware_armed(ui_ && ui_->kind == "efuses" ? "burn an eFuse" : "write the option bytes")) return;
    ActionUi& ui = *ui_;
    ui.busy = true;
    ui.done = false;
    ui.after = write.empty() ? std::string() : write;
    if (!write.empty()) board_.flash_forget();  // (an option byte or an eFuse written: read-out protection's change erases the flash)
    table_fill(-1);
    std::shared_ptr<ActionUi> keep = ui_;
    const std::string root = workspace_.build_root();
    // (A write, then a read of all of them again if it went; the write's failure said as its own.)
    const std::string cmd = write.empty() ? ui.read_cmd : "{ " + write + "; } && { " + ui.read_cmd + "; }";
    if (ui.th.joinable()) ui.th.join();
    // (The board borrowed for it, until table_done.)
    devices_.devices().borrow(board_claim(ui.config.board, root, std::string(write.empty() ? "reading " : "writing ") + (ui.kind == "efuses" ? "its eFuses" : "its option bytes")),
                              [keep, root, cmd](u64 loan, const std::string& why) {
        keep->loan = loan;
        if (!loan) {
            std::lock_guard l(keep->mu);
            keep->out = why;
            keep->ok = false;
            keep->done = true;
            return post_wake(Wake::kBoardAction);
        }
        keep->th = std::jthread([keep, root, cmd] {
            std::string out;
            const bool ok = fs_run(root, "{ " + cmd + "; } 2>&1", &out, 180'000);
            std::lock_guard l(keep->mu);
            keep->out = std::move(out);
            keep->ok = ok;
            keep->done = true;
            post_wake(Wake::kBoardAction);
        });
    });
}

void BoardActionsFeature::table_done() {
    if (!ui_) return;
    ActionUi& ui = *ui_;
    {
        std::lock_guard l(ui.mu);
        if (!ui.done) return;
        ui.done = false;
    }
    ui.busy = false;
    if (ui.loan) devices_.devices().give_back(std::exchange(ui.loan, 0), ui.after.empty() ? DeviceAfter::kAsWas : DeviceAfter::kUnknown);
    std::vector<BoardValue> rows = ui.kind == "efuses" ? parse_efuses(ui.out) : parse_option_bytes(ui.out);
    if (rows.empty() && ui.kind != "efuses") rows = decode_option_registers(ui.config.board.chip, ui.out);  // (read through probe-rs or OpenOCD)
    if (rows.empty() || !ui.ok) {
        const std::string last = tool_error_line(ui.out);
        ui.why = (ui.after.empty() ? "Reading " : "Writing ") + std::string(ui.kind == "efuses" ? "the eFuses" : "the option bytes") + " failed" + (last.empty() ? std::string() : ": " + last);
        status_.notify(ui.why, 1);
    } else {
        ui.why.clear();
        if (!ui.after.empty()) status_.notify(ui.kind == "efuses" ? "eFuse burnt" : "Option byte written");
    }
    if (!rows.empty()) ui.rows = std::move(rows);
    table_fill(-1);
}

void BoardActionsFeature::table_fill(i64 at) {
    ActionUi& ui = *ui_;
    if (!panels_.tab_open(ui.doc)) return;
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    auto add = [&](std::string_view s, u8 st) {
        if (s.empty()) return;
        if (style.empty() ? st != 0 : style.back() != st) off.push_back(static_cast<u32>(text.size())), style.push_back(st);
        text += s;
    };
    ui.lines.clear();
    auto line = [&](int row) { add("\n", 0), ui.lines.push_back(row); };
    const bool fuses = ui.kind == "efuses";
    add(std::string(fuses ? "eFuses" : "Option bytes") + " of " + ui.config.name + "'s board" + (ui.config.board.chip.empty() ? std::string() : " (" + ui.config.board.chip + ")") + (ui.busy ? " \xC2\xB7 reading\xE2\x80\xA6" : ""), 0), line(-1);
    add(fuses ? (ui.config.board.irreversible ? "Enter burns one (asked first: it cannot be undone) \xC2\xB7 r reads them again" : "Read only: burning one cannot be undone (\"actions\": {\"irreversible\": true} allows it) \xC2\xB7 r reads them again")
              : "Enter writes one \xC2\xB7 r reads them again",
        4),
        line(-1);
    if (!ui.why.empty()) add(ui.why, 3), line(-1);
    size_t w = 0, vw = 0;
    for (const BoardValue& r : ui.rows) w = std::max(w, r.name.size()), vw = std::max(vw, r.value.size());
    std::string section = "\x01";
    for (size_t i = 0; i < ui.rows.size(); ++i) {
        const BoardValue& r = ui.rows[i];
        if (r.section != section) add((section = r.section).empty() ? std::string(" ") : r.section, 3), line(-1);
        add("  " + r.name + std::string(w - r.name.size(), ' ') + "  ", 0);
        add(r.value + std::string(vw - std::min(vw, r.value.size()), ' '), 3);
        add("  " + r.words + (r.writable ? "" : "  (read only)"), 4);
        line(static_cast<int>(i));
    }
    if (!text.empty() && text.back() == '\n') text.pop_back(), ui.lines.pop_back();
    panels_.view_fill(ui.doc, std::move(text), std::move(off), std::move(style), at, 0);
}

bool BoardActionsFeature::table_key(const SDL_KeyboardEvent& k) {
    if (!ui_ || !ui_->doc || !panels_.tab_in_front(ui_->doc)) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
    if (!panels_.view_keys()) return false;
    ActionUi& ui = *ui_;
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    const u64 at = docs_.front_cursor_line();
    const int row = at < ui.lines.size() ? ui.lines[at] : -1;
    if (k.key == SDLK_R && !shift) {
        panels_.key_taken();
        if (!ui.busy) table_read({});
        return true;
    }
    if ((k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) && !shift) {
        panels_.key_taken();
        if (row < 0 || ui.busy) return true;
        const BoardValue r = ui.rows[static_cast<size_t>(row)];
        const Board& b = ui.config.board;
        if (ui.kind == "efuses") {
            if (!b.irreversible) return status_.notify("Burning " + r.name + " is refused: an eFuse burnt stays burnt. To allow it, add \"actions\": {\"irreversible\": true} to " + ui.config.name + "'s board in .blit/run.json", 1), true;
            if (!r.writable) return status_.notify(r.name + " is write-protected"), true;
        } else if (!r.writable) {
            return status_.notify(r.name + " is read only here"), true;
        }
        status_.ask((ui.kind == "efuses" ? "Burn " : "Write ") + r.name + " (now " + r.value + ")", {}, [this, r](const std::string& typed) {
            if (!ui_ || typed.empty()) return;
            ActionUi& u = *ui_;
            const Board& bb = u.config.board;
            std::string word = typed;
            while (!word.empty() && word.back() == ' ') word.pop_back();
            if (word.empty()) return status_.notify("Nothing written: no value for " + r.name, 1);
            if (word.find_first_of(" \t;&|`$'\"\\") != std::string::npos) return status_.notify("A value is one word: " + typed, 1);
            std::string effect, cmd, shown;
            const std::string pre = board_prelude(bb);
            if (u.kind == "efuses") {
                effect = "Burning " + r.name + " to " + word + " cannot be undone: an eFuse's bits, once set, stay set for the life of the chip";
                cmd = pre + board_run_of("espefuse espefuse.py", "espefuse") + " --chip " + sh_word(chip_lower(bb.chip).empty() ? std::string("auto") : chip_lower(bb.chip)) + (bb.port.empty() ? std::string() : " -p " + sh_word(bb.port)) +
                      " --do-not-confirm burn-efuse " + sh_word(r.name) + " " + sh_word(word);
            } else if (r.mask) {  // (read from the registers, with no STM32CubeProgrammer: written through OpenOCD)
                effect = option_byte_effect(bb.chip, r.name, word);
                if (!effect.empty()) return status_.notify("Read-out protection level 2 is set only with STM32CubeProgrammer (the board's \"Set read-out protection to level 2\" action)", 1);
                char* end = nullptr;
                const unsigned long v = std::strtoul(word.c_str(), &end, 0);
                if (!end || *end) return status_.notify(word + " is not a number (0x1F, 31)", 1);
                const Stm32Options o = stm32_options(bb.chip);
                const std::string ocd = stm32_openocd(bb);
                if (o.family.empty() || ocd.empty()) return status_.notify("blit does not know how to write " + r.name + " on " + bb.chip, 1);
                if (r.reg < 0) {  // (RDP: OpenOCD's lock and unlock)
                    const int level = r.name == "RDPRT" ? (v ? 1 : 0) : v == 0xAA ? 0 : 1;
                    cmd = pre + stm32_rdp_set(bb, level);
                } else {
                    const u32 value = static_cast<u32>(v << r.shift) & r.mask;
                    if ((static_cast<u64>(v) << r.shift & ~static_cast<u64>(r.mask)) != 0) return status_.notify(word + " does not fit in " + r.name, 1);
                    char line[160];
                    std::snprintf(line, sizeof line, " -c 'reset halt' -c '%s option_write 0 0x%02X 0x%08X 0x%08X'%s -c exit", o.family.c_str(), r.reg, value, r.mask,
                                  o.family == "stm32l4x" ? " -c 'stm32l4x option_load 0'" : "");
                    cmd = pre + ocd + line;
                }
            } else {
                effect = option_byte_effect(bb.chip, r.name, word);
                shown = board_run_of("STM32_Programmer_CLI", "STM32_Programmer_CLI (STM32CubeProgrammer's)") + cubeprog_connect(bb) + " -ob " + sh_word(r.name + "=" + word);
                cmd = pre + shown;
                shown = board_shown(shown);
            }
            // (Any option byte: where the chip starts, what is protected, RDP
            // level 1 whose way back erases the flash. Asked first, what it
            // does in words, the command under.)
            if (effect.empty() && u.kind != "efuses") {
                status_.choose(r.name + " = " + word, {"Don't", option_byte_question(bb.chip, r.name, word) + ". Write it."}, [this, cmd](int i) {
                    if (i == 1 && ui_) table_read(cmd);
                });
                if (!shown.empty()) status_.find_ask_footer("Runs: " + shown, true);
                return;
            }
            if (effect.empty()) return table_read(cmd);
            if (!bb.irreversible) return status_.notify(r.name + "=" + word + " is refused: " + effect + ". To allow it, add \"actions\": {\"irreversible\": true} to " + u.config.name + "'s board in .blit/run.json", 1);
            status_.choose(r.name + " = " + word, {"Don't", effect + ". Do it."}, [this, cmd](int i) {
                if (i == 1 && ui_) table_read(cmd);
            });
        }, AskKeep::kNever);  // (an eFuse block may be a key)
        return true;
    }
    return false;
}

std::string BoardActionsFeature::table_dump() {
    if (!ui_ || !ui_->doc) return "no table";
    if (!panels_.tab_open(ui_->doc)) return "no table";
    std::string out = panels_.tab_text(ui_->doc);
    for (char& c : out)
        if (c == '\n') c = '|';
    return out;
}

bool BoardActionsFeature::table_busy() const { return ui_ && ui_->busy; }

}  // namespace blit

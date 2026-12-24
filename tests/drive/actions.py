"""Device actions without a debug session (src/app/appactions.cpp): "Board
actions…" lists what the board's flash tool can do (probe-rs here: erase,
recover, reset), an STM32's option bytes as a table through
STM32CubeProgrammer's CLI, each written with Enter, and an ESP32's eFuses
through espefuse; read-out protection level 2 and eFuse burns refused
unless the board opts in, then asked once. The tools are stand-ins that
say what they were given (tests/boardactions/ holds what they print).
"""

import os

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"

STM32 = '{ "configurations": [ { "name": "blinky", "program": "build/blinky.elf", "board": { "chip": "STM32F103C8", "probe": { "kind": "stlink", "serial": "066D", "usb": "0483:374b" }, "flash": "probe-rs"%s } } ] }\n'
ESP = '{ "configurations": [ { "name": "hello", "program": "build/hello.elf", "board": { "chip": "esp32s3", "serial": "/dev/ttyFAKE0"%s } } ] }\n'


def setup(t, run_json):
    t.init(INIT)
    t.env["HOME"] = t.path("home")
    os.makedirs(t.path("home"), exist_ok=True)
    t.write("p/.blit/run.json", run_json)
    t.write("p/main.c", "int main(void) { return 0; }\n")
    log = t.path("log")
    t.env["LOG"] = log
    t.env["OB"] = t.path("ob")
    here = os.path.join(t.here, "boardactions")
    t.write("bin/probe-rs", '#!/bin/sh\necho "probe-rs $*" >>"$LOG"\necho "Erasing ... done"\n', 0o755)
    # (The option bytes kept in a file: -ob NAME=VALUE changes them, displ prints them.)
    t.write(
        "bin/STM32_Programmer_CLI",
        """#!/bin/sh
echo "STM32_Programmer_CLI $*" >>"$LOG"
[ -f "$OB" ] || cp "%s/ob-displ.txt" "$OB"
for a; do
    case "$a" in
    *=*) n=${a%%%%=*}; v=${a#*=}; sed -i.was "s/^\\(     $n *: \\)[^ ]*/\\1$v/" "$OB"; echo "Option Bytes successfully programmed";;
    displ) cat "$OB";;
    esac
done
"""
        % here,
        0o755,
    )
    t.write("bin/espefuse", '#!/bin/sh\necho "espefuse $*" >>"$LOG"\ncat "%s/efuse-summary.txt"\n' % here, 0o755)
    t.env["PATH"] = t.path("bin") + os.pathsep + t.env["PATH"]
    # The tasks run in a login shell, whose start on macOS (path_helper)
    # puts /etc/paths.d's folders first: Homebrew's real probe-rs and
    # espefuse would come before these. The home's profile puts them back
    # in front, as a user's own profile does.
    for profile in (".zprofile", ".profile", ".bash_profile"):
        t.write("home/" + profile, 'PATH="%s:$PATH"\n' % t.path("bin"))
    return t.path("p")


def logged(t):
    try:
        with open(t.path("log")) as f:
            got = f.read().split("\n")[:-1]
        os.remove(t.path("log"))
        return got
    except OSError:
        return []


def run(t, p, script):
    out = t.once("workdir:%s;frame;%s" % (p, script), size="1400x900")
    return [l.replace(t.dir, "~") for l in out]


OPEN = "command:Board actions…"


def test_the_list_and_a_run(t):
    p = setup(t, STM32 % "")
    t.check(
        "the board's tool's actions, and the STM32's own",
        run(t, p, OPEN + ";finddump")[-1],
        "pick [] (Not listed, as it cannot be undone: Set read-out protection to level 2 (\"actions\": {\"irreversible\": true} on blinky's board in .blit/run.json lists it)) 6 : "
        ">Show the option bytes Remove read-out protection, level 1 to 0 (the flash is erased) Set read-out protection to level 1 (going back to level 0 erases the flash) Erase the chip (probe-rs erase) Reset the board (probe-rs reset) "
        "Mass-erase a chip that will not connect, connecting under reset (probe-rs erase --allow-erase-all --connect-under-reset: everything in its flash goes)",
    )
    t.check("mass erase: the warning, the safe answer first, the command under", run(t, p, OPEN + ";text:Mass-erase;key:Return;finddump")[-1],
            "pick [] (Runs: probe-rs erase --chip STM32F103C8 --probe 0483:374b:066D --allow-erase-all --connect-under-reset) 2 : >Don't Erase all of it")
    run(t, p, OPEN + ";text:Mass-erase;key:Return;key:Down;key:Return;buildwait")
    t.check("mass erase: run under reset", logged(t), ["probe-rs erase --chip STM32F103C8 --probe 0483:374b:066D --allow-erase-all --connect-under-reset"])
    t.check("erase: asked first, the safe answer first and the command under", run(t, p, OPEN + ";text:Erase the chip;key:Return;finddump")[-1],
            "pick [] (Runs: probe-rs erase --chip STM32F103C8 --probe 0483:374b:066D) 2 : >Don't Erase it")
    run(t, p, OPEN + ";text:Erase the chip;key:Return;key:Return;frame")
    t.check("Don't: nothing run", logged(t), [])
    run(t, p, OPEN + ";text:Erase the chip;key:Return;key:Down;key:Return;buildwait")
    t.check("erase: probe-rs with the board's chip and probe", logged(t), ["probe-rs erase --chip STM32F103C8 --probe 0483:374b:066D"])
    p = setup(t, STM32 % ', "actions": { "irreversible": true }')
    t.check("level 2 allowed by the board: listed, and asked with the command under", run(t, p, OPEN + ";text:level 2;key:Return;finddump")[-1].startswith(
            "pick [] (Runs: STM32_Programmer_CLI -c port=SWD sn=066D -ob RDP=0xCC) 2 : >Don't Read-out protection level 2 turns the chip's debug port off"), True)
    t.check("and nothing run", logged(t), [])


def test_a_dfu_board(t):
    p = setup(t, STM32.replace('"flash": "probe-rs"', '"flash": "dfu-util"') % "")
    t.check("the STM32's actions over USB, through its DFU boot ROM", run(t, p, OPEN + ";text:option bytes;key:Return;boardtablewait;boardtabledump") and logged(t), ["STM32_Programmer_CLI -c port=usb1 -ob displ"])


def test_option_bytes(t):
    p = setup(t, STM32 % "")
    got = run(t, p, OPEN + ";text:option bytes;key:Return;boardtablewait;boardtabledump")[-1]
    t.check(
        "read into a table",
        got,
        "Option bytes of blinky's board (STM32F103C8)|Enter writes one · r reads them again|Read Out Protection|  RDP         0xA5  Level 0, no protection|User Configuration|  WDG_SW      0x1   Software watchdog|  nRST_STOP   0x1   No reset generated when entering Stop mode|  nRST_STDBY  0x1   No reset generated when entering Standby mode|  Data0       0xFF  User data 0|  Data1       0xFF  User data 1|Write Protection|  WRP0        0xFF  Write protection not active on sectors 0-3",
    )
    t.check("through the board's probe", logged(t), ["STM32_Programmer_CLI -c port=SWD sn=066D -ob displ"])
    got = run(t, p, OPEN + ";text:option bytes;key:Return;boardtablewait;key:Down;key:Down;key:Down;key:Down;key:Down;key:Return;findwait;text:0x0;key:Return;finddump;key:Down;key:Return;boardtablewait;boardtabledump")
    t.check("asked first, what it does in words and the command under", [l for l in got if l.startswith("pick")][-1],
            "pick [] (Runs: STM32_Programmer_CLI -c port=SWD sn=066D -ob 'WDG_SW=0x0') 2 : >Don't The watchdog's start: started by hardware, firmware that does not feed it resets the chip over and over. Write it.")
    t.check("one written, then all read again", (got[-1].split("|")[5], [l for l in got if l.startswith("blit: ")][-1]), ("  WDG_SW      0x0   Software watchdog", "blit: Option byte written"))
    t.check("written as -ob NAME=VALUE", logged(t)[-2:], ["STM32_Programmer_CLI -c port=SWD sn=066D -ob WDG_SW=0x0", "STM32_Programmer_CLI -c port=SWD sn=066D -ob displ"])
    got = run(t, p, OPEN + ";text:option bytes;key:Return;boardtablewait;key:Down;key:Down;key:Down;key:Down;key:Down;key:Return;findwait;text: ;key:Return;finddump")
    t.check("no value but a space: nothing asked, said", got[-2:], ["blit: Nothing written: no value for WDG_SW", "closed"])
    t.check("and nothing written", [l for l in logged(t) if "WDG_SW=" in l], [])
    got = run(t, p, OPEN + ";text:option bytes;key:Return;boardtablewait;key:Down;key:Down;key:Down;key:Return;findwait;text:0xCC;key:Return")
    t.check("RDP to level 2: refused", got[-1].startswith("blit: RDP=0xCC is refused: Read-out protection level 2 turns the chip's debug port off"), True)
    t.check("nothing written", [l for l in logged(t) if "RDP" in l], [])
    p = setup(t, STM32 % ', "actions": { "irreversible": true }')
    got = run(t, p, OPEN + ";text:option bytes;key:Return;boardtablewait;key:Down;key:Down;key:Down;key:Return;findwait;text:0xCC;key:Return;finddump")
    t.check("allowed: asked once, the safe answer first", got[-1].startswith("pick [] 2 : >Don't Read-out protection level 2 turns the chip's debug port off"), True)
    run(t, p, OPEN + ";text:option bytes;key:Return;boardtablewait;key:Down;key:Down;key:Down;key:Return;findwait;text:0xCC;key:Return;key:Return;frame")
    t.check("Don't: nothing written", [l for l in logged(t) if "RDP" in l], [])


def test_efuses(t):
    p = setup(t, ESP % "")
    t.check("an ESP32's actions", run(t, p, OPEN + ";finddump")[-1],
            "pick [] (Not listed, as it cannot be undone: Burn an eFuse… (\"actions\": {\"irreversible\": true} on hello's board in .blit/run.json lists it)) 3 : >Erase the flash (esptool erase-flash) Reset the board (esptool, hard reset) Show the eFuses (espefuse summary)")
    got = run(t, p, OPEN + ";text:eFuses;key:Return;boardtablewait;boardtabledump")[-1].split("|")
    t.check("read only, the reason said", got[:4], ["eFuses of hello's board (esp32s3)", "Read only: burning one cannot be undone (\"actions\": {\"irreversible\": true} allows it) · r reads them again", "Config fuses", "  WR_DIS                  0                       Disable programming of individual eFuses"])
    t.check("espefuse on the board's port", logged(t), ["espefuse --chip esp32s3 -p /dev/ttyFAKE0 summary"])
    t.check("Enter: refused", run(t, p, OPEN + ";text:eFuses;key:Return;boardtablewait;key:Down;key:Down;key:Down;key:Return")[-1],
            "blit: Burning WR_DIS is refused: an eFuse burnt stays burnt. To allow it, add \"actions\": {\"irreversible\": true} to hello's board in .blit/run.json")


def test_a_script_needs_hardware_armed(t):
    # A board action run by a script (blit.run, then its keys) is refused
    # until the user arms hardware for scripts; the user's own runs.
    p = setup(t, STM32 % "")
    script = "lua:blit.run('Board actions…') blit.feed('Reset the board<CR>');buildwait"
    got = run(t, p, script)
    t.check("a script's reset: refused, and the user told", ("A script tried to run the board action \"Reset the board (probe-rs reset)\": hardware is not armed for scripts" in " ".join(got), logged(t)), (True, []))
    run(t, p, "command:Arm hardware for scripts;" + script)
    t.check("armed: the script's reset runs", logged(t), ["probe-rs reset --chip STM32F103C8 --probe 0483:374b:066D"])
    run(t, p, OPEN + ";text:Reset the board;key:Return;buildwait")
    t.check("the user's own: runs, not armed", logged(t), ["probe-rs reset --chip STM32F103C8 --probe 0483:374b:066D"])


def test_repeated(t):
    # "Repeat the last command" of one that erases: its list, then its own
    # question, are shown again and nothing runs without an answer; a
    # script's repeat is refused as its first run would be.
    p = setup(t, STM32 % "")
    erase = OPEN + ";text:mass erase;key:Return;findwait;key:Down;key:Return;buildwait;frame"
    run(t, p, erase)
    once = logged(t)
    t.check("the user's: asked, answered, run", len(once), 1)
    got = run(t, p, erase + ";key:cmd+';frame;finddump;frame")
    t.check("repeated: the list of actions again, not answered", got[-1].startswith("pick") and "Mass-erase a chip" in got[-1], True)
    t.check("and nothing run", logged(t), once)
    got = run(t, p, erase + ";key:cmd+';frame;text:mass erase;key:Return;findwait;finddump")
    t.check("its own question comes too, the safe answer first", ">Don't Erase all of it" in got[-1], True)
    t.check("and nothing run before it is answered", logged(t), once)
    run(t, p, erase + ";key:cmd+';frame;text:mass erase;key:Return;findwait;key:Return;frame;buildsettle")
    t.check("Don't: not run", logged(t), once)
    run(t, p, erase + ";key:cmd+';frame;text:mass erase;key:Return;findwait;key:Down;key:Return;buildwait")
    t.check("answered: run again", logged(t), once * 2)
    script = "lua:blit.run('Repeat the last command') blit.feed('Mass erase<CR>') blit.feed('<Down><CR>');frame;frame;buildsettle"
    got = run(t, p, erase + ";" + script)
    t.check("a script's repeat, not armed: refused, and the user told", ("hardware is not armed for scripts" in " ".join(got), logged(t)), (True, once))
    got = run(t, p, "command:Arm hardware for scripts;" + erase + ";lua:blit.run('Repeat the last command');frame;finddump")
    t.check("armed: still only shown", (got[-1].startswith("pick"), logged(t)), (True, once))

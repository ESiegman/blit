"""Flashing the board and programming an FPGA (flash.cpp, appflash.cpp):
each tool's command line for each kind of board, its progress and what it
came to on the Run button and the configuration's row, "only if changed"
(and Flash anyway; a failed or stopped flash never remembered as done),
the build run first, a failure's problem, the keys, the Boards view
(openFPGALoader's --scan-usb and --detect beside the probe picker's rows),
an RP2040's .uf2 copied to its boot ROM's volume, and a board on another
machine (tests/fake-ssh.sh stands in for ssh).

Each tool is a stand-in on the PATH that writes its name and arguments to
a log, then replays a sample of the tool's output (tests/replay.sh; the
samples of tests/progress/, and tests/flash/ for the Boards view, each
saying where it is from). The boot ROMs' volumes are folders here
(BLIT_UF2_VOLUMES), each with the INFO_UF2.TXT its boot ROM writes, whose
board "restarts" (the file taken away) once the copy is whole.
"""

import filecmp
import glob
import os
import re
import shutil
import struct
import subprocess
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import drive  # noqa: E402

F = "command:Flash the board;flashwait"
END = "go:a;go:b;buildwait;progressdump"
ESP = '"probe": {"kind": "esp-usb-jtag", "serial": "F4:12:FA:00:00:01", "usb": "303a:1001"}, "serial": {"port": "/dev/ttyACM3"}, "elf": "build/app.elf"'
STLINK = '"probe": {"kind": "stlink", "serial": "004D00283133510F37363734", "usb": "0483:374e"}, "chip": "STM32F411CEUx", "elf": "build/fw.elf"'
V2 = '"probe": {"kind": "stlink", "serial": "6068C3BF286068C3BF286068C3BF28", "usb": "0483:3748"}, "chip": "STM32H743XIHx", "elf": "build/fw.elf", "flash": "openocd"'
BASYS = '"probe": {"kind": "ftdi", "serial": "210183A8F2C1", "usb": "0403:6010"}'
PICO = '"probe": {"kind": "pico-serial", "serial": "A58565170D696C53", "usb": "2e8a:000a"}, "serial": {"port": "/dev/ttyACM7"}'
BOOT = '"probe": {"kind": "rp-boot", "usb": "2e8a:0003"}'
DFU = '"probe": {"kind": "dfu", "serial": "205F34915741", "usb": "0483:df11"}, "elf": "build/fw.elf", "flash": {"address": "0x08000000"}'
PROBE_RS = "probe-rs download --chip STM32F411CEUx --probe 0483:374e:004D00283133510F37363734 --non-interactive --verify --reset build/fw.elf"
FLASHED = "button: ▶ fw · Flashed 1 KB in N s, verified | row: done · Flashed 1 KB in N s, verified"
PICKER = "fpga ftdi 0403:6010: Digilent FT2232 (FPGA)  210183A8F2C1  /dev/ttyUSB1 | probe stlink 0483:374e: ST-LINK V3E  004D00283133510F37363734  /dev/ttyACM0"
TOOLS = ("esptool", "openocd", "openocd-esp32", "probe-rs", "JLinkExe", "openFPGALoader", "vivado", "picotool", "dfu-util", "pyocd", "STM32_Programmer_CLI", "iceprog", "ecpprog", "pgrcmd")

# The stand-ins: each writes its name and its arguments (one with a space
# in it quoted) to the log, J-Link's command file under it, then replays
# the sample named in $SAMPLE. openFPGALoader asked for --scan-usb or
# --detect replays $OFL_SCAN or $OFL_DETECT instead. What a flash that went
# well wrote is kept by a stand-in chip (fakechip.py), which a read (blit's
# read-back of what it flashed last) answers from, unlogged.
STANDIN = """#!/bin/sh
case "${1:-}" in
    --scan-usb) exec sh "HERE/replay.sh" "$OFL_SCAN" ;;
    --detect) printf '%s %s\\n' "TOOL" "$*" >>"$OFL_LOG"; exec sh "HERE/replay.sh" "$OFL_DETECT" ;;
esac
case " $* " in
    *" read "*|*"mdw "*|*" -r32 "*|*" cmd "*) exec "PY" "HERE/drive/fakechip.py" read "TOOL" "$@" ;;
esac
{
    printf '%s' "TOOL"
    for a in "$@"; do case $a in *' '*) printf " '%s'" "$a" ;; *) printf ' %s' "$a" ;; esac; done
    echo
    case " $* " in *" -CommandFile "*|*" -source "*) for a in "$@"; do f=$a; done; sed 's/^/  | /' "$f" ;; esac
} >>"$LOG"
[ -n "${MCS:-}" ] && : >"$f.mcs" && : >"$f.prm"  # (what Vivado's write_cfgmem writes beside the Tcl file)
sh "HERE/replay.sh" "$(cat "$SAMPLE")"
s=$?
[ $s -eq 0 ] && "PY" "HERE/drive/fakechip.py" write "$@" 2>/dev/null
exit $s
"""

# mkelf FILE LOADED TAIL: a 32-bit ARM ELF whose one PT_LOAD segment (at
# 0x08000000) is 256 bytes of LOADED, followed by 64 bytes of TAIL that no
# segment loads (as debug information is). (A script: a case runs it from
# blit's Lua.)
MKELF = """#!/bin/sh
exec perl -e '
    my ($file, $loaded, $tail) = @ARGV;
    my $eh = pack("a4CCCx9vvVVVVVvvvvvv", "\\x7fELF", 1, 1, 1, 2, 40, 1, 0x08000000, 52, 0, 0, 52, 32, 1, 40, 0, 0);
    my $ph = pack("VVVVVVVV", 1, 84, 0x08000000, 0x08000000, 256, 256, 5, 4);
    open(my $f, ">", $file) or die; binmode $f;
    print $f $eh, $ph, $loaded x 256, $tail x 64;
' "$@"
"""

FLASHER_ARGS = """{
    "write_flash_args" : [ "--flash_mode", "dio",
                           "--flash_size", "2MB",
                           "--flash_freq", "80m" ],
    "flash_settings" : {
        "flash_mode": "dio",
        "flash_size": "2MB",
        "flash_freq": "80m"
    },
    "flash_files" : {
        "0x0" : "bootloader/bootloader.bin",
        "0x10000" : "app.bin",
        "0x8000" : "partition_table/partition-table.bin"
    },
    "bootloader" : { "offset" : "0x0", "file" : "bootloader/bootloader.bin", "encrypted" : "false" },
    "app" : { "offset" : "0x10000", "file" : "app.bin", "encrypted" : "false" },
    "extra_esptool_args" : {
        "after"  : "hard_reset",
        "before" : "default_reset",
        "stub"   : true,
        "chip"   : "esp32s3"
    }
}
"""
OTHER = "UF2 Bootloader v1.0\nModel: Some Other Board\nBoard-ID: OTHER-1\n"
RPI_RP2 = "UF2 Bootloader v3.0\nModel: Raspberry Pi RP2\nBoard-ID: RPI-RP2\n"


def standin(t, tool):
    t.write("bin/" + tool, STANDIN.replace("HERE", t.here).replace("TOOL", tool).replace("PY", sys.executable), 0o755)


def mkelf(t, file, loaded, tail):
    subprocess.run([t.path("mkelf"), file, loaded, tail], check=True)


def mkuf2(t, file, n, family=0xE48BFF56):
    """A UF2 of n 512-byte blocks, 256 bytes of each for the flash from
    0x10000000, of that family (the RP2040's, unless said)."""
    with open(file, "wb") as f:
        for i in range(n):
            f.write(struct.pack("<8I", 0x0A324655, 0x9E5D5157, 0x2000, 0x10000000 + 256 * i, 256, i, n, family) + bytes([i % 256]) * 256 + b"\0" * 220 + struct.pack("<I", 0x0AB16F30))


def setup(t, *parts):
    """What the suite has as it starts: the stand-ins on the PATH, mkelf, the
    project (proj/: run.json with one configuration, its board as each case
    writes it; build/fw.elf), a home, the fake ssh's home (there/). And
    what earlier cases leave there for the later ones, as parts asks:
    esp (an ESP-IDF build), fwbin (build/fw.bin), bits (bitstreams, the
    newest build/top.bit), pico (a Pico SDK build), volumes (the boot ROMs'
    volumes), usb (the Boards view's devices)."""
    for d in ("home", "hold", "there", "bin", "proj/.blit", "proj/build"):
        os.makedirs(t.path(d), exist_ok=True)
    for tool in TOOLS:
        standin(t, tool)
    t.write("mkelf", MKELF, 0o755)
    t.env.update(
        HOME=t.path("home"),
        REPLAY_HOLD=t.path("hold"),
        BLIT_SSH=os.path.join(t.here, "fake-ssh.sh"),
        BLIT_FAKE_HOME=t.path("there"),
        LOG=t.path("log"),
        SAMPLE=t.path("sample"),  # (the sample the next tool run replays)
        OFL_LOG=t.path("ofl-log"),
        PATH=t.path("bin") + os.pathsep + t.env["PATH"],
    )
    P = t.path("proj")
    mkelf(t, P + "/build/fw.elf", "A", "x")
    if "esp" in parts:
        esp_build(t)
    if "fwbin" in parts:
        t.write("proj/build/fw.bin", "raw")
    if "bits" in parts:
        t.write("proj/build/old/top.bit", "old")
        old = time.mktime((2026, 1, 1, 0, 0, 0, 0, 0, -1))
        os.utime(P + "/build/old/top.bit", (old, old))
        t.write("proj/build/top.bit", "bits")
    if "pico" in parts:
        pico_build(t)
    if "volumes" in parts:
        volumes(t)
    if "usb" in parts:
        usb(t)
    return P


def esp_build(t):
    """ESP-IDF's build: its files, and flasher_args.json (written as ESP-IDF
    v5.5's components/esptool_py/flasher_args.json.in writes it)."""
    t.write("proj/build/bootloader/bootloader.bin", "boot")
    t.write("proj/build/partition_table/partition-table.bin", "parts")
    t.write("proj/build/app.bin", "app")
    t.write("proj/build/flasher_args.json", FLASHER_ARGS)


def pico_build(t):
    """A Pico SDK build's outputs beside each other, as on the owner's Pico's
    blinky (pico-sdk 2.3.1: NAME.elf, NAME.uf2, NAME.bin); its CMakeCache.txt."""
    P = t.path("proj")
    mkelf(t, P + "/build/blinky.elf", "P", "x")
    mkuf2(t, P + "/build/blinky.uf2", 16)
    t.write("proj/build/blinky.bin", "raw")
    t.write("proj/build/CMakeCache.txt", "PICO_SDK_PATH:PATH=/Users/eren/pico/pico-sdk\nPICO_PLATFORM:STRING=rp2040\n")


def volumes(t):
    """The boot ROMs' volumes: an RP2040's, another board's, and an RP2350's folder (no INFO_UF2.TXT yet)."""
    t.write("volumes/RPI-RP2/INFO_UF2.TXT", RPI_RP2)
    t.write("volumes/Other/INFO_UF2.TXT", OTHER)
    os.makedirs(t.path("volumes/RP2350"))
    t.env["BLIT_UF2_VOLUMES"] = t.path("none") + os.pathsep + t.path("volumes")


def usb(t):
    """The devices: a Basys 3's FT2232 (its console on interface B) and an
    ST-LINK, as Linux's /sys/bus/usb/devices has them (tests/drive/probes.py's)."""

    def dev(folder, vid, pid, manufacturer, product, serial):
        for f, v in (("idVendor", vid), ("idProduct", pid), ("bDeviceClass", "00"), ("manufacturer", manufacturer), ("product", product), ("serial", serial)):
            t.write("usb/%s/%s" % (folder, f), v + "\n")

    def iface(folder, number, tty):  # (cdc-acm's tty/ttyACM0, a usb-serial driver's ttyUSB0/tty/ttyUSB0)
        os.makedirs(t.path("usb", folder, tty))
        t.write("usb/%s/bInterfaceNumber" % folder, number + "\n")

    dev("1-1", "0483", "374e", "STMicroelectronics", "STLINK-V3", "004D00283133510F37363734")
    iface("1-1:1.1", "01", "tty/ttyACM0")
    dev("1-7", "0403", "6010", "Digilent", "Digilent USB Device", "210183A8F2C1")
    iface("1-7:1.0", "00", "ttyUSB0/tty/ttyUSB0")
    iface("1-7:1.1", "01", "ttyUSB1/tty/ttyUSB1")
    t.env["BLIT_USB_ROOT"] = t.path("usb")


def board(t, json):
    t.write("proj/.blit/run.json", '{"configurations": [{"name": "fw", "program": "build/fw.elf", "board": %s}]}\n' % json)


def picoboard(t, json):
    t.write("proj/.blit/run.json", '{"configurations": [{"name": "blinky", "program": "build/blinky", "board": %s}]}\n' % json)


def go(t, script):
    """go:NAME in a script: the sample let go on past its "@hold NAME"."""
    return re.sub(r"go:([a-z]*)", lambda m: "lua:io.open('%s/%s','w'):close()" % (t.path("hold"), m.group(1)), script)


def flash(t, sample, script, folder=None, init=None, scan="none", detect="none", timed=False, env=None):
    """The sample the tool replays, and the script run in folder (the
    project, or ssh://...); what the script printed, then the log. (A run's
    time, where the tool does not give it, as N, unless timed.)"""
    for f in glob.glob(t.path("hold", "*")) + glob.glob(t.path("log")):
        os.remove(f)
    t.write("sample", "%s/progress/%s.txt\n" % (t.here, sample))
    script = go(t, script)
    e = {"BLIT_INIT": init or t.path("init.lua"), "OFL_SCAN": "%s/flash/ofl-scan-%s.txt" % (t.here, scan), "OFL_DETECT": "%s/flash/ofl-detect-%s.txt" % (t.here, detect)}
    e.update(env or {})
    if folder and "://" in folder:
        out = t.once("frame;" + script, folder, size="3000x700", env=e)
    else:
        # (blit started in the folder it works in: the tasks it looks for as it
        # starts are that folder's, not those of wherever the suite runs.)
        folder = folder or t.path("proj")
        out = t.once("workdir:%s;frame;%s" % (folder, script), size="3000x700", env=e, cwd=folder)
    out = [l.replace(t.dir, "~") for l in out]
    if not timed:
        out = [re.sub(r" in [0-9.]+ (?:µs|ms|s)", " in N s", l) for l in out]
    if os.path.exists(t.path("log")):
        with open(t.path("log")) as f:
            for l in f.read().split("\n")[:-1]:
                l = re.sub(r"-CommandFile [^ ]*", "-CommandFile FILE", l.replace(t.dir, "~"))
                out.append(re.sub(r"-source [^ ]*", "-source FILE", l))
    return "\n".join(out)


def said(t, script, env=None):
    """The last line a run in the project printed (with nothing replaced)."""
    out = t.once("workdir:%s;frame;%s" % (t.path("proj"), script), size="3000x700", env=env, cwd=t.path("proj"))
    return out[-1] if out else ""


def last(got, n=1):
    return "\n".join(got.split("\n")[-n:])


def grep(got, *patterns, v=False):
    return "\n".join(l for l in got.split("\n") if any(re.search(p, l) for p in patterns) != v)


def runs(t):
    with open(t.path("log")) as f:
        return "%d runs" % len(f.read().split("\n")[:-1])


def without(t, d, *programs):
    """d made a PATH on which those programs are not installed (tests/without.sh)."""
    subprocess.run(["sh", "-c", '. "$1/without.sh" && d=$2 && shift 2 && without "$d" "$@"', "sh", t.here, d] + list(programs), check=True)


def restarts(t, vol, name="blinky.uf2"):
    """The board taking the copy and restarting, as the copy finishes: once
    vol/NAME is whole, its INFO_UF2.TXT taken away."""

    def whole():
        try:
            return os.path.getsize(os.path.join(vol, name)) == 8192
        except OSError:
            return False

    def watch():
        if drive.wait_for(whole, 10):
            try:
                os.remove(os.path.join(vol, "INFO_UF2.TXT"))
            except OSError:
                pass

    th = threading.Thread(target=watch, daemon=True)
    th.start()
    return th


# ---------------------------------------------------------------- each tool


def test_an_esp32_s3_esp_idf(t):
    # An ESP32-S3 on its USB-Serial/JTAG, an ESP-IDF project: esptool (the
    # probe's kind says it), the files and addresses flasher_args.json gives
    # (written as ESP-IDF v5.5's components/esptool_py/flasher_args.json.in
    # writes it), its options and resets in esptool v5's words.
    setup(t, "esp")
    board(t, "{%s}" % ESP)
    t.check(
        "ESP32-S3, ESP-IDF: esptool with flasher_args.json's files, its progress, then the summary",
        flash(t, "esptool5", F + ";progresswait:Program 38%;progressdump;" + END, timed=True),
        """button: ■ Program 38% 32.0/82.8 KB | row: Program 38% 32.0/82.8 KB
button: ▶ fw · Flashed 170.5 KB in 8.8 s, verified | row: done · Flashed 170.5 KB in 8.8 s, verified
esptool --chip esp32s3 -p /dev/ttyACM3 --before default-reset --after hard-reset write-flash --flash-mode dio --flash-size 2MB --flash-freq 80m 0x0 build/bootloader/bootloader.bin 0x8000 build/partition_table/partition-table.bin 0x10000 build/app.bin""",
    )


def test_an_esp32_s3_arduino(t):
    # The same board with an Arduino sketch: run.json has its probe and port
    # alone, as choosing them writes it. The chip and the program are the
    # sketch's own (sketch.yaml's FQBN, build/NAME.ino.elf), and the files
    # those of flash_args, which the core (3.3) writes in place of
    # flasher_args.json.
    setup(t)
    t.write("proj/proj.ino", "void setup() {}\nvoid loop() {}\n")
    t.write("proj/sketch.yaml", "default_fqbn: esp32:esp32:esp32s3\n")
    for f in ("proj.ino.bootloader.bin", "proj.ino.partitions.bin", "boot_app0.bin", "proj.ino.bin", "proj.ino.elf"):
        t.write("proj/build/" + f, f)
    t.write("bin/arduino-cli", "#!/bin/sh\nexit 0\n", 0o755)  # (the sketch built first)
    t.write("proj/build/flash_args", "--flash-mode dio --flash-freq 80m --flash-size 16MB\n0x0 proj.ino.bootloader.bin\n0x8000 proj.ino.partitions.bin\n0xe000 boot_app0.bin\n0x10000 proj.ino.bin\n")
    t.write("proj/.blit/run.json", '{"configurations": [{"name": "proj", "program": "build/proj.ino.elf", "board": {%s}}]}\n' % ESP.split(', "elf"')[0])
    t.check(
        "ESP32-S3, Arduino: esptool with flash_args' files",
        flash(t, "esptool5", F + ";" + END, timed=True).split("\n")[-1],
        "esptool --chip esp32s3 -p /dev/ttyACM3 write-flash --flash-mode dio --flash-freq 80m --flash-size 16MB 0x0 build/proj.ino.bootloader.bin 0x8000 build/proj.ino.partitions.bin "
        "0xe000 build/boot_app0.bin 0x10000 build/proj.ino.bin",
    )
    got = " ".join(t.once("workdir:%s;frame;buildsettle;boardplan" % t.path("proj")))
    t.check("and the debugger's: the chip's gdb and target", ("xtensa-esp32s3-elf-gdb" in got, "target/esp32s3.cfg" in got, "proj.ino.elf" in got), (True, True, True))


def test_through_espressifs_openocd(t):
    # The same board through Espressif's OpenOCD: program_esp for each file,
    # the interface and target for the probe and the chip; its failure (no
    # board) a problem.
    setup(t, "esp")
    board(t, '{%s, "flash": "openocd"}' % ESP)
    t.check(
        "ESP32-S3 through Espressif's OpenOCD: program_esp, and a failure's problem",
        flash(t, "openocd-esp32-fail", F + ";buildwait;progressdump;scandump"),
        """button: ▶ fw · 1 error | row: failed: exited with code 1
problems: 1
E openocd:1 OpenOCD init failed: esp_usb_jtag: could not find or open device!
openocd-esp32 -f interface/esp_usb_jtag.cfg -c 'adapter serial F4:12:FA:00:00:01' -f target/esp32s3.cfg -c 'program_esp build/bootloader/bootloader.bin 0x0 verify' -c 'program_esp build/partition_table/partition-table.bin 0x8000 verify' -c 'program_esp build/app.bin 0x10000 verify reset exit'""",
    )


def test_on_its_usb_serial_bridge(t):
    # The same board on its USB serial bridge (a CH343 on the ESP32-S3 DevKit's
    # UART port), chosen in the picker: a serial port with no probe and no
    # chip. esptool, since the ESP-IDF build beside the configuration's
    # program wrote flasher_args.json, whose chip it takes; without one, said.
    P = setup(t, "esp")
    board(t, '{"serial": {"port": "/dev/ttyACM0"}}')
    t.check(
        "a serial bridge with an ESP-IDF build: esptool, the chip from flasher_args.json",
        flash(t, "esptool5", F + ";" + END, timed=True),
        """button: ▶ fw · Flashed 170.5 KB in 8.8 s, verified | row: done · Flashed 170.5 KB in 8.8 s, verified
esptool --chip esp32s3 -p /dev/ttyACM0 --before default-reset --after hard-reset write-flash --flash-mode dio --flash-size 2MB --flash-freq 80m 0x0 build/bootloader/bootloader.bin 0x8000 build/partition_table/partition-table.bin 0x10000 build/app.bin""",
    )
    os.remove(P + "/build/flasher_args.json")
    t.check(
        "a serial bridge with no ESP-IDF build: said",
        said(t, F),
        "blit: fw's board is a serial port with no flash tool or chip, and no ESP32 build says one (board.flash, or board.chip)",
    )


def test_flash_while_the_picker_is_on_its_way(t):
    # Flash with no board asks for the probe first. Asked while the picker's
    # devices are still being listed, it goes on once one is chosen too.
    P = setup(t, "esp", "usb")
    pick = "probewait;text:ST-LINK;key:Return;probewait;flashwait;settle;progressdump"
    got = []
    for before in ("", "command:Choose the probe;"):
        t.write("proj/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "build/fw.elf", "cwd": "." } ] }')
        got.append(flash(t, "probe-rs", before + "command:Flash the board;" + pick).split("\n")[-1])
    t.check("the flash asked for goes on", got[0].startswith("probe-rs download"), True)
    t.check("and while the picker is on its way", got[1], got[0])


def test_an_st_link(t):
    # An ST-LINK: probe-rs (its kind says it), the probe by its ids and serial
    # number, verified and reset; its bars.
    setup(t, "esp")
    board(t, "{%s}" % STLINK)
    t.check(
        "ST-LINK: probe-rs, its bars, the summary",
        flash(t, "probe-rs", F + ";progresswait:Program 0%;progressdump;" + END, timed=True),
        """button: ■ Program 0% | row: Erase ✓ · Program 0%
button: ▶ fw · Flashed 1 KB in 2.07 s, verified | row: done · Flashed 1 KB in 2.07 s, verified
""" + PROBE_RS,
    )


def test_repeated(t):
    # "Repeat the last command" of a flash: the user's runs, as the command
    # itself does (it asks nothing); a script's only once hardware is armed.
    setup(t)
    board(t, "{%s}" % STLINK)
    again = "command:Flash anyway;flashwait;buildwait;frame;"

    def writes(script):
        got = flash(t, "probe-rs", go(t, "go:a;go:b;") + script)
        return got, len([l for l in got.split("\n") if l.startswith("probe-rs download")])

    t.check("the user's repeat flashes again", writes(again + "key:cmd+';flashwait;buildwait")[1], 2)
    got, n = writes(again + "lua:blit.run('Repeat the last command');frame;frame;buildsettle")
    t.check("a script's, not armed: refused, and the user told", ("A script tried to flash the board: hardware is not armed for scripts" in got, n), (True, 1))
    got, n = writes(again + "lua:blit.feed(\"%s\");frame;frame;buildsettle" % ("<D-'>" if t.mac else "<C-'>"))
    t.check("nor by its keys", ("A script tried to flash the board: hardware is not armed for scripts" in got, n), (True, 1))
    t.check("armed by the user: it flashes", writes("command:Arm hardware for scripts;" + again + "lua:blit.run('Repeat the last command');flashwait;buildwait")[1], 2)


def test_an_st_link_through_openocd(t):
    # The same through OpenOCD: the ST-LINK's interface, its serial number, the
    # STM32F4's target, program verify reset exit.
    setup(t, "esp")
    board(t, '{%s, "flash": "openocd"}' % STLINK)
    t.check(
        "ST-LINK through OpenOCD",
        flash(t, "openocd", F + ";progresswait:Program;progressdump;" + END),
        """button: ■ Program | row: Program
button: ▶ fw · Flashed in N s, verified | row: done · Flashed in N s, verified
openocd -f interface/stlink.cfg -c 'adapter serial 004D00283133510F37363734' -f target/stm32f4x.cfg -c 'program build/fw.elf verify reset exit'""",
    )
    # An ST-LINK V2, the lab box's clone: its serial number 12 bytes of binary,
    # which Linux reads as these (sysfs, in UTF-8) and OpenOCD in a language of
    # its own as others, so OpenOCD is given where it is plugged in; the
    # H743's target. Not plugged in: its serial number, as ever.
    t.write("usb-v2/6-3/idVendor", "0483\n")
    t.write("usb-v2/6-3/idProduct", "3748\n")
    t.write("usb-v2/6-3/bDeviceClass", "00\n")
    t.write("usb-v2/6-3/product", "STM32 STLink\n")
    t.write("usb-v2/6-3/serial", b"\140\150\303\277\050\140\150\303\277\050\140\150\303\277\050\n")
    board(t, "{%s}" % V2)
    plugged = {"BLIT_USB_ROOT": t.path("usb-v2")}
    t.check(
        "an ST-LINK V2 through OpenOCD: by where it is plugged in",
        last(flash(t, "openocd", F + ";" + END, env=plugged)),
        "openocd -f interface/stlink-dap.cfg -c 'transport select dapdirect_swd' -c 'adapter usb location 6-3' -f target/stm32h7x_dual_bank.cfg -c 'stm32h7x.cpu0 configure -event examine-start { catch { stm32h7x.dap apreg 2 4 0xE00E1004; stm32h7x.dap apreg 2 0xc 0x00700007 } }' -c 'program build/fw.elf verify reset exit'",
    )
    # Plugged in again, the clone gives another serial number (the lab box's,
    # the second time): the one ST-LINK V2 there is taken all the same, and
    # probe-rs given the serial number it has now.
    t.write("usb-v2/6-3/serial", b"7\303\277g\006BB20P!\010W\n")
    t.check(
        "(its serial number changed since: the one there is)",
        last(flash(t, "openocd", F + ";" + END, env=plugged)),
        "openocd -f interface/stlink-dap.cfg -c 'transport select dapdirect_swd' -c 'adapter usb location 6-3' -f target/stm32h7x_dual_bank.cfg -c 'stm32h7x.cpu0 configure -event examine-start { catch { stm32h7x.dap apreg 2 4 0xE00E1004; stm32h7x.dap apreg 2 0xc 0x00700007 } }' -c 'program build/fw.elf verify reset exit'",
    )
    board(t, "{%s}" % V2.replace('"flash": "openocd"', '"flash": "probe-rs"'))
    t.check(
        "(and probe-rs given its serial number now)",
        last(flash(t, "probe-rs", F + ";" + END, env=plugged)),
        "probe-rs download --chip STM32H743XIHx --probe 0483:3748:37C3BF67064242323050210857 --non-interactive --verify --reset build/fw.elf",
    )
    board(t, "{%s}" % V2)
    shutil.rmtree(t.path("usb-v2/6-3"))
    t.check(
        "(not plugged in: its serial number)",
        last(flash(t, "openocd", F + ";" + END, env=plugged)),
        "openocd -f interface/stlink-dap.cfg -c 'transport select dapdirect_swd' -c 'adapter serial 6068FF286068FF286068FF28' -f target/stm32h7x_dual_bank.cfg -c 'stm32h7x.cpu0 configure -event examine-start { catch { stm32h7x.dap apreg 2 4 0xE00E1004; stm32h7x.dap apreg 2 0xc 0x00700007 } }' -c 'program build/fw.elf verify reset exit'",
    )


def test_a_cmsis_dap_with_a_bin(t):
    # The Raspberry Pi Debug Probe (CMSIS-DAP) with a raw .bin: probe-rs given
    # its format and address.
    setup(t, "esp", "fwbin")
    board(t, '{"probe": {"kind": "cmsis-dap", "serial": "E6633861A3978538", "usb": "2e8a:000c"}, "chip": "RP2040", "elf": "build/fw.bin", "flash": {"address": "0x10000000"}}')
    t.check(
        "CMSIS-DAP with a .bin: its format and address; a failure's problem",
        flash(t, "probe-rs-fail", F + ";buildwait;progressdump;scandump"),
        """button: ▶ fw · 1 error | row: failed: exited with code 1
problems: 1
E probe-rs:1 No connected probes were found.
probe-rs download --chip RP2040 --probe 2e8a:000c:E6633861A3978538 --non-interactive --binary-format bin --base-address 0x10000000 --verify --reset build/fw.bin""",
    )


def test_a_j_link(t):
    # A J-Link: J-Link Commander with a command file made for the run.
    setup(t, "esp", "fwbin")
    board(t, '{"probe": {"kind": "jlink", "serial": "000801234567", "usb": "1366:1015"}, "chip": "STM32F411RE", "elf": "build/fw.elf"}')
    t.check(
        "J-Link: J-Link Commander and its command file",
        flash(t, "jlink", F + ";" + END, timed=True),
        """button: ▶ fw · Flashed 128 KB in 3.94 s, verified | row: done · Flashed 128 KB in 3.94 s, verified
JLinkExe -NoGui 1 -ExitOnError 1 -USB 000801234567 -CommandFile FILE
  | device STM32F411RE
  | si SWD
  | speed 4000
  | connect
  | loadfile build/fw.elf
  | r
  | g
  | exit""",
    )
    without(t, t.path("nojlink"), "JLinkExe")
    t.check("a tool not on the PATH: said, naming this machine", said(t, F + ";buildwait", env={"BLIT_PROGRAM_DIRS": "", "PATH": t.path("nojlink")}), "blit: JLinkExe is not installed on %s" % t.machine)


def test_a_basys_3(t):
    # A Basys 3: openFPGALoader with the board's name and its cable's serial
    # number, the newest bitstream the build made, into SRAM; the FPGA's flash
    # with -f and --verify.
    setup(t, "esp", "fwbin", "bits")
    board(t, '{%s, "flash": {"tool": "openfpgaloader", "board": "basys3"}}' % BASYS)
    t.check(
        "Basys 3: openFPGALoader into SRAM, the newest bitstream",
        flash(t, "ofl-sram", F + ";progresswait:Load 32%;progressdump;" + END),
        """button: ■ Load 32% | row: Load 32%
button: ▶ fw · Loaded into SRAM in N s | row: done · Loaded into SRAM in N s
openFPGALoader -b basys3 --usb-serial-num 210183A8F2C1 build/top.bit""",
    )
    t.check(
        "the FPGA's flash: asked first, the safe answer first and the command under",
        [l for l in flash(t, "ofl-flash", "command:Program the FPGA's flash;flashwait;finddump;key:Return;buildwait").split("\n") if l.startswith("pick")],
        ["pick [] (Runs: ~/bin/openFPGALoader -b basys3 --usb-serial-num 210183A8F2C1 -f --verify build/top.bit) 2 : >Don't Write it: the board starts from it from now on, in place of what its flash holds"],
    )
    t.check(
        "Basys 3: the FPGA's flash, verified",
        flash(t, "ofl-flash", "command:Program the FPGA's flash;flashwait;key:Down;key:Return;progresswait:Program 38%;progressdump;" + END),
        """button: ■ Program 38% | row: Load ✓ · Erase ✓ · Program 38%
button: ▶ fw · Flashed in N s, verified | row: done · Flashed in N s, verified
openFPGALoader -b basys3 --usb-serial-num 210183A8F2C1 -f --verify build/top.bit""",
    )
    board(t, '{%s, "bitstream": "build/old/top.bit"}' % BASYS)
    t.check(
        "an FTDI board with no tool said: openFPGALoader on Digilent's cable; the board's own bitstream",
        last(flash(t, "ofl-sram", "command:Program the FPGA (SRAM);flashwait;" + END)),
        "openFPGALoader -c digilent --usb-serial-num 210183A8F2C1 build/old/top.bit",
    )
    board(t, "{%s}" % STLINK)
    t.check("programming an FPGA with an MCU's board: said", said(t, "command:Program the FPGA (SRAM);flashwait"), "blit: fw's board is not an FPGA's (it is flashed with probe-rs)")


TCL_SRAM = """vivado -mode batch -nojournal -nolog -notrace -source FILE
  | set ours [catch {close [socket localhost 3121]}]
  | open_hw_manager
  | connect_hw_server -allow_non_jtag
  | open_hw_target [lindex [get_hw_targets */210183A8F2C1*] 0]
  | set d [lindex [get_hw_devices -filter {PART =~ x*}] 0]
  | foreach h [get_hw_devices] {if {[string match [get_property PART $h]* xc7a35tcpg236-1]} {set d $h}}
  | if {[string match [get_property PART $d]* xc7a35tcpg236-1] == 0} {puts {ERROR: No device on the cable is a xc7a35tcpg236-1}; exit 1}
  | current_hw_device $d
  | set_property PROGRAM.FILE build/top.bit [current_hw_device]
  | program_hw_devices [current_hw_device]
  | close_hw_target
  | disconnect_hw_server
  | close_hw_manager
  | if {$ours} {catch {exec pkill -u $::env(USER) -x hw_server}; catch {exec pkill -u $::env(USER) -x cs_server}}"""

TCL_FLASH = """vivado -mode batch -nojournal -nolog -notrace -source FILE
  | set ours [catch {close [socket localhost 3121]}]
  | set p [lindex [get_cfgmem_parts mx25l3273f-spi-x1_x2_x4] 0]
  | set m [info script].mcs
  | write_cfgmem -force -format mcs -size [expr {max(1, [get_property MEM_DENSITY $p] / 8)}] -interface SPIx1 -loadbit [list up 0x0 build/top.bit] -file $m
  | open_hw_manager
  | connect_hw_server -allow_non_jtag
  | open_hw_target [lindex [get_hw_targets */210183A8F2C1*] 0]
  | set d [lindex [get_hw_devices -filter {PART =~ x*}] 0]
  | foreach h [get_hw_devices] {if {[string match [get_property PART $h]* xc7a35tcpg236-1]} {set d $h}}
  | if {[string match [get_property PART $d]* xc7a35tcpg236-1] == 0} {puts {ERROR: No device on the cable is a xc7a35tcpg236-1}; exit 1}
  | current_hw_device $d
  | create_hw_cfgmem -hw_device $d $p
  | set c [get_property PROGRAM.HW_CFGMEM $d]
  | set_property PROGRAM.FILES [list $m] $c
  | set_property PROGRAM.ADDRESS_RANGE use_file $c
  | set_property PROGRAM.UNUSED_PIN_TERMINATION pull-none $c
  | set_property PROGRAM.BLANK_CHECK 0 $c
  | set_property PROGRAM.ERASE 1 $c
  | set_property PROGRAM.CFG_PROGRAM 1 $c
  | set_property PROGRAM.VERIFY 1 $c
  | set_property PROGRAM.CHECKSUM 0 $c
  | create_hw_bitstream -hw_device $d [get_property PROGRAM.HW_CFGMEM_BITFILE $d]
  | program_hw_devices $d
  | program_hw_cfgmem -hw_cfgmem $c
  | boot_hw_device $d
  | close_hw_target
  | disconnect_hw_server
  | close_hw_manager
  | if {$ours} {catch {exec pkill -u $::env(USER) -x hw_server}; catch {exec pkill -u $::env(USER) -x cs_server}}"""


def test_the_basys_3_through_vivado(t):
    # The Basys 3 through Vivado (its board.flash): batch mode with a Tcl file
    # made for the run, the cable by its serial number, the device whose part
    # begins the board's chip; into SRAM, its progress and summary.
    setup(t, "esp", "fwbin", "bits")
    board(t, '{%s, "chip": "xc7a35tcpg236-1", "flash": "vivado"}' % BASYS)
    t.check(
        "Basys 3 through Vivado: its Tcl, into SRAM",
        flash(t, "vivado", "command:Program the FPGA (SRAM);flashwait;progresswait:Load;progressdump;" + END),
        """button: ■ Load | row: Connect ✓ · Load
button: ▶ fw · Loaded into SRAM in N s | row: done · Loaded into SRAM in N s
""" + TCL_SRAM,
    )
    board(t, '{%s, "flash": "vivado"}' % BASYS)
    t.check(
        "Vivado with no chip said: the first of AMD's devices",
        grep(flash(t, "vivado", "command:Program the FPGA (SRAM);flashwait;" + END), "hw_device", "string match"),
        """  | set d [lindex [get_hw_devices -filter {PART =~ x*}] 0]
  | current_hw_device $d
  | set_property PROGRAM.FILE build/top.bit [current_hw_device]
  | program_hw_devices [current_hw_device]""",
    )
    # A load that fails: the task failed with Vivado's exit status (not done),
    # the problem in its words.
    t.check(
        "Vivado failing: its exit status kept",
        grep(flash(t, "vivado-fail", "command:Program the FPGA (SRAM);flashwait;" + END + ";scandump"), "^vivado", r"^  \|", v=True),
        """button: ▶ fw · 1 error · stopped in Load | row: failed: exited with code 1 · stopped in Load
problems: 1
E vivado:1 File missing.bit not found. Check file name and file permissions.""",
    )


def test_the_fpgas_flash_through_vivado(t):
    # The FPGA's flash through Vivado: the flash part blit knows for the board
    # (the Basys 3's, by its flash.board), the bitstream made a configuration
    # memory file with its own SPI bus width (none said: 1), written, verified
    # and booted from; its progress and summary.
    setup(t, "esp", "fwbin", "bits")
    board(t, '{%s, "chip": "xc7a35tcpg236-1", "flash": {"tool": "vivado", "board": "basys3"}}' % BASYS)
    t.check(
        "Basys 3 through Vivado: its Tcl, into its flash",
        flash(t, "vivado-flash", "command:Program the FPGA's flash;flashwait;key:Down;key:Return;progresswait:Program;progressdump;" + END, timed=True),
        """button: ■ Program | row: Connect ✓ · Load ✓ · Erase ✓ · Program
button: ▶ fw · Flashed in 54 s, verified | row: done · Flashed in 54 s, verified
""" + TCL_FLASH,
    )
    t.check(
        "(the same bitstream again: not written again)",
        grep(flash(t, "vivado-flash", "command:Program the FPGA's flash;flashwait;key:Down;key:Return;" + END + ";command:Program the FPGA's flash;flashwait;buildwait;progressdump"), "^button", "^vivado"),
        """button: ▶ fw · Flashed in N s, verified | row: done · Flashed in N s, verified
button: ▶ fw · Not programmed: unchanged since the last flash | row: Not programmed: unchanged since the last flash
vivado -mode batch -nojournal -nolog -notrace -source FILE""",
    )


def test_vivados_files_gone_after(t):
    # The Tcl file, and the .mcs and .prm Vivado writes beside it, gone after
    # the run (into flash, and into SRAM, where there are none), in zsh too.
    setup(t, "esp", "fwbin", "bits")
    board(t, '{%s, "chip": "xc7a35tcpg236-1", "flash": {"tool": "vivado", "board": "basys3"}}' % BASYS)

    def left():
        out = []
        with open(t.path("log")) as f:
            for l in f.read().split("\n"):
                m = re.match(r".* -source (.*)$", l)
                if m:
                    out += [p for p in (m.group(1), m.group(1) + ".mcs", m.group(1) + ".prm") if os.path.exists(p)]
        return "\n".join(out)

    shell = shutil.which("zsh") or os.environ.get("SHELL", "/bin/sh")
    flash(t, "vivado-flash", "command:Program the FPGA's flash;flashwait;key:Down;key:Return;" + END, env={"MCS": "1", "SHELL": shell})
    was_left = left()
    flash(t, "vivado", "command:Program the FPGA (SRAM);flashwait;" + END, env={"SHELL": shell})
    t.check("(the Tcl file, and the .mcs and .prm beside it, gone after)", was_left + left(), "")


def hexfile(src, dst):
    with open(src) as f:
        hexes = "".join("".join(l.split()) for l in f.read().split("\n") if not l.startswith("#"))
    with open(dst, "wb") as f:
        f.write(bytes.fromhex(hexes))


def test_the_boards_own_flash_part(t):
    # The board's own flash part (flash.cfgmem) before the table's; a
    # bitstream made for quad SPI (its header as Vivado wrote it) written as
    # SPIx4, one with no width said as SPIx1.
    P = setup(t, "esp", "fwbin", "bits")
    hexfile(t.here + "/flash/vivado-head-x4.txt", P + "/build/quad.bit")
    hexfile(t.here + "/flash/vivado-head-x1.txt", P + "/build/single.bit")
    board(t, '{%s, "bitstream": "build/quad.bit", "flash": {"tool": "vivado", "board": "basys3", "cfgmem": "s25fl032p-spi-x1_x2_x4"}}' % BASYS)
    t.check(
        "the board's flash.cfgmem, and a quad SPI bitstream",
        grep(flash(t, "vivado-flash", "command:Program the FPGA's flash;flashwait;key:Down;key:Return;" + END), "cfgmem_parts", "write_cfgmem"),
        """  | set p [lindex [get_cfgmem_parts s25fl032p-spi-x1_x2_x4] 0]
  | write_cfgmem -force -format mcs -size [expr {max(1, [get_property MEM_DENSITY $p] / 8)}] -interface SPIx4 -loadbit [list up 0x0 build/quad.bit] -file $m""",
    )
    board(t, '{%s, "bitstream": "build/single.bit", "flash": {"tool": "vivado", "board": "basys3"}}' % BASYS)
    t.check(
        "(a bitstream for one-bit SPI as Vivado writes it)",
        grep(flash(t, "vivado-flash", "command:Program the FPGA's flash;flashwait;key:Down;key:Return;" + END), "write_cfgmem"),
        "  | write_cfgmem -force -format mcs -size [expr {max(1, [get_property MEM_DENSITY $p] / 8)}] -interface SPIx1 -loadbit [list up 0x0 build/single.bit] -file $m",
    )


def test_vivados_failure(t):
    # Vivado's failure, in its words; a board blit knows no flash part for.
    setup(t, "esp", "fwbin", "bits")
    board(t, '{%s, "flash": {"tool": "vivado", "board": "basys3", "cfgmem": "s25fl032p-spi-x1_x2_x4"}}' % BASYS)
    t.check(
        "Vivado told the wrong flash part: its words",
        grep(flash(t, "vivado-flash-wrong", "command:Program the FPGA's flash;flashwait;key:Down;key:Return;" + END + ";scandump"), "^vivado", r"^  \|", v=True),
        """button: ▶ fw · 1 error | row: failed: exited with code 1
problems: 1
E vivado:1 Flash Programming Unsuccessful. Part selected s25fl032p, but part mx25l3273f detected.""",
    )
    board(t, '{%s, "flash": "vivado"}' % BASYS)
    t.check(
        "the FPGA's flash through Vivado with no flash part: said",
        said(t, "command:Program the FPGA's flash;flashwait"),
        "blit: Vivado needs the board's flash part to write its flash: flash.cfgmem, as get_cfgmem_parts names it",
    )
    board(t, '{%s, "flash": {"tool": "vivado", "board": "cmoda7_35t"}}' % BASYS)
    t.check(
        "(nor for a board blit knows none for)",
        said(t, "command:Program the FPGA's flash;flashwait"),
        "blit: Vivado needs the board's flash part to write its flash: flash.cfgmem, as get_cfgmem_parts names it",
    )


def test_vivado_not_on_the_path(t):
    # Vivado not on the PATH: where AMD installs it, the newest version (the
    # folders as 2025.1 on lay them out, and as before), else said.
    setup(t, "esp", "fwbin", "bits")
    board(t, '{%s, "flash": "vivado"}' % BASYS)
    for v in ("2025.1/Vivado/bin", "2026.2/Vivado/bin", "Vivado/2024.2/bin"):
        t.write("xilinx/%s/vivado" % v, '#!/bin/sh\nprintf "%%s\\n" "$0" >>"$LOG"\nexec sh "%s/replay.sh" "%s/progress/vivado.txt"\n' % (t.here, t.here), 0o755)
    os.makedirs(t.path("xilinx/2026.3/Vivado"))  # (a version with no vivado in it)
    without(t, t.path("novivado"), "vivado")
    t.write("hold/a", "")  # (the sample's "@hold a" let go: its middle is not what is tested here)
    out = t.once(
        "workdir:%s;frame;command:Program the FPGA (SRAM);flashwait;buildwait;progressdump" % t.path("proj"),
        size="3000x700",
        env={"BLIT_PROGRAM_DIRS": "", "PATH": t.path("novivado"), "BLIT_VIVADO_HOMES": t.path("none") + os.pathsep + t.path("xilinx")},
        cwd=t.path("proj"),
    )
    got = [re.sub(r" in [0-9.]+ (?:µs|ms|s)", " in N s", l.replace(t.dir, "~")) for l in out]
    with open(t.path("log")) as f:
        got += [l.replace(t.dir, "~") for l in f.read().split("\n")[:-1]]
    t.check(
        "Vivado where AMD installs it: the newest",
        "\n".join(got),
        """button: ▶ fw · Loaded into SRAM in N s | row: done · Loaded into SRAM in N s
~/xilinx/2026.2/Vivado/bin/vivado""",
    )
    os.remove(t.path("log"))
    t.check(
        "Vivado nowhere: said",
        said(t, "command:Program the FPGA (SRAM);flashwait", env={"BLIT_PROGRAM_DIRS": "", "PATH": t.path("novivado"), "BLIT_VIVADO_HOMES": t.path("none")}),
        "blit: vivado is not installed on %s (nor in /tools/Xilinx or /opt/Xilinx)" % t.machine,
    )


# ---------------------------------------------------------------- RP2040 and RP2350


def test_a_pico_on_its_sdks_usb_serial(t):
    # The Pico running the SDK's USB serial, chosen in the picker: picotool,
    # its serial number, -f (it reboots the board into BOOTSEL), the ELF the
    # build made beside the configuration's program; its real output.
    setup(t, "esp", "fwbin", "bits", "pico")
    picoboard(t, "{%s}" % PICO)
    t.check(
        "a Pico on its SDK's USB serial: picotool -f, its serial number, the ELF",
        flash(t, "picotool", F + ";progresswait:Program 52%;progressdump;" + END),
        """button: ■ Program 52% | row: Reboot ✓ · Program 52%
button: ▶ blinky · Flashed in N s, verified | row: done · Flashed in N s, verified
picotool load -v -x build/blinky.elf --ser A58565170D696C53 -f""",
    )
    # Its boot ROM (BOOTSEL), which has no serial number of its own: -f still
    # (picotool takes a board in BOOTSEL as it is); a .uf2 named, or a .bin
    # at its address.
    picoboard(t, '{%s, "elf": "build/blinky.uf2"}' % BOOT)
    t.check("the Pico in BOOTSEL: picotool without --ser, a .uf2", last(flash(t, "picotool-pty", F + ";" + END)), "picotool load -v -x build/blinky.uf2 -f")
    picoboard(t, '{%s, "elf": "build/blinky.bin", "flash": {"address": "0x10004000"}}' % PICO)
    t.check("a .bin, at its address", last(flash(t, "picotool", F + ";" + END)), "picotool load -v -x build/blinky.bin -o 0x10004000 --ser A58565170D696C53 -f")
    picoboard(t, '{%s, "elf": "build/blinky.bin"}' % PICO)
    t.check("a .bin with no address: picotool's own, the start of flash", last(flash(t, "picotool", F + ";" + END)), "picotool load -v -x build/blinky.bin --ser A58565170D696C53 -f")
    # A file that is not there: said before picotool runs (with -f it would
    # have rebooted the board into BOOTSEL to find it missing).
    picoboard(t, '{%s, "elf": "build/gone.uf2"}' % PICO)
    t.check("a Pico's image not there: said, and picotool not run", flash(t, "picotool", F + ";buildwait"), "blit: Cannot read build/gone.uf2: there is no such file")


def test_a_pico_sdk_build_alone(t):
    # A board with only a serial port, or nothing, and a Pico SDK build (no
    # ESP-IDF one beside it): picotool.
    P = setup(t, "esp", "fwbin", "bits", "pico")
    os.remove(P + "/build/flasher_args.json")
    for b in ('{"serial": {"port": "/dev/ttyACM7"}}', '{"chip": ""}'):
        picoboard(t, b)
        t.check("a board of %s, a Pico SDK build beside the ELF: picotool" % b, last(flash(t, "picotool", F + ";" + END)), "picotool load -v -x build/blinky.elf -f")
    os.remove(P + "/build/CMakeCache.txt")
    picoboard(t, '{"chip": ""}')
    t.check("neither build: said", flash(t, "picotool", F), "blit: blinky's board has no flash tool, and its probe says none")


def test_picotool_reads_and_writes_the_flash(t):
    # A Pico on its SDK's USB serial, picotool's options in the order the real
    # one takes them (fakepicotool.py): the flash read back and compared, the
    # same and then one byte off; a filesystem image written at its address.
    P = setup(t, "pico")
    picoboard(t, '{"chip": "RP2040", "probe": {"kind": "pico-serial", "serial": "0123456789ABCDEF", "usb": "2e8a:000a"}, "flash": "picotool", "elf": "build/blinky.uf2"}')
    t.write("bin/picotool", '#!/bin/sh\nexec "%s" "%s" "%s" "%s" "$@"\n' % (sys.executable, os.path.join(t.here, "drive/fakepicotool.py"), t.path("held"), t.path("log")), 0o755)
    held = bytearray(b"".join(bytes([i]) * 256 for i in range(16)) + b"\xff" * 0x1FF000)  # (mkuf2's 16 blocks)

    def back():
        with open(t.path("held"), "wb") as f:
            f.write(held)
        return flash(t, "picotool", "command:Read the flash back and compare;settle;toastdump;bindump;frame;statusdump")

    got = back()
    t.check("read back by picotool: the same", "blinky.uf2 \u21c4 the flash: the same" in got, True)
    t.check("and no longer under way in the status bar", [l for l in got.split("\n") if "Reading back" in l and not l.startswith("blit: ")], [])
    t.check("its line", re.sub(r" \S*/readback/\S+", " FILE", last(got)), "picotool save -r 0x10000000 0x10001000 FILE -t bin --ser 0123456789ABCDEF -f")
    held[0x10] ^= 0xFF
    got = back()
    t.check("a byte off: found", ("the flash: the same" in got, "1 difference" in got, "0x10000010" in got), (False, True, True))
    t.write("bin/mklittlefs", '#!/bin/sh\nfor last; do :; done\nprintf image >"$last"\n', 0o755)
    t.write("proj/data/a.txt", "a\n")
    got = flash(t, "picotool", "command:Build the filesystem image\u2026;key:Return;key:Return;buildwait;settle;command:Flash the filesystem image;buildwait;settle;toastdump")
    t.check("a filesystem image: loaded at its address, the program started", [l for l in got.split("\n") if l.startswith("picotool ")],
            ["picotool load -v ~/proj/build/filesystem.bin -t bin -o 0x10100000 --ser 0123456789ABCDEF -f", "picotool reboot"])
    with open(t.path("held"), "rb") as f:
        t.check("and there", f.read()[0x100000:0x100005], b"image")


def test_a_uf2_volume_it_may_not_read(t):
    # A boot ROM's volume mounted that blit is not let read (macOS asks
    # before a program reads a removable one): that is said, not that none is.
    if os.geteuid() == 0:
        t.skip("root reads any file")
    setup(t, "pico", "volumes")
    picoboard(t, '{%s, "flash": "uf2"}' % BOOT)
    os.chmod(t.path("volumes/RPI-RP2/INFO_UF2.TXT"), 0)
    t.check("said", flash(t, "picotool", F), "blit: ~/volumes/RPI-RP2 is mounted, but blit may not read it (Permission denied)")


def test_the_uf2_copy(t):
    # The UF2 copy ("flash": "uf2"): the .uf2 beside the ELF copied to the
    # boot ROM's volume (found by its INFO_UF2.TXT), its bytes for the flash as
    # it goes, then done once the volume goes (the board restarting: here a
    # watcher takes the volume's INFO_UF2.TXT away once the copy is whole).
    P = setup(t, "esp", "fwbin", "bits", "pico", "volumes")
    V = t.path("volumes")
    picoboard(t, '{%s, "flash": "uf2"}' % BOOT)
    restarts(t, V + "/RPI-RP2")
    t.check(
        "the UF2 copy: to the RPI-RP2 volume, its bytes for the flash, done as the volume goes",
        flash(t, "picotool", F + ";buildwait;progressdump;scandump"),
        """button: ▶ blinky · Flashed 4 KB in N s | row: done · Flashed 4 KB in N s
problems: 0""",
    )
    t.check("(the copy, whole; picotool not run)", "same" if filecmp.cmp(P + "/build/blinky.uf2", V + "/RPI-RP2/blinky.uf2", shallow=False) else "different", "same")
    t.write("volumes/RPI-RP2/INFO_UF2.TXT", RPI_RP2)
    os.remove(V + "/RPI-RP2/blinky.uf2")
    # The volume gone before the last piece (the cable pulled: here dd, asked
    # for the first of the two, takes INFO_UF2.TXT away and fails): not a
    # board that restarted.
    t.write("pulled/dd", '#!/bin/sh\nrm -f "%s/RPI-RP2/INFO_UF2.TXT"\nexit 1\n' % V, 0o755)
    got = flash(t, "picotool", F + ";buildwait;progressdump", env={"PATH": t.path("pulled") + os.pathsep + t.env["PATH"]})
    t.check("the volume gone with half of it written: failed", got.split("\n")[-1].startswith("button: ▶ blinky · 1 error | row: failed:"), True)
    t.write("volumes/RPI-RP2/INFO_UF2.TXT", RPI_RP2)
    # What cannot be copied, said: a .uf2 for another family, a file that is no
    # UF2, no volume, two.
    mkuf2(t, P + "/build/other.uf2", 4, 0xE48BFF59)
    picoboard(t, '{%s, "flash": "uf2", "elf": "build/other.uf2"}' % BOOT)
    t.check("a .uf2 that is not the RP2040's: said", flash(t, "picotool", F), "blit: build/other.uf2 is not for the RP2040 (no block of it is of the RP2040's family, 0xe48bff56)")
    picoboard(t, '{%s, "flash": "uf2", "elf": "build/blinky.bin"}' % BOOT)
    os.rename(P + "/build/blinky.uf2", P + "/build/blinky.uf2.keep")
    t.write("proj/build/blinky.uf2", "%512s" % "x")
    t.check("a .uf2 that is no UF2: said", flash(t, "picotool", F), "blit: build/blinky.uf2 is not a UF2 (a block's magic numbers are wrong)")
    os.rename(P + "/build/blinky.uf2.keep", P + "/build/blinky.uf2")
    t.check("no volume: said", flash(t, "picotool", F, env={"BLIT_UF2_VOLUMES": t.path("none")}), "blit: No RPI-RP2 volume is mounted on %s: hold BOOTSEL while plugging the board in" % t.machine)
    t.write("volumes/RP2350/INFO_UF2.TXT", "UF2 Bootloader v1.1\nModel: Raspberry Pi RP2350\nBoard-ID: RP2350\n")
    t.check(
        "two: said",
        flash(t, "picotool", F),
        "blit: 2 RP2 boot ROM volumes are mounted on %s (~/volumes/RP2350, ~/volumes/RPI-RP2): which is the board's is not known" % t.machine,
    )
    # Another board's UF2 bootloader (by its INFO_UF2.TXT: any that says it is
    # one, TinyUF2 too), its own family's blocks: copied to its volume, not
    # to a Raspberry Pi's; with no such volume, or two, said.
    samd = '{"chip": "ATSAMD51G19", "flash": "uf2", "elf": "build/samd.uf2"}'
    mkuf2(t, P + "/build/samd.uf2", 16, 0x55114460)
    picoboard(t, samd)
    restarts(t, V + "/Other", "samd.uf2")
    t.check(
        "a SAMD51's UF2 bootloader: the copy to its volume",
        flash(t, "picotool", F + ";buildwait;progressdump;scandump"),
        """button: ▶ blinky · Flashed 4 KB in N s | row: done · Flashed 4 KB in N s
problems: 0""",
    )
    t.check("(the copy, whole)", filecmp.cmp(P + "/build/samd.uf2", V + "/Other/samd.uf2", shallow=False), True)
    t.check(
        "none there but a Raspberry Pi's: said",
        flash(t, "picotool", F),
        "blit: No UF2 bootloader volume is mounted on %s: start the board in its bootloader (on most, two quick presses of its reset button)" % t.machine,
    )
    t.write("volumes/Other/INFO_UF2.TXT", OTHER)
    t.write("volumes/S3BOOT/INFO_UF2.TXT", "TinyUF2 Bootloader 0.18.2 - tinyusb (0.16.0)\r\nModel: Espressif Saola 1R WROVER\r\nBoard-ID: ESP32S2-Saola1R-v1.2\r\n")
    t.check(
        "two such: said",
        flash(t, "picotool", F),
        "blit: 2 UF2 bootloader volumes are mounted on %s (~/volumes/Other, ~/volumes/S3BOOT): which is the board's is not known" % t.machine,
    )


# ---------------------------------------------------------------- the other flash engines


def test_dfu_util(t):
    # dfu-util for an STM32's DFU boot ROM: the .bin beside the ELF, DfuSe's
    # address (then leave), the device by its ids and serial number; with no
    # .bin, one made from the ELF.
    P = setup(t, "esp", "fwbin", "bits", "pico", "volumes")
    board(t, "{%s}" % DFU)
    t.check(
        "dfu-util: the .bin beside the ELF, its address",
        flash(t, "dfu-util", F + ";progresswait:Program 50%;progressdump;" + END),
        """button: ■ Program 50% 20.1 KB | row: Erase ✓ · Program 50% 20.1 KB
button: ▶ fw · Flashed 40.2 KB in N s | row: done · Flashed 40.2 KB in N s
dfu-util -d 0483:df11 -S 205F34915741 -a 0 -s 0x08000000:leave -D build/fw.bin""",
    )
    board(t, '{"probe": {"kind": "dfu", "usb": "1d50:6017"}, "elf": "build/fw.bin", "flash": {"tool": "dfu-util", "alt": "1"}}')
    t.check("dfu-util, a DFU device (not DfuSe): its alternate setting, reset after", last(flash(t, "dfu-util", F + ";" + END)), "dfu-util -d 1d50:6017 -a 1 -D build/fw.bin -R")
    os.rename(P + "/build/fw.bin", P + "/build/fw.away")
    board(t, "{%s}" % DFU)
    got = last(flash(t, "dfu-util", F + ";" + END))
    made = os.path.exists(P + "/build/fw.bin")
    if made:
        os.remove(P + "/build/fw.bin")
    os.rename(P + "/build/fw.away", P + "/build/fw.bin")
    t.check("dfu-util with no .bin: one made from the ELF, as objcopy would", [got, made], ["dfu-util -d 0483:df11 -S 205F34915741 -a 0 -s 0x08000000:leave -D build/fw.bin", True])
    # ST's DFU boot ROM as the picker writes it, with no flash.address: the .bin
    # where the ELF loads first (objcopy -O binary starts it there); a .bin
    # with no ELF, and no address: said (dfu-util itself says only "Only DfuSe
    # file version 1.1a is supported").
    board(t, '{"probe": {"kind": "dfu", "serial": "200364500000", "usb": "0483:df11"}}')
    t.check("dfu-util, ST's boot ROM with no address: the ELF's", last(flash(t, "dfu-util", F + ";" + END)), "dfu-util -d 0483:df11 -S 200364500000 -a 0 -s 0x08000000:leave -D build/fw.bin")
    # Plugged in, the boot ROM given by where it is: its serial number is the
    # chip's IDCODE and more that changes (the H743's "200364500000" read by
    # the system, "200364500070" by dfu-util a minute on).
    t.write("usb-rom/6-4/idVendor", "0483\n")
    t.write("usb-rom/6-4/idProduct", "df11\n")
    t.write("usb-rom/6-4/bDeviceClass", "00\n")
    t.write("usb-rom/6-4/serial", "200364500070\n")
    t.check(
        "(plugged in: by where it is, not its serial number)",
        last(flash(t, "dfu-util", F + ";" + END, env={"BLIT_USB_ROOT": t.path("usb-rom")})),
        "dfu-util -d 0483:df11 -p 6-4 -a 0 -s 0x08000000:leave -D build/fw.bin",
    )
    # An ST-LINK the board's probe, and flashed over its own USB: the boot
    # ROM's ids, not the ST-LINK's ids and number.
    board(t, "{%s}" % V2.replace('"flash": "openocd"', '"flash": "dfu-util"'))
    t.check("dfu-util beside an ST-LINK: the boot ROM, the ELF's address", last(flash(t, "dfu-util", F + ";" + END)), "dfu-util -d 0483:df11 -a 0 -s 0x08000000:leave -D build/fw.bin")
    t.write("proj/.blit/run.json", '{"configurations": [{"name": "fw", "program": "build/fw.bin", "board": {"probe": {"kind": "dfu", "usb": "0483:df11"}}}]}\n')
    t.check("and a .bin alone, with no address: said", flash(t, "dfu-util", F), "blit: build/fw.bin is a .bin: the board's flash.address says where it goes")


def test_pyocd(t):
    # pyOCD: its target (flash.device, else the chip), the probe's unique ID.
    setup(t, "esp", "fwbin", "bits", "pico", "volumes")
    board(t, '{"probe": {"kind": "cmsis-dap", "serial": "E6633861A3978538", "usb": "2e8a:000c"}, "chip": "STM32F411CEUx", "elf": "build/fw.elf", "flash": {"tool": "pyocd", "device": "STM32F411CE"}}')
    t.check(
        "pyOCD: its target, the probe, its progress",
        flash(t, "pyocd", F + ";progresswait:Program;progressdump;" + END),
        """button: ■ Program | row: Erase ✓ · Program
button: ▶ fw · Flashed 1 KB in N s | row: done · Flashed 1 KB in N s
pyocd load -W -t stm32f411ce -u E6633861A3978538 build/fw.elf""",
    )
    board(t, '{"probe": {"kind": "cmsis-dap", "serial": "E6633861A3978538", "usb": "2e8a:000c"}, "elf": "build/fw.bin", "flash": {"tool": "pyocd", "address": "0x08000000"}}')
    t.check("pyOCD with no chip: said", flash(t, "pyocd", F), "blit: pyOCD needs the board's chip (its target), or flash.device")


def test_stm32cubeprogrammer(t):
    # STM32CubeProgrammer: the ST-LINK by its serial number, verified, reset.
    setup(t, "esp", "fwbin", "bits", "pico", "volumes")
    board(t, '{%s, "flash": "stm32cubeprogrammer"}' % STLINK)
    t.check(
        "STM32CubeProgrammer: the probe, -v, -rst",
        last(flash(t, "stm32cube", F + ";" + END), 2),
        """button: ▶ fw · Flashed in N s, verified | row: done · Flashed in N s, verified
STM32_Programmer_CLI -c port=SWD sn=004D00283133510F37363734 -w build/fw.elf -v -rst""",
    )
    board(t, '{"probe": {"kind": "stlink", "serial": "004D00283133510F37363734", "usb": "0483:374e"}, "elf": "build/fw.bin", "flash": {"tool": "stm32cubeprogrammer", "address": "0x08000000"}}')
    t.check("STM32CubeProgrammer: a .bin at its address", last(flash(t, "stm32cube", F + ";" + END)), "STM32_Programmer_CLI -c port=SWD sn=004D00283133510F37363734 -w build/fw.bin 0x08000000 -v -rst")


def test_iceprog_and_ecpprog(t):
    # iceprog and ecpprog: the FTDI chip by its ids and serial number, into
    # SRAM (-S), or the flash.
    P = setup(t, "esp", "fwbin", "bits", "pico", "volumes")
    t.write("proj/build/top.bin", "ice")
    os.remove(P + "/build/top.bit")
    board(t, '{"probe": {"kind": "ftdi", "serial": "FT6SK8LR", "usb": "0403:6010"}, "bitstream": "build/top.bin", "flash": "iceprog"}')
    t.check(
        "iceprog: the chip, into SRAM",
        flash(t, "iceprog-sram", "command:Program the FPGA (SRAM);flashwait;progresswait:Load;progressdump;" + END),
        """button: ■ Load | row: Load
button: ▶ fw · Loaded into SRAM in N s | row: done · Loaded into SRAM in N s
iceprog -d s:0x0403:0x6010:FT6SK8LR -S build/top.bin""",
    )
    t.check(
        "iceprog: the flash, read back",
        flash(t, "iceprog", "command:Program the FPGA's flash;flashwait;key:Down;key:Return;progresswait:Program 49%;progressdump;" + END),
        """button: ■ Program 49% | row: Erase ✓ · Program 49%
button: ▶ fw · Flashed 31.5 KB in N s, verified | row: done · Flashed 31.5 KB in N s, verified
iceprog -d s:0x0403:0x6010:FT6SK8LR build/top.bin""",
    )
    t.write("proj/build/top.bit", "bits")
    board(t, '{"probe": {"kind": "ftdi", "usb": "0403:6010"}, "flash": "ecpprog"}')
    t.check(
        "ecpprog: the chip by its ids alone, into SRAM",
        last(flash(t, "ecpprog-sram", F + ";" + END), 2),
        """button: ▶ fw · Loaded into SRAM in N s | row: done · Loaded into SRAM in N s
ecpprog -d i:0x0403:0x6010 -S build/top.bit""",
    )


def test_pgrcmd(t):
    # pgrcmd: the board's chain file (else the newest .xcf), run every time
    # (what it writes is the .xcf's to say); its return code in words.
    P = setup(t, "esp", "fwbin", "bits", "pico", "volumes")
    t.write("proj/impl/top.xcf", "<ispXCF/>\n")
    board(t, '{"flash": "pgrcmd"}')
    t.check(
        "pgrcmd: the .xcf, its return code in words, run again",
        flash(t, "pgrcmd", F + ";buildwait;progressdump;scandump;" + F + ";buildwait"),
        """button: ▶ fw · 1 error | row: failed: exited with code 251
problems: 1
E pgrcmd:1 cable not detected (return code -5)
pgrcmd -infile impl/top.xcf
pgrcmd -infile impl/top.xcf""",
    )
    shutil.rmtree(P + "/impl")
    t.check("pgrcmd with no .xcf: said", flash(t, "pgrcmd", F), "blit: No chain file for pgrcmd: the board's flash.xcf, or an .xcf under the folder")


def test_each_tool_not_installed(t):
    # Each tool not installed: said, naming the program and this machine.
    # (Each left off the PATH, and blit's own folders after it none
    # (BLIT_PROGRAM_DIRS), so that one installed here is not found, and run on
    # whatever board is plugged in: the lab box has iceprog in /usr/bin, and
    # its FTDI chip is the Basys 3's.)
    setup(t, "esp", "fwbin", "bits", "pico", "volumes")
    for tool, program in (("pyocd", "pyocd"), ("stm32cubeprogrammer", "STM32_Programmer_CLI"), ("iceprog", "iceprog"), ("ecpprog", "ecpprog"), ("pgrcmd", "pgrcmd")):
        without(t, t.path("no-" + program), program)
        board(t, '{"chip": "STM32F411CEUx", "elf": "build/fw.elf", "bitstream": "build/top.bit", "flash": {"tool": "%s", "xcf": "build/top.bit"}}' % tool)
        t.check("%s not installed: said" % program, said(t, F, env={"BLIT_PROGRAM_DIRS": "", "PATH": t.path("no-" + program)}), "blit: %s is not installed on %s" % (program, t.machine))


# ---------------------------------------------------------------- only if changed


def test_only_if_changed(t):
    # A flash that went well is not run again with the same image (the row and
    # the button say so); a build that changes only what no segment loads is
    # the same image; Flash anyway runs it; a changed image runs.
    P = setup(t, "esp", "fwbin", "bits", "pico", "volumes")
    board(t, "{%s}" % STLINK)
    t.check(
        "flashed again with the same image: not run, and said",
        flash(t, "probe-rs", F + ";" + END + ";" + F + ";buildwait;progressdump"),
        FLASHED + "\nbutton: ▶ fw · Not flashed: unchanged since the last flash | row: Not flashed: unchanged since the last flash\n" + PROBE_RS,
    )
    got = flash(t, "probe-rs", F + ";" + END + ";lua:os.execute('touch %s/build/fw.elf');%s;buildwait;progressdump;command:Flash anyway;flashwait;go:a;buildwait;progressdump" % (P, F))
    t.check(
        "Flash anyway: run",
        "\n".join(got.split("\n")[1:]),
        "button: ▶ fw · Not flashed: unchanged since the last flash | row: Not flashed: unchanged since the last flash\n" + FLASHED + "\n" + PROBE_RS + "\n" + PROBE_RS,
    )
    mk = t.path("mkelf")
    got = flash(t, "probe-rs", "%s;go:a;buildwait;lua:os.execute('%s %s/build/fw.elf A y');%s;buildwait;progressdump;lua:os.execute('%s %s/build/fw.elf B y');%s;buildwait;progressdump" % (F, mk, P, F, mk, P, F))
    t.check(
        "what no segment loads changed: the same image; what one loads changed: flashed",
        "\n".join(got.split("\n")[:2]) + "\n" + runs(t),
        "button: ▶ fw · Not flashed: unchanged since the last flash | row: Not flashed: unchanged since the last flash\n" + FLASHED + "\n2 runs",
    )


def test_remembered_by_the_chip(t):
    # What was flashed is the chip's (its probe's), not a run
    # configuration's: two configurations on one probe (an application and
    # a test firmware), A, then B, then A again, flash A again. And anything
    # else that writes the chip forgets it: Board actions' erase; an erase
    # blit did not see (the chip read back before a flash it would skip
    # holds something else), which is flashed whole and said.
    P = setup(t, "esp", "fwbin", "bits", "pico", "volumes")
    one = STLINK.replace(', "elf": "build/fw.elf"', "")
    mkelf(t, P + "/build/a.elf", "A", "x")
    mkelf(t, P + "/build/b.elf", "B", "x")
    t.write("proj/.blit/run.json", '{"configurations": [{"name": "a", "program": "build/a.elf", "board": {%s}}, {"name": "b", "program": "build/b.elf", "board": {%s}}]}\n' % (one, one))
    got = flash(t, "probe-rs", "runconfchoose:a;%s;%s;runconfchoose:b;%s;%s;runconfchoose:a;%s;%s" % (F, END, F, END, F, END))
    t.check(
        "two configurations on one probe: A, B, then A again is flashed",
        grep(got, "^button", "^probe-rs"),
        "\n".join(FLASHED.replace("fw", n) for n in "aba") + "\n" + "\n".join(PROBE_RS.replace("fw.elf", n + ".elf") for n in "aba"),
    )
    board(t, "{%s}" % STLINK)
    got = flash(t, "probe-rs", F + ";" + END + ";command:Board actions…;text:Erase the chip;key:Return;key:Down;key:Return;buildwait;" + F + ";" + END)
    t.check("erased through Board actions: flashed again", grep(got, "^button: ▶ fw · Flashed", "^probe-rs"), FLASHED + "\n" + FLASHED + "\n" + PROBE_RS + "\nprobe-rs erase --chip STM32F411CEUx --probe 0483:374e:004D00283133510F37363734\n" + PROBE_RS)
    got = flash(t, "probe-rs", F + ";" + END + ";lua:os.remove('%s');%s;%s" % (t.path("log.chip"), F, END))
    t.check(
        "erased where blit did not see it: read back, flashed whole, and said",
        grep(got, "^button", "^probe-rs"),
        FLASHED + "\n" + "button: ▶ fw · Flashed 1 KB | row: done · Flashed 1 KB in N s, verified · all of it written: the chip no longer held what blit flashed last" + "\n" + PROBE_RS + "\n" + PROBE_RS,
    )


def h7elf(file, a, b, c):
    """An STM32H743's ELF with three loaded segments: 256 bytes of a at
    0x08000000 (sector 0), of b at 0x08020000 (sector 1), of c at
    0x08100000 (bank 2's first sector); and 64 bytes no segment loads."""
    segs = ((0x08000000, a), (0x08020000, b), (0x08100000, c))
    eh = struct.pack("<4sBBBx8xHHIIIIIHHHHHH", b"\x7fELF", 1, 1, 1, 2, 40, 1, 0x08000000, 52, 0, 0, 52, 32, len(segs), 40, 0, 0)
    off = 52 + 32 * len(segs)
    ph = b"".join(struct.pack("<8I", 1, off + 256 * i, addr, addr, 256, 256, 5, 4) for i, (addr, _) in enumerate(segs))
    with open(file, "wb") as f:
        f.write(eh + ph + b"".join(d.encode() * 256 for _, d in segs) + b"x" * 64)


def test_only_the_sectors_that_changed(t):
    # Flashed once whole, then again with one segment changed: only its
    # 128 KB sector (an H743's) is written, as a .bin at its address in
    # .blit/flash/, and the summary says how many were and were not. Each
    # tool that can be told so; Flash anyway writes the whole image; a board
    # with flash.sectors false always does.
    P = setup(t, "esp")
    elf = P + "/build/fw.elf"
    swap = "lua:os.rename('%s.next', '%s')" % (elf, elf)  # (the build that changed it, between two flashes)
    cases = (
        ("openocd", "openocd", "openocd -f interface/stlink-dap.cfg -c 'transport select dapdirect_swd' -c 'adapter serial 6068FF286068FF286068FF28' -f target/stm32h7x_dual_bank.cfg -c 'stm32h7x.cpu0 configure -event examine-start { catch { stm32h7x.dap apreg 2 4 0xE00E1004; stm32h7x.dap apreg 2 0xc 0x00700007 } }' -c 'program .blit/flash/sectors-08020000.bin 0x08020000 verify reset exit'"),
        ("probe-rs", "probe-rs", "probe-rs download --chip STM32H743XIHx --probe 0483:3748:6068C3BF286068C3BF286068C3BF28 --non-interactive --binary-format bin --base-address 0x08020000 --verify --reset .blit/flash/sectors-08020000.bin"),
        ("pyocd", "pyocd", "pyocd load -W -t stm32h743xihx -u 6068FF286068FF286068FF28 --format bin .blit/flash/sectors-08020000.bin@0x08020000"),
        ("stm32cubeprogrammer", "stm32cube", "STM32_Programmer_CLI -c port=SWD sn=6068FF286068FF286068FF28 -w .blit/flash/sectors-08020000.bin 0x08020000 -v -rst"),
    )
    for tool, sample, want in cases:
        board(t, "{%s}" % V2.replace('"flash": "openocd"', '"flash": "%s"' % tool))
        h7elf(elf, "A", "B", "C")
        h7elf(elf + ".next", "A", "b", "C")
        got = flash(t, sample, "%s;go:a;go:b;buildwait;%s;%s;go:a;go:b;buildwait;progressdump" % (F, swap, F))
        t.check("%s: one sector of three written" % tool, re.sub(r"^.* · ", "", got.split("\n")[0]) + "\n" + last(got), "1 of 3 sectors written, 2 unchanged\n" + want)
    # A flash of one sector that fails (an ST-LINK V2's bad wires): no sector is said to be written.
    board(t, "{%s}" % V2.replace('"flash": "openocd"', '"flash": "probe-rs"'))
    h7elf(elf, "A", "B", "C")
    h7elf(elf + ".next", "A", "b", "C")
    bad = "lua:io.open('%s','w'):write('%s/progress/probe-rs-link.txt'):close()" % (t.path("sample"), t.here)
    got = flash(t, "probe-rs", "%s;go:a;go:b;buildwait;%s;%s;%s;go:a;go:b;buildwait;progressdump" % (F, swap, bad, F))
    t.check("one that failed: no sectors said to be written", (" --base-address 0x08020000 " in last(got), [re.sub(r"^.*row: ", "", l) for l in got.split("\n") if "row: " in l]), (True, ["failed: exited with code 1"]))
    with open(P + "/.blit/flash/sectors-08020000.bin", "rb") as f:
        data = f.read()
    t.check("the sector's .bin: the segment's bytes, then 0xff to the sector's end", "%d %r %r" % (len(data), data[:256] == b"b" * 256, data[256:] == b"\xff" * (128 * 1024 - 256)), "131072 True True")
    with open(P + "/.blit/flash/.gitignore") as f:
        t.check("(.blit/flash/ ignored by git)", f.read(), "*\n")
    # Two sectors changed, apart: two runs, each at its address.
    board(t, "{%s}" % V2)
    h7elf(elf, "A", "B", "C")
    h7elf(elf + ".next", "a", "B", "c")
    got = flash(t, "openocd", "%s;go:a;go:b;buildwait;%s;%s;go:a;go:b;buildwait;progressdump" % (F, swap, F))
    t.check(
        "two sectors apart: a program for each, the last resetting",
        re.sub(r"^.* · ", "", got.split("\n")[0]) + "\n" + last(got),
        "2 of 3 sectors written, 1 unchanged\nopenocd -f interface/stlink-dap.cfg -c 'transport select dapdirect_swd' -c 'adapter serial 6068FF286068FF286068FF28' -f target/stm32h7x_dual_bank.cfg -c 'stm32h7x.cpu0 configure -event examine-start { catch { stm32h7x.dap apreg 2 4 0xE00E1004; stm32h7x.dap apreg 2 0xc 0x00700007 } }' -c 'program .blit/flash/sectors-08000000.bin 0x08000000 verify' -c 'program .blit/flash/sectors-08100000.bin 0x08100000 verify reset exit'",
    )
    # Flash anyway: the whole image; and flash.sectors false: always whole.
    h7elf(elf, "A", "B", "C")
    h7elf(elf + ".next", "a", "B", "c")
    got = flash(t, "openocd", "%s;go:a;go:b;buildwait;%s;command:Flash anyway;flashwait;go:a;go:b;buildwait;progressdump" % (F, swap))
    t.check("Flash anyway: the whole image", last(got), "openocd -f interface/stlink-dap.cfg -c 'transport select dapdirect_swd' -c 'adapter serial 6068FF286068FF286068FF28' -f target/stm32h7x_dual_bank.cfg -c 'stm32h7x.cpu0 configure -event examine-start { catch { stm32h7x.dap apreg 2 4 0xE00E1004; stm32h7x.dap apreg 2 0xc 0x00700007 } }' -c 'program build/fw.elf verify reset exit'")
    board(t, '{%s, "flash": {"tool": "openocd", "sectors": false}}' % V2.replace(', "flash": "openocd"', ""))
    h7elf(elf, "A", "B", "C")
    h7elf(elf + ".next", "a", "B", "c")
    got = flash(t, "openocd", "%s;go:a;go:b;buildwait;%s;%s;go:a;go:b;buildwait;progressdump" % (F, swap, F))
    t.check("flash.sectors false: the whole image", last(got), "openocd -f interface/stlink-dap.cfg -c 'transport select dapdirect_swd' -c 'adapter serial 6068FF286068FF286068FF28' -f target/stm32h7x_dual_bank.cfg -c 'stm32h7x.cpu0 configure -event examine-start { catch { stm32h7x.dap apreg 2 4 0xE00E1004; stm32h7x.dap apreg 2 0xc 0x00700007 } }' -c 'program build/fw.elf verify reset exit'")


def test_failed_or_stopped_not_remembered(t):
    # A failed flash is not remembered as done (the same image again is
    # flashed); nor is one stopped, which also forgets the flash before it.
    setup(t, "esp", "fwbin", "bits", "pico", "volumes")
    board(t, "{%s}" % STLINK)
    got = flash(t, "probe-rs-fail", "%s;buildwait;progressdump;lua:io.open('%s','w'):write('%s/progress/probe-rs.txt'):close();%s;go:a;buildwait;progressdump" % (F, t.path("sample"), t.here, F))
    t.check(
        "a failed flash is not remembered: the same image again is flashed",
        "\n".join(got.split("\n")[:2]),
        "button: ▶ fw · 1 error | row: failed: exited with code 1\n" + FLASHED,
    )
    got = flash(t, "probe-rs", "%s;go:a;buildwait;lua:os.remove('%s/a');command:Flash anyway;flashwait;progresswait:Program 0%%;command:Stop the build;buildwait;%s;go:a;buildwait;progressdump" % (F, t.path("hold"), F))
    t.check(
        "a stopped flash is not remembered, and the one before it is forgotten: the same image again is flashed",
        got.split("\n")[0] + "\n" + runs(t),
        FLASHED + "\n3 runs",
    )


def test_one_flash_at_a_time(t):
    # The command again while the board is being written: the flash under way
    # goes on to its end and is the only one; said, and what was asked of the
    # first (its row, its button, what is remembered) is not lost.
    setup(t, "esp", "fwbin", "bits", "pico", "volumes")
    board(t, "{%s}" % STLINK)
    got = flash(t, "probe-rs", F + ";progresswait:Program 0%%;command:Flash the board;frame;command:Flash anyway;frame;%s;%s;buildwait;progressdump" % (END, F))
    t.check(
        "asked twice more while one runs: refused, and that one finishes and is remembered",
        got,
        "blit: A flash is under way\nblit: A flash is under way\n" + FLASHED + "\nbutton: ▶ fw · Not flashed: unchanged since the last flash | row: Not flashed: unchanged since the last flash\n" + PROBE_RS,
    )


def test_an_sram_load_always_runs(t):
    # An SRAM load is always run (the board's power may have gone since); the
    # FPGA's flash is not run again unchanged.
    setup(t, "esp", "fwbin", "bits", "pico", "volumes")
    board(t, '{%s, "flash": {"tool": "openfpgaloader", "board": "basys3"}}' % BASYS)
    got = flash(t, "ofl-sram", "%s;go:a;buildwait;lua:os.remove('%s/a');%s;go:a;buildwait;progressdump" % (F, t.path("hold"), F))
    t.check("an SRAM load twice: run twice", got.split("\n")[0] + "\n" + runs(t), "button: ▶ fw · Loaded into SRAM in N s | row: done · Loaded into SRAM in N s\n2 runs")
    got = flash(t, "ofl-flash", "command:Program the FPGA's flash;flashwait;key:Down;key:Return;go:a;buildwait;command:Program the FPGA's flash;flashwait;key:Down;key:Return;progressdump")
    t.check("the FPGA's flash twice: the second not run", got.split("\n")[0] + "\n" + runs(t), "button: ▶ fw · Not programmed: unchanged since the last flash | row: Not programmed: unchanged since the last flash\n1 runs")


# ---------------------------------------------------------------- the build first


def test_the_build_first(t):
    # The Build tab's Build runs first, then (as it went well) the flash; a
    # build that fails flashes nothing.
    setup(t, "esp", "fwbin", "bits", "pico", "volumes")
    build = t.write(
        "build.lua",
        """blit.opt.lsp.enabled = false
blit.opt.git.enabled = false
blit.build.add("Stand-in", {detect = function() return true end, tasks = {
  {name = "Build", cmd = "echo built >>%s; exit $(cat %s)", default = true},
}})
"""
        % (t.path("log"), t.path("status")),
    )
    board(t, "{%s}" % STLINK)
    t.write("status", "0\n")
    t.check("the build first, then the flash", flash(t, "probe-rs", F + ";go:a;buildwait;progressdump", init=build), FLASHED + "\nbuilt\n" + PROBE_RS)
    t.check("asked again while it waits for its build: said, and flashed once", flash(t, "probe-rs", "command:Flash the board;" + F + ";go:a;buildwait;progressdump", init=build), "blit: A flash waits for its build already\n" + FLASHED + "\nbuilt\n" + PROBE_RS)
    t.write("status", "3\n")
    t.check("a build that fails: no flash", flash(t, "probe-rs", F + ";buildwait", init=build), "blit: Build failed: flashing fw did not start\nbuilt")


HELD = """blit.opt.lsp.enabled = false
blit.opt.git.enabled = false
blit.build.add("Stand-in", {detect = function() return true end, tasks = {
  {name = "Build", cmd = "echo built >>%s; while [ ! -e %s ]; do sleep 0.05; done", default = true},
}})
"""


def test_another_folder_meanwhile(t):
    # Another folder opened while the build before a flash runs: the flash is
    # called off, and said; the other folder's image of the same name is not
    # written.
    setup(t, "esp", "fwbin", "bits", "pico", "volumes")
    held = t.write("held.lua", HELD % (t.path("log"), t.path("hold/a")))
    board(t, "{%s}" % STLINK)
    shutil.copytree(t.path("proj"), t.path("other"))
    ask = "command:Flash the board;filewait:%s|built;" % t.path("log")
    got = flash(t, "probe-rs", ask + "workdir:%s;frame;go:a;buildwait;flashwait;buildwait" % t.path("other"), init=held)
    t.check("called off", got, "blit: Not flashed: another folder was opened meanwhile\nbuilt")
    t.write("other/x.c", "int x;\n")
    # (Two open at once, a file of the other in front meanwhile: it goes on.)
    beside = "panel;lua:blit.run('Add a folder beside the project\u2026');text:other;key:Return;key:Return;treewait;frame;"
    got = flash(t, "probe-rs", beside + ask + "open:%s/x.c;frame;go:a;flashwait;buildwait" % t.path("other"), init=held)
    t.check("a file of another open folder in front: flashed", grep(got, "another folder", "^built", "download"), "built\nprobe-rs download --chip STM32F411CEUx --probe 0483:374e:004D00283133510F37363734 --non-interactive --verify --reset build/fw.elf")


# ---------------------------------------------------------------- the keys


def test_the_keys(t):
    # gB in Normal mode, Cmd+Ctrl+B (Alt+Shift+B where Ctrl is the editor's
    # key) anywhere; named in the command search.
    P = setup(t, "esp", "fwbin", "bits", "pico", "volumes")
    chord, keys = ("cmd+ctrl+B", "Cmd+Ctrl+B  gB") if t.mac else ("alt+shift+B", "Alt+Shift+B  gB")
    board(t, "{%s}" % STLINK)
    t.write("proj/notes.txt", "notes\n")  # (a file in front, its text with the keyboard)

    def search(got, tail):
        return "\n".join(re.sub(tail[0], tail[1], re.sub(r"^commands \[[^]]*\] [0-9]* : >", "", l)) for l in got.split("\n"))

    got = flash(t, "probe-rs", "open:%s/notes.txt;key:cmd+shift+p;text:flash the board;finddump;key:Escape" % P)
    t.check("the command search: Flash the board first, with its keys", search(got, (r"\) .*", ")")), "Flash the board (%s)" % keys)
    for k in ("vim:gB", "key:" + chord):
        t.check("%s flashes the board" % k, flash(t, "probe-rs", "open:%s/notes.txt;%s;flashwait;go:a;buildwait;progressdump" % (P, k)), FLASHED + "\n" + PROBE_RS)
    got = flash(t, "probe-rs", "open:%s/notes.txt;key:cmd+shift+p;text:program the fpga;finddump;key:Escape" % P)
    t.check("the command search: programming the FPGA, both ways, first", search(got, (r" (Record|Put the program) .*", "")), "Program the FPGA (SRAM) Program the FPGA's flash Program the FPGA, load the program and debug it")


# ---------------------------------------------------------------- the Boards view


BASYS_ROWS = "fpga ftdi 0403:6010: Digilent FT2232 (FPGA)  210183A8F2C1  /dev/ttyUSB1 | fpga ftdi 0403:6010: Basys 3 (xc7a35t)  210183A8F2C1  /dev/ttyUSB1 | probe stlink 0483:374e: ST-LINK V3E  004D00283133510F37363734  /dev/ttyACM0"


def test_the_boards_view(t):
    # The devices: a Basys 3's FT2232 (its console on interface B) and an
    # ST-LINK, as Linux's /sys/bus/usb/devices has them (tests/drive/probes.py's).
    P = setup(t, "esp", "fwbin", "bits", "pico", "volumes", "usb")
    shutil.rmtree(P + "/.blit")
    os.makedirs(P + "/.blit")
    t.check("a Basys 3 seen by openFPGALoader: the board its serial number says, after its cable's row", flash(t, "probe-rs", "command:Choose the probe;probedump", scan="basys3", detect="basys3"), BASYS_ROWS)
    with open(t.path("ofl-log")) as f:
        t.check("(--detect asked through Digilent's cable, by its serial number)", f.read().rstrip("\n"), "openFPGALoader --detect -c digilent --usb-serial-num 210183A8F2C1")
    t.check(
        "Enter on the Basys 3: the board's flash openFPGALoader with -b basys3, its probe the cable",
        flash(t, "probe-rs", "command:Choose the probe;probewait;text:Basys 3;key:Return;probewait;flashdump", scan="basys3", detect="basys3"),
        """blit: proj's board: Basys 3 (xc7a35t) 210183A8F2C1, /dev/ttyUSB1
proj: tool openfpgaloader | board basys3 | cable  | interface  | target  | device  | address  | bitstream build/top.bit""",
    )
    with open(P + "/.blit/run.json") as f:
        t.check(
            "(the file)",
            f.read().replace("\n", "|"),
            '{|  "configurations": [|    {|      "name": "proj",|      "program": "build/top.bit",|      "board": {|        "probe": {"kind": "ftdi", "serial": "210183A8F2C1", "usb": "0403:6010"},|        "serial": {"port": "/dev/ttyUSB1"},|        "flash": {"tool": "openfpgaloader", "board": "basys3"},|        "bitstream": "build/top.bit"|      }|    }|  ]|}|',
        )
    t.write("proj/.blit/run.json", '{"configurations": [{"name": "proj", "program": "build/proj", "board": {"flash": {"tool": "probe-rs", "address": "0x0", "cable": "ft2232"}}}]}\n')
    t.check(
        "a flash object there already: its tool and board set, its cable gone, the rest kept",
        last(flash(t, "probe-rs", "command:Choose the probe;probewait;text:Basys 3;key:Return;probewait;flashdump", scan="basys3", detect="basys3")),
        "proj: tool openfpgaloader | board basys3 | cable  | interface  | target  | device  | address 0x0 | bitstream ",
    )
    t.write("proj/.blit/run.json", '{"configurations": [{"name": "proj", "program": "build/proj", "board": {"flash": {"tool": "vivado", "address": "0x0"}}}]}\n')
    t.check(
        "a board loaded through Vivado, chosen again: Vivado kept",
        last(flash(t, "probe-rs", "command:Choose the probe;probewait;text:Basys 3;key:Return;probewait;flashdump", scan="basys3", detect="basys3")),
        "proj: tool vivado | board basys3 | cable  | interface  | target  | device  | address 0x0 | bitstream ",
    )
    t.write("proj/.blit/run.json", '{"configurations": [{"name": "proj", "program": "build/proj", "board": {"flash": "vivado"}}]}\n')
    t.check(
        "(Vivado named alone: kept, as an object)",
        last(flash(t, "probe-rs", "command:Choose the probe;probewait;text:Basys 3;key:Return;probewait;flashdump", scan="basys3", detect="basys3")),
        "proj: tool vivado | board basys3 | cable  | interface  | target  | device  | address  | bitstream ",
    )
    # Digilent's own cable (a JTAG-HS2) on a board of another maker's: its
    # serial number says nothing of the board, so each with the FPGA is listed.
    with open(os.path.join(t.here, "flash", "ofl-scan-basys3.txt")) as f:
        hs2 = {"OFL_SCAN": t.write("hs2.txt", f.read().replace("210183A8F2C1", "210249A8F2C1"))}
    t.write("usb/1-7/serial", "210249A8F2C1\n")
    row = "fpga ftdi 0403:6010: %s  210249A8F2C1  /dev/ttyUSB1"
    t.check(
        "a cable that is no board's: the boards with its FPGA",
        flash(t, "probe-rs", "command:Choose the probe;probedump", detect="basys3", env=hs2).split(" | ")[:4],
        [row % n for n in ("Digilent FT2232 (FPGA)", "Basys 3 (xc7a35t)", "Arty A7-35T (xc7a35t)", "Cmod A7-35T (xc7a35t)")],
    )
    # The project's part (its Tcl script's): the board with it first, the others said not to have it.
    t.write("proj/build.tcl", "synth_design -top top -part xc7a35ticsg324-1L\n")
    t.check(
        "an Arty's part: the Arty first",
        flash(t, "probe-rs", "command:Choose the probe;probedump", detect="basys3", env=hs2),
        "fpga ftdi 0403:6010: Arty A7-35T (xc7a35t)  210249A8F2C1  /dev/ttyUSB1 | fpga ftdi 0403:6010: Digilent FT2232 (FPGA)  210249A8F2C1  /dev/ttyUSB1 | "
        "fpga ftdi 0403:6010: Basys 3 (xc7a35t)  210249A8F2C1  /dev/ttyUSB1  (xc7a35tcpg236, not the project's xc7a35tcsg324) | "
        "fpga ftdi 0403:6010: Cmod A7-35T (xc7a35t)  210249A8F2C1  /dev/ttyUSB1  (xc7a35tcpg236, not the project's xc7a35tcsg324) | probe stlink 0483:374e: ST-LINK V3E  004D00283133510F37363734  /dev/ttyACM0",
    )
    shutil.rmtree(P + "/.blit")
    os.makedirs(P + "/.blit")
    flash(t, "probe-rs", "command:Choose the probe;probewait;text:Arty;key:Return;probewait", detect="basys3", env=hs2)
    with open(P + "/.blit/run.json") as f:
        got = f.read()
    t.check("a new configuration for it: its bitstream and part", '"program": "build/top.bit"' in got and '"bitstream": "build/top.bit"' in got and '"chip": "xc7a35ticsg324-1L"' in got, True)


def test_openfpgaloader_seeing_nothing(t):
    # openFPGALoader's own output with no board (captured on the Mac and on the
    # Linux box): nothing is added; the same with openFPGALoader itself, where
    # it is installed.
    P = setup(t, "esp", "fwbin", "bits", "pico", "volumes", "usb")
    shutil.rmtree(P + "/.blit")
    os.makedirs(P + "/.blit")
    t.check("openFPGALoader seeing nothing (its real output): the picker's rows alone", flash(t, "probe-rs", "command:Choose the probe;probedump"), PICKER)
    t.check("a cable seen but no FPGA on it (--detect's real failure): the picker's rows alone", flash(t, "probe-rs", "command:Choose the probe;probedump", scan="basys3"), PICKER)
    path = os.pathsep.join(d for d in t.env["PATH"].split(os.pathsep) if d != t.path("bin"))
    ofl = shutil.which("openFPGALoader", path=path)
    if ofl and subprocess.run([ofl, "--detect", "-c", "digilent"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode != 0:
        os.remove(t.path("bin/openFPGALoader"))
        os.symlink(ofl, t.path("bin/openFPGALoader"))
        t.check("openFPGALoader itself, with no board: the picker's rows alone", flash(t, "probe-rs", "command:Choose the probe;probedump"), PICKER)
        os.remove(t.path("bin/openFPGALoader"))
        standin(t, "openFPGALoader")


# ---------------------------------------------------------------- another machine


def there(t):
    """A board on another machine (there/fw): its build, a login there that
    finds the stand-ins first (blit takes the PATH a login there has)."""
    T = t.path("there/fw")
    os.makedirs(T + "/.blit")
    os.makedirs(T + "/build")
    mkelf(t, T + "/build/fw.elf", "A", "x")
    for f in (".profile", ".zprofile", ".bash_profile"):
        t.write("there/" + f, 'PATH="%s:$PATH"\n' % t.path("bin"))
    t.write("there/fw/.blit/run.json", '{"configurations": [{"name": "fw", "program": "build/fw.elf", "board": {%s}}]}\n' % STLINK)
    return T


def test_another_machine(t):
    # A board on another machine: the tool found and run there (its stand-in
    # on the PATH there), the image read there; the Boards view from
    # openFPGALoader there, each row saying where.
    setup(t, "esp", "fwbin", "bits", "pico", "volumes", "usb")
    T = there(t)
    flashed = "button: ▶ fw · Flashed 1 KB in 2.07 s, verified | row: done · Flashed 1 KB in 2.07 s, verified\n" + PROBE_RS
    t.check("a board on another machine: flashed there", last(flash(t, "probe-rs", "remotewait;frame;boarddump;%s;go:a;buildwait;progressdump" % F, "ssh://box" + T, timed=True), 2), flashed)
    got = flash(t, "probe-rs", "remotewait;frame;boarddump;%s;go:a;buildwait;%s;buildwait;progressdump" % (F, F), "ssh://box" + T)
    t.check("(and not again, unchanged)", got.split("\n")[-2], "button: ▶ fw · Not flashed: unchanged since the last flash | row: Not flashed: unchanged since the last flash")
    # Asked for as soon as the connection is up, its run configurations still
    # being read there: the board is looked for once they have been, not said
    # to be missing. (A new image, so that it flashes again.)
    mkelf(t, T + "/build/fw.elf", "B", "y")
    t.check("a board on another machine, asked for before its folder is read", last(flash(t, "probe-rs", "remotewait;%s;go:a;buildwait;progressdump" % F, "ssh://box" + T, timed=True), 2), flashed)
    # (The Boards view with no board chosen: one that may be an FPGA's, whose
    # cables openFPGALoader is asked about. A microcontroller's is not.)
    os.remove(T + "/.blit/run.json")
    t.check(
        "the Boards view there",
        flash(t, "probe-rs", "remotewait;command:Choose the probe;probedump", "ssh://box" + T, scan="basys3", detect="basys3"),
        "fpga ftdi 0403:6010: Digilent FT2232 (FPGA)  210183A8F2C1  /dev/ttyUSB1  on box | fpga ftdi 0403:6010: Basys 3 (xc7a35t)  210183A8F2C1  /dev/ttyUSB1  on box | probe stlink 0483:374e: ST-LINK V3E  004D00283133510F37363734  /dev/ttyACM0  on box",
    )


def test_the_tools_not_installed_there(t):
    # The tools not installed there (the login shell there keeps the PATH it
    # is given, which has none of the stand-ins): the flash says which, and
    # where; the Boards view lists the devices, and says the boards on the
    # FPGA's cable go unnamed, and why.
    setup(t, "esp", "fwbin", "bits", "pico", "volumes", "usb")
    T = there(t)
    V = t.path("volumes")
    plainsh = t.write("plainsh", '#!/bin/sh\nshift\nexec /bin/sh -c "$@"\n', 0o755)
    without(t, t.path("bare"), "probe-rs", "openFPGALoader", "picotool", "dfu-util")
    bare = {"PATH": t.path("bare"), "SHELL": plainsh}
    mkelf(t, T + "/build/fw.elf", "C", "z")

    def blit_said(got):
        s = [l for l in got.split("\n") if l.startswith("blit: ")]
        return s[-1] if s else ""

    t.check("a tool not installed there: said, naming that machine", blit_said(flash(t, "probe-rs", "remotewait;%s;buildwait" % F, "ssh://box" + T, env=bare)), "blit: probe-rs is not installed on box")
    os.rename(T + "/.blit/run.json", T + "/.blit/run.away")  # (no board chosen: one that may be an FPGA's)
    got = flash(t, "probe-rs", "remotewait;command:Choose the probe;probedump", "ssh://box" + T, scan="basys3", detect="basys3", env=bare)
    os.rename(T + "/.blit/run.away", T + "/.blit/run.json")
    got = "".join(l + "/" for l in [l for l in got.split("\n") if not re.match(r"^blit: [^o]", l)][-2:])
    t.check(
        "the Boards view there without openFPGALoader: said",
        got,
        "blit: openFPGALoader is not installed on box: the boards on its cables are not named/fpga ftdi 0403:6010: Digilent FT2232 (FPGA)  210183A8F2C1  /dev/ttyUSB1  on box | probe stlink 0483:374e: ST-LINK V3E  004D00283133510F37363734  /dev/ttyACM0  on box/",
    )
    # A Pico on that machine with no picotool there: its .uf2 copied to the
    # boot ROM's volume there; with none mounted there, said.
    mkelf(t, T + "/build/blinky.elf", "P", "x")
    mkuf2(t, T + "/build/blinky.uf2", 16)
    t.write("there/fw/.blit/run.json", '{"configurations": [{"name": "blinky", "program": "build/blinky", "board": {%s}}]}\n' % BOOT)
    restarts(t, V + "/RPI-RP2")
    t.check("a Pico there with no picotool there: the UF2 copy there", last(flash(t, "picotool", "remotewait;%s;buildwait;progressdump" % F, "ssh://box" + T, env=bare)), "button: ▶ blinky · Flashed 4 KB in N s | row: done · Flashed 4 KB in N s")
    e = dict(bare, BLIT_UF2_VOLUMES=t.path("none"))
    t.check(
        "no picotool there, and no volume: said",
        blit_said(flash(t, "picotool", "remotewait;%s;buildwait" % F, "ssh://box" + T, env=e)),
        "blit: picotool is not installed on box, and no RPI-RP2 volume is mounted: hold BOOTSEL while plugging the board in",
    )
    t.write("there/fw/.blit/run.json", '{"configurations": [{"name": "fw", "program": "build/fw.elf", "board": {%s}}]}\n' % DFU)
    t.write("there/fw/build/fw.bin", "raw")
    t.check("dfu-util not installed there: said", blit_said(flash(t, "dfu-util", "remotewait;%s;buildwait" % F, "ssh://box" + T, env=bare)), "blit: dfu-util is not installed on box")


def test_connecting_under_reset(t):
    # A flash whose probe cannot reach the core (firmware that took the SWD
    # pins): connecting under reset is offered; "Flash the board, connecting
    # under reset" flashes the whole image so, in each tool's words, once; a
    # board with flash.under_reset always does; a tool with none says so.
    setup(t, "esp")
    board(t, "{%s}" % V2)
    got = flash(t, "openocd-connect-fail", F + ";buildwait")
    t.check("the failure: connecting under reset offered", grep(got, "^blit: .*under reset"), "blit: The probe could not connect to the chip: \"Flash the board, connecting under reset\" (\\hU) holds it in reset while connecting; a locked chip: Board actions…")
    # What else goes wrong between the probe and the chip, each said for what it is.
    for sample, words in (
        ("openocd-asleep", "connecting under reset"),
        ("probe-rs-noreset", "RST has to reach the chip's NRST"),
        ("probe-rs-link", "shorter SWD wires"),
        ("probe-rs-busy", "Another program has the probe"),
        ("openocd-busy", "Another program has the probe"),
        ("pyocd-target", "pyocd pack install"),
    ):
        got = flash(t, sample, F + ";buildwait")
        t.check(sample + ": said", words in grep(got, "^blit: "), True)
    cases = (
        ("openocd", "openocd", "openocd -f interface/stlink-dap.cfg -c 'transport select dapdirect_swd' -c 'adapter serial 6068FF286068FF286068FF28' -f target/stm32h7x_dual_bank.cfg -c 'reset_config srst_only srst_nogate connect_assert_srst' -c 'stm32h7x.cpu0 configure -event examine-start { catch { stm32h7x.dap apreg 2 4 0xE00E1004; stm32h7x.dap apreg 2 0xc 0x00700007 } }' -c 'program build/fw.elf verify reset exit'"),
        ("probe-rs", "probe-rs", "probe-rs download --chip STM32H743XIHx --probe 0483:3748:6068C3BF286068C3BF286068C3BF28 --non-interactive --connect-under-reset --verify --reset build/fw.elf"),
        ("pyocd", "pyocd", "pyocd load -W --connect under-reset -t stm32h743xihx -u 6068FF286068FF286068FF28 build/fw.elf"),
        ("stm32cubeprogrammer", "stm32cube", "STM32_Programmer_CLI -c port=SWD mode=UR sn=6068FF286068FF286068FF28 -w build/fw.elf -v -rst"),
    )
    for tool, sample, want in cases:
        board(t, "{%s}" % V2.replace('"flash": "openocd"', '"flash": "%s"' % tool))
        t.check("%s under reset" % tool, last(flash(t, sample, "command:Flash the board, connecting under reset;flashwait;" + END)), want)
    # (On another machine, asked for before its folder is read: so all the same.)
    T = there(t)
    got = flash(t, "probe-rs", "remotewait;command:Flash the board, connecting under reset;flashwait;go:a;buildwait", "ssh://box" + T)
    t.check("put off until the folder is read", " --connect-under-reset " in last(got), True)
    # (Once: the next flash is as ever.)
    board(t, "{%s}" % V2)
    got = flash(t, "openocd", "command:Flash the board, connecting under reset;flashwait;go:a;go:b;buildwait;command:Flash anyway;flashwait;" + END)
    t.check("only that flash", last(got), "openocd -f interface/stlink-dap.cfg -c 'transport select dapdirect_swd' -c 'adapter serial 6068FF286068FF286068FF28' -f target/stm32h7x_dual_bank.cfg -c 'stm32h7x.cpu0 configure -event examine-start { catch { stm32h7x.dap apreg 2 4 0xE00E1004; stm32h7x.dap apreg 2 0xc 0x00700007 } }' -c 'program build/fw.elf verify reset exit'")
    board(t, "{%s}" % V2.replace('"flash": "openocd"', '"flash": {"tool": "openocd", "under_reset": true}'))
    t.check("flash.under_reset: every flash", last(flash(t, "openocd", F + ";" + END)), cases[0][2])

"""The device manager (devicedesk.cpp, devicelist.cpp, appdevices.cpp): each
probe, cable and port used by one thing at a time. A board flashed during a
debug session with its serial monitor open, neither closed by hand: an Arm
probe's (probe-rs, a stand-in that runs QEMU as its gdb server) and an FPGA
cable's (openFPGALoader, a stand-in, while Vivado's Tcl session, another, has
the cable for the ILA tab). Each stand-in takes the probe or cable for itself
as the real one does (a folder made while it has it) and says so in a log when
somebody else has it; the port is tests/fake-serial.py's, which a flash tool's
exclusive open is tried on. And the Devices tab: what is plugged in here and
on another machine (tests/fake-ssh.sh stands in for ssh), whose board it is,
who uses it, blit's own and programs outside it, and what can be done to it.
"""

import os
import re
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import boards  # noqa: E402
import drive  # noqa: E402
import hdl  # noqa: E402
import probes  # noqa: E402
import serial as serialtab  # noqa: E402  (tests/drive/serial.py)

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
STLINK = '"probe": {"kind": "stlink", "serial": "004D00283133510F37363734", "usb": "0483:374e"}, "chip": "STM32F411CEUx"'
BASYS = '"probe": {"kind": "ftdi", "serial": "210183A8F2C1", "usb": "0403:6010"}'
# What a stand-in does first with the probe or cable it is given: takes it, or
# says who has it; and what a flash tool does with the board's port.
TAKE = 'mkdir "%(lock)s" 2>/dev/null || echo "$NAME: the device is held by $(cat "%(lock)s/who")" >>"$LOG"; echo "$NAME" >"%(lock)s/who"\n'
PORT = 'rm -f "%(tried)s"; printf "tryopen %(tried)s\\n" >"%(ctl)s"; for _ in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do [ -s "%(tried)s" ] && break; sleep 0.1; done; echo "$NAME: port $(cat "%(tried)s")" >>"$LOG"\n'


class Port(serialtab.Device):
    """A probe or cable plugged in, one of its ports ttyACM9 a pseudo-terminal's."""

    def __init__(self, t, vid, pid, manufacturer, product, number, iface):
        super().__init__(t)
        self.ids = (("idVendor", vid), ("idProduct", pid), ("bDeviceClass", "00"), ("manufacturer", manufacturer), ("product", product), ("serial", number))
        self.number = iface

    def start(self):
        super().start()
        for k, v in self.ids:
            self.t.write(self.usb + "/1-3/" + k, v + "\n")
        self.t.write(self.iface + "/bInterfaceNumber", self.number + "\n")


def told(t):
    """The log's lines, joined by " | ", the folder written @."""
    with open(t.path("log")) as f:
        return " | ".join(l.replace(t.dir, "@") for l in f.read().split("\n") if l)


def desk(out):
    """What the desk said, each time it was asked, its parts in order."""
    return [" | ".join(sorted(l.split(" | "))) for l in out if re.match(r"(debug|port|whole|waits|lent by|asking for): |nothing held$", l)]


def test_an_arm_probe(t):
    # An ST-LINK's board: its serial monitor open, debugged (stopped in main),
    # then flashed. The gdb server has let go of the probe before the flash
    # tool takes it, and the port is free for it; after it the session is
    # there again, with the new program, and the monitor has its port.
    P = boards.setup(t)
    dev = Port(t, "0483", "374e", "STMicroelectronics", "STLINK-V3", "004D00283133510F37363734", "01")
    dev.start()
    where = {"lock": t.path("lock"), "tried": t.path("tried"), "ctl": dev.ctl, "here": t.here, "P": P, "python": sys.executable}
    t.write(
        "bin/probe-rs",
        '#!/bin/sh\n[ "$1" = read ] && exec "%(python)s" "%(here)s/drive/fakechip.py" read probe-rs "$@"\nNAME="probe-rs $1"\n' % where
        + "case $1 in\ndownload)\n"
        + (TAKE + PORT) % where
        + 'sh "%(here)s/replay.sh" "%(here)s/progress/probe-rs.txt" && "%(python)s" "%(here)s/drive/fakechip.py" write "$@"; st=$?\nrm -rf "%(lock)s"; echo "$NAME: done" >>"$LOG"; exit $st ;;\ngdb)\n' % where
        + "while [ $# -gt 1 ]; do [ \"$1\" = --gdb-connection-string ] && a=$2; shift; done\n"
        + TAKE % where
        + 'qemu-system-arm -M mps2-an385 -nographic -monitor none -serial none -kernel "%(P)s/cm.elf" -S -gdb tcp:$a & q=$!\n' % where
        + 'trap \'kill $q; wait $q; rm -rf "%(lock)s"; echo "$NAME: ended" >>"$LOG"; exit 0\' TERM INT HUP\necho "$NAME: serving" >>"$LOG"\nwait $q; rm -rf "%(lock)s" ;;\nesac\n' % where,
        0o755,
    )
    t.write("fw/.blit/run.json", '{ "configurations": [ { "name": "fw", "program": "cm.elf", "board": { %s, "serial": { "port": "%s" }, "debug": { "port": %d, %s } } } ] }\n' % (STLINK, dev.port, boards.port() + 3, boards.gdb(t)))
    t.write("log", "")
    env = {"PATH": t.path("bin") + os.pathsep + t.env["PATH"], "BLIT_USB_ROOT": dev.usb, "BLIT_USB_DEV": dev.dev}
    try:
        b = t.blit(P + "/cm.c", size="2200x900", env=env, cwd=P)
        b("workdir:%s;frame;command:Open the board's serial monitor;serialstate:open;command:Start or continue debugging;debugwait:stopped" % P)
        t.check("a debug session and a serial monitor on one probe", desk(b("desk")), ["debug: debugging fw | port: the serial monitor on ttyACM9"])
        out = b("command:Choose the probe;probewait;findnotes;findfoot;key:Escape;frame")
        t.check("the probe the debugger holds, said where one is chosen", (out[-2].startswith("in use: debugging fw · the serial monitor on"), "Lent to a flash or a debug session" in out[-1]) if len(out) > 1 else out, (True, True))
        t.check("(flashed for it with the port let go of, then served)", told(t), "probe-rs download: port opened | probe-rs download: done | probe-rs gdb: serving")
        t.write("log", "")
        b("command:Flash anyway;flashwait;buildwait;debugwait:stopped;serialstate:open")
        t.check("flashed during both: the server ended first, the port free, the session served again after", told(t), "probe-rs gdb: ended | probe-rs download: port opened | probe-rs download: done | probe-rs gdb: serving")
        t.check("both there again", desk(b("desk")), ["debug: debugging fw | port: the serial monitor on ttyACM9"])
        t.check("the session at the new program's main", [l for l in b("debugdump") if "stack: " in l][-1].split("; vars")[0], "stopped (breakpoint); stack: main@17")
        # Stopped by hand while the probe is lent: it stays stopped.
        b("key:shift+F5;debugwait:idle")
        t.check("the session ended by hand: only the monitor", desk(b("desk")), ["port: the serial monitor on ttyACM9"])
        b.close()
        t.check("nothing left running", boards.left(t), "nothing left")
    finally:
        dev.stop()
        boards.end_qemus(t)


def test_an_fpga_cable(t):
    # A Basys 3's cable: Vivado's Tcl session has its JTAG side (the ILA tab),
    # a serial monitor its other port. Programmed through openFPGALoader: the
    # hardware session closes its target first, and opens it again after.
    if not shutil.which("tclsh"):
        return t.skip("tclsh is not installed here")
    t.init(INIT)
    os.makedirs(t.path("home"))
    dev = Port(t, "0403", "6010", "Digilent", "Digilent USB Device", "210183A8F2C1", "01")
    dev.start()
    where = {"lock": t.path("lock"), "tried": t.path("tried"), "ctl": dev.ctl, "here": t.here}
    vivado = hdl.FAKE_VIVADO.replace("proc open_hw_target {t} { set ::target $t }", "", 1).replace(
        "fconfigure stdout",
        """proc say {s} { set f [open $::env(LOG) a]; puts $f "vivado: $s"; close $f }
proc open_hw_target {t} {
    if {[file exists {%(lock)s}]} { say "the device is held"; error "the cable is in use" }
    file mkdir {%(lock)s}; exec echo vivado > {%(lock)s/who}
    set ::target $t; say "opened the target"
}
proc close_hw_target {} { if {[info exists ::target]} { unset ::target; file delete -force {%(lock)s}; say "closed the target" } }
proc disconnect_hw_server {} { catch {unset ::server} }
fconfigure stdout"""
        % where,
        1,
    )
    t.check("(the stand-in's target is this test's)", vivado.count("proc open_hw_target"), 1)
    t.write("bin/vivado", vivado, 0o755)
    t.write("bin/openFPGALoader", '#!/bin/sh\ncase "$1" in --scan-usb|--detect) exit 0 ;; esac\nNAME=openFPGALoader\n' + (TAKE + PORT) % where + 'sh "%(here)s/replay.sh" "%(here)s/progress/ofl-sram.txt"; st=$?; rm -rf "%(lock)s"; echo "$NAME: done" >>"$LOG"; exit $st\n' % where, 0o755)
    P = t.path("top")
    t.write("top/build/ila_top.ltx", "{}\n")
    t.write("top/build/ila_top.bit", "bits\n")
    t.write("top/rtl/ila_top.v", "module ila_top; endmodule\n")
    t.write("top/.blit/run.json", '{"configurations": [{"name": "top", "program": "build/ila_top.bit", "board": {%s, "serial": {"port": "%s"}, "chip": "xc7a35tcpg236-1", "flash": {"tool": "openfpgaloader", "board": "basys3"}, "bitstream": "build/ila_top.bit"}}]}\n' % (BASYS, dev.port))
    t.write("log", "")
    env = {
        "PATH": t.path("bin") + os.pathsep + os.environ["PATH"],
        "HOME": t.path("home"),
        "LOG": t.path("log"),
        "ILA_LOG": t.path("ila.log"),
        "ILA_CSV": os.path.join(t.here, "wave", "ila_one.csv"),
        "BLIT_USB_ROOT": dev.usb,
        "BLIT_USB_DEV": dev.dev,
    }
    try:
        b = t.blit(P + "/rtl/ila_top.v", size="1600x900", env=env, cwd=P)
        b("workdir:%s;frame;command:Open the board's serial monitor;serialstate:open;command:Show the ILA;frame;ilawait" % P)
        held = ["debug: the ILA in Vivado | port: the serial monitor on ttyACM9"]
        t.check("the hardware session and a serial monitor on one cable", desk(b("desk")), held)
        t.check("(its target opened)", told(t), "vivado: opened the target")
        t.write("log", "")
        b("command:Flash the board;flashwait;buildwait;ilawait;serialstate:open")
        t.check("programmed during both: the target closed first, the port free, opened again after", told(t), "vivado: closed the target | openFPGALoader: port opened | openFPGALoader: done | vivado: opened the target")
        t.check("both there again", desk(b("desk")), held)
        t.check("the ILA read again", [l for l in b("command:Show the ILA;frame;ilawait;frame;iladump") if l.startswith("ILA: ")][-1].startswith("ILA: hw_ila_1 | hw_ila_1 · xc7a35t_0 (xc7a35t) · IDLE"), True)
        b.close()
    finally:
        dev.stop()


# ---------------------------------------------------------------- the Devices tab


def page(t, b, script):
    """The Devices tab after a script: its lines, spaces squeezed, the folder written @."""
    out = b(script + ";settle;frame;docdump:60")
    return [re.sub(r" {2,}", " · ", l.replace(t.dir, "@").strip().lstrip(">").replace("|", "").strip()) for l in out if not l.startswith("blit: ")]


def row(lines, word, dev=None):
    """The row with that word (dev: without the stand-in device's own hold on its port)."""
    l = next((l for l in lines if word in l), "no row with " + word)
    if not dev:
        return l
    parts = l.split(" · ")
    its = next((i for i, u in enumerate(parts) if u.endswith("(pid %d)" % dev.proc.pid)), -1)
    if its >= 0:
        parts[its : its + 1] = [] if any("(pid " in u or "monitor" in u for u in parts[:its] + parts[its + 1 :]) else ["free"]
    return " · ".join(parts)


def python(l):
    """The row, Python's process by one name (python3 on Linux, Python on macOS)."""
    return re.sub(r"[Pp]ython[0-9.]* \(pid", "python (pid", l)


def test_the_list(t):
    # Everything plugged in, named, by kind, with whose board it is; a port in
    # use by a monitor of blit's and by a program outside it; the machine
    # added with `a`; what each key does.
    dev = Port(t, "0483", "374e", "STMicroelectronics", "STLINK-V3", "004D00283133510F37363734", "01")
    dev.start()
    t.init(INIT)
    probes.dev(t, dev.usb, "1-7", "0403", "6010", "00", "Digilent", "Digilent USB Device", "210183A8F2C1")
    probes.iface(t, dev.usb, "1-7:1.1", "01", "Digilent USB Device", "ttyUSB1")
    probes.dev(t, dev.usb, "1-8", "1915", "c00a", "ef", "Nordic Semiconductor", "PPK2", "D9C5E3F1")
    probes.dev(t, dev.usb, "1-9", "1ab1", "04ce", "00", "Rigol Technologies", "DS1000Z Series", "DS1ZA0001")
    probes.dev(t, dev.usb, "1-10", "046d", "c31c", "00", "Logitech", "USB Keyboard", "")
    t.write("bin/openFPGALoader", '#!/bin/sh\necho "$*" >>"$LOG"\ncase "$1" in --scan-usb) exec sh "%s/replay.sh" "%s/flash/ofl-scan-basys3.txt" ;; --detect) exec sh "%s/replay.sh" "%s/flash/ofl-detect-basys3.txt" ;; esac\n' % ((t.here,) * 4), 0o755)
    os.makedirs(t.path("there"))
    P = t.path("proj")
    t.write("proj/a.c", "int a;\n")
    t.write(
        "proj/.blit/run.json",
        '{"configurations": [{"name": "fw", "program": "build/fw.elf", "board": {%s, "serial": {"port": "%s"}}}, {"name": "motor", "program": "m.elf", "board": {"probe": {"kind": "jlink", "serial": "801005"}, "chip": "nRF52840_xxAA"}}]}\n' % (STLINK, dev.port),
    )
    t.write("log", "")
    env = {
        "PATH": t.path("bin") + os.pathsep + t.env["PATH"],
        "LOG": t.path("log"),
        "BLIT_USB_ROOT": dev.usb,
        "BLIT_USB_DEV": dev.dev,
        "BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"),
        "BLIT_FAKE_HOME": t.path("there"),
        "BLIT_FAKE_PORTS": "1",  # (the machine's own lsof there: who holds the port is asked of it)
    }
    holder = None
    try:
        b = t.blit(P + "/a.c", size="1900x900", env=env, cwd=P)
        got = page(t, b, "workdir:%s;frame;command:Show the devices" % P)
        t.check("a probe, and whose board it is", row(got, "ST-LINK", dev), "Probe · ST-LINK V3E · 004D00283133510F37363734 · ttyACM9 · free · fw (STM32F411CEUx)")
        t.check("an FPGA's cable, and the board openFPGALoader finds on it", row(got, "FPGA cable").startswith("FPGA cable · Digilent FT2232 (FPGA) · 210183A8F2C1 · ttyUSB1 · free · Basys 3"), True)
        t.check("a meter", row(got, "Meter"), "Meter · Power Profiler Kit II · D9C5E3F1 · free")
        t.check("an instrument", row(got, "Instrument"), "Instrument · DS1000Z Series · DS1ZA0001 · free")
        t.check("a board whose probe is not plugged in", row(got, "motor"), "Board · jlink · 801005 · not plugged in · motor (nRF52840_xxAA)")
        t.check("a keyboard is none of them", [l for l in got if "Keyboard" in l], [])
        # An instrument's row: its traces and its rails, the address there already.
        at = "command:Go to line…;text:%d;key:Return;frame;key:Return;frame;" % (next(i for i, l in enumerate(got) if "Instrument" in l))
        out = b(at + "text:Capture its traces;key:Return;frame;findprompt;finddump;key:Escape")
        t.check("an oscilloscope's capture asked for, its address filled in", ("Oscilloscope" in out[-2], "USB0::0x1AB1::0x04CE::DS1ZA0001::INSTR" in out[-1]), (True, True))
        out = b(at + "text:supply rails;key:Return;settle;messagewait:The project has no .blit/rails.csv;frame;toastclick;settle;frame")
        t.check("its supply rails: the table made on it", "# 3V3,USB0::0x1AB1::0x04CE::DS1ZA0001::INSTR,1,3.3,0.5,\n" in open(t.path("proj/.blit/rails.csv")).read() or out, True)
        t.write("proj/.blit/rails.csv", "rail,instrument,volts\nA,127.0.0.1:1,5\n")
        rails = "command:Close the tab;command:Show the devices;frame;" + at + "text:supply rails;key:Return;settle;messagewait:No rail of .blit/rails.csv is on USB0;frame;toastclick;settle;frame;"
        out = b(rails)
        t.check("a table without it: a row added, in its columns", open(t.path("proj/.blit/rails.csv")).read(), "rail,instrument,volts\nA,127.0.0.1:1,5\n# NAME,USB0::0x1AB1::0x04CE::DS1ZA0001::INSTR,3.3\n")
        # Open as text with changes not saved: the row goes there, the file left alone.
        t.write("proj/.blit/rails.csv", "rail,instrument,volts\nA,127.0.0.1:1,5\n")
        b("command:Close the tab;open:.blit/rails.csv;settle;frame;command:Show the CSV or TSV file as a table, or as text;settle;frame;key:cmd+a;text:rail,instrument,volts;key:Return;text:B,127.0.0.1:2,4;key:Return;frame")
        out = b(rails.replace("command:Close the tab;", "") + "docdump:20")
        t.check("open with changes of the user's: put after them, for them to save", ("B,127.0.0.1:2,4" in " ".join(out) and "# NAME,USB0::0x1AB1::0x04CE::DS1ZA0001::INSTR,3.3" in " ".join(out) or out, open(t.path("proj/.blit/rails.csv")).read()), (True, "rail,instrument,volts\nA,127.0.0.1:1,5\n"))
        b("command:Undo;command:Undo")
        b("command:Close the tab;command:Close the tab;command:Show the devices;frame;command:Go to line…;text:%d;key:Return;frame" % (next(i for i, l in enumerate(got) if "ST-LINK" in l)))
        # The serial monitor of its port, from the list; then let go of with x, and opened again.
        b("key:Return;frame;text:Serial monitor;key:Return;serialstate:open")
        got = page(t, b, "command:Show the devices")
        t.check("Enter: its port's serial monitor; and who has it, said", row(got, "ST-LINK", dev), "Probe · ST-LINK V3E · 004D00283133510F37363734 · ttyACM9 · the serial monitor on ttyACM9 · fw (STM32F411CEUx)")
        got = page(t, b, "key:x;serialstate:released")
        t.check("x: let go of", row(got, "ST-LINK", dev), "Probe · ST-LINK V3E · 004D00283133510F37363734 · ttyACM9 · free · fw (STM32F411CEUx)")
        # A program outside blit has the port: said, by name.
        holder = subprocess.Popen([sys.executable, "-c", "import os, sys, time; f = os.open(sys.argv[1], os.O_RDWR | os.O_NOCTTY); print('open', flush=True); time.sleep(600)", dev.port], stdout=subprocess.PIPE, text=True)
        holder.stdout.readline()
        got = page(t, b, "key:r")
        t.check("held by a program outside blit", python(row(got, "ST-LINK", dev)), "Probe · ST-LINK V3E · 004D00283133510F37363734 · ttyACM9 · python (pid %d) · fw (STM32F411CEUx)" % holder.pid)
        holder.kill()
        holder.wait()
        # Plugged out: gone from the list by itself, the board said to be away.
        shutil.rmtree(dev.usb + "/1-8")
        t.check("a meter unplugged is gone from the list by itself", drive.wait_for(lambda: not [l for l in page(t, b, "wait:200") if "Meter" in l], 15), True)
        # Another machine's, added by name: its devices are read by blit's agent there.
        got = page(t, b, "key:a;frame;text:box;key:Return;frame")
        at = got.index("box") if "box" in got else 0
        t.check("another machine's devices, and who holds them there", at > 0 and python(row(got[at:], "Probe")), "Probe · ST-LINK V3E · 004D00283133510F37363734 · ttyACM9 · python (pid %d)" % dev.proc.pid)
        b.close()
    finally:
        if holder:
            holder.kill()
        dev.stop()


def test_why_not(t):
    # Why a device may not be had, where it is chosen: a probe a debug session
    # has, and one that is not this user's to open (its node's mode), each said
    # in "Choose the probe" and on the Devices tab, whose row leads to the fix.
    if os.geteuid() == 0:
        return t.skip("root may open everything")
    dev = Port(t, "0483", "374e", "STMicroelectronics", "STLINK-V3", "004D00283133510F37363734", "01")
    dev.start()
    t.init(INIT)
    probes.dev(t, dev.usb, "1-7", "1366", "1015", "00", "SEGGER", "J-Link", "000801234567")
    t.write(dev.usb + "/1-7/busnum", "1\n")
    t.write(dev.usb + "/1-7/devnum", "9\n")
    t.write("dev/bus/usb/001/009", "")
    os.chmod(t.path("dev/bus/usb/001/009"), 0o400)
    probes.dev(t, dev.usb, "1-8", "0403", "6014", "00", "Digilent", "Digilent USB Device", "210249")
    os.makedirs(t.path("there"))
    t.write("bin/openFPGALoader", "#!/bin/sh\nexit 0\n", 0o755)
    t.write("proj/a.c", "int a;\n")
    t.write("proj/.blit/run.json", '{"configurations": [{"name": "fw", "program": "build/fw.elf", "board": {%s, "serial": {"port": "%s"}}}]}\n' % (STLINK, dev.port))
    P = t.path("proj")
    env = {"PATH": t.path("bin") + os.pathsep + t.env["PATH"], "BLIT_USB_ROOT": dev.usb, "BLIT_USB_DEV": dev.dev, "BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("there")}
    try:
        b = t.blit(P + "/a.c", size="2200x900", env=env, cwd=P)
        pick = "command:Choose the probe;probewait;text:%s;findnotes;findfoot"
        b("workdir:%s;frame;command:Open the board's serial monitor;serialstate:open" % P)
        out = b(pick % "V3E")
        t.check("held: by whom, beside the probe", out[-2].startswith("in use: the serial monitor on ttyACM9") or out, True)
        t.check("and that it is lent", "Lent to a flash or a debug session" in out[-1] or out, True)
        out = b("key:Escape;" + pick % "J-Link")
        t.check("one that is not the user's to open", out[-2].split(" | ")[0], "not yours to open")
        t.check("and where the fix is", '"Check the probe and serial port permissions" says how' in out[-1] or out, True)
        out = b("key:Escape;" + pick % "Digilent")
        # (The first row's: letters of a temporary folder's name can match too, further down.)
        t.check("a free one: nothing", out[-2].split(" | ")[0], "")
        got = page(t, b, "key:Escape;command:Show the devices")
        t.check("on its row of the Devices tab", row(got, "J-Link"), "Probe · J-Link · 000801234567 · not yours to open")
        # Enter on it: the fix first (the Permissions tab on Linux; a Mac needs none, and says so).
        out = b("command:Go to line…;text:%d;key:Return;frame;key:Return;frame;finddump" % (next(i for i, l in enumerate(got) if "J-Link" in l)))
        t.check("what it can do: how to open it, first", ">Not yours to open: how to change that…" in out[-1] or out, True)
        out = b("key:Return;settle;frame;docdump:40;toastdump")
        t.check("which leads there", ("Permissions" if sys.platform.startswith("linux") else "need no udev rules or groups here") in " ".join(out) or out, True)
        # Another machine's: what to run there, as the command is about this one.
        got = page(t, b, "command:Show the devices;key:a;frame;text:box;key:Return;frame")
        at = got.index("box") if "box" in got else 0
        t.check("another machine's, on its row", at > 0 and row(got[at:], "J-Link"), "Probe · J-Link · 000801234567 · not yours to open")
        out = b("command:Go to line…;text:%d;key:Return;frame;key:Return;frame;key:Return;messagewait:Not yours to open on box;toastdump" % (at + next(i for i, l in enumerate(got[at:]) if "J-Link" in l)))
        t.check("and what to do there", 'ATTRS{idVendor}=="1366"' in " ".join(out) or out, True)
        # Theirs again: free, by itself.
        os.chmod(t.path("dev/bus/usb/001/009"), 0o600)
        t.check("opened up: free", row(page(t, b, "key:r"), "J-Link"), "Probe · J-Link · 000801234567 · free")
        b.close()
    finally:
        dev.stop()


def test_which_of_several(t):
    # Flash with a board that names no probe, and two that fit: who has each is
    # said in that list too.
    dev = Port(t, "0483", "374e", "STMicroelectronics", "STLINK-V3", "004D00283133510F37363734", "01")
    dev.start()
    t.init(INIT)
    probes.dev(t, dev.usb, "1-7", "0483", "374b", "00", "STMicroelectronics", "STM32 STLink", "0670FF")
    t.write("proj/a.c", "int a;\n")
    t.write("proj/fw.elf", "x")
    t.write("bin/probe-rs", "#!/bin/sh\nexit 1\n", 0o755)
    t.write("proj/.blit/run.json", '{"configurations": [{"name": "fw", "program": "fw.elf", "board": {"chip": "STM32F411CEUx", "flash": "probe-rs", "serial": {"port": "%s"}}}]}\n' % dev.port)
    P = t.path("proj")
    env = {"PATH": t.path("bin") + os.pathsep + t.env["PATH"], "BLIT_USB_ROOT": dev.usb, "BLIT_USB_DEV": dev.dev}
    try:
        b = t.blit(P + "/a.c", size="2200x900", env=env, cwd=P)
        out = b("workdir:%s;frame;command:Open the board's serial monitor;serialstate:open;command:Flash the board;probewait;frame;findprompt;findnotes;key:Escape" % P)
        t.check("asked which", out[-2], "Which probe is the board's?")
        t.check("who has each", sorted(re.sub(r" · .*", "", n) for n in out[-1].split(" | ")), ["", "in use: the serial monitor on ttyACM9"])
        b.close()
    finally:
        dev.stop()


def test_the_machines_setting(t):
    # devices.machines: listed from the start, a machine that cannot be
    # reached said so and the rest of the list there all the same.
    dev = Port(t, "0483", "374e", "STMicroelectronics", "STLINK-V3", "004D00283133510F37363734", "01")
    dev.start()
    t.write("machines.lua", INIT + 'blit.opt.devices.machines = { "lab" }\n')
    t.write("proj/a.c", "int a;\n")
    env = {"BLIT_INIT": t.path("machines.lua"), "BLIT_USB_ROOT": dev.usb, "BLIT_USB_DEV": dev.dev, "BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("there"), "BLIT_FAKE_FAIL": "No route to host"}
    os.makedirs(t.path("there"))
    try:
        b = t.blit(t.path("proj/a.c"), size="1900x900", env=env, cwd=t.path("proj"))
        got = page(t, b, "workdir:%s;frame;command:Show the devices" % t.path("proj"))
        t.check("this machine's, though the other cannot be reached", row(got, "ST-LINK", dev), "Probe · ST-LINK V3E · 004D00283133510F37363734 · ttyACM9 · free")
        t.check("the other said so", "lab" in got and got[got.index("lab") + 1] != "", True)
        b.close()
    finally:
        dev.stop()


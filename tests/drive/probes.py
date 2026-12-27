"""The probe and port picker: USB devices named from probes.cpp's table (a
probe and its serial port one row), "Choose the probe…" writing the one
chosen into the run configuration's board in .blit/run.json (the rest of
the file as it was written) and read back; on another machine through its
agent (tests/fake-ssh.sh stands in for ssh); and this machine's own
devices, whatever is plugged in, checked for their shape.

The devices are folders laid out as Linux's /sys/bus/usb/devices is,
which BLIT_USB_ROOT points blit (and its agent) at on either system. The
ids are the table's; the strings are the firmware's where it says them
(Black Magic: blackmagic v2.0.0 src/platforms/common/usb_descriptors.h
lines 423-427; the Raspberry Pi Debug Probe: debugprobe-v2.3.1
src/usb_descriptors.c lines 137-142; Digilent's product string: OpenOCD
0.12.0 tcl/interface/ftdi/digilent_jtag_hs3.cfg line 9), and otherwise
stand-ins (serial numbers, the other products' names).
"""

import os
import re
import subprocess


def dev(t, root, name, vid, pid, cls, manufacturer, product, serial):
    """A device's folder (serial may be bytes)."""
    d = os.path.join(root, name)
    os.makedirs(d, exist_ok=True)
    for f, v in (("idVendor", vid), ("idProduct", pid), ("bDeviceClass", cls), ("manufacturer", manufacturer), ("product", product), ("serial", serial)):
        if v:
            with open(os.path.join(d, f), "wb") as o:
                o.write((v.encode() if isinstance(v, str) else v) + b"\n")


def iface(t, root, name, number, interface, tty):
    """An interface's folder, its tty as cdc-acm has it (tty/ttyACM0) or as a
    usb-serial driver does (ttyUSB0/)."""
    d = os.path.join(root, name)
    os.makedirs(d, exist_ok=True)
    t.write(os.path.join(d, "bInterfaceNumber"), number + "\n")
    if interface:
        t.write(os.path.join(d, "interface"), interface + "\n")
    if tty.startswith("ttyACM"):
        os.makedirs(os.path.join(d, "tty", tty))
    elif tty.startswith("ttyUSB"):
        os.makedirs(os.path.join(d, tty, "tty", tty))


def setup(t):
    """The other machine's home (there/), the fake ssh, an openFPGALoader that
    finds none (the picker asks it for the boards on an FTDI chip: so that a
    real one, and a real board plugged into this machine, is not asked), and
    the devices: usb/ a probe of each kind and more, others/ nothing but a
    keyboard and a hub, empty/ nothing at all."""
    os.makedirs(t.path("there"))
    t.env["BLIT_SSH"] = os.path.join(t.here, "fake-ssh.sh")
    t.env["BLIT_FAKE_HOME"] = t.path("there")
    t.write("bin/openFPGALoader", "#!/bin/sh\nexit 0\n", 0o755)
    t.env["PATH"] = t.path("bin") + os.pathsep + t.env["PATH"]
    U = t.path("usb")
    dev(t, U, "usb1", "1d6b", "0002", "09", "Linux xhci-hcd", "xHCI Host Controller", "0000:0e:00.3")
    dev(t, U, "1-1", "0483", "374e", "00", "STMicroelectronics", "STLINK-V3", "004D00283133510F37363734")
    iface(t, U, "1-1:1.0", "00", "", "")
    iface(t, U, "1-1:1.1", "01", "ST-Link VCP Ctrl", "ttyACM0")
    iface(t, U, "1-1:1.2", "02", "ST-Link VCP Data", "")
    dev(t, U, "1-2", "0483", "3748", "00", "STMicroelectronics", "STM32 STLink", b"U\377k\006IwVRR8\024\207")
    iface(t, U, "1-2:1.0", "00", "", "")
    dev(t, U, "1-3", "1366", "1015", "00", "SEGGER", "J-Link", "000801234567")
    iface(t, U, "1-3:1.0", "00", "CDC", "ttyACM1")
    iface(t, U, "1-3:1.2", "02", "BULK interface", "")
    dev(t, U, "1-4", "2e8a", "000c", "00", "Raspberry Pi", "Debug Probe (CMSIS-DAP)", "E6633861A3978538")
    iface(t, U, "1-4:1.0", "00", "CMSIS-DAP v2 Interface", "")
    iface(t, U, "1-4:1.1", "01", "CDC-ACM UART Interface", "ttyACM2")
    dev(t, U, "1-5", "303a", "1001", "ef", "Espressif", "USB JTAG/serial debug unit", "F4:12:FA:00:00:01")
    iface(t, U, "1-5:1.0", "00", "", "ttyACM3")
    iface(t, U, "1-5:1.2", "02", "", "")
    dev(t, U, "1-6", "1d50", "6018", "ef", "Black Magic Debug", "Black Magic Probe v2.0.0", "7BB180B4")
    iface(t, U, "1-6:1.0", "00", "Black Magic GDB Server", "ttyACM4")
    iface(t, U, "1-6:1.2", "02", "Black Magic UART Port", "ttyACM5")
    iface(t, U, "1-6:1.4", "04", "Black Magic DFU", "")
    dev(t, U, "1-7", "0403", "6010", "00", "Digilent", "Digilent USB Device", "210183A8F2C1")
    iface(t, U, "1-7:1.0", "00", "Digilent USB Device", "ttyUSB0")
    iface(t, U, "1-7:1.1", "01", "Digilent USB Device", "ttyUSB1")
    dev(t, U, "1-8", "10c4", "ea60", "00", "Silicon Labs", "CP2102N USB to UART Bridge Controller", "0001")
    iface(t, U, "1-8:1.0", "00", "", "ttyUSB2")
    dev(t, U, "1-9", "1a86", "7523", "ff", "", "USB Serial", "")
    iface(t, U, "1-9:1.0", "00", "", "ttyUSB3")
    dev(t, U, "1-10", "2e8a", "0003", "00", "Raspberry Pi", "RP2 Boot", "E0C912D24340")
    dev(t, U, "1-11", "046d", "c52b", "00", "Logitech", "USB Receiver", "")
    dev(t, U, "1-12", "0d28", "0204", "00", "ARM", "DAPLink CMSIS-DAP", "0240000034544e45")
    iface(t, U, "1-12:1.1", "01", "mbed Serial Port", "ttyACM6")
    dev(t, U, "1-13", "1366", "1008", "00", "SEGGER", "J-Link", "000801234568")
    iface(t, U, "1-13:1.0", "00", "CMSIS-DAP", "")
    dev(t, U, "1-14", "05e3", "0610", "09", "GenesysLogic", "USB2.1 Hub", "")
    # A Pico running the Pico SDK's USB serial, and an STM32 in its DFU boot
    # ROM (the strings: the owner's Pico's, as IOKit had them; ST's, stand-ins).
    dev(t, U, "1-15", "2e8a", "000a", "ef", "Raspberry Pi", "Pico", "A58565170D696C53")
    iface(t, U, "1-15:1.0", "00", "Board CDC", "ttyACM7")
    iface(t, U, "1-15:1.2", "02", "Reset", "")
    dev(t, U, "1-16", "0483", "df11", "00", "STMicroelectronics", "STM32  BOOTLOADER", "205F34915741")
    # Nothing but a keyboard and a hub; and nothing at all.
    O = t.path("others")
    dev(t, O, "1-1", "046d", "c52b", "00", "Logitech", "USB Receiver", "")
    dev(t, O, "1-2", "05e3", "0610", "09", "GenesysLogic", "USB2.1 Hub", "")
    os.makedirs(t.path("empty"))
    t.env["BLIT_USB_ROOT"] = U


def run(t, folder, script, usb=None):
    """The last line the run printed (with the devices in usb, the fake tree unless said)."""
    out = t.once("workdir:%s;frame;%s" % (folder, script), size="1000x700", env={"BLIT_USB_ROOT": usb} if usb else None)
    return out[-1].replace(t.dir, "~") if out else ""


def lines(path, sep="|"):
    """The file's lines each followed by sep (a shell suite's `tr '\\n' '|'`)."""
    with open(path) as f:
        return f.read().replace("\n", sep)


def rc(t):
    """A run.json of the user's (rc/), two configurations."""
    t.write(
        "rc/.blit/run.json",
        """{ "configurations": [
    { "name": "app",   "program": "build/app" },
    {
        "name": "fw",
        "program": "build/fw.elf",
        "board": { "chip": "STM32F411CEUx", "probe": "OLD", "serial": { "baud": 115200, "port": "/dev/old" }, "flash": "probe-rs" },
        "debug": { "adapter": "gdb" }
    }
  ]
}
""",
    )
    return t.path("rc")


def test_the_table_and_the_rows(t):
    setup(t)
    P = t.path("proj")
    os.makedirs(P)
    t.check(
        "each probe, programmer, boot ROM and port named; a probe and its port one row; hubs, the keyboard and the rest left out; the RP2040 boot ROM's serial number (its version, the same on every RP2040) not shown",
        run(t, P, "command:Choose the probe;probedump"),
        "probe blackmagic 1d50:6018: Black Magic Probe  7BB180B4  /dev/ttyACM5  gdb /dev/ttyACM4 | fpga ftdi 0403:6010: Digilent FT2232 (FPGA)  210183A8F2C1  /dev/ttyUSB1 | probe esp-usb-jtag 303a:1001: Espressif USB-Serial/JTAG  F4:12:FA:00:00:01  /dev/ttyACM3 | probe jlink 1366:1015: J-Link  000801234567  /dev/ttyACM1 | probe cmsis-dap 1366:1008: J-Link  000801234568 | probe cmsis-dap 0d28:0204: NXP FRDM-K64F (MK64FN1M0VLL12)  0240000034544e45  /dev/ttyACM6 | probe cmsis-dap 2e8a:000c: Raspberry Pi Debug Probe  E6633861A3978538  /dev/ttyACM2 | probe stlink 0483:3748: ST-LINK V2  55FF6B064977565252381487 | probe stlink 0483:374e: ST-LINK V3E  004D00283133510F37363734  /dev/ttyACM0 | boot rp-boot 2e8a:0003: RP2040 boot ROM | boot dfu 0483:df11: STM32 DFU boot ROM  205F34915741 | serial ch340 1a86:7523: CH340 serial bridge (USB Serial)  /dev/ttyUSB3 | serial cp210x 10c4:ea60: CP210x serial bridge (CP2102N USB to UART Bridge Controller)  0001  /dev/ttyUSB2 | serial pico-serial 2e8a:000a: Pico SDK USB serial (RP2040) (Pico)  A58565170D696C53  /dev/ttyACM7",
    )
    t.check(
        "the box lists them, in that order (those it has room for)",
        run(t, P, "command:Choose the probe;probewait;finddump"),
        "pick [] 14 : >Black Magic Probe  7BB180B4  /dev/ttyACM5  gdb /dev/ttyACM4 Digilent FT2232 (FPGA)  210183A8F2C1  /dev/ttyUSB1 Espressif USB-Serial/JTAG  F4:12:FA:00:00:01  /dev/ttyACM3 J-Link  000801234567  /dev/ttyACM1 J-Link  000801234568 NXP FRDM-K64F (MK64FN1M0VLL12)  0240000034544e45  /dev/ttyACM6",
    )
    t.check("nothing else there: the other devices (never a hub), with their ids", run(t, P, "command:Choose the probe;probedump", usb=t.path("others")), "other usb 046d:c52b: USB Receiver  046d:c52b")
    t.check("nothing plugged in: said", run(t, P, "command:Choose the probe;probewait", usb=t.path("empty")), "blit: No USB devices are plugged in")


def test_names_with_spaces_about_them(t):
    # A device names itself as it likes: spaces before its name, or nothing
    # but blanks (a tab last: Linux's reader takes spaces off the end alone).
    setup(t)
    P, U, V = t.path("proj"), t.path("spaced"), t.path("spacedserial")
    os.makedirs(P)
    dev(t, U, "1-1", "0781", "5591", "00", "Maker", "  Stick 3.2", "A1")
    dev(t, U, "1-2", "0781", "5592", "00", " Maker", "  \t", "A2")
    dev(t, U, "1-3", "0781", "5593", "00", " \t", " \t", "A3")
    t.check(
        "the spaces off, a blank product named by its maker, and one with neither as a USB device",
        run(t, P, "command:Choose the probe;probedump", usb=U),
        "other usb 0781:5592: Maker  A2  0781:5592 | other usb 0781:5591: Stick 3.2  A1  0781:5591 | other usb 0781:5593: USB device  A3  0781:5593",
    )
    dev(t, V, "1-1", "1a86", "7523", "ff", "", " USB Serial", "")
    iface(t, V, "1-1:1.0", "00", "", "ttyUSB0")
    dev(t, V, "1-2", "1a86", "7523", "ff", "", " \t", "")
    iface(t, V, "1-2:1.0", "00", "", "ttyUSB1")
    dev(t, V, "1-3", "0781", "5594", "00", " Maker", " \t", "")
    iface(t, V, "1-3:1.0", "00", "", "ttyUSB2")
    t.check(
        "and so a serial port's",
        run(t, P, "command:Choose the probe;probedump", usb=V),
        "serial ch340 1a86:7523: CH340 serial bridge  /dev/ttyUSB1 | serial ch340 1a86:7523: CH340 serial bridge (USB Serial)  /dev/ttyUSB0 | serial serial 0781:5594: Maker  /dev/ttyUSB2",
    )


def test_the_board_written(t):
    # The board written: a folder with no run.json gets one, its board the
    # probe and port chosen.
    setup(t)
    P = t.path("proj")
    os.makedirs(P)
    t.check(
        "chosen: read back as the run configuration's board",
        run(t, P, "command:Choose the probe;probewait;text:V3E;key:Return;probewait;boarddump"),
        "proj: probe stlink 004D00283133510F37363734 0483:374e gdb= | port /dev/ttyACM0 baud 0 | chip  elf  svd  flash  debug ",
    )
    t.check(
        "the file made, as Edit the run configurations makes it, with the board",
        lines(P + "/.blit/run.json"),
        '{|  "configurations": [|    {|      "name": "proj",|      "program": "build/proj",|      "board": {|        "probe": {"kind": "stlink", "serial": "004D00283133510F37363734", "usb": "0483:374e"},|        "serial": {"port": "/dev/ttyACM0"}|      }|    }|  ]|}|',
    )


def test_the_built_program_written(t):
    # A folder that has built its firmware: the run configuration made for
    # the board runs that (not build/ and the folder's name); and Flash with
    # no board anywhere asks for the probe first.
    setup(t)
    P = t.path("fwdir")
    t.write("fwdir/build/h743fw.elf", "\x7fELF\x01\x01\x01" + "\x00" * 9 + "\x02\x00\x28\x00" + "\x00" * 60, 0o755)  # (an Arm executable's header)
    t.check("Flash with no board: the probe asked for", run(t, P, "command:Flash the board;probewait;finddump").split(" : ")[0], "pick [] 14")
    run(t, P, "command:Choose the probe;probewait;text:V3E;key:Return;probewait")
    t.check("the program the build made", '"program": "build/h743fw.elf"' in open(P + "/.blit/run.json").read(), True)


def test_a_run_json_of_the_users(t):
    # A run.json of the user's: the configuration the Run button runs gets the
    # board; its other members, the other configuration, the order and the
    # spacing stay as they were; a board's own members (chip, flash, the
    # port's baud) too.
    setup(t)
    R = rc(t)
    t.check(
        "the Run button's configuration's board: the probe with its GDB port, the console its UART port, the rest kept",
        run(t, R, "buildrun:fw;buildwait;command:Choose the probe;probewait;text:Black Magic;key:Return;probewait;boarddump"),
        "fw: probe blackmagic 7BB180B4 1d50:6018 gdb=/dev/ttyACM4 | port /dev/ttyACM5 baud 115200 | chip STM32F411CEUx elf  svd  flash probe-rs debug ",
    )
    t.check(
        "and the file otherwise as it was",
        lines(R + "/.blit/run.json"),
        '{ "configurations": [|    { "name": "app",   "program": "build/app" },|    {|        "name": "fw",|        "program": "build/fw.elf",|        "board": { "chip": "STM32F411CEUx", "probe": {"kind": "blackmagic", "serial": "7BB180B4", "usb": "1d50:6018", "gdb": "/dev/ttyACM4"}, "serial": { "baud": 115200, "port": "/dev/ttyACM5" }, "flash": "probe-rs" },|        "debug": { "adapter": "gdb" }|    }|  ]|}|',
    )
    t.check(
        "a serial bridge chosen: its port, and the probe gone (a port alone is no probe)",
        run(t, R, "buildrun:fw;buildwait;command:Choose the probe;probewait;text:CP210x;key:Return;probewait;boarddump"),
        "fw: probe    gdb= | port /dev/ttyUSB2 baud 115200 | chip STM32F411CEUx elf  svd  flash probe-rs debug ",
    )
    t.check(
        "(with its comma)",
        lines(R + "/.blit/run.json"),
        '{ "configurations": [|    { "name": "app",   "program": "build/app" },|    {|        "name": "fw",|        "program": "build/fw.elf",|        "board": { "chip": "STM32F411CEUx", "serial": { "baud": 115200, "port": "/dev/ttyUSB2" }, "flash": "probe-rs" },|        "debug": { "adapter": "gdb" }|    }|  ]|}|',
    )
    t.check("no configuration chosen in the Build tab: the first, the Run button's", run(t, R, "command:Choose the probe;probewait;text:000801234568;key:Return;probewait;runconfdump"), "app | debug: app in rc | profile: app in rc")
    with open(R + "/.blit/run.json") as f:
        second = f.read().split("\n")[1]
    t.check(
        "(its board made inline, as the configuration is written)",
        second,
        '    { "name": "app",   "program": "build/app", "board": {"probe": {"kind": "cmsis-dap", "serial": "000801234568", "usb": "1366:1008"}} },',
    )
    t.check(
        "a probe with no port of its own: the port written stays, and its baud",
        run(t, R, "buildrun:fw;buildwait;command:Choose the probe;probewait;text:RP2040;key:Return;probewait;boarddump"),
        "fw: probe rp-boot  2e8a:0003 gdb= | port /dev/ttyUSB2 baud 115200 | chip STM32F411CEUx elf  svd  flash probe-rs debug ",
    )


def test_a_pico_and_a_dfu_boot_rom(t):
    # A Pico: its SDK's USB serial port is the board itself, written with its
    # serial number (picotool's --ser), and flashed with picotool; so is its
    # boot ROM (BOOTSEL), which has no serial number of its own. An STM32's
    # DFU boot ROM: dfu-util.
    setup(t)
    Q = t.path("pico")
    os.makedirs(Q)
    t.check(
        "the Pico SDK's USB serial chosen: its probe and port, flashed with picotool",
        run(t, Q, "command:Choose the probe;probewait;text:Pico SDK;key:Return;probewait;boarddump;flashdump"),
        "pico: tool picotool | board  | cable  | interface  | target  | device  | address  | bitstream ",
    )
    with open(Q + "/.blit/run.json") as f:
        got = "".join(l + "|" for l in f.read().split("\n")[6:8])
    t.check("(the file: its serial number, and its port)", got, '        "probe": {"kind": "pico-serial", "serial": "A58565170D696C53", "usb": "2e8a:000a"},|        "serial": {"port": "/dev/ttyACM7"}|')
    t.check("its boot ROM chosen: picotool", run(t, Q, "command:Choose the probe;probewait;text:RP2040 boot;key:Return;probewait;flashdump"), "pico: tool picotool | board  | cable  | interface  | target  | device  | address  | bitstream ")
    t.check(
        "an STM32's DFU boot ROM chosen: dfu-util",
        run(t, Q, "command:Choose the probe;probewait;text:STM32 DFU;key:Return;probewait;boarddump;flashdump"),
        "pico: tool dfu-util | board  | cable  | interface  | target  | device  | address  | bitstream ",
    )
    # (A board whose probe is a DFU boot ROM, as the review's H743: F5 has no
    # debugger to go through, and says so, before and when it is pressed.)
    t.write("dfu/.blit/run.json", '{ "configurations": [ { "name": "h743fw", "program": "build/h743fw.elf", "board": { "chip": "STM32H743ZITx", "flash": { "tool": "dfu-util", "address": "0x08000000" }, '
            '"probe": { "kind": "dfu", "serial": "200364500000", "usb": "0483:df11" } } } ] }\n')
    D = t.path("dfu")
    why = "h743fw's probe (STM32 DFU boot ROM 200364500000) cannot debug: give its board a \"debug\" (openocd, probe-rs, jlink, qemu) in .blit/run.json, or choose an SWD probe"
    t.check("F5 on it: a boot ROM cannot debug, said, and nothing debugged as this machine's program", run(t, D, "buildsettle;command:Start or continue debugging;debugwait:idle;debugdump"), "idle error: " + why)
    got = run(t, D, "buildsettle;debugpanel;debugrows:Board:9").split(" | ▶ Start")[0]
    t.check("(said on the Debug tab before F5, on as many rows as it takes)", " ".join(got.split(" | ")),
            "Board STM32 DFU boot ROM 200364500000 F5 has no debugger through it: give the board a \"debug\" (openocd, probe-rs, jlink, qemu)")


def test_the_board_read(t):
    # The board read: every member, in either form; a flash tool it does not know said.
    setup(t)
    B = t.path("board")
    t.write(
        "board/.blit/run.json",
        '{"configurations": [{"name": "esp", "program": "build/app.elf", "board": {"chip": "esp32s3", "probe": "F4:12:FA:00:00:01", "serial": "/dev/cu.usbmodem1101", "elf": "build/app.elf", "svd": "esp32s3.svd", "flash": {"tool": "esptool"}, "debug": {"preset": "esp"}}}]}\n',
    )
    t.check(
        "a board in the short forms: probe and serial as strings, flash and debug as objects",
        run(t, B, "boarddump"),
        "esp: probe  F4:12:FA:00:00:01  gdb= | port /dev/cu.usbmodem1101 baud 0 | chip esp32s3 elf build/app.elf svd esp32s3.svd flash esptool debug esp",
    )

    def said(script):
        out = [l for l in t.once("workdir:%s;frame;%s" % (B, script), size="1000x700") if l.startswith("blit: ")]
        return out[-1] if out else ""

    t.write("board/.blit/run.json", '{"configurations": [{"name": "esp", "program": "build/app.elf", "board": {"flash": "isp"}}]}\n')
    t.check(
        "a flash tool it does not know: said",
        said("builddump"),
        'blit: .blit/run.json: esp\'s board.flash is one of "esptool", "openocd", "probe-rs", "jlink", "picotool", "uf2", "dfu-util", "pyocd", "stm32cubeprogrammer", "openfpgaloader", "vivado", "iceprog", "ecpprog", "icesprog", "tinyprog", "quartus", "pgrcmd", "xsdb", "west", "avrdude", "bossac", "teensy_loader_cli", "wlink", "wchisp", "mspdebug"',
    )
    t.write("board/.blit/run.json", '{"configurations": [{"name": "esp", "program": "build/app.elf", "board": "ttyACM0"}]}\n')
    t.check("a board that is not an object: said", said("builddump"), "blit: .blit/run.json: esp's board is an object")


def test_the_debug_tab_shows_the_board(t):
    # The Debug tab shows the board; Enter there chooses again.
    setup(t)
    R = rc(t)
    P = t.path("proj")
    os.makedirs(P)
    # (What the cases before had chosen: the RP2040's boot ROM for rc's fw,
    # the ST-LINK V3E for proj.)
    run(t, R, "buildrun:fw;buildwait;command:Choose the probe;probewait;text:RP2040;key:Return;probewait")
    run(t, P, "command:Choose the probe;probewait;text:V3E;key:Return;probewait")
    t.check("the Debug tab: the board's probe and port", run(t, R, "buildrun:fw;buildwait;boarddump;debugpanel;debugrows:Board:2"), "Board | RP2040 boot ROM")
    t.check(
        "Enter on it: the picker, and the one chosen shown",
        run(t, R, "buildrun:fw;buildwait;debugpanel;debugpick:board;probewait;text:Espressif;key:Return;probewait;boarddump;debugrows:Board:4"),
        "Board | Espressif USB-Serial/JTAG | F4:12:FA:00:00:01 | /dev/ttyACM3",
    )
    t.check("(the board chosen before: shown when the folder is opened again)", run(t, P, "boarddump;debugpanel;debugrows:Board:4"), "Board | ST-LINK V3E | 004D00283133510F37363734 | /dev/ttyACM0")
    os.remove(P + "/.blit/run.json")
    os.rmdir(P + "/.blit")
    t.check("(no run configuration: no board)", run(t, P, "boarddump;debugpanel;debugrows:Board:2"), "no Board")


def test_on_another_machine(t):
    # On another machine: the devices are its, listed by its agent (which sees
    # BLIT_USB_ROOT as blit does), each row saying where; the board written
    # into the run.json there.
    setup(t)
    T = t.path("there")
    os.makedirs(T + "/fw")
    t.check(
        "another machine's devices, from its agent, each row saying where",
        run(t, "ssh://box%s/fw" % T, "remotewait;command:Choose the probe;probewait;finddump"),
        "pick [] 14 : >Black Magic Probe  7BB180B4  /dev/ttyACM5  gdb /dev/ttyACM4  on box Digilent FT2232 (FPGA)  210183A8F2C1  /dev/ttyUSB1  on box Espressif USB-Serial/JTAG  F4:12:FA:00:00:01  /dev/ttyACM3  on box J-Link  000801234567  /dev/ttyACM1  on box J-Link  000801234568  on box NXP FRDM-K64F (MK64FN1M0VLL12)  0240000034544e45  /dev/ttyACM6  on box",
    )
    t.check(
        "chosen: written there, and read back",
        run(t, "ssh://box%s/fw" % T, "remotewait;command:Choose the probe;probewait;text:Digilent;key:Return;probewait;boarddump"),
        "fw: probe ftdi 210183A8F2C1 0403:6010 gdb= | port /dev/ttyUSB1 baud 0 | chip  elf  svd  flash  debug ",
    )
    t.check(
        "(the file there)",
        lines(T + "/fw/.blit/run.json"),
        '{|  "configurations": [|    {|      "name": "fw",|      "program": "build/fw",|      "board": {|        "probe": {"kind": "ftdi", "serial": "210183A8F2C1", "usb": "0403:6010"},|        "serial": {"port": "/dev/ttyUSB1"}|      }|    }|  ]|}|',
    )


ROW = re.compile(r"^(probe|fpga|boot|serial|other) [a-z0-9-]+ [0-9a-f]{4}:[0-9a-f]{4}: [^ ].*$")


def test_this_machines_own_devices(t):
    # This machine's own devices (whatever is plugged in: hubs, a keyboard, no
    # probe as a rule): each row of the right shape, and the agent's listing too.
    setup(t)
    out = t.once("workdir:%s;frame;command:Choose the probe;probedump" % t.dir, size="1000x700", env={"BLIT_USB_ROOT": None})
    bad = ["bad row: " + r for r in (out[-1] if out else "").split(" | ") if r != "none" and not ROW.match(r)]
    t.check("this machine's devices: rows of the right shape", "\n".join(bad) or "ok", "ok")
    agent = os.path.join(os.path.dirname(t.binary), "blit-agent")
    if os.access(agent, os.X_OK):
        env = dict(t.env)
        env.pop("BLIT_USB_ROOT", None)
        listing = subprocess.run([agent, "--usb"], env=env, stdout=subprocess.PIPE, text=True).stdout.split("\n")
        if listing and listing[-1] == "":
            listing.pop()
        ok = bool(listing) and listing[0] == "blit-usb 1"
        bad = []
        for l in listing[1:]:
            f = l.split("\t")
            if not ((f[0] == "d" and len(f) == 8 and re.match(r"^[0-9a-f]{4}$", f[1]) and re.match(r"^[0-9a-f]{4}$", f[2])) or (f[0] == "i" and len(f) == 2) or (f[0] == "p" and len(f) == 4 and f[2].startswith("/dev/"))):
                ok = False
                bad.append("bad line: " + l)
        t.check("this machine's agent's listing: of the right shape", "\n".join(bad) if not ok else "ok", "ok")


def test_permissions(t):
    # Linux's udev rules and groups: the probes plugged in, whether a rule
    # covers each, the serial ports, the groups, and what to run.
    import sys

    if not sys.platform.startswith("linux"):
        return t.skip("udev is Linux's")
    setup(t)
    os.makedirs(t.path("dev"))
    t.write("dev/ttyACM0", "")
    os.makedirs(t.path("rules"))
    env = {"BLIT_USB_DEV": t.path("dev"), "BLIT_UDEV_RULES": t.path("rules"), "BLIT_CACHE_DIR": t.path("cache")}
    out = t.once("workdir:%s;frame;command:Check the probe and serial port permissions;embdump:perms" % t.path("usb"), size="1000x700", env=env)
    got = out[-1].replace(t.dir, "~").split("|")
    t.check("the ST-LINK plugged in, no rule for it", [l for l in got if "0483:374e" in l], ["  STMicroelectronics (0483:374e, STLINK-V3); no udev rule gives it to you"])
    t.check("the serial port", [l for l in got if "ttyACM0" in l][0].split(" (group")[0], "  ttyACM0")
    t.check("the rules' commands", [l for l in got if l.startswith("  sudo cp") or l.startswith("  sudo udevadm")],
            ["  sudo cp ~/cache/60-blit-probes.rules /etc/udev/rules.d/", "  sudo udevadm control --reload-rules && sudo udevadm trigger"])
    with open(t.path("cache/60-blit-probes.rules")) as f:
        t.check("the rules written", 'ATTRS{idVendor}=="0483"' in f.read(), True)
    # A rule that covers ST's vendor: no commands for the rules.
    t.write("rules/49-stlink.rules", 'SUBSYSTEMS=="usb", ATTRS{idVendor}=="0483", MODE="0660", GROUP="plugdev"\n')
    out = t.once("workdir:%s;frame;command:Check the probe and serial port permissions;embdump:perms" % t.path("usb"), size="1000x700", env=env)
    got = out[-1].replace(t.dir, "~").split("|")
    t.check("a rule for it", [l for l in got if "0483:374e" in l], ["  STMicroelectronics (0483:374e, STLINK-V3)"])
    # All that is plugged in opens (a rule's uaccess gives it, not a group):
    # nothing to run, and no group to join. A hub of WCH's, whose number its
    # serial adapters' maker has, is neither.
    M = t.path("mine")
    dev(t, M, "1-1", "0483", "374e", "00", "STMicroelectronics", "STLINK-V3", "004D00283133510F37363734")
    dev(t, M, "1-9", "1a86", "8091", "09", "wch.cn", "USB HUB", "")
    got = t.once("workdir:%s;frame;command:Check the probe and serial port permissions;embdump:perms" % M, size="1000x700", env=dict(env, BLIT_USB_ROOT=M))[-1].split("|")
    t.check("a hub is no probe", [l for l in got if l.startswith("  ")][0], "  STMicroelectronics (0483:374e, STLINK-V3)")
    t.check("a hub is no probe, nor listed", "1a86" in "".join(got[:got.index("What to run")]), False)
    t.check("all of it opens: nothing to run, no group to join", got[got.index("What to run") + 1], "  nothing: what is plugged in is yours to open")

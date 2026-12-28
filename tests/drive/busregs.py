"""A design's registers from both sides of its bus (appbusregs.cpp), on two
timers of tests/busregs (timer.rdl, its RTL behind AXI4-Lite and Wishbone,
the firmware's headers, and waves Icarus Verilog made of them): each
access in the waves said by the register and fields it touches; from a C
macro to the flip-flops and the map's line, and back to the firmware; and
the registers read and written with no CPU, through each kind of bridge,
stand-ins here: Vivado's session with a JTAG to AXI Master, LiteX's server
(Etherbone over TCP), and commands of the project's own.
"""

import json
import os
import re
import shutil
import socket
import struct
import threading

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
MAPS = [{"file": "timer.rdl", "name": "timer0", "base": "0x40000000"}, {"file": "timer.rdl", "name": "timer1", "base": "0x40001000"}]


def project(t, bridge=None, maps=MAPS):
    t.init(INIT)
    p = t.path("soc")
    shutil.rmtree(p, ignore_errors=True)
    shutil.copytree(os.path.join(t.here, "busregs"), p)
    os.remove(p + "/csr.json")
    t.write("soc/files.f", "rtl/timer.sv\nrtl/timer_axil.sv\nrtl/timer_wb.sv\n")
    if maps or bridge:
        t.write("soc/.blit/registers.json", json.dumps({"maps": maps, "bridge": bridge or {}}))
    return p


def run(t, script, *files, **kw):
    size = kw.pop("size", "1400x900")
    # (Not what a language server counts, there or not.)
    return [re.sub(r"× \d+ ▲ \d+ ", "", l.replace(t.dir, "@")) for l in t.once(script, *files, size=size, **kw) if not l.startswith("[")]


def test_waves(t):
    p = project(t)
    decode = ("workdir:%s;frame;wavewait;command:Waves: decode a protocol…;busregswait;findwait;text:%s;findwait;key:Return;settle;"
              "%skey:Return;settle;busregswait;settle;frame;")

    def dump(name):  # one of its own for each run: what a dump shows is kept
        dump.at += 1
        return shutil.copy("%s/waves/%s.vcd" % (p, name), "%s/waves/%s%d.vcd" % (p, name, dump.at))
    dump.at = 0

    def down(script, name):  # the keys to the first decoded row
        rows = [l for l in run(t, script + "wavedump", dump(name), size="1600x900") if l[:1] in " >"]
        return "key:j;" * next(i for i, l in enumerate(rows) if "decoded." in l)

    axi = decode % (p, "AXI4 /", "")
    axi += down(axi, "axil")
    decoded = lambda lines: [l.strip().lstrip(">") for l in lines if "decoded." in l]
    lines = decoded(run(t, axi + "key:n;wavedump;key:n;key:n;wavedump", dump("axil"), size="1600x900"))
    t.check("AXI: a write by its register", lines[:1], ["decoded.axi:tb_axil.write = W timer0.load = 0x00000006"])
    t.check("its fields", lines[2:3], ["decoded.axi:tb_axil.write = W timer0.ctrl = 0x00000013  mode=1  irq_en=1  en=1"])
    # Zoomed until a box holds the register, and not the value too: something written in it.
    shut = "key:Return;key:j;" * 6
    at = "key:k;key:j;key:n;%swavewait;settle;frame;wavewait;wavedump:at:6,35000,40,0,%d"
    pixels = lambda zoom: set(J([l for l in run(t, decode % (p, "AXI4 /", "") + shut + at % (zoom, 180 if zoom else 20), dump("axil"), size="2600x640") if l.startswith("at ")]).split(" | ")[1:])
    t.check("a box too narrow for all of it: its first words", len(pixels("key:+;key:+;")) > 5, True)
    t.check("one too narrow for those: none", len(pixels("")), 1)
    place = "busregswait;settle;frame;statusdump;toastdump"
    lines = run(t, axi + "key:n;key:n;key:n;key:g;key:d;" + place, dump("axil"), cwd=p)
    t.check("gd on it: the register in the RTL", "rtl/timer.sv | Ln 12, Col 18 " in J(lines), True)
    lines = run(t, axi + "key:n;key:g;key:shift+d;" + place, dump("axil"), cwd=p)
    t.check("gD on it: the firmware that uses it", "fw/main.c | Ln 4, " in J(lines), True)
    lines = run(t, axi + "key:g;key:d;" + place, dump("axil"), cwd=p)
    t.check("between two: said", "No register at the cursor" in J(lines), True)
    # The maps changed: the rows said by them again.
    said = json.dumps({"maps": [{"file": "timer.rdl", "name": "clock", "base": "0x40000000"}]})
    change = "lua:local f = io.open('%s/.blit/registers.json', 'w') f:write([[%s]]) f:close();leader:hub;busregswait;settle;key:cmd+shift+[;settle;frame;wavewait;settle;frame;wavedump" % (p, said)
    lines = decoded(run(t, axi + "key:n;" + change, dump("axil"), size="1600x900"))
    t.check("a map given another name", lines[:1], ["decoded.axi:tb_axil.write = W clock.load = 0x00000006"])
    # Wishbone, a peripheral's own port: its addresses are offsets, and count words.
    p = project(t)
    wb = decode % (p, "Wishbone", "key:cmd+A;text:wb prefix=tb_wb.dut.wb_ clk=tb_wb.clk regs=timer1;")
    lines = decoded(run(t, wb + down(wb, "wb") + "key:n;wavedump", dump("wb"), size="1600x900"))
    t.check("Wishbone: by the peripheral whose port it is", lines[:1], ["decoded.wb:wb.write = W timer1.load = 0x00000004"])


def test_jumps(t):
    p = project(t)
    m, h, rtl, rdl = p + "/fw/main.c", p + "/fw/timer_regs.h", p + "/rtl/timer.sv", p + "/timer.rdl"

    def go(f, text, keys):
        return J(run(t, "workdir:%s;frame;vim:/%s<CR>;leader:%s;busregswait;settle;frame;statusdump;qfdump;toastdump" % (p, text, keys), f, cwd=p))

    for what, got, want in (
        ("a macro of a register: a field's own flip-flop", go(m, "TIMER0_STATUS", "huH"), "rtl/timer.sv | Ln 15, Col 18 "),
        ("a macro of an offset: its register", go(m, "TIMER_LOAD_OFFSET", "huH"), "rtl/timer.sv | Ln 13, Col 18 "),
        ("its #define", go(h, "TIMER0_STATUS", "huH"), "rtl/timer.sv | Ln 15, Col 18 "),
        ("all that uses one: the uses, then the #defines", go(m, "TIMER0_CTRL", "huu"), "quickfix [timer0.ctrl in the firmware] 6 at 0 : main.c:5 main.c:14 timer_regs.h:8 "),
        ("from the RTL: the one line that uses it", go(rtl, "status_expired_q", "huu"), "fw/main.c | Ln 9, Col 5 "),
        ("from the RTL to the map", go(rtl, "ctrl_q", "huH"), "timer.rdl | Ln 18, "),
        ("from the map, anywhere in its description, to the firmware", go(rdl, "What has happened", "huu"), "fw/main.c | Ln 9, Col 5 "),
        ("from the map to the RTL", go(rdl, "What has happened", "huH"), "rtl/timer.sv | Ln 15, Col 18 "),
        ("a signal named for none: said", go(rtl, "mask", "huu"), "No register of the project's maps is named as mask is"),
        ("no register at the cursor: said", go(m, "main", "huH"), "The cursor is on no register of the project's maps"),
    ):
        t.check(what, want if want in got else got, want)
    os.remove(rdl)
    t.write("soc/.blit/registers.json", "{}")
    got = go(m, "TIMER0_STATUS", "huH")
    t.check("no map: said", "No register map in the project" in got, True)
    # LiteX's: its generated accessors, its one flat module, its csr.json.
    p = t.path("lx")
    t.write("lx/csr.json", open(os.path.join(t.here, "busregs", "csr.json")).read())
    t.write("lx/soc.v", "module soc(input wire sys_clk);\nreg main_timer0_en_storage = 1'd0;\nreg [7:0] leds_out_storage;\nendmodule\n")
    t.write("lx/main.c", "int main(void) {\n    timer0_en_write(1);\n    return 0;\n}\n")
    got = go(p + "/main.c", "timer0_en_write", "huH")
    t.check("LiteX's accessor", "soc.v | Ln 2, Col 5 " in got or got, True)
    got = go(p + "/soc.v", "main_timer0_en_storage", "huu")
    t.check("and back", "main.c | Ln 2, Col 5 " in got or got, True)


def J(lines):
    return " ;; ".join(lines)


class Timers:
    """The two timers behind a bridge: words of 32 bits at 0x4000_0000 and
    0x4000_1000 (none at the first's 0x8 while `hole`), status cleared by a
    1; what was asked of them, in order."""

    def __init__(self, hole=False):
        self.mem = {0x40000000: 0x13, 0x40000004: 1000, 0x40000008: 42, 0x4000000C: 1, 0x40001000: 0, 0x40001004: 0, 0x40001008: 0, 0x4000100C: 0}
        self.log = []

    def read(self, a):
        self.log.append("r %x" % a)
        return self.mem.get(a, 0xFFFFFFFF)

    def write(self, a, v):
        self.log.append("w %x=%x" % (a, v))
        self.mem[a] = self.mem[a] & ~v if a & 0xC == 0xC else v


class LitexServer(threading.Thread):
    """litex_server as its clients see it: it says which link it has, then
    Etherbone: a record's writes made, its reads answered by a record of
    writes. (litex/tools/remote/etherbone.py has the packets.)"""

    def __init__(self, timers):
        super().__init__(daemon=True)
        self.timers = timers
        self.sock = socket.create_server(("127.0.0.1", 0))
        self.port = self.sock.getsockname()[1]
        self.start()

    def run(self):
        while True:
            try:
                c, _ = self.sock.accept()
            except OSError:
                return
            with c:
                c.sendall(b"CommUART:localhost:1234")
                f = c.makefile("rb")
                while True:
                    head = f.read(12)
                    if len(head) < 12:
                        break
                    if head[:4] != b"\x4e\x6f\x10\x44" or head[9] != 0x0F:
                        self.timers.log.append("not Etherbone: " + head.hex())
                        break
                    writes, reads = head[10], head[11]
                    if writes:
                        base, *values = struct.unpack(">%dI" % (1 + writes), f.read(4 + 4 * writes))
                        for i, v in enumerate(values):
                            self.timers.write(base + 4 * i, v)
                    if reads:
                        _, *at = struct.unpack(">%dI" % (1 + reads), f.read(4 + 4 * reads))
                        c.sendall(b"\x4e\x6f\x10\x44\0\0\0\0\0\x0f" + bytes([reads, 0]) + struct.pack(">%dI" % (1 + reads), 0, *[self.timers.read(a) for a in at]))


def tab(lines):
    """The tab as busregsdump last said it: its lines."""
    got = [l for l in lines if l.startswith("Registers over the bus")]
    return got[-1].split(" | ") if got else lines


def row(lines, name):
    return next((re.sub(r"\s+", " ", l).strip() for l in tab(lines) if l.strip().startswith(name + " ")), "")


OPEN = "workdir:%s;frame;leader:hub;busregswait;settle;frame;"


def test_litex_server(t):
    timers = Timers()
    server = LitexServer(timers)
    p = project(t, {"kind": "litex", "port": server.port})
    lines = run(t, OPEN % p + "vim:/ctrl<CR>;key:r;busregswait;frame;busregsdump", p + "/fw/main.c", cwd=p)
    t.check("the peripheral read", timers.log, ["r 40000000", "r 40000004", "r 40000008", "r 4000000c"])
    t.check("a register", row(lines, "ctrl"), "ctrl 0x40000000 RW 0x00000013 (reset 0x00000000)")
    t.check("its fields", [row(lines, "en"), row(lines, "irq_en"), row(lines, "mode")], ["en [0] RW 1 (reset 0)", "irq_en [1] RW 1 (reset 0)", "mode [5:4] RW 1 (reset 0)"])
    t.check("a read-only one", row(lines, "value"), "value 0x40000008 RO 0x0000002a (reset 0x00000000)")
    t.check("the bridge, and what it did", [re.sub(r"\d+$", "N", tab(lines)[0]), tab(lines)[3]], ["Registers over the bus · LiteX at localhost:N", "Read 4 registers"])
    # A field written: its register read, changed, written, read again.
    timers.log.clear()
    lines = run(t, OPEN % p + "vim:/ctrl<CR>;key:Return;busregswait;frame;vim:/irq_en<CR>;key:Return;text:0;key:Return;busregswait;frame;busregsdump", p + "/fw/main.c", cwd=p)
    t.check("a field written, the others as they were", timers.log, ["r 40000000", "r 40000000", "w 40000000=11", "r 40000000"])
    t.check("said", [tab(lines)[3], row(lines, "irq_en")], ["Wrote timer0.ctrl.irq_en", "irq_en [1] RW 0"])
    lines = run(t, OPEN % p + "vim:/load<CR>;key:w;text:0x1_0000_0000;key:Return;busregswait;toastdump", p + "/fw/main.c", cwd=p)
    t.check("a value too large: said, not written", "0x1_0000_0000 does not fit in 32 bits" in J(lines), True)
    lines = run(t, OPEN % p + "vim:/value<CR>;key:w;busregswait;frame;toastdump", p + "/fw/main.c", cwd=p)
    t.check("a read-only one is not", "read only" in J(lines).lower() or lines, True)
    # From the tab to either side.
    lines = run(t, OPEN % p + "vim:/status<CR>;key:o;busregswait;settle;frame;statusdump", p + "/fw/main.c", cwd=p)
    t.check("o: the hardware", "rtl/timer.sv | Ln 15, " in J(lines), True)
    lines = run(t, OPEN % p + "vim:/status<CR>;key:u;busregswait;settle;frame;statusdump", p + "/fw/main.c", cwd=p)
    t.check("u: the firmware", "fw/main.c | Ln 9, " in J(lines), True)
    server.sock.close()
    # No server: said, and s starts the project's.
    free = socket.create_server(("127.0.0.1", 0))
    port = free.getsockname()[1]
    free.close()
    p = project(t, {"kind": "litex", "port": port, "server": "echo served > served.txt"})
    lines = run(t, OPEN % p + "vim:/ctrl<CR>;key:Return;busregswait;frame;busregsdump;key:s;filewait:%s/served.txt|served" % p, p + "/fw/main.c", cwd=p)
    t.check("no server: said", re.sub(r"\(.*?\)", "(..)", tab(lines)[3]), "No server at localhost:%d (..): s starts it" % port)
    t.check("s starts it", os.path.exists(p + "/served.txt"), True)


# Vivado's shell as a JTAG to AXI Master needs it (hdl.py's FAKE_VIVADO has
# the ILA's side): transactions made, run and answered, each written to
# $AXI_LOG; the timers' registers at 0x4000_0000 and 0x4000_1000, a decode
# error elsewhere.
FAKE_VIVADO = r"""#!/usr/bin/env tclsh
array set ::mem {40000000 00000013 40000004 000003e8 40000008 0000002a 4000000c 00000001 40001000 00000000 40001004 00000000 4000100c 00000000}
array set ::prop {PART,xc7a35t_0 xc7a35t PROBES.FILE,xc7a35t_0 {}}
proc note {s} { set f [open $::env(AXI_LOG) a]; puts $f $s; close $f }
proc open_hw_manager {} {}
proc current_hw_server {} { if {![info exists ::server]} { return "" }; return localhost:3121 }
proc connect_hw_server {args} { set ::server 1; note connect }
proc current_hw_target {} { if {![info exists ::target]} { return "" }; return $::target }
proc get_hw_targets {args} { return localhost:3121/xilinx_tcf/Digilent/210183A8F2C1A }
proc open_hw_target {t} { set ::target $t }
proc get_hw_devices {args} { return xc7a35t_0 }
proc current_hw_device {args} { return xc7a35t_0 }
proc refresh_hw_device {args} {}
proc get_hw_ilas {args} {}
proc get_hw_vios {args} {}
proc get_hw_axis {args} { return hw_axi_1 }
proc reset_hw_axi {args} {}
proc get_property {name obj} { if {![info exists ::prop($name,$obj)]} { error "no property $name on $obj" }; return $::prop($name,$obj) }
proc set_property {name value obj} { set ::prop($name,$obj) $value }
proc create_hw_axi_txn {args} {
    set ::txn [lrange $args 3 end]
    if {[lindex $args 0] ne "-force" || [lindex $args 2] ne "hw_axi_1"} { error "create_hw_axi_txn $args" }
    set ::prop(DATA,blit_txn) [if {[dict exists $::txn -data]} {dict get $::txn -data} else {string repeat 0 8}]
}
proc get_hw_axi_txns {args} { return blit_txn }
proc delete_hw_axi_txn {args} {}
proc run_hw_axi {t} {
    set a [string tolower [dict get $::txn -address]]
    set k [dict get $::txn -type]
    set r [expr {$k eq "read" ? "STATUS.RRESP" : "STATUS.BRESP"}]
    if {$k eq "write"} { note "$k $a $::prop(DATA,blit_txn)" } else { note "$k $a" }
    set ::prop($r,hw_axi_1) OKAY
    if {![info exists ::mem($a)]} { set ::prop($r,hw_axi_1) DECERR; return }
    if {$k eq "read"} { set ::prop(DATA,blit_txn) $::mem($a) } elseif {[string index $a end] eq "c"} {
        set ::mem($a) [format %08x [expr {"0x$::mem($a)" & ~"0x$::prop(DATA,blit_txn)"}]]
    } else { set ::mem($a) $::prop(DATA,blit_txn) }
    puts "INFO: \[Labtoolstcl 44-481\] $k DATA is: $::prop(DATA,blit_txn)"
}
fconfigure stdout -buffering line
set buf ""
while {[gets stdin line] >= 0} {
    append buf $line "\n"
    if {[info complete $buf]} { set cmd $buf; set buf ""; uplevel #0 $cmd }
}
"""


def test_vivado(t):
    if not shutil.which("tclsh"):
        return t.skip("tclsh is not installed here")
    p = project(t, {"kind": "vivado"})
    t.write("bin/vivado", FAKE_VIVADO, 0o755)
    log = t.path("axi.log")
    env = {"PATH": t.path("bin") + ":" + os.environ["PATH"], "AXI_LOG": log}
    lines = run(t, OPEN % p + "vim:/ctrl<CR>;key:r;busregswait;frame;vim:/expired<CR>;key:w;text:1;key:Return;busregswait;frame;busregsdump;tabsdump", p + "/fw/main.c", cwd=p, env=env)
    with open(log) as f:
        t.check("connected once; a field that a 1 clears", f.read().split("\n")[:-1],
                ["connect", "read 40000000", "read 40000004", "read 40000008", "read 4000000c", "read 4000000c", "write 4000000c 00000001", "read 4000000c"])
    t.check("what it holds", [tab(lines)[3], row(lines, "ctrl"), row(lines, "expired")], ["Wrote timer0.status.expired", "ctrl 0x40000000 RW 0x00000013 (reset 0x00000000)", "expired [0] W1C 0"])
    lines = run(t, OPEN % p + "vim:G;vim:/timer1<CR>;key:r;busregswait;frame;busregsdump", p + "/fw/main.c", cwd=p, env=env)
    t.check("one the bus refuses: said on its line, the others read", [tab(lines)[3]] + [l.split("RO")[-1].strip() for l in tab(lines) if "0x40001008" in l], ["1 of 4 not read", "the bus answered DECERR  (reset 0x00000000)"])


def test_commands(t):
    p = project(t)
    t.write("soc/bus.sh", '#!/bin/sh\nf="mem-$2"\necho "$@" >> bus.log\nif [ "$1" = peek ]; then echo "$2: $(cat "$f" 2>/dev/null || echo 0x00000000)"; else echo "$3" > "$f"; fi\n', 0o755)
    bridge = "key:b;findwait;text:Another;findwait;key:Return;findwait;text:./bus.sh peek {addr};key:Return;findwait;text:./bus.sh poke {addr} {value};key:Return;busregswait;settle;frame;"
    lines = run(t, OPEN % p + "vim:/load<CR>;key:Return;busregswait;frame;busregsdump;" + bridge + "vim:/load<CR>;key:w;text:0x20;key:Return;busregswait;frame;busregsdump", p + "/fw/main.c", cwd=p)
    first = [l for l in lines if l.startswith("Registers over the bus")][0]
    t.check("no bridge: said", "No bridge to the bus is chosen: b chooses one" in first, True)
    t.check("written, and read back", row(lines, "load"), "load 0x40000004 RW 0x00000020 (reset 0x00000000)")
    with open(p + "/bus.log") as f:
        t.check("by the project's commands", f.read(), "poke 0x40000004 0x00000020\npeek 0x40000004\n")
    with open(p + "/.blit/registers.json") as f:
        kept = json.load(f)
    t.check("kept, the maps as they were", [kept["bridge"]["kind"], kept["maps"]], ["command", MAPS])
    # A script writes only once hardware is armed for it, and one that fails says so.
    t.write("soc/bus.sh", "#!/bin/sh\necho no cable; exit 1\n", 0o755)
    lines = run(t, OPEN % p + "vim:/load<CR>;key:Return;busregswait;frame;busregsdump", p + "/fw/main.c", cwd=p)
    t.check("a command that fails: said", tab(lines)[3], "./bus.sh peek 0x40000004 failed: no cable")


def test_maps_file(t):
    # "Edit the register maps and the bus bridge": made with the maps there
    # are. The component Vivado writes beside an ILA has none, and is no map.
    p = project(t, maps=None)
    t.write("soc/ip/ila_0/ila_0.xml", '<?xml version="1.0" encoding="UTF-8"?>\n<spirit:component xmlns:spirit="http://www.spiritconsortium.org/XMLSchema/SPIRIT/1685-2009">\n  <spirit:name>ila_0</spirit:name>\n</spirit:component>\n')
    lines = run(t, "workdir:%s;frame;leader:huM;busregswait;settle;frame;statusdump" % p, p + "/fw/main.c", cwd=p)
    t.check("opened", ".blit/registers.json | " in J(lines), True)
    with open(p + "/.blit/registers.json") as f:
        t.check("with the maps found", json.load(f)["maps"], [{"file": "timer.rdl", "base": "0x00000000"}])

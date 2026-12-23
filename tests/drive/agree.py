"""The register maps, the RTL and the firmware held against each other
(appregagree.cpp), on the PWM channel of tests/regagree, which agree until an
error is planted: found as a source is opened and as one is saved, in
Problems with the map's line under it, and gone once it is mended; the
report by the command and by its keys, kept up while it is open; what is
not checked, said; VHDL; a file list and its defines; a chip vendor's SVD,
which only the command looks at; and a project on another machine.
"""

import json
import os
import shutil

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
MAP = {"maps": [{"file": "pwm.rdl", "name": "pwm", "base": "0x40002000"}]}


def project(t, name="soc", rtl="pwm.v", config=MAP, init=INIT):
    t.init(init)
    p = t.path(name)
    shutil.rmtree(p, ignore_errors=True)
    shutil.copytree(os.path.join(t.here, "regagree"), p)
    shutil.rmtree(p + "/gen")
    for f in os.listdir(p + "/rtl"):
        if f != rtl:
            os.remove(p + "/rtl/" + f)
    if config:
        t.write(name + "/.blit/registers.json", json.dumps(config))
    return p


def plant(p, file, was, now):
    with open(os.path.join(p, file)) as f:
        s = f.read()
    assert was in s, was
    with open(os.path.join(p, file), "w") as f:
        f.write(s.replace(was, now, 1))


def run(t, p, script, file, **kw):
    lines = t.once("workdir:%s;settle;busregswait;settle;%s" % (p, script), file, size="1500x900", **kw)
    return [l.replace(t.dir, "@") for l in lines if not l.startswith("[")]


def problems(lines):  # each scandump's, its first line apart; not a linter's of its own, where there is one
    out, ours = [], False
    for l in lines:
        if l.startswith("problems: "):
            out.append([])
        elif out and l.startswith(("W ", "E ", "  note ")):
            if not l.startswith("  "):
                ours = "[registers]" in l
            if ours:
                out[-1].append(l.strip())
    return out


def test_opened_and_saved(t):
    p = project(t)
    v = p + "/rtl/pwm.v"
    t.check("all agree: nothing said", problems(run(t, p, "scandump", v)), [[]])
    plant(p, "rtl/pwm.v", "period_reg  <= 16'd1000;", "period_reg  <= 16'd100;")
    plant(p, "fw/pwm.h", "PWM_DUTY_OFFSET     0x08", "PWM_DUTY_OFFSET     0x0c")
    plant(p, "fw/main.c", "PWM->DUTY = duty", "PWM->COUNT = duty")
    found = [
        "W rtl/pwm.v:96:13 [registers] pwm.period.cycles resets to 0x64 in period_reg; the map gives it 0x3e8", "note pwm.rdl:18:1 pwm.period in the register map",
        "W fw/main.c:8:5 [registers] this writes pwm.count, which the map has read-only", "note pwm.rdl:28:1 pwm.count in the register map",
        "W fw/pwm.h:9:9 [registers] PWM_DUTY_OFFSET is 0xc; the map has pwm.duty at offset 0x8", "note pwm.rdl:23:1 pwm.duty in the register map",
    ]
    t.check("the RTL's, the firmware's, each with the map's line", problems(run(t, p, "scandump", v)), [found])
    # Mended in the editor: looked at again as it is saved.
    mend = "vim:96G0f'llcw1000<Esc>;frame;%ssave;settle;busregswait;settle;scandump"
    t.check("typed, not saved: as it was; saved: gone", problems(run(t, p, mend % "scandump;", v)), [found, found[2:]])
    # The map changed instead, its own file saved: the RTL that was right is not now.
    lines = run(t, p, "open:%s/pwm.rdl;settle;vim:17G0f'llcw1001<Esc>;save;settle;busregswait;settle;scandump" % p, v)
    t.check("the map saved", [l for l in problems(lines)[-1] if "period" in l][:1], ["W rtl/pwm.v:96:13 [registers] pwm.period.cycles resets to 0x3e8 in period_reg; the map gives it 0x3e9"])
    lines = run(t, project(t, "off", init=INIT + "blit.opt.hdl.checks = false\n"), "scandump", t.path("off/rtl/pwm.v"))
    t.check("with hdl.checks off: nothing", problems(lines), [[]])


def test_report(t):
    p = project(t)
    plant(p, "rtl/pwm.v", "4'h1:\n", "4'h9:\n")
    lines = run(t, p, "leader:huA;busregswait;settle;frame;mddump;statusdump", p + "/fw/main.c")
    said = "\n".join(lines)
    t.check("said in a line", "blit: RTL: 1 differs, 8 agree, 0 not checked; Firmware: 0 differ, 9 agree, 0 not checked" in lines, True)
    t.check("the report", "pwm.period, address: " in " ".join(said.split()), True)
    # Kept up while its tab is open.
    lines = run(t, p, "command:Check the registers against the RTL and the firmware;busregswait;settle;open:%s/fw/pwm.h;settle;"
                "vim:9G0f0C0x44<Esc>;save;settle;busregswait;settle;frame;key:cmd+shift+[;settle;frame;frame;docdump:24" % p, p + "/fw/main.c")
    t.check("another error, saved: in the report", any("PWM\\_DUTY\\_OFFSET is 0x44" in l for l in lines), True)


def test_unchecked(t):
    p = project(t)
    t.write("soc/rtl/pwm.v", "module pwm(input wire clk, input wire we, input wire [5:0] addr, input wire [31:0] wdata, output wire [31:0] rdata);\n"
            "  vendor_regs u_regs(.clk(clk), .we(we), .a(addr), .d(wdata), .q(rdata));\nendmodule\n")
    lines = run(t, p, "scandump;leader:huA;busregswait;settle;frame;mddump", p + "/rtl/pwm.v")
    t.check("nothing claimed of it", problems(lines), [[]])
    t.check("but said", "blit: RTL: 0 differ, 0 agree, 9 not checked; Firmware: 0 differ, 9 agree, 0 not checked" in lines, True)
    t.check("and why", "nothing in pwm is named for its registers" in " ".join(" ".join(lines).split()), True)
    os.remove(p + "/pwm.rdl")
    lines = run(t, p, "leader:huA;busregswait;settle", p + "/rtl/pwm.v")
    t.check("no map", any("No register map in the project" in l for l in lines), True)


def test_vhdl_and_lists(t):
    p = project(t, rtl="pwm.vhd")
    plant(p, "rtl/pwm.vhd", "irq_set or dat_i", "dat_i")
    got = problems(run(t, p, "scandump", p + "/rtl/pwm.vhd"))[0]
    t.check("VHDL", got[0].startswith("W rtl/pwm.vhd:90:") and "pwm.irq_set" in got[0], True)
    # A list's files alone, with its defines: another pwm beside them is not the design's.
    p = project(t)
    plant(p, "rtl/pwm.v", "duty_reg    <= 16'd500;", "duty_reg    <= `DUTY_RESET;")
    t.write("soc/old/pwm.v", "module pwm(input wire clk);\nendmodule\n")
    t.write("soc/files.f", "+define+DUTY_RESET=16'd400\nrtl/pwm.v\n")
    got = problems(run(t, p, "scandump", p + "/rtl/pwm.v"))[0]
    t.check("a list's define", [l for l in got if "reset" in l][:1], ["W rtl/pwm.v:97:13 [registers] pwm.duty.cycles resets to 0x190 in duty_reg; the map gives it 0x1f4"])


SVD = """<device><name>chip</name><peripherals><peripheral><name>PWM</name><baseAddress>0x40002000</baseAddress><registers>
<register><name>CTRL</name><addressOffset>0x0</addressOffset><size>32</size><access>read-write</access></register>
<register><name>DUTY</name><addressOffset>0x18</addressOffset><size>32</size><access>read-write</access></register>
</registers></peripheral></peripherals></device>
"""


def test_a_vendors_svd(t):
    p = project(t, config=None)
    os.remove(p + "/pwm.rdl")
    shutil.rmtree(p + "/rtl")
    t.write("soc/chip.svd", SVD)
    save = "open:%s/fw/pwm.h;settle;save;settle;busregswait;settle;scandump;" % p
    lines = run(t, p, save + "leader:huA;busregswait;settle;scandump", p + "/fw/main.c")
    got = problems(lines)
    t.check("nothing until asked", got[0], [])
    t.check("asked", [l for l in got[1] if "pwm.h" in l and "PWM_DUTY_OFFSET" in l], ["W fw/pwm.h:9:9 [registers] PWM_DUTY_OFFSET is 0x8; the map has PWM.DUTY at offset 0x18"])
    t.check("no RTL", any(l.startswith("blit: Firmware: ") for l in lines), True)
    t.write("soc/.blit/registers.json", json.dumps({"maps": [{"file": "chip.svd"}]}))
    got = problems(run(t, p, save, p + "/fw/main.c"))
    t.check("named in registers.json, it is the design's own", any("PWM_DUTY_OFFSET" in l for l in got[0]), True)


def test_another_machine(t):
    p = project(t, "far/soc")
    plant(p, "rtl/pwm.v", "period_reg  <= 16'd1000;", "period_reg  <= 16'd100;")
    t.write("home/.keep", "")
    env = {"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("home")}
    far = "ssh://box" + p
    lines = t.once("workdir:%s;remotewait;frame;settle;busregswait;scandump;leader:huA;busregswait;settle;busregswait;settle;scandump" % far, far + "/rtl/pwm.v", env=env, size="1500x900")
    got = problems([l.replace(t.dir, "@") for l in lines])
    t.check("nothing read until asked", got[0], [])
    t.check("asked", got[1], ["W rtl/pwm.v:96:13 [registers] pwm.period.cycles resets to 0x64 in period_reg; the map gives it 0x3e8", "note pwm.rdl:18:1 pwm.period in the register map"])

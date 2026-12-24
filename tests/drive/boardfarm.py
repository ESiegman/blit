"""The Board farm tab (src/app/appfarm.cpp): boards that several people share
listed, reserved, their power switched, their console opened, waited for in
line and written to, through stand-ins for Labgrid's client and Jumpstarter's
(tests/farm), which say what the real ones do and keep who has what.
"""

import json
import os
import re
import shutil
import sys

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
OPEN = "command:Show the board farm;settle;"


def farm(t, tools=("labgrid-client", "jmp"), init="", **places):
    shutil.rmtree(t.path("bin"), ignore_errors=True)
    for tool in tools:
        with open(os.path.join(t.here, "farm", tool)) as f:
            t.write("bin/" + tool, f.read(), 0o755)
    s = {"places": {"linux-gw": {"tags": "board=imx8"}, "nucleo-1": {"aliases": "left", "tags": "board=nucleo-h743zi", "comment": "on the left shelf"}, "nucleo-2": {"tags": "board=nucleo-h743zi", "who": "lab-pc/dana"}}}
    s.update(places)
    t.write("places.json", json.dumps(s))
    t.write("leases.json", json.dumps({"0193-bb": ["dana", "rpi4-02"]}))
    t.write("log", "")
    t.write("fw/fw.elf", "made up")
    t.init(INIT + init)
    # (Only the stand-ins: a real client installed here must not be asked.)
    py = os.path.dirname(sys.executable)
    t.env.update({"FARM": t.dir, "LG_HOSTNAME": "vm", "LG_USERNAME": "dev", "PATH": os.pathsep.join([t.path("bin"), py, "/usr/bin", "/bin"])})


def go(t, script):
    return t.once(OPEN + script, size="1400x900", cwd=t.path("fw"))


def tabs(out):
    return [l[5:] for l in out if l.startswith("emb: ")]


def asked(t, but=("places", "reservations", "get")):
    with open(t.path("log")) as f:
        lines = f.read().split("\n")
    return [l for l in lines if l and not any(w in l.split() for w in but)]


def said(out):
    return [l[6:] for l in out if l.startswith("blit: ")]


def row(tab, name):
    return re.sub(r" +", " ", next((l for l in tab.split("|") if l.strip().startswith(name)), "")).strip()


def test_the_boards_listed(t):
    farm(t)
    tab = tabs(go(t, "embdump:farm"))[0]
    t.check("a free one", row(tab, "linux-gw"), "linux-gw free board=imx8")
    t.check("somebody else's", row(tab, "nucleo-2"), "nucleo-2 lab-pc/dana has it board=nucleo-h743zi")
    t.check("its other name and what is said of it", row(tab, "nucleo-1"), "nucleo-1 (left) free board=nucleo-h743zi on the left shelf")
    t.check("a lease, until when", bool(re.match(r"rpi4-02 dana has it, until .* board=rpi4$", row(tab, "rpi4-02"))), True)


def test_reserved_used_and_released(t):
    farm(t, init='blit.opt.farm.coordinator = "lab.example:20408"\n')
    # (The cursor on the first board, linux-gw, then the one below it.)
    got = go(t, "key:Down;key:s;settle;embdump:farm;key:p;settle;key:s;settle;embdump:farm")
    a, b = tabs(got)
    t.check("mine", row(a, "nucleo-1"), "nucleo-1 (left) yours board=nucleo-h743zi on the left shelf")
    t.check("and free again", row(b, "nucleo-1"), "nucleo-1 (left) free board=nucleo-h743zi on the left shelf")
    t.check("what was asked", asked(t), ["labgrid-client -x lab.example:20408 -p nucleo-1 " + w for w in ("acquire", "power cycle", "release")])
    t.check("what was said", said(got), ["nucleo-1 is yours", "nucleo-1's power was off and is on again", "nucleo-1 is released"])


def test_not_without_reserving_it(t):
    farm(t)
    got = go(t, "key:p;settle;key:Down;key:Down;key:p;settle;key:c;settle")
    t.check("said", said(got), ["linux-gw is not reserved: s reserves it", "lab-pc/dana has nucleo-2: s waits in line for it", "lab-pc/dana has nucleo-2: s waits in line for it"])
    t.check("nothing asked of the farm", asked(t), [])


def test_waited_for_in_line(t):
    farm(t)
    got = go(t, "key:Down;key:Down;key:s;messagewait:nucleo-2 is yours;settle;embdump:farm")
    t.check("in a terminal tab, until it is mine", asked(t), ["labgrid-client reserve --shell name=nucleo-2", "labgrid-client wait GSWD3HVHAP", "labgrid-client -p nucleo-2 acquire"])
    t.check("mine", row(tabs(got)[-1], "nucleo-2"), "nucleo-2 yours board=nucleo-h743zi")


def test_a_console_and_firmware(t):
    farm(t, places={"nucleo-1": {"who": "vm/dev"}})
    # (What runs in a terminal tab is a run, which settle leaves be.)
    go(t, "key:c;buildwait;" + OPEN + "key:Return;frame;text:Write firmware;key:Return;key:cmd+a;text:%s;key:Return;buildwait" % t.path("fw/fw.elf"))
    t.check("both", asked(t), ["labgrid-client -p nucleo-1 console", "labgrid-client -p nucleo-1 bootstrap " + t.path("fw/fw.elf")])
    # (The palette's own commands: the one board that is mine.)
    t.write("log", "")
    t.once("command:Switch my farm board's power off and on;messagewait:is on again", size="1400x900", cwd=t.path("fw"))
    t.check("my board's power, from anywhere", asked(t), ["labgrid-client -p nucleo-1 power cycle"])


def test_a_script_only_once_armed(t):
    farm(t, places={"nucleo-1": {"who": "vm/dev"}})
    script = "lua:blit.run(\"Switch my farm board's power off and on\");settle;settle"
    t.once(script, size="1400x900", cwd=t.path("fw"))
    t.check("not by itself", asked(t), [])
    t.once("command:Arm hardware for scripts;settle;" + script, size="1400x900", cwd=t.path("fw"))
    t.check("armed, it does", asked(t), ["labgrid-client -p nucleo-1 power cycle"])


def test_jumpstarter(t):
    farm(t, tools=("jmp",), init="blit.opt.farm.lease_minutes = 45\n")
    got = go(t, "embdump:farm;key:s;settle;embdump:farm;key:p;settle;key:Return;frame;text:Write firmware;key:Return;settle;key:cmd+a;text:%s;key:Return;buildwait;%skey:s;settle" % (t.path("fw/fw.elf"), OPEN))
    a, b = tabs(got)
    t.check("the farm whose client is missing is named", "Labgrid: labgrid-client is not installed (pip install labgrid)" in a, True)
    t.check("mine", row(b, "imx8-01").startswith("imx8-01 yours, until "), True)
    t.check("what was asked", asked(t), ["jmp create lease --name imx8-01 --duration 45m -o name", "jmp shell --lease 0193-cc -- j power cycle", "jmp shell --lease 0193-cc -- j --help",
                                         "jmp shell --lease 0193-cc -- j storage flash " + t.path("fw/fw.elf"), "jmp delete leases 0193-cc"])


def test_what_goes_wrong(t):
    farm(t, away=True)
    tab = tabs(go(t, "embdump:farm"))[0]
    t.check("no coordinator, and the other farm all the same", ("Could not connect to coordinator" in tab, "imx8-01" in tab), (True, True))
    farm(t, pdu_broken=True, places={"nucleo-1": {"who": "vm/dev"}})
    t.check("a power switch that does not answer", said(go(t, "key:p;settle")), ["nucleo-1: labgrid-client: error: remote power switch pdu.example did not answer"])
    farm(t, tools=())
    tab = tabs(go(t, "embdump:farm"))[0]
    t.check("neither client", ("labgrid-client is not installed" in tab, "jmp is not installed" in tab), (True, True))

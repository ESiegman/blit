"""Where what the Run button runs takes place: the toolbar's one line of it
(what it does, to what, on which machine), which a file from elsewhere
leaves as it was and marks; the switch to where that file belongs, made only
when asked for; and a machine that is not connected, in whose place nothing
here is built or flashed. Every host is a stand-in (tests/fake-ssh.sh).
"""

import os
import re
import sys

from targets import CMAKE, HIP, STM, SV, XDC

HERE = "My Mac" if sys.platform == "darwin" else "This machine"
QUIET = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
RUN = "command:Run the chosen task"
SWITCH = "command:Switch to the open file's target"


def bar(b):
    """The toolbar's line, as its parts by name."""
    line = [l for l in b("frame;studiodump") if l.startswith("task: ")][-1]
    return dict(p.split(": ", 1) for p in line.split(" | ") if ": " in p and not p.startswith("menu "))


def spot(b, name):
    line = [l for l in b("frame;studiodump") if l.startswith("task: ")][-1]
    m = re.search(r" %s@(-?\d+),(-?\d+)" % re.escape(name), line)
    return "%s,%s" % (m.group(1), m.group(2)) if m else None


def says(b, text):
    """Whether blit has said something with that text in it."""
    return not any("nothing said" in l for l in b("messagewait:%s" % text))


def project(t, name="app"):
    """A program for this machine, whose Run leaves a file; an FPGA's sources in a folder of it."""
    t.write(name + "/Makefile", "all:\n\t@touch ran; echo built\n")
    t.write(name + "/main.c", "int main(void) { return 0; }\n")
    t.write(name + "/fpga/top.sv", SV)
    t.write(name + "/fpga/basys3.xdc", XDC)
    return t.path(name)


def faraway(t):
    """A machine "box" with a project, whose Run leaves a file there; here, down says how it is out of reach."""
    t.write("there/proj/Makefile", "all:\n\t@touch ran; echo built\n")
    t.write("there/proj/main.c", "int main(void) { return 0; }\n")
    t.env.update({"BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("there"), "BLIT_FAKE_DOWN": t.path("down")})
    return "ssh://box" + t.path("there/proj")


def start(t, *files, **kw):
    kw.setdefault("size", "1600x900")
    return t.blit(*files, env={"BLIT_INIT": t.write("quiet.lua", QUIET)}, **kw)


def test_an_fpgas_source_while_a_host_build_is_chosen(t):
    d = project(t)
    b = start(t)
    b("workdir:%s;frame;buildsettle;frame;targets" % d)
    was = bar(b)
    t.check("what Run does, to what and where", was.get("action"), "Run make on " + HERE)
    t.check("nothing from elsewhere in front", was.get("elsewhere"), None)
    b("open:%s/fpga/top.sv;frame" % d)
    now = bar(b)
    t.check("an FPGA's source in front: the same action, the same target", [now.get(k) for k in ("action", "task", "target")], [was.get(k) for k in ("action", "task", "target")])
    t.check("and that it belongs elsewhere", now.get("elsewhere"), "top.sv belongs to Basys 3")
    b("open:%s/main.c;frame" % d)
    t.check("the program's own source: nothing marked", bar(b).get("elsewhere"), None)
    b("open:%s/fpga/top.sv;frame;buildrun;buildwait;frame" % d)
    t.check("Run with the FPGA's source in front: the host's build, as the toolbar says", [os.path.exists(d + "/ran"), bar(b).get("action")], [True, was.get("action")])
    b("click:%s" % spot(b, "switch"))
    now = bar(b)
    t.check("the switch, clicked: the FPGA the target, nothing marked", [now.get("target"), now.get("elsewhere")], ["Basys 3", None])
    b("open:%s/main.c;frame" % d)
    t.check("and the program's source is now the one from elsewhere", bar(b).get("elsewhere"), "main.c belongs to " + HERE)
    b(SWITCH + ";frame")
    t.check("switched back by its command", [bar(b).get(k) for k in ("target", "action", "elsewhere")], [HERE, was.get("action"), None])
    b(SWITCH)
    t.check("with nothing to switch to: said", says(b, "belongs to what is chosen"), True)


def test_a_switch_chooses_the_boards_run(t):
    # A run configuration for the board and one for this machine: the switch
    # takes the one that suits, and the label says what Run does then.
    d = project(t)
    t.write("app/.blit/run.json", '{"configurations": [{"name": "host", "program": "app"}, {"name": "blinky", "program": "fpga/top.bit", "board": {"flash": "openfpgaloader", "chip": "xc7a35t", "bitstream": "fpga/top.bit"}}]}\n')
    b = start(t)
    b("workdir:%s;frame;buildsettle;frame;targets" % d)
    t.check("the host's first", bar(b).get("action"), "Run host on " + HERE)
    b("open:%s/fpga/top.sv;frame;%s;frame" % (d, SWITCH))
    t.check("switched: the board's", [bar(b).get(k) for k in ("target", "action")], ["Basys 3", "Program blinky on " + HERE])


def test_a_gpus_kernels_are_not_marked(t):
    t.write("gpu/CMakeLists.txt", CMAKE)
    t.write("gpu/main.cpp", "int main() {}\n")
    t.write("gpu/kernels/saxpy.hip", HIP)
    b = start(t)
    b("workdir:%s;frame;buildsettle;frame;targets;open:%s;frame" % (t.path("gpu"), t.path("gpu/kernels/saxpy.hip")))
    t.check("its kernels are built with the program", bar(b).get("elsewhere"), None)


def test_firmware_beside_a_program(t):
    t.write("fw/CMakeLists.txt", CMAKE)
    t.write("fw/main.cpp", "int main() {}\n")
    t.write("fw/README.md", "# fw\n")
    t.write("fw/firmware/blink.c", STM)
    b = start(t)
    b("workdir:%s;frame;buildsettle;frame;targets;open:%s;frame" % (t.path("fw"), t.path("fw/firmware/blink.c")))
    t.check("a board's source, the host chosen", bar(b).get("elsewhere"), "blink.c belongs to STM32H743")
    b(SWITCH + ";frame;open:%s;frame" % t.path("fw/README.md"))
    t.check("a README is no target's own", bar(b).get("elsewhere"), None)


def test_a_file_on_another_machine(t):
    far = faraway(t)
    d = project(t)
    b = start(t)
    b("workdir:%s;frame;buildsettle;frame;targets;open:%s/main.c;remotewait;settle;frame" % (d, far))
    now = bar(b)
    t.check("a file there: what Run does is still here", now.get("action"), "Run make on " + HERE)
    t.check("and the file is box's", now.get("elsewhere"), "main.c belongs to box")
    b("click:%s;frame" % spot(b, "switch"))
    t.check("the switch asks for the folder there, and opens nothing by itself", [far in b.one("finddump"), bar(b).get("action")], [True, "Run make on " + HERE])


def test_a_machine_that_does_not_answer(t):
    # A folder here built, then one on a machine that cannot be reached: Run
    # must not run the folder here's build, which is still the one known.
    far = faraway(t)
    d = project(t)
    b = start(t)
    b("workdir:%s;frame;buildsettle;frame" % d)
    t.check("before", bar(b).get("action"), "Run make on " + HERE)
    t.write("down", "hang\n")
    b("workdir:%s;frame" % far)
    t.check("the toolbar: that machine, still being connected to", bar(b).get("host"), "box (connecting)")
    b(RUN + ";frame")
    t.check("Run: why not", says(b, "Still connecting to box: Run did not start"), True)
    b("click:%s;frame" % spot(b, "build"))
    b("command:Start or continue debugging;frame")
    b("wait:300;frame")
    t.check("nothing was built here in its place", os.path.exists(d + "/ran"), False)
    # And once it can be reached: nothing that was asked for before is run by itself.
    os.remove(t.path("down"))
    b("remotewait;buildsettle;frame;wait:300;frame")
    t.check("connected: nothing is run late", [os.path.exists(d + "/ran"), os.path.exists(t.path("there/proj/ran"))], [False, False])
    t.check("the toolbar: what Run does there", [bar(b).get(k) for k in ("action", "host")], ["Run make on box", "box"])
    b(RUN + ";frame;buildwait;frame")
    t.check("and Run runs there", [os.path.exists(d + "/ran"), os.path.exists(t.path("there/proj/ran"))], [False, True])


def test_a_machine_that_refuses(t):
    far = faraway(t)
    d = project(t)
    t.write("down", "refused\n")
    b = start(t)
    b("workdir:%s;frame;buildsettle;frame;workdir:%s;remotewait;buildsettle;frame" % (d, far))
    t.check("the toolbar says it is offline", bar(b).get("host"), "box (offline)")
    b(RUN + ";frame")
    t.check("Run: why not", says(b, "box is not connected"), True)
    b("command:Flash the board;frame")
    t.check("a flash: why not, and no probe of this machine's asked for", says(b, "Not flashed: box is not connected"), True)
    t.check("no box opened over it", "probe" in b.one("finddump"), False)
    t.check("nothing was built here", os.path.exists(d + "/ran"), False)


def test_started_on_a_machine_out_of_reach(t):
    # blit opened on a folder there, in a folder here that builds: with no
    # folder open, Run would build where blit was started.
    far = faraway(t)
    d = project(t)
    t.write("down", "refused\n")
    b = start(t, far, cwd=d)
    b("remotewait;frame;buildsettle;frame")
    t.check("the toolbar: the machine asked for", bar(b).get("host"), "box (offline)")
    b(RUN + ";frame")
    t.check("Run: why not", says(b, "box is not connected"), True)
    t.check("nothing was built here", os.path.exists(d + "/ran"), False)


def test_a_machine_chosen_for_a_folder_here(t):
    # The Targets list has every machine connected: one chosen while the
    # folder is here runs nothing there, and nothing here in its place.
    faraway(t)
    d = project(t)
    b = t.blit(size="1600x900", env={"BLIT_INIT": t.write("hosts.lua", QUIET + 'blit.opt.remote.hosts = {box = {color = "#d04040"}}\n')})
    b("workdir:%s;frame;buildsettle;frame;targets" % d)
    b("click:%s;frame" % spot(b, "target"))
    b("click:%s;frame" % spot(b, "box"))
    t.check("chosen", bar(b).get("target"), "box")
    b(RUN + ";frame")
    t.check("Run: why not", says(b, "this folder is on " + HERE), True)
    t.check("nothing was built here", os.path.exists(d + "/ran"), False)


def marked(b):
    """The tabs with another machine's mark before their name, by split: its number in the bar and the machine."""
    return [re.findall(r" there (\d+=\S+)", l) for l in b("frame;layoutdump") if l.lstrip("*").startswith("split ")]


def test_tabs_name_the_machine(t):
    # A server's icon before the name in every tab on another machine, in
    # its colour or not, and no tab of this one's.
    far = faraway(t)
    t.write("here.c", "int here;\n")
    steps = "remotewait;buildsettle;frame;open:%s/main.c;settle;open:%s;frame;buildrun;buildwait;frame" % (far, t.path("here.c"))
    for what, more in (("with colours", ""), ("without", "blit.opt.remote.host_colors = false\n"), ("without the toolbar", "blit.opt.editor.toolbar = false\n")):
        b = t.blit(far, size="1600x900", env={"BLIT_INIT": t.write("colours.lua", QUIET + more)})
        b(steps)
        t.check("a file's tab and the build's, not a file's here: " + what, marked(b), [["1=box"], ["1=box"]])
        b.close()


def test_a_narrow_window_still_says_where(t):
    d = project(t)
    for wide in ("1200x600", "1000x600"):
        b = start(t, size=wide)
        b("workdir:%s;frame;buildsettle;frame;targets;open:%s/fpga/top.sv;frame" % (d, d))
        t.check("in a window of " + wide, [spot(b, n) is not None for n in ("task", "target", "switch")], [True, True, True])
        b.close()


def test_the_build_there_named(t):
    far = faraway(t)
    t.write("there/proj/Makefile", "all:\n\t@sleep 4; echo built\n")
    b = start(t, far)
    b("remotewait;buildsettle;frame;%s;frame" % RUN)
    t.check("while it runs: where", bar(b).get("last on"), "box")

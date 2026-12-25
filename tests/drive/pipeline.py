"""Build a pipeline step by step: the shell pipeline at the cursor with each
step's output beside it, only the changed step and those after it run again,
a step that may write run only when told to, on this machine and on another
(tests/fake-ssh.sh in ssh's place).
"""

import os
import re

OPEN = "command:Build a pipeline step by step;pipelinedump"

# A step that notes each time it runs: `noted WORD` passes its input on.
NOTED = """#!/bin/sh
echo "$1" >> "$NOTED_LOG"
cat
"""


def setup(t, where="p"):
    t.write("bin/noted", NOTED, 0o755)
    t.write(where + "/log.txt", "b error 1\na fine\na error 2\nc error 3\n")
    t.env.update({"PATH": t.path("bin") + ":" + os.environ["PATH"], "NOTED_LOG": t.path("noted.log")})
    t.init('blit.opt.pipeline.reads = { "noted" }\nblit.opt.editor.modal = false\n')


def noted(t):
    """The words noted since it was last asked."""
    path = t.path("noted.log")
    if not os.path.exists(path):
        return ""
    with open(path) as f:
        words = f.read().split()
    os.remove(path)
    return " ".join(words)


def steps(lines):
    """The page as a line for each step: its number, text, how it went; its rows after it."""
    out = []
    for l in "\n".join(lines).split("\n"):
        l = re.sub(r", [\d.]+ (?:µs|ms|s)\b", "", l)
        m = re.match(r"^(?:▸| ) (\d+)  (.*)", l)
        if m:
            out.append(("%s%s %s" % (">" if l.startswith("▸") else "", m.group(1), m.group(2))).replace("   ", " : "))
        elif l.startswith("     ") and out:
            out[-1] += " / " + l.strip()
    return out


def test_followed_as_it_is_typed(t):
    setup(t)
    p = t.write("p/find.sh", "ls\n\ncat log.txt | noted one | grep error | noted two | sort\n")
    b = t.blit(p, cwd=t.path("p"))
    got = steps(b("workdir:%s;command:Go to line…;text:3:36;key:Return;frame;%s" % (t.path("p"), OPEN)))
    t.check("each step's output", got, [
        "1 cat log.txt : 4 lines, 37 B / b error 1 / a fine / a error 2 / c error 3",
        "2 noted one : 4 lines, 37 B / b error 1 / a fine / a error 2 / c error 3",
        ">3 grep error : 3 lines, 30 B / b error 1 / a error 2 / c error 3",
        "4 noted two : 3 lines, 30 B / b error 1 / a error 2 / c error 3",
        "5 sort : 3 lines, 30 B / a error 2 / b error 1 / c error 3",
    ])
    t.check("each run once", noted(t), "one two")
    got = steps(b("key:End;text: | head -1;pipelinedump"))
    t.check("a step added", got[-1], ">6 head -1 : 1 line, 10 B / a error 2")
    t.check("none before it run again", noted(t), "")
    got = steps(b("command:Go to line…;text:3:32;key:Return;frame;text:s;pipelinedump"))
    t.check("a step in the middle changed: nothing matches now", [s.split(" / ")[0] for s in got[2:]], [">3 grep serror : nothing : exit 1", "4 noted two : nothing", "5 sort : nothing", "6 head -1 : nothing"])
    t.check("it and those after it run again", noted(t), "two")
    b("command:Run the pipeline again from its start;pipelinedump")
    t.check("all again when asked", noted(t), "one two")
    got = steps(b("command:Go to line…;text:1:1;key:Return;frame;text:e;key:Backspace;pipelinedump"))
    t.check("the cursor's pipeline", got[0].split(" / ")[0], ">1 ls : 2 lines, 16 B")


def test_what_writes_waits(t):
    setup(t)
    p = t.write("p/a.sh", "cat log.txt | tee out.txt | grep -c .")
    b = t.blit(p, cwd=t.path("p"))
    here = "workdir:%s;" % t.path("p")
    got = steps(b(here + "command:Go to line…;text:1:16;key:Return;frame;" + OPEN))
    t.check("it waits, and what follows it", got[1:], [">2 tee out.txt / Waits for you: Enter runs it / tee is not known to only read", "3 grep -c . : after the step before it"])
    t.check("nothing written", os.path.exists(t.path("p/out.txt")), False)
    got = steps(b("command:Run the pipeline's next step;pipelinedump"))
    t.check("run when told to", [s.split(" / ")[0] for s in got], ["1 cat log.txt : 4 lines, 37 B", ">2 tee out.txt : 4 lines, 37 B", "3 grep -c . : 1 line, 2 B"])
    t.check("written", os.path.exists(t.path("p/out.txt")), True)
    os.remove(t.path("p/out.txt"))
    b("key:End;text: | cat;pipelinedump")
    t.check("a later step edited: not written again", os.path.exists(t.path("p/out.txt")), False)
    got = steps(b("command:Go to line…;text:1:9;key:Return;frame;text:./;pipelinedump"))
    t.check("an earlier one edited: it waits again", got[1].split(" / ")[1:], ["Waits for you: Enter runs it", "tee is not known to only read"])
    t.check("and has not written", os.path.exists(t.path("p/out.txt")), False)
    got = steps(b("command:Go to line…;text:1:1;key:Return;frame;key:shift+End;text:cat log.txt > new.txt;pipelinedump"))
    t.check("a redirection waits too", got, [">1 cat log.txt > new.txt / Waits for you: Enter runs it / it writes to new.txt"])
    t.check("no file", os.path.exists(t.path("p/new.txt")), False)


def test_new_tab_and_page_keys(t):
    setup(t)
    b = t.blit(t.write("p/notes.txt", "words\n"), cwd=t.path("p"))
    got = b("workdir:%s;%s" % (t.path("p"), OPEN))
    t.check("a shell tab of its own, nothing in it yet", got[0].split("\n")[0], "Type a pipeline (cat log | grep error | sort), or put the cursor on one.")
    got = steps(b("text:cat log.txt | sort | sleep 100;pipelinedump" ))
    t.check("one that takes long waits to be told", got[-1].split(" / ")[1:], ["Waits for you: Enter runs it", "sleep is not known to only read"])
    b("command:Run the pipeline's next step;frame")
    got = steps(b("command:Stop the pipeline's step;pipelinedump"))
    t.check("stopped", got[-1].split(" / ")[1], "Stopped: this is what it gave until then")
    kept = os.path.join(t.env["BLIT_CACHE_DIR"], "pipelines")
    t.check("its files in the cache", len(os.listdir(kept)), 1)
    got = b.last("command:Go to the split on the right;frame;key:Up;key:Up;key:O;frame;settle;dump")
    t.check("a step's whole output, in a tab", ">[Pipeline Output of step 2*]" in got, True)
    b("command:Close the tab;frame;command:Close the tab;frame;settle")
    t.check("the page closed: its files removed", os.listdir(kept), [])


def test_time_limit_and_quitting(t):
    setup(t)
    p = t.write("p/a.sh", "tail -f log.txt | grep -c .")
    b = t.blit(p, cwd=t.path("p"))
    got = steps(b("workdir:%s;%s" % (t.path("p"), OPEN)))
    t.check("one with no end is stopped, and the next has what it gave", got[0].split(" / ")[1:3] + got[1:], ["Stopped at the time limit: this is what it gave until then (Enter runs it with no limit)", "b error 1", "2 grep -c . : 1 line, 2 B / 4"])
    b.close()
    t.check("quitting removes the files", os.listdir(os.path.join(t.env["BLIT_CACHE_DIR"], "pipelines")), [])


def test_on_another_machine(t):
    setup(t, "there/p")
    t.write("home/.ssh/config", "Host box\n    HostName example.invalid\n")
    t.env.update({"HOME": t.path("home"), "BLIT_SSH": os.path.join(t.here, "fake-ssh.sh"), "BLIT_FAKE_HOME": t.path("there")})
    t.write("there/p/a.sh", "cat log.txt | noted one | sort > sorted.txt\n")
    b = t.blit()
    R = "ssh://box" + t.path("there/p")
    got = b("workdir:%s;remotewait;open:%s/a.sh;remotewait;frame;command:Go to line…;text:1:3;key:Return;frame;%s" % (R, R, OPEN))
    t.check("run there", [l.replace(t.dir, "@") for l in "\n".join(got).split("\n") if l.startswith("In ")][0], "In box:@/there/p")
    got = steps(got)
    t.check("its steps there", got, [">1 cat log.txt : 4 lines, 37 B / b error 1 / a fine / a error 2 / c error 3", "2 noted one : 4 lines, 37 B / b error 1 / a fine / a error 2 / c error 3",
                                     "3 sort > sorted.txt / Waits for you: Enter runs it / it writes to sorted.txt"])
    t.check("once", noted(t), "one")
    b("command:Run the pipeline's next step;pipelinedump")
    t.check("written there", open(t.path("there/p/sorted.txt")).read().split("\n")[0], "a error 2")
    b("command:Go to line…;text:1:44;key:Return;frame;text: -r;pipelinedump")
    t.check("the steps before kept there", noted(t), "")
    kept = os.path.join(t.path("there"), ".cache/blit/pipelines")
    t.check("their output kept there", os.path.isdir(kept) and len(os.listdir(kept)), 1)

"""GPU graphs, a frame's command buffers and the traffic between GPUs as
diagrams (gpugraph.hpp, gfxcommands.hpp, gpulinks.hpp): graphs as CUDA, HIP
and SYCL print them, a graph in a graph gone into, a node's line gone to; a
RenderDoc capture's command buffers, and from a node to its event in the
Capture tab; what the GPUs of an Nsight Systems export and a rocpd database
sent each other, with the links from the trace, from a file beside it, or
from nvidia-smi (a stand-in here). The files are tests/gpugraphs's,
tests/graphics's, and blit_gpulinks_test's, whose own checks are the readers'.
"""

import os
import re
import shutil
import subprocess

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
TESTS = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GRAPH = "command:Show a GPU graph or a frame's commands as a diagram…;"
TRAFFIC = "command:Show what the trace's GPUs sent each other;settle;"
RIGHT = "command:Go to the split on the right;"  # (a file's diagram opens beside it, the keyboard still in the file)
DUMP = "diagramwait;frame;diagramtab"


def about(out):
    return next((l for l in out if l.startswith(("about ", "why "))), "")


def chosen(out):
    return next((l[2:].split(": ", 1)[1] for l in out if l.startswith("> ")), "")


def ways(out):
    """The arrows, by the nodes' names."""
    text = "\n".join(out).replace("#60;", "<").replace("#62;", ">")
    name = dict(re.findall(r'^\| +(\w+)[\[({>/\\]+"([^"]*?)(?:<br>[^"]*)?"', text, re.M))
    return ["%s %s %s" % (name.get(a, a), arrow, name.get(b, b)) for a, arrow, b in re.findall(r'^\| +(\w+) (-->|==>|-\.->|<-->)(?:\|"[^"]*"\|)? (\w+)$', text, re.M)]


def graphs(t, *names):
    t.init(INIT)
    os.makedirs(t.path("g"), exist_ok=True)
    for n in names:
        shutil.copy(os.path.join(TESTS, "graphics" if n.startswith(("frame", "d3d", "gl")) else "gpugraphs", n), t.path("g", n))
    t.write("g/a.txt", "text\n")
    return t.path("g")


def test_graphs_printed(t):
    g = graphs(t, "cuda.dot", "hip.dot", "sycl.dot")
    b = t.blit(g + "/cuda.dot", size="1600x1000")
    out = b(GRAPH + RIGHT + DUMP)
    t.check("CUDA's: what it comes to", about(out), "about 2 kernels, 1 copy (4 KB), 1 fill (4 KB), 1 host function, 1 graph inside it. The longest chain is 4 of 6 (thick), 2 side by side at the widest. Dotted: 1 dependency that others already give.")
    t.check("its arrows", ways(out), ["Copy, host to GPU ==> scale", "Copy, host to GPU --> shift", "scale ==> Conditional, WHILE", "scale -.-> Host function", "shift --> Conditional, WHILE", "Memory set --> Conditional, WHILE",
                                          "Conditional, WHILE ==> Host function"])
    out = b("key:j;" + DUMP)
    t.check("a node chosen", chosen(out).split(" · ")[:3], ["Copy, host to GPU", "4 KB", "ID 0 (topoId: 5)"])
    inside = next(l.split(":")[0].strip("> ") for l in out if "(into 2)" in l)
    keys = "key:j;" * next(i for i, l in enumerate([l for l in out if re.match(r"[> ] n\d+:", l)]) if inside + ":" in l)
    out = b(keys + "key:Return;" + DUMP)
    t.check("Enter goes into the graph a node is", [out[2].split(" ")[:4], len(ways(out)) > 0], [["diagram", "2", "of", "2"], True])
    t.check("Backspace back out, and Enter on another to its line", b("key:Backspace;key:k;key:k;key:k;key:k;key:k;key:k;key:Return;docdump")[-1][:3], "> |")
    for name, said, arrows in (
            ("hip.dot", "about 1 kernel, 2 copies (2 MB), 1 fill (64 KB), 1 wait or signal, 1 graph inside it. The longest chain is 5 of 6 (thick), 2 side by side at the widest. Dotted: 1 dependency that others already give.",
             ["Copy, host to GPU ==> Memory set", "Copy, host to GPU -.-> Copy, GPU to host", "Memory set ==> blur<float>", "Memory set --> graph_1", "blur<float> ==> Copy, GPU to host", "graph_1 --> Copy, GPU to host",
              "Copy, GPU to host ==> Record an event"]),
            ("sycl.dot", "about 2 kernels, 2 copies (4 KB), 1 fill (1.5 KB), 1 host function, 1 other node. The longest chain is 4 of 7 (thick), 3 side by side at the widest.",
             ["Copy, host to GPU ==> ScaleIt", "Copy, host to GPU --> demo::Step<float>", "ScaleIt ==> Copy", "demo::Step<float> --> Copy", "Copy ==> Host task", "Fill --> Host task"])):
        b("command:Go to the split on the left;open:" + g + "/" + name)
        out = b(GRAPH + RIGHT + DUMP)
        t.check(name + ": what it comes to", about(out), said)
        t.check(name + ": its arrows", ways(out), arrows)


def test_asked_for(t):
    g = graphs(t, "cuda.dot", "frame.rdc", "frame.zip.xml", "frame.zip")
    b = t.blit(g + "/a.txt", size="1600x1000")
    ask = lambda name, then="": b(GRAPH + "key:ctrl+U;text:" + g + "/" + name + ";key:Return;graphicswait;settle;" + then + DUMP)
    t.check("a graph's file, asked for", ask("cuda.dot", RIGHT)[0], "tab Diagram: cuda.dot")
    b("open:" + g + "/a.txt")
    t.check("a capture, read first", ask("frame.rdc")[1], "tab Command buffers: frame.rdc")
    b("open:" + g + "/a.txt")
    t.check("another file: said", "a.txt is not a graph (.dot) or a graphics capture (.rdc, .zip.xml))" in b.one(GRAPH + "key:ctrl+U;text:" + g + "/a.txt;key:Return;graphicswait;settle;finddump"), True)


def test_command_buffers(t):
    g = graphs(t, "frame.rdc", "glframe.rdc")
    b = t.blit(g + "/a.txt", size="1600x1000")
    b("open:" + g + "/frame.rdc;graphicswait")
    out = b("key:g;graphicswait;settle;" + DUMP)
    t.check("a frame's", [out[0], about(out)], ["tab Command buffers: frame.rdc", "about 1 kernel, 1 copy, 2 draws, 1 host function, 3 waits and signals, 1 other node. The longest chain is 8 of 9 (thick), 2 side by side at the widest."])
    t.check("what comes after what", ways(out), ["Render pass 148 ==> Barrier", "Render pass 149 --> Barrier", "Barrier ==> Shade", "Shade ==> Barrier", "Barrier ==> vkCmdBlitImage", "vkCmdBlitImage ==> Barrier",
                                                       "Barrier ==> The CPU waits for the queue", "The CPU waits for the queue ==> Present"])
    out = b("key:j;key:j;key:j;key:j;" + DUMP)
    t.check("one chosen", chosen(out), "Shade · 24 × 16 × 1 groups")
    out = b("key:Return;graphicswait;frame;dump:tabs;docdump")
    t.check("Enter: in the Capture tab", (">[a.txt Capture: frame.rdc* " in out[0], out[-1].strip("> |")), (True, "5  vkCmdDispatch  24 × 16 × 1 groups"))
    b("open:" + g + "/glframe.rdc;graphicswait")
    t.check("OpenGL has none: said", b("key:g;graphicswait;settle"), ["blit: No diagram of glframe.rdc: OpenGL has no command buffers: the driver decides what waits for what."])


def make(t, host=""):
    program = os.path.join(os.path.dirname(t.binary), "blit_gpulinks_test")
    subprocess.run([program, "make", t.path("runs")] + ([host] if host else []), env=t.env, check=True, timeout=60)
    t.init(INIT)
    return t.path("runs")


def trace(b, path, then="tracedump"):
    return b("command:Open a trace…;key:ctrl+U;text:" + path + ";key:Return;tracewait;frame;" + then)


def tracks(out):
    at = next((i for i, l in enumerate(out) if "GPU links" in l), None)
    return [] if at is None else [l[:22].strip(" │") for l in out[at + 1:] if re.match(r" *\d → \d", l)]


def test_traffic(t):
    runs = make(t)
    b = t.blit(size="1800x1100")
    out = trace(b, runs + "/nvidia/run.sqlite")
    t.check("Nsight Systems': a track for each pair and direction, with its link", tracks(out), ["0 → 1 · NVLink ×4", "0 → 1 (GB/s)", "0 → 2 · NVLink ×2", "0 → 2 (GB/s)", "1 → 0 · NVLink ×4", "1 → 0 (GB/s)"])
    out = b(TRAFFIC + DUMP)
    t.check("who sent whom", [out[0], about(out).split(" Percent")[0]], ["tab GPU links: run.sqlite", "about 207 MB in 2 pairs of GPUs."])
    t.check("over what", ways(out), ["GPU 0 <--> NVLink ×4, 100 GB/s one way", "NVLink ×4, 100 GB/s one way <--> GPU 1", "GPU 0 --> NVLink ×2, 50 GB/s one way", "NVLink ×2, 50 GB/s one way --> GPU 2"])
    t.check("a link chosen", chosen(b("key:j;" + DUMP)),
            "NVLink ×4, 100 GB/s one way · GPU 0 → GPU 1: 90.6 MB at 63.3 GB/s (63%), in 2 copies, busy 33% of the time · GPU 1 → GPU 0: 97.4 MB at 40.8 GB/s (41%), in 2 copies, busy 56% of the time")
    t.check("Enter: its largest copy, in the trace", b("key:Return;frame;tracedump:status"), ["Copy of 95.4 MB to GPU 0 · 2 ms · at 2 ms · GPU 1 → GPU 0 · 95.4 MB · 50 GB/s · NVLink ×4, 50% of its 100 GB/s one way · f: 1 linked span"])
    t.check("a part of the trace: what was sent in it", about(b("key:v;key:l;key:l;" + TRAFFIC + DUMP)).split(" Percent")[0], "about 46.2 MB in 1 pair of GPUs, 2 ms to 2.92 ms.")
    t.check("the table", b("key:t;settle;docdump")[-2:], ["GPU links: run.sqlite: tables", "> |What the GPUs sent each other: run.sqlite"])
    trace(b, runs + "/amd/run_results.db")
    out = b(TRAFFIC + DUMP)
    t.check("rocpd's", [out[0], about(out).split(" Percent")[0], ways(out)[0]], ["tab GPU links: run_results.db", "about 68.7 MB in 2 pairs of GPUs.", "GPU 0 <--> XGMI, 64 GB/s one way"])


def test_links_from_the_tools(t):
    """No gpu-links.txt: nvidia-smi asked, on the machine the trace is of."""
    runs = make(t, os.uname().nodename)
    # (Printed as nvidia-smi does; each way it is asked is noted.)
    t.write("bin/nvidia-smi", """#!/bin/sh
echo "$*" >> "%s"
case "$*" in
--query-gpu=*) printf '0, 00000000:07:00.0, 4, 16\\n1, 00000000:0B:00.0, 4, 16\\n2, 00000000:48:00.0, 4, 16\\n' ;;
"topo -m") printf '\\tGPU0\\tGPU1\\tGPU2\\tCPU Affinity\\nGPU0\\t X \\tNV2\\tSYS\\t0-31\\nGPU1\\tNV2\\t X \\tSYS\\t0-31\\nGPU2\\tSYS\\tSYS\\t X \\t32-63\\n' ;;
"nvlink -s") printf 'GPU 0: Test GPU (UUID: GPU-0)\\n\\t Link 0: 25 GB/s\\n\\t Link 1: 25 GB/s\\nGPU 1: Test GPU (UUID: GPU-1)\\n\\t Link 0: 25 GB/s\\n\\t Link 1: 25 GB/s\\n' ;;
esac
""" % t.path("asked"), 0o755)
    env = {"PATH": t.path("bin") + ":" + t.env["PATH"]}
    here = runs + "/nvidia/run.sqlite"
    out = trace(t.blit(size="1800x1100", env=env), here)
    t.check("the tools asked where the trace is from here", (tracks(out)[::2], open(t.path("asked")).read()),
            (["0 → 1 · NVLink ×2", "0 → 2 · PCIe between", "1 → 0 · NVLink ×2"], "--query-gpu=index,pci.bus_id,pcie.link.gen.max,pcie.link.width.max --format=csv,noheader\ntopo -m\nnvlink -s\n"))
    os.remove(t.path("asked"))
    runs = make(t, "elsewhere")
    b = t.blit(size="1800x1100", env=env)
    out = trace(b, here)
    t.check("another machine's: not asked, no link named", (tracks(out)[::2], os.path.exists(t.path("asked"))), (["0 → 1", "0 → 2", "1 → 0"], False))
    t.check("and said on the page", about(b(TRAFFIC + DUMP)).split(". ")[-1], "Which links join them is not known: t says how to tell blit.")

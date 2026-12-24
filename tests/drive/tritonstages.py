"""A Triton kernel followed through its compile (src/app/apptriton.cpp): its
Python, its IR and its GPU code side by side from Triton's cache, a line of
the Python lit in every stage of it, for an AMD and an NVIDIA GPU. The cache
is what Triton 3.9 kept of tests/gpu/triton/scale.py; the tools that read its
binaries are stand-ins which print what the real ones made of them (and,
as Triton brings its own for NVIDIA's, those are only in its folder).
"""

import json
import os
import re
import shutil

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
PICK = "command:Show a Triton kernel's GPU code…;frame"
FOLLOW = "command:Follow a Triton kernel through its compile…;frame"

OBJDUMP = """#!/bin/sh
case "$*" in *-d*) sed -n '/^--- notes/q;p' "@TEXT@";; esac
"""
READELF = """#!/bin/sh
case "$*" in *--notes*) sed '1,/^--- notes/d' "@TEXT@";; esac
"""
CUOBJDUMP = """#!/bin/sh
case "$1" in
  -lelf) echo "ELF file    1: scale_add.sm_80.cubin";;
  -xelf) cp "$3" "scale_add$2";;
  -res-usage) printf 'Resource usage:\\n Common:\\n  GLOBAL:0\\n Function scale_add:\\n  REG:14 UREG:7 BINDLESS:0 TEXTURE:0 SURFACE:0 SAMPLER:0\\n';;
esac
"""
NVDISASM = """#!/bin/sh
cat "@TEXT@"
"""


def elf(machine):
    """The start of an ELF file for a GPU: all that tells whose it is."""
    return b"\x7fELF\x02\x01\x01" + bytes(9) + b"\x02\x00" + machine + bytes(44)


def setup(t, tools=("llvm-objdump", "llvm-readelf", "cuobjdump", "nvdisasm")):
    """A project with scale.py and Triton's cache of it, compiled for both GPUs, on a machine with only these tools: its folder."""
    here = os.path.join(t.here, "gpu", "triton")
    d = t.path("proj")
    with open(os.path.join(here, "scale.py")) as f:
        t.write("proj/scale.py", f.read())
    own = t.path("venv/triton/backends/nvidia")
    for maker, folder, binary in (("amd", "AMDHASH", b"hsaco"), ("nvidia", "NVHASH", b"cubin")):
        for name in sorted(os.listdir(os.path.join(here, maker))):
            with open(os.path.join(here, maker, name)) as f:
                text = f.read().replace("/work/", d + "/")
            text = text.replace('"/work"', '"%s"' % d)
            if name.endswith(".json"):
                made = json.loads(text)
                if maker == "nvidia":
                    made["extern_libs"] = [["libdevice", own + "/lib/libdevice.10.bc"]]
                text = json.dumps(made)
            t.write(("made/" + maker + "-" if name.endswith(("objdump", "nvdisasm")) else "cache/" + folder + "/") + name, text)
        t.write("cache/%s/scale_add.%s" % (folder, binary.decode()), "")
        with open(t.path("cache/%s/scale_add.%s" % (folder, binary.decode())), "wb") as f:
            f.write(elf(b"\xe0\x00" if maker == "amd" else b"\xbe\x00"))
        t.write("cache/%s/__grp__scale_add.json" % folder, '{"child_paths": {}}')
        # (The AMD one compiled last, so listed first.)
        for name in os.listdir(t.path("cache/" + folder)):
            os.utime(t.path("cache", folder, name), (1.8e9, 1.8e9) if maker == "amd" else (1.79e9, 1.79e9))
    os.utime(t.path("proj/scale.py"), (1.7e9, 1.7e9))
    os.makedirs(t.path("bin"), exist_ok=True)
    for tool in ("sh", "head", "cat", "grep", "sed", "uname", "env", "awk", "ls", "od", "strings", "tr", "cp", "rm", "mkdir", "mktemp", "sort"):
        if shutil.which(tool) and not os.path.exists(t.path("bin", tool)):
            os.symlink(shutil.which(tool), t.path("bin", tool))
    for name, text, made, where in (
        ("llvm-objdump", OBJDUMP, "amd-scale_add.objdump", "bin/"),
        ("llvm-readelf", READELF, "amd-scale_add.objdump", "bin/"),
        ("cuobjdump", CUOBJDUMP, "", "venv/triton/backends/nvidia/bin/"),
        ("nvdisasm", NVDISASM, "nvidia-scale_add.nvdisasm", "venv/triton/backends/nvidia/bin/"),
    ):
        if name in tools:
            t.write(where + name, text.replace("@TEXT@", t.path("made", made)), 0o755)
    return d


def blit(t, d, *files):
    return t.blit(*[os.path.join(d, f) for f in files], size="2000x1000", cwd=d,
                  env={"BLIT_INIT": t.write("plain.lua", INIT), "PATH": t.path("bin"), "SHELL": "/bin/sh", "TRITON_CACHE_DIR": t.path("cache")})


def rows(b):
    """The front tab's title, and its lines."""
    out = b("docdump:9999")
    return out[0], [l[2:].replace("|", "", 1) if l.startswith("> ") else l[2:] for l in out[1:]]


def cursor(b):
    """The front tab's title, and the line its cursor is on."""
    title, lines = b("docdump:9999")[0], b("docdump:9999")[1:]
    return title, next(i + 1 for i, l in enumerate(lines) if l.startswith("> "))


def lit(b, script=""):
    """The place chosen, and of each stage on show the operations or instructions its lines lit are."""
    said = b((script + ";" if script else "") + "irdump;frame;asmdump:panes")[-1].split(" | ")
    on = {}
    for name, lines in (p.split(":", 1) for p in said[1:]):
        on.setdefault(name, lines.split())  # (of two alike, the one on the left)
    return said[0], on


def at_rows(b, lines):
    """The words the lines of the front tab start with, an instruction's address and predicate and an IR's result aside."""
    text = rows(b)[1]
    words = []
    for n in lines:
        l = re.sub(r"^\s*(/\*[0-9a-f]+\*/)?\s*(%\S+ = )?", "", text[int(n) - 1].split("│ ")[-1])
        words.append(l.split()[0] if l.split() else "")
    return words


STAGES = {
    "AMDHASH": (("IR as written", "tt.store"), ("Triton IR", "tt.store"), ("TritonGPU IR", "tt.store"), ("LLVM IR", "store"), ("ISA", "global_store_dword"), ("Linked ISA", "global_store_dword")),
    "NVHASH": (("IR as written", "tt.store"), ("Triton IR", "tt.store"), ("TritonGPU IR", "tt.store"), ("LLVM IR", "store"), ("PTX", "@%p1"), ("SASS", "@!P2")),
}


def test_one_line_through_every_stage(t):
    """Line 13 of the Python, tl.store(...), in each stage of an AMD and an NVIDIA kernel."""
    d = setup(t)
    for nth, (cache, arch) in enumerate((("AMDHASH", "gfx942"), ("NVHASH", "cuda 80"))):
        b = blit(t, d, "scale.py")
        listed = b(FOLLOW + ";settle;finddump")
        t.check(arch + ": the kernels of both GPUs listed, each at its Python", [any("scale_add · %s · scale.py:6 · 4 warps" % a in l for l in listed) for a in ("gfx942", "cuda 80")], [True, True])
        b(("key:Down;" if nth else "") + "key:Return;irdump;settle")
        t.check(arch + ": the Python, a stage's IR and the GPU code side by side", len(b.one("splitsizes").split(", ")), 3)
        t.check(arch + ": the Python in front, at the kernel", cursor(b), ("scale.py", 6))
        place, on = lit(b, "vim:13G")
        t.check(arch + ": the line chosen, and lines of it lit in both", (place, len(on), all(on.values())), ("13", 2, True))
        b("command:Go to the split on the right")  # (the middle one)
        for i, (stage, word) in enumerate(STAGES[cache]):
            if i:
                b("key:];key:p;irdump;settle")
            title = rows(b)[0]
            t.check(arch + ": " + stage + ", its title", title.startswith("%s: scale_add (%s, %d of 6)" % (stage, arch, i + 1)), True)
            place, on = lit(b, "" if i else "vim:/tt.store<CR>")
            mine = on.get("assembly" if i >= 4 else "MLIR" if i < 3 else "LLVM IR", [])
            t.check(arch + ": " + stage + " has the store of line 13", (place.split(" ")[0].split(":")[-1], word in at_rows(b, mine)), ("13", True))
        t.check(arch + ": no stage after the last", b.one("key:];key:p").split(": ", 1)[1], "The %s is the last stage of scale_add" % STAGES[cache][-1][0])
        b("key:[;key:p;irdump;settle")
        t.check(arch + ": and back", rows(b)[0].split(":")[0], STAGES[cache][-2][0])


def test_the_gpu_code(t):
    """The GPU code alone beside the Python: the same tab for the next kernel chosen, what it uses, and a stage chosen from a list."""
    d = setup(t)
    b = blit(t, d, "scale.py")
    b(PICK + ";settle;key:Return;irdump;settle")
    t.check("the Python and the GPU code", len(b.one("splitsizes").split(", ")), 2)
    b("command:Go to the split on the right")
    title, text = rows(b)
    t.check("an AMD kernel's: its ISA, what it uses in its heading", (title, any("VGPR" in l and "SGPR" in l for l in text)), ("ISA: scale_add (gfx942, 5 of 6)", True))
    listed = b("leader:dgt;frame;finddump")
    t.check("its stages listed, with their files", [any(w in l for l in listed) for w in ("IR as written (scale_add.source)", "TritonGPU IR (scale_add.ttgir)", "Linked ISA (scale_add.hsaco)")], [True] * 3)
    b("text:TritonGPU;key:Return;irdump;settle")
    t.check("the one chosen, in the same tab", (rows(b)[0], len(b.one("splitsizes").split(", "))), ("TritonGPU IR: scale_add (gfx942, 3 of 6)", 2))
    b("leader:dg];irdump;settle")
    t.check("a key for the next from anywhere", rows(b)[0].split(":")[0], "LLVM IR")
    b("command:Go to the split on the left;leader:dg];irdump;settle;command:Go to the split on the right")
    t.check("and from the Python", rows(b)[0].split(":")[0], "ISA")
    t.check("another GPU's code is another kernel", "is a kernel of its own" in b.one("key:a"), True)
    b("command:Go to the split on the left;" + PICK + ";settle;key:Down;key:Return;irdump;settle;command:Go to the split on the right")
    title, text = rows(b)
    t.check("an NVIDIA kernel chosen after: its SASS in the same split", (title, len(b.one("splitsizes").split(", ")), any("MUFU.EX2" in l for l in text)), ("SASS: scale_add (cuda 80, 6 of 6)", 2, True))


def test_what_is_missing(t):
    """A disassembler that is not installed is named, the stages before it still read; a Python file gone or changed since is said."""
    d = setup(t, tools=("llvm-readelf",))
    b = blit(t, d, "scale.py")
    b(PICK + ";settle;key:Return;irdump;settle;command:Go to the split on the right")
    t.check("the ISA needs no tool", rows(b)[0].split(":")[0], "ISA")
    b("key:];key:p;irdump;settle")
    t.check("the linked one does: named", any("llvm-objdump" in l for l in rows(b)[1]), True)
    b("key:[;key:p;irdump;settle")
    t.check("and the ISA again after it", any("v_exp_f32_e32" in l for l in rows(b)[1]), True)
    b("command:Go to the split on the left;" + PICK + ";settle;key:Down;key:Return;irdump;settle;command:Go to the split on the right")
    t.check("nor without NVIDIA's", any("cuobjdump" in l for l in rows(b)[1]), True)
    b("key:[;key:p;irdump;settle")
    t.check("whose PTX is there", any("ex2.approx.f32" in l for l in rows(b)[1]), True)

    os.utime(os.path.join(d, "scale.py"), (1.9e9, 1.9e9))
    t.check("a Python file changed since the compile", "scale.py has changed since Triton compiled scale_add" in b.one("command:Go to the split on the left;" + PICK + ";settle;key:Return;irdump;settle"), True)
    os.remove(os.path.join(d, "scale.py"))
    b = blit(t, d)
    said = b.one(FOLLOW + ";settle;key:Return;irdump;settle")
    t.check("no Python file any more: said, and its stages side by side", ("scale.py is not there" in said, len(b.one("splitsizes").split(", "))), (True, 2))
    place, on = lit(b, "vim:/tt.store<CR>")
    t.check("which light each other's lines", (place, all(on.values()) and len(on)), ("scale.py:13", 1))
    shutil.rmtree(t.path("cache"))
    t.check("nothing compiled yet", "Triton compiles a kernel on its first call" in b.one(PICK + ";settle"), True)


def test_the_ir_keys_in_triton_python(t):
    """What shows a C++ file's IR shows a Triton kernel's in its Python, and the commands are there in a project with only Python."""
    d = setup(t)
    b = blit(t, d, "scale.py")
    t.check("the three side by side ask for a kernel", any("Triton kernels (" in l or "scale_add · gfx942" in l for l in b("leader:c3;settle;frame;finddump")), True)
    b("key:Return;irdump;settle")
    t.check("the kernel followed", len(b.one("splitsizes").split(", ")), 3)
    listed = b("command:Go to the split on the right;leader:cI;frame;finddump")
    t.check("in a stage's tab, its stages", any("TritonGPU IR (scale_add.ttgir)" in l for l in listed), True)

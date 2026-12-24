"""GPU code of the vendors beside AMD (src/editor/gpucode.hpp, src/app/appasm.cpp,
src/app/appisa.cpp) in the ISA tab: CUDA's SASS and PTX, SPIR-V and Metal's
AIR, each beside its source, with what its kernels take after their headings
and definitions; a program's; and a tool that is not there named.

The tools are stand-ins (tests/gpu/fake-gputools.py) that print what the
real ones did (tests/gpu/code, whose reading blit_gpucode_test checks), on
a PATH with nothing of a GPU's but them. AMD's are in tests/drive/isa.py.
"""

import os
import shutil
import struct
import sys

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\n"
SHELL = ("sh", "mktemp", "rm", "cat", "head", "tail", "grep", "od", "awk", "tr", "sed", "sort", "cut", "env", "dirname", "uname")


def tools(t, *names):
    """A PATH of the shell's programs and these stand-ins alone."""
    folder = t.path("bin")
    shutil.rmtree(folder, ignore_errors=True)
    os.makedirs(folder)
    for n in SHELL:
        os.symlink(shutil.which(n), os.path.join(folder, n))
    os.symlink(sys.executable, os.path.join(folder, "python3"))
    for n in names:
        os.symlink(os.path.join(t.here, "gpu", "fake-gputools.py"), os.path.join(folder, n))
    t.env["PATH"] = folder
    t.env["BLIT_FAKE_GPU_LOG"] = t.path("tools.log")
    for v in ("CUDA_HOME", "CUDA_PATH"):
        t.env[v] = ""
    t.init(INIT)


def source(t, name):
    shutil.copy(os.path.join(t.here, "gpu", "code", name), t.path(name))
    return t.path(name)


def cuda(t):
    """kernels.cu, with the command its build compiles it by."""
    source(t, "scale.hpp")
    t.write("build/compile_commands.json", '[{"directory": "%s", "command": "nvcc -O3 -gencode arch=compute_80,code=sm_80 -gencode arch=compute_90,code=sm_90 -c kernels.cu -o build/kernels.o", "file": "kernels.cu"}]\n' % t.dir)
    return source(t, "kernels.cu")


def once(t, script):
    return [l for l in t.once("workdir:%s;%s" % (t.dir, script)) if not l.startswith("blit: Compiling ")]


def ran(t):
    with open(t.path("tools.log")) as f:
        lines = f.read().splitlines()
    os.remove(t.path("tools.log"))
    return lines


LABELS = "22: registers 16 · stack 32 B · constants 364 B | 9: registers 10 · shared 1 KB · barriers 1 · constants 360 B | 4: registers 12 · constants 376 B"
SHOW = "open:%s;command:Show the assembly beside the file;isadump"


def test_cudas_sass_and_ptx(t):
    tools(t, "nvcc", "nvdisasm")
    cu = cuda(t)
    got = once(t, SHOW % cu + ";isalabels")
    t.check("the tab named for the code, its file and architecture", got[0], "SASS: kernels.cu (sm_80)")
    t.check("a kernel's heading with what it takes", got[1], "_Z6spreadPfi:  ; kernel   ; registers 16 · stack 32 B · constants 364 B")
    t.check("then its instructions", got[2], "    MOV     R1, c[0x0][0x28]")
    t.check("and the same after the definitions in the file", got[-1],
            LABELS)
    t.check("compiled by the build's own command, for the GPU's first architecture alone", ran(t)[0].split(" -o ")[0], "nvcc -lineinfo -cubin -res-usage -arch=sm_80 -O3 kernels.cu")
    got = once(t, SHOW % cu + ";key:cmd+alt+Right;key:f;isadump;key:a;isadump;key:f;isadump")
    t.check("f: its other form, and back; a: the next architecture the command names", [l for l in got if l.startswith(("SASS:", "PTX:"))],
            ["SASS: kernels.cu (sm_80)", "PTX: kernels.cu (sm_80)", "PTX: kernels.cu (sm_90)", "SASS: kernels.cu (sm_90)"])
    t.check("PTX has its own instructions, and counts virtual registers", [l for l in got if l.startswith("_Z5saxpyifPKfPf")][1], "_Z5saxpyifPKfPf:  ; kernel   ; virtual registers 18")
    t.check("each made by the tool that makes it", [l.split(" -O3")[0].split(" -o ")[0] for l in ran(t) if l.startswith("nvcc")],
            ["nvcc -lineinfo -cubin -res-usage -arch=sm_80", "nvcc -lineinfo -ptx", "nvcc -lineinfo -ptx", "nvcc -lineinfo -cubin -res-usage -arch=sm_90"])
    got = once(t, SHOW % cu + ";command:Show another form of the GPU code;isadump")
    t.check("the command does the same from the file", [l for l in got if l.startswith(("SASS:", "PTX:"))], ["SASS: kernels.cu (sm_80)", "PTX: kernels.cu (sm_80)"])


def test_the_cursor_follows(t):
    tools(t, "nvcc", "nvdisasm")
    cu = cuda(t)
    got = once(t, SHOW % cu + ";key:cmd+alt+Right;vim:gg;vim:/LDS<CR>;isacursor;isanote;key:shift+K")
    t.check("an instruction's note says what it does", got[-3:-1], ["    LDS     R5, [R4]", "Loads from memory the block shares, on the chip."])
    t.check("and K the same", got[-1].startswith("blit: LDS: Loads from memory the block shares"), True)


def test_the_compiler_fails(t):
    tools(t, "nvcc", "nvdisasm")
    t.write("bad.cu", "#error no\n")
    got = once(t, SHOW % t.path("bad.cu"))
    t.check("what the compiler said, in the tab", [l for l in got if "error" in l], ["%s(1): error: #error directive" % t.path("bad.cu")])


def test_spirv(t):
    tools(t, "glslc")
    got = once(t, SHOW % source(t, "blur.comp") + ";isalabels")
    t.check("a shader no build names, by its language's own compiler", got[0], "SPIR-V: blur.comp")
    t.check("its entry point's heading", [l for l in got if l.startswith("main:")], ["main:  ; compute   ; work-group 8×8×1 · shared 1 KB · buffers 2"])
    t.check("and the same at its definition", got[-1], "12: work-group 8×8×1 · shared 1 KB · buffers 2")
    t.check("told the stage", ran(t), ["glslc -g -fshader-stage=compute -S -o - blur.comp"])
    got = once(t, SHOW % t.path("blur.comp") + ";key:cmd+alt+Right;key:a")
    t.check("a: it has no architectures", got[-1], "blit: SPIR-V's code is the same for every GPU")
    got = once(t, SHOW % t.path("blur.comp") + ";key:cmd+alt+Right;key:f")
    t.check("f: nor another form", got[-1], "blit: SPIR-V's code has one form: SPIR-V")
    asked = ";buildsettle;frame;allows:Show a program's GPU code (ISA)…;allows:Show another form of the GPU code;allows:Show the GPU's waves"
    t.check("a shader open: a program's GPU code offered, what is a debugger's on a GPU not", once(t, "open:%s%s" % (t.path("blur.comp"), asked))[-3:], ["yes", "yes", "no"])
    t.write("main.c", "int main(void) { return 0; }\n")
    t.check("and with C open, neither", once(t, "open:%s%s" % (t.path("main.c"), asked))[-3:], ["no", "no", "no"])


def test_metal(t):
    tools(t, "xcrun")
    got = once(t, SHOW % source(t, "blur.metal"))
    t.check("Metal's own IR beside the shader", got[0], "AIR: blur.metal")
    t.check("the kernel, what it is given and takes", [l for l in got if l.startswith("blur:")], ["blur:  ; kernel: %0 data, %1 n   ; threadgroup 512 B · buffers 2"])
    t.check("by Xcode's compiler", ran(t)[0].split(" -o ")[0], "xcrun -sdk macosx metal -S -emit-llvm -gline-tables-only blur.metal")


def test_a_program(t):
    # A program's code: whose it is found out from the file itself.
    tools(t, "cuobjdump", "nvdisasm", "llvm-dis", "spirv-dis")
    source(t, "kernels.cu"), source(t, "scale.hpp"), source(t, "blur.comp")
    t.write("app", "\x7fELF .nv_fatbin and more")
    got = once(t, "isaprogram:%s;isadump;isaprogram:%s@sm_90;isadump" % (t.path("app"), t.path("app")))
    t.check("a CUDA program's SASS for the first architecture in it, then for the one asked for", [l for l in got if l.startswith("SASS:")], ["SASS: app (sm_80)", "SASS: app (sm_90)"])
    t.check("its kernels' counts, from the program itself", [l for l in got if l.startswith("_Z11")][0], "_Z11rotate_tilePf:  ; kernel   ; registers 10 · shared 1 KB · constants 360 B")
    got = once(t, "isaprogram:%s;isadump;key:f;isadump" % t.path("app"))
    t.check("f: its PTX", [l for l in got if l.startswith(("SASS:", "PTX:"))], ["SASS: app (sm_80)", "PTX: app (sm_80)"])
    with open(t.path("blur.spv"), "wb") as f:
        f.write(struct.pack("<5I", 0x07230203, 0x10000, 0, 1, 0))
    got = once(t, "isaprogram:%s;isadump" % t.path("blur.spv"))
    t.check("a SPIR-V module's", got[0], "SPIR-V: blur.spv")
    with open(t.path("picture.metallib"), "wb") as f:
        code = b"BC\xc0\xde and its bitcode"
        f.write(b"MTLB" + b"\0" * 60 + struct.pack("<5I", 0x0B17C0DE, 0, 20, len(code), 0) + code)
    got = once(t, "isaprogram:%s;isadump" % t.path("picture.metallib"))
    t.check("and a Metal library's", got[0], "AIR: picture.metallib")
    t.check("with its shader's textures", [l for l in got if l.startswith("main0:")][0].split("   ; ")[-1], "buffers 1 · textures 1 · samplers 1")


def test_a_tool_not_there(t):
    def said(script):
        return [l for l in once(t, script) if "not installed" in l or "isn't installed" in l]

    tools(t)
    cu = cuda(t)
    # (blit looks where CUDA installs itself besides, so nothing is missing where it is.)
    has_cuda = any(os.path.exists(d + "/nvcc") for d in ("/usr/local/cuda/bin", "/opt/cuda/bin"))
    for what, script, name in (
        ("a GLSL compiler", SHOW % source(t, "blur.comp"), "glslc"),
        ("Xcode", SHOW % source(t, "blur.metal"), "xcrun"),
    ) + (() if has_cuda else (("CUDA's compiler", SHOW % cu, "nvcc"),)):
        got = said(script)
        t.check("no %s: said by name" % what, [name in l for l in got], [True])
    tools(t, "nvcc")
    if not has_cuda:
        t.check("the compiler there but not the disassembler: that one named", ["nvdisasm" in l for l in said(SHOW % cu)], [True])
    got = once(t, SHOW % cu + ";key:cmd+alt+Right;key:f;isadump")
    t.check("and PTX, which needs none, still shown", "PTX: kernels.cu (sm_80)" in got, True)


def test_what_a_build_says(t):
    # nvcc -res-usage in a build's own output: the labels in the open file, though it names no line.
    t.init(INIT)
    cu = cuda(t)
    t.write("Makefile", "app:\n\t@cat '%s'\n" % os.path.join(t.here, "gpu", "code", "kernels.ptxas"))
    got = once(t, "open:%s;frame;buildrun:make app;buildwait;settle;open:%s;isalabels" % (cu, cu))
    t.check("each kernel's counts after its definition", got[-1],
            LABELS)

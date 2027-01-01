"""A shader run live (src/app/appshader.cpp): its picture, compiled again as
its file is saved, the last one that worked kept while the text has an
error, its inputs changed as it runs, and one that hangs or crashes ended
without blit. The compilers are stand-ins that give back tests/shaders'
SPIR-V and Metal, so that the picture itself is drawn by this machine's
Vulkan or Metal; the real ones are tried where they are installed. A GPU is
never really hung, but for one that is the CPU (llvmpipe): elsewhere the
program the shader runs in is stopped, which looks the same to blit.
"""

import os
import re
import shutil
import signal
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import drive  # noqa: E402

MAC = sys.platform == "darwin"
INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\nblit.opt.shader.timeout_ms = %d\n"
FOCUS = "command:Go to the split on the right"
TOP = "key:cmd+Up" if sys.platform == "darwin" else "key:ctrl+Home"  # (a file's, and the page's)
RUN = "command:Run the shader live;shaderwait"

# Every compiler in one: which shader a text is, by a comment in it (or its
# name), whether it has a mistake in it, and the file made.
TOOL = r'''#!PY
import filecmp, os, re, shutil, sys
kept, me, a = "SHADERS", "NAME", sys.argv[1:]
out = a[a.index("-Fo" if me == "dxc" else "--output" if me == "spirv-cross" else "-o") + 1]
if me == "spirv-cross":
    same = [f for f in os.listdir(kept) if f.endswith(".spv") and filecmp.cmp(os.path.join(kept, f), a[-1], False)]
    sys.exit(shutil.copy(os.path.join(kept, same[0][:-4] + ".metal"), out) and 0)
src = a[0] if me == "slangc" else a[-1]
text = open(src).read()
for n, line in enumerate(text.split("\n"), 1):
    given = re.match(r"#line (\d+)$", line)
    if given:
        text = text.split("\n", n)[n]
        first = int(given[1])
        break
else:
    first = 1
for n, line in enumerate(text.split("\n"), first):
    if "lvel" in line:
        col = line.index("lvel") + 1
        print({"glslangValidator": "%s\nERROR: %s:%d:%d: 'lvel' : undeclared identifier \nERROR: 1 compilation errors.  No code generated.\n" % (src, src, n, col),
               "glslc": "%s:%d: error: 'lvel' : undeclared identifier\n1 error generated." % (src, n),
               "dxc": "%s:%d:%d: error: use of undeclared identifier 'lvel'" % (src, n, col),
               "slangc": "%s(%d): error 30015: undefined identifier 'lvel'.\n    %s\n    ^~~~" % (src, n, line)}[me])
        sys.exit(1)
which = re.search(r"shader: (\w+)", text)[1]
if which == "picture":
    which += "-" + a[a.index("-entry") + 1]
shutil.copy(os.path.join(kept, which + (".metal" if "metal" in a else ".spv")), out)
'''


def compilers(t, *names):
    """These, and nothing else of the kind: a PATH of its own."""
    for n in names:
        t.write("bin/" + n, TOOL.replace("PY", sys.executable).replace("SHADERS", os.path.join(t.here, "shaders")).replace("NAME", n), 0o755)
    os.makedirs(t.path("bin"), exist_ok=True)
    return {"PATH": t.path("bin")}


def shader(t, which, mistake=False):
    """One of tests/shaders' as the stand-ins know it."""
    name = which + (".slang" if which == "picture" else ".frag")
    with open(os.path.join(t.here, "shaders", name)) as f:
        text = f.read() + "// shader: %s\n" % which
    return re.sub(r"\blevel\b(?=;| /|,)", "lvel", text, count=1) if mistake else text


def lines(b):
    return b.one("shaderdump").split("|")


def fault(b):
    """What is wrong, and the first mistake."""
    said = lines(b) + [""]
    at = next((i for i, l in enumerate(said) if l.startswith("\u2717 ")), len(said) - 1)
    said += ["", ""]
    return said[at], said[at + 2 if said[at + 1].strip() in ("the last one that worked is shown", "r runs it again") else at + 1].strip()


def value(b, name):
    return next((re.split(r"  +", s.strip())[1] for s in lines(b) if s.strip().startswith(name + " ")), None)


def colour(b, x=0.5, y=0.5):
    return b.one("shaderdump:at:%g,%g" % (x, y))


def near(got, want, by=3):
    """Colours alike: a GPU rounds as it likes."""
    if not re.fullmatch("#[0-9a-f]{6}", got):
        return got
    pairs = [(int(got[i : i + 2], 16), int(want[i : i + 2], 16)) for i in (1, 3, 5)]
    return want if all(abs(a - c) <= by for a, c in pairs) else got


def to(b, name):
    """The cursor on an input's line."""
    at = next(i for i, s in enumerate(lines(b)) if s.strip().startswith(name + " "))
    return FOCUS + ";" + TOP + ";" + "key:Down;" * at


def typed(b, name, text):
    b(to(b, name) + "key:Return;settle;key:cmd+A;text:%s;key:Return;settle;shaderwait" % text)


def png(rows):
    data = b"".join(b"\0" + b"".join(bytes(p) for p in r) for r in rows)
    chunk = lambda k, d: struct.pack(">I", len(d)) + k + d + struct.pack(">I", zlib.crc32(k + d))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", len(rows[0]), len(rows), 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(data)) + chunk(b"IEND", b"")


GLSL = ("glslangValidator", "spirv-cross")


def test_saved_and_broken(t):
    t.init(INIT % 4000)
    p = t.write("look.frag", shader(t, "tint"))
    b = t.blit(p, size="1500x900", env=compilers(t, *GLSL))
    b(RUN)
    first = lines(b)[0].split(" \u00b7 ")
    t.check("what is run, and by what", first[:3], ["look.frag", "GLSL fragment shader main", "glslang, SPIRV-Cross" if MAC else "glslang"])
    t.check("its inputs, as its text starts them", [value(b, n) for n in ("tint", "level", "flip")], ["#ff8000", "1", "off"])
    t.check("its picture", near(colour(b), "#ff8000"), "#ff8000")

    # Saved with a mistake: said, and the last one still there and alive.
    t.write("look.frag", shader(t, "tint", True))
    b("shaderwait:does not compile")
    said = fault(b)
    t.check("the mistake, and what is shown", (said[0], "  the last one that worked is shown" in lines(b)), ("\u2717 it does not compile", True))
    line = [i for i, s in enumerate(shader(t, "tint", True).split("\n"), 1) if "lvel" in s][0]
    t.check("its place", said[1].split("  ")[0].split(":")[0], str(line))
    t.check("what is wrong there", "'lvel' : undeclared identifier" in said[1], True)
    t.check("and in Problems, in the file itself", any("look.frag | >E %d:" % line in s and "lvel" in s for s in b("problemsdump")), True)
    typed(b, "tint", "0, 0, 1")
    t.check("the last one that worked still takes its inputs", near(colour(b), "#0000ff"), "#0000ff")

    # Mended, as another shader: its inputs kept where they are the same.
    typed(b, "level", "0.5")
    t.write("look.frag", shader(t, "green"))
    b("shaderwait:depth;shaderwait")
    t.check("no mistake any more", (fault(b)[0], any("lvel" in s for s in b("problemsdump"))), ("", False))
    t.check("a value set is kept, a new one starts where its text says", (value(b, "level"), value(b, "depth")), ("0.5", "5"))
    t.check("its picture, from the left", (near(colour(b, 0.25), "#008000"), near(colour(b, 0.75), "#808000")), ("#008000", "#808000"))


def test_inputs_changed(t):
    t.init(INIT % 4000)
    b = t.blit(t.write("look.frag", shader(t, "tint")), size="1500x900", env=compilers(t, *GLSL))
    b(RUN)
    b(to(b, "level") + "key:shift+Left;key:shift+Left;key:Left;settle;shaderwait")
    t.check("by keys", value(b, "level"), "0.79")
    t.check("drawn with it", near(colour(b), "#c96500"), "#c96500")
    b("shaderdump:slide:1,0.5;settle;shaderwait")
    t.check("by its slider", abs(float(value(b, "level")) - 0.5) < 0.02, True)
    b("key:x;settle;shaderwait")
    t.check("back to its start", value(b, "level"), "1")
    b("shaderdump:slide:2,0.02;settle;shaderwait")
    t.check("a box ticked", (value(b, "flip"), near(colour(b), "#007fff")), ("on", "#007fff"))
    typed(b, "tint", "#ff0000")
    t.check("a colour typed", (value(b, "tint"), near(colour(b), "#00ffff")), ("#ff0000", "#00ffff"))
    said = " ".join(b(to(b, "tint") + "key:Return;settle;key:cmd+A;text:red;key:Return;finddump;key:Escape"))
    t.check("what is no colour is said", "red is not 3 numbers or a colour like #ff8000" in said, True)


def test_time_and_the_mouse(t):
    t.init(INIT % 4000)
    b = t.blit(t.write("look.frag", shader(t, "moving")), size="1500x900", env=compilers(t, *GLSL))
    b(RUN)
    t.check("blit gives them", [value(b, n) for n in ("resolution", "mouse", "time")], ["automatic"] * 3)
    t.check("it moves", b.one("shaderdump:state"), "moving")
    clock = lambda: float(b.last("wait:20;shaderdump:clock").split()[0])
    was = clock()
    # (With its next frame, however long this machine takes to draw one: a
    # Mac of GitHub's has taken over 300 ms.)
    t.check("its time goes on", drive.wait_for(lambda: clock() > was), True)
    b(FOCUS + ";key:Space;settle;shaderwait")
    held = b.one("shaderdump:clock")
    b("wait:200")
    t.check("paused, it does not", (b.one("shaderdump:state"), b.one("shaderdump:clock")), ("drawn", held))
    t.check("across from the left, down from the top", (near(colour(b, 0, 0), "#000000"), near(colour(b, 0.9999, 0.9999), "#ffff00")), ("#000000", "#ffff00"))
    b("key:r;settle;shaderwait")
    t.check("from its start", b.one("shaderdump:clock").split()[0], "0.000")
    typed(b, "time", "2.5")
    t.check("the time held by hand", value(b, "time"), "2.5")
    b("key:a;settle")
    t.check("and given back", value(b, "time"), "automatic")


def ended_well(t, b, why):
    """Whatever became of the shader, blit goes on: a file is edited."""
    p = t.write("notes.txt", "there\n")
    b("open:" + p + ";" + TOP + ";text:here ;key:cmd+S;settle")
    with open(p) as f:
        t.check(why + ": blit goes on", f.read(), "here there\n")


def test_hung(t):
    t.init(INIT % 1000)
    b = t.blit(t.write("look.frag", shader(t, "tint")), size="1500x900", env=compilers(t, *GLSL))
    b(RUN)
    was = int(b.one("shaderdump:pid"))
    os.kill(was, signal.SIGSTOP)
    b(to(b, "level") + "key:Left;shaderwait:stopped")
    t.check("a frame overdue: said, and stopped", (fault(b)[0], "  r runs it again" in lines(b)), ("\u2717 it drew no frame in 1 s: stopped", True))
    t.check("its last picture is still there", near(colour(b), "#ff8000"), "#ff8000")
    try:
        os.kill(was, 0)
        gone = False
    except ProcessLookupError:
        gone = True
    t.check("its program is gone", gone, True)
    b("key:r;shaderwait:drawn")
    t.check("run again, its values kept", (value(b, "level"), near(colour(b), "#fc7e00")), ("0.99", "#fc7e00"))
    t.check("by another program", int(b.one("shaderdump:pid")) not in (0, was), True)
    os.kill(int(b.one("shaderdump:pid")), signal.SIGKILL)
    b("shaderwait:stopped")
    t.check("a crash is said too", "the GPU's driver failed on it" in fault(b)[0], True)
    t.write("look.frag", shader(t, "green"))
    b("shaderwait:depth;shaderwait")
    t.check("saved, it is run again", near(colour(b, 0.25), "#00fc00"), "#00fc00")
    ended_well(t, b, "hung")


def test_a_real_endless_loop(t):
    t.init(INIT % 1000)
    b = t.blit(t.write("look.frag", shader(t, "endless")), size="1500x900", env=compilers(t, *GLSL))
    b(RUN)
    if "llvmpipe" not in b.one("shaderdump:device"):
        t.skip("the GPU is a real one: it is not hung on purpose")
    t.check("it ends", near(colour(b), "#0000ff"), "#0000ff")
    b(to(b, "forever") + "key:Right;shaderwait:stopped")
    t.check("then it does not", (fault(b)[0], "  r runs it again" in lines(b)), ("\u2717 it drew no frame in 1 s: stopped", True))
    ended_well(t, b, "an endless loop")


def test_the_last_one_that_worked(t):
    """A newer one whose first frame never comes: the one before is run again."""
    t.init(INIT % 1000)
    b = t.blit(t.write("look.frag", shader(t, "tint")), size="1500x900", env=compilers(t, *GLSL))
    b(RUN)
    # (Stopped as the newer one is loaded: the program has it, and answers no more.)
    os.kill(int(b.one("shaderdump:pid")), signal.SIGSTOP)
    t.write("look.frag", shader(t, "green"))
    b("shaderwait:loading")
    os.kill(int(b.one("shaderdump:pid")), signal.SIGKILL)
    b("shaderwait:the last one that worked;shaderwait")
    t.check("the one before is back", ("tint" in "|".join(lines(b)), near(colour(b), "#ff8000")), (True, "#ff8000"))
    t.check("and what became of the newer one is said", fault(b)[0].startswith("\u2717 the GPU's driver failed on it"), True)


def test_other_languages(t):
    t.init(INIT % 4000)
    t.write("two.png", "")
    with open(t.path("two.png"), "wb") as f:
        f.write(png([[(255, 0, 0)] * 2, [(0, 0, 255)] * 2]))
    p = t.write("look.slang", shader(t, "picture"))
    b = t.blit(p, size="1500x900", env=compilers(t, "slangc", "dxc", "glslc", "spirv-cross"))
    b(RUN)
    t.check("Slang", lines(b)[0].split(" \u00b7 ")[1:3], ["Slang fragment shader shown", "slangc"])
    t.check("its inputs, by its own names", (value(b, "gain"), value(b, "image")), ("1", "a checkerboard"))
    typed(b, "image", t.path("two.png"))
    b("shaderwait:two.png;shaderwait")
    t.check("a picture given", (near(colour(b, 0.5, 0.25), "#ff0000"), near(colour(b, 0.5, 0.75), "#0000ff")), ("#ff0000", "#0000ff"))
    b(FOCUS + ";key:e;shaderwait:compute shader ramp;shaderwait")
    t.check("the file's other shader, a compute shader", (near(colour(b, 0, 0), "#000080", 4), near(colour(b, 0.9999, 0.9999), "#ffff80", 4)), ("#000080", "#ffff80"))
    os.remove(t.path("bin/slangc"))  # (on a Mac it goes before DXC: HLSL to Metal in one step)
    for name, tool in (("look.hlsl", "DXC"), ("other.frag", "glslc")):
        text = shader(t, "tint")
        p = t.write(name, text if name.endswith("frag") else "float4 PSMain() : SV_Target { return 1; }\nfloat3 tint; // = 1, 0.5, 0\nfloat level; // = 1\nbool flip;\n// shader: tint\n")
        b("open:" + p + ";" + RUN)
        t.check(tool, near(colour(b), "#ff8000"), "#ff8000")
        t.check(tool + " by name", tool in lines(b)[0], True)
        t.write(name, "float4 PSMain() : SV_Target { return lvel; }\n" if name.endswith("hlsl") else shader(t, "tint", True))
        b("shaderwait:does not compile")
        t.check(tool + "'s mistakes", "undeclared identifier" in fault(b)[1], True)


def test_not_here(t):
    t.init(INIT % 4000)
    b = t.blit(t.write("look.frag", shader(t, "tint")), t.write("a.txt", "text\n"), t.write("up.vert", "void main() { gl_Position = vec4(0); }\n"), size="1500x900", env=compilers(t))
    b("open:" + t.path("look.frag") + ";command:Run the shader live;shaderwait:not on the PATH")
    t.check("a compiler that is not here is named", "GLSL needs glslang (glslangValidator), which is not on the PATH" in fault(b)[0], True)
    compilers(t, *GLSL)
    b(FOCUS + ";key:r;shaderwait:drawn")
    t.check("installed since, it runs", near(colour(b), "#ff8000"), "#ff8000")
    said = " ".join(b("open:" + t.path("a.txt") + ";command:Run the shader live"))
    t.check("what is no shader", "Open a shader first" in said, True)
    b("open:" + t.path("up.vert") + ";command:Run the shader live;shaderwait:vertex shader")
    if not MAC:
        b("open:" + t.write("look.metal", "fragment float4 f() { return 1; }\n") + ";command:Run the shader live;shaderwait:only on a Mac")


def test_metals_own(t):
    if not MAC:
        t.skip("Metal's language is a Mac's")
    t.init(INIT % 4000)
    text = "#include <metal_stdlib>\nusing namespace metal;\nstruct Look { float level; /* */ };\nstruct Given { float2 uv; };\nfragment float4 shade(Given in [[stage_in]], constant Look& look [[buffer(0)]]) {\n    return float4(in.uv, look.level, 1);\n}\n"
    p = t.write("look.metal", text)
    b = t.blit(p, size="1500x900", env=compilers(t))
    b(RUN)
    t.check("no compiler but the system's", (value(b, "level"), near(colour(b, 0.9999, 0), "#ff00ff", 4)), ("1", "#ff00ff"))
    t.write("look.metal", text.replace("look.level", "look.lvel"))
    b("shaderwait:does not compile")
    t.check("its mistake and its place", (fault(b)[1].split(":")[0], "lvel" in fault(b)[1]), ("6", True))


TOY = """void mainImage(out vec4 colour, in vec2 at) {
    vec2 uv = at / iResolution.xy;
    colour = vec4(uv, iTime * 0. + 1., 1.);
}
"""


def test_the_real_compilers(t):
    for n in GLSL if MAC else GLSL[:1]:
        t.tool(n)
    t.init(INIT % 4000)
    b = t.blit(t.write("toy.glsl", TOY), size="1500x900")
    b(RUN)
    t.check("a Shadertoy shader: its y goes up", (near(colour(b, 0, 0), "#00ffff", 4), near(colour(b, 0.9999, 0.9999), "#ff00ff", 4)), ("#00ffff", "#ff00ff"))
    t.write("toy.glsl", TOY.replace("iTime * 0.", "iTme"))
    b("shaderwait:does not compile")
    t.check("its mistake, on its own line", (fault(b)[1].split(":")[0], "iTme" in fault(b)[1]), ("3", True))
    t.write("toy.glsl", "uniform float gain; // [0, 2] = 0.5\nvarying vec2 uv;\nvoid main() { gl_FragColor = vec4(gain, 0, 0, 1); }\n")
    b("shaderwait:gain;shaderwait")
    t.check("one written for OpenGL ES 2", near(colour(b), "#800000"), "#800000")


def test_the_real_slangc(t):
    t.tool("slangc")
    t.init(INIT % 4000)
    b = t.blit(t.write("look.slang", shader(t, "picture").replace("0..2 = 1", "0..2 = 2")), size="1500x900")
    b(RUN)
    t.check("its own name for the input", value(b, "gain"), "2")
    b(FOCUS + ";key:e;shaderwait:compute shader ramp;shaderwait")
    t.check("its compute shader", near(colour(b, 0.9999, 0), "#ff00ff", 4), "#ff00ff")


HLSL = """cbuffer Look : register(b0) {
    float gain;  // [0, 2] = 2
    float3 tint; // = 0.5, 0.25, 0
};
Texture2D image : register(t0);
SamplerState near : register(s0);
float4 PSMain(float4 at : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
    return float4(image.Sample(near, uv).rgb * tint.b + tint * gain, 1);
}
"""


def test_the_real_hlsl_compilers(t):
    """Each on a PATH of its own, where it is installed."""
    here = [(tool, name) for tool, name in (("dxc", "DXC"), ("slangc", "slangc"), ("glslangValidator", "glslang")) if shutil.which(tool)]
    if not here or MAC and not shutil.which("spirv-cross"):
        t.skip("no HLSL compiler on %s" % t.machine)
    t.init(INIT % 4000)
    for tool, name in here:
        for p in (tool, "spirv-cross"):
            if shutil.which(p):
                os.makedirs(t.path(tool), exist_ok=True)
                os.symlink(os.path.realpath(shutil.which(p)), t.path(tool, p))
        b = t.blit(t.write("look.hlsl", HLSL), size="1500x900", env={"PATH": t.path(tool)})
        b(RUN)
        t.check(name, (name in lines(b)[0], value(b, "gain"), value(b, "image"), near(colour(b), "#ff8000")), (True, "2", "a checkerboard", "#ff8000"))
        t.write("look.hlsl", HLSL.replace("* gain", "* gian"))
        b("shaderwait:does not compile")
        t.check(name + "'s mistake, in its place", (fault(b)[1].split(":")[0].split("  ")[0], "gian" in fault(b)[1]), ("8", True))
        b.close()

"""Graphics captures and AMD GPU profiles (src/app/appgraphics.cpp, apptrace.cpp):
a RenderDoc capture's draws and the state at each, its folds, its pictures,
its shaders and resources, all without a GPU or RenderDoc; OpenGL's and
Direct3D's; an RGP profile on a timeline, alone and out of a capture; files
that cannot be read. The files are tests/graphics's; what is read out of
them is tests/gfxframe_test.cpp's and tests/rgpfile_test.cpp's.
"""

import os
import shutil
import struct

INIT = "blit.opt.lsp.enabled = false\nblit.opt.git.enabled = false\nblit.opt.editor.modal = false\n"
FILES = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "graphics")


def files(t, *names):
    t.init(INIT)
    os.makedirs(t.path("g"), exist_ok=True)
    for n in names:
        shutil.copy(os.path.join(FILES, n), t.path("g", n))
    return t.write("a.txt", "text\n")


def opened(t, name, *more):
    b = t.blit(files(t, name, *more), size="1600x1000", env={"PATH": t.path("bin")})
    b("open:" + t.path("g", name) + ";graphicswait")
    return b


def page(b, script=""):
    """The tab in front: the line its cursor is on, its lines, and what was copied."""
    rows = b(script + ";graphicswait;graphicsdump")[-1].split("|")  # (after what was said on the way)
    lines = rows[1:-1]
    return lines, rows[-1].strip()


def tabs(b):
    return b.one("dump:tabs")


def test_a_capture(t):
    b = opened(t, "frame.rdc")
    lines, _ = page(b)
    t.check("what it is", lines[0], "frame.rdc  Vulkan, captured with RenderDoc 1.47, 116 calls")
    t.check("the frame", [l.strip() for l in lines[4:9]], ["\u25be Frame  4 draws, 1 dispatch, 1 copy, in 2 passes", "\u25be Command buffer 165  5 draws", "\u25be Shadows  1 draw", "\u25be Render pass 148  1 draw", "1  vkCmdDrawIndexed  3 indices \u00d7 1"])
    state, _ = page(b, "key:Return")
    t.check("the first draw's state beside it", (state[0], "    Attachment 0  Shadow map  (64 \u00d7 64 D32_SFLOAT), load: CLEAR, store: STORE" in [l[2:] for l in state]), ("vkCmdDrawIndexed  3 indices \u00d7 1", True))
    state, _ = page(b, "key:];key:]")
    t.check("the third's, stepped to from there", "      Vertex shader  scene.vert  (1.3 KB), main" in state, True)
    t.check("what it reads", [l.strip() for l in state if "SAMPLER" in l], ["Binding 0  COMBINED_IMAGE_SAMPLER  Checker  (64 \u00d7 64 R8G8B8A8_UNORM), Sampler 137"])
    state, _ = page(b, "key:[")
    t.check("and back", state[0], "vkCmdDrawIndexed  6 indices \u00d7 1")


def test_folds_and_resources(t):
    b = opened(t, "frame.rdc")
    lines, _ = page(b, "key:z;key:shift+M")
    t.check("all shut but for the page's parts", [l.strip() for l in lines[4:10]], ["\u25be Frame  4 draws, 1 dispatch, 1 copy, in 2 passes", "\u25b8 Command buffer 165  5 draws", "vkQueuePresentKHR  Image 96", "\u25be Resources  44", "\u25b8 Buffer  2", "\u25b8 Command buffer  1"])
    lines, _ = page(b, "graphicsdump:Buffer  2;key:Return")
    t.check("a kind's, opened", [l.strip() for l in lines[8:11]], ["\u25be Buffer  2", "Shapes  112 B", "Shapes' indices  18 B"])
    lines, _ = page(b, "key:Return")
    t.check("and shut", lines[9].strip(), "\u25b8 Command buffer  1")
    lines, _ = page(b, "key:z;key:o;graphicsdump:Shapes  112 B;key:z;key:c")
    t.check("the one it is in shut from in it", lines[9].strip(), "\u25b8 Command buffer  1")
    state, copied = page(b, "key:z;key:shift+R;graphicsdump:Shapes  112 B;graphicswait;key:y;key:y;key:Return")
    t.check("a buffer's own page, and its value copied", (state[0], state[1].strip(), copied), ("Shapes  Buffer 113, 112 B", "\u25be Made by vkCreateBuffer", "copied: 112 B"))
    t.check("the draws that use it lead to them", any("vkCmdDrawIndexed" in l for l in state), True)
    b("graphicsdump:vkCmdBindVertexBuffers;key:Return;graphicswait")
    state, _ = page(b)
    t.check("one of them gone to", state[0].split("  ")[0], "vkCmdDrawIndexed")
    state, _ = page(b, "key:Backspace")
    t.check("and back to the buffer", state[0], "Shapes  Buffer 113, 112 B")


def test_pictures(t):
    b = opened(t, "frame.rdc")
    state = page(b, "key:];key:Return")[0]
    t.check("the target's picture, and the texture's", [state[i - 1].strip() for i, l in enumerate(state) if l == "[picture]"], ["Picture, as the frame started", "Checker, as the frame started"])
    b("graphicsdump:Attachment 0;key:p;graphicswait;settle")
    t.check("the picture alone", "Picture.png*" in tabs(b), True)
    b = opened(t, "frame.rdc")
    b("key:Return;graphicsdump:Attachment 0;key:p;graphicswait;settle")
    t.check("a depth's numbers", "Shadow map.npy*" in tabs(b), True)


def test_shaders(t):
    b = opened(t, "frame.rdc")
    said = b.one("key:];key:Return;graphicsdump:Vertex shader;key:s;graphicswait;settle")
    t.check("without SPIR-V Tools: its bytes, and why", ("scene.vert.spv" in tabs(b), "spirv-dis is not installed on %s (SPIR-V Tools)" % t.machine in said), (True, True))
    # A stand-in: what it was given is a module.
    t.write("bin/spirv-dis", "#!/bin/sh\nPATH=/usr/bin:/bin\n[ \"$(od -An -tx1 | head -1 | tr -d ' ' | cut -c1-8)\" = 03022307 ] && echo '; SPIR-V, taken apart'\n", 0o755)
    b = opened(t, "frame.rdc")
    b("key:];key:Return;graphicsdump:Vertex shader;key:s;graphicswait;settle")
    t.check("with them: taken apart", "; SPIR-V, taken apart" in b.one("docdump:2"), True)
    b = opened(t, "glframe.rdc")
    b("graphicsdump:Shader;key:Return;key:Down;graphicswait;key:s;graphicswait;settle")
    t.check("OpenGL's: its own text", ("scene.vert*" in tabs(b), "#version" in b.one("docdump:3")), (True, True))


def test_other_apis(t):
    b = opened(t, "d3d11.zip.xml", "d3d11.zip")
    lines, _ = page(b)
    t.check("Direct3D 11, from RenderDoc's XML", lines[0].split("  ")[1].split(",")[0], "D3D11")
    state = page(b, "key:Return")[0]
    t.check("its texture, through its view", any("Bricks  (8 \u00d7 8 R8G8B8A8_UNORM)" in l for l in state), True)
    state = page(b, "graphicsdump:PS Set shader resources;key:Down;key:Down;key:m")[0]
    t.check("its next level", [l.strip() for l in state if l.strip().startswith("Bricks, as")], ["Bricks, as the frame started, level 1 of 0 to 1"])
    b = opened(t, "d3d12.zip.xml", "d3d12.zip")
    lines, _ = page(b)
    t.check("Direct3D 12's lists, as they were given to the queue", [l.strip() for l in lines[1:6]], ["\u25be Frame  2 draws", "\u25be Graphics command list 41  1 draw", "1  DrawInstanced  6 vertices \u00d7 2", "\u25be Graphics command list 40  1 draw", "2  DrawInstanced  3 vertices \u00d7 2"])


def test_the_command_and_another_machine(t):
    b = t.blit(files(t, "frame.rdc"), size="1600x1000")
    b("command:Open a graphics capture\u2026;key:cmd+A;text:" + t.path("g", "frame.rdc") + ";key:Return;settle;graphicswait")
    t.check("by the command", page(b)[0][0].split("  ")[0], "frame.rdc")
    t.env["BLIT_SSH"] = os.path.join(t.here, "fake-ssh.sh")
    t.env["BLIT_FAKE_HOME"] = t.path("g")
    b = t.blit("ssh://box" + t.path("g", "frame.rdc"), size="1600x1000")
    b("remotewait;settle;graphicswait")
    t.check("on another machine", page(b)[0][0].split("  ")[0], "frame.rdc")


def with_profile(capture, profile):
    """A capture with an AMD profile in it, as RenderDoc keeps one: a section of its own after the frame's."""
    name = b"amd/rgp/profile\0"
    return capture + struct.pack("<B3xIQQQII", 0, 6, len(profile), len(profile), 1, 0, len(name)) + name + profile


def test_an_rgp_profile(t):
    b = t.blit(files(t, "frame.rgp", "frame.rdc", "kernel-gfx9.rgp", "gfx10.rgp"), size="1600x1000")
    rows = b("open:" + t.path("g", "frame.rgp") + ";tracewait;frame;tracedump")
    t.check("what it is", rows[1].strip(), "Vulkan frame \u00b7 NAVI31, gfx11  AMD RGP profile \u00b7 324 clocks \u00b7 10 spans \u00b7 2 dispatches \u00b7 12 markers")
    t.check("its lanes", [n for n in ("Passes", "Pipelines", "Barriers", "Shader engine 0", "Waves at once", "WGP 0 SIMD 0") if any(l.strip(" \u25be").startswith(n) for l in rows)], ["Passes", "Pipelines", "Barriers", "Shader engine 0", "Waves at once", "WGP 0 SIMD 0"])
    b("command:Show where the GPU's waves waited;settle")
    t.check("where its waves waited", ("Docs: GPU waits: frame.rgp*" in tabs(b), "2 draws and dispatches ran as 10 waves" in b.one("docdump:8")), (True, True))
    rows = b("open:" + t.path("g", "kernel-gfx9.rgp") + ";tracewait;frame;tracedump")
    t.check("a real one", (rows[1].strip().split("  ")[0], any("r_32_32_16_2" in l for l in rows)), ("kernel-gfx9.rgp \u00b7 MI350X, gfx9", True))
    rows = b("open:" + t.path("g", "gfx10.rgp") + ";tracewait;frame;tracedump")
    t.check("one whose waves aren't read: its queue", (any("Graphics q" in l for l in rows), "2.501 ms" in rows[2]), (True, True))
    with open(os.path.join(FILES, "frame.rdc"), "rb") as c, open(os.path.join(FILES, "frame.rgp"), "rb") as p, open(t.path("g", "both.rdc"), "wb") as f:
        f.write(with_profile(c.read(), p.read()))
    b("open:" + t.path("g", "both.rdc") + ";graphicswait")
    rows = b("key:a;tracewait;frame;tracedump")
    t.check("the one in a capture", (rows[0], rows[1].strip().startswith("Vulkan frame \u00b7 NAVI31")), ("Trace: both.rdc", True))


def test_what_cannot_be_read(t):
    b = opened(t, "frame.rdc")
    t.check("no profile in it", b.one("key:a"), "blit: The capture has no AMD profile")
    with open(os.path.join(FILES, "frame.rdc"), "rb") as f:
        whole = f.read()
    for name, data, why in (("cut.rdc", whole[:9000], "the capture is cut short"), ("text.rdc", b"not a capture\n", "it is not a RenderDoc capture"), ("cut.rgp", b"B00P\1\0\0\0", "not a Radeon GPU Profiler file")):
        with open(t.path("g", name), "wb") as f:
            f.write(data)
        said = b.one("open:" + t.path("g", name) + ";graphicswait;tracewait;settle")
        t.check(name + ": why not", why in said or said, True)

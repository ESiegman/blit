"""Languages, through the editor: which language a file is (its ending, its
whole name or a pattern of names, a #! line), what init.lua can say of
one (a `parser` alias, `comment`, `filenames`, a display `name`, and a
server's `language_id`), and the languages built in beside C++ and
Python: their names in the status bar, what gc makes a comment with,
their servers, and their colours. The colours are looked at only where
the grammars are installed in the data folder blit uses (with the
environment this runs in); the rest runs with a scratch one.
"""

import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import drive  # noqa: E402

OFF = "blit.opt.git.enabled = false\nblit.opt.editor.restore = false"
GRAMMARS = """blit.opt.syntax.grammars.ldc = { parser = "c", extensions = { "ld" }, name = "Linker script (C)" }
blit.opt.syntax.grammars.kc = { filenames = { "Kconfig", "*_defconfig" }, comment = "#" }
blit.opt.syntax.grammars.blk = { parser = "c", extensions = { "blk" }, comment = "/* %s */" }"""


def fake(t):
    f = os.path.join(os.path.dirname(t.binary), "blit_fakelsp")
    if not os.access(f, os.X_OK):
        raise AssertionError("langs: no %s" % f)
    return f


def setup(t):
    """The work folder, a scratch data folder (no grammars), init.lua's;
    and what init.lua can say of languages (own.lua)."""
    t.real_data = os.environ.get("XDG_DATA_HOME", "")
    os.makedirs(t.path("work"), exist_ok=True)
    os.makedirs(t.path("data"), exist_ok=True)
    os.makedirs(t.path("bin"), exist_ok=True)
    t.init(OFF + "\nblit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\n")
    t.write("work/link.ld", "SECTIONS\n{\n  .text : { *(.text*) } > FLASH\n}\n")
    t.write("work/main.c", "int x;\n")
    t.write("work/Kconfig", 'config FOO\n\tbool "foo"\n')
    t.write("work/board_defconfig", "CONFIG_FOO=y\n")
    t.write("work/defconfig.txt", "CONFIG_FOO=y\n")
    return t.write("own.lua", OFF + "\nblit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\n" + GRAMMARS + "\n")


def run(t, script, file, init=None):
    """The last line the run printed, in a scratch data folder (no
    grammars), the test's folder written ~ and "blit: " left off. init, if
    given, is the init.lua (a path) for this run only."""
    e = {"XDG_DATA_HOME": t.path("data")}
    if init:
        e["BLIT_INIT"] = init
    out = t.once("workdir:%s;frame;%s" % (t.path("work"), script), file, size="1600x700", env=e)
    last = out[-1].replace(t.dir, "~") if out else ""
    return re.sub(r"^blit: ", "", last)


def language(t, file, init=None):
    """The language blit takes the file to be ("" for plain text)."""
    return run(t, "lua:print('[' .. (blit.info(0).language or '') .. ']')", file, init=init)


def blit_cmd(t, args, env):
    """blit run for an answer (--grammars, --info), as the shell suite ran it."""
    e = dict(t.env)
    e.update(env)
    return subprocess.run([t.binary] + args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=e, text=True).stdout


def logged(t, path, n):
    """The fake server's log, once it has n lines (the server writes a line as it is told of each)."""
    def lines():
        try:
            with open(path) as f:
                return f.read().splitlines()
        except OSError:
            return []

    drive.wait_for(lambda: len(lines()) >= n)
    return "".join(l + " " for l in sorted(lines()))


def test_what_init_lua_can_say(t):
    own = setup(t)
    W = t.path("work")
    t.check("filenames: a whole name", language(t, W + "/Kconfig", own), "[kc]")
    t.check("filenames: a pattern of names", language(t, W + "/board_defconfig", own), "[kc]")
    t.check("a name the pattern does not fit is not that language", language(t, W + "/defconfig.txt", own), "[]")
    t.check("an alias's display name in the status bar", run(t, "statusdump", W + "/link.ld", own), "link.ld | Ln 1, Col 1 Spaces: 2 LF Linker script (C) (no colours)")
    t.check(
        "and in the list of languages, to choose for a file",
        run(t, "statusclick:C;text:linker script (c);key:Return;frame;statusdump", W + "/main.c", own),
        "main.c | Ln 1, Col 1 Spaces: 4 LF Linker script (C) (no colours)",
    )
    t.check("a language with no name of its own: its key, with a capital", run(t, "statusdump", W + "/Kconfig", own), "Kconfig | Ln 1, Col 1 Tabs LF Kc (no colours)")


def test_gc_from_init_lua(t):
    # gc: the language's comment from init.lua, both ends of it, or what the
    # language whose grammar an alias uses has.
    setup(t)
    W = t.path("work")
    vim = t.write("vim.lua", OFF + "\nblit.opt.lsp.enabled = false\nblit.opt.editor.modal = true\n" + GRAMMARS + "\n")
    t.write("work/thing.blk", "one\n")
    t.check("gc with the comment init.lua gives", run(t, "text:g;text:c;text:c;vimdump", W + "/Kconfig", vim), "NORMAL |  | 1:1 | # config FOO")
    t.check("both ends of it", run(t, "text:g;text:c;text:c;vimdump", W + "/thing.blk", vim), "NORMAL |  | 1:1 | /* one */")
    t.check("an alias with none: its grammar's language's", run(t, "text:g;text:c;text:c;vimdump", W + "/link.ld", vim), "NORMAL |  | 1:1 | // SECTIONS")


def test_an_alias_has_no_server(t):
    # An alias has no server of the language whose grammar it uses: a server
    # for C takes main.c and not link.ld.
    setup(t)
    W = t.path("work")
    f = fake(t)
    log = t.path("opened")
    servers = t.write(
        "servers.lua",
        OFF
        + "\n"
        + """blit.opt.lsp.servers.fakec = { command = { "%(f)s", "--opened", "%(log)s", "--name", "c" }, languages = { "c" }, roots = { ".root" } }
blit.opt.lsp.servers.fakecu = { command = { "%(f)s", "--opened", "%(log)s", "--name", "cu" }, languages = { "cu", "cuh" }, roots = { ".root" }, language_id = { cu = "cuda-cpp" } }
blit.opt.lsp.servers.fakeany = { command = { "%(f)s", "--opened", "%(log)s", "--name", "any" }, languages = { "anyl" }, roots = { ".root" }, language_id = "plain-text" }
blit.opt.syntax.grammars.ldc = { parser = "c", extensions = { "ld" } }
blit.opt.syntax.grammars.cu = { extensions = { "cu" } }
blit.opt.syntax.grammars.cuh = { extensions = { "cuh" } }
blit.opt.syntax.grammars.anyl = { extensions = { "any" } }
"""
        % {"f": f, "log": log},
    )
    t.write("work/.root", "")
    t.write("work/k.cu", "__global__ void k() {}\n")
    t.write("work/k.cuh", "#pragma once\n")
    t.write("work/x.any", "words\n")
    got = blit_cmd(t, ["--grammars"], {"XDG_DATA_HOME": t.path("data"), "BLIT_INIT": servers})
    got = "".join(re.sub(r" +", " ", l) for l in got.split("\n") if l.startswith("  ldc "))
    t.check("an alias's grammar is the one it names", got, " ldc the c grammar")
    t.check("an alias gets no server of its grammar's language", run(t, "lspsettle;open:%s/link.ld;lspsettle;lspdump" % W, W + "/main.c", servers), "fakec work 1 | main.c+ link.ld- | front not followed 0")
    if os.path.exists(log):
        os.remove(log)
    # (The blit kept while the servers write down what they were told: each file as it opens.)
    b = t.blit(W + "/k.cu", size="1600x700", env={"XDG_DATA_HOME": t.path("data"), "BLIT_INIT": servers})
    b("workdir:%s;frame;lspsettle;open:%s/k.cuh;lspsettle;open:%s/x.any;lspsettle;open:%s/main.c;lspsettle;lspdump" % (W, W, W, W))
    t.check("language_id: by language, the protocol's name; blit's for the others; or one for every language", logged(t, log, 4), "c main.c cuda-cpp k.cu cuh k.cuh plain-text x.any ")


def test_objective_c(t):
    setup(t)
    W = t.path("work")
    t.write("work/a.m", "int main() {}\n")
    t.write("work/a.mm", "int main() {}\n")
    t.check(".m is C to blit (and clangd)", language(t, W + "/a.m"), "[c]")
    t.check(".mm is C++", language(t, W + "/a.mm"), "[cpp]")


def built(t):
    """Hardware, shaders, CUDA and firmware's files: a small file of each, with
    a comment, words the language keeps and a number."""
    own = setup(t)
    B = "work/built/"
    t.write(B + "top.sv", "// counter\nmodule top(input logic clk, output logic [7:0] q);\n  always_ff @(posedge clk) q <= q + 8'd1;\nendmodule\n")
    t.write(B + "add.v", "// adder\nmodule add(input a, b, output y);\n  assign y = a ^ b;\nendmodule\n")
    t.write(B + "count.vhd", "-- counter\nlibrary ieee;\nuse ieee.std_logic_1164.all;\nentity count is\n  port (clk : in std_logic; q : out integer);\nend entity;\n"
            "architecture rtl of count is\nbegin\n  q <= 42;\nend architecture;\n")
    t.write(B + "cnt.veryl", "/// counter\npub module Cnt (\n    clk: input  clock   ,\n    q  : output logic<8>,\n) {\n    always_ff (clk) {\n        q += 1;\n    }\n}\n")
    t.write(B + "Cnt.scala", "// counter\nimport spinal.core._\ncase class Cnt() extends Component {\n  val q = Reg(UInt(8 bits)) init 0\n  q := q + 1\n}\n")
    t.write(B + "build.tcl", '# build\nset top counter\nproc run {n} {\n  puts "step $n"\n  return [expr {$n + 1}]\n}\n')
    t.write(B + "pins.xdc", "# clock\ncreate_clock -period 10.000 [get_ports clk]\n")
    t.write(B + "timing.sdc", "# clock\ncreate_clock -name clk -period 5 [get_ports clk]\n")
    t.write(B + "fill.frag", "#version 450\n// a colour\nlayout(location = 0) out vec4 color;\nvoid main() {\n  color = vec4(1.0, 0.5, 0.0, 1.0);\n}\n")
    t.write(B + "fill.hlsl", "// a colour\nfloat4 main(float4 p : SV_Position) : SV_Target {\n  return float4(1.0, 0.5, 0.0, 1.0);\n}\n")
    t.write(B + "fill.wgsl", "// a colour\n@fragment\nfn main() -> @location(0) vec4<f32> {\n  return vec4<f32>(1.0, 0.5, 0.0, 1.0);\n}\n")
    t.write(B + "fill.slang", "// a colour\nstruct Params { float scale; };\nfloat4 fill(Params p) {\n  return float4(p.scale, 0.5, 0.0, 1.0);\n}\n")
    t.write(B + "fill.metal", "// a colour\n#include <metal_stdlib>\nusing namespace metal;\nfragment float4 fill() {\n  return float4(1.0, 0.5, 0.0, 1.0);\n}\n")
    t.write(B + "add.cu", "// one more each\n__global__ void add(int* x) {\n  x[threadIdx.x] += 1;\n}\n")
    t.write(B + "start.S", "/* reset */\n.global _start\n_start:\n  li a0, 42\n  j _start\n")
    t.write(B + "link.ld", "/* memory */\nMEMORY\n{\n  FLASH (rx) : ORIGIN = 0x08000000, LENGTH = 64K\n}\nSECTIONS\n{\n  .text : { *(.text*) } > FLASH\n}\n")
    t.write(B + "board.dts", '// board\n/dts-v1/;\n/ {\n  model = "test";\n  leds {\n    compatible = "gpio-leds";\n  };\n};\n')
    t.write(B + "Kconfig", '# options\nconfig BLINK_GPIO\n\tint "Blink GPIO"\n\tdefault 5\n')
    t.write(B + "sdkconfig", "CONFIG_BLINK_GPIO=5\n")
    t.write(B + "app.js", "// a script\nconst n = 42;\nfunction greet(who) {\n  return `hello ${who}`;\n}\n")
    t.write(B + "app.ts", "// typed\ninterface Point { x: number }\nconst p: Point = <Point>{ x: 42 };\nexport function far(at: Point): boolean { return at.x > 10; }\n")
    t.write(B + "App.tsx", '// a component\nexport function App(props: { n: number }) {\n  return <div className="app">{props.n + 1}</div>;\n}\n')
    t.write(B + "View.jsx", '// a component\nexport const View = () => <span title="a">text</span>;\n')
    return t.path("work/built"), own


def test_which_language_built_in(t):
    # Which language each file is, by its ending or its name.
    B, own = built(t)
    got = ""
    for f in (
        "top.sv x.svh add.v x.vh count.vhd x.vhdl x.vho cnt.veryl Cnt.scala build.sbt x.sc build.mill build.tcl x.tk pins.xdc timing.sdc x.glsl x.vert fill.frag x.comp x.geom x.tesc x.tese x.mesh x.task x.rgen "
        "fill.hlsl x.hlsli x.fx fill.wgsl fill.slang fill.metal add.cu x.cuh start.S x.s x.asm link.ld x.lds board.dts x.dtsi x.overlay "
        "Kconfig Kconfig.projbuild sdkconfig sdkconfig.defaults defconfig nrf52_defconfig "
        "app.js x.mjs x.cjs View.jsx app.ts x.mts x.d.cts App.tsx"
    ).split():
        if not os.path.exists(os.path.join(B, f)):
            t.write("work/built/" + f, "x\n")
        got += " " + f + language(t, os.path.join(B, f))
    t.check("each ending and name", got, ' top.sv[systemverilog] x.svh[systemverilog] add.v[verilog] x.vh[verilog] count.vhd[vhdl] x.vhdl[vhdl] x.vho[vhdl] cnt.veryl[veryl] Cnt.scala[scala] build.sbt[scala] x.sc[scala] build.mill[scala] build.tcl[tcl] x.tk[tcl] pins.xdc[tcl] timing.sdc[tcl] x.glsl[glsl] x.vert[glsl] fill.frag[glsl] x.comp[glsl] x.geom[glsl] x.tesc[glsl] x.tese[glsl] x.mesh[glsl] x.task[glsl] x.rgen[glsl] fill.hlsl[hlsl] x.hlsli[hlsl] x.fx[hlsl] fill.wgsl[wgsl] fill.slang[slang] fill.metal[metal] add.cu[cuda] x.cuh[cuda] start.S[asm] x.s[asm] x.asm[asm] link.ld[linkerscript] x.lds[linkerscript] board.dts[devicetree] x.dtsi[devicetree] x.overlay[devicetree] Kconfig[kconfig] Kconfig.projbuild[kconfig] sdkconfig[kconfig] sdkconfig.defaults[kconfig] defconfig[kconfig] nrf52_defconfig[kconfig] app.js[javascript] x.mjs[javascript] x.cjs[javascript] View.jsx[javascript] app.ts[typescript] x.mts[typescript] x.d.cts[typescript] App.tsx[tsx]')
    t.write("work/built/script", "#!/usr/bin/env tclsh\nputs hi\n")
    t.check("a #! line for tclsh: Tcl", language(t, B + "/script"), "[tcl]")
    t.write("work/built/script", "#!/usr/bin/env node\nconsole.log(1)\n")
    t.check("and for Node: JavaScript", language(t, B + "/script"), "[javascript]")
    t.check("init.lua's endings still win over the built-in ones", language(t, t.path("work/link.ld"), own), "[ldc]")


def test_names_in_the_status_bar(t):
    # Their names in the status bar (no grammar is installed in the scratch data folder).
    B, _ = built(t)
    got = ""
    for f in "top.sv add.v count.vhd cnt.veryl Cnt.scala build.tcl fill.frag fill.hlsl fill.wgsl fill.slang fill.metal add.cu start.S link.ld board.dts Kconfig app.js app.ts App.tsx".split():
        line = run(t, "statusdump", os.path.join(B, f))
        got += ";" + (line[line.rfind(" LF ") + 4 :] if " LF " in line else line)
    t.check("each one's name in the status bar", got, ';SystemVerilog (no colours);Verilog (no colours);VHDL (no colours);Veryl (no colours);Scala (no colours);Tcl (no colours);GLSL (no colours);HLSL (no colours);WGSL (no colours);Slang (no colours);Metal (no colours);CUDA (no colours);Assembly (no colours);Linker script (no colours);Devicetree (no colours);Kconfig (no colours);JavaScript (no colours);TypeScript (no colours);TSX (no colours)')


def test_gc_in_each(t):
    # What gc makes a comment with, in each.
    B, _ = built(t)
    modal = t.write("modal.lua", OFF + "\nblit.opt.lsp.enabled = false\nblit.opt.editor.modal = true\n")
    got = ""
    for f in "top.sv add.v count.vhd cnt.veryl Cnt.scala build.tcl pins.xdc fill.frag fill.hlsl fill.wgsl fill.slang fill.metal add.cu start.S link.ld board.dts Kconfig sdkconfig app.js app.ts App.tsx".split():
        line = run(t, "text:j;text:g;text:c;text:c;vimdump", os.path.join(B, f), modal)
        got += ";" + (line[line.rfind(" | ") + 3 :] if " | " in line else line)
    t.check("gc in each", got, ';// module top(input logic clk, output logic [7:0] q);;// module add(input a, b, output y);;-- library ieee;;// pub module Cnt (;// import spinal.core._;# set top counter;# create_clock -period 10.000 [get_ports clk];a colour;// float4 main(float4 p : SV_Position) : SV_Target {;// @fragment;// struct Params { float scale; };;// #include <metal_stdlib>;// __global__ void add(int* x) {;/* .global _start */;/* MEMORY */;// /dts-v1/;;# config BLINK_GPIO;# CONFIG_BLINK_GPIO=5;// const n = 42;;// interface Point { x: number };// export function App(props: { n: number }) {')


def test_servers(t):
    # The servers: an alias has none of the language whose grammar it uses
    # (Verilog's own, here none; Metal none of C++'s) ...
    B, _ = built(t)
    f = fake(t)
    alias = t.write(
        "alias.lua",
        OFF
        + "\n"
        + """blit.opt.lsp.servers.fakesv = { command = { "%(f)s", "--name", "sv" }, languages = { "systemverilog" }, roots = { ".root" } }
blit.opt.lsp.servers.fakecpp = { command = { "%(f)s", "--name", "cpp" }, languages = { "cpp" }, roots = { ".root" } }
blit.opt.lsp.servers.verible = { enabled = false }
blit.opt.lsp.servers["slang-server"] = { enabled = false }
"""
        % {"f": f},
    )
    t.write("work/built/.root", "")
    t.write("work/built/main.cpp", "int main() {}\n")
    t.check(
        "Verilog and Metal: no server of SystemVerilog's or C++'s",
        run(t, "lspsettle;open:%s/add.v;open:%s/main.cpp;open:%s/fill.metal;lspsettle;lspdump" % (B, B, B), B + "/top.sv", alias),
        "fakecpp built 1; fakesv built 1 | top.sv+ add.v- main.cpp+ fill.metal- | front not followed 0",
    )
    # ... and the presets, each the first of its language's on PATH (stand-ins here).
    on = t.write("on.lua", OFF + "\n")
    for p in ("verible-verilog-ls", "vhdl_ls", "veryl-ls", "metals", "glsl_analyzer", "wgsl-analyzer", "shader-language-server", "slangd", "dts-lsp", "clangd"):
        t.write("bin/" + p, "#!/bin/sh\nexit 0\n", 0o755)
    # (A home of its own: blit looks for servers in ~/.local/bin, ~/.cargo/bin
    # and the like too, where this machine's own may be.)
    os.makedirs(t.path("home"), exist_ok=True)
    env = {"HOME": t.path("home"), "PATH": t.path("bin") + ":/usr/bin:/bin", "XDG_DATA_HOME": t.path("data"), "BLIT_INIT": on}

    def server(name):
        info = subprocess.run([t.binary, "--info", os.path.join(B, name)], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, env=dict(t.env, **env), text=True).stdout
        return "".join(re.sub(r"  \(.*", "", l[len(re.match(r"lsp +", l).group(0)) :]) + "\n" for l in info.split("\n") if re.match(r"lsp +", l)).rstrip("\n")

    got = ""
    for name in "top.sv add.v count.vhd cnt.veryl Cnt.scala fill.frag fill.wgsl fill.hlsl fill.slang board.dts add.cu fill.metal build.tcl Kconfig".split():
        got += ";%s %s" % (name, server(name))
    t.check("the server presets", got, ';top.sv verible;add.v verible;count.vhd vhdl_ls;cnt.veryl veryl-ls;Cnt.scala metals;fill.frag glsl_analyzer;fill.wgsl wgsl-analyzer;fill.hlsl shader-language-server;fill.slang slangd;board.dts dts-lsp;add.cu clangd;fill.metal no language server installed for metal;build.tcl no language server installed for tcl;Kconfig no language server installed for kconfig')
    os.remove(t.path("bin/glsl_analyzer"))
    t.check("GLSL without glsl_analyzer: the server for three", server("fill.frag"), "shader-language-server")
    # clangd tells CUDA's files by the name VS Code gives the language.
    log = t.path("opened")
    clangd = t.write("clangd.lua", OFF + "\n" + 'blit.opt.lsp.servers.clangd = { command = { "%s", "--opened", "%s", "--name", "c" }, roots = { ".root" } }\n' % (f, log))
    b = t.blit(B + "/add.cu", size="1600x700", env={"XDG_DATA_HOME": t.path("data"), "BLIT_INIT": clangd})
    b("workdir:%s;frame;lspsettle;open:%s/main.cpp;lspsettle;lspdump" % (t.path("work"), B))
    t.check("clangd: CUDA as cuda-cpp", logged(t, log, 2), "cpp main.cpp cuda-cpp add.cu ")


def test_a_grammar_with_a_dash(t):
    # Its library exports the name with _ for the -: built, checked and kept.
    t.write("src/top/src/parser.c", "static const unsigned language[256] = {15};\nconst void* tree_sitter_dash_ed(void) { return language; }\n")
    t.write("src/top/queries/highlights.scm", "(comment) @comment\n")
    subprocess.run(["tar", "-czf", t.path("top.tar.gz"), "-C", t.path("src"), "top"], check=True)
    t.write("bin/curl", '#!/bin/sh\nwhile [ $# -gt 1 ]; do [ "$1" = -o ] && out=$2; shift; done\ncp "%s" "$out"\n' % t.path("top.tar.gz"), 0o755)
    init = t.write("dash.lua", 'blit.opt.syntax.grammars["dash-ed"] = { repo = "me/dash", rev = "abc", extensions = { "dash" } }\n')
    said = blit_cmd(t, ["--install-grammar", "dash-ed"], {"BLIT_INIT": init, "XDG_DATA_HOME": t.path("dashdata"), "PATH": t.path("bin") + os.pathsep + os.environ["PATH"]})
    t.check("installed", (os.path.exists(t.path("dashdata/blit/parsers/dash-ed.so")), "has no tree_sitter" in said), (True, False))


def test_colours(t):
    # Colours, where the grammars are installed: every kind of token the
    # small file has, from the whole query compiled (not slices of it).
    B, _ = built(t)
    installed = blit_cmd(t, ["--grammars"], {"XDG_DATA_HOME": t.real_data})

    def colours(f, g, *kinds):
        """Whether each kind is coloured."""
        if not re.search(r"^ *%s +installed" % re.escape(g), installed, re.M):
            print("colours of %s skipped: the %s grammar is not installed" % (f, g))
            return
        e = {"BLIT_SYNTAX_COMPILE": "whole"}
        if t.real_data:
            e["XDG_DATA_HOME"] = t.real_data
        out = t.once("frame;tokensdump", os.path.join(B, f), size="1000x600", env=e)
        last = out[-1] if out else ""
        got = last.split(" |")[0]
        words = last.split(" ")
        for k in kinds:
            if not any(re.match(r"^%s(\.|$)" % k, w) for w in words):
                got += ", no " + k
        t.check("colours of " + f, got, g)

    # (Metal is C++'s grammar under its own name; Verilog SystemVerilog's.)
    colours("top.sv", "systemverilog", "comment", "keyword", "number")
    colours("add.v", "systemverilog", "comment", "keyword")
    colours("count.vhd", "vhdl", "comment", "keyword", "number")
    colours("cnt.veryl", "veryl", "comment", "keyword", "number")
    colours("Cnt.scala", "scala", "comment", "keyword", "type", "number")
    colours("build.tcl", "tcl", "comment", "keyword", "function")
    colours("timing.sdc", "tcl", "comment", "function")
    colours("fill.frag", "glsl", "comment", "keyword", "type", "number")
    colours("fill.hlsl", "hlsl", "comment", "type", "number")
    colours("fill.wgsl", "wgsl", "comment", "keyword", "type", "number")
    colours("fill.slang", "slang", "comment", "keyword", "type", "number")
    colours("fill.metal", "cpp", "comment", "keyword", "type", "number")
    colours("add.cu", "cuda", "comment", "keyword", "type")
    colours("start.S", "asm", "comment", "label", "number")
    colours("link.ld", "linkerscript", "comment", "keyword", "number")
    colours("board.dts", "devicetree", "comment", "keyword")
    colours("Kconfig", "kconfig", "comment", "keyword", "string")
    colours("sdkconfig", "kconfig", "constant")
    # (JSX's tags and attributes too, in the two languages that have it;
    # TypeScript's own words with JavaScript's.)
    colours("app.js", "javascript", "comment", "keyword", "number", "function", "string", "variable.parameter")
    colours("app.ts", "typescript", "comment", "keyword", "type", "number", "function")
    colours("App.tsx", "tsx", "comment", "keyword", "type", "tag", "attribute", "string")
    colours("View.jsx", "javascript", "comment", "keyword", "tag", "attribute", "string")

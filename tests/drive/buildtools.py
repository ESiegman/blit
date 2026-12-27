"""Problems read from the output of the tools a build runs besides the
compilers: linkers and assemblers, HDL tools, shader compilers and
Python's tools. Each case is a build that prints one tool's output (from
tests/buildtools/), as make runs it, and the problems it gave: path, line,
column, severity, the tool's own code, and the notes under it.

The outputs are the tools' own, kept as they printed them, from these runs:
  on macOS (arm64): Yosys 0.71+post, Icarus Verilog 13.0 (iverilog, vvp),
    verible-verilog-lint v0.0-3946-g851d3ff4, Ruff 0.17.5, qsb 6.12.0 (Qt
    shader tools), Apple ld-27106.1 under Apple Clang and under GCC 16
    (collect2), and Metal's compiler run from source at run time
    (MTLDevice newLibraryWithSource, whose file is "program_source"),
    and GNU ld under Arm GNU Toolchain 15.2.rel1 linking newlib's nosys
    (ld-nosys.txt, its install folder written /opt);
    ld-mac-dup.txt's object paths had the scratch folder they were made in
    replaced by /work/ld.
  on Linux (Arch, x86_64): GNU ld and as 2.47 under GCC 16.2.1,
    glslangValidator 16.6.0, spirv-val (SPIRV-Tools v2026.4); and in docker
    images there, Verilator 5.054 (verilator/verilator), Yosys 0.66
    (hdlc/yosys) and nextpnr-ice40 0.11.1 (hdlc/nextpnr).
vitis-hls.txt is Vitis 2026.2's (v++ --mode hls), the folder replaced by /work;
xsim.txt is Vivado 2026.2's xvlog, xvhdl, xelab and xsim's, on Linux.
verilator-run.txt is a Verilator 5 model's lines as it stops on a failed
assertion, as the UX review's testbench run printed them.
Tools on neither machine have outputs written to their documented shape:
Vivado's (vivado.txt: "SEVERITY: [Tool id-n] message [file:line]"),
slangc's (slangc.txt: "path(line): severity code: message", notes with no
code), DXC's -fdiagnostics-format=msvc and FXC's codes (dxc-msvc.txt; the
dxc on the Mac is a shell alias, not DXC), naga's (naga.txt:
codespan-reporting's diagrams), tint's (tint.txt: "path:line:col severity:
message", the source and carets under it), pyright's (pyright.txt: its
command line's "  path:line:col - severity: message (rule)", a message's
other lines under it) and pre-commit's (pre-commit.txt: its hooks' lines;
under them Ruff's own concise line, and pre-commit-hooks'
trailing-whitespace and check-merge-conflict lines). chatter.txt is lines
from these outputs (and Ninja's, GCC's) that are not problems (nextpnr's
timing as it says it when it passes: one that fails is a problem).
"""

import glob
import os
import shutil


def setup(t):
    """The project: the outputs, and the files a linker names by their bare
    names or objects."""
    t.env["HOME"] = t.path("home")
    os.makedirs(t.path("home"), exist_ok=True)
    os.makedirs(t.path("proj/shaders"), exist_ok=True)
    for f in glob.glob(os.path.join(t.here, "buildtools", "*.txt")):
        shutil.copy(f, t.path("proj"))
    t.write("proj/src/a.c", "int helper(int);\n")
    t.write("proj/src/b.c", "int dup = 2;\n")
    shutil.copy(t.path("proj/src/a.c"), t.path("proj/src/a2.c"))


def scan(t, name, command=None):
    """The problems from the output NAME.txt, as make prints it (after
    COMMAND, as make would echo it, for the tools whose lines leave out the
    file), after "problems: N", a line each."""
    make = "out:\n"
    if command:
        make += "\t@echo '%s'\n" % command
    make += "\t@cat %s.txt; exit 1\n" % name
    t.write("proj/Makefile", make)
    out = t.once("workdir:%s;frame;buildrun:make out;buildwait;scandump" % t.path("proj"), size="1000x700")
    out = [l.replace(t.dir, "~") for l in out]
    starts = [k for k, l in enumerate(out) if l.startswith("problems: ")]
    return "\n".join(out[starts[0]:]) if starts else ""


def test_linkers(t):
    setup(t)
    # Linkers. GNU ld with debug information: the source's line, the other
    # definition a note; collect2's word after it not a problem of its own.
    got = scan(t, 'ld-g')
    expected = """\
problems: 2
E /tmp/m3-tools-gen/src/b.c:1 multiple definition of `dup'
  note /tmp/m3-tools-gen/src/a.c:3 first defined here
E /tmp/m3-tools-gen/src/a.c:6 undefined reference to `helper'"""
    t.check("ld with -g: at the source's line", got, expected)
    got = scan(t, 'ld-nog')
    expected = """\
problems: 2
E ld:1 multiple definition of `dup' (b.o)
  note first defined in a.o
E src/a.c:1 undefined reference to `helper' in `main'"""
    t.check("ld without -g: the object's source (the project's one a.c) and function; an object named for no source, nowhere", got, expected)
    got = scan(t, 'ld-cmake')
    expected = """\
problems: 2
E src/a.c:1 undefined reference to `helper' in `main'
E src/a.c:1 undefined reference to `twice' in `main'"""
    t.check('ld: the line under "in function" with no name before it, and the next with it', got, expected)
    got = scan(t, 'ld-direct')
    expected = """\
problems: 3
E ld:1 multiple definition of `dup' (b.o)
  note first defined in a.o
W ld:1 cannot find entry symbol _start; defaulting to 0000000000401000
E src/a.c:1 undefined reference to `helper' in `main'"""
    t.check('ld run alone: its warning', got, expected)
    got = scan(t, 'ld-lib')
    expected = """\
problems: 1
E ld:1 cannot find -lnosuchlib: No such file or directory"""
    t.check('ld: a library not found, with no place', got, expected)
    with open(t.path("proj/ld-g.txt")) as f:
        t.write("proj/ld-alone.txt", f.read().splitlines(True)[-1])
    got = scan(t, 'ld-alone')
    expected = """\
problems: 1
E ld:1 ld returned 1 exit status"""
    t.check("collect2's word with no line of ld's before it: a problem", got, expected)
    got = scan(t, 'ld-mac')
    expected = """\
problems: 1
E ld:1 undefined symbol: _helper (referenced from _main in a-86729e.o)"""
    t.check("macOS's ld: an undefined symbol, in a temporary object", got, expected)
    got = scan(t, 'ld-mac-cmake')
    expected = """\
problems: 1
E src/a.c:1 undefined symbol: _helper (referenced from _main in a.c.o)"""
    t.check("macOS's ld: in CMake's object, its source", got, expected)
    got = scan(t, 'ld-mac-gcc')
    expected = """\
problems: 2
E ld:1 undefined symbol: twice(int) (referenced from _main in ccKEfOmv.o)
E ld:1 undefined symbol: helper(int) (referenced from _main in ccKEfOmv.o)"""
    t.check("macOS's ld under GCC: each symbol, collect2's word not one", got, expected)
    got = scan(t, 'ld-mac-dup')
    expected = """\
problems: 1
E src/a2.c:1 duplicate symbol '_dup'
  note src/b.c:1 also defined here"""
    t.check("macOS's ld: a duplicate symbol, the other object's source a note", got, expected)
    got = scan(t, 'ld-mac-lib')
    expected = """\
problems: 1
E ld:1 library 'nosuchlib' not found"""
    t.check("macOS's ld: a library not found, Clang's word after it not one", got, expected)
    got = scan(t, 'ld-nosys')
    expected = """\
problems: 2
W ld:1 _close is not implemented and will always fail (closer.c, in `_close_r')
  note the message above does not take linker garbage collection into account
W ld:1 _fstat is not implemented and will always fail (fstatr.c, in `_fstat_r')
  note the message above does not take linker garbage collection into account"""
    t.check("GNU ld 2.4x with newlib's nosys: warnings with their note, at no file that is not here", got, expected)
    got = scan(t, 'as')
    expected = """\
problems: 3
E bad.s:5 no such instruction: `movz %rax'
E bad.s:6 no such instruction: `bogus %eax'
W bad.s:7 value 0x12c truncated to 0x2c"""
    t.check('GNU as', got, expected)


def test_hdl_tools(t):
    setup(t)
    got = scan(t, 'verilator-lint')
    expected = """\
problems: 5
W child.v:3:14 [WIDTHTRUNC] Value too large for 3 bit number: 9
W child.v:3:12 [WIDTHEXPAND] Operator ADD expects 8 bits on the LHS, but LHS's VARREF 'd' generates 4 bits.
  note In instance 'top.u0'
W child.v:3:12 [WIDTHEXPAND] Operator ADD expects 8 bits on the RHS, but RHS's CONST '3'h1' generates 3 bits.
  note In instance 'top.u0'
W top.v:5:12 [WIDTHTRUNC] Operator ASSIGNW expects 4 bits on the Assign RHS, but Assign RHS's VARREF 'wide' generates 8 bits.
  note In instance 'top'
W top.v:2:14 [UNUSEDSIGNAL] Bits of signal are not used: 'wide'[7:4]
  note In instance 'top'"""
    t.check("Verilator's warnings: their codes, the instance a note", got, expected)
    got = scan(t, 'verilator-multi')
    expected = """\
problems: 2
W multi.sv:3:28 [MULTIDRIVEN] Variable written to in always_ff also written by other process (IEEE 1800-2023 9.2.2.4): 'q'
  note In instance 'multi'
  note multi.sv:2:28 Location of other write
W multi.sv:1:76 [MULTIDRIVEN] Signal has multiple driving blocks with different clocking: 'q'
  note multi.sv:2:28 Location of first driving block
  note multi.sv:3:28 Location of other driving block"""
    t.check('Verilator: the other places it names, notes', got, expected)
    got = scan(t, 'verilator-syntax')
    expected = """\
problems: 1
E syn.v:4:1 syntax error, unexpected endmodule"""
    t.check("Verilator's error with no code; its last words not one", got, expected)
    got = scan(t, 'verilator-miss')
    expected = """\
problems: 1
E miss.v:2:3 [MODMISSING] Cannot find file containing module: 'nochild'"""
    t.check("Verilator's error with a code; the files it looked for not notes", got, expected)
    got = scan(t, 'verilator-run')
    expected = """\
problems: 1
E tb/tb_uart.sv:53 Assertion failed in tb_uart.a_no_frame_err: 'assert' failed. (time 415000)
  note Verilog $stop"""
    t.check("a Verilator model's failed assertion as it ran: the problem, its time kept, the $stop after it a note", got, expected)
    got = scan(t, 'yosys-synth')
    expected = """\
problems: 1
W child.v:3 Literal has a width of 3 bit, but value requires 4 bit."""
    t.check("Yosys: a warning at its place, the rest its log (ABC's warning, its count)", got, expected)
    got = scan(t, 'yosys-mac')
    expected = """\
problems: 1
W undef.v:3 Identifier `\\nope' is implicitly declared."""
    t.check('Yosys: a warning naming no place not taken', got, expected)
    got = scan(t, 'yosys-syntax')
    expected = """\
problems: 1
E syn.v:4 syntax error, unexpected TOK_ENDMODULE"""
    t.check('Yosys: an error at its place', got, expected)
    got = scan(t, 'yosys-q')
    t.check('Yosys -q: the same', got, expected)
    got = scan(t, 'yosys-miss')
    expected = """\
problems: 1
E yosys:1 Module `\\nochild' referenced in module `\\miss' in cell `\\u0' is not part of the design."""
    t.check('Yosys: an error with no place, after its banner', got, expected)
    got = scan(t, 'yosys-q-miss', 'yosys -q -p "read_verilog miss.v; synth -top top"')
    expected = """\
problems: 1
E yosys:1 Module `\\child' referenced in module `\\top' in cell `\\u0' is not part of the design."""
    t.check('and with no banner, after its command', got, expected)
    got = scan(t, 'yosys-q-miss')
    t.check("but a bare ERROR: line of no tool's seen is not one", got, 'problems: 0')
    got = scan(t, 'iverilog-syntax')
    expected = """\
problems: 1
E syn.v:4 syntax error"""
    t.check('Icarus: syntax error', got, expected)
    got = scan(t, 'iverilog-filelist')
    t.check("Icarus: an error in its file list (-f)", got, "problems: 1\nE files.f:1 File name not terminated.")
    got = scan(t, 'iverilog-sorry')
    expected = """\
problems: 3
W sorry.v:2 sorry: Unpacked structs not supported.
W sorry.v:10 sorry: Overriding the default variable lifetime is not yet supported.
W sorry.v:15 sorry: concurrent_assertion_item not supported. Try -gno-assertions or -gsupported-assertions to turn this message off."""
    t.check('Icarus: sorry, a warning (it goes on: a run that passes is not failed by it)', got, expected)
    # A covergroup Icarus cannot read: its cascade of syntax errors one problem, and why.
    t.write("proj/cov.sv", "module tb;\n  logic clk, a;\n  covergroup cg @(posedge clk);\n    coverpoint a;\n  endgroup\n  cg c = new;\nendmodule\n")
    got = scan(t, 'iverilog-cascade')
    expected = """\
problems: 1
E cov.sv:3 syntax error (and 3 more, to line 6). Icarus has no covergroups: guard them with `ifndef __ICARUS__"""
    t.check('Icarus: a cascade of syntax errors, one problem', got, expected)
    got = scan(t, 'iverilog-miss')
    expected = """\
problems: 1
E miss.v:2 Unknown module type: child"""
    t.check("Icarus: its error: lines, as a compiler's", got, expected)
    got = scan(t, 'iverilog-warn')
    expected = """\
problems: 2
W impl.v:2 implicit definition of wire 'n'.
W impl.v:4 Numeric constant truncated to 5 bits."""
    t.check('Icarus: its warnings', got, expected)
    got = scan(t, 'vvp')
    expected = """\
problems: 3
E tb.v:5 x is 3
W tb.v:6 careful
E tb.v:8 stopping"""
    t.check('vvp: $error, $warning, $fatal at their places; a $display saying ERROR: not one', got, expected)
    got = scan(t, 'verible')
    expected = """\
problems: 4
E syn.v:4:1 syntax error at token "endmodule"
W lint.sv:1:8 [module-filename] Declared module does not match the first dot-delimited component of file name: "lint"
W lint.sv:2:1 [no-tabs] Use spaces, not tabs.
W lint.sv:5:10 [no-trailing-spaces] Remove trailing spaces."""
    t.check('verible-verilog-lint: its rules', got, expected)
    got = scan(t, 'vivado')
    expected = """\
problems: 5
E /work/fpga/src/top.v:12 [Synth 8-439] module 'child' not found
E /work/fpga/src/top.v:1 [Synth 8-6156] failed synthesizing module 'top'
W /work/fpga/src/top.v:12 [Synth 8-7071] port 'q' of module 'child' is unconnected for instance 'u0'
W /work/fpga/constrs/top.xdc:3 [Constraints 18-619] A clock with name 'clk' already exists, overwriting the previous clock with the same name.
E (no file) [Common 17-69] Command failed: Synthesis failed - please see the console or run log file for details"""
    t.check('Vivado: its ids, its critical warnings; INFO not', got, expected)
    # (Its build, each command echoed, is shown as progress too: its errors are all problems still.)
    t.check('Vivado: the same in the log of its build', scan(t, 'vivado-build'), expected)
    # (Its simulator, on tests of Verilog's and of VHDL's own: what the design says as it runs, each at its line.)
    t.write("proj/f.vhd", "entity f is end entity;\narchitecture s of f is begin\n  p_main: process begin\n    wait for 10 ns;\n    report \"careful\" severity warning;\n    report \"gave up\" severity failure;\n    wait;\n  end process;\nend architecture;\n")
    t.check("Vivado's simulator: assertions, $warning and reports at their lines; ld's note of a table it leaves out is none", scan(t, 'xsim'), """\
problems: 11
W tb.sv:17 [VRFC 10-3824] variable 'p' must explicitly be declared as automatic or static
W tb.sv:12 [XSIM 43-4127] The "System Verilog Cover" is not supported yet for simulation. The statement will be ignored.
W tb.sv:19 careful
W tb.sv:4 Timing violation in scope /tb/u/TChk4_9 at time 15 ns $setup (d,posedge clk,2)  $setup violation detected. Time: 15000 ps, Data Event Time Stamp: 14000 ps, Limit: 2000 ps
E tb.sv:10 no ack for the request
E tb.sv:11 Assertion failed
W tb.sv:4 Timing violation in scope /tb/u/TChk4_9 at time 25 ns $setup (d,posedge clk,2)  $setup violation detected. Time: 25000 ps, Data Event Time Stamp: 24000 ps, Limit: 2000 ps
W tb.sv:21 ack low
E tb.sv:1 Assertion violation
W f.vhd:5 careful
E f.vhd:6 gave up""")
    t.write("proj/build.tcl", "# The build.\nset part xc7a35tcpg236-1\nread_verilog top.v\nsynth_design -top top -part $part\nwrite_bitstream -force top.bit\n")
    got = scan(t, 'vivado-echo', "vivado -mode batch -source build.tcl")
    t.check('Vivado: a message with no file at the line of its script whose command it echoed last', got,
            "problems: 1\nE build.tcl:4 [Common 17-69] Command failed: Synthesis failed - please see the console or run log file for details")
    # (Before any synthesis: a source that is not there, as an imported project's build says it.)
    t.write("proj/build.tcl", "file mkdir build\nread_verilog a/b.v\n")
    got = scan(t, 'vivado-missing', "mkdir -p build && vivado -mode batch -nojournal -log build/vivado.log -source build.tcl")
    t.check("Vivado: a source its script does not find, at the line that reads it", got,
            "problems: 1\nE build.tcl:2 [Common 17-69] Command failed: File '/work/fpga/a/b.v' does not exist")
    # (A task's own command, which nothing echoes; its error said twice over, as Vivado 2026.2 does for a failed synthesis.)
    t.write("proj/build.tcl", "set part xc7a35tcpg236-1\nread_verilog top.v\nsynth_design -top top -part $part\n")
    t.write("proj/bin/vivado", "#!/bin/sh\ncat vivado-synth.txt\nexit 1\n", 0o755)
    t.write("proj/.blit/tasks.json", '{ "tasks": [{ "label": "viv", "command": "mkdir -p build && bin/vivado -mode batch -source build.tcl" }] }\n')
    out = t.once("workdir:%s;frame;buildsettle;buildrun:viv;buildwait;scandump" % t.path("proj"), size="1000x700")
    t.check("Vivado: a task's own command, its script's line", [l.replace(t.dir, "~") for l in out if l.startswith(("problems", "E "))],
            ["problems: 1", "E build.tcl:3 [Common 17-69] Command failed: Synthesis failed - please see the console or run log file for details"])
    shutil.rmtree(t.path("proj/.blit"))
    got = scan(t, 'vitis-hls')
    expected = """\
problems: 4
W fir.cpp:5:1 [HLS 207-7032] Ignore interface attribute or pragma which is not used in top function
W fir.cpp:6:1 [HLS 207-7032] Ignore interface attribute or pragma which is not used in top function
W fir.cpp:31 [HLS 200-448] Lower bound of II is 2 due to multiple operations accessing core:RAM:bins_r: operation list {'load' operation 32 bit ('bins_r_load', fir.cpp:31->fir.cpp:39) on array 'bins_r', 'load' operation 32 bit ('bins_r_load_1', fir.cpp:31->fir.cpp:39) on array 'bins_r'}
W (no file) [RTGEN 206-101] Setting dangling out port 'dsp/bins_r_Din_B' to 0."""
    t.check("Vitis HLS: the source's line, said at the end or among the words", got, expected)
    pnr = "nextpnr-ice40 --up5k --package sg48 --json blink.json --pcf blink.pcf --asc blink.asc"
    got = scan(t, 'nextpnr-pcf', pnr)
    expected = """\
problems: 2
E blink.pcf:2 package does not have a pin named '999'
E nextpnr:1 Loading PCF failed."""
    t.check('nextpnr: an error on a line of the .pcf its command named', got, expected)
    got = scan(t, 'nextpnr-warn', pnr)
    expected = """\
problems: 1
W blink.pcf:3 unmatched constraint 'nosuch'"""
    t.check('nextpnr: a warning, its Info: lines not', got, expected)
    got = scan(t, 'nextpnr-pcf')
    expected = """\
problems: 2
E nextpnr:1 package does not have a pin named '999' (on line 2)
E nextpnr:1 Loading PCF failed."""
    t.check('nextpnr with no command seen: no place', got, expected)
    got = scan(t, 'nextpnr-timing')
    expected = """\
problems: 1
E nextpnr:1 Timing not met: clock 'clk' at 79.74 MHz, 400.00 MHz asked for (slack -10.04 ns)"""
    t.check('nextpnr: timing that fails', got, expected)


def test_shader_compilers(t):
    setup(t)
    got = scan(t, 'glslang-frag')
    expected = """\
problems: 1
E shaders/shader.frag:7 'undeclared' : undeclared identifier"""
    t.check('glslang: its error, not what follows it (compilation terminated) or its count', got, expected)
    got = scan(t, 'glslang-col')
    expected = """\
problems: 1
E shaders/shader.frag:7:21 'undeclared' : undeclared identifier"""
    t.check('glslang --error-column', got, expected)
    got = scan(t, 'glslang-syntax')
    expected = """\
problems: 1
E shaders/syntax.vert:5 syntax error, unexpected RIGHT_BRACE, expecting COMMA or SEMICOLON"""
    t.check('glslang: no token', got, expected)
    got = scan(t, 'glslang-warn')
    expected = """\
problems: 1
W shaders/warn.frag:2 '#extension' : extension not supported: GL_FOO_bar"""
    t.check("glslang's warning", got, expected)
    got = scan(t, 'qsb', 'qsb --glsl 100es,120,150 --hlsl 50 --msl 12 -o x.qsb shaders/shader2.frag')
    expected = """\
problems: 1
E shaders/shader2.frag:6 'missing_fn' : no matching overloaded function found"""
    t.check("qsb: glslang's lines with no file, the one its command named", got, expected)
    got = scan(t, 'qsb-syntax')
    expected = """\
problems: 1
E qsb:7 syntax error, unexpected IDENTIFIER, expecting COMMA or SEMICOLON"""
    t.check('qsb with no command seen', got, expected)
    got = scan(t, 'spirv-val-vuid', 'spirv-val --target-env vulkan1.3 shaders/bad2.spv')
    expected = """\
problems: 1
E shaders/bad2.spv:10 [VUID-StandaloneSpirv-Location-04916] Variable must be decorated with a location
  note %2 = OpVariable %_ptr_Output_v4float Output"""
    t.check('spirv-val: its VUID, the instruction a note, the module its command named', got, expected)
    got = scan(t, 'spirv-val')
    expected = """\
problems: 1
E spirv-val:11 Operand '5[%int]' cannot be a type
  note %7 = OpIAdd %float %int %int"""
    t.check('spirv-val with no VUID, and no command seen', got, expected)
    got = scan(t, 'metal-runtime')
    expected = """\
problems: 2
E program_source:11:16 use of undeclared identifier 'undefined_fn'
E program_source:13:91 use of undeclared identifier 'b'"""
    t.check('Metal at run time, with no .metal file in the project: program_source', got, expected)
    t.write("proj/shaders/shade.metal", "kernel void k() {}\n")
    got = scan(t, 'metal-runtime')
    expected = """\
problems: 2
E shaders/shade.metal:11:16 use of undeclared identifier 'undefined_fn'
E shaders/shade.metal:13:91 use of undeclared identifier 'b'"""
    t.check("the project's one .metal file", got, expected)
    shutil.copy(t.path("proj/shaders/shade.metal"), t.path("proj/shaders/two.metal"))
    got = scan(t, 'metal-runtime')
    t.check("two: neither", got, expected.replace("shaders/shade.metal", "program_source"))
    got = scan(t, 'metal-runtime', './mc shaders/two.metal')
    t.check("the one its command named", got, expected.replace("shaders/shade.metal", "shaders/two.metal"))
    os.remove(t.path("proj/shaders/shade.metal"))
    os.remove(t.path("proj/shaders/two.metal"))
    got = scan(t, 'slangc')
    expected = """\
problems: 2
E shaders/blur.slang:12 [30015] undefined identifier 'weigths'.
  note shaders/blur.slang:4 see declaration of 'weights'
W shaders/blur.slang:20 [30081] implicit conversion from 'float' to 'int' is not recommended"""
    t.check('slangc', got, expected)
    got = scan(t, 'dxc-msvc')
    expected = """\
problems: 3
E shaders/light.hlsl:14:12 use of undeclared identifier 'normalz'
  note shaders/light.hlsl:3:8 'normal' declared here
W shaders/light.hlsl:20:5 [X3206] implicit truncation of vector type
E shaders/light.hlsl:31:1 [X3000] syntax error: unexpected token '}'"""
    t.check("DXC's and FXC's MSVC form", got, expected)
    got = scan(t, 'naga')
    expected = """\
problems: 2
E shaders/fill.wgsl:7:12 no definition in scope for identifier: `undefined_color`
E shaders/fill.wgsl:5:1 Function [0] 'main' is invalid
  note The type of [1] doesn't match the type stored in [0]"""
    t.check('naga: the place under its heading, its = lines notes', got, expected)
    got = scan(t, 'tint')
    expected = """\
problems: 2
E shaders/fill.wgsl:7:12 unresolved value 'undefined_color'
  note shaders/fill.wgsl:3:5 'color' declared here
W shaders/fill.wgsl:9:3 code is unreachable"""
    t.check('tint: its note after a blank line', got, expected)


def test_pythons_tools(t):
    setup(t)
    got = scan(t, 'ruff-concise')
    expected = """\
problems: 7
E bad.py:1:7 [invalid-syntax] Expected a parameter or the end of the parameter list
E bad.py:1:8 [invalid-syntax] Expected `)`, found newline
W pkg/mod.py:1:8 [F401] `os` imported but unused
W pkg/mod.py:6:13 [E711] Comparison to `None` should be `cond is None`
W pkg/mod.py:7:16 [F821] Undefined name `undefined_name`
W pkg/mod.py:8:5 [E741] Ambiguous variable name: `l`
W pkg/mod.py:8:5 [F841] Local variable `l` is assigned to but never used"""
    t.check('Ruff, concise: its rules warnings, syntax errors errors', got, expected)
    got = scan(t, 'ruff-full')
    t.check("Ruff's full form: the same", got, expected)
    got = scan(t, 'ruff-pylint')
    expected = """\
problems: 5
W pkg/mod.py:1 [F401] `os` imported but unused
W pkg/mod.py:6 [E711] Comparison to `None` should be `cond is None`
W pkg/mod.py:7 [F821] Undefined name `undefined_name`
W pkg/mod.py:8 [E741] Ambiguous variable name: `l`
W pkg/mod.py:8 [F841] Local variable `l` is assigned to but never used"""
    t.check("Ruff's pylint form", got, expected)
    got = scan(t, 'ruff-format')
    expected = """\
problems: 1
W ugly.py:1:3 [unformatted] File would be reformatted"""
    t.check('ruff format --check', got, expected)
    got = scan(t, 'pyright')
    expected = """\
problems: 3
E /work/py/pkg/mod.py:7:16 [reportUndefinedVariable] "undefined_name" is not defined
E /work/py/pkg/mod.py:9:12 [reportArgumentType] Argument of type "Literal['x']" cannot be assigned to parameter "n" of type "int" in function "f"; "Literal['x']" is not assignable to "int"
W /work/py/pkg/mod.py:1:8 [reportUnusedImport] Import "os" is not accessed"""
    t.check("pyright: its rules, a message's lines joined, informations not", got, expected)
    got = scan(t, 'pre-commit')
    expected = """\
problems: 3
W pkg/mod.py:1 [trailing-whitespace] fixed by trim trailing whitespace
W pkg/mod.py:1:8 [F401] `os` imported but unused
E pkg/conflict.py:3 [check-merge-conflict] Merge conflict string '<<<<<<< ' found"""
    t.check('pre-commit: the files a hook fixed, the lines of the hooks that failed', got, expected)


def test_chatter(t):
    setup(t)
    # Lines like these tools' that are not problems.
    got = scan(t, 'chatter')
    t.check('chatter', got, 'problems: 0')

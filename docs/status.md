# Limits, and what was tried for real

What blit doesn't do yet, and which features have been run against the real tool or board rather than only the test suite's stand-ins.

## Limits

- Monospace fonts only.
- A character the italic or bold face lacks is drawn upright in the regular
  face (or a fallback font).
- Highlighting covers a language inside another only where blit looks for
  one (below): scripts inside HTML and the like are not coloured. Files over
  32 MB (`syntax.max_file_mb`) stay plain, and say so as they open:
  "Highlight this large file anyway" (`\uh`) colours one regardless. A
  large file opened far from its start is plain until its first
  parse finishes.
- Ligatures form between ASCII characters only, and are not split apart
  where the cursor sits.
- Characters missing from the font fall back to a few system fonts. Emoji
  draw in colour, from the system's colour font (Apple Color Emoji on a
  Mac, the one fontconfig names for emoji elsewhere, such as Noto Color
  Emoji), over their two cells, in the text and in boxes alike; past
  U+1F000 the colour font is asked first, and an older pictograph (a
  heart, an aeroplane) stays text where a font has it. The text shader
  draws them, from a colour atlas of their own (the glyph atlas's last
  rows), so an emoji costs nothing more than a letter. A character is what Unicode says one is to the eye:
  a letter with its accents, an emoji with its skin tone or variation
  selector, a sequence joined by zero-width joiners, a flag, a Hangul
  syllable written in jamo, an Indic conjunct (consonants joined by a
  virama), a prepended sign with what follows it (Unicode 18.0's rules).
  The arrows, Backspace and Delete take it whole, and so do Vim's
  commands; it takes the cells Unicode's widths say (an accent none, drawn
  over its letter and lifted clear of a capital; an emoji two). An emoji
  sequence (a family joined by zero-width joiners, an emoji with a skin
  tone, a flag) draws as the one picture the colour font has of it, in its
  first emoji's two cells: shaped by CoreText on a Mac, by HarfBuzz with
  the colour font elsewhere. One the font has no single picture of (or
  one that starts with a character one cell wide, as the rainbow flag
  does) draws as its first emoji. A syllable in jamo and a
  conjunct draw part by part, each in its own cells (blit does not shape
  text beyond ligatures).
- Language servers: underlines and completions show in the split that
  has the keyboard; the other splits get hints and colours. A snippet in a
  rename's or a fix's edits is put in as plain text (a completion's has its
  tab stops). Inlay hints are not drawn on the cursor's line,
  and a click on a line with hints lands as if they were not there. A
  rename or fix that creates, renames or deletes a file does its edits and
  says what it left undone. Tried most with
  clangd, basedpyright, Ruff and the test server; less with
  lua-language-server, taplo, bash-language-server,
  vscode-json-language-server and verible.
- Another machine: over ssh, or `docker exec` into a running container, to
  Linux on x86-64, ARM64, 32-bit ARM (armv7: a Raspberry Pi's 32-bit
  system) or RISC-V (riscv64), or a Mac like this one. Files up to 1 GB. The
  finder lists the whole folder again when it opens (as above), across the
  connection. A language server's own output there is not kept
  (`BLIT_LSP_LOG` is for local ones). Programs a script starts run on this
  machine unless it asks for that one (`blit.system(cmd, { host = ... })`).
  The project folder for a file opened there on its
  own is its own folder (opening the project's folder sets it).
- Debugging: with gdb the program's output reaches the Debug tab a line at
  a time where `stdbuf` (coreutils) is there, and when it flushes it where
  not.
- Pictures: on Linux PNG, JPEG, GIF and WebP only (no BMP, TIFF, HEIC or
  AVIF), with no colour profiles applied. An SVG's picture shows the file
  as saved, not as it is being typed.
- PDFs: for reading. On Linux a link's place is right on pages that are
  not turned (a turned page's links may be off). Find ignores case for A to Z only;
  choosing text does not scroll the view past its edge; the outline box
  is for the mouse and the wheel.
- Waves: a VCD dump is read whole, in one pass (one of 1 GB or more in parts at once; a `#` line inside a `$comment` can be taken for a cut, and a time
  that goes back at a cut is taken as it is, not said), and an FST file whole through libfst, every variable's changes kept in memory (one or two
  bytes a change of a one-bit signal, five or six of a 32-bit bus), up to
  `blit.opt.timeline.max_mb` (2048 MB): past that, reading stops, keeps
  what it read, and says how far into the run it got. An FST file is
  read only once its simulation has closed it (until then it has no list
  of its signals); one cut short is said to be, and one damaged is said
  to be with what libfst could read of it kept.
- The wave tab: VCD, FST and ILA captures' CSV (an FST told by its name,
  `.fst`; a capture's CSV by its first line, another machine's by its
  first bytes, asked for alone; of its probes, one in ASCII is its lowest
  byte, `x` where Vivado wrote no character, and one with names for its
  values is them as written, with no radix: the CSV keeps no more); a
  dump written again is read again
  (and one still being written followed) only while it is in the project
  folder, on a Mac, or a task's run ends; one on another machine is read
  there and its rows fetched as they come on show (the rest in order up to
  `blit.opt.wave.remote_fetch_mb`, 512 MB), followed there as it grows,
  and read again whole when its time stamp changes; finding a value with
  `*` and `#`, comparing runs and copying values see only the rows that
  have come; a bus wider than 64 bits has no fixed point,
  float or names of values (hex). `*` and `#` take no count.
- Terminal: no ligatures. A screen with more than 32 text colours or 6
  background colours at once draws the rest in the nearest of those (5
  while a search's matches are lit). Its search (Cmd+F) looks at the lines
  as they were at the last key typed in the box, and gives no key to go on
  with once the box is shut; its lines as text are a copy taken once, and
  have no key of their own (keys pressed in a terminal are the program's).
- Profiling: one run at a time. Memory first touched is pages, not
  allocations (blocks reused from the heap do not show); Every allocation
  samples them, on this machine only and not for a program the system
  protects. Waiting on Linux needs `kernel.perf_event_paranoid` at 1 or
  lower. A function's label goes on the nearest line at or above the first
  of its lines with time on it that names it with a bracket after it, or
  on that first line if none does.
- Git: what is listed above and no more. No editing of a hunk before it
  is staged, and no way to answer a question git asks on a terminal (a
  password, a passphrase): set up a credential helper or an ssh agent, as
  for any program that runs git for you. The changed-line marks compare
  with the last commit, not with what is staged (a staged change keeps its
  mark, a thinner one; its offer is to unstage it).
- Regular expressions: Vim's, without `\z(` and the `\%` items about the
  cursor, the Visual area, marks and display columns (see [Modal
  editing](editing.md#modal-editing)); a pattern that would take more steps than its
  budget (64 a byte, as `\(.*\)\1` on long lines can) stops with E363, and
  search in files says so when it found nothing. On another machine a
  look-behind that reaches into the line before is not checked. Search in files reads a line at a
  time for words, and the whole file for a phrase or a pattern; a pattern
  on another machine is asked of it by the plain text every match must
  have (two letters or more; a pattern without such text is not looked for
  there), and its lines are looked through here, so a match that runs
  across lines is not found there. Replacing in files stops at the 100,000
  lines a search keeps, and passes over a file over 8 MB. The count in the
  in-file box ("3 of 12") says "Not counted: over 64 MB" in a file over
  64 MB (8 MB with regular expressions on).
- There are at most sixteen splits. Tabs and splits are remembered for a
  folder opened to work in (its session), not for files opened on their
  own.
- Linux: the Vulkan renderer and the keys above; no momentum after a
  flick (as below).
- Scripts: mappings are for every buffer (none of one buffer's own), and
  their right-hand side is keys or a function (no `<expr>` mappings).
  Marks stay on their line and column when the text around them changes:
  a script that marks things marks them again (on `TextChanged`). Floating
  boxes show text and never take the keyboard. There is no API for the
  language server or git yet (a script can run git with `blit.system`);
  the side panel has one (`blit.panel`, see [Panels, buttons and the
  menu](plugins.md#panels-buttons-and-the-menu)).
- Momentum after a touchpad flick comes from the system and is macOS only;
  elsewhere a touchpad stops when the fingers do, unless the system adds a
  glide of its own.
- The side panel: names too long for it are cut short (ending in "…");
  a folder on another machine is watched by blit's agent there (inotify on
  Linux; where the agent cannot watch, it is looked at every
  `blit.opt.remote.poll` seconds, and read again when the window gets
  focus, on Cmd+R, and when a task, debug session or notebook cell run
  there ends); hidden files other than `.git` and `.DS_Store` are always
  shown.
- MATLAB: a live script (`.mlx`) opens read only, as the script it holds
  ("Import the live script as a .m" makes one to edit); Simulink models
  (`.slx`, `.mdl`) are not understood (there is no Simulink support at
  all).
- A line longer than 4 billion columns will not display correctly.
- If another program truncates the open file, the missing part reads as
  blanks instead of crashing the editor.

## Tried against the real thing

The tests run blit against stand-ins: small programs shaped as each tool
answers (OpenOCD, gdb servers, Vivado, Questa, sbatch, MATLAB and the rest)
and simulated boards (QEMU). What is below was also tried with the real
tool or board; anything not in this table has met only its stand-in, and
may differ from it in a way the stand-in does not show.

| What | Tried with | When | What was checked |
|---|---|---|---|
| MATLAB console and runs | MATLAB R2026b on macOS | Dec 2026 | The console's session (`blit_session.m`), errors with their file and line, figures in tabs |
| MATLAB new project | MATLAB R2026b | Dec 2026 | `buildtool test` finds the template's package |
| MAT-files | Files MATLAB R2026b wrote | Dec 2026 | string, datetime, duration, categorical and table values (v7 and v7.3) |
| Measuring cycles | STM32H743 (FK743M5) over ST-LINK | Dec 2026 | blit's count against the chip's own DWT count (26005 against 25997, measured from a `for` line) |
| Flashing over OpenOCD | OpenOCD 0.12.0, STM32H743 over an ST-LINK V2 clone, macOS | Dec 2026 | A flash's progress and result, and the failure when the probe asked for is not there (the replay samples in `tests/progress` are these runs) |
| Flashing over pyOCD | pyOCD 0.46.1, the same board | Dec 2026 | Erase and program progress, and the failure for an unknown probe; an ST-LINK V2's serial number is now given to pyOCD, OpenOCD and STM32CubeProgrammer as its raw bytes, the form they match on |
| MATLAB runs, tests and profiles | MATLAB R2026b Update 1 on macOS | Dec 2026 | Syntax errors and warnings with their place, a test that fails and one that errors (the JUnit report MATLAB writes), the profiler's report (the fixtures in `tests/matlab/real`) |
| FPGA flash progress | Digilent Basys 3, openFPGALoader | Dec 2026 | A flash's progress and time |
| ESP-IDF flash progress | ESP32-S3, ESP-IDF 6.1 (`idf.py flash`) | Dec 2026 | Progress, and esptool's fast reflash of only the changed sectors |
| QEMU boards, gdb, Icarus, Verilator, Yosys | The real programs, in CI on Linux and macOS | Each change | The suites that drive them (they skip where a program is missing) |
| Release signatures | SLH-DSA signatures made by OpenSSL 3.5 | Dec 2026 | Good signatures taken; changed files, comments, keys and cut-short signatures refused |
| Several windows | Real SDL windows on Xvfb, in CI on Linux | Each change | Tabs moved out and back, windows closed each way, blit still running |
| cocotb tests | cocotb 2.1 with Icarus Verilog | Dec 2026 | Tests run, and a breakpoint in the testbench stopped at |
| MEX debugging, MATLAB coverage | MATLAB R2026b on macOS | Dec 2026 | The MEX build, lldb stopping in `mexFunction`, coverage's Cobertura output, a figure's data |
| Jupyter kernels | ipykernel and jupyter_server | Dec 2026 | A kernelspec and a token-protected server, with no kernel left behind |
| Causal profiling | Coz, in CI on Linux | Each change | A two-thread program's busy loop ranked first |
| GPU memory accesses | Omniprobe on an MI300X, ROCm 7.2 | Dec 2026 | A strided read and an LDS bank conflict flagged at their lines, a coalesced kernel left clean |
| Fuzzing, deadlocks, TrustZone | clang's libFuzzer, a two-mutex deadlock under the debugger, arm-none-eabi-gcc `-mcmse` | Dec 2026 | A crashing target found, the deadlock shown, the two images built |
| Workflows and vulnerable packages | actionlint 1.7, pip-audit 2.9 against PyPI, act 0.2 | Dec 2026 | Problems found and shown; a workflow run locally with blit's arguments |
| Verilator profiling, FuseSoC | Verilator 5.032 (gprof, `verilator_profcfunc`, `verilator_gantt`), FuseSoC 2.4.7 | Dec 2026 | The profile read; FuseSoC's file lists matched and the configuration built and run |
| C++20 modules, PGO, SPICE | clang 21 with CMake 4.2, GCC's PGO, ngspice 45.2 | Dec 2026 | The modules built, PGO's whole path, a netlist run |
| KiCad schematics | kicad-cli 9.0.8, KiCad 9's symbol libraries | Dec 2026 | The nets blit reads match kicad-cli's |
| Mutation testing | mutmut 3.10, a StrykerJS 9 report | Dec 2026 | Surviving mutants shown at their lines |
| CPU energy | perf 7.0, with and without permission | Dec 2026 | perf's output read (the machine's RAPL counter read 0, so no real figure yet) |

Not yet tried with the real tool: Vivado and xsim, Questa and its WLF
files, Quartus, Slurm, J-Link, STM32CubeProgrammer, probe-rs, Black Magic
Probe, ITM and RTT on a board, Zephyr's `west`, Lauterbach, Keil and IAR.

Newer features met only stand-ins so far: rr recordings, the RP2040 and
RP2350 PIO tab on a real board, arduino-cli and mpremote, SymbiYosys
counterexamples explained, Vitis HLS, VIO, Triton, rocprofv3 across ranks,
nvc and vhdl_ls, probes on a real board, glab and GitLab, latexmk, Typst,
texlab and tinymist, git calling blit as its difftool and mergetool,
esptool's `read_flash`, CAN tools, predictive echo over a real connection,
imgtool and MCUboot slots, SCPI instruments, BLE devices, the filesystem
image tools, espefuse and espsecure, cppcheck's MISRA addon, Wokwi, AFL++,
gitleaks, osv-scanner, Bender, BOLT, clangd's module support, mull, Podman
and Kubernetes.

// Part of the build's output read for problems (buildscan.hpp): Linkers and assemblers (ld, collect2, GNU as), HDL tools (Verilator, Yosys, Vivado, Icarus, vvp, verible-lint, nextpnr), shader compilers (glslang, qsb, spirv-val, Metal, slangc, DXC, naga, tint) and Python's tools (Ruff, pyright, pre-commit).
//
// A line is looked at by its first byte, its first word (a command make
// echoed) and its first ':' (a place, "path:line", or a program's name,
// "ld:"); one that is none of these costs a few compares. A problem whose
// lines go on under it (Verilator's notes, pyright's message, macOS's ld
// listing a symbol's uses) is held until a line that is not part of it.
// What names no file is placed at the tool's name ("ld", "yosys"): listed,
// with nowhere to go.
#include "buildscan.hpp"
#include "strutil.hpp"
#include "windowshost.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <format>

namespace blit {

namespace {

constexpr size_t kMaxJoined = 600;  // bytes of a message put together from lines

bool digit(char c) { return c >= '0' && c <= '9'; }
bool upper(char c) { return c >= 'A' && c <= 'Z'; }
bool lower(char c) { return c >= 'a' && c <= 'z'; }

std::string_view trim(std::string_view s) { return str_trim(s, " \t"); }

// A message without the project MSBuild ends each with: "... [C:/a/hi.vcxproj]".
std::string_view without_project(std::string_view m) {
    const size_t open = m.rfind(" [");
    return open != std::string_view::npos && m.ends_with("proj]") ? trim(m.substr(0, open)) : m;
}

// The digits at s[*at] as a number, *at moved past them; false if there are none.
bool number_at(std::string_view s, size_t* at, u32* n) {
    size_t i = *at;
    u64 v = 0;
    while (i < s.size() && digit(s[i])) v = std::min<u64>(v * 10 + static_cast<u64>(s[i++] - '0'), 0xFFFFFFFFu);
    if (i == *at) return false;
    *n = static_cast<u32>(v);
    *at = i;
    return true;
}

// A place at the start of s, at its first ':': "path:line" or
// "path:line:col", and Verible's range after it ("-15", "-2:3"). rest: what
// follows. spaces: whether the path may have them.
struct Place {
    std::string_view path, rest;
    u32 line = 0, col = 0;
};
bool place_at_start(std::string_view s, Place* p, bool spaces = true) {
    const size_t c = s.find(':', windows_folder(s) ? 3 : 0);
    if (c == 0 || c == std::string_view::npos || c + 1 >= s.size() || !digit(s[c + 1]) || s[0] == ' ') return false;
    p->path = s.substr(0, c);
    if (!spaces && p->path.find(' ') != std::string_view::npos) return false;
    size_t i = c + 1;
    number_at(s, &i, &p->line);
    p->col = 0;
    if (i + 1 < s.size() && s[i] == ':' && digit(s[i + 1])) ++i, number_at(s, &i, &p->col);
    u32 end = 0;
    if (p->col && i + 1 < s.size() && s[i] == '-' && digit(s[i + 1])) {
        ++i, number_at(s, &i, &end);
        if (i + 1 < s.size() && s[i] == ':' && digit(s[i + 1])) ++i, number_at(s, &i, &end);
    }
    p->rest = s.substr(i);
    return true;
}

std::string_view extension(std::string_view path) {
    const size_t dot = path.rfind('.');
    if (dot == std::string_view::npos || path.find('/', dot) != std::string_view::npos) return {};
    return path.substr(dot + 1);
}

bool hdl(std::string_view ext) { return ext == "v" || ext == "sv" || ext == "vh" || ext == "svh" || ext == "vhd" || ext == "vhdl" || ext == "ys"; }
bool assembly(std::string_view ext) { return ext == "s" || ext == "S" || ext == "asm"; }
bool python(std::string_view ext) { return ext == "py" || ext == "pyi"; }
bool source(std::string_view ext) {
    static constexpr std::string_view kSource[] = {"c", "cc", "cpp", "cxx", "c++", "C", "m", "mm", "s", "S", "asm", "hip", "cu", "f", "f90", "F90"};
    return std::ranges::find(kSource, ext) != std::end(kSource);
}

// A lint rule's code at the start of s, as Ruff writes them ("F401",
// "PLR0913"), followed by a space or nothing: its length, 0 if none.
size_t rule_code(std::string_view s) {
    size_t i = 0;
    while (i < s.size() && i < 8 && upper(s[i])) ++i;
    if (i == 0) return 0;
    const size_t letters = i;
    while (i < s.size() && i - letters < 5 && digit(s[i])) ++i;
    return i > letters && (i == s.size() || s[i] == ' ') ? i : 0;
}

// A word of lower-case letters, digits and dashes at the start of s
// ("invalid-syntax", "no-tabs", "error"): its length.
size_t kebab(std::string_view s) {
    size_t i = 0;
    while (i < s.size() && (lower(s[i]) || (i && (s[i] == '-' || digit(s[i]))))) ++i;
    return i;
}

// A linker's name, as it starts its lines: "ld", "/usr/bin/ld",
// "arm-none-eabi-ld", "ld.bfd", "ld.lld".
bool linker(std::string_view w) {
    if (w.empty() || w.find(' ') != std::string_view::npos) return false;
    w = w.substr(w.rfind('/') + 1);
    return w == "ld" || w.ends_with("-ld") || w.starts_with("ld.") || w == "ld64.lld";
}

// glslang's "'token' : message" (the token often none: "'' :  syntax error").
std::string_view glslang_message(std::string_view m) {
    m = trim(m);
    if (m.starts_with("'' :")) m = trim(m.substr(4));
    return m;
}

// Whether a line is a build going on: make's own word, Ninja's "[3/9]",
// CMake's "[ 50%]", or a compiler or build tool's command, echoed.
bool runs_command(std::string_view s) {
    if (s.starts_with("make: ") || s.starts_with("make[") || s.starts_with("gmake: ") || s.starts_with("gmake[") || s.starts_with("ninja: ")) return true;
    if (s.starts_with('[')) {
        size_t i = s.find_first_not_of(' ', 1);
        u32 n = 0;
        if (i == std::string_view::npos || !digit(s[i])) return false;
        number_at(s, &i, &n);
        if (s.substr(i).starts_with("%] ")) return true;
        if (i + 1 >= s.size() || s[i] != '/' || !digit(s[i + 1])) return false;
        number_at(s, &++i, &n);
        return s.substr(i).starts_with("] ");
    }
    if (s.starts_with("cd "))
        if (const size_t then = s.find(" && "); then != std::string_view::npos) s = s.substr(then + 4);
    const size_t sp = s.find(' ');
    if (sp == std::string_view::npos) return false;
    std::string_view w = s.substr(0, sp), arg = s.substr(sp + 1);
    arg = arg.substr(0, arg.find(' '));
    if (!arg.starts_with('-') && arg.find_first_of("./=") == std::string_view::npos) return false;  // (words that say something: "make sure ...")
    w = w.substr(w.rfind('/') + 1);
    if (const size_t v = w.find_last_not_of("0123456789."); v != std::string_view::npos && v && w[v] == '-') w = w.substr(0, v);  // ("g++-16")
    static constexpr std::string_view kTools[] = {"cc", "c++", "gcc", "g++", "clang", "clang++", "ld", "ar", "nvcc", "hipcc", "rustc", "cargo", "cmake", "ctest", "make", "gmake", "ninja", "iverilog", "vvp", "verilator", "yosys", "vivado"};
    return std::ranges::find(kTools, w) != std::end(kTools) || w.ends_with("-gcc") || w.ends_with("-g++") || w.starts_with("nextpnr-");
}

void set(BuildProblem& p, std::string_view path, u32 line, u32 col, u8 severity, std::string_view message, std::string_view code) {
    p.path = std::string(path);
    p.line = std::max(line, 1u);
    p.col = col;
    p.severity = severity;
    p.message = std::string(message.substr(0, kMaxJoined));
    p.code = std::string(code);
    p.notes.clear();
}

}  // namespace

// The endings of the files Vitis HLS's messages name.
constexpr std::string_view kHlsEndings[] = {"cpp", "c", "cc", "cxx", "h", "hpp", "hh"};

// Vivado's commands that read a design in, or open one.
constexpr std::string_view kReadsDesign[] = {"read_verilog", "read_vhdl", "read_bd", "read_ip", "read_xdc", "read_edif", "read_checkpoint", "open_checkpoint",
                                             "open_project", "create_project", "add_files", "import_files"};

bool BuildScan::tool_line(std::string_view text) {
    if (tool_held_ != kHeldNone) {
        if (tool_more(text)) return true;
        tool_flush();
    }
    if (text.empty()) return false;
    tool_command(text);
    if (tool_xsim(text)) return true;
    // pre-commit's hooks, a line each ("ruff......Failed"), what a failed one
    // printed under it.
    if (text.ends_with("Failed") || text.ends_with("Passed") || text.ends_with("Skipped"))
        if (const size_t dots = text.find("..."); dots != std::string_view::npos && dots > 0) {
            tool_hook_ = text.ends_with("Failed");
            tool_hook_name_ = std::string(trim(text.substr(0, dots)));
            tool_hook_id_.clear();
            return true;
        }
    // A Verilator model's own as it runs, its time before it ("[415000] %Error:
    // tb.sv:53: Assertion failed in tb.a_ok: 'assert' failed."): the problem,
    // its time kept; its "%Error: tb/tb.sv:53: Verilog $stop" folded into it.
    if (text[0] == '[')
        if (const size_t close = text.find("] %"); close != std::string_view::npos && close > 1 && text.substr(1, close - 1).find_first_not_of("0123456789") == std::string_view::npos) {
            const std::string_view rest = text.substr(close + 2);
            if (tool_line(rest) && tool_held_ == kHeldVerilator) {
                tool_problem_.message += " (time " + std::string(text.substr(1, close - 1)) + ")";
                tool_vl_timed_ = true;
            }
            return true;
        }
    if (text.starts_with("# ") && text.size() < 4096) {
        tool_echo_.assign(trim(text.substr(2)));
        // (Vivado's: a script that reads a design in is a build, before its
        // synthesis too: a file it does not find is an error at that line.)
        if (std::ranges::find(kReadsDesign, std::string_view(tool_echo_).substr(0, tool_echo_.find(' '))) != std::end(kReadsDesign)) prog_build_ = true;
    }
    // A simulation's end, its simulated time: Icarus's "tb.v:9: $finish
    // called at 100 (1ns)", Verilator's "- Verilator: $finish at 105ps;
    // walltime ...", xsim's "$finish called at time : 100 ns : File ...",
    // and their $fatal's, $stop's. (The line read on.)
    if (const size_t d = text.find('$'); d != std::string_view::npos && text.size() < 1024)
        for (const std::string_view call : {"$finish", "$fatal", "$stop"})
            if (text.substr(d).starts_with(call)) {
                std::string_view rest = text.substr(d + call.size());
                if (rest.starts_with('(')) rest = rest.substr(std::min(rest.find(')'), rest.size() - 1) + 1);  // ($fatal(1))
                for (const std::string_view at : {" called at time : ", " called at ", " at "})
                    if (rest.starts_with(at)) {
                        std::string_view when = rest.substr(at.size());
                        when = when.substr(0, std::min({when.find(';'), when.find(" : "), when.size()}));
                        if (!when.empty() && digit(when[0]) && sim_end_.empty()) {
                            sim_end_ = std::string(call) + " at " + std::string(trim(when));
                            outcome_changed();
                        }
                        break;
                    }
                break;
            }  // (Vivado's echo of a command it sources; the line read on)
    switch (text[0]) {
        case '%':  // Verilator's: "%Warning-WIDTH: a.v:3:5: message", "%Error: a.v:4:1: syntax error"
            if (text.starts_with("%Error") || text.starts_with("%Warning")) {
                const size_t colon = text.find(": ");
                if (colon == std::string_view::npos) return true;
                std::string_view code;
                if (const size_t dash = text.find('-'); dash < colon) code = text.substr(dash + 1, colon - dash - 1);
                Place p;
                if (!place_at_start(text.substr(colon + 2), &p, false) || !p.rest.starts_with(": ")) return true;  // ("%Error: Exiting due to 2 warning(s)")
                set(tool_problem_, p.path, p.line, p.col, text[1] == 'E' ? 1 : 2, trim(p.rest.substr(2)), code);
                tool_held_ = kHeldVerilator;
                tool_vl_timed_ = false;
                return true;
            }
            break;
        case 'E':
            if (text.starts_with("ERROR: ")) return tool_upper(text.substr(7), 1);
            break;
        case 'W':
            if (text.starts_with("WARNING: ")) return tool_upper(text.substr(9), 2);
            if (text.starts_with("Warning: ") && tool_run_ == kRunNextpnr) return tool_upper(text.substr(9), 2);  // (Yosys's name no place: not taken)
            break;
        case 'F':
            if (text.starts_with("FATAL: ")) return tool_upper(text.substr(7), 1);  // vvp's $fatal
            break;
        case 'C':
            if (text.starts_with("CRITICAL WARNING: [")) return tool_upper(text.substr(18), 2);  // Vivado's
            break;
        case 'S':
            if (text.starts_with("Shader baking failed: ERROR: ")) return tool_upper(text.substr(29), 1);  // qsb's, glslang's lines under it
            break;
        case 'I':
            if (text.starts_with("Info: ") && tool_run_ != kRunXsim) tool_run_ = kRunNextpnr;  // (nextpnr starts what it says so)
            break;
        case 'U':  // macOS's ld: "Undefined symbols for architecture arm64:", each symbol and its uses under it
            if (text.starts_with("Undefined symbols for architecture ") || text == "Undefined symbols:") {
                tool_problem_ = {};
                tool_held_ = kHeldMacUndefined;
                return true;
            }
            break;
        case 'd':  // and "duplicate symbol '_x' in:", the objects under it
            if (text.starts_with("duplicate symbol ") && text.ends_with(" in:")) {
                set(tool_problem_, "", 1, 0, 1, text.substr(0, text.size() - 4), "");
                tool_held_ = kHeldMacDuplicate;
                return true;
            }
            break;
        case 'p':  // Metal's compiled from source at run time: the file it was is the one a command named, or the project's one .metal file
            if (text.starts_with("program_source:")) {
                if (tool_metal_.empty() && !tool_metal_looked_ && by_name_) {
                    tool_metal_looked_ = true;
                    tool_metal_ = by_name_("*.metal");
                }
                if (!tool_metal_.empty()) return compiler_line(tool_metal_ + std::string(text.substr(14)));
            }
            break;
        case '-':
            if (text.starts_with("-- Running command `") || text.starts_with("-- Executing script file `")) tool_run_ = kRunYosys;
            else if (tool_hook_ && text.starts_with("- hook id: ")) tool_hook_id_ = std::string(trim(text.substr(11)));
            return false;
        case 'e':
        case 'w':  // spirv-val's "error: line 12: message" (the instruction's number in the module), the instruction under it
            if (text.starts_with("error: line ") || text.starts_with("warning: line ")) {
                const u8 sev = text[0] == 'e' ? 1 : 2;
                size_t i = sev == 1 ? 12 : 14;
                u32 n = 0;
                if (number_at(text, &i, &n) && text.substr(i).starts_with(": ")) {
                    std::string_view m = trim(text.substr(i + 2)), code;
                    if (m.starts_with("[VUID-"))
                        if (const size_t close = m.find("] "); close != std::string_view::npos) code = m.substr(1, close - 1), m = m.substr(close + 2);
                    set(tool_problem_, tool_spv_.empty() ? std::string_view("spirv-val") : std::string_view(tool_spv_), n, 0, sev, m, code);
                    tool_held_ = kHeldSpirv;
                    return true;
                }
            }
            break;
        case ' ': {
            const std::string_view t = trim(text);
            // The place under Ruff's, rustc's and naga's (codespan's) heading: " --> a.py:3:5", "┌─ s.wgsl:2:9".
            const size_t arrow = t.starts_with("--> ") ? 4 : t.starts_with("\xE2\x94\x8C\xE2\x94\x80 ") ? 7 : 0;
            Place q;
            if (arrow && tool_header_at_ + 1 == lines_ && place_at_start(t.substr(arrow), &q)) {
                std::string_view h = tool_header_, code;
                u8 sev = 2;
                if (const size_t n = rule_code(h)) {  // Ruff's "F401 [*] message"
                    code = h.substr(0, n);
                    h = trim(h.substr(n));
                    if (h.starts_with("[*] ")) h.remove_prefix(4);
                } else {  // "invalid-syntax: message", "error: message", "error[E0425]: message"
                    const size_t k = kebab(h);
                    const std::string_view word = h.substr(0, k);
                    h = h.substr(k);
                    if (h.starts_with('['))
                        if (const size_t close = h.find(']'); close != std::string_view::npos) code = h.substr(1, close - 1), h = h.substr(close + 1);
                    if (!h.starts_with(':') || word == "note" || word == "help") return true;  // (a note's own place: not a problem)
                    h = trim(h.substr(1));
                    if (word == "error" || word == "invalid-syntax") sev = 1;
                    if (word != "error" && word != "warning" && code.empty()) code = word;
                    if (h.empty()) h = word;
                }
                set(tool_problem_, q.path, q.line, q.col, sev, h, code);
                tool_held_ = kHeldDiagram;
                return true;
            }
            // pyright's "  /p/a.py:3:5 - error: message (reportX)", its message's other lines under it.
            if (text.starts_with("  ") && place_at_start(t, &q) && q.col && q.rest.starts_with(" - ")) {
                const std::string_view r = q.rest.substr(3);
                const u8 sev = r.starts_with("error: ") ? 1 : r.starts_with("warning: ") ? 2 : 0;
                if (!sev) return r.starts_with("information: ");
                set(tool_problem_, q.path, q.line, q.col, sev, trim(r.substr(sev == 1 ? 7 : 9)), "");
                tool_held_ = kHeldPyright;
                return true;
            }
            if (t.starts_with("|  yosys -- ") || t.starts_with("Yosys ")) tool_run_ = kRunYosys;  // (its banner)
            return false;
        }
        default: break;
    }
    return tool_place(text);
}

// A line that starts with a place, or a program's name: ld's, GNU as's,
// Yosys's, Icarus's, Verible's, Ruff's, ty's, tint's, the MSVC form's (DXC's,
// slangc's); and what could head Ruff's or naga's diagram, kept for the
// line under it.
bool BuildScan::tool_place(std::string_view text) {
    if (tool_hook_ && text.starts_with("Fixing ")) {  // pre-commit's hooks that fix files: each it fixed
        if (BuildProblem* p = add(trim(text.substr(7)), 1, 0, 2, "fixed by " + tool_hook_name_)) p->code = tool_hook_id_;
        return true;
    }
    // MSVC's linker and its command line, with no place in a file: "a.obj :
    // error LNK2019: ...", "LINK : fatal error LNK1104: ...", "cl : Command line error D8021 : ...".
    for (const std::string_view mark : {" : error LNK", " : fatal error LNK", " : warning LNK", " : Command line error D"})
        if (const size_t at = text.find(mark); at != std::string_view::npos && at < 512) {
            const std::string_view from = text.substr(at + mark.size());
            const size_t n = from.find_first_not_of("0123456789");
            if (n == 0 || n == std::string_view::npos || !(from.substr(n).starts_with(": ") || from.substr(n).starts_with(" : "))) continue;
            const std::string who(text.substr(0, at));
            const std::string_view name = std::string_view(who).substr(who.rfind('/') + 1);
            const bool own = name == "LINK" || name == "cl";
            if (BuildProblem* p = add(mark.ends_with('D') ? "cl" : "link", 1, 0, mark.contains("warning") ? 2 : 1,
                                      without_project(trim(from.substr(from.find(": ") + 2))) + (own ? "" : " (" + std::string(name) + ")")))
                p->code = std::string(mark.ends_with('D') ? "D" : "LNK") + std::string(from.substr(0, n));
            return true;
        }
    const size_t c = text.find(':', windows_folder(text) ? 3 : 0);  // (past a drive's own)
    if (c != std::string_view::npos) {
        // ld's "/usr/bin/ld: message", and the line under its "in function" (with no name before it).
        if (c + 1 < text.size() && text[c + 1] == ' ' && linker(text.substr(0, c))) return tool_ld(text.substr(c + 2), true);
        if (tool_ld_fn_at_ + 1 == lines_ && tool_ld(text, false)) return true;
        // collect2's and Clang's word that the link failed: a problem only when ld's own lines gave none.
        if (const std::string_view after = text.substr(c); after.starts_with(": error: ld returned ") || after.starts_with(": error: linker command failed")) {
            if (!tool_ld_found_) add("ld", 1, 0, 1, text.substr(c + 9));
            tool_ld_found_ = 0;
            tool_ld_fn_.clear();
            return true;
        }
        Place p;
        if (c + 1 < text.size() && digit(text[c + 1]) && place_at_start(text, &p)) {
            const std::string_view ext = extension(p.path);
            if (p.rest.starts_with(": ")) {
                std::string_view m = p.rest.substr(2), code;
                u8 sev = 0;
                if (hdl(ext) || assembly(ext) || ext == "f") {  // Yosys's "a.v:3: ERROR: ...", Icarus's of a file list's "files.f:1: ERROR: ...", GNU as's "a.s:5: Error: ...", and their warnings
                    if (m.starts_with("Error: ") || m.starts_with("ERROR: ")) sev = 1, m.remove_prefix(7);
                    else if (m.starts_with("Warning: ") || m.starts_with("WARNING: ")) sev = 2, m.remove_prefix(9);
                }
                if (hdl(ext) && !p.col && icarus_says(m)) return tool_icarus(p.path, p.line, m), true;
                if (!sev && m == "syntax error") sev = 1;  // Icarus's
                if (!sev && m.starts_with("sorry: ")) sev = 2;  // (Icarus's "not supported here" note: it goes on, so a passing run is not failed by it; one it cannot go past fails the build by its status)
                if (!sev && hdl(ext) && p.col) {  // Verible's: "a.sv:4:1-9: syntax error at token ...", "a.sv:2:1: message [Style: tabs] [no-tabs]"
                    if (m.starts_with("syntax error at ") || m.starts_with("preprocessing error at ")) sev = 1;
                    else if (const size_t open = m.rfind(" ["); m.ends_with(']') && open != std::string_view::npos) {
                        code = m.substr(open + 2, m.size() - open - 3);
                        if (!code.empty() && kebab(code) == code.size()) {
                            sev = 2;
                            m = m.substr(0, open);
                            if (const size_t style = m.rfind(" [Style: "); style != std::string_view::npos && m.ends_with(']')) m = m.substr(0, style);
                        } else {
                            code = {};
                        }
                    }
                }
                if (!sev && python(ext)) {  // Ruff's: "a.py:1:8: F401 [*] message", "a.py:1:7: invalid-syntax: message", and its pylint form "a.py:1: [F401] message"
                    if (const size_t n = rule_code(m); n && p.col) {
                        code = m.substr(0, n), m = trim(m.substr(n)), sev = 2;
                        if (m.starts_with("[*] ")) m.remove_prefix(4);
                    } else if (m.starts_with("invalid-syntax: ")) {
                        code = m.substr(0, 14), m.remove_prefix(16), sev = 1;
                    } else if (const size_t end = m.find("] "); (m.starts_with("error[") || m.starts_with("warning[")) && end != std::string_view::npos) {  // ty's "a.py:1:8: error[rule] message"
                        sev = m.starts_with("error[") ? 1 : 2;
                        const size_t open = m.find('[') + 1;
                        code = m.substr(open, end - open), m = m.substr(end + 2);
                    } else if (const size_t close = m.find("] "); m.starts_with('[') && close != std::string_view::npos && rule_code(m.substr(1, close - 1)) == close - 1) {
                        code = m.substr(1, close - 1), m = m.substr(close + 2), sev = 2;
                    }
                }
                if (!sev && tool_hook_ && !m.starts_with("error:") && !m.starts_with("warning:") && !m.starts_with("note:"))  // a failed pre-commit hook's own
                    sev = 1, code = tool_hook_id_;
                if (sev) {
                    if (BuildProblem* added = add(p.path, std::max(p.line, 1u), p.col, sev, trim(m))) added->code = std::string(code);
                    return true;
                }
            } else if (p.col && hdl(ext) && p.rest[0] == ':' && p.rest.size() > 1 && tool_ghdl(p.path, p.line, p.col, p.rest.substr(1))) {
                return true;
            } else if (p.col && (p.rest.starts_with(" error: ") || p.rest.starts_with(" warning: "))) {  // tint's "a.wgsl:3:5 error: message", its notes under it
                const u8 sev = p.rest[1] == 'e' ? 1 : 2;
                set(tool_problem_, p.path, p.line, p.col, sev, trim(p.rest.substr(sev == 1 ? 8 : 10)), "");
                tool_held_ = kHeldNotes;
                return true;
            } else if (p.col && (p.rest.starts_with(" - error ") || p.rest.starts_with(" - warning "))) {  // TypeScript's on a terminal, "src/a.ts:3:5 - error TS2322: message"
                const u8 sev = p.rest[3] == 'e' ? 1 : 2;
                const std::string_view m = p.rest.substr(sev == 1 ? 9 : 11);
                if (const size_t colon = m.find(": "); colon != std::string_view::npos && colon > 0 && m.substr(0, colon).find(' ') == std::string_view::npos) {
                    set(tool_problem_, p.path, p.line, p.col, sev, trim(m.substr(colon + 2)), m.substr(0, colon));
                    tool_held_ = kHeldTsc;
                    return true;
                }
            }
        } else if (c > 2 && text[c - 1] == ')' && c + 1 < text.size() && text[c + 1] == ' ') {
            // The MSVC form: DXC's "a.hlsl(12,5): error: ...", FXC's "a.hlsl(12,5-9): error X3000: ...", slangc's "a.slang(12): error 30015: ...".
            const size_t open = text.rfind('(', c);
            size_t i = open + 1;
            u32 line = 0, col = 0, end = 0;
            if (open != std::string_view::npos && open > 0 && number_at(text, &i, &line)) {
                if (i < c && text[i] == ',' && (++i, number_at(text, &i, &col)) && i < c && text[i] == '-') ++i, number_at(text, &i, &end);
                std::string_view m = text.substr(c + 2), code;
                const u8 sev = m.starts_with("error") ? 1 : m.starts_with("fatal error") ? 1 : m.starts_with("warning") ? 2 : 0;
                if (i + 1 == c && sev) {
                    m.remove_prefix(m.starts_with("error") ? 5 : m.starts_with("fatal error") ? 11 : 7);
                    if (const size_t colon = m.find(": "); m.starts_with(' ') && colon != std::string_view::npos && m.substr(1, colon - 1).find(' ') == std::string_view::npos)
                        code = m.substr(1, colon - 1), m = m.substr(colon);
                    if (m.starts_with(": ")) {
                        set(tool_problem_, text.substr(0, open), line, col, sev, without_project(trim(m.substr(2))), code);
                        tool_held_ = code.starts_with("TS") ? kHeldTsc : kHeldNotes;  // (TypeScript's "src/a.ts(3,5): error TS2322: ...")
                        return true;
                    }
                }
            }
        }
    }
    // What could head a diagram whose place is on the next line.
    const bool rule = rule_code(text) != 0;
    if (const size_t k = rule ? 0 : kebab(text); rule || (k && (text.substr(k).starts_with(": ") || text.substr(k).starts_with('[')))) {
        tool_header_.assign(text.substr(0, kMaxJoined));
        tool_header_at_ = lines_;
    }
    return false;
}

// What Icarus says of a construct it cannot read, with no more to it.
bool BuildScan::icarus_says(std::string_view m) { return m == "syntax error" || m.starts_with("sorry: ") || m == "error: Invalid module item."; }

// Icarus's errors with no more to them than that the parser lost its way:
// "a.sv:3: syntax error", "a.sv:3: error: Invalid module item.", a line
// each of the construct it cannot read, and its "sorry: ... not supported".
// The run of them on lines one after another is one problem ("syntax error,
// and 5 more to line 8"), led by its "sorry:" where there is one; one that
// begins at a construct Icarus has not got (a covergroup) says so. It is held
// until a line that is not of the run, however the output comes in.
void BuildScan::tool_icarus(std::string_view file, u32 line, std::string_view m) {
    BuildProblem& b = tool_problem_;
    if (tool_held_ != kHeldIcarus) {
        // (A "sorry:" alone a warning: Icarus goes on, so a run that passes
        // is not failed by it; a syntax error in its run makes it an error.)
        set(b, file, line, 0, m.starts_with("sorry: ") ? 2 : 1, m.starts_with("error: ") ? m.substr(7) : m, "");
        tool_held_ = kHeldIcarus;
        const std::string path = resolve(file);
        tool_icarus_n_ = 1, tool_icarus_to_ = line, tool_icarus_at_ = lines_;
        tool_icarus_sorry_.clear(), tool_icarus_hint_.clear();
        if (m.starts_with("sorry: ")) tool_icarus_sorry_ = std::string(m);
        // (What is on its line: a construct Icarus has not got, said.)
        if (prefix_.empty())
            if (FILE* f = std::fopen(path.c_str(), "rb")) {
                char buf[4096];
                for (u32 at = 1; std::fgets(buf, sizeof buf, f); ++at) {
                    if (at < line) continue;
                    const std::string_view t = trim(std::string_view(buf));
                    for (const auto& [word, hint] : {std::pair<std::string_view, std::string_view>{"covergroup", "Icarus has no covergroups: guard them with `ifndef __ICARUS__"},
                                                     {"constraint", "Icarus has no constraints (randomize): guard them with `ifndef __ICARUS__"},
                                                     {"property", "Icarus has no concurrent assertions: guard them with `ifndef __ICARUS__"},
                                                     {"sequence", "Icarus has no concurrent assertions: guard them with `ifndef __ICARUS__"},
                                                     {"interface", "Icarus has no interfaces before version 13"}})
                        if (t.starts_with(word) && (t.size() == word.size() || !std::isalnum(static_cast<unsigned char>(t[word.size()])))) tool_icarus_hint_ = hint;
                    break;
                }
                std::fclose(f);
            }
        if (!tool_icarus_hint_.empty()) b.message += ". " + tool_icarus_hint_;
        return;
    }
    if (m == "syntax error" || m == "error: Invalid module item.") {
        b.severity = 1;
        if (line > tool_icarus_to_) ++tool_icarus_n_;
    } else if (tool_icarus_sorry_.empty()) {
        tool_icarus_sorry_ = std::string(m);
    }
    tool_icarus_to_ = std::max(tool_icarus_to_, line);
    std::string said = tool_icarus_sorry_.empty() ? std::string("syntax error") : tool_icarus_sorry_;
    if (tool_icarus_n_ > 1) said += std::format(" (and {} more, to line {})", tool_icarus_n_ - 1, tool_icarus_to_);
    if (!tool_icarus_hint_.empty()) said += ". " + tool_icarus_hint_;
    b.message = std::move(said);
}

// A line after "ERROR: ", "WARNING: ", "FATAL: ": Vivado's "[Synth 8-439]
// message [path:line]", glslang's and vvp's "path:line: message" (qsb's with
// no path: the file its command named), or Yosys's and nextpnr's with no
// place (nextpnr's "(on line 3)" of the pin file its command named:
// nextpnr_pins).
bool BuildScan::tool_upper(std::string_view rest, u8 sev) {
    // (first: nextpnr-xilinx's "[current_design] isn't supported, ignoring
    // (on line 50)" has no code of Vivado's in its brackets)
    if (const size_t on = rest.rfind(" (on line "); tool_run_ == kRunNextpnr && !tool_pcf_.empty() && on != std::string_view::npos && rest.ends_with(')')) {
        size_t i = on + 10;
        u32 line = 0;
        if (number_at(rest, &i, &line) && i + 1 == rest.size()) return add(tool_pcf_, std::max(line, 1u), 0, sev, trim(rest.substr(0, on))), true;
    }
    if (rest.starts_with('[')) {
        const size_t close = rest.find("] ");
        if (close == std::string_view::npos) return false;
        const std::string_view code = rest.substr(1, close - 1);
        std::string_view m = trim(rest.substr(close + 2)), path;
        u32 line = 0, col = 0;
        if (const size_t open = m.rfind('['); m.ends_with(']') && open != std::string_view::npos) {
            std::string_view where = m.substr(open + 1, m.size() - open - 2);
            u32 last = 0;
            size_t colon = where.rfind(':'), i = colon + 1;
            if (colon != std::string_view::npos && colon > 0 && number_at(where, &i, &last) && i == where.size()) {
                where = where.substr(0, colon), line = last;
                colon = where.rfind(':'), i = colon + 1;
                if (colon != std::string_view::npos && colon > 0 && number_at(where, &i, &last) && i == where.size()) where = where.substr(0, colon), col = line, line = last;
                path = where;
                m = trim(m.substr(0, open));
            }
        }
        // (The simulator's, "File "/p/tb.sv" Line 12 : The ... is not supported yet".)
        if (path.empty() && m.starts_with("File \""))
            if (const size_t end = m.find("\" Line "); end != std::string_view::npos && end > 6) {
                size_t i = end + 7;
                if (number_at(m, &i, &line) && m.substr(i).starts_with(" : ")) path = m.substr(6, end - 6), m = trim(m.substr(i + 3));
            }
        // (Synthesis's, as a script's: "Command failed: ERROR: [Common 17-69] Command failed: Synthesis failed ...".)
        if (const size_t again = m.rfind("ERROR: [" + std::string(code) + "] "); again != std::string_view::npos) m = m.substr(again + code.size() + 10);
        if (path.empty() && code.starts_with("HLS ")) {
            // (Vitis HLS's: "... (fir.cpp:5:1)", or among its words "('bins_load', fir.cpp:31->fir.cpp:39)",
            // where the first is the line and the rest what it was inlined into.)
            for (size_t dot = m.find('.'); dot != std::string_view::npos && path.empty(); dot = m.find('.', dot + 1)) {
                const size_t colon = m.find(':', dot);
                if (colon == std::string_view::npos) break;
                const std::string_view ending = m.substr(dot + 1, colon - dot - 1);
                size_t i = colon + 1;
                if (std::ranges::find(kHlsEndings, ending) == std::end(kHlsEndings) || !number_at(m, &i, &line)) continue;
                size_t from = m.find_last_of(" (,'<>", dot);
                from = from == std::string_view::npos ? 0 : from + 1;
                path = m.substr(from, colon - from);
                if (i < m.size() && m[i] == ':' && number_at(m, &++i, &col) && from && m[from - 1] == '(' && i + 1 == m.size()) m = trim(m.substr(0, from - 1));
            }
        }
        // (No file: the line of the script it sources whose command it echoed
        // last, where the script is here and has it; else none, as the
        // Problems tab's "No file".)
        std::string script;
        if (path.empty() && !tool_tcl_.empty() && !tool_echo_.empty() && exists_) {
            const std::string file = resolve(tool_tcl_);
            if (FILE* f = std::fopen(file.c_str(), "rb")) {
                std::string text;
                char buf[8192];
                for (size_t n; text.size() < (4u << 20) && (n = std::fread(buf, 1, sizeof buf, f)) > 0;) text.append(buf, n);
                std::fclose(f);
                u32 at = 1;
                for (size_t k = 0; k <= text.size(); ++at) {
                    const size_t nl = std::min(text.find('\n', k), text.size());
                    if (trim(std::string_view(text).substr(k, nl - k)) == tool_echo_) {
                        script = file, line = at;
                        break;
                    }
                    k = nl + 1;
                }
            }
            if (!script.empty()) path = script;
        }
        if (path.empty() && engine_ && !prog_build_) return true;  // (a board being loaded, not a build: its failure said by its progress, buildprogress.cpp)
        BuildProblem* added = nullptr;
        if (!path.empty()) {
            added = add(path, std::max(line, 1u), col, sev, m);
        } else if (count_ < kMaxProblems && seen_problems_.insert("\0vivado\0" + std::string(code) + std::string(m)).second) {
            ++count_;
            added = &found_.emplace_back();
            added->severity = sev;
            added->message = std::string(m.substr(0, 600));  // (as add keeps, buildscan.cpp kMaxMessage)
            added->out_line = lines_;
        }
        if (added) added->code = std::string(code);
        return true;
    }
    if (rest.size() > 1 && rest[0] == ':' && digit(rest[1])) {
        size_t i = 1;
        u32 line = 0;
        number_at(rest, &i, &line);
        if (!rest.substr(i).starts_with(": ")) return false;
        const std::string_view m = glslang_message(rest.substr(i + 2));
        if (m != "compilation terminated") add(tool_qsb_.empty() ? std::string_view("qsb") : std::string_view(tool_qsb_), std::max(line, 1u), 0, sev, m);
        return true;
    }
    if (rest.starts_with('"'))  // Vivado's simulator's "/p/tb.sv" Line 4: Timing violation in scope ...
        if (const size_t end = rest.find("\" Line "); end != std::string_view::npos && end > 1) {
            size_t i = end + 7;
            u32 line = 0;
            if (number_at(rest, &i, &line) && rest.substr(i).starts_with(": ")) return add(rest.substr(1, end - 1), std::max(line, 1u), 0, sev, trim(rest.substr(i + 2))), true;
        }
    Place p;
    if (place_at_start(rest, &p, false) && p.rest.starts_with(": ")) {
        const std::string_view m = glslang_message(p.rest.substr(2));
        if (m != "compilation terminated") add(p.path, std::max(p.line, 1u), p.col, sev, m);  // (what follows an error, not one of its own)
        return true;
    }
    if (tool_run_ == kRunYosys && sev == 1) {
        add("yosys", 1, 0, 1, trim(rest));
        return true;
    }
    if (tool_run_ == kRunNextpnr) {
        // (an IO with no pin, or on one the chip has not got: the pin file's fault, on no line it says)
        const bool pins = !tool_pcf_.empty() && rest.find("constrain") != std::string_view::npos && rest.find("IO ") != std::string_view::npos;
        add(pins ? std::string_view(tool_pcf_) : std::string_view("nextpnr"), 1, 0, sev, trim(rest));
        return true;
    }
    return false;
}

// GHDL's, after a place in a VHDL source: "error: no declaration for "x"",
// "warning: ... [-Wshared]", and as it simulates, with the time, an
// assertion's or a report's: "@800ns:(assertion error): led wrapped wrongly"
// (a note's or a passing report's is no problem). False: not one of its.
bool BuildScan::tool_ghdl(std::string_view path, u32 line, u32 col, std::string_view m) {
    u8 sev = 0;
    std::string_view when, code;
    if (m.starts_with("error: ")) sev = 1, m.remove_prefix(7);
    else if (m.starts_with("warning: ")) sev = 2, m.remove_prefix(9);
    else if (const size_t open = m.find(":("), close = m.find("): "); m.starts_with('@') && open != std::string_view::npos && close != std::string_view::npos && open < close) {
        const std::string_view kind = m.substr(open + 2, close - open - 2);
        sev = kind.ends_with(" error") || kind.ends_with(" failure") ? 1 : kind.ends_with(" warning") ? 2 : 0;
        when = m.substr(1, open - 1), m.remove_prefix(close + 3);
        if (!sev) return true;
    }
    if (!sev) return false;
    if (const size_t open = m.rfind(" [-W"); m.ends_with(']') && open != std::string_view::npos) code = m.substr(open + 2, m.size() - open - 3), m = m.substr(0, open);
    if (BuildProblem* added = add(path, std::max(line, 1u), col, sev, std::string(trim(m)) + (when.empty() ? "" : " (at " + std::string(when) + ")"))) added->code = std::string(code);
    return true;
}

// A linker's line, after its name ("/usr/bin/ld: "), or the line under its
// "in function" (with no name). Its place: "a.o:/src/a.c:12" (from the
// debug information), "a.c:(.text+0x1c)" (the object's source, no line),
// "b.o:(.data+0x0)" (an object, no source); none ("cannot find -lfoo").
// False: not a linker's line.
bool BuildScan::tool_ld(std::string_view body, bool prefixed) {
    u8 sev = 1;
    // (An old ld with a new libc, as Vivado's simulator brings its own: "error in crt1.o(.sframe); no .sframe will be created": a table left out, the link done.)
    if (body.starts_with("error in ") && body.ends_with(" will be created")) return prefixed;
    if (body.starts_with("warning: ")) sev = 2, body.remove_prefix(9);
    else if (body.starts_with("error: ")) body.remove_prefix(7);
    else if (body.starts_with("note: ") || body.starts_with("NOTE: ")) return prefixed;
    std::string_view where, m = body;
    if (const size_t colon = body.find(": "); colon != std::string_view::npos && body.substr(0, colon).find(' ') == std::string_view::npos)
        where = body.substr(0, colon), m = body.substr(colon + 2);
    if (!prefixed && where.find(":(") == std::string_view::npos) return false;
    if (m.starts_with("note: ") || m.starts_with("NOTE: ")) {  // ("ld: libc.a(closer.o): note: the message above does not take
        // linker garbage collection into account": a note of the problem above it, not one of its own)
        if (tool_ld_last_ && tool_ld_last_ == count_ && !found_.empty() && found_.back().notes.size() < kMaxNotes)
            found_.back().notes.push_back({"", 0, 0, std::string(trim(m.substr(6)).substr(0, kMaxJoined))});
        return true;
    }
    if (m.starts_with("warning: ")) sev = 2, m.remove_prefix(9);
    if (m.starts_with("in function `") || m.starts_with("In function `")) {
        m.remove_prefix(13);
        tool_ld_fn_ = std::string(m.substr(0, m.find('\'')));
        tool_ld_fn_at_ = lines_;
        return true;
    }
    std::string_view other;  // "...; a.o:/src/a.c:3: first defined here"
    if (const size_t semi = m.find("; "); semi != std::string_view::npos && m.ends_with(": first defined here"))
        other = m.substr(semi + 2, m.size() - semi - 22), m = m.substr(0, semi);
    u32 line = 0;
    std::string path = where.empty() ? std::string() : tool_ld_source(where, &line);
    std::string message(m);
    // A library's own source, named bare and not on this machine (newlib's
    // "closer.c:(.text._close_r+0xc): warning: _close is not implemented"):
    // no place, the source and function named.
    if (!path.empty() && !line && path.find('/') == std::string::npos && exists_ && !exists_(resolve(path))) {
        message += " (" + path + (tool_ld_fn_.empty() ? std::string() : ", in `" + tool_ld_fn_ + "'") + ")";
        path = "ld";
    } else if (path.empty()) {
        if (!where.empty()) message += " (" + std::string(where.substr(0, where.find(":("))) + ")";
        path = "ld";
    } else if (!line && !tool_ld_fn_.empty()) {
        message += " in `" + tool_ld_fn_ + "'";
    }
    ++tool_ld_found_;
    BuildProblem* added = add(path, std::max(line, 1u), 0, sev, message);
    tool_ld_last_ = added ? count_ : 0;
    if (added && !other.empty()) {
        u32 at = 0;
        const std::string first = tool_ld_source(other, &at);
        if (first.empty()) added->notes.push_back({"", 0, 0, "first defined in " + std::string(other.substr(0, other.find(":(")))});
        else added->notes.push_back({resolve(first), std::max(at, 1u), 0, "first defined here"});
    }
    return true;
}

// Where ld says something is ("/tmp/cc1.o:/src/a.c:12", "a.c:(.text+0x1c)",
// "CMakeFiles/app.dir/src/a.c.o", "libx.a(a.o)"): its source file as
// written (empty when it names none: an object not named for one) and its
// line (0: not said).
std::string BuildScan::tool_ld_source(std::string_view where, u32* line) {
    *line = 0;
    if (const size_t section = where.find(":("); section != std::string_view::npos) where = where.substr(0, section);
    if (const size_t colon = where.rfind(':'); colon != std::string_view::npos) {
        size_t i = colon + 1;
        u32 n = 0;
        if (number_at(where, &i, &n) && i == where.size()) *line = n, where = where.substr(0, colon);
    }
    if (const size_t colon = where.rfind(':'); colon != std::string_view::npos) where = where.substr(colon + 1);  // (the object before the source)
    if (where.ends_with(')'))  // an archive's member
        if (const size_t open = where.rfind('('); open != std::string_view::npos) where = where.substr(open + 1, where.size() - open - 2);
    const std::string_view ext = extension(where);
    if (source(ext)) return std::string(where);
    if (ext != "o" && ext != "obj") return {};
    *line = 0;
    const std::string_view stem = where.substr(0, where.size() - ext.size() - 1);  // CMake's objects are named for their sources: src/a.c.o
    if (!source(extension(stem))) return {};
    if (const size_t dir = stem.find(".dir/"); dir != std::string_view::npos) return std::string(stem.substr(dir + 5));  // (CMakeFiles/app.dir/src/a.c.o: the source's path in the project)
    return std::string(stem.substr(stem.rfind('/') + 1));
}

// The line under a problem held: part of it (true), or not (it is added).
bool BuildScan::tool_more(std::string_view text) {
    BuildProblem& p = tool_problem_;
    auto note = [&](std::string_view path, u32 line, u32 col, std::string_view message) {
        if (p.notes.size() < kMaxNotes) p.notes.push_back({path.empty() ? std::string() : resolve(path), line, col, std::string(message.substr(0, kMaxJoined))});
    };
    switch (tool_held_) {
        case kHeldVerilator: {  // "   : ... note: In instance 'top.u0'", "   a.v:2:28: ... Location of other write", its source and carets
            if (tool_vl_timed_ && text.starts_with("%Error: ") && (text.ends_with(": Verilog $stop") || text.ends_with(": Verilog $finish"))) {
                Place q;  // (the $stop an assertion's failure ends the run with: a note of it, its path the fuller)
                if (place_at_start(text.substr(8), &q, false) && q.line == p.line && q.path.ends_with(p.path)) {
                    if (q.path.size() > p.path.size()) p.path = std::string(q.path);
                    note({}, 0, 0, trim(q.rest.substr(q.rest.starts_with(": ") ? 2 : 0)));
                    tool_vl_timed_ = false;
                    return true;
                }
            }
            if (text.empty() || text[0] != ' ') return false;
            const std::string_view t = trim(text);
            Place q;
            if (t.starts_with(": ... ")) {
                std::string_view m = t.substr(6);
                if (m.starts_with("note: ")) m.remove_prefix(6);
                note({}, 0, 0, m);
            } else if (place_at_start(t, &q, false) && q.rest.starts_with(": ")) {
                std::string_view m = trim(q.rest.substr(2));
                if (m.starts_with("... ")) m.remove_prefix(4);
                if (!m.empty()) note(q.path, std::max(q.line, 1u), q.col, m);
            }
            return true;
        }
        case kHeldDiagram:  // the diagram under Ruff's, naga's or rustc's place, "= more" lines in it
            if (text.empty() || (text[0] != ' ' && !digit(text[0]))) return false;
            if (const std::string_view t = trim(text); t.starts_with("= ")) note({}, 0, 0, t.substr(2));
            // rustc's other places in the diagram, each a note at its line:
            // "3 |     let first = &v[0];", and under it "  |     - immutable borrow occurs here".
            if (const size_t bar = text.find('|'); bar != std::string_view::npos && p.path.ends_with(".rs")) {
                if (digit(trim(text.substr(0, bar)).empty() ? ' ' : trim(text.substr(0, bar))[0])) {
                    size_t i = text.find_first_not_of(' ');
                    tool_diagram_line_ = 0;
                    number_at(text, &i, &tool_diagram_line_);
                } else if (const size_t mark = text.find_first_not_of(' ', bar + 1); tool_diagram_line_ && mark != std::string_view::npos && text[mark] == '-') {
                    const size_t said = text.find_first_not_of('-', mark);
                    if (said != std::string_view::npos && text[said] == ' ' && text.find_first_of("^|", said) == std::string_view::npos)
                        note(p.path, tool_diagram_line_, static_cast<u32>(mark - bar - 1), trim(text.substr(said)));
                }
            }
            return true;
        case kHeldIcarus: {  // another line of its run, of the same file
            Place q;
            if (!place_at_start(text, &q) || q.col || !q.rest.starts_with(": ") || q.path != p.path || q.line < p.line || q.line > tool_icarus_to_ + 2) return false;
            const std::string_view m = q.rest.substr(2);
            if (!icarus_says(m)) return false;
            tool_icarus(q.path, q.line, m);
            return true;
        }
        case kHeldPyright:  // its message's other lines, four spaces in
            if (!text.starts_with("    ")) return false;
            if (p.message.size() < kMaxJoined) p.message += "; " + std::string(trim(text).substr(0, kMaxJoined - p.message.size()));
            return true;
        case kHeldNotes: {  // the source and carets under tint's or the MSVC form's problem, and its notes (tint's after a blank line)
            if (text.empty() || text[0] == ' ' || text[0] == '^' || text[0] == '~') return true;
            Place q;
            if (place_at_start(text, &q) && q.col && q.rest.starts_with(" note: ")) {
                note(q.path, q.line, q.col, trim(q.rest.substr(7)));
                return true;
            }
            if (const size_t c = text.find("): note"); c != std::string_view::npos) {
                const size_t open = text.rfind('(', c);
                size_t i = open + 1;
                u32 line = 0, col = 0;
                const size_t colon = text.find(": ", c + 7);
                if (open != std::string_view::npos && open > 0 && number_at(text, &i, &line) && colon != std::string_view::npos) {
                    if (text[i] == ',') ++i, number_at(text, &i, &col);
                    note(text.substr(0, open), line, col, trim(text.substr(colon + 2)));
                    return true;
                }
            }
            return false;
        }
        case kHeldTsc:  // TypeScript's: more of its message, two spaces in and more
            if (text.starts_with("  ")) {
                if (p.message.size() < kMaxJoined) p.message += " " + std::string(trim(text).substr(0, kMaxJoined - p.message.size()));
                return true;
            }
            if (!text.empty()) return false;
            tool_held_ = kHeldTscSource;
            return true;
        case kHeldTscSource: {  // on a terminal, after a blank line: the source line with its number and squiggles, and the places it goes on to name
            const std::string_view t = trim(text);
            Place q;
            if (text.starts_with("  ") && place_at_start(t, &q) && q.col && q.rest.starts_with(" - ")) {
                note(q.path, q.line, q.col, trim(q.rest.substr(3)));
                return true;
            }
            const size_t n = std::min(text.find_first_not_of("0123456789"), text.size());
            return text.empty() || text[0] == ' ' || (n > 0 && n < text.size() && text[n] == ' ');
        }
        case kHeldSpirv:  // the instruction, disassembled
            if (text.empty() || text[0] != ' ') return false;
            if (p.notes.empty()) note({}, 0, 0, trim(text));
            return true;
        case kHeldMacUndefined: {  // '  "_helper", referenced from:', '      _main in a.c.o'
            if (text.starts_with("  \"")) {
                tool_flush();
                tool_held_ = kHeldMacUndefined;
                const std::string_view sym = text.substr(3, text.find('"', 3) - 3);
                set(p, "", 1, 0, 1, "undefined symbol: " + std::string(sym), "");
                return true;
            }
            if (text.starts_with("      ") && !p.message.empty()) {
                const std::string_view t = trim(text);
                const size_t in = t.rfind(" in ");
                u32 line = 0;
                const std::string src = in == std::string_view::npos ? std::string() : tool_ld_source(t.substr(in + 4), &line);
                if (p.path.empty()) {
                    p.path = src.empty() ? "ld" : src;
                    p.message += " (referenced from " + std::string(t) + ")";
                } else {
                    note(src, 1, 0, src.empty() ? "also referenced from " + std::string(t) : "also referenced from " + std::string(t.substr(0, in)));
                }
                return true;
            }
            if (text.starts_with("ld: symbol(s) not found")) {
                tool_flush();
                return true;
            }
            return false;
        }
        case kHeldMacDuplicate:  // "    /p/CMakeFiles/app.dir/src/a.c.o", each object with it
            if (text.size() > 4 && text.starts_with("    ") && text[4] != ' ') {
                const std::string_view obj = trim(text);
                u32 line = 0;
                const std::string src = tool_ld_source(obj, &line);
                if (p.path.empty()) {
                    p.path = src.empty() ? "ld" : src;
                    if (src.empty()) p.message += " (in " + std::string(obj) + ")";
                } else {
                    note(src, 1, 0, src.empty() ? "also in " + std::string(obj) : std::string("also defined here"));
                }
                return true;
            }
            if (text.starts_with("ld: ") && text.find(" duplicate symbol") != std::string_view::npos) {
                tool_flush();
                return true;
            }
            return false;
        default: return false;
    }
}

void BuildScan::tool_flush() {
    const u8 held = tool_held_;
    tool_held_ = kHeldNone;
    BuildProblem& p = tool_problem_;
    if (held == kHeldNone || p.message.empty()) return;
    if (held == kHeldPyright && p.message.ends_with(')'))  // its rule, after its message: "(reportUndefinedVariable)"
        if (const size_t open = p.message.rfind(" ("); open != std::string::npos && p.message.compare(open + 2, 6, "report") == 0) {
            p.code = p.message.substr(open + 2, p.message.size() - open - 3);
            p.message.resize(open);
        }
    if (held == kHeldMacUndefined || held == kHeldMacDuplicate) {
        if (p.path.empty()) p.path = "ld";
        ++tool_ld_found_;
    }
    if (BuildProblem* added = add(p.path, p.line, p.col, p.severity, p.message)) {
        added->code = std::move(p.code);
        added->notes = std::move(p.notes);
        if (held == kHeldIcarus) added->out_line = tool_icarus_at_;  // (the line its run began on)
    }
    p = {};
}

// What a design says as Vivado's simulator runs it ($error, an assertion,
// VHDL's report), its message over the line that says when and where:
//   Error: q is 10, not 9
//   Time: 116 ns  Iteration: 0  Process: /tb/Initial7_2  Scope: tb  File: /p/tb.sv Line: 11
// A concurrent assertion's is "ERROR: Assertion failed." over "Time: 25 ns
// Started: 15 ns Scope: /tb File: /p/tb.sv Line:11"; with a message of its
// own, that line comes before the message and its own. VHDL's says no line.
bool BuildScan::tool_xsim(std::string_view text) {
    if (text.starts_with("****** xsim v") || text.starts_with("source xsim.dir/")) return tool_run_ = kRunXsim, true;
    if (tool_run_ == kRunXsim && text.starts_with("INFO: [Common 17-206] Exiting xsim ")) return tool_run_ = kRunNone, tool_xsim_said_.clear(), true;
    if (text.starts_with("Time: ") && (text.find(" Iteration: ") != std::string_view::npos || text.find(" Started: ") != std::string_view::npos)) {
        const size_t f = text.find(" File: ");
        if (f == std::string_view::npos) return false;
        std::string_view path = trim(text.substr(f + 7));
        u32 line = 0;
        if (const size_t l = path.rfind(" Line:"); l != std::string_view::npos) {
            size_t i = path.find_first_not_of(' ', l + 6);
            if (i != std::string_view::npos && number_at(path, &i, &line)) path = trim(path.substr(0, l));
        }
        if (tool_xsim_said_.empty() || lines_ > tool_xsim_at_ + 20) return tool_run_ == kRunXsim;
        const std::string said = std::move(tool_xsim_said_);
        tool_xsim_said_.clear();
        // (VHDL's: the one line of the file that has the message in quotes, else its process's.)
        if (!line && exists_) {
            const std::string file = resolve(std::string(path));
            if (FILE* in = std::fopen(file.c_str(), "rb")) {
                std::string all;
                char buf[8192];
                for (size_t n; all.size() < (4u << 20) && (n = std::fread(buf, 1, sizeof buf, in)) > 0;) all.append(buf, n);
                std::fclose(in);
                const std::string quoted = "\"" + said + "\"";
                if (const size_t at = all.find(quoted); at != std::string::npos && all.find(quoted, at + 1) == std::string::npos) line = 1 + static_cast<u32>(std::count(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(at), '\n'));
            }
        }
        if (const size_t p = text.find("/line__"); !line && p != std::string_view::npos) {
            size_t i = p + 7;
            (void)number_at(text, &i, &line);
        }
        if (BuildProblem* added = add(path, std::max(line, 1u), 0, tool_xsim_sev_, said)) added->out_line = tool_xsim_at_;
        return true;
    }
    for (const auto& [word, sev] : std::initializer_list<std::pair<std::string_view, u8>>{{"Error: ", 1}, {"Fatal: ", 1}, {"Failure: ", 1}, {"Warning: ", 2}})
        if (text.starts_with(word)) {
            tool_xsim_said_ = std::string(trim(text.substr(word.size())).substr(0, kMaxJoined)), tool_xsim_sev_ = sev, tool_xsim_at_ = lines_;
            return false;
        }
    if (text.starts_with("ERROR: Assertion failed.")) {
        tool_xsim_said_ = "Assertion failed", tool_xsim_sev_ = 1, tool_xsim_at_ = lines_;
        return tool_run_ == kRunXsim;
    }
    if (!tool_xsim_said_.empty()) {  // (the message's other lines)
        if (tool_run_ != kRunXsim || lines_ > tool_xsim_at_ + 8) tool_xsim_said_.clear();
        else if (tool_xsim_said_.size() + text.size() < kMaxJoined) tool_xsim_said_ += " " + std::string(trim(text));
    }
    return false;
}

// The script Vivado's command sources ("vivado -mode batch -source build.tcl").
void BuildScan::tool_script(std::string_view text) {
    const size_t at = text.find(" -source ");
    if (at == std::string_view::npos) return;
    const std::string_view s = trim(text.substr(at + 9));
    tool_tcl_ = std::string(s.substr(0, s.find(' ')));
    tool_echo_.clear();
}

// A command as make echoes it ("qsb -o x.qsb a.frag"), or Ninja shows one
// that failed ("cd /p && /usr/bin/qsb ..."): the files its tool's lines
// leave out, and whose bare "ERROR:" lines are whose.
void BuildScan::tool_command(std::string_view text) {
    if (tool_hook_ && runs_command(text)) tool_hook_ = false;  // (pre-commit is done: what comes after is the build's)
    size_t sp = text.find(' ');
    if (sp == std::string_view::npos) return;
    std::string_view w = text.substr(0, sp);
    if (w == "cd" || w == "mkdir") {
        const size_t then = text.find(" && ");
        if (then == std::string_view::npos) return;
        text = text.substr(then + 4);
        if ((sp = text.find(' ')) == std::string_view::npos) return;
        w = text.substr(0, sp);
    }
    if (text.ends_with(".metal")) tool_metal_ = std::string(text.substr(text.rfind(' ') + 1));  // (a program given the file it compiles at run time)
    w = w.substr(w.rfind('/') + 1);
    if (w.empty()) return;
    auto last = [&] {  // its last word, not an option
        std::string_view s = trim(text);
        s = s.substr(s.rfind(' ') + 1);
        return s.starts_with('-') ? std::string() : std::string(s);
    };
    switch (w[0]) {
        case 'q':
            if (w == "qsb") tool_qsb_ = last();
            break;
        case 's':
            if (w == "spirv-val") tool_spv_ = last();
            break;
        case 'y':
            if (w == "yosys") tool_run_ = kRunYosys;
            break;
        case 'v':
            if (w == "vivado") tool_script(text);
            break;
        case 'n':
            if (w.starts_with("nextpnr-")) {
                tool_run_ = kRunNextpnr;
                tool_pcf_ = std::string(nextpnr_pins(text));
            }
            break;
        case 'm':
        case 'x':
            if (w == "metal" || w == "xcrun")
                for (std::string_view s = text; !s.empty();) {
                    const size_t b = s.find(' ');
                    const std::string_view word = s.substr(0, b);
                    if (word.ends_with(".metal")) tool_metal_ = std::string(word);
                    s = b == std::string_view::npos ? std::string_view{} : s.substr(b + 1);
                }
            break;
        default: break;
    }
}

void BuildScan::tool_end() {
    tool_flush();
    tool_hook_ = false;
    tool_header_.clear();
}

}  // namespace blit

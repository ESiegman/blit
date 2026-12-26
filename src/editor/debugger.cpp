// Debugging in the editor (dap.hpp talks to the debugger): breakpoints in
// the gutter (F9; with a condition or a hit count, Shift+F9), which move
// with their lines as the file is edited; a session started with F5
// (lldb-dap on a Mac, gdb or lldb-dap on Linux, debugpy for Python; here,
// or on the machine an ssh:// program is on), the line it stopped on, and
// the side panel's Debug tab: the program, the controls, the threads, the
// call stack of the one chosen, the variables (opened a level at a time),
// the expressions watched, the breakpoints and what the program printed.
// And, in tabs of their own, the instructions where it stopped (stepped one
// at a time there, with breakpoints at an address) and memory, a page at a
// time.
//
// The tabs, the splits, the editor and the frame are the app's
// (appdebug.cpp); what the debugger asks of the rest of blit is
// Debugger::Host (debugger.hpp).
#include "debugger.hpp"
#include "debugformat.hpp"
#include "debugtext.hpp"
#include "escapes.hpp"
#include "strutil.hpp"
#include "pyvalue.hpp"
#include "pathmap.hpp"
#include "projenv.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <fstream>
#include <functional>
#include <map>
#include <numeric>
#include <optional>
#include <random>
#include <set>
#include <mutex>
#include <thread>

#include <fcntl.h>
#include <signal.h>
#include <unistd.h>

#include <cctype>

#include "base64.hpp"
#include "boarddebug.hpp"
#include "build.hpp"
#include "crashscan.hpp"
#include "coredumps.hpp"
#include "csv.hpp"
#include "dap.hpp"
#include "devicedesk.hpp"
#include "dumpimage.hpp"
#include "editor.hpp"
#include "fault.hpp"
#include "flash.hpp"
#include "font.hpp"
#include "fsio.hpp"
#include "gpudebug.hpp"
#include "gpukit.hpp"
#include "gpuwaves.hpp"
#include "grid.hpp"
#include "highlight.hpp"
#include "json.hpp"
#include "langdebug.hpp"
#include "keymods.hpp"
#include "look.hpp"
#include "matlab.hpp"
#include "memview.hpp"
#include "missing.hpp"
#include "paths.hpp"
#include "probes.hpp"
#include "shell.hpp"
#include "svd.hpp"
#include "corereg.hpp"
#include "config.hpp"
#include "packs.hpp"
#include "remote.hpp"
#include "threadstart.hpp"
#include "windowshost.hpp"
#include "trust.hpp"
#include "render.hpp"
#include "custominsn.hpp"
#include "elf.hpp"
#include "insnuse.hpp"
#include "livewatch.hpp"
#include "lockorder.hpp"
#include "logpoints.hpp"
#include "heaptarget.hpp"
#include "mpivalues.hpp"
#include "rtos.hpp"
#include "streamplot.hpp"
#include "rtt.hpp"
#include "syntax.hpp"
#include "textbox.hpp"
#include "utf8.hpp"
#include "vecregs.hpp"
#include "wake.hpp"

namespace blit {

namespace {

// blit's own scripts (debug_scripts): what the Debug tab knows of their
// debugger. Not one of script_debuggers(), whose programs F5 starts.
const ScriptDebugger& blits_lua() {
    static const ScriptDebugger d = {.name = "blit's Lua", .interpreter = "", .comment = "--", .own = [](std::string_view) { return false; }, .reads = {}, .adapter = nullptr, .child = nullptr,
                                     .launch = nullptr, .hits = [](std::string_view typed) { return std::string(typed); }, .folder = nullptr, .runtime = nullptr};
    return d;
}

constexpr int kFindInput = 0, kFindOpen = 1, kFindFolder = 2;  // (what a field of the Debug tab asks for: text, a file, a folder)

void wake() {
    post_wake(Wake::kDebug);
}

// n ports one after another on 127.0.0.1 that no one listens on now (a
// J-Link GDB Server's three, pyOCD's two); 0 if none could be had.
u16 free_ports(int n) {
    for (int tries = 0; tries < 20; ++tries) {
        const u16 p = loopback_free_port();
        if (!p || p > 65535 - n) continue;
        bool all = true;
        for (int k = 1; k < n && all; ++k) {
            u16 bound = 0;
            std::string why;
            const int fd = loopback_listen(static_cast<u16>(p + k), &bound, &why);
            if (fd < 0) all = false;
            else ::close(fd);
        }
        if (all) return p;
    }
    return 0;
}

std::string base_name(const std::string& p) { return std::string(path_base(p)); }

// A row that is picked: lit as selected while the panel has the keyboard,
// in the quieter tone of the mouse's while it does not.
void light_row(TextBox& box, u32 row, bool focused) {
    if (focused) return box.select_row(row);
    if (row >= box.rows) return;
    for (u32 c = 0; c < box.cols; ++c) box.cells[static_cast<size_t>(row) * box.cols + c] |= kCellHover;
}

// A value's ink among an editor's (whose syntax inks are given out as the
// documents on show use them): its kind's syntax colour where the palette
// has it (a number's, a string's, a constant's), an address quiet, the
// rest plain.
Ink editor_value_ink(const TabLooks& lk, std::string_view value) {
    const u32 k = value_ink(value);
    if (k == kInkValueAddress || k == kInkValueQuiet) return ink::kMuted;
    if (!lk.colours || !lk.theme) return ink::kText;
    static constexpr std::string_view kNumber[] = {"number", "constant.numeric"}, kString[] = {"string"}, kConst[] = {"boolean", "constant.builtin", "constant"};
    const std::span<const std::string_view> caps = k == kInkValueNumber ? std::span<const std::string_view>(kNumber) : k == kInkValueString ? std::span<const std::string_view>(kString)
                                                 : k == kInkValueConst  ? std::span<const std::string_view>(kConst) : std::span<const std::string_view>();
    for (const std::string_view cap : caps) {
        const Rgb c = lk.colours->syntax_color(cap);
        for (u32 i = 1; i < kInkSyntaxEnd; ++i)
            if (lk.theme->palette[i][0] == c.r && lk.theme->palette[i][1] == c.g && lk.theme->palette[i][2] == c.b) return {i, 0};
    }
    return ink::kText;
}

// What native() says, then the debuggers it found none of, when it found none.
constexpr std::string_view kNoDebugger = "blit-no-debugger: ";

// The debugger for a machine, chosen there: Xcode's lldb-dap on a Mac;
// lldb-dap where there is one elsewhere, else gdb (14 and later speak the
// protocol: gdb -i dap); debugpy for Python. A program with HIP's code for
// the GPU in it ($BLIT_DEBUG_PROGRAM has a .hipFatBinSegment) gets ROCm's rocgdb
// where there is one (on the PATH, in $ROCM_PATH/bin, /opt/rocm/bin or the
// newest /opt/rocm-*/bin), and one with CUDA's (.nvFatBinSegment) cuda-gdb
// (gpudebug.hpp): a gdb that sees the GPU's waves as threads, its
// kernels' frames and variables. `want` (a run configuration's
// debug.adapter) is "lldb-dap" or "gdb" for that one alone, wherever it is.
// gdb's program writes where gdb's messages go, a pipe, and C's stdio holds
// back what is written to a pipe until it ends: stdbuf (coreutils) has it
// write a line at a time, as to a terminal, gdb and the program both.
std::string native(std::string_view want) {
    const std::string mac =
        "if [ \"$(uname -s)\" = Darwin ] && { [ -n \"$(xcrun --find lldb-dap 2>/dev/null)\" ] || [ -d /Applications/Xcode.app/Contents/Developer ]; }; then "
        "xcrun --find lldb-dap >/dev/null 2>&1 || { DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer && export DEVELOPER_DIR; }; "
        "exec xcrun lldb-dap; fi; ";
    const std::string gpu = gpu_debugger_script();  // (a program with a GPU's code in it: that vendor's gdb)
    // (By its path: lldb-dap asks for itself to be run in a terminal, runInTerminal, by
    // the name it was started with, made a path from the folder it was started in.)
    const std::string lldb = "for d in lldb-dap lldb-vscode; do p=$(command -v $d 2>/dev/null) && [ -n \"$p\" ] && exec \"$p\"; done; ";
    // (debuginfod: where DEBUGINFOD_URLS names servers, gdb fetches the
    // debug info and source a library was shipped without, unless
    // debug.debuginfod is off; said either way, as gdb would otherwise ask,
    // and nothing can answer it in the protocol.)
    const std::string gdb =
        "v=$(gdb --version 2>/dev/null | sed -n '1s/.* \\([0-9][0-9]*\\)\\..*/\\1/p'); "
        "if [ \"${v:-0}\" -ge 14 ] 2>/dev/null; then echo 'blit-debugger: gdb' >&2; "
        "set -- -iex 'set debuginfod enabled off'; [ -n \"$DEBUGINFOD_URLS\" ] && [ \"${BLIT_DEBUGINFOD:-1}\" != 0 ] && set -- -iex 'set debuginfod enabled on'; "
        "command -v stdbuf >/dev/null 2>&1 && exec stdbuf -oL gdb -q \"$@\" -i dap; exec gdb -q \"$@\" -i dap; fi; ";
    const std::string old = "echo \"gdb $v is too old to be a debugger blit can use: 14 or newer speaks its protocol";
    if (want == "lldb-dap") return mac + lldb + "echo '" + std::string(kNoDebugger) + "lldb-dap' >&2; exit 127";
    if (want == "gdb") return gpu + gdb + "if [ -n \"$v\" ]; then " + old + "\" >&2; else echo '" + std::string(kNoDebugger) + "gdb' >&2; fi; exit 127";
    return mac + gpu + lldb + gdb + "if [ -n \"$v\" ]; then " + old + ", and there is no lldb-dap\" >&2; else echo '" + std::string(kNoDebugger) + "lldb-dap gdb' >&2; fi; exit 127";
}

// Why the debugger did not start, from the last of what it (or the shell
// that was to start it) said: the debugger native() found none of, or the
// program a shell could not find (a debug.adapter's, debugpy's Python or
// uv), named with the machine (`remote`: "ssh://host", or "" here).
std::string debugger_missing(std::string_view errors, const std::string& remote) {
    const std::string host = remote.substr(std::min(remote.size(), remote.find("://") + 3));
    if (const size_t at = errors.rfind(kNoDebugger); at != std::string_view::npos) {
        std::string_view names = errors.substr(at + kNoDebugger.size());
        names = names.substr(0, names.find('\n'));
        if (names == "lldb-dap gdb") return "No debugger: neither lldb-dap nor gdb is installed on " + machine_name(host);
        return board_missing(names, host);  // (a board's preset: "a|b", the first looked for and the others)
    }
    // (A gdb built without Python, which its DAP is written in: the Arm GNU
    // Toolchain's arm-none-eabi-gdb is one; a board's preset says which.)
    if (errors.find("Interpreter `dap' unrecognized") != std::string_view::npos) {
        std::string gdb = "gdb";
        if (const size_t at = errors.rfind("blit-debugger: gdb ("); at != std::string_view::npos) {
            const std::string_view rest = errors.substr(at + 20);
            gdb = std::string(rest.substr(0, rest.find(')')));
        }
        if (const GpuDebugger* g = gpu_debugger_started(errors); g && !g->needs.empty())
            return gdb + " on " + machine_name(host) + " cannot be driven: blit needs the " + std::string(g->needs);
        return gdb + " on " + machine_name(host) + " was built without Python, which gdb -i dap needs";
    }
    if (const std::string program = shell_not_found(errors); !program.empty()) return not_installed(program, host);
    return {};
}
// (debugpy's adapter is run with the project's Python, here or there, and
// starts the program with the same: App::py_adapter, apppython.cpp.)
// What native() says on the error stream when the debugger it starts is gdb
// (which counts a breakpoint's hits from 0, where the others count from 1).
constexpr std::string_view kGdbSays = "blit-debugger: gdb";
// Said by gdb itself where its program's output goes, once the program has
// ended: what the program printed is all before it (State::draining).
constexpr std::string_view kOutputEnds = "blit-debugger: the output ends";

// What the GPU's views say without a GPU's debugger, and at a thread that is no wave.
std::string not_gpu() { return "Not debugging a GPU program with " + gpu_debugger_names(); }

std::string trimmed(std::string_view s) { return std::string(str_trim(s, " \t")); }

// Runs of style as a tab's text is put together.
struct Runs {
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    void add(std::string_view s, u8 st) {
        if (s.empty()) return;
        const u32 at = static_cast<u32>(text.size());
        if (style.empty() ? st != 0 : style.back() != st) {
            if (!off.empty() && off.back() == at) style.back() = st;
            else off.push_back(at), style.push_back(st);
        }
        text += s;
    }
};

// Memory is read in pieces this big where a page cannot be read whole.
constexpr u64 kMemPiece = 256;

// The bytes a readMemory answer has, into those of the page from `addr`
// (from `at` in it, `count` of them): -1 where they could not be read.
void memory_take(std::vector<i32>& now, u64 addr, const Dap::Message& m, u64 at, u64 count) {
    const std::string data = from_base64(m.body()["data"].str());
    const u64 start = data.empty() ? addr + at : address_of(m.body()["address"].str());
    for (u64 i = at; i < at + count && i < now.size(); ++i)
        if (addr + i >= start && addr + i - start < data.size()) now[i] = static_cast<u8>(data[addr + i - start]);
}

// `over` laid over `base` (a run configuration's arguments over those blit
// sends): its members take the place of base's of the same name, an
// object's member by member, all the way down.
void laid_over(std::string& out, json::Value base, json::Value over) {
    if (!base.is_object() || !over.is_object()) return json::dump(out, over.exists() ? over : base);
    out += '{';
    bool first = true;
    auto member = [&](std::string_view key) {
        out += first ? "" : ",";
        first = false;
        json::quote(out, key);
        out += ':';
    };
    for (const json::Value m : base) {
        member(m.key());
        laid_over(out, m, over[m.key()]);
    }
    for (const json::Value m : over)
        if (!base[m.key()].exists()) {
            member(m.key());
            json::dump(out, m);
        }
    out += '}';
}

std::string laid_over(const std::string& base, const std::string& over) {
    json::Doc b, o;
    if (over.empty() || !b.parse(base) || !o.parse(over)) return base;
    std::string out;
    laid_over(out, b.root(), o.root());
    return out;
}

// gdb's launch of a program whose path has a space or the like in it: gdb up
// to 15 gives the path to its `file` as it is, which takes it apart there.
// Asked for by blit instead, quoted, ahead of the commands in `before`.
void gdb_file(std::string* args, std::vector<std::string>* before) {
    json::Doc d;
    if (!d.parse(*args)) return;
    const std::string program(d.root()["program"].str());
    if (!program.starts_with('/') || program.find_first_of(" \t'\"\\") == std::string::npos) return;
    std::string file = "file \"", rest = "{";
    for (const char c : program) file += c == '"' || c == '\\' ? std::string{'\\', c} : std::string(1, c);
    for (const json::Value m : d.root()) {
        if (m.key() == "program") continue;
        rest += (rest.size() > 1 ? "," : "") + json::quoted(m.key()) + ":";
        json::dump(rest, m);
    }
    *args = rest + "}";
    std::erase(*before, file + '"');  // (a restart's: there already)
    before->insert(before->begin(), file + '"');
}

// A Python program that is not a .py: a script whose first line runs
// Python (uv's and pip's console scripts in .venv/bin: pytest, a project's
// own command). Debugged with debugpy, as its file; lldb said "not a valid
// executable". Here alone.
bool script_run_by(const std::string& path, std::string_view program) {
    if (path.empty() || is_remote(path) || path.find('/') == std::string::npos) return false;
    std::string head;
    if (!fs_read(path, &head, 256) || !head.starts_with("#!")) return false;
    return head.substr(0, head.find('\n')).find(program) != std::string::npos;
}
bool python_script(const std::string& path) { return !path.ends_with(".py") && script_run_by(path, "python"); }

// The language's debugger a program is debugged with: the run
// configuration's, else by its file, or by its first line's #!.
const ScriptDebugger* script_debugger(const std::string& program, const std::string& adapter) {
    if (!adapter.empty()) return script_debugger_named(adapter);
    if (const ScriptDebugger* d = script_debugger_for(program)) return d;
    for (const ScriptDebugger& d : script_debuggers())
        if (script_run_by(program, d.interpreter)) return &d;
    return nullptr;
}

// Whether a program reads what is typed to it (its input given a terminal
// tab, where F5 starts it, unless its run configuration says otherwise):
// a Python file that calls input() or reads sys.stdin; a program (ELF or
// Mach-O, 64-bit) whose symbols from its libraries include C's stdin, C++'s
// std::cin, scanf, getchar or gets (on Linux, stdin and std::cin copied into
// it as its own). Here alone (another machine's would be a round trip), and
// only the headers and the symbol table are read.
bool reads_input(const std::string& path) {
    if (path.empty() || is_remote(path)) return false;
    if (path.ends_with(".py")) {
        std::string text;
        if (!fs_read(path, &text, 1u << 20)) return false;
        for (size_t at = text.find("input("); at != std::string::npos; at = text.find("input(", at + 1))
            if (at == 0 || !(std::isalnum(static_cast<unsigned char>(text[at - 1])) || text[at - 1] == '_' || text[at - 1] == '.')) return true;
        return text.find("sys.stdin") != std::string::npos;
    }
    if (const ScriptDebugger* d = script_debugger_for(path)) {
        std::string text;
        return fs_read(path, &text, 1u << 20) && std::ranges::any_of(d->reads, [&](std::string_view w) { return text.find(w) != std::string::npos; });
    }
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    auto at = [&](u64 off, void* into, u64 n) { return ::pread(fd, into, n, static_cast<off_t>(off)) == static_cast<ssize_t>(n); };
    auto u16_at = [](const u8* p) { return static_cast<u32>(p[0] | p[1] << 8); };
    auto u32_at = [](const u8* p) { return static_cast<u32>(p[0]) | static_cast<u32>(p[1]) << 8 | static_cast<u32>(p[2]) << 16 | static_cast<u32>(p[3]) << 24; };
    auto u64_at = [&](const u8* p) { return static_cast<u64>(u32_at(p)) | static_cast<u64>(u32_at(p + 4)) << 32; };
    auto reader = [](std::string_view name) {
        while (name.starts_with('_') && !name.starts_with("_Z") && !name.starts_with("__stdinp")) name.remove_prefix(1);  // (Mach-O's names start with _)
        if (name.starts_with("_Z")) return name == "_ZSt3cin" || name == "_ZSt4wcin" || name == "_ZNSt3__13cinE" || name == "_ZNSt3__14wcinE";
        if (const size_t v = name.find('@'); v != std::string_view::npos) name = name.substr(0, v);
        return name == "stdin" || name == "__stdinp" || name == "scanf" || name == "isoc99_scanf" || name == "isoc23_scanf" || name == "getchar" || name == "gets";
    };
    constexpr u64 kMost = 64u << 20;  // (a symbol table larger than this is not read)
    bool found = false;
    std::vector<u8> head(64);
    if (at(0, head.data(), 64) && std::memcmp(head.data(), "\x7f" "ELF\x02\x01", 6) == 0) {
        // ELF, 64-bit, little-endian: the dynamic symbols (else all of them), those not defined here.
        const u64 shoff = u64_at(&head[40]);
        const u32 shentsize = u16_at(&head[58]), shnum = u16_at(&head[60]);
        std::vector<u8> sh(static_cast<size_t>(shentsize) * shnum);
        if (shentsize >= 64 && shnum && at(shoff, sh.data(), sh.size())) {
            auto section = [&](u32 i) { return &sh[static_cast<size_t>(i) * shentsize]; };
            i64 sym = -1;
            bool dynamic = false;
            for (u32 i = 0; i < shnum; ++i) {
                const u32 type = u32_at(section(i) + 4);
                if (type == 11) sym = i, dynamic = true;  // SHT_DYNSYM
                else if (type == 2 && sym < 0) sym = i;  // SHT_SYMTAB
            }
            if (sym >= 0) {
                const u8* s = section(static_cast<u32>(sym));
                const u32 link = u32_at(s + 40);
                const u64 off = u64_at(s + 24), size = u64_at(s + 32);
                if (link < shnum && size <= kMost && u64_at(section(link) + 32) <= kMost) {
                    std::vector<u8> syms(size), strs(u64_at(section(link) + 32));
                    if (at(off, syms.data(), size) && at(u64_at(section(link) + 24), strs.data(), strs.size()))
                        for (u64 i = 0; i + 24 <= size && !found; i += 24) {
                            const u32 name = u32_at(&syms[i]);
                            // (Defined here: not one of its libraries', unless it is a library's
                            // object copied into the program, as the linker copies C's stdin and
                            // C++'s std::cin into one that uses them: an object among the dynamic
                            // symbols, with a place in the program's own .bss.)
                            const bool copied = dynamic && (syms[i + 4] & 0xF) == 1;  // STT_OBJECT
                            if ((u16_at(&syms[i + 6]) != 0 && !copied) || name >= strs.size()) continue;
                            const char* n = reinterpret_cast<const char*>(&strs[name]);
                            found = reader(std::string_view(n, ::strnlen(n, strs.size() - name)));
                        }
                }
            }
        }
    } else {
        // Mach-O, 64-bit (or a universal file's slices): LC_SYMTAB's symbols that are undefined and external.
        std::vector<u64> slices;
        if (u32_at(head.data()) == 0xBEBAFECA) {  // FAT_MAGIC, big-endian
            const u32 n = std::min<u32>(__builtin_bswap32(u32_at(&head[4])), 8);
            std::vector<u8> arch(static_cast<size_t>(n) * 20);
            if (at(8, arch.data(), arch.size()))
                for (u32 i = 0; i < n; ++i) slices.push_back(__builtin_bswap32(u32_at(&arch[i * 20 + 8])));
        } else {
            slices.push_back(0);
        }
        for (const u64 base : slices) {
            u8 mh[32];
            if (found || !at(base, mh, 32) || u32_at(mh) != 0xFEEDFACF) continue;
            const u32 ncmds = u32_at(mh + 16), sizeofcmds = u32_at(mh + 20);
            if (sizeofcmds > kMost) continue;
            std::vector<u8> cmds(sizeofcmds);
            if (!at(base + 32, cmds.data(), sizeofcmds)) continue;
            for (u32 i = 0, off = 0; i < ncmds && off + 8 <= sizeofcmds && !found; ++i) {
                const u32 cmd = u32_at(&cmds[off]), size = u32_at(&cmds[off + 4]);
                if (cmd == 2 && off + 24 <= sizeofcmds) {  // LC_SYMTAB
                    const u32 symoff = u32_at(&cmds[off + 8]), nsyms = u32_at(&cmds[off + 12]), stroff = u32_at(&cmds[off + 16]), strsize = u32_at(&cmds[off + 20]);
                    if (static_cast<u64>(nsyms) * 16 > kMost || strsize > kMost) break;
                    std::vector<u8> syms(static_cast<size_t>(nsyms) * 16), strs(strsize);
                    if (!at(base + symoff, syms.data(), syms.size()) || !at(base + stroff, strs.data(), strsize)) break;
                    for (u32 k = 0; k < nsyms && !found; ++k) {
                        const u8* s = &syms[static_cast<size_t>(k) * 16];
                        const u32 name = u32_at(s);
                        if ((s[4] & 0xE0) || (s[4] & 0x0E) != 0 || !(s[4] & 0x01) || name >= strsize) continue;  // (a debugger's entry, defined here, or not external)
                        const char* n = reinterpret_cast<const char*>(&strs[name]);
                        found = reader(std::string_view(n, ::strnlen(n, strsize - name)));
                    }
                }
                if (size < 8) break;
                off += size;
            }
        }
    }
    ::close(fd);
    return found;
}

}  // namespace

Ink value_ink_in_editor(const TabLooks& looks, std::string_view value) { return editor_value_ink(looks, value); }

// One debugging session: its debugger and what it says, the program's
// threads, stack, variables and output, and what it has of its own (data
// and instruction breakpoints, run to the cursor). The one shown is the
// Debug tab's (Debugger::State is one); the others wait in State::others,
// each swapped into its place to be shown or to hear from its debugger.
// How long a pause may take before it is asked about (rocgdb's, stopping
// thousands of waves, takes a second or two when it works).
constexpr u64 kPauseWaitNs = 10'000'000'000ull;
// (The tests' shorter wait: BLIT_DEBUG_PAUSE_WAIT_MS.)
u64 pause_wait_ns() {
    static const u64 ns = [] {
        const char* ms = std::getenv("BLIT_DEBUG_PAUSE_WAIT_MS");
        return ms && *ms ? static_cast<u64>(std::atoll(ms)) * 1'000'000ull : kPauseWaitNs;
    }();
    return ns;
}

// A board session's hold of its probe: what it debugs and how, to begin it
// again after a flash.
struct BoardHold {
    u64 key = 0;
    BuildTask task;
    std::string elf;
    bool attach = false;
    bool go_on = false;  // (it ran when it was ended)
    bool again = false;  // (it is one begun again)
    DeviceId device;     // (nothing(): a simulator)
};

// Commands asked of each lane of a GPU's wave in turn (debug_lanes_each).
struct GpuLanesJob {
    std::vector<int> lanes;
    std::vector<std::string> commands;
    std::function<bool()> wanted;
    std::function<void(size_t, size_t, bool, const std::string&)> said;
    std::function<void()> done;
};

struct DebugSession {
    std::string name;  // what it debugs: the program, a process, a core
    std::shared_ptr<BoardHold> hold;  // a board's
    // The session, and what its debugger says it can do (initialize's answer).
    std::unique_ptr<Dap> dap;
    struct Can {
        bool data_breaks = false, set_variable = false, goto_targets = false, function_breaks = false, log_points = false;
        bool disassemble = false, read_memory = false, write_memory = false, instruction_breaks = false, granularity = false;
        bool exception_options = false, exception_info = false;  // (conditions on its exception filters; what it says of an exception)
        bool hit_counts = false;  // (supportsHitConditionalBreakpoints)
        bool hover_evaluate = false;  // (evaluate takes the "hover" context: a value for the mouse)
    } can;
    // The exceptions it can stop at (initialize's exceptionBreakpointFilters),
    // each as it has it unless chosen otherwise (State::exceptions).
    struct Filter {
        std::string id, label;
        bool on = false;         // (its default)
        bool condition = false;  // (it takes a condition)
    };
    std::vector<Filter> filters;
    // The debugger's breakpoints for the filters on, by their ids, each its
    // filter's label: gdb's catchpoints, at whose stop it says "breakpoint".
    std::map<i64, std::string> catches;
    // The exception it stopped at, as exceptionInfo says: what it is in a
    // line, then its details (the stack trace, the exceptions inside it).
    std::string exception;
    std::vector<std::string> exception_lines;
    std::string how;  // what the session began with: "launch", "attach" (a process), "core"
    i64 pid = 0;      // the process attached to, where it was by its pid
    std::vector<std::string> quiet_signals;  // (signals its program handles itself, passed without a stop: MATLAB's JVM's)
    enum State : u8 { kIdle, kStarting, kRunning, kStopped } state = kIdle;
    std::string remote;  // "ssh://host" when the program is on another machine
    bool gdb = false;    // the debugger is gdb (its hit counts are from 0)
    // The run configuration what F5 debugs is from ("inventory (run.json)";
    // empty: a program chosen in the box), the debugger as given to
    // debug_open (empty: the machine's), and the one the last session had,
    // named ("gdb", "lldb-dap", "debugpy"): the Debug tab says which.
    std::string from, adapter, used;
    bool rr = false;     // and what it debugs is rr's replay (it steps back)
    std::string qemu_replay;  // (a QEMU recording's folder being replayed: its ELF, its log and snapshot)
    bool core = false;   // or a core file: nothing to run or step, its stack and values only
    const GpuDebugger* gpu = nullptr;  // and a GPU's (rocgdb, cuda-gdb): its waves are threads, named by its lists
    bool on_its_way = false;  // (it has said the program is on its way: only then can it be paused)
    bool pause_due = false;   // a pause asked for before that: sent then
    int pause_tries = 0;      // how many times more one that is refused is asked for,
    u64 pause_again_ns = 0;   // and when next (0: not)
    u64 pause_ns = 0;    // when a pause was asked for, until it stops (0: none waited for): one that does not come is asked about
    i64 overdue_seq = 0;  // (the request last asked about, its answer not come while stopped: not asked about again)
    bool can_cancel = false;  // (initialize's supportsCancelRequest)
    std::string python;  // a .py program's: the Python debugpy runs in (as words for a shell; there, the shell that chooses it)
    std::string cell;    // or a notebook's cell, in the kernel it runs in (debug_cell): its name
    const ScriptDebugger* script = nullptr;  // or a language's debugger's (langdebug.hpp: Node's js-debug)
    bool compiled() const { return python.empty() && !script; }  // (a native program's: gdb's or lldb's)
    bool own_scripts() const { return script == &blits_lua(); }  // (blit's own scripts, debugged in this process: debug_scripts)
    bool going = false;  // the program has started (the "process" event): what gdb says before is its own
    i64 process_id = 0;  // and its process, where the debugger says (debugpy's: what the native debugger attaches to)
    i64 thread = 0;      // the thread whose stack is shown (and which the steps step)
    i64 stopped_thread = 0;
    struct Thread {
        i64 id = 0;
        std::string name;
        bool wave = false;  // one of the GPU's waves (rocgdb's): those are after the program's own
    };
    std::vector<Thread> threads;  // (when it is stopped)
    // The program's own threads, those before the waves.
    GpuWords words() const { return gpu ? gpu->words : GpuWords{}; }
    std::string not_wave() const { return "The current thread is not a GPU " + std::string(words().wave) + ": choose one (Show the GPU's waves)"; }
    std::string wave_name(const GpuWave& g) const { return std::string(words().wave) + " " + g.group + "/" + std::to_string(g.index); }  // ("wave (3,0,0)/1")
    size_t cpu_threads() const { return static_cast<size_t>(std::ranges::partition_point(threads, [](const Thread& t) { return !t.wave; }) - threads.begin()); }
    std::string reason, error;
    // What the debugger said since the program last went on (its tail): a
    // breakpoint's condition it could not evaluate is said there, and the
    // stop is a plain breakpoint's (cond_failure).
    std::string said_since;
    struct Frame {
        i64 id = 0;
        std::string name, path;  // (the path as blit knows it)
        u32 line = 0;            // from 1
        u64 ip = 0;              // the address of its instruction
        std::string away;        // (a source the debugger names but did not find: the path it printed)
    };
    std::vector<Frame> frames;
    u32 frame = 0;
    // Frames past those read (the stack is read 64 at first): how many, as
    // the debugger said (totalFrames); -1, some, it did not say how many.
    i64 frames_more = 0;
    // A frame as stackTrace gives it.
    Frame frame_of(const json::Value& f) const {
        // (A frame without source of its own, a library's, is given one the debugger makes, its
        // disassembly, by reference: its path is no file's.)
        // (gdb gives one by reference with the path it could not find too: kept, to be mapped.)
        const bool own = f["source"]["sourceReference"].integer() == 0;
        const std::string named(f["source"]["path"].str());
        return {f["id"].integer(), std::string(f["name"].str()), own ? here(named) : std::string(), static_cast<u32>(f["line"].integer()),
                address_of(f["instructionPointerReference"].str()), !own && named.starts_with('/') ? named : std::string()};
    }
    // Whether there are frames past those read, by what stackTrace said when `asked` were asked for.
    void frames_said(const json::Value& body, size_t asked) {
        const i64 total = body["totalFrames"].integer(0);
        const size_t got = body["stackFrames"].size();
        frames_more = total > static_cast<i64>(frames.size()) ? total - static_cast<i64>(frames.size()) : got >= asked && total <= 0 ? -1 : 0;
    }
    std::set<std::string> sources_asked;  // (sources not here asked about this session: not again)
    // py-spy's dump of a process (how: "pyspy"): each thread's stack, and
    // each frame's locals as name and value, kept as it said them.
    std::vector<std::vector<Frame>> snap_frames;
    std::vector<std::vector<std::vector<std::pair<std::string, std::string>>>> snap_locals;
    bool snapshot() const { return how == "pyspy"; }
    // Python and native together (debug_mixed_start): each of the pair is
    // `mixed`, with the process both have. The native side's first stop, as
    // it attaches, is gone on from at once. At the Python side's stop, its
    // thread as the system knows it and its Python's minor version are asked
    // of debugpy; then the native side is paused a moment for that thread's
    // stack (snap_tid while it is read), kept as native_snap with the stop
    // it is of, and let go on. At the native side's own stop, py-spy reads
    // the Python frames of the process (debugpy cannot answer while the
    // process is held), each thread's by its system id.
    bool mixed = false;
    i64 mixed_pid = 0;
    bool mixed_first_stop = false;
    u32 stop_calls = 0;  // (functions gdb is calling for blit: it says it goes on and stops again for each)
    u64 stops = 0;
    i64 py_tid = 0;
    int py_minor = 0;
    i64 snap_tid = 0;
    u64 snap_of = 0;
    std::vector<Frame> native_snap;
    u64 native_snap_of = 0;
    std::map<i64, std::vector<Frame>> py_snap;  // (by the thread's system id)
    std::string py_snap_why;  // (why there are none: py-spy not there, not allowed)
    std::map<i64, i64> tid_of;  // (the native debugger's threads' system ids, by its own id: gdb's `info threads`; lldb's are their ids)
    u64 snap_sent = 0;          // (the Python side: the stop whose native stack has been asked for)
    struct PyDump {             // (py-spy's dump, on a thread of its own: done, and what it said)
        std::atomic<bool> done = false;
        bool ran = false;
        std::string out;
    };
    std::shared_ptr<PyDump> py_job;
    struct Var {
        std::string name, value;
        i64 ref = 0;
        u32 depth = 0;
        bool open = false;
        i64 parent = 0;  // (the reference it was listed under: what setVariable and dataBreakpointInfo name it by)
        u64 addr = 0;    // where it is in memory, where the debugger says
        i64 named = 0;   // how many members it has, where the debugger says (DAP's namedVariables: read a page at a time)
        bool unreadable = false;  // the debugger could not read it
        bool changed = false;     // its value is not what it was at the stop before (in the same frame): drawn in the accent
        i64 indexed = 0;          // how many elements it has (DAP's indexedVariables: more than a hundred, read a row of them at a time)
        i64 chunk = -1, chunk_count = 0;  // a row of its parent's elements ([chunk, chunk + chunk_count)), not a member: ref is the parent's
        std::string expr = {};  // how to name it in an expression, where the debugger says (DAP's evaluateName)
        std::string was = {};     // (changed: what it was)
    };
    // The values of the frame shown as the program went on (a step,
    // continue), by the frame and each variable's path ("Locals/p/x"): the
    // next stop's that differ are marked changed, as the memory tab and the
    // live watch mark theirs.
    std::map<std::string, std::string> values_before;
    // The frame's key in that: its function and how deep it is from the outermost (the same call, step after step).
    std::string frame_key() const { return frame < frames.size() ? frames[frame].name + "#" + std::to_string(frames.size() - frame) : std::string(); }
    // The variables as they are now, kept as the program goes on.
    void values_keep() {
        values_before.clear();
        const std::string fk = frame_key();
        if (fk.empty()) return;
        std::vector<std::string> path;
        for (const Var& v : vars) {
            path.resize(v.depth);
            path.push_back(v.name);
            std::string key = fk;
            for (const std::string& p : path) key += "/" + p;
            if (v.depth > 0 && !v.unreadable) values_before[key] = v.value;
        }
    }
    // Each variable marked changed or not, against those kept.
    void values_mark() {
        const std::string fk = frame_key();
        std::vector<std::string> path;
        for (Var& v : vars) {
            path.resize(v.depth);
            path.push_back(v.name);
            std::string key = fk;
            for (const std::string& p : path) key += "/" + p;
            const auto it = values_before.find(key);
            v.changed = v.depth > 0 && !v.unreadable && it != values_before.end() && it->second != v.value;
            v.was = v.changed ? it->second : std::string();
        }
    }
    using DisIns = DisasmIns;  // (an instruction of the disassembly's: debugtext.hpp)
    // Data breakpoints: a variable's writes watched, by the debugger's id for it.
    struct Data {
        std::string id, name;
        std::string access = "write";  // what stops it: "write", "read", "readWrite" (DAP's accessType)
    };
    std::vector<Data> data;
    // Questions asked of a recording (an rr replay's, or gdb's own record
    // from a stop: `recording`), which can step back.
    bool recording = false;
    bool back() const { return rr || recording; }
    // "Where did this value come from?": the trail of last writes found,
    // the first asked first; the hop under way (gdb's watchpoint on where
    // the value is, its number, and the value it had when asked).
    struct Origin {
        std::string expr, value, path, func, text;
        u32 line = 0;      // from 1; 0: not written in the recording (its first value), or not found
        std::string why;   // (none found: why, as gdb said)
        std::vector<std::string> operands;  // what the line that wrote it read, each asked about in its turn
    };
    std::vector<Origin> origins;
    std::string origin_expr, origin_value;
    i64 origin_watch = 0;
    bool origin_landing = false;
    // A logpoint over the whole recording: gone back to its start, then
    // forward to its end with the logpoint's expressions read at each hit
    // (gdb's Python, as a breakpoint that never stops), the hits kept: each
    // its values, and the moment it is (gone to by running from the start
    // to that hit). `sweep` is where that is: back to the start, forward
    // to the end, or back to go to hit `sweep_to`.
    enum Sweep : u8 { kSweepNone, kSweepToStart, kSweepForward, kSweepToHit, kSweepNth } sweep = kSweepNone;
    std::string sweep_at;                  // "file:line", as gdb takes it
    std::vector<std::string> sweep_exprs;  // the logpoint's {expressions}
    std::vector<std::vector<std::string>> hits;
    std::string hits_at;                   // what they are of ("count.c:8"), and where they are as a table
    u32 sweep_to = 0;
    std::string reason_next;  // (the next stop's reason, said so: the recording's end, a hit gone to)
    bool python_helpers = false;  // (blit's gdb Python defined in this session)
    // The order its threads take locks in, while that is recorded (the
    // debugger told so: lockorder.hpp); why it is not, where it cannot be.
    std::shared_ptr<LockRecord> locks;
    LockFeed lock_feed;
    std::string locks_why;
    bool locks_wait = false;  // (lldb's begin at main: lock_enable_command, where the first stop finds none was reached)
    // Run to the cursor: a breakpoint there until the next stop.
    std::string run_to_path;
    u32 run_to_line = 0;
    std::set<u64> ibreaks;  // breakpoints at an instruction, by its address
    std::vector<Var> vars;
    // A variable's path ("main#1/Locals/p/x": its frame's key, then its
    // name and its parents'), as values_before has them.
    std::string var_path(size_t i) const {
        std::vector<std::string_view> names;
        for (size_t at = i + 1; at-- > 0;)
            if (at == i || vars[at].depth + names.size() == vars[i].depth) names.push_back(vars[at].name);
        std::string key = frame_key();
        for (auto n = names.rbegin(); n != names.rend(); ++n) key += "/" + std::string(*n);
        return key;
    }
    // The variables open when the frame was read again (a value set): each
    // opened again as it is listed (by its path).
    std::set<std::string> reopen;
    u64 vars_gen = 0;  // (answers about variables from before the last stop are dropped)
    u64 watch_gen = 0;  // (answers from before the last evaluation are dropped)
    u32 asking = 0;    // questions about the stack and the variables not answered yet (debug_wait)
    std::vector<std::string> output;
    std::string partial;
    // The lines printed since the debug console was given them, each with
    // its style there (print_style's as it was printed: 2 an error's, 4 the
    // debugger's own).
    std::vector<std::pair<std::string, u8>> said;
    u8 print_style = 0;
    int exit_code = -1;
    bool end_soon = false;  // (the session ends once the debugger's answers have been run: not inside one)
    // gdb reads its program's output from a pipe on a thread of its own, so
    // its word that the program has ended can come before the program's last
    // lines. The session then ends only once it has given all of them
    // (kOutputEnds, written to that pipe), and how the program ended is said
    // after them (exit_said).
    bool draining = false;
    std::string exit_said;
    bool drains() const { return gdb && how == "launch" && !board && !terminal && tty.empty(); }
    // What it began with, to restart it as it was: the request and its
    // arguments as sent (DAP's restart, where the debugger has it:
    // can_restart), else how to start it again; and whether F5 started it
    // (it is built again first).
    std::string began, began_args;
    std::function<void()> launch;  // (gdb's, to be sent when the breakpoints are)
    std::function<void()> again;
    bool can_restart = false, by_f5 = false;
    // A board's (boarddebug.hpp): where F5 runs it to once it is attached
    // (a temporary breakpoint there: main), and whether what it debugs is a
    // simulator started for the session (ended with it, not let go).
    bool board = false, simulator = false;
    std::string run_to;
    // A board's stop in a fault (fault.hpp, debug_fault_look): the ELF its
    // addresses are named from (as blit knows it), what has been read of
    // the stop so far (answers from before the last stop are dropped), the
    // names looked up on a thread of their own, and the report once all
    // is read (none while the stop is not at a fault).
    std::string elf;
    u64 fault_gen = 0;
    std::shared_ptr<const DumpImage> dump;  // (a board's dump the session is of: what its fault report is from)
    bool fault_looked = false, fault_busy = false, at_break = false, fault_task_asked = false;
    FaultFacts fault_facts;
    struct FaultNames {
        std::atomic<bool> done{false};
        std::map<u64, SourceFrame> where;
    };
    std::shared_ptr<FaultNames> fault_names;
    std::map<u64, SourceFrame> fault_where;
    std::shared_ptr<const FaultReport> fault;
    void fault_clear() {
        ++fault_gen;
        fault_facts = {};
        fault_names.reset();
        fault_where.clear();
        fault.reset();
        fault_looked = fault_busy = fault_task_asked = false;
    }
    // F5's: the program's environment given in the launch's arguments too,
    // the run configuration's own laid over them (`over`), its input and
    // output in a terminal tab (`terminal`), and the debugger's commands
    // once the session has started (`after`, run as initialized comes).
    bool configured = false, terminal = false;
    std::string over;
    std::vector<std::string> after;
    // That terminal, where blit gives the program one itself (a debugger
    // here, lldb-dap or gdb: the program started on its device, `tty`), not
    // asked for by the debugger (runInTerminal): its tab, whose program
    // holds the device open and reads nothing, ended with the session.
    u64 term_doc = 0;
    std::string tty;
    // A terminal's escape sequences (colours, mostly) are left out, as the
    // build's scanner leaves them out; one may be cut between two events.
    // A carriage return goes back to the line's start, as a terminal's does
    // (a progress bar drawn again in place, tqdm's, pip's): what comes after
    // it takes the line's place, unless it is a line's end (\r\n, which a
    // program on a terminal ends its lines with, the two perhaps in two
    // events). A line that never ends is cut into lines of kLongest.
    bool cr = false;
    static constexpr size_t kLongest = 4096;
    EscapeScan esc;
    void print(std::string_view text) {
        size_t line = 0;  // (where the line not ended yet starts in partial: the lines before are split off below)
        for (const char ch : text) {
            if (esc.take(ch) != EscapeScan::kText) continue;
            if (cr && ch != '\n' && ch != '\r') partial.resize(line);
            cr = ch == '\r';
            if (!cr) partial += ch;
            if (ch != '\n' && partial.size() - line >= kLongest) partial += '\n';
            if (partial.ends_with('\n')) line = partial.size();
        }
        size_t nl;
        while ((nl = partial.find('\n')) != std::string::npos) {
            output.push_back(partial.substr(0, nl));
            said.emplace_back(output.back(), print_style);
            partial.erase(0, nl + 1);
        }
        if (output.size() > 500) output.erase(output.begin(), output.begin() + static_cast<std::ptrdiff_t>(output.size() - 500));
    }
    // A path as the debugger knows it (another machine's: without ssh://host), and back.
    std::string there(const std::string& p) const { return !remote.empty() && p.starts_with(remote) ? p.substr(remote.size()) : p; }
    std::string here(std::string_view p) const { return p.empty() ? std::string() : remote + std::string(p); }
};

struct Debugger::State : DebugSession {
    // What to debug.
    std::string program, args, cwd;
    std::vector<std::string> env;  // ("NAME=value": a run configuration's, given the debugger and so the program)
    BuildTask::Debug conf;         // (and its "debug": the debugger, the request, the arguments laid over blit's...)
    // What was chosen before a test was debugged (its program and words for
    // that session alone): put back as the session ends.
    struct Chosen {
        std::string from, program, args, cwd;
        std::vector<std::string> env;
        BuildTask::Debug conf;
    };
    std::optional<Chosen> chosen_before;
    // A function of a program's called at each of its stops (debug_call_at_stops).
    struct StopCall {
        std::string program, expression;
        std::function<void(const std::string&)> then;
    } stop_call;
    std::function<void(u64, const std::string&, bool)> sim_stopped;  // (debug_sim's)
    std::function<void(const json::Value&)> serve;  // (debug_scripts': the adapter that is part of blit, for debug_open, and what it is told of the session)
    std::function<void(std::function<void(std::string)>)> served;
    bool board_waiting = false;    // F5 on a board: its build and flash under way, the session after them
    std::optional<Board> matched;  // (debug_board's: its board, with the probe found for it)
    bool looked = false;           // (and debug_board_look's done)
    // A board session asked for: its number, and whether it waits for what
    // is read or fetched before it starts; asked for again, or stopped, it
    // does not begin.
    u64 board_ask = 0;
    bool readying = false;
    // The board's ELF last looked at, and whether it has an RTOS or a heap
    // that is read live.
    struct BoardElf {
        std::string path;
        i64 stamp = 0;
        bool rtos_or_heap = false;
    } board_elf;
    DeviceId waiting_device;       // (the probe that one is to have)
    std::vector<std::shared_ptr<const std::atomic<bool>>> board_gone;  // the last board sessions' debuggers (and their gdb servers) let go of
    DeviceId gone_device;          // (the probe the last of them had)
    u64 next_hold = 1;
    std::vector<BoardHold> lent;   // board sessions ended for a flash or a Board action, to begin again after it
    // What waits for that (a board session started again, a flash, a Board
    // action): run from debug_sync once it has, or by gone_by at the latest,
    // never waited for on the main thread.
    std::vector<std::function<void()>> after_gone;
    u64 gone_by = 0;
    // Processes attached to that are being let go of (each debugger ending
    // on a thread of its own, the process told to go on after): blit,
    // quitting, gives them a moment first, as one left half let go of
    // stays stopped.
    std::vector<std::shared_ptr<const std::atomic<bool>>> letting_go;
    // debugpy's child processes (its "debugpyAttach" event's arguments), each
    // a session of its own once the sessions have been heard from.
    std::vector<std::string> children;
    // And those another language's adapter asks for (its "blitChild"'s arguments).
    std::vector<std::pair<const ScriptDebugger*, std::string>> script_children;
    // "Debug Python and native together": the next Python session's process
    // attached to by the native debugger too, once debugpy says which it is.
    bool mixed_next = false;
    std::vector<i64> mix_attach;
    // The merged stack's rows as last drawn: each its side ('p' Python, 'c'
    // native) and its frame there (of the session shown, or the other's).
    struct MixRow {
        char side = 'p';
        bool own = true;  // (the session shown's frame: chosen as any; else the other's, its source shown)
        u32 index = 0;
        std::string path;
        u32 line = 0;
    };
    std::vector<MixRow> mix_rows;
    // The signals tab (gdb's `info signals`, lldb's `process handle`): each
    // signal's line, what it does (stop, print, pass), as last read; and what
    // was changed in it, given to each session as it starts.
    u64 signals_doc = 0;
    std::vector<DebugSignal> signals;
    std::string signals_why;
    std::map<std::string, std::array<bool, 3>> signals_set;
    // The other threads held while the one shown steps or goes on (DAP's
    // singleThread; gdb's scheduler-locking too); and a stop at a
    // sanitizer's report (-1: as the program is, a sanitized one's on).
    bool freeze = false;
    // The thread a step was asked of, until the stop; and (rocgdb's) the
    // wave that was stepped when another wave's breakpoint took the stop,
    // said once the waves are read.
    i64 stepped = 0, wave_switch = 0;
    int sanitize = -1;
    int sanitized = -1;  // (whether the program is sanitized, as last looked: -1 not looked)
    std::string sanitized_of;
    // (The look itself, on a worker: -1 while it reads.)
    struct SanitizedLook {
        std::mutex mu;
        std::condition_variable done;
        int found = -1;
    };
    std::shared_ptr<SanitizedLook> sanitized_look;
    ~State() {
        for (const u64 until = now_ns() + 3'000'000'000ull; now_ns() < until; SDL_Delay(5)) {
            std::erase_if(letting_go, [](const std::shared_ptr<const std::atomic<bool>>& g) { return g->load(); });
            if (letting_go.empty()) break;
        }
    }
    // Breakpoints: by file (its full path, ssh:// for another machine's), by
    // line (from 0), each with what it waits for, if anything.
    struct Break {
        std::string cond;  // it stops only where this is true
        std::string hits;  // and only at this hit (a number: the Nth time it is reached)
        std::string log;   // a logpoint: this said (its {expressions} filled in) where it would stop, and no stop
        bool off = false;  // disabled: kept (and drawn so), not given to the debugger
        bool temp = false;  // blit's own, for a measurement (the DWT's cycles between two lines): taken away after, never kept with the folder's session
        // What the debugger has said of it, while a session has it: whether
        // it is verified (there is code there it can stop at; not yet, in a
        // library not loaded, or never, on a line with none), and if not why;
        // the line it was asked for (from 1) where it put it on another; its
        // id for it (and which debugger's), which its breakpoint events name.
        enum Said : u8 { kUnsaid, kVerified, kUnverified } said = kUnsaid;
        std::string why;
        std::string failed;  // why its condition could not be evaluated, the last time it was met (it stopped all the same)
        u32 moved_from = 0;
        i64 id = 0;
        const Dap* by = nullptr;
        void unsaid() { said = kUnsaid, why.clear(), moved_from = 0, id = 0, by = nullptr; }
        // As the debugger describes it (an answer's, an event's).
        void take(const json::Value& x, const Dap* dap) {
            said = x["verified"].boolean() ? kVerified : kUnverified;
            // (Why not: its message where it gives one (gdb's, where it could
            // not make it: a condition that names what is not there); else the
            // reason the protocol has for it, gdb's "pending"; lldb-dap says
            // neither.)
            why = said == kVerified ? std::string() : std::string(x["message"].exists() ? x["message"].str() : x["reason"].str());
            while (!why.empty() && (why.back() == '.' || why.back() == '\n' || why.back() == ' ')) why.pop_back();  // (one of several said in a row)
            if (x["id"].exists()) id = x["id"].integer(), by = dap;
        }
        // Its mark, in the gutter and in the Debug tab: a dot; one that waits
        // for something, a diamond; a logpoint, a diamond in a diamond. One
        // not verified is hollow; one disabled, in the quieter ink.
        struct Mark {
            u32 cp;
            const char* utf8;
        };
        Mark mark() const {
            if (said == kUnverified && !off) return cond.empty() && hits.empty() && log.empty() ? Mark{0x25CB, "\xE2\x97\x8B"} : Mark{0x25C7, "\xE2\x97\x87"};
            if (!log.empty()) return {0x25C8, "\xE2\x97\x88"};
            return cond.empty() && hits.empty() ? Mark{0x25CF, "\xE2\x97\x8F"} : Mark{0x25C6, "\xE2\x97\x86"};
        }
        bool operator==(const Break&) const = default;
    };
    using Lines = std::map<u32, Break>;
    std::map<std::string, Lines> breaks;
    // Why this session's debugger cannot have a breakpoint as it is (a
    // logpoint, or a hit count, it does not take), or "": it is given it.
    // A hit count is a number (the hit it stops from) but under debugpy,
    // which takes an expression too (">= 3", "% 2"): lldb-dap stops every
    // time at another, and gdb fails it.
    static bool hit_number(const std::string& hits) {
        return !hits.empty() && hits.size() < 9 && std::ranges::all_of(hits, [](char c) { return c >= '0' && c <= '9'; }) && std::atoi(hits.c_str()) >= 1;
    }
    std::string refused(const Break& b) const {
        if (!b.log.empty() && !can.log_points) return "this debugger has no logpoints";
        if (!b.hits.empty() && !can.hit_counts) return "this debugger takes no hit count";
        if (!b.hits.empty() && python.empty() && !script && used != "debugpy" && !hit_number(b.hits)) return "this debugger takes a hit count as a number (the hit it stops from)";
        return {};
    }
    LogBook logs;  // what the logpoints have said, since the last session began on its own
    // "Record the order threads take locks" is on; and the record last begun
    // (kept to be looked at once its session has ended).
    bool lock_record = false;
    std::shared_ptr<const LockRecord> locks_shown;
    std::vector<std::string> functions;  // breakpoints by a function's name
    // The file whose gutter was drawn last: its full path and breakpoints, kept
    // while gen_ stands (the gutter asks about each line).
    std::string gutter_of, gutter_full;
    const Lines* gutter_breaks = nullptr;
    u64 gutter_gen = 0;
    // A document whose breakpoints follow its text as it is edited, as Vim's
    // marks do: each breakpoint is a place at the start of its line, and
    // moves as such a place would (a line put above it takes it down, its
    // line joined to the one above takes it up). One for each document that
    // has had breakpoints, by its id.
    struct Mover final : EditListener {
        Debugger* dbg = nullptr;
        Editor* ed = nullptr;
        std::string raw, full;  // the document's path, and its full path
        void on_edit(const TextEdit& e) override;
    };
    std::map<u64, std::unique_ptr<Mover>> movers;
    void follow(Debugger* dbg, u64 doc, Editor& ed) {
        if (movers.contains(doc)) return;
        auto m = std::make_unique<Mover>();
        m->dbg = dbg;
        m->ed = &ed;
        m->raw = ed.path;
        m->full = full_path(ed.path);
        ed.listen(m.get());
        movers[doc] = std::move(m);
    }
    // The documents of a file that has no breakpoints left stop being followed (and those closed are forgotten).
    void unfollow(Host& h, const std::string& full) {
        for (auto it = movers.begin(); it != movers.end();) {
            Editor* ed = h.editor_of(it->first);
            if (ed && it->second->full != full) {
                ++it;
                continue;
            }
            if (ed) ed->unlisten(it->second.get());
            it = movers.erase(it);
        }
    }
    // The disassembly tab (its document's id; 0 when there is none): the
    // instructions around the frame shown's, a line each, and before those of
    // each source line a heading (its function, file and line, and its text).
    // The address of each line, 0 for a heading's.
    u64 disasm_doc = 0;
    std::vector<u64> disasm_addrs;
    // The instructions shown, as the debugger gave them, first to last:
    // more are asked for (disasm_more: one way at a time) as the cursor
    // comes near either end; an end with no more (the debugger gave none
    // new) is not asked about again.
    std::vector<DisIns> disasm_ins;
    std::string disasm_frame_path;
    std::string image;  // (the program debugged, whose processor says which custom instructions may be in it)
    bool disasm_more = false, disasm_top = false, disasm_bottom = false;
    u64 disasm_gen = 0;
    u64 disasm_at = 0;  // the address it is about, where not the frame's (the fault report's Enter): 0 the frame's
    // The fault report's tab: the report it shows (the last made), laid
    // out for the width of its split (`fault_width` columns), each row's
    // line of the report and the address Enter goes to there (0 none).
    u64 fault_doc = 0;
    // The debugger's log tab ("Show the debugger's log"): what went to and
    // from the adapter, as last filled (its count of messages).
    u64 log_doc = 0, log_seen = ~0ull;
    // The Waves view ("Show the GPU's waves"): the GPU debugger's lists read
    // at each stop, each of the tab's lines' thread, and its filter.
    u64 waves_doc = 0;
    std::vector<GpuWave> wave_list;
    std::vector<i64> waves_threads;
    std::string waves_filter;
    // The current wave's lanes, as the GPU debugger says them, for the
    // thread lane_for; the lane row's line in the tab and each of its
    // cells' lanes (by column from lanes_col).
    i64 lane_for = 0;
    GpuLanes lane;
    std::deque<std::shared_ptr<GpuLanesJob>> lane_jobs;  // (what is asked of each lane in turn, a round at a time)
    bool lane_asking = false;
    u64 lanes_line = ~0ull, lanes_col = 0;
    std::vector<int> lane_at;
    // "Show the GPU's vector registers" and "Show the GPU's dispatches".
    u64 vregs_doc = 0, disp_doc = 0;
    bool vregs_float = false;
    GpuVectorRegs vregs;  // (as last read; none: why)
    std::string vregs_why;
    u64 vregs_gen = 0;
    i64 vregs_for = 0;
    std::vector<std::string> disp_lines;
    // "Show a value in each GPU lane…": the expressions, each lane's values
    // as asked at the last stop (for the thread lanevals_for; gen: the
    // asking that is current), and each of the tab's lines' lane.
    u64 lanevals_doc = 0, lanevals_gen = 0;
    std::string lanevals_expr;
    i64 lanevals_for = 0;
    std::vector<LaneRow> lanevals;
    std::vector<int> lanevals_line;
    // The Peripherals tab (SVD): the chip's description (read from the
    // board's svd when first wanted), the peripherals opened in the tab, the
    // registers' values as read since the last stop (by address), and what
    // each line of the tab is (a peripheral's name; else none).
    std::string svd_path, svd_why, board_chip;
    std::vector<std::string> svd_no_read;  // (the board's registers not read unasked: run.json's svd.no_read)
    std::shared_ptr<const Svd> svd;
    u8 svd_arch = 0;    // (board_arch as the SVD was read)
    u8 board_arch = 0;  // (FaultFacts::Arch, as a stop's registers said: kept from stop to stop)
    // (Also those pinned to the top, kept in the folder's session; the
    // filter by name; the values' base (16, 2 or 10); and those read at the
    // stop before, the changed ones shown in the accent colour.)
    struct PeriphLine {
        std::string periph;  // ("": the heading's)
        i32 reg = -1, field = -1;  // (which of its registers, and of its fields: -1 none)
    };
    u64 periph_doc = 0, periph_gen = 0;
    std::set<std::string> periph_open, periph_pinned;
    std::map<u64, i64> periph_values, periph_before;
    std::vector<PeriphLine> periph_lines;
    std::string periph_filter;
    int periph_radix = 16;
    // Live watch: the expressions (kept in the folder's session), what each
    // is (as the debugger said at a stop) and its bytes as last read; the
    // tab's lines; the reader on its thread, through the board server's
    // second connection (livewatch.hpp), and why there is none.
    struct LiveVar {
        std::string expr;
        bool resolved = false, asked = false;
        std::string why;
        u64 addr = 0;
        u32 size = 0;
        LiveType type;
        std::string bytes;
        bool changed = false;
        // "Probe this" (in the source): also drawn at the end of each line
        // that names it while the board runs, with the least and most it
        // has been since the session began, and its last values.
        bool probe = false, seen = false;
        double lo = 0, hi = 0;
        std::vector<double> hist;
    };
    std::vector<LiveVar> live;
    u64 probe_reads = 0, probe_gen = 0;
    std::vector<i32> live_lines;
    u64 live_doc = 0, live_gen = 0;
    bool live_hex = false;
    int live_hz = 10, live_state = -1;
    std::string live_kind, live_why;
    u16 live_port = 0;
    std::shared_ptr<struct LivePoller> live_poller;
    std::map<std::string, std::shared_ptr<const LiveJob>> live_jobs;
    std::array<std::vector<LiveSpan>, static_cast<size_t>(LiveFor::kCount)> regs_want;  // (the registers read with it, by whose they are)
    LiveRegs regs;
    std::optional<bool> regs_on;  // (those in the source, as its command left it; none: debug.registers)
    bool units_on = false;        // (a chip's unit's tab is open)
    // Its scope (livewatch.hpp's LiveScope): the values plotted to a VCD a
    // wave tab follows, rolling or captured around the trigger.
    LiveTrigger live_trig;
    std::unique_ptr<LiveScope> live_scope;
    std::shared_ptr<StreamPlot> live_plot;
    u64 live_samples = 0;
    std::shared_ptr<const FaultReport> fault_shown;
    u32 fault_width = 0;
    std::vector<u32> fault_rows;
    std::vector<u64> fault_addrs;
    // The memory tab: a page of memory from mem_addr, 16 bytes a line, read
    // again at each stop; what it was asked for as.
    u64 mem_doc = 0, mem_addr = 0, mem_gen = 0;
    u64 mem_asked = 0;  // (the address asked for: a typed view's lines start at it, the bytes' at the 16 it is in)
    std::string mem_name;
    std::vector<i32> mem_last;  // (each byte as last read, -1 where it could not be)
    u64 mem_last_addr = 0;
    std::string mem_space;  // (the GPU's address space the page is in: "local", "shared"...; "" global)
    u32 mem_width = 8;  // (the hex digits of its addresses)
    MemShape mem_type;  // how its lines show it: size 0, as bytes and characters; else as values of that type
    bool mem_typed = false;
    static constexpr u32 kMemPage = 4096;
    u64 mem_len = kMemPage;  // (how much is shown: "Show memory at…" takes EXPR, LENGTH)
    u32 mem_unit = 1;        // (shown as bytes, or words of 2, 4 or 8 bytes, little-endian)
    // The expressions watched: each evaluated where it stopped, in the frame shown.
    struct Watch {
        std::string expr, value;
        bool failed = false;
        // Its members (a struct's, an array's), opened as a variable's are:
        // the debugger's reference for them, kept from its last evaluation.
        i64 ref = 0, named = 0, indexed = 0;
        bool open = false;
        std::vector<Var> kids;
        std::string before = {};  // (its value when the program went on: a value that differs at the next stop is marked changed)
        bool changed = false;
    };
    std::vector<Watch> watches;
    // How a variable's or a watch's value is shown (X): 1 in hex, 2 in
    // binary (an integer's, worked out here), by its path ("Locals/p/x") or
    // "watch:" and its expression; its members as it is, where they have
    // none of their own. Kept in the session.
    std::map<std::string, u8> formats;
    std::string var_path(u32 i) const {
        std::vector<std::string> path;
        for (u32 k = 0; k <= i && k < vars.size(); ++k) {
            path.resize(vars[k].depth);
            path.push_back(vars[k].name);
        }
        std::string out;
        for (const std::string& p : path) out += (out.empty() ? "" : "/") + p;
        return out;
    }
    u8 var_format(u32 i) const {
        for (std::string p = var_path(i); !p.empty(); p.resize(p.rfind('/') == std::string::npos ? 0 : p.rfind('/')))
            if (const auto it = formats.find(p); it != formats.end()) return it->second;
        return 0;
    }
    u8 watch_format(u32 w) const {
        const auto it = w < watches.size() ? formats.find("watch:" + watches[w].expr) : formats.end();
        return it == formats.end() ? 0 : it->second;
    }
    // The panel: a row for each thing shown, and the one chosen.
    enum Act : u8 { kNone, kProgram, kArgs, kCwd, kStart, kContinue, kPause, kOver, kInto, kOut, kStop, kThread, kFrame, kVar, kWatch, kWatchKid, kWatchAdd, kBreak, kFunction, kData, kInstr, kSession, kWaves, kException, kRestart, kBoard, kAttachBoard, kFault, kBackOver, kBackOut, kBackContinue, kOtherFrame, kSignals, kFreeze, kSanitize, kOrigin, kOperand, kHit, kRecord, kMoreFrames, kClock };
    // A row: a mark (a triangle, an arrow) before its text, in an ink of its
    // own; the text; something quieter after it; and on the right its key.
    struct Row {
        Act act = kNone;
        u32 index = 0;
        std::string text;
        Ink ink = ink::kText;
        u32 indent = 0;
        std::string mark, after, key;
        Ink mark_ink = ink::kMuted;
        // A value's row (a variable, a watch): its name is text, then its
        // value in the code font, in its kind's ink, in a column of its own;
        // its type at the right, quietly; what it was, where it changed.
        bool is_value = false, changed = false, reg = false;  // (reg: a register's, a number however it looks)
        std::string value = {}, type = {}, was = {}, note = {};
        std::string words = {};  // (a value's row as one line, as the debugger wrote it: the dumps')  // (note: what follows a register's value, its flags in words)
    };
    std::vector<Row> rows;
    u32 sel = 0, top = 0;
    i32 wheel = 0;  // (rows the mouse wheel has scrolled by since the panel was drawn)
    bool waves_open = false;  // the GPU's waves listed (below the variables), not one row
    // The other sessions, and whether one of them is in this one's place for
    // a moment (to hear from its debugger, or be sent breakpoints).
    std::vector<DebugSession> others;
    // A run configuration's debug.chain under way: those still to start, each
    // after the front session first stops; the configuration it is, chosen
    // again at its end ("": none under way).
    std::vector<std::string> chain;
    std::string chain_back;
    bool background = false;
    DebugSession& session() { return *this; }
    // The notes after the lines of each view (where it stopped, the values),
    // and what they were made for.
    struct Inline {
        u64 key[9] = {};
        std::vector<std::vector<u32>> cells;
        std::vector<GridNote> notes;
        std::vector<std::string> texts;  // (what each says: the tests)
    };
    Inline inline_[kMaxViews];
    std::string inline_lit;  // (the values the first view's notes have in the accent, as last drawn: the tests)
    std::vector<GridNote> notes_all[kMaxViews];  // (a view's notes, those that were there with these)
    Inline probe_inline[kMaxViews];  // (the probes' notes, while the board runs)
    // The exception filters chosen in the Debug tab, by the filter's id: on
    // or off, and the condition it stops on (where the debugger takes one).
    // Those not chosen are as the debugger has them.
    struct Choice {
        std::string cond;
        bool on = false;
    };
    std::map<std::string, Choice> exceptions;
    Choice choice(const Filter& f) const {
        if (const auto it = exceptions.find(f.id); it != exceptions.end()) return it->second;
        if (script && f.id == "uncaught") return {{}, true};  // (js-debug has it off: a program that ends by one would end unseen)
        if (!python.empty() && (f.id == "uncaught" || f.id == "raised")) return {{}, f.id == "uncaught"};  // (debugpy: uncaught on, raised off, whatever it says)
        return {{}, f.on};
    }
    // The debug console: its tab (0: none), its lines (what the debuggers
    // printed, what was typed and the answers), what is typed on its last
    // line and where in it the cursor is, and the lines typed before.
    struct Said {
        std::string text;
        u8 style = 0;   // (as the tab's runs: 2 an error's, 3 the accent, 4 quieter)
        u32 depth = 0;  // (a member's, under its value)
        i64 ref = 0;    // a value with members (its variablesReference): opened a level at a time
        bool open = false;
        u64 id = 0;
    };
    std::vector<Said> con;
    u64 con_doc = 0, con_ids = 0;
    std::string con_input;
    size_t con_at = 0;
    bool con_typing = true;  // (with Vim's keys: Esc leaves the line for the lines above, i or a comes back to it)
    bool con_changed = false;
    std::string con_partial;  // the front session's output of a line not ended yet, shown above the line typed on
    std::vector<std::string> con_history;
    size_t con_hist = 0;
    std::string con_draft;  // (what was being typed when the history was gone into)
    u64 con_back = 0;       // the split the keyboard came from
    static constexpr size_t kConLines = 3000, kConHistory = 100;
    Said& say(std::string text, u8 style, i64 ref = 0, u32 depth = 0) {
        con.push_back({std::move(text), style, depth, ref, false, ++con_ids});
        con_changed = true;
        return con.back();
    }
};

void Debugger::State::Mover::on_edit(const TextEdit& e) {
    // (Typing within a line, the most of what is done, moves no line.)
    if (e.start_row == e.old_end_row && e.old_end_row == e.new_end_row) return;
    State& u = *dbg->s_;
    if (ed->path != raw) raw = ed->path, full = full_path(raw);  // (saved under another name)
    const auto it = u.breaks.find(full);
    if (it == u.breaks.end() || it->second.empty() || it->second.rbegin()->first < e.start_row) return;
    Lines moved;
    for (const auto& [line, b] : it->second) {
        u32 to = line;
        if (line > e.old_end_row || (line == e.old_end_row && e.old_end_col == 0)) to = line - e.old_end_row + e.new_end_row;  // after what changed
        else if (line > e.start_row) to = e.start_row;  // in what was taken away: where it was
        moved.try_emplace(to, b);  // (two that come to one line are one)
    }
    if (moved == it->second) return;
    it->second = std::move(moved);
    ++dbg->gen_;
}

Debugger::Debugger(Host& host, u64& gen) : host_(host), gen_(gen), s_(std::make_shared<State>()) {}
Debugger::~Debugger() = default;

u64 Debugger::debug_stops() const { return s_->stops; }
bool Debugger::debug_stopped() const { return s_ && s_->state == State::kStopped; }

bool Debugger::debug_running() const {
    if (!s_) return false;
    return s_->state != State::kIdle || std::ranges::any_of(s_->others, [](const DebugSession& s) { return s.state != State::kIdle; });
}

// The status bar's GPU focus while stopped in one of the GPU's waves: its
// work-group and number in it, and its lane once known.
void Debugger::debug_target(std::string* program, std::string* args, std::string* cwd) const {
    *program = s_->program, *args = s_->args, *cwd = s_->cwd;
}

std::string Debugger::debug_gpu_focus() const {
    if (!s_) return {};
    const State& u = *s_;
    if (!u.dap || !u.gpu || u.state != State::kStopped) return {};
    const auto w = std::ranges::find_if(u.wave_list, [&](const GpuWave& g) { return g.thread == u.thread; });
    if (w == u.wave_list.end()) return {};
    std::string out = u.wave_name(*w);
    if (u.lane_for == u.thread && u.lane.current >= 0) out += " lane " + std::to_string(u.lane.current);
    return out;
}

// ---------------------------------------------------------------- several sessions

// The session in front kept aside, among the others, and a fresh one in its place.
// The front session has first stopped: it is parked among the others, and
// the chain's next configuration chosen and started as F5 starts one; at the
// chain's end, its own configuration chosen again.
void Debugger::debug_chain_next() {
    State& u = *s_;
    if (u.chain_back.empty()) return;
    if (u.chain.empty()) {
        host_.run_config_choose(std::exchange(u.chain_back, {}));
        return;
    }
    const std::string next = u.chain.front();
    u.chain.erase(u.chain.begin());
    if (!host_.run_config_choose(next)) {
        u.chain.clear();
        host_.run_config_choose(std::exchange(u.chain_back, {}));
        return host_.notify("debug.chain: no run configuration is named " + next, 1);
    }
    debug_park();
    debug_start();
}

void Debugger::debug_park() {
    State& u = *s_;
    if (!u.dap && u.state == State::kIdle) return;
    u.others.push_back(std::move(u.session()));
    u.session() = DebugSession{};
}

// Another session to the front (the one there among the others): its stack
// shown as it left it, its variables and watches asked for again.
void Debugger::debug_switch(size_t i) {
    State& u = *s_;
    if (i >= u.others.size()) return;
    std::swap(u.session(), u.others[i]);
    if (u.state == State::kStopped && u.frame < u.frames.size()) debug_frame(u.frame, true);
    ++gen_;
    host_.redraw();
}

// Something done in each of the other sessions too (breakpoints sent), each in turn in the front one's place.
void Debugger::debug_each_other(const std::function<void()>& fn) {
    State& u = *s_;
    if (u.background) return;
    for (DebugSession& other : u.others) {
        std::swap(u.session(), other);
        u.background = true;
        fn();
        u.background = false;
        std::swap(u.session(), other);
    }
}

// F5's session again, beside the one under way (which is kept aside).
void Debugger::debug_start_another() {
    State& u = *s_;
    if (u.state != State::kIdle) debug_park();
    debug_start();
}

// ---------------------------------------------------------------- breakpoints

// A breakpoint on the cursor's line (or the line given, from 0), or not.
void Debugger::debug_toggle_break(i64 at) {
    State& u = *s_;
    const Front d = host_.front();
    if (debug_disasm_front()) {  // at the cursor's instruction
        const u64 line = at >= 0 ? static_cast<u64>(at) : d.ed->buf.line_of(d.ed->cursor());
        const u64 a = line < u.disasm_addrs.size() ? u.disasm_addrs[line] : 0;
        if (!a) return;
        if (!u.can.instruction_breaks) return host_.notify("This debugger cannot break at an instruction");
        if (!u.ibreaks.erase(a)) u.ibreaks.insert(a);
        debug_send_instructions();
        ++gen_;
        host_.redraw();
        return;
    }
    if (d.ed->path.empty() || !d.file) return;
    const std::string path = full_path(d.ed->path);
    u32 line = static_cast<u32>(at >= 0 ? static_cast<u64>(at) : d.ed->buf.line_of(d.ed->cursor()));
    State::Lines& lines = u.breaks[path];
    // (A Python file's blank or comment line has no code to stop at, and
    // debugpy would take the line before, maybe another branch's: the next
    // line of code instead, as the cursor's line means.)
    const ScriptDebugger* const by = script_debugger_for(path);
    if (const std::string_view comment = path.ends_with(".py") || path.ends_with(".ipynb") ? "#" : path.ends_with(".lua") ? "--" : by ? by->comment : ""; !comment.empty() && !lines.contains(line)) {
        const Buffer& b = d.ed->buf;
        auto code = [&](u64 l) {
            const std::string t = trimmed(b.text(b.line_start(l), d.ed->line_end(l) - b.line_start(l)));
            return !t.empty() && !t.starts_with(comment);
        };
        u64 l = line;
        while (l + 1 < b.line_count() && !code(l) && l - line < 50) ++l;
        if (code(l)) line = static_cast<u32>(l);
    }
    if (!lines.erase(line)) lines.emplace(line, State::Break{});
    if (lines.empty()) {
        u.breaks.erase(path);
        u.unfollow(host_, path);
    } else {
        u.follow(this, d.doc, *d.ed);
    }
    debug_send_breaks(path);
    ++gen_;
    host_.redraw();
}

// A breakpoint of blit's own on a line (from 0) of the file in front, for a
// measurement; false when the line has one already (the user's, left as it
// is) or the front is not a file.
bool Debugger::debug_temp_break(u32 line) {
    State& u = *s_;
    const Front d = host_.front();
    if (!d.ed || d.ed->path.empty() || !d.file) return false;
    const std::string path = full_path(d.ed->path);
    State::Lines& lines = u.breaks[path];
    if (lines.contains(line)) return false;
    State::Break b;
    b.temp = true;
    lines.emplace(line, std::move(b));
    u.follow(this, d.doc, *d.ed);
    debug_send_breaks(path);
    ++gen_;
    host_.redraw();
    return true;
}

// blit's own breakpoints taken away, in every file.
void Debugger::debug_temp_clear() {
    State& u = *s_;
    std::vector<std::string> changed;
    for (auto it = u.breaks.begin(); it != u.breaks.end();) {
        if (std::erase_if(it->second, [](const auto& kv) { return kv.second.temp; })) changed.push_back(it->first);
        if (it->second.empty()) {
            const std::string path = it->first;
            it = u.breaks.erase(it);
            u.unfollow(host_, path);
        } else {
            ++it;
        }
    }
    for (const std::string& path : changed) debug_send_breaks(path);
    if (changed.empty()) return;
    ++gen_;
    host_.redraw();
}

// One of blit's own breakpoints taken away: the first line of a measurement
// once counting has started, so that the line's other places (a for
// loop's back edge, at -O1 the same line as its start) do not stop it
// again on every pass, each stop's halt and resume in the count.
void Debugger::debug_temp_drop(const std::string& path, u32 line) {
    State& u = *s_;
    auto it = u.breaks.find(path);
    if (it == u.breaks.end()) return;
    auto b = it->second.find(line);
    if (b == it->second.end() || !b->second.temp) return;
    it->second.erase(b);
    if (it->second.empty()) {
        u.breaks.erase(it);
        u.unfollow(host_, path);
    }
    debug_send_breaks(path);
    ++gen_;
    host_.redraw();
}

// The lines (from 0) of a file's breakpoints of blit's own, where they are
// now (moved with the text, or by the debugger to a line with code).
std::vector<u32> Debugger::debug_temp_lines(const std::string& path) const {
    std::vector<u32> out;
    if (!s_) return out;
    if (auto it = s_->breaks.find(path); it != s_->breaks.end())
        for (const auto& [l, b] : it->second)
            if (b.temp) out.push_back(l);
    return out;
}

// Where it stopped: the top frame's file and line (from 1).
bool Debugger::debug_stop_place(std::string* path, u32* line) const {
    if (!s_ || s_->state != State::kStopped || s_->frames.empty() || s_->frames[0].path.empty()) return false;
    *path = full_path(s_->frames[0].path);
    *line = s_->frames[0].line;
    return true;
}

// Shift+F9: a breakpoint's condition and hit count, asked for in turn (each
// as it is now; nothing typed in both is a plain breakpoint). Of the
// breakpoint chosen in the Debug tab while it has the keyboard; else of the
// cursor's line, which gets one if it has none.
void Debugger::debug_edit_break(int part) {
    State& u = *s_;
    std::string path;
    u32 line = 0;
    // (An exception filter chosen there: the condition it stops on, where the debugger takes one; on, then.)
    if (part == 0 && host_.panel_has_keyboard() && host_.panel_tab() == 4 && u.sel < u.rows.size() && u.rows[u.sel].act == State::kException && u.rows[u.sel].index < u.filters.size()) {
        const State::Filter f = u.filters[u.rows[u.sel].index];
        if (!f.condition || !u.can.exception_options) return host_.notify("This debugger takes no condition for " + f.label);
        return host_.ask(Host::kText, "Condition", u.choice(f).cond, [this, f](const std::string& typed) {
            s_->exceptions[f.id] = {trimmed(typed), true};
            debug_send_exceptions();
            ++gen_;
            host_.redraw();
        });
    }
    if (!debug_chosen_break(-1, &path, &line)) return;
    State::Break was;
    bool had = false;
    if (auto f = u.breaks.find(path); f != u.breaks.end())
        if (auto b = f->second.find(line); b != f->second.end()) was = b->second, had = true;
    // (What was typed, as the breakpoint's now: one made where there was none.)
    auto take = [this, path, line](const std::string& cond, const std::string& hits, const std::string& log) {
        State& v = *s_;
        State::Break& b = v.breaks[path][line];
        b.cond = cond, b.hits = hits, b.log = log;
        b.failed.clear();  // (a new condition: not known to fail)
        if (const Front d = host_.front(); d.file && full_path(d.ed->path) == path) v.follow(this, d.doc, *d.ed);
        debug_send_breaks(path);
        ++gen_;
        host_.redraw();
    };
    // ("Add a conditional breakpoint…" and "Add a logpoint…": that one
    // question alone, the rest as it was; nothing typed where there was no
    // breakpoint makes none.)
    if (part == 1)
        return host_.ask(Host::kText, "Condition: stops only when true, as the language writes it (i == 2)", was.cond, [take, was, had](const std::string& typed) {
            if (!had && trimmed(typed).empty()) return;
            take(trimmed(typed), was.hits, was.log);
        });
    if (part == 2)
        return host_.ask(Host::kText, "Log message: printed in place of stopping, {x} for x's value", was.log, [take, was, had](const std::string& typed) {
            if (!had && trimmed(typed).empty()) return;
            take(was.cond, was.hits, trimmed(typed));
        });
    // (Each prompt says what it takes, and which of the three it is.)
    host_.ask(Host::kText, "Condition, 1 of 3: stops only when true, as the language writes it (i == 2); empty for always", was.cond, [this, take, hits = was.hits, log = was.log](const std::string& cond) {
        host_.ask(Host::kText, "Hit count, 2 of 3: stops from the Nth time on (3, or >= 3, % 2 where the debugger takes it); empty for every time", hits, [this, take, log, cond = trimmed(cond)](const std::string& typed) {
            // (A number, the hit it stops from; an expression, debugpy's alone.)
            const State& w = *s_;
            const bool python = !w.python.empty() || w.used == "debugpy" || w.script || (w.state == State::kIdle && (w.program.ends_with(".py") || script_debugger_for(w.program)));
            if (const std::string h = trimmed(typed); !h.empty() && !State::hit_number(h) && !python)
                return host_.notify(std::ranges::all_of(h, [](char c) { return c >= '0' && c <= '9'; })
                                        ? "Not changed: a hit count starts at 1 (it stops from that hit on)"
                                        : "Not changed: " + (w.used.empty() || w.used == "debugpy" ? std::string("this debugger") : w.used.ends_with("'s") ? w.used.substr(0, w.used.size() - 2) : w.used) + " takes a hit count as a number (it stops from that hit on); debugpy takes \">= 3\" and \"% 2\" too",
                                    1);
            // Last, a message to log in place of stopping ({x} for x's value).
            host_.ask(Host::kText, "Log message, 3 of 3: printed in place of stopping, {x} for x's value; empty to stop", log, [take, cond, hits = trimmed(typed)](const std::string& message) { take(cond, hits, trimmed(message)); });
        });
    });
}

// Every breakpoint taken away (in every file: and the function and
// instruction breakpoints, and the session's watched writes), or every one
// disabled, or, where all are disabled, enabled again; each session given
// them. (blit's own, for a measurement, stay.)
void Debugger::debug_breaks_every(bool remove) {
    State& u = *s_;
    size_t n = 0;
    bool any_on = false;
    for (const auto& [p, lines] : u.breaks)
        for (const auto& [l, b] : lines)
            if (!b.temp) ++n, any_on |= !b.off;
    const size_t more = remove ? u.functions.size() + u.ibreaks.size() + u.data.size() : 0;
    if (n + more == 0) return host_.notify("No breakpoints");
    std::vector<std::string> paths;
    for (const auto& [p, lines] : u.breaks) paths.push_back(p);
    for (const std::string& p : paths) {
        State::Lines& lines = u.breaks[p];
        if (remove) std::erase_if(lines, [](const auto& l) { return !l.second.temp; });
        for (auto& [l, b] : lines)
            if (!b.temp && !remove) b.off = any_on, b.unsaid();
        if (lines.empty()) {
            u.breaks.erase(p);
            u.unfollow(host_, p);
        }
        debug_send_breaks(p);
    }
    if (remove) {
        if (!u.functions.empty()) u.functions.clear(), debug_send_functions();
        if (!u.ibreaks.empty()) u.ibreaks.clear(), debug_send_instructions();
        while (!u.data.empty()) debug_data_drop(u.data.size() - 1);
    }
    const size_t all = n + more;
    host_.notify(std::string(remove ? "Removed " : any_on ? "Disabled " : "Enabled ") + std::to_string(remove ? all : n) + ((remove ? all : n) == 1 ? " breakpoint" : " breakpoints"));
    ++gen_;
    host_.redraw();
}

// The breakpoint chosen in the Debug tab while it has the keyboard; else
// the cursor's line (or the line given, from 0), whose file's breakpoints
// follow its lines from now.
bool Debugger::debug_chosen_break(i64 at, std::string* path, u32* line) {
    State& u = *s_;
    if (at < 0 && host_.panel_has_keyboard() && host_.panel_tab() == 4 && u.sel < u.rows.size() && u.rows[u.sel].act == State::kBreak) {  // (4: the Debug tab)
        u32 n = 0;
        for (const auto& [p, lines] : u.breaks)
            for (const auto& [l, b] : lines)
                if (n++ == u.rows[u.sel].index) *path = p, *line = l;
        return !path->empty();
    }
    const Front d = host_.front();
    if (d.ed->path.empty() || !d.file || d.loading) return false;
    *path = full_path(d.ed->path);
    *line = static_cast<u32>(at >= 0 ? static_cast<u64>(at) : d.ed->buf.line_of(d.ed->cursor()));
    u.follow(this, d.doc, *d.ed);
    return true;
}

// A breakpoint disabled (kept, drawn so, and not given to the debugger),
// or enabled again: the one chosen in the Debug tab, or the cursor's line's.
void Debugger::debug_enable_break(i64 at) {
    State& u = *s_;
    std::string path;
    u32 line = 0;
    if (!debug_chosen_break(at, &path, &line)) return;
    const auto f = u.breaks.find(path);
    const auto b = f == u.breaks.end() ? State::Lines::iterator() : f->second.find(line);
    if (f == u.breaks.end() || b == f->second.end()) return host_.notify("No breakpoint on this line");
    b->second.off = !b->second.off;
    b->second.unsaid();
    debug_send_breaks(path);
    ++gen_;
    host_.redraw();
}

// A file's breakpoints, to a session under way (those disabled left out).
void Debugger::debug_send_breaks(const std::string& path) {
    State& u = *s_;
    debug_each_other([&] { debug_send_breaks(path); });  // (every session has them)
    if (!u.dap || u.state == State::kStarting) return;  // (all are sent when the debugger is ready for them)
    // (A Lua file's are blit's own scripts' while those are debugged, and theirs are no other's.)
    if (u.own_scripts() ? !path.ends_with(".lua") : path.ends_with(".lua") && std::ranges::any_of(u.others, &DebugSession::own_scripts)) return;
    std::string a = "{\"source\":{\"path\":" + json::quoted(u.there(path)) + "},\"breakpoints\":[";
    std::vector<u32> asked;  // (the lines, as the answer has them in turn)
    if (auto it = u.breaks.find(path); it != u.breaks.end()) {
        bool first = true;
        for (auto& [l, b] : it->second) {
            b.id = 0, b.by = nullptr;  // (the answer gives them their ids again: events meanwhile are of those there were)
            if (b.off) continue;
            // (A logpoint or a hit count this debugger does not take is not
            // given it, which would stop at it every time: not verified, and why.)
            if (const std::string why = u.refused(b); !why.empty()) {
                if (!u.background) b.said = State::Break::kUnverified, b.why = why, b.moved_from = 0;
                continue;
            }
            asked.push_back(l);
            a += std::string(first ? "" : ",") + "{\"line\":" + std::to_string(l + 1);
            if (!b.cond.empty()) a += ",\"condition\":" + json::quoted(b.cond);
            if (!b.hits.empty()) {
                // (gdb takes the hits to pass over, the others the hit to stop at.)
                std::string hits = b.hits;
                if (u.gdb && std::ranges::all_of(hits, [](char c) { return c >= '0' && c <= '9'; }) && hits.size() < 9)
                    hits = std::to_string(std::max(1, std::atoi(hits.c_str())) - 1);
                if (u.script) hits = u.script->hits(hits);
                a += ",\"hitCondition\":" + json::quoted(hits);
            }
            if (!b.log.empty()) a += ",\"logMessage\":" + json::quoted(log_mark(u.logs.point(path, l + 1, b.log), b.log) + "\n");
            a += "}";
            first = false;
        }
    }
    if (u.run_to_path == path) {  // (run to the cursor: there too, until it stops)
        const bool listed = std::ranges::find(asked, u.run_to_line) != asked.end();
        if (!listed) a += std::string(a.back() == '[' ? "" : ",") + "{\"line\":" + std::to_string(u.run_to_line + 1) + "}";
    }
    a += "]}";
    u.dap->request("setBreakpoints", a, [this, path, asked](const Dap::Message& m) { debug_breaks_said(path, asked, m.success, m.body()["breakpoints"], m.message); });
}

// What the debugger says of a file's breakpoints (each, in the order they
// were sent): verified or not, and why; and where it put one on another line
// than it was asked for (a line with no code: the next that has some), it
// is on that line from now. An answer about breakpoints that have changed
// since (an edit moved them, one was added) is passed over: the next counts.
// (What the session in front says: those aside have them too, and say much
// the same, with ids of their own.)
void Debugger::debug_breaks_said(const std::string& path, const std::vector<u32>& asked, bool ok, const json::Value& answers, const std::string& message) {
    State& u = *s_;
    const auto f = u.background && !u.own_scripts() ? u.breaks.end() : u.breaks.find(path);
    if (f == u.breaks.end()) return;
    State::Lines& lines = f->second;
    if (static_cast<size_t>(std::ranges::count_if(lines, [&](const auto& l) { return !l.second.off && u.refused(l.second).empty(); })) != asked.size()) return;
    for (const u32 l : asked)
        if (!lines.contains(l) || lines.at(l).off) return;
    std::vector<std::pair<u32, u32>> moves;
    size_t i = 0;
    for (const json::Value x : answers) {
        if (i == asked.size()) break;  // (run to the cursor's, after them)
        State::Break& b = lines.at(asked[i]);
        const i64 line = x["line"].integer();
        b.take(x, u.dap.get());
        if (b.said == State::Break::kVerified && line > 0 && static_cast<u32>(line - 1) != asked[i]) moves.emplace_back(asked[i], static_cast<u32>(line - 1));
        ++i;
    }
    for (; !ok && i < asked.size(); ++i) {  // (refused, all of them: why)
        State::Break& b = lines.at(asked[i]);
        b.said = State::Break::kUnverified;
        b.why = why_not(message);
    }
    debug_breaks_moved(path, moves);
    ++gen_;
    host_.redraw();
}

// Breakpoints the debugger has on other lines than they were asked for
// (from, to): each on its line now (in the session kept so), the line it
// was asked for said. One that comes to a line with one already is one with
// it (that one stays), and the debugger is given the file's again.
void Debugger::debug_breaks_moved(const std::string& path, const std::vector<std::pair<u32, u32>>& moves) {
    State& u = *s_;
    if (moves.empty()) return;
    State::Lines& lines = u.breaks[path];
    std::vector<std::pair<u32, State::Break>> taken;
    for (const auto& [from, to] : moves) {
        auto node = lines.extract(from);
        if (node.empty()) continue;
        if (!node.mapped().moved_from) node.mapped().moved_from = from + 1;
        taken.emplace_back(to, std::move(node.mapped()));
    }
    bool merged = false;
    for (auto& [to, b] : taken) {
        if (b.moved_from == to + 1) b.moved_from = 0;  // (back where it was asked for)
        merged |= !lines.try_emplace(to, std::move(b)).second;
    }
    if (merged) debug_send_breaks(path);
}

// A breakpoint event: one the debugger has changed (verified once its
// library is loaded, put on another line), made (gdb's `break` typed to it)
// or taken away.
void Debugger::debug_break_event(const json::Value& body) {
    State& u = *s_;
    if (u.background) return;  // (the session in front's, as its answers)
    const json::Value x = body["breakpoint"];
    const std::string_view reason = body["reason"].str();
    const i64 id = x["id"].integer();
    std::string path;
    u32 at = 0;
    State::Break* b = nullptr;
    for (auto& [p, lines] : u.breaks)
        for (auto& [l, one] : lines)
            if (id && one.id == id && one.by == u.dap.get()) path = p, at = l, b = &one;
    const i64 line = x["line"].integer();
    if (reason == "removed" && b) {
        u.breaks[path].erase(at);
        if (u.breaks[path].empty()) {
            u.breaks.erase(path);
            u.unfollow(host_, path);
        }
    } else if (reason == "changed" && b) {
        b->take(x, u.dap.get());
        if (b->said == State::Break::kVerified && line > 0 && static_cast<u32>(line - 1) != at) debug_breaks_moved(path, {{at, static_cast<u32>(line - 1)}});
    } else if (reason == "new" && !b && line > 0 && !x["source"]["path"].str().empty()) {
        const std::string where = u.here(x["source"]["path"].str());
        State::Break& made = u.breaks[where][static_cast<u32>(line - 1)];
        made.take(x, u.dap.get());
        host_.each_doc([&](u64 doc, Editor& ed) {  // (its file's lines followed, where it is open)
            if (!ed.path.empty() && full_path(ed.path) == where) u.follow(this, doc, ed);
        });
    } else {
        return;
    }
    ++gen_;
    host_.redraw();
}

// The breakpoints by function name, to a session under way.
// The functions a sanitizer's runtime calls as it reports (AddressSanitizer,
// UndefinedBehaviorSanitizer, ThreadSanitizer), and as it ends the program.
static constexpr const char* kSanitizerHooks[] = {"__asan_on_error", "__ubsan_on_report", "__tsan_on_report", "__sanitizer::Die"};
static bool sanitizer_hook(std::string_view name) {
    if (const size_t tick = name.find('`'); tick != std::string_view::npos) name.remove_prefix(tick + 1);
    for (const char* h : kSanitizerHooks)
        if (name.starts_with(h)) return true;
    return false;
}

void Debugger::debug_send_functions() {
    State& u = *s_;
    debug_each_other([&] { debug_send_functions(); });
    if (!u.dap || u.state == State::kStarting) return;  // (sent when the debugger is ready for them)
    // (One that does not say it can, CMake's: none sent, where none are
    // wanted; its session ends at a request it has no handler for.)
    if (!u.can.function_breaks && u.functions.empty()) return;
    std::string a = "{\"breakpoints\":[";
    for (size_t i = 0; i < u.functions.size(); ++i) a += std::string(i ? "," : "") + "{\"name\":" + json::quoted(u.functions[i]) + "}";
    // (A sanitized program's report: the hooks its runtime calls as it
    // reports, breakpoints too, not among the user's.)
    if (debug_sanitized())
        for (const char* f : kSanitizerHooks) a += std::string(a.back() == '[' ? "" : ",") + "{\"name\":" + json::quoted(f) + "}";
    u.dap->request("setFunctionBreakpoints", a + "]}");
}

// Whether a session's stops at a sanitizer's report: debug.sanitizer's
// toggle, else whether its program was built with one (ASan's, UBSan's,
// TSan's runtime in it).
bool Debugger::debug_sanitized() {
    State& u = *s_;
    if (!u.compiled() || u.snapshot() || u.sanitize == 0) return false;
    if (u.sanitize == 1) return true;
    if (u.program.empty()) return false;
    debug_sanitized_look();
    if (u.sanitized < 0 && u.sanitized_look) {
        // (Begun as the session began, so by the time its breakpoints are
        // sent it is usually done: what is left of it is waited for, as the
        // program must not run before the hooks' breakpoints are set.)
        State::SanitizedLook& look = *u.sanitized_look;
        std::unique_lock lock(look.mu);
        look.done.wait_for(lock, std::chrono::seconds(10), [&] { return look.found >= 0; });
        u.sanitized = look.found == 1;
    }
    return u.sanitized == 1;
}

namespace {

// Whether a program has a sanitizer's runtime in it: ASan's, UBSan's or
// TSan's entry points named in it (what `grep -a -m1 -e __asan_init -e
// __ubsan_handle_ -e __tsan_init` finds, ELF or Mach-O alike). Read here
// in pieces, with no shell; on another machine, grep there.
bool sanitizer_in(const std::string& dir, const std::string& program) {
    if (is_remote(dir)) {
        std::string out;
        return fs_run(dir, "grep -a -c -m1 -e __asan_init -e __ubsan_handle_ -e __tsan_init " + sh_word(program) + " 2>/dev/null", &out, 10000) && std::atoi(out.c_str()) > 0;
    }
    const int fd = ::open(program.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    static constexpr std::string_view kNames[] = {"__asan_init", "__ubsan_handle_", "__tsan_init"};
    constexpr size_t kKeep = 16;  // (the longest name's length, less one, kept from the piece before: a name across two pieces)
    std::string buf(kKeep + (4u << 20), '\0');
    size_t kept = 0;
    bool found = false;
    for (;;) {
        const ssize_t n = ::read(fd, buf.data() + kept, buf.size() - kept);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        const std::string_view piece(buf.data(), kept + static_cast<size_t>(n));
        if (std::ranges::any_of(kNames, [&](std::string_view name) { return piece.find(name) != std::string_view::npos; })) {
            found = true;
            break;
        }
        kept = std::min(kKeep, piece.size());
        std::memmove(buf.data(), piece.data() + piece.size() - kept, kept);
    }
    ::close(fd);
    return found;
}

}  // namespace

// The program looked at for a sanitizer's runtime, on a thread of its own
// (once for each program): a large debug or HIP build is read to its end
// when it has none.
void Debugger::debug_sanitized_look() {
    State& u = *s_;
    if (!u.compiled() || u.snapshot() || u.program.empty() || u.sanitized_of == u.program) return;
    u.sanitized_of = u.program;
    u.sanitized = -1;
    auto look = std::make_shared<State::SanitizedLook>();
    u.sanitized_look = look;
    thread_start([look, dir = host_.default_workdir(), program = u.there(full_path(u.program))] {
        const bool yes = sanitizer_in(dir, program);
        {
            std::lock_guard lock(look->mu);
            look->found = yes;
        }
        look->done.notify_all();
    }).detach();  // (it holds nothing of the debugger's: only what it found, shared)
}

void Debugger::debug_shell(const std::string& dir, std::string cmd, int ms, std::function<void(bool, const std::string&)> then) {
    host_.background([dir, cmd = std::move(cmd), ms, then = std::move(then)](std::stop_token) -> std::function<void()> {
        std::string out;
        const bool ok = fs_run(dir, cmd, &out, ms);
        return [then, ok, out = std::move(out)] { then(ok, out); };
    });
}

// "Stop at sanitizer reports": on, off (where the program is sanitized it
// is on unless turned off).
void Debugger::debug_sanitizer_toggle() {
    State& u = *s_;
    const bool on = debug_sanitized();
    u.sanitize = on ? 0 : 1;
    debug_send_functions();
    host_.notify(on ? "Sanitizer reports: not stopped at" : "Sanitizer reports: stopped at (ASan, UBSan, TSan)");
    ++gen_;
    host_.redraw();
}

// "Hold the other threads while stepping": a step, a continue, runs the
// thread shown alone (DAP's singleThread; gdb's scheduler-locking too).
void Debugger::debug_freeze_toggle() {
    State& u = *s_;
    u.freeze = !u.freeze;
    auto set = [this] {
        if (s_->dap && s_->gdb && s_->state == State::kStopped)
            s_->dap->request("evaluate", "{\"expression\":" + json::quoted(s_->freeze ? "set scheduler-locking on" : "set scheduler-locking replay") + ",\"context\":\"repl\"}");
    };
    set();
    debug_each_other(set);
    host_.notify(u.freeze ? "Other threads held while stepping and continuing" : "All threads run while stepping and continuing");
    ++gen_;
    host_.redraw();
}

// ---------------------------------------------------------------- signals

namespace {

// The command that makes a signal so.
std::string signal_command(const std::string& name, const std::array<bool, 3>& set, bool gdb) {
    if (gdb) return "handle " + name + (set[0] ? " stop" : " nostop") + (set[1] || set[0] ? " print" : " noprint") + (set[2] ? " pass" : " nopass");
    auto b = [](bool on) { return on ? "true" : "false"; };
    return std::string("process handle ") + name + " -s " + b(set[0]) + " -n " + b(set[1]) + " -p " + b(set[2]);
}

}  // namespace

// "Signals": the debugger's table of what it does at each signal, in a tab
// of its own; s, p, a toggle the line's stop, print, pass to the program.
void Debugger::debug_signals_open() {
    State& u = *s_;
    if (!u.dap || !u.compiled() || u.state == State::kStarting) return host_.notify("No native program is being debugged (the signals are gdb's and lldb's)", 1);
    host_.tab(u.signals_doc, "Signals", true);
    debug_signals_read();
}

void Debugger::debug_signals_read() {
    State& u = *s_;
    if (!u.dap) return;
    const bool gdb = u.gdb;
    u.dap->request("evaluate", std::string("{\"expression\":") + (gdb ? "\"info signals\"" : "\"`process handle\"") + ",\"context\":\"repl\"}", [this, gdb](const Dap::Message& m) {
        State& v = *s_;
        v.signals = m.success ? read_signals(m.body()["result"].str(), gdb) : std::vector<DebugSignal>{};
        v.signals_why = m.success ? (v.signals.empty() ? "The debugger listed no signals" : "") : (m.message.empty() ? "The debugger could not list its signals" : m.message);
        debug_signals_fill();
    });
}

void Debugger::debug_signals_fill() {
    State& u = *s_;
    if (!u.signals_doc || !host_.editor_of(u.signals_doc)) return;
    // (Runs of text in a style each, where each starts: the heading and each
    // signal's description muted.)
    std::string text = "Signals \xC2\xB7 s stop  p print  a pass to the program  r read again\n\n";
    std::vector<u32> off{0};
    std::vector<u8> style{4};
    if (!u.signals_why.empty()) text += u.signals_why + "\n";
    size_t width = 8;
    for (const DebugSignal& s : u.signals) width = std::max(width, s.name.size() + 2);
    for (const DebugSignal& s : u.signals) {
        off.push_back(static_cast<u32>(text.size())), style.push_back(0);
        text += s.name + std::string(width - s.name.size(), ' ');
        text += s.stop ? "stop   " : "-      ";
        text += s.print ? "print  " : "-      ";
        text += s.pass ? "pass   " : "-      ";
        off.push_back(static_cast<u32>(text.size())), style.push_back(4);
        text += s.what + "\n";
    }
    // (The cursor kept on the line it was on.)
    i64 line = -1;
    if (const Editor* ed = host_.editor_of(u.signals_doc)) line = static_cast<i64>(ed->buf.line_of(ed->cursor()));
    host_.tab_fill(u.signals_doc, std::move(text), std::move(off), std::move(style), line < 2 ? 2 : line, 0, false);
}

bool Debugger::debug_signals_key(const SDL_KeyboardEvent& k) {
    State& u = *s_;
    const Front f = host_.front();
    if (!u.signals_doc || f.doc != u.signals_doc || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))) return false;
    if (k.key == SDLK_R) {
        debug_signals_read();
        return true;
    }
    const int which = k.key == SDLK_S ? 0 : k.key == SDLK_P ? 1 : k.key == SDLK_A ? 2 : -1;
    if (which < 0) return false;
    const u64 line = f.ed->buf.line_of(f.ed->cursor());
    const size_t first = u.signals_why.empty() ? 2 : 3;
    if (line < first || line - first >= u.signals.size()) return true;
    DebugSignal& s = u.signals[line - first];
    std::array<bool, 3> set{s.stop, s.print, s.pass};
    set[which] = !set[which];
    if (which == 0 && set[0]) set[1] = true;   // (stopping at it says it)
    if (which == 1 && !set[1]) set[0] = false;  // (nor stops silently)
    u.signals_set[s.name] = set;
    s.stop = set[0], s.print = set[1], s.pass = set[2];
    debug_signals_fill();
    if (u.dap) u.dap->request("evaluate", "{\"expression\":" + json::quoted((u.gdb ? "" : "`") + signal_command(s.name, set, u.gdb)) + ",\"context\":\"repl\"}", [this](const Dap::Message&) { debug_signals_read(); });
    return true;
}

// What was changed in the table, given to a session as it starts.
void Debugger::debug_signals_apply() {
    State& u = *s_;
    if (!u.dap || !u.compiled()) return;
    for (const std::string& name : u.quiet_signals)
        if (!u.signals_set.contains(name))
            u.dap->request("evaluate", "{\"expression\":" + json::quoted((u.gdb ? "" : "`") + signal_command(name, {false, false, true}, u.gdb)) + ",\"context\":\"repl\"}");
    for (const auto& [name, set] : u.signals_set)
        u.dap->request("evaluate", "{\"expression\":" + json::quoted((u.gdb ? "" : "`") + signal_command(name, set, u.gdb)) + ",\"context\":\"repl\"}");
}

// For the tests: the table as read ("SIGUSR1 stop print pass; ...").
std::string Debugger::debug_signals_dump() {
    State& u = *s_;
    if (!u.signals_why.empty()) return u.signals_why;
    std::string out;
    for (const DebugSignal& s : u.signals)
        if (s.name == "SIGINT" || s.name == "SIGUSR1" || s.name == "SIGSEGV" || s.name == "SIGALRM")
            out += (out.empty() ? "" : "; ") + s.name + (s.stop ? " stop" : " nostop") + (s.print ? " print" : " noprint") + (s.pass ? " pass" : " nopass");
    return out.empty() ? "none" : out;
}

// A breakpoint by a function's name, typed (the word at the cursor to start with).
void Debugger::debug_break_function() {
    std::string word;
    if (const Front d = host_.front(); !d.ed->path.empty()) {
        u64 lo = d.ed->cursor(), hi = lo;
        char c = 0;
        auto ok = [&](u64 at) { return at < d.ed->buf.size() && d.ed->buf.read(at, &c, 1) == 1 && (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == ':'); };
        while (lo > 0 && hi - lo < 200 && ok(lo - 1)) --lo;
        while (hi - lo < 200 && ok(hi)) ++hi;
        word = d.ed->buf.text(lo, hi - lo);
    }
    host_.ask(Host::kText, "Break at the function", word, [this](const std::string& typed) {
        State& v = *s_;
        const std::string name = trimmed(typed);
        if (name.empty() || std::ranges::find(v.functions, name) != v.functions.end()) return;
        v.functions.push_back(name);
        debug_send_functions();
        ++gen_;
        host_.redraw();
    });
}

// What goes in a line's first gutter cell: the line the program stopped
// on (an arrow), or a breakpoint (a dot); 0 for nothing.
u32 Debugger::debug_gutter(u64 doc, Editor& ed, u64 line) {
    if (!s_) return 0;
    State& u = *s_;
    if (u.disasm_doc && doc == u.disasm_doc) {  // the disassembly's: by address
        const u64 a = line < u.disasm_addrs.size() ? u.disasm_addrs[line] : 0;
        if (!a) return 0;
        if (u.state == State::kStopped && u.frame < u.frames.size() && u.frames[u.frame].ip == a)
            return (host_.looks().font->glyph(0x25B6) & (Font::kWide - 1)) | (kInkAccent << kCellInkShift);
        if (u.ibreaks.contains(a)) return (host_.looks().font->glyph(0x25CF) & (Font::kWide - 1)) | (kInkDiagnostic << kCellInkShift);
        return 0;
    }
    if (ed.path.empty()) return 0;
    if (u.breaks.empty() && u.state != State::kStopped) return 0;
    if (u.gutter_gen != gen_ || u.gutter_of != ed.path) {
        u.gutter_of = ed.path;
        u.gutter_full = full_path(ed.path);
        const auto it = u.breaks.find(u.gutter_full);
        u.gutter_breaks = it == u.breaks.end() ? nullptr : &it->second;
        u.gutter_gen = gen_;
        if (u.gutter_breaks)  // (its breakpoints follow its lines: a file opened again is followed again)
            u.follow(this, doc, ed);
    }
    if (u.state == State::kStopped && u.frame < u.frames.size() && u.frames[u.frame].line == line + 1 && u.frames[u.frame].path == u.gutter_full)
        return (host_.looks().font->glyph(0x25B6) & (Font::kWide - 1)) | (kInkAccent << kCellInkShift);
    if (u.gutter_breaks)
        if (const auto b = u.gutter_breaks->find(static_cast<u32>(line)); b != u.gutter_breaks->end())
            return (host_.looks().font->glyph(b->second.mark().cp) & (Font::kWide - 1)) | ((b->second.off ? kInkMuted : kInkDiagnostic) << kCellInkShift);
    return 0;
}

std::vector<u64> Debugger::debug_break_lines(u64 doc, const Editor& ed) {
    std::vector<u64> out;
    if (!s_) return out;
    const State& u = *s_;
    if (u.disasm_doc && doc == u.disasm_doc) {
        for (size_t l = 0; l < u.disasm_addrs.size(); ++l)
            if (u.disasm_addrs[l] && u.ibreaks.contains(u.disasm_addrs[l])) out.push_back(l);
        return out;
    }
    if (ed.path.empty()) return out;
    if (u.breaks.empty()) return out;  // (none anywhere: the path is not even looked up)
    if (const auto it = u.breaks.find(full_path(ed.path)); it != u.breaks.end())
        for (const auto& [line, b] : it->second) out.push_back(line);
    return out;
}

// ---------------------------------------------------------------- in the folder's session

namespace {

// A condition, a hit count, a message or an expression in a session's line:
// its tabs, line ends and backslashes written as \t, \n and \\.
std::string session_field(std::string_view s) {
    std::string out;
    for (const char c : s) out += c == '\t' ? "\\t" : c == '\n' ? "\\n" : c == '\\' ? "\\\\" : std::string(1, c);
    return out;
}

std::string session_unfield(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '\\' || i + 1 == s.size()) {
            out += s[i];
            continue;
        }
        const char c = s[++i];
        out += c == 't' ? '\t' : c == 'n' ? '\n' : c;
    }
    return out;
}

}  // namespace

// The breakpoints (where, and what each waits for), the functions' and the
// expressions watched, as lines of the folder's session (appsession.cpp):
//   break LINE (from 0) CONDITION HITS MESSAGE PATH (last: it may have tabs)
//   breakoff ...       (the same, of one disabled)
//   function NAME
//   watch EXPRESSION
//   exception FILTER ON (1 or 0) CONDITION   (an exception filter chosen in the Debug tab)
//   console LINE   (typed in the debug console, the oldest first)
std::string Debugger::debug_session_text() const {
    if (!s_) return {};
    const State& u = *s_;
    std::string out;
    for (const auto& [path, lines] : u.breaks) {
        if (path.find('\n') != std::string::npos) continue;
        for (const auto& [l, b] : lines)
            if (!b.temp) out += (b.off ? "breakoff\t" : "break\t") + std::to_string(l) + "\t" + session_field(b.cond) + "\t" + session_field(b.hits) + "\t" + session_field(b.log) + "\t" + path + "\n";
    }
    for (const std::string& f : u.functions) out += "function\t" + session_field(f) + "\n";
    for (const State::Watch& w : u.watches) out += "watch\t" + session_field(w.expr) + "\n";
    for (const auto& [key, f] : u.formats) out += "valfmt\t" + std::to_string(f) + "\t" + session_field(key) + "\n";
    for (const auto& [id, c] : u.exceptions) out += "exception\t" + session_field(id) + "\t" + (c.on ? "1" : "0") + "\t" + session_field(c.cond) + "\n";
    for (const std::string& line : u.con_history) out += "console\t" + session_field(line) + "\n";
    for (const std::string& name : u.periph_pinned) out += "periphpin\t" + session_field(name) + "\n";
    for (const State::LiveVar& l : u.live) out += "live\t" + session_field(l.expr) + "\n";
    return out;
}

std::vector<std::string> Debugger::debug_breaks_set() const {
    std::vector<std::string> out;
    if (!s_) return out;
    for (const auto& [path, lines] : s_->breaks)
        for (const auto& [l, b] : lines)
            if (!b.temp && !b.off && b.log.empty()) out.push_back(path + ":" + std::to_string(l + 1));
    out.insert(out.end(), s_->functions.begin(), s_->functions.end());
    return out;
}

// A folder's session come back: its breakpoints and watches take the place
// of those there were (a session under way is given them).
void Debugger::debug_session_take(const std::vector<std::string>& lines) {
    State& u = *s_;
    std::set<std::string> paths;
    for (const auto& [path, l] : u.breaks) paths.insert(path);
    u.breaks.clear();
    u.functions.clear();
    u.watches.clear();
    u.formats.clear();
    u.exceptions.clear();
    u.con_history.clear();
    u.periph_pinned.clear();
    u.live.clear();
    for (const std::string& line : lines) {
        std::vector<std::string_view> f;
        std::string_view rest = line;
        while (f.size() < 5) {  // (break's first five fields; the path is the rest)
            const size_t tab = rest.find('\t');
            if (tab == std::string_view::npos) break;
            f.push_back(rest.substr(0, tab));
            rest.remove_prefix(tab + 1);
        }
        if (f.empty()) continue;
        if ((f[0] == "break" || f[0] == "breakoff") && f.size() == 5 && !rest.empty()) {
            const std::string path(rest);
            State::Break& b = u.breaks[path][static_cast<u32>(std::max(0, std::atoi(std::string(f[1]).c_str())))];
            b = {};
            b.cond = session_unfield(f[2]), b.hits = session_unfield(f[3]), b.log = session_unfield(f[4]);
            b.off = f[0] == "breakoff";
            paths.insert(path);
        } else if (f[0] == "function" && f.size() == 1 && !rest.empty()) {
            u.functions.push_back(session_unfield(rest));
        } else if (f[0] == "valfmt" && f.size() == 2 && !rest.empty() && (f[1] == "1" || f[1] == "2")) {
            u.formats[session_unfield(rest)] = static_cast<u8>(f[1][0] - '0');
        } else if (f[0] == "watch" && f.size() == 1 && !rest.empty()) {
            u.watches.push_back({session_unfield(rest), {}, false, 0, 0, 0, false, {}});
        } else if (f[0] == "exception" && f.size() == 3 && !f[1].empty()) {
            u.exceptions[session_unfield(f[1])] = {session_unfield(rest), f[2] == "1"};
        } else if (f[0] == "console" && f.size() == 1 && !rest.empty()) {
            u.con_history.push_back(session_unfield(rest));
        } else if (f[0] == "periphpin" && f.size() == 1 && !rest.empty()) {
            u.periph_pinned.insert(session_unfield(rest));
        } else if (f[0] == "live" && f.size() == 1 && !rest.empty()) {
            u.live.push_back({});
            u.live.back().expr = session_unfield(rest);
        }
    }
    if (u.con_history.size() > State::kConHistory) u.con_history.erase(u.con_history.begin(), u.con_history.end() - State::kConHistory);
    u.con_hist = u.con_history.size();
    debug_send_exceptions();
    for (const std::string& path : paths) {
        if (!u.breaks.contains(path)) u.unfollow(host_, path);
        debug_send_breaks(path);
    }
    // (The files open whose breakpoints these are follow their lines from now.)
    host_.each_doc([&](u64 id, Editor& ed) {
        if (!ed.path.empty() && !u.breaks.empty() && u.breaks.contains(full_path(ed.path))) u.follow(this, id, ed);
    });
    debug_send_functions();
    debug_watch_eval();
    ++gen_;
    host_.redraw();
}

// A run configuration chosen: what it runs is what is debugged.
void Debugger::debug_take_once(const std::string& program, const std::string& args, const std::string& cwd, const std::vector<std::string>& env) {
    State& u = *s_;
    if (!u.chosen_before && u.state == State::kIdle) u.chosen_before = State::Chosen{u.from, u.program, u.args, u.cwd, u.env, u.conf};
    debug_take(program, args, cwd, env);
}

void Debugger::debug_take(const std::string& program, const std::string& args, const std::string& cwd, const std::vector<std::string>& env, const BuildTask::Debug& how, const std::string& from) {
    State& u = *s_;
    u.from = from;
    u.program = program;
    u.args = args;
    u.cwd = cwd;
    u.env = env;
    u.conf = how;
    ++gen_;
    host_.redraw();
}

void Debugger::debug_forget(const std::string& was, const std::string& now) {
    State& u = *s_;
    auto in = [](const std::string& p, const std::string& dir) { return !dir.empty() && (p == dir || p.starts_with(dir + "/")); };
    if ((in(u.program, was) || in(u.cwd, was)) && !in(u.program, now) && !in(u.cwd, now)) debug_take({}, {}, {}, {}, {}, {});
}

std::string Debugger::debug_target() const {
    const State& u = *s_;
    std::string out = std::string(path_base(u.program)) + (u.args.empty() ? "" : " " + u.args) + " in " + std::string(path_base(u.cwd));
    for (const std::string& e : u.env) out += " " + e;
    return out;
}

// ---------------------------------------------------------------- a session

// The debugger started (for a program at `near`: on its machine), the
// last session's state let go of, the Debug tab shown.
bool Debugger::debug_open(const std::string& near, const std::string& dir, bool python, const std::string& adapter) {
    State& u = *s_;
    std::string host, there;
    // (Attaching names no program: the machine is the folder's.)
    const bool remote = split_remote(near.empty() ? dir : near, &host, &there);
    if (remote && windows_system(remote_system(near.empty() ? dir : near))) {
        host_.notify("blit does not debug on a Windows machine: programs are built and run on " + machine_name(host) + ", and debugged in a WSL distribution there (Open a WSL distribution\xE2\x80\xA6)", 3);
        return false;
    }
    u.remote = remote ? remote_prefix(host) : std::string();
    u.image = near;
    u.dap = std::make_unique<Dap>();
    u.dap->set_deadline(pause_wait_ns());  // (a request not answered after that long, while stopped: debug_request_overdue)
    u.overdue_seq = 0;
    u.gdb = u.rr = u.core = false;
    u.gpu = nullptr;
    u.lane_jobs.clear(), u.lane_asking = false;
    u.recording = u.origin_landing = u.python_helpers = false;
    u.origins.clear(), u.origin_watch = 0;
    u.sweep = DebugSession::kSweepNone, u.hits.clear(), u.hits_at.clear();
    u.sources_asked.clear();
    u.locks.reset(), u.locks_why.clear(), u.lock_feed = {};
    if (u.others.empty()) u.logs.clear();
    u.adapter = python ? std::string() : adapter;
    u.catches.clear();
    u.going = false;
    u.frames.clear();
    u.threads.clear();
    u.vars.clear();
    u.output.clear();
    u.partial.clear(), u.cr = false;
    u.esc = {};
    u.error.clear();
    u.reason.clear();
    u.exception.clear();
    u.exception_lines.clear();
    u.exit_code = -1;
    u.draining = false, u.exit_said.clear();
    u.asking = 0;
    u.again = {};  // (what started it says how to start it again, and the rest of what F5 gives)
    u.can_restart = u.by_f5 = u.configured = u.terminal = u.on_its_way = u.pause_due = false;
    u.pause_tries = 0, u.pause_again_ns = 0;
    u.board = u.simulator = false;
    u.hold.reset();
    u.dump.reset();
    u.run_to.clear();
    u.elf.clear();
    u.fault_clear();
    u.over.clear();
    u.after.clear();
    u.term_doc = 0;
    u.tty.clear();
    // (On another machine the connection is waited for and the debugger started
    // there on the Dap's own thread: the tab says Starting… meanwhile, and what
    // is asked of it below is sent once it has started.)
    std::string err;
    // (the debugger has them, and the program it starts: the project's
    // environment, as its language servers have it, then the run's own)
    std::string exports = project_env_exports(project_env(dir, 0).vars);
    for (const std::string& e : u.env) exports += "export " + sh_word(e) + "; ";
    if (const std::string prog = near.empty() || !remote ? near : there; !prog.empty() && !python)
        exports += "BLIT_DEBUG_PROGRAM=" + sh_word(prog) + "; export BLIT_DEBUG_PROGRAM; ";  // (what it debugs: a GPU's gets its own gdb)
    if (!host_.debuginfod()) exports += "BLIT_DEBUGINFOD=0; export BLIT_DEBUGINFOD; ";
    // ("Stop at the first NaN", a Python program's: NumPy made to raise at an
    // invalid value, a division by zero or an overflow, by a sitecustomize
    // of blit's first on its path; the exception it raises is stopped at.)
    if (python && nan_traps_ && !remote) {
        const std::string fpe = cache_dir() + "/fpe";
        std::string why;
        if (fs_mkdirs(fpe, &why) &&
            fs_write(fpe + "/sitecustomize.py",
                     "# blit's \"Stop at the first NaN\": NumPy raises FloatingPointError where a NaN, an Inf or a division by zero is made.\n"
                     "try:\n    import numpy\n    numpy.seterr(invalid='raise', divide='raise', over='raise')\nexcept Exception:\n    pass\n",
                     &why))
            exports += "PYTHONPATH=" + sh_word(fpe) + "${PYTHONPATH:+:$PYTHONPATH}; export PYTHONPATH; ";
    }
    // (On another machine, chosen there: in the project's folder if that is
    // on the same machine, else in the program's.)
    std::string launch = formatter_probe() + native(adapter);  // (a Rust or a Go program's: its language's own formatters looked for first)
    if (!python && !adapter.empty() && adapter != "lldb-dap" && adapter != "gdb") {  // a command line of the run configuration's
        const std::string first = adapter.substr(0, adapter.find(' '));
        launch = (base_name(first).find("gdb") != std::string::npos ? formatter_probe() + "echo 'blit-debugger: gdb' >&2; " : "") + adapter;  // (arm-none-eabi-gdb, gdb-multiarch: a gdb)
    }
    u.python.clear(), u.cell.clear();
    u.script = nullptr;  // (what opens a language's own says which, after)
    if (python) launch = host_.py_adapter(near.empty() ? dir : parent_of(near), &u.python);  // (the project's Python, with debugpy)
    if (u.serve) {
        const auto serve = std::exchange(u.serve, {});
        std::exchange(u.served, {})(u.dap->start_local(serve, wake));
        u.script = &blits_lua();
    } else if (!u.dap->start({"/bin/sh", "-c", exports + launch}, dir, wake, &err, remote ? std::vector<std::string>{} : host_.tokens(launch))) {
        u.error = err;
        u.dap.reset();
        ++gen_;
        host_.redraw();
        return false;
    }
    u.state = State::kStarting;
    if (!host_.panel_px()) host_.panel_toggle();
    host_.panel_show_debug();
    host_.panel_focus(false);
    return true;
}

// A pytest test debugged (`id` as pytest names it, from the project's folder
// `root`): debugpy runs pytest on it there, with the project's Python,
// stopping at the first failure; once debugpy is there for that Python.
// python.pytest_args go after blit's own words, as in the Tests tab's runs.
void Debugger::debug_pytest(const std::string& root, const std::string& id, const std::vector<std::string>& more, const std::vector<std::string>& env) {
    if (!host_.py_debug_ready(root, [this, root, id, more, env] { debug_pytest(root, id, more, env); })) return;
    State& u = *s_;
    if (u.state != State::kIdle) debug_park();  // (beside the session under way)
    if (!debug_open({}, root, true)) return;
    u.name = id.substr(id.rfind("::") == std::string::npos ? 0 : id.rfind("::") + 2);
    // (The program's Python said too, but for uv's, which is whatever `uv run` runs: the adapter's.)
    const std::string python_exe = host_.python_exe(root);
    const bool exe = !python_exe.empty();
    std::string args = json::quoted(id) + ",\"-x\",\"-q\"";
    for (const std::string& a : more) args += "," + json::quoted(a);
    for (const std::string& a : host_.pytest_args()) args += "," + json::quoted(a);
    std::string vars;
    for (const std::string& e : env)
        if (const size_t eq = e.find('='); eq != std::string::npos) vars += (vars.empty() ? "" : ",") + json::quoted(e.substr(0, eq)) + ":" + json::quoted(e.substr(eq + 1));
    debug_begin("launch", "{\"module\":\"pytest\",\"args\":[" + args + "],\"cwd\":" + json::quoted(u.there(root)) +
                              (exe ? ",\"python\":" + json::quoted(python_exe) : std::string()) +
                              (vars.empty() ? std::string() : ",\"env\":{" + vars + "}") +
                              ",\"type\":\"python\",\"request\":\"launch\",\"console\":\"internalConsole\",\"justMyCode\":true}");
}

// Attaching to a process of the user's: the list of them, narrowed by name.
// (Listed on a worker: ps through a login shell, on the folder's machine.)
void Debugger::debug_attach_pick() {
    host_.background([this, dir = host_.default_workdir()](std::stop_token) -> std::function<void()> {
        std::vector<std::pair<std::string, i64>> procs;
        const bool ok = user_processes(dir, &procs);
        return [this, ok, procs = std::move(procs)] {
            if (!ok) return host_.notify("Cannot list the processes");
            std::vector<std::string> items;
            for (const auto& [text, pid] : procs) items.push_back(text);
            host_.choose_item("Attach to", std::move(items), [this, procs](int i) {
                if (i >= 0 && static_cast<size_t>(i) < procs.size()) debug_attach(procs[static_cast<size_t>(i)].second);
            });
        };
    });
}

void Debugger::debug_attach(i64 pid, const std::string& program, const std::string& name) {
    State& u = *s_;
    if (u.state != State::kIdle) debug_park();  // (beside the session under way)
    // (Its program, where known: HIP's is debugged with rocgdb, its GPU's waves too.)
    if (!debug_open(program, program.empty() ? host_.default_workdir() : parent_of(program), false)) return;
    u.again = [this, pid, program, name] { debug_attach(pid, program, name); };
    u.name = !name.empty() ? name : "process " + std::to_string(pid);
    debug_begin("attach", "{\"pid\":" + std::to_string(pid) + (program.empty() ? std::string() : ",\"program\":" + json::quoted(u.there(program))) + "}");
}

bool Debugger::debug_attached_to(i64 pid) const {
    const State& u = *s_;
    if (u.dap && u.pid == pid) return true;
    return std::ranges::any_of(u.others, [pid](const DebugSession& o) { return o.dap && o.pid == pid; });
}

void Debugger::debug_quiet_signals(const std::vector<std::string>& names) {
    State& u = *s_;
    u.quiet_signals = names;
    if (u.dap && u.state != State::kStarting) debug_signals_apply();  // (else as it starts)
}

// "Debug each MPI rank": the processes on the run's machine that an MPI
// launcher started (their environment names their rank: Open MPI's,
// PMIx's, MPICH's PMI, Slurm's srun), the launchers and shells among them
// left out, of the program most of them run (the Run button's, if it is
// among them); a session attached to each, named for its rank, beside any
// under way. (Linux's /proc; on another machine, there.)
void Debugger::debug_ranks() {
    const std::string root = !host_.build_root().empty() ? host_.build_root() : host_.default_workdir();
    static constexpr const char* kList =
        "for d in /proc/[0-9]*; do [ -O \"$d\" ] || continue; "
        "r=$(tr '\\0' '\\n' < \"$d/environ\" 2>/dev/null | sed -n 's/^\\(OMPI_COMM_WORLD_RANK\\|PMIX_RANK\\|PMI_RANK\\|SLURM_PROCID\\)=//p' | head -n 1); "
        "[ -n \"$r\" ] || continue; e=$(readlink \"$d/exe\" 2>/dev/null) || continue; echo \"${d#/proc/} $r $e\"; done";
    debug_shell(root, kList, 10000, [this, root](bool ok, const std::string& out) { debug_ranks_found(root, ok, out); });
}

void Debugger::debug_ranks_found(const std::string& root, bool ok, const std::string& out) {
    if (!ok) return host_.notify("Cannot list the processes (MPI ranks are looked for in Linux's /proc)");
    struct Rank {
        i64 pid = 0, rank = 0;
        std::string exe;
    };
    static constexpr std::string_view kLaunchers[] = {"sh", "bash", "zsh", "dash", "fish", "mpirun", "mpiexec", "mpiexec.hydra", "orterun", "orted", "prterun", "prted", "srun", "hydra_pmi_proxy", "slurmstepd", "env", "timeout"};
    std::vector<Rank> ranks;
    for (size_t at = 0; at < out.size();) {
        size_t nl = out.find('\n', at);
        if (nl == std::string::npos) nl = out.size();
        const std::string line = out.substr(at, nl - at);
        at = nl + 1;
        const size_t a = line.find(' '), b = a == std::string::npos ? a : line.find(' ', a + 1);
        if (b == std::string::npos) continue;
        Rank r{std::atoll(line.c_str()), std::atoll(line.c_str() + a + 1), line.substr(b + 1)};
        const std::string leaf = r.exe.substr(r.exe.find_last_of('/') + 1);
        if (r.pid <= 0 || std::ranges::find(kLaunchers, std::string_view(leaf)) != std::end(kLaunchers)) continue;
        ranks.push_back(std::move(r));
    }
    // (The program most run, the Run button's first.)
    std::string want;
    if (const BuildTask* c = host_.run_config(); c && !c->program.empty()) {
        std::string h, there;
        const std::string p = split_remote(c->program, &h, &there) ? there : c->program;
        const std::string leaf = p.substr(p.find_last_of('/') + 1);
        for (const Rank& r : ranks)
            if (r.exe.substr(r.exe.find_last_of('/') + 1) == leaf) want = r.exe;
    }
    if (want.empty()) {
        std::map<std::string, size_t> count;
        size_t most = 0;
        for (const Rank& r : ranks)
            if (++count[r.exe] > most) most = count[r.exe], want = r.exe;
    }
    std::erase_if(ranks, [&](const Rank& r) { return r.exe != want; });
    if (ranks.empty()) return host_.notify("No MPI ranks running (no process with OMPI_COMM_WORLD_RANK, PMIX_RANK, PMI_RANK or SLURM_PROCID)");
    std::ranges::sort(ranks, {}, &Rank::rank);
    std::string host, there;
    const std::string prefix = split_remote(root, &host, &there) ? remote_prefix(host) : std::string();
    for (const Rank& r : ranks) debug_attach(r.pid, prefix + r.exe, "rank " + std::to_string(r.rank));
    host_.notify("Attached to " + std::to_string(ranks.size()) + (ranks.size() == 1 ? " rank of " : " ranks of ") + want.substr(want.find_last_of('/') + 1));
}

std::vector<RankValue> Debugger::debug_ask_ranks(const std::string& expr, const std::function<void(size_t, RankValue)>& got) {
    State& u = *s_;
    std::vector<RankValue> out;
    std::vector<size_t> session;  // (0: the one in front, then the others)
    const auto listed = [&](const DebugSession& s, size_t i) {
        if (!s.dap) return;
        RankValue v;
        v.rank = rank_of_session(s.name), v.name = s.name.empty() ? "the program" : s.name;
        const auto at = std::ranges::upper_bound(out, v.rank, {}, &RankValue::rank);
        session.insert(session.begin() + (at - out.begin()), i);
        out.insert(at, std::move(v));
    };
    listed(u, 0);
    for (size_t i = 0; i < u.others.size(); ++i) listed(u.others[i], i + 1);
    if (std::ranges::any_of(out, [](const RankValue& v) { return v.rank >= 0; })) {
        const auto none = static_cast<std::ptrdiff_t>(std::ranges::count_if(out, [](const RankValue& v) { return v.rank < 0; }));  // (they are first)
        out.erase(out.begin(), out.begin() + none), session.erase(session.begin(), session.begin() + none);
    }
    const std::string in = u.state == State::kStopped && u.frame < u.frames.size() ? u.frames[u.frame].name : std::string();
    const auto ask = [&](size_t i) {
        State& v = *s_;
        const auto at = std::ranges::find(session, i);
        if (at == session.end()) return;
        const size_t place = static_cast<size_t>(at - session.begin());
        RankValue& r = out[place];
        if (v.state != State::kStopped) return r.asked = false, r.why = v.state == State::kRunning ? "running, not paused" : "starting", void();
        if (v.frames.empty()) return;  // (its stack is being read: another key then)
        const auto same = std::ranges::find(v.frames, in, &DebugSession::Frame::name);
        const u32 was = v.frame;
        if (!in.empty() && same != v.frames.end()) v.frame = static_cast<u32>(same - v.frames.begin());
        const DebugSession::Frame& f = v.frames[std::min<size_t>(v.frame, v.frames.size() - 1)];
        r.function = f.name, r.path = f.path, r.line = f.line;
        debug_value_tree(expr, [got, place, answer = r](std::shared_ptr<ValueNode> value, const std::string& why) mutable {
            answer.asked = false, answer.value = std::move(value), answer.why = why;
            got(place, answer);
        });
        v.frame = was;
    };
    ask(0);
    size_t i = 0;
    debug_each_other([&] { ask(++i); });
    return out;
}

std::string Debugger::debug_ranks_key() const {
    const State& u = *s_;
    std::string key = u.state == State::kStopped && u.frame < u.frames.size() ? u.frames[u.frame].name : std::string();
    std::vector<std::string> each;  // (in any order: another brought to the front changes none)
    const auto add = [&](const DebugSession& s) {
        if (s.dap) each.push_back(s.name + " " + std::to_string(s.state) + " " + std::to_string(s.stops) + (s.frames.empty() ? "" : " read"));
    };
    add(u);
    for (const DebugSession& s : u.others) add(s);
    std::ranges::sort(each);
    for (const std::string& s : each) key += "\n" + s;
    return key;
}

void Debugger::debug_ranks_all(const std::string& what) {
    debug_command(what);
    debug_each_other([&] { debug_command(what); });
}

// A core file: the program it is of, then the core, each chosen.
namespace {

// The program a core file is of, as the core itself says (this machine's
// ELF cores): of the files it had mapped (its NT_FILE note), the one whose
// name its NT_PRPSINFO names (pr_fname, the first 15 characters), else the
// first. "" where it cannot be read.
std::string core_program(const std::string& core) {
    if (core.empty() || is_remote(core)) return {};
    const int fd = ::open(core.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return {};
    auto at = [&](u64 off, void* into, u64 n) { return ::pread(fd, into, n, static_cast<off_t>(off)) == static_cast<ssize_t>(n); };
    auto u16_at = [](const u8* p) { return static_cast<u32>(p[0] | p[1] << 8); };
    auto u32_at = [](const u8* p) { return static_cast<u32>(p[0]) | static_cast<u32>(p[1]) << 8 | static_cast<u32>(p[2]) << 16 | static_cast<u32>(p[3]) << 24; };
    auto u64_at = [&](const u8* p) { return static_cast<u64>(u32_at(p)) | static_cast<u64>(u32_at(p + 4)) << 32; };
    std::string fname;
    std::vector<std::string> files;
    u8 h[64];
    if (at(0, h, 64) && std::memcmp(h, "\x7f" "ELF\x02\x01", 6) == 0 && u16_at(&h[16]) == 4) {  // (64-bit, little-endian, ET_CORE)
        const u64 phoff = u64_at(&h[32]);
        const u32 phentsize = u16_at(&h[54]), phnum = u16_at(&h[56]);
        std::vector<u8> ph(static_cast<size_t>(phentsize) * phnum);
        if (phentsize >= 56 && phnum && at(phoff, ph.data(), ph.size()))
            for (u32 i = 0; i < phnum; ++i) {
                const u8* p = &ph[static_cast<size_t>(i) * phentsize];
                if (u32_at(p) != 4) continue;  // PT_NOTE
                const u64 off = u64_at(p + 8), size = u64_at(p + 32);
                if (size > (16u << 20)) continue;
                std::vector<u8> notes(size);
                if (!at(off, notes.data(), size)) continue;
                for (u64 k = 0; k + 12 <= size;) {
                    const u32 namesz = u32_at(&notes[k]), descsz = u32_at(&notes[k + 4]), type = u32_at(&notes[k + 8]);
                    const u64 desc = k + 12 + ((namesz + 3) & ~3u);
                    if (desc + descsz > size) break;
                    const u8* d = &notes[desc];
                    if (type == 3 && descsz >= 56) {  // NT_PRPSINFO: pr_fname after 40 bytes
                        const char* n = reinterpret_cast<const char*>(d + 40);
                        fname.assign(n, ::strnlen(n, 16));
                    } else if (type == 0x46494c45 && descsz >= 16) {  // NT_FILE: count, page size, count (start, end, offset), then the names
                        const u64 count = u64_at(d);
                        u64 name = 16 + count * 24;
                        for (u64 c = 0; c < count && name < descsz; ++c) {
                            const char* n = reinterpret_cast<const char*>(d + name);
                            const size_t len = ::strnlen(n, descsz - name);
                            files.emplace_back(n, len);
                            name += len + 1;
                        }
                    }
                    k = desc + ((descsz + 3) & ~3u);
                }
            }
    }
    ::close(fd);
    for (const std::string& f : files)
        if (!fname.empty() && base_name(f).starts_with(fname)) return f;
    return files.empty() ? std::string() : files.front();
}

}  // namespace

// "Debug a core file…": the machine's recent cores first, as systemd keeps
// them (coredumpctl, here or on the folder's machine, read on a worker),
// the newest first, each of the program it says; else any file, the core
// first, its program then as the core says (asked, to confirm).
namespace {

// Whether a file is not a core of the system's (an ELF, a Mach-O), so
// that it is read as a dump a board's firmware made (dumpimage.hpp).
bool board_dump(const std::string& file) {
    std::string head, why;
    if (is_remote(file)) return fs_read_range(file, 0, 4, 4, &head, &why, {}) && !head.starts_with("\x7f" "ELF");
    std::ifstream f(file, std::ios::binary);
    char b[4] = {};
    if (!f.read(b, 4)) return false;
    const std::string_view h(b, 4);
    return h != "\x7f" "ELF" && h != "\xCF\xFA\xED\xFE" && h != "\xCE\xFA\xED\xFE";
}

}  // namespace

// Whether a core is a board's dump, said to `then`: at once for one here;
// on another machine, once a worker has read its start.
void Debugger::debug_core_look(const std::string& file, std::function<void(bool dump)> then) {
    if (!is_remote(file)) return then(board_dump(file));
    host_.job([file, then = std::move(then)](std::stop_token) -> std::function<void()> { return [then, dump = board_dump(file)] { then(dump); }; });
}
void Debugger::debug_core_pick() {
    const std::string dir = host_.default_workdir();
    host_.job([this, dir](std::stop_token) -> std::function<void()> {
        std::string out;
        const bool ok = fs_run(dir, "coredumpctl list --json=short --no-pager -r 2>/dev/null", &out, 10000);
        return [this, dir, ok, out = std::move(out)] {
            struct Core {
                std::string exe, label;
                i64 pid = 0;
            };
            std::vector<Core> cores;
            json::Doc doc;
            if (ok && doc.parse(std::string(out)))
                for (const json::Value c : doc.root()) {
                    if (c["corefile"].str() != "present" || c["exe"].str().empty() || cores.size() >= 30) continue;
                    const i64 pid = c["pid"].integer();
                    char when[32] = "";
                    const std::time_t t = static_cast<std::time_t>(c["time"].integer() / 1'000'000);
                    std::tm tm{};
                    if (t > 0 && ::localtime_r(&t, &tm)) std::strftime(when, sizeof when, "%b %e %H:%M", &tm);
                    const std::string exe(c["exe"].str());
                    cores.push_back({exe, base_name(exe) + "  (pid " + std::to_string(pid) + (c["sig"].integer() ? ", signal " + std::to_string(c["sig"].integer()) : std::string()) +
                                              (*when ? std::string(", ") + when : std::string()) + ")  " + exe,
                                     pid});
                }
            auto any_file = [this] {
                State& u = *s_;
                const std::string root = host_.folder();
                const std::string start = u.program.empty() ? (!root.empty() ? root : host_.default_workdir()) + "/" : parent_of(u.program) + "/";
                host_.ask(Host::kFile, "Core file", start, [this](const std::string& core) {
                    debug_core_look(full_path(core), [this, core](bool dump) {
                        if (dump) return debug_dump({}, full_path(core));
                        const std::string said = core_program(full_path(core));
                        const std::string guess = !said.empty() ? said : !s_->program.empty() ? s_->program : parent_of(full_path(core)) + "/";
                        host_.ask(Host::kFile, said.empty() ? "Program the core is of" : "Program the core is of (as the core says)", guess, [this, core](const std::string& program) { debug_core(program, core); });
                    });
                });
            };
            if (cores.empty()) return any_file();
            std::vector<std::string> items;
            for (const Core& c : cores) items.push_back(c.label);
            items.push_back("Another core file\xE2\x80\xA6");
            host_.choose_item("Debug a core file (recent cores, newest first)", items, [this, dir, cores, any_file](int i) {
                if (i < 0) return;
                if (static_cast<size_t>(i) >= cores.size()) return any_file();
                const Core& c = cores[static_cast<size_t>(i)];
                debug_core_kept(dir, c.exe, c.pid);
            });
        };
    });
}

// The core systemd keeps of a process that crashed (on `dir`'s machine,
// `exe` its program's path there) debugged: it is kept compressed, in the
// journal, so it is written out first to a file the debugger reads, which
// goes with the session (WrittenCore).
void Debugger::debug_core_kept(const std::string& dir, const std::string& exe, i64 pid) {
    const std::string writing = "Writing out the core of " + base_name(exe) + "\xE2\x80\xA6";
    host_.notify(writing);
    host_.job([this, dir, exe, pid, writing](std::stop_token stop) -> std::function<void()> {
        std::string host, there, said;
        const std::string prefix = split_remote(dir, &host, &there) ? remote_prefix(host) : std::string();
        fs_run(dir, core_write_command(pid, prefix.empty() ? cache_dir() + "/cores" : std::string()), &said, 120'000, stop);
        const std::string file = core_written(said);
        std::shared_ptr<const WrittenCore> core;
        if (!file.empty()) core = std::make_shared<const WrittenCore>(prefix + file);
        return [this, exe, prefix, core, writing] {
            host_.unnotify_starting(writing);
            if (!core) return host_.notify("coredumpctl could not write out the core of " + base_name(exe) + " (it may need your group to read the journal's cores)", 2);
            debug_core_open(prefix + exe, core->path, core);
        };
    });
}

// A dump a board's firmware made of itself (dumpimage.hpp: Zephyr's, as
// bytes or in a log): its ELF found (the one named, else the first of the
// project's it can be of, else asked for), both copied here from another
// machine, and gdb started with blit serving the dump to it as a board
// that has stopped there.
void Debugger::debug_dump(const std::string& program, const std::string& file) {
    host_.notify("Reading " + base_name(file) + "\xE2\x80\xA6");
    host_.job([this, program, file, elfs = host_.dump_elfs()](std::stop_token stop) -> std::function<void()> {
        constexpr u64 kMost = 1ull << 30;
        std::string bytes, why;
        auto said = [this, file](const std::string& w) -> std::function<void()> {
            return [this, file, w] {
                host_.unnotify_starting("Reading " + base_name(file));
                host_.notify(base_name(file) + ": " + w, 2);
            };
        };
        if (!fs_read_whole(file, &bytes, &why, kMost, stop)) return said(why);
        if (!dump_format_of(bytes)) {
            if (!program.empty())  // (of the program named: a core of a kind the debugger may know)
                return [this, program, file] {
                    host_.unnotify_starting("Reading " + base_name(file));
                    debug_core_open(program, file);
                };
            std::string kinds;
            for (const DumpFormat& f : dump_formats()) kinds += (kinds.empty() ? "" : ", ") + std::string(f.name);
            return said("no core dump blit knows (an ELF core, or one of: " + kinds + ")");
        }
        // Each tried, from the copy here of one on another machine.
        const std::string folder = cache_dir() + "/dumps";
        std::string mismatch;
        auto open = [&](const std::string& elf, std::string* here) -> std::shared_ptr<const DumpImage> {
            *here = elf;
            if (is_remote(elf)) {
                std::string image, err;
                *here = folder + "/" + std::to_string(std::hash<std::string>{}(elf)) + ".elf";
                if (!fs_read_whole(elf, &image, &why, kMost, stop) || !fs_mkdirs(folder, &why) || !fs_write(*here, image, &why)) return nullptr;
            }
            const std::shared_ptr<const Elf> e = Elf::read_file(*here, &why);
            if (!e) return nullptr;
            std::shared_ptr<const DumpImage> d = dump_read(bytes, e.get(), &why);
            if (d && !(why = dump_mismatch(*d, *e)).empty()) return mismatch = why, nullptr;
            return d;
        };
        std::string local = file;
        if (is_remote(file)) {
            local = folder + "/" + std::to_string(std::hash<std::string>{}(file)) + ".dump";
            if (!fs_mkdirs(folder, &why) || !fs_write(local, bytes, &why)) return said(why);
        }
        std::string here;
        if (!program.empty()) {
            std::shared_ptr<const DumpImage> d = open(program, &here);
            if (!d) return said(base_name(program) + ": " + why);
            return [this, program, here, file, local, d] { debug_dump_open(program, here, file, local, d); };
        }
        if (!dump_read(bytes, nullptr, &why)) return said(why);  // (nothing in it, or cut short before its registers)
        for (const std::string& e : elfs())
            if (std::shared_ptr<const DumpImage> d = open(e, &here)) return [this, e, here, file, local, d] { debug_dump_open(e, here, file, local, d); };
        return [this, file, mismatch] {
            host_.unnotify_starting("Reading " + base_name(file));
            if (!mismatch.empty()) host_.notify("No ELF of the project's made this dump: " + mismatch, 1);
            const std::string root = host_.folder();
            host_.ask(Host::kFile, "The ELF the dump is of", (root.empty() ? host_.default_workdir() : root) + "/", [this, file](const std::string& p) { debug_dump(full_path(p), file); });
        };
    });
}
void Debugger::debug_dump_open(const std::string& program, const std::string& elf, const std::string& file, const std::string& here, std::shared_ptr<const DumpImage> dump) {
    host_.unnotify_starting("Reading " + base_name(file));
    State& u = *s_;
    Board board;  // (for its gdb: the project's own, for a program of the project's here)
    BuildTask task;
    if (const BuildTask* c = host_.board_config(); c && !is_remote(program)) task = *c, board = c->board;
    if (board.chip.empty()) board.chip = dump->chip;
    const BoardDebug plan = dump_debug(board, elf, "exec " + sh_word(program_path()) + " --dump-server " + sh_word(here) + " " + sh_word(elf));
    if (!plan.why.empty()) return host_.notify(plan.why, 2);
    if (u.state != State::kIdle) debug_park();
    u.board_gone.clear();
    if (!debug_open(elf, parent_of(elf), false, plan.adapter)) return;
    std::string host, there;
    if (split_remote(program, &host, &there)) u.remote = remote_prefix(host);  // (its sources are there)
    task.board = board;
    u.program = program;
    u.name = "dump " + base_name(file);
    u.core = u.board = u.simulator = true;
    u.hold = std::make_shared<BoardHold>(BoardHold{.key = u.next_hold++, .task = task, .elf = elf, .attach = true, .go_on = false, .again = false, .device = {}});
    u.board_chip = board.chip;
    u.svd_path.clear(), u.svd.reset(), u.svd_why.clear(), u.periph_values.clear(), u.periph_before.clear();
    u.elf = elf;
    u.dump = std::move(dump);
    u.again = [this, program, file] { debug_dump(program, file); };
    u.after = plan.after;
    if (u.dump->cut) host_.notify("The dump is cut short: what it does not hold is said to be missing", 1);
    debug_begin("attach", plan.arguments);
}
void Debugger::debug_core(const std::string& program, const std::string& core) {
    debug_core_look(full_path(core), [this, program, core](bool dump) {
        if (dump) debug_dump(program.empty() ? program : full_path(program), full_path(core));
        else debug_core_open(program, core);
    });
}
// (written: one blit had written out, let go of with the session.)
void Debugger::debug_core_open(const std::string& program, const std::string& core, std::shared_ptr<const WrittenCore> written) {
    State& u = *s_;
    if (u.state != State::kIdle) debug_park();
    u.program = full_path(program);
    if (!debug_open(u.program, parent_of(u.program), false)) return;
    u.again = [this, program, core, written = std::move(written)] {
        if (written) debug_core_open(program, core, written);
        else debug_core(program, core);
    };
    u.core = true;
    u.name = "core of " + base_name(u.program);
    // (lldb-dap reads coreFile; gdb, core.)
    debug_begin("attach", "{\"program\":" + json::quoted(u.there(u.program)) + ",\"coreFile\":" + json::quoted(u.there(full_path(core))) + ",\"core\":" + json::quoted(u.there(full_path(core))) + "}");
}

void Debugger::debug_bundle(const std::string& folder, const std::string& name) {
    State& u = *s_;
    if (u.state != State::kIdle) debug_park();
    // (Started in blit's cache: nothing in the bundle's own folder is read as
    // a project's would be, its environment's files say.)
    if (!debug_open({}, cache_dir(), false, sh_word(program_path()) + " --bundle-dap " + sh_word(folder))) return;
    u.again = [this, folder, name] { debug_bundle(folder, name); };
    u.core = true;
    u.name = "bundle of " + name;
    debug_begin("attach", "{\"coreFile\":" + json::quoted(folder) + "}");
}

Debugger::StopNow Debugger::debug_stop_now() const {
    const State& u = *s_;
    StopNow s;
    s.name = u.name.empty() ? base_name(u.program) : u.name, s.debugger = u.used, s.program = u.board && !u.elf.empty() ? u.elf : u.program;
    s.reason = u.reason, s.exception = u.exception, s.details = u.exception_lines, s.thread = u.stopped_thread ? u.stopped_thread : u.thread;
    if (u.fault) {
        s.exception = u.fault->title, s.details.clear();
        for (const FaultReport::Line& l : u.fault->lines) s.details.push_back(l.text);
    }
    s.bundle = u.adapter.find(" --bundle-dap ") != std::string::npos;
    return s;
}

void Debugger::debug_request(const std::string& command, const std::string& args, std::function<void(bool, const json::Value&)> then) {
    State& u = *s_;
    if (!u.dap) return then(false, json::Value());
    u.dap->request(command, args, [then = std::move(then)](const Dap::Message& m) { then(m.success, m.body()); });
}

// "Show what this process is doing": a Python process (on the folder's
// machine) chosen, and py-spy's dump of it (`py-spy dump --json --locals`)
// shown as a stop is: its threads, each one's stack, each frame's locals.
// Nothing is attached; the process goes on. Dump again for another look.
void Debugger::debug_pyspy_pick() {
    debug_shell(host_.default_workdir(), "ps -x -o pid= -o args=", 5000, [this](bool ok, const std::string& out) {
        if (!ok) return host_.notify("Cannot list the processes");
        debug_pyspy_listed(out);
    });
}

void Debugger::debug_pyspy_listed(const std::string& out) {
    std::vector<std::pair<std::string, i64>> procs;
    const i64 self = static_cast<i64>(::getpid());
    for (size_t at = 0; at < out.size();) {
        size_t end = out.find('\n', at);
        if (end == std::string::npos) end = out.size();
        const std::string line = out.substr(at, end - at);
        at = end + 1;
        const size_t a = line.find_first_not_of(' ');
        if (a == std::string::npos) continue;
        const size_t sp = line.find(' ', a);
        if (sp == std::string::npos) continue;
        const i64 pid = std::atoll(line.c_str() + a);
        const std::string args = line.substr(line.find_first_not_of(' ', sp));
        if (pid <= 0 || pid == self || args.find("python") == std::string::npos || args.find("py-spy") != std::string::npos) continue;  // (Python's: its program's name is python's, or its script's after it)
        procs.emplace_back(std::to_string(pid) + "  " + args, pid);
    }
    if (procs.empty()) return host_.notify("No Python process is running here", 1);
    std::vector<std::string> items;
    for (const auto& [text, pid] : procs) items.push_back(text);
    host_.choose_item("Show what this process is doing", std::move(items), [this, procs](int i) {
        if (i >= 0 && static_cast<size_t>(i) < procs.size()) debug_pyspy(procs[static_cast<size_t>(i)].second);
    });
}

// (py-spy run on a worker: it takes a second or more, up to 30.)
void Debugger::debug_pyspy(i64 pid) {
    const std::string dir = host_.default_workdir();
    const std::string cmd = sh_path_with_installs() + "py-spy dump --json --locals --pid " + std::to_string(pid) + " 2>&1";
    debug_shell(dir, cmd, 30000, [this, pid, dir](bool ran, const std::string& out) { debug_pyspy_dumped(pid, dir, ran, out); });
}

void Debugger::debug_pyspy_dumped(i64 pid, const std::string& dir, bool ran, const std::string& out) {
    State& u = *s_;
    json::Doc doc;
    const size_t open = out.find('[');
    if (!ran || open == std::string::npos || !doc.parse(out.substr(open)) || doc.root().type() != json::Type::Array) {
        // (What py-spy said, its last line: not installed, not allowed to read the process, no Python in it.)
        std::string why = out;
        while (!why.empty() && (why.back() == '\n' || why.back() == ' ')) why.pop_back();
        why = why.substr(why.rfind('\n') == std::string::npos ? 0 : why.rfind('\n') + 1);
        if (why.find("not found") != std::string::npos && why.find("py-spy") != std::string::npos) {
            std::string ph, pt;
            why = not_installed("py-spy", split_remote(dir, &ph, &pt) ? ph : std::string());
        }
        return host_.notify("py-spy dump of " + std::to_string(pid) + ": " + (why.empty() ? std::string("it said nothing") : why), 2);
    }
    if (u.state != State::kIdle && !(u.snapshot() && u.pid == pid)) debug_park();  // (beside the session under way; a dump of the same process, in its place)
    std::string host, there;
    u.remote = split_remote(dir, &host, &there) ? remote_prefix(host) : std::string();
    u.dap.reset();
    u.how = "pyspy";
    u.pid = pid;
    u.name = "py-spy: process " + std::to_string(pid);
    u.again = [this, pid] { debug_pyspy(pid); };
    u.state = State::kStopped;
    u.threads.clear(), u.frames.clear(), u.vars.clear(), u.snap_frames.clear(), u.snap_locals.clear();
    u.error.clear(), u.exception.clear(), u.exception_lines.clear();
    u.exit_code = -1;
    u.reason = "py-spy dump";
    u.stopped_thread = 0;
    i64 n = 0;
    for (const json::Value t : doc.root()) {
        State::Thread th;
        th.id = ++n;
        const std::string name(t["thread_name"].str());
        th.name = (name.empty() ? "Thread " + std::to_string(t["os_thread_id"].integer() ? t["os_thread_id"].integer() : n) : name) +
                  (t["owns_gil"].boolean() ? " (has the GIL)" : t["active"].boolean() ? " (running)" : " (idle)");
        std::vector<State::Frame> frames;
        std::vector<std::vector<std::pair<std::string, std::string>>> locals;
        for (const json::Value f : t["frames"]) {
            const std::string_view file = f["filename"].str();
            const bool real = !file.empty() && file.front() == '/';  // ("<string>", "<frozen ...>": no file)
            frames.push_back({0, std::string(f["name"].str()), real ? u.here(file) : std::string(), static_cast<u32>(std::max<i64>(0, f["line"].integer())), 0, {}});
            auto& mine = locals.emplace_back();
            for (const json::Value l : f["locals"]) mine.emplace_back(std::string(l["name"].str()), l["repr"].exists() && l["repr"].type() != json::Type::Null ? std::string(l["repr"].str()) : std::string("?"));
        }
        if (!u.stopped_thread && (t["owns_gil"].boolean() || t["active"].boolean())) u.stopped_thread = th.id;
        u.threads.push_back(std::move(th));
        u.snap_frames.push_back(std::move(frames));
        u.snap_locals.push_back(std::move(locals));
    }
    if (u.threads.empty()) return host_.notify("py-spy dump of " + std::to_string(pid) + ": no threads", 1);
    if (!u.stopped_thread) u.stopped_thread = u.threads.front().id;
    if (!host_.panel_px()) host_.panel_toggle();
    host_.panel_show_debug();
    host_.panel_focus(false);
    // (The main thread's stack first, as py-spy lists it; else the one that is running.)
    debug_thread(0);
}

// ---------------------------------------------------------------- Python's own

// A Python program started with `debugpy --listen host:port` (here, or on
// the folder's machine): debugpy's adapter connects to it. Its paths are
// taken to be the folder's, unless the run configuration's debug arguments
// map them ("pathMappings": its "localRoot" here, "remoteRoot" there).
void Debugger::debug_py_listen_pick() {
    host_.ask(Host::kText, "Attach to debugpy listening at host:port (nothing: localhost:5678)", "", [this](const std::string& typed) {
        std::string t = trimmed(typed);
        if (t.empty()) t = "localhost:5678";
        const size_t colon = t.rfind(':');
        const std::string host = colon == std::string::npos ? std::string("localhost") : t.substr(0, colon);
        const i64 port = std::atoll(colon == std::string::npos ? t.c_str() : t.c_str() + colon + 1);
        if (port <= 0 || port > 65535) return host_.notify("Not a port: " + typed, 1);
        debug_py_listen(host.empty() ? std::string("localhost") : host, port);
    });
}

// debugpy listening (`--listen`, and its adapter's port a child process's
// session is had on) is its own adapter: what blit says to it goes over TCP,
// through Python on that machine, its standard input and output carried.
static std::string tcp_relay(const std::string& host, i64 port, int wait_s = 0) {
    static constexpr std::string_view kRelay =
        "import os, socket, sys, threading, time\n"
        "end = time.time() + float(sys.argv[3])\n"
        "while True:\n"
        "    try:\n"
        "        s = socket.create_connection((sys.argv[1], int(sys.argv[2])))\n"
        "        break\n"
        "    except OSError:\n"
        "        if time.time() >= end:\n"
        "            raise\n"
        "        time.sleep(0.2)\n"
        "def up():\n"
        "    while True:\n"
        "        b = os.read(0, 65536)\n"
        "        if not b:\n"
        "            s.shutdown(socket.SHUT_WR)\n"
        "            return\n"
        "        s.sendall(b)\n"
        "threading.Thread(target=up, daemon=True).start()\n"
        "while True:\n"
        "    b = s.recv(65536)\n"
        "    if not b:\n"
        "        break\n"
        "    os.write(1, b)\n";
    return "exec python3 -c " + sh_word(std::string(kRelay)) + " " + sh_word(host) + " " + std::to_string(port) + " " + std::to_string(wait_s);
}

// Why F5 cannot debug a run configuration's board: it has no debugger to
// go through (its probe a boot ROM's DFU, or none named).
static std::string undebuggable_why(const BuildTask& c) {
    const std::string probe = board_probe_text(c.board);
    return c.name + "'s " + (probe.empty() ? std::string("board has no probe") : "probe (" + probe + ") cannot debug") +
           ": give its board a \"debug\" (openocd, probe-rs, jlink, qemu) in .blit/run.json, or choose an SWD probe";
}

// The run configuration's debug arguments, where it debugs Python, laid over an attach's.
static std::string py_over(const BuildTask* c) {
    if (!c || c->debug.arguments.empty()) return {};
    if (c->debug.adapter == "debugpy" || (c->debug.adapter.empty() && c->program.ends_with(".py"))) return c->debug.arguments;
    return {};
}

void Debugger::debug_py_listen(const std::string& host, i64 port, int wait_s) {
    State& u = *s_;
    const std::string dir = !host_.folder().empty() ? host_.folder() : host_.default_workdir();
    if (u.state != State::kIdle) debug_park();  // (beside the session under way)
    if (!debug_open({}, dir, false, tcp_relay(host, port, wait_s))) return;
    u.python = "python3";  // (debugpy's, as Python's sessions are)
    u.again = [this, host, port] { debug_py_listen(host, port); };
    u.name = "debugpy at " + host + ":" + std::to_string(port);
    u.over = py_over(host_.run_config());
    debug_begin("attach", "{\"connect\":{\"host\":" + json::quoted(host) + ",\"port\":" + std::to_string(port) + "},\"type\":\"python\",\"request\":\"attach\",\"justMyCode\":true}");
}

// CMake's configure under its debugger (cmake --debugger, 3.27 and
// later): its debug adapter is cmake itself, listening on a socket
// (--debugger-pipe) once it has started. Python on the folder's machine
// starts it, waits for its socket, and carries blit's messages there and
// back, whole; cmake's own output (what it prints besides its messages)
// sent as the session's output events between them.
static std::string cmake_relay(const std::string& source, const std::string& build) {
    static constexpr std::string_view kRelay =
        "import json, os, socket, subprocess, sys, tempfile, threading, time\n"
        "own = tempfile.mkdtemp(prefix='blit-')\n"
        "if len(own) > 90:\n"  // (a socket's path has little room)
        "    os.rmdir(own)\n"
        "    own = tempfile.mkdtemp(prefix='blit-', dir='/tmp')\n"
        "path = os.path.join(own, 'cmake.sock')\n"
        "log = ['--debugger-dap-log', os.environ['BLIT_CMAKE_DAP_LOG']] if os.environ.get('BLIT_CMAKE_DAP_LOG') else []\n"
        "p = subprocess.Popen(['cmake', '--debugger', '--debugger-pipe', path] + log + ['-S', sys.argv[1], '-B', sys.argv[2]], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)\n"
        "lock = threading.Lock()\n"
        "def send(b):\n"
        "    with lock:\n"
        "        os.write(1, b)\n"
        "def event(text):\n"
        "    body = json.dumps({'seq': 0, 'type': 'event', 'event': 'output', 'body': {'category': 'stdout', 'output': text}}).encode()\n"
        "    send(b'Content-Length: %d\\r\\n\\r\\n' % len(body) + body)\n"
        "end = time.time() + 30\n"
        "while True:\n"
        "    try:\n"
        "        s = socket.socket(socket.AF_UNIX)\n"
        "        s.connect(path)\n"
        "        break\n"
        "    except OSError:\n"
        "        if p.poll() is not None or time.time() >= end:\n"
        "            sys.stderr.write(p.stdout.read().decode(errors='replace') or 'cmake did not listen: --debugger is CMake 3.27 and later\\n')\n"
        "            sys.exit(1)\n"
        "        time.sleep(0.1)\n"
        "def up():\n"
        "    while True:\n"
        "        b = os.read(0, 65536)\n"
        "        if not b:\n"
        "            s.shutdown(socket.SHUT_WR)\n"
        "            return\n"
        "        s.sendall(b)\n"
        "def out():\n"
        "    for line in p.stdout:\n"
        "        t = line.decode(errors='replace')\n"
        "        if not t.startswith('Waiting for debugger client') and not t.startswith('Debugger client connected'):\n"
        "            event(t)\n"
        "threading.Thread(target=up, daemon=True).start()\n"
        "threading.Thread(target=out, daemon=True).start()\n"
        "buf = b''\n"
        "while True:\n"
        "    b = s.recv(65536)\n"
        "    if not b:\n"
        "        break\n"
        "    buf += b\n"
        "    while True:\n"
        "        h = buf.find(b'\\r\\n\\r\\n')\n"
        "        if h < 0:\n"
        "            break\n"
        "        n = 0\n"
        "        for l in buf[:h].split(b'\\r\\n'):\n"
        "            if l.lower().startswith(b'content-length:'):\n"
        "                n = int(l.split(b':')[1])\n"
        "        if len(buf) < h + 4 + n:\n"
        "            break\n"
        "        send(buf[:h + 4 + n])\n"
        "        buf = buf[h + 4 + n:]\n"
        "p.wait()\n"
        "time.sleep(0.2)\n"
        "try:\n"
        "    os.unlink(path)\n"
        "except OSError:\n"
        "    pass\n"
        "try:\n"
        "    os.rmdir(own)\n"
        "except OSError:\n"
        "    pass\n";
    return "exec python3 -c " + sh_word(std::string(kRelay)) + " " + sh_word(source) + " " + sh_word(build);
}

void Debugger::debug_cmake(const std::string& source, const std::string& build) {
    State& u = *s_;
    std::string host, src = source, dir = build;
    if (split_remote(source, &host, &src)) split_remote(build, &host, &dir);
    if (u.state != State::kIdle) debug_park();
    if (!debug_open({}, source, false, cmake_relay(src, dir))) return;
    u.again = [this, source, build] { debug_cmake(source, build); };
    u.name = "CMake configure (" + base_name(dir) + ")";
    debug_begin("launch", "{\"type\":\"cmake\",\"request\":\"launch\",\"cmakeDebugType\":\"configure\"}");
}

// A Python process running (on the folder's machine) attached to by
// debugpy, which puts itself into it (through gdb or lldb, as the machine
// allows a process to be read).
void Debugger::debug_py_attach_pick() {
    debug_shell(host_.default_workdir(), "ps -x -o pid= -o args=", 5000, [this](bool ok, const std::string& out) {
        if (!ok) return host_.notify("Cannot list the processes");
        debug_py_attach_listed(out);
    });
}

void Debugger::debug_py_attach_listed(const std::string& out) {
    std::vector<std::pair<std::string, i64>> procs;
    const i64 self = static_cast<i64>(::getpid());
    for (size_t at = 0; at < out.size();) {
        size_t end = out.find('\n', at);
        if (end == std::string::npos) end = out.size();
        const std::string line = out.substr(at, end - at);
        at = end + 1;
        const size_t a = line.find_first_not_of(' '), sp = a == std::string::npos ? a : line.find(' ', a);
        if (sp == std::string::npos) continue;
        const i64 pid = std::atoll(line.c_str() + a);
        const std::string args = line.substr(line.find_first_not_of(' ', sp));
        if (pid <= 0 || pid == self || args.find("python") == std::string::npos || args.find("debugpy") != std::string::npos) continue;
        procs.emplace_back(std::to_string(pid) + "  " + args, pid);
    }
    if (procs.empty()) return host_.notify("No Python process is running here", 1);
    std::vector<std::string> items;
    for (const auto& [text, pid] : procs) items.push_back(text);
    host_.choose_item("Attach debugpy to", std::move(items), [this, procs](int i) {
        if (i >= 0 && static_cast<size_t>(i) < procs.size()) debug_py_attach(procs[static_cast<size_t>(i)].second);
    });
}

void Debugger::debug_py_attach(i64 pid) {
    State& u = *s_;
    const std::string dir = !host_.folder().empty() ? host_.folder() : host_.default_workdir();
    if (!host_.py_debug_ready(dir, [this, pid] { debug_py_attach(pid); })) return;
    if (u.state != State::kIdle) debug_park();
    if (!debug_open({}, dir, true)) return;
    u.again = [this, pid] { debug_py_attach(pid); };
    u.name = "Python process " + std::to_string(pid);
    u.over = py_over(host_.run_config());
    debug_begin("attach", "{\"processId\":" + std::to_string(pid) + ",\"type\":\"python\",\"request\":\"attach\",\"justMyCode\":true}");
    u.pid = pid;
}

// A child process of a program under debugpy (its "debugpyAttach"): a
// session of its own, beside the parent's, attached as debugpy says.
void Debugger::debug_py_child(const std::string& args) {
    State& u = *s_;
    json::Doc doc;
    if (!doc.parse(args)) return;
    const json::Value a = doc.root();
    const i64 pid = a["subProcessId"].integer();
    const std::string dir = !u.cwd.empty() ? u.cwd : !host_.folder().empty() ? host_.folder() : host_.default_workdir();
    const std::string parent = u.name;
    const json::Value c = a["connect"];
    const std::string host = c["host"].str().empty() ? std::string("127.0.0.1") : std::string(c["host"].str());
    const i64 port = c["port"].integer();
    if (port <= 0) return;
    debug_park();
    if (!debug_open({}, dir, false, tcp_relay(host, port))) return;
    u.python = "python3";
    u.name = !a["name"].str().empty() ? std::string(a["name"].str()) : parent + " (child " + std::to_string(pid) + ")";
    debug_begin("attach", args);
    u.pid = pid;
}

// A session a language's adapter asks for beside its own (its "blitChild"):
// a worker or a process of the program's, debugged like it.
void Debugger::debug_script_child(const ScriptDebugger& by, const std::string& args) {
    State& u = *s_;
    json::Doc doc;
    if (!doc.parse(args)) return;
    const json::Value a = doc.root();
    const i64 port = a["port"].integer();
    if (port <= 0) return;
    const std::string dir = !u.cwd.empty() ? u.cwd : !host_.folder().empty() ? host_.folder() : host_.default_workdir();
    const std::string parent = u.name;
    debug_park();
    if (!debug_open({}, dir, false, by.child(port))) return;
    u.script = &by;
    const std::string name(a["configuration"]["name"].str());
    u.name = name.empty() ? parent + " (child)" : name;
    std::string configuration;
    json::dump(configuration, a["configuration"]);
    debug_begin(a["request"].str() == "launch" ? "launch" : "attach", configuration);
}

// Linux's Yama lets a process be traced by its parent alone where
// kernel.yama.ptrace_scope is 1 or more: said, with what to do, where it is.
static std::string ptrace_hint(const std::string& remote) {
#if defined(__APPLE__)
    if (remote.empty()) return {};
#endif
    std::string scope;
    if (!fs_read(remote + "/proc/sys/kernel/yama/ptrace_scope", &scope, 64)) return {};
    scope = trimmed(scope);
    if (scope.empty() || scope == "0") return {};
    return "; kernel.yama.ptrace_scope is " + scope + (remote.empty() ? std::string() : " on " + remote.substr(6)) +
           ", which lets only a program's parent trace it (sudo sysctl kernel.yama.ptrace_scope=0 allows it until the next boot; or debug the program from its start)";
}

// The native debugger (lldb-dap's, gdb's) attached to the process the
// Python session in front runs, beside it: its C and C++ code's stack.
// The two are a pair, as "Debug Python and native together" makes one: one
// call stack of the two while either has stopped.
void Debugger::debug_native_too() {
    State& u = *s_;
    const i64 pid = u.process_id > 0 ? u.process_id : u.pid;
    if (u.python.empty() || pid <= 0) return host_.notify("No Python program is being debugged", 1);
    u.mixed = true;
    u.mixed_pid = pid;
    u.mix_attach.push_back(pid);
    debug_mix_sync();
}

// "Debug Python and native together": the Python program F5 debugs, under
// debugpy; once debugpy says which process it is, the native debugger
// (lldb-dap, gdb) attached to it too.
void Debugger::debug_mixed_arm() {
    State& u = *s_;
    if (u.state != State::kIdle) debug_park();
    u.mixed_next = true;
}

void Debugger::debug_mixed_start() {
    State& u = *s_;
    if (u.state != State::kIdle && !u.python.empty() && !u.mixed) return debug_native_too();  // (one under way: the native debugger beside it)
    if (u.state != State::kIdle) debug_park();
    // (Its session may start later: once the project's Python, and debugpy
    // for it, are there. The next Python session's process it is.)
    u.mixed_next = true;
    debug_start();
}

namespace {

// A native frame's function, without the module lldb may put before it
// ("libpython3.12.so.1.0`_PyEval_EvalFrameDefault") or C++'s arguments.
std::string_view fn_name(std::string_view n) {
    if (const size_t tick = n.find('`'); tick != std::string_view::npos) n.remove_prefix(tick + 1);
    if (const size_t paren = n.find('('); paren != std::string_view::npos && paren > 0) n = n.substr(0, paren);
    return n;
}

// The interpreter's frame that runs Python code: one for each time C calls
// into Python (in 3.11 and later one runs the Python calls Python makes
// itself too; before 3.11, one for each Python frame).
bool eval_frame(std::string_view n) {
    n = fn_name(n);
    return n == "_PyEval_EvalFrameDefault" || n == "PyEval_EvalFrameEx";
}

// The interpreter's own frames between those and the C code it calls: its
// calls, its slots, its start (folded into one quiet row).
bool interpreter_frame(const DebugSession::Frame& f) {
    const std::string_view n = fn_name(f.name);
    for (const char* p : {"Py", "_Py", "cfunction_", "method_vectorcall", "slot_tp_", "vectorcall_", "pymain_", "builtin_", "__libc_start", "gen_send", "partial_"})
        if (n.starts_with(p)) return true;
    for (const char* e : {"type_call", "object_vacall", "run_mod", "run_eval_code_obj", "call_function", "function_code_fastcall", "context_run", "method_vectorcall", "_start", "start"})
        if (n == e) return true;
    return n == "main" && f.path.empty();  // (python's own main)
}

// Where debugpy's own Python is called from, at its stop: the tracing (or
// sys.monitoring's) call into it. What is inside that is debugpy's waiting.
bool trace_trampoline(std::string_view n) {
    n = fn_name(n);
    for (const char* e : {"call_trampoline", "trace_trampoline", "profile_trampoline", "call_trace", "call_trace_protected", "call_one_instrument", "call_instrumentation_vector"})
        if (n == e) return true;
    return n.starts_with("_Py_call_instrumentation") || n.starts_with("sys_trace_") || n.starts_with("sys_profile_");
}

// Whether a Python frame's caller called it by its name on the line it is
// at: a call Python made itself (in 3.11 and later, run by the same
// interpreter frame); else it came through C (an extension's callback, a
// builtin's, a slot's: a dunder).
bool direct_call(const std::string& caller_line, const std::string& callee) {
    if (callee.empty() || callee.front() == '<' || (callee.starts_with("__") && callee.ends_with("__"))) return false;
    for (size_t at = caller_line.find(callee + "("); at != std::string::npos; at = caller_line.find(callee + "(", at + 1)) {
        const char before = at ? caller_line[at - 1] : ' ';
        if (!(std::isalnum(static_cast<unsigned char>(before)) || before == '_')) return true;
    }
    return false;
}

// A line of a file (from 1), as it is on disk (kept: the stack is drawn
// often). (The kept lines are locked: it is the main thread's now, but
// nothing would say so to a worker that came to call it.)
std::string file_line(const std::string& path, u32 line) {
    static std::mutex mu;
    static std::map<std::string, std::vector<std::string>> kept;
    if (path.empty() || line == 0) return {};
    std::lock_guard lock(mu);
    auto it = kept.find(path);
    if (it == kept.end()) {
        if (kept.size() > 64) kept.clear();
        std::string text;
        if (is_remote(path) || !fs_read(path, &text, 4u << 20)) text.clear();
        std::vector<std::string> lines;
        for (size_t at = 0; at < text.size();) {
            const size_t nl = std::min(text.find('\n', at), text.size());
            lines.push_back(text.substr(at, nl - at));
            at = nl + 1;
        }
        it = kept.emplace(path, std::move(lines)).first;
    }
    return line <= it->second.size() ? it->second[line - 1] : std::string();
}

// One stack of the two, inner first: the native frames, with the Python
// frames where the interpreter frames that run them are, the interpreter's
// own frames folded. The Python frames are grouped by the interpreter frame
// that runs them (a group starts where the caller's line does not call the
// frame by its name: it came through C; before 3.11, each its own), the
// groups given to the interpreter frames inner first, those left over the
// outermost's. `trim`: the stop is debugpy's, whose waiting (inside the
// call into its tracing) is left out.
struct MixOut {
    char side = 'p';  // 'p' a Python frame, 'c' a native one, 'i' interpreter frames folded
    u32 index = 0;    // (its frame, in its list; folded: how many)
};
std::vector<MixOut> mix_stack(const std::vector<DebugSession::Frame>& native, const std::vector<DebugSession::Frame>& py, int minor, bool trim) {
    std::vector<MixOut> out;
    size_t from = 0;
    if (trim)
        for (size_t i = 0; i < native.size(); ++i)
            if (trace_trampoline(native[i].name)) from = i + 1;
    std::vector<size_t> evals;
    for (size_t i = from; i < native.size(); ++i)
        if (eval_frame(native[i].name)) evals.push_back(i);
    std::vector<std::vector<u32>> groups;
    for (u32 j = 0; j < py.size(); ++j) {
        const bool alone = minor > 0 && minor <= 10;
        if (groups.empty() || alone || !direct_call(file_line(py[j].path, py[j].line), py[j - 1].name)) groups.emplace_back();
        groups.back().push_back(j);
    }
    while (groups.size() > std::max<size_t>(evals.size(), 1)) {  // (more than there are interpreter frames: the outer ones the outermost's)
        auto& last = groups[groups.size() - 2];
        last.insert(last.end(), groups.back().begin(), groups.back().end());
        groups.pop_back();
    }
    std::map<size_t, size_t> group_at;  // (an interpreter frame's place, and its group)
    for (size_t g = 0; g < groups.size() && g < evals.size(); ++g) group_at[evals[g]] = g;
    u32 folded = 0;
    auto flush = [&] {
        if (folded) out.push_back({'i', folded});
        folded = 0;
    };
    if (evals.empty())  // (no interpreter frame known: the Python frames first)
        for (u32 j = 0; j < py.size(); ++j) out.push_back({'p', j});
    for (size_t i = from; i < native.size(); ++i) {
        if (const auto g = group_at.find(i); g != group_at.end()) {
            flush();
            for (const u32 j : groups[g->second]) out.push_back({'p', j});
        } else if (eval_frame(native[i].name) || interpreter_frame(native[i])) {
            ++folded;
        } else {
            flush();
            out.push_back({'c', static_cast<u32>(i)});
        }
    }
    flush();
    return out;
}

// The other of a Python and native pair, among the others (-1: none).
long mixed_partner(const DebugSession& me, const std::vector<DebugSession>& others) {
    if (!me.mixed) return -1;
    for (size_t j = 0; j < others.size(); ++j)
        if (others[j].mixed && others[j].mixed_pid == me.mixed_pid && others[j].python.empty() != me.python.empty()) return static_cast<long>(j);
    return -1;
}

// The merged stack of the session shown, where it is one of a pair and
// what the other side knows is of this stop: the Python side's own frames
// and the native side's, read as it stopped; or the native side's own and
// py-spy's of the thread. False: none (its own stack alone).
struct Mixed {
    std::vector<MixOut> rows;
    const std::vector<DebugSession::Frame>* py = nullptr;
    const std::vector<DebugSession::Frame>* native = nullptr;
    bool py_own = true;  // (the Python frames are the session shown's: else the native's are)
};
bool mixed_stack(const DebugSession& u, const std::vector<DebugSession>& others, Mixed* m) {
    if (!u.mixed || u.state != DebugSession::kStopped || u.frames.empty()) return false;
    const long j = mixed_partner(u, others);
    if (!u.python.empty()) {
        if (j < 0) return false;
        const DebugSession& o = others[static_cast<size_t>(j)];
        if (o.native_snap.empty() || o.native_snap_of != u.stops) return false;
        m->py = &u.frames, m->native = &o.native_snap, m->py_own = true;
        m->rows = mix_stack(o.native_snap, u.frames, u.py_minor, true);
        return true;
    }
    const auto tid = u.tid_of.find(u.thread);
    const auto py = u.py_snap.find(tid != u.tid_of.end() ? tid->second : u.thread);
    if (py == u.py_snap.end()) return false;
    m->py = &py->second, m->native = &u.frames, m->py_own = false;
    m->rows = mix_stack(u.frames, py->second, j >= 0 ? others[static_cast<size_t>(j)].py_minor : 0, false);
    return true;
}

}  // namespace

// For the tests: the merged stack, inner first ("py:name@line",
// "c:name@file:line", "(N interpreter)"), else why there is none.
std::string Debugger::debug_mixed_dump() {
    State& u = *s_;
    Mixed m;
    if (!mixed_stack(u, u.others, &m)) return u.mixed ? (u.py_snap_why.empty() ? "no mixed stack" : "no mixed stack: " + u.py_snap_why) : "not mixed";
    std::string out;
    for (const MixOut& r : m.rows) {
        out += out.empty() ? "" : " ";
        if (r.side == 'i') {
            out += "(" + std::to_string(r.index) + " interpreter)";
            continue;
        }
        const DebugSession::Frame& f = (r.side == 'p' ? *m.py : *m.native)[r.index];
        out += std::string(r.side == 'p' ? "py:" : "c:") + std::string(fn_name(f.name));
        if (!f.path.empty()) out += "@" + (r.side == 'c' ? base_name(f.path) + ":" : std::string()) + std::to_string(f.line);
    }
    return out;
}

// The Python side has stopped (its stack in): which thread it is, as the
// system knows it, and which Python, asked of debugpy (the native side is
// paused for that thread's stack once the sessions are heard from).
void Debugger::debug_mix_ask() {
    State& u = *s_;
    if (u.python.empty() || !u.dap || u.frames.empty() || u.py_tid) return;
    const u64 stop = u.stops;
    const std::string expr = "(__import__('threading').get_native_id(), __import__('sys').version_info[1])";
    u.dap->request("evaluate", "{\"expression\":" + json::quoted(expr) + ",\"frameId\":" + std::to_string(u.frames.front().id) + ",\"context\":\"watch\"}", [this, stop](const Dap::Message& m) {
        State& v = *s_;
        if (!m.success || v.stops != stop || v.state != State::kStopped) return;
        const std::string r(m.body()["result"].str());  // ("(4242, 12)")
        const size_t comma = r.find(',');
        if (r.empty() || r.front() != '(' || comma == std::string::npos) return;
        v.py_tid = std::atoll(r.c_str() + 1);
        v.py_minor = std::atoi(r.c_str() + comma + 1);
        ++gen_;
        host_.redraw();
    });
}

// A stop of the native side's, as it is one of a pair (true: passed over).
// Its first, as it attaches, it goes on from; one blit asked for to read the
// Python thread's stack, the stack read and on; else it is the program's
// own, and py-spy reads the Python frames of the process (debugpy, its
// threads held, cannot answer), on a thread of its own.
bool Debugger::debug_mix_stopped(const json::Value& b) {
    State& u = *s_;
    const std::string_view reason = b["reason"].str();
    const i64 thread = b["threadId"].integer(u.thread);
    if (u.snap_tid) {
        u.stopped_thread = thread;
        debug_mix_snap();
        return true;
    }
    const bool own = reason == "breakpoint" || reason.ends_with(" breakpoint") || reason == "exception" || reason == "signal";
    if (std::exchange(u.mixed_first_stop, false) && !own) {
        if (u.dap) u.dap->request("continue", "{\"threadId\":" + std::to_string(thread) + "}");
        return true;
    }
    auto job = std::make_shared<DebugSession::PyDump>();
    u.py_job = job;
    const std::string cmd = sh_path_with_installs() + "py-spy dump --json --nonblocking --pid " + std::to_string(u.mixed_pid) + " 2>&1";
    thread_start([job, cmd, dir = host_.default_workdir()] {
        job->ran = fs_run(dir, cmd, &job->out, 15000);
        job->done = true;
        wake();
    }).detach();
    if (u.gdb && u.dap)  // (gdb's threads are its own numbers: their system ids from `info threads`)
        u.dap->request("evaluate", "{\"expression\":\"info threads\",\"context\":\"repl\"}", [this](const Dap::Message& m) {
            if (m.success) s_->tid_of = gdb_thread_ids(m.body()["result"].str());
            ++gen_;
            host_.redraw();
        });
    return false;
}

// The native side paused for the Python thread's stack: the thread found
// (lldb's ids are the system's; gdb's, from `info threads`), its stack
// kept with the stop it is of, and on.
void Debugger::debug_mix_snap() {
    State& u = *s_;
    if (!u.dap) return;
    const i64 tid = u.snap_tid;
    auto go_on = [this] {
        State& v = *s_;
        v.snap_tid = 0;
        if (v.dap) v.dap->request("continue", "{\"threadId\":" + std::to_string(v.stopped_thread) + "}");
        ++gen_;
        host_.redraw();
    };
    auto take = [this, go_on](i64 thread) {
        s_->dap->request("stackTrace", "{\"threadId\":" + std::to_string(thread) + ",\"startFrame\":0,\"levels\":200}", [this, go_on](const Dap::Message& r) {
            State& v = *s_;
            v.native_snap.clear();
            if (r.success)
                for (json::Value f : r.body()["stackFrames"]) {
                    const bool own = f["source"]["sourceReference"].integer() == 0;
                    v.native_snap.push_back({f["id"].integer(), std::string(f["name"].str()), own ? v.here(f["source"]["path"].str()) : std::string(), static_cast<u32>(f["line"].integer()), 0, {}});
                }
            v.native_snap_of = v.snap_of;
            go_on();
        });
    };
    u.dap->request("threads", "{}", [this, tid, take, go_on](const Dap::Message& r) {
        if (r.success)
            for (json::Value t : r.body()["threads"])
                if (t["id"].integer() == tid) return take(tid);
        if (!s_->gdb) return go_on();
        s_->dap->request("evaluate", "{\"expression\":\"info threads\",\"context\":\"repl\"}", [tid, take, go_on](const Dap::Message& m) {
            if (m.success)
                for (const auto& [num, lwp] : gdb_thread_ids(m.body()["result"].str()))
                    if (lwp == tid) return take(num);
            go_on();
        });
    });
}

// After the sessions are heard from: a native debugger attached to each
// Python program that asked for one (the Python side kept in front); the
// native side paused for the stack of a Python side's thread that has
// stopped; py-spy's dumps taken in.
void Debugger::debug_mix_sync() {
    State& u = *s_;
    for (const i64 pid : std::exchange(u.mix_attach, {})) {
        debug_attach(pid, {}, "native: process " + std::to_string(pid));
        if (!s_->dap) continue;
        s_->mixed = true, s_->mixed_pid = pid, s_->mixed_first_stop = true;
        for (DebugSession& o : u.others)
            if (o.mixed && o.mixed_pid == pid && !o.python.empty()) {
                std::swap(u.session(), o);
                break;
            }
    }
    std::vector<DebugSession*> all{&u.session()};
    for (DebugSession& o : u.others) all.push_back(&o);
    bool changed = false;
    for (DebugSession* p : all) {
        if (p->py_job && p->py_job->done) {  // (py-spy's dump: each thread's Python frames, by its system id)
            const std::shared_ptr<DebugSession::PyDump> job = std::exchange(p->py_job, {});
            json::Doc doc;
            const size_t open = job->out.find('[');
            if (!job->ran || open == std::string::npos || !doc.parse(job->out.substr(open)) || doc.root().type() != json::Type::Array) {
                std::string why = job->out;
                while (!why.empty() && (why.back() == '\n' || why.back() == ' ')) why.pop_back();
                why = why.substr(why.rfind('\n') == std::string::npos ? 0 : why.rfind('\n') + 1);
                if (why.find("not found") != std::string::npos && why.find("py-spy") != std::string::npos) why = not_installed("py-spy", "");
                p->py_snap_why = why.empty() ? "py-spy said nothing" : why;
            } else {
                for (const json::Value t : doc.root()) {
                    std::vector<DebugSession::Frame> frames;
                    for (const json::Value f : t["frames"]) {
                        const std::string_view file = f["filename"].str();
                        const bool real = !file.empty() && file.front() == '/';
                        frames.push_back({0, std::string(f["name"].str()), real ? p->here(file) : std::string(), static_cast<u32>(std::max<i64>(0, f["line"].integer())), 0, {}});
                    }
                    p->py_snap[t["os_thread_id"].integer()] = std::move(frames);
                }
            }
            changed = true;
        }
        if (!p->mixed || p->python.empty() || p->state != DebugSession::kStopped || !p->py_tid || p->snap_sent == p->stops) continue;
        // (Once the native side is running: it may still be attaching, or
        // going on from its stop as it attached, when Python stops first.)
        for (DebugSession* n : all)
            if (n != p && n->mixed && n->python.empty() && n->mixed_pid == p->mixed_pid && n->dap && n->state == DebugSession::kRunning && !n->snap_tid) {
                n->snap_tid = p->py_tid, n->snap_of = p->stops;
                n->dap->request("pause", "{\"threadId\":" + std::to_string(p->py_tid) + "}");
                p->snap_sent = p->stops;
            }
    }
    if (changed) ++gen_, host_.redraw();
}

// ---------------------------------------------------------------- rr

// rr (Linux): a run recorded, then replayed in gdb as often as is wanted,
// the same each time, forwards and backwards. Recorded in a terminal tab
// (the program's input and output are its), into blit's cache.
void Debugger::debug_rr_record() {
    State& u = *s_;
#if defined(__APPLE__)
    return host_.notify("rr records on Linux alone");
#endif
    if (u.program.empty()) return host_.notify("Choose the program to debug first (F5 asks)");
    if (is_remote(u.program)) return host_.notify("rr records here: the program is on another machine");
    const std::string program = full_path(u.program), dir = !u.cwd.empty() ? u.cwd : parent_of(program);
    char when[32];
    const std::time_t now = std::time(nullptr);
    std::strftime(when, sizeof when, "%Y%m%d-%H%M%S", std::localtime(&now));
    const std::string trace = cache_dir() + "/rr/" + base_name(program) + "-" + when;
    std::string err;
    if (!fs_mkdirs(parent_of(trace), &err)) return host_.notify("Cannot make " + parent_of(trace) + ": " + err, 1);
    // (rr's own message where it cannot: perf_event_paranoid, a VM without
    // the counters; then where the recording is, and how to replay it.)
    const std::string args = sh_join(command_words(u.args));  // (the words F5 gives it)
    host_.build_first("Record", [this, program, dir, trace, args] {
        const u64 doc = host_.terminal(dir,
                                       "rr record -o " + sh_word(trace) + " " + sh_word(program) + (args.empty() ? "" : " " + args) +
                                           " && printf '\\nRecorded in %s: \"Replay an rr recording\" replays it.\\n' " + sh_word(trace),
                                       "rr: " + base_name(program));
        // (Recorded: replaying it offered there and then.)
        if (doc)
            host_.terminal_ended(doc, [this, trace, program](int status) {
                if (status == 0 && fs_kind(trace) == 2) host_.notify_act("Recorded " + base_name(program) + " with rr", 0, "Replay", [this, trace] { debug_rr_replay(trace); });
            });
    });
}

void Debugger::debug_rr_pick() {
    std::vector<std::string> traces;
    for (const FsEntry& e : fs_list(cache_dir() + "/rr"))
        if (e.dir) traces.push_back(e.name);
    auto when = [](const std::string& n) { return n.size() >= 15 ? n.substr(n.size() - 15) : n; };  // (its name ends in its time: 20261204-101112)
    std::ranges::sort(traces, [&](const std::string& a, const std::string& b) { return when(a) > when(b); });
    if (traces.empty()) return host_.ask(Host::kFile, "rr's recording (a folder)", host_.default_workdir() + "/", [this](const std::string& t) { debug_rr_replay(t); });
    host_.choose_item("rr recording", traces, [this, traces](int i) {
        if (i >= 0 && static_cast<size_t>(i) < traces.size()) debug_rr_replay(cache_dir() + "/rr/" + traces[static_cast<size_t>(i)]);
    });
}

// A recording replayed: rr's gdb server (rr replay -s) started beside gdb
// by the shell that starts gdb, waited for (it says how to connect when it
// listens), gdb attached to it (DAP's attach: `target remote`); gdb's
// reverse commands step back (gdb's DAP has none of its own: they go as
// its commands, as next and continue go, in the background).
void Debugger::debug_rr_replay(const std::string& given) {
#if defined(__APPLE__)
    (void)given;
    return host_.notify("rr replays on Linux alone");
#else
    std::string trace = full_path(given);
    while (trace.size() > 1 && trace.back() == '/') trace.pop_back();
    // The program it ran: rr ps's first process's command line (read on a worker).
    debug_shell(parent_of(trace), "rr ps " + sh_word(trace), 20000, [this, trace](bool ok, const std::string& ps) {
        if (!ok) return host_.notify("rr cannot read " + trace + (ps.empty() ? std::string(" (is rr installed?)") : ": " + trimmed(ps)), 1);
        debug_rr_listed(trace, ps);
    });
#endif
}

#if !defined(__APPLE__)
void Debugger::debug_rr_listed(const std::string& trace, const std::string& ps) {
    State& u = *s_;
    // ("PID\tPPID\tEXIT\tCMD", then a row a process: the first's command's
    // first word, unless it is a runner's (CTest's, a shell's), whose first
    // child's is the test's, replayed from its exec, rr replay -p PID.)
    std::string program, pid;
    bool first = true;
    for (size_t nl = ps.find('\n'); nl != std::string::npos && nl + 1 < ps.size(); nl = ps.find('\n', nl + 1)) {
        const std::string row = ps.substr(nl + 1, ps.find('\n', nl + 1) - nl - 1);
        size_t at = 0;
        for (int tab = 0; tab < 3 && at != std::string::npos; ++tab) at = row.find('\t', tab ? at + 1 : 0);
        if (at == std::string::npos) continue;
        const std::string cmd = row.substr(at + 1, row.find(' ', at + 1) - at - 1);
        const std::string name = base_name(cmd);
        const bool runner = name == "ctest" || name == "sh" || name == "bash" || name == "dash" || name == "env";
        if (program.empty() || (runner && first)) program = cmd;
        if (!runner) {
            if (!first) pid = row.substr(0, row.find('\t'));
            program = cmd;
            break;
        }
        first = false;
    }
    if (program.empty()) return host_.notify("rr ps says no program for " + trace, 1);
    if (u.state != State::kIdle) debug_park();
    std::random_device rd;
    const int port = 30000 + static_cast<int>(rd() % 20000);
    const std::string launch =
        "echo 'blit-debugger: gdb' >&2; f=$(mktemp); rr replay -s " + std::to_string(port) + (pid.empty() ? std::string() : " -p " + pid) + " " + sh_word(trace) + " >\"$f\" 2>&1 </dev/null & r=$!; "
        "trap 'kill $r 2>/dev/null; rm -f \"$f\"' EXIT; i=0; "
        "until grep -q 'remote' \"$f\" 2>/dev/null; do "
        "if ! kill -0 $r 2>/dev/null || [ $i -gt 600 ]; then echo 'rr could not replay it:' >&2; cat \"$f\" >&2; exit 1; fi; i=$((i+1)); sleep 0.05; done; "
        "gdb -q -iex 'set sysroot /' -i dap";
    if (!debug_open(program, parent_of(program), false, launch)) return;
    u.rr = true;
    u.run_to = "main";  // (a replay starts in the loader, "??? ???": at main instead)
    u.name = base_name(program) + " (rr)";
    u.again = [this, trace] { debug_rr_replay(trace); };
    debug_begin("attach", "{\"program\":" + json::quoted(program) + ",\"target\":" + json::quoted("127.0.0.1:" + std::to_string(port)) + "}");
}
#endif

void Debugger::debug_reverse(const std::string& how) {
    State& u = *s_;
    if (!u.dap || !u.back()) return host_.notify("Stepping back is a recording's: \"Replay an rr recording\", or \"Record the run from here\" at a breakpoint (gdb)");
    if (u.state != State::kStopped) return;
    const std::string frame = u.frame < u.frames.size() ? ",\"frameId\":" + std::to_string(u.frames[u.frame].id) : std::string();
    u.dap->request("evaluate", "{\"expression\":" + json::quoted("reverse-" + how + " &") + frame + ",\"context\":\"repl\"}", [this, how, stops = u.stops](const Dap::Message& m) {
        if (!m.success) debug_refused(stops, "reverse-" + how, m.message);
    });
    u.state = State::kRunning;
    u.frames.clear();
    u.threads.clear();
    u.vars.clear();
    u.exception.clear(), u.exception_lines.clear();
    u.fault_clear();
    ++u.vars_gen;
    ++u.watch_gen;
    ++gen_;
    host_.redraw();
}

// ---------------------------------------------------------------- questions asked of a recording

namespace {

// What a line of C or C++ reads, as the operands of the value it writes:
// after its assignment (`total += square(i)`: total and i; `y = x * x`:
// x), else all of it (`return y`). Names and their members (p->next.v,
// a[i]), not a call's name, a keyword, a number or a type's cast.
std::vector<std::string> line_operands(std::string_view line) {
    if (const size_t c = line.find("//"); c != std::string_view::npos) line = line.substr(0, c);
    // (The first = that assigns: not ==, !=, <=, >=; a compound one reads what it writes too.)
    size_t eq = std::string_view::npos;
    bool compound = false;
    for (size_t i = 0; i < line.size(); ++i) {
        if (line[i] != '=') continue;
        const char before = i ? line[i - 1] : ' ', after = i + 1 < line.size() ? line[i + 1] : ' ';
        if (after == '=' || before == '=' || before == '!') {
            ++i;
            continue;
        }
        if ((before == '<' || before == '>') && !(i >= 2 && line[i - 2] == before)) continue;  // (<= and >=, not <<= and >>=)
        compound = std::string_view("+-*/%&|^<>").find(before) != std::string_view::npos;
        eq = i;
        break;
    }
    std::string_view rhs = eq == std::string_view::npos ? line : line.substr(eq + 1);
    std::string lhs;
    if (compound) {  // (its own name, the left side's last word and members)
        std::string_view l = line.substr(0, eq - 1);
        while (!l.empty() && (l.back() == ' ' || l.back() == '<' || l.back() == '>')) l.remove_suffix(1);
        size_t s = l.size();
        while (s > 0 && (std::isalnum(static_cast<unsigned char>(l[s - 1])) || l[s - 1] == '_' || l[s - 1] == '.' || l[s - 1] == '>' || l[s - 1] == '-' || l[s - 1] == ']' || l[s - 1] == '[')) --s;
        lhs = std::string(l.substr(s));
    }
    static const std::set<std::string_view> kWords = {
        "return", "sizeof", "alignof", "int", "unsigned", "signed", "char", "short", "long", "float", "double", "bool", "void", "const", "static",
        "volatile", "auto", "struct", "class", "enum", "union", "if", "else", "for", "while", "do", "switch", "case", "break", "continue", "true",
        "false", "nullptr", "NULL", "new", "delete", "this", "u8", "u16", "u32", "u64", "i8", "i16", "i32", "i64", "size_t", "uint8_t", "uint16_t",
        "uint32_t", "uint64_t", "int8_t", "int16_t", "int32_t", "int64_t", "static_cast", "reinterpret_cast", "const_cast", "std"};
    std::vector<std::string> out;
    if (!lhs.empty()) out.push_back(lhs);
    for (size_t i = 0; i < rhs.size();) {
        const unsigned char c = static_cast<unsigned char>(rhs[i]);
        if (std::isdigit(c)) {  // (a number, its suffix and all)
            while (i < rhs.size() && (std::isalnum(static_cast<unsigned char>(rhs[i])) || rhs[i] == '.' || rhs[i] == '_')) ++i;
            continue;
        }
        if (c == '"' || c == '\'') {  // (a string or a character)
            const char q = rhs[i++];
            while (i < rhs.size() && rhs[i] != q) i += rhs[i] == '\\' ? 2 : 1;
            ++i;
            continue;
        }
        if (!std::isalpha(c) && c != '_') {
            ++i;
            continue;
        }
        const size_t s = i;
        auto word = [&] {
            while (i < rhs.size() && (std::isalnum(static_cast<unsigned char>(rhs[i])) || rhs[i] == '_')) ++i;
        };
        word();
        const std::string first(rhs.substr(s, i - s));
        // (Its members and elements: . -> and [index].)
        while (i < rhs.size()) {
            if (rhs[i] == '.' && i + 1 < rhs.size() && (std::isalpha(static_cast<unsigned char>(rhs[i + 1])) || rhs[i + 1] == '_')) {
                ++i, word();
            } else if (rhs.substr(i).starts_with("->")) {
                i += 2, word();
            } else if (rhs[i] == '[') {
                int depth = 0;
                while (i < rhs.size()) {
                    depth += rhs[i] == '[' ? 1 : rhs[i] == ']' ? -1 : 0;
                    ++i;
                    if (depth == 0) break;
                }
            } else {
                break;
            }
        }
        size_t after = i;
        while (after < rhs.size() && rhs[after] == ' ') ++after;
        if (after < rhs.size() && (rhs[after] == '(' || (rhs[after] == ':' && after + 1 < rhs.size() && rhs[after + 1] == ':'))) {
            if (rhs[after] == ':') i = after + 2;  // (a namespace's or class's name: what follows is)
            continue;                              // (a call's name)
        }
        if (kWords.contains(first)) continue;
        std::string name(rhs.substr(s, i - s));
        std::erase(name, ' ');
        if (std::ranges::find(out, name) == out.end()) out.push_back(std::move(name));
    }
    return out;
}

// blit's gdb Python, defined once a session: a breakpoint that keeps the
// values of expressions at each hit and never stops (a logpoint over a
// whole recording), and one that stops at its nth hit (going to one).
constexpr const char* kGdbHelpers =
    "import gdb, json\n"
    "class _BlitHits(gdb.Breakpoint):\n"
    "    def __init__(self, at, exprs):\n"
    "        super().__init__(at, internal=True)\n"
    "        self.exprs = exprs\n"
    "        self.hits = []\n"
    "    def stop(self):\n"
    "        row = []\n"
    "        for e in self.exprs:\n"
    "            try:\n"
    "                row.append(gdb.parse_and_eval(e).format_string(max_elements=16, pretty_structs=False))\n"
    "            except gdb.error as x:\n"
    "                row.append('<' + str(x) + '>')\n"
    "        if len(self.hits) < 100000:\n"
    "            self.hits.append(row)\n"
    "        return False\n"
    "class _BlitNth(gdb.Breakpoint):\n"
    "    def __init__(self, at, n):\n"
    "        super().__init__(at, internal=True)\n"
    "        self.n = n\n"
    "        self.seen = 0\n"
    "    def stop(self):\n"
    "        self.seen += 1\n"
    "        return self.seen == self.n\n"
    "class _BlitFpe(gdb.Breakpoint):\n"
    "    def __init__(self, at):\n"
    "        super().__init__(at, internal=True)\n"
    "        self.done = False\n"
    "    def stop(self):\n"
    "        if not self.done:\n"
    "            self.done = True\n"
    "            try:\n"
    "                gdb.execute('set $mxcsr = ' + str(int(gdb.parse_and_eval('$mxcsr')) & ~0x680))\n"
    "            except gdb.error:\n"
    "                pass\n"
    "        return False\n"
    "_blit = {}\n";

// A Python string, as Python reads it (JSON's are).
std::string py_str(std::string_view s) { return json::quoted(s); }

}  // namespace

// A command for gdb's console while what is debugged is not stopped for
// blit (a recording gone through): its answer, or why not.
void Debugger::debug_gdb(const std::string& line, std::function<void(bool, std::string)> then) {
    State& u = *s_;
    if (!u.dap) return then ? then(false, "No session") : void();
    ++u.asking;
    u.dap->request("evaluate", "{\"expression\":" + json::quoted(line) + ",\"context\":\"repl\"}", [this, then](const Dap::Message& m) {
        State& v = *s_;
        if (v.asking) --v.asking;
        if (then) then(m.success, m.success ? std::string(m.body()["result"].str()) : why_not(m.message));
    });
}

// blit's gdb Python (kGdbHelpers) defined in the session, then `then`.
// (In one request with the code, the first time: the code may be due before
// the program runs on, configurationDone, which a second request would follow.)
void Debugger::debug_gdb_python(const std::string& code, std::function<void(bool, std::string)> then) {
    State& u = *s_;
    if (u.python_helpers) return debug_gdb("python " + code, std::move(then));
    u.python_helpers = true;
    debug_gdb("python exec(" + py_str(std::string(kGdbHelpers) + code + "\n") + ")", [this, then](bool ok, const std::string& said) {
        if (!ok) s_->python_helpers = false;
        if (then) then(ok, ok ? said : "gdb's Python: " + said);
    });
}

// "Record the run from here, to step back": gdb's own record (record
// full) from where it is stopped, so that a program without rr steps and
// continues backwards, and the questions asked of a recording can be
// asked of it (it is slow: a loop of millions of steps is better under
// rr). Again: the recording stopped.
void Debugger::debug_record_toggle() {
    State& u = *s_;
    if (!u.dap || u.state != State::kStopped) return host_.notify("Recording starts where the program is stopped: a breakpoint first");
    if (u.rr) return host_.notify("An rr replay steps back already");
    if (!u.gdb || !u.python.empty()) return host_.notify("Recording a run to step back is gdb's (debug.adapter = \"gdb\"): lldb-dap cannot");
    const bool on = !u.recording;
    debug_gdb(on ? "record full" : "record stop", [this, on](bool ok, const std::string& said) {
        if (!ok) return host_.notify(std::string(on ? "gdb could not record: " : "record stop: ") + said, 1);
        s_->recording = on;
        if (!on) s_->origins.clear(), s_->hits.clear();
        host_.notify(on ? "Recording from here: Step back (Shift+F10) and Continue backwards go back as far as this, and \"Where did this value come from?\" asks of it"
                        : "No longer recording");
        ++gen_;
        host_.redraw();
    });
}

// "Where did this value come from?": in a recording, back to the last
// write of what `expr` is (gdb's watchpoint on where it is in memory, and
// continuing backwards), the line that wrote it then shown, with what that
// line read: each of those asked about in its turn, the trail kept in the
// Debug tab ("Where it came from").
void Debugger::debug_origin(const std::string& asked) {
    State& u = *s_;
    const std::string expr = trimmed(asked);
    if (!u.dap || u.state != State::kStopped)
        return host_.notify("Where a value came from is asked while stopped in a recording: \"Replay an rr recording\", or \"Record the run from here\" at a breakpoint");
    if (!u.gdb) return host_.notify("Where a value came from is gdb's (it goes backwards): lldb-dap cannot");
    if (!u.back()) return host_.notify("Where a value came from goes back through a recording: \"Replay an rr recording\", or \"Record the run from here\" at a breakpoint first");
    if (expr.empty()) return host_.notify("No expression: the cursor on a name, or a variable chosen in the Debug tab");
    if (u.origin_watch || u.sweep != State::kSweepNone) return host_.notify("Already going back: a moment");
    const std::string frame = u.frame < u.frames.size() ? ",\"frameId\":" + std::to_string(u.frames[u.frame].id) : std::string();
    ++u.asking;
    u.dap->request("evaluate", "{\"expression\":" + json::quoted(expr) + frame + ",\"context\":\"watch\"}", [this, expr](const Dap::Message& m) {
        State& v = *s_;
        if (v.asking) --v.asking;
        if (!m.success) return host_.notify(expr + ": " + why_not(m.message), 1);
        const std::string value(m.body()["result"].str());
        // (Where it is, watched: "Hardware watchpoint 2: -location total". Every other breakpoint is
        // let be on the way back, and enabled again once there: debug_origin_landed.)
        debug_repl("watch -l " + expr, [this, expr, value](bool ok, const std::string& said) {
            State& x = *s_;
            const size_t at = said.find("atchpoint ");
            if (!ok || at == std::string::npos) return host_.notify("gdb cannot watch " + expr + (said.empty() ? std::string() : ": " + trimmed(said)), 1);
            const i64 n = std::atoll(said.c_str() + at + 10);
            debug_gdb("disable", nullptr);
            debug_gdb("enable " + std::to_string(n), nullptr);
            x.origin_expr = expr, x.origin_value = value, x.origin_watch = n;
            host_.notify("Going back to where " + expr + " (" + value + ") was written\xE2\x80\xA6");
            debug_reverse("continue");
        });
    });
}

// The stop going back for a value's origin: its watchpoint taken away,
// the other breakpoints enabled again, and (once its stack is in) the
// line it stopped on kept as the trail's next.
void Debugger::debug_origin_stopped(const json::Value& b) {
    State& u = *s_;
    const i64 n = std::exchange(u.origin_watch, 0);
    debug_gdb("delete " + std::to_string(n), nullptr);
    debug_gdb("enable", nullptr);
    State::Origin o;
    o.expr = u.origin_expr, o.value = u.origin_value;
    // (No write in what was recorded: back at its start, gdb says so.)
    if (u.said_since.find("No more reverse-execution history") != std::string::npos || b["reason"].str() == "no-history" || b["reason"].str() == "entry")
        o.why = "not written since the recording began";
    u.origins.push_back(std::move(o));
    u.origin_landing = true;
}

void Debugger::debug_origin_landed() {
    State& u = *s_;
    u.origin_landing = false;
    if (u.origins.empty()) return;
    State::Origin& o = u.origins.back();
    host_.unnotify_starting("Going back to where ");
    if (!o.why.empty()) {
        host_.notify(o.expr + " was " + o.why + ": its value then was its first");
        return;
    }
    u32 first = 0;
    while (first < u.frames.size() && u.frames[first].path.empty()) ++first;
    if (first >= u.frames.size()) {
        o.why = "written outside the program's own code (no source)";
        if (!u.frames.empty()) o.func = u.frames[0].name;
        return;
    }
    const State::Frame& f = u.frames[first];
    o.path = f.path, o.line = f.line, o.func = f.name;
    std::string text;
    if (!is_remote(f.path) && fs_read(f.path, &text, 64ull << 20)) {
        u32 l = 1;
        size_t at = 0;
        while (l < f.line && at != std::string::npos) at = text.find('\n', at), at = at == std::string::npos ? at : at + 1, ++l;
        if (at != std::string::npos) {
            o.text = trimmed(text.substr(at, text.find('\n', at) - at));
            o.operands = line_operands(o.text);
        }
    }
    host_.notify(o.expr + " was written at " + base_name(o.path) + ":" + std::to_string(o.line) + (o.text.empty() ? std::string() : ": " + o.text));
}

// "Stop at the first NaN (on or off)": a C or C++ program stops at the
// first floating-point operation that makes a NaN (an invalid one), divides
// by zero or overflows, at its line, as the signal SIGFPE (x86-64: those
// exceptions unmasked in the SSE control register, MXCSR, as main starts,
// which threads started after inherit); a Python program's NumPy raises
// FloatingPointError there (a sitecustomize of blit's), which the debugger
// stops at. MATLAB's is its own: "MATLAB: stop on NaN or Inf".
void Debugger::debug_nan_toggle() {
    nan_traps_ = !nan_traps_;
#if !defined(__x86_64__)
    if (nan_traps_) host_.notify("This machine's processor does not stop at a NaN (it has no trap for it): a Python program's NumPy still raises at one");
#endif
    host_.notify(nan_traps_ ? "The next debugging session stops at the first NaN, division by zero or overflow" : "Debugging no longer stops at a NaN");
    ++gen_;
    host_.redraw();
}

void Debugger::debug_send_fpe() {
    State& u = *s_;
#if defined(__x86_64__)
    if (u.gdb) {
        debug_gdb_python("_blit['fpe'] = _BlitFpe('main')", [this](bool ok, const std::string& said) {
            if (!ok) s_->print("Stop at the first NaN: " + said + "\n");
        });
    } else {  // (lldb: once, at main, the register written, and on)
        debug_gdb("`breakpoint set -n main -o true -G true -C \"register write mxcsr 0x1900\"", [this](bool ok, const std::string& said) {
            if (!ok) s_->print("Stop at the first NaN: " + said + "\n");
        });
    }
    u.print("Stopping at the first NaN, division by zero or overflow (SIGFPE)\n");
#else
    (void)u;
#endif
}

// "Record the program until it fails (rr chaos mode)": the program (as F5
// would debug it) recorded by rr with its chaos mode on, again and again,
// until a run fails (exits with an error, or dies), in a terminal tab; the
// failing run's recording kept in blit's cache, the others taken away.
void Debugger::debug_until_fails(u32 times) {
    State& u = *s_;
#if defined(__APPLE__)
    (void)times, (void)u;
    return host_.notify("rr records on Linux alone");
#else
    if (u.program.empty()) return host_.notify("Choose the program to debug first (F5 asks)");
    if (is_remote(u.program)) return host_.notify("rr records here: the program is on another machine");
    const std::string program = full_path(u.program), dir = !u.cwd.empty() ? u.cwd : parent_of(program);
    char when[32];
    const std::time_t now = std::time(nullptr);
    std::strftime(when, sizeof when, "%Y%m%d-%H%M%S", std::localtime(&now));
    const std::string trace = cache_dir() + "/rr/" + base_name(program) + "-" + when;
    std::string err;
    if (!fs_mkdirs(parent_of(trace), &err)) return host_.notify("Cannot make " + parent_of(trace) + ": " + err, 1);
    const std::string n = std::to_string(std::max<u32>(times, 2)), args = sh_join(command_words(u.args)), t = sh_word(trace);
    const std::string cmd = "n=" + n + "; i=0; f=; while [ $i -lt $n ]; do i=$((i+1)); rm -rf " + t + "; printf 'blit: run %s of %s\\n' $i $n; if rr record --chaos -o " + t + " " +
                            sh_word(program) + (args.empty() ? "" : " " + args) +
                            "; then :; else s=$?; f=1; printf '\\nblit: failed on run %s of %s (exit %s): recorded in %s. \"Replay an rr recording\" replays it.\\n' $i $n $s " + t +
                            "; break; fi; done; [ -n \"$f\" ] || { rm -rf " + t + "; printf '\\nblit: passed %s runs under rr chaos mode: nothing kept\\n' $n; }";
    host_.build_first("Record", [this, dir, cmd, program] { host_.terminal(dir, cmd, "rr chaos: " + base_name(program)); });
#endif
}

// "Run the logpoint over the whole recording": the logpoint (or
// breakpoint) on the line, at each of its hits from the recording's start
// to its end, its values in a table (the Debug tab's "Logpoint hits", and
// a .csv for the table view), each hit gone to by Enter.
void Debugger::debug_sweep(const std::string& path, u32 line) {
    State& u = *s_;
    if (!u.dap || u.state != State::kStopped) return host_.notify("A logpoint goes over a recording while it is stopped: \"Replay an rr recording\", or \"Record the run from here\"");
    if (!u.gdb) return host_.notify("A logpoint over a recording is gdb's: lldb-dap cannot go back");
    if (!u.back()) return host_.notify("A logpoint goes over a recording: \"Replay an rr recording\", or \"Record the run from here\" at a breakpoint first");
    if (u.origin_watch || u.sweep != State::kSweepNone) return host_.notify("Already going through the recording: a moment");
    const auto file = u.breaks.find(path);
    const auto b = file == u.breaks.end() ? decltype(file->second.end()){} : file->second.find(line);
    if (file == u.breaks.end() || b == file->second.end()) return host_.notify("No logpoint on this line: Shift+F9 gives a breakpoint a message to log, its values in {braces}");
    // (The message's {expressions}; a breakpoint with none: its hits counted.)
    u.sweep_exprs.clear();
    const std::string& msg = b->second.log;
    for (size_t at = 0; (at = msg.find('{', at)) != std::string::npos;) {
        const size_t end = msg.find('}', at);
        if (end == std::string::npos) break;
        if (const std::string e = trimmed(msg.substr(at + 1, end - at - 1)); !e.empty()) u.sweep_exprs.push_back(e);
        at = end + 1;
    }
    u.sweep_at = u.there(path) + ":" + std::to_string(line + 1);
    u.hits_at = base_name(path) + ":" + std::to_string(line + 1);
    u.hits.clear();
    u.sweep = State::kSweepToStart;
    debug_gdb("disable", nullptr);  // (on the way back to the start, nothing stops it: enabled again at its end)
    host_.notify("Going through the whole recording for " + u.hits_at + "\xE2\x80\xA6");
    debug_reverse("continue");
}

// (The command's: the logpoint on the cursor's line of the file in front.)
void Debugger::debug_sweep_at_cursor() {
    const Front d = host_.front();
    if (!d.ed || d.ed->path.empty() || !d.file) return host_.notify("A logpoint is on a line of a file: the cursor on it");
    debug_sweep(full_path(d.ed->path), static_cast<u32>(d.ed->buf.line_of(d.ed->cursor())));
}

// Hit n (from 1) of the logpoint gone over: back to the recording's start,
// then forward to that hit.
void Debugger::debug_sweep_goto(u32 n) {
    State& u = *s_;
    if (!u.dap || u.state != State::kStopped || !u.back() || n == 0 || n > u.hits.size() || u.sweep != State::kSweepNone) return;
    u.sweep_to = n;
    u.sweep = State::kSweepToHit;
    debug_gdb("disable", nullptr);
    debug_reverse("continue");
}

// A stop while going through the recording: the next part of it started
// (true: not shown), or its last (false: shown, as any stop is).
bool Debugger::debug_sweep_stopped(const json::Value& b) {
    State& u = *s_;
    const i64 thread = b["threadId"].integer(u.thread ? u.thread : 1);
    auto fail = [this, thread](const std::string& why) {
        State& v = *s_;
        v.sweep = State::kSweepNone;
        debug_gdb("enable", nullptr);
        host_.notify(why, 1);
        v.state = State::kStopped;
        v.thread = v.stopped_thread = thread;
        debug_stack();
        ++gen_;
        host_.redraw();
    };
    auto go_on = [this, thread] { s_->dap->request("continue", "{\"threadId\":" + std::to_string(thread) + "}"); };
    std::string exprs = "[";
    for (const std::string& e : u.sweep_exprs) exprs += (exprs.size() > 1 ? ", " : "") + py_str(e);
    exprs += "]";
    switch (u.sweep) {
        case State::kSweepToStart:  // (at the start: forward with the hits kept)
            u.sweep = State::kSweepForward;
            debug_gdb_python("_blit['h'] = _BlitHits(" + py_str(u.sweep_at) + ", " + exprs + ")", [fail, go_on](bool ok, const std::string& said) {
                if (!ok) return fail("gdb could not put the logpoint at the recording's start: " + said);
                go_on();
            });
            return true;
        case State::kSweepToHit:
            u.sweep = State::kSweepNth;
            debug_gdb_python("_blit['n'] = _BlitNth(" + py_str(u.sweep_at) + ", " + std::to_string(u.sweep_to) + ")", [fail, go_on](bool ok, const std::string& said) {
                if (!ok) return fail("gdb could not go to the hit: " + said);
                go_on();
            });
            return true;
        case State::kSweepForward: {  // (at the end: the hits read)
            u.sweep = State::kSweepNone;
            u.reason_next = "the recording's end";
            host_.unnotify_starting("Going through the whole recording");
            debug_gdb_python("print(json.dumps(_blit['h'].hits)); _blit['h'].delete()", [this](bool ok, const std::string& said) {
                State& v = *s_;
                debug_gdb("enable", nullptr);
                if (!ok) return host_.notify("The logpoint's hits could not be read: " + said, 1);
                const size_t open = said.find('[');
                json::Doc doc;
                if (open == std::string::npos || !doc.parse(said.substr(open))) return host_.notify("The logpoint's hits could not be read: " + trimmed(said), 1);
                v.hits.clear();
                for (json::Value row : doc.root()) {
                    std::vector<std::string> r;
                    for (json::Value c : row) r.emplace_back(c.str());
                    v.hits.push_back(std::move(r));
                }
                debug_hits_csv();
                host_.notify(v.hits_at + ": " + std::to_string(v.hits.size()) + (v.hits.size() == 1 ? " hit" : " hits") + " over the whole recording (the Debug tab's \"Logpoint hits\": Enter goes to one)");
                ++gen_;
                host_.redraw();
            });
            return false;
        }
        case State::kSweepNth:
            u.sweep = State::kSweepNone;
            u.reason_next = "hit " + std::to_string(u.sweep_to) + " of " + std::to_string(u.hits.size());
            debug_gdb_python("_blit['n'].delete()", nullptr);
            debug_gdb("enable", nullptr);
            host_.notify(u.hits_at + ": hit " + std::to_string(u.sweep_to) + " of " + std::to_string(u.hits.size()));
            return false;
        case State::kSweepNone: break;
    }
    return false;
}

// The hits as a .csv in blit's cache (the hit's number, then a column an
// expression), for the table view and its plots.
std::string Debugger::debug_hits_csv() {
    State& u = *s_;
    std::string csv = "hit";
    for (const std::string& e : u.sweep_exprs) csv += "," + csv_field(e);
    csv += "\n";
    for (size_t i = 0; i < u.hits.size(); ++i) {
        csv += std::to_string(i + 1);
        for (const std::string& c : u.hits[i]) csv += "," + csv_field(c);
        csv += "\n";
    }
    std::string err;
    const std::string dir = cache_dir() + "/hits";
    std::string name = u.hits_at;
    for (char& c : name)
        if (c == ':' || c == '/') c = '-';
    const std::string path = dir + "/" + name + ".csv";
    if (!fs_mkdirs(dir, &err) || !fs_write(path, csv, &err)) return {};
    return path;
}

// "Open the logpoint's hits as a table": the .csv, in the table view.
void Debugger::debug_hits_open() {
    if (s_->hits_at.empty()) return host_.notify("No logpoint has gone over a recording: \"Run the logpoint over the whole recording\"");
    const std::string path = debug_hits_csv();
    if (path.empty()) return host_.notify("The hits could not be written to blit's cache", 1);
    host_.open_path(path);
}

// A MATLAB run configuration debugged by MATLAB itself, in the Debug tab:
// blit's own adapter (blit --matlab-dap, matlabdap.cpp) starts MATLAB at its
// prompt, sets the breakpoints in .m files there (dbstop, with their
// conditions) and the exceptions chosen (dbstop if error, warning, naninf),
// then runs the statement; stepping is dbstep and dbcont, the stack
// dbstack's, the variables the frame's workspace, and what is evaluated is
// run in the frame chosen (dbup, dbdown).
void Debugger::debug_matlab(const BuildTask& rc) {
    State& u = *s_;
    const std::string dir = !u.cwd.empty() ? u.cwd : host_.build_root();
    for (const std::string& e : rc.env)
        if (std::ranges::find(u.env, e) == u.env.end()) u.env.push_back(e);
    if (!debug_open({}, dir, false, sh_word(program_path()) + " --matlab-dap")) return;
    std::string env = "{";
    for (const std::string& e : u.env) {
        const size_t eq = e.find('=');
        env += (env.size() > 1 ? "," : "") + json::quoted(e.substr(0, eq)) + ":" + json::quoted(eq == std::string::npos ? std::string() : e.substr(eq + 1));
    }
    // (No MATLAB here, or the project's is Octave: Octave's debugger, by the same adapter.)
    const MatlabRunner run = matlab_runner();
    const bool octave = run.octave && (rc.program == "matlab" || rc.program == matlab_program() || rc.program == run.program);
    debug_begin("launch", "{\"program\":" + json::quoted(octave ? run.program : rc.program) + ",\"statement\":" + json::quoted(matlab_statement(rc.matlab, true)) + ",\"cwd\":" + json::quoted(dir) + ",\"env\":" + env + "}}");
    u32 stops = 0;
    for (const auto& [path, lines] : u.breaks)
        if (path.ends_with(".m") && !is_remote(path))
            for (const auto& [line, b] : lines) stops += !b.off;
    host_.notify((octave ? "Octave debugs " : "MATLAB debugs ") + rc.name + (stops ? ", stopping at " + std::to_string(stops) + " breakpoint" + (stops == 1 ? "" : "s") : std::string()) +
                 ": its stack, variables and stepping in the Debug tab");
}

// A simulation debugged line by line: blit's own adapter (blit --sim-dap,
// simdap.cpp) builds it to be stopped and drives its simulator; at each stop
// it says the design's time first, and the waves as far as there.
void Debugger::debug_sim(const std::string& root, const std::string& arguments, std::function<void(u64, const std::string&, bool)> stopped) {
    State& u = *s_;
    if (u.state != State::kIdle) return host_.notify("The debugger is running a program: \"Stop debugging\" first", 1);
    u.sim_stopped = std::move(stopped);
    if (!debug_open({}, root, false, sh_word(program_path()) + " --sim-dap")) return;
    debug_begin("launch", arguments);
    if (!host_.panel_px()) host_.panel_toggle();
    host_.panel_show_debug();
}

// blit's own scripts, stopped in this process while the window goes on
// (luadebug.hpp): a session like any other to the Debug tab, but that its
// adapter is a function of blit's, asked and answering here.
void Debugger::debug_scripts(std::function<void(const json::Value&)> serve, const std::function<void(std::function<void(std::string)>)>& begun) {
    State& u = *s_;
    if (u.state != State::kIdle) debug_park();  // (beside the session under way)
    u.serve = std::move(serve), u.served = begun;
    if (!debug_open({}, {}, false)) return;
    u.name = "blit's scripts";
    u.again = [this] { host_.scripts_debug(); };
    debug_begin("attach", "{}");
}

void Debugger::debug_cell(const std::string& name, std::function<void(const json::Value&)> serve, const std::function<void(std::function<void(std::string)>)>& begun, std::function<void()> again) {
    State& u = *s_;
    if (u.state != State::kIdle) debug_park();  // (beside the session under way)
    u.serve = std::move(serve), u.served = begun;
    if (!debug_open({}, {}, false)) return;
    u.script = nullptr;
    u.python = "python3";  // (debugpy's, as Python's sessions are)
    u.name = u.cell = name;
    u.again = std::move(again);
    debug_begin("attach", "{\"justMyCode\":true,\"subProcess\":false,\"redirectOutput\":false}");
}

bool Debugger::debugging_scripts() const {
    return (s_->state != State::kIdle && s_->own_scripts()) || std::ranges::any_of(s_->others, &DebugSession::own_scripts);
}

void Debugger::debug_scripts_loading() {
    std::vector<std::string> files;
    for (const auto& [path, lines] : s_->breaks)
        if (path.ends_with(".lua") && !lines.empty()) files.push_back(path);
    for (const std::string& path : files) debug_send_breaks(path);
}

bool Debugger::debug_simulation() const { return s_->state != State::kIdle && s_->adapter.ends_with(" --sim-dap"); }

void Debugger::debug_start() {
    State& u = *s_;
    if (u.state == State::kStopped) return debug_command("continue");
    if (u.state == State::kStarting) return debug_end();  // (F5 again while it starts: called off)
    if (u.state != State::kIdle) return;
    if (u.board_waiting && (host_.flash_busy() || host_.build_first_busy())) return;  // (a board's build and flash under way: the session follows them)
    if (!u.lent.empty() && host_.flash_busy()) return;  // (a session ended for a flash begins again after it)
    // (The folder's run configurations read first, a board's among them:
    // here at once; on another machine, waited for only when nothing says
    // what to debug yet, else F5 goes on as it was.)
    if (const std::string root = host_.build_root(); !root.empty() && !host_.build_ready_for(root) && u.program.empty()) return host_.build_when_ready([this] { debug_start(); });
    // (However it is started: F5, the Debug tab's buttons, the next of a chain.)
    if (const BuildTask* rc = host_.run_config(); rc && rc->foreign && (rc->board.set || u.from.starts_with(rc->name)) && !host_.run_config_trusted()) return;
    // (One that names the file in front, as VS Code's "${file}" does: that file.)
    if (const BuildTask* rc = host_.run_config(); rc && u.from.starts_with(rc->name)) {
        host_.run_config_take();
        if (u.program.find("${file") != std::string::npos) return host_.notify(rc->name + " debugs the file in front: open one first", 1);
    }
    if (const BuildTask* rc = host_.run_config(); rc && !rc->debug.chain.empty() && u.chain_back.empty()) {
        u.chain = rc->debug.chain;
        u.chain_back = rc->name;
    }
    if (debug_board_config()) return debug_board(false);
    // (A MATLAB run configuration's: MATLAB's own debugger, not a native one's on its launcher.)
    if (const BuildTask* rc = host_.run_config(); rc && !rc->matlab.empty() && u.from.starts_with(rc->name)) return debug_matlab(*rc);
    // (A board's firmware is never debugged as a program of this machine's.)
    if (const BuildTask* rc = host_.run_config(); rc && rc->board.set && rc->debug.adapter.empty() && u.from.starts_with(rc->name)) {
        u.error = undebuggable_why(*rc);
        if (!host_.panel_px()) host_.panel_toggle();
        host_.panel_show_debug();
        ++gen_;
        host_.redraw();
        return;
    }
    // (A MATLAB file in front, and nothing chosen: MATLAB's own debugger, on
    // that file, as a run configuration of it would; never a native
    // debugger on a .m. With no MATLAB here, said so.)
    if (const Front f = host_.front(); u.program.empty() && u.from.empty() && f.file && f.ed && f.ed->path.ends_with(".m") && !is_remote(f.ed->path)) {
        std::string text;
        fs_read(f.ed->path, &text, 4096);
        if (m_file_is_matlab(std::string_view(text).substr(0, text.find('\n')))) {
            const std::string program = matlab_runner().program;
            if (program.empty()) return host_.notify("No MATLAB on this machine, and no Octave, to debug " + f.ed->path.substr(f.ed->path.find_last_of('/') + 1) + " with", 1);
            const std::string dir = f.ed->path.substr(0, f.ed->path.find_last_of('/'));
            const std::string name = f.ed->path.substr(dir.size() + 1, f.ed->path.size() - dir.size() - 3);
            BuildTask rc;
            rc.name = name + ".m";
            rc.program = program;
            std::string q = "'";
            for (const char c : dir) q += c == '\'' ? std::string("''") : std::string(1, c);
            rc.matlab = "cd(" + q + "'); " + name;
            return debug_matlab(rc);
        }
    }
    if (u.program.empty() && u.from.empty() && host_.sim_debug()) return;  // (an HDL file in front: its simulation)
    if (u.program.empty() && u.from.empty() && host_.cell_debug()) return;  // (a notebook in front: the cell at its cursor)
    if (u.program.empty() && u.from.empty() && host_.scripts_debug()) return;  // (init.lua or a plugin's file in front: blit's scripts)
    if (u.program.empty() && u.from.empty())  // (none chosen: the program the folder's build made, if it has made one)
        if (std::string made = host_.build_program(); !made.empty()) {
            u.program = std::move(made);
            u.conf = {};
        }
    if (u.program.empty()) {  // first, what to debug
        if (!host_.panel_px()) host_.panel_toggle();
        host_.panel_show_debug();
        const std::string root = host_.folder();
        std::string start = (!root.empty() ? root : host_.default_workdir()) + "/";
        start = tilde_path(start);
        choose_program(start, [this](const std::string& p) {
            s_->program = p;
            s_->from.clear();
            s_->conf = {};  // (a program of its own: the machine's debugger)
            // (Its arguments asked for once, before it runs: a test program
            // run with none fails as it starts. Enter: none.)
            host_.ask(Host::kText, "Arguments for " + p.substr(p.find_last_of('/') + 1) + " (Enter: none)", s_->args, [this](const std::string& a) {
                s_->args = a;
                debug_start();
            });
        });
        return;
    }
    // (A board's firmware, chosen as a program, the Run button on another
    // task: not debugged here either, the board's configuration said.)
    if (const BuildTask* bc = host_.board_config(); bc && bc->debug.adapter.empty() && board_preset(bc->board).empty()) {
        const std::string root = host_.build_root();
        if (!u.program.empty() && (u.program == path_in(root, bc->board.elf) || u.program == path_in(root, bc->program))) {
            u.error = undebuggable_why(*bc);
            if (!host_.panel_px()) host_.panel_toggle();
            host_.panel_show_debug();
            ++gen_;
            host_.redraw();
            return;
        }
    }
    host_.build_first("Debug", [this] { debug_launch(); });  // (the folder's build first, where it has one)
}

// A program to debug: the build's own listed first (CMake's executables,
// as made), then any file; none known, the file box at once.
void Debugger::choose_program(const std::string& start, std::function<void(const std::string&)> then) {
    std::vector<std::string> progs = host_.build_programs();
    // (A Python or JavaScript file in front: it, first.)
    if (const Front f = host_.front(); f.file && f.ed && (f.ed->path.ends_with(".py") || script_debugger_for(f.ed->path))) progs.insert(progs.begin(), full_path(f.ed->path));
    if (progs.empty()) return host_.ask(Host::kFile, "Program to debug", start, std::move(then));
    const std::string root = host_.folder();
    std::vector<std::string> items;
    for (const std::string& p : progs) items.push_back(!root.empty() && p.starts_with(root + "/") ? p.substr(root.size() + 1) : p);
    items.push_back("Another program\xE2\x80\xA6");
    host_.choose_item("Program to debug", std::move(items), [this, progs, start, then](int i) {
        if (i < 0) return;
        if (static_cast<size_t>(i) < progs.size()) return then(progs[static_cast<size_t>(i)]);
        host_.ask(Host::kFile, "Program to debug", start, then);
    });
}

void Debugger::debug_launch() {
    State& u = *s_;
    if (u.state != State::kIdle || u.program.empty()) return;  // (started meanwhile, another way)
    const BuildTask::Debug& how = u.conf;
    const bool as_module = u.program.starts_with("-m ");  // (python -m's: from the folder)
    const bool python = how.adapter == "debugpy" || (how.adapter.empty() && (u.program.ends_with(".py") || as_module || python_script(u.program)));
    // (A Python file of the project's runs from the project's folder, as
    // its relative paths mean: as other IDEs run it. A program, from its own.)
    // (A language's own debugger's runs from its package's folder.)
    const ScriptDebugger* const script = python ? nullptr : script_debugger(u.program, how.adapter);
    const std::string folder = host_.folder();
    const bool from_folder = as_module || ((python || script) && !folder.empty() && u.program.starts_with(folder + "/"));
    const std::string package = script && !is_remote(u.program) ? script->folder(u.program) : std::string();
    const std::string dir = !u.cwd.empty() ? u.cwd : !package.empty() ? package : from_folder ? (!folder.empty() ? folder : host_.default_workdir()) : parent_of(u.program);
    if (python && !host_.py_debug_ready(as_module ? dir : parent_of(u.program), [this] { debug_launch(); })) return;  // (the project's Python, and debugpy for it, first: then here, built already)
    const bool attach = how.request == "attach";
    // (Its input and output in a terminal tab: as the run configuration says,
    // else where the program reads what is typed to it.)
    const bool terminal = !attach && (how.console == "terminal" || (how.console.empty() && reads_input(u.program)));
    if (!debug_open(as_module ? std::string() : u.program, dir, python, python ? std::string() : script ? script->adapter() : how.adapter)) return;
    u.script = script;
    u.name = as_module ? trimmed(u.program.substr(3)) : base_name(u.program);
    u.again = [this] { debug_launch(); };  // (built again first by debug_restart)
    u.by_f5 = true;
    u.configured = !attach;
    u.terminal = terminal;
    u.over = how.arguments;
    u.after = how.after;
    // A terminal for it: with a debugger of the machine's here, a tab whose
    // device the program is started on (lldb's target.input-path and the
    // like, gdb's inferior-tty: lldb-dap's runInTerminal has the program
    // started by a launcher it attaches to, which macOS does not let it
    // attach to), its program a shell that holds the device open and reads
    // nothing (what is typed is the program's; Ctrl+C is not the shell's);
    // else (debugpy, another machine, a debugger of the configuration's
    // own) the debugger asked to run it in one, which it asks of blit.
    if (terminal && !python && !script && u.remote.empty() && (how.adapter.empty() || how.adapter == "lldb-dap" || how.adapter == "gdb")) {
        u.term_doc = host_.terminal(dir, "exec /bin/sh -c 'trap \"\" INT QUIT TSTP; trap \"exit 0\" TERM HUP; while :; do sleep 86400 & wait $!; done'", "Debug: " + u.name);
        u.tty = host_.term_tty(u.term_doc);
    }
    if (attach) {  // (to what the run configuration's arguments name: a process, a gdb server)
        debug_begin("attach", "{\"program\":" + json::quoted(u.there(u.program)) + ",\"cwd\":" + json::quoted(u.there(dir)) + "}");
        return;
    }
    // The program's arguments, as a shell would split them.
    std::string args = "[";
    for (const std::string& word : command_words(u.args)) args += (args.size() > 1 ? "," : "") + json::quoted(word);
    args += "]";
    if (script) {
        ScriptLaunch l{u.there(u.program), u.there(dir), args, terminal, {}};
        if (u.remote.empty()) l.runtime = script->runtime(u.program);
        return debug_begin("launch", script->launch(l));
    }
    // (A Python module, "-m pkg.mod" as the program, or a "module" of the
    // configuration's arguments: run as python -m runs it, from the folder.)
    const bool module = python && (u.program.starts_with("-m ") || how.arguments.find("\"module\"") != std::string::npos);
    const std::string what = !module ? "\"program\":" + json::quoted(u.there(u.program))
                             : u.program.starts_with("-m ") ? "\"module\":" + json::quoted(trimmed(u.program.substr(3)))
                                                            : std::string("\"module\":\"\"");
    const std::string launch = "{" + what + ",\"args\":" + args + ",\"cwd\":" + json::quoted(u.there(dir)) +
                               (python ? std::string(",\"type\":\"python\",\"request\":\"launch\",\"console\":") + (terminal ? "\"integratedTerminal\"" : "\"internalConsole\"") + ",\"justMyCode\":true" : "") +
                               "}";
    debug_begin("launch", launch);
}

// ---------------------------------------------------------------- a board

namespace {
constexpr const char* kDebugHolder = "debugger";  // (its name at the desk)
}  // namespace

// The run configuration F5 debugs as a board, through its preset
// (boarddebug.hpp): the Run button's, when its board has a preset (its own
// or its probe's) and its debug names no debugger of its own.
const BuildTask* Debugger::debug_board_config() {
    const BuildTask* c = host_.run_config();
    if (!c) {
        // (None: the board the project's own files name, a Zephyr build's or
        // a CMSIS solution's, its Flash task's; unless another program was
        // chosen to debug.)
        c = host_.board_config();
        if (!c || c->config || !(s_->program.empty() || s_->program == c->program)) return nullptr;
    }
    if (!c->board.set || !c->debug.adapter.empty() || (board_preset(c->board).empty() && !board_wants_probe(c->board))) return nullptr;
    return c;
}

// The board F5 (or attaching) debugs, and what its preset starts (`why`
// says when it cannot): false when no run configuration has a board. The
// ELF is the board's (from the folder), else what the configuration runs.
bool Debugger::debug_board_plan(bool attach, BuildTask* c, std::string* elf, BoardDebug* plan, bool under_reset, bool whole) {
    const BuildTask* found = attach ? host_.board_config() : debug_board_config();
    if (!found) return false;
    *c = *found;
    if (s_->matched) c->board = *s_->matched;
    if (under_reset) c->board.debug_under_reset = true;
    debug_board_plan_of(attach, c, elf, plan, whole);
    return true;
}

namespace {
bool rtos_or_heap(const std::string& elf) {
    std::string unread;
    const auto e = Elf::read_file(elf, &unread);
    const auto has = [&](std::string_view name) { return std::ranges::find(e->symbols(), name, &ElfSymbol::name) != e->symbols().end(); };
    return e && (rtos_in(has) || heap_in(has));
}
}  // namespace

// What a board's plan asks of its ELF and its probe, had before it is made:
// on a worker, where there is something to wait for (an ELF not read since
// it was built, the USB devices of another machine); then `go`, unless
// another session was asked for, or this one stopped, meanwhile.
void Debugger::debug_board_look(BuildTask c, std::function<void(const BuildTask&)> go) {
    State& u = *s_;
    const std::string root = host_.build_root(), elf = c.elf(root);
    const bool devices = is_remote(root) && probe_moves(c.board);
    const bool read = !is_remote(elf) && (u.board_elf.path != elf || u.board_elf.stamp != file_stamp(elf));
    if (!devices && !read) return go(c);
    u.readying = true;
    host_.job([this, ask = ++u.board_ask, c = std::move(c), go = std::move(go), root, elf, devices, read](std::stop_token) mutable -> std::function<void()> {
        if (devices) probe_locate(&c.board, root);  // (an ST-LINK V2: where it is, and its serial number now)
        State::BoardElf is{.path = elf, .stamp = read ? file_stamp(elf) : 0, .rtos_or_heap = read && rtos_or_heap(elf)};
        return [this, ask, c = std::move(c), go = std::move(go), is = std::move(is), read] {
            if (ask != s_->board_ask) return;
            s_->readying = false;
            if (read) s_->board_elf = is;
            go(c);
        };
    });
}

void Debugger::debug_board_plan_of(bool attach, BuildTask* c, std::string* elf, BoardDebug* plan, bool whole) {
    const std::string root = host_.build_root();
    if (whole || !is_remote(root)) probe_locate(&c->board, root);  // (another machine's: debug_board_look) (an ST-LINK V2: where it is, and its serial number now)
    // (The gdb server blit starts here, on a port of its own unless the
    // board names one: probe-rs's 1337, J-Link's 2331 or pyOCD's 3333 may
    // be held by a server a crashed session left, or another window's
    // board, which gdb would then reach. Its RTT and semihosting ports
    // follow it: rtt.cpp.)
    if (const std::string preset = board_preset(c->board);
        c->board.debug_port.empty() && !is_remote(root) && (preset == "probe-rs" || preset == "pyocd" || preset == "jlink" || preset == "west" || ((preset == "renode" || preset == "wokwi") && !attach)))
        if (const u16 p = free_ports(preset == "jlink" ? 3 : preset == "pyocd" ? 2 : 1)) c->board.debug_port = std::to_string(p);
    const Board& b = c->board;
    *elf = c->elf(root);
    std::string host, there;
    const bool load = flash_tool_for(b).empty() || b.debug_load;  // (no tool flashes it: gdb's load)
    const bool remote = split_remote(*elf, &host, &there);
    if (std::string& init = c->board.debug_init; !init.empty() && init[0] != '/') {  // (gdb's commands, by their path on its machine)
        const std::string full = root + "/" + init;
        std::string on, path;
        init = split_remote(full, &on, &path) ? path : full;
    }
    BoardStreams streams;  // (its RTT and semihosting, here: apprtt.cpp)
    if ((b.rtt || b.semihosting || b.swo) && !remote) streams = host_.rtt_streams(*c, *elf, board_preset(b), whole);
    // (Live watch's second connection, where it has expressions, or the
    // firmware an RTOS whose tasks, or a heap that is read through it:
    // livewatch.hpp.)
    auto has_rtos_or_heap = [&] {
        if (remote) return false;
        return s_->board_elf.path == *elf && !whole ? s_->board_elf.rtos_or_heap : rtos_or_heap(*elf);
    };
    s_->live_why.clear();
    if (!s_->live.empty() || s_->units_on || s_->regs_on.value_or(host_.registers()) || has_rtos_or_heap()) {
        if (remote) s_->live_why = "Live watch on another machine's board is not had yet";
        else board_live(&streams, board_preset(b), loopback_free_port, &s_->live_why);
    } else if (const std::string p = board_preset(b); !remote && p != "openocd" && p != "esp" && p != "qemu") {
        // (Nothing to watch live yet: why one added during the session
        // would not be read either, through this server (probe-rs's), said
        // now rather than "from the next session on".)
        BoardStreams none;
        board_live(&none, p, [] { return u16{0}; }, &s_->live_why);
    }
    // (A QEMU recording replayed: the ELF it ran, and QEMU in replay mode, which steps back.)
    if (!s_->qemu_replay.empty() && !remote) {
        const std::string& r = s_->qemu_replay;
        *elf = r + "/firmware.elf";
        streams.qemu_words += " -icount " + sh_word("shift=auto,rr=replay,rrfile=" + r + "/rec.bin,rrsnapshot=init") + " -drive " + sh_word("file=" + r + "/snap.qcow2,if=none,id=rr") + " -net none";
    }
    *plan = board_debug(b, remote ? there : *elf, attach, load, &streams);  // (as its machine has it)
    if (!remote) board_add_symbols(b, root, plan);
    // (Under QEMU: an ELF linked for another chip's memory said, which QEMU would only hang on.)
    if (plan->preset == "qemu" && !attach && !remote && s_->qemu_replay.empty())
        if (const std::string w = qemu_map_check(!b.debug_machine.empty() ? b.debug_machine : b.chip, *elf); !w.empty()) host_.notify(w, 1);
}

// "Replay a QEMU recording…": the run configuration's board, its QEMU
// started in replay mode on the recording (its log, its snapshot, the ELF
// it ran), gdb attached; gdb's reverse commands step back, as in rr's.
void Debugger::debug_qemu_replay(const std::string& dir) {
    State& u = *s_;
    if (host_.build_root().empty()) return host_.notify("Open a folder first");
    BuildTask c;
    std::string elf;
    BoardDebug plan;
    u.qemu_replay = dir;
    const bool found = debug_board_plan(false, &c, &elf, &plan);
    u.qemu_replay.clear();
    if (!found) return host_.notify("No run configuration has a board");
    if (plan.preset != "qemu") return host_.notify("A QEMU recording replays through a board whose debug preset is qemu");
    if (!plan.why.empty()) return host_.notify(plan.why, 1);
    debug_board_begin(c, plan, elf, {.replay = dir});
}

// (The tests: what F5, or attaching, would start for the board.)
std::string Debugger::debug_board_dump(bool attach) {
    BuildTask c;
    std::string elf;
    BoardDebug p;
    if (!debug_board_plan(attach, &c, &elf, &p, false, true)) return "no board";
    if (!p.why.empty()) return p.preset + ": " + p.why;
    std::string after;
    for (const std::string& a : p.after) after += (after.empty() ? "" : "; ") + a;
    return p.preset + " | " + p.shown + " | after: " + after + (p.run_to.empty() ? std::string() : " | to " + p.run_to) + (p.flash ? " | flashed first" : "") +
           (p.simulator ? " | ended with it" : "") + " | " + p.arguments;
}

// F5 on a board: built, flashed (by its flash tool, through "Flash the
// board": only if its image changed), then the session: attached, reset
// and halted, run to main. Attaching (`attach`): the running board as it
// is, nothing built, flashed or reset.
// under_reset: its probe connects, to flash it and to debug it, with the
// chip held in reset ("Debug the board, connecting under reset"), however
// long it waits for its probe first.
void Debugger::debug_board(bool attach, bool under_reset) {
    State& u = *s_;
    if (host_.build_root().empty()) return host_.notify("Open a folder first");
    if (!host_.hardware_armed(attach ? "attach to the board through its probe" : "flash and debug the board")) return;
    if (!u.looked) ++u.board_ask, u.readying = false;  // (one still being made ready: this one in its place)
    // (The last board session's gdb server still letting go of the probe:
    // Restart, or F5 just after Shift+F5. Its flash and session wait for
    // that, on a wake.)
    if (debug_board_ending()) return debug_board_free([this, attach, under_reset] { debug_board(attach, under_reset); });
    // (Its gdb server would look for the probe on the project's machine; one that is simulated runs there.)
    if (const BuildTask* found = attach ? host_.board_config() : debug_board_config();
        found && is_remote(host_.build_root()) && !is_remote(host_.boards_root()) && !board_simulated(board_preset(found->board)))
        return host_.notify("Not debugged: the board is plugged into this machine (flash = \"here\" in .blit/sync.toml), and the debugger runs on the project's. \"Flash the board\" flashes it from here", 1);
    // (A board that names no probe: the one plugged in that goes with it, looked for first.)
    if (const BuildTask* found = attach ? host_.board_config() : debug_board_config(); found && !u.matched && board_wants_probe(found->board))
        return host_.probe_match(found->board, [this, attach, under_reset](const Board* b) {
            if (!b) return;
            s_->matched = *b;
            debug_board(attach, under_reset);
            s_->matched.reset();
        });
    if (const BuildTask* found = attach ? host_.board_config() : debug_board_config(); found && !u.looked) {
        BuildTask c = *found;
        if (u.matched) c.board = *u.matched;
        return debug_board_look(std::move(c), [this, attach, under_reset](const BuildTask& looked) {
            s_->matched = looked.board;
            s_->looked = true;
            debug_board(attach, under_reset);
            s_->looked = false;
            s_->matched.reset();
        });
    }
    BuildTask c;
    std::string elf;
    BoardDebug plan;
    if (!debug_board_plan(attach, &c, &elf, &plan, under_reset)) return host_.notify("No run configuration has a board");
    if (!plan.why.empty()) {
        if (u.state == State::kIdle) u.error = plan.why;
        if (!u.chain_back.empty()) u.chain.clear(), host_.run_config_choose(std::exchange(u.chain_back, {}));  // (a chain stops here)
        if (!host_.panel_px()) host_.panel_toggle();
        host_.panel_show_debug();
        ++gen_;
        host_.redraw();
        return;
    }
    if (attach) return debug_board_begin(c, plan, elf, {.attach = true});
    const bool load = flash_tool_for(c.board).empty();
    u.board_waiting = true;
    u.waiting_device = board_simulated(plan.preset) ? DeviceId{} : board_device(c.board, device_host(host_.build_root()));
    u.error.clear();
    if (!host_.panel_px()) host_.panel_toggle();
    host_.panel_show_debug();
    const bool built = is_remote(elf) || ::access(elf.c_str(), R_OK) == 0;
    auto go = [this, c, plan, elf, built](bool well) {
        s_->board_waiting = false;
        ++gen_;
        host_.redraw();
        if (!well) return;
        if (built) return debug_board_begin(c, plan, elf, {});
        // (Its first build: planned again, now that the ELF says whether it has an RTOS.)
        debug_board_look(c, [this](const BuildTask& looked) {
            BuildTask task = looked;
            std::string made;
            BoardDebug again;
            debug_board_plan_of(false, &task, &made, &again);
            debug_board_begin(task, again, made, {});
        });
    };
    if (plan.flash && !load) host_.flash_board(go, under_reset);
    else host_.build_first("Debug", [go] { go(true); }, nullptr, [go](const std::string&) { go(false); });
    ++gen_;
    host_.redraw();
}

void Debugger::debug_board_under_reset() {
    debug_board(false, true);
}

// The board's session: its preset's debugger started and attached, with
// the configuration's own arguments laid over the preset's and its own
// commands after the preset's.
void Debugger::debug_board_begin(const BuildTask& c, const BoardDebug& planned, const std::string& elf, BoardStart start) {
    // (Gone on with after a wait: unless it was stopped, or asked for again.)
    State& u = *s_;
    if (!start.ask) start.ask = ++u.board_ask;
    if (start.ask != u.board_ask) return;
    u.readying = false;
    // (A board with RTT or semihosting: its ELF read first, on a worker, and
    // on another machine fetched, its streams made ready: apprtt.cpp.)
    if (!host_.rtt_session_ready(c, elf, planned.preset, start.ask, [this, c, planned, elf, start] { debug_board_begin(c, planned, elf, start); })) {
        u.readying = true;
        return;
    }
    // The last board session's gdb server gone first (it may hold the probe,
    // or the port): its debugger is let go of within a few seconds
    // (debug_end's grace, then a signal); this waits for it on a wake.
    if (debug_board_ending()) return debug_board_free([this, c, planned, elf, start] { debug_board_begin(c, planned, elf, start); });
    if (board_simulated(planned.preset)) return debug_board_open(c, planned, elf, start);
    // (Whoever else has the probe lets go of it, and has it back after the
    // session: an RTT server of its own, Vivado's hardware session.)
    DeviceClaim want;
    want.device = board_device(c.board, device_host(host_.build_root()));
    want.part = DevicePart::kDebug;
    want.what = "debugging " + c.name;
    want.holder = kDebugHolder;
    host_.devices().take(want, [this, c, planned, elf, start](const std::string& why) {
        if (why.empty()) return debug_board_open(c, planned, elf, start);
        s_->error = why;
        host_.notify(c.name + " cannot be debugged now: " + why, 1);
        ++gen_;
        host_.redraw();
    });
}

void Debugger::debug_board_open(const BuildTask& c, const BoardDebug& planned, const std::string& elf, BoardStart start) {
    State& u = *s_;
    const bool attach = start.attach;
    // (Its RTT and semihosting tabs, before the debugger starts: apprtt.cpp.)
    BoardDebug plan = planned;
    host_.rtt_session(c, elf, attach, &plan);
    debug_live_start(plan.streams);
    if (u.state != State::kIdle) debug_park();  // (beside the session under way)
    u.board_gone.clear();
    const std::string root = host_.build_root();
    if (!debug_open(elf, folder_in(root, c.cwd), false, plan.adapter)) return;
    u.name = c.name;
    u.board = true;
    u.hold = std::make_shared<BoardHold>(BoardHold{.key = u.next_hold++, .task = c, .elf = elf, .attach = attach, .go_on = start.go_on, .again = start.again, .device = {}});
    if (!board_simulated(plan.preset)) u.hold->device = board_device(c.board, device_host(root));
    if (!start.again) std::erase_if(u.lent, [&](const BoardHold& h) { return same_device(h.device, u.hold->device); });  // (this one instead)
    u.svd_path = c.board.svd.empty() || c.board.svd[0] == '/' ? c.board.svd : root + "/" + c.board.svd;  // (its peripherals' description)
    u.board_chip = c.board.chip;
    u.svd_no_read = c.board.svd_no_read;
    u.svd.reset(), u.svd_why.clear(), u.periph_values.clear(), u.periph_before.clear();
    u.simulator = plan.simulator;
    u.run_to = plan.run_to;
    u.elf = elf;  // (the fault report's names)
    u.again = [this, attach] { debug_board(attach); };  // (built and flashed again first, as F5 does, unless attaching)
    u.over = c.debug.arguments;
    u.after = plan.after;
    u.after.insert(u.after.end(), c.debug.after.begin(), c.debug.after.end());
    // (gdb's load writes the chip, not "Flash the board": what that
    // flashed last is no longer known to be there.)
    if (std::ranges::any_of(u.after, [](const std::string& a) { return a == "load" || a.starts_with("load "); })) host_.flash_forget();
    debug_begin("attach", plan.arguments);
    if (start.replay.empty() || u.state == State::kIdle) return;
    u.rr = true;  // (it steps back)
    u.name = c.name + " (QEMU replay)";
    u.again = [this, dir = start.replay] { debug_qemu_replay(dir); };
}

// ---- its probe, shared with whatever flashes the board (devicedesk.hpp)

std::vector<DeviceClaim> Debugger::debug_board_claims() const {
    std::vector<DeviceClaim> out;
    if (!s_) return out;
    const State& u = *s_;
    auto add = [&](const DeviceId& d, std::string what, u64 key) -> DeviceClaim& {
        DeviceClaim& c = out.emplace_back();
        c.device = d, c.part = DevicePart::kDebug, c.what = std::move(what), c.key = key;
        return c;
    };
    auto of = [&](const DebugSession& s) {
        if (s.board && s.state != State::kIdle && s.hold && !board_simulated(board_preset(s.hold->task.board))) add(s.hold->device, "debugging " + s.name, s.hold->key);
    };
    of(u);
    for (const DebugSession& s : u.others) of(s);
    if (debug_board_ending() && !u.gone_device.nothing()) add(u.gone_device, "the debug session that is ending", 0);
    if (u.board_waiting && !u.waiting_device.nothing() && (host_.flash_busy() || host_.build_first_busy())) add(u.waiting_device, "the debug session about to start", 0).waiting = true;
    return out;
}

void Debugger::debug_board_let_go(const DeviceClaim& c, std::function<void(std::string why)> gone) {
    State& u = *s_;
    if (c.key && !(u.hold && u.hold->key == c.key))
        for (size_t i = 0; i < u.others.size(); ++i)
            if (u.others[i].hold && u.others[i].hold->key == c.key) {
                debug_switch(i);
                break;
            }
    if (c.key && u.hold && u.hold->key == c.key && u.state != State::kIdle) {
        BoardHold h = *u.hold;
        h.go_on = u.state == State::kRunning;
        u.lent.push_back(std::move(h));
        debug_end();
    }
    debug_board_free([gone = std::move(gone)] { gone({}); });
}

void Debugger::debug_board_take_back(const DeviceClaim& c, const DeviceLeft& left) {
    State& u = *s_;
    const auto it = std::ranges::find(u.lent, c.key, &BoardHold::key);
    if (it == u.lent.end()) return;
    const BoardHold h = std::move(*it);
    u.lent.erase(it);
    ++gen_;
    host_.redraw();
    if (u.board_waiting && same_device(u.waiting_device, h.device)) return;  // (F5 meanwhile: that one)
    const std::string not_again = h.task.name + " is not debugged again: ";
    if (left.how == DeviceAfter::kUnknown) return host_.notify(not_again + "what is on the board now is not known", 1);
    if (!left.program.empty() && base_name(left.program) != base_name(h.elf)) return host_.notify(not_again + "the board has " + base_name(left.program) + " now", 0);
    // (The program that was there goes on as it was: attached to, not reset.)
    const bool attach = h.attach || left.how == DeviceAfter::kAsWas;
    debug_board_look(h.task, [this, not_again, attach, go_on = attach && h.go_on](const BuildTask& looked) {
        BuildTask task = looked;
        std::string elf;
        BoardDebug plan;
        debug_board_plan_of(attach, &task, &elf, &plan);
        if (!plan.why.empty()) return host_.notify(not_again + plan.why, 1);
        debug_board_begin(task, plan, elf, {.attach = attach, .again = true, .go_on = go_on});
    });
}


std::string Debugger::debug_board_name() const {
    const State& u = *s_;
    return u.board && u.state != State::kIdle ? u.name : std::string();
}

// A board's session stopped: where it stops once attached, for F5, goes on
// to main (a temporary breakpoint there; one that cannot be set leaves it
// where it is, and says why). True when the stop is passed over so.
// (Here too goes what a board's stop says besides, from the core's own
// registers: the fault report, E8.)
bool Debugger::debug_board_stopped(const json::Value& body) {
    State& u = *s_;
    if (body["reason"].str() == "attach" && u.hold && std::exchange(u.hold->go_on, false)) {  // (begun again after a Board action: it ran before)
        u.dap->request("continue", "{\"threadId\":" + std::to_string(body["threadId"].integer(1)) + "}");
        return true;
    }
    if (u.run_to.empty() || body["reason"].str() != "attach") return false;
    const std::string where = std::exchange(u.run_to, {});
    const i64 thread = body["threadId"].integer(1);
    ++u.asking;
    u.dap->request("evaluate", "{\"expression\":" + json::quoted("tbreak " + where) + ",\"context\":\"repl\"}", [this, where, thread](const Dap::Message& r) {
        State& v = *s_;
        if (v.asking) --v.asking;
        if (!v.dap) return;
        if (r.success) {
            v.dap->request("continue", "{\"threadId\":" + std::to_string(thread) + "}");
        } else {  // (stopped where it attached, as attaching would)
            v.print("tbreak " + where + ": " + why_not(r.message) + "\n");
            v.state = State::kStopped;
            v.thread = v.stopped_thread = thread;
            v.reason = "attach";
            debug_stack();
        }
        ++gen_;
        host_.redraw();
    });
    return true;
}

// ---------------------------------------------------------------- a board's fault

namespace {

// An array's elements more than this are given as rows of them, [0..99],
// [100..199], each read when it is opened (rows of rows, [0..9999], for
// more than ten thousand), as VS Code shows them: a vector of millions is
// never asked for whole.
constexpr i64 kChunk = 100;

std::vector<DebugVar> chunk_rows(i64 ref, i64 from, i64 n) {
    i64 size = kChunk;
    while ((n + size - 1) / size > kChunk) size *= kChunk;
    std::vector<DebugVar> rows;
    for (i64 at = from; at < from + n; at += size) {
        DebugVar d;
        d.chunk = at, d.chunk_count = std::min(size, from + n - at);
        d.name = "[" + std::to_string(at) + ".." + std::to_string(at + d.chunk_count - 1) + "]";
        d.ref = ref;
        rows.push_back(std::move(d));
    }
    return rows;
}

}  // namespace

// A reference's members (a scope's, a variable's), as the debugger gives
// them, in order. gdb answers for all of them or none, and one it cannot
// read (QEMU's RISC-V time and timeh registers) fails the lot: then, where
// the reference's count is known (`named`, DAP's namedVariables, or its
// elements'), they are asked for a page at a time, a page that fails in
// halves, down to each member that cannot be read, which is given as such
// (its name as the debugger's error names it, its value why).
// An array of more than kChunk elements (`indexed`) is not asked for whole:
// its named members alone (DAP's filter), then rows of its elements, each a
// range (start, count) asked for when it is opened.
void Debugger::debug_variables(i64 ref, i64 named, std::function<void(std::vector<DebugVar>)> then, i64 indexed, i64 start, i64 count) {
    State& u = *s_;
    if (!u.dap) return;
    if (start >= 0 && count > kChunk) return then(chunk_rows(ref, start, count));  // (a row of rows: nothing to ask)
    struct Read {
        std::map<i64, std::vector<DebugVar>> pages;  // (by where each starts: -1 the whole)
        u32 left = 1;
        std::function<void(std::vector<DebugVar>)> then;
        std::vector<DebugVar> after;  // (an array's rows of elements, after its named members)
    };
    struct Take {
        Debugger* app;
        std::shared_ptr<Read> r;
        i64 ref = 0, start = -1, count = 0, named = 0;
        const char* filter = nullptr;  // (DAP's: "indexed", a range of an array's elements; "named", its members)
        void ask(i64 from, i64 n) const {
            State& v = *app->s_;
            ++r->left, ++v.asking;
            v.dap->request("variables", "{\"variablesReference\":" + std::to_string(ref) + (filter ? ",\"filter\":\"" + std::string(filter) + "\"" : std::string()) +
                                            ",\"start\":" + std::to_string(from) + ",\"count\":" + std::to_string(n) + "}",
                           Take{app, r, ref, from, n, named, filter});
        }
        void operator()(const Dap::Message& m) const {
            State& v = *app->s_;
            if (v.asking) --v.asking;
            std::vector<DebugVar>& page = r->pages[start];
            if (m.success) {
                for (const json::Value x : m.body()["variables"])
                    page.push_back({std::string(x["name"].str()), std::string(x["value"].str()), std::string(x["type"].str()), x["variablesReference"].integer(),
                                    x["namedVariables"].integer(), address_of(x["memoryReference"].str()), false, x["indexedVariables"].integer(), -1, 0, std::string(x["evaluateName"].str())});
            } else if (v.dap) {
                constexpr i64 kPage = 32;
                if (start < 0 && named > 0) {  // (all at once failed: a page at a time)
                    for (i64 from = 0; from < named; from += kPage) ask(from, std::min(kPage, named - from));
                } else if (count > 1) {
                    ask(start, count / 2);
                    ask(start + count / 2, count - count / 2);
                } else if (count == 1) {  // (this one: gdb's 'Could not fetch register "time"; remote failure reply '14'')
                    const std::string& said = m.message;
                    std::string name = "[" + std::to_string(start) + "]";
                    if (const size_t q = said.find('"'); q != std::string::npos)
                        if (const size_t e = said.find('"', q + 1); e != std::string::npos && e > q + 1) name = said.substr(q + 1, e - q - 1);
                    const size_t semi = said.find("; ");
                    const std::string why = semi == std::string::npos ? std::string() : trimmed(std::string_view(said).substr(semi + 2));
                    page.push_back({name, "cannot be read" + (why.empty() ? std::string() : " (" + why + ")"), {}, 0, 0, 0, true});
                }
            }
            if (--r->left == 0) {
                std::vector<DebugVar> all;
                for (auto& [at, vars] : r->pages) all.insert(all.end(), std::make_move_iterator(vars.begin()), std::make_move_iterator(vars.end()));
                all.insert(all.end(), std::make_move_iterator(r->after.begin()), std::make_move_iterator(r->after.end()));
                r->then(std::move(all));
            }
        }
    };
    auto r = std::make_shared<Read>();
    r->then = std::move(then);
    if (start >= 0) {  // (a row of an array's elements)
        r->left = 0;
        return Take{this, r, ref, start, count, 0, "indexed"}.ask(start, count);
    }
    if (indexed > kChunk) {  // (an array's: its named members, if any, then rows of its elements)
        r->after = chunk_rows(ref, 0, indexed);
        if (named <= 0) {
            std::vector<DebugVar> rows = std::move(r->after);
            return r->then(std::move(rows));
        }
        r->left = 0;
        return Take{this, r, ref, 0, named, named, "named"}.ask(0, named);
    }
    ++u.asking;
    u.dap->request("variables", "{\"variablesReference\":" + std::to_string(ref) + "}", Take{this, r, ref, -1, 0, named > 0 ? named : indexed});
}

// The registers of a frame, as its Registers scope has them (gdb's, a list;
// lldb-dap's, in groups, each opened), by their names in lower case; those
// that cannot be read left out.
void Debugger::debug_registers(i64 frame, std::function<void(std::map<std::string, u64, std::less<>>)> then) {
    State& u = *s_;
    if (!u.dap) return;
    struct Read {
        std::map<std::string, u64, std::less<>> regs;
        u32 left = 1;  // (lists to come: the scope's, then each group's)
        std::function<void(std::map<std::string, u64, std::less<>>)> then;
        std::function<void(std::vector<DebugVar>)> take;
    };
    auto r = std::make_shared<Read>();
    r->then = std::move(then);
    // (Each list taken: its numbers, its groups asked for in turn. The
    // function is the Read's, let go of with the last list.)
    r->take = [this, r](std::vector<DebugVar> vars) {
        for (DebugVar& x : vars) {
            for (char& c : x.name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            u64 n = 0;
            if (x.unreadable) continue;
            if (register_value(x.value, &n)) r->regs.try_emplace(std::move(x.name), n);
            else if (x.value.empty() && x.ref > 0 && s_->dap) ++r->left, debug_variables(x.ref, x.named, r->take);  // (a group of them: lldb-dap's; not a vector register's members)
        }
        if (--r->left == 0) {
            r->then(std::move(r->regs));
            r->take = nullptr;
        }
    };
    ++u.asking;
    u.dap->request("scopes", "{\"frameId\":" + std::to_string(frame) + "}", [this, r](const Dap::Message& m) {
        State& v = *s_;
        if (v.asking) --v.asking;
        i64 ref = 0, named = 0;
        for (const json::Value s : m.success ? m.body()["scopes"] : json::Value())
            if (s["presentationHint"].str() == "registers" || s["name"].str().find("Register") != std::string_view::npos)
                ref = s["variablesReference"].integer(), named = s["namedVariables"].integer();
        if (!ref || !v.dap) {
            r->take = nullptr;
            return r->then({});
        }
        debug_variables(ref, named, r->take);
    });
}

// Words of memory (little-endian, as each of the three cores is), -1 for
// each that could not be read.
void Debugger::debug_read_words(u64 addr, u32 count, std::function<void(std::vector<i64>)> then) {
    State& u = *s_;
    if (!u.dap) return;
    ++u.asking;
    u.dap->request("readMemory", "{\"memoryReference\":" + json::quoted(hex_u64(addr)) + ",\"count\":" + std::to_string(count * 4) + "}", [this, addr, count, then](const Dap::Message& m) {
        State& v = *s_;
        if (v.asking) --v.asking;
        std::vector<i32> bytes(static_cast<size_t>(count) * 4, -1);
        if (m.success) memory_take(bytes, addr, m, 0, bytes.size());
        std::vector<i64> words(count, -1);
        for (u32 i = 0; i < count; ++i) {
            const i32* b = &bytes[static_cast<size_t>(i) * 4];
            if (b[0] >= 0 && b[1] >= 0 && b[2] >= 0 && b[3] >= 0) words[i] = static_cast<i64>(static_cast<u32>(b[0]) | static_cast<u32>(b[1]) << 8 | static_cast<u32>(b[2]) << 16 | static_cast<u32>(b[3]) << 24);
        }
        then(std::move(words));
    });
}

bool Debugger::debug_board_stopped() const { return s_->dap && s_->board && s_->state == State::kStopped; }
std::string Debugger::debug_fault_title() const { return s_->fault && s_->state == State::kStopped ? s_->fault->title : std::string(); }

// Bytes read in pieces of 4 KB, one after the other, until all are or one
// cannot be.
void Debugger::debug_read_bytes(u64 addr, u64 len, std::function<void(std::string, u64)> then) {
    // (Each piece's answer holds the step on; the step holds itself weakly: nothing left once it is done.)
    auto got = std::make_shared<std::string>();
    auto step = std::make_shared<std::function<void()>>();
    *step = [this, addr, len, got, self = std::weak_ptr<std::function<void()>>(step), then] {
        State& u = *s_;
        const u64 at = got->size();
        if (at >= len || !u.dap || u.state != State::kStopped) return then(*got, got->size());
        const u64 n = std::min<u64>(4096, len - at);
        ++u.asking;
        u.dap->request("readMemory", "{\"memoryReference\":" + json::quoted(hex_u64(addr + at)) + ",\"count\":" + std::to_string(n) + "}",
                       [this, addr, at, n, got, next = self.lock(), then](const Dap::Message& m) {
                           State& v = *s_;
                           if (v.asking) --v.asking;
                           std::vector<i32> bytes(n, -1);
                           if (m.success) memory_take(bytes, addr + at, m, 0, n);
                           for (const i32 b : bytes) {
                               if (b < 0) return then(*got, got->size());
                               got->push_back(static_cast<char>(b));
                           }
                           if (next) (*next)();
                       });
    };
    (*step)();
}

void Debugger::debug_write_bytes(u64 addr, const std::string& bytes, std::function<void(bool)> then) {
    State& u = *s_;
    if (!u.dap || u.state != State::kStopped) return then(false);
    ++u.asking;
    u.dap->request("writeMemory", "{\"memoryReference\":" + json::quoted(hex_u64(addr)) + ",\"data\":" + json::quoted(to_base64(bytes)) + "}", [this, then](const Dap::Message& m) {
        State& v = *s_;
        if (v.asking) --v.asking;
        then(m.success);
    });
}

// The vector registers of the frame chosen, as the target has them (vecregs.hpp).
void Debugger::debug_vector_registers(std::function<void(VecRegs, std::string)> then) {
    State& u = *s_;
    if (!u.dap || !u.compiled()) return then({}, "The vector registers are a native program's (gdb's or lldb's): none is being debugged");
    if (u.state != State::kStopped) return then({}, "The program is running: its registers are read when it stops");
    if (u.gdb)
        return debug_repl("python exec(" + json::quoted(vec_gdb_python()) + ")", [then](bool, const std::string& said) {
            VecRegs r;
            std::string why;
            vec_read_gdb(said, &r, &why);
            then(std::move(r), why);
        });
    debug_repl(kVecLldbHex, [this, then](bool, const std::string& hex) {
        debug_repl(kVecLldbBytes, [this, then, hex](bool, const std::string& bytes) {
            debug_repl(kVecLldbAll, [then, hex, bytes](bool, const std::string& all) {
                VecRegs r;
                std::string why;
                vec_read_lldb(all, hex, bytes, &r, &why);
                then(std::move(r), why);
            });
        });
    });
}

std::string Debugger::debug_where() const {
    const State& u = *s_;
    if (!u.dap || u.state != State::kStopped) return {};
    std::string s = u.frame < u.frames.size() ? display_name(u.frames[u.frame].name) : std::string();
    if (u.threads.size() > 1)  // (which of them, by the name the panel has for it)
        for (const State::Thread& t : u.threads)
            if (t.id == u.thread) s += (s.empty() ? "" : ", ") + (t.name.empty() ? "thread " + std::to_string(t.id) : t.name);
    return s;
}
std::string Debugger::debug_where_key() const {
    const State& u = *s_;
    return u.dap && u.state == State::kStopped && !u.frames.empty() ? std::to_string(u.thread) + "/" + std::to_string(u.frame) : std::string();
}

// What the logpoints have said (logpoints.hpp).
const LogBook& Debugger::debug_logs() const { return s_->logs; }
void Debugger::debug_logs_clear() { s_->logs.clear(); }

// ---- the order threads take locks in (lockorder.hpp)

// The session told to record it, if that is on: as it begins, or at a stop.
void Debugger::debug_locks_begin() {
    State& u = *s_;
    if (!u.lock_record || u.locks || !u.locks_why.empty() || !u.dap || !u.compiled() || u.board || u.core || u.rr) return;
    u.lock_feed = {};
    u.locks_shown = u.locks = std::make_shared<LockRecord>();
    const bool launched = u.how == "launch" && u.state != State::kStopped;
    u.locks_wait = launched && !u.gdb;
    for (const std::string& c : lock_start_commands(u.gdb, launched))
        u.dap->request("evaluate", "{\"expression\":" + json::quoted(c) + ",\"context\":\"repl\"}", [this, of = std::weak_ptr<LockRecord>(u.locks)](const Dap::Message& m) {
            State& v = *s_;
            if (m.success || of.expired() || v.locks != of.lock()) return;
            v.locks_why = why_not(m.message);
            host_.notify("The locks cannot be recorded: " + v.locks_why, 1);
        });
}

// Its breakpoints taken back, at a stop; the record stays to be looked at.
void Debugger::debug_locks_end() {
    State& u = *s_;
    if (!u.dap || !u.locks) return;
    for (const std::string& c : lock_stop_commands(u.gdb)) u.dap->request("evaluate", "{\"expression\":" + json::quoted(c) + ",\"context\":\"repl\"}");
    u.locks.reset();
}

bool Debugger::debug_locks_recording() const { return s_->lock_record; }

void Debugger::debug_locks_record(bool on) {
    State& u = *s_;
    u.lock_record = on;
    const auto each = [this, on] {
        State& v = *s_;
        if (!v.dap) return;
        if (on) {
            v.locks_why.clear();
            if (v.state == State::kStopped) debug_locks_begin();
        } else if (v.state == State::kStopped) {
            debug_locks_end();  // (else at its next stop: a running program's debugger takes no commands)
        }
    };
    each();
    debug_each_other(each);
}

std::shared_ptr<const LockRecord> Debugger::debug_locks(std::string* state) const {
    const State& u = *s_;
    const std::shared_ptr<const LockRecord> shown = u.locks ? u.locks : u.locks_shown;
    if (state) {
        const bool live = u.dap && u.locks;
        *state = !u.locks_why.empty() ? "Not recorded: " + u.locks_why
                 : u.dap && (u.board || !u.compiled()) ? std::string("The locks of a board's program, or of one that is not native, are not recorded.")
                 : live && u.state == State::kStopped ? std::string("As it is at this stop.")
                 : live ? std::string("The program is running: this is made again when it stops.")
                 : shown ? std::string(u.dap ? "Recording is off: this is what was recorded before." : "The program has ended.")
                         : std::string();
    }
    return shown;
}

void Debugger::debug_repl(const std::string& line, std::function<void(bool, std::string)> then, bool framed) {
    State& u = *s_;
    if (!u.dap || u.state != State::kStopped) return then(false, "No session is stopped");
    const std::string frame = framed && u.frame < u.frames.size() ? ",\"frameId\":" + std::to_string(u.frames[u.frame].id) : std::string();
    ++u.asking;
    u.dap->request("evaluate", "{\"expression\":" + json::quoted(line) + frame + ",\"context\":\"repl\"}", [this, then](const Dap::Message& m) {
        State& v = *s_;
        if (v.asking) --v.asking;
        then(m.success, m.success ? std::string(m.body()["result"].str()) : why_not(m.message));
    });
}

// A board's stop: whether it is at a fault, and what the fault says
// (fault.hpp), read step by step: the innermost frame's registers say
// which core it is and whether to read on; for Cortex-M the exception's
// frame (its SP, where the debugger unwound through it), CPUID and the
// fault status registers, then the stacked frame; for RISC-V and Xtensa,
// ESP-IDF's panic frame where its panic handler is on the stack. Then the
// addresses are named from the ELF, off the main thread, and the report
// made (debug_fault_take). Each step drops what is from before the last stop.
void Debugger::debug_fault_look() {
    State& u = *s_;
    u.fault_clear();
    const u64 gen = u.fault_gen;
    u.fault_looked = true;
    if (!u.dap || u.frames.empty()) return;
    if (u.dump) return debug_fault_names(dump_addresses(*u.dump));
    FaultFacts& f = u.fault_facts;
    std::vector<i64> ids;
    for (const State::Frame& fr : u.frames) f.frames.push_back(fr.name), f.ips.push_back(fr.ip), ids.push_back(fr.id);
    f.user_break = u.at_break;
    u.fault_busy = true;
    debug_registers(ids[0], [this, gen, ids](std::map<std::string, u64, std::less<>> regs) {
        State& v = *s_;
        if (gen != v.fault_gen) return;
        FaultFacts& g = v.fault_facts;
        g.regs = std::move(regs);
        g.arch = fault_arch(g);
        if (g.arch != FaultFacts::kUnknown) v.board_arch = g.arch;  // (the core, for the Peripherals tab's Core group)
        if (g.arch == FaultFacts::kCortexM) {
            if (!fault_cm_maybe(g)) return debug_fault_done(gen);
            const int k = fault_cm_exc_frame(g);
            if (k <= 0) return debug_fault_cm(gen);
            debug_registers(ids[static_cast<size_t>(k)], [this, gen](std::map<std::string, u64, std::less<>> r) {
                State& w = *s_;
                if (gen != w.fault_gen) return;
                if (const auto sp = r.find("sp"); sp != r.end()) w.fault_facts.exc_sp = sp->second & 0xFFFFFFFFu, w.fault_facts.exc_sp_known = true;
                debug_fault_cm(gen);
            });
            return;
        }
        if (g.arch == FaultFacts::kRiscV || g.arch == FaultFacts::kXtensa) {
            // ESP-IDF's panic handler on the stack: its argument `frame` is the exception's frame.
            for (size_t i = 0; i < g.frames.size(); ++i) {
                bool pseudo = false;
                if (!fault_panic_function(g.frames[i], &pseudo)) continue;
                g.pseudo = pseudo;
                g.in_panic = true;
                ++v.asking;
                v.dap->request("evaluate", "{\"expression\":\"frame\",\"frameId\":" + std::to_string(ids[i]) + ",\"context\":\"watch\"}", [this, gen](const Dap::Message& m) {
                    State& w = *s_;
                    if (w.asking) --w.asking;
                    if (gen != w.fault_gen) return;
                    const std::string_view result = m.body()["result"].str();
                    const size_t x = result.find("0x");
                    const u64 at = m.success && x != std::string_view::npos ? address_of(result.substr(x)) : 0;
                    if (!at) return debug_fault_done(gen);
                    w.fault_facts.panic_frame = at;
                    debug_read_words(at, fault_panic_words(w.fault_facts.arch), [this, gen](std::vector<i64> words) {
                        State& y = *s_;
                        if (gen != y.fault_gen) return;
                        y.fault_facts.panic_words = std::move(words);
                        debug_fault_done(gen);
                    });
                });
                return;
            }
        }
        debug_fault_done(gen);
    });
}

// Cortex-M's reads: CPUID; where it has them, the status registers from
// SHCSR to ID_PFR1, SFSR and SFAR with the Security Extension, ACTLR on a
// Cortex-M3 or M4; then the stacked frame, where EXC_RETURN says it is.
void Debugger::debug_fault_cm(u64 gen) {
    debug_read_words(0xE000ED00, 1, [this, gen](std::vector<i64> cpuid) {
        State& v = *s_;
        if (gen != v.fault_gen) return;
        FaultFacts& f = v.fault_facts;
        f.scb.assign(18, -1);  // (0xE000ED00 to ID_PFR1, 0xE000ED44)
        f.scb[0] = cpuid[0];
        auto stacked = [this, gen] {
            State& w = *s_;
            if (gen != w.fault_gen) return;
            u64 r0 = 0;
            bool exact = true;
            if (!fault_cm_frame_at(w.fault_facts, &r0, &exact)) return debug_fault_done(gen);
            debug_read_words(r0, 8, [this, gen](std::vector<i64> words) {
                State& y = *s_;
                if (gen != y.fault_gen) return;
                y.fault_facts.stacked = std::move(words);
                debug_fault_done(gen);
            });
        };
        if (cpuid[0] < 0 || !fault_cm_has_status(static_cast<u32>(cpuid[0]))) return stacked();
        debug_read_words(0xE000ED24, 9, [this, gen, stacked](std::vector<i64> words) {
            State& w = *s_;
            if (gen != w.fault_gen) return;
            FaultFacts& g = w.fault_facts;
            for (size_t i = 0; i < words.size(); ++i) g.scb[9 + i] = words[i];
            const u32 id = static_cast<u32>(g.scb[0]);
            auto actlr = [this, gen, id, stacked] {
                if (!fault_cm_has_disdefwbuf(id)) return stacked();
                debug_read_words(0xE000E008, 1, [this, gen, stacked](std::vector<i64> a) {
                    if (gen != s_->fault_gen) return;
                    s_->fault_facts.actlr = a[0];
                    stacked();
                });
            };
            if (g.scb[17] < 0 || !fault_cm_has_security(id, static_cast<u32>(g.scb[17]))) return actlr();
            debug_read_words(0xE000EDE4, 2, [this, gen, actlr](std::vector<i64> s) {
                if (gen != s_->fault_gen) return;
                s_->fault_facts.sfsr = s[0], s_->fault_facts.sfar = s[1];
                actlr();
            });
        });
    });
}

// All is read: the addresses the report names, looked up in the ELF on a
// thread of its own (a large ELF, or one on another machine, takes a
// while); a stop that is plainly no fault needs none.
void Debugger::debug_fault_done(u64 gen) {
    State& u = *s_;
    if (gen != u.fault_gen) return;
    const FaultFacts& f = u.fault_facts;
    const std::vector<u64> addrs = fault_addresses(f);
    // (RISC-V's needs the names to say whether it is in the trap handler at all; the others' do not.)
    const bool maybe = f.arch == FaultFacts::kRiscV || fault_report(f, {}).fault;
    // (A fault: the task that was running asked of the kernel first, for the report's top line.)
    if (maybe && !u.fault_task_asked && u.dap && !u.frames.empty()) {
        u.fault_task_asked = true;
        return debug_fault_task(gen, 0);
    }
    debug_fault_names(maybe ? addrs : std::vector<u64>{});
}
// The report's addresses named from the ELF, on a thread; then the report.
void Debugger::debug_fault_names(const std::vector<u64>& addrs) {
    State& u = *s_;
    u.fault_busy = true;
    auto job = std::make_shared<DebugSession::FaultNames>();
    u.fault_names = job;
    if (addrs.empty() || u.elf.empty()) {
        job->done = true;
        return debug_fault_take();
    }
    thread_start([job, elf = u.elf, addrs] {
        std::string why;
        std::map<u64, SourceFrame> where;
        if (const std::shared_ptr<const AddrSource> src = elf_source(elf, &why))
            for (const u64 a : addrs)
                if (std::vector<SourceFrame> frames = src->lookup(a); !frames.empty()) where[a] = std::move(frames.front());
        job->where = std::move(where);
        job->done = true;
        wake();
    }).detach();
}

// The running task's name, by each kernel's current-task pointer in turn
// (FreeRTOS's, its SMP build's, Zephyr's, ThreadX's): the first that
// evaluates is it; none, and the report names no task.
void Debugger::debug_fault_task(u64 gen, size_t i) {
    static constexpr const char* kExprs[] = {"pxCurrentTCB->pcTaskName", "pxCurrentTCBs[0]->pcTaskName", "_kernel.cpus[0].current->name",
                                             "_tx_thread_current_ptr->tx_thread_name"};
    State& u = *s_;
    if (gen != u.fault_gen) return;
    if (i >= std::size(kExprs) || !u.dap || u.frames.empty()) return debug_fault_done(gen);
    ++u.asking;
    u.dap->request("evaluate", "{\"expression\":" + json::quoted(kExprs[i]) + ",\"frameId\":" + std::to_string(u.frames[0].id) + ",\"context\":\"watch\"}",
                   [this, gen, i](const Dap::Message& m) {
                       State& v = *s_;
                       if (v.asking) --v.asking;
                       if (gen != v.fault_gen) return;
                       // (gdb's: "sampler", '\000' <repeats 7 times>; or 0x20000a10 "producer")
                       const std::string_view r = m.success ? m.body()["result"].str() : std::string_view();
                       const size_t open = r.find('"');
                       if (open == std::string_view::npos) return debug_fault_task(gen, i + 1);
                       const size_t end = r.find_first_of("\"\\", open + 1);
                       const std::string name(r.substr(open + 1, end == std::string_view::npos ? std::string_view::npos : end - open - 1));
                       if (name.empty()) return debug_fault_task(gen, i + 1);
                       v.fault_facts.task = name;
                       debug_fault_done(gen);
                   });
}

// The names come: the report made, shown in the Debug tab (and in its own
// tab, where that is open).
void Debugger::debug_fault_take() {
    State& u = *s_;
    if (!u.fault_names || !u.fault_names->done) return;
    u.fault_where = std::move(u.fault_names->where);
    u.fault_names.reset();
    FaultReport r = u.dump ? dump_report(*u.dump, u.fault_where) : fault_report(u.fault_facts, u.fault_where);
    u.fault = r.fault ? std::make_shared<const FaultReport>(std::move(r)) : nullptr;
    u.fault_busy = false;
    if (!u.background) debug_fault_fill(true);
    // (The editor at the line that faulted, not in the handler's spin loop
    // where the core stopped: gdb's unwind through a trap may not reach it.)
    if (u.fault && u.fault->pc && !u.background && !u.dump)  // (a dump's innermost frame is where it faulted)
        if (const auto it = u.fault_where.find(u.fault->pc & 0xFFFFFFFFu); it != u.fault_where.end() && !it->second.path.empty())
            host_.open_at(u.remote.empty() ? it->second.path : u.here(it->second.path), it->second.line ? it->second.line - 1 : 0, false, true);
    ++gen_;
    host_.redraw();
}

// "Show the fault report": the report, wide, in a tab of its own.
void Debugger::debug_fault_open() {
    State& u = *s_;
    if (!u.fault) return host_.notify("Not stopped at a fault");
    host_.tab(u.fault_doc, "Fault report", true);
    debug_fault_fill(true);
}

// The program asked to pause. One just attached to may not be running yet for
// the debugger, which refuses then: asked again in a moment, a few times.
void Debugger::debug_pause_ask() {
    State& u = *s_;
    u.pause_again_ns = 0;
    u.dap->request("pause", "{\"threadId\":" + std::to_string(u.thread ? u.thread : 1) + "}", [this](const Dap::Message& m) {
        State& v = *s_;
        if (m.success || v.state != State::kRunning) return;
        if (v.pause_tries-- <= 0) {
            v.pause_ns = 0;
            return host_.notify((v.name.empty() ? std::string("The program") : v.name) + " cannot be paused: " + (m.message.empty() ? std::string("the debugger said no") : m.message), 1);
        }
        constexpr u32 kAgainMs = 200;
        v.pause_again_ns = now_ns() + u64{kAgainMs} * 1'000'000;
        SDL_AddTimer(kAgainMs + 10, [](void*, SDL_TimerID, Uint32) -> Uint32 {
            post_wake(Wake::kDebug);
            return 0;
        }, nullptr);
    });
}

// A pause asked for that has not stopped the program after a while (rocgdb
// stopping a GPU's waves, or stuck in the driver): what it was still asked
// is given up where the adapter can (DAP's cancel), and whether to end the
// debugger asked; its log says what it was doing.
void Debugger::debug_pause_overdue() {
    State& u = *s_;
    if (!u.pause_ns || !u.dap || u.state != State::kRunning || now_ns() - u.pause_ns < pause_wait_ns()) return;
    u.pause_ns = 0;
    const size_t cancelled = u.can_cancel ? u.dap->cancel_open() : 0;
    const std::string who = u.gpu ? std::string(u.gpu->name) : u.gdb ? "gdb" : "The debugger";
    const std::string why = who + " has not paused after " + std::to_string((pause_wait_ns() + 500'000'000) / 1'000'000'000) + " s" +
                            (cancelled ? " (" + std::to_string(cancelled) + (cancelled == 1 ? " request" : " requests") + " it had not answered given up)" : "");
    host_.notify(why, 1);
    host_.choose_item(why, {"End the debugger", "Keep waiting", "Show the debugger's log"}, [this](int i) {
        if (i == 0) debug_end();
        else if (i == 2) debug_log_open();
        else if (i == 1 && s_->dap && s_->state == State::kRunning) s_->pause_ns = now_ns() - pause_wait_ns() / 2;  // (asked again in a while)
        if (i == 1)
            SDL_AddTimer(static_cast<Uint32>(pause_wait_ns() / 2'000'000 + 50), [](void*, SDL_TimerID, Uint32) -> Uint32 {
                post_wake(Wake::kDebug);
                return 0;
            }, nullptr);
    });
}

// A request the debugger has not answered after as long as a pause is
// waited for, while the program is stopped (a stack, the variables, an
// evaluation: a debuginfod download that takes long, a debugger broken
// halfway through an answer): said, and asked about as an overdue pause is.
void Debugger::debug_request_overdue() {
    State& u = *s_;
    std::string command;
    i64 seq = 0;
    if (!u.dap || u.state != State::kStopped || !u.dap->overdue(&command, &seq) || seq == u.overdue_seq) return;
    u.overdue_seq = seq;
    const std::string who = u.gpu ? std::string(u.gpu->name) : u.gdb ? "gdb" : u.used.empty() ? "The debugger" : u.used;
    const std::string why = who + " has not answered " + command + " after " + std::to_string((pause_wait_ns() + 500'000'000) / 1'000'000'000) + " s";
    u.print_style = 2;
    u.print("[" + why + "]\n");  // (in the Debug tab's output too, where an empty stack or variables would say nothing)
    u.print_style = 0;
    host_.notify(why, 1);
    host_.choose_item(why, {"Keep waiting", "End the debugger", "Show the debugger's log"}, [this](int i) {
        if (i == 1) debug_end();
        else if (i == 2) debug_log_open();
    });
    ++gen_;
    host_.redraw();
}

// "Stop when a HIP or CUDA call fails" (rocgdb's `catch hiperr`, cuda-gdb's
// api_failures), on by default: turned on during a session it is set at
// once; off, from the next one.
void Debugger::debug_toggle_gpu_errors() {
    catch_gpu_ = !catch_gpu_;
    State& u = *s_;
    const bool now = u.dap && u.gpu;
    if (catch_gpu_ && now) u.dap->request("evaluate", "{\"expression\":" + json::quoted(u.gpu->stop_at_errors) + ",\"context\":\"repl\"}");
    const std::string call = "A " + (now ? std::string(u.gpu->api) : gpu_debugger_apis()) + " call that fails ";
    host_.notify(catch_gpu_ ? call + "stops the program" + (now ? " (" + std::string(u.gpu->name) + "'s " + std::string(u.gpu->stop_at_errors) + ")" : "")
                            : call + "no longer stops the program" + (now ? ", from the next session" : ""));
}

// "Show the GPU's waves": its waves grouped by dispatch, kernel and
// place, with their counts, the one that stopped first; kept up to date at
// each stop while the tab is open. Enter on a wave (or a group: its first)
// makes it the current thread; / keeps only the waves whose work-group has
// what is typed in it.
void Debugger::debug_waves_open() {
    State& u = *s_;
    if (!u.dap || !u.gpu) return host_.notify(not_gpu());
    const std::string title = "GPU " + std::string(u.words().waves);
    host_.tab(u.waves_doc, title.c_str(), true);
    if (u.wave_list.empty() && u.state == State::kStopped) debug_name_waves();
    debug_waves_fill();
}

void Debugger::debug_waves_fill() {
    State& u = *s_;
    if (!u.waves_doc || !host_.editor_of(u.waves_doc)) {
        u.waves_doc = 0;  // (closed)
        return;
    }
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    i64 at = 0;
    if (u.wave_list.empty()) {
        const std::string waves(u.words().waves);
        text = u.state == State::kStopped ? "No GPU " + waves + " (none is running, or " + (u.gpu ? std::string(u.gpu->name) : "the debugger") + " has not said yet)" : "The program is running: its " + waves + " are listed when it stops";
        off = {0}, style = {4};
        u.waves_threads.assign(1, 0);
    } else {
        std::string root = host_.build_root(), host, there;
        if (split_remote(root, &host, &there)) root = there;  // (the debugger's paths are its machine's)
        text = gpu_waves_text(u.wave_list, u.waves_filter, &u.waves_threads, root, u.words());
        // The current wave's lanes, under the heading: lit where exec has them, the current one's in the accent.
        u.lanes_line = ~0ull;
        const auto cur = std::ranges::find_if(u.wave_list, [&](const GpuWave& g) { return g.thread == u.thread; });
        if (cur != u.wave_list.end() && u.state == State::kStopped) {
            if (u.lane_for != u.thread) debug_lanes_ask();
            std::string row = "Lanes of " + cur->group + "/" + std::to_string(cur->index) + ": ";
            if (u.lane_for == u.thread && u.lane.count > 0) {
                u.lanes_col = static_cast<u64>(row.size());
                row += gpu_lane_cells(u.lane.exec, static_cast<int>(u.lane.count), &u.lane_at);
                row += "  lane " + std::to_string(u.lane.current) + " of " + std::to_string(u.lane.count) + " \xC2\xB7 " +
                       (u.lane.exception.empty() ? std::string() : u.lane.exception + " in lane " + std::to_string(u.lane.fault) + " \xC2\xB7 ") + "Enter on a lane: that lane";
            } else {
                row += "\xE2\x80\xA6";
            }
            const size_t nl = text.find('\n');
            text.insert(nl == std::string::npos ? text.size() : nl, "\n" + row);
            u.waves_threads.insert(u.waves_threads.begin() + 1, 0);
            u.lanes_line = 1;
        }
        // (The heading and each group's line in the accent, each place's quieter, the waves plain.)
        for (size_t p = 0, line = 0; p <= text.size(); ++line) {
            size_t nl = text.find('\n', p);
            if (nl == std::string::npos) nl = text.size();
            const std::string_view l = std::string_view(text).substr(p, nl - p);
            off.push_back(static_cast<u32>(p));
            style.push_back(line == 0 || (!l.empty() && l[0] != ' ' && line != u.lanes_line && !l.starts_with("only ") && l[0] != '(') ? 3 : l.starts_with("  ") && !l.starts_with("    ") && !l.starts_with("  \xE2\x96\xB6") ? 4 : 0);
            if (l.starts_with("  \xE2\x96\xB6")) at = static_cast<i64>(line);
            if (line == u.lanes_line && u.lane_for == u.thread && u.lane.current >= 0) {
                // (The current lane's cell in the accent, the inactive ones muted.)
                style.back() = 0;
                size_t b = p + u.lanes_col;
                for (size_t c = 0; c < u.lane_at.size() && b < nl; ++c) {
                    const size_t len = static_cast<unsigned char>(text[b]) >= 0xE0 ? 3 : static_cast<unsigned char>(text[b]) >= 0xC0 ? 2 : 1;
                    off.push_back(static_cast<u32>(b));
                    style.push_back(u.lane_at[c] == u.lane.current ? 3 : u.lane_at[c] >= 0 && !((u.lane.exec >> u.lane_at[c]) & 1) ? 4 : 0);
                    b += len;
                }
                off.push_back(static_cast<u32>(b));
                style.push_back(4);
            }
            p = nl + 1;
        }
    }
    const bool lanes = !u.wave_list.empty() && u.lanes_line != ~0ull && u.lane_for == u.thread && u.lane.count > 0;
    host_.tab_fill(u.waves_doc, std::move(text), std::move(off), std::move(style), at, 0, false);
    host_.tab_lanes(u.waves_doc, lanes ? u.lanes_line : ~0ull, lanes ? static_cast<int>(u.lane.current) : -1);
}

// Commands for the GPU's debugger asked in turn, and what each said, once
// all have.
void Debugger::debug_gpu_ask(const std::vector<std::string>& lines, std::function<void(std::vector<std::string>)> then) {
    struct Said {
        std::vector<std::string> said;
        size_t left;
    };
    auto all = std::make_shared<Said>(Said{std::vector<std::string>(lines.size()), lines.size()});
    for (size_t i = 0; i < lines.size(); ++i)
        debug_repl(lines[i], [all, i, then](bool ok, const std::string& said) {
            if (ok) all->said[i] = said;
            if (--all->left == 0) then(std::move(all->said));
        }, s_->gpu->framed);
}

// The wave shown (the current thread's; none where it is not one), chosen
// in the debugger, with its lane `lane` (-1: the one it is on).
std::string Debugger::debug_gpu_choose(int lane) const {
    const State& u = *s_;
    const auto w = std::ranges::find(u.wave_list, u.thread, &GpuWave::thread);
    return u.gpu && w != u.wave_list.end() ? u.gpu->choose(*w, lane) : std::string();
}

// The current wave's lanes: which are on, how many, which is chosen, and
// what went wrong in one.
void Debugger::debug_lanes_ask() {
    State& u = *s_;
    if (u.lane_asking || !u.dap || !u.gpu) return;
    u.lane_asking = true;
    std::vector<std::string> lines = u.gpu->lanes;
    if (std::string wave = debug_gpu_choose(-1); !wave.empty()) lines.insert(lines.begin(), std::move(wave));
    debug_gpu_ask(lines, [this, thread = u.thread](std::vector<std::string> said) {
        State& v = *s_;
        v.lane_asking = false;
        if (v.thread != thread || !v.gpu) return;  // (another chosen meanwhile)
        v.lane_for = thread;
        v.lane = v.gpu->read_lanes(std::span(said).last(v.gpu->lanes.size()));
        if (!v.lane.exception.empty() && v.thread == v.stopped_thread && v.reason.find(v.lane.exception) == std::string::npos) {
            if (v.reason == "attach") v.reason.clear();  // (a core dump opened: not why it stopped)
            v.reason += (v.reason.empty() ? "" : ": ") + v.lane.exception + " in lane " + std::to_string(v.lane.fault);  // (gdb's stop says only "signal")
            ++gen_;
        }
        if (v.waves_doc) debug_waves_fill();
        if (v.vregs_doc) debug_vregs_fill();
        if (v.lanevals_doc && v.lanevals_for != thread) debug_lanevals_fill();
        host_.redraw();  // (the status bar's lane)
    });
}

// "Show the GPU's vector registers": the current wave's vector registers as
// rows, its lanes as columns (hex; f: as floats, x: hex again), exec over
// them; asked only while the tab is open (they are large), again at each
// stop and each wave chosen.
void Debugger::debug_vregs_open() {
    State& u = *s_;
    if (!u.dap || !u.gpu) return host_.notify(not_gpu());
    host_.tab(u.vregs_doc, "GPU vector registers", true);
    u.vregs_for = 0;
    debug_vregs_fill();
}

void Debugger::debug_vregs_fill() {
    State& u = *s_;
    if (!u.vregs_doc || !host_.editor_of(u.vregs_doc)) {
        u.vregs_doc = 0;
        return;
    }
    const bool wave = std::ranges::any_of(u.wave_list, [&](const GpuWave& g) { return g.thread == u.thread; });
    if (u.state != State::kStopped || !wave) {
        host_.tab_fill(u.vregs_doc, u.state != State::kStopped ? "The program is running: a " + std::string(u.words().wave) + "'s registers are shown when it stops" : u.not_wave(), {0}, {4}, 0, 0, false);
        return;
    }
    if (u.vregs_for != u.thread) {
        // (Where each lane's are asked alone, its lanes first: filled again once they come.)
        if (u.lane_for != u.thread) debug_lanes_ask();
        if (u.gpu->registers_each && u.lane_for != u.thread) return;
        u.vregs_for = u.thread;
        u.vregs = {}, u.vregs_why.clear();
        const u64 gen = ++u.vregs_gen;
        if (u.gpu->registers_each) {
            host_.tab_fill(u.vregs_doc, "Asking each lane\xE2\x80\xA6", {0}, {4}, 0, 0, false);
            std::vector<int> lanes(static_cast<size_t>(std::max<i64>(u.lane.count, 0)));
            std::iota(lanes.begin(), lanes.end(), 0);
            return debug_lanes_each(
                lanes, {u.gpu->registers}, [this, gen] { return gen == s_->vregs_gen && s_->gpu; },
                [this, count = lanes.size()](size_t row, size_t, bool ok, const std::string& said) {
                    gpu_registers_add(&s_->vregs, ok ? s_->gpu->read_registers(said) : GpuVectorRegs{}, row, count);
                    if (!ok) s_->vregs_why = std::string(s_->gpu->name) + ": " + said;
                },
                [this] { debug_vregs_fill(); });
        }
        debug_repl(u.gpu->registers, [this, gen](bool ok, const std::string& said) {
            State& v = *s_;
            if (gen != v.vregs_gen || !v.gpu) return;
            if (ok) v.vregs = v.gpu->read_registers(said);
            v.vregs_why = ok ? said : std::string(v.gpu->name) + ": " + said;
            debug_vregs_fill();
        }, u.gpu->framed);
        return;
    }
    const GpuVectorRegs& r = u.vregs;
    if (r.names.empty()) {
        host_.tab_fill(u.vregs_doc, u.vregs_why.empty() ? std::string("(none)") : u.vregs_why, {0}, {4}, 0, 0, false);
        return;
    }
    size_t lanes = 0;
    for (const auto& v : r.values) lanes = std::max(lanes, v.size());
    const size_t w = u.vregs_float ? 11 : 9;
    std::string text, cell;
    std::vector<u32> off;
    std::vector<u8> style;
    auto run = [&](u8 st) { off.push_back(static_cast<u32>(text.size())), style.push_back(st); };
    const auto cur = std::ranges::find_if(u.wave_list, [&](const GpuWave& g) { return g.thread == u.thread; });
    run(3);
    text += "Vector registers of " + u.wave_name(*cur) + " \xC2\xB7 " + std::to_string(lanes) + " lanes \xC2\xB7 " + (u.vregs_float ? "as floats (x: hex)" : "hex (f: as floats)") + "\n";
    run(4);
    text += "lane  ";
    for (size_t l = 0; l < lanes; ++l) {
        cell = std::to_string(l);
        cell.resize(w, ' ');
        text += cell;
    }
    text += "\n";
    if (u.lane_for == u.thread && u.lane.known) {
        run(4);
        text += "exec  ";
        for (size_t l = 0; l < lanes; ++l) {
            const bool on = (u.lane.exec >> l) & 1;
            run(on ? 0 : 4);
            cell = on ? "\xE2\x96\x88" : "\xC2\xB7";
            text += cell + std::string(w - 1, ' ');
        }
        text += "\n";
    }
    char b[32];
    for (size_t i = 0; i < r.names.size(); ++i) {
        run(3);
        cell = r.names[i];
        cell.resize(6, ' ');
        text += cell;
        for (size_t l = 0; l < r.values[i].size(); ++l) {
            const u32 v = r.values[i][l];
            const bool on = !u.lane.known || ((u.lane.exec >> l) & 1);
            run(on ? (static_cast<i64>(l) == u.lane.current ? 3 : 0) : 4);
            if (l < r.missing.size() && r.missing[l]) {
                std::snprintf(b, sizeof b, "%-*s", static_cast<int>(w), "-");
            } else if (u.vregs_float) {
                float f;
                std::memcpy(&f, &v, 4);
                std::snprintf(b, sizeof b, "%-10.4g ", static_cast<double>(f));
            } else {
                std::snprintf(b, sizeof b, "%08x ", v);
            }
            text += b;
        }
        text += "\n";
    }
    host_.tab_fill(u.vregs_doc, std::move(text), std::move(off), std::move(style), -1, 0, false);
}

// "Show a value in each GPU lane…": expressions (a; b[i]) asked of each
// active lane of the current wave in turn (the lane chosen, then `print`;
// the lane it was on chosen again after), a lane a line, the values that
// differ from what most lanes have in the accent and the lanes not active
// muted; asked again at each stop while the tab is open. Enter on a lane:
// that lane (its variables).
void Debugger::debug_lanevals_open() {
    State& u = *s_;
    if (!u.dap || !u.gpu) return host_.notify(not_gpu());
    host_.ask(Host::kText, "A value in each lane of (expressions, ; between)", u.lanevals_expr, [this](const std::string& typed) {
        State& v = *s_;
        if (lane_exprs(typed).empty()) return;
        v.lanevals_expr = typed;
        v.lanevals_for = 0;
        host_.tab(v.lanevals_doc, "GPU lanes", true);
        debug_lanevals_fill();
    });
}

void Debugger::debug_lanevals_fill() {
    State& u = *s_;
    if (!u.lanevals_doc || !host_.editor_of(u.lanevals_doc)) {
        u.lanevals_doc = 0;
        return;
    }
    const auto cur = std::ranges::find_if(u.wave_list, [&](const GpuWave& g) { return g.thread == u.thread; });
    if (u.state != State::kStopped || cur == u.wave_list.end()) {
        u.lanevals_line.clear();
        host_.tab_fill(u.lanevals_doc, u.state != State::kStopped ? "The program is running: each lane's values are shown when it stops" : u.not_wave(), {0}, {4}, 0, 0, false);
        return;
    }
    const std::vector<std::string> exprs = lane_exprs(u.lanevals_expr);
    if (u.lanevals_for != u.thread) {
        if (u.lane_for != u.thread) return debug_lanes_ask();  // (its lanes first: filled again once they come)
        u.lanevals_for = u.thread;
        const u64 gen = ++u.lanevals_gen;
        u.lanevals.clear();
        host_.tab_fill(u.lanevals_doc, "Asking each lane\xE2\x80\xA6", {0}, {4}, 0, 0, false);
        // (Its lanes' places in the group, then each active lane's values.)
        debug_repl(u.gpu->positions, [this, gen, exprs](bool ok, const std::string& said) {
            State& v = *s_;
            if (gen != v.lanevals_gen || !v.gpu) return;
            const std::vector<GpuLane> listed = ok ? v.gpu->read_positions(said) : std::vector<GpuLane>{};
            const int count = static_cast<int>(std::max<i64>(v.lane.count, 1));
            std::vector<int> active;
            std::vector<std::string> prints;
            for (const std::string& e : exprs) prints.push_back("print " + e);
            for (int l = 0; l < count && l < 64; ++l) {
                LaneRow r;
                r.lane = l;
                r.active = !v.lane.known || ((v.lane.exec >> l) & 1);
                for (const GpuLane& g : listed)
                    if (g.lane == l) r.pos = g.pos;
                if (r.active) active.push_back(l);
                v.lanevals.push_back(std::move(r));
            }
            debug_lanes_each(
                active, std::move(prints), [this, gen] { return gen == s_->lanevals_gen && s_->gpu; },
                [this, active](size_t row, size_t, bool ok2, const std::string& value) { s_->lanevals[static_cast<size_t>(active[row])].values.push_back(ok2 ? gdb_value(value) : "(" + gdb_value(value) + ")"); },
                [this] { debug_lanevals_fill(); });
        }, u.gpu->framed);
        return;
    }
    std::vector<std::vector<std::pair<u32, u32>>> odd;
    const std::vector<std::string> lines = lane_grid(exprs, u.lanevals, &odd, u.words().item);
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    size_t active = 0, differ = 0;
    for (const LaneRow& r : u.lanevals) active += r.active;
    for (const auto& o : odd) differ += !o.empty();
    off.push_back(0), style.push_back(3);
    text += "Each lane of " + u.wave_name(*cur) + " \xC2\xB7 " + std::to_string(active) + " of " + std::to_string(u.lanevals.size()) + " lanes active \xC2\xB7 " +
            (differ ? std::to_string(differ) + (differ == 1 ? " lane differs" : " lanes differ") + " from the most" : std::string("all alike")) + " \xC2\xB7 Enter: that lane\n";
    u.lanevals_line.assign(1, -1);
    for (size_t i = 0; i < lines.size(); ++i) {
        const u32 start = static_cast<u32>(text.size());
        const bool inactive = i > 0 && i - 1 < u.lanevals.size() && !u.lanevals[i - 1].active;
        off.push_back(start), style.push_back(i == 0 || inactive ? 4 : 0);
        for (const auto& [a, b] : odd[i]) {
            off.push_back(start + a), style.push_back(3);
            off.push_back(start + b), style.push_back(0);
        }
        text += lines[i] + "\n";
        u.lanevals_line.push_back(i > 0 && i - 1 < u.lanevals.size() ? u.lanevals[i - 1].lane : -1);
    }
    host_.tab_fill(u.lanevals_doc, std::move(text), std::move(off), std::move(style), -1, 0, false);
}

// Commands asked in each of some lanes of the current wave in turn, what
// they said given to `said` by the lane's place in `lanes` and the
// command's (where the lane cannot be chosen: why, for each command); then
// the lane it was on chosen again, and `done`. While `wanted` says so:
// another stop or wave ends it. One such round at a time, as the debugger
// has one lane chosen; and a lane's commands are sent together with its
// choice, so that no other request comes between them.
void Debugger::debug_lanes_each(std::vector<int> lanes, std::vector<std::string> commands, std::function<bool()> wanted, std::function<void(size_t, size_t, bool, const std::string&)> said,
                                std::function<void()> done) {
    auto job = std::make_shared<GpuLanesJob>(GpuLanesJob{std::move(lanes), std::move(commands), std::move(wanted), std::move(said), std::move(done)});
    State& u = *s_;
    u.lane_jobs.push_back(job);
    if (u.lane_jobs.size() == 1) debug_lanes_next(job, 0);
}

void Debugger::debug_lanes_next(const std::shared_ptr<GpuLanesJob>& job, size_t row) {
    State& u = *s_;
    if (!u.gpu || u.lane_jobs.empty() || u.lane_jobs.front() != job) return;  // (another session's)
    const bool wanted = job->wanted() && u.state == State::kStopped;
    if (!wanted || row >= job->lanes.size()) {
        auto over = [this, job](bool, const std::string&) {
            State& v = *s_;
            if (v.lane_jobs.empty() || v.lane_jobs.front() != job) return;
            v.lane_jobs.pop_front();
            if (job->wanted()) job->done();
            if (!v.lane_jobs.empty() && v.lane_jobs.front() != job) debug_lanes_next(v.lane_jobs.front(), 0);
        };
        const std::string back = u.state == State::kStopped && u.lane_for == u.thread && u.lane.current >= 0 ? debug_gpu_choose(static_cast<int>(u.lane.current)) : std::string();
        if (back.empty()) over(true, {});
        else debug_repl(back, over, u.gpu->framed);
        return;
    }
    auto why = std::make_shared<std::string>();
    debug_repl(debug_gpu_choose(job->lanes[row]), [why](bool ok, const std::string& out) {
        if (!ok) *why = out.empty() ? "no such lane" : out;
    }, u.gpu->framed);
    for (size_t c = 0; c < job->commands.size(); ++c)
        debug_repl(job->commands[c], [this, job, row, c, why](bool ok, const std::string& out) {
            if (job->wanted()) job->said(row, c, ok && why->empty(), why->empty() ? out : *why);
            if (c + 1 == job->commands.size()) debug_lanes_next(job, row + 1);
        }, u.gpu->framed);
}

// "Show the GPU's dispatches": the lists of what the GPU runs and where, as
// the debugger prints them; Enter on a dispatch shows its waves alone.
void Debugger::debug_disp_open() {
    State& u = *s_;
    if (!u.dap || !u.gpu) return host_.notify(not_gpu());
    if (u.state != State::kStopped) return host_.notify("The program is not stopped");
    std::string title = "GPU " + std::string(u.words().dispatches);
    host_.tab(u.disp_doc, title.c_str(), true);
    std::vector<std::string> commands;
    for (const GpuDebugger::Section& c : u.gpu->sections) commands.emplace_back(c.command);
    debug_gpu_ask(commands, [this](std::vector<std::string> said) {
        State& v = *s_;
        if (!v.disp_doc || !host_.editor_of(v.disp_doc) || !v.gpu || said.size() != v.gpu->sections.size()) return;
        std::string text;
        std::vector<u32> off;
        std::vector<u8> style;
        for (size_t i = 0; i < said.size(); ++i) {
            off.push_back(static_cast<u32>(text.size())), style.push_back(3);
            text += std::string(v.gpu->sections[i].title) + "\n";
            off.push_back(static_cast<u32>(text.size())), style.push_back(0);
            text += said[i].empty() ? std::string("  (none)\n") : said[i];
            if (!text.ends_with('\n')) text += '\n';
            text += '\n';
        }
        host_.tab_fill(v.disp_doc, std::move(text), std::move(off), std::move(style), 1, 0, false);
    });
}

bool Debugger::debug_waves_key(const SDL_KeyboardEvent& k) {
    const Front f = host_.front();
    State& u = *s_;
    if (u.vregs_doc && f.doc == u.vregs_doc && !(k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) && (k.key == SDLK_F || k.key == SDLK_X)) {
        u.vregs_float = k.key == SDLK_F;
        debug_vregs_fill();
        return true;
    }
    if (u.lanevals_doc && f.doc == u.lanevals_doc && (k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) && !(k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT))) {
        const u64 line = f.ed->buf.line_of(f.ed->cursor());
        const int lane = line < u.lanevals_line.size() ? u.lanevals_line[line] : -1;
        if (lane < 0 || u.state != State::kStopped || !u.gpu) return true;
        debug_repl(debug_gpu_choose(lane), [this](bool ok, const std::string& said) {
            if (!ok) return host_.notify(said, 1);
            s_->lane_for = 0;
            debug_stack();  // (its variables: that lane's)
            if (s_->waves_doc) debug_waves_fill();
        }, u.gpu->framed);
        return true;
    }
    if (u.disp_doc && f.doc == u.disp_doc && (k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) && !(k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT))) {
        const u64 line = f.ed->buf.line_of(f.ed->cursor());
        const u64 start = f.ed->buf.line_start(line);
        const std::string l = f.ed->buf.text(start, f.ed->line_end(line) - start);
        const std::string dispatch = u.gpu ? u.gpu->dispatch_of(l) : std::string();
        if (dispatch.empty()) return true;
        u.waves_filter = dispatch + ":";
        debug_waves_open();
        return true;
    }
    if (!u.waves_doc || f.doc != u.waves_doc) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
    if (k.key == SDLK_SLASH && !(k.mod & SDL_KMOD_SHIFT)) {
        host_.ask(Host::kText, "Only the " + std::string(u.words().waves) + " whose " + std::string(u.words().group) + " has (empty: all)", u.waves_filter, [this](const std::string& typed) {
            s_->waves_filter = typed;
            debug_waves_fill();
        });
        return true;
    }
    if ((k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER) || (k.mod & SDL_KMOD_SHIFT)) return false;
    const u64 line = f.ed->buf.line_of(f.ed->cursor());
    if (line == u.lanes_line && u.lane_for == u.thread && u.state == State::kStopped) {
        // (The cell under the cursor, counted in characters from the row's cells.)
        const u64 start = f.ed->buf.line_start(line);
        const std::string before = f.ed->buf.text(start, f.ed->cursor() - start);
        if (before.size() < u.lanes_col) return true;
        size_t chars = 0;
        for (size_t i = u.lanes_col; i < before.size(); ++i) chars += (static_cast<unsigned char>(before[i]) & 0xC0) != 0x80;
        const int lane = chars < u.lane_at.size() ? u.lane_at[chars] : -1;
        if (lane < 0 || !u.gpu) return true;
        debug_repl(debug_gpu_choose(lane), [this](bool ok, const std::string& said) {
            if (!ok) return host_.notify(said, 1);
            s_->lane_for = 0;
            debug_stack();  // (its variables: that lane's)
            debug_waves_fill();
        }, u.gpu->framed);
        return true;
    }
    const i64 id = line < u.waves_threads.size() ? u.waves_threads[line] : 0;
    if (!id) return true;
    if (u.state != State::kStopped) return host_.notify("The program is not stopped"), true;
    for (u32 i = 0; i < u.threads.size(); ++i)
        if (u.threads[i].id == id) {
            debug_thread(i);
            return true;
        }
    host_.notify("Thread " + std::to_string(id) + " is gone");
    return true;
}

// "Show the debugger's log": what went to the adapter and came back, the
// last 2,000 messages, kept up to date while the tab is open.
void Debugger::debug_log_open() {
    State& u = *s_;
    if (!u.dap) return host_.notify("Not debugging");
    host_.tab(u.log_doc, "Debugger log", true);
    u.log_seen = ~0ull;
    debug_log_fill();
}

void Debugger::debug_log_fill() {
    State& u = *s_;
    if (!u.log_doc || !host_.editor_of(u.log_doc)) {
        u.log_doc = 0;  // (closed)
        return;
    }
    if (!u.dap) return;
    u.log_seen = u.dap->log_count();
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    for (const std::string& l : u.dap->log()) {
        // (What went to it plain; what came back muted, but for an event.)
        const bool sent = l.starts_with("\xE2\x86\x92");
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(sent ? 0 : l.starts_with("\xE2\x86\x90 event") ? 3 : 4);
        text += l;
        text += '\n';
    }
    if (text.empty()) text = "(nothing yet)", off = {0}, style = {4};
    host_.tab_fill(u.log_doc, std::move(text), std::move(off), std::move(style), static_cast<i64>(u.dap->log().size()), 0, false);
}

// A line of the report as rows of at most `width` columns, broken between
// words: the rows after the first in line under where its words start (a
// register's line: after its name and value; else two in from its own
// indent). The read-only tabs blit fills (the disassembly, the debug
// console) do not wrap, as text with colours of its own does not: the
// report lays itself out instead, again when its split's width changes.
namespace {
std::vector<std::string> fault_rows_of(const std::string& text, u32 width) {
    const size_t lead = text.find_first_not_of(' ');
    if (lead == std::string::npos || width < 24 || width_of(text) <= width) return {text};
    size_t hang = lead + 2;
    if (const size_t gap = text.find("  ", lead); gap != std::string::npos)
        if (const size_t value = text.find_first_not_of(' ', gap); value != std::string::npos)
            if (const size_t gap2 = text.find("  ", value); gap2 != std::string::npos && gap2 < 40)
                if (const size_t words = text.find_first_not_of(' ', gap2); words != std::string::npos) hang = words;
    if (hang * 2 > width) hang = lead + 2;
    std::vector<std::string> rows;
    std::string rest = text;
    while (width_of(rest) > width) {
        // (The last space that leaves the row within the width, past its indent.)
        const size_t from = rows.empty() ? lead : hang;
        size_t cut = std::string::npos;
        for (size_t i = from + 1; i < rest.size() && width_of(std::string_view(rest).substr(0, i)) <= width; ++i)
            if (rest[i] == ' ') cut = i;
        if (cut == std::string::npos) cut = std::min<size_t>(rest.size(), width);
        std::string row = rest.substr(0, cut);
        while (!row.empty() && row.back() == ' ') row.pop_back();
        rows.push_back(std::move(row));
        const size_t next = rest.find_first_not_of(' ', cut);
        if (next == std::string::npos) return rows;
        rest = std::string(hang, ' ') + rest.substr(next);
    }
    rows.push_back(std::move(rest));
    return rows;
}
}  // namespace

// The report's tab given the last report (where it is open), laid out for
// its split's width: its cursor on the line of the PC that faulted
// (`fresh`, a new report), else on the line it was on.
void Debugger::debug_fault_fill(bool fresh) {
    State& u = *s_;
    Editor* d = u.fault_doc ? host_.editor_of(u.fault_doc) : nullptr;
    if (!d) {
        u.fault_doc = 0, u.fault_rows.clear(), u.fault_addrs.clear();  // (closed)
        return;
    }
    if (fresh) u.fault_shown = u.fault;
    const u32 width = host_.tab_width(u.fault_doc);
    const u64 was = d->buf.line_of(d->cursor());
    const u32 was_line = was < u.fault_rows.size() ? u.fault_rows[was] : 0;
    Runs out;
    u.fault_rows.clear(), u.fault_addrs.clear();
    i64 at = -1;
    if (!u.fault_shown) {
        out.add("Not stopped at a fault\n", 4);
        u.fault_rows.push_back(0), u.fault_addrs.push_back(0);
        at = 0;
    } else {
        const FaultReport& r = *u.fault_shown;
        for (u32 i = 0; i < r.lines.size(); ++i) {
            const FaultReport::Line& l = r.lines[i];
            if (at < 0 && (fresh ? l.addr && l.addr == r.pc : i == was_line)) at = static_cast<i64>(u.fault_rows.size());
            for (const std::string& row : fault_rows_of(l.text, width)) {
                out.add(row + "\n", l.style);
                u.fault_rows.push_back(i), u.fault_addrs.push_back(l.addr);
            }
        }
    }
    u.fault_width = width;
    host_.tab_fill(u.fault_doc, std::move(out.text), std::move(out.off), std::move(out.style), std::max<i64>(at, 0), 2, true);
}

// The report's tab laid out again when its split's width has changed.
void Debugger::debug_fault_relayout() {
    if (!s_ || !s_->fault_doc) return;
    if (const u32 width = host_.tab_width(s_->fault_doc); width && width != s_->fault_width) debug_fault_fill(false);
}

// Enter on a line of the report with an address (the stacked PC, LR,
// mepc, EPC1): its source and its instructions.
bool Debugger::debug_fault_key(const SDL_KeyboardEvent& k) {
    const Front f = host_.front();
    if (!s_->fault_doc || f.doc != s_->fault_doc) return false;
    if ((k.key != SDLK_RETURN && k.key != SDLK_KP_ENTER) || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT))) return false;
    State& u = *s_;
    const Editor& ed = *f.ed;
    const u64 line = ed.buf.line_of(ed.cursor());
    const u64 a = line < u.fault_addrs.size() ? u.fault_addrs[line] : 0;
    if (!a) return false;
    debug_fault_goto(a);
    return true;
}

// An address's source and instructions: a frame of the call stack at it
// (where the debugger unwound through the exception, the faulting frame
// is one) chosen, its source shown and its instructions; else the line
// the ELF names, and the instructions at the address. The source in
// front, the disassembly in the tab beside it.
void Debugger::debug_fault_goto(u64 addr) {
    State& u = *s_;
    if (!u.dap || u.state != State::kStopped) return host_.notify("The program is not stopped");
    for (u32 i = 0; i < u.frames.size(); ++i)
        if (u.frames[i].ip == addr) {
            if (u.can.disassemble) host_.tab(u.disasm_doc, "Disassembly", false);
            debug_frame(i, true);
            return;
        }
    if (u.can.disassemble) {
        u.disasm_at = addr;
        host_.tab(u.disasm_doc, "Disassembly", false);
        debug_disasm_ask();
    }
    const auto it = u.fault_where.find(addr);
    if (it == u.fault_where.end() || it->second.path.empty()) {
        if (!u.can.disassemble) host_.notify("No source for " + hex_u64(addr, 8) + ", and this debugger cannot disassemble");
        return;
    }
    const std::string path = u.remote.empty() ? it->second.path : u.here(it->second.path);
    host_.open_at(path, it->second.line ? it->second.line - 1 : 0, false, true);
}

// (The tests: the Debug tab's line, or the report's lines, " | " between them.)
std::string Debugger::debug_fault_dump(bool report) {
    const State& u = *s_;
    if (!u.fault) return "no fault";
    if (!report) return u.fault->line;
    std::string out;
    for (const FaultReport::Line& l : u.fault->lines)
        if (const std::string t = trimmed(l.text); !t.empty()) out += (out.empty() ? "" : " | ") + t;
    return out;
}

// (The tests: the disassembly tab's line at its cursor.)
std::string Debugger::debug_disasm_dump() {
    const State& u = *s_;
    Editor* d = u.disasm_doc ? host_.editor_of(u.disasm_doc) : nullptr;
    if (!d) return "no disassembly";
    const u64 line = d->buf.line_of(d->cursor()), start = d->buf.line_start(line);
    return trimmed(d->buf.text(start, d->line_end(line) - start));
}

// (The tests: the report's cursor on the line of a register, by its name.)
bool Debugger::debug_fault_line(const std::string& name) {
    State& u = *s_;
    Editor* d = u.fault_doc ? host_.editor_of(u.fault_doc) : nullptr;
    if (!d || !u.fault_shown) return false;
    for (size_t row = 0; row < u.fault_rows.size() && row < d->buf.line_count(); ++row)
        if (const u32 i = u.fault_rows[row]; i < u.fault_shown->lines.size() && trimmed(u.fault_shown->lines[i].text).starts_with(name + " ")) {
            d->move_to(d->buf.line_start(row), false);
            return true;
        }
    return false;
}

// The debugger told what to do once it has said what it can: launch the
// program, attach to a process, or open a core file.
// A run configuration's commands for the debugger (`after`), in its
// console's context: what each says, or why it could not, among what the
// program printed.
void Debugger::debug_send_after() {
    State& u = *s_;
    // (A GPU's: a HIP or CUDA call that fails stops the program there, if
    // asked: the switch "Stop when a HIP or CUDA call fails". Said nothing
    // of, unless this debugger has no such thing.)
    if (u.gpu && catch_gpu_)
        u.dap->request("evaluate", "{\"expression\":" + json::quoted(u.gpu->stop_at_errors) + ",\"context\":\"repl\"}", [this, line = std::string(u.gpu->stop_at_errors)](const Dap::Message& r) {
            if (r.success) return;
            s_->print(line + ": " + why_not(r.message) + "\n");
            ++gen_;
            host_.redraw();
        });
    for (const std::string& a : u.after)
        u.dap->request("evaluate", "{\"expression\":" + json::quoted(a) + ",\"context\":\"repl\"}", [this, a](const Dap::Message& r) {
            State& v = *s_;
            std::string said = r.success ? std::string(r.body()["result"].str()) : a + ": " + why_not(r.message);
            if (!said.empty() && !said.ends_with('\n')) said += '\n';
            v.print(said);
            ++gen_;
            host_.redraw();
        });
}

// A folder the program was built in, told to the debugger as the one here:
// gdb's `set substitute-path`, lldb's target.source-map (debugpy's are its
// launch's pathMappings: debug_begin).
void Debugger::debug_send_source_map(const std::string& from, const std::string& to) {
    State& u = *s_;
    if (!u.dap || from.empty() || to.empty()) return;
    const std::string cmd = u.gdb || u.gpu || u.board ? "set substitute-path " + sh_word(from) + " " + sh_word(to) : "`settings append target.source-map " + sh_word(from) + " " + sh_word(to);
    u.dap->request("evaluate", "{\"expression\":" + json::quoted(cmd) + ",\"context\":\"repl\"}");
}

// The stopped frames' sources that are not here, as the paths map has them;
// the frame shown with one still not here: asked where it is (once a
// source a session), the answer's folders kept as a mapping, the debugger
// told, and the frames mapped again.
void Debugger::debug_map_frames() {
    State& u = *s_;
    if (!u.remote.empty()) return;  // (another machine's: its paths are its own)
    for (State::Frame& f : u.frames) {
        if (!f.away.empty() && f.path.empty()) {  // (one the debugger did not find: its own, once mapped)
            if (const std::string here = host_.source_mapped(f.away); !here.empty()) f.path = here, f.away.clear();
            continue;
        }
        if (f.path.empty() || is_remote(f.path) || SDL_GetPathInfo(f.path.c_str(), nullptr)) continue;
        if (const std::string here = host_.source_mapped(f.path); !here.empty()) f.path = here;
    }
}

// A frame's source that is not here: the file it is here chosen; the
// folders the two paths differ in kept as a mapping (the project's, in its
// session), the debugger told, and the frames shown again from it.
void Debugger::debug_ask_source(const std::string& printed) {
    const std::string name = printed.substr(printed.rfind('/') + 1);
    const std::string root = host_.folder();
    host_.ask(Host::kFile, "Where is " + name + " here? (" + printed + " is not on this machine)", root.empty() ? std::string() : root + "/", [this, printed](const std::string& chosen) {
        State& v = *s_;
        if (chosen.empty()) return;
        std::string from, to;
        if (!path_pair(printed, chosen, &from, &to)) return host_.notify("Not the same file's name: " + chosen + " for " + printed, 1);
        host_.source_chosen(from, to);
        host_.notify("Sources from " + from + " are looked for in " + to + " (kept for this project)");
        if (!v.dap) return;
        if (v.compiled()) debug_send_source_map(from, to);
        for (State::Frame& fr : v.frames) {
            std::string& was = fr.path.empty() ? fr.away : fr.path;
            if (was.starts_with(from + "/") || was == from) {
                const std::string here = to + was.substr(from.size());
                if (SDL_GetPathInfo(here.c_str(), nullptr)) fr.path = here, fr.away.clear();
            }
        }
        if (v.state == State::kStopped && v.frame < v.frames.size()) debug_frame(v.frame, true);
        ++gen_;
        host_.redraw();
    });
}

void Debugger::debug_begin(const std::string& request, const std::string& args_in) {
    State& u = *s_;
    if (u.sanitize < 0) debug_sanitized_look();  // (read meanwhile: wanted as the breakpoints are sent)
    // (lldb-dap: a value whose type has no summary of its own gets one made
    // from its members, "{first:"a", second:1}" for "std::pair<...> @ 0x..."
    // in a map. The other debuggers pass over what they do not know.)
    std::string arguments = args_in;
    if (arguments.starts_with("{")) arguments.insert(1, std::string("\"enableAutoVariableSummaries\":true") + (arguments.size() > 2 ? "," : ""));
    // (debugpy's: the paths map's folders as its pathMappings, where the arguments have none.)
    if (!u.python.empty() && u.remote.empty() && arguments.starts_with("{") && arguments.find("\"pathMappings\"") == std::string::npos)
        if (const auto maps = host_.source_maps(); !maps.empty()) {
            std::string list = "\"pathMappings\":[";
            for (size_t i = 0; i < maps.size(); ++i) list += (i ? "," : "") + std::string("{\"localRoot\":") + json::quoted(maps[i].second) + ",\"remoteRoot\":" + json::quoted(maps[i].first) + "}";
            arguments.insert(1, list + "],");
        }
    u.how = request == "launch" ? "launch" : arguments.find("coreFile") != std::string::npos ? "core" : "attach";
    const size_t pid_at = u.how == "attach" ? args_in.find("\"pid\":") : std::string::npos;
    u.pid = pid_at == std::string::npos ? 0 : std::atoll(args_in.c_str() + pid_at + 6);
    // (F5's launch: the program's environment as each debugger takes it, gdb
    // and debugpy an object, lldb-dap a list of NAME=value.)
    std::string env_object = "{", env_list = "[";
    for (const std::string& e : u.env) {
        const size_t eq = e.find('=');
        env_object += (env_object.size() > 1 ? "," : "") + json::quoted(e.substr(0, eq)) + ":" + json::quoted(eq == std::string::npos ? std::string() : e.substr(eq + 1));
        env_list += (env_list.size() > 1 ? "," : "") + json::quoted(e);
    }
    env_object += "}", env_list += "]";
    // (Paging: gdb heeds a variables request's start and count only from a
    // client that says it pages, as debug_registers does where gdb cannot
    // read every register at once.)
    u.dap->request("initialize",
                   "{\"clientID\":\"blit\",\"clientName\":\"blit\",\"adapterID\":\"blit\",\"linesStartAt1\":true,\"columnsStartAt1\":true,"
                   "\"pathFormat\":\"path\",\"supportsVariableType\":true,\"supportsRunInTerminalRequest\":true,\"supportsVariablePaging\":true}",
                   [this, request, arguments, env_object, env_list](const Dap::Message& m) {
                       State& v = *s_;
                       if (!m.success) {
                           v.error = "the debugger would not start: " + m.message;
                           return;
                       }
                       const json::Value c = m.body();
                       v.can = {c["supportsDataBreakpoints"].boolean(), c["supportsSetVariable"].boolean(), c["supportsGotoTargetsRequest"].boolean(),
                                c["supportsFunctionBreakpoints"].boolean(), c["supportsLogPoints"].boolean(), c["supportsDisassembleRequest"].boolean(),
                                c["supportsReadMemoryRequest"].boolean(), c["supportsWriteMemoryRequest"].boolean(), c["supportsInstructionBreakpoints"].boolean(),
                                c["supportsSteppingGranularity"].boolean()};
                       v.can.exception_options = c["supportsExceptionFilterOptions"].boolean();
                       v.can.exception_info = c["supportsExceptionInfoRequest"].boolean();
                       v.can.hit_counts = c["supportsHitConditionalBreakpoints"].boolean();
                       v.can.hover_evaluate = c["supportsEvaluateForHovers"].boolean();
                       v.can_cancel = c["supportsCancelRequest"].boolean();
                       v.filters.clear();
                       for (const json::Value f : c["exceptionBreakpointFilters"])
                           if (!f["filter"].str().empty())
                               v.filters.push_back({std::string(f["filter"].str()), std::string(f["label"].str().empty() ? f["filter"].str() : f["label"].str()), f["default"].boolean(),
                                                    f["supportsCondition"].boolean()});
                       // (Only the languages the program can be in: gdb lists Ada's and
                       // C++'s for a C firmware, lldb Objective-C's off a Mac.)
                       if (v.compiled()) {
                           const std::string root = host_.build_root();
                           bool cxx = root.empty() || is_remote(root), ada = false;
                           if (!cxx)
                               for (const std::string& dir : {root, root + "/src", root + "/Core/Src", root + "/source", root + "/app", root + "/main"})
                                   for (const FsEntry& e : fs_list(dir)) {
                                       const std::string& n = e.name;
                                       cxx |= n.ends_with(".cpp") || n.ends_with(".cc") || n.ends_with(".cxx") || n.ends_with(".hip") || n.ends_with(".cu") || n.ends_with(".mm");
                                       ada |= n.ends_with(".adb") || n.ends_with(".ads") || n.ends_with(".gpr");
                                   }
                           std::erase_if(v.filters, [&](const State::Filter& f) {
                               const std::string t = str_lower(f.id + " " + f.label);
                               if (t.find("ada") != std::string::npos && (t.find("ada ") != std::string::npos || t.starts_with("ada") || t.find(" ada") != std::string::npos)) return !ada;
                               if (t.find("objc") != std::string::npos || t.find("objective-c") != std::string::npos) {
#if defined(__APPLE__)
                                   return false;
#else
                                   return true;
#endif
                               }
                               if (t.find("cpp") != std::string::npos || t.find("c++") != std::string::npos) return !cxx;
                               return false;
                           });
                       }
                       // (A test debugged under pytest, or a cell in its kernel: the exception
                       // they catch to report is stopped at where the person's code raised it,
                       // as debugpy's "User Uncaught Exceptions" has it, unless chosen otherwise.)
                       if (!v.python.empty() && (arguments.find("pytest") != std::string::npos || !v.cell.empty()))
                           for (State::Filter& f : v.filters)
                               if (f.id == "userUnhandled") f.on = true;
                       v.can_restart = c["supportsRestartRequest"].boolean();
                       // What it is told to do, as this debugger takes it (which it is
                       // has been said by now: native() says so before it starts it),
                       // and a run configuration's own arguments laid over that.
                       v.gdb = v.dap->errors().find(kGdbSays) != std::string::npos;
                       std::string args = arguments;
                       if (v.configured && args.ends_with('}')) {
                           std::string more;
                           if (env_list.size() > 2) more += ",\"env\":" + (v.gdb || !v.compiled() ? env_object : env_list);
                           if (v.terminal && !v.tty.empty() && v.gdb) {  // (the device blit's terminal tab is: gdb's own word for it, before it runs the program)
                               v.after.insert(v.after.begin(), "set inferior-tty " + v.tty);
                           } else if (v.terminal && !v.tty.empty()) {  // (lldb's, before it launches it)
                               more += ",\"preRunCommands\":[";
                               for (const char* s : {"input", "output", "error"}) more += json::quoted("settings set target." + std::string(s) + "-path " + v.tty) + (*s == 'e' ? "]" : ",");
                           } else if (v.terminal && !v.gdb && v.compiled()) {  // (the debugger asked to run it in one: lldb-dap's old name for that and its new)
                               more += ",\"runInTerminal\":true,\"console\":\"integratedTerminal\"";
                           }
                           args.insert(args.size() - 1, more);
                       }
                       // The project's own commands for its debugger (its folder's
                       // .lldbinit, .gdbinit): lldb-dap's before it makes the target,
                       // gdb's before the program runs. (Here; not a board's session.)
                       // Only in a trusted folder (trust.hpp): their `shell`,
                       // `python` and `script` run any program, which is why gdb
                       // and lldb themselves never read a project's on their own.
                       if (v.compiled() && !v.board && args.ends_with('}')) {
                           const std::string root = host_.folder();
                           const char* init = v.gdb ? ".gdbinit" : ".lldbinit";
                           std::string text;
                           const bool has = !root.empty() && !is_remote(root) && fs_read(root + "/" + init, &text, 1u << 20);
                           if (has && folder_held_back(root)) {
                               host_.notify(std::string("The folder's ") + init + " was left out: the folder is not trusted (\"Trust this folder\" lets it run)", 1);
                               text.clear();
                           }
                           // (The program's language's own formatters first: debugformat.hpp.)
                           std::string unformatted;
                           std::vector<std::string> lines = formatter_commands(v.dap->errors(), v.gdb, &unformatted);
                           if (!unformatted.empty()) v.print(unformatted);
                           for (size_t at = 0; at < text.size();) {
                               size_t nl = text.find('\n', at);
                               if (nl == std::string::npos) nl = text.size();
                               const std::string l = trimmed(text.substr(at, nl - at));
                               at = nl + 1;
                               if (!l.empty() && l[0] != '#') lines.push_back(l);
                           }
                           if (v.gdb) {
                               std::erase_if(lines, [&](const std::string& l) { return std::ranges::find(v.after, l) != v.after.end(); });  // (a restart's: there already)
                               v.after.insert(v.after.begin(), lines.begin(), lines.end());
                           } else if (!lines.empty()) {
                               std::string cmds = ",\"initCommands\":[";
                               for (size_t k = 0; k < lines.size(); ++k) cmds += (k ? "," : "") + json::quoted(lines[k]);
                               args.insert(args.size() - 1, cmds + "]");
                           }
                       }
                       args = laid_over(args, v.over);
                       if (v.gdb && request == "launch") gdb_file(&args, &v.after);
                       v.began = request;
                       v.began_args = args;
                       auto ask = [this, request, args] {
                           s_->dap->request(request, args, [this, request](const Dap::Message& r) {
                               if (!r.success) {
                                   s_->error = (request == "launch" ? "cannot launch it: " : "cannot attach: ") + (r.message.empty() ? std::string("the debugger said no") : r.message);
                                   if (request == "attach" && (r.message.find("not permitted") != std::string::npos || r.message.find("ptrace") != std::string::npos))
                                       s_->error += ptrace_hint(s_->remote);
                                   if (s_->board) {
                                       const std::string said = s_->dap->errors();
                                       s_->error += server_said(said);
                                       // (The probe could not reach the core: firmware that sleeps,
                                       // takes the debug pins or faults at once is reached under reset.)
                                       if (flash_connect_failed(said) || flash_connect_failed(r.message))
                                           s_->error += ". \"Debug the board, connecting under reset\" (\\dH) holds the chip in reset while the probe connects";
                                   }
                                   s_->end_soon = true;
                               } else if (s_->how == "attach") {
                                   // (Attached, and connected to the target an attach names, a gdb
                                   // server: only now do `monitor reset halt` and `load` reach it.
                                   // gdb attaches once it is configured; lldb-dap at once.)
                                   debug_send_after();
                               }
                           });
                       };
                       // (gdb up to 15 runs the program as soon as it is told to
                       // launch it, not once it is configured: told last, then,
                       // when the breakpoints are set.)
                       if (v.gdb && request == "launch") v.launch = ask;
                       else ask();
                   });
    ++gen_;
    host_.redraw();
}

// The session over: the debugger let go of (and the program with it, unless
// it was attached to: that goes on), on a thread of its own: nothing here
// waits for it to end.
void Debugger::debug_end() {
    State& u = *s_;
    if (u.dap && !u.remote.empty()) host_.ran_there(u.remote);  // (on another machine: what the program wrote there, looked for)
    for (auto& [path, lines] : u.breaks)  // (its ids for the breakpoints were its own)
        for (auto& [l, b] : lines)
            if (b.by && b.by == u.dap.get()) b.id = 0, b.by = nullptr;
    if (u.dap && !u.dap->ended()) {
        // (A process attached to is let go of, which takes the debugger a
        // while: ended before it has, the process is left stopped. A program
        // it ran ends with it whenever it ends. And once it has let go, one
        // here is told to go on: lldb on a Mac at times leaves the stop it
        // attached with to come after it has let go, and the process
        // stopped, as `ps` says, T, until it is sent SIGCONT.)
        const bool let_go = u.how == "attach" && !u.simulator;
        u.dap->request("disconnect", let_go ? "{\"terminateDebuggee\":false}" : "{\"terminateDebuggee\":true}");
        std::function<void()> after;
        if (let_go && u.pid > 0 && u.remote.empty()) after = [pid = static_cast<pid_t>(u.pid)] { ::kill(pid, SIGCONT); };
        if (u.board) after = [after = std::move(after)] {  // (what waits for the probe to be let go: told, debug_board_freed)
            if (after) after();
            post_wake(Wake::kDebug);
        };
        const auto gone = u.dap->stop(let_go ? 10'000 : 300, u.board ? 3000 : 500, std::move(after));  // (a board's: its gdb server is waited for as it ends)
        if (let_go) {
            std::erase_if(u.letting_go, [](const std::shared_ptr<const std::atomic<bool>>& g) { return g->load(); });
            u.letting_go.push_back(gone);
        }
        if (u.board) {  // (its gdb server goes with it: the next board session waits for that)
            std::erase_if(u.board_gone, [](const std::shared_ptr<const std::atomic<bool>>& g) { return g->load(); });
            u.board_gone.push_back(gone);
            u.gone_device = u.hold ? u.hold->device : DeviceId{};
        }  // (the adapter lets go of the program as it ends)
    }
    u.dap.reset();
    u.state = State::kIdle;
    if (u.own_scripts() || !u.cell.empty()) u.script = nullptr, u.used.clear(), u.cell.clear();  // (nothing F5 starts next has its name)
    if (u.chosen_before) {  // (a test's session over: the program chosen before it, again)
        State::Chosen& c = *u.chosen_before;
        u.from = std::move(c.from), u.program = std::move(c.program), u.args = std::move(c.args), u.cwd = std::move(c.cwd), u.env = std::move(c.env), u.conf = std::move(c.conf);
        u.chosen_before.reset();
    }
    if (u.board) host_.board_stopped(false);  // (the Kernel tab: a read under way given up)
    if (!u.chain_back.empty()) {  // (a chain under way: ended with the session it waited on)
        host_.notify("The chained sessions stopped: " + u.name + "'s session ended before it stopped", 1);
        u.chain.clear();
        host_.run_config_choose(std::exchange(u.chain_back, {}));
    }
    if (u.board && u.live_poller) {  // (the live watch's reader goes with the board's server)
        u.live_poller.reset();
        u.live_kind.clear(), u.live_port = 0;
        for (State::LiveVar& l : u.live) l.resolved = l.asked = false, l.changed = false;
        debug_live_refill();
    }
    if (const i64 pid = u.term_doc ? host_.term_pid(std::exchange(u.term_doc, 0)) : 0; pid > 0) ::kill(static_cast<pid_t>(pid), SIGTERM);  // (the terminal's shell ends: its tab says it is done)
    u.data.clear();  // (the debugger's ids for them were this session's, as the program's addresses were)
    u.ibreaks.clear();
    u.run_to_path.clear();
    u.exception.clear(), u.exception_lines.clear();
    u.fault_clear();
    u.frames.clear();
    u.threads.clear();
    u.vars.clear();
    u.snap_frames.clear(), u.snap_locals.clear();
    if (u.snapshot()) u.how.clear();
    if (u.core) u.again = {};  // (a core written out for this session: removed with it, but for a restart, which holds it)
    for (State::Watch& w : u.watches) w.value.clear(), w.failed = false;
    u.asking = 0;
    // Another session waiting takes its place (not while one is in it for a moment);
    // why this one ended, if it failed, said first: its row goes with it.
    if (!u.background && !u.others.empty()) {
        if (!u.error.empty()) host_.notify(u.name + ": " + u.error, 1);
        u.session() = std::move(u.others.back());
        u.others.pop_back();
        if (u.state == State::kStopped && u.frame < u.frames.size()) debug_frame(u.frame, true);
    }
    if (!u.background && u.state == State::kIdle && u.others.empty())  // (no session has them now: as they were asked for)
        for (auto& [path, lines] : u.breaks)
            for (auto& [l, b] : lines) b.unsaid();
    ++gen_;
    host_.redraw();
}

// The session ended and started again as it began: F5's built again first
// (and nothing happens to it if that build fails); then DAP's restart where
// the debugger has it, the program started again in the same session (its
// breakpoints kept), else the session ended and another begun in its place.
void Debugger::debug_restart() {
    State& u = *s_;
    if (u.snapshot() && u.state != State::kIdle) {  // (a dump: taken again)
        std::function<void()> again = u.again;
        if (again) again();
        return;
    }
    if (u.state == State::kIdle || !u.dap) return host_.notify("Not debugging");
    auto restart = [this] {
        State& v = *s_;
        if (v.state == State::kIdle || !v.dap) return;  // (ended meanwhile)
        if (v.can_restart && !v.began.empty()) {
            // (Refused, a stopped program is stopped still: its stack asked for again.)
            v.dap->request("restart", "{\"arguments\":" + v.began_args + "}", [this, stops = v.stops, was_stopped = v.state == State::kStopped](const Dap::Message& r) {
                if (r.success) return;
                s_->print("cannot restart: " + (r.message.empty() ? std::string("the debugger said no") : r.message) + "\n");
                if (was_stopped) debug_refused(stops, "restart", r.message);
            });
            v.state = State::kRunning;
            v.going = false;
            v.frames.clear();
            v.threads.clear();
            v.vars.clear();
            v.output.clear();
            v.partial.clear(), v.cr = false;
            if (v.others.empty()) v.logs.clear();
            if (v.locks) v.locks_shown = v.locks = std::make_shared<LockRecord>();  // (the debugger's breakpoints stay)
            v.reason.clear();
            v.error.clear();
            v.exit_code = -1;
            v.draining = false, v.exit_said.clear();
            ++v.vars_gen;
            ++v.watch_gen;
            v.data.clear();  // (the program's addresses, and the debugger's ids for its variables, were the last run's)
            debug_send_data();
            ++gen_;
            host_.redraw();
            return;
        }
        std::function<void()> again = std::move(v.again);  // (kept here: what starts it again makes the session's anew)
        v.background = true;  // (its place is not given to another session meanwhile)
        debug_end();
        v.background = false;
        if (again) again();
    };
    if (u.by_f5) host_.build_first("Restart", restart);
    else restart();
}

// The debugger's runInTerminal: its program (`args`, in `cwd`, with `env`
// after the run configuration's environment) in a terminal tab of the
// terminals' split, as the build's output is (the keyboard stays where it
// was), here or on the session's machine; the answer, its process (the
// shell's, which gives way to it). "" where it could not be started.
std::string Debugger::debug_in_terminal(const std::string& text) {
    State& u = *s_;
    json::Doc doc;
    if (!doc.parse(text)) return {};
    const json::Value a = doc.root();
    std::string cmd;
    for (const std::string& e : u.env) cmd += "export " + sh_word(e) + "; ";
    for (const json::Value e : a["env"]) {
        const std::string_view name = e.key();
        if (name.empty() || name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_") != std::string_view::npos) continue;
        cmd += e.type() == json::Type::Null ? "unset " + std::string(name) + "; " : "export " + std::string(name) + "=" + sh_word(e.str()) + "; ";
    }
    // (Each word as it is, unless the debugger says they are a shell's to read.)
    const bool shell = a["argsCanBeInterpretedByShell"].boolean();
    std::string words;
    for (const json::Value w : a["args"]) words += " " + (shell ? std::string(w.str()) : sh_word(w.str()));
    if (words.empty()) return {};
    cmd += "exec" + words;
    const std::string_view cwd = a["cwd"].str();
    const std::string dir = !cwd.empty() ? u.here(cwd) : !u.cwd.empty() ? u.cwd : parent_of(u.program);
    const std::string_view title = a["title"].str();
    const u64 id = host_.terminal(dir, cmd, title.empty() ? "Debug: " + u.name : std::string(title));
    if (!id) return {};
    const i64 pid = host_.term_pid(id);
    return pid > 0 ? "{\"processId\":" + std::to_string(pid) + ",\"shellProcessId\":" + std::to_string(pid) + "}" : std::string("{}");
}

void Debugger::debug_command(const std::string& what) {
    State& u = *s_;
    if (what == "stop" && u.snapshot() && u.state != State::kIdle) return debug_end();  // (a dump: closed)
    if (what == "stop" && u.state == State::kIdle && !u.lent.empty()) {  // (ended for a flash, to begin again after it: not to)
        for (const BoardHold& h : std::exchange(u.lent, {})) host_.devices().forget(kDebugHolder, h.key);
        ++gen_;
        host_.redraw();
        return host_.notify("The board is not debugged again after this");
    }
    if (what == "stop" && u.state == State::kIdle && u.readying) {  // (a board's, about to start: not to)
        ++u.board_ask;
        u.readying = false;
        return host_.notify("The board's debug session is not started");
    }
    if (!u.dap) return;
    if (what == "stop") return debug_end();
    if (what == "pause") {
        if (u.state == State::kStarting || (u.state == State::kRunning && !u.on_its_way)) {
            u.pause_due = true;
        } else if (u.state == State::kRunning) {
            u.pause_tries = 5;
            debug_pause_ask();
            if (u.own_scripts()) return host_.notify("The next line a script runs is stopped at");  // (which may be a while: none runs until something calls it)
            // (rocgdb, with a GPU's waves to stop, can take long, or never stop: asked about after a while.)
            u.pause_ns = now_ns();
            SDL_AddTimer(static_cast<Uint32>(pause_wait_ns() / 1'000'000 + 50), [](void*, SDL_TimerID, Uint32) -> Uint32 {
                post_wake(Wake::kDebug);
                return 0;
            }, nullptr);
        }
        return;
    }
    if (u.state != State::kStopped) return;
    // continue, next, stepIn, stepOut; in the disassembly, a step is an instruction's
    const bool by_instruction = (what == "next" || what == "stepIn") && u.can.granularity && debug_disasm_front();
    u.values_keep();  // (the next stop's values that differ, marked changed)
    for (State::Watch& w : u.watches) w.before = w.failed ? std::string() : w.value;
    // (One it refuses, gdb's step out of main, leaves it stopped where it was: debug_refused.)
    const std::string said = what == "next" ? "step over" : what == "stepIn" ? "step in" : what == "stepOut" ? "step out" : what == "blitStepClock" ? "step to the next clock edge" : what;
    u.dap->request(what, "{\"threadId\":" + std::to_string(u.thread) + (by_instruction ? ",\"granularity\":\"instruction\"" : "") + (u.freeze ? ",\"singleThread\":true" : "") + "}",
                   [this, stops = u.stops, said](const Dap::Message& m) {
                       if (!m.success) debug_refused(stops, said, m.message);
                   });
    u.stepped = what == "continue" || what == "reverseContinue" ? 0 : u.thread;
    u.state = State::kRunning;
    u.frames.clear();
    u.threads.clear();
    u.vars.clear();
    u.exception.clear(), u.exception_lines.clear();
    u.fault_clear();
    ++u.vars_gen;
    ++u.watch_gen;
    ++gen_;
    host_.redraw();
}

// A frame of the call stack: its source shown, its variables asked for.
void Debugger::debug_frame(u32 i, bool show) {
    State& u = *s_;
    if (i >= u.frames.size() || (!u.dap && !u.snapshot())) return;
    if (u.snapshot()) {  // (a dump's: its source, and its locals as py-spy said them)
        u.frame = i;
        const State::Frame& f = u.frames[i];
        if (show && !f.path.empty()) host_.open_at(f.path, f.line ? f.line - 1 : 0, true, true);
        u.vars.clear();
        ++u.vars_gen;
        u32 t = 0;
        while (t < u.threads.size() && u.threads[t].id != u.thread) ++t;
        if (t < u.snap_locals.size() && i < u.snap_locals[t].size()) {
            u.vars.push_back({"Locals", {}, 0, 0, true, 0, 0, 0});
            for (const auto& [name, value] : u.snap_locals[t][i]) u.vars.push_back({name, value, 0, 1, false, 0, 0, 0});
        }
        ++gen_;
        host_.redraw();
        return;
    }
    u.frame = i;
    u.disasm_at = 0;  // (the disassembly follows the frame again)
    const State::Frame& f = u.frames[i];
    // (Its source not here, nor mapped: where it is asked, once a session; one
    // the debugger could not find, only at a breakpoint, where the program's
    // own code is, not a library's stepped into.)
    if (show && !f.path.empty() && u.remote.empty() && !is_remote(f.path) && !SDL_GetPathInfo(f.path.c_str(), nullptr) && u.sources_asked.insert(f.path).second) debug_ask_source(f.path);
    if (show && f.path.empty() && !f.away.empty() && u.remote.empty() && i == 0 && u.reason.find("breakpoint") != std::string::npos && u.sources_asked.insert(f.away).second)
        debug_ask_source(f.away);
    if (show && !f.path.empty()) {
        // (From the debug console, or another tab of the terminals' split, the
        // source is shown in the split the keyboard came from, and the
        // keyboard stays where it is.)
        host_.open_at(f.path, f.line ? f.line - 1 : 0, true, true);
    }
    u.vars.clear();
    const u64 gen = ++u.vars_gen;
    ++u.asking;
    u.dap->request("scopes", "{\"frameId\":" + std::to_string(f.id) + "}", [this, gen](const Dap::Message& m) {
        State& v = *s_;
        if (v.asking) --v.asking;
        if (gen != v.vars_gen || !m.success) return;
        bool first = true;
        for (json::Value s : m.body()["scopes"]) {
            // (An expensive one, the debugger says, is listed shut, and read
            // only when opened; but a language's own debugger says so of a
            // module's own variables too, which are where in a file, as the
            // runtime's many globals are not.)
            if (s["expensive"].boolean() && !(v.script && s["line"].integer() > 0)) {
                v.vars.push_back({std::string(s["name"].str()), "(read when opened)", s["variablesReference"].integer(), 0, false, 0, 0, s["namedVariables"].integer()});
                v.vars.back().indexed = s["indexedVariables"].integer();
                continue;
            }
            v.vars.push_back({std::string(s["name"].str()), {}, s["variablesReference"].integer(), 0, false, 0, 0, s["namedVariables"].integer()});
            v.vars.back().indexed = s["indexedVariables"].integer();
            // (The first open, the locals or the arguments; gdb has those two apart, and both are.)
            const std::string_view hint = s["presentationHint"].str();
            // (A language's own debugger marks what is not worth reading; the rest, a block's, a function's and the file's, are all variables in reach.)
            if ((first && hint != "registers") || v.script || hint == "arguments" || hint == "locals" || v.reopen.contains(v.var_path(v.vars.size() - 1))) debug_expand(static_cast<u32>(v.vars.size() - 1));
            first = false;
        }
        v.values_mark();
        ++gen_;
        host_.redraw();
    });
    debug_watch_eval();  // (in this frame)
    debug_disasm_ask();  // (its instructions)
    debug_memory_ask(-1, -1);  // (as it is now)
    ++gen_;
    host_.redraw();
}

void Debugger::debug_watch_add(const std::string& expr) {
    State& u = *s_;
    const std::string e = trimmed(expr);
    if (e.empty()) return;
    for (const State::Watch& w : u.watches)
        if (w.expr == e) return;
    u.watches.push_back({e, {}, false, 0, 0, 0, false, {}});
    debug_watch_eval();
    ++gen_;
    host_.redraw();
}

// The expressions watched, evaluated where it has stopped, in the frame shown.
void Debugger::debug_watch_eval() {
    State& u = *s_;
    if (!u.dap || u.state != State::kStopped) return;
    const u64 gen = ++u.watch_gen;
    const std::string frame = u.frame < u.frames.size() ? ",\"frameId\":" + std::to_string(u.frames[u.frame].id) : std::string();
    for (size_t i = 0; i < u.watches.size(); ++i) {
        const std::string expr = u.watches[i].expr;
        ++u.asking;
        u.dap->request("evaluate", "{\"expression\":" + json::quoted(expr) + frame + ",\"context\":\"watch\"}", [this, gen, i, expr](const Dap::Message& m) {
            State& v = *s_;
            if (v.asking) --v.asking;
            if (gen != v.watch_gen || i >= v.watches.size() || v.watches[i].expr != expr) return;
            State::Watch& w = v.watches[i];
            w.failed = !m.success;
            w.value = m.success ? std::string(m.body()["result"].str()) : why_not(m.message);
            for (char& c : w.value)
                if (c == '\n' || c == '\r' || c == '\t') c = ' ';  // (one row)
            w.changed = !w.failed && !w.before.empty() && w.value != w.before;
            w.ref = m.success ? m.body()["variablesReference"].integer() : 0;
            w.named = m.success ? m.body()["namedVariables"].integer() : 0;
            w.indexed = m.success ? m.body()["indexedVariables"].integer() : 0;
            w.kids.clear();
            if (w.open && w.ref > 0) {  // (open still: its members as they are now)
                w.open = false;
                debug_watch_open(static_cast<u32>(i), -1);
            } else {
                w.open = false;
            }
            ++gen_;
            host_.redraw();
        });
    }
}

// Every thread there is, at a stop (each one's stack can be chosen).
void Debugger::debug_threads() {
    State& u = *s_;
    if (!u.dap || u.state != State::kStopped) return;
    u.threads.clear();
    ++u.asking;
    u.dap->request("threads", "{}", [this](const Dap::Message& r) {
        State& v = *s_;
        if (v.asking) --v.asking;
        if (!r.success || v.state != State::kStopped) return;
        v.threads.clear();
        // (An adapter that names the GPU's waves so has them after the program's threads too.)
        auto wave = [](std::string_view name) { return std::ranges::any_of(gpu_debuggers(), [&](const GpuDebugger& g) { return name.find(g.mark) != std::string_view::npos; }); };
        for (json::Value t : r.body()["threads"]) v.threads.push_back({t["id"].integer(), std::string(t["name"].str()), wave(t["name"].str())});
        std::ranges::stable_partition(v.threads, [](const State::Thread& t) { return !t.wave; });
        if (v.gpu) debug_name_waves();  // (the GPU's waves, which its lists name)
        ++gen_;
        host_.redraw();
    });
}

// A step, continue, jump or restart the debugger refused (gdb's step out
// of the outermost frame, a thread that has ended, debugpy's thread that
// is not suspended): the program never went on, so it is stopped where it
// was, its threads and stack asked for again, and why is said. Nothing is
// done if it stopped or ended meanwhile.
void Debugger::debug_refused(u64 stops, const std::string& what, const std::string& why) {
    State& u = *s_;
    if (!u.dap || u.stops != stops || u.state != State::kRunning || u.end_soon) return;
    u.state = State::kStopped;
    debug_threads();
    debug_stack();
    host_.notify("Cannot " + what + ": " + (why.empty() ? std::string("the debugger said no") : why_not(why)), 1);
}

// The call stack is read kStackFirst at a stop; more, kStackMore at a time, when asked for.
constexpr size_t kStackFirst = 64, kStackMore = 200;

// The call stack of the thread chosen; the first frame with source to show
// (the program's own, not a library's) is shown, and its variables asked for.
void Debugger::debug_call_at_stops(std::string program, std::string expression, std::function<void(const std::string&)> then) {
    s_->stop_call = {std::move(program), std::move(expression), std::move(then)};
}

// The function of the program's that is called at each stop, called now, in
// the frame that stopped; then the threads and the stack asked for (gdb
// forgets its frames as it calls a function). False: this program has none.
bool Debugger::debug_stop_call() {
    State& u = *s_;
    if (!u.stop_call.then || u.program != u.stop_call.program || !u.compiled()) return false;
    ++u.asking;
    u.dap->request("stackTrace", "{\"threadId\":" + std::to_string(u.thread) + ",\"startFrame\":0,\"levels\":1}", [this, stops = u.stops](const Dap::Message& r) {
        State& v = *s_;
        if (v.asking) --v.asking;
        if (v.state != State::kStopped || v.stops != stops) return;
        std::string frame;
        for (const json::Value f : r.body()["stackFrames"]) frame = ",\"frameId\":" + std::to_string(f["id"].integer());
        if (v.gdb) ++v.stop_calls;
        ++v.asking;
        v.dap->request("evaluate", "{\"expression\":" + json::quoted(v.stop_call.expression) + frame + ",\"context\":\"watch\"}", [this](const Dap::Message& m) {
            State& w = *s_;
            if (w.asking) --w.asking;
            if (!m.success) w.stop_calls = 0;  // (nothing was called)
            if (w.stop_call.then) w.stop_call.then(m.success ? std::string(m.body()["result"].str()) : std::string());
        });
        debug_threads();
        debug_stack();
    });
    return true;
}

void Debugger::debug_stack() {
    State& u = *s_;
    if (!u.dap || u.state != State::kStopped) return;
    u.frames.clear();
    u.vars.clear();
    u.reopen.clear();
    ++u.vars_gen;
    ++u.asking;
    const i64 thread = u.thread;
    u.frames_more = 0;
    u.dap->request("stackTrace", "{\"threadId\":" + std::to_string(thread) + ",\"startFrame\":0,\"levels\":" + std::to_string(kStackFirst) + "}", [this, thread](const Dap::Message& r) {
        State& v = *s_;
        if (v.asking) --v.asking;
        if (!r.success || v.state != State::kStopped || v.thread != thread) return;  // (another thread chosen meanwhile: its own answer counts)
        v.frames.clear();
        for (json::Value f : r.body()["stackFrames"]) v.frames.push_back(v.frame_of(f));
        v.frames_said(r.body(), kStackFirst);
        debug_map_frames();
        // (Stepping in the disassembly, the frame that stopped, source or none, and the tab stays in front.)
        const bool instructions = debug_disasm_front();
        u32 first = 0;
        while (!instructions && first < v.frames.size() && v.frames[first].path.empty()) ++first;
        // (A sanitizer's report: so said, and the frame shown the project's
        // own that it is of, past the runtime's.)
        const bool report = thread == v.stopped_thread && !v.frames.empty() && sanitizer_hook(v.frames.front().name) && v.compiled();
        if (report && !v.reason.starts_with("sanitizer")) v.reason = "sanitizer report";
        // (Another thread chosen, not the one that stopped: its first frame
        // in the project's own files, past the library's it is waiting in,
        // a vector's operator[], a mutex's wait.)
        if (const std::string root = host_.folder(); !instructions && (thread != v.stopped_thread || report) && !root.empty())
            for (u32 i = first; i < v.frames.size(); ++i)
                if (v.frames[i].path.starts_with(root + "/")) {
                    first = i;
                    break;
                }
        debug_frame(first < v.frames.size() ? first : 0, !instructions);
        if (v.board && !v.fault_looked && thread == v.stopped_thread) debug_fault_look();  // (a board's stop: at a fault?)
        if (v.board && thread == v.stopped_thread) debug_periph_stopped();  // (its peripherals read again, those shown)
        if (v.board && thread == v.stopped_thread) debug_live_resolve();    // (the live watch's expressions not known yet, asked for)
        if (v.board && thread == v.stopped_thread) host_.board_stopped(true);  // (the Kernel tab, read again)
        if (!v.chain_back.empty() && thread == v.stopped_thread) debug_chain_next();  // (debug.chain: the next session started)
        if (v.mixed && thread == v.stopped_thread) debug_mix_ask();  // (Python and native together: the other side's stack of this stop)
        if (v.origin_landing && thread == v.stopped_thread) debug_origin_landed();  // (where a value was written: the line, and what it read)
        ++gen_;
        host_.redraw();
    });
    ++gen_;
    host_.redraw();
}

// More of the call stack, past the frames read (a deep recursion's, a
// stack overflow's caller, main under a framework's frames): the next
// kStackMore, after them.
void Debugger::debug_more_frames() {
    State& u = *s_;
    if (!u.dap || u.state != State::kStopped || u.frames_more == 0 || u.snapshot()) return;
    const i64 thread = u.thread;
    const u64 stops = u.stops;
    const size_t from = u.frames.size();
    ++u.asking;
    u.dap->request("stackTrace", "{\"threadId\":" + std::to_string(thread) + ",\"startFrame\":" + std::to_string(from) + ",\"levels\":" + std::to_string(kStackMore) + "}",
                   [this, thread, stops, from](const Dap::Message& r) {
                       State& v = *s_;
                       if (v.asking) --v.asking;
                       if (!r.success || v.state != State::kStopped || v.thread != thread || v.stops != stops || v.frames.size() != from) return;
                       for (json::Value f : r.body()["stackFrames"]) v.frames.push_back(v.frame_of(f));
                       v.frames_said(r.body(), kStackMore);
                       if (v.frames.size() == from) v.frames_more = 0;  // (it had none after all)
                       debug_map_frames();
                       ++gen_;
                       host_.redraw();
                   });
}

// The GPU's waves among the threads, named by its debugger's lists: each
// one's work-group and its number in it ("GPU wave (0,0,0)/0"), after the
// program's own threads.
void Debugger::debug_name_waves() {
    State& u = *s_;
    if (!u.dap || !u.gpu || u.state != State::kStopped) return;
    debug_gpu_ask(u.gpu->waves, [this, stops = u.stops](std::vector<std::string> said) {
        State& v = *s_;
        if (v.state != State::kStopped || v.stops != stops || !v.gpu) return;
        v.wave_list = v.gpu->read_waves(said);
        v.lane_for = 0, v.vregs_for = 0, v.lanevals_for = 0;  // (a stop: asked again)
        // (A step of one wave that another's breakpoint stopped: which, said,
        // as the editor now shows the other's place.)
        if (const i64 was = std::exchange(v.wave_switch, 0)) {
            auto named = [&](i64 thread) {
                const auto g = std::ranges::find(v.wave_list, thread, &GpuWave::thread);
                return g == v.wave_list.end() ? "thread " + std::to_string(thread) : v.wave_name(*g);
            };
            std::string why = v.reason.starts_with("breakpoint") ? "hit a breakpoint" : "stopped (" + v.reason + ")";
            std::string text2 = named(v.thread) + " " + why + " while " + named(was) + " was stepped: its place is shown";
            text2[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(text2[0])));
            host_.notify(text2 + (v.freeze ? "" : " (\"Hold the other threads while stepping\" keeps a step to its own " + std::string(v.words().wave) + ")"));
        }
        // (Stopped in a wave: its lane, for the status bar's focus.)
        if (std::ranges::any_of(v.wave_list, [&](const GpuWave& g) { return g.thread == v.thread; })) debug_lanes_ask();
        if (v.waves_doc) debug_waves_fill();
        if (v.vregs_doc) debug_vregs_fill();
        if (v.lanevals_doc) debug_lanevals_fill();
        std::map<i64, std::string> waves;
        for (const GpuWave& g : v.wave_list)
            if (!g.group.empty()) waves[g.thread] = "GPU " + v.wave_name(g);
        if (waves.empty()) return;
        for (State::Thread& t : v.threads)
            if (const auto it = waves.find(t.id); it != waves.end()) t.name = it->second, t.wave = true;
        std::ranges::stable_partition(v.threads, [](const State::Thread& t) { return !t.wave; });
        ++gen_;
        host_.redraw();
    });
}

// A thread chosen in the Debug tab: its stack shown (and the steps are its).
void Debugger::debug_thread(u32 i) {
    State& u = *s_;
    if (i >= u.threads.size() || u.state != State::kStopped) return;
    u.thread = u.threads[i].id;
    if (u.snapshot()) {  // (a dump's: as it was)
        u.frames = i < u.snap_frames.size() ? u.snap_frames[i] : std::vector<State::Frame>{};
        u32 first = 0;
        while (first < u.frames.size() && u.frames[first].path.empty()) ++first;
        debug_frame(first < u.frames.size() ? first : 0, true);
        ++gen_;
        host_.redraw();
        return;
    }
    debug_stack();
    if (u.waves_doc) debug_waves_fill();  // (its lanes)
    if (u.vregs_doc) debug_vregs_fill();
    if (u.lanevals_doc) debug_lanevals_fill();
}

// A variable (or a scope) opened: its members, a level below it.
void Debugger::debug_expand(u32 i) {
    State& u = *s_;
    if (i >= u.vars.size() || !u.dap || u.vars[i].ref <= 0) return;
    State::Var& var = u.vars[i];
    if (var.open) {  // shut: what is under it goes
        var.open = false;
        size_t end = i + 1;
        while (end < u.vars.size() && u.vars[end].depth > var.depth) ++end;
        u.vars.erase(u.vars.begin() + i + 1, u.vars.begin() + static_cast<std::ptrdiff_t>(end));
        ++gen_;
        host_.redraw();
        return;
    }
    var.open = true;
    if (var.value == "(read when opened)") var.value.clear();  // (an expensive scope's, read now)
    const u64 gen = u.vars_gen;
    const i64 ref = var.ref, chunk = var.chunk, chunk_count = var.chunk_count, indexed = var.indexed;
    const u32 depth = var.depth + 1;
    debug_variables(ref, var.named, [this, gen, ref, chunk, depth](std::vector<DebugVar> got) {
        State& v = *s_;
        if (gen != v.vars_gen) return;
        // (Where its parent is now: the list may have changed meanwhile.)
        size_t at = 0;
        while (at < v.vars.size() && !(v.vars[at].ref == ref && v.vars[at].chunk == chunk && v.vars[at].depth + 1 == depth && v.vars[at].open)) ++at;
        if (at == v.vars.size()) return;
        // (gdb gives a pointer to a struct one child, its pointee, "value"
        // or "*it", that must be opened again: its members at once instead.)
        if (v.gdb && chunk < 0 && got.size() == 1 && got[0].ref > 0 && (got[0].name == "value" || got[0].name.starts_with("*")) && pointer_value(v.vars[at].value)) {
            v.vars[at].ref = got[0].ref;
            v.vars[at].named = got[0].named;
            v.vars[at].indexed = got[0].indexed;
            v.vars[at].open = false;
            return debug_expand(static_cast<u32>(at));
        }
        std::vector<State::Var> kids;
        // (A core's registers, in a Registers scope or one of its groups:
        // whole numbers in hex, and the status registers put into words:
        // xPSR's flags and exception, CONTROL, PRIMASK, mstatus, mcause.)
        const bool registers = v.vars[at].depth <= 1 && v.vars[at].name.find("egister") != std::string::npos;
        for (DebugVar& x : got) {
            std::string value = std::move(x.value);
            for (size_t nl = 0; (nl = value.find_first_of("\r\n", nl)) != std::string::npos; ++nl)  // (one row: a JavaScript function's value is its source)
                value.replace(nl, std::min(value.find_first_not_of(" \t\r\n", nl), value.size()) - nl, " ");
            if (registers && !value.empty() && std::ranges::all_of(value, [](char c) { return std::isdigit(static_cast<unsigned char>(c)) || c == '-'; })) {
                u64 n = 0;
                if (register_value(value, &n)) {
                    char b[24];
                    std::snprintf(b, sizeof b, "0x%0*llx", n >> 32 ? 16 : 8, static_cast<unsigned long long>(n));
                    value = b;
                }
            }
            if (u64 n = 0; registers && register_value(value, &n))
                if (const std::string words = core_reg_words(x.name, n); !words.empty()) value += "  " + words;
            if (!x.type.empty() && value.size() < 40) value += "  (" + x.type + ")";
            kids.push_back({std::move(x.name), std::move(value), x.ref, depth, false, ref, x.addr, x.named, x.unreadable});
            kids.back().indexed = x.indexed, kids.back().chunk = x.chunk, kids.back().chunk_count = x.chunk_count, kids.back().expr = std::move(x.expr);
        }
        // gdb gives a map's (libstdc++'s printer's) entries as keys and values
        // one after another, [0] a key, [1] its value: as pairs, [key] = value.
        // (A row of a big map's: the map's own value says so; its rows are even.)
        size_t owner = at;
        while (owner > 0 && v.vars[owner].chunk >= 0) {
            const u32 d = v.vars[owner].depth;
            while (owner > 0 && v.vars[owner].depth >= d) --owner;
        }
        const std::string& of = v.vars[owner].value;
        const bool mapping = of.starts_with("std::map with") || of.starts_with("std::unordered_map with") || of.starts_with("std::multimap with") ||
                             of.starts_with("std::unordered_multimap with") || of.starts_with("std::__debug::map with");
        if (v.gdb && mapping && kids.size() % 2 == 0 && std::ranges::none_of(kids, [](const State::Var& k) { return k.chunk >= 0; })) {
            std::vector<State::Var> pairs;
            for (size_t k = 0; k + 1 < kids.size(); k += 2) {
                State::Var e = kids[k + 1];
                e.name = "[" + kids[k].value.substr(0, kids[k].value.find("  (")) + "]";
                pairs.push_back(std::move(e));
            }
            kids = std::move(pairs);
        }
        v.vars.insert(v.vars.begin() + static_cast<std::ptrdiff_t>(at + 1), kids.begin(), kids.end());
        v.values_mark();
        // (Those open before the frame was read again, opened again.)
        if (!v.reopen.empty()) {
            std::vector<std::pair<i64, i64>> again;  // (each by its reference and row)
            for (size_t k = at + 1; k < at + 1 + kids.size(); ++k)
                if (v.vars[k].ref > 0 && v.reopen.contains(v.var_path(k))) again.emplace_back(v.vars[k].ref, v.vars[k].chunk);
            for (const auto& [r, c] : again)
                for (size_t k = 0; k < v.vars.size(); ++k)
                    if (v.vars[k].ref == r && v.vars[k].chunk == c && v.vars[k].depth == depth && !v.vars[k].open) {
                        debug_expand(static_cast<u32>(k));
                        break;
                    }
        }
        ++gen_;
        host_.redraw();
    }, indexed, chunk, chunk_count);
    ++gen_;
    host_.redraw();
}

// A watch's members opened (k < 0), or one of them (its kid k), as a
// variable's are; or shut, what is under it gone.
void Debugger::debug_watch_open(u32 w, i32 k) {
    State& u = *s_;
    if (w >= u.watches.size() || !u.dap || u.state != State::kStopped) return;
    State::Watch& watch = u.watches[w];
    const bool whole = k < 0;
    if (!whole && static_cast<size_t>(k) >= watch.kids.size()) return;
    State::Var* var = whole ? nullptr : &watch.kids[static_cast<size_t>(k)];
    const i64 ref = whole ? watch.ref : var->ref, named = whole ? watch.named : var->named, indexed = whole ? watch.indexed : var->indexed;
    const i64 chunk = whole ? -1 : var->chunk, chunk_count = whole ? 0 : var->chunk_count;
    if (ref <= 0) return;
    const bool open = whole ? watch.open : var->open;
    const u32 depth = whole ? 1 : var->depth + 1;
    if (open) {  // shut
        if (whole) {
            watch.open = false;
            watch.kids.clear();
        } else {
            var->open = false;
            size_t end = static_cast<size_t>(k) + 1;
            while (end < watch.kids.size() && watch.kids[end].depth >= depth) ++end;
            watch.kids.erase(watch.kids.begin() + k + 1, watch.kids.begin() + static_cast<std::ptrdiff_t>(end));
        }
        ++gen_;
        host_.redraw();
        return;
    }
    (whole ? watch.open : var->open) = true;
    const u64 gen = u.watch_gen;
    const std::string expr = watch.expr;
    debug_variables(ref, named, [this, gen, w, expr, ref, chunk, depth, whole](std::vector<DebugVar> got) {
        State& v = *s_;
        if (gen != v.watch_gen || w >= v.watches.size() || v.watches[w].expr != expr) return;
        State::Watch& x = v.watches[w];
        // (Where what was opened is now.)
        size_t at = 0;
        if (!whole) {
            while (at < x.kids.size() && !(x.kids[at].ref == ref && x.kids[at].chunk == chunk && x.kids[at].depth + 1 == depth && x.kids[at].open)) ++at;
            if (at == x.kids.size()) return;
            ++at;
        }
        std::vector<State::Var> kids;
        for (DebugVar& d : got) {
            std::string value = std::move(d.value);
            if (!d.type.empty() && value.size() < 40) value += "  (" + d.type + ")";
            kids.push_back({std::move(d.name), std::move(value), d.ref, depth, false, ref, d.addr, d.named, d.unreadable});
            kids.back().indexed = d.indexed, kids.back().chunk = d.chunk, kids.back().chunk_count = d.chunk_count, kids.back().expr = std::move(d.expr);
        }
        x.kids.insert(x.kids.begin() + static_cast<std::ptrdiff_t>(at), kids.begin(), kids.end());
        ++gen_;
        host_.redraw();
    }, indexed, chunk, chunk_count);
    ++gen_;
    host_.redraw();
}

// What the debugger has said: answers' callbacks run, then its events.
// What the debuggers have said: the front session's, then each other's in
// its place for a moment. One of them that has stopped comes to the front
// (the one there is kept aside in its place); one that has ended goes.
void Debugger::debug_sync() {
    State& u = *s_;
    debug_board_freed();  // (what waited for the last board session's probe to be let go)
    debug_live_take();
    bool stopped = false;
    debug_sync_session(&stopped);
    debug_pause_overdue();
    debug_request_overdue();
    if (u.log_doc && u.dap && u.dap->log_count() != u.log_seen) debug_log_fill();
    for (size_t i = 0; i < u.others.size();) {
        std::swap(u.session(), u.others[i]);
        u.background = true;
        stopped = false;
        debug_sync_session(&stopped);
        u.background = false;
        if (!u.dap && !(u.snapshot() && u.state != State::kIdle)) {  // (ended; a dump stays until it is closed)
            std::swap(u.session(), u.others[i]);
            // (A program that ended before a worker or process of its own shown
            // now: what it printed stays to be read, before what that one did.)
            if (std::vector<std::string>& said = u.others[i].output; u.script && u.others[i].script == u.script && !said.empty()) {
                u.output.insert(u.output.begin(), std::make_move_iterator(said.begin()), std::make_move_iterator(said.end()));
                ++gen_;
                host_.redraw();
            }
            u.others.erase(u.others.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        if (!stopped) std::swap(u.session(), u.others[i]);
        ++i;
    }
    if (u.con_changed) debug_console_fill(false);
    for (std::string& args : std::exchange(u.children, {})) debug_py_child(args);
    for (const auto& [by, args] : std::exchange(u.script_children, {})) debug_script_child(*by, args);
    debug_mix_sync();
    if (u.live_doc && u.live_state != static_cast<int>(u.state)) debug_live_refill();  // (the live watch's heading says running or stopped)
    ++gen_;
    host_.redraw();
}

void Debugger::debug_sync_session(bool* stopped) {
    State& u = *s_;
    if (!u.dap) return;
    if (u.pause_again_ns && u.state == State::kRunning && now_ns() >= u.pause_again_ns) debug_pause_ask();
    for (const Dap::Message& m : u.dap->poll()) {
        const json::Value b = m.body();
        if (m.type == "request" && m.name == "runInTerminal") {  // the program, in a terminal tab
            std::string arguments;
            if (m.doc) json::dump(arguments, m.doc->root()["arguments"]);
            const std::string answer = debug_in_terminal(arguments);
            u.dap->respond(m, !answer.empty(), answer.empty() ? std::string_view("{}") : std::string_view(answer));
        } else if (m.type == "request") {  // (it asks for something blit does not do: another session)
            u.dap->respond(m, false);
        } else if (m.name == "initialized") {
            u.state = State::kRunning;
            u.gdb = u.dap->errors().find(kGdbSays) != std::string::npos;  // (said before it started: here by now)
            u.gpu = gpu_debugger_started(u.dap->errors());
            if (const std::string why = gpu_debugger_trouble(u.dap->errors()); !why.empty()) {
                u.print_style = 2;
                u.print("[" + why + "]\n");
                u.print_style = 0;
                host_.notify(why, 1);
            }
            u.used = !u.python.empty() ? "debugpy" : u.script ? u.script->name : u.gpu ? std::string(u.gpu->name) : u.board ? "gdb" : u.adapter.ends_with("--matlab-dap") ? "MATLAB's" : debug_simulation() ? "the simulator's" : u.adapter.find(" --bundle-dap ") != std::string::npos ? "the debug bundle" : !u.adapter.empty() && u.adapter != "lldb-dap" && u.adapter != "gdb" ? adapter_name(u.adapter) : u.gdb ? "gdb" : "lldb-dap";
            // A run configuration's commands for the debugger, before the
            // breakpoints and the program's start (an attach's, once it is
            // attached: debug_begin).
            if (u.how != "attach") debug_send_after();
            if (nan_traps_ && u.how == "launch" && u.compiled() && !u.board && !u.rr) debug_send_fpe();
            if (u.remote.empty() && u.compiled())  // (the sources the paths map says are here: the breakpoints set in them found)
                for (const auto& [from, to] : host_.source_maps()) debug_send_source_map(from, to);
            for (const auto& [path, lines] : u.breaks) debug_send_breaks(path);
            debug_send_functions();
            debug_send_instructions();
            debug_send_exceptions();
            debug_signals_apply();
            debug_locks_begin();
            if (u.freeze && u.gdb) u.dap->request("evaluate", "{\"expression\":\"set scheduler-locking on\",\"context\":\"repl\"}");
            if (const auto launch = std::exchange(u.launch, nullptr)) launch();
            u.dap->request("configurationDone", "{}", [this](const Dap::Message&) {
                s_->on_its_way = true;
                if (std::exchange(s_->pause_due, false)) debug_command("pause");
            });
            // (As other clients do, the threads are asked for once now: lldb-dap answers the
            // first such question with those it had at the start, whenever it is asked.)
            u.dap->request("threads");
        } else if (m.name == "stopped") {
            if (std::exchange(u.stop_calls, u.stop_calls ? u.stop_calls - 1 : 0) && b["reason"].str() == "function call") continue;  // (blit's call has returned)
            u.pause_ns = u.pause_again_ns = 0;
            if ((u.board || u.rr) && debug_board_stopped(b)) continue;  // (a board's, a replay's: on to main)
            if (u.sweep != State::kSweepNone && debug_sweep_stopped(b)) continue;  // (a recording gone through: on to its next part)
            if (u.origin_watch) debug_origin_stopped(b);  // (back where a value was written: kept, once its stack is in)
            u.py_snap.clear(), u.py_snap_why.clear(), u.tid_of.clear(), u.py_job.reset(), u.py_tid = 0;
            if (u.mixed && u.python.empty() && debug_mix_stopped(b)) continue;  // (the native side's stop of its own: its attach, a look at a thread)
            debug_live_forget();
            ++u.stops;
            u.state = State::kStopped;
            u.dap->deadlines_from_now();  // (what was asked while it ran is answered now: waited for from here)
            *stopped = true;
            if (!u.run_to_path.empty()) {  // (run to the cursor: that breakpoint goes)
                const std::string path = std::exchange(u.run_to_path, {});
                debug_send_breaks(path);
            }
            const i64 stepped = std::exchange(u.stepped, 0);
            u.thread = u.stopped_thread = b["threadId"].integer(u.thread);
            u.reason = u.dump ? std::string("crash") : std::string(b["reason"].str());
            u.wave_switch = u.gpu && stepped && u.thread != stepped && u.reason != "step" ? stepped : 0;  // (another wave's stop while one was stepped: said, debug_name_waves)
            if (!u.reason_next.empty()) u.reason = std::exchange(u.reason_next, {});
            // (What more there is to say: an exception's name, say. A breakpoint's
            // is only its number, lldb's "breakpoint 1.1": its line is in front.)
            const bool a_breakpoint = u.reason == "breakpoint" || u.reason.ends_with(" breakpoint");
            if (const std::string_view text = b["text"].str(); !text.empty() && !a_breakpoint) u.reason += ": " + std::string(text);
            u.exception.clear(), u.exception_lines.clear();
            u.fault_clear();  // (a board's: looked for once its stack is in, debug_fault_look)
            u.at_break = b["hitBreakpointIds"].is_array() && b["hitBreakpointIds"].size() > 0;
            // (A breakpoint of the debugger's for an exception filter, gdb's at a
            // C++ throw: an exception, the filter's label what it is.)
            if (u.reason == "breakpoint" && !u.catches.empty()) {
                std::string label;
                for (const json::Value id : b["hitBreakpointIds"]) {  // (each of them one: not where one of the user's is too)
                    const auto c = u.catches.find(id.integer());
                    if (c == u.catches.end()) {
                        label.clear();
                        break;
                    }
                    label = c->second;
                }
                if (!label.empty()) u.reason = "exception", u.exception = label;
            }
            if (b["reason"].str() == "exception") debug_exception_info(u.thread);
            if (u.gdb && u.reason == "signal") debug_signal_info(u.thread);
            if (a_breakpoint) debug_cond_failed();  // (a condition it could not evaluate, said before the stop)
            u.said_since.clear();  // (what is said from here on: of this stop, or the next)
            // Every thread there is (each one's stack can be chosen), and the stack of the one that stopped.
            if (debug_stop_call()) continue;  // (which asks for them after)
            debug_threads();
            debug_stack();
        } else if (m.name == "continued") {
            if (u.stop_calls) continue;  // (for that call alone)
            u.state = State::kRunning;
            u.mixed_first_stop = false;  // (attached and going on: what stops it now is the program's)
            u.said_since.clear();
            u.frames.clear();
            u.threads.clear();
            u.vars.clear();
            u.exception.clear(), u.exception_lines.clear();
            u.fault_clear();
        } else if (m.name == "breakpoint") {
            debug_break_event(b);
        } else if (m.name == "process") {
            u.going = true;
            u.process_id = b["systemProcessId"].integer();
            if (!u.python.empty() && u.mixed_next && u.process_id > 0) {  // (Python and native together: the native debugger attached once the sessions are heard from)
                u.mixed_next = false;
                u.mixed = true, u.mixed_pid = u.process_id;
                u.mix_attach.push_back(u.process_id);
            }
        } else if (m.name == "debugpyAttach") {  // (a child process of the program's, under debugpy too: a session of its own)
            std::string args;
            if (m.doc) json::dump(args, m.doc->root()["body"]);
            if (!args.empty()) static_cast<State&>(u).children.push_back(std::move(args));
        } else if (m.name == "blitSimStopped") {  // (a simulation's time, and its waves: before its stop, or as they are ready)
            if (u.sim_stopped) u.sim_stopped(static_cast<u64>(std::max<i64>(0, b["ps"].integer())), std::string(b["waves"].str()), b["making"].boolean());
        } else if (m.name == "blitChild" && u.script) {
            std::string args;
            if (m.doc) json::dump(args, m.doc->root()["body"]);
            static_cast<State&>(u).script_children.emplace_back(u.script, std::move(args));
        } else if (m.name == "capabilities") {  // (what it can do, said again: lldb-dap says it can restart once it has launched)
            if (const json::Value r = b["capabilities"]["supportsRestartRequest"]; r.exists()) u.can_restart = r.boolean();
        } else if (m.name == "output") {
            const std::string_view cat = b["category"].str();
            // (Blit's own among it: lldb's word of a lock taken, left out; the
            // marks on what the logpoints say, each kept for their tab.)
            std::string words(b["output"].str());
            if (const size_t ends = u.draining ? words.find(kOutputEnds) : std::string::npos; ends != std::string::npos) {
                words.erase(ends);  // (after a last line the program did not end, on that line)
                u.end_soon = true;
                if (words.empty()) continue;
            }
            if (u.locks && !u.gdb && cat == "console" && !words.empty()) {
                for (const LockEvent& e : u.lock_feed.take_console(&words)) u.locks->add(e);
                if (words.empty()) continue;
            }
            for (const LogSaid& said : log_take(&words)) u.logs.add(said, now_ns());
            if (cat != "stdout" || u.gdb) {  // (the debugger's own words: a condition it could not evaluate is said there)
                u.said_since += words;
                if (u.said_since.size() > 4096) u.said_since.erase(0, u.said_since.size() - 4096);
                if (u.state == State::kStopped && (u.reason == "breakpoint" || u.reason.ends_with(" breakpoint"))) debug_cond_failed();  // (said after the stop)
            }
            // (gdb tells of breakpoints in a program it has not loaded yet,
            // "No source file named ...", as if the program had said it.)
            // (And after, its word that it has put a breakpoint somewhere: "Breakpoint 2 at 0x...: file f.c, line 7.")
            const bool gdb_own = u.gdb && cat == "stdout" && (!u.going || gdb_breakpoint_said(words));
            // (gdb fetching a library's debug info from debuginfod: said, as it takes a while.)
            if (const std::string_view o = words; u.gdb && o.starts_with("Downloading ") && (o.find("debug info") != std::string_view::npos || o.find("source file") != std::string_view::npos))
                host_.notify(std::string(o.substr(0, o.find('\n'))));
            // (Nor lldb's word of the commands blit gave it for the program's terminal, as it runs them.)
            const std::string_view out = words;
            const bool for_tty = !u.tty.empty() && cat == "console" &&
                                 ((out == "Running preRunCommands:\n" && u.over.find("preRunCommands") == std::string::npos) ||
                                  (out.starts_with("(lldb) settings set target.") && out.find(u.tty) != std::string_view::npos));
            // (In the debug console, the program's errors and what the debugger
            // says as an error stand out, and the debugger's own word is quieter.)
            u.print_style = cat == "stderr" || cat == "important" ? 2 : cat == "console" || gdb_own ? 4 : 0;
            // (What the debugger says before the program runs is of itself, the
            // debug console's alone: lldb-dap 23's greeting, "Attached to
            // process 4242." Once it runs, its "console" lines are the
            // program's run too, a logpoint's message, how it ended.)
            const bool own_start = cat == "console" && !u.going;
            if (!for_tty && (cat == "important" || own_start || gdb_own)) {
                const std::string_view text = words;
                for (size_t at = 0; at < text.size();) {
                    const size_t nl = std::min(text.find('\n', at), text.size());
                    u.said.emplace_back(std::string(text.substr(at, nl - at)), u.print_style);
                    at = nl + 1;
                }
            } else if (!for_tty && cat != "telemetry") {
                u.print(out);
            }
            u.print_style = 0;
        } else if (m.name == kLockEvent) {  // (gdb's word of a lock taken or let go of)
            LockEvent e;
            if (!u.locks) continue;
            if (std::string why; u.lock_feed.take_event(b, &e, &why)) u.locks->add(e);
            else if (u.locks_why.empty()) u.locks_why = why;
        } else if (m.name == "exited") {
            u.exit_code = static_cast<int>(b["exitCode"].integer(-1));
            u.exit_said = "[exited with code " + std::to_string(u.exit_code) + "]\n";
            if (!u.drains()) u.print(std::exchange(u.exit_said, {}));
        } else if (m.name == "terminated") {
            if (!u.drains()) {
                u.end_soon = true;
            } else if (!std::exchange(u.draining, true)) {
                const std::string say = "python import os; os.write(1, b'" + std::string(kOutputEnds) + "\\n')";
                u.dap->request("evaluate", "{\"expression\":" + json::quoted(say) + ",\"context\":\"repl\"}", [this](const Dap::Message& r) {
                    if (!r.success) s_->end_soon = true;
                });
            }
        }
    }
    if (!u.exit_said.empty() && (u.end_soon || u.dap->ended())) {
        if (!u.partial.empty()) u.print("\n");
        u.print(std::exchange(u.exit_said, {}));
    }
    if (u.locks && (u.state == State::kStopped || u.end_soon))  // (the last lock before it stopped)
        if (const auto e = u.lock_feed.last()) u.locks->add(*e);
    if (u.state == State::kStopped && u.locks && std::exchange(u.locks_wait, false))
        u.dap->request("evaluate", "{\"expression\":" + json::quoted(lock_enable_command()) + ",\"context\":\"repl\"}");
    if (u.state == State::kStopped) u.lock_record ? debug_locks_begin() : debug_locks_end();  // (turned on or off as it ran)
    if (u.fault_names && u.fault_names->done) debug_fault_take();  // (a fault's addresses named)
    for (auto& [text, style] : u.said) {  // (to the debug console: every session's)
        if (!text.empty() && text.back() == '\r') text.pop_back();
        u.say(std::move(text), style);
    }
    u.said.clear();
    if (u.partial != u.con_partial) {  // (a line the program has not ended yet: a prompt waiting for what is typed, say)
        u.con_partial = u.partial;
        u.con_changed = true;
    }
    if (u.end_soon) {
        u.end_soon = false;
        debug_end();
        return;
    }
    if (u.dap && u.dap->ended()) {  // the debugger itself went
        if (u.state == State::kStarting || u.exit_code < 0) {
            std::string why = without_formatter_lines(u.dap->errors());
            const std::string missing = debugger_missing(why, u.remote);
            if (const size_t said = why.find(kGdbSays); said != std::string::npos) why.erase(said, std::min(why.size(), why.find('\n', said) + 1) - said);  // (with its new line)
            while (!why.empty() && (why.back() == '\n' || why.back() == '\r')) why.pop_back();
            if (const size_t nl = why.rfind('\n'); nl != std::string::npos) why = why.substr(nl + 1);
            if (!u.python.empty() && (why.find("No module named 'debugpy'") != std::string::npos || why.find("No module named debugpy") != std::string::npos)) {
                // (There, the Python it was is the one the error names: Python
                // starts its message with its own path.)
                const std::string py = host_.python_named(u.remote.empty() ? u.python : why.substr(0, why.find(": ")), host_.build_root());
                why = "debugpy is not installed for " + py + (py.starts_with("uv run") ? " (uv add --dev debugpy)" : "") + host_.py_debugpy_why(u.remote);
            }
            if (!missing.empty()) why = missing;
            if (u.how == "attach" && (why.find("not permitted") != std::string::npos || why.find("ptrace:") != std::string::npos)) why += ptrace_hint(u.remote);
            if (u.how == "attach" && why.empty() && u.state == State::kStarting) why = "the debugger ended before it attached to " + std::to_string(u.pid);
            if (u.error.empty() && !why.empty()) u.error = why;
        }
        debug_end();
    }
    ++gen_;
    host_.redraw();
}

// Stopped at a breakpoint whose condition the debugger could not evaluate
// (it stops there as if there were none): said as the stop's reason, on
// the line and in the Debug tab, and on the breakpoint, which Shift+F9
// changes. (Not a silent stop that reads as the condition holding.)
void Debugger::debug_cond_failed() {
    State& u = *s_;
    std::string cond, why;
    i64 id = 0;
    if (!cond_failure(u.said_since, &cond, &why, &id)) return;
    u.said_since.clear();  // (said: once)
    State::Break* hit = nullptr;
    for (auto& [path, lines] : u.breaks)
        for (auto& [l, b] : lines) {
            if (b.cond.empty() || b.off) continue;
            if ((id && b.id == id && b.by == u.dap.get()) || (!cond.empty() && b.cond == cond && !hit)) hit = &b;
        }
    if (hit) {
        hit->failed = why;
        if (cond.empty()) cond = hit->cond;
    }
    u.reason = "the condition " + (cond.empty() ? std::string() : cond + " ") + "could not be evaluated: " + why;
    ++gen_;
    host_.redraw();
}

void Debugger::debug_evaluate(const std::string& start) {
    State& u = *s_;
    if (!u.dap || u.state != State::kStopped) return;
    host_.ask(Host::kText, "Evaluate", start.empty() ? host_.expr_at_cursor() : start, [this](const std::string& e) {
        State& v = *s_;
        if (!v.dap || e.empty()) return;
        const std::string frame = v.frame < v.frames.size() ? ",\"frameId\":" + std::to_string(v.frames[v.frame].id) : std::string();
        ++v.asking;  // (debug_wait waits for the answer too)
        v.dap->request("evaluate", "{\"expression\":" + json::quoted(e) + frame + ",\"context\":\"watch\"}", [this, e](const Dap::Message& m) {
            State& w = *s_;
            if (w.asking) --w.asking;
            const std::string said = e + " = " + (m.success ? std::string(m.body()["result"].str()) : "(" + m.message + ")");
            w.print(said + "\n");
            // (Said where it was asked too: the console, where it is kept,
            // may be shut. A long answer cut, the console has it whole.)
            if (!m.success || !m.body()["result"].str().empty()) host_.notify(said.size() > 400 ? said.substr(0, 400) + "\xE2\x80\xA6 (the debug console has it all)" : said, m.success ? 0 : 1);
            ++gen_;
            host_.redraw();
        });
    });
    host_.find_on_tab([this](const std::string& typed) { debug_complete(typed); });  // (Tab: what the debugger would complete it with)
}

bool Debugger::debug_python_paused() const { return s_->dap && s_->state == State::kStopped && !s_->python.empty(); }

namespace {



// A Python string literal of `s`.
std::string py_literal(std::string_view s) {
    std::string out = "'";
    for (const char c : s) {
        if (c == '\\' || c == '\'') out += '\\', out += c;
        else if (c == '\n') out += "\\n";
        else out += c;
    }
    return out + "'";
}

// The folder on the program's machine (`remote`: its prefix, "" for this
// one) for a file it writes, as that machine names it.
std::string debug_tmp(const std::string& remote) {
    const std::string at = private_tmp_on(remote.empty() ? std::string("/") : remote + "/");
    std::string host, there;
    return split_remote(at, &host, &there) ? there : at;
}

}  // namespace

// A value of the paused Python program (an expression in the frame shown)
// as a table: written as CSV where the program runs, by the program
// (pyvalue.hpp's writer), the file's path said once it is.
void Debugger::debug_table(const std::string& expr, std::function<void(const std::string& path, const std::string& why)> done) {
    State& u = *s_;
    if (!u.dap || u.state != State::kStopped || u.python.empty()) return done({}, "the program is not paused under debugpy");
    static u32 count = 0;
    const std::string dir = debug_tmp(u.remote);
    if (dir.empty()) return done({}, "there is no folder for its file (not connected?)");
    std::string path = dir + "/blit-value-" + std::to_string(::getpid()) + "-" + std::to_string(++count) + ".csv";
    // (One expression: exec of the writer, given the value and the path.)
    const std::string py = "__import__('builtins').exec(" + py_literal(std::string(kPyValues) + "_blit_file(path, _blit_table, x)\n") + ", {'x': (" + expr + "), 'path': " + py_literal(path) + "})";
    const std::string frame = u.frame < u.frames.size() ? ",\"frameId\":" + std::to_string(u.frames[u.frame].id) : std::string();
    ++u.asking;
    u.dap->request("evaluate", "{\"expression\":" + json::quoted(py) + frame + ",\"context\":\"repl\"}", [this, path, done](const Dap::Message& m) {
        State& w = *s_;
        if (w.asking) --w.asking;
        if (!m.success) {
            std::string why = m.message.empty() ? std::string(m.body()["result"].str()) : m.message;
            if (const size_t nl = why.find_last_not_of("\n "); nl != std::string::npos) why.resize(nl + 1);
            if (const size_t last = why.rfind('\n'); last != std::string::npos) why = why.substr(last + 1);
            return done({}, why);
        }
        done(w.remote + path, {});
    });
}

bool Debugger::debug_python(std::string_view code, std::string_view ask, std::function<void(bool ok, const std::string& text)> then) {
    State& u = *s_;
    if (!debug_python_paused() || u.frames.empty()) return false;
    // (One expression, its answer in hexadecimal: what an evaluate gives is a value's repr.)
    const std::string py = "(lambda own, names: (__import__('builtins').exec(" + py_literal(code) + ", own), own['answer'](names, __import__('json').loads(" + py_literal(ask) +
                           ")))[1].encode().hex())({'__name__': 'blit'}, {**globals(), **locals()})";
    const std::string frame = u.frame < u.frames.size() ? ",\"frameId\":" + std::to_string(u.frames[u.frame].id) : std::string();
    ++u.asking;
    u.dap->request("evaluate", "{\"expression\":" + json::quoted(py) + frame + ",\"context\":\"repl\"}", [this, then = std::move(then)](const Dap::Message& m) {
        State& w = *s_;
        if (w.asking) --w.asking;
        const std::string_view said = m.body()["result"].str();
        if (!m.success) {
            const std::string_view why = str_trim(m.message.empty() ? said : std::string_view(m.message));
            return then(false, std::string(why.substr(why.rfind('\n') + 1)));  // (a traceback's last line; npos + 1: all of it)
        }
        auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
        std::string text;
        for (size_t k = 0; k + 1 < said.size();) {
            const int high = digit(said[k]), low = digit(said[k + 1]);
            if (high < 0 || low < 0) ++k;  // (its quotes)
            else text += static_cast<char>(high * 16 + low), k += 2;
        }
        then(!text.empty(), text);
    });
    return true;
}

// A variable of the Variables (one of the frame's own, not a member) as a table.
void Debugger::debug_var_table(u32 var) {
    State& u = *s_;
    if (var >= u.vars.size()) return;
    const State::Var& v = u.vars[var];
    if (u.python.empty()) return host_.notify("A value is shown as a table from a Python program paused under debugpy", 1);
    if (v.depth > 0) return host_.notify("A member: put the cursor on it in the code (" + v.name + " of what), and Show the value at the cursor", 1);
    host_.show_value_table(v.name);
}

void Debugger::debug_picture(const std::string& expr, std::function<void(const std::string& path, const std::string& why)> done) {
    State& u = *s_;
    if (!u.dap || u.state != State::kStopped || u.python.empty()) return done({}, "the program is not paused under debugpy");
    static u32 count = 0;
    const std::string dir = debug_tmp(u.remote);
    if (dir.empty()) return done({}, "there is no folder for its file (not connected?)");
    std::string path = dir + "/blit-picture-" + std::to_string(::getpid()) + "-" + std::to_string(++count) + ".npy";
    // One expression (an evaluate takes no statements): numpy's save of it as
    // an array (a torch tensor's from wherever it is), channels first moved
    // last, as the kernel's helper does.
    // (The file made first, for this user only.)
    const std::string py = "(lambda np, os, x: os.close(os.open(" + json::quoted(path) + ", os.O_CREAT | os.O_WRONLY, 0o600)) or np.save(" + json::quoted(path) +
                           ", (lambda a: np.moveaxis(a, 0, -1) if a.ndim == 3 and a.shape[0] in (1, 3, 4) and a.shape[2] > 4 else a)"
                           "(np.asarray(x.detach().cpu() if hasattr(x, 'detach') else x))))(__import__('numpy'), __import__('os'), (" +
                           expr + "))";
    const std::string frame = u.frame < u.frames.size() ? ",\"frameId\":" + std::to_string(u.frames[u.frame].id) : std::string();
    ++u.asking;
    u.dap->request("evaluate", "{\"expression\":" + json::quoted(py) + frame + ",\"context\":\"repl\"}", [this, path, done](const Dap::Message& m) {
        State& w = *s_;
        if (w.asking) --w.asking;
        if (!m.success) {
            std::string why = m.message.empty() ? std::string(m.body()["result"].str()) : m.message;
            if (const size_t nl = why.find_last_not_of("\n "); nl != std::string::npos) why.resize(nl + 1);
            if (const size_t last = why.rfind('\n'); last != std::string::npos) why = why.substr(last + 1);  // (a traceback's last line: what went wrong)
            return done({}, why);
        }
        done(w.remote + path, {});
    });
}

// A value read whole (debug_value_tree): each member asked for, and what
// each pointer points at, once for each place (a list that comes back to
// where it began, or a tree's parent pointers, end there).
void Debugger::debug_value_tree(const std::string& expr, std::function<void(std::shared_ptr<ValueNode>, const std::string& why)> done) {
    State& u = *s_;
    if (!u.dap || u.state != State::kStopped) return done(nullptr, "the program is not paused in the debugger");
    struct Walk : std::enable_shared_from_this<Walk> {
        Debugger* d = nullptr;
        std::shared_ptr<ValueNode> root;
        std::set<u64> seen;
        u32 nodes = 1, left = 0;
        std::function<void(std::shared_ptr<ValueNode>, const std::string&)> done;
        static bool is_pointer(const std::string& type, const std::string& value) {
            const std::string t = trimmed(type);
            return (t.ends_with('*') || t.ends_with("* const")) && value.find("0x") != std::string::npos;
        }
        void open(const std::shared_ptr<ValueNode>& n, i64 ref, i64 named, u32 depth, bool through, i64 indexed = 0, i64 start = -1, i64 count = 0) {
            if (!d->s_->dap) return;
            ++left;
            d->debug_variables(ref, named, [self = shared_from_this(), n, depth, through](std::vector<DebugVar> got) { self->take(n, depth, through, std::move(got)); }, indexed, start, count);
        }
        void take(const std::shared_ptr<ValueNode>& n, u32 depth, bool through, std::vector<DebugVar> got) {
            // (gdb gives a pointer to a struct one child, "*it" or "value", its
            // pointee: its members are the pointer's, as lldb-dap gives them.)
            if (n->pointer && !through && got.size() == 1 && got[0].ref > 0 && (got[0].name == "value" || got[0].name.starts_with("*"))) {
                open(n, got[0].ref, got[0].named, depth, true, got[0].indexed);
            } else {
                bool chunked = false;
                for (DebugVar& x : got) {
                    // (A big array's rows of elements: the first row's read, as its
                    // members, and the rest left out, as the node count would leave them.)
                    if (x.chunk >= 0) {
                        if (chunked) n->cut = true;
                        else open(n, x.ref, 0, depth, through, 0, x.chunk, x.chunk_count);
                        chunked = true;
                        continue;
                    }
                    if (nodes >= kValueNodes) {
                        n->cut = true;
                        break;
                    }
                    ++nodes;
                    auto k = std::make_shared<ValueNode>();
                    k->name = std::move(x.name), k->type = std::move(x.type), k->value = std::move(x.value), k->addr = x.addr;
                    k->pointer = is_pointer(k->type, k->value);
                    if (k->pointer) k->points = pointer_value(k->value);
                    if (x.ref > 0 && !x.unreadable) {
                        if (depth >= 64) k->cut = true;
                        else if (!k->pointer || (k->points && seen.insert(k->points).second)) open(k, x.ref, x.named, depth + 1, false, x.indexed);
                    }
                    n->kids.push_back(std::move(k));
                }
            }
            if (--left == 0 && done) std::exchange(done, nullptr)(root, {});
        }
    };
    const std::string frame = u.frame < u.frames.size() ? ",\"frameId\":" + std::to_string(u.frames[u.frame].id) : std::string();
    ++u.asking;
    u.dap->request("evaluate", "{\"expression\":" + json::quoted(expr) + frame + ",\"context\":\"watch\"}", [this, expr, done](const Dap::Message& m) {
        State& v = *s_;
        if (v.asking) --v.asking;
        if (!m.success) return done(nullptr, why_not(m.message));
        const json::Value b = m.body();
        auto w = std::make_shared<Walk>();
        w->d = this, w->done = done;
        w->root = std::make_shared<ValueNode>();
        ValueNode& r = *w->root;
        r.name = expr, r.value = std::string(b["result"].str()), r.type = std::string(b["type"].str()), r.addr = address_of(b["memoryReference"].str());
        r.pointer = Walk::is_pointer(r.type, r.value);
        if (r.pointer) r.points = pointer_value(r.value);
        const i64 ref = b["variablesReference"].integer(), named = b["namedVariables"].integer(), indexed = b["indexedVariables"].integer();
        if (ref <= 0) return done(w->root, {});
        auto start = [w, ref, named, indexed] {
            const ValueNode& top = *w->root;
            if (top.points) w->seen.insert(top.points);
            else if (top.addr) w->seen.insert(top.addr);
            ++w->left;  // (held while the first is asked for)
            w->open(w->root, ref, named, 0, false, indexed);
            if (--w->left == 0 && w->done) std::exchange(w->done, nullptr)(w->root, {});
        };
        if (r.pointer || r.addr || !v.dap) return start();
        // (Where a struct is, which gdb does not say: its address asked for,
        // so that a pointer back to it is known as it.)
        const std::string where = v.frame < v.frames.size() ? ",\"frameId\":" + std::to_string(v.frames[v.frame].id) : std::string();
        ++v.asking;
        v.dap->request("evaluate", "{\"expression\":" + json::quoted("&(" + expr + ")") + where + ",\"context\":\"watch\"}", [this, w, start](const Dap::Message& a) {
            State& x = *s_;
            if (x.asking) --x.asking;
            if (a.success) w->root->addr = pointer_value(a.body()["result"].str());
            start();
        });
    });
}

namespace {

// What several completions share (more than is typed, or nothing).
std::string completions_share(const std::vector<std::string>& all) {
    std::string common = all.empty() ? std::string() : all[0];
    for (const std::string& c : all)
        while (!c.starts_with(common)) common.pop_back();
    return common;
}

}  // namespace

// What is typed to be evaluated, completed as the debugger would (its
// completions request): one answer goes in; several that share more than
// is typed, that much; else a list of them, the one chosen going in.
void Debugger::debug_complete(const std::string& typed) {
    State& u = *s_;
    if (!u.dap || u.state != State::kStopped) return;
    const std::string frame = u.frame < u.frames.size() ? ",\"frameId\":" + std::to_string(u.frames[u.frame].id) : std::string();
    u.dap->request("completions", "{\"text\":" + json::quoted(typed) + ",\"column\":" + std::to_string(typed.size() + 1) + frame + "}", [this, typed](const Dap::Message& m) {
        if (!m.success || host_.find_typed() != typed) return;  // (typed on meanwhile, or the box shut)
        const std::vector<std::string> all = completions_of(typed, m.body()["targets"], false);
        if (all.empty()) return;
        if (all.size() == 1) return host_.find_set_typed(all[0]);
        if (const std::string common = completions_share(all); common.size() > typed.size()) return host_.find_set_typed(common);
        host_.choose_item("Complete", all, [this, all](int i) {
            if (i >= 0 && static_cast<size_t>(i) < all.size()) debug_evaluate(all[static_cast<size_t>(i)]);
        });
    });
}

// A variable's value set, as typed (its value now to start with).
void Debugger::debug_set_value(u32 i) {
    State& u = *s_;
    if (i >= u.vars.size() || !u.dap || u.state != State::kStopped || u.vars[i].parent <= 0 || u.vars[i].chunk >= 0) return;
    if (!u.can.set_variable) return host_.notify("This debugger cannot set a value");
    const State::Var v = u.vars[i];
    // (The debugger's references are a stop's: the program gone on while
    // this was typed, they are another's, or none.)
    const u64 gen = u.vars_gen;
    host_.ask(Host::kText, "Value of " + v.name, v.value.substr(0, v.value.find("  (")), [this, v, gen](const std::string& typed) {
        State& w = *s_;
        if (!w.dap || trimmed(typed).empty()) return;
        if (w.state != State::kStopped || w.vars_gen != gen) return host_.notify("Not set: the program moved on since " + v.name + " was chosen", 1);
        ++w.asking;
        w.dap->request("setVariable", "{\"variablesReference\":" + std::to_string(v.parent) + ",\"name\":" + json::quoted(v.name) + ",\"value\":" + json::quoted(trimmed(typed)) + "}",
                       [this, v, gen](const Dap::Message& m) {
                           State& x = *s_;
                           if (x.asking) --x.asking;
                           if (!m.success) return host_.notify("Cannot set " + v.name + ": " + why_not(m.message));
                           if (x.vars_gen != gen || x.state != State::kStopped) return;
                           for (State::Var& y : x.vars)
                               if (y.parent == v.parent && y.name == v.name) y.value = std::string(m.body()["value"].str());
                           // (Its members, and every other row of the same object,
                           // may have changed with it: the frame read again, what
                           // was open opened again, as VS Code reads it again.)
                           x.reopen.clear();
                           for (size_t k = 0; k < x.vars.size(); ++k)
                               if (x.vars[k].open) x.reopen.insert(x.var_path(k));
                           debug_frame(x.frame, false);  // (the watches evaluated again with it)
                           ++gen_;
                           host_.redraw();
                       });
    });
}

// A variable's writes watched: the debugger says what it calls it (and
// whether it can), then it is set with the others.
void Debugger::debug_watch_writes(u32 i, const std::string& access) {
    State& u = *s_;
    if (i >= u.vars.size() || !u.dap || u.state != State::kStopped || u.vars[i].parent <= 0 || u.vars[i].chunk >= 0) return;
    const State::Var v = u.vars[i];
    const char* const doing = access == "read" ? "reads of " : access == "readWrite" ? "reads and writes of " : "writes of ";
    if (!u.can.data_breaks && u.gdb) {  // (gdb's DAP has no data breakpoints; gdb has watchpoints: one set through its console)
        if (const auto had = std::ranges::find_if(u.data, [&](const State::Data& d) { return d.name == v.name && d.id.starts_with("gdb:"); }); had != u.data.end()) {
            debug_data_drop(static_cast<size_t>(had - u.data.begin()));
            ++gen_;
            host_.redraw();
            return;
        }
        // (A member by its whole expression, as the debugger names it: watch -l inv->count.)
        const std::string expr = v.depth > 1 ? v.expr : v.name;
        if (expr.empty()) return host_.notify("gdb watches a member through its console: type watch -l and the member's whole expression (watch -l inv->count) in the debug console");
        const std::string command = access == "read" ? "rwatch" : access == "readWrite" ? "awatch" : "watch";
        const std::string frame = u.frame < u.frames.size() ? ",\"frameId\":" + std::to_string(u.frames[u.frame].id) : std::string();
        ++u.asking;
        u.dap->request("evaluate", "{\"expression\":" + json::quoted(command + " -l " + expr) + frame + ",\"context\":\"repl\"}", [this, v, expr, access, doing](const Dap::Message& m) {
            State& x = *s_;
            if (x.asking) --x.asking;
            const std::string said(m.success ? m.body()["result"].str() : m.message);
            const size_t at = said.find("atchpoint ");  // ("Hardware watchpoint 2: -location count", "Hardware read watchpoint 3: ...")
            if (!m.success || at == std::string::npos) return host_.notify("gdb could not watch " + std::string(doing) + expr + (said.empty() ? std::string() : ": " + said));
            const u64 n = address_of(std::string_view(said).substr(at + 10));
            if (!n) return host_.notify("gdb could not watch " + std::string(doing) + expr + ": " + said);
            x.data.push_back({"gdb:" + std::to_string(n), v.name, access});
            ++gen_;
            host_.redraw();
        });
        return;
    }
    if (!u.can.data_breaks) return host_.notify("This debugger cannot watch a variable's writes: lldb-dap can (debug.adapter)");
    ++u.asking;
    u.dap->request("dataBreakpointInfo", "{\"variablesReference\":" + std::to_string(v.parent) + ",\"name\":" + json::quoted(v.name) + "}", [this, v, access, doing](const Dap::Message& m) {
        State& x = *s_;
        if (x.asking) --x.asking;
        const std::string id(m.body()["dataId"].str());
        if (!m.success || id.empty()) return host_.notify("Cannot watch " + v.name + (m.body()["description"].str().empty() ? std::string() : ": " + std::string(m.body()["description"].str())));
        const auto had = std::ranges::find_if(x.data, [&](const State::Data& d) { return d.id == id; });
        if (had != x.data.end()) {  // (again: no longer)
            x.data.erase(had);
        } else {
            // (What it can watch, where it says: one it cannot, said.)
            bool can = !m.body()["accessTypes"].is_array();
            for (const json::Value t : m.body()["accessTypes"]) can |= t.str() == access;
            if (!can) return host_.notify("This debugger cannot watch " + std::string(doing) + v.name, 1);
            x.data.push_back({id, v.name, access});
        }
        debug_send_data();
        ++gen_;
        host_.redraw();
    });
}

// Shift+W on a variable: what of it stops the program, chosen (its writes, its reads, or both).
void Debugger::debug_watch_pick(u32 i) {
    State& u = *s_;
    if (i >= u.vars.size() || u.state != State::kStopped) return;
    const std::string name = u.vars[i].name;
    host_.choose_item("Stop where " + name + " is", {"written", "read", "read or written"}, [this, i, name](int k) {
        if (k < 0 || i >= s_->vars.size() || s_->vars[i].name != name) return;
        debug_watch_writes(i, k == 1 ? "read" : k == 2 ? "readWrite" : "write");
    });
}

// One of the variables watched no longer (gdb's watchpoint deleted in gdb too).
void Debugger::debug_data_drop(size_t i) {
    State& u = *s_;
    if (i >= u.data.size()) return;
    const std::string id = u.data[i].id;
    u.data.erase(u.data.begin() + static_cast<std::ptrdiff_t>(i));
    if (id.starts_with("gdb:")) {
        if (u.dap) u.dap->request("evaluate", "{\"expression\":" + json::quoted("delete " + id.substr(4)) + ",\"context\":\"repl\"}");
    } else {
        debug_send_data();
    }
}

void Debugger::debug_send_data() {
    State& u = *s_;
    if (!u.dap) return;
    std::string a = "{\"breakpoints\":[";
    bool first = true;
    for (const State::Data& d : u.data)
        if (!d.id.starts_with("gdb:")) a += std::string(std::exchange(first, false) ? "" : ",") + "{\"dataId\":" + json::quoted(d.id) + ",\"accessType\":" + json::quoted(d.access) + "}";
    u.dap->request("setDataBreakpoints", a + "]}");
}

// Run to the cursor's line: a breakpoint there until it stops, then on.
void Debugger::debug_run_to_cursor() {
    State& u = *s_;
    const Front d = host_.front();
    if (!u.dap || u.state != State::kStopped || d.ed->path.empty()) return;
    u.run_to_path = full_path(d.ed->path);
    u.run_to_line = static_cast<u32>(d.ed->buf.line_of(d.ed->cursor()));
    debug_send_breaks(u.run_to_path);
    debug_command("continue");
}

// The program put back (or on) to the cursor's line, where the debugger
// can: what is between is not run.
void Debugger::debug_jump_to_cursor() {
    State& u = *s_;
    const Front d = host_.front();
    if (!u.dap || u.state != State::kStopped || d.ed->path.empty()) return;
    if (!u.can.goto_targets) return host_.notify("This debugger cannot jump");
    const u32 line = static_cast<u32>(d.ed->buf.line_of(d.ed->cursor())) + 1;
    const i64 thread = u.thread;
    u.dap->request("gotoTargets", "{\"source\":{\"path\":" + json::quoted(u.there(full_path(d.ed->path))) + "},\"line\":" + std::to_string(line) + "}",
                   [this, thread](const Dap::Message& m) {
                       State& v = *s_;
                       const json::Value t = m.body()["targets"];
                       if (!m.success || !t.is_array() || t.size() == 0) return host_.notify("Cannot jump there");
                       for (const json::Value target : t) {
                           v.dap->request("goto", "{\"threadId\":" + std::to_string(thread) + ",\"targetId\":" + std::to_string(target["id"].integer()) + "}",
                                          [this](const Dap::Message& r) {
                                              if (!r.success) host_.notify("Cannot jump there: " + why_not(r.message), 1);
                                          });
                           break;
                       }
                   });
}

// ---------------------------------------------------------------- the disassembly and memory tabs

bool Debugger::debug_disasm_front() const {
    return s_->disasm_doc && host_.front().doc == s_->disasm_doc;
}

void Debugger::debug_disasm_open() {
    State& u = *s_;
    if (!u.dap || u.state != State::kStopped) return host_.notify("The program is not stopped");
    if (!u.can.disassemble) return host_.notify("This debugger cannot disassemble");
    host_.tab(u.disasm_doc, "Disassembly", false);
    debug_disasm_ask();
}

// The instructions around the frame shown's, asked for when the tab is open:
// a line each, and above those of each source line its file, line and text.
// (Those before it: lldb counts back by instructions; gdb cannot, and is
// asked from 128 bytes before, which it reads from the next it can. An answer
// that has not the frame's instruction in it is asked for again from there.)
void Debugger::debug_disasm_ask(bool from_ip) {
    State& u = *s_;
    if (u.disasm_doc && !host_.editor_of(u.disasm_doc)) u.disasm_doc = 0, u.disasm_addrs.clear(), u.disasm_ins.clear();  // (closed)
    if (!u.disasm_doc || !u.dap || u.state != State::kStopped || u.frame >= u.frames.size() || !(u.disasm_at ? u.disasm_at : u.frames[u.frame].ip)) return;
    const u64 ip = u.disasm_at ? u.disasm_at : u.frames[u.frame].ip, gen = ++u.disasm_gen;
    const std::string frame_path = u.frames[u.frame].path;
    const char* const around = from_ip ? ",\"instructionOffset\":0,\"instructionCount\":64"
                               : u.gdb ? ",\"offset\":-128,\"instructionOffset\":0,\"instructionCount\":96"
                                       : ",\"instructionOffset\":-32,\"instructionCount\":96";
    u.disasm_more = false;
    ++u.asking;
    u.dap->request("disassemble", "{\"memoryReference\":" + json::quoted(hex_u64(ip)) + around + ",\"resolveSymbols\":true}",
                   [this, gen, ip, from_ip, frame_path](const Dap::Message& m) {
                       State& v = *s_;
                       if (v.asking) --v.asking;
                       Editor* d = v.disasm_doc ? host_.editor_of(v.disasm_doc) : nullptr;
                       if (gen != v.disasm_gen || !d) return;
                       if (!from_ip) {
                           bool has = false;
                           for (const json::Value x : m.body()["instructions"]) has |= address_of(x["address"].str()) == ip;
                           if (!has) return debug_disasm_ask(true);
                       }
                       v.disasm_addrs.clear();
                       v.disasm_ins.clear();
                       if (!m.success) {
                           host_.tab_fill(v.disasm_doc, "The debugger could not disassemble here: " + why_not(m.message), {}, {}, 0, 0, false);
                           return;
                       }
                       v.disasm_ins = disasm_read(m.body()["instructions"]);
                       v.disasm_frame_path = frame_path;
                       v.disasm_top = v.disasm_bottom = false;
                       debug_disasm_render(ip);
                       debug_disasm_custom();
                   });
}

// The project's custom instructions in it, named as it describes them: its
// description and the program are read on a worker, then those shown are
// gone through again.
void Debugger::debug_disasm_custom() {
    host_.job([this, gen = s_->disasm_gen, root = host_.build_root(), image = s_->image](std::stop_token stop) -> std::function<void()> {
        const std::shared_ptr<const InsnBook> book = insn_book_of(root);
        if (!book || book->insns().empty() || image.empty()) return {};
        std::string why;
        const std::shared_ptr<const Elf> elf = insn_program(image, stop, &why);
        if (!elf) return {};
        return [this, gen, book, machine = elf->machine(), little = elf->little()] {
            State& v = *s_;
            const Editor* d = v.disasm_doc ? host_.editor_of(v.disasm_doc) : nullptr;
            if (gen != v.disasm_gen || !d || !disasm_custom(&v.disasm_ins, *book, machine, little)) return;
            // (The cursor kept on its instruction.)
            u64 keep = 0;
            for (size_t k = std::min<size_t>(static_cast<size_t>(d->buf.line_of(d->cursor())), v.disasm_addrs.size()); k < v.disasm_addrs.size() && !keep; ++k) keep = v.disasm_addrs[k];
            debug_disasm_render(keep);
            ++gen_;
            host_.redraw();
        };
    });
}

// The disassembly tab filled from the instructions kept, its cursor on the
// instruction at `at` (the frame's; or where it was, more having come).
void Debugger::debug_disasm_render(u64 at_addr) {
    State& v = *s_;
    if (!v.disasm_doc) return;
    const std::string& frame_path = v.disasm_frame_path;
    u64 last = at_addr;
    for (const DebugSession::DisIns& x : v.disasm_ins) last = std::max(last, x.addr);
    int width = 1;
    for (u64 a = last; a >= 16; a /= 16) ++width;
    std::map<std::string, std::vector<std::string>> sources;  // (each file's lines, read once)
    auto source_line = [&](const std::string& path, i64 n) -> std::string {
        if (!v.remote.empty()) return {};
        auto [it, fresh] = sources.try_emplace(path);
        if (fresh) {
            std::string text;
            // (gdb names it as the program was built with it: beside the frame's, for a name alone.)
            const std::string full = path.starts_with('/') || frame_path.empty() ? path : parent_of(frame_path) + "/" + path;
            if (fs_read(full, &text)) {
                size_t from = 0;
                for (size_t nl; (nl = text.find('\n', from)) != std::string::npos; from = nl + 1) it->second.push_back(text.substr(from, nl - from));
                it->second.push_back(text.substr(from));
            }
        }
        if (n < 1 || static_cast<size_t>(n) > it->second.size()) return {};
        std::string l = trimmed(it->second[static_cast<size_t>(n - 1)]);
        for (char& c : l)
            if (c == '\t') c = ' ';
        return l;
    };
    v.disasm_addrs.clear();
    Runs out;
    std::string sym, file;
    i64 line = -1, at = -1;
    for (const DebugSession::DisIns& x : v.disasm_ins) {
        const u64 a = x.addr;
        if (!x.symbol.empty() && x.symbol != sym) {
            sym = x.symbol;
            out.add(sym + ":\n", 3);
            v.disasm_addrs.push_back(0);
        }
        const i64 n = x.line;
        if (!x.path.empty() && n > 0 && (x.path != file || n != line)) {
            file = x.path, line = n;
            out.add("  " + base_name(file) + ":" + std::to_string(n), 4);
            if (const std::string l = source_line(file, n); !l.empty()) out.add("  " + l, 0);
            out.add("\n", 0);
            v.disasm_addrs.push_back(0);
        }
        // (lldb pads the instruction, and names after a function's first the function, a heading here.)
        std::string ins = x.text;
        if (const size_t semi = ins.find(';'); semi != std::string::npos) {
            std::string note = trimmed(std::string_view(ins).substr(semi + 1));
            ins = trimmed(std::string_view(ins).substr(0, semi));
            if (!note.empty() && note != sym) ins += "  ; " + note;
        }
        if (a == at_addr) at = static_cast<i64>(v.disasm_addrs.size());
        out.add("    " + hex_u64(a, width), 4);
        out.add("  " + ins + "\n", x.custom ? 3 : 0);
        v.disasm_addrs.push_back(a);
    }
    host_.tab_fill(v.disasm_doc, std::move(out.text), std::move(out.off), std::move(out.style), at >= 0 ? at : 0, 0, false);
}

// More of the disassembly, the cursor near its top (dir < 0: the 64
// instructions before) or its bottom (the 64 after), put with those shown.
void Debugger::debug_disasm_more(int dir) {
    State& u = *s_;
    if (!u.dap || u.state != State::kStopped || u.disasm_more || u.disasm_ins.empty() || (dir < 0 ? u.disasm_top : u.disasm_bottom)) return;
    Editor* d = host_.editor_of(u.disasm_doc);
    if (!d) return;
    const u64 cursor_line = d->buf.line_of(d->cursor());
    u64 keep = 0;  // (the instruction the cursor is on, kept under it)
    for (size_t k = std::min<size_t>(cursor_line, u.disasm_addrs.size()); k < u.disasm_addrs.size() && !keep; ++k) keep = u.disasm_addrs[k];
    const u64 from = dir < 0 ? u.disasm_ins.front().addr : u.disasm_ins.back().addr;
    // (gdb disassembles forward from an address only: from 256 bytes before, those before the first kept.)
    const std::string around = dir > 0  ? ",\"instructionOffset\":1,\"instructionCount\":64"
                               : u.gdb ? ",\"offset\":-256,\"instructionOffset\":0,\"instructionCount\":96"
                                       : ",\"instructionOffset\":-64,\"instructionCount\":64";
    u.disasm_more = true;
    const u64 gen = u.disasm_gen;
    ++u.asking;
    u.dap->request("disassemble", "{\"memoryReference\":" + json::quoted(hex_u64(from)) + around + ",\"resolveSymbols\":true}", [this, gen, dir, from, keep](const Dap::Message& m) {
        State& v = *s_;
        if (v.asking) --v.asking;
        if (gen != v.disasm_gen || !v.disasm_more) return;
        v.disasm_more = false;
        std::vector<DebugSession::DisIns> got = m.success ? disasm_read(m.body()["instructions"]) : std::vector<DebugSession::DisIns>{};
        // (Only those past the end asked from; lldb fills an address with
        // no code with "invalid" instructions, which are not code either.)
        std::erase_if(got, [&](const DebugSession::DisIns& x) { return x.addr == 0 || (dir < 0 ? x.addr >= from : x.addr <= from) || x.text.empty() || x.text == "<invalid>"; });
        if (got.empty()) {
            (dir < 0 ? v.disasm_top : v.disasm_bottom) = true;
            return;
        }
        if (dir < 0) v.disasm_ins.insert(v.disasm_ins.begin(), std::make_move_iterator(got.begin()), std::make_move_iterator(got.end()));
        else v.disasm_ins.insert(v.disasm_ins.end(), std::make_move_iterator(got.begin()), std::make_move_iterator(got.end()));
        debug_disasm_render(keep);
        debug_disasm_custom();
        ++gen_;
        host_.redraw();
    });
}

// Breakpoints at instructions, to a session under way.
void Debugger::debug_send_instructions() {
    State& u = *s_;
    if (!u.dap || u.state == State::kStarting || !u.can.instruction_breaks) return;
    std::string a = "{\"breakpoints\":[";
    for (const u64 at : u.ibreaks) a += std::string(a.back() == '[' ? "" : ",") + "{\"instructionReference\":" + json::quoted(hex_u64(at)) + "}";
    u.dap->request("setInstructionBreakpoints", a + "]}");
}

// Memory at an address, or where an expression says (a pointer's value, or
// what the debugger says is its memory).
void Debugger::debug_memory_pick() {
    State& u = *s_;
    if (!u.dap || u.state != State::kStopped) return host_.notify("The program is not stopped");
    if (!u.can.read_memory && !u.gpu) return host_.notify("This debugger cannot read memory");
    // (A GPU's: an address space before it, as rocgdb writes one: local#0x10.)
    host_.ask(Host::kText, u.gpu ? "Memory at (an address or expression, a GPU address space as " + std::string(u.gpu->spaces_hint) + "; a length after a comma)" : "Memory at (an address or expression; a length after a comma: buf, 64)", u.mem_name, [this](const std::string& typed) {
        State& v = *s_;
        std::string e = trimmed(typed);
        // (A length after the last comma, where it is a number: "buf, 64", "0x20000000, 0x400".)
        if (const size_t comma = e.rfind(','); comma != std::string::npos) {
            const std::string n = trimmed(e.substr(comma + 1));
            char* end = nullptr;
            const u64 len = n.empty() ? 0 : std::strtoull(n.c_str(), &end, 0);
            if (len > 0 && end && *end == 0) {
                v.mem_len = std::min<u64>((len + 15) & ~u64{15}, u64{1} << 20);
                e = trimmed(e.substr(0, comma));
            }
        } else {
            v.mem_len = State::kMemPage;
        }
        if (e.empty() || !v.dap || v.state != State::kStopped) return;
        std::string space, rest;
        if (v.gpu && gpu_address_space(*v.gpu, e, &space, &rest)) {
            rest = trimmed(rest);
            const bool number = !rest.empty() && std::isdigit(static_cast<unsigned char>(rest.front())) &&
                                rest.find_first_not_of("0123456789abcdefABCDEFxX") == std::string::npos;
            if (number) return debug_memory_open(address_of(rest), e, space);
            return debug_memory_at(rest, e, space);
        }
        if (!v.can.read_memory) return host_.notify("This debugger cannot read memory");
        debug_memory_at(e, e);
    });
}

// The memory tab's title: its address space's, if not the default.
static std::string memory_title(const std::string& space, const std::string& name = {}, u64 addr = 0) {
    // ("Memory: it (0x5555...)"; a space's, "Memory (local): 0xff80", a
    // memory reference's own name, local#0xff80, as its address.)
    std::string t = space.empty() ? std::string("Memory") : "Memory (" + space + ")";
    std::string n = name;
    if (const size_t h = n.find('#'); h != std::string::npos) n = n.substr(h + 1);
    if (!n.empty()) t += ": " + n;
    if (addr && !n.empty() && n.find("0x") == std::string::npos) t += " (" + hex_u64(addr) + ")";
    return t;
}

// Memory where an expression points: the debugger's memory reference for
// it, or its value (a pointer's: "(int *) 0x7ffe..." too).
void Debugger::debug_memory_at(const std::string& expr, const std::string& name, const std::string& space) {
    State& v = *s_;
    if (v.gpu && v.gpu->own_memory && space.empty())
        return debug_repl("print " + expr, [this, expr, name](bool ok, const std::string& said) {
            State& w = *s_;
            std::string in, rest;
            if (!w.dap || !w.gpu) return;
            if (ok && w.gpu->pointer_space(said, &in, &rest)) return debug_memory_open(address_of(rest), name, in);
            debug_memory_value(expr, name, {});
        });
    debug_memory_value(expr, name, space);
}

void Debugger::debug_memory_value(const std::string& expr, const std::string& name, const std::string& space) {
    State& v = *s_;
    const std::string frame = v.frame < v.frames.size() ? ",\"frameId\":" + std::to_string(v.frames[v.frame].id) : std::string();
    ++v.asking;
    v.dap->request("evaluate", "{\"expression\":" + json::quoted(expr) + frame + ",\"context\":\"watch\"}", [this, expr, name, space](const Dap::Message& m) {
        State& w = *s_;
        if (w.asking) --w.asking;
        if (!m.success) return host_.notify(expr + ": " + why_not(m.message));
        const std::string_view result = m.body()["result"].str();
        // (A pointer the GPU's debugger prints in an address space: that one.)
        std::string in = space;
        if (std::string rest; w.gpu && in.empty() && w.gpu->pointer_space(result, &in, &rest)) return debug_memory_open(address_of(rest), name, in);
        const u64 a = memory_named(result, in.empty() ? m.body()["memoryReference"].str() : std::string_view());
        if (!a && (in.empty() || result.find("0x") == std::string_view::npos)) return host_.notify(expr + " is no address");
        debug_memory_open(a, name, in);
    });
}

void Debugger::debug_memory_open(u64 addr, const std::string& name, const std::string& space) {
    State& u = *s_;
    u.mem_asked = addr;
    u.mem_addr = u.mem_typed ? addr : addr & ~u64{15};
    if (!name.empty()) u.mem_name = name;
    u.mem_space = space;
    u.mem_last.clear();
    host_.tab(u.mem_doc, memory_title(u.mem_space, name.empty() ? std::string() : name, addr).c_str(), true);
    debug_memory_ask(0, static_cast<i32>(addr & 15));
}

void Debugger::debug_memory_page(int by) {
    State& u = *s_;
    if (!u.mem_doc || !host_.editor_of(u.mem_doc)) return;
    const u64 step = u.mem_len;
    if (by < 0 && u.mem_addr < step) return;
    u.mem_addr = by < 0 ? u.mem_addr - step : u.mem_addr + step;
    u.mem_last.clear();
    host_.tab(u.mem_doc, memory_title(u.mem_space, u.mem_name, u.mem_addr).c_str(), true);
    debug_memory_ask(0, -1);
}

// "Show the memory as…": the memory tab's lines as bytes and characters,
// or as values of a type (i8 to u64, f32, f64), little-endian.
void Debugger::debug_memory_type() {
    static const char* const kTypes[] = {"bytes", "i8", "u8", "i16", "u16", "i32", "u32", "i64", "u64", "f32", "f64"};
    std::vector<std::string> items(std::begin(kTypes), std::end(kTypes));
    host_.choose_item("Show the memory as", std::move(items), [this](int i) {
        State& u = *s_;
        if (i < 0 || i >= static_cast<int>(std::size(kTypes))) return;
        std::string why;
        u.mem_typed = i > 0 && mem_shape(kTypes[i], &u.mem_type, &why);
        // (A type's values from the address asked for: its first value first.)
        if (u.mem_asked) u.mem_addr = u.mem_typed ? u.mem_asked : u.mem_asked & ~u64{15};
        u.mem_last.clear();
        debug_memory_ask(0, -1);
    });
}

// "Show memory as a picture…", "…as a table…": what an expression points
// at, read whole (in pieces), as a shape of a type: a picture (height by
// width by channels) for the inspector, a NumPy array in blit's cache; or
// a table of its values, rows by columns, a TSV there.
void Debugger::debug_memory_as(bool picture) {
    State& u = *s_;
    if (!u.dap || u.state != State::kStopped) return host_.notify("The program is not stopped");
    if (!u.can.read_memory) return host_.notify("This debugger cannot read memory");
    host_.ask(Host::kText, picture ? "Picture of the memory at" : "Table of the memory at", u.mem_name, [this, picture](const std::string& typed) {
        const std::string expr = trimmed(typed);
        if (expr.empty()) return;
        s_->mem_name = expr;
        host_.ask(Host::kText, picture ? "As a type and width x height x channels (u8 640x480x3)" : "As a type and columns x rows (f32 8x8)", {}, [this, picture, expr](const std::string& spec) {
            MemShape shape;
            std::string why;
            if (!mem_shape(spec, &shape, &why)) return host_.notify(why);
            State& v = *s_;
            if (!v.dap || v.state != State::kStopped) return;
            const std::string frame = v.frame < v.frames.size() ? ",\"frameId\":" + std::to_string(v.frames[v.frame].id) : std::string();
            ++v.asking;
            v.dap->request("evaluate", "{\"expression\":" + json::quoted(expr) + frame + ",\"context\":\"watch\"}", [this, picture, expr, shape](const Dap::Message& m) {
                State& w = *s_;
                if (w.asking) --w.asking;
                if (!m.success) return host_.notify(expr + ": " + why_not(m.message));
                const std::string_view result = m.body()["result"].str();
                const u64 a = memory_named(result, m.body()["memoryReference"].str());
                if (!a) return host_.notify(expr + " is no address");
                debug_memory_read_whole(a, shape, expr, picture);
            });
        });
    });
}

// The bytes from addr read in pieces of 64 KB (those that cannot be read
// as zeros, and said), then written out and opened.
void Debugger::debug_memory_read_whole(u64 addr, MemShape shape, const std::string& name, bool picture) {
    State& u = *s_;
    if (!u.dap) return;
    constexpr u64 kPiece = 64 * 1024;
    struct Whole {
        std::string bytes;
        u64 left = 0, missed = 0;
    };
    auto whole = std::make_shared<Whole>();
    whole->bytes.assign(shape.bytes(), '\0');
    whole->left = (shape.bytes() + kPiece - 1) / kPiece;
    host_.notify("Reading " + std::to_string(shape.bytes()) + " bytes of " + name + "\xE2\x80\xA6");
    for (u64 at = 0; at < shape.bytes(); at += kPiece) {
        const u64 count = std::min(kPiece, shape.bytes() - at);
        ++u.asking;
        u.dap->request("readMemory", "{\"memoryReference\":" + json::quoted(hex_u64(addr + at)) + ",\"count\":" + std::to_string(count) + "}",
                       [this, whole, at, count, addr, shape, name, picture](const Dap::Message& m) {
                           State& v = *s_;
                           if (v.asking) --v.asking;
                           const std::string data = m.success ? from_base64(m.body()["data"].str()) : std::string();
                           const u64 got = std::min<u64>(count, data.size());
                           std::memcpy(whole->bytes.data() + at, data.data(), got);
                           whole->missed += count - got;
                           if (--whole->left) return;
                           // All of it: written out, and opened.
                           std::string safe;
                           for (const char c : name) safe += std::isalnum(static_cast<unsigned char>(c)) || c == '_' ? c : '_';
                           const std::string folder = cache_dir() + "/memory";
                           std::string err;
                           (void)fs_mkdirs(folder, &err);  // (what is made in it says if this failed)
                           const std::string file = folder + "/" + safe + " " + shape.type() + " " + std::to_string(shape.w) + "x" + std::to_string(shape.h) +
                                                    (shape.c > 1 ? "x" + std::to_string(shape.c) : std::string()) + (picture ? ".npy" : ".tsv");
                           if (!fs_write(file, picture ? mem_npy(shape, whole->bytes) : mem_tsv(shape, whole->bytes, addr), &err)) return host_.notify(err);
                           if (whole->missed) host_.notify(std::to_string(whole->missed) + " of its bytes could not be read (shown as 0)");
                           host_.open_path(file);
                       });
    }
}

// A page of memory from mem_addr, read (again).
void Debugger::debug_memory_ask(i64 line, i32 byte) {
    State& u = *s_;
    if (u.mem_doc && !host_.editor_of(u.mem_doc)) u.mem_doc = 0;  // (closed)
    if (!u.mem_doc || !u.dap || u.state != State::kStopped) return;
    const u64 addr = u.mem_addr;
    ++u.mem_gen;
    // (In a GPU address space, or any memory of a wave where DAP's readMemory
    // is the host's: through the debugger's command line, as x/Nxb would
    // print it at the current wave and lane. All or nothing, as gdb answers
    // DAP: where it says it stopped, what is before that is asked for.)
    const bool wave = u.gpu && u.gpu->own_memory && std::ranges::contains(u.wave_list, u.thread, &GpuWave::thread);
    if (u.gpu && (wave || !u.mem_space.empty())) return debug_memory_gpu(addr, u.mem_len, line, byte);
    debug_memory_read(line, byte);
}

void Debugger::debug_memory_gpu(u64 addr, u64 count, i64 line, i32 byte) {
    State& u = *s_;
    debug_repl(u.gpu->read_bytes(u.mem_space, hex_u64(addr), count), [this, gen = u.mem_gen, addr, count, line, byte](bool ok, const std::string& out) {
        State& v = *s_;
        if (gen != v.mem_gen || !v.dap || !v.gpu) return;
        if (const u64 some = ok ? 0 : gdb_readable(out, addr, count)) return debug_memory_gpu(addr, some, line, byte);
        if (!ok && v.mem_space.empty()) return debug_memory_read(line, byte);  // (the program's own, maybe)
        const std::vector<int> bytes = read_gdb_x_bytes(ok ? out : std::string(), v.mem_len);
        debug_memory_show(addr, std::vector<i32>(bytes.begin(), bytes.end()), line, byte);
    });
}

void Debugger::debug_memory_read(i64 line, i32 byte) {
    State& u = *s_;
    const u64 addr = u.mem_addr, gen = u.mem_gen;
    ++u.asking;
    const u64 len = u.mem_len;
    u.dap->request("readMemory", "{\"memoryReference\":" + json::quoted(hex_u64(addr)) + ",\"count\":" + std::to_string(len) + "}",
                   [this, gen, addr, line, byte, len](const Dap::Message& m) {
                       State& v = *s_;
                       if (v.asking) --v.asking;
                       if (gen != v.mem_gen || !v.dap) return;
                       if (!m.success) {
                           // (gdb reads all of it or nothing: what it can, in pieces.)
                           struct Pieces {
                               std::vector<i32> now;
                               u64 left = 0;
                           };
                           auto pieces = std::make_shared<Pieces>();
                           pieces->now.assign(len, -1);
                           pieces->left = (len + kMemPiece - 1) / kMemPiece;
                           for (u64 at = 0; at < len; at += kMemPiece) {
                               ++v.asking;
                               v.dap->request("readMemory", "{\"memoryReference\":" + json::quoted(hex_u64(addr + at)) + ",\"count\":" + std::to_string(kMemPiece) + "}",
                                              [this, gen, addr, at, line, byte, pieces](const Dap::Message& r) {
                                                  State& w = *s_;
                                                  if (w.asking) --w.asking;
                                                  if (r.success) memory_take(pieces->now, addr, r, at, kMemPiece);
                                                  if (--pieces->left == 0 && gen == w.mem_gen) debug_memory_show(addr, std::move(pieces->now), line, byte);
                                              });
                           }
                           return;
                       }
                       std::vector<i32> now(len, -1);
                       memory_take(now, addr, m, 0, len);
                       debug_memory_show(addr, std::move(now), line, byte);
                   });
}

// The page shown: 16 bytes a line, as numbers and as characters, those that
// cannot be read ??, and those that have changed since it was last read in
// the accent; the cursor on `line` and the byte asked for.
void Debugger::debug_memory_show(u64 addr, std::vector<i32> now, i64 line, i32 byte) {
    State& v = *s_;
    Editor* d = v.mem_doc ? host_.editor_of(v.mem_doc) : nullptr;
    if (!d) return;
    const bool compare = v.mem_last.size() == now.size() && v.mem_last_addr == addr;
    int width = 8;
    for (u64 a = (addr + now.size() - 1) >> 32; a; a >>= 4) ++width;
    v.mem_width = static_cast<u32>(width);
    const u32 unit = v.mem_unit;
    Runs out;
    static const char kDigits[] = "0123456789abcdef";
    if (v.mem_typed) {  // (as values of a type: as many on a line as 16 bytes hold, right-aligned)
        const MemShape& t = v.mem_type;
        const u32 per = 16 / t.size, cell = t.kind == 'f' ? 13 : t.size == 1 ? 4 : t.size == 2 ? 6 : t.size == 4 ? 11 : 20;
        u8 one[8];
        for (u64 row = 0; row < now.size() / 16; ++row) {
            out.add(hex_u64(addr + row * 16, width) + " ", 4);
            for (u32 k = 0; k < per; ++k) {
                bool known = true, changed = false;
                for (u32 b = 0; b < t.size && b < sizeof one; ++b) {  // (a type is 8 bytes at most: said so, for GCC)
                    const i32 x = now[row * 16 + k * t.size + b];
                    known = known && x >= 0;
                    one[b] = static_cast<u8>(x < 0 ? 0 : x);
                    changed = changed || (compare && v.mem_last[row * 16 + k * t.size + b] != x);
                }
                std::string text = known ? mem_value(t, one) : "??";
                if (text.size() < cell) text.insert(0, cell - text.size(), ' ');
                out.add(" " + text, !known ? 4 : changed ? 3 : 0);
            }
            out.add("\n", 0);
        }
        v.mem_last = std::move(now);
        v.mem_last_addr = addr;
        host_.tab_fill(v.mem_doc, std::move(out.text), std::move(out.off), std::move(out.style), line, 0, false);
        return;
    }
    for (u64 row = 0; row < now.size() / 16; ++row) {
        out.add(hex_u64(addr + row * 16, width) + " ", 4);
        std::string chars;
        // (Bytes, or words of `unit` bytes, little-endian, the most significant digit first; a gap after the eighth byte.)
        for (u64 j = 0; j < 16; j += unit) {
            out.add(j == 8 ? "  " : " ", 0);
            bool unread = false, changed = false;
            std::string digits;
            for (u64 k = unit; k-- > 0;) {
                const i32 b = now[row * 16 + j + k];
                if (b < 0) {
                    unread = true;
                    break;
                }
                digits += kDigits[b >> 4], digits += kDigits[b & 15];
                changed |= compare && v.mem_last[row * 16 + j + k] != b;
            }
            // (zero quiet, so the bytes that hold something stand out; changed ones in the accent)
            if (unread) out.add(std::string(2 * unit, '?'), 4);
            else out.add(digits, changed ? 3 : digits.find_first_not_of('0') == std::string::npos ? 4 : 0);
        }
        for (u64 j = 0; j < 16; ++j) {
            const i32 b = now[row * 16 + j];
            chars += b >= 0x20 && b < 0x7F ? static_cast<char>(b) : b < 0 ? ' ' : '.';
        }
        out.add("  " + chars + "\n", 4);
    }
    v.mem_last = std::move(now);
    v.mem_last_addr = addr;
    // (The cursor on the byte asked for: after the address and its space, each byte is three wide, one more after the eighth.)
    const u64 col = byte < 0 ? 0 : 2 + static_cast<u64>(width) + 2 + (2 * unit + 1) * (static_cast<u64>(byte) / unit) + (byte >= 8 ? 1 : 0);
    host_.tab_fill(v.mem_doc, std::move(out.text), std::move(out.off), std::move(out.style), line, col, false);
}

// Bytes written where the cursor is in the memory tab (typed as hex: "2a 00").
void Debugger::debug_memory_write() {
    State& u = *s_;
    if (!u.mem_doc || host_.front().doc != u.mem_doc || !u.dap || u.state != State::kStopped) return;
    if (u.mem_typed) return host_.notify("Show the memory as bytes to write to it");
    if (!u.mem_space.empty()) return host_.notify("Writing in " + u.mem_space + " memory is through the debug console (set var)");
    if (!u.can.write_memory) return host_.notify("This debugger cannot write memory");
    const Front d = host_.front();
    const u64 line = d.ed->buf.line_of(d.ed->cursor()), col = d.ed->cursor() - d.ed->buf.line_start(line);
    // (The bytes start after the address, "0x" and its digits, and a space; each is three wide, with one more after the eighth; then the characters.)
    const u32 unit = u.mem_unit, cell = 2 * unit + 1;  // (each byte or word and the space before it)
    const u64 bytes = 2 + u.mem_width + 1, half_at = bytes + (8 / unit) * cell, chars = bytes + (16 / unit) * cell + 1 + 2;
    u64 j = col >= chars ? col - chars : col <= bytes ? 0 : ((col - bytes - (col > half_at ? 1 : 0)) / cell) * unit;
    j = std::min<u64>(j, 16 - unit) & ~u64{unit - 1};
    const u64 at = u.mem_addr + line * 16 + j;
    host_.ask(Host::kText, unit == 1 ? "Bytes at " + hex_u64(at) : "A word of " + std::to_string(unit) + " bytes at " + hex_u64(at) + " (a number: written little-endian)", "", [this, at, unit](const std::string& typed) {
        State& v = *s_;
        std::string raw;
        int half = -1;
        if (unit > 1) {  // (a word: a number, 0x.. or decimal)
            char* end = nullptr;
            const std::string t = trimmed(typed);
            const u64 n = std::strtoull(t.c_str(), &end, 0);
            if (t.empty() || !end || *end) return host_.notify("Not a number: " + typed);
            if (unit < 8 && n >> (8 * unit)) return host_.notify(typed + " does not fit in " + std::to_string(unit) + " bytes");
            for (u32 i = 0; i < unit; ++i) raw += static_cast<char>((n >> (8 * i)) & 0xff);
        }
        for (const char c : unit > 1 ? std::string() : typed) {
            const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (c == ' ' || c == ',') continue;
            if (digit < 0) return host_.notify("Not bytes: " + typed);
            if (half < 0) half = digit;
            else raw += static_cast<char>(half << 4 | digit), half = -1;
        }
        if (raw.empty() || half >= 0 || !v.dap || v.state != State::kStopped) return;
        ++v.asking;
        v.dap->request("writeMemory", "{\"memoryReference\":" + json::quoted(hex_u64(at)) + ",\"data\":" + json::quoted(to_base64(raw)) + "}", [this, at](const Dap::Message& m) {
            State& w = *s_;
            if (w.asking) --w.asking;
            if (!m.success) return host_.notify("Cannot write at " + hex_u64(at) + ": " + why_not(m.message));
            debug_frame(w.frame, false);  // (the variables, the watches and the memory, as they are now)
        });
    });
}

// The memory tab's words: bytes, or 2, 4 or 8 bytes a word.
void Debugger::debug_memory_units() {
    host_.choose_item("Show memory as", {"Bytes", "Words of 2 bytes (half-words)", "Words of 4 bytes", "Words of 8 bytes"}, [this](int i) {
        if (i < 0 || i > 3) return;
        State& v = *s_;
        v.mem_unit = 1u << i;
        if (!v.mem_doc || !host_.editor_of(v.mem_doc) || v.mem_last.empty()) return;
        const Editor* ed = host_.editor_of(v.mem_doc);
        debug_memory_show(v.mem_last_addr, v.mem_last, static_cast<i64>(ed->buf.line_of(ed->cursor())), -1);
    });
}

// The memory shown, saved to a file as it is (bytes that could not be read as 0, and said).
void Debugger::debug_memory_save() {
    State& u = *s_;
    if (!u.mem_doc || u.mem_last.empty()) return host_.notify("No memory is shown (Show memory at\xE2\x80\xA6)");
    const std::string suggest = host_.default_workdir() + "/memory-" + hex_u64(u.mem_last_addr).substr(2) + ".bin";
    host_.ask(Host::kNewFile, "Save the memory shown (" + std::to_string(u.mem_last.size()) + " bytes from " + hex_u64(u.mem_last_addr) + ") to", suggest, [this](const std::string& path) {
        State& v = *s_;
        if (path.empty()) return;
        std::string raw;
        u64 unread = 0;
        for (const i32 b : v.mem_last) {
            raw += static_cast<char>(b < 0 ? 0 : b);
            unread += b < 0;
        }
        std::string why;
        if (!fs_write(path, raw, &why)) return host_.notify("Cannot write " + path + ": " + why, 1);
        host_.notify("Saved " + std::to_string(raw.size()) + " bytes from " + hex_u64(v.mem_last_addr) + " to " + base_name(path) + (unread ? " (" + std::to_string(unread) + " that could not be read as 0)" : ""));
    });
}

// The disassembly at an address, or where an expression points (a function's name, a pointer).
void Debugger::debug_disasm_at() {
    State& u = *s_;
    if (!u.dap || u.state != State::kStopped) return host_.notify("The program is not stopped");
    if (!u.can.disassemble) return host_.notify("This debugger cannot disassemble");
    host_.ask(Host::kText, "Disassembly at (an address, a function or an expression)", "", [this](const std::string& typed) {
        State& v = *s_;
        const std::string e = trimmed(typed);
        if (e.empty() || !v.dap || v.state != State::kStopped) return;
        const std::string frame = v.frame < v.frames.size() ? ",\"frameId\":" + std::to_string(v.frames[v.frame].id) : std::string();
        // (A function's name evaluates to its address; "&f" to the same.)
        ++v.asking;
        v.dap->request("evaluate", "{\"expression\":" + json::quoted(e) + frame + ",\"context\":\"watch\"}", [this, e](const Dap::Message& m) {
            State& w = *s_;
            if (w.asking) --w.asking;
            if (!m.success) return host_.notify(e + ": " + why_not(m.message));
            const std::string_view result = m.body()["result"].str();
            const u64 a = memory_named(result, m.body()["memoryReference"].str());
            if (!a) return host_.notify(e + " is no address");
            w.disasm_at = a & ~u64{1};  // (a Thumb function's address has its low bit set)
            host_.tab(w.disasm_doc, "Disassembly", false);
            debug_disasm_ask();
        });
    });
}

// ---------------------------------------------------------------- the Debug tab

void Debugger::debug_panel_draw(TextBox& box, bool focused) {
    State& u = *s_;
    const TabLooks tl = host_.looks();
    Font& font = *tl.font;
    const u32 cols = box.cols, rows = box.rows;
    using Row = State::Row;
    std::vector<Row>& out = u.rows;
    // (The row chosen, as what it is: found again where the rows are now, a
    // stop having changed what is above it.)
    const bool chose = u.sel < out.size() && out[u.sel].act != State::kNone;
    const State::Act chosen_act = chose ? out[u.sel].act : State::kNone;
    const u32 chosen_index = chose ? out[u.sel].index : 0;
    out.clear();
    auto add = [&](State::Act act, u32 index, std::string text, Ink in = ink::kText, u32 indent = 0) -> Row& {
        out.push_back({act, index, std::move(text), in, indent, {}, {}, {}, ink::kMuted});
        return out.back();
    };
    // What it is doing.
    static const char* const kState[] = {"Not running", "Starting\xE2\x80\xA6", "Running", "Stopped"};
    std::string status = kState[u.state];
    if (u.state == State::kStarting && !u.remote.empty()) status = "Starting on " + u.remote.substr(u.remote.find("://") + 3) + "\xE2\x80\xA6";  // (ssh://host, docker://name)
    if (u.state == State::kStopped && !u.reason.empty()) status += " (" + u.reason + ")";
    if (u.state == State::kIdle && u.exit_code >= 0) status += ": exited with code " + std::to_string(u.exit_code);
    if (u.state == State::kIdle && !u.after_gone.empty()) status = "Waiting for the last session to let go of the probe\xE2\x80\xA6";
    else if (u.state == State::kIdle && u.board_waiting && host_.flash_busy()) status = "Flashing the board\xE2\x80\xA6";  // (F5 on a board: the session follows)
    else if (u.state == State::kIdle && u.board_waiting && host_.build_first_busy()) status = "Building\xE2\x80\xA6";
    else if (u.state == State::kIdle && !u.lent.empty()) status = "The probe is lent: " + u.lent.back().task.name + " is debugged again after it";
    put(box, font, 1, 0, fit_text(status, cols), u.state == State::kStopped ? ink::kStrong : ink::kMuted);
    auto shown = [](const std::string& p) {
        std::string s = p;
        s = tilde_path(s);
        return s;
    };
    // A board stopped at a fault: what it is, in a line (fault.hpp), first;
    // the report, wide, in a tab of its own.
    if (u.state == State::kStopped && u.fault) {
        add(State::kNone, 0, "Fault", ink::kHeading);
        for (std::string& line : wrap_words(u.fault->line, cols)) add(State::kNone, 0, std::move(line), ink::kError);
        Row& r = add(State::kFault, 0, "Show the fault report");
        r.mark = "\xE2\x86\x92";  // (an arrow)
        add(State::kNone, 0, "");
    }
    // The debugger: the session's (or the last one's, the machine's being
    // the same), else what F5 starts: a board's gdb and its server, the run
    // configuration's, debugpy for Python, Xcode's lldb-dap on a Mac.
    const BuildTask* rc = host_.run_config();
    const BuildTask* board = debug_board_config();
    const bool by_matlab = rc && !rc->matlab.empty() && u.from.starts_with(rc->name);
    std::string dbg;
    if ((u.state == State::kRunning || u.state == State::kStopped) && !u.used.empty()) dbg = u.used;
    else if (board) dbg = "gdb with " + board_preset(board->board);
    else if (u.conf.adapter == "lldb-dap" || u.conf.adapter == "gdb" || u.conf.adapter == "debugpy") dbg = u.conf.adapter;
    else if (!u.conf.adapter.empty()) dbg = adapter_name(u.conf.adapter);
    else if (by_matlab) dbg = "MATLAB's";
    else if (u.program.ends_with(".py") || u.program.starts_with("-m ")) dbg = "debugpy";
    else if (const ScriptDebugger* d = script_debugger_for(u.program)) dbg = d->name;
    else if (!u.used.empty() && u.used != "debugpy" && !script_debugger_named(u.used) && !u.board) dbg = u.used;
#if defined(__APPLE__)
    else if (!u.program.empty() && !is_remote(u.program)) dbg = "lldb-dap";
#endif
    // A board that has no debugger to go through (its probe a boot ROM's
    // DFU): said before F5 is pressed, and F5 says it again.
    const bool undebuggable = rc && rc->board.set && rc->debug.adapter.empty() && !board;
    // Where what F5 debugs is from: a run configuration (its name, and the
    // file it is written in), and the debugger.
    if (!u.from.empty()) {
        add(State::kProgram, 0, "Configuration", ink::kHeading);
        Row& r = add(State::kProgram, 0, u.from, ink::kText, 2);
        if (!dbg.empty()) r.after = "\xC2\xB7 " + dbg;
    }
    // The program, its arguments and its working directory: each a heading
    // and its value, or (quietly) what it is when not set. A board's
    // firmware has no arguments or folder: its ELF, and the board.
    const bool firmware = rc && rc->board.set && !u.from.empty();
    // (While a session runs: the program, its arguments and folder on one
    // row, so that the stack and the values have the room. Enter on it, or
    // the session's end, gives each its own again.)
    if (u.own_scripts()) {
        add(State::kNone, 0, "Scripts", ink::kHeading);
        add(State::kNone, 0, fit_text("init.lua and the plugins", cols > 2 ? cols - 2 : 1), ink::kText, 2).after = "\xC2\xB7 " + u.used;
    } else if (!u.cell.empty()) {
        add(State::kNone, 0, "Cell", ink::kHeading);
        add(State::kNone, 0, fit_text(u.cell, cols > 2 ? cols - 2 : 1), ink::kText, 2).after = "\xC2\xB7 " + u.used;
    } else if (u.state != State::kIdle && !firmware && !by_matlab && !(rc && rc->board.set) && !u.program.empty()) {
        add(State::kProgram, 0, firmware ? "Firmware" : "Program", ink::kHeading);
        std::string line = u.program.substr(u.program.find_last_of('/') + 1) + (u.args.empty() ? "" : " " + u.args);
        const std::string dir = u.cwd.empty() ? std::string() : shown(u.cwd);
        Row& r = add(State::kProgram, 0, fit_text(line, cols > 2 ? cols - 2 : 1), ink::kText, 2);
        if (!dir.empty()) r.after = "in " + dir.substr(dir.find_last_of('/') + 1);
        if (u.from.empty() && !dbg.empty()) r.after += (r.after.empty() ? "" : " ") + std::string("\xC2\xB7 ") + dbg;
    } else {
        {
            Row& h = add(State::kProgram, 0, firmware ? "Firmware" : "Program", ink::kHeading);
            if (u.from.empty() && !dbg.empty()) h.after = "\xC2\xB7 " + dbg;
        }
        // (None chosen: the program the folder's build made, which F5 takes.)
        if (const std::string made = u.program.empty() && u.from.empty() ? host_.build_program() : std::string(); !made.empty()) {
            const std::string root = host_.build_root(), path = made.starts_with(root + "/") ? made.substr(root.size() + 1) : shown(made);
            const bool room = width_of(path) + 2 + 14 <= cols;  // (the note where the path fits whole beside it, else the path alone)
            Row& r = add(State::kProgram, 0, fit_text(path, cols > 2 ? cols - 2 : 1, true), ink::kText, 2);
            if (room) r.after = "\xC2\xB7 the build's";
        } else {
            add(State::kProgram, 0, u.program.empty() ? "Choose a program\xE2\x80\xA6" : fit_text(shown(u.program), cols > 2 ? cols - 2 : 1, true), u.program.empty() ? ink::kMuted : ink::kText, 2);
        }
        if (!firmware && by_matlab) {  // (MATLAB at its prompt runs the statement, not its launcher's -batch: that, as run.json writes it)
            add(State::kArgs, 0, "Statement", ink::kHeading);
            add(State::kArgs, 0, fit_text(rc->matlab, cols > 2 ? cols - 2 : 1), ink::kText, 2);
            add(State::kCwd, 0, "Working directory", ink::kHeading);
            add(State::kCwd, 0, u.cwd.empty() ? "The program's folder" : fit_text(shown(u.cwd), cols > 2 ? cols - 2 : 1, true), u.cwd.empty() ? ink::kMuted : ink::kText, 2);
        } else if (!firmware) {
            add(State::kArgs, 0, "Arguments", ink::kHeading);
            add(State::kArgs, 0, u.args.empty() ? "None" : u.args, u.args.empty() ? ink::kMuted : ink::kText, 2);
            add(State::kCwd, 0, "Working directory", ink::kHeading);
            // (A project's Python file, or a module: from the project's folder, as debug_launch runs it.)
            const std::string folder = host_.folder();
            const bool project_py = u.program.starts_with("-m ") || script_debugger_for(u.program) || (u.program.ends_with(".py") && !folder.empty() && u.program.starts_with(folder + "/"));
            add(State::kCwd, 0, !u.cwd.empty() ? fit_text(shown(u.cwd), cols > 2 ? cols - 2 : 1, true) : project_py ? "The project's folder" : "The program's folder", u.cwd.empty() ? ink::kMuted : ink::kText, 2);
        }
    }
    // The run configuration's board, where it has one: its probe and port (Enter chooses them).
    if (rc && rc->board.set) {
        const Board& b = rc->board;
        const std::string probe = board_probe_text(b);
        add(State::kBoard, 0, "Board", ink::kHeading);
        const std::string preset = board_preset(b);  // (a simulator's board is the simulator's machine)
        const std::string sim = preset == "qemu" ? "QEMU " + [&b] { std::string w; const std::string m = qemu_machine(b, &w); return m.empty() ? b.chip : m; }() : preset == "renode" ? "Renode " + (!b.debug_script.empty() ? b.debug_script : b.debug_machine) : std::string();
        // (Each on a row of its own, so that none is cut: the probe, its
        // serial number, its port.)
        Board named = b;
        named.probe.clear();
        const std::string kind = board_probe_text(named);
        const u32 w = cols > 2 ? cols - 2 : 1;
        add(State::kBoard, 0, !probe.empty() ? fit_text(kind.empty() ? probe : kind, w) : !sim.empty() ? sim : !b.port.empty() ? b.port : "Choose the probe\xE2\x80\xA6", probe.empty() && sim.empty() && b.port.empty() ? ink::kMuted : ink::kText, 2);
        if (!probe.empty() && !kind.empty() && !b.probe.empty()) add(State::kBoard, 0, fit_text(b.probe, w), ink::kMuted, 2);
        if (!probe.empty() && !b.port.empty()) add(State::kBoard, 0, fit_text(b.port, w, true), ink::kMuted, 2);
        if (!probe.empty() && !sim.empty()) add(State::kBoard, 0, fit_text("F5 debugs on " + sim + ", not the board", w), ink::kMuted, 2);  // (flashed through the probe, debugged on the simulator)
        if (undebuggable && u.error.empty())  // (F5's error says it whole, below)
            for (std::string& line : wrap_words("F5 has no debugger through it: give the board a \"debug\" (openocd, probe-rs, jlink, qemu)", w)) add(State::kBoard, 0, std::move(line), ink::kWarning, 2);
    }
    add(State::kNone, 0, "");
    if (!u.error.empty())  // (all of it, on as many rows as it takes: its end is often the machine it is about)
        for (std::string& line : wrap_words(u.error, cols)) add(State::kNone, 0, std::move(line), ink::kError);
    // The controls, each with its key; starting (or going on) is the button.
    auto control = [&](State::Act act, const char* mark, const char* label, const char* key, Ink in = ink::kText) {
        Row& r = add(act, 0, label, in);
        r.mark = mark;
        r.mark_ink = in.ink == ink::kText.ink ? ink::kMuted : in;
        r.key = key_symbols(key, font);
    };
    if (u.state == State::kIdle && !u.lent.empty()) {
        control(State::kStop, "\xE2\x96\xA0", "Don't debug it again", "Shift+F5");
    } else if (u.state == State::kIdle) {
        control(State::kStart, "\xE2\x96\xB6", "Start", "F5", ink::kAccentStrong);
        const bool flashing = u.board_waiting && (host_.flash_busy() || host_.build_first_busy());  // (F5 on a board: its session follows)
        if (rc && rc->board.set && !board_preset(rc->board).empty() && !flashing) control(State::kAttachBoard, "\xE2\x86\xB3", "Attach to the board", "");
    } else if (u.state == State::kStarting) {  // (F5 again, or Shift+F5, calls it off)
        control(State::kStop, "\xE2\x96\xA0", "Cancel", "F5");
    } else if (u.state == State::kStopped && u.snapshot()) {  // (py-spy's dump: taken again, or closed)
        control(State::kRestart, "\xE2\x86\xBB", "Dump again", host_.chord_text(SDLK_F5, static_cast<SDL_Keymod>(kPrimaryMod | SDL_KMOD_SHIFT)).c_str());
        control(State::kStop, "\xE2\x96\xA0", "Close", "Shift+F5");
    } else if (u.state == State::kStopped && u.core) {  // (a core: nothing runs; its stack, values and memory only)
        add(State::kNone, 0, u.name + (u.reason.empty() || u.reason == "attach" ? std::string() : " \xC2\xB7 " + u.reason), ink::kMuted);
        control(State::kStop, "\xE2\x96\xA0", "Close", "Shift+F5");
    } else if (u.state == State::kStopped) {
        control(State::kContinue, "\xE2\x96\xB6", "Continue", "F5", ink::kAccentStrong);
        control(State::kOver, "\xE2\x86\xB7", "Step over", "F10");
        control(State::kInto, "\xE2\x86\x93", "Step into", "F7");
        control(State::kOut, "\xE2\x86\x91", "Step out", "Shift+F11");
        if (debug_simulation()) control(State::kClock, "\xE2\x86\xA6", "Step a clock", "");
        if (u.back()) {  // (a replay's, a recording's: backwards too)
            control(State::kBackOver, "\xE2\x86\xB6", "Step back", "Shift+F10");
            control(State::kBackOut, "\xE2\x86\x9F", "Step back out", host_.chord_text(SDLK_F11, static_cast<SDL_Keymod>(SDL_KMOD_CTRL | SDL_KMOD_SHIFT)).c_str());
            control(State::kBackContinue, "\xE2\x97\x80", "Continue backwards", host_.chord_text(SDLK_F5, static_cast<SDL_Keymod>(kCtrlShared ? SDL_KMOD_CTRL : SDL_KMOD_CTRL | SDL_KMOD_SHIFT)).c_str());
        }
        control(State::kRestart, "\xE2\x86\xBB", "Restart", host_.chord_text(SDLK_F5, static_cast<SDL_Keymod>(kPrimaryMod | SDL_KMOD_SHIFT)).c_str());
        control(State::kStop, "\xE2\x96\xA0", "Stop", "Shift+F5");
    } else {
        control(State::kPause, "\xE2\x80\x96", "Pause", "F6");
        control(State::kRestart, "\xE2\x86\xBB", "Restart", host_.chord_text(SDLK_F5, static_cast<SDL_Keymod>(kPrimaryMod | SDL_KMOD_SHIFT)).c_str());
        control(State::kStop, "\xE2\x96\xA0", "Stop", "Shift+F5");
    }
    // A section: its heading, with a count where it is a list.
    auto heading = [&](const char* title, size_t count) {
        add(State::kNone, 0, "");
        Row& r = add(State::kNone, 0, title, ink::kHeading);
        if (count) r.after = std::to_string(count);
    };
    if (u.state == State::kStopped && !u.exception.empty()) {  // the exception it stopped at, and what the debugger says of it
        heading("Exception", 0);
        // (Wrapped: the part that matters, which file, which argument, is its end.)
        for (std::string& line : wrap_words(u.exception, cols)) add(State::kNone, 0, std::move(line), ink::kError);
        const std::string folder = host_.folder();
        for (size_t i = 0; i < u.exception_lines.size() && i < 40; ++i) {
            std::string l = u.exception_lines[i];
            // (A traceback's paths, the project's from its folder.)
            for (size_t at; !folder.empty() && (at = l.find(folder + "/")) != std::string::npos;) l.erase(at, folder.size() + 1);
            for (std::string& w : wrap_words(l, cols > 2 ? cols - 2 : 1)) add(State::kNone, 0, std::move(w), ink::kMuted, 2);
        }
    }
    if (!u.others.empty()) {  // (one alone is the tab's own)
        static const char* const kWord[] = {"not running", "starting", "running", "stopped"};
        heading("Sessions", 1 + u.others.size());
        Row& r = add(State::kSession, 0, u.name.empty() ? std::string("this one") : u.name);
        r.mark = "\xE2\x96\xB8", r.mark_ink = ink::kAccent;  // (the one shown)
        r.after = kWord[u.state];
        for (u32 i = 0; i < u.others.size(); ++i) {
            Row& o = add(State::kSession, i + 1, u.others[i].name.empty() ? std::string("another") : u.others[i].name);
            o.after = kWord[u.others[i].state];
        }
    }
    // A thread's row. (A wave's name is put in as it is drawn: of thousands, only those on show.)
    auto thread_row = [&](u32 i, u32 indent) {
        const State::Thread& t = u.threads[i];
        Row& r = add(State::kThread, i, t.wave ? std::string() : t.name.empty() ? "Thread " + std::to_string(t.id) : t.name, t.id == u.thread ? ink::kStrong : ink::kText, indent);
        r.mark = t.id == u.thread ? "\xE2\x96\xB8" : " ";  // (the one whose stack is shown)
        r.mark_ink = ink::kAccent;
        if (t.id == u.stopped_thread && !u.reason.empty()) r.after = u.reason;
    };
    // The GPU's waves (there may be thousands) are one row, which opens to
    // list them below the variables; the one that stopped, and the one
    // whose stack is shown, are under it all the same.
    const u32 cpu = static_cast<u32>(u.cpu_threads()), all = static_cast<u32>(u.threads.size());
    if (all > 1) {  // (one alone is the stack's own)
        heading("Threads", all);
        if (u.freeze) {  // (the others held while the one shown steps, as the command has it: Enter lets them go)
            Row& r = add(State::kFreeze, 0, "The others held while stepping", ink::kText);
            r.mark = "\xE2\x97\x89";
            r.mark_ink = ink::kAccent;
        }
        for (u32 i = 0; i < cpu; ++i) thread_row(i, 0);
        if (cpu < all) {
            Row& r = add(State::kWaves, 0, "GPU " + std::string(u.words().waves));
            r.mark = u.waves_open ? "\xE2\x96\xBE" : "\xE2\x96\xB8";
            r.after = std::to_string(all - cpu);
            for (const i64 id : {u.stopped_thread, u.thread})
                for (u32 i = cpu; i < all; ++i)
                    if (u.threads[i].id == id) {
                        if (out.back().act != State::kThread || out.back().index != i) thread_row(i, 2);
                        break;
                    }
        }
    }
    Mixed mix;
    u.mix_rows.clear();
    if (mixed_stack(u, u.others, &mix)) {
        // Python and native together: one stack of the two, inner first,
        // the interpreter's own frames one quiet row where they are. The
        // session's own frames are chosen as any; the other side's open
        // their source.
        heading("Call stack (Python and native)", mix.rows.size());
        for (const MixOut& m : mix.rows) {
            if (m.side == 'i') {
                add(State::kNone, 0, std::to_string(m.index) + (m.index == 1 ? " interpreter frame" : " interpreter frames"), ink::kMuted).mark = " ";
                continue;
            }
            const bool own = (m.side == 'p') == mix.py_own;
            const State::Frame& f = (m.side == 'p' ? *mix.py : *mix.native)[m.index];
            const bool here = own && m.index == u.frame;
            Row& r = add(own ? State::kFrame : State::kOtherFrame, own ? m.index : static_cast<u32>(u.mix_rows.size()), display_name(std::string(fn_name(f.name))),
                         here ? ink::kStrong : f.path.empty() ? ink::kMuted : ink::kText);
            if (!own) u.mix_rows.push_back({m.side, false, m.index, f.path, f.line});
            r.mark = here ? "\xE2\x96\xB8" : " ";
            r.mark_ink = ink::kAccent;
            r.after = (f.path.empty() ? std::string() : base_name(f.path) + ":" + std::to_string(f.line) + " \xC2\xB7 ") + (m.side == 'p' ? "py" : "C");
        }
    } else if (!u.frames.empty()) {
        heading("Call stack", u.frames.size());
        // (Below main, what started it: the loader's frames, one quiet row
        // "3 system frames" unless one of them is the one shown.)
        u32 below = static_cast<u32>(u.frames.size());
        for (u32 i = 0; i < u.frames.size(); ++i)
            if (u.frames[i].name == "main" || u.frames[i].name.starts_with("main(")) below = i + 1;
        const bool quiet = below < u.frames.size() && u.frame < below &&
                           std::ranges::none_of(u.frames.begin() + below, u.frames.end(), [](const State::Frame& f) { return !f.path.empty(); });
        if (!quiet) below = static_cast<u32>(u.frames.size());
        // (A run of three or more frames outside the project, a library's
        // (pybind11's templates, CPython's eval loop, libstdc++'s), between
        // the project's own: one quiet row, unless the one shown is in it.)
        const std::string root = host_.folder();
        auto outside = [&](u32 i) { return !root.empty() && !u.frames[i].path.starts_with(root + "/"); };
        auto any_own = [&] { return std::ranges::any_of(u.frames, [&](const State::Frame& f) { return !root.empty() && f.path.starts_with(root + "/"); }); };
        const bool fold = any_own();
        for (u32 i = 0; i < u.frames.size(); ++i) {
            if (i == below) {
                const u32 n = static_cast<u32>(u.frames.size()) - below;
                add(State::kNone, 0, std::to_string(n) + (n == 1 ? " system frame" : " system frames") + " (what started main)", ink::kMuted);
                break;
            }
            if (fold && i > 0 && outside(i)) {
                u32 j = i;
                while (j < below && j < u.frames.size() && outside(j) && j != u.frame) ++j;
                if (j - i >= 3) {
                    add(State::kNone, 0, std::to_string(j - i) + " frames in libraries", ink::kMuted).mark = " ";
                    i = j - 1;
                    continue;
                }
            }
            const State::Frame& f = u.frames[i];
            // (Its name without its parameters, which in C++ would push the
            // name off the row; the dumps keep the whole of it.)
            const std::string whole = display_name(f.name);
            const std::string_view bare = fn_name(whole);
            Row& r = add(State::kFrame, i, bare.empty() ? whole : std::string(bare), i == u.frame ? ink::kStrong : f.path.empty() ? ink::kMuted : ink::kText);
            if (bare != whole) r.words = whole;
            r.mark = i == u.frame ? "\xE2\x96\xB8" : " ";  // (the one shown: where you are)
            r.mark_ink = ink::kAccent;
            if (!f.path.empty()) r.after = base_name(f.path) + ":" + std::to_string(f.line);
        }
        // (Frames past those read: Enter reads more.)
        if (u.frames_more != 0 && !u.snapshot())
            add(State::kMoreFrames, 0, u.frames_more > 0 ? std::to_string(u.frames_more) + (u.frames_more == 1 ? " more frame" : " more frames") : "More frames", ink::kMuted).mark = " ";
    }
    // A value's row: its name, then its value and type apart (drawn in columns below).
    auto valued = [&](Row& r, const std::string& text, bool changed, const std::string& was) {
        auto [value, type] = value_and_type(text);
        r.words = r.text + " = " + text;
        r.is_value = true;
        r.value = std::move(value);
        r.type = std::move(type);
        r.changed = changed;
        if (changed) r.was = value_and_type(was).first;
    };
    if (!u.vars.empty()) {
        heading("Variables", 0);
        bool in_registers = false;
        for (u32 i = 0; i < u.vars.size(); ++i) {
            const State::Var& v = u.vars[i];
            if (v.depth == 0) in_registers = v.name.find("egister") != std::string::npos;
            // (A row of a big array's elements, [100..199], quiet as a scope is: opened, it reads them.)
            Row& r = add(State::kVar, i, v.name, v.depth == 0 || v.unreadable || v.chunk >= 0 ? ink::kMuted : ink::kText, 2 * v.depth);
            if (v.unreadable) r.after = v.value;  // (why the debugger could not read it, quieter)
            else if (v.depth > 0 && !v.value.empty() && v.value != "(read when opened)") {
                valued(r, value_in(v.value, u.var_format(i)), v.changed, v.was);
                if (in_registers) {  // (a register: its number bright, its flags in words after it, quiet; no "long")
                    r.reg = true;
                    if (const size_t gap = r.value.find("  "); gap != std::string::npos) r.note = r.value.substr(gap + 2), r.value.resize(gap);
                    if (r.type == "long" || r.type == "unsigned long" || r.type == "int" || r.type == "uint32_t" || r.type == "uint64_t") r.type.clear();
                }
            }
            r.mark = v.ref > 0 ? (v.open ? "\xE2\x96\xBE" : "\xE2\x96\xB8") : " ";  // a small triangle, down or right
        }
    }
    if (all > 1 && cpu < all && u.waves_open) {
        heading(("GPU " + std::string(u.words().waves)).c_str(), all - cpu);
        for (u32 i = cpu; i < all; ++i) thread_row(i, 0);
    }
    // The expressions watched (always there: the last row adds one).
    heading("Watch", u.watches.size());
    for (u32 i = 0; i < u.watches.size(); ++i) {
        const State::Watch& w = u.watches[i];
        const bool known = u.state == State::kStopped && !w.value.empty();
        Row& r = add(State::kWatch, i, w.expr, !known ? ink::kMuted : ink::kText);
        r.mark = known && w.ref > 0 ? (w.open ? "\xE2\x96\xBE" : "\xE2\x96\xB8") : " ";  // (one with members: a triangle, as a variable's; else under the add row's +)
        if (known && w.failed) r.after = w.value;
        else if (known) valued(r, value_in(w.value, u.watch_format(i)), w.changed, w.before);
        if (!known) continue;
        for (u32 k = 0; k < w.kids.size() && k < 0xFFFF; ++k) {
            const State::Var& v = w.kids[k];
            Row& kr = add(State::kWatchKid, (i << 16) | k, v.name, v.unreadable ? ink::kMuted : ink::kText, 2 * v.depth);
            if (v.unreadable) kr.after = v.value;
            else if (!v.value.empty()) valued(kr, value_in(v.value, u.watch_format(i)), false, {});
            kr.mark = v.ref > 0 ? (v.open ? "\xE2\x96\xBE" : "\xE2\x96\xB8") : " ";
        }
    }
    {
        Row& r = add(State::kWatchAdd, 0, "Add expression\xE2\x80\xA6", ink::kMuted);
        r.mark = "+";
    }
    if (!u.breaks.empty()) {
        size_t count = 0;
        for (const auto& [path, lines] : u.breaks) count += lines.size();
        heading("Breakpoints", count);
        u32 n = 0;
        for (const auto& [path, lines] : u.breaks)
            for (const auto& [l, b] : lines) {
                // (Its mark as the gutter's; one disabled quiet, and what the debugger said of it first.)
                Row& r = add(State::kBreak, n++, base_name(path) + ":" + std::to_string(l + 1), b.off ? ink::kMuted : ink::kText);
                r.mark = b.mark().utf8;
                r.mark_ink = b.off ? ink::kMuted : ink::kError;
                auto then = [&](const std::string& s) { r.after += (r.after.empty() ? "" : ", ") + s; };
                if (b.off) then("disabled");
                else if (b.said == State::Break::kUnverified) then(b.why.empty() ? std::string("not verified") : "not verified: " + b.why);
                if (b.moved_from) then("moved from line " + std::to_string(b.moved_from));
                if (!b.cond.empty()) then("if " + b.cond + (b.failed.empty() ? std::string() : " (could not be evaluated: " + b.failed + ")"));
                if (!b.hits.empty()) then("hit " + b.hits);
                if (!b.log.empty()) then("log \"" + b.log + "\"");
                if (focused && u.sel == out.size() - 1) r.key = key_symbols("Shift+F9", font);  // (the one chosen: what changes its condition)
            }
    }
    if (!u.data.empty()) {
        heading(std::ranges::all_of(u.data, [](const State::Data& d) { return d.access == "write"; }) ? "Writes watched" : "Watched", u.data.size());
        for (u32 i = 0; i < u.data.size(); ++i) {
            Row& r = add(State::kData, i, u.data[i].name);
            if (u.data[i].access != "write") r.after = u.data[i].access == "read" ? "reads" : "reads and writes";
            r.mark = "\xE2\x97\x89";  // (a dot in a ring)
            r.mark_ink = ink::kError;
        }
    }
    // Where a value came from: each write found, the first asked first, and
    // what the last one's line read (Enter: where that came from in turn).
    if (!u.origins.empty()) {
        heading("Where it came from", u.origins.size());
        for (u32 i = 0; i < u.origins.size(); ++i) {
            const State::Origin& o = u.origins[i];
            Row& r = add(State::kOrigin, i, o.expr + (o.value.empty() ? "" : " = " + o.value), o.line ? ink::kText : ink::kMuted, i ? 2 : 0);
            r.mark = i ? "\xE2\x86\x90" : "\xE2\x97\x86";  // (a diamond for the first, an arrow back for each after)
            r.mark_ink = ink::kAccent;
            r.after = o.line ? base_name(o.path) + ":" + std::to_string(o.line) + (o.text.empty() ? std::string() : " " + o.text) : o.why;
        }
        if (!u.origins.back().operands.empty() && u.origins.back().line) {
            for (u32 k = 0; k < u.origins.back().operands.size(); ++k) {
                Row& r = add(State::kOperand, k, u.origins.back().operands[k], ink::kText, 4);
                r.mark = "\xE2\x86\xB3";
                if (focused && u.sel == out.size() - 1) r.key = "Enter: where from";
            }
        }
    }
    // A logpoint over the whole recording: each hit, its values (Enter: that moment).
    if (!u.hits_at.empty()) {
        heading("Logpoint hits", u.hits.size());
        std::string names = u.hits_at + ":";
        for (const std::string& e : u.sweep_exprs) names += "  " + e;
        add(State::kNone, 0, names, ink::kMuted, 2);
        for (u32 i = 0; i < u.hits.size() && i < 2000; ++i) {
            std::string text;
            for (const std::string& c : u.hits[i]) text += (text.empty() ? "" : "  ") + c;
            Row& r = add(State::kHit, i, text.empty() ? std::string("hit") : text);
            r.mark = std::to_string(i + 1);
            r.mark_ink = ink::kMuted;
        }
        if (u.hits.size() > 2000) add(State::kNone, 0, std::to_string(u.hits.size() - 2000) + " more (\"Open the logpoint's hits as a table\")", ink::kMuted, 2);
    }
    if (!u.functions.empty()) {
        heading("Function breakpoints", u.functions.size());
        for (u32 i = 0; i < u.functions.size(); ++i) {
            Row& r = add(State::kFunction, i, u.functions[i]);
            r.mark = "\xC6\x92";  // (a small f)
            r.mark_ink = ink::kError;
        }
    }
    if (!u.ibreaks.empty()) {
        heading("Instruction breakpoints", u.ibreaks.size());
        u32 i = 0;
        for (const u64 a : u.ibreaks) {
            Row& r = add(State::kInstr, i++, hex_u64(a));
            r.mark = "\xE2\x97\x8F";
            r.mark_ink = ink::kError;
        }
    }
    // (The languages the program is in, as far as its breakpoints' and
    // frames' files say: a filter for another language, lldb's C++ and
    // Objective-C throws in a C program, gdb's Ada, left out. None known:
    // all of them.)
    std::set<std::string> langs;
    auto lang_of = [&](const std::string& path) {
        std::string ext = path.substr(path.find_last_of('.') + 1);
        for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (ext == "c") langs.insert("c");
        else if (ext == "cpp" || ext == "cc" || ext == "cxx" || ext == "hpp" || ext == "hh" || ext == "cu" || ext == "hip") langs.insert("c++");
        else if (ext == "m") langs.insert("objc");
        else if (ext == "mm") langs.insert("objc"), langs.insert("c++");
        else if (ext == "adb" || ext == "ads") langs.insert("ada");
        else if (ext == "swift") langs.insert("swift");
        else if (ext == "rs") langs.insert("rust");
        else if (ext == "py") langs.insert("python");
    };
    for (const auto& [path, lines] : u.breaks) lang_of(path);
    for (const State::Frame& f : u.frames) lang_of(f.path);
    // (None yet, before a breakpoint or a stop: the project's own sources,
    // its folder's and its src's, looked at once a project.)
    if (langs.empty()) {
        static std::string looked;
        static std::set<std::string> found;
        if (const std::string root = host_.build_root(); root != looked) {
            looked = root;
            found.clear();
            std::swap(langs, found);
            if (!root.empty() && !is_remote(root))
                for (const std::string& dir : {root, root + "/src", root + "/source", root + "/lib"})
                    for (const FsEntry& e : fs_list(dir))
                        if (!e.dir && e.name.find('.') != std::string::npos) lang_of(e.name);
            std::swap(langs, found);
        }
        langs = found;
    }
    auto relevant = [&](const std::string& label) {
        if (langs.empty() || langs.contains("python")) return true;
        if (label.find("Objective-C") != std::string::npos) return langs.contains("objc");
        if (label.find("C++") != std::string::npos) return langs.contains("c++");
        if (label.find("Ada") != std::string::npos) return langs.contains("ada");
        if (label.find("Swift") != std::string::npos) return langs.contains("swift");
        if (label.find("Rust") != std::string::npos) return langs.contains("rust");
        return true;
    };
    u32 shown_filters = 0;
    for (const State::Filter& f : u.filters) shown_filters += relevant(f.label) || u.choice(f).on;
    const bool sanitizer_row = u.compiled() && u.dap && (u.sanitized == 1 || u.sanitize != -1);
    if (shown_filters || sanitizer_row) {  // the exceptions it can stop at, each on or off (Enter), with its condition (Shift+F9)
        heading("Exceptions", 0);
        if (sanitizer_row) {  // (a sanitized program's reports: stopped at, or not)
            const bool on = u.sanitize == 1 || (u.sanitize == -1 && u.sanitized == 1);
            Row& r = add(State::kSanitize, 0, "Sanitizer reports", on ? ink::kText : ink::kMuted);
            r.mark = on ? "\xE2\x97\x89" : "\xE2\x97\x8B";
            r.mark_ink = on ? ink::kError : ink::kMuted;
        }
        for (u32 i = 0; i < u.filters.size(); ++i) {
            if (!relevant(u.filters[i].label) && !u.choice(u.filters[i]).on) continue;
            const State::Choice c = u.choice(u.filters[i]);
            Row& r = add(State::kException, i, u.filters[i].label, c.on ? ink::kText : ink::kMuted);
            r.mark = c.on ? "\xE2\x97\x89" : "\xE2\x97\x8B";  // (a dot in a ring, or a ring)
            r.mark_ink = c.on ? ink::kError : ink::kMuted;
            if (!c.cond.empty()) r.after = "if " + c.cond;
            if (focused && u.sel == out.size() - 1 && u.filters[i].condition && u.can.exception_options) r.key = key_symbols("Shift+F9", font);
        }
    }
    if (!u.output.empty() || !u.partial.empty()) {
        // (Its last lines: the whole of it, a test runner's report say, is
        // the Console's, at the window's foot, where it has the room.)
        heading("Output", 0);
        constexpr size_t kLast = 8;
        const size_t from = u.output.size() > kLast ? u.output.size() - kLast : 0;
        if (from) add(State::kNone, 0, std::to_string(from) + (from == 1 ? " line" : " lines") + " before these: all of it in the Console", ink::kMuted);
        // (A line wider than the tab wrapped: its end is what it says. One that fits, as written.)
        auto line = [&](const std::string& l) {
            if (width_of(l) <= cols) return void(add(State::kNone, 0, l));
            for (std::string& w : wrap_words(l, cols)) add(State::kNone, 0, std::move(w));
        };
        for (size_t i = from; i < u.output.size(); ++i) line(u.output[i]);
        if (!u.partial.empty()) line(u.partial);
    }
    // The chosen row: one that does something.
    if (chose && (u.sel >= out.size() || out[u.sel].act != chosen_act || out[u.sel].index != chosen_index))
        for (u32 i = 0; i < out.size(); ++i)
            if (out[i].act == chosen_act && out[i].index == chosen_index) {
                u.sel = i;
                break;
            }
    if (u.sel >= out.size() || out[u.sel].act == State::kNone) {
        u.sel = 0;
        for (u32 i = 0; i < out.size(); ++i)
            if (out[i].act != State::kNone) {
                u.sel = i;
                break;
            }
    }
    const u32 body = rows > 2 ? rows - 2 : 0;
    if (u.wheel) {  // (the wheel: the rows move, and the chosen one with them where it would leave the view)
        const i64 most = out.size() > body ? static_cast<i64>(out.size() - body) : 0;
        u.top = static_cast<u32>(std::clamp<i64>(static_cast<i64>(u.top) + u.wheel, 0, most));
        u.wheel = 0;
        auto pick = [&](u32 from, int step) {
            for (i64 i = from; i >= static_cast<i64>(u.top) && i < static_cast<i64>(std::min<size_t>(out.size(), u.top + body)); i += step)
                if (out[static_cast<size_t>(i)].act != State::kNone) return u.sel = static_cast<u32>(i), true;
            return false;
        };
        if (u.sel < u.top) pick(u.top, 1);
        else if (body && u.sel >= u.top + body) pick(u.top + body - 1, -1);
    }
    if (u.sel < u.top) u.top = u.sel;
    if (body && u.sel >= u.top + body) u.top = u.sel - body + 1;
    if (out.size() <= body) u.top = 0;
    // (A field's value is lit, not its heading: one row lit.)
    const State::Act chosen = u.sel < out.size() ? out[u.sel].act : State::kNone;
    const bool field = chosen == State::kProgram || chosen == State::kArgs || chosen == State::kCwd || chosen == State::kBoard;
    // Values' rows: their values start in one column, past the longest
    // name on show (to two fifths of the tab at most), so that they read
    // down as a column; a type at the right where it fits.
    u32 value_col = 0;
    for (u32 r = 0; r < body && u.top + r < out.size(); ++r)
        if (const Row& row = out[u.top + r]; row.is_value) value_col = std::max(value_col, row.indent + 2 + width_of(row.text) + 2);
    value_col = std::min(value_col, std::max<u32>(cols * 2 / 5, 8));
    for (u32 r = 0; r < body && u.top + r < out.size(); ++r) {
        const Row& row = out[u.top + r];
        u32 c = row.indent;
        if (row.is_value) {
            if (!row.mark.empty()) c = put(box, font, 2 + r, c, row.mark, row.mark_ink) + 1;
            const u32 vc = std::max(value_col, c + 1);
            c = put(box, font, 2 + r, c, fit_text(row.text, vc > c + 2 ? vc - c - 1 : 1), row.ink);
            if (vc >= cols) continue;
            // The type, quiet, at the right, where the value leaves it room.
            const u32 room = cols - vc;
            std::string type = row.type;
            const u32 vw = width_of(row.value) + (row.changed && !row.was.empty() ? width_of(row.was) + 3 : 0) + (row.note.empty() ? 0 : width_of(row.note) + 2);
            if (!type.empty()) {  // (cut short at its end, not dropped, where it is long)
                const u32 most = std::min(vw + 3 < room ? room - vw - 3 : 0u, room * 2 / 5);
                if (width_of(type) > most) type = most >= 6 ? fit_text(type, most) : std::string();
            }
            const u32 tw = type.empty() ? 0 : width_of(type) + 1;
            const u32 vroom = room > tw ? room - tw : 1;
            const Ink vin{row.changed ? kInkValueChanged : row.reg ? kInkValueNumber : value_ink(row.value), row.changed ? static_cast<u32>(Font::kBold) : 0u};
            u32 e = put(box, font, 2 + r, vc, fit_text(row.value, vroom), vin);
            if (!row.note.empty() && e + 3 < vc + vroom) e = put(box, font, 2 + r, e + 2, fit_text(row.note, vc + vroom - e - 2), Ink{kInkValueQuiet, 0});
            if (row.changed && !row.was.empty() && e + 4 < vc + vroom) put(box, font, 2 + r, e + 1, fit_text("\xE2\x86\x90 " + row.was, vc + vroom - e - 1), Ink{kInkValueQuiet, 0});
            if (!type.empty()) put(box, font, 2 + r, cols - tw + 1, type, Ink{kInkValueType, 0});
            if (u.top + r == u.sel) light_row(box, 2 + r, focused);
            continue;
        }
        if (!row.mark.empty()) c = put(box, font, 2 + r, c, row.mark, row.mark_ink) + 1;
        const u32 key_w = row.key.empty() ? 0 : width_of(row.key) + 2;
        const u32 room = cols > c + key_w ? cols - c - key_w : 0;
        const std::string& text = row.act == State::kThread && row.text.empty() && row.index < u.threads.size() ? u.threads[row.index].name : row.text;
        // (What follows a row, a frame's file:line, kept whole: the text is
        // cut first, down to a dozen cells.)
        const u32 after_w = row.after.empty() ? 0 : width_of(row.after) + 1;
        c = put(box, font, 2 + r, c, fit_text(text, after_w && room > after_w + 12 ? room - after_w : room), row.ink);
        if (!row.after.empty() && c + 3 < cols - key_w) put(box, font, 2 + r, c + 1, fit_text(row.after, cols - key_w - c - 1), ink::kMuted);
        if (key_w && key_w < cols) put(box, font, 2 + r, cols - key_w + 2, row.key, ink::kMuted);
        if (field ? row.act == chosen && row.indent > 0 : u.top + r == u.sel) light_row(box, 2 + r, focused);
    }
}

// What a row of the Debug tab does.
void Debugger::debug_do(u32 i) {
    State& u = *s_;
    if (i >= u.rows.size()) return;
    const State::Row row = u.rows[i];
    u.sel = i;
    ++gen_;
    host_.redraw();
    auto field = [&](const char* prompt, std::string* into, int mode) {
        std::string start = *into;
        if (mode != kFindInput && start.empty()) {
            const std::string root = host_.folder();
            start = (!root.empty() ? root : host_.default_workdir()) + "/";
        }
        if (mode != kFindInput) start = tilde_path(start);
        host_.ask(mode == kFindOpen ? Host::kFile : mode == kFindFolder ? Host::kFolder : Host::kText, prompt, start, [this, into](const std::string& v) {
            *into = v;
            ++gen_;
            host_.redraw();
        });
    };
    switch (row.act) {
        case State::kProgram: {
            std::string start = u.program;
            if (start.empty()) start = (!host_.folder().empty() ? host_.folder() : host_.default_workdir()) + "/";
            start = tilde_path(start);
            choose_program(start, [this](const std::string& v) {
                s_->program = v;
                ++gen_;
                host_.redraw();
            });
            break;
        }
        case State::kArgs: field("Arguments", &u.args, kFindInput); break;
        case State::kCwd: field("Working directory", &u.cwd, kFindFolder); break;
        case State::kBoard: host_.probe_choose(); break;
        case State::kStart:
        case State::kContinue: debug_start(); break;
        case State::kPause: debug_command("pause"); break;
        case State::kOver: debug_command("next"); break;
        case State::kBackOver: debug_reverse("next"); break;
        case State::kBackOut: debug_reverse("finish"); break;
        case State::kBackContinue: debug_reverse("continue"); break;
        case State::kInto: debug_command("stepIn"); break;
        case State::kOut: debug_command("stepOut"); break;
        case State::kClock: debug_command("blitStepClock"); break;
        case State::kStop: debug_command("stop"); break;
        case State::kRestart: debug_restart(); break;
        case State::kAttachBoard: debug_board(true); break;
        case State::kFault: debug_fault_open(); break;
        case State::kThread: debug_thread(row.index); break;
        case State::kWaves: u.waves_open = !u.waves_open; break;
        case State::kFrame: debug_frame(row.index, true); break;
        case State::kMoreFrames: debug_more_frames(); break;
        case State::kFreeze: debug_freeze_toggle(); break;
        case State::kSanitize: debug_sanitizer_toggle(); break;
        case State::kSignals: debug_signals_open(); break;
        case State::kOtherFrame:  // (the other side's frame, of a merged stack: its source)
            if (row.index < u.mix_rows.size() && !u.mix_rows[row.index].path.empty())
                host_.open_at(u.mix_rows[row.index].path, u.mix_rows[row.index].line ? u.mix_rows[row.index].line - 1 : 0, false, true);
            break;
        case State::kVar: debug_expand(row.index); break;
        case State::kWatchKid: debug_watch_open(row.index >> 16, static_cast<i32>(row.index & 0xFFFF)); break;
        case State::kWatch:
        case State::kWatchAdd: {  // an expression to watch, or one watched changed (nothing typed: it goes)
            const bool fresh = row.act == State::kWatchAdd;
            const u32 at = row.index;
            host_.ask(Host::kText, "Watch", fresh || at >= u.watches.size() ? host_.expr_at_cursor() : u.watches[at].expr, [this, fresh, at](const std::string& typed) {
                State& v = *s_;
                const std::string e = trimmed(typed);
                if (fresh && !e.empty()) v.watches.push_back({e, {}, false, 0, 0, 0, false, {}});
                else if (!fresh && at < v.watches.size() && e.empty()) v.watches.erase(v.watches.begin() + at);
                else if (!fresh && at < v.watches.size()) v.watches[at] = {e, {}, false, 0, 0, 0, false, {}};
                debug_watch_eval();
                ++gen_;
                host_.redraw();
            });
            break;
        }
        case State::kBreak: {  // the breakpoint's line
            u32 n = 0;
            for (const auto& [path, lines] : u.breaks)
                for (const auto& [l, b] : lines)
                    if (n++ == row.index) host_.open_at(path, l, false, false);
            break;
        }
        case State::kFunction: {  // its name changed (nothing: it goes)
            const u32 at = row.index;
            host_.ask(Host::kText, "Function", at < u.functions.size() ? u.functions[at] : std::string(), [this, at](const std::string& typed) {
                State& v = *s_;
                if (at >= v.functions.size()) return;
                if (trimmed(typed).empty()) v.functions.erase(v.functions.begin() + at);
                else v.functions[at] = trimmed(typed);
                debug_send_functions();
                ++gen_;
                host_.redraw();
            });
            break;
        }
        case State::kData: break;
        case State::kOrigin:  // (the line that wrote it)
            if (row.index < u.origins.size() && u.origins[row.index].line) host_.open_at(u.origins[row.index].path, u.origins[row.index].line - 1, false, true);
            break;
        case State::kOperand:  // (what the line read: where that came from)
            if (!u.origins.empty() && row.index < u.origins.back().operands.size()) debug_origin(u.origins.back().operands[row.index]);
            break;
        case State::kHit: debug_sweep_goto(row.index + 1); break;
        case State::kRecord: debug_record_toggle(); break;
        case State::kException:  // stopped at, or not
            if (row.index < u.filters.size()) {
                State::Choice c = u.choice(u.filters[row.index]);
                c.on = !c.on;
                u.exceptions[u.filters[row.index].id] = c;
                debug_send_exceptions();
            }
            break;
        case State::kSession:  // that one shown
            if (row.index > 0) debug_switch(row.index - 1);
            break;
        case State::kInstr: {  // its instruction, where the disassembly has it
            auto it = u.ibreaks.begin();
            std::advance(it, std::min<size_t>(row.index, u.ibreaks.size() - 1));
            Editor* d = u.disasm_doc ? host_.editor_of(u.disasm_doc) : nullptr;
            const auto at = std::ranges::find(u.disasm_addrs, *it);
            if (!d || at == u.disasm_addrs.end()) break;
            debug_disasm_open();
            d->move_to(d->buf.line_start(static_cast<u64>(at - u.disasm_addrs.begin())), false);
            host_.scroll_to_cursor();
            break;
        }
        case State::kNone: break;
    }
}

void Debugger::debug_panel_click(int row, int col, const SDL_MouseButtonEvent& b) {
    (void)col;
    State& u = *s_;
    if (b.button != SDL_BUTTON_LEFT || row < 2) return;
    debug_do(u.top + static_cast<u32>(row - 2));
}

void Debugger::debug_panel_wheel(float dy) {
    if (!s_ || dy == 0) return;
    s_->wheel -= static_cast<i32>(std::lround(dy * 3));
    ++gen_;
    host_.redraw();
}

// The Debug tab's row chosen, copied: a variable's or a watch's value
// ('v'; 'n', "name = value"; 'e', how to name it in an expression, as the
// debugger says, else its name), or on the stack (a frame's row or its
// heading) the call stack shown, a frame a line ('s'), or every thread's
// ('a', the program paused for them as the hung-threads view pauses it).
void Debugger::debug_copy(char what) {
    State& u = *s_;
    const u32 n = static_cast<u32>(u.rows.size());
    if (u.sel >= n) return;
    const State::Row& row = u.rows[u.sel];
    auto copied = [this](const std::string& text, const std::string& said) {
        host_.clip_set(text);
        host_.notify("Copied " + said);
    };
    auto frame_line = [](const std::string& name, const std::string& path, u32 line) {
        return name + (path.empty() ? std::string() : "  " + path + ":" + std::to_string(line)) + "\n";
    };
    // (The stack: a frame's row, or the heading above them.)
    bool stack = row.act == State::kFrame || row.act == State::kMoreFrames;
    if (!stack && row.act == State::kNone)
        for (u32 i = u.sel + 1; i < n && u.rows[i].act != State::kNone; ++i)
            if (u.rows[i].act == State::kFrame) stack = true;
    if (stack && what == 'a') {
        if (!u.dap || u.state != State::kStopped) return host_.notify("Every thread's stack is copied while the program is stopped", 1);
        return debug_all_threads([copied, frame_line](std::vector<HungThread> threads, const std::string& why) {
            if (threads.empty()) return copied(std::string(), "nothing: " + (why.empty() ? std::string("no threads") : why));
            std::string text;
            for (const HungThread& t : threads) {
                text += "Thread " + std::to_string(t.id) + (t.name.empty() ? std::string() : " (" + t.name + ")") + "\n";
                for (const HungFrame& f : t.frames) text += "  " + frame_line(f.name, f.path, f.line);
                text += "\n";
            }
            copied(text, "every thread's call stack (" + std::to_string(threads.size()) + " threads)");
        });
    }
    if (stack) {
        if (u.frames.empty()) return;
        std::string text;
        for (const State::Frame& f : u.frames) text += frame_line(f.name, f.path, f.line);
        return copied(text, "the call stack (" + std::to_string(u.frames.size()) + (u.frames.size() == 1 ? " frame)" : " frames)"));
    }
    // (A variable, a watch, a watch's member.)
    std::string name, value, expr;
    if (row.act == State::kVar && row.index < u.vars.size()) {
        const State::Var& v = u.vars[row.index];
        if (v.chunk >= 0) return;
        name = v.name, value = v.value, expr = v.expr.empty() && v.depth <= 1 ? v.name : v.expr;
    } else if (row.act == State::kWatch && row.index < u.watches.size()) {
        const State::Watch& w = u.watches[row.index];
        if (w.failed) return;
        name = w.expr, value = w.value, expr = w.expr;
    } else if (row.act == State::kWatchKid) {
        const u32 w = row.index >> 16, at = row.index & 0xFFFF;
        if (w >= u.watches.size() || at >= u.watches[w].kids.size() || u.watches[w].kids[at].chunk >= 0) return;
        const State::Var& v = u.watches[w].kids[at];
        name = v.name, value = v.value, expr = v.expr;
    } else {
        return;
    }
    value = value_and_type(value).first;  // (without its type, which blit put after it: as the value column shows it)
    if (what == 'e') {
        if (expr.empty()) return host_.notify("The debugger does not say how to name " + name + " in an expression", 1);
        return copied(expr, expr);
    }
    if (what == 'n') return copied(name + " = " + value, name + " = " + value.substr(0, 60));
    copied(value, "the value of " + name);
}

bool Debugger::debug_panel_key(const SDL_KeyboardEvent& k) {
    State& u = *s_;
    const u32 n = static_cast<u32>(u.rows.size());
    auto step = [&](int by) {
        u32 at = u.sel;
        for (u32 tries = 0; tries < n; ++tries) {
            at = static_cast<u32>((static_cast<int>(at) + by + static_cast<int>(n)) % static_cast<int>(n));
            const State::Row& r = u.rows[at];
            const bool same_field = r.act == u.rows[u.sel].act && (r.act == State::kProgram || r.act == State::kArgs || r.act == State::kCwd);
            if (r.act != State::kNone && !same_field) break;
        }
        u.sel = at;
    };
    if (n == 0) return false;
    switch (k.key) {
        case SDLK_UP: step(-1); break;
        case SDLK_DOWN: step(1); break;
        case SDLK_HOME:  // the first row that does something, or the last
        case SDLK_END:
            u.sel = k.key == SDLK_HOME ? n - 1 : 0;
            step(k.key == SDLK_HOME ? 1 : -1);
            break;
        case SDLK_SPACE:  // (on a breakpoint: disabled, or enabled again)
            if (u.sel < n && u.rows[u.sel].act == State::kBreak) return debug_enable_break(), true;
            debug_do(u.sel);
            return true;
        case SDLK_RETURN:
        case SDLK_KP_ENTER: debug_do(u.sel); return true;
        case SDLK_F2:  // a variable's value set
            if (u.sel < n && u.rows[u.sel].act == State::kVar) debug_set_value(u.rows[u.sel].index);
            return true;
        case SDLK_C:  // copied (Ctrl+C, Cmd+C), as y
            if (!(k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI))) return false;
            [[fallthrough]];
        case SDLK_Y:  // a value copied; with Shift "name = value" (on the stack: every thread's)
            debug_copy(k.mod & SDL_KMOD_SHIFT ? (u.sel < n && (u.rows[u.sel].act == State::kFrame || u.rows[u.sel].act == State::kNone) ? 'a' : 'n') : u.sel < n && u.rows[u.sel].act == State::kFrame ? 's' : 'v');
            return true;
        case SDLK_E:  // a variable copied as an expression (the debugger's name for it: p->items[3])
            debug_copy('e');
            return true;
        case SDLK_O:  // where a variable's (or a watch's) value came from, in a recording
            if (u.sel < n && u.rows[u.sel].act == State::kVar && u.rows[u.sel].index < u.vars.size()) {
                const State::Var& v = u.vars[u.rows[u.sel].index];
                if (v.depth > 1) return host_.notify("A member's origin is asked by its whole expression: the cursor on it in the code, or a watch of it"), true;
                debug_origin(v.name);
            } else if (u.sel < n && u.rows[u.sel].act == State::kWatch && u.rows[u.sel].index < u.watches.size()) {
                debug_origin(u.watches[u.rows[u.sel].index].expr);
            } else if (u.sel < n && u.rows[u.sel].act == State::kOperand) {
                debug_do(u.sel);
            }
            return true;
        case SDLK_W:  // a variable's writes watched (again: no longer); with Shift, its reads, or both, chosen
            if (u.sel < n && u.rows[u.sel].act == State::kVar) {
                if (k.mod & SDL_KMOD_SHIFT) debug_watch_pick(u.rows[u.sel].index);
                else debug_watch_writes(u.rows[u.sel].index);
            }
            return true;
        case SDLK_X:  // a variable's or a watch's value (its members' too) in hex, then binary, then as the debugger says
            if (u.sel < n && (u.rows[u.sel].act == State::kVar || u.rows[u.sel].act == State::kWatch || u.rows[u.sel].act == State::kWatchKid)) {
                const State::Row& r = u.rows[u.sel];
                std::string key, name;
                u8 now = 0;
                if (r.act == State::kVar && r.index < u.vars.size()) key = u.var_path(r.index), name = u.vars[r.index].name, now = u.var_format(r.index);
                const u32 w = r.act == State::kWatchKid ? r.index >> 16 : r.index;
                if (r.act != State::kVar && w < u.watches.size()) key = "watch:" + u.watches[w].expr, name = u.watches[w].expr, now = u.watch_format(w);
                if (key.empty()) return true;
                const u8 next = static_cast<u8>((now + 1) % 3);
                if (next == 0) u.formats.erase(key);
                else u.formats[key] = next;
                host_.notify(name + (next == 1 ? " in hex" : next == 2 ? " in binary" : " as the debugger shows it") + " (X: the next)");
                ++gen_;  // (the Debug tab is drawn again only when this moves)
                host_.redraw();
            }
            return true;
        case SDLK_T:  // a variable's value as a table (a DataFrame, an array: Python's)
            if (u.sel < n && u.rows[u.sel].act == State::kVar) debug_var_table(u.rows[u.sel].index);
            return true;
        case SDLK_M:  // the memory a variable is in
            if (u.sel < n && u.rows[u.sel].act == State::kVar && u.rows[u.sel].index < u.vars.size()) {
                const State::Var& v = u.vars[u.rows[u.sel].index];
                if (!u.can.read_memory) return host_.notify("This debugger cannot read memory"), true;
                if (const u64 to = pointer_value(v.value)) debug_memory_open(to, v.name);  // (a pointer: what it points at)
                else if (v.addr) debug_memory_open(v.addr, v.name);
                else if (u.state == State::kStopped) debug_memory_at("&" + v.name, {});  // (gdb says where none is)
            }
            return true;
        case SDLK_RIGHT:
        case SDLK_LEFT:  // a variable opened or shut, or the GPU's waves listed or not
            if (u.sel < n && u.rows[u.sel].act == State::kWaves) u.waves_open = k.key == SDLK_RIGHT;
            if (u.sel < n && u.rows[u.sel].act == State::kThread && k.key == SDLK_LEFT && u.waves_open && u.rows[u.sel].index < u.threads.size() && u.threads[u.rows[u.sel].index].wave) {
                u.waves_open = false;  // (Left on a wave of the list: shut, back on the waves' row)
                for (u32 i = 0; i < n; ++i)
                    if (u.rows[i].act == State::kWaves) u.sel = i;
            }
            if (u.sel < n && u.rows[u.sel].act == State::kVar) {
                const State::Var& v = u.vars[u.rows[u.sel].index];
                if (v.open == (k.key == SDLK_LEFT)) debug_expand(u.rows[u.sel].index);
            }
            if (u.sel < n && (u.rows[u.sel].act == State::kWatch || u.rows[u.sel].act == State::kWatchKid)) {  // a watch's members opened, or shut
                const bool kid = u.rows[u.sel].act == State::kWatchKid;
                const u32 w = kid ? u.rows[u.sel].index >> 16 : u.rows[u.sel].index, at = u.rows[u.sel].index & 0xFFFF;
                if (w < u.watches.size() && (!kid || at < u.watches[w].kids.size())) {
                    const bool open = kid ? u.watches[w].kids[at].open : u.watches[w].open;
                    if (open == (k.key == SDLK_LEFT)) debug_watch_open(w, kid ? static_cast<i32>(at) : -1);
                }
            }
            break;
        case SDLK_DELETE:
        case SDLK_BACKSPACE:  // a breakpoint taken away, or an expression no longer watched
            if (u.sel < n && u.rows[u.sel].act == State::kWatch && u.rows[u.sel].index < u.watches.size()) {
                u.watches.erase(u.watches.begin() + u.rows[u.sel].index);
                break;
            }
            if (u.sel < n && (u.rows[u.sel].act == State::kOrigin || u.rows[u.sel].act == State::kOperand)) {  // (the trail forgotten)
                u.origins.clear();
                break;
            }
            if (u.sel < n && u.rows[u.sel].act == State::kHit) {
                u.hits.clear(), u.hits_at.clear();
                break;
            }
            if (u.sel < n && u.rows[u.sel].act == State::kData && u.rows[u.sel].index < u.data.size()) {
                debug_data_drop(u.rows[u.sel].index);
                ++gen_;
                host_.redraw();
                return true;
            }
            if (u.sel < n && u.rows[u.sel].act == State::kSession) {  // a session stopped
                const u32 at = u.rows[u.sel].index;
                if (at == 0) {
                    debug_command("stop");
                } else if (at - 1 < u.others.size()) {
                    std::swap(u.session(), u.others[at - 1]);
                    u.background = true;
                    debug_end();
                    u.background = false;
                    std::swap(u.session(), u.others[at - 1]);
                    u.others.erase(u.others.begin() + (at - 1));
                }
                ++gen_;
                host_.redraw();
                return true;
            }
            if (u.sel < n && u.rows[u.sel].act == State::kInstr && u.rows[u.sel].index < u.ibreaks.size()) {
                auto it = u.ibreaks.begin();
                std::advance(it, u.rows[u.sel].index);
                u.ibreaks.erase(it);
                debug_send_instructions();
                ++gen_;
                host_.redraw();
                return true;
            }
            if (u.sel < n && u.rows[u.sel].act == State::kFunction && u.rows[u.sel].index < u.functions.size()) {
                u.functions.erase(u.functions.begin() + u.rows[u.sel].index);
                debug_send_functions();
                ++gen_;
                host_.redraw();
                return true;
            }
            if (u.sel < n && u.rows[u.sel].act == State::kBreak) {
                u32 i = 0;
                for (auto it = u.breaks.begin(); it != u.breaks.end(); ++it)
                    for (const auto& [l, b] : it->second)
                        if (i++ == u.rows[u.sel].index) {
                            const std::string path = it->first;
                            it->second.erase(l);
                            if (it->second.empty()) {
                                u.breaks.erase(it);
                                u.unfollow(host_, path);
                            }
                            debug_send_breaks(path);
                            ++gen_;
                            host_.redraw();
                            return true;
                        }
            }
            return true;
        default: return false;
    }
    ++gen_;
    host_.redraw();
    return true;
}

// ---------------------------------------------------------------- the stopped line, in the text

// Where it stopped, after the line's end; and after each line of the
// function it stopped in, from its start to there, the values of the
// variables the line names (by name, among the frame's: not in a comment or
// a string, as the colours have them, and not a member's, after . -> or ::).
// Made again only when something they are of changes.
void Debugger::debug_marks(std::span<const View> views) {
    if (s_->state == State::kRunning) return debug_probe_marks(views);
    if (s_->state != State::kStopped) return;
    State& u = *s_;
    if (u.frame >= u.frames.size()) return;
    const State::Frame& f = u.frames[u.frame];
    for (u32 vi = 0; vi < views.size() && vi < kMaxViews; ++vi) {
        if (!views[vi].ed || !views[vi].grid) continue;
        GridSpec& g = *views[vi].grid;
        Editor* const d = views[vi].ed;
        const Syntax& syntax = *views[vi].syntax;
        u64 l = ~0ull;
        const bool instructions = u.disasm_doc && views[vi].doc == u.disasm_doc;
        if (instructions && !u.disasm_ins.empty()) {  // (the cursor near an end: more of it)
            const u64 cl = d->buf.line_of(d->cursor());
            if (cl < 3 && !u.disasm_top) debug_disasm_more(-1);
            else if (cl + 4 >= d->buf.line_count() && !u.disasm_bottom) debug_disasm_more(1);
        }
        if (instructions) {  // the disassembly: the instruction's line
            for (size_t k = 0; k < u.disasm_addrs.size() && f.ip; ++k)
                if (u.disasm_addrs[k] == f.ip) l = k;
        } else if (!d->path.empty() && f.line && full_path(d->path) == f.path) {
            l = f.line - 1;
        }
        if (l == ~0ull || l >= d->buf.line_count()) continue;
        const Buffer& buf = d->buf;
        const Highlights& hl = syntax.highlights();
        State::Inline& c = u.inline_[vi];
        const u64 key[] = {gen_, views[vi].doc, d->revision(), g.top_line, g.bottom(), hl.size(), hl.base, host_.inline_values(), host_.looks().font->generation()};
        if (!std::equal(std::begin(key), std::end(key), std::begin(c.key))) {
            std::copy(std::begin(key), std::end(key), std::begin(c.key));
            c.notes.clear();
            c.cells.clear();
            c.texts.clear();
            std::vector<std::pair<u64, std::string>> lines;  // (each line's values)
            std::vector<std::vector<std::pair<size_t, size_t>>> lit;  // (and in each, where those changed since the stop before are: the accent)
            std::vector<std::vector<std::pair<size_t, size_t>>> vals;  // (and where each value is, for its colour)
            if (!instructions && host_.inline_values()) {
                // The frame's variables, by name (the first of a name: the innermost block's).
                std::map<std::string, std::string, std::less<>> values;
                std::set<std::string, std::less<>> changed;
                for (const State::Var& v : u.vars) {
                    if (v.depth != 1 || v.name.empty() || v.unreadable) continue;
                    // (One that cannot be read, optimized out, said on no line: the Variables list says it once.)
                    if (v.value.starts_with("<error") || v.value.starts_with("<optimized out") || v.value.starts_with("<not available") || v.value == "optimized out") continue;
                    if (u.script && (v.value.starts_with("\xC6\x92 ") || v.value.starts_with("class "))) continue;  // (JavaScript's functions and classes are variables too, whose value is their source)
                    std::string value = v.value.substr(0, v.value.find("  ("));
                    for (char& ch : value)
                        if (ch == '\n' || ch == '\r' || ch == '\t') ch = ' ';
                    // (A pointer short: 0x0000555555643610 as 0x555555643610, all zeros as NULL.)
                    if (value.starts_with("0x") && value.size() > 3) {
                        size_t z = 2;
                        while (z < value.size() && value[z] == '0') ++z;
                        if (z == value.size() || value[z] == ' ') value = "NULL" + value.substr(z);
                        else if (z > 2) value.erase(2, z - 2);
                    }
                    if (width_of(value) > 40) value = value.substr(0, 39) + "\xE2\x80\xA6";
                    if (v.changed && !values.contains(v.name)) changed.insert(v.name);
                    values.try_emplace(v.name, std::move(value));
                }
                // From the start of the function it stopped in (or the top of the view) to the line.
                u64 first = g.top_line;
                const u64 at = buf.line_start(l);
                for (const SyntaxScope& sc : syntax.structure().scopes)
                    if ((sc.kind == 12 || sc.kind == 6) && sc.start <= at && at < sc.end) first = buf.line_of(sc.start);
                first = std::max(first, g.top_line);
                const std::vector<std::string>& names = syntax.style_names();
                auto quiet = [&](u64 pos) {  // (in a comment or a string)
                    if (hl.empty() || pos < hl.base || pos >= hl.end) return false;
                    const size_t i = hl.upper(pos);
                    const u8 st = i ? hl.style[i - 1] : 0;
                    return st < names.size() && (names[st].starts_with("comment") || names[st].starts_with("string"));
                };
                // (Each name once: on the last line before the stop that names it.)
                std::set<std::string, std::less<>> named;
                const u64 last = std::min<u64>(l, g.bottom() == 0 ? 0 : g.bottom() - 1);
                for (u64 line = last + 1; !values.empty() && line-- > first;) {
                    const u64 start = buf.line_start(line);
                    const std::string text = buf.text(start, d->line_end(line) - start);
                    std::string said;
                    std::vector<std::pair<size_t, size_t>> said_lit, said_vals;
                    std::vector<std::string_view> seen;
                    for (size_t i = 0; i < text.size();) {
                        const auto word = [](char ch) { return std::isalnum(static_cast<unsigned char>(ch)) || ch == '_'; };
                        if (!word(text[i]) || std::isdigit(static_cast<unsigned char>(text[i]))) {
                            while (i < text.size() && word(text[i])) ++i;  // (a number, all of it)
                            if (i < text.size() && !word(text[i])) ++i;
                            continue;
                        }
                        size_t e = i;
                        while (e < text.size() && word(text[e])) ++e;
                        const std::string_view name(text.data() + i, e - i);
                        const bool member = (i >= 1 && text[i - 1] == '.') || (i >= 2 && (text.compare(i - 2, 2, "->") == 0 || text.compare(i - 2, 2, "::") == 0));
                        if (const auto v = values.find(name); v != values.end() && !member && std::ranges::find(seen, name) == seen.end() && !named.contains(name) && !quiet(start + i)) {
                            seen.push_back(name);
                            said += said.empty() ? "" : ", ";
                            const size_t from = said.size();
                            said += std::string(name) + " = ";
                            said_vals.emplace_back(said.size(), said.size() + v->second.size());
                            said += v->second;
                            if (changed.contains(name)) said_lit.emplace_back(from, said.size());
                        }
                        i = e;
                    }
                    for (const std::string_view n : seen) named.emplace(n);
                    if (!said.empty()) lines.emplace_back(line, std::move(said)), lit.push_back(std::move(said_lit)), vals.push_back(std::move(said_vals));
                }
                std::ranges::reverse(lines);
                std::ranges::reverse(lit);
                std::ranges::reverse(vals);
                if (vi == 0) {
                    u.inline_lit.clear();
                    for (size_t k = 0; k < lines.size(); ++k)
                        for (const auto& [a, b] : lit[k]) u.inline_lit += (u.inline_lit.empty() ? "" : ", ") + lines[k].second.substr(a, b - a);
                }
            }
            Font& font = *host_.looks().font;
            const bool faulted = u.fault && f.ip && f.ip == u.fault->pc;  // (the frame that faulted, a board's)
            auto note = [&](u64 line, const std::string& stop, const std::string& said, const std::vector<std::pair<size_t, size_t>>& accent, const std::vector<std::pair<size_t, size_t>>& values_at) {
                TextBox box;
                const std::string gap = stop.empty() || said.empty() ? "" : "   ";
                box.resize(std::min<u32>(width_of(stop) + width_of(gap) + width_of(said), 120), 1);
                const u32 col = put(box, font, 0, 0, stop, u.exception.empty() && !faulted ? ink::kAccent : ink::kError);  // (upright: the font's italic may be a script)
                // (The names quiet; each value in its kind's colour, those
                // changed since the stop before bold in the accent.)
                u32 at = col + width_of(gap);
                size_t from = 0;
                const TabLooks lk = host_.looks();
                for (const auto& [a, b] : values_at) {
                    if (a < from || b > said.size()) continue;
                    const bool lit_up = std::ranges::any_of(accent, [&](const auto& r) { return r.first <= a && b <= r.second; });
                    at = put(box, font, 0, at, said.substr(from, a - from), ink::kMuted);
                    at = put(box, font, 0, at, said.substr(a, b - a), lit_up ? ink::kAccentStrong : editor_value_ink(lk, said.substr(a, b - a)));
                    from = b;
                }
                put(box, font, 0, at, said.substr(from), ink::kMuted);
                c.cells.push_back(std::move(box.cells));
                c.texts.push_back(std::to_string(line + 1) + ": " + stop + gap + said);
                const u64 start = buf.line_start(line);
                c.notes.push_back({line, d->col_between(start, d->line_end(line)) + 3, nullptr, static_cast<u32>(c.cells.back().size())});
            };
            // (At an exception, what it is, as the debugger says; at a board's
            // fault, on the line that faulted, the fault: the Debug tab has the rest.)
            const std::string stop = faulted ? "\xE2\x97\x80 " + u.fault->title
                                     : !u.exception.empty() ? "\xE2\x97\x80 exception: " + u.exception : "\xE2\x97\x80 stopped" + (u.reason.empty() ? std::string() : ": " + u.reason);
            bool stopped_said = false;
            for (size_t k = 0; k < lines.size(); ++k) {
                const auto& [line, said] = lines[k];
                note(line, line == l ? stop : std::string(), said, lit[k], vals[k]);
                stopped_said |= line == l;
            }
            if (!stopped_said && l >= g.top_line && l < g.bottom()) note(l, stop, {}, {}, {});
            for (size_t k = 0; k < c.notes.size(); ++k) c.notes[k].cells = c.cells[k].data();  // (once they have stopped moving)
        }
        if (c.notes.empty()) continue;
        // Each where nothing else is said (a problem's message comes first).
        std::vector<GridNote>& notes = u.notes_all[vi];
        notes.assign(g.notes.begin(), g.notes.end());
        for (const GridNote& n : c.notes)
            if (std::ranges::none_of(g.notes, [&](const GridNote& o) { return o.line == n.line; })) notes.push_back(n);
        g.notes = notes;
    }
}

// ---------------------------------------------------------------- exceptions

// The exceptions it stops at (and on what condition), to a session under
// way: every session's, each of those its own debugger has.
void Debugger::debug_send_exceptions() {
    State& u = *s_;
    debug_each_other([&] { debug_send_exceptions(); });
    if (!u.dap || u.state == State::kStarting) return;  // (sent when the debugger is ready for them)
    std::string filters, options;
    std::vector<std::string> labels, option_labels;  // (the breakpoints it answers with are in this order: the filters', then the options')
    for (const State::Filter& f : u.filters) {
        const State::Choice c = u.choice(f);
        if (!c.on) continue;
        if (!c.cond.empty() && f.condition && u.can.exception_options) {
            options += std::string(options.empty() ? "" : ",") + "{\"filterId\":" + json::quoted(f.id) + ",\"condition\":" + json::quoted(c.cond) + "}";
            option_labels.push_back(f.label);
        } else {
            filters += std::string(filters.empty() ? "" : ",") + json::quoted(f.id);
            labels.push_back(f.label);
        }
    }
    labels.insert(labels.end(), option_labels.begin(), option_labels.end());
    u.dap->request("setExceptionBreakpoints", "{\"filters\":[" + filters + "]" + (u.can.exception_options ? ",\"filterOptions\":[" + options + "]" : std::string()) + "}",
                   [this, labels = std::move(labels)](const Dap::Message& r) {
                       State& v = *s_;
                       v.catches.clear();
                       size_t i = 0;
                       for (const json::Value b : r.body()["breakpoints"]) {
                           if (i < labels.size() && b["id"].exists()) v.catches[b["id"].integer()] = labels[i];
                           ++i;
                       }
                   });
}

// What the debugger says of the exception it stopped at, where it can say:
// what it is, in a line; then its message, its stack trace and the
// exceptions inside it (debugpy's), a line each.
// gdb's stop at a signal says only "signal": which one, and for a fault
// where, from $_siginfo ("signal: SIGSEGV (address not mapped, 0x30)").
void Debugger::debug_signal_info(i64 thread) {
    State& u = *s_;
    if (!u.dap) return;
    ++u.asking;
    u.dap->request("evaluate", "{\"expression\":\"$_siginfo.si_signo\",\"context\":\"watch\"}", [this, thread](const Dap::Message& m) {
        State& v = *s_;
        if (v.asking) --v.asking;
        if (!m.success || v.state != State::kStopped || v.stopped_thread != thread) return;
        const int signo = static_cast<int>(address_of(m.body()["result"].str()));
        static constexpr struct {
            int n;
            const char* name;
        } kNames[] = {{1, "SIGHUP"}, {2, "SIGINT"}, {3, "SIGQUIT"}, {4, "SIGILL"}, {5, "SIGTRAP"}, {6, "SIGABRT"}, {7, "SIGBUS"}, {8, "SIGFPE"}, {9, "SIGKILL"},
                      {10, "SIGUSR1"}, {11, "SIGSEGV"}, {12, "SIGUSR2"}, {13, "SIGPIPE"}, {14, "SIGALRM"}, {15, "SIGTERM"}, {31, "SIGSYS"}};
        std::string name;
        for (const auto& k : kNames)
            if (k.n == signo) name = k.name;
        if (name.empty()) return;
        v.reason = "signal: " + name;
        ++gen_;
        host_.redraw();
        if (signo != 11 && signo != 7 && signo != 4 && signo != 8) return;
        ++v.asking;
        v.dap->request("evaluate", "{\"expression\":\"(unsigned long) $_siginfo._sifields._sigfault.si_addr\",\"context\":\"watch\"}",
                       [this, thread, name, signo](const Dap::Message& a) {
                           State& w = *s_;
                           if (w.asking) --w.asking;
                           if (!a.success || w.state != State::kStopped || w.stopped_thread != thread) return;
                           const u64 addr = address_of(a.body()["result"].str());
                           ++w.asking;
                           w.dap->request("evaluate", "{\"expression\":\"$_siginfo.si_code\",\"context\":\"watch\"}", [this, thread, name, signo, addr](const Dap::Message& c) {
                               State& x = *s_;
                               if (x.asking) --x.asking;
                               if (x.state != State::kStopped || x.stopped_thread != thread) return;
                               const int code = c.success ? static_cast<int>(address_of(c.body()["result"].str())) : 0;
                               const char* why = signo == 11 && code == 1 ? "address not mapped, " : signo == 11 && code == 2 ? "no permission, " : signo == 7 && code == 1 ? "misaligned, " : "";
                               x.reason = "signal: " + name + " (" + why + "fault address " + hex_u64(addr) + ")";
                               ++gen_;
                               host_.redraw();
                           });
                       });
    });
}

void Debugger::debug_exception_info(i64 thread) {
    State& u = *s_;
    if (!u.dap || !u.can.exception_info) return;
    ++u.asking;
    u.dap->request("exceptionInfo", "{\"threadId\":" + std::to_string(thread) + "}", [this, thread](const Dap::Message& m) {
        State& v = *s_;
        if (v.asking) --v.asking;
        if (!m.success || v.state != State::kStopped || v.stopped_thread != thread) return;
        const json::Value b = m.body();
        const std::string id(b["exceptionId"].str()), what(b["description"].str());
        // (lldb-dap's id is its filter's, or "signal", its description "signal SIGABRT"; at a
        // filter's stop, that filter's label says what it is, "C++ Throw", where lldb 23's
        // description is only the number of its breakpoint for it, "breakpoint 1.1". debugpy's
        // id is the exception's type, its description the message.)
        const auto filter = std::ranges::find_if(v.filters, [&](const State::Filter& f) { return f.id == id; });
        if (filter != v.filters.end() && !filter->label.empty()) v.exception = filter->label;
        else v.exception = what.empty() ? id : id.empty() || filter != v.filters.end() || what.find(id) != std::string::npos ? what : id + ": " + what;
        for (char& c : v.exception)
            if (c == '\n' || c == '\r' || c == '\t') c = ' ';
        v.exception_lines.clear();
        auto lines = [&](std::string_view text, const std::string& lead) {
            for (size_t at = 0; at < text.size();) {
                const size_t nl = std::min(text.find('\n', at), text.size());
                std::string l(text.substr(at, nl - at));
                at = nl + 1;
                while (!l.empty() && (l.back() == ' ' || l.back() == '\r')) l.pop_back();
                for (char& c : l)
                    if (c == '\t') c = ' ';
                if (!l.empty()) v.exception_lines.push_back(lead + l);
            }
        };
        auto details = [&](auto&& self, const json::Value d, int depth) -> void {
            if (!d.is_object() || depth > 4) return;
            const std::string_view message = d["message"].str(), type = d["typeName"].str();
            if (depth > 0) lines("caused by " + std::string(type) + (type.empty() || message.empty() ? "" : ": ") + std::string(message), {});
            else if (!message.empty() && message != what) lines(message, {});
            lines(d["stackTrace"].str(), {});
            for (const json::Value inner : d["innerException"]) self(self, inner, depth + 1);
        };
        details(details, b["details"], 0);
        ++gen_;
        host_.redraw();
    });
}

// ---------------------------------------------------------------- the debug console

namespace {

constexpr std::string_view kPrompt = "\xE2\x80\xBA ";  // (before what is typed: a ›)

}  // namespace

bool Debugger::debug_console_doc(u64 doc) const { return s_->con_doc && doc == s_->con_doc; }

// The console's text made again from its lines (the oldest let go of past
// kConLines): each a line, a value with members marked as the Variables
// view marks one, then the line typed on. The cursor stays where it was,
// unless it was on that line or `to_input`: there, where what is typed is.
void Debugger::debug_console_fill(bool to_input) {
    State& u = *s_;
    u.con_changed = false;
    if (u.con.size() > State::kConLines) u.con.erase(u.con.begin(), u.con.end() - State::kConLines);
    Editor* d = u.con_doc ? host_.editor_of(u.con_doc) : nullptr;
    if (!d) return;
    const bool on_line = d->buf.line_of(d->cursor()) + 1 >= d->buf.line_count();
    Runs out;
    for (const State::Said& s : u.con) {
        if (s.depth) out.add(std::string(2 * s.depth, ' '), 0);
        if (s.ref > 0) out.add(s.open ? "\xE2\x96\xBE " : "\xE2\x96\xB8 ", 4);  // (a small triangle, down or right)
        out.add(s.text, s.style);
        out.add("\n", 0);
    }
    const size_t partial = u.con_partial.empty() ? 0 : 1;
    if (partial) out.add(u.con_partial + "\n", 0);
    out.add(kPrompt, 3);
    out.add(u.con_input, 0);
    host_.tab_fill(u.con_doc, std::move(out.text), std::move(out.off), std::move(out.style), to_input || on_line ? static_cast<i64>(u.con.size() + partial) : -1, kPrompt.size() + u.con_at, true);
}

// The line typed on, again (what is typed, and the cursor in it), alone.
void Debugger::debug_console_line() {
    State& u = *s_;
    Editor* ed = u.con_doc ? host_.editor_of(u.con_doc) : nullptr;
    if (!ed) return;
    const u64 start = ed->buf.line_start(ed->buf.line_count() - 1) + kPrompt.size();
    if (start > ed->buf.size() || ed->buf.line_count() != u.con.size() + 1 + (u.con_partial.empty() ? 0 : 1)) return debug_console_fill(true);
    host_.console_line(u.con_doc, start, u.con_input, u.con_at);
}

// Enter: the line to the debugger as its own command line takes it (an
// evaluate in the "repl" context: lldb-dap takes an expression or one of
// its commands, gdb its commands, debugpy Python), in the frame shown; its
// answer under it, a value with members opened a level.
void Debugger::debug_console_send() {
    State& u = *s_;
    const std::string line = u.con_input;
    u.con_input.clear();
    u.con_at = 0;
    u.con_draft.clear();
    if (trimmed(line).empty()) return debug_console_fill(true);
    if (u.con_history.empty() || u.con_history.back() != line) u.con_history.push_back(line);
    if (u.con_history.size() > State::kConHistory) u.con_history.erase(u.con_history.begin());
    u.con_hist = u.con_history.size();
    u.say(std::string(kPrompt) + line, 3);
    if (!u.dap || u.state == State::kIdle || u.state == State::kStarting) {
        u.say("No program is being debugged", 4);
        return debug_console_fill(true);
    }
    // A gdb server's own command (OpenOCD's, a probe's: "monitor reset
    // halt") goes to it as it is: gdb takes "monitor" as typed; lldb-dap as
    // its command for it, after the prefix that makes a line a command.
    std::string expr = line;
    // (A board's flash written from the console, gdb's load or the
    // server's flash commands: what "Flash the board" flashed last is no
    // longer known to be there.)
    if (const std::string t = trimmed(line); u.board && (t == "load" || t.starts_with("load ") || ((t.starts_with("monitor ") || t.starts_with("mon ")) &&
                                                         (t.find(" flash") != std::string::npos || t.find(" program") != std::string::npos || t.find(" erase") != std::string::npos ||
                                                          t.find(" unlock") != std::string::npos))))
        host_.flash_forget();
    if (const std::string t = trimmed(line); !u.gdb && u.compiled() && (t == "monitor" || t.starts_with("monitor "))) expr = "`process plugin packet monitor" + t.substr(7);
    const std::string frame = u.state == State::kStopped && u.frame < u.frames.size() ? ",\"frameId\":" + std::to_string(u.frames[u.frame].id) : std::string();
    ++u.asking;
    u.dap->request("evaluate", "{\"expression\":" + json::quoted(expr) + frame + ",\"context\":\"repl\"}", [this](const Dap::Message& m) {
        State& v = *s_;
        if (v.asking) --v.asking;
        if (!m.success) {
            v.say(why_not(m.message), 2);
            return;
        }
        const std::string_view result = m.body()["result"].str();
        const i64 ref = m.body()["variablesReference"].integer();
        u64 last = 0;
        for (size_t at = 0; at < result.size();) {
            const size_t nl = std::min(result.find('\n', at), result.size());
            std::string l(result.substr(at, nl - at));
            at = nl + 1;
            if (!l.empty() && l.back() == '\r') l.pop_back();
            last = v.say(std::move(l), 0).id;
        }
        if (ref > 0) {  // (on its last line)
            if (!last) last = v.say({}, 0).id;
            v.con.back().ref = ref;
            debug_console_value(last);
        }
    });
    debug_console_fill(true);
}

// A value's members, a level under it (as the Variables view opens it), or
// shut again.
void Debugger::debug_console_value(u64 id) {
    State& u = *s_;
    const auto it = std::ranges::find_if(u.con, [&](const State::Said& s) { return s.id == id; });
    if (it == u.con.end() || it->ref <= 0) return;
    if (it->open) {
        it->open = false;
        auto end = it + 1;
        while (end != u.con.end() && end->depth > it->depth) ++end;
        u.con.erase(it + 1, end);
        return debug_console_fill(false);
    }
    if (!u.dap) return;
    it->open = true;
    const u32 depth = it->depth + 1;
    ++u.asking;
    u.dap->request("variables", "{\"variablesReference\":" + std::to_string(it->ref) + "}", [this, id, depth](const Dap::Message& m) {
        State& v = *s_;
        if (v.asking) --v.asking;
        const auto at = std::ranges::find_if(v.con, [&](const State::Said& s) { return s.id == id; });
        if (at == v.con.end() || !at->open) return;
        std::vector<State::Said> kids;
        if (!m.success) kids.push_back({why_not(m.message), 4, depth, 0, false, ++v.con_ids});  // (gone: the program has gone on since)
        for (const json::Value x : m.success ? m.body()["variables"] : json::Value()) {
            std::string value(x["value"].str());
            if (const std::string_view type = x["type"].str(); !type.empty() && value.size() < 40) value += "  (" + std::string(type) + ")";
            std::string text = std::string(x["name"].str()) + " = " + value;
            for (char& c : text)
                if (c == '\n' || c == '\r' || c == '\t') c = ' ';  // (a line each)
            kids.push_back({std::move(text), 0, depth, x["variablesReference"].integer(), false, ++v.con_ids});
        }
        v.con.insert(at + 1, kids.begin(), kids.end());
        v.con_changed = true;
    });
    debug_console_fill(false);
}

// Tab: what is typed (up to the cursor) completed as the debugger would,
// its commands too: one answer goes in, several that share more than is
// typed that much, else a list of them, the one chosen going in.
void Debugger::debug_console_complete() {
    State& u = *s_;
    if (!u.dap || u.state == State::kIdle || u.state == State::kStarting) return;
    const std::string typed = u.con_input.substr(0, u.con_at), rest = u.con_input.substr(u.con_at);
    const std::string frame = u.state == State::kStopped && u.frame < u.frames.size() ? ",\"frameId\":" + std::to_string(u.frames[u.frame].id) : std::string();
    u.dap->request("completions", "{\"text\":" + json::quoted(typed) + ",\"column\":" + std::to_string(typed.size() + 1) + frame + "}", [this, typed, rest](const Dap::Message& m) {
        State& v = *s_;
        if (!m.success || v.con_input != typed + rest || v.con_at != typed.size()) return;  // (typed on meanwhile)
        const std::vector<std::string> all = completions_of(typed, m.body()["targets"], true);
        auto take = [this, rest](const std::string& s) {
            State& w = *s_;
            w.con_input = s + rest;
            w.con_at = s.size();
            debug_console_line();
        };
        if (all.empty()) return;
        if (all.size() == 1) return take(all[0]);
        if (const std::string common = completions_share(all); common.size() > typed.size()) return take(common);
        host_.choose_item("Complete", all, [all, take](int i) {
            if (i >= 0 && static_cast<size_t>(i) < all.size()) take(all[static_cast<size_t>(i)]);
        });
    });
}

// Keys in the console: on the line typed on, they edit it (Up and Down go
// through the lines typed before, Tab completes, Enter sends it); Enter on
// a value with members opens it or shuts it. The editor's shortcuts (Cmd+F
// finds in the lines), the function keys (the debugger's) and Esc stay the
// editor's; with Vim's keys, Esc leaves the line, and Vim's keys move over
// the lines until i or a (or Enter) comes back to it.
bool Debugger::debug_console_key(const SDL_KeyboardEvent& k) {
    const Front front = host_.front();
    if (!debug_console_doc(front.doc)) return false;
    State& u = *s_;
    const Editor& ed = *front.ed;
    const bool primary = k.mod & kPrimaryMod, ctrl = k.mod & SDL_KMOD_CTRL, alt = k.mod & SDL_KMOD_ALT, shift = k.mod & SDL_KMOD_SHIFT;
    if ((k.key >= SDLK_F1 && k.key <= SDLK_F12) || (k.key >= SDLK_F13 && k.key <= SDLK_F24)) return false;
    if (k.key == SDLK_ESCAPE) {
        if (host_.modal()) u.con_typing = false;
        return false;
    }
    const u64 line = ed.buf.line_of(ed.cursor());
    const bool on_line = line + 1 >= ed.buf.line_count() && !ed.has_selection();
    if (primary && !alt && !shift && k.key == SDLK_V) {  // pasted where the cursor is on the line (a line of it: its line ends as spaces)
        std::string text = host_.clip_get();
        for (char& c : text)
            if (c == '\n' || c == '\r' || c == '\t') c = ' ';
        u.con_typing = true;
        u.con_input.insert(u.con_at, text);
        u.con_at += text.size();
        debug_console_line();
        return true;
    }
    if (primary || ctrl) return false;
    const bool enter = k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER;
    if (enter && !on_line && line < u.con.size() && u.con[line].ref > 0) {
        debug_console_value(u.con[line].id);
        return true;
    }
    if (host_.modal() && !u.con_typing) {
        if (!enter) return false;
        u.con_typing = true;
        debug_console_line();
        return true;
    }
    auto back = [&](size_t at) {  // (the start of the character before)
        while (at > 0 && (static_cast<u8>(u.con_input[--at]) & 0xC0) == 0x80) {
        }
        return at;
    };
    auto on = [&](size_t at) {  // (the start of the character after)
        if (at < u.con_input.size()) ++at;
        while (at < u.con_input.size() && (static_cast<u8>(u.con_input[at]) & 0xC0) == 0x80) ++at;
        return at;
    };
    auto word = [&](size_t at) {  // (the start of the word before)
        while (at > 0 && u.con_input[at - 1] == ' ') --at;
        while (at > 0 && u.con_input[at - 1] != ' ') --at;
        return at;
    };
    switch (k.key) {
        case SDLK_RETURN:
        case SDLK_KP_ENTER: debug_console_send(); return true;
        case SDLK_UP:
        case SDLK_DOWN:
            if (shift || !on_line) return false;  // (over the lines above)
            if (k.key == SDLK_UP && u.con_hist > 0) {
                if (u.con_hist >= u.con_history.size()) u.con_draft = u.con_input;
                u.con_input = u.con_history[--u.con_hist];
            } else if (k.key == SDLK_DOWN && u.con_hist < u.con_history.size()) {
                u.con_input = ++u.con_hist < u.con_history.size() ? u.con_history[u.con_hist] : u.con_draft;
            }
            u.con_at = u.con_input.size();
            break;
        case SDLK_LEFT:
        case SDLK_RIGHT:
        case SDLK_HOME:
        case SDLK_END:
            if (shift || !on_line) return false;
            u.con_at = k.key == SDLK_HOME ? 0 : k.key == SDLK_END ? u.con_input.size() : k.key == SDLK_LEFT ? (alt ? word(u.con_at) : back(u.con_at)) : on(u.con_at);
            break;
        case SDLK_BACKSPACE: {
            const size_t from = alt ? word(u.con_at) : back(u.con_at);
            u.con_input.erase(from, u.con_at - from);
            u.con_at = from;
            break;
        }
        case SDLK_DELETE: u.con_input.erase(u.con_at, on(u.con_at) - u.con_at); break;
        case SDLK_TAB: debug_console_complete(); return true;
        case SDLK_PAGEUP:
        case SDLK_PAGEDOWN: return false;
        default: return !alt || kPrimaryMod == SDL_KMOD_GUI;  // (keys that type: their text comes as text; Alt+key elsewhere is the editor's)
    }
    debug_console_line();
    return true;
}

// Text typed in the console goes on the line typed on, where its cursor is
// (wherever the editor's cursor was in the lines above). With Vim's keys,
// off the line, i, a, A or I in Normal mode come back to it; the rest is Vim's.
bool Debugger::debug_console_text(const char* text) {
    const Front front = host_.front();
    if (!debug_console_doc(front.doc)) return false;
    State& u = *s_;
    const std::string_view t = text;
    if (host_.modal() && !u.con_typing) {
        if (!(t == "i" || t == "a" || t == "A" || t == "I") || !host_.vim_normal_idle()) return false;
        u.con_typing = true;
        if (t == "I") u.con_at = 0;
        if (t == "A") u.con_at = u.con_input.size();
        debug_console_line();
        return true;
    }
    std::string s(t);
    for (char& c : s)
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    u.con_input.insert(u.con_at, s);
    u.con_at += s.size();
    debug_console_line();
    return true;
}

// ---------------------------------------------------------------- for the tests

void Debugger::debug_set(const std::string& what, const std::string& value) {
    State& u = *s_;
    if (what == "program") u.program = value.starts_with("-m ") ? value : full_path(value), u.from.clear();  // (-m pkg.mod: a Python module)
    else if (what == "args") u.args = value;
    else if (what == "cwd") u.cwd = full_path(value);
    else if (what == "adapter") u.conf.adapter = value;  // (and a run configuration's debug: adapter, request, console, arguments, after, a command each time)
    else if (what == "request") u.conf.request = value;
    else if (what == "console") u.conf.console = value;
    else if (what == "arguments") u.conf.arguments = value;
    else if (what == "after") u.conf.after.push_back(value);
    ++gen_;
}

bool Debugger::debug_board_ending() const {
    return std::ranges::any_of(s_->board_gone, [](const std::shared_ptr<const std::atomic<bool>>& g) { return !g->load(); });
}

void Debugger::debug_board_free(std::function<void()> then) {
    State& u = *s_;
    if (!debug_board_ending()) return then();
    u.after_gone.push_back(std::move(then));
    u.gone_by = now_ns() + 6'000'000'000ull;  // (debug_end's grace and the server's end, with room)
    ++gen_;
    host_.redraw();
}

void Debugger::debug_board_freed() {
    State& u = *s_;
    if (u.after_gone.empty() || (debug_board_ending() && now_ns() < u.gone_by)) return;
    u.board_gone.clear();
    for (std::function<void()>& f : std::exchange(u.after_gone, {})) f();
}

std::string Debugger::debug_dump() {
    State& u = *s_;
    static const char* const kState[] = {"idle", "starting", "running", "stopped"};
    std::string out = std::string(kState[u.state]);
    if (!u.others.empty()) {  // (the others first: "sessions: name state, ...", the one shown starred)
        std::string all = "sessions: *" + u.name + " " + kState[u.state];
        for (const DebugSession& o : u.others) all += ", " + o.name + " " + kState[o.state];
        out = all + "; " + out;
    }
    if (!u.reason.empty() && u.state == State::kStopped) out += " (" + u.reason + ")";
    if (!u.error.empty()) out += " error: " + u.error;
    if (!u.exception.empty()) {  // (and its details, a line each)
        out += "; exception: " + u.exception;
        for (const std::string& l : u.exception_lines) out += " | " + l;
    }
    if (u.threads.size() > 1) {
        u32 at = 0;
        for (u32 i = 0; i < u.threads.size(); ++i)
            if (u.threads[i].id == u.thread) at = i;
        out += "; threads: " + std::to_string(u.threads.size()) + ", #" + std::to_string(at + 1) + " shown";
        const size_t waves = u.threads.size() - u.cpu_threads();
        if (waves) out += " (" + std::to_string(waves) + " GPU " + std::string(u.words().waves) + "; shown: " + u.threads[at].name + ")";
    }
    if (!u.frames.empty()) {
        out += "; stack:";
        for (size_t i = 0; i < u.frames.size() && i < 2; ++i) out += " " + u.frames[i].name + (u.frames[i].path.empty() ? "" : "@" + std::to_string(u.frames[i].line));
    }
    if (!u.vars.empty()) {
        out += "; vars:";
        for (const State::Var& v : u.vars)
            if (v.depth > 0) out += " " + v.name + "=" + v.value.substr(0, v.value.find("  ("));
    }
    if (!u.watches.empty()) {
        out += "; watch:";
        for (size_t i = 0; i < u.watches.size(); ++i)
        {
            out += (i ? " | " : " ") + u.watches[i].expr + (u.watches[i].value.empty() ? "" : u.watches[i].failed ? " (" + u.watches[i].value + ")" : " = " + u.watches[i].value);
            if (!u.watches[i].kids.empty()) {  // (its members, opened: "[a=1 b=2]")
                out += " [";
                for (size_t k = 0; k < u.watches[i].kids.size(); ++k) out += (k ? " " : "") + u.watches[i].kids[k].name + "=" + u.watches[i].kids[k].value.substr(0, u.watches[i].kids[k].value.find("  ("));
                out += "]";
            }
        }
    }
    if (!u.output.empty()) {  // (its last four lines)
        out += "; output:";
        for (size_t i = u.output.size() > 4 ? u.output.size() - 4 : 0; i < u.output.size(); ++i) out += " " + u.output[i] + (i + 1 < u.output.size() ? " |" : "");
    }
    return out;
}

// The breakpoints: each file's name and line, with what it waits for.
std::string Debugger::debug_inline_dump() {
    const State::Inline& c = s_->inline_[0];
    std::string out;
    for (const std::string& t : c.texts) out += (out.empty() ? "" : " | ") + t;
    return out.empty() ? "none" : out;
}

// What has changed since the stop before: the variables' names (a member's
// path, "p.x"), the watches' expressions, and in the code the values lit.
std::string Debugger::debug_changed_dump() {
    State& u = *s_;
    std::string vars, watches;
    std::vector<std::string> path;
    for (const State::Var& v : u.vars) {
        path.resize(v.depth);
        path.push_back(v.name);
        if (!v.changed) continue;
        std::string p;
        for (size_t i = 1; i < path.size(); ++i) p += (i > 1 ? "." : "") + path[i];
        vars += (vars.empty() ? "" : " ") + p;
    }
    for (const State::Watch& w : u.watches)
        if (w.changed) watches += (watches.empty() ? "" : " | ") + w.expr;
    return "changed: " + (vars.empty() ? std::string("none") : vars) + (watches.empty() ? std::string() : "; watch: " + watches) + "; in the code: " + (u.inline_lit.empty() ? std::string("none") : u.inline_lit);
}

std::string Debugger::debug_breaks_dump() {
    State& u = *s_;
    std::string out;
    for (const auto& [path, lines] : u.breaks)
        for (const auto& [l, b] : lines) {
            out += (out.empty() ? "" : "; ") + base_name(path) + ":" + std::to_string(l + 1);
            if (b.off) out += " off";
            if (b.said == State::Break::kUnverified) out += " unverified" + (b.why.empty() ? std::string() : " (" + b.why + ")");
            if (b.moved_from) out += " moved from " + std::to_string(b.moved_from);
            if (!b.cond.empty()) out += " if " + b.cond;
            if (!b.hits.empty()) out += " hit " + b.hits;
            if (!b.log.empty()) out += " log " + b.log;
        }
    for (const std::string& f : u.functions) out += (out.empty() ? "" : "; ") + f + "()";
    for (const State::Data& d : u.data) out += (out.empty() ? "" : "; ") + std::string(d.access == "read" ? "reads of " : d.access == "readWrite" ? "reads and writes of " : "writes to ") + d.name;
    for (const u64 a : u.ibreaks) out += (out.empty() ? "" : "; ") + std::string("at ") + hex_u64(a);
    // (The exceptions it stops at, of those the debugger has: by their names.)
    for (const State::Filter& f : u.filters)
        if (const State::Choice c = u.choice(f); c.on) out += (out.empty() ? "" : "; ") + std::string("exception ") + f.id + (c.cond.empty() ? "" : " if " + c.cond);
    return out.empty() ? "no breakpoints" : out;
}

// The Debug tab's rows as last drawn, from the heading `from`, `n` of them
// (those with something in them): each its mark, text and what is after it.
namespace {
// A row's words as one line (a value's: "name = value  (type)", as it was written before its columns).
template <class Row>
std::string row_words(const Row& r) {
    if (!r.words.empty()) return r.words;
    if (!r.is_value) return r.text;
    return r.text + " = " + r.value + (r.type.empty() ? std::string() : "  (" + r.type + ")");
}
}  // namespace

std::string Debugger::debug_rows_text() const {
    const State& u = *s_;
    std::string out;
    for (const State::Row& r : u.rows) {
        const std::string text = r.act == State::kThread && r.text.empty() && r.index < u.threads.size() ? u.threads[r.index].name : row_words(r);
        const bool heading = r.ink.ink == ink::kHeading.ink && r.ink.style == ink::kHeading.style;
        if (heading && !out.empty()) out += '\n';
        out += std::string(heading ? "" : "  ") + (r.mark.empty() || r.mark == " " ? std::string() : r.mark + " ") + text + (r.after.empty() ? "" : "  " + r.after) + "\n";
    }
    return out;
}

std::string Debugger::debug_rows_dump(const std::string& from, u32 n) {
    const State& u = *s_;
    std::string out;
    bool on = false;
    for (const State::Row& r : u.rows) {
        on |= r.ink.ink == ink::kHeading.ink && r.ink.style == ink::kHeading.style && r.text == from;
        if (!on || (r.text.empty() && r.act != State::kThread)) continue;
        if (n-- == 0) break;
        const std::string text = r.act == State::kThread && r.text.empty() && r.index < u.threads.size() ? u.threads[r.index].name : row_words(r);
        out += (out.empty() ? "" : " | ") + (r.mark.empty() || r.mark == " " ? std::string() : r.mark + " ") + text + (r.after.empty() ? "" : " " + r.after);
    }
    return out.empty() ? "no " + from : out;
}

// What Enter does on the Nth row (from 1; or, named, the variable's) of a section of the Debug tab as
// it was last drawn: threads, stack, watch, add (the row that adds an
// expression), or breaks; watchopen, a watch's members opened (as Right
// does). The row is chosen first, as the keys would.
bool Debugger::debug_pick(const std::string& section, u32 n, const std::string& name) {
    State& u = *s_;
    const State::Act act = section == "threads" ? State::kThread : section == "stack" ? State::kFrame : section == "more" ? State::kMoreFrames : section == "watch" || section == "watchopen" ? State::kWatch
                             : section == "add"   ? State::kWatchAdd : section == "breaks" ? State::kBreak : section == "vars" ? State::kVar : section == "sessions" ? State::kSession : section == "waves" ? State::kWaves
                             : section == "exceptions" ? State::kException : section == "board" ? State::kBoard : section == "fault" ? State::kFault
                             : section == "origins" ? State::kOrigin : section == "operands" ? State::kOperand : section == "hits" ? State::kHit : State::kNone;
    u32 seen = 0;
    for (u32 i = 0; i < u.rows.size(); ++i)
        if (act != State::kNone && u.rows[i].act == act && (name.empty() ? ++seen == std::max(1u, n) : (u.rows[i].text == name || u.rows[i].text.starts_with(name + " ")))) {
            u.sel = i;
            if (section == "watchopen") debug_watch_open(u.rows[i].index, -1);  // (as Right does)
            else debug_do(i);
            return true;
        }
    return false;
}

u64 Debugger::debug_console_tab() const { return s_->con_doc; }

void Debugger::debug_console_made(u64 doc, u64 back) {
    if (doc) s_->con_doc = doc;
    if (back) s_->con_back = back;
}

void Debugger::debug_console_typing() { s_->con_typing = true; }

u64 Debugger::debug_disasm_doc() const { return s_->disasm_doc; }

u64 Debugger::debug_console_back() const { return s_->con_back; }

bool Debugger::debug_board_waiting() const { return s_->board_waiting; }
bool Debugger::debug_board_readying() const { return s_->readying; }

bool Debugger::debug_settled(const std::string& state) const {
    const State& u = *s_;
    const bool frames = !u.frames.empty() && !u.vars.empty() && u.asking == 0 && !u.fault_busy;  // (the stack, the first scope's variables, a board's fault looked for)
    return state == "answers" ? debug_answered() : state == "stopped" ? u.state == State::kStopped && frames && u.chain_back.empty() : u.state == State::kIdle && !debug_board_ending();
}

bool Debugger::debug_answered() const {
    // (Every session's: Python and native together are two.)
    return (!s_->dap || s_->dap->answered()) && std::ranges::all_of(s_->others, [](const DebugSession& o) { return !o.dap || o.dap->answered(); });
}

// ---------------------------------------------------------------- peripherals (SVD)

// The board's SVD, read the first time it is wanted (null, with why said,
// if it cannot be): board.svd; else the SVD of the chip's pack, fetched
// before by "Find the pack for this chip…" into the cache; with the
// Cortex-M core's own peripherals added (corereg.hpp), so that a
// Cortex-M board with none still has its Core group.
const Svd* Debugger::debug_svd() {
    State& u = *s_;
    // (One read before a stop told the core, and which does not name it: read again once it is known, for the core's own peripherals.)
    if (u.svd && !(u.svd_arch == FaultFacts::kUnknown && u.board_arch != FaultFacts::kUnknown && u.svd->cpu.empty())) return u.svd.get();
    u.svd_arch = u.board_arch;
    if (!u.board) return u.svd_why = "No board is being debugged", nullptr;
    std::string path = u.svd_path;
    if (path.empty() && !u.board_chip.empty()) path = debug_pack_svd(u.board_chip);
    auto svd = std::make_shared<Svd>();
    if (!path.empty()) {
        std::string text, why;
        if (!fs_read_whole(path, &text, &why, 128u << 20, std::stop_token())) return u.svd_why = path + ": " + why, nullptr;
        if (!svd_read(text, svd.get(), &why)) return u.svd_why = path + ": " + why, nullptr;
        if (!u.svd_no_read.empty()) svd_mark_reads_change(svd.get(), u.svd_no_read);  // (the board's own: run.json's svd.no_read)
    }
    // (The core's peripherals where it is a Cortex-M: as the SVD's <cpu> says, else as its registers did at a stop.)
    const bool cm = !svd->cpu.empty() ? svd->cpu.starts_with("CM") || svd->cpu.starts_with("cm") || svd->cpu.starts_with("ARMV8M") || svd->cpu.starts_with("SC")
                                      : u.board_arch == FaultFacts::kCortexM;
    if (cm) core_peripherals(svd.get());
    if (path.empty()) {
        if (!cm)
            return u.svd_why = std::string("The board names no SVD file (board.svd in its run configuration") + (u.board_chip.empty() ? "" : "; \"Find the pack for this chip\xE2\x80\xA6\" fetches " + u.board_chip + "'s") + ")", nullptr;
        svd->device = "Cortex-M core (no SVD: board.svd names the chip's)";
    }
    u.svd = std::move(svd);
    return u.svd.get();
}

// The SVD of a chip's pack in the cache (packs fetched before, each folder's
// .pdsc read for the chip's device), "" for none.
std::string Debugger::debug_pack_svd(const std::string& chip) {
    const std::string dir = cache_dir() + "/docs/packs";
    for (const FsEntry& e : fs_list(dir)) {
        if (!e.dir) continue;
        const std::string pdsc = dir + "/" + e.name + "/" + e.name + ".pdsc";
        std::string xml;
        std::vector<PackDevice> devices;
        std::string why;
        if (!fs_read(pdsc, &xml, 256u << 20) || !pack_pdsc_read(xml, &devices, &why)) continue;
        const PackDevice* d = pack_device(devices, chip);
        if (!d || d->svd.empty()) continue;
        const std::string svd = dir + "/" + e.name + "/" + d->svd;
        if (fs_kind(svd) == 1) return svd;
    }
    return {};
}

// "Show the peripherals": the chip's, a line each; Enter on one opens it.
void Debugger::debug_periph_open() {
    if (!debug_svd()) return host_.notify(s_->svd_why, 1);
    host_.tab(s_->periph_doc, "Peripherals", true);
    debug_periph_fill(0);
}

namespace {

// A value as the Peripherals tab writes it: in hex (as wide as its bits), binary or decimal.
std::string periph_number(u64 v, u32 bits, int radix) {
    if (radix == 10) return std::to_string(v);
    if (radix == 2) {
        std::string o = "0b";
        for (u32 i = std::min<u32>(bits, 64); i-- > 0;) {
            o += (v >> i) & 1 ? '1' : '0';
            if (i && i % 4 == 0 && bits > 8) o += '_';
        }
        return o;
    }
    char b[24];
    std::snprintf(b, sizeof b, "0x%0*llx", static_cast<int>(std::min<u32>((bits + 3) / 4, 16)), static_cast<unsigned long long>(v));
    return b;
}

bool contains_nocase(std::string_view hay, std::string_view needle) {
    if (needle.empty()) return true;
    return std::ranges::search(hay, needle, [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); }).begin() != hay.end();
}

// A number typed for a field or a register (0x.., 0b.., decimal, or a named value of the field's); false if it is none.
bool periph_parse(const std::string& typed, const SvdField* f, u64* out) {
    std::string t;
    for (const char c : typed)
        if (c != ' ' && c != '_') t += c;
    if (t.empty()) return false;
    if (f)
        for (const SvdValue& v : f->values)
            if (contains_nocase(v.name, t) && v.name.size() == t.size()) return *out = v.value, true;
    char* end = nullptr;
    if (t.starts_with("0b") || t.starts_with("0B")) *out = std::strtoull(t.c_str() + 2, &end, 2);
    else *out = std::strtoull(t.c_str(), &end, 0);
    return end && *end == 0;
}

}  // namespace

// Whether a peripheral is on show under the filter, and a register of it.
static bool periph_shown(const SvdPeripheral& p, const std::string& filter) {
    if (filter.empty() || contains_nocase(p.name, filter) || contains_nocase(p.group, filter)) return true;
    return std::ranges::any_of(p.registers, [&](const SvdRegister& r) { return contains_nocase(r.name, filter); });
}

void Debugger::debug_periph_fill(i64 at) {
    State& u = *s_;
    if (!u.periph_doc || !host_.editor_of(u.periph_doc)) {
        u.periph_doc = 0;
        return;
    }
    const Svd* svd = u.svd.get();
    Runs out;
    u.periph_lines.clear();
    const int radix = u.periph_radix;
    const auto number = [radix](u64 v, u32 bits) { return bits == 1 ? std::to_string(v) : periph_number(v, bits, radix); };
    if (!svd) {
        out.add(u.svd_why + "\n", 4);
        u.periph_lines.push_back({});
    } else {
        // (The pinned first, then the rest, each in the SVD's order; those the filter leaves out not at all.)
        std::vector<const SvdPeripheral*> order;
        for (int pass = 0; pass < 2; ++pass)
            for (const SvdPeripheral& p : svd->peripherals)
                if (u.periph_pinned.contains(p.name) == (pass == 0) && periph_shown(p, u.periph_filter)) order.push_back(&p);
        std::string head = svd->device + " \xC2\xB7 " + std::to_string(svd->peripherals.size()) + " peripherals";
        if (!u.periph_filter.empty()) head += " \xC2\xB7 \"" + u.periph_filter + "\": " + std::to_string(order.size());
        if (radix != 16) head += radix == 2 ? " \xC2\xB7 binary" : " \xC2\xB7 decimal";
        out.add(head + (u.state == State::kStopped ? "" : " (running: the values as last read)") + "\n", 4);
        u.periph_lines.push_back({});
        for (const SvdPeripheral* pp : order) {
            const SvdPeripheral& p = *pp;
            const bool open = u.periph_open.contains(p.name), pinned = u.periph_pinned.contains(p.name);
            const bool all = u.periph_filter.empty() || contains_nocase(p.name, u.periph_filter) || contains_nocase(p.group, u.periph_filter);
            out.add(std::string(open ? "\xE2\x96\xBE " : "\xE2\x96\xB8 ") + (pinned ? "\xE2\x80\xA2 " : "") + p.name + "  " + periph_number(p.base, 32, 16) + (p.description.empty() ? "" : "  " + p.description) + "\n", open ? 3 : 0);
            u.periph_lines.push_back({p.name, -1, -1});
            if (!open) continue;
            for (size_t ri = 0; ri < p.registers.size(); ++ri) {
                const SvdRegister& r = p.registers[ri];
                if (!all && !contains_nocase(r.name, u.periph_filter)) continue;
                const auto it = u.periph_values.find(r.address);
                const bool have = it != u.periph_values.end() && it->second >= 0;
                const auto was = u.periph_before.find(r.address);
                const bool was_read = was != u.periph_before.end() && was->second >= 0;
                std::string val = it != u.periph_values.end() ? (it->second < 0 ? "(could not be read)" : periph_number(static_cast<u64>(it->second), r.size, radix))
                                  : r.read_clears ? "(not read: reading it changes it; r reads it)"
                                  : r.access == "write-only" ? "(write only)" : "\xE2\x80\xA6";
                out.add("    " + r.name + "  " + periph_number(r.address, 32, 16) + "  = ", 0);
                out.add(val, have && was_read && was->second != it->second ? 3 : 0);  // (changed since the stop before: the accent)
                if (const std::string reset = svd_reset_words(r, number); !reset.empty()) out.add("  " + reset, 4);
                out.add((r.description.empty() ? "" : "  " + r.description) + "\n", 0);
                u.periph_lines.push_back({p.name, static_cast<i32>(ri), -1});
                if (!have) continue;
                for (size_t fi = 0; fi < r.fields.size(); ++fi) {
                    const SvdField& f = r.fields[fi];
                    const u64 v = svd_field_value(f, static_cast<u64>(it->second));
                    const bool changed = was_read && svd_field_value(f, static_cast<u64>(was->second)) != v;
                    const std::string bits = f.width == 1 ? "[" + std::to_string(f.lsb) + "]" : "[" + std::to_string(f.lsb + f.width - 1) + ":" + std::to_string(f.lsb) + "]";
                    const std::string named = svd_value_name(f, v);
                    out.add("        " + f.name + " " + bits + " = ", 4);
                    out.add((f.width == 1 ? std::to_string(v) : periph_number(v, f.width, radix)) + (named.empty() ? "" : "  " + named), changed ? 3 : 4);
                    const std::string reset = svd_reset_words(r, f, v, number);
                    out.add((reset.empty() ? "" : "  " + reset) + "\n", 4);
                    u.periph_lines.push_back({p.name, static_cast<i32>(ri), static_cast<i32>(fi)});
                }
            }
        }
    }
    host_.tab_fill(u.periph_doc, std::move(out.text), std::move(out.off), std::move(out.style), at, 0, true);
}

std::string Debugger::debug_periph_text() const {
    const State& u = *s_;
    std::string out;
    if (!u.svd) return out;
    for (const SvdPeripheral& p : u.svd->peripherals) {
        bool said = false;
        for (const SvdRegister& r : p.registers) {
            const auto it = u.periph_values.find(r.address);
            if (it == u.periph_values.end() || it->second < 0) continue;
            if (!std::exchange(said, true)) out += p.name + "  " + periph_number(p.base, 32, 16) + (p.description.empty() ? "" : "  " + p.description) + "\n";
            const u64 v = static_cast<u64>(it->second);
            out += "    " + r.name + "  " + periph_number(r.address, 32, 16) + "  = " + periph_number(v, r.size, 16) + "\n";
            for (const SvdField& f : r.fields) {
                const u64 at = svd_field_value(f, v);
                const std::string named = svd_value_name(f, at);
                out += "        " + f.name + " = " + periph_number(at, f.width, 16) + (named.empty() ? "" : "  " + named) + "\n";
            }
        }
    }
    return out;
}

// The tab filled again, its cursor where it was.
void Debugger::debug_periph_refill() {
    State& u = *s_;
    if (!u.periph_doc) return;
    const Editor* ed = host_.editor_of(u.periph_doc);
    debug_periph_fill(ed ? static_cast<i64>(ed->buf.line_of(ed->cursor())) : 0);
}

// A register read (asked for: one that reading changes too) into the tab's values.
void Debugger::debug_periph_read_one(const SvdRegister& r, std::function<void()> then) {
    State& u = *s_;
    if (u.state != State::kStopped || !u.dap) return;
    const u64 gen = u.periph_gen, addr = r.address;
    const u32 size = r.size;
    const u32 words = size > 32 ? 2 : 1;
    debug_read_words(addr & ~u64{3}, words, [this, addr, size, gen, then](std::vector<i64> w) {
        State& v = *s_;
        if (v.periph_gen != gen) return;
        i64 val = w.empty() ? -1 : w[0];
        if (size > 32) val = w.size() < 2 || w[0] < 0 || w[1] < 0 ? -1 : static_cast<i64>(static_cast<u64>(w[0]) | static_cast<u64>(w[1]) << 32);
        else if (val >= 0 && size < 32) val = (val >> ((addr & 3) * 8)) & ((i64{1} << size) - 1);  // (a byte's or a half's of its word)
        v.periph_values[addr] = val;
        if (then) then();
        debug_periph_refill();
        host_.redraw();
    });
}

// A peripheral's registers read (each of its own size, but those reading changes), then the tab filled again.
void Debugger::debug_periph_read(const SvdPeripheral& p) {
    for (const SvdRegister& r : p.registers)
        if (!r.read_clears && r.access != "write-only") debug_periph_read_one(r, {});
}

// A stop: what was read goes (kept as the stop before's, to show what
// changed); the peripherals open in the tab read again.
void Debugger::debug_periph_stopped() {
    State& u = *s_;
    ++u.periph_gen;
    if (!u.periph_values.empty()) u.periph_before = std::move(u.periph_values);
    u.periph_values.clear();
    if (!u.periph_doc || !u.svd) return;
    for (const SvdPeripheral& p : u.svd->peripherals)
        if (u.periph_open.contains(p.name)) debug_periph_read(p);
    debug_periph_refill();
}

// The tab's keys: Enter (a peripheral opened or shut; on a register, it
// read again), Right and Left (opened, shut), F2 (a field or register
// written), h (hex, binary, decimal), r (the open ones read again, and
// the one under the cursor though reading it changes it), p (pinned to
// the top), / (a filter by name).
bool Debugger::debug_periph_key(const SDL_KeyboardEvent& k) {
    const Front f = host_.front();
    State& u = *s_;
    if (!u.periph_doc || f.doc != u.periph_doc) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    const bool letters = !host_.modal() || host_.vim_normal_idle();
    const bool enter = (k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) && !shift;
    const bool mine = enter || ((k.key == SDLK_RIGHT || k.key == SDLK_LEFT || k.key == SDLK_F2) && !shift) ||
                      (letters && ((!shift && (k.key == SDLK_H || k.key == SDLK_R || k.key == SDLK_P)) || k.key == SDLK_SLASH));
    if (!mine) return false;
    if (!u.svd) return true;
    const u64 line = f.ed->buf.line_of(f.ed->cursor());
    const State::PeriphLine here = line < u.periph_lines.size() ? u.periph_lines[line] : State::PeriphLine{};
    const SvdPeripheral* p = here.periph.empty() ? nullptr : u.svd->peripheral(here.periph);
    const SvdRegister* r = p && here.reg >= 0 && static_cast<size_t>(here.reg) < p->registers.size() ? &p->registers[static_cast<size_t>(here.reg)] : nullptr;
    auto head_line = [&]() {  // (the peripheral's own line, from a register's or a field's)
        u64 h = line;
        while (h > 0 && u.periph_lines[h - 1].periph == here.periph) --h;
        return static_cast<i64>(h);
    };
    switch (k.key) {
        case SDLK_H:
            u.periph_radix = u.periph_radix == 16 ? 2 : u.periph_radix == 2 ? 10 : 16;
            debug_periph_refill();
            return true;
        case SDLK_SLASH:
            host_.ask(Host::kText, "Filter the peripherals (a name of a peripheral, its group or a register; nothing: all)", u.periph_filter, [this](const std::string& typed) {
                s_->periph_filter = typed;
                debug_periph_fill(0);
            });
            return true;
        case SDLK_P:
            if (!p) return true;
            if (!u.periph_pinned.erase(p->name)) u.periph_pinned.insert(p->name);
            debug_periph_fill(0);
            for (size_t i = 0; i < u.periph_lines.size(); ++i)  // (the cursor stays on it, where it is now)
                if (u.periph_lines[i].periph == here.periph && u.periph_lines[i].reg < 0) {
                    debug_periph_fill(static_cast<i64>(i));
                    break;
                }
            return true;
        case SDLK_R:
            if (u.state != State::kStopped) return host_.notify("The board is running: its registers are read when it stops"), true;
            for (const SvdPeripheral& o : u.svd->peripherals)
                if (u.periph_open.contains(o.name)) debug_periph_read(o);
            if (r && r->read_clears) debug_periph_read_one(*r, {});
            return true;
        case SDLK_F2:
            if (r) debug_periph_write(*p, *r, here.field >= 0 && static_cast<size_t>(here.field) < r->fields.size() ? &r->fields[static_cast<size_t>(here.field)] : nullptr);
            return true;
        default:
            break;
    }
    if (!p) return true;
    if (enter && r) {  // (a register: read again, as asked, though reading it changes it)
        if (u.state == State::kStopped) debug_periph_read_one(*r, {});
        return true;
    }
    const bool open = u.periph_open.contains(p->name);
    if (k.key == SDLK_LEFT || (enter && open)) {
        u.periph_open.erase(p->name);
    } else if (!open) {
        u.periph_open.insert(p->name);
        debug_periph_read(*p);
    }
    debug_periph_fill(head_line());
    return true;
}

// F2: a field (its named values to choose from, or a number) or a whole
// register written, while stopped: a field's by read-modify-write of its
// register as it is now (svd_field_write), then the register read again.
void Debugger::debug_periph_write(const SvdPeripheral& p, const SvdRegister& r, const SvdField* f) {
    State& u = *s_;
    std::string why;
    if (!u.dap || u.state != State::kStopped) return host_.notify("The board is running: stop it to write " + r.name, 1);
    if (!u.can.write_memory) return host_.notify("This debugger cannot write memory", 1);
    if (!svd_writable(r, f, &why)) return host_.notify(why, 1);
    const std::string periph = p.name;
    const u64 addr = r.address;
    const std::string rname = r.name;
    const i32 field = f ? static_cast<i32>(f - r.fields.data()) : -1;
    // (The register found again when the answer comes: the SVD stays as long as the session.)
    auto reg_of = [this, periph, rname]() -> const SvdRegister* { return s_->svd ? s_->svd->reg(periph, rname) : nullptr; };
    auto write = [this, addr, reg_of, periph](u64 value) {
        State& v = *s_;
        const SvdRegister* reg = reg_of();
        if (!reg || !v.dap || v.state != State::kStopped) return;
        std::string raw;
        for (u32 i = 0; i < std::max<u32>(reg->size, 8) / 8; ++i) raw += static_cast<char>((value >> (8 * i)) & 0xff);
        ++v.asking;
        const std::string name = periph + "->" + reg->name;
        v.dap->request("writeMemory", "{\"memoryReference\":" + json::quoted(hex_u64(addr)) + ",\"data\":" + json::quoted(to_base64(raw)) + "}", [this, name, reg_of](const Dap::Message& m) {
            State& w = *s_;
            if (w.asking) --w.asking;
        if (!m.success) return host_.notify("Cannot write " + name + ": " + why_not(m.message), 1);
            if (const SvdRegister* again = reg_of(); again && !again->read_clears && again->access != "write-only") debug_periph_read_one(*again, {});
            debug_frame(w.frame, false);  // (the variables, the watches and the memory, as they are now)
        });
    };
    auto typed_value = [this, field, reg_of, write](const std::string& typed) {
        const SvdRegister* reg = reg_of();
        if (!reg || typed.empty()) return;
        const SvdField* fl = field >= 0 && static_cast<size_t>(field) < reg->fields.size() ? &reg->fields[static_cast<size_t>(field)] : nullptr;
        u64 value = 0;
        const u32 bits = fl ? fl->width : reg->size;
        if (!periph_parse(typed, fl, &value)) return host_.notify("Not a number" + std::string(fl && !fl->values.empty() ? " or a name of " + fl->name + "'s values" : "") + ": " + typed, 1);
        if (bits < 64 && value >> bits) return host_.notify(typed + " does not fit in " + std::to_string(bits) + (bits == 1 ? " bit" : " bits"), 1);
        if (!fl) return write((value & ~reg->key_mask) | reg->key);
        // (A field: the register as it is now, read again first, and only that field changed.)
        const SvdRegister one = *reg;
        const size_t fi = static_cast<size_t>(field);
        debug_read_words(one.address & ~u64{3}, one.size > 32 ? 2 : 1, [this, one, fi, value, write](std::vector<i64> w) {
            i64 now = w.empty() ? -1 : w[0];
            if (one.size > 32) now = w.size() < 2 || w[0] < 0 || w[1] < 0 ? -1 : static_cast<i64>(static_cast<u64>(w[0]) | static_cast<u64>(w[1]) << 32);
            else if (now >= 0 && one.size < 32) now = (now >> ((one.address & 3) * 8)) & ((i64{1} << one.size) - 1);
            if (now < 0) return host_.notify(one.name + " could not be read, so its field is not written alone (F2 on the register writes it whole)", 1);
            write(svd_field_write(one, one.fields[fi], static_cast<u64>(now), value));
        });
    };
    const auto it = u.periph_values.find(addr);
    const bool have = it != u.periph_values.end() && it->second >= 0;
    if (f && !f->values.empty()) {
        std::vector<std::string> rows;
        for (const SvdValue& v : f->values) rows.push_back(v.name + "  " + periph_number(v.value, f->width, 16) + (v.description.empty() ? "" : "  " + v.description));
        rows.push_back("Another value\xE2\x80\xA6");
        std::vector<std::string> names;
        for (const SvdValue& v : f->values) names.push_back(v.name);
        const std::string fname = f->name;
        host_.choose_item(rname + "." + fname, std::move(rows), [this, names, typed_value, fname, rname](int i) {
            if (i < 0) return;
            if (static_cast<size_t>(i) < names.size()) return typed_value(names[static_cast<size_t>(i)]);
            host_.ask(Host::kText, rname + "." + fname + " =", "", typed_value);
        });
        return;
    }
    const std::string now = !have ? std::string() : f ? periph_number(svd_field_value(*f, static_cast<u64>(it->second)), f->width, 16) : periph_number(static_cast<u64>(it->second), r.size, 16);
    host_.ask(Host::kText, (f ? rname + "." + f->name + " (" + std::to_string(f->width) + (f->width == 1 ? " bit" : " bits") + ")" : periph + "->" + rname) + " =", now, typed_value);
}

// The value of an expression in the code (the name under the mouse, with
// the members before it: p->pos.x) while stopped, in the frame shown, as
// the debugger evaluates it for a hover: then(value, type). False when
// nothing is stopped to ask.
bool Debugger::debug_hover_value(const std::string& expr, std::function<void(std::string, std::string)> then) {
    State& u = *s_;
    if (!u.dap || u.state != State::kStopped || u.frames.empty() || expr.empty()) return false;
    const std::string frame = u.frame < u.frames.size() ? ",\"frameId\":" + std::to_string(u.frames[u.frame].id) : std::string();
    const char* context = u.can.hover_evaluate ? "hover" : "watch";
    u.dap->request("evaluate", "{\"expression\":" + json::quoted(expr) + frame + ",\"context\":\"" + context + "\"}", [then = std::move(then)](const Dap::Message& m) {
        if (!m.success) return;
        const std::string value(m.body()["result"].str());
        if (value.empty()) return;
        then(value, std::string(m.body()["type"].str()));
    });
    return true;
}

// The Inspector's: an expression's value where it has stopped, in the frame
// shown, as a watch is evaluated; told whether it could be (false: the
// debugger's message in place of the value).
bool Debugger::debug_inspect_value(const std::string& expr, std::function<void(bool, std::string, std::string)> then) {
    State& u = *s_;
    if (!u.dap || u.state != State::kStopped || u.frames.empty() || expr.empty()) return false;
    const std::string frame = u.frame < u.frames.size() ? ",\"frameId\":" + std::to_string(u.frames[u.frame].id) : std::string();
    u.dap->request("evaluate", "{\"expression\":" + json::quoted(expr) + frame + ",\"context\":\"watch\"}", [then = std::move(then)](const Dap::Message& m) {
        if (!m.success) return then(false, m.message, std::string());
        then(true, std::string(m.body()["result"].str()), std::string(m.body()["type"].str()));
    });
    return true;
}

// A register named in the source (PERIPH->REG, as CMSIS's headers name them)
// while the board is stopped: what the SVD says of it and its value now.
bool Debugger::debug_periph_hover(const std::string& periph, const std::string& reg, std::function<void(std::vector<std::string>)> then) {
    State& u = *s_;
    if (!u.board || u.state != State::kStopped || u.svd_path.empty()) return false;
    const Svd* svd = debug_svd();
    if (!svd) return false;
    const SvdPeripheral* p = svd->peripheral(periph);
    if (!p) return false;
    const SvdRegister* r = svd->reg(periph, reg);
    if (!r) return false;
    if (!then) return true;  // (asked only whether it is one)
    const SvdRegister one = *r;
    const std::string pdesc = p->description;
    auto said = [one, periph, pdesc](i64 val) {
        std::vector<std::string> lines;
        char addr[32];
        std::snprintf(addr, sizeof addr, "0x%08llx", static_cast<unsigned long long>(one.address));
        lines.push_back(periph + "->" + one.name + "  " + addr + "  " + std::to_string(one.size) + " bits" + (one.access.empty() ? "" : ", " + one.access));
        if (!one.description.empty()) lines.push_back(one.description);
        const auto hex = [](u64 x, u32 bits) { return periph_number(x, bits, 16); };
        std::string reset = svd_reset_words(one, hex);
        if (!reset.empty()) reset.insert(0, "  ");
        if (one.read_clears) {
            lines.push_back("Not read: reading it changes it" + reset);
            return lines;
        }
        if (val < 0) {
            lines.push_back("Its value could not be read" + reset);
            return lines;
        }
        lines.push_back("= " + hex(static_cast<u64>(val), one.size) + reset);
        for (const SvdField& f : one.fields) {
            const u64 fv = svd_field_value(f, static_cast<u64>(val));
            const std::string named = svd_value_name(f, fv);
            const std::string was = svd_reset_words(one, f, fv, hex);
            // (As the Peripherals tab writes it: in hex, as wide as the field.)
            lines.push_back("  " + f.name + " = " + hex(fv, f.width) + (named.empty() ? "" : " (" + named + ")") + (was.empty() ? "" : "  " + was) + (f.description.empty() ? "" : "  " + f.description));
        }
        return lines;
    };
    if (one.read_clears) {
        then(said(-1));
        return true;
    }
    const u64 addr = one.address;
    const u32 size = one.size;
    debug_read_words(addr & ~u64{3}, 1, [addr, size, said, then](std::vector<i64> w) {
        i64 val = w.empty() ? -1 : w[0];
        if (val >= 0 && size < 32) val = (val >> ((addr & 3) * 8)) & ((i64{1} << size) - 1);
        then(said(val));
    });
    return true;
}

std::string Debugger::debug_periph_dump() {
    State& u = *s_;
    const Editor* ed = u.periph_doc ? host_.editor_of(u.periph_doc) : nullptr;
    if (!ed) return "no peripherals tab";
    std::string out = ed->buf.text(0, ed->buf.size());
    for (char& c : out)
        if (c == '\n') c = '|';
    return out;
}

// ---------------------------------------------------------------- live watch

// The live watch's reader: on a thread of its own, the spans read through
// the board server's second connection at the rate asked, each read's
// bytes kept for the main thread (debug_live_take), which is woken only
// when they changed; reading only while the tab is in front (`want`, the
// live views' rule), and woken twice a second while it is not, to look.
struct LivePoller {
    std::mutex mu;
    std::vector<LiveSpan> spans;
    std::map<u64, std::string> got;  // (by a span's address)
    std::string why;
    std::vector<LiveSpan> regs;  // (registers: read whole, whether or not `want`)
    std::map<u64, std::string> regs_got;
    std::string regs_why;
    std::map<std::string, std::shared_ptr<const LiveJob>> jobs;  // (by name: livewatch.hpp)
    bool news = false;
    std::atomic<bool> want{true};
    std::atomic<bool> scope{false};  // (every read kept as a sample, changed or not: the scope's)
    std::vector<std::pair<u64, std::map<u64, std::string>>> samples;
    std::atomic<int> hz{10};
    std::atomic<u64> reads{0};
    std::jthread thread;
};

namespace {

// Everybody's spans as one list: of two that start alike, the longer (what
// is read is kept by its address).
std::vector<LiveSpan> regs_spans(const std::array<std::vector<LiveSpan>, static_cast<size_t>(LiveFor::kCount)>& want) {
    std::vector<LiveSpan> out;
    for (const std::vector<LiveSpan>& list : want)
        for (const LiveSpan& s : list) {
            const auto had = std::ranges::find(out, s.addr, &LiveSpan::addr);
            if (had == out.end()) out.push_back(s);
            else if (s.len > had->len) *had = s;
        }
    return out;
}

void live_run(LivePoller* p, std::string kind, u16 port, std::stop_token stop) {
    LiveLink link(kind, LoopbackEnd{"127.0.0.1", port});
    auto nap = [&](u64 ms) {
        for (const u64 until = now_ns() + ms * 1'000'000ull; !stop.stop_requested() && now_ns() < until;) SDL_Delay(5);
    };
    std::map<std::string, u64> due;  // (each job's next turn)
    u64 spans_due = 0;               // (and the spans')
    while (!stop.stop_requested()) {
        const bool want = p->want;
        const u64 began = now_ns();
        std::vector<LiveSpan> spans, regs;
        std::vector<std::shared_ptr<const LiveJob>> jobs;
        {
            std::lock_guard l(p->mu);
            if (want) spans = p->spans;
            regs = p->regs;
            for (const auto& [name, job] : p->jobs) jobs.push_back(job);
        }
        if (!want && regs.empty() && jobs.empty()) {
            nap(500);
            wake();
            continue;
        }
        const u64 period = 1'000'000'000 / static_cast<u64>(std::clamp(p->hz.load(), 1, 1000));
        u64 next = began + period;
        for (const std::shared_ptr<const LiveJob>& j : jobs) {
            u64& at = due[j->name];
            if (began >= at) {
                at = began + j->every_ms * 1'000'000ull;
                if (j->run(link)) wake();
                if (stop.stop_requested()) return;
            }
            next = std::min(next, at);
        }
        // (The jobs may come round more often than the spans are read.)
        const bool spans_now = jobs.empty() || began >= spans_due;
        if (spans_now) spans_due = began + period;
        else next = std::min(next, spans_due);
        auto rest = [&] {
            const u64 now = now_ns(), left_us = now < next ? (next - now) / 1000 : 0;
            if (left_us >= 1000) nap(left_us / 1000);
            else if (left_us) SDL_DelayPrecise(left_us * 1000);
        };
        if (!spans_now) {
            rest();
            continue;
        }
        std::map<u64, std::string> got;
        std::string why;
        for (const LiveSpan& s : spans) {
            std::string bytes, w;
            if (link.read(s.addr, s.len, &bytes, &w, 1000)) got[s.addr] = std::move(bytes);
            else if (why.empty()) why = std::move(w);
            if (stop.stop_requested()) return;
        }
        std::map<u64, std::string> regs_got;
        std::string regs_why;
        for (const LiveSpan& s : regs) {
            std::string bytes, w;
            if (link.read(s.addr, s.len, &bytes, &w, 1000, s.width)) regs_got[s.addr] = std::move(bytes);
            else if (regs_why.empty()) regs_why = std::move(w);
            if (stop.stop_requested()) return;
        }
        bool news;
        {
            std::lock_guard l(p->mu);
            if (p->scope && !got.empty() && p->samples.size() < 100000) p->samples.emplace_back(began, got);
            news = (want && (got != p->got || why != p->why)) || regs_got != p->regs_got || regs_why != p->regs_why || (p->scope && !p->samples.empty());
            if (news) p->regs_got = std::move(regs_got), p->regs_why = std::move(regs_why), p->news = true;
            if (news && want) p->got = std::move(got), p->why = std::move(why);
            if (want) ++p->reads;  // (with what it read, under the lock: debug_live_take takes the two together)
        }
        if (news) wake();
        rest();
    }
}

}  // namespace

// The board's session has begun: its streams say where its server takes
// a second connection (none: why, in the tab), and the reader starts.
void Debugger::debug_live_start(const BoardStreams& s) {
    State& u = *s_;
    u.live_poller.reset();
    u.live_kind = s.live_kind, u.live_port = s.live_port;
    u.regs.bytes.clear(), u.regs.why.clear(), ++u.regs.gen;
    for (State::LiveVar& l : u.live) l.resolved = l.asked = false, l.changed = false, l.bytes.clear(), l.seen = false, l.hist.clear();
    if (!u.live_kind.empty() && u.live_port) {
        auto p = std::make_shared<LivePoller>();
        p->hz = u.live_hz;
        p->scope = u.live_plot != nullptr;
        p->regs = regs_spans(u.regs_want);
        p->jobs = u.live_jobs;
        LivePoller* raw = p.get();
        p->thread = jthread_start([raw, kind = u.live_kind, port = u.live_port](std::stop_token stop) { live_run(raw, kind, port, stop); });
        u.live_poller = std::move(p);
    }
    debug_live_refill();
}

// "Show the live watch": its tab.
void Debugger::debug_live_open() {
    host_.tab(s_->live_doc, "Live watch", true);
    debug_live_fill(0);
}

// "Watch live...": an expression added (a global's or a static's: its
// address does not change), the tab shown.
void Debugger::debug_live_add(const std::string& typed) {
    host_.ask(Host::kText, "Watch live (a global or a static)", typed.empty() ? host_.expr_at_cursor() : typed, [this](const std::string& t) {
        const std::string e = trimmed(t);
        if (e.empty()) return;
        State& u = *s_;
        if (std::ranges::none_of(u.live, [&](const State::LiveVar& l) { return l.expr == e; })) {
            u.live.push_back({});
            u.live.back().expr = e;
        }
        debug_live_open();
        debug_live_resolve();
    });
}

void Debugger::debug_live_add_many(const std::vector<std::string>& exprs) {
    State& u = *s_;
    for (const std::string& e : exprs)
        if (!e.empty() && std::ranges::none_of(u.live, [&](const State::LiveVar& l) { return l.expr == e; })) {
            u.live.push_back({});
            u.live.back().expr = e;
        }
    debug_live_open();
    debug_live_resolve();
}

namespace {
bool is_identifier(const std::string& e) {
    if (e.empty() || std::isdigit(static_cast<unsigned char>(e[0]))) return false;
    return std::ranges::all_of(e, [](char ch) { return std::isalnum(static_cast<unsigned char>(ch)) || ch == '_'; });
}
}  // namespace

// At a stop: each expression not known yet asked of the debugger, its
// address, its size and its type (gdb's ptype, typedefs resolved).
void Debugger::debug_live_resolve() {
    State& u = *s_;
    if (!u.dap || u.state != State::kStopped || !u.gdb) return;
    const u64 gen = u.live_gen;
    for (size_t i = 0; i < u.live.size(); ++i) {
        State::LiveVar& l = u.live[i];
        if (l.resolved || l.asked) continue;
        l.asked = true;
        l.why.clear();
        // (A probe's name: where gdb says it lives, as a local's address
        // is only its frame's, and one in a register has none.)
        const bool ask_where = l.probe && is_identifier(l.expr);
        auto parts = std::make_shared<std::array<std::string, 4>>();
        auto left = std::make_shared<int>(ask_where ? 4 : 3);
        auto failed = std::make_shared<std::string>();
        const std::string expr = l.expr;
        auto done = [this, i, expr, gen, parts, left, failed](int k, const Dap::Message& m) {
            State& v = *s_;
            if (m.success) (*parts)[static_cast<size_t>(k)] = std::string(m.body()["result"].str());
            else if (failed->empty()) *failed = why_not(m.message);
            if (--*left > 0 || gen != v.live_gen || i >= v.live.size() || v.live[i].expr != expr) return;
            State::LiveVar& w = v.live[i];
            w.asked = false;
            const u64 addr = std::strtoull((*parts)[0].c_str(), nullptr, 0);
            const u32 size = static_cast<u32>(std::strtoul((*parts)[1].c_str(), nullptr, 0));
            const std::string& where = (*parts)[3];
            if (w.probe && !where.empty() && where.find("static storage") == std::string::npos && where.find("No symbol") == std::string::npos) {
                w.why = "a local: only globals and statics can be read while the board runs";
            } else if (w.probe && failed->starts_with("No symbol")) {
                w.why = "not a global or a static here: probes read those alone";
            } else if (!failed->empty() || !size) {
                w.why = !failed->empty() ? *failed : "its size is not known";
            } else if (size > 256) {
                w.why = "too big to watch live (" + std::to_string(size) + " bytes): a member of it, or an element";
            } else {
                w.addr = addr, w.size = size, w.resolved = true;
                w.type = live_type((*parts)[2], size);
                // (`char` alone: whether it has a sign is the target's to say. Asked
                // once the type is known; signed where gdb cannot tell.)
                if (w.type.plain_char && v.dap) {
                    ++v.asking;
                    v.dap->request("evaluate", "{\"expression\":" + json::quoted(live_char_ask(expr, w.type)) + ",\"context\":\"watch\"}", [this, i, expr, gen](const Dap::Message& a) {
                        State& x = *s_;
                        if (x.asking) --x.asking;
                        if (!a.success || gen != x.live_gen || i >= x.live.size() || x.live[i].expr != expr || !x.live[i].type.plain_char) return;
                        const std::string_view said = a.body()["result"].str();
                        x.live[i].type.char_unsigned = said == "false" || said == "0";
                        debug_live_refill();
                        host_.redraw();
                    });
                }
            }
            debug_live_spans();
            debug_live_refill();
            host_.redraw();
        };
        ++u.asking;
        u.dap->request("evaluate", "{\"expression\":" + json::quoted("(unsigned long long)&(" + expr + ")") + ",\"context\":\"watch\"}", [this, done](const Dap::Message& m) {
            if (s_->asking) --s_->asking;
            done(0, m);
        });
        ++u.asking;
        u.dap->request("evaluate", "{\"expression\":" + json::quoted("sizeof(" + expr + ")") + ",\"context\":\"watch\"}", [this, done](const Dap::Message& m) {
            if (s_->asking) --s_->asking;
            done(1, m);
        });
        ++u.asking;
        u.dap->request("evaluate", "{\"expression\":" + json::quoted("ptype " + expr) + ",\"context\":\"repl\"}", [this, done](const Dap::Message& m) {
            if (s_->asking) --s_->asking;
            done(2, m);
        });
        if (ask_where) {
            ++u.asking;
            u.dap->request("evaluate", "{\"expression\":" + json::quoted("info address " + expr) + ",\"context\":\"repl\"}", [this, done](const Dap::Message& m) {
                if (s_->asking) --s_->asking;
                Dap::Message ok = m;
                if (!ok.success) ok.success = true;  // (its words are the answer: "No symbol" said by the evaluation of the address)
                done(3, ok);
            });
        }
    }
}

// "Probe this": the name at the cursor watched live, and drawn at the
// lines that name it while the board runs.
void Debugger::debug_probe(const std::string& expr) {
    State& u = *s_;
    const std::string e = trimmed(expr);
    if (e.empty()) return host_.notify("Probe this: put the cursor on a global or a static");
    auto it = std::ranges::find_if(u.live, [&](const State::LiveVar& l) { return l.expr == e; });
    if (it != u.live.end() && it->probe) {
        u.live.erase(it);
        ++u.live_gen, ++u.probe_gen;
        debug_live_spans();
        debug_live_refill();
        host_.redraw();
        return host_.notify("Probe on " + e + " removed");
    }
    if (it == u.live.end()) {
        u.live.push_back({});
        it = u.live.end() - 1;
        it->expr = e;
    }
    it->probe = true;
    it->resolved = it->asked = false;  // (asked again: where it lives)
    ++u.probe_gen;
    debug_live_resolve();
    debug_live_refill();
    host_.notify(u.state == State::kIdle ? "Probing " + e + " from the next session (F5)" : u.state == State::kStopped ? "Probing " + e : "Probing " + e + " from the next stop (its address is asked of the debugger)");
    host_.redraw();
}

void Debugger::debug_probes_clear() {
    State& u = *s_;
    const auto n = std::erase_if(u.live, [](const State::LiveVar& l) { return l.probe; });
    ++u.live_gen, ++u.probe_gen;
    debug_live_spans();
    debug_live_refill();
    host_.redraw();
    host_.notify(n ? "Removed " + std::to_string(n) + (n == 1 ? " probe" : " probes") : "No probes");
}

// The probes' values taken each time the reader has read again (at its
// rate, changed or not), while the board runs: their range and last values.
void Debugger::debug_probe_sample(u64 reads) {
    State& u = *s_;
    if (reads == u.probe_reads || u.state != State::kRunning) return;
    u.probe_reads = reads;
    bool any = false;
    for (State::LiveVar& l : u.live) {
        if (!l.probe || !l.resolved || l.bytes.empty()) continue;
        const std::vector<double> n = live_numbers(l.type, l.bytes);
        if (n.size() != 1 || !std::isfinite(n[0])) continue;  // (an array's, a struct's: its value alone)
        const double v = n[0];
        if (!l.seen) l.lo = l.hi = v, l.seen = true;
        l.lo = std::min(l.lo, v), l.hi = std::max(l.hi, v);
        l.hist.push_back(v);
        if (l.hist.size() > 24) l.hist.erase(l.hist.begin());
        any = true;
    }
    if (any) ++u.probe_gen, host_.redraw();
}

namespace {
std::string probe_number(double v) {
    char b[48];
    if (v == std::floor(v) && std::fabs(v) < 1e15) std::snprintf(b, sizeof b, "%.0f", v);
    else std::snprintf(b, sizeof b, "%.4g", v);
    return b;
}
// Each value as a block from ▁ to █, by where it is between the least and most of them.
std::string sparkline(const std::vector<double>& v) {
    if (v.size() < 2) return {};
    const auto [a, b] = std::ranges::minmax(v);
    std::string out;
    for (const double x : v) {
        const int k = b > a ? std::clamp(static_cast<int>((x - a) / (b - a) * 7.0 + 0.5), 0, 7) : 0;
        out += "\xE2\x96";
        out += static_cast<char>(0x81 + k);
    }
    return out;
}
}  // namespace

std::string Debugger::debug_probe_words(size_t i) const {
    const State::LiveVar& l = s_->live[i];
    if (!l.why.empty()) return l.expr + ": can't probe (" + l.why + ")";
    if (!l.resolved) return l.expr + " = (its address at the next stop)";
    if (l.bytes.empty()) return l.expr + " = \xE2\x80\xA6";
    std::string said = l.expr + " = " + live_format(l.type, l.bytes, s_->live_hex);
    if (width_of(said) > 48) said = said.substr(0, 47) + "\xE2\x80\xA6";
    if (l.seen) said += "  [" + probe_number(l.lo) + " \xE2\x80\xA6 " + probe_number(l.hi) + "]  " + sparkline(l.hist);
    return said;
}

// While the board runs: each probe at the end of the lines in view that
// name it (outside comments and strings), its value, its range and its
// last values. At a stop the inline values take their place.
void Debugger::debug_probe_marks(std::span<const View> views) {
    State& u = *s_;
    if (!u.board || std::ranges::none_of(u.live, [](const State::LiveVar& l) { return l.probe; })) return;
    for (u32 vi = 0; vi < views.size() && vi < kMaxViews; ++vi) {
        if (!views[vi].ed || !views[vi].grid || views[vi].ed->path.empty()) continue;
        GridSpec& g = *views[vi].grid;
        Editor* const d = views[vi].ed;
        const Buffer& buf = d->buf;
        const Syntax& syntax = *views[vi].syntax;
        const Highlights& hl = syntax.highlights();
        State::Inline& c = u.probe_inline[vi];
        const u64 key[] = {u.probe_gen, views[vi].doc, d->revision(), g.top_line, g.bottom(), hl.size(), hl.base, u.live_hex, host_.looks().font->generation()};
        if (!std::equal(std::begin(key), std::end(key), std::begin(c.key))) {
            std::copy(std::begin(key), std::end(key), std::begin(c.key));
            c.notes.clear();
            c.cells.clear();
            c.texts.clear();
            const std::vector<std::string>& names = syntax.style_names();
            auto quiet = [&](u64 pos) {
                if (hl.empty() || pos < hl.base || pos >= hl.end) return false;
                const size_t k = hl.upper(pos);
                const u8 st = k ? hl.style[k - 1] : 0;
                return st < names.size() && (names[st].starts_with("comment") || names[st].starts_with("string"));
            };
            Font& font = *host_.looks().font;
            const u64 end = std::min<u64>(g.bottom(), buf.line_count());
            for (u64 line = g.top_line; line < end; ++line) {
                const u64 start = buf.line_start(line);
                const std::string text = buf.text(start, d->line_end(line) - start);
                std::string said;
                for (size_t i = 0; i < u.live.size(); ++i) {
                    const State::LiveVar& l = u.live[i];
                    if (!l.probe) continue;
                    bool named = false;
                    for (size_t at = text.find(l.expr); at != std::string::npos && !named; at = text.find(l.expr, at + 1)) {
                        const auto word = [](char ch) { return std::isalnum(static_cast<unsigned char>(ch)) || ch == '_'; };
                        const bool before = at > 0 && word(text[at - 1]) && word(l.expr.front());
                        const bool after = at + l.expr.size() < text.size() && word(text[at + l.expr.size()]) && word(l.expr.back());
                        const bool member = at > 0 && (text[at - 1] == '.' || (at > 1 && text.compare(at - 2, 2, "->") == 0));
                        named = !before && !after && !member && !quiet(start + at);
                    }
                    if (named) said += (said.empty() ? "" : "   ") + debug_probe_words(i);
                }
                if (said.empty()) continue;
                TextBox box;
                box.resize(std::min<u32>(width_of(said) + 2, 160), 1);
                // (Each value in its kind's colour, its sparkline in the accent, the rest quiet.)
                u32 at = put(box, font, 0, 0, "\xE2\x97\x8F ", ink::kAccent);
                const TabLooks lk = host_.looks();
                auto quiet_part = [&](size_t a, size_t b) {
                    while (a < b) {
                        const bool spark = a + 2 < b && said.compare(a, 2, "\xE2\x96") == 0 && static_cast<u8>(said[a + 2]) >= 0x81 && static_cast<u8>(said[a + 2]) <= 0x88;
                        size_t e = a;
                        while (e < b && (e + 2 < b && said.compare(e, 2, "\xE2\x96") == 0 && static_cast<u8>(said[e + 2]) >= 0x81 && static_cast<u8>(said[e + 2]) <= 0x88) == spark) e += spark ? 3 : 1;
                        at = put(box, font, 0, at, said.substr(a, e - a), spark ? ink::kAccent : ink::kMuted);
                        a = e;
                    }
                };
                for (size_t pos = 0; pos < said.size();) {
                    const size_t eq = said.find(" = ", pos);
                    const size_t seg = eq == std::string::npos ? said.size() : eq + 3;
                    quiet_part(pos, seg);
                    if (eq == std::string::npos) break;
                    const size_t v1 = std::min({said.find("  [", seg), said.find("   ", seg), said.size()});
                    at = put(box, font, 0, at, said.substr(seg, v1 - seg), editor_value_ink(lk, said.substr(seg, v1 - seg)));
                    pos = v1;
                }
                c.cells.push_back(std::move(box.cells));
                c.texts.push_back(std::to_string(line + 1) + ": " + said);
                c.notes.push_back({line, d->col_between(start, d->line_end(line)) + 3, nullptr, static_cast<u32>(c.cells.back().size())});
            }
            for (size_t k = 0; k < c.notes.size(); ++k) c.notes[k].cells = c.cells[k].data();
        }
        if (c.notes.empty()) continue;
        std::vector<GridNote>& notes = u.notes_all[vi];
        notes.assign(g.notes.begin(), g.notes.end());
        for (const GridNote& n : c.notes)
            if (std::ranges::none_of(g.notes, [&](const GridNote& o) { return o.line == n.line; })) notes.push_back(n);
        g.notes = notes;
    }
}

// (The tests: the probes' notes in the first view, as last drawn; or why none.)
std::string Debugger::debug_probe_dump() {
    State& u = *s_;
    std::string out;
    for (const std::string& t : u.probe_inline[0].texts) out += (out.empty() ? "" : " | ") + t;
    if (u.state != State::kRunning) return "not running" + (out.empty() ? std::string() : ": " + out);
    return out.empty() ? "no probe notes" : out;
}

std::vector<Debugger::ProbeNote> Debugger::debug_probe_notes(u32 vi) const {
    std::vector<ProbeNote> out;
    const State& u = *s_;
    if (vi >= kMaxViews || u.state != State::kRunning) return out;
    const State::Inline& c = u.probe_inline[vi];
    for (size_t k = 0; k < c.notes.size() && k < c.texts.size(); ++k) {
        const size_t colon = c.texts[k].find(": ");
        if (colon != std::string::npos) out.push_back({c.notes[k].line, c.notes[k].col, "\xE2\x97\x8F " + c.texts[k].substr(colon + 2)});
    }
    return out;
}

// The reader told what to read: the known expressions' spans.
void Debugger::debug_live_spans() {
    State& u = *s_;
    if (!u.live_poller) return;
    std::vector<LiveSpan> vars;
    for (const State::LiveVar& l : u.live)
        if (l.resolved) vars.push_back({l.addr, l.size});
    std::lock_guard lock(u.live_poller->mu);
    u.live_poller->spans = live_spans(std::move(vars));
}

void Debugger::debug_regs_on(LiveFor who, bool on) {
    if (who == LiveFor::kSource) s_->regs_on = on;
    else s_->units_on = on;
}

void Debugger::debug_regs_want(LiveFor who, const std::vector<LiveSpan>& spans) {
    State& u = *s_;
    std::vector<LiveSpan>& had = u.regs_want[static_cast<size_t>(who)];
    if (spans == had) return;
    had = spans;
    if (!u.live_poller) return;
    std::lock_guard lock(u.live_poller->mu);
    u.live_poller->regs = regs_spans(u.regs_want);
}

void Debugger::debug_live_job(LiveJob job) {
    State& u = *s_;
    const std::string name = job.name;
    if (job.run) u.live_jobs[name] = std::make_shared<const LiveJob>(std::move(job));
    else if (!u.live_jobs.erase(name)) return;
    if (!u.live_poller) return;
    std::lock_guard lock(u.live_poller->mu);
    u.live_poller->jobs = u.live_jobs;
}

const LiveRegs& Debugger::debug_regs() {
    State& u = *s_;
    u.regs.session = u.board && u.dap && u.state != State::kIdle;
    u.regs.running = u.regs.session && u.state == State::kRunning;
    u.regs.how = !u.live_poller ? "" : u.live_kind == "openocd" ? "OpenOCD's Tcl port" : "QEMU's QMP";
    u.regs.why_not = u.live_poller ? "" : !u.live_why.empty() ? u.live_why : "the connection that reads the board while it runs opens with the next session";
    return u.regs;
}

// The board's SVD whether it runs or not, held (the next session has its own).
std::shared_ptr<const Svd> Debugger::debug_board_svd(std::string* why) {
    State& u = *s_;
    if (!u.board || u.state == State::kIdle) return {};
    debug_svd();
    if (why) *why = !u.svd ? u.svd_why : u.svd->device.starts_with("Cortex-M core (") ? "Only the core's own are known: board.svd in the run configuration names the chip's SVD" : "";
    return u.svd;
}

// Why the registers could not be read, forgotten at each stop: the reader
// starts with the session, before the board's server listens, and what
// failed then is no word on the board as it runs on. (Failing still, the
// next read says so again.)
void Debugger::debug_live_forget() {
    State& u = *s_;
    if (!u.live_poller) return;
    const std::lock_guard lock(u.live_poller->mu);
    u.live_poller->regs_why.clear();
    u.regs.why.clear();
}

// What the reader has read since, taken in; the tab filled again when a
// value changed (and read only while it is in front).
void Debugger::debug_live_take() {
    State& u = *s_;
    if (!u.live_poller) return;
    LivePoller& p = *u.live_poller;
    const bool front = u.live_doc && host_.tab_width(u.live_doc) > 0;
    p.want = front || u.live_plot || std::ranges::any_of(u.live, [](const State::LiveVar& l) { return l.probe; });  // (plotted: read whatever is in front, the plot most likely; probed: drawn in the source)
    // (The probes sampled after the values just read are taken in, so that
    // the range and sparkline drawn hold the value drawn beside them.)
    u64 reads = 0;
    std::map<u64, std::string> got;
    std::string why;
    std::vector<std::pair<u64, std::map<u64, std::string>>> samples;
    {
        std::lock_guard l(p.mu);
        reads = p.reads.load();
        if (!p.news) return debug_probe_sample(reads);
        p.news = false;
        got = p.got;
        why = p.why;
        samples.swap(p.samples);
        if (p.regs_got != u.regs.bytes || p.regs_why != u.regs.why) {
            u.regs.bytes = p.regs_got, u.regs.why = p.regs_why, ++u.regs.gen;
            host_.redraw();
        }
    }
    if (!samples.empty()) debug_live_sampled(samples);
    bool changed = false, probed = false;
    for (State::LiveVar& l : u.live) {
        if (!l.resolved) continue;
        std::string bytes;
        for (const auto& [a, b] : got)
            if (l.addr >= a && l.addr + l.size <= a + b.size()) bytes = b.substr(static_cast<size_t>(l.addr - a), l.size);
        l.changed = !l.bytes.empty() && !bytes.empty() && bytes != l.bytes;
        if (bytes != l.bytes) changed = true;
        if (l.probe && !bytes.empty() && bytes != l.bytes) probed = true;
        if (!bytes.empty()) l.bytes = std::move(bytes);
    }
    // (A probe's note is of these bytes: a scalar's is drawn again by its
    // sample, an array's or a struct's has none.)
    if (probed) ++u.probe_gen, host_.redraw();
    debug_probe_sample(reads);
    if (why != u.live_why && (u.live_why.empty() || !u.live_poller->got.empty() || !why.empty())) u.live_why = why, changed = true;
    if (changed && front) debug_live_refill(), host_.redraw();
}

// The scope's samples: each read's values as numbers (an array's
// elements each one, "buf_2"), rolling into the plot, or given to the
// trigger, whose capture takes the plot's place (its first sample at 0,
// "trigger" 1 from the sample that met it).
void Debugger::debug_live_sampled(const std::vector<std::pair<u64, std::map<u64, std::string>>>& samples) {
    State& u = *s_;
    if (!u.live_plot) return;
    std::vector<std::string> names;
    i64 channel = -1;
    for (const State::LiveVar& l : u.live) {
        if (!l.resolved) continue;
        const u32 n = l.type.elem ? l.type.count : 1;
        if (l.expr == u.live_trig.expr) channel = static_cast<i64>(names.size());
        std::string base = l.expr;
        for (char& c : base)
            if (!std::isalnum(static_cast<u8>(c)) && c != '_') c = '_';
        for (u32 i = 0; i < n && i < 64; ++i) names.push_back(n > 1 ? base + "_" + std::to_string(i) : base);
    }
    auto numbers = [&](const std::map<u64, std::string>& got) {
        LiveSample s;
        for (const State::LiveVar& l : u.live) {
            if (!l.resolved) continue;
            const u32 n = std::min<u32>(l.type.elem ? l.type.count : 1, 64);
            std::vector<double> v;
            for (const auto& [a, b] : got)
                if (l.addr >= a && l.addr + l.size <= a + b.size()) v = live_numbers(l.type, std::string_view(b).substr(static_cast<size_t>(l.addr - a), l.size));
            v.resize(n, std::nan(""));
            s.v.insert(s.v.end(), v.begin(), v.end());
        }
        return s;
    };
    auto row = [&](const LiveSample& s, std::vector<std::pair<std::string, double>>* out) {
        out->clear();
        for (size_t i = 0; i < s.v.size() && i < names.size(); ++i)
            if (!std::isnan(s.v[i])) out->emplace_back(names[i], s.v[i]);
    };
    std::vector<std::pair<std::string, double>> vals;
    bool made = false;
    for (const auto& [ns, got] : samples) {
        LiveSample s = numbers(got);
        s.ns = ns;
        ++u.live_samples;
        if (!u.live_scope) {
            row(s, &vals);
            if (!vals.empty()) u.live_plot->values(vals, ns);
            continue;
        }
        if (channel < 0) continue;  // (its expression is not watched, or not known yet)
        if (static_cast<u32>(channel) != u.live_scope->trigger().channel) {
            LiveTrigger t = u.live_scope->trigger();
            t.channel = static_cast<u32>(channel);
            u.live_scope = std::make_unique<LiveScope>(t);
        }
        if (!u.live_scope->take(s)) continue;
        const std::vector<LiveSample>& cap = u.live_scope->capture();
        u.live_plot->restart();
        for (size_t i = 0; i < cap.size(); ++i) {
            row(cap[i], &vals);
            vals.emplace_back("trigger", i >= u.live_scope->trigger_at() ? 1.0 : 0.0);
            u.live_plot->values(vals, cap[i].ns);
        }
        made = true;
    }
    if (u.live_plot->take_written()) host_.plot_changed(u.live_plot->path());
    if (made && u.live_scope && u.live_scope->state() == LiveScope::kDone) host_.notify("The live watch's single capture is made (r arms it again)");
    if (made) debug_live_refill();
}

// "Plot the live watch": its values to a VCD in blit's cache, a wave tab
// beside it following; asked again, the plotting stops (the plot stays).
void Debugger::debug_live_plot() {
    State& u = *s_;
    if (u.live_plot) {
        const std::string path = u.live_plot->path();
        u.live_plot.reset();
        u.live_scope.reset();
        if (u.live_poller) u.live_poller->scope = false;
        debug_live_refill();
        return host_.notify("No longer plotting the live watch (the plot stays as it is)");
    }
    if (u.live.empty()) return host_.notify("Nothing is watched live: a in the live watch adds an expression", 1);
    std::string dir = cache_dir();
    if (dir.empty()) return host_.notify("No folder to keep the plot in (no HOME)", 1);
    dir += "/numbers";
    std::string why;
    if (!fs_mkdirs(dir, &why)) return host_.notify("Cannot make " + dir + ": " + why, 1);
    static u32 made = 0;
    std::string path = dir + "/live watch.vcd";
    if (fs_kind(path) != 0) path = dir + "/live watch " + std::to_string(::getpid()) + "-" + std::to_string(++made) + ".vcd";
    auto plot = std::make_shared<StreamPlot>(path, "live");
    if (!plot->error().empty()) return host_.notify(plot->error(), 1);
    u.live_plot = std::move(plot);
    u.live_samples = 0;
    u.live_scope = u.live_trig.mode == LiveTrigger::kRoll ? nullptr : std::make_unique<LiveScope>(u.live_trig);
    if (u.live_poller) u.live_poller->scope = true;
    host_.plot_show(path);
    debug_live_refill();
    host_.notify("Plotting the live watch (" + live_trigger_words(u.live_trig) + ")");
}

// "Set the live watch's trigger...": an edge of one of its expressions
// across a level, typed; empty rolls.
void Debugger::debug_live_trigger() {
    State& u = *s_;
    const std::string was = u.live_trig.mode == LiveTrigger::kRoll ? (u.live.empty() ? std::string() : u.live.front().expr + " rises 0")
                                                                   : live_trigger_words(u.live_trig);
    std::string typed = was;
    if (u.live_trig.mode != LiveTrigger::kRoll) {
        char level[32];
        std::snprintf(level, sizeof level, "%g", u.live_trig.level);
        typed = u.live_trig.expr + (u.live_trig.edge == LiveTrigger::kRising ? " rises " : u.live_trig.edge == LiveTrigger::kFalling ? " falls " : " crosses ") + level +
                " pre " + std::to_string(u.live_trig.pre) + " post " + std::to_string(u.live_trig.post) + (u.live_trig.mode == LiveTrigger::kSingle ? " single" : "");
    }
    host_.ask(Host::kText, "Trigger: EXPR rises|falls|crosses LEVEL [pre N] [post N] [single] (empty: rolling)", typed, [this](const std::string& t) {
        State& v = *s_;
        LiveTrigger tr;
        std::string why;
        if (!live_trigger_parse(t, &tr, &why)) return host_.notify("Not a trigger: " + why, 1);
        if (tr.mode != LiveTrigger::kRoll && std::ranges::none_of(v.live, [&](const State::LiveVar& l) { return l.expr == tr.expr; }))
            return host_.notify(tr.expr + " is not watched live: add it first (a)", 1);
        v.live_trig = tr;
        if (v.live_plot) v.live_scope = tr.mode == LiveTrigger::kRoll ? nullptr : std::make_unique<LiveScope>(tr);
        debug_live_refill();
        host_.notify("The live watch's trigger: " + live_trigger_words(tr));
    });
}

void Debugger::debug_live_rearm() {
    State& u = *s_;
    if (!u.live_scope) return host_.notify(u.live_plot ? "The plot rolls: there is no trigger to arm (t sets one)" : "The live watch is not plotted (p plots it)");
    u.live_scope->arm();
    debug_live_refill();
    host_.notify("Armed: " + live_trigger_words(u.live_trig));
}

std::string Debugger::debug_live_scope_dump() {
    State& u = *s_;
    if (!u.live_plot) return "not plotted";
    std::string out = live_trigger_words(u.live_trig) + " \xC2\xB7 " + std::to_string(u.live_samples) + " samples";
    if (u.live_scope) out += std::string(" \xC2\xB7 ") + (u.live_scope->state() == LiveScope::kDone ? "held" : u.live_scope->state() == LiveScope::kTriggered ? "triggered" : "armed") +
                             " \xC2\xB7 " + std::to_string(u.live_scope->captures()) + " captures";
    return out;
}

void Debugger::debug_live_fill(i64 at) {
    State& u = *s_;
    if (!u.live_doc || !host_.editor_of(u.live_doc)) {
        u.live_doc = 0;
        return;
    }
    Runs out;
    u.live_lines.clear();
    u.live_state = static_cast<int>(u.state);
    std::string head = "Live watch";
    if (u.live_poller) head += " \xC2\xB7 " + std::to_string(u.live_hz) + " Hz \xC2\xB7 " + (u.live_kind == "openocd" ? "OpenOCD's Tcl port" : "QEMU's QMP");
    head += u.state == State::kIdle ? " \xC2\xB7 no session (F5 starts one)" : u.state == State::kStopped ? " \xC2\xB7 stopped" : u.state == State::kRunning ? " \xC2\xB7 running" : "";
    if (u.live_hex) head += " \xC2\xB7 hex";
    if (u.live_plot) head += " \xC2\xB7 plotted: " + debug_live_scope_dump();
    else if (u.live_trig.mode != LiveTrigger::kRoll) head += " \xC2\xB7 trigger: " + live_trigger_words(u.live_trig);
    out.add(head + "\n", 4);
    u.live_lines.push_back(-1);
    if (!u.live_why.empty() || (u.state != State::kIdle && u.board && !u.live_poller && !u.live.empty())) {
        out.add((!u.live_why.empty() ? u.live_why : std::string("Read live from the next session on (this one was started with nothing to watch live)")) + "\n", 4);
        u.live_lines.push_back(-1);
    }
    size_t width = 0;
    for (const State::LiveVar& l : u.live) width = std::max(width, l.expr.size());
    for (size_t i = 0; i < u.live.size(); ++i) {
        const State::LiveVar& l = u.live[i];
        out.add(l.expr + std::string(width - l.expr.size(), ' ') + "  = ", 0);
        if (l.resolved && !l.bytes.empty()) {
            out.add(live_format(l.type, l.bytes, u.live_hex), l.changed ? 3 : 0);
            char a[32];
            std::snprintf(a, sizeof a, "  0x%08llx", static_cast<unsigned long long>(l.addr));
            out.add("  " + l.type.shown + a + "\n", 4);
        } else if (l.resolved) {
            out.add(u.live_poller ? "\xE2\x80\xA6" : "(read while a session runs)", 4);
            out.add("  " + l.type.shown + "\n", 4);
        } else {
            out.add(!l.why.empty() ? l.why : u.state == State::kStopped ? std::string("\xE2\x80\xA6") : std::string("(its address at the next stop)"), 4);
            out.add("\n", 4);
        }
        u.live_lines.push_back(static_cast<i32>(i));
    }
    if (u.live.empty()) {
        out.add("a adds an expression (a global's or a static's) \xC2\xB7 p plots them, t sets a trigger\n", 4);
        u.live_lines.push_back(-1);
    }
    host_.tab_fill(u.live_doc, std::move(out.text), std::move(out.off), std::move(out.style), at, 0, false);
}

void Debugger::debug_live_refill() {
    State& u = *s_;
    if (!u.live_doc) return;
    const Editor* ed = host_.editor_of(u.live_doc);
    debug_live_fill(ed ? static_cast<i64>(ed->buf.line_of(ed->cursor())) : 0);
}

// The tab's keys: a (an expression added), Enter (one changed), d and
// Delete (one taken away), h (hex or not), + and - (the rate: 1 to 50 Hz).
bool Debugger::debug_live_key(const SDL_KeyboardEvent& k) {
    const Front f = host_.front();
    State& u = *s_;
    if (!u.live_doc || f.doc != u.live_doc) return false;
    if (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
    const bool shift = k.mod & SDL_KMOD_SHIFT;
    const bool letters = !host_.modal() || host_.vim_normal_idle();
    const u64 line = f.ed->buf.line_of(f.ed->cursor());
    const i32 at = line < u.live_lines.size() ? u.live_lines[line] : -1;
    static constexpr int kRates[] = {1, 2, 5, 10, 20, 50, 100, 200, 500, 1000};
    if ((k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) && !shift) {
        if (at < 0) {
            debug_live_add();
            return true;
        }
        const std::string was = u.live[static_cast<size_t>(at)].expr;
        host_.ask(Host::kText, "Watch live (a global or a static)", was, [this, was](const std::string& t) {
            State& v = *s_;
            const std::string e = trimmed(t);
            for (size_t i = 0; i < v.live.size(); ++i)
                if (v.live[i].expr == was) {
                    if (e.empty()) v.live.erase(v.live.begin() + static_cast<std::ptrdiff_t>(i));
                    else v.live[i] = {}, v.live[i].expr = e;
                    break;
                }
            debug_live_spans();
            debug_live_refill();
            debug_live_resolve();
        });
        return true;
    }
    if ((k.key == SDLK_DELETE && !shift) || (letters && k.key == SDLK_D && !shift)) {
        if (at >= 0) {
            u.live.erase(u.live.begin() + at);
            debug_live_spans();
            debug_live_refill();
        }
        return true;
    }
    if (!letters) return false;
    if (k.key == SDLK_A && !shift) return debug_live_add(), true;
    if (k.key == SDLK_P && !shift) return debug_live_plot(), true;
    if (k.key == SDLK_T && !shift) return debug_live_trigger(), true;
    if (k.key == SDLK_R && !shift) return debug_live_rearm(), true;
    if (k.key == SDLK_H && !shift) {
        u.live_hex = !u.live_hex;
        debug_live_refill();
        return true;
    }
    const bool up = (k.key == SDLK_EQUALS && shift) || k.key == SDLK_PLUS || k.key == SDLK_KP_PLUS, down = (k.key == SDLK_MINUS && !shift) || k.key == SDLK_KP_MINUS;
    if (up || down) {
        size_t r = 0;
        while (r + 1 < std::size(kRates) && kRates[r] < u.live_hz) ++r;
        if (up && r + 1 < std::size(kRates)) ++r;
        if (down && r > 0) --r;
        u.live_hz = kRates[r];
        if (u.live_poller) u.live_poller->hz = u.live_hz;
        debug_live_refill();
        return true;
    }
    return false;
}

std::string Debugger::debug_live_dump() {
    State& u = *s_;
    const Editor* ed = u.live_doc ? host_.editor_of(u.live_doc) : nullptr;
    if (!ed) return "no live watch tab";
    std::string out = ed->buf.text(0, ed->buf.size());
    for (char& c : out)
        if (c == '\n') c = '|';
    return out;
}

void Debugger::debug_all_threads(std::function<void(std::vector<HungThread>, const std::string&)> done) {
    State& u = *s_;
    if (!u.dap || u.state != State::kStopped) return done({}, "the program is not paused");
    struct Job {
        std::vector<HungThread> threads;
        size_t waiting = 0;
        std::function<void(std::vector<HungThread>, const std::string&)> done;
    };
    auto job = std::make_shared<Job>();
    job->done = std::move(done);
    auto finish = [job] {
        if (--job->waiting == 0) job->done(std::move(job->threads), {});
    };
    u.dap->request("threads", "{}", [this, job, finish](const Dap::Message& r) {
        State& v = *s_;
        if (!r.success || !v.dap) return job->done({}, "the debugger did not list its threads");
        for (json::Value t : r.body()["threads"]) {
            HungThread h;
            h.id = t["id"].integer();
            h.name = std::string(t["name"].str());
            h.lwp = v.gdb ? 0 : h.id;  // (lldb's ids are the system's)
            job->threads.push_back(std::move(h));
        }
        if (job->threads.empty()) return job->done({}, "the program has no threads");
        job->waiting = 1;  // (released at the end, so that answers to come are waited for)
        if (v.gdb) {
            ++job->waiting;
            v.dap->request("evaluate", "{\"expression\":\"info threads\",\"context\":\"repl\"}", [job, finish](const Dap::Message& m) {
                if (m.success) {
                    const auto ids = gdb_thread_ids(m.body()["result"].str());
                    for (HungThread& h : job->threads)
                        if (const auto it = ids.find(h.id); it != ids.end()) h.lwp = it->second;
                }
                finish();
            });
        }
        for (size_t i = 0; i < job->threads.size(); ++i) {
            ++job->waiting;
            v.dap->request("stackTrace", "{\"threadId\":" + std::to_string(job->threads[i].id) + ",\"startFrame\":0,\"levels\":64}", [this, job, finish, i](const Dap::Message& m) {
                State& w = *s_;
                HungThread& h = job->threads[i];
                if (m.success)
                    for (json::Value f : m.body()["stackFrames"]) {
                        const bool own = f["source"]["sourceReference"].integer() == 0;
                        h.frames.push_back({std::string(f["name"].str()), own ? w.here(f["source"]["path"].str()) : std::string(), static_cast<u32>(f["line"].integer()), f["id"].integer()});
                    }
                // (Waiting in a lock: the mutex and its holder asked of the frame that has them.)
                if (const auto ask = hung_lock_ask(h.frames); ask && w.dap) {
                    const i64 frame = h.frames[ask->frame].id;
                    auto eval = [&w, frame](const std::string& e, std::function<void(const Dap::Message&)> then) {
                        w.dap->request("evaluate", "{\"expression\":" + json::quoted(e) + ",\"frameId\":" + std::to_string(frame) + ",\"context\":\"watch\"}", std::move(then));
                    };
                    job->waiting += 2;
                    eval(ask->address, [job, finish, i](const Dap::Message& a) {
                        if (a.success) {
                            std::string said(a.body()["result"].str());
                            const size_t x = said.find("0x");
                            if (x != std::string::npos) said = said.substr(x, said.find_first_of(" >)", x) == std::string::npos ? std::string::npos : said.find_first_of(" >)", x) - x);
                            job->threads[i].mutex = said;
                        }
                        finish();
                    });
                    eval(ask->owner, [job, finish, i](const Dap::Message& o) {
                        if (o.success) job->threads[i].owner_lwp = std::atoll(std::string(o.body()["result"].str()).c_str());
                        finish();
                    });
                }
                finish();
            });
        }
        finish();
    });
}

}  // namespace blit


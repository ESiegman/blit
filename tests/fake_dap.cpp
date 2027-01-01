// A debug adapter with predictable answers, for tests/drive/debug.py: it debugs
// nothing, it says what the adapters blit meets would say. tests/drive/debug.py
// puts it in front of blit as the machine's debugger (an xcrun and a gdb of
// its own first on the PATH, which start it).
//
//   blit_fakedap
//
// Every request it is sent is written, a line each ("command arguments"), to
// the file $BLIT_FAKE_DAP_LOG names, where it names one; and every answer to
// a request of its own ("answer:command success body"). What it does:
//   initialize    says it can restart a session where $BLIT_FAKE_DAP_RESTART
//                 is set (as lldb-dap does not)
//   launch        a program that is not there is refused as lldb-dap refuses
//                 it: no message, the reason in body.error.format (with a
//                 {path} in it, filled in from its variables); else the
//                 program "runs": it prints a line coloured with escape
//                 sequences (the first one cut in two, between two output
//                 events), and stops at once, in its own file's first line
//                 (a program with "raise" in it raises an exception at once:
//                 where the exceptions uncaught or raised are stopped at, it
//                 stops there, reason "exception"; else what it raised is
//                 printed to stderr, and it ends with code 1)
//                 Asked to run it in a terminal (lldb-dap's runInTerminal,
//                 or console "integratedTerminal"), it asks blit to
//                 (runInTerminal: a shell that says where it is and its
//                 $FAKE_TERM, then echoes a line read), as lldb-dap and
//                 debugpy ask
//                 (a module launched, as debugpy launches pytest: the file
//                 its first argument names, as pytest names a test)
//   attach        stops at once, in a frame with no source
//   setBreakpoints
//                 each with an id of its own (the same for the same line
//                 asked for again); one on a blank line is put on the next
//                 line that is not, as lldb-dap puts it (on the next with
//                 code); one in a file other than the program's is not
//                 verified, no message (lldb-dap's answer for a library not
//                 loaded yet), until the program goes on (continue): then a
//                 breakpoint event says it is, as lldb-dap's does once the
//                 library loads. As gdb would (from gdb's source, its DAP
//                 breakpoint.py: there is no gdb here): one in a file that
//                 is not there is "pending", and one whose condition names
//                 `nope` "failed", with gdb's message for a name it does not
//                 know
//   threads, stackTrace, scopes, variables
//                 one thread, one frame, the Locals of two variables (df, total)
//   evaluate      "<the expression>"; "break N" makes a breakpoint on line N of
//                 the program and "delete ID" takes one away, each said in a
//                 breakpoint event (new, removed), as gdb's console commands
//                 are
//   initialize    says it can (among the rest) stop at debugpy's exceptions:
//                 raised, uncaught (by default) and userUnhandled, each with a
//                 condition; with no default where BLIT_FAKE_DAP_NODEFAULTS is set
//   threads, stackTrace, scopes, variables
//                 one thread, one frame, the Locals of two variables (df, total);
//                 df evaluated has members (shape, and columns, which has its own)
//   evaluate      "<the expression>"; in the "repl" context, df is a value with
//                 members and nope is refused (Python's traceback for a name it has not)
//   exceptionInfo debugpy's account of a ValueError raised, with its stack
//                 trace and the KeyError it was raised while handling
//   restart       says "restarted", and stops again
//   (BLIT_FAKE_DAP_CONDFAIL=lldb or gdb: before its first stop, that
//   debugger's words for a breakpoint's condition it could not evaluate)
// (With $BLIT_FAKE_DAP_PROMPT set, it writes that once configured, with no
// newline after it: a program's prompt, waiting for what is typed.)
//   evaluate      "<the expression>" (cells: 1000, and 4000 where the process
//                 attached to is MPI rank 1; one that starts with "fail" fails, as
//                 lldb-dap 21 answers an expression before the program has stopped;
//                 one that starts with "late" is 7, said two seconds after)
//   completions   the words of a fixed list that start with the word before
//                 the column, each to take that word's place; its start
//                 counted from 0 whatever the client asked for, as debugpy
//                 counts it
//   continue, next, stepIn, stepOut
//                 stops again where it was (as gdb, stepOut is refused, as
//                 gdb refuses it in the outermost frame, and nothing stops)
// With $BLIT_FAKE_DAP_BIG set, the Locals have a vector of 250 elements
// first (big: its indexedVariables, its elements [i] = i*i, as many as
// asked for, all of them where no count is given). With $BLIT_FAKE_DAP_DEEP
// set to a number, the stack is that deep (as many frames as asked for,
// and totalFrames).
//   disconnect    answered, and it ends
// With $BLIT_FAKE_DAP_WAVES set to a number, it is rocgdb debugging a HIP
// program: it says so on its error stream as blit's start of rocgdb does;
// three threads of the program's own and that many of the GPU's waves (with
// no names: their names are `info threads`'s, which evaluate answers as
// rocgdb's manual shows it, there being no rocgdb here); and it stops in the
// wave halfway along, in the kernel's frame.
// Where BLIT_FAKE_DAP_GDB is set it says first, on its error stream, what
// blit's script for the machine's debugger says when it starts gdb (blit
// then takes it for gdb: its "monitor" lines, its hit counts).
// With $BLIT_FAKE_DAP_MEMORY set it reads memory (each byte its address's
// low one; none from 0x90000000 on), writes it, and disassembles
// (instructions of 4 bytes, "insn ADDRESS"), its frames at 0x1000 and on, 256
// apart. A file's name there, of lines "0x40020000 00a8...": those bytes at
// those addresses, in place of the low ones (read again each time).
// $BLIT_FAKE_DAP_CPP: the C++ exceptions' filters too (cpp_throw, cpp_catch).
// $BLIT_FAKE_DAP_SLOWGPU: a wave's $exec, that many milliseconds after.
// $BLIT_FAKE_DAP_CORTEX: a Cortex-M's registers beside the Locals.
// $BLIT_FAKE_DAP_VALUE: total's value, in place of 1.
// $BLIT_FAKE_DAP_SLOWVARS: df's members (or columns') said so many
// milliseconds after they are asked for.
// "die N" evaluated: not answered; N milliseconds after, it says "the
// debugger broke" on its error stream and is gone. "watch ...": gdb's
// watchpoint, numbered from 20.
// "reverse-..." evaluated stops again, as gdb's in a recording; the hits of a
// logpoint gone over one are two, of 3 and 4.
// $BLIT_FAKE_DAP_MIXED=own: the native side, asked to pause, stops at a
// breakpoint of its own first.
//
// (debugpy's filters, its exception stop, its exceptionInfo and its refusal
// are as debugpy 1.8.22 answers, but for the exception inside the one raised
// (innerException: the protocol's, which debugpy did not give for this) and
// a condition on each filter (lldb-dap's way: supportsCondition, and
// supportsExceptionFilterOptions, which debugpy does not say). The rest is
// as lldb-dap and gdb answer.)
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "base64.hpp"
#include "json.hpp"

using namespace blit;
using json::Value;

namespace {

long seq = 1;
std::string program;  // what was launched ("": attached)
long waves = 0;       // the GPU's waves, as rocgdb has them ($BLIT_FAKE_DAP_WAVES)
long stop_thread = 1;  // the thread that stops
constexpr long kOwnThreads = 3;  // (the waves' ids are after these)
// Breakpoints: the id of each (file, line asked for), and those not verified
// until the program goes on (a library's, loaded then): id and line.
std::map<std::pair<std::string, long>, long> break_ids;
long next_break_id = 1;
std::map<std::string, std::vector<std::pair<long, long>>> loads_later;  // (by file)
bool raises = false;    // (and it raises an exception)
bool catching = false;  // the exceptions uncaught or raised are stopped at
bool gdb = false;       // as gdb (BLIT_FAKE_DAP_GDB)
bool early = false;     // "initialized" said as soon as it is, as gdb has it (BLIT_FAKE_DAP_EARLY, or as gdb)
bool refused_pause = false;  // the first pause refused already (BLIT_FAKE_DAP_LATE)
i64 attached = 0;       // the process an attach named
long attach_seq = -1;   // (as gdb, its attach not answered yet)
// Python and native together (BLIT_FAKE_DAP_MIXED): as debugpy, a .py
// program's process is 4242, its thread's system id 4242 and its Python
// 3.12; as the native debugger attached to 4242, that thread's stack is the
// interpreter's, with an extension's C between two of the Python frames.
// Attached, it stops once (its attach) and then only when paused.
bool mixed = false, py_side = false, native_side = false;

std::string py_frames() {
    std::string f = "{\"stackFrames\":[";
    const char* names[] = {"helper", "cb", "run", "<module>"};
    const int lines[] = {4, 7, 10, 12};
    for (int i = 0; i < 4; ++i) {
        f += std::string(i ? "," : "") + "{\"id\":" + std::to_string(i + 1) + ",\"name\":\"" + names[i] + "\",\"line\":" + std::to_string(lines[i]) + ",\"column\":1,\"source\":{\"path\":";
        json::quote(f, program);
        f += "}}";
    }
    return f + "],\"totalFrames\":4}";
}

std::string native_frames() {
    // (Inner first: debugpy's wait, its tracing's call, the user's Python
    // calling into ext.c's call_back, which calls back into Python.)
    const char* names[] = {"futex_wait", "PyThread_acquire_lock_timed", "_PyEval_EvalFrameDefault", "call_trampoline", "_PyEval_EvalFrameDefault", "_PyObject_Call",
                           "call_back", "cfunction_call", "_PyEval_EvalFrameDefault", "PyEval_EvalCode", "run_mod", "Py_RunMain", "main"};
    std::string f = "{\"stackFrames\":[";
    for (int i = 0; i < 13; ++i) {
        f += std::string(i ? "," : "") + "{\"id\":" + std::to_string(100 + i) + ",\"name\":\"" + names[i] + "\",\"line\":" + (i == 6 ? "12" : "0") + ",\"column\":1";
        if (i == 6) f += R"(,"source":{"path":"/src/ext.c"})";
        f += "}";
    }
    return f + "],\"totalFrames\":13}";
}

bool read_message(std::string* body) {
    size_t length = 0;
    char line[256];
    for (;;) {
        if (!std::fgets(line, sizeof line, stdin)) return false;
        if (!std::strcmp(line, "\r\n")) break;
        if (!strncasecmp(line, "Content-Length:", 15)) length = std::strtoull(line + 15, nullptr, 10);
    }
    body->resize(length);
    return std::fread(body->data(), 1, length, stdin) == length;
}

void send(const std::string& body) {
    std::printf("Content-Length: %zu\r\n\r\n", body.size());
    std::fwrite(body.data(), 1, body.size(), stdout);
    std::fflush(stdout);
}

void respond(const Value& request, bool success, const std::string& body = "{}") {
    std::string m = "{\"seq\":" + std::to_string(seq++) + ",\"type\":\"response\",\"request_seq\":" + std::to_string(request["seq"].integer()) + ",\"command\":";
    json::quote(m, request["command"].str());
    m += std::string(",\"success\":") + (success ? "true" : "false") + ",\"body\":" + body + "}";
    send(m);
}

void event(std::string_view name, const std::string& body = "{}") {
    std::string m = "{\"seq\":" + std::to_string(seq++) + ",\"type\":\"event\",\"event\":";
    json::quote(m, name);
    send(m + ",\"body\":" + body + "}");
}

void output(std::string_view text, std::string_view category = "stdout") {
    std::string b = "{\"category\":";
    json::quote(b, category);
    b += ",\"output\":";
    json::quote(b, text);
    event("output", b + "}");
}

// (A breakpoint's stop says which, as lldb-dap 23 says it: "text" and
// "description" both its number.)
void stopped(std::string_view reason) {
    std::string b = "{\"reason\":";
    json::quote(b, reason);
    if (reason == "breakpoint") b += R"(,"description":"breakpoint 1.1","text":"breakpoint 1.1","hitBreakpointIds":[1])";
    event("stopped", b + ",\"threadId\":" + std::to_string(stop_thread) + ",\"allThreadsStopped\":true}");
}

void log(std::string_view command, const Value& arguments) {
    const char* file = std::getenv("BLIT_FAKE_DAP_LOG");
    if (!file || !*file) return;
    std::string line(command);
    line += ' ';
    json::dump(line, arguments);
    if (FILE* f = std::fopen(file, "a")) {
        std::fprintf(f, "%s\n", line.c_str());
        std::fclose(f);
    }
}

// The completions of the word before `column` (from 1) in `text`.
std::string completions(std::string_view text, i64 column) {
    const size_t end = std::min<size_t>(static_cast<size_t>(std::max<i64>(1, column) - 1), text.size());
    size_t start = end;
    while (start > 0 && (std::isalnum(static_cast<unsigned char>(text[start - 1])) || text[start - 1] == '_')) --start;
    const std::string_view word = text.substr(start, end - start);
    std::string out = "{\"targets\":[";
    bool first = true;
    for (const char* w : {"describe", "dtypes", "shape", "total"}) {
        if (!std::string_view(w).starts_with(word)) continue;
        out += std::string(first ? "" : ",") + "{\"label\":\"" + w + "\",\"text\":\"" + w + "\",\"start\":" + std::to_string(start) + ",\"length\":" + std::to_string(word.size()) + "}";
        first = false;
    }
    return out + "]}";
}

// The threads, and what rocgdb's `info threads` says of them: wave n is
// the (n % 4)th of work-group (n / 4, 0, 0), all at vadd.hip:9 but the
// last eight (vadd.hip:12, and another dispatch's scale.hip:3).
std::string threads() {
    if (!waves) return R"({"threads":[{"id":1,"name":"main"}]})";
    std::string out = "{\"threads\":[";
    for (long id = 1; id <= kOwnThreads; ++id) out += std::string(id > 1 ? "," : "") + "{\"id\":" + std::to_string(id) + ",\"name\":\"vadd\"}";
    for (long n = 0; n < waves; ++n) out += ",{\"id\":" + std::to_string(kOwnThreads + 1 + n) + "}";
    return out + "]}";
}

long shown_thread = 0, lane = 0;
bool wave64 = false;  // (BLIT_FAKE_DAP_WAVE64: an MI300X's, whose $exec all on is all 64 bits)

// What rocgdb prints for a command about the GPU ("-": not one of those).
std::string gpu_command(const std::string& e) {
    const long n = shown_thread - kOwnThreads - 1;
    const bool partial = n >= 0 && n / 4 == (waves - 1) / 4;
    const unsigned long long exec = partial ? 0xff : wave64 ? ~0ull : 0xffffffffull;
    char b[256];
    if (e == "p/x $exec") return std::snprintf(b, sizeof b, "$1 = 0x%llx", exec), b;
    if (e == "p $_lane_count") return wave64 ? "$2 = 64" : "$2 = 32";
    if (e == "p $_lane") return "$3 = " + std::to_string(lane);
    if (e.starts_with("lane ")) {
        lane = std::atol(e.c_str() + 5);
        return std::snprintf(b, sizeof b, "[Switching to thread %ld, lane %ld]", shown_thread, lane), b;
    }
    // (x/Nxb in an address space: 64 KiB of local memory, each byte its
    // address's low byte; private_lane's the lane's number. Past the end,
    // gdb's "Cannot access memory".)
    if (e.starts_with("x/") && e.find('#') != std::string::npos) {
        const long count = std::atol(e.c_str() + 2);
        const size_t sp = e.find(' '), hash = e.find('#');
        const std::string space = e.substr(sp + 1, hash - sp - 1);
        const unsigned long long addr = std::strtoull(e.c_str() + hash + 1, nullptr, 16);
        std::string out;
        for (long i = 0; i < count; i += 8) {
            if (addr + i >= 0x10000) {
                std::snprintf(b, sizeof b, "Cannot access memory at address %s#0x%llx\n", space.c_str(), addr + i);
                return out + b;
            }
            std::snprintf(b, sizeof b, "%s#0x%llx:", space.c_str(), addr + i);
            out += b;
            for (long j = 0; j < 8; ++j) {
                std::snprintf(b, sizeof b, "\t0x%02llx", space == "private_lane" ? static_cast<unsigned long long>(lane) : (addr + i + j) & 0xff);
                out += b;
            }
            out += "\n";
        }
        return out;
    }
    if (e == "info registers vector") {
        std::string out = "v0             {";
        for (int l = 0; l < 32; ++l) {
            std::snprintf(b, sizeof b, "%s0x%x", l ? ", " : "", l);
            out += b;
        }
        return out + "}\nv1             {0xc8 <repeats 32 times>}\nv2             {0x3f800000 <repeats 16 times>, 0x40000000 <repeats 16 times>}\n";
    }
    if (e == "info dispatches")
        return "  Id   Target Id                      Grid      Workgroup Fence   Kernel Function \n* 1    AMDGPU Dispatch 1:1:1 (PKID 3) [256,1,1] [64,1,1]  B|As|Rs vadd(float*, float const*, int) \n"
               "  2    AMDGPU Dispatch 1:1:2 (PKID 4) [64,1,1] [64,1,1]  B|As|Rs scale(float*, int) \n";
    if (e == "info agents") return "  Id State Target Id                  Architecture Device Name           Cores Threads Location \n* 1  A     AMDGPU Agent (GPUID 21292) gfx1100      AMD Radeon RX 7900 XT 168   2688    0000:03:00.0 \n";
    if (e == "info queues") return "  Id   Target Id                Type         Read   Write  Size     Address            \n* 1    AMDGPU Queue 1:1 (QID 1) HSA          3      6      1048576  0x00007fffe4400000 \n";
    return "-";
}

std::string info_threads() {
    std::string out = "  Id   Target Id                                    Frame \n";
    char line[256];
    for (long id = 1; id <= kOwnThreads; ++id) {
        std::snprintf(line, sizeof line, "%c %-4ld Thread 0x7ffff%04lx (LWP %ld) \"vadd\" 0x00007ffff7108d2b in ioctl () from /lib/x86_64-linux-gnu/libc.so.6\n", id == stop_thread ? '*' : ' ', id, id * 4096, 3262 + id);
        out += line;
    }
    for (long n = 0; n < waves; ++n) {
        const long id = kOwnThreads + 1 + n;
        // (The last eight elsewhere: four diverged to line 12, four of another dispatch's kernel.)
        const bool other = n >= waves - 4, diverged = !other && n >= waves - 8;
        std::snprintf(line, sizeof line, "%c %-4ld AMDGPU Wave 1:1:%d:%ld (%ld,0,0)/%ld \"%s\" %s (a=0x7ffff5000000, n=1024) at %s\n", id == stop_thread ? '*' : ' ', id, other ? 2 : 1, n + 1, n / 4, n % 4,
                      other ? "scale" : "vadd", other ? "scale" : "vadd", other ? "scale.hip:3" : diverged ? "vadd.hip:12" : "vadd.hip:9");
        out += line;
    }
    return out;
}

// A file's lines (none if it cannot be read).
std::vector<std::string> lines_of(const std::string& path) {
    std::vector<std::string> out;
    FILE* f = std::fopen(path.c_str(), "r");
    if (!f) return out;
    std::string line;
    for (int c; (c = std::fgetc(f)) != EOF;) {
        if (c != '\n') line += static_cast<char>(c);
        else out.push_back(line), line.clear();
    }
    if (!line.empty()) out.push_back(line);
    std::fclose(f);
    return out;
}

// The answer to a file's breakpoints.
std::string set_breakpoints(const Value& a) {
    const std::string path(a["source"]["path"].str());
    const std::vector<std::string> lines = lines_of(path);
    loads_later.erase(path);
    std::string b = "{\"breakpoints\":[";
    for (size_t i = 0; i < a["breakpoints"].size(); ++i) {
        long line = a["breakpoints"].at(i)["line"].integer();
        auto [it, fresh] = break_ids.try_emplace({path, line}, next_break_id);
        if (fresh) ++next_break_id;
        const std::string id = "{\"id\":" + std::to_string(it->second);
        b += i ? "," : "";
        if (a["breakpoints"].at(i)["condition"].str().find("nope") != std::string_view::npos) {
            b += id + R"(,"verified":false,"reason":"failed","message":"No symbol \"nope\" in current context."})";
        } else if (lines.empty()) {
            b += id + R"(,"verified":false,"reason":"pending"})";
        } else if (!program.empty() && path != program) {
            b += id + ",\"verified\":false,\"line\":" + std::to_string(line) + "}";
            loads_later[path].emplace_back(it->second, line);
        } else {
            while (line < static_cast<long>(lines.size()) && lines[static_cast<size_t>(line - 1)].find_first_not_of(" \t") == std::string::npos) ++line;
            b += id + ",\"verified\":true,\"line\":" + std::to_string(line) + "}";
        }
    }
    return b + "]}";
}

}  // namespace

// What debugpy says of the ValueError the program raised (its stack trace, and the KeyError it was handling).
std::string exception_info() {
    std::string where = "  File ";
    json::quote(where, program);
    where += ", line 1, in <module>\n";
    std::string b = R"({"exceptionId":"ValueError","description":"bad value","breakMode":"unhandled","details":{"message":"bad value","typeName":"ValueError","fullTypeName":"builtins.ValueError","stackTrace":)";
    json::quote(b, where + "    raise ValueError(\"bad value\")\nValueError: bad value\n");
    b += R"(,"innerException":[{"message":"'k'","typeName":"KeyError","fullTypeName":"builtins.KeyError","stackTrace":)";
    json::quote(b, where + "    d[\"k\"]\n");
    return b + "}]}}";
}

// The rank an MPI launcher gave a process, by its environment (Linux's /proc; -1: none).
int mpi_rank(i64 pid) {
    std::string env;
    if (FILE* f = std::fopen(("/proc/" + std::to_string(pid) + "/environ").c_str(), "rb")) {
        for (int c = std::fgetc(f); c != EOF; c = std::fgetc(f)) env += static_cast<char>(c);
        std::fclose(f);
    }
    for (const std::string_view name : {"OMPI_COMM_WORLD_RANK=", "PMIX_RANK="})
        if (const size_t at = env.find(name); at != std::string::npos) return std::atoi(env.c_str() + at + name.size());
    return -1;
}

// The bytes a file says are in memory, over those of `bytes` (from `addr`) they are at.
static void memory_of_file(const char* path, u64 addr, std::string* bytes) {
    std::FILE* const f = path && *path == '/' ? std::fopen(path, "r") : nullptr;
    if (!f) return;
    unsigned long long at = 0;
    char hex[512];
    while (std::fscanf(f, "%llx %511s", &at, hex) == 2)
        for (size_t i = 0; hex[2 * i] && hex[2 * i + 1]; ++i) {
            const char two[3] = {hex[2 * i], hex[2 * i + 1], 0};
            if (at + i >= addr && at + i - addr < bytes->size()) (*bytes)[static_cast<size_t>(at + i - addr)] = static_cast<char>(std::strtoul(two, nullptr, 16));
        }
    std::fclose(f);
}

int main(int argc, char** argv) {
    // (What it was started as, its name and its arguments, where BLIT_FAKE_DAP_RAN says.)
    if (const char* ran = std::getenv("BLIT_FAKE_DAP_RAN"); ran && *ran)
        if (FILE* f = std::fopen(ran, "w")) {
            for (int i = 0; i < argc; ++i) std::fprintf(f, "%s%s", i ? " " : "", argv[i]);
            std::fprintf(f, "\n");
            std::fclose(f);
        }
    if (const char* w = std::getenv("BLIT_FAKE_DAP_WAVES"); w && *w) {
        waves = std::atol(w);
        stop_thread = kOwnThreads + 1 + waves / 2;
        std::fprintf(stderr, "blit-debugger: gdb (rocgdb)\n");
        std::fflush(stderr);
    }
    if (const char* w = std::getenv("BLIT_FAKE_DAP_WAVE64"); w && *w) wave64 = true;
    if (const char* g = std::getenv("BLIT_FAKE_DAP_GDB"); g && *g) gdb = true, std::fprintf(stderr, "blit-debugger: gdb\n");
    if (const char* m = std::getenv("BLIT_FAKE_DAP_MIXED"); m && *m) mixed = true;
    if (const char* e = std::getenv("BLIT_FAKE_DAP_EARLY"); gdb || waves || (e && *e)) early = true;
    const bool memory = std::getenv("BLIT_FAKE_DAP_MEMORY") != nullptr, own_stop = mixed && std::string_view(std::getenv("BLIT_FAKE_DAP_MIXED")) == "own";
    long next_watch = 20;
    // (Where a frame is, as a stack trace says it.)
    auto ip = [&](long i) {
        char b[64];
        std::snprintf(b, sizeof b, ",\"instructionPointerReference\":\"0x%lx\"", 0x1000 + i * 0x100);
        return memory ? std::string(b) : std::string();
    };
    const bool defaults = !std::getenv("BLIT_FAKE_DAP_NODEFAULTS");
    std::string body;
    while (read_message(&body)) {
        json::Doc doc;
        if (!doc.parse(body)) continue;
        const Value v = doc.root();
        if (v["type"].str() == "response") {  // (to a request of its own)
            log("answer:" + std::string(v["command"].str()) + (v["success"].boolean() ? " true" : " false"), v["body"]);
            continue;
        }
        if (v["type"].str() != "request") continue;
        const std::string_view command = v["command"].str();
        const Value a = v["arguments"];
        log(command, a);
        if (command == "initialize") {
            std::string filters;
            for (const char* f : {R"("filter":"raised","label":"Raised Exceptions","description":"Break whenever any exception is raised.")",
                                  R"("filter":"uncaught","label":"Uncaught Exceptions","description":"Break when the process is exiting due to unhandled exception.")",
                                  R"("filter":"userUnhandled","label":"User Uncaught Exceptions","description":"Break when exception escapes into library code.")"}) {
                filters += std::string(filters.empty() ? "{" : ",{") + f + ",\"supportsCondition\":true";
                if (defaults) filters += std::string(",\"default\":") + (std::strstr(f, "\"uncaught\"") ? "true" : "false");
                filters += "}";
            }
            if (std::getenv("BLIT_FAKE_DAP_CPP")) filters += R"(,{"filter":"cpp_throw","label":"C++ Throw"},{"filter":"cpp_catch","label":"C++ Catch"})";
            const char* restart = std::getenv("BLIT_FAKE_DAP_RESTART");
            respond(v, true, R"({"supportsConfigurationDoneRequest":true,"supportsCompletionsRequest":true,"supportsFunctionBreakpoints":true,)"
                             R"("supportsExceptionFilterOptions":true,"supportsExceptionInfoRequest":true,"exceptionBreakpointFilters":[)" + filters + "]" +
                                 (memory ? R"(,"supportsReadMemoryRequest":true,"supportsWriteMemoryRequest":true,"supportsDisassembleRequest":true,"supportsInstructionBreakpoints":true)" : "") +
                                 (restart && *restart ? std::string(",\"supportsRestartRequest\":true}") : std::string("}")));
            if (early) event("initialized");
        } else if (command == "restart") {
            respond(v, true);
            output("restarted\n");
            stopped("breakpoint");
        } else if (command == "launch" && (a["runInTerminal"].boolean() || a["console"].str() == "integratedTerminal")) {  // (asked of blit, then launched)
            std::string r = R"({"kind":"integrated","title":"fake","cwd":)";
            json::quote(r, a["cwd"].str());
            r += R"(,"args":["/bin/sh","-c","echo \"in the terminal: $FAKE_TERM in ${PWD##*/}\"; read line; echo \"read: $line\""],"env":{"FAKE_TERM":"yes"}})";
            send("{\"seq\":" + std::to_string(seq++) + ",\"type\":\"request\",\"command\":\"runInTerminal\",\"arguments\":" + r + "}");
            program = std::string(a["program"].str());
            respond(v, true);
            if (!early) event("initialized");
        } else if (command == "launch") {
            // (A module run, as debugpy runs pytest: "its file" is that of the
            // first argument, as pytest names a test, in the folder it runs in.)
            std::string path(a["program"].str());
            if (a["module"].is_string() && path.empty()) {
                const std::string first(a["args"].at(0).str());
                path = std::string(a["cwd"].str()) + "/" + first.substr(0, first.find("::"));
            }
            struct stat st;
            if (::stat(path.c_str(), &st) != 0) {
                std::string why = R"({"error":{"id":1,"format":"'{path}' does not exist","variables":{"path":)";
                json::quote(why, path);
                respond(v, false, why + "},\"showUser\":true}}");
                continue;
            }
            program = path;
            py_side = mixed && path.ends_with(".py");
            // (The debugger's own word as it starts, lldb-dap 23's: "console" output, a line each.)
            if (const char* says = std::getenv("BLIT_FAKE_DAP_SAYS"); says && *says)
                for (std::string_view s = says; !s.empty();) {
                    const size_t bar = std::min(s.find('|'), s.size());
                    output(std::string(s.substr(0, bar)) + "\r\n", "console");
                    s.remove_prefix(std::min(bar + 1, s.size()));
                }
            if (FILE* f = std::fopen(path.c_str(), "r")) {
                char text[4096];
                const size_t n = std::fread(text, 1, sizeof text - 1, f);
                text[n] = 0;
                raises = std::strstr(text, "raise") != nullptr;
                std::fclose(f);
            }
            respond(v, true);
            if (!early) event("initialized");  // (as lldb-dap has it: once there is something to configure)
        } else if (command == "attach" && gdb) {  // (gdb attaches once it is configured, and answers then)
            attach_seq = v["seq"].integer();
            attached = a["pid"].integer();
            if (!early) event("initialized");
        } else if (command == "attach") {
            native_side = mixed && a["pid"].integer() == 4242;
            attached = a["pid"].integer();
            respond(v, true);
            if (!early) event("initialized");
        } else if (command == "setBreakpoints") {
            respond(v, true, set_breakpoints(a));
        } else if (command == "setExceptionBreakpoints") {
            catching = false;
            for (const Value f : a["filters"]) catching |= f.str() == "uncaught" || f.str() == "raised";
            for (const Value f : a["filterOptions"]) catching |= f["filterId"].str() == "uncaught" || f["filterId"].str() == "raised";
            // (A breakpoint each, in order, as gdb answers: its catchpoints, numbered from 7 here.)
            std::string bps;
            for (size_t n = 0; n < a["filters"].size() + a["filterOptions"].size(); ++n) bps += (n ? "," : "") + std::string(R"({"id":)") + std::to_string(7 + n) + R"(,"verified":true})";
            respond(v, true, "{\"breakpoints\":[" + bps + "]}");
        } else if (command == "configurationDone" && native_side) {
            respond(v, true);
            event("stopped", R"({"reason":"entry","threadId":4242,"allThreadsStopped":true})");  // (its attach)
        } else if (command == "configurationDone") {
            respond(v, true);
            if (attach_seq >= 0)
                send("{\"seq\":" + std::to_string(seq++) + ",\"type\":\"response\",\"request_seq\":" + std::to_string(std::exchange(attach_seq, -1)) + ",\"command\":\"attach\",\"success\":true,\"body\":{}}");
            event("process", py_side ? "{\"name\":\"fake\",\"startMethod\":\"launch\",\"systemProcessId\":4242}" : "{\"name\":\"fake\",\"startMethod\":\"launch\"}");
            if (std::getenv("BLIT_FAKE_DAP_LATE")) continue;  // (attached to and going on)
            if (raises && catching && gdb) {  // (gdb stops at its catchpoint, which it calls a breakpoint)
                event("stopped", R"({"reason":"breakpoint","hitBreakpointIds":[7],"threadId":1,"allThreadsStopped":true})");
                continue;
            }
            if (raises && catching) {
                event("stopped", R"({"reason":"exception","description":"bad value","text":"ValueError","threadId":1,"allThreadsStopped":true})");
                continue;
            }
            if (raises) {  // (not stopped at: it ends, as Python does)
                output("Traceback (most recent call last):\n", "stderr");
                output("ValueError: bad value\n", "stderr");
                event("exited", R"({"exitCode":1})");
                event("terminated");
                continue;
            }
            if (!program.empty()) {
                output("\x1b[1;3");
                output("1mred\x1b[0m plain\n");
            }
            if (const char* ask = std::getenv("BLIT_FAKE_DAP_PROMPT"); ask && *ask) output(ask);  // (a line not ended: a program's prompt, waiting)
            // (A breakpoint's condition it could not evaluate, as lldb-dap 23
            // says so, in two parts, before the stop; or as gdb 15 does.)
            if (const char* c = std::getenv("BLIT_FAKE_DAP_CONDFAIL"); c && std::string_view(c) == "lldb") {
                output("Stopped due to an error evaluating condition of breakpoint 1.1: \"strlen(name) >= 16\"\nCouldn't parse conditional expression:\n", "console");
                output("error: <user expression 0>:1:1: 'strlen' has unknown return type; cast the call to its declared return type\n", "console");
            } else if (c && std::string_view(c) == "gdb") {
                output("Error in testing condition for breakpoint 1:\n'strlen' has unknown return type; cast the call to its declared return type\n", "console");
            }
            stopped("breakpoint");
        } else if (command == "threads" && native_side) {
            respond(v, true, R"({"threads":[{"id":1,"name":"main"},{"id":4242,"name":"python"}]})");
        } else if (command == "threads") {
            respond(v, true, threads());
        } else if (command == "stackTrace" && (py_side || (native_side && a["threadId"].integer() == 4242))) {
            respond(v, true, py_side ? py_frames() : native_frames());
        } else if (command == "evaluate" && a["expression"].str().starts_with("(__import__('threading').get_native_id()")) {
            respond(v, true, R"j({"result":"(4242, 12)","variablesReference":0})j");
        } else if (command == "evaluate" && (a["expression"].str() == "info signals" || a["expression"].str().starts_with("handle "))) {
            // (gdb's signals table, SIGUSR1's as `handle` last made it.)
            static bool usr1[3] = {true, true, true};
            const std::string e(a["expression"].str());
            if (e.starts_with("handle SIGUSR1 "))
                for (int k = 0; k < 3; ++k) {
                    static const char* const kOn[] = {" stop", " print", " pass"};
                    usr1[k] = e.find(kOn[k]) != std::string::npos;
                }
            auto yn = [](bool on) { return on ? "Yes" : "No"; };
            std::string table = "Signal        Stop\tPrint\tPass to program\tDescription\n\nSIGHUP        Yes\tYes\tYes\t\tHangup\nSIGINT        Yes\tYes\tNo\t\tInterrupt\n";
            table += std::string("SIGUSR1       ") + yn(usr1[0]) + "\t" + yn(usr1[1]) + "\t" + yn(usr1[2]) + "\t\tUser defined signal 1\n";
            table += "SIGALRM       No\tNo\tYes\t\tAlarm clock\n";
            std::string r = "{\"result\":";
            json::quote(r, e == "info signals" ? table : std::string());
            respond(v, true, r + ",\"variablesReference\":0}");
        } else if (command == "pause" && native_side) {
            respond(v, true);
            event("stopped", own_stop ? R"({"reason":"breakpoint","threadId":4242,"allThreadsStopped":true,"hitBreakpointIds":[1]})" : R"({"reason":"pause","threadId":4242,"allThreadsStopped":true})");
        } else if (command == "continue" && native_side) {
            respond(v, true, R"({"allThreadsContinued":true})");
        } else if (command == "stackTrace" && std::getenv("BLIT_FAKE_DAP_DEEP")) {  // (a recursion that deep: as many frames as asked for, and how many there are)
            const long deep = std::atol(std::getenv("BLIT_FAKE_DAP_DEEP")), from = static_cast<long>(a["startFrame"].integer()), levels = static_cast<long>(a["levels"].integer());
            std::string f = "{\"stackFrames\":[";
            for (long i = from; i < deep && (levels <= 0 || i < from + levels); ++i) {
                f += std::string(i > from ? "," : "") + "{\"id\":" + std::to_string(i + 1) + ",\"name\":\"" + (i + 1 == deep ? "main" : "down") + "\",\"line\":1,\"column\":1" + ip(i) + ",\"source\":{\"path\":";
                json::quote(f, program);
                f += "}}";
            }
            respond(v, true, f + "],\"totalFrames\":" + std::to_string(deep) + "}");
        } else if (command == "stackTrace") {
            if (a["threadId"].integer() != shown_thread) shown_thread = a["threadId"].integer(), lane = 0;  // (gdb's selected thread, as its DAP selects it)
            std::string f = a["threadId"].integer() > kOwnThreads ? R"({"stackFrames":[{"id":1,"name":"vadd","line":1,"column":1)" : R"({"stackFrames":[{"id":1,"name":"main","line":1,"column":1)";
            f += ip(0);
            if (!program.empty()) {
                f += ",\"source\":{\"path\":";
                json::quote(f, program);
                f += "}";
            }
            respond(v, true, f + "}],\"totalFrames\":1}");
        } else if (command == "scopes") {
            respond(v, true, R"({"scopes":[{"name":"Locals","presentationHint":"locals","variablesReference":1,"expensive":false})" + std::string(std::getenv("BLIT_FAKE_DAP_CORTEX") ? R"(,{"name":"Registers","presentationHint":"registers","variablesReference":9,"expensive":false})" : "") + "]}");
        } else if (command == "variables") {
            const i64 ref = a["variablesReference"].integer();
            if (const char* slow = std::getenv("BLIT_FAKE_DAP_SLOWVARS"); slow && (ref == 2 || ref == 3)) usleep(static_cast<useconds_t>(std::atol(slow)) * 1000);
            if (ref == 9)  // (a Cortex-M's registers, in thread mode)
                respond(v, true, R"({"variables":[{"name":"r0","value":"0x0","variablesReference":0},{"name":"sp","value":"0x20001000","variablesReference":0},{"name":"msp","value":"0x20001000","variablesReference":0},{"name":"lr","value":"0x101","variablesReference":0},{"name":"pc","value":"0x1000","variablesReference":0},{"name":"xpsr","value":"0x61000000","variablesReference":0}]})");
            else if (ref == 2)  // (df's members)
                respond(v, true, R"j({"variables":[{"name":"shape","value":"(3, 2)","type":"tuple","variablesReference":0},{"name":"columns","value":"Index(['a', 'b'])","type":"Index","variablesReference":3}]})j");
            else if (ref == 3)
                respond(v, true, R"({"variables":[{"name":"0","value":"'a'","type":"str","variablesReference":0},{"name":"1","value":"'b'","type":"str","variablesReference":0}]})");
            else if (ref == 4) {  // (big's elements: those asked for, or all of them where no count is given, as gdb and lldb-dap give them)
                const long from = a["start"].exists() ? static_cast<long>(a["start"].integer()) : 0, n = a["count"].integer() > 0 ? static_cast<long>(a["count"].integer()) : 250;
                std::string b = "{\"variables\":[";
                for (long i = from; i < from + n && i < 250; ++i) b += std::string(i > from ? "," : "") + "{\"name\":\"[" + std::to_string(i) + "]\",\"value\":\"" + std::to_string(i * i) + "\",\"variablesReference\":0}";
                respond(v, true, b + "]}");
            } else if (std::getenv("BLIT_FAKE_DAP_BIG"))
                respond(v, true, R"({"variables":[{"name":"big","value":"std::vector of length 250","variablesReference":4,"indexedVariables":250},{"name":"df","value":"DataFrame","variablesReference":0},{"name":"total","value":"1","variablesReference":0}]})");
            else {
                std::string b = R"({"variables":[{"name":"df","value":"DataFrame","variablesReference":0},{"name":"total","value":)";
                const char* value = std::getenv("BLIT_FAKE_DAP_VALUE");
                json::quote(b, value ? value : "1");
                respond(v, true, b + ",\"variablesReference\":0}]}");
            }
        } else if (command == "readMemory" && memory) {
            const u64 addr = std::strtoull(std::string(a["memoryReference"].str()).c_str(), nullptr, 0) + static_cast<u64>(a["offset"].integer());
            if (addr >= 0x90000000) {
                respond(v, false);
                continue;
            }
            std::string bytes;
            for (i64 i = 0; i < a["count"].integer(); ++i) bytes += static_cast<char>((addr + static_cast<u64>(i)) & 0xff);
            memory_of_file(std::getenv("BLIT_FAKE_DAP_MEMORY"), addr, &bytes);
            char at[32];
            std::snprintf(at, sizeof at, "0x%llx", static_cast<unsigned long long>(addr));
            respond(v, true, std::string("{\"address\":\"") + at + "\",\"data\":\"" + to_base64(bytes) + "\"}");
        } else if (command == "disassemble" && memory) {
            const i64 from = static_cast<i64>(std::strtoull(std::string(a["memoryReference"].str()).c_str(), nullptr, 0)) + a["offset"].integer() + 4 * a["instructionOffset"].integer();
            std::string b = "{\"instructions\":[";
            for (i64 i = 0; i < a["instructionCount"].integer(); ++i) {
                char one[96];
                const unsigned long long addr = static_cast<unsigned long long>(from + 4 * i);
                std::snprintf(one, sizeof one, "%s{\"address\":\"0x%llx\",\"instruction\":\"insn %llx\"}", i ? "," : "", addr, addr);
                b += one;
            }
            respond(v, true, b + "]}");
        } else if (command == "evaluate" && a["expression"].str().starts_with("reverse-")) {  // (gdb's, in a recording: back, and stopped)
            respond(v, true, R"({"result":"","variablesReference":0})");
            stopped("step");
        } else if (command == "evaluate" && a["expression"].str().find("json.dumps(_blit['h'].hits)") != std::string_view::npos) {  // (a logpoint gone over a recording: two hits of one value)
            respond(v, true, R"j({"result":"[[\"3\"], [\"4\"]]","variablesReference":0})j");
        } else if (command == "evaluate" && a["expression"].str().starts_with("die ")) {
            std::fflush(stdout);
            usleep(static_cast<useconds_t>(std::atol(std::string(a["expression"].str().substr(4)).c_str())) * 1000);
            std::fprintf(stderr, "the debugger broke\n");
            return 3;
        } else if (command == "evaluate" && a["expression"].str().starts_with("watch ")) {
            std::string b = "{\"result\":";
            json::quote(b, "Hardware watchpoint " + std::to_string(next_watch++) + ": -location " + std::string(a["expression"].str().substr(9)));
            respond(v, true, b + ",\"variablesReference\":0}");
        } else if (command == "evaluate" && a["expression"].str().starts_with("(unsigned long long)&(")) {  // (a global watched live: its address, and its size)
            respond(v, true, R"({"result":"8192","variablesReference":0})");
        } else if (command == "evaluate" && a["expression"].str().starts_with("sizeof(")) {
            respond(v, true, R"({"result":"4","variablesReference":0})");
        } else if (command == "evaluate" && a["expression"].str().starts_with("late")) {
            usleep(2'000'000);
            respond(v, true, R"({"result":"7","type":"int","variablesReference":0})");
        } else if (command == "evaluate" && a["expression"].str().starts_with("fail")) {
            respond(v, false, R"({"error":{"id":2,"format":"can't evaluate expressions when the process is running."}})");
        } else if (command == "evaluate" && waves && gpu_command(std::string(a["expression"].str())) != "-") {
            if (const char* slow = std::getenv("BLIT_FAKE_DAP_SLOWGPU"); slow && a["expression"].str() == "p/x $exec") usleep(static_cast<useconds_t>(std::atol(slow)) * 1000);
            // rocgdb's lanes and registers for the thread shown: wave32, its last work-group's waves
            // with lanes 0..7 alone active (as a grid that does not fill its last work-group).
            std::string r = "{\"result\":";
            json::quote(r, gpu_command(std::string(a["expression"].str())));
            respond(v, true, r + ",\"variablesReference\":0}");
        } else if (command == "evaluate" && waves && a["expression"].str() == "info threads") {
            std::string r = "{\"result\":";
            json::quote(r, info_threads());
            respond(v, true, r + ",\"variablesReference\":0}");
        } else if (command == "evaluate" && a["expression"].str().starts_with("break ")) {
            const long id = next_break_id++, line = std::atol(std::string(a["expression"].str().substr(6)).c_str());
            std::string e = "{\"reason\":\"new\",\"breakpoint\":{\"id\":" + std::to_string(id) + ",\"verified\":true,\"line\":" + std::to_string(line) + ",\"source\":{\"path\":";
            json::quote(e, program);
            event("breakpoint", e + "}}}");
            std::string r = "{\"result\":";
            json::quote(r, "Breakpoint " + std::to_string(id) + " at 0x401136: file " + program.substr(program.find_last_of('/') + 1) + ", line " + std::to_string(line) + ".");
            respond(v, true, r + ",\"variablesReference\":0}");
        } else if (command == "evaluate" && a["expression"].str().starts_with("delete ")) {
            event("breakpoint", "{\"reason\":\"removed\",\"breakpoint\":{\"id\":" + std::string(a["expression"].str().substr(7)) + "}}");
            respond(v, true, R"({"result":"","variablesReference":0})");
        } else if (command == "evaluate" && a["expression"].str().starts_with("(lambda np, os, x: os.close(os.open(\"")) {
            // ("Show the array at the cursor as a picture" under debugpy: numpy's
            // save of the name at its end. "nope": not defined; else a 4 x 5
            // float32 array of 0 to 19, written where it was asked.)
            const std::string e(a["expression"].str());
            const size_t p0 = e.find('"') + 1, p1 = e.find('"', p0);
            const size_t n1 = e.rfind("))"), n0 = e.rfind("(", n1 - 1) + 1;
            const std::string path = e.substr(p0, p1 - p0), name = e.substr(n0, n1 - n0);
            if (name == "nope") {
                send("{\"seq\":" + std::to_string(seq++) + ",\"type\":\"response\",\"request_seq\":" + std::to_string(v["seq"].integer()) +
                     R"(,"command":"evaluate","success":false,"message":"Traceback (most recent call last):\n  File \"<string>\", line 1, in <module>\nNameError: name 'nope' is not defined\n"})");
                continue;
            }
            std::string head = "{'descr': '<f4', 'fortran_order': False, 'shape': (4, 5), }";
            head += std::string(63 - (10 + head.size()) % 64, ' ') + "\n";
            std::string npy = std::string("\x93NUMPY\x01\x00", 8);
            npy += static_cast<char>(head.size() & 255), npy += static_cast<char>(head.size() >> 8);
            npy += head;
            for (int i = 0; i < 20; ++i) {
                const float f = static_cast<float>(i);
                npy.append(reinterpret_cast<const char*>(&f), 4);
            }
            if (FILE* f = std::fopen(path.c_str(), "wb")) {
                std::fwrite(npy.data(), 1, npy.size(), f);
                std::fclose(f);
            }
            respond(v, true, R"({"result":"None","variablesReference":0})");
        } else if (command == "evaluate" && a["expression"].str() == "cells") {  // (an MPI rank's, by its number: rank 1 has too many)
            respond(v, true, "{\"result\":\"" + std::string(mpi_rank(attached) == 1 ? "4000" : "1000") + "\",\"type\":\"int\",\"variablesReference\":0}");
        } else if (command == "evaluate") {
            const std::string_view e = a["expression"].str();
            const bool repl = a["context"].str() == "repl";
            if (repl && e == "nope") {
                send("{\"seq\":" + std::to_string(seq++) + ",\"type\":\"response\",\"request_seq\":" + std::to_string(v["seq"].integer()) +
                     R"(,"command":"evaluate","success":false,"message":"Traceback (most recent call last):\n  File \"<string>\", line 1, in <module>\nNameError: name 'nope' is not defined\n"})");
                continue;
            }
            std::string r = "{\"result\":";
            json::quote(r, repl && e == "df" ? std::string("DataFrame") : "<" + std::string(e) + ">");
            respond(v, true, r + ",\"variablesReference\":" + (repl && e == "df" ? "2" : "0") + "}");
        } else if (command == "exceptionInfo") {
            respond(v, true, exception_info());
        } else if (command == "completions") {
            respond(v, true, completions(a["text"].str(), a["column"].integer()));
        } else if ((command == "continue" || command == "pause") && std::getenv("BLIT_FAKE_DAP_HANG")) {  // (a GPU that will not stop: running on, a pause never coming)
            respond(v, true, command == "continue" ? R"({"allThreadsContinued":true})" : "{}");
        } else if (command == "pause" && std::getenv("BLIT_FAKE_DAP_LATE") && !std::exchange(refused_pause, true)) {  // (lldb-dap, asked just after it attached)
            send("{\"seq\":" + std::to_string(seq++) + ",\"type\":\"response\",\"request_seq\":" + std::to_string(v["seq"].integer()) +
                 R"(,"command":"pause","success":false,"message":"Process is not running."})");
        } else if (command == "pause" && std::getenv("BLIT_FAKE_DAP_LATE")) {
            respond(v, true);
            stopped("pause");
        } else if (command == "stepOut" && gdb) {  // (gdb refuses to step out of the outermost frame, and nothing stops)
            send("{\"seq\":" + std::to_string(seq++) + ",\"type\":\"response\",\"request_seq\":" + std::to_string(v["seq"].integer()) +
                 R"(,"command":"stepOut","success":false,"message":"\"finish\" not meaningful in the outermost frame."})");
        } else if (command == "continue" || command == "next" || command == "stepIn" || command == "stepOut") {
            respond(v, true, command == "continue" ? R"({"allThreadsContinued":true})" : "{}");
            for (const auto& [path, those] : loads_later)  // (its library loaded as it goes on)
                for (const auto& [id, line] : those) event("breakpoint", "{\"reason\":\"changed\",\"breakpoint\":{\"id\":" + std::to_string(id) + ",\"verified\":true,\"line\":" + std::to_string(line) + "}}");
            loads_later.clear();
            stopped(command == "continue" ? "breakpoint" : "step");
        } else if (command == "disconnect") {
            respond(v, true);
            return 0;
        } else {
            respond(v, true);
        }
    }
    return 0;
}

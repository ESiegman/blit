#pragma once
// What a debugger says, read (debugger.cpp asks and shows it): why an
// expression could not be evaluated, a value in hex or binary, an address,
// a C++ name as shown, gdb's and lldb's signals and threads tables, a
// breakpoint's condition that failed, a board's gdb server's last error,
// and DAP's completions and disassembly answers.
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "escapes.hpp"
#include "json.hpp"

namespace blit {

class InsnBook;

// A value read whole (Debugger::debug_value_tree): its name, type, value
// and members, each in turn (a pointer's target a member of it, or
// left closed: `points` says which).
struct DebugValue {
    std::string name, type, value;
    u64 addr = 0, points = 0;  // where it is (if the debugger says), and a pointer's value
    bool pointer = false, cut = false;  // cut: it has more than was read
    std::vector<std::shared_ptr<DebugValue>> kids;
};

// An instruction of the disassembly's, as the debugger gave it (the file
// and line gdb gives only where they change, filled in).
struct DisasmIns {
    u64 addr = 0;
    std::string symbol, path, text;
    i64 line = -1;
    std::string bytes{};  // (as they are in memory; "": the debugger does not say)
    bool custom = false;  // one of the project's own (disasm_custom)
};

// A signal, as the debugger handles it (the signals tab).
struct DebugSignal {
    std::string name, what;
    bool stop = false, print = false, pass = false;
};

// What a board's gdb server said last as an error, among what it and gdb
// wrote as errors (OpenOCD's "Error: ..." lines, probe-rs's), as more of
// why an attach failed: " (WORDS)", or "" when it said none.
std::string server_said(std::string_view errors);

// A C++ name as shown (its own kept for the debugger): libc++'s and
// libstdc++'s inline namespaces, ABI tags and default allocators left out,
// "std::__1::vector<geo::Point, std::__1::allocator<geo::Point>>::operator[][abi:ne200100]"
// as "std::vector<geo::Point>::operator[]".
std::string display_name(std::string_view name);

// Why an expression could not be evaluated, in a line: a debugger's
// "error:" line, without where in the expression it was ("<user
// expression 1>:1:1: use of undeclared identifier 'x'" is the last part).
std::string why_not(std::string_view m);

// An address as the debugger writes it ("0x1000004FC") or a number: 0 where it is neither.
u64 address_of(std::string_view s);

// A value as the Variables and Watch rows show it (X): an integer's (in
// decimal, or in hex as gdb writes a pointer) in hex (1) or binary (2),
// what follows it kept ("65 'A'" is "0x41 'A'"); a negative one as its
// two's complement in 32 bits where it fits there, else 64. Anything else
// (a float, a name, a struct) as it is.
std::string value_in(const std::string& v, u8 fmt);

// A pointer's value as the debuggers write it: "0x00005555...",
// "(Item *) 0x5555...", "(void (* const)(int)) 0x5555... <f>",
// "0x5555... \"text\"" (a char *); 0 where the value is
// no pointer (a number, a struct's "{...}") or is NULL.
u64 pointer_value(std::string_view v);

// Is it the type of a pointer to a value? "Item *", "Item * const"; not a
// function pointer's.
bool pointer_type(std::string_view t);

// A type's name as a view is given it: no const, volatile, struct, class,
// union or enum, and no * or & after it ("const struct ring * const" is
// "ring").
std::string plain_type(std::string t);

// The address of the memory an expression names, from what evaluating it
// said and the memory reference given with it: what a pointer points at,
// not the slot it is kept in (which is what lldb-dap's reference names);
// where an array or a function is; a number that is an address. 0: none.
u64 memory_named(std::string_view result, std::string_view reference);

// What gdb says as it puts a breakpoint somewhere ("Breakpoint 2 at
// 0x5555...: file count.c, line 7.", "Breakpoint 1 (-source ...) pending.").
bool gdb_breakpoint_said(std::string_view s);

// The signals table as the debugger says it: gdb's `info signals` ("SIGHUP
// Yes Yes Yes Hangup": stop, print, pass, what it is), lldb's `process
// handle` ("SIGHUP true true true": pass, stop, notify).
std::vector<DebugSignal> read_signals(std::string_view text, bool gdb);

// A breakpoint's condition the debugger could not evaluate, as it says so
// (it stops there all the same, as at a plain breakpoint): lldb's "Stopped
// due to an error evaluating condition of breakpoint 1.1: \"cond\"" and its
// "error: <user expression 0>:1:1: why" after; gdb's "Error in testing
// condition for breakpoint 1:" (older: "Error in testing breakpoint
// condition 1:") and why on the next line. The condition (where said) and
// why; false when nothing so was said.
bool cond_failure(std::string_view text, std::string* cond, std::string* why, i64* id);

// A debugger's command line (a run configuration's debug.adapter) named
// as the program it starts: "arm-none-eabi-gdb", "codelldb".
std::string adapter_name(const std::string& line);

// gdb's `info threads`: each thread's number and its system id ("Thread 0x7ffff7d8a740 (LWP 4242)").
std::map<i64, i64> gdb_thread_ids(std::string_view text);

// A register's value as a debugger writes it: gdb's "1627389958", "-7" (a
// signed type's), "0x5c <UsageFault_Handler+4>"; lldb's "0x0000005c".
// False for what is no number ("{...}", "<unavailable>").
bool register_value(std::string_view s, u64* v);

// The expression a line has at `at`: the name there, with the members
// before it (p->pos.x at x, p->pos at pos); "" where there is none.
std::string expr_at(std::string_view line, size_t at);

// What a line of C or C++ reads, as the operands of the value it writes:
// after its assignment (`total += square(i)`: total and i; `y = x * x`:
// x), else all of it (`return y`). Names and their members (p->next.v,
// a[i], this->size_), not a call's name, a keyword, a number, a type's
// cast, or what a string or a comment holds.
std::vector<std::string> line_operands(std::string_view line);

// The program of a recording to replay, of what `rr ps` says
// ("PID\tPPID\tEXIT\tCMD", then a row a process): the first's command's
// program, unless it is a runner's (CTest's, a shell's), whose first
// child's is the test's, replayed from its exec (`pid`: rr replay -p PID;
// "": from the start). A program whose path has spaces is known by its file
// (`is_file`), as rr quotes nothing. No program: "".
struct RrProgram {
    std::string program, pid;
};
RrProgram rr_program(std::string_view ps, const std::function<bool(const std::string&)>& is_file);

// Where debugpy listens, as typed: "host:port", a port alone (this
// machine's), "[::1]:5678" or an IPv6 address alone (port 5678), nothing
// (localhost:5678). False where its port is none.
bool listen_address(std::string_view typed, std::string* host, i64* port);

// Why py-spy gave no stacks: the last line of what it said (not allowed to
// read the process, no Python in it), or, where it is not installed, how it
// is on that machine (`host`: "" is this one).
std::string pyspy_why(std::string_view out, std::string_view host);

// Whether a stop (DAP's reason, and the text beside it) can be the pause
// blit asked for, and not a stop of the program's own: a breakpoint, a
// crash. A debugger pauses with a signal (SIGSTOP, SIGINT), and may say
// "signal" or "exception" of it, with nothing more where it is an old one.
bool stop_is_pause(std::string_view reason, std::string_view text);

// What a program prints, made lines as it comes. A terminal's escape
// sequences (colours, mostly) are left out, as the build's scanner leaves
// them out; one may be cut between two events. A carriage return goes back
// to the line's start, as a terminal's does (a progress bar drawn again in
// place, tqdm's, pip's): the character that comes after it takes the
// line's place, unless it is a line's end (\r\n, which a program on a
// terminal ends its lines with, the two perhaps in two events). A line that
// never ends is cut into lines of kLongest.
struct OutputLines {
    static constexpr size_t kLongest = 4096;
    std::string partial;  // the line not ended yet
    bool cr = false;
    EscapeScan esc;
    void take(std::string_view text, std::vector<std::string>* lines);  // (the lines it ends, put after `lines`)
};

// What a completions answer makes of what is typed: each completion, the
// whole of what would be typed with it in. lldb's own commands (with their
// help, "frame -- Commands for ...") only where a command can be typed.
std::vector<std::string> completions_of(const std::string& typed, const json::Value& targets, bool commands);
// What they all start with.
std::string completions_share(const std::vector<std::string>& all);

// The debugger's instructions, as kept (each named by the file and line
// gdb gives only where they change, filled in).
std::vector<DisasmIns> disasm_read(const json::Value& all);
// Those of the project's custom instructions said as it describes them
// (custominsn.hpp), in place of what a debugger that does not know them
// made of them (false: there are none).
bool disasm_custom(std::vector<DisasmIns>* ins, const InsnBook& book, u16 machine, bool little);
}  // namespace blit

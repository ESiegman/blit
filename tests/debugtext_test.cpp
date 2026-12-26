// What a debugger says, read (debugtext.hpp): why an expression failed, a
// value in hex and binary, a pointer, a C++ name tidied, gdb's and lldb's
// signals and threads, a failed condition, a gdb server's error, DAP's
// completions and disassembly.
#include <cstdio>
#include <string>
#include <vector>

#include "custominsn.hpp"
#include "debugtext.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

int main() {
    check("lldb's why", why_not("error: <user expression 1>:1:1: use of undeclared identifier 'x'\n"), "use of undeclared identifier 'x'");
    check("Python's why", why_not("Traceback (most recent call last):\n  File \"<string>\", line 1\nNameError: name 'x' is not defined\n"),
          "NameError: name 'x' is not defined");
    check("optimized out", why_not("error: Couldn't materialize\nHint: The expression tried to read a variable that was optimized out\n"),
          "Couldn't materialize (optimized out: a Debug build has it)");
    check("nothing said", why_not(""), "not available");
    check("hex", value_in("65 'A'", 1), "0x41 'A'");
    check("binary", value_in("5", 2), "0b0101");
    check("negative, 32 bits", value_in("-1", 1), "0xffffffff");
    check("not a number", value_in("{...}", 1), "{...}");
    check("address", std::to_string(address_of(" 0x1F")), "31");
    check("pointer, cast", std::to_string(pointer_value("(Item *) 0x10")), "16");
    check("a const pointer, cast", std::to_string(pointer_value("(int * const) 0x10")), "16");
    check("a function pointer's", std::to_string(pointer_value("(void (*)(int)) 0x40 <f>")), "64");
    check("a const one's", std::to_string(pointer_value("(void (* const)(int)) 0x40 <f>")), "64");
    check("a number, cast", std::to_string(pointer_value("(int) 0x10")), "0");
    auto points = [](std::string_view t) { return std::string(pointer_type(t) ? "yes" : "no"); };
    check("a pointer's type, const or not, and what is none",
          points("Item *") + " " + points("Item * const") + " " + points("char *const volatile") + " " + points("int") + " " + points("Item &") + " " + points("void (*)(int)"), "yes yes yes no no no");
    check("a type's plain name", plain_type("struct ring") + " " + plain_type("Ring * const") + " " + plain_type("const struct ring *const *") + " " + plain_type("volatile Ring &") + " " + plain_type("constant_t *"),
          "ring Ring ring Ring constant_t");
    check("no pointer", std::to_string(pointer_value("42")), "0");
    check("a pointer's memory: what it points at, not where it is kept", std::to_string(memory_named("0x0000000000001000 \"\\x01\"", "0x7000")), "4096");
    check("an array's: where it is", std::to_string(memory_named("{...}", "0x7000")), "28672");
    check("a function's, gdb's", std::to_string(memory_named("{int (int)} 0x40 <f>", "")), "64");
    check("no address in it", std::to_string(memory_named("{...}", "")), "0");
    check("register, gdb's", std::to_string([] { u64 v = 0; return register_value("0x5c <UsageFault_Handler+4>", &v) ? v : 999; }()), "92");
    check("no register", std::to_string([] { u64 v = 0; return register_value("<unavailable>", &v) ? 1 : 0; }()), "0");
    check("a C++ name", display_name("std::__1::vector<geo::Point, std::__1::allocator<geo::Point>>::operator[][abi:ne200100]"),
          "std::vector<geo::Point>::operator[]");
    check("gdb's breakpoint", gdb_breakpoint_said("Breakpoint 2 at 0x5555: file count.c, line 7.") ? "yes" : "no", "yes");
    check("not one", gdb_breakpoint_said("Breakpoint hit") ? "yes" : "no", "no");
    check("server said", server_said("Info : x\nError: no device found\r\nmore\n"), " (Error: no device found)");
    std::string sig;
    for (const DebugSignal& s : read_signals("Signal        Stop\tPrint\tPass to program\tDescription\nSIGHUP        Yes\tYes\tYes\t\tHangup\nSIGINT        Yes\tYes\tNo\t\tInterrupt\n", true))
        sig += s.name + (s.stop ? "s" : "-") + (s.print ? "p" : "-") + (s.pass ? "P" : "-") + " " + s.what + "|";
    check("gdb's signals", sig, "SIGHUPspP Hangup|SIGINTsp- Interrupt|");
    sig.clear();
    for (const DebugSignal& s : read_signals("NAME         PASS   STOP   NOTIFY\nSIGHUP       true   false  true\n", false))
        sig += s.name + (s.stop ? "s" : "-") + (s.print ? "p" : "-") + (s.pass ? "P" : "-") + "|";
    check("lldb's signals", sig, "SIGHUP-pP|");
    std::string cond, why;
    i64 id = 0;
    const bool lldb = cond_failure("Stopped due to an error evaluating condition of breakpoint 1.1: \"n > \"\nCouldn't parse conditional expression:\n"
                                   "error: <user expression 0>:1:4: expected expression\n",
                                   &cond, &why, &id);
    check("lldb's condition", std::string(lldb ? "yes " : "no ") + cond + "|" + why + "|" + std::to_string(id), "yes n > |expected expression|1");
    const bool gdb = cond_failure("Error in testing condition for breakpoint 3:\nNo symbol \"q\" in current context.\n", &cond, &why, &id);
    check("gdb's condition", std::string(gdb ? "yes " : "no ") + why + "|" + std::to_string(id), "yes No symbol \"q\" in current context.|3");
    check("no condition failed", cond_failure("Breakpoint 1, main ()", &cond, &why, &id) ? "yes" : "no", "no");
    std::string ids;
    for (const auto& [n, lwp] : gdb_thread_ids("  Id   Target Id\n* 1    Thread 0x7ffff7d8a740 (LWP 4242) \"a\" main ()\n  2    Thread 0x7 (LWP 4243) \"a\" f ()\n"))
        ids += std::to_string(n) + ":" + std::to_string(lwp) + " ";
    check("gdb's threads", ids, "1:4242 2:4243 ");
    check("an adapter's name", adapter_name("env A=1 exec \"/opt/arm/bin/arm-none-eabi-gdb\" -i dap"), "arm-none-eabi-gdb");
    check("no adapter", adapter_name("  "), "its own");
    json::Doc doc;
    doc.parse(R"({"targets":[{"label":"count","text":"count"},{"label":"frame -- Commands for frames."},{"label":"counter","start":1,"length":3}],)"
              R"("instructions":[{"address":"0x10","symbol":"main","instruction":"  push rbp ","location":{"path":"/p/a.c"},"line":3},)"
              R"({"address":"0x11","instruction":"mov rbp, rsp"}]})");
    std::string all;
    for (const std::string& c : completions_of("cou", doc.root()["targets"], false)) all += c + "|";
    check("completions", all, "count|counter|");
    check("the name at the cursor", expr_at("    int n = count + 1;", 13), "count");
    check("just after it", expr_at("total", 5), "total");
    check("a member, with what it is of", expr_at("  p->pos.x = 1;", 9), "p->pos.x");
    check("the one before it alone", expr_at("  p->pos.x = 1;", 6), "p->pos");
    check("a number, and no word", expr_at("x = 42;", 5) + "|" + expr_at("a + b", 2) + "|" + expr_at("", 0), "||");
    std::string ins;
    for (const DisasmIns& i : disasm_read(doc.root()["instructions"]))
        ins += std::to_string(i.addr) + " " + i.symbol + " " + i.text + " " + i.path + ":" + std::to_string(i.line) + "|";
    check("disassembly", ins, "16 main push rbp /p/a.c:3|17  mov rbp, rsp /p/a.c:-1|");
    // The project's own instructions in it, by their bytes: gdb's and lldb's ways of giving them, one gone through in halves.
    InsnBook book;
    (void)book.read(R"j({"instructions": [{"set": "riscv", "syntax": "fir.step {rd}, {rs1}, {rs2}", "encoding": "0000001 rs2 rs1 000 rd 0101011"},
        {"set": "thumb", "syntax": "fir.step {rd}, {rn}, {rm}", "encoding": "11101110 0100 rn rd 0000 0000 rm"}]})j");
    const auto named = [&](u16 machine, const char* text) {
        json::Doc d;
        d.parse(text);
        std::vector<DisasmIns> all_of = disasm_read(d.root());
        std::string out = disasm_custom(&all_of, book, machine, true) ? "" : "none ";
        for (const DisasmIns& i : all_of) out += std::to_string(i.addr) + " " + i.text + (i.custom ? "*|" : "|");
        return out;
    };
    check("gdb's bytes", named(243, R"([{"address":"0x10","instruction":".insn\t4, 0x02d5052b","instructionBytes":"2b05d502"},{"address":"0x14","instruction":"ret","instructionBytes":"67800000"}])"), "16 fir.step a0, a0, a3*|20 ret|");
    check("lldb's", named(243, R"([{"address":"0x10","instruction":"<unknown>","instructionBytes":" 2b 05 d5 02"}])"), "16 fir.step a0, a0, a3*|");
    check("in halves", named(40, R"([{"address":"0x10","instruction":"??","instructionBytes":"40ee"},{"address":"0x12","instruction":"movs r2, r0","instructionBytes":"0200"},{"address":"0x14","instruction":"bx lr","instructionBytes":"7047"}])"), "16 fir.step r0, r0, r2*|20 bx lr|");
    check("no bytes given", named(243, R"([{"address":"0x10","instruction":".insn"}])"), "none 16 .insn|");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("debugtext: all passed\n");
    return failed ? 1 : 0;
}

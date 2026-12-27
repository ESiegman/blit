// Static stack depth (stackdepth.hpp): GCC's call graphs (-fcallgraph-info=su,
// as GCC 13 writes them for tests/stackdepth's two files at -O0) and its
// stack usage files read into one graph; each entry point's worst depth,
// the path to it, and what cannot be bounded.
#include <cstdio>
#include <string>

#include "stackdepth.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static const char* kA = R"ci(graph: { title: "a.c"
node: { title: "a.c:helper" label: "helper\na.c:3:12\n96 bytes (static)" }
node: { title: "snprintf" label: "snprintf\n/usr/include/stdio.h:385:12" shape : ellipse }
edge: { sourcename: "a.c:helper" targetname: "snprintf" label: "a.c:3:42" }
node: { title: "rec" label: "rec\na.c:4:5\n48 bytes (static)" }
edge: { sourcename: "rec" targetname: "rec" label: "a.c:4:60" }
node: { title: "dyn" label: "dyn\na.c:5:5\n64 bytes (dynamic)" }
node: { title: "main" label: "main\na.c:7:5\n32 bytes (static)" }
node: { title: "__indirect_call" label: "Indirect Call Placeholder" shape : ellipse }
edge: { sourcename: "main" targetname: "__indirect_call" label: "a.c:7:18" }
edge: { sourcename: "main" targetname: "a.c:helper" label: "a.c:7:31" }
edge: { sourcename: "main" targetname: "rec" label: "a.c:7:43" }
edge: { sourcename: "main" targetname: "dyn" label: "a.c:7:52" }
}
)ci";

static const char* kB = R"ci(graph: { title: "b.c"
node: { title: "b.c:helper" label: "helper\nb.c:1:12\n16 bytes (static)" }
node: { title: "other" label: "other\nb.c:2:5\n32 bytes (static)" }
edge: { sourcename: "other" targetname: "b.c:helper" label: "b.c:2:27" }
node: { title: "ISR_Handler" label: "ISR_Handler\nb.c:3:6\n16 bytes (static)" }
edge: { sourcename: "ISR_Handler" targetname: "other" label: "b.c:3:26" }
node: { title: "snprintf" label: "snprintf\n/usr/include/stdio.h:385:12" shape : ellipse }
}
)ci";

static std::string show(const StackGraph& g, u32 i) {
    const StackFn& f = g.fns()[i];
    std::string s = f.name + " " + std::to_string(f.depth) + "/" + std::to_string(f.frame);
    if (const std::string w = g.flag_words(f.flags); !w.empty()) s += " (" + w + ")";
    return s;
}

int main() {
    StackGraph g;
    check("a.ci", g.add_ci(kA, "/b") ? "ok" : "no", "ok");
    g.add_ci(kB, "/b");
    // Why a function's depth has no bound: what it reaches alone, not a
    // recursion somewhere else in the program.
    {
        StackGraph w;
        w.add_ci(kA, "/b"), w.add_ci(kB, "/b");
        w.add_ci("graph: { title: \"c.c\"\nnode: { title: \"ping\" label: \"ping\\nc.c:1:5\\n8 bytes (static)\" }\nnode: { title: \"pong\" label: \"pong\\nc.c:2:5\\n8 bytes (static)\" }\n"
                 "node: { title: \"game\" label: \"game\\nc.c:3:5\\n8 bytes (static)\" }\nedge: { sourcename: \"ping\" targetname: \"pong\" }\n"
                 "edge: { sourcename: \"pong\" targetname: \"ping\" }\nedge: { sourcename: \"game\" targetname: \"ping\" }\n}\n", "/b");
        w.solve();
        const auto why = [&](std::string_view name) {
            std::string out;
            for (u32 i = 0; i < w.fns().size(); ++i)
                if (w.fns()[i].name == name)
                    for (const std::string& s : w.unbounded(i)) out += (out.empty() ? "" : ", ") + s;
            return out;
        };
        check("unbounded: what main reaches", why("main"), "recursion in rec, a frame of no bound in dyn");
        check("unbounded: not what another entry does", why("ISR_Handler"), "");
        check("unbounded: two that call each other", why("game"), "recursion");
    }
    check("not a call graph", g.add_ci("hello", "/b") ? "ok" : "no", "no");
    g.solve();
    std::string got;
    for (const u32 e : g.entries()) got += show(g, e) + " | ";
    check("entries, worst first", got, "main 128/32 (recursive, a frame of unbounded size, calls through a pointer, calls code with no stack data) | ISR_Handler 64/16 | ");
    const u32 main_fn = g.entries()[0];
    got.clear();
    for (u32 f = main_fn; f != ~0u; f = g.fns()[f].worst) got += g.fns()[f].title + " ";
    check("main's worst path", got, "main a.c:helper snprintf ");
    got.clear();
    for (const u32 c : g.callees(main_fn)) got += show(g, c) + " | ";
    check("main's callees, deepest first", got, "helper 96/96 (calls code with no stack data) | dyn 64/64 (a frame of unbounded size) | rec 48/48 (recursive) | __indirect_call 0/0 | ");
    const StackFn& h = g.fns()[g.fns()[main_fn].worst];
    check("where helper is", h.dir + "/" + h.file + ":" + std::to_string(h.line) + ":" + std::to_string(h.col), "/b/a.c:3:12");
    const StackFn& isr = g.fns()[g.entries()[1]];
    check("a static of the same name in another file: its own", g.fns()[g.fns()[isr.worst].worst].file, "b.c");

    // Stack usage files alone: frames, no calls.
    StackGraph s;
    s.add_su("a.c:3:12:helper\t96\tstatic\na.c:5:5:dyn\t64\tdynamic,bounded\nsrc/x.cpp:9:6:void ns::f(int)\t24\tstatic\nb.c:1:12:helper\t16\tstatic\n", "/b");
    s.solve();
    got.clear();
    for (const u32 e : s.entries()) got += show(s, e) + " " + s.fns()[e].dir + "/" + s.fns()[e].file + " | ";
    check("su alone", got, "helper 96/96 /b/a.c | dyn 64/64 /b/a.c | void ns::f(int) 24/24 /b/src/x.cpp | helper 16/16 /b/b.c | ");
    check("no calls", s.has_calls() ? "calls" : "none", "none");
    // The .su for a function the call graph has: its frame known already, kept.
    g.add_su("a.c:7:5:main\t999\tstatic\n", "/b");
    check("the call graph's frame kept", std::to_string(g.fns()[main_fn].frame), "32");

    // A function whose calls are known but not its frame (built without its .su).
    {
        StackGraph m;
        m.add_ci("graph: { title: \"m.c\"\nnode: { title: \"main\" label: \"main\\nm.c:9:5\\n32 bytes (static)\" }\nnode: { title: \"mid\" label: \"mid\\nm.c:5:5\" }\n"
                 "node: { title: \"leaf\" label: \"leaf\\nm.c:1:5\\n16 bytes (static)\" }\nedge: { sourcename: \"main\" targetname: \"mid\" }\nedge: { sourcename: \"mid\" targetname: \"leaf\" }\n}\n", "/b");
        m.solve();
        check("a frame not known, on the way", show(m, m.entries()[0]), "main 48/32 (calls code with no stack data)");
    }

    // Main's worst path, the deepest handler and a frame on top, against the stack's size.
    {
        StackGraph b;
        b.add_su("m.c:1:5:main\t40\tstatic\nm.c:9:6:SysTick_Handler\t16\tstatic\nm.c:12:6:USART2_IRQHandler\t120\tstatic\n", "/b");
        b.solve();
        check("budget", stack_budget_words(stack_budget(b, 1024, false)),
              "main 40 B + interrupts 152 B (the deepest handler, USART2_IRQHandler, and a 32 B frame; 200 B if both nest) of 1 KB");
        check("budget: too small, with the FPU's frames", stack_budget_words(stack_budget(b, 256, true)),
              "main 40 B + interrupts 224 B (the deepest handler, USART2_IRQHandler, and a 104 B frame; 344 B if both nest) of 256 B: too small by 8 B");
        check("budget: no size", stack_budget_words(stack_budget(b, 0, false)).ends_with(", the stack's size not found in the ELF (_Min_Stack_Size, or __StackTop and __StackLimit)") ? "yes" : "no", "yes");
    }
    // ESP-IDF's build with -fdebug-prefix-map: a .su's paths as the map has
    // them, the .ci's as they are, and each function there once.
    {
        StackGraph e;
        e.add_ci("graph: { title: \"/work/trial/main/motor.c\"\nnode: { title: \"/work/trial/main/motor.c:store\" label: \"store\\n/work/trial/main/motor.c:11:39\\n32 bytes (static)\\n0 dynamic objects\" }\n"
                 "node: { title: \"motor_command\" label: \"motor_command\\n/work/trial/main/motor.c:128:6\\n48 bytes (static)\\n0 dynamic objects\" }\n"
                 "edge: { sourcename: \"motor_command\" targetname: \"/work/trial/main/motor.c:store\" }\n}\n", "/b");
        e.add_su("/elsewhere/trial/main/motor.c:11:39:store\t32\tstatic\n/elsewhere/trial/main/motor.c:128:6:motor_command\t48\tstatic\n/elsewhere/trial/main/motor.c:140:6:other\t64\tstatic\n", "/b");
        std::string names;
        for (const StackFn& f : e.fns()) names += f.name + " ";
        check("paths mapped: each function once, one the graph has not added", names, "store motor_command other ");
    }
    // app_main runs in a task of its own size; interrupts have their own stack.
    {
        StackGraph b;
        b.add_su("m.c:1:6:app_main\t400\tstatic\nm.c:9:6:SysTick_Handler\t16\tstatic\n", "/b");
        b.solve();
        check("app_main's: no interrupts on it", stack_budget_words(stack_budget(b, 3584, false)), "app_main 400 B of 3.5 KB");
        check("app_main's size not known", stack_budget_words(stack_budget(b, 0, false)).ends_with(", the main task's stack size not found (sdkconfig's CONFIG_ESP_MAIN_TASK_STACK_SIZE)") ? "yes" : "no", "yes");
    }
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("stackdepth: all passed\n");
    return failed ? 1 : 0;
}

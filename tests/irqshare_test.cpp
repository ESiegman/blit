// Which interrupts and tasks share which globals (irqshare.hpp): what is
// read as a global, as a function, as an interrupt and as a call, and which
// pairs are said. tests/drive/arch.py has the whole report, in blit.
#include <algorithm>
#include <cstdio>
#include <string>

#include "irqshare.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static IrqReport report(const std::string& text) { return irq_share({{"a.c", text}}); }

// The globals two or more entry points use, by name: "g:LINE", with "v" where volatile.
static std::string shared(const std::string& text) {
    std::string s;
    for (const IrqGlobal& g : report(text).globals) s += (s.empty() ? "" : " ") + g.name + ":" + std::to_string(g.line) + (g.is_volatile ? "v" : "");
    return s;
}

static std::string entries(const std::string& text) {
    std::string s;
    for (const IrqEntry& e : report(text).entries) s += (s.empty() ? "" : " ") + e.name + (e.kind == IrqEntry::kIsr ? "!" : "");
    return s;
}

static std::string candidates(const std::string& text) {
    std::string s;
    for (const IrqCandidate& c : report(text).candidates) s += c.global + ": " + c.what.substr(0, c.what.find(';')) + "\n";
    return s;
}

int main() {
    const std::string use = "void EXTI0_IRQHandler(void) { g = 1; }\nint main(void) { return g; }\n";

    // Lines joined by a backslash, ended as Windows ends them: a macro's body is no code.
    const std::string macro = "#define SET(x) do { \\\n    x = 1; \\\n} while (0)\nvolatile int g;\n";
    std::string crlf;
    for (const char c : macro + use) crlf += c == '\n' ? std::string("\r\n") : std::string(1, c);
    check("a macro of several lines", shared(macro + use), "g:4v");
    check("a macro of several lines, CRLF", shared(crlf), "g:4v");
    check("a string and a comment over two lines", shared("const char *s = \"a\\\r\nb\"; // c \\\r\n int h;\nvolatile int g;\n" + use), "g:4v");

    // Interrupts by registration and by AVR's macro.
    check("Zephyr's IRQ_CONNECT: its third argument", entries("static void on_uart(const void *arg) { }\nint main(void) { IRQ_CONNECT(DT_IRQN(N), 2, on_uart, DEVICE_DT_GET(N), 0); }\n"), "main on_uart!");
    const std::string avr = "volatile int g, h;\nISR(TIMER1_OVF_vect) { g++; }\nISR(USART_RX_vect, ISR_NOBLOCK) { h++; }\nint main(void) { return g + h; }\n";
    check("a startup file's Reset_Handler, which calls main: no interrupt", entries("extern int _sbss, _ebss;\nvoid Default_Handler(void) { for (;;) {} }\nvoid Reset_Handler(void) { for (int *p = &_sbss; p < &_ebss; ) *p++ = 0; main(); for (;;) {} }\nvoid SysTick_Handler(void) { }\nint main(void) { }\n"), "main SysTick_Handler!");
    check("AVR's handlers, each by its vector", entries(avr), "main TIMER1_OVF_vect! USART_RX_vect!");
    check("and what each writes", shared(avr), "g:1v h:1v");

    // Volatile by CMSIS's names.
    check("__IO is volatile", shared("__IO uint32_t g;\n" + use) + " " + shared("static __IOM int g;\n" + use), "g:1v g:1v");
    check("and so not said", candidates("__IO uint32_t g;\n" + use).find("isn't volatile") == std::string::npos ? "" : "said", "");

    // Attributes, before, between and after.
    check("an attribute first", shared("static __attribute__((section(\".dma\"))) volatile uint32_t g;\n" + use), "g:1v");
    check("an attribute last", shared("volatile uint8_t g[4] __attribute__((aligned(4)));\n" + use), "g:1v");
    check("alignas, [[...]] and __declspec", shared("alignas(32) volatile int g;\n" + use) + " " + shared("[[maybe_unused]] static volatile int g;\n" + use) + " " + shared("__declspec(align(4)) volatile int g;\n" + use),
          "g:1v g:1v g:1v");
    check("a packed struct's", shared("struct __attribute__((packed)) S { int a; } __attribute__((aligned(4))) g;\n" + use), "g:1");
    check("a function with one is named by its own name", entries("volatile int g;\n__attribute__((section(\".ram\"))) void DMA_IRQHandler(void) { g = 1; }\n__attribute__((interrupt(\"IRQ\"))) void tick(void) { g = 2; }\n"), "DMA_IRQHandler! tick!");
    check("a prototype is no global", shared("void g(int) __attribute__((weak));\n" + use), "");

    // Structs: initialized, defined with the variable, returned.
    check("a struct with an initializer", shared("struct Cfg { int a; };\nstruct Cfg g = { .a = 1 };\n" + use), "g:2");
    check("an array of them, its size a macro's", shared("struct Cfg g[COUNT(3)] = { { 1 } };\n" + use), "g:1");
    check("defined with it, qualified", shared("static volatile struct { int a; } g;\n" + use), "g:1v");
    check("a constant table is none", shared("static const struct { int a; } g[] = { { 1 } };\n" + use), "");
    check("a typedef is none", shared("typedef struct { int a; } g;\n" + use), "");
    check("an enum's names are none", shared("enum mode { A, B };\nenum mode g = A;\n" + use), "g:2");
    const std::string ring = "volatile int g;\nstruct ring *next(void) { g++; return 0; }\nvoid EXTI0_IRQHandler(void) { next(); }\nint main(void) { return g; }\n";
    check("a function that returns a struct", shared(ring) + " " + std::to_string(report(ring).functions), "g:1v 3");

    // C++: a member's and a class's functions followed, their variables not taken for globals.
    const std::string cpp = "volatile int g, count;\nvoid Motor::step() { g++; }\nvoid Lamp::step() { count++; }\nvoid step() { count++; }\nMotor motor;\n";
    check("x.f()", shared(cpp + "void EXTI0_IRQHandler() { motor.step(); }\nint main() { return g; }\n"), "g:1v");
    check("p->f()", shared(cpp + "void EXTI0_IRQHandler() { m->step(); }\nint main() { return g; }\n"), "g:1v");
    check("C::f(): that class's", shared(cpp + "void EXTI0_IRQHandler() { Motor::step(); }\nint main() { return g + count; }\n"), "g:1v");
    check("::f(): the plain one", shared(cpp + "void EXTI0_IRQHandler() { ::step(); }\nint main() { return g + count; }\n"), "count:1v");
    check("this->f() and f() in a class: its own", shared(cpp + "void Motor::run() { this->step(); }\nvoid Motor::go() { step(); }\nvoid EXTI0_IRQHandler() { Motor::run(); }\nvoid EXTI1_IRQHandler() { Motor::go(); }\nint main() { return count; }\n"), "g:1v");
    check("a function a pointer in a struct calls is no plain one", shared("volatile int g;\nvoid step(void) { g++; }\nvoid EXTI0_IRQHandler(void) { ops->step(); }\nint main(void) { return g; }\n"), "");
    check("a member's variable is no global", shared("volatile int g;\nvoid EXTI0_IRQHandler(void) { s.g = 1; p->g = 2; }\nint main(void) { return g; }\n"), "");
    check("a critical section round a member's call", candidates("volatile int g;\nvoid Motor::step() { g++; }\nvoid EXTI0_IRQHandler() { g = 0; }\nint main() { __disable_irq(); motor.step(); __enable_irq(); }\n"), "");

    // Two interrupts, one writing, whichever is defined first; said once.
    const std::string writes = "void EXTI1_IRQHandler(void) { g = 1; }\n", reads = "void EXTI0_IRQHandler(void) { use(g); }\n";
    const std::string said = "g: EXTI1_IRQHandler and EXTI0_IRQHandler (both interrupts) use g and EXTI1_IRQHandler writes it: a race if one can preempt the other (their priorities differ)\n";
    check("the writer first", candidates("volatile int g;\n" + writes + reads), said);
    check("the reader first", candidates("volatile int g;\n" + reads + writes), said);
    check("both writing: once", std::to_string(std::ranges::count(candidates("volatile int g;\n" + writes + "void EXTI2_IRQHandler(void) { g = 2; }\n"), '\n')), "1");

    // Two files' static functions of one name: a call, and a registration, mean their own file's.
    {
        const std::string head = "static void update(void) { ", tail = " }\n";
        const IrqReport two = irq_share({{"a.c", "volatile int a;\n" + head + "a++;" + tail + "int main(void) { update(); return b; }\n"},
                                         {"b.c", "volatile int b;\n" + head + "b++;" + tail + "void EXTI0_IRQHandler(void) { update(); }\n"}});
        std::string got;
        for (const IrqGlobal& g : two.globals) got += g.name + " ";
        check("a call: its own file's", got, "b ");
        const std::string task = "static void run(void *p) { ";
        const IrqReport tasks = irq_share({{"a.c", "int a;\n" + task + "a++; }\nvoid start_a(void) { xTaskCreate(run, \"a\", 128, 0, 1, 0); }\n"},
                                           {"b.c", task + "a++; }\nvoid start_b(void) { xTaskCreate(run, \"b\", 128, 0, 1, 0); }\n"}});
        got.clear();
        for (const IrqEntry& e : tasks.entries) got += e.name + "@" + e.path + " ";
        check("a task: each file's own", got, "run@a.c run@b.c ");
        check("and what they share", tasks.globals.size() == 1 ? tasks.globals[0].name : std::to_string(tasks.globals.size()), "a");
    }

    if (!failed) std::printf("irqshare: all passed\n");
    return failed ? 1 : 0;
}

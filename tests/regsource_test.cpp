// A chip's registers found in source (regsource.hpp): as CMSIS, the Pico
// SDK, GigaDevice, SiFive, ESP-IDF, LiteX and Rust's PAC crates write them,
// and through a project's own macros to a register's address, on an Arm and
// a RISC-V chip's SVD; the fields a line names; a value in words; and the
// spans that read them, which never take in what lies between two.
#include <cstdio>
#include <string>

#include "regsource.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::shared_ptr<const Svd> svd_of(const std::string& peripherals) {
    auto s = std::make_shared<Svd>();
    std::string why;
    if (!svd_read("<?xml version=\"1.0\"?><device><name>X</name><size>32</size><peripherals>" + peripherals + "</peripherals></device>", s.get(), &why)) check("an SVD read", why, "");
    return s;
}

static std::string field(const char* name, int lsb, int width = 1, const char* values = "") {
    return "<field><name>" + std::string(name) + "</name><bitOffset>" + std::to_string(lsb) + "</bitOffset><bitWidth>" + std::to_string(width) + "</bitWidth>" + values + "</field>";
}

static std::string reg(const char* name, const char* offset, const std::string& fields = "", const char* more = "") {
    return "<register><name>" + std::string(name) + "</name><addressOffset>" + offset + "</addressOffset>" + more + (fields.empty() ? "" : "<fields>" + fields + "</fields>") + "</register>";
}

static std::string periph(const char* name, const char* base, const std::string& regs, const char* group = "") {
    return "<peripheral><name>" + std::string(name) + "</name><groupName>" + group + "</groupName><baseAddress>" + base + "</baseAddress><registers>" + regs + "</registers></peripheral>";
}

// "GPIOA.ODR[OD5]@8-19", a register each.
static std::string found(const RegIndex& ix, std::string_view line, const RegMacros& m = {}, std::string_view lang = "c", bool where = false) {
    std::string out;
    for (const RegUse& u : ix.find(line, m, lang)) {
        out += (out.empty() ? "" : " ") + reg_name(u, true);
        if (!u.fields.empty()) {
            out += "[";
            for (size_t i = 0; i < u.fields.size(); ++i) out += (i ? "," : "") + u.fields[i]->name;
            out += "]";
        }
        if (where) out += "@" + std::to_string(u.begin) + "-" + std::to_string(u.end);
    }
    return out;
}

static std::string words(const std::vector<RegWord>& w) {
    std::string out;
    for (const RegWord& x : w) out += x.kind == RegWord::kChanged ? "*" + x.text + "*" : x.text;
    return out;
}

int main() {
    // An Arm chip (names as ST's SVDs have them).
    const std::string moder = field("MODER5", 10, 2, "<enumeratedValues><enumeratedValue><name>Output</name><value>1</value></enumeratedValue></enumeratedValues>") + field("MODER6", 12, 2);
    const RegIndex arm(svd_of(periph("GPIOA", "0x40020000", reg("MODER", "0x0", moder) + reg("ODR", "0x14", field("ODR5", 5) + field("ODR6", 6)) + reg("BSRR", "0x18", "", "<access>write-only</access>"), "GPIO") +
                              periph("GPIOB", "0x40020400", reg("MODER", "0x0", moder) + reg("IDR", "0x10", field("IDR5", 5)), "GPIO") +
                              periph("RCC", "0x40023800", reg("RCC_CR", "0x0", field("HSEON", 16)) + reg("RCC_AHB1ENR", "0x30", field("GPIOAEN", 0) + field("GPIOBEN", 1))) +
                              periph("USART2", "0x40004400", reg("CR1", "0xC", field("UE", 13) + field("TE", 3)) + reg("CR2", "0x10", field("STOP", 12, 2)) + reg("DR", "0x4"), "USART") +
                              periph("NVIC", "0xE000E100", "<register><dim>3</dim><dimIncrement>4</dimIncrement><name>ISER[%s]</name><addressOffset>0</addressOffset></register>")));
    check("CMSIS", found(arm, "    GPIOA->ODR ^= (1u << 5);", {}, "c", true), "GPIOA.ODR[ODR5]@4-14");
    check("a field by its macro", found(arm, "GPIOA->MODER |= GPIO_MODER_MODER5_0;"), "GPIOA.MODER[MODER5]");
    check("a register that has its peripheral's name in the SVD", found(arm, "RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN;"), "RCC.RCC_AHB1ENR[GPIOAEN]");
    check("two on a line", found(arm, "GPIOA->ODR = GPIOB->IDR;"), "GPIOA.ODR GPIOB.IDR");
    check("a mask's and a position's names", found(arm, "USART2->CR1 = USART_CR1_UE_Msk | (1 << USART_CR1_TE_Pos);"), "USART2.CR1[UE,TE]");
    check("a field's value", found(arm, "USART2->CR2 |= USART_CR2_STOP_1;"), "USART2.CR2[STOP]");
    check("one of an array", found(arm, "NVIC->ISER[1] = 1 << 6;"), "NVIC.ISER1");
    check("(which, not known)", found(arm, "NVIC->ISER[irq >> 5] = 1;"), "");
    check("not in a comment, a string or a macro's definition", found(arm, "// GPIOA->ODR") + found(arm, "puts(\"GPIOA->ODR\");") + found(arm, "#define LED GPIOA->ODR") + found(arm, "x = 1; /* GPIOA->ODR */"), "");
    check("a variable's member is no register", found(arm, "gpioa.odr = 1; self.usart2.dr = 2;"), "");
    check("Rust's PAC crates", found(arm, "dp.GPIOA.odr.modify(|_, w| w.odr5().set_bit());", {}, "rust"), "GPIOA.ODR[ODR5]");
    check("(a name it was moved to)", found(arm, "gpioa.moder.write(|w| w.moder6().bits(1));", {}, "rust"), "GPIOA.MODER[MODER6]");
    check("(a method each, and through its pointer)", found(arm, "p.USART2.cr1().read(); let o = (*GPIOA::ptr()).odr.read();", {}, "rust"), "USART2.CR1 GPIOA.ODR");

    // The project's macros, and those of the headers it includes.
    RegMacros m;
    std::vector<std::string> inc;
    reg_macros("#include \"board.h\"\n#  include <stm32f4xx.h>\n#define LED_PORT GPIOA /* the green one */\n#define LED_PIN 5\n"
               "#define PERIPH_BASE 0x40000000UL\n#define AHB1_BASE (PERIPH_BASE + 0x00020000UL)\n"
               "#define LED_OUT (*(volatile uint32_t *)(AHB1_BASE + 0x14))\n#define REG32(a) (*((volatile unsigned int *)(a)))\n"
               "#define GPIO_IN(port) \\\n    REG32(0x40020000 + (port) * 0x400 + 0x10)\n#define AROUND AROUND\n",
               &m, &inc);
    check("the files a text includes", inc.size() == 2 ? inc[0] + " " + inc[1] : "", "board.h stm32f4xx.h");
    check("a port by another name, its pin's bit", found(arm, "LED_PORT->ODR ^= 1u << LED_PIN;", m, "c", true), "GPIOA.ODR[ODR5]@0-13");
    check("by address", found(arm, "LED_OUT |= 1 << 6;", m, "c", true), "GPIOA.ODR[ODR6]@0-7");
    check("a macro that takes a port", found(arm, "if (GPIO_IN(1) & (1 << 5)) AROUND;", m), "GPIOB.IDR[IDR5]");
    check("an address written out", found(arm, "*(volatile uint32_t *)0x40020014 = 0;"), "GPIOA.ODR");
    check("(one of nothing)", found(arm, "*(volatile uint32_t *)0x50000000 = 0;"), "");

    // RISC-V chips, each vendor's way.
    const RegIndex fe310(svd_of(periph("GPIO", "0x10012000", reg("input_val", "0x0") + reg("output_en", "0x8") + reg("output_val", "0xC")) +
                                periph("UART0", "0x10013000", reg("txdata", "0x0", field("data", 0, 8) + field("full", 31)) + reg("txctrl", "0x8", field("enable", 0) + field("counter", 16, 3)) + reg("rxdata", "0x4"))));
    check("SiFive's freedom-metal", found(fe310, "GPIO_REG(GPIO_OUTPUT_VAL) ^= (1 << 19); UART0_REG(UART_REG_TXCTRL) |= UART_TXCTRL_ENABLE;"), "GPIO.output_val UART0.txctrl[enable]");
    RegMacros sifive;
    reg_macros("#define _REG32(p, i) (*(volatile uint32_t *) ((p) + (i)))\n#define UART0_CTRL_ADDR _AC(0x10013000,UL)\n#define UART0_BASE 0x10013000\n#define UART_TX 0x00\n#define SERIAL_OUT _REG32(UART0_BASE, UART_TX)\n", &sifive);
    check("(and by address)", found(fe310, "while (SERIAL_OUT & 0x80000000);", sifive), "UART0.txdata");
    const RegIndex gd32(svd_of(periph("GPIOA", "0x40010800", reg("OCTL", "0xC", field("OCTL1", 1)), "GPIO") + periph("GPIOC", "0x40011000", reg("OCTL", "0xC", field("OCTL13", 13)), "GPIO") + periph("RCU", "0x40021000", reg("APB2EN", "0x18", field("PCEN", 4)))));
    check("GigaDevice", found(gd32, "GPIO_OCTL(GPIOC) ^= BIT(13); RCU_APB2EN |= RCU_APB2EN_PCEN;"), "GPIOC.OCTL RCU.APB2EN[PCEN]");
    const RegIndex esp(svd_of(periph("GPIO", "0x60004000", reg("OUT", "0x4") + reg("ENABLE_W1TS", "0x24"))));
    check("ESP-IDF", found(esp, "REG_WRITE(GPIO_ENABLE_W1TS_REG, BIT(2)); GPIO.out = 4;"), "GPIO.ENABLE_W1TS GPIO.OUT");
    check("(a value of its struct's)", found(esp, "x = GPIO.out.val;"), "GPIO.OUT");
    const RegIndex litex(svd_of(periph("LEDS", "0xF0001000", reg("OUT", "0x0")) + periph("TIMER0", "0xF0002000", reg("EV_PENDING", "0x10"))));
    check("LiteX", found(litex, "leds_out_write(leds_out_read() ^ 1); csr_read(CSR_TIMER0_EV_PENDING_ADDR);"), "LEDS.OUT TIMER0.EV_PENDING");
    const RegIndex pico(svd_of(periph("SIO", "0xd0000000", reg("GPIO_OUT", "0x10")) + periph("UART0", "0x40034000", reg("UARTDR", "0x0") + reg("UARTFR", "0x18", field("BUSY", 3))) + periph("UART1", "0x40038000", reg("UARTFR", "0x18"))));
    check("the Pico SDK", found(pico, "while (uart0_hw->fr & UART_UARTFR_BUSY_BITS) sio_hw->gpio_out = 1;"), "UART0.UARTFR[BUSY] SIO.GPIO_OUT");

    // Values in words.
    const std::vector<RegUse> odr = arm.find("GPIOA->ODR ^= (1u << 5);", {}), mod = arm.find("GPIOA->MODER = 0;", {});
    const u64 was = 0x40;
    if (odr.size() == 1 && mod.size() == 1) {
        check("the field the line names", words(reg_words(odr[0], 0x20, nullptr, false)), "ODR = 0x00000020  ODR5=1");
        check("what changed", words(reg_words(odr[0], 0x20, &was, true)), "GPIOA.ODR = *0x00000020*  ODR5=*1*");
        check("a value's name; those not zero", words(reg_words(mod[0], 0x2400, nullptr, false)), "MODER = 0x00002400  MODER6=2  MODER5=Output");
        check("no more than fit", words(reg_words(mod[0], 0x2400, nullptr, false, 1)), "MODER = 0x00002400  MODER6=2  +1");
        check("none that is not zero", words(reg_words(mod[0], 0, nullptr, false)), "MODER = 0x00000000");
    } else {
        check("the lines' registers", std::to_string(odr.size()) + " " + std::to_string(mod.size()), "1 1");
    }

    // What may not be read, and what is read together.
    check("a register whose read takes a byte away", reg_unread(*fe310.named("UART0", "rxdata")), "not read: reading it changes it");
    check("(ST's too)", reg_unread(*arm.named("USART2", "DR")), "not read: reading it changes it");
    check("(the Pico's)", reg_unread(*pico.named("UART0", "UARTDR")), "not read: reading it changes it");
    check("one that cannot be read", reg_unread(*arm.named("GPIOA", "BSRR")), "write only");
    check("one that can", reg_unread(*arm.named("GPIOA", "ODR")), "");
    std::string spans;
    SvdRegister half;
    half.address = 0x40000002, half.size = 16;
    SvdRegister wide;
    wide.address = 0x50000000, wide.size = 64;
    for (const LiveSpan& s : reg_spans({fe310.named("UART0", "txctrl"), fe310.named("UART0", "txdata"), arm.named("USART2", "CR1"), arm.named("USART2", "CR2"), &half, &wide, arm.named("USART2", "CR1")}))
        spans += (spans.empty() ? "" : " ") + [&] { char b[48]; std::snprintf(b, sizeof b, "%llx+%u/%u", static_cast<unsigned long long>(s.addr), s.len, s.width); return std::string(b); }();
    check("neighbours read as one, never what is between two", spans, "10013000+4/32 10013008+4/32 40000002+2/16 4000440c+8/32 50000000+8/32");
    u64 v = 0;
    const std::map<u64, std::string> got{{0x4000440c, std::string("\x01\x02\x03\x04\x05\x06\x07\x08", 8)}};
    check("a register from them", reg_from(got, *arm.named("USART2", "CR2"), &v) && v == 0x08070605 ? "ok" : std::to_string(v), "ok");
    check("(one not read)", reg_from(got, *arm.named("USART2", "DR"), &v) ? "read" : "not", "not");

    // A jump from a name to its register, and every line of the firmware that names one.
    const std::string ctrl = field("en", 0) + field("irq_en", 1);
    const RegIndex soc(svd_of(periph("timer0", "0x40000000", reg("ctrl", "0x0", ctrl) + reg("load", "0x4")) + periph("timer1", "0x40001000", reg("ctrl", "0x0", ctrl) + reg("load", "0x4"))));
    const std::string header =
        "#define TIMER1_BASE 0x40001000u\n#define TIMER_CTRL_OFFSET 0x0\n#define TIMER_LOAD_OFFSET 0x4\n#define TIMER_CTRL_EN (1u << 0)\n"
        "#define REG32(a) (*(volatile uint32_t *)(a))\n#define T1_CTRL REG32(TIMER1_BASE + TIMER_CTRL_OFFSET)\n#define OTHER 7\n";
    RegMacros macros;
    reg_macros(header, &macros);
    const auto jump = [&](std::string_view line, std::string_view name) {
        const std::optional<RegUse> u = soc.at(line, line.find(name), macros);
        return !u ? std::string("none") : reg_name(*u, true) + (u->fields.empty() ? "" : "[" + u->fields[0]->name + "]");
    };
    check("a macro that is a register's address", jump("    T1_CTRL |= 1;", "T1_CTRL"), "timer1.ctrl");
    check("an address worked out", jump("REG32(TIMER1_BASE + TIMER_LOAD_OFFSET) = 5;", "REG32"), "timer1.load");
    check("an offset, of a family of two", jump("REG32(base + TIMER_LOAD_OFFSET) = 5;", "TIMER_LOAD"), "timer0.load");
    check("its own #define", jump("#define TIMER_LOAD_OFFSET 0x4", "TIMER_LOAD"), "timer0.load");
    check("a field's macro", jump("x = TIMER_CTRL_EN;", "TIMER_CTRL_EN"), "timer0.ctrl[en]");
    check("an accessor's address", jump("Xil_Out32(0x40001000 + TIMER_LOAD_OFFSET, 5);", "Xil_Out32"), "timer1.load");
    check("the kernel's, the address after the value", jump("writel(5, (void *)0x40001004);", "writel"), "timer1.load");
    check("no register", jump("int x = OTHER;", "OTHER"), "none");
    const std::vector<RegText> firmware = {
        {"/p/regs.h", header, "c"},
        {"/p/main.c", "#include \"regs.h\"\nvoid f(void) {\n    T1_CTRL = TIMER_CTRL_EN;\n    g(OTHER);\n    REG32(base + TIMER_LOAD_OFFSET) = 1;\n}\n", "c"},
        {"/p/main.rs", "fn main() {\n    dp.TIMER1.ctrl.write(|w| w.en().set_bit());\n}\n", "rust"},
    };
    const auto lines_of = [&](const char* p, const char* r) {
        std::string out;
        for (const RegHit& h : reg_hits(soc, firmware, {soc.named(p, r)})) out += h.path.substr(3) + ":" + std::to_string(h.line + 1) + (h.defines ? "# " : " ");
        return out;
    };
    check("a register's lines", lines_of("timer1", "ctrl"), "main.c:3 main.rs:2 regs.h:2# regs.h:4# regs.h:6# ");
    check("one of a family", lines_of("timer1", "load"), "main.c:5 regs.h:3# ");

    if (!failed) std::printf("regsource: ok\n");
    return failed ? 1 : 0;
}

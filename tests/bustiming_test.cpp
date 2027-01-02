// Bus timing (bustiming.hpp) against the tables printed in data sheets and
// reference manuals: a UART's from Microchip's ATmega and ST's STM32F4,
// I2C's from ST's TIMINGR and CCR examples, CAN's from Microchip's MCP2515
// and what Espressif's driver ships for the ESP32.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "bustiming.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void yes(const std::string& what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }
static void has(const std::string& what, const std::string& got, const std::string& part) { check(what, got.find(part) != std::string::npos ? part : got, part); }

static const TimingUnit& unit(std::string_view starts, TimedBus bus) {
    for (const TimingUnit& u : timing_units())
        if (u.bus == bus && u.name.starts_with(starts)) return u;
    check("a unit", "none", std::string(starts));
    static const TimingUnit none;
    return none;
}
static TimingAsk asked(std::string_view text) {
    TimingAsk a;
    std::string why;
    if (!timing_ask_read(text, &a, &why)) check(std::string(text), why, "");
    return a;
}
static std::string reg(const TimingWay& w, std::string_view name) {
    for (const auto& [n, v] : w.set)
        if (n == name) return v.substr(0, v.find(' '));
    return "none";
}
static std::string pct(double e) {
    char b[24];
    const double r = std::round(e * 1000) / 10;
    std::snprintf(b, sizeof b, "%.1f", r == 0 ? 0 : r);
    return b;
}
static TimingAnswer solved(std::string_view name, TimedBus bus, std::string_view ask) { return timing_solve(unit(name, bus), asked(ask)); }
static const TimingWay& first(const TimingAnswer& a, const std::string& what) {
    static const TimingWay none;
    if (a.ways.empty()) check(what, a.why, "a way");
    return a.ways.empty() ? none : a.ways.front();
}

// ATmega328P's data sheet, "Examples of UBRRn Settings": UBRR and the error, for U2X 0 and 1.
static void test_atmega_uart() {
    struct Row {
        const char *clock, *baud, *n0, *e0, *n1, *e1;
    } const rows[] = {
        {"16M", "2400", "416", "-0.1", "832", "0.0"},   {"16M", "9600", "103", "0.2", "207", "0.2"},   {"16M", "14400", "68", "0.6", "138", "-0.1"}, {"16M", "19200", "51", "0.2", "103", "0.2"},
        {"16M", "28800", "34", "-0.8", "68", "0.6"},    {"16M", "38400", "25", "0.2", "51", "0.2"},     {"16M", "57600", "16", "2.1", "34", "-0.8"},  {"16M", "76800", "12", "0.2", "25", "0.2"},
        {"16M", "115200", "8", "-3.5", "16", "2.1"},    {"16M", "230400", "3", "8.5", "8", "-3.5"},     {"16M", "250k", "3", "0.0", "7", "0.0"},      {"16M", "500k", "1", "0.0", "3", "0.0"},
        {"16M", "1M", "0", "0.0", "1", "0.0"},          {"8M", "9600", "51", "0.2", "103", "0.2"},      {"8M", "57600", "8", "-3.5", "16", "2.1"},    {"8M", "115200", "3", "8.5", "8", "-3.5"},
    };
    for (const Row& r : rows)
        for (const bool twice : {false, true}) {
            const std::string what = std::string(r.clock) + "Hz " + r.baud + (twice ? " U2X" : "");
            const TimingAnswer a = solved("ATmega", TimedBus::kUart, std::string(r.clock) + " " + r.baud + (twice ? " mode==1" : " mode==0"));
            const TimingWay& w = first(a, what);
            check(what + ": UBRR", reg(w, "UBRRn"), twice ? r.n1 : r.n0);
            check(what + ": error", pct(w.error), twice ? r.e1 : r.e0);
        }
    const TimingAnswer both = solved("ATmega", TimedBus::kUart, "16MHz 115200");
    check("the better of the two first", reg(first(both, "both"), "U2Xn"), "1");
    has("8.5 % is too much", solved("ATmega", TimedBus::kUart, "16M 230400 mode==0").ways[0].wrong[0], "too far off");
}

// STM32F4's reference manual (RM0402, the USART's table for 8 MHz and oversampling by 16): the rates it makes.
static void test_stm32_uart() {
    const std::pair<const char*, const char*> rows[] = {{"19200", "19.185"}, {"38400", "38.462"}, {"57600", "57.554"}, {"115200", "115.942"}, {"230400", "228.571"}};
    for (const auto& [baud, made] : rows) {
        const TimingWay w = first(solved("STM32", TimedBus::kUart, std::string("8M ") + baud + " mode=16"), baud);
        char b[24];
        std::snprintf(b, sizeof b, "%.3f", w.rate / 1000);
        check(std::string("8 MHz ") + baud, b, made);
    }
    // 36 MHz: 19.5 is 115.385k (RM0008); one step up is as near, from below. 84 MHz, 115200: 45.5625 is 0x2D9.
    const TimingAnswer a = solved("STM32", TimedBus::kUart, "36M 115200 mode=16 n=19.5");
    check("36 MHz", a.ways.empty() ? "" : a.ways[0].set[1].second, "312 (0x138)");
    check("its error", pct(first(a, "36 MHz").error), "0.2");
    check("84 MHz", first(solved("STM32", TimedBus::kUart, "84M 115200 mode=16"), "84").set[1].second, "729 (0x2D9)");
    // By 8 the fraction's three bits stand alone: 8 MHz / (8 * 8.625) is 115942, BRR 0x85.
    check("oversampling by 8", first(solved("STM32", TimedBus::kUart, "8M 115200 mode=8"), "by 8").set[1].second, "133 (0x85)");
}

static void test_other_uarts() {
    const TimingWay pl = first(solved("RP2040", TimedBus::kUart, "125M 115200"), "PL011");  // (the SDK's uart_set_baudrate: 67 and 52)
    check("the PL011's", reg(pl, "UARTIBRD") + " " + reg(pl, "UARTFBRD"), "67 52");
    const TimingWay esp = first(solved("ESP32", TimedBus::kUart, "80M 115200"), "ESP32");  // (694 and 7)
    check("the ESP32's", reg(esp, "UART_CLKDIV") + " " + reg(esp, "UART_CLKDIV_FRAG"), "694 7");
    // (An ESP32-S3's CLKDIV has 12 bits: 9600 baud needs its other divider.)
    const TimingWay s3 = first(solved("ESP32-S3", TimedBus::kUart, "80M 9600"), "ESP32-S3");
    yes("an ESP32-S3's in 12 bits", std::atoi(reg(s3, "UART_CLKDIV").c_str()) < 4096 && std::atoi(reg(s3, "UART_SCLK_DIV_NUM").c_str()) >= 2 && std::fabs(s3.rate - 9600) < 1);
}

static void test_spi() {
    const TimingWay st = first(solved("STM32", TimedBus::kSpi, "84M 10M"), "STM32");
    check("never faster than asked: 84 / 16", reg(st, "BR") + " " + timing_hz(st.rate), "3 5.25 MHz");
    const std::pair<const char*, const char*> avr[] = {{"8M", "1 0"}, {"4M", "0 0"}, {"2M", "1 1"}, {"1M", "0 1"}, {"500k", "1 2"}, {"250k", "0 2"}, {"125k", "0 3"}};  // (the data sheet's table 18-5)
    for (const auto& [rate, want] : avr) {
        const TimingWay w = first(solved("ATmega", TimedBus::kSpi, std::string("16M ") + rate), rate);
        check(std::string("ATmega ") + rate, reg(w, "SPI2X") + " " + reg(w, "SPR"), want);
    }
    const TimingWay pl = first(solved("RP2040", TimedBus::kSpi, "125M 1M"), "PL022");
    check("two dividers", reg(pl, "SSPCPSR") + " * " + reg(pl, "SCR") + " " + timing_hz(pl.rate), "2 * 62 992.063 kHz");
    const TimingWay esp = first(solved("ESP32", TimedBus::kSpi, "80M 80M"), "ESP32");
    check("the clock itself", reg(esp, "SPI_CLK_EQU_SYSCLK"), "1");
}

// SPI's rate is the most its device takes: where a divider runs out, the next
// that is slow enough is the answer, never a nearer one that is too fast.
static void test_spi_ceiling() {
    const TimingWay esp = first(solved("ESP32 SPI", TimedBus::kSpi, "80M 70M"), "80 MHz to 70");
    check("80 MHz to 70: not the clock itself", timing_hz(esp.rate) + " " + reg(esp, "SPI_CLKDIV_PRE") + " " + reg(esp, "SPI_CLKCNT_N"), "40 MHz 0 1");
    check("the S3's too", timing_hz(first(solved("ESP32-S3", TimedBus::kSpi, "80M 70M"), "S3").rate), "40 MHz");
    const TimingWay avr = first(solved("ATmega", TimedBus::kSpi, "16M 450k"), "16 MHz to 450 k");
    check("16 MHz to 450 k: not SPI2X's last, 500 k", timing_hz(avr.rate) + " " + reg(avr, "SPI2X") + " " + reg(avr, "SPR"), "250 kHz 0 2");
    const TimingWay pl = first(solved("RP2040", TimedBus::kSpi, "125M 244k"), "125 MHz to 244 k");
    check("125 MHz to 244 k: not 2 * 256", timing_hz(pl.rate) + " " + reg(pl, "SSPCPSR") + " " + reg(pl, "SCR"), "242.248 kHz 4 128");

    // Nothing slow enough: no way at all, and the closest said with its dividers.
    const TimingAnswer slow = solved("ATmega", TimedBus::kSpi, "16M 1k");
    check("none chosen", std::to_string(slow.ways.size()), "0");
    check("why", slow.why, "no dividers of it keep to 1 kbit/s out of 16 MHz\nclosest: 125 kbit/s (n = 128), too fast: not chosen");
    const TimingAnswer two = solved("RP2040", TimedBus::kSpi, "125M 1k");
    check("with two dividers", std::to_string(two.ways.size()) + " " + two.why, "0 no dividers of it keep to 1 kbit/s out of 125 MHz\nclosest: 1.92237 kbit/s (pre = 254, n = 256), too fast: not chosen");
    const TimingAnswer st = solved("STM32", TimedBus::kSpi, "84M 300k");
    check("an STM32's", std::to_string(st.ways.size()) + " " + st.why, "0 no dividers of it keep to 300 kbit/s out of 84 MHz\nclosest: 328.125 kbit/s (n = 256), too fast: not chosen");
    const TimingAnswer mode = solved("ATmega", TimedBus::kSpi, "16M 450k mode==1");
    check("only the mode asked for", std::to_string(mode.ways.size()) + " " + mode.why, "0 no dividers of \"SPI2X = 1\" keep to 450 kbit/s out of 16 MHz\nclosest: 500 kbit/s (n = 32), too fast: not chosen");
    std::string page;
    for (const TimingLine& l : timing_page(unit("ATmega", TimedBus::kSpi), asked("16M 1k"), slow, 0, 0)) {
        page += l.text + "\n";
        yes("no row to choose", l.way < 0);
    }
    has("the page says it is a ceiling", page, "at most 1 kbit/s from 16 MHz");
    has("the page says why", page, "! no dividers of it keep to 1 kbit/s");
    has("and the closest, on a line of its own", page, "\n  closest: 125 kbit/s (n = 128), too fast: not chosen\n");
    yes("and offers no row", page.find("Enter") == std::string::npos);

    // Dividers said already are shown as they are, and marked where they are too fast.
    const TimingWay said = first(solved("ESP32 SPI", TimedBus::kSpi, "80M 70M n=1"), "checked");
    check("checked: too fast", timing_hz(said.rate) + ": " + (said.wrong.empty() ? "" : said.wrong[0]), "80 MHz: faster than the 70 Mbit/s asked for");
    check("checked: slow enough", std::to_string(first(solved("ESP32 SPI", TimedBus::kSpi, "80M 70M pre=1 n=2"), "checked").wrong.size()), "0");

    // Every SPI built in, and one with a fraction, against all its dividers tried one by one.
    std::vector<std::string> errors;
    std::vector<TimingUnit> units = timing_units_read(R"({"units": [{"name": "fractional", "bus": "spi", "hz": 100000000,
      "modes": [{"times": 2, "pre": {"values": [1, 3, 10]}, "n": {"from": 1.5, "to": 9, "step": 0.25}, "set": {"N": "n * 4"}}]}]})", &errors);
    check("read", std::to_string(errors.size()), "0");
    for (const TimingUnit& u : timing_units())
        if (u.bus == TimedBus::kSpi) units.push_back(u);
    check("the SPIs", std::to_string(units.size()), "6");
    for (const TimingUnit& u : units) {
        std::vector<double> made;
        for (const TimingMode& m : u.modes)
            for (size_t i = 0; i < m.pre.size(); ++i)
                for (size_t k = 0; k < m.n.size(); ++k) made.push_back(u.hz / (m.times * m.pre.at(i) * m.n.at(k)));
        const double slowest = *std::ranges::min_element(made), fastest = *std::ranges::max_element(made);
        std::vector<double> rates = {slowest * 0.5, slowest * 0.999, slowest, fastest, fastest * 3};
        for (double r = slowest; r < fastest * 1.2; r *= 1.37) rates.push_back(r);
        for (size_t i = 0; i < made.size(); i += 1 + made.size() / 40) rates.push_back(made[i]);  // (exact ones)
        for (const double r : rates) {
            double best = 0;
            for (const double x : made)
                if (x <= r * (1 + 1e-9)) best = std::max(best, x);
            TimingAsk a;
            a.clock = u.hz, a.rate = r;
            const TimingAnswer got = timing_solve(u, a);
            const std::string what = u.name + " at most " + std::to_string(r);
            check(what, got.ways.empty() ? "none" : timing_hz(got.ways[0].rate), best > 0 ? timing_hz(best) : "none");
            yes(what + ": says why, or has a way", got.ways.empty() != got.why.empty());
            for (const TimingWay& w : got.ways) yes(what + ": each way under it", w.rate <= r * (1 + 1e-8) && w.wrong.empty());
        }
    }
}

// Which units are a board's chip's: the closest name of each bus.
static void test_chips() {
    const auto of = [](const char* chip) {
        std::string out;
        for (const TimingUnit& u : timing_units())
            if (timing_of_chip(u, chip, timing_units())) out += (out.empty() ? "" : "; ") + u.name;
        return out;
    };
    check("an ESP32-S3, as a probe names it", of("ESP32-S3"), "ESP32-S3, C, H and P UART; ESP32-S3, C, H and P SPI; ESP32-S3, C, H and P I2C; ESP32-S2, S3, C3, C6, H2, P4 TWAI");
    check("an ESP32-S2", of("esp32s2"), "ESP32 UART; ESP32 SPI; ESP32-S2 I2C; ESP32-S2, S3, C3, C6, H2, P4 TWAI");
    check("an ESP32", of("esp32"), "ESP32 UART; ESP32 SPI; ESP32 I2C; ESP32 TWAI");
    check("an STM32F4", of("STM32F411CEUx"), "STM32 USART (F0 to H7, G and L); STM32 SPI; STM32 I2C with CCR (F1, F2, F4, L1); STM32 bxCAN (F0 to F7, L4)");
    check("none said", of(""), "");
}

static void test_i2c() {
    // ST's TIMINGR examples (RM0091, 48 MHz): 100 kHz as it is set, with edges that make its period the 10 us it says.
    const TimingAnswer a = solved("STM32 I2C with TIMINGR", TimedBus::kI2c, "48M 100k pre=12 low=20 high=16 rise=700 fall=217");
    const TimingWay w = first(a, "TIMINGR");
    check("SCL low and high, as the manual has them", std::to_string(std::lround(w.low_ns)) + " " + std::to_string(std::lround(w.high_ns)), "5000 4000");
    check("nothing against it", std::to_string(w.wrong.size()), "0");
    check("PRESC, SCLL, SCLH", reg(w, "PRESC") + " " + reg(w, "SCLL") + " " + reg(w, "SCLH"), "11 19 15");
    const TimingWay f = first(solved("STM32 I2C with TIMINGR", TimedBus::kI2c, "48M 400k rise=100 fall=10"), "fast mode");
    yes("fast mode kept to", f.wrong.empty() && f.low_ns >= 1300 && f.high_ns >= 600 && f.rate <= 400e3 * 1.0001 && f.rate > 390e3);
    // The F1 and F4's (RM0090's example: 8 MHz, 100 kHz: CCR 0x28, TRISE 9).
    const TimingWay c = first(solved("STM32 I2C with CCR", TimedBus::kI2c, "8M 100k"), "CCR");
    check("CCR and TRISE", reg(c, "CCR") + " " + reg(c, "TRISE") + " " + reg(c, "FREQ"), "40 9 8");
    const TimingWay c4 = first(solved("STM32 I2C with CCR", TimedBus::kI2c, "42M 400k mode=2:1"), "CCR fast");
    check("fast mode, 2:1", reg(c4, "CCR") + " " + reg(c4, "TRISE"), "35 13");
    // ATmega: SCL = F / (16 + 2 TWBR prescaler): 72 and 12 at 16 MHz.
    const TimingWay t = first(solved("ATmega", TimedBus::kI2c, "16M 100k"), "TWI");
    check("TWBR", reg(t, "TWBR") + " " + reg(t, "TWPS"), "72 0");
    const TimingAnswer t4 = solved("ATmega", TimedBus::kI2c, "16M 400k");
    check("TWBR at 400 kHz, slow enough for fast mode's low", reg(first(t4, "TWI"), "TWBR") + " " + timing_hz(first(t4, "TWI").rate), "13 380.952 kHz");
    std::string twelve;
    for (const TimingWay& x : t4.ways)
        if (reg(x, "TWBR") == "12" && !x.wrong.empty()) twelve = x.wrong[0];
    check("the nearest one is there too, and what is wrong with it", twelve, "SCL is low for 1250 ns, and fast mode asks for 1300");
    check("100 kHz", timing_hz(first(a, "TIMINGR").rate), "99.9967 kHz");
    // An ESP32-S3's: two high periods that add up, as its SCL was measured on a
    // board (the RMT at 80 MHz: 63, 20 and 16 give 64 and 36 clocks of 25 ns, its
    // glitch filter on or off; the ESP32's own way, 63 and 29, gave 64 and 33).
    const TimingWay s3 = first(solved("ESP32-S3", TimedBus::kI2c, "40M 400k"), "ESP32-S3");
    check("an ESP32-S3's", reg(s3, "I2C_SCLK_DIV_NUM") + " " + reg(s3, "I2C_SCL_LOW_PERIOD") + " " + reg(s3, "I2C_SCL_HIGH_PERIOD") + " " + reg(s3, "I2C_SCL_WAIT_HIGH_PERIOD"), "0 63 20 16");
    // (Measured too: 9 and 11 give 20 clocks; 373 and 127 give 500.)
    const TimingWay fast = first(solved("ESP32-S3", TimedBus::kI2c, "40M 1M low=20 high=20"), "ESP32-S3 at 1 MHz");
    check("a short one", reg(fast, "I2C_SCL_HIGH_PERIOD") + " " + reg(fast, "I2C_SCL_WAIT_HIGH_PERIOD"), "9 11");
    const TimingWay slow = first(solved("ESP32-S3", TimedBus::kI2c, "40M 40k pre=1 low=500 high=500"), "ESP32-S3 at 40 kHz");
    check("a long one", reg(slow, "I2C_SCL_HIGH_PERIOD") + " " + reg(slow, "I2C_SCL_WAIT_HIGH_PERIOD"), "373 127");
    has("a rate it is not made for", solved("ATmega", TimedBus::kI2c, "16M 1M").why, "is no rate it is made for");
}

static void test_can() {
    // STM32 bxCAN, 42 MHz, 500 kbit/s: 6 * (1 + 11 + 2) is 85.7 %, 14 quanta; 87.5 % wants 16 or 8, which 42 MHz has not.
    const TimingWay st = first(solved("STM32 bxCAN", TimedBus::kCan, "42M 500k"), "bxCAN");
    check("42 MHz, 500k", reg(st, "BRP") + " " + reg(st, "TS1") + " " + reg(st, "TS2") + " " + pct(st.error), "5 10 1 0.0");
    const TimingWay s8 = first(solved("STM32 bxCAN", TimedBus::kCan, "36M 500k sample=87.5"), "bxCAN");
    yes("36 MHz, 500k", s8.error == 0 && s8.sample > 0.86 && s8.sample < 0.89);
    // MCP2515's data sheet, "Bit Time Configuration Example": 20 MHz, BRP 4, 16 quanta: 125 kbit/s.
    const TimingWay m = first(solved("MCP2515", TimedBus::kCan, "20M 125k pre=5 seg1=9 seg2=6"), "MCP2515");
    check("MCP2515's example", timing_rate(m.rate) + " " + std::to_string(std::lround(m.sample * 1000)), "125 kbit/s 625");
    check("its registers", reg(m, "CNF3"), "5");
    const TimingWay m8 = first(solved("MCP2515", TimedBus::kCan, "8M 500k"), "MCP2515 at 8 MHz");
    check("8 MHz, 500k", pct(m8.error) + " " + std::to_string(std::lround(1 + m8.seg1 + m8.seg2)), "0.0 8");
    // ESP-IDF's TWAI_TIMING_CONFIG: 80 MHz, brp 8, 15 and 4 at 500k (80 % sampled); brp 4 at 1M.
    const TimingWay e = first(solved("ESP32", TimedBus::kCan, "80M 500k sample=80"), "TWAI");
    check("the ESP32's", reg(e, "brp") + " " + reg(e, "tseg_1") + " " + reg(e, "tseg_2"), "8 15 4");
    const TimingWay e1 = first(solved("ESP32", TimedBus::kCan, "80M 1M sample=80"), "TWAI");
    check("at 1M", reg(e1, "brp") + " " + reg(e1, "tseg_1") + " " + reg(e1, "tseg_2"), "4 15 4");
    // CAN FD on an M_CAN at 80 MHz: 500k at 80 % and 2M, one prescaler for both.
    const TimingAnswer fd = solved("Bosch M_CAN", TimedBus::kCan, "80M 500k 2M sample=80");
    yes("CAN FD", !fd.data.empty() && fd.ways[0].pre == fd.data[0].pre && fd.ways[0].error == 0 && fd.data[0].error == 0);
    check("its quanta", std::to_string(std::lround(fd.ways[0].seg1)) + " " + std::to_string(std::lround(fd.ways[0].seg2)), "127 32");
    has("none without FD", solved("MCP2515", TimedBus::kCan, "8M 500k 2M").why, "has no faster data rate");
    has("a rate too fast for its clock", solved("MCP2515", TimedBus::kCan, "8M 1M").why, "no dividers of it make 1 Mbit/s out of 8 MHz");
    // 10 MHz does not make 800 kbit/s in 8 quanta or more without an error; it is said.
    const TimingWay off = first(solved("STM32 bxCAN", TimedBus::kCan, "36M 1M pre=4 seg1=6 seg2=3"), "off");
    has("too far off", off.wrong.empty() ? "" : off.wrong.back(), "further off than CAN bears");
}

static void test_ask() {
    const auto why = [](std::string_view t) {
        TimingAsk a;
        std::string w;
        return timing_ask_read(t, &a, &w) ? "" : w;
    };
    const TimingAsk a = asked("8 MHz, 500 kbit/s sample=80");
    check("units apart", timing_hz(a.clock) + " " + timing_rate(a.rate) + " " + pct(a.sample), "8 MHz 500 kbit/s 80.0");
    has("no rate", why("8M"), "a clock and a rate are wanted");
    has("not a number", why("fast 9600"), "\"fast\" is not a clock");
    has("nothing called that", why("8M 9600 bits=3"), "nothing is called bits");
    has("no mode called that", solved("ATmega", TimedBus::kUart, "16M 9600 mode=fast").why, "no mode of it for 9.6 kbit/s is called fast");
    has("a divider it cannot have", solved("STM32 bxCAN", TimedBus::kCan, "42M 500k pre=6 seg1=20 seg2=2").why, "seg1 = 20 is none it can be (1 to 16)");
    has("too little said", solved("STM32 bxCAN", TimedBus::kCan, "42M 500k pre=6").why, "say pre=, seg1= and seg2=");
}

// A divider said to be 0 is not one left out: 0 is kept where the peripheral
// has it, refused with why where not, and never given a worked out value.
static std::string outcome(const TimingUnit& u, std::string_view ask, std::string_view registers) {
    const TimingAnswer a = timing_solve(u, asked(ask));
    if (a.ways.empty()) return a.why;
    std::string out = std::to_string(a.ways.size()) + (a.ways.size() == 1 ? " way" : " ways");
    while (!registers.empty()) {
        const size_t sp = std::min(registers.find(' '), registers.size());
        out += " " + std::string(registers.substr(0, sp)) + "=" + reg(a.ways.front(), registers.substr(0, sp));
        registers.remove_prefix(std::min(sp + 1, registers.size()));
    }
    return out;
}

static void test_zero_said() {
    struct Row {
        const char *ask, *want;
    };
    const auto rows = [](const TimingUnit& u, const char* registers, const std::vector<Row>& all) {
        for (const Row& r : all) check(u.name + ", " + r.ask, outcome(u, r.ask, registers), r.want);
    };
    // I2C with one count, where 0 is a value of it: 16 clocks a period.
    const TimingUnit& twi = unit("ATmega", TimedBus::kI2c);
    rows(twi, "TWBR TWPS", {{"16M 400k", "6 ways TWBR=13 TWPS=0"},
                            {"16M 400k n=0", "1 way TWBR=0 TWPS=0"},
                            {"16M 400k pre=1 n=0", "1 way TWBR=0 TWPS=0"},
                            {"16M 400k pre=4 n=0", "1 way TWBR=0 TWPS=1"},
                            {"16M 400k pre=1 n=72", "1 way TWBR=72 TWPS=0"},
                            {"16M 400k pre=0 n=72", "pre = 0 is none it can be (1 to 64, not all)"},
                            {"16M 400k pre=0", "pre = 0 is none it can be (1 to 64, not all)"},
                            {"16M 400k pre=1", "to check its dividers, say n= and pre="}});
    const TimingAnswer zero = timing_solve(twi, asked("16M 400k pre=1 n=0"));
    check("its rate", timing_hz(first(zero, "TWBR 0").rate), "1 MHz");
    std::string page;
    for (const TimingLine& l : timing_page(twi, asked("16M 400k pre=1 n=0"), zero, 0, 0)) page += l.text + "\n";
    has("the page's register", page, "  TWBR  0\n");
    has("and what is wrong with it", page, "! faster than fast mode's 400 kHz");
    rows(unit("STM32 I2C with CCR", TimedBus::kI2c), "CCR", {{"8M 100k n=0", "n = 0 is none it can be (4 to 4095 with \"standard mode\")"}, {"8M 100k n=40", "1 way CCR=40"}});

    // A UART's and SPI's count, which the clock is divided by.
    rows(unit("ATmega", TimedBus::kUart), "UBRRn", {{"16M 115200", "2 ways UBRRn=16"},
                                                    {"16M 115200 n=0", "n = 0 is none it can be (1 to 4096 with \"U2X = 0\")"},
                                                    {"16M 115200 pre=1 n=0", "n = 0 is none it can be (1 to 4096 with \"U2X = 0\")"},
                                                    {"16M 115200 pre=0 n=72", "pre = 0 is none it can be (only 1 with \"U2X = 0\")"},
                                                    {"16M 115200 pre=1 n=72", "2 ways UBRRn=71"}});
    rows(unit("RP2040", TimedBus::kSpi), "SSPCPSR SCR", {{"125M 1M", "8 ways SSPCPSR=2 SCR=62"},
                                                         {"125M 1M n=0", "n = 0 is none it can be (1 to 256)"},
                                                         {"125M 1M pre=2 n=0", "n = 0 is none it can be (1 to 256)"},
                                                         {"125M 1M pre=0 n=72", "pre = 0 is none it can be (2 to 254, in steps of 2)"},
                                                         {"125M 1M pre=2 n=72", "1 way SSPCPSR=2 SCR=71"}});
    // I2C's two counts.
    rows(unit("STM32 I2C with TIMINGR", TimedBus::kI2c), "PRESC SCLL SCLH", {{"48M 100k pre=12 low=0 high=16", "low = 0 is none it can be (1 to 256)"},
                                                                             {"48M 100k pre=12 low=20 high=0", "high = 0 is none it can be (1 to 256)"},
                                                                             {"48M 100k low=0", "low = 0 is none it can be (1 to 256)"},
                                                                             {"48M 100k pre=0 low=20 high=16", "pre = 0 is none it can be (1 to 16)"},
                                                                             {"48M 100k n=0", "to check its dividers, say pre=, low= and high="},
                                                                             {"48M 100k pre=12 low=20 high=16", "1 way PRESC=11 SCLL=19 SCLH=15"}});
    // CAN's segments.
    rows(unit("STM32 bxCAN", TimedBus::kCan), "BRP TS1 TS2", {{"42M 500k pre=6 seg1=0 seg2=2", "seg1 = 0 is none it can be (1 to 16)"},
                                                              {"42M 500k pre=6 seg1=11 seg2=0", "seg2 = 0 is none it can be (1 to 8)"},
                                                              {"42M 500k seg2=0", "seg2 = 0 is none it can be (1 to 8)"},
                                                              {"42M 500k pre=0 seg1=11 seg2=2", "pre = 0 is none it can be (1 to 1024)"},
                                                              {"42M 500k n=0", "to check CAN's dividers, say pre=, seg1= and seg2="},
                                                              {"42M 500k pre=6 seg1=11 seg2=2", "1 way BRP=5 TS1=10 TS2=1"}});
    // A project's own with 0 in its ranges: kept where a period is left, refused where none is.
    std::vector<std::string> errors;
    const std::vector<TimingUnit> own = timing_units_read(R"({"units": [
      {"name": "uart", "bus": "uart", "modes": [{"n": {"from": 0, "to": 9}, "set": {"N": "n"}}]},
      {"name": "split", "bus": "i2c", "modes": [{"split": true, "low": {"from": 0, "to": 99}, "high": {"from": 0, "to": 99}, "set": {"L": "low", "H": "high"}}]},
      {"name": "can", "bus": "can", "modes": [{"sjw": 1, "seg1": {"from": 0, "to": 9}, "seg2": {"from": 1, "to": 9}, "set": {"S1": "seg1", "S2": "seg2"}}]}]})", &errors);
    check("read", std::to_string(own.size()) + " " + std::to_string(errors.size()), "3 0");
    if (own.size() != 3) return;
    rows(own[0], "N", {{"1M 200k n=0", "n = 0 makes a period of no clocks, which is no rate"}, {"1M 200k n=5", "1 way N=5"}, {"1M 200k", "1 way N=5"}});
    rows(own[1], "L H", {{"1M 100k low=0 high=10", "1 way L=0 H=10"}, {"1M 100k low=10 high=0", "1 way L=10 H=0"}, {"1M 100k low=0 high=0", "low = 0 and high = 0 make a period of no clocks, which is no rate"}});
    rows(own[2], "S1 S2", {{"1M 100k seg1=0 seg2=9", "1 way S1=0 S2=9"}});

    // Edges said to take no time are not the specification's longest; none said are.
    const TimingUnit& ccr = unit("STM32 I2C with CCR", TimedBus::kI2c);
    rows(ccr, "CCR TRISE", {{"8M 100k n=40", "1 way CCR=40 TRISE=9"}, {"8M 100k n=40 rise=0", "1 way CCR=40 TRISE=1"}, {"8M 100k rise=0", "1 way CCR=40 TRISE=1"}});
    const std::vector<Row> fall = {{"48M 100k pre=1 low=240 high=240", "1 way SDADEL=9"}, {"48M 100k pre=1 low=240 high=240 fall=0", "1 way SDADEL=0"}};
    rows(unit("STM32 I2C with TIMINGR", TimedBus::kI2c), "SDADEL", fall);
    // A bit is not sampled at its very start: said so, not put at the usual place.
    TimingAsk a;
    std::string why;
    yes("no sample point of 0", !timing_ask_read("42M 500k sample=0", &a, &why));
    check("why", why, "a sample point is over 0 and under 100 (percent)");
}

static void test_own_unit() {
    std::vector<std::string> errors;
    const std::vector<TimingUnit> u = timing_units_read(R"({"units": [
      {"name": "my SoC's UART", "bus": "uart", "clock": "sys_clk", "hz": 50000000, "modes": [{"n": {"from": 1, "to": 65536}, "set": {"DIV": "n - 1"}}]},
      {"name": "odd", "bus": "lin"}, {"name": "none", "bus": "spi"}, {"name": "zero", "bus": "spi", "modes": [{"n": {"from": 1, "to": 8, "step": 0}}]}]})", &errors);
    check("one of a project's own", std::to_string(u.size()) + " " + std::to_string(errors.size()), "1 3");
    const TimingAnswer a = timing_solve(u[0], asked("50M 115200"));
    check("its divider", reg(first(a, "own"), "DIV"), "433");
    has("a bus not known", errors[0], "its bus is uart, spi, i2c or can");
    const std::vector<TimingLine> page = timing_page(u[0], asked("50M 115200"), a, 0, 0);
    has("the page's row", page[4].text, "115.207 kbit/s  +0.01 %");
    yes("tells its row", page[4].way == 0);
}

// Every unit built in works out a usual rate, with every register's expression one that can be worked out.
static void test_all() {
    for (const TimingUnit& u : timing_units())
        for (const TimingMode& m : u.modes) {
            const char* const rate = u.bus == TimedBus::kUart ? "115200" : u.bus == TimedBus::kSpi ? "1M" : u.bus == TimedBus::kCan ? "500k" : m.from_hz ? "400k" : "100k";
            TimingAsk a = asked("1M " + std::string(rate));
            a.clock = u.hz;
            if (u.bus == TimedBus::kCan && !u.data.empty()) a.data = 2e6;
            const TimingAnswer r = timing_solve(u, a);
            yes(u.name + " has a way", !r.ways.empty());
            for (const auto* const ways : {&r.ways, &r.data})
                for (const TimingWay& w : *ways)
                    for (const auto& [name, v] : w.set) yes(u.name + ", " + name + " = " + v, v[0] >= '0' && v[0] <= '9' && v.find('.') == std::string::npos);
        }
}

int main() {
    test_atmega_uart();
    test_stm32_uart();
    test_other_uarts();
    test_spi();
    test_spi_ceiling();
    test_i2c();
    test_chips();
    test_can();
    test_ask();
    test_zero_said();
    test_own_unit();
    test_all();
    if (!failed) std::printf("ok\n");
    return failed != 0;
}

// Bus timing worked out (bustiming.hpp).
#include "bustiming.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "calc.hpp"
#include "json.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// Expressions know pre, n, low, high, seg1, seg2 and sjw, clock and rate in
// Hz, and for I2C what its specification says at that rate: setup_ns (data
// before the clock's edge) and rise_ns (the slowest edge it allows), or the
// edges as they were said.
constexpr const char* kBuiltIn = R"json({ "units": [
{ "name": "STM32 USART (F0 to H7, G and L)", "bus": "uart", "chips": ["stm32", "gd32"], "clock": "the USART's kernel clock (PCLK1 or PCLK2)", "hz": 84000000,
  "ioc": ["RCC.USART1Freq_Value", "RCC.APB2Freq_Value"],
  "modes": [
    { "name": "oversampling by 16", "times": 16, "n": { "from": 1, "to": 4095.9375, "step": 0.0625 }, "set": { "OVER8": "0", "USART_BRR": "n * 16" } },
    { "name": "oversampling by 8", "times": 8, "n": { "from": 1, "to": 4095.875, "step": 0.125 }, "set": { "OVER8": "1", "USART_BRR": "(floor(n) << 4) | (round(n * 8) % 8)" } } ] },
{ "name": "ATmega USART", "bus": "uart", "chips": ["atmega", "avr"], "clock": "the CPU's clock", "hz": 16000000,
  "modes": [
    { "name": "U2X = 0", "times": 16, "n": { "from": 1, "to": 4096 }, "set": { "U2Xn": "0", "UBRRn": "n - 1" } },
    { "name": "U2X = 1", "times": 8, "n": { "from": 1, "to": 4096 }, "set": { "U2Xn": "1", "UBRRn": "n - 1" } } ] },
{ "name": "RP2040, RP2350 UART (Arm PL011)", "bus": "uart", "chips": ["rp2"], "clock": "clk_peri", "hz": 125000000,
  "modes": [ { "name": "", "times": 16, "n": { "from": 1, "to": 65535, "step": 0.015625 }, "set": { "UARTIBRD": "floor(n)", "UARTFBRD": "round(n * 64) % 64" } } ] },
{ "name": "ESP32 UART", "bus": "uart", "chips": ["esp32"], "clock": "the UART's source clock (APB)", "hz": 80000000,
  "modes": [ { "name": "", "n": { "from": 1, "to": 1048575.9375, "step": 0.0625 }, "set": { "UART_CLKDIV": "floor(n)", "UART_CLKDIV_FRAG": "round(n * 16) % 16" } } ] },
{ "name": "ESP32-S3, C, H and P UART", "bus": "uart", "chips": ["esp32s3", "esp32c", "esp32h", "esp32p"], "clock": "the UART's source clock (80 MHz; the C2's 40, the H2's 48)", "hz": 80000000,
  "modes": [ { "name": "", "pre": { "from": 1, "to": 256 }, "n": { "from": 1, "to": 4095.9375, "step": 0.0625 }, "set": { "UART_SCLK_DIV_NUM": "pre - 1", "UART_CLKDIV": "floor(n)", "UART_CLKDIV_FRAG": "round(n * 16) % 16" } } ] },

{ "name": "STM32 SPI", "bus": "spi", "chips": ["stm32", "gd32"], "clock": "the SPI's kernel clock (PCLK1 or PCLK2)", "hz": 84000000,
  "ioc": ["RCC.SPI123Freq_Value", "RCC.APB2Freq_Value"],
  "modes": [ { "name": "", "n": { "values": [2, 4, 8, 16, 32, 64, 128, 256] }, "set": { "BR": "round(log2(n)) - 1" } } ] },
{ "name": "ATmega SPI", "bus": "spi", "chips": ["atmega", "avr"], "clock": "the CPU's clock", "hz": 16000000,
  "modes": [
    { "name": "SPI2X = 0", "n": { "values": [4, 16, 64, 128] }, "set": { "SPI2X": "0", "SPR": "ceil(log2(n) / 2) - 1" } },
    { "name": "SPI2X = 1", "n": { "values": [2, 8, 32] }, "set": { "SPI2X": "1", "SPR": "(log2(n) - 1) / 2" } } ] },
{ "name": "RP2040, RP2350 SPI (Arm PL022)", "bus": "spi", "chips": ["rp2"], "clock": "clk_peri", "hz": 125000000,
  "modes": [ { "name": "", "pre": { "from": 2, "to": 254, "step": 2 }, "n": { "from": 1, "to": 256 }, "set": { "SSPCPSR": "pre", "SCR": "n - 1" } } ] },
{ "name": "ESP32 SPI", "bus": "spi", "chips": ["esp32"], "clock": "the SPI's source clock (APB)", "hz": 80000000,
  "modes": [
    { "name": "the clock itself", "n": { "values": [1] }, "set": { "SPI_CLK_EQU_SYSCLK": "1" } },
    { "name": "divided", "pre": { "from": 1, "to": 8192 }, "n": { "from": 2, "to": 64 }, "set": { "SPI_CLKDIV_PRE": "pre - 1", "SPI_CLKCNT_N": "n - 1", "SPI_CLKCNT_H": "floor(n / 2) - 1", "SPI_CLKCNT_L": "n - 1" } } ] },
{ "name": "ESP32-S3, C, H and P SPI", "bus": "spi", "chips": ["esp32s3", "esp32c", "esp32h", "esp32p"], "clock": "the SPI's source clock (80 MHz; the C2's 40, the H2's 48, the C5's 160)", "hz": 80000000,
  "modes": [
    { "name": "the clock itself", "n": { "values": [1] }, "set": { "SPI_CLK_EQU_SYSCLK": "1" } },
    { "name": "divided", "pre": { "from": 1, "to": 16 }, "n": { "from": 2, "to": 64 }, "set": { "SPI_CLKDIV_PRE": "pre - 1", "SPI_CLKCNT_N": "n - 1", "SPI_CLKCNT_H": "floor(n / 2) - 1", "SPI_CLKCNT_L": "n - 1" } } ] },

{ "name": "STM32 I2C with TIMINGR (F0, F3, F7, G, H, L0, L4)", "bus": "i2c", "chips": ["stm32f0", "stm32f3", "stm32f7", "stm32g", "stm32h", "stm32l0", "stm32l4", "stm32l5", "stm32u", "stm32w"], "clock": "I2CCLK", "hz": 48000000,
  "ioc": ["RCC.I2C1Freq_Value", "RCC.I2C123Freq_Value", "RCC.APB1Freq_Value"],
  "note": "The period also has the analog filter's delay (50 to 260 ns) and the lines' edges in it: say rise= and fall= in ns to have those counted.",
  "modes": [ { "name": "", "split": true, "sync": 4, "pre": { "from": 1, "to": 16 }, "low": { "from": 1, "to": 256 }, "high": { "from": 1, "to": 256 },
    "set": { "PRESC": "pre - 1", "SCLL": "low - 1", "SCLH": "high - 1",
             "SCLDEL": "min(15, max(0, ceil((rise_ns + setup_ns) * clock / 1e9 / pre) - 1))",
             "SDADEL": "min(15, max(0, ceil((fall_ns - 50 - 3e9 / clock) * clock / 1e9 / pre)))" } } ] },
{ "name": "STM32 I2C with CCR (F1, F2, F4, L1)", "bus": "i2c", "chips": ["stm32f1", "stm32f2", "stm32f4", "stm32l1", "gd32f"], "clock": "PCLK1", "hz": 42000000,
  "ioc": ["RCC.APB1Freq_Value"],
  "modes": [
    { "name": "standard mode", "to_hz": 100000, "n": { "from": 4, "to": 4095 }, "set": { "FREQ": "floor(clock / 1000000)", "F/S": "0", "CCR": "n", "TRISE": "floor(rise_ns * clock / 1e9) + 1" } },
    { "name": "fast mode, 2:1", "from_hz": 100001, "to_hz": 400000, "low_times": 2, "n": { "from": 1, "to": 4095 }, "set": { "FREQ": "floor(clock / 1000000)", "F/S": "1", "DUTY": "0", "CCR": "n", "TRISE": "floor(rise_ns * clock / 1e9) + 1" } },
    { "name": "fast mode, 16:9", "from_hz": 100001, "to_hz": 400000, "low_times": 16, "high_times": 9, "n": { "from": 1, "to": 4095 }, "set": { "FREQ": "floor(clock / 1000000)", "F/S": "1", "DUTY": "1", "CCR": "n", "TRISE": "floor(rise_ns * clock / 1e9) + 1" } } ] },
{ "name": "ATmega TWI", "bus": "i2c", "chips": ["atmega", "avr"], "clock": "the CPU's clock", "hz": 16000000,
  "modes": [ { "name": "", "to_hz": 400000, "pre": { "values": [1, 4, 16, 64] }, "n": { "from": 0, "to": 255 }, "low_plus": 8, "high_plus": 8, "set": { "TWBR": "n", "TWPS": "round(log2(pre) / 2)" } } ] },
{ "name": "RP2040, RP2350 I2C (Synopsys DW_apb_i2c)", "bus": "i2c", "chips": ["rp2"], "clock": "clk_sys", "hz": 125000000,
  "note": "The block adds a few clocks of its own to see its edges (its spike filter's among them), so the bus runs a little slower than this.",
  "modes": [ { "name": "", "split": true, "low": { "from": 8, "to": 65535 }, "high": { "from": 8, "to": 65535 }, "set": { "IC_FS_SCL_LCNT": "low", "IC_FS_SCL_HCNT": "high" } } ] },
{ "name": "ESP32 I2C", "bus": "i2c", "chips": ["esp32"], "clock": "the I2C's source clock (APB)", "hz": 80000000,
  "modes": [ { "name": "", "split": true, "low": { "from": 1, "to": 16384 }, "high": { "from": 8, "to": 16390 }, "set": { "I2C_SCL_LOW_PERIOD": "low - 1", "I2C_SCL_HIGH_PERIOD": "high - 7" } } ],
  "note": "I2C_SCL_HIGH_PERIOD is with the glitch filter off; with it on, one less." },
{ "name": "ESP32-S2 I2C", "bus": "i2c", "chips": ["esp32s2"], "clock": "the I2C's source clock (APB)", "hz": 80000000,
  "modes": [ { "name": "", "split": true, "low": { "from": 1, "to": 16384 }, "high": { "from": 13, "to": 32766 },
    "set": { "I2C_SCL_LOW_PERIOD": "low - 1", "I2C_SCL_HIGH_PERIOD": "high - max(11, floor(high / 2) - 2)", "I2C_SCL_WAIT_HIGH_PERIOD": "max(11, floor(high / 2) - 2)" } } ],
  "note": "SCL is high for the sum of the two high periods. With a glitch filter of over 7 clocks the second must be more than the filter's and 4." },
{ "name": "ESP32-S3, C, H and P I2C", "bus": "i2c", "chips": ["esp32s3", "esp32c", "esp32h", "esp32p"], "clock": "the I2C's source clock (the crystal: 40 MHz, the H2's 32)", "hz": 40000000,
  "modes": [ { "name": "", "split": true, "pre": { "from": 1, "to": 256 }, "low": { "from": 1, "to": 512 }, "high": { "from": 13, "to": 638 },
    "set": { "I2C_SCLK_DIV_NUM": "pre - 1", "I2C_SCL_LOW_PERIOD": "low - 1", "I2C_SCL_HIGH_PERIOD": "high - min(127, max(11, floor(high / 2) - 2))", "I2C_SCL_WAIT_HIGH_PERIOD": "min(127, max(11, floor(high / 2) - 2))" } } ],
  "note": "SCL is high for the sum of the two high periods. With a glitch filter of over 7 clocks the second must be more than the filter's and 4." },

{ "name": "STM32 bxCAN (F0 to F7, L4)", "bus": "can", "chips": ["stm32f0", "stm32f1", "stm32f2", "stm32f3", "stm32f4", "stm32f7", "stm32l4", "gd32f"], "clock": "PCLK1", "hz": 42000000,
  "ioc": ["RCC.APB1Freq_Value"],
  "modes": [ { "name": "", "pre": { "from": 1, "to": 1024 }, "seg1": { "from": 1, "to": 16 }, "seg2": { "from": 1, "to": 8 }, "sjw": 4,
    "set": { "BRP": "pre - 1", "TS1": "seg1 - 1", "TS2": "seg2 - 1", "SJW": "sjw - 1", "CAN_BTR": "((sjw - 1) << 24) | ((seg2 - 1) << 20) | ((seg1 - 1) << 16) | (pre - 1)" } } ] },
{ "name": "Bosch M_CAN with FD (STM32 G0, G4, H5, H7, L5, U5; ATSAM; TI)", "bus": "can", "chips": ["stm32g", "stm32h", "stm32l5", "stm32u", "atsam", "same5", "am2", "tcan"], "clock": "the CAN kernel clock", "hz": 80000000,
  "ioc": ["RCC.FDCANFreq_Value"],
  "modes": [ { "name": "", "pre": { "from": 1, "to": 512 }, "seg1": { "from": 2, "to": 256 }, "seg2": { "from": 2, "to": 128 }, "sjw": 128,
    "set": { "NBRP": "pre - 1", "NTSEG1": "seg1 - 1", "NTSEG2": "seg2 - 1", "NSJW": "sjw - 1", "NBTP": "((sjw - 1) << 25) | ((pre - 1) << 16) | ((seg1 - 1) << 8) | (seg2 - 1)" } } ],
  "data": [ { "name": "", "pre": { "from": 1, "to": 32 }, "seg1": { "from": 1, "to": 32 }, "seg2": { "from": 1, "to": 16 }, "sjw": 16,
    "set": { "DBRP": "pre - 1", "DTSEG1": "seg1 - 1", "DTSEG2": "seg2 - 1", "DSJW": "sjw - 1", "DBTP": "((pre - 1) << 16) | ((seg1 - 1) << 8) | ((seg2 - 1) << 4) | (sjw - 1)" } } ] },
{ "name": "ESP32 TWAI", "bus": "can", "chips": ["esp32"], "clock": "the TWAI's source clock (APB)", "hz": 80000000,
  "modes": [ { "name": "", "pre": { "from": 2, "to": 128, "step": 2 }, "seg1": { "from": 1, "to": 16 }, "seg2": { "from": 1, "to": 8 }, "sjw": 4,
    "set": { "brp": "pre", "tseg_1": "seg1", "tseg_2": "seg2", "sjw": "sjw" } } ] },
{ "name": "ESP32-S2, S3, C3, C6, H2, P4 TWAI", "bus": "can", "chips": ["esp32s", "esp32c3", "esp32c6", "esp32h2", "esp32p4"], "clock": "the TWAI's source clock (APB: 80 MHz; the C6's and P4's crystal, 40, the H2's, 32)", "hz": 80000000,
  "modes": [ { "name": "", "pre": { "from": 2, "to": 16384, "step": 2 }, "seg1": { "from": 1, "to": 16 }, "seg2": { "from": 1, "to": 8 }, "sjw": 4,
    "set": { "brp": "pre", "tseg_1": "seg1", "tseg_2": "seg2", "sjw": "sjw" } } ] },
{ "name": "MCP2515", "bus": "can", "chips": ["mcp2515"], "clock": "its crystal", "hz": 16000000,
  "modes": [ { "name": "", "times": 2, "pre": { "from": 1, "to": 64 }, "seg1": { "from": 3, "to": 16 }, "seg2": { "from": 2, "to": 8 }, "sjw": 4,
    "set": { "CNF1": "((sjw - 1) << 6) | (pre - 1)", "CNF2": "0x80 | ((ceil(seg1 / 2) - 1) << 3) | (floor(seg1 / 2) - 1)", "CNF3": "seg2 - 1" } } ] },
{ "name": "NXP FlexCAN (i.MX, Kinetis, S32K)", "bus": "can", "chips": ["imxrt", "mimxrt", "mk", "s32k"], "clock": "the protocol engine's clock", "hz": 40000000,
  "modes": [ { "name": "", "pre": { "from": 1, "to": 256 }, "seg1": { "from": 4, "to": 16 }, "seg2": { "from": 2, "to": 8 }, "sjw": 4,
    "set": { "PRESDIV": "pre - 1", "PROPSEG": "ceil(seg1 / 2) - 1", "PSEG1": "floor(seg1 / 2) - 1", "PSEG2": "seg2 - 1", "RJW": "sjw - 1" } } ] }
] })json";

constexpr size_t kMostWays = 8;

// What the I2C specification (UM10204, table 10) asks of each speed.
struct I2cRules {
    double to_hz, low_ns, high_ns, rise_ns, fall_ns, setup_ns;
    const char* name;
};
constexpr I2cRules kI2c[] = {
    {100e3, 4700, 4000, 1000, 300, 250, "standard mode"},
    {400e3, 1300, 600, 300, 300, 100, "fast mode"},
    {1e6, 500, 260, 120, 120, 50, "fast mode plus"},
};
const I2cRules& i2c_rules(double rate) {
    for (const I2cRules& r : kI2c)
        if (rate <= r.to_hz * 1.0001) return r;
    return kI2c[2];
}

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-nonliteral"  // (f is one of this file's own, each with one double)
std::string fmt(const char* f, double v) {
    char b[48];
    std::snprintf(b, sizeof b, f, v);
    return b;
}
#pragma GCC diagnostic pop

TimingRange range_read(const json::Value& v) {
    TimingRange r;
    for (const json::Value x : v["values"]) r.values.push_back(x.number());
    if (!r.values.empty()) return std::ranges::sort(r.values), r;
    r.from = v["from"].number(1);
    r.to = v["to"].number(r.from);
    r.step = v["step"].number(1);
    return r;
}

}  // namespace

const char* bus_name(TimedBus b) {
    switch (b) {
        case TimedBus::kUart: return "UART";
        case TimedBus::kSpi: return "SPI";
        case TimedBus::kI2c: return "I2C";
        case TimedBus::kCan: return "CAN";
    }
    return "";
}

bool timing_ceiling(TimedBus b) { return b == TimedBus::kSpi; }

size_t TimingRange::size() const { return values.empty() ? static_cast<size_t>(std::floor((to - from) / step + 1e-9)) + 1 : values.size(); }
double TimingRange::at(size_t i) const { return values.empty() ? from + static_cast<double>(i) * step : values[i]; }
bool TimingRange::has(double v) const { return std::fabs(clamp_near(v) - v) < 1e-9 * std::max(1.0, std::fabs(v)); }

double TimingRange::clamp_up(double v) const {
    if (!values.empty()) {
        for (const double x : values)
            if (x >= v - 1e-9 * std::fabs(v)) return x;
        return values.back();
    }
    return std::clamp(from + std::ceil((v - from) / step - 1e-9 * std::max(1.0, std::fabs(v / step))) * step, from, at(size() - 1));
}

double TimingRange::clamp_near(double v) const {
    if (!values.empty()) return *std::ranges::min_element(values, {}, [v](double x) { return std::fabs(x - v); });
    return std::clamp(from + std::round((v - from) / step) * step, from, at(size() - 1));
}

std::vector<TimingUnit> timing_units_read(std::string_view text, std::vector<std::string>* errors) {
    std::vector<TimingUnit> out;
    json::Doc doc;
    if (!doc.parse(std::string(text))) {
        errors->push_back("it is not JSON (" + doc.error_where() + ")");
        return out;
    }
    for (const json::Value v : doc.root()["units"]) {
        TimingUnit u;
        u.name = std::string(v["name"].str());
        u.clock = std::string(v["clock"].str()), u.note = std::string(v["note"].str());
        u.hz = v["hz"].number(0);
        for (const json::Value c : v["chips"]) u.chips.push_back(str_lower(c.str()));
        for (const json::Value c : v["ioc"]) u.ioc.emplace_back(c.str());
        if (u.clock.empty()) u.clock = "its clock";
        const std::string bus = str_lower(v["bus"].str());
        bool known = false;
        for (const TimedBus b : {TimedBus::kUart, TimedBus::kSpi, TimedBus::kI2c, TimedBus::kCan})
            if (bus == str_lower(bus_name(b))) u.bus = b, known = true;
        if (u.name.empty() || !known) {
            errors->push_back(u.name.empty() ? "a unit has no name" : u.name + ": its bus is uart, spi, i2c or can, not \"" + bus + "\"");
            continue;
        }
        std::string why;
        const auto modes = [&](const json::Value& list, std::vector<TimingMode>* to) {
            for (const json::Value j : list) {
                TimingMode m;
                m.name = std::string(j["name"].str());
                m.times = j["times"].number(1);
                m.pre = range_read(j["pre"]), m.n = range_read(j["n"]);
                m.from_hz = j["from_hz"].number(0), m.to_hz = j["to_hz"].number(0);
                m.split = j["split"].boolean(false);
                m.low_times = j["low_times"].number(1), m.high_times = j["high_times"].number(1);
                m.low_plus = j["low_plus"].number(0), m.high_plus = j["high_plus"].number(0);
                m.sync = j["sync"].number(0);
                m.low = range_read(j["low"]), m.high = range_read(j["high"]);
                m.seg1 = range_read(j["seg1"]), m.seg2 = range_read(j["seg2"]);
                m.sjw = j["sjw"].number(1);
                for (const json::Value s : j["set"]) m.set.emplace_back(std::string(s.key()), std::string(s.str()));
                for (const TimingRange* r : {&m.pre, &m.n, &m.low, &m.high, &m.seg1, &m.seg2})
                    if (r->values.empty() ? !(r->step > 0) || r->to < r->from || (r->to - r->from) / r->step > 1e8 : r->values.front() < 0) why = "a divider is \"from\", \"to\" and \"step\", or \"values\"";
                if (m.pre.size() > 65536) why = "over 65536 prescalers";  // (each is tried)
                if (!(m.times > 0) || m.pre.at(0) <= 0 || m.sjw < 1) why = "a divider of 0";
                const char* const need = u.bus == TimedBus::kCan ? "seg1" : m.split ? "low" : "n";
                if (!j[need].exists() || (u.bus == TimedBus::kCan && !j["seg2"].exists()) || (m.split && !j["high"].exists())) why = std::string("it says no \"") + need + "\"";
                to->push_back(std::move(m));
            }
        };
        modes(v["modes"], &u.modes);
        modes(v["data"], &u.data);
        if (u.modes.empty()) why = "it has no \"modes\"";
        if (!why.empty()) errors->push_back(u.name + ": " + why);
        else out.push_back(std::move(u));
    }
    return out;
}

bool timing_of_chip(const TimingUnit& unit, std::string_view chip, const std::vector<TimingUnit>& all) {
    std::string c;  // (as probes name it too: "ESP32-S3")
    for (const char k : str_lower(chip))
        if (k != '-' && k != '_' && k != ' ') c += k;
    const auto fits = [&](const TimingUnit& u) {
        size_t most = 0;
        for (const std::string& s : u.chips)
            if (c.starts_with(s)) most = std::max(most, s.size());
        return most;
    };
    const size_t mine = fits(unit);
    return mine && std::ranges::none_of(all, [&](const TimingUnit& u) { return u.bus == unit.bus && fits(u) > mine; });
}

const std::vector<TimingUnit>& timing_units() {
    static const std::vector<TimingUnit> units = [] {
        std::vector<std::string> errors;
        std::vector<TimingUnit> u = timing_units_read(kBuiltIn, &errors);
        for (const std::string& e : errors) std::fprintf(stderr, "blit: its bus timing: %s\n", e.c_str());
        return u;
    }();
    return units;
}

// ---------------------------------------------------------------- what is asked

bool timing_number(std::string_view text, double* out) {
    const std::string s(str_trim(text));
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    if (end == s.c_str() || !std::isfinite(v)) return false;
    std::string unit = str_lower(end);
    double times = 1;
    if (unit.starts_with('k')) times = 1e3, unit.erase(0, 1);
    else if (unit.starts_with('m')) times = 1e6, unit.erase(0, 1);
    if (!unit.empty() && unit != "hz" && unit != "bit/s" && unit != "bps" && unit != "b" && unit != "baud" && unit != "bd") return false;
    *out = v * times;
    return true;
}

bool timing_ask_read(std::string_view text, TimingAsk* out, std::string* why) {
    TimingAsk a;
    std::optional<double> sample;
    struct {
        std::string_view key;
        std::optional<double>* at;
    } const keys[] = {{"sample", &sample}, {"rise", &a.rise}, {"fall", &a.fall}, {"pre", &a.pre}, {"n", &a.n}, {"low", &a.low}, {"high", &a.high}, {"seg1", &a.seg1}, {"seg2", &a.seg2}};
    int plain = 0;
    while (!(text = str_trim(text)).empty()) {
        const size_t sp = text.find_first_of(" \t,");
        const std::string_view w = text.substr(0, sp);
        text = sp == std::string_view::npos ? std::string_view() : text.substr(sp + 1);
        if (w.empty()) continue;
        const size_t eq = w.find('=');
        if (eq == std::string_view::npos) {
            double v = 0;
            // ("8 MHz": a unit of its own is the number's before it)
            if (double* const last = plain == 1 ? &a.clock : plain == 2 ? &a.rate : &a.data; plain && timing_number("1" + std::string(w), &v) && !(w[0] >= '0' && w[0] <= '9') && w[0] != '.') {
                *last *= v;
                continue;
            }
            if (!timing_number(w, &v) || !(v > 0)) return *why = "\"" + std::string(w) + "\" is not a clock or a rate (8MHz, 115200, 500k)", false;
            if (plain == 3) return *why = "a clock, a rate and CAN FD's data rate are all there is to say", false;
            (plain == 0 ? a.clock : plain == 1 ? a.rate : a.data) = v;
            ++plain;
            continue;
        }
        const std::string key = str_lower(w.substr(0, eq));
        if (key == "mode") {
            a.mode = str_lower(w.substr(eq + 1));
            continue;
        }
        const auto k = std::ranges::find(keys, key, [](const auto& x) { return x.key; });
        double v = 0;
        if (k == std::end(keys)) return *why = "nothing is called " + key + " (sample, rise, fall, pre, n, low, high, seg1, seg2, mode)", false;
        if (!timing_number(w.substr(eq + 1), &v) || v < 0) return *why = key + " is a number", false;
        *k->at = v;
    }
    if (sample) a.sample = *sample > 1 ? *sample / 100 : *sample;
    if (!a.clock || !a.rate) return *why = "a clock and a rate are wanted: 8MHz 115200", false;
    if (sample && (a.sample <= 0 || a.sample >= 1)) return *why = "a sample point is over 0 and under 100 (percent)", false;
    *out = a;
    return true;
}

namespace {
std::string scaled(double v, const char* unit) {
    const double a = std::fabs(v);
    return fmt("%.6g", a >= 1e6 ? v / 1e6 : a >= 1e3 ? v / 1e3 : v) + (a >= 1e6 ? " M" : a >= 1e3 ? " k" : " ") + unit;
}
}  // namespace
std::string timing_hz(double hz) { return scaled(hz, "Hz"); }
std::string timing_rate(double r) { return scaled(r, "bit/s"); }

// ---------------------------------------------------------------- worked out

namespace {

double sample_wanted(const TimingAsk& ask, double rate) {
    if (ask.sample) return ask.sample;
    return rate > 800e3 ? 0.75 : rate > 500e3 ? 0.8 : 0.875;  // (CiA 601-3's)
}

// SPI's rate is the most its device takes (beyond it: no more than a double's rounding).
bool over_ceiling(const TimingUnit& u, double rate, double most) { return timing_ceiling(u.bus) && rate > most * (1 + 2e-9); }

// The rate, the error and the bus's own rules, of a way whose dividers are chosen.
void finish(const TimingUnit& u, const TimingAsk& ask, double wanted, bool data, TimingWay* w) {
    const TimingMode& m = *w->mode;
    double rise = ask.rise.value_or(0), fall = ask.fall.value_or(0), setup = 0;
    switch (u.bus) {
        case TimedBus::kUart:
        case TimedBus::kSpi: w->rate = ask.clock / (m.times * w->pre * w->n); break;
        case TimedBus::kI2c: {
            const double low = m.split ? w->low * w->pre : m.low_times * w->n * w->pre + m.low_plus;
            const double high = m.split ? w->high * w->pre : m.high_times * w->n * w->pre + m.high_plus;
            const double ns = 1e9 / ask.clock;
            w->low_ns = low * ns, w->high_ns = high * ns;
            w->rate = 1e9 / ((low + high + m.sync) * ns + rise + fall);
            const I2cRules& r = i2c_rules(wanted);
            if (!ask.rise) rise = r.rise_ns;
            if (!ask.fall) fall = r.fall_ns;
            setup = r.setup_ns;
            const auto under = [&](const char* what, double is, double least) {
                if (is < least * 0.9999) w->wrong.push_back(std::string(what) + " for " + fmt("%.0f", is) + " ns, and " + r.name + " asks for " + fmt("%.0f", least));
            };
            under("SCL is low", w->low_ns, r.low_ns);
            under("SCL is high", w->high_ns, r.high_ns);
            if (w->rate > r.to_hz * 1.0001) w->wrong.push_back("faster than " + std::string(r.name) + "'s " + timing_hz(r.to_hz));
            break;
        }
        case TimedBus::kCan: {
            const double bits = 1 + w->seg1 + w->seg2;
            w->rate = ask.clock / (m.times * w->pre * bits);
            w->sample = (1 + w->seg1) / bits;
            w->sjw = std::min({m.sjw, w->seg2, w->seg1});
            // (Bosch's two conditions: ten bits between edges to follow, and
            // thirteen to the sample after an error flag. Phase 1 is taken to
            // be as long as phase 2 at most: the rest is propagation.)
            const double phase = std::min(w->seg1, w->seg2);
            w->clock_error = std::min(w->sjw / (20 * bits), phase / (2 * (13 * bits - w->seg2)));
            if (w->sample < 0.6) w->wrong.push_back("sampled at " + fmt("%.1f", w->sample * 100) + " %: early for a long bus");
            if (bits < 8 && !data) w->wrong.push_back("only " + fmt("%.0f", bits) + " quanta to a bit: 8 or more are usual");
            break;
        }
    }
    w->error = w->rate / wanted - 1;
    if (over_ceiling(u, w->rate, wanted)) w->wrong.push_back("faster than the " + timing_rate(wanted) + " asked for");
    if (u.bus == TimedBus::kUart) {
        // (A frame's last bit, 9.5 bits after its start's edge, drifts by the two ends' difference.)
        const double e = std::fabs(w->error);
        if (e > 0.045) w->wrong.push_back("too far off for a frame of 10 bits: its last ones are read wrong");
        else if (e > 0.02) w->wrong.push_back("over 2 % off: works only where the other end is nearly exact");
    }
    if (u.bus == TimedBus::kCan && std::fabs(w->error) > w->clock_error) w->wrong.push_back("further off than CAN bears: other nodes will see errors");
    CalcScope scope;
    const auto name = [&](std::string_view n, double v) { scope.names.emplace_back(n, v == std::floor(v) && std::fabs(v) < 9e15 ? CalcValue{false, static_cast<i64>(v), 0} : CalcValue{true, 0, v}); };
    name("pre", w->pre), name("n", w->n), name("low", w->low), name("high", w->high), name("seg1", w->seg1), name("seg2", w->seg2), name("sjw", w->sjw);
    name("clock", ask.clock), name("rate", wanted), name("rise_ns", rise), name("fall_ns", fall), name("setup_ns", setup);
    scope.exact_divide = true;
    for (const auto& [reg, expr] : m.set) {
        CalcValue v;
        std::string why, text;
        if (!calc_eval(expr, &v, &why, &scope)) {
            text = "? (" + why + ")";
        } else {
            if (v.is_float && std::fabs(v.f - std::round(v.f)) < 1e-6) v = {false, static_cast<i64>(std::llround(v.f)), 0};
            char b[32];
            std::snprintf(b, sizeof b, "0x%llX", static_cast<unsigned long long>(v.i));
            text = v.is_float ? fmt("%g", v.f) : std::to_string(v.i) + (v.i > 9 ? " (" + std::string(b) + ")" : "");
        }
        w->set.emplace_back(reg, text);
    }
}

// A UART's or SPI's, or I2C with one count: what n comes nearest, for each prescaler.
void solve_count(const TimingUnit& u, const TimingAsk& ask, const TimingMode& m, std::vector<TimingWay>* out) {
    const double edges = ask.rise.value_or(0) + ask.fall.value_or(0);
    for (size_t i = 0; i < m.pre.size(); ++i) {
        TimingWay w;
        w.mode = &m, w.pre = m.pre.at(i);
        if (u.bus == TimedBus::kI2c) {
            // (Never faster than was asked: the slowest device on the bus says how fast it is.)
            const double period = ask.clock / ask.rate - edges * ask.clock / 1e9 - m.sync - m.low_plus - m.high_plus;
            w.n = m.n.clamp_up(period / (w.pre * (m.low_times + m.high_times)));
            // (And the first one that is slow enough for the specification's
            // least times, where that is another.)
            const I2cRules& r = i2c_rules(ask.rate);
            TimingWay slower = w;
            slower.n = m.n.clamp_up(std::max((r.low_ns * ask.clock / 1e9 - m.low_plus) / (w.pre * m.low_times), (r.high_ns * ask.clock / 1e9 - m.high_plus) / (w.pre * m.high_times)));
            if (slower.n > w.n) out->push_back(slower);
        } else {
            const double n = ask.clock / (m.times * w.pre * ask.rate);
            // (A ceiling's: the least that is slow enough. Where there is none
            // this is the range's last, too fast, and solve() leaves it out.)
            w.n = timing_ceiling(u.bus) ? m.n.clamp_up(n) : m.n.clamp_near(n);
        }
        if (w.n <= 0 && u.bus != TimedBus::kI2c) continue;
        out->push_back(w);
    }
}

// I2C with a low and a high count: the period dealt out as the specification's least times are.
void solve_split(const TimingAsk& ask, const TimingMode& m, std::vector<TimingWay>* out) {
    const I2cRules& r = i2c_rules(ask.rate);
    const double edges = ask.rise.value_or(0) + ask.fall.value_or(0);
    for (size_t i = 0; i < m.pre.size(); ++i) {
        TimingWay w;
        w.mode = &m, w.pre = m.pre.at(i);
        const double tick = ask.clock / w.pre;  // (Hz)
        const double all = std::ceil((ask.clock / ask.rate - m.sync - edges * ask.clock / 1e9) / w.pre - 1e-6);
        const double low_least = std::ceil(r.low_ns * tick / 1e9 - 1e-6), high_least = std::ceil(r.high_ns * tick / 1e9 - 1e-6);
        const double spare = std::max(0.0, all - low_least - high_least);
        w.low = m.low.clamp_near(low_least + std::ceil(spare / 2));
        w.high = m.high.clamp_near(std::max(high_least, all - w.low));
        out->push_back(w);
    }
}

void solve_can(const TimingAsk& ask, const TimingMode& m, double rate, std::vector<TimingWay>* out) {
    const double at = sample_wanted(ask, rate);
    const double least = 1 + m.seg1.from + m.seg2.from, most = 1 + m.seg1.to + m.seg2.to;
    for (size_t i = 0; i < m.pre.size(); ++i) {
        TimingWay w;
        w.mode = &m, w.pre = m.pre.at(i);
        const double q = ask.clock / (m.times * w.pre * rate);
        if (q < least - 1) break;  // (each more prescaling makes fewer)
        for (const double bits : {std::floor(q), std::ceil(q)}) {
            if (bits < least || bits > most || (bits == std::floor(q) && out->size() && out->back().pre == w.pre)) continue;
            w.seg2 = m.seg2.clamp_near(std::round(bits * (1 - at)));
            w.seg1 = bits - 1 - w.seg2;
            if (w.seg1 > m.seg1.to) w.seg1 = m.seg1.to, w.seg2 = bits - 1 - w.seg1;
            if (w.seg1 < m.seg1.from) w.seg1 = m.seg1.from, w.seg2 = bits - 1 - w.seg1;
            if (!m.seg1.has(w.seg1) || !m.seg2.has(w.seg2)) continue;
            out->push_back(w);
        }
    }
}

// The ways over a ceiling left out; where that is all of them, why, with the
// closest (the slowest) and its dividers.
std::string keep_to_ceiling(const TimingUnit& u, const TimingAsk& ask, std::vector<TimingWay>* all) {
    const auto over = [&](const TimingWay& w) { return over_ceiling(u, w.rate, ask.rate); };
    if (all->empty() || !std::ranges::all_of(*all, over)) return std::erase_if(*all, over), std::string();
    const TimingWay w = *std::ranges::min_element(*all, {}, &TimingWay::rate);
    all->clear();
    return "no dividers of " + (ask.mode.empty() || w.mode->name.empty() ? "it" : "\"" + w.mode->name + "\"") + " keep to " + timing_rate(ask.rate) + " out of " + timing_hz(ask.clock) + "\nclosest: " + timing_rate(w.rate) + " (" +
           (w.mode->pre.size() > 1 ? "pre = " + fmt("%g", w.pre) + ", " : "") + "n = " + fmt("%.8g", w.n) + "), too fast: not chosen";
}

// Those said already: checked as they are, 0 too ("": it can have them). One
// it cannot have is said before one that is missing.
std::string said(const TimingUnit& u, const TimingAsk& ask, const TimingMode& m, TimingWay* w) {
    w->mode = &m;
    w->pre = ask.pre.value_or(m.pre.at(0));
    w->n = ask.n.value_or(0), w->low = ask.low.value_or(0), w->high = ask.high.value_or(0), w->seg1 = ask.seg1.value_or(0), w->seg2 = ask.seg2.value_or(0);
    std::string why;
    const auto fits = [&](const char* name, const TimingRange& r, const std::optional<double>& v) {
        if (!why.empty() || !v || r.has(*v)) return;
        const double least = r.at(0), most = r.at(r.size() - 1);
        why = std::string(name) + " = " + fmt("%g", *v) + " is none it can be (" + (r.size() == 1 ? "only " + fmt("%g", least) : fmt("%g", least) + " to " + fmt("%g", most)) +
              (r.size() == 1 ? "" : !r.values.empty() ? ", not all" : r.step == 1 ? "" : ", in steps of " + fmt("%g", r.step)) + (m.name.empty() ? "" : " with \"" + m.name + "\"") + ")";
    };
    fits("pre", m.pre, ask.pre);
    if (u.bus == TimedBus::kCan) {
        fits("seg1", m.seg1, ask.seg1), fits("seg2", m.seg2, ask.seg2);
        if (why.empty() && (!ask.seg1 || !ask.seg2)) why = "to check CAN's dividers, say pre=, seg1= and seg2=";
    } else if (m.split) {
        fits("low", m.low, ask.low), fits("high", m.high, ask.high);
        if (why.empty() && (!ask.low || !ask.high)) why = "to check its dividers, say pre=, low= and high=";
    } else {
        fits("n", m.n, ask.n);
        if (why.empty() && !ask.n) why = "to check its dividers, say n=" + std::string(m.pre.size() > 1 ? " and pre=" : "");
    }
    if (!why.empty()) return why;
    // (A range may have 0 in it, where the period has clocks besides.)
    TimingWay made = *w;
    finish(u, ask, ask.rate, false, &made);
    if (!std::isfinite(made.rate)) return (m.split ? "low = 0 and high = 0 make" : "n = 0 makes") + std::string(" a period of no clocks, which is no rate");
    return {};
}

std::vector<TimingWay> solve(const TimingUnit& u, const std::vector<TimingMode>& modes, const TimingAsk& ask, double rate, bool data, std::string* why) {
    std::vector<TimingWay> all;
    TimingAsk a = ask;
    a.rate = rate;
    bool any = false, other = false;
    for (const TimingMode& m : modes) {
        if ((m.from_hz && rate < m.from_hz) || (m.to_hz && rate > m.to_hz * 1.0001)) continue;
        std::string name = str_lower(m.name);
        std::erase(name, ' ');
        if (!a.mode.empty() && name.find(a.mode) == std::string::npos) {
            other = true;
            continue;
        }
        any = true;
        if (a.checks() && !data) {
            TimingWay w;
            const std::string no = said(u, a, m, &w);
            if (no.empty()) all.push_back(w);
            else if (why->empty()) *why = no;
        } else if (u.bus == TimedBus::kCan) {
            solve_can(a, m, rate, &all);
        } else if (m.split) {
            solve_split(a, m, &all);
        } else {
            solve_count(u, a, m, &all);
        }
    }
    for (TimingWay& w : all) finish(u, a, rate, data, &w);
    if (all.empty()) {
        if (why->empty()) *why = any ? "no dividers of it make " + timing_rate(rate) + " out of " + timing_hz(a.clock) : other ? "no mode of it for " + timing_rate(rate) + " is called " + a.mode : timing_rate(rate) + " is no rate it is made for";
        return all;
    }
    *why = {};
    if (!a.checks()) *why = keep_to_ceiling(u, a, &all);  // (dividers said already are shown, and marked)
    // The nearest rate first (a ceiling's are all under it); of those alike,
    // CAN's best sample point and its most quanta, and the finest steps (the
    // least prescaling) of the others.
    const double at = sample_wanted(a, rate);
    const auto worse = [&](const TimingWay& w) { return std::round(std::fabs(w.error) * 1e7) / 1e7; };
    std::ranges::stable_sort(all, [&](const TimingWay& x, const TimingWay& y) {
        if ((u.bus == TimedBus::kI2c || timing_ceiling(u.bus)) && x.wrong.empty() != y.wrong.empty()) return x.wrong.empty();
        if (worse(x) != worse(y)) return worse(x) < worse(y);
        if (u.bus == TimedBus::kCan) {
            const double dx = std::round(std::fabs(x.sample - at) * 1e4), dy = std::round(std::fabs(y.sample - at) * 1e4);
            if (dx != dy) return dx < dy;
        }
        return x.pre < y.pre;
    });
    if (all.size() > kMostWays) all.resize(kMostWays);
    return all;
}

}  // namespace

TimingAnswer timing_solve(const TimingUnit& u, const TimingAsk& ask) {
    TimingAnswer a;
    a.ways = solve(u, u.modes, ask, ask.rate, false, &a.why);
    if (!ask.data || a.ways.empty()) return a;
    if (u.data.empty()) return a.why = u.name + " has no faster data rate (CAN FD)", a;
    a.data = solve(u, u.data, ask, ask.data, true, &a.why);
    // (The two best with one prescaler: the quanta stay as long when the rate
    // changes in the middle of a frame, as CiA 601-3 has it.)
    if (!a.data.empty() && !ask.checks() && a.data.front().pre != a.ways.front().pre)
        for (size_t i = 0; i < a.ways.size(); ++i) {
            const auto d = std::ranges::find_if(a.data, [&](const TimingWay& w) { return w.pre == a.ways[i].pre && std::fabs(w.error) <= std::fabs(a.data.front().error) + 1e-9; });
            if (d == a.data.end() || std::fabs(a.ways[i].error) > std::fabs(a.ways.front().error) + 1e-9) continue;
            std::rotate(a.ways.begin(), a.ways.begin() + static_cast<std::ptrdiff_t>(i), a.ways.begin() + static_cast<std::ptrdiff_t>(i) + 1);
            std::rotate(a.data.begin(), d, d + 1);
            break;
        }
    return a;
}

std::vector<TimingLine> timing_page(const TimingUnit& u, const TimingAsk& ask, const TimingAnswer& a, size_t chosen, size_t chosen_data) {
    std::vector<TimingLine> out;
    const auto put = [&](std::string text, u8 style = 0, int way = -1, bool data = false) { out.push_back({std::move(text), style, way, data}); };
    const auto cell = [](std::string s, int n) {
        while (static_cast<int>(std::ranges::count_if(s, [](char c) { return (c & 0xC0) != 0x80; })) < n) s += ' ';
        return s + "  ";
    };
    put(u.name + "  \xC2\xB7 " + bus_name(u.bus) + "  \xC2\xB7 " + (timing_ceiling(u.bus) ? "at most " : "") + timing_rate(ask.rate) + (ask.data ? " and " + timing_rate(ask.data) : "") + " from " + timing_hz(ask.clock) + " (" + u.clock + ")", 3);
    put(std::string(a.ways.empty() ? "" : "Enter a row's registers     ") + "r clock and rate     o peripheral", 4);
    put("");
    const auto table = [&](const std::vector<TimingWay>& ways, size_t at, bool data) {
        if (ways.empty()) return;
        const TimingMode& m = *ways.front().mode;
        const bool can = u.bus == TimedBus::kCan, i2c = u.bus == TimedBus::kI2c;
        const bool pre = std::ranges::any_of(ways, [](const TimingWay& w) { return w.mode->pre.size() > 1; }), named = std::ranges::any_of(ways, [](const TimingWay& w) { return !w.mode->name.empty(); });
        if (ask.data) put(data ? "Data, " + timing_rate(ask.data) : "Arbitration, " + timing_rate(ask.rate), 3);
        std::string head = "  " + cell("Rate", 14) + cell("Error", 9);
        if (pre) head += cell("pre", 5);
        head += can ? cell("seg1", 4) + cell("seg2", 4) + cell("sjw", 3) + cell("Sampled", 7) + cell("Clock may be off", 16) : m.split ? cell("low", 5) + cell("high", 5) : cell("n", 9);
        if (i2c) head += cell("SCL low", 8) + cell("SCL high", 8);
        if (named) head += "Mode";
        put(head, 4);
        for (size_t i = 0; i < ways.size(); ++i) {
            const TimingWay& w = ways[i];
            std::string l = (i == at ? "\xE2\x96\xB8 " : "  ") + cell(timing_rate(w.rate), 14) + cell(std::fabs(w.error) < 5e-6 ? "0 %" : fmt("%+.2f %%", w.error * 100), 9);
            if (pre) l += cell(fmt("%g", w.pre), 5);
            if (can) l += cell(fmt("%g", w.seg1), 4) + cell(fmt("%g", w.seg2), 4) + cell(fmt("%g", w.sjw), 3) + cell(fmt("%.1f %%", w.sample * 100), 7) + cell(fmt("\xC2\xB1%.2f %%", w.clock_error * 100), 16);
            else if (m.split) l += cell(fmt("%g", w.low), 5) + cell(fmt("%g", w.high), 5);
            else l += cell(fmt("%.8g", w.n), 9);
            if (i2c) l += cell(fmt("%.0f ns", w.low_ns), 8) + cell(fmt("%.0f ns", w.high_ns), 8);
            l += w.mode->name;
            if (!w.wrong.empty()) l += "  !";
            put(l, 0, static_cast<int>(i), data);
        }
        put("");
        const TimingWay& w = ways[std::min(at, ways.size() - 1)];
        for (const std::string& x : w.wrong) put("  ! " + x, 3);
        size_t wide = 0;
        for (const auto& [name, v] : w.set) wide = std::max(wide, name.size());
        for (const auto& [name, v] : w.set) put("  " + cell(name, static_cast<int>(wide)) + v);
        put("");
    };
    table(a.ways, chosen, false);
    table(a.data, chosen_data, true);
    for (size_t at = 0; at < a.why.size();) {
        const size_t end = std::min(a.why.find('\n', at), a.why.size());
        put((at ? "  " : "! ") + a.why.substr(at, end - at), 3);
        at = end + 1;
    }
    if (!u.note.empty()) put(u.note, 4);
    return out;
}

}  // namespace blit

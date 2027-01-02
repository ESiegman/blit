#pragma once
// A bus's bit timing worked out from the clock of the peripheral that drives
// it (appbustiming.cpp): the prescalers and counts that come nearest to the
// rate asked for, how far off each is, and what is to be written in the
// registers for it. CAN has its sample point and what clock error it bears,
// I2C the low and high times its specification asks for, a UART what is left
// of a frame's margin.
//
// Each peripheral is described in JSON (kBuiltIn, bustiming.cpp, and a
// project's own .blit/bus-timing.json): what its dividers can be, never a
// chip's name in code. Reads and runs nothing.
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

enum class TimedBus : u8 { kUart, kSpi, kI2c, kCan };
const char* bus_name(TimedBus b);  // "UART"
// Whether the rate asked for is the most there may be (SPI: what the device
// takes), and not one to come near to from either side: a way that is faster
// is never an answer, and where nothing is slow enough there is none.
bool timing_ceiling(TimedBus b);

// What a divider can be: from..to by step (1/16 for one with a fraction), or these.
struct TimingRange {
    double from = 1, to = 1, step = 1;
    std::vector<double> values;
    double clamp_up(double v) const;    // the least of them not under v (its largest, when all are)
    double clamp_near(double v) const;  // the nearest
    bool has(double v) const;
    size_t size() const;
    double at(size_t i) const;
};

// One way a peripheral makes its clock (oversampling by 16, fast mode's duty).
//   UART, SPI   rate = clock / (times * pre * n)
//   I2C         one count n: low = low_times * pre * n + low_plus clocks, high likewise;
//               or two of their own (split): low = pre * low, high = pre * high
//   CAN         rate = clock / (times * pre * (1 + seg1 + seg2))
struct TimingMode {
    std::string name;
    double times = 1;
    TimingRange pre, n;                         // (pre: 1, where there is none)
    double from_hz = 0, to_hz = 0;              // (the rates it is for; 0: any)
    bool split = false;
    double low_times = 1, high_times = 1, low_plus = 0, high_plus = 0;
    double sync = 0;                            // (I2C: clocks it adds to each period, to see its own edges)
    TimingRange low, high;
    TimingRange seg1, seg2;
    double sjw = 1;                             // (CAN: the most it can be)
    std::vector<std::pair<std::string, std::string>> set;  // a register's or a setting's name, and the expression for it
};

struct TimingUnit {
    std::string name, clock, note;  // "STM32 USART", "PCLK1 or PCLK2"
    TimedBus bus = TimedBus::kUart;
    std::vector<std::string> chips;  // (how a run configuration's chip starts: "stm32f4")
    std::vector<std::string> ioc;    // (where a CubeMX project says this clock: "RCC.APB1Freq_Value")
    double hz = 0;                   // a usual clock, to begin with
    std::vector<TimingMode> modes, data;  // (data: CAN FD's faster part)
};

// JSON's "units"; what is wrong with it in errors, a line each.
std::vector<TimingUnit> timing_units_read(std::string_view json, std::vector<std::string>* errors);
const std::vector<TimingUnit>& timing_units();  // those built in
// Whether a unit is this chip's ("STM32F411CEUx", "ESP32-S3"): no other of
// its bus names the chip more closely (an ESP32-S3's I2C is not the ESP32's).
bool timing_of_chip(const TimingUnit& unit, std::string_view chip, const std::vector<TimingUnit>& all);

// What is asked: "8MHz 100k", "80M 500k 2M" (CAN FD's data rate),
// "sample=80" (CAN's sample point in percent), "rise=250 fall=30" (I2C's
// edges in ns), and dividers set already, to be checked: "pre=4 seg1=13
// seg2=2", "n=8.6875", "low=20 high=16".
struct TimingAsk {
    double clock = 0, rate = 0, data = 0;  // (0: not said, and refused where it is; sample's too)
    double sample = 0;
    // (Those that can be said to be 0, which is not the same as not said.)
    std::optional<double> rise, fall;
    std::optional<double> pre, n, low, high, seg1, seg2;
    std::string mode;  // ("mode=": a mode whose name has this)
    bool checks() const { return pre || n || low || high || seg1 || seg2; }
};
bool timing_ask_read(std::string_view text, TimingAsk* out, std::string* why);
// "84 MHz", "115.2 kbit/s"; a number with k or M after it ("8M", "115200", "2.5MHz", "500kbit/s").
std::string timing_hz(double hz);
std::string timing_rate(double bits);
bool timing_number(std::string_view text, double* out);

struct TimingWay {
    const TimingMode* mode = nullptr;
    double pre = 1, n = 0, low = 0, high = 0, seg1 = 0, seg2 = 0, sjw = 0;
    double rate = 0;
    double error = 0;            // of the rate asked for: 0.0016 is 0.16 % too fast
    double sample = 0;           // CAN: of the bit
    double clock_error = 0;      // CAN: how far off each node's clock may be
    double low_ns = 0, high_ns = 0;  // I2C
    std::vector<std::pair<std::string, std::string>> set;  // the registers, worked out ("BRR", "0x8B")
    std::vector<std::string> wrong;  // what the bus's rules say against it
};
struct TimingAnswer {
    std::vector<TimingWay> ways, data;  // the best first (one, where the dividers were said)
    std::string why;                    // (none: why, and for a ceiling, on a second line, the closest there is)
};
// (The unit is to outlive the answer.)
TimingAnswer timing_solve(const TimingUnit& unit, const TimingAsk& ask);

// The answer as the tab's lines: each way a row, then the chosen one's
// registers. style: 0 as it is, 3 a heading, 4 quieter; way: the row's (-1 none).
struct TimingLine {
    std::string text;
    u8 style = 0;
    int way = -1;
    bool data = false;
};
std::vector<TimingLine> timing_page(const TimingUnit& unit, const TimingAsk& ask, const TimingAnswer& a, size_t chosen, size_t chosen_data);

}  // namespace blit

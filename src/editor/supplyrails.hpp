#pragma once
// Power supply rails from a table: .blit/rails.csv, a row a step ("3V3" to
// 3.3 V, half an amp at the most, 10 ms after the row before it), read into
// the rails there are and the steps that bring them up; a supply spoken to by
// its make's description (instrument.hpp); and what the rails measured, as a
// wave's dump on the shared time cursor. No window and no thread here
// (apprails.cpp has both).
//
//     rail,  instrument,    channel, volts, amps, wait ms
//     3V3,   192.168.1.50,  1,       3.3,   0.5,
//     1V2,   192.168.1.50,  2,       1.2,   1,    10
//     3V3,   ,              ,        2.7,   ,     500      (later: a brown-out)
//     3V3,   ,              ,        off,   ,     100
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "instrument.hpp"
#include "scpi.hpp"

namespace blit {

struct Rail {
    std::string name, address, channel;
    double volts = 0;            // as its first row has it
    std::optional<double> amps;  // (none: the supply's limit left as it is)
};
struct RailStep {
    size_t rail = 0;
    bool off = false;
    double volts = 0;
    std::optional<double> amps;
    int wait_ms = 0;  // after the step before it
    int line = 0;     // its row in the file, from 1
};
struct RailTable {
    std::vector<Rail> rails;
    std::vector<RailStep> steps;
    const Rail* find(std::string_view name) const;
};
bool rails_read(std::string_view csv, RailTable* out, std::string* why);
extern const char* const kRailsExample;  // what a new .blit/rails.csv has
// That for a supply at `address`, its rows on it; and a row for one put after
// a table's, in the columns it has: a comment, as no volts are known to be
// right for what hangs on it (`line`: its line in the text, from 0).
std::string rails_example(const std::string& address);
std::string rails_with(std::string csv, const std::string& address, u64* line);
// "3.3", "3.3 V", "500 mA": all of it a number and its unit (`unit` 'V' or 'A').
bool rail_value(std::string_view text, char unit, double* out);

// How a rail is now, as its supply says.
struct RailNow {
    std::optional<double> set_volts, set_amps, volts, amps;
    std::optional<bool> on;
};

// One supply. All of it blocks, and says why when it could not.
class Supply {
public:
    // Its *IDN? asked and its description found among `all` (null, and why).
    static std::unique_ptr<Supply> meet(std::unique_ptr<ScpiLink> link, const std::vector<InstrumentDesc>& all, std::string* why);
    const std::string& model() const { return model_; }
    const InstrumentDesc& desc() const { return desc_; }
    // Each checked with the supply's own list of errors, where it has one.
    bool set(const std::string& channel, std::optional<double> volts, std::optional<double> amps, const std::shared_ptr<const HwGate>& gate, std::string* why);
    bool output(const std::string& channel, bool on, const std::shared_ptr<const HwGate>& gate, std::string* why);
    bool measure(const std::string& channel, RailNow* now, std::string* why);  // volts and amps
    bool look(const std::string& channel, RailNow* now, std::string* why);     // and what it is set to
    // Whether what went wrong last was the link's (it is to be opened again).
    bool lost() const { return lost_; }

private:
    Supply(std::unique_ptr<ScpiLink> link, InstrumentDesc desc, std::string model) : link_(std::move(link)), desc_(std::move(desc)), model_(std::move(model)) {}
    bool has(const std::string& channel, std::string* why) const;
    bool change(const std::vector<std::pair<std::string_view, InstrumentVars>>& what, const std::shared_ptr<const HwGate>& gate, std::string* why);
    std::unique_ptr<ScpiLink> link_;
    InstrumentDesc desc_;
    std::string model_;
    bool lost_ = false;
};

// What makes one of a supply's commands or reads one of its answers, for
// scripts (luaapi_hardware.cpp), which have a link of their own.
std::vector<std::string> supply_commands(const InstrumentDesc& d, std::string_view what, const std::string& channel, double value);
bool supply_answer(const InstrumentDesc& d, std::string_view what, const std::string& channel, std::string_view answer, double* out, std::string* why);

// The log: its head (each rail a scope with volts, amps and watts), then a
// rail's reading, `us` microseconds after the start. Readings come in order.
std::string rails_vcd_head(const std::vector<std::string>& rails, i64 unix_ns);
std::string rails_vcd_reading(size_t rail, u64 us, double volts, double amps);

}  // namespace blit

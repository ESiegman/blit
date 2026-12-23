#pragma once
// What blit knows of each make of bench instrument: an oscilloscope's or a
// supply's own commands, described as data (InstrumentDesc), so that the
// scope capture (scopetrace.hpp) and the supply rails (supplyrails.hpp) name
// no vendor. The descriptions blit has are JSON in instrument.cpp, a make an
// entry; a project's own, in .blit/instruments/*.json, are read the same way
// and come before them, "like" taking the rest from one that is there. (The
// keys: docs/embedded.md, "Describing an instrument".)
//
// InstrumentTalk says a description's commands over a link (scpi.hpp),
// asking the gate right before each (hwgate.hpp), on a thread that may wait.
#include <atomic>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "hwgate.hpp"
#include "scpi.hpp"

namespace blit {

struct InstrumentDesc {
    enum Kind : u8 { kScope, kSupply } kind = kScope;
    std::string name;  // "Rigol DP800"
    std::string file;  // the project's file it is from ("": blit's own)
    // What it answers *IDN? with: one of the makers in it, and its second
    // field one of the models ("DP8*"; none: only for others to be like).
    std::vector<std::string> makers, models;
    std::vector<std::string> channels;  // as its commands write them, in {ch}
    int pause_ms = 0;                   // left between two commands (it loses them otherwise)
    // What is sent, by what it does ("stop", "volts", "on"...), with {ch}, {v} and the like in it.
    std::map<std::string, std::vector<std::string>, std::less<>> commands;
    // What is asked: a query, and which of the answer's comma-separated fields (-1: all of it).
    struct Query {
        std::string ask;
        int field = -1;
    };
    // Numbers, for the formulas: a channel's, asked once it is set up; and
    // those that hang on the part of the record chosen, asked after "part".
    std::map<std::string, Query, std::less<>> values, scale;
    std::map<std::string, std::string, std::less<>> was;  // how it was set, asked first, to be put back
    std::map<std::string, std::string, std::less<>> formulas;
    std::string stopped;  // (a scope's) the word its state's answer is when it is not running
    // A sample, as the scope sends it.
    int bytes = 1;
    bool is_signed = false, big_endian = false;
    u64 chunk = 0;  // the most samples in one read (0: all of them)

    const std::string* query(std::string_view what) const;  // the first of `commands`'
    bool has(std::string_view what) const { return commands.find(what) != commands.end(); }
};

// The descriptions in a file's text (an object, or a list of them), added to
// `all`; false, and why, when one is wrong (none of the file's is added).
bool instrument_read(std::string text, const std::string& file, std::vector<InstrumentDesc>* all, std::string* why);
// blit's own; and with the project's (root "": none; `why`: what is wrong
// with those left out). A worker's call: it reads files.
const std::vector<InstrumentDesc>& instruments_known();
std::vector<InstrumentDesc> instruments_of(const std::string& root, std::string* why);
// The one an *IDN? answer is of, the last one described first; null if none is.
const InstrumentDesc* instrument_match(const std::vector<InstrumentDesc>& all, InstrumentDesc::Kind kind, std::string_view idn);
// "DS1104Z" of "RIGOL TECHNOLOGIES,DS1104Z,DS1ZA1,00.04.04" (all of it, where it has no second field).
std::string instrument_model(std::string_view idn);

using InstrumentVars = std::vector<std::pair<std::string_view, std::string>>;
// A command with each {name} in it filled in.
std::string instrument_fill(std::string_view command, const InstrumentVars& vars);
// A number as commands write it: "3.3", "0.0005".
std::string instrument_number_text(double v);
// The number an answer is: "+1.2E+00", "5.00E-01V", "500.0kSa/s", "0x24", "ON" (1), "3.3 V".
bool instrument_number(std::string_view answer, double* out);
// A formula worked out with names for numbers (calc.hpp's; 7 / 2 is 3.5).
bool instrument_formula(std::string_view formula, const std::vector<std::pair<std::string_view, double>>& names, double* out, std::string* why);

class InstrumentTalk {
public:
    // `stop`: given up before the next command once it is set.
    InstrumentTalk(ScpiLink& link, const InstrumentDesc& desc, std::shared_ptr<const HwGate> gate, const std::atomic<bool>* stop = nullptr)
        : link_(link), desc_(desc), gate_(std::move(gate)), stop_(stop) {}
    const InstrumentDesc& desc() const { return desc_; }

    bool say(const std::string& command, std::string* why);
    bool ask(const std::string& command, std::string* answer, std::string* why);
    bool block(const std::string& command, std::string* bytes, std::string* why);
    // The description's commands for `what`, one after another (none: nothing is sent).
    bool did(std::string_view what, const InstrumentVars& vars, std::string* why);
    // The number the description's query for `what` gives.
    bool number(std::string_view what, const InstrumentVars& vars, double* out, std::string* why);
    // The errors it has kept read and forgotten: what they say ("": none, or it has no way to ask).
    std::string errors();

private:
    bool may(std::string* why);
    ScpiLink& link_;
    const InstrumentDesc& desc_;
    std::shared_ptr<const HwGate> gate_;
    const std::atomic<bool>* stop_;
    u64 next_ns_ = 0;  // (pause_ms)
};

}  // namespace blit

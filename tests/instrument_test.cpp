// Bench instruments by their descriptions (instrument.hpp), a scope's traces
// read by them and written as a dump (scopetrace.hpp), and the supply rails'
// table, supplies and log (supplyrails.hpp), over links that answer here.
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <string>

#include "instrument.hpp"
#include "scopetrace.hpp"
#include "supplyrails.hpp"
#include "strutil.hpp"
#include "timebus.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string num(double v) {
    char b[48];
    std::snprintf(b, sizeof b, "%.6g", v);
    return b;
}
static std::string number(const char* text) {
    double v = 0;
    return instrument_number(text, &v) ? num(v) : "none";
}

// A link whose instrument is a function: what it answers ("" nothing).
class Told : public ScpiLink {
public:
    bool in_step(std::string*) override { return true; }
    std::function<std::string(const std::string&)> answer;
    std::string heard;
    bool send(const std::string& cmd, std::string* got, std::string* why) override {
        heard += cmd + ";";
        const std::string a = answer(cmd);
        if (!got) return true;
        if (a.empty()) return *why = "no answer in 3 s", false;
        return *got = a, true;
    }
    bool read_block(const std::string& cmd, std::string* bytes, std::string* why) override {
        heard += cmd + ";";
        *bytes = answer(cmd);
        return !bytes->empty() || (*why = "no answer in 3 s", false);
    }
};

static const InstrumentDesc* named(const char* idn, InstrumentDesc::Kind kind) { return instrument_match(instruments_known(), kind, idn); }
static std::string name_of(const char* idn, InstrumentDesc::Kind kind) {
    const InstrumentDesc* d = named(idn, kind);
    return d ? d->name : "none";
}

static std::string read(const char* csv) {
    RailTable t;
    std::string why;
    if (!rails_read(csv, &t, &why)) return "no: " + why;
    std::string out;
    for (const Rail& r : t.rails) out += r.name + "=" + r.address + "/" + r.channel + " ";
    for (const RailStep& s : t.steps) out += "| " + t.rails[s.rail].name + " " + (s.off ? "off" : num(s.volts) + (s.amps ? "," + num(*s.amps) : "")) + " +" + std::to_string(s.wait_ms) + " ";
    out.pop_back();
    return out;
}

static std::string said(const char* idn, const char* what, const char* ch, double v) {
    std::string out;
    for (const std::string& c : supply_commands(*named(idn, InstrumentDesc::kSupply), what, ch, v)) out += c;
    return out;
}

int main() {
    constexpr auto kScope = InstrumentDesc::kScope;
    constexpr auto kSupply = InstrumentDesc::kSupply;
    // Every one of blit's own is read, and answers to its own instruments.
    check("blit's own descriptions", std::to_string(instruments_known().size()), "9");
    check("an InfiniiVision", name_of("KEYSIGHT TECHNOLOGIES,DSOX3024T,MY1,07.30", kScope), "Keysight InfiniiVision");
    check("an older one", name_of("AGILENT TECHNOLOGIES,DSO-X 2002A,MY1,02.41", kScope), "Keysight InfiniiVision");
    check("an Infiniium is not one", name_of("KEYSIGHT TECHNOLOGIES,DSOX91604A,MY1,06.0", kScope), "none");
    check("a DS1000Z", name_of("RIGOL TECHNOLOGIES,DS1104Z,DS1ZA1,00.04.04", kScope), "Rigol DS1000Z");
    check("an MDO3000", name_of("TEKTRONIX,MDO3024,C01,CF:91.1CT FV:v1.30", kScope), "Tektronix MDO and DPO");
    check("a 4 Series", name_of("TEKTRONIX,MSO44,C01,CF:91.1CT FV:1.2", kScope), "Tektronix 2 to 6 Series");
    check("an SDS1000X-E", name_of("Siglent Technologies,SDS1104X-E,SDS1,8.1.6", kScope), "Siglent SDS1000X-E and SDS2000X-E");
    check("a supply is no scope", name_of("RIGOL TECHNOLOGIES,DP832A,DP8,00.01", kScope), "none");
    check("a DP800", name_of("RIGOL TECHNOLOGIES,DP832A,DP8,00.01", kSupply), "Rigol DP800");
    check("an E36300", name_of("Keysight Technologies,E36312A,MY1,1.0", kSupply), "Keysight E36300");
    check("an SPD3303X", name_of("Siglent Technologies,SPD3303X-E,SPD3,1.01", kSupply), "Siglent SPD3303X");
    check("one nobody described", name_of("ACME,PSU1,1,1", kSupply), "none");

    check("numbers", number("+1.2E+00") + " " + number("5.00E-01V") + " " + number("500.0kSa/s") + " " + number("1.00GSa/s") + " " + number("3.3 V") + " " + number("20mV") + " " + number("0x24") + " " + number("ON") + " " + number("off") + " " + number("+0,\"No error\""),
          "1.2 0.5 500000 1e+09 3.3 0.02 36 1 0 0");
    check("none", number("STOP") + " " + number("") + " " + number("0x"), "none none none");
    check("as commands write them", instrument_number_text(3.3) + " " + instrument_number_text(0) + " " + instrument_number_text(-5) + " " + instrument_number_text(0.0005) + " " + instrument_number_text(1e-9), "3.3 0 -5 0.0005 0");
    check("filled in", instrument_fill("OUTP CH{ch},{on}", {{"ch", "2"}}), "OUTP CH2,{on}");

    // A table for an instrument of the desk: its address filled in, in the
    // columns the table has; a comment, until its rail and volts are given.
    const std::string visa = "USB0::0x1AB1::0x0E11::DP8C1::INSTR";
    const std::string made = rails_example(visa);
    check("a new table, on that supply", std::to_string(made.find("192.168.1.50") == std::string::npos) + (made.find("# 3V3," + visa + ",1,3.3,0.5,\n") != std::string::npos ? " yes" : " no"), "1 yes");
    auto with = [&](const std::string& text, const std::string& address) {  // (the text, then the row's line)
        u64 line_at = 0;
        const std::string got = rails_with(text, address, &line_at);
        return got + std::to_string(line_at);
    };
    check("a row in its columns", with("rail,volts,supply\nA,5,10.0.0.1", visa), "rail,volts,supply\nA,5,10.0.0.1\n# NAME,3.3," + visa + "\n2");
    check("after comments and a mark", with("\xEF\xBB\xBF# mine\nRail, Instrument ,Volts\n", "a,b"), "\xEF\xBB\xBF# mine\nRail, Instrument ,Volts\n# NAME,\"a,b\",3.3\n2");
    check("an empty one", with("", visa), "rail,instrument,channel,volts,amps,wait ms\n# NAME," + visa + ",1,3.3,0.5,\n1");
    check("its comment taken away, it is a table", read(("rail,instrument,channel,volts,amps,wait ms\nNAME," + visa + ",1,3.3,0.5,\n").c_str()), "NAME=" + visa + "/1 | NAME 3.3,0.5 +0");

    // A project's own.
    std::string why;
    std::vector<InstrumentDesc> all = instruments_known();
    check("one like another", instrument_read(R"({"name": "ACME", "like": "SCPI supply", "makers": "ACME", "models": "PSU*", "channels": ["A", "B"], "on": ["SEL {ch}", "OUTP 1"]})", "f", &all, &why) ? instrument_match(all, kSupply, "acme,psu1,1,1")->name : why, "ACME");
    check("its commands, and the others'", all.back().commands["on"][1] + " " + all.back().commands["volts"][0], "OUTP 1 VOLT {v}");
    const auto wrong = [&](const char* text) { return instrument_read(text, "f", &all, &why) ? "read" : why; };
    check("a key misspelt", wrong(R"({"name": "X", "like": "SCPI supply", "vots": "V"})"), "X: \"vots\" is nothing blit knows of an instrument");
    check("like nothing", wrong(R"({"name": "X", "like": "Y"})"), "X: no instrument is called \"Y\" for it to be like");
    check("what it lacks", wrong(R"({"name": "X", "kind": "scope", "channels": ["1"], "shown": "S?"})"), "X: it does not say its \"state\"");
    check("not JSON", wrong("{"), "not JSON at line 1, column 2");
    check("none of those was added", std::to_string(all.size()), "10");

    // Each supply's own commands.
    const char *dp = "RIGOL TECHNOLOGIES,DP832,1,1", *e36 = "Keysight Technologies,E36313A,1,1", *spd = "Siglent Technologies,SPD3303X,1,1";
    check("DP800", said(dp, "volts", "2", 3.3) + " " + said(dp, "on", "2", 0) + " " + said(dp, "measured amps?", "2", 0), ":SOUR2:VOLT 3.3 :OUTP CH2,ON :MEAS:CURR? CH2");
    check("E36300", said(e36, "amps", "1", 0.5) + " " + said(e36, "off", "1", 0) + " " + said(e36, "measured volts?", "3", 0), "CURR 0.5,(@1) OUTP OFF,(@1) MEAS:VOLT? (@3)");
    check("SPD3303X", said(spd, "volts", "2", 12) + " " + said(spd, "on?", "2", 0), "CH2:VOLT 12 SYST:STAT?");
    double v = 0;
    std::string on;
    for (const char* ch : {"1", "2"}) on += supply_answer(*named(spd, kSupply), "on?", ch, "0x24", &v, &why) ? num(v) : why;
    check("which outputs are on, out of one word", on, "01");

    // The table.
    check("a table", read("rail,instrument,channel,volts,amps,wait ms\n# a note\n3V3, 10.0.0.5 ,1,3.3,500 mA,\n1V2,10.0.0.5,2,1.2 V,,10\n3V3,,,2.7,,500\n3V3,,,off,,\n"),
          "3V3=10.0.0.5/1 1V2=10.0.0.5/2 | 3V3 3.3,0.5 +0 | 1V2 1.2 +10 | 3V3 2.7 +500 | 3V3 off +0");
    check("its columns in another order, CRLF", read("volts,rail,supply\r\n5,VBUS,/dev/usbtmc0\r\n"), "VBUS=/dev/usbtmc0/1 | VBUS 5 +0");
    check("the example has none yet", read(kRailsExample), "no: it has no rails yet");
    std::string example = kRailsExample;
    for (size_t at; (at = example.find("# 3V3")) != std::string::npos || (at = example.find("# 1V2")) != std::string::npos;) example.erase(at, 2);
    check("and is one, its #s taken away", read(example.c_str()), "3V3=192.168.1.50/1 1V2=192.168.1.50/2 | 3V3 3.3,0.5 +0 | 1V2 1.2,1 +10 | 3V3 2.7 +500");
    check("volts that are none", read("rail,instrument,volts\nA,h,3V3\n"), "no: line 2: A's volts are \"3V3\" (a number, or off)");
    check("a column unknown", read("rail,instrument,volts,ohms\n"), "no: line 1: no column is called \"ohms\" (rail, instrument, channel, volts, amps, wait ms)");
    check("two on one channel", read("rail,instrument,volts\nA,h,1\nB,h,2\n"), "no: line 3: B is on the channel A is on");
    check("moved", read("rail,instrument,volts\nA,h,1\nA,g,2\n"), "no: line 3: A is on h channel 1 above");
    check("off first", read("rail,instrument,volts\nA,h,off\n"), "no: line 2: A's first row says its volts");
    check("no head", read("3V3,h,1,3.3\n"), "no: line 1: no column is called \"3V3\" (rail, instrument, channel, volts, amps, wait ms)");
    std::string values;
    for (const char* s : {"3.3", "-5 V", "500mA", "500 mV", "1A", "nan", "5 5", "0x5", ""}) values += (rail_value(s, 'V', &v) ? num(v) : "x") + " ";
    check("volts typed", values, "3.3 -5 x 0.5 x x x x x ");

    // A supply set, checked, read.
    {
        auto link = std::make_unique<Told>();
        Told* t = link.get();
        std::string error = "-100,\"from before\"";
        t->answer = [&](const std::string& c) -> std::string {
            if (c == "*IDN?") return "RIGOL TECHNOLOGIES,DP832,1,1";
            if (c == ":SYST:ERR?") return std::exchange(error, "0,\"No error\"");
            if (c == ":SOUR1:VOLT 99") error = "-222,\"Data out of range\"";
            if (c == ":OUTP? CH1") return "ON";
            if (c == ":SOUR1:VOLT?" || c == ":MEAS:VOLT? CH1") return "3.300";
            if (c == ":SOUR1:CURR?") return "0.500";
            return c == ":MEAS:CURR? CH1" ? "0.0120" : "";
        };
        std::unique_ptr<Supply> s = Supply::meet(std::move(link), instruments_known(), &why);
        check("met", s ? s->model() : why, "DP832");
        t->heard.clear();
        check("set", s->set("1", 3.3, 0.5, nullptr, &why) && s->output("1", true, nullptr, &why) ? t->heard : why, ":SOUR1:CURR 0.5;:SOUR1:VOLT 3.3;:SYST:ERR?;:OUTP CH1,ON;:SYST:ERR?;");
        check("what it would not have", s->set("1", 99, std::nullopt, nullptr, &why) ? "set" : why, "the supply says -222,\"Data out of range\"");
        check("its link is as good", s->lost() ? "lost" : "there", "there");
        check("no such channel", s->output("4", true, nullptr, &why) ? "on" : why, "a Rigol DP800 has no channel 4");
        RailNow now;
        check("looked at", s->look("1", &now, &why) ? num(*now.set_volts) + " " + num(*now.set_amps) + " " + (*now.on ? "on" : "off") + " " + num(*now.volts) + " " + num(*now.amps) : why, "3.3 0.5 on 3.3 0.012");
        t->heard.clear();
        const auto shut = std::make_shared<HwGate>();
        check("not armed", s->output("1", false, shut, &why) ? "off" : why, "hardware is not armed for scripts");
        check("and nothing sent", t->heard, "");
    }

    // What is asked for of a scope.
    ScopeAsk ask;
    const auto asked = [&](const char* text) {
        if (!scope_ask_read(text, &ask, &why)) return "no: " + why;
        std::string out = ask.address + (ask.single ? " single" : "");
        for (const std::string& c : ask.channels) out += " " + c;
        return out + " " + std::to_string(ask.most);
    };
    check("an address", asked(" 10.0.0.9:5555 "), "10.0.0.9:5555 1000000");
    check("all of it", asked("scope.lab single 1,CH3 points=5000"), "scope.lab single 1 3 5000");
    check("not that", asked("scope.lab triple"), "no: \"triple\" is not \"single\", channels (1,3) or points=N");

    // A Rigol's record of 600000 samples in three parts, two channels on, stopped before.
    {
        Told t;
        int first = 1, last = 0;
        bool running = true;
        t.answer = [&](const std::string& c) -> std::string {
            if (c == ":TRIG:STAT?") return running ? "TD" : "STOP";
            if (c == ":STOP") running = false;
            if (c == ":RUN") running = true;
            if (c.ends_with(":DISP?")) return c == ":CHAN1:DISP?" || c == ":CHAN3:DISP?" ? "1" : "0";
            if (c == ":WAV:PRE?") return "0,2,600000,1,1.000000e-09,-3.000000e-04,0,4.000000e-02,-75,127";
            if (c.starts_with(":WAV:STAR ")) first = std::atoi(c.c_str() + 10);
            if (c.starts_with(":WAV:STOP ")) last = std::atoi(c.c_str() + 10);
            if (c == ":WAV:DATA?") {
                std::string b(static_cast<size_t>(last - first + 1), '\x34');  // 52: 0 V
                if (first <= 300001 && 300001 <= last) b[static_cast<size_t>(300001 - first)] = static_cast<char>(152);  // 4 V, at the trigger
                return b;
            }
            return "";
        };
        const std::atomic<bool> stop{false};
        ScopeTrace trace;
        (void)scope_ask_read("x points=1000", &ask, &why);
        const bool ok = scope_capture(t, *named("RIGOL TECHNOLOGIES,DS1104Z,1,1", kScope), "RIGOL TECHNOLOGIES,DS1104Z,1,1", ask, nullptr, stop, &trace, &why);
        check("read", ok ? scope_words(trace) : why, "CH1 and CH3, 600000 samples each, 1 ns apart (the lowest and highest of every 1200 kept)");
        check("on the wall clock, and running again", std::string(trace.placed ? "placed" : "not") + (running ? " running" : " stopped"), "placed running");
        std::string glitch;
        for (const ScopeChannel& c : trace.channels)
            for (size_t i = 0; i < c.at.size(); ++i)
                if (c.volts[i] > 1) glitch += c.name + "@" + std::to_string(c.at[i]) + "=" + num(static_cast<double>(c.volts[i])) + " ";
        check("the one sample that is not 0, kept", glitch, "CH1@300000=4 CH3@300000=4 ");
        check("in parts", std::to_string(str_split(t.heard, ':').size() > 0 && t.heard.find(":WAV:STAR 250001;:WAV:STOP 500000;:WAV:DATA?;:WAV:STAR 500001;:WAV:STOP 600000;:WAV:DATA?;") != std::string::npos), "1");
        const std::string vcd = scope_vcd(trace);
        check("its glitch at the trigger", vcd.find("#300000000\n1!\nr4 \"\nr4 #\n") != std::string::npos ? "there" : vcd.substr(0, 600), "there");
        i64 at = 0;
        check("its first sample's time", vcd_time_origin(vcd, &at) && at == trace.trigger_unix_ns - 300000 ? "there" : "not", "there");
        // Not to be had, and as it was found all the same.
        (void)scope_ask_read("x 5", &ask, &why);
        check("no such channel", scope_capture(t, *named("RIGOL TECHNOLOGIES,DS1104Z,1,1", kScope), "", ask, nullptr, stop, &trace, &why) ? "read" : why, "Rigol DS1000Z has no channel 5");
        const std::atomic<bool> now{true};
        check("stopped", scope_capture(t, *named("RIGOL TECHNOLOGIES,DS1104Z,1,1", kScope), "", ask, nullptr, now, &trace, &why) ? "read" : why, "stopped");
        check("still running", running ? "yes" : "no", "yes");
    }
    // Fewer than are kept: as they are, one line a change.
    ScopeTrace two;
    two.model = "X";
    two.channels.push_back({"A", -2e-6, 1e-6, 4, {0, 1, 2, 3}, {0, 0, 1.5F, 1.5F}});
    two.channels.push_back({"B", -1e-6, 1e-6, 2, {0, 1}, {-1, 2}});
    check("a dump", scope_vcd(two),
          "$version blit plot $end\n$comment X $end\n$timescale 1ns $end\n$scope module scope $end\n$var real 64 \" A $end\n$var real 64 # B $end\n$var wire 1 ! trigger $end\n$upscope $end\n$enddefinitions $end\n"
          "#0\n0!\nr0 \"\n#1000\nr-1 #\n#2000\n1!\nr1.5 \"\nr2 #\n#3000\n");

    check("the rails' log", rails_vcd_head({"3V3", "V core"}, 1700000000000000000) + rails_vcd_reading(1, 2500, 1.2, 0.5),
          "$version blit plot $end\n$comment supply rails, unix_ns=1700000000000000000 $end\n$timescale 1us $end\n$scope module 3V3 $end\n$var real 64 !! volts $end\n$var real 64 !\" amps $end\n$var real 64 !# watts $end\n$upscope $end\n"
          "$scope module V_core $end\n$var real 64 !$ volts $end\n$var real 64 !% amps $end\n$var real 64 !& watts $end\n$upscope $end\n$enddefinitions $end\n#2500\nr1.2 !$\nr0.5 !%\nr0.6 !&\n");

    if (failed) return std::printf("%d checks failed\n", failed), 1;
    std::printf("all instrument checks passed\n");
    return 0;
}

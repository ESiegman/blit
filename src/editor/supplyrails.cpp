// Supply rails: the table, a supply, the log (supplyrails.hpp).
#include "supplyrails.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "csv.hpp"
#include "strutil.hpp"

namespace blit {

const char* const kRailsExample =
    "rail,instrument,channel,volts,amps,wait ms\n"
    "# A row a step, from the top: a rail, the supply it is on (as \"Connect to an instrument\" takes one)\n"
    "# and its channel, the volts it is set to and turned on at, the most amps, and how long to wait first.\n"
    "# A rail named again is a later step of it: other volts, or \"off\". Take the # away from yours.\n"
    "# 3V3,192.168.1.50,1,3.3,0.5,\n"
    "# 1V2,192.168.1.50,2,1.2,1,10\n"
    "# 3V3,,,2.7,,500\n";

namespace {

// A field as CSV has it: in quotes where it has to be.
std::string csv_field(const std::string& s) {
    if (s.find_first_of(",\"") == std::string::npos) return s;
    std::string out = "\"";
    for (const char c : s) out += c == '"' ? "\"\"" : std::string(1, c);
    return out + "\"";
}

}  // namespace

std::string rails_example(const std::string& address) {
    constexpr std::string_view kTheirs = "192.168.1.50";
    std::string out = kRailsExample;
    const std::string with = csv_field(address);
    for (size_t at = 0; (at = out.find(kTheirs, at)) != std::string::npos; at += with.size()) out.replace(at, kTheirs.size(), with);
    return out;
}

std::string rails_with(std::string csv, const std::string& address, u64* line) {
    if (!csv.empty() && csv.back() != '\n') csv += '\n';
    std::string row;
    for (std::string_view l : str_split(csv, '\n')) {  // (the first line that says something names the columns)
        if (l.starts_with("\xEF\xBB\xBF")) l.remove_prefix(3);
        if (const std::string_view t = str_trim(l); t.empty() || t[0] == '#' || t.starts_with("\"#")) continue;
        for (const std::string& f : csv_fields(l)) {
            const std::string n = str_lower(std::string(str_trim(f)));
            row += (row.empty() ? "# " : ",") + (n == "rail" ? std::string("NAME") : n == "instrument" || n == "supply" ? csv_field(address) : n == "channel" ? "1" : n == "volts" ? "3.3" : n == "amps" ? "0.5" : "");
        }
        break;
    }
    if (row.empty()) csv += "rail,instrument,channel,volts,amps,wait ms\n", row = "# NAME," + csv_field(address) + ",1,3.3,0.5,";
    *line = static_cast<u64>(std::ranges::count(csv, '\n'));
    return csv + row + "\n";
}

const Rail* RailTable::find(std::string_view name) const {
    const auto it = std::ranges::find(rails, name, &Rail::name);
    return it == rails.end() ? nullptr : &*it;
}

bool rail_value(std::string_view text, char unit, double* out) {
    const std::string s(str_trim(text));
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    if (s.empty() || end == s.c_str() || !std::isfinite(v) || s.find_first_of("xX") != std::string::npos) return false;
    std::string_view rest = str_trim(std::string_view(end));
    double by = 1;
    if (rest.starts_with('m')) by = 1e-3, rest.remove_prefix(1);
    if (by == 1 ? !rest.empty() && (rest.size() != 1 || rest[0] != unit) : rest.size() != 1 || rest[0] != unit) return false;
    *out = v * by;
    return true;
}

bool rails_read(std::string_view csv, RailTable* out, std::string* why) {
    *out = RailTable();
    enum { kRail, kInstrument, kChannel, kVolts, kAmps, kWait, kColumns };
    int column[kColumns] = {-1, -1, -1, -1, -1, -1};
    bool head = false;
    int line = 0;
    if (csv.starts_with("\xEF\xBB\xBF")) csv.remove_prefix(3);
    for (const std::string_view l : str_split(csv, '\n')) {
        ++line;
        if (const std::string_view t = str_trim(l); t.empty() || t[0] == '#' || t.starts_with("\"#")) continue;
        std::vector<std::string> f = csv_fields(l);
        for (std::string& x : f) x = str_trim(x);
        const auto wrong = [&](const std::string& what) { return *why = "line " + std::to_string(line) + ": " + what, false; };
        if (!head) {
            for (size_t i = 0; i < f.size(); ++i) {
                const std::string n = str_lower(f[i]);
                const int k = n == "rail" ? kRail : n == "instrument" || n == "supply" ? kInstrument : n == "channel" ? kChannel : n == "volts" ? kVolts : n == "amps" ? kAmps : n == "wait ms" || n == "wait_ms" ? kWait : -1;
                if (k >= 0) column[k] = static_cast<int>(i);
                else if (!n.empty()) return wrong("no column is called \"" + f[i] + "\" (rail, instrument, channel, volts, amps, wait ms)");
            }
            if (column[kRail] < 0 || column[kInstrument] < 0 || column[kVolts] < 0) return wrong("the first line names the columns: rail, instrument, channel, volts, amps, wait ms");
            head = true;
            continue;
        }
        const auto cell = [&](int k) { return column[k] >= 0 && static_cast<size_t>(column[k]) < f.size() ? f[static_cast<size_t>(column[k])] : std::string(); };
        const std::string name = cell(kRail);
        if (std::ranges::all_of(f, &std::string::empty)) continue;
        if (name.empty()) return wrong("it names no rail");
        RailStep s;
        s.line = line;
        const std::string volts = cell(kVolts), amps = cell(kAmps), wait = cell(kWait);
        s.off = str_lower(volts) == "off";
        if (!s.off && !rail_value(volts, 'V', &s.volts)) return wrong(name + "'s volts are \"" + volts + "\" (a number, or off)");
        if (double a = 0; !amps.empty()) {
            if (!rail_value(amps, 'A', &a) || a < 0) return wrong(name + "'s amps are \"" + amps + "\"");
            s.amps = a;
        }
        if (double w = 0; !wait.empty()) {
            char* end = nullptr;
            w = std::strtod(wait.c_str(), &end);
            if (*end || !(w >= 0 && w <= 3'600'000)) return wrong("the wait is \"" + wait + "\" (milliseconds, an hour at the most)");
            s.wait_ms = static_cast<int>(std::lround(w));
        }
        const auto it = std::ranges::find(out->rails, name, &Rail::name);
        s.rail = static_cast<size_t>(it - out->rails.begin());
        const std::string address = cell(kInstrument), channel = cell(kChannel);
        if (it == out->rails.end()) {
            if (address.empty()) return wrong(name + " is on no instrument");
            if (s.off) return wrong(name + "'s first row says its volts");
            Rail r{name, address, channel.empty() ? "1" : channel, s.volts, s.amps};
            for (const Rail& o : out->rails)
                if (o.address == r.address && o.channel == r.channel) return wrong(name + " is on the channel " + o.name + " is on");
            out->rails.push_back(std::move(r));
        } else if ((!address.empty() && address != it->address) || (!channel.empty() && channel != it->channel)) {
            return wrong(name + " is on " + it->address + " channel " + it->channel + " above");
        }
        out->steps.push_back(s);
    }
    if (!head) return *why = "it is empty", false;
    if (out->rails.empty()) return *why = "it has no rails yet", false;
    return true;
}

std::vector<std::string> supply_commands(const InstrumentDesc& d, std::string_view what, const std::string& channel, double value) {
    std::vector<std::string> out;
    const auto it = d.commands.find(what);
    if (it == d.commands.end()) return out;
    const std::string v = instrument_number_text(value);
    for (const std::string& c : it->second) out.push_back(instrument_fill(c, {{"ch", channel}, {"v", v}, {"a", v}}));
    return out;
}

bool supply_answer(const InstrumentDesc& d, std::string_view what, const std::string& channel, std::string_view answer, double* out, std::string* why) {
    if (!instrument_number(answer, out)) return *why = "it answered \"" + std::string(answer) + "\", which has no number", false;
    const auto f = d.formulas.find("is_on");
    if (what != "on?" || f == d.formulas.end()) return true;
    return instrument_formula(f->second, {{"x", *out}, {"ch", std::atof(channel.c_str())}}, out, why);
}

std::unique_ptr<Supply> Supply::meet(std::unique_ptr<ScpiLink> link, const std::vector<InstrumentDesc>& all, std::string* why) {
    std::string idn;
    if (!link->send("*IDN?", &idn, why)) return nullptr;
    const InstrumentDesc* d = instrument_match(all, InstrumentDesc::kSupply, idn);
    if (!d) return *why = "blit has no description of this supply (\"" + idn + "\"): one goes in .blit/instruments", nullptr;
    std::unique_ptr<Supply> s(new Supply(std::move(link), *d, instrument_model(idn)));
    // (What went wrong before now is not this one's: forgotten.)
    (void)InstrumentTalk(*s->link_, s->desc_, nullptr).errors();
    return s;
}

bool Supply::has(const std::string& channel, std::string* why) const {
    if (std::ranges::find(desc_.channels, channel) != desc_.channels.end()) return true;
    return *why = "a " + desc_.name + " has no channel " + channel, false;
}

bool Supply::change(const std::vector<std::pair<std::string_view, InstrumentVars>>& what, const std::shared_ptr<const HwGate>& gate, std::string* why) {
    InstrumentTalk t(*link_, desc_, gate);
    for (const auto& [name, vars] : what) {
        if (t.did(name, vars, why)) continue;
        lost_ = !gate || gate->open();
        return false;
    }
    if (const std::string e = t.errors(); !e.empty()) return *why = "the supply says " + e, false;
    return true;
}

bool Supply::set(const std::string& channel, std::optional<double> volts, std::optional<double> amps, const std::shared_ptr<const HwGate>& gate, std::string* why) {
    if (!has(channel, why)) return false;
    std::vector<std::pair<std::string_view, InstrumentVars>> all;
    // (The limit first: the volts never come with more amps behind them than were asked for.)
    if (amps) all.push_back({"amps", {{"ch", channel}, {"a", instrument_number_text(*amps)}}});
    if (volts) all.push_back({"volts", {{"ch", channel}, {"v", instrument_number_text(*volts)}}});
    return change(all, gate, why);
}

bool Supply::output(const std::string& channel, bool on, const std::shared_ptr<const HwGate>& gate, std::string* why) {
    return has(channel, why) && change({{on ? "on" : "off", {{"ch", channel}}}}, gate, why);
}

bool Supply::measure(const std::string& channel, RailNow* now, std::string* why) {
    if (!has(channel, why)) return false;
    InstrumentTalk t(*link_, desc_, nullptr);
    double v = 0, a = 0;
    if (!t.number("measured volts?", {{"ch", channel}}, &v, why) || !t.number("measured amps?", {{"ch", channel}}, &a, why)) return lost_ = true, false;
    now->volts = v, now->amps = a;
    return true;
}

bool Supply::look(const std::string& channel, RailNow* now, std::string* why) {
    if (!measure(channel, now, why)) return false;
    InstrumentTalk t(*link_, desc_, nullptr);
    for (const char* what : {"volts?", "amps?", "on?"}) {
        const std::string* q = desc_.query(what);
        if (!q) continue;
        std::string got;
        double x = 0;
        if (!t.ask(instrument_fill(*q, {{"ch", channel}}), &got, why)) return lost_ = true, false;
        if (!supply_answer(desc_, what, channel, got, &x, why)) return false;
        if (what[0] == 'v') now->set_volts = x;
        else if (what[0] == 'a') now->set_amps = x;
        else now->on = x != 0;
    }
    return true;
}

namespace {
// (Three rows a rail: identifiers of two characters, from '!' on.)
std::string rail_id(size_t rail, size_t k) {
    const size_t n = rail * 3 + k;
    return {static_cast<char>('!' + n / 90), static_cast<char>('!' + n % 90)};
}
}  // namespace

std::string rails_vcd_head(const std::vector<std::string>& rails, i64 unix_ns) {
    std::string out = "$version blit plot $end\n$comment supply rails, unix_ns=" + std::to_string(unix_ns) + " $end\n$timescale 1us $end\n";
    for (size_t i = 0; i < rails.size(); ++i) {
        std::string name;
        for (const char c : rails[i]) name += static_cast<u8>(c) <= ' ' || c == '$' || c == '.' ? '_' : c;
        out += "$scope module " + name + " $end\n";
        for (size_t k = 0; k < 3; ++k) out += "$var real 64 " + rail_id(i, k) + " " + (k == 0 ? "volts" : k == 1 ? "amps" : "watts") + " $end\n";
        out += "$upscope $end\n";
    }
    return out + "$enddefinitions $end\n";
}

std::string rails_vcd_reading(size_t rail, u64 us, double volts, double amps) {
    char b[160];  // (the watts as fine as a supply measures: their product has more digits than it knows)
    std::snprintf(b, sizeof b, "#%llu\nr%.10g %s\nr%.10g %s\nr%.5g %s\n", static_cast<unsigned long long>(us), volts, rail_id(rail, 0).c_str(), amps, rail_id(rail, 1).c_str(), volts * amps,
                  rail_id(rail, 2).c_str());
    return b;
}

}  // namespace blit

// Bench instruments' commands as data: the descriptions, and what they say
// (instrument.hpp).
#include "instrument.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <thread>

#include "calc.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// (What each was written from: libsigrok's profiles of these supplies and its
// Siglent scope driver, python-ivi's and ds1054z's scope drivers, and the
// makers' programming guides. None has been tried on the instrument itself.)
constexpr const char* kKnown = R"json([
{ "name": "Keysight InfiniiVision", "kind": "scope",
  "makers": ["KEYSIGHT", "AGILENT"],
  "models": ["DSO-X*", "MSO-X*", "DSOX1*", "DSOX2*", "DSOX3*", "DSOX4*", "DSOX6*", "MSOX2*", "MSOX3*", "MSOX4*", "MSOX6*", "EDUX1*"],
  "channels": ["1", "2", "3", "4"],
  "shown": ":CHAN{ch}:DISP?", "label": ":CHAN{ch}:LAB?",
  "state": ":OPER:COND?", "running": "(x >> 3) & 1",
  "stop": ":STOP", "run": ":RUN", "single": ":SING",
  "setup": [":WAV:SOUR CHAN{ch}", ":WAV:FORM BYTE", ":WAV:UNS 1", ":WAV:POIN:MODE RAW", ":WAV:POIN MAX"],
  "values": { "points": [":WAV:PRE?", 2], "xinc": [":WAV:PRE?", 4], "xorg": [":WAV:PRE?", 5], "xref": [":WAV:PRE?", 6],
              "yinc": [":WAV:PRE?", 7], "yorg": [":WAV:PRE?", 8], "yref": [":WAV:PRE?", 9] },
  "count": "points", "read": ":WAV:DATA?",
  "to_volts": "(x - yref) * yinc + yorg", "to_seconds": "(i - xref) * xinc + xorg" },

{ "name": "Rigol DS1000Z", "kind": "scope",
  "makers": ["RIGOL"], "models": ["DS1*Z*", "MSO1*Z*"],
  "channels": ["1", "2", "3", "4"],
  "shown": ":CHAN{ch}:DISP?",
  "state": ":TRIG:STAT?", "stopped": "STOP",
  "stop": ":STOP", "run": ":RUN", "single": ":SING",
  "setup": [":WAV:SOUR CHAN{ch}", ":WAV:MODE RAW", ":WAV:FORM BYTE"],
  "values": { "points": [":WAV:PRE?", 2], "xinc": [":WAV:PRE?", 4], "xorg": [":WAV:PRE?", 5], "xref": [":WAV:PRE?", 6],
              "yinc": [":WAV:PRE?", 7], "yorg": [":WAV:PRE?", 8], "yref": [":WAV:PRE?", 9] },
  "count": "points", "chunk": 250000,
  "part": [":WAV:STAR {first}", ":WAV:STOP {last}"], "read": ":WAV:DATA?",
  "to_volts": "(x - yorg - yref) * yinc", "to_seconds": "(i - xref) * xinc + xorg" },

{ "name": "Tektronix MDO and DPO", "kind": "scope",
  "makers": ["TEKTRONIX"], "models": ["MDO3???", "MDO4*", "DPO2???*", "DPO3???*", "DPO4???*", "MSO2???*", "MSO3???*", "MSO4???*"],
  "channels": ["1", "2", "3", "4"],
  "was": { "head": "HEAD?", "after": "ACQ:STOPA?" },
  "begin": "HEAD OFF", "end": ["ACQ:STOPA {after}", "HEAD {head}"],
  "shown": "SEL:CH{ch}?", "label": "CH{ch}:LAB?",
  "state": "ACQ:STATE?", "running": "x",
  "stop": "ACQ:STATE OFF", "run": "ACQ:STATE RUN", "single": ["ACQ:STOPA SEQ", "ACQ:STATE RUN"],
  "setup": ["DAT:SOU CH{ch}", "DAT:ENC RIB", "DAT:WID 1"],
  "values": { "points": "HOR:RECO?" },
  "count": "points", "part": ["DAT:STAR {first}", "DAT:STOP {last}"],
  "scale": { "xinc": "WFMO:XIN?", "xzero": "WFMO:XZE?", "xoff": "WFMO:PT_O?", "ymult": "WFMO:YMU?", "yoff": "WFMO:YOF?", "yzero": "WFMO:YZE?" },
  "read": "CURV?", "signed": true,
  "to_volts": "(x - yoff) * ymult + yzero", "to_seconds": "(i - xoff) * xinc + xzero" },

{ "name": "Tektronix 2 to 6 Series", "kind": "scope", "like": "Tektronix MDO and DPO",
  "models": ["MSO2?", "MDO3?", "MSO4?", "MSO4?B", "MSO5?", "MSO5?B", "MSO6?", "MSO6?B", "LPD6?"],
  "channels": ["1", "2", "3", "4", "5", "6", "7", "8"],
  "shown": "DISP:GLO:CH{ch}:STATE?", "label": "CH{ch}:LAB:NAM?" },

{ "name": "Siglent SDS1000X-E and SDS2000X-E", "kind": "scope",
  "makers": ["SIGLENT"], "models": ["SDS1*X-E*", "SDS1*X-C*", "SDS2*X-E*"],
  "channels": ["1", "2", "3", "4"],
  "was": { "head": "CHDR?", "mode": "TRMD?" },
  "begin": "CHDR OFF", "end": "CHDR {head}",
  "shown": "C{ch}:TRA?",
  "state": "SAST?", "stopped": "Stop",
  "stop": "STOP", "run": "TRMD {mode}", "single": ["TRMD SINGLE", "ARM"],
  "setup": "WFSU SP,0,NP,0,FP,0",
  "values": { "vdiv": "C{ch}:VDIV?", "offset": "C{ch}:OFST?", "rate": "SARA?", "tdiv": "TDIV?", "delay": "TRDL?" },
  "read": "C{ch}:WF? DAT2", "signed": true,
  "to_volts": "x * vdiv / 25 - offset", "to_seconds": "i / rate + delay - tdiv * 14 / 2" },

{ "name": "SCPI supply", "kind": "supply",
  "channels": ["1"],
  "volts": "VOLT {v}", "amps": "CURR {a}", "on": "OUTP ON", "off": "OUTP OFF",
  "volts?": "VOLT?", "amps?": "CURR?", "on?": "OUTP?", "measured volts?": "MEAS:VOLT?", "measured amps?": "MEAS:CURR?",
  "error?": "SYST:ERR?" },

{ "name": "Keysight E36300", "kind": "supply", "like": "SCPI supply",
  "makers": ["KEYSIGHT"], "models": ["E3631?A"],
  "channels": ["1", "2", "3"],
  "volts": "VOLT {v},(@{ch})", "amps": "CURR {a},(@{ch})", "on": "OUTP ON,(@{ch})", "off": "OUTP OFF,(@{ch})",
  "volts?": "VOLT? (@{ch})", "amps?": "CURR? (@{ch})", "on?": "OUTP? (@{ch})",
  "measured volts?": "MEAS:VOLT? (@{ch})", "measured amps?": "MEAS:CURR? (@{ch})" },

{ "name": "Rigol DP800", "kind": "supply", "like": "SCPI supply",
  "makers": ["RIGOL"], "models": ["DP8*"],
  "channels": ["1", "2", "3"],
  "volts": ":SOUR{ch}:VOLT {v}", "amps": ":SOUR{ch}:CURR {a}", "on": ":OUTP CH{ch},ON", "off": ":OUTP CH{ch},OFF",
  "volts?": ":SOUR{ch}:VOLT?", "amps?": ":SOUR{ch}:CURR?", "on?": ":OUTP? CH{ch}",
  "measured volts?": ":MEAS:VOLT? CH{ch}", "measured amps?": ":MEAS:CURR? CH{ch}", "error?": ":SYST:ERR?" },

{ "name": "Siglent SPD3303X", "kind": "supply", "like": "SCPI supply",
  "makers": ["SIGLENT"], "models": ["SPD33*"],
  "channels": ["1", "2"], "pause_ms": 50,
  "volts": "CH{ch}:VOLT {v}", "amps": "CH{ch}:CURR {a}", "on": "OUTP CH{ch},ON", "off": "OUTP CH{ch},OFF",
  "volts?": "CH{ch}:VOLT?", "amps?": "CH{ch}:CURR?", "on?": "SYST:STAT?", "is_on": "(x >> (ch + 3)) & 1",
  "measured volts?": "MEAS:VOLT? CH{ch}", "measured amps?": "MEAS:CURR? CH{ch}" }
])json";

bool texts(json::Value v, std::vector<std::string>* out) {
    out->clear();
    if (v.is_string()) return out->emplace_back(v.str()), true;
    if (!v.is_array()) return false;
    for (const json::Value e : v) {
        if (!e.is_string()) return false;
        out->emplace_back(e.str());
    }
    return true;
}

bool queries(json::Value v, std::map<std::string, InstrumentDesc::Query, std::less<>>* out) {
    if (!v.is_object()) return false;
    for (const json::Value m : v) {
        InstrumentDesc::Query q;
        if (m.is_string()) q.ask = m.str();
        else if (m.is_array() && m.size() == 2 && m.at(0).is_string() && m.at(1).is_number()) q.ask = m.at(0).str(), q.field = static_cast<int>(m.at(1).integer());
        else return false;
        (*out)[std::string(m.key())] = std::move(q);
    }
    return true;
}

constexpr std::string_view kCommands[] = {"begin", "end",    "shown", "label", "state", "stop",   "run",   "single", "setup",           "part",           "read",
                                          "volts", "amps",   "on",    "off",   "volts?", "amps?", "on?",   "error?", "measured volts?", "measured amps?"};
constexpr std::string_view kFormulas[] = {"running", "count", "to_volts", "to_seconds", "is_on"};
constexpr std::string_view kScopeNeeds[] = {"shown", "state", "stop", "run", "single", "read"};
constexpr std::string_view kSupplyNeeds[] = {"volts", "amps", "on", "off", "measured volts?", "measured amps?"};

// `like` a model: * any letters, ? one.
bool model_is(std::string_view pattern, std::string_view model) {
    if (pattern.empty()) return model.empty();
    if (pattern[0] == '*') {
        for (size_t i = 0; i <= model.size(); ++i)
            if (model_is(pattern.substr(1), model.substr(i))) return true;
        return false;
    }
    return !model.empty() && (pattern[0] == '?' || pattern[0] == model[0]) && model_is(pattern.substr(1), model.substr(1));
}

bool one(json::Value v, const std::string& file, const std::vector<InstrumentDesc>& all, InstrumentDesc* d, std::string* why) {
    if (!v.is_object() || !v["name"].is_string()) return *why = "an instrument is an object with a \"name\"", false;
    const std::string name(v["name"].str());
    const auto wrong = [&](const std::string& what) { return *why = name + ": " + what, false; };
    if (v["like"].exists()) {
        const auto it = std::find_if(all.rbegin(), all.rend(), [&](const InstrumentDesc& a) { return a.name == v["like"].str(); });
        if (it == all.rend()) return wrong("no instrument is called \"" + std::string(v["like"].str()) + "\" for it to be like");
        *d = *it;
        d->models.clear();
    } else if (!v["kind"].exists()) {
        return wrong("its \"kind\" is \"scope\" or \"supply\"");
    }
    d->name = name, d->file = file;
    for (const json::Value m : v) {
        const std::string_view k = m.key();
        bool ok = true;
        if (k == "name" || k == "like") continue;
        if (k == "kind") ok = m.str() == "scope" || m.str() == "supply", d->kind = m.str() == "scope" ? InstrumentDesc::kScope : InstrumentDesc::kSupply;
        else if (k == "makers") ok = texts(m, &d->makers);
        else if (k == "models") ok = texts(m, &d->models);
        else if (k == "channels") ok = texts(m, &d->channels);
        else if (k == "pause_ms") ok = m.is_number(), d->pause_ms = std::clamp(static_cast<int>(m.integer()), 0, 10'000);
        else if (k == "chunk") ok = m.is_number() && m.integer() >= 0, d->chunk = static_cast<u64>(m.integer());
        else if (k == "bytes") ok = m.integer() == 1 || m.integer() == 2, d->bytes = static_cast<int>(m.integer());
        else if (k == "signed") d->is_signed = m.boolean();
        else if (k == "big_endian") d->big_endian = m.boolean();
        else if (k == "stopped") ok = m.is_string(), d->stopped = m.str(), d->formulas.erase("running");
        else if (k == "values" || k == "scale") ok = queries(m, k == "values" ? &d->values : &d->scale);
        else if (k == "was") {
            ok = m.is_object();
            for (const json::Value w : m) d->was[std::string(w.key())] = w.str();
        } else if (std::ranges::find(kFormulas, k) != std::end(kFormulas)) ok = m.is_string(), d->formulas[std::string(k)] = m.str();
        else if (std::ranges::find(kCommands, k) != std::end(kCommands)) ok = texts(m, &d->commands[std::string(k)]) && !d->commands[std::string(k)].empty();
        else return wrong("\"" + std::string(k) + "\" is nothing blit knows of an instrument");
        if (!ok) return wrong("its \"" + std::string(k) + "\" is not what it should be");
    }
    const auto needs = [&](auto& list) {
        for (const std::string_view k : list)
            if (!d->has(k)) return wrong("it does not say its \"" + std::string(k) + "\"");
        return true;
    };
    if (d->channels.empty()) return wrong("it does not say its \"channels\"");
    if (d->kind == InstrumentDesc::kSupply) return needs(kSupplyNeeds);
    if (!needs(kScopeNeeds)) return false;
    if (d->stopped.empty() && !d->formulas.contains("running")) return wrong("its \"running\" (a formula of x, its state) or \"stopped\" (a word) is missing");
    for (const char* k : {"to_volts", "to_seconds"})
        if (!d->formulas.contains(k)) return wrong(std::string("it does not say its \"") + k + "\"");
    if (d->chunk && (!d->formulas.contains("count") || !d->has("part"))) return wrong("read in chunks, it needs a \"count\" and the commands of a \"part\"");
    return true;
}

}  // namespace

const std::string* InstrumentDesc::query(std::string_view what) const {
    const auto it = commands.find(what);
    return it == commands.end() || it->second.empty() ? nullptr : &it->second.front();
}

bool instrument_read(std::string text, const std::string& file, std::vector<InstrumentDesc>* all, std::string* why) {
    json::Doc doc;
    if (!doc.parse(std::move(text))) return *why = "not JSON at " + doc.error_where(), false;
    std::vector<InstrumentDesc> out = *all;
    const auto add = [&](json::Value v) {
        InstrumentDesc d;
        if (!one(v, file, out, &d, why)) return false;
        out.push_back(std::move(d));
        return true;
    };
    if (doc.root().is_array()) {
        for (const json::Value v : doc.root())
            if (!add(v)) return false;
    } else if (!add(doc.root())) {
        return false;
    }
    *all = std::move(out);
    return true;
}

const std::vector<InstrumentDesc>& instruments_known() {
    static const std::vector<InstrumentDesc> all = [] {
        std::vector<InstrumentDesc> v;
        std::string why;
        if (!instrument_read(kKnown, {}, &v, &why)) std::fprintf(stderr, "blit: its own instruments: %s\n", why.c_str());  // (the tests see to it that this never happens)
        return v;
    }();
    return all;
}

std::vector<InstrumentDesc> instruments_of(const std::string& root, std::string* why) {
    std::vector<InstrumentDesc> all = instruments_known();
    if (root.empty()) return all;
    std::vector<std::string> files = files_under(root + "/.blit/instruments", {".json"}, 1, 100);
    std::ranges::sort(files);
    for (const std::string& f : files) {
        std::string text, no;
        if (!fs_read(f, &text)) no = "it cannot be read";
        else if (instrument_read(std::move(text), f, &all, &no)) continue;
        if (!why->empty()) *why += "; ";
        *why += ".blit/instruments/" + std::string(path_base(f)) + ": " + no;
    }
    return all;
}

std::string instrument_model(std::string_view idn) {
    const std::vector<std::string_view> f = str_split(idn, ',');
    return std::string(str_trim(f.size() > 1 ? f[1] : idn));
}

const InstrumentDesc* instrument_match(const std::vector<InstrumentDesc>& all, InstrumentDesc::Kind kind, std::string_view idn) {
    const std::string low = str_lower(idn), model = str_lower(instrument_model(idn));
    for (auto d = all.rbegin(); d != all.rend(); ++d) {
        if (d->kind != kind || d->models.empty()) continue;
        if (!d->makers.empty() && std::ranges::none_of(d->makers, [&](const std::string& m) { return low.find(str_lower(m)) != std::string::npos; })) continue;
        if (std::ranges::any_of(d->models, [&](const std::string& m) { return model_is(str_lower(m), model); })) return &*d;
    }
    return nullptr;
}

std::string instrument_fill(std::string_view command, const InstrumentVars& vars) {
    std::string out;
    for (size_t i = 0; i < command.size(); ++i) {
        if (command[i] == '{') {
            const size_t end = command.find('}', i);
            const auto it = end == std::string_view::npos ? vars.end() : std::ranges::find(vars, command.substr(i + 1, end - i - 1), &InstrumentVars::value_type::first);
            if (it != vars.end()) {
                out += it->second;
                i = end;
                continue;
            }
        }
        out += command[i];
    }
    return out;
}

std::string instrument_number_text(double v) {
    char b[64];
    std::snprintf(b, sizeof b, "%.6f", v);
    std::string s = b;
    s.erase(s.find_last_not_of('0') + 1);
    if (s.back() == '.') s.pop_back();
    return s == "-0" ? "0" : s;
}

bool instrument_number(std::string_view answer, double* out) {
    const std::string s(str_trim(answer));
    if (const std::string low = str_lower(s); low == "on" || low == "off") return *out = low == "on", true;
    if (s.starts_with("0x") || s.starts_with("0X")) {
        char* end = nullptr;
        const u64 v = std::strtoull(s.c_str() + 2, &end, 16);
        return *out = static_cast<double>(v), end != s.c_str() + 2 && !*end;
    }
    if (!scpi_number(s, out)) return false;
    // (What stands right after the number: 500.0kSa/s, 5mV. A letter alone is a unit.)
    const size_t from = s.find_first_of("0123456789");
    size_t at = from;
    while (at < s.size() && (s[at] >= '0' && s[at] <= '9')) ++at;
    if (at < s.size() && s[at] == '.')
        for (++at; at < s.size() && s[at] >= '0' && s[at] <= '9';) ++at;
    if (at + 1 < s.size() && (s[at] == 'e' || s[at] == 'E') && ((s[at + 1] >= '0' && s[at + 1] <= '9') || ((s[at + 1] == '+' || s[at + 1] == '-') && at + 2 < s.size())))
        for (at += 2; at < s.size() && s[at] >= '0' && s[at] <= '9';) ++at;
    while (at < s.size() && s[at] == ' ') ++at;
    if (at + 1 >= s.size() || !std::isalpha(static_cast<unsigned char>(s[at + 1]))) return true;
    switch (s[at]) {
        case 'G': *out *= 1e9; break;
        case 'M': *out *= 1e6; break;
        case 'k': case 'K': *out *= 1e3; break;
        case 'm': *out *= 1e-3; break;
        case 'u': *out *= 1e-6; break;
        case 'n': *out *= 1e-9; break;
        case 'p': *out *= 1e-12; break;
        default: break;
    }
    return true;
}

bool instrument_formula(std::string_view formula, const std::vector<std::pair<std::string_view, double>>& names, double* out, std::string* why) {
    CalcScope scope;
    scope.exact_divide = true;
    for (const auto& [name, v] : names) {
        CalcValue c;
        if (std::nearbyint(v) == v && std::fabs(v) < 1e15) c.i = static_cast<i64>(v);  // (for >> and &)
        else c.is_float = true, c.f = v;
        scope.names.emplace_back(name, c);
    }
    CalcValue got;
    if (!calc_eval(formula, &got, why, &scope)) return *why = "\"" + std::string(formula) + "\": " + *why, false;
    *out = got.is_float ? got.f : static_cast<double>(got.i);
    return true;
}

bool InstrumentTalk::may(std::string* why) {
    if (stop_ && stop_->load()) return *why = "stopped", false;
    if (gate_ && !gate_->open()) return *why = "hardware is not armed for scripts", false;
    if (desc_.pause_ms) {
        if (const u64 now = now_ns(); now < next_ns_) std::this_thread::sleep_for(std::chrono::nanoseconds(next_ns_ - now));
        next_ns_ = now_ns() + static_cast<u64>(desc_.pause_ms) * 1'000'000;
    }
    return true;
}

bool InstrumentTalk::say(const std::string& command, std::string* why) { return may(why) && link_.send(command, nullptr, why); }
bool InstrumentTalk::ask(const std::string& command, std::string* answer, std::string* why) { return may(why) && link_.send(command, answer, why); }
bool InstrumentTalk::block(const std::string& command, std::string* bytes, std::string* why) { return may(why) && link_.read_block(command, bytes, why); }

bool InstrumentTalk::did(std::string_view what, const InstrumentVars& vars, std::string* why) {
    const auto it = desc_.commands.find(what);
    if (it == desc_.commands.end()) return true;
    for (const std::string& c : it->second)
        if (!say(instrument_fill(c, vars), why)) return false;
    return true;
}

bool InstrumentTalk::number(std::string_view what, const InstrumentVars& vars, double* out, std::string* why) {
    const std::string* q = desc_.query(what);
    if (!q) return *why = desc_.name + " has no \"" + std::string(what) + "\"", false;
    const std::string cmd = instrument_fill(*q, vars);
    std::string got;
    if (!ask(cmd, &got, why)) return false;
    if (!instrument_number(got, out)) return *why = "it answered " + cmd + " with \"" + got + "\", which has no number", false;
    return true;
}

std::string InstrumentTalk::errors() {
    std::string all, got, why;
    const std::string* q = desc_.query("error?");
    for (int i = 0; q && i < 20 && ask(*q, &got, &why); ++i) {
        double code = 0;
        if (!instrument_number(got, &code) || code == 0) break;
        all += (all.empty() ? "" : "; ") + got;
    }
    return all;
}

}  // namespace blit

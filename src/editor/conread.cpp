// Constraint files read into what constraints.hpp keeps: a reader for each
// language they are written in, by the file's ending.
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>

#include "constraints.hpp"
#include "tclread.hpp"

namespace blit {

namespace {

using What = ConTarget::What;
using Kind = Constraint::Kind;

std::string lower(std::string_view s) {
    std::string o(s);
    for (char& c : o) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return o;
}

bool number(const std::string& s, double* v) {
    if (s.empty()) return false;
    char* end = nullptr;
    *v = std::strtod(s.c_str(), &end);
    return end == s.c_str() + s.size();
}

// ---------------------------------------------------------------- SDC

// What a word of a command names: [get_ports {a b}], [all_inputs], a list, a bare name (`bare`).
void objects(std::string_view word, What bare, std::vector<ConTarget>* out, bool* known, int depth = 0) {
    const size_t first = word.find_first_not_of(" \t\n");
    if (first == std::string_view::npos || depth > 12) return;
    word = word.substr(first, word.find_last_not_of(" \t\n") + 1 - first);
    if (!word.starts_with('[')) {
        for (const std::string& w : tcl_words(word)) {
            if (w.starts_with('[')) objects(w, bare, out, known, depth + 1);
            else if (w.starts_with('$')) *known = false;
            else out->push_back({bare, tcl_unescaped(w), false});
        }
        return;
    }
    if (!word.ends_with(']')) {
        *known = false;
        return;
    }
    const std::vector<std::string> w = tcl_words(word.substr(1, word.size() - 2));
    if (w.empty()) return;
    static const std::map<std::string, What, std::less<>> kGet = {{"get_ports", What::kPort},      {"get_port", What::kPort}, {"get_clocks", What::kClock}, {"get_clock", What::kClock}, {"get_generated_clocks", What::kClock},
                                                                  {"get_nets", What::kNet},        {"get_pins", What::kPin},  {"get_cells", What::kCell},   {"get_registers", What::kCell}, {"get_keepers", What::kCell}};
    static const std::map<std::string, What, std::less<>> kAll = {{"all_inputs", What::kInputs}, {"all_outputs", What::kOutputs}, {"all_clocks", What::kClocks}, {"all_registers", What::kEverything}};
    if (const auto all = kAll.find(w[0]); all != kAll.end()) {
        if (w.size() > 1) *known = false;  // (those of a clock, with no clocks among them)
        out->push_back({all->second, {}, false});
        return;
    }
    if (w[0] == "list" || w[0] == "concat" || w[0] == "add_to_collection") {
        for (size_t k = 1; k < w.size(); ++k) objects(w[k], bare, out, known, depth + 1);
        return;
    }
    if (w[0] == "remove_from_collection" && w.size() >= 3) {
        objects(w[1], bare, out, known, depth + 1);
        const size_t from = out->size();
        objects(w[2], bare, out, known, depth + 1);
        for (size_t k = from; k < out->size(); ++k) (*out)[k].left_out = true;
        return;
    }
    const auto get = kGet.find(w[0]);
    if (get == kGet.end()) {
        *known = false;
        return;
    }
    for (size_t k = 1; k < w.size(); ++k) {
        if (w[k] == "-of_objects" || w[k] == "-of") {
            // (The clocks of a port or a pin are those it is given: the same as naming it.)
            if (get->second != What::kClock) *known = false;
            if (++k < w.size() && get->second == What::kClock) objects(w[k], What::kPin, out, known, depth + 1);
        } else if (w[k] == "-filter" || w[k] == "-regexp" || w[k] == "-hsc") {
            *known = false;
            if (w[k] != "-regexp") ++k;
        } else if (!w[k].starts_with('-') || w[k].size() < 2) {
            objects(w[k], get->second, out, known, depth + 1);
        }
    }
}

struct SdcCommand {
    std::string_view name;
    Kind kind;
    What bare;     // what a name with no get_ is
    bool value;    // its first word is a number (a delay, the cycles)
};
constexpr SdcCommand kSdc[] = {
    {"create_clock", Kind::kClock, What::kPort, false},
    {"create_generated_clock", Kind::kMadeClock, What::kPin, false},
    {"derive_pll_clocks", Kind::kMadeClock, What::kPin, false},
    {"set_input_delay", Kind::kInput, What::kPort, true},
    {"set_output_delay", Kind::kOutput, What::kPort, true},
    {"set_false_path", Kind::kFalse, What::kPort, false},
    {"set_max_delay", Kind::kMax, What::kPort, true},
    {"set_min_delay", Kind::kMax, What::kPort, true},
    {"set_multicycle_path", Kind::kMulticycle, What::kPort, true},
    {"set_clock_groups", Kind::kApart, What::kClock, false},
    {"set_clock_uncertainty", Kind::kOther, What::kClock, true},
    {"set_clock_latency", Kind::kOther, What::kClock, true},
    {"set_input_jitter", Kind::kOther, What::kClock, false},
    {"set_system_jitter", Kind::kOther, What::kClock, true},
    {"set_propagated_clock", Kind::kOther, What::kClock, false},
    {"set_case_analysis", Kind::kOther, What::kPort, true},
    {"set_disable_timing", Kind::kOther, What::kPin, false},
    {"set_input_transition", Kind::kOther, What::kPort, true},
    {"set_load", Kind::kOther, What::kPort, true},
    {"set_max_skew", Kind::kOther, What::kPort, true},
    {"set_bus_skew", Kind::kOther, What::kPort, true},
};

void read_sdc(const std::string& path, std::string_view text, std::vector<Constraint>* out) {
    for (const TclRan& r : tcl_run(text)) {
        const auto is = std::ranges::find(kSdc, std::string_view(r.words[0]), &SdcCommand::name);
        if (is == std::end(kSdc)) continue;
        Constraint c;
        c.kind = is->kind, c.file = path, c.line = r.line, c.command = r.words[0], c.known = r.known && !r.maybe;
        bool wants_value = is->value;
        const std::vector<std::string>& w = r.words;
        for (size_t k = 1; k < w.size(); ++k) {
            const std::string& o = w[k];
            const bool more = k + 1 < w.size();
            double v = 0;
            if (o.size() < 2 || o[0] != '-' || number(o, &v)) {
                if (wants_value && number(o, &v)) c.value = o, wants_value = false;
                else objects(o, is->bare, &c.on, &c.known);
                continue;
            }
            if (!more) continue;
            if (o == "-name") c.name = tcl_unescaped(w[++k]);
            else if (o == "-period") c.known &= number(w[++k], &c.period);
            else if (o == "-source" || o == "-master_clock") objects(w[++k], o == "-source" ? What::kPin : What::kClock, &c.source, &c.known);
            else if (o == "-clock") objects(w[++k], What::kClock, &c.clock, &c.known);
            else if (o == "-group") c.groups.emplace_back(), objects(w[++k], What::kClock, &c.groups.back(), &c.known);
            else if (o == "-from" || o == "-rise_from" || o == "-fall_from") objects(w[++k], What::kEverything, &c.from, &c.known);
            else if (o == "-to" || o == "-rise_to" || o == "-fall_to") objects(w[++k], What::kEverything, &c.to, &c.known);
            else if (o == "-divide_by" || o == "-multiply_by") {
                if (number(w[k + 1], &v) && v > 0) c.ratio = (c.ratio > 0 ? c.ratio : 1) * (o == "-divide_by" ? v : 1 / v);
                c.value += (c.value.empty() ? "" : " ") + std::string(o == "-divide_by" ? "/" : "\xC3\x97") + w[++k];
            } else if (o == "-waveform" || o == "-edges" || o == "-edge_shift" || o == "-duty_cycle" || o == "-phase" || o == "-offset" || o == "-comment" || o == "-reference_pin" || o == "-through" ||
                     o == "-rise_through" || o == "-fall_through")
                ++k;
        }
        if (c.kind == Kind::kClock && c.name.empty() && !c.on.empty()) c.name = c.on[0].name;
        if (c.kind == Kind::kMadeClock && c.name.empty() && !c.on.empty()) c.name = c.on[0].name;
        out->push_back(std::move(c));
    }
}

// ---------------------------------------------------------------- LPF

void read_lpf(const std::string& path, std::string_view text, std::vector<Constraint>* out) {
    std::map<std::string, std::vector<std::string>> groups;  // DEFINE PORT GROUP "name" "a" "b*"
    for (const TclCmd& s : pins_statements(text, true)) {
        const std::vector<std::string>& w = s.words;
        std::vector<std::string> l;
        for (const std::string& x : w) l.push_back(lower(x));
        auto at = [&](size_t k, std::string_view is) { return k < l.size() && l[k] == is; };
        if (at(0, "define") && at(1, "port") && at(2, "group") && w.size() > 3) {
            groups[w[3]].assign(w.begin() + 4, w.end());
            continue;
        }
        Constraint c;
        c.file = path, c.line = s.line, c.command = w[0];
        // An object from word k on: the index after it (k: there is none).
        auto object = [&](size_t k, std::vector<ConTarget>* to) -> size_t {
            if (at(k, "allports") || at(k, "all_ports")) return to->push_back({c.kind == Kind::kOutput ? What::kOutputs : What::kInputs, {}, false}), k + 1;
            if (k + 1 >= w.size()) return k;
            if (at(k, "group")) {
                const auto g = groups.find(w[k + 1]);
                if (g == groups.end()) c.known = false;
                else
                    for (const std::string& p : g->second) to->push_back({What::kPort, p, false});
                return k + 2;
            }
            static const std::map<std::string, What, std::less<>> kNames = {{"port", What::kPort},    {"clkport", What::kPort}, {"net", What::kNet}, {"clknet", What::kNet},
                                                                            {"cell", What::kCell},    {"comp", What::kCell},    {"pin", What::kPin}, {"bus", What::kNet}};
            const auto n = kNames.find(l[k]);
            if (n == kNames.end()) return k;
            to->push_back({n->second, w[k + 1], false});
            return k + 2;
        };
        if (at(0, "frequency") || at(0, "period")) {
            c.kind = Kind::kClock;
            size_t k = object(1, &c.on);
            double v = 0;
            if (c.on.empty()) c.on.push_back({What::kClocks, {}, false});
            if (k < w.size()) {
                std::string n = w[k], unit = k + 1 < l.size() ? l[k + 1] : std::string();
                if (const size_t e = n.find_first_not_of("0123456789."); e != std::string::npos) unit = lower(n.substr(e)), n.resize(e);  // (100MHz)
                if (number(n, &v) && v > 0) {
                    if (at(0, "frequency")) c.period = unit == "khz" ? 1e6 / v : unit == "ghz" ? 1 / v : 1000 / v;
                    else c.period = unit == "ps" ? v / 1000 : unit == "us" ? v * 1000 : v;
                }
            }
            c.name = c.on[0].name;
        } else if (at(0, "input_setup") || at(0, "clock_to_out")) {
            c.kind = at(0, "input_setup") ? Kind::kInput : Kind::kOutput;
            size_t k = object(1, &c.on);
            if (k < w.size()) c.value = w[k];
            for (; k < w.size(); ++k)
                if (at(k, "clkport") || at(k, "clknet")) k = std::max(object(k, &c.clock), k + 1) - 1;
        } else if (at(0, "maxdelay") || at(0, "mindelay") || at(0, "multicycle") || at(0, "block")) {
            c.kind = at(0, "multicycle") ? Kind::kMulticycle : at(0, "block") ? Kind::kFalse : Kind::kMax;
            if (at(1, "asyncpaths")) c.from.push_back({What::kInputs, {}, false});  // (from an input to a register, where nothing else times it)
            else if (at(1, "resetpaths") || at(1, "rd_during_wr_paths") || at(1, "interclockdomain")) c.kind = Kind::kOther;
            for (size_t k = 1; k < w.size();) {
                std::vector<ConTarget>* to = at(k, "from") ? &c.from : at(k, "to") ? &c.to : nullptr;
                const size_t next = object(to ? k + 1 : k, to ? to : &c.on);
                if (next > k + (to ? 1 : 0)) {
                    k = next;
                    continue;
                }
                double v = 0;
                if (c.value.empty() && number(w[k], &v)) c.value = w[k];
                ++k;
            }
        } else {
            continue;
        }
        out->push_back(std::move(c));
    }
}

// ---------------------------------------------------------------- PCF (nextpnr's)

void read_pcf(const std::string& path, std::string_view text, std::vector<Constraint>* out) {
    for (const TclCmd& s : pins_statements(text, false)) {
        double mhz = 0;
        if (s.words[0] != "set_frequency" || s.words.size() < 3 || !number(s.words[2], &mhz) || mhz <= 0) continue;
        Constraint c;
        c.kind = Kind::kClock, c.file = path, c.line = s.line, c.command = s.words[0], c.name = s.words[1], c.period = 1000 / mhz;
        c.on.push_back({What::kNet, s.words[1], false});
        out->push_back(std::move(c));
    }
}

struct Format {
    std::string_view ending;
    void (*read)(const std::string& path, std::string_view text, std::vector<Constraint>* out);  // (null: it says pins alone)
};
constexpr Format kFormats[] = {
    {".xdc", read_sdc}, {".sdc", read_sdc}, {".pdc", read_sdc}, {".fdc", read_sdc}, {".ldc", read_sdc}, {".lpf", read_lpf}, {".pcf", read_pcf}, {".cst", nullptr}, {".qsf", nullptr},
};

const Format* format_of(std::string_view path) {
    const std::string name = lower(path.substr(path.rfind('/') + 1));
    const auto it = std::ranges::find_if(kFormats, [&](const Format& f) { return name.ends_with(f.ending); });
    return it == std::end(kFormats) ? nullptr : it;
}

}  // namespace

bool constraint_file(std::string_view path) { return format_of(path) != nullptr; }

void constraints_read(const std::string& path, std::string_view text, Constraints* into) {
    const Format* f = format_of(path);
    if (!f) return;
    if (f->read) f->read(path, text, &into->list);
    for (PinSetting& s : pins_read(path, text)) into->pins.push_back(std::move(s));
}

}  // namespace blit

// Trigger sequences (trigseq.hpp): read from their text and written back,
// what is wrong with one said, run over samples; written out for Vivado's
// ILA and for LiteScope (trigwrite.hpp), and what each cannot take said;
// both forms on a real ILA capture and on a dump of LiteScope's own
// gateware (tests/trigger/make), and on a simulation sampled at its clock.
// Vivado's program is run here by an interpreter of its own, from its text.
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>

#include "trigsamples.hpp"
#include "trigwrite.hpp"
#include "wave.hpp"

using namespace blit;

static int failed = 0;
static std::string here;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string slurp(const std::string& path) {
    std::ifstream f(path);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

static TrigSequence seq(const std::string& text) {
    TrigSequence s;
    std::string why;
    if (!trig_read(text, &s, &why)) check("a sequence reads", why, "");
    return s;
}

static std::string wrong(const std::string& text) {
    TrigSequence s;
    std::string why;
    if (!trig_read(text, &s, &why)) return why;
    std::string out;
    for (const std::string& f : trig_faults(s)) out += (out.empty() ? "" : "; ") + f;
    return out;
}

// Samples written as each signal's values, a letter or a number a sample.
static TrigSamples samples(const std::vector<std::pair<TrigSignal, std::vector<std::string>>>& of) {
    TrigSamples s;
    for (const auto& [is, values] : of) {
        TrigSamples::Signal g{is, {}};
        for (size_t i = 0; i < values.size(); ++i)
            if (!i || values[i] != values[i - 1]) g.changes.emplace_back(i, values[i]);
        s.count = std::max<u64>(s.count, values.size());
        s.signals.push_back(std::move(g));
    }
    return s;
}
static std::vector<std::string> bits(const std::string& s) {
    std::vector<std::string> out;
    for (const char c : s) out.emplace_back(1, c);
    return out;
}

static std::string ran(const TrigRun& r, const TrigSequence& s) {
    std::string out = r.fired ? "fires at " + std::to_string(r.at) : "never";
    if (r.again) out += " (+" + std::to_string(r.again) + ")";
    out += ":";
    for (const TrigStep& t : r.steps) out += " " + s.states[t.state].name + "@" + std::to_string(t.sample);
    for (const auto& [n, v] : r.counters) out += " $" + n + "=" + std::to_string(v);
    return out;
}
static std::string run(const std::string& text, const TrigSamples& on) {
    const TrigSequence s = seq(text);
    TrigRun r;
    std::string why;
    return trig_run(s, on, &r, &why) ? ran(r, s) : why;
}

static std::string written(const char* key, const std::string& text, const std::vector<TrigSignal>& probes, TrigForm* f = nullptr, bool own = false) {
    TrigForm mine;
    std::string why;
    if (!f) f = &mine;
    return trig_analyser(key)->write(seq(text), "t", probes, own, f, &why) ? "" : why;
}

// ---------------------------------------------------------------- Vivado's program, run from its text

struct Tsm {
    struct Row {
        std::string cond;  // ("": always)
        std::vector<std::string> does;
    };
    std::map<std::string, std::vector<Row>> states;
    std::string first;

    explicit Tsm(const std::string& text) {
        std::istringstream in(text);
        std::string line, now;
        while (std::getline(in, line)) {
            line.erase(0, std::min(line.find_first_not_of(' '), line.size()));
            if (line.empty() || line[0] == '#' || line == "endif") continue;
            if (line.starts_with("state ")) {
                now = line.substr(6, line.size() - 7);
                if (first.empty()) first = now;
                states[now];
            } else if (line.starts_with("if (") || line.starts_with("elseif (")) {
                const size_t open = line.find('(');
                states[now].push_back({line.substr(open + 1, line.rfind(')') - open - 1), {}});
            } else if (line == "else") {
                states[now].push_back({});
            } else {
                if (states[now].empty()) states[now].push_back({});
                states[now].back().does.push_back(line.substr(0, line.size() - 1));
            }
        }
    }

    static std::string word(const std::string& s, size_t* at) {
        while (*at < s.size() && s[*at] == ' ') ++*at;
        const size_t from = *at;
        while (*at < s.size() && s[*at] != ' ' && s[*at] != '(' && s[*at] != ')') ++*at;
        return s.substr(from, *at - from);
    }
    // (All && or all || at a level, as it is written.)
    static bool holds(const std::string& s, size_t* at, const std::map<std::string, std::pair<std::string, std::string>>& now, const std::map<std::string, u64>& counters) {
        bool v = false, have = false, ands = false;
        while (*at < s.size() && s[*at] != ')') {
            if (s[*at] == ' ') {
                ++*at;
                continue;
            }
            if (s.compare(*at, 2, "&&") == 0 || s.compare(*at, 2, "||") == 0) {
                ands = s[*at] == '&', *at += 2;
                continue;
            }
            bool one = false;
            if (s[*at] == '(') {
                ++*at;
                one = holds(s, at, now, counters);
                ++*at;
            } else {
                const std::string name = word(s, at), op = word(s, at), value = word(s, at);
                if (name[0] == '$') {
                    const u64 n = std::stoull(value.substr(2));
                    const auto it = counters.find(name);
                    one = ((it == counters.end() ? 0 : it->second) == n) == (op == "==");
                } else {
                    IlaCompare c = ila_compare_parse((op == "==" ? "eq" : op == "!=" ? "neq" : op == "<" ? "lt" : op == "<=" ? "lteq" : op == ">" ? "gt" : "gteq") + value, 1);
                    one = trig_holds(c, now.at(name).first, now.at(name).second);
                }
            }
            v = !have ? one : ands ? v && one : v || one;
            have = true;
        }
        return v;
    }

    std::string run(const TrigSamples& on) const {
        std::string state = first;
        std::map<std::string, u64> counters;
        std::map<std::string, std::pair<std::string, std::string>> now;
        for (u64 i = 0; i < on.count; ++i) {
            for (const auto& g : on.signals) {
                auto& [is, before] = now[g.is.name];
                before = is;
                for (const auto& [at, b] : g.changes)
                    if (at == i) is = b;
            }
            for (const Row& r : states.at(state)) {
                size_t at = 0;
                if (!r.cond.empty() && !holds(r.cond, &at, now, counters)) continue;
                for (const std::string& a : r.does) {
                    if (a == "trigger") return "fires at " + std::to_string(i);
                    if (a.starts_with("goto ")) state = a.substr(5);
                    else if (a.starts_with("reset_counter ")) counters[a.substr(14)] = 0;
                    else if (a.starts_with("increment_counter ")) ++counters[a.substr(18)];
                    else return "what is " + a;
                }
                break;
            }
        }
        return "never";
    }
};

// ----------------------------------------------------------------

static void test_text() {
    const std::string text =
        "# A request, and\n# no answer\nclock tb.clk\nstate idle\n  if u.req rising && addr == 0x4x then reset $n, goto busy\nstate busy\n  if ack == 1 && $n == 3 then trigger\n  if (ack == 1 || nak == 1) then count $n\n  else goto idle\n";
    check("read, and written back as it was", trig_text(seq(text)), text);
    const std::string notes = "# What it is for\nclock c\n\n# where it waits\nstate a\n  # the end\n  if x == 1 then trigger\n# more\nstate b\n  else stay\n  # last\n";
    check("its comments stay where they are", trig_text(seq(notes)), notes);
    check("its probes", [&] { std::string o; for (const auto& p : seq(text).probes()) o += p + " "; return o; }(), "u.req addr ack nak ");
    check("Stay is a row's end too, and spaces are free", trig_text(seq("state  a:\n if x==1 then stay\n if x  !=  0b0  then  count $n , trigger")), "state a\n  if x==1 then stay\n  if x  !=  0b0 then count $n, trigger\n");
    check("a row with nothing to do", trig_row_text(seq("state a\nif x == 1 then").states[0].rows[0]), "if x == 1 then stay");
    check("no then", wrong("state a\n  if x == 1 goto b"), "line 2: no \"then\" after the condition");
    check("a name with then in it", wrong("state a\n  if x_then == 1 then trigger"), "");
    check("no value", wrong("state a\n  if x == then trigger"), "line 2: no value after x ==");
    check("a value that is none", wrong("state a\n  if x == 0xZZ then trigger"), "line 2: Not a value: 0xZZ");
    check("not compared", wrong("state a\n  if x && y == 1 then trigger"), "line 2: x is compared with nothing: x == 1, or x rising");
    check("a bracket", wrong("state a\n  if (x == 1 then trigger"), "line 2: a ) is missing");
    check("an action", wrong("state a\n  if x == 1 then dance"), "line 2: what to do is count $n, reset $n, goto STATE, stay or trigger, not dance");
    check("after the jump", wrong("state a\n  if x == 1 then trigger, count $n"), "line 2: nothing comes after the jump, the trigger or the stay: count $n");
    check("a state's name", wrong("state goto"), "line 1: a state needs a name of letters, digits and _");
    check("a counter with no number", wrong("state a\n  if $n == 0x1x then trigger"), "line 2: a counter is compared with a number, not 0x1x");
    check("twice", wrong("state a\nstate a"), "line 2: there is a state a already");
    check("jumps, ends and states", wrong("state a\n  else goto c\n  if x == 1 then stay\nstate b\n  if x == 1 then goto a"),
          "In a: there is no state c; In a: the rows after its else are never tried; No row triggers; Nothing goes to the state b");
}

static void test_names() {
    const std::vector<TrigSignal> s = {{"tb.dut.count[7:0]", 8}, {"tb.dut.a.valid", 1}, {"tb.dut.b.valid", 1}, {"soc/gen[1].x[0:0]", 1}};
    std::string why;
    const auto at = [&](const char* n) { 
        why.clear();
        const int i = trig_signal(s, n, &why);
        return std::to_string(i) + (i >= 0 ? "" : " " + why);
    };
    check("by the end of its path", at("count"), "0");
    check("with slashes, and its range", at("dut/count[7:0]"), "0");
    check("a longer path than the dump's", at("top.tb.dut.count"), "0");
    check("two", at("valid"), "-1 valid could be tb.dut.a.valid or tb.dut.b.valid: write more of its path");
    check("one of them", at("b.valid"), "2");
    check("a generate block's", at("gen[1].x"), "3");
    check("part of a name is not it", at("ount"), "-1 there is no ount");
}

static void test_run() {
    const TrigSamples on = samples({{{"req", 1}, bits("0110100x1000")}, {{"ack", 1}, bits("000101010110")}, {{"a", 4}, {"0000", "0001", "0010", "0011", "01x0", "0101", "0110", "0111", "1000", "1001", "1010", "1011"}}});
    check("an edge, then another event", run("state a\n  if req rising then goto b\nstate b\n  if ack == 1 then trigger", on), "fires at 3 (+1): a@0 b@2");
    check("the same sample does for one state only", run("state a\n  if req == 1 then goto b\nstate b\n  if req == 1 then trigger", on), "fires at 2 (+1): a@0 b@2");
    check("an edge right after", run("state a\n  if a == 3 then goto b\nstate b\n  if req rising then trigger", on), "fires at 4: a@0 b@4");
    check("counted", run("state a\n  if ack == 1 && $n == 2 then trigger\n  if ack == 1 then count $n", on), "fires at 7: a@0 $n=2");
    check("given up on after a while, and again", run("state a\n  if req rising then reset $t, goto b\nstate b\n  if a == 0b011x then trigger\n  if $t == 1 then goto a\n  else count $t", on), "fires at 6: a@0 b@2 a@4 b@5 $t=1");
    check("unknown bits hold for nothing", run("state a\n  if a == 0b0110 then trigger", on), "fires at 6: a@0");
    check("but where they are not asked for", run("state a\n  if a == 0b01x0 then trigger", on), "fires at 4 (+1): a@0");
    check("an edge from x is none", run("state a\n  if req == 0 && a > 5 then goto b\nstate b\n  if req rising then trigger", on), "never: a@0 b@7");
    check("order", run("state a\n  if a >= 9 && ack != 0 then trigger", on), "fires at 9 (+1): a@0");
    check("either", run("state a\n  if a == 9 || (req falling && ack changes) then trigger", on), "fires at 3 (+2): a@0");
    check("never: where it was left", run("state a\n  if req rising then count $n, goto b\nstate b\n  if a == 15 then trigger", on), "never: a@0 b@2 $n=1");
    check("too wide a value", run("state a\n  if a == 0x10 then trigger", on), "In a: a: 0x10 does not fit in 4 bits");
    check("an edge of a bus", run("state a\n  if a rising then trigger", on), "In a: a has 4 bits: an edge is one bit's");
    check("no such probe", run("state a\n  if b == 1 then trigger", on), "In a: there is no b");
    TrigSamples w = on;
    w.windows = {4, 8};
    check("windows: armed again in each", run("state a\n  if ack == 1 && $n == 1 then trigger\n  if ack == 1 then count $n", w), "fires at 7 (+1): a@0 a@4 $n=1");
}

static const std::vector<TrigSignal> kProbes = {{"u/req", 1}, {"ack", 1}, {"a[7:0]", 8}};

static void test_vivado() {
    const auto no = [](const std::string& text) { return written("vivado", text, kProbes); };
    TrigForm f;
    check("written", written("vivado", "state s\n  if (req rising || a < 12) && $n != 3 then reset $n, goto t\n  if a == 0x4x then count $n\nstate t\n  else count $m, trigger", kProbes, &f, true), "");
    check("as the ILA has it", f.text,
          "# t: a trigger state machine for Vivado's ILA, written by blit\n# $counter0: n\n# $counter1: m\nstate s:\n  if ((u/req == 1'bR || a < 8'u12) && $counter0 != 'u3) then\n    reset_counter $counter0;\n    goto t;\n"
          "  elseif (a == 8'h4X) then\n    increment_counter $counter0;\n    goto s;\n  else\n    goto s;\n  endif\nstate t:\n  increment_counter $counter1;\n  trigger;\n");
    check("of what it has", f.uses, "2 of 16 states, 2 of 4 counters");
    check("comparators", f.notes.empty() ? "" : f.notes[0], "a is compared 2 ways: the ILA needs that many comparators for it");
    {
        std::vector<TrigSignal> has = kProbes;
        has[2].comparators = 1;
        const auto with = [&](const std::string& text) { return written("vivado", text, has); };
        check("one comparator, two ways", with("state s\n  if a < 12 then trigger\n  if a == 0x4x then trigger"), "a is compared 2 ways, and this ILA has one comparator for it (Number of Comparators in the IP's settings)");
        check("one way twice", with("state s\n  if a == 1 then goto t\nstate t\n  if a == 1 && ack == 1 then trigger"), "");
        has[2].comparators = 2;
        check("two comparators", with("state s\n  if a < 12 then trigger\n  if a == 0x4x then trigger"), "");
    }
    check("three conditions", no("state s\n  if a == 1 then trigger\n  if a == 2 then trigger\n  if a == 3 then trigger"), "In s: a state has two conditions and an else, not 3 rows");
    check("&& and ||", no("state s\n  if a == 1 && ack == 1 || a == 2 then trigger"), "In s: a condition's comparisons are joined all with && or all with ||");
    check("a counter in a part", no("state s\n  if a == 1 && $n == 1 || a == 2 then trigger"), "In s: a counter is joined to the whole of a condition, not to a part of it");
    check("or a counter", no("state s\n  if a == 1 || $n == 1 then trigger\n  else count $n"), "");
    check("a counter's order", no("state s\n  if $n > 3 then trigger\n  else count $n"), "In s: a counter is compared with == or !=, no other way: $n");
    check("a counter's two values", no("state s\n  if $n == 3 then trigger\n  if $n == 4 then trigger\n  else count $n"), "In s: $n is compared with 3 and with 4: a counter has one value it is compared with, so use another counter");
    check("two counters in a state", no("state s\n  if $n == 3 then trigger\n  if $m == 3 then trigger\n  else count $n"), "In s: a state's conditions compare one counter, not both $n and $m");
    check("too far", no("state s\n  if $n == 70000 then trigger\n  else count $n"), "In s: a counter goes to 65535, not 70000");
    check("five counters", no("state s\n  if ack == 1 then trigger\n  else count $a, count $b, count $c, count $d, count $e"), "it has 4 counters, not 5");
    std::string many;
    for (int i = 0; i < 17; ++i) many += "state s" + std::to_string(i) + "\n  else " + (i == 16 ? "trigger" : "goto s" + std::to_string(i + 1)) + "\n";
    check("17 states", no(many), "it takes 16 states, not 17");
    check("a fault", no("state s\n  if ack == 1 then stay"), "No row triggers");
}

static void test_litescope() {
    const auto form = [](const std::string& text) {
        TrigForm f;
        std::string out = written("litescope", text, kProbes, &f, true);
        for (const TrigForm::Match& m : f.matches) {
            out += (out.empty() ? "" : " > ");
            if (m.bits.empty()) out += "any";
            for (size_t i = 0; i < m.bits.size(); ++i) out += (i ? "+" : "") + m.bits[i].first + "=" + m.bits[i].second;
        }
        for (const std::string& n : f.notes) out += " | " + n;
        return out;
    };
    check("a value, then an edge", form("state s\n  if a == 0x4x && ack != 1 then goto t\nstate t\n  if req rising then trigger"),
          "a=0100xxxx+ack=0 > u/req=0 > u/req=1 | In t: an edge of u/req on the very next sample is missed, as LiteScope sees it at 0 first");
    check("an edge, its level known", form("state s\n  if a == 1 && req == 0 then goto t\nstate t\n  if req rising then trigger"), "a=00000001+u/req=0 > u/req=1");
    check("counted: a match each time", form("state s\n  if ack == 1 && $n == 2 then goto t\n  if ack == 1 then count $n\nstate t\n  else trigger"), "ack=1 > ack=1 > ack=1 > any");
    check("stays while", form("state s\n  if ack == 0 then stay\n  if a == 7 then trigger"), "a=00000111+ack=1");
    check("stays, else on", form("state s\n  if ack == 0 then stay\n  else trigger"), "ack=1");
    check("two ways on", form("state s\n  if ack == 1 then trigger\n  if req == 1 then goto t\nstate t\n  else trigger"), "In s: it can go on in two ways, and LiteScope's matches come one after another with no jumps");
    check("a time limit is two ways on", form("state s\n  if ack == 1 then trigger\n  if $n == 9 then trigger\n  else count $n"), "In s: it can go on in two ways, and LiteScope's matches come one after another with no jumps");
    check("either", form("state s\n  if ack == 1 || req == 1 then trigger"), "In s: it goes on for either of two conditions, and LiteScope waits for one");
    check("order", form("state s\n  if a < 3 then trigger"), "In s: a: it compares with == and don't-care bits only");
    check("not a value", form("state s\n  if a != 3 then trigger"), "In s: a: != is only for one bit, as it compares with == only");
    check("an edge and more", form("state s\n  if ack rising && a == 3 then trigger"), "In s: an edge of ack together with anything else: LiteScope matches an edge as two samples, one after the other");
    check("both edges", form("state s\n  if ack changes then trigger"), "In s: ack: either edge is two ways at once, and it matches one");
    check("too many", form("state s\n  if ack == 1 && $n == 16 then trigger\n  if ack == 1 then count $n"), "it takes more than LiteScope's 16 matches one after another (each count of a counter is one)");
    check("round and round", form("state s\n  if ack == 1 && $n == 1 then trigger\n  else goto t\nstate t\n  else goto s"), "it takes more than LiteScope's 16 matches one after another (each count of a counter is one)");
    TrigForm f;
    check("written", written("litescope", "state s\n  if req == 1 && a == 0x4x then trigger", kProbes, &f), "");
    check("its matches, by the driver's names", f.text.substr(f.text.find("MATCHES"), 70), "MATCHES = [\n    {\"a\": \"0b0100xxxx\", \"req\": \"0b1\"},  # s\n]\n\nimport argp");
    u32 depth = 0;
    const std::vector<TrigSignal> p = litescope_probes(slurp(here + "/trigger/analyzer.csv"), &depth);
    std::string said = std::to_string(depth);
    for (const TrigSignal& s : p) said += " " + s.name + ":" + std::to_string(s.width);
    check("its own list of probes", said, "1024 count:8 wrap:1 phase:2 sum:12 sw_q:4");
}

// A sequence on a dump: blit's run, and each analyser's own form of it.
static std::string on_dump(const std::string& text, const std::string& path, TrigTaken* taken = nullptr) {
    const TrigSequence s = seq(text);
    Wave w;
    const std::string d = slurp(path);
    if (dump_kind(d) == DumpKind::kIlaCsv) {
        IlaCsvReader r(&w);
        r.feed(d), r.finish();
    } else {
        VcdReader r(&w);
        r.feed(d), r.finish();
    }
    TrigTaken t;
    std::string why;
    if (!trig_take(w, s.probes(), s.clock, &t, &why)) return why;
    std::vector<TrigSignal> probes;
    for (const auto& g : t.samples.signals) probes.push_back(g.is);
    TrigRun r;
    if (!trig_run(s, t.samples, &r, &why)) return why;
    std::string out = r.fired ? "fires at " + std::to_string(r.at) : "never";
    for (const TrigAnalyser& a : trig_analysers()) {
        TrigForm f;
        out += "; " + std::string(a.key) + " ";
        if (!a.write(s, "t", probes, false, &f, &why)) {
            out += "cannot";
            continue;
        }
        TrigRun its;
        if (!a.run(s, f, t.samples, &its, &why)) return why;
        out += its.fired ? std::to_string(its.at) : "never";
        if (a.key == "vivado") check("Vivado's program, run from its text", Tsm(f.text).run(t.samples), r.fired ? "fires at " + std::to_string(r.at) : "never");
    }
    if (taken) *taken = std::move(t);
    return out;
}

static void test_captures() {
    const std::string wraps = slurp(here + "/trigger/wraps.trig");
    TrigTaken t;
    // The Basys 3's: wrap is 1 at samples 35, 291 and 547, count 0x40 next at 612.
    check("the third wrap and then a count, on an ILA's capture", on_dump(wraps, here + "/wave/ila_one.csv", &t), "fires at 612; vivado 612; litescope 612");
    check("its own trigger", std::to_string(t.triggers.size() == 1 ? t.triggers[0] : 0), "100");
    // LiteScope's gateware, given that sequence and those samples, fired there itself.
    check("the same on LiteScope's", on_dump(wraps, here + "/trigger/litescope.vcd", &t), "fires at 600; vivado 600; litescope 600");
    check("where its gateware fired", t.triggers.empty() ? "nowhere" : std::to_string(t.triggers[0]) + " at " + std::to_string(t.times[t.triggers[0]]), "600 at 1200");
    check("a match a sample", on_dump("state a\n  if count == 0x10 then goto b\nstate b\n  if count == 0b0001xxxx then goto c\nstate c\n  else goto d\nstate d\n  if count == 0x14 && $n == 0 then trigger\n  if count == 0x14 then trigger", here + "/wave/ila_one.csv"),
          "fires at 56; vivado 56; litescope 56");
    check("one only the ILA can", on_dump("state a\n  if wrap rising then reset $t, goto b\nstate b\n  if phase == 0 && $t == 100 then trigger\n  if $t == 100 then goto a\n  else count $t", here + "/wave/ila_one.csv"), "fires at 136; vivado 136; litescope cannot");
    check("four windows", on_dump("state a\n  if count == 0 then trigger", here + "/wave/ila_windows.csv", &t), "fires at 33; vivado 33; litescope 33");
    check("where they start", std::to_string(t.samples.windows.size()), "3");
    check("a probe that is not there", on_dump("state a\n  if valid == 1 then trigger", here + "/wave/ila_one.csv"), "there is no valid");
}

static void test_simulation() {
    const std::string vcd = "$timescale 1ns $end\n$scope module tb $end\n$var wire 1 ! clk $end\n$var wire 1 ? clk2 $end\n$var wire 1 \" go $end\n$scope module u $end\n$var wire 1 ! clk $end\n$var wire 1 \" go $end\n$var wire 4 # q [3:0] $end\n$upscope $end\n$upscope $end\n$enddefinitions $end\n"
                            "#0\n0!\n0?\n0\"\nb0000 #\n#5\n1!\n1\"\nb0001 #\n#10\n0!\n#15\n1!\nb0010 #\n#20\n0!\n1?\n#25\n1!\nb0011 #\n0\"\n#30\n0!\n0?\n#35\n1!\nb0100 #\n#40\n0!\n1?\n#45\n1!\n#50\n0!\n";
    const std::string path = "sim.vcd";
    {
        std::ofstream f(path);
        f << vcd;
    }
    TrigTaken t;
    // (At an edge the values are those just before it, as a flip-flop takes them.)
    check("its clock's edges", on_dump("clock u.clk\nstate a\n  if go rising then goto b\nstate b\n  if q == 3 then trigger", path, &t), "fires at 3; vivado 3; litescope 3");
    check("in its time", std::to_string(t.times[3]) + " " + t.what, "35 rising edges of tb.u.clk");
    check("two clocks, none said", on_dump("state a\n  if go rising then trigger", path), "The dump has several clocks: c says which one's rising edges are the samples");
    check("not a clock", on_dump("clock q\nstate a\n  if go rising then trigger", path), "q is no clock: it has 4 bits");
    std::remove(path.c_str());
}

int main(int argc, char** argv) {
    here = argc > 1 ? argv[1] : "tests";
    test_text();
    test_names();
    test_run();
    test_vivado();
    test_litescope();
    test_captures();
    test_simulation();
    if (!failed) std::printf("trigseq: ok\n");
    return failed != 0;
}

// A recorded run held against a specification (specrun.hpp): the steps file
// and what is wrong in one; a log's lines, a trace's spans and a dump's
// clock edges read as events; and what a run comes to, each checker played
// back from what it said of the samples in tests/specs/runs, a good run and
// an altered one of each, question by question.
//
//   blit_specrun_test                    the tests
//   blit_specrun_test ask CASE RUN TEXT  the script of a case's next question, for a recording: its
//       answers so far are tests/specs/said/run-CASE-N.txt, the checker is run as RUN, and what the
//       script is to read on its input goes in the file TEXT (nothing printed: it is settled)
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <memory>

#include "specrun.hpp"
#include "strutil.hpp"
#include "traceindex.hpp"
#include "tracereaders.hpp"
#include "viewtext.hpp"
#include "wave.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void check(const std::string& what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }

static std::string slurp(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
static const SpecChecker& checker(std::string_view id) {
    for (const SpecChecker& c : spec_checkers())
        if (c.id == id) return c;
    std::abort();
}

static std::string listed(const std::vector<BuildProblem>& found) {
    std::string s;
    for (const BuildProblem& p : found) s += (s.empty() ? "" : "\n") + (p.path.empty() ? "" : std::string(path_base(p.path)) + ":") + std::to_string(p.line) + (p.severity == 1 ? ": " : ": (warning) ") + p.message;
    return s;
}
static std::string wrong_in(const std::string& toml) {
    SpecSteps s;
    std::vector<BuildProblem> wrong;
    const bool good = spec_steps_read(toml, &s, &wrong);
    return listed(wrong) + (good ? "" : " (not used)");
}
static SpecSteps steps_of(const std::string& toml) {
    SpecSteps s;
    std::vector<BuildProblem> wrong;
    check("the steps are read", spec_steps_read(toml, &s, &wrong));
    check("with nothing wrong", listed(wrong), "");
    return s;
}
// Events in short: "look("ann") {balance == 100}; ...".
static std::string events(const std::vector<SpecEvent>& all) {
    std::string s;
    for (const SpecEvent& e : all) {
        s += (s.empty() ? "" : "; ") + (e.start ? std::string("start") : e.is.does.empty() ? "seen" : e.is.does);
        for (const std::string& t : e.then) s += " {" + t + "}";
        if (!e.fault.empty()) s += " !" + e.fault;
    }
    return s;
}
static SpecRecorded recorded(const SpecSteps& s, const char* language, const std::string& file, std::vector<BuildProblem>* wrong = nullptr) {
    SpecRecorded r;
    r.file = "/p/runs/" + file;
    const std::string bytes = slurp("tests/specs/runs/" + file);
    check(file + " is there", !bytes.empty());
    std::vector<BuildProblem> bad;
    std::string why;
    if (file.ends_with(".vcd")) {
        Wave w;
        VcdReader reader(&w);
        reader.feed(bytes);
        reader.finish();
        spec_run_wave(s, language, w, &r, wrong ? wrong : &bad);
    } else if (file.ends_with(".json")) {
        TraceIndex ix;
        TraceAbout about;
        check(file + " is read", read_chrome_trace(bytes, &ix, &about, &why));
        spec_run_trace(s, language, ix, about.wall_clock, &r);
    } else {
        spec_run_log(s, language, bytes, &r);
    }
    check(file + " has what the steps name", listed(bad), "");
    return r;
}

// ---- what the checkers said

struct Case {
    const char* name;
    const char* checker;
    const char* steps;            // in tests/specs/runs
    const char* from;             // (a text of it, and what stands there instead)
    const char* to;
    const char* recording;
    const char* config = "";      // from tests/specs
};
static const Case kCases[] = {
    {"quint-good", "quint", "bank-quint", "", "", "clerks.log"},
    {"quint-altered", "quint", "bank-quint", "", "", "clerks-altered.log"},
    {"quint-trace", "quint", "clerks-trace", "", "", "clerks.json"},
    {"quint-trace-altered", "quint", "clerks-trace", "", "", "clerks-altered.json"},
    {"quint-error", "quint", "bank-quint", "does = \"take($who)\"", "does = \"take(\\\"${who}s\\\")\"", "clerks.log"},
    {"quint-unknown", "quint", "bank-quint", "does = \"take($who)\"", "does = \"tkae($who)\"", "clerks.log"},
    {"tlc-good", "tlc", "bank-tla", "", "", "clerks.log", "Bank.cfg"},
    {"tlc-altered", "tlc", "bank-tla", "", "", "clerks-altered.log", "Bank.cfg"},
    {"tlc-wave", "tlc", "fifo", "", "", "fifo.vcd", "runs/Fifo.cfg"},
    {"tlc-wave-altered", "tlc", "fifo", "", "", "fifo-altered.vcd", "runs/Fifo.cfg"},
    {"tlc-hidden", "tlc", "bank-tla", "[[step]]\ntext = \"clerk $who takes, $left left\"\ndoes = \"Take($who)\"\nthen = \"balance = $left\"", "", "clerks.log", "Bank.cfg"},
    {"tlc-first", "tlc", "bank-tla", "then = \"balance = $left\"\n\n[[step]]\ntext = \"clerk $who looks", "then = \"balance > $left\"\n\n[[step]]\ntext = \"clerk $who looks", "clerks.log", "Bank.cfg"},
    {"tlc-error", "tlc", "bank-tla", "does = \"Take($who)\"", "does = \"Take(\\\"${who}s\\\")\"", "clerks.log", "Bank.cfg"},
    {"tlc-unknown", "tlc", "bank-tla", "does = \"Take($who)\"", "does = \"Tkae($who)\"", "clerks.log", "Bank.cfg"},
    {"tlc-parse", "tlc", "bank-tla", "does = \"Take($who)\"", "does = \"Take($who\"", "clerks.log", "Bank.cfg"},
    {"alloy-good", "alloy", "bank-alloy", "", "", "clerks-both.log"},
    {"alloy-altered", "alloy", "bank-alloy", "", "", "clerks.log"},
    {"alloy-unknown", "alloy", "bank-alloy", "does = \"take[$who]\"", "does = \"tkae[$who]\"", "clerks-both.log"},
};

struct Played {
    SpecReport report;
    std::vector<SpecQuestion> asked;
    std::string script;  // the next question's, where its answer is not there
    std::string input;
};
static Played played(const Case& c, const std::string& run) {
    std::string toml = slurp("tests/specs/runs/" + std::string(c.steps) + ".steps.toml");
    if (const size_t at = toml.find(c.from); *c.from && at != std::string::npos) toml.replace(at, std::string_view(c.from).size(), c.to);
    else check(std::string(c.name) + ": its steps have what is changed", !*c.from);
    if (std::string_view(c.name) == "tlc-hidden") toml = "hidden = ['\\E c \\in Clerks : Take(c)']\n" + toml;
    const SpecSteps s = steps_of(toml);
    const SpecChecker& k = checker(c.checker);
    SpecAsk ask;
    const std::string spec = s.spec.text.starts_with("../") ? s.spec.text.substr(3) : "runs/" + s.spec.text;
    ask.run = run, ask.file = "/p/" + spec, ask.text = slurp("tests/specs/" + spec);
    if (*c.config) ask.config = "/p/" + std::string(c.config), ask.config_text = slurp("tests/specs/" + std::string(c.config));
    const SpecRecorded r = recorded(s, k.language, c.recording);
    Played p;
    std::vector<SpecRunResult> done;
    for (const std::vector<SpecEvent>& one : spec_runs(s, r.events)) {
        SpecRunResult x;
        x.events = one;
        x.followed = std::make_unique<SpecFollower>(*k.path, ask, spec_path(s, r, one));
        for (SpecQuestion q; x.followed->next(&q);) {
            p.asked.push_back(q);
            const std::string said = slurp("tests/specs/said/run-" + std::string(c.name) + "-" + std::to_string(p.asked.size()) + ".txt");
            if (said.empty()) return p.script = q.script, p.input = q.input, p;
            x.followed->heard(said);
        }
        done.push_back(std::move(x));
    }
    p.report = spec_run_report(k, s, ask.file, "/p/runs/" + std::string(c.steps) + ".steps.toml", ask.text, r, std::move(done), 0);
    return p;
}
static Played played(const std::string& name) {
    for (const Case& c : kCases)
        if (c.name == name) {
            Played p = played(c, "RUN");
            check(name + ": every question has its answer", p.script, "");
            return p;
        }
    std::abort();
}
static std::string shown(const SpecReport& r, int chosen, bool all = false) {
    ViewText t;
    std::vector<SpecRow> rows;
    spec_view(&t, &rows, r, chosen, all);
    check("a row for each line of the tab", static_cast<size_t>(std::ranges::count(t.text, '\n')) == rows.size());
    return t.text;
}

int main(int argc, char** argv) {
    if (argc == 5 && std::string_view(argv[1]) == "ask") {
        for (const Case& c : kCases)
            if (std::string_view(c.name) == argv[2]) {
                const Played p = played(c, argv[3]);
                std::ofstream(argv[4], std::ios::binary) << p.input;
                std::printf("%s", p.script.c_str());
                return failed != 0;
            }
        return std::printf("no such case\n"), 1;
    }
    if (argc == 2 && std::string_view(argv[1]) == "cases") {
        for (const Case& c : kCases) std::printf("%s %s\n", c.name, c.checker);
        return 0;
    }

    // ---- the steps file, and what is wrong in one

    check("a rule's text", wrong_in("spec = \"a.qnt\"\n[[step]]\ntext = \"${ left\"\ndoes = \"x\"\n"), R"(3: text: a $ that no name follows (write $$ for the sign itself)
2: [[step]] does not say what it is recorded as: `text`, `when`, or both (not used))");
    check("mistakes, each at its line", wrong_in("spec = 3\ncolour = \"red\"\nedge = \"up\"\n[[step]]\ndoes = \"x\"\n\n[[step]]\ntext = \"a\"\n\n[[start]]\ntext = \"b\"\ndoes = \"x\"\n[[step]]\nwhen = \"~[\"\ndoes = \"y\"\nmaybe = 1\n"), R"(1: spec is a text: spec = "..."
2: `colour` is not known here: spec, run, clock, edge, signed, init, hidden, scope, [values.NAME], [atoms], [[start]] and [[step]] are
3: edge is "rising" or "falling"
4: [[step]] does not say what it is recorded as: `text`, `when`, or both
7: this [[step]] says neither what is done (`does`) nor what holds (`then`)
16: [[step]] has no `maybe`: it has text, when, does, then and at
12: a [[start]] is where the first state is: `then` says what holds in it (not used))");
    check("no TOML", wrong_in("spec = \"a.qnt\n"), "1: A string that is not closed (not used)");
    check("no steps", wrong_in("spec = \"a.qnt\"\n"), "1: it has no [[step]]: what in the recorded run is a step of the specification (not used)");

    // ---- texts with holes

    const auto found = [](const std::string& shape, const std::string& text) -> std::string {
        SpecShape s;
        std::string why;
        if (!spec_shape_read(shape, &s, &why)) return "wrong: " + why;
        std::vector<LogField> holes;
        if (!spec_shape_find(s, text, &holes)) return "no";
        std::string out = "yes";
        for (const LogField& f : holes) out += " " + f.key + "=" + f.value + (f.number ? "#" : "");
        return out;
    };
    check("holes between words", found("clerk $who takes, $left left", "desk 2: clerk bob takes, -60 left"), "yes who=bob left=-60#");
    check("one at the end", found("balance=$left", "opened with balance=100"), "yes left=100#");
    check("one at the end of more", found("balance=$left", "balance=100, by ann"), "yes left=100#");
    check("a text of several words", found("from $a to $b.", "sent from New York to Rome."), "yes a=New York b=Rome");
    check("the same hole twice is one thing", found("$a and $a", "1 and 2"), "no");
    check("and is there", found("$a and $a", "2 and 2"), "yes a=2# a=2#");
    check("a dollar", found("costs $$$n", "costs $12"), "yes n=12#");
    check("another text", found("clerk $who looks", "clerk bob takes"), "no");
    check("two holes that touch", found("$a$b", "12"), "wrong: $a and $b with nothing between them: where one ends cannot be told");

    // ---- a log

    {
        const SpecSteps s = steps_of(slurp("tests/specs/runs/bank-quint.steps.toml"));
        const SpecRecorded r = recorded(s, "quint", "clerks.log");
        check("a log's events", events(r.events), R"(start {balance == 100}; look("ann") {seen.get("ann") == 100}; take("ann") {balance == 20}; look("bob") {seen.get("bob") == 20}; take("bob") {balance == 20})");
        check("each where it was", spec_record_place(r.events.at(3).is) + " " + r.events[3].is.when + " " + std::to_string(r.events[3].is.unix_ns), ":5 2026-12-24T09:00:03.500Z 1798102803500000000");
        check("its lines counted", std::to_string(r.looked) + " " + r.what, "6 lines");
        const auto of = [&](const char* language, const std::string& toml, const std::string& log) {
            const SpecSteps steps = steps_of(toml);
            SpecRecorded got;
            spec_run_log(steps, language, log, &got);
            std::string runs;
            for (const std::vector<SpecEvent>& one : spec_runs(steps, got.events)) runs += (runs.empty() ? "" : " | ") + events(one);
            return runs;
        };
        const std::string step = "[[step]]\ntext = \"$what $x\"\ndoes = \"f($x)\"\n";
        check("texts, numbers and truths in Quint", of("quint", step, "set 12\nset -3\nset 0x1f\nset true\nset ann\n"), R"(f(12); f((-3)); f(31); f(true); f("ann"))");
        check("a quote in one", of("quint", "[[step]]\nwhen = \"op=take\"\ndoes = \"take($who)\"\n", R"({"op":"take","who":"a \"b\""})"), R"(take("a \"b\""))");
        check("and in TLA+", of("tlaplus", step, "set 12\nset -3\nset true\n"), "f(12); f((-3)); f(TRUE)");
        check("a field inside a text", of("quint", "[[step]]\ntext = \"set $x\"\ndoes = 'f(\"id-$x\", $$)'\n", "set 12\n"), R"(f("id-12", $))");
        check("JSON's fields, chosen by one", of("quint", "[[step]]\nwhen = \"op=take level>=info\"\ndoes = \"take(${who.name})\"\n", "{\"level\":\"info\",\"op\":\"take\",\"who\":{\"name\":\"ann\"}}\n{\"level\":\"debug\",\"op\":\"take\",\"who\":{\"name\":\"bob\"}}\n{\"level\":\"info\",\"op\":\"look\"}\n"), R"(take("ann"))");
        check("values as the specification has them", of("quint", "[[step]]\ntext = \"door $d\"\ndoes = \"go($d)\"\n[values.d]\nopen = \"Open\"\nshut = \"Shut\"\n", "door open\ndoor shut\ndoor ajar\n"), "go(Open); go(Shut); go($d) ![values.d] does not say what ajar is");
        check("a field that is not there", of("quint", "[[step]]\ntext = \"set $x\"\ndoes = \"f($y)\"\n", "set 1\n"), "f($y) !it has no `y`");
        check("a run from each start, none before", of("quint", "[[start]]\ntext = \"begin\"\n[[step]]\ntext = \"go\"\ndoes = \"go\"\n", "go\nbegin\ngo\ngo\nbegin\ngo\n"), "start; go; go | start; go");
        check("only seen", of("quint", "[[step]]\ntext = \"level $n\"\nthen = \"n == $n\"\n", "level 4\n"), "seen {n == 4}");
        check("a syslog's CR and an empty line", of("quint", "[[step]]\ntext = \"set $x\"\ndoes = \"f($x)\"\n", "set 1\r\n\r\n\nset 2\r\n"), "f(1); f(2)");
    }

    // ---- a trace

    {
        const SpecRecorded r = recorded(steps_of(slurp("tests/specs/runs/clerks-trace.steps.toml")), "quint", "clerks.json");
        check("a trace's spans, at their ends", events(r.events), R"(look("ann") {seen.get("ann") == 100}; take("ann") {balance == 20}; look("bob") {seen.get("bob") == 20}; take("bob") {balance == 20})");
        check("each a span at its time", spec_record_place(r.events.at(1).is) + (r.events[1].is.kind == SpecRecord::kSpan ? " span " : " ") + std::to_string(r.events[1].is.at), " at 1.3 ms span 1");
        const SpecRecorded two = recorded(steps_of("[[step]]\ntext = \"look\"\ndoes = \"begin\"\n[[step]]\ntext = \"look\"\nat = \"end\"\ndoes = \"end($thread, $process)\"\n"), "quint", "clerks.json");
        check("their starts and ends", events(two.events), R"(begin; end("Thread 1", "bank 1"); begin; end("Thread 2", "bank 1"))");
    }

    // ---- a wave

    {
        const std::string toml = slurp("tests/specs/runs/fifo.steps.toml");
        check("a dump's steps, one a clock edge", events(recorded(steps_of(toml), "tlaplus", "fifo.vcd").events), "start; Push(17) {Len(held) = 1}; Push(18) {Len(held) = 2}; Pop {Len(held) = 1} {out = 17}; Both(19) {out = 18}; Push(20) {Len(held) = 2}; Pop {Len(held) = 1} {out = 19}; Pop {Len(held) = 0} {out = 20}");
        const auto wave = [&](const std::string& t) {
            std::vector<BuildProblem> wrong;
            const std::string got = events(recorded(steps_of(t), "tlaplus", "fifo.vcd", &wrong).events);
            return wrong.empty() ? got : listed(wrong);
        };
        const std::string pop = "clock = \"clk\"\n[[step]]\nwhen = \"pop=1 push=0\"\n";
        check("what is there before the edge and after it", wave(pop + "does = \"Pop($count, ${after count})\"\nthen = \"P($count, ${before count})\"\n"), "Pop(2, 1) {P(1, 2)}; Pop(2, 1) {P(1, 2)}; Pop(1, 0) {P(0, 1)}");
        check("at the falling edge", wave("edge = \"falling\"\n" + pop + "does = \"Pop($count)\"\n"), "Pop(1); Pop(1); Pop(0)");
        check("only seen: as it is at the edge", wave(pop + "then = \"c = $count\"\n"), "seen {c = 2}; seen {c = 2}; seen {c = 1}");
        check("with no clock, as it comes true", wave("[[step]]\nwhen = \"pop=1\"\ndoes = \"Pop($count)\"\n"), "Pop(2); Pop(1); Pop(2)");
        check("two rules at one edge, in the file's order", wave("clock = \"clk\"\n[[step]]\nwhen = \"pop=1\"\ndoes = \"Pop\"\n[[step]]\nwhen = \"push=1\"\ndoes = \"Push($din)\"\n"), "Push(17); Push(18); Pop; Pop; Push(19); Push(20); Pop; Pop");
        check("a signal it has not, and no clock", wave("clock = \"count\"\n[[step]]\nwhen = \"req=1\"\ndoes = \"F($din)\"\n"), R"(4: the dump has no signal req
1: count is no clock: it is not one bit)");
        {
            Wave w;
            VcdReader reader(&w);
            reader.feed("$timescale 1ps $end $var wire 1 ! clk $end $var wire 3 # v $end $enddefinitions $end #0 0! bx # #5 1! #6 b111 # #10 0! #15 1! #16 b011 # #20 0!\n");
            reader.finish();
            SpecRecorded r;
            std::vector<BuildProblem> wrong;
            spec_run_wave(steps_of("clock = \"clk\"\nsigned = [\"v\"]\n[[step]]\nwhen = \"clk=0\"\ndoes = \"Set($v)\"\nthen = \"v = $v\"\n"), "tlaplus", w, &r, &wrong);
            check("a signed one, and one not known", events(r.events) + listed(wrong), "Set($v) !`v` is not known there (x); Set((-1)) {v = 3}");
        }
        check("a text", wave("clock = \"clk\"\n[[step]]\ntext = \"pop\"\ndoes = \"Pop\"\n"), "4: a waveform dump has no texts to look for: say `when`, with its signals");
        check("no such edge", wave("clock = \"rst\"\n[[step]]\nwhen = \"pop=1\"\ndoes = \"Pop\"\n"), "1: rst has no such edge in the dump");
    }

    // ---- a first steps file

    check("one for a Quint module", spec_steps_first("quint", slurp("tests/specs/bank.qnt"), "bank.qnt", "clerks.log"), R"x(# What in a recorded run is a step of bank.qnt.
# A run is a log, a trace or a waveform dump. $names are what was recorded there.
spec = "bank.qnt"
run = "clerks.log"

[[step]]
text = "look $c"
does = "look($c)"

[[step]]
text = "take $c"
does = "take($c)"
)x");
    check("one for a TLA+ module", spec_steps_first("tlaplus", slurp("tests/specs/Bank.tla"), "Bank.tla", ""), R"x(# What in a recorded run is a step of Bank.tla.
# A run is a log, a trace or a waveform dump. $names are what was recorded there.
spec = "Bank.tla"
run = ""

[[step]]
text = "Look $c"
does = "Look($c)"

[[step]]
text = "Take $c"
does = "Take($c)"
)x");
    check("one for an Alloy model", spec_steps_first("alloy", slurp("tests/specs/bank.als"), "bank.als", ""), R"(# What in a recorded run is a step of bank.als.
# A run is a log, a trace or a waveform dump. $names are what was recorded there.
spec = "bank.als"
run = ""

# The signature the things named in the run are of.
[atoms]
c = "Clerk"

[[step]]
text = "look $c"
does = "look[$c]"

[[step]]
text = "take $c"
does = "take[$c]"

[[step]]
text = "idle"
does = "idle"
)");
    check("none where nothing is done", spec_steps_first("quint", "module m { val x = 1 }", "m.qnt", ""), "");
    for (const auto& [language, file] : std::initializer_list<std::pair<const char*, const char*>>{{"quint", "bank.qnt"}, {"tlaplus", "Bank.tla"}, {"alloy", "bank.als"}})
        check(std::string("which is read as it is: ") + file, wrong_in(spec_steps_first(language, slurp(std::string("tests/specs/") + file), file, "x.log")), "");

    // ---- the search

    for (int reaches = -1; reaches <= 9; ++reaches)
        for (const int tells : {0, 1, 2}) {
            // A checker that finds a run up to `reaches` parts; it says nothing more, how far one got, or that and how far none does.
            static int far, how;
            far = reaches, how = tells;
            static const SpecPathWay kWay = {.most = 100, .searched = "", .doubt = "", .before = {}, .ask = [](const SpecAsk&, const SpecPath&, size_t) { return SpecQuestion{}; }, .read = [](const SpecAsk&, const SpecPath&, size_t parts, const SpecQuestion&, std::string_view) {
                                                 SpecAnswer a;
                                                 a.ran = true, a.reached = static_cast<int>(parts) <= far;
                                                 if (a.reached) a.trace.states.resize(1);
                                                 else if (how) a.at_least = far, a.none = how == 2 ? far + 1 : -1;
                                                 return a;
                                             }};
            SpecPath path;
            for (u32 i = 0; i < 9; ++i) path.parts.push_back({SpecPathPart::kStep, i, "x", "x", 1});
            SpecFollower f(kWay, {}, path);
            for (SpecQuestion q; f.asked() < 20 && f.next(&q);) f.heard("");
            const std::string name = "a run that gets to " + std::to_string(reaches) + ", told " + std::to_string(tells);
            check(name, f.checked() ? std::to_string(f.fits()) : "no first state", reaches < 0 ? "no first state" : std::to_string(reaches));
            check(name + ": in few questions", f.asked() <= 6);
            check(name + ": with the run", f.trace.states.size() == (reaches < 0 ? 0u : 1u));
        }

    // ---- what each checker said

    const auto came = [&](const std::string& name) {
        const Played p = played(name);
        std::string s = spec_headline(p.report);
        for (const BuildProblem& f : p.report.faults) s += "\n" + listed({f});
        return s;
    };
    check("quint-good", came("quint-good"), "bank.qnt: clerks.log fits: all 4 steps");
    check("quint-altered", came("quint-altered"), R"(bank.qnt: clerks-altered.log does not fit at line 5, after 2 steps that do: seen.get("bob") == 100 does not hold after it)");
    check("quint-trace", came("quint-trace"), "bank.qnt: clerks.json fits: all 4 steps");
    check("quint-trace-altered", came("quint-trace-altered"), R"(bank.qnt: clerks-altered.json does not fit at 2.35 ms, after 2 steps that do: seen.get("bob") == 100 does not hold after it)");
    check("quint-error", came("quint-error"), R"(bank.qnt: clerks.log does not fit at line 4, after 1 step that does: the specification cannot do take("anns") here: Called 'get' with a non-existing key. Key is "anns". Map has keys: "bob", "ann")");
    check("quint-unknown", came("quint-unknown"), R"(bank.qnt was not checked: 2 errors in bank-quint.steps.toml
bank-quint.steps.toml:15: tkae("ann"): Name 'tkae' not found
bank-quint.steps.toml:15: tkae("bob"): Name 'tkae' not found)");
    check("tlc-good", came("tlc-good"), "Bank.tla: clerks.log fits: all 4 steps");
    check("tlc-altered", came("tlc-altered"), R"(Bank.tla: clerks-altered.log does not fit at line 5, after 2 steps that do: seen["bob"] = 100 does not hold after it)");
    check("tlc-wave", came("tlc-wave"), "Fifo.tla: fifo.vcd fits: all 7 steps");
    check("tlc-wave-altered", came("tlc-wave-altered"), "Fifo.tla: fifo-altered.vcd does not fit at 75 ns, after 5 steps that do: out = 20 does not hold after it");
    check("tlc-hidden", came("tlc-hidden"), "Bank.tla: clerks.log fits: all 2 steps");
    check("tlc-first", came("tlc-first"), "Bank.tla: clerks.log does not fit at line 1, before any step: balance > 100 does not hold in the first state");
    check("tlc-error", came("tlc-error"), R"(Bank.tla: clerks.log does not fit at line 4, after 1 step that does: the specification cannot do Take("anns") here: Attempted to apply function: [ann |-> "take", bob |-> "look"] to argument "anns", which is not in the domain of the function.)");
    check("tlc-unknown", came("tlc-unknown"), R"(Bank.tla was not checked: 2 errors in bank-tla.steps.toml
bank-tla.steps.toml:15: Tkae("ann"): Unknown operator: `Tkae'.
bank-tla.steps.toml:15: Tkae("bob"): Unknown operator: `Tkae'.)");
    check("tlc-parse", came("tlc-parse"), R"(Bank.tla was not checked: 1 error in bank-tla.steps.toml
bank-tla.steps.toml:15: Take("ann": Encountered "/\" at line 29, column 3 and token "\"ann\"")");
    check("alloy-good", came("alloy-good"), "bank.als: clerks-both.log fits: all 4 steps");
    check("alloy-altered", came("alloy-altered"), "bank.als: clerks.log does not fit at line 6, after 3 steps that do: the specification cannot do take[bob] here");
    check("alloy-unknown", came("alloy-unknown"), R"(bank.als was not checked: 1 error in bank-alloy.steps.toml
bank-alloy.steps.toml:16: tkae[ann]: The name "tkae" cannot be found.)");
    const auto tab = [&](const std::string& name) {
        const Played p = played(name);
        return shown(p.report, spec_first(p.report));
    };
    check("quint-altered: its tab", tab("quint-altered"), R"(bank.qnt: clerks-altered.log does not fit at line 5, after 2 steps that do: seen.get("bob") == 100 does not hold after it
Quint, random runs · 6 lines, 4 of them steps

▸ ✗ clerks-altered.log  recorded run  does not fit at line 5, after 2 steps that do  clerks-altered.log:5

clerks-altered.log: as far as the specification can do the same   (what changed; a: every variable)

   1  it starts  clerks-altered.log:1, 2026-12-24T09:00:00.100Z
      balance  100
      phase    {ann → Look, bob → Look}
      seen     {ann → 0, bob → 0}

   2  look("ann")  clerks-altered.log:2, 2026-12-24T09:00:01.250Z  bank.qnt:19
      phase[ann]  Look → Take
      seen[ann]   0 → 100

   3  take("ann")  clerks-altered.log:4, 2026-12-24T09:00:02.000Z  bank.qnt:26
      balance     100 → 20
      phase[ann]  Take → Done

   4  look("bob")  clerks-altered.log:5, 2026-12-24T09:00:03.500Z  bank.qnt:19
      phase[bob]  Look → Take
      seen[bob]   0 → 20

      seen.get("bob") == 100 does not hold after it
      recorded: INFO  desk 2: clerk bob looks, balance=100
      Quint tries runs by chance: where the specification has choices of its own, one it did not try may go further
)");
    check("tlc-wave-altered: its tab", tab("tlc-wave-altered"), R"(Fifo.tla: fifo-altered.vcd does not fit at 75 ns, after 5 steps that do: out = 20 does not hold after it
TLC, every state · 10 clock edges, 7 of them steps

▸ ✗ fifo-altered.vcd  recorded run  does not fit at 75 ns, after 5 steps that do  fifo.steps.toml:15

fifo-altered.vcd: as far as the specification can do the same   (what changed; a: every variable)

   1  it starts  fifo-altered.vcd at 5 ns
      out   0
      held  []

   2  Push(17)  fifo-altered.vcd at 15 ns  Fifo.tla:11
      held  [] → [17]

   3  Push(18)  fifo-altered.vcd at 25 ns  Fifo.tla:11
      held  [17] → [17, 18]

   4  Pop  fifo-altered.vcd at 35 ns  Fifo.tla:12
      out   0 → 17
      held  [17, 18] → [18]

   5  Both(19)  fifo-altered.vcd at 55 ns  Fifo.tla:13
      out      17 → 18
      held[1]  18 → 19

   6  Push(20)  fifo-altered.vcd at 65 ns  Fifo.tla:11
      held  [19] → [19, 20]

   7  Pop  fifo-altered.vcd at 75 ns  Fifo.tla:12
      out   18 → 19
      held  [19, 20] → [20]

      out = 20 does not hold after it
      recorded: rst=0 push=0 pop=1
)");
    check("tlc-hidden: its tab", tab("tlc-hidden"), R"(Bank.tla: clerks.log fits: all 2 steps
TLC, every state · 6 lines, 2 of them steps

▸ ✓ clerks.log  recorded run  fits: all 2 steps  clerks.log:1

clerks.log: the run of the specification that does the same   (what changed; a: every variable)

   1  it starts  clerks.log:1, 2026-12-24T09:00:00.100Z
      seen     {ann → 0, bob → 0}
      balance  100
      step     {ann → look, bob → look}

   2  Look("ann")  clerks.log:2, 2026-12-24T09:00:01.250Z  Bank.tla:25
      seen[ann]  0 → 100
      step[ann]  look → take

   3  \E c \in Clerks : Take(c)  not recorded
      balance    100 → 20
      step[ann]  take → done

   4  Look("bob")  clerks.log:5, 2026-12-24T09:00:03.500Z  Bank.tla:25
      seen[bob]  0 → 20
      step[bob]  look → take
)");
    check("alloy-altered: its tab", tab("alloy-altered"), R"(bank.als: clerks.log does not fit at line 6, after 3 steps that do: the specification cannot do take[bob] here
Alloy, every run of its sizes · 6 lines, 4 of them steps

▸ ✗ clerks.log  recorded run  does not fit at line 6, after 3 steps that do  clerks.log:6

clerks.log: as far as the specification can do the same   (what changed; a: every variable)

   1  it starts  clerks.log:1, 2026-12-24T09:00:00.100Z
      ann    Clerk0
      bob    Clerk1
      holds  {Account → {Money0, Money1, Money2}}
      at     {Clerk0 → Look, Clerk1 → Look}
      seen   {Clerk0 → {}, Clerk1 → {}}

   2  look[ann]  clerks.log:2, 2026-12-24T09:00:01.250Z  bank.als:12
      at[Clerk0]    Look → Take
      seen[Clerk0]  gains Money0, Money1, Money2

   3  take[ann]  clerks.log:4, 2026-12-24T09:00:02.000Z  bank.als:18
      holds[Account]  loses Money0, Money1, Money2
      at[Clerk0]      Take → Done

   4  look[bob]  clerks.log:5, 2026-12-24T09:00:03.500Z  bank.als:12
      at[Clerk1]  Look → Take

   ✗  take[bob]  clerks.log:6, 2026-12-24T09:00:04.750Z
      the specification cannot do take[bob] here
      recorded: INFO  desk 2: clerk bob takes, 20 left
      With larger sizes than its first command's (`scope` in the steps file) there may be a run that goes further
)");
    {
        const Played p = played("tlc-altered");
        check("the problem at the log's line", listed(spec_problems(p.report)), R"(clerks-altered.log:5: clerks-altered.log does not fit at line 5, after 2 steps that do: seen["bob"] = 100 does not hold after it)");
        const DiagramPage page = spec_page(p.report, 0, {"#400", "#f00", "#00f"});
        check("the run drawn, with what does not fit", page.diagrams.at(0).source, R"x(flowchart TD
    s1["1<br>seen = {ann → 0, bob → 0}<br>balance = 100<br>step = {ann → look, bob → look}"]
    s2["2<br>seen[ann] 0 → 100<br>step[ann] look → take"]
    s3["3<br>balance 100 → 20<br>step[ann] take → done"]
    s4["4<br>seen[bob] 0 → 20<br>step[bob] look → take"]
    s1 -->|"Look(#quot;ann#quot;)"| s2
    s2 -->|"Take(#quot;ann#quot;)"| s3
    s3 -->|"Look(#quot;bob#quot;)"| s4
    missed["clerks-altered.log:5, 2026-12-24T09:00:03.500Z<br>seen[#quot;bob#quot;] = 100 does not hold after it"]
    s4 -->|"recorded, and does not fit"| missed
    style missed fill:#400,stroke:#f00,stroke-width:2.5px
)x");
        check("each step at its line of the log", page.nodes.at(2).file + ":" + std::to_string(page.nodes[2].line) + ", " + page.nodes.back().id + " " + std::to_string(page.nodes.back().line), "/p/runs/clerks-altered.log:4, missed 5");
        check("and as a table", page.details, R"(# clerks\-altered\.log

does not fit at line 5\, after 2 steps that do

| State | Step | Recorded | seen | balance | step |
|---:|---|---|---|---|---|
| 1 | it starts | clerks\-altered\.log\:1\, 2026\-12\-24T09\:00\:00\.100Z | \{ann → 0\, bob → 0\} | 100 | \{ann → look\, bob → look\} |
| 2 | Look(\"ann\"\) | clerks\-altered\.log\:2\, 2026\-12\-24T09\:00\:01\.250Z | **\{ann → 100\, bob → 0\}** | 100 | **\{ann → take\, bob → look\}** |
| 3 | Take(\"ann\"\) | clerks\-altered\.log\:4\, 2026\-12\-24T09\:00\:02\.000Z | \{ann → 100\, bob → 0\} | **20** | **\{ann → done\, bob → look\}** |
| 4 | Look(\"bob\"\) | clerks\-altered\.log\:5\, 2026\-12\-24T09\:00\:03\.500Z | **\{ann → 100\, bob → 20\}** | 20 | **\{ann → done\, bob → take\}** |

clerks\-altered\.log\:5\, 2026\-12\-24T09\:00\:03\.500Z\: seen\[\"bob\"\] \= 100 does not hold after it.
)");
        check("the problem of a wave at its rule", listed(spec_problems(played("tlc-wave-altered").report)), "fifo.steps.toml:15: fifo-altered.vcd does not fit at 75 ns, after 5 steps that do: out = 20 does not hold after it");
    }
    {
        // What each checker is given: its own text first, and a part for each line of the run's.
        const Played q = played("quint-altered"), a = played("alloy-altered"), t = played("tlc-wave");
        const auto part_lines = [](const SpecQuestion& x) {
            size_t n = 0;
            for (const int p : x.part_of) n += p >= 0;
            return std::to_string(n) + " of the run's";
        };
        check("Quint's copy keeps the specification's lines", q.asked[0].input.starts_with(slurp("tests/specs/bank.qnt").substr(0, 800)) && q.asked[0].own > 40);
        check("with the run in it", part_lines(q.asked[0]), "14 of the run's");
        check("Alloy's too", a.asked[0].input.starts_with(slurp("tests/specs/bank.als")) && part_lines(a.asked[0]) != "0 of the run's");
        check("its sizes, with steps enough", a.asked[0].input.substr(a.asked[0].input.rfind("} for")), R"(} for 3 but exactly 2 Clerk, 7 steps
)");
        check("TLA+'s extends it", t.asked[0].input.substr(0, t.asked[0].input.find("VARIABLES")), R"(---- MODULE blit_run ----
EXTENDS Fifo, Integers
)");
        check("its constants are kept", t.asked[0].script.contains("Depth = 4") && t.asked[0].script.contains("Words <- Byte") && !t.asked[0].script.contains("NeverTooMany"));
    }

    if (failed) std::printf("%d checks failed\n", failed);
    return failed != 0;
}

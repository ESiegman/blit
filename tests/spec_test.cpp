// The specifications' checkers read (spec.hpp): each played back from what
// it said of the samples in tests/specs, all of which have the same bug (two
// clerks who both look at the account before either takes the money), into
// the one report; their errors in a text; their values; the report's tab and
// its diagram; which checkers a machine has.
//
//   blit_spec_test                                       the tests
//   blit_spec_test script ID WAY RUN READ FILE [CONFIG]  the script that asks a checker (WAY
//       "look": for a file's errors), for a recording: piped to sh, into tests/specs/said
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>

#include "spec.hpp"
#include "strutil.hpp"
#include "viewtext.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void check(const std::string& what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }

static const SpecChecker& checker(std::string_view id) {
    for (const SpecChecker& c : spec_checkers())
        if (c.id == id) return c;
    std::abort();
}

static std::string slurp(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

// (The recordings are of the samples in /p.)
static SpecAsk asked(const std::string& file, const std::string& config, const std::string& way) {
    SpecAsk a;
    a.run = "RUN", a.read = "READ", a.way = way;
    a.file = "/p/" + file, a.text = slurp("tests/specs/" + file);
    if (!config.empty()) a.config = "/p/" + config, a.config_text = slurp("tests/specs/" + config);
    return a;
}

static SpecReport played(const std::string& id, const std::string& way, const std::string& file, const std::string& config, const std::string& said, bool ran = true) {
    const SpecAsk a = asked(file, config, way);
    check(said + ": the sample is there", !a.text.empty());
    SpecReport r;
    std::string why;
    check(said + ": it was checked", checker(id).report(a, slurp("tests/specs/said/" + said + ".txt"), &r, &why) == ran);
    if (ran) check(said + ": and nothing kept it from that", why, "");
    r.file = a.file, r.way = way;
    return r;
}

static std::string verdict(const SpecProperty& p) {
    static const char* const kWords[] = {"open", "holds", "BROKEN", "shown", "none"};
    return p.name + " " + kWords[p.verdict] + (spec_failed(p) != (p.verdict == SpecProperty::kBroken) ? "!" : "") + (p.at.line ? ":" + std::to_string(p.at.line) : "");
}
static std::string verdicts(const SpecReport& r) {
    std::string s;
    for (const SpecProperty& p : r.properties) s += (s.empty() ? "" : ", ") + verdict(p);
    return s;
}
// A run in short: "Look(ann):20 seen[ann] 0>100; ...".
static std::string steps(const SpecTrace& t) {
    std::string s;
    for (size_t i = 1; i < t.states.size(); ++i) {
        s += (s.empty() ? "" : "; ") + t.states[i].action + (t.states[i].at.line ? ":" + std::to_string(t.states[i].at.line) : "");
        for (const SpecChange& c : spec_changes(t.states[i - 1], t.states[i])) s += " " + c.what + (c.was.empty() ? " " : " " + c.was + ">") + c.now;
    }
    if (t.back >= 0) s += "; back to " + std::to_string(t.back);
    return t.stays ? s + "; stays" : s;
}
static std::string first_state(const SpecTrace& t) {
    std::string s;
    for (const SpecPart& v : t.states.at(0).vars) s += (s.empty() ? "" : ", ") + v.name + "=" + spec_text(v.value);
    return s;
}
static std::string listed(const std::vector<BuildProblem>& found) {
    std::string s;
    for (const BuildProblem& p : found) s += (s.empty() ? "" : "\n") + p.path + ":" + std::to_string(p.line) + ":" + std::to_string(p.col) + (p.severity == 1 ? " " : " (warning) ") + p.message;
    return s;
}
static std::vector<BuildProblem> looked(const std::string& id, const std::string& file) {
    std::string name = file;
    std::ranges::replace(name, '/', '-');
    const std::string said = slurp("tests/specs/said/look-" + id + "-" + name + ".txt");
    check(file + " was read by " + id, !said.empty());
    return checker(id).faults(asked(file, "", ""), spec_plain(spec_parts(said)["said"]));
}

static std::string shown(const SpecReport& r, int chosen, bool all) {
    ViewText t;
    std::vector<SpecRow> rows;
    spec_view(&t, &rows, r, chosen, all);
    check("a row for each line of the tab", static_cast<size_t>(std::ranges::count(t.text, '\n')) == rows.size());
    return t.text;
}

int main(int argc, char** argv) {
    if (argc > 6 && std::string_view(argv[1]) == "script") {
        SpecAsk a;
        a.way = argv[3], a.run = argv[4], a.read = argv[5], a.file = argv[6], a.text = slurp(a.file);
        if (argc > 7) a.config = argv[7], a.config_text = slurp(a.config);
        const SpecChecker& c = checker(argv[2]);
        std::printf("%s", (a.way == "look" ? c.look(a) : c.check(a)).c_str());
        return 0;
    }

    // ---- the bug, found in each language, by each checker

    {
        const SpecReport r = played("tlc", "check", "Bank.tla", "Bank.cfg", "tlc-bank");
        check("TLC finds the bug", verdicts(r), "NeverBelowZero BROKEN:41");
        check("in these steps", steps(r.traces.at(0)), "Look:26 seen[ann] 0>100 step[ann] look>take; Look:26 seen[bob] 0>100 step[bob] look>take; Take:32 balance 100>20 step[ann] take>done; Take:32 balance 20>-60 step[bob] take>done");
        check("from this state", first_state(r.traces.at(0)), "seen={ann → 0, bob → 0}, balance=100, step={ann → look, bob → look}");
        check("its states counted", r.counted, "13 distinct states");
        check("its tab", shown(r, 0, false), R"(Bank.tla: NeverBelowZero is broken by a run of 5 states
TLC, check · 13 distinct states

▸ ✗ NeverBelowZero  invariant       is broken by a run of 5 states  Bank.tla:41

NeverBelowZero: a run that breaks it   (what changed; a: every variable)

   1  it starts
      seen     {ann → 0, bob → 0}
      balance  100
      step     {ann → look, bob → look}

   2  Look  Bank.tla:26
      seen[ann]  0 → 100
      step[ann]  look → take

   3  Look  Bank.tla:26
      seen[bob]  0 → 100
      step[bob]  look → take

   4  Take  Bank.tla:32
      balance    100 → 20
      step[ann]  take → done

   5  Take  Bank.tla:32
      balance    20 → -60
      step[bob]  take → done
)");
        check("and with every variable", shown(r, 0, true), R"(Bank.tla: NeverBelowZero is broken by a run of 5 states
TLC, check · 13 distinct states

▸ ✗ NeverBelowZero  invariant       is broken by a run of 5 states  Bank.tla:41

NeverBelowZero: a run that breaks it   (every variable; a: only what changed)

   1  it starts
      seen     {ann → 0, bob → 0}
      balance  100
      step     {ann → look, bob → look}

   2  Look  Bank.tla:26
      seen     {ann → 100, bob → 0}
      balance  100
      step     {ann → take, bob → look}

   3  Look  Bank.tla:26
      seen     {ann → 100, bob → 100}
      balance  100
      step     {ann → take, bob → take}

   4  Take  Bank.tla:32
      seen     {ann → 100, bob → 100}
      balance  20
      step     {ann → done, bob → take}

   5  Take  Bank.tla:32
      seen     {ann → 100, bob → 100}
      balance  -60
      step     {ann → done, bob → done}
)");
    }
    for (const char* said : {"tlc-live", "tlc18-live"}) {  // (1.7.4, 1.8.0)
        const SpecReport r = played("tlc", "check", "Bank.tla", "Live.cfg", said);
        check("TLC finds that they need never finish", verdicts(r), "Finishes BROKEN:42");
        check("as nothing makes them", steps(r.traces.at(0)), std::string_view(said) == "tlc-live" ? "Look:26 seen[ann] 0>100 step[ann] look>take; Look:26 seen[bob] 0>100 step[bob] look>take; Take:32 balance 100>20 step[ann] take>done; stays"
                                                                                              : "Look(bob):26 seen[bob] 0>100 step[bob] look>take; Take(bob):32 balance 100>20 step[bob] take>done; Look(ann):26 seen[ann] 0>20 step[ann] look>take; stays");
    }
    {
        const SpecReport r = played("tlc", "check", "Bank.tla", "Dead.cfg", "tlc-dead");
        check("TLC finds where nothing can go on", verdicts(r), "Deadlock BROKEN");
        check("after these steps", steps(r.traces.at(0)), "Look:26 seen[bob] 0>100 step[bob] look>take; Look:26 seen[ann] 0>100 step[ann] look>take; Take:32 balance 100>20 step[ann] take>done; Take:32 balance 20>-60 step[bob] take>done");
        const SpecReport s = played("tlc", "simulate", "Bank.tla", "Bank.cfg", "tlc-random");
        check("TLC's random runs find the bug", verdicts(s), "NeverBelowZero BROKEN:41");
    }
    {
        const SpecReport r = played("apalache", "check", "Bank.tla", "Bank.cfg", "apalache-bank");
        check("Apalache finds the bug", verdicts(r), "NeverBelowZero BROKEN:41");
        check("in these steps", steps(r.traces.at(0)), " seen[bob] 0>100 step[bob] look>take;  seen[ann] 0>100 step[ann] look>take;  balance 100>20 step[ann] take>done;  balance 20>-60 step[bob] take>done");
    }
    {
        const SpecReport r = played("quint", "run", "bank.qnt", "", "quint-run");
        check("Quint's random runs find the bug", verdicts(r), "neverBelowZero BROKEN:38");
        check("in these steps", steps(r.traces.at(0)), "look(ann):19 phase[ann] Look>Take seen[ann] 0>100; look(bob):19 phase[bob] Look>Take seen[bob] 0>100; take(ann):26 balance 100>20 phase[ann] Take>Done; take(bob):26 balance 20>-60 phase[bob] Take>Done");
        check("from this state", first_state(r.traces.at(0)), "balance=100, phase={ann → Look, bob → Look}, seen={ann → 0, bob → 0}");
        const SpecReport v = played("quint", "verify", "bank.qnt", "", "quint-verify");
        check("Quint and Apalache find it", verdicts(v), "neverBelowZero BROKEN:38");
        check("in these steps", steps(v.traces.at(0)), " seen[bob] 0>100 phase[bob] Look>Take;  seen[ann] 0>100 phase[ann] Look>Take;  balance 100>20 phase[bob] Take>Done;  balance 20>-60 phase[ann] Take>Done");
        const SpecReport t = played("quint", "test", "bank.qnt", "", "quint-test");
        check("Quint's tests", verdicts(t), "oneClerkTest holds:40, bothTest BROKEN:41");
        check("the failed one's run", steps(t.traces.at(0)), " phase[ann] Look>Take seen[ann] 0>100;  phase[bob] Look>Take seen[bob] 0>100;  balance 100>20 phase[ann] Take>Done;  balance 20>-60 phase[bob] Take>Done");
        check("their tab", shown(t, 1, false), R"(bank.qnt: bothTest fails by a run of 5 states: Expect condition does not hold true
Quint, test

  ✓ oneClerkTest  test            passes  bank.qnt:40
▸ ✗ bothTest      test            fails by a run of 5 states: Expect condition does not hold true  bank.qnt:41

bothTest: a run that breaks it   (what changed; a: every variable)

   1  it starts
      balance  100
      phase    {ann → Look, bob → Look}
      seen     {ann → 0, bob → 0}

   2  a step
      phase[ann]  Look → Take
      seen[ann]   0 → 100

   3  a step
      phase[bob]  Look → Take
      seen[bob]   0 → 100

   4  a step
      balance     100 → 20
      phase[ann]  Take → Done

   5  a step
      balance     20 → -60
      phase[bob]  Take → Done
)");
    }
    {
        const SpecReport r = played("alloy", "check", "bank.als", "", "alloy-bank");
        check("Alloy finds the bug", verdicts(r), "TakenOnce BROKEN:31, run { eventually Clerk.at = Done } for 3 shown:32");
        check("in these steps", steps(r.traces.at(0)), " at[Clerk0] Look>Take seen[Clerk0] gains Money;  at[Clerk1] Look>Take seen[Clerk1] gains Money;  holds[Account] loses Money at[Clerk1] Take>Done;  at[Clerk0] Take>Done; stays");
        check("from this state", first_state(r.traces.at(0)), "a=Clerk1, b=Clerk0, holds={Account → {Money}}, at={Clerk0 → Look, Clerk1 → Look}, seen={Clerk0 → {}, Clerk1 → {}}");
        check("its tab", shown(r, 0, false), R"(bank.als: TakenOnce is broken by a run of 5 states
Alloy, check

▸ ✗ TakenOnce                                 assertion       is broken by a run of 5 states  bank.als:31
  ✓ run { eventually Clerk.at = Done } for 3  example         found one  bank.als:32

TakenOnce: a case against it   (what changed; a: every variable)

   1  it starts
      a      Clerk1
      b      Clerk0
      holds  {Account → {Money}}
      at     {Clerk0 → Look, Clerk1 → Look}
      seen   {Clerk0 → {}, Clerk1 → {}}

   2  a step
      at[Clerk0]    Look → Take
      seen[Clerk0]  gains Money

   3  a step
      at[Clerk1]    Look → Take
      seen[Clerk1]  gains Money

   4  a step
      holds[Account]  loses Money
      at[Clerk1]      Take → Done

   5  a step
      at[Clerk0]  Take → Done

      and there it stays, for ever
)");
        const SpecReport o = played("alloy", "check", "others.als", "", "alloy-others");
        check("Alloy's other commands", verdicts(o), "c1 BROKEN:9, Ok BROKEN:10, Off BROKEN:11, run { some A and no A } for 2 none:12, show shown:13, few shown!:15");
        check("their tab", shown(o, 2, false), R"(others.als: 4 of 6 do not come out as they should
Alloy, check

  ✗ c1                             assertion       is broken  others.als:9
  ✗ Ok                             assertion       is broken: the command expects none  others.als:10
▸ ✗ Off                            assertion       is broken  others.als:11
  ✓ run { some A and no A } for 2  example         found none: the facts rule it out, or it needs larger sizes  others.als:12
  ✓ show                           example         found one  others.als:13
  ✗ few                            example         found one: the command expects none  others.als:15

Off: a case against it

   1  what was found
      r     {A0 → {A0 → A0, A0 → A1}, A1 → {A0 → A1}}
      nxt   {A0 → {}, A1 → {}}
      On    {On}
      Root  {A1}

      and there it stays, for ever
)");
        check("a loop", steps(o.traces.at(0)), "; stays");
        const SpecColours c{"#400000", "#ff0000", "#0000ff"};
        const DiagramPage p = spec_page(r, 0, c);
        check("diagrams: the run, and each state's things", p.diagrams.size() == r.traces[0].states.size() + 1);
        check("the run drawn", p.diagrams.at(0).source, R"(flowchart TD
    s1["1<br>a = Clerk1<br>b = Clerk0<br>holds = {Account → {Money}}<br>at = {Clerk0 → Look, Clerk1 → Look}<br>seen = {Clerk0 → {}, Clerk1 → {}}"]
    s2["2<br>at[Clerk0] Look → Take<br>seen[Clerk0] gains Money"]
    s3["3<br>at[Clerk1] Look → Take<br>seen[Clerk1] gains Money"]
    s4["4<br>holds[Account] loses Money<br>at[Clerk1] Take → Done"]
    s5["5<br>at[Clerk0] Take → Done"]
    s1 --> s2
    s2 --> s3
    s3 --> s4
    s4 --> s5
    s5 -->|"stays, for ever"| s5
    linkStyle 4 stroke:#ff0000,stroke-width:2.5px
    style s5 fill:#400000,stroke:#ff0000,stroke-width:2.5px
)");
        check("a state drawn", p.diagrams.at(2).source, R"(flowchart LR
    a0["Money"]
    a1["Account"]
    a2["Clerk0<br>at = Take<br>b"]
    a3["Clerk1<br>at = Look<br>a"]
    a1 -->|"holds"| a0
    a2 -->|"seen"| a0
    style a2 stroke:#0000ff,stroke-width:2.5px
    linkStyle 1 stroke:#0000ff,stroke-width:2.5px
)");
        check("a state's own drawing gone into", p.nodes.at(1).into == 2);
        check("the page", p.details, R"(# TakenOnce

is broken by a run of 5 states

| State | Step | a | b | holds | at | seen |
|---:|---|---|---|---|---|---|
| 1 | it starts | Clerk1 | Clerk0 | \{Account → \{Money\}\} | \{Clerk0 → Look\, Clerk1 → Look\} | \{Clerk0 → \{\}\, Clerk1 → \{\}\} |
| 2 | a step | Clerk1 | Clerk0 | \{Account → \{Money\}\} | **\{Clerk0 → Take\, Clerk1 → Look\}** | **\{Clerk0 → \{Money\}\, Clerk1 → \{\}\}** |
| 3 | a step | Clerk1 | Clerk0 | \{Account → \{Money\}\} | **\{Clerk0 → Take\, Clerk1 → Take\}** | **\{Clerk0 → \{Money\}\, Clerk1 → \{Money\}\}** |
| 4 | a step | Clerk1 | Clerk0 | **\{Account → \{\}\}** | **\{Clerk0 → Take\, Clerk1 → Done\}** | \{Clerk0 → \{Money\}\, Clerk1 → \{Money\}\} |
| 5 | a step | Clerk1 | Clerk0 | \{Account → \{\}\} | **\{Clerk0 → Done\, Clerk1 → Done\}** | \{Clerk0 → \{Money\}\, Clerk1 → \{Money\}\} |

After the last state, there it stays, for ever.
)");
    }

    // ---- errors in a text

    struct Wrong {
        const char *id, *file, *want;
    };
    for (const auto& [id, file, want] : {Wrong{"tlc", "wrong/Parse.tla", R"(/p/wrong/Parse.tla:4:15 Was expecting "==== or more Module body" Encountered "1" at line 4, column 15 and token "=")"},
                                         Wrong{"tlc", "wrong/Unknown.tla", "/p/wrong/Unknown.tla:4:13 Unknown operator: `first'."},
                                         Wrong{"apalache", "wrong/Parse.tla", "/p/wrong/Parse.tla:1:0 This does not parse: Apalache does not say where, and TLC does"},
                                         Wrong{"apalache", "wrong/Unknown.tla", "/p/wrong/Unknown.tla:4:13 Unknown operator: `first'."},
                                         Wrong{"quint", "wrong/parse.qnt", "/p/wrong/parse.qnt:3:23 extraneous input ']' expecting {'{', 'val', 'pure', '[', 'def', 'action', 'run', 'temporal', 'nondet', 'all', 'any', 'if', '_', STRING, BOOL, INT, 'and', 'or', 'iff', 'implies', 'leadsTo', 'match', '-', '(', 'Set', 'List', 'import', 'export', 'from', 'as', 'invariant', 'observation', LOW_ID, CAP_ID}"},
                                         Wrong{"quint", "wrong/unknown.qnt", "/p/wrong/unknown.qnt:3:22 Name 'first' not found"},
                                         Wrong{"alloy", "wrong/parse.als", "/p/wrong/parse.als:2:15 There are 38 possible tokens that can appear here: ! # ( * @ Int NAME NUMBER STRING String ^ after all always before disj eventually fun historically iden int let lone no none once one pred seq set some steps sum this univ { } ~"},
                                         Wrong{"alloy", "wrong/unknown.als", R"(/p/wrong/unknown.als:3:15 The name "g" cannot be found.)"},
                                         Wrong{"alloy", "wrong/doubtful.als", "/p/wrong/doubtful.als:3:14 (warning) & is irrelevant because the two subexpressions are always disjoint. Left type = {this/A} Right type = {this/B}"}})
        check(std::string(id) + " on " + file, listed(looked(id, file)), want);
    for (const auto& [id, file] : {std::pair("tlc", "Bank.tla"), {"quint", "bank.qnt"}, {"alloy", "bank.als"}}) check(std::string(id) + " has nothing against " + file, listed(looked(id, file)), "");

    // ---- what they are asked

    {
        SpecAsk a = asked("bank.qnt", "", "run");
        const auto has = [](const std::string& s, std::string_view what) { return s.find(what) != std::string::npos; };
        check("Quint checks its own invariants", !has(kSpecQuint.check(a), "--invariants") && has(kSpecQuint.check(a), "RUN run /p/bank.qnt"));
        a.names = {"fine"};
        check("or the one chosen", has(kSpecQuint.check(a), "--invariants fine"));
        a.text = "module one {\n}\nmodule two {\n}\n";
        check("the last module, where none has the file's name", has(kSpecQuint.check(a), "--main=two"));
        a.file = "/p/it's/bank.qnt";
        check("a name with a quote", has(kSpecQuint.check(a), "'/p/it'\\''s/bank.qnt'"));
        const SpecAsk t = asked("Bank.tla", "Live.cfg", "check");
        check("TLC reads the configuration in front", has(kSpecTlc.check(t), "-config /p/Live.cfg"));
        check("and keeps its states out of the folder", has(kSpecTlc.check(t), "-metadir \"$d\"/states"));
        check("Apalache reads it too", has(kSpecApalache.check(t), "--config=/p/Live.cfg"));
    }

    // ---- what keeps one from checking

    {
        SpecReport r;
        std::string why;
        check("a checker that ends early", !kSpecTlc.report(asked("Bank.tla", "Bank.cfg", "check"), "\n=== blit spec said\nError: Could not find or load main class tlc2.TLC\n", &r, &why));
        check("says why", why, "Error: Could not find or load main class tlc2.TLC");
        for (const SpecChecker& c : spec_checkers()) {
            SpecReport none;
            why.clear();
            check(std::string(c.name) + " that says nothing", !c.report(asked(c.language == std::string("quint") ? "bank.qnt" : c.language == std::string("alloy") ? "bank.als" : "Bank.tla", "", "check"), "", &none, &why) && !why.empty());
        }
        SpecReport wrong;
        why.clear();
        check("a module with an error is not checked", !kSpecTlc.report(asked("wrong/Unknown.tla", "", "check"), slurp("tests/specs/said/look-tlc-wrong-Unknown.tla.txt"), &wrong, &why));
        wrong.file = "/p/wrong/Unknown.tla";
        check("and the error says it", spec_headline(wrong), "Unknown.tla was not checked: 1 error in its text");
        check("the error as a problem", listed(spec_problems(wrong)), "/p/wrong/Unknown.tla:4:13 Unknown operator: `first'.");
    }

    // ---- values

    for (const auto& [text, want] : {std::pair("1", "1"), {"\"look\"", "look"}, {"\"two words\"", R"("two words")"}, {"TRUE", "true"}, {"-3", "-3"}, {"<<1, <<>>, {}>>", "[1, [], {}]"}, {"{1, {2}}", "{1, {2}}"},
                                     {"[a |-> 1, b |-> [c |-> \"x\"]]", "{a → 1, b → {c → x}}"}, {"(1 :> \"a\" @@ <<1, 2>> :> {3})", "{1 → a, [1, 2] → {3}}"}, {"[ann |-> 0,\n  bob |-> 1]", "{ann → 0, bob → 1}"}, {"1..3", "1..3"}, {"SUBSET {1, 2} \\ {{}}", R"(SUBSET {1, 2} \ {{}})"}})
        check(std::string("the value ") + text, spec_text(tla_value(text)), want);
    {
        SpecTrace t;
        check("a trace read", spec_itf(R"({"vars":["m::x","y","z"],"states":[{"m::x":{"#bigint":"12"},"y":{"#set":[1,{"#tup":["a",true]}]},"z":{"tag":"Some","value":{"n":1}}},)"
                                       R"({"m::x":13,"y":{"#set":[{"#tup":["a",true]}]},"z":{"tag":"None","value":{"#tup":[]}}}],"loop":0})", &t));
        check("its first state", first_state(t), "x=12, y={1, [a, true]}, z=Some({n: 1})");
        check("what it does next", steps(t), " x 12>13 y loses 1 z Some({n: 1})>None; back to 0");
        check("what is no trace", !spec_itf("{}", &t) && !spec_itf("nothing", &t));
    }
    {
        SpecState a, b;
        a.vars = {{"m", tla_value("[p |-> 1, q |-> <<1, 2>>]")}, {"s", tla_value("{1, 2}")}, {"l", tla_value("<<1>>")}, {"same", tla_value("{1, 2}")}};
        b.vars = {{"m", tla_value("[q |-> <<1, 3>>, r |-> 5]")}, {"s", tla_value("{2, 3}")}, {"l", tla_value("<<1, 2>>")}, {"same", tla_value("{2, 1}")}, {"new", tla_value("0")}};
        std::string s;
        for (const SpecChange& c : spec_changes(a, b)) s += c.what + " " + c.was + ">" + c.now + "\n";
        check("changes of every kind", s, R"(m[p] 1>gone
m[q][2] 2>3
m[r] >is 5
s >gains 3, loses 1
l [1]>[1, 2]
new >is 0
)");
    }

    // ---- what a specification defines

    {
        const auto defined = [](std::string_view text) {
            std::string s;
            for (const SpecDefined& d : quint_defined(text)) s += (s.empty() ? "" : " ") + d.name + ":" + std::to_string(d.line) + (d.sure ? "" : "?") + (d.kind == SpecProperty::kTest ? "t" : "");
            return s;
        };
        check("Quint's own invariants", defined(slurp("tests/specs/bank.qnt")), "neverBelowZero:38 oneClerkTest:40t bothTest:41t");
        check("else the values there are", defined("module m {\n  /* val no = 1\n  */\n  // val no = 1\n  val fine = x > 0\n  def f(x) = {\n    val inner = 1\n    inner\n  }\n  val more: bool = true\n  run aTest = init\n  run b = init\n}\n"), "fine:5? more:10? aTest:11t b:12?t");
        std::string s;
        for (const SpecDefined& d : tlc_config_read("SPECIFICATION Spec \\* INVARIANT No\nINVARIANTS\n  A B\n(* PROPERTY No *)\nPROPERTY C\nCHECK_DEADLOCK FALSE\n"))
            s += d.name + ":" + std::to_string(d.line) + (d.kind == SpecProperty::kTemporal ? "t " : " ");
        check("a configuration's", s, "A:3 B:3 C:5t ");
        check("a first configuration", tlc_config_first(slurp("tests/specs/Bank.tla")), R"(SPECIFICATION Spec
\* Give it a value: a number, a set {a, b}, or a name of its own.
CONSTANT Clerks = Clerks
\* What must be true in every state, by its name in the module:
\* INVARIANT TypeOK
)");
        check("one for a module with invariants and no Spec", tlc_config_first("---- MODULE M ----\nVARIABLE x\nInit == x = 0\nNext == x' = x\nTypeOK == x = 0\n====\n"), R"(INIT Init
NEXT Next
INVARIANT TypeOK
)");
        check("none for a module with nothing to run", tlc_config_first("---- MODULE M ----\nF(x) == x\n====\n"), "");
    }

    // ---- the checkers a machine has

    {
        const std::map<std::string, SpecTool> t = spec_found("run quint /opt/a b/quint\nrun tlc /usr/bin/tlc\nread tlc /usr/bin/tlasany\njar alloy /j/org.alloytools.alloy.dist.jar\nrun other /x\n");
        check("found", t.size() == 3);
        check("one with a space in its path", t.at("quint").run, "'/opt/a b/quint'");
        check("one with a reader of its own", t.at("tlc").run + " " + t.at("tlc").read, "/usr/bin/tlc /usr/bin/tlasany");
        check("a Java program", t.at("alloy").run, "java -jar /j/org.alloytools.alloy.dist.jar");
        const std::map<std::string, SpecTool> j = spec_found("jar tlc /j/tla2tools.jar\n");
        check("another", j.at("tlc").run + " | " + j.at("tlc").read, "java -XX:+UseParallelGC -cp /j/tla2tools.jar tlc2.TLC | java -cp /j/tla2tools.jar tla2sany.SANY");
        check("none", spec_missing("tlaplus", ""), "Neither TLC nor Apalache was found on this machine. Install TLC (https://github.com/tlaplus/tlaplus/releases (tla2tools.jar), run by Java), or Apalache (https://apalache-mc.org), and name its folder in blit.opt.spec.path if it is not on PATH");
        check("none on another machine", spec_missing("quint", "box"), "Quint was not found on box. Install Quint (https://quint-lang.org), and name its folder in blit.opt.spec.path if it is not on PATH");
    }

    // ---- a long run

    {
        SpecReport r;
        r.file = "/p/M.tla", r.checker = "TLC", r.properties.push_back({.name = "P|x", .kind = SpecProperty::kTemporal, .verdict = SpecProperty::kBroken, .said = {}, .at = {{}, 3, 1}, .trace = 0});
        SpecTrace t;
        for (int i = 0; i < 300; ++i) t.states.push_back({.action = i ? "Go(\"a|b\")" : "", .at = {"/p/Other.tla", 7, 1}, .vars = {{"n", {SpecValue::kPlain, std::to_string(i), {}}}}, .atoms = {}, .links = {}});
        t.back = 250;
        r.traces.push_back(t);
        const DiagramPage p = spec_page(r, 0, {"#400000", "#ff0000", "#0000ff"});
        check("the end of a long run is drawn", p.nodes.size() == 120 && p.nodes[0].id == "s181" && p.nodes[0].file == "/p/Other.tla" && p.nodes[0].line == 7);
        check("with where it goes on from", p.diagrams.at(0).source.find("s300 -->|\"again, for ever\"| s251\n") != std::string::npos);
        check("and the whole in the table", static_cast<size_t>(std::ranges::count(p.details, '\n')) > 300);
        check("nothing drawn where there is no run", spec_page(r, 1, {"", "", ""}).diagrams.empty());
        check("its problem", listed(spec_problems(r)), "/p/M.tla:3:1 P|x is broken by a run of 300 states");
    }

    return failed ? std::printf("%d failed\n", failed), 1 : std::printf("all passed\n"), failed != 0;
}

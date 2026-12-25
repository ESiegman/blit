// A state diagram run and checked (statemachine.hpp): a UART receiver
// stepped through a byte, its states nothing reaches and the events one
// has no transition on; guards that leave a case out; composite states,
// regions, choices, forks and joins; the same machine edited; an HDL
// design's, whose arrows are conditions; and each state it lights by the
// name the drawing knows it by.
#include <cstdio>
#include <string>

#include "diagramtab.hpp"
#include "statemachine.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    got:  %s\n    want: %s\n", what, got.c_str(), want.c_str());
    ++failed;
}

static StateMachine machine(const std::string& src, SmLabels labels = SmLabels::kEvents) {
    StateMachine m;
    std::string err;
    if (!statemachine_read(src, &m, &err, labels)) check("reads", err, "");
    return m;
}

static std::string offered(const StateMachine& m, const SmPlace& p) {
    std::string out;
    for (const SmStep& s : statemachine_steps(m, p)) {
        out += (out.empty() ? "" : "; ") + s.label + " >";
        for (const int k : s.edges) out += " " + m.states[static_cast<size_t>(m.edges[static_cast<size_t>(k)].to)].name;
    }
    return out;
}

static std::string found(const StateMachine& m) {
    std::string out;
    for (const SmFinding& f : statemachine_check(m)) out += (out.empty() ? "" : "; ") + std::to_string(f.line) + " " + f.text;
    return out;
}

// Events sent from the start: where that is, else why not.
static std::string sent(const StateMachine& m, const std::string& events) {
    SmRun run = statemachine_run(m);
    std::string err;
    return statemachine_send(m, &run, events, &err) ? statemachine_where(m, run.places.back()) : err;
}

static const char* const kUart = R"(stateDiagram-v2
    [*] --> IDLE
    IDLE --> START : rx_low
    START --> DATA : tick [rx == 0] / bits = 0
    START --> IDLE : tick [rx == 1]
    DATA --> DATA : tick [bits < 8] / shift
    DATA --> STOP : tick [bits == 8]
    STOP --> IDLE : tick [rx == 1] / done
    STOP --> BREAK : tick [rx == 0]
    BREAK --> IDLE : rx_high
    PARITY --> STOP : tick
    %% ignore START, DATA, STOP, BREAK: rx_low
    %% ignore IDLE, START, DATA, STOP: rx_high
    %% ignore IDLE: tick
)";

int main() {
    const StateMachine uart = machine(kUart);
    check("its states", std::to_string(uart.states.size()) + " " + std::to_string(uart.edges.size()), "6 10");
    check("a label read", uart.edges[3].text() + " | " + uart.edges[3].events[0] + " | " + uart.edges[3].guard, "tick [rx == 1] | tick | rx == 1");
    check("its events", [&] { std::string s; for (const std::string& e : uart.events()) s += e + " "; return s; }(), "rx_low tick rx_high ");
    check("the start", statemachine_where(uart, statemachine_start(uart)), "IDLE");
    check("what it takes there", offered(uart, statemachine_start(uart)), "rx_low > START");
    check("a byte", sent(uart, "rx_low, tick [rx==0], tick [bits < 8]*8, tick [bits == 8], tick [rx == 1]"), "IDLE");
    check("a step by its number", sent(uart, "1, 1, 2"), "STOP");
    check("two ways", sent(uart, "rx_low, tick"), "START takes tick 2 ways: tick [rx == 0], tick [rx == 1] (after 1 event)");
    check("no transition", sent(uart, "rx_low, stop"), "START has no transition on stop (after 1 event)");
    check("one left out on purpose is passed over", sent(uart, "tick*3, rx_high, rx_low"), "START");
    check("what is wrong with it", found(uart), "11 PARITY is never reached; 6 DATA has no transition on tick when bits > 8; 9 BREAK has no transition on tick");

    // Guards.
    auto left = [](std::vector<std::string> g) { return statemachine_guards_left(g); };
    check("covered", left({"n < 7", "n >= 7"}) + left({"ok", "!ok"}) + left({"ok", "not ok"}) + left({"a", "else"}) + left({"x == A", "x != A"}) + left({"n < 7", "n > 6"}) + left({"b == 0", "b == 1"}) + left({"n < 3", "n == 3", "n > 3"}), "");
    check("equal left out", left({"n < 7", "n > 7"}), "n == 7");
    check("one only", left({"n < 7"}) + ", " + left({"n == 7"}) + ", " + left({"n >= 7"}) + ", " + left({"n > 7"}) + ", " + left({"n != 7"}) + ", " + left({"n <= 7"}), "n >= 7, n != 7, n < 7, n <= 7, n == 7, n > 7");
    check("between", left({"n < 3", "n > 5"}), "n == 3");
    check("a plain one", left({"ready"}) + ", " + left({"!ready"}), "not ready, ready");
    check("of different things", left({"a", "b"}), "none of them holds");

    // Two on the same event; no way out; no start.
    check("two at once", found(machine("stateDiagram-v2\n[*] --> A\nA --> B : go\nA --> C : go\nB --> A : back\nC --> A : back\n%% ignore A: back\n%% ignore B, C: go\n")), "4 A goes both to B and to C on go");
    check("stuck", found(machine("stateDiagram-v2\n[*] --> A\nA --> B : go\n")), "3 B has no way out, and is not marked as an end (B --> [*])");
    check("an end is not stuck", found(machine("stateDiagram-v2\n[*] --> A\nA --> [*] : go\n")), "");
    check("no start", found(machine("stateDiagram-v2\nA --> B : go\nB --> A : go\n")), "2 Nothing says where it starts ([*] --> a state): taken to be A");
    check("no events: none is missed", found(machine("stateDiagram-v2\n[*] --> A\nA --> B\nB --> A\n")), "");

    // Composite states: an inner transition before an outer one, the outer one leaving it all.
    const StateMachine rx = machine(R"(stateDiagram-v2
    [*] --> Off
    Off --> On : power
    On --> Off : power
    state On {
        [*] --> Idle
        Idle --> Busy : start
        Busy --> Idle : stop
        Busy --> Busy : power
        Broken --> Idle : stop
    }
)");
    check("into a composite: its start", sent(rx, "power"), "On.Idle");
    check("the outer state's transition", sent(rx, "power, power"), "Off");
    check("the inner one's first", sent(rx, "power, start, power"), "On.Busy");
    check("events of its own level", found(rx), "10 Broken is never reached; 6 Idle has no transition on stop; 7 Busy has no transition on start");

    // Regions: an event taken in each; one that leaves takes both.
    const std::string kTwo = R"(stateDiagram-v2
    [*] --> Run
    state Run {
        [*] --> TxIdle
        TxIdle --> TxBusy : go
        TxBusy --> TxIdle : tick
        --
        [*] --> RxIdle
        RxIdle --> RxBusy : tick
        RxBusy --> RxIdle : tick
    }
    Run --> Stopped : halt
    Stopped --> [*]
)";
    const StateMachine two = machine(kTwo);
    check("both begun", statemachine_where(two, statemachine_start(two)), "Run.TxIdle + Run.RxIdle");
    check("an event in both", sent(two, "go, tick"), "Run.TxIdle + Run.RxBusy");
    check("out of both", sent(two, "go, halt"), "Stopped");
    check("on to the end", sent(two, "halt, no event"), "the end");

    // A fork and a join; a choice.
    const StateMachine fork = machine(R"(stateDiagram-v2
    state f <<fork>>
    state j <<join>>
    [*] --> f
    f --> A
    f --> B
    A --> j : a
    B --> j : b
    j --> C
    state c <<choice>>
    C --> c : check
    c --> A : [n < 0]
    c --> D : [n > 0]
    D --> [*]
)");
    check("forked", statemachine_where(fork, statemachine_start(fork)), "A + B");
    check("waits at the join", sent(fork, "a"), "j (waiting for the others) + B");
    check("joined, whichever comes first", sent(fork, "b, a"), "C");
    check("at a choice", offered(fork, [&] { SmRun r = statemachine_run(fork); std::string e; (void)statemachine_send(fork, &r, "a, b, check", &e); return r.places.back(); }()), "[n < 0] > A; [n > 0] > D");
    check("a choice that leaves a case out", std::to_string(found(fork).find("c has no transition when n == 0") != std::string::npos), "1");

    // A run in the machine edited.
    SmRun run = statemachine_run(uart);
    std::string err;
    (void)statemachine_send(uart, &run, "rx_low, tick [rx == 0], tick [bits < 8]", &err);
    size_t lost = 0;
    std::string edited = kUart;
    edited.replace(edited.find("    START --> DATA"), 4, "    WAKE --> IDLE : go\n    ");
    SmRun again = statemachine_again(machine(edited), run.taken, &lost);
    check("edited elsewhere: where it was", statemachine_where(machine(edited), again.places.back()) + " " + std::to_string(lost), "DATA 0");
    edited.replace(edited.find("bits < 8"), 8, "bits < 9");
    again = statemachine_again(machine(edited), run.taken, &lost);
    check("a step gone: as far as it goes", std::to_string(again.taken.size()) + " " + std::to_string(lost), "2 1");

    // An HDL design's: conditions, each its own; a state held is not a gap.
    const StateMachine hdl = machine("stateDiagram-v2\n    [*] --> IDLE : rst\n    IDLE\n    GO\n    LOST\n    IDLE --> GO : start\n    GO --> IDLE : n == 3'd7\n    LOST --> IDLE : start\n", SmLabels::kConditions);
    check("its steps", offered(hdl, statemachine_start(hdl)), "[start] > GO");
    check("its state never reached, no more", found(hdl), "5 LOST is never reached");
    check("a condition typed", sent(hdl, "start, n == 3'd7"), "IDLE");

    // Statements that ; separates, as the drawing reads them; a character's code is not cut, nor a note.
    const StateMachine semi = machine("stateDiagram-v2\n[*] --> A; A --> B : go; B --> A : back#59; now\nnote right of A\n one; two\nend note\n");
    check("statements on one line", std::to_string(semi.states.size()) + " " + std::to_string(semi.edges.size()) + " " + sent(semi, "go"), "2 3 B");

    // Not one.
    StateMachine none;
    check("a flowchart is not one", std::to_string(statemachine_read("flowchart TD\nA-->B\n", &none, &err)) + err, "0not a state diagram (stateDiagram-v2)");
    std::string deep = "stateDiagram-v2\n";
    for (int k = 0; k < 40; ++k) deep += "state s" + std::to_string(k) + " {\n";
    check("too deep", std::to_string(statemachine_read(deep, &none, &err)), "0");
    const StateMachine loop = machine("stateDiagram-v2\nstate a <<fork>>\nstate b <<fork>>\n[*] --> a\na --> b\nb --> a\n");
    check("forks round and round end", std::to_string(statemachine_start(loop).in.size() < 9), "1");

    // Its page: drawn, the state lit by the drawing's own name for it (an end's too), a number on each arrow it can take.
    DiagramFont font;
    DiagramStyle st;
    st.font = &font, st.room = 1e6f;
    const SmColours c{"#010203", "#0a0b0c", "#0a0b0c", "#ff0000", "#ffff00"};
    run = statemachine_run(two);
    (void)statemachine_send(two, &run, "halt, no event", &err);
    auto lit = [&](const DiagramPage& p, size_t* badges) {
        Drawing d;
        std::string why;
        std::vector<DiagramPlaced> placed;
        if (!diagram_tab_draw(p, 0, -1, st, &d, &placed, &why)) check("draws", why, "");
        size_t n = 0;
        *badges = 0;
        for (const DiagramItem& it : d.items) {
            if (it.kind == DiagramItem::kShape && it.fill.a > 0 && std::abs(it.fill.r - 1 / 255.f) < 1e-3f && std::abs(it.fill.b - 3 / 255.f) < 1e-3f) ++n;
            if (it.kind == DiagramItem::kText && it.bold && it.text.size() == 1 && it.text[0] >= '1' && it.text[0] <= '9') ++*badges;
        }
        return std::to_string(n) + " " + std::to_string(placed.size());
    };
    size_t badges = 0;
    check("an end lit", lit(statemachine_page("two", kTwo, two, run, c, "", 0), &badges), "1 5");
    run = statemachine_run(uart);
    (void)statemachine_send(uart, &run, "rx_low, 1", &err);
    const DiagramPage page = statemachine_page("UART receiver", kUart, uart, run, c, "/p/uart.md", 11);
    check("the state lit, each a node", lit(page, &badges), "1 6");
    check("its arrows numbered", std::to_string(badges), "2");
    check("its words", page.diagrams[0].about, "At DATA\nTaken: rx_low, tick [rx == 0]\n1 state is never reached (dashed) \xC2\xB7 2 gaps in its transitions (outlined): t lists them");
    check("its keys", page.keys[0].first + " " + page.keys[0].second + "; " + page.keys[1].second, "1 tick [bits < 8] \xE2\x86\x92 DATA; tick [bits == 8] \xE2\x86\x92 STOP");
    check("a state's place in the file", std::to_string(page.nodes[0].line) + page.nodes[0].file, "12/p/uart.md");
    const std::string tables = diagram_tables(page.details).text;
    check("its table: a missing one", std::to_string(tables.find("BREAK") != std::string::npos && tables.find("missing") != std::string::npos && tables.find("ignored") != std::string::npos), "1");

    // A text's diagrams.
    const std::string md = "# UART\n\n```mermaid\n" + std::string(kUart) + "```\n\n## Bus\n~~~ wavedrom\n{ signal: [] }\n~~~\n```cpp\nint x;\n```\n";
    const std::vector<DiagramFence> fences = diagram_fences(md);
    check("two of them", std::to_string(fences.size()), "2");
    if (fences.size() == 2) check("where, and what", std::to_string(fences[0].first) + (fences[0].state ? " state " : " ") + fences[0].heading + ", " + std::to_string(fences[1].first) + "-" + std::to_string(fences[1].last) + (fences[1].timing ? " timing " : " ") + fences[1].heading, "4 state UART, 22-22 timing Bus");
    check("a file that is one", std::to_string(diagram_fences(kUart).size()) + std::to_string(diagram_fences("just text\n").size()), "10");

    if (!failed) std::printf("ok\n");
    return failed ? 1 : 0;
}

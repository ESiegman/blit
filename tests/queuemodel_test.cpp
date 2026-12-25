// Systems of queues (queuemodel.hpp): the text read and what is wrong with
// it said at its line; textbook queues given their known answers, by
// formula and by the simulation alone; what fills, grows, loses and locks
// up; and runs read beside a model, of waves and of a trace.
#include <cmath>
#include <cstdio>
#include <random>
#include <string>

#include "diagram.hpp"
#include "diagramlang.hpp"
#include "diagramtab.hpp"
#include "queuemeasure.hpp"
#include "queuemodel.hpp"
#include "traceindex.hpp"
#include "wave.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    got:  %s\n    want: %s\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}
static void yes(const std::string& what, bool is) { check(what, is ? "yes" : "no", "yes"); }
static void near(const std::string& what, double got, double want, double within) {
    if (std::abs(got - want) <= within * std::max(std::abs(want), 1e-12)) return;
    std::printf("FAIL: %s\n    got:  %g\n    want: %g (within %g%%)\n", what.c_str(), got, want, within * 100);
    ++failed;
}

static std::string wrong(const std::string& text) {
    std::string out;
    for (const QueueMistake& m : queue_read(text).mistakes) out += (out.empty() ? "" : "; ") + std::to_string(m.line) + ": " + m.text;
    return out;
}

static QueueAnswer answer(const std::string& text) {
    const QueueModel m = queue_read(text);
    check("reads: " + text, wrong(text), "");
    return queue_answer(m);
}
static QueueAnswer simulated(const std::string& text) { return queue_simulate(queue_read(text), 400'000); }

static void reading() {
    const QueueModel m = queue_read(
        "queues \"Line\"   # a comment\n"
        "clock 100MHz\n"
        "source nic \"The card\" rate 1.2M/s burst 4\n"
        "source timer every 10us fixed\n"
        "stage parse time 40 cycles exp servers 2 buffer 16 measured tb.p.s tb.p.m\n"
        "stage crypto \"AES\" rate 2M/s cv 0.5 buffer 1k full drop delay 12cycles\n"
        "nic -> parse -> crypto\n"
        "timer -> crypto\n"
        "parse -> out 10%\n"
        "parse -> parse 20%\n");
    check("nothing wrong", m.mistakes.empty() ? "" : m.mistakes[0].text, "");
    check("title", m.title, "Line");
    near("a cycle", m.cycle, 1e-8, 1e-12);
    yes("four nodes", m.nodes.size() == 4);
    if (m.nodes.size() != 4) return;
    near("a burst's rate is all its items'", m.nodes[0].time, 4 / 1.2e6, 1e-9);
    near("every", m.nodes[1].time, 1e-5, 1e-9);
    yes("fixed", m.nodes[1].cv == 0 && m.nodes[0].cv == 1);
    near("cycles", m.nodes[2].time, 4e-7, 1e-9);
    check("measured", m.nodes[2].in + " " + m.nodes[2].out, "tb.p.s tb.p.m");
    yes("a stage's rest", m.nodes[3].cv == 0.5 && m.nodes[3].buffer == 1000 && m.nodes[3].drops && m.nodes[3].label == "AES" && m.nodes[2].servers == 2);
    near("a delay", m.nodes[3].delay, 1.2e-7, 1e-9);
    near("the rest goes the way not said", m.links[1].share, 0.7, 1e-9);

    const std::string ok = "source a rate 1/s\nstage b time 1ms\na -> b\n";
    check("no unit", wrong("source a rate 1/s\nstage b time 5\na -> b\n"), "2: time needs a unit: 5ns, 5ms, 5 cycles");
    check("cycles with no clock", wrong("source a rate 0.5/cycle\n"), "1: cycles need a clock, said before them: clock 100MHz; 1: a goes nowhere: a -> a stage");
    check("no such stage", wrong(ok + "b -> c\n"), "4: there is no c");
    check("twice", wrong(ok + "stage b time 1s\n"), "4: there is a b already, at line 2");
    check("too much", wrong(ok + "b -> out 60%\nstage c time 1s\nb -> c 60%\n"), "6: more than 100% goes on from b");
    check("drops with no buffer", wrong(ok + "stage c time 1ms full drop\n"), "4: c is never full: give it a buffer");
    check("a max source needs a buffer", wrong("source a rate max\nstage b time 1ms\na -> b\n"), "3: a always has one more: b needs a buffer that holds it back (buffer 4 full wait)");
    check("nothing comes", wrong("stage b time 1ms\n"), "1: nothing comes in: source in rate 1M/s");
    check("goes nowhere", wrong("source a rate 1/s\nstage b time 1ms\n"), "1: a goes nowhere: a -> a stage");
    check("never leaves", wrong(ok + "b -> b\n"), "2: what comes to b never leaves: b -> out 10%");
    check("no statement", wrong(ok + "foo bar\n"), "4: \"bar\" is not understood here: parse -> route 80%");
    check("a word alone", wrong(ok + "foo\n"), "4: \"foo\" is no statement (queues clock source stage, or parse -> route)");
    check("an arrow to nothing", wrong(ok + "b ->\n"), "4: an arrow goes to a name, or to out");
    check("not one of its words", wrong(ok + "stage c time 1ms colour red\n"), "4: \"colour\" is not something a stage has (time rate fixed cv servers buffer full delay measured)");
    check("empty", wrong(""), "1: no stages: source in rate 1M/s, stage work time 800ns, in -> work");

    check("times", queue_time(1.25e-6) + ", " + queue_time(0.3) + ", " + queue_time(90) + ", " + queue_time(5e-13) + ", " + queue_time(0), "1.25 \xC2\xB5s, 300 ms, 1.5 min, 0.5 ps, 0");
    check("rates", queue_rate(1.2e6) + ", " + queue_rate(999.99) + ", " + queue_rate(0.05) + ", " + queue_rate(5e7, 1e-8), "1.2M/s, 1k/s, 3/min, 0.5/cycle");
    yes("files", queue_file("a/b.queues") && queue_file("B.QUEUES") && !queue_file("queues"));
}

// Known answers, from the books: Kleinrock, Queueing Systems 1; Gross,
// Shortle, Thompson and Harris, Fundamentals of Queueing Theory.
static void textbook() {
    // M/M/1 at 0.8: 4 in the system, 3.2 waiting, 1 / (mu - lambda).
    QueueAnswer a = answer("source s rate 8/s\nstage q rate 10/s\ns -> q\n");
    near("M/M/1 in it", a.inside, 4, 1e-9);
    near("M/M/1 waiting", a.nodes[1].waiting, 3.2, 1e-9);
    near("M/M/1 time", a.mean, 0.5, 1e-9);
    near("M/M/1 waits", a.nodes[1].wait, 0.4, 1e-9);
    near("M/M/1 busy", a.nodes[1].busy, 0.8, 1e-9);
    near("M/M/1 at most", a.most, 10, 1e-9);
    yes("M/M/1 is exact", a.exact && std::string(a.nodes[1].by) == "M/M/1");
    // Its time is exponential too: 99 of 100 within 4.6 means (simulated).
    near("M/M/1 99 of 100", a.p99, 0.5 * std::log(100.0), 0.06);
    near("M/M/1 half", a.p50, 0.5 * std::log(2.0), 0.04);

    // M/M/2 with a = 1.5: Erlang C 9/14, Lq 27/14.
    a = answer("source s rate 15/s\nstage q rate 10/s servers 2\ns -> q\n");
    near("M/M/2 waiting", a.nodes[1].waiting, 27.0 / 14, 1e-9);
    near("M/M/2 has to wait", queue_mmck(15, 10, 2, -1).waits, 9.0 / 14, 1e-9);
    // Erlang's B: 5 lines offered 3: 0.1101.
    a = answer("source s rate 3/s\nstage q rate 1/s servers 5 buffer 0 full drop\ns -> q\n");
    near("Erlang B", a.nodes[1].full, 0.110054, 1e-5);
    near("Erlang B lost", a.lost, 3 * 0.110054, 1e-5);
    // and the same however long calls are.
    a = answer("source s rate 3/s\nstage q rate 1/s servers 5 buffer 0 full drop fixed\ns -> q\n");
    near("Erlang B with fixed times", a.nodes[1].full, 0.110054, 1e-5);
    near("Erlang B with fixed times, simulated", simulated("source s rate 3/s\nstage q rate 1/s servers 5 buffer 0 full drop fixed\ns -> q\n").nodes[1].full, 0.110054, 0.03);
    // M/M/1/K at rho 1: each number as likely as another. K = 4: full 1/5, 2 in it.
    a = answer("source s rate 10/s\nstage q rate 10/s buffer 3 full drop\ns -> q\n");
    near("M/M/1/4 full", a.nodes[1].full, 0.2, 1e-9);
    near("M/M/1/4 in it", a.inside, 2, 1e-9);
    near("M/M/1/4 gets through", a.through, 8, 1e-9);
    // M/D/1 waits half of M/M/1; M/G/1 by Pollaczek and Khinchine.
    a = answer("source s rate 8/s\nstage q rate 10/s fixed\ns -> q\n");
    near("M/D/1 waiting", a.nodes[1].waiting, 1.6, 1e-9);
    a = answer("source s rate 8/s\nstage q rate 10/s cv 2\ns -> q\n");
    near("M/G/1 waiting", a.nodes[1].waiting, 0.64 * 5 / 0.4, 1e-9);
    // Queues in a row (Burke): the times add up.
    a = answer("source s rate 8/s\nstage p rate 10/s\nstage q rate 16/s delay 50ms\nstage r rate 5/s servers 2 fixed\ns -> p -> q -> r\n");
    near("in a row", a.nodes[1].stay + a.nodes[2].stay, 0.5 + 0.125 + 0.05, 1e-9);
    yes("the last is simulated, the others not", !a.exact && *a.nodes[2].by && !*a.nodes[3].by);
    // Jackson: a quarter go round again: 8 / 0.75 come to it, at 20.
    a = answer("source s rate 8/s\nstage q rate 20/s\ns -> q\nq -> q 25%\n");
    near("round again: in it", a.inside, (32.0 / 60) / (1 - 32.0 / 60), 1e-9);
    near("round again: time", a.mean, a.inside / 8, 1e-9);
    // Two sources, one stage; what goes two ways.
    a = answer("source s rate 3/s\nsource t rate 5/s\nstage q rate 10/s\nstage u rate 4/s\nstage v rate 4/s\ns -> q\nt -> q\nq -> u 25%\nq -> v\n");
    near("two sources", a.nodes[2].inside, 4, 1e-9);
    near("a quarter of it", a.nodes[3].in, 2, 1e-9);
    check("what limits it", queue_read("").find("x") < 0 && a.limit == 4 ? "v" : std::to_string(a.limit), "v");
    near("and how much then", a.most, 8 / 1.5, 1e-9);
}

// The simulation by itself says the same.
static void simulation() {
    struct {
        const char* text;
        double inside, waiting;
        double within;
    } kKnown[] = {
        {"source s rate 8/s\nstage q rate 10/s\ns -> q\n", 4, 3.2, 0.06},
        {"source s rate 5/s\nstage q rate 10/s\ns -> q\n", 1, 0.5, 0.03},
        {"source s rate 15/s\nstage q rate 10/s servers 2\ns -> q\n", 1.5 + 27.0 / 14, 27.0 / 14, 0.05},
        {"source s rate 10/s\nstage q rate 10/s buffer 3 full drop\ns -> q\n", 2, 1.2, 0.02},
        {"source s rate 8/s\nstage q rate 10/s fixed\ns -> q\n", 2.4, 1.6, 0.05},
        {"source s rate 7/s\nstage q rate 10/s cv 2\ns -> q\n", 0.7 + 0.49 * 5 / 0.6, 0.49 * 5 / 0.6, 0.09},
        {"source s rate 7/s\nstage q rate 10/s cv 0.5\ns -> q\n", 0.7 + 0.49 * 1.25 / 0.6, 0.49 * 1.25 / 0.6, 0.05},
        {"source s rate 8/s\nstage q rate 20/s\ns -> q\nq -> q 25%\n", 8.0 / 7, 8.0 / 7 - 8.0 / 15, 0.03},
        // M^[2]/M/1, bursts of two: L = rho (1 + 2) / 2 / (1 - rho).
        {"source s rate 6/s burst 2\nstage q rate 10/s\ns -> q\n", 0.6 * 1.5 / 0.4, 0.6 * 1.5 / 0.4 - 0.6, 0.05},
        // Evenly in, evenly served: never a wait.
        {"source s every 10ms fixed\nstage q time 9ms fixed buffer 0\ns -> q\n", 0.9, 0, 0.001},
        {"source s every 10ms fixed\nstage q time 10ms fixed buffer 0\ns -> q\n", 1, 0, 0.001},
    };
    for (const auto& k : kKnown) {
        const QueueAnswer a = simulated(k.text);
        check(std::string("simulated: ") + k.text, a.why, "");
        if (!a.why.empty()) continue;
        near(std::string("in it: ") + k.text, a.nodes[1].inside, k.inside, k.within);
        near(std::string("waiting: ") + k.text, a.nodes[1].waiting + 1, k.waiting + 1, k.within);
        near(std::string("Little's law: ") + k.text, a.mean * a.through, a.inside, 0.02);
    }
    yes("the same each time", simulated(kKnown[0].text).mean == simulated(kKnown[0].text).mean);
    const QueueAnswer a = simulated(kKnown[0].text);
    yes("its error is about right", a.error > 0.002 && a.error < 0.06 && std::abs(a.mean - 0.5) < 2.5 * a.error);
}

static void full_queues() {
    // Two stages with nothing between, both exponential and never short of
    // work: 2/3 of one's rate gets through (blocking after service; Hunt, 1956).
    QueueAnswer a = answer("source s rate max\nstage p time 1ms buffer 0\nstage q time 1ms buffer 0\ns -> p -> q\n");
    near("two in a row, no buffer", a.through, 1000 * 2.0 / 3, 0.01);
    near("the first is held back a third of the time", a.nodes[1].blocked, 1.0 / 3, 0.02);
    // With B places between them: (B + 2) / (B + 3).
    a = answer("source s rate max\nstage p time 1ms buffer 0\nstage q time 1ms buffer 4\ns -> p -> q\n");
    near("four places between", a.through, 1000 * 6.0 / 7, 0.01);
    // Even times need no buffer.
    a = answer("clock 100MHz\nsource s rate max\nstage p time 1 cycle fixed delay 3 cycles buffer 0\nstage q time 2 cycles fixed buffer 2\ns -> p -> q\n");
    near("the slowest sets the pace", a.through, 5e7, 1e-3);
    check("and is said to", std::to_string(a.limit), "2");
    yes("its queue is the full one", a.full == 2 && a.nodes[2].full > 0.4);
    near("the one before it is held back", a.nodes[1].busy + a.nodes[1].blocked, 1, 0.51);
    yes("something is always at its door", a.nodes[2].door > 0.4);

    // Offered more than it can do: grows, and by how much.
    a = answer("source s rate 15/s\nstage p rate 40/s\nstage q rate 10/s\ns -> p -> q\n");
    yes("grows", a.mean < 0 && a.nodes[2].grows > 0 && a.nodes[1].grows == 0 && a.full == 2);
    near("by what it cannot do", a.nodes[2].grows, 5, 0.03);
    near("the rest gets through", a.through, 10, 0.02);
    near("the one before it is as ever", a.nodes[1].stay, 1.0 / 25, 1e-9);
    // As much as it can do, at random: grows too. Evenly: it does not.
    yes("at its limit", answer("source s rate 10/s\nstage q rate 10/s\ns -> q\n").mean < 0);
    yes("at its limit, evenly", answer("source s rate 10/s fixed\nstage q rate 10/s fixed\ns -> q\n").mean > 0);
    // A buffer that holds back: what cannot be sent grows at the source.
    a = answer("source s rate 15/s\nstage q rate 10/s buffer 4\ns -> q\n");
    yes("grows at the source", a.nodes[0].grows > 4 && a.nodes[0].grows < 6 && a.nodes[1].grows == 0 && a.full == 0);
    // Holding back loses nothing and, from one source, changes no time.
    a = answer("source s rate 8/s\nstage q rate 10/s buffer 2\ns -> q\n");
    near("held back at its source", a.mean, 0.5, 0.08);

    // A loop of full buffers locks up, and says so.
    a = answer("source s rate 9/s\nstage p time 100ms buffer 1\nstage q time 100ms buffer 1\ns -> p -> q\nq -> p 60%\n");
    check("locks up", a.why, "It locks up: p waits for room in q, q waits for room in p");
    std::stop_source stop;
    stop.request_stop();
    check("stopped", queue_answer(queue_read("source s rate 8/s\nstage q rate 10/s\ns -> q\n"), stop.get_token()).why, "stopped");
    // Far apart times: said or answered, never stuck.
    (void)queue_answer(queue_read("source s rate 1G/s\nstage q time 1h buffer 3\ns -> q\n"));
    (void)queue_answer(queue_read("source s rate 1/h\nstage q time 1ps\ns -> q\n"));
    (void)queue_answer(queue_read("source s rate 1G/s\nstage q time 1h\ns -> q\n"));
}

static void shown() {
    DiagramFont font;  // (not opened: measured as a monospace one)
    DiagramStyle st;
    st.font = &font;
    const std::string text = "queues \"Desk\"\nsource s \"Peo|ple\" rate 8/s\nstage q rate 10/s buffer 12\nstage r rate 40/s buffer 9 full drop\ns -> q -> r\nq -> out 5%\n";
    const QueueModel m = queue_read(text);
    const DiagramPage p = queue_page("desk.queues", m, queue_answer(m), "/w/desk.queues");
    check("titles", p.title + ", " + p.heading, "Queues: desk.queues, Desk");
    Drawing d;
    std::vector<DiagramPlaced> placed;
    std::string err;
    yes("drawn", diagram_tab_draw(p, 0, 1, st, &d, &placed, &err));
    check("without a mistake", err, "");
    yes("each of its nodes placed", placed.size() == 3);
    yes("says what limits it", p.diagrams[0].about.find("q limits it: 10/s at most.") != std::string::npos);
    yes("links to its lines", p.details.find("[q](/w/desk.queues#L3)") != std::string::npos);
    const DiagramPage bad = queue_page("x", queue_read("stage q\nfoo\n"), queue_answer(queue_read("stage q\nfoo\n")), "");
    check("mistakes, each on a line", bad.diagrams[0].why.substr(0, 20), "line 1: q needs a ti");
    yes("all of them", bad.diagrams[0].why.find("\nline 2: ") != std::string::npos);
    yes("a starter is a model", queue_read(queue_starter("New")).mistakes.empty() && queue_answer(queue_read(queue_starter("New"))).why.empty());

    const DiagramLanguage* l = diagram_fence("queues");
    yes("a fence of them", l && diagram_file_language("a.queues") == l);
    const std::vector<DiagramSaid> said = l->read(text);
    yes("read", said.size() == 1 && !said[0].mermaid.empty() && said[0].left_out.size() == 1);
    yes("as a flowchart", diagram_make(said[0].mermaid, st, &d, &err) == kDiagramDrawn);
    check("a mistake", l->read("stage q\n")[0].why.substr(0, 7), "line 1:");

    // Broken text: said, never worse.
    std::mt19937 rnd(7);
    auto pick = [&](size_t n) { return static_cast<size_t>(rnd() % n); };
    for (int round = 0; round < 300; ++round) {
        std::string s = text;
        for (int k = 0; k < 6 && !s.empty(); ++k) {
            const size_t at = pick(s.size());
            if (pick(2)) s.erase(at, 1 + pick(5));
            else s.insert(at, 1, "\"#%/->.0 \nk5"[pick(12)]);
        }
        const QueueModel b = queue_read(s);
        if (b.mistakes.empty()) {
            const QueueAnswer a = queue_simulate(b, 2000);
            const DiagramPage q = queue_page("x", b, a, "");
            if (!q.diagrams[0].source.empty()) check("broken text drawn: " + s, diagram_make(q.diagrams[0].source, st, &d, &err) == kDiagramDrawn ? "" : err, "");
        }
    }
}

// ---------------------------------------------------------------- runs

// A FIFO of four places before something that takes one every other cycle,
// and one offered every cycle: a cycle is 10 ns.
static std::string fifo_vcd() {
    std::string s = "$timescale 1ns $end\n$scope module tb $end\n$var wire 1 c clk $end\n$scope module u_work $end\n"
                    "$var wire 1 a s_valid $end\n$var wire 1 b s_ready $end\n$var wire 1 d m_valid $end\n$var wire 1 e m_ready $end\n"
                    "$upscope $end\n$scope module other $end\n$var wire 1 f x_valid $end\n$var wire 1 g x_ready $end\n$upscope $end\n$upscope $end\n$enddefinitions $end\n"
                    "#0\n0c\n0a\n1b\n0d\n0e\n1f\n0g\n";
    int inside = 0;
    for (int k = 0; k < 1000; ++k) {
        const bool in = k >= 10, ready = inside < 4, out = inside > 0, takes = k % 2 == 0;
        s += "#" + std::to_string(k * 10 + 1) + "\n" + (in ? "1" : "0") + "a\n" + (ready ? "1" : "0") + "b\n" + (out ? "1" : "0") + "d\n" + (takes ? "1" : "0") + "e\n";
        s += "#" + std::to_string(k * 10 + 5) + "\n1c\n#" + std::to_string(k * 10 + 9) + "\n0c\n";
        inside += (in && ready ? 1 : 0) - (out && takes ? 1 : 0);
    }
    return s;
}

static void runs() {
    QueueMeasuredNode n;
    queue_stays({1, 2, 3}, {2, 4, 5}, 0, 10, &n);
    near("stays", n.stay, 5.0 / 3, 1e-9);
    near("in it", n.inside, 0.5, 1e-9);
    // One was there before: it leaves first.
    n = {};
    queue_stays({1, 2}, {0.5, 2, 4}, 0, 10, &n);
    near("with one there before", n.stay, 1.5, 1e-9);
    near("which counts", n.inside, 0.35, 1e-9);
    yes("names", queue_named("Parse #12", "parse") && queue_named("parse(int)", "parse") && !queue_named("parser", "parse") && !queue_named("par", "parse"));

    Wave w;
    VcdReader r(&w);
    const std::string vcd = fifo_vcd();
    r.feed(vcd);
    r.finish();
    const std::string text = "clock 100MHz\nsource in rate max\nstage work time 2 cycles fixed buffer 3\nin -> work\n";
    QueueModel m = queue_read(text);
    const QueueAnswer a = queue_answer(m);
    QueueMeasured q = queue_from_waves(m, w, 0, w.end);
    check("waves read", q.why + q.nodes[1].why, "");
    check("found by its scope", q.nodes[1].what, "tb.u_work.s to tb.u_work.m");
    near("as much gets through as the model says", q.nodes[1].out, a.nodes[1].out, 0.02);
    near("as many in it", q.nodes[1].inside, a.nodes[1].inside, 0.15);
    near("as long", q.nodes[1].stay, a.nodes[1].stay, 0.15);
    yes("held at its door half the time", std::abs(q.nodes[1].full - 0.5) < 0.05);
    check("a source has to be named", q.nodes[0].why, "give it a name: measured NAME");
    yes("its lanes", queue_wave_lanes(m, w).size() == 5);
    m.nodes[1].in = "u_work.s_valid", m.nodes[1].out = "tb.nothing", m.nodes[0].in = "tb.u_work.s";
    q = queue_from_waves(m, w, 0, w.end);
    check("one there is not", q.nodes[1].why, "no handshake tb.nothing");
    near("a source by name", q.nodes[0].out, 5e7, 0.02);
    yes("none in an empty stretch", !queue_from_waves(m, w, 5, 5).why.empty());
    const DiagramPage page = queue_page("x", queue_read(text), a, "", &q);
    yes("beside it in the page", page.details.find("## Beside") != std::string::npos && page.diagrams[0].source.find("run: 0.5/cycle") != std::string::npos);

    // A trace: two workers, 3 ms each, 1000 a second between them half the time busy.
    TraceIndex ix;
    const u32 t0 = ix.track("one", -1, TraceKind::kThread), t1 = ix.track("two", -1, TraceKind::kThread);
    for (u64 k = 0; k < 100; ++k) {
        ix.span(t0, k * 6'000'000, k * 6'000'000 + 3'000'000, "Work #" + std::to_string(k));
        ix.span(t1, k * 6'000'000 + 3'000'000, k * 6'000'000 + 6'000'000, "work");
        ix.span(t1, k * 6'000'000, k * 6'000'000 + 1'000'000, "workshop");
    }
    ix.finish();
    m = queue_read("source in rate 330/s\nstage work time 3ms servers 2\nstage gone time 1ms\nin -> work -> gone\n");
    q = queue_from_trace(m, ix, 0, 1e18);
    near("a trace: its rate", q.nodes[1].out, 200 / 0.6, 1e-3);
    near("its time", q.nodes[1].serve, 3e-3, 1e-9);
    near("how many at once", q.nodes[1].serving, 1, 1e-9);
    check("one not in it", q.nodes[2].why, "no spans named gone");
    yes("a stretch of it", queue_from_trace(m, ix, 0, 60e6).nodes[1].came == 20);
    yes("none of them", !queue_from_trace(queue_read("source in rate 330/s\nstage x time 3ms\nin -> x\n"), ix, 0, 1e18).why.empty());
}

int main() {
    reading();
    textbook();
    simulation();
    full_queues();
    shown();
    runs();
    if (!failed) std::printf("ok\n");
    return failed != 0;
}

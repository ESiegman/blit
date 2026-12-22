// A timing diagram's constraints (timingcheck.hpp): setup and hold, one
// edge to another, a level's length and named points, in time and in
// cells; what cannot be measured or does not read said; and the drawing,
// a broken one marked.
#include <cstdio>
#include <string>

#include "diagram.hpp"
#include "timingcheck.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    got:  %s\n    want: %s\n", what, got.c_str(), want.c_str());
    ++failed;
}

// One constraint over a few signals: what it measured.
static std::string of(const std::string& rule, const std::string& cell = "10ns") {
    const std::string src = "{ signal: [\n"
                            "  { name: 'clk', wave: 'p.....' },\n"
                            "  { name: 'd', wave: 'x3..4.', phase: 0.3 },\n"
                            "  { name: 'q', wave: '0.1.0.', phase: -0.2 },\n"
                            "  { name: 'cs n', wave: '10..1.', node: '.a..b.' },\n"
                            "  { name: 'far', wave: '01.|0.' } ],\n"
                            "  config: { " + (cell.empty() ? "" : "cell: '" + cell + "'") + " },\n"
                            "  constraints: [ \"T: " + rule + "\" ] }";
    WaveDiagram d;
    std::string err;
    if (!wavedrom_read(src, &d, &err)) return err;
    const TimingCheck& c = d.checks.at(0);
    if (!c.error.empty()) return "error: " + c.error;
    std::string out = c.limit + ":";
    for (const TimingMeasure& m : c.at) out += " " + timing_text(m.took(), d.cell) + (m.state == TimingMeasure::kBroken ? "!" : m.state == TimingMeasure::kUnsure ? "?" : "");
    return out;
}

int main() {
    // d changes at 0.7 and 3.7 cells; the clock rises at 0, 1, 2, ... 5.
    check("setup", of("setup d before clk rise >= 5ns"), "\xE2\x89\xA5 5 ns: 3 ns! 13 ns 23 ns 3 ns! 13 ns");
    check("setup, met", of("setup d before clk rise >= 3ns"), "\xE2\x89\xA5 3 ns: 3 ns 13 ns 23 ns 3 ns 13 ns");
    check("more than", of("setup d before clk rise > 3ns"), "> 3 ns: 3 ns! 13 ns 23 ns 3 ns! 13 ns");
    check("hold", of("hold d after clk rise >= 8 ns"), "\xE2\x89\xA5 8 ns: 27 ns 17 ns 7 ns! 17 ns 7 ns?");
    check("a change at the edge is one it causes", of("setup q before clk fall >= 0.5"), "\xE2\x89\xA5 5 ns: 3 ns? 13 ns 3 ns! 13 ns 3 ns! 13 ns");
    // q rises at 2.2 and falls at 4.2.
    check("clock to output", of("clk rise to q change <= 1ns"), "\xE2\x89\xA4 1 ns: 2 ns! 2 ns!");
    check("a period", of("clk rise to clk rise = 10ns"), "= 10 ns: 10 ns 10 ns 10 ns 10 ns 10 ns");
    check("a level", of("cs n low 20ns..25ns"), "\xE2\x89\xA5 20 ns, \xE2\x89\xA4 25 ns: 30 ns!");
    check("a range with spaces", of("cs n low 2 ns .. 35 ns"), "\xE2\x89\xA5 2 ns, \xE2\x89\xA4 35 ns: 30 ns");
    check("two points", of("a to b >= 2 <= 4"), "\xE2\x89\xA5 20 ns, \xE2\x89\xA4 40 ns: 30 ns");
    check("the wrong way round", of("b to a >= 0"), "\xE2\x89\xA5 0 ns: -30 ns!");
    check("in cells", of("setup d before clk rise >= 0.5", ""), "\xE2\x89\xA5 0.5 cells: 0.3 cells! 1.3 cells 2.3 cells 0.3 cells! 1.3 cells");
    check("over a gap: not sure of the least, sure of the most", of("far high >= 50ns") + " " + of("far high <= 20ns") + " " + of("far high >= 20ns"), "\xE2\x89\xA5 50 ns: 30 ns? \xE2\x89\xA4 20 ns: 30 ns! \xE2\x89\xA5 20 ns: 30 ns");
    check("in microseconds", of("cs n low >= 1us", "0.5us"), "\xE2\x89\xA5 1 \xC2\xB5s: 1.5 \xC2\xB5s");

    // What does not read.
    check("no such signal", of("setup dat before clk rise >= 5ns"), "error: no signal dat");
    check("no such clock", of("setup d before ck rise >= 5ns"), "error: no signal ck");
    check("no such point", of("a to z >= 5ns"), "error: no point z (a signal's node: '..a')");
    check("no limit", of("setup d before clk rise"), "error: no limit (>= 5ns, <= 5ns, or 2ns..5ns)");
    check("not a length", of("cs n low >= fast"), "error: 'fast' is not a length (5ns, or 2 for cells)");
    check("a time, and no cell", of("cs n low >= 5ns", ""), "error: how long a cell is, is not said (config: { cell: '10ns' })");
    check("a cell that is no length", of("cs n low >= 5ns", "ten"), "error: config's cell is not a length (cell: '10ns')");
    check("no rule", of("keep d steady >= 5ns"), "error: not a rule blit reads (setup D before CLK rise, hold D after CLK rise, A rise to B fall, CS low)");
    check("nothing but a limit", of(">= 5ns") + of("..") + of("setup >= 1") + of("setup  before  >= 1"), "error: not a rule blit reads (setup D before CLK rise, hold D after CLK rise, A rise to B fall, CS low)error: '' is not a length (5ns, or 2 for cells)error: not a rule blit reads (setup D before CLK rise, hold D after CLK rise, A rise to B fall, CS low)error: setup reads 'setup DATA before CLOCK rise'");

    // Drawn: its rows under the signals, a broken one marked, said and in the error's colour.
    const std::string src = "{ signal: [\n  { name: 'clk', wave: 'p...', node: '.a' },\n  { name: 'd', wave: 'x3.4', phase: 0.3, node: '.b' } ],\n  edge: ['b~>a late'],\n  config: { cell: '10ns' },\n"
                            "  constraints: [\n    'tSU: setup d before clk rise >= 5ns',\n    'tP: clk rise to clk rise >= 10ns',\n    'tX: hold e after clk rise >= 1ns',\n    'tL: d low >= 1'\n  ] }\n";
    WaveDiagram d;
    std::string err;
    check("reads", std::to_string(wavedrom_read(src, &d, &err)) + err, "1");
    check("each one's line", std::to_string(d.checks[0].line) + " " + std::to_string(d.checks[2].line), "7 9");
    check("the broken", [&] { std::string s; for (const std::string& l : timing_broken(d)) s += l + "; "; return s; }(), "tSU: 3 ns at 7 ns, needs \xE2\x89\xA5 5 ns; tSU: 3 ns at 27 ns, needs \xE2\x89\xA5 5 ns; tX: no signal e; ");
    check("in short", timing_summary(d), "1 of 4 constraints hold \xC2\xB7 2 broken \xC2\xB7 1 with nothing to measure");
    DiagramFont font;
    DiagramStyle st;
    st.font = &font;
    st.palette.ink[kMdError][0] = 1;
    Drawing dr;
    DiagramGeometry geo;
    check("draws", std::to_string(diagram_make(src, st, &dr, &err, &geo)), std::to_string(kDiagramDrawn));
    size_t broken = 0, met = 0, rows = 0;
    float under = 0, signal = 0;
    for (const DiagramGeometry::Box& b : geo.boxes) {
        broken += b.kind == "broken", met += b.kind == "met";
        if (b.name == "constraint tSU") under = b.y;
        if (b.name == "d") signal = b.y;
        rows += b.kind == "node";
        check("inside the drawing", std::to_string(b.x >= 0 && b.x + b.w <= dr.w && b.y + b.h <= dr.h), "1");
    }
    check("what it drew", std::to_string(broken) + " " + std::to_string(met) + " " + std::to_string(rows) + " " + std::to_string(under > signal), "2 4 6 1");
    size_t red = 0, said = 0, arrow = 0;
    for (const DiagramItem& it : dr.items) {
        red += it.kind == DiagramItem::kShape && it.fill.r > 0.99f && it.fill.g == 0 && it.fill.a < 0.5f;
        said += it.kind == DiagramItem::kText && it.text.starts_with("tSU: 3 ns at");
        arrow += it.kind == DiagramItem::kText && it.text == "late";
    }
    check("marked on its signal, and said", std::to_string(red) + " " + std::to_string(said) + " " + std::to_string(arrow), "2 2 1");

    // As a page: a node a constraint, its tables.
    const DiagramPage p = timing_page("SPI", src, "/p/spi.md", 11);
    check("a node each, at its line", std::to_string(p.nodes.size()) + " " + p.nodes[0].id + " " + std::to_string(p.nodes[0].line), "4 constraint tSU 17");
    check("its table", std::to_string(p.details.find("broken [spi.md:17](/p/spi.md#L17)") != std::string::npos), "1");

    check("one that starts with its config", std::to_string(wavedrom_source("{ config: { hscale: 2 },\n  constraints: ['tA: a low >= 1', 'tB: setup a before b rise >= 1'],\n signal: [] }")) + std::to_string(wavedrom_source("{ \"signals\": 3 }")), "10");
    if (!failed) std::printf("ok\n");
    return failed ? 1 : 0;
}

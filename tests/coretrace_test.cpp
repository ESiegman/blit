// A processor's instructions as a dump shows them (coretrace.hpp) and the
// cycles its interrupts take (irqlatency.hpp): on PicoRV32's real dumps,
// four runs of tests/custominsn's firmware by their seeds, with a filter
// unit on its co-processor port and a DMA engine on its memory; and on
// dumps made here cycle by cycle, whose every number is known: OpenRISC's
// trace port, a unit that ends out of order (CV-X-IF), one a project
// names itself, a pipeline.
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>

#include "coretrace.hpp"
#include "elf.hpp"
#include "insnuse.hpp"
#include "irqlatency.hpp"
#include "wavedump.hpp"
#include "waveflow.hpp"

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

static std::shared_ptr<const Wave> opened(const std::string& path) {
    std::string why;
    std::shared_ptr<const Wave> w = wave_dump_read(path, {}, &why);
    if (!w) std::printf("FAIL: %s: %s\n", path.c_str(), why.c_str()), std::exit(1);
    return w;
}

// A dump of a clock of 10 and signals each given by its cycles' values,
// which change just after each edge ("-": as it was).
struct Signal {
    std::string name;
    u32 width;
    std::vector<std::string> values;
};
static std::shared_ptr<const Wave> made(const std::vector<Signal>& signals) {
    std::string out = "$timescale 1ns $end\n$scope module tb $end\n$var wire 1 ! clk $end\n";
    size_t cycles = 0;
    for (size_t i = 0; i < signals.size(); ++i) {
        out += "$var wire " + std::to_string(signals[i].width) + " " + static_cast<char>('"' + i) + " " + signals[i].name + " $end\n";
        cycles = std::max(cycles, signals[i].values.size());
    }
    out += "$upscope $end\n$enddefinitions $end\n#0\n0!\n";
    const auto set = [&](size_t cycle) {
        for (size_t i = 0; i < signals.size(); ++i) {
            const std::string v = cycle < signals[i].values.size() ? signals[i].values[cycle] : "0";
            if (v == "-") continue;
            u64 n = std::strtoull(v.c_str(), nullptr, 0);
            std::string bits;
            for (u32 b = signals[i].width; b--;) bits += n >> b & 1 ? '1' : '0';
            out += "b" + (v == "x" ? "x" : bits) + " " + static_cast<char>('"' + i) + "\n";
        }
    };
    set(0);
    for (size_t c = 0; c <= cycles; ++c) {
        out += "#" + std::to_string(c * 10 + 10) + "\n1!\n";
        out += "#" + std::to_string(c * 10 + 11) + "\n", set(c + 1);
        out += "#" + std::to_string(c * 10 + 15) + "\n0!\n";
    }
    const char* tmp = std::getenv("TMPDIR");
    const std::string path = std::string(tmp ? tmp : "/tmp") + "/coretrace-" + std::to_string(::getpid()) + ".vcd";
    std::ofstream(path) << out;
    std::shared_ptr<const Wave> w = opened(path);
    ::unlink(path.c_str());
    return w;
}

static std::vector<std::string> row(const std::string& text) {
    std::istringstream s(text);
    std::vector<std::string> out;
    for (std::string v; s >> v;) out.push_back(v);
    return out;
}

static std::string watches(const Wave& w, std::vector<CoreWatch>* out, const std::vector<InsnWatchText>& own = {}) {
    std::string why, said;
    if (!core_watches(w, own, out, &why)) said = "(" + why + ") ";
    for (const CoreWatch& c : *out) said += c.name + "@" + c.scope + " by " + w.path(c.clock) + "; ";
    return said;
}

static std::string times(const InsnBook& b, const InsnTiming& t) {
    std::string out = t.name + ": " + std::to_string(t.all) + " in " + std::to_string(t.cycles) + (t.cut ? ", " + std::to_string(t.cut) + " cut" : "");
    for (const auto& [n, x] : t.insns) {
        out += "; " + b.insns()[n].name + " x" + std::to_string(x.count) + " " + std::to_string(x.least) + ".." + std::to_string(x.median()) + ".." + std::to_string(x.most) + " at " + std::to_string(x.most_at) + " {";
        for (const auto& [cycles, k] : x.took) out += (out.back() == '{' ? "" : " ") + std::to_string(cycles) + ":" + std::to_string(k);
        out += "}";
    }
    return out;
}

static InsnBook project() {
    InsnBook b;
    (void)b.read(slurp(here + "/instructions.json"));
    return b;
}

static std::shared_ptr<const Elf> program(const char* name) {
    std::string why;
    std::shared_ptr<const Elf> elf = Elf::read_file(here + "/" + name, &why);
    if (!elf) std::printf("FAIL: %s: %s\n", name, why.c_str()), std::exit(1);
    return elf;
}

// ---------------------------------------------------------------- instructions

static void picorv32() {
    const InsnBook b = project();
    const std::shared_ptr<const Wave> w = opened(here + "/runs/seed1.fst");
    const std::shared_ptr<const Elf> elf = program("riscv.elf");
    std::vector<CoreWatch> found;
    check("its trace and its co-processor port, by their names", watches(*w, &found), "RVFI@tb by tb.clk; PCPI@tb by tb.clk; ");
    const CodeAt code = [&](u64 at) { return insn_code_at(*elf, at); };
    if (found.size() != 2) return;
    // (The unit takes three cycles and one for each of the sample's units: 3 1 4 1 5 9 2 6.)
    check("the unit's", times(b, insn_timing(*w, b, found[1], 243, true, code, w->start, w->end)), "PCPI: 80 in 8010; fir.step x80 4..6..12 at 3855000 {4:20 5:10 6:10 7:10 8:10 9:10 12:10}");
    check("the trace's", times(b, insn_timing(*w, b, found[0], 243, true, code, w->start, w->end)), "RVFI: 1201 in 8010; fir.step x80 7..10..23 at 58925000 {7:19 8:10 9:8 10:9 11:10 12:11 14:1 15:11 23:1}; picorv32.getq x24 4..4..4 at 7535000 {4:24}; "
          "picorv32.setq x24 4..4..15 at 73315000 {4:22 6:1 15:1}; picorv32.retirq x24 6..6..6 at 7595000 {6:24}; picorv32.maskirq x1 4..4..4 at 315000 {4:1}");
    // (The trace says the address alone: the program says what is there.)
    std::vector<CoreWatch> own;
    check("the same without its instructions", watches(*w, &own, {{.name = "mine", .pc = "rvfi_pc_rdata", .retired = "rvfi_valid"}}).substr(0, 24), "mine@ by tb.clk; RVFI@tb");
    check("found in the program", times(b, insn_timing(*w, b, own[0], 243, true, code, w->start, w->end)).substr(4), times(b, insn_timing(*w, b, found[0], 243, true, code, w->start, w->end)).substr(4));
    check("nothing of another set's", times(b, insn_timing(*w, b, found[1], 40, true, code, w->start, w->end)).substr(0, 5), "PCPI:");
}

static void others() {
    const InsnBook b = project();
    // OpenRISC's mor1kx: two of three are custom, the last after a wait of four.
    {
        const std::shared_ptr<const Wave> w = made({{"traceport_exec_valid_o", 1, row("0 1 1 0 0 0 1 0")},
                                                    {"traceport_exec_insn_o", 32, row("0 0x15000000 0x716ba800 - - - 0x716ba800 0")},
                                                    {"traceport_exec_pc_o", 32, row("0 0x100 0x104 - - - 0x108 0")}});
        std::vector<CoreWatch> found;
        check("mor1kx", watches(*w, &found), "mor1kx@tb by tb.clk; ");
        if (!found.empty()) check("its cycles", times(b, insn_timing(*w, b, found[0], 92, false, {}, w->start, w->end)), "mor1kx: 3 in 9; l.fir x2 1..1..4 at 70 {1:1 4:1}");
    }
    // Two at once, the second done first.
    {
        const std::shared_ptr<const Wave> w = made({{"issue_valid", 1, row("0 1 1 0 0 0 0 0")}, {"issue_ready", 1, row("1 1 1 1 1 1 1 1")},
                                                    {"issue_req.instr", 32, row("0 0x02e5052b 0x02e5052b 0")}, {"issue_req.id", 4, row("0 1 2 0")},
                                                    {"result_valid", 1, row("0 0 0 1 0 0 1 0")}, {"result_ready", 1, row("1 1 1 1 1 1 1 1")}, {"result.id", 4, row("0 0 0 2 0 0 1 0")}});
        std::vector<CoreWatch> found;
        check("CV-X-IF", watches(*w, &found), "CV-X-IF@tb by tb.clk; ");
        if (!found.empty()) check("each its own", times(b, insn_timing(*w, b, found[0], 243, true, {}, w->start, w->end)), "CV-X-IF: 2 in 9; fir.step x2 2..2..6 at 20 {2:1 6:1}");
    }
    // The project's own, with a reset in the middle, for Arm's.
    {
        const std::shared_ptr<const Wave> w = made({{"go", 1, row("0 1 1 1 0 1 1 0 1 0 0")}, {"fin", 1, row("0 0 0 1 0 0 0 0 1 0 0")}, {"rst", 1, row("0 0 0 0 0 0 0 1 0 0 0")}, {"op", 32, row("0 0xee400002 - - 0 0xee400002 - 0 0xee400002 0")}});
        std::vector<CoreWatch> found;
        check("one the project names", watches(*w, &found, {{.name = "unit", .insn = "op", .start = "go", .done = "fin", .unless = "rst"}}), "unit@ by tb.clk; ");
        if (!found.empty()) check("held until done", times(b, insn_timing(*w, b, found[0], 40, true, {}, w->start, w->end)), "unit: 3 in 12; fir.step x2 1..1..3 at 20 {1:1 3:1}");
        check("a signal there is none of", watches(*w, &found, {{.name = "unit", .insn = "op", .start = "went", .done = "fin"}}), "(\"unit\": no signal went in the dump) ");
        check("neither", watches(*w, &found, {{.insn = "op", .start = "go"}}), "(watch 1: it says neither when an instruction is \"retired\" nor its \"start\" and \"done\") ");
    }
    // A pipeline's stages, whose IDs are the addresses of tests/custominsn's program.
    {
        const std::shared_ptr<const Elf> elf = program("thumb.elf");
        const std::shared_ptr<const Wave> w = made({{"ex_v", 1, row("0 1 1 1 1 0 0")}, {"ex_pc", 32, row("0 0x8014 0x8018 - 0x801c 0 0")}, {"wb_v", 1, row("0 0 1 0 1 1 0")}, {"wb_pc", 32, row("0 0 0x8014 0 0x8018 0x801c 0")}});
        WavePipeSpec spec;
        std::string why;
        if (!wave_pipe_spec(*w, "clock clk\nstage EX ex_v ex_pc\nstage WB wb_v wb_pc\n", &spec, &why)) check("a pipeline", why, "");
        check("a pipeline's", times(b, insn_timing(b, wave_pipe(*w, spec, w->start, w->end), 40, true, [&](u64 at) { return insn_code_at(*elf, at); })), "The pipeline: 3 in 8; fir.step x1 3..3..3 at 30 {3:1}");
    }
}

// ---------------------------------------------------------------- interrupts

static std::string hits(const IrqRun& r) {
    std::string out = r.why.empty() ? r.core + " by " + r.clock : r.why;
    for (const std::string& b : r.buses) out += (&b == &r.buses[0] ? ", " : "+") + b;
    for (const IrqHit& h : r.hits) {
        out += "\n" + std::to_string(h.interrupt) + " at " + std::to_string(h.at) + " to " + std::to_string(h.first) + ": " + std::to_string(h.cycles) + " taken " + std::to_string(h.taken) + " last " + std::to_string(h.last) + " during " + h.during;
        for (size_t i = 0; i < h.waits.size(); ++i)
            if (h.waits[i].cycles) out += " " + r.buses[i] + " " + std::to_string(h.waits[i].cycles) + "/" + std::to_string(h.waits[i].others);
    }
    for (size_t i = 0; i < r.requests.size(); ++i) out += "\n" + std::to_string(r.requests[i]) + " asked, " + std::to_string(r.unserved[i]) + " unserved";
    return out;
}

static IrqSpec spec_of(const std::string& text) {
    IrqSpec s;
    std::string why;
    if (!irq_spec_read(text, &s, &why)) check("the interrupts' file", why, "");
    return s;
}

// Every cycle known: asked for in cycle 2, its handler's first instruction
// ended in cycle 8; the bus waited for in 3, 4 and 5, another asking in 4
// and 5 of them; then one that never comes.
static void known() {
    const std::shared_ptr<const Wave> w = made({{"irq", 1, row("0 0 1 1 1 1 1 1 1 0 0 1 1")},
                                                {"rvfi_valid", 1, row("0 1 0 1 0 0 1 0 1 1 0 0 0")},
                                                {"rvfi_insn", 32, row("0 0x13")},
                                                {"rvfi_pc_rdata", 32, row("0 0x100 - 0x104 - - 0x10 - 0x40 0x44 - - -")},
                                                {"rvfi_intr", 1, row("0 0 0 0 0 0 1 0 0 0 0 0 0")},
                                                {"cpu_req", 1, row("0 0 0 1 1 1 1 0 0 0 0 0 0")}, {"cpu_gnt", 1, row("0 0 0 0 0 0 1 0 0 0 0 0 0")},
                                                {"dma_req", 1, row("0 0 0 0 1 1 0 0 0 0 0 0 0")}, {"dma_gnt", 1, row("0 0 0 0 1 1 0 0 0 0 0 0 0")}});
    const IrqProgram program{[](const std::string& name, u64* at) { return *at = 0x40, name == "isr"; }, [](u64 at) { return "f" + std::to_string(at); }};
    IrqRun r = irq_measure(*w, spec_of(R"({"interrupts": [{"request": "irq", "handler": "isr", "most": 5}]})"), program);
    check("to its handler by name", hits(r), "RVFI in tb by tb.clk, tb.cpu+tb.dma\n0 at 30 to 90: 6 taken 4 last 1 during f260 tb.cpu 3/2\n2 asked, 1 unserved");
    check("by its address", hits(irq_measure(*w, spec_of(R"({"interrupts": [{"request": "irq", "handler": "0x44"}]})"), {})), "RVFI in tb by tb.clk, tb.cpu+tb.dma\n0 at 30 to 100: 7 taken 4 last 1 during 0x104 tb.cpu 3/2\n2 asked, 1 unserved");
    check("to where the core enters one", hits(irq_measure(*w, spec_of(R"({"interrupts": [{"request": "irq"}]})"), program)), "RVFI in tb by tb.clk, tb.cpu+tb.dma\n0 at 30 to 70: 4 taken 0 last 1 during f260 tb.cpu 3/2\n2 asked, 1 unserved");
    check("buses and a core named", hits(irq_measure(*w, spec_of(R"({"interrupts": [{"request": "irq", "handler": "isr"}], "buses": [{"name": "mem", "request": "cpu_req || dma_req", "done": "cpu_gnt"}],
        "core": {"name": "mine", "retired": "rvfi_valid", "pc": "rvfi_pc_rdata"}})"), program)), "mine by tb.clk, mem\n0 at 30 to 90: 6 taken 0 last 4 during f16 mem 3/0\n2 asked, 1 unserved");
    check("no such handler", hits(irq_measure(*w, spec_of(R"({"interrupts": [{"name": "a", "request": "irq", "handler": "nope"}]})"), program)), "a: the program has no function nope\n0 asked, 0 unserved");
    check("no program", hits(irq_measure(*w, spec_of(R"({"interrupts": [{"name": "a", "request": "irq", "handler": "nope"}]})"), {})), "a: no program is built to say where nope is (or give its address)\n0 asked, 0 unserved");
    check("no such signal", hits(irq_measure(*w, spec_of(R"({"interrupts": [{"name": "a", "request": "irqx", "handler": "isr"}]})"), program)), "a: no signal irqx in the dump\n0 asked, 0 unserved");
    // Two runs, one of them not measured.
    r.path = "a.vcd";
    IrqRun bad;
    bad.path = "b.vcd", bad.why = "no";
    const IrqTotal t = irq_total({r, bad}, 0, 5);
    check("the runs together", std::to_string(t.runs) + " " + std::to_string(t.requests) + " " + std::to_string(t.unserved) + " " + std::to_string(t.all.count) + " " + std::to_string(t.all.over) + " " + std::to_string(t.contended.count) + " " + t.buses[0].name + " by " + t.buses[0].beside.begin()->first, "1 2 1 1 1 1 tb.cpu by tb.dma");
}

static void spread() {
    const auto of = [](std::vector<u64> v, u64 most = 0) {
        const IrqSpread s = irq_spread(std::move(v), most);
        return std::to_string(s.count) + " " + std::to_string(s.least) + " " + std::to_string(s.median) + " " + std::to_string(s.p99) + " " + std::to_string(s.most) + " " + std::to_string(s.over);
    };
    std::vector<u64> hundred;
    for (u64 i = 1; i <= 100; ++i) hundred.push_back(101 - i);
    check("a hundred", of(hundred, 90), "100 1 50 99 100 10");
    check("one", of({7}), "1 7 7 7 7 0");
    check("none", of({}), "0 0 0 0 0 0");
}

static void files() {
    IrqSpec s;
    std::string why;
    const auto wrong = [&](const std::string& text) { return why.clear(), irq_spec_read(text, &s, &why) ? std::string("read") : why; };
    check("no interrupts", wrong("{}"), "no \"interrupts\": each a { \"request\": its signal, \"handler\": its function }");
    check("no request", wrong(R"({"interrupts": [{"name": "a"}]})"), "interrupt 1 has no \"request\": the signal that asks for it");
    check("half a bus", wrong(R"({"interrupts": [{"request": "a"}], "buses": [{"request": "b"}]})"), "bus 1 needs a \"request\" (it is asked for) and a \"done\" (it has answered)");
    check("half a core", wrong(R"({"interrupts": [{"request": "a"}], "core": {"pc": "b"}})"), "\"core\" needs \"retired\" (an instruction has ended) and \"pc\" (its address)");
    check("two", wrong("{\"interrupts\": [\n{\"request\": \"a\"},\n{\"request\": \"b\", \"handler\": \"h\"}]}"), "read");
    check("its line, and a name", s.interrupts.size() == 2 ? std::to_string(s.interrupts[1].line) + s.interrupts[1].name : "", "3h");
    // One to begin with, from a dump and a program.
    const std::shared_ptr<const Wave> w = opened(here + "/runs/seed1.fst");
    const std::string first = irq_spec_guess(w.get(), {"main", "uart_isr", "timer_isr"});
    check("guessed", first, "{\n  \"interrupts\": [\n    { \"name\": \"irq_timer\", \"request\": \"tb.irq_timer\", \"handler\": \"timer_isr\" }\n  ],\n  \"buses\": [\n"
          "    { \"name\": \"tb.dma\", \"request\": \"tb.dma_valid\", \"done\": \"tb.dma_ready\", \"other\": true },\n    { \"name\": \"tb.mem\", \"request\": \"tb.mem_valid\", \"done\": \"tb.mem_ready\" },\n"
          "    { \"name\": \"tb.pcpi\", \"request\": \"tb.pcpi_valid\", \"done\": \"tb.pcpi_ready\" }\n  ]\n}\n");
    check("with nothing to go by", wrong(irq_spec_guess(nullptr, {})), "read");
}

static void runs() {
    const std::shared_ptr<const Elf> elf = program("riscv.elf");
    const IrqProgram p{[&](const std::string& name, u64* at) {
                           for (const ElfSymbol& s : elf->symbols())
                               if (s.name == name) return *at = s.value, true;
                           return false;
                       },
                       {}};
    // (The numbers are those a script of its own counted from the same runs' VCD.)
    std::vector<IrqRun> all;
    for (u32 seed = 1; seed <= 4; ++seed) {
        const std::string path = here + "/runs/seed" + std::to_string(seed) + ".fst";
        const std::shared_ptr<const Wave> w = opened(path);
        all.push_back(irq_measure(*w, spec_of(R"({"interrupts": [{"name": "timer", "request": "irq_timer", "handler": "timer_isr"}],
            "buses": [{"name": "memory", "request": "mem_valid", "done": "mem_ready"}, {"name": "DMA", "request": "dma_valid", "done": "dma_ready", "other": true}]})"), p));
        for (IrqHit& h : all.back().hits) h.run = seed - 1;
    }
    check("PicoRV32's core and buses", all[0].core + ": " + all[0].buses[0] + ", " + all[0].buses[1], "RVFI in tb: memory, DMA");
    const IrqTotal t = irq_total(all, 0, 0);
    const auto spread = [](const IrqSpread& s) { return std::to_string(s.count) + " " + std::to_string(s.least) + ".." + std::to_string(s.median) + ".." + std::to_string(s.most); };
    check("four runs", std::to_string(t.requests) + " asked; " + spread(t.all) + "; " + spread(t.quiet) + "; " + spread(t.waited) + "; " + spread(t.contended), "50 asked; 48 55..60..88; 0 0..0..0; 24 55..56..64; 24 57..69..88");
    std::string longest;
    for (size_t i = 0; i < 3; ++i) longest += std::to_string(t.longest[i]->cycles) + " in run " + std::to_string(t.longest[i]->run) + " at " + std::to_string(t.longest[i]->at) + "; ";
    check("the longest", longest, "88 in run 0 at 12475000; 88 in run 0 at 59665000; 85 in run 3 at 6105000; ");
    u64 counted = 0;
    for (const auto& [_, n] : t.bars) counted += n;
    check("every one in a bar", std::to_string(counted), std::to_string(t.all.count));
}

// An assertion as it is written (waveflow.hpp), whole or cut short, and
// the one at a line of a source with the clock of the block it is in.
static void assertions() {
    const auto read = [](const std::string& text) {
        WaveProperty p;
        std::string why;
        return wave_property(text, &p, &why) ? p.clock + " / " + p.disable + " / " + p.ante + " / " + p.cons + " / " + std::to_string(p.delay) : "no: " + why;
    };
    check("an assertion", read("assert property (@(posedge clk) disable iff (rst) req |-> ##2 ack);"), "clk / rst / req / ack / 2");
    check("signals named after operators", read("assert property (@(posedge clk) ack_within_window |-> ##1 until_done);"), "clk /  / ack_within_window / until_done / 1");
    check("the operator itself", read("assert property (@(posedge clk) a within b);"), "no: Only a ## delay before the consequent is explained yet, not within");
    check("until_with", read("assert property (@(posedge clk) a until_with b);"), "no: Only a ## delay before the consequent is explained yet, not until_with");
    check("disable iff not closed", read("disable iff (rst req |-> ack"), "no: disable iff ( with no ) to close it");
    check("disable iff not closed, no more", read("disable iff ("), "no: disable iff ( with no ) to close it");
    const auto at = [](const std::string& src, u32 line) {
        std::string clock;
        bool comb = false;
        const std::string text = wave_property_at(src, line, &clock, &comb);
        return text + " by " + (comb ? "*" : clock);
    };
    const std::string src = "always @(posedge clk) begin\n    assert (a == b);\nend\nalways_comb\n    assert (c);\n";
    check("at its line", at(src, 2) + "; " + at(src, 5), "assert (a == b) by posedge clk; assert (c) by *");
    check("at a line that starts with always, the first", at("always @(posedge clk) a <= b;\n", 1), "always @(posedge clk) a <= b by ");
    check("at one after another", at("always @(posedge clk) a <= b;\nalways @(negedge ck2) c <= d;\n", 2), "always @(negedge ck2) c <= d by posedge clk");
}

// An assertion with literals of every form, explained on a dump: each read
// whole, not its digits as a signal's name.
static void explained() {
    Wave w;
    VcdReader r(&w);
    r.feed("$timescale 1ns $end\n$scope module tb $end\n$var wire 1 ! clk $end\n$var wire 8 \" d [7:0] $end\n$upscope $end\n$enddefinitions $end\n"
           "#0\n0!\nb10100101 \"\n#5\n1!\n#10\n0!\nb00000001 \"\n#15\n1!\n#20\n0!\n");
    r.finish();
    const auto why = [&](const std::string& text) {
        WaveProperty p;
        std::string no;
        if (!wave_property(text, &p, &no)) return "no: " + no;
        const WaveExplained e = wave_explain(w, p, "tb", 20);
        if (!e.failed) return "held: " + e.why;
        std::string s = "failed at " + std::to_string(e.to_time) + ":";
        for (const WaveCause& c : e.causes) s += " " + c.path + "=" + c.value;
        return s;
    };
    const std::string want = why("assert property (@(posedge clk) d == 165);");
    check("failed", want.substr(0, 13), "failed at 15:");
    for (const char* literal : {"8'hA5", "8'ha5", "'hA5", "8'b1010_0101", "0xA5", "8'd165"}) check(literal, why(std::string("assert property (@(posedge clk) d == ") + literal + ");"), want);
    // An attempt over several clocks, its disable up for one of those between and down again at the last: cancelled.
    const auto pulse = [&](bool reset) {
        Wave o;
        VcdReader vr(&o);
        vr.feed(std::string("$timescale 1ns $end\n$scope module tb $end\n$var wire 1 ! clk $end\n$var wire 1 r rst $end\n$var wire 1 q req $end\n$var wire 1 a ack $end\n$upscope $end\n$enddefinitions $end\n") +
                "#0\n0!\n0r\n1q\n0a\n#5\n1!\n#10\n0!\n0q\n" + (reset ? "1r\n" : "") + "#15\n1!\n#20\n0!\n0r\n#25\n1!\n#30\n0!\n#35\n1!\n#40\n0!\n");
        vr.finish();
        WaveProperty p;
        std::string no;
        if (!wave_property("assert property (@(posedge clk) disable iff (rst) req |-> ##3 ack);", &p, &no)) return no;
        return std::string(wave_explain(o, p, "tb", 40).failed ? "failed" : "held");
    };
    check("no reset: failed; a reset between: not", pulse(false) + ", " + pulse(true), "failed, held");
}

int main(int argc, char** argv) {
    here = argc > 1 ? argv[1] : "tests/custominsn";
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    assertions();
    explained();
    picorv32();
    others();
    known();
    spread();
    files();
    runs();
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("coretrace: all passed\n");
    return failed ? 1 : 0;
}

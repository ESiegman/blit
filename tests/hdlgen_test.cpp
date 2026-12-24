// Verilog written by Veryl, Amaranth and SpinalHDL traced back to its
// sources (hdlgen.hpp): the files of tests/hdlgen, a counter in each, are
// what the real tools wrote (Veryl 0.23.0, Amaranth 0.5.10, SpinalHDL
// 1.15.1), one path aside.
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>

#include "hdlgen.hpp"

using namespace blit;

static int failed = 0;
static std::string root;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string slurp(const std::string& name) {
    std::ifstream in(root + "/" + name, std::ios::binary);
    std::string s{std::istreambuf_iterator<char>(in), {}};
    for (size_t p; (p = s.find("@ROOT@")) != std::string::npos;) s.replace(p, 6, "/work/amaranth");
    return s;
}

// A design: its generated files and its originals, each by its name under /work.
struct Design {
    std::vector<HdlMadeFile> made;
    HdlTexts from;
    std::shared_ptr<const HdlIndex> ix;
    std::unique_ptr<HdlOrigins> origins;

    void add_made(const std::string& path, std::string text, std::string map = {}) {
        const std::string mp = hdl_map_path(path, text);
        made.push_back({path, std::move(text), mp, std::move(map)});
    }
    void link() {
        std::vector<std::pair<std::string, std::string>> files;
        for (const HdlMadeFile& m : made) files.push_back({m.path, m.text});
        origins = std::make_unique<HdlOrigins>(made.empty() ? nullptr : std::make_shared<HdlIndex>(hdl_index(files)), made, std::make_shared<HdlTexts>(from));
        ix = origins->index();
    }
    // A place, without /work/, and what its line says.
    std::string say(const HdlPlace& p) const {
        return (p.file.starts_with("/work/") ? p.file.substr(6) : p.file) + ":" + std::to_string(p.line) + ":" + std::to_string(p.col) + " " + origins->line_text(p);
    }
    // Where a path of the waves is declared in the originals.
    std::string path(const std::string& p) const {
        HdlPlace at, from_at;
        std::string what;
        if (!hdl_path_place(*ix, p, &at, &what)) return "none";
        origins->place(at, &from_at);
        return say(from_at);
    }
    std::string place(const std::string& file, u32 line, u32 col = 0) const {
        HdlPlace at;
        return origins->place({"/work/" + file, line, col}, &at) ? say(at) : "none";
    }
    // What a line of an original names, by each module made from the one it is in.
    std::string names(const std::string& file, u32 line) const {
        std::string out, text;
        const std::string& whole = from.at("/work/" + file);
        size_t at = 0;
        for (u32 l = 1; l < line; ++l) at = whole.find('\n', at) + 1;
        text = whole.substr(at, whole.find('\n', at) - at);
        for (const HdlModule* m : origins->made_here("/work/" + file, line)) {
            out += (out.empty() ? "" : "; ") + m->name + ":";
            for (const HdlOrigins::Named& n : origins->names(*m, "/work/" + file, line, text)) out += " " + n.written + "=" + n.made + (n.instance ? "*" : "");
        }
        return out;
    }
    std::string made_at(const std::string& file, u32 line) const {
        std::string out;
        for (const HdlPlace& p : origins->made_places("/work/" + file, line)) out += (out.empty() ? "" : ", ") + p.file.substr(6) + ":" + std::to_string(p.line);
        return out;
    }
};

static void veryl() {
    Design d;
    for (const char* f : {"counter", "top", "tb", "tb2"}) {
        const std::string sv = std::string("veryl/target/") + f + ".sv", src = std::string("veryl/src/") + f + ".veryl";
        d.add_made("/work/" + sv, slurp(sv), slurp(sv + ".map"));
        d.from["/work/" + src] = slurp(src);
    }
    d.link();
    check("veryl: a test of its own, not in the Verilog", d.path("test_native.dut.total"), "veryl/src/top.veryl:6:9 var total: logic<4>;");
    check("veryl: its tops", d.ix->tops.empty() ? "" : d.ix->tops.back(), "test_native");
    check("veryl: its own dump's module none", std::none_of(d.ix->tops.begin(), d.ix->tops.end(), [](const std::string& n) { return n == "__veryl_wavedump"; }) ? "none" : "one", "none");
    check("veryl: a register", d.path("test_native.dut.u_counter.value"), "veryl/src/counter.veryl:10:9 var value: logic<WIDTH>;");
    check("veryl: a port", d.path("test_native.dut.u_counter.en"), "veryl/src/counter.veryl:7:5 en   : input  logic       ,");
    check("veryl: a clock", d.path("counter_Top.clk"), "veryl/src/top.veryl:2:5 clk: input  clock   ,");
    check("veryl: an instance", d.path("counter_Top.u_counter"), "veryl/src/top.veryl:8:10 inst u_counter: Counter #(");
    check("veryl: a module", d.path("counter_Counter"), "veryl/src/counter.veryl:2:12 pub module Counter #(");
    check("veryl: an assignment", d.place("veryl/target/counter.sv", 16, 13), "veryl/src/counter.veryl:16:13 value += 1;");
    check("veryl: a test in SystemVerilog", d.place("veryl/target/tb.sv", 15, 5), "veryl/src/tb.veryl:7:5 always #5 clk = ~clk;");
    check("veryl: what a line names", d.names("veryl/src/counter.veryl", 16), "counter_Counter: value=value");
    check("veryl: an instance's line", d.names("veryl/src/top.veryl", 8), "counter_Top: u_counter=u_counter*");
    check("veryl: what a line made", d.made_at("veryl/src/counter.veryl", 16), "veryl/target/counter.sv:16");
    // A bundle has no map: its module is known by its names.
    Design b;
    b.add_made("/work/veryl/all.sv", "// one file\n" + slurp("veryl/target/counter.sv").substr(0, slurp("veryl/target/counter.sv").find("//# ")));
    b.from["/work/veryl/src/counter.veryl"] = slurp("veryl/src/counter.veryl");
    b.link();
    check("veryl: a bundle's register", b.path("counter_Counter.value"), "veryl/src/counter.veryl:10:9 var value: logic<WIDTH>;");
    check("veryl: a bundle's line", b.names("veryl/src/counter.veryl", 13), "counter_Counter:");
    // Before a build: from its sources alone.
    b.from["/work/veryl/src/top.veryl"] = slurp("veryl/src/top.veryl");
    b.from["/work/veryl/src/tb2.veryl"] = slurp("veryl/src/tb2.veryl");
    b.made.clear();
    b.link();
    check("veryl: not built", b.path("test_native.dut.u_counter.value"), "veryl/src/counter.veryl:10:9 var value: logic<WIDTH>;");
    check("veryl: not built, its tops", b.ix->tops.empty() ? "" : b.ix->tops.front(), "test_native");
}

static void amaranth() {
    Design d;
    d.add_made("/work/amaranth/top.v", slurp("amaranth/top.v"));
    d.from["/work/amaranth/counter.py"] = slurp("amaranth/counter.py");
    d.from["/work/amaranth/sim_counter.py"] = slurp("amaranth/sim_counter.py");
    d.link();
    // (yosys gives value, count and led one place, count's: each is its own here)
    check("amaranth: a register", d.path("bench.top.u_counter.value"), "amaranth/counter.py:16:9 value = Signal(self.width)");
    check("amaranth: a port", d.path("bench.top.u_counter.count"), "amaranth/counter.py:11:14 \"count\": Out(width),");
    check("amaranth: a port of an annotation", d.path("bench.top.led"), "amaranth/counter.py:24:5 led: Out(4)");
    check("amaranth: a clock, its library's", d.path("bench.top.u_counter.clk"), "amaranth/counter.py:6:7 class Counter(wiring.Component):");
    check("amaranth: an instance", d.path("bench.top.u_counter"), "amaranth/counter.py:28:22 m.submodules.u_counter = counter = Counter(4)");
    check("amaranth: an instance's name on a line", d.names("amaranth/counter.py", 31), "top: counter=u_counter*");
    check("amaranth: what a line names", d.names("amaranth/counter.py", 18), "\\top.u_counter: value=value value=value");
    check("amaranth: self", d.names("amaranth/counter.py", 19), "\\top.u_counter: count=count value=value");
    check("amaranth: a signature's line", d.names("amaranth/counter.py", 11), "\\top.u_counter: count=count");
    HdlPlace at;
    std::string adder;
    const std::string v = slurp("amaranth/top.v");
    auto line = [&](std::string_view starts) {
        const size_t p = v.find("\n" + std::string(starts));
        return p == std::string::npos ? 0 : static_cast<u32>(std::count(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(p), '\n') + 2);
    };
    check("amaranth: a sum", d.place("amaranth/top.v", line("  assign \\$1  =")), "amaranth/counter.py:18:13 m.d.sync += value.eq(value + 1)");
    check("amaranth: what the sum reads", d.place("amaranth/top.v", line("  assign \\$1  ="), 17), "amaranth/counter.py:18:25 m.d.sync += value.eq(value + 1)");
    check("amaranth: a register written, its process said to be its declaration's", d.place("amaranth/top.v", line("    value <="), 5), "amaranth/counter.py:18:25 m.d.sync += value.eq(value + 1)");
    check("amaranth: an assignment nothing is said of", d.place("amaranth/top.v", line("  assign count = value"), 10), "amaranth/counter.py:19:26 m.d.comb += self.count.eq(value)");
    check("amaranth: what a line made, nothing saying so", d.made_at("amaranth/counter.py", 19), "amaranth/top.v:" + std::to_string(line("  assign count = value")));
    check("amaranth: an instance's port assigned", d.place("amaranth/top.v", line("  assign en = 1'h1"), 10), "amaranth/counter.py:31:21 counter.en.eq(1),");
    d.made.clear();
    d.link();
    check("amaranth: not made, its top", d.path("bench.top.led"), "amaranth/counter.py:24:5 led: Out(4)");
    check("amaranth: not made", d.path("bench.top.u_counter.value"), "amaranth/counter.py:16:9 value = Signal(self.width)");
}

static void spinal() {
    Design d;
    const std::string src = "spinal/hw/spinal/counter/Counter.scala", v = "spinal/hw/gen/Top.v";
    d.add_made("/work/" + v, slurp(v));
    d.from["/work/" + src] = slurp(src);
    d.link();
    check("spinal: a register", d.path("TOP.Top.uCounter.value"), src + ":12:7 val value = Reg(UInt(width bits)) init 0");
    check("spinal: a port of the design's, in Verilator's own scope", d.path("TOP.io_led"), src + ":21:9 val led = out UInt (4 bits)");
    check("spinal: a port", d.path("TOP.Top.uCounter.io_en"), src + ":8:9 val en = in Bool()");
    check("spinal: an instance", d.path("TOP.Top.uCounter"), src + ":24:7 val uCounter = Counter(4)");
    check("spinal: a module", d.path("Counter"), src + ":6:12 case class Counter(width: Int) extends Component {");
    check("spinal: a wire to an instance's port", d.path("TOP.Top.uCounter_io_count"), src + ":24:7 val uCounter = Counter(4)");
    check("spinal: an assignment, by its comment", d.place(v, 22), src + ":27:3 io.led := total");
    check("spinal: an assignment in its library", d.place(v, 21), src + ":26:7 val total = CombInit(uCounter.io.count)");
    check("spinal: what a line names", d.names(src, 13), "Counter: io.en=io_en");
    check("spinal: an instance's port", d.names(src, 26), "Top: total=total uCounter.io.count=uCounter_io_count");
    check("spinal: a port's own line", d.names(src, 8), "Counter: en=io_en");
    check("spinal: what a line made", d.made_at(src, 14), v + ":41");
    // The simulator's copy, with no comments, taken for the design; the one
    // written with them has the same modules, and is read by itself.
    const std::string copy = "spinal/simWorkspace/Top/rtl/Top.v";
    d.made.clear();
    d.add_made("/work/" + copy, slurp(copy));
    d.add_made("/work/" + v, slurp(v));
    d.link();
    check("spinal: which of the two is the design's", d.ix->modules.at("Counter").at.file, "/work/" + copy);
    check("spinal: an assignment with no comment", d.place(copy, 41, 9), src + ":14:5 value := value + 1");
    check("spinal: the same in the other", d.place(v, 41, 9), src + ":14:5 value := value + 1");
    check("spinal: a declaration in the other", d.place(v, 33, 23), src + ":12:7 val value = Reg(UInt(width bits)) init 0");
    d.made.pop_back();
    d.link();
    check("spinal: what a line made, no comment saying so", d.made_at(src, 16), copy + ":35");
    d.made.clear();
    d.link();
    check("spinal: not made", d.path("TOP.Top.uCounter.io_count"), src + ":9:9 val count = out UInt (width bits)");

    // With no line comments (the default), a second one of a class, a
    // trait's names, an Area's, a bus's, and a name the bundle has too.
    Design e;
    const std::string s = "/work/a/hw/Fifo.scala";
    e.from[s] = R"(package a
import spinal.core._

trait Busy { this: Component =>
  val busy = Bool()
}
class Fifo(depth: Int) extends Component with Busy {
  val io = new Bundle {
    val push = slave Stream (UInt(8 bits))
    val count = out UInt (4 bits)
  }
  val count = Reg(UInt(4 bits)) init 0  // { not a brace
  val ptr = new Area {
    val head = Reg(UInt(3 bits))
    when(io.push.valid) { head := head + 1 }
  }
  io.count := count
  busy := ptr.head =/= 0
}
)";
    e.add_made("/work/a/gen/Fifo.v", R"(// Generator : SpinalHDL v1.15.1    git head : 29acb00d94a438b959655fc7db981ac734c2d27c
module Fifo_1 (
  input  wire          io_push_valid,
  output wire [3:0]    io_count,
  input  wire          clk
);
  wire                 busy;
  reg        [3:0]    count;
  reg        [2:0]    ptr_head;
  assign io_count = count;
  assign busy = (ptr_head != 3'b000);
endmodule
)");
    e.link();
    check("spinal: a second one of a class", e.path("Fifo_1"), "a/hw/Fifo.scala:7:7 class Fifo(depth: Int) extends Component with Busy {");
    check("spinal: a trait's", e.path("Fifo_1.busy"), "a/hw/Fifo.scala:5:7 val busy = Bool()");
    check("spinal: an Area's", e.path("Fifo_1.ptr_head"), "a/hw/Fifo.scala:14:9 val head = Reg(UInt(3 bits))");
    check("spinal: a part of a bus", e.path("Fifo_1.io_push_valid"), "a/hw/Fifo.scala:9:9 val push = slave Stream (UInt(8 bits))");
    check("spinal: an assignment with nothing said of it", e.place("a/gen/Fifo.v", 10), "a/hw/Fifo.scala:17:3 io.count := count");
    check("spinal: a name its bundle has too", e.names("a/hw/Fifo.scala", 17), "Fifo_1: io.count=io_count count=count");
    check("spinal: in its Area", e.names("a/hw/Fifo.scala", 15), "Fifo_1: io.push.valid=io_push_valid head=ptr_head head=ptr_head");
    check("spinal: a trait's line", e.names("a/hw/Fifo.scala", 5), "Fifo_1: busy=busy");
    HdlOrigins::Named n;
    const HdlModule* m = &e.ix->modules.at("Fifo_1");
    check("spinal: the name at the cursor", e.origins->name_at(*m, s, 18, "  busy := ptr.head =/= 0", 13, &n) ? n.made : "none", "ptr_head");
}

static void known() {
    check("a Python file of no hardware", hdl_frontend_of("a.py", std::make_unique<std::string>("import os\n").get()) ? "yes" : "no", "no");
    check("a Scala file of no hardware", hdl_frontend_of("a.scala", std::make_unique<std::string>("object A extends App\n").get()) ? "yes" : "no", "no");
    check("Verilog written by hand", hdl_frontend_wrote("module a;\nendmodule\n") ? "yes" : "no", "no");
    auto in = [](std::vector<std::string> names, const std::string& text) {
        std::string out;
        for (const HdlFrontend* f : hdl_frontends_in(names, [&](const std::string&) { return text; })) out += f->name;
        return out;
    };
    check("a Veryl project", in({"Veryl.toml"}, ""), "Veryl");
    check("an Amaranth project", in({"pyproject.toml"}, "dependencies = [\"amaranth~=0.5\"]"), "Amaranth");
    check("a SpinalHDL project", in({"build.sbt"}, "\"com.github.spinalhdl\" %% \"spinalhdl-core\""), "SpinalHDL");
    check("a Scala project of no hardware", in({"build.sbt"}, "name := \"web\""), "");
    check("a map elsewhere", hdl_map_path("/a/b/c.sv", "endmodule\n//# sourceMappingURL=../map/c.sv.map\n"), "/a/map/c.sv.map");
    // Python that a reader could trip on.
    Design d;
    d.from["/work/x.py"] = R"py(from amaranth import *
class Plain:
    """class Not(Component):
    en: Out(1)"""
    x = 1
class Fifo(Elaboratable):
    def __init__(self):
        self.level = Signal(4); self.go = Signal(
            name="start")
    def elaborate(self, platform):
        m = Module()
        inner = Inner()
        m.submodules["core"] = inner
        m.submodules += Inner()
        return m
class Inner(Elaboratable):
    def elaborate(self, platform):
        a = b = Signal()
        return Module()
)py";
    d.link();
    std::string all;
    for (const auto& [name, m] : d.ix->modules) {
        all += name + "(";
        for (const auto& [s, at] : m.signals) all += s + "@" + std::to_string(at.line) + " ";
        for (const HdlInstance& x : m.instances) all += x.name + ":" + x.module + "@" + std::to_string(x.at.line) + " ";
        all += ") ";
    }
    check("amaranth: a file's classes, the one nothing instantiates its top", all, "Inner(a@18 b@18 ) top(level@8 m@11 start@8 U$1:Inner@14 core:Inner@13 ) ");
}

// The lines of Veryl's own tests, which it names but gives no place of.
static void tests_of_its_own() {
    std::string text;
    if (FILE* f = std::fopen((root + "/veryl/src/tb2.veryl").c_str(), "rb")) {
        char b[4096];
        for (size_t n; (n = std::fread(b, 1, sizeof b, f)) > 0;) text.append(b, n);
        std::fclose(f);
    }
    std::string all;
    for (const char* said : {"led is wrong", "led is wrong again", "", "another"}) {
        HdlPlace at;
        all += hdl_veryl().test_at(text, "test_native", said, &at) ? std::to_string(at.line) + ":" + std::to_string(at.col) + " " : "no ";
    }
    HdlPlace at;
    all += hdl_veryl().test_at(text, "test_nati", "led is wrong", &at) ? "yes" : "no";
    check("veryl: where a test says a message, else the test", all, "10:29 12:29 1:8 1:8 no");
}

int main(int argc, char** argv) {
    root = argc > 1 ? argv[1] : "tests/hdlgen";
    veryl();
    amaranth();
    spinal();
    known();
    tests_of_its_own();
    if (!failed) std::printf("hdlgen: all passed\n");
    return failed ? 1 : 0;
}

// HDL sources read as statements a simulation can stop at, and
// SystemVerilog's written with a call of blit's before each (simprobe.hpp):
// where the calls go and where they must not, what each stop is of, where a
// breakpoint on a line is, and VHDL's read the same.
#include "simprobe.hpp"

#include <cstdio>
#include <string>
#include <vector>

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

struct Made {
    ProbeDesign d;
    std::string text, why;
    bool left = false;
};
static Made sv(const std::string& text, ProbeCall call = ProbeCall::kDpi, const ProbeWaves& waves = {}) {
    std::vector<ProbeSource> s(1);
    s[0].path = "/p/a.sv";
    SvMacros m;
    Made out;
    if (!sv_preprocess(s[0].path, text, {}, &m, &s[0].read, &out.why)) return out;
    sv_probe(&s, call, &out.d, waves);
    out.text = s[0].text, out.left = s[0].left, out.why = s[0].why;
    return out;
}
static Made vhdl(const std::string& text) {
    Made out;
    vhdl_probe({{"/p/a.vhd", text}}, &out.d);
    return out;
}

// The lines that can be stopped at, each with what it is in.
static std::string sites(const ProbeDesign& d) {
    std::string o;
    for (const ProbeSite& s : d.sites) {
        const ProbeOwner& w = d.owners[s.owner];
        o += (o.empty() ? "" : " | ") + std::to_string(s.line) + " " + (w.shown.empty() ? w.name : w.shown);
    }
    return o;
}
static std::string lines(const ProbeDesign& d) {
    std::string o;
    for (const ProbeSite& s : d.sites) o += (o.empty() ? "" : " ") + std::to_string(s.line);
    return o;
}
static std::string at(const ProbeDesign& d, u32 line, const char* path = "/p/a.sv") {
    std::string why;
    const i64 n = d.at(path, line, &why);
    return n < 0 ? why : std::to_string(d.sites[static_cast<size_t>(n)].line);
}
static const char* const kCounter = R"(module counter #(parameter int W = 8) (input logic clk, rst_n, output logic [W-1:0] q);
  typedef enum logic [1:0] {IDLE, RUN = 2, LAST} state_t;
  state_t state;
  function automatic int twice(input int a);
    int t;
    t = a * 2;
    return t;
  endfunction
  always_ff @(posedge clk or negedge rst_n)
    if (!rst_n) q <= '0;
    else begin
      q <= twice(q);
      case (state)
        IDLE: state <= RUN;
        default: state <= IDLE;
      endcase
    end

  assign x = q[0];
endmodule
)";

static void processes() {
    const Made m = sv(kCounter);
    check("read", m.why, "");
    check("its statements, and what each is of", sites(m.d),
          "6 function twice | 7 function twice | 10 always_ff @(posedge clk or negedge rst_n) | 10 always_ff @(posedge clk or negedge rst_n) | 12 always_ff @(posedge clk or negedge rst_n) | "
          "13 always_ff @(posedge clk or negedge rst_n) | 14 always_ff @(posedge clk or negedge rst_n) | 15 always_ff @(posedge clk or negedge rst_n) | 19 assign x");
    const ProbeOwner& p = m.d.owners[m.d.sites[4].owner];
    check("the edges it waits for", p.edges.size() == 2 ? p.edges[0].signal + (p.edges[0].rising ? "+" : "-") + p.edges[1].signal + (p.edges[1].rising ? "+" : "-") : "?", "clk+rst_n-");
    check("where it is after one", std::to_string(p.clocked), "2");
    check("a call it makes", m.d.sites[4].calls.size() == 1 ? m.d.owners[m.d.sites[4].calls[0]].name : "?", "twice");
    std::string locals;
    for (const ProbeLocal& l : m.d.sites[0].locals) locals += l.name + ":" + l.type + " ";
    check("the variables in sight in the function", locals, "a:int t:int ");
    // Breakpoints.
    check("on a statement", at(m.d, 12), "12");
    check("on an `end`: the next", at(m.d, 9), "10");
    check("on a declaration, the first after it", at(m.d, 5), "6");
    check("after the last", at(m.d, 20), "nothing is done on this line or after it in its module");
    check("in a file it has not", at(m.d, 1, "/p/b.sv"), "this file is not one of the simulation's, or could not be made to stop");
    // The module.
    const ProbeModule* c = m.d.module("counter");
    check("a module", c ? "yes" : "no", "yes");
    if (!c) return;
    std::string ports;
    for (const auto& [n, way] : c->ports) ports += n + ":" + way + " ";
    check("ports", ports, "clk:input rst_n:input q:output ");
    check("an enumeration's values", std::string(m.d.named(*c, "state", 0)) + " " + std::string(m.d.named(*c, "state", 2)) + " " + std::string(m.d.named(*c, "state", 3)) + " " +
                                         std::string(m.d.named(*c, "state", 1)) + "." + std::string(m.d.named(*c, "q", 0)),
          "IDLE RUN LAST .");
}

// The source with the calls in it: the same once they are out, and none where one may not be.
static void written() {
    for (const auto& [what, text, want] : std::vector<std::tuple<std::string, std::string, std::string>>{
             {"a constant function, wherever it is called", "module m;\n  function int f(int n);\n    int k;\n    k = n + 1;\n    return k;\n  endfunction\n  localparam W = f(3);\n  initial begin\n    x = f(2);\n  end\nendmodule\n", "9"},
             {"a loop's head, a wait, a fork", "module m;\n  initial begin\n    for (int i = 0; i < 4; i++)\n      a[i] = 0;\n    fork\n      #5 b = 1;\n      begin c = 1; end\n    join_any\n    wait (b);\n    @(posedge clk);\n    disable fork;\n  end\nendmodule\n",
              "3 4 6 6 7 9 10 11"},
             {"declarations first", "module m;\n  initial begin : blk\n    int a, b = 2;\n    logic [3:0] c;\n    a = 1;\n  end\nendmodule\n", "5"},
             {"an assertion's own words", "module m;\n  property p; @(posedge clk) a |-> b; endproperty\n  assert property (p) else $error(\"x\");\n  always_comb begin\n    assert (a) else $error(\"y\");\n    z = a;\n  end\nendmodule\n", "5 5 6"},
             {"a class's methods", "class c;\n  rand int x;\n  constraint k { x inside {[1:3]}; }\n  function new(); x = 1; endfunction\n  task run(); #1; x = 2; endtask\nendclass\nmodule m; initial begin c h = new(); h.run(); end endmodule\n",
              "5 5 7"},
             {"a generate", "module m;\n  genvar g;\n  for (g = 0; g < 2; g++) begin : lane\n    always @(*) y[g] = a[g];\n    if (g == 1) assign z = 1;\n  end\nendmodule\n", "4 5"},
             {"a primitive and a table", "primitive p(o, a);\n  output o; input a;\n  table 0 : 1; 1 : 0; endtable\nendprimitive\nmodule m; initial x = 1; endmodule\n", "5"},
             {"case inside, unique if, casez", "module m;\n  always_comb unique case (a) inside\n    [1:3]: b = 1;\n    default: ;\n  endcase\n  always_comb unique if (a) b = 1; else if (c) b = 2;\nendmodule\n", "2 3 6 6 6"},
         }) {
        for (const ProbeCall call : {ProbeCall::kDpi, ProbeCall::kVpi}) {
            const Made m = sv(text, call);
            check(what + ", read", m.why, "");
            check(what, lines(m.d), want);
            const std::string name = call == ProbeCall::kDpi ? "blit_here(" : "$blit_at(";
            check(what + ", with calls", m.text.contains(name) ? "yes" : "no", "yes");
        }
    }
    check("a source that is none", sv("module m; initial begin x = 1; endmodule\n").left ? "left" : "written", "left");
    check("and one of nothing", sv("").left ? "left" : "written", "written");
    const Made w = sv("module tb;\n  initial x = 1;\nendmodule\n", ProbeCall::kVpi, {"tb", "/d/w.vcd"});
    check("told to dump its waves", w.text.contains("$dumpfile(\"/d/w.vcd\"); $dumpvars") ? "yes" : w.text, "yes");
    check("and it is no stop", lines(w.d), "2");
}

static void hierarchy() {
    const Made m = sv("module leaf(input a);\nendmodule\nmodule mid;\n  leaf l1(.a(x)), l2(.a(y));\nendmodule\nmodule tb;\n  for (genvar g = 0; g < 2; g++) begin : lane\n    mid #(.W(8)) u();\n  end\n  mid arr[3:0]();\nendmodule\n");
    u32 line = 0;
    const auto of = [&](const char* path) {
        const ProbeModule* p = m.d.of(path, "tb", &line);
        return p ? p->name + "@" + std::to_string(line) : std::string("none");
    };
    check("the top", of("tb"), "tb@0");
    check("in a generate's block", of("tb.lane[1].u"), "mid@8");
    check("the block itself: the module it is in", of("tb.lane[1]"), "tb@0");
    check("one further in", of("tb.lane[0].u.l2"), "leaf@4");
    check("one of an array", of("tb.arr[2]"), "mid@10");
}

static void vhdls() {
    const Made m = vhdl(R"(library ieee; use ieee.std_logic_1164.all;
entity Counter is
  generic (W : natural := 8);
  port (clk, rst : in std_logic; q : out std_logic_vector(W-1 downto 0));
end entity;
architecture rtl of counter is
  type state_t is (idle, run);
  signal state : state_t;
  function inc(a : integer) return integer is
    variable t : integer;
  begin
    t := a + 1;
    return t;
  end function;
begin
  main : process (clk, rst)
    variable n : integer := 0;
  begin
    if rst = '1' then
      state <= idle;
    elsif rising_edge(clk) then
      n := inc(n);
      case state is
        when idle => state <= run;
        when others => null;
      end case;
    end if;
  end process;
  q <= (others => '0') when state = idle else (others => '1');
  g : for i in 0 to 1 generate
    u : entity work.leaf port map (a => clk);
  end generate;
end architecture;
)");
    check("VHDL's statements", sites(m.d), "12 function inc | 13 function inc | 19 main: process (clk, rst) | 20 main: process (clk, rst) | 22 main: process (clk, rst) | 23 main: process (clk, rst) | "
                                           "24 main: process (clk, rst) | 25 main: process (clk, rst) | 29 q <=");
    check("a breakpoint on an `end if`: the next", at(m.d, 27, "/p/a.vhd"), "29");
    const ProbeModule* c = m.d.module("counter");
    check("an entity, in lower case", c ? "yes" : "no", "yes");
    if (c) check("its port and its generic", (c->ports.empty() ? "" : c->ports[0].first) + " " + (c->parameters.empty() ? "" : c->parameters[0]), "clk w");
    const ProbeOwner& p = m.d.owners[m.d.sites[2].owner];
    std::string edges;
    for (const ProbeOwner::Edge& e : p.edges) edges += e.signal + (e.rising ? "+" : "-");
    check("its clock's edge", edges, "clk+");
}

int main() {
    processes();
    written();
    hierarchy();
    vhdls();
    std::printf(failed ? "%d failed\n" : "all passed\n", failed);
    return failed != 0;
}

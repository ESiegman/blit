// A module as a schematic (schematic.hpp): what is wired and what is a stub,
// each by its own bits, and every driver of a tri-state bus; and a state
// machine's states named from the enum in its source (fsm.hpp).
// No font file: text is measured as a monospace font's would be.
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "fsm.hpp"
#include "netlist.hpp"
#include "schematic.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// A cell as yosys's JSON has it: its pins as "D i 4,5", a pin each.
static std::string cell(const std::string& name, const std::string& type, const std::vector<std::vector<std::string>>& pins) {
    std::string dirs, conns;
    for (const auto& p : pins) {
        dirs += (dirs.empty() ? "\"" : ", \"") + p[0] + "\": \"" + (p[1] == "o" ? "output" : "input") + "\"";
        conns += (conns.empty() ? "\"" : ", \"") + p[0] + "\": [" + p[2] + "]";
    }
    return "\"" + name + R"(": {"hide_name": 0, "type": ")" + type + R"(", "port_directions": {)" + dirs + "}, \"connections\": {" + conns + "}}";
}

// Its wires and stubs, sorted, one after another.
static std::string joined(const std::string& ports, const std::vector<std::string>& cells, const std::string& nets) {
    std::string all, why;
    for (const std::string& c : cells) all += (all.empty() ? "" : ", ") + c;
    Netlist nl;
    if (!netlist_parse(R"({"modules": {"top": {"attributes": {"top": "1"}, "ports": {)" + ports + "}, \"cells\": {" + all + "}, \"netnames\": {" + nets + "}}}}", &nl, &why)) return why;
    const DiagramFont font;
    DiagramStyle style;
    style.font = &font;
    Schematic s;
    if (!schematic_build(nl, nl.modules[0], {}, style, &s, &why)) return why;
    std::vector<std::string> lines;
    const std::string dump = schematic_dump(s);
    for (size_t at = 0; at < dump.size();) {
        const size_t nl_at = std::min(dump.find('\n', at), dump.size());
        const std::string l = dump.substr(at, nl_at - at);
        if (l.starts_with("wire ") || l.starts_with("stub ")) lines.push_back(l);
        at = nl_at + 1;
    }
    std::ranges::sort(lines);
    std::string out;
    for (const std::string& l : lines) out += (out.empty() ? "" : "; ") + l;
    return out;
}

static std::string states(const std::string& members, const std::vector<std::string>& codes) {
    Fsm f;
    f.signal = "state";
    for (const std::string& c : codes) f.states.push_back({"S" + c, c});
    const std::string line = "state_t state;";
    fsm_names_from_source(&f, line, "typedef enum logic [3:0] {" + members + "} state_t;\n" + line + "\n");
    std::string out;
    for (const FsmState& s : f.states) out += (out.empty() ? "" : " ") + s.name;
    return out;
}

// A node laid out at a place, as a port is.
static SchNode at(const char* name, float x, float y, float w) {
    SchNode n;
    n.name = name, n.x = x, n.y = y, n.w = w, n.h = 20;
    return n;
}

// The nodes h j k l go to in turn, from none.
static std::string steps(const Schematic& s, const char* keys) {
    std::string out;
    int on = -1;
    for (const char* k = keys; *k; ++k) {
        const int to = schematic_step(s, on, *k == 'l' ? 1 : *k == 'h' ? -1 : 0, *k == 'j' ? 1 : *k == 'k' ? -1 : 0);
        out += (out.empty() ? "" : " ") + (to < 0 ? "-" : s.nodes[static_cast<size_t>(to)].name);
        if (to >= 0) on = to;
    }
    return out;
}

int main() {
    // A counter, one bit of which clocks a register: the rest of it is wired all the same.
    const std::string clk = R"("clk": {"direction": "input", "bits": [2]})", clk_net = R"("clk": {"bits": [2]})";
    const std::string count = R"(, "count": {"bits": [10, 11, 12, 13]}, "slow": {"bits": [20, 21]})";
    check("a bit that clocks", joined(clk,
                                      {cell("cnt", "$dff", {{"CLK", "i", "2"}, {"D", "i", "30, 31, 32, 33"}, {"Q", "o", "10, 11, 12, 13"}}),
                                       cell("sum", "$add", {{"A", "i", "10, 11, 12, 13"}, {"B", "i", "\"1\""}, {"Y", "o", "30, 31, 32, 33"}}),
                                       cell("div", "$dff", {{"CLK", "i", "13"}, {"D", "i", "40"}, {"Q", "o", "41"}})},
                                      clk_net + count),
          "stub sum.B 1'b1; wire clk.clk -> cnt.CLK clk; wire cnt.Q -> div.CLK count [3] ripper; wire cnt.Q -> sum.A count :4; wire sum.Y -> cnt.D :4");
    // Two registers on that bit: a stub each by its name, and the adder's wire stays.
    check("a bit that clocks two", joined(clk,
                                          {cell("cnt", "$dff", {{"CLK", "i", "2"}, {"D", "i", "30, 31, 32, 33"}, {"Q", "o", "10, 11, 12, 13"}}),
                                           cell("sum", "$add", {{"A", "i", "10, 11, 12, 13"}, {"B", "i", "\"1\""}, {"Y", "o", "30, 31, 32, 33"}}),
                                           cell("d0", "$dff", {{"CLK", "i", "13"}, {"D", "i", "40"}, {"Q", "o", "41"}}), cell("d1", "$dff", {{"CLK", "i", "13"}, {"D", "i", "42"}, {"Q", "o", "43"}})},
                                          clk_net + count),
          "stub cnt.Q count[3] over; stub d0.CLK count[3]; stub d1.CLK count[3]; stub sum.B 1'b1; wire clk.clk -> cnt.CLK clk; wire cnt.Q -> sum.A count :4; wire sum.Y -> cnt.D :4");
    // Two clocks out of one pin, each by its own net's name; a clock's enable is wired.
    check("each by its own net", joined(clk,
                                        {cell("pll", "PLL", {{"I", "i", "2"}, {"O", "o", "5, 6"}, {"EN", "o", "7"}}), cell("a", "$dffe", {{"CLK", "i", "5"}, {"EN", "i", "7"}, {"D", "i", "50"}, {"Q", "o", "51"}}),
                                         cell("b", "$dffe", {{"CLK", "i", "5"}, {"EN", "i", "7"}, {"D", "i", "52"}, {"Q", "o", "53"}}), cell("c", "$dff", {{"CLK", "i", "6"}, {"D", "i", "54"}, {"Q", "o", "55"}}),
                                         cell("d", "$dff", {{"CLK", "i", "6"}, {"D", "i", "56"}, {"Q", "o", "57"}})},
                                        clk_net + R"(, "fast": {"bits": [5]}, "slow": {"bits": [6]}, "clk_en": {"bits": [7]})"),
          "stub a.CLK fast; stub b.CLK fast; stub c.CLK slow; stub d.CLK slow; stub pll.O fast, slow; wire clk.clk -> pll.I clk; wire pll.EN -> a.EN clk_en; wire pll.EN -> b.EN clk_en");
    // Both drivers of a tri-state bus.
    check("a tri-state bus", joined(R"("a": {"direction": "input", "bits": [2, 3]}, "b": {"direction": "input", "bits": [4, 5]}, "ea": {"direction": "input", "bits": [6]}, "eb": {"direction": "input", "bits": [7]},
                                       "bus": {"direction": "output", "bits": [8, 9]})",
                                    {cell("ta", "$tribuf", {{"A", "i", "2, 3"}, {"EN", "i", "6"}, {"Y", "o", "8, 9"}}), cell("tb", "$tribuf", {{"A", "i", "4, 5"}, {"EN", "i", "7"}, {"Y", "o", "8, 9"}})},
                                    R"("bus": {"bits": [8, 9]})"),
          "wire a.a -> ta.A :2; wire b.b -> tb.A :2; wire ea.ea -> ta.EN; wire eb.eb -> tb.EN; wire ta.Y -> bus.bus bus :2; wire tb.Y -> bus.bus bus :2");

    // h j k l: two inputs, the lower one's box wider, a cell and an output, in the order a yosys has them.
    Schematic s;
    s.nodes = {at("led", 300, 12, 40), at("clk", 0, 0, 30), at("reset", 0, 40, 50), at("cell", 120, 10, 100)};
    check("from none: the top left; l: the next column, not the box below", steps(s, "lll"), "clk cell led");
    check("down the column, and back up", steps(s, "ljk"), "clk reset clk");
    check("nothing to the side", steps(s, "lh"), "clk -");

    check("states counted up", states("IDLE, RUN = 2'd2, STOP", {"0000", "0010", "0011"}), "IDLE RUN STOP");
    check("states written as shifts", states("IDLE = 1 << 0, RUN = 1 << 1, STOP = (4'b1 << 2), LAST = RUN + STOP", {"0001", "0010", "0100", "0110"}), "IDLE RUN STOP LAST");
    // (One of a parameter's value, or with x in it, is not known, nor is the next, counted on from it.)
    check("states not known", states("IDLE, RUN = FIRST, STOP, BAD = 4'bxx01, NEXT, LAST = 3", {"0000", "0001", "0010", "0011"}), "IDLE S0001 S0010 LAST");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("schematic: all passed\n");
    return failed ? 1 : 0;
}

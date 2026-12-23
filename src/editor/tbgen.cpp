#include "tbgen.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>

#include "hdltokens.hpp"

namespace blit {

namespace {

std::string lower(std::string_view s) {
    std::string o(s);
    for (char& c : o) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return o;
}

std::set<std::string> names_in(std::string_view text) {
    std::set<std::string> out;
    for (const HdlTok& t : verilog_tokens(text))
        if (t.ident) out.insert(t.text);
    return out;
}

// The packages' names a module's header can see: imported before any
// module, or in its own header; and its first port that is an interface.
void read_header(std::string_view source, const HdlIndex& ix, TbPlan* p) {
    const std::vector<HdlTok> t = verilog_tokens(source);
    bool inside = false;  // (in a module that is not this one, or a package)
    for (size_t i = 0; i + 1 < t.size(); ++i) {
        const std::string& w = t[i].text;
        if (w == "endmodule" || w == "endpackage" || w == "endinterface" || w == "endprogram") inside = false;
        if (w == "package" || w == "interface" || w == "program") inside = true;
        if (w == "import" && !inside)
            for (size_t k = i + 1; k < t.size() && t[k].text != ";"; ++k)
                if (t[k].ident) {  // (pkg::name or pkg::*, however its marks are cut)
                    size_t e = k + 1;
                    while (e < t.size() && t[e].text != "," && t[e].text != ";") ++e;
                    std::string name;
                    for (size_t j = k; j < e; ++j) name += t[j].text;
                    if (name.find("::") != std::string::npos && std::ranges::find(p->imports, name) == p->imports.end()) p->imports.push_back(name);
                    k = e;
                    if (k >= t.size() || t[k].text == ";") break;
                }
        if (w != "module" && w != "macromodule") continue;
        size_t n = i + 1;
        while (n < t.size() && (t[n].text == "automatic" || t[n].text == "static")) ++n;
        if (n >= t.size() || t[n].text != p->module) {
            inside = true;
            continue;
        }
        // (its header: the imports, the parameters skipped, then the ports)
        for (size_t k = n + 1; k < t.size() && t[k].text != ";"; ++k) {
            if (t[k].text == "import") {
                std::string name;
                for (++k; k < t.size() && t[k].text != ";"; ++k) {
                    if (t[k].text == ",") p->imports.push_back(name), name.clear();
                    else name += t[k].text;
                }
                p->imports.push_back(name);
                continue;
            }
            if (t[k].text == "#") {
                k = hdl_skip_group(t, k + 1);
                continue;
            }
            if (t[k].text != "(") continue;
            const size_t close = hdl_skip_group(t, k);
            bool first = true;
            for (size_t j = k + 1; j < close; ++j) {
                if (first && t[j].ident && p->interface.empty()) {  // (bus_if.slave bus: a design's interface, or the keyword itself)
                    size_t e = j + 1;
                    while (e < close && t[e].text != "," && t[e].text != "[") ++e;
                    if (e > j + 1 && (t[j].text == "interface" || (t[j + 1].text == "." && !verilog_keyword(t[j].text)) || (t[j + 1].ident && ix.modules.contains(t[j].text)))) p->interface = t[e - 1].text;
                }
                first = t[j].text == ",";
                if (t[j].text == "(" || t[j].text == "[" || t[j].text == "{") j = hdl_skip_group(t, j);
            }
            break;
        }
        return;
    }
}

}  // namespace

std::string tb_filled(std::string_view text, const std::vector<std::pair<std::string_view, std::string>>& with) {
    std::string out;
    for (size_t i = 0; i < text.size();) {
        if (text[i] == '@')
            if (const size_t e = text.find('@', i + 1); e != std::string_view::npos)
                if (const auto it = std::ranges::find(with, text.substr(i + 1, e - i - 1), &std::pair<std::string_view, std::string>::first); it != with.end()) {
                    out += it->second;
                    i = e + 1;
                    continue;
                }
        out += text[i++];
    }
    return out;
}

bool tb_clock_name(std::string_view name) {
    const std::string n = lower(name);
    for (const std::string_view not_one : {"_en", "_ena", "_enable", "_sel", "_div", "_valid", "_req", "_ack", "_locked", "_ok"})
        if (n.ends_with(not_one)) return false;
    return n == "clk" || n == "clock" || n == "aclk" || n == "ck" || n.starts_with("clk_") || n.starts_with("clock_") || n.starts_with("i_clk") || n.ends_with("_clk") || n.ends_with("_clock") ||
           n.ends_with("clk_i") || n.ends_with("aclk") || (n.starts_with("clk") && n.size() > 3 && std::ranges::all_of(n.substr(3), [](unsigned char c) { return std::isdigit(c); }));
}

bool tb_reset_name(std::string_view name, bool* low) {
    const std::string n = lower(name);
    const bool named = n.starts_with("rst") || n.starts_with("reset") || n == "areset" || n == "nrst" || n == "nreset" || n == "i_rst" || n.ends_with("_rst") || n.ends_with("_reset") || n.ends_with("_rst_n") ||
                       n.ends_with("_rst_ni") || n.ends_with("_reset_n") || n.ends_with("resetn") || n.ends_with("rstn");
    if (named && low) *low = n.ends_with("_n") || n.ends_with("_ni") || n.ends_with("n_i") || n.ends_with("_b") || n.ends_with("resetn") || n.ends_with("rstn") || n == "nrst" || n == "nreset";
    return named;
}

TbPlan tb_plan(const HdlModule& m, std::string_view source, const HdlIndex& ix) {
    TbPlan p;
    p.module = m.name;
    p.vhdl = m.vhdl;
    p.ports = m.ports;
    auto one_bit = [&](const HdlPort& x) {
        const std::string type = lower(x.type);
        return x.range.empty() && x.array.empty() && (m.vhdl ? type == "std_logic" || type == "std_ulogic" || type == "bit" : type.empty());
    };
    if (!m.vhdl) read_header(source, ix, &p);
    for (const HdlPort& x : m.ports) {
        if (x.name == p.interface) continue;  // (after an input, the index takes it for one)
        bool low = false;
        const auto async = m.resets.find(x.name);
        if (x.dir == "output") p.outputs.push_back(x);
        else if (x.dir != "input") p.inouts.push_back(x);
        else if (async != m.resets.end() && one_bit(x)) p.resets.push_back({x.name, async->second});
        else if (one_bit(x) && (m.clocks.contains(x.name) || tb_clock_name(x.name))) p.clocks.push_back(x.name);
        else if (one_bit(x) && tb_reset_name(x.name, &low)) p.resets.push_back({x.name, !low});
        else p.inputs.push_back(x);
    }
    // The parameters: its own, and what the ports' types and those need.
    std::set<std::string> want;
    if (!m.vhdl)
        for (const HdlPort& x : m.ports)
            for (const std::string& n : names_in(x.written + " " + x.array)) want.insert(n);
    for (auto it = m.params.rbegin(); it != m.params.rend(); ++it) {
        if (it->local && !want.contains(it->name)) continue;
        if (!m.vhdl)
            for (const std::string& n : names_in(it->value)) want.insert(n);
        p.params.insert(p.params.begin(), *it);
    }
    for (const HdlPort& x : p.inputs) {
        if (x.type.empty() || !x.range.empty() || !x.array.empty()) continue;
        HdlEnum names;
        const auto own = m.enums.find(x.type);
        const auto all = ix.enums.find(x.type);
        if (own != m.enums.end()) names = own->second;
        else if (all != ix.enums.end()) names = all->second;
        if (names.empty()) continue;
        p.choices.push_back({x.name, {}});
        for (const auto& [v, n] : names) p.choices.back().second.push_back(v);
    }
    return p;
}

std::vector<std::string> tb_sources(const std::vector<TbSource>& files, bool ordered, const std::string& module) {
    // What each declares and names. (VHDL's case says nothing: its names in lower case.)
    // `completes`: VHDL's architectures and package bodies, needed as well,
    // and read after what they complete.
    std::vector<std::set<std::string>> declares(files.size()), completes(files.size()), uses(files.size());
    std::vector<bool> vhdl(files.size());
    for (size_t f = 0; f < files.size(); ++f) {
        vhdl[f] = vhdl_source_name(files[f].path);
        const std::vector<HdlTok> t = vhdl[f] ? vhdl_tokens(files[f].text) : verilog_tokens(files[f].text);
        for (size_t i = 0; i < t.size(); ++i) {
            if (!t[i].ident) continue;
            const std::string& w = vhdl[f] ? t[i].low : t[i].text;
            const std::string& before = i ? (vhdl[f] ? t[i - 1].low : t[i - 1].text) : w;
            size_t n = i + 1;
            if (vhdl[f]) {
                if ((w == "entity" || w == "package" || w == "context") && before != "end" && before != ":") {
                    const bool body = w == "package" && n < t.size() && t[n].low == "body";
                    n += body;
                    if (n + 1 < t.size() && t[n].ident && t[n + 1].low == "is") (body ? completes : declares)[f].insert(t[n].low);
                } else if (w == "architecture" && before != "end" && n + 2 < t.size() && t[n + 1].low == "of") {
                    completes[f].insert(t[n + 2].low);
                }
            } else if (w == "module" || w == "macromodule" || w == "interface" || w == "package" || w == "program") {
                while (n < t.size() && (t[n].text == "automatic" || t[n].text == "static")) ++n;
                if (n + 1 < t.size() && t[n].ident && before != "virtual" && (t[n + 1].text == ";" || t[n + 1].text == "#" || t[n + 1].text == "(" || t[n + 1].text == "import")) declares[f].insert(t[n].text);
            }
            uses[f].insert(w);
        }
    }
    // (by name, in lower case: a VHDL design's Verilog modules, and the other way)
    std::map<std::string, std::vector<size_t>> where, completed;
    for (size_t f = 0; f < files.size(); ++f) {
        for (const std::string& d : declares[f]) where[lower(d)].push_back(f);
        for (const std::string& d : completes[f]) completed[d].push_back(f);
    }
    std::vector<size_t> order;
    std::vector<u8> seen(files.size());
    auto visit = [&](auto&& self, size_t f) -> void {
        if (seen[f]) return;
        seen[f] = 1;
        for (const std::string& u : uses[f]) {
            const auto at = where.find(lower(u));
            if (at == where.end()) continue;
            for (const size_t o : at->second)
                if (vhdl[f] || vhdl[o] || declares[o].contains(u)) self(self, o);
        }
        order.push_back(f);
        for (const std::string& d : declares[f])
            if (const auto at = completed.find(lower(d)); at != completed.end())
                for (const size_t o : at->second) self(self, o);
    };
    std::vector<size_t> loose;
    for (size_t f = 0; f < files.size(); ++f)
        if (declares[f].empty() && completes[f].empty()) loose.push_back(f), seen[f] = 1;
    if (const auto at = where.find(lower(module)); at != where.end())
        for (const size_t f : at->second) visit(visit, f);
    order.insert(order.begin(), loose.begin(), loose.end());
    if (ordered) std::ranges::sort(order);
    std::vector<std::string> out;
    for (const size_t f : order) out.push_back(files[f].path);
    return out;
}

std::string tb_params_text(const TbPlan& p, const std::string& ind) {
    size_t w = 0;
    for (const HdlParam& x : p.params) w = std::max(w, x.name.size() + (x.type ? 5 : 0));
    std::string s;
    for (const HdlParam& x : p.params) {
        const std::string name = (x.type ? "type " : "") + x.name;
        s += ind + "localparam " + name + std::string(w - name.size(), ' ') + " = " + (x.value.empty() ? x.type ? "logic" : "0" : x.value) + ";\n";
    }
    return s;
}

std::string tb_type(const HdlPort& p) {
    std::string s = p.written;
    for (bool more = true; more;) {
        more = false;
        for (const std::string_view net : {"wire", "tri", "tri0", "tri1", "triand", "trior", "trireg", "wand", "wor", "uwire", "supply0", "supply1", "var", "reg"})
            if (s.starts_with(net) && (s.size() == net.size() || (!std::isalnum(static_cast<unsigned char>(s[net.size()])) && s[net.size()] != '_' && s[net.size()] != ':'))) {
                s.erase(0, net.size());
                s.erase(0, std::min(s.find_first_not_of(" \t\r\n"), s.size()));
                more = true;
            }
    }
    if (s.empty()) return "logic";
    if (s[0] == '[' || s.starts_with("signed") || s.starts_with("unsigned")) return "logic " + s;
    return s;
}

// ---------------------------------------------------------------- cocotb

namespace {

// A port of `dut` in Python: by its name, unless that is a word of Python's or one the handle keeps to itself.
std::string py_handle(const std::string& port) {
    static constexpr std::string_view kWords[] = {"and", "as", "assert", "async", "await", "break", "class", "continue", "def", "del", "elif", "else", "except", "finally", "for", "from", "global", "if",
                                                  "import", "in", "is", "lambda", "nonlocal", "not", "or", "pass", "raise", "return", "try", "while", "with", "yield", "None", "True", "False"};
    const bool plain = port[0] != '_' && std::ranges::find(kWords, port) == std::end(kWords) && std::ranges::all_of(port, [](unsigned char c) { return std::isalnum(c) || c == '_'; });
    return plain ? "dut." + port : "dut[\"" + port + "\"]";
}

std::string py_list(const std::vector<HdlPort>& ports) {
    std::string s = "[";
    size_t line = 0;
    for (const HdlPort& x : ports) {
        const std::string q = "\"" + x.name + "\"";
        if (s.size() - line + q.size() > 90) line = s.size(), s += "\n    ";
        s += q + ", ";
    }
    if (s.ends_with(", ")) s.resize(s.size() - 2);
    return s + "]";
}

constexpr std::string_view kCocotbHelpers = R"(

def drive(handle, bits):
    """An input given what bits(how many) makes: an array's elements and a record's fields each in turn."""
    if isinstance(handle, LogicArrayObject):
        handle.value = bits(len(handle))
    elif isinstance(handle, LogicObject):
        handle.value = bits(1)
    elif isinstance(handle, (ArrayObject, HierarchyObject)):
        for part in handle:
            drive(part, bits)
    # (an integer or an enumeration of VHDL's is left as it is: only its type says what it may be)


def unknown(handle):
    """Whether any bit of an output is X or Z."""
    if isinstance(handle, (ArrayObject, HierarchyObject)):
        return any(unknown(part) for part in handle)
    if isinstance(handle, (LogicObject, LogicArrayObject)):
        return not handle.value.is_resolvable
    return False


def say_unknown(dut):
    """Says which outputs are X or Z: a memory not written yet may be, a control signal should not."""
    names = [name for name in OUTPUTS if unknown(dut[name])]
    if names:
        dut._log.warning("X or Z: " + ", ".join(names))


def randomize(dut):
    """Each input given a random value (cocotb seeds `random`: COCOTB_RANDOM_SEED=N repeats a run)."""
    for name in INPUTS:
        if name in CHOICES:
            dut[name].value = random.choice(CHOICES[name])
        else:
            drive(dut[name], random.getrandbits)
)";

}  // namespace

std::vector<TbFile> tb_cocotb(const TbPlan& p, const TbCocotb& with) {
    // ---- the Makefile
    std::string mk = "# cocotb's tests of " + p.module + " (test_" + p.module + ".py), written by blit. Here: make (SIM=... another\n"
                     "# simulator, WAVES=1 its waves). In blit: the Tests tab. Needs cocotb 2: pip install cocotb\n"
                     "SIM ?= " + with.sim + "\nTOPLEVEL_LANG ?= " + (p.vhdl ? "vhdl" : "verilog") + "\n\n";
    for (const bool vhdl : {true, false}) {
        std::string list;
        for (const std::string& f : with.sources)
            if (vhdl_source_name(f) == vhdl) list += " \\\n    " + (f.starts_with('/') ? f : "$(CURDIR)/" + f);
        if (!list.empty()) mk += std::string(vhdl ? "VHDL_SOURCES" : "VERILOG_SOURCES") + " =" + list + "\n";
    }
    std::string args;
    for (const std::string& d : with.incdirs) args += " -I" + (d.starts_with('/') ? d : "$(CURDIR)/" + d);
    for (const std::string& d : with.defines) args += " -D" + d;
    if (!args.empty()) mk += "COMPILE_ARGS +=" + args + "\n";
    if (p.vhdl)
        mk += "\n# (VHDL-2008, each simulator's way)\nifeq ($(SIM),ghdl)\n    EXTRA_ARGS += --std=08\nelse ifeq ($(SIM),nvc)\n    EXTRA_ARGS += --std=2008\nendif\n";
    else
        mk += "\nCOCOTB_HDL_TIMEUNIT = 1ns\nCOCOTB_HDL_TIMEPRECISION = 1ps\nifeq ($(SIM),verilator)\n    # (its lint's warnings said, and not the end of the build)\n    COMPILE_ARGS += -Wno-fatal --timing\nendif\n";
    mk += "\nCOCOTB_TOPLEVEL = " + p.module + "\nCOCOTB_TEST_MODULES = test_" + p.module + "\n\ninclude $(shell cocotb-config --makefiles)/Makefile.sim\n";

    // ---- the tests
    const bool clocked = !p.clocks.empty();
    std::string py = "\"\"\"cocotb's tests of " + p.module + ", written by blit from its ports: " +
                     (clocked ? std::string("its ") + (p.clocks.size() == 1 ? "clock" : "clocks") + " running, " : std::string()) + (p.resets.empty() ? "" : "its reset applied, ") +
                     "its inputs given\nrandom values. What its outputs should be is yours to say, where it says so.\"\"\"\n\nimport random\n\nimport cocotb\n";
    if (clocked) py += "from cocotb.clock import Clock\n";
    py += "from cocotb.handle import ArrayObject, HierarchyObject, LogicArrayObject, LogicObject\nfrom cocotb.triggers import " + std::string(clocked ? p.resets.empty() ? "FallingEdge" : "ClockCycles, FallingEdge" : "Timer") + "\n\n";
    std::vector<HdlPort> outs = p.outputs;
    py += "INPUTS = " + py_list(p.inputs) + "\nOUTPUTS = " + py_list(outs) + "\n";
    py += "# (an input of an enumeration's type: the values it has)\nCHOICES = {";
    for (size_t i = 0; i < p.choices.size(); ++i) {
        py += std::string(i ? ", " : "") + "\"" + p.choices[i].first + "\": [";
        for (size_t k = 0; k < p.choices[i].second.size(); ++k) py += (k ? ", " : "") + std::to_string(p.choices[i].second[k]);
        py += "]";
    }
    py += "}\n";
    py += kCocotbHelpers;
    const std::string clk = clocked ? py_handle(p.clocks[0]) : std::string();
    py += "\n\nasync def start(dut):\n    \"\"\"Its inputs 0" + std::string(clocked ? p.clocks.size() == 1 ? ", its clock running" : ", its clocks running" : "") + (p.resets.empty() ? "" : ", its reset held, then let go") +
          ".\"\"\"\n    for name in INPUTS:\n        drive(dut[name], lambda bits: 0)\n";
    for (const TbReset& r : p.resets) py += "    " + py_handle(r.name) + ".value = " + (r.high ? "1" : "0") + "\n";
    for (size_t i = 0; i < p.clocks.size(); ++i) py += "    cocotb.start_soon(Clock(" + py_handle(p.clocks[i]) + ", " + std::to_string(10 + 4 * i) + ", unit=\"ns\").start())\n";
    if (!p.resets.empty()) {
        // (as many cycles of the slowest clock as synchronizers take)
        py += clocked ? "    await ClockCycles(" + py_handle(p.clocks.back()) + ", 4)\n    await FallingEdge(" + clk + ")\n" : std::string("    await Timer(20, unit=\"ns\")\n");
        for (const TbReset& r : p.resets) py += "    " + py_handle(r.name) + ".value = " + (r.high ? "0" : "1") + "\n";
    }
    const std::string settle = clocked ? "await FallingEdge(" + clk + ")" : "await Timer(10, unit=\"ns\")";
    py += "    " + settle + "\n";
    py += std::string("\n\n@cocotb.test()\nasync def ") + (p.resets.empty() ? "starts" : "comes_out_of_reset") + "(dut):\n    await start(dut)\n    say_unknown(dut)\n    # What it should be now, with every input 0:\n";
    std::string example;
    for (const HdlPort& x : outs)
        if (example.empty()) example = py_handle(x.name);
    if (example.empty()) example = "dut.internal_signal";
    py += "    # assert " + example + ".value == 0\n";
    py += "\n\n@cocotb.test()\nasync def random_inputs(dut):\n    await start(dut)\n    for _ in range(200):\n        randomize(dut)\n" + std::string(clocked ? "        # (on the falling edge: nothing changes with the edge that samples it)\n" : "") + "        " + settle +
          "\n        # What it should be, given those inputs:\n        # assert " + example + ".value == expected\n    say_unknown(dut)\n";
    return {{"Makefile", mk}, {"test_" + p.module + ".py", py}};
}

// ---------------------------------------------------------------- UVM

namespace {

constexpr std::string_view kUvmPackage = R"SV(// @M@'s UVM testbench (written by blit): an item is what @M@'s inputs
// are given for a clock cycle, and what its outputs were in it. The checks
// go in @M@_scoreboard::write.
package @M@_uvm_pkg;
    import uvm_pkg::*;
    `include "uvm_macros.svh"
    import @M@_tb_types::*;

    class @M@_item extends uvm_sequence_item;
@ITEM@
        `uvm_object_utils(@M@_item)

        function new(string name = "@M@_item");
            super.new(name);
        endfunction

        virtual function string convert2string();
            return $sformatf("@FORMAT@"@VALUES@);
        endfunction
    endclass

    typedef uvm_sequencer #(@M@_item) @M@_sequencer;

    // Random inputs, `count` cycles of them.
    class @M@_random_seq extends uvm_sequence #(@M@_item);
        int unsigned count = 200;

        `uvm_object_utils(@M@_random_seq)

        function new(string name = "@M@_random_seq");
            super.new(name);
        endfunction

        virtual task body();
            repeat (count) begin
                @M@_item item = @M@_item::type_id::create("item");
                start_item(item);
                if (!item.randomize()) `uvm_error("RANDOMIZE", "no values meet the constraints")
                finish_item(item);
            end
        endtask
    endclass

    class @M@_driver extends uvm_driver #(@M@_item);
        virtual @M@_if vif;

        `uvm_component_utils(@M@_driver)

        function new(string name, uvm_component parent);
            super.new(name, parent);
        endfunction

        virtual function void build_phase(uvm_phase phase);
            super.build_phase(phase);
            if (!uvm_config_db#(virtual @M@_if)::get(this, "", "vif", vif)) `uvm_fatal("NOVIF", "no interface: the testbench's top sets it")
        endfunction

        virtual task run_phase(uvm_phase phase);
            forever begin
                @M@_item item;
                seq_item_port.get_next_item(item);
                do @(posedge vif.tb_clk); while (vif.tb_reset);
@DRIVE@                seq_item_port.item_done();
            end
        endtask
    endclass

    // Each clock edge out of reset: the inputs @M@ is given at it, and its outputs as they were.
    class @M@_monitor extends uvm_monitor;
        virtual @M@_if vif;
        uvm_analysis_port #(@M@_item) seen;

        `uvm_component_utils(@M@_monitor)

        function new(string name, uvm_component parent);
            super.new(name, parent);
        endfunction

        virtual function void build_phase(uvm_phase phase);
            super.build_phase(phase);
            seen = new("seen", this);
            if (!uvm_config_db#(virtual @M@_if)::get(this, "", "vif", vif)) `uvm_fatal("NOVIF", "no interface: the testbench's top sets it")
        endfunction

        virtual task run_phase(uvm_phase phase);
            forever begin
                @(posedge vif.tb_clk);
                if (!vif.tb_reset) begin
                    @M@_item item = @M@_item::type_id::create("item");
@SAMPLE@                    seen.write(item);
                end
            end
        endtask
    endclass

    class @M@_scoreboard extends uvm_subscriber #(@M@_item);
        int unsigned cycles;

        `uvm_component_utils(@M@_scoreboard)

        function new(string name, uvm_component parent);
            super.new(name, parent);
        endfunction

        virtual function void write(@M@_item t);
            ++cycles;
            `uvm_info("SEEN", t.convert2string(), UVM_HIGH)
            // The checks: keep a model of @M@ here, and compare.
            // if (@CHECK@) `uvm_error("MISMATCH", t.convert2string())
        endfunction

        virtual function void report_phase(uvm_phase phase);
            super.report_phase(phase);
            if (cycles == 0) `uvm_error("NOTHING", "no clock cycle was seen out of reset")
            else `uvm_info("CYCLES", $sformatf("%0d clock cycles seen", cycles), UVM_LOW)
        endfunction
    endclass

    class @M@_agent extends uvm_agent;
        @M@_sequencer sequencer;
        @M@_driver driver;
        @M@_monitor monitor;

        `uvm_component_utils(@M@_agent)

        function new(string name, uvm_component parent);
            super.new(name, parent);
        endfunction

        virtual function void build_phase(uvm_phase phase);
            super.build_phase(phase);
            monitor = @M@_monitor::type_id::create("monitor", this);
            if (get_is_active() == UVM_ACTIVE) begin
                sequencer = @M@_sequencer::type_id::create("sequencer", this);
                driver = @M@_driver::type_id::create("driver", this);
            end
        endfunction

        virtual function void connect_phase(uvm_phase phase);
            super.connect_phase(phase);
            if (get_is_active() == UVM_ACTIVE) driver.seq_item_port.connect(sequencer.seq_item_export);
        endfunction
    endclass

    class @M@_env extends uvm_env;
        @M@_agent agent;
        @M@_scoreboard scoreboard;

        `uvm_component_utils(@M@_env)

        function new(string name, uvm_component parent);
            super.new(name, parent);
        endfunction

        virtual function void build_phase(uvm_phase phase);
            super.build_phase(phase);
            agent = @M@_agent::type_id::create("agent", this);
            scoreboard = @M@_scoreboard::type_id::create("scoreboard", this);
        endfunction

        virtual function void connect_phase(uvm_phase phase);
            super.connect_phase(phase);
            agent.monitor.seen.connect(scoreboard.analysis_export);
        endfunction
    endclass

    // The test run unless +UVM_TESTNAME says another: extend it for more.
    class @M@_test extends uvm_test;
        @M@_env env;

        `uvm_component_utils(@M@_test)

        function new(string name, uvm_component parent);
            super.new(name, parent);
        endfunction

        virtual function void build_phase(uvm_phase phase);
            super.build_phase(phase);
            env = @M@_env::type_id::create("env", this);
        endfunction

        virtual task run_phase(uvm_phase phase);
            @M@_random_seq seq = @M@_random_seq::type_id::create("seq");
            phase.raise_objection(this);
            seq.start(env.agent.sequencer);
            repeat (4) @(posedge env.agent.monitor.vif.tb_clk);  // (the last item's outputs)
            phase.drop_objection(this);
        endtask
    endclass
endpackage
)SV";

}  // namespace

std::vector<TbFile> tb_uvm(const TbPlan& p) {
    const std::string& m = p.module;
    std::vector<HdlPort> all = p.inputs;
    all.insert(all.end(), p.outputs.begin(), p.outputs.end());
    all.insert(all.end(), p.inouts.begin(), p.inouts.end());
    size_t w = 0;
    for (const HdlPort& x : all) w = std::max(w, x.name.size());
    auto pad = [&](const std::string& s) { return std::string(w - s.size(), ' '); };
    auto is_input = [&](const HdlPort& x) { return std::ranges::any_of(p.inputs, [&](const HdlPort& i) { return i.name == x.name; }); };
    auto is_inout = [&](const HdlPort& x) { return std::ranges::any_of(p.inouts, [&](const HdlPort& i) { return i.name == x.name; }); };

    // ---- the types and the interface
    std::string imports;
    for (const std::string& i : p.imports) imports += "    import " + i + ";\n";
    std::string s = "// The types of " + m + "'s ports, by its parameters' values here, and the interface its\n// UVM testbench drives and watches it through (written by blit).\npackage " + m + "_tb_types;\n" + imports;
    if (const std::string params = tb_params_text(p, "    "); !params.empty()) s += params + "\n";
    for (const HdlPort& x : all) s += "    typedef " + tb_type(x) + " " + x.name + "_port_t" + (x.array.empty() ? "" : " " + x.array) + ";\n";
    s += "endpackage\n\ninterface " + m + "_if (\n    input logic tb_clk,   // " + (p.clocks.empty() ? "paces the testbench: " + m + " has no clock" : m + "'s " + p.clocks[0]) +
         "\n    input logic tb_reset  // 1: held in reset\n);\n    import " + m + "_tb_types::*;\n\n";
    for (const HdlPort& x : all) {
        const std::string type = x.name + "_port_t";  // (op_t could be the design's own)
        s += "    " + std::string(is_inout(x) ? "wire " : "") + type + pad(x.name) + " " + x.name;
        if (is_input(x)) s += pad(x.name) + (x.array.empty() ? " = " + type + "'(0)" : " = '{default: '0}");
        s += ";\n";
    }
    s += "endinterface\n";
    std::vector<TbFile> out;
    out.push_back({m + "_if.sv", s});

    // ---- the package
    std::string item, format, values, drive, sample;
    for (const HdlPort& x : all) {
        item += std::string("        ") + (is_input(x) ? "rand " : "     ") + x.name + "_port_t" + pad(x.name) + " " + x.name + ";\n";
        format += (format.empty() ? "" : " ") + x.name + "=%p";
        values += ", " + x.name;
        if (is_input(x)) drive += "                vif." + x.name + pad(x.name) + " <= item." + x.name + ";\n";
        sample += "                    item." + x.name + pad(x.name) + " = vif." + x.name + ";\n";
    }
    const std::string check = p.outputs.empty() ? "t." + (all.empty() ? std::string("x") : all[0].name) + " !== expected" : "t." + p.outputs[0].name + " !== expected";
    out.push_back({m + "_uvm_pkg.sv", tb_filled(kUvmPackage, {{"M", m}, {"ITEM", item}, {"FORMAT", format}, {"VALUES", values}, {"DRIVE", drive}, {"SAMPLE", sample}, {"CHECK", check}})});

    // ---- the module that runs it
    const std::string clk = p.clocks.empty() ? "tb_clk" : p.clocks[0];
    s = "// Runs " + m + "'s UVM testbench (written by blit): its clocks and its reset are driven here.\n`timescale 1ns / 1ps\nmodule " + m + "_uvm_tb;\n    import uvm_pkg::*;\n    import " + m + "_uvm_pkg::*;\n    import " + m + "_tb_types::*;\n\n";
    std::vector<std::string> clocks = p.clocks;
    if (clocks.empty()) clocks.push_back(clk);
    for (const std::string& c : clocks) s += "    logic " + c + " = 1'b0;\n";
    s += "    logic tb_reset = 1'b" + std::string(p.resets.empty() ? "0" : "1") + ";\n\n";
    for (size_t i = 0; i < clocks.size(); ++i) s += "    always #" + std::to_string(5 + 2 * i) + " " + clocks[i] + " = ~" + clocks[i] + ";\n";
    s += "\n    " + m + "_if bus (.tb_clk(" + clk + "), .tb_reset(tb_reset));\n\n    " + m;
    std::string given;
    for (const HdlParam& x : p.params)
        if (!x.local) given += (given.empty() ? "" : ",\n") + ("        ." + x.name + "(" + x.name + ")");
    if (!given.empty()) s += " #(\n" + given + "\n    )";
    s += " dut (\n";
    size_t wide = 0;
    for (const HdlPort& x : p.ports) wide = std::max(wide, x.name.size());
    for (size_t i = 0; i < p.ports.size(); ++i) {
        const std::string& n = p.ports[i].name;
        std::string to = "bus." + n;
        if (std::ranges::find(p.clocks, n) != p.clocks.end()) to = n;
        for (const TbReset& r : p.resets)
            if (r.name == n) to = r.high ? "tb_reset" : "~tb_reset";
        s += "        ." + n + std::string(wide - n.size(), ' ') + "(" + to + ")" + (i + 1 < p.ports.size() ? ",\n" : "\n");
    }
    s += "    );\n\n";
    if (!p.resets.empty()) s += "    initial begin\n        repeat (4) @(posedge " + clocks.back() + ");\n        @(posedge " + clk + ") tb_reset <= 1'b0;\n    end\n\n";
    s += "    initial begin\n        $dumpfile(\"waves.vcd\");\n        $dumpvars(0, " + m + "_uvm_tb);\n        uvm_config_db#(virtual " + m + "_if)::set(null, \"*\", \"vif\", bus);\n        run_test(\"" + m + "_test\");\n    end\nendmodule\n";
    out.push_back({m + "_uvm_tb.sv", s});
    return out;
}

const TbUvmTool* tb_uvm_tool(std::string_view tool) {
    static const TbUvmTool kTools[] = {
        {"questa", {}, {}, {}},  // (its vlog finds uvm_pkg in its own library)
        {"xcelium", {"-uvm"}, {}, {}},
        {"vcs", {"-ntb_opts", "uvm-1.2"}, {}, {}},
        {"xsim", {"-L", "uvm"}, {}, {}},
        // (No UVM comes with it: Accellera's sources, compiled with the design.)
        {"verilator", {"--trace", "-Wno-lint", "-Wno-style", "-Wno-SYMRSVDWORD", "-j", "0"}, {}, {"+incdir+$UVM_HOME/src", "+define+UVM_NO_DPI", "$UVM_HOME/src/uvm_pkg.sv"}},
    };
    const auto* it = std::ranges::find(kTools, tool, &TbUvmTool::tool);
    return it == std::end(kTools) ? nullptr : it;
}

}  // namespace blit

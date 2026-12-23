#!/usr/bin/env python3
"""Writes the netlists of meter.v this folder has, each in the form a
vendor's tool writes them (its layout, its names for cells and nets, and
where it says what line a cell is from), from yosys's own netlists of it:

    yosys -p "read_verilog meter.v; synth_xilinx -top meter -family xc7; clean; write_json -compat-int x.json"
    yosys -p "read_verilog meter.v; synth_lattice -family xo2 -top meter -noflatten; write_json -compat-int l.json"
    ./make.py x.json l.json

They are stand-ins: the forms are those of files the real tools wrote
(Vivado 2018.3, Synplify Pro, Lattice LSE), the logic is yosys's, the
timing report's delays are made up.
"""

import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
LINES = {"total": 24, "over": 32}  # each register's line in meter.v


def load(path):
    out = {}
    for name, m in json.load(open(path))["modules"].items():
        if "blackbox" not in m["attributes"] and m["cells"]:
            out[name] = m
    return out


def number(init):
    """A LUT's table, which yosys writes as a number or as its bits."""
    return int(init.replace("x", "0"), 2) if isinstance(init, str) else init


class Design:
    """A module with its nets and cells named as Vivado and Synplify do: by the register they feed."""

    def __init__(self, m, flop):
        self.m, self.net, self.cells = m, {}, []
        for name, n in sorted(m["netnames"].items(), key=lambda x: x[0] in m["ports"]):  # (a wire's name before a port's)
            if n["hide_name"] or re.search("CCU2|LUT|TRELLIS", name):
                continue
            for i, b in enumerate(n["bits"]):
                self.net.setdefault(b, (name, i if len(n["bits"]) > 1 else None))
        taken, driver = {}, {}
        for c in m["cells"].values():
            for pin, bits in c["connections"].items():
                if c["port_directions"][pin] == "output":
                    for b in bits:
                        driver[b] = c
        # What each cell is for: the register its output gets to first.
        root = {}
        todo = [(c, self.net[c["connections"]["Q"][0]]) for c in m["cells"].values() if c["type"] == flop]
        for c, of in todo:
            root[id(c)] = of
        while todo:
            c, of = todo.pop(0)
            for pin, bits in c["connections"].items():
                for b in bits:
                    d = driver.get(b)
                    if d is not None and c["port_directions"][pin] == "input" and id(d) not in root:
                        root[id(d)] = of
                        todo.append((d, of))
        for key, c in m["cells"].items():
            of = root.get(id(c))
            pads = c["type"] in ("IBUF", "OBUF", "BUFG")
            if pads:
                (b,) = c["connections"]["O" if c["type"] == "OBUF" else "I"]
                base, i = self.net.get(b, ("clk", None))
                name = base + "_" + (c["type"] if c["type"] != "BUFG" else "IBUF_BUFG") + ("" if i is None else "[%d]" % i) + "_inst"
                (o,) = c["connections"]["I" if c["type"] == "OBUF" else "O"]
                self.net.setdefault(o, (name[:-5], None))
            elif not of:
                name = key
            else:
                base, i = of
                at = "" if i is None else "[%d]" % i
                if c["type"] == flop:
                    name = base + "_reg" + at
                else:
                    n = taken[of] = taken.get(of, 0) + 1
                    name = base + ("_reg" if c["type"].startswith(("CARRY", "CCU")) else "") + at + "_i_%d" % n
            self.cells.append((name, c, LINES.get(of[0]) if of else None))
        for name, c, _ in self.cells:
            outs = [b for pin, bits in c["connections"].items() if c["port_directions"][pin] == "output" for b in bits]
            for i, b in enumerate(outs):
                self.net.setdefault(b, ("%s_n_%d" % (name, i), None))

    def name(self, b):
        base, i = self.net[b]
        return base if i is None else "%s[%d]" % (base, i)


def edif(mods, order):
    def ident(s):
        i = re.sub(r"[^A-Za-z0-9_]", "_", s)
        return s if i == s else '(rename %s "%s")' % (i, s)

    def ref(s):
        return re.sub(r"[^A-Za-z0-9_]", "_", s)

    o = ["(edif meter", "  (edifversion 2 0 0)", "  (edifLevel 0)", "  (keywordmap (keywordlevel 0))", "(status", " (written", "  (timeStamp 2026 12 23 06 00 00)", '  (program "Vivado" (version "2018.3"))',
         '  (comment "Written by tests/vendornet/make.py in the form Vivado writes")', " )", ")", "  (Library hdi_primitives", "    (edifLevel 0)", "    (technology (numberDefinition ))"]
    prims = {"GND": {"G": ("output", 1)}, "VCC": {"P": ("output", 1)}}
    for m in mods.values():
        for _, c, _ in m.cells:
            if c["type"] not in mods:
                prims[c["type"]] = {p: (c["port_directions"][p], len(b)) for p, b in c["connections"].items()}

    def port(p, way, n, top="0"):
        shown = p if n == 1 else '(array (rename %s "%s[%d:0]") %d)' % (p, p, n - 1, n)
        return "        (port %s (direction %s))" % (shown, way.upper())

    def cell(name, view, ports, body):
        o.extend(["   (cell %s (celltype GENERIC)" % name, "     (view %s (viewtype NETLIST)" % view, "       (interface "] + [port(p, *w) for p, w in ports.items()] + ["       )"] + body + ["     )", "   )"])

    for t, ports in sorted(prims.items()):
        cell(t, "netlist", ports, [])
    o.extend(["  )", "  (Library work", "    (edifLevel 0)", "    (technology (numberDefinition ))"])
    for name in order:
        m = mods[name]
        widths = {}
        body = ["       (contents"]
        nets = {}
        for p, v in m.m["ports"].items():
            for i, b in enumerate(v["bits"]):
                n = len(v["bits"])
                nets.setdefault(b, []).append("(portref %s)" % (p if n == 1 else "(member %s %d)" % (p, n - 1 - i)))
        for cname, c, _ in m.cells:
            lib = "work" if c["type"] in mods else "hdi_primitives"
            body.append("         (instance %s (viewref %s (cellref %s (libraryref %s)))" % (ident(cname), c["type"] if lib == "work" else "netlist", c["type"], lib))
            if "INIT" in c["parameters"]:
                bits = c["parameters"]["INIT"]
                width = {"LUT2": 4, "LUT3": 8, "LUT4": 16, "LUT5": 32, "LUT6": 64}.get(c["type"], 1)
                value = number(bits)
                body.append('           (property INIT (string "%d\'%s"))' % (width, "b%d" % value if width == 1 else "h%X" % value))
            body.append("         )")
            for pin, bits in c["connections"].items():
                for i, b in enumerate(bits):
                    n = len(bits)
                    nets.setdefault(b, []).append("(portref %s (instanceref %s))" % (pin if n == 1 else "(member %s %d)" % (pin, n - 1 - i), ref(cname)))
        for b, t, pin in (("0", "GND", "G"), ("1", "VCC", "P")):
            if b in nets:
                body.append("         (instance %s (viewref netlist (cellref %s (libraryref hdi_primitives))))" % (t, t))
                nets[b].append("(portref %s (instanceref %s))" % (pin, t))
                m.net[b] = ("<const%s>" % b, None)
        for b, refs in nets.items():
            if b == "x":
                continue
            shown = m.name(b)
            i = "&_const%s_" % b if shown.startswith("<") else None
            body.append("         (net %s (joined" % ('(rename %s "%s")' % (i, shown) if i else ident(shown)))
            body.extend("          " + r for r in refs)
            body.extend(["          )", "         )"])
        body.append("       )")
        cell(name, name, {p: (v["direction"], len(v["bits"])) for p, v in m.m["ports"].items()}, body)
    o.extend(["  )", "(comment \"Reference To The Cell Of Highest Level\")", "", "  (design meter", "    (cellref meter (libraryref work))", '    (property part (string "xc7a35tcpg236-1"))', "  )", ")"])
    return "\n".join(o) + "\n"


def escaped(s):
    return s if re.fullmatch(r"[A-Za-z_][A-Za-z0-9_$]*(\[\d+\])?", s) else "\\" + s + " "


def lattice_cell(c):
    """A register by Lattice's own name for it, yosys's TRELLIS_FF being none."""
    if c["type"] != "TRELLIS_FF":
        return c["type"], c["connections"]
    k = c["connections"]
    pins = {"D": k["DI"], "CK": k["CLK"], "Q": k["Q"]}
    if k["LSR"] == ["0"]:
        return "FD1S3AX", pins
    return "FD1S3IX", {"D": k["DI"], "CK": k["CLK"], "CD": k["LSR"], "Q": k["Q"]}


def verilog(mods, order, form):
    lse = form == "lse"
    o = (["// Verilog netlist produced by program LSE :  version Diamond (64-bit) 3.13.0.56.2", "// Netlist written on Wed Dec 23 06:00:00 2026", "//"] if lse else
         ["//", "// Written by Synplify Pro ", "// Product Version \"T-2022.09LR\"", "// Source file index table:", "// Object locations will have the form <file>:<line>",
          '// file 0 "\\c:\\lscc\\synpbase\\lib\\vlog\\hypermods.v "', '// file 5 "\\c:\\work\\meter\\rtl\\meter.v "', ""])
    for name in order:
        m = mods[name]
        ports = m.m["ports"]
        o.append("//\n// Verilog Description of module %s\n//\n" % name if lse else "")
        o.append("module %s (%s);" % (name, (", " if lse else ",\n  ").join(ports)) + ("   // c:/work/meter/rtl/meter.v(%d[8:13])" % {"meter": 3, "accum": 16, "limit": 27}[name] if lse else ""))
        for p, v in ports.items():
            n = len(v["bits"])
            o.append("    %s %s%s;" % (v["direction"], "[%d:0]" % (n - 1) if n > 1 else "", p))
        # (the nets no port names, each declared)
        used = {}
        for _, c, _ in m.cells:
            for pin, bits in c["connections"].items():
                for b in bits:
                    if b not in ("0", "1", "x") and m.net[b][0] not in ports:
                        used[b] = m.name(b)
        buses = {}
        for b, s in used.items():
            hit = re.fullmatch(r"([A-Za-z_]\w*)\[(\d+)\]", s)
            if hit and m.net[b][1] is not None:
                buses[hit[1]] = max(buses.get(hit[1], 0), int(hit[2]))
            else:
                o.append("    wire %s;" % escaped(s))
        o.extend("    wire [%d:0]%s;" % (hi, b) for b, hi in buses.items())
        o.append("    wire GND_net, VCC_net;" if lse else "    wire GND ;\n    wire VCC ;")

        def bit(b):
            if b in ("0", "1", "x"):
                return ("GND_net", "VCC_net")[b == "1"] if lse else ("GND", "VCC")[b == "1"]
            return escaped(m.name(b))

        if name == "meter":
            for i in range(8):
                o.append("    assign shown[%d] = total[%d];" % (i, i + 4))
        for cname, c, line in m.cells:
            t, pins = lattice_cell(c)
            said = ", ".join(".%s(%s)" % (p, bit(b[0]) if len(b) == 1 else "{" + ", ".join(bit(x) for x in reversed(b)) + "}") for p, b in pins.items() if b != ["x"])
            if lse:  # (which writes no brackets in a cell's name)
                cname = cname.replace("[", "__i").replace("]", "")
                o.append("    %s %s (%s)%s ;%s" % (t, cname, said, " /* synthesis LSE_LINE_FILE_ID=5, LSE_LCOL=5, LSE_RCOL=12, LSE_LLINE=%d */" % (line or 0) if t not in mods else "",
                                                   "   // c:/work/meter/rtl/meter.v(%d[5] %d[12])" % (line, line) if line else ""))
                if t == "LUT4":
                    o.append("    defparam %s.init = 16'h%04x;" % (cname, number(c["parameters"]["INIT"])))
            else:
                if line:
                    o.append("// @5:%d" % line)
                o.append("  %s %s (\n%s\n);" % (t, escaped(cname) if "[" not in cname else "\\" + cname + " ", ",\n".join("\t" + s + ")" for s in said[:-1].split("), "))))
        o.append("    VHI i1 (.Z(VCC_net));\n    VLO i2 (.Z(GND_net));" if lse else "  VHI VCC_cZ (\n\t.Z(VCC)\n);\n  VLO GND_cZ (\n\t.Z(GND)\n);")
        o.append("endmodule" + (" /* %s */" % name if not lse else ""))
    return "\n".join(o) + "\n"


PATHS = [  # each: its start, then a cell, its type, the pins it is gone through by, the delay in it and of the net to it
    ("u_acc/total_reg[6]", "u_limit/over_reg", [
        ("u_limit/over_i_2", "LUT6", "I4", "O", 0.124, 1.012), ("u_limit/over_i_3", "MUXF7", "I0", "O", 0.212, 0.000),
        ("u_limit/over_i_5", "MUXF8", "I0", "O", 0.094, 0.000), ("u_limit/over_i_1", "LUT4", "I2", "O", 0.316, 0.862)]),
    ("u_acc/total_reg[1]", "u_acc/total_reg[11]", [
        ("u_acc/total[0]_i_1", "LUT2", "I1", "O", 0.124, 0.480), ("u_acc/total_reg[0]_i_5", "CARRY4", "S[1]", "CO[3]", 0.550, 0.000),
        ("u_acc/total_reg[4]_i_5", "CARRY4", "CI", "CO[3]", 0.114, 0.000), ("u_acc/total_reg[8]_i_1", "CARRY4", "CI", "O[3]", 0.313, 0.000)]),
]


def timing(period):
    """report_timing's text for PATHS, in the form tests/reports/timing.rpt has (that one is Vivado's own)."""
    rule = "  " + "-" * 67 + "    " + "-" * 19
    o = ["Copyright 1986-2022 Xilinx, Inc. All Rights Reserved.", "-" * 80, "| Tool Version : Vivado v.2018.3 (lin64)", "| Command      : report_timing -max_paths 2 -file timing.rpt", "| Design       : meter",
         "| Device       : 7a35t-cpg236", "| Design State : Routed", "-" * 80, "", "Timing Report", ""]
    for start, end, hops in PATHS:
        logic, route = 0.456 + sum(h[4] for h in hops), sum(h[5] for h in hops)
        slack, edge = period - logic - route, "{rise@0.000ns fall@%.3fns period=%.3fns}" % (period / 2, period)
        o += ["Slack (%s) :  %18.3fns  (required time - arrival time)" % ("MET" if slack >= 0 else "VIOLATED", slack)]
        for what, pin in (("Source:       ", start + "/C"), ("Destination:  ", end + "/D")):
            o += ["  %s          %s" % (what, pin), " " * 28 + "(rising edge-triggered cell FDRE clocked by clk  %s)" % edge]
        o += ["  Path Group:             clk", "  Path Type:              Setup (Max at Slow Process Corner)", "  Requirement:            %.3fns  (clk rise@%.3fns - clk rise@0.000ns)" % (period, period),
              "  Data Path Delay:        %.3fns  (logic %.3fns (%.3f%%)  route %.3fns (%.3f%%))" % (logic + route, logic, 100 * logic / (logic + route), route, 100 * route / (logic + route)),
              "  Logic Levels:           %d  (%s)" % (len(hops), " ".join("%s=%d" % (k, n) for k, n in sorted({h[1]: sum(x[1] == h[1] for x in hops) for h in hops}.items()))), "",
              "    Location             Delay type                Incr(ns)  Path(ns)    Netlist Resource(s)", rule, "    SLICE_X0Y2           FDRE                         0.000     0.000 r  %s/C" % start, rule]
        at = 0.456
        o.append("    SLICE_X0Y2           FDRE (Prop_fdre_C_Q)         0.456     0.456 r  %s/Q" % start)
        net = start.replace("_reg", "")
        for cell, kind, a, b, delay, before in hops:
            at += before
            o.append("                         net (fo=1, routed)           %.3f     %.3f    %s" % (before, at, net))
            at += delay
            said = "    SLICE_X0Y3           %s (Prop_%s_%s_%s)" % (kind, kind.lower(), a, b)
            tail = "%.3f     %.3f r  %s/%s" % (delay, at, cell, b)
            o += [said + " " * (54 - len(said)) + tail] if len(said) < 53 else [said, " " * 54 + tail]
            net = cell + "_n_0"
        o += ["                         net (fo=1, routed)           0.000     %.3f    %s" % (at, net), "    SLICE_X0Y3           FDRE                                         r  %s/D" % end, rule, ""]
    return "\n".join(o) + "\n"


def main():
    x = {n: Design(m, "FDRE") for n, m in load(sys.argv[1]).items()}
    la = {n: Design(m, "TRELLIS_FF") for n, m in load(sys.argv[2]).items()}
    order = ["accum", "limit", "meter"]
    write = {
        "vivado.edf": edif(x, order),
        "vivado.places": "blit-places 1\n" + "".join("%s/%s\t/work/meter.v\t%d\n" % (inst, name, line) for inst, mod in (("u_acc", "accum"), ("u_limit", "limit")) for name, _, line in x[mod].cells if line) +
                         "u_acc\t/work/meter.v\t11\nu_limit\t/work/meter.v\t12\n",
        "timing.rpt": timing(3.0),
        "lse_prim.v": verilog(la, order, "lse"),
        "synplify.vm": verilog(la, order, "synplify"),
    }
    for name, text in write.items():
        with open(os.path.join(HERE, name), "w", encoding="utf-8") as f:
            f.write(text)


main()

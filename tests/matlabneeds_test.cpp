// What a MATLAB program needs, read from its text (src/editor/matlabneeds.hpp):
// the functions it calls, those it makes, what Octave has not of them, and
// an Octave's answer read.
#include <cstdio>
#include <string>

#include "matlabneeds.hpp"

using namespace blit;

namespace {

int failed = 0;

void check(bool ok, const std::string& what) {
    if (ok) return;
    ++failed;
    std::printf("FAILED: %s\n", what.c_str());
}

bool uses(const MatlabCode& c, const std::string& name, std::vector<u32> lines) {
    const auto it = c.uses.find(name);
    return it != c.uses.end() && it->second == lines;
}

bool way(const MatlabCode& c, u32 line, std::string_view part) {
    for (const MatlabCode::Way& w : c.ways)
        if (w.line == line && w.what.find(part) != std::string::npos) return true;
    return false;
}

void names() {
    const MatlabCode c = matlab_code(
        "% table(1) in a comment\n"              // 1
        "%{\ndatetime\n%}\n"                     // 2..4
        "x = contains(names, 'a'); y = x';\n"    // 5
        "T = readtable('it''s table.csv');\n"    // 6
        "T.table = 3; T.Var(contains(a, b)) = 1;\n"  // 7
        "[m, idx] = maxk(x, 3); idx(1)\n"        // 8
        "z = butter(2, ...  splitlines\n"        // 9
        "    0.5);\n"                            // 10
        "f = @(t) sin(t) + helper(t);\n"         // 11
        "plotx(3, Color='r')\n"                  // 12
        "for k = 1:3, k, end\n"                  // 13
        "function y = helper(q)\n  y = strlength(q);\nend\n");  // 14..16
    check(uses(c, "contains", {5, 7}), "contains on its lines");
    check(uses(c, "readtable", {6}), "readtable");
    check(uses(c, "maxk", {8}), "maxk");
    check(uses(c, "butter", {9}), "butter");
    check(uses(c, "strlength", {15}), "strlength, after a block comment and a continuation");
    for (const char* no : {"table", "datetime", "T", "idx", "m", "splitlines", "helper", "t", "Color", "k", "Var", "q", "x", "r"}) check(!c.uses.contains(no), std::string("not used: ") + no);
    check(c.makes.contains("helper") && c.makes.contains("idx"), "what it makes");
    check(c.ways.empty(), "nothing written otherwise");
}

void ways() {
    const MatlabCode c = matlab_code(
        "a = \"x\" + n;\n"                       // 1
        "if s == \"on\", end\n"                  // 2
        "b = [\"a\", \"bc\"];\n"                 // 3
        "p = \"C:\\temp\";\n"                    // 4
        "fprintf(\"%d\\n\", 3); c = {\"a\", \"b\"};\n"  // 5
        "h = figure; h.Name = 'x';\n"            // 6
        "s.Name = 1; d = f(\"a\", \"b\");\n"     // 7
        "function r = g(v)\n"                    // 8
        "  arguments\n    v (1,1) double = 2\n  end\n  r = v;\nend\n");
    check(way(c, 1, "joins text"), "text added");
    check(way(c, 2, "compares texts"), "text compared");
    check(way(c, 3, "array of texts"), "an array of texts");
    check(way(c, 4, "backslash"), "a backslash kept");
    check(!way(c, 5, ""), "printf's format and a cell are the same in both");
    check(way(c, 6, "h.Name"), "a handle's property");
    check(!way(c, 7, ""), "a struct's field is not");
    check(way(c, 9, "arguments"), "an arguments block");
    check(!c.uses.contains("double"), "an argument's class is no call");
    const MatlabCode k = matlab_code("classdef sd < handle\n  properties\n    a (1,1) double = 1\n    b = 2\n  end\n  enumeration\n    One\n  end\n  methods\n    function r = f(o), r = pad(o.b); end\n  end\nend\n");
    check(way(k, 3, "property's size"), "a property checked");
    check(!way(k, 4, ""), "one that is not");
    check(way(k, 6, "enumeration"), "an enumeration");
    check(uses(k, "pad", {10}), "a method's call");
}

void lacks() {
    MatlabKnown known;
    check(matlab_known("butter", &known) && known.product == "Signal Processing Toolbox" && known.package == "signal", "butter's product and package");
    check(matlab_known("hamming", &known) && known.package == "core", "hamming is Octave's own");
    check(matlab_known("table", &known) && known.product == "MATLAB", "table is MATLAB's");
    check(!matlab_known("plot", &known), "plot is both's");
    check(octave_instead("splitlines") == "strsplit(text, \"\\n\")", "in splitlines' place");
    check(matlab_license_feature("Signal Processing Toolbox") == "Signal_Toolbox", "a licence's name");

    const MatlabCode c = matlab_code("t = table(1);\nb = butter(2, 0.5);\nq = mine(1);\nu = unheard(2);\nw = hamming(4);\nplot(b)\ns = \"a\" + \"b\";\n");
    auto ours = [](const std::string& n) { return n == "mine"; };
    const std::vector<OctaveLack> by_table = octave_lacks(c, "main.m", ours, nullptr);
    check(by_table.size() == 3, "by the table: table, butter and the text added, not " + std::to_string(by_table.size()));
    check(by_table[0].name == "butter" && by_table[0].package == "signal" && by_table[0].instead.empty(), "butter's package");
    check(by_table[1].name == "table" && by_table[1].package == "datatypes" && by_table[1].instead == "a struct of columns", "table");
    check(octave_lacks_line(by_table) == "Octave lacks butter (line 2, its signal package), table (line 1, its datatypes package); 1 thing it reads otherwise than MATLAB", octave_lacks_line(by_table));

    const std::vector<std::string> asked = octave_names(c, ours);
    const std::string ask = octave_ask(asked);
    check(ask.find("'butter','hamming','plot','table','unheard'") != std::string::npos, "asked: " + ask);
    std::map<std::string, std::string, std::less<>> missing;
    // (What Octave 11.3 said.)
    check(octave_answer("blit-octave 11.3.0\nblit-lacks table The 'table' function belongs to the 'datatypes' package from Octave Forge which seems to not be installed in your system.\n"
                        "blit-lacks butter The 'butter' function belongs to the \xE2\x80\x98signal\xE2\x80\x99 package from Octave Forge which you have installed but not loaded.  To load the package, run 'pkg load signal'\n"
                        "blit-lacks unheard \nblit-end\n",
                        &missing),
          "an answer");
    check(missing.size() == 2 && missing["table"] == "datatypes" && missing["unheard"].empty(), "what is missing");
    const std::vector<OctaveLack> by_octave = octave_lacks(c, "main.m", ours, &missing);
    check(by_octave.size() == 3 && by_octave[0].name == "table" && by_octave[0].package == "datatypes" && by_octave[1].name == "unheard" && !by_octave[1].what.empty(), "by its answer");
    std::map<std::string, std::string, std::less<>> none;
    check(!octave_answer("error: syntax error\n", &none), "no answer");
    const std::string page = octave_lacks_page(by_octave);
    check(page.find("| `table` | line 1 | MATLAB | its datatypes package: `pkg install -forge datatypes`; or `a struct of columns` |") != std::string::npos, page);
    check(octave_lacks_page({}).starts_with("Nothing"), "nothing lacking");
}

}  // namespace

int main() {
    names();
    ways();
    lacks();
    if (!failed) std::printf("ok\n");
    return failed ? 1 : 0;
}

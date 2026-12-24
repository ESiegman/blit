// How the values of a Simulink model flow (slxflow.hpp): the algebraic
// loops found in it, straight, through subsystems, tags and an atomic
// subsystem, and what breaks one; the blocks' sample times, their own, the
// model's defaults and those taken from what feeds them.
#include <cstdio>
#include <string>
#include <string_view>

#include "slx.hpp"
#include "slxflow.hpp"

using namespace blit;

namespace blit {
bool fs_mkdirs(const std::string&, std::string* why) { return *why = "not in this test", false; }
bool fs_write(const std::string&, std::string_view, std::string* why, unsigned) { return *why = "not in this test", false; }
}  // namespace blit

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// "1 Sum Sum; 2 Gain K Gain=2; 1>2; 2>1:2" as a system's XML.
static std::string system(const std::string& text) {
    std::string xml = "<System>";
    for (size_t at = 0; at < text.size();) {
        const size_t end = std::min(text.find("; ", at), text.size());
        const std::string one = text.substr(at, end - at);
        at = end + 2;
        if (const size_t gt = one.find('>'); gt != std::string::npos && one.find(' ') == std::string::npos) {
            auto port = [](const std::string& s, const char* way) {
                const size_t c = s.find(':');
                if (c != std::string::npos && s[c + 1] > '9') return s.substr(0, c) + "#" + s.substr(c + 1);
                return s.substr(0, c) + "#" + way + ":" + (c == std::string::npos ? "1" : s.substr(c + 1));
            };
            xml += "<Line><P Name=\"Src\">" + port(one.substr(0, gt), "out") + "</P><P Name=\"Dst\">" + port(one.substr(gt + 1), "in") + "</P></Line>";
            continue;
        }
        std::vector<std::string> w;
        for (size_t k = 0; k < one.size();) {
            const size_t sp = std::min(one.find(' ', k), one.size());
            w.push_back(one.substr(k, sp - k));
            k = sp + 1;
        }
        xml += "<Block SID=\"" + w[0] + "\" BlockType=\"" + w[1] + "\" Name=\"" + w[2] + "\">";
        for (size_t k = 3; k < w.size(); ++k) {
            const size_t eq = w[k].find('=');
            if (w[k].starts_with("system_")) xml += "<System Ref=\"" + w[k] + "\"/>";
            else {
                std::string v = w[k].substr(eq + 1);
                for (char& c : v) c = c == '~' ? ' ' : c;
                xml += "<P Name=\"" + w[k].substr(0, eq) + "\">" + v + "</P>";
            }
        }
        xml += "</Block>";
    }
    return xml + "</System>";
}

static SlxModel model(const std::string& root, const std::map<std::string, std::string>& others = {}, const std::string& defaults = {}) {
    std::map<std::string, std::string> parts = {{"simulink/blockdiagram.xml", "<ModelInformation><Model Name=\"m\">" + defaults + "</Model></ModelInformation>"},
                                                {"simulink/systems/system_root.xml", system(root)}};
    for (const auto& [id, text] : others) parts["simulink/systems/" + id + ".xml"] = system(text);
    return slx_from_parts(parts, "m");
}

static std::string name(const SlxModel& m, const SlxFlow& f, size_t k) { return m.systems[f.blocks[k].system].blocks[f.blocks[k].block].name; }

static std::string loops(const SlxModel& m) {
    const SlxFlow f = slx_flow(m);
    std::string out;
    for (const SlxLoop& l : f.loops) {
        out += out.empty() ? "" : " | ";
        for (const size_t b : l.ring) out += name(m, f, b) + " ";
        if (l.possible) out += "(possible)";
        if (l.atomic != ~size_t{0}) out += "(atomic " + name(m, f, l.atomic) + ")";
    }
    return out;
}

static std::string rates(const SlxModel& m) {
    const SlxFlow f = slx_flow(m);
    std::string out;
    for (size_t k = 0; k < f.blocks.size(); ++k) out += (k ? ", " : "") + name(m, f, k) + " " + slx_rate_text(f.rates[k]);
    return out;
}

int main() {
    // Loops.
    check("a sum and a gain", loops(model("1 Sum S; 2 Gain K; 3 Scope Out; 1>2; 2>1:2; 1>3")), "S K ");
    check("a unit delay breaks it", loops(model("1 Sum S; 2 UnitDelay Z; 1>2; 2>1:2")), "");
    check("a delay of no steps does not", loops(model("1 Sum S; 2 Delay Z DelayLength=0; 1>2; 2>1:2")), "S Z ");
    check("a block fed by itself", loops(model("1 Sum S; 1>1:2")), "S ");
    check("an integrator breaks it", loops(model("1 Sum S; 2 Integrator I; 1>2; 2>1:2")), "");
    check("but not by its reset", loops(model("1 Sum S; 2 Integrator I; 1>2:2; 2>1:2")), "S I ");
    check("a transfer function shorter over than under", loops(model("1 Sum S; 2 TransferFcn G Numerator=[1] Denominator=[1~2]; 1>2; 2>1:2")), "");
    check("and one as long", loops(model("1 Sum S; 2 TransferFcn G Numerator=[1,3] Denominator=[1~2]; 1>2; 2>1:2")), "S G ");
    check("and one that is a variable", loops(model("1 Sum S; 2 TransferFcn G Numerator=num Denominator=[1~2]; 1>2; 2>1:2")), "S G (possible)");
    check("a state space with no D", loops(model("1 Sum S; 2 StateSpace G D=0; 1>2; 2>1:2")), "");
    check("forward Euler, then backward", loops(model("1 Sum S; 2 DiscreteIntegrator A; 1>2; 2>1:2; 3 Sum T; 4 DiscreteIntegrator B IntegratorMethod=Integration:~Backward~Euler; 3>4; 4>3:2")), "T B ");
    check("a library block: not said", loops(model("1 Sum S; 2 Reference L; 1>2; 2>1:2")), "S L (possible)");
    check("a MATLAB Function is one block", loops(model("1 Sum S; 2 SubSystem F SFBlockType=MATLAB~Function system_2; 1>2; 2>1:2", {{"system_2", "3 Inport u; 4 Outport y"}})), "S F ");
    check("through a subsystem", loops(model("1 Sum S; 2 SubSystem C system_2; 1>2; 2>1:2", {{"system_2", "3 Inport u; 4 Gain K; 5 Outport y; 3>4; 4>5"}})), "S u K y ");
    check("a delay in the subsystem", loops(model("1 Sum S; 2 SubSystem C system_2; 1>2; 2>1:2", {{"system_2", "3 Inport u; 4 Memory Z; 5 Outport y; 3>4; 4>5"}})), "");
    const std::string two = "1 Sum S; 2 SubSystem C TreatAsAtomicUnit=on system_2; 1>2; 2:2>1:2; 2:1>6; 6 Scope Out";
    const std::map<std::string, std::string> inside = {{"system_2", "3 Inport u; 4 Gain K; 5 Outport y; 7 UnitDelay Z; 8 Outport d Port=2; 3>4; 4>5; 3>7; 7>8"}};
    check("only as the subsystem is atomic", loops(model(two, inside)), "S u d (atomic C)");
    std::string plain = two;
    plain.replace(plain.find(" TreatAsAtomicUnit=on"), 21, "");
    check("and not otherwise", loops(model(plain, inside)), "");
    check("a Goto and its From", loops(model("1 Sum S; 2 Goto G GotoTag=a; 3 From F GotoTag=a; 1>2; 3>1:2")), "S G F ");
    check("two of them", loops(model("1 Sum S; 2 Gain K; 1>2; 2>1:2; 3 Sum T; 4 Gain L; 3>4; 4>3:2")), "S K  | T L ");
    {
        const SlxModel m = model("1 Sum S; 2 SubSystem C system_2; 9 Scope Out; 1>2; 2>1:2; 1>9", {{"system_2", "3 Inport u; 4 Gain K; 5 Outport y; 3>4; 4>5"}});
        const SlxFlow f = slx_flow(m);
        std::string on;
        for (size_t s = 0; s < m.systems.size(); ++s)
            for (const SlxLine& l : m.systems[s].lines) on += f.looped(m, s, l) ? "1" : "0";
        check("the lines on it", on, "11011");
    }

    // Sample times.
    SlxRate r;
    std::string read;
    for (const char* t : {"-1", "0", "inf", "0.01", "1/100", "[0.01 0.002]", "[-1, 0]", "Ts", "[Ts, 0]", ""}) read += slx_rate_read(t, &r) ? slx_rate_text(r) + "; " : "inherited; ";
    check("as they are written", read, "inherited; continuous; constant; 0.01 s; 0.01 s; 0.01 s, from 0.002 s; inherited; Ts; [Ts, 0]; inherited; ");
    check("from what feeds it", rates(model("1 Sin W; 2 Gain K; 3 ZeroOrderHold H SampleTime=0.01; 4 Gain L; 5 Constant C; 6 Sum S; 1>2; 2>3; 3>4; 4>6; 5>6:2")),
          "W continuous, K continuous, H 0.01 s, L 0.01 s, C constant, S 0.01 s");
    check("the faster of two, and the step both have", rates(model("1 UnitDelay A SampleTime=0.02; 2 UnitDelay B SampleTime=0.01; 3 Sum S; 4 UnitDelay C SampleTime=0.03; 5 Sum T; 1>3; 2>3:2; 1>5; 4>5:2")),
          "A 0.02 s, B 0.01 s, S 0.01 s, C 0.03 s, T 0.01 s");
    check("a variable's", rates(model("1 UnitDelay A SampleTime=Ts; 2 Gain K; 3 UnitDelay B SampleTime=0.01; 4 Sum S; 1>2; 2>4; 3>4:2")), "A Ts, K Ts, B 0.01 s, S the faster of 0.01 s and Ts");
    check("a port that feeds one", rates(model("1 Inport u; 2 UnitDelay Z SampleTime=0.1; 3 Outport y; 1>2; 2>3")), "u 0.1 s, Z 0.1 s, y 0.1 s");
    check("nothing to tell it by", rates(model("1 Inport u; 2 Gain K; 1>2")), "u inherited, K inherited");
    check("the model's defaults", rates(model("1 Sin W; 2 Gain K; 1>2", {}, "<BlockParameterDefaults><Block BlockType=\"Sin\"><P Name=\"SampleTime\">0.5</P></Block></BlockParameterDefaults>")), "W 0.5 s, K 0.5 s");
    check("a triggered subsystem's", rates(model("1 Sin W; 2 SubSystem T system_2; 1>2; 1>2:trigger", {{"system_2", "3 Inport u; 4 Gain K; 6 TriggerPort Trigger; 3>4"}})), "W continuous, T triggered, u triggered, K triggered, Trigger triggered");
    check("a subsystem's: its blocks', or several", rates(model("1 Sin W; 2 SubSystem A system_2; 1>2", {{"system_2", "3 Inport u; 4 ZeroOrderHold H SampleTime=0.1; 3>4"}})), "W continuous, A several sample times, u continuous, H 0.1 s");
    {
        const SlxFlow f = slx_flow(model("1 UnitDelay A SampleTime=0.02; 2 UnitDelay B SampleTime=0.01; 3 Constant C; 4 Sin W; 5 UnitDelay D SampleTime=Ts"));
        std::string kinds;
        for (const SlxRate& k : f.kinds()) kinds += slx_rate_text(k) + "; ";
        check("in order", kinds, "continuous; 0.01 s; 0.02 s; Ts; constant; ");
    }
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("slxflow: all passed\n");
    return failed ? 1 : 0;
}

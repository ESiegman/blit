// Why a chip last reset (resetcause.hpp), its causes data: blit's own rules
// on Arm and RISC-V chips' SVDs (names as the CMSIS-SVD collection has
// them), one flag that brings others with it, flags that added up, codes,
// and a rule of a project's own for a chip with no SVD.
#include <cstdio>
#include <string>

#include "resetcause.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

struct Bits {
    const char* name;
    int lsb, width = 1;
};
static std::shared_ptr<const Svd> chip(const char* periph, u64 base, const std::vector<std::pair<const char*, std::vector<Bits>>>& regs) {
    auto s = std::make_shared<Svd>();
    SvdPeripheral p;
    p.name = periph, p.base = base;
    for (const auto& [name, bits] : regs) {
        SvdRegister r;
        r.name = name, r.address = base + 4 * p.registers.size();
        for (const Bits& b : bits) {
            SvdField f;
            f.name = b.name, f.lsb = static_cast<u32>(b.lsb), f.width = static_cast<u32>(b.width);
            r.fields.push_back(f);
        }
        p.registers.push_back(r);
    }
    s->peripherals.push_back(p);
    return s;
}

static std::map<u64, std::string> holds(u64 base, const std::vector<u32>& words) {
    std::string b;
    for (const u32 w : words)
        for (int i = 0; i < 4; ++i) b += static_cast<char>(w >> (8 * i));
    return {{base, b}};
}

static std::string said(const std::shared_ptr<const Svd>& svd, const std::map<u64, std::string>& got, const std::vector<ResetRule>& rules = reset_rules()) {
    const RegIndex ix(svd);
    return reset_report(reset_plan(rules, &ix), got).headline;
}

int main() {
    std::string why;
    check("blit's own rules read", reset_rules().size() >= 11 ? "ok" : std::to_string(reset_rules().size()), "ok");

    // An Arm chip: STM32F4's RCC.CSR, its flags adding up.
    const auto f4 = chip("RCC", 0x40023800, {{"CR", {{"HSEON", 16}}}, {"CSR", {{"LPWRRSTF", 31}, {"WWDGRSTF", 30}, {"WDGRSTF", 29}, {"SFTRSTF", 28}, {"PORRSTF", 27}, {"PADRSTF", 26}, {"BORRSTF", 25}, {"RMVF", 24}}}});
    const auto f4_says = [&](u32 csr) { return said(f4, holds(0x40023804, {csr})); };
    check("the watchdog, which pulls the pin low too", f4_says(0x24000000), "The independent watchdog ran out (WDGRSTF)");
    check("power on, with its brown-out and pin flags", f4_says(0x0E000000), "Power came on, or fell too low (PORRSTF)");
    check("the pin alone", f4_says(0x04000000), "The NRST pin was pulled low (PADRSTF)");
    check("cleared", f4_says(0), "No flag is set: the firmware has cleared them since");
    check("two since they were cleared", f4_says(0x34000000),
          "Since the flags were last cleared: the independent watchdog ran out (WDGRSTF); software asked for it, or a debugger did (SFTRSTF)");
    {
        const RegIndex ix(f4);
        const ResetReport r = reset_report(reset_plan(reset_rules(), &ix), holds(0x40023804, {0x24000000}));
        std::string all;
        for (const ResetLine& l : r.lines) all += std::to_string(l.style) + l.text + "|";
        check("the register, then each flag", all.substr(0, all.find("TF = 0  a low")), "0RCC.CSR  0x40023804  = 0x24000000|0|4\xE2\x97\x8B WWDGRSTF = 0  the window watchdog was fed too late or too early|3\xE2\x97\x8F WDGRSTF = 1  the independent watchdog ran out|4\xE2\x97\x8B LPWRRS");
        check("not read", reset_report(reset_plan(reset_rules(), &ix), {}).headline, "The registers that say why it reset could not be read");
    }
    // (An STM32H7's flags are in RSR, and again in the core's own C1_RSR: read once; its CSR has none.)
    {
        const std::vector<Bits> rsr{{"IWDG1RSTF", 26}, {"PINRSTF", 22}, {"CPURSTF", 17}, {"D1RSTF", 19}};
        const RegIndex ix(chip("RCC", 0x58024400, {{"CSR", {{"LSION", 0}}}, {"RSR", rsr}, {"C1_RSR", rsr}}));
        const ResetPlan p = reset_plan(reset_rules(), &ix);
        check("one of two copies read", p.registers.size() == 1 ? p.registers[0].name : std::to_string(p.registers.size()), "RCC.RSR");
        check("(and its domains' flags are the watchdog's)", reset_report(p, holds(0x58024404, {0x044A0000})).headline, "The independent watchdog ran out (IWDG1RSTF)");
    }
    // Two registers that say it together: a Pico's.
    {
        auto s = std::make_shared<Svd>(*chip("WATCHDOG", 0x40058008, {{"REASON", {{"FORCE", 1}, {"TIMER", 0}}}}));
        s->peripherals.push_back(chip("VREG_AND_CHIP_RESET", 0x40064008, {{"CHIP_RESET", {{"HAD_PSM_RESTART", 20}, {"HAD_RUN", 16}, {"HAD_POR", 8}}}})->peripherals[0]);
        std::map<u64, std::string> got = holds(0x40058008, {1});
        got.merge(holds(0x40064008, {0x100}));
        check("the watchdog, the power-on before it still said", said(s, got), "The watchdog ran out (TIMER)");
        got = holds(0x40058008, {0});
        got.merge(holds(0x40064008, {0x10000}));
        check("the RUN pin", said(s, got), "The RUN pin was pulled low (HAD_RUN)");
        s->peripherals[1] = chip("POWMAN", 0x4010002C, {{"CHIP_RESET", {{"HAD_GLITCH_DETECT", 26}, {"HAD_BOR", 17}, {"HAD_POR", 16}}}})->peripherals[0];
        got.merge(holds(0x4010002C, {1u << 17}));
        check("(an RP2350, the rule that knows more of its flags)", said(s, got), "The supply browned out (HAD_BOR)");
    }

    // RISC-V chips: flags in GigaDevice's names, codes on an FE310 and an ESP32-C3.
    const auto gd32 = chip("RCU", 0x40021024, {{"RSTSCK", {{"LPRSTF", 31}, {"WWDGTRSTF", 30}, {"FWDGTRSTF", 29}, {"SWRSTF", 28}, {"PORRSTF", 27}, {"EPRSTF", 26}, {"RSTFC", 24}}}});
    check("a GD32VF103", said(gd32, holds(0x40021024, {0x14000000})), "Software asked for it, or a debugger did (SWRSTF)");
    const auto fe310 = chip("PMU", 0x10000144, {{"pmucause", {{"resetcause", 8, 2}, {"wakeupcause", 0, 2}}}});
    check("an FE310", said(fe310, holds(0x10000144, {0x200})), "The watchdog ran out (resetcause = 2)");
    const auto c3 = chip("RTC_CNTL", 0x60008038, {{"RESET_STATE", {{"RESET_CAUSE_PROCPU", 0, 6}, {"RESET_CAUSE_APPCPU", 6, 6}}}});
    check("an ESP32-C3", said(c3, holds(0x60008038, {0x3015})), "The USB serial port asked for it (RESET_CAUSE_PROCPU = 21)");
    check("a code nobody wrote down", said(c3, holds(0x60008038, {0x3F})), "A cause blit does not know (RESET_CAUSE_PROCPU = 63)");

    // A soft core of one's own, with no SVD.
    std::vector<ResetRule> own;
    const char* mine = R"({ "resets": [ { "name": "My SoC", "registers": ["SYS.RSTINFO@0xF0001000"], "flags": [
        { "field": "WDT", "bits": "2", "cause": "the watchdog ran out", "implies": ["PIN"] }, { "field": "PIN", "bits": "0", "cause": "the button" } ], "none": "power came on" } ] })";
    check("a project's rules", reset_rules_read(mine, &own, &why) ? "ok" : why, "ok");
    const ResetPlan p = reset_plan(own, nullptr);
    check("(read where they say)", p.rule && p.registers.size() == 1 ? p.registers[0].name + " " + std::to_string(p.registers[0].address) : "none", "SYS.RSTINFO 4026535936");
    check("(its flag)", reset_report(p, holds(0xF0001000, {5})).headline, "The watchdog ran out (WDT)");
    check("(none set)", reset_report(p, holds(0xF0001000, {0})).headline, "Power came on");
    check("no rule fits", reset_plan(reset_rules(), nullptr).rule ? "one" : "none", "none");

    const auto bad = [&](const char* text) { return reset_rules_read(text, &own, &why) ? "read" : why; };
    check("not JSON", bad("{"), "not JSON: line 1, column 2");
    check("no list", bad(R"({"resets":1})"), "it has no \"resets\" list");
    check("no registers", bad(R"({"resets":[{"name":"x"}]})"), "\"x\" names no \"registers\"");
    check("a register with no peripheral", bad(R"({"resets":[{"name":"x","registers":["CSR"]}]})"), "\"x\": \"CSR\" is not PERIPHERAL.REGISTER");
    check("a flag with no cause", bad(R"({"resets":[{"registers":["A.B"],"flags":[{"field":"F"}]}]})"), "\"reset 1\": a flag needs its \"field\" and its \"cause\"");
    check("bits that are none", bad(R"({"resets":[{"name":"x","registers":["A.B"],"flags":[{"field":"F","bits":"1:4","cause":"c"}]}]})"), "\"x\": F's \"bits\" are not \"5\" or \"9:8\"");
    check("(none of those kept)", std::to_string(own.size()), "1");

    if (!failed) std::printf("resetcause: ok\n");
    return failed ? 1 : 0;
}

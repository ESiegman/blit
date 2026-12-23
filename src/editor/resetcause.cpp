#include "resetcause.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

#include "json.hpp"

namespace blit {

namespace {

// Each family's registers and fields as its SVD (the CMSIS-SVD collection's
// files) or reference manual names them; the ESP32s' codes as ESP-IDF's
// soc/reset_reasons.h does.
constexpr const char* kBuiltIn = R"json({ "resets": [
{ "name": "STM32, GD32 and CH32",
  "registers": ["RCC.CSR", "RCC.RSR", "RCC.C1_RSR", "RCC.RSTSCKR", "RCU.RSTSCK"],
  "flags": [
    { "field": "WWDGRSTF|WWDG1RSTF|WWDGTRSTF", "cause": "the window watchdog was fed too late or too early", "implies": ["PINRSTF", "D1RSTF", "D2RSTF", "CPURSTF"] },
    { "field": "IWDGRSTF|IWDG1RSTF|WDGRSTF|FWDGTRSTF", "cause": "the independent watchdog ran out", "implies": ["PINRSTF", "D1RSTF", "D2RSTF", "CPURSTF"] },
    { "field": "LPWRRSTF|LPWRSTF|LPRSTF", "cause": "a low-power mode was entered that the option bytes forbid", "implies": ["PINRSTF", "D1RSTF", "D2RSTF", "CPURSTF"] },
    { "field": "OBLRSTF", "cause": "the option bytes were loaded again", "implies": ["PINRSTF"] },
    { "field": "FIREWALLRSTF|FWRSTF", "cause": "the firewall was broken into", "implies": ["PINRSTF"] },
    { "field": "SFTRSTF|SWRSTF", "cause": "software asked for it, or a debugger did", "implies": ["PINRSTF", "D1RSTF", "D2RSTF", "CPURSTF"] },
    { "field": "PORRSTF|PWRRSTF", "cause": "power came on, or fell too low", "implies": ["BORRSTF", "PINRSTF", "D1RSTF", "D2RSTF", "CPURSTF"] },
    { "field": "BORRSTF", "cause": "the supply browned out, or power came on", "implies": ["PINRSTF", "D1RSTF", "D2RSTF", "CPURSTF"] },
    { "field": "PINRSTF|PADRSTF|EPRSTF", "cause": "the NRST pin was pulled low", "implies": ["D1RSTF", "D2RSTF", "CPURSTF"] },
    { "field": "D1RSTF", "cause": "the D1 domain's power was switched" },
    { "field": "D2RSTF", "cause": "the D2 domain's power was switched" },
    { "field": "CPURSTF", "cause": "the CPU alone was reset" } ],
  "none": "no flag is set: the firmware has cleared them since",
  "cleared": "The flags add up from reset to reset until a 1 is written to RMVF (RSTFC on a GD32)" },
{ "name": "nRF52, nRF53 and nRF91",
  "registers": ["POWER.RESETREAS", "RESET.RESETREAS", "POWER_NS.RESETREAS", "RESET_NS.RESETREAS"],
  "flags": [
    { "field": "DOG|DOG0", "cause": "the watchdog ran out" },
    { "field": "DOG1", "cause": "the second watchdog ran out" },
    { "field": "LOCKUP", "cause": "the CPU locked up (a fault inside a fault handler)" },
    { "field": "SREQ", "cause": "software asked for it (SYSRESETREQ, or a debugger's reset)" },
    { "field": "CTRLAP", "cause": "the debugger's access port (CTRL-AP) asked for it" },
    { "field": "OFF", "cause": "a pin woke it from System OFF" },
    { "field": "LPCOMP", "cause": "the low-power comparator woke it from System OFF" },
    { "field": "NFC", "cause": "an NFC field woke it from System OFF" },
    { "field": "VBUS", "cause": "USB power woke it from System OFF" },
    { "field": "DIF", "cause": "the debug interface woke it from System OFF" },
    { "field": "RESETPIN", "cause": "the reset pin was pulled low" } ],
  "none": "no flag is set: power came on or browned out, or the firmware has cleared them since",
  "cleared": "The flags add up from reset to reset until a 1 is written to each" },
{ "name": "RP2040",
  "registers": ["WATCHDOG.REASON", "VREG_AND_CHIP_RESET.CHIP_RESET"],
  "flags": [
    { "field": "TIMER", "cause": "the watchdog ran out", "implies": ["*"] },
    { "field": "FORCE", "cause": "software asked the watchdog for it", "implies": ["*"] },
    { "field": "HAD_PSM_RESTART", "cause": "the debug port asked for it" },
    { "field": "HAD_RUN", "cause": "the RUN pin was pulled low" },
    { "field": "HAD_POR", "cause": "power came on, or browned out" } ],
  "none": "no flag is set" },
{ "name": "RP2350",
  "registers": ["WATCHDOG.REASON", "POWMAN.CHIP_RESET"],
  "flags": [
    { "field": "TIMER", "cause": "the watchdog ran out", "implies": ["*"] },
    { "field": "FORCE", "cause": "software asked the watchdog for it", "implies": ["*"] },
    { "field": "HAD_WATCHDOG_RESET_RSM", "cause": "the watchdog reset the power-on state machine" },
    { "field": "HAD_WATCHDOG_RESET_SWCORE", "cause": "the watchdog reset the switched core" },
    { "field": "HAD_WATCHDOG_RESET_POWMAN", "cause": "the watchdog reset the power manager" },
    { "field": "HAD_WATCHDOG_RESET_POWMAN_ASYNC", "cause": "the watchdog reset the power manager, asynchronously" },
    { "field": "HAD_GLITCH_DETECT", "cause": "the glitch detector saw the supply disturbed" },
    { "field": "HAD_SWCORE_PD", "cause": "the switched core was powered down and up again" },
    { "field": "HAD_HZD_SYS_RESET_REQ", "cause": "the RISC-V debugger asked for it" },
    { "field": "HAD_DP_RESET_REQ", "cause": "the Arm debugger asked for it" },
    { "field": "HAD_RESCUE", "cause": "the debugger's rescue reset" },
    { "field": "HAD_RUN_LOW", "cause": "the RUN pin was pulled low" },
    { "field": "HAD_BOR", "cause": "the supply browned out" },
    { "field": "HAD_POR", "cause": "power came on" } ],
  "none": "no flag is set" },
{ "name": "SAM D, E and L",
  "registers": ["PM.RCAUSE", "RSTC.RCAUSE"],
  "flags": [
    { "field": "WDT", "cause": "the watchdog ran out" },
    { "field": "SYST", "cause": "software asked for it (SYSRESETREQ, or a debugger's reset)" },
    { "field": "NVM", "cause": "the flash controller asked for it" },
    { "field": "BACKUP", "cause": "it woke from backup sleep" },
    { "field": "EXT", "cause": "the RESETN pin was pulled low" },
    { "field": "BOD12|BODCORE", "cause": "the core's supply browned out" },
    { "field": "BOD33|BODVDD", "cause": "the supply browned out" },
    { "field": "POR", "cause": "power came on" } ],
  "none": "no flag is set" },
{ "name": "SAM 3, 4 and E70",
  "registers": ["RSTC.SR", "RSTC.RSTC_SR"],
  "codes": [ { "field": "RSTTYP", "values": { "0": "power came on (a general reset)", "1": "it woke from backup mode", "2": "the watchdog ran out", "3": "software asked for it", "4": "the NRST pin was pulled low" } } ] },
{ "name": "Kinetis",
  "registers": ["RCM.SRS0", "RCM.SRS1"],
  "flags": [
    { "field": "WDOG", "cause": "the watchdog ran out" },
    { "field": "LOCKUP", "cause": "the CPU locked up (a fault inside a fault handler)" },
    { "field": "SW", "cause": "software asked for it (SYSRESETREQ, or a debugger's reset)" },
    { "field": "MDM_AP", "cause": "the debugger's access port (MDM-AP) asked for it" },
    { "field": "JTAG", "cause": "JTAG asked for it" },
    { "field": "EZPT", "cause": "EzPort asked for it" },
    { "field": "SACKERR", "cause": "a peripheral did not answer when stop mode was entered" },
    { "field": "LOC", "cause": "the external clock was lost" },
    { "field": "LOL", "cause": "the PLL lost its lock" },
    { "field": "WAKEUP", "cause": "it woke from a low-leakage mode" },
    { "field": "POR", "cause": "power came on", "implies": ["LVD"] },
    { "field": "LVD", "cause": "the supply fell too low" },
    { "field": "PIN", "cause": "the RESET pin was pulled low" } ],
  "none": "no flag is set" },
{ "name": "i.MX RT",
  "registers": ["SRC.SRSR"],
  "flags": [
    { "field": "wdog_rst_b", "cause": "watchdog 1 or 2 ran out" },
    { "field": "wdog3_rst_b", "cause": "watchdog 3 ran out" },
    { "field": "lockup_sysresetreq|lockup", "cause": "the CPU locked up, or software asked for it (SYSRESETREQ)" },
    { "field": "tempsense_rst_b", "cause": "the chip was too hot" },
    { "field": "csu_reset_b", "cause": "the security unit asked for it" },
    { "field": "jtag_sw_rst", "cause": "software asked for it through JTAG" },
    { "field": "jtag_rst_b", "cause": "JTAG asked for it" },
    { "field": "ipp_user_reset_b", "cause": "the on/off button's reset" },
    { "field": "ipp_reset_b", "cause": "power came on, or the POR_B pin was pulled low" } ],
  "none": "no flag is set: the firmware has cleared them since",
  "cleared": "The flags add up from reset to reset until a 1 is written to each" },
{ "name": "Kendryte K210",
  "registers": ["SYSCTL.reset_status"],
  "flags": [
    { "field": "wdt0_reset_sts", "cause": "watchdog 0 ran out" },
    { "field": "wdt1_reset_sts", "cause": "watchdog 1 ran out" },
    { "field": "soft_reset_sts", "cause": "software asked for it" },
    { "field": "pin_reset_sts", "cause": "the reset pin was pulled low, or power came on" } ],
  "none": "no flag is set: the firmware has cleared them since",
  "cleared": "The flags stay until reset_sts_clr is written" },
{ "name": "SiFive FE310",
  "registers": ["PMU.pmucause", "AON.pmucause"],
  "codes": [ { "field": "resetcause", "bits": "9:8", "values": { "0": "power came on", "1": "the reset pin was pulled low", "2": "the watchdog ran out" } },
             { "field": "wakeupcause", "bits": "1:0", "of": "what woke it", "values": { "0": "that reset", "1": "the real-time clock", "2": "the dwakeup pin" } } ] },
{ "name": "ESP32",
  "registers": ["RTC_CNTL.RESET_STATE", "LP_CLKRST.RESET_CAUSE"],
  "codes": [ { "field": "RESET_CAUSE_PROCPU|RESET_CAUSE", "values": {
      "1": "power came on (or, on the later chips, browned out)", "3": "software reset the digital core", "5": "it woke from deep sleep", "6": "SDIO asked for it",
      "7": "main watchdog 0 ran out (the digital core reset)", "8": "main watchdog 1 ran out (the digital core reset)", "9": "the RTC watchdog ran out (the digital core reset)",
      "11": "main watchdog 0 ran out (the CPU reset)", "12": "software reset the CPU", "13": "the RTC watchdog ran out (the CPU reset)", "14": "the other CPU reset it",
      "15": "the supply browned out", "16": "the RTC watchdog ran out (all but the RTC's memory reset)", "17": "main watchdog 1 ran out (the CPU reset)", "18": "the super watchdog ran out",
      "19": "a glitch on the clock", "20": "the eFuses failed their check", "21": "the USB serial port asked for it", "22": "USB JTAG asked for it", "23": "a glitch on the supply", "24": "JTAG reset the CPU" } } ] }
] })json";

std::string upper(std::string_view s) {
    std::string o(s);
    for (char& c : o) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return o;
}

std::vector<std::string> split(std::string_view s, char at) {
    std::vector<std::string> out;
    for (size_t i = 0; i <= s.size();) {
        const size_t e = std::min(s.find(at, i), s.size());
        if (e > i) out.emplace_back(s.substr(i, e - i));
        i = e + 1;
    }
    return out;
}

// "5" and "9:8" into the lowest bit and how many; false when it is neither.
bool bits_read(std::string_view s, i32* lsb, i32* width) {
    if (s.empty()) return true;
    const auto part = [](std::string_view t, i32* v) {
        if (t.empty() || t.size() > 2 || !std::ranges::all_of(t, [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; })) return false;
        *v = std::atoi(std::string(t).c_str());
        return *v < 64;
    };
    const size_t colon = s.find(':');
    i32 hi = 0, lo = 0;
    if (colon == std::string_view::npos) {
        if (!part(s, &lo)) return false;
        hi = lo;
    } else if (!part(s.substr(0, colon), &hi) || !part(s.substr(colon + 1), &lo) || hi < lo) {
        return false;
    }
    *lsb = lo, *width = hi - lo + 1;
    return true;
}

std::string hex_words(u64 v, u32 bits) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%0*llx", static_cast<int>(std::max<u32>(bits / 4, 2)), static_cast<unsigned long long>(v));
    return b;
}

std::string capital(std::string s) {
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

}  // namespace

bool reset_rules_read(const std::string& text, std::vector<ResetRule>* out, std::string* why) {
    json::Doc doc;
    if (!doc.parse(text)) return *why = "not JSON: " + doc.error_where(), false;
    const json::Value all = doc.root()["resets"];
    if (!all.exists()) return true;  // (a file of other units' descriptions: chipdesc.hpp)
    if (!all.is_array()) return *why = "it has no \"resets\" list", false;
    std::vector<ResetRule> got;
    for (const json::Value v : all) {
        ResetRule r;
        r.name = std::string(v["name"].str());
        r.none = std::string(v["none"].str());
        r.cleared = std::string(v["cleared"].str());
        const std::string what = "\"" + (r.name.empty() ? "reset " + std::to_string(got.size() + 1) : r.name) + "\"";
        for (const json::Value x : v["registers"]) r.registers.emplace_back(x.str());
        if (r.registers.empty()) return *why = what + " names no \"registers\"", false;
        for (const std::string& n : r.registers)
            if (n.find('.') == std::string::npos) return *why = what + ": \"" + n + "\" is not PERIPHERAL.REGISTER", false;
        for (const json::Value x : v["flags"]) {
            ResetFlag f;
            f.fields = split(x["field"].str(), '|');
            f.cause = std::string(x["cause"].str());
            if (f.fields.empty() || f.cause.empty()) return *why = what + ": a flag needs its \"field\" and its \"cause\"", false;
            if (!bits_read(x["bits"].str(), &f.lsb, &f.width)) return *why = what + ": " + f.fields[0] + "'s \"bits\" are not \"5\" or \"9:8\"", false;
            for (const json::Value i : x["implies"]) f.implies.emplace_back(i.str());
            r.flags.push_back(std::move(f));
        }
        for (const json::Value x : v["codes"]) {
            ResetCode c;
            c.fields = split(x["field"].str(), '|');
            c.of = std::string(x["of"].str());
            if (c.fields.empty() || !x["values"].is_object()) return *why = what + ": a code needs its \"field\" and its \"values\"", false;
            if (!bits_read(x["bits"].str(), &c.lsb, &c.width)) return *why = what + ": " + c.fields[0] + "'s \"bits\" are not \"5\" or \"9:8\"", false;
            for (const json::Value m : x["values"]) c.values[std::strtoull(std::string(m.key()).c_str(), nullptr, 0)] = std::string(m.str());
            r.codes.push_back(std::move(c));
        }
        if (r.flags.empty() && r.codes.empty()) return *why = what + " has no \"flags\" and no \"codes\"", false;
        got.push_back(std::move(r));
    }
    out->insert(out->end(), std::make_move_iterator(got.begin()), std::make_move_iterator(got.end()));
    return true;
}

const std::vector<ResetRule>& reset_rules() {
    static const std::vector<ResetRule> rules = [] {
        std::vector<ResetRule> r;
        std::string why;
        if (!reset_rules_read(kBuiltIn, &r, &why)) std::fprintf(stderr, "blit: its reset causes: %s\n", why.c_str());
        return r;
    }();
    return rules;
}

ResetPlan reset_plan(const std::vector<ResetRule>& rules, const RegIndex* chip) {
    ResetPlan best;
    for (const ResetRule& rule : rules) {
        ResetPlan plan;
        std::vector<bool> flag_had(rule.flags.size()), code_had(rule.codes.size());
        for (const std::string& name : rule.registers) {
            const size_t dot = name.find('.'), at = name.find('@');
            const std::string periph = name.substr(0, dot), reg = name.substr(dot + 1, at == std::string::npos ? at : at - dot - 1);
            const SvdPeripheral* p = nullptr;
            const SvdRegister* in = chip ? chip->named(periph, reg, &p) : nullptr;
            SvdRegister r;
            if (in) r = *in, r.name = p->name + "." + in->name;
            else if (at != std::string::npos) r.name = periph + "." + reg, r.address = std::strtoull(name.c_str() + at + 1, nullptr, 0);
            else continue;
            const size_t before = plan.places.size();
            const auto place = [&](const std::vector<std::string>& fields, i32 lsb, i32 width, size_t i, bool code, std::vector<bool>* had) {
                if ((*had)[i]) return;  // (another of its registers has it: a core's own copy)
                for (const std::string& f : fields)
                    for (const SvdField& s : r.fields)
                        if (upper(s.name) == upper(f)) {
                            plan.places.push_back({r.name, s.name, r.address, s.lsb, s.width, i, code});
                            (*had)[i] = true;
                            return;
                        }
                // (Bits the rule says, where the SVD names no fields there.)
                if (lsb >= 0 && r.fields.empty()) plan.places.push_back({r.name, fields[0], r.address, static_cast<u32>(lsb), static_cast<u32>(width), i, code}), (*had)[i] = true;
            };
            for (size_t i = 0; i < rule.flags.size(); ++i) place(rule.flags[i].fields, rule.flags[i].lsb, rule.flags[i].width, i, false, &flag_had);
            for (size_t i = 0; i < rule.codes.size(); ++i) place(rule.codes[i].fields, rule.codes[i].lsb, rule.codes[i].width, i, true, &code_had);
            if (plan.places.size() > before) plan.registers.push_back(std::move(r));
        }
        if (plan.places.size() <= best.places.size()) continue;
        // (In the rule's order, whichever register each is in.)
        std::ranges::stable_sort(plan.places, [](const ResetPlace& a, const ResetPlace& b) { return a.code != b.code ? a.code : a.rule_at < b.rule_at; });
        plan.rule = &rule;
        best = std::move(plan);
    }
    return best;
}

ResetReport reset_report(const ResetPlan& plan, const std::map<u64, std::string>& got) {
    ResetReport out;
    if (!plan.rule) return out;
    std::vector<ResetLine> regs, rows;
    size_t unread = 0;
    for (const SvdRegister& r : plan.registers) {
        u64 v = 0;
        const bool have = reg_from(got, r, &v);
        if (!have) ++unread;
        regs.push_back({r.name + "  " + hex_words(r.address, 32) + "  = " + (have ? hex_words(v, r.size) : "(could not be read)"), static_cast<u8>(have ? 0 : 4)});
    }
    struct Set {
        const ResetFlag* flag = nullptr;
        std::string field;
        size_t row = 0;
    };
    std::vector<Set> set;
    std::string code_said;
    for (const ResetPlace& p : plan.places) {
        SvdRegister r;
        r.address = p.address;
        for (const SvdRegister& x : plan.registers)
            if (x.address == p.address) r.size = x.size;
        u64 v = 0;
        if (!reg_from(got, r, &v)) continue;
        SvdField f;
        f.lsb = p.lsb, f.width = p.width;
        const u64 value = svd_field_value(f, v);
        if (p.code) {
            const ResetCode& c = plan.rule->codes[p.rule_at];
            const auto it = c.values.find(value);
            const std::string words = it != c.values.end() ? it->second : "a cause blit does not know";
            rows.push_back({"\xE2\x97\x8F " + p.field + " = " + std::to_string(value) + "  " + (c.of.empty() ? "" : c.of + ": ") + words, 3});
            if (code_said.empty() && c.of.empty()) code_said = capital(words) + " (" + p.field + " = " + std::to_string(value) + ")";
            continue;
        }
        const ResetFlag& flag = plan.rule->flags[p.rule_at];
        rows.push_back({std::string(value ? "\xE2\x97\x8F " : "\xE2\x97\x8B ") + p.field + " = " + std::to_string(value) + "  " + flag.cause, static_cast<u8>(value ? 3 : 4)});
        if (value) set.push_back({&flag, p.field, rows.size() - 1});
    }
    // (Those no other that is set brings with it.)
    std::vector<Set> told;
    for (size_t i = 0; i < set.size(); ++i) {
        const Set* by = nullptr;
        for (size_t k = 0; k < set.size() && !by; ++k) {
            if (k == i) continue;
            for (const std::string& n : set[k].flag->implies)
                // (Two that imply each other: the first of them is told.)
                if ((n == "*" && k < i) || std::ranges::find(set[i].flag->fields, n) != set[i].flag->fields.end()) by = &set[k];
        }
        if (!by) told.push_back(set[i]);
        else rows[set[i].row].text += " (set along with " + by->field + ")", rows[set[i].row].style = 0;
    }
    if (rows.empty()) out.headline = "The registers that say why it reset could not be read";
    else if (!code_said.empty()) out.headline = code_said;
    else if (told.empty()) out.headline = capital(plan.rule->none.empty() ? "no flag is set" : plan.rule->none);
    else if (told.size() == 1) out.headline = capital(told[0].flag->cause) + " (" + told[0].field + ")";
    else {
        out.headline = "Since the flags were last cleared: ";
        for (size_t i = 0; i < told.size(); ++i) out.headline += (i ? "; " : "") + told[i].flag->cause + " (" + told[i].field + ")";
    }
    out.lines = std::move(regs);
    out.lines.push_back({"", 0});
    out.lines.insert(out.lines.end(), rows.begin(), rows.end());
    if (!plan.rule->cleared.empty() || unread) out.lines.push_back({"", 0});
    if (!plan.rule->cleared.empty()) out.lines.push_back({plan.rule->cleared + ".", 4});
    return out;
}

}  // namespace blit

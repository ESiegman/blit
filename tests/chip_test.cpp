// A chip's units read by their descriptions (chipexpr.hpp, chipdesc.hpp)
// and laid out as tabs (chipviews.hpp): blit's own descriptions on memory
// recorded from an Arm and a RISC-V chip (tests/chip/), other makes' on
// registers written here, and a project's own.
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>

#include "chipdesc.hpp"
#include "chipviews.hpp"
#include "corereg.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void check(const std::string& what, u64 got, u64 want) { check(what, std::to_string(got), std::to_string(want)); }

static std::string file(const std::string& name) {
    std::ifstream in(name);
    std::stringstream s;
    s << in.rdbuf();
    if (!in) std::printf("FAIL: %s cannot be read\n", name.c_str()), ++failed;
    return s.str();
}

// A recording: "0xE000E100: 00000101 ..." words from there on, "0xE000ED9C #2: ..."
// one with that region chosen, "$mie = 0x800" a register, "none" and "--------" what could not be read.
static ChipReads recorded(const std::string& name) {
    ChipReads out;
    std::istringstream in(file(name));
    for (std::string line; std::getline(in, line);) {
        if (line.empty() || line.starts_with("# ")) continue;
        if (line[0] == '$' || line[0] == '#') {
            const size_t eq = line.find(" = ");
            const std::string reg = line.substr(line[0] == '$' ? 1 : 0, eq - (line[0] == '$' ? 1 : 0)), v = line.substr(eq + 3);
            out.core[reg] = v == "none" ? std::nullopt : std::optional<u64>(std::strtoull(v.c_str(), nullptr, 0));
            continue;
        }
        const size_t colon = line.find(':'), pick = line.find('#');
        ChipWord w{std::strtoull(line.c_str(), nullptr, 16), pick < colon ? std::atoi(line.c_str() + pick + 1) : -1};
        std::istringstream words(line.substr(colon + 1));
        for (std::string v; words >> v; w.address += 4) out.words[w] = v[0] == '-' ? std::nullopt : std::optional<u32>(static_cast<u32>(std::strtoul(v.c_str(), nullptr, 16)));
    }
    return out;
}

struct Chip {
    std::shared_ptr<Svd> svd = std::make_shared<Svd>();
    std::unique_ptr<RegIndex> index;
    std::unique_ptr<ChipFacts> facts;
    ChipReads reads;
    std::vector<const ChipRule*> rules;
    void ready() {
        index = std::make_unique<RegIndex>(svd);
        facts = std::make_unique<ChipFacts>(index.get());
        for (const ChipRule& r : chip_rules()) rules.push_back(&r);
    }
};
static Chip chip_of(const std::string& svd, const std::string& rec, bool cortex_m) {
    Chip c;
    std::string why;
    if (!svd.empty() && !svd_read(file(svd), c.svd.get(), &why)) std::printf("FAIL: %s: %s\n", svd.c_str(), why.c_str()), ++failed;
    if (cortex_m) core_peripherals(c.svd.get());
    if (!rec.empty()) c.reads = recorded(rec);
    c.ready();
    return c;
}
static void peripheral(Chip* c, const char* name, u64 base, const std::vector<std::pair<const char*, u32>>& regs) {
    SvdPeripheral p;
    p.name = name, p.base = base;
    for (const auto& [n, off] : regs) {
        SvdRegister r;
        r.name = n, r.address = base + off;
        p.registers.push_back(r);
    }
    c->svd->peripherals.push_back(p);
}

// What a view asks for, answered from the recording until it asks for no
// more; how many rounds that took.
static size_t rounds(const Chip& c, ChipReads* so_far, const std::function<void(const ChipReads&, ChipAsk*)>& view) {
    for (size_t n = 1; n < 100; ++n) {
        ChipAsk ask;
        view(*so_far, &ask);
        if (ask.complete()) return n;
        for (const ChipWord& w : ask.wanted) {
            const auto it = c.reads.words.find(w);
            if (it == c.reads.words.end()) std::printf("FAIL: not recorded: 0x%llx #%lld\n", static_cast<unsigned long long>(w.address), static_cast<long long>(w.pick)), ++failed;
            so_far->words[w] = it == c.reads.words.end() ? std::nullopt : it->second;
        }
        for (const std::string& r : ask.core_wanted) {
            const auto it = c.reads.core.find(r);
            so_far->core[r] = it == c.reads.core.end() ? std::nullopt : it->second;
        }
    }
    return 0;
}

static std::string text_of(const Chip& c, ChipRule::Kind kind, bool all = false, const std::set<std::pair<i64, i64>>& open = {}) {
    ChipReads so_far;
    ChipText t;
    rounds(c, &so_far, [&](const ChipReads& reads, ChipAsk* ask) {
        t = {};
        const std::vector<ChipPlan> plans = chip_plans(c.rules, kind, *c.facts, reads, ask);
        if (!ask->complete()) return;
        if (plans.empty()) return t.put("none fits");
        if (kind == ChipRule::kInterrupts) chip_irqs_text(&t, chip_irqs(plans[0], all, *c.facts, reads, ask), "recorded", open, all);
        if (kind == ChipRule::kProtection) chip_protection_text(&t, chip_protection(plans[0], *c.facts, reads, ask), *c.facts, "recorded");
        if (kind == ChipRule::kRing)
            for (const ChipPlan& p : plans)
                for (const ChipRing& r : chip_rings(p, *c.facts, reads, ask)) chip_ring_text(&t, r, 0, "", "recorded");
    });
    return t.text;
}

// The access of the address in the map, "rwx r--", and what decides there.
static std::string may(const Chip& c, u64 at) {
    ChipReads so_far;
    std::string out;
    rounds(c, &so_far, [&](const ChipReads& reads, ChipAsk* ask) {
        const std::vector<ChipPlan> plans = chip_plans(c.rules, ChipRule::kProtection, *c.facts, reads, ask);
        if (plans.empty()) return void(out = "none fits");
        const ChipProtection p = chip_protection(plans[0], *c.facts, reads, ask);
        out = "nowhere";
        for (const ChipProtection::Piece& k : p.pieces) {
            if (at < k.start || at >= k.end) continue;
            out.clear();
            for (const u8 a : k.access) out += std::string(a & kMayRead ? "r" : "-") + (a & kMayWrite ? "w" : "-") + (a & kMayRun ? "x " : "- ");
            out += k.clash ? "clash" : k.region >= 0 ? "region " + std::to_string(p.regions[static_cast<size_t>(k.region)].n) : k.span >= 0 ? plans[0].rule->spans[static_cast<size_t>(k.span)].name : "nothing";
        }
    });
    return out;
}

// Rings in a word each: "receive HHF closes".
static std::string rings(const Chip& c, const char* rule = nullptr, u64 head = 0) {
    ChipReads so_far;
    std::string out;
    rounds(c, &so_far, [&](const ChipReads& reads, ChipAsk* ask) {
        out.clear();
        const auto word = [&](const ChipRing& r) {
            static constexpr const char* kEnds[] = {"closes", "ends", "joins", "cut", "unread"};
            out += (out.empty() ? "" : "; ") + std::string(r.rule->transmit ? "transmit " : "receive ");
            for (const ChipRing::Entry& e : r.entries) out += !e.read ? '?' : e.hardware ? 'H' : 'F';
            out += std::string(" ") + kEnds[r.end];
            for (size_t i = 0; i < r.entries.size(); ++i)
                if (r.now && *r.now == r.entries[i].at) out += ", at " + std::to_string(i);
            for (const ChipRing::Entry& e : r.entries) out += " " + std::to_string(e.length.value_or(0));
        };
        for (const ChipPlan& p : chip_plans(c.rules, ChipRule::kRing, *c.facts, reads, ask)) {
            if (rule && p.rule->name.find(rule) == std::string::npos) continue;
            if (head) word(chip_ring(p, head, *c.facts, reads, ask));
            else
                for (const ChipRing& r : chip_rings(p, *c.facts, reads, ask)) word(r);
        }
    });
    return out;
}

static void expressions() {
    struct Plain final : ChipScope {
        ChipValue name(std::string_view n) override { return n == "n" ? ChipValue{5} : n == "later" ? ChipValue{0, ChipValue::kWanted} : ChipValue{0, ChipValue::kFailed}; }
        ChipValue word(u64 a) override { return a == 0x10 ? ChipValue{0xABCD1234} : ChipValue{0, ChipValue::kFailed}; }
        ChipValue core(const std::string& r) override { return r == "cfg1" ? ChipValue{0x55} : ChipValue{0, ChipValue::kFailed}; }
        bool has_register(u64 a) override { return a == 0x10; }
    } scope;
    const auto value = [&](const char* text) {
        ChipExpr e;
        std::string why;
        if (!e.parse(text, &why)) return why;
        const ChipValue v = e.eval(scope);
        return v.state == ChipValue::kWanted ? std::string("wanted") : v.state == ChipValue::kFailed ? std::string("failed") : std::to_string(v.v);
    };
    const std::pair<const char*, const char*> cases[] = {
        {"1 + 2 * 3", "7"}, {"(1 + 2) * 3", "9"}, {"1 << 8 - 3", "32"}, {"7 & 3 + 1", "4"}, {"1 | 6 ^ 2", "5"}, {"0x1F", "31"}, {"0b101", "5"}, {"~0 >> 60", "15"}, {"!n", "0"}, {"-1 + 2", "1"},
        {"@0x10[15:8]", "18"}, {"@(8 + 8)[n]", "1"}, {"@0x10[7:0] == 0x34 ? n : 9", "5"}, {"$cfg{n - 4}[6:4]", "5"}, {"has($nothing)", "0"}, {"has(@0x10)", "1"}, {"has($nothing) && $nothing", "0"}, {"$nothing | 1", "failed"},
        {"known(0x10) + known(0x14)", "1"}, {"pick(n - 4, 10, 20, 30)", "20"}, {"pick(n, 1)", "failed"}, {"ones(0xF0F)", "8"}, {"later || 1", "wanted"}, {"1 || later", "1"}, {"nothing + later", "wanted"}, {"1 / 0", "failed"},
        {"n < 6 && n >= 5 && n != 4", "1"}, {"1 << 64", "0"}, {"3 - 1 - 1", "1"},
        {"1 +", "\"1 +\": a value is missing at its end"}, {"(1", "\"(1\": ')' is missing"}, {"1 2", "\"1 2\": \"2\" is not expected there"}, {"sum(1)", "\"sum(1)\": there is no \"sum()\""}, {"0x1G", "\"0x1G\": \"0x1G\" is no number"}, {"x[1", "\"x[1\": ']' is missing"},
    };
    for (const auto& [text, want] : cases) check(text, value(text), want);
    ChipWords w;
    std::string why;
    check("words read", w.parse("level {n} of {$cfg{n - 4}}, {gone}", &why) ? "ok" : why, "ok");
    check("words", w.say(scope), "level 5 of 85, ?");
    check("words cut short", w.parse("level {n", &why) ? "ok" : why, "\"{n\": '}' is missing");
}

static void arm() {
    const Chip c = chip_of("tests/chip/arm.svd", "tests/chip/arm.rec", true);
    check("Arm: interrupts", text_of(c, ChipRule::kInterrupts, false, {{0, 0}}), file("tests/chip/arm.irqs.txt"));
    check("Arm: protection", text_of(c, ChipRule::kProtection), file("tests/chip/arm.protection.txt"));
    check("Arm: rings", text_of(c, ChipRule::kRing), file("tests/chip/arm.rings.txt"));
    check("Arm: the default map under the regions", may(c, 0x60000000), "rwx --- default map: external RAM");
    check("Arm: the core's own registers", may(c, 0xE000E100), "rw- --- the core's own registers");
    check("Arm: a subregion that is off", may(c, 0x20004000), "rw- rw- region 1");
    // Only what is enabled is read: not the priorities of the other lines.
    ChipReads so_far;
    rounds(c, &so_far, [&](const ChipReads& reads, ChipAsk* ask) {
        for (const ChipPlan& p : chip_plans(c.rules, ChipRule::kInterrupts, *c.facts, reads, ask)) chip_irqs(p, false, *c.facts, reads, ask);
    });
    check("Arm: a priority of no enabled line is not read", so_far.words.contains({0xE000E410}), 0);

    // The grouping an STM32H743 starts with (PRIGROUP 0: every bit a level), and none of them one.
    for (const auto& [group, want] : {std::pair<u32, const char*>{0, "\n8 levels that interrupt one another\n"}, {7, "\nNone interrupts another: one level, 8 orders within it\n"}}) {
        Chip g = chip_of("tests/chip/arm.svd", "tests/chip/arm.rec", true);
        g.reads.words[{0xE000ED0C}] = 0xFA050000 | group << 8;
        check(want, text_of(g, ChipRule::kInterrupts, false, {{0, 0}}).contains(want), 1);
    }

    Chip off = chip_of("", "tests/chip/arm.rec", true);
    off.reads.words[{0xE000ED94}] = 0;
    check("Arm: the MPU off, and no SVD", may(off, 0x20001000), "rwx rwx default map: code and SRAM");
    off.reads.words[{0xE000ED90}] = 0;
    check("Arm: no MPU at all", text_of(off, ChipRule::kProtection).find("This core has no protection regions") != std::string::npos, 1);
    off.reads.core["basepri"] = 0x40, off.reads.core["primask"] = 1;
    const std::string held = text_of(off, ChipRule::kInterrupts);
    check("Arm: BASEPRI holds back", held.find("BASEPRI holds it back") != std::string::npos, 1);
    check("Arm: PRIMASK said", held.find("PRIMASK is set") != std::string::npos, 1);

    // Armv8-M: a limit, attributes by an index, and an overlap that faults.
    Chip v8 = chip_of("", "", true);
    auto& w = v8.reads.words;
    w[{0xE000ED50}] = 0x00101F40, w[{0xE000ED90}] = 8 << 8, w[{0xE000ED94}] = 5, w[{0xE000EDC0}] = 0x0044FF04, w[{0xE000EDC4}] = 0, w[{0xE000ED98}] = 0;
    for (i64 n = 0; n < 8; ++n) w[{0xE000ED9C, n}] = 0, w[{0xE000EDA0, n}] = 0;
    w[{0xE000ED9C, 0}] = 0x08000000 | 3 << 1, w[{0xE000EDA0, 0}] = 0x0807FFE0 | 1 << 1 | 1;  // read and run by all, cached
    w[{0xE000ED9C, 1}] = 0x20000000 | 1 << 1 | 1, w[{0xE000EDA0, 1}] = 0x2000FFE0 | 2 << 1 | 1;  // read and written by all, not cached
    w[{0xE000ED9C, 2}] = 0x20008000 | 1, w[{0xE000EDA0, 2}] = 0x20017FE0 | 1;  // privileged alone, device; half of it over region 1
    check("v8-M: code", may(v8, 0x08040000), "r-x r-x region 0");
    check("v8-M: RAM", may(v8, 0x20000100), "rw- rw- region 1");
    check("v8-M: two regions", may(v8, 0x20008000), "--- --- clash");
    check("v8-M: the second alone", may(v8, 0x20017FFF), "rw- --- region 2");
    check("v8-M: past it", may(v8, 0x20018000), "rwx --- default map: code and SRAM");
    const std::string v8_text = text_of(v8, ChipRule::kProtection);
    check("v8-M: attributes", v8_text.find("region 0  cached") != std::string::npos && v8_text.find("region 1  not cached") != std::string::npos && v8_text.find("region 2  device") != std::string::npos, 1);
}

static void riscv() {
    Chip c = chip_of("tests/chip/rv.svd", "tests/chip/rv.rec", false);
    check("RISC-V: interrupts", text_of(c, ChipRule::kInterrupts, false, {{0, 3}}), file("tests/chip/rv.irqs.txt"));
    check("RISC-V: protection", text_of(c, ChipRule::kProtection), file("tests/chip/rv.protection.txt"));
    check("RISC-V: rings", text_of(c, ChipRule::kRing), file("tests/chip/rv.rings.txt"));
    check("RISC-V: a list named, one that closes", rings(c, "GDMA transmit", 0x80000024), "transmit HF closes 0 0");
    for (const u64 a : {0x80000048, 0x8000004C, 0x80000050}) c.reads.words[{a}] = std::nullopt;
    check("RISC-V: one that is nowhere", rings(c, "GDMA transmit", 0x80000048), "transmit ? unread 0");

    // A list of one descriptor sent to its end, as an ESP32-S3 leaves it: no
    // descriptor's address but the link register's low 20 bits.
    Chip sent = chip_of("tests/chip/rv.svd", "tests/chip/rv.rec", false);
    auto& s = sent.reads.words;
    s[{0x80002000}] = 0x0089F6CC, s[{0x80002010}] = 0, s[{0x80002014}] = 0;
    s[{0x4089F6CC}] = 0x40100100, s[{0x4089F6D0}] = 0x40896600, s[{0x4089F6D4}] = 0;
    check("RISC-V: a list the DMA is done with", rings(sent, "GDMA transmit").substr(0, 21), "transmit F ends 256");

    // With mseccfg.MML the same settings mean something else (Smepmp).
    c.reads.core["mseccfg"] = 1;
    check("Smepmp: locked is machine mode's", may(c, 0x20400000 - 4), "--- --- region 0");
    check("Smepmp: not locked is user mode's", may(c, 0x20400000), "--- r-x region 1");
    check("Smepmp: no region", may(c, 0x40000000), "rw- --- no region");

    // 64 bits: eight settings a register, the even ones alone.
    Chip w64 = chip_of("", "", false);
    w64.reads.core = {{kChipWordSize, 8}, {"pmpcfg0", u64{0x1F} << 56}, {"pmpcfg2", 0x99}};
    for (int i = 0; i < 16; ++i) w64.reads.core["pmpaddr" + std::to_string(i)] = 0;
    w64.reads.core["pmpaddr7"] = 0x100000000 >> 2 | 0x1FFFFFF, w64.reads.core["pmpaddr8"] = 0x80000000 >> 2 | 0x1FF;
    check("RV64: the eighth", may(w64, 0x10FFFFFFF), "rwx rwx region 7");
    check("RV64: past it", may(w64, 0x110000000), "rwx --- no region");
    check("RV64: the ninth, locked", may(w64, 0x80000FFF), "r-- r-- region 8");
    check("a chip with none of them", text_of(chip_of("", "", false), ChipRule::kProtection), "none fits");
    check("and no interrupt controller known", text_of(chip_of("", "", false), ChipRule::kInterrupts), "none fits");

    // Two contexts, as the SVD's registers say.
    Chip two = chip_of("", "", false);
    peripheral(&two, "PLIC", 0xC000000, {{"threshold0", 0x200000}, {"threshold1", 0x201000}});
    two.svd->interrupts = {{"DMA", "", 1}, {"UART", "", 2}};
    two.ready();
    two.reads.words = {{{0xC000004}, 3}, {{0xC000008}, 1}, {{0xC001000}, 4}, {{0xC002000}, 6}, {{0xC002080}, 4}, {{0xC200000}, 0}, {{0xC201000}, 2}};
    const std::string both = text_of(two, ChipRule::kInterrupts);
    check("two contexts", both.find("context 0\n") != std::string::npos && both.find("context 1\n") != std::string::npos, 1);
    check("the second's threshold", both.find("the threshold (2) holds it back") != std::string::npos, 1);
}

static std::vector<std::pair<ChipWord, std::optional<u32>>> words(u64 at, const std::vector<u32>& v) {
    std::vector<std::pair<ChipWord, std::optional<u32>>> out;
    for (const u32 x : v) out.push_back({{at}, x}), at += 4;
    return out;
}

// Other makes' descriptors, each a small ring as its manual lays it out.
static void makes() {
    const auto with = [](const char* name, u64 base, const std::vector<std::pair<const char*, u32>>& regs, const std::vector<std::pair<u64, std::vector<u32>>>& mem) {
        Chip c;
        peripheral(&c, name, base, regs);
        c.ready();
        for (const auto& [at, v] : mem)
            for (const auto& w : words(at, v)) c.reads.words.insert(w);
        return c;
    };
    constexpr u32 kOwn = 1u << 31;
    check("DesignWare, in a row, 32 bytes each",
          rings(with("Ethernet_DMA", 0x40029000, {{"DMABMR", 0}, {"DMARDLAR", 0xC}, {"DMATDLAR", 0x10}, {"DMACHRDR", 0x4C}},
                     {{0x40029000, {1 << 7}}, {0x4002900C, {0x20000000, 0}}, {0x4002904C, {0x20000020}}, {0x20000000, {(70u << 16) | 0x300, 1524, 0, 0}}, {0x20000020, {kOwn, 1 << 15 | 1524, 0, 0}}})),
          "receive FH closes, at 1 70 1524");
    check("DesignWare QoS, its length in a register",
          rings(with("Ethernet_DMA", 0x40029000, {{"DMACCR", 0x100}, {"DMACRxDLAR", 0x11C}, {"DMACRxRLR", 0x130}, {"DMACCARxDR", 0x14C}},
                     {{0x40029100, {0}}, {0x4002911C, {0x30040000}}, {0x40029130, {2}}, {0x4002914C, {0x30040010}}, {0x30040000, {1, 0, 0, 0x30000000 | 90}}, {0x30040010, {2, 0, 0, kOwn}}, {0x30040020, {3, 0, 0, kOwn}}})),
          "receive FHH closes, at 1 90 0 0");
    const Chip gem = with("GMAC", 0x40050000, {{"RBQB", 0x18}, {"TBQB", 0x1C}}, {{0x40050018, {0x20400008, 0}}, {0x20400000, {0x20401001, 0xC040, 0x20402000, 0, 0x20403002, 0}}});
    check("GEM: its registers do not say where the ring starts", rings(gem), "");
    check("GEM: named", rings(gem, "receive, Cadence", 0x20400000), "receive FHH closes, at 1 64 0 0");
    check("NXP", rings(with("ENET", 0x402D8000, {{"ECR", 0x24}, {"RDSR", 0x180}, {"TDSR", 0x184}}, {{0x402D8024, {0}}, {0x402D8180, {0x20000000, 0}}, {0x20000000, {0x08000040, 0x20001000, kOwn | 1 << 29, 0x20002000}}})),
          "receive FH closes 64 0");
    // A ring whose last leads into its middle, and one that never comes back.
    check("a ring that does not close", rings(with("EMAC_DMA", 0x3FF69000, {{"DMARXBASEADDR", 0xC}}, {{0x3FF6900C, {0x100}}, {0x100, {kOwn, 1 << 14, 0, 0x110}}, {0x110, {kOwn, 1 << 14, 0, 0x120}}, {0x120, {kOwn, 1 << 14, 0, 0x110}}}), "receive"),
          "receive HHH joins 0 0 0");
}

static void own() {
    // A project's own controller and DMA, on a chip with no SVD.
    const std::string text = R"json({
      "interrupts": [ { "name": "My SoC", "registers": { "intc": "INTC@0xF0000000" }, "end": "4", "enabled": "@intc[n]", "set": "@(intc + 4 + 4 * n)", "level": "set", "urgent": "low" } ],
      "rings": [ { "name": "My DMA", "direction": "transmit", "registers": { "base": "DMA.BASE@0xF0001000" }, "head": "@base", "size": "8", "owner": "@at[0]", "next": "@(at + 4)", "hardware": "the engine", "software": "the driver" } ] })json";
    std::vector<ChipRule> rules;
    std::string why;
    check("a project's own read", chip_rules_read(text, &rules, &why) ? "ok" : why, "ok");
    Chip c;
    c.facts = std::make_unique<ChipFacts>(nullptr);
    for (const ChipRule& r : rules) c.rules.push_back(&r);
    for (const auto& w : words(0xF0000000, {5, 2, 0, 1, 0})) c.reads.words.insert(w);
    for (const auto& w : words(0xF0001000, {0x100})) c.reads.words.insert(w);
    for (const auto& w : words(0x100, {1, 0x108, 0, 0})) c.reads.words.insert(w);
    const std::string irqs = text_of(c, ChipRule::kInterrupts);
    check("its interrupts, the most urgent first", irqs.find("IRQ 2") < irqs.find("IRQ 0") && irqs.find("IRQ 1") == std::string::npos, 1);
    check("its ring", text_of(c, ChipRule::kRing).find("2 descriptors of 8 bytes from 0x00000100: 1 the engine's, 1 the driver's") != std::string::npos, 1);

    const std::pair<const char*, const char*> wrong[] = {
        {"[", "not JSON: line 1, column 2"},
        {R"({"rings":[{"name":"X","direction":"receive","owner":"@at","next":"0"}]})", "\"X\": it needs \"size\""},
        {R"({"rings":[{"name":"X","size":"8","owner":"@at","next":"0"}]})", "\"X\": its \"direction\" is \"receive\" or \"transmit\""},
        {R"({"rings":[{"name":"X","direction":"receive","size":"8","owner":"@att","next":"0"}]})", "\"X\": \"owner\" uses \"att\", which is not told"},
        {R"({"interrupts":[{"name":"X","urgent":"low","end":"4","enabled":"1 +","set":"0","level":"set"}]})", "\"X\": \"enabled\" is \"1 +\": a value is missing at its end"},
        {R"({"interrupts":[{"urgent":"low"}]})", "interrupts 1: it has no \"name\""},
        {R"({"protection":[{"name":"X","let":{"a":"b","b":"1"}}]})", "\"X\": \"a\" uses \"b\", which is not told"},
        {R"({"protection":[{"name":"X","on":"1","count":"1","region":"1","start":"0","size":"1","access":{"all":"r"}}]})", "\"X\": its \"wins\" is \"last\", \"first\" or \"none\": which of two regions that overlap decides"},
    };
    for (const auto& [t, want] : wrong) {
        std::vector<ChipRule> none;
        why.clear();
        check(t, chip_rules_read(t, &none, &why) ? "read" : why, want);
    }
    check("nothing in it", chip_rules_read("{}", &rules, &why) ? "ok" : why, "ok");
    // Two that lead to each other cannot be written; one on a register whose read changes it is not read.
    Chip clears;
    peripheral(&clears, "Ethernet_DMA", 0x40029000, {{"DMARDLAR", 0xC}});
    clears.svd->peripherals[0].registers[0].read_clears = true;
    clears.ready();
    check("a register that reading changes is not read", rings(clears), "");
}

int main(int argc, char** argv) {
    // (--write: the tabs' texts written anew, to be looked at before they are kept.)
    if (argc > 1 && std::string(argv[1]) == "--write") {
        const auto keep = [](const std::string& to, const std::string& text) { std::ofstream(to) << text; };
        const Chip a = chip_of("tests/chip/arm.svd", "tests/chip/arm.rec", true), r = chip_of("tests/chip/rv.svd", "tests/chip/rv.rec", false);
        keep("tests/chip/arm.irqs.txt", text_of(a, ChipRule::kInterrupts, false, {{0, 0}})), keep("tests/chip/rv.irqs.txt", text_of(r, ChipRule::kInterrupts, false, {{0, 3}}));
        keep("tests/chip/arm.protection.txt", text_of(a, ChipRule::kProtection)), keep("tests/chip/rv.protection.txt", text_of(r, ChipRule::kProtection));
        keep("tests/chip/arm.rings.txt", text_of(a, ChipRule::kRing)), keep("tests/chip/rv.rings.txt", text_of(r, ChipRule::kRing));
        return failed != 0;
    }
    check("blit's own rules read", chip_rules().size(), 15);
    expressions();
    arm();
    riscv();
    makes();
    own();
    if (!failed) std::printf("ok\n");
    return failed != 0;
}

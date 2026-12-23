// Instruction traces (src/editor/itrace.hpp): each format's decoder against
// recordings made elsewhere, a program of the test's own followed, and
// buffers that wrapped, are cut short or are damaged.
//
// The ETM's are OpenCSD's (its decoder/tests/snapshots: Copyright Arm
// Limited, BSD-3-Clause), with what its own decoder makes of each. RISC-V's
// are packets the specification's own encoder model wrote (riscv-trace-spec,
// referenceFlow) of what a program ran in QEMU: tests/itrace/README.md.
#include <cstdio>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include "itrace.hpp"
#include "itraceunit.hpp"
#include "traceindex.hpp"
#include "tracereaders.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static std::string bytes_of(std::string_view hex) {
    std::string s;
    auto v = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
    for (size_t i = 0; i + 1 < hex.size(); i += 2) s += static_cast<char>(v(hex[i]) << 4 | v(hex[i + 1]));
    return s;
}
static std::string hex(u64 v) {
    char b[24];
    std::snprintf(b, sizeof b, "%llx", static_cast<unsigned long long>(v));
    return b;
}

// What ran: "from-to" of each stretch (joined where one goes on from the
// last), and what was said between.
static std::string ran(const ItTrace& t) {
    std::string s = t.why;
    size_t m = 0;
    u64 from = 0, to = 0;
    auto put = [&] {
        if (to) s += (s.empty() ? "" : " ") + hex(from) + "-" + hex(to);
        to = 0;
    };
    for (size_t r = 0; r <= t.runs.size(); ++r) {
        for (; m < t.marks.size() && t.marks[m].run <= r; ++m) {
            const ItMark& k = t.marks[m];
            put();
            s += s.empty() ? "" : " ";
            if (k.kind == ItMark::kException) s += "exception " + std::to_string(k.number) + ", on at " + hex(k.pc);
            else if (k.kind == ItMark::kLost) s += "[lost " + std::to_string(k.at) + " to " + std::to_string(k.to) + ": " + k.text + "]";
            else s += "[" + std::to_string(k.at) + ": " + k.text + "]";
        }
        if (r == t.runs.size()) break;
        const ItRun& run = t.runs[r];
        if (run.from != to) put(), from = run.from;
        to = run.to;
        if (run.end == ItRun::kOutOf) put(), s += " out of it";
    }
    put();
    return s;
}

struct Code {
    u64 at;
    const char* hex;
};

// ---------------------------------------------------------------- Arm's ETM

struct EtmCase {
    const char* what;
    std::map<std::string, u64> with;
    const char* trace;
    std::vector<Code> code;
    const char* want;
};
static const EtmCase kEtm[] = {
    {"a Cortex-M55: loops of Armv8.1-M, calls and returns", {{"config", 0x1}, {"idr0", 0x280006e1}, {"idr2", 0x4}, {"idr8", 0x0}},
     "000000000000000000000080010083019a4f000096819afcfefaf8fdfdd6fdfdc1",
     {{0x1e008, "2de9f04f8db08142984651eab08706922ab147ea0002b2f1ff3f40f3bf80002fcde9020100f1af8000f08b8016984ff0000a4fea88093a4600f1040b202000eb4810059704900698043008900de000bf"
       "079a0af1080a059f0bf1200b0498083a0899ba45014408916bda012a10460792d8bf012008284ff00802a7eb0a0150eab28c082951eab28001293bdb06990024089e01eb8a02169901eb8a03ffe704eb"
       "0a0707fb08f193ed002a02eb810191ed001a1a9921ee021a91ed000a44f003c011e000bf19990134644507fb01f1189f4e4407eb810191ed002aa0ee012a81ed002a0fd0dbe73546594600bfb5ec012a"
       "b1ec013a22ee032a31ee021a0ff00bc0e0e700bfbaf1000fa2d00afb08f1069a09ab199e02eb8101169acde90b180afb06f10992189a02eb81071a990baa91ed000a1799cde900760a915146dff09cf1"
       "86e7dde902318b421add08fb01f0069a199e02eb8002581a169bcde90b2806fb01f20993189b03eb82071a9a09ab92ed000a179acde900760a920baadff07cf10db0bde8f08f"},
      {0x4f9a02, "002851d096f85c00002864d030462a46234606f5956800f0f2f9"},
      {0x4f9e00, "2de9f0412ded048b96b00446d0e9181016461d468a1a70eb030223dab6eb010865eb00074ef20140c5f20b40b8eb000077f10200c4e918652ddb04f5a26032462b460af070fc002800f0a98045f6ca21"
       "40f64b10c9f283311122cde9008792f1c7f99ce004f5a26032462b460af05bfc002800f09480d4e9180342f6ab71c2f604215222029040f6f200cde90065039392f1aef983e0204600f0f6fa"},
      {0x4fa488, "2de9f04f81b02ded028b90b090f8981000f1740890ed0e8a059009b3032406ae00274ff07e590df13c0a4ff0010b45460320424603210323c6e90077b760cdf83c90cde9005bcde9026bcdf810a023f7"
       "97f5"}},
     "4f9a02-4f9a1c 4f9e00-4f9e3a 4f9e96-4f9e9c 4fa488-4fa4da 1e008-1e056 1e072-1e0c8 1e0cc-1e0ee 1e0a6-1e0ca 1e0ee-1e10a 1e0cc-1e0ee 1e0a6-1e0ca 1e0ee-1e108 1e0f4-1e10a 1e0cc-1e0ec 1e10c-1e112 1e058-1e072 1e14a-1e152 1e188-1e18e"},
    {"an SVC and back (Armv8-M)", {{"config", 0x880}, {"idr0", 0x20000ca1}, {"idr2", 0x1088}, {"idr8", 0x10}},
     "000000000000000000000080010004832001001000061796250260832a01001003f707918100f72d040003",
     {{0x10000140, "02ef540904ef562900df06ef58490aef5a6900e0704700bf"}},
     "10000140-1000014a exception 11, on at 1000014a 10000154-10000156 out of it 1000014a-10000154"},
    {"an SVC and back (Armv7-M)", {{"config", 0x880}, {"idr0", 0x28800ca1}, {"idr2", 0x1088}, {"idr8", 0x10}},
     "000000000000000000000080010004832001001000061796250260832a01001003f707918100f72d040003",
     {{0x10000140, "02ef540904ef562900df06ef58490aef5a6900e0704700bf"}},
     "10000140-1000014a exception 11, on at 1000014a 10000154-10000156 out of it 1000014a-10000154"},
    {"an NMI in the middle of an instruction", {{"config", 0x880}, {"idr0", 0x20000ca1}, {"idr2", 0x1088}, {"idr8", 0x10}},
     "00000000000000000000008001000483200100100006059621832a01001003f707832001001000f72d040003",
     {{0x10000140, "02ef540907e00000000000000000000000000000704700bf"}},
     "10000140-10000144 exception 2, on at 10000142 10000154-10000156 out of it 10000140-10000146"},
    {"WLS, taken and not", {{"config", 0x0}, {"idr0", 0x280006e1}, {"idr2", 0x4}, {"idr8", 0x0}},
     "0000000000000000000000800100830010000000f6f70000000000000000000000800100830010000000f7f70000000000000000000000800100830011000000f6f70000000000000000000000800100"
     "830011000000f7f7",
     {{0xffc, "fee700bf44f003c0fee700bffee700bf"},
      {0x10fc, "fee700bf04f003c0fee700bffee700bf"}},
     "1000-1006 1000-1004 1008-100a 1100-1106 1100-1104 1108-110a"},
    {"LE and LETP, taken and not", {{"config", 0x0}, {"idr0", 0x280006e1}, {"idr2", 0x4}, {"idr8", 0x0}},
     "0000000000000000000000800100830010000000f6f70000000000000000000000800100830010000000f7f70000000000000000000000800100830011000000f6f70000000000000000000000800100"
     "830011000000f7f7",
     {{0xffc, "fee700bf0ff005c0fee700bffee7"},
      {0x10fc, "fee700bf1ff005c0fee700bffee7"}},
     "1000-1006 1000-1004 ffc-ffe 1100-1106 1100-1104 10fc-10fe"},
};

static ItRecording etm_of(const EtmCase& c) {
    ItRecording r;
    r.format = "etm4", r.with = c.with, r.bytes = bytes_of(c.trace);
    return r;
}
static ItImage image_of(const std::vector<Code>& code, u16 machine) {
    ItImage i(insn_set(machine));
    for (const Code& c : code) i.add(c.at, bytes_of(c.hex));
    return i;
}

static void etm() {
    for (const EtmCase& c : kEtm) check(c.what, ran(it_decode(etm_of(c), image_of(c.code, 40))), c.want);
}

// ---------------------------------------------------------------- a program run in QEMU

// tests/itrace/recorded.txt: each name's lines, spaces taken out of bytes.
static std::map<std::string, std::string> recorded(const char* path) {
    std::map<std::string, std::string> out;
    std::ifstream f(path);
    std::string line, name;
    while (std::getline(f, line)) {
        if (line.starts_with('#')) continue;
        if (!line.starts_with("  ")) name = line;
        else out[name] += name.ends_with(" ran") ? (out[name].empty() ? "" : " ") + line.substr(2) : line.substr(2);
    }
    return out;
}
// The stretches alone, as recorded.txt has them (where each was left).
static std::string stretches(const ItTrace& t) {
    std::string s;
    u64 from = 0, to = 0;
    for (const ItRun& r : t.runs) {
        if (r.from != to) {
            if (to) s += hex(from) + "-" + hex(to) + " ";
            from = r.from;
        }
        to = r.to;
    }
    return s + hex(from) + "-" + hex(to);
}

static void programs(std::map<std::string, std::string> rec) {
    ItImage arm(insn_set(40)), rv(insn_set(243));
    arm.add(0, bytes_of(rec["arm code 0"]));
    rv.add(0x20400000, bytes_of(rec["rv code 20400000"]));
    ItRecording r;
    r.format = "mtb", r.bytes = bytes_of(rec["arm mtb"]);
    ItTrace t = it_decode(r, arm);
    check("MTB: the program followed", stretches(t), rec["arm ran"]);
    r.format = "etrace", r.bytes = bytes_of(rec["rv etrace"]);
    t = it_decode(r, rv);
    check("E-Trace: the program followed", stretches(t), rec["rv ran"]);
    r.with = {{"index", 1}, {"flags-first", 1}, {"privilege-bits", 1}}, r.bytes = bytes_of(rec["rv espressif"]);
    t = it_decode(r, rv);
    check("E-Trace as Espressif lays it out: the program followed", stretches(t), rec["rv ran"]);
    // Laid out one way, with another tried first: the one the program agrees with is kept.
    r.with["flags-first"] = 0, r.either = {{{"privilege-bits", 2}}, {{"flags-first", 1}}};
    check("E-Trace, the layout found", stretches(it_decode(r, rv)), rec["rv ran"]);

    // What the marks say, and how each stretch was left.
    r.either.clear(), r.with["flags-first"] = 1;
    std::string said;
    for (const ItMark& m : t.marks) said += it_mark_words(m, r) + " (" + hex(m.pc) + "); ";
    check("E-Trace: the call into the handler", said, "call from machine mode (2040010e); ");
    std::string ends;
    for (const ItRun& x : t.runs) ends += "-tcro"[x.end];
    check("E-Trace: calls and returns", ends, "ccrtcttrtcccccctrctrrctrrcctrctrrrccctrctrrctrrrcccctrctrrctrrcctrctrrrrtctr-or-");

    // Where each packet starts, the last's end after them.
    const std::string all = r.bytes;
    std::vector<size_t> at;
    for (size_t p = 0; p < all.size(); p += all[p] ? static_cast<size_t>(all[p]) : 1)
        if (all[p]) at.push_back(p);
    auto of = [&](std::string bytes, bool wrapped = false) {
        r.bytes = std::move(bytes), r.wrapped = wrapped;
        const std::string all_ran = ran(it_decode(r, rv));
        const size_t cut = all_ran.find("204000fc-2040010a 204000f4-204000fc 20400020");
        return cut == std::string::npos ? all_ran : "... " + all_ran.substr(cut);
    };
    // It went round: it starts in the middle of a packet, and with no address in full until the call into the handler.
    const std::string rest = "exception 11, on at 0 204000a4-204000d0 out of it 2040010e-20400128 2040012e-20400138";
    const std::string first = "... 204000fc-2040010a 204000f4-204000fc 20400020-20400026 20400028-2040002e 20400030-20400032 204000fc-204000fe ";
    check("E-Trace: wrapped", of(all.substr(100), true), "[lost 0 to 140: the buffer filled up: what ran before is written over] " + rest);
    check("E-Trace: wrapped, nowhere to pick it up", of(all.substr(at[1], 60), true), "none of the buffer's 60 bytes is a point to pick the trace up at (a run of zeros between packets)");
    check("E-Trace: a packet gone", of(all.substr(0, at[6]) + all.substr(at[7])), first + "[lost 50 to 234: 1 packet is missing before packet 7] " + rest);
    std::string bad = all;
    bad[at[6]] = '\x7f';
    check("E-Trace: a damaged header", of(bad), first + "[lost 50 to 240: a packet's header is damaged] " + rest);
    check("E-Trace: cut short", of(all.substr(0, at[6] + 3)), first + "[lost 50 to 53: the last packet is cut short]");
    bad = all, bad[at[1] + 3] = '\x46';  // (the start, damaged so that it reads as a difference)
    check("E-Trace: no start", of(bad), "[lost 19 to 240: no packet has said an address in full yet] " + rest);
    // The program is not the one that ran: an instruction of it is another.
    ItImage other(insn_set(243));
    std::string code = bytes_of(rec["rv code 20400000"]);
    code.replace(0x106, 4, std::string("\x13\0\0\0", 4));  // (the loop's branch: a nop)
    other.add(0x20400000, code);
    r.bytes = all;
    const std::string astray =
        "2040012c-2040012e 204000d0-204000fc 20400018-20400020 204000fc-2040010e [lost 38 to 38: 1 branch more is told of than the program has on its way to 0x20400020] "
        "204000fc-2040010e [lost 50 to 50: 1 branch more is told of than the program has on its way to 0x20400032] 20400046-2040004e 20400032-20400040 20400052-2040005a";
    check("E-Trace: another program", ran(it_decode(r, other)).substr(0, astray.size()), astray);
    // A mode blit does not read, named.
    bad = all, bad.insert(at[0] + 4, std::string(1, '\x10')), bad[at[0]] = '\x05';
    check("E-Trace: a mode not read", of(bad), "[lost 14 to 14: the unit was recorded with a branch predictor, an optional mode blit does not read]");
}

static void buffers(std::map<std::string, std::string> rec) {
    // MTB: a buffer that went round, one cut short, one with a word gone, and
    // on to where the debugger stopped the program.
    ItImage arm(insn_set(40));
    arm.add(0, bytes_of(rec["arm code 0"]));
    ItRecording r;
    r.format = "mtb";
    const std::string all = bytes_of(rec["arm mtb"]);
    const size_t end = all.size();
    r.bytes = all.substr(end - 48), r.wrapped = true;
    check("MTB: wrapped", ran(it_decode(r, arm)), "[0: the buffer filled up: what ran before is written over] a6-a8 ce-dc exception 0, on at dc ac-b6 out of it dc-e4 f6-fe");
    r.bytes = all.substr(end - 48, 32), r.with["stop"] = 0xe0;
    check("MTB: on to the stop", ran(it_decode(r, arm)), "[0: the buffer filled up: what ran before is written over] a6-a8 ce-dc exception 0, on at dc ac-b6 out of it dc-e0");
    r.with.clear(), r.wrapped = false;
    r.bytes = all.substr(0, 43);
    check("MTB: cut short", ran(it_decode(r, arm)), "f2-f6 bc-ce 40-46 ce-da c6-ce [lost 40 to 43: the last packet is cut short]");
    r.bytes = all.substr(0, 16) + all.substr(20, 28);
    const std::string word = "f2-f6 bc-ce 40-44 [lost 16 to 24: the program goes elsewhere at 0x00000044, before its source 0x000000ce] [lost 24 to 32: its source 0x000000c6 is not on from 0x000000d8, where the one before it went]";
    check("MTB: a word gone", ran(it_decode(r, arm)).substr(0, word.size()), word);
    r.bytes.clear();
    check("an empty buffer", ran(it_decode(r, arm)), "the buffer is empty: the unit recorded nothing");
    r.format = "etb11";
    check("a format there is none of", ran(it_decode(r, arm)), "blit does not read traces of the format \"etb11\"");

    // ETM: no synchronisation at the start, damage in the middle, CoreSight's frames.
    const EtmCase& c = kEtm[1];
    const ItImage image = image_of(c.code, 40);
    ItRecording e = etm_of(c);
    const std::string one = e.bytes;
    e.bytes = one.substr(20) + one, e.wrapped = true;
    check("ETM: wrapped", ran(it_decode(e, image)), std::string("[lost 0 to 23: the buffer filled up: what ran before is written over] ") + c.want);
    e.bytes = one.substr(0, 14) + "\x50" + one.substr(15) + one, e.wrapped = false;
    check("ETM: damaged", ran(it_decode(e, image)), std::string("[lost 14 to 43: a packet of instructions run on a condition, which blit does not read (0x50)] ") + c.want);
    e.bytes = one.substr(12);
    check("ETM: nowhere to pick it up", ran(it_decode(e, image)), "none of the buffer's 31 bytes is a point to pick the trace up at (an alignment synchronisation)");
    // The formatter: 15 bytes of a frame, their lowest bits in the 16th; a source's number is said in an even one.
    std::string framed;
    std::string stream = one + std::string(16, '\0');
    size_t p = 0;
    for (bool other = false; p < one.size(); other = !other) {
        std::string frame(1, static_cast<char>((other ? 0x10 : 6) << 1 | 1));
        u8 low = 0;
        for (u32 i = 1; i < 15; ++i) {
            const u8 b = static_cast<u8>(other ? 0xAA + i : stream[p++]);
            if (i % 2) frame += static_cast<char>(b);
            else frame += static_cast<char>(b & 0xFE), low |= static_cast<u8>((b & 1) << (i / 2));
        }
        framed += frame + static_cast<char>(low);
    }
    e.with["framed"] = 1, e.with["id"] = 6;
    e.bytes = std::string("\xFF\xFF\xFF\x7F", 4) + framed;
    check("ETM: out of CoreSight's frames", ran(it_decode(e, image)), c.want);
    e.with["id"] = 9;
    check("ETM: another source's frames", ran(it_decode(e, image)), "the buffer has nothing of this unit's in it");

    // The file, there and back.
    r = {.format = "etrace", .chip = "RISC-V trace encoder", .program = "/p/a b.elf", .code = 0x1234567890abcdef, .wrapped = true, .with = {{"index", 1}, {"stop", 0x2040012c}}, .either = {{{"delta-lsb", 0}}, {}}, .bytes = std::string("\n\0x\n\n", 5)};
    const std::string file = it_write(r);
    ItRecording back;
    std::string why;
    check("a recording's file is known", looks_like_itrace(file) && !looks_like_itrace("blit") ? "yes" : "no", "yes");
    check("a recording, written and read", it_read(file, &back, &why) ? it_write(back) + std::to_string(back.bytes.size()) + " " + hex(back.code) : why, file + "5 1234567890abcdef");
    check("a recording cut short", it_read(file.substr(0, file.size() - 2), &back, &why) ? "read" : why, "the recording is cut short: 3 of its 5 bytes are there");
    check("a recording's line that is none", it_read("blit instruction trace 1\nwith index one\n\n", &back, &why) ? "read" : why, "the recording's line \"with index one\" can't be read");
}

// ---------------------------------------------------------------- instructions

static void instructions() {
    struct Case {
        u16 machine;
        u64 pc;
        const char* code;
        const char* want;
    };
    // (as GNU objdump and the architectures' manuals have them)
    static const Case kCases[] = {
        {40, 0x100, "fed0", "2 branch to 100"},            // beq .
        {40, 0x100, "00de", "2 plain"},                      // udf
        {40, 0x100, "05df", "2 trap"},                       // svc 5
        {40, 0x100, "fee7", "2 jump to 100"},              // b .
        {40, 0x100, "7047", "2 indirect return"},            // bx lr
        {40, 0x100, "9847", "2 indirect call"},              // blx r3
        {40, 0x100, "10bd", "2 indirect return"},            // pop {r4, pc}
        {40, 0x100, "28b1", "2 branch to 10e"},            // cbz r0
        {40, 0x100, "fff7feff", "4 jump call to 100"},     // bl .
        {40, 0x100, "dff8b4f1", "4 indirect"},               // ldr.w pc, [pc, #436]
        {40, 0x100, "bde8f08f", "4 indirect return"},        // pop.w {r4-r11, pc}
        {40, 0x100, "dfe803f0", "4 indirect"},               // tbb [pc, r3]
        {40, 0x100, "bff36f8f", "4 barrier"},                // isb
        {40, 0x100, "bff34f8f", "4 plain"},                  // dsb
        {40, 0x100, "dff8", "not all there"},                //
        {243, 0x100, "6f000000", "4 jump to 100"},         // j .
        {243, 0x100, "ef000001", "4 jump call to 110"},    // jal 110
        {243, 0x100, "67800000", "4 indirect return"},       // ret
        {243, 0x100, "e7800700", "4 indirect call"},         // jalr a5
        {243, 0x100, "630ab500", "4 branch to 114"},       // beq a0, a1, 114
        {243, 0x100, "73000000", "4 trap"},                  // ecall
        {243, 0x100, "73002030", "4 leave"},                 // mret
        {243, 0x100, "73005010", "4 plain"},                 // wfi
        {243, 0x100, "01a0", "2 jump to 100"},             // c.j .
        {243, 0x100, "0120", "2 jump call to 100"},        // c.jal . (RV32)
        {243, 0x100, "01c1", "2 branch to 100"},           // c.beqz a0, .
        {243, 0x100, "8280", "2 indirect return"},           // c.jr ra
        {243, 0x100, "8297", "2 indirect call"},             // c.jalr a5
        {243, 0x100, "0290", "2 trap"},                      // c.ebreak
        {243, 0x100, "8545", "2 plain"},                     // c.li a1, 1
    };
    for (const Case& c : kCases) {
        ItImage image(insn_set(c.machine));
        image.add(c.pc, bytes_of(c.code));
        const auto i = image.at(c.pc);
        static constexpr const char* kKinds[] = {"plain", "branch", "jump", "indirect", "trap", "leave", "barrier"};
        std::string got = "not all there";
        if (i) got = std::to_string(i->size) + " " + kKinds[i->kind] + (i->call ? " call" : "") + (i->ret ? " return" : "") + (i->kind == Insn::kBranch || i->kind == Insn::kJump ? " to " + hex(i->target) : "");
        check(std::string(c.machine == 40 ? "Thumb " : "RISC-V ") + c.code, got, c.want);
    }
    check("an instruction set not followed", insn_set(62) ? "some" : "none", "none");
}

// ---------------------------------------------------------------- the units

// Steps run on registers that are `memory`: what was written, and the
// names at the end.
static std::string stepped(std::vector<std::string> steps, std::map<std::string, u64> names, std::map<u64, u32>* memory, std::map<std::string, u64>* out = nullptr) {
    ItSequence s(std::move(steps), std::move(names));
    std::string log;
    for (;;) {
        const ItSequence::Act a = s.ask();
        if (a.kind == ItSequence::Act::kDone) break;
        if (a.kind == ItSequence::Act::kFailed) return log + a.why;
        if (a.kind == ItSequence::Act::kRead) s.told((*memory)[a.addr]);
        else log += hex(a.addr) + "=" + hex(a.value) + " ", (*memory)[a.addr] = a.value;
    }
    if (out) *out = s.names();
    return log;
}

static void units() {
    auto sum = [](const char* text) {
        std::optional<u64> need;
        std::string why;
        const auto v = it_sum(text, {{"base", 0x2000}, {"size", 1024}}, {{0x10, 7}}, &need, &why);
        return v ? hex(*v) : need ? "needs " + hex(*need) : why;
    };
    check("a sum", sum("base + size * 2 - 8 | 1"), "27f9");
    check("a sum: C's precedence", sum("[0x10] & 3 + 1") + " " + sum("([0x10] & 3) + 1") + " " + sum("1 << 4 == 16") + " " + sum("~0 & 0xff"), "4 4 1 ff");
    check("a sum: a register not read yet", sum("[base + 4] >> 1"), "needs 2004");
    check("sums that are none", sum("limit") + "; " + sum("(1") + "; " + sum("1 2") + "; " + sum("0x1g") + "; " + sum("4 +"), "nothing says what limit is; a ) is missing; \"2\" is left over; \"0x1g\" is no number; a value is missing");

    std::map<u64, u32> memory{{0x14, 0xF0}, {0x18, 1}};
    std::map<std::string, u64> names;
    check("steps", stepped({"[UNIT] = 3", "[UNIT + 4] |= 1", "[UNIT + 4] &= ~0x30", "wait [UNIT + 8] == 1", "at = [UNIT + 4] >> 4", "with idr0 = [UNIT]"}, {{"UNIT", 0x10}}, &memory, &names), "10=3 14=f1 14=c1 ");
    check("steps: what they name", hex(names["at"]) + " " + hex(names["with idr0"]), "c 3");
    check("a wait in vain", stepped({"[0x10] = 1", "wait [0x18] & 2"}, {}, &memory), "10=1 \"wait [0x18] & 2\": waited for it in vain");
    check("steps that are none", stepped({"go"}, {}, &memory) + "; " + stepped({"[X] = 1"}, {}, &memory), "\"go\": it is no step; \"[X] = 1\": nothing says what X is");

    // The built-in ones: each chip's found by its name however it is spelt, or by its SVD.
    auto unit = [&](const char* chip, const std::map<std::string, u64>& peripherals = {}) {
        std::map<std::string, u64> n;
        const ItUnit* u = it_unit_of(it_built_in(), {chip}, peripherals, &n);
        std::string s = u ? u->name : "none";
        for (const auto& [k, v] : n) s += " " + k + "=" + hex(v);
        return s;
    };
    check("built-in units", std::to_string(it_built_in().size()), "6");
    check("a SAM D21's", unit("atsamd21g18a"), "Micro Trace Buffer MTB=41006000");
    check("an ESP32-C6's", unit("esp32c6"), "RISC-V trace encoder CLOCK=600960fc TRACE=600c0000");
    check("an ESP32-P4's", unit("ESP32-P4"), "RISC-V trace encoder CLOCK=3ff04044 TRACE=3ff04000");
    check("an STM32H7's", unit("STM32H743ZITx").substr(0, 18), "ETM and trace FIFO");
    check("a chip with none known", unit("RP2040"), "none");
    check("one its SVD has", unit("ATSAMC21J18A", {{"MTB", 0x41008000}, {"PORT", 0x41000000}}), "Micro Trace Buffer MTB=41008000");

    // The MTB's, set up, stopped and read back: the buffer a KL25Z's.
    std::map<std::string, u64> n;
    const ItUnit* mtb = it_unit_of(it_built_in(), {"MKL25Z128VLK4"}, {}, &n);
    n["base"] = 0x20000400, n["size"] = 1024, n["limit"] = 0x20000800, n["order"] = 10;
    memory = {{0xF000000C, 0x1FFFF000}};
    check("the MTB started", stepped(mtb->start, n, &memory), "f0000004=0 f0000008=0 f0000000=1400 f0000004=80000006 ");
    memory[0xF0000000] = 0x1414;  // (10 packets on, and it has gone round)
    check("the MTB stopped", stepped(mtb->stop, n, &memory, &names), "f0000004=6 ");
    std::string ram;
    for (u32 i = 0; i < 1024; ++i) ram += static_cast<char>(i / 8);
    const ItRecording rec = it_recorded(*mtb, names, ram);
    check("the MTB's buffer, the oldest first", hex(names["pointer"]) + (rec.wrapped ? " wrapped " : " ") + std::to_string(rec.bytes.size()) + " " + std::to_string(rec.bytes[0]) + " " + std::to_string(rec.bytes[1023]), "20000410 wrapped 1024 2 1");

    // Every built-in unit's steps run through, on registers that say yes to every wait.
    for (const ItUnit& u : it_built_in()) {
        std::map<std::string, u64> all{{"ENCODER", 0x1000}, {"SINK", 0x2000}, {"base", 0x20000000}, {"size", 4096}, {"limit", 0x20001000}, {"order", 12}};
        if (!u.chips.empty()) all.insert(u.chips[0].second.begin(), u.chips[0].second.end());
        all.insert(u.let.begin(), u.let.end());
        for (const auto* steps : {&u.start, &u.stop}) {
            ItSequence s(*steps, all);
            ItSequence::Act a = s.ask();
            for (; a.kind == ItSequence::Act::kRead || a.kind == ItSequence::Act::kWrite; a = s.ask())
                if (a.kind == ItSequence::Act::kRead) s.told(0xFFFFFFFF);
            check("the steps of " + u.name, a.why, "");
        }
    }

    // One with memory of its own gives ones when it has no more.
    ItUnit fifo;
    fifo.fifo = "0x10";
    check("a unit's own buffer", std::to_string(it_recorded(fifo, {{"wrapped", 1}}, std::string("ab\xFF\xFF\xFF\xFF" "cdef\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF", 18)).bytes.size()), "10");

    // A project's own file.
    std::string why;
    std::vector<ItUnit> own = it_units(R"({"traces": [
        {"name": "Our core", "like": "RISC-V trace control interface", "chips": {"soft*": {"ENCODER": "0x10000000", "SINK": "0x10001000"}}, "buffer": {"base": "0x80001000", "size": 2048}},
        {"name": "Theirs", "like": "Nothing"}, {"name": "Bad", "format": "mtb", "start": ["a = 1"], "stop": ["a = 1"], "let": {"A": "x"}}, {"name": "No steps", "format": "mtb"}, {"format": "vax"}]})", it_built_in(), &why);
    check("a project's units", std::to_string(own.size()) + " " + (own.empty() ? "" : own[0].name + " " + own[0].format + " " + std::to_string(own[0].start.size())), "1 Our core etrace 14");
    check("what is wrong with the others", why, "\"Theirs\" is like \"Nothing\", which there is none of; \"Bad\" has a number that is none; \"No steps\" does not say how it is started and stopped; a unit with no name has the format \"vax\", which blit does not read");
    why.clear();
    it_units("{", {}, &why);
    check("a file that is no JSON", why, "it is no JSON (line 1, column 2)");
    why.clear();
    it_units("{}", {}, &why);
    check("a file with no units", why, "");
}

// ---------------------------------------------------------------- as text

static void list() {
    ItTrace t;
    t.mark(ItMark::kLost, 0, 12, "the buffer filled up: what ran before is written over");
    ItSteps s;
    s.names = {"", "main", "wait", "/p/a.c"};
    auto line = [&](u32 function, u32 depth, u32 n, bool enters = false) {
        s.steps.push_back({.pc = 0x100 + n * 4, .at = s.instructions, .count = 2, .depth = depth, .function = function, .path = n ? 3u : 0u, .line = n, .enters = enters});
        s.instructions += 2;
    };
    s.steps.push_back({.mark = 0});
    line(1, 0, 10);
    for (int i = 0; i < 1000; ++i) line(2, 1, 4, i == 0), line(2, 1, 5);
    line(1, 0, 11);
    line(1, 0, 0);
    ItRecording r;
    r.bytes = std::string(64, ' ');
    const ItList l = it_list(r, t, s, [](u32 path, u32 n) { return path == 3 ? "\tline " + std::to_string(n) + ";" : ""; }, {"Head"});
    check("the lines that ran, a loop's told once", l.text,
          "Head\n"
          "        0  \xE2\x94\x80\xE2\x94\x80 place lost at bytes 0 to 11 of 64: the buffer filled up: what ran before is written over\n"
          "           main  a.c\n"
          "        0     10  line 10;\n"
          "             wait  a.c\n"
          "        2        4  line 4;\n"
          "        4        5  line 5;\n"
          "        6    \xE2\x8B\xAE  the 2 lines above, 999 times more\n"
          "           main  a.c\n"
          "    4,002     11  line 11;\n"
          "    4,004         0x00000100, of no line known: 2 instructions");
    std::string rows;
    for (const i64 k : l.steps) rows += std::to_string(k) + " ";
    check("each row's step", rows + "lost " + (l.lost.size() == 1 ? std::to_string(l.lost[0]) : "?"), "-1 0 1 1 2 2 3 4 2002 2002 2003 lost 1");
}

int main(int argc, char** argv) {
    etm();
    instructions();
    units();
    list();
    if (argc > 1) programs(recorded(argv[1])), buffers(recorded(argv[1]));
    if (!failed) std::puts("itrace: all passed");
    return failed != 0;
}

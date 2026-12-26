// Register maps in one address space (regspace.hpp): one timer in each
// kind of file blit reads (SystemRDL, IP-XACT, CMSIS-SVD, LiteX's csr.json
// and csr.csv), placed as .blit/registers.json says or where each file has
// it, found by address and by name; and a bus's transfers said by the
// registers and fields they touch.
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

#include "regspace.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string slurp(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

static std::string hex(u64 v) {
    char b[24];
    std::snprintf(b, sizeof b, "%llx", static_cast<unsigned long long>(v));
    return b;
}

// "timer: ctrl@0/32 RW [en 0+1 irq_en 1+1] line 16 | ...", a peripheral each line.
static std::string map_of(const std::string& path, const std::string& text) {
    RegFile f;
    std::string why;
    if (!reg_file_is(path, std::string_view(text).substr(0, 4096))) return "not one";
    if (!reg_file_read(path, text, &f, &why)) return "why: " + why;
    std::string out;
    for (size_t i = 0; i < f.svd.peripherals.size(); ++i) {
        const SvdPeripheral& p = f.svd.peripherals[i];
        out += (i ? "; " : "") + p.name + ":";
        for (size_t k = 0; k < p.registers.size(); ++k) {
            const SvdRegister& r = p.registers[k];
            out += " " + r.name + "@" + hex(r.address) + "/" + std::to_string(r.size) + " " + reg_access(r);
            for (const SvdField& x : r.fields) out += " " + x.name + "[" + std::to_string(x.lsb) + "+" + std::to_string(x.width) + " " + reg_access(r, &x) + "]";
            if (f.lines[i][k].name) out += " l" + std::to_string(f.lines[i][k].name);
        }
    }
    return out;
}

static const char* const kIpxact = R"(<?xml version="1.0"?>
<ipxact:component xmlns:ipxact="http://www.accellera.org/XMLSchema/IPXACT/1685-2014">
<ipxact:name>timer</ipxact:name><ipxact:memoryMaps><ipxact:memoryMap><ipxact:name>regs</ipxact:name>
<ipxact:addressBlock><ipxact:name>timer</ipxact:name><ipxact:baseAddress>0x100</ipxact:baseAddress><ipxact:range>16</ipxact:range><ipxact:width>32</ipxact:width>
<ipxact:register><ipxact:name>ctrl</ipxact:name><ipxact:addressOffset>0</ipxact:addressOffset><ipxact:size>32</ipxact:size><ipxact:access>read-write</ipxact:access>
<ipxact:field><ipxact:name>en</ipxact:name><ipxact:bitOffset>0</ipxact:bitOffset><ipxact:bitWidth>1</ipxact:bitWidth></ipxact:field></ipxact:register>
</ipxact:addressBlock></ipxact:memoryMap></ipxact:memoryMaps></ipxact:component>
)";
static const char* const kSvd = R"(<?xml version="1.0"?>
<device><name>soc</name><size>32</size><peripherals><peripheral><name>timer0</name><baseAddress>0xF0000800</baseAddress><registers>
<register><name>en</name><addressOffset>0x4</addressOffset><fields><field><name>en</name><bitOffset>0</bitOffset><bitWidth>1</bitWidth></field></fields></register>
</registers></peripheral></peripherals></device>
)";
static const char* const kCsv =
    "#---\n"
    "csr_base,timer0,0x82000800,,\n"
    "csr_base,timer0_ext,0x82001000,,\r\n"
    "csr_register,timer0_load,0x82000800,4,rw\n"
    "csr_register,timer0_ext_ev,0x82001000,1,ro\n"
    "constant,config_csr_data_width,8,,\n"
    "constant,config_csr_alignment,32,,\n";

static void test_kinds(const std::string& dir) {
    check("SystemRDL", map_of("rtl/timer.rdl", slurp(dir + "/timer.rdl")),
          "timer: ctrl@0/32 RW en[0+1 RW] irq_en[1+1 RW] mode[4+2 RW] l18 load@4/32 RW cycles[0+32 RW] l23 value@8/32 RO cycles[0+32 RO] l28 status@c/32 W1C expired[0+1 W1C] l33");
    check("IP-XACT", map_of("timer.xml", kIpxact), "timer: ctrl@100/32 RW en[0+1 RW] l5");
    check("CMSIS-SVD", map_of("soc.svd", kSvd), "timer0: en@f0000804/32 RW en[0+1 RW]");
    check("LiteX's csr.json", map_of("build/csr.json", slurp(dir + "/csr.json")),
          "leds: out@f0000000/32 RW; timer0: load@f0000800/32 RW en@f0000804/32 RW uptime[63:32]@f0000808/32 RO uptime[31:0]@f000080c/32 RO");
    check("LiteX's csr.csv, 8 bits wide, a bank whose name starts with another's", map_of("csr.csv", kCsv),
          "timer0: load[31:24]@82000800/8 RW load[23:16]@82000804/8 RW load[15:8]@82000808/8 RW load[7:0]@8200080c/8 RW; timer0_ext: ev@82001000/8 RO");
    // (What Vivado 2026.2 writes beside an ILA made from its catalog, cut to its start.)
    const std::string ila = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<spirit:component xmlns:xilinx=\"http://www.xilinx.com\" xmlns:spirit=\"http://www.spiritconsortium.org/XMLSchema/SPIRIT/1685-2009\">\n"
                            "  <spirit:vendor>xilinx.com</spirit:vendor>\n  <spirit:library>customized_ip</spirit:library>\n  <spirit:name>ila_0</spirit:name>\n</spirit:component>\n";
    check("a component with no registers is passed over", std::string(reg_file_is("ip/ila_0/ila_0.xml", ila) ? "a component" : "none") + (reg_file_has("ip/ila_0/ila_0.xml", ila) ? ", registers" : ", no registers"), "a component, no registers");
    check("the others are not", std::string(reg_file_has("timer.xml", kIpxact) ? "y" : "n") + (reg_file_has("soc.svd", kSvd) ? "y" : "n") + (reg_file_has("csr.csv", kCsv) ? "y" : "n") + (reg_file_has("a.json", "{}") ? "y" : "n"), "yyyn");
    check("another .json is none", map_of("package.json", "{\"name\": \"x\"}"), "not one");
    check("a csr.json that breaks off", map_of("csr.json", "{\"csr_bases\": {"), "why: not JSON at line 1, column 16");
}

static std::string at(const RegSpace& s, u64 a) { return reg_full(s.at(a)); }

static void test_config(const std::string& dir) {
    RegConfig c;
    std::string why;
    check("the file read", reg_config_read(R"({"maps": [{"file": "timer.rdl", "name": "timer0", "base": "0x4000_0000"}, {"file": "timer.rdl", "name": "timer1", "base": 1073745920}, "csr.json"],
        "bridge": {"kind": "litex", "port": 1235, "server": "litex_server --jtag"}})", &c, &why) ? "yes" : why, "yes");
    check("the bridge", c.bridge.kind + " " + c.bridge.host + ":" + std::to_string(c.bridge.port) + " " + c.bridge.server, "litex localhost:1235 litex_server --jtag");
    RegConfig again;
    check("written and read again", reg_config_read(reg_config_text(c), &again, &why) ? reg_config_text(again) : why, reg_config_text(c));
    check("no file", reg_config_read(R"({"maps": [{"base": 0}]})", &again, &why) ? "" : why, "a map with no \"file\"");
    check("a base that is no number", reg_config_read(R"({"maps": [{"file": "a.rdl", "base": "here"}]})", &again, &why) ? "" : why, "a.rdl's \"base\" is no number: here");

    const RegSpace s({{"/p/timer.rdl", slurp(dir + "/timer.rdl")}, {"/p/build/csr.json", slurp(dir + "/csr.json")}}, c);
    check("notes", s.notes().empty() ? "" : s.notes()[0], "");
    check("by address", at(s, 0x40000000) + " " + at(s, 0x40001007) + " " + at(s, 0xf0000804) + " " + at(s, 0x40000010), "timer0.ctrl timer1.load timer0_2.en ");
    check("by name", hex(s.named("TIMER1.Status").reg->address), "4000100c");
    const RegSpace::Place p = s.place(*s.named("timer1.load").reg);
    check("its place in its file", p.file + ":" + std::to_string(p.line), "/p/timer.rdl:23");
    std::string lines;
    for (const RegSpace::At& a : s.on_line("/p/timer.rdl", 21, "")) lines += reg_full(a) + " ";
    check("the registers a line of the map describes", lines, "timer0.load timer1.load ");
    lines.clear();
    for (const RegSpace::At& a : s.on_line("/p/build/csr.json", 10, slurp(dir + "/csr.json"))) lines += reg_full(a) + " ";
    check("and a line of a csr.json", lines, "timer0_2.uptime[63:32] timer0_2.uptime[31:0] ");
    check("on a peripheral's own port", hex(s.on_port(*s.peripheral("timer1"), 0x8)) + " " + hex(s.on_port(*s.peripheral("timer1"), 0x40001008)) + " " + hex(s.on_port(*s.peripheral("timer1"), 0x4000000c)),
          "40001008 40001008 4000100c");
    check("a csr.json's line", std::to_string(reg_line(slurp(dir + "/csr.json"), "timer0", "uptime[31:0]")), "10");
    check("an SVD's line", std::to_string(reg_line(kSvd, "timer0", "en")), "3");

    RegConfig none;
    none.maps = {{"gone.rdl", "", 0}};
    const RegSpace gone({}, none);
    check("a map that is not there", gone.notes().empty() ? "" : gone.notes()[0], "gone.rdl: no such file");
    // With no config: every map, one SoC described twice taken from the file that says more.
    const RegSpace all({{"/p/csr.json", R"({"csr_bases": {"timer0": 4026533888}, "csr_registers": {"timer0_en": {"addr": 4026533892, "size": 1, "type": "rw"}}})"}, {"/p/soc.svd", kSvd}}, {});
    std::string of_svd;
    for (const RegSpace::At& a : all.on_line("/p/soc.svd", 3, kSvd)) of_svd += reg_full(a) + " ";
    check("and a line of an SVD", of_svd, "timer0.en ");
    check("described twice", std::to_string(all.svd()->peripherals.size()) + " " + std::to_string(all.at(0xf0000804).reg->fields.size()), "1 1");
    const RegSpace both({{"/p/timer.rdl", slurp(dir + "/timer.rdl")}, {"/p/other.rdl", "addrmap uart { reg { field {} en[1]; } ctrl; };"}}, {});
    check("two maps in one place", both.notes().empty() ? "" : both.notes()[0], "timer and uart are both at 0x0: .blit/registers.json can say where each is (\"base\")");
}

static BusAccess access(bool write, u64 address, std::initializer_list<int> bytes) {
    BusAccess a{write, address, {}};
    for (const int b : bytes) a.bytes.push_back(static_cast<i32>(b));
    return a;
}

static void test_words(const std::string& dir) {
    RegConfig c;
    c.maps = {{"timer.rdl", "timer0", 0x40000000}, {"timer.rdl", "timer1", 0x40001000}};
    const RegSpace s({{"/p/timer.rdl", slurp(dir + "/timer.rdl")}}, c);
    constexpr int kIdle = BusAccess::kIdle, kX = BusAccess::kUnknown;
    std::map<const SvdRegister*, u64> seen;
    check("a write", bus_words(s, nullptr, access(true, 0x40000000, {0x13, 0, 0, 0}), &seen), "timer0.ctrl = 0x00000013  mode=1  irq_en=1  en=1");
    check("the next says what changed", bus_words(s, nullptr, access(true, 0x40000000, {0x12, 0, 0, 0}), &seen), "timer0.ctrl = 0x00000012  en=0");
    check("a byte of it", bus_words(s, nullptr, access(true, 0x40000000, {3, kIdle, kIdle, kIdle}), &seen), "timer0.ctrl = 0x------03  mode=0  en=1");
    check("a read", bus_words(s, nullptr, access(false, 0x4000100c, {1, 0, 0, 0}), nullptr), "timer1.status = 0x00000001  expired=1");
    check("x on the bus", bus_words(s, nullptr, access(false, 0x40000008, {kX, 0, 0, 0}), nullptr), "timer0.value = x");
    check("a write to one that is read only", bus_words(s, nullptr, access(true, 0x40000008, {1, 0, 0, 0}), nullptr), "timer0.value = 0x00000001  (read only)");
    check("two on a bus of 64 bits", bus_words(s, nullptr, access(true, 0x40000000, {1, 0, 0, 0, 9, 0, 0, 0}), nullptr), "timer0.ctrl = 0x00000001  en=1 | timer0.load = 0x00000009");
    check("the upper lanes only", bus_words(s, nullptr, access(true, 0x40000000, {kIdle, kIdle, kIdle, kIdle, 9, 0, 0, 0}), nullptr), "timer0.load = 0x00000009");
    check("a peripheral's own port", bus_words(s, s.peripheral("timer1"), access(true, 0x4, {9, 0, 0, 0}), nullptr), "timer1.load = 0x00000009");
    check("nothing there", bus_words(s, nullptr, access(true, 0x50000000, {9, 0, 0, 0}), nullptr), "");
    check("a box's register", bus_words_register("W timer0.ctrl = 0x00000013  en=1") + " " + bus_words_register("timer1.load = 0x9") + " " + bus_words_register("R 0x10 0x20 SLVERR"), "timer0.ctrl timer1.load ");
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "tests/busregs";
    test_kinds(dir);
    test_config(dir);
    test_words(dir);
    // What a write does, and a read, in SystemRDL's words, IP-XACT's and an SVD's: one word each.
    const auto words = [](const char* path, const std::string& text, const char* of) {
        const RegSpace m({{path, text}}, {});
        std::string out;
        for (const SvdPeripheral& p : m.svd()->peripherals)
            for (const SvdRegister& r : p.registers) {
                out += (out.empty() ? "" : " ") + reg_access(r);
                if (r.fields.size() > 1)
                    for (const SvdField& f : r.fields) out += " " + reg_access(r, &f);
            }
        return out.empty() ? std::string("none of ") + of : out;
    };
    check("SystemRDL's", words("/p/a.rdl",
                               "addrmap a { reg { field { onwrite = woclr; } a[0:0]; field { onwrite = woset; } b[1:1]; field { onwrite = wot; } c[2:2]; field { onwrite = wzc; } d[3:3];\n"
                               "field { sw = w; onwrite = woclr; } e[4:4]; field { sw = r; } f[5:5]; } r @ 0; reg { field { sw = r; onread = rclr; } a[0:0]; } s @ 4; reg { field { sw = rw; onread = rclr; } a[0:0]; } t @ 8;\n"
                               "reg { field { rclr; sw = r; } a[0:0]; } u @ 12; };\n",
                               "a.rdl"),
          "RW W1C W1S W1T W0C WO1C RO RC WRC RC");
    const auto field = [](int bit, const char* more) { return "<field><name>f" + std::to_string(bit) + "</name><bitOffset>" + std::to_string(bit) + "</bitOffset><bitWidth>1</bitWidth>" + more + "</field>"; };
    check("an SVD's", words("/p/a.svd",
                            "<device><name>d</name><peripherals><peripheral><name>P</name><baseAddress>0x0</baseAddress><registers><register><name>R</name><addressOffset>0</addressOffset><size>32</size><access>read-write</access><fields>" +
                                field(0, "<access>read-write</access><modifiedWriteValues>oneToToggle</modifiedWriteValues>") + field(1, "<access>read-only</access>") + field(2, "<access>write-only</access><modifiedWriteValues>oneToSet</modifiedWriteValues>") +
                                "</fields></register></registers></peripheral></peripherals></device>",
                            "a.svd"),
          "RW WO1S RO W1T");
    if (!failed) std::printf("register maps: ok\n");
    return failed ? 1 : 0;
}

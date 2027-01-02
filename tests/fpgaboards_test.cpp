// The FPGA boards' table (fpgaboards.hpp): it reads whole; each board's own
// constraint file is found to be its, and read back has each port of the
// project on the pin the table has; its load is a flash a tool makes; and
// what a project for one of each family is made of.
//
//   blit_fpgaboards_test                  the checks
//   blit_fpgaboards_test write FOLDER     a project for each board with all it
//                                         has, in each language (fpgaboards_runs.py)
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>

#include <unistd.h>

#include "build.hpp"
#include "flash.hpp"
#include "fpgaboards.hpp"
#include "json.hpp"
#include "pins.hpp"
#include "probes.hpp"
#include "project.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void has(const std::string& what, const std::string& text, const std::string& part) {
    if (text.find(part) != std::string::npos) return;
    std::printf("FAIL: %s\n    no %s\n    in %s\n", what.c_str(), part.c_str(), text.c_str());
    ++failed;
}

// A project for a board with everything it has, made by New project's kind.
static ProjectPlan project(const FpgaBoard& b, const std::string& language, bool open = false) {
    for (const ProjectKind& k : project_kinds()) {
        if (k.name != "FPGA") continue;
        ProjectValues v = {{"board", b.name}, {"hdl", language}, {"name", "all"}, {"flow", open ? "yosys, nextpnr" : "Vivado"}, {"git", "true"}, {"p_sw", "true"}, {"p_led", "true"},
                           {"p_btn", "true"}, {"p_seg", "true"}, {"p_uart", "true"}, {"p_vga", "true"}, {"p_pmod", "true"}};
        for (const auto& [key, d] : project_defaults(k.fields)) v.try_emplace(key, d);
        return k.plan(v);
    }
    return {};
}
static std::string file_of(const ProjectPlan& p, const std::string& path) {
    for (const ProjectFile& f : p.files)
        if (f.path == path) return f.text;
    return "no " + path;
}
static const FpgaBoard& named(const char* name) {
    const FpgaBoard* b = fpga_board_named(name);
    if (b) return *b;
    std::printf("FAIL: no board called %s\n", name);
    std::exit(1);
}

// A run.json's configurations, read as a project's are (from a folder of the test's own).
static std::vector<BuildTask> configs_of(const std::string& text, std::string* problem) {
    static const std::filesystem::path root = [] {
        const char* t = std::getenv("TMPDIR");
        std::string d = std::string(t && *t ? t : "/tmp") + "/fpgaboards.XXXXXX";
        if (!mkdtemp(d.data())) std::exit(1);
        return std::filesystem::path(d);
    }();
    std::filesystem::create_directories(root / ".blit");
    std::ofstream(root / ".blit/run.json") << text;
    return read_run_configs(root.string(), problem);
}

static int write_all(const std::string& folder) {
    for (const FpgaBoard& b : fpga_boards()) {
        if (!b.mhz) continue;
        for (const char* language : {"SystemVerilog", "Verilog"})
            for (const bool open : {false, true}) {
                if (open && !fpga_open_too(b)) continue;
                std::string dir = b.name + (language[0] == 'S' ? "-sv" : "-v") + (open ? "-open" : "");
                for (char& c : dir)
                    if (c == ' ') c = '_';
                for (const ProjectFile& f : project(b, language, open).files) {
                    const std::filesystem::path path = std::filesystem::path(folder) / dir / f.path;
                    std::filesystem::create_directories(path.parent_path());
                    std::ofstream(path) << f.text;
                }
            }
    }
    return 0;
}

// Each pin of a board's that its project uses, by the port's name.
static std::map<std::string, std::string> ports_of(const FpgaBoard& b) {
    std::map<std::string, std::string> out;
    const auto one = [&](const FpgaPin& p, const std::string& port) {
        if (!p.ball.empty()) out[port] = p.ball;
    };
    const auto bus = [&](const FpgaBus& pins, const std::string& port) {
        for (size_t i = 0; i < pins.size(); ++i) one(pins[i], pins.size() > 1 ? port + "[" + std::to_string(i) + "]" : port);
    };
    one(b.clk, "clk"), bus(b.sw, "sw"), bus(b.led, "led"), bus(b.btn, "btn"), bus(b.pmod, "pmod");
    if (!b.seg.empty()) bus(b.seg, "seg"), one(b.dp, "dp"), bus(b.an, "an");
    for (size_t d = 0; d < b.hex.size(); ++d)
        for (size_t i = 0; i < 7; ++i) one(b.hex[d][i], "hex[" + std::to_string(d * 7 + i) + "]");
    one(b.uart_rx, "uart_rx"), one(b.uart_tx, "uart_tx");
    if (b.mhz % 25 == 0) bus(b.vga_r, "vga_r"), bus(b.vga_g, "vga_g"), bus(b.vga_b, "vga_b"), one(b.vga_hs, "vga_hs"), one(b.vga_vs, "vga_vs");
    return out;
}
static std::string said(const std::map<std::string, std::string>& pins) {
    std::string s;
    for (const auto& [port, pin] : pins) s += port + "=" + pin + " ";
    return s;
}

static void test_table() {
    std::string why;
    const std::vector<FpgaBoard> all = fpga_boards_read(kFpgaBoardData, &why);
    check("the table reads whole", why, "");
    check("as many as the boards there are, but for the test's own", std::to_string(all.size()), std::to_string(fpga_boards().size() - 1));
    std::set<std::string> names;
    for (const FpgaBoard& b : fpga_boards()) {
        check(b.name + ": its name is its own", names.insert(b.name).second ? "" : "twice", "");
        check(b.name + ": a part, a file and where its pins are from", b.part.empty() || b.file.empty() || (b.mhz && b.from.empty()) ? "one is missing" : "", "");
        // Its load, as a run configuration's flash object: a command, for the bitstream its flow makes.
        BuildTask c;
        std::string text = "{\"configurations\": [{\"name\": \"x\", \"program\": \"p\", \"board\": {\"chip\": " + json::quoted(b.part) + ", \"flash\": " + b.load + "}}]}", problem;
        const std::vector<BuildTask> configs = configs_of(text, &problem);
        check(b.name + ": its load is a board's flash", configs.size() == 1 && configs[0].board.set && flash_tool(configs[0].board.flash) ? "" : problem + " (" + b.load + ")", "");
        if (configs.empty()) continue;
        const FpgaFlow flow = fpga_flow(b, {true, true, true, true, true, true, true}, false, ".sv");
        FlashImage image;
        image.parts.push_back({{}, flow.bitstream});
        const FlashPlan plan = flash_plan(configs[0].board, configs[0].board.flash, "openFPGALoader", image, FlashMode::kFlash);
        check(b.name + ": loaded with", plan.why, "");
        check(b.name + ": an FPGA's, not a microcontroller's", board_mcu(configs[0].board) ? "a microcontroller's" : "", "");
        if (!b.mhz) continue;
        // A pin is one thing on the board, or the table has a mistake.
        std::map<std::string, std::string> at;
        for (const auto& [port, pin] : ports_of(b)) {
            const auto [was, fresh] = at.emplace(pin, port);
            check(b.name + ": " + pin + " is one thing", fresh ? "" : was->second + " and " + port, "");
        }
        // Its constraints: known to be this board's, and read back the same.
        const std::string constraints = file_of(project(b, "SystemVerilog"), flow.constraints);
        const std::string stem = std::filesystem::path(flow.constraints).stem().string();
        const FpgaBoard* known = fpga_board_in(stem, constraints);
        check(b.name + ": its constraints say whose they are", known ? known->name : "none", b.name);
        std::map<std::string, std::string> read;
        for (const PinSetting& s : pins_read(flow.constraints, constraints))
            if (s.prop == "pin") read[s.name] = s.value;
        check(b.name + ": its constraints, read back", said(read), said(ports_of(b)));
        for (const auto& [port, pin] : read) check(b.name + ": " + pin + " has a name", fpga_pin_names(b).contains(pin) ? "" : "none", "");
        has(b.name + ": its README loads it", file_of(project(b, "SystemVerilog"), "README.md"), fpga_load_command(b, flow.bitstream));
    }
}

static void test_named() {
    const auto board = [](const char* stem, const char* text = "") {
        const FpgaBoard* b = fpga_board_in(stem, text);
        return b ? b->name : std::string("none");
    };
    check("LiteX's and the makers' files", board("icebreaker") + ", " + board("ulx3s_v20") + ", " + board("orangecrab_r0.2") + ", " + board("tangnano9k") + ", " + board("Tang_Nano_20K") + ", " + board("de10nano"),
          "iCEBreaker, ULX3S-85F, OrangeCrab r0.2 25F, Tang Nano 9K, Tang Nano 20K, DE10-Nano");
    check("a longer name is another board's", board("tangnano") + ", " + board("icebreaker_bitsy") + ", " + board("Nexys-Video-Master") + ", " + board("Arty-S7-50-Master"), "Tang Nano, iCEBreaker Bitsy, Nexys Video, Arty S7-50");
    check("a size said in its comments", board("arty_a7", "## The Arty A7-100T (xc7a100tcsg324-1): the pins\n") + ", " + board("pins", "// The Tang Nano 20K\n") + ", " + board("top", "set x\n# iCEBreaker\n"),
          "Arty A7-100T, Tang Nano 20K, none");
    const auto of = [](const std::string& run, const char* part, const std::vector<std::pair<std::string, std::string>>& files) {
        const FpgaBoard* b = fpga_board_of(run, part, files);
        return b ? b->name : std::string("none");
    };
    check("a project's: by its run configuration, its file's name, its comments; a part alone says none",
          of("{\"chip\": \"xc7a35tcpg236-1\"}", "", {{"basys3", ""}}) + ", " + of("", "xc7a35tcpg236-1", {{"basys3", ""}}) + ", " + of("", "", {{"pins", "## The Basys 3\n"}}) + ", " + of("", "xc7a100tcsg324-1", {{"pins", "## The Basys 3\n"}}) + ", " +
              of("", "xc7a35tcpg236-1", {{"top", ""}}),
          "Basys 3, Basys 3, Basys 3, none, none");
    check("a word with a name in it is none", board("party") + ", " + board("counter"), "none, none");
}

static void test_flows() {
    const ProjectPlan ice = project(named("iCEBreaker"), "SystemVerilog");
    const std::string pcf = file_of(ice, "constraints/icebreaker.pcf"), make = file_of(ice, "Makefile");
    has("iCEBreaker: its clock", pcf, "set_io clk 35\nset_frequency clk 12\n");
    has("built for its FPGA", make, "nextpnr-ice40 --up5k --package sg48");
    has("with what blit's views read", make, "--report build/timing.json --write build/routed.json --log build/nextpnr.log");
    has("packed", make, "icepack $< $@");
    has("its run configuration", file_of(ice, ".blit/run.json"), "\"bitstream\": \"build/top.bin\"");
    const std::string up = file_of(project(named("UPduino 3"), "SystemVerilog"), "src/top.sv");
    has("no oscillator on the board: the FPGA's", up, "SB_HFOSC #(.CLKHF_DIV(\"0b10\"))");
    const ProjectPlan ulx = project(named("ULX3S-85F"), "Verilog");
    has("ULX3S: its pins", file_of(ulx, "constraints/ulx3s.lpf"), "LOCATE COMP \"clk\" SITE \"G2\";\nIOBUF PORT \"clk\" IO_TYPE=LVCMOS33;\nFREQUENCY PORT \"clk\" 25 MHZ;\n");
    has("built for its FPGA", file_of(ulx, "Makefile"), "nextpnr-ecp5 --85k --package CABGA381");
    const ProjectPlan nano = project(named("Tang Nano 9K"), "SystemVerilog");
    has("Tang Nano 9K: its pins", file_of(nano, "constraints/tang_nano_9k.cst"), "IO_LOC \"clk\" 52;\nIO_PORT \"clk\" IO_TYPE=LVCMOS33;\n");
    has("built for its FPGA", file_of(nano, "Makefile"), "--vopt cst=constraints/tang_nano_9k.cst --freq 27");
    has("LEDs lit by a 0", file_of(nano, "src/top.sv"), "assign led = ~{");
    const ProjectPlan de = project(named("DE10-Lite"), "SystemVerilog");
    has("DE10-Lite: its pins", file_of(de, "top.qsf"), "set_location_assignment PIN_P11 -to clk\nset_instance_assignment -name IO_STANDARD \"3.3-V LVTTL\" -to clk\n");
    has("built with Quartus", file_of(de, "Makefile"), "$(QUARTUS)quartus_sh --flow compile top");
    has("its digits", file_of(de, "src/top.sv"), "output logic [41:0] hex");
    const FpgaBoard& arty = named("Arty A7-35T");
    has("an Artix-7 with Vivado", file_of(project(arty, "SystemVerilog"), "Makefile"), "$(VIVADO) -mode batch");
    has("or with openXC7", file_of(project(arty, "SystemVerilog", true), "Makefile"), "nextpnr-xilinx --device $(PART)");
    const auto part_line = [&](const char* name) {
        const std::string m = file_of(project(named(name), "SystemVerilog", true), "Makefile");
        const size_t at = m.find("PART := ");
        return at == std::string::npos ? std::string("none") : m.substr(at + 8, m.find('\n', at) - at - 8);
    };
    check("openXC7's name for an industrial part, and a commercial one's", part_line("Arty A7-35T") + " " + part_line("Nexys A7-50T") + " " + part_line("Alchitry Au+"),
          "xc7a35tcsg324-1 xc7a50tcsg324-1 xc7a100tftg256-2");
    check("an XC7A15T with Vivado alone", fpga_open_too(named("Cmod A7-15T")) ? "openXC7" : "Vivado", "Vivado");
    check("a Zynq with Vivado alone", fpga_open_too(named("Zybo Z7-20")) ? "openXC7" : "Vivado", "Vivado");
}

// What a tool is run as for a board's flash object.
static std::string loaded(const char* board, const std::string& file, FlashMode mode = FlashMode::kFlash) {
    const FpgaBoard& b = named(board);
    std::string problem;
    const std::vector<BuildTask> c = configs_of("{\"configurations\": [{\"name\": \"x\", \"program\": \"p\", \"board\": {\"chip\": " + json::quoted(b.part) + ", \"flash\": " + b.load + "}}]}", &problem);
    if (c.empty()) return problem;
    FlashImage image;
    image.parts.push_back({{}, file});
    const FlashPlan plan = flash_plan(c[0].board, c[0].board.flash, flash_programs(c[0].board, c[0].board.flash).front(), image, mode);
    return plan.why.empty() ? plan.shown : plan.why;
}

static void test_loads() {
    for (const FpgaBoard& b : fpga_boards())
        if (b.mhz && !fpga_flow(b, {true, true, false, false, false, false, false}, false, ".sv").bitstream.ends_with(fpga_bitstream_ext(b.part))) check(b.name + ": what its part is loaded with", std::string(fpga_bitstream_ext(b.part)), fpga_flow(b, {true, true, false, false, false, false, false}, false, ".sv").bitstream);
    check("a Basys 3 into its SRAM", loaded("Basys 3", "top.bit"), "openFPGALoader -b basys3 top.bit");
    check("and its flash", loaded("Basys 3", "top.bit", FlashMode::kFpgaFlash), "openFPGALoader -b basys3 -f --verify top.bit");
    check("an iCEBreaker's flash, however it is asked", loaded("iCEBreaker", "top.bin") + " | " + loaded("iCEBreaker", "top.bin", FlashMode::kSram), "iceprog top.bin | iceprog top.bin");
    check("a pico-ice by its bootloader's ids", loaded("pico-ice", "top.bin"), "openFPGALoader --dfu --altsetting 0 --vid 0x1209 --pid 0xb1c0 -f --verify top.bin");
    check("a TinyFPGA BX", loaded("TinyFPGA BX", "top.bin"), "tinyprog -p top.bin");
    check("an iCESugar", loaded("iCESugar", "top.bin"), "icesprog top.bin");
    check("a DE10-Nano: the FPGA after the processor", loaded("DE10-Nano", "build/top.sof"), "quartus_pgm -m jtag -c 1 -o 'p;build/top.sof@2'");
    check("a DE10-Lite's flash: in the MAX 10", loaded("DE10-Lite", "build/top.sof", FlashMode::kFpgaFlash), "quartus_pgm -m jtag -c 1 -o 'pv;build/top.pof'");
    has("a DE0-Nano's flash: a .jic", loaded("DE0-Nano", "build/top.sof", FlashMode::kFpgaFlash), "quartus_cpf");
}

// A device on USB as the picker's rows name it.
static std::string plugged(u16 vid, u16 pid, const char* maker, const char* product, bool port = false) {
    UsbDevice d;
    d.vid = vid, d.pid = pid, d.manufacturer = maker, d.product = product;
    if (port) d.ports.push_back({"/dev/ttyUSB1", 1, ""});
    std::string s;
    for (const ProbeRow& r : probe_rows({d})) s += (s.empty() ? "" : " | ") + r.name + (r.port.empty() ? "" : " " + r.port) + (r.fpga_flash.empty() ? "" : " " + r.fpga_flash);
    return s;
}

static void test_plugged() {
    check("an iCEBreaker, by its product string", plugged(0x0403, 0x6010, "1BitSquared", "iCEBreaker V1.0e", true), "iCEBreaker (iCE40UP5K-SG48) /dev/ttyUSB1 {\"tool\": \"iceprog\", \"sram\": false}");
    check("two boards that say the same: a row each", plugged(0x0403, 0x6010, "Lattice", "Lattice FTUSB Interface Cable"),
          "iCE40-HX8K Breakout (iCE40HX8K-CT256) {\"tool\": \"iceprog\", \"sram\": false} | iCEstick (iCE40HX1K-TQ144) {\"tool\": \"iceprog\", \"sram\": false}");
    check("a ULX3S, by its size", plugged(0x0403, 0x6015, "FER-RADIONA-EMARD", "ULX3S FPGA 45K v3.0.3"), "ULX3S-45F (LFE5U-45F-6BG381C) {\"tool\": \"openfpgaloader\", \"board\": \"ulx3s\"}");
    check("a Fomu's bootloader", plugged(0x1209, 0x5bf0, "Foosn", "Fomu PVT running DFU Bootloader v2.0.3"), "Fomu (iCE40UP5K-UWG30) {\"tool\": \"openfpgaloader\", \"board\": \"fomu\", \"sram\": false}");
    check("an FT2232 of nobody's: as before", plugged(0x0403, 0x6010, "FTDI", "Dual RS232-HS"), "FTDI FT2232");
    // The board chosen: its flash object in the run configuration, its console kept.
    std::string text = "{\"configurations\": [{\"name\": \"x\", \"program\": \"p\"}]}", why;
    UsbDevice d;
    d.vid = 0x0403, d.pid = 0x6010, d.product = "iCEBreaker V1.0e", d.serial = "ib1", d.ports = {{"/dev/ttyUSB0", 0, ""}, {"/dev/ttyUSB1", 1, ""}};
    const std::vector<ProbeRow> rows = probe_rows({d});
    check("written into the run configuration", board_set_probe(text, "x", rows.at(0), &why) ? text : why,
          "{\"configurations\": [{\"name\": \"x\", \"program\": \"p\", \"board\": {\"probe\": {\"kind\": \"ftdi\", \"serial\": \"ib1\", \"usb\": \"0403:6010\"}, \"serial\": {\"port\": \"/dev/ttyUSB1\"}, "
          "\"flash\": {\"tool\": \"iceprog\", \"sram\": false}}}]}");
    // A loader with nothing but its name, over what the board object says already.
    const auto over = [&](const std::string& board) {
        ProbeRow r = rows.at(0);
        r.fpga_flash = "{\"tool\": \"icesprog\"}";
        std::string s = "{\"configurations\": [{\"name\": \"x\", \"board\": " + board + "}]}", no;
        if (!board_set_probe(s, "x", r, &no)) return no;
        const size_t f = s.find("\"flash\": ");
        return f == std::string::npos ? std::string("no flash") : s.substr(f + 9);
    };
    check("a bare loader, where the board says none", over("{\"top\": \"t\"}"), R"({"tool": "icesprog"}}}]})");
    check("over another tool's name", over("{\"flash\": \"openocd\"}"), R"({"tool": "icesprog"}, "probe": {"kind": "ftdi", "serial": "ib1", "usb": "0403:6010"}, "serial": {"port": "/dev/ttyUSB1"}}}]})");
    check("over an object", over("{\"flash\": {\"tool\": \"openfpgaloader\", \"bitstream\": \"a.bin\"}}"), R"({"tool": "icesprog", "bitstream": "a.bin"}, "probe": {"kind": "ftdi", "serial": "ib1", "usb": "0403:6010"}, "serial": {"port": "/dev/ttyUSB1"}}}]})");
    check("Vivado's stays", over("{\"flash\": \"vivado\"}"), R"("vivado", "probe": {"kind": "ftdi", "serial": "ib1", "usb": "0403:6010"}, "serial": {"port": "/dev/ttyUSB1"}}}]})");
}

static void test_read() {
    std::string why;
    fpga_boards_read("board Mine\nfamily ice41\n", &why);
    check("a family there is none of", why, "line 2: no family called ice41");
    why.clear();
    fpga_boards_read("part x\n", &why);
    check("a line of no board", why, "line 1: a board's name comes first (board NAME)");
    why.clear();
    fpga_boards_read("board Mine\nload {\"board\": \"x\"}\n", &why);
    check("a load with no tool", why, "line 2: load is a flash object, with its tool");
    why.clear();
    fpga_boards_own("# my own\nboard My Basys\nlike Basys 3\nfile my_basys\nmatch mybasys\nled U16:18 E19\n", &why);
    check("a board of the user's own, like another", why, "");
    const FpgaBoard& mine = named("My Basys");
    check("its own lines, and the other's", mine.part + " " + std::to_string(mine.led.size()) + " " + mine.led[0].io + " " + mine.clk.ball, "xc7a35tcpg236-1 2 18 W5");
}

// docs/fpga.md: every board a project can be made for is in its table, and
// its example of a board of one's own reads.
static void test_docs() {
    std::ifstream in(BLIT_SOURCE_DIR "/docs/fpga.md");
    const std::string doc((std::istreambuf_iterator<char>(in)), {});
    const size_t from = doc.find("## The boards blit knows"), own = doc.find("### A board of your own"), block = doc.find("```\nboard My board\n", own);
    if (from == std::string::npos || own == std::string::npos || block == std::string::npos) return check("docs/fpga.md's section on the boards", "not found", "there");
    const std::string table = doc.substr(from, own - from);
    for (const FpgaBoard& b : fpga_boards())
        if (b.mhz && b.name != "My Basys" && table.find("| " + b.name + ",") == std::string::npos && table.find(" " + b.name + ", ") == std::string::npos && table.find(", " + b.name + " |") == std::string::npos)
            check("docs/fpga.md names the " + b.name, "no", "yes");
    std::string why;
    const std::vector<FpgaBoard> mine = fpga_boards_read(std::string_view(doc).substr(block + 4, doc.find("```", block + 4) - block - 4), &why);
    check("its example reads", why + std::to_string(mine.size()) + (mine.empty() ? "" : " " + mine[0].name + " " + std::to_string(mine[0].led.size()) + " " + mine[0].uart_rx.ball), "1 My board 3 6");
}

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "write") return write_all(argv[2]);
    test_read();  // (its own board is put in before the names are made)
    test_table();
    test_named();
    test_flows();
    test_loads();
    test_plugged();
    test_docs();
    if (!failed) std::printf("fpgaboards: all passed\n");
    return failed ? 1 : 0;
}

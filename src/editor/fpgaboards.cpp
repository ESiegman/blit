#include "fpgaboards.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

#include "json.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr std::pair<std::string_view, FpgaFamily> kFamilies[] = {{"xilinx7", FpgaFamily::kXilinx7}, {"ice40", FpgaFamily::kIce40}, {"ecp5", FpgaFamily::kEcp5}, {"gowin", FpgaFamily::kGowin}, {"intel", FpgaFamily::kIntel}};

struct Table {
    std::vector<FpgaBoard> boards;
    std::vector<std::string> others;  // (names that are other boards')
};

std::vector<std::string_view> words_of(std::string_view s) {
    std::vector<std::string_view> out;
    for (size_t i = 0; i < s.size();) {
        while (i < s.size() && s[i] == ' ') ++i;
        const size_t from = i;
        while (i < s.size() && s[i] != ' ') ++i;
        if (i > from) out.push_back(s.substr(from, i - from));
    }
    return out;
}

bool table_read(std::string_view text, const std::vector<FpgaBoard>& known, Table* t, std::string* why) {
    std::string io;
    int line_no = 0;
    const auto pin = [&](std::string_view s) {
        const size_t colon = s.find(':');
        FpgaPin p{std::string(s.substr(0, colon)), colon == std::string_view::npos ? io : std::string(s.substr(colon + 1))};
        if (p.io == "33") p.io.clear();
        return p;
    };
    const auto bus = [&](std::vector<std::string_view> w) {
        FpgaBus b;
        if (!w.empty() && w.front() == "~") b.low = true, w.erase(w.begin());
        for (const std::string_view s : w) b.pins.push_back(pin(s));
        return b;
    };
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        const std::string_view line = str_trim(text.substr(0, nl), " \t\r");
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
        ++line_no;
        if (line.empty() || line.front() == '#') continue;
        const size_t sp = line.find(' ');
        const std::string_view key = line.substr(0, sp), rest = sp == std::string_view::npos ? std::string_view{} : str_trim(line.substr(sp), " ");
        const auto no = [&](const std::string& what) { return *why = "line " + std::to_string(line_no) + ": " + what, false; };
        const std::vector<std::string_view> w = words_of(rest);
        if (w.empty()) return no(std::string(key) + " says nothing");
        if (key == "other") {
            for (const std::string_view s : w) t->others.emplace_back(s);
            continue;
        }
        if (key == "board") {
            t->boards.emplace_back();
            t->boards.back().name = std::string(rest);
            io.clear();
            continue;
        }
        if (t->boards.empty()) return no("a board's name comes first (board NAME)");
        FpgaBoard& b = t->boards.back();
        const auto want = [&](size_t n) { return w.size() == n; };
        if (key == "like") {
            const FpgaBoard* from = nullptr;
            for (const FpgaBoard& k : known)
                if (k.name == rest) from = &k;
            for (size_t i = 0; i + 1 < t->boards.size(); ++i)
                if (t->boards[i].name == rest) from = &t->boards[i];
            if (!from) return no("no board above is called " + std::string(rest));
            const std::string name = b.name;
            b = FpgaBoard(*from);
            b.name = name;
        } else if (key == "family") {
            const auto f = std::ranges::find(kFamilies, rest, &std::pair<std::string_view, FpgaFamily>::first);
            if (f == std::end(kFamilies)) return no("no family called " + std::string(rest));
            b.family = f->second;
        } else if (key == "part") b.part = rest;
        else if (key == "file") b.file = rest;
        else if (key == "match") b.match.assign(w.begin(), w.end());
        else if (key == "from") b.from = rest;
        else if (key == "pnr") b.pnr = rest;
        else if (key == "pack") b.pack = rest;
        else if (key == "load") {
            json::Doc doc;
            if (!doc.parse(std::string(rest)) || doc.root()["tool"].str().empty()) return no("load is a flash object, with its tool");
            b.load = rest, b.ofl = doc.root()["board"].str();
        } else if (key == "note") b.note = rest;
        else if (key == "sold") b.sold = rest;
        else if (key == "cable") b.cable = rest;
        else if (key == "xdc") b.xdc.emplace_back(rest);
        else if (key == "io") io = rest;
        else if (key == "usb") b.usb = w.front(), b.usb_words = str_trim(rest.substr(w.front().size()), " ");
        else if (key == "jtag") {
            if (!want(2)) return no("jtag is the cable's ids and the FPGA");
            b.jtag = w[0], b.chip = w[1];
        } else if (key == "clock") {
            if (!want(2) || (b.mhz = std::atoi(std::string(w[0]).c_str())) <= 0) return no("clock is its MHz and its pin");
            b.clk = w[1] == "hfosc" ? FpgaPin{} : pin(w[1]);
        } else if (key == "sw") b.sw = bus(w);
        else if (key == "led") b.led = bus(w);
        else if (key == "btn" || key == "cross") {
            b.btn = bus(w), b.cross = key == "cross";
            if (b.cross && b.btn.size() != 5) return no("cross is five buttons");
        } else if (key == "seg") {
            if ((b.seg = bus(w)).size() != 7) return no("seg is seven pins");
        } else if (key == "an") b.an = bus(w);
        else if (key == "dp") b.dp = pin(rest);
        else if (key == "hex") {
            b.hex.push_back(bus(w));
            if (b.hex.back().size() != 7 && b.hex.back().size() != 8) return no("hex is seven pins, or eight");
        } else if (key == "uart") {
            if (!want(2)) return no("uart is two pins");
            b.uart_rx = pin(w[0]), b.uart_tx = pin(w[1]);
        } else if (key == "vga_r") b.vga_r = bus(w);
        else if (key == "vga_g") b.vga_g = bus(w);
        else if (key == "vga_b") b.vga_b = bus(w);
        else if (key == "vga_sync") {
            if (!want(2)) return no("vga_sync is two pins");
            b.vga_hs = pin(w[0]), b.vga_vs = pin(w[1]);
        } else if (key == "pmod") {
            if (!want(9)) return no("pmod is its name and eight pins");
            b.pmod_name = w[0], b.pmod = bus({w.begin() + 1, w.end()});
        } else {
            return no("no such word: " + std::string(key));
        }
    }
    return true;
}

Table& table() {
    static Table t = [] {
        Table all;
        std::string why;
        if (!table_read(kFpgaBoardData, {}, &all, &why)) std::fprintf(stderr, "blit: the FPGA boards' table: %s\n", why.c_str());
        return all;
    }();
    return t;
}

}  // namespace

std::vector<FpgaBoard> fpga_boards_read(std::string_view text, std::string* why) {
    Table t;
    table_read(text, {}, &t, why);
    return std::move(t.boards);
}

void fpga_boards_own(std::string_view text, std::string* why) {
    Table own;
    if (!table_read(text, table().boards, &own, why)) return;
    std::vector<FpgaBoard>& all = table().boards;
    std::erase_if(all, [&](const FpgaBoard& b) { return std::ranges::contains(own.boards, b.name, &FpgaBoard::name); });
    all.insert(all.begin(), std::make_move_iterator(own.boards.begin()), std::make_move_iterator(own.boards.end()));
    std::ranges::move(own.others, std::back_inserter(table().others));
}

const std::vector<FpgaBoard>& fpga_boards() { return table().boards; }

const FpgaBoard* fpga_board_named(std::string_view name) {
    const auto b = std::ranges::find(fpga_boards(), name, &FpgaBoard::name);
    return b == fpga_boards().end() ? nullptr : &*b;
}

const FpgaBoard* fpga_board_of(const std::string& run, std::string_view part, const std::vector<std::pair<std::string, std::string>>& files) {
    const std::vector<FpgaBoard>& all = fpga_boards();
    const auto named = [&](const FpgaBoard& b) { return std::ranges::any_of(files, [&](const auto& f) { return f.first == b.file; }); };
    for (const FpgaBoard& b : all)  // (made for it by New project)
        if (run.find("\"" + b.part + "\"") != std::string::npos && named(b)) return &b;
    for (const FpgaBoard& b : all)
        if (!b.ofl.empty() && run.find("\"" + b.ofl + "\"") != std::string::npos) return &b;
    for (const FpgaBoard& b : all)
        if (b.part == part && named(b)) return &b;
    for (const auto& [stem, text] : files)
        if (const FpgaBoard* b = fpga_board_in(stem, text); b && b->mhz && (part.empty() || b->part == part)) return b;
    return nullptr;
}

const FpgaBoard* fpga_board_in(std::string_view stem, std::string_view text) {
    // (Each word of what is said, with what follows it, letters and digits
    // alone: "Nexys A7-100T" is "nexysa7100t". The longest name that starts
    // one is the board's, so that "nexys4" is not taken for "nexys".)
    const auto board_of = [](std::string_view said) -> const FpgaBoard* {
        const auto letter = [](char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; };
        const auto digit = [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; };
        const auto plain = [&](std::string_view s, size_t most) {  // ("Alchitry Au+" is "alchitryauplus")
            std::string out;
            for (size_t k = 0; k < s.size() && out.size() < most; ++k)
                if (letter(s[k]) || digit(s[k])) out += s[k];
                else if (s[k] == '+') out += "plus";
            return out;
        };
        const std::string low = str_lower(said);
        const FpgaBoard* best = nullptr;
        size_t longest = 0;
        for (size_t at = 0; at < low.size(); ++at) {
            if (!letter(low[at]) || (at > 0 && letter(low[at - 1]))) continue;  // ("party")
            const std::string name = plain(std::string_view(low).substr(at), 32);
            for (const FpgaBoard& b : fpga_boards()) {
                for (const std::string& m : b.match)
                    if (m.size() > longest && name.starts_with(m)) best = &b, longest = m.size();
                if (const std::string whole = plain(str_lower(b.name), 32); whole.size() > longest && name.starts_with(whole)) best = &b, longest = whole.size();
            }
            for (const std::string& m : table().others)
                if (m.size() > longest && name.starts_with(m)) best = nullptr, longest = m.size();
        }
        return best;
    };
    // (The file is for each size of the board: the comments may say which.)
    const FpgaBoard* const by_name = board_of(stem);
    for (int lines = 0; lines < 12 && (text.starts_with('#') || text.starts_with("//")); ++lines) {
        const size_t nl = text.find('\n');
        if (const FpgaBoard* b = board_of(text.substr(0, nl)); b && (!by_name || by_name->file == b->file)) return b;
        if (nl == std::string_view::npos) break;
        text.remove_prefix(nl + 1);
    }
    return by_name;
}

const std::map<std::string, std::string>& fpga_pin_names(const FpgaBoard& board) {
    static const std::map<std::string, std::map<std::string, std::string>> kNames = [] {
        std::map<std::string, std::map<std::string, std::string>> all;
        for (const FpgaBoard& b : fpga_boards()) {
            std::map<std::string, std::string>& m = all[b.file];
            const auto pin = [&](const FpgaPin& p, const std::string& name, const std::string& what) {
                if (!p.ball.empty()) m[p.ball] = name + " \xC2\xB7 " + what;
            };
            const auto bus = [&](const FpgaBus& pins, const std::string& name, const std::string& what) {
                for (size_t i = 0; i < pins.size(); ++i) pin(pins[i], name + "[" + std::to_string(i) + "]", what);
            };
            const std::string mhz = std::to_string(b.mhz);
            pin(b.clk, "CLK" + mhz + "MHZ", mhz + " MHz oscillator");
            bus(b.sw, "sw", "slide switch");
            bus(b.led, "led", b.led.low ? "user LED, lit when low" : "user LED");
            if (b.cross) {
                static constexpr const char* kFive[][2] = {{"btnC", "centre"}, {"btnU", "up"}, {"btnL", "left"}, {"btnR", "right"}, {"btnD", "down"}};
                for (size_t i = 0; i < 5; ++i) pin(b.btn[i], kFive[i][0], std::string(kFive[i][1]) + " push button");
            } else {
                bus(b.btn, "btn", b.btn.low ? "push button, low when pressed" : "push button");
            }
            for (size_t i = 0; i < b.seg.size(); ++i) pin(b.seg[i], "seg[" + std::to_string(i) + "]", std::string("7-segment C") + static_cast<char>('A' + i));
            pin(b.dp, "dp", "7-segment point");
            for (size_t i = 0; i < b.an.size(); ++i) pin(b.an[i], "an[" + std::to_string(i) + "]", "digit " + std::to_string(i) + " anode");
            for (size_t d = 0; d < b.hex.size(); ++d)
                for (size_t i = 0; i < b.hex[d].size(); ++i)
                    pin(b.hex[d][i], "HEX" + std::to_string(d) + "[" + std::to_string(i) + "]", "digit " + std::to_string(d) + (i < 7 ? std::string(", segment ") + static_cast<char>('A' + i) : std::string(", its point")));
            pin(b.uart_rx, "RsRx", "USB-UART, to the FPGA");
            pin(b.uart_tx, "RsTx", "USB-UART, from the FPGA");
            bus(b.vga_r, "vgaRed", "VGA"), bus(b.vga_g, "vgaGreen", "VGA"), bus(b.vga_b, "vgaBlue", "VGA");
            pin(b.vga_hs, "Hsync", "VGA"), pin(b.vga_vs, "Vsync", "VGA");
            for (size_t i = 0; i < b.pmod.size(); ++i) pin(b.pmod[i], b.pmod_name + std::to_string(i < 4 ? i + 1 : i + 3), "Pmod " + b.pmod_name);
        }
        return all;
    }();
    return kNames.at(board.file);
}

// ---------------------------------------------------------------- the toolchains

namespace {

struct Port {
    FpgaPin pin;
    std::string name;
    bool pull_up = false;  // (an input that is 0 when pressed: pulled up where the board may not)
};
struct Group {
    std::string title;
    std::vector<Port> ports;
};

// What the project uses, as groups of ports, in the order the files list them.
std::vector<Group> groups_of(const FpgaBoard& b, const FpgaParts& u) {
    std::vector<Group> out;
    const auto bus = [&](const FpgaBus& pins, const std::string& port, bool input = false) {
        for (size_t i = 0; i < pins.size(); ++i) out.back().ports.push_back({pins[i], port + (pins.size() > 1 ? "[" + std::to_string(i) + "]" : std::string()), input && pins.low});
    };
    const auto group = [&](const std::string& title) { out.push_back({title, {}}); };
    if (u.sw) group("Switches"), bus(b.sw, "sw", true);
    if (u.led) group(b.led.low ? "LEDs, each lit by a 0" : "LEDs"), bus(b.led, "led");
    if (u.btn) group(b.cross ? "Buttons: centre, up, left, right, down" : b.btn.low ? "Buttons, 0 when pressed" : "Buttons"), bus(b.btn, "btn", true);
    if (u.seg && !b.seg.empty()) {
        group("The 7-segment display: its segments (CA to CG), the point, the digits' anodes");
        bus(b.seg, "seg");
        out.back().ports.push_back({b.dp, "dp"});
        bus(b.an, "an");
    }
    if (u.seg && !b.hex.empty()) {
        group("The 7-segment digits, right first: segments A to G of each");
        for (size_t d = 0; d < b.hex.size(); ++d)
            for (size_t i = 0; i < 7; ++i) out.back().ports.push_back({b.hex[d][i], "hex[" + std::to_string(d * 7 + i) + "]"});
    }
    if (u.uart) group("The USB-UART"), out.back().ports.push_back({b.uart_rx, "uart_rx"}), out.back().ports.push_back({b.uart_tx, "uart_tx"});
    if (u.vga) {
        group("VGA"), bus(b.vga_r, "vga_r"), bus(b.vga_g, "vga_g"), bus(b.vga_b, "vga_b");
        out.back().ports.push_back({b.vga_hs, "vga_hs"}), out.back().ports.push_back({b.vga_vs, "vga_vs"});
    }
    if (u.pmod) group("Pmod " + b.pmod_name + ": pins 1-4, 7-10"), bus(b.pmod, "pmod");
    return out;
}

// A pin's voltage as LVCMOS33 and the like; a standard by its name stays.
std::string lvcmos(const std::string& io) {
    if (io.empty()) return "LVCMOS33";
    return std::isdigit(static_cast<unsigned char>(io.front())) ? "LVCMOS" + io : io;
}
std::string altera_io(const std::string& io) {
    if (io.empty()) return "3.3-V LVTTL";
    return std::isdigit(static_cast<unsigned char>(io.front())) && io.size() == 2 ? io.substr(0, 1) + "." + io.substr(1) + " V" : io;
}

std::string head(const FpgaBoard& b, const char* mark) {
    return std::string(mark) + " The " + b.name + " (" + b.part + "): the pins the design uses, from " + b.from + ".\n\n";
}

// A period in ns: to `places` after the point, or as short as it can be said (-1).
std::string number(double v, int places = -1) {
    char s[32];
    if (places < 0) std::snprintf(s, sizeof s, "%g", v);
    else std::snprintf(s, sizeof s, "%.*f", places, v);
    return s;
}

std::string xdc_text(const FpgaBoard& b, const std::vector<Group>& groups) {
    std::string s = head(b, "##");
    const auto put = [&](const FpgaPin& p, const std::string& port) {
        std::string name = p.ball;
        if (name.size() < 3) name += std::string(3 - name.size(), ' ');
        s += "set_property -dict { PACKAGE_PIN " + name + " IOSTANDARD " + lvcmos(p.io) + " } [get_ports " + (port.find('[') != std::string::npos ? "{" + port + "}" : port) + "]\n";
    };
    s += "## The " + std::to_string(b.mhz) + " MHz clock\n";
    put(b.clk, "clk");
    s += "create_clock -add -name sys_clk_pin -period " + number(1000.0 / b.mhz, 2) + " -waveform {0 " + number(500.0 / b.mhz) + "} [get_ports clk]\n";
    for (const Group& g : groups) {
        s += "\n## " + g.title + "\n";
        for (const Port& p : g.ports) put(p.pin, p.name);
    }
    if (!b.xdc.empty()) s += "\n## The board's own\n";
    for (const std::string& line : b.xdc) s += line + "\n";
    if (!b.zynq())
        s += "\n## Configuration: 3.3 V, from the quad SPI flash\nset_property CONFIG_VOLTAGE 3.3 [current_design]\nset_property CFGBVS VCCO [current_design]\n"
             "set_property BITSTREAM.GENERAL.COMPRESS TRUE [current_design]\nset_property BITSTREAM.CONFIG.CONFIGRATE 33 [current_design]\nset_property CONFIG_MODE SPIx4 [current_design]\n";
    return s;
}

std::string pcf_text(const FpgaBoard& b, const std::vector<Group>& groups) {
    std::string s = head(b, "#");
    const auto put = [&](const Port& p) { s += "set_io " + std::string(p.pull_up ? "-pullup yes " : "") + p.name + " " + p.pin.ball + "\n"; };
    if (!b.clk.ball.empty()) s += "# The " + std::to_string(b.mhz) + " MHz clock\nset_io clk " + b.clk.ball + "\n";
    else s += "# The clock is the FPGA's own oscillator (SB_HFOSC, in src/), at " + std::to_string(b.mhz) + " MHz\n";
    s += "set_frequency clk " + std::to_string(b.mhz) + "\n";
    for (const Group& g : groups) {
        s += "\n# " + g.title + "\n";
        for (const Port& p : g.ports) put(p);
    }
    return s;
}

std::string lpf_text(const FpgaBoard& b, const std::vector<Group>& groups) {
    std::string s = head(b, "#");
    const auto put = [&](const Port& p) {
        s += "LOCATE COMP \"" + p.name + "\" SITE \"" + p.pin.ball + "\";\nIOBUF PORT \"" + p.name + "\" IO_TYPE=" + lvcmos(p.pin.io) + (p.pull_up ? " PULLMODE=UP" : "") + ";\n";
    };
    s += "# The " + std::to_string(b.mhz) + " MHz clock\n";
    put({b.clk, "clk"});
    s += "FREQUENCY PORT \"clk\" " + std::to_string(b.mhz) + " MHZ;\n";
    for (const Group& g : groups) {
        s += "\n# " + g.title + "\n";
        for (const Port& p : g.ports) put(p);
    }
    return s;
}

std::string cst_text(const FpgaBoard& b, const std::vector<Group>& groups) {
    std::string s = head(b, "//");
    const auto put = [&](const Port& p) { s += "IO_LOC \"" + p.name + "\" " + p.pin.ball + ";\nIO_PORT \"" + p.name + "\" IO_TYPE=" + lvcmos(p.pin.io) + (p.pull_up ? " PULL_MODE=UP" : "") + ";\n"; };
    s += "// The " + std::to_string(b.mhz) + " MHz clock (its frequency is nextpnr's --freq, in the Makefile)\n";
    put({b.clk, "clk"});
    for (const Group& g : groups) {
        s += "\n// " + g.title + "\n";
        for (const Port& p : g.ports) put(p);
    }
    return s;
}

std::string qsf_text(const FpgaBoard& b, const std::vector<Group>& groups, const std::string& ext) {
    std::string s = head(b, "#");
    s += "set_global_assignment -name DEVICE " + b.part + "\nset_global_assignment -name TOP_LEVEL_ENTITY top\nset_global_assignment -name PROJECT_OUTPUT_DIRECTORY build\n";
    s += "set_global_assignment -name " + std::string(ext == ".sv" ? "SYSTEMVERILOG_FILE" : "VERILOG_FILE") + " src/top" + ext + "\nset_global_assignment -name SDC_FILE top.sdc\n";
    const auto put = [&](const Port& p) {
        s += "set_location_assignment PIN_" + p.pin.ball + " -to " + p.name + "\nset_instance_assignment -name IO_STANDARD \"" + altera_io(p.pin.io) + "\" -to " + p.name + "\n";
    };
    s += "\n# The " + std::to_string(b.mhz) + " MHz clock\n";
    put({b.clk, "clk"});
    for (const Group& g : groups) {
        s += "\n# " + g.title + "\n";
        for (const Port& p : g.ports) put(p);
    }
    return s;
}

// yosys, then nextpnr: the first lines of every open flow's rules. nextpnr
// also writes what blit's views read: its timing report, the routed design
// and its log.
std::string yosys_rule(const std::string& synth, const std::string& ext) {
    return "build/top.json: $(SRC)\n\tmkdir -p build\n\t$(YOSYS) -q -l build/yosys.log -p \"read_verilog " + std::string(ext == ".sv" ? "-sv " : "") + "$(SRC); " + synth + " -top top; write_json $@\"\n\n";
}
constexpr const char* kNextpnrWrites = " --report build/timing.json --write build/routed.json --log build/nextpnr.log";

}  // namespace

std::string_view fpga_bitstream_ext(std::string_view part) {
    const std::string p = str_lower(part);
    if (p.starts_with("ice40")) return ".bin";
    if (p.starts_with("gw")) return ".fs";
    if (p.starts_with("10m") || p.starts_with("10c") || p.starts_with("5c") || p.starts_with("ep")) return ".sof";
    return ".bit";
}

const FpgaKind* fpga_kind(std::string_view ext) {
    static constexpr FpgaKind kKinds[] = {
        {".xdc", "Artix-7/Zynq-7000", "Vivado", ".bit"},      {".pcf", "iCE40", "yosys, nextpnr", ".bin"}, {".lpf", "ECP5", "yosys, nextpnr", ".bit"},
        {".cst", "Gowin", "yosys, nextpnr", ".fs"},           {".qsf", "Cyclone/MAX 10", "Quartus", ".sof"},
    };
    const auto k = std::ranges::find(kKinds, ext, &FpgaKind::ext);
    return k == std::end(kKinds) ? nullptr : &*k;
}

// (openXC7's database has every Artix-7 on these boards but the XC7A15T.)
bool fpga_open_too(const FpgaBoard& b) { return b.family == FpgaFamily::kXilinx7 && b.part.starts_with("xc7a") && !b.part.starts_with("xc7a15t"); }

// A part as openXC7 names it: an industrial one is its commercial fellow, the
// same die and pins ("xc7a35ticsg324-1L": "xc7a35tcsg324-1").
static std::string openxc7_part(std::string part) {
    const size_t t = part.find('t');
    if (t == std::string::npos || t + 1 >= part.size() || part[t + 1] != 'i') return part;
    part.erase(t + 1, 1);
    if (part.ends_with("-1L")) part.pop_back();
    return part;
}

std::vector<std::pair<const char*, const char*>> fpga_tools(const FpgaBoard& b, bool open) {
    switch (b.family) {
        case FpgaFamily::kXilinx7:
            if (!open) return {{"vivado", "Vivado"}};
            return {{"yosys", "yosys"}, {"nextpnr-xilinx", "nextpnr-xilinx"}, {"xc7frames2bit", "xc7frames2bit"}};
        case FpgaFamily::kIce40: return {{"yosys", "yosys"}, {"nextpnr-ice40", "nextpnr-ice40"}, {"icepack", "icepack"}};
        case FpgaFamily::kEcp5: return {{"yosys", "yosys"}, {"nextpnr-ecp5", "nextpnr-ecp5"}, {"ecppack", "ecppack"}};
        case FpgaFamily::kGowin: return {{"yosys", "yosys"}, {"nextpnr-himbaechel", "nextpnr-himbaechel"}, {"gowin_pack", "gowin_pack"}};
        case FpgaFamily::kIntel: return {{"quartus_sh", "Quartus Prime"}};
    }
    return {};
}

std::string fpga_load_command(const FpgaBoard& b, const std::string& bitstream) {
    json::Doc doc;
    if (!doc.parse(b.load)) return {};
    const json::Value load = doc.root();
    const std::string tool(load["tool"].str());
    const auto said = [&](std::string_view key) { return std::string(load[key].str()); };
    if (tool == "quartus") return "quartus_pgm -m jtag -c 1 -o \"p;" + bitstream + (said("device").empty() ? std::string() : "@" + said("device")) + "\"";
    if (tool == "tinyprog") return "tinyprog -p " + bitstream;
    if (tool != "openfpgaloader") return tool + " " + bitstream;
    std::string line = "openFPGALoader";
    if (!said("board").empty()) line += " -b " + said("board");
    if (const std::string cable = said("cable"); cable == "dfu") line += " --dfu --altsetting " + (said("alt").empty() ? "0" : said("alt"));
    else if (!cable.empty()) line += " -c " + cable;
    if (const std::string usb = said("usb"); usb.size() == 9) line += " --vid 0x" + usb.substr(0, 4) + " --pid 0x" + usb.substr(5);
    return line + (load["sram"].boolean(true) ? " " : " -f ") + bitstream;
}

FpgaFlow fpga_flow(const FpgaBoard& b, const FpgaParts& u, bool open, const std::string& ext) {
    const std::vector<Group> groups = groups_of(b, u);
    FpgaFlow f;
    const auto at = [&](const char* kind) { return "constraints/" + b.file + kind; };
    const std::string mhz = std::to_string(b.mhz);
    switch (b.family) {
        case FpgaFamily::kXilinx7:
            f.constraints = at(".xdc"), f.bitstream = "build/top.bit";
            f.files = {{f.constraints, xdc_text(b, groups)}};
            f.title = open ? "yosys and nextpnr (openXC7)" : "Vivado";
            if (open)
                f.makes = "# (openXC7's tools, and its database of the parts: OPENXC7 is the folder it was unpacked in)\n"
                          "OPENXC7 ?= $(patsubst %/bin/,%,$(dir $(shell command -v nextpnr-xilinx 2>/dev/null)))\n"
                          "DB = $(OPENXC7)/share/nextpnr/external/prjxray-db/artix7\nPART := " + openxc7_part(b.part) + "\n\n" +
                          "bit: build/top.bit\n\n" + yosys_rule("synth_xilinx -flatten -abc9 -arch xc7", ext) + "build/top.fasm: build/top.json " + f.constraints +
                          "\n\tnextpnr-xilinx --device $(PART) --json $< -o xdc=" + f.constraints + " -o fasm=$@" + kNextpnrWrites +
                          "\n\nbuild/top.bit: build/top.fasm\n\tfasm2frames --part $(PART) --db-root $(DB) $< > build/top.frames\n"
                          "\txc7frames2bit --part_file $(DB)/$(PART)/part.yaml --part_name $(PART) --frm_file build/top.frames --output_file $@\n\n";
            break;
        case FpgaFamily::kIce40:
            f.constraints = at(".pcf"), f.bitstream = "build/top.bin", f.title = "yosys, nextpnr-ice40 and icepack";
            f.files = {{f.constraints, pcf_text(b, groups)}};
            f.makes = "bit: build/top.bin\n\n" + yosys_rule("synth_ice40", ext) + "build/top.asc: build/top.json " + f.constraints + "\n\tnextpnr-ice40 " + b.pnr + " --json $< --pcf " + f.constraints + " --asc $@" + kNextpnrWrites +
                      "\n\nbuild/top.bin: build/top.asc\n\ticepack $< $@\n\n";
            break;
        case FpgaFamily::kEcp5:
            f.constraints = at(".lpf"), f.bitstream = "build/top.bit", f.title = "yosys, nextpnr-ecp5 and ecppack";
            f.files = {{f.constraints, lpf_text(b, groups)}};
            f.makes = "bit: build/top.bit\n\n" + yosys_rule("synth_ecp5", ext) + "build/top.config: build/top.json " + f.constraints + "\n\tnextpnr-ecp5 " + b.pnr + " --json $< --lpf " + f.constraints + " --textcfg $@" + kNextpnrWrites +
                      "\n\nbuild/top.bit: build/top.config\n\tecppack --compress $< $@\n\n";
            break;
        case FpgaFamily::kGowin:
            f.constraints = at(".cst"), f.bitstream = "build/top.fs", f.title = "yosys, nextpnr-himbaechel and gowin_pack (Apicula)";
            f.files = {{f.constraints, cst_text(b, groups)}};
            f.makes = "# (Its name, where each maker's parts have a nextpnr of their own)\nNEXTPNR ?= $(or $(shell command -v nextpnr-himbaechel-gowin 2>/dev/null),nextpnr-himbaechel)\n\nbit: build/top.fs\n\n" + yosys_rule("synth_gowin", ext) + "build/routed.json: build/top.json " + f.constraints + "\n\t$(NEXTPNR) " + b.pnr + " --json $< --vopt cst=" + f.constraints + " --freq " + mhz +
                      " --report build/timing.json --write $@ --log build/nextpnr.log\n\nbuild/top.fs: build/routed.json\n\tgowin_pack -c " + b.pack + " -o $@ $<\n\n";
            break;
        case FpgaFamily::kIntel:
            f.constraints = "top.qsf", f.bitstream = "build/top.sof", f.title = "Quartus Prime";
            f.files = {{f.constraints, qsf_text(b, groups, ext)},
                       {"top.qpf", "PROJECT_REVISION = \"top\"\n"},
                       {"top.sdc", "# The " + mhz + " MHz clock\ncreate_clock -name clk -period " + number(1000.0 / b.mhz, 3) + " [get_ports clk]\nderive_clock_uncertainty\n"}};
            f.makes = "# (Quartus's programs: on the PATH, else the newest where its installer puts them)\n"
                      "QUARTUS ?= $(if $(shell command -v quartus_sh 2>/dev/null),,$(dir $(lastword $(sort $(wildcard $(foreach d,$(HOME) /opt,$(d)/intelFPGA*/*/quartus/bin/quartus_sh $(d)/altera*/*/quartus/bin/quartus_sh))))))\n\n"
                      "bit: build/top.sof\n\nbuild/top.sof: top.qsf top.sdc $(SRC)\n\tmkdir -p build\n\t$(QUARTUS)quartus_sh --flow compile top\n\n";
            break;
    }
    if (b.family != FpgaFamily::kIntel && (open || b.family != FpgaFamily::kXilinx7)) f.makes = "YOSYS ?= yosys\n\n" + f.makes;
    return f;
}

}  // namespace blit

// Devicetrees read, and the pins in them: the reader and who set what
// (devicetree.hpp), the pins of two makers' chips and the clashes of an
// overlay (dtpins.hpp, dtpinrules.cpp), the trees of a folder found and
// preprocessed (dtfind.hpp), the pins against a schematic's
// (dtschematic.hpp) and the tabs' text (dtview.hpp). The boards are
// tests/devicetree's: a Zephyr board with an application's overlay, and one
// laid out as the Linux kernel's are, with an overlay and compiled by dtc.
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>

#include "chipviews.hpp"
#include "devicetree.hpp"
#include "dtassign.hpp"
#include "dtfind.hpp"
#include "dtpins.hpp"
#include "dtschematic.hpp"
#include "dtview.hpp"
#include "fsio.hpp"
#include "strutil.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected \"%s\"\n    got      \"%s\"\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void has(const std::string& what, const std::string& got, const std::string& want) {
    if (got.contains(want)) return;
    std::printf("FAIL: %s\n    expected \"%s\"\n    in\n%s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static std::string joined(const std::vector<std::string>& v) {
    std::string s;
    for (const std::string& x : v) s += (s.empty() ? "" : "|") + x;
    return s;
}

static void put(const std::string& path, const std::string& text) {
    std::string err;
    if (!fs_mkdirs(parent_of(path), &err) || !fs_write(path, text, &err)) std::printf("FAIL: writing %s: %s\n", path.c_str(), err.c_str()), ++failed;
}

static DtTree read(std::string_view text) {
    return dt_read(text, {"/b/board.dts", [](const std::string& path, std::string* out) {
                              if (path != "/b/more.dtsi") return false;
                              *out = "/ { more = \"yes\"; };\n";
                              return true;
                          }, false});
}
// "VALUE @file:line, was VALUE @file:line", of "path property".
static std::string said(const DtTree& t, const std::string& node, const std::string& prop) {
    const int n = t.find(node);
    if (n < 0) return "no such node";
    const auto at = [&](const DtPlace& p) { return p.there() ? " @" + std::string(path_base(t.files[static_cast<size_t>(p.file)])) + ":" + std::to_string(p.line) : std::string(); };
    for (const DtProp& p : t.nodes[static_cast<size_t>(n)].props) {
        if (p.name != prop) continue;
        std::string s = (p.gone ? "deleted" : dt_text(p.values)) + at(p.at);
        for (const DtProp::Before& b : p.before) s += ", was " + (b.gone ? "deleted" : dt_text(b.values)) + at(b.at);
        return s;
    }
    return "no such property";
}
static std::string problems(const DtTree& t) {
    std::string s;
    for (const DtProblem& p : t.problems) s += (s.empty() ? "" : "|") + (p.at.there() ? std::string(path_base(t.files[static_cast<size_t>(p.at.file)])) + ":" + std::to_string(p.at.line) + ": " : "") + p.message;
    return s;
}

static void reader() {
    // As the preprocessor gives it: a board, what it includes, an overlay.
    const DtTree t = read(R"(# 0 "<built-in>"
# 0 "<command-line>"
# 1 "/b/board.dts" 1
/dts-v1/;
# 1 "/b/chip.dtsi" 1
/ {
	soc {
		uart0: serial@4000 { reg = <0x4000 0x100>; status = "disabled"; };
		uart1: serial@5000 { reg = <0x5000 0x100>; status = "disabled"; };
	};
};
# 3 "/b/board.dts" 2
&uart0 { status = "okay"; speed = <(9600 * 2)>; pins = <&gpio0 (1 << 3) 0>, <&gpio0 4 1>; };
/ { gpio0: gpio@1 { phandle = <7>; }; names = "a", "b"; mac = [00 1B 2c]; wide = /bits/ 16 <1 0x200>; };
# 0 "<command-line>" 2
# 1 "/b/app.overlay" 1
&uart0 { speed = <115200>; /delete-property/ pins; };
/delete-node/ &uart1;
)");
    check("a property with what it was", said(t, "uart0", "speed"), "<115200> @app.overlay:1, was <19200> @board.dts:3");
    check("a status turned on", said(t, "/soc/serial@4000", "status"), "\"okay\" @board.dts:3, was \"disabled\" @chip.dtsi:3");
    check("a deleted property", said(t, "uart0", "pins"), "deleted @app.overlay:1, was <&gpio0 8 0>, <&gpio0 4 1> @board.dts:3");
    check("strings", said(t, "/", "names"), "\"a\", \"b\" @board.dts:4");
    check("bytes", said(t, "/", "mac"), "[00 1b 2c] @board.dts:4");
    check("cells of another width", said(t, "/", "wide"), "/bits/ 16 <1 0x200> @board.dts:4");
    check("a deleted node", t.find("uart1") < 0 ? "gone" : t.nodes[static_cast<size_t>(t.find("uart1"))].gone ? "gone" : "there", "gone");
    check("its layers", std::to_string(t.nodes[static_cast<size_t>(t.find("uart0"))].props.back().at.layer) + " of " + joined(t.layers), "1 of /b/board.dts|/b/app.overlay");
    check("nothing is wrong", problems(t), "");

    check("dtc's own include", said(read("/include/ \"more.dtsi\"\n"), "/", "more"), "\"yes\" @more.dtsi:1");
    // What is wrong, at its line, and what comes after it still read.
    const DtTree w = read("/dts-v1/;\n/ {\n\ta = <1;\n\tb = <2>;\n};\n&nobody { c; };\n/ { d = <3>; };\n");
    has("a label nothing has", problems(w), "board.dts:6: ");
    has("a cell list not closed", problems(w), "board.dts:3: ");
    check("the rest is read", said(w, "/", "d"), "<3> @board.dts:7");

    // The kernel's overlays, before the sugar of &label.
    const DtTree f = read(R"(/ { i2c1: i2c@1 { status = "disabled"; }; };
/ { fragment@0 { target = <&i2c1>; __overlay__ { status = "okay"; eeprom@50 { reg = <0x50>; }; }; };
    fragment@1 { target-path = "/"; __overlay__ { chosen { bootargs = "quiet"; }; }; }; };
)");
    check("a fragment by its target", said(f, "i2c1", "status"), "\"okay\" @board.dts:2, was \"disabled\" @board.dts:1");
    check("a node in it", said(f, "/i2c@1/eeprom@50", "reg"), "<0x50> @board.dts:2");
    check("a fragment by its path", said(f, "/chosen", "bootargs"), "\"quiet\" @board.dts:3");
    check("a pattern", std::string(dt_fits("st,stm32h7-pinctrl", "st,stm32*-pinctrl") ? "yes" : "no") + (dt_fits("st,stm32h7", "st,stm32*-pinctrl") ? "yes" : "no"), "yesno");
}

struct Read {
    DtLoaded tree;
    DtPins pins, before;
};
static DtPins pins_of(const DtTree& t, const std::vector<DtPinRule>& own = {}) {
    std::vector<const DtPinRule*> rules;
    for (const DtPinRule& r : own) rules.push_back(&r);
    for (const DtPinRule& r : dt_pin_rules()) rules.push_back(&r);
    std::map<int, std::vector<std::string>> files;
    return dt_pins(t, rules, [&](int f) -> const std::vector<std::string>* {
        const auto [it, fresh] = files.try_emplace(f);
        std::string text;
        if (fresh && fs_read(t.files[static_cast<size_t>(f)], &text))
            for (const std::string_view l : str_split(text, '\n')) it->second.emplace_back(l);
        return &it->second;
    });
}
static Read load(const DtSource& s) {
    Read r{dt_load(s, {}), {}, {}};
    if (!r.tree.ok) std::printf("FAIL: %s: %s\n", s.name.c_str(), r.tree.why.c_str()), ++failed;
    r.pins = pins_of(r.tree.tree);
    if (!r.tree.board.nodes.empty()) r.before = pins_of(r.tree.board);
    return r;
}
static std::string uses(const DtTree& t, const DtPins& p) {
    std::string s;
    for (const DtPinUse& u : p.uses) s += (s.empty() ? "" : "|") + u.name + " " + t.title(u.node) + (u.signal.empty() ? "" : " " + u.signal);
    return s;
}
static std::string clashes(const DtTree& t, const DtPins& p) {
    std::string s;
    for (const DtClash& c : p.clashes) s += (s.empty() ? "" : "|") + std::string(path_base(t.files[static_cast<size_t>(c.at.file)])) + ":" + std::to_string(c.at.line) + ": " + c.message;
    return s;
}
static std::string pins_text(const Read& r, const DtBoard* board) {
    ChipText x;
    std::vector<DtRow> rows;
    const bool over = !r.tree.board.nodes.empty();
    dt_pins_text(&x, &rows, r.tree.tree, r.pins, over ? &r.tree.board : nullptr, over ? &r.before : nullptr, board, {"board", {}, r.pins.clashes.size(), 0});
    if (rows.size() != x.rows.size()) std::printf("FAIL: %zu rows of pins for %zu lines\n", rows.size(), x.rows.size()), ++failed;
    return x.text;
}
static std::string tree_text(const DtTree& t, const DtShow& show, std::vector<DtRow>* rows) {
    rows->clear();
    ChipText x;
    dt_tree_text(&x, rows, t, {"board", {}, 0, 0}, show);
    if (rows->size() != x.rows.size()) std::printf("FAIL: %zu rows of the tree for %zu lines\n", rows->size(), x.rows.size()), ++failed;
    return x.text;
}

// A Zephyr board whose application's overlay moves its UART onto the I2C's pins.
static void zephyr(const std::string& in) {
    const std::string board = in + "/zephyr/boards/acme/plank/plank.dts", overlay = in + "/app/app.overlay";
    DtSource s = dt_source_of(board);
    check("a board is no overlay", s.overlay ? "overlay" : "board", "board");
    check("an overlay is one", dt_source_of(overlay).overlay ? "overlay" : "board", "overlay");
    const Read alone = load(s);
    check("the board has nothing wrong", problems(alone.tree.tree), "");
    check("its pins", uses(alone.tree.tree, alone.pins), "PA9 usart1 USART1_TX|PA10 usart1 USART1_RX|PB6 i2c1 I2C1_SCL|PB7 i2c1 I2C1_SDA|PC13 status_led status_led");
    check("none twice", clashes(alone.tree.tree, alone.pins), "");

    s.files.push_back(overlay);
    const Read over = load(s);
    check("the UART's new pins", uses(over.tree.tree, over.pins), "PB6 usart1 USART1_TX|PB6 i2c1 I2C1_SCL|PB7 usart1 USART1_RX|PB7 i2c1 I2C1_SDA|PC13 status_led status_led");
    check("taken twice, at the overlay's line", clashes(over.tree.tree, over.pins),
          "app.overlay:3: PB6 is used twice: by usart1 (USART1_TX), and by i2c1 (I2C1_SCL) (plank.dts:30)|app.overlay:3: PB7 is used twice: by usart1 (USART1_RX), and by i2c1 (I2C1_SDA) (plank.dts:30)");
    const std::string text = pins_text(over, nullptr);
    has("what it was before", text, "USART1_TX, was PA9");
    has("the pins it left", text, "Free since the overlays: PA9 (was usart1 USART1_TX's), PA10 (was usart1 USART1_RX's)");

    std::vector<DtRow> rows;
    const std::string tree = tree_text(over.tree.tree, {}, &rows);
    has("the file that set it", tree, "current-speed = <921600>;");
    has("and what it was", tree, "app.overlay:4  was <115200> (plank.dts:25)");
    has("only the overlay's", tree_text(over.tree.tree, {.overlays = true, .on = false}, &rows), "pinctrl-0 = <&usart1_tx_pb6 &usart1_rx_pb7>;");
    if (tree_text(over.tree.tree, {.overlays = true, .on = false}, &rows).contains("Plank")) std::printf("FAIL: the board's own is shown among the overlay's\n"), ++failed;
    const auto file = std::ranges::find(over.tree.tree.files, overlay);
    const i64 row = dt_row_at(rows, static_cast<int>(file - over.tree.tree.files.begin()), 4);
    check("the row of the overlay's line", row < 0 ? "none" : rows[static_cast<size_t>(row)].prop, "current-speed");

    // Against a schematic: the chip found by its pins, its nets' names.
    KicadDesign d;
    d.parts = {{"U1", "STM32F103C8Tx", "", "", "/"}, {"U2", "BME280", "", "", "/"}, {"J1", "Conn", "", "", "/"}};
    const auto pin = [](const char* n, const char* name) { return KicadNode{"U1", n, name, "bidirectional"}; };
    d.nets = {{"/SCL", {pin("42", "PB6"), {"U2", "4", "SCK", "input"}}},
              {"/SCL2", {pin("43", "PB7"), {"U2", "3", "SDI", "bidirectional"}}},
              {"/CONSOLE_TX", {pin("30", "PA9"), {"J1", "1", "", "passive"}}},
              {"GND", {pin("2", "PC13"), {"U2", "1", "GND", "power_in"}}},
              {"unconnected-(U1-PA10-Pad31)", {pin("31", "PA10")}}};
    DtBoard b = dt_board(alone.tree.tree, alone.pins, d);
    b.schematic = "plank.kicad_sch";
    std::string wires;
    for (size_t i = 0; i < b.uses.size(); ++i) wires += (i ? "|" : "") + alone.pins.uses[i].name + " " + std::to_string(b.uses[i].severity) + " " + b.uses[i].note;
    check("the schematic's chip", b.ref, "U1");
    check("against the schematic", wires, "PA9 0 |PA10 2 connected to nothing in the schematic|PB6 0 |PB7 2 SDA and SCL crossed?|PC13 2 tied to GND in the schematic");
    has("said beside the pins", pins_text(alone, &b), "SDA and SCL crossed?");
    const DtBoard moved = dt_board(over.tree.tree, over.pins, d);
    check("a pin wired and not used", moved.free.empty() ? "" : moved.free[0].pin + " " + moved.free[0].wire.net, "PA9 /CONSOLE_TX");
}

// A board as the kernel has them, its overlay, and it compiled.
static void linux_tree(const std::string& in) {
    const std::string dir = in + "/linux/arch/arm64/boot/dts/acme", overlay = dir + "/acme-raft-camera.dtso";
    std::string why;
    const std::vector<DtSource> found = dt_sources({in + "/linux", dir + "/acme-raft.dts"}, {}, &why);
    check("the board in front", found.empty() ? why : found[0].name, "acme-raft.dts");
    if (found.empty()) return;
    const Read r = load(found[0]);
    check("the kernel's headers are found", problems(r.tree.tree), "");
    check("its pins", uses(r.tree.tree, r.pins), "GPIO0_B5 led_work led_work|GPIO4_C3 uart2 UART2_XFER|GPIO4_C4 uart2 UART2_XFER");
    const std::vector<DtSource> shared = dt_sources({in + "/linux", dir + "/acme-soc.dtsi"}, {}, &why);
    check("the boards of a shared file", shared.empty() ? why : shared[0].files[0], dir + "/acme-raft.dts");
    const std::vector<std::string> boards = dt_boards_for(overlay, in);
    check("an overlay's board", boards.empty() ? "" : boards[0], dir + "/acme-raft.dts");
    check("the overlays of a board", joined(dt_overlays_near(found[0], "")), overlay);
    DtSource with = found[0];
    with.files.push_back(overlay);
    const Read o = load(with);
    check("a clash of two GPIOs", clashes(o.tree.tree, o.pins), "acme-raft-camera.dtso:12: GPIO0_B5 is used twice: by camera@3c's reset-gpios, and by led_work's gpios (acme-raft.dts:12)");

    if (pins_text(o, nullptr).contains(", was")) std::printf("FAIL: a pin that stayed where it was is said to have moved\n"), ++failed;

    const std::vector<DtSource> blob = dt_sources({"", in + "/acme-raft.dtb"}, {}, &why);
    check("a compiled tree", blob.empty() ? why : blob[0].kind, "compiled tree");
    if (blob.empty()) return;
    const Read c = load(blob[0]);
    check("the same pins, compiled", uses(c.tree.tree, c.pins), uses(r.tree.tree, r.pins));
    check("its labels", c.tree.tree.title(c.tree.tree.find("/soc/serial@ff1a0000")), "uart2");
    DtTree none;
    check("not a compiled tree", dt_read_blob("hello, world, this is no devicetree", &none, &why) ? "read" : why.empty() ? "no word" : "refused", "refused");
}

// A build's folder, and one that has only what it made.
static void builds(const std::string& in, const std::string& tmp) {
    const std::string app = tmp + "/work/app", build = app + "/build", board = in + "/zephyr/boards/acme/plank/plank.dts";
    std::string why;
    put(build + "/zephyr/keep", "");
    std::string overlay;
    fs_read(in + "/app/app.overlay", &overlay);
    put(app + "/app.overlay", overlay);
    put(build + "/CMakeCache.txt", "BOARD:STRING=plank\nCACHED_BOARD:STRING=plank\nZEPHYR_BASE:PATH=" + in + "/zephyr\nAPPLICATION_SOURCE_DIR:PATH=" + app + "\n");
    const std::string info = "cmake:\n  board:\n    name: 'plank'\n  devicetree:\n    files:\n     - '" + board + "'\n%s    include-dirs:\n     - '" + in + "/zephyr/include'\n     - '" + in + "/zephyr/dts'\n     - '" + in + "/zephyr/dts/common'\n%s  zephyr:\n    version: '4.4.0'\nversion: '0.1.0'\n";
    const auto with = [&](const std::string& files, const std::string& own) {
        std::string s = info;
        s.replace(s.find("%s"), 2, files);
        s.replace(s.find("%s"), 2, own);
        return s;
    };
    put(build + "/build_info.yml", with("     - '" + app + "/app.overlay'\n", "    user-files:\n     - '" + app + "/app.overlay'\n"));
    std::vector<DtSource> found = dt_sources({tmp + "/work", ""}, {}, &why);
    check("a build", found.empty() ? why : found[0].kind + ", " + found[0].name, "Zephyr build, plank (app/build)");
    if (found.empty()) return;
    check("its files", joined(found[0].files), board + "|" + app + "/app.overlay");
    Read r = load(found[0]);
    check("the build's clashes", std::to_string(r.pins.clashes.size()), "2");
    // An overlay the build has not taken in yet.
    put(build + "/build_info.yml", with("", ""));
    found = dt_sources({tmp + "/work", app + "/app.overlay"}, {}, &why);
    check("an overlay made since", found.empty() ? why : joined(found[0].files) + " " + joined(found[0].notes), board + "|" + app + "/app.overlay app.overlay is new: the next build takes it in");
    // A header that is not there: what the preprocessor says, at its line.
    put(app + "/app.overlay", "#include <nothing/here.h>\n&usart1 { status = \"disabled\"; };\n");
    r = load(found[0]);
    has("a missing header", problems(r.tree.tree), "app.overlay:1: ");
    has("a missing header's name", problems(r.tree.tree), "nothing/here.h");
    // Only the tree the build made (Zephyr before 4.0, or no compiler here).
    std::filesystem::remove(build + "/build_info.yml");
    put(build + "/zephyr/zephyr.dts.pre", "# 1 \"" + board + "\"\n/ { model = \"Built\"; };\n");
    found = dt_sources({tmp + "/work", ""}, {}, &why);
    if (found.empty()) return check("a build with no sources said", why, "");
    r = load(found[0]);
    check("as it was built", said(r.tree.tree, "/", "model"), "\"Built\" @plank.dts:1");
    check("which is said", std::to_string(r.tree.notes.size()), "1");

    found = dt_sources({tmp, tmp + "/work/none.c"}, {}, &why);
    check("nothing here", std::to_string(dt_sources({"", ""}, {}, &why).size()) + " " + why, "0 No devicetree here: a Zephyr build folder, a board's .dts and a compiled .dtb are looked for");
}

static std::string one(const std::string& compatible, const std::string& gpio, const std::string& state, const std::string& own = {}) {
    const DtTree t = read("/ { pc: pinctrl { compatible = \"" + compatible + "\"; #pinctrl-cells = <1>; pinctrl-single,register-width = <32>;\n" + gpio + "\nst: state { " + state + " }; };\ndev: device { pinctrl-0 = <&st>; }; };\n");
    std::vector<DtPinRule> rules;
    std::string why;
    if (!own.empty() && !dt_pin_rules_read(own, &rules, &why)) return why;
    const DtPins p = pins_of(t, rules);
    return problems(t) + uses(t, p) + (p.unread.empty() ? "" : " unread: " + joined(p.unread));
}

static void rules() {
    check("STM32 in Zephyr", one("st,stm32-pinctrl", "", "pinmux = <((1 << 9) | (6 << 5) | 7)>;"), "PB6 dev");
    check("STM32 in Linux", one("st,stm32h743-pinctrl", "", "pins1 { pinmux = <0x1607>; };"), "PB6 dev");
    check("i.MX in Linux", one("fsl,imx8mm-iomuxc", "", "fsl,pins = <0x234 0x49c 0x4fc 0 0 0x140>;"), "pad 141 dev");
    check("Rockchip", one("rockchip,rk3399-pinctrl", "", "rockchip,pins = <4 19 1 &pc>;"), "GPIO4_C3 dev");
    check("Raspberry Pi", one("brcm,bcm2711-gpio", "", "brcm,pins = <14 15>; brcm,function = <4>;"), "GPIO14 dev|GPIO15 dev");
    check("one by its pins' names", one("qcom,sdm845-pinctrl", "", "pins = \"gpio4\", \"gpio5\"; function = \"qup9\";"), "GPIO4 dev qup9|GPIO5 dev qup9");
    check("a project's own", one("acme,pins", "", "acme,pins = <0x21 0x32>;", R"({"pins": [{"name": "Acme", "controller": ["acme,pins"], "read": [{"property": "acme,pins", "pin": "c0"}], "named": "X{n / 16}Y{n % 16}"}]})"), "X2Y1 dev|X3Y2 dev");
    has("a mistake in one", one("acme,pins", "", "", R"({"pins": [{"name": "Acme", "controller": ["acme,pins"], "read": [{"property": "p", "pin": "c0 +"}]}]})"), "\"pin\"");
    has("a controller nothing describes", one("nobody,pinctrl", "", "nobody,setting = <0x12345678>;"), "unread: ");
    check("one pin, two spellings", dt_pin_key("PTA05") == dt_pin_key("PA5") && dt_pin_key("P0_06") == dt_pin_key("P0.6") ? "one" : "two", "one");
}

// The function a pin controller's setting chooses, and a pin put on another one.
static void moving() {
    const DtTree t = read("/ { pc: pinctrl { compatible = \"st,stm32-pinctrl\";\n"
                          "gpioa: gpio@40020000 { compatible = \"st,stm32-gpio\"; reg = <0x40020000 0x400>; gpio-controller; #gpio-cells = <2>; ngpios = <4>; };\n"
                          "gpiob: gpio@40020400 { compatible = \"st,stm32-gpio\"; reg = <0x40020400 0x400>; gpio-controller; #gpio-cells = <2>; ngpios = <2>; };\n"
                          "usart1_tx_pa1: usart1_tx_pa1 { pinmux = <((1 << 5) | 7)>; };\n"
                          "/omit-if-no-ref/ usart1_tx_pb1: usart1_tx_pb1 { pinmux = <((1 << 9) | (1 << 5) | 8)>; };\n"
                          "adc_in2_pa2: adc_in2_pa2 { pinmux = <((2 << 5) | 16)>; };\n"
                          "};\n"
                          "usart1: serial { pinctrl-0 = <&usart1_tx_pa1>; };\n"
                          "adc: adc { pinctrl-0 = <&adc_in2_pa2>; };\n"
                          "leds { compatible = \"gpio-leds\"; led: led_0 { gpios = <&gpioa 3 1>; }; };\n"
                          "};\n");
    std::vector<const DtPinRule*> rules;
    for (const DtPinRule& r : dt_pin_rules()) rules.push_back(&r);
    const DtPins p = pins_of(t, {});
    check("read", problems(t), "");
    const auto use = [&](const std::string& key) { return static_cast<size_t>(std::ranges::find(p.uses, key, &DtPinUse::key) - p.uses.begin()); };
    const size_t tx = use("PA1"), adc = use("PA2"), led = use("PA3");
    if (std::max({tx, adc, led}) >= p.uses.size()) return check("the pins", uses(t, p), "PA1, PA2 and PA3");
    check("its function", std::to_string(p.uses[tx].function) + (p.uses[tx].analog ? " analog" : "") + " " + std::to_string(p.uses[adc].function) + (p.uses[adc].analog ? " analog" : ""), "7 -1 analog");
    std::string all;
    for (const DtGpioPin& g : dt_gpio_pins(t, rules)) all += g.name + " ";
    check("the chip's GPIOs", all, "PA0 PA1 PA2 PA3 PB0 PB1 ");

    const auto choices = [](const DtPinMove& m) {
        std::string s = m.why;
        for (const DtPinChoice& c : m.choices) s += c.pin + "=" + c.ref + (c.number.empty() ? "" : " " + c.number) + (c.used.empty() ? "" : " (" + c.used + ")") + "|";
        return s;
    };
    const DtPinMove mux = dt_pin_move(t, rules, p, tx);
    check("another state of the signal", choices(mux), "PB1=usart1_tx_pb1|");
    if (mux.choices.size() == 1) {
        check("written", dt_move_line("usart1: serial { pinctrl-0 = <&usart1_tx_pa1>; };", mux, mux.choices[0]), "usart1: serial { pinctrl-0 = <&usart1_tx_pb1>; };");
        check("a longer name is another", dt_move_line("pinctrl-0 = <&usart1_tx_pa10 &usart1_tx_pa1>;", mux, mux.choices[0]), "pinctrl-0 = <&usart1_tx_pa10 &usart1_tx_pb1>;");
        check("not on the line any more", dt_move_line("status = \"okay\";", mux, mux.choices[0]), "");
        check("in an overlay", dt_move_overlay(t, mux, mux.choices[0]), "&usart1 {\n\tpinctrl-0 = <&usart1_tx_pb1>;\n};\n");
    }
    has("a signal with one pin", choices(dt_pin_move(t, rules, p, adc)), "no other pin for");
    const DtPinMove io = dt_pin_move(t, rules, p, led);
    check("a GPIO goes to any", choices(io), "PA0=gpioa 0|PA1=gpioa 1 (usart1 USART1_TX)|PA2=gpioa 2 (adc ADC_IN2)|PB0=gpiob 0|PB1=gpiob 1|");
    if (io.choices.size() == 5) {
        check("its number too", dt_move_line("\tgpios = <&gpioa 3 GPIO_ACTIVE_LOW>;", io, io.choices[3]), "\tgpios = <&gpiob 0 GPIO_ACTIVE_LOW>;");
        check("a number in brackets", dt_move_line("gpios = <&gpioa (1 + 2) 1>;", io, io.choices[0]), "gpios = <&gpioa 0 1>;");
        check("its flags are kept", dt_move_overlay(t, io, io.choices[3]), "&led {\n\tgpios = <&gpiob 0 1>;\n};\n");
    }
}

int main(int argc, char** argv) {
    if (argc < 2) return std::puts("usage: dtread_test tests/devicetree"), 2;
    const char* const t = std::getenv("TMPDIR");
    std::string tmp = std::string(t && *t ? t : "/tmp") + "/blit-dtread-XXXXXX";
    if (!::mkdtemp(tmp.data())) return std::perror("mkdtemp"), 2;
    reader();
    zephyr(argv[1]);
    linux_tree(argv[1]);
    builds(argv[1], tmp);
    rules();
    moving();
    std::filesystem::remove_all(tmp);
    if (!failed) std::puts("dtread: all passed");
    return failed ? 1 : 0;
}

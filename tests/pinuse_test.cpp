// What each pin is for, in one list (pinuse.hpp, pinproject.hpp,
// pinlist.hpp): a CubeMX project's names and a Zephyr build's beside the
// modes a board's GPIO registers say, a pin in another mode marked; the
// names in the sources and an FPGA's constraints on the same pins; what is
// said where a part cannot be read; the list as a tab's text.
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "chipviews.hpp"
#include "embcheck.hpp"
#include "fsio.hpp"
#include "ioc.hpp"
#include "pinlist.hpp"
#include "pinproject.hpp"
#include "pinuse.hpp"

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
static void put(const std::string& path, const std::string& text) {
    std::string err;
    if (!fs_mkdirs(path.substr(0, path.rfind('/')), &err) || !fs_write(path, text, &err)) std::printf("FAIL: writing %s: %s\n", path.c_str(), err.c_str()), ++failed;
}
static std::string joined(const std::vector<std::string>& v) {
    std::string s;
    for (const std::string& x : v) s += (s.empty() ? "" : "|") + x;
    return s;
}

// "PA5 LED GPIO_Output blinky.ioc:7" of a pin, and "; wrong: an output" where it is in another mode.
static std::string said(const PinList& l, const std::string& pin, bool fpga = false) {
    const ChipPin* p = l.find(pin, fpga);
    if (!p) return "not there";
    std::string s = p->name + " " + p->names() + " " + p->signals();
    if (const PinUse* u = p->set()) s += " " + u->file.substr(u->file.rfind('/') + 1) + ":" + std::to_string(u->line);
    if (p->disagrees()) s += "; wrong: " + p->wanted();
    return s;
}
static std::string text_of(const PinList& l, const PinListHead& head, std::vector<PinListRow>* rows) {
    ChipText t;
    rows->clear();
    pin_list_text(&t, rows, l, head);
    return t.text;
}
static std::string line_with(const std::string& text, const std::string& what) {
    const size_t at = text.find(what);
    if (at == std::string::npos) return "no line with " + what;
    const size_t from = text.rfind('\n', at) + 1;
    return text.substr(from, text.find('\n', at) - from);
}

static constexpr const char* kIoc =
    "#MicroXplorer Configuration settings - do not modify\n"
    "Mcu.Name=STM32F411C(C-E)Ux\n"
    "Mcu.Package=UFQFPN48\n"
    "Mcu.Pin0=PC13-ANTI_TAMP\nMcu.Pin1=PA0-WKUP\nMcu.Pin2=PA2\nMcu.Pin3=PA5\nMcu.Pin4=PA1\nMcu.Pin5=VP_SYS_VS_Systick\nMcu.PinsNb=6\n"
    "Mcu.UserName=STM32F411CEUx\n"
    "PC13-ANTI_TAMP.GPIOParameters=GPIO_Label\n"
    "PC13-ANTI_TAMP.GPIO_Label=LED\n"
    "PC13-ANTI_TAMP.Signal=GPIO_Output\n"
    "PA0-WKUP.GPIOParameters=GPIO_Label\n"
    "PA0-WKUP.GPIO_Label=BUTTON\n"
    "PA0-WKUP.Signal=GPIO_Input\n"
    "PA1.Signal=ADCx_IN1\n"
    "PA2.Signal=USART2_TX\n"
    "PA5.Signal=GPIO_Output\n"
    "VP_SYS_VS_Systick.Signal=SYS_VS_Systick\n";

// PA0 an input, PA1 analog, PA2 AF7, PA5 an input (the project says an output).
static GpioRegs port_a() {
    GpioRegs g;
    g.moder = (3u << 2) | (2u << 4), g.afrl = 7u << 8, g.idr = 1u;
    return g;
}

static void modes() {
    std::string s;
    for (const char* x : {"GPIO_Output", "GPIO_Input", "GPXTI13", "GPIO_Analog", "ADC1_IN5", "ADCx_IN1", "DAC1_OUT1", "USART2_TX", "S_TIM2_CH1", "SYS_JTMS-SWDIO", "RCC_OSC_IN", "RCC_MCO_1", "USB_DM", "SYS_WKUP1", ""}) s += std::to_string(static_cast<int>(pin_signal_mode(x)));
    check("the mode each signal takes", s, "211555544404000");
}

static void cubemx(const std::string& root) {
    put(root + "/board.ioc", kIoc);
    put(root + "/Core/Inc/main.h", "#define LED_Pin GPIO_PIN_13\n#define LED_GPIO_Port GPIOC\n#define RELAY_Pin GPIO_PIN_7\n#define RELAY_GPIO_Port GPIOB\n");
    PinProject p = pin_project({root, {}, {}}, {});
    check("read from", joined(p.from), "board.ioc|main.h");
    check("with nothing to say", joined(p.notes), "");
    check("a pin both name, once", said(p.list, "PC13"), "PC13 LED GPIO_Output board.ioc:14");
    check("by any spelling", said(p.list, "PTC13").substr(0, 4), "PC13");
    check("one with no label", said(p.list, "PA2"), "PA2  USART2_TX board.ioc:19");
    check("one only the sources name", said(p.list, "PB7"), "PB7 RELAY  main.h:3");
    check("how many", std::to_string(p.list.named()) + " " + std::to_string(p.list.disagreeing()), "6 0");

    pins_live(&p.list, 'A', port_a());
    GpioRegs off;
    off.moder = off.otyper = off.ospeedr = off.pupdr = off.idr = off.odr = off.afrl = off.afrh = 0xabffffff;
    pins_live(&p.list, 'C', off);
    p.list.sort();
    check("the button is an input", said(p.list, "PA0"), "PA0 BUTTON GPIO_Input board.ioc:17");
    check("a shared ADC pin is analog", said(p.list, "PA1"), "PA1  ADCx_IN1 board.ioc:18");
    check("the one that disagrees", said(p.list, "PA5"), "PA5  GPIO_Output board.ioc:20; wrong: an output");
    check("only that one", std::to_string(p.list.disagreeing()), "1");
    check("a port that is off marks nothing", p.list.find("PC13")->live ? "read" : "not read", "not read");

    std::vector<PinListRow> rows;
    const std::string t = text_of(p.list, {p.from, {}, true, false}, &rows);
    has("the heading", t, "GPIO pins \xC2\xB7 board.ioc \xC2\xB7 main.h \xC2\xB7 6 pins are used \xC2\xB7 modes at the last stop\n1 pin is not in the mode it is set to\n");
    const std::string wrong = line_with(t, "  PA5 ");
    has("its signal and live mode together", wrong, "GPIO_Output  input  in 0");
    has("marked", wrong, "\xE2\x9C\x97 set to be an output  board.ioc:20");
    has("a name and a live mode together", line_with(t, "BUTTON"), "GPIO_Input   input  in 1");
    check("no mark on one that agrees", line_with(t, "BUTTON").contains("\xE2\x9C\x97") ? "marked" : "none", "none");
    has("a port whose clock is off", t, "Port C  its clock is off");
    size_t lines = 0;
    std::string at;
    for (size_t i = 0, line = 0; i < t.size(); ++i) {
        if (i == t.find("  PA5 ")) at = rows[line].pin;
        line += t[i] == '\n', lines += t[i] == '\n';
    }
    check("a row a line", std::to_string(rows.size()), std::to_string(lines));
    check("the row's pin", at, "PA5");

    // A project that cannot be read: said, with what the sources name still there.
    put(root + "/board.ioc", "not one\n");
    p = pin_project({root, {}, {}}, {});
    has("one that cannot be read is said", joined(p.notes), "board.ioc: not an STM32CubeMX project");
    check("and the rest is there", said(p.list, "PB7"), "PB7 RELAY  main.h:3");
    check("a saved file it is made of", std::string(p.made_of(root + "/board.ioc") ? "yes" : "no") + (p.made_of(root + "/notes.md") ? "yes" : "no"), "yesno");
}

// A Zephyr build as its build folder says it, of an STM32 as Zephyr writes one.
static void zephyr(const std::string& root) {
    const std::string z = root + "/zephyr-tree", app = root + "/app", board = z + "/boards/acme/wren/wren.dts";
    put(board, R"(/dts-v1/;
/ {
	soc {
		pinctrl: pin-controller@40020000 {
			compatible = "st,stm32-pinctrl";
			gpioa: gpio@40020000 { compatible = "st,stm32-gpio"; reg = <0x40020000 0x400>; gpio-controller; #gpio-cells = <2>; };
			gpiob: gpio@40020400 { compatible = "st,stm32-gpio"; reg = <0x40020400 0x400>; gpio-controller; #gpio-cells = <2>; };
			usart2_tx_pa2: usart2_tx_pa2 { pinmux = <((0 << 9) | (2 << 5) | 7)>; };
			usart2_rx_pa3: usart2_rx_pa3 { pinmux = <((0 << 9) | (3 << 5) | 7)>; };
			adc1_in1_pa1: adc1_in1_pa1 { pinmux = <((0 << 9) | (1 << 5) | 16)>; };
		};
		usart2: serial@40004400 { pinctrl-0 = <&usart2_tx_pa2 &usart2_rx_pa3>; pinctrl-names = "default"; };
		adc1: adc@40012000 { pinctrl-0 = <&adc1_in1_pa1>; pinctrl-names = "default"; };
	};
	leds { compatible = "gpio-leds"; green: led_0 { gpios = <&gpioa 5 0>; }; };
	gpio_keys { compatible = "gpio-keys"; user: button_0 { gpios = <&gpioa 0 1>; }; };
};
)");
    put(app + "/CMakeLists.txt", "find_package(Zephyr)\n");
    put(app + "/build/CMakeCache.txt", "BOARD:STRING=wren\nZEPHYR_BASE:PATH=" + z + "\nAPPLICATION_SOURCE_DIR:PATH=" + app + "\nCMAKE_HOME_DIRECTORY:INTERNAL=" + app + "\n");
    put(app + "/build/build_info.yml", "cmake:\n  devicetree:\n    files:\n     - '" + board + "'\n    include-dirs:\n     - '" + z + "/include'\n");
    PinProject p = pin_project({root, {}, {}}, {});
    check("a build's devicetree", joined(p.from) + joined(p.notes), "wren (app/build)");
    check("an LED", said(p.list, "PA5"), "PA5 green gpios wren.dts:15");
    check("a serial port's pin", said(p.list, "PA2"), "PA2 usart2 USART2_TX wren.dts:8");
    // (PA0 an input, PA1 analog, PA2 AF7, PA3 left an input, PA5 an input.)
    pins_live(&p.list, 'A', port_a());
    p.list.sort();
    std::string wrong;
    for (const ChipPin& x : p.list.pins)
        if (x.disagrees()) wrong += x.name + " " + x.names() + ": " + x.wanted() + "|";
    check("those whose mode disagrees", wrong, "PA3 usart2: AF7|PA5 green: an output|");
    std::vector<PinListRow> rows;
    const std::string t = text_of(p.list, {p.from, {}, true, false}, &rows);
    has("the name and the live mode together", line_with(t, "  PA2 "), "usart2  USART2_TX  AF7 push-pull, low speed");
    has("the LED marked", line_with(t, "  PA5 "), "\xE2\x9C\x97 set to be an output");
    check("the overlay it may have", p.source.app_overlay, app + "/app.overlay");

    // Two boards' sources and no build: none is taken for the other.
    std::filesystem::remove_all(app + "/build");
    put(root + "/a.dts", "/dts-v1/;\n/ { };\n"), put(root + "/b.dts", "/dts-v1/;\n/ { };\n");
    has("more than one", joined(pin_project({root, {}, {}}, {}).notes), "devicetrees are here");
}

static void constraints(const std::string& root) {
    put(root + "/top.xdc", "set_property PACKAGE_PIN W5 [get_ports clk]\nset_property IOSTANDARD LVCMOS33 [get_ports clk]\nset_property PACKAGE_PIN PA5 [get_ports {led[0]}]\n");
    put(root + "/main.c", "#define LED_PIN PA5\n");
    const PinProject p = pin_project({root, {}, {}}, {});
    check("a ball", said(p.list, "W5", true), "W5 clk LVCMOS33 top.xdc:1");
    check("an FPGA's ball is not a chip's pin", said(p.list, "W5"), "not there");
    check("of one name, apart", p.list.find("PA5", true) ? p.list.find("PA5", true)->names() : "none", "led[0]");
    std::vector<PinListRow> rows;
    has("a heading of its own", text_of(p.list, {p.from, {}, false, false}, &rows), "\nThe FPGA's\n");
}

static void nothing(const std::string& root) {
    put(root + "/readme.txt", "x\n");
    const PinProject p = pin_project({root, {}, {}}, {});
    std::vector<PinListRow> rows;
    has("nothing says it", text_of(p.list, {p.from, {"No board is stopped"}, false, false}, &rows), "Nothing here says what a pin is for");
    has("no folder", joined(pin_project({}, {}).from), "");
}

int main() {
    const char* const t = std::getenv("TMPDIR");
    std::string tmp = std::string(t && *t ? t : "/tmp") + "/blit-pinuse-XXXXXX";
    if (!::mkdtemp(tmp.data())) return std::perror("mkdtemp"), 2;
    modes();
    cubemx(tmp + "/cube");
    zephyr(tmp + "/zephyr");
    constraints(tmp + "/fpga");
    nothing(tmp + "/none");
    std::filesystem::remove_all(tmp);
    if (!failed) std::puts("pinuse: all passed");
    return failed ? 1 : 0;
}

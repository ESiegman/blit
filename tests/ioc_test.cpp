// An STM32CubeMX project (ioc.hpp): a .ioc read, its pins and clocks; a
// pin assigned, labelled and freed, the file written back with the rest
// as it was; ST's pin data read and laid out as the package is.
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "ioc.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string slurp(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "tests/stm32";
    const std::string text = slurp(dir + "/blinky.ioc");
    Ioc ioc;
    std::string why;
    check("read", ioc.read(text, &why) ? "ok" : why, "ok");
    check("mcu", ioc.mcu() + " " + ioc.part() + " " + ioc.package(), "STM32F103C(8-B)Tx STM32F103C8Tx LQFP48");
    check("an escaped value", ioc.value("ProjectManager.ToolChainLocation"), "C:\\Users\\me\\tools");
    std::string pins;
    for (const IocPin& p : ioc.pins()) pins += p.name + "=" + p.signal + (p.label.empty() ? "" : "(" + p.label + ")") + (p.virt ? "~" : "") + " ";
    check("pins", pins, "PC13-TAMPER-RTC=GPIO_Output(LED) PD0-OSC_IN=RCC_OSC_IN PD1-OSC_OUT=RCC_OSC_OUT PA2=USART2_TX PA3=USART2_RX PA13=SYS_JTMS-SWDIO PA14=SYS_JTCK-SWCLK VP_SYS_VS_Systick=SYS_VS_Systick~ ");
    std::string ips;
    for (const std::string& s : ioc.peripherals()) ips += s + " ";
    check("peripherals", ips, "NVIC RCC SYS USART2 ");
    std::string clocks;
    for (const IocClock& c : ioc.clocks()) clocks += c.name + " " + hz_words(c.hz) + ", ";
    check("clocks", clocks,
          "AHB 72 MHz, APB1Tim 72 MHz, APB2 72 MHz, FCLKCortex 72 MHz, HCLK 72 MHz, PLLCLK 72 MHz, SYSCLK 72 MHz, ADC 36 MHz, APB1 36 MHz, PLLMCO 36 MHz, HSE 8 MHz, HSI 8 MHz, LSI 40 kHz, ");
    std::string settings;
    for (const auto& [k, v] : ioc.clock_settings()) settings += k + "=" + v + " ";
    check("clock settings", settings, "APB1CLKDivider=RCC_HCLK_DIV2 PLLMUL=RCC_PLL_MUL9 PLLSourceVirtual=RCC_PLLSOURCE_HSE SYSCLKSource=RCC_SYSCLKSOURCE_PLLCLK ");
    check("hz words", hz_words(32768) + " " + hz_words(16e6) + " " + hz_words(0) + " " + hz_words(1.5e6), "32.768 kHz 16 MHz 0 Hz 1.5 MHz");
    check("written back unchanged", ioc.write(), text);

    // Each setting's line, and how many pins are assigned: the same with the package known or not.
    const auto line = [&](const std::string& key) {
        std::istringstream in(text);
        std::string l;
        for (u32 n = 1; std::getline(in, l); ++n)
            if (l.starts_with(key + "=")) return n;
        return 0u;
    };
    check("a pin's line", std::to_string(ioc.line_of("PA2.Signal")), std::to_string(line("PA2.Signal")));
    check("and there is one", line("PA2.Signal") > 1 ? "yes" : "no", "yes");
    check("no line", std::to_string(ioc.line_of("PB9.Signal")), "0");
    check("counted with no pin data", ioc_count_words(ioc_count(ioc, nullptr)), "7 pins assigned");
    McuPins part;
    part.read(R"(<Mcu Package="LQFP48" RefName="X"><Pin Name="VDD" Position="1" Type="Power"/><Pin Name="PC13-TAMPER-RTC" Position="2" Type="I/O"/><Pin Name="PA2" Position="3" Type="I/O"/><Pin Name="PA5" Position="4" Type="I/O"/></Mcu>)", &why);
    check("counted by the package", ioc_count_words(ioc_count(ioc, &part)), "2 of 3 I/O pins assigned");
    check("a pin's own name", ioc_port_pin("PC14-OSC32_IN") + " " + ioc_port_pin("PA5") + " [" + ioc_port_pin("VDD") + "]", "PC14 PA5 []");

    // A pin assigned and labelled; one freed.
    check("GPIO: no peripheral to enable", ioc.assign("PA5", "GPIO_Output"), "");
    ioc.label("PA5", "LD2");
    ioc.assign("PA3", "");
    ioc.label("PC13-TAMPER-RTC", "");
    Ioc again;
    again.read(ioc.write(), &why);
    pins.clear();
    for (const IocPin& p : again.pins()) pins += p.name + "=" + p.signal + (p.label.empty() ? "" : "(" + p.label + ")") + " ";
    check("after", pins, "PC13-TAMPER-RTC=GPIO_Output PD0-OSC_IN=RCC_OSC_IN PD1-OSC_OUT=RCC_OSC_OUT PA2=USART2_TX PA13=SYS_JTMS-SWDIO PA14=SYS_JTCK-SWCLK VP_SYS_VS_Systick=SYS_VS_Systick PA5=GPIO_Output(LD2) ");
    const std::string w = ioc.write();
    auto has = [&](const std::string& s) { return w.find(s) != std::string::npos ? "yes" : "no"; };
    check("PA5's keys, sorted in", std::string(has("PA3.Signal")) + has("PA2.Signal=USART2_TX\nPA5.GPIOParameters=GPIO_Label\nPA5.GPIO_Label=LD2\nPA5.Locked=true\nPA5.Signal=GPIO_Output\nPC13") +
                                       has("Mcu.PinsNb=8\n") + has("PC13-TAMPER-RTC.GPIOParameters") + has("PC13-TAMPER-RTC.Locked=true\nPC13-TAMPER-RTC.Signal=GPIO_Output\n"),
          "noyesyesnoyes");
    // A peripheral's signal: one the project enables, and one it does not;
    // a shared signal's SH keys gone with the pin freed.
    {
        Ioc more;
        more.read(text + "SH.S_TIM2_CH1.0=TIM2_CH1,PWM Generation1 CH1\nSH.S_TIM2_CH1.ConfNb=1\n", &why);
        check("USART2 is enabled", more.assign("PA2", "USART2_TX"), "");
        check("USART1 is not", more.assign("PA9", "USART1_TX"), "USART1");
        check("a shared one's peripheral", more.assign("PA0-WKUP", "S_TIM2_CH1"), "TIM2");
        more.assign("PA0-WKUP", "");
        check("its SH keys gone with it", more.write().find("SH.S_TIM2_CH1") == std::string::npos ? "yes" : "no", "yes");
    }
    check("the rest as it was", has("ProjectManager.ToolChainLocation=C\\:\\\\Users\\\\me\\\\tools\n"), "yes");

    // ST's pin data, laid out.
    McuPins m;
    check("pin data", m.read(slurp(dir + "/STM32F103C(8-B)Tx.xml"), &why) ? m.ref + " " + m.package + " " + std::to_string(m.pins.size()) : why, "STM32F103C(8-B)Tx LQFP48 48");
    const McuPin* pa2 = m.find("PA2");
    std::string sigs;
    for (const std::string& s : pa2 ? pa2->signals : std::vector<std::string>{}) sigs += s + " ";
    check("a pin's signals", sigs, "ADC1_IN2 TIM2_CH3 USART2_TX GPIO ");
    const PackageLayout L = package_layout(m);
    char b[160];
    auto at = [&](u32 i) {
        const PinPlace& p = L.places[i];
        std::snprintf(b, sizeof b, "%s %u %.1f,%.1f", m.pins[p.pin].name.c_str(), p.side, p.x, p.y);
        return std::string(b);
    };
    check("quad", std::to_string(L.kind) + " " + std::to_string(static_cast<int>(L.w)) + " " + std::to_string(L.places.size()), "0 14 48");
    check("pin 1, top of the left side", at(0), "VBAT 0 -1.5,1.1");
    check("pin 12, bottom of the left side", at(11), "PA2 0 -1.5,12.1");
    check("pin 13, the bottom's first", at(12), "PA3 1 1.1,14.0");
    check("pin 25, the right side's bottom", at(24), "PB12 2 14.0,12.1");
    check("pin 37, the top's right end", at(36), "PA14 3 12.1,-1.5");
    check("pin 48, the top's left end", at(47), "VDD 3 1.1,-1.5");
    // A BGA's balls on its grid.
    McuPins g;
    g.read(R"(<Mcu Package="UFBGA64" RefName="X"><Pin Name="PA0" Position="A1" Type="I/O"/><Pin Name="PB0" Position="H8" Type="I/O"/><Pin Name="VDD" Position="J2" Type="Power"/></Mcu>)", &why);
    const PackageLayout G = package_layout(g);
    check("grid", std::to_string(G.kind) + " " + std::to_string(static_cast<int>(G.w)) + "x" + std::to_string(static_cast<int>(G.h)), "2 8x9");
    // A large package's: row by row, the two-letter rows after the others.
    std::vector<std::string> balls = {"AB2", "B1", "AA10", "AB1", "A2", "AA1", "A10", "AA2"};
    std::ranges::stable_sort(balls, pin_before);
    std::string in_order;
    for (const std::string& s : balls) in_order += s + " ";
    check("balls row by row", in_order, "A2 A10 B1 AA1 AA2 AA10 AB1 AB2 ");
    check("a quad's pins by number", std::string(pin_before("9", "10") ? "yes" : "no") + (pin_before("10", "9") ? " yes" : " no"), "yes no");
    // A TSSOP's two sides.
    McuPins d;
    d.read(R"(<Mcu Package="TSSOP20" RefName="Y"><Pin Name="A" Position="1" Type="I/O"/><Pin Name="B" Position="10" Type="I/O"/><Pin Name="C" Position="11" Type="I/O"/><Pin Name="D" Position="20" Type="I/O"/></Mcu>)", &why);
    const PackageLayout D = package_layout(d);
    std::string sides;
    for (const PinPlace& p : D.places) {
        std::snprintf(b, sizeof b, "%u:%.1f ", p.side, p.y);
        sides += b;
    }
    check("dual", sides, "0:0.6 0:9.6 2:9.6 2:0.6 ");
    check("not an ioc", ioc.read("hello=1\n", &why) ? "ok" : why, "not an STM32CubeMX project (no Mcu.Name)");
    // Its clocks: the RCC lines, by key.
    std::string rcc;
    for (const auto& [k, v] : ioc_rcc_read("Mcu.Name=X\r\nRCC.SYSCLKFreq_VALUE=72000000\r\nRCC.HSE_VALUE=8000000\nRCC.Broken\nPA5.Signal=GPIO\n")) rcc += k + "=" + v + " ";
    check("clocks", rcc, "HSE_VALUE=8000000 SYSCLKFreq_VALUE=72000000 ");

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("ioc: all passed\n");
    return failed ? 1 : 0;
}

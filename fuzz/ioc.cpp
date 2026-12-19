// libFuzzer: STM32CubeMX (ioc.hpp): a project's .ioc, read, its pins,
// clocks and settings, a pin changed and the file written again; and an MCU's
// pin data (ST's XML), laid out as its package is.
#include <cstdint>
#include <string>

#include "ioc.hpp"
#include "split.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    const std::string_view in = fuzz::bytes(data, size);
    blit::Ioc ioc;
    std::string why;
    if (ioc.read(in, &why)) {
        (void)ioc.part(), (void)ioc.peripherals(), (void)ioc.clocks(), (void)ioc.clock_settings();
        for (const blit::IocPin& p : ioc.pins()) (void)p.name;
        (void)ioc.assign("PA5", "GPIO_Output");
        (void)ioc.assign("PA9", "");
        ioc.label("PA5", "LED");
        (void)ioc.write();
    }
    blit::McuPins m;
    if (m.read(in, &why)) {
        (void)blit::package_layout(m);
        (void)m.find("PA0");
    }
    return 0;
}

// Wokwi (wokwi.hpp): wokwi.toml read, the command lines, scenarios told.
#include <cstdio>
#include <string>

#include "wokwi.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

int main() {
    const WokwiToml t = wokwi_toml("# made by wokwi-cli init\n[wokwi]\nversion = 1\nfirmware = 'build/hello.bin'\nelf = \"build/hello.elf\"  # the ELF\ngdbServerPort = 3333\n\n[[sdcard]]\nelf = 'no'\n");
    check("wokwi.toml", std::string(t.ok ? "ok " : "no ") + t.firmware + " " + t.elf + " " + std::to_string(t.gdb_port), "ok build/hello.bin build/hello.elf 3333");
    check("a comment after [wokwi]", wokwi_toml("[wokwi] # the board\nfirmware = 'x.bin'\n[other]#c\nelf = 'no'\n").firmware + wokwi_toml("[ wokwi ]#c\nelf = 'x.elf'\n").elf, "x.binx.elf");
    check("no [wokwi]", wokwi_toml("firmware = 'x.bin'\n").ok ? "ok" : "no", "no");
    check("the serial port in a terminal", wokwi_command({}), "wokwi-cli --interactive --timeout 0 .");
    WokwiRun r;
    r.scenario = "test/blink scenario.yaml";
    r.vcd = "build/wokwi.vcd";
    r.timeout_ms = 120000;
    r.elf = "build/fw.elf";
    check("a scenario", wokwi_command(r), "wokwi-cli --elf build/fw.elf --scenario 'test/blink scenario.yaml' --timeout 120000 --vcd-file build/wokwi.vcd .");
    check("a scenario told", wokwi_is_scenario("name: Blink\nversion: 1\nsteps:\n  - wait-serial: 'LED on'\n") ? "yes" : "no", "yes");
    check("another YAML", wokwi_is_scenario("name: CI\non: push\njobs:\n  build:\n    steps:\n") ? "yes" : "no", "no");
    if (failed) {
        std::printf("%d failed\n", failed);
        return 1;
    }
    std::printf("wokwi: all passed\n");
    return 0;
}

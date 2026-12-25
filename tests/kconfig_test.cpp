// An ESP-IDF project's Kconfig (kconfig.hpp): kconfig_menus.json's menus,
// confserver's replies taken in, rows as the tab shows them, values read
// from text and the requests made.
#include <cstdio>
#include <string>

#include "kconfig.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

// (As ESP-IDF's kconfgen writes it: menus by id, symbols by name, a
// choice's options bools under it, a menuconfig a bool with children.)
static const char* kMenus = R"([
 {"children": [
   {"children": [], "depends_on": null, "help": "Baud rate of the console.", "id": "ESP_CONSOLE_UART_BAUDRATE", "name": "ESP_CONSOLE_UART_BAUDRATE", "range": [1200, 4000000], "title": "UART console baud rate", "type": "int"},
   {"children": [
     {"children": [], "depends_on": null, "help": null, "id": "ESP_CONSOLE_UART_DEFAULT", "name": "ESP_CONSOLE_UART_DEFAULT", "range": null, "title": "Default: UART0", "type": "bool"},
     {"children": [], "depends_on": null, "help": null, "id": "ESP_CONSOLE_USB_CDC", "name": "ESP_CONSOLE_USB_CDC", "range": null, "title": "USB CDC", "type": "bool"}
    ], "depends_on": null, "help": "Where the console is.", "id": "component-config-esp-system-settings-channel-for-console-output", "name": "ESP_CONSOLE_UART", "title": "Channel for console output", "type": "choice"}
  ], "depends_on": null, "id": "component-config-esp-system-settings", "title": "ESP System Settings", "type": "menu"},
 {"children": [
   {"children": [], "depends_on": "LOG_COLORS", "help": null, "id": "LOG_TAG", "name": "LOG_TAG", "range": null, "title": "Log tag", "type": "string"},
   {"children": [], "depends_on": null, "help": null, "id": "LOG_ADDR", "name": "LOG_ADDR", "range": null, "title": "Log address", "type": "hex"}
  ], "depends_on": null, "help": "Colours in the log.", "id": "LOG_COLORS", "name": "LOG_COLORS", "range": null, "title": "Use ANSI terminal colors in log output", "type": "bool"}
])";

static const char* kFirst = R"({"version": 3,
 "values": {"ESP_CONSOLE_UART_BAUDRATE": 115200, "ESP_CONSOLE_UART": null, "ESP_CONSOLE_UART_DEFAULT": true, "ESP_CONSOLE_USB_CDC": false, "LOG_COLORS": false, "LOG_TAG": "app", "LOG_ADDR": 4096},
 "ranges": {"ESP_CONSOLE_UART_BAUDRATE": [1200, 4000000]},
 "visible": {"component-config-esp-system-settings": true, "ESP_CONSOLE_UART_BAUDRATE": true, "ESP_CONSOLE_UART": true, "ESP_CONSOLE_UART_DEFAULT": true, "ESP_CONSOLE_USB_CDC": true, "LOG_COLORS": true, "LOG_TAG": false, "LOG_ADDR": true},
 "defaults": {"ESP_CONSOLE_UART_BAUDRATE": true, "LOG_COLORS": true, "LOG_TAG": true, "LOG_ADDR": false}})";

static std::string rows(const Kconfig& kc, const std::set<u32>& open, std::string_view filter = {}) {
    std::string out;
    for (const Kconfig::Row& r : kc.rows(open, filter)) {
        if (!out.empty()) out += " | ";
        out += std::string(r.depth * 2u, ' ') + kc.row_text(r.item) + (kc.is_default(r.item) ? "" : " *");
    }
    return out;
}

int main() {
    Kconfig kc;
    std::string why;
    check("menus read", kc.read_menus(kMenus, &why) ? "ok" : why, "ok");
    check("items", std::to_string(kc.items().size()) + " " + std::to_string(kc.top().size()), "8 2");
    std::vector<std::string> errors;
    check("first reply", kc.take(kFirst, &errors) ? "ok" : "not json", "ok");
    check("its version", std::to_string(kc.version()), "3");
    check("shut", rows(kc, {}), "ESP System Settings | [ ] Use ANSI terminal colors in log output");
    // (Indexes: 0 the menu, 1 baud, 2 the choice, 3 and 4 its options, 5 colours, 6 tag, 7 address.)
    check("open, an item not shown left out", rows(kc, {0, 2, 5}),
          "ESP System Settings |   UART console baud rate: 115200 |   Channel for console output: Default: UART0 |     (\xE2\x80\xA2) Default: UART0 |     ( ) USB CDC | [ ] Use ANSI terminal colors in log output |   Log address: 0x1000 *");
    check("filtered: the menus above it open", rows(kc, {}, "usb"), "ESP System Settings |   Channel for console output: Default: UART0 |     ( ) USB CDC");
    check("filtered by name", rows(kc, {}, "log_addr"), "[ ] Use ANSI terminal colors in log output |   Log address: 0x1000 *");

    check("a word left out", rows(kc, {}, "log !tag"), "[ ] Use ANSI terminal colors in log output |   Log address: 0x1000 *");
    check("only words left out: the tree as it is, less those", rows(kc, {}, "!esp"), "[ ] Use ANSI terminal colors in log output");

    // A change: only what it changed comes back.
    check("change", kc.take(R"({"version": 3, "values": {"LOG_COLORS": true}, "visible": {"LOG_TAG": true}, "defaults": {"LOG_COLORS": false}})", &errors) ? "ok" : "x", "ok");
    check("after it", rows(kc, {5}), "ESP System Settings | [x] Use ANSI terminal colors in log output * |   Log tag: \"app\" |   Log address: 0x1000 *");
    check("an error", kc.take(R"({"version": 3, "values": {}, "error": ["The following config symbol(s) were not found: NOPE"]})", &errors) ? errors.at(0) : "x",
          "The following config symbol(s) were not found: NOPE");
    check("depends on", kc.items()[6].depends, "LOG_COLORS");
    check("chosen", std::to_string(kc.chosen(2)), "3");

    // Values from text.
    KcValue v;
    check("int", kc.parse(1, " 921600 ", &v, &why) ? std::to_string(v.i) : why, "921600");
    check("int out of range", kc.parse(1, "12", &v, &why) ? "ok" : why, "UART console baud rate is 1200 to 4000000");
    check("int not one", kc.parse(1, "fast", &v, &why) ? "ok" : why, "not a number: fast");
    check("hex", kc.parse(7, "0x1F", &v, &why) ? std::to_string(v.i) : why, "31");
    check("hex without 0x", kc.parse(7, "ff", &v, &why) ? std::to_string(v.i) : why, "255");
    check("string", kc.parse(6, "main", &v, &why) ? v.s : why, "main");
    check("a menu takes none", kc.parse(0, "1", &v, &why) ? "ok" : why, "ESP System Settings takes no value");

    // Requests.
    KcValue b;
    b.kind = KcValue::kBool, b.b = true;
    check("set a bool", kc.set_request(4, b), R"({"version":3,"set":{"ESP_CONSOLE_USB_CDC":true}})");
    kc.parse(6, "say \"hi\"", &v, &why);
    check("set a string", kc.set_request(6, v), R"({"version":3,"set":{"LOG_TAG":"say \"hi\""}})");
    kc.parse(1, "921600", &v, &why);
    check("set an int", kc.set_request(1, v), R"({"version":3,"set":{"ESP_CONSOLE_UART_BAUDRATE":921600}})");
    check("save", kc.save_request(), R"({"version":3,"save":null})");
    check("not json", kc.take("Server running, waiting for requests on stdin...", &errors) ? "taken" : "no", "no");

    if (failed) std::printf("%d failed\n", failed);
    else std::printf("kconfig: all passed\n");
    return failed ? 1 : 0;
}

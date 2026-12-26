// Firmware libraries (fwlibs.hpp): PlatformIO's `pio pkg search` output,
// arduino-cli's `lib search --format json`, the ESP Component Registry's
// JSON, read; the header an #include names and one a compiler did not
// find; and the commands that search and add.
#include <cstdio>
#include <string>

#include "fwlibs.hpp"
#include "vcpkgstate.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string text(const std::vector<FwLib>& libs) {
    std::string out;
    for (const FwLib& l : libs) out += (out.empty() ? "" : " | ") + l.id + " " + l.version + " (" + l.about + ")";
    return out;
}

int main() {
    const char* pio =
        "Found 2 packages (page 1 of 1)\n"
        "\n"
        "bblanchon/ArduinoJson\n"
        "Library \xE2\x80\xA2 7.0.4 \xE2\x80\xA2 Published on Sat Mar  9 10:00:00 2024\n"
        "A simple and efficient JSON library for embedded C++.\n"
        "\n"
        "adafruit/Adafruit BME280 Library\n"
        "Library \xE2\x80\xA2 2.2.4 \xE2\x80\xA2 Published on Mon Jan  1 00:00:00 2024\n"
        "Arduino library for BME280 sensors.\n"
        "\n"
        "mobizt/FirebaseJson\n"
        "Library \xE2\x80\xA2 3.0.9 \xE2\x80\xA2 Published on Tue Feb  6 00:00:00 2024\n"
        "\n";
    // (A name may have spaces: pio pkg install takes it so, quoted.)
    check("pio pkg search", text(pio_search_parse(pio)), "bblanchon/ArduinoJson 7.0.4 (A simple and efficient JSON library for embedded C++.) | adafruit/Adafruit BME280 Library 2.2.4 (Arduino library for BME280 sensors.) | mobizt/FirebaseJson 3.0.9 ()");
    check("pio: nothing found", text(pio_search_parse("Nothing has been found by your request\nTry a less-specific search\n")), "");

    const char* arduino = R"({"libraries":[{"name":"ArduinoJson","latest":{"author":"Benoit Blanchon","version":"7.0.4","sentence":"A simple and efficient JSON library."}},
        {"name":"Old","releases":{"1.0.0":{"version":"1.0.0","sentence":"old"},"1.2.0":{"version":"1.2.0","sentence":"newer"}}}],"status":"success"})";
    check("arduino-cli lib search", text(arduino_search_parse(arduino)), "ArduinoJson 7.0.4 (A simple and efficient JSON library.) | Old 1.2.0 (newer)");
    check("arduino-cli: not JSON", text(arduino_search_parse("Error: no network")), "");

    const char* idf = R"({"items":[{"name":"led_strip","namespace":"espressif","latest_version":{"version":"2.5.3","description":"Driver for addressable LEDs"}},
        {"name":"bme280","namespace":"espressif","description":"BME280 driver","latest_version":{"version":"0.1.0"}}]})";
    check("component registry", text(idf_search_parse(idf)), "espressif/led_strip 2.5.3 (Driver for addressable LEDs) | espressif/bme280 0.1.0 (BME280 driver)");
    check("component registry: an array", text(idf_search_parse(R"([{"name":"esp_lcd_ili9341","namespace":"espressif","latest_version":{"version":"2.0.0"}}])")), "espressif/esp_lcd_ili9341 2.0.0 ()");

    check("#include <...>", include_wanted("  #include <ArduinoJson.h>"), "ArduinoJson");
    check("#include \"...\" with a folder", include_wanted("# include \"driver/led_strip.h\" // x"), "led_strip");
    check("not an include", include_wanted("int x;"), "");
    check("a C++ library's, by its folder", include_wanted("#include <fmt/core.h>", true), "fmt");
    check("one in no folder", include_wanted("#include <zlib.h>", true), "zlib");
    check("one up from here", include_wanted("#include \"../inc/a.h\"", true), "a");

    // vcpkg.json with a port more: the rest of it as it was.
    std::string why;
    const std::string sha(40, 'a');
    check("vcpkg.json made", vcpkg_with_port("", "My App", sha, "fmt", &why), "{\n  \"name\": \"my-app\",\n  \"version-string\": \"0.1.0\",\n  \"builtin-baseline\": \"" + sha + "\",\n  \"dependencies\": [\n    \"fmt\"\n  ]\n}\n");
    check("one more, a line each", vcpkg_with_port("{\n\t\"dependencies\": [\n\t\t\"fmt\",\n\t\t{ \"name\": \"zlib\", \"features\": [\"x\"] }\n\t],\n\t\"overrides\": []\n}\n", "a", sha, "sdl3", &why),
          "{\n\t\"dependencies\": [\n\t\t\"fmt\",\n\t\t{ \"name\": \"zlib\", \"features\": [\"x\"] },\n\t\t\"sdl3\"\n\t],\n\t\"overrides\": []\n}\n");
    check("on one line", vcpkg_with_port(R"({"name": "dependencies", "dependencies": ["fmt"]})", "a", sha, "zlib", &why), R"({"name": "dependencies", "dependencies": ["fmt", "zlib"]})");
    check("an empty list", vcpkg_with_port("{\n  \"dependencies\": []\n}", "a", sha, "zlib", &why), "{\n  \"dependencies\": [\n    \"zlib\"\n  ]\n}");
    check("no list yet; a feature's own passed over", vcpkg_with_port("{\n  \"features\": {\"t\": {\"dependencies\": [\"gtest\"]}}\n}\n", "a", sha, "zlib", &why),
          "{\n  \"features\": {\"t\": {\"dependencies\": [\"gtest\"]}},\n  \"dependencies\": [\n    \"zlib\"\n  ]\n}\n");
    check("nothing in it", vcpkg_with_port("{}", "a", sha, "zlib", &why), "{\n  \"dependencies\": [\n    \"zlib\"\n  ]\n}");
    check("nothing said against those", why, "");
    check("there already", vcpkg_with_port(R"({"dependencies": [{"name": "zlib"}]})", "a", sha, "zlib", &why) + why, "vcpkg.json asks for zlib already");
    check("not JSON", vcpkg_with_port("{ oops", "a", sha, "zlib", &why) + why, "vcpkg.json is not JSON blit can read");
    check("not a list", vcpkg_with_port(R"({"dependencies": "fmt"})", "a", sha, "zlib", &why) + why, "vcpkg.json's dependencies are not a list");
    check("clangd's file not found", header_not_found("pp_file_not_found", "'Adafruit_BME280.h' file not found"), "Adafruit_BME280.h");
    check("gcc's", header_not_found("", "fatal error: Wire.h: No such file or directory"), "");
    check("another problem", header_not_found("undeclared_var_use", "use of undeclared identifier 'x'"), "");

    check("install: PlatformIO (lib_deps written)", fw_lib_install("PlatformIO", {"bblanchon/ArduinoJson", "7.0.4", ""}), "pio pkg install --library 'bblanchon/ArduinoJson@^7.0.4'");
    check("install: Arduino", fw_lib_install("Arduino", {"Adafruit BME280 Library", "2.2.4", ""}), "arduino-cli lib install 'Adafruit BME280 Library@2.2.4'");
    check("install: ESP-IDF", fw_lib_install("ESP-IDF", {"espressif/led_strip", "2.5.3", ""}), "idf.py add-dependency 'espressif/led_strip^2.5.3'");
    check("search: PlatformIO", fw_lib_search("PlatformIO", "json"), "pio pkg search 'type:library json'");
    check("search: Arduino, a quote", fw_lib_search("Arduino", "it's"), "arduino-cli lib search 'it'\\''s' --format json");
    check("search: ESP-IDF", fw_lib_search("ESP-IDF", "led strip"), "curl -fsSL --max-time 30 'https://components.espressif.com/api/components?q=led%20strip&per_page=50'");
    if (failed) std::printf("%d failed\n", failed);
    return failed ? 1 : 0;
}

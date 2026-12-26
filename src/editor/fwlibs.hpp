#pragma once
// Firmware libraries and components (appfwlibs.cpp's "Add a library to the
// project…"): what the registries' searches say, read. PlatformIO's
// `pio pkg search` prints a block a package (owner/name, then "Library •
// version • Published on …", then its description); arduino-cli's
// `lib search --format json` gives its libraries with their latest
// release; the ESP Component Registry's API gives its components as JSON.
#include <string>
#include <string_view>
#include <vector>


namespace blit {

struct FwLib {
    std::string id;       // what is added: owner/name (PlatformIO), namespace/name (ESP-IDF), the library's name (Arduino)
    std::string version;  // its latest
    std::string about;    // a line on what it is
};

std::vector<FwLib> pio_search_parse(std::string_view out);
std::vector<FwLib> arduino_search_parse(std::string_view json);
std::vector<FwLib> idf_search_parse(std::string_view json);

// The header an #include line names, without its folder or extension
// ("#include <ArduinoJson.h>": ArduinoJson); "" for none. `folder`: by its
// first folder where it is in one, as C++ libraries keep theirs
// ("#include <fmt/core.h>": fmt).
std::string include_wanted(std::string_view line, bool folder = false);
// The header a compiler's "file not found" problem names ("'Wire.h' file
// not found", clangd's pp_file_not_found); "" for another problem.
std::string header_not_found(std::string_view code, std::string_view message);

// The command that adds one: `pio pkg install --library` (which writes
// platformio.ini's lib_deps), `arduino-cli lib install`, `idf.py
// add-dependency` (main/idf_component.yml). system is the build system's
// name, as the Build tab has it ("PlatformIO", "Arduino", "ESP-IDF").
std::string fw_lib_install(std::string_view system, const FwLib& lib);
// The search's command; "" for ESP-IDF, whose registry is asked at an address.
std::string fw_lib_search(std::string_view system, std::string_view query);
std::string idf_search_url(std::string_view query);

}  // namespace blit

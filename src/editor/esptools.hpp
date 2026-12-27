#pragma once
// Espressif's tools as lines for sh: where they are installed when the PATH
// has not got them, and how one is run on a board. Arduino's ESP32 core,
// PlatformIO and ESP-IDF each keep esptool, espefuse, mkspiffs, mklittlefs,
// Espressif's OpenOCD and its gdbs in folders of their own, on the PATH only
// in a shell set up for them. Looked for where the command runs, here or on
// another machine; nothing here runs anything.
#include <string>
#include <string_view>

namespace blit {

// Those folders after the PATH, the newest version first: ESP-IDF's, then
// Arduino's, then PlatformIO's. Its OpenOCD's before the PATH, unless the
// PATH's is one of Espressif's: another (Homebrew's, a distribution's)
// knows neither its chips' flash nor their FreeRTOS.
std::string esp_tools_sh();

// esptool on a board, up to its command ("... read_flash 0x9000 ..."), from
// wherever it is. ("" for the chip or the port: esptool finds it.)
std::string esptool_sh(std::string_view chip, std::string_view port);

// After a gdb is chosen ($g): Espressif's are built once for each Python,
// 3.8 to 3.14, and theirs runs the one for the `python3` it finds, else one
// with no Python, which blit cannot debug through. With none that fits, a
// Python that does is looked for where they are installed and put first on
// the PATH; none there: said, with the versions it takes, and the status is 127.
std::string esp_gdb_python_sh();

// The SVD (svd.hpp) of a chip of Espressif's ("ESP32-S3", or a module's
// name, "esp32s3-wroom-1") that Arduino's ESP32 core has, the newest
// version's, else PlatformIO's copy of it; "" for none. On this machine.
std::string esp_svd(std::string_view chip);

}  // namespace blit

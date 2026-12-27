#pragma once
// Where the SVDs of Espressif's chips are: Arduino's ESP32 core and
// PlatformIO install them (Arm's index of packs has none).
#include <string>
#include <string_view>

namespace blit {

// The SVD (svd.hpp) of a chip of Espressif's ("ESP32-S3", or a module's
// name, "esp32s3-wroom-1") that Arduino's ESP32 core has, the newest
// version's, else PlatformIO's copy of it; "" for none. On this machine.
std::string esp_svd(std::string_view chip);

}  // namespace blit

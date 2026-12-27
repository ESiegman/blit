#include "espsvd.hpp"

#include <cctype>
#include <vector>

#include "fsio.hpp"
#include "paths.hpp"

namespace blit {

std::string esp_svd(std::string_view chip) {
    std::string name;
    for (const char c : chip)
        if (c != '-' && c != '_' && c != ' ') name += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (!name.starts_with("esp32")) return {};
    // ("esp32" then a letter and a number, or nothing: "esp32wroom32" is an ESP32.)
    size_t end = 5;
    if (name.size() > 6 && std::string_view("shcp").find(name[5]) != std::string_view::npos && name[6] >= '0' && name[6] <= '9')
        for (end = 7; end < name.size() && name[end] >= '0' && name[end] <= '9';) ++end;
    name = "/tools/ide-debug/svd/" + name.substr(0, end) + ".svd";
    auto numbers = [](const std::string& s) {
        std::vector<int> out;
        for (size_t i = 0; i < s.size(); ++i)
            if (s[i] >= '0' && s[i] <= '9') {
                if (!i || s[i - 1] < '0' || s[i - 1] > '9') out.push_back(0);
                if (out.back() < 100'000'000) out.back() = out.back() * 10 + (s[i] - '0');
            }
        return out;
    };
    const std::string home = home_dir();
    for (const char* core : {"/Library/Arduino15/packages/esp32/hardware/esp32", "/.arduino15/packages/esp32/hardware/esp32"}) {
        std::string best;
        for (const FsEntry& e : fs_list(home + core))
            if (e.dir && fs_kind(home + core + "/" + e.name + name) == 1 && (best.empty() || numbers(e.name) > numbers(best))) best = e.name;
        if (!best.empty()) return home + core + "/" + best + name;
    }
    const std::string pio = home + "/.platformio/packages/framework-arduinoespressif32" + name;
    return fs_kind(pio) == 1 ? pio : std::string();
}

}  // namespace blit

#include "boardfind.hpp"

#include <algorithm>
#include <cctype>

#include "strutil.hpp"

namespace blit {

namespace {

// The text after the first `key` up to any of `end`, trimmed of spaces and quotes.
std::string after(std::string_view text, std::string_view key, std::string_view end) {
    const size_t at = text.find(key);
    if (at == std::string_view::npos) return {};
    text.remove_prefix(at + key.size());
    return std::string(str_trim(text.substr(0, text.find_first_of(end)), " \t\r\"'"));
}

// A file's lines without what follows a comment's sign, for the readers below.
template <class Fn>
void lines(std::string_view text, char comment, Fn fn) {
    for (std::string_view l : str_split(text, '\n')) fn(str_trim(comment ? l.substr(0, l.find(comment)) : l));
}

bool chip(Board* b, std::string name) {
    if (name.empty() || name.size() > 64 || name.find_first_of(" \t<>{}$") != std::string::npos) return false;
    b->chip = std::move(name);
    return true;
}

// STM32CubeMX: Mcu.UserName=STM32F407VGTx (its CPN, "Mcu.CPN=STM32F407VGT6", in a newer file).
bool ioc(std::string_view text, Board* b) {
    for (const std::string_view key : {"\nMcu.UserName=", "\nMcu.CPN="})
        if (chip(b, after(text, key, "\n"))) return true;
    return false;
}

// A CMSIS solution or project (csolution 2.x: "device: STMicroelectronics::STM32F407VGTx",
// or "Vendor::Name:core"); a layer names none.
bool csolution(std::string_view text, Board* b) {
    std::string name;
    lines(text, '#', [&](std::string_view l) {
        if (l.starts_with("- ")) l = str_trim(l.substr(2));
        if (!name.empty() || !l.starts_with("device:")) return;
        std::string_view v = str_trim(l.substr(7), " \t\"'");
        if (const size_t vendor = v.find("::"); vendor != std::string_view::npos) v.remove_prefix(vendor + 2);
        name = std::string(v.substr(0, v.find(':')));
    });
    return chip(b, std::move(name));
}

// Keil's .uvprojx: <Device>STM32F103C8</Device>, the first target's.
bool keil(std::string_view text, Board* b) { return chip(b, after(text, "<Device>", "<\n")); }

// SEGGER Embedded Studio's .emProject: arm_target_device_name="nRF52840_xxAA"
// (RISC-V's too: target_device_name's older spelling is the same attribute).
bool segger(std::string_view text, Board* b) { return chip(b, after(text, "target_device_name=\"", "\"\n")); }

// probe-rs's: a runner's --chip in .cargo/config.toml, `chip = "..."` in
// Embed.toml (cargo-embed), and the probe either names.
bool probe_rs(std::string_view text, Board* b) {
    bool any = false;
    lines(text, '#', [&](std::string_view l) {
        if (any) return;
        if (const size_t at = l.find("--chip"); at != std::string_view::npos && (l.find("probe-rs") != std::string_view::npos || l.find("probe-run") != std::string_view::npos)) {
            // ("probe-rs run --chip X", "--chip=X", or a list: "--chip", "X")
            const std::string_view rest = str_trim_left(l.substr(at + 6), " \t=\"',");
            any = chip(b, std::string(rest.substr(0, rest.find_first_of(" \t\"',]"))));
        } else if (l.starts_with("chip") && str_trim_left(l.substr(4)).starts_with('=')) {
            any = chip(b, std::string(str_trim(l.substr(l.find('=') + 1), " \t\"'")));
        }
    });
    if (any) b->flash = "probe-rs";
    return any;
}

// The Pico SDK's: a CMakeLists.txt that starts it, and the board or
// platform it sets (else a Pico).
bool pico(std::string_view text, Board* b) {
    if (text.find("pico_sdk_init") == std::string_view::npos) return false;
    std::string board = "pico", platform;
    lines(text, '#', [&](std::string_view l) {
        if (!str_lower(l.substr(0, 3)).starts_with("set")) return;
        for (const auto& [key, into] : {std::pair<std::string_view, std::string*>{"PICO_BOARD", &board}, {"PICO_PLATFORM", &platform}})
            if (const size_t at = l.find(key); at != std::string_view::npos && at + key.size() < l.size() && l[at + key.size()] == ' ') {
                const std::string_view v = str_trim_left(l.substr(at + key.size()));
                *into = str_lower(str_trim(v.substr(0, v.find_first_of(" \t)")), "\""));
            }
    });
    if (platform.empty()) platform = board.find("pico2") != std::string::npos || board.find("2350") != std::string::npos ? "rp2350" : "rp2040";
    b->chip = platform.starts_with("rp2350") ? "RP2350" : "RP2040";
    return true;
}

// An openocd.cfg of the project's own: the scripts it sources.
bool openocd(std::string_view text, Board* b) {
    std::string iface, target;
    lines(text, '#', [&](std::string_view l) {
        for (const auto& [key, into] : {std::pair<std::string_view, std::string*>{"interface/", &iface}, {"target/", &target}})
            if (const size_t at = l.find(key); into->empty() && l.find("source") != std::string_view::npos && at != std::string_view::npos) *into = std::string(l.substr(at, l.find_first_of(" ]\"'", at) - at));
    });
    if (target.empty()) return false;
    b->flash = "openocd";
    b->flash_interface = iface;
    b->flash_target = target;
    if (!iface.empty()) b->debug = "openocd";
    return true;
}

}  // namespace

const std::vector<BoardFinder>& board_finders() {
    static const std::vector<BoardFinder> k = {
        {"probe-rs", {"Embed.toml", ".embed.toml", ".cargo/config.toml", ".cargo/config"}, probe_rs},
        {"the Pico SDK", {"CMakeLists.txt", "", "", ""}, pico},
        {"STM32CubeMX", {"*.ioc", "", "", ""}, ioc},
        {"CMSIS", {"*.csolution.yml", "*.cproject.yml", "", ""}, csolution},
        {"Keil", {"*.uvprojx", "", "", ""}, keil},
        {"Embedded Studio", {"*.emProject", "", "", ""}, segger},
        {"OpenOCD", {"openocd.cfg", "", "", ""}, openocd},
    };
    return k;
}

FoundBoard board_find(const std::string& root, const std::vector<FsEntry>& files) {
    FoundBoard f;
    constexpr size_t kMostText = 8u << 20;
    for (const BoardFinder& k : board_finders())
        for (const std::string_view want : k.files) {
            if (want.empty()) continue;
            std::vector<std::string> names;
            const size_t slash = want.find('/');
            for (const FsEntry& e : files) {
                if (slash != std::string_view::npos ? e.dir && e.name == want.substr(0, slash) : !e.dir && (want[0] == '*' ? e.name.ends_with(want.substr(1)) : e.name == want))
                    names.push_back(slash != std::string_view::npos ? std::string(want) : e.name);
            }
            std::ranges::sort(names);
            for (const std::string& name : names) {
                std::string text;
                Board b;
                if (!fs_read(root + "/" + name, &text, kMostText) || !k.read(text, &b)) continue;
                if (!f.board.set) {
                    f.from = std::string(k.name) + ", " + name;
                    f.board = std::move(b);
                    f.board.set = true;
                } else {
                    // (A second says what the first did not: an openocd.cfg beside an .ioc.)
                    board_fill(&f.board, b);
                }
            }
        }
    return f;
}

void board_fill(Board* b, const Board& found) {
    if (b->chip.empty()) b->chip = found.chip;
    if (b->svd.empty()) b->svd = found.svd;
    if (b->flash_interface.empty()) b->flash_interface = found.flash_interface;
    if (b->flash_target.empty()) b->flash_target = found.flash_target;
}

}  // namespace blit

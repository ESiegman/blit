#pragma once
// How worn each sector of a board's flash is, from what the filesystem (or
// the wear levelling under it) counts for itself in the flash: read from a
// partition's bytes, nothing run. A layer is a WearFormat, a file of its own
// (flashwearlfs.cpp: LittleFS; flashwearesp.cpp: ESP-IDF's wear levelling).
//
// No layer counts every erase of every sector. What one says of a sector is
// marked so: counted (the flash has a number for this very sector), carried
// (a number that goes along when what is in the sector moves to another, so
// some of the erases may have been elsewhere), an average (the layer counts
// erases over all of them and deals them out evenly), or nothing at all.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

enum class WearKnown : u8 { kNothing, kCounted, kCarried, kAverage };
enum class WearUse : u8 { kFree, kData, kMeta, kSpare, kKept };  // kKept: the layer's own state
constexpr size_t kWearUses = 5;

struct WearSector {
    u64 erases = 0;
    WearKnown known = WearKnown::kNothing;
    WearUse use = WearUse::kFree;
    std::string about;  // more of it: "holds sector 12 of the filesystem"
};

struct FlashWear {
    std::string layer;  // "LittleFS 2.1"
    u32 sector = 0;     // bytes
    std::vector<WearSector> sectors;
    std::vector<std::string> notes;  // what the numbers do not say
    u64 total = 0;      // erases in all, where the layer counts them
    bool has_total = false;
    u64 wraps = 0;      // the layer's count starts over after so many erases of each sector (0: it does not)
};

struct WearFormat {
    const char* name;
    // The bytes are of this layer (why it cannot be read: *why), read.
    bool (*here)(std::string_view bytes);
    bool (*read)(std::string_view bytes, FlashWear* out, std::string* why);
};
const std::vector<WearFormat>& wear_formats();
extern const WearFormat kWearLittlefs, kWearEsp;
// What is over ESP-IDF's wear levelling: the filesystem's sectors in their
// own order, wherever the layer has them now.
bool wear_esp_plain(std::string_view bytes, std::string* out, std::string* why);

bool flash_wear_read(std::string_view bytes, FlashWear* out, std::string* why);

struct WearSummary {
    u64 most = 0, least = 0;  // of those known
    double mean = 0;
    size_t worst = 0;         // the sector with the most
    size_t known = 0;
    size_t uses[kWearUses] = {};
};
WearSummary wear_summary(const FlashWear& w);

const char* wear_use_name(WearUse u);  // "file data"
const char* wear_known_name(WearKnown k);  // "average"
// "Sector 12 · 0x0c000 · metadata · erased 340 times (counted) · 0.34% of 100000"
std::string wear_sector_words(const FlashWear& w, size_t i, u64 base, u64 rated);
// The whole of it as Markdown: the summary, what is not known, the most worn sectors.
std::string wear_markdown(const FlashWear& w, const std::string& name, u64 base, u64 rated);
std::string wear_percent(u64 erases, u64 rated);  // "0.34%"

}  // namespace blit

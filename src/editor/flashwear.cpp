// Flash wear: the layers known, and what is said of what they count (flashwear.hpp).
#include "flashwear.hpp"

#include <algorithm>
#include <cstdio>
#include <numeric>

#include "fsimage.hpp"

namespace blit {

const std::vector<WearFormat>& wear_formats() {
    static const std::vector<WearFormat> kAll = {kWearLittlefs, kWearEsp};
    return kAll;
}

bool flash_wear_read(std::string_view bytes, FlashWear* out, std::string* why) {
    for (const WearFormat& f : wear_formats())
        if (f.here(bytes)) {
            *out = {};
            return f.read(bytes, out, why);
        }
    std::string names;
    for (const WearFormat& f : wear_formats()) names += (names.empty() ? "" : " or ") + std::string(f.name);
    if (bytes.empty()) *why = "it is empty";
    else if (std::ranges::all_of(bytes, [](char c) { return static_cast<u8>(c) == 0xFF; })) *why = "it is erased flash: no filesystem has been made there";
    else if (fs_image_kind(bytes) == FsKind::kFat) *why = "it is FAT with no wear levelling under it: nothing counts its erases";
    else *why = "no " + names + " in it (SPIFFS keeps no count for each sector, and an encrypted partition cannot be read this way)";
    return false;
}

WearSummary wear_summary(const FlashWear& w) {
    WearSummary s;
    double sum = 0;
    for (size_t i = 0; i < w.sectors.size(); ++i) {
        const WearSector& x = w.sectors[i];
        ++s.uses[static_cast<size_t>(x.use)];
        if (x.known == WearKnown::kNothing) continue;
        if (!s.known || x.erases > s.most) s.most = x.erases, s.worst = i;
        s.least = s.known ? std::min(s.least, x.erases) : x.erases;
        ++s.known;
        sum += static_cast<double>(x.erases);
    }
    if (s.known) s.mean = sum / static_cast<double>(s.known);
    return s;
}

const char* wear_use_name(WearUse u) {
    static constexpr const char* kNames[kWearUses] = {"free", "file data", "metadata", "spare", "the layer's own state"};
    return kNames[static_cast<size_t>(u)];
}

const char* wear_known_name(WearKnown k) {
    static constexpr const char* kNames[] = {"not counted", "counted", "its directory's count", "average"};
    return kNames[static_cast<size_t>(k)];
}

std::string wear_percent(u64 erases, u64 rated) {
    if (!rated) return {};
    const double p = 100.0 * static_cast<double>(erases) / static_cast<double>(rated);
    char b[32];
    std::snprintf(b, sizeof b, p > 0 && p < 0.01 ? "<0.01%%" : p < 1 ? "%.2f%%" : p < 10 ? "%.1f%%" : "%.0f%%", p);
    return b;
}

namespace {

std::string hex(u64 v) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%05llx", static_cast<unsigned long long>(v));
    return b;
}
std::string times(u64 n) { return std::to_string(n) + (n == 1 ? " time" : " times"); }

}  // namespace

std::string wear_sector_words(const FlashWear& w, size_t i, u64 base, u64 rated) {
    if (i >= w.sectors.size()) return {};
    const WearSector& x = w.sectors[i];
    const std::string dot = " \xC2\xB7 ";
    std::string s = "Sector " + std::to_string(i) + dot + hex(base + i * w.sector) + dot + wear_use_name(x.use);
    if (x.known == WearKnown::kNothing) s += dot + "erases not counted";
    else s += dot + "erased " + (x.known == WearKnown::kCounted ? "" : "about ") + times(x.erases) + " (" + wear_known_name(x.known) + ")" + dot + wear_percent(x.erases, rated) + " of " + std::to_string(rated);
    if (!x.about.empty()) s += dot + x.about;
    return s;
}

std::string wear_markdown(const FlashWear& w, const std::string& name, u64 base, u64 rated) {
    const WearSummary s = wear_summary(w);
    std::string md = "# Flash wear: " + name + "\n\n" + w.layer + ", " + std::to_string(w.sectors.size()) + " sectors of " + std::to_string(w.sector) + " bytes. ";
    if (s.known)
        md += "Of the " + std::to_string(s.known) + " it has a number for, the most worn is sector " + std::to_string(s.worst) + ", erased " + times(s.most) + ": " + wear_percent(s.most, rated) + " of the " + std::to_string(rated) +
              " a sector is rated for (`blit.opt.flash.rated_erases`).";
    else md += "Nothing in it says how often a sector was erased.";
    md += "\n\n";
    if (w.has_total) md += "Erases in all, by its count: about " + std::to_string(w.total) + ".\n\n";
    if (w.wraps) md += "**Its count starts over** after about " + std::to_string(w.wraps) + " erases of each sector, so a device in long use may be worn by that much more, once or several times.\n\n";
    md += "| Used for | Sectors |\n|---|---|\n";
    for (size_t u = 0; u < kWearUses; ++u)
        if (s.uses[u]) md += std::string("| ") + wear_use_name(static_cast<WearUse>(u)) + " | " + std::to_string(s.uses[u]) + " |\n";
    for (const std::string& n : w.notes) md += "\n" + n + "\n";
    std::vector<size_t> by(w.sectors.size());
    std::iota(by.begin(), by.end(), size_t{0});
    std::erase_if(by, [&](size_t i) { return w.sectors[i].known == WearKnown::kNothing; });
    std::ranges::stable_sort(by, [&](size_t a, size_t b) { return w.sectors[a].erases > w.sectors[b].erases; });
    if (!by.empty()) md += "\n## Most worn\n\n| Sector | Address | Used for | Erases | Of its life | More |\n|---|---|---|---|---|---|\n";
    for (size_t n = 0; n < by.size() && n < 32; ++n) {
        const WearSector& x = w.sectors[by[n]];
        md += "| " + std::to_string(by[n]) + " | " + hex(base + by[n] * w.sector) + " | " + wear_use_name(x.use) + " | " + std::to_string(x.erases) +
              " (" + wear_known_name(x.known) + ") | " + wear_percent(x.erases, rated) + " | " + x.about + " |\n";
    }
    return md;
}

}  // namespace blit

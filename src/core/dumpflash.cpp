#include "dumpflash.hpp"

#include <algorithm>
#include <cstdlib>

#include "dumpesp.hpp"
#include "dumpimage.hpp"

namespace blit {

namespace {

bool esp_look(std::string_view head, u64 room, FlashDumpHead* out) {
    EspDumpHeader h;
    if (!esp_dump_header(head, &h)) return false;
    if (!h.why.empty()) {
        out->why = h.why;
    } else if (h.size > room) {
        out->why = "its header says " + std::to_string(h.size) + " bytes, more than the " + std::to_string(room) + " there are for it";
    } else {
        out->there = true;
        out->size = h.size;
        out->mark_at = h.size - h.check, out->mark_size = h.check;
    }
    return true;
}

bool zephyr_look(std::string_view head, u64 room, FlashDumpHead* out) {
    ZephyrFlashHeader h;
    if (!zephyr_flash_header(head, &h)) return false;
    if (!h.why.empty()) {
        out->why = h.why;
    } else if (h.at + h.size > room) {
        out->why = "its header says " + std::to_string(h.size) + " bytes, more than the " + std::to_string(room) + " there are for it";
    } else {
        out->there = true;
        out->size = h.at + h.size;
        // (Its checksum is a sum of 16 bits: the registers after it tell more.)
        out->mark_at = 0, out->mark_size = static_cast<u32>(std::min<u64>(out->size, kFlashDumpGlance));
    }
    return true;
}

}  // namespace

const std::vector<FlashDumpKind>& flash_dump_kinds() {
    static const std::vector<FlashDumpKind> k = {{"ESP-IDF", esp_look}, {"Zephyr", zephyr_look}};
    return k;
}

FlashDumpHead flash_dump_look(std::string_view head, u64 room) {
    FlashDumpHead h;
    if (head.empty()) return h.why = "nothing of it was read", h;
    // Erased, all of it or its header alone (Zephyr's backend scrambles that; ESP-IDF's writes zeros over it).
    const std::string_view first = head.substr(0, 16);
    if (std::ranges::all_of(first, [](char c) { return c == '\xff'; }) || std::ranges::all_of(first, [](char c) { return c == '\0'; }) || first.starts_with("\xff\xff\xff\xff")) return h;
    for (const FlashDumpKind& k : flash_dump_kinds())
        if (k.look(head, room, &h)) return h.kind = k.name, h;
    h.why = "what is there is no crash dump blit knows (or its flash is encrypted)";
    return h;
}

std::string flash_dump_id(const FlashDumpHead& h, std::string_view mark) {
    u64 v = 0xcbf29ce484222325ull ^ h.size;  // (FNV-1a)
    for (const char c : mark) v = (v ^ static_cast<unsigned char>(c)) * 0x100000001b3ull;
    std::string s;
    for (int i = 60; i >= 0; i -= 4) s += "0123456789abcdef"[v >> i & 15];
    return s;
}

FlashDumpSaid flash_dump_said(std::string_view line) {
    // (ESP-IDF's, src/core_dump_flash.c: "Core dump has been saved to flash.",
    // "Found core dump %d bytes in flash @ 0x%x", CONFIG_ESP_COREDUMP_CHECK_BOOT's.)
    if (line.find("Core dump has been saved to flash") != std::string_view::npos) return {FlashDumpSaid::kSaved, 0};
    static constexpr std::string_view kThere = "Found core dump ";
    if (const size_t at = line.find(kThere); at != std::string_view::npos && line.find(" bytes in flash", at) != std::string_view::npos)
        return {FlashDumpSaid::kFound, std::strtoull(std::string(line.substr(at + kThere.size(), 20)).c_str(), nullptr, 10)};
    return {};
}

}  // namespace blit

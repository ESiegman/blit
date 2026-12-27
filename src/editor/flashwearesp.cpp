// The wear of ESP-IDF's wear levelling (flashwear.hpp), the layer under FAT
// on an ESP32 (esp_vfs_fat_spiflash_mount_rw_wl). One spare sector moves
// through the partition: after every so many erases (16) the sector after
// it is copied into it, and is the spare. The flash has how far it is and
// how many times it has gone round, so how many erases there were in all;
// which sector each was of is not kept, as moving the spare is what spreads
// them out. So a sector's number is the average, and the copies made into it.
//
// The format: ESP-IDF's components/wear_levelling (WL_Config.h, WL_State.h,
// WL_Flash.cpp), version 2. The partition's end has the state twice, then the
// configuration, each its own sectors.
#include <algorithm>
#include <array>

#include "embcheck.hpp"
#include "flashwear.hpp"

namespace blit {

namespace {

constexpr u32 kSector = 4096;
constexpr size_t kConfigBytes = 32, kConfigCrc = 32;  // (eight words, then their CRC)
constexpr size_t kStateBytes = 64, kStateCrc = 60;

u32 word(std::string_view b, size_t at) {
    return at + 4 > b.size() ? 0 : static_cast<u32>(static_cast<u8>(b[at])) | static_cast<u32>(static_cast<u8>(b[at + 1])) << 8 | static_cast<u32>(static_cast<u8>(b[at + 2])) << 16 | static_cast<u32>(static_cast<u8>(b[at + 3])) << 24;
}
// (ESP-IDF's crc32_le from 0xFFFFFFFF: the ROM's, which inverts what it is given and what it gives.)
u32 crc(std::string_view b) {
    u32 c = 0;
    for (const char ch : b) {
        c ^= static_cast<u8>(ch);
        for (int k = 0; k < 8; ++k) c = c >> 1 ^ (c & 1 ? 0xEDB88320u : 0);
    }
    return ~c;
}

struct Config {
    u32 start = 0, size = 0, page = 0, sector = 0, rate = 0, record = 0, version = 0;
};
size_t config_at(std::string_view b, Config* c) {
    if (b.size() < 5 * size_t{kSector}) return std::string_view::npos;
    // (At its end; a file longer than the partition has it before that.)
    for (size_t at = b.size() / kSector * kSector - kSector; at >= 4 * size_t{kSector}; at -= kSector) {
        if (word(b, at + 4) != at + kSector || word(b, at + kConfigCrc) != crc(b.substr(at, kConfigBytes))) continue;
        *c = {word(b, at), word(b, at + 4), word(b, at + 8), word(b, at + 12), word(b, at + 16), word(b, at + 20), word(b, at + 24)};
        return at;
    }
    return std::string_view::npos;
}

bool here(std::string_view b) {
    Config c;
    return config_at(b, &c) != std::string_view::npos;
}

// Where the layer is, from the configuration and the better copy of the state.
struct State {
    Config c;
    size_t config = 0, at[2] = {}, used = 0;
    u64 all = 0, places = 0, rounds = 0, every = 0, pos = 0;  // sectors; the places the spare goes through, the times it has been round, the erases a move, where it is
    // The filesystem's page that is at a place but the spare's (WL_Flash::calcAddr, the other way).
    u64 holds(u64 place) const { return ((place < pos ? place : place - 1) + rounds) % (places - 1); }
};
bool state_of(std::string_view b, State* t, std::string* why) {
    Config& c = t->c;
    const size_t config = t->config = config_at(b, &c);
    if (config == std::string_view::npos) return *why = "no ESP-IDF wear levelling is in it", false;
    if (c.version != 2) return *why = "its wear levelling is version " + std::to_string(c.version) + ", and only version 2 is read (a device brings an older one up to date as it mounts it)", false;
    if (!c.sector || c.page < c.sector || c.page % c.sector || !c.record || c.record > 256 || !c.rate) return *why = "its wear levelling's configuration makes no sense", false;
    const u64 all = c.size / c.sector;
    const u64 state = std::max<u64>(c.sector, (kStateBytes + all * c.record + c.sector - 1) / c.sector * c.sector);
    if (config < 2 * state + 2 * u64{c.page}) return *why = "its wear levelling's configuration makes no sense", false;
    t->all = all;
    const size_t(&at)[2] = t->at;
    t->at[0] = static_cast<size_t>(config - 2 * state), t->at[1] = static_cast<size_t>(config - state);
    const auto good = [&](size_t s) { return word(b, s + kStateCrc) == crc(b.substr(s, kStateCrc)); };
    const size_t s = t->used = good(at[0]) ? at[0] : at[1];
    if (!good(s)) return *why = "both copies of its wear levelling's state are damaged", false;
    const u64 places = word(b, s + 4), rounds = word(b, s + 8), every = word(b, s + 16), device = word(b, s + 28);
    if (places < 2 || places * c.page > at[0] || !every) return *why = "its wear levelling's state makes no sense", false;
    // How far the spare is: a record is written for each move, one that is the device's own.
    u64 pos = 0;
    for (; pos < places; ++pos) {
        const u32 want = static_cast<u32>(device + pos * 4);
        const std::array<char, 4> le = {static_cast<char>(want & 0xFF), static_cast<char>(want >> 8 & 0xFF), static_cast<char>(want >> 16 & 0xFF), static_cast<char>(want >> 24 & 0xFF)};
        if (word(b, s + kStateBytes + pos * c.record) != crc({le.data(), 4})) break;
    }
    t->places = places, t->rounds = rounds, t->every = every, t->pos = std::min(pos, places - 1);
    return true;
}

bool read(std::string_view b, FlashWear* out, std::string* why) {
    State t;
    if (!state_of(b, &t, why)) return false;
    const Config& c = t.c;
    const u64 all = t.all, places = t.places, rounds = t.rounds, every = t.every, pos = t.pos;
    const size_t config = t.config;

    out->layer = "ESP-IDF wear levelling";
    out->sector = c.sector;
    out->sectors.resize(all);
    const u64 moves = rounds * places + pos;
    out->total = moves * every + moves + 2 * (rounds + 1), out->has_total = true;  // (the filesystem's, the copies, the state's)
    out->wraps = (places - 1) * every;
    const u64 each = c.page / c.sector;
    const double mean = static_cast<double>(moves * every) / static_cast<double>(places * each);
    for (u64 n = 0; n < all; ++n) {
        WearSector& x = out->sectors[n];
        const u64 place = n / each, bytes = n * c.sector;
        if (place < places) {
            const u64 copies = rounds + (place < pos ? 1 : 0);
            x.known = WearKnown::kAverage, x.erases = static_cast<u64>(mean + 0.5) + copies;
            x.use = place == pos ? WearUse::kSpare : WearUse::kData;
            if (place != pos) x.about = "the filesystem's sector " + std::to_string(t.holds(place) * each + n % each);
        } else if (bytes >= t.at[0]) {
            x.use = WearUse::kKept, x.known = WearKnown::kCounted;
            x.erases = bytes >= config ? 1 : rounds + 1;
            x.about = bytes >= config ? "the configuration" : bytes >= t.at[1] ? "the state's copy" : "the state";
        }
    }
    out->notes.push_back("The layer counts erases in all, not sector by sector: a sector's number is the average, and the copies made into it. It moves a spare sector on after every " + std::to_string(every) +
                         " erases so that they are spread; a file rewritten without pause wears the sector under it more than the average until the spare has passed.");
    if (t.used == t.at[1]) out->notes.push_back("The first copy of its state is damaged (a write cut short): the second is what is read here.");
    return true;
}

}  // namespace

bool wear_esp_plain(std::string_view bytes, std::string* out, std::string* why) {
    State t;
    if (!state_of(bytes, &t, why)) return false;
    const size_t page = t.c.page;
    out->assign(static_cast<size_t>(t.places - 1) * page, '\xff');  // (places' pages end before the state, inside the bytes)
    for (u64 place = 0; place < t.places; ++place)
        if (place != t.pos) out->replace(static_cast<size_t>(t.holds(place)) * page, page, bytes.substr(static_cast<size_t>(place) * page, page));
    return true;
}

const WearFormat kWearEsp = {"ESP-IDF wear levelling", here, read};

}  // namespace blit

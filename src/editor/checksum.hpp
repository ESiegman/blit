#pragma once
// Checksums, CRCs and hashes of a run of bytes: every kind firmware and
// downloads use, each a row of check_kinds() (a CRC is its polynomial and
// four settings, so a new one is a line). And the ones a file has stored in
// it: those its formats say (an ESP32 image's, MCUboot's, a zip's: rows of
// their own in storedcheck.cpp), worked out again and set beside what is
// written, and those nobody says, found by looking for the values. Pure:
// bytes in, no disk, no window; long work is let go by a stop token.
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// A CRC as its catalogue has it (Rocksoft's model). Bits go in and come out
// the same way round in all of these.
struct CrcRule {
    u8 width = 32;
    u64 poly = 0, init = 0;
    bool reflected = false;  // the lowest bit first
    u64 xorout = 0;
    bool words = false;  // fed as 32-bit little-endian words, the top bit first (an STM32's CRC unit)
};

// One worked out as the bytes come.
class Crc {
public:
    explicit Crc(const CrcRule& rule);
    void add(std::string_view bytes);
    u64 value() const;
    void again() { reg_ = first_; }

private:
    CrcRule rule_;
    u64 first_, reg_;
    u64 step_[8][256];
};

struct CheckKind {
    enum Is : u8 { kCrc, kSum, kHash };
    const char* name;  // "CRC-32"
    Is is;
    u32 bytes;         // its value's size
    const char* used;  // where it is met ("zlib, zip, PNG, Ethernet")
    CrcRule crc;       // (a CRC's)
    // The others': the value with its highest byte first, a hash as it is printed.
    std::string (*work)(std::string_view bytes, std::stop_token stop);
};
const std::vector<CheckKind>& check_kinds();
const CheckKind* check_kind(std::string_view name);  // (null: none is called that)

// One over the bytes, highest byte first ("": it takes no such length, or stopped).
std::string check_work(const CheckKind& k, std::string_view bytes, std::stop_token stop = {});
// As it is written: "0xCBF43926", a hash as plain hex.
std::string check_text(const CheckKind& k, std::string_view value);
// The bytes a value typed or pasted stands for ("0xCBF43926", "cb:f4:39:26",
// a line of sha256sum's); "" when it is not hex.
std::string check_typed(std::string_view text);

// A value a file has stored, and what was worked out for it.
struct StoredCheck {
    enum Says : u8 { kGood, kBad, kNotChecked };
    std::string what;  // "ESP image: SHA-256"
    std::string kind;  // "SHA-256"
    u64 at = 0, size = 0;    // where it is stored
    u64 from = 0, len = 0;   // what it is of
    std::string stored, worked;  // both as text
    Says says = kGood;
    std::string note;        // "stored lowest byte first", "a SHA-512 signature is over it"
};

// What the formats in the bytes say: the format at their start, whether its
// check comes out or not, and each image found further in (nest_find).
std::vector<StoredCheck> check_stored(std::string_view bytes, std::stop_token stop);
// Checks no format says, over the bytes from `from`: a CRC or sum of all
// there is up to it, one near the start of all that follows, a value at the
// end of all before, and one of the whole range anywhere else in the bytes.
std::vector<StoredCheck> check_search(std::string_view bytes, u64 from, u64 len, std::stop_token stop);

}  // namespace blit

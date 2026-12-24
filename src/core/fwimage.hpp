#pragma once
// A firmware image read whole (milestone 18, the embedded design's E12):
// an ELF's loadable segments, Intel HEX, Motorola S-records, UF2, an
// ESP32's app image, or a raw binary, each as the address ranges it puts
// bytes into; two images compared range by range ("is what is on the chip
// what I built": the flash read back is one).
//
//   - Intel HEX (Intel's "Hexadecimal Object File Format Specification",
//     rev. A): records `:LLAAAATT<data>CC`, 00 data, 01 end, 02 extended
//     segment address (x16), 03 start segment address, 04 extended linear
//     address (the upper 16 bits), 05 start linear address (the entry);
//     the checksum, the two's complement of the record's bytes' sum.
//   - S-records (srec(5)): S0 header, S1/S2/S3 data at 16-, 24- and 32-bit
//     addresses, S5/S6 counts, S7/S8/S9 the entry; the checksum, the
//     ones' complement of the sum of the count, address and data bytes.
//   - UF2 (Microsoft's uf2 README): 512-byte blocks, magic 0x0A324655 and
//     0x9E5D5157 first and 0x0AB16F30 last, then flags, target address,
//     payload size (476 at most), block number, count, and the family id
//     where flag 0x2000 says; flag 0x1 marks a block not for main flash.
//   - ESP image (esptool's docs, "Firmware Image Format"): magic 0xE9,
//     the segment count, SPI mode, flash size and frequency, the entry;
//     an extended header of 16 bytes (the chip id at its byte 4) on the
//     ESP32 and later; then each segment's load address, length and bytes.
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

class Elf;

struct FwRange {
    u64 addr = 0;
    std::string bytes;
    std::string from;  // what put it there ("LOAD", an ESP segment's "IRAM", "")
};

struct FwImage {
    std::string format;  // "ELF", "Intel HEX", "S-record", "UF2", "ESP image", "binary"
    std::vector<FwRange> ranges;  // (by address, those that touch made one)
    u64 entry = 0;
    bool has_entry = false;
    std::vector<std::string> facts;  // its header in words ("family RP2040 (0xe48bff56)", "64 blocks")
    std::shared_ptr<const Elf> elf;  // an ELF's (its sections and symbols)
    u64 total() const;
};

// The image a file is, by its name and its first bytes ("" none of these):
// "elf", "ihex", "srec", "uf2", "esp", "bin".
std::string fw_kind(std::string_view name, std::string_view head);
// An Arm ELF's build attributes in words: its CPU, instruction set and how
// floats are passed ("Cortex-M7, Thumb-2, hard-float (FPv5-D16)"); "" for
// none (another machine's ELF, or one with no .ARM.attributes).
std::string arm_attributes(const Elf& e);
// Whether they say it is built for a microcontroller's core (a Cortex-M).
bool arm_m_profile(const Elf& e);
// The file's bytes read as `kind` (fw_kind's); false, and why (with the
// line or block where it went wrong), when they are not.
bool fw_read(std::string bytes, const std::string& kind, FwImage* out, std::string* why);

// Where two images differ: a range of each that is not the other's
// (kind 1: only in a, 2: only in b), or bytes that differ (0); the bytes
// between differing ones within `gap` taken in with them.
struct FwDiff {
    u64 addr = 0, len = 0;
    int kind = 0;
};
std::vector<FwDiff> fw_compare(const FwImage& a, const FwImage& b, u64 gap = 16);

// An image's byte at an address, if it has one.
bool fw_byte(const FwImage& img, u64 addr, u8* out);
// A hex dump of [from, from + len) as memory shows it: 16 bytes a line,
// the address, the bytes ("--" none), the text.
std::string fw_hex(const FwImage& img, u64 from, u64 len);

// A UF2 family id's name ("RP2040"), "" for one not known.
std::string uf2_family(u32 id);

}  // namespace blit

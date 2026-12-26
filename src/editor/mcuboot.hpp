#pragma once

// MCUboot's images and slots (appmcuboot.cpp): an image's header (its
// version, sizes, flags), its TLVs (the hash, checked here; the signature's
// kind and the key's hash; encryption, a security counter, dependencies),
// and a slot's trailer (magic, image_ok, copy_done, swap_info), with what
// the bootloader will do at the next reset from the two slots' trailers
// (MCUboot's boot_swap_type table). Nothing here runs anything.

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct McubootTlv {
    u16 type = 0;
    u16 length = 0;
    bool is_protected = false;
    std::string data;
};

struct McubootImage {
    bool ok = false;  // (a header there)
    std::string problem;  // why it is not, or what is wrong with it
    u32 load_addr = 0, img_size = 0, flags = 0;
    u16 hdr_size = 0, protect_tlv_size = 0;
    u8 major = 0, minor = 0;
    u16 revision = 0;
    u32 build = 0;
    std::vector<McubootTlv> tlvs;
    bool hash_checked = false, hash_good = false;  // (a SHA256 TLV, and the bytes it covers there)
    std::string version() const;  // "1.2.3+4"
};
// An image from its first byte (a slot's, or a signed file). `whole`: the
// bytes after the header are there too (the TLVs read, the hash checked).
McubootImage mcuboot_image(std::string_view bytes, bool whole = true);
std::string mcuboot_tlv_name(u16 type);
std::string mcuboot_flags(u32 flags);  // "encrypted (AES-128), non-bootable"

// A slot's trailer, read from its last bytes. Each of its fields takes one
// write of the flash, 8 bytes at least: how much is MCUboot's BOOT_MAX_ALIGN,
// which a bootloader with one above 8 says in its magic.
struct McubootTrailer {
    bool magic = false;      // the good magic
    bool magic_erased = false;
    u8 image_ok = 0xFF, copy_done = 0xFF, swap_info = 0xFF;
    u32 align = 8;           // what its fields were read by
};
constexpr u32 kMcubootMostAlign = 32;  // (the largest blit reads a trailer of)
// How many of the slot's last bytes the magic, those three and the swap's size take.
constexpr size_t mcuboot_trailer_size(u32 align) { return size_t{std::max(align, 16u)} + size_t{4} * std::max(align, 8u); }
constexpr size_t kMcubootTrailerTail = mcuboot_trailer_size(kMcubootMostAlign);  // (bytes to read from the slot's end, whatever the alignment)
// `tail`: the slot's last bytes, that many (or fewer, for a smaller align).
// `align`: the build's (0: not known, 8), for a trailer whose magic does not say.
McubootTrailer mcuboot_trailer(std::string_view tail, u32 align = 0);

// What MCUboot will do at the next reset: "none", "test", "perm" or
// "revert", and that said plainly.
std::string mcuboot_swap_type(const McubootTrailer& primary, const McubootTrailer& secondary);
std::string mcuboot_swap_text(const std::string& type);

// How imgtool sign lays an image out for the bootloader the build has:
// the slot's size, the header's and the flash's write alignment, from a
// Zephyr build's devicetree (zephyr.dts: slot0_partition's reg, the
// flash's write-block-size) and .config (CONFIG_ROM_START_OFFSET, the
// header), or nRF Connect SDK's partition manager (pm.config:
// PM_MCUBOOT_PRIMARY_SIZE, PM_MCUBOOT_PAD_SIZE). Each "" where nothing
// says; `from` names what did.
struct McubootLayout {
    std::string slot_size, header_size, align, from;
};
McubootLayout mcuboot_layout(std::string_view dts, std::string_view config, std::string_view pm_config);

// One of MCUboot's published sample keys (root-rsa-2048.pem, root-ec-p256.pem
// and the others in its repository, copied into Zephyr's and NCS's trees),
// whose private half anyone can read: its name, by a piece of the key's
// own text, whatever the file is called; "" when not one.
std::string mcuboot_sample_key(std::string_view pem);

// A page on an image (the header and the TLVs), for a tab.
std::string mcuboot_markdown(const McubootImage& img, const std::string& name);

}  // namespace blit

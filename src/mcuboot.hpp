#pragma once

// MCUboot's images and slots (appmcuboot.cpp): an image's header (its
// version, sizes, flags), its TLVs (the hash, checked here; the signature's
// kind and the key's hash; encryption, a security counter, dependencies),
// and a slot's trailer (magic, image_ok, copy_done, swap_info), with what
// the bootloader will do at the next reset from the two slots' trailers
// (MCUboot's boot_swap_type table). Nothing here runs anything.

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

// A slot's trailer, read from its last bytes (BOOT_MAX_ALIGN 8).
struct McubootTrailer {
    bool magic = false;      // the good magic
    bool magic_erased = false;
    u8 image_ok = 0xFF, copy_done = 0xFF, swap_info = 0xFF;
};
constexpr size_t kMcubootTrailerTail = 48;  // (bytes to read from the slot's end)
McubootTrailer mcuboot_trailer(std::string_view tail);  // (the slot's last bytes, at least 48)

// What MCUboot will do at the next reset: "none", "test", "perm" or
// "revert", and that said plainly.
std::string mcuboot_swap_type(const McubootTrailer& primary, const McubootTrailer& secondary);
std::string mcuboot_swap_text(const std::string& type);

// A page on an image (the header and the TLVs), for a tab.
std::string mcuboot_markdown(const McubootImage& img, const std::string& name);

}  // namespace blit

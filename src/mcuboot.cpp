// MCUboot's images and slots, read (mcuboot.hpp).

#include "mcuboot.hpp"

#include <cstdio>
#include <cstring>

#include "sign.hpp"

namespace blit {

namespace {

constexpr u32 kImageMagic = 0x96f3b83d;
constexpr u16 kTlvInfo = 0x6907, kTlvProtInfo = 0x6908;
const u8 kTrailerMagic[16] = {0x77, 0xc2, 0x95, 0xf3, 0x60, 0xd2, 0xef, 0x7f, 0x35, 0x52, 0x50, 0x0f, 0x2c, 0xb6, 0x79, 0x80};

u16 le16(std::string_view b, size_t at) { return static_cast<u16>(static_cast<u8>(b[at]) | static_cast<u8>(b[at + 1]) << 8); }
u32 le32(std::string_view b, size_t at) { return le16(b, at) | static_cast<u32>(le16(b, at + 2)) << 16; }

std::string hexs(std::string_view b, size_t most = 64) {
    std::string out;
    char x[4];
    for (size_t i = 0; i < b.size() && i < most; ++i) {
        std::snprintf(x, sizeof x, "%02x", static_cast<u8>(b[i]));
        out += x;
    }
    if (b.size() > most) out += "\xE2\x80\xA6";
    return out;
}

std::string hex32(u32 v) {
    char b[16];
    std::snprintf(b, sizeof b, "0x%x", v);
    return b;
}

// The TLVs of one area (its info header at `at`): false if there is none.
bool read_area(std::string_view b, size_t at, u16 magic, bool prot, McubootImage* img, size_t* end) {
    if (at + 4 > b.size() || le16(b, at) != magic) return false;
    const size_t total = le16(b, at + 2);
    *end = at + total;
    if (*end > b.size() || total < 4) {
        img->problem = "its TLV area runs past the end of the bytes";
        *end = std::min(*end, b.size());
        return true;
    }
    for (size_t p = at + 4; p + 4 <= *end;) {
        McubootTlv t;
        t.type = le16(b, p), t.length = le16(b, p + 2), t.is_protected = prot;
        if (p + 4 + t.length > *end) {
            img->problem = "a TLV (" + mcuboot_tlv_name(t.type) + ") runs past its area";
            break;
        }
        t.data = std::string(b.substr(p + 4, t.length));
        img->tlvs.push_back(std::move(t));
        p += 4 + static_cast<size_t>(img->tlvs.back().length);
    }
    return true;
}

}  // namespace

std::string McubootImage::version() const {
    return std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(revision) + (build ? "+" + std::to_string(build) : std::string());
}

McubootImage mcuboot_image(std::string_view b, bool whole) {
    McubootImage img;
    if (b.size() < 32) {
        img.problem = "fewer than 32 bytes (an image header's)";
        return img;
    }
    if (le32(b, 0) != kImageMagic) {
        img.problem = le32(b, 0) == 0xFFFFFFFF ? "erased (no image)" : "no MCUboot image header (its magic is not 0x96f3b83d)";
        return img;
    }
    img.ok = true;
    img.load_addr = le32(b, 4), img.hdr_size = le16(b, 8), img.protect_tlv_size = le16(b, 10), img.img_size = le32(b, 12), img.flags = le32(b, 16);
    img.major = static_cast<u8>(b[20]), img.minor = static_cast<u8>(b[21]), img.revision = le16(b, 22), img.build = le32(b, 24);
    if (img.hdr_size < 32) {
        img.problem = "its header size (" + std::to_string(img.hdr_size) + ") is less than 32";
        return img;
    }
    if (!whole) return img;
    const size_t tlv = static_cast<size_t>(img.hdr_size) + img.img_size;
    if (tlv > b.size()) {
        img.problem = "the image runs past the end of the bytes (" + std::to_string(tlv) + " of " + std::to_string(b.size()) + ")";
        return img;
    }
    size_t at = tlv, end = tlv;
    if (img.protect_tlv_size) {
        if (!read_area(b, at, kTlvProtInfo, true, &img, &end)) img.problem = "no protected TLVs where the header says there are";
        at = tlv + img.protect_tlv_size;
    }
    if (!read_area(b, at, kTlvInfo, false, &img, &end) && img.problem.empty()) img.problem = "no TLVs after the image: not signed (imgtool sign adds them)";
    for (const McubootTlv& t : img.tlvs) {
        if (t.type != 0x10 || t.length != 32) continue;
        Sha256 h;
        h.add(b.data(), tlv + img.protect_tlv_size);
        u8 got[32];
        h.done(got);
        img.hash_checked = true;
        img.hash_good = std::memcmp(got, t.data.data(), 32) == 0;
        if (!img.hash_good && img.problem.empty()) img.problem = "its SHA-256 does not match its bytes (changed after signing, or cut short)";
    }
    return img;
}

std::string mcuboot_tlv_name(u16 type) {
    switch (type) {
        case 0x01: return "key hash";
        case 0x02: return "public key";
        case 0x10: return "SHA-256";
        case 0x11: return "SHA-384";
        case 0x12: return "SHA-512";
        case 0x20: return "RSA-2048 signature";
        case 0x21: return "ECDSA-224 signature";
        case 0x22: return "ECDSA signature";
        case 0x23: return "RSA-3072 signature";
        case 0x24: return "Ed25519 signature";
        case 0x25: return "pure signature";
        case 0x30: return "encryption key (RSA-2048)";
        case 0x31: return "encryption key (AES key wrap)";
        case 0x32: return "encryption key (ECIES P-256)";
        case 0x33: return "encryption key (ECIES X25519)";
        case 0x40: return "dependency";
        case 0x50: return "security counter";
        case 0x60: return "boot record";
        default: {
            char b[24];
            std::snprintf(b, sizeof b, "type 0x%02x", type);
            return b;
        }
    }
}

std::string mcuboot_flags(u32 flags) {
    static const std::pair<u32, const char*> kNames[] = {{0x01, "position-independent"}, {0x04, "encrypted (AES-128)"},     {0x08, "encrypted (AES-256)"},
                                                         {0x10, "non-bootable"},         {0x20, "loaded into RAM"},          {0x100, "fixed ROM address"},
                                                         {0x200, "compressed (LZMA1)"},  {0x400, "compressed (LZMA2)"},      {0x800, "compressed for ARM thumb"}};
    std::string out;
    u32 left = flags;
    for (const auto& [bit, name] : kNames)
        if (flags & bit) out += (out.empty() ? "" : ", ") + std::string(name), left &= ~bit;
    if (left) out += (out.empty() ? "" : ", ") + hex32(left);
    return out.empty() ? "none" : out;
}

McubootTrailer mcuboot_trailer(std::string_view tail) {
    McubootTrailer t;
    if (tail.size() < kMcubootTrailerTail) return t;
    const size_t end = tail.size();
    t.magic = std::memcmp(tail.data() + end - 16, kTrailerMagic, 16) == 0;
    t.magic_erased = tail.substr(end - 16).find_first_not_of('\xFF') == std::string_view::npos;
    t.image_ok = static_cast<u8>(tail[end - 16 - 8]);
    t.copy_done = static_cast<u8>(tail[end - 16 - 16]);
    t.swap_info = static_cast<u8>(tail[end - 16 - 24]);
    return t;
}

// MCUboot's boot_swap_tables: the secondary slot's good magic with
// image_ok unset is a test; set, for good; the primary's good magic with
// image_ok unset and copy_done set is a test not confirmed: back it goes.
std::string mcuboot_swap_type(const McubootTrailer& primary, const McubootTrailer& secondary) {
    if (secondary.magic && secondary.image_ok == 0xFF) return "test";
    if (secondary.magic && secondary.image_ok == 0x01) return "perm";
    if (primary.magic && primary.image_ok == 0xFF && primary.copy_done == 0x01) return "revert";
    return "none";
}

std::string mcuboot_swap_text(const std::string& type) {
    if (type == "test") return "At the next reset MCUboot swaps the secondary slot's image in, to test it: if it does not confirm itself (boot_set_confirmed), the reset after swaps back.";
    if (type == "perm") return "At the next reset MCUboot swaps the secondary slot's image in, for good.";
    if (type == "revert") return "The running image is on test and not confirmed: at the next reset MCUboot swaps the old one back.";
    return "At the next reset MCUboot boots the primary slot's image as it is (no swap pending).";
}

std::string mcuboot_markdown(const McubootImage& img, const std::string& name) {
    std::string md = "# " + name + "\n\n";
    if (!img.ok) return md + "Not an MCUboot image: " + img.problem + ".\n";
    md += "Version **" + img.version() + "**, " + std::to_string(img.img_size) + " bytes after a " + std::to_string(img.hdr_size) + "-byte header";
    if (img.load_addr) md += ", loaded at " + hex32(img.load_addr);
    md += ". Flags: " + mcuboot_flags(img.flags) + ".\n\n";
    if (!img.problem.empty()) md += "**Problem:** " + img.problem + ".\n\n";
    bool signed_ = false;
    for (const McubootTlv& t : img.tlvs) signed_ |= (t.type >= 0x20 && t.type <= 0x25);
    if (img.hash_checked) md += img.hash_good ? "Its SHA-256 matches its bytes. " : "Its SHA-256 does **not** match its bytes. ";
    md += signed_ ? "It is signed (the signature is checked by imgtool verify, with the key).\n\n" : "It is not signed.\n\n";
    if (img.tlvs.empty()) return md;
    md += "| TLV | Length | Protected | Value |\n|---|---|---|---|\n";
    for (const McubootTlv& t : img.tlvs) {
        std::string value = hexs(t.data, 32);
        if (t.type == 0x50 && t.length == 4) value = std::to_string(le32(t.data, 0));
        else if (t.type == 0x40 && t.length >= 12)
            value = "image " + std::to_string(static_cast<u8>(t.data[0])) + " at least " + std::to_string(static_cast<u8>(t.data[4])) + "." + std::to_string(static_cast<u8>(t.data[5])) + "." +
                    std::to_string(le16(t.data, 6));
        md += "| " + mcuboot_tlv_name(t.type) + " | " + std::to_string(t.length) + " | " + (t.is_protected ? "yes" : "") + " | `" + value + "` |\n";
    }
    return md;
}

}  // namespace blit

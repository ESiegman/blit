// MCUboot's images and slots (mcuboot.hpp): an image built here as imgtool
// lays one out (header, body, protected TLVs, TLVs with its SHA-256 and a
// signature), read back and its hash checked; one changed after signing;
// unsigned and erased ones; the slots' trailers and what MCUboot does next.
#include <cstdio>
#include <cstring>
#include <string>

#include "mcuboot.hpp"
#include "sign.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static void put16(std::string& b, u16 v) { b += static_cast<char>(v & 0xFF), b += static_cast<char>(v >> 8); }
static void put32(std::string& b, u32 v) { put16(b, static_cast<u16>(v)), put16(b, static_cast<u16>(v >> 16)); }

static std::string tlv(u16 type, const std::string& data) {
    std::string b;
    put16(b, type), put16(b, static_cast<u16>(data.size()));
    return b + data;
}

// A signed image: version 1.2.3+4, a 0x200-byte header, a security counter
// protected, then its SHA-256, key hash and an ECDSA signature.
static std::string image(bool sign = true, u32 flags = 0) {
    const std::string body(1000, '\x5A');
    const std::string prot = tlv(0x50, std::string("\x07\x00\x00\x00", 4));
    std::string b;
    put32(b, 0x96f3b83d), put32(b, 0), put16(b, 0x200), put16(b, static_cast<u16>(sign ? 4 + prot.size() : 0)), put32(b, static_cast<u32>(body.size())), put32(b, flags);
    b += static_cast<char>(1), b += static_cast<char>(2), put16(b, 3), put32(b, 4), put32(b, 0);
    b.resize(0x200, '\0');
    b += body;
    if (!sign) return b;
    put16(b, 0x6908), put16(b, static_cast<u16>(4 + prot.size()));
    b += prot;
    Sha256 h;
    h.add(b.data(), b.size());
    u8 sum[32];
    h.done(sum);
    const std::string tlvs = tlv(0x10, std::string(reinterpret_cast<char*>(sum), 32)) + tlv(0x01, std::string(32, '\x11')) + tlv(0x22, std::string(70, '\x22'));
    put16(b, 0x6907), put16(b, static_cast<u16>(4 + tlvs.size()));
    return b + tlvs;
}

static std::string trailer(bool magic, u8 image_ok, u8 copy_done) {
    std::string t(48, '\xFF');
    if (magic) std::memcpy(&t[32], "\x77\xc2\x95\xf3\x60\xd2\xef\x7f\x35\x52\x50\x0f\x2c\xb6\x79\x80", 16);
    t[48 - 16 - 8] = static_cast<char>(image_ok);
    t[48 - 16 - 16] = static_cast<char>(copy_done);
    return t;
}

int main() {
    const McubootImage img = mcuboot_image(image());
    check("read", std::string(img.ok ? "ok " : "not ") + img.version() + " " + std::to_string(img.hdr_size) + " " + std::to_string(img.img_size) + " " + img.problem, "ok 1.2.3+4 512 1000 ");
    std::string kinds;
    for (const McubootTlv& t : img.tlvs) kinds += (kinds.empty() ? "" : ", ") + mcuboot_tlv_name(t.type) + (t.is_protected ? " (protected)" : "");
    check("its TLVs", kinds, "security counter (protected), SHA-256, key hash, ECDSA signature");
    check("its hash", img.hash_checked && img.hash_good ? "good" : "bad", "good");
    std::string changed = image();
    changed[0x200 + 10] = 'X';
    const McubootImage bad = mcuboot_image(changed);
    check("changed after signing", bad.hash_good ? "good" : bad.problem, "its SHA-256 does not match its bytes (changed after signing, or cut short)");
    check("not signed", mcuboot_image(image(false)).problem, "no TLVs after the image: not signed (imgtool sign adds them)");
    check("erased", mcuboot_image(std::string(64, '\xFF')).problem, "erased (no image)");
    check("cut short", mcuboot_image(image().substr(0, 700)).problem, "the image runs past the end of the bytes (1512 of 700)");
    check("a header alone", mcuboot_image(image().substr(0, 32), false).version(), "1.2.3+4");
    check("flags", mcuboot_flags(0x14), "encrypted (AES-128), non-bootable");
    const std::string md = mcuboot_markdown(img, "app.signed.bin");
    check("the page", md.substr(0, md.find("\n| TLV")),
          "# app.signed.bin\n\nVersion **1.2.3+4**, 1000 bytes after a 512-byte header. Flags: none.\n\nIts SHA-256 matches its bytes. It is signed (the signature is checked by imgtool verify, with the key).\n");
    check("the counter's row", md.find("| security counter | 4 | yes | `7` |") != std::string::npos ? "yes" : md, "yes");

    const McubootTrailer none = mcuboot_trailer(std::string(48, '\xFF'));
    check("erased trailer", std::string(none.magic ? "magic" : "") + (none.magic_erased ? "erased" : ""), "erased");
    check("nothing pending", mcuboot_swap_type(none, none), "none");
    check("a test upgrade", mcuboot_swap_type(none, mcuboot_trailer(trailer(true, 0xFF, 0xFF))), "test");
    check("a permanent one", mcuboot_swap_type(none, mcuboot_trailer(trailer(true, 0x01, 0xFF))), "perm");
    check("on test, not confirmed", mcuboot_swap_type(mcuboot_trailer(trailer(true, 0xFF, 0x01)), none), "revert");
    check("confirmed", mcuboot_swap_type(mcuboot_trailer(trailer(true, 0x01, 0x01)), none), "none");
    // A bootloader that writes 16 or 32 bytes at a time: said in its magic,
    // each field that much further from the end.
    for (const u32 align : {16u, 32u}) {
        const std::string a = " (" + std::to_string(align) + ")";
        const std::string both(size_t{align} * 6, '\xFF');
        const size_t end = both.size(), ok = align == 16 ? 32 : 64;
        const auto slot = [&](u8 image_ok, u8 copy_done, u8 swap_info) {
            std::string t = both;
            t[end - 16] = static_cast<char>(align), t[end - 15] = 0;
            std::memcpy(&t[end - 14], "\x2d\xe1\x5d\x29\x41\x0b\x8d\x77\x67\x9c\x11\x0f\x1f\x8a", 14);
            t[end - ok] = static_cast<char>(image_ok), t[end - ok - align] = static_cast<char>(copy_done), t[end - ok - size_t{2} * align] = static_cast<char>(swap_info);
            return t;
        };
        const McubootTrailer t = mcuboot_trailer(slot(0x01, 0x02, 0x03));
        check("its magic" + a, std::to_string(t.magic) + " " + std::to_string(t.align), "1 " + std::to_string(align));
        check("its fields" + a, std::to_string(t.image_ok) + " " + std::to_string(t.copy_done) + " " + std::to_string(t.swap_info), "1 2 3");
        check("a test upgrade" + a, mcuboot_swap_type(none, mcuboot_trailer(slot(0xFF, 0xFF, 0xFF))), "test");
        check("on test, not confirmed" + a, mcuboot_swap_type(mcuboot_trailer(slot(0xFF, 0x01, 0xFF)), none), "revert");
        // (No magic there: by the build's alignment, where that is known.)
        std::string bare = slot(0x01, 0x01, 0xFF);
        std::fill(bare.end() - 16, bare.end(), '\xFF');
        check("the build's alignment" + a, std::to_string(mcuboot_trailer(bare, align).image_ok) + " " + std::to_string(mcuboot_trailer(bare).image_ok), "1 255");
    }
    check("an alignment it does not know: no good magic", mcuboot_trailer(std::string(200, '\xFF') + std::string("\x40\x00\x2d\xe1\x5d\x29\x41\x0b\x8d\x77\x67\x9c\x11\x0f\x1f\x8a", 16)).magic ? "good" : "no", "no");
    // imgtool's layout from a Zephyr build, and from NCS's partition manager.
    {
        const McubootLayout z = mcuboot_layout("flash0: flash@0 {\n\twrite-block-size = < 0x4 >;\n\tslot0_partition: partition@c000 {\n\t\tlabel = \"image-0\";\n\t\treg = < 0xc000 0x76000 >;\n\t};\n",
                                               "CONFIG_ROM_START_OFFSET=0x800\n", "");
        check("zephyr: slot, header, align", z.slot_size + " " + z.header_size + " " + z.align + " " + z.from, "0x76000 0x800 4 zephyr.dts");
        const McubootLayout pm = mcuboot_layout("", "", "PM_MCUBOOT_PRIMARY_SIZE=0xf0000\nPM_MCUBOOT_PAD_SIZE=0x200\n");
        check("pm.config", pm.slot_size + " " + pm.header_size + " " + pm.from, "0xf0000 0x200 pm.config");
        check("nothing says", mcuboot_layout("", "", "").slot_size, "");
    }
    // MCUboot's sample keys, by their text, whatever their files are called.
    check("sample key", mcuboot_sample_key("-----BEGIN EC PRIVATE KEY-----\nMHcCAQEEINeY1S+DASQ701QrflXtTHRhGQCw+VBagk/h6OwGO8/xoAoGCCqGSM49\n-----END EC PRIVATE KEY-----\n"),
          "root-ec-p256.pem");
    check("a key of one's own", mcuboot_sample_key("-----BEGIN EC PRIVATE KEY-----\nMHcCAQEEIBx0ae1W7lnQe8r1tCXnUsEyqk4w2S9yPcT0l4VbYZmXoAoGCCqGSM49\n-----END EC PRIVATE KEY-----\n"), "");
    if (!failed) std::printf("mcuboot: all passed\n");
    return failed ? 1 : 0;
}

// ESP32 secure boot and flash encryption, checked (secboot.hpp).

#include "secboot.hpp"

#include <bit>
#include <cstdlib>

namespace blit {

namespace {

std::string sdk(std::string_view text, std::string_view key) {
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view l = text.substr(at, nl - at);
        at = nl + 1;
        if (l.starts_with(key) && l.size() > key.size() && l[key.size()] == '=') {
            std::string v(l.substr(key.size() + 1));
            while (!v.empty() && (v.back() == '\r' || v.back() == ' ')) v.pop_back();
            if (v.size() >= 2 && v.front() == '"' && v.back() == '"') v = v.substr(1, v.size() - 2);
            return v;
        }
    }
    return {};
}

bool yes(std::string_view text, std::string_view key) { return sdk(text, key) == "y"; }

const BoardValue* fuse(const std::vector<BoardValue>& fuses, std::string_view name) {
    for (const BoardValue& v : fuses)
        if (v.name == name) return &v;
    return nullptr;
}

// The bits set in a count's value ("0b0000011", "3", "0x3").
int bits(std::string_view v) {
    if (v.starts_with("0b")) {
        int n = 0;
        for (const char c : v.substr(2)) n += c == '1';
        return n;
    }
    return std::popcount(static_cast<unsigned>(std::strtoul(std::string(v).c_str(), nullptr, 0)));
}

// Encryption is off, and turning it on burns the last bit of its count.
bool last_turn(const SecReport& r) { return r.chip_fe == 0 && r.crypt_flips_left == 1; }

}  // namespace

int efuse_on(const std::vector<BoardValue>& fuses, std::string_view name) {
    const BoardValue* f = fuse(fuses, name);
    if (!f) return -1;
    const std::string& v = f->value;
    if (v.starts_with("True") || v.starts_with("Enable")) return 1;
    if (v.starts_with("False") || v.starts_with("Disable")) return 0;
    if (name.ends_with("CRYPT_CNT")) return bits(v) % 2;  // (odd: on)
    return std::strtol(v.c_str(), nullptr, 0) != 0;
}

SecReport secboot_check(const SecInputs& in) {
    SecReport r;
    const std::string_view s = in.sdkconfig;
    auto say = [&r](int level, std::string text) { r.findings.push_back({level, std::move(text)}); };
    r.sb = yes(s, "CONFIG_SECURE_BOOT");
    r.sb_v2 = yes(s, "CONFIG_SECURE_BOOT_V2_ENABLED");
    r.signed_apps = r.sb || yes(s, "CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT");
    r.fe = yes(s, "CONFIG_SECURE_FLASH_ENC_ENABLED");
    r.fe_release = yes(s, "CONFIG_SECURE_FLASH_ENCRYPTION_MODE_RELEASE");
    r.insecure = yes(s, "CONFIG_SECURE_BOOT_INSECURE") || yes(s, "CONFIG_SECURE_FLASH_UART_BOOTLOADER_ALLOW_ENC") || yes(s, "CONFIG_SECURE_BOOT_ALLOW_JTAG");
    const bool esp32 = in.chip == "esp32";
    const bool builds_signed = r.signed_apps && sdk(s, "CONFIG_SECURE_BOOT_BUILD_SIGNED_BINARIES") != "n";

    // The chip.
    if (in.efuses_read) {
        r.chip_sb = esp32 ? std::max(efuse_on(in.efuses, "ABS_DONE_0"), efuse_on(in.efuses, "ABS_DONE_1")) : efuse_on(in.efuses, "SECURE_BOOT_EN");
        const char* cnt = esp32 ? "FLASH_CRYPT_CNT" : "SPI_BOOT_CRYPT_CNT";
        r.chip_fe = efuse_on(in.efuses, cnt);
        if (const BoardValue* f = fuse(in.efuses, cnt)) {
            const int width = esp32 ? 7 : 3, set = bits(f->value);
            r.crypt_flips_left = f->writable ? width - set : 0;
        }
        r.chip_dl_off = std::max(efuse_on(in.efuses, "DIS_DOWNLOAD_MODE"), efuse_on(in.efuses, "UART_DOWNLOAD_DIS"));
    }

    // Asked for, against what the chip has.
    if (r.chip_sb == 1 && !r.sb)
        say(2, "The chip has secure boot burnt, and this project builds without it: a bootloader flashed from this build will not boot. The board looks dead until a bootloader signed with its key is flashed.");
    if (r.chip_fe == 1 && !r.fe)
        say(2, "The chip encrypts its flash, and this project does not: images flashed from this build are plaintext the chip reads as ciphertext, and do not boot. Turn flash encryption on in the project (the same mode), or flash with esptool --encrypt in development mode.");
    if (r.sb && r.chip_sb == 0)
        say(2, "At the next boot of a bootloader from this build, the chip burns secure boot on for good: from then only images signed with " +
                   (in.key_path.empty() ? std::string("the signing key") : in.key_path) + " boot. Lose that key and the board can never be updated again.");
    if (r.fe && r.chip_fe == 0)
        say(r.fe_release || last_turn(r) ? 2 : 1, std::string("At the next boot, the chip encrypts its flash in place and burns its key") +
                                      (r.fe_release ? ", in release mode: for good. Plaintext flashing over serial stops working; updates come by OTA (or flashing with a key you generated and kept, if you did)."
                                       : last_turn(r)  ? ", with the last turn of its count: for good, development mode or not."
                                                       : ", in development mode: it can be turned off again, a limited number of times (each turn burns a bit)."));
    // (An odd count is on: the last turn, all its bits set, always turns it on.)
    if (r.chip_fe == 1 && r.crypt_flips_left == 0) say(2, "The flash encryption count is used up (or write-protected): flash encryption cannot be turned off on this chip.");
    if (last_turn(r)) say(r.fe ? 2 : 1, "One turn of the flash encryption count is left: once flash encryption is turned on again, it cannot be turned off.");
    if (r.chip_dl_off == 1) say(1, "UART download mode is disabled on this chip: esptool cannot flash it over serial any more (OTA, or JTAG if that is still on).");
    if (r.sb && r.fe && r.fe_release && !r.insecure && r.chip_sb == 0 && r.chip_fe == 0)
        say(2, "Secure boot and release-mode flash encryption together, both burnt at the next boot: test the image (and its OTA updates) on a board you can lose first.");

    // The key.
    if (r.signed_apps) {
        if (r.sb && !r.sb_v2 && !esp32) say(2, "Secure boot v1 is for the original ESP32 only: use v2 (CONFIG_SECURE_BOOT_V2_ENABLED).");
        if (esp32 && r.sb_v2) say(1, "Secure boot v2 on the original ESP32 needs chip revision 3 or later (ESP32-D0WD-V3); earlier ones have v1 only.");
        if (builds_signed && !in.key_exists)
            say(2, "The signing key " + (in.key_path.empty() ? std::string("(CONFIG_SECURE_BOOT_SIGNING_KEY)") : in.key_path) +
                       " is not there: the build fails. Make one with \"Make a secure boot signing key (espsecure)\", and keep it somewhere safe.");
        if (in.key_in_git) say(2, "The signing key is in git: anyone with the repository can sign firmware your boards accept. Take it out (git rm --cached), and out of the history.");
        else if (in.key_exists && in.key_in_project && !in.key_ignored)
            say(1, "The signing key is in the project's folder and not in .gitignore: one git add -A and it is in the repository.");
        if (!builds_signed) say(1, "The build does not sign its images (CONFIG_SECURE_BOOT_BUILD_SIGNED_BINARIES=n): sign them with espsecure sign_data before flashing.");
    }
    if (r.insecure) say(1, "Insecure options are on (CONFIG_SECURE_BOOT_INSECURE, UART bootloader encryption, or JTAG left on): fine on a bench, not for boards that ship.");
    if (r.sb && in.table_offset < 0xD000)
        say(1, "The partition table is at " + std::to_string(in.table_offset / 1024) +
                   " KB: a secure boot bootloader is larger, and the build's bootloader size check may fail. ESP-IDF's docs move the table to 0xD000 or later (CONFIG_PARTITION_TABLE_OFFSET).");
    if (r.fe) {
        for (const auto& [name, enc] : in.parts)
            if (enc && (name == "nvs" || name.find("nvs") != std::string::npos))
                say(2, "Partition " + name + " is marked encrypted: NVS cannot be, its pages are rewritten a word at a time. Use NVS encryption instead (CONFIG_NVS_ENCRYPTION, an nvs_keys partition).");
        if (!yes(s, "CONFIG_NVS_ENCRYPTION")) say(1, "NVS is not encrypted by flash encryption: what it keeps (Wi-Fi credentials) is readable off the flash unless NVS encryption is on (CONFIG_NVS_ENCRYPTION).");
    }
    if (!r.sb && !r.fe && !r.signed_apps && r.chip_sb != 1 && r.chip_fe != 1)
        say(0, "Neither secure boot nor flash encryption is asked for, nor burnt on the chip" + std::string(in.efuses_read ? "" : " (as far as the project says: the chip's eFuses were not read)") + ".");
    return r;
}

std::string secboot_flash_effect(const SecReport& r, const SecInputs& in, bool* for_good) {
    *for_good = false;
    std::string out;
    auto add = [&out](const std::string& s) { out += (out.empty() ? "" : "; and ") + s; };
    if (r.sb && r.chip_sb != 1) {
        *for_good = true;
        add("the bootloader burns secure boot on for good: from then on only images signed with " + (in.key_path.empty() ? std::string("the signing key") : in.key_path) +
            " boot, and losing that key leaves the board unable to take new firmware");
    }
    if (r.fe && r.chip_fe != 1) {
        if (r.fe_release || last_turn(r)) *for_good = true;
        add(r.fe_release ? std::string("the chip encrypts its flash and burns its key in release mode, for good: flashing it over serial stops working")
            : last_turn(r) ? std::string("the chip encrypts its flash and burns its key with the last turn of its count, for good: it cannot be turned off again")
                         : std::string("the chip encrypts its flash and burns its key (development mode: it can be turned off again only a few times)"));
    }
    return out.empty() ? out : "At its first boot, " + out;
}

std::string secboot_markdown(const SecReport& r, const SecInputs& in) {
    auto tri = [](int v) { return v < 0 ? std::string("not read") : v ? std::string("**on**") : std::string("off"); };
    std::string md = "# Secure boot and flash encryption\n\n";
    md += "| | The project asks | The chip has |\n|---|---|---|\n";
    md += "| Secure boot | " + std::string(r.sb ? (r.sb_v2 ? "**v2**" : "**v1**") : r.signed_apps ? "signed apps, no secure boot" : "off") + " | " + tri(r.chip_sb) + " |\n";
    md += "| Flash encryption | " + std::string(r.fe ? (r.fe_release ? "**release mode**" : "**development mode**") : "off") + " | " + tri(r.chip_fe) +
          (r.crypt_flips_left >= 0 && r.chip_fe >= 0 ? " (" + std::to_string(r.crypt_flips_left) + " turns left)" : std::string()) + " |\n";
    md += "| UART download mode | | " + std::string(r.chip_dl_off < 0 ? "not read" : r.chip_dl_off ? "**disabled**" : "on") + " |\n\n";
    if (!in.efuses_read) md += "The chip's eFuses were not read" + (in.efuses_why.empty() ? std::string(".") : ": " + in.efuses_why + ".") + "\n\n";
    if (!in.key_path.empty()) md += "Signing key: `" + in.key_path + "`" + (in.key_exists ? "" : " (not there)") + ".\n\n";
    for (const SecFinding& f : r.findings) md += std::string(f.level == 2 ? "- **Danger:** " : f.level == 1 ? "- **Note:** " : "- ") + f.text + "\n";
    md += "\nNothing here burns eFuses. To burn them by hand: espefuse (its summary first), as ESP-IDF's security guides say.\n";
    return md;
}

}  // namespace blit

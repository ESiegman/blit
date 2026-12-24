// ESP32 secure boot and flash encryption, checked (secboot.hpp): what the
// project asks against what the chip has burnt, and the findings that
// matter most: a chip that will not boot this build, a key in git, a key
// that is not there, burns at the next boot.
#include <cstdio>
#include <string>

#include "secboot.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string levels(const SecReport& r) {
    std::string out;
    for (const SecFinding& f : r.findings) out += std::to_string(f.level) + ":" + f.text.substr(0, 40) + " | ";
    return out;
}

static bool has(const SecReport& r, int level, const std::string& start) {
    for (const SecFinding& f : r.findings)
        if (f.level == level && f.text.starts_with(start)) return true;
    return false;
}

int main() {
    SecInputs in;
    in.chip = "esp32s3";
    in.sdkconfig = "CONFIG_IDF_TARGET=\"esp32s3\"\n";
    check("nothing asked, chip not read", levels(secboot_check(in)), "0:Neither secure boot nor flash encryption | ");

    // The chip has secure boot and encryption; the project neither.
    in.efuses_read = true;
    in.efuses = {{"Security fuses", "SECURE_BOOT_EN", "True", "", false}, {"Security fuses", "SPI_BOOT_CRYPT_CNT", "Enable", "", true}};
    in.efuses.back().value = "0b001";
    SecReport r = secboot_check(in);
    check("the chip's state", std::to_string(r.chip_sb) + " " + std::to_string(r.chip_fe) + " " + std::to_string(r.crypt_flips_left), "1 1 2");
    check("this build will not boot there", has(r, 2, "The chip has secure boot burnt") && has(r, 2, "The chip encrypts its flash") ? "yes" : levels(r), "yes");

    // The project asks for v2 and release-mode encryption; the chip has nothing yet; the key is in git.
    in.efuses = {{"Security fuses", "SECURE_BOOT_EN", "False", "", true}, {"Security fuses", "SPI_BOOT_CRYPT_CNT", "Disable", "", true}};
    in.sdkconfig = "CONFIG_SECURE_BOOT=y\nCONFIG_SECURE_BOOT_V2_ENABLED=y\nCONFIG_SECURE_BOOT_SIGNING_KEY=\"secure_boot_signing_key.pem\"\nCONFIG_SECURE_FLASH_ENC_ENABLED=y\n"
                   "CONFIG_SECURE_FLASH_ENCRYPTION_MODE_RELEASE=y\nCONFIG_PARTITION_TABLE_OFFSET=0x8000\n";
    in.key_path = "/p/secure_boot_signing_key.pem", in.key_exists = true, in.key_in_project = true, in.key_in_git = true;
    in.parts = {{"nvs", true}, {"storage", false}};
    r = secboot_check(in);
    check("burns at the next boot", has(r, 2, "At the next boot of a bootloader from this build, the chip burns secure boot") && has(r, 2, "At the next boot, the chip encrypts its flash in place and burns its key, in release mode") ? "yes" : levels(r), "yes");
    check("both together", has(r, 2, "Secure boot and release-mode flash encryption together") ? "yes" : levels(r), "yes");
    check("the key in git", has(r, 2, "The signing key is in git") ? "yes" : levels(r), "yes");
    check("the table too early", has(r, 1, "The partition table is at 32 KB") ? "yes" : levels(r), "yes");
    check("nvs marked encrypted", has(r, 2, "Partition nvs is marked encrypted") ? "yes" : levels(r), "yes");
    check("NVS not encrypted", has(r, 1, "NVS is not encrypted") ? "yes" : levels(r), "yes");

    // What a flash of this build is asked about first: both burn for good;
    // none once the chip has them; development mode is asked, not for good.
    {
        SecInputs f;
        f.chip = "esp32s3";
        f.sdkconfig = "CONFIG_SECURE_BOOT=y\nCONFIG_SECURE_BOOT_V2_ENABLED=y\nCONFIG_SECURE_FLASH_ENC_ENABLED=y\nCONFIG_SECURE_FLASH_ENCRYPTION_MODE_RELEASE=y\n";
        bool for_good = false;
        const std::string e = secboot_flash_effect(secboot_check(f), f, &for_good);
        check("a flash: secure boot and release encryption, for good", e.substr(0, 63) + (for_good ? " | for good" : ""), "At its first boot, the bootloader burns secure boot on for good | for good");
        check("(both said)", e.find("release mode, for good") != std::string::npos ? "yes" : e, "yes");
        f.efuses_read = true;
        f.efuses = {{"Security fuses", "SECURE_BOOT_EN", "True", "", false}, {"Security fuses", "SPI_BOOT_CRYPT_CNT", "0b001", "", true}};
        const std::string had = secboot_flash_effect(secboot_check(f), f, &for_good);
        check("a flash: the chip has both already", had + (for_good ? "for good" : ""), "");
        f.efuses_read = false, f.efuses.clear();
        f.sdkconfig = "CONFIG_SECURE_FLASH_ENC_ENABLED=y\nCONFIG_SECURE_FLASH_ENCRYPTION_MODE_DEVELOPMENT=y\n";
        const std::string dev = secboot_flash_effect(secboot_check(f), f, &for_good);
        check("a flash: development-mode encryption, asked, not for good", (for_good ? "for good " : "") + dev.substr(0, 60), "At its first boot, the chip encrypts its flash and burns its");
        f.efuses_read = true;
        f.efuses = {{"Security fuses", "SPI_BOOT_CRYPT_CNT", "0b011", "", true}};
        const std::string last = secboot_flash_effect(secboot_check(f), f, &for_good);
        check("a flash: development mode with one turn left, for good", (for_good ? "for good " : "") + last, "for good At its first boot, the chip encrypts its flash and burns its key with the last turn of its count, for good: it cannot be turned off again");
        f.efuses_read = false, f.efuses.clear();
        f.sdkconfig = "CONFIG_IDF_TARGET=\"esp32s3\"\n";
        check("a flash: neither", secboot_flash_effect(secboot_check(f), f, &for_good), "");
    }

    // The key not there; development mode with one turn left.
    in.key_exists = false, in.key_in_git = false;
    in.sdkconfig = "CONFIG_SECURE_BOOT=y\nCONFIG_SECURE_BOOT_V2_ENABLED=y\nCONFIG_SECURE_BOOT_SIGNING_KEY=\"k.pem\"\nCONFIG_SECURE_FLASH_ENC_ENABLED=y\nCONFIG_PARTITION_TABLE_OFFSET=0xD000\nCONFIG_NVS_ENCRYPTION=y\n";
    in.parts.clear();
    in.efuses = {{"Security fuses", "SECURE_BOOT_EN", "True", "", false}, {"Security fuses", "SPI_BOOT_CRYPT_CNT", "0b011", "", true}};
    r = secboot_check(in);
    check("a key not there", has(r, 2, "The signing key /p/secure_boot_signing_key.pem is not there") ? "yes" : levels(r), "yes");
    check("two bits: even, encryption off, one turn left", std::to_string(r.chip_fe) + " " + std::to_string(r.crypt_flips_left), "0 1");
    check("turning it on is for good, and not said to be undone", has(r, 2, "One turn of the flash encryption count is left") && has(r, 2, "At the next boot, the chip encrypts its flash in place and burns its key, with the last turn") && levels(r).find("can be turned off again") == std::string::npos ? "yes" : levels(r), "yes");
    in.efuses.back().value = "0b001";
    check("on, two turns left: no warning about them", levels(secboot_check(in)).find("count") == std::string::npos ? "yes" : levels(secboot_check(in)), "yes");
    in.efuses.back().value = "0b111";
    r = secboot_check(in);
    check("all three bits: on, and for good", has(r, 2, "The flash encryption count is used up") ? "yes" : levels(r), "yes");

    // The original ESP32's fuses.
    in.chip = "esp32";
    in.efuses = {{"Security fuses", "ABS_DONE_1", "True", "", false}, {"Security fuses", "FLASH_CRYPT_CNT", "0b0000001", "", true}, {"Config fuses", "UART_DOWNLOAD_DIS", "True", "", false}};
    r = secboot_check(in);
    check("ESP32: secure boot v2's fuse, an odd count, download mode off", std::to_string(r.chip_sb) + " " + std::to_string(r.chip_fe) + " " + std::to_string(r.crypt_flips_left) + " " + std::to_string(r.chip_dl_off), "1 1 6 1");
    check("the page's table", secboot_markdown(r, in).substr(0, 200).find("| Secure boot | **v2** | **on** |") != std::string::npos ? "yes" : secboot_markdown(r, in), "yes");
    if (!failed) std::printf("secboot: all passed\n");
    return failed ? 1 : 0;
}

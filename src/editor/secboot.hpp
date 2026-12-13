#pragma once

// ESP32 secure boot and flash encryption, checked (appsecboot.cpp): what
// the project's sdkconfig asks for (secure boot v1 or v2, signed apps,
// flash encryption in development or release mode, the insecure options),
// its signing key (there, kept out of git), its partition table, and what
// the chip's eFuses already have burnt (espefuse summary), side by side;
// then what will happen at the next flash and the next boot, and what
// would lock the chip, plainly. Nothing here burns or writes anything.

#include <string>
#include <string_view>
#include <vector>

#include "boardactions.hpp"
#include "common.hpp"

namespace blit {

struct SecInputs {
    std::string sdkconfig;
    std::string chip;               // "esp32", "esp32s3", "esp32c6" ("" not known)
    std::string key_path;           // the signing key, as sdkconfig names it (made whole)
    bool key_exists = false, key_in_git = false, key_ignored = false, key_in_project = false;
    u32 table_offset = 0x8000;
    std::vector<std::pair<std::string, bool>> parts;  // (name, marked encrypted) of the table's data partitions
    bool efuses_read = false;
    std::string efuses_why;         // why they were not read
    std::vector<BoardValue> efuses;
};

struct SecFinding {
    int level = 0;  // 0: so it is; 1: worth knowing; 2: can lock the chip or leave it open
    std::string text;
};

struct SecReport {
    // What is asked for, and what the chip has.
    bool sb = false, sb_v2 = false, signed_apps = false, fe = false, fe_release = false, insecure = false;
    int chip_sb = -1, chip_fe = -1, chip_dl_off = -1;  // (-1: not known; 0 no; 1 yes)
    int crypt_flips_left = -1;
    std::vector<SecFinding> findings;
};
SecReport secboot_check(const SecInputs& in);
// What flashing this build does to the chip at its first boot that should
// be asked about first, in words ("" nothing): secure boot burnt on, flash
// encryption's key burnt (each unless the eFuses read say it already is).
// for_good: it cannot be undone (secure boot; release-mode encryption), so
// it is refused unless the board allows what cannot be undone.
std::string secboot_flash_effect(const SecReport& r, const SecInputs& in, bool* for_good);
std::string secboot_markdown(const SecReport& r, const SecInputs& in);

// An eFuse's value read as on or off ("True", "Enable", 1, an odd count of
// bits for FLASH_CRYPT_CNT); -1 when it is not there.
int efuse_on(const std::vector<BoardValue>& fuses, std::string_view name);

}  // namespace blit

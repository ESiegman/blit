// "Check secure boot and flash encryption (ESP-IDF)" (secboot.hpp): the
// project's sdkconfig, signing key and partition table, and the chip's
// eFuses read with espefuse summary (when there is a board to read), on a
// page. "Make a secure boot signing key (espsecure)" makes the key
// sdkconfig names, never over one that is there. Nothing burns an eFuse.

#include <cstdio>
#include <memory>

#include "appesp.hpp"
#include "boardactions.hpp"
#include "build.hpp"
#include "espparts.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "secboot.hpp"

namespace blit {

namespace {

std::string sdk_key_path(const std::string& sdk, const std::string& root) {
    std::string k = sdkconfig_value(sdk, "CONFIG_SECURE_BOOT_SIGNING_KEY");
    if (k.empty()) return {};
    return k[0] == '/' ? k : root + "/" + k;
}

}  // namespace

void EspFeature::secboot_show() {
    const std::string root = workspace_.work_root();
    std::string sdk;
    if (root.empty() || !fs_read(root + "/sdkconfig", &sdk, 1 << 20)) return status_.notify("No sdkconfig here: open an ESP-IDF project's folder (and build or configure it once)", 1);
    auto in = std::make_shared<SecInputs>();
    in->sdkconfig = sdk;
    std::string chip, port;
    board(&chip, &port);
    in->chip = chip;
    in->key_path = sdk_key_path(sdk, root);
    if (!in->key_path.empty()) {
        in->key_exists = fs_kind(in->key_path) == 1;
        in->key_in_project = in->key_path.starts_with(root + "/");
    }
    if (const std::string o = sdkconfig_value(sdk, "CONFIG_PARTITION_TABLE_OFFSET"); !o.empty()) in->table_offset = static_cast<u32>(std::strtoul(o.c_str(), nullptr, 0));
    {
        std::vector<EspPart> parts;
        std::vector<std::string> errors;
        std::string from;
        u32 flash = 0;
        // (quietly: a project with no table of its own has ESP-IDF's, which marks nothing)
        std::string text;
        if (sdkconfig_value(sdk, "CONFIG_PARTITION_TABLE_CUSTOM") == "y" && fs_read(root + "/" + sdkconfig_value(sdk, "CONFIG_PARTITION_TABLE_CUSTOM_FILENAME"), &text))
            for (const EspPart& p : esp_parts_csv(text, flash, &errors)) in->parts.emplace_back(p.name, p.encrypted);
        (void)from;
    }
    auto show = [this, in] { panels_.open_page("Secure boot and flash encryption", secboot_markdown(secboot_check(*in), *in)); };
    // The key in git, or kept out of it: git's own answers.
    auto then_efuses = [this, in, chip, port, root, show] {
        if (chip.empty() || !chip.starts_with("esp32")) {
            in->efuses_why = "no ESP32 board in the run configurations";
            return show();
        }
        status_.notify("Reading the chip's eFuses (espefuse summary)\xE2\x80\xA6");
        const std::string cmd = "if command -v espefuse >/dev/null 2>&1; then E=espefuse; elif command -v espefuse.py >/dev/null 2>&1; then E=espefuse.py; else echo 'espefuse is not installed' >&2; exit 127; fi; "
                                "\"$E\" --chip " + sh_word(chip) + (port.empty() ? std::string() : " -p " + sh_word(port)) + " summary";
        tasks_.host_run({}, {"sh", "-c", cmd}, root, [this, in, show](int code, const std::string& out, const std::string& err) {
            status_.unnotify("Reading the chip's eFuses (espefuse summary)\xE2\x80\xA6");
            if (code == 0) {
                in->efuses = parse_efuses(out);
                in->efuses_read = !in->efuses.empty();
                if (!in->efuses_read) in->efuses_why = "espefuse's summary had no fuses in it";
            } else {
                std::string why = tool_error_line(err);
                if (why.empty()) why = tool_error_line(out);
                in->efuses_why = code == 127 ? std::string("espefuse is not installed") : "espefuse could not reach the board" + (why.empty() ? std::string() : " (" + why + ")");
            }
            show();
        });
    };
    if (!in->key_exists || !in->key_in_project) return then_efuses();
    const std::string rel = in->key_path.substr(root.size() + 1);
    tasks_.host_run({}, {"git", "ls-files", "--error-unmatch", "--", git_pathspec(rel)}, root, [this, in, rel, root, then_efuses](int code, const std::string&, const std::string&) {
        in->key_in_git = code == 0;
        tasks_.host_run({}, {"git", "check-ignore", "-q", "--", rel}, root, [in, then_efuses](int c2, const std::string&, const std::string&) {
            in->key_ignored = c2 == 0;
            then_efuses();
        });
    });
}

void EspFeature::secboot_make_key() {
    const std::string root = workspace_.work_root();
    std::string sdk;
    if (root.empty() || !fs_read(root + "/sdkconfig", &sdk, 1 << 20)) return status_.notify("No sdkconfig here: open an ESP-IDF project's folder", 1);
    std::string key = sdk_key_path(sdk, root);
    if (key.empty()) key = root + "/secure_boot_signing_key.pem";
    if (fs_kind(key) == 1) return status_.notify(key + " is there already: blit does not make a key over one (boards may trust it)", 1);
    const bool v2 = sdkconfig_value(sdk, "CONFIG_SECURE_BOOT_V1_ENABLED") != "y";
    std::string chip, port;
    board(&chip, &port);
    // (RSA-3072 is the scheme every chip with v2 takes; ECDSA where the chip has it is the person's to choose)
    const std::string typed = std::string("espsecure generate-signing-key --version ") + (v2 ? "2 --scheme rsa3072 " : "1 ") + sh_word(key);
    status_.ask("Make the key (Enter runs it; keep the key out of git, and backed up)", typed, [this, root, key](const std::string& cmd) {
        if (cmd.empty()) return;
        tasks_.run_command(root, cmd, "Make a secure boot signing key", [this, key, root](int status) {
            if (status == 127) return status_.notify("espsecure is not installed (it comes with esptool)", 1);
            if (status != 0) return status_.notify("espsecure did not make the key: its output is in its tab", 1);
            status_.notify("Made " + key + (key.starts_with(root + "/") ? ": add it to .gitignore, and keep a copy somewhere safe" : ": keep a copy somewhere safe"));
        });
    });
}

}  // namespace blit

// Installing ESP-IDF (espidf.hpp): what an offer is keyed by and says, how
// much a chip's tools come to in ESP-IDF 6.1.1's own tools.json (cut to its
// names, chips and sizes), what a machine answers when asked, and what
// idf.py says of a chip whose compiler is not there.
#include <cstdio>
#include <string>

#include "espidf.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string shown(const std::string& key) {
    IdfWanted w;
    if (!idf_wanted(key, &w)) return "none";
    return idf_title(w) + " | " + idf_chip_words(w.target) + " | " + w.path + " | " + w.tools;
}

// tools/tools.json of ESP-IDF 6.1.1.
static const char* kTools = R"({"tools": [
{"install": "always", "name": "xtensa-esp-elf-gdb", "supported_targets": ["esp32", "esp32s2", "esp32s3"], "versions": [{"name": "17.1_20260402", "status": "recommended", "macos-arm64": {"size": 46924973}, "macos": {"size": 53815837}, "linux-amd64": {"size": 42655871}, "linux-arm64": {"size": 41589296}}]},
{"install": "always", "name": "riscv32-esp-elf-gdb", "supported_targets": ["esp32c3", "esp32c2", "esp32c6", "esp32c5", "esp32h2", "esp32p4", "esp32c61", "esp32h21", "esp32h4", "esp32s31"], "versions": [{"name": "17.1_20260402", "status": "recommended", "macos-arm64": {"size": 47663426}, "macos": {"size": 54514283}, "linux-amd64": {"size": 43045928}, "linux-arm64": {"size": 42035040}}]},
{"install": "always", "name": "xtensa-esp-elf", "supported_targets": ["esp32", "esp32s2", "esp32s3"], "versions": [{"name": "esp-15.2.0_20251204", "status": "recommended", "macos-arm64": {"size": 171304492}, "macos": {"size": 177161964}, "linux-amd64": {"size": 180530004}, "linux-arm64": {"size": 171323572}}]},
{"install": "on_request", "name": "esp-clang", "supported_targets": ["esp32", "esp32s2", "esp32s3", "esp32c3", "esp32c2", "esp32c6", "esp32c5", "esp32h2", "esp32p4", "esp32c61", "esp32h21", "esp32h4", "esp32s31"], "versions": [{"name": "esp-21.1.3_20260408", "status": "recommended", "macos-arm64": {"size": 340183960}, "macos": {"size": 362965152}, "linux-amd64": {"size": 416927952}, "linux-arm64": {"size": 371652712}}]},
{"install": "on_request", "name": "esp-clang-libs", "supported_targets": ["esp32", "esp32s2", "esp32s3", "esp32c3", "esp32c2", "esp32c6", "esp32c5", "esp32h2", "esp32p4", "esp32c61", "esp32h21", "esp32s31"], "versions": [{"name": "esp-21.1.3_20260408", "status": "recommended", "macos-arm64": {"size": 50260232}, "macos": {"size": 59725364}, "linux-amd64": {"size": 83267264}, "linux-arm64": {"size": 72333960}}]},
{"install": "always", "name": "riscv32-esp-elf", "supported_targets": ["esp32s2", "esp32c3", "esp32c2", "esp32c6", "esp32c5", "esp32h2", "esp32c61", "esp32p4", "esp32h21", "esp32h4", "esp32s31"], "versions": [{"name": "esp-15.2.0_20251204", "status": "recommended", "macos-arm64": {"size": 389672664}, "macos": {"size": 397611788}, "linux-amd64": {"size": 393927372}, "linux-arm64": {"size": 382287852}}]},
{"install": "always", "name": "esp32ulp-elf", "supported_targets": ["esp32", "esp32s2", "esp32s3"], "versions": [{"name": "2.38_20240113", "status": "recommended", "macos-arm64": {"size": 15843725}, "macos": {"size": 16886021}, "linux-amd64": {"size": 11138071}, "linux-arm64": {"size": 10471496}}]},
{"install": "on_request", "name": "cmake", "supported_targets": ["all"], "versions": [{"name": "4.0.3", "status": "recommended", "macos-arm64": {"size": 80058792}, "macos": {"size": 80058792}, "linux-amd64": {"size": 55509479}, "linux-arm64": {"size": 56811927}}]},
{"install": "always", "name": "openocd-esp32", "supported_targets": ["all"], "versions": [{"name": "v0.12.0-esp32-20260831", "status": "recommended", "macos-arm64": {"size": 2638802}, "macos": {"size": 2836639}, "linux-amd64": {"size": 2677335}, "linux-arm64": {"size": 2608313}}]},
{"install": "on_request", "name": "ninja", "supported_targets": ["all"], "versions": [{"name": "1.12.1", "status": "recommended", "macos-arm64": {"size": 281130}, "macos": {"size": 281130}, "linux-amd64": {"size": 123084}, "linux-arm64": {"size": 121787}}]},
{"install": "never", "name": "idf-exe", "supported_targets": ["all"], "versions": [{"name": "1.0.3", "status": "recommended"}]},
{"install": "never", "name": "ccache", "supported_targets": ["all"], "versions": [{"name": "4.12.1", "status": "recommended"}]},
{"install": "never", "name": "dfu-util", "supported_targets": ["esp32s2", "esp32s3"], "versions": [{"name": "0.11", "status": "recommended"}]},
{"install": "always", "name": "esp-rom-elfs", "supported_targets": ["all"], "versions": [{"name": "20260528", "status": "recommended", "any": {"size": 4902355}}]},
{"install": "on_request", "name": "qemu-xtensa", "supported_targets": ["esp32", "esp32s3"], "versions": [{"name": "esp_develop_9.2.2_20260417", "status": "recommended", "macos-arm64": {"size": 3867936}, "macos": {"size": 3870980}, "linux-amd64": {"size": 15619396}, "linux-arm64": {"size": 15111492}}]},
{"install": "on_request", "name": "qemu-riscv32", "supported_targets": ["esp32c3"], "versions": [{"name": "esp_develop_9.2.2_20260417", "status": "recommended", "macos-arm64": {"size": 3763728}, "macos": {"size": 3763576}, "linux-amd64": {"size": 16842920}, "linux-arm64": {"size": 16325180}}]},
{"install": "always", "name": "esp-clangd", "supported_targets": ["esp32", "esp32s2", "esp32c3", "esp32c2", "esp32c6", "esp32c5", "esp32h2", "esp32p4", "esp32c61", "esp32h21", "esp32h4", "esp32s31"], "versions": [{"name": "esp-21.1.3_20260408", "status": "recommended", "macos-arm64": {"size": 10995644}, "macos": {"size": 12662520}, "linux-amd64": {"size": 17077740}, "linux-arm64": {"size": 14706612}}]}
], "version": 3})";

// idf.py set-target esp32c6, with ESP-IDF 6.1.1 installed for the ESP32-S3 alone (its paths shortened).
static const char* kNoCompiler =
    "Executing \"cmake -G Ninja -B /home/me/fw/build -DPYTHON_DEPS_CHECKED=1 -DESP_PLATFORM=1 -DIDF_TARGET=esp32c6 -DCCACHE_ENABLE=False /home/me/fw\"...\n"
    "CMake Error at /home/me/esp/esp-idf/tools/cmake/project.cmake:717 (__project):\n"
    "  The CMAKE_ASM_COMPILER:\n\n    riscv32-esp-elf-gcc\n\n  is not a full path and was not found in the PATH.\n\n"
    "  Tell CMake where to find the compiler by setting either the environment\n"
    "  variable \"ASM\" or the CMake cache entry CMAKE_ASM_COMPILER to the full path\n"
    "  to the compiler, or to the compiler name if it is in the PATH.\n"
    "Call Stack (most recent call first):\n  CMakeLists.txt:3 (project)\n\n\n-- Configuring incomplete, errors occurred!\n";

int main() {
    check("ESP-IDF for a chip", shown(idf_key({"esp32s3", "", ""})), "ESP-IDF | the ESP32-S3 |  | ");
    check("the first chip's name has no dash", idf_chip_words("esp32"), "the ESP32");
    check("a project that names no chip, and one that is this machine's own", shown(idf_key({"", "", ""})) + " / " + shown(idf_key({"linux", "", ""})), "ESP-IDF | every ESP32 |  |  / ESP-IDF | every ESP32 |  | ");
    check("an ESP-IDF's tools, in a folder of their own", shown(idf_key({"esp32c61", "/opt/idf 6", "/opt/tools"})), "ESP-IDF's tools | the ESP32-C61 | /opt/idf 6 | /opt/tools");
    check("another program's key", shown("esptool"), "none");

    const auto mb = [](const char* os, const char* arch, const char* target, const std::vector<std::string>& have = {}) {
        return std::to_string((idf_tools_bytes(kTools, os, arch, target, have) + 500'000) / 1'000'000);
    };
    check("what each chip's tools come to, on a Mac", mb("Darwin", "arm64", "esp32s3") + " " + mb("Darwin", "arm64", "esp32") + " " + mb("Darwin", "arm64", "esp32c6") + " " + mb("Darwin", "arm64", "esp32s2") + " " + mb("Darwin", "arm64", ""),
          "242 253 456 642 690");
    check("and on Linux", mb("Linux", "x86_64", "esp32s3") + " " + mb("Linux", "aarch64", "esp32s3"), "242 231");
    check("those that are there left out", mb("Darwin", "arm64", "esp32s3", {"xtensa-esp-elf/esp-15.2.0_20251204"}), "70");
    check("no tools.json: not known", std::to_string(idf_tools_bytes("", "Darwin", "arm64", "esp32s3", {})), "0");
    for (const char* t : {"esp32", "esp32s2", "esp32s3", "esp32c6", ""}) {  // (the offer's own figure, before the release is there)
        const double said = static_cast<double>(idf_release_tools_bytes(t)), is = static_cast<double>(idf_tools_bytes(kTools, "Darwin", "arm64", t, {}));
        check("the size an offer says is within 5% of the release's own", t + std::string(said > is * 0.95 && said < is * 1.05 ? " yes" : " no"), t + std::string(" yes"));
    }

    const IdfAsked a = idf_asked("python=/usr/bin/python3.12\nninja=1\narch=arm64\nhave=ninja/1.12.1\nhave=openocd-esp32/v0.12\njson\n{\"tools\": [\n]}\n");
    check("a machine's answer", std::string(a.python ? "python " : "") + (a.cmake ? "cmake " : "") + (a.ninja ? "ninja " : "") + a.arch + " " + a.have[0] + " " + a.have[1] + " " + a.json,
          "python ninja arm64 ninja/1.12.1 openocd-esp32/v0.12 {\"tools\": [\n]}\n");

    check("a chip whose compiler is not there: its tools, for that ESP-IDF", shown(idf_lacks_tools(kNoCompiler, "idf.py set-target esp32c6")), "ESP-IDF's tools | the ESP32-C6 | /home/me/esp/esp-idf | ");
    check("in the tools folder the task named", shown(idf_lacks_tools(kNoCompiler, "export IDF_PATH=/home/me/esp/esp-idf IDF_TOOLS_PATH='/opt/my tools' && idf.py build")),
          "ESP-IDF's tools | the ESP32-C6 | /home/me/esp/esp-idf | /opt/my tools");
    std::string built = kNoCompiler;  // (idf.py build, the chip from sdkconfig.defaults)
    built.replace(0, built.find("CMake Error"), "-- IDF_TARGET is not set, guessed 'esp32h2' from sdkconfig '/home/me/fw/sdkconfig.defaults'\n");
    check("the chip a build took from the sdkconfig", shown(idf_lacks_tools(built, "idf.py build")), "ESP-IDF's tools | the ESP32-H2 | /home/me/esp/esp-idf | ");
    std::string old = kNoCompiler;
    old.replace(0, old.find("CMake Error"), "");
    old.replace(old.find("riscv32-esp-elf-gcc"), 19, "xtensa-esp32s2-elf-gcc");
    check("or the one its compiler is named for", shown(idf_lacks_tools(old, "idf.py build")), "ESP-IDF's tools | the ESP32-S2 | /home/me/esp/esp-idf | ");
    std::string arm = kNoCompiler;
    arm.replace(arm.find("riscv32-esp-elf-gcc"), 19, "arm-none-eabi-gcc");
    check("another's compiler is not ESP-IDF's to install", idf_lacks_tools(arm, "cmake -B build"), "");
    check("nor is a build that went wrong for another reason", idf_lacks_tools("main.c:3: error: expected ';'\nninja failed with exit code 1\n", "idf.py build"), "");

    if (failed) return 1;
    std::printf("espidf: ok\n");
}

// Espressif's tools found where they are installed (esptools.hpp): the lines
// for sh run by sh, and by zsh, in a home of the test's own with the folders
// as Arduino's ESP32 core 3.3.11, PlatformIO and ESP-IDF 6.1 lay them out;
// and a gdb as Espressif's 17.1 is (a program that runs the build for the
// Python it finds) given a Python that it can use.
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#include "espsvd.hpp"
#include "esptools.hpp"
#include "shell.hpp"

using namespace blit;
namespace fs = std::filesystem;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static fs::path home;

static void program(const std::string& path, const std::string& text = "") {
    const fs::path p = home / path;
    fs::create_directories(p.parent_path());
    std::ofstream(p) << "#!/bin/sh\n" << text;
    fs::permissions(p, fs::perms::owner_all);
}

// What a line prints (its errors too), the home's own path as ~, then its status when not 0.
static std::string run(const std::string& line, const std::string& path, const std::string& shell = "/bin/sh") {
    const std::string all = "env -i HOME=" + sh_word(home.string()) + " PATH=" + sh_word(path) + " " + shell + " -c " + sh_quote(line) + " 2>&1";
    FILE* f = ::popen(all.c_str(), "r");
    if (!f) return "not run";
    std::string out;
    for (int c; (c = std::fgetc(f)) != EOF;) out += static_cast<char>(c);
    const int status = ::pclose(f);
    for (size_t at; (at = out.find(home.string())) != std::string::npos;) out.replace(at, home.string().size(), "~");
    while (!out.empty() && out.back() == '\n') out.pop_back();
    if (status) out += " [" + std::to_string(WEXITSTATUS(status)) + "]";
    return out;
}

int main() {
    home = fs::temp_directory_path() / ("blit-esptools-" + std::to_string(::getpid()));
    fs::remove_all(home);
    fs::create_directories(home);
    home = fs::canonical(home);
    // The shell's programs alone, not all of /usr/bin: a machine can have an
    // OpenOCD, an esptool or a mkspiffs of its own there (Arch's openocd package).
    fs::create_directories(home / "sys");
    for (const char* n : {"sh", "env", "cat", "grep", "sed", "sort", "head", "tail", "ls", "ln", "mkdir", "uname", "file"})
        for (const char* d : {"/usr/bin/", "/bin/"})
            if (const std::string p = std::string(d) + n; ::access(p.c_str(), X_OK) == 0) {
                fs::create_symlink(p, home / "sys" / n);
                break;
            }
    const std::string system = (home / "sys").string(), mine = (home / "bin").string() + ":" + system;
    const std::string ask = esp_tools_sh() + "for p in esptool openocd mkspiffs xtensa-esp32s3-elf-gdb; do command -v $p || echo no $p; done; echo \"${PATH##*:}\"";

    check("nothing installed: the PATH as it was", run(ask, system), "no esptool\nno openocd\nno mkspiffs\nno xtensa-esp32s3-elf-gdb\n~/sys");

    const std::string arduino = "Library/Arduino15/packages/esp32/tools/";
    program(arduino + "esptool_py/4.9.1/esptool");
    program(arduino + "esptool_py/5.3.1/esptool");
    program(arduino + "mkspiffs/0.2.3/mkspiffs");
    program(arduino + "openocd-esp32/v0.12.0-esp32-20260424/bin/openocd");
    program(arduino + "xtensa-esp-elf-gdb/17.1_20260402/bin/xtensa-esp32s3-elf-gdb");
    const std::string from_arduino = "~/" + arduino + "esptool_py/5.3.1/esptool\n~/" + arduino + "openocd-esp32/v0.12.0-esp32-20260424/bin/openocd\n~/" + arduino + "mkspiffs/0.2.3/mkspiffs\n~/" + arduino +
                                     "xtensa-esp-elf-gdb/17.1_20260402/bin/xtensa-esp32s3-elf-gdb";
    auto cut = [](const std::string& s) { return s.substr(0, s.rfind('\n')); };
    check("Arduino's, the newest of each", cut(run(ask, system)), from_arduino);
    if (::access("/bin/zsh", X_OK) == 0) check("the same by zsh", cut(run(ask, system, "/bin/zsh")), from_arduino);

    // The PATH's own esptool is the one used; its OpenOCD (Homebrew's) is not, but for one of Espressif's.
    program("bin/esptool");
    program("bin/openocd");
    check("the PATH's esptool, Espressif's OpenOCD", cut(cut(cut(run(ask, mine)))), "~/bin/esptool\n~/" + arduino + "openocd-esp32/v0.12.0-esp32-20260424/bin/openocd");
    program("openocd-esp32/bin/openocd");
    check("Espressif's OpenOCD on the PATH kept", run(esp_tools_sh() + "command -v openocd", (home / "openocd-esp32/bin").string() + ":" + mine), "~/openocd-esp32/bin/openocd");

    // ESP-IDF's before Arduino's.
    program(".espressif/tools/openocd-esp32/v0.12.0-esp32-20260831/openocd-esp32/bin/openocd");
    program(".espressif/python_env/idf6.1_py3.13_env/bin/esptool");
    check("ESP-IDF's first", run(esp_tools_sh() + "command -v openocd; command -v esptool", system),
          "~/.espressif/tools/openocd-esp32/v0.12.0-esp32-20260831/openocd-esp32/bin/openocd\n~/.espressif/python_env/idf6.1_py3.13_env/bin/esptool");
    check("esptool on a board", run(esptool_sh("esp32s3", "/dev/ttyACM0") + " read_flash 0x9000 0x5000 'a b'", mine), "");

    // The gdb: a build for each of two Pythons (none that this machine has), and one with none.
    const std::string gdb = "tools/bin/xtensa-esp32s3-elf-gdb";
    program(gdb, "v=$(python3 -c 'import sys; print(1)')\nb=\"${0%/*}/xtensa-esp-elf-gdb-3.$v\"\n[ -x \"$b\" ] || b=\"${0%/*}/xtensa-esp-elf-gdb-no-python\"\nexec \"$b\" \"$@\"\n");
    program("tools/bin/xtensa-esp-elf-gdb-3.4", "echo 1\n");
    program("tools/bin/xtensa-esp-elf-gdb-3.5", "echo 1\n");
    program("tools/bin/xtensa-esp-elf-gdb-no-python", "echo \"Python scripting is not supported in this copy of GDB.\" >&2\nexit 1\n");
    const std::string python = "case \"$2\" in *'%d.%d'*) echo 3.N ;; *) echo N ;; esac\n";
    auto of = [&](const std::string& n) {
        std::string s = python;
        for (size_t at; (at = s.find('N')) != std::string::npos;) s.replace(at, 1, n);
        return s;
    };
    program("bin/python3", of("15"));
    const std::string with = (home / "tools/bin").string() + ":" + mine;
    const std::string choose = "g=xtensa-esp32s3-elf-gdb; " + esp_gdb_python_sh() + "$g -batch; command -v python3";
    check("no Python that fits: said", run(choose, with), "xtensa-esp32s3-elf-gdb finds no Python it can use, which blit debugs through: it takes Python 3.4 to 3.5 (python3 is 3.15) [127]");
    program(".local/share/uv/python/cpython-3.5.9-macos-aarch64-none/bin/python3", of("5"));
    check("uv's, put first on the PATH", run(choose, with), "1\n~/.local/share/uv/python/cpython-3.5.9-macos-aarch64-none/bin/python3");
    program("bin/python3.4", of("4"));
    check("one the PATH has by its version alone", run(choose, with), "1\n~/.cache/blit/python/3.4/python3");
    program("bin/python3", of("4"));
    check("python3 fits: the PATH as it was", run(choose, with), "1\n~/bin/python3");
    check("another's gdb: nothing done", run("g=gdb; " + esp_gdb_python_sh() + "echo on", with), "on");

    // The chips' SVDs, in Arduino's core and PlatformIO's copy of it.
    auto svd = [&](const std::string& chip) {
        const std::string at = esp_svd(chip);
        return at.starts_with(home.string()) ? "~" + at.substr(home.string().size()) : at;
    };
    setenv("HOME", home.c_str(), 1);
    check("no SVD", svd("ESP32-S3"), "");
    const std::string pio = ".platformio/packages/framework-arduinoespressif32/tools/ide-debug/svd/", core = ".arduino15/packages/esp32/hardware/esp32/";
    program(pio + "esp32s3.svd");
    check("PlatformIO's", svd("ESP32-S3"), "~/" + pio + "esp32s3.svd");
    for (const char* v : {"3.3.9", "3.3.11"})
        for (const char* c : {"esp32", "esp32s3"}) program(core + v + "/tools/ide-debug/svd/" + c + ".svd");
    check("Arduino's, the newest version's", svd("ESP32-S3"), "~/" + core + "3.3.11/tools/ide-debug/svd/esp32s3.svd");
    check("a module's name", svd("esp32s3-wroom-1") == svd("ESP32-S3") && svd("ESP32-WROOM-32").ends_with("/esp32.svd") ? "yes" : "no", "yes");
    check("a chip it has not", svd("ESP32-P4"), "");
    check("another maker's", svd("STM32F411CEUx"), "");

    fs::remove_all(home);
    if (!failed) std::puts("ok");
    return failed != 0;
}

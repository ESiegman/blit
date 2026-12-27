#include "espidf.hpp"

#include <algorithm>
#include <array>

#include "json.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

const char* const kIdfRelease = "ESP-IDF 6.1.1 (Apache-2.0, 312.7 MB)";
const char* const kIdfUrl = "https://github.com/espressif/esp-idf/releases/download/v6.1.1/esp-idf-v6.1.1.zip";

namespace {

constexpr const char* kIdfSha256 = "07572e75dd4ea96aea493af1614f3314ea90c5e205259b485d2c809e8d45986d";
constexpr const char* kIdfFolder = "esp-idf-v6.1.1";

// The chips that release builds for, by the compilers they need.
enum class Family : u8 { kXtensa, kBoth, kRiscv };
struct Chip {
    std::string_view target;
    Family family;
};
constexpr std::array kChips = {
    Chip{"esp32", Family::kXtensa},  Chip{"esp32s2", Family::kBoth},  Chip{"esp32s3", Family::kXtensa}, Chip{"esp32c2", Family::kRiscv},
    Chip{"esp32c3", Family::kRiscv}, Chip{"esp32c5", Family::kRiscv}, Chip{"esp32c6", Family::kRiscv},  Chip{"esp32c61", Family::kRiscv},
    Chip{"esp32h2", Family::kRiscv}, Chip{"esp32p4", Family::kRiscv}, Chip{"esp32s31", Family::kRiscv},
};

const Chip* chip_of(std::string_view target) {
    const auto it = std::ranges::find(kChips, target, &Chip::target);
    return it == kChips.end() ? nullptr : &*it;
}

// The Python the install runs with, as $py: 3.10 or newer (ESP-IDF 6's
// least), with venv, the machine's own; else one of uv's.
constexpr const char* kFindPython =
    "py=; for c in python3 python3.14 python3.13 python3.12 python3.11 python3.10; do p=$(command -v $c 2>/dev/null) || continue; "
    "\"$p\" -c 'import sys, venv, ensurepip; sys.exit(sys.version_info < (3, 10))' >/dev/null 2>&1 && { py=$p; break; }; done; ";

}  // namespace

std::string idf_key(const IdfWanted& w) {
    std::string k = "esp-idf:" + (w.target.starts_with("esp32") ? w.target : std::string());  // (another, as "linux": every chip's)
    if (!w.path.empty()) k += "\n" + w.path;
    if (!w.path.empty() && !w.tools.empty()) k += "\n" + w.tools;
    return k;
}

bool idf_wanted(std::string_view key, IdfWanted* out) {
    if (!key.starts_with("esp-idf:")) return false;
    key.remove_prefix(8);
    IdfWanted w;
    for (std::string* into : {&w.target, &w.path, &w.tools}) {
        const size_t nl = std::min(key.find('\n'), key.size());
        *into = std::string(key.substr(0, nl));
        key.remove_prefix(std::min(nl + 1, key.size()));
    }
    *out = std::move(w);
    return true;
}

std::string idf_title(const IdfWanted& w) { return w.path.empty() ? "ESP-IDF" : "ESP-IDF's tools"; }

std::string idf_chip_words(std::string_view target) {
    if (!target.starts_with("esp32")) return "every ESP32";
    std::string s = "the ESP32";
    if (target.size() > 5) s += "-";
    for (const char c : target.substr(5)) s += c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
    return s;
}

u64 idf_tools_bytes(std::string_view tools_json, std::string_view os, std::string_view arch, std::string_view target, const std::vector<std::string>& have) {
    json::Doc doc;
    if (!doc.parse(std::string(tools_json))) return 0;
    const bool arm = arch == "arm64" || arch == "aarch64";
    const std::string platform = os == "Darwin" ? (arm ? "macos-arm64" : "macos") : arm ? "linux-arm64" : "linux-amd64";
    u64 bytes = 0;
    for (const json::Value t : doc.root()["tools"]) {
        if (t["install"].str() != "always") continue;
        bool wanted = target.empty();
        for (const json::Value s : t["supported_targets"]) wanted = wanted || s.str() == "all" || s.str() == target;
        if (!wanted) continue;
        for (const json::Value v : t["versions"]) {
            if (v["status"].str() != "recommended") continue;
            if (std::ranges::find(have, std::string(t["name"].str()) + "/" + std::string(v["name"].str())) != have.end()) break;
            i64 n = v[platform]["size"].integer();
            if (n <= 0) n = v["any"]["size"].integer();
            bytes += n > 0 ? static_cast<u64>(n) : 0;
            break;
        }
    }
    return bytes;
}

// (6.1.1's tools.json, on an Apple silicon Mac; the other systems' are within 5% of it.)
u64 idf_release_tools_bytes(std::string_view target) {
    const Chip* c = chip_of(target);
    if (!c) return 690'000'000;
    return c->family == Family::kXtensa ? 250'000'000 : c->family == Family::kRiscv ? 460'000'000 : 640'000'000;
}

std::string idf_ask_script(const IdfWanted& w) {
    std::string s = std::string(kFindPython) + "[ -n \"$py\" ] && echo \"python=$py\"; for c in cmake ninja; do command -v $c >/dev/null 2>&1 && echo \"$c=1\"; done; echo \"arch=$(uname -m)\"; ";
    if (!w.path.empty()) {
        s += "t=" + (w.tools.empty() ? std::string("${IDF_TOOLS_PATH:-$HOME/.espressif}") : sh_quote(w.tools)) + "; ";
        s += "for d in \"$t\"/tools/*/*; do [ -d \"$d\" ] && echo \"have=${d#\"$t\"/tools/}\"; done; echo json; cat " + sh_quote(w.path + "/tools/tools.json") + " 2>/dev/null; ";
    }
    return s + "true";
}

IdfAsked idf_asked(std::string_view said) {
    IdfAsked a;
    while (!said.empty()) {
        const size_t nl = std::min(said.find('\n'), said.size());
        const std::string_view line = said.substr(0, nl);
        said.remove_prefix(std::min(nl + 1, said.size()));
        if (line == "json") {
            a.json = std::string(said);
            break;
        }
        if (line.starts_with("python=")) a.python = true;
        else if (line == "cmake=1") a.cmake = true;
        else if (line == "ninja=1") a.ninja = true;
        else if (line.starts_with("arch=")) a.arch = std::string(line.substr(5));
        else if (line.starts_with("have=")) a.have.emplace_back(line.substr(5));
    }
    return a;
}

namespace {

// (uv's Python, where the machine's own is too old: the one uv has, or fetches.)
std::string with_python() {
    return std::string(kFindPython) +
           "if [ -z \"$py\" ] && command -v uv >/dev/null 2>&1; then uv python install 3.13 && py=$(uv python find 3.13); fi; "
           "[ -n \"$py\" ] || { echo 'no Python 3.10 or newer that makes venvs is there'; exit 1; }; ";
}

}  // namespace

std::string idf_fetch_script() {
    // (Unpacked beside where it goes, so that it is there whole or not at
    // all; by Python's zipfile, as unzip is not on every machine, with the
    // files' modes and links, which zipfile leaves out.)
    const std::string unpack =
        "import os, stat, sys, zipfile\n"
        "z = zipfile.ZipFile(sys.argv[1])\n"
        "for i in z.infolist():\n"
        "    mode = i.external_attr >> 16\n"
        "    if stat.S_ISLNK(mode):\n"
        "        at = os.path.join(sys.argv[2], i.filename)\n"
        "        os.makedirs(os.path.dirname(at), exist_ok=True)\n"
        "        os.symlink(z.read(i).decode(), at)\n"
        "        continue\n"
        "    at = z.extract(i, sys.argv[2])\n"
        "    if mode & 0o111 and not i.is_dir():\n"
        "        os.chmod(at, 0o755)\n";
    const std::string dir = std::string("\"$HOME/esp/") + kIdfFolder + "\"";
    std::string s = "set -e; if [ -f " + dir + "/tools/idf.py ]; then echo 'It is there already'; exit 0; fi; " + with_python();
    s += "mkdir -p \"$HOME/esp\"; t=$(mktemp -d \"$HOME/esp/.blit-XXXXXX\"); trap 'rm -rf \"$t\"' EXIT; trap 'exit 1' HUP INT TERM; ";
    s += "curl -fsSL --retry 2 --connect-timeout 20 -o \"$t/it.zip\" " + sh_quote(kIdfUrl) + "; ";
    s += "if command -v sha256sum >/dev/null 2>&1; then sum=$(sha256sum \"$t/it.zip\"); else sum=$(shasum -a 256 \"$t/it.zip\"); fi; ";
    s += "[ \"${sum%% *}\" = " + std::string(kIdfSha256) + " ] || { echo 'what came is not the file blit knows (its SHA-256 differs): not installed'; exit 1; }; ";
    s += "\"$py\" -c " + sh_quote(unpack) + " \"$t/it.zip\" \"$t\"; ";
    s += "[ ! -e " + dir + " ] || { echo " + dir + "' is there, and is no ESP-IDF: not touched'; exit 1; }; mv \"$t/" + kIdfFolder + "\" " + dir;
    return s;
}

std::string idf_tools_script(const IdfWanted& w) {
    std::string s = "set -e; " + with_python();
    s += "IDF_PATH=" + (w.path.empty() ? std::string("\"$HOME/esp/") + kIdfFolder + "\"" : sh_quote(w.path)) + "; export IDF_PATH; ";
    if (!w.tools.empty()) s += "IDF_TOOLS_PATH=" + sh_quote(w.tools) + "; export IDF_TOOLS_PATH; ";
    const std::string run = "\"$py\" \"$IDF_PATH/tools/idf_tools.py\" ";
    // (As its install.sh does, with this Python; and CMake and Ninja, which
    // it leaves to the machine, where it has none.)
    s += run + "install --targets=" + sh_word(w.target.empty() ? std::string("all") : w.target) + "; ";
    s += "for c in cmake ninja; do command -v $c >/dev/null 2>&1 || " + run + "install $c; done; ";
    s += run + "install-python-env --features=core";
    return s;
}

std::string idf_lacks_tools(std::string_view output, std::string_view command) {
    const size_t said = output.rfind("is not a full path and was not found in the PATH");
    if (said == std::string_view::npos) return {};
    const size_t head = output.rfind("_COMPILER:", said);
    if (head == std::string_view::npos) return {};
    const std::string_view name = str_trim(output.substr(head + 10, said - head - 10), " \t\r\n");
    const bool riscv = name.starts_with("riscv32-esp-elf-"), xtensa = name.starts_with("xtensa-esp") && name.find("-elf-") != std::string_view::npos;
    if (!riscv && !xtensa) return {};
    IdfWanted w;
    // The chip: idf.py's own CMake line says it (set-target), or CMake what
    // it took from the sdkconfig ("-- IDF_TARGET is not set, guessed
    // 'esp32c6' from sdkconfig ..."), or the compiler's name
    // (xtensa-esp32s2-elf-gcc); else a chip of that compiler's.
    const auto chip_at = [](std::string_view t) {
        t = t.substr(0, std::min(t.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789"), t.size()));
        return t.starts_with("esp32") ? std::string(t) : std::string();
    };
    for (const std::string_view before : {std::string_view("-DIDF_TARGET="), std::string_view("IDF_TARGET is not set, guessed '")})
        if (const size_t at = output.rfind(before); at != std::string_view::npos && w.target.empty()) w.target = chip_at(output.substr(at + before.size()));
    if (w.target.empty() && xtensa) w.target = chip_at(name.substr(7));
    if (w.target.empty()) w.target = riscv ? "esp32c3" : "esp32s3";
    // Which ESP-IDF: "CMake Error at PATH/tools/cmake/project.cmake:717 (__project):".
    const size_t file = output.rfind("/tools/cmake/", said);
    if (file == std::string_view::npos) return {};
    const size_t from = output.rfind(" at ", file);
    if (from == std::string_view::npos || output.substr(from, file - from).find('\n') != std::string_view::npos) return {};
    w.path = std::string(output.substr(from + 4, file - from - 4));
    for (const std::string& word : sh_words(command))
        if (word.starts_with("IDF_TOOLS_PATH=")) w.tools = word.substr(15);
    return idf_key(w);
}

}  // namespace blit

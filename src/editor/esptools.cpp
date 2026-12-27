#include "esptools.hpp"

#include <cctype>
#include <vector>

#include "fsio.hpp"
#include "paths.hpp"
#include "shell.hpp"

namespace blit {

std::string esp_tools_sh() {
    // (Each found put before those found so far: the last looked in, and the
    // newest of a tool's versions, is the first on the PATH. A pattern that
    // matches nothing stays as it is, and is no folder.)
    // (zsh, a login shell that some questions are asked through, made to read both as sh does.)
    return "[ -z \"${ZSH_VERSION:-}\" ] || setopt sh_word_split no_nomatch; BLIT_ESP=; for d in \"$HOME\"/.platformio/packages/tool-mk* \"$HOME\"/.platformio/packages/tool-*/bin "
           "\"$HOME\"/.arduino15/packages/esp32/tools/esptool_py/* \"$HOME\"/.arduino15/packages/esp32/tools/mk*/* \"$HOME\"/.arduino15/packages/esp32/tools/*/*/bin "
           "\"$HOME\"/Library/Arduino15/packages/esp32/tools/esptool_py/* \"$HOME\"/Library/Arduino15/packages/esp32/tools/mk*/* \"$HOME\"/Library/Arduino15/packages/esp32/tools/*/*/bin "
           "\"${IDF_TOOLS_PATH:-$HOME/.espressif}\"/tools/*/*/*/bin \"${IDF_TOOLS_PATH:-$HOME/.espressif}\"/python_env/*/bin; do "
           "[ ! -d \"$d\" ] || BLIT_ESP=\"$d:$BLIT_ESP\"; done; "
           "if [ -n \"$BLIT_ESP\" ]; then PATH=\"$PATH:${BLIT_ESP%:}\"; "
           "case \"$(command -v openocd)\" in *openocd-esp*) ;; *) IFS=:; for d in $BLIT_ESP; do [ ! -x \"$d/openocd\" ] || { PATH=\"$d:$PATH\"; break; }; done; unset IFS ;; esac; fi; ";
}

std::string esptool_sh(std::string_view chip, std::string_view port) {
    return esp_tools_sh() + "if command -v esptool >/dev/null 2>&1; then E=esptool; else E=esptool.py; fi; \"$E\"" + (chip.empty() ? std::string() : " --chip " + sh_word(chip)) +
           (port.empty() ? std::string() : " -p " + sh_word(port));
}

std::string esp_gdb_python_sh() {
    // (Where Pythons are kept beside the PATH's: ESP-IDF's own, Homebrew's,
    // uv's, pyenv's, python.org's. One named python3.13 alone, as a
    // distribution has the older ones: through a link of the name the gdb
    // looks for.)
    return "haspy() { \"$g\" -nx -batch -ex 'python print(1)' 2>/dev/null | grep -q 1; }; "
           "B=$(command -v \"$g\"); B=${B%/*}; V=$(ls \"$B\" 2>/dev/null | sed -n 's/^.*-gdb-3[.]\\([0-9][0-9]*\\)$/\\1/p' | sort -un); "
           "if [ -n \"$V\" ] && ! haspy; then P=$(python3 -c 'import sys; print(\"%d.%d\" % sys.version_info[:2])' 2>/dev/null); F=; "
           "L=\"${XDG_CACHE_HOME:-$HOME/.cache}/blit/python\"; "
           "for v in $V; do p=$(command -v python3.$v) && mkdir -p \"$L/3.$v\" && ln -sf \"$p\" \"$L/3.$v/python3\"; done; "
           "for d in \"${IDF_TOOLS_PATH:-$HOME/.espressif}\"/python_env/*/bin \"$L\"/3.* /opt/homebrew/opt/python@3.*/libexec/bin /usr/local/opt/python@3.*/libexec/bin "
           "\"$HOME\"/.local/share/uv/python/*/bin \"$HOME\"/.pyenv/versions/*/bin /Library/Frameworks/Python.framework/Versions/3.*/bin; do "
           "[ -x \"$d/python3\" ] || continue; v=$(\"$d/python3\" -c 'import sys; print(sys.version_info[1])' 2>/dev/null); "
           "echo \"$V\" | grep -qx \"${v:-none}\" || continue; "
           "if (PATH=\"$d:$PATH\"; haspy); then PATH=\"$d:$PATH\"; F=1; break; fi; done; "
           "if [ -z \"$F\" ]; then W=; [ \"$(uname -m)\" = arm64 ] && file -bL \"$B/${g##*/}\" 2>/dev/null | grep -q x86_64 && W=', built for Intel as it is'; "
           "echo \"${g##*/} finds no Python it can use, which blit debugs through: it takes Python 3.$(echo \"$V\" | head -1) to 3.$(echo \"$V\" | tail -1)$W${P:+ (python3 is $P)}\" >&2; exit 127; fi; fi; ";
}

std::string esp_svd(std::string_view chip) {
    std::string name;
    for (const char c : chip)
        if (c != '-' && c != '_' && c != ' ') name += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (!name.starts_with("esp32")) return {};
    // ("esp32" then a letter and a number, or nothing: "esp32wroom32" is an ESP32.)
    size_t end = 5;
    if (name.size() > 6 && std::string_view("shcp").find(name[5]) != std::string_view::npos && name[6] >= '0' && name[6] <= '9')
        for (end = 7; end < name.size() && name[end] >= '0' && name[end] <= '9';) ++end;
    name = "/tools/ide-debug/svd/" + name.substr(0, end) + ".svd";
    auto numbers = [](const std::string& s) {
        std::vector<int> out;
        for (size_t i = 0; i < s.size(); ++i)
            if (s[i] >= '0' && s[i] <= '9') {
                if (!i || s[i - 1] < '0' || s[i - 1] > '9') out.push_back(0);
                if (out.back() < 100'000'000) out.back() = out.back() * 10 + (s[i] - '0');
            }
        return out;
    };
    const std::string home = home_dir();
    for (const char* core : {"/Library/Arduino15/packages/esp32/hardware/esp32", "/.arduino15/packages/esp32/hardware/esp32"}) {
        std::string best;
        for (const FsEntry& e : fs_list(home + core))
            if (e.dir && fs_kind(home + core + "/" + e.name + name) == 1 && (best.empty() || numbers(e.name) > numbers(best))) best = e.name;
        if (!best.empty()) return home + core + "/" + best + name;
    }
    const std::string pio = home + "/.platformio/packages/framework-arduinoespressif32" + name;
    return fs_kind(pio) == 1 ? pio : std::string();
}

}  // namespace blit

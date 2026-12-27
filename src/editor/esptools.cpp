#include "esptools.hpp"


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

}  // namespace blit

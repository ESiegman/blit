#include "shellint.hpp"
#include "compat.hpp"  // (BLIT_HAS_EMBED)

#include <cstdio>
#include <string_view>

#include "common.hpp"

namespace blit {

namespace {

const char kZsh[] = {
#if BLIT_HAS_EMBED
#embed "shell/zshenv.zsh" suffix(, )
#else
#include "embed/zshenv.zsh.inc"
#endif
    0};
const char kBash[] = {
#if BLIT_HAS_EMBED
#embed "shell/bash.bash" suffix(, )
#else
#include "embed/bash.bash.inc"
#endif
    0};
const char kFish[] = {
#if BLIT_HAS_EMBED
#embed "shell/blit.fish" suffix(, )
#else
#include "embed/blit.fish.inc"
#endif
    0};

std::string_view zsh() { return {kZsh, sizeof kZsh - 1}; }
std::string_view bash() { return {kBash, sizeof kBash - 1}; }
std::string_view fish() { return {kFish, sizeof kFish - 1}; }

// A word for sh, in single quotes.
std::string quoted(std::string_view s) {
    std::string out = "'";
    for (const char c : s) out += c == '\'' ? std::string("'\\''") : std::string(1, c);
    return out + "'";
}

// sh that writes one file (under "$d"), a heredoc of it to a temporary
// name, moved into place: a shell starting meanwhile in another tab never
// reads half of it.
std::string writes(std::string_view rel, std::string_view text) {
    std::string out = "cat >\"$d/" + std::string(rel) + ".$$\" <<'BLIT_SHELL_EOF'\n" + std::string(text);
    if (!text.empty() && text.back() != '\n') out += '\n';
    return out + "BLIT_SHELL_EOF\nmv -f \"$d/" + std::string(rel) + ".$$\" \"$d/" + std::string(rel) + "\" &&\n";
}

}  // namespace

std::string shell_integration_file(const std::string& name) {
    if (name == "zsh/.zshenv") return std::string(zsh());
    if (name == "blit.bash") return std::string(bash());
    if (name == "fish/fish/vendor_conf.d/blit.fish") return std::string(fish());
    return {};
}

std::vector<std::string> shell_integration_argv(const std::string& prelude, const std::string& dir) {
    // (The folder's name says what is in it: a blit with other files writes a folder of its own.)
    u64 h = 1469598103934665603ull;
    for (const std::string_view f : {zsh(), bash(), fish()})
        for (const char c : f) h = (h ^ static_cast<u8>(c)) * 1099511628211ull;
    char hex[17];
    std::snprintf(hex, sizeof hex, "%016llx", static_cast<unsigned long long>(h));
    const std::string base = dir.empty() ? std::string("\"${XDG_CACHE_HOME:-$HOME/.cache}/blit/shell\"") : quoted(dir);
    std::string sh = prelude;
    sh += "s=\"${SHELL:-/bin/sh}\"\n";
    sh += "d=" + base + "/" + hex + "\n";
    sh += "if [ ! -f \"$d/ok\" ]; then\n";
    sh += "mkdir -p \"$d/zsh\" \"$d/fish/fish/vendor_conf.d\" 2>/dev/null &&\n";
    sh += writes("zsh/.zshenv", zsh());
    sh += writes("blit.bash", bash());
    sh += writes("fish/fish/vendor_conf.d/blit.fish", fish());
    sh += ": >\"$d/ok\"\n";
    sh += "fi 2>/dev/null\n";
    // (Without the files, which could not be written: the shell as it always was.)
    sh += "if [ -f \"$d/ok\" ]; then\n";
    sh += "case \"${s##*/}\" in\n";
    sh += "zsh) [ -n \"${ZDOTDIR+x}\" ] && export BLIT_ZDOTDIR=\"$ZDOTDIR\"; export ZDOTDIR=\"$d/zsh\" ;;\n";
    sh += "bash) BLIT_SHELL_LOGIN=1 exec \"$s\" --init-file \"$d/blit.bash\" -i ;;\n";
    sh += "fish) export BLIT_FISH_DIR=\"$d/fish\" XDG_DATA_DIRS=\"$d/fish${XDG_DATA_DIRS:+:$XDG_DATA_DIRS}\" ;;\n";
    sh += "esac\n";
    sh += "fi\n";
    sh += "exec \"$s\" -l\n";
    return {"/bin/sh", "-c", sh};
}

}  // namespace blit

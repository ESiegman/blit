#include "spack.hpp"

#include <algorithm>
#include <cctype>

#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

std::string spack_find_sh() {
    return "{ [ -n \"$(unset -f spack 2>/dev/null; command -v spack)\" ] || for blit_d in \"$SPACK_ROOT/bin\" \"$HOME/spack/bin\" \"$HOME/Dev/spack/bin\" \"$HOME/src/spack/bin\" \"$HOME/.spack/bin\" /opt/spack/bin /usr/local/spack/bin; do "
           "if [ -x \"$blit_d/spack\" ]; then PATH=\"$blit_d:$PATH\"; export PATH; break; fi; done; unset blit_d; true; }";
}

std::string spack_activate_sh(std::string_view name) {
    const bool own = name == kSpackOwn;
    if (name == kSpackNone) return {};
    const std::string which = own ? "-d \"$PWD\"" : sh_word(name);
    const std::string shown = own ? "this folder's Spack environment" : "the Spack environment " + std::string(name);
    auto said = [](const std::string& words) { return "printf '\\nblit-env-said:%s\\n' " + words + "; "; };
    // (`command spack`: past the shell function Spack's own setup makes,
    // which activates by itself. An environment printed as active though its
    // view is not there has nothing installed.)
    std::string sh = own ? "if [ -f spack.yaml ]; then " : "if true; then ";
    sh += spack_find_sh() + "; if ! command spack --version >/dev/null 2>&1; then " + said(sh_quote("Spack was not found (on the PATH, by SPACK_ROOT, or in ~/spack), so " + shown + " is not used")) +
          "elif blit_out=$(command spack env activate --sh " + which + " 2>/dev/null) && [ -n \"$blit_out\" ]; then eval \"$blit_out\"; "
          "if [ -z \"$SPACK_ENV_VIEW\" ] && [ ! -e \"$SPACK_ENV/.spack-env/view\" ]; then "
          "blit_out=$(command spack find -x --format '/{hash}' 2>/dev/null | grep '^/'); "
          "if [ -n \"$blit_out\" ]; then eval \"$(command spack load --sh $(printf '%s ' $blit_out) 2>/dev/null)\"; else " + said(sh_quote("Nothing of " + shown + " is installed yet: the Build tab's Spack Install does that")) + "fi; "
          "else case \":$CMAKE_PREFIX_PATH:\" in *\":$SPACK_ENV/.spack-env/view:\"*) [ -e \"$SPACK_ENV/.spack-env/view\" ] || " + said(sh_quote("Nothing of " + shown + " is installed yet: the Build tab's Spack Install does that")) + ";; esac; fi; "
          "else " + said(sh_quote("Spack: " + shown + " cannot be used: ") + "\"$(command spack env activate --sh " + which + " 2>&1 >/dev/null | grep -v '^ *$' | tail -n 1)\"") + "fi; unset blit_out; fi; ";
    return sh;
}

std::vector<std::string> spack_env_names(std::string_view printed) {
    // "==> 2 environments", then the names, in columns on a terminal, the
    // active one's in colour.
    std::vector<std::string> out;
    std::string plain;
    for (size_t i = 0; i < printed.size(); ++i) {
        if (printed[i] == '\x1b') {
            while (i < printed.size() && !std::isalpha(static_cast<unsigned char>(printed[i]))) ++i;
            continue;
        }
        plain += printed[i];
    }
    for (std::string_view line : str_split(plain, '\n')) {
        if (line.starts_with("==>")) continue;
        for (const std::string_view w : str_split(line, ' ')) {
            const std::string_view name = str_trim(w);
            if (!name.empty() && std::ranges::all_of(name, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.' || c == '/'; })) out.emplace_back(name);
        }
    }
    return out;
}

bool find_spack(const std::string& root, const std::vector<FsEntry>& files, std::vector<BuildTask>& out) {
    (void)root;
    if (std::ranges::none_of(files, [](const FsEntry& e) { return !e.dir && e.name == "spack.yaml"; })) return false;
    const bool only = std::ranges::none_of(out, [](const BuildTask& t) { return t.def; });
    for (const auto& [name, cmd] : {std::pair<const char*, const char*>{"Install", "spack -D . install"}, {"Concretize", "spack -D . concretize --force"}, {"Installed packages", "spack -D . find -cv"}}) {
        BuildTask t;
        t.system = "Spack";
        t.name = name;
        t.cmd = cmd;
        t.setup = spack_find_sh();
        t.def = only && t.name == "Install";
        out.push_back(std::move(t));
    }
    return true;
}

}  // namespace blit

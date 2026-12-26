#include "wokwi.hpp"
#include "strutil.hpp"
#include "shell.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace blit {

namespace {

std::string trim(std::string_view s) { return std::string(str_trim(s, kIsSpace)); }

// A word for sh: as it is when it is plain (= + , too), else quoted (shell.hpp).
std::string q(std::string_view w) { return sh_word(w, "=+,"); }

}  // namespace

WokwiToml wokwi_toml(std::string_view text) {
    WokwiToml t;
    bool in = false;
    size_t at = 0;
    while (at < text.size()) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string line = trim(text.substr(at, nl - at));
        at = nl + 1;
        if (line.empty() || line[0] == '#') continue;
        if (line[0] == '[') {
            const size_t end = line.find(']');  // (a comment may follow)
            in = end != std::string::npos && trim(std::string_view(line).substr(1, end - 1)) == "wokwi";
            continue;
        }
        if (!in) continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = trim(std::string_view(line).substr(0, eq));
        std::string val = trim(std::string_view(line).substr(eq + 1));
        if (const size_t hash = val.find(" #"); hash != std::string::npos) val = trim(std::string_view(val).substr(0, hash));
        if (val.size() >= 2 && (val.front() == '\'' || val.front() == '"') && val.back() == val.front()) val = val.substr(1, val.size() - 2);
        if (key == "firmware") t.firmware = val;
        else if (key == "elf") t.elf = val;
        else if (key == "gdbServerPort") t.gdb_port = std::atoi(val.c_str());
    }
    t.ok = !t.firmware.empty() || !t.elf.empty();
    return t;
}

std::string wokwi_command(const WokwiRun& r) {
    std::string c = "wokwi-cli";
    if (!r.elf.empty()) c += " --elf " + q(r.elf);
    if (!r.scenario.empty()) c += " --scenario " + q(r.scenario);
    else c += " --interactive";
    c += " --timeout " + std::to_string(std::max(0, r.timeout_ms));
    if (!r.vcd.empty()) c += " --vcd-file " + q(r.vcd);
    return c + " .";
}

bool wokwi_is_scenario(std::string_view yaml) {
    auto has_key = [&](std::string_view key) {
        size_t at = 0;
        while ((at = yaml.find(key, at)) != std::string_view::npos) {
            if ((at == 0 || yaml[at - 1] == '\n') && at + key.size() < yaml.size() && yaml[at + key.size()] == ':') return true;
            at += key.size();
        }
        return false;
    };
    return has_key("steps") && (has_key("name") || has_key("version"));
}

}  // namespace blit

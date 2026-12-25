#include "coredumps.hpp"

#include <filesystem>
#include <thread>

#include "fsio.hpp"
#include "json.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

bool coredumps_read(std::string_view text, std::vector<CoreDump>* out) {
    out->clear();
    json::Doc doc;
    if (!doc.parse(std::string(text)) || !doc.root().is_array()) return false;
    for (const json::Value c : doc.root())
        if (c["corefile"].str() == "present") out->push_back({c["pid"].integer(), std::string(c["exe"].str()), static_cast<u64>(c["time"].integer())});
    return true;
}

std::string core_write_command(i64 pid, const std::string& folder) {
    const std::string id = std::to_string(pid);
    return "umask 077; d=" + (folder.empty() ? std::string("\"${XDG_CACHE_HOME:-$HOME/.cache}/blit/cores\"") : sh_quote(folder)) +
           "; mkdir -p \"$d\" && chmod 700 \"$d\" || exit 1; "
           "find \"$d\" -type f -name 'core.*' -mtime +1 -exec rm -f {} + 2>/dev/null; "
           "f=$(mktemp \"$d/core." + id + ".XXXXXX\") || exit 1; "
           "if coredumpctl dump " + id + " --no-pager --output=\"$f\" >/dev/null 2>&1 && [ -s \"$f\" ]; then echo \"blit-core $f\"; else rm -f \"$f\"; exit 1; fi";
}

std::string core_written(std::string_view said) {
    constexpr std::string_view kMark = "blit-core ";
    const size_t at = said.starts_with(kMark) ? 0 : said.find("\nblit-core ");
    if (at == std::string_view::npos) return {};
    const size_t from = said.find(kMark, at) + kMark.size();
    return std::string(said.substr(from, said.find('\n', from) - from));
}

WrittenCore::~WrittenCore() {
    if (path.empty()) return;
    std::string host, there;
    if (!split_remote(path, &host, &there)) {
        std::error_code ec;
        std::filesystem::remove(path, ec);
        return;
    }
    // (There, by a thread of its own: nothing here waits for that machine.)
    std::thread([dir = path.substr(0, path.rfind('/')), there] {
        std::string said;
        fs_run(dir, "rm -f -- " + sh_word(there), &said, 10'000);
    }).detach();
}

}  // namespace blit

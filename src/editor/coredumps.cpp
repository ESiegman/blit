#include "coredumps.hpp"

#include <algorithm>
#include <filesystem>
#include <functional>
#include <thread>

#include "fsio.hpp"
#include "json.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "strutil.hpp"
#include "threadstart.hpp"

namespace blit {

bool coredumps_read(std::string_view text, std::vector<CoreDump>* out) {
    out->clear();
    json::Doc doc;
    if (!doc.parse(std::string(text)) || !doc.root().is_array()) return false;
    for (const json::Value c : doc.root())
        if (c["corefile"].str() == "present" && !c["exe"].str().empty()) out->push_back({c["pid"].integer(), std::string(c["exe"].str()), static_cast<u64>(c["time"].integer()), c["sig"].integer()});
    std::ranges::stable_sort(*out, std::greater<>(), &CoreDump::time);
    return true;
}

CoresKept cores_kept(const std::string& dir, i64 since, std::vector<CoreDump>* out) {
    out->clear();
    std::string said;
    const std::string only = since > 0 ? " -S @" + std::to_string(since) : std::string();
    if (!fs_run(dir, "coredumpctl list --no-pager --json=short" + only + " 2>/dev/null", &said, 10'000) || said.empty()) return CoresKept::kNone;
    return coredumps_read(said, out) ? CoresKept::kRead : CoresKept::kUnread;
}

bool core_file(std::string_view name, std::string_view head) {
    if (name == "core") return true;
    if (!name.starts_with("core.")) return false;
    if (const std::string_view rest = name.substr(5); !rest.empty() && rest.find_first_not_of("0123456789") == std::string_view::npos) return true;
    const auto byte = [&](size_t i) { return static_cast<u8>(head[i]); };
    if (head.size() >= 18 && head.starts_with("\x7f" "ELF")) return byte(5) == 2 ? byte(16) == 0 && byte(17) == 4 : byte(16) == 4 && byte(17) == 0;  // (e_type: ET_CORE)
    if (head.size() >= 16 && (head.starts_with("\xcf\xfa\xed\xfe") || head.starts_with("\xce\xfa\xed\xfe"))) return byte(12) == 4 && byte(13) == 0;  // (filetype: MH_CORE)
    return false;
}

std::vector<CoreFile> cores_in(const std::string& folder, size_t most) {
    std::vector<CoreFile> all;
    for (const FsEntry& e : fs_list(folder)) {
        const std::string path = folder + "/" + e.name;
        if (!e.dir && core_file(e.name, {})) all.push_back({path, file_stamp(path) / 1'000'000'000});
    }
    std::ranges::sort(all, [](const CoreFile& a, const CoreFile& b) { return a.time != b.time ? a.time > b.time : a.path > b.path; });
    if (all.size() > most) all.resize(most);
    return all;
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

WrittenFile::~WrittenFile() {
    if (path.empty()) return;
    std::string host, there;
    if (!split_remote(path, &host, &there)) {
        std::error_code ec;
        std::filesystem::remove(path, ec);
        return;
    }
    // (There, by a thread of its own: nothing here waits for that machine.)
    thread_start([dir = path.substr(0, path.rfind('/')), there] {
        std::string said;
        fs_run(dir, "rm -f -- " + sh_word(there), &said, 10'000);
    }).detach();
}

}  // namespace blit

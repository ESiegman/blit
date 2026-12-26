// What blit fetches from the web for itself. See webget.hpp.
#include "webget.hpp"

#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "fsio.hpp"
#include "missing.hpp"
#include "netlog.hpp"
#include "process.hpp"
#include "strutil.hpp"
#include "uri.hpp"

namespace blit {

namespace {

// curl run: into the file `to`, or ("") its output into *text.
bool curl(const WebGet& get, const std::string& to, std::string* text, std::string* why, const std::stop_token& stop) {
    const std::string url = get.url.starts_with('/') ? file_uri(get.url) : get.url;
    net_log(get.what, url);
    ProcessSpec spec;
    spec.argv = {"curl", "-fsSL", "--connect-timeout", "20", "--max-time", std::to_string(get.seconds), "-A", "blit"};
    if (!get.protocols.empty()) spec.argv.insert(spec.argv.end(), {"--proto", get.protocols});
    if (get.compressed) spec.argv.emplace_back("--compressed");
    if (get.retry) spec.argv.insert(spec.argv.end(), {"--retry", "2"});
    if (!to.empty()) spec.argv.insert(spec.argv.end(), {"-o", to});
    spec.argv.insert(spec.argv.end(), {"--url", url});
    spec.err = Stdio::kPipe;
    std::string out, said;
    // (curl ends by itself after its --max-time; each try has its own.)
    const int code = process_run(spec, text ? text : &out, (get.retry ? 3 : 1) * get.seconds * 1000 + 10'000, stop, {}, &said);
    if (code == 0) return true;
    if (code == kProcessFailed) *why = errno == ENOENT ? not_installed("curl", {}) : "curl could not be run: " + std::string(std::strerror(errno));
    else if (stop.stop_requested()) *why = "it was stopped";
    else if (code == kProcessKilled) *why = "it took too long";
    else {
        const std::string_view all = str_trim(said);
        *why = all.empty() ? "curl failed" : std::string(all.substr(all.find_last_of('\n') + 1));  // (npos + 1: all of it)
    }
    return false;
}

// What a fetch into `to` left when blit was killed in the middle of it, a day ago or more.
void sweep(const std::string& to) {
    const std::string dir(path_dir(to)), name = std::string(path_base(to)) + ".part";
    const i64 now = static_cast<i64>(std::time(nullptr));
    for (const FsEntry& e : fs_list(dir))
        if (!e.dir && e.name.starts_with(name) && file_stamp(dir + "/" + e.name) / 1'000'000'000 < now - 24 * 3600) std::remove((dir + "/" + e.name).c_str());
}

}  // namespace

bool web_get(const WebGet& get, const std::string& to, std::string* why, const std::stop_token& stop,
             const std::function<bool(const std::string& path, std::string* why)>& check) {
    std::string err;
    if (!fs_mkdirs(std::string(path_dir(to)), &err)) return *why = "cannot make " + std::string(path_dir(to)) + ": " + err, false;
    sweep(to);
    static std::atomic<unsigned> count{0};
    const std::string part = to + ".part" + std::to_string(::getpid()) + "-" + std::to_string(++count);
    bool ok = curl(get, part, nullptr, why, stop) && (!check || check(part, why));
    if (ok && std::rename(part.c_str(), to.c_str()) != 0) ok = false, *why = "cannot write " + to + ": " + std::strerror(errno);
    if (!ok) std::remove(part.c_str());
    return ok;
}

bool web_text(const WebGet& get, std::string* text, std::string* why, const std::stop_token& stop) {
    text->clear();
    if (curl(get, {}, text, why, stop)) return true;
    return text->clear(), false;
}

}  // namespace blit

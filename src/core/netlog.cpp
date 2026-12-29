#include "netlog.hpp"

#include <chrono>
#include <cstdio>
#include <ctime>
#include <deque>
#include <mutex>
#include <string>


namespace blit {

namespace {

// (Never destroyed: a thread nobody waits for may still be at it as blit ends.)
std::mutex& g_mu = *new std::mutex;
std::deque<NetRequest>& g_log = *new std::deque<NetRequest>;
std::string& g_file = *new std::string;

}  // namespace

void net_log(std::string_view what, std::string_view where) {
    NetRequest r;
    r.when_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    r.what = what;
    r.where = where;
    // (Kept across runs: a line each, in the cache, the older half dropped past 1 MB.)
    char stamp[32] = "";
    const std::time_t t = static_cast<std::time_t>(r.when_ms / 1000);
    std::tm tm{};
    if (::localtime_r(&t, &tm)) std::strftime(stamp, sizeof stamp, "%Y-%m-%d %H:%M:%S", &tm);
    const std::string line = std::string(stamp) + "  " + r.what + "  " + r.where + "\n";
    std::lock_guard l(g_mu);
    g_log.push_back(std::move(r));
    if (g_log.size() > 500) g_log.pop_front();
    if (g_file.empty()) return;
    if (FILE* f = std::fopen(g_file.c_str(), "ab")) {
        std::fwrite(line.data(), 1, line.size(), f);
        const long size = std::ftell(f);
        std::fclose(f);
        if (size > (1L << 20)) {
            std::string all;
            if (FILE* in = std::fopen(g_file.c_str(), "rb")) {
                char buf[65536];
                for (size_t n; (n = std::fread(buf, 1, sizeof buf, in)) > 0;) all.append(buf, n);
                std::fclose(in);
            }
            const size_t half = all.find('\n', all.size() / 2);
            if (half != std::string::npos)
                if (FILE* out = std::fopen(g_file.c_str(), "wb")) {
                    std::fwrite(all.data() + half + 1, 1, all.size() - half - 1, out);
                    std::fclose(out);
                }
        }
    }
}

void net_log_file(const std::string& path) {
    std::lock_guard l(g_mu);
    g_file = path;
}

std::vector<NetRequest> net_log_entries() {
    std::lock_guard l(g_mu);
    return {g_log.begin(), g_log.end()};
}

std::string net_url_of(std::string_view words) {
    for (const std::string_view scheme : {"https://", "http://", "ftp://"}) {
        const size_t at = words.find(scheme);
        if (at == std::string_view::npos) continue;
        size_t end = at;
        while (end < words.size() && words[end] != ' ' && words[end] != '\'' && words[end] != '"' && words[end] != '\n') ++end;
        return std::string(words.substr(at, end - at));
    }
    return {};
}

}  // namespace blit

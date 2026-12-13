#pragma once
// Every request blit itself makes of the network, kept: what asked (the
// update check, a grammar's download, a docset, a plugin's git clone, a
// connection to another machine ...) and where to. Logged by whoever
// starts it, from any thread; shown by "Show the network log" (appdiag.cpp)
// and kept across runs in blit's cache (network.log, the last 1 MB).
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct NetRequest {
    i64 when_ms = 0;    // since 1970
    std::string what;   // who asked: "update check", "grammar", "docs page" ...
    std::string where;  // the address (a URL, a host)
};

void net_log(std::string_view what, std::string_view where);
// Where the requests are kept across runs (its folder there already); until
// it is set, only in memory.
void net_log_file(const std::string& path);
// This run's, oldest first (the last 500).
std::vector<NetRequest> net_log_entries();
// The address in a curl command's words (the first that looks like one).
std::string net_url_of(std::string_view words);

}  // namespace blit

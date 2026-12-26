#pragma once
// A file or a text fetched from the web with curl: the one way for a
// feature that wants something of its own (a chip's pack, a docset, a
// table of pins). What each of them needs is done here, so that none
// forgets it: the request is in the network log (netlog.hpp) before it is
// sent; a file is written beside its place under a name of this fetch's
// own and put there whole, or not at all; what a failed or stopped fetch
// had written is gone; a machine without curl is told that it has none.
// Not for a request the user wrote (httpask.hpp), nor blit's own updates
// (appupdate.cpp, which checks what it fetches).
#include <functional>
#include <stop_token>
#include <string>
#include <string_view>

#include "common.hpp"

namespace blit {

struct WebGet {
    std::string what;            // who asks, as the network log says it: "chip pack"
    std::string url;             // (a path here, "/x/y", is its file:// address: the tests')
    int seconds = 30;            // the most it may take
    std::string protocols = {};  // curl's --proto ("=https,file"), "" its own
    bool compressed = false;     // asked for packed, where the server can
    bool retry = false;          // twice more after a hiccup
};

// Into the file `to`, its folder made. Before it is put there, `check` (if
// any) is given the path it was written under: false, and why, keeps it
// out. False with *why in a few words, curl's own where it said some,
// without the address. On a worker: this waits.
bool web_get(const WebGet& get, const std::string& to, std::string* why, const std::stop_token& stop = {},
             const std::function<bool(const std::string& path, std::string* why)>& check = {});
// The same as text, kept nowhere.
bool web_text(const WebGet& get, std::string* text, std::string* why, const std::stop_token& stop = {});

}  // namespace blit

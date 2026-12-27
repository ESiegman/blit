#pragma once
// What the finders of firmware's build systems share (buildsdk.cpp: ESP-IDF,
// PlatformIO, Arduino, MicroPython; buildzephyr.cpp: Zephyr): the machine a
// folder is on, what was found there kept, and a system's tasks added.
#include <algorithm>
#include <cstdlib>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "build.hpp"
#include "common.hpp"
#include "fsio.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit::sdk {

inline std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

template <class Fn>
void each_line(std::string_view text, Fn fn) {
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        fn(text.substr(0, nl));
        if (nl == std::string_view::npos) break;
        text.remove_prefix(nl + 1);
    }
}

// The folder's machine: its host ("" here), what its paths start with
// ("ssh://host"), and its home folder there.
struct Machine {
    std::string host, at, home;
};

inline Machine machine_of(const std::string& root) {
    Machine m;
    std::string there;
    if (split_remote(root, &m.host, &there)) {
        m.at = remote_prefix(m.host);
        const std::shared_ptr<Remote> c = Remote::get(m.host);
        if (c && c->wait_ready(kRemoteWaitMs)) m.home = c->home();
    } else if (const char* h = std::getenv("HOME")) {
        m.home = h;
    }
    return m;
}

// A path of the machine's as the user writes it: ~ for its home.
inline std::string tilde(const Machine& m, const std::string& path) {
    if (!m.home.empty() && path.starts_with(m.home + "/")) return "~" + path.substr(m.home.size());
    return path;
}

inline bool is_file(const Machine& m, const std::string& path) { return fs_kind(m.at + path) == 1; }

// What is found on each machine (by host), and when: kept, though one not
// found is looked for again after kAgainNs, and once blit has installed something.
inline constexpr u64 kAgainNs = 5'000'000'000ull;
template <class T>
struct Kept {
    std::mutex mu;
    struct Found {
        T what;
        u64 at = 0, installs = 0;
    };
    std::map<std::string, Found> by_host;
    template <class Find>
    T get(const std::string& host, Find find) {
        const u64 installs = installed_generation();
        {
            std::lock_guard lock(mu);
            const auto it = by_host.find(host);
            if (it != by_host.end() && (it->second.what.missing.empty() || (now_ns() - it->second.at < kAgainNs && it->second.installs == installs))) return it->second.what;
        }
        T found = find();
        std::lock_guard lock(mu);
        by_host[host] = {found, now_ns(), installs};
        return found;
    }
};

// "3.14" and "3.9" as numbers: which is the newer.
inline bool newer_version(std::string_view a, std::string_view b) {
    while (!a.empty() || !b.empty()) {
        const long x = std::strtol(std::string(a).c_str(), nullptr, 10), y = std::strtol(std::string(b).c_str(), nullptr, 10);
        if (x != y) return x > y;
        const size_t da = a.find('.'), db = b.find('.');
        a = da == std::string_view::npos ? std::string_view{} : a.substr(da + 1);
        b = db == std::string_view::npos ? std::string_view{} : b.substr(db + 1);
    }
    return false;
}

// What a Monitor's row says it opens: the port, where it is known, at its speed.
inline std::string serial_words(const Board& b) { return (b.port.empty() ? std::string("serial port") : b.port) + " at " + std::to_string(b.baud) + " baud"; }

// A task of a system's (its setup and what it needs, from where its SDK was found).
struct Adder {
    std::vector<BuildTask>& out;
    std::string system, setup, missing;
    std::string install = {};  // (what blit can install of it: BuildTask::install)
    BuildTask& add(std::string name, std::string cmd, bool def = false) {
        BuildTask t;
        t.system = system;
        t.name = std::move(name);
        t.cmd = std::move(cmd);
        t.def = def;
        t.setup = setup;
        t.missing = missing;
        if (!missing.empty()) t.install = install;
        out.push_back(std::move(t));
        return out.back();
    }
    // One of blit's own (flash, monitor): it runs no command of the SDK's.
    BuildTask& own(std::string name, std::string what, std::string action, const Board& board, const std::string& program, std::string firmware, std::string before) {
        BuildTask& t = add(std::move(name), std::move(what));
        t.setup.clear();
        t.missing.clear();
        t.install.clear();
        t.action = std::move(action);
        t.board = board;
        t.program = program;
        t.firmware = std::move(firmware);
        t.before = std::move(before);
        if (t.action == "flash") t.kind = "flash";
        return t;
    }
};

}  // namespace blit::sdk

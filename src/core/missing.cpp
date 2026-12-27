#include "missing.hpp"

#include <atomic>
#include <cctype>
#include <mutex>

namespace blit {

namespace {
std::mutex seen_mu;
std::vector<MissingSeen> seen;
std::atomic<u64> seen_gen{0}, installed_gen{0};
}  // namespace

void missing_note(std::string_view key, std::string_view host) {
    if (key.empty()) return;
    {
        std::lock_guard lock(seen_mu);
        bool found = false;
        for (MissingSeen& m : seen)
            if (m.key == key && m.host == host) ++m.times, found = true;
        if (!found) seen.push_back({std::string(key), std::string(host), 1});
    }
    seen_gen.fetch_add(1, std::memory_order_release);
}

// A toast's words say that program is not installed on that machine.
bool toast_says_missing(std::string_view text, std::string_view program, std::string_view host) {
    if (program.empty()) return false;
    const std::string where = "installed on " + machine_name(host);
    for (size_t at = text.find(program); at != std::string_view::npos; at = text.find(program, at + 1)) {
        const auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == '.'; };
        const bool alone = (at == 0 || !word(text[at - 1])) && (at + program.size() >= text.size() || !word(text[at + program.size()]) || text[at + program.size()] == '.');
        if (alone && text.find(where, at) != std::string_view::npos) return true;
    }
    return false;
}

void installed_note() { installed_gen.fetch_add(1, std::memory_order_release); }
u64 installed_generation() { return installed_gen.load(std::memory_order_acquire); }

u64 missing_generation() { return seen_gen.load(std::memory_order_acquire); }

std::vector<MissingSeen> missing_seen() {
    std::lock_guard lock(seen_mu);
    return seen;
}

}  // namespace blit

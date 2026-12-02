#include "missing.hpp"

#include <atomic>
#include <mutex>

namespace blit {

namespace {
std::mutex seen_mu;
std::vector<MissingSeen> seen;
std::atomic<u64> seen_gen{0};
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

u64 missing_generation() { return seen_gen.load(std::memory_order_acquire); }

std::vector<MissingSeen> missing_seen() {
    std::lock_guard lock(seen_mu);
    return seen;
}

}  // namespace blit

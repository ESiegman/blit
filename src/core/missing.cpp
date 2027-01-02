#include "missing.hpp"

#include <atomic>
#include <algorithm>
#include <cctype>
#include <iterator>
#include <mutex>

#include "remote.hpp"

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

// A toast's words say that program is not installed on that machine (written
// as its message has it: "Cython", "cython").
bool toast_says_missing(std::string_view text_as_is, std::string_view program_as_is, std::string_view host) {
    if (program_as_is.empty()) return false;
    const auto lower = [](std::string_view s) {
        std::string out(s);
        for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return out;
    };
    const std::string text = lower(text_as_is), program = lower(program_as_is);
    const std::string where = lower("installed on " + machine_name(host));
    for (size_t at = text.find(program); at != std::string::npos; at = text.find(program, at + 1)) {
        const auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == '.'; };
        const bool alone = (at == 0 || !word(text[at - 1])) && (at + program.size() >= text.size() || !word(text[at + program.size()]) || text[at + program.size()] == '.');
        if (alone && text.find(where, at) != std::string::npos) return true;
    }
    return false;
}

std::string not_installed_for(std::string_view program, const std::string& path) {
    std::string host, there;
    (void)split_remote(path, &host, &there);
    return not_installed(program, host);
}

std::string said_not_installed(std::string_view text) {
    constexpr std::string_view kSaid = " is not installed";
    const size_t at = text.rfind(kSaid);
    if (at == std::string_view::npos) return {};
    size_t from = at;
    while (from > 0 && !std::isspace(static_cast<unsigned char>(text[from - 1]))) --from;
    const std::string_view name = text.substr(from, at - from);
    std::string_view after = text.substr(at + kSaid.size());
    after = after.substr(0, after.find_first_of("\r\n"));
    if (name.empty() || name.find_first_of("/'\"`:") != std::string_view::npos) return {};
    if (after.starts_with(" in /")) return python_need(name, after.substr(4));
    return after.empty() || after.starts_with(" (") ? std::string(name) : std::string();
}

std::vector<std::string> python_argv(std::vector<std::string> argv, const std::string& python, std::string_view module) {
    if (python.empty() || argv.empty()) return argv;
    std::vector<std::string> out = {"/bin/sh", "-c", "if \"$0\" -c 'import " + std::string(module) + "' 2>/dev/null; then exec \"$0\" \"$@\"; fi; exec python3 \"$@\"", python};
    out.insert(out.end(), std::make_move_iterator(argv.begin() + 1), std::make_move_iterator(argv.end()));
    return out;
}

void installed_note() { installed_gen.fetch_add(1, std::memory_order_release); }
u64 installed_generation() { return installed_gen.load(std::memory_order_acquire); }

u64 missing_generation() { return seen_gen.load(std::memory_order_acquire); }

std::vector<MissingSeen> missing_seen() {
    std::lock_guard lock(seen_mu);
    return seen;
}

}  // namespace blit

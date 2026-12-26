#include "tokens.hpp"

#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <map>
#include <mutex>
#include <optional>
#include <set>

#include "common.hpp"
#include "secret.hpp"

namespace blit {

namespace {

constexpr TokenKind kTokens[] = {
    {"github", "GitHub (gh: pull requests, issues, CI runs)", "GH_TOKEN", "gh", "BLIT_GH"},
    {"gitlab", "GitLab (glab: merge requests, pipelines)", "GITLAB_TOKEN", "glab", "BLIT_GLAB"},
    {"wokwi", "Wokwi (wokwi-cli: simulations)", "WOKWI_CLI_TOKEN", "wokwi-cli", "BLIT_WOKWI"},
};

std::mutex mu;
std::map<std::string, u64, std::less<>> changed;  // (by id: how many times it was kept or forgotten)
std::map<std::string, std::optional<std::string>, std::less<>> cache;  // (by id: the keychain's answer, nullopt for none)
// Those the keychain could not be asked for (locked, turned down), when and
// why: asked again after a while, not at each command (blit runs gh by
// itself too, and each time the person may be asked).
struct Unread {
    std::chrono::steady_clock::time_point at;
    std::string why;
};
std::map<std::string, Unread, std::less<>> unread;
int ask_again_ms = 5 * 60'000;
// Those a worker is asking for now: another that wants the same waits for
// its answer, so that the person is asked once.
std::set<std::string, std::less<>> asking;
std::condition_variable_any asked;

bool word_char(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.'; }

// Whether `word` is in `s` as a word of its own: not part of a longer name
// ("gh" in "ghost" or "high"), and not a folder's ("/x/gh" is the program).
bool has_word(std::string_view s, std::string_view word) {
    for (size_t p = s.find(word); p != std::string_view::npos; p = s.find(word, p + 1)) {
        const bool left = p == 0 || !word_char(s[p - 1]);
        const size_t e = p + word.size();
        const bool right = e == s.size() || (!word_char(s[e]) && s[e] != '/');
        if (left && right) return true;
    }
    return false;
}

// (id: the keychain's key without its "token:"; stop: a worker's, which
// waits as long as the keychain takes: with none, no longer than the main
// thread may; whynot: why it could not be read, "" for none kept.)
std::optional<std::string> kept(const std::string& id, const std::stop_token* stop, std::string* whynot = nullptr) {
    u64 before = 0;
    {
        std::unique_lock lock(mu);
        const auto nobody = [&] { return !asking.contains(id); };
        if (stop ? !asked.wait(lock, *stop, nobody) : !asked.wait_for(lock, std::chrono::milliseconds(kSecretSoonMs), nobody)) {
            if (whynot) *whynot = "the keychain has not answered yet";
            return std::nullopt;
        }
        if (const auto it = cache.find(id); it != cache.end()) return it->second;
        if (const auto it = unread.find(id); it != unread.end()) {
            if (std::chrono::steady_clock::now() - it->second.at < std::chrono::milliseconds(ask_again_ms)) {
                if (whynot) *whynot = it->second.why;
                return std::nullopt;
            }
            unread.erase(it);
        }
        if (stop) asking.insert(id);
        before = changed[id];
    }
    // (Not under the lock: the main thread may want another meanwhile.)
    const std::string key = "token:" + id;
    std::string value, why;
    const bool found = stop ? secret_get(key, &value, &why, *stop) : secret_get_soon(key, &value, &why);
    std::lock_guard lock(mu);
    if (stop) asking.erase(id), asked.notify_all();
    if (const auto it = cache.find(id); it != cache.end()) return it->second;  // (kept or forgotten meanwhile)
    if (changed[id] != before) return found && !value.empty() ? std::optional(std::move(value)) : std::nullopt;  // (perhaps the old one: not remembered)
    if (found || why.empty()) return cache[id] = found && !value.empty() ? std::optional(std::move(value)) : std::nullopt;
    if (whynot) *whynot = why;
    // (One stopped, or not answered yet, is no answer.)
    if (stop ? !stop->stop_requested() : !secret_looking(key)) unread[id] = {std::chrono::steady_clock::now(), why};
    return std::nullopt;
}

// (On the main thread. One the keychain has not answered yet goes on, so
// what was known of the token holds no longer: it is asked for again.)
bool change(const std::string& id, const std::optional<std::string>& value, std::string* why) {
    const std::string key = "token:" + id;
    const bool made = value ? secret_set_soon(key, *value, why) : secret_delete_soon(key, why);
    if (!made && !secret_changing(key)) return false;
    std::lock_guard lock(mu);
    ++changed[id];
    unread.erase(id);
    if (made) cache[id] = value;
    else cache.erase(id);
    return made;
}

bool keep(const std::string& id, const std::string& value, std::string* why) { return change(id, value, why); }
bool forget(const std::string& id, std::string* why) { return change(id, std::nullopt, why); }

bool in_environment(const TokenKind& t) {
    const char* v = std::getenv(t.env);
    return v && *v;
}

}  // namespace

std::span<const TokenKind> token_kinds() { return kTokens; }

const TokenKind* token_by_id(std::string_view id) {
    for (const TokenKind& t : kTokens)
        if (id == t.id) return &t;
    return nullptr;
}

std::string token_key(const TokenKind& t) { return std::string("token:") + t.id; }

std::vector<const TokenKind*> tokens_named_in(std::string_view command) {
    std::vector<const TokenKind*> out;
    for (const TokenKind& t : kTokens) {
        const char* own = std::getenv(t.stand_in);
        if (has_word(command, t.program) || (own && *own && command.find(own) != std::string_view::npos)) out.push_back(&t);
    }
    return out;
}

std::vector<std::string> token_env(std::string_view command, std::string* why, const std::stop_token* stop) {
    std::vector<std::string> out;
    for (const TokenKind* t : tokens_named_in(command)) {
        if (in_environment(*t)) continue;  // (blit's own is the program's already)
        std::string whynot;
        if (const std::optional<std::string> v = kept(t->id, stop, &whynot)) out.push_back(std::string(t->env) + "=" + *v);
        else if (why && !whynot.empty()) *why = std::string(t->env) + " could not be read, and " + t->program + " runs without it: " + whynot;
    }
    return out;
}

bool token_available(const TokenKind& t, std::string* why) { return in_environment(t) || kept(t.id, nullptr, why).has_value(); }

bool token_keep(const TokenKind& t, const std::string& value, std::string* why) { return keep(t.id, value, why); }
bool token_forget(const TokenKind& t, std::string* why) { return forget(t.id, why); }

std::string server_token(const std::string& address, const std::stop_token& stop) { return kept("gitea:" + address, &stop).value_or(std::string()); }
bool server_token_keep(const std::string& address, const std::string& value, std::string* why) { return keep("gitea:" + address, value, why); }
bool server_token_forget(const std::string& address, std::string* why) { return forget("gitea:" + address, why); }

void token_cache_clear() {
    std::lock_guard lock(mu);
    cache.clear();
    unread.clear();
}

void token_ask_again_after(int ms) {
    std::lock_guard lock(mu);
    ask_again_ms = ms;
}

}  // namespace blit

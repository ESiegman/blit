#include "tokens.hpp"

#include <cstdlib>
#include <map>
#include <mutex>
#include <optional>

#include "secret.hpp"

namespace blit {

namespace {

constexpr TokenKind kTokens[] = {
    {"github", "GitHub (gh: pull requests, issues, CI runs)", "GH_TOKEN", "gh", "BLIT_GH"},
    {"gitlab", "GitLab (glab: merge requests, pipelines)", "GITLAB_TOKEN", "glab", "BLIT_GLAB"},
    {"wokwi", "Wokwi (wokwi-cli: simulations)", "WOKWI_CLI_TOKEN", "wokwi-cli", "BLIT_WOKWI"},
};

std::mutex mu;
std::map<std::string, std::optional<std::string>, std::less<>> cache;  // (by id: the keychain's answer, nullopt for none)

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

// (id: the keychain's key without its "token:")
std::optional<std::string> kept(const std::string& id) {
    std::lock_guard lock(mu);
    if (const auto it = cache.find(id); it != cache.end()) return it->second;
    std::string value, why;
    std::optional<std::string> got;
    if (secret_get("token:" + id, &value, &why) && !value.empty()) got = std::move(value);
    cache[id] = got;
    return got;
}

bool keep(const std::string& id, const std::string& value, std::string* why) {
    if (!secret_set("token:" + id, value, why)) return false;
    std::lock_guard lock(mu);
    cache[id] = value;
    return true;
}

bool forget(const std::string& id, std::string* why) {
    if (!secret_delete("token:" + id, why)) return false;
    std::lock_guard lock(mu);
    cache[id] = std::nullopt;
    return true;
}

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

std::vector<std::string> token_env(std::string_view command) {
    std::vector<std::string> out;
    for (const TokenKind* t : tokens_named_in(command)) {
        if (in_environment(*t)) continue;  // (blit's own is the program's already)
        if (const std::optional<std::string> v = kept(t->id)) out.push_back(std::string(t->env) + "=" + *v);
    }
    return out;
}

bool token_available(const TokenKind& t) { return in_environment(t) || kept(t.id).has_value(); }

bool token_keep(const TokenKind& t, const std::string& value, std::string* why) { return keep(t.id, value, why); }
bool token_forget(const TokenKind& t, std::string* why) { return forget(t.id, why); }

std::string server_token(const std::string& address) { return kept("gitea:" + address).value_or(std::string()); }
bool server_token_keep(const std::string& address, const std::string& value, std::string* why) { return keep("gitea:" + address, value, why); }
bool server_token_forget(const std::string& address, std::string* why) { return forget("gitea:" + address, why); }

void token_cache_clear() {
    std::lock_guard lock(mu);
    cache.clear();
}

}  // namespace blit

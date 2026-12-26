// The answers given to blit's questions (askhistory.hpp).
#include "askhistory.hpp"

#include <algorithm>
#include <cctype>

#include "statedb.hpp"

namespace blit {

std::string ask_key(std::string_view prompt) {
    std::string out;
    int depth = 0;
    char quote = 0;
    for (size_t i = 0; i < prompt.size(); ++i) {
        const char c = prompt[i];
        if (quote) {
            if (c == quote) quote = 0;
            continue;
        }
        if (c == '(') { ++depth; continue; }
        if (c == ')') { depth = std::max(0, depth - 1); continue; }
        if (depth) continue;
        if (c == '"' && prompt.find('"', i + 1) != std::string_view::npos) { quote = c; continue; }
        if (std::isdigit(static_cast<unsigned char>(c))) {
            if (out.empty() || out.back() != '#') out += '#';
            continue;
        }
        if (c == ' ' && (out.empty() || out.back() == ' ')) continue;
        out += c;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

bool ask_secret(std::string_view answer) {
    std::string s(answer);
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    // scheme://user:password@host
    for (size_t at = s.find("://"); at != std::string::npos; at = s.find("://", at + 3)) {
        const std::string_view rest = std::string_view(s).substr(at + 3);
        const std::string_view host = rest.substr(0, rest.find_first_of("/ \t?#"));
        const size_t who = host.rfind('@');
        if (who != std::string_view::npos && host.substr(0, who).find(':') != std::string_view::npos) return true;
    }
    for (const char* w : {"token", "password", "passwd", "passphrase", "secret", "api_key", "apikey", "api-key", "access_key", "access-key"})
        for (size_t at = s.find(w); at != std::string::npos; at = s.find(w, at + 1)) {
            // (A value after it: "token=x", "--password x", "SECRET_KEY: x". "tokens.txt" and "--secret-scan" have none.)
            size_t e = at + std::string_view(w).size();
            while (e < s.size() && (std::isalnum(static_cast<unsigned char>(s[e])) || s[e] == '_')) ++e;
            if (e + 1 < s.size() && (s[e] == '=' || s[e] == ':')) return true;
            const size_t word = s.find_last_of(" \t", at) + 1;
            if (s.compare(word, 2, "--") == 0 && e + 1 < s.size() && s[e] == ' ') return true;
        }
    for (const char* w : {"ghp_", "gho_", "ghu_", "ghs_", "github_pat_", "glpat-", "xoxb-", "xoxp-", "akia", "authorization:", "bearer ", "-----begin"})
        if (const size_t at = s.find(w); at != std::string::npos && (at == 0 || !std::isalnum(static_cast<unsigned char>(s[at - 1])))) return true;
    return false;
}

bool AskHistory::add(std::string_view prompt, std::string_view command, std::string_view text, size_t most) {
    if (text.empty() || text.size() > kAskLongest || text.find('\0') != std::string_view::npos || ask_secret(text)) return false;
    const std::string key = ask_key(prompt);
    std::erase_if(all_, [&](const AskAnswer& a) { return a.prompt == key && a.command == command && a.text == text; });
    all_.insert(all_.begin(), {key, std::string(command), std::string(text)});
    if (most) std::erase_if(all_, [&, n = size_t{0}](const AskAnswer& a) mutable { return a.prompt == key && ++n > most; });
    if (all_.size() > kAskKept) all_.resize(kAskKept);
    return true;
}

// Whether an answer is offered for the question `key` (ask_key's) of `command`.
static bool offered(const AskAnswer& a, std::string_view key, std::string_view command) {
    if (a.prompt == key) return true;
    // (A command's question may have a name in it, "Rename x to": told
    // apart from its other questions by its first word.)
    return !command.empty() && a.command == command && std::string_view(a.prompt).substr(0, a.prompt.find(' ')) == key.substr(0, key.find(' '));
}

std::vector<std::string> AskHistory::list(std::string_view prompt, std::string_view command) const {
    const std::string key = ask_key(prompt);
    std::vector<std::string> out;
    for (const AskAnswer& a : all_) {
        if (out.size() >= kAskOffered) break;
        if (offered(a, key, command) && std::ranges::find(out, a.text) == out.end()) out.push_back(a.text);
    }
    return out;
}

std::vector<AskAnswer> AskHistory::forget(std::string_view prompt, std::string_view command, std::string_view text) {
    const std::string key = ask_key(prompt);
    std::vector<AskAnswer> gone;
    std::erase_if(all_, [&](const AskAnswer& a) {
        if (a.text != text || !offered(a, key, command)) return false;
        gone.push_back(a);
        return true;
    });
    return gone;
}

std::string AskWalk::forget() {
    if (!at_) return draft_;
    list_.erase(list_.begin() + static_cast<std::ptrdiff_t>(at_ - 1));
    at_ = std::min(at_, list_.size());
    return at_ ? list_[at_ - 1] : draft_;
}

bool AskWalk::step(int by, const std::string& typed, std::string* out) {
    if (by > 0) {
        size_t to = at_ + 1;
        // (What is there already, a value put there to start from, is passed over.)
        while (to <= list_.size() && list_[to - 1] == typed) ++to;
        if (to > list_.size()) return false;
        if (!at_) draft_ = typed;
        at_ = to;
        *out = list_[at_ - 1];
        return true;
    }
    if (!at_) return false;
    --at_;
    if (at_ && list_[at_ - 1] == draft_) --at_;
    *out = at_ ? list_[at_ - 1] : draft_;
    return true;
}

void ask_history_load(StateDb& db, AskHistory* out) {
    (void)db.query("SELECT prompt, command, answer FROM ask_history ORDER BY at DESC, id DESC LIMIT ?", {StateValue(static_cast<i64>(kAskKept))}, [&](const StateRow& r) {
        out->put_oldest({std::string(r[0].text()), std::string(r[1].text()), std::string(r[2].text())});
        return true;
    });
}

bool ask_history_keep(StateDb& db, const AskAnswer& a, i64 now, std::string* why, size_t most) {
    return db.transaction([&] {
        return db.exec("DELETE FROM ask_history WHERE prompt = ? AND command = ? AND answer = ?", {StateValue(a.prompt), StateValue(a.command), StateValue(a.text)}, why) &&
               db.exec("INSERT INTO ask_history(prompt, command, answer, at) VALUES (?, ?, ?, ?)", {StateValue(a.prompt), StateValue(a.command), StateValue(a.text), StateValue(now)}, why) &&
               (!most || db.exec("DELETE FROM ask_history WHERE prompt = ? AND id NOT IN (SELECT id FROM ask_history WHERE prompt = ? ORDER BY at DESC, id DESC LIMIT ?)",
                                 {StateValue(a.prompt), StateValue(a.prompt), StateValue(static_cast<i64>(most))}, why));
    }, why);
}

bool ask_history_drop(StateDb& db, const AskAnswer& a, std::string* why) {
    return db.exec("DELETE FROM ask_history WHERE prompt = ? AND command = ? AND answer = ?", {StateValue(a.prompt), StateValue(a.command), StateValue(a.text)}, why);
}

bool ask_history_forget(StateDb& db, std::string* why) { return db.exec("DELETE FROM ask_history", {}, why); }

}  // namespace blit

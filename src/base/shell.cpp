#include "shell.hpp"

namespace blit {

std::string sh_quote_inside(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (const char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    return out;
}

std::string sh_quote(std::string_view s) { return "'" + sh_quote_inside(s) + "'"; }

std::string sh_word(std::string_view s, std::string_view also_plain) {
    bool plain = !s.empty();
    for (const char c : s)
        plain = plain && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' || c == '/' || c == ':' ||
                          (c != '\0' && also_plain.find(c) != std::string_view::npos));
    return plain ? std::string(s) : sh_quote(s);
}

std::string sh_join(std::span<const std::string> words, std::string_view also_plain) {
    std::string out;
    for (const std::string& w : words) {
        if (!out.empty()) out += ' ';
        out += sh_word(w, also_plain);
    }
    return out;
}

std::vector<std::string> command_words(std::string_view cmd) {
    std::vector<std::string> out;
    std::string w;
    bool have = false;
    for (size_t i = 0; i < cmd.size(); ++i) {
        const char c = cmd[i];
        if (c == ' ' || c == '\t' || c == '\n') {
            if (have) out.push_back(std::move(w)), w.clear(), have = false;
        } else if (c == '\'') {
            have = true;
            for (++i; i < cmd.size() && cmd[i] != '\''; ++i) w += cmd[i];
        } else if (c == '"') {
            have = true;
            for (++i; i < cmd.size() && cmd[i] != '"'; ++i) {
                if (cmd[i] == '\\' && i + 1 < cmd.size() && (cmd[i + 1] == '"' || cmd[i + 1] == '\\' || cmd[i + 1] == '$' || cmd[i + 1] == '`')) ++i;
                w += cmd[i];
            }
        } else if (c == '\\' && i + 1 < cmd.size()) {
            have = true;
            w += cmd[++i];
        } else {
            have = true;
            w += c;
        }
    }
    if (have) out.push_back(std::move(w));
    return out;
}

// (The words go to the other kind in a variable, as each quotes in its own
// way. csh and tcsh take -l only alone; their .cshrc is read without it.
// " -lc " is what the agent for Windows looks for: its sh is no login one.)
const std::string_view kLoginSh =
    "s=\"${SHELL:-/bin/sh}\"; case \"${s##*/}\" in "
    "false|nologin) exec /bin/sh -lc \"$1\" ;; "
    "sh|bash|zsh|dash|ash|ksh|ksh93|mksh|yash|busybox) exec \"$s\" -lc \"$1\" ;; "
    "csh|tcsh) f=-c ;; *) f=-lc ;; esac; "
    "BLIT_SH=\"$1\"; export BLIT_SH; "
    "exec \"$s\" \"$f\" \"exec /bin/sh -c 'c=\\\"\\$BLIT_SH\\\"; unset BLIT_SH; eval \\\"\\$c\\\"'\"";

std::string sh_run_folder(std::string_view line, const std::string& project) {
    for (const std::string& word : command_words(line)) {
        const size_t slash = word.rfind('/'), eq = word.find('=');
        if (eq != std::string::npos && eq > 0 && word.find('/') > eq) continue;  // (NAME=value, before the program)
        if (word.starts_with('/')) return slash ? word.substr(0, slash) : "/";
        break;
    }
    return project;
}

}  // namespace blit

#include "shell.hpp"

#include <algorithm>
#include <utility>

#include "strutil.hpp"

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

namespace {

// Where the $( at line[at] is closed, or npos. What is in it is a command of
// its own, or a variable's name in a Makefile: part of the word it is in.
size_t substitution_end(std::string_view line, size_t at) {
    if (line.substr(at, 2) != "$(") return std::string_view::npos;
    int depth = 0;
    for (size_t k = at + 1; k < line.size(); ++k)
        if (line[k] == '(') ++depth;
        else if (line[k] == ')' && !--depth) return k;
    return std::string_view::npos;
}

// One word from line[i] on, its quotes and backslashes taken off; `i` goes to
// what ends it (a blank, or one of `ends`).
std::string one_word(std::string_view line, size_t* i, std::string_view ends, bool windows) {
    std::string w;
    size_t k = *i;
    for (; k < line.size(); ++k) {
        const char c = line[k];
        if (kSpace.contains(c) || ends.contains(c)) break;
        if (const size_t end = windows ? std::string_view::npos : substitution_end(line, k); end != std::string_view::npos) {
            w += line.substr(k, end + 1 - k);
            k = end;
            continue;
        }
        if (c == '\'' && !windows) {
            const size_t end = std::min(line.find('\'', k + 1), line.size());
            w += line.substr(k + 1, end - k - 1);
            k = end;
        } else if (c == '"') {
            for (++k; k < line.size() && line[k] != '"'; ++k) {
                if (const size_t end = windows ? std::string_view::npos : substitution_end(line, k); end != std::string_view::npos) {
                    w += line.substr(k, end + 1 - k);
                    k = end;
                    continue;
                }
                if (line[k] == '\\' && k + 1 < line.size() && (windows ? line[k + 1] == '"' : std::string_view("\"\\$`\n").contains(line[k + 1])))
                    if (line[++k] == '\n') continue;  // (a line that goes on)
                w += line[k];
            }
        } else if (c == '\\' && k + 1 < line.size() && (!windows || line[k + 1] == '"')) {
            if (line[++k] != '\n') w += line[k];
        } else {
            w += c;
        }
    }
    *i = std::min(k, line.size());
    return w;
}

}  // namespace

std::vector<std::string> command_words(std::string_view cmd, bool windows) {
    std::vector<std::string> out;
    for (size_t i = 0; i < cmd.size();) {
        if (kSpace.contains(cmd[i])) ++i;
        else if (cmd.substr(i, 2) == "\\\n") i += 2;
        else out.push_back(one_word(cmd, &i, {}, windows));
    }
    return out;
}

std::vector<ShWord> sh_line(std::string_view line, bool ops) {
    constexpr std::string_view kOps = ";&|()<>";
    constexpr std::string_view kPairs[] = {"&&", "||", "|&", ";;", ">>", "<<", ">&", "<&", "&>", "<>", ">|"};
    std::vector<ShWord> out;
    bool first = true;
    for (size_t i = 0; i < line.size();) {
        if (kSpace.contains(line[i])) {
            first |= line[i++] == '\n';
            continue;
        }
        if (line.substr(i, 2) == "\\\n") {
            i += 2;
            continue;
        }
        ShWord w;
        w.at = i;
        if (kOps.contains(line[i])) {
            w.op = true;
            i += std::ranges::find(kPairs, line.substr(i, 2)) == std::end(kPairs) ? 1 : 2;
            w.text = line.substr(w.at, i - w.at);
            first |= w.text.find_first_of("<>") == std::string::npos;  // (a file's name comes after those)
        } else {
            w.text = one_word(line, &i, kOps, false);
            w.first = std::exchange(first, false);
        }
        w.end = i;
        if (ops || !w.op) out.push_back(std::move(w));
    }
    return out;
}

std::vector<std::string> sh_words(std::string_view line, bool words_only) {
    std::vector<std::string> out;
    for (ShWord& w : sh_line(line, !words_only)) out.push_back(std::move(w.text));
    return out;
}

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

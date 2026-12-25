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

std::vector<std::string> sh_split(std::string_view line) {
    std::vector<std::string> out;
    std::string w;
    bool any = false;  // (a word begun: '' is one)
    char quote = 0;
    for (size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        const char next = i + 1 < line.size() ? line[i + 1] : '\0';
        if (quote) {
            if (c == quote) quote = 0;
            else if (quote == '"' && c == '\\' && next && std::string_view("\"\\$`").find(next) != std::string_view::npos) w += next, ++i;
            else w += c;
        } else if (c == '\'' || c == '"') {
            quote = c, any = true;
        } else if (c == '\\' && next) {
            w += next, ++i, any = true;
        } else if (c == ' ' || c == '\t' || c == '\n') {
            if (any) out.push_back(std::move(w));
            w.clear(), any = false;
        } else {
            w += c, any = true;
        }
    }
    if (any) out.push_back(std::move(w));
    return out;
}

std::string sh_run_folder(std::string_view line, const std::string& project) {
    for (const std::string& word : sh_split(line)) {
        const size_t slash = word.rfind('/'), eq = word.find('=');
        if (eq != std::string::npos && eq > 0 && word.find('/') > eq) continue;  // (NAME=value, before the program)
        if (word.starts_with('/')) return slash ? word.substr(0, slash) : "/";
        break;
    }
    return project;
}

}  // namespace blit

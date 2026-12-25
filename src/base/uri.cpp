#include "uri.hpp"

#include <algorithm>

namespace blit {

namespace {

constexpr std::string_view kSchemes[] = {"https://", "http://", "file://"};
constexpr std::string_view kStops = ".,;:!?'*";  // (a sentence's, or a Markdown emphasis's, at an address's end)
constexpr std::string_view kOpen = "([{", kClose = ")]}";

std::string_view unstopped(std::string_view s) {
    while (!s.empty() && kStops.contains(s.back())) s.remove_suffix(1);
    return s;
}

}  // namespace

std::string_view web_uri_at(std::string_view text, size_t at) {
    if (at >= text.size()) return {};
    size_t start = text.substr(at).starts_with("www.") ? 4 : 0;
    for (const std::string_view scheme : kSchemes)
        if (text.substr(at).starts_with(scheme)) start = scheme.size();
    if (!start) return {};
    const bool quoted = at > 0 && text[at - 1] == '\'';  // (a ' may be in an address: only one in quotes ends at it)
    std::string open;
    size_t e = at;
    for (; e < text.size(); ++e) {
        const char c = text[e];
        if (static_cast<unsigned char>(c) <= ' ' || c == 0x7F || c == '"' || c == '<' || c == '>' || c == '`' || (quoted && c == '\'')) break;
        if (const size_t k = kOpen.find(c); k != std::string_view::npos) open += kClose[k];
        if (!kClose.contains(c)) continue;
        if (open.empty() || open.back() != c) break;
        open.pop_back();
    }
    const std::string_view found = unstopped(text.substr(at, e - at));
    return found.size() > start ? found : std::string_view{};
}

std::string_view web_uri_over(std::string_view text, size_t at) {
    std::string_view found;
    for (const std::string_view scheme : kSchemes)
        for (size_t o = text.find(scheme); o != std::string_view::npos && o <= at; o = text.find(scheme, o + 1))
            if (const std::string_view uri = web_uri_at(text, o); at <= o + uri.size() && uri.size() > found.size()) found = uri;
    return found;
}

std::string_view uri_trimmed(std::string_view word) {
    word = unstopped(word);
    for (size_t k = 0; k < kOpen.size() && !word.empty(); ++k) {
        if (word.front() == kOpen[k] && std::ranges::count(word, kClose[k]) <= 1) word.remove_prefix(1);
        if (!word.empty() && word.back() == kClose[k] && std::ranges::count(word, kOpen[k]) < std::ranges::count(word, kClose[k])) word.remove_suffix(1);
    }
    return unstopped(word);
}

size_t link_close(std::string_view text, size_t open) {
    int depth = 0;
    for (size_t k = open; k < text.size() && text[k] != '\n'; ++k)
        if (text[k] == '(') ++depth;
        else if (text[k] == ')' && --depth <= 0) return k;
    return std::string_view::npos;
}

}  // namespace blit

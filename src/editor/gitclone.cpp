#include "gitclone.hpp"

#include <algorithm>

#include "shell.hpp"

namespace blit {

namespace {

std::string_view trimmed_of(std::string_view s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    return a == std::string_view::npos ? std::string_view() : s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

}  // namespace

std::string clone_address(std::string_view typed) {
    typed = trimmed_of(typed);
    if (typed.starts_with("$ ")) typed = trimmed_of(typed.substr(2));
    constexpr std::string_view kCommand = "git clone ";
    if (typed.starts_with(kCommand)) typed = trimmed_of(typed.substr(kCommand.size()));
    return std::string(typed);
}

std::string clone_name(std::string_view s) {
    // (A URL's server is no name for a folder: only what follows it.)
    if (const size_t at = s.find("://"); at != std::string_view::npos) {
        const size_t slash = s.find('/', at + 3);
        s = slash == std::string_view::npos ? std::string_view() : s.substr(slash);
    }
    const auto slashes_off = [&] {
        while (s.ends_with('/')) s.remove_suffix(1);
    };
    slashes_off();
    if (s.ends_with("/.git")) s.remove_suffix(5);
    slashes_off();
    if (const size_t at = s.find_last_of("/:"); at != std::string_view::npos) s.remove_prefix(at + 1);
    if (s.ends_with(".git")) s.remove_suffix(4);
    else if (s.ends_with(".bundle")) s.remove_suffix(7);
    if (s == "." || s == ".." || s == "~" || std::ranges::any_of(s, [](char c) { return static_cast<unsigned char>(c) < 0x20; })) return {};
    return std::string(s);
}

std::string clone_shown(std::string_view address) {
    const size_t scheme = address.find("://");
    if (scheme == std::string_view::npos) return std::string(address);
    const size_t from = scheme + 3, end = std::min(address.find('/', from), address.size());
    const size_t at = address.substr(from, end - from).rfind('@');
    if (at == std::string_view::npos) return std::string(address);
    return std::string(address.substr(0, from)) + std::string(address.substr(from + at + 1));
}

std::string clone_command(std::string_view address, std::string_view dir) {
    // (A repository of the home folder there, which sh finds: not inside quotes.)
    const std::string from = address.starts_with("~/") ? "\"$HOME\"/" + sh_word(address.substr(2)) : sh_word(address);
    return "git clone -- " + from + " " + sh_word(dir);
}

}  // namespace blit

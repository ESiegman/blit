// The address of a document a script provides (see scriptdoc.hpp).
#include "scriptdoc.hpp"

#include <algorithm>

namespace blit {

namespace {
constexpr std::string_view kScheme = "lua://";
constexpr size_t kMost = 4096;
}  // namespace

bool script_address(std::string_view text) { return text.starts_with(kScheme); }

bool script_address_name(std::string_view name) {
    return !name.empty() && name.size() <= 64 && std::ranges::all_of(name, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.';
    });
}

bool script_address_read(std::string_view text, ScriptAddress* out, std::string* why) {
    const auto no = [&](const char* what) {
        *why = std::string(text.substr(0, 200)) + ": " + what;
        return false;
    };
    if (!script_address(text)) return no("an address starts with lua://");
    if (text.size() > kMost) return no("it is too long for an address");
    if (std::ranges::any_of(text, [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; })) return no("an address is one line of text");
    const std::string_view rest = text.substr(kScheme.size());
    const size_t slash = std::min(rest.find('/'), rest.size());
    if (!script_address_name(rest.substr(0, slash))) return no("lua:// is followed by a provider's name: letters, digits, - _ and .");
    out->name = std::string(rest.substr(0, slash));
    out->rest = slash < rest.size() ? std::string(rest.substr(slash + 1)) : std::string();
    return true;
}

std::string ScriptAddress::title() const {
    std::string_view r = rest;
    while (r.ends_with('/')) r.remove_suffix(1);
    if (r.empty()) return name;
    return std::string(r.substr(r.rfind('/') + 1));
}

}  // namespace blit

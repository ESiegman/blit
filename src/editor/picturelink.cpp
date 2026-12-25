// Pictures put into a document (picturelink.hpp).
#include "picturelink.hpp"

#include <cctype>

#include "common.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string percent_read(std::string_view s) {  // (%20 and the like)
    const auto hex = [](char c) { return std::isdigit(static_cast<unsigned char>(c)) ? c - '0' : (c | 0x20) - 'a' + 10; };
    std::string out;
    for (size_t k = 0; k < s.size(); ++k) {
        if (s[k] == '%' && k + 2 < s.size() && std::isxdigit(static_cast<unsigned char>(s[k + 1])) && std::isxdigit(static_cast<unsigned char>(s[k + 2]))) {
            out += static_cast<char>(hex(s[k + 1]) * 16 + hex(s[k + 2]));
            k += 2;
        } else {
            out += s[k];
        }
    }
    return out;
}

std::string_view name_of(std::string_view path) { return path.substr(path.rfind('/') + 1); }  // (npos + 1: all of it)
std::string_view stem_of(std::string_view name) {
    const size_t dot = name.rfind('.');
    return dot == std::string_view::npos || dot == 0 ? name : name.substr(0, dot);
}

}  // namespace

std::string_view picture_kind(std::string_view b) {
    if (b.starts_with("\x89PNG\r\n\x1a\n")) return "png";
    if (b.starts_with("\xFF\xD8\xFF")) return "jpg";
    if (b.starts_with("GIF87a") || b.starts_with("GIF89a")) return "gif";
    if (b.size() >= 12 && b.starts_with("RIFF") && b.substr(8, 4) == "WEBP") return "webp";
    if (b.starts_with(std::string_view("II*\0", 4)) || b.starts_with(std::string_view("MM\0*", 4))) return "tiff";
    if (b.size() > 26 && b.starts_with("BM")) return "bmp";
    return {};
}

std::string picture_new_name(std::string_view document, std::string_view ending, const std::function<bool(const std::string&)>& taken) {
    std::string stem(stem_of(name_of(document)));
    if (stem.empty()) stem = "picture";
    for (int n = 1;; ++n)
        if (std::string name = stem + "-" + std::to_string(n) + "." + std::string(ending); !taken(name)) return name;
}

std::string picture_copy_name(std::string_view file, const std::function<bool(const std::string&)>& taken) {
    const std::string name(name_of(file)), stem(stem_of(name)), ending = name.substr(stem.size());
    if (!taken(name)) return name;
    for (int n = 2;; ++n)
        if (std::string other = stem + "-" + std::to_string(n) + ending; !taken(other)) return other;
}

std::string path_under(std::string_view file, std::string_view folder) {
    while (folder.ends_with('/')) folder.remove_suffix(1);
    if (!file.starts_with(folder) || file.size() <= folder.size() + 1 || file[folder.size()] != '/') return {};
    return std::string(file.substr(folder.size() + 1));
}

std::string picture_link(std::string_view relative) {
    std::string to;
    for (const char c : relative) {  // (what would end the link, or be read as something else in it)
        if (static_cast<u8>(c) <= ' ' || std::string_view("()<>%?#\\\"[]").contains(c)) {
            constexpr std::string_view kHex = "0123456789ABCDEF";
            to += '%';
            to += kHex[static_cast<u8>(c) >> 4];
            to += kHex[static_cast<u8>(c) & 15];
        } else {
            to += c;
        }
    }
    std::string said;  // (the marks that mean something within a line; the rest as it is, to be read in the text)
    for (const char c : stem_of(name_of(relative))) {
        if (std::string_view("\\`*_[]<$&~=").contains(c)) said += '\\';
        said += c;
    }
    return "![" + said + "](" + to + ")";
}

std::string uri_list_file(std::string_view list) {
    while (!list.empty()) {
        const size_t nl = list.find('\n');
        std::string_view line = str_trim(list.substr(0, nl));
        list.remove_prefix(nl == std::string_view::npos ? list.size() : nl + 1);
        if (!line.starts_with("file://")) continue;
        line.remove_prefix(7);
        const size_t root = line.find('/');  // (file://localhost/...)
        if (root == std::string_view::npos) continue;
        return percent_read(line.substr(root));
    }
    return {};
}

std::string picture_source(const std::string& base, std::string_view src, bool web) {
    if (web && (src.starts_with("http://") || src.starts_with("https://"))) return std::string(src);
    if (src.starts_with("http://") || src.starts_with("https://") || src.starts_with("data:") || src.starts_with("//")) return {};
    if (src.starts_with("file://")) src.remove_prefix(7);
    src = src.substr(0, src.find_first_of("?#"));
    std::string path = percent_read(src);
    if (path.empty()) return {};
    static const std::string kept = cache_dir() + "/pictures/";
    static const std::string pinned = blit_state_dir() + "/pins/";
    if (path.starts_with(kept) || path.starts_with(pinned)) return path;  // (a notebook's picture, a pinned one: kept here whatever machine it is on)
    std::string host, there;
    const bool remote = split_remote(base, &host, &there);
    if (path.starts_with('/')) return remote ? remote_path(host, path) : path;
    if (base.empty()) return {};
    while (path.starts_with("./")) path.erase(0, 2);
    return base + "/" + path;
}

}  // namespace blit

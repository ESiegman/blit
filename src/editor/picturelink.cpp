// Pictures put into a document (picturelink.hpp).
#include "picturelink.hpp"

#include <cctype>

#include "common.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "strutil.hpp"
#include "uri.hpp"

namespace blit {

namespace {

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
    std::string stem(stem_of(path_base(document)));
    if (stem.empty()) stem = "picture";
    for (int n = 1;; ++n)
        if (std::string name = stem + "-" + std::to_string(n) + "." + std::string(ending); !taken(name)) return name;
}

std::string picture_copy_name(std::string_view file, const std::function<bool(const std::string&)>& taken) {
    const std::string name(path_base(file)), stem(stem_of(name)), ending = name.substr(stem.size());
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
    const std::string to = percent_escaped(relative, " ()<>?#\\\"[]");  // (what would end the link, or be read as something else in it)
    std::string said;  // (the marks that mean something within a line; the rest as it is, to be read in the text)
    for (const char c : stem_of(path_base(relative))) {
        if (std::string_view("\\`*_[]<$&~=").contains(c)) said += '\\';
        said += c;
    }
    return "![" + said + "](" + to + ")";
}

std::string uri_list_file(std::string_view list) {
    while (!list.empty()) {
        const size_t nl = list.find('\n');
        const std::string_view line = str_trim(list.substr(0, nl));
        list.remove_prefix(nl == std::string_view::npos ? list.size() : nl + 1);
        if (std::string path = file_uri_path(line); !path.empty()) return path;  // (file://localhost/... too)
    }
    return {};
}

std::string picture_source(const std::string& base, std::string_view src, bool web) {
    if (web && (src.starts_with("http://") || src.starts_with("https://"))) return std::string(src);
    if (src.starts_with("http://") || src.starts_with("https://") || src.starts_with("data:") || src.starts_with("//")) return {};
    src = src.substr(0, src.find_first_of("?#"));
    std::string path = src.starts_with("file://") ? file_uri_path(src) : percent_decoded(src);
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

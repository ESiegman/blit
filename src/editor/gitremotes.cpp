#include "gitremotes.hpp"

#include <algorithm>

#include "strutil.hpp"

namespace blit {

std::vector<GitRemote> git_remotes_read(std::string_view said) {
    std::vector<GitRemote> out;
    for (const std::string_view line : str_lines(said)) {
        const size_t gap = line.find_first_of("\t ");
        if (gap == std::string_view::npos || gap == 0) continue;
        const std::string name(line.substr(0, gap));
        std::string_view rest = str_trim(line.substr(gap + 1));
        // (git: "URL (fetch)" and "URL (push)", a line each, and for a partial
        // clone "URL (fetch) [blob:none]"; jj: "URL", or "URL (push: URL)".)
        if (rest.ends_with(']'))
            if (const size_t filter = rest.rfind(" ["); filter != std::string_view::npos) rest = str_trim(rest.substr(0, filter));
        std::string_view pushes;
        bool push_line = false;
        if (rest.ends_with(" (fetch)")) rest.remove_suffix(8);
        else if (rest.ends_with(" (push)")) rest.remove_suffix(7), push_line = true;
        else if (const size_t at = rest.rfind(" (push: "); at != std::string_view::npos && rest.ends_with(')'))
            pushes = rest.substr(at + 8, rest.size() - at - 9), rest = rest.substr(0, at);
        auto it = std::ranges::find(out, name, &GitRemote::name);
        if (it == out.end()) it = out.insert(out.end(), {name, {}, {}});
        if (push_line) pushes = rest;
        else if (it->address.empty()) it->address = std::string(rest);
        if (!pushes.empty() && pushes != it->address && it->pushes.empty()) it->pushes = std::string(pushes);
    }
    return out;
}

bool git_remote_name_ok(std::string_view name) {
    if (name.empty() || name == "@" || name.find_first_of("-/.") == 0 || name.ends_with('/') || name.ends_with('.') || name.ends_with(".lock")) return false;
    if (name.find("..") != std::string_view::npos || name.find("//") != std::string_view::npos || name.find("/.") != std::string_view::npos || name.find("@{") != std::string_view::npos) return false;
    return std::ranges::none_of(name, [](char c) { return static_cast<unsigned char>(c) <= 0x20 || c == 0x7F || std::string_view("~^:?*[\\").contains(c); });
}

std::string git_remote_name_new(const std::vector<GitRemote>& have) {
    for (const char* name : {"origin", "upstream"})
        if (!std::ranges::contains(have, name, &GitRemote::name)) return name;
    return {};
}

VcsWords git_remotes_words(VcsKind kind) { return kind == VcsKind::kJj ? VcsWords{"jj", "git", "remote", "list"} : VcsWords{"remote", "-v"}; }

VcsWords git_remote_words(VcsKind kind, RemoteChange change, const std::string& name, const std::string& to) {
    VcsWords words = kind == VcsKind::kJj ? VcsWords{"jj", "git", "remote"} : VcsWords{"remote"};
    switch (change) {
        case RemoteChange::kAdd: words.push_back("add"); break;
        case RemoteChange::kRename: words.push_back("rename"); break;
        case RemoteChange::kAddress: words.push_back("set-url"); break;
        case RemoteChange::kRemove: words.push_back("remove"); break;
    }
    words.insert(words.end(), {"--", name});
    if (change != RemoteChange::kRemove) words.push_back(to);
    return words;
}

VcsWords git_remote_fetch_words(VcsKind kind, const std::string& name) {
    return kind == VcsKind::kJj ? VcsWords{"jj", "git", "fetch", "--remote", name} : VcsWords{"fetch", name};
}

}  // namespace blit

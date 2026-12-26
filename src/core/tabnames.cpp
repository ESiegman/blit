#include "tabnames.hpp"

#include <algorithm>

namespace blit {

namespace {

std::string_view name_of(std::string_view path) { return path.substr(path.find_last_of('/') + 1); }

}  // namespace

std::vector<size_t> tabs_named(const std::vector<std::string>& tabs, std::string_view typed) {
    std::vector<size_t> whole, base, starts, inside;
    for (size_t i = 0; i < tabs.size(); ++i) {
        const std::string_view name = name_of(tabs[i]);
        if (tabs[i] == typed) whole.push_back(i);
        const std::string_view path = tabs[i];
        const bool tail = path.size() > typed.size() && path.ends_with(typed) && path[path.size() - typed.size() - 1] == '/';
        if (name == typed || (tail && !typed.empty())) base.push_back(i);
        else if (name.starts_with(typed)) starts.push_back(i);
        else if (tabs[i].find(typed) != std::string::npos) inside.push_back(i);
    }
    return !whole.empty() ? whole : !base.empty() ? base : !starts.empty() ? starts : inside;
}

std::vector<std::string> tab_completions(const std::vector<std::string>& tabs, std::string_view typed) {
    std::vector<std::string> out, inside;
    for (size_t i = 0; i < tabs.size(); ++i) {
        const std::string_view path = tabs[i];
        for (size_t from = path.find_last_of('/') + 1;; from = path.substr(0, from - 1).find_last_of('/') + 1) {
            const std::string_view tail = path.substr(from);
            // (Digits alone are a tab's number there, "#" the one before.)
            const bool plain = !tail.empty() && tail != "#" && !std::ranges::all_of(tail, [](char c) { return c >= '0' && c <= '9'; });
            if (plain && tail.find(typed) != std::string_view::npos && tabs_named(tabs, tail) == std::vector<size_t>{i}) {
                (name_of(path).starts_with(typed) ? out : inside).emplace_back(tail);
                break;
            }
            if (from == 0) break;
        }
    }
    out.insert(out.end(), inside.begin(), inside.end());
    return out;
}

}  // namespace blit

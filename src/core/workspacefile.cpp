// A workspace's file, its names and the index of the last one each folder
// was worked in as (workspacefile.hpp).
#include "workspacefile.hpp"

#include <algorithm>
#include <cstdio>

#include "overrides.hpp"

namespace blit {

namespace {

constexpr std::string_view kFirst = "blit workspace 1";

template <class F>
void each_line(std::string_view text, F&& f) {
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view l = text.substr(at, nl - at);
        if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
        f(l);
        at = nl + 1;
    }
}

}  // namespace

std::string workspace_format(const WorkspaceFile& w) {
    std::string out = std::string(kFirst) + "\n";
    for (const std::string& f : w.folders) out += "folder\t" + f + "\n";
    if (!w.perspective.empty()) out += "perspective\t" + w.perspective + "\n";
    for (const WorkspaceFile::Setting& s : w.settings) out += "set\t" + s.key + " = " + lua_literal(s.value) + "\n";
    return out;
}

bool workspace_parse(std::string_view text, WorkspaceFile* out, std::string* why) {
    *out = WorkspaceFile{};
    bool first = true, ok = true;
    each_line(text, [&](std::string_view l) {
        if (!ok) return;
        if (first) {
            first = false;
            if (!l.starts_with("blit workspace ")) ok = false, *why = "not a workspace file";
            return;
        }
        const size_t tab = l.find('\t');
        if (tab == std::string_view::npos) return;
        const std::string_view what = l.substr(0, tab), rest = l.substr(tab + 1);
        if (what == "folder" && !rest.empty()) {
            out->folders.emplace_back(rest);
        } else if (what == "perspective") {
            out->perspective = std::string(rest);
        } else if (what == "set") {
            const size_t eq = rest.find(" = ");
            if (eq == std::string_view::npos) return;
            ConfigValue v;
            std::string bad;
            if (lua_literal_parse(rest.substr(eq + 3), &v, &bad)) workspace_setting(out, rest.substr(0, eq), &v);
        }
    });
    if (first) return *why = "an empty workspace file", false;
    return ok;
}

void workspace_setting(WorkspaceFile* w, std::string_view key, const ConfigValue* v) {
    auto it = std::ranges::find_if(w->settings, [&](const WorkspaceFile::Setting& s) { return s.key == key; });
    if (!v) {
        if (it != w->settings.end()) w->settings.erase(it);
        return;
    }
    if (it != w->settings.end()) {
        it->value = *v;
        return;
    }
    auto at = std::ranges::find_if(w->settings, [&](const WorkspaceFile::Setting& s) { return s.key > key; });
    w->settings.insert(at, {std::string(key), *v});
}

bool workspace_name_ok(std::string_view name) {
    if (name.empty() || name.size() > 60 || name[0] == '.') return false;
    for (const char c : name)
        if (c == '/' || c == '\\' || c == '\n' || c == '\t' || static_cast<unsigned char>(c) < 0x20) return false;
    return true;
}

std::string folder_hash(std::string_view folder) {
    u64 h = 1469598103934665603ull;
    for (const char c : folder) h = (h ^ static_cast<u8>(c)) * 1099511628211ull;
    char name[32];
    std::snprintf(name, sizeof name, "%016llx", static_cast<unsigned long long>(h));
    return name;
}

std::string workspace_last_of(std::string_view text, std::string_view folder) {
    std::string found;
    each_line(text, [&](std::string_view l) {
        const size_t tab = l.rfind('\t');
        if (tab != std::string_view::npos && l.substr(0, tab) == folder) found = std::string(l.substr(tab + 1));
    });
    return found;
}

std::string workspace_last_set(std::string_view text, std::string_view folder, std::string_view name) {
    std::string out;
    each_line(text, [&](std::string_view l) {
        const size_t tab = l.rfind('\t');
        if (l.empty() || (tab != std::string_view::npos && l.substr(0, tab) == folder)) return;
        out += std::string(l) + "\n";
    });
    if (!name.empty()) out += std::string(folder) + "\t" + std::string(name) + "\n";
    return out;
}

}  // namespace blit

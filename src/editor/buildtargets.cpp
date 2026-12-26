#include "buildtargets.hpp"

#include <algorithm>
#include <map>

#include "cmakeproj.hpp"
#include "json.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// Where the word at `from` ends: at a space outside its quotes.
size_t word_end(std::string_view cmd, size_t from) {
    bool quoted = false;
    size_t e = from;
    for (; e < cmd.size() && (quoted || cmd[e] != ' '); ++e) {
        if (cmd[e] == '\'') quoted = !quoted;
        else if (cmd[e] == '\\' && !quoted) ++e;
    }
    return std::min(e, cmd.size());
}

// A file's name without its extension.
std::string_view stem(std::string_view path) {
    path = path.substr(path.rfind('/') + 1);
    return path.substr(0, path.rfind('.'));
}

std::string_view folder(std::string_view path) { return path.substr(0, std::min(path.rfind('/'), path.size())); }

}  // namespace

std::vector<BuildTarget> cmake_build_targets(const CmakeModel& m) {
    std::vector<BuildTarget> out;
    for (const CmakeTarget& t : m.targets) {
        if (t.type == "INTERFACE_LIBRARY") continue;  // (nothing to build)
        BuildTarget b;
        b.name = t.name;
        for (const char c : t.type) b.kind += c == '_' ? ' ' : static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
        if (t.type == "UTILITY") b.kind = "custom target";
        b.compiled = t.sources;
        b.listed = t.others;
        out.push_back(std::move(b));
    }
    return out;
}

std::vector<BuildTarget> meson_build_targets(std::string_view json, std::string_view build) {
    std::vector<BuildTarget> out;
    json::Doc doc;
    if (!doc.parse(std::string(json))) return out;
    struct Of {
        std::string name, at;  // (the folder of the build folder it is made in: "" the build folder's own)
    };
    std::vector<Of> of;
    std::map<std::string, int> names, places;  // (how many have a name, and a name in a folder)
    for (const json::Value t : doc.root()) {
        BuildTarget b;
        b.kind = std::string(t["type"].str());
        Of o{std::string(t["name"].str()), {}};
        if (o.name.empty()) continue;
        for (const json::Value f : t["filename"]) {
            std::string_view made = f.str();
            if (made.starts_with(build) && made.substr(build.size()).starts_with('/')) o.at = std::string(folder(made.substr(build.size()))).erase(0, 1);
            break;
        }
        const auto whole = [&](std::string_view path) {
            return path.starts_with('/') ? std::string(path) : std::string(folder(t["defined_in"].str())) + "/" + std::string(path);
        };
        for (const json::Value s : t["target_sources"])
            for (const json::Value f : s["sources"]) b.compiled.push_back(whole(f.str()));
        for (const json::Value f : t["extra_files"]) b.listed.push_back(whole(f.str()));
        ++names[o.name];
        ++places[o.at + "/" + o.name];
        out.push_back(std::move(b));
        of.push_back(std::move(o));
    }
    for (size_t i = 0; i < out.size(); ++i) {
        std::string& name = out[i].name;
        name = of[i].name;
        if (names[name] == 1) continue;
        name = (of[i].at.empty() ? "." : of[i].at) + "/" + name;
        if (places[of[i].at + "/" + of[i].name] == 1) continue;
        std::string kind = out[i].kind;  // (a library of both kinds: "util:static_library")
        std::ranges::replace(kind, ' ', '_');
        name += ":" + kind;
    }
    return out;
}

std::vector<BuildTarget> targets_of_file(const std::vector<BuildTarget>& targets, std::string_view file, std::string* by) {
    by->clear();
    std::vector<BuildTarget> out;
    const auto has = [&](const std::vector<std::string>& of, std::string_view f) { return std::ranges::find(of, f) != of.end(); };
    for (const BuildTarget& t : targets)
        if (has(t.compiled, file) || has(t.listed, file)) out.push_back(t);
    if (!out.empty() || stem(file).empty()) return out;
    for (const bool beside : {true, false}) {
        for (const BuildTarget& t : targets)
            for (const std::string& s : t.compiled) {
                if (stem(s) != stem(file) || (beside && folder(s) != folder(file)) || (!by->empty() && s != *by)) continue;
                *by = s;
                out.push_back(t);
                break;
            }
        if (!out.empty()) break;
    }
    return out;
}

const std::vector<std::string>& meson_types() {
    static const std::vector<std::string> types = {"", "debug", "debugoptimized", "release", "minsize", "plain"};
    return types;
}

std::string with_meson(std::string cmd, const std::string& type, const std::string& target) {
    constexpr std::string_view kSetup = "meson setup ", kCompile = "meson compile -C ", kTest = "meson test -C ";
    const bool cleans = cmd.find(" --clean") != std::string::npos;
    if (!type.empty() && cmd.find("--buildtype") == std::string::npos) {
        const std::string given = " --buildtype=" + type;
        if (const size_t setup = cmd.find(kSetup); setup != std::string::npos) {
            size_t dir = setup + kSetup.size();
            while (cmd.compare(dir, 2, "--") == 0) dir = std::min(word_end(cmd, dir) + 1, cmd.size());
            cmd.insert(word_end(cmd, dir), given);
        } else if (!cleans) {
            for (const std::string_view does : {kCompile, kTest})
                if (const size_t at = cmd.find(does); at != std::string::npos) {
                    const size_t dir = at + does.size();
                    cmd.insert(at, "meson configure " + cmd.substr(dir, word_end(cmd, dir) - dir) + given + " && ");
                    break;
                }
        }
    }
    if (!target.empty() && !cleans)
        if (const size_t at = cmd.find(kCompile); at != std::string::npos) cmd.insert(word_end(cmd, at + kCompile.size()), " " + sh_word(target));
    return cmd;
}

std::string build_dir_named(std::string_view cmd) {
    for (const std::string_view does : {std::string_view("cmake --build "), std::string_view("meson compile -C ")}) {
        const size_t at = cmd.find(does);
        if (at == std::string_view::npos) continue;
        const std::string_view word = cmd.substr(at + does.size(), word_end(cmd, at + does.size()) - at - does.size());
        std::string out;
        for (size_t i = 0; i < word.size(); ++i) {
            if (word[i] == '\\' && i + 1 < word.size()) out += word[++i];
            else if (word[i] != '\'') out += word[i];
        }
        return out;
    }
    return {};
}

}  // namespace blit

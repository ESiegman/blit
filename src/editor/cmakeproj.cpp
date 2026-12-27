#include "cmakeproj.hpp"

#include <algorithm>
#include <map>
#include <set>

#include "build.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "windowshost.hpp"

namespace blit {

namespace {

constexpr const char* kQueryDir = "/.cmake/api/v1/query/client-blit";
constexpr const char* kReplyDir = "/.cmake/api/v1/reply";

bool read_json(const std::string& path, json::Doc* doc) {
    std::string text;
    return fs_read(path, &text, 256u << 20) && doc->parse(text);
}

std::string whole(const std::string& base, std::string_view path) {
    const std::string p = windows_path(path);  // (CMake's own C:/x)
    return p.empty() || p.starts_with('/') ? p : base + "/" + p;
}

}  // namespace

bool cmake_query(const std::string& build, std::string* why) {
    const std::string dir = build + kQueryDir, file = dir + "/query.json";
    static constexpr std::string_view kQuery =
        R"({"requests":[{"kind":"codemodel","version":2},{"kind":"cache","version":2},{"kind":"toolchains","version":1}]})"
        "\n";
    std::string had;
    if (fs_read(file, &had) && had == kQuery) return true;
    return fs_mkdirs(dir, why) && fs_write(file, kQuery, why);
}

bool cmake_read(const std::string& build, CmakeModel* out, std::string* why) {
    // The latest index (their names sort by time), and in it our query's answer.
    std::string index;
    for (const FsEntry& e : fs_list(build + kReplyDir))
        if (!e.dir && e.name.starts_with("index-") && e.name.ends_with(".json") && e.name > index) index = e.name;
    if (index.empty()) return *why = "not configured since blit asked CMake about it", false;
    const std::string reply = build + kReplyDir;
    json::Doc idx;
    if (!read_json(reply + "/" + index, &idx)) return *why = "CMake's answer (" + index + ") cannot be read", false;
    const json::Value mine = idx.root()["reply"]["client-blit"]["query.json"]["responses"];
    if (!mine.is_array()) return *why = "not configured since blit asked CMake about it", false;
    *out = CmakeModel{};
    out->build = build;
    std::string codemodel;
    for (const json::Value r : mine) {
        const std::string_view kind = r["kind"].str(), file = r["jsonFile"].str();
        if (file.empty()) continue;
        json::Doc d;
        if (kind == "codemodel") {
            codemodel = reply + "/" + std::string(file);
        } else if (kind == "cache" && read_json(reply + "/" + std::string(file), &d)) {
            for (const json::Value e : d.root()["entries"]) {
                if (e["name"].str() == "CMAKE_BUILD_TYPE") out->build_type = std::string(e["value"].str());
                else if (e["name"].str() == "CMAKE_GENERATOR") out->generator = std::string(e["value"].str());
            }
        } else if (kind == "toolchains" && read_json(reply + "/" + std::string(file), &d)) {
            for (const json::Value t : d.root()["toolchains"])
                if (const std::string_view p = t["compiler"]["path"].str(); !p.empty()) out->compilers[std::string(t["language"].str())] = std::string(p);
        }
    }
    json::Doc cm;
    if (codemodel.empty() || !read_json(codemodel, &cm)) return *why = "CMake's code model cannot be read", false;
    out->source = windows_path(cm.root()["paths"]["source"].str());
    if (const std::string_view b = cm.root()["paths"]["build"].str(); !b.empty()) out->build = windows_path(b);
    const json::Value configs = cm.root()["configurations"];
    // (A multi-config generator's: the build type's configuration, else the first.)
    json::Value config;
    for (const json::Value c : configs)
        if (!config.exists() || c["name"].str() == out->build_type) config = c;
    for (const json::Value t : config["targets"]) {
        json::Doc td;
        if (!read_json(reply + "/" + std::string(t["jsonFile"].str()), &td)) continue;
        const json::Value r = td.root();
        CmakeTarget ct;
        ct.name = std::string(r["name"].str());
        ct.type = std::string(r["type"].str());
        ct.folder = whole(out->source, r["paths"]["source"].str());
        for (const json::Value n : r["dependencies"])
            if (const std::string_view id = n["id"].str(); !id.empty()) ct.needs.emplace_back(id.substr(0, id.find("::")));
        for (const json::Value a : r["artifacts"]) ct.artifacts.push_back(whole(out->build, a["path"].str()));
        // Each compile group's command: the compiler, its fragments, includes and defines.
        std::vector<std::string> group_cmd;
        for (const json::Value g : r["compileGroups"]) {
            const auto c = out->compilers.find(std::string(g["language"].str()));
            std::string cmd = sh_word(c != out->compilers.end() ? c->second : std::string("c++"));
            for (const json::Value f : g["compileCommandFragments"]) cmd += " " + std::string(f["fragment"].str());
            for (const json::Value i : g["includes"]) cmd += (i["isSystem"].boolean() ? " -isystem " : " -I") + sh_word(whole(out->source, i["path"].str()));
            for (const json::Value d : g["defines"]) cmd += " -D" + sh_word(d["define"].str());
            if (const std::string_view sys = g["sysroot"]["path"].str(); !sys.empty()) cmd += " --sysroot=" + sh_word(sys);
            group_cmd.push_back(std::move(cmd));
        }
        for (const json::Value s : r["sources"]) {
            if (!s["compileGroupIndex"].exists()) {
                if (!s["isGenerated"].boolean()) ct.others.push_back(whole(out->source, s["path"].str()));
                continue;
            }
            const size_t gi = static_cast<size_t>(s["compileGroupIndex"].integer());
            if (gi >= group_cmd.size()) continue;
            const std::string file = whole(out->source, s["path"].str());
            ct.sources.push_back(file);
            ct.commands.push_back(group_cmd[gi] + " -c " + sh_word(file));
        }
        out->targets.push_back(std::move(ct));
    }
    std::ranges::sort(out->targets, [](const CmakeTarget& a, const CmakeTarget& b) { return a.name < b.name; });
    return true;
}

std::vector<const CmakeTarget*> cmake_programs(const CmakeModel& m) {
    std::vector<const CmakeTarget*> all, own;
    for (const CmakeTarget& t : m.targets) {
        if (t.type != "EXECUTABLE" || t.artifacts.empty()) continue;
        all.push_back(&t);
        const bool inside = m.source.empty() || t.folder.empty() || t.folder == m.source || t.folder.starts_with(m.source + "/");
        if (inside && !t.folder.starts_with(m.build + "/_deps/")) own.push_back(&t);
    }
    if (own.empty()) return all;
    // (What another program is built with, itself or through others: an SDK
    // kept in the project has its boot stage there.)
    std::map<std::string_view, const CmakeTarget*> named;
    for (const CmakeTarget& t : m.targets) named[t.name] = &t;
    std::set<std::string_view> used;
    std::vector<const CmakeTarget*> next = own;
    while (!next.empty()) {
        const CmakeTarget* const t = next.back();
        next.pop_back();
        for (const std::string& n : t->needs)
            if (used.insert(n).second)
                if (const auto it = named.find(n); it != named.end()) next.push_back(it->second);
    }
    std::ranges::stable_partition(own, [&](const CmakeTarget* t) { return !used.contains(t->name); });
    return own;
}

std::string cmake_compile_db(const CmakeModel& m) {
    std::string out = "[";
    bool first = true;
    for (const CmakeTarget& t : m.targets)
        for (size_t i = 0; i < t.sources.size(); ++i) {
            out += first ? "\n" : ",\n";
            first = false;
            out += R"(  {"directory":)";
            json::quote(out, m.build);
            out += R"(,"command":)";
            json::quote(out, t.commands[i]);
            out += R"(,"file":)";
            json::quote(out, t.sources[i]);
            out += "}";
        }
    return out + "\n]\n";
}

std::vector<std::string> cmake_listed_presets(std::string_view printed) {
    // Available configure presets:
    //
    //   "debug"   - Debug
    //   "release"
    std::vector<std::string> out;
    for (size_t at = 0; at < printed.size();) {
        size_t nl = printed.find('\n', at);
        if (nl == std::string_view::npos) nl = printed.size();
        const std::string_view l = printed.substr(at, nl - at);
        at = nl + 1;
        const size_t q = l.find('"');
        if (q == std::string_view::npos || l.substr(0, q).find_first_not_of(" \t") != std::string_view::npos) continue;
        const size_t e = l.find('"', q + 1);
        if (e != std::string_view::npos && e > q + 1) out.emplace_back(l.substr(q + 1, e - q - 1));
    }
    return out;
}

namespace {

template <class Fn>
void each_line(std::string_view text, Fn fn) {
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        fn(text.substr(0, nl));
        if (nl == std::string_view::npos) break;
        text.remove_prefix(nl + 1);
    }
}

}  // namespace

std::vector<std::string> cmake_targets(std::string_view out, bool* said) {
    const size_t ff = out.find("\n\f\n");
    const std::string_view help = out.substr(0, ff), made = ff == std::string_view::npos ? std::string_view{} : out.substr(ff + 3);
    *said = !help.empty();
    std::vector<std::string> targets{"all"};
    each_line(help, [&](std::string_view line) {
        std::string name;
        if (line.starts_with("... ")) name = std::string(line.substr(4, line.find(' ', 4) - 4));  // (make's "... name")
        else if (const size_t c = line.find(": phony"); c != std::string_view::npos) name = std::string(line.substr(0, c));  // (Ninja's "name: phony")
        else return;
        // (CMake's own targets, and a file's object, preprocessed and assembly ones, are no target of the project's.)
        static constexpr std::string_view kOwn[] = {"all", "clean", "depend", "edit_cache", "rebuild_cache", "install", "list_install_components", "help", "test", "package", "package_source", "ZERO_CHECK", "ALL_BUILD", "RUN_TESTS"};
        const bool file = name.ends_with(".o") || name.ends_with(".obj") || name.ends_with(".i") || name.ends_with(".s");
        if (!name.empty() && name.find('/') == std::string::npos && !file && std::ranges::find(kOwn, name) == std::end(kOwn) && std::ranges::find(targets, name) == targets.end())
            targets.push_back(name);
    });
    // (Ninja's help lists phony names alone: an executable of the top
    // folder is a file it makes, which Ninja's own list of targets has.)
    each_line(made, [&](std::string_view line) {
        const size_t c = line.find(": ");
        if (c == std::string_view::npos || line.substr(c).find("_EXECUTABLE_LINKER__") == std::string_view::npos) return;
        const std::string name(line.substr(0, c));
        if (name.find('/') == std::string::npos && std::ranges::find(targets, name) == targets.end()) targets.push_back(name);
    });
    return targets;
}

}  // namespace blit

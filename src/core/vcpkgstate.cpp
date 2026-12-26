#include "vcpkgstate.hpp"

#include <algorithm>
#include <cctype>
#include <map>

#include "strutil.hpp"
#include "json.hpp"

namespace blit {

namespace {

std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

std::string cell(std::string_view v) {
    std::string c(v);
    for (char& ch : c)
        if (ch == '\t' || ch == '\n') ch = ' ';
    return c;
}

// JSON with two spaces a level, as presets files are written.
void pretty(std::string& out, json::Value v, int depth) {
    const std::string pad(static_cast<size_t>(depth + 1) * 2, ' '), end(static_cast<size_t>(depth) * 2, ' ');
    if (v.is_object()) {
        if (v.size() == 0) return void(out += "{}");
        out += "{\n";
        size_t i = 0;
        for (const json::Value m : v) {
            out += pad;
            json::quote(out, m.key());
            out += ": ";
            pretty(out, m, depth + 1);
            out += ++i < v.size() ? ",\n" : "\n";
        }
        out += end + "}";
    } else if (v.is_array()) {
        if (v.size() == 0) return void(out += "[]");
        out += "[\n";
        size_t i = 0;
        for (const json::Value m : v) {
            out += pad;
            pretty(out, m, depth + 1);
            out += ++i < v.size() ? ",\n" : "\n";
        }
        out += end + "]";
    } else {
        json::dump(out, v);
    }
}

}  // namespace

std::vector<VcpkgInstalled> vcpkg_status(std::string_view text) {
    std::vector<VcpkgInstalled> out;
    std::map<std::pair<std::string, std::string>, size_t> at;  // (port, triplet) -> out's
    VcpkgInstalled cur;
    std::string feature, status, port_version;
    auto flush = [&] {
        if (!cur.port.empty() && status.find("install ok installed") != std::string::npos) {
            if (!port_version.empty() && port_version != "0") cur.version += "#" + port_version;
            const auto key = std::make_pair(cur.port, cur.triplet);
            if (auto it = at.find(key); it != at.end()) {
                if (!feature.empty()) out[it->second].features.push_back(feature);
                if (!cur.version.empty() && feature.empty()) out[it->second].version = cur.version;
            } else {
                if (!feature.empty()) cur.features.push_back(feature);
                at[key] = out.size();
                out.push_back(cur);
            }
        }
        cur = {};
        feature.clear(), status.clear(), port_version.clear();
    };
    for (size_t pos = 0; pos <= text.size();) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view l = trim(text.substr(pos, nl - pos));
        pos = nl + 1;
        if (l.empty()) {
            flush();
            if (nl >= text.size()) break;
            continue;
        }
        const size_t colon = l.find(':');
        if (colon == std::string_view::npos) continue;
        const std::string_view key = l.substr(0, colon), value = trim(l.substr(colon + 1));
        if (key == "Package") cur.port = value;
        else if (key == "Version") cur.version = value;
        else if (key == "Port-Version") port_version = value;
        else if (key == "Architecture") cur.triplet = value;
        else if (key == "Feature") feature = value;
        else if (key == "Status") status = value;
        if (nl >= text.size()) {
            flush();
            break;
        }
    }
    return out;
}

std::string vcpkg_state_tsv(std::string_view manifest, const std::vector<VcpkgInstalled>& installed) {
    struct Row {
        std::string wanted, features, platform;
        bool named = false;
        std::map<std::string, std::string> by_triplet;  // installed version (features)
    };
    std::map<std::string, Row> rows;
    std::vector<std::string> order;  // the manifest's first, in its order; then those pulled in
    json::Doc doc;
    if (doc.parse(std::string(manifest))) {
        const json::Value root = doc.root();
        std::map<std::string, std::string> overrides;
        for (const json::Value o : root["overrides"]) overrides[std::string(o["name"].str())] = std::string(o["version"].str().empty() ? o["version-string"].str() : o["version"].str());
        for (const json::Value d : root["dependencies"]) {
            Row r;
            r.named = true;
            std::string name;
            if (d.is_string()) {
                name = d.str();
            } else {
                name = d["name"].str();
                if (!d["version>="].str().empty()) r.wanted = ">= " + std::string(d["version>="].str());
                for (const json::Value f : d["features"]) r.features += (r.features.empty() ? "" : " ") + std::string(f.is_string() ? f.str() : f["name"].str());
                if (d["default-features"].exists() && !d["default-features"].boolean()) r.features += (r.features.empty() ? "" : " ") + std::string("(no defaults)");
                r.platform = d["platform"].str();
            }
            if (name.empty()) continue;
            if (const auto o = overrides.find(name); o != overrides.end()) r.wanted = "= " + o->second;
            if (!rows.contains(name)) order.push_back(name);
            rows[name] = std::move(r);
        }
    }
    std::vector<std::string> triplets;
    for (const VcpkgInstalled& i : installed) {
        if (std::ranges::find(triplets, i.triplet) == triplets.end()) triplets.push_back(i.triplet);
        if (!rows.contains(i.port)) order.push_back(i.port);
        std::string v = i.version;
        if (!i.features.empty()) {
            std::vector<std::string> f = i.features;
            std::ranges::sort(f);
            v += " [";
            for (size_t k = 0; k < f.size(); ++k) v += (k ? "," : "") + f[k];
            v += "]";
        }
        rows[i.port].by_triplet[i.triplet] = v;
    }
    std::ranges::sort(triplets);
    std::stable_partition(order.begin(), order.end(), [&](const std::string& n) { return rows[n].named; });
    std::string out = "Port\tIn vcpkg.json\tWanted\tFeatures\tPlatform";
    for (const std::string& t : triplets) out += "\t" + t;
    out += '\n';
    for (const std::string& n : order) {
        const Row& r = rows[n];
        out += cell(n) + "\t" + (r.named ? "yes" : "pulled in") + "\t" + cell(r.wanted) + "\t" + cell(r.features) + "\t" + cell(r.platform);
        for (const std::string& t : triplets) {
            const auto it = r.by_triplet.find(t);
            out += "\t" + (it == r.by_triplet.end() ? std::string(r.named ? "not installed" : "") : cell(it->second));
        }
        out += '\n';
    }
    return out;
}

std::string vcpkg_triplet_for(std::string_view tc, std::string* why) {
    // set(CMAKE_SYSTEM_NAME Linux), set(CMAKE_SYSTEM_PROCESSOR aarch64)
    auto value_of = [&](std::string_view var) -> std::string {
        for (size_t at = 0; (at = tc.find(var, at)) != std::string_view::npos; at += var.size()) {
            // (CMake's commands are in either case, a space before the bracket or none.)
            const std::string_view before = trim(tc.substr(0, at));
            if (!before.ends_with('(')) continue;
            const std::string_view command = trim(before.substr(0, before.size() - 1));
            size_t w = command.size();
            while (w > 0 && (std::isalnum(static_cast<unsigned char>(command[w - 1])) || command[w - 1] == '_')) --w;
            if (str_lower(command.substr(w)) != "set") continue;
            if (before.substr(before.rfind('\n') + 1).contains('#')) continue;  // (in a comment)
            std::string_view rest = tc.substr(at + var.size());
            if (rest.empty() || !std::isspace(static_cast<unsigned char>(rest[0]))) continue;  // (a longer name)
            rest = trim(rest);
            if (rest.starts_with('"')) rest.remove_prefix(1);
            size_t e = 0;
            while (e < rest.size() && rest[e] != ')' && rest[e] != ' ' && rest[e] != '"' && rest[e] != '\n') ++e;
            if (e) return std::string(rest.substr(0, e));
        }
        return {};
    };
    std::string sys = value_of("CMAKE_SYSTEM_NAME"), cpu = value_of("CMAKE_SYSTEM_PROCESSOR");
    std::ranges::transform(sys, sys.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::ranges::transform(cpu, cpu.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const std::string os = sys == "linux" ? "linux" : sys == "darwin" ? "osx" : sys == "windows" ? "windows" : sys == "android" ? "android" : sys == "ios" ? "ios"
                         : sys == "freebsd" ? "freebsd" : sys == "emscripten" ? "emscripten" : std::string();
    if (os.empty()) {
        *why = sys.empty() ? "the toolchain sets no CMAKE_SYSTEM_NAME" : "vcpkg has no triplet for " + sys + " (bare metal)";
        return {};
    }
    if (os == "emscripten") return "wasm32-emscripten";
    const std::string arch = cpu == "aarch64" || cpu == "arm64" ? "arm64" : cpu.starts_with("arm") ? "arm" : cpu == "x86_64" || cpu == "amd64" ? "x64"
                           : cpu == "i686" || cpu == "i386" || cpu == "x86" ? "x86" : cpu == "riscv64" ? "riscv64" : cpu == "ppc64le" ? "ppc64le" : cpu == "s390x" ? "s390x" : std::string();
    if (arch.empty()) {
        *why = cpu.empty() ? "the toolchain sets no CMAKE_SYSTEM_PROCESSOR" : "no vcpkg architecture for " + cpu;
        return {};
    }
    return arch + "-" + os;
}

std::string vcpkg_name(std::string_view name) {
    std::string out;
    for (const char c : name) {
        if (std::isalnum(static_cast<unsigned char>(c))) out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        else if (!out.empty() && out.back() != '-') out += '-';
    }
    while (!out.empty() && out.back() == '-') out.pop_back();
    return out.empty() ? "project" : out;
}

std::string vcpkg_with_port(std::string_view manifest, const std::string& name, const std::string& baseline, const std::string& port, std::string* why) {
    std::string mine;
    json::quote(mine, port);
    if (trim(manifest).empty())
        return "{\n  \"name\": \"" + vcpkg_name(name) + "\",\n  \"version-string\": \"0.1.0\",\n" + (baseline.empty() ? std::string() : "  \"builtin-baseline\": \"" + baseline + "\",\n") +
               "  \"dependencies\": [\n    " + mine + "\n  ]\n}\n";
    json::Doc doc;
    if (!doc.parse(std::string(manifest)) || !doc.root().is_object()) return *why = "vcpkg.json is not JSON blit can read", std::string();
    const json::Value deps = doc.root()["dependencies"];
    for (const json::Value d : deps)
        if ((d.is_string() ? d.str() : d["name"].str()) == port) return *why = "vcpkg.json asks for " + port + " already", std::string();
    // Where they are in its text: the list's [ and ], and the whole's }.
    size_t open = std::string::npos, close = std::string::npos, last = std::string::npos;
    std::string_view key;
    int depth = 0;
    for (size_t i = 0; i < manifest.size(); ++i) {
        const char c = manifest[i];
        if (c == '"') {
            const size_t from = i + 1;
            for (++i; i < manifest.size() && manifest[i] != '"'; ++i) i += manifest[i] == '\\';
            if (depth == 1) key = manifest.substr(from, std::min(i, manifest.size()) - from);  // (a value after it is no list)
        } else if (c == '{' || c == '[') {
            if (++depth == 2 && c == '[' && key == "dependencies") open = i;
        } else if (c == '}' || c == ']') {
            if (--depth == 1 && open != std::string::npos && close == std::string::npos) close = i;
            if (!depth) last = i;
        }
    }
    std::string out(manifest);
    const auto end_before = [&](size_t at) { return manifest.find_last_not_of(" \t\r\n", at - 1); };
    if (close != std::string::npos) {
        const size_t end = end_before(close);
        if (end == open) return out.replace(open, close + 1 - open, "[\n    " + mine + "\n  ]");
        if (manifest.substr(end, close - end).find('\n') == std::string_view::npos) return out.insert(end + 1, ", " + mine);
        // (One a line: under the last, as far in.)
        const size_t line = manifest.rfind('\n', end) + 1;
        return out.insert(end + 1, ",\n" + std::string(manifest.substr(line, manifest.find_first_not_of(" \t", line) - line)) + mine);
    }
    const auto has = [&] {
        for (const json::Value m : doc.root())
            if (m.key() == "dependencies") return true;
        return false;
    };
    if (last == std::string::npos || has()) return *why = "vcpkg.json's dependencies are not a list", std::string();
    const size_t end = end_before(last);
    return out.replace(end + 1, last - end - 1, std::string(manifest[end] == '{' ? "" : ",") + "\n  \"dependencies\": [\n    " + mine + "\n  ]\n");
}

std::string vcpkg_chain_preset(std::string_view user_presets, const std::string& preset, const std::string& toolchain, const std::string& triplet, std::string* why) {
    // The new preset, as JSON.
    std::string mine = "{\"name\":";
    json::quote(mine, preset + "-vcpkg");
    mine += ",\"displayName\":";
    json::quote(mine, preset + " with vcpkg's libraries");
    mine += ",\"inherits\":";
    json::quote(mine, preset);
    mine += ",\"toolchainFile\":\"$env{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake\",\"cacheVariables\":{\"VCPKG_CHAINLOAD_TOOLCHAIN_FILE\":";
    json::quote(mine, toolchain);
    if (!triplet.empty()) {
        mine += ",\"VCPKG_TARGET_TRIPLET\":";
        json::quote(mine, triplet);
    }
    mine += "}}";
    // Put in the user's presets (replacing one of its name), the file's other parts as they were.
    std::string base(trim(user_presets));
    if (base.empty()) base = "{\"version\":6,\"configurePresets\":[]}";
    json::Doc doc;
    if (!doc.parse(base) || !doc.root().is_object()) return *why = "CMakeUserPresets.json is not JSON blit can read", std::string();
    std::string whole = "{";
    bool put = false, first = true;
    for (const json::Value m : doc.root()) {
        whole += first ? "" : ",";
        first = false;
        json::quote(whole, m.key());
        whole += ":";
        if (m.key() != "configurePresets") {
            json::dump(whole, m);
            continue;
        }
        whole += "[";
        bool any = false;
        for (const json::Value p : m) {
            if (p["name"].str() == preset + "-vcpkg") continue;
            whole += any ? "," : "";
            json::dump(whole, p);
            any = true;
        }
        whole += (any ? "," : "") + mine + "]";
        put = true;
    }
    if (!put) whole += std::string(first ? "" : ",") + "\"configurePresets\":[" + mine + "]";
    whole += "}";
    json::Doc made;
    if (!made.parse(whole)) return *why = "the presets could not be put together", std::string();
    std::string out;
    pretty(out, made.root(), 0);
    return out + "\n";
}

}  // namespace blit

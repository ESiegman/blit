#include "fwlibs.hpp"

#include <algorithm>
#include <cctype>

#include "json.hpp"

namespace blit {

namespace {

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

// A word for sh, in single quotes.
std::string quoted(std::string_view w) {
    std::string out = "'";
    for (const char c : w) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    return out + "'";
}

// A query's words in a URL.
std::string url_words(std::string_view s) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    for (const char c : s) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (std::isalnum(u) || c == '-' || c == '_' || c == '.' || c == '~') out += c;
        else out += '%', out += kHex[u >> 4], out += kHex[u & 15];
    }
    return out;
}

std::string text_of(const json::Value& v) {
    if (v.is_string()) return std::string(v.str());
    if (v.is_object()) {  // (a namespace given as an object: its name)
        if (v["name"].is_string()) return std::string(v["name"].str());
    }
    return {};
}

}  // namespace

std::vector<FwLib> pio_search_parse(std::string_view out) {
    std::vector<std::string_view> lines;
    while (!out.empty()) {
        const size_t nl = out.find('\n');
        lines.push_back(trim(out.substr(0, nl)));
        if (nl == std::string_view::npos) break;
        out.remove_prefix(nl + 1);
    }
    std::vector<FwLib> libs;
    // (owner/name, then "Type • version • Published on …", then what it is.)
    for (size_t i = 0; i + 1 < lines.size(); ++i) {
        const std::string_view head = lines[i], kind = lines[i + 1];
        const size_t dot = kind.find("\xE2\x80\xA2");
        if (head.empty() || head.find('/') == std::string_view::npos || head.find("\xE2\x80\xA2") != std::string_view::npos || dot == std::string_view::npos) continue;
        FwLib l;
        l.id = std::string(head);
        std::string_view rest = kind.substr(dot + 3);
        const size_t next = rest.find("\xE2\x80\xA2");
        l.version = std::string(trim(rest.substr(0, next)));
        if (i + 2 < lines.size() && !lines[i + 2].empty()) l.about = std::string(lines[i + 2]);
        libs.push_back(std::move(l));
        i += 1;
    }
    return libs;
}

std::vector<FwLib> arduino_search_parse(std::string_view text) {
    std::vector<FwLib> libs;
    json::Doc doc;
    if (!doc.parse(std::string(text))) return libs;
    const json::Value all = doc.root()["libraries"];
    for (size_t i = 0; i < all.size(); ++i) {
        const json::Value v = all.at(i);
        FwLib l;
        l.id = std::string(v["name"].str());
        if (l.id.empty()) continue;
        json::Value latest = v["latest"];
        if (!latest.is_object()) {  // (an older arduino-cli: its releases by version, the last the latest)
            const json::Value rel = v["releases"];
            for (const json::Value r : rel) latest = r;
        }
        l.version = std::string(latest["version"].str());
        l.about = std::string(latest["sentence"].str());
        libs.push_back(std::move(l));
    }
    return libs;
}

std::vector<FwLib> idf_search_parse(std::string_view text) {
    std::vector<FwLib> libs;
    json::Doc doc;
    if (!doc.parse(std::string(text))) return libs;
    json::Value all = doc.root();
    for (const char* key : {"items", "components", "results", "data"})
        if (all.is_object() && all[key].is_array()) all = all[key];
    if (!all.is_array()) all = {};
    for (size_t i = 0; i < all.size(); ++i) {
        const json::Value v = all.at(i);
        std::string ns = text_of(v["namespace"]), name = text_of(v["name"]);
        if (name.empty()) continue;
        if (ns.empty() && name.find('/') == std::string::npos) ns = "espressif";
        FwLib l;
        l.id = name.find('/') == std::string::npos ? ns + "/" + name : name;
        const json::Value latest = v["latest_version"];
        l.version = latest.is_object() ? std::string(latest["version"].str()) : text_of(latest);
        l.about = latest.is_object() && latest["description"].is_string() ? std::string(latest["description"].str()) : std::string(v["description"].str());
        libs.push_back(std::move(l));
    }
    return libs;
}

std::string include_wanted(std::string_view line) {
    line = trim(line);
    if (!line.starts_with('#')) return {};
    line = trim(line.substr(1));
    if (!line.starts_with("include")) return {};
    line = trim(line.substr(7));
    if (line.size() < 3 || (line[0] != '<' && line[0] != '"')) return {};
    const size_t end = line.find(line[0] == '<' ? '>' : '"', 1);
    if (end == std::string_view::npos) return {};
    std::string_view h = line.substr(1, end - 1);
    if (const size_t slash = h.rfind('/'); slash != std::string_view::npos) h = h.substr(slash + 1);
    if (const size_t dot = h.rfind('.'); dot != std::string_view::npos) h = h.substr(0, dot);
    return std::string(h);
}

std::string header_not_found(std::string_view code, std::string_view message) {
    if (code != "pp_file_not_found" && message.find("file not found") == std::string_view::npos && message.find("No such file or directory") == std::string_view::npos) return {};
    const size_t q = message.find_first_of("'\"");
    if (q == std::string_view::npos) return {};
    const size_t e = message.find(message[q], q + 1);
    if (e == std::string_view::npos) return {};
    std::string h(message.substr(q + 1, e - q - 1));
    if (h.empty() || std::ranges::any_of(h, [](char c) { return c == ' ' || c == '\n'; })) return {};
    return h;
}

std::string fw_lib_install(std::string_view system, const FwLib& lib) {
    if (system == "PlatformIO") return "pio pkg install --library " + quoted(lib.id + (lib.version.empty() ? "" : "@^" + lib.version));
    if (system == "Arduino") return "arduino-cli lib install " + quoted(lib.id + (lib.version.empty() ? "" : "@" + lib.version));
    if (system == "ESP-IDF") return "idf.py add-dependency " + quoted(lib.id + (lib.version.empty() ? "" : "^" + lib.version));
    return {};
}

std::string fw_lib_search(std::string_view system, std::string_view query) {
    if (system == "PlatformIO") return "pio pkg search " + quoted("type:library " + std::string(query));
    if (system == "Arduino") return "arduino-cli lib search " + quoted(query) + " --format json";
    if (system == "ESP-IDF") return "curl -fsSL --max-time 30 " + quoted("https://components.espressif.com/api/components?q=" + url_words(query) + "&per_page=50");
    return {};
}

}  // namespace blit

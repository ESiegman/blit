// (vulnscan.hpp)
#include "vulnscan.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>

#include "json.hpp"
#include "mdtext.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// PyPI's name comparison (PEP 503): lower case, runs of - _ . alike.
std::string normal(std::string_view n) {
    std::string out;
    for (const char c : n) {
        const bool sep = c == '-' || c == '_' || c == '.';
        if (sep) {
            if (out.empty() || out.back() != '-') out += '-';
        } else {
            out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
    }
    return out;
}

std::string first_line(std::string_view s, size_t most = 140) {
    std::string t(s.substr(0, s.find('\n')));
    while (!t.empty() && (t.back() == ' ' || t.back() == '\r')) t.pop_back();
    if (t.size() > most) {
        size_t cut = most;
        while (cut > 0 && (static_cast<unsigned char>(t[cut]) & 0xC0) == 0x80) --cut;
        t = t.substr(0, cut) + "\xE2\x80\xA6";
    }
    return t;
}

std::string joined(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& s : v) out += (out.empty() ? "" : ", ") + s;
    return out;
}

std::string counted(size_t n, const char* one, const char* more) { return std::to_string(n) + " " + (n == 1 ? one : more); }

void add_unique(std::vector<std::string>* v, std::string s) {
    if (!s.empty() && std::ranges::find(*v, s) == v->end()) v->push_back(std::move(s));
}

}  // namespace

double vuln_score(const VulnHit& h) {
    const std::string s = str_lower(h.severity);
    if (s == "critical") return 9;
    if (s == "high") return 7;
    if (s == "moderate" || s == "medium") return 4;
    if (s == "low") return 0.1;
    return std::atof(s.c_str());
}

bool vuln_high(const VulnHit& h) { return vuln_score(h) >= 7; }

std::string vuln_message(const VulnHit& h) {
    // (Its CVE named, where it has one: what the rest of the world calls it.)
    const auto cve = std::ranges::find_if(h.aliases, [](const std::string& a) { return a.starts_with("CVE-"); });
    const std::string aka = cve != h.aliases.end() ? *cve : h.aliases.empty() ? std::string() : h.aliases.front();
    return h.name + " " + h.version + ": " + h.id + (aka.empty() ? "" : " (" + aka + ")") + (h.severity.empty() ? "" : ", severity " + h.severity) + (h.summary.empty() ? "" : ", " + h.summary) +
           (h.fixed.empty() ? std::string("; no fixed version known") : "; fixed in " + joined(h.fixed));
}

std::vector<std::string> vuln_pip_packages(std::string_view text) {
    std::vector<std::string> out;
    json::Doc doc;
    if (!doc.parse(std::string(text))) return out;
    for (const json::Value d : doc.root().is_array() ? doc.root() : doc.root()["dependencies"])
        if (d["skip_reason"].str().empty()) add_unique(&out, std::string(d["name"].str()));
    return out;
}

std::vector<VulnHit> vuln_osv(std::string_view text) {
    std::vector<VulnHit> out;
    json::Doc doc;
    if (!doc.parse(std::string(text))) return out;
    for (const json::Value r : doc.root()["results"]) {
        const std::string source(r["source"]["path"].str());
        for (const json::Value p : r["packages"]) {
            const json::Value pk = p["package"];
            const std::string name(pk["name"].str()), version(pk["version"].str()), eco(pk["ecosystem"].str());
            // (Each advisory by its id; a group names those that are one.)
            std::map<std::string, json::Value> by_id;
            for (const json::Value v : p["vulnerabilities"]) by_id.emplace(std::string(v["id"].str()), v);
            std::vector<std::vector<std::string>> groups;
            std::vector<std::string> severities;
            for (const json::Value g : p["groups"]) {
                std::vector<std::string> ids;
                for (const json::Value id : g["ids"]) ids.emplace_back(id.str());
                if (ids.empty()) continue;
                groups.push_back(std::move(ids));
                severities.emplace_back(g["max_severity"].str());
            }
            for (const auto& [id, v] : by_id)  // (an advisory no group names: its own)
                if (std::ranges::none_of(groups, [&](const std::vector<std::string>& g) { return std::ranges::find(g, id) != g.end(); }))
                    groups.push_back({id}), severities.emplace_back();
            for (size_t gi = 0; gi < groups.size(); ++gi) {
                VulnHit h;
                h.source = source, h.name = name, h.version = version, h.ecosystem = eco, h.severity = severities[gi];
                h.id = groups[gi].front();
                for (const std::string& id : groups[gi]) {
                    if (id != h.id) add_unique(&h.aliases, id);
                    const auto it = by_id.find(id);
                    if (it == by_id.end()) continue;
                    const json::Value v = it->second;
                    for (const json::Value a : v["aliases"]) add_unique(&h.aliases, std::string(a.str()));
                    if (h.summary.empty()) h.summary = first_line(v["summary"].str().empty() ? v["details"].str() : v["summary"].str());
                    if (h.severity.empty()) h.severity = str_lower(v["database_specific"]["severity"].str());
                    for (const json::Value af : v["affected"]) {
                        if (normal(af["package"]["name"].str()) != normal(name)) continue;
                        for (const json::Value range : af["ranges"])
                            for (const json::Value e : range["events"]) add_unique(&h.fixed, std::string(e["fixed"].str()));
                    }
                }
                std::erase(h.aliases, h.id);
                out.push_back(std::move(h));
            }
        }
    }
    return out;
}

std::vector<VulnHit> vuln_pip_audit(std::string_view text, const std::string& source) {
    std::vector<VulnHit> out;
    json::Doc doc;
    if (!doc.parse(std::string(text))) return out;
    const json::Value deps = doc.root().is_array() ? doc.root() : doc.root()["dependencies"];
    for (const json::Value d : deps) {
        for (const json::Value v : d["vulns"]) {
            const std::string id(v["id"].str());
            if (std::ranges::any_of(out, [&](const VulnHit& o) { return o.id == id && o.name == d["name"].str(); })) continue;  // (one advisory twice: once)
            VulnHit h;
            h.source = source, h.name = std::string(d["name"].str()), h.version = std::string(d["version"].str()), h.ecosystem = "PyPI", h.id = id;
            for (const json::Value a : v["aliases"]) add_unique(&h.aliases, std::string(a.str()));
            for (const json::Value f : v["fix_versions"]) add_unique(&h.fixed, std::string(f.str()));
            h.summary = first_line(v["description"].str());
            out.push_back(std::move(h));
        }
    }
    return out;
}

namespace {

// What a name in a lockfile is of: a letter, a digit, npm's @scope.
bool in_name(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == '.' || c == '@' || c == '/'; }

// The version written at the start of what follows a name ("==2.10",
// ": \"4.17.15\"", " v0.1.0", ":31.1-jre=compileClasspath").
std::string version_after(std::string_view l) {
    size_t a = 0;
    while (a < l.size() && !std::isalnum(static_cast<unsigned char>(l[a]))) ++a;
    if (a + 1 < l.size() && l[a] == 'v' && std::isdigit(static_cast<unsigned char>(l[a + 1]))) ++a;
    size_t e = a;
    while (e < l.size() && (std::isalnum(static_cast<unsigned char>(l[e])) || l[e] == '.' || l[e] == '-' || l[e] == '+' || l[e] == '_' || l[e] == '!')) ++e;
    return a < l.size() && std::isdigit(static_cast<unsigned char>(l[a])) ? std::string(l.substr(a, e - a)) : std::string();
}

// What an XML line holds between <tag> and </tag> (a pom.xml's), "" for any other line.
std::string_view tagged(std::string_view l, std::string_view tag) {
    if (!l.starts_with('<') || !l.substr(1).starts_with(tag) || l.substr(1 + tag.size(), 1) != ">") return {};
    l.remove_prefix(tag.size() + 2);
    return l.substr(0, l.find('<'));
}

}  // namespace

VulnLines::VulnLines(std::string_view text) {
    u32 n = 0;
    std::string group;       // (a pom.xml's latest <groupId>)
    Entry* last = nullptr;   // (what a line with only a version is of)
    for (std::string_view l : str_lines(text)) {
        ++n;
        while (!l.empty() && (l.front() == ' ' || l.front() == '\t')) l.remove_prefix(1);
        const auto add = [&](std::string_view name, std::string version, bool installed) {
            std::vector<Entry>& of = named_[normal(name)];
            of.push_back({n, std::move(version), installed});
            last = &of.back();
        };
        // Its version on a line of its own: TOML's, npm's, yarn's, Maven's.
        if (l.starts_with("version") || l.starts_with("\"version\"") || l.starts_with("<version>")) {
            if (std::string v = version_after(l.substr(l.find('n') + 1)); last && (last->version.empty() || last->line + 1 == n) && !v.empty() && !l.starts_with("version==")) {
                last->version = std::move(v);
                last = nullptr;
                continue;
            }
        }
        if (l.starts_with('<')) {  // Maven's pom.xml: the group, then the artifact
            if (const std::string_view g = tagged(l, "groupId"); !g.empty()) group = g;
            else if (const std::string_view a = tagged(l, "artifactId"); !a.empty()) add(group + ":" + std::string(a), {}, true);
            continue;
        }
        // A requirements line ("Jinja2==2.10", "requests[socks]>=2"), a
        // TOML lock's (name = "jinja2"), npm's ("node_modules/x": or "x":,
        // one inside another by the last of its folders).
        bool installed = false;
        if (l.starts_with("name = \"") || l.starts_with("name=\"")) l = l.substr(l.find('"') + 1), installed = true;
        else if (l.starts_with('"') || l.starts_with('\'')) l.remove_prefix(1);
        size_t end = 0;
        while (end < l.size() && in_name(l[end])) ++end;
        if (!end) continue;
        std::string_view name = l.substr(0, end), rest = l.substr(end);
        if (const size_t in = name.rfind("node_modules/"); in != std::string_view::npos) name.remove_prefix(in + 13), installed = true;
        else if (rest.ends_with('{')) installed = true;  // (npm's older lockfile: "x": {)
        if (rest.starts_with(':') && rest.size() > 1 && in_name(rest[1])) {  // Gradle's "group:artifact:version=where it is used"
            size_t e = 1;
            while (e < rest.size() && in_name(rest[e])) ++e;
            if (e < rest.size() && rest[e] == ':') name = l.substr(0, end + e), rest = rest.substr(e), installed = true;
        }
        if (const size_t at = name.rfind('@'); at != std::string_view::npos && at > 0) {  // yarn's and pnpm's "x@4.17.15:"
            rest = l.substr(static_cast<size_t>(name.data() - l.data()) + at + 1);
            name = name.substr(0, at);
            if (name.starts_with('/')) name.remove_prefix(1);
            // (yarn's says what was asked for, "x@^4.17.0:", and the version on the next line)
            add(name, l.ends_with(':') && !rest.empty() && std::isdigit(static_cast<unsigned char>(rest[0])) ? version_after(rest) : std::string(), true);
            continue;
        }
        add(name, version_after(rest), installed);
    }
}

u32 VulnLines::line(std::string_view name, std::string_view version) const {
    const auto it = named_.find(normal(name));
    if (it == named_.end()) return 0;
    const Entry* best = nullptr;
    int most = -1;
    for (const Entry& e : it->second)
        if (const int fits = (!version.empty() && e.version == version ? 2 : 0) + (e.installed ? 1 : 0); fits > most) best = &e, most = fits;
    return best->line;
}

namespace {

// An advisory in the page's words, linked to its own page (`of`: its package, where no heading says it).
std::string advisory(const VulnHit& h, const std::string& of = {}) {
    return of + "[" + h.id + "](https://osv.dev/vulnerability/" + h.id + ")" + (h.aliases.empty() ? "" : " (" + joined(h.aliases) + ")") + (h.severity.empty() ? "" : ", severity " + h.severity) + ": " +
           (h.summary.empty() ? std::string("no summary") : h.summary) + (h.summary.ends_with('.') || h.summary.ends_with("\xE2\x80\xA6") ? " " : ". ") +
           (h.fixed.empty() ? std::string("No fixed version known.") : "Fixed in " + joined(h.fixed) + ".");
}

}  // namespace

std::string vuln_markdown(const std::vector<VulnHit>& hits, const std::string& tool, const std::vector<std::string>& sources, const std::vector<VulnAccepted>& accepted) {
    std::string md = "# Known-vulnerable packages\n\n";
    const std::string from = joined(sources);
    md += "Checked by " + tool + (from.empty() ? std::string() : " (" + from + ")") + ".\n\n";
    std::string apart;  // (the accepted ones)
    if (!accepted.empty()) {
        apart = "\n## Accepted\n\n" + counted(accepted.size(), "advisory is accepted, and not in Problems.", "advisories are accepted, and not in Problems.") + "\n\n";
        for (const VulnAccepted& a : accepted)
            apart += "- " + advisory(a.hit, a.hit.name + " " + a.hit.version + ", ") + " Accepted until " + a.until + ": " + md_escape(a.reason) + "\n";
    }
    if (hits.empty()) return md + (accepted.empty() ? "No known vulnerability in these packages.\n" : "No known vulnerability in these packages but the accepted ones.\n") + apart;
    // (Each package once, its advisories under it; the packages with the most first.)
    std::vector<std::string> order;
    std::map<std::string, std::vector<const VulnHit*>> by;
    for (const VulnHit& h : hits) {
        const std::string key = h.name + " " + h.version;
        if (!by.contains(key)) order.push_back(key);
        by[key].push_back(&h);
    }
    std::stable_sort(order.begin(), order.end(), [&](const std::string& a, const std::string& b) { return by[a].size() > by[b].size(); });
    md += counted(hits.size(), "advisory", "advisories") + " in " + counted(order.size(), "package", "packages") + ".\n";
    for (const std::string& key : order) {
        std::vector<const VulnHit*>& v = by[key];
        std::stable_sort(v.begin(), v.end(), [](const VulnHit* a, const VulnHit* b) { return vuln_score(*a) > vuln_score(*b); });
        // (What fixes them all: the highest of the fixes each needs, as given.)
        md += "\n## " + v.front()->name + " " + v.front()->version + (v.front()->ecosystem.empty() ? "" : " (" + v.front()->ecosystem + ")") + "\n\n";
        for (const VulnHit* h : v) md += "- " + advisory(*h) + "\n";
    }
    return md + apart;
}

}  // namespace blit

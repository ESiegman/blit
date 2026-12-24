// (vulnscan.hpp)
#include "vulnscan.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>

#include "json.hpp"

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

void add_unique(std::vector<std::string>* v, std::string s) {
    if (!s.empty() && std::ranges::find(*v, s) == v->end()) v->push_back(std::move(s));
}

}  // namespace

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

VulnLines::VulnLines(std::string_view text) {
    u32 n = 0;
    for (size_t at = 0; at <= text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view l = text.substr(at, nl - at);
        ++n;
        at = nl + 1;
        while (!l.empty() && (l.front() == ' ' || l.front() == '\t')) l.remove_prefix(1);
        // A requirements line ("Jinja2==2.10", "requests[socks]>=2"), a
        // TOML lock's (name = "jinja2"), npm's ("node_modules/x": or "x":).
        if (l.starts_with("name = \"") || l.starts_with("name=\"")) l = l.substr(l.find('"') + 1);
        if (l.starts_with("\"node_modules/")) l.remove_prefix(14);
        else if (l.starts_with('"')) l.remove_prefix(1);
        size_t end = 0;
        while (end < l.size() && (std::isalnum(static_cast<unsigned char>(l[end])) || l[end] == '-' || l[end] == '_' || l[end] == '.' || l[end] == '@' || l[end] == '/')) ++end;
        if (end) first_.try_emplace(normal(l.substr(0, end)), n);
    }
}

u32 VulnLines::line(std::string_view name) const {
    const auto it = first_.find(normal(name));
    return it == first_.end() ? 0 : it->second;
}

std::string vuln_markdown(const std::vector<VulnHit>& hits, const std::string& tool, const std::vector<std::string>& sources) {
    std::string md = "# Known-vulnerable packages\n\n";
    std::string from;
    for (size_t i = 0; i < sources.size(); ++i) from += (i ? ", " : "") + sources[i];
    md += "Checked by " + tool + (from.empty() ? std::string() : " (" + from + ")") + ".\n\n";
    if (hits.empty()) return md + "No known vulnerability in these packages.\n";
    // (Each package once, its advisories under it; the packages with the most first.)
    std::vector<std::string> order;
    std::map<std::string, std::vector<const VulnHit*>> by;
    for (const VulnHit& h : hits) {
        const std::string key = h.name + " " + h.version;
        if (!by.contains(key)) order.push_back(key);
        by[key].push_back(&h);
    }
    std::stable_sort(order.begin(), order.end(), [&](const std::string& a, const std::string& b) { return by[a].size() > by[b].size(); });
    md += std::to_string(hits.size()) + (hits.size() == 1 ? " advisory" : " advisories") + " in " + std::to_string(order.size()) + (order.size() == 1 ? " package" : " packages") + ".\n";
    for (const std::string& key : order) {
        std::vector<const VulnHit*>& v = by[key];
        std::stable_sort(v.begin(), v.end(), [](const VulnHit* a, const VulnHit* b) { return std::atof(a->severity.c_str()) > std::atof(b->severity.c_str()); });
        // (What fixes them all: the highest of the fixes each needs, as given.)
        md += "\n## " + v.front()->name + " " + v.front()->version + (v.front()->ecosystem.empty() ? "" : " (" + v.front()->ecosystem + ")") + "\n\n";
        for (const VulnHit* h : v) {
            std::string aka;
            for (const std::string& a : h->aliases) aka += (aka.empty() ? "" : ", ") + a;
            std::string fix;
            for (const std::string& f : h->fixed) fix += (fix.empty() ? "" : ", ") + f;
            md += "- [" + h->id + "](https://osv.dev/vulnerability/" + h->id + ")" + (aka.empty() ? "" : " (" + aka + ")") + (h->severity.empty() ? "" : ", severity " + h->severity) + ": " +
                  (h->summary.empty() ? std::string("no summary") : h->summary) + (h->summary.ends_with('.') || h->summary.ends_with("\xE2\x80\xA6") ? " " : ". ") + (fix.empty() ? "No fixed version known." : "Fixed in " + fix + ".") + "\n";
        }
    }
    return md;
}

}  // namespace blit

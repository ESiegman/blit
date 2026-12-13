#include "svcov.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <tuple>

#include "xmltree.hpp"

namespace blit {

namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::vector<std::string> tokens(std::string_view l) {
    std::vector<std::string> out;
    for (size_t i = 0; i < l.size();) {
        while (i < l.size() && (l[i] == ' ' || l[i] == '\t' || l[i] == '\r')) ++i;
        size_t e = i;
        while (e < l.size() && l[e] != ' ' && l[e] != '\t' && l[e] != '\r') ++e;
        if (e > i) out.emplace_back(l.substr(i, e - i));
        i = e;
    }
    return out;
}

bool number(std::string_view s, u64* n) {
    if (s.empty() || s.size() > 18) return false;
    for (const char c : s)
        if (!std::isdigit(static_cast<unsigned char>(c))) return false;
    *n = std::strtoull(std::string(s).c_str(), nullptr, 10);
    return true;
}

std::string unend(std::string s) {
    while (!s.empty() && (s.back() == ':' || s.back() == ',')) s.pop_back();
    return s;
}

CovGroup& group_of(FuncCov* out, const std::string& name) {
    for (CovGroup& g : out->groups)
        if (g.name == name) return g;
    out->groups.push_back({name, {}});
    return out->groups.back();
}

CovPoint& point_of(CovGroup& g, const std::string& name, bool cross) {
    for (CovPoint& p : g.points)
        if (p.name == name) return p;
    g.points.push_back({name, cross, {}});
    return g.points.back();
}

}  // namespace

u32 CovPoint::covered() const {
    u32 n = 0;
    for (const CovBin& b : bins) n += !b.ignored && b.hits >= std::max<u64>(1, b.at_least);
    return n;
}
u32 CovPoint::counted() const {
    u32 n = 0;
    for (const CovBin& b : bins) n += !b.ignored;
    return n;
}
double CovPoint::percent() const { return counted() ? 100.0 * covered() / counted() : 100.0; }
u32 CovGroup::covered() const {
    u32 n = 0;
    for (const CovPoint& p : points) n += p.covered();
    return n;
}
u32 CovGroup::counted() const {
    u32 n = 0;
    for (const CovPoint& p : points) n += p.counted();
    return n;
}
double CovGroup::percent() const { return counted() ? 100.0 * covered() / counted() : 100.0; }

std::string cov_short(std::string_view name) {
    while (!name.empty() && (name.back() == '/' || name.back() == '.')) name.remove_suffix(1);
    const size_t at = name.find_last_of("/.:");
    return std::string(at == std::string_view::npos ? name : name.substr(at + 1));
}

// Verilator's coverage.dat: "C '<\x01key\x02value...>' count" a point each;
// its user points' (page v_user...) are the functional ones, named by
// their comment ("cg.cp.bin", or a cover property's label).
bool cov_read_verilator(std::string_view text, FuncCov* out) {
    bool any = false;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view l = text.substr(at, nl - at);
        at = nl + 1;
        if (!l.starts_with("C '")) continue;
        const size_t close = l.rfind('\'');
        if (close <= 3) continue;
        const std::string_view body = l.substr(3, close - 3);
        u64 count = 0;
        std::string_view tail = l.substr(close + 1);
        while (!tail.empty() && tail[0] == ' ') tail.remove_prefix(1);
        while (!tail.empty() && (tail.back() == '\r' || tail.back() == ' ')) tail.remove_suffix(1);
        number(tail, &count);
        std::map<std::string, std::string> kv;
        for (size_t i = 0; i < body.size();) {
            if (body[i] != '\x01') {
                ++i;
                continue;
            }
            const size_t k = i + 1;
            const size_t v = body.find('\x02', k);
            if (v == std::string_view::npos) break;
            size_t e = body.find('\x01', v + 1);
            if (e == std::string_view::npos) e = body.size();
            kv[std::string(body.substr(k, v - k))] = std::string(body.substr(v + 1, e - v - 1));
            i = e;
        }
        const std::string page = kv["page"];
        if (!page.starts_with("v_user") && !page.starts_with("v_covergroup") && !page.starts_with("v_cover")) continue;
        std::string comment = kv["o"];
        if (comment.empty()) continue;
        std::string g = kv["h"], p = comment, b = "hit";
        if (g.starts_with("TOP.")) g.erase(0, 4);
        // ("cg.cp.bin": a covergroup's bin; "cg.cp": its point)
        if (const size_t d1 = comment.find('.'); d1 != std::string::npos) {
            const size_t d2 = comment.find('.', d1 + 1);
            if (d2 != std::string::npos) g = comment.substr(0, d1), p = comment.substr(d1 + 1, d2 - d1 - 1), b = comment.substr(d2 + 1);
            else g = comment.substr(0, d1), p = comment.substr(d1 + 1);
        } else if (const size_t sl = page.find('/'); sl != std::string::npos && page.starts_with("v_covergroup")) {
            g = page.substr(sl + 1);
        }
        if (g.empty()) g = "cover";
        CovPoint& pt = point_of(group_of(out, g), p, b.find(',') != std::string::npos || b.starts_with("<"));
        pt.bins.push_back({b, count, 1, false});
        any = true;
    }
    return any;
}

bool cov_read_text(std::string_view text, FuncCov* out) {
    CovGroup* g = nullptr;
    CovPoint* p = nullptr;
    bool any = false;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view l = text.substr(at, nl - at);
        at = nl + 1;
        if (l.starts_with("# ")) l.remove_prefix(2);
        const std::vector<std::string> t = tokens(l);
        if (t.empty()) continue;
        const std::string w = lower(unend(t[0]));
        auto name_from = [&](size_t k) -> std::string {
            while (k < t.size() && (lower(unend(t[k])) == "type" || lower(unend(t[k])) == "instance" || t[k] == ":")) ++k;  // ("type: cg", "instance : cg")
            return k < t.size() ? unend(t[k]) : std::string();
        };
        if (w == "type" || w == "covergroup" || w == "instance" || w == "cg") {
            const std::string n = name_from(1);
            if (n.empty() || lower(n) == "coverage" || n.find('%') != std::string::npos) continue;
            g = &group_of(out, n);
            p = nullptr;
            continue;
        }
        if (w == "coverpoint" || w == "cross" || w == "cvp") {
            const std::string n = name_from(1);
            if (n.empty()) continue;
            if (!g) g = &group_of(out, "covergroup");
            p = &point_of(*g, cov_short(n), w == "cross");
            continue;
        }
        if (!p) continue;
        size_t k = 0;
        bool ignored = false;
        if (w == "bin" || w == "bins" || w == "auto") k = 1;
        else if (w == "ignore_bin" || w == "ignore_bins" || w == "illegal_bin" || w == "illegal_bins") k = 1, ignored = true;
        else if (w == "default" && t.size() > 1 && lower(t[1]) == "bin") k = 2;
        else if (t[0].find(':') != std::string::npos || t[0].find('/') != std::string::npos || t[0].find('%') != std::string::npos) continue;
        if (k >= t.size()) continue;
        // (its name: a cross's <a, b> may have spaces in it)
        std::string name = t[k];
        size_t n = k + 1;
        if (name.starts_with("<") && !name.ends_with(">"))
            for (; n < t.size() && !name.ends_with(">"); ++n) name += t[n];
        u64 hits = 0, least = 1;
        if (n >= t.size() || !number(t[n], &hits)) continue;
        if (n + 1 < t.size()) number(t[n + 1], &least);
        if (n + 2 < t.size() && (lower(t[n + 2]) == "excluded" || lower(t[n + 2]) == "ignore" || lower(t[n + 2]) == "illegal")) ignored = true;
        p->bins.push_back({name, hits, std::max<u64>(1, least), ignored});
        any = true;
    }
    std::erase_if(out->groups, [](const CovGroup& x) {
        return std::ranges::all_of(x.points, [](const CovPoint& q) { return q.bins.empty(); });
    });
    return any;
}

bool cov_read_xml(std::string_view text, FuncCov* out) {
    const std::unique_ptr<XmlNode> root = xml_parse(text);
    if (!root) return false;
    bool any = false;
    auto name_of = [](const XmlNode& n) {
        std::string s = n.attr("name");
        if (s.empty()) s = n.get("name");
        return s;
    };
    std::function<void(const XmlNode&, CovGroup*, CovPoint*)> walk = [&](const XmlNode& n, CovGroup* g, CovPoint* p) {
        const std::string tag = lower(n.name);
        if (tag.find("covergroup") != std::string::npos || tag == "cg" || tag == "cgtype" || tag == "cginstance") {
            g = &group_of(out, name_of(n).empty() ? std::string("covergroup") : name_of(n));
            p = nullptr;
        } else if (tag.find("coverpoint") != std::string::npos || tag == "cross" || tag == "cvp") {
            if (!g) g = &group_of(out, "covergroup");
            p = &point_of(*g, cov_short(name_of(n)), tag == "cross");
        } else if ((tag == "bin" || tag.ends_with("bin")) && p) {
            u64 hits = 0, least = 1;
            for (const char* k : {"hits", "count", "hit_count", "value"})
                if (!n.attr(k).empty() && number(n.attr(k), &hits)) break;
                else if (!n.get(k).empty() && number(n.get(k), &hits)) break;
            for (const char* k : {"at_least", "atleast", "goal"})
                if (!n.attr(k).empty()) number(n.attr(k), &least);
            const std::string kind = lower(n.attr("type") + n.attr("kind"));
            p->bins.push_back({name_of(n), hits, std::max<u64>(1, least), tag.starts_with("ignore") || tag.starts_with("illegal") || kind.find("ignore") != std::string::npos ||
                                                                                kind.find("illegal") != std::string::npos});
            any = true;
            return;
        }
        for (const auto& k : n.kids) walk(*k, g, p);
    };
    walk(*root, nullptr, nullptr);
    return any;
}

bool cov_read(std::string_view text, FuncCov* out, std::string* why) {
    *out = {};
    if (text.find("C '\x01") != std::string_view::npos || text.starts_with("# SystemC::Coverage")) {
        if (cov_read_verilator(text, out)) return true;
        *why = "the coverage.dat has no user coverage (cover properties, covergroups): built with --coverage-user?";
        return false;
    }
    size_t s = text.find_first_not_of(" \t\r\n");
    if (s != std::string_view::npos && text[s] == '<') {
        if (cov_read_xml(text, out)) return true;
        *why = "no covergroup, coverpoint, cross or bin elements in the XML";
        return false;
    }
    if (cov_read_text(text, out)) return true;
    *why = "no covergroups found (a report's \"Covergroup\", \"Coverpoint\" and \"bin NAME HITS\" lines)";
    return false;
}

CovMatrix cov_matrix(const CovPoint& cross) {
    CovMatrix m;
    std::map<std::string, size_t> r, c;
    std::vector<std::tuple<size_t, size_t, u64>> cells;
    for (const CovBin& b : cross.bins) {
        if (b.ignored) continue;
        std::string n = b.name;
        if (n.starts_with("<") && n.ends_with(">")) n = n.substr(1, n.size() - 2);
        std::string a, rest;
        if (const size_t comma = n.find(','); comma != std::string::npos) a = n.substr(0, comma), rest = n.substr(comma + 1);
        else if (const size_t x = n.find(" x "); x != std::string::npos) a = n.substr(0, x), rest = n.substr(x + 3);
        else if (const size_t st = n.find('*'); st != std::string::npos) a = n.substr(0, st), rest = n.substr(st + 1);
        else a = n, rest = "";
        auto clean = [](std::string s) {
            while (!s.empty() && s[0] == ' ') s.erase(0, 1);
            while (!s.empty() && s.back() == ' ') s.pop_back();
            return s;
        };
        a = clean(a), rest = clean(rest);
        const auto [ri, rn] = r.try_emplace(a, m.rows.size());
        if (rn) m.rows.push_back(a);
        const auto [ci, cn] = c.try_emplace(rest, m.cols.size());
        if (cn) m.cols.push_back(rest);
        cells.push_back({ri->second, ci->second, b.hits});
    }
    m.hits.assign(m.rows.size(), std::vector<i64>(m.cols.size(), -1));
    for (const auto& [ri, ci, h] : cells) m.hits[ri][ci] = std::max<i64>(m.hits[ri][ci], 0) + static_cast<i64>(h);
    return m;
}

std::string cov_note(const CovPoint& p) {
    char pct[32];
    std::snprintf(pct, sizeof pct, "%.0f%%", p.percent());
    std::string s = std::string(pct) + " " + std::to_string(p.covered()) + "/" + std::to_string(p.counted());
    std::string missing;
    u32 shown = 0, more = 0;
    for (const CovBin& b : p.bins) {
        if (b.ignored || b.hits >= std::max<u64>(1, b.at_least)) continue;
        if (shown < 4) missing += (missing.empty() ? "" : ", ") + b.name + " " + std::to_string(b.hits), ++shown;
        else ++more;
    }
    if (!missing.empty()) s += " \xC2\xB7 " + missing + (more ? " and " + std::to_string(more) + " more" : std::string());
    return s;
}

}  // namespace blit

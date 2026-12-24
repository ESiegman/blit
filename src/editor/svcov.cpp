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

// A bin as a report has it. (A report by instance says a group's bins
// again in its totals: the same ones, not more hits.)
void put_bin(CovBinIndex& bins, CovPoint& p, CovBin b) {
    CovBin& at = bins.at(p, b.name);
    b.hits = std::max(b.hits, at.hits);
    at = std::move(b);
}

}  // namespace

CovGroup& cov_group(FuncCov* c, const std::string& name) {
    for (CovGroup& g : c->groups)
        if (g.name == name) return g;
    c->groups.push_back({name, {}});
    return c->groups.back();
}

CovPoint& cov_point(CovGroup& g, const std::string& name, bool cross) {
    for (CovPoint& p : g.points)
        if (p.name == name) return p;
    g.points.push_back({name, cross, {}});
    return g.points.back();
}

size_t CovBinIndex::find(const CovPoint& p, const std::string& name) {
    if (p.bins.data() != of_ || p.bins.size() != at_.size()) {
        at_.clear();
        for (size_t i = 0; i < p.bins.size(); ++i) at_.emplace(p.bins[i].name, i);
        of_ = p.bins.data();
    }
    const auto it = at_.find(name);
    return it == at_.end() ? static_cast<size_t>(-1) : it->second;
}

CovBin& CovBinIndex::at(CovPoint& p, const std::string& name) {
    if (const size_t i = find(p, name); i < p.bins.size()) return p.bins[i];
    at_.emplace(name, p.bins.size());
    p.bins.push_back({name});
    of_ = p.bins.data();
    return p.bins.back();
}

u32 CovPoint::covered() const {
    u32 n = 0;
    for (const CovBin& b : bins) n += !b.ignored && b.reached() ? b.of : 0;
    return std::max(n, said);
}
u32 CovPoint::counted() const {
    u32 n = 0;
    for (const CovBin& b : bins) n += b.ignored || (expected && b.of > 1) ? 0 : b.of;  // ("<*,low>" and "<add,*>" share one)
    return std::max(n, expected);
}
u32 CovPoint::unnamed() const {
    u32 n = covered();
    for (const CovBin& b : bins) n += b.ignored || b.reached() ? 0 : b.of;
    return counted() - std::min(n, counted());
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
u32 FuncCov::covered() const {
    u32 n = 0;
    for (const CovGroup& g : groups) n += g.repeats ? 0 : g.covered();
    return n;
}
u32 FuncCov::counted() const {
    u32 n = 0;
    for (const CovGroup& g : groups) n += g.repeats ? 0 : g.counted();
    return n;
}

std::string cov_short(std::string_view name) {
    while (!name.empty() && (name.back() == '/' || name.back() == '.' || name.back() == ' ')) name.remove_suffix(1);
    const size_t at = name.find_last_of("/.:");
    return std::string(at == std::string_view::npos ? name : name.substr(at + 1));
}

// Verilator's coverage.dat: "C '<\x01key\x02value...>' count" a point each.
// The functional ones are its covergroups' (page v_covergroup/GROUP, the
// hierarchy ending in the coverpoint and the bin B, Bt saying it is not one
// to cover, s its at_least), and the user's (page v_user..., named by their
// comment: a cover property's label, or "cg.cp.bin").
bool cov_read_verilator(std::string_view text, FuncCov* out) {
    bool any = false;
    CovBinIndex bins;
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
        u64 line = 0, least = 1;
        number(kv["l"], &line);
        number(kv["s"], &least);
        const size_t slash = page.find('/');
        if (const std::string bin = kv["B"], h = kv["h"]; !bin.empty() && page.starts_with("v_covergroup") && slash != std::string::npos) {
            const std::string of = page.substr(slash + 1);
            std::string p = h.size() > bin.size() && h.ends_with("." + bin) ? h.substr(0, h.size() - bin.size() - 1) : h;
            p = p.starts_with(of + ".") ? p.substr(of.size() + 1) : cov_short(p);
            CovPoint& pt = cov_point(cov_group(out, of), p, kv["C"] == "1");
            if (!pt.line) pt.file = kv["f"], pt.line = static_cast<u32>(line);
            CovBin& b = bins.at(pt, bin);  // (each instance of the group has it: added up, as Verilator's own report does)
            b.hits += count, b.at_least = std::max<u64>(1, least), b.ignored = !kv["Bt"].empty();
            any = true;
            continue;
        }
        std::string comment = kv["o"];
        if (comment.empty() || comment.starts_with("blit_t_")) continue;  // (blit's own: what triggers an assertion, svtrigger.hpp)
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
        if (g.size() > p.size() && g.ends_with("." + p)) g.resize(g.size() - p.size() - 1);  // (a property's own scope)
        if (g.empty()) g = "cover";
        CovPoint& pt = cov_point(cov_group(out, g), p, b.find(',') != std::string::npos || b.starts_with("<"));
        if (!pt.line) pt.file = kv["f"], pt.line = static_cast<u32>(line);
        bins.at(pt, b).hits += count;
        any = true;
    }
    return any;
}

// Questa's `coverage report -details` and those like it. A name too long
// for its column has its numbers on the next line; an instance's name may
// have spaces in it, and ends where its percentage begins.
bool cov_read_text(std::string_view text, FuncCov* out) {
    size_t gi = 0, pi = 0;
    size_t point_indent = 0;
    bool in_group = false, in_point = false, any = false;
    std::vector<std::string> types;  // (the TYPE lines' groups)
    CovBinIndex bins;
    std::string held;                // (a bin's line that stopped at its name)
    auto is_percent = [](const std::string& t) { return t.size() > 1 && t.back() == '%' && std::isdigit(static_cast<unsigned char>(t[0])); };
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view l = text.substr(at, nl - at);
        at = nl + 1;
        if (l.starts_with("# ")) l.remove_prefix(2);
        std::vector<std::string> t = tokens(l);
        if (t.empty()) continue;
        if (u64 n = 0; !held.empty() && (number(t[0], &n) || lower(t[0]) == "hit")) {
            t = tokens(held + " " + std::string(l));
        }
        held.clear();
        const std::string w = lower(unend(t[0]));
        const size_t indent = l.find_first_not_of(" \t");
        auto name_from = [&](size_t k) {
            while (k < t.size() && (lower(unend(t[k])) == "type" || lower(unend(t[k])) == "instance" || t[k] == ":")) ++k;  // ("type: cg", "instance : cg")
            std::string s;
            for (; k < t.size() && !is_percent(t[k]); ++k) s += (s.empty() ? "" : " ") + t[k];
            return unend(s);
        };
        if (w == "type" || w == "covergroup" || w == "instance" || w == "cg") {
            const std::string n = name_from(1);
            if (n.empty() || lower(n).starts_with("coverage") || lower(n).starts_with("metric ") || lower(n) == "bins" || n.find('%') != std::string::npos || n.starts_with("===")) continue;
            if (w == "covergroup" && t.size() > 2 && std::ranges::all_of(t.begin() + 1, t.end(), [](const std::string& x) { return std::isdigit(static_cast<unsigned char>(x[0])) || x == "na"; })) continue;
            if (w == "type") types.push_back(n);
            gi = static_cast<size_t>(&cov_group(out, n) - out->groups.data());
            in_group = true, in_point = false;
            continue;
        }
        if (w == "coverpoint" || w == "cross" || w == "cvp") {
            const std::string n = name_from(1);
            if (n.empty()) continue;
            if (!in_group) gi = static_cast<size_t>(&cov_group(out, "covergroup") - out->groups.data()), in_group = true;
            CovGroup& g = out->groups[gi];
            pi = static_cast<size_t>(&cov_point(g, cov_short(n), w == "cross") - g.points.data());
            in_point = true, point_indent = indent;
            continue;
        }
        if (!in_point) continue;
        // (how many it has: `-zeros` names only those not reached, and other reports not all of those)
        if (u64 n = 0, c = 0; w == "covered/total" && t.size() > 3 && number(t[2], &c) && number(t[3], &n)) {
            CovPoint& p = out->groups[gi].points[pi];
            p.said = std::max(p.said, static_cast<u32>(c));
            p.expected = std::max(p.expected, static_cast<u32>(n));
            continue;
        }
        size_t k = 0;
        bool ignored = false;
        if (w == "bin" || w == "bins" || w == "auto") k = 1;
        else if (w == "ignore_bin" || w == "ignore_bins" || w == "illegal_bin" || w == "illegal_bins") k = 1, ignored = true;
        else if (w == "default" && t.size() > 1 && lower(t[1]) == "bin") k = 2, ignored = true;  // (never part of the coverage)
        else if (indent <= point_indent) {
            in_group = in_point = false;  // (the next section: its tables have a name and a count too)
            continue;
        } else if (t[0].find(':') != std::string::npos || t[0].find('/') != std::string::npos || t[0].find('%') != std::string::npos) continue;
        if (k >= t.size()) continue;
        // (its name: a cross's <a, b> may have spaces in it)
        std::string name = t[k];
        size_t n = k + 1;
        if (name.starts_with("<") && !name.ends_with(">"))
            for (; n < t.size() && !name.ends_with(">"); ++n) name += t[n];
        if (n >= t.size() && k) {
            held = l;
            continue;
        }
        // ("hit": in a report of some of a merged database's tests, which does not say how often)
        u64 hits = 0, least = 1;
        const bool only_hit = n < t.size() && lower(t[n]) == "hit" && k;
        if (!only_hit && (n >= t.size() || !number(t[n], &hits))) continue;
        if (n + 1 < t.size()) number(t[n + 1], &least);
        if (n + 2 < t.size() && (lower(t[n + 2]) == "excluded" || lower(t[n + 2]) == "ignore" || lower(t[n + 2]) == "illegal")) ignored = true;
        least = std::max<u64>(1, least);
        u64 of = 1;
        if (k && t.size() > n + 3 && !number(t[n + 2], &of)) of = 1;
        put_bin(bins, out->groups[gi].points[pi], {name, only_hit ? least : hits, least, ignored, {}, static_cast<u32>(std::max<u64>(1, of))});
        any = true;
    }
    std::erase_if(out->groups, [](const CovGroup& x) {
        return std::ranges::all_of(x.points, [](const CovPoint& q) { return q.bins.empty(); });
    });
    // An instance whose type has its bins here too is counted with that.
    // (Which type is only said where one covergroup is declared by that name.)
    for (CovGroup& g : out->groups) {
        if (std::ranges::contains(types, g.name)) continue;
        const std::string path = "/" + g.name;
        for (const CovGroup& of : out->groups) {
            if (!std::ranges::contains(types, of.name) || of.points.size() != g.points.size()) continue;
            const bool same = std::ranges::equal(of.points, g.points, {}, &CovPoint::name, &CovPoint::name);
            if (same) g.repeats = true, g.type = cov_short(of.name);
        }
    }
    return any;
}

bool cov_read_xml(std::string_view text, FuncCov* out) {
    const std::unique_ptr<XmlNode> root = xml_parse(text);
    if (!root) return false;
    bool any = false;
    CovBinIndex bins;
    auto name_of = [](const XmlNode& n) {
        std::string s = n.attr("name");
        if (s.empty()) s = n.get("name");
        return s;
    };
    // (The group and the point by their places: one nested in another adds to
    // the lists they are in, which moves them.)
    constexpr size_t kNone = ~size_t{0};
    const auto group = [&](const std::string& name) {
        const CovGroup* at = &cov_group(out, name);  // (first: it may move the list)
        return static_cast<size_t>(at - out->groups.data());
    };
    std::function<void(const XmlNode&, size_t, size_t)> walk = [&](const XmlNode& n, size_t g, size_t p) {
        const std::string tag = lower(n.name);
        if (tag.find("covergroup") != std::string::npos || tag == "cg" || tag == "cgtype" || tag == "cginstance") {
            g = group(name_of(n).empty() ? std::string("covergroup") : name_of(n));
            p = kNone;
        } else if (tag.find("coverpoint") != std::string::npos || tag == "cross" || tag == "cvp") {
            if (g == kNone) g = group("covergroup");
            CovGroup& of = out->groups[g];
            const CovPoint* at = &cov_point(of, cov_short(name_of(n)), tag == "cross");
            p = static_cast<size_t>(at - of.points.data());
        } else if ((tag == "bin" || tag.ends_with("bin")) && p != kNone) {
            u64 hits = 0, least = 1;
            for (const char* k : {"hits", "count", "hit_count", "value"})
                if (!n.attr(k).empty() && number(n.attr(k), &hits)) break;
                else if (!n.get(k).empty() && number(n.get(k), &hits)) break;
            for (const char* k : {"at_least", "atleast", "goal"})
                if (!n.attr(k).empty()) number(n.attr(k), &least);
            const std::string kind = lower(n.attr("type") + n.attr("kind"));
            put_bin(bins, out->groups[g].points[p], {name_of(n), hits, std::max<u64>(1, least), tag.starts_with("ignore") || tag.starts_with("illegal") || kind.find("ignore") != std::string::npos ||
                                                                                kind.find("illegal") != std::string::npos});
            any = true;
            return;
        }
        for (const auto& k : n.kids) walk(*k, g, p);
    };
    walk(*root, kNone, kNone);
    return any;
}

bool cov_read(std::string_view text, FuncCov* out, std::string* why) {
    *out = {};
    if (text.find("C '\x01") != std::string_view::npos || text.starts_with("# SystemC::Coverage")) {
        if (cov_read_verilator(text, out)) return true;
        *why = "the coverage.dat has no user coverage (cover properties, covergroups): built with --coverage-user?";
        return false;
    }
    if (text.find("CoverGroup Detail Report") != std::string_view::npos) {
        if (cov_read_imc(text, out)) return true;
        *why = "no covergroups in the report";
        return false;
    }
    if (text.find("\nSummary for Variable ") != std::string_view::npos || text.find("\nSummary for Cross ") != std::string_view::npos || text.find("\nSummary for Group ") != std::string_view::npos) {
        if (cov_read_urg(text, out)) return true;
        *why = "no bins in the report (urg's grpinfo.txt has them)";
        return false;
    }
    size_t s = text.find_first_not_of(" \t\r\n");
    if (s != std::string_view::npos && text[s] == '<') {
        // (the root's name, past the <?xml ...?> and any comment)
        const std::string_view head = text.substr(s, 4096);
        if (head.find("UCIS") != std::string_view::npos && cov_read_ucis(text, out)) return true;
        if (head.find("<scope ") != std::string_view::npos && cov_read_nvc(text, out)) return true;
        *out = {};
        if (cov_read_xml(text, out)) return true;
        *why = "no covergroup, coverpoint, cross or bin elements in the XML";
        return false;
    }
    if (cov_read_text(text, out)) return true;
    *why = "no covergroups found (a report's \"Covergroup\", \"Coverpoint\" and \"bin NAME HITS\" lines)";
    return false;
}

namespace {

CovGroup* group_like(FuncCov* c, const CovGroup& g) {
    for (CovGroup& x : c->groups)
        if (x.name == g.name) return &x;
    return nullptr;
}

}  // namespace

void cov_merge(FuncCov* into, const FuncCov& run, const CovRun& as) {
    const u32 base = static_cast<u32>(into->runs.size());
    if (!into->groups.empty())  // (what the other's names stand for may be named here)
        for (CovGroup& g : into->groups)
            for (CovPoint& p : g.points) {
                p.expected = p.counted();
                std::erase_if(p.bins, [](const CovBin& b) { return b.of > 1; });
            }
    const bool first = into->groups.empty();
    CovBinIndex bins;
    if (run.runs.empty()) into->runs.push_back(as);
    for (const CovRun& r : run.runs) into->runs.push_back({r.name, r.from.empty() ? as.from : r.from});
    for (const CovGroup& g : run.groups) {
        CovGroup* to = group_like(into, g);
        if (!to) {
            into->groups.push_back({g.name, {}});
            to = &into->groups.back();
            to->repeats = g.repeats;
        }
        if (to->type.empty()) to->type = g.type;
        to->repeats = to->repeats && g.repeats;
        for (const CovPoint& p : g.points) {
            CovPoint& pt = cov_point(*to, p.name, p.cross);
            pt.expected = std::max(pt.expected, p.counted());
            pt.said = std::max(pt.said, p.said);
            if (!pt.line) pt.file = p.file, pt.line = p.line;
            for (const CovBin& b : p.bins) {
                if (b.of > 1 && !first) continue;
                CovBin& at = bins.at(pt, b.name);
                at.of = b.of;
                at.hits += b.hits;
                at.at_least = std::max(at.at_least, b.at_least);
                at.ignored = at.ignored || b.ignored;
                if (run.runs.empty()) {
                    if (b.hits) at.by.push_back({base, b.hits});
                } else {
                    for (const auto& [r, n] : b.by) at.by.push_back({base + r, n});
                }
            }
        }
    }
}

void cov_attribute(FuncCov* all, const FuncCov& one, const CovRun& as) {
    const u32 run = static_cast<u32>(all->runs.size());
    all->runs.push_back(as);
    CovBinIndex bins;
    for (const CovGroup& g : one.groups) {
        CovGroup* to = group_like(all, g);
        if (!to) continue;
        for (const CovPoint& p : g.points) {
            const auto pt = std::ranges::find(to->points, p.name, &CovPoint::name);
            if (pt == to->points.end()) continue;
            for (const CovBin& b : p.bins)
                if (const size_t i = b.hits ? bins.find(*pt, b.name) : pt->bins.size(); i < pt->bins.size()) pt->bins[i].by.push_back({run, 0});
        }
    }
}

FuncCov cov_of_run(const FuncCov& all, u32 run) {
    FuncCov out = all;
    out.runs.clear();
    if (run < all.runs.size()) out.runs.push_back(all.runs[run]);
    for (CovGroup& g : out.groups)
        for (CovPoint& p : g.points) {
            p.said = 0;
            for (CovBin& b : p.bins) {
                const auto it = std::ranges::find(b.by, run, &std::pair<u32, u64>::first);
                // (how often is not said: reached, as the merged database has it)
                b.hits = it == b.by.end() ? 0 : it->second ? it->second : b.at_least;
                b.by.clear();
                if (b.hits) b.by.push_back({0, b.hits});
            }
        }
    return out;
}

std::vector<CovPart> cov_parts(const FuncCov& all) {
    std::vector<CovPart> out(all.runs.size());
    for (const CovGroup& g : all.groups) {
        if (g.repeats) continue;
        for (const CovPoint& p : g.points)
            for (const CovBin& b : p.bins) {
                if (b.ignored) continue;
                for (const auto& [r, n] : b.by)
                    if (r < out.size()) ++out[r].reached, out[r].alone += b.by.size() == 1;
            }
    }
    return out;
}

std::string cov_by(const FuncCov& c, const CovBin& b, size_t most) {
    std::string s;
    // (those that reached it most often)
    std::vector<std::pair<u32, u64>> by = b.by;
    std::ranges::stable_sort(by, std::ranges::greater(), &std::pair<u32, u64>::second);
    for (size_t i = 0; i < by.size() && i < most; ++i) {
        const auto& [r, n] = by[i];
        s += (s.empty() ? "" : ", ") + (r < c.runs.size() ? c.runs[r].name : std::string("?"));
        if (n && by.size() > 1) s += " (" + std::to_string(n) + ")";
    }
    if (by.size() > most) s += " and " + std::to_string(by.size() - most) + " more";
    return s;
}

CovMatrix cov_matrix(const CovPoint& cross) {
    CovMatrix m;
    std::map<std::string, size_t> r, c;
    std::vector<std::tuple<size_t, size_t, u64>> cells;
    std::vector<size_t> rows0, cols0;  // (all of a row, or of a column, in one bin: "<add,*>" and "<*,small>")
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
        if (b.of > 1) {
            if (a == "*" && !rest.contains('*')) {
                const auto [ci, cn] = c.try_emplace(rest, m.cols.size());
                if (cn) m.cols.push_back(rest);
                cols0.push_back(ci->second);
            } else if (rest == "*") {
                const auto [ri, rn] = r.try_emplace(a, m.rows.size());
                if (rn) m.rows.push_back(a);
                rows0.push_back(ri->second);
            }
            continue;
        }
        const auto [ri, rn] = r.try_emplace(a, m.rows.size());
        if (rn) m.rows.push_back(a);
        const auto [ci, cn] = c.try_emplace(rest, m.cols.size());
        if (cn) m.cols.push_back(rest);
        cells.push_back({ri->second, ci->second, b.hits});
    }
    m.hits.assign(m.rows.size(), std::vector<i64>(m.cols.size(), -1));
    for (const size_t ri : rows0) std::ranges::fill(m.hits[ri], 0);
    for (const size_t ci : cols0)
        for (std::vector<i64>& row : m.hits) row[ci] = 0;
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
        if (b.ignored || b.reached()) continue;
        if (shown < 4) missing += (missing.empty() ? "" : ", ") + b.name + " " + std::to_string(b.hits), ++shown;
        else more += b.of;
    }
    more += p.unnamed();
    if (missing.empty() && more) return s + " \xC2\xB7 " + std::to_string(more) + " never hit";
    if (!missing.empty()) s += " \xC2\xB7 " + missing + (more ? " and " + std::to_string(more) + " more" : std::string());
    return s;
}

}  // namespace blit

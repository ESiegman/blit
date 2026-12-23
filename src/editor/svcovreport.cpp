// The coverage reports of the vendors' own tools, and the UCIS standard's,
// read into svcov.hpp's form: Xcelium's from IMC, VCS's from urg, nvc's
// from its export, and UCIS XML (the interchange format of Accellera's
// Unified Coverage Interoperability Standard 1.0, which PyUCIS, PyVSC,
// FC4SC and others write).
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>

#include "svcov.hpp"
#include "xmltree.hpp"

namespace blit {

namespace {

// A text's next line, without its end ("" and false past the last).
bool next_line(std::string_view text, size_t* at, std::string_view* l) {
    if (*at >= text.size()) return false;
    size_t nl = text.find('\n', *at);
    if (nl == std::string_view::npos) nl = text.size();
    *l = text.substr(*at, nl - *at);
    *at = nl + 1;
    while (!l->empty() && (l->back() == '\r' || l->back() == ' ')) l->remove_suffix(1);
    return true;
}

std::string_view trim(std::string_view s) {
    while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
    while (!s.empty() && s.back() == ' ') s.remove_suffix(1);
    return s;
}

bool number(std::string_view s, u64* n) {
    if (s.empty() || s.size() > 19 || !std::ranges::all_of(s, [](char c) { return c >= '0' && c <= '9'; })) return false;
    *n = std::strtoull(std::string(s).c_str(), nullptr, 10);
    return true;
}
u64 number_or(std::string_view s, u64 other) {
    u64 n = 0;
    return number(s, &n) ? n : other;
}

}  // namespace

// IMC's: a table for each instance (or type) that has covergroups, its rows
// "cg", "|--cp", "| |--bin", each with "100.00% (HITS/AT_LEAST)" (a group's
// and a coverpoint's: bins reached and all), the line and "(file)". What is
// not counted has a word of the legend's ("IGN", "EXCL") in place of that.
bool cov_read_imc(std::string_view text, FuncCov* out) {
    struct Run {
        std::string name, from;
        FuncCov cov;
    };
    std::vector<Run> runs;
    std::string instance, file;
    std::vector<std::string> included;
    CovBinIndex bins;
    size_t gi = 0, pi = 0;
    bool table = false, groups = false, in_group = false, in_point = false, include = false, any = false;
    std::string_view l;
    for (size_t at = 0; next_line(text, &at, &l);) {
        if (l.starts_with("Coverage database path:")) {  // (each report's heading: the run it is of)
            const std::string path(trim(l.substr(23)));
            runs.push_back({cov_short(path), path, {}});
            table = in_group = in_point = false;
            continue;
        }
        if (l.find(" Detail Report, ") != std::string_view::npos) {
            groups = l.find("CoverGroup") != std::string_view::npos;
            table = false;
            continue;
        }
        if (!groups) continue;
        if (l.starts_with("Instance name: ") || l.starts_with("Type name: ")) {
            if (l[0] == 'I') instance = trim(l.substr(15));
            else if (table) instance = trim(l.substr(11));
            else if (instance.empty()) instance = trim(l.substr(11));
            table = include = false;
            included.clear();
            continue;
        }
        if (l.starts_with("File name: ")) {
            file = trim(l.substr(11));
            continue;
        }
        if (l.starts_with("Include Files:")) {
            include = true;
            continue;
        }
        if (include && l.starts_with("    ")) {
            included.emplace_back(trim(l));
            continue;
        }
        include = false;
        if (l.starts_with("Name ") && l.find("Grade") != std::string_view::npos) {
            table = true, in_group = in_point = false;
            continue;
        }
        if (!table || l.empty() || l.starts_with("---")) {
            if (l.empty() && in_group) table = false, instance.clear();
            continue;
        }
        size_t depth = 0;
        std::string_view r = l;
        while (r.starts_with("| ")) r.remove_prefix(2), ++depth;
        if (r.starts_with("|--")) r.remove_prefix(3), ++depth;
        if (depth > 2) continue;
        // Its name: up to the grade, a percentage or a word of the legend.
        static constexpr std::string_view kNotCounted[] = {"EXCL", "P-EXCL", "U-EXCL", "T-EXCL", "S-EXCL", "EXCL(S)", "EMPTY", "CONST", "IGN", "UNG", "DES", "UNR"};
        size_t end = std::string_view::npos, grade = 0;
        bool counted = true;
        for (size_t i = r.find(' '); i != std::string_view::npos && end == std::string_view::npos; i = r.find(' ', grade)) {
            grade = r.find_first_not_of(' ', i);
            if (grade == std::string_view::npos) break;
            const std::string_view word = r.substr(grade, r.find_first_of(" ,", grade) - grade);
            if (word == "n/a" || (word.ends_with('%') && std::isdigit(static_cast<unsigned char>(word[0])))) end = i;
            else if (std::ranges::contains(kNotCounted, word)) end = i, counted = false;
        }
        if (end == std::string_view::npos) continue;
        const std::string name(trim(r.substr(0, end)));
        // The line and the file, after the grade: "388 (matmul_coverage.sv)".
        u64 have = 0, of = 0, line = 0;
        std::string_view rest = r.substr(grade);
        if (const size_t o = rest.find('('), s = rest.find('/', o), c = rest.find(')', o); counted && c != std::string_view::npos && s < c) {
            number(rest.substr(o + 1, s - o - 1), &have);
            number(rest.substr(s + 1, c - s - 1), &of);
            rest.remove_prefix(c + 1);
        } else {
            rest.remove_prefix(std::min(rest.size(), rest.find(' ')));
        }
        rest = trim(rest);
        std::string where;
        const size_t digits = std::min(rest.size(), rest.find_first_not_of("0123456789"));
        if (number(rest.substr(0, digits), &line)) {
            rest = trim(rest.substr(digits));
            if (const size_t c = rest.find(')'); rest.starts_with('(') && c != std::string_view::npos) {
                const std::string base(rest.substr(1, c - 1));
                where = base;
                for (const std::string& f : included)
                    if (f.ends_with("/" + base)) where = f;
                rest = trim(rest.substr(c + 1));
            } else {
                where = file;
            }
        }
        if (runs.empty()) runs.push_back({});
        FuncCov& cov = runs.back().cov;
        if (depth == 0) {
            gi = static_cast<size_t>(&cov_group(&cov, instance.empty() ? name : instance + "." + name) - cov.groups.data());
            in_group = true, in_point = false;
        } else if (depth == 1 && in_group) {
            const bool cross = rest.starts_with(name + ": cross ") || rest.starts_with("cross ");
            CovPoint& p = cov_point(cov.groups[gi], name, cross);
            p.file = where, p.line = static_cast<u32>(line);
            pi = static_cast<size_t>(&p - cov.groups[gi].points.data());
            in_point = true;
        } else if (depth == 2 && in_point) {
            CovBin& b = bins.at(cov.groups[gi].points[pi], name);
            b.hits = have, b.at_least = std::max<u64>(1, of), b.ignored = !counted;
            any = true;
        }
    }
    std::erase_if(runs, [](const Run& r) { return r.cov.groups.empty(); });
    if (runs.size() == 1) *out = std::move(runs[0].cov);
    else
        for (const Run& r : runs) cov_merge(out, r.cov, {r.name, r.from});
    if (runs.size() == 1 && !runs[0].name.empty()) {
        FuncCov one;
        cov_merge(&one, *out, {runs[0].name, runs[0].from});
        *out = std::move(one);
    }
    return any;
}

// urg's grpinfo.txt: "Group : NAME", then "Summary for Variable NAME" and
// "Summary for Cross NAME" each with how many bins it has and its bins in
// tables. A table's columns are where its heading's words start: NAME (a
// cross's: a column for each variable), COUNT, AT LEAST, and NUMBER where a
// row stands for several bins not reached.
bool cov_read_urg(std::string_view text, FuncCov* out) {
    size_t gi = 0, pi = 0;
    bool in_group = false, in_point = false, ignored = false, summary = false, any = false;
    u64 expected = 0;
    std::vector<size_t> cols;  // (where the names' columns start, then COUNT's, AT LEAST's, NUMBER's: npos if not there)
    size_t names = 0;
    CovBinIndex bins;
    std::string_view l;
    auto field = [&](size_t k) -> std::string_view {
        if (k >= cols.size() || cols[k] == std::string_view::npos || cols[k] >= l.size()) return {};
        size_t e = std::string_view::npos;
        for (size_t n = k + 1; n < cols.size() && e == std::string_view::npos; ++n) e = cols[n];
        return trim(l.substr(cols[k], e == std::string_view::npos ? e : e - cols[k]));
    };
    for (size_t at = 0; next_line(text, &at, &l);) {
        if (l.starts_with("Group : ") || l.starts_with("Group Instance : ")) {
            std::string name(trim(l.substr(l.find(" : ") + 3)));
            // (Two programs' covergroups of one name are two groups to urg too. A
            // group's heading is there twice, before its points.)
            const std::string plain = name;
            for (int n = 2; std::ranges::any_of(out->groups, [&](const CovGroup& g) { return g.name == name && !g.points.empty(); }); ++n) name = plain + " (" + std::to_string(n) + ")";
            gi = static_cast<size_t>(&cov_group(out, name) - out->groups.data());
            in_group = true, in_point = summary = false;
            cols.clear();
            continue;
        }
        if (!in_group) continue;
        const bool cross = l.starts_with("Summary for Cross ");
        if (cross || l.starts_with("Summary for Variable ")) {
            const std::string name(trim(l.substr(cross ? 18 : 21)));
            CovGroup& g = out->groups[gi];
            pi = static_cast<size_t>(&cov_point(g, name, cross) - g.points.data());
            in_point = true, ignored = summary = false, expected = 0;
            cols.clear();
            continue;
        }
        if (!in_point) continue;
        if (l.starts_with("CATEGORY ")) {
            summary = true;
            cols.clear();
            continue;
        }
        if (l.empty()) {
            if (!cols.empty() && cols[0] == 0) cols.clear();
            if (summary && expected) out->groups[gi].points[pi].expected = static_cast<u32>(expected);
            summary = false;
            continue;
        }
        if (summary) {  // ("User Defined Bins 3 0 3 100.00", "TOTAL 10 0 10")
            const size_t d = l.find_first_of("0123456789");
            const size_t e = d == std::string_view::npos ? d : l.find(' ', d);
            u64 n = 0;
            if (d == std::string_view::npos || !number(l.substr(d, e == std::string_view::npos ? e : e - d), &n)) continue;
            if (l.starts_with("TOTAL")) out->groups[gi].points[pi].expected = static_cast<u32>(n), expected = 0, summary = false;
            else expected += n;
            continue;
        }
        if (l.starts_with("Excluded") || l.starts_with("Illegal") || l.starts_with("Ignore")) {
            ignored = true;
            continue;
        }
        if (l == "Bins" || l == "Covered bins" || l == "Uncovered bins" || l.find(" Bins for ") != std::string_view::npos) {
            ignored = false;
            continue;
        }
        if (const size_t count = l.find(" COUNT "); count != std::string_view::npos && l[0] != ' ') {
            cols.clear();
            for (size_t i = 0; i < count; ++i)
                if (l[i] != ' ' && (i == 0 || l[i - 1] == ' ')) cols.push_back(i);
            names = cols.size();
            cols.push_back(count + 1);
            const size_t least = l.find("AT LEAST"), many = l.find("NUMBER"), status = l.find("STATUS");
            cols.push_back(least != std::string_view::npos ? least : status);
            cols.push_back(many);
            continue;
        }
        if (cols.empty()) continue;
        std::string name(field(0));
        if (names > 1) {  // (a cross's: those not reached are "[add] [low]")
            name = "<";
            for (size_t k = 0; k < names; ++k) {
                std::string_view n = field(k);
                if (n.starts_with('[') && n.ends_with(']')) n = n.substr(1, n.size() - 2);
                name += (k ? "," : "") + std::string(n);
            }
            name += ">";
        }
        CovPoint& p = out->groups[gi].points[pi];
        u64 hits = 0;
        const u64 least = std::max<u64>(1, number_or(field(names + 1), 1));
        const u64 many = number_or(field(names + 2), 1);
        if (!number(field(names), &hits) || many > 1) {
            // A row for several: "[auto[1] - auto[4]]" names its first and
            // last, and, where they are numbered, those between. The rest are
            // counted (`expected`), not named.
            const size_t dash = name.find(" - ");
            if (names != 1 || !name.starts_with('[') || !name.ends_with(']') || dash == std::string::npos) continue;
            const std::string a = name.substr(1, dash - 1), b = name.substr(dash + 3, name.size() - dash - 4);
            auto index = [](const std::string& s, std::string* stem) -> i64 {
                const size_t o = s.rfind('['), c = s.rfind(']');
                u64 n = 0;
                if (o == std::string::npos || c == std::string::npos || c < o || !number(std::string_view(s).substr(o + 1, c - o - 1), &n)) return -1;
                *stem = s.substr(0, o);
                return static_cast<i64>(n);
            };
            std::string sa, sb;
            const i64 na = index(a, &sa), nb = index(b, &sb);
            if (na >= 0 && nb > na && sa == sb && static_cast<u64>(nb - na) + 1 == many && many <= 4096) {
                for (i64 i = na; i <= nb; ++i) bins.at(p, sa + "[" + std::to_string(i) + "]").ignored = ignored;
            } else {
                bins.at(p, a).ignored = ignored;
                bins.at(p, b).ignored = ignored;
            }
            continue;
        }
        if (name.starts_with("[") && name.ends_with("]") && names == 1) name = name.substr(1, name.size() - 2);  // ("[auto[3]]")
        bool all = name.empty();
        for (size_t k = 0; k < names; ++k) all = all || field(k) == "*";
        if (all) continue;
        CovBin& b = bins.at(p, name);
        b.hits = std::max(b.hits, hits), b.at_least = least, b.ignored = ignored;
        any = true;
    }
    return any;
}

// The interchange format: each instance's covergroups, their coverpoints'
// and crosses' bins with coverageCount and, in a merged one, the tests
// (historyNodes) that reached each.
bool cov_read_ucis(std::string_view text, FuncCov* out) {
    const std::unique_ptr<XmlNode> doc = xml_parse(text);
    const XmlNode* root = doc ? doc->kid("UCIS") : nullptr;
    if (!root) return false;
    std::map<std::string, std::string> files;
    std::map<std::string, u32> tests;
    for (const auto& k : root->kids) {
        if (k->name == "sourceFiles") files[k->attr("id")] = k->attr("fileName");
        if (k->name != "historyNodes") continue;
        // (Its nodes are the tests, and the merges that put them together.)
        std::string kind = k->attr("kind");
        std::ranges::transform(kind, kind.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (kind.find("merge") != std::string::npos) continue;
        std::string name = k->attr("logicalName");
        if (name.empty()) name = cov_short(k->attr("physicalName"));
        if (const std::string seed = k->attr("seed"); !seed.empty() && seed != "0" && name.find(seed) == std::string::npos) name += " seed " + seed;
        tests.emplace(k->attr("historyNodeId"), static_cast<u32>(out->runs.size()));
        out->runs.push_back({name, k->attr("physicalName")});
    }
    CovBinIndex bins;
    bool any = false, said = false;
    auto place = [&](const XmlNode* id, CovPoint* p) {
        if (!id || p->line) return;
        const auto f = files.find(id->attr("file"));
        const std::string file = f == files.end() ? id->attr("file") : f->second;
        if (file.empty() || file.find("__null__") != std::string::npos || file.starts_with("<")) return;
        p->file = file, p->line = static_cast<u32>(number_or(id->attr("line"), 0));
    };
    // A bin's hits: in its <range>s, <sequence> or directly.
    std::function<void(const XmlNode&, CovBin*)> contents = [&](const XmlNode& n, CovBin* b) {
        for (const auto& k : n.kids) {
            if (k->name != "contents") {
                if (k->name == "range" || k->name == "sequence") contents(*k, b);
                continue;
            }
            b->hits = std::max(b->hits, number_or(k->attr("coverageCount"), 0));
            for (const auto& t : k->kids) {
                const auto it = t->name == "historyNodeId" ? tests.find(std::string(trim(t->text))) : tests.end();
                if (it == tests.end()) continue;
                said = true;
                if (!std::ranges::contains(b->by, it->second, &std::pair<u32, u64>::first)) b->by.push_back({it->second, 0});
            }
        }
    };
    for (const auto& inst : root->kids) {
        if (inst->name != "instanceCoverages") continue;
        for (const auto& cg : inst->kids) {
            if (cg->name != "covergroupCoverage") continue;
            for (const auto& ci : cg->kids) {
                if (ci->name != "cgInstance") continue;
                const XmlNode* id = ci->kid("cgId");
                const std::string type = id ? id->attr("cgName") : std::string();
                std::string name = ci->attr("name").empty() ? type : ci->attr("name");
                if (name.empty()) name = "covergroup";
                // (The same name in another instance of the design is another.)
                if (std::ranges::contains(out->groups, name, &CovGroup::name)) name = inst->attr("name") + "." + name;
                CovGroup& g = cov_group(out, name);
                if (!type.empty() && type != cov_short(name)) g.type = cov_short(type);
                const XmlNode* go = ci->kid("options");
                for (const auto& cp : ci->kids) {
                    const bool cross = cp->name == "cross";
                    if (!cross && cp->name != "coverpoint") continue;
                    CovPoint& p = cov_point(g, cp->attr("name"), cross);
                    const XmlNode* o = cp->kid("options");
                    const u64 least = std::max<u64>(1, number_or(o ? o->attr("at_least") : std::string(), number_or(go ? go->attr("at_least") : std::string(), 1)));
                    place(id ? id->kid("cgSourceId") : nullptr, &p);
                    u32 nth = 0;
                    for (const auto& b : cp->kids) {
                        if (b->name != "coverpointBin" && b->name != "crossBin") continue;
                        std::string bn = b->attr("name");
                        if (bn.empty()) {  // (a cross's may be named by its indexes alone)
                            for (const auto& ix : b->kids)
                                if (ix->name == "index") bn += (bn.empty() ? "<" : ",") + std::string(trim(ix->text));
                            bn = bn.empty() ? "bin " + std::to_string(nth) : bn + ">";
                        }
                        ++nth;
                        CovBin& at = bins.at(p, bn);
                        contents(*b, &at);
                        at.at_least = std::max<u64>(1, number_or(b->attr("coverageCountGoal"), least));
                        const std::string kind = b->attr("type");
                        at.ignored = kind.starts_with("ignore") || kind.starts_with("illegal") || b->attr("excluded") == "true";
                        any = true;
                    }
                }
            }
        }
    }
    // One test's: all of it is that test's. Several, and no bin says whose it is: not known.
    if (!said) out->runs.clear();
    return any;
}

// nvc's: scopes, each a place in the design, with <functional> bins in
// them (a PSL cover directive's, or a package's such as OSVVM's).
bool cov_read_nvc(std::string_view text, FuncCov* out) {
    const std::unique_ptr<XmlNode> doc = xml_parse(text);
    if (!doc) return false;
    CovBinIndex bins;
    bool any = false;
    std::function<void(const XmlNode&, const std::string&, std::string, const std::string&)> walk = [&](const XmlNode& n, const std::string& path, std::string file, const std::string& outer) {
        if (!n.attr("file").empty()) file = n.attr("file");
        for (const auto& k : n.kids) {
            if (k->name == "scope") {
                walk(*k, path.empty() ? k->attr("name") : path + "." + k->attr("name"), file, path);
                continue;
            }
            if (k->name != "functional") continue;
            const std::string hier = k->attr("hier");
            CovPoint& p = cov_point(cov_group(out, outer.empty() ? "cover" : outer), n.attr("name"), false);
            if (!p.line) p.file = file, p.line = static_cast<u32>(number_or(n.attr("line"), 0));
            // ("LIB.TB.LABEL" its own, "LIB.TB.LABEL.BIN" one of several)
            CovBin& b = bins.at(p, hier.size() > path.size() + 1 && hier.starts_with(path + ".") ? hier.substr(path.size() + 1) : "hit");
            b.hits = std::max(b.hits, number_or(k->attr("data"), 0));
            any = true;
        }
    };
    walk(*doc, {}, {}, {});
    return any;
}

}  // namespace blit

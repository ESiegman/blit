#include "matlabreport.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <utility>

#include "amount.hpp"
#include "json.hpp"
#include "mdtext.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// Code in a table's cell: as it is, but for what would end it.
std::string code(std::string_view s) {
    std::string t = md_cell(str_trim(s, " \t\r\n"));
    std::ranges::replace(t, '`', '\'');
    return t.empty() ? std::string() : "`" + t + "`";
}

std::string base(const std::string& path) { return std::string(path_base(path)); }

std::string many(size_t n, const char* one) { return std::to_string(n) + " " + one + (n == 1 ? "" : "s"); }

std::vector<std::string> strings_of(json::Value v) {
    std::vector<std::string> out;
    if (v.is_string()) out.emplace_back(v.str());
    else
        for (const json::Value s : v) out.emplace_back(s.str());
    return out;
}

std::string text_of(json::Value v) { return std::string(v.str()); }

// An output's lines as words, blank ones left out.
std::vector<std::vector<std::string_view>> words_of(std::string_view text, std::vector<std::string_view>* lines) {
    std::vector<std::vector<std::string_view>> out;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::string_view l = str_trim(text.substr(at, nl - at), " \t\r");
        at = nl + 1;
        std::vector<std::string_view> w;
        for (size_t i = 0; i < l.size();) {
            const size_t e = std::min(l.find_first_of(" \t", i), l.size());
            if (e > i) w.push_back(l.substr(i, e - i));
            i = e + 1;
        }
        if (w.empty()) continue;
        out.push_back(std::move(w));
        lines->push_back(l);
    }
    return out;
}

// A number, and how many digits it shows after its point (-1: not a number).
int digits_of(std::string_view w, double* v) {
    const std::string s(w);
    char* end = nullptr;
    *v = std::strtod(s.c_str(), &end);
    if (end == s.c_str() || *end) return -1;
    const size_t dot = s.find('.'), e = std::min(s.find_first_of("eE"), s.size());
    return dot == std::string::npos || dot > e ? 0 : static_cast<int>(e - dot - 1);
}

bool same_word(std::string_view a, std::string_view b) {
    if (a == b) return true;
    double x = 0, y = 0;
    const int m = digits_of(a, &x), n = digits_of(b, &y);
    if (m < 0 || n < 0) return false;
    if (std::fabs(x - y) <= 0) return true;
    const double unit = std::pow(10.0, -std::min(m, n));
    return m != n && std::fabs(x - y) <= unit * 0.51;  // (1.4142 and 1.41421: the same number, more of it shown)
}

std::string listed(const std::vector<std::string>& v) {
    std::string s;
    for (size_t i = 0; i < v.size(); ++i) s += (i == 0 ? "" : i + 1 == v.size() ? " and " : ", ") + v[i];
    return s;
}

}  // namespace

// ---------------------------------------------------------------- run in both

std::vector<std::pair<std::string, std::string>> output_differences(std::string_view a, std::string_view b) {
    std::vector<std::string_view> la, lb;
    std::vector<std::vector<std::string_view>> wa = words_of(a.substr(0, 1u << 20), &la), wb = words_of(b.substr(0, 1u << 20), &lb);
    constexpr size_t kMost = 1500;
    if (wa.size() > kMost) wa.resize(kMost);
    if (wb.size() > kMost) wb.resize(kMost);
    auto same = [&](size_t i, size_t j) { return std::ranges::equal(wa[i], wb[j], same_word); };
    // (The longest run of lines both have, as a diff finds it.)
    const size_t n = wa.size(), m = wb.size();
    std::vector<u32> best((n + 1) * (m + 1), 0);
    auto at = [&](size_t i, size_t j) -> u32& { return best[i * (m + 1) + j]; };
    for (size_t i = n; i-- > 0;)
        for (size_t j = m; j-- > 0;) at(i, j) = same(i, j) ? at(i + 1, j + 1) + 1 : std::max(at(i + 1, j), at(i, j + 1));
    std::vector<std::pair<std::string, std::string>> out;
    std::vector<std::string_view> left, right;
    auto flush = [&] {
        for (size_t k = 0; k < std::max(left.size(), right.size()); ++k)
            out.emplace_back(k < left.size() ? std::string(left[k]) : std::string(), k < right.size() ? std::string(right[k]) : std::string());
        left.clear();
        right.clear();
    };
    for (size_t i = 0, j = 0; i < n || j < m;) {
        if (i < n && j < m && same(i, j)) flush(), ++i, ++j;
        else if (j >= m || (i < n && at(i + 1, j) >= at(i, j + 1))) left.push_back(la[i++]);
        else right.push_back(lb[j++]);
    }
    flush();
    return out;
}

// What a program printed itself: without blit's word on a package it loaded
// in Octave, and without the error that ended it.
static std::string printed_by_it(const MatlabRan& r) {
    std::string out;
    for (size_t at = 0; at < r.out.size();) {
        const size_t nl = std::min(r.out.find('\n', at), r.out.size() - 1);
        const std::string_view l = std::string_view(r.out).substr(at, nl + 1 - at);
        at = nl + 1;
        if (r.status != 0 && (l.starts_with("error: ") || l.starts_with("Error "))) break;
        if (!l.starts_with("(Octave's ") || l.find(" package loaded, for ") == std::string_view::npos) out += l;
    }
    return out;
}

std::string matlab_both_page(const std::string& file, const MatlabRan& matlab, const MatlabRan& octave, const std::vector<OctaveLack>& lacks, bool by_table) {
    std::string md = "# " + base(file) + " in MATLAB and Octave\n\n| | Ended | Took |\n| --- | --- | --- |\n";
    auto ended = [](const MatlabRan& r) {
        return !r.ran             ? "not run: " + r.why
               : r.status == 0    ? std::string("ran to its end")
               : r.status == -3   ? std::string("stopped: it went on too long")
                                  : "an error (status " + std::to_string(r.status) + ")";
    };
    for (const MatlabRan* r : {&matlab, &octave}) md += "| " + md_cell(r->name) + " | " + md_cell(ended(*r)) + " | " + (r->ran ? time_text(r->seconds * 1e9) : std::string()) + " |\n";
    md += "\n## What Octave lacks\n\n";
    if (by_table) md += "Octave could not be asked, so this is from blit's own list (Octave 11).\n\n";
    md += octave_lacks_page(lacks) + "\n";
    if (matlab.ran && octave.ran) {
        md += "## What they printed\n\n";
        const std::vector<std::pair<std::string, std::string>> diff = output_differences(printed_by_it(matlab), printed_by_it(octave));
        if (matlab.status != 0 || octave.status != 0) md += "Up to the error " + std::string(matlab.status == 0 ? "in Octave" : octave.status == 0 ? "in MATLAB" : "in each") + ". ";
        if (diff.empty()) {
            md += "The same, but for white space.\n\n";
        } else {
            md += many(diff.size(), "line") + (diff.size() == 1 ? " differs" : " differ") + ".\n\n| MATLAB | Octave |\n| --- | --- |\n";
            for (size_t i = 0; i < diff.size() && i < 60; ++i) md += "| " + code(diff[i].first) + " | " + code(diff[i].second) + " |\n";
            if (diff.size() > 60) md += "\n" + std::to_string(diff.size() - 60) + " more.\n";
            md += "\n";
        }
    }
    for (const MatlabRan* r : {&matlab, &octave}) {
        if (!r->ran) continue;
        std::string out = r->out.substr(0, 20000);
        while (!out.empty() && (out.back() == '\n' || out.back() == ' ')) out.pop_back();
        md += "## " + r->name + " printed\n\n" + (out.empty() ? std::string("Nothing.\n\n") : "~~~~text\n" + out + (r->out.size() > 20000 ? "\n(more)" : "") + "\n~~~~\n\n");
    }
    return md;
}

// ---------------------------------------------------------------- what a project needs

std::vector<MatlabProduct> matlab_products(std::string_view json, const std::vector<MatlabUse>& uses, std::string* why) {
    std::map<std::string, MatlabProduct> all;
    all["MATLAB"].name = "MATLAB";
    json::Doc doc;
    std::map<std::string, std::string> versions;
    std::map<std::string, int> licensed;
    std::vector<std::string> in_use;
    const bool asked = !json.empty() && doc.parse(std::string(json));
    if (asked) {
        for (const json::Value p : doc.root()["products"]) {
            MatlabProduct& m = all[text_of(p["name"])];
            m.name = text_of(p["name"]);
            m.certain = p["certain"].boolean(true);
        }
        for (const json::Value p : doc.root()["installed"]) versions[text_of(p["name"])] = text_of(p["version"]);
        for (const json::Value p : doc.root()["licensed"]) licensed[text_of(p["name"])] = static_cast<int>(p["there"].integer());
        in_use = strings_of(doc.root()["inuse"]);
        if (why) *why = text_of(doc.root()["error"]);
    }
    for (const MatlabUse& u : uses) {
        MatlabKnown known;
        if (!matlab_known(u.name, &known) || known.product == "MATLAB") continue;
        const auto [it, fresh] = all.try_emplace(std::string(known.product));
        if (fresh) {
            it->second.name = known.product;
            it->second.certain = false;
        }
        it->second.uses.push_back(u);
    }
    std::vector<MatlabProduct> out;
    for (auto& [name, p] : all) {
        if (const auto v = versions.find(name); v != versions.end()) p.version = v->second;
        if (const auto l = licensed.find(name); l != licensed.end()) p.licensed = l->second;
        const std::string_view feature = matlab_license_feature(name);
        p.in_use = !feature.empty() && std::ranges::any_of(in_use, [&](const std::string& f) { return std::ranges::equal(f, feature, [](char a, char b) { return (a | 0x20) == (b | 0x20); }); });
        out.push_back(std::move(p));
    }
    auto rank = [&](const MatlabProduct& p) { return p.name == "MATLAB" ? 0 : asked && (p.version.empty() || p.licensed == 0) ? 1 : 2; };
    std::ranges::stable_sort(out, {}, rank);
    return out;
}

std::string matlab_license_names() {
    std::string out;
    for (const std::string& p : matlab_product_names()) out += (out.empty() ? "" : "|") + p + "=" + std::string(matlab_license_feature(p));
    return out;
}

std::vector<OctavePackage> octave_packages(std::string_view said) {
    // Package Name  | Version | Installation directory
    // --------------+---------+-----------------------
    //      control *|   4.1.3 | /usr/share/octave/packages/control-4.1.3
    std::vector<OctavePackage> out;
    bool rows = false;
    for (size_t at = 0; at < said.size();) {
        const size_t nl = std::min(said.find('\n', at), said.size());
        const std::string_view l = said.substr(at, nl - at);
        at = nl + 1;
        if (l.starts_with("---")) {
            rows = true;
            continue;
        }
        const size_t a = l.find('|'), b = a == std::string_view::npos ? a : l.find('|', a + 1);
        if (!rows || b == std::string_view::npos) continue;
        const std::string_view name = str_trim(l.substr(0, a), " \t*");
        if (!name.empty()) out.push_back({std::string(name), std::string(str_trim(l.substr(a + 1, b - a - 1), " \t"))});
    }
    return out;
}

std::string matlab_needs_page(const std::string& project, size_t files, const std::vector<MatlabProduct>& products, const std::string& matlab,
                              const std::string& octave, const std::vector<OctavePackage>& packages, const std::vector<OctaveLack>& lacks) {
    std::string md = "# What " + base(project) + " needs\n\n" + many(files, "MATLAB file") + " read. ";
    md += matlab.empty() ? "MATLAB was not asked: the products are those blit knows the functions of.\n\n" : matlab + " was asked too.\n\n";
    md += "| Product | Installed | Licence | Used for |\n| --- | --- | --- | --- |\n";
    std::vector<std::string> absent, unlicensed;
    for (const MatlabProduct& p : products) {
        std::string used;
        for (size_t i = 0; i < p.uses.size() && i < 4; ++i) {
            const MatlabUse& u = p.uses[i];
            used += (i ? ", " : "") + ("`" + u.name + "`") + " (" + u.file + (u.lines.empty() ? std::string() : ":" + std::to_string(u.lines.front())) + ")";
        }
        if (p.uses.size() > 4) used += " and " + std::to_string(p.uses.size() - 4) + " more";
        if (used.empty() && p.name != "MATLAB") used = p.certain ? "said by MATLAB" : "perhaps (MATLAB is not certain)";
        const bool here = !p.version.empty();
        if (!matlab.empty() && !here) absent.push_back(p.name);
        if (here && p.licensed == 0) unlicensed.push_back(p.name);
        md += "| " + md_cell(p.name) + " | " + (matlab.empty() ? std::string("not known") : here ? p.version : std::string("**no**")) + " | " +
              (matlab.empty() || p.licensed < 0 ? std::string("not known") : p.licensed == 0 ? std::string("**none**") : p.in_use ? std::string("in use") : std::string("there")) + " | " + md_cell(used) + " |\n";
    }
    md += "\n";
    if (!absent.empty()) md += "**Missing here:** " + listed(absent) + ". `\\ m I` installs a toolbox.\n\n";
    if (!unlicensed.empty()) md += "**No licence for:** " + listed(unlicensed) + ". The project's calls into it stop with \"License checkout failed\".\n\n";
    if (!matlab.empty() && absent.empty() && unlicensed.empty()) md += "Everything it needs is here.\n\n";
    md += "## In Octave\n\n";
    if (octave.empty()) md += "Octave could not be asked, so this is from blit's own list (Octave 11).\n\n";
    if (!packages.empty()) {
        std::vector<std::string> names;
        for (const OctavePackage& p : packages) names.push_back(p.name + " " + p.version);
        md += octave + "'s packages here: " + listed(names) + ".\n\n";
    }
    return md + octave_lacks_page(lacks);
}

// ---------------------------------------------------------------- a start's time

bool matlab_start_read(std::string_view text, MatlabStart* out) {
    json::Doc doc;
    if (!doc.parse(std::string(text))) return false;
    const json::Value r = doc.root();
    if (!r["engine"].is_string()) return false;
    out->engine = text_of(r["engine"]);
    out->version = text_of(r["version"]);
    out->total = r["total"].number();
    for (const json::Value f : r["files"]) {
        MatlabStart::File one;
        one.path = text_of(f["path"]);
        one.error = text_of(f["error"]);
        one.seconds = f["seconds"].number();
        for (const json::Value l : f["lines"]) one.lines.push_back({static_cast<u32>(std::max<i64>(0, l["line"].integer())), l["seconds"].number(), text_of(l["code"])});
        std::ranges::stable_sort(one.lines, std::greater<>(), &MatlabStart::File::Line::seconds);
        out->files.push_back(std::move(one));
    }
    out->folders = static_cast<size_t>(std::max<i64>(0, r["folders"].integer()));
    for (const json::Value s : r["slow"]) out->slow.emplace_back(text_of(s["path"]), s["seconds"].number());
    std::ranges::stable_sort(out->slow, std::greater<>(), &std::pair<std::string, double>::second);
    out->missing = strings_of(r["missing"]);
    out->prefs = text_of(r["prefs"]);
    out->prefs_seconds = r["prefs_seconds"].number();
    for (const std::string& l : strings_of(r["license"]))
        for (size_t at = 0; at <= l.size();) {  // (several, one after another: 27000@one:27000@two)
            const size_t e = std::min(l.find_first_of(":;", at), l.size());
            if (e > at) out->license.push_back(l.substr(at, e - at));
            at = e + 1;
        }
    out->in_use = strings_of(r["inuse"]);
    out->products = static_cast<size_t>(std::max<i64>(0, r["products"].integer()));
    return true;
}

std::string matlab_timing_log(std::string_view said) {
    constexpr std::string_view kSays = "Opening timing log ", kName = "/timing_log.";
    const size_t at = said.find(kSays);
    if (at == std::string_view::npos) return {};
    std::string_view path = str_trim(said.substr(at + kSays.size(), said.find('\n', at) - at - kSays.size()), " \t\r");
    if (path.ends_with(" ..")) path.remove_suffix(3);
    // (It is read and taken away: that file alone, named by a process's number.)
    const size_t name = path.rfind('/');
    if (!path.starts_with('/') || !path.substr(name).starts_with(kName) || path.size() == name + kName.size() || path.find_first_not_of("0123456789", name + kName.size()) != std::string_view::npos) return {};
    return std::string(path);
}

std::vector<MatlabStart::Step> matlab_timing(std::string_view said) {
    // MATLAB Startup Performance Metrics (In Seconds)
    //     total     item     gap     description
    //     60.78     0.00    60.60    Toolbox cache load Start
    std::vector<MatlabStart::Step> out;
    std::string before;
    for (size_t at = 0; at < said.size();) {
        const size_t nl = std::min(said.find('\n', at), said.size());
        const std::string l(str_trim(said.substr(at, nl - at), " \t\r"));
        at = nl + 1;
        double v[3] = {};
        const char* p = l.c_str();
        int n = 0;
        while (n < 3) {
            char* end = nullptr;
            v[n] = std::strtod(p, &end);
            if (end == p || (*end != ' ' && *end != '\t')) break;
            p = end;
            ++n;
        }
        if (n < 3) continue;
        const std::string name(str_trim(p, " \t"));
        if (name.empty()) continue;
        if (v[1] >= 0.01) out.push_back({name, v[1]});
        // (The gap: the time since the step before ended, which is no step's own.)
        if (v[2] >= 0.01) out.push_back({before.empty() ? "before " + name : "from " + before + " to " + name, v[2]});
        before = name;
    }
    std::ranges::stable_sort(out, std::greater<>(), &MatlabStart::Step::seconds);
    return out;
}

std::vector<std::string> matlab_start_advice(const MatlabStart& s) {
    std::vector<std::pair<double, std::string>> all;
    auto add = [&](double worth, std::string text) { all.emplace_back(worth, std::move(text)); };
    for (const MatlabStart::File& f : s.files) {
        if (!f.error.empty()) add(1000, "`" + f.path + "` stops with an error: " + md_cell(f.error) + ". What comes after it in the file does not run.");
        if (f.seconds < 0.3) continue;
        std::string text = "`" + f.path + "` takes " + time_text(f.seconds * 1e9);
        const std::string slowest = f.lines.empty() ? std::string() : f.lines.front().code;
        if (!f.lines.empty() && f.lines.front().seconds > 0.1)
            text += ", " + time_text(f.lines.front().seconds * 1e9) + " of it line " + std::to_string(f.lines.front().line) + ", " + code(slowest);
        text += slowest.find("genpath") != std::string::npos ? ". genpath walks the whole tree each time: save the path once (`\\ m P`, or savepath) and take it out."
                : slowest.find("pkg load") != std::string::npos ? ". Load a package in the scripts that use it (blit does that for a script it runs), not at every start."
                                                                : ". Move what not every session needs into a function you call.";
        add(f.seconds, std::move(text));
    }
    double slow = 0;
    for (const auto& [path, sec] : s.slow) slow += sec;
    if (!s.slow.empty())
        add(slow, many(s.slow.size(), "folder") + " on the path " + (s.slow.size() == 1 ? "takes " : "take ") + time_text(slow * 1e9) + " to list, `" + s.slow.front().first +
                      "` the longest: a folder on a network drive is read at every start. Keep a copy on this disk, or add it only when it is needed.");
    if (!s.missing.empty())
        add(0.2, many(s.missing.size(), "folder") + " on the path " + (s.missing.size() == 1 ? "is" : "are") + " not there (`" + s.missing.front() + "`" + (s.missing.size() > 1 ? " and others" : "") +
                     "), and " + (s.missing.size() == 1 ? "is" : "each is") + " looked for at every start. Use rmpath, then savepath.");
    if (s.prefs_seconds > 0.2) add(s.prefs_seconds, "The settings' folder `" + s.prefs + "` is slow to read (" + time_text(s.prefs_seconds * 1e9) + "): set MATLAB_PREFDIR to one on this disk.");
    bool licence = false;
    for (const MatlabStart::Step& step : s.steps) {
        std::string low = step.name;
        for (char& c : low) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
        if (step.seconds < 1) continue;
        if (low.find("cache") != std::string::npos) {
            add(step.seconds, "Reading the toolboxes' folders took " + time_text(step.seconds * 1e9) + " (" + step.name + "): their cache is missing or old. Run `rehash toolboxcache` once, as the user who installed MATLAB.");
        } else if (low.find("licen") != std::string::npos && !std::exchange(licence, true)) {
            add(step.seconds, "The licence took " + time_text(step.seconds * 1e9) + " (" + step.name + ")" +
                                  (s.license.size() > 1 ? ": " + std::to_string(s.license.size()) + " servers are asked in turn, and one that does not answer is waited for. Put the one that answers first in MLM_LICENSE_FILE."
                                                        : std::string(": a server that is far or slow. A licence file on this machine, or a borrowed licence, is read at once.")));
        }
    }
    if (s.license.size() > 1 && !licence)
        add(0.1, std::to_string(s.license.size()) + " licence servers are named (" + s.license.front() + " first): each that does not answer is waited for before the next.");
    std::ranges::stable_sort(all, std::greater<>(), &std::pair<double, std::string>::first);
    std::vector<std::string> out;
    for (auto& [worth, text] : all) out.push_back(std::move(text));
    return out;
}

std::string matlab_start_page(const MatlabStart& s) {
    std::string md = "# What " + s.engine + "'s start takes\n\n" + s.engine + (s.version.empty() ? "" : " " + s.version) + " was at its first statement after **" + time_text(s.total * 1e9) + "**.\n\n";
    double yours = 0;
    std::vector<std::string> names;
    for (const MatlabStart::File& f : s.files) yours += f.seconds, names.push_back(f.path);
    if (s.bare > 0) yours = std::max(0.0, s.total - s.bare);  // (measured by a start without them)
    md += "| Part | Took |\n| --- | --- |\n| " + s.engine + "'s own | " + time_text(std::max(0.0, s.total - yours) * 1e9) + " |\n";
    md += "| Your startup files" + (names.empty() ? std::string(" (none)") : " (" + md_cell(listed(names)) + ")") + " | " + time_text(yours * 1e9) + " |\n";
    md += "\n## What would shorten it\n\n";
    const std::vector<std::string> advice = matlab_start_advice(s);
    for (const std::string& a : advice) md += "- " + a + "\n";
    if (advice.empty())
        md += "Nothing of yours: the time is " + s.engine + "'s own." +
              (s.engine == "MATLAB" ? " blit keeps a MATLAB running while a MATLAB file is open, so that a run starts at once." : "") + "\n";
    md += "\n";
    for (const MatlabStart::File& f : s.files) {
        if (f.lines.empty()) continue;
        md += "## " + f.path + "\n\n| Line | Took | |\n| --- | --- | --- |\n";
        for (size_t i = 0; i < f.lines.size() && i < 15; ++i)
            md += "| " + std::to_string(f.lines[i].line) + " | " + time_text(f.lines[i].seconds * 1e9) + " | " + code(f.lines[i].code) + " |\n";
        md += "\n";
    }
    if (!s.steps.empty()) {
        md += "## MATLAB's own steps\n\n| Step | Took |\n| --- | --- |\n";
        for (size_t i = 0; i < s.steps.size() && i < 12; ++i) md += "| " + md_cell(s.steps[i].name) + " | " + time_text(s.steps[i].seconds * 1e9) + " |\n";
        md += "\n";
    }
    md += "## The path\n\n" + many(s.folders, "folder") + " of yours on it" + (s.missing.empty() ? "" : ", " + std::to_string(s.missing.size()) + " not there") + ".\n\n";
    if (!s.slow.empty()) {
        md += "| Folder | To list it |\n| --- | --- |\n";
        for (size_t i = 0; i < s.slow.size() && i < 15; ++i) md += "| " + md_cell(s.slow[i].first) + " | " + time_text(s.slow[i].second * 1e9) + " |\n";
        md += "\n";
    }
    for (size_t i = 0; i < s.missing.size() && i < 15; ++i) md += "- not there: " + s.missing[i] + "\n";
    if (!s.missing.empty()) md += "\n";
    if (s.engine == "MATLAB") {
        md += "## Licence\n\n";
        md += s.license.empty() ? std::string("A licence file on this machine: no server is named in MLM_LICENSE_FILE or LM_LICENSE_FILE.\n\n") : "Asked of " + listed(s.license) + ", in that order.\n\n";
        if (!s.in_use.empty()) {
            md += "Taken by the start: " + listed(s.in_use) + ".";
            if (s.in_use.size() > 1) md += " Each beyond MATLAB's is one more to wait for: a startup file or a saved path calls into that toolbox.";
            md += "\n\n";
        }
        if (s.products) md += many(s.products, "product") + " installed: the more there are, the longer the start reads their folders.\n";
    }
    return md;
}

namespace {

constexpr const char* kStart = R"M(function blit_start(what)
%BLIT_START What a start of MATLAB or Octave takes (written by blit).
% blit_start('startup'), from blit's startup.m: the user's own run, timed
% line by line. blit_start('report'), the start's one statement: what it
% found, as JSON, into BLIT_START_OUT, its time counted from BLIT_START_AT.
octave = exist('OCTAVE_VERSION', 'builtin') ~= 0;
if octave
    out.total = time() - str2double(getenv('BLIT_START_AT'));
else
    out.total = posixtime(datetime('now', 'TimeZone', 'UTC')) - str2double(getenv('BLIT_START_AT'));
end
files = getappdata(0, 'blit_start_files');
if isempty(files)
    files = {};
end
mine = fileparts(mfilename('fullpath'));
if strcmp(what, 'startup')
    % (MATLAB runs the first it finds: its first folder's, else the path's.)
    file = fullfile(getenv('BLIT_START_DIR'), 'startup.m');
    if isempty(getenv('BLIT_START_DIR')) || exist(file, 'file') ~= 2
        file = '';
        all = which('-all', 'startup');
        for k = 1:numel(all)
            if isempty(file) && ~strncmp(all{k}, mine, numel(mine)) && exist(all{k}, 'file') == 2
                file = all{k};
            end
        end
    end
    if isempty(file)
        return
    end
    r = struct('path', file, 'seconds', 0, 'error', '', 'lines', {{}});
    old = cd(fileparts(file));
    profile on
    from = tic;
    try
        evalin('base', ['run(''' strrep(file, '''', '''''') ''')']);
    catch err
        r.error = err.message;
    end
    r.seconds = toc(from);
    profile off
    cd(old);
    try
        info = profile('info');
        text = strsplit(fileread(file), char(10), 'CollapseDelimiters', false);
        for k = 1:numel(info.FunctionTable)
            f = info.FunctionTable(k);
            if strcmp(f.FileName, file)
                for j = 1:size(f.ExecutedLines, 1)
                    n = f.ExecutedLines(j, 1);
                    r.lines{end + 1} = struct('line', n, 'seconds', f.ExecutedLines(j, 3), 'code', strtrim(text{min(n, end)}));
                end
            end
        end
    catch
    end
    setappdata(0, 'blit_start_files', {r});
    return
end
if octave
    out.engine = 'Octave';
    out.version = version();
    own = OCTAVE_HOME();
    % (Its files have run by now: blit times a start with them and one without.)
    if isempty(getenv('BLIT_START_BARE'))
        for f = {fullfile(getenv('HOME'), '.octaverc'), fullfile(getenv('HOME'), '.config', 'octave', 'octaverc'), fullfile(pwd(), '.octaverc')}
            if exist(f{1}, 'file') == 2
                files{end + 1} = struct('path', f{1}, 'seconds', 0, 'error', '', 'lines', {{}});
            end
        end
    end
else
    out.engine = 'MATLAB';
    out.version = ['R' version('-release')];
    own = matlabroot;
end
out.files = files;
folders = strsplit(path, pathsep);
out.folders = 0;
out.slow = {};
out.missing = {};
for k = 1:numel(folders)
    f = folders{k};
    if isempty(f) || strcmp(f, '.') || strncmp(f, own, numel(own)) || strncmp(f, mine, numel(mine))
        continue
    end
    if octave && ~isempty(strfind(f, [filesep 'octave' filesep]))  % (its packages, its site's folders)
        continue
    end
    out.folders = out.folders + 1;
    from = tic;
    there = exist(f, 'dir') == 7;
    if there
        inside = dir(f);
    end
    took = toc(from);
    if ~there
        out.missing{end + 1} = f;
    elseif took > 0.05
        out.slow{end + 1} = struct('path', f, 'seconds', took);
    end
end
out.prefs = '';
out.prefs_seconds = 0;
out.license = {};
out.inuse = {};
out.products = 0;
if ~octave
    out.prefs = prefdir;
    from = tic;
    inside = dir(out.prefs); %#ok<NASGU>
    out.prefs_seconds = toc(from);
    for v = {'MLM_LICENSE_FILE', 'LM_LICENSE_FILE'}
        said = getenv(v{1});
        if ~isempty(strfind(said, '@'))
            out.license{end + 1} = said;
        end
    end
    try
        used = license('inuse');
        out.inuse = {used.feature};
    catch
    end
    try
        out.products = numel(ver);
    catch
    end
end
fid = fopen(getenv('BLIT_START_OUT'), 'w');
fprintf(fid, '%s', jsonencode(out));
fclose(fid);
end
)M";

constexpr const char* kStartStartup = R"M(% The user's own startup.m, run and timed (written by blit, to see what slows MATLAB's startup).
blit_start('startup');
)M";

}  // namespace

std::string_view matlab_start_helper() { return kStart; }
std::string_view matlab_start_startup() { return kStartStartup; }

}  // namespace blit

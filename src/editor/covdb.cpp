#include "covdb.hpp"

#include <algorithm>
#include <map>
#include <set>

#include "shell.hpp"
#include "strutil.hpp"
#include "svmatrix.hpp"

namespace blit {

namespace {

std::string q(std::string_view s) { return sh_quote(s); }

// Questa: https://verificationacademy.com's UCDB, `vcover report` and `vcover testnames`.
std::string questa_report(const std::string& db) {
    return "vcover report -details -cvg -output bins.txt " + q(db) + "\n" +       //
           "vcover report -xml -details -code s -output lines.xml " + q(db) + "\n" +  //
           "vcover testnames " + q(db) + " > tests.txt\n";
}
// (Only a merge made with -testassociated knows its tests' bins.)
std::string questa_test(const std::string& db, const std::string& test, const std::string& out) {
    return "vcover report -details -cvg -testextract " + q(test) + " -output " + q(out) + " " + q(db);
}

std::string vcs_report(const std::string& db) { return "urg -full64 -dir " + q(db) + " -format text -metric line+group -report all\n"; }
std::string vcs_test(const std::string& db, const std::string& test, const std::string& out) {
    return "printf '%s\\n' " + q(test) + " > " + q(out + ".list") + " && urg -full64 -dir " + q(db) + " -format text -metric group -tests " + q(out + ".list") + " -report " + q(out);
}

// IMC takes its commands from a Tcl file. (The path by the environment, so
// that Tcl reads nothing in it.)
std::string imc_report(const std::string& db) {
    return "cat > read.tcl <<'BLIT_TCL'\n"
           "load -run $env(BLIT_COV_DB)\n"
           "catch {report -detail -all -metrics covergroup -out bins.txt}\n"
           "catch {report -detail -all -metrics block -out lines.txt}\n"
           "exit\n"
           "BLIT_TCL\n"
           "BLIT_COV_DB=" + q(db) + " imc -batch -exec read.tcl\n";
}

std::string nvc_report(const std::string& db) {
    return "nvc --cover-export --format=xml -o bins.xml " + q(db) + "\n" +  //
           "nvc --cover-export --format=cobertura -o lines.xml " + q(db) + "\n";
}

const CovDbKind kKinds[] = {
    {.name = "Questa's UCDB", .ending = ".ucdb", .program = "vcover", .homes = {"QUESTA_HOME/bin", "QUESTASIM_HOME/bin", "MTI_HOME/bin", "MODEL_TECH"},
     .bins = "bins.txt", .lines = "lines.xml", .tests = "tests.txt", .report = questa_report, .one_test = questa_test, .one_test_file = ""},
    {.name = "VCS's VDB", .ending = ".vdb", .folder = true, .program = "urg", .homes = {"VCS_HOME/bin"},
     .bins = "all/grpinfo.txt", .lines = "all/modinfo.txt", .tests = "all/tests.txt", .report = vcs_report, .one_test = vcs_test, .one_test_file = "/grpinfo.txt"},
    {.name = "Xcelium's UCD", .ending = ".ucd", .inside = true, .program = "imc", .homes = {"VMANAGER_HOME/bin", "MDV_XLM_HOME/bin", "XCELIUM_HOME/bin"},
     .bins = "bins.txt", .lines = "lines.txt", .tests = "", .report = imc_report, .one_test = nullptr, .one_test_file = ""},
    {.name = "nvc's NCDB", .ending = ".ncdb", .program = "nvc", .homes = {},
     .bins = "bins.xml", .lines = "lines.xml", .tests = "", .report = nvc_report, .one_test = nullptr, .one_test_file = ""},
};

std::string path_line(const CovDbKind& k, const std::string& bin) {
    std::string s;
    if (!bin.empty()) s += "PATH=" + q(bin) + ":\"$PATH\"\n";
    for (const std::string_view h : k.homes) {
        const std::string var(h.substr(0, h.find('/')));
        s += "[ -n \"$" + var + "\" ] && PATH=\"$PATH:$" + std::string(h) + "\"\n";
    }
    return s + "export PATH\n";
}

}  // namespace

std::span<const CovDbKind> cov_db_kinds() { return kKinds; }

const CovDbKind* cov_db_of(const std::string& path, bool folder, std::string* db) {
    for (const CovDbKind& k : kKinds) {
        if (k.folder) {  // (or a path in it)
            const std::string end = std::string(k.ending) + "/";
            const size_t at = (path + "/").find(end);
            if (at == std::string::npos || at == 0 || (path[at - 1] == '/')) continue;
            if (at + k.ending.size() == path.size() && !folder) continue;
            *db = path.substr(0, at + k.ending.size());
            return &k;
        }
        if (folder || !path.ends_with(k.ending)) continue;
        *db = k.inside ? path.substr(0, path.rfind('/')) : path;
        return &k;
    }
    return nullptr;
}

std::string cov_db_script(const CovDbKind& k, const std::string& db, const std::string& out, const std::string& bin) {
    return path_line(k, bin) + "command -v " + std::string(k.program) + " >/dev/null 2>&1 || { echo " + q(kCovNoTool) + "; exit 0; }\n" +  //
           "rm -rf " + q(out) + "\nmkdir -p " + q(out) + " && cd " + q(out) + " || exit 1\n" +            //
           "{\n" + k.report(db) + "} > log 2>&1 </dev/null\nexit 0\n";
}

std::vector<std::string> cov_db_tests(const CovDbKind& k, std::string_view text) {
    std::vector<std::string> out;
    const bool heading = text.find("Data from the following tests") != std::string_view::npos;  // (urg's: the names follow it)
    bool in = !heading;
    for (size_t at = 0; !k.tests.empty() && at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        std::string l(text.substr(at, nl - at));
        at = nl + 1;
        if (l.starts_with("# ")) l.erase(0, 2);
        while (!l.empty() && (l.back() == ' ' || l.back() == '\r')) l.pop_back();
        while (!l.empty() && l.front() == ' ') l.erase(0, 1);
        if (l.starts_with("Data from the following tests")) {
            in = true;
            continue;
        }
        if (!in || l.empty()) continue;
        // (what a Questa program prints of itself)
        if (!heading && (l.starts_with("QuestaSim") || l.starts_with("Questa ") || l.starts_with("ModelSim") || l.starts_with("Start time:") || l.starts_with("End time:") || l.starts_with("Errors:") ||
                         l.starts_with("vcover ") || l.starts_with("** ") || l.starts_with("//")))
            continue;
        if (!std::ranges::contains(out, l)) out.push_back(l);
    }
    return out;
}

std::string cov_db_test_file(const CovDbKind& k, const std::string& out, size_t test) { return out + "/test." + std::to_string(test) + std::string(k.one_test_file); }

std::string cov_db_tests_script(const CovDbKind& k, const std::string& db, const std::vector<std::string>& tests, const std::string& out, const std::string& bin) {
    std::string s = path_line(k, bin) + "cd " + q(out) + " || exit 1\n{\n";
    for (size_t i = 0; i < tests.size(); ++i) s += k.one_test(db, tests[i], out + "/test." + std::to_string(i)) + "\n";
    return s + "} >> log 2>&1 </dev/null\nexit 0\n";
}

std::string cov_db_error(std::string_view log) {
    std::string last;
    for (size_t at = 0; at < log.size();) {
        size_t nl = log.find('\n', at);
        if (nl == std::string_view::npos) nl = log.size();
        std::string l(log.substr(at, nl - at));
        at = nl + 1;
        while (!l.empty() && (l.back() == ' ' || l.back() == '\r')) l.pop_back();
        if (l.empty() || l.starts_with("End time:") || l.starts_with("Errors:")) continue;
        const std::string low = str_lower(l);
        if (low.find("error") != std::string::npos || low.find("*e,") != std::string::npos || low.find("license") != std::string::npos || low.find("fatal") != std::string::npos) return l;
        last = l;
    }
    return last;
}

bool cov_report_name(std::string_view name) {
    const std::string n = str_lower(name);
    if (n == "grpinfo.txt") return true;
    if (n.find("cov") == std::string::npos) return false;
    for (const std::string_view e : {".dat", ".xml", ".txt", ".rpt", ".report"})
        if (n.ends_with(e)) return true;
    return false;
}

std::vector<std::string> cov_run_names(const std::vector<std::string>& paths) {
    std::vector<std::string> out;
    for (const std::string& p : paths) {
        const RegressJob j = results_job(p, {});
        out.push_back(j.test.empty() ? std::string() : j.test + (j.seed.empty() ? "" : " seed " + j.seed));
    }
    const std::set<std::string> each(out.begin(), out.end());
    if (each.size() == paths.size() && !each.contains("")) return out;
    // (up to a folder's end, so that no name is cut)
    size_t head = 0, tail = 0;
    if (paths.size() > 1) {
        const std::string& a = paths[0];
        auto shared = [&](size_t n, bool from_end) {
            return std::ranges::all_of(paths, [&](const std::string& p) { return from_end ? p.size() > n && p.ends_with(std::string_view(a).substr(a.size() - n)) : p.size() > n && p.starts_with(std::string_view(a).substr(0, n)); });
        };
        for (size_t n = 1; n < a.size() && shared(n, false); ++n)
            if (a[n - 1] == '/') head = n;
        for (size_t n = 1; n + head < a.size() && shared(n, true); ++n)
            if (a[a.size() - n] == '/') tail = n;
    }
    for (size_t i = 0; i < paths.size(); ++i) out[i] = paths[i].size() > head + tail ? paths[i].substr(head, paths[i].size() - head - tail) : paths[i];
    return out;
}

namespace {
// By name, a number in it by its value: run_2 before run_10.
bool in_order(const std::string& a, const std::string& b) {
    auto digit = [](char c) { return c >= '0' && c <= '9'; };
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        if (!digit(a[i]) || !digit(b[j])) {
            if (a[i] != b[j]) return a[i] < b[j];
            ++i, ++j;
            continue;
        }
        while (i + 1 < a.size() && a[i] == '0' && digit(a[i + 1])) ++i;
        while (j + 1 < b.size() && b[j] == '0' && digit(b[j + 1])) ++j;
        size_t ie = i, je = j;
        while (ie < a.size() && digit(a[ie])) ++ie;
        while (je < b.size() && digit(b[je])) ++je;
        if (ie - i != je - j) return ie - i < je - j;
        if (const int c = a.compare(i, ie - i, b, j, je - j)) return c < 0;
        i = ie, j = je;
    }
    return a.size() - i < b.size() - j;
}
}  // namespace

std::vector<CovChoice> cov_choices(const std::vector<std::string>& paths) {
    // By folder and by what the files are; one named for a merge has its runs in it already.
    std::map<std::pair<std::string, std::string>, std::vector<size_t>> in;
    for (size_t i = 0; i < paths.size(); ++i) {
        const std::string& p = paths[i];
        std::string db;
        const CovDbKind* k = cov_db_of(p, p.ends_with(".vdb"), &db);
        const size_t slash = p.rfind('/'), dot = p.rfind('.');
        const std::string end = k ? std::string(k->ending) : dot == std::string::npos ? std::string() : p.substr(dot);
        if (str_lower(p.substr(slash == std::string::npos ? 0 : slash + 1)).find("merge") != std::string::npos) continue;
        for (size_t s = slash; s != std::string::npos && s > 0; s = p.rfind('/', s - 1)) in[{p.substr(0, s), end}].push_back(i);
        in[{"", end}].push_back(i);
    }
    std::vector<CovChoice> out;
    for (const auto& [at, have] : in) {
        if (have.size() < 2) continue;
        const auto& [dir, end] = at;
        // (a folder in it that holds all of them says it better)
        const bool inner = std::ranges::any_of(in, [&](const auto& o) {
            return o.first.second == end && o.first.first.size() > dir.size() && (dir.empty() || o.first.first.starts_with(dir + "/")) && o.second.size() == have.size();
        });
        if (inner) continue;
        std::vector<size_t> runs = have;
        std::ranges::sort(runs, [&](size_t x, size_t y) { return in_order(paths[x], paths[y]); });
        out.push_back({(dir.empty() ? std::string("The project") : dir + "/") + " \xC2\xB7 " + std::to_string(have.size()) + " runs merged (" + end + ")", std::move(runs)});
    }
    for (size_t i = 0; i < paths.size(); ++i) out.push_back({paths[i], {i}});
    return out;
}

}  // namespace blit

#include "svmatrix.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>
#include <set>

#include "strutil.hpp"

namespace blit {

namespace {

bool digit(char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; }

// The word after `key` in the text ("" none): "+UVM_TESTNAME=smoke" is smoke.
std::string after_key(std::string_view text, std::string_view key) {
    for (size_t at = text.find(key); at != std::string_view::npos; at = text.find(key, at + 1)) {
        size_t i = at + key.size();
        while (i < text.size() && (text[i] == ' ' || text[i] == '=' || text[i] == ':' || text[i] == '\t')) ++i;
        const size_t b = i;
        while (i < text.size() && (std::isalnum(static_cast<unsigned char>(text[i])) || text[i] == '_' || text[i] == '-')) ++i;
        if (i > b) return std::string(text.substr(b, i - b));
    }
    return {};
}

bool all_digits(std::string_view s) { return !s.empty() && std::ranges::all_of(s, digit); }

// "uart_seed7", "uart.7", "seed_7": the seed taken off the end of a name.
std::string take_seed(std::string* name, bool said_only) {
    size_t e = name->size();
    while (e > 0 && digit((*name)[e - 1])) --e;
    if (e == name->size()) return {};
    size_t b = e;
    auto mark = [](char c) { return c == '_' || c == '-' || c == '.' || c == '='; };
    if (b > 0 && mark((*name)[b - 1])) --b;
    const bool marked = b < e;
    std::string low = str_lower(name->substr(0, b));
    const bool said = low.ends_with("seed");
    if (!said && (said_only || !marked)) return {};
    const std::string seed = name->substr(e);
    if (said) b -= 4;
    while (b > 0 && mark((*name)[b - 1])) --b;
    name->resize(b);
    return seed;
}

}  // namespace

CheckMatrix check_matrix(const std::vector<const CheckResults*>& jobs) {
    // Messages that differ only in their numbers, more of them than a page
    // of rows would help with, are one row ("byte 17 ok": "byte <n> ok").
    std::map<std::string, std::set<std::string>> variants;
    for (const CheckResults* j : jobs)
        if (j)
            for (const AssertRow& r : j->rows)
                if (r.worded) variants[r.path + "\n" + regress_cause(r.name)].insert(r.name);
    CheckMatrix m;
    CheckTable table;
    std::vector<std::map<size_t, AssertRow>> said(jobs.size());  // (each job's, by the table's row)
    // (those that stand for every instance first, so that an instance's own failure finds them)
    for (const bool every : {true, false})
        for (size_t j = 0; j < jobs.size(); ++j) {
            if (!jobs[j]) continue;
            for (const AssertRow& r0 : jobs[j]->rows) {
                if (r0.every != every) continue;
                AssertRow r = r0;
                if (r.worded) {
                    const std::string general = regress_cause(r.name);
                    if (variants[r.path + "\n" + general].size() > 8) r.name = general;
                }
                const size_t i = table.add(r);
                const auto [it, fresh] = said[j].try_emplace(i, r);
                if (fresh) continue;
                AssertRow& o = it->second;
                if (!o.fails) o.message = r.message, o.times = r.times, o.at = r.at;
                o.fails += r.fails, o.passes += r.passes, o.warns += r.warns, o.counted = o.counted || r.counted;
            }
        }
    m.rows.resize(table.rows.size());
    for (size_t i = 0; i < table.rows.size(); ++i) {
        CheckRow& row = m.rows[i];
        row.what = std::move(table.rows[i]);
        row.cells.resize(jobs.size());
        for (size_t j = 0; j < jobs.size(); ++j) {
            CheckCell& c = row.cells[j];
            if (!jobs[j]) continue;
            const auto it = said[j].find(i);
            if (it == said[j].end()) {
                c.state = row.what.worded && jobs[j]->every ? CheckCell::kNever : CheckCell::kUnsaid;
            } else {
                const AssertRow& r = it->second;
                c.named = true;
                c.state = r.fails ? CheckCell::kFailed : r.warns ? CheckCell::kWarned : !r.counted ? CheckCell::kUnsaid : r.passes ? CheckCell::kHeld : CheckCell::kNever;
                c.count = r.fails ? r.fails : r.warns ? r.warns : r.passes;
                c.at = r.at, c.message = r.message;
                if (!r.times.empty()) c.time = r.times[0];
            }
            row.failed += c.state == CheckCell::kFailed, row.warned += c.state == CheckCell::kWarned;
            row.held += c.state == CheckCell::kHeld, row.never += c.state == CheckCell::kNever;
        }
        m.failed += row.failed > 0, m.untriggered += row.untriggered();
    }
    auto rank = [](const CheckRow& r) { return r.failed ? 0 : r.untriggered() ? 1 : r.warned ? 2 : 3; };
    std::ranges::stable_sort(m.rows, [&](const CheckRow& a, const CheckRow& b) {
        if (rank(a) != rank(b)) return rank(a) < rank(b);
        if (a.failed != b.failed) return a.failed > b.failed;
        if (a.what.cover != b.what.cover) return !a.what.cover;
        if (a.what.file != b.what.file) return a.what.file < b.what.file;
        if (a.what.line != b.what.line) return a.what.line < b.what.line;
        return a.what.path != b.what.path ? a.what.path < b.what.path : a.what.name < b.what.name;
    });
    return m;
}

std::string cell_count(u32 n) {
    if (n == 0) return {};
    if (n < 1000) return std::to_string(n);
    char b[24];
    const double d = n;
    if (n < 9950) std::snprintf(b, sizeof b, "%.1fk", d / 1e3);
    else if (n < 999'500) std::snprintf(b, sizeof b, "%.0fk", d / 1e3);
    else std::snprintf(b, sizeof b, "%.0fM", d / 1e6);
    return b;
}

RegressJob results_job(const std::string& path, std::string_view text) {
    RegressJob j;
    // Its name: the file's without its ending, and the folders it is in.
    std::vector<std::string> parts;
    for (size_t p = 0; p <= path.size();) {
        const size_t s = std::min(path.size(), path.find('/', p));
        if (s > p) parts.push_back(path.substr(p, s - p));
        p = s + 1;
    }
    j.id = path;
    if (parts.empty()) return j;
    if (const size_t dot = parts.back().rfind('.'); dot != std::string::npos && dot > 0 && !all_digits(std::string_view(parts.back()).substr(dot + 1))) parts.back().resize(dot);
    // The seed: said in a name ("seed_7"), else a number at the end of the file's own.
    for (const bool said : {true, false})
        for (size_t k = parts.size(); k-- > 0 && j.seed.empty();)
            if (said || k + 1 == parts.size()) j.seed = take_seed(&parts[k], said);
    // The test: the last name that is not one every run's file has.
    static const std::set<std::string_view> kCommon{"", "cov", "run", "sim", "log", "logs", "transcript", "output", "out", "coverage", "assertions", "assert", "report", "reports", "results", "result", "xrun", "vsim", "simv", "psl"};
    for (size_t k = parts.size(); k-- > 0 && j.test.empty();)
        if (!kCommon.contains(str_lower(parts[k]))) j.test = parts[k];
    if (const std::string t = after_key(text, "+UVM_TESTNAME="); !t.empty()) j.test = t;
    for (const char* key : {"+verilator+seed+", "+ntb_random_seed=", "-sv_seed", "-svseed", "Sv_Seed"})
        if (const std::string s = after_key(text, key); all_digits(s)) {
            j.seed = s;
            break;
        }
    return j;
}

std::vector<ResultsJob> results_jobs(const std::vector<std::string>& paths, const std::vector<std::string>& texts) {
    auto is_log = [&](size_t i) {
        const std::string name = str_lower(path_base(paths[i]));
        return name.ends_with(".log") || name.ends_with(".out") || name.ends_with("transcript");
    };
    std::vector<ResultsJob> each;  // (by test and seed)
    std::set<std::string> seeds;
    size_t logs = 0;
    for (const bool log : {true, false})
        for (size_t i = 0; i < paths.size() && i < texts.size(); ++i) {
            if (is_log(i) != log) continue;
            logs += log;
            RegressJob j = results_job(paths[i], texts[i]);
            seeds.insert(j.seed);
            const auto at = std::ranges::find_if(each, [&](const ResultsJob& r) { return r.job.test == j.test && r.job.seed == j.seed; });
            if (at != each.end()) at->files.push_back(i);
            else each.push_back({std::move(j), {i}});
        }
    if (each.size() > 1 && logs <= 1 && seeds.size() <= 1) {  // (a log and the reports beside it)
        for (size_t k = 1; k < each.size(); ++k) each[0].files.insert(each[0].files.end(), each[k].files.begin(), each[k].files.end());
        each.resize(1);
    }
    return each;
}

}  // namespace blit

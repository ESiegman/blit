#include "rulecheck.hpp"

#include <algorithm>
#include <cstdio>
#include <set>
#include <tuple>

#include "json.hpp"
#include "mdtext.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

bool take_line(std::string_view* text, std::string_view* line) {
    if (text->empty()) return false;
    const size_t e = text->find('\n');
    *line = text->substr(0, e);
    *text = e == std::string_view::npos ? std::string_view() : text->substr(e + 1);
    if (line->ends_with('\r')) line->remove_suffix(1);
    return true;
}

namespace {

// One line of it, runs of blanks as one.
std::string one_line(std::string_view s) {
    std::string out;
    for (const char c : s) {
        const bool blank = c == ' ' || c == '\n' || c == '\r' || c == '\t';
        if (!blank) out += c;
        else if (!out.empty() && out.back() != ' ') out += ' ';
    }
    while (out.ends_with(' ')) out.pop_back();
    return out;
}

std::string whole_path(const std::string& root, std::string_view p) {
    if (p.starts_with("./")) p.remove_prefix(2);
    return p.starts_with("/") ? std::string(p) : root + "/" + std::string(p);
}

std::string joined(const std::vector<std::string>& v, const char* between) {
    std::string out;
    for (const std::string& s : v) out += (out.empty() ? "" : between) + s;
    return out;
}

// What an engine is told to look at: the project's folder, or the one file,
// from that folder too (a rule's own paths are held against it).
std::string looked_at(const RuleRun& in) {
    if (in.only.empty()) return " .";
    return " " + sh_word(in.only.starts_with(in.root + "/") ? "./" + in.only.substr(in.root.size() + 1) : in.only);
}

// ------------------------------------------------ the little YAML asked of a rule file

// A plain value: its quotes and a comment after it taken off.
std::string yaml_value(std::string_view v) {
    v = str_trim(v);
    if (!v.empty() && (v[0] == '"' || v[0] == '\'')) {
        const size_t e = v.find(v[0], 1);
        return std::string(v.substr(1, e == std::string_view::npos ? e : e - 1));
    }
    for (size_t i = 1; i < v.size(); ++i)
        if (v[i] == '#' && (v[i - 1] == ' ' || v[i - 1] == '\t')) return std::string(str_trim(v.substr(0, i)));
    return std::string(v);
}

bool comment_or_blank(std::string_view line) {
    const std::string_view t = str_trim(line);
    return t.empty() || t[0] == '#';
}

// semgrep's: a list under a top-level "rules:", each with its id, in either
// of YAML's forms ("- id: x", "- {id: x, ...}").
bool semgrep_file(std::string_view text, std::vector<std::string>* ids) {
    bool in = false, found = false;
    size_t item = std::string_view::npos, key = 0;  // the columns of the list's dashes and of an item's keys
    std::string_view line;
    while (take_line(&text, &line)) {
        if (comment_or_blank(line)) continue;
        const size_t at = line.find_first_not_of(' ');
        if (at == 0 && line[0] != '-') {
            in = line.starts_with("rules:");
            found = found || in;
            continue;
        }
        if (!in) continue;
        std::string_view rest = line.substr(at);
        if (rest.starts_with("- ") && (item == std::string_view::npos || at == item)) {
            item = at;
            const size_t k = line.find_first_not_of(' ', at + 1);
            if (k == std::string_view::npos) continue;
            key = k;
            rest = line.substr(k);
            if (rest[0] == '{') {
                size_t i = rest.find("id:");
                while (i != std::string_view::npos && rest[i - 1] != ' ' && rest[i - 1] != '{' && rest[i - 1] != ',') i = rest.find("id:", i + 1);
                if (i == std::string_view::npos) continue;
                rest = rest.substr(i);
                ids->push_back(yaml_value(rest.substr(3, rest.find_first_of(",}", 3) - 3)));
                continue;
            }
        } else if (at != key) {
            continue;
        }
        if (rest.starts_with("id:")) ids->push_back(yaml_value(rest.substr(3)));
    }
    return found;
}

// ast-grep's: a rule a document, its keys at the first column.
bool ast_grep_file(std::string_view text, std::vector<std::string>* ids) {
    std::string_view line;
    std::string id;
    bool rule = false, found = false;
    auto ended = [&] {
        if (rule && !id.empty()) ids->push_back(id), found = true;
        rule = false, id.clear();
    };
    while (take_line(&text, &line)) {
        if (line.starts_with("---")) ended();
        else if (line.starts_with("id:")) id = yaml_value(line.substr(3));
        else if (line.starts_with("rule:")) rule = true;
    }
    ended();
    return found;
}

// ------------------------------------------------ semgrep

// (Opengrep is a fork of it, which reads the same rules, writes the same
// report, sends no metrics and knows no option that says so.)
std::string semgrep_script(const RuleRun& in) {
    const std::string q = sh_word(in.dir);
    std::string c = sh_word(in.program) + " scan";
    if (in.program_name == "semgrep") c += " --metrics=off";
    c += " --disable-version-check --no-rewrite-rule-ids --json --jobs " + std::to_string(std::max(1, in.jobs)) + " --config " + sh_word(in.rules);
    if (in.only.empty())
        for (const std::string& s : in.skip) c += " --exclude " + sh_word("/" + s);
    return "echo " + sh_word(in.program_name) + "\n" + c + looked_at(in) + " > " + q + "/semgrep.json\n";
}

void semgrep_read(const RuleRun& in, const RuleOutput& out, RuleReport* r);
std::string semgrep_ignore(const std::vector<std::string>& checks) { return "nosemgrep: " + joined(checks, ", "); }

// ------------------------------------------------ ast-grep

std::string ast_grep_script(const RuleRun& in) {
    const std::string q = sh_word(in.dir);
    std::string out = "echo ast-grep\n: > " + q + "/ast-grep.json\n: > " + q + "/ast-grep.err\n";
    auto run = [&](const std::string& config) {
        out += sh_word(in.program) + " scan --config " + sh_word(config) + " --json=stream";
        if (in.only.empty())
            for (const std::string& s : in.skip) out += " --globs " + sh_word("!" + s + "/**");
        out += looked_at(in) + " >> " + q + "/ast-grep.json 2>> " + q + "/ast-grep.err\n";
    };
    if (!in.rules.empty()) run(in.rules + "/sgconfig.yml");
    if (!in.config.empty()) run(in.config);
    return out;
}

void ast_grep_read(const RuleRun& in, const RuleOutput& out, RuleReport* r);
std::string ast_grep_ignore(const std::vector<std::string>& checks) { return "ast-grep-ignore: " + joined(checks, ", "); }

}  // namespace

const std::vector<RuleTool>& rule_tools() {
    static const std::vector<RuleTool> t = {
        {"semgrep", {"semgrep", "opengrep"}, semgrep_file, semgrep_script, semgrep_read, semgrep_ignore},
        {"ast-grep", {"ast-grep"}, ast_grep_file, ast_grep_script, ast_grep_read, ast_grep_ignore},
    };
    return t;
}

namespace {

void semgrep_read(const RuleRun& in, const RuleOutput& out, RuleReport* r) {
    json::Doc j;
    const std::string text = out("semgrep.json");
    if (!j.parse(text) || !j.root().is_object()) {
        r->troubles.push_back(in.program_name + " ended with no report: its tab says why");
        return;
    }
    for (const json::Value m : j.root()["results"]) {
        const json::Value extra = m["extra"];
        if (extra["is_ignored"].boolean()) continue;
        RuleHit h;
        h.rule = m["check_id"].str();
        h.path = whole_path(in.root, m["path"].str());
        h.line = static_cast<u32>(std::max<i64>(1, m["start"]["line"].integer(1)));
        h.col = static_cast<u32>(std::max<i64>(0, m["start"]["col"].integer(0)));
        const std::string_view s = extra["severity"].str();
        h.severity = s == "ERROR" || s == "CRITICAL" || s == "HIGH" ? 1 : s == "WARNING" || s == "MEDIUM" ? 2 : 3;
        h.message = one_line(extra["message"].str());
        h.by.push_back({rule_tools().data(), h.rule, 0, {}});
        rule_hit_add(r, std::move(h));
    }
    std::set<std::string> partly;
    for (const json::Value e : j.root()["errors"]) {
        const std::string path(e["path"].str());
        if (e["level"].str() != "error" && !path.empty()) {
            partly.insert(path);
            continue;
        }
        std::string_view said = e["message"].str();
        const size_t more = said.find("\n----- ");  // (the pattern again)
        std::string line = one_line(said.substr(0, more));
        if (line.empty()) line = std::string(e["type"].str());
        if (std::ranges::find(r->troubles, line) == r->troubles.end()) r->troubles.push_back(line);
    }
    if (!partly.empty())
        r->troubles.push_back(std::to_string(partly.size()) + (partly.size() == 1 ? " file was" : " files were") + " read only in part by " + in.program_name + ", the first " + *partly.begin());
}

void ast_grep_read(const RuleRun& in, const RuleOutput& out, RuleReport* r) {
    const std::string text = out("ast-grep.json"), err = out("ast-grep.err");
    std::string_view rest = text, line;
    while (take_line(&rest, &line)) {
        json::Doc j;
        if (line.empty() || !j.parse(std::string(line)) || !j.root().is_object()) continue;
        const json::Value m = j.root();
        RuleHit h;
        h.rule = m["ruleId"].str();
        h.path = whole_path(in.root, m["file"].str());
        h.line = static_cast<u32>(std::max<i64>(0, m["range"]["start"]["line"].integer(0))) + 1;
        h.col = static_cast<u32>(std::max<i64>(0, m["range"]["start"]["column"].integer(0))) + 1;
        const std::string_view s = m["severity"].str();
        h.severity = s == "error" ? 1 : s == "warning" ? 2 : 3;
        h.message = one_line(m["message"].str());
        h.by.push_back({&rule_tools()[1], h.rule, 0, {}});
        if (const std::string note = one_line(m["note"].str()); !note.empty()) h.notes.push_back({{}, 0, 0, note});
        rule_hit_add(r, std::move(h));
    }
    // (What it says of a rule file it can't read, with the reason under it;
    // it then checks nothing. That it found errors is no trouble.)
    rest = err;
    while (take_line(&rest, &line)) {
        if (!line.starts_with("Error: ") || line.find("error(s) found") != std::string_view::npos) continue;
        std::string said(line.substr(7)), why;
        std::string_view ahead = rest, below;
        while (take_line(&ahead, &below) && !below.starts_with("Error: "))
            if (constexpr std::string_view kArrow = "\xE2\x95\xB0\xE2\x96\xBB"; below.starts_with(kArrow)) why = str_trim(below.substr(kArrow.size()));
        r->troubles.push_back(one_line(said) + (why.empty() ? "" : ": " + why) + " (ast-grep checks nothing until it can read every rule)");
    }
}

}  // namespace

const RuleTool* rule_file_tool(std::string_view text, std::vector<std::string>* ids) {
    for (const RuleTool& t : rule_tools()) {
        ids->clear();
        if (t.owns(text, ids)) return &t;
    }
    ids->clear();
    return nullptr;
}

std::vector<std::string> sgconfig_dirs(std::string_view text) {
    std::vector<std::string> out;
    std::string_view line;
    bool in = false;
    while (take_line(&text, &line)) {
        if (comment_or_blank(line)) continue;
        if (line.starts_with("ruleDirs:")) {
            in = true;
            std::string_view v = str_trim(line.substr(9));
            if (!v.starts_with("[")) continue;
            v = v.substr(1, v.find(']') - 1);
            while (!v.empty()) {
                const size_t c = v.find(',');
                if (std::string d = yaml_value(v.substr(0, c)); !d.empty()) out.push_back(std::move(d));
                v = c == std::string_view::npos ? std::string_view() : v.substr(c + 1);
            }
            in = false;
        } else if (in && str_trim(line).starts_with("- ")) {
            out.push_back(yaml_value(str_trim(line).substr(2)));
        } else if (line[0] != ' ') {
            in = false;
        }
    }
    return out;
}

bool sgconfig_loads_code(std::string_view text) {
    std::string_view line;
    while (take_line(&text, &line))
        if (!comment_or_blank(line) && line.find("customLanguages") != std::string_view::npos) return true;
    return false;
}

void rule_hit_add(RuleReport* r, RuleHit hit) {
    RuleHit::By& by = hit.by.at(0);
    by.col = hit.col, by.message = hit.message;
    std::vector<size_t>& there = r->at[{hit.path, hit.line}];
    for (const size_t i : there) {
        RuleHit& h = r->hits[i];
        if (h.rule != hit.rule) continue;
        bool same_check = false;
        for (const RuleHit::By& b : h.by) {
            if (b.tool != by.tool || b.check != by.check) continue;
            if (b.col == by.col && b.message == by.message) return;
            same_check = true;  // (another on this line, a finding of its own)
        }
        if (same_check) continue;
        h.by.push_back(std::move(by));
        h.severity = std::min(h.severity, hit.severity);
        if (h.notes.empty()) h.notes = std::move(hit.notes);
        return;
    }
    there.push_back(r->hits.size());
    r->hits.push_back(std::move(hit));
}

std::string rule_script(const RuleRun& in, const std::vector<std::string>& parts) {
    // (A proxy that isn't there, for a tool that would call home all the
    // same; the tools' own switches are in their lines.)
    std::string s =
        "#!/bin/sh\n"
        "export http_proxy=http://127.0.0.1:9 https_proxy=http://127.0.0.1:9 all_proxy=http://127.0.0.1:9 no_proxy=\n"
        "export HTTP_PROXY=$http_proxy HTTPS_PROXY=$https_proxy ALL_PROXY=$all_proxy NO_PROXY=\n"
        "export SEMGREP_SEND_METRICS=off SEMGREP_ENABLE_VERSION_CHECK=0\n"
        "export SEMGREP_SETTINGS_FILE=" + sh_word(in.dir + "/semgrep-settings.yml") + " SEMGREP_LOG_FILE=" + sh_word(in.dir + "/semgrep.log") + "\n"
        "unset SEMGREP_APP_TOKEN SEMGREP_RULES\n"
        "cd " + sh_word(in.root) + " || exit 1\n";
    for (const std::string& p : parts) s += p;
    return s + ": > " + sh_word(in.dir + "/done") + "\n";
}

void rule_hits_sort(RuleReport* r) {
    std::ranges::stable_sort(r->hits, [](const RuleHit& a, const RuleHit& b) { return std::tie(a.path, a.line, a.col) < std::tie(b.path, b.line, b.col); });
    r->at.clear();
    for (size_t i = 0; i < r->hits.size(); ++i) r->at[{r->hits[i].path, r->hits[i].line}].push_back(i);
}

std::vector<BuildProblem> rule_problems(const std::vector<RuleHit>& hits, bool name_checks) {
    std::vector<BuildProblem> out;
    for (const RuleHit& h : hits) {
        BuildProblem p;
        p.path = h.path, p.line = h.line, p.col = h.col, p.severity = h.severity;
        p.message = h.rule + ": " + h.message;  // (the list shows the message alone, its end cut off in a narrow one)
        p.code = h.rule;
        if (name_checks && !h.by.empty()) {
            std::string by;
            for (const RuleHit::By& b : h.by) by += (by.empty() ? "" : "; ") + std::string(b.tool->name) + " " + b.check;
            p.message += " (" + by + ")";
        }
        p.notes = h.notes;
        for (BuildNote& n : p.notes)
            if (n.path.empty()) n.path = h.path, n.line = h.line, n.col = h.col;
        out.push_back(std::move(p));
    }
    return out;
}

// ---------------------------------------------------------------- the page

namespace {

std::string counted(u64 n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

}  // namespace

std::string rule_page(const RulePage& p) {
    struct Row {
        u64 count = 0;
        std::string first, message;
        std::set<std::string> files;
        u8 severity = 3;
        std::pair<std::string, u32> at;
    };
    std::map<std::string, Row> rows;
    std::set<std::string> files;
    auto rel = [&](const std::string& path) { return path.starts_with(p.root + "/") ? path.substr(p.root.size() + 1) : path; };
    for (const RuleHit& h : p.hits) {
        Row& r = rows[h.rule];
        const std::pair<std::string, u32> at{h.path, h.line};
        if (r.count++ == 0 || at < r.at) r.at = at, r.first = rel(h.path) + ":" + std::to_string(h.line), r.message = h.message;
        r.severity = std::min(r.severity, h.severity);
        r.files.insert(h.path);
        files.insert(h.path);
    }
    std::string md = "# " + p.title + "\n\n";
    if (p.ran.empty()) md += "Nothing was checked";
    else if (rows.empty()) md += "Nothing found";
    else md += counted(p.hits.size(), "finding", "findings") + " of " + counted(rows.size(), "rule", "rules") + " in " + counted(files.size(), "file", "files");
    if (!p.ran.empty()) md += ", by " + joined(p.ran, " and ");
    md += ".";
    u64 waived = 0;
    for (const RulePage::Waived& w : p.waived) waived += w.count;
    if (waived) md += " " + counted(waived, "more is", "more are") + " waived.";
    if (!p.skip.empty()) md += " Left out: " + joined(p.skip, ", ") + ".";
    md += "\n\n";
    for (const std::string& m : p.missing) md += "- " + m + "\n";
    if (!p.missing.empty()) md += "\n";
    if (!rows.empty()) {
        md += "| Rule | " + std::string(p.about_heading) + " | Findings | First | Files | What it says there |\n|---|---|---:|---|---:|---|\n";
        for (const auto& [rule, r] : rows) {
            const auto a = p.about.find(rule);
            md += "| " + md_escape(rule) + " | " + (a == p.about.end() ? "" : md_escape(a->second)) + " | " + std::to_string(r.count) + " | " + md_escape(r.first) + " | " + std::to_string(r.files.size()) +
                  " | " + md_escape(r.message) + " |\n";
        }
        md += "\n";
    }
    if (!p.waived.empty()) {
        md += "## Waived\n\n| Rule | In | Findings | Why |\n|---|---|---:|---|\n";
        for (const RulePage::Waived& w : p.waived) md += "| " + md_escape(w.rule) + " | " + md_escape(w.path) + " | " + std::to_string(w.count) + " | " + md_escape(w.reason) + " |\n";
        md += "\n";
    }
    if (!p.troubles.empty()) {
        md += "## What could not be checked\n\n";
        for (const std::string& t : p.troubles) md += "- " + t + "\n";
        md += "\n";
    }
    md += p.after;
    if (!rows.empty())
        md += "Each finding is in the Problems tab. \"Waive the rule's finding\xE2\x80\xA6\" waives the one picked there, in the source or, for a whole file, in `.blit/accepted.txt`.\n";
    return md;
}

}  // namespace blit

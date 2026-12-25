// (mutation.hpp)
#include "mutation.hpp"

#include <algorithm>
#include <array>
#include <tuple>
#include <format>
#include <map>

#include "json.hpp"

namespace blit {

std::string mutmut_status(int c) {
    // (mutmut 3's own table of what its runs' exit codes mean.)
    switch (c) {
        case 1: case 3: return "Killed";
        case 0: return "Survived";
        case 5: case 33: return "NoCoverage";
        case 24: case -24: case 36: case 152: case 255: return "Timeout";
        case 34: return "Ignored";
        case 37: return "Killed";  // (caught by the type checker)
        case -11: case -9: return "RuntimeError";
        default: return "RuntimeError";
    }
}

bool mutation_elements(std::string_view text, MutationReport* r, std::string* why) {
    json::Doc doc;
    if (!doc.parse(std::string(text))) {
        if (why) *why = "not JSON: " + doc.error_where();
        return false;
    }
    const json::Value root = doc.root(), files = root["files"];
    if (!files.is_object()) {
        if (why) *why = "not a mutation-testing-elements report (no \"files\")";
        return false;
    }
    if (const json::Value fw = root["framework"]; fw.is_object() && fw["name"].is_string()) r->tool = std::string(fw["name"].str());
    // Each test's name, by its id (in testFiles), for killedBy and coveredBy.
    std::map<std::string, std::string> test_names;
    if (const json::Value tf = root["testFiles"]; tf.is_object())
        for (const json::Value f : tf)
            for (const json::Value t : f["tests"]) test_names[std::string(t["id"].str())] = std::string(t["name"].str());
    for (const json::Value f : files) {
        for (const json::Value m : f["mutants"]) {
            Mutant x;
            x.file = std::string(f.key());
            x.id = m["id"].is_string() ? std::string(m["id"].str()) : std::to_string(static_cast<long long>(m["id"].number()));
            x.mutator = std::string(m["mutatorName"].str());
            x.replacement = std::string(m["replacement"].str());
            x.status = std::string(m["status"].str());
            const json::Value s = m["location"]["start"], e = m["location"]["end"];
            x.line = static_cast<u32>(s["line"].number()), x.col = static_cast<u32>(s["column"].number());
            x.end_line = static_cast<u32>(e["line"].number()), x.end_col = static_cast<u32>(e["column"].number());
            for (const json::Value t : m["coveredBy"]) {
                const auto n = test_names.find(std::string(t.str()));
                x.tests.push_back(n != test_names.end() && !n->second.empty() ? n->second : std::string(t.str()));
            }
            r->mutants.push_back(std::move(x));
        }
    }
    return true;
}

MutationReport mutmut_collect(std::string_view text) {
    MutationReport r;
    r.tool = "mutmut";
    // The parts, each "== WHAT" then its lines.
    struct Part {
        std::string what, body;
    };
    std::vector<Part> parts;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        if (line.starts_with("== ")) parts.push_back({std::string(line.substr(3)), {}});
        else if (!parts.empty()) parts.back().body += std::string(line) + "\n";
    }
    std::map<std::string, std::vector<std::string>> tests;  // by function ("calc.ops.x_clamp")
    std::map<std::string, std::string> changes;             // by key: the changed line
    for (const Part& p : parts) {
        if (p.what == "stats") {
            json::Doc d;
            if (d.parse(p.body))
                for (const json::Value f : d.root()["tests_by_mangled_function_name"])
                    for (const json::Value t : f) tests[std::string(f.key())].emplace_back(t.str());
        } else if (p.what == "show") {
            // "# KEY: survived", then a diff: its first "+" line (not "+++") is the change.
            std::string key;
            for (size_t at = 0; at < p.body.size();) {
                size_t nl = p.body.find('\n', at);
                if (nl == std::string::npos) nl = p.body.size();
                const std::string line = p.body.substr(at, nl - at);
                at = nl + 1;
                if (line.starts_with("# ") && key.empty()) key = line.substr(2, line.rfind(':') == std::string::npos || line.rfind(':') < 2 ? std::string::npos : line.rfind(':') - 2);
                else if (line.starts_with("+") && !line.starts_with("+++") && !key.empty() && !changes.count(key)) {
                    std::string c = line.substr(1);
                    const size_t s = c.find_first_not_of(" \t");
                    changes[key] = s == std::string::npos ? std::string() : c.substr(s);
                }
            }
        }
    }
    for (const Part& p : parts) {
        if (!p.what.starts_with("meta ")) continue;
        const std::string source = p.what.substr(5);
        json::Doc d;
        if (!d.parse(p.body)) continue;
        const json::Value root = d.root(), spans = root["source_span_by_key"];
        for (const json::Value c : root["exit_code_by_key"]) {
            Mutant m;
            m.id = std::string(c.key());
            m.file = source;
            m.status = c.is_number() ? mutmut_status(static_cast<int>(c.number())) : "Pending";
            if (const json::Value s = spans[m.id]; s.is_array() && s.size() == 4)
                m.line = static_cast<u32>(s.at(0).number()), m.col = static_cast<u32>(s.at(1).number()), m.end_line = static_cast<u32>(s.at(2).number()), m.end_col = static_cast<u32>(s.at(3).number());
            if (const auto ch = changes.find(m.id); ch != changes.end()) m.replacement = ch->second;
            // "calc.ops.x_clamp__mutmut_1": its function "calc.ops.x_clamp".
            if (const size_t mm = m.id.rfind("__mutmut_"); mm != std::string::npos)
                if (const auto t = tests.find(m.id.substr(0, mm)); t != tests.end()) m.tests = t->second;
            r.mutants.push_back(std::move(m));
        }
    }
    std::sort(r.mutants.begin(), r.mutants.end(), [](const Mutant& a, const Mutant& b) { return std::tie(a.file, a.line, a.col, a.id) < std::tie(b.file, b.line, b.col, b.id); });
    return r;
}

std::string mutant_message(const Mutant& m) {
    const bool ran = m.status != "NoCoverage";
    const std::string change = m.replacement.empty() ? m.mutator : m.mutator.empty() ? m.replacement : m.replacement + " (" + m.mutator + ")";
    if (change.empty()) return ran ? "no test noticed a change made here" : "no test runs this";  // (what the change was is not known)
    return (ran ? "no test noticed this change: " : "no test runs this: changed to ") + change;
}

double mutation_score(const MutationReport& r, size_t* survived) {
    size_t caught = 0, ran = 0, alive = 0;
    for (const Mutant& m : r.mutants) {
        if (m.status == "Killed" || m.status == "Timeout") ++caught, ++ran;
        else if (m.status == "Survived" || m.status == "NoCoverage") ++ran, ++alive;
    }
    if (survived) *survived = alive;
    return ran ? 100.0 * static_cast<double>(caught) / static_cast<double>(ran) : 0;
}

std::string mutation_markdown(const MutationReport& r, const std::string& name) {
    std::string md = "# Mutation testing: " + name + (r.tool.empty() ? "" : " (" + r.tool + ")") + "\n\n";
    if (r.mutants.empty()) return md + "No mutants: nothing was changed, or the run made no results.\n";
    size_t alive = 0;
    const double score = mutation_score(r, &alive);
    md += std::format("{} changes made; the tests caught {:.1f}% of those that ran. ", r.mutants.size(), score);
    md += alive == 0 ? std::string("Every change was noticed.\n") : std::to_string(alive) + (alive == 1 ? " was" : " were") + " not noticed by any test: each is a line whose behaviour the tests don't pin down.\n";
    auto cell = [](std::string s) {
        for (size_t i = 0; (i = s.find('|', i)) != std::string::npos; i += 2) s.replace(i, 1, "\\|");
        for (char& c : s)
            if (c == '\n') c = ' ';
        return s.empty() ? std::string("\xE2\x80\x94") : s;
    };
    if (alive) {
        md += "\n## Not noticed\n\n| Where | Change | Kind | Tests that ran it |\n|---|---|---|---|\n";
        for (const Mutant& m : r.mutants) {
            if (m.status != "Survived" && m.status != "NoCoverage") continue;
            std::string tests;
            for (size_t i = 0; i < m.tests.size() && i < 3; ++i) tests += (i ? ", " : "") + m.tests[i];
            if (m.tests.size() > 3) tests += std::format(" and {} more", m.tests.size() - 3);
            if (m.status == "NoCoverage") tests = "none (no test runs it)";
            md += "| [" + m.file + ":" + std::to_string(m.line) + "](" + m.file + "#L" + std::to_string(m.line) + ") | `" + cell(m.replacement) + "` | " + cell(m.mutator) + " | " + cell(tests) + " |\n";
        }
    }
    md += "\n## By file\n\n| File | Killed | Not noticed | No test runs it | Timed out | Errors | Score |\n|---|---:|---:|---:|---:|---:|---:|\n";
    std::map<std::string, std::array<size_t, 5>> by;
    for (const Mutant& m : r.mutants) {
        auto& c = by[m.file];
        const size_t k = m.status == "Killed" ? 0 : m.status == "Survived" ? 1 : m.status == "NoCoverage" ? 2 : m.status == "Timeout" ? 3 : m.status == "Ignored" || m.status == "Pending" ? 5 : 4;
        if (k < 5) ++c[k];
    }
    for (const auto& [file, c] : by) {
        const size_t ran = c[0] + c[1] + c[2] + c[3];
        md += "| " + file + " | " + std::to_string(c[0]) + " | " + std::to_string(c[1]) + " | " + std::to_string(c[2]) + " | " + std::to_string(c[3]) + " | " + std::to_string(c[4]) + " | " +
              (ran ? std::format("{:.0f}%", 100.0 * static_cast<double>(c[0] + c[3]) / static_cast<double>(ran)) : std::string("\xE2\x80\x94")) + " |\n";
    }
    return md;
}

}  // namespace blit

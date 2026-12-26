// (simprof.hpp)
#include "simprof.hpp"
#include "strutil.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace blit {

namespace {

std::string_view trimmed(std::string_view s) { return str_trim(s, " "); }

// The whitespace-separated words of a line, the last `rest` of them... as
// the line's tail whole (a C++ name has spaces in it).
std::vector<std::string> words(std::string_view l, size_t most) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < l.size() && out.size() + 1 < most) {
        while (i < l.size() && l[i] == ' ') ++i;
        const size_t s = i;
        while (i < l.size() && l[i] != ' ') ++i;
        if (i > s) out.emplace_back(l.substr(s, i - s));
    }
    const std::string_view tail = trimmed(l.substr(std::min(i, l.size())));
    if (!tail.empty()) out.emplace_back(tail);
    return out;
}

std::string pct(double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.1f%%", v);
    return b;
}

}  // namespace

void simprof_cfuncs(std::string_view text, SimProf* p) {
    enum { kNone, kModule, kCode } in = kNone;
    for (const std::string_view raw : str_lines(text)) {
        const std::string_view l = trimmed(raw);
        if (l.starts_with("Overall summary by module")) in = kModule;
        else if (l.starts_with("Overall summary by") || l.starts_with("Verilog code profile")) in = kNone;
        else if (l.starts_with("time") && l.find("filename and line number") != std::string_view::npos) in = kCode;
        else if (l.empty() || l.starts_with("%")) continue;
        else if (in == kModule) {
            // "  24.42  Vtop common code"
            const std::string line(l);
            char* end = nullptr;
            const double v = std::strtod(line.c_str(), &end);
            const size_t used = static_cast<size_t>(end - line.c_str());
            if (!used) continue;
            SimProfRow r;
            r.percent = v, r.what = std::string(trimmed(l.substr(used)));
            if (r.what.starts_with("Unaccounted")) continue;
            p->by_module.push_back(std::move(r));
        } else if (in == kCode) {
            // " 4.65  0.31  0.02  2000001   Vtop  VBlock    top:12"
            const std::vector<std::string> w = words(l, 7);
            if (w.size() < 7 || !std::isdigit(static_cast<unsigned char>(w[0][0]))) continue;
            SimProfRow r;
            r.percent = std::atof(w[0].c_str());
            r.calls = std::strtoull(w[3].c_str(), nullptr, 10);
            r.type = w[5];
            r.what = w[6];
            if (r.type == "VBlock")
                if (const size_t colon = r.what.rfind(':'); colon != std::string::npos) {
                    r.module = r.what.substr(0, colon);
                    r.line = static_cast<u32>(std::strtoul(r.what.c_str() + colon + 1, nullptr, 10));
                }
            p->code.push_back(std::move(r));
        }
    }
}

void simprof_gantt(std::string_view text, SimProf* p) {
    std::string heading;
    bool sections = false, done = false;
    for (const std::string_view raw : str_lines(text)) {
        const std::string_view l = trimmed(raw);
        if (l.ends_with(":") && !l.starts_with("+")) {
            heading = std::string(l.substr(0, l.size() - 1));
            if (sections) done = true;  // (thread 0's only)
            sections = !done && l.starts_with("Section profile for thread");
            continue;
        }
        if (sections) {
            // "  91.15% |   8.48% |        2 |       1.00 |     loop nba"
            if (l.empty() || !std::isdigit(static_cast<unsigned char>(l[0]))) continue;
            std::vector<std::string_view> cells;
            size_t at = 0;
            const std::string_view whole = raw;
            for (size_t bar; (bar = whole.find('|', at)) != std::string_view::npos; at = bar + 1) cells.push_back(whole.substr(at, bar - at));
            cells.push_back(whole.substr(at));
            if (cells.size() < 5) continue;
            SimProfRow r;
            r.percent = std::atof(std::string(trimmed(cells[0])).c_str());
            r.calls = std::strtoull(std::string(trimmed(cells[2])).c_str(), nullptr, 10);
            const std::string_view name = cells[4];
            size_t sp = 0;
            while (sp < name.size() && name[sp] == ' ') ++sp;
            r.depth = sp > 1 ? static_cast<int>((sp - 1) / 2) : 0;
            r.what = std::string(trimmed(name));
            p->sections.push_back(std::move(r));
            continue;
        }
        // (The measured lines: what was, not what the scheduler predicted.)
        if ((heading == "Summary" || heading.ends_with("measured")) && l.find(" = ") != std::string_view::npos)
            p->summary.push_back((heading == "Summary" ? std::string() : heading + ": ") + std::string(trimmed(l.substr(0, l.find(" = ")))) + ": " + std::string(trimmed(l.substr(l.find(" = ") + 3))));
    }
}

void simprof_modules(std::string_view source, const std::string& path, std::map<std::string, std::string>* files) {
    // (Comments and strings blanked: a module they name is not declared there.)
    std::string text(source);
    for (size_t i = 0; i < text.size();) {
        size_t end = i + 1;
        if (source.substr(i).starts_with("//")) {
            end = std::min(source.find('\n', i), source.size());
        } else if (source.substr(i).starts_with("/*")) {
            const size_t close = source.find("*/", i + 2);
            end = close == std::string_view::npos ? source.size() : close + 2;
        } else if (source[i] == '"') {
            while (end < source.size() && source[end] != '"' && source[end] != '\n') end += source[end] == '\\' ? 2 : 1;
            end = std::min(end + 1, source.size());
        } else {
            ++i;
            continue;
        }
        std::fill(text.begin() + static_cast<std::ptrdiff_t>(i), text.begin() + static_cast<std::ptrdiff_t>(end), ' ');
        i = end;
    }
    for (size_t at = 0; (at = text.find("module", at)) != std::string_view::npos; at += 6) {
        if ((at > 0 && (std::isalnum(static_cast<unsigned char>(text[at - 1])) || text[at - 1] == '_' || text[at - 1] == '$')) || at + 6 >= text.size() ||
            !std::isspace(static_cast<unsigned char>(text[at + 6])))
            continue;
        size_t i = at + 6;
        while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i]))) ++i;
        for (const std::string_view kw : {"automatic ", "static "})
            if (std::string_view(text).substr(i).starts_with(kw)) i += kw.size();
        const size_t s = i;
        while (i < text.size() && (std::isalnum(static_cast<unsigned char>(text[i])) || text[i] == '_' || text[i] == '$')) ++i;
        if (i > s) files->emplace(text.substr(s, i - s), path);
    }
}

std::string simprof_markdown(const SimProf& p, const std::map<std::string, std::string>& files, const std::string& root, const std::string& name) {
    std::string md = "# Where " + name + "'s time goes\n\n";
    if (p.by_module.empty() && p.code.empty() && p.summary.empty()) return md + "The run left no profile (did it end, and was it built by Verilator?).\n";
    if (!p.by_module.empty()) {
        md += "## By module\n\nVerilator's --prof-cfuncs, gprof's samples put to the design's modules (\"common code\" is the evaluation loop Verilator writes; C++ is the runtime's and the testbench's).\n\n| Time | Module |\n|---:|---|\n";
        std::vector<SimProfRow> mods = p.by_module;
        std::ranges::stable_sort(mods, [](const SimProfRow& a, const SimProfRow& b) { return a.percent > b.percent; });
        for (const SimProfRow& r : mods) md += "| " + pct(r.percent) + " | " + r.what + " |\n";
    }
    size_t blocks = 0;
    for (const SimProfRow& r : p.code) blocks += r.type == "VBlock";
    if (blocks) {
        md += "\n## The Verilog blocks that took the most\n\n| Time | Calls | Where |\n|---:|---:|---|\n";
        size_t shown = 0;
        for (const SimProfRow& r : p.code) {
            if (r.type != "VBlock" || shown++ == 20) continue;
            std::string where = r.what;
            if (const auto it = files.find(r.module); it != files.end() && r.line) {
                const std::string rel = it->second.starts_with(root + "/") ? it->second.substr(root.size() + 1) : it->second;
                where = r.module + " ([" + rel + ":" + std::to_string(r.line) + "](" + it->second + "#L" + std::to_string(r.line) + "))";
            }
            md += "| " + pct(r.percent) + " | " + std::to_string(r.calls) + " | " + where + " |\n";
        }
    }
    if (!p.code.empty()) {
        md += "\n## The functions that took the most\n\n| Time | Kind | Function |\n|---:|---|---|\n";
        size_t shown = 0;
        for (const SimProfRow& r : p.code) {
            if (r.type == "VBlock") continue;
            if (shown++ == 10) break;
            md += "| " + pct(r.percent) + " | " + r.type + " | `" + r.what + "` |\n";
        }
    }
    if (!p.summary.empty()) {
        md += "\n## Threads\n\nVerilator's --prof-exec, as verilator_gantt reports it.\n\n";
        for (const std::string& s : p.summary) md += "- " + s + "\n";
    }
    if (!p.sections.empty()) {
        md += "\n## The evaluation loop's sections (thread 0)\n\n| Time | Entries | Section |\n|---:|---:|---|\n";
        for (const SimProfRow& r : p.sections) md += "| " + pct(r.percent) + " | " + std::to_string(r.calls) + " | " + [&] { std::string s; for (int i = 0; i < r.depth; ++i) s += "\xC2\xA0\xC2\xA0"; return s; }() + r.what + " |\n";
    }
    return md;
}

}  // namespace blit

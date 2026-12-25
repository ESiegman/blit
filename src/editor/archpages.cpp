#include "archpages.hpp"

#include <algorithm>
#include <set>

#include "finder.hpp"

namespace blit {

namespace {

std::string count(size_t n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

std::string code(const std::string& s) { return "`" + s + "`"; }

std::string list_of(const std::vector<std::string>& v, size_t most = 1000) {
    std::string out;
    for (size_t i = 0; i < v.size() && i < most; ++i) out += (i ? ", " : "") + arch_md(v[i]);
    return out + (v.size() > most ? " and " + std::to_string(v.size() - most) + " more" : "");
}

std::string names_of(const std::vector<ArchName>& v, size_t most) {
    std::string out;
    for (size_t i = 0; i < v.size() && i < most; ++i) out += (i ? ", " : "") + code(v[i].name);
    return out + (v.size() > most ? " and " + std::to_string(v.size() - most) + " more" : "");
}

std::string file_link(const std::string& root, const std::string& rel) { return "[" + arch_md(rel) + "](" + root + "/" + rel + ")"; }

}  // namespace

std::string arch_md(const std::string& s) {
    std::string out;
    for (const char c : s) {
        if (c == '|' || c == '*' || c == '_' || c == '[' || c == ']' || c == '<' || c == '`') out += '\\';
        out += c;
    }
    return out;
}

std::string arch_line_link(const std::string& root, const std::string& rel, u32 line) {
    return "[" + arch_md(rel) + ":" + std::to_string(line) + "](" + root + "/" + rel + "#L" + std::to_string(line) + ")";
}

std::string arch_rules_page(const std::string& root, const ArchLooked& k) {
    const ArchVerdict& v = k.verdict;
    const std::string rel = k.rules_path.substr(std::min(k.rules_path.size(), root.size() + 1));
    std::string md = "# The architecture's rules\n\nFrom " + file_link(root, rel) + ", checked against " + count(k.files.size(), "file", "files") + " as they are now.\n\n";
    const size_t fresh = v.fresh(), old = v.breaks.size() - fresh;
    if (v.breaks.empty()) md += "The code keeps to every rule.\n\n";
    else md += "**" + count(fresh, "break", "breaks") + (k.has_baseline ? " new" : "") + "**" + (old ? ", and " + std::to_string(old) + " the baseline already has" : "") + ".\n\n";
    if (!k.mistakes.empty()) {
        md += "## Wrong in the rules\n\n";
        for (const ArchMistake& m : k.mistakes) md += "- " + arch_line_link(root, rel, m.line) + ": " + arch_md(m.why) + "\n";
        md += "\n";
    }
    auto list = [&](const char* title, bool known) {
        std::string rows;
        size_t n = 0;
        for (const ArchBreak& b : v.breaks)
            if (b.known == known && ++n <= 500) rows += "- " + arch_line_link(root, b.dep.from, b.dep.line) + " " + code(b.dep.why) + ": " + arch_md(b.message) + (b.rule ? " (" + arch_line_link(root, rel, b.rule) + ")" : "") + "\n";
        if (n) md += "## " + std::string(title) + "\n\n" + rows + (n > 500 ? "\nand " + std::to_string(n - 500) + " more.\n" : "") + "\n";
    };
    list(k.has_baseline ? "New" : "Breaks", false);
    if (!k.rules.layers.empty()) {
        std::map<std::string, size_t> files, broken;
        for (const std::string& f : k.files)
            if (const ArchLayer* l = arch_layer_of(k.rules, f)) ++files[l->name];
        for (const ArchBreak& b : v.breaks) ++broken[b.from];
        md += "## Layers\n\n| layer | files | may use | uses now | breaks |\n|---|---:|---|---|---:|\n";
        for (size_t i = 0; i < k.rules.layers.size(); ++i) {
            const ArchLayer& l = k.rules.layers[i];
            std::vector<std::string> may = l.uses, now;
            if (!l.uses_said)
                for (size_t j = i + 1; j < k.rules.layers.size(); ++j) may.push_back(k.rules.layers[j].name);
            for (const auto& [e, ds] : v.edges)
                if (e.first == l.name) now.push_back(e.second + " (" + std::to_string(ds.size()) + ")");
            md += "| " + arch_md(l.name) + " | " + std::to_string(files[l.name]) + " | " + (may == std::vector<std::string>{"*"} ? "any" : may.empty() ? "none" : list_of(may)) + " | " + (now.empty() ? "none" : list_of(now)) + " | " +
                  std::to_string(broken[l.name]) + " |\n";
        }
        md += "\n";
    }
    list("In the baseline", true);
    if (!v.mended.empty()) {
        md += "## Mended since the baseline\n\nNothing breaks these any more; save the baseline again to leave them out.\n\n";
        for (const std::string& l : v.mended) md += "- " + arch_md(l) + "\n";
        md += "\n";
    }
    if (!v.idle.empty()) {
        md += "## Allowed, and not needed\n\n";
        for (const u32 l : v.idle) md += "- " + arch_line_link(root, rel, l) + ": nothing breaks a rule there\n";
        md += "\n";
    }
    if (!k.rules.layers.empty() && !v.unlisted.empty()) {
        md += "## In no layer\n\n" + count(v.unlisted.size(), "file is", "files are") + " in no layer, so only `[[forbid]]` holds for them.\n\n";
        for (size_t i = 0; i < v.unlisted.size() && i < 50; ++i) md += "- " + file_link(root, v.unlisted[i]) + "\n";
        if (v.unlisted.size() > 50) md += "\nand " + std::to_string(v.unlisted.size() - 50) + " more.\n";
    }
    return md;
}

std::string arch_cuts_page(const std::string& root, const std::string& what, const std::vector<ArchCycle>& modules, const std::vector<ArchCycle>& files, const ArchCutNames& names) {
    std::string md = "# What to cut to break the cycles\n\nFor each ring of " + what + " and of files that depend on each other, the fewest dependencies without which no cycle is left in it, and what each is there for.\n\n";
    auto section = [&](const std::string& of, const std::vector<ArchCycle>& cs) {
        md += "## Between " + of + "\n\n";
        if (cs.empty()) {
            md += "No cycles.\n\n";
            return;
        }
        for (size_t i = 0; i < cs.size() && i < 100; ++i) {
            const ArchCycle& c = cs[i];
            size_t lines = 0;
            for (const ArchCut& x : c.cuts) lines += x.deps.size();
            md += "### " + (c.members.size() <= 4 ? list_of(c.members) : std::to_string(c.members.size()) + " " + of) + "\n\n";
            if (c.members.size() > 4) md += list_of(c.members, 40) + ".\n\n";
            md += "A way round: " + arch_md(arch_ring_text(c)) + ". Cut " + count(lines, "line", "lines") + (c.fewest ? ":" : " (few, though perhaps not the fewest: the ring is large):") + "\n\n";
            size_t n = 0;
            for (const ArchCut& x : c.cuts)
                for (const ArchDep& d : x.deps) {
                    if (++n > 200) continue;
                    md += "- " + arch_line_link(root, d.from, d.line) + " " + code(d.why);
                    if (const auto it = names.used.find({d.from, d.to}); it != names.used.end() && !it->second.empty()) {
                        md += ", for ";
                        for (size_t k = 0; k < it->second.size() && k < 8; ++k) md += (k ? ", " : "") + code(it->second[k]);
                        if (it->second.size() > 8) md += " and " + std::to_string(it->second.size() - 8) + " more";
                    } else if (const auto can = names.named.find(d.to); can != names.named.end() && can->second) {
                        md += ", though none of its names is used here";
                    }
                    md += "\n";
                }
            if (n > 200) md += "- and " + std::to_string(n - 200) + " more\n";
            md += "\n";
        }
        if (cs.size() > 100) md += "And " + std::to_string(cs.size() - 100) + " more.\n\n";
    };
    section(what, modules);
    section("files", files);
    return md;
}

std::string arch_shown_page(const std::string& root, const std::vector<ArchShown>& shown, const ArchRules* rules) {
    std::string md = "# What each module shows to the others\n\nBy " + std::string(rules ? "layer" : "folder") +
                     ": the files that other modules include, import, call or instance, the names in them the others use, and the names they declare that no other module does. "
                     "Read from the text: a name counts as used where a file that reaches it has the word.\n\n| module | files others use | its own | names used | names not used |\n|---|---:|---:|---:|---:|\n";
    for (const ArchShown& m : shown) {
        size_t used = 0, unused = 0;
        for (const ArchShownFile& f : m.files) used += f.used.size(), unused += f.unused.size();
        md += "| " + arch_md(m.module) + " | " + std::to_string(m.files.size()) + " | " + std::to_string(m.own) + " | " + std::to_string(used) + " | " + std::to_string(unused) + " |\n";
    }
    md += "\n";
    for (const ArchShown& m : shown) {
        const ArchLayer* l = nullptr;
        if (rules)
            for (const ArchLayer& x : rules->layers)
                if (x.name == m.module) l = &x;
        if (m.files.empty()) continue;
        md += "## " + arch_md(m.module) + "\n\n";
        for (const ArchShownFile& f : m.files) {
            md += "- " + file_link(root, f.path) + ", used by " + count(f.users.size(), "file", "files") + " of " + list_of(f.modules, 8);
            if (l && !l->shows.empty() && std::ranges::none_of(l->shows, [&](const std::string& g) { return Finder::glob(g, f.path); })) md += " (**not public**)";
            if (!f.used.empty()) md += "\n  - used: " + names_of(f.used, 40);
            if (!f.unused.empty()) md += "\n  - only its own: " + names_of(f.unused, 40);
            md += "\n";
        }
        md += "\n";
    }
    return md;
}

}  // namespace blit

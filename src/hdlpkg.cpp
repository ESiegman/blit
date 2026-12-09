// (hdlpkg.hpp)
#include "hdlpkg.hpp"

#include <algorithm>
#include <cctype>
#include <functional>
#include <set>

#include "json.hpp"
#include "svregress.hpp"

namespace blit {

namespace {

size_t indent_of(std::string_view l) {
    size_t n = 0;
    while (n < l.size() && l[n] == ' ') ++n;
    return n;
}

bool blank(std::string_view l) {
    const size_t i = l.find_first_not_of(" \t\r");
    return i == std::string_view::npos || l[i] == '#';
}

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

std::string key_of(std::string_view l) {
    l = trim(l);
    const size_t colon = l.find(':');
    return colon == std::string_view::npos ? std::string() : std::string(trim(l.substr(0, colon)));
}

// The VLNV's name without its version: "vendor:lib:name" of "vendor:lib:name:1.0".
std::string vln(std::string_view vlnv) {
    while (!vlnv.empty() && (vlnv.front() == '>' || vlnv.front() == '<' || vlnv.front() == '=' || vlnv.front() == '^' || vlnv.front() == '~' || vlnv.front() == ' ')) vlnv.remove_prefix(1);
    const size_t c1 = vlnv.find(':'), c2 = c1 == std::string_view::npos ? c1 : vlnv.find(':', c1 + 1), c3 = c2 == std::string_view::npos ? c2 : vlnv.find(':', c2 + 1);
    return std::string(c3 == std::string_view::npos ? vlnv : vlnv.substr(0, c3));
}

std::string dir_of(const std::string& p) {
    const size_t slash = p.rfind('/');
    return slash == std::string::npos ? std::string(".") : p.substr(0, slash);
}

std::string joined(const std::string& dir, const std::string& rel) {
    if (rel.starts_with("/")) return rel;
    std::string r = rel;
    while (r.starts_with("./")) r.erase(0, 2);
    return dir + "/" + r;
}

void add(std::vector<std::string>* v, const std::string& s) {
    if (!s.empty() && std::ranges::find(*v, s) == v->end()) v->push_back(s);
}

std::string scalar(const json::Value v) {
    if (v.is_string()) return std::string(v.str());
    if (v.is_number()) {
        const double d = v.number();
        return d == static_cast<double>(static_cast<i64>(d)) ? std::to_string(static_cast<i64>(d)) : std::to_string(d);
    }
    if (v.type() == json::Type::Bool) return v.boolean() ? "1" : "0";
    return {};
}

}  // namespace

std::string yaml_expand_anchors(std::string_view yaml) {
    std::vector<std::string> lines;
    for (size_t at = 0; at <= yaml.size();) {
        size_t nl = yaml.find('\n', at);
        if (nl == std::string_view::npos) nl = yaml.size();
        lines.emplace_back(yaml.substr(at, nl - at));
        at = nl + 1;
    }
    // An anchored mapping: its lines under it, by its name.
    std::map<std::string, std::vector<std::string>> anchors;
    for (size_t i = 0; i < lines.size(); ++i) {
        std::string& l = lines[i];
        const size_t amp = l.find(": &");
        if (amp == std::string::npos || blank(l)) continue;
        const std::string name(trim(std::string_view(l).substr(amp + 3)));
        if (name.empty() || name.find(' ') != std::string::npos) continue;
        const size_t in = indent_of(l);
        l = l.substr(0, amp + 1);
        std::vector<std::string> body;
        for (size_t k = i + 1; k < lines.size() && (blank(lines[k]) || indent_of(lines[k]) > in); ++k)
            if (!blank(lines[k])) body.push_back(lines[k]);
        anchors[name] = std::move(body);
    }
    std::string out;
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string& l = lines[i];
        const std::string_view t = trim(l);
        if (!t.starts_with("<<: *")) {
            out += l + "\n";
            continue;
        }
        const auto it = anchors.find(std::string(trim(t.substr(5))));
        if (it == anchors.end() || it->second.empty()) continue;
        const size_t in = indent_of(l);
        // (The mapping's own keys win: the anchor's are left out where it says them.)
        std::set<std::string> own;
        for (size_t k = i + 1; k < lines.size() && (blank(lines[k]) || indent_of(lines[k]) >= in); ++k)
            if (!blank(lines[k]) && indent_of(lines[k]) == in) own.insert(key_of(lines[k]));
        for (size_t k = i; k-- > 0 && (blank(lines[k]) || indent_of(lines[k]) >= in);)
            if (!blank(lines[k]) && indent_of(lines[k]) == in) own.insert(key_of(lines[k]));
        const size_t base = indent_of(it->second.front());
        bool skipping = false;
        for (const std::string& b : it->second) {
            const size_t bi = indent_of(b);
            if (bi == base) skipping = own.contains(key_of(b));
            if (!skipping) out += std::string(in, ' ') + b.substr(std::min(base, b.size())) + "\n";
        }
    }
    if (!out.empty()) out.pop_back();
    return out;
}

bool fusesoc_read(std::string_view text, const std::string& path, HdlCore* out, std::string* why) {
    std::string json;
    if (!yaml_json(yaml_expand_anchors(text), &json, why)) return false;
    json::Doc doc;
    if (!doc.parse(json) || !doc.root().is_object()) return *why = "not a YAML mapping", false;
    const json::Value r = doc.root();
    HdlCore c;
    c.kind = "FuseSoC", c.path = path, c.dir = dir_of(path);
    c.name = std::string(r["name"].str());
    c.description = std::string(r["description"].str());
    if (c.name.empty()) return *why = "no name: (a CAPI2 core's VLNV)", false;
    for (const json::Value fs : r["filesets"]) {
        HdlFileset f;
        f.name = std::string(fs.key());
        f.file_type = std::string(fs["file_type"].str());
        for (const json::Value e : fs["files"]) {
            if (e.is_string()) {
                f.files.emplace_back(e.str());
                continue;
            }
            // ({path: {is_include_file: true, file_type: ...}})
            for (const json::Value m : e) {
                const std::string p(m.key());
                if (m["is_include_file"].boolean()) add(&f.incdirs, dir_of(p) == "." ? std::string(".") : dir_of(p));
                else f.files.push_back(p);
            }
        }
        for (const json::Value d : fs["depend"]) {
            f.depend.emplace_back(d.str());
            add(&c.depends, std::string(d.str()));
        }
        c.filesets.push_back(std::move(f));
    }
    for (const json::Value tv : r["targets"]) {
        HdlTarget t;
        t.name = std::string(tv.key());
        t.toplevel = std::string(tv["toplevel"].str());
        if (tv["toplevel"].is_array())
            for (const json::Value x : tv["toplevel"])
                if (t.toplevel.empty()) t.toplevel = std::string(x.str());
        t.tool = std::string(tv["default_tool"].str());
        t.description = std::string(tv["description"].str());
        for (const json::Value f : tv["filesets"]) t.filesets.emplace_back(f.str());
        c.targets.push_back(std::move(t));
    }
    *out = std::move(c);
    return true;
}

bool bender_read(std::string_view text, const std::string& path, HdlCore* out, std::string* why) {
    std::string json;
    if (!yaml_json(yaml_expand_anchors(text), &json, why)) return false;
    json::Doc doc;
    if (!doc.parse(json) || !doc.root().is_object()) return *why = "not a YAML mapping", false;
    const json::Value r = doc.root();
    HdlCore c;
    c.kind = "Bender", c.path = path, c.dir = dir_of(path);
    c.name = std::string(r["package"]["name"].str());
    if (c.name.empty()) return *why = "no package: name:", false;
    for (const json::Value d : r["dependencies"]) add(&c.depends, std::string(d.key()));
    for (const json::Value d : r["export_include_dirs"]) add(&c.export_incdirs, std::string(d.str()));
    // The sources: files, and groups of them (with their own include
    // folders, defines and target), groups within groups.
    std::set<std::string> targets;
    std::function<void(const json::Value, const std::string&, const std::vector<std::string>&, const std::vector<std::string>&)> walk =
        [&](const json::Value list, const std::string& target, const std::vector<std::string>& inc, const std::vector<std::string>& defs) {
            HdlFileset plain;
            plain.name = "sources[" + std::to_string(c.filesets.size()) + "]", plain.target = target, plain.incdirs = inc, plain.defines = defs;
            auto flush = [&] {
                if (!plain.files.empty()) c.filesets.push_back(plain);
                plain.files.clear();
                plain.name = "sources[" + std::to_string(c.filesets.size()) + "]";
            };
            for (const json::Value e : list) {
                if (e.is_string()) {
                    plain.files.emplace_back(e.str());
                    continue;
                }
                if (!e.is_object()) continue;
                flush();
                std::string t(e["target"].str());
                if (!t.empty()) {
                    // (The plain names it uses, as targets to offer.)
                    std::string word;
                    for (const char ch : t + ",") {
                        if (std::isalnum(static_cast<unsigned char>(ch)) || ch == '_' || ch == '-') word += ch;
                        else {
                            if (!word.empty() && word != "any" && word != "all" && word != "not") targets.insert(word);
                            word.clear();
                        }
                    }
                }
                if (!target.empty()) t = t.empty() ? target : "all(" + target + ", " + t + ")";
                std::vector<std::string> in2 = inc, d2 = defs;
                for (const json::Value i : e["include_dirs"]) add(&in2, std::string(i.str()));
                for (const json::Value d : e["defines"]) {
                    const std::string v = scalar(d);
                    d2.push_back(std::string(d.key()) + (d.type() == json::Type::Null || v.empty() ? "" : "=" + v));
                }
                walk(e["files"], t, in2, d2);
            }
            flush();
        };
    walk(r["sources"], {}, {}, {});
    for (const std::string& t : targets) {
        HdlTarget ht;
        ht.name = t;
        c.targets.push_back(std::move(ht));
    }
    *out = std::move(c);
    return true;
}

bool fusesoc_use(std::string_view entry, std::string_view target, std::string_view tool, std::string* name) {
    entry = trim(entry);
    const size_t q = entry.find('?');
    if (q == std::string_view::npos) return *name = std::string(entry), true;
    std::string_view flag = trim(entry.substr(0, q)), rest = trim(entry.substr(q + 1));
    if (rest.starts_with('(') && rest.ends_with(')')) rest = trim(rest.substr(1, rest.size() - 2));
    *name = std::string(rest);
    const bool negate = flag.starts_with('!');
    if (negate) flag.remove_prefix(1);
    const bool on = flag == "tool_" + std::string(tool) || flag == "target_" + std::string(target) || flag == "tool" || flag == "target";
    return on != negate;
}

bool bender_target(std::string_view expr, const std::vector<std::string>& targets) {
    expr = trim(expr);
    if (expr.empty() || expr == "*") return true;
    auto args = [](std::string_view inner) {
        std::vector<std::string_view> out;
        int depth = 0;
        size_t start = 0;
        for (size_t i = 0; i < inner.size(); ++i) {
            if (inner[i] == '(') ++depth;
            else if (inner[i] == ')') --depth;
            else if (inner[i] == ',' && depth == 0) out.push_back(inner.substr(start, i - start)), start = i + 1;
        }
        out.push_back(inner.substr(start));
        return out;
    };
    for (const std::string_view op : {"any(", "all(", "not("})
        if (expr.starts_with(op) && expr.ends_with(')')) {
            const std::vector<std::string_view> a = args(expr.substr(4, expr.size() - 5));
            if (op == "not(") return !bender_target(a.front(), targets);
            const bool any = op == "any(";
            for (const std::string_view x : a)
                if (bender_target(x, targets) == any) return any;
            return !any;
        }
    return std::ranges::find(targets, std::string(expr)) != targets.end();
}

HdlFiles hdl_core_files(const std::vector<HdlCore>& cores, size_t which, const std::string& target, const std::string& tool) {
    HdlFiles out;
    std::set<size_t> done;
    std::function<void(size_t, bool)> visit = [&](size_t i, bool top) {
        if (!done.insert(i).second) return;
        const HdlCore& c = cores[i];
        std::vector<const HdlFileset*> sets;
        if (c.kind == "FuseSoC") {
            // A dependency's files are its default target's, the core's own its target's.
            const std::string want = top ? target : std::string("default");
            const HdlTarget* t = nullptr;
            for (const HdlTarget& x : c.targets)
                if (x.name == want) t = &x;
            if (!t)
                for (const HdlTarget& x : c.targets)
                    if (x.name == "default") t = &x;
            if (t)
                for (const std::string& e : t->filesets) {
                    std::string name;
                    if (!fusesoc_use(e, top ? target : "default", tool, &name)) continue;
                    for (const HdlFileset& f : c.filesets)
                        if (f.name == name) sets.push_back(&f);
                }
        } else {
            const std::vector<std::string> ts = target.empty() ? std::vector<std::string>{} : std::vector<std::string>{target};
            for (const HdlFileset& f : c.filesets)
                if (bender_target(f.target, ts)) sets.push_back(&f);
        }
        // Its dependencies first (those of the filesets taken: FuseSoC's; all of them: Bender's).
        std::vector<std::string> deps;
        if (c.kind == "FuseSoC")
            for (const HdlFileset* f : sets)
                for (const std::string& d : f->depend) add(&deps, d);
        else deps = c.depends;
        for (const std::string& d : deps) {
            size_t found = cores.size();
            for (size_t k = 0; k < cores.size(); ++k)
                if (cores[k].kind == c.kind && (c.kind == "FuseSoC" ? vln(cores[k].name) == vln(d) : cores[k].name == d)) found = k;
            if (found == cores.size()) add(&out.missing, d);
            else visit(found, false);
        }
        for (const std::string& i2 : c.export_incdirs) add(&out.incdirs, joined(c.dir, i2));
        for (const HdlFileset* f : sets) {
            for (const std::string& i2 : f->incdirs) add(&out.incdirs, joined(c.dir, i2));
            for (const std::string& d : f->defines) add(&out.defines, d);
            for (const std::string& file : f->files) add(&out.files, joined(c.dir, file));
        }
        out.cores.push_back(c.name);
    };
    if (which < cores.size()) visit(which, true);
    return out;
}

std::string hdl_flist(const HdlFiles& f) {
    std::string s;
    for (const std::string& i : f.incdirs) s += "+incdir+" + i + "\n";
    for (const std::string& d : f.defines) s += "+define+" + d + "\n";
    for (const std::string& file : f.files) s += file + "\n";
    return s;
}

std::string hdl_cores_markdown(const std::vector<HdlCore>& cores, const std::string& root) {
    std::string md = "# HDL cores\n\n";
    if (cores.empty()) return md + "No FuseSoC core (.core) or Bender package (Bender.yml) in the project.\n";
    auto rel = [&](const std::string& p) { return p.starts_with(root + "/") ? p.substr(root.size() + 1) : p; };
    for (size_t i = 0; i < cores.size(); ++i) {
        const HdlCore& c = cores[i];
        md += "## " + c.name + " (" + c.kind + ")\n\n[" + rel(c.path) + "](" + c.path + ")" + (c.description.empty() ? "" : ": " + c.description) + "\n\n";
        if (!c.depends.empty()) {
            md += "Depends on:";
            for (const std::string& d : c.depends) {
                const bool here = std::ranges::any_of(cores, [&](const HdlCore& o) { return o.kind == c.kind && (c.kind == "FuseSoC" ? vln(o.name) == vln(d) : o.name == d); });
                md += " " + d + (here ? "" : " (not in the project: " + std::string(c.kind == "FuseSoC" ? "fusesoc library add" : "bender checkout") + ")") + ",";
            }
            md.back() = '.';
            md += "\n\n";
        }
        if (!c.targets.empty()) {
            md += c.kind == "FuseSoC" ? "| Target | Top level | Tool | Filesets |\n|---|---|---|---|\n" : "Targets its sources name: ";
            for (const HdlTarget& t : c.targets) {
                if (c.kind == "Bender") {
                    md += t.name + (&t == &c.targets.back() ? ".\n\n" : ", ");
                    continue;
                }
                std::string fs;
                for (const std::string& f : t.filesets) fs += (fs.empty() ? "" : ", ") + f;
                md += "| " + t.name + " | " + (t.toplevel.empty() ? "\xE2\x80\x94" : t.toplevel) + " | " + (t.tool.empty() ? "\xE2\x80\x94" : t.tool) + " | " + fs + " |\n";
            }
            if (c.kind == "FuseSoC") md += "\n";
        }
        size_t files = 0;
        for (const HdlFileset& f : c.filesets) files += f.files.size();
        md += std::to_string(c.filesets.size()) + (c.kind == "FuseSoC" ? " filesets" : " source groups") + ", " + std::to_string(files) + (files == 1 ? " file" : " files") + ".\n\n";
    }
    return md;
}

}  // namespace blit

#include "compdefsask.hpp"

#include <algorithm>
#include <set>
#include <sys/stat.h>

#include "fsio.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u64 kMostText = 1u << 30;     // a generated file's
constexpr size_t kMostEntries = 4;      // entries of one name whose code is looked for
constexpr size_t kMostRows = 200;       // definitions of one name
constexpr std::string_view kFrom = " From ";  // an expansion's first line: "// From /llvm/lib/Target/RISCV/RISCVInstrInfo.td:786"

std::string_view line_at(std::string_view text, u32 line) {
    size_t at = 0;
    for (u32 i = 0; i < line; ++i) {
        const size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) return {};
        at = nl + 1;
    }
    return text.substr(at, text.find('\n', at) - at);
}

std::string where_of(std::string_view path, u32 line) { return std::string(path_base(path)) + ":" + std::to_string(line + 1); }

// Its files, the one asked from as it is now; of an expansion, those of what
// it is from (*from: that file).
DefIndex index_of(const DefAsk& a, std::string* from, std::stop_token stop) {
    *from = def_expanded_from(*a.format, a.text);
    std::map<std::string, std::string> open = a.open;
    if (from->empty()) *from = a.path, open[a.path] = a.text;
    return def_index(*a.format, *from, open, {}, stop);
}

// Whether a definition file, as it is now, was written before what was
// generated from it: only then do the lines written there still fit.
bool built_from(const DefFile& f, const std::string& generated) {
    struct stat a, b;
    if (::stat(f.path.c_str(), &a) != 0 || ::stat(generated.c_str(), &b) != 0) return false;
#ifdef __APPLE__
    const timespec at = a.st_mtimespec, bt = b.st_mtimespec;
#else
    const timespec at = a.st_mtim, bt = b.st_mtim;
#endif
    if (at.tv_sec > bt.tv_sec || (at.tv_sec == bt.tv_sec && at.tv_nsec > bt.tv_nsec)) return false;
    std::string saved;
    return fs_read(f.path, &saved, kMostText) && saved == f.text;
}

const DefFile* file_of(const DefIndex& x, std::string_view path) {
    for (const DefFile& f : x.files)
        if (f.path == path) return &f;
    return nullptr;
}

DefRow row_of(const DefIndex& x, DefIndex::Ref r) {
    const CompilerDef& d = x.at(r);
    const DefFile& f = x.files[r.file];
    DefRow row{f.path, d.line, 0, d.name.empty() ? d.kind : d.kind + " " + d.name, where_of(f.path, d.line)};
    if (d.part && !d.inside.empty()) row.text += " in " + d.inside;
    // (On its name; one written over lines, on the line its name is on.)
    if (d.name_at >= d.start && d.name_at < f.text.size()) {
        const std::string_view before = std::string_view(f.text).substr(d.start, d.name_at - d.start);
        row.line += static_cast<u32>(std::ranges::count(before, '\n'));
        const size_t nl = f.text.rfind('\n', d.name_at ? d.name_at - 1 : 0);
        row.col = static_cast<u32>(d.name_at - (nl == std::string::npos || nl >= d.name_at ? 0 : nl + 1));
    }
    return row;
}

// The entries meant at a place of a definition file: those the word there
// names (or comes to), else the one it is in.
std::vector<DefIndex::Ref> entries_at(const DefFormat& f, const DefIndex& x, const std::string& path, u32 line, const std::string& word) {
    const CompilerDef* in = x.around(path, line);
    std::vector<DefIndex::Ref> out;
    if (in && !in->name.empty() && !word.empty() && in->name.find(word) != std::string::npos && line < in->line + 2) {
        // (on its own name, "add<mode>3")
    } else {
        for (const DefIndex::Ref r : def_find(f, x, word))
            if ((!x.at(r).part || x.at(r).kind == "constant") && (&x.at(r) == in || (f.made && !f.made(x, r, 1).empty()))) out.push_back(r);
    }
    if (!out.empty() || !in) return out;
    for (u32 i = 0; i < x.files.size(); ++i)
        for (u32 k = 0; k < x.files[i].defs.size(); ++k)
            if (&x.files[i].defs[k] == in) out.push_back({i, k});
    return out;
}

// The file a place written in generated code names.
std::string place_file(const DefIndex& x, const DefPlace& p, const std::string& from) {
    for (const DefFile& f : x.files)
        if (def_same_file(p.path, from, f.path)) return f.path;
    const std::string there = p.path.starts_with('/') ? p.path : parent_of(from) + "/" + p.path;
    return fs_kind(there) == 1 ? def_real(there) : std::string();
}

DefRow place_row(const DefIndex& x, const std::string& path, u32 line) {
    const CompilerDef* d = x.around(path, line);
    return {path, line, 0, d ? def_title(*d) : std::string(path_base(path)), where_of(path, line)};
}

}  // namespace

std::string def_expanded_from(const DefFormat& f, std::string_view text) {
    const std::string_view first = text.substr(0, text.find('\n'));
    const size_t colon = first.rfind(':');
    const std::string lead = std::string(f.comment) + std::string(kFrom);
    if (!first.starts_with(lead) || colon == std::string_view::npos || colon <= lead.size()) return {};
    return std::string(first.substr(lead.size(), colon - lead.size()));
}

DefAnswer def_generated_code(const DefAsk& a, size_t most, std::stop_token stop) {
    const DefFormat& f = *a.format;
    DefAnswer out;
    std::string from;
    const DefIndex x = index_of(a, &from, stop);
    const std::string word = def_word(line_at(a.text, a.line), a.col);
    std::vector<GeneratedAsk> asks;
    if (from != a.path) {  // (an expansion: the copy the cursor is in, by its names)
        DefIndex own;
        own.files.push_back({a.path, a.text, {}, {}});
        f.read(&own.files[0]);
        own.done();
        const CompilerDef* in = own.around(a.path, a.line);
        for (u32 k = 0; k < own.files[0].defs.size(); ++k)
            if (&own.files[0].defs[k] == in) {
                out.title = def_title(*in);
                asks.push_back(generated_ask(f, own, {0, k}));
            }
    }
    if (asks.empty())
        for (const DefIndex::Ref r : entries_at(f, x, from, from == a.path ? a.line : 0, word)) {
            if (asks.size() == kMostEntries) break;
            if (asks.empty()) out.title = def_title(x.at(r));
            asks.push_back(generated_ask(f, x, r));
        }
    if (asks.empty()) return out.problem = "No definition here: put the cursor in one, or on its name", out;

    const std::vector<std::string> builds = def_builds(f, from, a.builds);
    if (builds.empty())
        return out.problem = "No build of " + std::string(path_base(parent_of(from))) + "'s compiler found beside its source: name its folder in compiler.builds (Settings)", out;
    std::set<std::pair<std::string, u32>> seen;
    size_t files = 0;
    std::vector<GeneratedHit> placed, named;
    for (const std::string& b : builds) {
        size_t own = 0;
        for (const std::string& p : def_generated(f, b, from, &own)) {
            if (stop.stop_requested()) return out;
            std::string text;
            if (!fs_read(p, &text, kMostText)) continue;
            ++files;
            for (GeneratedAsk ask : asks) {
                // (Its lines have moved since: found by its names, if it has any.)
                const DefFile* source = file_of(x, ask.path);
                if (source && !built_from(*source, p)) {
                    out.note = std::string(path_base(ask.path)) + " has changed since the compiler was built";
                    if (!ask.names.empty() || !ask.patterns.empty()) ask.line = 1, ask.last = 0;
                }
                std::vector<GeneratedHit> hits;
                generated_scan(f, ask, p, text, most, &hits);
                for (GeneratedHit& h : hits)
                    if (seen.emplace(h.path, h.line).second) (h.placed ? placed : named).push_back(std::move(h));
            }
        }
    }
    // (Those the generator says are from it, then those found by name.)
    // Each is shown with its file's name; where two have the same one (two
    // builds, a bootstrap's stages), with its folders from the build's.
    std::map<std::string, std::set<std::string>, std::less<>> named_so;
    for (const std::vector<GeneratedHit>* hits : {&placed, &named})
        for (const GeneratedHit& h : *hits) named_so[std::string(path_base(h.path))].insert(h.path);
    for (std::vector<GeneratedHit>* hits : {&placed, &named})
        for (GeneratedHit& h : *hits) {
            if (out.rows.size() == most) {
                ++out.more;
                continue;
            }
            std::string where(path_base(h.path));
            if (named_so[where].size() > 1)
                for (const std::string& b : builds)
                    if (h.path.starts_with(b + "/")) {
                        where = h.path.substr(builds.size() > 1 ? parent_of(b).size() + 1 : b.size() + 1);
                        break;
                    }
            std::string text;  // (what lines it up in columns, one space)
            for (const char c : h.text)
                if (const bool space = c == ' ' || c == '\t'; !space) text += c;
                else if (!text.ends_with(' ')) text += ' ';
            out.rows.push_back({h.path, h.line, h.col, std::move(text), where + ":" + std::to_string(h.line + 1)});
        }
    if (!out.rows.empty()) return out;
    const std::string dir = builds.size() == 1 ? builds[0] : std::to_string(builds.size()) + " builds";
    if (!out.note.empty()) out.note = ": " + out.note;
    out.problem = files ? "Nothing generated from " + out.title + " in " + dir + " (" + std::to_string(files) + (files == 1 ? " file" : " files") + " read)" + out.note
                        : "No generated code in " + dir + " yet: build the compiler first";
    return out;
}

DefAnswer def_source(const DefAsk& a, std::stop_token stop) {
    const DefFormat& f = *a.format;
    DefAnswer out;
    const std::string source = f.source_of(a.path, a.text);
    if (source.empty()) return out.problem = "Cannot tell what " + std::string(path_base(a.path)) + " was generated from: its build does not say where its source is", out;
    const DefIndex x = def_index(f, source, a.open, {}, stop);
    const std::string_view line = line_at(a.text, a.line);
    const std::string word = def_word(line, a.col);

    auto by_name = [&](std::string_view w, bool sure) {
        const std::string_view name = generated_name(f, w);
        if (name.empty()) return false;
        for (const std::string_view n : {name, w}) {
            for (const DefIndex::Ref r : def_find(f, x, n, sure))  // (only what code is generated from: no class, iterator or field)
                if ((x.at(r).part ? x.at(r).kind == "constant" : f.made && !f.made(x, r, 1).empty()) && out.rows.size() < kMostRows) out.rows.push_back(row_of(x, r));
            if (!out.rows.empty()) break;
        }
        if (!out.rows.empty()) out.title = std::string(w);
        return !out.rows.empty();
    };
    // The name at the cursor; the place written on its line, or above it;
    // the line's other names; then what the name may be of.
    if (by_name(word, true)) return out;
    const size_t start = static_cast<size_t>(line.data() - a.text.data());
    const std::vector<DefPlace> places = generated_places(f, a.text);
    const DefPlace* at = nullptr;
    for (const DefPlace& p : places) {
        if (line.data() == nullptr || p.at >= start + line.size()) break;
        if (f.place_above || p.at >= start) at = &p;
    }
    if (at)
        if (const std::string p = place_file(x, *at, a.path); !p.empty()) {
            out.rows.push_back(place_row(x, p, at->line));
            out.title = out.rows[0].text;
            if (const DefFile* s = file_of(x, p); s && !built_from(*s, a.path)) out.note = std::string(path_base(p)) + " has changed since the compiler was built: its lines may have moved";
            return out;
        }
    for (size_t i = 0; i < line.size();) {
        const std::string w = def_word(line, i);
        if (w.size() > 1 && w != word && by_name(w, true)) return out;
        i += w.size() + 1;
    }
    if (by_name(word, false)) return out;
    out.problem = "No definition of " + (word.empty() ? "what is on this line" : word) + " in the files that go with " + std::string(path_base(source));
    return out;
}

DefAnswer def_definition(const DefAsk& a, std::stop_token stop) {
    const DefFormat& f = *a.format;
    DefAnswer out;
    std::string from;
    const DefIndex x = index_of(a, &from, stop);
    const std::string_view line = line_at(a.text, a.line);
    const std::string word = out.title = def_word(line, a.col);
    // (An include: the file.)
    for (const DefFile& file : x.files) {
        if (file.path != a.path || line.find("include") == std::string_view::npos) continue;
        for (const std::string& inc : file.includes)
            if (line.find("\"" + inc + "\"") != std::string_view::npos)
                for (const DefFile& to : x.files)
                    if (to.path.ends_with("/" + std::string(path_base(inc))) && (to.path.ends_with("/" + inc) || inc.starts_with("..")))
                        return out.title = inc, out.rows.push_back({to.path, 0, 0, inc, where_of(to.path, 0)}), out;
    }
    if (word.empty()) return out.problem = "No name at the cursor", out;
    bool here = false;
    for (const DefIndex::Ref r : def_find(f, x, word)) {
        DefRow row = row_of(x, r);
        if (row.path == a.path && row.line == a.line && x.at(r).name == word) here = true;
        else if (out.rows.size() < kMostRows) out.rows.push_back(std::move(row));
    }
    // (This file's first.)
    std::ranges::stable_partition(out.rows, [&](const DefRow& r) { return r.path == from; });
    if (!out.rows.empty()) return out;
    if (from != a.path)  // (an expansion says where each thing in it is from)
        for (const DefPlace& p : generated_places(f, line))
            if (const std::string file = place_file(x, p, from); !file.empty()) return out.rows.push_back(place_row(x, file, p.line)), out;
    out.problem = here ? word + " is defined here" : "No definition of " + word + " in the files that go with " + std::string(path_base(from));
    return out;
}

DefAnswer def_entries(const DefAsk& a, std::stop_token stop) {
    DefAnswer out;
    std::string from = a.format->source_of && def_generated_by(a.path, a.text) == a.format ? a.format->source_of(a.path, a.text) : std::string();
    const DefIndex x = from.empty() ? index_of(a, &from, stop) : def_index(*a.format, from, a.open, {}, stop);
    for (u32 i = 0; i < x.files.size(); ++i)
        for (u32 k = 0; k < x.files[i].defs.size(); ++k)
            if (const CompilerDef& d = x.files[i].defs[k]; !d.part && !d.name.empty()) out.rows.push_back(row_of(x, {i, k}));
    out.title = std::string(path_base(from));
    if (out.rows.empty()) out.problem = "No definitions in " + out.title;
    return out;
}

DefExpansion def_expansion(const DefAsk& a, size_t most, std::stop_token stop) {
    const DefFormat& f = *a.format;
    DefExpansion out;
    std::string from;
    const DefIndex x = index_of(a, &from, stop);
    const std::vector<DefIndex::Ref> refs = entries_at(f, x, from, from == a.path ? a.line : 0, def_word(line_at(a.text, a.line), a.col));
    if (refs.empty()) return out.problem = "No definition here: put the cursor in one, or on its name", out;
    const DefIndex::Ref r = refs[0];
    const CompilerDef& d = x.at(r);
    const std::string& file = x.files[r.file].path;
    std::string body, by;
    size_t count = 0;
    if (f.expand) {
        body = f.expand(x, r, most, &count);
        by = count == 1 ? "1 copy" : std::to_string(count) + " copies";
    } else if (f.tool) {
        const std::string tool = def_tool_find(*f.tool, def_builds(f, file, a.builds));
        if (tool.empty()) return out.missing = f.tool->names[0], out.problem = f.tool->install, out;
        const std::string root = def_root(x, file);
        std::vector<std::string> argv = f.tool->args(root, x.include_dirs);
        argv.insert(argv.begin(), tool);
        const std::unique_ptr<DefRecords> kept = f.records(x, r, most);
        std::string why;
        if (!def_tool_run(argv, parent_of(root), kept.get(), &why)) return out.problem = std::string(path_base(tool)) + " on " + std::string(path_base(root)) + ": " + why, out;
        body = kept->text();
        count = kept->count;
        by = std::to_string(count) + (count == 1 ? " record" : " records") + " of " + std::string(path_base(root));
        if (!count) return out.problem = std::string(path_base(tool)) + " makes no record of " + def_title(d) + " from " + std::string(path_base(root)), out;
    }
    if (count > most) by += ", the first " + std::to_string(most) + " here";
    out.title = def_title(d) + ": " + by;
    const std::string lead(f.comment);
    out.text = lead + std::string(kFrom) + file + ":" + std::to_string(d.line + 1) + "\n" + lead + " " + def_title(d) + ": " + by + "\n\n" + body;
    const std::string_view base = path_base(file);
    for (const char c : d.name.empty() ? std::string(base.substr(0, base.rfind('.'))) + "-" + std::to_string(d.line + 1) : d.name)
        out.name += std::string_view("/\\:*?\"<>| \x01\x02").find(c) == std::string_view::npos ? c : '_';
    out.name = out.name.substr(0, 100) + std::string(f.ending);
    return out;
}

}  // namespace blit

// C and C++ at the cursor and in the build's problems, with the file's own
// compile command (from the compile_commands.json clangd reads, the active
// CMake configuration's first):
//
//   - "Compile this file": the file alone, with its real flags, in the
//     output terminal, its problems read as a build's (a header: through a
//     source that includes it); "Show this file's compile command".
//   - A header's context: which source a header is read with. Chosen from
//     the sources that include it and kept per project; clangd is told at
//     once (workspace/didChangeConfiguration's compilationDatabaseChanges,
//     clangd's own) and at each start (its initializationOptions).
//   - Define sets (.blit/defines.json): named sets of -D flags laid over
//     every command clangd is given (a copy of the database in blit's
//     cache), so that what #if leaves out is dimmed as that set has it.
//   - A macro at the cursor expanded a step at a time (its definitions as
//     the preprocessor has them there, -dM) and whole (-E), in a box.
//   - The layout of the struct at the cursor (Clang's
//     -fdump-record-layouts): each field's offset and size, and the holes.
//   - The include graph: who includes a file (and how many translation
//     units a change to it rebuilds), and a file's include tree, from an
//     index of #include lines made on a worker.
//   - The build's problems: an overload's candidates as a table, the
//     compiler's own fixes made with a key, the output's line it was said on.
//   - Includes through clangd: the missing one added, the unused removed.
//   - Rename with every edit shown (a results tab: dd drops one), and the
//     refactorings the server offers, by name.
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <set>

#include "appclang.hpp"
#include "builds.hpp"
#include "buildscan.hpp"
#include "doc.hpp"
#include "strutil.hpp"
#include "lsp.hpp"
#include "scripthooks.hpp"
#include "asm.hpp"
#include "build.hpp"
#include "cmakeproj.hpp"
#include "cxxtext.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "loosefile.hpp"
#include "remote.hpp"
#include "table.hpp"
#include "termtabs.hpp"

namespace blit {

std::string compile_database_path(const std::string& file, const std::string& root);  // (appasm.cpp)

// The include index: each file's #include lines and what each names (a
// file of the project's, or "" for one that is not: the system's), the
// translation units (the database's files), made on a worker.
struct IncludeIndex {
    std::string root, db;
    std::map<std::string, std::vector<std::pair<std::string, std::string>>> includes;  // file -> (as written, its file or "")
    std::map<std::string, std::vector<std::pair<std::string, u32>>> includers;          // file -> (who, the line it is included on, from 0)
    std::vector<std::string> units;
};

struct ClangFeature::ClangUi {
    u64 command_tab = 0, tree_tab = 0;
    std::shared_ptr<const IncludeIndex> index;
    bool indexing = false;
    std::vector<std::function<void()>> after_index;  // (what waits for it)
    std::string last_said;  // (the tests': what the last of these said, in a line)
};

namespace {

std::string ext_of(const std::string& p) {
    const size_t dot = p.find_last_of('.'), slash = p.find_last_of('/');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return {};
    std::string e = p.substr(dot + 1);
    for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return e;
}

bool header_file(const std::string& p) {
    const std::string e = ext_of(p);
    return e == "h" || e == "hh" || e == "hpp" || e == "hxx" || e == "h++" || e == "inl" || e == "ipp" || e == "tpp" || e == "cuh" || e.empty();
}

bool source_file(const std::string& p) {
    const std::string e = ext_of(p);
    return e == "c" || e == "cc" || e == "cpp" || e == "cxx" || e == "c++" || e == "m" || e == "mm" || e == "cu" || e == "hip";
}

std::string leaf(const std::string& p) { return std::string(path_base(p)); }

std::string stem(const std::string& p) {
    const std::string l = leaf(p);
    return l.substr(0, l.find_last_of('.'));
}

std::string shown(const std::string& path, const std::string& root) {
    if (!root.empty() && path.starts_with(root + "/")) return path.substr(root.size() + 1);
    return path;
}

// A file's lines from 1, read from disk (for a candidate's signature).
std::string line_of_file(const std::string& path, u32 line) {
    std::string text;
    if (!fs_read(path, &text, 16u << 20)) return {};
    size_t at = 0;
    for (u32 l = 1; l < line && at != std::string::npos; ++l) {
        at = text.find('\n', at);
        if (at != std::string::npos) ++at;
    }
    if (at == std::string::npos || at >= text.size()) return {};
    return text.substr(at, text.find('\n', at) - at);
}

// The project's index of #include lines (on a worker): from each file the
// database compiles (with its own include folders), and each project
// header they reach; with no database, the folder's sources with the
// folder, include/ and src/ searched.
std::shared_ptr<IncludeIndex> make_index(const std::string& root, const std::string& db, std::stop_token stop) {
    auto x = std::make_shared<IncludeIndex>();
    x->root = root;
    x->db = db;
    std::string text;
    struct Unit {
        std::string file;
        std::vector<std::string> dirs;
    };
    std::vector<Unit> todo;
    if (!db.empty() && fs_read(db, &text, 256u << 20)) {
        for (const std::string& f : compile_files(text)) {
            std::vector<std::string> words;
            std::string dir;
            if (!compile_entry(text, f, &words, &dir)) continue;
            todo.push_back({f, include_dirs(words, dir)});
            x->units.push_back(f);
        }
    } else {
        for (std::string& f : files_under(root, {".c", ".cc", ".cpp", ".cxx", ".m", ".mm", ".cu"}, 12, 20000)) {
            x->units.push_back(f);
            todo.push_back({std::move(f), {root, root + "/include", root + "/src"}});
        }
    }
    std::set<std::string> seen;
    for (size_t i = 0; i < todo.size() && i < 40000 && !stop.stop_requested(); ++i) {
        const Unit u = todo[i];
        if (!seen.insert(u.file).second) continue;
        std::string body;
        if (!fs_read(u.file, &body, 8u << 20)) continue;
        auto& mine = x->includes[u.file];
        const std::string here = parent_of(u.file);
        for (const IncludeLine& inc : include_lines(body)) {
            std::string found;
            if (!inc.angled && fs_kind(here + "/" + inc.name) == 1) found = here + "/" + inc.name;
            for (size_t k = 0; found.empty() && k < u.dirs.size(); ++k)
                if (fs_kind(u.dirs[k] + "/" + inc.name) == 1) found = u.dirs[k] + "/" + inc.name;
            if (!found.empty()) found = std::filesystem::path(full_path(found)).lexically_normal().string();  // ("sub/../h.h" as h.h)
            if (!found.empty() && !found.starts_with(root + "/")) found.clear();  // (the system's, a library's outside the project: not followed)
            mine.emplace_back(inc.name, found);
            if (found.empty()) continue;
            x->includers[found].emplace_back(u.file, inc.line);
            if (!seen.contains(found)) todo.push_back({found, u.dirs});
        }
    }
    return x;
}

// Every file that includes `file`, near or far, and the translation units among them.
void ancestors(const IncludeIndex& x, const std::string& file, std::set<std::string>* all, std::vector<std::string>* units) {
    std::vector<std::string> todo{file};
    while (!todo.empty()) {
        const std::string f = std::move(todo.back());
        todo.pop_back();
        const auto it = x.includers.find(f);
        if (it == x.includers.end()) continue;
        for (const auto& [who, line] : it->second)
            if (all->insert(who).second) todo.push_back(who);
    }
    for (const std::string& u : x.units)
        if (all->contains(u) || u == file) units->push_back(u);
}

// The define sets of .blit/defines.json: {"sets": {"name": ["-DA", ...]}}
// or the sets at its top; a set may be a string of flags.
std::vector<std::pair<std::string, std::vector<std::string>>> define_sets(const std::string& root, std::string* why) {
    std::vector<std::pair<std::string, std::vector<std::string>>> out;
    std::string text;
    if (!fs_read(root + "/.blit/defines.json", &text)) return out;
    json::Doc doc;
    if (!doc.parse(text) || !doc.root().is_object()) {
        if (why) *why = ".blit/defines.json is not JSON";
        return out;
    }
    json::Value sets = doc.root()["sets"].is_object() ? doc.root()["sets"] : doc.root();
    for (json::Value v : sets) {
        std::vector<std::string> flags;
        auto take = [&](std::string_view w) {
            std::string f(w);
            if (f.empty()) return;
            if (!f.starts_with('-')) f = "-D" + f;  // ("NDEBUG" alone is -DNDEBUG)
            flags.push_back(std::move(f));
        };
        if (v.is_array()) {
            for (json::Value f : v) take(f.str());
        } else if (v.is_string()) {
            std::string_view s = v.str();
            for (size_t at = 0; at < s.size();) {
                const size_t sp = s.find(' ', at);
                take(s.substr(at, sp == std::string_view::npos ? std::string_view::npos : sp - at));
                if (sp == std::string_view::npos) break;
                at = sp + 1;
            }
        } else {
            continue;
        }
        out.emplace_back(std::string(v.key()), std::move(flags));
    }
    return out;
}

// The header contexts kept for a project: header -> source.
std::map<std::string, std::string> header_contexts(const std::string& root) {
    std::map<std::string, std::string> out;
    const std::string kept = cmake_choice(root, "headers");
    for (size_t at = 0; at < kept.size();) {
        size_t end = kept.find('\x1e', at);
        if (end == std::string::npos) end = kept.size();
        const std::string one = kept.substr(at, end - at);
        if (const size_t sep = one.find('\x1d'); sep != std::string::npos) out[one.substr(0, sep)] = one.substr(sep + 1);
        at = end + 1;
    }
    return out;
}

void header_contexts_set(const std::string& root, const std::map<std::string, std::string>& m) {
    std::string kept;
    for (const auto& [h, src] : m) kept += (kept.empty() ? "" : "\x1e") + h + "\x1d" + src;
    cmake_choice_set(root, "headers", kept);
}

// clangd's compilationDatabaseChanges for those headers: each one's
// command made from its source's.
std::string database_changes(const std::string& root, const std::map<std::string, std::string>& contexts) {
    json::Writer w;
    w.begin_object();
    for (const auto& [header, source] : contexts) {
        const std::string db = compile_database_path(source, root);
        std::string text, dir;
        std::vector<std::string> words;
        if (db.empty() || !fs_read(db, &text, 256u << 20) || !compile_entry(text, source, &words, &dir)) continue;
        w.key(header);
        w.begin_object();
        w.key("workingDirectory").value(dir);
        w.key("compilationCommand");
        w.begin_array();
        for (const std::string& a : header_command(words, source, header)) w.value(a);
        w.end_array();
        w.end_object();
    }
    w.end_object();
    return w.out;
}

// A JSON object's text with one more member at its start ("{}" if empty).
void with_member(std::string* object, const std::string& key, const std::string& value) {
    if (object->empty()) *object = "{}";
    json::Doc doc;
    if (!doc.parse(*object) || !doc.root().is_object() || doc.root()[key].exists()) return;
    const size_t brace = object->find('{');
    std::string k;
    json::quote(k, key);
    object->insert(brace + 1, k + ":" + value + (doc.root().size() == 0 ? "" : ","));
}

}  // namespace

ClangFeature::ClangUi& ClangFeature::ui() {
    if (!clang_) clang_ = std::make_shared<ClangUi>();
    return *clang_;
}

// The command a file is compiled with: its own entry in the database, or a
// header's through its context (chosen, else a source that includes it,
// else the source of its name). `as_header`: a header's own command (as
// clangd reads it), else its source's.
bool ClangFeature::cpp_command(const std::string& file, CppCommand* out, std::string* why, bool as_header) {
    const std::string root = workspace_.build_root();
    const std::string db = compile_database_path(file, root);
    if (db.empty()) {
        *why = "No compile_commands.json for " + leaf(file) + ": configure the project (or choose its CMake configuration)";
        return false;
    }
    std::string text;
    if (!fs_read(db, &text, 256u << 20)) {
        *why = "Cannot read " + db;
        return false;
    }
    out->db = db;
    out->source = file;
    out->header = false;
    if (compile_entry(text, file, &out->words, &out->dir)) return true;
    if (!header_file(file)) {
        *why = leaf(file) + " has no command in " + shown(db, root);
        return false;
    }
    // A header: its context.
    std::vector<std::string> tries;
    if (const auto kept = header_contexts(root); kept.contains(file)) tries.push_back(kept.at(file));
    if (const ClangUi* c = clang_.get(); c && c->index) {
        std::set<std::string> all;
        std::vector<std::string> units;
        ancestors(*c->index, file, &all, &units);
        if (const auto it = c->index->includers.find(file); it != c->index->includers.end())
            for (const auto& [who, _] : it->second)
                if (source_file(who)) tries.push_back(who);
        tries.insert(tries.end(), units.begin(), units.end());
    }
    for (const std::string& f : compile_files(text))
        if (stem(f) == stem(file)) tries.push_back(f);
    for (const std::string& t : tries)
        if (compile_entry(text, t, &out->words, &out->dir)) {
            out->source = t;
            out->header = true;
            if (as_header) out->words = header_command(out->words, t, file);
            return true;
        }
    *why = "No source in " + shown(db, root) + " includes " + leaf(file) + " that blit can tell: choose its context (\"Choose the header's context…\")";
    return false;
}

std::vector<std::string> ClangFeature::define_flags() {
    const std::string root = workspace_.build_root();
    if (root.empty() || is_remote(root)) return {};
    const std::string set = cmake_choice(root, "defines");
    if (set.empty()) return {};
    for (auto& [name, flags] : define_sets(root, nullptr))
        if (name == set) return flags;
    return {};
}

// ---------------------------------------------------------------- compile this file

void ClangFeature::compile_this_file() {
    Doc& d = *docs_.front_doc();
    if (d.ed.path.empty() || is_remote(d.ed.path) || d.read_only) return status_.notify("Compile this file: a C or C++ file on this machine", 1);
    const std::string path = full_path(d.ed.path);
    if (d.ed.modified()) docs_.front_save();  // (the compiler reads the file from disk)
    auto go = [this, path] {
        CppCommand c;
        std::string why;
        if (!cpp_command(path, &c, &why, false)) {
            // (A file of no project: as "Run the file" compiles it.)
            const std::string root = workspace_.build_root();
            const std::vector<BuildTask> tasks = build_.build_tasks();
            if (compile_database_path(path, root).empty() && std::ranges::any_of(tasks, [](const BuildTask& t) { return t.system == kLooseSystem; })) {
                std::string flags;
                (void)fs_read(root + "/compile_flags.txt", &flags, 1u << 16);
                c.words = loose_compile(path, flags), c.dir = root, c.source = path, c.header = false;
            }
            if (c.words.empty()) return status_.notify(why, 1);
        }
        std::vector<std::string> extra{"-fdiagnostics-parseable-fixits"};
        for (const std::string& f : define_flags()) extra.push_back(f);
        const std::vector<std::string> words = compile_only_command(c.words, extra);
        const std::string title = "Compile " + leaf(path) + (c.header ? " (through " + leaf(c.source) + ")" : "");
        ui().last_said = title + ": " + command_line(words);
        tasks_.run_command(c.dir, "cd " + sh_word(c.dir) + " && " + command_line(words), title);
    };
    // (A header with no context kept: the index first, for a source that includes it.)
    if (header_file(path) && compile_database_path(path, workspace_.build_root()) != "" && !ui().index && header_contexts(workspace_.build_root()).count(path) == 0)
        return include_index_then([go] { go(); });
    go();
}

void ClangFeature::compile_command_show() {
    Doc& d = *docs_.front_doc();
    if (d.ed.path.empty() || is_remote(d.ed.path)) return status_.notify("A file's compile command: a C or C++ file on this machine", 1);
    const std::string path = full_path(d.ed.path);
    auto go = [this, path] {
        CppCommand c;
        std::string why;
        if (!cpp_command(path, &c, &why, true)) return status_.notify(why, 1);
        std::vector<std::string> words = c.words;
        for (const std::string& f : define_flags()) words.push_back(f);
        std::string text = command_line(words) + "\n\nFolder: " + c.dir + "\nFrom: " + c.db + "\n";
        if (c.header) text += "Read through: " + c.source + " (the header's context)\n";
        if (const std::string set = cmake_choice(workspace_.build_root(), "defines"); !set.empty()) text += "Define set: " + set + "\n";
        ClangUi& u = ui();
        Doc* tab = panels_.view_open(&u.command_tab, ("Compile command: " + leaf(path)).c_str());
        tab->title = "Compile command: " + leaf(path);
        const u32 head = static_cast<u32>(text.find('\n'));
        panels_.view_fill(tab->id, text, {0, head}, {0, 4}, 0, 0);
        u.last_said = command_line(words);
    };
    if (header_file(path) && !ui().index && header_contexts(workspace_.build_root()).count(path) == 0) return include_index_then([go] { go(); });
    go();
}

// ---------------------------------------------------------------- the include index

// The index made (or made again, the database having changed), then `then`.
void ClangFeature::include_index_then(std::function<void()> then) {
    ClangUi& u = ui();
    const std::string root = workspace_.build_root();
    if (root.empty() || is_remote(root)) return status_.notify("The include graph is made of a folder's files on this machine", 1);
    std::string db;
    if (docs_.front_doc() && !docs_.front_doc()->ed.path.empty()) db = compile_database_path(full_path(docs_.front_doc()->ed.path), root);
    if (db.empty()) db = compile_database_path(root + "/CMakeLists.txt", root);
    if (u.index && u.index->root == root && u.index->db == db) return then();
    u.after_index.push_back(std::move(then));
    if (u.indexing) return;
    u.indexing = true;
    status_.notify("Reading the project's #include lines\xE2\x80\xA6");
    tasks_.job([this, root, db](std::stop_token stop) -> std::function<void()> {
        std::shared_ptr<IncludeIndex> x = make_index(root, db, stop);
        return [this, x] {
            ClangUi& c = ui();
            c.indexing = false;
            c.index = x;
            std::vector<std::function<void()>> after;
            after.swap(c.after_index);
            for (auto& f : after) f();
        };
    });
}

void ClangFeature::includers_show() {
    Doc& d = *docs_.front_doc();
    if (d.ed.path.empty()) return status_.notify("Who includes this: a file of the project's", 1);
    const std::string path = full_path(d.ed.path);
    ui().index.reset();  // (made again: the files may have changed)
    include_index_then([this, path] {
        const IncludeIndex& x = *ui().index;
        std::set<std::string> all;
        std::vector<std::string> units;
        ancestors(x, path, &all, &units);
        std::vector<ResultHit> hits;
        if (const auto it = x.includers.find(path); it != x.includers.end())
            for (const auto& [who, line] : it->second) {
                ResultHit h;
                h.path = who;
                h.line = line;
                h.label = "includes it";
                hits.push_back(std::move(h));
            }
        const size_t direct = hits.size();
        for (const std::string& f : all) {
            if (std::ranges::any_of(hits, [&](const ResultHit& h) { return h.path == f; })) continue;
            // (Through another: the line of its first include that reaches it.)
            const auto inc = x.includes.find(f);
            u32 line = 0;
            std::string via;
            if (inc != x.includes.end())
                for (const auto& [as, to] : inc->second)
                    if (!to.empty() && (to == path || all.contains(to))) {
                        for (const IncludeLine& l : include_lines([&] {
                                 std::string t;
                                 fs_read(f, &t, 8u << 20);
                                 return t;
                             }()))
                            if (l.name == as) {
                                line = l.line;
                                break;
                            }
                        via = as;
                        break;
                    }
            ResultHit h;
            h.path = f;
            h.line = line;
            h.label = "through " + via;
            hits.push_back(std::move(h));
        }
        const std::string what = leaf(path);
        const std::string said = what + ": included by " + std::to_string(direct) + (direct == 1 ? " file" : " files") + " directly, " + std::to_string(all.size()) +
                                 " in all; a change rebuilds " + std::to_string(units.size()) + (units.size() == 1 ? " translation unit" : " translation units");
        ui().last_said = said;
        if (hits.empty()) return status_.notify("Nothing in the project includes " + what + " (" + std::to_string(units.size()) + " translation units rebuild)");
        views_.results_show("Who includes " + what, std::move(hits));
        status_.notify(said);
    });
}

void ClangFeature::include_tree_show() {
    Doc& d = *docs_.front_doc();
    if (d.ed.path.empty()) return status_.notify("The include tree: a file of the project's", 1);
    const std::string path = full_path(d.ed.path);
    ui().index.reset();
    include_index_then([this, path] {
        const IncludeIndex& x = *ui().index;
        std::string text = shown(path, x.root) + "\n";
        std::vector<u32> off{0};
        std::vector<u8> style{0};
        std::set<std::string> done{path};
        size_t count = 0;
        std::function<void(const std::string&, int)> walk = [&](const std::string& f, int depth) {
            const auto it = x.includes.find(f);
            if (it == x.includes.end() || depth > 24) return;
            for (const auto& [as, to] : it->second) {
                if (++count > 5000) return;
                const std::string indent(static_cast<size_t>(depth) * 2, ' ');
                off.push_back(static_cast<u32>(text.size()));
                style.push_back(to.empty() ? 4 : 0);
                if (to.empty()) {
                    text += indent + "\xC2\xB7 " + as + "\n";
                    continue;
                }
                const bool again = !done.insert(to).second;
                text += indent + "\xE2\x96\xB8 " + shown(to, x.root) + (again ? "  (above)" : "") + "\n";
                if (!again) walk(to, depth + 1);
            }
        };
        walk(path, 1);
        std::set<std::string> all;
        std::vector<std::string> units;
        ancestors(x, path, &all, &units);
        text += "\n" + std::to_string(done.size() - 1) + " project headers reached; a change to " + leaf(path) + " rebuilds " + std::to_string(units.size()) +
                (units.size() == 1 ? " translation unit\n" : " translation units\n");
        ClangUi& u = ui();
        Doc* tab = panels_.view_open(&u.tree_tab, ("Includes: " + leaf(path)).c_str());
        tab->title = "Includes: " + leaf(path);
        panels_.view_fill(tab->id, text, std::move(off), std::move(style), 0, 0);
        u.last_said = std::to_string(done.size() - 1) + " headers";
    });
}

// ---------------------------------------------------------------- the header's context

void ClangFeature::header_context_pick() {
    Doc& d = *docs_.front_doc();
    if (d.ed.path.empty() || !header_file(d.ed.path)) return status_.notify("A header's context: the source a header is read with (open a header)", 1);
    const std::string path = full_path(d.ed.path), root = workspace_.build_root();
    include_index_then([this, path, root] {
        const IncludeIndex& x = *ui().index;
        std::set<std::string> all;
        std::vector<std::string> units;
        ancestors(x, path, &all, &units);
        std::vector<std::string> sources;
        if (const auto it = x.includers.find(path); it != x.includers.end())
            for (const auto& [who, _] : it->second)
                if (std::ranges::find(x.units, who) != x.units.end() && std::ranges::find(sources, who) == sources.end()) sources.push_back(who);
        for (const std::string& u : units)
            if (std::ranges::find(sources, u) == sources.end()) sources.push_back(u);
        if (sources.empty()) return status_.notify("No translation unit includes " + leaf(path) + " (as far as its #include lines tell)", 1);
        const auto kept = header_contexts(root);
        const std::string now = kept.contains(path) ? kept.at(path) : std::string();
        std::vector<std::string> items{(now.empty() ? "\xE2\x97\x8F " : "  ") + std::string("As clangd chooses (its own guess)")};
        for (const std::string& s : sources) items.push_back((s == now ? "\xE2\x97\x8F " : "  ") + shown(s, root));
        status_.choose("Read " + leaf(path) + " as part of", std::move(items), [this, path, root, sources](int i) {
            if (i < 0 || static_cast<size_t>(i) > sources.size()) return;
            auto m = header_contexts(root);
            if (i == 0) m.erase(path);
            else m[path] = sources[static_cast<size_t>(i - 1)];
            header_contexts_set(root, m);
            header_context_tell(path);
            status_.notify(i == 0 ? leaf(path) + ": read as clangd chooses" : leaf(path) + ": read as part of " + leaf(sources[static_cast<size_t>(i - 1)]));
        });
    });
}

// clangd told of one header's context now (its command, or none: its own guess again).
void ClangFeature::header_context_tell(const std::string& header) {
    const std::string root = workspace_.build_root();
    auto m = header_contexts(root);
    std::map<std::string, std::string> one;
    std::string changes;
    if (const auto it = m.find(header); it != m.end()) {
        one[header] = it->second;
        changes = database_changes(root, one);
    } else {
        std::string k;
        json::quote(k, header);
        changes = "{" + k + ":{\"workingDirectory\":\"\",\"compilationCommand\":[]}}";  // (clangd's guess again: an empty command)
    }
    code_.lsp_notify("clangd", "workspace/didChangeConfiguration", "{\"settings\":{\"compilationDatabaseChanges\":" + changes + "}}");
}

// clangd, as it starts: the headers' contexts in its initializationOptions,
// and the define set chosen laid over its database (a copy in blit's
// cache; with none, its fallbackFlags).
void ClangFeature::clangd_overrides(LspServer* s, const std::string& folder) {
    if (s->name != "clangd" || s->command.empty()) return;
    // (build_root: the folder open, else the project of the file in front:
    // clangd can start before a folder is chosen, and isn't told again. A
    // session folder's server: that folder's.)
    const std::string root = folder.empty() ? workspace_.build_root() : folder;
    if (root.empty() || is_remote(root)) return;
    if (const auto m = header_contexts(root); !m.empty()) {
        const std::string changes = database_changes(root, m);
        if (changes != "{}") with_member(&s->init_options, "compilationDatabaseChanges", changes);
    }
    const std::vector<std::string> flags = define_flags();
    if (flags.empty()) return;
    // The database clangd reads: the one its command names (the active CMake configuration's), else the project's own.
    std::string dir;
    for (const std::string& w : s->command)
        if (w.starts_with("--compile-commands-dir=")) dir = w.substr(23);
    std::string db = dir.empty() ? compile_database_path(root + "/CMakeLists.txt", root) : dir + "/compile_commands.json";
    if (db.empty())
        for (const char* b : {"/compile_commands.json", "/build/compile_commands.json"})
            if (fs_kind(root + b) == 1) db = root + b;
    // (The copy made last time used again while the database and the
    // define set are as they were: each clangd started (a file opened)
    // would read and write up to 256 MB again here.)
    const std::string out = cache_dir() + "/cpp-defines/" + std::to_string(std::hash<std::string>{}(db + "\n" + cmake_choice(root, "defines")));
    std::string key;
    if (!db.empty()) {
        std::error_code ec;
        const auto size = std::filesystem::file_size(db, ec);
        const auto when = ec ? std::filesystem::file_time_type() : std::filesystem::last_write_time(db, ec);
        if (!ec) {
            key = db + "\n" + std::to_string(size) + "\n" + std::to_string(when.time_since_epoch().count());
            for (const std::string& f : flags) key += "\n" + f;
        }
    }
    static std::map<std::string, std::string> made;  // (main thread) the copy's folder → what it was made from
    if (!key.empty() && made[out] == key && fs_kind(out + "/compile_commands.json") == 1) {
        std::erase_if(s->command, [](const std::string& c) { return c.starts_with("--compile-commands-dir"); });
        s->command.push_back("--compile-commands-dir=" + out);
        return;
    }
    std::string text;
    if (db.empty() || !fs_read(db, &text, 256u << 20)) {
        json::Writer w;
        w.begin_array();
        for (const std::string& f : flags) w.value(f);
        w.end_array();
        with_member(&s->init_options, "fallbackFlags", w.out);
        return;
    }
    json::Writer w;
    w.begin_array();
    for (const std::string& f : compile_files(text)) {
        std::vector<std::string> words;
        std::string at;
        if (!compile_entry(text, f, &words, &at)) continue;
        words.insert(words.end() - 1, flags.begin(), flags.end());  // (before the file, its last word)
        w.begin_object();
        w.key("directory").value(at);
        w.key("file").value(f);
        w.key("arguments");
        w.begin_array();
        for (const std::string& a : words) w.value(a);
        w.end_array();
        w.end_object();
    }
    w.end_array();
    std::string had, err;
    if (!fs_read(out + "/compile_commands.json", &had, 256u << 20) || had != w.out)
        if (!fs_mkdirs(out, &err) || !fs_write(out + "/compile_commands.json", w.out, &err)) return;
    made[out] = key;
    std::erase_if(s->command, [](const std::string& c) { return c.starts_with("--compile-commands-dir"); });
    s->command.push_back("--compile-commands-dir=" + out);
}

// ---------------------------------------------------------------- define sets

void ClangFeature::define_set_pick() {
    const std::string root = workspace_.build_root();
    if (root.empty() || is_remote(root)) return status_.notify("Define sets are a project's (.blit/defines.json in its folder)", 1);
    std::string why;
    const auto sets = define_sets(root, &why);
    if (!why.empty()) return status_.notify(why, 1);
    const std::string now = cmake_choice(root, "defines");
    std::vector<std::string> items{(now.empty() ? "\xE2\x97\x8F " : "  ") + std::string("None (the build's own flags)")};
    for (const auto& [name, flags] : sets) {
        std::string f;
        for (const std::string& x : flags) f += (f.empty() ? "" : " ") + x;
        items.push_back((name == now ? "\xE2\x97\x8F " : "  ") + name + "  \xC2\xB7 " + f);
    }
    items.push_back("  Edit the define sets (.blit/defines.json)");
    status_.choose("Preprocessor defines", std::move(items), [this, root, sets](int i) {
        if (i < 0) return;
        if (static_cast<size_t>(i) == sets.size() + 1) {
            const std::string file = root + "/.blit/defines.json";
            if (fs_kind(file) != 1) {
                std::string err;
                if (!fs_mkdirs(root + "/.blit", &err) || !fs_write(file, "{\n  \"sets\": {\n    \"release\": [\"-DNDEBUG\"],\n    \"feature-x\": [\"-DFEATURE_X=1\", \"-DLOG_LEVEL=2\"]\n  }\n}\n", &err))
                    return status_.notify("Cannot write " + file + ": " + err, 1);
            }
            docs_.open_file(file.c_str());
            return;
        }
        const std::string name = i == 0 ? std::string() : sets[static_cast<size_t>(i - 1)].first;
        cmake_choice_set(root, "defines", name);
        status_.notify(name.empty() ? "Defines: the build's own" : "Defines: " + name + " (clangd started again with them)");
        if (workspace_.config().lsp) code_.restart_servers();
    });
}

// ---------------------------------------------------------------- a macro, expanded

namespace {

// The words that preprocess `probe` in place of the command's file, to standard output.
std::vector<std::string> preprocess_words(const std::vector<std::string>& words, const std::string& file, const std::string& probe, std::initializer_list<const char*> more) {
    std::vector<std::string> out;
    const std::string leaf_name = leaf(file);
    for (size_t i = 0; i < words.size(); ++i) {
        const std::string& w = words[i];
        if (w == "-o" || w == "-MF" || w == "-MT" || w == "-MQ") {
            ++i;
            continue;
        }
        if (w == "-c" || w == "-MD" || w == "-MMD" || w == "-S" || w == "-E" || w.starts_with("-o") || w.starts_with("-MF") || w.starts_with("-fdiagnostics-color")) continue;
        if (w == file || w.ends_with("/" + leaf_name) || w == leaf_name) continue;
        out.push_back(w);
    }
    out.push_back("-E");
    for (const char* m : more) out.emplace_back(m);
    out.push_back("-iquote");
    out.push_back(parent_of(file));
    out.push_back(probe);
    return out;
}

}  // namespace

void ClangFeature::macro_expand_here() {
    Doc& d = *docs_.front_doc();
    if (d.ed.path.empty() || is_remote(d.ed.path) || d.read_only) return status_.notify("Expand a macro: in a C or C++ file on this machine", 1);
    const std::string path = full_path(d.ed.path);
    const Buffer& b = d.ed.buf;
    const u64 cur = d.ed.cursor(), line = b.line_of(cur), ls = b.line_start(line);
    const std::string rest = b.text(ls, std::min<u64>(b.size() - ls, 8192));
    std::string name;
    size_t c0 = 0, c1 = 0;
    if (!macro_call_at(rest, static_cast<size_t>(cur - ls), &name, &c0, &c1)) return status_.notify("No macro at the cursor", 1);
    const std::string call = rest.substr(c0, c1 - c0);
    CppCommand c;
    std::string why;
    if (!cpp_command(path, &c, &why, true)) {  // (no database: the plain compiler's)
        c.words = {ext_of(path) == "c" ? "cc" : "c++", "-c", path};
        c.dir = parent_of(path);
    }
    // What comes before the line (the definitions in force there), then the
    // call between two marks.
    const std::string dir = cache_dir() + "/macro";
    std::string err;
    (void)fs_mkdirs(dir, &err);  // (what is made in it says if this failed)
    const std::string probe = dir + "/probe." + (ext_of(path) == "c" || (c.header && ext_of(c.source) == "c") ? std::string("c") : std::string("cpp"));
    const std::string text = b.text(0, ls) + "\n__blit_expand_begin__ " + call + " __blit_expand_end__\n";
    if (!fs_write(probe, text, &err)) return status_.notify("Cannot write " + probe + ": " + err, 2);
    std::vector<std::string> whole = preprocess_words(c.words, c.header ? c.source : path, probe, {"-P", "-w"});
    if (c.header) {  // (a header's command reads it as a header: the probe as one too)
        whole = preprocess_words(c.words, path, probe, {"-P", "-w"});
    }
    std::vector<std::string> defs = whole;
    defs.insert(defs.end() - 3, "-dM");
    const std::string head = name + (call.size() > name.size() ? call.substr(name.size()) : std::string());
    tasks_.host_run("", whole, c.dir, [this, defs, dir = c.dir, call, name, head](int, const std::string& out, const std::string& errs) {
        const size_t a = out.find("__blit_expand_begin__"), z = out.find("__blit_expand_end__");
        if (a == std::string::npos || z == std::string::npos || z < a) {
            std::string first = errs.substr(0, errs.find('\n'));
            return status_.notify("The preprocessor did not expand " + name + (first.empty() ? std::string() : ": " + first), 1);
        }
        std::string full = out.substr(a + 21, z - a - 21);
        while (!full.empty() && (full.front() == ' ' || full.front() == '\n')) full.erase(0, 1);
        while (!full.empty() && (full.back() == ' ' || full.back() == '\n')) full.pop_back();
        tasks_.host_run("", defs, dir, [this, call, name, head, full](int, const std::string& dm, const std::string&) {
            const auto macros = read_defines(dm);
            std::vector<std::string> lines{"  " + head};
            if (!macros.contains(name)) {
                lines.push_back("  (" + name + " is not a macro here)");
            } else {
                std::string now = call;
                for (int step = 1; step <= 16; ++step) {
                    bool changed = false;
                    std::string next = expand_once(now, macros, &changed);
                    if (!changed || next == now) break;
                    now = std::move(next);
                    lines.push_back(std::to_string(step) + " " + now);
                }
            }
            lines.push_back("= " + full);
            ui().last_said = lines.back();
            frame_.float_box(name + ": a step at a time, then whole", std::move(lines), true);
        });
    });
}

// ---------------------------------------------------------------- a struct's layout

namespace {

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// The record whose body `at` is in: the name after "struct", "class" or
// "union" before the brace not yet closed; "" none.
std::string enclosing_record(const std::string& text, size_t at) {
    int depth = 0;
    for (size_t i = std::min(at, text.size()); i-- > 0;) {
        if (text[i] == '}') {
            ++depth;
            continue;
        }
        if (text[i] != '{') continue;
        if (depth > 0) {
            --depth;
            continue;
        }
        // (What heads this brace: back to the statement before it.)
        size_t s = text.find_last_of(";{}", i == 0 ? 0 : i - 1);
        s = s == std::string::npos ? 0 : s + 1;
        const std::string head = text.substr(s, i - s);
        for (const char* kw : {"struct", "class", "union"}) {
            size_t k = 0;
            while ((k = head.find(kw, k)) != std::string::npos) {
                const size_t e = k + std::strlen(kw);
                if ((k == 0 || !word_char(head[k - 1])) && e < head.size() && !word_char(head[e])) {
                    size_t n = e;
                    while (n < head.size() && std::isspace(static_cast<unsigned char>(head[n]))) ++n;
                    // (Past attributes: alignas(...), [[...]].)
                    while (n < head.size() && (head.compare(n, 7, "alignas") == 0 || head[n] == '[')) {
                        const size_t close = head.find(head[n] == '[' ? "]]" : ")", n);
                        if (close == std::string::npos) break;
                        n = close + (head[n] == '[' ? 2 : 1);
                        while (n < head.size() && std::isspace(static_cast<unsigned char>(head[n]))) ++n;
                    }
                    size_t m = n;
                    while (m < head.size() && word_char(head[m])) ++m;
                    if (m > n) return head.substr(n, m - n);
                }
                k = e;
            }
        }
    }
    return {};
}

// A program on the PATH ("" none).
std::string on_path(const std::string& name) {
    const char* path = std::getenv("PATH");
    if (!path) return {};
    std::string_view p(path);
    for (size_t at = 0; at <= p.size();) {
        size_t end = p.find(':', at);
        if (end == std::string_view::npos) end = p.size();
        const std::string full = std::string(p.substr(at, end - at)) + "/" + name;
        if (end > at && fs_kind(full) == 1) return full;
        at = end + 1;
    }
    return {};
}

// The flags GCC takes and Clang does not: left out (a warning's name Clang
// does not know is only a warning, and those are off).
bool gcc_only(const std::string& w) {
    static const char* const flags[] = {"-fno-fat-lto-objects", "-fconcepts-diagnostics-depth", "-fmodules-ts", "-fdeps-format", "-fext-numeric-literals", "-fno-semantic-interposition",
                                        "-fstack-clash-protection", "-fcf-protection", "-flto=auto", "-fanalyzer", "-fdiagnostics-urls", "-fdiagnostics-path-format"};
    for (const char* f : flags)
        if (w.starts_with(f)) return true;
    return w.starts_with("-fdeps-") || w.starts_with("-fmodule-mapper") || w.starts_with("-mno-direct-extern-access");
}

std::string tsv_cell(std::string s) {
    for (char& c : s)
        if (c == '\t' || c == '\n') c = ' ';
    return s;
}

}  // namespace

// Clang's layouts (-fdump-record-layouts) of the records named, in the
// file's text as it is (unsaved too), with the file's own compile command:
// after the text, a use of each name's size (so that Clang lays them out)
// and a struct of one member of each type in `types` (a variable's: its
// size, and its record's layout under it). `then` gets every layout Clang
// wrote, and the first error that is not the probe's own. False (why in
// *why): nothing could be asked. `tag` keeps two askers' probes apart.
bool ClangFeature::struct_layout_ask(const Doc& d, const std::vector<std::string>& names, const std::vector<std::string>& types, const std::string& tag,
                            std::function<void(std::vector<RecordLayout>, std::string)> then, std::string* why) {
    if (d.ed.path.empty() || is_remote(d.ed.path) || d.read_only) return *why = "A struct's layout: in a C or C++ file on this machine", false;
    const std::string path = full_path(d.ed.path);
    const std::string text = d.ed.buf.text(0, d.ed.buf.size());
    CppCommand c;
    std::string no;
    if (!cpp_command(path, &c, &no, true)) {
        c.words = {ext_of(path) == "c" ? "cc" : "c++", "-c", path};
        c.dir = parent_of(path);
    }
    std::string clang = leaf(c.words[0]).find("clang") != std::string::npos ? c.words[0] : std::string();
    const bool is_c = ext_of(path) == "c" || (c.header && ext_of(c.source) == "c");
    if (clang.empty()) clang = on_path(is_c ? "clang" : "clang++");
    if (clang.empty())
        for (int v = 30; v >= 14 && clang.empty(); --v) clang = on_path(std::string(is_c ? "clang-" : "clang++-") + std::to_string(v));
    if (clang.empty()) return *why = "A struct's layout is Clang's (-fdump-record-layouts): no clang on the PATH", false;
    const std::string dir = cache_dir() + "/layout";
    std::string err;
    (void)fs_mkdirs(dir, &err);  // (what is made in it says if this failed)
    const std::string probe = dir + "/probe" + tag + "." + (is_c ? std::string("c") : std::string("cpp"));
    std::string body = text + "\n";
    for (size_t i = 0; i < names.size(); ++i)
        body += "typedef char __blit_layout_probe" + std::to_string(i) + "[sizeof(" + (is_c ? "struct " : "") + names[i] + ")];\n";
    // (C: "struct S" first, then S as a typedef's name.)
    if (is_c)
        for (size_t i = 0; i < names.size(); ++i) body += "typedef char __blit_layout_probe_t" + std::to_string(i) + "[sizeof(" + names[i] + ")];\n";
    for (size_t i = 0; i < types.size(); ++i)
        body += "struct __blit_layout_of" + std::to_string(i) + " { " + types[i] + " __blit_v; };\ntypedef char __blit_layout_probe_v" + std::to_string(i) + "[sizeof(struct __blit_layout_of" + std::to_string(i) + ")];\n";
    if (!fs_write(probe, body, &err)) return *why = "Cannot write " + probe + ": " + err, false;
    std::vector<std::string> words{clang};
    for (size_t i = 1; i < c.words.size(); ++i) {
        const std::string& w = c.words[i];
        if (w == "-o" || w == "-MF" || w == "-MT" || w == "-MQ") {
            ++i;
            continue;
        }
        if (w == "-c" || w == "-MD" || w == "-MMD" || w == "-S" || w == "-E" || w.starts_with("-fdiagnostics-color") || gcc_only(w)) continue;
        if (w == (c.header ? path : c.source) || w == c.source || w == path || leaf(w) == leaf(c.header ? path : c.source)) continue;
        if (w == "-x" && i + 1 < c.words.size()) {  // (a header's: the probe is a source)
            ++i;
            continue;
        }
        words.push_back(w);
    }
    for (const std::string& f : define_flags()) words.push_back(f);
    for (const char* w : {"-fsyntax-only", "-w", "-Wno-error", "-Xclang", "-fdump-record-layouts", "-iquote"}) words.emplace_back(w);
    words.push_back(parent_of(path));
    words.push_back(probe);
    tasks_.host_run("", words, c.dir, [then = std::move(then)](int, const std::string& out, const std::string& errs) {
        std::string first;
        for (size_t at = 0; at < errs.size();) {
            const size_t nl = errs.find('\n', at);
            const std::string l = errs.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
            if (l.find("error:") != std::string::npos && l.find("__blit_layout_") == std::string::npos) {
                first = l.substr(l.find("error:"));
                break;
            }
            if (nl == std::string::npos) break;
            at = nl + 1;
        }
        then(read_record_layouts(out), first);
    });
    return true;
}

void ClangFeature::struct_layout_show() {
    Doc& d = *docs_.front_doc();
    const Buffer& b = d.ed.buf;
    const u64 cur = d.ed.cursor();
    // The type: the word at the cursor if it names one (a struct's name, a
    // variable's type), else the struct the cursor is in.
    const std::string text = b.text(0, b.size());
    std::string word;
    {
        size_t a = static_cast<size_t>(cur), z = a;
        while (a > 0 && word_char(text[a - 1])) --a;
        while (z < text.size() && word_char(text[z])) ++z;
        word = text.substr(a, z - a);
    }
    const std::string inside = enclosing_record(text, static_cast<size_t>(cur));
    if (word.empty() && inside.empty()) return status_.notify("No struct at the cursor: on its name, or in its body", 1);
    std::vector<std::string> names;
    for (const std::string& n : {word, inside})
        if (!n.empty() && std::ranges::find(names, n) == names.end()) names.push_back(n);
    std::string why;
    const bool asked = struct_layout_ask(d, names, {}, "", [this, names](std::vector<RecordLayout> all, std::string first) {
        const RecordLayout* r = nullptr;
        for (const std::string& n : names) {
            for (const RecordLayout& x : all)
                if (x.name == n || x.name.ends_with("::" + n)) r = &x;
            if (r) break;
        }
        if (!r) return status_.notify(names[0] + ": no layout" + (first.empty() ? std::string(" (not a complete struct, class or union here)") : ": " + first), 1);
        std::string tsv = "Offset\tSize\tField\tType\tNote\n";
        for (const LayoutRow& row : r->rows) {
            std::string off = std::to_string(row.offset), note;
            if (row.bit_from >= 0) off += ":" + std::to_string(row.bit_from) + "-" + std::to_string(row.bit_to);
            if (row.padding) note = std::to_string(row.size) + (row.size == 1 ? " byte of padding" : " bytes of padding");
            else if (row.base) note = "base";
            const std::string indent(static_cast<size_t>(row.depth) * 2, ' ');
            const std::string size = row.bit_from >= 0 ? std::to_string(row.bit_to - row.bit_from + 1) + " bits" : std::to_string(row.size);
            tsv += off + "\t" + size + "\t" + (row.padding ? std::string("(padding)") : indent + tsv_cell(row.name)) + "\t" + tsv_cell(row.type) + "\t" + note + "\n";
        }
        const u64 pad = r->padding();
        const std::string title = "Layout: " + r->name;
        ui().last_said = r->kind + " " + r->name + ": " + std::to_string(r->size) + " bytes, align " + std::to_string(r->align) + ", " + std::to_string(pad) + " of padding";
        views_.open_table(title, [tsv](std::stop_token stop, std::function<void()>, std::string* no) -> std::unique_ptr<TableSource> {
            return CsvSource::from_bytes(tsv, "layout.tsv", stop, [](u64, u64) {}, no);
        }, {});
        status_.notify(ui().last_said);
    }, &why);
    if (!asked) return status_.notify(why, 1);
    status_.notify("Laying out " + (names.size() == 1 ? names[0] : names[0] + " (or " + names[1] + ")") + "\xE2\x80\xA6");
}

// ---------------------------------------------------------------- the build's problems

// The build's problem in hand: the one picked in the Problems tab while it
// has the keyboard, else the first on the cursor's line (-1: none).
i64 ClangFeature::build_problem_here() {
    if (const i64 picked = build_.problem_picked(); picked >= 0) return picked;
    const Doc* d = docs_.front_doc();
    if (!d || d->ed.path.empty()) return -1;
    const std::string path = full_path(d->ed.path);
    const u32 line = static_cast<u32>(d->ed.buf.line_of(d->ed.cursor()) + 1);
    const std::vector<BuildProblem>& bp = build_.build_problems();
    i64 near = -1;
    for (size_t i = 0; i < bp.size(); ++i) {
        if (bp[i].path != path) continue;
        if (bp[i].line == line) return static_cast<i64>(i);
        for (const BuildNote& n : bp[i].notes)
            if (n.path == path && n.line == line && near < 0) near = static_cast<i64>(i);
    }
    return near;
}

void ClangFeature::overload_table_show() {
    const i64 i = build_problem_here();
    if (i < 0) return status_.notify("No build problem here: on its line, or picked in the Problems tab", 1);
    const BuildProblem& p = build_.build_problems()[static_cast<size_t>(i)];
    const std::vector<OverloadCandidate> cands = overload_candidates(p.notes, line_of_file);
    if (cands.empty()) return status_.notify("This problem names no candidates (not an overload that was not resolved)", 1);
    const std::string root = workspace_.build_root();
    std::string tsv = "#\tCandidate\tWhere\tWhy not\n";
    for (size_t k = 0; k < cands.size(); ++k) {
        const OverloadCandidate& c = cands[k];
        tsv += std::to_string(k + 1) + "\t" + tsv_cell(short_type_names(c.signature)) + "\t" + (c.path.empty() ? std::string() : shown(c.path, root) + ":" + std::to_string(c.line)) + "\t" +
               tsv_cell(short_type_names(c.why)) + "\n";
    }
    auto places = std::make_shared<std::vector<OverloadCandidate>>(cands);
    ui().last_said = std::to_string(cands.size()) + " candidates";
    // (The title: the message's first line, its first 48 characters, not cut
    // inside one: GCC's quotes are three bytes each in a UTF-8 locale.)
    std::string head = p.message.substr(0, p.message.find('\n'));
    for (size_t at = 0, n = 0; at < head.size(); ++at)
        if ((static_cast<unsigned char>(head[at]) & 0xC0) != 0x80 && n++ == 48) {
            head.resize(at);
            break;
        }
    views_.open_table(
        "Candidates: " + head,
        [tsv](std::stop_token stop, std::function<void()>, std::string* why) -> std::unique_ptr<TableSource> {
            return CsvSource::from_bytes(tsv, "candidates.tsv", stop, [](u64, u64) {}, why);
        },
        [this, places](const std::string& first) {
            const size_t k = static_cast<size_t>(std::atoi(first.c_str()));
            if (k == 0 || k > places->size()) return;
            const OverloadCandidate& c = (*places)[k - 1];
            if (!c.path.empty()) docs_.go_to(c.path, c.line, c.col ? c.col : 1);
        });
}

void ClangFeature::build_fix_apply() {
    const i64 i = build_problem_here();
    if (i < 0) return status_.notify("No build problem here: on its line, or picked in the Problems tab", 1);
    const BuildProblem& p = build_.build_problems()[static_cast<size_t>(i)];
    if (p.fixes.empty()) return status_.notify("The compiler gave no fix for this problem (it writes them with -fdiagnostics-parseable-fixits: \"Compile this file\" asks for them)", 1);
    LspWorkspaceEdit e;
    e.utf16 = false;
    for (const BuildFix& f : p.fixes) {
        LspFileEdit* file = nullptr;
        for (LspFileEdit& x : e.files)
            if (x.path == f.path) file = &x;
        if (!file) file = &e.files.emplace_back(LspFileEdit{f.path, {}});
        file->edits.push_back({f.l0 ? f.l0 - 1 : 0, f.c0 ? f.c0 - 1 : 0, f.l1 ? f.l1 - 1 : 0, f.c1 ? f.c1 - 1 : 0, f.text});
    }
    std::string said;
    code_.lsp_apply(e, &said);
    ui().last_said = "fixed: " + said;
    status_.notify("The compiler's fix: " + said);
}

void ClangFeature::build_output_show() {
    const i64 i = build_problem_here();
    if (i < 0) return status_.notify("No build problem here: on its line, or picked in the Problems tab", 1);
    const BuildProblem& p = build_.build_problems()[static_cast<size_t>(i)];
    const u64 id = build_.build_problem_doc(static_cast<size_t>(i));
    Doc* d = id ? docs_.find_doc(id) : nullptr;
    if (!d || !d->term) return status_.notify("The output this problem was read from is gone", 1);
    TermLines tl;
    TermTabs::lines(*d->term, &tl);
    // (Its line: the place and what it says, as the compiler wrote them; the
    // same said twice, the one as many times down as this is among them.)
    std::string place;
    if (!p.path.empty()) place = leaf(p.path) + ":" + std::to_string(p.line) + (p.col ? ":" + std::to_string(p.col) : std::string()) + ":";
    std::string m = p.message.substr(0, std::min<size_t>(p.message.find('\n'), 40));
    size_t nth = 0;
    const std::vector<BuildProblem>& bp = build_.build_problems();
    for (size_t k = 0; k < static_cast<size_t>(i); ++k)
        if (bp[k].path == p.path && bp[k].line == p.line && bp[k].col == p.col && build_.build_problem_doc(k) == id) ++nth;
    size_t found = std::string::npos;
    for (const std::string& what : {place, m}) {
        if (what.size() < 4) continue;
        size_t from = 0, seen = 0;
        while ((found = tl.text.find(what, from)) != std::string::npos && seen < nth) from = found + 1, ++seen;
        if (found != std::string::npos) break;
    }
    if (found == std::string::npos) return status_.notify("This problem's line is no longer in the output (it keeps the last lines only)", 1);
    const u64 row = static_cast<u64>(std::upper_bound(tl.rows.begin(), tl.rows.end(), found) - tl.rows.begin()) - 1;
    docs_.show_doc(id);
    panels_.panel_focus(false);
    TermTabs::view_line(*d->term, tl.first + row, true);
    ui().last_said = "output line " + std::to_string(row);
    status_.redraw();
}

// ---------------------------------------------------------------- includes, through the server

void ClangFeature::include_unused_remove() {
    Doc& d = *docs_.front_doc();
    std::vector<Diagnostic> diags;
    if (!code_.lsp_diagnostics(d.id, &diags)) return status_.notify("Unused includes are clangd's: open a C or C++ file with clangd running", 1);
    // (clangd's "included header ... is not used directly", code "unused-includes".)
    std::vector<u64> lines;
    const Buffer& b = d.ed.buf;
    for (const Diagnostic& x : diags)
        if (x.code == "unused-includes" || x.message.find("not used directly") != std::string::npos) lines.push_back(b.line_of(x.start));
    std::ranges::sort(lines);
    lines.erase(std::unique(lines.begin(), lines.end()), lines.end());
    if (lines.empty()) return status_.notify("No unused includes (as clangd says)");
    d.ed.begin_group();
    for (size_t k = lines.size(); k-- > 0;) {
        const u64 a = b.line_start(lines[k]), z = lines[k] + 1 < b.line_count() ? b.line_start(lines[k] + 1) : b.size();
        d.ed.replace(a, z, {});
    }
    d.ed.end_group();
    ui().last_said = std::to_string(lines.size()) + " removed";
    status_.notify("Removed " + std::to_string(lines.size()) + (lines.size() == 1 ? " unused include" : " unused includes"));
    status_.redraw();
}

std::string ClangFeature::dump() { return ui().last_said; }

}  // namespace blit

// A file's assembly in a tab beside it ("Show the assembly"): made by its
// compiler (with the file's command from compile_commands.json, or plainly
// with cc or c++), made again each time the file is saved, and linked to it
// line by line: the lines of one that the other's cursor line is of are
// marked, and brought into view. Its names demangled (or not, asked), more
// of the compiler's options given it (-O3, -march=native: "Change the
// compiler's options…"); or the file preprocessed in the same way, linked
// to it by its line markers. And the static analyzer run on the file, or
// on every file of the database, in the output terminal: its warnings are
// problems, each step of a path it found a note under one.
#include <algorithm>
#include <mutex>
#include <thread>

#include "app.hpp"
#include "cmakeproj.hpp"
#include "asm.hpp"
#include "build.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "wake.hpp"

namespace blit {

struct AsmTab {
    u64 source = 0;          // the file's document
    std::string path;        // its full path
    AsmKind kind = AsmKind::kAssembly;
    std::vector<std::string> extra;  // the compiler's options asked for besides its own
    bool mangled = false;    // (names as the compiler wrote them)
    std::vector<u32> line;   // each of the tab's lines: the file's line it is of (from 1; 0: none)
    bool asking = false;     // being made
    bool again = false;      // (saved while it was: made again once it is)
};

// The assemblies being read, on threads of their own (a large file's is
// many megabytes): each tab's when it is read, for the main thread.
struct AsmWork {
    std::mutex mu;
    std::vector<std::pair<u64, AsmView>> done;  // (a preprocessed one: its off and style empty)
    std::vector<std::jthread> threads;  // (last: they end before what they write to goes)
    size_t reading = 0;  // (on the main thread)
};

namespace {

// The command that makes `file`'s assembly: its own from a
// compile_commands.json in its folder or one above it (or in a build folder
// of one, or one level into that: a preset's build/debug; the one its
// .clangd names first), else the plain compiler for its kind. False: not a
// file that has one.
bool command_for(const std::string& file, const std::string& root, std::vector<std::string>* argv, std::string* dir, std::string* db_seen = nullptr,
                 AsmKind kind = AsmKind::kAssembly, const std::vector<std::string>& extra = {}) {
    // (The active CMake configuration's first: its own database, else the one written from CMake's answer.)
    if (!root.empty() && !is_remote(root)) {
        const std::string build = cmake_active_build(root);
        for (const std::string& db : {build + "/compile_commands.json", cache_dir() + "/cmake/" + std::to_string(std::hash<std::string>{}(build)) + "/compile_commands.json"}) {
            std::string text;
            if (build.empty() || !fs_read(db, &text, 256u << 20)) continue;
            if (db_seen && db_seen->empty()) *db_seen = db;
            if (asm_command(text, file, argv, dir, kind, extra)) return true;
        }
    }
    for (std::string at = parent_of(file); !at.empty();) {
        std::vector<std::string> dbs{at + "/compile_commands.json"};
        if (std::string clangd; fs_read(at + "/.clangd", &clangd, 64u << 10))
            if (const size_t key = clangd.find("CompilationDatabase:"); key != std::string::npos) {
                std::string db = clangd.substr(key + 20, clangd.find('\n', key) - key - 20);
                std::erase_if(db, [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '"' || c == '\''; });
                if (!db.empty()) dbs.insert(dbs.begin(), (db.starts_with('/') ? db : at + "/" + db) + "/compile_commands.json");
            }
        for (const FsEntry& e : fs_list(at)) {
            if (!e.dir || !e.name.starts_with("build")) continue;
            dbs.push_back(at + "/" + e.name + "/compile_commands.json");
            for (const FsEntry& in : fs_list(at + "/" + e.name))
                if (in.dir) dbs.push_back(at + "/" + e.name + "/" + in.name + "/compile_commands.json");
        }
        for (const std::string& db : dbs) {
            std::string text;
            if (!fs_read(db, &text, 256u << 20)) continue;
            if (db_seen && db_seen->empty()) *db_seen = db;
            if (asm_command(text, file, argv, dir, kind, extra)) return true;
        }
        if (at == root || at == "/") break;
        const std::string up = parent_of(at);
        if (up == at) break;
        at = up;
    }
    if (db_seen) return false;  // (asked only whether a database has it)
    const std::string ext = file.substr(std::min(file.size(), file.find_last_of('.') + 1));
    const bool c = ext == "c", cpp = ext == "cpp" || ext == "cc" || ext == "cxx" || ext == "c++" || ext == "mm";
    if (!c && !cpp && ext != "m") return false;
    if (kind == AsmKind::kPreprocessed) *argv = {c || ext == "m" ? "cc" : "c++", "-E", "-o", "-", file};
    else *argv = {c || ext == "m" ? "cc" : "c++", "-S", "-g", "-O2", "-fno-asynchronous-unwind-tables", "-o", "-", file};
    if (cpp) argv->insert(argv->begin() + 1, "-std=c++20");
    argv->insert(argv->end() - 1, extra.begin(), extra.end());
    *dir = parent_of(file);
    return true;
}

// The compile_commands.json clangd would find for a file (as command_for
// looks), and its text; empty: none has it.
std::string database_for(const std::string& file, const std::string& root, std::string* text) {
    std::string seen;
    std::vector<std::string> argv;
    std::string dir;
    if (!command_for(file, root, &argv, &dir, &seen) || seen.empty() || !fs_read(seen, text, 256u << 20)) return {};
    return seen;
}

}  // namespace

// Whether a compile_commands.json clangd would find has a command for the
// file (as command_for looks): 1 yes, 0 one is there without it (*db which), -1 none is there.
int compile_command_known(const std::string& file, const std::string& root, std::string* db) {
    std::vector<std::string> argv;
    std::string dir, seen;
    if (command_for(file, root, &argv, &dir, &seen)) return 1;
    if (db) *db = seen;
    return seen.empty() ? -1 : 0;
}

// The front file's assembly, in a tab in a split to its right (or that tab
// brought to the front, if there is one); from the assembly, back to its file.
void App::asm_open(bool preprocessed) {
    const AsmKind kind = preprocessed ? AsmKind::kPreprocessed : AsmKind::kAssembly;
    Doc& src = *pane_->doc;
    if (src.asmv) {
        Pane* p = nullptr;
        size_t at = 0;
        if (find_doc(src.asmv->source, &p, &at)) {
            focus_pane(p);
            tab_show(at);
        }
        return;
    }
    if (src.ed.path.empty() && !src.read_only) return notify("The assembly is made from the file on disk: save it first");
    if (is_remote(src.ed.path)) return notify("The assembly is made only of a file on this machine");
    if (src.ed.path.empty() || src.read_only) return notify("Not a file the compiler can be run on");
    const std::string path = full_path(src.ed.path);
    for (const std::unique_ptr<Pane>& p : panes_)
        for (size_t i = 0; i < p->docs.size(); ++i)
            if (p->docs[i]->asmv && p->docs[i]->asmv->source == src.id && p->docs[i]->asmv->kind == kind) {
                Pane* const editing = pane_;
                pane_ = p.get();
                tab_show(i);
                focus_pane(editing);
                asm_ask(*p->docs[i]);
                return;
            }
    const u64 id = src.id;
    Pane* const editing = pane_;
    Pane* into = split_pane(editing, kEdgeRight);
    if (!into) into = editing;
    pane_ = into;
    Doc* d = add_doc(pane_->tab + 1);
    d->title = (preprocessed ? "Preprocessed: " : "Assembly: ") + path.substr(path.find_last_of('/') + 1);
    d->read_only = true;
    d->asmv = std::make_shared<AsmTab>();
    d->asmv->source = id;
    d->asmv->path = path;
    d->asmv->kind = kind;
    if (preprocessed) d->lang = src.lang.empty() ? doc_language(src) : src.lang;  // (coloured as its file is)
    for (size_t i = 0; i < pane_->docs.size(); ++i)
        if (pane_->docs[i].get() == d) tab_show(i);
    focus_pane(editing);
    asm_ask(*d);
}

// An assembly tab's text asked for (again), from its file as it is saved.
void App::asm_ask(Doc& d) {
    AsmTab& t = *d.asmv;
    if (t.asking) {
        t.again = true;
        return;
    }
    std::vector<std::string> argv;
    std::string dir;
    if (!command_for(t.path, build_root(), &argv, &dir, nullptr, t.kind, t.extra)) {
        debug_tab_fill(d, "No compiler command for this file.", {0}, {4}, 0, 0);
        return;
    }
    t.asking = true;
    const u64 id = d.id;
    script_run(std::move(argv), dir, [this, id](int code, const std::string& out, const std::string& err) {
        Doc* const tab = find_doc(id);
        if (!tab || !tab->asmv) return;
        AsmTab& a = *tab->asmv;
        if (code != 0) {
            std::string why = err.empty() ? out : err;
            if (why.empty()) why = code < 0 ? "The compiler could not be run." : "The compiler failed.";
            a.asking = false;
            a.line.clear();
            debug_tab_fill(*tab, why, {0}, {4}, 0, 0);
            asm_seen_ = {};
            if (a.again) {
                a.again = false;
                asm_ask(*tab);
            }
            return;
        }
        if (!asm_work_) asm_work_ = std::make_shared<AsmWork>();
        ++asm_work_->reading;
        asm_work_->threads.emplace_back([w = asm_work_.get(), id, out, path = a.path, kind = a.kind, demangle = !a.mangled] {
            AsmView v = kind == AsmKind::kPreprocessed ? read_preprocessed(out, path) : read_asm(out, path, demangle);
            {
                std::lock_guard lock(w->mu);
                w->done.emplace_back(id, std::move(v));
            }
            post_wake(Wake::kAsm);
        });
    });
}

// The assemblies read since last time: in their tabs.
void App::asm_take() {
    if (!asm_work_) return;
    AsmWork& w = *asm_work_;
    std::vector<std::pair<u64, AsmView>> done;  // (a preprocessed one: its off and style empty)
    {
        std::lock_guard lock(w.mu);
        done.swap(w.done);
    }
    w.reading -= std::min(w.reading, done.size());
    if (!w.reading) w.threads.clear();  // (each has ended, or is about to)
    for (auto& [id, v] : done) {
        Doc* const tab = find_doc(id);
        if (!tab || !tab->asmv) continue;
        AsmTab& a = *tab->asmv;
        a.asking = false;
        const bool plain = a.kind == AsmKind::kPreprocessed && !v.text.empty();
        if (v.text.empty()) v.text = "(no code)", v.line = {0}, v.off = {0}, v.style = {4};
        a.line = std::move(v.line);
        debug_tab_fill(*tab, std::move(v.text), std::move(v.off), std::move(v.style), -1, 0);
        if (plain) {  // (coloured as its language, not by marks of its own)
            tab->marks.reset();
            set_language(*tab, tab->lang);
        }
        asm_seen_ = {};  // (the marks, and what is brought into view, worked out again)
        if (a.again) {
            a.again = false;
            asm_ask(*tab);
        }
    }
}

// A file saved here: its assembly tabs made again.
void App::asm_saved(const std::string& path) {
    if (path.empty()) return;
    const std::string full = full_path(path);
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& d : p->docs)
            if (d->asmv && d->asmv->path == full) asm_ask(*d);
}

// The lines that go with the cursor's: in an assembly tab on show, those of
// its file's cursor line (when the file is the front tab); in the file,
// the line of the assembly's cursor line (when the assembly is). The first
// of them brought into view when the cursor goes to another line.
void App::asm_marks(FrameDesc& fd) {
    if (!pane_ || !pane_->doc || focus_view_ >= fd.view_count) return;
    Doc& front = *pane_->doc;
    const u64 cur = front.ed.buf.line_of(front.ed.cursor());
    Doc* tab = nullptr;  // the assembly tab, and the line it is about (from 1)
    u32 line = 0;
    if (front.asmv) {
        tab = &front;
        if (cur < front.asmv->line.size()) line = front.asmv->line[cur];
    } else if (!front.ed.path.empty()) {
        for (const std::unique_ptr<Pane>& p : panes_)
            if (p->doc && p->doc->asmv && p->doc->asmv->source == front.id) tab = p->doc;
        line = static_cast<u32>(cur + 1);
    }
    if (!tab) return;
    const AsmTab& t = *tab->asmv;
    const std::array<u64, 4> seen{front.id, cur, tab->ed.revision(), t.line.size()};
    const bool moved = seen != asm_seen_;
    asm_seen_ = seen;
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        Doc* d = find_doc(g.doc);
        if (!d || !line) continue;
        std::vector<GridDeco>& out = asm_decos_[vi];
        out.assign(g.decos.begin(), g.decos.end());
        u64 first = ~0ull;
        if (d == tab) {
            for (size_t k = 0; k < t.line.size() && k < d->ed.buf.line_count(); ++k)
                if (t.line[k] == line) {
                    if (first == ~0ull) first = k;
                    if (k >= g.top_line && k < g.bottom()) out.push_back({k, 0, std::max<u32>(1, d->ed.col_between(d->ed.buf.line_start(k), d->ed.line_end(k))), kDecoMatch});
                }
        } else if (d->id == t.source && front.asmv) {
            const u64 k = line - 1;
            if (k < d->ed.buf.line_count()) {
                first = k;
                if (k >= g.top_line && k < g.bottom()) out.push_back({k, 0, std::max<u32>(1, d->ed.col_between(d->ed.buf.line_start(k), d->ed.line_end(k))), kDecoMatch});
            }
        } else {
            continue;
        }
        g.decos = out;
        fd.views[vi].match_radius = look().sel;
        // (Brought into view in the other split, a third of the way down.)
        if (!moved || first == ~0ull || vi == focus_view_ || (first >= g.top_line && first < g.bottom())) continue;
        for (const std::unique_ptr<Pane>& p : panes_) {
            if (p->doc != d || p.get() == pane_) continue;
            Pane* const keep = pane_;
            pane_ = p.get();
            const double ch = font_->cell_h(), vh = view_h();
            pane_->target_y = std::clamp(static_cast<double>(row_of_line(first)) * ch - vh / 3, 0.0, std::max(0.0, max_scroll_y()));
            if (pane_->scroll_y != pane_->target_y) {
                if (!animating_) last_step_ns_ = now_ns() - 8'000'000;
                animating_ = true;
            }
            pane_ = keep;
        }
        dirty_ = true;
    }
}

// For the tests: the assembly tab's lines that go with the cursor's line,
// as "file line: assembly lines (from 1)", or (none made) what the tab says;
// grep:TEXT, the tab's first line with TEXT in it.
std::string App::asm_dump(const std::string& arg) {
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& d : p->docs) {
            if (!d->asmv) continue;
            const AsmTab& t = *d->asmv;
            if (t.asking) return "asking";
            if (arg.starts_with("grep:")) {
                const std::string text = d->ed.buf.text(0, d->ed.buf.size());
                const size_t at = text.find(arg.substr(5));
                if (at == std::string::npos) return "no line with " + arg.substr(5);
                const size_t a = text.rfind('\n', at), b = text.find('\n', at);
                return text.substr(a == std::string::npos ? 0 : a + 1, b == std::string::npos ? std::string::npos : b - (a == std::string::npos ? 0 : a + 1));
            }
            Doc* src = find_doc(t.source);
            if (!src) return "no file";
            if (t.line.empty()) return d->ed.buf.text(0, d->ed.line_end(0));  // (what was said instead)
            const u32 line = static_cast<u32>(src->ed.buf.line_of(src->ed.cursor()) + 1);
            std::string out = std::to_string(line) + ":";
            for (size_t k = 0; k < t.line.size(); ++k)
                if (t.line[k] == line) out += " " + std::to_string(k + 1);
            return out;
        }
    return "no assembly";
}

// "Change the compiler's options…": more of them given to the front file's
// assembly (or preprocessed) tab, or the one beside the front file, and it
// made again with them.
void App::asm_options() {
    Doc* tab = asm_tab_of(pane_->doc);
    if (!tab) return notify("No assembly beside this file: Show the assembly beside the file first");
    std::string now;
    for (const std::string& w : tab->asmv->extra) now += (now.empty() ? "" : " ") + w;
    find_choose(kFindInput, "The compiler's options (besides its own)", now, [this, id = tab->id](const std::string& words) {
        Doc* t = find_doc(id);
        if (!t || !t->asmv) return;
        t->asmv->extra.clear();
        std::string w;
        for (const char c : words + " ")
            if (c == ' ' || c == '\t') {
                if (!w.empty()) t->asmv->extra.push_back(std::move(w));
                w.clear();
            } else {
                w += c;
            }
        asm_ask(*t);
    });
}

// The assembly's names as the compiler wrote them, or demangled (as they are at first).
void App::asm_mangled() {
    Doc* tab = asm_tab_of(pane_->doc);
    if (!tab || tab->asmv->kind != AsmKind::kAssembly) return notify("No assembly beside this file: Show the assembly beside the file first");
    tab->asmv->mangled = !tab->asmv->mangled;
    notify(tab->asmv->mangled ? "The assembly's names as the compiler wrote them" : "The assembly's names demangled");
    asm_ask(*tab);
}

// The assembly (or preprocessed) tab of a document: itself, or the one beside it.
Doc* App::asm_tab_of(Doc* d) {
    if (!d) return nullptr;
    if (d->asmv) return d;
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& x : p->docs)
            if (x->asmv && x->asmv->source == d->id) return x.get();
    return nullptr;
}

// Clang's static analyzer (or GCC's, the database's compiler being GCC)
// run on the front file, or on every file of its compile_commands.json, in
// the output terminal: its warnings become problems, each step of the path
// to one a note under it (F8, and Right in the Problems tab).
void App::analyze(bool whole) {
    Doc& src = *pane_->doc;
    if (src.ed.path.empty() || is_remote(src.ed.path) || src.asmv) return notify("The static analyzer is run on a C or C++ file on this machine");
    const std::string path = full_path(src.ed.path);
    std::string db;
    const std::string where = database_for(path, build_root(), &db);
#if defined(__APPLE__)
    constexpr bool apple = true;
#else
    constexpr bool apple = false;
#endif
    std::vector<std::string> files = whole && !where.empty() ? compile_files(db) : std::vector<std::string>{path};
    std::string script;
    u32 n = 0;
    for (const std::string& f : files) {
        std::vector<std::string> words, argv;
        std::string dir;
        if (!where.empty() && compile_entry(db, f, &words, &dir)) {
            argv = analyzer_command(std::move(words), apple);
        } else {
            if (!command_for(f, build_root(), &argv, &dir)) continue;  // (no database: the plain compiler's, made the analyzer's)
            std::erase_if(argv, [](const std::string& w) { return w == "-S" || w == "-g" || w == "-fno-asynchronous-unwind-tables"; });
            if (const auto o = std::ranges::find(argv, std::string("-o")); o != argv.end()) argv.erase(o, std::min(o + 2, argv.end()));
            argv = analyzer_command(std::move(argv), apple);
        }
        if (argv.empty()) continue;
        std::string line = "cd " + sh_word(dir) + " &&";
        for (const std::string& w : argv) line += " " + sh_word(w);
        script += line + "\n";
        ++n;
    }
    if (!n) return notify("No compile command for " + path.substr(path.find_last_of('/') + 1) + " to run the analyzer with");
    const std::string title = whole ? "Static analyzer (" + std::to_string(n) + (n == 1 ? " file)" : " files)") : "Static analyzer: " + path.substr(path.find_last_of('/') + 1);
    if (n == 1 && !whole) {
        script.pop_back();
        build_command(parent_of(path), script, title);
        return;
    }
    // (Many files: a script of them in blit's cache, run by sh, each line's file said first.)
    const std::string file = cache_dir() + "/analyzer-" + std::to_string(std::hash<std::string>{}(where.empty() ? path : where)) + ".sh";
    std::string text = "#!/bin/sh\n";
    for (size_t at = 0; at < script.size();) {
        const size_t nl = script.find('\n', at);
        text += "(" + script.substr(at, nl - at) + ")\n";
        at = nl + 1;
    }
    if (std::string err; !fs_write(file, text, &err)) return notify("Cannot write " + file + ": " + err);
    build_command(parent_of(path), "sh " + sh_word(file), title);
}

}  // namespace blit

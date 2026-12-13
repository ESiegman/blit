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
// A HIP file's is its GPU kernels' ISA, made by a device-only compile for
// one architecture (isa.hpp; the ISA tab's own parts are in appisa.cpp), on
// this machine or the file's own.
#include <algorithm>
#include <cstdlib>
#include <mutex>
#include <thread>

#include "addrsrc.hpp"
#include "app.hpp"
#include "builds.hpp"
#include "cmakeproj.hpp"
#include "asm.hpp"
#include "build.hpp"
#include "asmtab.hpp"
#include "gpukit.hpp"
#include "isa.hpp"
#include "missing.hpp"
#include "fsio.hpp"
#include "remote.hpp"
#include "wake.hpp"

namespace blit {

// The assemblies being read, on threads of their own (a large file's is
// many megabytes): each tab's when it is read, for the main thread.
struct AsmMade {
    u64 id = 0;
    AsmView v;
    std::vector<KernelResources> res;
};
struct AsmWork {
    std::mutex mu;
    std::vector<AsmMade> done;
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
                 AsmKind kind = AsmKind::kAssembly, const std::vector<std::string>& extra = {}, std::string* from = nullptr) {
    // (Another machine's: its databases read there, and named by its own paths.)
    std::string host, there;
    const bool far = split_remote(file, &host, &there);
    const std::string& named = far ? there : file;
    // (The active CMake configuration's first: its own database, else the one written from CMake's answer.)
    if (!root.empty() && !is_remote(root)) {
        const std::string build = cmake_active_build(root);
        for (const std::string& db : {build + "/compile_commands.json", cache_dir() + "/cmake/" + std::to_string(std::hash<std::string>{}(build)) + "/compile_commands.json"}) {
            std::string text;
            if (build.empty() || !fs_read(db, &text, 256u << 20)) continue;
            if (db_seen && db_seen->empty()) *db_seen = db;
            if (asm_command(text, named, argv, dir, kind, extra)) { if (from) *from = build; return true; }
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
            if (asm_command(text, named, argv, dir, kind, extra)) { if (from) *from = parent_of(db); return true; }
        }
        if (at == root || at == "/") break;
        const std::string up = parent_of(at);
        if (up == at) break;
        at = up;
    }
    if (db_seen) return false;  // (asked only whether a database has it)
    const std::string ext = file.substr(std::min(file.size(), file.find_last_of('.') + 1));
    const bool c = ext == "c", cpp = ext == "cpp" || ext == "cc" || ext == "cxx" || ext == "c++" || ext == "mm";
    *dir = parent_of(named);
    if (from) from->clear();  // (no build's: the plain compiler's)
    if (ext == "hip") {  // (ROCm's compiler driver: its own include paths and libraries)
        if (kind == AsmKind::kPreprocessed) *argv = {"hipcc", "-x", "hip", "-E", "-o", "-", named};
        else *argv = {"hipcc", "-x", "hip", "-S", "-g", "-O2", "-fno-asynchronous-unwind-tables", "-o", "-", named};
        argv->insert(argv->end() - 1, extra.begin(), extra.end());
        return true;
    }
    if (!c && !cpp && ext != "m") return false;
    if (kind == AsmKind::kPreprocessed) *argv = {c || ext == "m" ? "cc" : "c++", "-E", "-o", "-", named};
    else *argv = {c || ext == "m" ? "cc" : "c++", "-S", "-g", "-O2", "-fno-asynchronous-unwind-tables", "-o", "-", named};
    if (cpp) argv->insert(argv->begin() + 1, "-std=c++20");
    argv->insert(argv->end() - 1, extra.begin(), extra.end());
    return true;
}

// A comparison's column's command: the file's own options that say what
// its code is (-I, -D, -std, -O, -m, -f; from its database, else the plain
// compiler's), the column's compiler in place of its own, the column's
// options after them (so its -O3 is the one that counts), compiling the
// copy of the file's text. Run in the database's folder (its -I are from
// there), the file's own folder searched for its "" headers.
bool column_command(const AsmTab& t, const std::string& root, std::vector<std::string>* argv, std::string* dir) {
    std::vector<std::string> own, flags;
    std::string at;
    *dir = parent_of(t.path);
    if (!t.of.empty() && !is_remote(t.of) && command_for(t.of, root, &own, &at)) {
        *dir = at;
        for (size_t i = 1; i < own.size(); ++i) {
            const std::string& w = own[i];
            if ((w == "-I" || w == "-isystem" || w == "-D") && i + 1 < own.size()) {
                flags.push_back(w);
                flags.push_back(own[++i]);
            } else if (w.starts_with("-I") || w.starts_with("-D") || w.starts_with("-std=") || w.starts_with("-O") || w.starts_with("-m") || w.starts_with("-f")) {
                flags.push_back(w);
            }
        }
    }
    const bool clang = t.cc.find("clang") != std::string::npos;
    argv->assign({t.cc});
    for (const std::string& f : flags)
        if (!(clang && (f.starts_with("-fconcepts-diagnostics") || f == "-fno-fat-lto-objects"))) argv->push_back(f);
    if (std::ranges::none_of(flags, [](const std::string& f) { return f.starts_with("-O"); })) argv->emplace_back("-O2");
    if (!t.of.empty()) argv->push_back("-iquote"), argv->push_back(parent_of(t.of));
    argv->insert(argv->end(), t.extra.begin(), t.extra.end());
    for (const char* w : {"-S", "-g", "-o", "-", "-fno-asynchronous-unwind-tables", "-w"}) argv->emplace_back(w);
    if (!clang) argv->emplace_back("-fno-dwarf2-cfi-asm");
    argv->push_back(t.path);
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

// (A compiler on the PATH: its full path, "" for none.)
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

}  // namespace

// Whether a compile_commands.json clangd would find has a command for the
// file (as command_for looks): 1 yes, 0 one is there without it (*db which), -1 none is there.
int compile_command_known(const std::string& file, const std::string& root, std::string* db) {
    std::vector<std::string> argv;
    std::string dir, seen;
    // (A file named from the current folder, "./build/...": whole, as the database's entries are.)
    const std::string whole = is_remote(file) ? file : full_path(file);
    if (command_for(whole, root.empty() || is_remote(root) ? root : full_path(root), &argv, &dir, &seen)) return 1;
    if (db) *db = seen;
    return seen.empty() ? -1 : 0;
}

// The compile_commands.json clangd would find for a file (as command_for
// looks), whether it has the file or not: "" for none (appclang.cpp).
std::string compile_database_path(const std::string& file, const std::string& root) {
    std::vector<std::string> argv;
    std::string dir, seen;
    command_for(file, root, &argv, &dir, &seen);
    return seen;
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
    if (src.ed.path.empty() || src.read_only) return notify("Not a file the compiler can be run on");
    const std::string path = full_path(src.ed.path);
    for (const std::unique_ptr<Pane>& p : panes_)
        for (size_t i = 0; i < p->docs.size(); ++i)
            if (p->docs[i]->asmv && p->docs[i]->asmv->source == src.id && p->docs[i]->asmv->kind == kind && p->docs[i]->asmv->cc.empty()) {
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
    d->title = (preprocessed ? "Preprocessed: " : path.ends_with(".hip") ? "ISA: " : "Assembly: ") + path.substr(path.find_last_of('/') + 1);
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
    if (!t.program.empty()) return isa_binary_ask(d);  // (a program's code objects)
    if (!t.listing.empty()) {  // (a listing kept by another compiler, Triton's: read as it is)
        t.asking = true;
        return asm_run(d, true, {"cat", t.listing}, t.listing.substr(0, t.listing.find_last_of('/')));
    }
    t.asking = true;
    if (d.ed.buf.size() == 0)  // (its tab empty until the compiler is done: said what it waits for)
        notify("Compiling " + t.path.substr(t.path.find_last_of('/') + 1) + (t.kind == AsmKind::kAssembly ? " for its assembly\xE2\x80\xA6" : "\xE2\x80\xA6"));
    const u64 id = d.id;
    if (!t.cc.empty()) {  // (a comparison's column: the file's text as it is now, by its compiler)
        std::string err;
        const Doc* src = find_doc(t.source);
        if (!src || !fs_write(t.path, src->ed.buf.text(0, src->ed.buf.size()), &err)) {
            t.asking = false;
            debug_tab_fill(d, src ? "Cannot write " + t.path + ": " + err : std::string("Its file is no longer open."), {0}, {4}, 0, 0);
            return;
        }
        std::vector<std::string> argv;
        std::string dir;
        const bool ok = column_command(t, build_root(), &argv, &dir);
        return asm_run(d, ok, std::move(argv), std::move(dir));
    }
    if (t.kind == AsmKind::kAssembly && t.listing.empty() && t.path.ends_with(".hip")) t.gpu = true;  // (the GPU's, as asm_run will find: said at once, its command still to come)
    {
        // Its compile_commands.json read (another machine's there) on a
        // worker: a big project's is tens of MB of JSON, and the main thread
        // waits on no machine and no such read.
        if (!asm_work_) asm_work_ = std::make_shared<AsmWork>();
        ++asm_work_->reading;
        asm_work_->threads.emplace_back([this, id, path = t.path, root = build_root(), kind = t.kind, extra = t.extra] {
            std::vector<std::string> argv;
            std::string dir, from;
            const bool ok = command_for(path, root, &argv, &dir, nullptr, kind, extra, &from);
            main_.post([this, id, ok, argv = std::move(argv), dir = std::move(dir), from = std::move(from)]() mutable {
                if (asm_work_ && asm_work_->reading) --asm_work_->reading;
                Doc* const tab = find_doc(id);
                if (tab && tab->asmv) tab->asmv->from = std::move(from);
                if (tab && tab->asmv) asm_run(*tab, ok, std::move(argv), std::move(dir));
            });
        });
    }
}

// The tab's command found (or not): run on the file's machine. A HIP file's
// made into the GPU's alone, for one architecture, with its kernels'
// resources said (isa.hpp).
void App::asm_run(Doc& d, bool found, std::vector<std::string> argv, std::string dir) {
    AsmTab& t = *d.asmv;
    if (!found) {
        t.asking = false;
        debug_tab_fill(d, "No compiler command for this file.", {0}, {4}, 0, 0);
        return;
    }
    std::string host, there;
    const bool far = split_remote(t.path, &host, &there);
    // (The tab's heading says whose command it is: the build folder whose
    // compile_commands.json had the file (an ASan build's assembly is full
    // of its checks), or the plain compiler's, with its -O.)
    {
        const std::string file = t.path.substr(t.path.find_last_of('/') + 1);
        std::string whose = t.from;
        if (!whose.empty()) {
            const std::string root = build_root();
            if (!root.empty() && whose.starts_with(root + "/")) whose = whose.substr(root.size() + 1);
            else whose = whose.substr(whose.find_last_of('/') + 1);
        } else if (!argv.empty()) {
            whose = argv[0].substr(argv[0].find_last_of('/') + 1);
            for (const std::string& a : argv)
                if (a.starts_with("-O")) whose += " " + a;
        }
        const std::string head = t.kind == AsmKind::kPreprocessed ? "Preprocessed: " : "Assembly: ";
        if (!t.gpu && !t.path.ends_with(".hip")) d.title = head + file + (whose.empty() ? std::string() : " (" + whose + ")");
        if (!t.cc.empty()) {  // (a comparison's column: its compiler and its options)
            d.title = t.cc;
            for (const std::string& w : t.extra) d.title += " " + w;
        }
    }
    t.gpu = !t.listing.empty() || (t.kind == AsmKind::kAssembly && hip_command(argv, far ? there : t.path));  // (a HIP file preprocessed: as C++ is)
    if (t.gpu && t.listing.empty()) {
        const std::string want = !t.arch.empty() ? t.arch : !cfg_.gpu_arch.empty() ? cfg_.gpu_arch : gpu_project_arch();  // (the project's first architecture, where blit.opt.gpu.arch names none)
        hip_device_command(&argv, want, &t.archs, &t.arch);
        argv = with_rocm_path(std::move(argv));
        d.title = "ISA: " + t.path.substr(t.path.find_last_of('/') + 1) + " (" + t.arch + ")";
        dirty_ = true;
    }
    t.argv = argv;
    const u64 id = d.id;
    host_run(host, std::move(argv), dir, [this, id, host, dir](int code, const std::string& out, const std::string& err) {
        Doc* const tab = find_doc(id);
        if (!tab || !tab->asmv) return;
        AsmTab& a = *tab->asmv;
        if (code != 0) {
            std::string why = err.empty() ? out : err;
            if (why.empty()) why = code < 0 ? "The compiler could not be run." : "The compiler failed.";
            if (code == 127 && a.gpu) why = not_installed("hipcc", host) + " (nor in /opt/rocm/bin)\n" + why;
            if (a.gpu && a.arch == "native" && (why.find("native") != std::string::npos || why.find("cannot determine") != std::string::npos))
                why = "No GPU found on " + machine_name(host) + " to compile for: blit.opt.gpu.arch names one (gfx942, gfx1100, ...)\n" + why;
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
        std::string host2, there2;
        const bool far2 = split_remote(a.path, &host2, &there2);
        asm_work_->threads.emplace_back([w = asm_work_.get(), id, out, err, gpu = a.gpu, kind = a.kind, demangle = !a.mangled, path = far2 ? there2 : a.path, prefix = far2 ? remote_prefix(host2) : std::string(), dir] {
            AsmMade m;
            m.id = id;
            m.v = kind == AsmKind::kPreprocessed ? read_preprocessed(out, path) : read_asm(out, path, demangle && !gpu);  // (an ISA tab's kernels by their own names, as its resources and samples name them)
            if (gpu) {
                // Each kernel's resources: the remarks (with their places), then the metadata's counts.
                m.res = read_resource_remarks(err);
                merge_resources(&m.res, read_amdgpu_metadata(out));
                for (KernelResources& r : m.res)
                    if (!r.file.empty()) r.file = prefix + (r.file.starts_with('/') ? r.file : dir + "/" + r.file);
            }
            {
                std::lock_guard lock(w->mu);
                w->done.push_back(std::move(m));
            }
            post_wake(Wake::kAsm);
        });
    });
}

// The assemblies read since last time: in their tabs.
void App::asm_take() {
    if (!asm_work_) return;
    AsmWork& w = *asm_work_;
    std::vector<AsmMade> done;
    {
        std::lock_guard lock(w.mu);
        done.swap(w.done);
    }
    w.reading -= std::min(w.reading, done.size());
    if (!w.reading) w.threads.clear();  // (each has ended, or is about to)
    for (AsmMade& m : done) {
        AsmView& v = m.v;
        Doc* const tab = find_doc(m.id);
        if (!tab || !tab->asmv) continue;
        AsmTab& a = *tab->asmv;
        a.asking = false;
        const bool plain = a.kind == AsmKind::kPreprocessed && !v.text.empty();
        if (v.text.empty()) v.text = "(no code)", v.line = {0}, v.off = {0}, v.style = {4};
        if (a.gpu) {
            a.res = std::move(m.res);
            isa_resources_seen(a.res);
            a.made = std::move(v);
            a.samples = nullptr;
            isa_fill(*tab);
        } else {
            a.line = std::move(v.line);
            debug_tab_fill(*tab, std::move(v.text), std::move(v.off), std::move(v.style), -1, 0);
            if (plain) {  // (coloured as its language, not by marks of its own)
                tab->marks.reset();
                set_language(*tab, tab->lang);
            }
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
            if (d->asmv && (d->asmv->path == full || d->asmv->of == full)) asm_ask(*d);
}

// The lines that go with the cursor's: in each assembly tab on show, those
// of its file's cursor line (when the file is the front tab); with an
// assembly tab in front, the line of its cursor line in the file and those
// of that line in the file's other assembly tabs (a comparison's columns,
// each compiler's code for that line). The first of them brought into view
// when the cursor goes to another line.
void App::asm_marks(FrameDesc& fd) {
    if (!pane_ || !pane_->doc || focus_view_ >= fd.view_count) return;
    Doc& front = *pane_->doc;
    const u64 cur = front.ed.buf.line_of(front.ed.cursor());
    u64 source = 0;  // the file, and its line (from 1) the marks are of
    u32 line = 0;
    if (front.asmv) {
        source = front.asmv->source;
        if (cur < front.asmv->line.size()) line = front.asmv->line[cur];
    } else {
        source = front.id;
        line = static_cast<u32>(cur + 1);
    }
    std::vector<Doc*> tabs;  // (the file's assembly tabs on show)
    u64 revs = 0;
    for (const std::unique_ptr<Pane>& p : panes_)
        if (p->doc && p->doc->asmv && source && p->doc->asmv->source == source && std::ranges::find(tabs, p->doc) == tabs.end()) {
            tabs.push_back(p->doc);
            revs = revs * 1000003 + p->doc->ed.revision() * 31 + p->doc->asmv->line.size();
        }
    if (tabs.empty()) return;
    const std::array<u64, 4> seen{front.id, cur, revs, tabs.size()};
    const bool moved = seen != asm_seen_;
    // (Seen once both are in view: a tab just made and filled is not drawn
    // in a split yet on the frame its text comes, and would not be brought
    // to the cursor's lines when it is.)
    bool both = false;
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi)
        if (const Doc* d = find_doc(fd.views[vi].grid.doc); d && std::ranges::find(tabs, d) != tabs.end() && vi != focus_view_) both = true;
    if (both || front.asmv) asm_seen_ = seen;
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        Doc* d = find_doc(g.doc);
        if (!d || !line) continue;
        std::vector<GridDeco>& out = asm_decos_[vi];
        out.assign(g.decos.begin(), g.decos.end());
        u64 first = ~0ull;
        if (std::ranges::find(tabs, d) != tabs.end()) {
            const AsmTab& t = *d->asmv;
            for (size_t k = 0; k < t.line.size() && k < d->ed.buf.line_count(); ++k)
                if (t.line[k] == line) {
                    if (first == ~0ull) first = k;
                    if (k >= g.top_line && k < g.bottom()) out.push_back({k, 0, std::max<u32>(1, d->ed.col_between(d->ed.buf.line_start(k), d->ed.line_end(k))), kDecoMatch});
                }
        } else if (d->id == source && front.asmv) {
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
        // (Brought into view in the other splits, a third of the way down.)
        if (!moved || first == ~0ull || vi == focus_view_ || (first >= g.top_line && first < g.bottom())) continue;
        for (const std::unique_ptr<Pane>& p : panes_) {
            if (p->doc != d || p.get() == pane_) continue;
            Pane* const keep = pane_;
            pane_ = p.get();
            const double ch = text_ch(), vh = view_h();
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
    if (arg == "columns") {  // (a comparison's: each column's title, and its lines of the file's cursor line; "asking" while one is made)
        std::string out;
        for (const std::unique_ptr<Pane>& p : panes_)
            for (const std::shared_ptr<Doc>& d : p->docs) {
                if (!d->asmv || d->asmv->cc.empty()) continue;
                const AsmTab& t = *d->asmv;
                if (t.asking) return "asking";
                const Doc* src = find_doc(t.source);
                const u32 line = src ? static_cast<u32>(src->ed.buf.line_of(src->ed.cursor()) + 1) : 0;
                u32 n = 0;
                for (const u32 l : t.line) n += l == line;
                out += (out.empty() ? "" : " | ") + d->title + ": " + (t.line.empty() ? d->ed.buf.text(0, d->ed.line_end(0)) : std::to_string(n) + (n == 1 ? " line" : " lines"));
            }
        return out.empty() ? "no columns" : out;
    }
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
    Doc* column = nullptr;  // (a comparison's, where the file has no assembly tab of its own)
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& x : p->docs)
            if (x->asmv && x->asmv->source == d->id) {
                if (x->asmv->cc.empty()) return x.get();
                if (!column) column = x.get();
            }
    return column;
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
        builds().build_command(parent_of(path), script, title);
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
    builds().build_command(parent_of(path), "sh " + sh_word(file), title);
}

// ---------------------------------------------------------------- compilers compared

// The C and C++ compilers on the PATH, versioned ones too (g++-14, clang++-18).
std::vector<std::string> App::compilers_found() {
    std::vector<std::string> found;
    for (const char* base : {"g++", "clang++", "gcc", "clang", "c++", "cc"}) {
        if (!on_path(base).empty()) found.emplace_back(base);
        for (int v = 30; v >= 9; --v)
            if (!on_path(std::string(base) + "-" + std::to_string(v)).empty()) found.push_back(std::string(base) + "-" + std::to_string(v));
    }
    return found;
}

// "Compare compilers' assembly…": two to start with; "Add a compiler to the
// comparison…" adds a column (another compiler, or one already there with
// other options: g++ -O0 beside g++ -O3), "Remove the compiler from the
// comparison" takes one out, and "Change the compiler's options…" in a
// column changes its options. Each column is an assembly tab of the file
// (appasm.cpp), made from its text as it is, again when it is saved, and
// linked to it and to the other columns line by line as that tab is.
void App::compilers_compare() {
    Doc& d = *pane_->doc;
    if (d.term || d.read_only || d.asmv) return notify("Compare compilers: in a C or C++ file (or a scratch buffer)", 1);
    const std::vector<std::string> found = compilers_found();
    if (found.size() < 2) return notify("Fewer than two compilers on the PATH (one compiler with two sets of options: Add a compiler to the comparison\xE2\x80\xA6)", 1);
    find_choose_item("The first compiler", found, [this, found](int i) {
        if (i < 0) return;
        const std::string first = found[static_cast<size_t>(i)];
        std::vector<std::string> rest;
        for (const std::string& c : found)
            if (c != first) rest.push_back(c);
        find_choose_item("Beside " + first + ", the compiler", rest, [this, first, rest](int k) {
            if (k < 0) return;
            compilers_compare_with({first, rest[static_cast<size_t>(k)]});
        });
    });
}

// One column more for the file: an assembly tab with the compiler (and
// these options of its own), in a split to the right of `left`.
Doc* App::compilers_column(Doc& src, const std::string& cc, const std::vector<std::string>& extra, Pane* left) {
    const std::string& path = src.ed.path;
    const size_t dot = path.find_last_of('.'), slash = path.find_last_of('/');
    const std::string ext = path.empty() || dot == std::string::npos || (slash != std::string::npos && dot < slash) ? std::string(".cpp") : path.substr(dot);
    const std::string dir = cache_dir() + "/compilers";
    std::string err;
    if (!fs_mkdirs(dir, &err)) return notify("Cannot make " + dir + ": " + err, 2), nullptr;
    Pane* const editing = pane_;
    Pane* into = split_pane(left, kEdgeRight);
    if (!into) into = left;
    pane_ = into;
    Doc* tab = add_doc(pane_->tab + 1);
    tab->title = cc;
    tab->read_only = true;
    tab->asmv = std::make_shared<AsmTab>();
    AsmTab& t = *tab->asmv;
    t.source = src.id;
    t.cc = cc;
    t.extra = extra;
    t.of = path.empty() || is_remote(path) ? std::string() : full_path(path);
    t.path = dir + "/" + std::to_string(src.id) + "-" + std::to_string(tab->id) + ext;  // (the file's text, written there each time it is made)
    for (size_t i = 0; i < pane_->docs.size(); ++i)
        if (pane_->docs[i].get() == tab) tab_show(i);
    pane_ = editing;
    asm_ask(*tab);
    return tab;
}

// The file in front (as it is, saved or not) made into assembly by each
// compiler, side by side, each in a split to the right of the one before.
void App::compilers_compare_with(const std::vector<std::string>& compilers) {
    Doc& d = *pane_->doc;
    if (d.term || d.asmv) return notify("Compare compilers: in a C or C++ file (or a scratch buffer)", 1);
    if (is_remote(d.ed.path)) return notify("Compare compilers: a file on this machine (its compilers are this machine's)", 1);
    Pane* const editing = pane_;
    Pane* left = editing;
    for (const std::string& cc : compilers) {
        Doc* tab = compilers_column(d, cc, {}, left);
        if (!tab) break;
        if (Pane* p = nullptr; find_doc(tab->id, &p)) left = p;
    }
    focus_pane(editing);
    pane_ = editing;
    std::string names;
    for (size_t i = 0; i < compilers.size(); ++i) names += (i == 0 ? "" : i + 1 == compilers.size() ? " and " : ", ") + compilers[i];
    notify("The assembly of " + names + ", side by side (made again when the file is saved; Add a compiler to the comparison\xE2\x80\xA6 for more)");
}

// A column more: a compiler (one already there too, for other options),
// then its options besides the file's own (-O3, -march=native, -DNDEBUG).
// The file in front, or the one whose column is in front.
void App::compilers_add(const std::string& cc, const std::string& options) {
    Doc* src = pane_->doc->asmv ? find_doc(pane_->doc->asmv->source) : pane_->doc;
    if (!src || src->term || src->asmv) return notify("Add a compiler to the comparison: in a C or C++ file, or one of its columns", 1);
    if (is_remote(src->ed.path)) return notify("Compare compilers: a file on this machine (its compilers are this machine's)", 1);
    if (cc.empty()) {
        const std::vector<std::string> found = compilers_found();
        if (found.empty()) return notify("No C or C++ compiler on the PATH", 1);
        return find_choose_item("The compiler to add", found, [this, found, id = src->id](int i) {
            if (i < 0) return;
            const std::string pick = found[static_cast<size_t>(i)];
            find_choose(kFindInput, pick + "'s options (besides the file's own; none: as they are)", {}, [this, pick, id](const std::string& typed) {
                Doc* s = find_doc(id);
                if (!s) return;
                Pane* p = nullptr;
                if (find_doc(id, &p)) focus_pane(p);
                compilers_add(pick, typed);
            });
        });
    }
    std::vector<std::string> extra = command_words(options);
    // (To the right of the file's last column, else of the file.)
    Pane* left = nullptr;
    Pane* home = nullptr;
    find_doc(src->id, &home);
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& x : p->docs)
            if (x->asmv && x->asmv->source == src->id && !x->asmv->cc.empty()) left = p.get();
    Pane* const editing = pane_;
    Doc* tab = compilers_column(*src, cc, extra, left ? left : home ? home : pane_);
    focus_pane(editing);
    pane_ = editing;
    if (tab) notify("Added " + tab->title + " to the comparison");
}

// The column in front taken out (its tab closed, and its split if it was
// the only tab there); with the file in front, one of its columns chosen.
void App::compilers_remove() {
    Doc& d = *pane_->doc;
    auto close = [this](u64 id) {
        Pane* p = nullptr;
        size_t at = 0;
        if (!find_doc(id, &p, &at)) return;
        Pane* const keep = pane_;
        pane_ = p;
        const std::string title = p->docs[at]->title;
        tab_close(at, true);
        bool still = false;
        for (const std::unique_ptr<Pane>& q : panes_) still |= q.get() == keep;
        if (still && keep != p) pane_ = keep;
        notify("Took " + title + " out of the comparison");
    };
    if (d.asmv && !d.asmv->cc.empty()) return close(d.id);
    std::vector<u64> ids;
    std::vector<std::string> names;
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& x : p->docs)
            if (x->asmv && x->asmv->source == d.id && !x->asmv->cc.empty()) ids.push_back(x->id), names.push_back(x->title);
    if (ids.empty()) return notify("No compilers compared for this file (Compare compilers' assembly\xE2\x80\xA6)", 1);
    if (ids.size() == 1) return close(ids[0]);
    find_choose_item("Take out of the comparison", names, [ids, close](int i) {
        if (i >= 0) close(ids[static_cast<size_t>(i)]);
    });
}

}  // namespace blit

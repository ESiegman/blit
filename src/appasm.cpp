// A file's assembly in a tab beside it ("Show the assembly"): made by its
// compiler (with the file's command from compile_commands.json, or plainly
// with cc or c++), made again each time the file is saved, and linked to it
// line by line: the lines of one that the other's cursor line is of are
// marked, and brought into view. A HIP file's is its GPU kernels' ISA, made
// by a device-only compile for one architecture (isa.hpp; the ISA tab's
// own parts are in appisa.cpp), on this machine or the file's own.
#include <algorithm>
#include <mutex>
#include <thread>

#include "app.hpp"
#include "cmakeproj.hpp"
#include "asm.hpp"
#include "asmtab.hpp"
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
bool command_for(const std::string& file, const std::string& root, std::vector<std::string>* argv, std::string* dir, std::string* db_seen = nullptr) {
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
            if (asm_command(text, named, argv, dir)) return true;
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
            if (asm_command(text, named, argv, dir)) return true;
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
    if (ext == "hip") {  // (ROCm's compiler driver: its own include paths and libraries)
        *argv = {"hipcc", "-x", "hip", "-S", "-g", "-O2", "-fno-asynchronous-unwind-tables", "-o", "-", named};
        return true;
    }
    if (!c && !cpp && ext != "m") return false;
    *argv = {c || ext == "m" ? "cc" : "c++", "-S", "-g", "-O2", "-fno-asynchronous-unwind-tables", "-o", "-", named};
    if (cpp) argv->insert(argv->begin() + 1, "-std=c++20");
    return true;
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
void App::asm_open() {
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
            if (p->docs[i]->asmv && p->docs[i]->asmv->source == src.id) {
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
    d->title = (path.ends_with(".hip") ? "ISA: " : "Assembly: ") + path.substr(path.find_last_of('/') + 1);
    d->read_only = true;
    d->asmv = std::make_shared<AsmTab>();
    d->asmv->source = id;
    d->asmv->path = path;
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
    t.asking = true;
    const u64 id = d.id;
    std::string host, there;
    if (split_remote(t.path, &host, &there)) {
        // Another machine's: its compile_commands.json read there, on a worker (the main thread waits on no machine).
        if (!asm_work_) asm_work_ = std::make_shared<AsmWork>();
        ++asm_work_->reading;
        asm_work_->threads.emplace_back([this, id, path = t.path, root = build_root()] {
            std::vector<std::string> argv;
            std::string dir;
            const bool ok = command_for(path, root, &argv, &dir);
            {
                std::lock_guard lock(later_mu_);
                later_.push_back([this, id, ok, argv = std::move(argv), dir = std::move(dir)]() mutable {
                    if (asm_work_ && asm_work_->reading) --asm_work_->reading;
                    Doc* const tab = find_doc(id);
                    if (tab && tab->asmv) asm_run(*tab, ok, std::move(argv), std::move(dir));
                });
            }
            post_wake(Wake::kRemote);
        });
        return;
    }
    std::vector<std::string> argv;
    std::string dir;
    const bool ok = command_for(t.path, build_root(), &argv, &dir);
    asm_run(d, ok, std::move(argv), std::move(dir));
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
    t.gpu = hip_command(argv, far ? there : t.path);
    if (t.gpu) {
        const std::string want = t.arch.empty() ? cfg_.gpu_arch : t.arch;
        hip_device_command(&argv, want, &t.archs, &t.arch);
        argv = with_rocm_path(std::move(argv));
        d.title = "ISA: " + t.path.substr(t.path.find_last_of('/') + 1) + " (" + t.arch + ")";
        dirty_ = true;
    }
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
        asm_work_->threads.emplace_back([w = asm_work_.get(), id, out, err, gpu = a.gpu, path = far2 ? there2 : a.path, prefix = far2 ? remote_prefix(host2) : std::string(), dir] {
            AsmMade m;
            m.id = id;
            m.v = read_asm(out, path);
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
// as "file line: assembly lines (from 1)", or (none made) what the tab says.
std::string App::asm_dump() {
    for (const std::unique_ptr<Pane>& p : panes_)
        for (const std::shared_ptr<Doc>& d : p->docs) {
            if (!d->asmv) continue;
            const AsmTab& t = *d->asmv;
            if (t.asking) return "asking";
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

}  // namespace blit

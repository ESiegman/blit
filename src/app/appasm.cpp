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
// A GPU's source (HIP, CUDA, Metal, a shading language) is shown as its
// kernels' code, made for one architecture by its vendor's adapter
// (gpucode.hpp; the ISA tab's own parts are in appisa.cpp), on this machine
// or the file's own.
// "Show the compiler's IR beside the file": the same tab, of any IR there
// is an adapter for (ir.hpp), by the file's own compiler where it makes that
// one, else by one on its machine that does, given the file's own options.
// A compiler's syntax tree is one of those tabs too (syntaxtree.hpp), linked
// to the file by the piece of it each node is of rather than by lines.
// "Show the source, its IR and its assembly side by side": two of those tabs,
// the assembly made by the compiler that made the IR, so that it is that
// IR's. Lines go together by the places they are of (lineplaces.hpp).
#include <algorithm>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <unordered_set>
#include <utility>

#include <sys/stat.h>


#include "addrsrc.hpp"
#include "appasm.hpp"
#include "builds.hpp"
#include "cmakeproj.hpp"
#include "bazel.hpp"
#include "asm.hpp"
#include "build.hpp"
#include "asmtab.hpp"
#include "doc.hpp"
#include "gpucode.hpp"
#include "gpukit.hpp"
#include "shell.hpp"
#include "ir.hpp"
#include "isa.hpp"
#include "missing.hpp"
#include "fsio.hpp"
#include "paths.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "strutil.hpp"
#include "triton.hpp"

namespace blit {

// The assemblies being read, on threads of their own (a large file's is
// many megabytes): each tab's when it is read, for the main thread.
struct AsmMade {
    u64 id = 0;
    LinePlaces places;
    AsmView v;
    std::vector<IrSpan> span;  // (a syntax tree's)
    std::vector<KernelResources> res;
    std::string arch;          // (a GPU's code: the architecture it says it is for)
    GpuChecked checked;        // (and what there is to say of its kernels)
};

namespace {

// Whether a compilation database on this machine has a command for `file`
// (its name as the database has it): 1 yes, 0 no, -1 it cannot be read.
// The files of the last few databases are kept, by when they were written,
// so that each file opened does not have all of a large one read again;
// asked for by several threads at once, it is read by one.
int database_has(const std::string& db, const std::string& file) {
    struct Kept {
        std::string db;
        i64 stamp = 0;
        u64 size = 0;
        std::shared_ptr<const std::unordered_set<std::string>> files;
    };
    static std::mutex mu;
    static std::vector<Kept> kept;  // (the one used last first)
    struct stat st{};
    if (::stat(db.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return -1;
    const i64 stamp = file_stamp(db);
    const u64 size = static_cast<u64>(st.st_size);
    std::lock_guard lock(mu);
    if (const auto it = std::ranges::find(kept, db, &Kept::db); it != kept.end()) {
        std::rotate(kept.begin(), it, it + 1);
        if (kept[0].stamp == stamp && kept[0].size == size) return kept[0].files->contains(file);
        kept.erase(kept.begin());
    }
    std::string text;
    if (!fs_read(db, &text, 256u << 20)) return -1;
    auto files = std::make_shared<std::unordered_set<std::string>>();
    for (CompileCommand& c : compile_commands_read(text))
        if (!c.words.empty()) files->insert(std::move(c.file));
    const bool has = files->contains(file);
    kept.insert(kept.begin(), {db, stamp, size, std::move(files)});
    if (kept.size() > 8) kept.pop_back();
    return has;
}

// The command that makes `file`'s assembly: its own from a
// compile_commands.json in its folder or one above it (or in a build folder
// of one, or one level into that: a preset's build/debug; the one its
// .clangd names first), else the plain compiler for its kind. False: not a
// file that has one. (db_seen: only whether a database has it is asked, not
// its command, and this is the one that has it, or with false the first there is; from: the
// build folder it is of.)
bool command_for(const std::string& file, const std::string& root, std::vector<std::string>* argv, std::string* dir, std::string* db_seen = nullptr,
                 AsmKind kind = AsmKind::kAssembly, const std::vector<std::string>& extra = {}, std::string* from = nullptr) {
    // (Another machine's: its databases read there, and named by its own paths.)
    std::string host, there;
    const bool far = split_remote(file, &host, &there);
    const std::string& named = far ? there : file;
    // (True: it has the file's command, `argv`, unless only that is asked.)
    const auto has_command = [&](const std::string& db) {
        if (!is_remote(db)) {
            const int has = database_has(db, named);
            if (has >= 0 && db_seen && db_seen->empty()) *db_seen = db;
            if (has != 1) return false;
            if (db_seen) return true;
        }
        std::string text;
        if (!fs_read(db, &text, 256u << 20)) return false;
        if (db_seen && db_seen->empty()) *db_seen = db;
        return asm_command(text, named, argv, dir, kind, extra);
    };
    const auto found_in = [&](const std::string& db, const std::string& build) {
        if (db_seen) *db_seen = db;
        if (from) *from = build;
        return true;
    };
    // (The active CMake configuration's first: its own database, else the one written from CMake's answer.)
    if (!root.empty() && !is_remote(root)) {
        const std::string build = cmake_active_build(root);
        for (const std::string& db : {build + "/compile_commands.json", cache_dir() + "/cmake/" + std::to_string(std::hash<std::string>{}(build)) + "/compile_commands.json"}) {
            if (!build.empty() && has_command(db)) return found_in(db, build);
        }
        // (Then the one made of what Bazel said: appbazel.cpp.)
        if (const std::string made = bazel_db_made(root); build.empty() && !made.empty())
            if (has_command(made + "/compile_commands.json")) return found_in(made + "/compile_commands.json", made);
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
            if (has_command(db)) return found_in(db, parent_of(db));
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
        if (kind == AsmKind::kIr) return *argv = {"hipcc", "-x", "hip", "-O2", named}, true;
        if (kind == AsmKind::kPreprocessed) *argv = {"hipcc", "-x", "hip", "-E", "-o", "-", named};
        else *argv = {"hipcc", "-x", "hip", "-S", "-g", "-O2", "-fno-asynchronous-unwind-tables", "-o", "-", named};
        argv->insert(argv->end() - 1, extra.begin(), extra.end());
        return true;
    }
    if (!c && !cpp && ext != "m") return false;
    if (kind == AsmKind::kIr) *argv = {c || ext == "m" ? "cc" : "c++", "-O2", named};
    else if (kind == AsmKind::kPreprocessed) *argv = {c || ext == "m" ? "cc" : "c++", "-E", "-o", "-", named};
    else *argv = {c || ext == "m" ? "cc" : "c++", "-S", "-g", "-O2", "-fno-asynchronous-unwind-tables", "-o", "-", named};
    if (cpp) argv->insert(argv->begin() + 1, "-std=c++20");
    if (kind == AsmKind::kIr) return true;  // (what is asked for besides: put last by ir_make_command)
    argv->insert(argv->end() - 1, extra.begin(), extra.end());
    return true;
}

// A comparison's column's command: the file's own options that say what
// its code is (-I, -D, -std, -O, -m, -f; from its database, else the plain
// compiler's), the column's compiler in place of its own, the column's
// options after them (so its -O3 is the one that counts), compiling the
// copy of the file's text. Run in the database's folder (its -I are from
// there), the file's own folder searched for its "" headers. (A worker's
// call: it reads the database.)
struct Column {
    std::string of, path, cc;  // the file compared, the copy of its text, the compiler
    std::vector<std::string> extra;
};
void column_command(const Column& t, const std::string& root, std::vector<std::string>* argv, std::string* dir) {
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
}

// The heading of a file's tab until its command is known: what a GPU's vendor calls its code, else plainly.
std::string code_heading(const std::string& path) {
    const GpuVendor* const v = gpu_vendor_of({}, path);
    return (v ? v->forms.front() : std::string("Assembly")) + ": ";
}
// The same once it is made: its form, its file and its architecture.
std::string gpu_title(const AsmTab& t) {
    const std::string& of = t.program.empty() ? t.path : t.program;
    return t.vendor->forms[t.form] + ": " + of.substr(of.find_last_of('/') + 1) + (t.arch.empty() ? "" : " (" + t.arch + ")");
}

// What is said while a tab waits for its compiler, and taken down once it is done.
std::string compiling(const AsmTab& t) {
    if (t.pick) return "Compiling " + t.path.substr(t.path.find_last_of('/') + 1) + " to its IR\xE2\x80\xA6";
    return "Compiling " + t.path.substr(t.path.find_last_of('/') + 1) + (t.ir ? (t.ir->tree ? " for its " : " to ") + t.ir->name : t.kind == AsmKind::kAssembly ? " for its assembly" : "") + "\xE2\x80\xA6";
}

// A place in the sources: its file ("" for the one the tabs are made of) and its line, from 1.
struct Chosen {
    std::string file;
    u32 line = 0;
};

// The places a tab's line is of, from the innermost out to the calls it was inlined at.
std::vector<Chosen> places_of(const AsmTab& t, size_t row) {
    std::vector<Chosen> out;
    if (t.places.ends.empty()) {
        if (row < t.line.size() && t.line[row]) out.push_back({{}, t.line[row]});
    } else {
        for (const LinePlaces::Place& p : t.places.of(row)) out.push_back({t.places.files[p.file], p.line});
    }
    return out;
}

// Each of a tab's lines that is of a place.
template <class Each>
void each_line_of(const AsmTab& t, const Chosen& c, Each&& each) {
    if (t.places.ends.empty()) {
        if (c.file.empty() && c.line)
            for (size_t k = 0; k < t.line.size(); ++k)
                if (t.line[k] == c.line) each(k);
        return;
    }
    const LinePlaces::Place want{static_cast<u32>(std::ranges::find(t.places.files, c.file) - t.places.files.begin()), c.line};
    if (want.file == t.places.files.size()) return;
    for (size_t k = 0; k < t.places.ends.size(); ++k)
        if (std::ranges::contains(t.places.of(k), want)) each(k);
}

// What the tab in front has chosen, and the tabs on show it goes with.
struct Linked {
    std::vector<Chosen> at;   // the place, and the calls it was inlined at, out
    u64 source = 0;           // the file the tabs are made of (0: the one in front is a header of theirs)
    std::vector<Doc*> tabs;
};
std::string doc_path(const Doc& d) { return d.ed.path.empty() || is_remote(d.ed.path) ? d.ed.path : full_path(d.ed.path); }
Linked linked(const Doc& front, const std::vector<Doc*>& on_show) {
    Linked l;
    const u64 cur = front.ed.buf.line_of(front.ed.cursor());
    l.source = front.asmv ? front.asmv->source : front.id;
    for (Doc* d : on_show)
        if (d->asmv && l.source && d->asmv->source == l.source && !std::ranges::contains(l.tabs, d)) l.tabs.push_back(d);
    if (front.asmv) {
        l.at = places_of(*front.asmv, cur);
    } else if (!l.tabs.empty()) {
        l.at.push_back({{}, static_cast<u32>(cur + 1)});
    } else if (std::ranges::any_of(on_show, [](const Doc* d) { return d->asmv && !d->asmv->places.files.empty(); })) {
        // (A header in front: the tabs with code of it.)
        const std::string path = doc_path(front);
        for (Doc* d : on_show)
            if (d->asmv && !path.empty() && std::ranges::contains(d->asmv->places.files, path) && !std::ranges::contains(l.tabs, d)) l.tabs.push_back(d);
        l.source = 0;
        l.at.push_back({path, static_cast<u32>(cur + 1)});
    }
    return l;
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
void AsmFeature::asm_open(bool preprocessed) {
    const Doc& src = *docs_.front_doc();
    if (src.asmv) {
        if (Pane* p = layout_.tab_split(src.asmv->source)) {
            input_.keys_back(p);
            docs_.show_doc(src.asmv->source);
        }
        return;
    }
    tab_beside(preprocessed ? AsmKind::kPreprocessed : AsmKind::kAssembly, nullptr, 0);
}

// Such a tab of the front file (a kind, or an IR's form) shown, and made
// (`pick`: the IR its own compiler makes, in place of that one).
u64 AsmFeature::tab_beside(AsmKind kind, const IrAdapter* ir, size_t form, bool pick) {
    Doc& src = *docs_.front_doc();
    if (src.ed.path.empty() && !src.read_only) return status_.notify((pick ? "The IR" : ir ? ir->name : std::string("The assembly")) + " is made from the file on disk: save it first"), 0;
    if (src.ed.path.empty() || src.read_only) return status_.notify("Not a file the compiler can be run on"), 0;
    const std::string path = full_path(src.ed.path);
    Pane* had_in = nullptr;
    Doc* had = nullptr;
    layout_.each_tab_split([&](Pane* p, Doc& x, bool) {
        if (!had && x.asmv && x.asmv->source == src.id && x.asmv->kind == kind && x.asmv->ir == ir && (!ir || x.asmv->form == form) && x.asmv->cc.empty() && !x.asmv->remake) had_in = p, had = &x;
    });
    if (had) {
        Pane* const editing = input_.keys_split();
        layout_.split_lend(had_in);
        docs_.show_doc(had->id);
        input_.keys_back(editing);
        const u64 there = had->id;
        asm_ask(*had);
        return there;
    }
    const u64 id = src.id;
    Pane* const editing = input_.keys_split();
    Pane* into = layout_.split_beside(editing);
    if (!into) into = editing;
    layout_.split_lend(into);
    Doc* d = docs_.new_doc();
    d->title = (pick ? "IR: " : ir ? ir->forms[form] + ": " : kind == AsmKind::kPreprocessed ? "Preprocessed: " : code_heading(path)) + path.substr(path.find_last_of('/') + 1);
    d->read_only = true;
    d->asmv = std::make_shared<AsmTab>();
    d->asmv->source = id;
    d->asmv->path = path;
    d->asmv->kind = kind;
    d->asmv->ir = ir;
    d->asmv->form = form;
    d->asmv->pick = pick;
    if (ir) d->lang = ir->lang;
    if (kind == AsmKind::kPreprocessed) d->lang = src.lang.empty() ? docs_.doc_language(src) : src.lang;  // (coloured as its file is)
    const u64 made = d->id;
    docs_.show_doc(made);
    input_.keys_back(editing);
    asm_ask(*d);
    return made;
}

u64 AsmFeature::ir_tab() {
    Doc* const front = docs_.front_doc();
    if (!front) return 0;
    if (front->asmv ? front->asmv->ir && !front->asmv->ir->tree : front->has_own_text() && ir_adapter(front->syntax.language())) return front->id;
    const u64 source = front->asmv ? front->asmv->source : front->id;
    u64 had = 0;
    layout_.each_tab([&](const Doc& x, bool) {
        if (!had && x.asmv && x.asmv->source == source && x.asmv->cc.empty() && x.asmv->ir && !x.asmv->ir->tree) had = x.id;
    });
    if (had) return had;
    if (front->asmv) {  // (its assembly, say: beside the file itself)
        Pane* const p = layout_.tab_split(source);
        if (!p) return status_.notify("Its file is no longer open"), 0;
        input_.keys_back(p);
        docs_.show_doc(source);
    }
    Pane* const home = input_.keys_split();
    const u64 made = tab_beside(AsmKind::kIr, ir_choices(false).front().ir, 0, true);
    // (Room to its right for what is made of it: the three as wide as each other.)
    if (Pane* const in = made ? layout_.tab_split(made) : nullptr; in && in != home) layout_.split_share(in, 1.0f / 3);
    return made;
}


// "Show the source, its IR and its assembly side by side": the front file
// (or the one the tab in front is of), then a tab of its IR and one of its
// assembly, each in a split of its own to the right of the one before; those
// it has already are kept, the IR as it was chosen.
void AsmFeature::panes_open() {
    Doc* const front = docs_.front_doc();
    Doc* const src = front->asmv ? docs_.find_doc(front->asmv->source) : front;
    if (front->asmv && front->asmv->kernel) return triton_pick(true);
    if (!src || src->read_only || src->term) return status_.notify("Not a file the compiler can be run on");
    if (triton_source(*src)) return triton_pick(true);
    if (src->ed.path.empty()) return status_.notify("The IR and the assembly are made from the file on disk: save it first");
    Pane* const home = layout_.tab_split(src->id);
    if (!home) return;
    input_.keys_back(home);
    docs_.show_doc(src->id);
    const u64 id = src->id;
    const std::string path = full_path(src->ed.path), name = path.substr(path.find_last_of('/') + 1);
    u64 ir = 0, code = 0;
    layout_.each_tab([&](const Doc& x, bool) {
        if (!x.asmv || x.asmv->source != id || !x.asmv->cc.empty() || x.asmv->remake) return;
        if (x.asmv->ir && !x.asmv->ir->tree && !ir) ir = x.id;
        if (x.asmv->kind == AsmKind::kAssembly && x.asmv->program.empty() && x.asmv->listing.empty() && !code) code = x.id;
    });
    // A split of its own for each: one that shares another's is made again beside it.
    std::vector<Pane*> taken{home};
    auto pane = [&](u64* tab, float share) -> Doc* {
        if (Pane* const in = *tab ? layout_.tab_split(*tab) : nullptr; in && !std::ranges::contains(taken, in)) {
            taken.push_back(in);
            layout_.tab_shown_there(*tab);
            return nullptr;
        }
        Pane* const into = layout_.split_beside(taken.back());
        if (!into || std::ranges::contains(taken, into)) return *tab = 0, nullptr;
        layout_.split_share(into, share);
        const u64 old = std::exchange(*tab, 0);
        taken.push_back(into);
        layout_.split_lend(into);
        Doc* const d = docs_.new_doc();
        d->read_only = true;
        d->asmv = std::make_shared<AsmTab>();
        if (const Doc* was = old ? docs_.find_doc(old) : nullptr) *d->asmv = *was->asmv, d->asmv->asking = d->asmv->again = d->asmv->looking = d->asmv->waiting = false;
        d->asmv->source = id;
        d->asmv->path = path;
        *tab = d->id;
        docs_.show_doc(d->id);
        input_.keys_back(home);
        if (old) docs_.close_tab(old), input_.keys_back(home);
        return docs_.find_doc(*tab);
    };
    const u64 had = ir;
    if (Doc* const d = pane(&ir, 1.0f / 3); d && !had) {
        d->title = "IR: " + name;
        d->asmv->kind = AsmKind::kIr;
        d->asmv->pick = true;
        d->asmv->ir = ir_choices(false).front().ir;  // (until its compiler is known)
    }
    if (ir)
        if (Doc* const d = pane(&code, 0.5f); d && d->title.empty()) d->title = code_heading(path) + name;
    if (!ir || !code) status_.notify("No room for three splits side by side: close one first", 1);
    if (Doc* const d = code ? docs_.find_doc(code) : nullptr; d && ir) d->asmv->beside = ir, d->asmv->extra = docs_.find_doc(ir)->asmv->extra;
    for (const u64 t : {ir, code})
        if (Doc* const d = t ? docs_.find_doc(t) : nullptr) asm_ask(*d);
}

// An IR's compiler found, or there is none: the assembly beside it, which
// waits for that, made by the same (or again, when it is `another`).
void AsmFeature::ir_known(u64 ir, bool another) {
    if (Doc* const d = docs_.find_doc(ir); d && d->asmv) d->asmv->looking = false;
    layout_.each_tab([&](Doc& d, bool) {
        if (!d.asmv || d.asmv->beside != ir) return;
        const bool waited = std::exchange(d.asmv->waiting, false);
        if (waited) d.asmv->asking = d.asmv->again = false;
        if (waited || another) asm_ask(d);
    });
}

// "Show the compiler's IR beside the file…": which, of those there are
// adapters for (or of the syntax trees). With an IR's tab in front, what it
// shows instead.
void AsmFeature::ir_open(bool trees) {
    const Doc& front = *docs_.front_doc();
    if (front.asmv && front.asmv->kernel) return triton_stage_pick();
    if (!trees && triton_source(front)) return triton_pick(true);
    const AsmTab* const now = front.asmv && front.asmv->ir ? front.asmv.get() : nullptr;
    const std::vector<IrChoice> choices = ir_choices(trees);
    std::vector<std::string> items;
    size_t at = 0;
    for (const IrChoice& c : choices) {
        if (now && now->ir == c.ir && now->form == c.form) at = items.size();
        items.push_back(c.name());
    }
    status_.find_preview_item(trees ? "The compiler's syntax tree" : "The compiler's IR", std::move(items), at, nullptr, [this, choices](int i) {
        if (i >= 0 && static_cast<size_t>(i) < choices.size()) ir_open(choices[static_cast<size_t>(i)]);
    }, nullptr);
}

void AsmFeature::ir_open(const IrChoice& what) {
    Doc& front = *docs_.front_doc();
    if (!front.asmv) return void(tab_beside(AsmKind::kIr, what.ir, what.form));
    AsmTab& t = *front.asmv;
    if (!t.ir) return status_.notify((what.ir->tree ? "A syntax tree" : "A compiler's IR") + std::string(" is made from a source file: go to it first"));
    if (t.remake) return status_.notify("This is the IR after a pass: go to its file first");
    if (t.ir == what.ir && t.form == what.form) return;
    // (Another tab of the file's has it already: that one.)
    u64 other = 0;
    layout_.each_tab([&](const Doc& x, bool) {
        if (x.asmv && x.asmv->source == t.source && x.asmv->ir == what.ir && x.asmv->form == what.form && !x.asmv->remake) other = x.id;
    });
    if (other) return layout_.tab_to_front(other);
    if (t.pick) status_.unnotify(compiling(t)), t.pick = false;  // (chosen now)
    t.ir = what.ir;
    t.form = what.form;
    front.title = what.name() + ": " + t.path.substr(t.path.find_last_of('/') + 1);
    asm_ask(front);
}

// The debug information's own lines in the IR beside the file (or in front), or not.
void AsmFeature::ir_debug_info() {
    Doc* const front = docs_.front_doc();
    Doc* tab = front && front->asmv && front->asmv->ir && !front->asmv->remake ? front : nullptr;
    for (Doc* d : docs_.open_docs())
        if (!tab && front && d->asmv && d->asmv->ir && !d->asmv->remake && d->asmv->source == front->id) tab = d;
    if (!tab) return status_.notify("No compiler's IR beside this file: Show the compiler's IR beside the file first");
    tab->asmv->debug_info = !tab->asmv->debug_info;
    if (tab->asmv->ir->tree) status_.notify(tab->asmv->debug_info ? "The syntax tree with each node's place in the file" : "The syntax tree without its places");
    else status_.notify(tab->asmv->debug_info ? "The IR with its debug information" : "The IR without its debug information");
    asm_ask(*tab);
}

// A file's compile command, found as a tab's is, without what goes before
// its compiler (a HIP file's: its GPU code's).
void AsmFeature::compile_command(const std::string& path, std::function<void(bool, std::vector<std::string>, std::string, std::string)> then) {
    tasks_.job([this, path, root = workspace_.build_root(), then = std::move(then)](std::stop_token) -> std::function<void()> {
        std::vector<std::string> argv;
        std::string dir, from;
        const bool ok = command_for(path, root, &argv, &dir, nullptr, AsmKind::kIr, {}, &from);
        return [this, path, then, ok, argv = without_launcher(std::move(argv)), dir = std::move(dir), from = std::move(from)]() mutable {
            std::string host, there, arch;
            std::vector<std::string> archs;
            if (ok && hip_command(argv, split_remote(path, &host, &there) ? there : path)) {
                const std::string& set = workspace_.config().gpu_arch;
                hip_device_command(&argv, !set.empty() ? set : gpu_project_arch(), &archs, &arch);
            }
            then(ok, std::move(argv), std::move(dir), std::move(from));
        };
    });
}

// An assembly tab's text asked for (again), from its file as it is saved.
void AsmFeature::asm_ask(Doc& d) {
    AsmTab& t = *d.asmv;
    if (t.remake) return t.remake();
    if (t.asking) {
        t.again = true;
        return;
    }
    if (!t.program.empty()) return isa_binary_ask(d);  // (a program's code objects)
    if (!t.listing.empty()) {  // (a listing kept by another compiler, Triton's: read as it is)
        t.asking = true;
        return asm_compile(d, t.kernel ? triton_stage_command(*t.kernel, t.stage) : std::vector<std::string>{"cat", t.listing}, t.listing.substr(0, t.listing.find_last_of('/')));
    }
    t.asking = true;
    const u64 id = d.id;
    if (t.ir) t.looking = true;
    // (The assembly of the IR beside it: by the compiler that made that. A GPU file's are both its driver's.)
    const Doc* const ir = t.beside && !gpu_vendor_of({}, t.path) ? docs_.find_doc(t.beside) : nullptr;
    if (ir && ir->asmv && ir->asmv->looking) {
        t.waiting = true;
        return;
    }
    if (d.ed.buf.size() == 0)  // (its tab empty until the compiler is done: said what it waits for)
        status_.notify(compiling(t));
    if (ir && ir->asmv && !ir->asmv->by.empty()) {
        t.from = ir->asmv->from;
        return asm_run(d, true, ir->asmv->by, ir->asmv->by_dir);
    }
    if (!t.cc.empty()) {  // (a comparison's column: the file's text as it is now, by its compiler)
        std::string err;
        const Doc* src = docs_.find_doc(t.source);
        if (!src || !fs_write(t.path, src->ed.buf.text(0, src->ed.buf.size()), &err)) {
            return asm_said(d, src ? "Cannot write " + t.path + ": " + err : std::string("Its file is no longer open."));
        }
    }
    if (t.kind == AsmKind::kAssembly && t.cc.empty() && !t.vendor) t.vendor = gpu_vendor_of({}, t.path);  // (a GPU's, as asm_run will find: said at once, its command still to come)
    {
        // Its compile_commands.json read (another machine's there) on a
        // worker: a big project's is tens of MB of JSON, and the main thread
        // waits on no machine and no such read.
        tasks_.job([this, id, path = t.path, root = workspace_.build_root(), kind = t.kind, extra = t.extra, column = Column{t.of, t.path, t.cc, t.extra}](const std::stop_token&) -> std::function<void()> {
            std::vector<std::string> argv;
            std::string dir, from, text;
            if (!column.cc.empty()) {
                column_command(column, root, &argv, &dir);
                return [this, id, argv = std::move(argv), dir = std::move(dir)]() mutable {
                    if (Doc* const tab = docs_.find_doc(id); tab && tab->asmv) asm_run(*tab, true, std::move(argv), std::move(dir));
                };
            }
            // (An assembly's: the command as it is, for asm_run to make of it what the file's compiler, or its GPU's, takes.)
            const bool ok = command_for(path, root, &argv, &dir, nullptr, kind == AsmKind::kAssembly ? AsmKind::kIr : kind, extra, &from);
            if (kind == AsmKind::kAssembly && gpu_vendor_of(argv, path)) fs_read(path, &text, 16u << 20);
            return [this, id, ok, argv = std::move(argv), dir = std::move(dir), from = std::move(from), text = std::move(text)]() mutable {
                Doc* const tab = docs_.find_doc(id);
                if (tab && tab->asmv) tab->asmv->from = std::move(from);
                if (tab && tab->asmv) asm_run(*tab, ok, std::move(argv), std::move(dir), std::move(text));
                else ir_known(id, false);  // (closed meanwhile)
            };
        });
    }
}

// Said in a tab in place of its text, which there is none of; and the file
// compiled again, if it was saved meanwhile.
void AsmFeature::asm_said(Doc& d, const std::string& why) {
    AsmTab& t = *d.asmv;
    t.asking = false;
    status_.unnotify(compiling(t));
    t.line.clear();
    t.checked = {}, ++t.checked_gen;
    if (std::exchange(t.check, AsmTab::kNoCheck) == AsmTab::kAsked) status_.notify("The GPU kernels were not checked: their code could not be made (its tab says why)", 1);
    t.places = {};
    t.span.clear();
    panels_.view_fill(d.id, why, {0}, {4}, 0, 0);
    asm_seen_ = {};
    if (t.ir && t.looking) ir_known(d.id, false);
    if (std::exchange(t.again, false)) asm_ask(d);
}

// The tab's command found (or not), its outputs left out: made into the
// one that writes what the tab shows, and run on the file's machine. A GPU
// file's is its vendor's to make (gpucode.hpp), with a compiler of its own
// where the file has no command (`text`: the file).
void AsmFeature::asm_run(Doc& d, bool found, std::vector<std::string> argv, std::string dir, std::string text) {
    AsmTab& t = *d.asmv;
    std::string host, there;
    const bool far = split_remote(t.path, &host, &there);
    t.vendor = t.kind == AsmKind::kAssembly ? gpu_vendor_of(argv, far ? there : t.path) : nullptr;  // (a HIP file preprocessed: as C++ is)
    if (!found && !t.vendor) return asm_said(d, "No compiler command for this file.");
    if ((t.ir || !t.vendor) && !argv.empty() && msvc_driver(argv[0])) return asm_said(d, "This file is compiled by cl, or in cl's options: blit asks GCC and Clang for the assembly, the preprocessed text and the IR.");
    if (t.ir) return ir_look(d, std::move(argv), std::move(dir));
    if (t.vendor) {
        if (t.form >= t.vendor->forms.size()) t.form = 0;
        if (!found) argv.clear(), dir = parent_of(far ? there : t.path);
        GpuAsk ask{std::move(argv), far ? there : t.path, std::move(text), gpu_arch_for(*t.vendor, {t.arch, workspace_.config().gpu_arch, gpu_project_archs()}), t.extra, t.form};
        GpuMake make = t.vendor->make(ask);
        t.archs = std::move(make.archs), t.arch = std::move(make.arch);
        d.title = gpu_title(t);
        status_.redraw();
        return asm_compile(d, with_tools(t.vendor->path, std::move(make.argv)), std::move(dir));
    }
    {
        const std::string file = t.path.substr(t.path.find_last_of('/') + 1), whose = whose_command(t, argv);
        const std::string head = t.kind == AsmKind::kPreprocessed ? "Preprocessed: " : "Assembly: ";
        // (One an IR's compiler makes: which that is, as the IR's own heading says.)
        const std::string by = t.beside && !t.from.empty() ? ", " + argv[0].substr(argv[0].find_last_of('/') + 1) : std::string();
        d.title = head + file + (whose.empty() ? std::string() : " (" + whose + by + ")");
        if (!t.cc.empty()) {  // (a comparison's column: its compiler and its options)
            d.title = t.cc;
            for (const std::string& w : t.extra) d.title += " " + w;
        }
    }
    if (t.kind == AsmKind::kAssembly && t.cc.empty()) argv = compile_view_command(std::move(argv), t.kind, t.extra);  // (a comparison's column says all of it already)
    asm_compile(d, std::move(argv), std::move(dir));
}

// Whose command a tab was made with, for its heading: the build folder whose
// compile_commands.json had the file (an ASan build's assembly is full of
// its checks), or the plain compiler's, with its -O.
std::string AsmFeature::whose_command(const AsmTab& t, const std::vector<std::string>& argv) {
    std::string whose = t.from;
    if (!whose.empty()) {
        const std::string root = workspace_.build_root();
        if (!root.empty() && whose.starts_with(root + "/")) return whose.substr(root.size() + 1);
        return whose.substr(whose.find_last_of('/') + 1);
    }
    if (argv.empty()) return whose;
    whose = argv[0].substr(argv[0].find_last_of('/') + 1);
    for (const std::string& a : argv)
        if (a.starts_with("-O")) whose += " " + a;
    return whose;
}

// An IR's: which compiler of the file's machine makes it, asked there, then
// the file compiled by that one. (A HIP file's is its GPU code's, for the
// architecture its ISA is shown for.)
void AsmFeature::ir_look(Doc& d, std::vector<std::string> argv, std::string dir) {
    AsmTab& t = *d.asmv;
    std::string host, there;
    const bool far = split_remote(t.path, &host, &there);
    argv = without_launcher(std::move(argv));
    const bool hip = hip_command(argv, far ? there : t.path);
    if (hip) {
        const std::string& set = workspace_.config().gpu_arch;
        hip_device_command(&argv, !t.arch.empty() ? t.arch : !set.empty() ? set : gpu_project_arch(), &t.archs, &t.arch);
    }
    std::vector<std::string> look = t.pick ? ir_look_command(argv) : ir_look_command(*t.ir, argv);
    if (hip) look = with_rocm_path(std::move(look));
    const u64 id = d.id;
    tasks_.host_run(host, std::move(look), dir, [this, id, host, hip, argv = std::move(argv), dir](int code, const std::string& out, const std::string& err) {
        Doc* const tab = docs_.find_doc(id);
        if (!tab || !tab->asmv || !tab->asmv->ir) return ir_known(id, false);
        AsmTab& a = *tab->asmv;
        if (code < 0) return asm_said(*tab, err.empty() ? "The compiler could not be run." : err);
        if (a.pick) {
            status_.unnotify(compiling(a));
            a.pick = false;
            if (const IrChoice c = ir_between(argv, out); c.ir) a.ir = c.ir, a.form = c.form;
            if (tab->ed.buf.size() == 0) status_.notify(compiling(a));
        }
        const IrChoice what{a.ir, a.form};
        const std::vector<std::string> had = std::exchange(a.by, ir_compiler(*a.ir, argv, out));
        const bool another = had != a.by;
        a.by_dir = dir;
        std::vector<std::string> make = ir_make_command(what, argv, out, a.extra);
        if (make.empty()) {
            const std::string target = compile_target(argv);
            // (The offer to install it is of one for the file's machine itself.)
            return asm_said(*tab, (target.empty() ? not_installed(a.ir->maker, host) : not_installed_quiet(a.ir->maker, host) + " for " + target) + ".\n" + a.ir->name + " is what " + a.ir->maker +
                                      " makes of a file: with one there, saving the file (or asking for its " + a.ir->name + " again) shows it here.");
        }
        const std::string by = make[0].substr(make[0].find_last_of('/') + 1), whose = whose_command(a, argv);
        tab->title = what.name() + ": " + a.path.substr(a.path.find_last_of('/') + 1) + " (" + (a.from.empty() ? whose_command(a, make) : whose + ", " + by) + ")";
        status_.redraw();
        asm_compile(*tab, hip ? with_rocm_path(std::move(make)) : std::move(make), dir);
        ir_known(id, another);
    });
}

// The tab's command run on its file's machine, and what it wrote read, on a
// thread of its own (asm_taken has it then).
void AsmFeature::asm_compile(Doc& d, std::vector<std::string> argv, std::string dir) {
    std::string host, there;
    split_remote(d.asmv->path, &host, &there);
    d.asmv->argv = argv;
    const u64 id = d.id;
    std::vector<std::string> with = argv;
    tasks_.host_run(host, std::move(argv), dir, [this, id, host, dir, with = std::move(with)](int code, const std::string& out, const std::string& err) {
        Doc* const tab = docs_.find_doc(id);
        if (!tab || !tab->asmv) return;
        AsmTab& a = *tab->asmv;
        if (a.kernel && a.again) {  // (another stage asked for since)
            a.asking = a.again = false;
            return asm_ask(*tab);
        }
        if (code != 0) {
            std::string why = err.empty() ? out : err;
            if (why.empty()) why = code < 0 ? "The compiler could not be run." : "The compiler failed.";
            if (a.vendor) why = gpu_failed(*a.vendor, code, err, why, host);
            if (a.vendor && a.arch == "native" && (why.find("native") != std::string::npos || why.find("cannot determine") != std::string::npos))
                why = "No GPU found on " + machine_name(host) + " to compile for: blit.opt.gpu.arch names one (" + a.vendor->archs + ")\n" + why;
            return asm_said(*tab, why);
        }
        // (No line said of any instruction: asked for again with what this compiler needs to say them.)
        if (a.kind == AsmKind::kAssembly && !a.vendor)
            if (const std::vector<std::string> more = asm_lines_options(out); !more.empty() && !std::ranges::contains(with, more[0])) {
                std::vector<std::string> again = with;
                again.insert(again.begin() + 1, more.begin(), more.end());
                return asm_compile(*tab, std::move(again), dir);
            }
        std::string host2, there2;
        const bool far2 = split_remote(a.path, &host2, &there2);
        tasks_.job([this, id, out, err, vendor = a.vendor, form = a.form, kind = a.kind, demangle = !a.mangled, path = far2 ? there2 : a.path, file = a.path, prefix = far2 ? remote_prefix(host2) : std::string(), dir, ir = a.ir, debug = a.debug_info, kernel = a.kernel, stage = a.stage](const std::stop_token&) -> std::function<void()> {
            const auto made = std::make_shared<AsmMade>();
            AsmMade& m = *made;
            m.id = id;
            if (ir) {
                // (A tree's places are in the text the compiler read: the file as it is saved.)
                std::string text;
                if (ir->tree) fs_read(file, &text, 64u << 20);
                IrShown shown = ir->tree ? ir->tree(out, path, text, debug) : ir->show(out, path, debug);
                m.v.text = std::move(shown.text), m.v.line = std::move(shown.line), m.span = std::move(shown.span), m.places = std::move(shown.places);
            } else if (vendor) {
                const bool binary = kernel && triton_stages()[kernel->kept[stage].stage].binary;
                GpuListing l = binary ? vendor->program_read({out, err, path, form}) : vendor->read({out, err, path, form});
                // (A program's lines are of any file: the tab's are the Python's.)
                for (size_t k = 0; k < l.code.v.line.size() && !l.code.files.empty(); ++k)
                    if (l.code.file[k] < 0 || !same_source(l.code.files[static_cast<size_t>(l.code.file[k])], path)) l.code.v.line[k] = 0;
                m.checked = gpu_check_code(l, *vendor, form, path);
                for (GpuFinding& g : m.checked.findings) {
                    if (!g.place.file.empty()) g.place.file = LinePlaces::settled(g.place.file, path, dir, prefix);
                    for (GpuFinding::Note& n : g.notes)
                        if (!n.place.file.empty()) n.place.file = LinePlaces::settled(n.place.file, path, dir, prefix);
                }
                m.v = std::move(l.code.v), m.res = std::move(l.res), m.arch = std::move(l.arch);
                for (KernelResources& r : m.res)
                    if (kernel && !r.line && r.name == kernel->name) r.file = path, r.line = kernel->line;
                if (std::string text; std::ranges::any_of(m.res, [](const KernelResources& r) { return !r.line; }) && fs_read(file, &text, 16u << 20)) place_kernels(&m.res, m.v, text, path);
                for (KernelResources& r : m.res)
                    if (!r.file.empty()) r.file = prefix + (r.file.starts_with('/') ? r.file : dir + "/" + r.file);
            } else m.v = kind == AsmKind::kPreprocessed ? read_preprocessed(out, path) : read_asm(out, path, demangle);
            if (!ir) m.places = std::move(m.v.places);
            m.places.settle(path, dir, prefix);
            return [this, made] { asm_taken(*made); };
        });
    }, d.asmv->ir && d.asmv->ir->tree);  // (a tree is of every header too: more than 100 MB of it, with a few of the standard library's)
}

// An assembly read: in its tab.
void AsmFeature::asm_taken(AsmMade& m) {
    AsmView& v = m.v;
    Doc* const tab = docs_.find_doc(m.id);
    if (!tab || !tab->asmv) return;
    AsmTab& a = *tab->asmv;
    a.asking = false;
    status_.unnotify(compiling(a));
    if (a.kernel && std::exchange(a.again, false)) {  // (another stage asked for since: that one, then)
        return asm_ask(*tab);
    }
    a.places = std::move(m.places);
    const bool plain = a.kind != AsmKind::kAssembly && !v.text.empty();
    if (v.text.empty()) v.text = "(no code)", v.line = {0}, v.off = {0}, v.style = {4};
    i64 row = -1;
    if (std::exchange(a.at.now, false) && a.at.line) {
        each_line_of(a, {a.at.file, a.at.line}, [&](size_t k) { row = row < 0 ? static_cast<i64>(k) : row; });
        if (row < 0) status_.notify("Nothing here is of " + std::string(path_base(a.at.file.empty() ? a.path : a.at.file)) + ":" + std::to_string(a.at.line));
    }
    if (a.vendor) {
        a.res = std::move(m.res);
        if ((a.arch.empty() || a.arch == "native" || a.kernel) && !m.arch.empty()) {  // (none was named: the compiler's own choice)
            a.arch = std::move(m.arch);
            if (!a.kernel) tab->title = gpu_title(a);
            status_.redraw();
        }
        isa_resources_seen(a.res);
        a.made = std::move(v);
        a.checked = std::move(m.checked), ++a.checked_gen;
        a.samples = nullptr;
        isa_fill(*tab, row);
        if (a.check) kernels_said(*tab);
    } else {
        a.line = std::move(v.line);
        a.span = std::move(m.span);
        if (std::exchange(a.check, AsmTab::kNoCheck)) status_.notify(std::string(path_base(a.path)) + " is not compiled for a GPU: it has no kernels to check", 1);
        panels_.view_fill(tab->id, std::move(v.text), std::move(v.off), std::move(v.style), row, 0);
        if (plain) {  // (coloured as its language, not by marks of its own)
            tab->marks.reset();
            code_.set_language(*tab, a.ir ? a.ir->lang : tab->lang);
        }
    }
    asm_seen_ = {};  // (the marks, and what is brought into view, worked out again)
    if (a.kernel) {
        const Doc* const src = docs_.find_doc(a.source);
        a.at.row = tab->ed.buf.line_of(tab->ed.cursor()), a.at.source_row = src ? src->ed.buf.line_of(src->ed.cursor()) : 0;
    }
    if (a.again) {
        a.again = false;
        asm_ask(*tab);
    }
}

// A file saved here: its assembly tabs made again.
void AsmFeature::asm_saved(const std::string& path) {
    if (path.empty()) return;
    const std::string full = full_path(path);
    layout_.each_tab([&](Doc& d, bool) {
        if (d.asmv && !d.asmv->kernel && (d.asmv->path == full || d.asmv->of == full)) asm_ask(d);  // (a kernel in Triton's cache is what it was: running the program makes another)
    });
}

// The lines that go with the cursor's: in each assembly and IR tab on show,
// those of its file's cursor line (when the file is the front tab, or a
// header it includes): every copy of it that was inlined or unrolled, and
// what was inlined at it. With such a tab in front, the place its cursor
// line is of: its line in the file (and those of the calls it was inlined
// at, and in a header on show) and its lines in the file's other tabs (its
// IR, its assembly, a comparison's columns). The first of them brought into
// view when the cursor goes to another line. A syntax tree goes by the places in
// the lines instead: the smallest node at the cursor, and a node's own piece
// of the file.
void AsmFeature::asm_marks(FrameDesc& fd) {
    lit_.clear();
    if (!docs_.front_doc() || frame_.front_view() >= fd.view_count) return;
    const u32 focus_view = frame_.front_view();
    Doc& front = *docs_.front_doc();
    const u64 cur = front.ed.buf.line_of(front.ed.cursor());
    const Linked link = linked(front, layout_.front_docs());
    const u64 source = link.source;
    const std::vector<Doc*>& tabs = link.tabs;
    if (tabs.empty()) return;
    u32 line = 0;  // (its line in the file they are made of, the innermost there: 0, none)
    for (const Chosen& c : link.at)
        if (c.file.empty() && !line) line = c.line;
    u64 revs = 0;
    bool trees = false;
    for (const Doc* d : tabs) {
        revs = revs * 1000003 + d->ed.revision() * 31 + d->asmv->line.size();
        trees |= !d->asmv->span.empty();
    }
    // The piece of the file it is of: the node's in a tree in front, the
    // place of the cursor in the file, the whole line of an assembly's.
    IrSpan piece;
    const bool from_tree = front.asmv && !front.asmv->span.empty();
    if (from_tree) {
        if (cur < front.asmv->span.size()) piece = front.asmv->span[cur];
    } else if (const Doc* src = trees && line ? docs_.find_doc(source) : nullptr; src && line <= src->ed.buf.line_count()) {
        const u64 start = src->ed.buf.line_start(line - 1), end = src->ed.line_end(line - 1);
        const std::string text = src->ed.buf.text(start, std::min<u64>(end - start, 1u << 16));
        const u32 first = static_cast<u32>(std::min(text.find_first_not_of(" \t"), text.size()));
        if (front.asmv) piece = {{line, first}, {line, static_cast<u32>(text.size())}, true};
        else piece.from = piece.to = {line, std::max(first, static_cast<u32>(front.ed.cursor() - start))};  // (before the line's text: its start)
    }
    const std::array<u64, 4> seen{front.id, trees && !front.asmv ? front.ed.cursor() : cur, revs, tabs.size()};
    const bool moved = seen != asm_seen_;
    // (Seen once both are in view: a tab just made and filled is not drawn
    // in a split yet on the frame its text comes, and would not be brought
    // to the cursor's lines when it is.)
    bool both = false;
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi)
        if (const Doc* d = docs_.find_doc(fd.views[vi].grid.doc); d && std::ranges::find(tabs, d) != tabs.end() && vi != focus_view) both = true;
    if (both || front.asmv) asm_seen_ = seen;
    // (In an IR in front with its cursor on a name, that name's definition and uses are what is lit: appir.cpp.)
    const auto ir = front.asmv && front.asmv->ir ? std::static_pointer_cast<const IrText>(front.syntax.facts(front.ed.buf)) : nullptr;
    const bool on_name = ir && ir->name_at(front.ed.cursor());
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        Doc* d = docs_.find_doc(g.doc);
        if (!d || link.at.empty() || (on_name && vi == focus_view)) continue;
        const bool tab = std::ranges::find(tabs, d) != tabs.end();
        if (!tab && (!front.asmv || d->asmv)) continue;
        const std::string path = tab || d->id == source ? std::string() : doc_path(*d);  // (a header's: one of the places' own)
        if (!tab && d->id != source && (path.empty() || !std::ranges::contains(link.at, path, &Chosen::file))) continue;
        std::vector<GridDeco>& out = asm_decos_[vi];
        out.assign(g.decos.begin(), g.decos.end());
        u64 first = ~0ull;
        auto light = [&](u64 k, u32 from, u32 to) {  // (a line of it, from one byte of it to another)
            if (k >= d->ed.buf.line_count()) return;
            if (first == ~0ull) first = k;
            if (k < g.top_line || k >= g.bottom()) return;
            const u64 start = d->ed.buf.line_start(k), end = d->ed.line_end(k);
            const u32 c0 = d->ed.col_between(start, std::min(start + from, end));
            out.push_back({k, c0, std::max(c0 + 1, d->ed.col_between(start, std::min(start + to, end))), kDecoMatch});
        };
        if (tab && !d->asmv->span.empty()) {
            if (d == &front || !line) continue;  // (the node is the one the cursor is on)
            const std::vector<IrSpan>& spans = d->asmv->span;
            u64 last = ~0ull;
            for (u64 k : front.asmv ? ir_nodes_around(spans, piece) : ir_nodes_at(spans, piece.from)) {
                // (One folded away: the line it is folded under.)
                if (!d->folds.empty()) k = d->folds.skip_line(d->folds.skip_row(k));
                if (k == std::exchange(last, k) || k >= d->ed.buf.line_count()) continue;
                const u64 start = d->ed.buf.line_start(k);
                const std::string text = d->ed.buf.text(start, d->ed.line_end(k) - start);
                light(k, static_cast<u32>(std::min(text.find_first_not_of(' '), text.size())), ~0u);
                lit_ += (lit_.empty() ? "" : " + ") + std::to_string(k + 1) + " " + std::string(str_trim(text));
            }
        } else if (tab) {
            each_line_of(*d->asmv, link.at.front(), [&](size_t k) { light(k, 0, ~0u); });
        } else if (from_tree) {
            for (u32 l = piece.from.line; l <= piece.to.line && l <= d->ed.buf.line_count(); ++l) {
                // (Far more of it than is on show: only that.)
                if (l > piece.from.line && l - 1 < g.top_line) l = static_cast<u32>(g.top_line + 1);
                if (l > piece.to.line || (l > piece.from.line && l > g.bottom())) break;
                const u64 start = d->ed.buf.line_start(l - 1);
                const std::string text = d->ed.buf.text(start, d->ed.line_end(l - 1) - start);
                const u32 from = l == piece.from.line ? piece.from.col : static_cast<u32>(std::min(text.find_first_not_of(" \t"), text.size()));
                const u32 to = l == piece.to.line ? piece.to.col : static_cast<u32>(text.size());
                if (from >= to) continue;
                light(l - 1, from, to);
                if (from < text.size()) lit_ += (lit_.empty() ? "" : " + ") + std::to_string(l) + " " + text.substr(from, to - from);
            }
        } else {
            for (const Chosen& c : link.at)
                if (c.file == path) light(c.line - 1, 0, ~0u);
        }
        g.decos = out;
        fd.views[vi].match_radius = panels_.tab_looks().look.sel;
        // (Brought into view in the other splits, a third of the way down.)
        if (!moved || first == ~0ull || vi == focus_view || (first >= g.top_line && first < g.bottom())) continue;
        perf_.line_shown_beside(d->id, first);
        status_.redraw();
    }
}

// For the tests: the assembly tab's lines that go with the cursor's line,
// as "file line: assembly lines (from 1)", or (none made) what the tab says;
// panes, the place chosen and the lines of each tab on show that go with it;
// grep:TEXT, the tab's first line with TEXT in it; lit, what a syntax tree's
// link lit in the last frame, each a line and its text (from 1).
std::string AsmFeature::asm_dump(const std::string& arg) {
    if (arg == "lit") return lit_.empty() ? "nothing lit" : lit_;
    if (arg == "columns") {  // (a comparison's: each column's title, and its lines of the file's cursor line; "asking" while one is made)
        std::string out;
        layout_.each_tab([&](Doc& x, bool) {
            Doc* const d = &x;
            if (!d->asmv || d->asmv->cc.empty() || out == "asking") return;
            const AsmTab& t = *d->asmv;
            if (t.asking) {
                out = "asking";
                return;
            }
            const Doc* src = docs_.find_doc(t.source);
            const u32 line = src ? static_cast<u32>(src->ed.buf.line_of(src->ed.cursor()) + 1) : 0;
            u32 n = 0;
            each_line_of(t, {{}, line}, [&](size_t) { ++n; });
            out += (out.empty() ? "" : " | ") + d->title + ": " + (t.line.empty() ? d->ed.buf.text(0, d->ed.line_end(0)) : std::to_string(n) + (n == 1 ? " line" : " lines"));
        });
        return out.empty() ? "no columns" : out;
    }
    std::vector<Doc*> tabs = docs_.open_docs();
    for (const Doc* d : tabs)
        if (d->asmv && d->asmv->asking) return "asking";
    if (arg == "panes") {
        const Linked l = linked(*docs_.front_doc(), layout_.front_docs());
        std::string out;
        for (const Chosen& c : l.at) out += (out.empty() ? "" : " @ ") + (c.file.empty() ? "" : c.file.substr(c.file.find_last_of('/') + 1) + ":") + std::to_string(c.line);
        if (l.at.empty()) return "nothing chosen";
        for (const Doc* d : l.tabs) {
            out += " | " + (d->asmv->ir ? d->asmv->ir->name : std::string("assembly")) + ":";
            each_line_of(*d->asmv, l.at.front(), [&](size_t k) { out += " " + std::to_string(k + 1); });
        }
        return out;
    }
    if (Doc* near = asm_tab_of(docs_.front_doc())) tabs.insert(tabs.begin(), near);  // (the one in front or beside it, before any other)
    for (Doc* d : tabs) {
        if (!d->asmv) continue;
        const AsmTab& t = *d->asmv;
        if (arg.starts_with("grep:")) {
            const std::string text = d->ed.buf.text(0, d->ed.buf.size());
            const size_t at = text.find(arg.substr(5));
            if (at == std::string::npos) return "no line with " + arg.substr(5);
            const size_t a = text.rfind('\n', at), b = text.find('\n', at);
            return text.substr(a == std::string::npos ? 0 : a + 1, b == std::string::npos ? std::string::npos : b - (a == std::string::npos ? 0 : a + 1));
        }
        Doc* src = docs_.find_doc(t.source);
        if (!src) return "no file";
        if (t.line.empty()) return d->ed.buf.text(0, d->ed.line_end(0));  // (what was said instead)
        const u32 line = static_cast<u32>(src->ed.buf.line_of(src->ed.cursor()) + 1);
        std::string out = std::to_string(line) + ":";
        each_line_of(t, {{}, line}, [&](size_t k) { out += " " + std::to_string(k + 1); });
        return out;
    }
    return "no assembly";
}

// "Change the compiler's options…": more of them given to the front file's
// assembly (or preprocessed) tab, or the one beside the front file, and it
// made again with them.
void AsmFeature::asm_options() {
    Doc* tab = asm_tab_of(docs_.front_doc());
    if (!tab) return status_.notify("No assembly or IR beside this file: Show the assembly beside the file first");
    std::string now;
    for (const std::string& w : tab->asmv->extra) now += (now.empty() ? "" : " ") + w;
    status_.ask("The compiler's options (besides its own)", now, [this, id = tab->id](const std::string& words) {
        Doc* t = docs_.find_doc(id);
        if (!t || !t->asmv) return;
        std::vector<std::string> extra;
        std::string w;
        for (const char c : words + " ")
            if (c == ' ' || c == '\t') {
                if (!w.empty()) extra.push_back(std::move(w));
                w.clear();
            } else {
                w += c;
            }
        // (An IR's and the assembly's beside it: both, so that they stay of one compile.)
        const u64 pair = t->asmv->beside ? t->asmv->beside : t->id;
        std::vector<Doc*> of{t};
        layout_.each_tab([&](Doc& d, bool) {
            if (d.asmv && &d != t && (d.id == pair || d.asmv->beside == pair)) of.push_back(&d);
        });
        for (Doc* d : of) d->asmv->extra = extra;
        for (Doc* d : of) asm_ask(*d);
    });
}

// The assembly's names as the compiler wrote them, or demangled (as they are at first).
void AsmFeature::asm_mangled() {
    Doc* tab = asm_tab_of(docs_.front_doc());
    if (!tab || tab->asmv->kind != AsmKind::kAssembly) return status_.notify("No assembly beside this file: Show the assembly beside the file first");
    tab->asmv->mangled = !tab->asmv->mangled;
    status_.notify(tab->asmv->mangled ? "The assembly's names as the compiler wrote them" : "The assembly's names demangled");
    asm_ask(*tab);
}

// The assembly tab of a document: itself, or the one beside it (else its
// file preprocessed or its compiler's IR, else a comparison's column).
Doc* AsmFeature::asm_tab_of(Doc* d) {
    if (!d) return nullptr;
    if (d->asmv) return d;
    auto fit = [](const AsmTab& t) { return !t.cc.empty() ? 1 : t.kind != AsmKind::kAssembly ? 2 : 3; };
    Doc* best = nullptr;
    for (Doc* x : docs_.open_docs())
        if (x->asmv && x->asmv->source == d->id && (!best || fit(*x->asmv) > fit(*best->asmv))) best = x;
    return best;
}

// Clang's static analyzer (or GCC's, the database's compiler being GCC)
// run on the front file, or on every file of its compile_commands.json, in
// the output terminal: its warnings become problems, each step of the path
// to one a note under it (F8, and Right in the Problems tab).
void AsmFeature::analyze(bool whole) {
    Doc& src = *docs_.front_doc();
    if (src.ed.path.empty() || is_remote(src.ed.path) || src.asmv) return status_.notify("The static analyzer is run on a C or C++ file on this machine");
    const std::string path = full_path(src.ed.path);
    std::string db;
    const std::string where = database_for(path, workspace_.build_root(), &db);
#if defined(__APPLE__)
    constexpr bool apple = true;
#else
    constexpr bool apple = false;
#endif
    const CompileDatabase all = where.empty() ? CompileDatabase() : CompileDatabase(db);
    std::vector<std::string> files{path};
    if (whole && !where.empty()) {
        files.clear();
        for (const CompileCommand& c : all.commands()) files.push_back(c.file);
    }
    std::string script;
    u32 n = 0;
    for (const std::string& f : files) {
        std::vector<std::string> argv;
        std::string dir;
        if (const CompileCommand* c = all.find(f)) {
            dir = c->dir;
            argv = analyzer_command(c->words, apple);
        } else {
            if (!command_for(f, workspace_.build_root(), &argv, &dir)) continue;  // (no database: the plain compiler's, made the analyzer's)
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
    if (!n) return status_.notify("No compile command for " + path.substr(path.find_last_of('/') + 1) + " to run the analyzer with");
    const std::string title = whole ? "Static analyzer (" + std::to_string(n) + (n == 1 ? " file)" : " files)") : "Static analyzer: " + path.substr(path.find_last_of('/') + 1);
    if (n == 1 && !whole) {
        script.pop_back();
        tasks_.run_command(parent_of(path), script, title);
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
    if (std::string err; !fs_write(file, text, &err)) return status_.notify("Cannot write " + file + ": " + err);
    tasks_.run_command(parent_of(path), "sh " + sh_word(file), title);
}

// ---------------------------------------------------------------- compilers compared

// The C and C++ compilers on the PATH, versioned ones too (g++-14, clang++-18).
std::vector<std::string> AsmFeature::compilers_found() {
    std::vector<std::string> found;
    for (const char* base : {"g++", "clang++", "gcc", "clang", "c++", "cc"}) {
        if (!program_on_path(base).empty()) found.emplace_back(base);
        for (int v = 30; v >= 9; --v)
            if (!program_on_path(std::string(base) + "-" + std::to_string(v)).empty()) found.push_back(std::string(base) + "-" + std::to_string(v));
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
void AsmFeature::compilers_compare() {
    Doc& d = *docs_.front_doc();
    if (d.term || d.read_only || d.asmv) return status_.notify("Compare compilers: in a C or C++ file (or a scratch buffer)", 1);
    const std::vector<std::string> found = compilers_found();
    if (found.size() < 2) return status_.notify("Fewer than two compilers on the PATH (one compiler with two sets of options: Add a compiler to the comparison\xE2\x80\xA6)", 1);
    status_.choose("The first compiler", found, [this, found](int i) {
        if (i < 0) return;
        const std::string first = found[static_cast<size_t>(i)];
        std::vector<std::string> rest;
        for (const std::string& c : found)
            if (c != first) rest.push_back(c);
        status_.choose("Beside " + first + ", the compiler", rest, [this, first, rest](int k) {
            if (k < 0) return;
            compilers_compare_with({first, rest[static_cast<size_t>(k)]});
        });
    });
}

// One column more for the file: an assembly tab with the compiler (and
// these options of its own), in a split to the right of `left`.
Doc* AsmFeature::compilers_column(Doc& src, const std::string& cc, const std::vector<std::string>& extra, Pane* left) {
    const std::string& path = src.ed.path;
    const size_t dot = path.find_last_of('.'), slash = path.find_last_of('/');
    const std::string ext = path.empty() || dot == std::string::npos || (slash != std::string::npos && dot < slash) ? std::string(".cpp") : path.substr(dot);
    const std::string dir = cache_dir() + "/compilers";
    std::string err;
    if (!fs_mkdirs(dir, &err)) return status_.notify("Cannot make " + dir + ": " + err, 2), nullptr;
    Pane* const editing = input_.keys_split();
    Pane* into = layout_.split_beside(left);
    if (!into) into = left;
    layout_.split_lend(into);
    Doc* tab = docs_.new_doc();
    tab->title = cc;
    tab->read_only = true;
    tab->asmv = std::make_shared<AsmTab>();
    AsmTab& t = *tab->asmv;
    t.source = src.id;
    t.cc = cc;
    t.extra = extra;
    t.of = path.empty() || is_remote(path) ? std::string() : full_path(path);
    t.path = dir + "/" + std::to_string(src.id) + "-" + std::to_string(tab->id) + ext;  // (the file's text, written there each time it is made)
    docs_.show_doc(tab->id);
    layout_.split_lend(editing);
    asm_ask(*tab);
    return tab;
}

// The file in front (as it is, saved or not) made into assembly by each
// compiler, side by side, each in a split to the right of the one before.
void AsmFeature::compilers_compare_with(const std::vector<std::string>& compilers) {
    Doc& d = *docs_.front_doc();
    if (d.term || d.asmv) return status_.notify("Compare compilers: in a C or C++ file (or a scratch buffer)", 1);
    if (is_remote(d.ed.path)) return status_.notify("Compare compilers: a file on this machine (its compilers are this machine's)", 1);
    Pane* const editing = input_.keys_split();
    Pane* left = editing;
    for (const std::string& cc : compilers) {
        Doc* tab = compilers_column(d, cc, {}, left);
        if (!tab) break;
        if (Pane* p = layout_.tab_split(tab->id)) left = p;
    }
    input_.keys_back(editing);
    std::string names;
    for (size_t i = 0; i < compilers.size(); ++i) names += (i == 0 ? "" : i + 1 == compilers.size() ? " and " : ", ") + compilers[i];
    status_.notify("The assembly of " + names + ", side by side (made again when the file is saved; Add a compiler to the comparison\xE2\x80\xA6 for more)");
}

// A column more: a compiler (one already there too, for other options),
// then its options besides the file's own (-O3, -march=native, -DNDEBUG).
// The file in front, or the one whose column is in front.
void AsmFeature::compilers_add(const std::string& cc, const std::string& options) {
    Doc* src = docs_.front_doc()->asmv ? docs_.find_doc(docs_.front_doc()->asmv->source) : docs_.front_doc();
    if (!src || src->term || src->asmv) return status_.notify("Add a compiler to the comparison: in a C or C++ file, or one of its columns", 1);
    if (is_remote(src->ed.path)) return status_.notify("Compare compilers: a file on this machine (its compilers are this machine's)", 1);
    if (cc.empty()) {
        const std::vector<std::string> found = compilers_found();
        if (found.empty()) return status_.notify("No C or C++ compiler on the PATH", 1);
        return status_.choose("The compiler to add", found, [this, found, id = src->id](int i) {
            if (i < 0) return;
            const std::string pick = found[static_cast<size_t>(i)];
            status_.ask(pick + "'s options (besides the file's own; none: as they are)", {}, [this, pick, id](const std::string& typed) {
                Doc* s = docs_.find_doc(id);
                if (!s) return;
                if (Pane* p = layout_.tab_split(id)) input_.keys_back(p);
                compilers_add(pick, typed);
            });
        });
    }
    std::vector<std::string> extra = command_words(options);
    // (To the right of the file's last column, else of the file.)
    Pane* left = nullptr;
    Pane* home = layout_.tab_split(src->id);
    layout_.each_tab_split([&](Pane* p, Doc& x, bool) {
        if (x.asmv && x.asmv->source == src->id && !x.asmv->cc.empty()) left = p;
    });
    Pane* const editing = input_.keys_split();
    Doc* tab = compilers_column(*src, cc, extra, left ? left : home ? home : editing);
    input_.keys_back(editing);
    if (tab) status_.notify("Added " + tab->title + " to the comparison");
}

// The column in front taken out (its tab closed, and its split if it was
// the only tab there); with the file in front, one of its columns chosen.
void AsmFeature::compilers_remove() {
    Doc& d = *docs_.front_doc();
    auto close = [this](u64 id) {
        const Doc* tab = docs_.find_doc(id);
        if (!tab) return;
        const std::string title = tab->title;
        docs_.close_tab(id);
        status_.notify("Took " + title + " out of the comparison");
    };
    if (d.asmv && !d.asmv->cc.empty()) return close(d.id);
    std::vector<u64> ids;
    std::vector<std::string> names;
    layout_.each_tab([&](Doc& x, bool) {
        if (x.asmv && x.asmv->source == d.id && !x.asmv->cc.empty()) ids.push_back(x.id), names.push_back(x.title);
    });
    if (ids.empty()) return status_.notify("No compilers compared for this file (Compare compilers' assembly\xE2\x80\xA6)", 1);
    if (ids.size() == 1) return close(ids[0]);
    status_.choose("Take out of the comparison", names, [ids, close](int i) {
        if (i >= 0) close(ids[static_cast<size_t>(i)]);
    });
}

}  // namespace blit

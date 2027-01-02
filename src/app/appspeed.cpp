// "Explain the file's loops" compiles the file in front with its own
// command, as its compiler can be asked to report on its loops
// (loopreport.hpp: GCC, Clang), and marks each loop at its line: what of it
// is done one step at a time, or why all of it is.
//
// "Mark the fields threads share a cache line on" compiles it for its debug
// information, which says where each struct's fields lie, and reads the
// project's C and C++ files for what each thread uses (cacheshare.hpp).
//
// "Show the cache lines the Profile tab's program's threads contend for"
// (appcounters.cpp) gives the fields it found marks here too.
//
// The loops marked by the first command are in the Problems tab as well, so
// that F8 goes from one to the next. (A build's own reports are there already:
// appcpp.cpp lists its remarks.)
//
// The first two read the file as it is saved, and again each time it is, until they
// are turned off. Marks past an edit are hidden until then.
#include "appspeed.hpp"

#include <sys/stat.h>
#ifdef __APPLE__
#include <sys/sysctl.h>
#endif
#include <unistd.h>

#include <SDL3/SDL_filesystem.h>

#include <algorithm>
#include <mutex>
#include <set>
#include <utility>

#include "appclang.hpp"
#include "appfilecompile.hpp"
#include "asm.hpp"
#include "binfile.hpp"
#include "buildscan.hpp"
#include "cacheshare.hpp"
#include "config.hpp"
#include "debuginfo.hpp"
#include "doc.hpp"
#include "findmore.hpp"
#include "fnv.hpp"
#include "fsio.hpp"
#include "headermove.hpp"
#include "loopreport.hpp"
#include "remote.hpp"
#include "render.hpp"
#include "signatures.hpp"
#include "strutil.hpp"
#include "textbox.hpp"

namespace blit {

namespace {

constexpr u32 kPartly = 0x25D0, kNotAtAll = 0x25CB;  // a loop's sign, half a circle: some of its steps are done together; an empty one: none are
constexpr size_t kFilesMost = 4000;  // nor all of a project with more C and C++ files

std::string leaf(const std::string& path) { return std::string(path_base(path)); }
std::string up(const std::string& path) { return path.substr(0, std::min(path.rfind('/'), path.size())); }

// This machine's: 64 on most, 128 on Apple's.
u32 host_line() {
    static const u32 bytes = [] {
        i64 n = 0;
#ifdef __APPLE__
        size_t size = sizeof n;
        if (sysctlbyname("hw.cachelinesize", &n, &size, nullptr, 0) != 0) n = 0;
#else
        n = sysconf(_SC_LEVEL1_DCACHE_LINESIZE);
        std::string text;
        if (n <= 0 && fs_read("/sys/devices/system/cpu/cpu0/cache/index0/coherency_line_size", &text, 64)) n = std::atoi(text.c_str());
#endif
        return n >= 8 && n <= 4096 ? static_cast<u32>(n) : 64;
    }();
    return bytes;
}
std::string counted(size_t n, const char* one, const char* more) { return std::to_string(n) + " " + (n == 1 ? one : more); }

}  // namespace

u32 code_line(int set, std::string_view machine) {
#if defined(__x86_64__)
    constexpr std::string_view kHost = "x86-64";
#elif defined(__aarch64__)
    constexpr std::string_view kHost = "AArch64";
#else
    constexpr std::string_view kHost = "";
#endif
    return set > 0 ? static_cast<u32>(set) : machine == kHost ? host_line() : 64;
}

std::string code_error(const std::string& said) {
    std::string last;
    for (size_t at = 0; at < said.size();) {
        const size_t nl = std::min(said.find('\n', at), said.size());
        const std::string l = said.substr(at, nl - at);
        if (const size_t e = l.find("error: "); e != std::string::npos) return l.substr(e + 7);
        if (!l.empty()) last = l;
        at = nl + 1;
    }
    return last;
}

CodeCommand code_command(ClangFeature& compile, Workspace& workspace, const std::string& path) {
    ClangFeature::CppCommand c;
    std::string why;
    if (!compile.cpp_command(path, &c, &why, false)) {  // (no database: the plain compiler's)
        c = {};
        // (As the file's other views have it; a header has no command of its own.)
        if (!command_for(path, workspace.build_root(), &c.words, &c.dir)) c.words = {"c++", "-std=c++20", "-O2", "-x", "c++", path}, c.dir = up(path);
        c.source = path;
    }
    for (const std::string& w : compile.define_flags()) c.words.push_back(w);
    FileCompile f = file_compile(file_compile_ask(path, workspace), compile_view_command(std::move(c.words), AsmKind::kIr), std::move(c.dir));
    CodeCommand out{std::move(f.command), std::move(f.dir), std::move(c.source), std::move(c.db), {}};
    if (!out.words.empty()) out.note = f.note(out.words[0]);
    out.words.insert(out.words.end(), f.extra.begin(), f.extra.end());
    std::erase(out.words, "--");  // (what is added comes after its file)
    return out;
}

std::string code_object(const std::string& path) {
    static u32 made = 0;  // (two may be asked for at once)
    const std::string object = cache_dir() + "/speed/" + std::to_string(::getpid()) + "-" + std::to_string(++made) + "-" + leaf(path) + ".o";
    std::string err;
    (void)fs_mkdirs(up(object), &err);  // (the compiler says if this failed)
    return object;
}

std::shared_ptr<const DebugInfo> code_debug_info(const std::string& object, std::stop_token stop, std::string* why) {
    BinInput in;
    std::string bytes;
    in.path = object;
    const bool got = fs_read_whole(object, &bytes, why, u64{1} << 30, stop);
    ::unlink(object.c_str());
    if (!got) return nullptr;
    in.bytes = std::make_shared<const std::string>(std::move(bytes));
    const std::shared_ptr<const BinFile> file = bin_read(std::move(in), why);
    return file ? DebugInfo::read(file, stop, why) : nullptr;
}

std::set<std::string> code_files(const std::string& root, const std::string& front, const FinderOptions& how, std::stop_token stop) {
    std::set<std::string> paths;
    if (!root.empty() && front.starts_with(root + "/")) {
        Finder finder(&finder_hooks());
        finder.set_options(how);
        finder.index(root);
        while (!finder.wait_idle_for(50))
            if (stop.stop_requested()) return {};
        if (const std::shared_ptr<const FileIndex> ix = finder.files())
            for (size_t i = 0; i < ix->size(); ++i)
                if (std::string path = index_path(*ix, ix->path(i)); sig_file(path)) paths.insert(std::move(path));
    }
    if (paths.empty() || paths.size() > kFilesMost) {  // (else its folder's)
        paths.clear();
        for (const FsEntry& e : fs_list(up(front)))
            if (!e.dir && sig_file(e.name)) paths.insert(up(front) + "/" + e.name);
    }
    paths.insert(front);
    return paths;
}

bool code_doc(const Doc* d) { return d && !d->ed.path.empty() && d->title.empty() && !d->loading && d->has_own_text() && !is_remote(d->ed.path) && sig_file(d->ed.path); }

CodeProject code_project(BufferAccess& docs, Workspace& workspace) {
    CodeProject p;
    if (const std::string* folder = workspace.open_folder(); folder && !is_remote(*folder)) p.root = full_path(*folder);
    for (const Doc* o : docs.open_docs())
        if (code_doc(o) && o->ed.buf.size() <= kCodeFileMost && o->ed.modified()) p.open[full_path(o->ed.path)] = o->ed.buf.text(0, o->ed.buf.size());
    p.how.ignore = workspace.config().search_ignore;
    p.how.gitignore = workspace.config().search_gitignore;
    return p;
}

// What was read of the project's files, for the next time (one worker at a time uses it).
struct SpeedStore {
    std::mutex lock;
    struct Read {
        i64 stamp = 0;
        ShareFile file;
    };
    std::map<std::string, Read> files;
};

namespace {

// What the threads of these files use: the project's, and those of them that are open as they are typed.
std::vector<const ShareFile*> read_files(SpeedStore& store, const std::string& front, const CodeProject& project, std::map<std::string, ShareFile>* typed, std::stop_token stop) {
    const std::set<std::string> paths = code_files(project.root, front, project.how, stop);
    std::vector<const ShareFile*> out;
    for (const std::string& path : paths) {
        if (stop.stop_requested()) return {};
        if (const auto it = project.open.find(path); it != project.open.end()) {
            out.push_back(&((*typed)[path] = share_read(it->second)));
            continue;
        }
        const i64 stamp = file_stamp(path);
        SpeedStore::Read& r = store.files[path];
        if (!stamp || r.stamp != stamp) {
            std::string text;
            r.stamp = stamp;
            r.file = fs_read(path, &text, kCodeFileMost) ? share_read(text) : ShareFile();
        }
        out.push_back(&r.file);
    }
    std::erase_if(store.files, [&](const auto& f) { return !paths.contains(f.first); });
    return out;
}

}  // namespace

SpeedFeature::SpeedFeature(BufferAccess& docs, PanelHost& panels, FrameAccess& frame, Status& status, Workspace& workspace, TaskRunner& tasks, ClangFeature& compile)
    : docs_(docs), panels_(panels), frame_(frame), status_(status), workspace_(workspace), tasks_(tasks), compile_(compile), store_(std::make_shared<SpeedStore>()) {}
SpeedFeature::~SpeedFeature() = default;

u32 SpeedFeature::cache_line() const {
    const int set = workspace_.config().perf_cache_line;
    return set > 0 ? static_cast<u32>(set) : host_line();
}

// ---------------------------------------------------------------- on and off

SpeedFeature::File* SpeedFeature::of(const Key& key) {
    const auto it = files_.find(key);
    return it == files_.end() ? nullptr : &it->second;
}

bool SpeedFeature::shown(Kind k) {
    const Doc* const d = docs_.front_doc();
    return d && std::ranges::any_of(files_, [&](const auto& f) { return f.first.first == k && f.second.doc == d->id; });
}

void SpeedFeature::off(const Key& key) {
    files_.erase(key);
    list_loops();
    ++gen_;
    status_.redraw();
}

void SpeedFeature::toggle(Kind k) {
    const Doc* const d = docs_.front_doc();
    if (!code_doc(d)) return status_.notify(std::string(k == kLoops ? "Loops are explained" : "Shared cache lines are marked") + " in a C or C++ file saved on this machine: open one");
    const Key key{k, full_path(d->ed.path)};
    if (shown(k)) {
        off(key);
        return status_.notify(k == kLoops ? "The loops' marks are off" : "The shared cache lines' marks are off");
    }
    File& f = files_[key];
    f.path = key.second, f.doc = d->id, f.ours = true;
    ask(f, k);
}

// ---------------------------------------------------------------- the compiler asked

void SpeedFeature::ask(File& f, Kind k) {
    if (f.asking) return void(f.again = true);
    const Doc* const d = docs_.find_doc(f.doc);
    if (!d) return;
    const Key key{k, f.path};
    f.again = false;
    f.stamp = d->disk_stamp;
    if (d->ed.modified()) return status_.notify(leaf(f.path) + " is marked once it is saved: its compiler reads it from the disk");
    f.revision = d->ed.revision();
    const std::vector<std::string>&options = file_options(f.path), &builds = workspace_.config().compiler_builds;
    if (f.command.empty() || (!f.db.empty() && file_stamp(f.db) != f.database) || f.options != options || f.builds != builds) {
        f.options = options, f.builds = builds;
        CodeCommand c = code_command(compile_, workspace_, f.path);
        f.command = std::move(c.words), f.note = std::move(c.note);
        f.dir = c.dir, f.source = c.source, f.db = c.db;
        f.database = c.db.empty() ? 0 : file_stamp(c.db);
    }
    f.asking = true;
    ++asking_;
    if (f.command.empty()) return failed(key, "No compile command for " + leaf(f.path));
    status_.notify(k == kLoops ? "Compiling " + leaf(f.source) + " for what becomes of its loops\xE2\x80\xA6" : "Compiling " + leaf(f.source) + " for where its structs' fields lie\xE2\x80\xA6");
    const std::string cc = f.command[0], who = cc + "\n" + (cc.starts_with('/') ? std::string() : f.dir);
    if (const auto it = versions_.find(who); it != versions_.end()) return versioned(key, it->second);
    tasks_.host_run("", {cc, "--version"}, f.dir, [this, key, who, cc](int code, const std::string& out, const std::string&) {
        if (code != 0 || out.empty()) return failed(key, cc + " does not run: the file's own compiler is what is asked");
        versions_[who] = out;
        versioned(key, out);
    });
}

void SpeedFeature::versioned(const Key& key, const std::string& version) {
    File* const f = of(key);
    if (!f) return void(--asking_);
    if (key.first == kSharing) return run_sharing(*f, version);
    if (const LoopReporter* const by = loop_reporter(version)) return run_loops(*f, *by);
    std::string names;
    for (const LoopReporter& r : loop_reporters()) names += (names.empty() ? "" : ", ") + r.name;
    failed(key, leaf(f->command[0]) + " does not report on its loops as a compiler blit reads does (" + names + ")");
}

void SpeedFeature::run_loops(File& f, const LoopReporter& by) {
    std::vector<std::string> words = f.command;
    const std::string level = loop_level(words);
    if (!level.empty()) words.push_back(level);
    const Key key{kLoops, f.path};
    tasks_.host_run(
        "", by.command(std::move(words)), f.dir,
        [this, key, by = &by, level, dir = f.dir, note = f.note.empty() ? "" : ", " + f.note](int code, const std::string& out, const std::string& err) {
            if (code != 0) return failed(key, code_error(err));
            tasks_.job([this, key, by, level, dir, note, out](std::stop_token) -> std::function<void()> {
                std::vector<SourceLoop> loops = by->read(out);
                std::erase_if(loops, [&](const SourceLoop& l) { return path_plain(l.file.starts_with('/') ? l.file : dir + "/" + l.file) != key.second; });
                std::string text;
                if (fs_read(key.second, &text, u64{64} << 20)) drop_outer_loops(text, &loops);
                std::vector<Mark> marks = loop_marks(loops);
                const auto of = [&](const char* what, bool (*is)(const SourceLoop&)) {
                    const auto n = std::ranges::count_if(loops, is);
                    return n ? ", " + std::to_string(n) + what : std::string();
                };
                const std::string held = of(" not vectorized", [](const SourceLoop& l) { return l.slow > 0; }) + of(" with a tail", [](const SourceLoop& l) { return l.tail == SourceLoop::kSome; }) +
                                         of(" with unaligned accesses", [](const SourceLoop& l) { return l.unaligned > 0; });
                const std::string said = loops.empty() ? leaf(key.second) + " has no loop " + by->name + " says anything of" + (note.empty() ? "" : " (" + note.substr(2) + ")")
                                                       : counted(loops.size(), "loop", "loops") + (held.empty() ? ", vectorized whole" : held) + " (" + by->name + note + (level.empty() ? "" : ", with " + level + ": its build does not optimise") + ")";
                return [this, key, marks = std::move(marks), said]() mutable { took(key, std::move(marks), said); };
            });
        },
        true);
}

void SpeedFeature::run_sharing(File& f, const std::string& version) {
    const Key key{kSharing, f.path};
    const std::string object = code_object(f.path);
    const int set = workspace_.config().perf_cache_line;
    tasks_.host_run("", share_command(f.command, version, object), f.dir, [this, key, object, set, note = f.note.empty() ? "" : " (" + f.note + ")", project = code_project(docs_, workspace_)](int code, const std::string&, const std::string& said) mutable {
        if (code != 0) return failed(key, code_error(said));
        tasks_.job([this, key, object, set, note, project = std::move(project), store = store_](std::stop_token stop) -> std::function<void()> {
            std::string why;
            const std::shared_ptr<const DebugInfo> info = code_debug_info(object, stop, &why);
            if (!info) return [this, key, why] { failed(key, why); };
            const u32 line = code_line(set, info->file().machine);  // (another machine's lines are not this one's)
            const std::vector<ShareRecord> records = share_records(*info, key.second);
            std::map<std::string, ShareFile> typed;
            std::vector<FieldShare> shares;
            {
                const std::lock_guard<std::mutex> held(store->lock);
                shares = cache_shares(records, read_files(*store, key.second, project, &typed, stop), line);
            }
            if (stop.stop_requested()) return {};
            std::map<u32, Mark> marks;  // (a template's fields, in each of what it is made for: once)
            for (const FieldShare& s : shares)
                if (const u32 at = records[s.record].fields[s.field].line) marks.try_emplace(at, Mark{at, s.words, true, 0x21C4});
            std::vector<Mark> all;
            for (auto& [at, m] : marks) all.push_back(std::move(m));
            const std::string bytes_of = std::to_string(line) + "-byte cache line";
            const std::string text = records.empty() ? leaf(key.second) + " declares no struct" + (info->types().empty() ? ": its compiler wrote no debug information" : "")
                                     : all.empty()   ? "No field in " + leaf(key.second) + " is seen to share a " + bytes_of + " between threads"
                                                     : counted(all.size(), "field shares a ", "fields share a ") + bytes_of + " between threads: alignas(" + std::to_string(line) + ") parts them";
            return [this, key, all = std::move(all), text = text + note]() mutable { took(key, std::move(all), text); };
        });
    });
}

void SpeedFeature::took(const Key& key, std::vector<Mark> marks, const std::string& said) {
    --asking_;
    File* const f = of(key);
    if (!f) return;
    f->asking = false;
    f->marks = std::move(marks);
    list_loops();
    ++gen_;
    status_.notify(said);
    status_.redraw();
    if (f->again) ask(*f, key.first);
}

void SpeedFeature::failed(const Key& key, const std::string& why) {
    --asking_;
    File* const f = of(key);
    if (f) f->asking = false;
    status_.notify((key.first == kLoops ? "The loops are not known: " : "What lies on a cache line is not known: ") + why, 1);
    if (!f) return;
    if (f->marks.empty()) return off(key);  // (else a slip in a file marked so far: they come back with the next save)
    f->marks.clear();
    list_loops();
    ++gen_;
    status_.redraw();
    if (f->again) ask(*f, key.first);
}

// ---------------------------------------------------------------- the marks

std::vector<SpeedFeature::Mark> SpeedFeature::loop_marks(const std::vector<SourceLoop>& loops) {
    std::vector<Mark> out;
    for (const SourceLoop& l : loops) {
        const bool warn = loop_marked(l);
        const u32 sign = !warn ? 0 : l.vectorized ? kPartly : kNotAtAll;
        if (!out.empty() && out.back().line == l.line) {  // (several on one line)
            out.back().text += " | " + loop_words(l);
            if (warn && !out.back().warn) out.back().col = l.col;
            out.back().warn = out.back().warn || warn;
            out.back().sign = std::max(out.back().sign, sign);
        } else {
            out.push_back({l.line, loop_words(l), warn, sign, l.col});
        }
    }
    return out;
}

void SpeedFeature::list_loops() {
    std::vector<Listed> now;
    for (const auto& [key, f] : files_)
        if (key.first == kLoops && f.ours)
            for (const Mark& m : f.marks)
                if (m.warn) now.push_back({f.path, m.text, m.line, m.col, static_cast<u8>(m.sign == kNotAtAll ? 2 : 3)});
    if (now == listed_) return;  // (saved with the same loops in it: F8 goes on from where it was)
    std::vector<BuildProblem> found;
    for (const Listed& l : now) {
        BuildProblem p;
        p.path = l.path, p.line = l.line, p.col = l.col, p.severity = l.severity;
        p.message = "Loop: " + l.text;
        p.code = "slow-loop";
        found.push_back(std::move(p));
    }
    listed_ = std::move(now);
    panels_.problems(&problems_, "Slow loops", std::move(found));
}

void SpeedFeature::take_loops(std::map<std::string, std::vector<SourceLoop>> by, i64 made) {
    std::map<std::string, std::vector<Mark>> marks;
    for (const auto& [path, loops] : by) marks[path] = loop_marks(loops);
    take(kLoops, std::move(marks), made);
}

void SpeedFeature::take_contention(const std::map<std::string, std::map<u32, std::string>>& by, i64 made) {
    std::map<std::string, std::vector<Mark>> marks;
    for (const auto& [path, lines] : by)
        for (const auto& [line, words] : lines) marks[path].push_back({line, words, true, 0x21C4});
    take(kContended, std::move(marks), made);
}

bool SpeedFeature::contention_off() {
    const bool any = std::ranges::any_of(files_, [](const auto& f) { return f.first.first == kContended; });
    take(kContended, {}, 0);
    return any;
}

// Marks that something else found, in place of those it found before.
void SpeedFeature::take(Kind k, std::map<std::string, std::vector<Mark>> by, i64 made) {
    std::erase_if(files_, [&](const auto& f) { return f.first.first == k && !f.second.ours; });
    for (auto& [path, marks] : by) {
        const i64 stamp = file_stamp(path);
        // (Changed since the build: its lines may be others now.)
        if (!stamp || stamp > made || files_.contains({k, path})) continue;
        File& f = files_[{k, path}];
        f.path = path, f.stamp = stamp;
        f.marks = std::move(marks);
    }
    tabs_ = 0;
    ++gen_;
    status_.redraw();
}

void SpeedFeature::adopt() {
    u64 tabs = kFnvStart;
    for (const Doc* d : docs_.open_docs()) tabs = fnv1a_step(tabs, d->id);
    if (tabs == tabs_) return;
    tabs_ = tabs;
    std::map<std::string, const Doc*> open;
    for (const Doc* d : docs_.open_docs())
        if (code_doc(d)) open.emplace(full_path(d->ed.path), d);
        else if (d->loading) tabs_ = 0;  // (looked at again once it is read)
    if (std::erase_if(files_, [&](const auto& f) { return f.second.ours && !open.contains(f.second.path); })) list_loops();
    for (auto& [key, f] : files_) {
        const auto it = open.find(f.path);
        const u64 now = it == open.end() ? 0 : it->second->id;
        if (now == f.doc) continue;
        f.doc = now;
        if (now) f.revision = it->second->ed.revision();
        if (now && (it->second->ed.modified() || file_stamp(f.path) != f.stamp)) f.marks.clear();
    }
    list_loops();
    ++gen_;
}

u64 SpeedFeature::gen(const Doc& d) const {
    for (const auto& [key, f] : files_)
        if (f.doc == d.id) return gen_ * 1000003 + d.ed.revision();
    return 0;
}

u32 SpeedFeature::gutter(const Doc& d, u64 line) const {
    for (const auto& [key, f] : files_) {
        if (f.doc != d.id) continue;
        const auto m = std::ranges::lower_bound(f.marks, line + 1, {}, [](const Mark& x) { return static_cast<u64>(x.line); });
        if (m == f.marks.end() || m->line != line + 1 || !m->sign) continue;
        if (f.revision != d.ed.revision() && d.ed.buf.line_start(line) >= d.ed.edit_log().changed_since(f.revision, d.ed.revision())) continue;
        return (frame_.font().glyph(m->sign) & (Font::kWide - 1)) | ((kInkDiagnostic + 1) << kCellInkShift);
    }
    return 0;
}

void SpeedFeature::marks(FrameDesc& fd) {
    if (files_.empty()) return;
    adopt();
    for (auto& [key, f] : files_) {
        if (!f.ours || !f.doc || f.asking) continue;
        const Doc* const d = docs_.find_doc(f.doc);
        if (d && !d->ed.modified() && !d->loading && (d->disk_stamp != f.stamp || (!f.command.empty() && f.options != file_options(f.path)))) ask(f, key.first);  // (saved, or read again, or its options set)
    }
    if (notes_.size() > 500) notes_.clear();
    note_views_.resize(kMaxViews);
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        const Doc* const d = docs_.find_doc(g.doc);
        if (!d) continue;
        std::vector<GridNote>& notes = note_views_[vi];
        bool any = false;
        for (const auto& [key, f] : files_) {
            if (f.doc != d->id || f.marks.empty()) continue;
            if (!any) notes.assign(g.notes.begin(), g.notes.end()), any = true;
            // (Typed in since: what is past the change is not known any more.)
            const u64 good = f.revision == d->ed.revision() ? ~0ull : d->ed.edit_log().changed_since(f.revision, d->ed.revision());
            for (auto m = std::ranges::lower_bound(f.marks, g.top_line + 1, {}, [](const Mark& x) { return static_cast<u64>(x.line); }); m != f.marks.end(); ++m) {
                const u64 line = m->line - 1;
                if (line >= g.bottom() || line >= d->ed.buf.line_count()) break;
                const u64 start = d->ed.buf.line_start(line);
                if (start >= good) break;
                Note& n = notes_[{m->text, m->warn}];
                if (n.font != frame_.font().generation() || n.cells.empty()) {
                    TextBox box;
                    box.resize(width_of(m->text), 1);
                    box.put(frame_.font(), 0, 0, m->text, m->warn ? kInkDiagnostic + 1 : kInkMuted);
                    n.cells = std::move(box.cells);
                    n.font = frame_.font().generation();
                }
                u32 col = d->ed.col_between(start, d->ed.line_end(line)) + 2;
                for (const GridNote& x : notes)
                    if (x.line == line && x.row < 0) col = std::max(col, x.col + x.count + 2);
                notes.push_back({line, col, n.cells.data(), static_cast<u32>(n.cells.size())});
            }
        }
        if (any) g.notes = notes;
    }
}

std::string SpeedFeature::dump() {
    tasks_.settle_until([this] { return !busy(); }, 60'000);
    const Doc* const d = docs_.front_doc();
    std::string out;
    adopt();
    for (const auto& [key, f] : files_) {
        if (!d || f.doc != d->id) continue;
        out += std::string(out.empty() ? "" : "\n") + (key.first == kLoops ? "loops:" : key.first == kSharing ? "sharing:" : "contended:");
        const u64 good = f.revision == d->ed.revision() ? ~0ull : d->ed.edit_log().changed_since(f.revision, d->ed.revision());
        for (const Mark& m : f.marks)
            if (m.line <= d->ed.buf.line_count() && d->ed.buf.line_start(m.line - 1) < good) out += "\n" + std::to_string(m.line) + (gutter(*d, m.line - 1) ? " * " : "   ") + m.text;
    }
    return out.empty() ? "speed: no marks" : out;
}

}  // namespace blit

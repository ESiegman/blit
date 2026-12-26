// A C or C++ function's declaration and definition kept matching. A moment
// after the file in front was typed in (or shown), it and the files that go
// with it are read on a thread (signatures.hpp): its header or source, the
// files it includes, and for a header the project's files that include it
// and define what it declares. Where the two sides of a function differ,
// each has its name underlined and says after its line where the other is
// and what differs. No compiler or language server is asked.
//
// "Match the other side's signature to this one", "Match this signature to
// the other side's" and "Create the missing declaration or definition" show
// what they would change in the preview of changes (apprefactor.cpp):
// nothing is changed until it is made there.
#include "appsigsync.hpp"

#include "accessors.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <set>
#include <utility>

#include "config.hpp"
#include "doc.hpp"
#include "finder.hpp"
#include "findmore.hpp"
#include "fnv.hpp"
#include "fsio.hpp"
#include "headermove.hpp"
#include "lsp.hpp"
#include "mainqueue.hpp"
#include "paths.hpp"
#include "qos.hpp"
#include "refactorplan.hpp"
#include "remote.hpp"
#include "render.hpp"
#include "signatures.hpp"
#include "strutil.hpp"
#include "textbox.hpp"
#include "vfs.hpp"

namespace blit {

std::string other_half_of(const std::string& path, const std::string& root);        // (applsp.cpp)

// The files read together: the one in front first.
struct SigFound {
    std::vector<SigSource> files;
    std::vector<SigPair> pairs;
    std::string half;              // the front file's header or source ("": none was found)
    std::map<std::string, std::pair<u64, u64>> tabs;  // (the open ones: tab, revision)
    u64 doc = 0;
};

namespace {

constexpr u64 kFileMost = 2u << 20;       // a file larger is not read
constexpr size_t kFilesMost = 4000;       // nor all of a project with more C and C++ files, for those that include a header
constexpr u64 kListAgain = 30'000'000'000ull;  // (its list of files made anew after)

std::string leaf(const std::string& path) { return std::string(path_base(path)); }
std::string up(const std::string& path) { return path.substr(0, std::min(path.rfind('/'), path.size())); }
std::string stem_of(const std::string& path) {
    const std::string l = leaf(path);
    return l.substr(0, std::min(l.rfind('.'), l.size()));
}
size_t shared(const std::string& a, const std::string& b) { return static_cast<size_t>(std::ranges::mismatch(a, b).in1 - a.begin()); }

struct Stamp {
    i64 size = -1, at = 0;
    bool operator==(const Stamp&) const = default;
};
Stamp stamp_of(const std::string& path) {
    struct stat st;
    if (::stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return {};
    return {static_cast<i64>(st.st_size), mtime_ns(st)};
}

using Texts = std::map<std::string, std::string>;  // (the open files' texts, as they are typed)

}  // namespace

// What the worker keeps from one reading to the next (one at a time uses it).
struct SigStore {
    struct Brief {  // (what is kept of a project's file: enough to tell whether it is worth reading whole)
        Stamp stamp;
        std::vector<std::string> includes;
        std::vector<u64> defines, declares;
        std::multimap<std::string, SigAlias> aliases;
    };
    std::map<std::string, Brief> briefs;
    std::string root;
    std::vector<std::string> list;  // (the project's C and C++ files)
    std::multimap<std::string, size_t> by_leaf;  // (those by their last name)
    u64 listed_ns = 0;

    void look(const std::string& folder, const FinderOptions& how, const std::function<bool()>& stopped) {
        if (folder == root && listed_ns && now_ns() - listed_ns < kListAgain) return;
        root = folder;
        listed({});
        listed_ns = 0;  // (stopped halfway: read again)
        Finder finder(&finder_hooks());
        finder.set_options(how);
        finder.index(folder);
        while (!finder.wait_idle_for(50))
            if (stopped()) return;
        const std::shared_ptr<const FileIndex> ix = finder.files();
        if (!ix) return;
        std::vector<std::string> all;
        for (size_t i = 0; i < ix->size(); ++i)
            if (std::string path = index_path(*ix, ix->path(i)); sig_file(path)) all.push_back(std::move(path));
        listed(std::move(all));
        listed_ns = now_ns();
        std::erase_if(briefs, [&](const auto& b) { return !std::ranges::binary_search(list, b.first); });
    }

    void listed(std::vector<std::string> all) {
        list = std::move(all);
        std::ranges::sort(list);
        by_leaf.clear();
        for (size_t i = 0; i < list.size(); ++i) by_leaf.emplace(leaf(list[i]), i);
    }

    // The file a name in `from`'s #include means: beside it, else the one
    // in the project whose path ends so (the nearest to it).
    std::string included(const std::string& name, const std::string& from) const {
        const std::string near = path_plain(up(from) + "/" + name), tail = path_plain("/" + name);
        std::string best;
        size_t common = 0;
        for (auto [it, end] = by_leaf.equal_range(leaf(name)); it != end; ++it) {
            const std::string& p = list[it->second];
            if (p == near) return near;
            if (p.ends_with(tail) && (best.empty() || shared(p, from) > common)) best = p, common = shared(p, from);
        }
        return best;
    }

    // Every file of the project that this one includes, by way of others too.
    std::set<std::string> reached(const std::string& from, const Texts& open, const std::function<bool()>& stopped) {
        std::set<std::string> seen = {from};
        std::vector<std::string> todo = {from};
        while (!todo.empty() && !stopped()) {
            const std::string at = std::move(todo.back());
            todo.pop_back();
            for (const std::string& x : brief(at, open).includes)
                if (std::string p = included(x, at); !p.empty() && seen.insert(p).second) todo.push_back(std::move(p));
        }
        seen.erase(from);
        return seen;
    }
    // And every one that includes it so.
    std::set<std::string> reaching(const std::string& to, const Texts& open, const std::function<bool()>& stopped) {
        std::multimap<std::string, std::string> by;  // (a file, one that includes it)
        for (const std::string& path : list) {
            if (stopped()) return {};
            for (const std::string& x : brief(path, open).includes)
                if (std::string p = included(x, path); !p.empty()) by.emplace(std::move(p), path);
        }
        std::set<std::string> seen = {to};
        std::vector<std::string> todo = {to};
        while (!todo.empty()) {
            const std::string at = std::move(todo.back());
            todo.pop_back();
            for (auto [it, end] = by.equal_range(at); it != end; ++it)
                if (seen.insert(it->second).second) todo.push_back(it->second);
        }
        seen.erase(to);
        return seen;
    }

    const Brief& brief(const std::string& path, const Texts& open) {
        Brief& b = briefs[path];
        const auto it = open.find(path);
        const Stamp now = it != open.end() ? Stamp{-2, 0} : stamp_of(path);
        if (b.stamp == now && it == open.end()) return b;
        b = {now, {}, {}, {}, {}};
        std::string text;
        if (it != open.end()) text = it->second;
        else if (static_cast<u64>(std::max<i64>(now.size, 0)) > kFileMost || !fs_read(path, &text, kFileMost)) return b;
        for (IncludeName& n : include_names(text, path)) b.includes.push_back(std::move(n.name));
        SigFile f = sig_read(text);
        b.defines = sig_names(f, true);
        b.declares = sig_names(f, false);
        b.aliases = std::move(f.aliases);
        return b;
    }
};

namespace {

// The file in front with those that go with it. (A worker's.)
std::shared_ptr<SigFound> gather(SigStore& store, const std::string& front, const std::string& root, const Texts& open, const FinderOptions& how, const std::function<bool()>& stopped) {
    auto out = std::make_shared<SigFound>();
    std::set<std::string> have;
    auto add = [&](const std::string& path) {
        if (path.empty() || !sig_file(path) || !have.insert(path).second) return;
        SigSource s;
        s.path = path;
        if (const auto it = open.find(path); it != open.end()) s.text = it->second;
        else if (!fs_read(path, &s.text, kFileMost)) return;
        s.file = sig_read(s.text);
        out->files.push_back(std::move(s));
    };
    add(front);
    if (out->files.empty() || stopped()) return out;
    const bool far = is_remote(front), inside = !root.empty() && !far && front.starts_with(root + "/");
    out->half = other_half_of(front, root);
    add(out->half);
    if (far) return out;
    if (inside) {
        store.look(root, how, stopped);
    } else {  // (a file of no project: its folder's)
        store.root.clear();
        std::vector<std::string> all;
        for (const FsEntry& e : fs_list(up(front)))
            if (!e.dir && sig_file(e.name)) all.push_back(up(front) + "/" + e.name);
        store.listed(std::move(all));
    }
    if (stopped()) return out;
    auto common = [](const std::vector<u64>& a, const std::vector<u64>& b) {
        std::vector<u64> both;
        std::ranges::set_intersection(a, b, std::back_inserter(both));
        return !both.empty();
    };
    // What it defines may be declared in any file it includes, and what it
    // declares defined in any that includes it (by way of others, too).
    const std::vector<u64> defines = sig_names(out->files[0].file, true), declares = sig_names(out->files[0].file, false);
    if (!defines.empty())
        for (const std::string& path : store.reached(front, open, stopped))
            if (common(store.brief(path, open).declares, defines)) add(path);
    if (!declares.empty() && sig_header(front) && store.list.size() <= kFilesMost)
        for (const std::string& path : store.reaching(front, open, stopped))
            if (common(store.brief(path, open).defines, declares)) add(path);
    return out;
}

// What the types' other names stand for in the files these include: only
// asked where something differs, which may be in the name alone.
void add_aliases(SigStore& store, SigFound& f, const Texts& open, const std::function<bool()>& stopped) {
    std::set<std::string> all;
    for (const SigSource& s : f.files) all.merge(store.reached(s.path, open, stopped));
    for (const SigSource& s : f.files) all.erase(s.path);
    for (const std::string& path : all)
        for (const auto& a : store.brief(path, open).aliases) f.files[0].file.aliases.insert(a);
}

u32 line_in(std::string_view text, u64 at) { return static_cast<u32>(std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(std::min<u64>(at, text.size())), '\n')); }

// The path a header's source would have, where it has none, and how it
// includes the header: beside it, or in the src beside its include folder.
std::string source_for(const std::string& header, std::string* include) {
    const std::string dot = header.substr(std::min(header.rfind('.'), header.size()));
    std::string dir = up(header), end = dot == ".hh" ? ".cc" : dot == ".hxx" ? ".cxx" : dot == ".h++" ? ".c++" : dot == ".cuh" ? ".cu" : ".cpp";
    *include = leaf(header);
    if (const size_t at = (dir + "/").rfind("/include/"); at != std::string::npos && fs_kind(dir.substr(0, at) + "/src") == 2) {
        *include = header.substr(at + 9);
        dir = dir.substr(0, at) + "/src";
    }
    if (dot == ".h") {  // (C's, where the folder's sources are)
        bool c = false, cpp = false;
        for (const FsEntry& e : fs_list(dir)) c = c || e.name.ends_with(".c"), cpp = cpp || e.name.ends_with(".cpp") || e.name.ends_with(".cc") || e.name.ends_with(".cxx");
        if (c && !cpp) end = ".c";
    }
    return dir + "/" + stem_of(header) + end;
}

const Signature& sig_of(const SigFound& f, SigRef r) { return f.files[r.file].file.sigs[r.sig]; }
SigRef other_of(const SigPair& p, SigRef r) { return p.decl == r ? p.def : p.decl; }
bool in_pair(const SigPair& p, SigRef r) { return p.decl == r || p.def == r; }

std::string kind_word(const Signature& s) { return s.defined ? "definition" : "declaration"; }

}  // namespace

SigSyncFeature::SigSyncFeature(BufferAccess& docs, FrameAccess& frame, Status& status, Workspace& workspace, TaskRunner& tasks, SessionAccess& session, RefactorAccess& refactor, InputAccess& input)
    : docs_(docs), frame_(frame), status_(status), workspace_(workspace), tasks_(tasks), session_(session), refactor_(refactor), input_(input), store_(std::make_shared<SigStore>()) {}
SigSyncFeature::~SigSyncFeature() = default;

namespace {
// A C or C++ file's own text in a tab.
bool sig_doc(const Doc* d) { return d && !d->ed.path.empty() && d->title.empty() && !d->loading && d->has_own_text() && d->ed.buf.size() <= kFileMost && sig_file(d->ed.path); }
std::string whole(const Doc& d) { return is_remote(d.ed.path) ? d.ed.path : full_path(d.ed.path); }
}  // namespace

u64 SigSyncFeature::state_of() const {
    u64 h = kFnvStart;
    for (const Doc* d : docs_.open_docs())
        if (sig_doc(d)) h = fnv1a_step(fnv1a_step(h, d->id), d->ed.revision());
    return h;
}

std::string SigSyncFeature::there(const SigFound& f, size_t file, size_t sig) const {
    const SigSource& s = f.files[file];
    return leaf(s.path) + ":" + std::to_string(line_in(s.text, s.file.sigs[sig].named.a) + 1);
}

// ---------------------------------------------------------------- reading the files

void SigSyncFeature::with_files(Then then) {
    if (!sig_doc(docs_.front_doc())) return status_.notify("Declarations and definitions are matched in a C or C++ file: open one");
    if (reading_ && asked_ > 0) return;  // (asked already)
    ++asked_;
    if (!reading_) return start(then);
    again_ = true;
    pending_ = then;
}

void SigSyncFeature::start(Then then) {
    const Doc* d = docs_.front_doc();
    if (!sig_doc(d)) {
        if (then != Then::kMarks) --asked_;
        return;
    }
    doc_ = d->id;
    seen_ = state_of();
    due_ns_ = 0;
    last_ns_ = now_ns();
    reading_ = true;
    Texts open;
    std::map<std::string, std::pair<u64, u64>> tabs;
    for (const Doc* o : docs_.open_docs())
        if (sig_doc(o)) {
            const std::string path = whole(*o);
            open[path] = o->ed.buf.text(0, o->ed.buf.size());
            tabs[path] = {o->id, o->ed.revision()};
        }
    FinderOptions how;
    how.ignore = workspace_.config().search_ignore;
    how.gitignore = workspace_.config().search_gitignore;
    std::string root;
    if (const std::string* folder = workspace_.open_folder(); folder && !is_remote(*folder)) root = full_path(*folder);
    session_.copy_thread([this, store = store_, front = whole(*d), id = d->id, root, open = std::move(open), tabs = std::move(tabs), how, then, main = tasks_.main_queue().handle()](std::stop_token stop) {
        if (then == Then::kMarks) thread_soon(Soon::kBackground);
        const std::shared_ptr<SigFound> f = gather(*store, front, root, open, how, [&stop] { return stop.stop_requested(); });
        if (stop.stop_requested()) return;
        f->tabs = tabs;
        f->doc = id;
        f->pairs = sig_pairs(f->files);
        if (!is_remote(front) && std::ranges::any_of(f->pairs, [](const SigPair& p) { return p.diff != 0; })) {
            add_aliases(*store, *f, open, [&stop] { return stop.stop_requested(); });
            f->pairs = sig_pairs(f->files);
        }
        if (stop.stop_requested()) return;
        main.post([this, f, then] { found(f, then); });
    });
}

void SigSyncFeature::found(std::shared_ptr<const SigFound> f, Then then) {
    reading_ = false;
    now_ = std::move(f);
    status_.redraw();
    if (again_) {  // (a command given while they were read: with the text as it is now)
        again_ = false;
        return start(pending_);
    }
    if (then == Then::kMarks) return;
    --asked_;
    const Doc* d = docs_.front_doc();
    if (!d || d->id != now_->doc || now_->files.empty()) return;
    if (const auto it = now_->tabs.find(now_->files[0].path); it == now_->tabs.end() || it->second.second != d->ed.revision()) return status_.notify("The text changed meanwhile: ask again", 1);
    const std::shared_ptr<const SigFound> keep = now_;
    if (then == Then::kCarry || then == Then::kTake) carry_now(*keep, then == Then::kTake);
    else if (then == Then::kCreate) create_now(*keep);
    else list_now(*keep);
}

// ---------------------------------------------------------------- the commands

namespace {
constexpr const char* kNoneHere = "No function's declaration or definition at the cursor";
}

// The edits as the preview of changes.
void SigSyncFeature::show(const SigFound& f, std::map<size_t, std::vector<PlanEdit>> edits, const std::vector<std::string>& notes, const std::string& title, const std::string& what, const std::string& done,
                          const std::string& made_path) {
    auto e = std::make_shared<LspWorkspaceEdit>();
    e->utf16 = false;
    if (!made_path.empty()) {
        LspFileOp op;
        op.kind = LspFileOp::kCreate;
        op.path = made_path;
        e->ops.push_back(std::move(op));
    }
    size_t first = 0;
    for (auto& [file, list] : edits) {
        if (list.empty()) continue;
        if (file >= f.files.size()) {
            e->files.push_back({made_path, plan_places("", list)});
            continue;
        }
        if (file != 0 && first == 0) first = e->files.size();  // (the cursor on the other file's)
        e->files.push_back({f.files[file].path, plan_places(f.files[file].text, list)});
    }
    std::string said;
    for (const std::string& n : notes) said += (said.empty() ? "" : "; ") + n;
    if (e->files.empty()) return status_.notify(said.empty() ? "Nothing to change" : "Nothing to change: " + said, 1);
    RefactorAsk ask;
    ask.title = title;
    ask.what = what;
    ask.done = done;
    ask.edit = std::move(e);
    ask.then = [this](bool) { due_ns_ = now_ns(), seen_ = 0; };  // (the marks looked at again)
    refactor_.refactor_show(std::move(ask), first);
    if (!said.empty()) status_.notify(said, 1);
}

void SigSyncFeature::carry_now(const SigFound& f, bool take) {
    const size_t at = sig_at(f.files[0].file, f.files[0].text, docs_.front_doc()->ed.cursor());
    if (at == ~size_t{0}) return status_.notify(kNoneHere);
    const SigRef me{0, at};
    const Signature& s = sig_of(f, me);
    if (s.no_other) return status_.notify(s.name + " has no other side: " + (s.defined ? "it is defined in its class" : "it is = 0, = default or = delete"));
    std::vector<SigRef> others, alike;
    for (const SigPair& p : f.pairs)
        if (in_pair(p, me)) (p.diff || p.names ? others : alike).push_back(other_of(p, me));
    if (others.empty() && alike.empty())
        return status_.notify_act("No " + std::string(s.defined ? "declaration" : "definition") + " of " + s.name + " was found", 1, "Create it", [this] { create(); });
    if (others.empty()) return status_.notify(s.name + " matches its " + kind_word(sig_of(f, alike[0])) + " (" + there(f, alike[0].file, alike[0].sig) + ")");
    if (take && others.size() > 1) {  // (the front file's own other half's before another's)
        for (const SigRef& o : others)
            if (f.files[o.file].path == f.half) others[0] = o;
        others.resize(1);
    }
    std::map<size_t, std::vector<PlanEdit>> edits;
    std::vector<std::string> notes;
    for (const SigRef& o : others) {
        SigEdits e = take ? sig_carry(f.files, o, me) : sig_carry(f.files, me, o);
        for (auto& [file, list] : e.files)
            for (PlanEdit& x : list) {
                std::vector<PlanEdit>& all = edits[file];
                // (The definition's default taken away, for each declaration: once.)
                if (others.size() > 1 && std::ranges::any_of(all, [&](const PlanEdit& y) { return y.start == x.start && y.end == x.end && y.text == x.text; })) continue;
                x.from = all.size();
                all.push_back(std::move(x));
            }
        for (std::string& n : e.notes) notes.push_back(std::move(n));
    }
    for (auto& [_, list] : edits) std::ranges::stable_sort(list, {}, &PlanEdit::start);
    show(f, std::move(edits), notes, "Match " + s.name, "the signature's match", "Signature matched", {});
}

void SigSyncFeature::create_now(const SigFound& f) {
    const size_t at = sig_at(f.files[0].file, f.files[0].text, docs_.front_doc()->ed.cursor());
    if (at == ~size_t{0}) return status_.notify(kNoneHere);
    const SigRef me{0, at};
    const Signature& s = sig_of(f, me);
    if (s.no_other) return status_.notify(s.name + " needs no other side: " + (s.defined ? "it is defined in its class" : "it is = 0, = default or = delete"));
    for (const SigPair& p : f.pairs)
        if (in_pair(p, me)) {
            const SigRef o = other_of(p, me);
            const std::string path = f.files[o.file].path;
            const u32 line = line_in(f.files[o.file].text, sig_of(f, o).named.a) + 1;
            return status_.notify_act(s.name + " has its " + kind_word(sig_of(f, o)) + " (" + there(f, o.file, o.sig) + ")", 0, "Go there", [this, path, line] {
                input_.remember_place();
                docs_.go_to(path, line, 1);
            });
        }
    if (s.defined && s.own) return status_.notify(s.name + " is this file's own (static, or in a namespace with no name): it needs no declaration elsewhere");
    // Where the other sides of its neighbours are, the most of them; else
    // its class's file, or the header or source of this one.
    std::map<size_t, int> near;
    for (const SigPair& p : f.pairs) {
        const SigRef mine = s.defined ? p.def : p.decl, o = s.defined ? p.decl : p.def;
        if (mine.file == 0 && sig_of(f, mine).scope == s.scope) ++near[o.file];
    }
    size_t into = ~size_t{0};
    if (!s.defined && (sig_stays_in_header(s) || s.own || !sig_header(f.files[0].path))) into = 0;
    if (s.defined)
        for (size_t i = 0; i < f.files.size() && into == ~size_t{0}; ++i)
            for (const SigScope& x : f.files[i].file.scopes)
                if (x.is_class && x.name == s.scope) into = i;
    int most = 0;
    for (const auto& [file, n] : near)
        if (into == ~size_t{0} && n > most) most = n;
    for (const auto& [file, n] : near)
        if (into == ~size_t{0} && n == most) into = file;
    for (size_t i = 1; i < f.files.size() && into == ~size_t{0}; ++i)
        if (f.files[i].path == f.half) into = i;
    std::vector<SigSource> files = f.files;
    std::string made;
    if (into == ~size_t{0}) {
        if (s.defined) return status_.notify("No header found for " + leaf(f.files[0].path) + " to declare " + s.name + " in", 1);
        std::string include;
        made = source_for(f.files[0].path, &include);
        if (fs_kind(made) != 0) return status_.notify("Cannot write " + leaf(made) + ": it is there, and could not be read", 1);
        SigSource fresh;
        fresh.path = made;
        fresh.text = "#include \"" + include + "\"\n";
        fresh.file = sig_read(fresh.text);
        into = files.size();
        files.push_back(std::move(fresh));
    }
    std::string why;
    SigEdits e = sig_create(files, f.pairs, me, into, &why);
    if (!why.empty()) return status_.notify("Cannot write it: " + why, 1);
    if (!made.empty()) e.files[into] = {{0, 0, plan_made(files[into].text, e.files[into]), 0}};
    const std::string what = s.defined ? "declaration" : "definition";
    show(f, std::move(e.files), e.notes, "The " + what + " of " + s.name, "the new " + what, "Wrote the " + what + " of " + s.name, made);
}

void SigSyncFeature::list_now(const SigFound& f) {
    std::vector<std::string> rows, notes;
    std::vector<u32> lines;
    size_t alike = 0;
    std::vector<std::pair<SigRef, const SigPair*>> mine;
    for (const SigPair& p : f.pairs)
        for (const SigRef r : {p.decl, p.def}) {
            if (r.file != 0) continue;
            if (p.diff) mine.emplace_back(r, &p);
            else ++alike;
        }
    std::ranges::stable_sort(mine, {}, [](const auto& m) { return m.first; });
    for (const auto& [r, p] : mine) {
        const SigRef o = other_of(*p, r);
        lines.push_back(line_in(f.files[0].text, sig_of(f, r).named.a) + 1);
        rows.push_back(std::to_string(lines.back()) + "  " + sig_line(f.files[0].text, sig_of(f, r)));
        notes.push_back(there(f, o.file, o.sig) + ": " + sig_diff_words(p->diff, sig_of(f, r)));
    }
    if (rows.empty())
        return status_.notify(alike ? "Every signature here matches its other side (" + std::to_string(alike) + ")" : "No function here has its other side in " + (f.half.empty() ? std::string("a file of the project") : leaf(f.half)));
    status_.choose("Signatures that do not match", std::move(rows), [this, lines, path = f.files[0].path](int i) {
        if (i < 0 || static_cast<size_t>(i) >= lines.size()) return;
        input_.remember_place();
        docs_.go_to(path, lines[static_cast<size_t>(i)], 1);
    });
    status_.find_notes(std::move(notes));
}

std::vector<std::pair<std::string, std::string>> SigSyncFeature::actions() {
    std::vector<std::pair<std::string, std::string>> out;
    const Doc* d = docs_.front_doc();
    if (!now_ || !sig_doc(d) || now_->doc != d->id || now_->files.empty()) return out;
    const SigFound& f = *now_;
    if (const auto it = f.tabs.find(f.files[0].path); it == f.tabs.end() || it->second.second != d->ed.revision()) return out;
    const size_t at = sig_at(f.files[0].file, f.files[0].text, d->ed.cursor());
    if (at == ~size_t{0}) return out;
    const Signature& s = f.files[0].file.sigs[at];
    // (On its signature: in its body there are other things to do.)
    if (s.no_other || (s.brace && d->ed.cursor() > s.brace)) return out;
    const SigRef me{0, at};
    std::vector<SigRef> differ;
    bool any = false;
    for (const SigPair& p : f.pairs)
        if (in_pair(p, me)) {
            any = true;
            if (p.diff || p.names) differ.push_back(other_of(p, me));
        }
    if (!differ.empty()) {
        const std::string where = differ.size() == 1 ? there(f, differ[0].file, differ[0].sig) : std::to_string(differ.size()) + " places";
        out.emplace_back("Match the " + kind_word(sig_of(f, differ[0])) + " to this one (" + where + ")\xE2\x80\xA6", "carry");
        out.emplace_back("Match this " + kind_word(s) + " to its " + kind_word(sig_of(f, differ[0])) + " (" + there(f, differ[0].file, differ[0].sig) + ")\xE2\x80\xA6", "take");
    } else if (!any && !s.own) {
        out.emplace_back("Create the " + std::string(s.defined ? "declaration" : "definition") + " of " + s.name + "\xE2\x80\xA6", "create");
    }
    return out;
}

void SigSyncFeature::run(std::string_view what) {
    if (what == "carry") carry();
    else if (what == "take") take();
    else if (what == "create") create();
}

// ---------------------------------------------------------------- getters and setters

// One list: the field at the cursor first, then all of them, then each of
// the others; Tab marks several. What is written goes straight into the
// class, one undo taking it back.
void SigSyncFeature::accessors() {
    Doc* d = docs_.front_doc();
    if (!sig_doc(d)) return status_.notify("Getters and setters are written for a C++ class: open its file");
    if (d->read_only || d->vendor_locked()) return status_.notify("This file is only to read", 1);
    bool tabs = false;
    const u32 width = d->ed.guess_indent(&tabs);
    const std::string unit = tabs ? "\t" : std::string(std::max(1u, width), ' ');
    const std::string text = d->ed.buf.text(0, d->ed.buf.size());
    const u64 cursor = d->ed.cursor();
    AccessorClass c;
    if (!accessors_read(text, cursor, unit, &c)) return status_.notify("No class at the cursor");
    const std::string name = c.name.empty() ? "The class" : c.name;
    if (c.fields.empty()) return status_.notify(c.had ? name + " needs no getter or setter: each field has its own, or can have none" : name + " has no fields");
    std::vector<std::string> rows;
    std::vector<std::vector<AccessorPick>> does;
    const auto offer = [&](std::string row, std::vector<AccessorPick> picks) { rows.push_back(std::move(row)), does.push_back(std::move(picks)); };
    const auto both = [&](size_t i) {
        const Accessor& x = c.fields[i];
        return x.field + (x.set.empty() ? ": getter" : x.get.empty() ? ": setter" : ": getter and setter");
    };
    const size_t here = accessors_at(c, text, cursor);
    if (here < c.fields.size()) {
        const Accessor& x = c.fields[here];
        offer(both(here), {{here, true, true}});
        if (!x.get.empty() && !x.set.empty()) offer(x.field + ": getter", {{here, true, false}}), offer(x.field + ": setter", {{here, false, true}});
    }
    if (c.fields.size() > 1) {
        std::vector<AccessorPick> all, gets, sets;
        for (size_t i = 0; i < c.fields.size(); ++i) {
            all.push_back({i, true, true});
            if (!c.fields[i].get.empty()) gets.push_back({i, true, false});
            if (!c.fields[i].set.empty()) sets.push_back({i, false, true});
        }
        const bool some = !gets.empty() && !sets.empty();
        offer("Every field (" + std::to_string(c.fields.size()) + "): " + (some ? "getters and setters" : sets.empty() ? "getters" : "setters"), std::move(all));
        if (some) offer("Every field: getters", std::move(gets)), offer("Every field: setters", std::move(sets));
    }
    for (size_t i = 0; i < c.fields.size(); ++i)
        if (i != here) offer(both(i), {{i, true, true}});
    status_.choose_some("Getters and setters: " + (c.name.empty() ? "the class" : c.name), std::move(rows), [this, c, does = std::move(does), id = d->id, rev = d->ed.revision()](const std::vector<int>& chosen) {
        Doc* now = docs_.front_doc();
        if (!now || now->id != id || now->ed.revision() != rev) return status_.notify("The file changed meanwhile: ask again", 1);
        std::vector<AccessorPick> picks(c.fields.size());
        for (size_t i = 0; i < picks.size(); ++i) picks[i] = {i, false, false};
        for (const int n : chosen)
            if (n >= 0 && static_cast<size_t>(n) < does.size())
                for (const AccessorPick& p : does[static_cast<size_t>(n)]) picks[p.field].get |= p.get, picks[p.field].set |= p.set;
        const PlanEdit e = accessors_write(c, picks, now->ed.crlf() ? "\r\n" : "\n");
        if (e.text.empty()) return;
        input_.remember_place();
        now->ed.replace(e.start, e.end, e.text);
        now->ed.move_to(e.start + e.text.find(c.indent, c.before.size()) + c.indent.size(), false);  // (on the first of them)
        status_.redraw();
    });
}

// ---------------------------------------------------------------- the marks

void SigSyncFeature::marks(FrameDesc& fd) {
    if (!workspace_.config().lsp_signatures) return;
    const Doc* front = docs_.front_doc();
    const u64 now = now_ns();
    if (sig_doc(front)) {
        const u64 state = state_of();
        if (front->id != doc_ || state != seen_) {  // (shown, or typed in: once that has paused)
            due_ns_ = now + (front->id != doc_ ? 200'000'000ull : 350'000'000ull);
            doc_ = front->id;
            seen_ = state;
        }
        // (A file no tab has may have been changed: looked at again while there is a mark that may be gone.)
        if (!due_ns_ && !reading_ && now_ && now - last_ns_ > 5'000'000'000ull && std::ranges::any_of(now_->pairs, [](const SigPair& p) { return p.diff != 0; })) due_ns_ = now;
        if (due_ns_ && now >= due_ns_ && !reading_) start(Then::kMarks);
    }
    if (!now_ || now_->pairs.empty()) return;
    const SigFound& f = *now_;
    // Each signature with one that differs: what is said after its line.
    std::map<SigRef, std::string> said;
    for (const SigPair& p : f.pairs)
        for (const SigRef r : {p.decl, p.def}) {
            if (!p.diff || !f.tabs.contains(f.files[r.file].path)) continue;
            const SigRef o = other_of(p, r);
            std::string& s = said[r];
            if (s.empty()) s = "\xE2\x89\xA0 " + there(f, o.file, o.sig) + ": " + sig_diff_words(p.diff, sig_of(f, r));
            else if (!s.ends_with("more")) s += ", and more";
        }
    if (said.empty()) return;
    if (notes_.size() > 200) notes_.clear();
    note_views_.resize(kMaxViews);
    deco_views_.resize(kMaxViews);
    for (u32 vi = 0; vi < fd.view_count && vi < kMaxViews; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        const Doc* d = docs_.find_doc(g.doc);
        if (!sig_doc(d)) continue;
        const std::string path = whole(*d);
        const auto tab = f.tabs.find(path);
        if (tab == f.tabs.end() || tab->second.first != d->id) continue;
        // (Typed in since: what is past the change is not known any more.)
        const u64 good = tab->second.second == d->ed.revision() ? ~0ull : d->ed.edit_log().changed_since(tab->second.second, d->ed.revision());
        std::vector<GridNote>& notes = note_views_[vi];
        std::vector<GridDeco>& decos = deco_views_[vi];
        notes.assign(g.notes.begin(), g.notes.end());
        decos.assign(g.decos.begin(), g.decos.end());
        const Buffer& b = d->ed.buf;
        for (const auto& [r, text] : said) {
            if (f.files[r.file].path != path) continue;
            const Signature& s = sig_of(f, r);
            if (s.last_name.b >= good || s.last_name.b > b.size()) continue;
            const u64 line = b.line_of(s.last_name.a);
            if (line < g.top_line || line >= g.bottom()) continue;
            const u64 start = b.line_start(line);
            decos.push_back({line, d->ed.col_between(start, s.last_name.a), d->ed.col_between(start, s.last_name.b), 2});
            Note& n = notes_[text];
            if (n.font != frame_.font().generation() || n.cells.empty()) {
                TextBox box;
                box.resize(width_of(text), 1);
                box.put(frame_.font(), 0, 0, text, kInkDiagnostic + 1);
                n.cells = std::move(box.cells);
                n.font = frame_.font().generation();
            }
            u32 col = d->ed.col_between(start, d->ed.line_end(line)) + 2;
            for (const GridNote& x : notes)
                if (x.line == line && x.row < 0) col = std::max(col, x.col + x.count + 2);
            notes.push_back({line, col, n.cells.data(), static_cast<u32>(n.cells.size())});
        }
        g.notes = notes;
        g.decos = decos;
    }
}

int SigSyncFeature::wait_ms() const {
    if (!due_ns_ || reading_ || !workspace_.config().lsp_signatures || !sig_doc(docs_.front_doc())) return -1;
    const u64 now = now_ns();
    return now >= due_ns_ ? 0 : static_cast<int>((due_ns_ - now) / 1'000'000) + 1;
}

std::string SigSyncFeature::dump() {
    if (!sig_doc(docs_.front_doc())) return "signatures: not a C or C++ file";
    if (!workspace_.config().lsp_signatures) return "signatures: off";
    tasks_.settle_until([this] { return !reading_; }, 10'000);
    start(Then::kMarks);
    tasks_.settle_until([this] { return !reading_; }, 10'000);
    if (!now_ || reading_) return "signatures: not read";
    std::string out;
    for (const SigPair& p : now_->pairs)
        for (const SigRef r : {p.decl, p.def})
            if (p.diff && r.file == 0) {
                const SigRef o = other_of(p, r);
                out += (out.empty() ? "" : "; ") + std::to_string(line_in(now_->files[0].text, sig_of(*now_, r).named.a) + 1) + " " + sig_of(*now_, r).name + " " + there(*now_, o.file, o.sig) + " " + sig_diff_words(p.diff, sig_of(*now_, r));
            }
    return "signatures: " + std::to_string(now_->pairs.size()) + (now_->pairs.size() == 1 ? " pair" : " pairs") + (out.empty() ? "" : "; ") + out;
}

}  // namespace blit

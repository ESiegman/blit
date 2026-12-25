// The notes' index kept up to date (notesindex.hpp).
#include "notesindex.hpp"

#include <algorithm>
#include <utility>

#include "fsio.hpp"
#include "watch.hpp"

namespace blit {

namespace {

std::string grouped(u32 n) {  // 1,204
    std::string s = std::to_string(n);
    for (size_t at = s.size(); at > 3; at -= 3) s.insert(at - 3, ",");
    return s;
}

// The database of a folder open in `db`, opened (again) if it is not, or its
// file is no longer there.
NotesDb* opened(const std::string& folder, const std::string& db_path, std::unique_ptr<NotesDb>& db, bool* fresh, std::string* why) {
    *fresh = false;
    if (db && !db->there()) db.reset();
    if (!db) {
        db = NotesDb::open(folder, db_path, why);
        *fresh = true;
    }
    return db.get();
}

}  // namespace

struct NotesIndex::Shelf {
    enum What : u8 { kWhole, kDirs, kFile };
    Shelf(std::string at, std::string db, std::function<void()> told) : folder(std::move(at)), db_path(std::move(db)), changed(std::move(told)) { post(kWhole); }
    ~Shelf() {
        lane.close();
        watch.reset();  // (what it hears until now goes to a closed lane)
    }
    Shelf(const Shelf&) = delete;
    Shelf& operator=(const Shelf&) = delete;

    void post(What what, std::string path = {}) {
        lane.post([this, what, path = std::move(path)](const CancelToken& token) { run(what, path, token); }, {Priority::kNormal, false, 0});
    }
    void run(What what, const std::string& path, const CancelToken& token);
    void say(std::string now, std::string went);

    const std::string folder, db_path;
    const std::function<void()> changed;
    std::mutex mu;             // (the three below)
    std::string doing, wrong;
    u32 count = 0;
    std::atomic<bool> heard{false};    // (a look at what the watcher heard is posted)
    std::unique_ptr<DirWatch> watch;   // (lane's)
    std::unique_ptr<NotesDb> writer;   // (lane's)
    JobLane lane{"notes"};
};

NotesIndex::NotesIndex(NoteFolders folders, std::string cache, std::function<void()> changed) : cache_(std::move(cache)), changed_(std::move(changed)) { set(std::move(folders)); }

NotesIndex::~NotesIndex() {
    *gone_ = true;
    asks_.close();
    looks_.close();
    queries_.close();
}

void NotesIndex::set(NoteFolders folders) {
    Shelves now;
    for (const NoteFolder& f : folders.all()) {
        const auto was = std::ranges::find_if(shelves_, [&](const std::shared_ptr<Shelf>& s) { return s->folder == f.path; });
        now.push_back(was != shelves_.end() ? *was : std::make_shared<Shelf>(f.path, notes_db_path(cache_, f.path), changed_));
    }
    folders_ = std::move(folders);
    shelves_ = std::move(now);
}

void NotesIndex::look() {
    for (const std::shared_ptr<Shelf>& s : shelves_) s->post(Shelf::kWhole);
}

void NotesIndex::saved(const std::string& path) {
    for (const std::shared_ptr<Shelf>& s : shelves_) s->post(Shelf::kFile, path);
}

bool NotesIndex::busy() const {
    return std::ranges::any_of(shelves_, [](const std::shared_ptr<Shelf>& s) { return s->lane.busy(); });
}

void NotesIndex::Shelf::run(What what, const std::string& path, const CancelToken& token) {
    if (!watch) {  // (before the first look, so that nothing falls between)
        watch = std::make_unique<DirWatch>();
        watch->set_notify([this] {
            if (!heard.exchange(true)) post(kDirs);
        });
        watch->watch(folder);
    }
    DirWatch::Changed news;
    if (what == kDirs) {
        heard = false;
        news = watch->take();
        if (news.dirs.empty() && news.trees.empty()) return;
    }
    NotesDb::Look look;
    for (int again = 0; again < 2; ++again) {  // (found damaged on the way: once more, into a new one)
        bool fresh = false;
        look = {};
        NotesDb* db = opened(folder, db_path, writer, &fresh, &look.why);
        if (!db) break;
        look.stop = [&] { return token.cancelled(); };
        look.dir = [&](const std::string& dir) { watch->add(dir); };
        look.read = [&](u32 read, u32 of) {
            if (read < of) say("Reading the notes (" + grouped(read) + " of " + grouped(of) + ")", {});
        };
        bool ok = false;
        if (fresh || what == kWhole || !news.trees.empty()) ok = db->scan(&look);
        else if (what == kDirs) ok = db->scan_dirs(news.dirs, &look);
        else ok = db->scan_file(path, &look);
        if (ok || token.cancelled() || db->there()) break;
    }
    if (token.cancelled()) return;
    const u32 n = writer ? writer->count() : 0;
    bool same = look.changed == 0 && look.gone == 0;
    {
        std::lock_guard lock(mu);
        same = same && count == n && doing.empty() && wrong == look.why;
        count = n;
    }
    if (!same || what == kWhole) say({}, look.why);
}

void NotesIndex::Shelf::say(std::string now, std::string went) {
    {
        std::lock_guard lock(mu);
        doing = std::move(now);
        wrong = std::move(went);
    }
    if (changed) changed();
}

std::string NotesIndex::status() const {
    std::string doing, wrong;
    u32 count = 0;
    bool reading = false;
    for (const std::shared_ptr<Shelf>& s : shelves_) {
        std::lock_guard lock(s->mu);
        if (doing.empty()) doing = s->doing;
        if (!s->wrong.empty()) wrong += "; " + s->wrong;
        reading = reading || (s->count == 0 && s->lane.busy());
        count += s->count;
    }
    std::string out = !doing.empty() ? doing : count == 0 && reading ? "Reading the notes" : grouped(count) + (count == 1 ? " note" : " notes");
    if (doing.empty() && shelves_.size() > 1) out += " in " + std::to_string(shelves_.size()) + " folders";
    return out + wrong;
}

void NotesIndex::read(std::function<void()> then) {
    // (The last lane to come to it calls it, or to drop it: a folder let go of meanwhile.)
    struct End {
        std::function<void()> then;
        std::shared_ptr<std::atomic<bool>> gone;
        ~End() {
            if (!*gone) then();
        }
    };
    const std::shared_ptr<const End> end(new End{std::move(then), gone_});
    for (const std::shared_ptr<Shelf>& s : shelves_) s->lane.post([end](const CancelToken&) {}, {Priority::kNormal, false, 0});
}

void NotesIndex::answer(Readers& readers, const NoteFolders& folders, const Shelves& shelves, const std::function<void(NotesAll*)>& ask, const CancelToken& token) {
    std::erase_if(readers, [&](const auto& r) { return std::ranges::none_of(shelves, [&](const std::shared_ptr<Shelf>& s) { return s->folder == r.first; }); });
    std::vector<NotesDb*> dbs;
    for (const std::shared_ptr<Shelf>& s : shelves) {
        std::unique_ptr<NotesDb>& db = readers[s->folder];
        const bool had = db != nullptr;
        bool fresh = false;
        std::string why;
        dbs.push_back(opened(s->folder, s->db_path, db, &fresh, &why));
        if (had && fresh) s->post(Shelf::kWhole);  // (its file has gone: made again from the notes)
    }
    if (!token.current()) return;
    NotesAll all(folders, dbs);
    ask(std::ranges::any_of(dbs, [](const NotesDb* db) { return db != nullptr; }) ? &all : nullptr);
}

void NotesIndex::ask(std::function<void(NotesAll*)> ask) {
    asks_.post([this, folders = folders_, shelves = shelves_, ask = std::move(ask)](const CancelToken& token) { answer(reader_, folders, shelves, ask, token); }, {Priority::kInteractive, true, 0});
}

void NotesIndex::look_up(std::function<void(NotesAll*)> ask) {
    looks_.post([this, folders = folders_, shelves = shelves_, ask = std::move(ask)](const CancelToken& token) { answer(looker_, folders, shelves, ask, token); }, {Priority::kInteractive, false, 0});
}

void NotesIndex::query(std::function<void(NotesAll*)> ask) {
    queries_.post([this, folders = folders_, shelves = shelves_, ask = std::move(ask)](const CancelToken& token) { answer(answerer_, folders, shelves, ask, token); }, {Priority::kInteractive, false, 0});
}

namespace {

// Each file of the folder, those nearest the top first, until `one` says true.
template <class F>
void each_file(const std::string& folder, F one) {
    std::vector<std::string> todo{folder};
    for (size_t k = 0; k < todo.size() && k < 20'000; ++k)
        for (const FsEntry& e : fs_list(todo[k])) {
            if (e.name.starts_with('.')) continue;
            if (e.dir) todo.push_back(todo[k] + "/" + e.name);
            else if (one(e.name, todo[k])) return;
        }
}

}  // namespace

std::string notes_file_named(const std::string& folder, std::string_view name) {
    std::string out;
    each_file(folder, [&](const std::string& n, const std::string& in) { return n == name && (out = in + "/" + n, true); });
    return out;
}

std::string NotesFiles::named(const std::string& folder, std::string_view name) {
    std::lock_guard lock(mu_);
    Names& of = of_[folder];
    const std::string key(name);
    if (const auto it = of.at.find(key); it != of.at.end() && fs_kind(it->second) == 1) return it->second;
    if (!of.read_ns || now_ns() - of.read_ns > 2'000'000'000ull) {
        of.at.clear();
        each_file(folder, [&](const std::string& n, const std::string& in) {
            if (!note_file(n)) of.at.try_emplace(n, in + "/" + n);
            return false;
        });
        of.read_ns = now_ns();
    }
    const auto it = of.at.find(key);
    return it == of.at.end() || fs_kind(it->second) != 1 ? std::string() : it->second;
}

}  // namespace blit

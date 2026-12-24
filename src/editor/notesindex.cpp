// The notes' index kept up to date (notesindex.hpp).
#include "notesindex.hpp"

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

}  // namespace

NotesIndex::NotesIndex(std::string folder, std::string db_path, std::function<void()> changed)
    : folder_(std::move(folder)), db_path_(std::move(db_path)), changed_(std::move(changed)) {
    while (folder_.size() > 1 && folder_.ends_with('/')) folder_.pop_back();
    look();
}

NotesIndex::~NotesIndex() {
    asks_.close();
    looks_.close();
    lane_.close();
    watch_.reset();  // (what it hears until now goes to a closed lane)
}

void NotesIndex::look() { post(kWhole); }
void NotesIndex::saved(const std::string& path) { post(kFile, path); }

void NotesIndex::post(What what, std::string path) {
    lane_.post([this, what, path = std::move(path)](const CancelToken& token) { run(what, path, token); }, {Priority::kNormal, false, 0});
}

// The database open in `db`, opened (again) if it is not, or its file is no
// longer there.
NotesDb* NotesIndex::opened(std::unique_ptr<NotesDb>& db, bool* fresh, std::string* why) const {
    *fresh = false;
    if (db && !db->there()) db.reset();
    if (!db) {
        db = NotesDb::open(folder_, db_path_, why);
        *fresh = true;
    }
    return db.get();
}

void NotesIndex::run(What what, const std::string& path, const CancelToken& token) {
    if (!watch_) {  // (before the first look, so that nothing falls between)
        watch_ = std::make_unique<DirWatch>();
        watch_->set_notify([this] {
            if (!heard_.exchange(true)) post(kDirs);
        });
        watch_->watch(folder_);
    }
    DirWatch::Changed heard;
    if (what == kDirs) {
        heard_ = false;
        heard = watch_->take();
        if (heard.dirs.empty() && heard.trees.empty()) return;
    }
    NotesDb::Look look;
    for (int again = 0; again < 2; ++again) {  // (found damaged on the way: once more, into a new one)
        bool fresh = false;
        look = {};
        NotesDb* db = opened(writer_, &fresh, &look.why);
        if (!db) break;
        look.stop = [&] { return token.cancelled(); };
        look.dir = [&](const std::string& dir) { watch_->add(dir); };
        look.read = [&](u32 read, u32 of) {
            if (read < of) say("Reading the notes (" + grouped(read) + " of " + grouped(of) + ")", {});
        };
        bool ok = false;
        if (fresh || what == kWhole || !heard.trees.empty()) ok = db->scan(&look);
        else if (what == kDirs) ok = db->scan_dirs(heard.dirs, &look);
        else ok = db->scan_file(path, &look);
        if (ok || token.cancelled() || db->there()) break;
    }
    if (token.cancelled()) return;
    const u32 n = writer_ ? writer_->count() : 0;
    bool same = look.changed == 0 && look.gone == 0;
    {
        std::lock_guard lock(mu_);
        same = same && count_ == n && doing_.empty() && wrong_ == look.why;
        count_ = n;
    }
    if (!same || what == kWhole) say({}, look.why);
}

void NotesIndex::say(std::string doing, std::string wrong) {
    {
        std::lock_guard lock(mu_);
        doing_ = std::move(doing);
        wrong_ = std::move(wrong);
    }
    if (changed_) changed_();
}

std::string NotesIndex::status() const {
    std::lock_guard lock(mu_);
    std::string out = !doing_.empty() ? doing_ : count_ == 0 && lane_.busy() ? "Reading the notes" : grouped(count_) + (count_ == 1 ? " note" : " notes");
    if (!wrong_.empty()) out += "; " + wrong_;
    return out;
}

void NotesIndex::read(std::function<void()> then) {
    lane_.post(
        [then = std::move(then)](const CancelToken& token) {
            if (!token.cancelled()) then();
        },
        {Priority::kNormal, false, 0});
}

void NotesIndex::answer(std::unique_ptr<NotesDb>& db, const std::function<void(NotesDb*)>& ask, const CancelToken& token) {
    const bool had = db != nullptr;
    bool fresh = false;
    std::string why;
    NotesDb* at = opened(db, &fresh, &why);
    if (had && fresh) look();  // (its file has gone: made again from the notes)
    if (token.current()) ask(at);
}

void NotesIndex::ask(std::function<void(NotesDb*)> ask) {
    asks_.post([this, ask = std::move(ask)](const CancelToken& token) { answer(reader_, ask, token); }, {Priority::kInteractive, true, 0});
}

void NotesIndex::look_up(std::function<void(NotesDb*)> ask) {
    looks_.post([this, ask = std::move(ask)](const CancelToken& token) { answer(looker_, ask, token); }, {Priority::kInteractive, false, 0});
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
    const std::string key(name);
    if (folder == folder_)
        if (const auto it = at_.find(key); it != at_.end() && fs_kind(it->second) == 1) return it->second;
    const u64 now = now_ns();
    if (folder != folder_ || !read_ns_ || now - read_ns_ > 2'000'000'000ull) {
        folder_ = folder, at_.clear();
        each_file(folder, [&](const std::string& n, const std::string& in) {
            if (!note_file(n)) at_.try_emplace(n, in + "/" + n);
            return false;
        });
        read_ns_ = now_ns();
    }
    const auto it = at_.find(key);
    return it == at_.end() || fs_kind(it->second) != 1 ? std::string() : it->second;
}

}  // namespace blit

// Trees to throw away (disposable.hpp).
#include "disposable.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <ctime>
#include <filesystem>
#include <random>
#include <system_error>
#include <utility>

#include "confine.hpp"
#include "engine.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "json.hpp"
#include "remote.hpp"
#include "sourcestate.hpp"
#include "strutil.hpp"
#include "trust.hpp"

namespace blit {

namespace fs = std::filesystem;

namespace {

constexpr i64 kVersion = 1;       // the record's
constexpr int kLooks = 4;         // at a checkout that is being written to, before it is given up on
constexpr int kSubmodules = 8;    // one in another, so deep
constexpr u64 kRecordMost = 16u << 20;
constexpr const char *kRecord = "run.json", *kLock = "lock";

std::string first_line(std::string_view s) { return std::string(str_trim(s.substr(0, s.find('\n')))); }

// A name in the run's folder: one word, which leads nowhere else.
bool name_ok(std::string_view n) {
    return !n.empty() && n.size() <= 64 && std::ranges::all_of(n, [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'; });
}

bool is_folder(const std::string& path) {  // (itself: not a link to one)
    struct stat st{};
    return ::lstat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

std::vector<std::string> names_in(const std::string& dir) {
    std::vector<std::string> out;
    if (DIR* d = ::opendir(dir.c_str())) {
        while (const dirent* e = ::readdir(d))
            if (const std::string_view n = e->d_name; n != "." && n != "..") out.emplace_back(n);
        ::closedir(d);
    }
    std::ranges::sort(out);
    return out;
}

// A folder's rights may keep what is in it from being taken away (Go's
// modules are read-only): given back. No link is followed.
void let_in(const std::string& dir) {
    if (!is_folder(dir)) return;
    (void)::chmod(dir.c_str(), 0700);
    for (const std::string& n : names_in(dir)) let_in(dir + "/" + n);
}

bool take_away(const std::string& path, std::string* why) {
    std::error_code ec;
    fs::remove_all(path, ec);  // (a link is taken away, not what it leads to)
    if (ec) ec.clear(), let_in(path), fs::remove_all(path, ec);
    if (ec) *why = path + ": " + ec.message();
    return !ec;
}

std::string record_json(const DisposableRecord& r) {
    json::Writer w;
    const auto names = [&](const char* key, const std::vector<std::string>& v) {
        w.key(key).begin_array();
        for (const std::string& n : v) w.value(n);
        w.end_array();
    };
    w.begin_object().member("version", kVersion).member("id", r.id).member("top", r.top).member("what", r.what).member("made", r.made);
    w.key("trees").begin_array();
    for (const DisposableTree& t : r.trees) {
        w.begin_object().member("name", t.name).member("asked", t.asked).member("changed", t.changed).member("commit", t.commit).member("hash", t.hash).member("files", static_cast<i64>(t.files));
        names("left", t.left);
        w.end_object();
    }
    w.end_array();
    names("owned", r.owned);
    w.key("facts");
    if (r.facts.empty()) w.null();
    else w.raw(r.facts);
    w.end_object();
    return std::move(w.out);
}

bool record_read(const std::string& in, const std::string& id, DisposableRecord* r) {
    std::string text;
    *r = {};
    r->folder = in + "/" + id, r->id = id;
    if (!name_ok(id) || !is_folder(r->folder) || !fs_read(r->path(kRecord), &text, kRecordMost)) return false;
    json::Doc d;
    if (!d.parse(std::move(text))) return false;
    const json::Value v = d.root();
    if (v["id"].str() != id || v["version"].integer() < 1) return false;  // (not written for this folder)
    r->top = v["top"].str(), r->what = v["what"].str(), r->made = v["made"].integer();
    r->newer = v["version"].integer() > kVersion;
    if (r->newer) return true;
    for (const json::Value t : v["trees"]) {
        DisposableTree one;
        one.name = t["name"].str(), one.asked = t["asked"].str(), one.changed = t["changed"].str(), one.commit = t["commit"].str(), one.hash = t["hash"].str();
        one.files = static_cast<size_t>(std::max<i64>(0, t["files"].integer()));
        for (const json::Value l : t["left"]) one.left.emplace_back(l.str());
        r->trees.push_back(std::move(one));
    }
    for (const json::Value o : v["owned"])
        if (name_ok(o.str())) r->owned.emplace_back(o.str());  // (no other is a name this writes)
    if (v["facts"].is_object()) json::dump(r->facts, v["facts"]);
    return true;
}

// The run's lock, taken (its descriptor), or -1: somebody has it.
int lock_take(const std::string& folder) {
    const int fd = ::open((folder + "/" + kLock).c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) return -1;
    if (::flock(fd, LOCK_EX | LOCK_NB) == 0) return fd;
    ::close(fd);
    return -1;
}

bool lock_held(const std::string& folder) {
    const int fd = ::open((folder + "/" + kLock).c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return false;
    const bool held = ::flock(fd, LOCK_SH | LOCK_NB) != 0 && errno == EWOULDBLOCK;
    ::close(fd);
    return held;
}

// git in one repository, its words where it fails.
struct Repo {
    std::string dir;
    std::stop_token stop;
    std::string* why;

    bool run(const std::vector<std::string>& args, std::string* out = nullptr, std::string_view input = {}, const std::vector<std::string>& env = {}) const {
        GitRan r = git_ran(dir, args, input, stop, env);
        if (stop.stop_requested()) return why->clear(), false;
        if (r.code != 0) *why = "git " + args[0] + ": " + (first_line(r.err).empty() ? "exit status " + std::to_string(r.code) : std::string(str_trim(r.err)));
        else if (out) *out = std::move(r.out);
        return r.code == 0;
    }
};

// What git calls all the files of a checkout together: by an index of its
// own, so that what git says of the checkout is as it was.
bool files_hash(const Repo& git, std::string* hash) {
    const std::string index = git.dir + "/.git/blit-index";
    std::error_code ec;
    fs::copy_file(git.dir + "/.git/index", index, fs::copy_options::overwrite_existing, ec);
    if (ec) return *git.why = index + ": " + ec.message(), false;
    const std::vector<std::string> env = {"GIT_INDEX_FILE=" + index};
    std::string said;
    const bool ok = git.run({"add", "-A"}, nullptr, {}, env) && git.run({"write-tree"}, &said, {}, env);
    fs::remove(index, ec);
    *hash = first_line(said);
    return ok;
}

struct Submodule {
    std::string path, commit;
};

std::vector<Submodule> submodules(const std::string& listed) {  // (git ls-files -s -z: "160000 HASH 0<tab>PATH")
    std::vector<Submodule> out;
    for (const std::string_view l : str_split(listed, '\0'))
        if (const size_t tab = l.find('\t'); l.starts_with("160000 ") && tab != std::string_view::npos) {
            const std::string_view hash = l.substr(7);
            out.push_back({std::string(l.substr(tab + 1)), std::string(hash.substr(0, hash.find(' ')))});
        }
    return out;
}

// One checkout (the project's, or a submodule's) into another.
struct Copying {
    std::string from, to;
    std::string commit;
    bool working = false;    // as `from` has it now
    std::string under = {};  // its path from the top, for what is said ("": the top; else with a slash at its end)
    int depth = 0;
};

// The repository made in `to` (a folder, empty): `from`'s objects, tags and
// how its lines end, no remote, no hook.
bool repository(const Copying& c, const std::stop_token& stop, std::string* why) {
    const Repo from{c.from, stop, why}, to{c.to, stop, why};
    std::string own, common, format, tags;
    if (!git_dirs(c.from, &own, &common)) return *why = c.from + " is no git repository", false;
    common = full_path(common);
    if (common.contains('\n')) return *why = "a folder's name with a line break in it cannot be shared from: " + common, false;
    if (!from.run({"rev-parse", "--show-object-format"}, &format)) return false;
    if (!to.run({"init", "-q", "--template=", "--object-format=" + first_line(format)})) return false;
    const std::string git = c.to + "/.git";
    if (!fs_mkdirs(git + "/objects/info", why) || !fs_write(git + "/objects/info/alternates", common + "/objects\n", why)) return false;
    // (A shallow clone's commits have parents that are not there: git is told which.)
    if (std::string shallow; fs_read(common + "/shallow", &shallow, kRecordMost) && !fs_write(git + "/shallow", shallow, why)) return false;
    std::vector<std::pair<std::string, std::string>> settings = {{"core.hooksPath", "/dev/null"}, {"gc.auto", "0"}, {"maintenance.auto", "false"}};
    for (const char* key : {"core.autocrlf", "core.eol", "core.symlinks"}) {
        const GitRan r = git_ran(c.from, {"config", "--get", key}, {}, stop);
        if (r.code == 0) settings.emplace_back(key, first_line(r.out));
    }
    for (const auto& [key, value] : settings)
        if (!to.run({"config", key, value})) return false;
    // (Its tags, which a version is made of by `git describe`.)
    if (!from.run({"for-each-ref", "--format=create %(refname) %(objectname)", "refs/tags"}, &tags)) return false;
    return tags.empty() || to.run({"update-ref", "--stdin"}, nullptr, tags);
}

// *hash: what git calls all of its files together.
bool checkout(const Copying& c, DisposableTree* tree, std::string* hash, const std::stop_token& stop, std::string* why) {
    if (!repository(c, stop, why)) return false;
    const Repo from{c.from, stop, why}, to{c.to, stop, why};
    const GitRunner asked = [&](const std::vector<std::string>& args, std::string_view input, std::string* out) {
        GitRan r = git_ran(c.from, args, input, stop);
        *out = std::move(r.out);
        return r.code;
    };
    for (int look = 0;; ++look) {
        if (!to.run({"checkout", "-q", "-f", "--detach", c.commit})) return false;
        if (!c.working) break;
        const SourceState before = source_state_read(c.from, asked, SourceRead::kEvery);
        if (stop.stop_requested()) return why->clear(), false;
        if (!before.known) return *why = "what " + c.from + " has changed could not be read (or is too much to copy)", false;
        if (before.base != c.commit) return *why = "another commit was checked out meanwhile", false;
        if (!source_state_copy(c.from, before, c.to, stop, why) && (why->empty() || look + 1 == kLooks)) return false;
        const SourceState after = source_state_read(c.from, asked, SourceRead::kEvery);
        if (stop.stop_requested()) return why->clear(), false;
        if (after.known && after.base == before.base && after.changed == before.changed && why->empty()) {
            tree->files += before.changed.size();
            for (const std::string& l : before.left) tree->left.push_back(c.under + l);
            break;
        }
        if (look + 1 == kLooks) return *why = "the files of " + c.from + " were written to all the while they were copied", false;
        why->clear();
        if (!to.run({"clean", "-q", "-f", "-f", "-d", "-x"})) return false;
    }
    // Submodules, each from the project's own.
    std::string listed, subs;
    if (!to.run({"ls-files", "-s", "-z"}, &listed)) return false;
    for (const Submodule& s : submodules(listed)) {
        Copying in{c.from + "/" + s.path, c.to + "/" + s.path, s.commit, c.working, c.under + s.path + "/", c.depth + 1};
        std::string head, sub;
        const bool there = c.depth < kSubmodules && fs::exists(in.from + "/.git") && is_folder(in.to);
        if (there && c.working) {
            if (!Repo{in.from, stop, why}.run({"rev-parse", "--verify", "HEAD^{commit}"}, &head)) return false;
            in.commit = first_line(head);
        }
        if (!there || git_ran(in.from, {"cat-file", "-e", in.commit + "^{commit}"}, {}, stop).code != 0) {
            if (stop.stop_requested()) return why->clear(), false;
            tree->left.push_back(c.under + s.path + " (a submodule whose commit is not here)");
            continue;
        }
        if (!checkout(in, tree, &sub, stop, why)) return false;
        subs += "+" + sub;
    }
    if (!files_hash(to, hash)) return false;
    if (c.working) *hash += subs;
    return true;
}

}  // namespace

std::string disposable_dir() {
    const std::string cache = cache_dir();
    return cache.empty() ? cache : cache + "/apart";
}

const DisposableTree* DisposableRecord::tree(std::string_view name) const {
    const auto t = std::ranges::find(trees, name, &DisposableTree::name);
    return t == trees.end() ? nullptr : &*t;
}

std::shared_ptr<Disposable> Disposable::make(const std::string& in, const std::string& top, const std::string& what, std::string* why) {
    if (is_remote(top)) return *why = "Trees of a repository on another machine cannot be made here", nullptr;
    if (in.empty()) return *why = "There is no cache folder to make them in", nullptr;
    if (!fs_mkdirs(in, why)) return nullptr;
    std::shared_ptr<Disposable> d(new Disposable);
    DisposableRecord& r = d->record_;
    r.top = top, r.what = what, r.made = static_cast<i64>(std::time(nullptr));
    // Put in its place once it has its record: what a crash leaves before
    // that has a name no run has, and is taken away by the next.
    for (const std::string& n : names_in(in))
        if (n.starts_with(".new-") && name_ok(n.substr(1)) && !lock_held(in + "/" + n)) {
            struct stat st{};
            std::string unused;
            if (::lstat((in + "/" + n).c_str(), &st) == 0 && st.st_mtime + 3600 < r.made) take_away(in + "/" + n, &unused);
        }
    std::random_device random;
    for (int tries = 0; tries < 100; ++tries) {
        r.id.clear();
        for (int i = 0; i < 8; ++i) r.id += "0123456789abcdefghijkmnpqrstuvwx"[random() % 32];
        const std::string made = in + "/.new-" + r.id, place = in + "/" + r.id;
        if (fs_kind(place)) continue;
        if (::mkdir(made.c_str(), 0700) != 0) {
            if (errno == EEXIST) continue;
            return *why = made + ": " + errno_text(errno), nullptr;
        }
        r.folder = made;
        d->lock_ = lock_take(made);
        if (d->lock_ < 0) return *why = made + "/" + kLock + ": " + errno_text(errno), nullptr;
        if (!d->write(why)) return nullptr;
        if (::rename(made.c_str(), place.c_str()) != 0) return *why = place + ": " + errno_text(errno), nullptr;
        r.folder = place, r.running = true;
        return d;
    }
    return *why = "No new folder could be made in " + in, nullptr;
}

Disposable::~Disposable() {
    if (lock_ >= 0) ::close(lock_);  // (which lets go of it)
}

bool Disposable::write(std::string* why) { return fs_write(record_.path(kRecord), record_json(record_), why); }

bool Disposable::keep(const std::string& facts, std::string* why) {
    record_.facts = facts;
    return write(why);
}

bool Disposable::own(const std::string& name, std::string* why) {
    if (std::ranges::find(record_.owned, name) == record_.owned.end()) {
        record_.owned.push_back(name);
        if (!write(why)) return false;
    }
    const std::string path = record_.path(name);
    if (::mkdir(path.c_str(), 0700) != 0 && (errno != EEXIST || !is_folder(path))) return *why = path + ": " + errno_text(errno), false;
    return true;
}

bool Disposable::pin(std::vector<TreeInput> trees, const std::stop_token& stop, std::string* why) {
    if (!inputs_.empty()) return *why = "These trees were pinned already", false;
    const Repo git{record_.top, stop, why};
    std::vector<DisposableTree> pinned;
    for (const TreeInput& t : trees) {
        if (!name_ok(t.name) || t.name.contains('-') || t.name == "cache" || t.name == kLock || std::ranges::find(pinned, t.name, &DisposableTree::name) != pinned.end()) return *why = "\"" + t.name + "\" cannot be a tree's name", false;
        DisposableTree one;
        one.name = t.name, one.asked = t.rev, one.changed = t.changed;
        std::string out;
        const GitRan r = git_ran(record_.top, {"rev-parse", "--verify", "--quiet", "--end-of-options", (t.rev.empty() ? "HEAD" : t.rev) + "^{commit}"}, {}, stop);
        if (stop.stop_requested()) return why->clear(), false;
        if (r.code != 0) return *why = t.rev.empty() ? "There is no commit yet" : "Git knows no commit called " + t.rev, false;
        one.commit = first_line(r.out);
        pinned.push_back(std::move(one));
    }
    record_.trees = std::move(pinned);
    inputs_ = std::move(trees);
    return write(why);
}

bool Disposable::set_up(std::string_view name, const std::stop_token& stop, std::string* why) {
    why->clear();
    const auto input = std::ranges::find(inputs_, name, &TreeInput::name);
    const auto tree = std::ranges::find(record_.trees, name, &DisposableTree::name);
    if (input == inputs_.end() || tree == record_.trees.end()) return *why = "No tree is called " + std::string(name), false;
    if (tree->ready()) return true;
    const std::string n(name);
    if (!own(n, why) || !own(n + "-build", why) || !own(n + "-out", why) || !own(n + "-tmp", why) || !own("cache", why)) return false;
    DisposableTree made = *tree;
    made.left.clear(), made.files = 0;
    Copying c{record_.top, record_.path(n), tree->commit, tree->working()};
    std::string hash;
    if (!checkout(c, &made, &hash, stop, why)) return false;
    if (input->change) {
        if (!input->change(c.to, stop, why)) return false;
        std::string now;
        if (!files_hash({c.to, stop, why}, &now)) return false;
        hash = now + (hash.contains('+') ? hash.substr(hash.find('+')) : std::string());
    }
    if (stop.stop_requested()) return why->clear(), false;
    made.hash = hash;
    *tree = std::move(made);
    return write(why);
}

bool Disposable::program(std::string_view tree, const std::string& command, const Program& how, EngineSpec* spec, std::string* why) const {
    if (folder_held_back(record_.top)) return *why = record_.top + " is not trusted, so nothing of it is run (\"Trust this folder\")", false;
    const DisposableTree* const t = record_.tree(tree);
    if (!t || !t->ready()) return *why = "The tree " + std::string(tree) + " is not made", false;
    const std::string at = record_.path(tree);
    *spec = {};
    spec->argv = confined_argv(how.blit, {at, at + "-build", at + "-out", at + "-tmp", record_.path("cache")}, {"/bin/sh", "-c", command}, {"xcrun_db"}, {.offline = !how.outside, .modes = true});
    spec->cwd = how.dir.empty() ? at : at + "/" + how.dir;
    spec->timeout_ms = how.timeout_ms;
    spec->env = how.env;
    const std::string cache = record_.path("cache");
    for (const std::string& e : {"TMPDIR=" + at + "-tmp", "TMP=" + at + "-tmp", "TEMP=" + at + "-tmp", "XDG_CACHE_HOME=" + cache, "CCACHE_DIR=" + cache + "/ccache", "GOCACHE=" + cache + "/go", std::string("GIT_TERMINAL_PROMPT=0")})
        spec->env.push_back(e);
    // (What would only wait for a network that is not there is told so.)
    if (!how.outside)
        for (const char* e : {"SSH_AUTH_SOCK=", "CARGO_NET_OFFLINE=true", "GOPROXY=off"}) spec->env.emplace_back(e);
    return true;
}

bool Disposable::can_confine(const std::string& blit, const std::stop_token& stop, std::string* why) {
    if (!own("cache", why)) return false;
    EngineSpec spec;
    spec.argv = confined_argv(blit, {record_.path("cache")}, {"/bin/sh", "-c", "exit 0"}, {}, {.offline = true, .modes = true});
    spec.cwd = record_.folder;
    spec.timeout_ms = 20'000;
    const EngineSaid said = engine_say(std::move(spec), stop);
    if (stop.stop_requested()) return why->clear(), false;
    if (!said.well()) *why = "Programs cannot be kept to a folder here, so none is run: " + said.why();
    return said.well();
}

std::vector<DisposableRecord> disposables(const std::string& in) {
    std::vector<DisposableRecord> out;
    if (in.empty()) return out;
    for (const std::string& n : names_in(in))
        if (DisposableRecord r; record_read(in, n, &r)) {
            r.running = lock_held(r.folder);
            out.push_back(std::move(r));
        }
    std::ranges::stable_sort(out, [](const DisposableRecord& a, const DisposableRecord& b) { return a.made > b.made; });
    return out;
}

bool disposable_clean(const std::string& in, const std::string& id, std::string* why) {
    DisposableRecord r;
    if (!record_read(in, id, &r)) return *why = "There is no run " + id + " to clean up", false;
    if (r.newer) return *why = "It was made by a later blit, which is to clean it up", false;
    const int lock = lock_take(r.folder);
    if (lock < 0) return *why = "It is still going on: stop it first", false;
    bool ok = true;
    for (const std::string& n : r.owned) ok = take_away(r.path(n), why) && ok;
    if (ok) {
        std::string others;
        for (const std::string& n : names_in(r.folder))
            if (n != kRecord && n != kLock) others += (others.empty() ? "" : ", ") + n;
        if (!others.empty()) ok = false, *why = r.folder + " is left, as there is something in it that is not the run's: " + others;
    }
    if (ok) ok = take_away(r.path(kRecord), why) && take_away(r.path(kLock), why);
    if (ok && ::rmdir(r.folder.c_str()) != 0) ok = false, *why = r.folder + ": " + errno_text(errno);
    ::close(lock);
    return ok;
}

}  // namespace blit

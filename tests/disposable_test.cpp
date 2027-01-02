// Trees to throw away (disposable.hpp), of a repository made here: what is in
// them, that the checkout, its index, its branches and its linked worktrees
// are byte for byte as they were, and that cleaning one run up takes away
// what that run made and nothing else.
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <stop_token>
#include <string>
#include <system_error>
#include <vector>

#include "disposable.hpp"
#include "engine.hpp"
#include "fsio.hpp"
#include "git.hpp"
#include "process.hpp"
#include "trust.hpp"

using namespace blit;
namespace fs = std::filesystem;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void yes(const std::string& what, bool ok, const std::string& more = {}) { check(what, ok ? "yes" : "no" + (more.empty() ? more : ": " + more), "yes"); }

static std::string slurp(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}
static void put(const std::string& path, const std::string& text) {
    fs::create_directories(fs::path(path).parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

// Everything in a folder: each name, its mode, when it was written and its
// text. (But when git's objects were: git marks those it meets again as used,
// so that they are kept, in the repository a copy borrows them from too.)
static std::string all_of(const std::string& dir) {
    std::vector<std::string> out;
    for (const auto& e : fs::recursive_directory_iterator(dir)) {
        struct stat st{};
        ::lstat(e.path().c_str(), &st);
        std::string one = e.path().string().substr(dir.size()) + " " + std::to_string(st.st_mode);
        if (S_ISLNK(st.st_mode)) one += " -> " + fs::read_symlink(e.path()).string();
        else if (S_ISREG(st.st_mode)) one += " " + (one.contains("/objects/") ? std::string() : std::to_string(file_stamp(e.path().string()))) + " " + slurp(e.path().string());
        out.push_back(one);
    }
    std::ranges::sort(out);
    std::string s;
    for (const std::string& o : out) s += o + "\n";
    return s;
}

// The first line of two such that is not the same ("": none).
static std::string differs(const std::string& a, const std::string& b) {
    std::stringstream x(a), y(b);
    for (std::string l, m;;) {
        const bool more = static_cast<bool>(std::getline(x, l)), too = static_cast<bool>(std::getline(y, m));
        if (!more && !too) return "";
        if (!more || !too || l != m) return (more ? l : "nothing") + "  ->  " + (too ? m : "nothing");
    }
}

static std::string git(const std::string& dir, std::vector<std::string> args) {
    args.insert(args.begin(), {"git", "-C", dir, "-c", "user.name=Ann", "-c", "user.email=ann@example.com", "-c", "protocol.file.allow=always", "-c", "maintenance.auto=false", "-c", "gc.auto=0"});  // (no upkeep behind the test's back)
    ProcessSpec spec;
    spec.argv = args;
    std::string out, err;
    spec.err = Stdio::kPipe;
    const int code = process_run(spec, &out, 60000, {}, {}, &err);
    if (code != 0) std::printf("FAIL: git %s: %s\n", args[9].c_str(), err.c_str()), ++failed;
    while (!out.empty() && out.back() == '\n') out.pop_back();
    return out;
}

static std::string top, in;  // the repository, and where the runs go

static std::shared_ptr<Disposable> made(const std::string& what = "a test") {
    std::string why;
    std::shared_ptr<Disposable> d = Disposable::make(in, top, what, &why);
    yes("a run made", d != nullptr, why);
    return d;
}

static void repository() {
    fs::create_directories(top);
    git(top, {"init", "-q", "-b", "main"});
    put(top + "/main.c", "one\n"), put(top + "/gone.c", "gone\n"), put(top + "/staged.c", "one\n"), put(top + "/src/deep.c", "deep\n");
    put(top + "/turned", "a file\n"), put(top + "/folder/in", "in\n");
    put(top + "/.gitignore", "build/\n");
    fs::create_symlink("main.c", top + "/link");
    put(top + "/run.sh", "#!/bin/sh\n"), ::chmod((top + "/run.sh").c_str(), 0755);
    git(top, {"add", "-A"}), git(top, {"commit", "-q", "-m", "One"}), git(top, {"tag", "v1"});
    put(top + "/main.c", "two\n");
    git(top, {"commit", "-q", "-a", "-m", "Two"});
    git(top, {"branch", "other"}), git(top, {"worktree", "add", "-q", top + "-linked", "other"});
    // What is being worked on: an edit, one staged and edited again, a file
    // gone, a file that is a folder now and the other way round, new ones.
    put(top + "/main.c", "three\n");
    put(top + "/staged.c", "two\n"), git(top, {"add", "staged.c"}), put(top + "/staged.c", "three\n");
    fs::remove(top + "/gone.c");
    fs::remove(top + "/turned"), put(top + "/turned/now", "a folder\n");
    fs::remove_all(top + "/folder"), fs::create_symlink(top + "-linked", top + "/folder");
    put(top + "/new file.c", "new\n"), put(top + "/notes.md", "notes\n"), put(top + "/build/out.o", "object\n");
    put(top + "-linked/only.c", "not in git\n");
}

static void trees() {
    const std::string was = all_of(top), linked = all_of(top + "-linked"), branch = git(top, {"rev-parse", "main"});
    std::string why;
    const std::shared_ptr<Disposable> d = made();
    if (!d) return;
    yes("pinned", d->pin({{.name = "base", .rev = "v1"}, {.name = "candidate"}}, {}, &why), why);
    yes("the base made", d->set_up("base", {}, &why), why);
    yes("the candidate made", d->set_up("candidate", {}, &why), why);
    const DisposableRecord& r = d->record();
    const std::string a = r.path("base"), b = r.path("candidate");
    check("the base as it was committed", slurp(a + "/main.c") + slurp(a + "/gone.c") + slurp(a + "/turned") + (fs::exists(a + "/new file.c") ? "new" : ""), "one\ngone\na file\n");
    check("its hash is the commit's", r.tree("base")->hash, git(top, {"rev-parse", "v1^{tree}"}));
    check("the candidate as the files are", slurp(b + "/main.c") + slurp(b + "/staged.c") + slurp(b + "/turned/now") + slurp(b + "/new file.c") + slurp(b + "/notes.md"), "three\nthree\na folder\nnew\nnotes\n");
    yes("with what is gone gone, and what git ignores left out", !fs::exists(b + "/gone.c") && !fs::exists(b + "/build"));
    yes("links as links", fs::is_symlink(b + "/folder") && fs::is_symlink(b + "/link") && fs::read_symlink(b + "/link") == "main.c");
    struct stat st{};
    yes("and one to run still one", ::stat((b + "/run.sh").c_str(), &st) == 0 && (st.st_mode & 0100));
    check("no remote, no branch, its tag", git(b, {"remote"}) + git(b, {"branch", "--list", "main"}) + git(b, {"describe", "--tags", "--always"}).substr(0, 3), "v1-");
    yes("nor a hook of its own", git(b, {"config", "core.hooksPath"}) == "/dev/null");
    yes("what git says of it is not staged", git(b, {"diff", "--cached", "--name-only"}).empty());
    git(b, {"fsck", "--connectivity-only"});
    // Committed to, and written over, in the tree: nothing of it reaches the project.
    put(b + "/main.c", "spoilt\n"), git(b, {"add", "-A"}), git(b, {"commit", "-q", "-m", "Spoilt"}), git(b, {"branch", "stray"}), git(b, {"gc", "-q"});
    check("the checkout is byte for byte as it was", differs(was, all_of(top)), "");
    check("and the linked worktree", differs(linked, all_of(top + "-linked")), "");
    check("and its branch", git(top, {"rev-parse", "main"}), branch);
}

static void pinned() {
    std::string why;
    const std::shared_ptr<Disposable> d = made();
    git(top, {"branch", "-f", "moving", "v1"});
    yes("pinned", d->pin({{.name = "base", .rev = "moving"}}, {}, &why), why);
    git(top, {"branch", "-f", "moving", "main"});
    yes("made", d->set_up("base", {}, &why), why);
    check("a branch that moved since moves no tree", slurp(d->record().path("base") + "/main.c"), "one\n");
    git(top, {"branch", "-D", "moving"});
    const std::shared_ptr<Disposable> e = made();
    check("a commit that is not there", e->pin({{.name = "base", .rev = "nowhere"}}, {}, &why) ? "pinned" : why, "Git knows no commit called nowhere");
    check("nor an option for one", e->pin({{.name = "base", .rev = "--all"}}, {}, &why) ? "pinned" : why, "Git knows no commit called --all");
    for (const char* name : {"", "..", "a/b", "cache", "a-build"}) yes(std::string("no tree is called '") + name + "'", !e->pin({{.name = name, .rev = "v1"}}, {}, &why));
}

static void changed() {
    std::string why;
    const std::shared_ptr<Disposable> d = made();
    const auto edit = [](const std::string& tree, const std::stop_token&, std::string*) { return put(tree + "/main.c", "patched\n"), true; };
    const auto refuse = [](const std::string&, const std::stop_token&, std::string* w) { return *w = "the patch does not apply", false; };
    yes("pinned", d->pin({{.name = "a", .rev = "v1"}, {.name = "b", .rev = "v1", .change = edit, .changed = "a patch"}, {.name = "c", .rev = "v1", .change = refuse}, {.name = "d", .rev = "v1"}}, {}, &why), why);
    for (const char* n : {"a", "b", "d"}) yes(n, d->set_up(n, {}, &why), why);
    check("one that cannot be changed is not made", d->set_up("c", {}, &why) ? "made" : why, "the patch does not apply");
    const DisposableRecord& r = d->record();
    check("changed before anything runs", slurp(r.path("b") + "/main.c"), "patched\n");
    yes("its hash says so", r.tree("a")->hash != r.tree("b")->hash && r.tree("a")->hash == r.tree("d")->hash && !r.tree("c")->ready());
}

static void submodule() {
    const std::string lib = top + "-lib", whole = top + "-whole";
    std::string why;
    fs::create_directories(lib), fs::create_directories(whole);
    git(lib, {"init", "-q", "-b", "main"}), put(lib + "/lib.c", "lib one\n"), git(lib, {"add", "-A"}), git(lib, {"commit", "-q", "-m", "Lib"});
    git(whole, {"init", "-q", "-b", "main"}), git(whole, {"submodule", "--quiet", "add", lib, "third/lib"}), git(whole, {"commit", "-q", "-m", "With it"});
    put(whole + "/third/lib/lib.c", "lib edited\n");
    const std::string was = all_of(whole);
    std::shared_ptr<Disposable> d = Disposable::make(in, whole, "submodules", &why);
    yes("pinned", d->pin({{.name = "base", .rev = "HEAD"}, {.name = "candidate"}}, {}, &why), why);
    yes("both made", d->set_up("base", {}, &why) && d->set_up("candidate", {}, &why), why);
    const DisposableRecord& r = d->record();
    check("a submodule as its commit has it, and as it is", slurp(r.path("base") + "/third/lib/lib.c") + slurp(r.path("candidate") + "/third/lib/lib.c"), "lib one\nlib edited\n");
    yes("told apart", r.tree("base")->hash != r.tree("candidate")->hash);
    check("the project's is as it was", differs(was, all_of(whole)), "");
    d.reset();
    git(whole, {"submodule", "--quiet", "deinit", "-f", "third/lib"});
    d = Disposable::make(in, whole, "submodules", &why);
    yes("one not checked out", d->pin({{.name = "base", .rev = "HEAD"}}, {}, &why) && d->set_up("base", {}, &why), why);
    check("is said", d->record().tree("base")->left.empty() ? "" : d->record().tree("base")->left[0], "third/lib (a submodule whose commit is not here)");
}

static std::string listed(const std::vector<DisposableRecord>& all, const std::string& id) {
    for (const DisposableRecord& r : all)
        if (r.id == id) return r.newer ? "newer" : r.running ? "running" : "over";
    return "not listed";
}

static void cleaned() {
    std::string why;
    std::shared_ptr<Disposable> one = made("one"), two = made("two");
    for (const auto& d : {one, two}) yes("made", d->pin({{.name = "base", .rev = "v1"}}, {}, &why) && d->set_up("base", {}, &why), why);
    const std::string a = one->record().id, b = two->record().id, at = one->record().folder;
    check("one that goes on is listed so", listed(disposables(in), a), "running");
    check("and is not cleaned", disposable_clean(in, a, &why) ? "cleaned" : why, "It is still going on: stop it first");
    yes("its tree is there", fs::exists(at + "/base/main.c"));
    yes("the maker's facts", one->keep("{\"n\":1}", &why), why);
    one.reset();
    // Opened again, as a later blit would.
    check("let go of", listed(disposables(in), a), "over");
    for (const DisposableRecord& r : disposables(in))
        if (r.id == a) check("with all it was", r.what + " " + r.facts + " " + r.trees.at(0).asked + " " + r.top, "one {\"n\":1} v1 " + top);
    // What only looks like the run's: a link out of it, a folder nobody may write in, a file put there.
    put(in + "-outside/kept", "kept\n");
    fs::create_directory_symlink(in + "-outside", at + "/base/out");
    fs::remove_all(at + "/base-tmp"), fs::create_directory_symlink(in + "-outside", at + "/base-tmp");
    put(at + "/cache/go/mod/file", "x"), ::chmod((at + "/cache/go/mod").c_str(), 0500);
    put(at + "/mine.txt", "mine\n");
    const std::string other = all_of(in + "/" + b), was = all_of(top);
    check("something of somebody else's in its folder", disposable_clean(in, a, &why) ? "cleaned" : why, at + " is left, as there is something in it that is not the run's: mine.txt");
    check("is left, and only that", slurp(at + "/mine.txt") + (fs::exists(at + "/base") || fs::exists(at + "/cache") ? "more" : ""), "mine\n");
    check("still listed", listed(disposables(in), a), "over");
    fs::remove(at + "/mine.txt");
    yes("then all of it goes", disposable_clean(in, a, &why), why);
    yes("its folder too", !fs::exists(at));
    check("no link was followed", slurp(in + "-outside/kept"), "kept\n");
    check("the other run is as it was", differs(other, all_of(in + "/" + b)), "");
    check("and the project", differs(was, all_of(top)), "");
    check("cleaned twice", disposable_clean(in, a, &why) ? "cleaned" : why, "There is no run " + a + " to clean up");

    // A record that names what no run makes, and one of a later blit's.
    two.reset();
    std::string text = slurp(in + "/" + b + "/run.json");
    std::string bad = text;
    bad.replace(bad.find("\"owned\":["), 9, "\"owned\":[\"../../" + fs::path(in + "-outside").filename().string() + "\",\"..\",\"/\",\"\",");
    put(in + "/" + b + "/run.json", bad);
    yes("names that lead out of it are no run's", disposable_clean(in, b, &why), why);
    check("and are left", slurp(in + "-outside/kept"), "kept\n");
    fs::create_directories(in + "/later001"), put(in + "/later001/run.json", "{\"version\":99,\"id\":\"later001\",\"what\":\"x\",\"owned\":[\"base\"]}"), put(in + "/later001/base/f", "f");
    check("a later blit's", listed(disposables(in), "later001"), "newer");
    yes("is left to it", !disposable_clean(in, "later001", &why) && fs::exists(in + "/later001/base/f"));
    fs::create_directories(in + "/strange"), put(in + "/strange/f", "f");
    fs::create_directories(in + "/renamed0"), put(in + "/renamed0/run.json", text);
    check("a folder with no record, or another's", listed(disposables(in), "strange") + ", " + listed(disposables(in), "renamed0"), "not listed, not listed");
    yes("is not cleaned", !disposable_clean(in, "strange", &why) && !disposable_clean(in, "renamed0", &why) && !disposable_clean(in, "../x", &why) && fs::exists(in + "/strange/f"));
}

static void stopped() {
    std::string why;
    std::shared_ptr<Disposable> d = made("stopped");
    std::stop_source stop;
    yes("pinned", d->pin({{.name = "base", .rev = "v1", .change = [&](const std::string&, const std::stop_token&, std::string*) { return stop.request_stop(), true; }}}, stop.get_token(), &why), why);
    yes("stopped as it is made", !d->set_up("base", stop.get_token(), &why));
    check("with no words", why, "");
    yes("not ready", !d->record().trees[0].ready());
    const std::string id = d->record().id;
    EngineSpec spec;
    check("nothing runs in it", d->program("base", "true", {}, &spec, &why) ? "runs" : why, "The tree base is not made");
    d.reset();
    yes("and it can be cleaned", disposable_clean(in, id, &why) && !fs::exists(in + "/" + id), why);
}

static void trusted() {
    std::string why;
    const std::shared_ptr<Disposable> d = made();
    yes("made", d->pin({{.name = "base", .rev = "v1"}}, {}, &why) && d->set_up("base", {}, &why), why);
    EngineSpec spec;
    trust_projects_set(true);
    check("nothing of a folder not trusted is run", d->program("base", "true", {}, &spec, &why) ? "runs" : why, top + " is not trusted, so nothing of it is run (\"Trust this folder\")");
    folder_trust(top);
    yes("one trusted is", d->program("base", "true", {}, &spec, &why) && !spec.argv.empty(), why);
    std::string unsaid;
    yes("trust taken back", folder_untrust(top, &unsaid), unsaid);
    yes("is heeded at once", !d->program("base", "true", {}, &spec, &why));
    trust_projects_set(false);
}

int main() {
    std::error_code ec;
    const std::string dir = fs::canonical(fs::temp_directory_path(ec)).string() + "/blit-disposable-" + std::to_string(::getpid());
    fs::create_directories(dir);
    ::setenv("BLIT_CACHE_DIR", (dir + "/cache").c_str(), 1);
    ::setenv("GIT_CONFIG_GLOBAL", "/dev/null", 1);
    trust_projects_set(false);
    top = dir + "/project", in = disposable_dir();
    repository();
    trees(), pinned(), changed(), submodule(), cleaned(), stopped(), trusted();
    std::string why;
    for (const DisposableRecord& r : disposables(in))
        if (!r.newer) yes("each of the rest cleaned", disposable_clean(in, r.id, &why), why);
    fs::remove_all(dir, ec);
    if (!failed) std::printf("disposable: ok\n");
    return failed ? 1 : 0;
}

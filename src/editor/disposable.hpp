#pragma once
// Trees to throw away: a repository's sources as they are at a commit, or as
// the checkout has them now, in copies of their own, to be changed, built
// and run without the checkout being touched. What compares two versions, or
// tries something on one, works on these (comparerun.hpp builds and tests
// two).
//
// A run has one folder in blit's cache, and all it makes is in there:
//
//   NAME        a tree: a repository of its own (never a linked worktree: the
//               project's list of those, its branches, its index and its
//               settings are as they were), which reads the project's
//               objects (git marks those it meets as used lately: their
//               files' times, nothing else) and has no remote, no hook
//               and no branch
//   NAME-build  what is built of it
//   NAME-out    what is said of it (logs, reports)
//   NAME-tmp    its programs' temporary files
//   cache       its programs' caches, shared by the trees
//   run.json    the record: what it is of, what each tree is, and the names
//               of all this, each written down before it is made
//   lock        held for as long as the run goes on, by the system, so that a
//               crash lets go of it
//
// Ownership. Who holds the Disposable has the run; letting go of it leaves
// the folder and its record, which disposables() lists, in this blit or a
// later one. disposable_clean() takes away what the record names, in that
// folder, and nothing else; not while the run goes on, here or in another
// blit. Nothing is ever cleaned by itself.
//
// The record is in the folder and not in state.db, so that the two cannot
// part: a folder deleted by hand takes its record with it, and a store that
// lets its oldest rows go leaves no folder behind that nobody knows of.
//
// Programs run in a tree only as program() starts them: where the project's
// folder is trusted (trust.hpp), and kept to the tree's own folders by the
// system (confine.hpp), with no network and no board unless they are let.
//
// Worker's calls, all of them: git is run and files are copied. Each takes a
// stop token and ends soon after it is asked to; what was made by then is in
// the record.
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct EngineSpec;  // (engine.hpp)

// A tree asked for.
struct TreeInput {
    std::string name = {};  // its folder's: letters, digits and "_" ("base", "candidate")
    std::string rev = {};   // a commit, as git is given it ("": the checkout as it is now, files git does not track too)
    // Done to it once it is there and before anything runs in it: a patch
    // put in, a header taken out, a branch merged. Part of what the tree is
    // (DisposableTree::hash). False, and why: it is not made.
    std::function<bool(const std::string& tree, const std::stop_token& stop, std::string* why)> change = {};
    std::string changed = {};  // what that is, in words, for the record
};

// A tree, as the record has it.
struct DisposableTree {
    std::string name, asked, changed;  // (asked: TreeInput::rev)
    std::string commit;                // the whole hash it was pinned to, as all of the run's were, at once
    std::string hash;                  // git's hash of all its files as they were before anything ran there ("": not made): two trees with one hash are the same
    std::vector<std::string> left;     // files of the checkout's that are not in it, and submodules that are not there
    size_t files = 0;                  // how many differ from the commit's (a checkout as it is)
    bool working() const { return asked.empty(); }
    bool ready() const { return !hash.empty(); }
};

struct DisposableRecord {
    std::string folder, id;
    std::string top;    // the repository's folder
    std::string what;   // in words
    i64 made = 0;       // (seconds since 1970)
    std::vector<DisposableTree> trees;
    std::vector<std::string> owned;  // the names in the folder that are the run's
    std::string facts;  // the maker's own, JSON ("": none)
    bool running = false;  // somebody holds it now
    bool newer = false;    // made by a later blit than this: not read further, and not cleaned
    std::string path(std::string_view name) const { return folder + "/" + std::string(name); }
    const DisposableTree* tree(std::string_view name) const;
};

class Disposable {
public:
    // A new run on the repository `top` is the top of: its folder and record,
    // in `in` (disposable_dir()). Null, and why.
    static std::shared_ptr<Disposable> make(const std::string& in, const std::string& top, const std::string& what, std::string* why);
    ~Disposable();
    Disposable(const Disposable&) = delete;
    Disposable& operator=(const Disposable&) = delete;

    const DisposableRecord& record() const { return record_; }

    // What each tree is to be, all worked out at once and written down: a
    // branch that moves later moves none of them. Called once, first.
    bool pin(std::vector<TreeInput> trees, const std::stop_token& stop, std::string* why);
    // The tree made, and its folders. (A checkout as it is: copied until two
    // looks at it are the same, so that it is never half of a save.) False,
    // and why ("": stopped).
    bool set_up(std::string_view name, const std::stop_token& stop, std::string* why);
    // The maker's own facts kept (JSON).
    bool keep(const std::string& facts, std::string* why);

    struct Program {
        std::string dir = {};               // where in the tree it runs ("": its top)
        std::vector<std::string> env = {};  // "NAME=value", besides what every one gets
        u32 timeout_ms = 0;
        bool outside = false;  // let reach the network and boards (what it writes is kept to the tree's folders all the same)
        std::string blit = {};  // this program's path (program_path()), which confines on Linux
    };
    // A line for sh as it is run in a tree. False, and why: the folder is not
    // trusted, or the tree is not made.
    bool program(std::string_view tree, const std::string& command, const Program& how, EngineSpec* spec, std::string* why) const;
    // Whether the system can keep a program to its folders at all: asked once
    // before a run, so that it is not taken for a build that failed.
    bool can_confine(const std::string& blit, const std::stop_token& stop, std::string* why);

private:
    Disposable() = default;
    bool own(const std::string& name, std::string* why);  // (a folder of the run's: written down, then made)
    bool write(std::string* why);
    DisposableRecord record_;
    std::vector<TreeInput> inputs_;
    int lock_ = -1;
};

// Where blit's runs are ("": there is no cache folder).
std::string disposable_dir();
// The runs in `in`, the newest first: those going on, those over, and those a
// crash cut short. What is not a run's folder is passed over.
std::vector<DisposableRecord> disposables(const std::string& in);
// All that run `id` made taken away, its record last: one cut short is still
// listed, and can be cleaned again. False, and why: it goes on, or something
// could not be taken away, or there is something else in its folder (left,
// named, with the folder).
bool disposable_clean(const std::string& in, const std::string& id, std::string* why);

}  // namespace blit

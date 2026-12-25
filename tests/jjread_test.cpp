// A Jujutsu repository read (jj.hpp) from what jj printed, as real versions
// of it print (0.38 to 0.48), with a stand-in for running it: the change in
// work, history, bookmarks and which of them is its own, what can be undone
// and how an undo keeps the edits made since, blame, conflicts. And the
// words that Git's and Jujutsu's actions come to (vcs.hpp), side by side.
#include "jj.hpp"

#include <cstdio>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include "gitpanel.hpp"
#include "vcs.hpp"

using namespace blit;
using namespace blit::gitui;

namespace {

int failed = 0;
void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failed;
    std::printf("FAILED %s\n  got  %s\n  want %s\n", what, got.c_str(), want.c_str());
}
std::string joined(const std::vector<std::string>& v, const char* sep = " ") {
    std::string out;
    for (const std::string& s : v) out += (&s == v.data() ? "" : sep) + s;
    return out;
}
// Fields and records as blit's templates part them.
std::string f(const std::vector<std::string>& v) { return joined(v, "\x1f"); }
std::string id40(char c) { return std::string(40, c); }
std::string op(const std::string& id, const std::string& parent, const std::string& what, const std::string& attributes = {}, bool snapshot = false) {
    return f({id, parent, snapshot ? "s" : "", "1700000000", what, attributes}) + "\x1e";
}
std::string op_id(char c) { return std::string(128, c); }

void versions() {
    const auto v = [](const char* text) {
        const JjVersion x = parse_jj_version(text);
        return std::to_string(x.major) + "." + std::to_string(x.minor) + (x.enough() ? " enough" : x.read ? " too old" : " unknown");
    };
    check("a release", v("jj 0.38.0\n"), "0.38 enough");
    check("a build of one", v("jj 0.48.0-1a2b3c4d\n"), "0.48 enough");
    check("before it", v("jj 0.37.0\n"), "0.37 too old");
    check("one day", v("jj 1.0.0\n"), "1.0 enough");
    check("another program", v("jj: a text editor\n"), "0.0 unknown");
}

void words() {
    check("a file", jj_file("a \"b\"\\c.txt"), "root-file:\"a \\\"b\\\"\\\\c.txt\"");
    check("a plain name", jj_symbol("main"), "main");
    check("a name of parts", jj_symbol("feat/x-y"), "\"feat/x-y\"");
    check("a server's", jj_symbol("feat/x@origin", true), "\"feat/x\"@origin");
    check("a name with an at sign of its own", jj_symbol("a@b"), "\"a@b\"");
    check("exactly that name", jj_exactly("v1*"), "exact:\"v1*\"");
    check("typed: a name", jj_rev("feat/x-y"), "feat/x-y");
    check("typed: an expression", jj_rev("main..@"), "main..@");
    check("typed: HEAD", jj_rev("HEAD"), "@-");
    check("typed: other letters", jj_rev("v1*"), "\"v1*\"");
    const std::vector<std::string> plain = jj_words("jj", {"status"}, false), held = jj_words("jj", {"status"}, true);
    check("the program first, the words last", plain.front() + " " + plain.back(), "jj status");
    check("nothing of its own run where the folder is not trusted", joined(held).contains("fsmonitor.backend=\"none\"") && joined(held).contains("signing.behavior=\"drop\"") ? "held" : "not", "held");
}

std::string entries(const GitStatus& st) {
    std::string out;
    for (const GitEntry& e : st.entries) out += (out.empty() ? "" : ", ") + std::string(1, e.work) + " " + (e.from.empty() ? "" : e.from + " > ") + e.path + (e.conflict ? " conflict" : "");
    return out;
}

const std::string kFiles = f({"M", "a.txt", "a.txt"}) + "\x1e" + f({"A", "n.txt", "n.txt"}) + "\x1e" + f({"R", "old name", "s/new name"}) + "\x1e" + f({"D", "gone", "gone"});
std::string change(const std::string& parents, const std::string& marks, const std::string& description, const std::string& files, const std::string& conflicts = {}) {
    return f({"qpvuntsm", id40('c'), parents, marks, description}) + "\x1e" + files + "\x1d" + conflicts;
}

void the_change() {
    GitStatus st;
    check("read", parse_jj_change(change(id40('a'), "w", "Second change\n\nWith a body\n", kFiles), &st) ? "yes" : "no", "yes");
    check("its id", st.change.id, "qpvuntsm");
    check("its description, without its last newline", st.change.description, "Second change\n\nWith a body");
    check("what it is on", st.head_full, id40('a'));
    check("its files", entries(st), "M a.txt, A n.txt, R old name > s/new name, D gone");
    GitStatus two;
    parse_jj_change(change(id40('a') + " " + id40('b'), "wec", "", f({"M", "a.txt", "a.txt"}), "a.txt\x1eother.txt"), &two);
    check("a merge, empty, in conflict", std::string(two.merging ? "merging " : "") + (two.change.empty ? "empty " : "") + (two.change.conflict ? "conflict" : ""), "merging empty conflict");
    check("a conflict its parent has too is a file as well", entries(two), "M a.txt conflict, U other.txt conflict");
    GitStatus root;
    parse_jj_change(change(id40('0'), "we", "", ""), &root);
    check("on the root: on nothing", root.head_full + std::to_string(root.change.parents.size()), "0");
    GitStatus none;
    check("not jj's at all", parse_jj_change("Error: There is no jj repo in \".\"\n", &none) ? "yes" : "no", "no");
}

void history() {
    const std::string text = f({"qpvuntsm", "Ada", "1700000000", "", id40('c'), id40('a') + " " + id40('b'), "HEAD -> @, bookmark: main, remote: main@origin, tag: v1", "we"}) + "\x1e" +
                             f({"kkmpptxz", "Bo", "1699990000", "Start", id40('a'), id40('0'), "", "i"}) + "\x1e" + f({"zzzzzzzz", "", "0", "", id40('0'), "", "", "i"}) + "\x1e";
    const std::vector<GitCommit> log = parse_jj_log(text, 1700000060);
    std::string got;
    for (const GitCommit& c : log)
        got += c.hash + " " + c.author + " " + c.when + " [" + c.subject + "] " + std::to_string(c.parents.size()) + " " + std::to_string(c.marks) + "\n";
    check("the changes, without the root", got,
          "qpvuntsm Ada a minute ago [] 2 " + std::to_string(GitCommit::kWorking | GitCommit::kEmpty) + "\nkkmpptxz Bo 2 hours ago [Start] 0 " + std::to_string(GitCommit::kImmutable) + "\n");
    std::string refs;
    for (const GitRef& r : refs_of(log.empty() ? std::string() : log[0].refs)) refs += r.name + (r.head ? " (here)" : r.remote ? " (server)" : r.tag ? " (tag)" : "") + ", ";
    std::string plain;
    for (const GitRef& r : refs_of("HEAD -> @, main, origin/main, tag: v1")) plain += r.name + (r.head ? " (here)" : r.remote ? " (server)" : r.tag ? " (tag)" : "") + ", ";
    check("what points at one", refs, "@ (here), main, main@origin (server), v1 (tag), ");
    check("Git's words are read as they were", plain, "@ (here), main, origin/main (server), v1 (tag), ");
}

void untracked() {
    check("the files jj leaves out", joined(parse_jj_untracked("Working copy changes:\nM a.txt\nUntracked paths:\n? big file.bin\n? s/x\nWorking copy  (@) : q c (no description set)\n"), "|"),
          "big file.bin|s/x");
    check("none", joined(parse_jj_untracked("The working copy has no changes.\n"), "|"), "");
}

// A stand-in for running jj: what each command printed, by a word or more
// it has; what it was asked is kept.
struct Said {
    std::vector<std::pair<std::string, JjRan>> answers;  // (the first whose words are all in the command, in their order)
    std::vector<std::string> asked;
    std::mutex mu;
    JjRun run() {
        return [this](const std::vector<std::string>& args) {
            const std::string line = joined(args);
            std::lock_guard lock(mu);
            asked.push_back(line);
            for (const auto& [words, ran] : answers)
                if (line.contains(words)) return ran;
            return JjRan{1, "", "Error: not expected: " + line + "\n"};
        };
    }
};

void repository() {
    Said jj;
    std::string c = change(id40('a'), "w", "Work\n", f({"M", "a.txt", "a.txt"}));
    jj.answers = {{"log --no-graph -r @ -T", {0, c, "Warning: Refused to snapshot some files:\n  big.bin: 5.0MiB\n"}},
                  {"status", {0, "Untracked paths:\n? big.bin\n", ""}},
                  {"op log", {0, op(op_id('2'), op_id('1'), "describe commit " + id40('c')) + op(op_id('1'), op_id('0'), "add workspace 'default'"), ""}},
                  {"heads(::@ & bookmarks())", {0, "topic\nmain\n", ""}},
                  {"log --no-graph -n", {0, f({"qpvuntsm", "Ada", "1700000000", "Work", id40('c'), id40('a'), "", "w"}) + "\x1e", ""}},
                  {"bookmark list", {0, f({"main", "", "p", "", id40('a')}) + "\n" + f({"main", "git", "pt", "0 0", id40('a')}) + "\n" + f({"main", "origin", "pt", "2 1", id40('b')}) + "\n" +
                                            f({"topic", "", "p", "", id40('a')}) + "\n" + f({"old", "origin", "p", "", id40('d')}) + "\n",
                                     ""}},
                  {"tag list", {0, "v1\nv2\n", ""}},
                  {"git remote list", {0, "origin https://example.invalid/x.git\nbackup /srv/x\n", ""}}};
    JjRepo repo;
    repo.root = "/r";
    repo.colocated = true;
    repo.version = parse_jj_version("jj 0.48.0");
    repo.auto_track = "all()";
    const JjAsk ask;
    const JjRead r = jj_read(jj.run(), repo, ask);
    check("read at all", r.ok ? "yes" : r.error, "yes");
    check("the change's files, and the one too big for jj", entries(r.status), "M a.txt, ? big.bin");
    check("the bookmark that is this change's own: the one with a server", r.status.branch + " < " + r.status.upstream, "main < main@origin");
    check("how it stands to it", std::to_string(r.status.ahead) + " ahead, " + std::to_string(r.status.behind) + " behind", "1 ahead, 2 behind");
    check("it is left behind by a change with a message", r.status.change.bookmark_behind ? "behind" : "here", "behind");
    std::string marks;
    for (const GitBranch& b : r.branches) marks += (b.current ? "*" : "") + b.name + (b.remote ? " (server) " : " ");
    check("the bookmarks: jj's own git ones left out", marks, "*main *topic main@origin (server) old@origin (server) ");
    check("the servers", joined(r.status.remotes) + ", " + r.status.origin, "origin backup, https://example.invalid/x.git");
    check("the tags, the last first", joined(r.tags), "v2 v1");
    check("what can be undone", r.status.change.undo, "describe commit cccccccc");

    // Nothing done since: only the files and the operations are asked for again.
    jj.asked.clear();
    const JjRead again = jj_read(jj.run(), repo, ask, &r, &ask);
    check("history is not read again for nothing", std::to_string(jj.asked.size()) + " commands, " + std::to_string(again.log.size()) + " change, " + again.status.branch, "3 commands, 1 change, main");

    // The files cannot be taken in: the change as it was, and why.
    std::string first = "yes";
    const JjRead stale = jj_read(
        [&](const std::vector<std::string>& args) {
            if (args[0] == "log") return JjRan{1, "", "Error: The working copy is stale (not updated since operation 1a2b).\nHint: Run `jj workspace update-stale` to update it.\n"};
            return jj.run()(args);
        },
        repo, ask);
    check("a folder left behind", stale.ok ? stale.status.notice.substr(0, 34) : "not read", "Error: The working copy is stale (");
    const JjRead broken = jj_read([](const std::vector<std::string>&) { return JjRan{1, "", "Config error: x\nError: Broken\n"}; }, repo, ask);
    check("not to be read at all", broken.ok ? "read" : broken.error, "Error: Broken");
}

std::string undo_words(const std::string& ops) {
    const std::vector<JjOp> all = parse_jj_ops(ops);
    const JjUndo u = jj_undo_of(all);
    return (u.undo ? u.undo->what : "nothing") + " / " + (u.redo ? u.redo->what : "nothing");
}

void undoing() {
    const std::string start = op(op_id('2'), op_id('1'), "add workspace 'default'") + op(op_id('1'), op_id('0'), "initialize repo");
    const std::string one = op(op_id('3'), op_id('2'), "commit x") + start;
    check("nothing done yet", undo_words(start), "nothing / nothing");
    check("the last action", undo_words(one), "commit x / nothing");
    const std::string two = op(op_id('5'), op_id('4'), "describe y") + op(op_id('4'), op_id('3'), "snapshot working copy", {}, true) + one;
    check("an edit is no action", undo_words(op(op_id('6'), op_id('5'), "snapshot working copy", {}, true) + two), "describe y / nothing");
    // An undo is a restore to before the action: then the one before it is next, and the action can come back.
    const std::string undone = op(op_id('6'), op_id('5'), "restore to operation " + op_id('4')) + two;
    check("after an undo", undo_words(undone), "commit x / describe y");
    const std::string kept = op(op_id('7'), op_id('6'), "restore into commit z", "args: jj --config blit.keep=true restore --from a --to @") + undone;
    check("putting the edits back is no action", undo_words(kept), "commit x / describe y");
    const std::string twice = op(op_id('8'), op_id('7'), "restore to operation " + op_id('2')) + kept;
    check("undone again", undo_words(twice), "nothing / commit x");
    const std::string redone = op(op_id('9'), op_id('8'), "restore to operation " + op_id('3')) + twice;
    check("and one redone", undo_words(redone), "commit x / describe y");
    check("a new action takes the place of those undone", undo_words(op(op_id('a'), op_id('9'), "new empty commit") + redone), "new empty commit / nothing");
    // What jj's own undo and redo write, from a terminal.
    check("jj undo's own words", undo_words(op(op_id('6'), op_id('5'), "undo: restore to operation " + op_id('4')) + two), "commit x / describe y");
    check("keeping up with git is no action", undo_words(op(op_id('6'), op_id('5'), "import git refs") + two), "describe y / nothing");
    check("a restore to where it never was is an action", undo_words(op(op_id('6'), op_id('5'), "restore to operation " + op_id('f')) + two), "restore to operation " + op_id('f') + " / nothing");
    check("long ids cut", jj_op_words("squash commits into " + id40('c') + " of 3"), "squash commits into cccccccc of 3");

    // One undone, with files edited since: taken back, then those files put back.
    Said jj;
    jj.answers = {{"--at-op " + op_id('5'), {0, id40('a'), ""}},
                  {"log --no-graph -r @ -T commit_id", {0, id40('b'), ""}},
                  {"op log", {0, two, ""}},
                  {"diff --from", {0, "x.txt\x1fx.txt\x1f" "old\x1fnew \"n\"\x1f", ""}},
                  {"op restore", {0, "", ""}},
                  {"restore --from", {0, "", ""}}};
    std::string said;
    const JjVersion v = parse_jj_version("jj 0.38.0");
    check("undone", jj_undo(jj.run(), v, false, &said) ? said : "failed: " + said, "Undid: describe y");
    check("back to before it", jj.asked.size() == 6 ? jj.asked[4] : joined(jj.asked, "\n"), "op restore " + op_id('4'));
    check("the edits kept", jj.asked.back(), "--config blit.keep=true restore --from " + id40('b') + " --to @ root-file:\"x.txt\" root-file:\"old\" root-file:\"new \\\"n\\\"\"");
    check("nothing to redo", jj_undo(jj.run(), v, true, &said) ? "redone" : said, "Nothing to redo");
    jj.answers[2].second.out = op(op_id('6'), op_id('5'), "push bookmark main to git remote origin") + two;
    check("a push is not undone", jj_undo(jj.run(), v, false, &said) ? "undone" : said.substr(0, 27), "The last thing done was a p");
    jj.answers = {{"", {1, "", "Warning: w\nError: No\nHint: h\n"}}};
    check("why it failed", jj_undo(jj.run(), v, false, &said) ? "undone" : said, "Error: No\nHint: h");
}

void files() {
    std::string old;
    check("the old side of a whole diff", diff_old_side("diff --git a/x b/x\nindex 1..2 100644\n--- a/x\n+++ b/x\n@@ -1,3 +1,2 @@\n one\n-two\n-three\n\\ No newline at end of file\n+2\n", &old) ? old : "none", "one\ntwo\nthree");
    check("a file added has none", diff_old_side("diff --git a/x b/x\nnew file mode 100644\n--- /dev/null\n+++ b/x\n@@ -0,0 +1 @@\n+one\n", &old) ? old : "none", "none");

    const auto line = [](char commit, const char* who, const char* subject, const char* parents, const char* n, const char* text) {
        return f({id40(commit), who, "1700000000", subject, parents, n}) + "\x1f" + text;
    };
    const std::string text = line('a', "Ada", "Start", "", "1", "one\n") + line('b', "Bo", "", "aa", "2", "two\x1f\n") + line('a', "Ada", "Start", "", "2", "three\n");
    GitBlame b;
    std::string content;
    check("blame", parse_jj_annotate(text, "p.txt", &b, &content) ? content : "none", "one\ntwo\x1f\nthree\n");
    check("its commits", b.commits.size() == 2 ? b.commits[0].author + ", " + b.commits[1].summary + ", before it " + b.commits[1].previous : "?", "Ada, (no description set), before it aa");
    check("not jj's", parse_jj_annotate("Error: No such path\n", "p.txt", &b, &content) ? "read" : "none", "none");

    // Of the text in the tab, edited since: what is new is nobody's yet.
    Said jj;
    jj.answers = {{"file annotate", {0, text, ""}}};
    const std::string now = "one\nnew\ntwo\x1f\nthree\n";
    std::string error;
    check("asked of the path as it is", jj_blame(jj.run(), "@-", "-p.txt", &now, &b, &error) ? jj.asked[0].substr(jj.asked[0].size() - 12) : error, " -- ./-p.txt");
    std::string who;
    for (const u32 l : b.lines) who += b.commits[l].author + ";";
    check("who wrote each line now", who, "Ada;Not saved yet;Bo;Ada;");

    std::string base, yours, theirs;
    const char* const conflict = "top\n<<<<<<< qpvuntsm \"Side\"\n2\n||||||| kkmpptxz \"First\"\ntwo\n=======\nTWO\n>>>>>>> mzvwutvl \"Second\"\nend\n";
    check("a conflict's sides", split_conflicts(conflict, &base, &yours, &theirs) ? base + "|" + yours + "|" + theirs : "none", "top\ntwo\nend\n|top\n2\nend\n|top\nTWO\nend\n");
    check("markers longer than usual", split_conflicts("<<<<<<<<<<< a\nx\n||||||||||| b\n=======\n=========== \ny\n>>>>>>>>>>> c\n", &base, &yours, &theirs) ? base + "|" + yours + "|" + theirs : "none", "=======\n|x\n|y\n");
    check("jj's own style is not two sides", split_conflicts("<<<<<<< conflict 1 of 1\n%%%%%%% diff\n-a\n+b\n+++++++ c\nc\n>>>>>>> conflict 1 of 1 ends\n", &base, &yours, &theirs) ? "read" : "none", "none");
    check("no conflict", split_conflicts("one\n", &base, &yours, &theirs) ? "read" : "none", "none");
    jj.answers = {{"file show", {0, "one\n", ""}}};
    check("asked for one that is settled", jj_conflict(jj.run(), "a", false, &base, &yours, &theirs, &error) ? "read" : error, "a has no conflict");
    jj.answers = {{"file show", {0, conflict, ""}}};
    check("with CRLF line ends", jj_conflict(jj.run(), "a", true, &base, &yours, &theirs, &error) ? yours : error, "top\r\n2\r\nend\r\n");

    jj.answers = {{"exactly(@-, 1)", {1, "", "Error: Revset `exactly(@-, 1)` didn't resolve to 1 revisions\n"}},
                  {"diff --git", {0, "", ""}},
                  {"file show -r @", {0, "as it is\n", ""}}};
    check("a merge's file it does not change", jj_base(jj.run(), "a", false, &old) ? old : "none", "as it is\n");
    jj.answers = {{"exactly(@-, 1)", {1, "", "Error: No such path: n\n"}}};
    check("a file the parent has not", jj_base(jj.run(), "n", false, &old) ? old : "none", "none");
}

// ---------------------------------------------------------------- what an action comes to

std::string step_words(const VcsStep& s) {
    if (!s.handled) return "the tab's own";
    if (!s.note.empty()) return "says: " + s.note.substr(0, s.note.find(':'));
    if (s.args.empty()) return "nothing";
    return joined(s.args) + (s.ask.empty() ? "" : " (asks)");
}

GitStatus jj_status(bool empty, const std::string& description, size_t parents = 1) {
    GitStatus st;
    st.repo = true;
    st.kind = VcsKind::kJj;
    st.head = "aaaaaaaa";
    st.branch = "main";
    st.change.empty = empty;
    st.change.description = description;
    st.change.parents = std::vector<std::string>(parents, id40('a'));
    return st;
}

void actions() {
    const Vcs &git = vcs_of(VcsKind::kGit), &jj = vcs_of(VcsKind::kJj);
    GitStatus on;
    on.repo = true;
    on.head = "aaaaaaa";
    on.branch = "main";
    const GitStatus work = jj_status(false, "Work"), blank = jj_status(true, "");
    struct Both {
        const char* what;
        u32 action;
        VcsAsk ask;
        const char *git, *jj;
    };
    GitEntry changed;
    changed.path = "a b.txt";
    changed.work = 'M';
    GitEntry fresh;
    fresh.path = "n.txt";
    fresh.index = fresh.work = '?';
    GitCommit c;
    c.hash = "qpvuntsm";
    const auto file = [](const GitEntry& e) { VcsAsk a; a.of = VcsAsk::kFile, a.name = e.path, a.entry = &e; return a; };
    const auto commit = [&] { VcsAsk a; a.of = VcsAsk::kCommit, a.name = c.hash, a.commit = &c; return a; }();
    const auto branch = [](const char* name, bool remote) { VcsAsk a; a.of = VcsAsk::kBranch, a.name = name, a.remote_branch = remote; return a; };
    const auto named = [](const char* name) { VcsAsk a; a.of = VcsAsk::kNamed, a.name = name; return a; };
    const Both all[] = {
        {"fetch", kActFetch, {}, "fetch --all --prune", "jj git fetch --all-remotes"},
        {"stage a file", kActStage, file(changed), "add -- a b.txt", "says: Jujutsu stages nothing"},
        {"a new file", kActStage, file(fresh), "add -- n.txt", "jj file track root-file:\"n.txt\""},
        {"discard", kActDiscard, file(changed), "restore -- a b.txt (asks)", "jj restore root-file:\"a b.txt\""},
        {"to another branch", kActSwitch, branch("feat/x", false), "switch -q feat/x", "jj new \"feat/x\""},
        {"to a server's", kActSwitch, branch("x@origin", true), "switch -q --track x@origin", "jj new x@origin"},
        {"merge", kActMerge, branch("x", false), "merge --no-edit x", "jj new @ x"},
        {"rebase", kActRebase, branch("x", false), "rebase x (asks)", "jj rebase -b @ --onto x"},
        {"a commit copied", kActPick, commit, "cherry-pick qpvuntsm", "jj duplicate qpvuntsm --insert-before @"},
        {"a commit reverted", kActRevert, commit, "revert --no-edit qpvuntsm", "jj revert -r qpvuntsm --insert-before @"},
        {"a commit named as an option is", kActRevert, named("--abort"), "nothing", "jj revert -r --abort --insert-before @"},
        {"nothing stopped to skip", kActSkipCommit, {}, "says: Nothing has stopped at a commit to skip", "says: Nothing is ever halfway in a Jujutsu repository"},
        {"a name copied", kActCopyName, commit, "the tab's own", "the tab's own"},
        {"a branch deleted", kActDeleteBranch, branch("x", false), "branch -d x (asks)", "jj bookmark delete exact:\"x\" (asks)"},
        {"a new branch asks its name", kActNewBranch, {}, "the tab's own", "the tab's own"},
        {"a new branch", kActNewBranch, named("n"), "switch -q -c n", "jj bookmark create -r @ -- n"},
        {"a new tag", kActNewTag, named("v1"), "tag v1", "jj tag set -r @ -- v1"},
        {"describe", kActDescribe, named("Words"), "says: Amend changes the last commit's message in a Git repository", "jj describe --message=Words"},
        {"new", kActNewChange, {}, "says: A Git repository has no change to start", "jj new"},
        {"new on one", kActNewChange, commit, "says: A Git repository has no change to start", "jj new qpvuntsm"},
        {"edit", kActEdit, commit, "says: Editing a commit is Jujutsu's", "jj edit qpvuntsm"},
        {"squash", kActSquash, {}, "says: Amend puts what is staged into the last commit in a Git repository", "jj squash"},
        {"squash a file", kActSquash, file(changed), "says: Amend puts what is staged into the last commit in a Git repository", "jj squash root-file:\"a b.txt\""},
        {"squash another", kActSquash, commit, "says: Amend puts what is staged into the last commit in a Git repository", "jj squash -r qpvuntsm"},
        {"abandon", kActAbandon, commit, "says: Abandoning a change is Jujutsu's", "jj abandon qpvuntsm (asks)"},
        {"undo", kActUndo, {}, "the tab's own", "jj @undo"},
        {"redo", kActRedo, {}, "says: The reflog has every commit git was at", "jj @redo"},
        {"the bookmark moved", kActMoveBookmark, commit, "says: A Git branch goes along with its commits", "jj bookmark set --allow-backwards -r qpvuntsm -- main"},
        {"stash", kActStash, {}, "the tab's own", "says: Jujutsu needs no stash"},
        {"pull", kActPull, {}, "pull --no-edit", "says: Jujutsu has no pull"},
        {"bisect", kActBisectReset, {}, "bisect reset", "says: Bisecting from the tab is for Git repositories (jj bisect run in a terminal finds a bad change)"},
        {"worktrees are Git's", kActNewTree, {}, "the tab's own", "says: Worktrees are for Git repositories (jj workspace add makes another folder of this one)"},
    };
    for (const Both& b : all) {
        check((std::string("Git: ") + b.what).c_str(), step_words(git.step(b.action, b.ask, on)), b.git);
        check((std::string("Jujutsu: ") + b.what).c_str(), step_words(jj.step(b.action, b.ask, work)), b.jj);
    }
    check("a merge from an empty change takes its place", step_words(jj.step(kActMerge, branch("x", false), blank)), "jj new @- x");
    check("a bookmark never on an empty change", step_words(jj.step(kActNewBranch, named("n"), blank)), "jj bookmark create -r @- -- n");
    GitEntry e = changed;
    on.entries = {e};
    check("Git commits what is changed", step_words(git.commit("M", on)), "commit -q -a -F -");
    check("Jujutsu the change", step_words(jj.commit("M\n\nBody", work)), "jj commit --message=M\n\nBody");
    check("an empty change is not", step_words(jj.commit("M", blank)), "says: Nothing to commit");
    check("Git's first push", step_words(git.push("origin", false, on)), "push -u origin HEAD");
    check("Jujutsu's first push", step_words(jj.push("origin", false, work)), "jj --config remotes.\"origin\".auto-track-bookmarks=\"*\" git push --remote origin --bookmark exact:\"main\"");
    GitStatus followed = work;
    followed.upstream = "main@backup";
    check("and the next, to its own server", step_words(jj.push("origin", false, followed)), "jj git push --remote backup --bookmark exact:\"main\"");
    followed.branch.clear(), followed.upstream.clear();
    check("with no bookmark", step_words(jj.push("origin", false, followed)), "jj git push --remote origin --change @");

    // What stopped, and the ways on from there.
    for (const auto& [flag, what] : {std::pair{&GitStatus::rebasing, "rebase"}, std::pair{&GitStatus::picking, "cherry-pick"}, std::pair{&GitStatus::reverting, "revert"}}) {
        GitStatus st;
        st.repo = true;
        st.head = "aaaaaaa";
        st.*flag = true;
        const auto offers = [&](u32 action) { return std::ranges::count(git.rows(st, false), action); };
        check((std::string(what) + ", stopped where nothing is to be skipped").c_str(), std::to_string(offers(kActContinue)) + std::to_string(offers(kActSkipCommit)), "10");
        st.skips = true;
        st.merge_msg = "Three\n\nMore";
        check((std::string(what) + ", at a commit").c_str(), std::to_string(offers(kActContinue)) + std::to_string(offers(kActSkipCommit)), "11");
        check((std::string(what) + " without it").c_str(), step_words(git.step(kActSkipCommit, {}, st)), (std::string(what) + " --skip (asks)").c_str());
        check((std::string(what) + ", continued").c_str(), step_words(git.step(kActContinue, {}, st)), (std::string(what) + " --continue").c_str());
    }

    // Views, and what is told from their words.
    for (const Vcs* v : {&git, &jj}) {
        std::string rev = "?";
        const std::string n = v->name();
        check((n + ": a file's changes").c_str(), std::string(vcs_verb(v->file_diff("a", false))) + (vcs_of_files(v->file_diff("a", false)) ? " of the files" : ""), "diff of the files");
        check((n + ": a file since a commit").c_str(), vcs_old_side(v->file_since("abc", "a"), false, &rev) ? rev : "none", "abc");
        check((n + ": a file since the last").c_str(), vcs_old_side(v->file_since(v->base(), "a"), false, &rev) ? rev : "none", v->base());
        check((n + ": a commit shown").c_str(), vcs_verb(v->show("abc")).data() ? std::string(vcs_verb(v->show("abc"))) : "", "show");
        check((n + ": a history").c_str(), std::string(vcs_verb(v->file_history("a"))), "log");
    }
    check("a hash cut", vcs_short(id40('c')) + " " + vcs_short("main"), "cccccccccc main");
}

}  // namespace

int main() {
    versions();
    words();
    the_change();
    history();
    untracked();
    repository();
    undoing();
    files();
    actions();
    if (!failed) std::puts("jjread: ok");
    return failed != 0;
}
